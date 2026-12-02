// Stand-in for the C# host when the web app runs in a normal browser: sample data close to the
// real keyboard (its physical layout, keymap and behaviors, EurKEY characters) and a loop of
// live events, so the UI can be styled without the app or the keyboard.

import type { Host } from "./host";
import eurkey from "./eurkey.json";
import keymapFile from "../../../../config/eyelash_sofle.keymap?raw";
import confFile from "../../../../config/eyelash_sofle.conf?raw";
import { EXTRA_BEHAVIORS, createMockConfigs } from "./mockBehaviors";
import { createMockCombos } from "./mockCombos";
import { createMockSettings } from "./mockSettings";
import type {
  BehaviorDetails,
  DeviceInfo,
  DeviceStatus,
  Keymap,
  KeyboardLayoutInfo,
  KeyPhysicalAttrs,
  Notification,
  ParameterValue,
  Request,
} from "./types";

// boards/eyelash/eyelash_sofle/eyelash_sofle-layouts.dtsi: x, y, rotation, rx, ry.
const COLX = [0, 100, 200, 300, 400, 500, -1, 1050, 1150, 1250, 1350, 1450, 1550];
const COLY = [50, 50, 12, 0, 12, 12, -1, 12, 12, 0, 12, 50, 50];
const CENTER = [[775, 12], [775, 212], [675, 112], [875, 112]];
const ROW4 = [[650, 338, 0, 0, 0], [200, 412, 0, 0, 0], [300, 400, 0, 0, 0], [400, 412, 0, 0, 0],
  [550, 412, 3000, 500, 412], [675, 362, 3000, 500, 412], [775, 112, 0, 0, 0], [875, 362, -3000, 1150, 412],
  [1000, 412, -3000, 1150, 412], [1150, 412, 0, 0, 0], [1250, 400, 0, 0, 0], [1350, 412, 0, 0, 0]];

function physicalKeys(): KeyPhysicalAttrs[] {
  const keys: KeyPhysicalAttrs[] = [];
  const add = (x: number, y: number, r = 0, rx = 0, ry = 0) => keys.push({ width: 100, height: 100, x, y, r, rx, ry });
  for (let row = 0; row < 4; row++)
    for (let c = 0; c < 13; c++) c === 6 ? add(CENTER[row][0], CENTER[row][1]) : add(COLX[c], COLY[c] + row * 100);
  for (const [x, y, r, rx, ry] of ROW4) add(x, y, r, rx, ry);
  return keys;
}

const hid: ParameterValue = { name: "Key", hidUsage: { keyboardMax: 255, consumerMax: 1023 } };
const layerParam: ParameterValue = { name: "Layer", layerId: {} };
const constants = (names: string[]): ParameterValue[] => names.map((name, i) => ({ name, constant: i }));

