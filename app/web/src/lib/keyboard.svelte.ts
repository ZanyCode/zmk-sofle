// Connection, device state, keymap and live events, shared by the pages.

import { SvelteSet } from "svelte/reactivity";
import { host } from "./host";
import { legendFor, typedChar, usageOf, type Legend } from "./legends";
import type {
  BehaviorConfig,
  BehaviorDetails,
  Combo,
  CombosInfo,
  ConditionalLayer,
  ConnectionPreference,
  DeviceInfo,
  DeviceStatus,
  GetSettingsResponse,
  Keymap,
  KeyboardLayoutInfo,
  Notification,
  PhysicalLayout,
  Request,
  RequestResponse,
} from "./types";

const STATUS_INTERVAL_MS = 5000;
const TYPED_LENGTH = 24;

type ConnectionState = "disconnected" | "connecting" | "connected";

class Keyboard {
  state = $state<ConnectionState>("disconnected");
  description = $state("");
  error = $state<string | null>(null);
  preference = $state<ConnectionPreference>("auto");
  info = $state<DeviceInfo | null>(null);
  status = $state<DeviceStatus | null>(null);

  /** The keyboard's configuration, read once per connection. */
  layout = $state<PhysicalLayout | null>(null);
  keymap = $state<Keymap | null>(null);
  behaviors = $state<Map<number, BehaviorDetails>>(new Map());
  /** Settings of the configurable behaviors in use (hold-taps, macros, ...), by behavior id. */
  configs = $state<Map<number, BehaviorConfig>>(new Map());
  /** Combos by slot, and the conditional layers ("layer rules"); combosInfo null: firmware without them. */
  combos = $state<Map<number, Combo>>(new Map());
  rules = $state<ConditionalLayer[]>([]);
  combosInfo = $state<CombosInfo | null>(null);
  /** Device settings, lighting, right half's copy; null: firmware without them. */
  settings = $state<GetSettingsResponse | null>(null);
  loadingKeymap = $state(false);
  /** The keyboard has keymap changes that are not saved to its flash yet. */
  unsaved = $state(false);

  /** Characters of the active Windows layout. */
  chars = $state<KeyboardLayoutInfo | null>(null);

  /** Live: positions held down, active layer ids (bitmask), held modifiers, recent text. */
  pressed = new SvelteSet<number>();
  activeLayers = $state(1);
  modifiers = $state(0);
  typed = $state("");

  #timer: ReturnType<typeof setInterval> | undefined;

  constructor() {
    host.on("disconnected", (data) => {
      this.#stopPolling();
      this.state = "disconnected";
      this.pressed.clear();
      this.error = (data as { reason?: string })?.reason ?? "The keyboard disconnected.";
    });
    host.on("notification", (data) => this.#onNotification(data as Notification));
    host.on("keyboardLayoutChanged", (data) => (this.chars = data as KeyboardLayoutInfo));
    host.call<KeyboardLayoutInfo>("keyboardLayout").then((c) => (this.chars = c)).catch(() => {});
    host.on("connected", (data) => this.#adopt((data as { description: string }).description));
    host
      .call<{ connected: boolean; description: string | null }>("connection")
      .then((c) => {
        if (c.connected && c.description) this.#adopt(c.description);
      })
      .catch(() => {});
  }

  get isMock() {
    return host.isMock;
  }

  async rpc(request: Request): Promise<RequestResponse> {
    return host.call<RequestResponse>("rpc", { request });
  }

  async connect() {
    await this.#begin(async () =>
      (await host.call<{ description: string }>("connect", { preference: this.preference })).description,
    );
  }

  /** Takes over a connection the app made by itself (it connects in the background over
   *  Bluetooth, for the tray icon): on opening the window and when the keyboard turns up. */
  async #adopt(description: string) {
    if (this.state !== "disconnected") return;
    await this.#begin(async () => description);
  }

