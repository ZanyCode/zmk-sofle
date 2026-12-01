// Keymap editing. Every change goes to the keyboard at once (it works right away, in RAM) and onto
// an undo stack; Save writes the changes to the keyboard's flash, Discard returns to the saved
// state, Reset to firmware defaults returns to the keymap the firmware was built with.
// Layers are referred to by id (stable), not by their position in the list.

import { keyboard } from "./keyboard.svelte";
import type { BehaviorConfig, BehaviorDetails, Binding, Combo, CombosResult, ConditionalLayer, KeymapRequest, KeymapResponse, Layer, Settings, SettingsResult } from "./types";
import { usesOf } from "./behaviors";

interface Op {
  label: string;
  undo: () => Promise<void>;
  redo: () => Promise<void>;
}

export interface BindingChange {
  layerId: number;
  position: number;
  binding: Binding;
}

const OK = "SET_LAYER_BINDING_RESP_OK";

const sameBinding = (a: Binding | undefined, b: Binding | undefined) =>
  !!a && !!b && a.behaviorId === b.behaviorId && a.param1 >>> 0 === b.param1 >>> 0 && a.param2 >>> 0 === b.param2 >>> 0;

export const copyBinding = (b: Binding): Binding => ({ behaviorId: b.behaviorId, param1: b.param1 >>> 0, param2: b.param2 >>> 0 });

function explain(code: string | undefined): string {
  switch (code) {
    case "SET_LAYER_BINDING_RESP_INVALID_LOCATION":
      return "The keyboard has no such key or layer.";
    case "SET_LAYER_BINDING_RESP_INVALID_BEHAVIOR":
      return "The keyboard does not know this behavior.";
    case "SET_LAYER_BINDING_RESP_INVALID_PARAMETERS":
      return "The keyboard refused these parameters for the behavior.";
    default:
      return `The keyboard refused the change (${code ?? "no answer"}).`;
  }
}

export const cloneConfig = (c: BehaviorConfig): BehaviorConfig => JSON.parse(JSON.stringify(c));

function explainConfig(code: string | undefined): string {
  switch (code) {
    case "SET_BEHAVIOR_CONFIG_ERR_IN_USE":
      return "It is still on a key or used by another behavior.";
    case "SET_BEHAVIOR_CONFIG_ERR_LOOP":
      return "That would make the behavior run itself (directly or through another one).";
    case "SET_BEHAVIOR_CONFIG_ERR_UNKNOWN_BEHAVIOR":
      return "It refers to a behavior the keyboard does not have.";
    case "SET_BEHAVIOR_CONFIG_ERR_INVALID":
      return "The keyboard refused these settings (a value out of range, or a key the behavior cannot send).";
    case "SET_BEHAVIOR_CONFIG_ERR_NOT_CONFIGURABLE":
      return "This behavior cannot be changed without a firmware update.";
    default:
      return `The keyboard refused the change (${code ?? "no answer"}).`;
  }
}

export const cloneCombo = (c: Combo): Combo => ({
  slot: c.slot,
  name: c.name ?? "",
  keyPositions: [...(c.keyPositions ?? [])],
  binding: copyBinding(c.binding ?? { behaviorId: 0, param1: 0, param2: 0 }),
  timeoutMs: c.timeoutMs ?? 50,
  requirePriorIdleMs: c.requirePriorIdleMs ?? -1,
  layers: (c.layers ?? 0) >>> 0,
  slowRelease: !!c.slowRelease,
});

const sameCombo = (a: Combo, b: Combo) => JSON.stringify(cloneCombo(a)) === JSON.stringify(cloneCombo(b));

const cloneRules = (rules: ConditionalLayer[]): ConditionalLayer[] =>
  rules.map((r) => ({ ifLayers: (r.ifLayers ?? 0) >>> 0, thenLayer: r.thenLayer ?? 0 }));

