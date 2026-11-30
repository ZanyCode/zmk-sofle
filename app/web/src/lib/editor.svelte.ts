// Keymap editing. Every change goes to the keyboard at once (it works right away, in RAM) and onto
// an undo stack; Save writes the changes to the keyboard's flash, Discard returns to the saved
// state, Reset to firmware defaults returns to the keymap the firmware was built with.
// Layers are referred to by id (stable), not by their position in the list.

import { keyboard } from "./keyboard.svelte";
import type { BehaviorDetails, Binding, KeymapRequest, KeymapResponse, Layer } from "./types";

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