  async #begin(open: () => Promise<string>) {
    this.state = "connecting";
    this.error = null;
    try {
      this.description = await open();
      this.state = "connected";
      await this.refresh(true);
      this.#timer = setInterval(() => this.refresh(!this.info?.right), STATUS_INTERVAL_MS);
      await this.loadKeymap();
      const live = await this.rpc({ live: { subscribe: true } });
      this.activeLayers = live.live?.subscribe?.activeLayers ?? 1;
    } catch (e) {
      if (this.state === "connecting") this.state = "disconnected";
      this.error = (e as Error).message;
    }
  }

  async disconnect() {
    this.#stopPolling();
    try {
      await this.rpc({ live: { subscribe: false } });
    } catch {
      // Gone already.
    }
    await host.call("disconnect");
    this.state = "disconnected";
    this.pressed.clear();
  }

  async refresh(includeInfo = false) {
    if (this.state !== "connected") return;
    try {
      if (includeInfo) {
        this.info = (await this.rpc({ device: { getInfo: true } })).device?.getInfo ?? null;
      }
      this.status = (await this.rpc({ device: { getStatus: true } })).device?.getStatus ?? null;
      this.error = null;
    } catch (e) {
      this.error = (e as Error).message;
    }
  }

  async loadKeymap() {
    this.loadingKeymap = true;
    try {
      const layouts = (await this.rpc({ keymap: { getPhysicalLayouts: true } })).keymap?.getPhysicalLayouts;
      this.layout = layouts?.layouts[layouts.activeLayoutIndex] ?? null;

      const ids = (await this.rpc({ behaviors: { listAllBehaviors: true } })).behaviors?.listAllBehaviors?.behaviors ?? [];
      const behaviors = new Map<number, BehaviorDetails>();
      for (const id of ids) {
        const d = (await this.rpc({ behaviors: { getBehaviorDetails: { behaviorId: id } } })).behaviors?.getBehaviorDetails;
        if (d) behaviors.set(id, d);
      }
      this.behaviors = behaviors;
      await this.loadConfigs();

      const keymap = (await this.rpc({ keymap: { getKeymap: true } })).keymap?.getKeymap ?? null;
      for (const layer of keymap?.layers ?? []) layer.sensorBindings ??= [];
      this.keymap = keymap;
      await this.loadCombos();
      await this.loadSettings();
      this.unsaved =!!(await this.rpc({ keymap: { checkUnsavedChanges: true } })).keymap?.checkUnsavedChanges;
    } finally {
      this.loadingKeymap = false;
    }
  }

  /** Settings of every configurable behavior in use (free slots are left out). */
  async loadConfigs() {
    const configs = new Map<number, BehaviorConfig>();
    for (const b of this.behaviors.values()) {
      if (!b.configurable || b.inUse === false) continue;
      const c = (await this.rpc({ behaviors: { getConfig: { behaviorId: b.id } } })).behaviors?.getConfig;
      if (c) configs.set(b.id, c);
    }
    this.configs = configs;
  }

  /** Combos and layer rules. Firmware before phase 4 has none: combosInfo stays null. */
  async loadCombos() {
    let info: CombosInfo | undefined;
    try {
      info = (await this.rpc({ combos: { getInfo: true } })).combos?.getInfo;
    } catch {
      info = undefined;
    }
    if (!info) {
      this.combosInfo = null;
      this.combos = new Map();
      this.rules = [];
      return;
    }
    info.comboSlots ??= [];
    info.conditionalLayers ??= [];
    const combos = new Map<number, Combo>();
    for (const slot of info.comboSlots) {
      const c = (await this.rpc({ combos: { getCombo: slot } })).combos?.getCombo;
      if (c?.keyPositions?.length) combos.set(slot, c);
    }
    this.combos = combos;
    this.rules = info.conditionalLayers;
    this.combosInfo = info;
  }

  /** Device settings. Firmware before phase 5 has none: settings stays null. */
  async loadSettings() {
    try {
      this.settings = (await this.rpc({ settings: { getSettings: true } })).settings?.getSettings ?? null;
    } catch {
      this.settings = null;
    }
  }

  /** Re-reads one behavior's details (name, in use, customized) after a change. */
  async refreshBehavior(id: number) {
    const d = (await this.rpc({ behaviors: { getBehaviorDetails: { behaviorId: id } } })).behaviors?.getBehaviorDetails;
    if (d) this.behaviors = new Map(this.behaviors).set(id, d);
  }

  /** A behavior's name for people: the one given in the app, else the firmware's. */
  behaviorName = (b: BehaviorDetails | undefined): string => (b ? b.name || b.displayName || b.label : "?");

  /** A layer's name for people: its own name, else "Base" or "Layer n". */
  layerName = (id: number): string => {
    const layers = this.keymap?.layers ?? [];
    const index = layers.findIndex((l) => l.id === id);
    const name = layers[index]?.name?.trim();
    if (name) return name;
    return index <= 0 ? (index === 0 ? "Base" : `Layer ${id}`) : `Layer ${index}`;
  };

  /** Legends of every key on the layer at `index`; transparent keys show what they fall to. */
  legends(index: number): (Legend & { fallsThrough: boolean })[] {
    const layers = this.keymap?.layers ?? [];
    const ctx = { behaviors: this.behaviors, chars: this.chars, layerName: this.layerName };
    const layer = layers[index];
    if (!layer) return [];
    return layer.bindings.map((binding, pos) => {
      const own = legendFor(binding, ctx);
      if (own.kind !== "trans") return { ...own, fallsThrough: false };
      // The first lower layer with something on this key (active or not: the default picture).
      for (let i = index - 1; i >= 0; i--) {
        const below = legendFor(layers[i].bindings[pos], ctx);
        if (below.kind !== "trans") return { ...below, fallsThrough: true, description: `Falls through to ${this.layerName(layers[i].id)}: ${below.description}` };
      }
      return { ...own, fallsThrough: true };
    });
  }

  /** Index (in keymap.layers) of the highest active layer: what the keys do right now. */
  get topLayerIndex(): number {
    const layers = this.keymap?.layers ?? [];
    for (let i = layers.length - 1; i >= 0; i--) {
      if (this.activeLayers & (1 << layers[i].id)) return i;
    }
    return 0;
  }

  #onNotification(n: Notification) {
    if (n.keymap?.unsavedChangesStatusChanged !== undefined) this.unsaved = n.keymap.unsavedChangesStatusChanged;
    const live = n.live;
    if (!live) return;
    if (live.position) {
      if (live.position.pressed) this.pressed.add(live.position.position);
      else this.pressed.delete(live.position.position);
    } else if (live.activeLayers !== undefined) {
      this.activeLayers = live.activeLayers;
    } else if (live.keycode) {
      this.#onKeycode(live.keycode);
    } else if (live.battery && this.status) {
      const half = live.battery.right ? this.status.right : this.status.left;
      if (half) {
        half.batteryPercent = live.battery.percent;
        half.batteryMillivolts = live.battery.millivolts ?? 0;
      }
    }
  }

  #onKeycode(k: { usagePage: number; keycode: number; pressed: boolean; implicitModifiers: number }) {
    if (k.usagePage !== 7) return;
    if (k.keycode >= 0xe0 && k.keycode <= 0xe7) {
      const bit = 1 << (k.keycode - 0xe0);
      this.modifiers = k.pressed ? this.modifiers | bit : this.modifiers & ~bit;
      return;
    }
    if (!k.pressed) return;
    const mods = this.modifiers | k.implicitModifiers;
    let text = this.typed;
    if (k.keycode === 0x2a) text = text.slice(0, -1);
    else if (k.keycode === 0x28 || k.keycode === 0x58) text += "⏎";
    else text += typedChar(usageOf(k.keycode).id, mods, this.chars);
    this.typed = text.slice(-TYPED_LENGTH);
  }

  #stopPolling() {
    clearInterval(this.#timer);
    this.#timer = undefined;
  }
}

export const keyboard = new Keyboard();