function explainCombo(code: CombosResult | undefined): string {
  switch (code) {
    case "SET_ERR_INVALID":
      return "The keyboard refused this (a combo needs at least two different keys; times and layers must be valid; a rule cannot turn on one of its own layers).";
    case "SET_ERR_UNKNOWN_BEHAVIOR":
      return "The keyboard does not know this behavior.";
    case "SET_ERR_NO_SLOT":
      return "No room left on the keyboard for another one.";
    default:
      return `The keyboard refused the change (${code ?? "no answer"}).`;
  }
}

class Editor {
  busy = $state(false);
  error = $state<string | null>(null);
  #undo = $state<Op[]>([]);
  #redo = $state<Op[]>([]);
  #queue: Promise<unknown> = Promise.resolve();

  get canUndo() {
    return this.#undo.length > 0;
  }
  get canRedo() {
    return this.#redo.length > 0;
  }
  get undoLabel() {
    return this.#undo.at(-1)?.label;
  }
  get redoLabel() {
    return this.#redo.at(-1)?.label;
  }

  // ---- Behaviors the editor needs by type ----

  behaviorsOfType(...types: string[]): BehaviorDetails[] {
    return [...keyboard.behaviors.values()].filter((b) => types.includes(b.type)).sort((a, b) => a.label.localeCompare(b.label));
  }

  /** First behavior of a type, preferring the label ("kp" over "kt" ...). */
  behavior(type: string, label?: string): BehaviorDetails | undefined {
    const all = this.behaviorsOfType(type);
    return all.find((b) => b.label === label) ?? all[0];
  }

  get transparent(): Binding | undefined {
    const b = this.behavior("behavior-transparent");
    return b && { behaviorId: b.id, param1: 0, param2: 0 };
  }

  get nothing(): Binding | undefined {
    const b = this.behavior("behavior-none");
    return b && { behaviorId: b.id, param1: 0, param2: 0 };
  }

  // ---- Edits ----

  /** One key on one layer. */
  setBinding(layerId: number, position: number, binding: Binding, label = "Change key") {
    return this.setBindings([{ layerId, position, binding }], label);
  }