const BEHAVIORS: BehaviorDetails[] = [
  { id: 1, label: "kp", type: "behavior-key-press", displayName: "Key Press", metadata: [{ param1: [hid], param2: [] }] },
  { id: 2, label: "trans", type: "behavior-transparent", displayName: "Transparent", metadata: [] },
  { id: 3, label: "none", type: "behavior-none", displayName: "None", metadata: [] },
  { id: 4, label: "mo", type: "behavior-momentary-layer", displayName: "Momentary Layer", metadata: [{ param1: [layerParam], param2: [] }] },
  { id: 5, label: "tog", type: "behavior-toggle-layer", displayName: "Toggle Layer", metadata: [{ param1: [layerParam], param2: [] }] },
  { id: 6, label: "hm_l", type: "behavior-hold-tap", displayName: "homerow_mods_left", metadata: [{ param1: [hid], param2: [hid] }] },
  { id: 7, label: "hm_r", type: "behavior-hold-tap", displayName: "homerow_mods_right", metadata: [{ param1: [hid], param2: [hid] }] },
  { id: 8, label: "hm_shift_l", type: "behavior-hold-tap", displayName: "hm_shift_l", metadata: [{ param1: [hid], param2: [hid] }] },
  { id: 9, label: "hm_shift_r", type: "behavior-hold-tap", displayName: "hm_shift_r", metadata: [{ param1: [hid], param2: [hid] }] },
  { id: 10, label: "hm_ctrl_l", type: "behavior-hold-tap", displayName: "hm_ctrl_l", metadata: [{ param1: [hid], param2: [hid] }] },
  { id: 11, label: "uuml", type: "behavior-mod-morph", displayName: "UUML", metadata: [] },
  { id: 12, label: "auml", type: "behavior-mod-morph", displayName: "AUML", metadata: [] },
  { id: 13, label: "rgb_ug", type: "behavior-rgb-underglow", displayName: "Underglow",
    metadata: [{ param1: constants(["Toggle On/Off", "Turn On", "Turn OFF", "Hue Up", "Hue Down", "Saturation Up", "Saturation Down", "Brightness Up", "Brightness Down", "Speed Up", "Speed Down", "Next Effect", "Previous Effect", "Battery"]), param2: [] }] },
  { id: 14, label: "bootloader", type: "behavior-reset", displayName: "Bootloader", metadata: [] },
  { id: 15, label: "ble_dfu", type: "behavior-reset", displayName: "Bluetooth DFU", metadata: [] },
  { id: 16, label: "bat_text", type: "behavior-battery-text", displayName: "Battery Text", metadata: [] },
  { id: 17, label: "bt", type: "behavior-bluetooth", displayName: "Bluetooth",
    metadata: [{ param1: constants(["Clear All", "Next Profile", "Previous Profile", "Select Profile"]), param2: [] }] },
  { id: 18, label: "mt", type: "behavior-hold-tap", displayName: "Mod-Tap", metadata: [{ param1: [hid], param2: [hid] }] },
  { id: 19, label: "caps_word", type: "behavior-caps-word", displayName: "Caps Word", metadata: [] },
  { id: 20, label: "inc_dec_kp", type: "behavior-sensor-rotate-var", displayName: "enc_key_press", metadata: [] },
  { id: 21, label: "to", type: "behavior-to-layer", displayName: "To Layer", metadata: [{ param1: [layerParam], param2: [] }] },
  { id: 22, label: "sl", type: "behavior-sticky-key", displayName: "Sticky Layer", metadata: [{ param1: [layerParam], param2: [] }] },
  { id: 23, label: "lt", type: "behavior-hold-tap", displayName: "Layer-Tap", metadata: [{ param1: [layerParam], param2: [hid] }] },
  { id: 24, label: "sk", type: "behavior-sticky-key", displayName: "Sticky Key", metadata: [{ param1: [hid], param2: [] }] },
  { id: 25, label: "key_repeat", type: "behavior-key-repeat", displayName: "Key Repeat", metadata: [] },
  { id: 26, label: "out", type: "behavior-outputs", displayName: "Output Selection",
    metadata: [{ param1: constants(["Toggle Outputs", "USB Output", "BLE Output"]), param2: [] }] },
  { id: 27, label: "gresc", type: "behavior-mod-morph", displayName: "Grave/Escape", metadata: [] },
  { id: 28, label: "eszett", type: "behavior-macro", displayName: "ESZETT", metadata: [] },
];

// ZMK key names used by config/eyelash_sofle.keymap -> HID usage (page 7 unless noted).
const U: Record<string, number> = {
  GRAVE: 0x35, BSPC: 0x2a, CAPS: 0x39, BSLH: 0x31, TAB: 0x2b, SEMI: 0x33, APOS: 0x34, ESC: 0x29, COMMA: 0x36,
  DOT: 0x37, FSLH: 0x38, DEL: 0x4c, SPACE: 0x2c, ENTER: 0x28, MINUS: 0x2d, EQUAL: 0x2e, HOME: 0x4a, END: 0x4d,
  UP: 0x52, DOWN: 0x51, LEFT: 0x50, RIGHT: 0x4f, PG_UP: 0x4b, LBKT: 0x2f, RBKT: 0x30,
  LCTRL: 0xe0, LSHFT: 0xe1, LALT: 0xe2, LGUI: 0xe3, RCTRL: 0xe4, RSHFT: 0xe5, RALT: 0xe6, RGUI: 0xe7,
  C_MUTE: (12 << 16) | 0xe2,
  LPAR: (0x02 << 24) | 0x26, RPAR: (0x02 << 24) | 0x27, LBRC: (0x02 << 24) | 0x2f, RBRC: (0x02 << 24) | 0x30,
  TILDE: (0x02 << 24) | 0x35, UNDER: (0x02 << 24) | 0x2d, PLUS: (0x02 << 24) | 0x2e, COLON: (0x02 << 24) | 0x33,
};
for (let i = 0; i < 26; i++) U[String.fromCharCode(65 + i)] = 4 + i;
for (let i = 1; i <= 9; i++) U[`N${i}`] = 0x1d + i;
U.N0 = 0x27;
for (let i = 1; i <= 12; i++) U[`F${i}`] = 0x39 + i;
for (let i = 1; i <= 9; i++) U[`KP${i}`] = 0x58 + i;
U.KP0 = 0x62;

