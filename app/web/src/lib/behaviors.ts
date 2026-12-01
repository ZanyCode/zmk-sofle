// Helpers for the Behaviors and Macros pages: where a behavior is used, and its kind.

import type { BehaviorExport } from "./exportBehaviors";
import { keyboard } from "./keyboard.svelte";
import type { BehaviorConfig, BehaviorDetails, ConfigBinding, KeyboardLayoutInfo } from "./types";

export const HOLD_TAP = "behavior-hold-tap";
export const MOD_MORPH = "behavior-mod-morph";
export const TAP_DANCE = "behavior-tap-dance";
export const STICKY_KEY = "behavior-sticky-key";
export const CAPS_WORD = "behavior-caps-word";
export const KEY_REPEAT = "behavior-key-repeat";
export const isMacro = (b: BehaviorDetails) => b.type.startsWith("behavior-macro");

/** Behaviors nested in a config: hold and tap of a hold-tap, macro steps, ... */
export function nestedIds(c: BehaviorConfig): number[] {
  const ids: number[] = [];
  if (c.holdTap) ids.push(c.holdTap.holdBehaviorId, c.holdTap.tapBehaviorId);
  if (c.modMorph) ids.push(c.modMorph.normal.behaviorId, c.modMorph.morph.behaviorId);
  if (c.macro) for (const s of c.macro.steps) if (s.type === "MACRO_STEP_BEHAVIOR") ids.push(s.binding.behaviorId);
  if (c.tapDance) ids.push(...c.tapDance.bindings.map((b) => b.behaviorId));
  if (c.stickyKey) ids.push(c.stickyKey.behaviorId);
  return ids;
}

/** Keys (per layer) that use a behavior: [{ layer index, positions }]. */
export function keysUsing(id: number): { layer: number; positions: number[] }[] {
  return (keyboard.keymap?.layers ?? [])
    .map((layer, i) => ({
      layer: i,
      positions: layer.bindings.flatMap((b, pos) => (b.behaviorId === id ? [pos] : [])),
    }))
    .filter((u) => u.positions.length > 0);
}

/** Everything that uses a behavior, for people: "Base: A, S", "knob on Layer 1", "macro ä". */
export function usesOf(id: number): string[] {
  const uses: string[] = [];
  const layers = keyboard.keymap?.layers ?? [];
  for (const { layer, positions } of keysUsing(id)) {
    const legends = keyboard.legends(layer);
    const keys = positions.map((p) => legends[p]?.main.replace("\n", " ") || `key ${p}`);
    uses.push(`${keyboard.layerName(layers[layer].id)}: ${keys.slice(0, 6).join(", ")}${keys.length > 6 ? ` +${keys.length - 6}` : ""}`);
  }
  layers.forEach((layer) => {
    if (layer.sensorBindings.some((b) => b.behaviorId === id)) uses.push(`knob on ${keyboard.layerName(layer.id)}`);
  });
  for (const [other, config] of keyboard.configs) {
    if (other !== id && nestedIds(config).includes(id)) uses.push(keyboard.behaviorName(keyboard.behaviors.get(other)));
  }
  for (const combo of keyboard.combos.values()) {
    if (combo.binding.behaviorId === id) uses.push(`combo ${combo.name || combo.slot}`);
  }
  return uses;
}

export const emptyBinding = (): ConfigBinding => ({ behaviorId: 0, param1: 0, param2: 0 });

/** Behaviors a list shows: everything but free slots. */
export const visibleBehaviors = () => [...keyboard.behaviors.values()].filter((b) => b.inUse !== false);

/** Free slots left for a type. */
export const freeSlots = (type: string) => [...keyboard.behaviors.values()].filter((b) => b.slot && b.inUse === false && b.type === type).length;

/** "Hold-tap 2": the first free number for a new behavior's name. */
export function newName(base: string): string {
  const names = new Set(visibleBehaviors().map((b) => keyboard.behaviorName(b)));
  for (let i = 1; ; i++) if (!names.has(`${base} ${i}`)) return `${base} ${i}`;
}

/**
 * Key codes (as &kp takes them: modifiers in the top byte) that type `text` under the Windows
 * layout, and the characters it has no key for.
 */
export function textToKeys(text: string, chars: KeyboardLayoutInfo | null): { keys: number[]; missing: string[] } {
  const byChar = new Map<string, number>();
  // [level, modifiers, dead-level bit]: a dead key types nothing alone, so it is skipped.
  const levels: ["base" | "shift" | "altGr" | "shiftAltGr", number, number][] = [["base", 0, 1], ["shift", 0x02, 2], ["altGr", 0x40, 4], ["shiftAltGr", 0x42, 8]];
  for (const [level, mods, deadBit] of levels) {
    for (const [id, c] of Object.entries(chars?.keys ?? {})) {
      const ch = c[level] as string | undefined;
      if (ch && ch.length === 1 && !(c.dead & deadBit) && !byChar.has(ch)) byChar.set(ch, ((mods << 24) | (7 << 16) | Number(id)) >>> 0);
    }
  }
  byChar.set(" ", (7 << 16) | 0x2c);
  byChar.set("\n", (7 << 16) | 0x28);
  byChar.set("\t", (7 << 16) | 0x2b);
  const keys: number[] = [];
  const missing: string[] = [];
  for (const ch of text.replace(/\r\n/g, "\n")) {
    const k = byChar.get(ch);
    if (k === undefined) missing.push(ch);
    else keys.push(k);
  }
  return { keys, missing: [...new Set(missing)] };
}

/** What Export needs for behaviors: current settings, and the firmware's for changed ones. */
export async function behaviorExportData(): Promise<BehaviorExport> {
  const defaults = new Map<number, BehaviorConfig>();
  for (const b of keyboard.behaviors.values()) {
    if (!b.configurable || !b.customized || b.slot) continue;
    const d = (await keyboard.rpc({ behaviors: { getConfig: { behaviorId: b.id, defaults: true } } })).behaviors?.getConfig;
    if (d) defaults.set(b.id, { ...d, name: "" });
  }
  return { configs: keyboard.configs, defaults };
}