  /** Several keys as one undo step (copy to all layers, swap, ...). Unchanged keys are skipped. */
  setBindings(changes: BindingChange[], label: string) {
    return this.#run(async () => {
      const before: BindingChange[] = [];
      const after: BindingChange[] = [];
      for (const c of changes) {
        const current = this.#layer(c.layerId).bindings[c.position];
        if (sameBinding(current, c.binding)) continue;
        before.push({ ...c, binding: copyBinding(current) });
        after.push({ ...c, binding: copyBinding(c.binding) });
      }
      if (!after.length) return;
      await this.#applyAll(after);
      this.#push({ label, undo: () => this.#applyAll([...before].reverse()), redo: () => this.#applyAll(after) });
    });
  }

  /** An encoder binding; behaviorId 0 falls through to the layers below. */
  setSensorBinding(layerId: number, sensorIndex: number, binding: Binding, label = "Change knob") {
    return this.#run(async () => {
      const current = this.#layer(layerId).sensorBindings[sensorIndex];
      if (sameBinding(current, binding)) return;
      const before = copyBinding(current ?? { behaviorId: 0, param1: 0, param2: 0 });
      const after = copyBinding(binding);
      await this.#applySensor(layerId, sensorIndex, after);
      this.#push({
        label,
        undo: () => this.#applySensor(layerId, sensorIndex, before),
        redo: () => this.#applySensor(layerId, sensorIndex, after),
      });
    });
  }

  renameLayer(layerId: number, name: string) {
    return this.#run(async () => {
      const before = this.#layer(layerId).name;
      const after = name.trim();
      // The firmware ignores an empty name, so a layer cannot lose its name again.
      if (!after || after === before) return;
      await this.#applyName(layerId, after);
      this.#push({
        label: "Rename layer",
        undo: () => this.#applyName(layerId, before || `Layer ${this.#indexOf(layerId)}`),
        redo: () => this.#applyName(layerId, after),
      });
    });
  }

  /** A new, empty layer at the end. Returns its index. */
  addLayer(copyFrom?: number): Promise<number | undefined> {
    return this.#run(async () => {
      const r = await this.#keymap({ addLayer: {} });
      if (!r.addLayer?.ok) {
        throw new Error(r.addLayer?.err === "ADD_LAYER_ERR_NO_SPACE"
          ? "No free layer slots left. The keymap file reserves them (status = \"reserved\")."
          : `The keyboard could not add a layer (${r.addLayer?.err}).`);
      }
      const { index, layer } = r.addLayer.ok;
      this.#insertLayer(index, layer);
      const id = layer.id;

      // A reused slot keeps what it had before it was removed: start from a clean or copied layer.
      const source = copyFrom === undefined ? undefined : this.#layer(copyFrom);
      const empty = this.transparent!;
      const changes = layer.bindings
        .map((_, position) => ({ layerId: id, position, binding: source ? copyBinding(source.bindings[position]) : empty }))
        .filter((c) => !sameBinding(this.#layer(id).bindings[c.position], c.binding));
      await this.#applyAll(changes);
      const sensors = this.#layer(id).sensorBindings;
      for (let i = 0; i < sensors.length; i++) {
        const want = source?.sensorBindings[i] ?? { behaviorId: 0, param1: 0, param2: 0 };
        if (!sameBinding(sensors[i], want)) await this.#applySensor(id, i, copyBinding(want));
      }
      const max = (keyboard.keymap?.maxLayerNameLength ?? 20) - 1;
      const name = source ? `Copy of ${keyboard.layerName(source.id)}`.slice(0, max) : `Layer ${index}`;
      await this.#applyName(id, name);

      this.#push({
        label: source ? "Duplicate layer" : "New layer",
        undo: () => this.#applyRemove(this.#indexOf(id)),
        redo: () => this.#applyRestore(id, index),
      });
      return index;
    });
  }

  removeLayer(index: number) {
    return this.#run(async () => {
      if (index <= 0) throw new Error("The base layer cannot be removed.");
      const id = keyboard.keymap!.layers[index].id;
      await this.#applyRemove(index);
      this.#push({ label: "Remove layer", undo: () => this.#applyRestore(id, index), redo: () => this.#applyRemove(this.#indexOf(id)) });
    });
  }

  moveLayer(from: number, to: number) {
    return this.#run(async () => {
      const count = keyboard.keymap!.layers.length;
      if (from <= 0 || to <= 0 || to >= count || from === to) return;
      await this.#applyMove(from, to);
      this.#push({ label: "Move layer", undo: () => this.#applyMove(to, from), redo: () => this.#applyMove(from, to) });
    });
  }

  // ---- Behaviors: hold-taps, mod-morphs, macros, tap dances, ... ----

  /** New settings for a configurable behavior (one undo step). */
  setConfig(id: number, config: BehaviorConfig, label = "Change behavior") {
    return this.#run(async () => {
      const current = keyboard.configs.get(id);
      if (!current) throw new Error("This behavior's settings are not loaded.");
      const before = cloneConfig(current);
      const after = cloneConfig(config);
      if (JSON.stringify(before) === JSON.stringify(after)) return;
      await this.#applyConfig(id, after);
      this.#push({ label, undo: () => this.#applyConfig(id, before), redo: () => this.#applyConfig(id, after) });
    });
  }

  /**
   * A new behavior of a type, in a free slot of the firmware. Starts from the slot's defaults, or
   * as a copy of `copyFrom`; `init` adjusts the settings. Returns the new behavior's id.
   */
  createBehavior(type: string, name: string, init?: (c: BehaviorConfig) => void, copyFrom?: number): Promise<number | undefined> {
    return this.#run(async () => {
      const slot = [...keyboard.behaviors.values()].find((b) => b.slot && b.inUse === false && b.type === type);
      if (!slot) {
        throw new Error("No free slot left for this kind of behavior. config/behavior_slots.dtsi has more (needs a firmware update).");
      }
      const freed = await this.#defaults(slot.id);
      const source = copyFrom === undefined ? undefined : keyboard.configs.get(copyFrom);
      const config = cloneConfig(source ?? freed);
      config.name = name;
      config.inUse = true;
      init?.(config);
      await this.#applyConfig(slot.id, config);
      this.#push({
        label: copyFrom === undefined ? "New behavior" : "Duplicate behavior",
        undo: () => this.#applyConfig(slot.id, freed),
        redo: () => this.#applyConfig(slot.id, config),
      });
      return slot.id;
    });
  }

  /** Frees the slot of a behavior created in the app. Refused while a key or behavior uses it. */
  deleteBehavior(id: number) {
    return this.#run(async () => {
      if (!keyboard.behaviors.get(id)?.slot) throw new Error("Only behaviors created in the app can be deleted.");
      const uses = usesOf(id);
      if (uses.length) throw new Error(`Still used by ${uses.slice(0, 3).join(", ")}${uses.length > 3 ? " …" : ""}. Change those first.`);
      const before = cloneConfig(keyboard.configs.get(id)!);
      const freed = await this.#defaults(id);
      await this.#applyConfig(id, freed);
      this.#push({ label: "Delete behavior", undo: () => this.#applyConfig(id, before), redo: () => this.#applyConfig(id, freed) });
    });
  }

  /** Back to the firmware's settings (and name) for one behavior from the keymap file. */
  async resetBehavior(id: number) {
    const defaults = await this.#run(() => this.#defaults(id));
    if (defaults) await this.setConfig(id, defaults, "Reset behavior");
  }

  // ---- Combos and layer rules ----

  /** Changes a combo (one undo step). */
  setCombo(combo: Combo, label = "Change combo") {
    return this.#run(async () => {
      const current = keyboard.combos.get(combo.slot);
      if (!current) throw new Error("This combo is gone.");
      const before = cloneCombo(current);
      const after = cloneCombo(combo);
      if (sameCombo(before, after)) return;
      await this.#applyCombo(after);
      this.#push({ label, undo: () => this.#applyCombo(before), redo: () => this.#applyCombo(after) });
    });
  }

  /** A new combo in a free slot. Returns its slot. */
  addCombo(combo: Omit<Combo, "slot">, label = "New combo"): Promise<number | undefined> {
    return this.#run(async () => {
      const max = keyboard.combosInfo?.maxCombos ?? 0;
      let slot = 0;
      while (slot < max && keyboard.combos.has(slot)) slot++;
      if (slot >= max) throw new Error(`The keyboard has room for ${max} combos, and all are taken.`);
      const after = cloneCombo({ ...combo, slot });
      await this.#applyCombo(after);
      this.#push({ label, undo: () => this.#applyRemoveCombo(slot), redo: () => this.#applyCombo(after) });
      return slot;
    });
  }

  removeCombo(slot: number) {
    return this.#run(async () => {
      const current = keyboard.combos.get(slot);
      if (!current) return;
      const before = cloneCombo(current);
      await this.#applyRemoveCombo(slot);
      this.#push({ label: "Delete combo", undo: () => this.#applyCombo(before), redo: () => this.#applyRemoveCombo(slot) });
    });
  }

  /** Replaces the layer rules (conditional layers). */
  setRules(rules: ConditionalLayer[], label = "Change layer rule") {
    return this.#run(async () => {
      const before = cloneRules(keyboard.rules);
      const after = cloneRules(rules);
      if (JSON.stringify(before) === JSON.stringify(after)) return;
      await this.#applyRules(after);
      this.#push({ label, undo: () => this.#applyRules(before), redo: () => this.#applyRules(after) });
    });
  }

  // ---- Device settings ----

  /** New device settings (both halves; one undo step). */
  setSettings(settings: Settings, label = "Change setting") {
    return this.#run(async () => {
      const current = keyboard.settings?.current;
      if (!current) throw new Error("This firmware has no device settings.");
      const before = { ...current };
      const after = { ...settings };
      if (JSON.stringify(before) === JSON.stringify(after)) return;
      await this.#applySettings(after);
      this.#push({ label, undo: () => this.#applySettings(before), redo: () => this.#applySettings(after) });
    });
  }

  async #applySettings(settings: Settings) {
    const r: SettingsResult | undefined = (await keyboard.rpc({ settings: { setSettings: settings } })).settings?.setSettings;
    if (r !== "SET_OK") throw new Error(r === "SET_ERR_INVALID" ? "The keyboard refused a value out of range." : r === "SET_ERR_NOT_SUPPORTED" ? "The firmware does not have this feature." : `The keyboard refused the settings (${r ?? "no answer"}).`);
    if (keyboard.settings) keyboard.settings = { ...keyboard.settings, current: { ...settings } };
  }

  undo() {
    return this.#run(async () => {
      const op = this.#undo.at(-1);
      if (!op) return;
      await op.undo();
      this.#undo.pop();
      this.#redo.push(op);
      keyboard.unsaved = true;
    });
  }

  redo() {
    return this.#run(async () => {
      const op = this.#redo.at(-1);
      if (!op) return;
      await op.redo();
      this.#redo.pop();
      this.#undo.push(op);
      keyboard.unsaved = true;
    });
  }

  /** Writes the changes to the keyboard's flash: they survive a restart. */
  save() {
    return this.#run(async () => {
      const r = await this.#keymap({ saveChanges: true });
      if (!r.saveChanges?.ok) {
        throw new Error(r.saveChanges?.err === "SAVE_CHANGES_ERR_NO_SPACE"
          ? "The keyboard's settings storage is full."
          : `Saving failed (${r.saveChanges?.err ?? "no answer"}).`);
      }
      keyboard.unsaved = false;
    });
  }

  /** Back to the last saved state; cannot be undone. */
  discard() {
    return this.#run(async () => {
      await this.#keymap({ discardChanges: true });
      await this.#reload();
    });
  }

  /** Deletes the saved keymap changes: back to the keymap the firmware was built with. */
  resetToDefaults() {
    return this.#run(async () => {
      const r = await keyboard.rpc({ core: { resetSettings: true } });
      if (!r.core?.resetSettings) throw new Error("The keyboard could not reset its settings.");
      await this.#reload();
    });
  }

  clearHistory() {
    this.#undo = [];
    this.#redo = [];
  }

  // ---- Internals ----

  #run<T>(work: () => Promise<T>): Promise<T | undefined> {
    const next = this.#queue.then(async () => {
      if (!keyboard.keymap) return undefined;
      this.busy = true;
      this.error = null;
      try {
        return await work();
      } catch (e) {
        this.error = (e as Error).message;
        return undefined;
      } finally {
        this.busy = false;
      }
    });
    this.#queue = next;
    return next;
  }

  #push(op: Op) {
    this.#undo.push(op);
    this.#redo = [];
    keyboard.unsaved = true;
  }

  async #reload() {
    keyboard.keymap = (await keyboard.rpc({ keymap: { getKeymap: true } })).keymap?.getKeymap ?? keyboard.keymap;
    for (const layer of keyboard.keymap?.layers ?? []) layer.sensorBindings ??= [];
    // Behaviors went back too: names, slots in use, settings.
    for (const b of [...keyboard.behaviors.values()]) if (b.configurable) await keyboard.refreshBehavior(b.id);
    await keyboard.loadConfigs();
    await keyboard.loadCombos();
    await keyboard.loadSettings();
    keyboard.unsaved = !!(await this.#keymap({ checkUnsavedChanges: true })).checkUnsavedChanges;
    this.clearHistory();
  }

  async #keymap(request: KeymapRequest): Promise<KeymapResponse> {
    const r = await keyboard.rpc({ keymap: request });
    if (!r.keymap) throw new Error("The keyboard sent no keymap answer.");
    return r.keymap;
  }

  #layer(id: number): Layer {
    const layer = keyboard.keymap?.layers.find((l) => l.id === id);
    if (!layer) throw new Error(`Layer ${id} is gone.`);
    return layer;
  }

  #indexOf(id: number): number {
    const index = keyboard.keymap?.layers.findIndex((l) => l.id === id) ?? -1;
    if (index < 0) throw new Error(`Layer ${id} is gone.`);
    return index;
  }

  async #defaults(id: number): Promise<BehaviorConfig> {
    const c = (await keyboard.rpc({ behaviors: { getConfig: { behaviorId: id, defaults: true } } })).behaviors?.getConfig;
    if (!c) throw new Error("The keyboard sent no settings for this behavior.");
    return { ...c, name: "" };
  }

  async #applyConfig(id: number, config: BehaviorConfig) {
    const r = await keyboard.rpc({ behaviors: { setConfig: { behaviorId: id, config } } });
    const code = r.behaviors?.setConfig;
    if (code !== "SET_BEHAVIOR_CONFIG_OK") throw new Error(explainConfig(code));
    const configs = new Map(keyboard.configs);
    if (config.inUse) configs.set(id, cloneConfig(config));
    else configs.delete(id);
    keyboard.configs = configs;
    await keyboard.refreshBehavior(id);
  }

  async #applyCombo(combo: Combo) {
    const code = (await keyboard.rpc({ combos: { setCombo: combo } })).combos?.setCombo;
    if (code !== "SET_OK") throw new Error(explainCombo(code));
    keyboard.combos = new Map(keyboard.combos).set(combo.slot, cloneCombo(combo));
  }

  async #applyRemoveCombo(slot: number) {
    const code = (await keyboard.rpc({ combos: { removeCombo: slot } })).combos?.removeCombo;
    if (code !== "SET_OK") throw new Error(explainCombo(code));
    const combos = new Map(keyboard.combos);
    combos.delete(slot);
    keyboard.combos = combos;
  }

  async #applyRules(rules: ConditionalLayer[]) {
    const code = (await keyboard.rpc({ combos: { setConditionalLayers: { conditionalLayers: rules } } })).combos?.setConditionalLayers;
    if (code !== "SET_OK") throw new Error(explainCombo(code));
    keyboard.rules = cloneRules(rules);
  }

  async #applyAll(changes: BindingChange[]) {
    for (const c of changes) {
      const r = await this.#keymap({ setLayerBinding: { layerId: c.layerId, keyPosition: c.position, binding: c.binding } });
      if (r.setLayerBinding !== OK) throw new Error(explain(r.setLayerBinding));
      this.#layer(c.layerId).bindings[c.position] = copyBinding(c.binding);
    }
  }

  async #applySensor(layerId: number, sensorIndex: number, binding: Binding) {
    const r = await this.#keymap({ setSensorBinding: { layerId, sensorIndex, binding } });
    if (r.setSensorBinding !== OK) throw new Error(explain(r.setSensorBinding));
    this.#layer(layerId).sensorBindings[sensorIndex] = copyBinding(binding);
  }

  async #applyName(layerId: number, name: string) {
    const r = await this.#keymap({ setLayerProps: { layerId, name } });
    if (r.setLayerProps !== "SET_LAYER_PROPS_RESP_OK") throw new Error(`Renaming failed (${r.setLayerProps}).`);
    this.#layer(layerId).name = name;
  }

  async #applyRemove(index: number) {
    const r = await this.#keymap({ removeLayer: { layerIndex: index } });
    if (!r.removeLayer?.ok) throw new Error(`The keyboard could not remove the layer (${r.removeLayer?.err}).`);
    keyboard.keymap!.layers.splice(index, 1);
    keyboard.keymap!.availableLayers++;
  }

  async #applyRestore(id: number, index: number) {
    const r = await this.#keymap({ restoreLayer: { layerId: id, atIndex: index } });
    if (!r.restoreLayer?.ok) throw new Error(`The keyboard could not restore the layer (${r.restoreLayer?.err}).`);
    this.#insertLayer(index, r.restoreLayer.ok);
  }

  #insertLayer(index: number, layer: Layer) {
    keyboard.keymap!.layers.splice(index, 0, { ...layer, sensorBindings: layer.sensorBindings ?? [] });
    keyboard.keymap!.availableLayers = Math.max(0, keyboard.keymap!.availableLayers - 1);
  }

  async #applyMove(from: number, to: number) {
    const r = await this.#keymap({ moveLayer: { startIndex: from, destIndex: to } });
    if (!r.moveLayer?.ok) throw new Error(`The keyboard could not move the layer (${r.moveLayer?.err}).`);
    keyboard.keymap = r.moveLayer.ok;
  }
}

export const editor = new Editor();