const LABEL_ID = new Map(BEHAVIORS.map((b) => [b.label, b.id]));
const RGB = ["RGB_TOG", "RGB_ON", "RGB_OFF", "RGB_HUI", "RGB_HUD", "RGB_SAI", "RGB_SAD", "RGB_BRI", "RGB_BRD", "RGB_SPI", "RGB_SPD", "RGB_EFF", "RGB_EFR", "RGB_BAT"];

/** "kp A", "hm_l LGUI A", "mo 1", "trans" -> binding. */
function bind(text: string) {
  const [label, a, b] = text.split(" ");
  const value = (p?: string) => (p === undefined ? 0 : /^\d+$/.test(p) ? Number(p) : RGB.includes(p) ? RGB.indexOf(p) : U[p] ?? 0);
  return { behaviorId: LABEL_ID.get(label) ?? 3, param1: value(a), param2: value(b) };
}

const rows = (text: string) => text.trim().split(/\s*,\s*/).map(bind);

const VOLUME = { behaviorId: 20, param1: (12 << 16) | 0xe9, param2: (12 << 16) | 0xea };
const NO_SENSOR = { behaviorId: 0, param1: 0, param2: 0 };

const STOCK: Keymap = {
  availableLayers: 4,
  maxLayerNameLength: 20,
  layers: [
    { id: 0, name: "LAYER0", bindings: rows(`
      kp GRAVE, kp N1, kp N2, kp N3, kp N4, kp N5, kp UP, kp N6, kp N7, kp N8, kp N9, kp N0, kp BSPC,
      kp CAPS, kp Q, kp W, kp E, kp R, kp T, kp DOWN, kp Y, kp U, kp I, kp O, kp P, kp BSLH,
      kp TAB, hm_l LGUI A, hm_l LALT S, hm_shift_l LSHFT D, hm_ctrl_l LCTRL F, kp G, kp LEFT, kp H, hm_r RCTRL J, hm_shift_r RSHFT K, hm_r LALT L, hm_r RGUI SEMI, kp APOS,
      kp ESC, kp Z, kp X, kp C, kp V, kp B, kp RIGHT, kp N, kp M, kp COMMA, kp DOT, kp FSLH, kp DEL,
      kp C_MUTE, kp RALT, kp HOME, kp END, kp SPACE, mo 1, kp ENTER, mo 2, kp SPACE, kp ENTER, kp MINUS, kp EQUAL`), sensorBindings: [VOLUME] },
    { id: 1, name: "layer1", bindings: rows(`
      kp F1, kp F2, kp F3, kp F4, kp F5, kp F6, kp F6, kp F7, kp F8, kp F9, kp F10, kp F11, kp F12,
      trans, kp GRAVE, kp F6, kp F6, kp F6, kp F6, kp F6, kp PG_UP, kp KP7, kp KP8, kp KP9, kp F11, uuml,
      trans, kp LGUI, kp LALT, kp LSHFT, kp LCTRL, kp F6, kp F6, kp LPAR, hm_r RCTRL KP4, hm_shift_r RSHFT KP5, hm_r RALT KP6, kp RGUI, auml,
      trans, rgb_ug RGB_OFF, rgb_ug RGB_ON, rgb_ug RGB_BAT, trans, rgb_ug RGB_SPI, kp F6, kp RPAR, kp KP1, kp KP2, kp KP3, kp F12, kp DEL,
      kp C_MUTE, trans, trans, trans, trans, trans, kp F6, kp LBKT, kp RBKT, kp LBRC, kp KP0, kp RBRC`), sensorBindings: [NO_SENSOR] },
    { id: 2, name: "", bindings: rows(`
      kp TILDE, trans, trans, trans, trans, trans, kp F6, kp F6, kp F7, kp F8, kp F9, kp F10, trans,
      trans, trans, trans, kp UP, trans, trans, kp F6, trans, trans, kp F11, kp F12, kp UNDER, kp PLUS,
      trans, bat_text, kp LEFT, kp DOWN, kp RIGHT, trans, kp F6, trans, kp LCTRL, kp LSHFT, kp LALT, kp RGUI, kp RBKT,
      trans, trans, trans, trans, trans, trans, kp F6, trans, trans, trans, trans, trans, trans,
      bat_text, trans, trans, trans, trans, trans, kp F6, trans, trans, trans, trans, trans`), sensorBindings: [NO_SENSOR] },
    { id: 3, name: "gaming", bindings: rows(`
      kp GRAVE, kp N1, kp N2, kp N3, kp N4, kp N5, kp UP, kp N6, kp N7, kp N8, kp N9, kp N0, kp BSPC,
      kp TAB, kp Q, kp W, kp E, kp R, kp T, kp DOWN, kp Y, kp U, kp UP, kp O, kp P, kp BSLH,
      kp LSHFT, kp A, kp S, kp D, kp F, kp G, kp LEFT, kp H, kp LEFT, kp DOWN, kp RIGHT, kp COLON, kp APOS,
      kp ESC, kp Z, kp X, kp C, kp V, kp B, kp RIGHT, kp N, kp M, kp COMMA, kp DOT, kp FSLH, kp DEL,
      kp C_MUTE, kp LCTRL, kp LGUI, kp LALT, kp SPACE, mo 1, kp ENTER, mo 2, kp SPACE, kp ENTER, kp MINUS, kp EQUAL`), sensorBindings: [VOLUME] },
    { id: 4, name: "system", bindings: rows(`
      bootloader, ble_dfu, trans, trans, trans, trans, trans, trans, trans, trans, trans, ble_dfu, bootloader,
      trans, trans, trans, trans, trans, trans, trans, trans, trans, trans, trans, trans, trans,
      trans, trans, trans, trans, trans, trans, trans, trans, trans, trans, trans, trans, trans,
      trans, trans, trans, trans, trans, trans, trans, trans, trans, trans, trans, trans, trans,
      trans, trans, trans, trans, trans, trans, trans, trans, trans, trans, trans, trans`), sensorBindings: [NO_SENSOR] },
  ],
};

// A loop of live events: typing, a home-row Shift, both layer thumbs (System through the layer
// rule), AltGr+A. [delay ms, notification]
type Step = [number, Notification];
const pos = (position: number, pressed: boolean): Step => [pressed ? 90 : 160, { live: { position: { position, pressed } } }];
const kc = (keycode: number, pressed: boolean): Step => [0, { live: { keycode: { usagePage: 7, keycode, pressed, implicitModifiers: 0 } } }];
const layers = (mask: number): Step => [0, { live: { activeLayers: mask } }];
const tap = (p: number, code: number): Step[] => [pos(p, true), kc(code, true), pos(p, false), kc(code, false)];
const SCRIPT: Step[] = [
  ...tap(33, 0x0b), ...tap(15, 0x08), ...tap(36, 0x0f), ...tap(36, 0x0f), ...tap(23, 0x12), ...tap(60, 0x2c),
  pos(29, true), [250, { live: {} }], kc(0xe1, true), ...tap(21, 0x18), kc(0xe1, false), pos(29, false),
  pos(57, true), layers(0b11), ...tap(47, 0x59), ...tap(48, 0x5a), pos(59, true), layers(0b10111), [700, { live: {} }],
  pos(59, false), pos(57, false), layers(0b1),
  pos(53, true), kc(0xe6, true), ...tap(27, 0x04), kc(0xe6, false), pos(53, false), ...tap(60, 0x2c), [900, { live: {} }],
];

const clone = <T>(v: T): T => JSON.parse(JSON.stringify(v));
const EMPTY = () => Array.from({ length: 64 }, () => bind("trans"));
/** Free slots (status = "reserved" in the keymap file): ids 5 to 8. */
const SLOTS = new Map([5, 6, 7, 8].map((id) => [id, { id, name: "", bindings: EMPTY(), sensorBindings: [NO_SENSOR] }]));

/** Keymap requests against `state` (what the keyboard does now) and `saved` (its flash). */
function createMockKeymap() {
  let saved = { keymap: clone(STOCK), slots: clone([...SLOTS.values()]) };
  let state = clone(saved);
  let unsaved = false;
  const all = () => [...state.keymap.layers, ...state.slots];
  const byId = (id: number) => all().find((l) => l.id === id);

  return (req: NonNullable<Request["keymap"]>): object | undefined => {
    if (req.getKeymap) return { getKeymap: clone(state.keymap) };
    if (req.checkUnsavedChanges) return { checkUnsavedChanges: unsaved };
    if (req.setLayerBinding) {
      const l = byId(req.setLayerBinding.layerId);
      if (!l || !l.bindings[req.setLayerBinding.keyPosition]) return { setLayerBinding: "SET_LAYER_BINDING_RESP_INVALID_LOCATION" };
      l.bindings[req.setLayerBinding.keyPosition] = clone(req.setLayerBinding.binding);
      unsaved = true;
      return { setLayerBinding: "SET_LAYER_BINDING_RESP_OK" };
    }
    if (req.setSensorBinding) {
      const l = byId(req.setSensorBinding.layerId);
      if (!l) return { setSensorBinding: "SET_LAYER_BINDING_RESP_INVALID_LOCATION" };
      l.sensorBindings[req.setSensorBinding.sensorIndex] = clone(req.setSensorBinding.binding);
      unsaved = true;
      return { setSensorBinding: "SET_LAYER_BINDING_RESP_OK" };
    }
    if (req.setLayerProps) {
      const l = byId(req.setLayerProps.layerId);
      if (!l) return { setLayerProps: "SET_LAYER_PROPS_RESP_ERR_INVALID_ID" };
      if (req.setLayerProps.name) l.name = req.setLayerProps.name;
      unsaved = true;
      return { setLayerProps: "SET_LAYER_PROPS_RESP_OK" };
    }
    if (req.addLayer) {
      const layer = state.slots.shift();
      if (!layer) return { addLayer: { err: "ADD_LAYER_ERR_NO_SPACE" } };
      state.keymap.layers.push(layer);
      state.keymap.availableLayers--;
      unsaved = true;
      return { addLayer: { ok: { index: state.keymap.layers.length - 1, layer: clone(layer) } } };
    }
    if (req.removeLayer) {
      const [layer] = state.keymap.layers.splice(req.removeLayer.layerIndex, 1);
      if (!layer) return { removeLayer: { err: "REMOVE_LAYER_ERR_INVALID_INDEX" } };
      state.slots.unshift(layer);
      state.keymap.availableLayers++;
      unsaved = true;
      return { removeLayer: { ok: {} } };
    }
    if (req.restoreLayer) {
      const i = state.slots.findIndex((l) => l.id === req.restoreLayer!.layerId);
      if (i < 0) return { restoreLayer: { err: "RESTORE_LAYER_ERR_INVALID_ID" } };
      const [layer] = state.slots.splice(i, 1);
      state.keymap.layers.splice(req.restoreLayer.atIndex, 0, layer);
      state.keymap.availableLayers--;
      unsaved = true;
      return { restoreLayer: { ok: clone(layer) } };
    }
    if (req.moveLayer) {
      const [layer] = state.keymap.layers.splice(req.moveLayer.startIndex, 1);
      state.keymap.layers.splice(req.moveLayer.destIndex, 0, layer);
      unsaved = true;
      return { moveLayer: { ok: clone(state.keymap) } };
    }
    if (req.saveChanges) {
      saved = clone(state);
      unsaved = false;
      return { saveChanges: { ok: true } };
    }
    if (req.discardChanges) {
      state = clone(saved);
      unsaved = false;
      return { discardChanges: true };
    }
    return undefined;
  };
}

/** Core reset: back to the stock keymap. */
let resetKeymap = createMockKeymap();
let mockKeymap = resetKeymap;
const mockConfigs = createMockConfigs();
const ALL_BEHAVIORS = [...BEHAVIORS, ...EXTRA_BEHAVIORS];
const mockCombos = createMockCombos(5, (id) => ALL_BEHAVIORS.some((b) => b.id === id));
const mockSettings = createMockSettings();

export function createMockHost(): Host {
  const handlers = new Map<string, ((data: unknown) => void)[]>();
  const emit = (event: string, data: unknown) => handlers.get(event)?.forEach((h) => h(data));
  let connected = false;
  let subscribed = false;
  let left = 73;
  const right = 100;
  let step = 0;

  const info: DeviceInfo = {
    protocolVersion: 1,
    name: "Eyelash Sofle",
    serialNumber: "uzh00Z1MvSw=",
    left: { zmkVersion: "0.3.0", commit: "84f6add5bc6a" },
    right: { zmkVersion: "", commit: "84f6add5bc6a" },
  };

  const status = (): DeviceStatus => ({
    left: { connected: true, batteryPercent: left, batteryMillivolts: Math.round(3450 + left * 7.5) },
    right: { connected: true, batteryPercent: right, batteryMillivolts: Math.round(3450 + right * 7.5) },
    output: "OUTPUT_USB",
    bleProfile: 0,
    bleProfileConnected: true,
    usbPowered: true,
  });

  const delay = (ms: number) => new Promise((r) => setTimeout(r, ms));

  const play = () => {
    if (!connected || !subscribed) return;
    const [wait, n] = SCRIPT[step];
    step = (step + 1) % SCRIPT.length;
    if (n.live && Object.keys(n.live).length) emit("notification", n);
    setTimeout(play, Math.max(wait, 40));
  };

  return {
    isMock: true,
    async call<T>(method: string, params?: unknown): Promise<T> {
      if (method === "keyboardLayout") return eurkey as KeyboardLayoutInfo as T;
      if (method === "readKeymapFile") return { path: "config/eyelash_sofle.keymap (mock: the repo's file)", text: keymapFile } as T;
      if (method === "readConfFile") return { path: "config/eyelash_sofle.conf (mock: the repo's file)", text: confFile } as T;
      if (method === "writeConfFile" || method === "writeKeymapFile") {
        console.log((params as { text: string }).text);
        return { path: "the browser console (mock)" } as T;
      }
      if (method === "firmwareInfo") return { repo: "C:\\Code\\zmk-sofle (mock)", head: "37560c2f1a2b", left: new Date().toISOString(), right: new Date().toISOString() } as T;
      if (method === "startUpdate") {
        // A short, made-up run of build.ps1 and update.ps1.
        const p = params as { build: boolean; half: string };
        const script: [number, string, unknown][] = [];
        const at = (ms: number, event: string, data: unknown) => script.push([ms, event, data]);
        let t = 200;
        if (p.build) {
          at(t, "updateStep", { step: "Build" });
          for (const l of ["Building eyelash_sofle_right ...", "Memory region  FLASH: 205 KB", "Building eyelash_sofle_studio_leftt ...", "Memory region  FLASH: 340 KB", "Done."])
            at((t += 500), "updateOutput", { line: l });
        }
        at((t += 300), "updateStep", { step: "Update" });
        for (const h of p.half === "both" ? ["right", "left"] : [p.half]) {
          for (const l of [`== ${h} half`, "Putting it into Bluetooth update mode ...", "Uploading 340 KB ... 100%", `Done: ${h[0].toUpperCase()}${h.slice(1)} half restarted with the new firmware.`])
            at((t += 600), "updateOutput", { line: l });
        }
        at((t += 400), "updateOutput", { line: "Log: C:\\Users\\you\\AppData\\Local\\zmk-sofle\\logs\\update-mock.log" });
        at((t += 200), "updateDone", { ok: true, cancelled: false, error: null });
        for (const [ms, event, data] of script) setTimeout(() => emit(event, data), ms);
        return undefined as T;
      }
      if (method === "cancelUpdate") return undefined as T;
      await delay(method === "connect" ? 700 : 20);
      switch (method) {
        case "connect":
          connected = true;
          return { description: "USB (COM10) · mock data" } as T;
        case "connection":
          return { connected, description: connected ? "USB (COM10) · mock data" : null } as T;
        case "disconnect":
          connected = false;
          subscribed = false;
          return undefined as T;
        case "rpc": {
          if (!connected) throw new Error("Not connected.");
          const req = (params as { request: Request }).request;
          left = Math.max(5, left - (Math.random() < 0.05 ? 1 : 0));
          if (req.device?.getInfo) return { requestId: 0, device: { getInfo: info } } as T;
          if (req.device?.getStatus) return { requestId: 0, device: { getStatus: status() } } as T;
          if (req.keymap?.getPhysicalLayouts)
            return { requestId: 0, keymap: { getPhysicalLayouts: { activeLayoutIndex: 0, layouts: [{ name: "Default", keys: physicalKeys() }] } } } as T;
          if (req.core?.resetSettings) {
            resetKeymap = createMockKeymap();
            mockKeymap = resetKeymap;
            mockConfigs.reset();
            mockCombos.reset();
            mockSettings.reset();
            return { requestId: 0, core: { resetSettings: true } } as T;
          }
          if (req.keymap?.saveChanges) {
            mockConfigs.save();
            mockCombos.save();
            mockSettings.save();
          }
          if (req.keymap?.discardChanges) {
            mockConfigs.discard();
            mockCombos.discard();
            mockSettings.discard();
          }
          if (req.keymap?.checkUnsavedChanges) {
            const answer = mockKeymap(req.keymap) as { checkUnsavedChanges: boolean };
            return { requestId: 0, keymap: { checkUnsavedChanges: answer.checkUnsavedChanges || mockConfigs.unsaved || mockCombos.unsaved || mockSettings.unsaved } } as T;
          }
          if (req.combos) {
            const unsaved = () => setTimeout(() => emit("notification", { keymap: { unsavedChangesStatusChanged: true } }), 0);
            return { requestId: 0, combos: mockCombos.handle(req.combos, unsaved) } as T;
          }
          if (req.settings) {
            const unsaved = () => setTimeout(() => emit("notification", { keymap: { unsavedChangesStatusChanged: true } }), 0);
            return { requestId: 0, settings: mockSettings.handle(req.settings, unsaved) } as T;
          }
          if (req.keymap && !req.keymap.getPhysicalLayouts) {
            const answer = mockKeymap(req.keymap);
            if (answer) return { requestId: 0, keymap: answer } as T;
          }
          if (req.behaviors?.listAllBehaviors) return { requestId: 0, behaviors: { listAllBehaviors: { behaviors: ALL_BEHAVIORS.map((b) => b.id) } } } as T;
          if (req.behaviors?.getBehaviorDetails) {
            const d = ALL_BEHAVIORS.find((b) => b.id === req.behaviors!.getBehaviorDetails!.behaviorId);
            return { requestId: 0, behaviors: { getBehaviorDetails: d && mockConfigs.details(d) } } as T;
          }
          if (req.behaviors?.getConfig) {
            const c = mockConfigs.get(req.behaviors.getConfig.behaviorId, !!req.behaviors.getConfig.defaults);
            if (!c) throw new Error("ERROR: generic");
            return { requestId: 0, behaviors: { getConfig: c } } as T;
          }
          if (req.behaviors?.setConfig) {
            const code = mockConfigs.set(req.behaviors.setConfig.behaviorId, req.behaviors.setConfig.config);
            if (code.endsWith("_OK")) setTimeout(() => emit("notification", { keymap: { unsavedChangesStatusChanged: true } }), 0);
            return { requestId: 0, behaviors: { setConfig: code } } as T;
          }
          if (req.live) {
            const was = subscribed;
            subscribed = !!req.live.subscribe;
            if (subscribed && !was) setTimeout(play, 800);
            return { requestId: 0, live: { subscribe: { activeLayers: 1 } } } as T;
          }
          throw new Error("The mock host does not know this request.");
        }
        default:
          throw new Error(`Unknown host method ${method}`);
      }
    },
    on(event, handler) {
      handlers.set(event, [...(handlers.get(event) ?? []), handler]);
    },
  };
}
