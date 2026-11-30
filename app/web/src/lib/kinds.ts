// What a key does, as the editor groups it (the "What the key does" buttons in the design), and
// sensible first bindings when the user switches a key to another kind.

import { DEVICE_TYPES, usageOf } from "./legends";
import { CONSUMER, KEYBOARD, usage } from "./keycodes";
import type { BehaviorDetails, Binding, ParameterValue } from "./types";

export type Kind = "key" | "holdtap" | "layer" | "macro" | "morph" | "dance" | "media" | "device" | "special";

export const KINDS: { kind: Kind; label: string; types: string[] }[] = [
  { kind: "key", label: "Key", types: ["behavior-key-press"] },
  { kind: "holdtap", label: "Tap / hold", types: ["behavior-hold-tap"] },
  { kind: "layer", label: "Layer", types: ["behavior-momentary-layer", "behavior-toggle-layer", "behavior-to-layer", "behavior-sticky-key"] },
  { kind: "macro", label: "Macro", types: ["behavior-macro", "behavior-macro-one-param", "behavior-macro-two-param"] },
  { kind: "morph", label: "Shift variant", types: ["behavior-mod-morph"] },
  { kind: "dance", label: "Tap dance", types: ["behavior-tap-dance"] },
  { kind: "media", label: "Media", types: ["behavior-key-press"] },
  { kind: "device", label: "Device", types: [...DEVICE_TYPES].filter((t) => t !== "behavior-studio-unlock") },
  { kind: "special", label: "Special", types: [] },
];

/** Behaviors under "Special": everything that fits no other kind. */
export const SPECIAL_ORDER = [
  "behavior-none", "behavior-transparent", "behavior-caps-word", "behavior-key-repeat", "behavior-sticky-key",
  "behavior-key-toggle", "behavior-battery-text",
];

export const isLayerParam = (b: BehaviorDetails, which: "param1" | "param2" = "param1") =>
  b.metadata.some((s) => s[which].some((v) => v.layerId));
const isKeyParam = (b: BehaviorDetails, which: "param1" | "param2") => b.metadata.some((s) => s[which].some((v) => v.hidUsage));

export function kindOf(b: BehaviorDetails | undefined, binding: Binding): Kind {
  if (!b) return "special";
  if (b.type === "behavior-key-press") return usageOf(binding.param1).page === CONSUMER ? "media" : "key";
  if (b.type === "behavior-sticky-key") return isLayerParam(b) ? "layer" : "special";
  if (b.type === "behavior-studio-unlock") return "special";
  return KINDS.find((k) => k.kind !== "media" && k.types.includes(b.type))?.kind ?? "special";
}

/** Behaviors the user can pick under a kind. */
export function behaviorsFor(kind: Kind, all: BehaviorDetails[]): BehaviorDetails[] {
  // Free slots (spare instances for behaviors made in the app) are not offered until taken.
  const sorted = [...all].filter((b) => b.inUse !== false).sort((a, b) => a.label.localeCompare(b.label));
  if (kind === "special") {
    const known = new Set(KINDS.flatMap((k) => k.types));
    return sorted
      .filter((b) => (b.type === "behavior-sticky-key" ? !isLayerParam(b) : !known.has(b.type) || SPECIAL_ORDER.includes(b.type)))
      .filter((b) => b.type !== "behavior-studio-unlock" && !b.type.startsWith("behavior-sensor"))
      .filter((b) => b.type !== "behavior-key-press")
      .sort((a, b) => rank(a) - rank(b));
  }
  if (kind === "layer") return sorted.filter((b) => b.type !== "behavior-sticky-key" || isLayerParam(b));
  const types = KINDS.find((k) => k.kind === kind)!.types;
  return sorted.filter((b) => types.includes(b.type));
}

const rank = (b: BehaviorDetails) => {
  const i = SPECIAL_ORDER.indexOf(b.type);
  return i < 0 ? SPECIAL_ORDER.length : i;
};

/** The parameter values a behavior accepts for param1, or for param2 given param1. */
export function paramValues(b: BehaviorDetails, which: "param1" | "param2", param1 = 0): ParameterValue[] {
  if (which === "param1") return b.metadata.flatMap((s) => s.param1);
  return b.metadata.filter((s) => s.param1.some((v) => accepts(v, param1))).flatMap((s) => s.param2);
}

export function accepts(v: ParameterValue, x: number): boolean {
  if (v.constant !== undefined && v.constant !== null) return v.constant === x;
  if (v.range) return x >= v.range.min && x <= v.range.max;
  return !!(v.hidUsage || v.layerId);
}

function firstValue(values: ParameterValue[], ctx: { key: number; layer: number }): number {
  const v = values[0];
  if (!v) return 0;
  if (v.constant !== undefined && v.constant !== null) return v.constant;
  if (v.range) return v.range.min;
  if (v.hidUsage) return ctx.key;
  if (v.layerId) return ctx.layer;
  return 0;
}

/** A first binding for a behavior: its first constants, or the given key / layer. */
export function defaultBinding(b: BehaviorDetails, ctx: { key: number; layer: number }): Binding {
  if (b.type === "behavior-hold-tap") {
    return { behaviorId: b.id, param1: isLayerParam(b) ? ctx.layer : usage(KEYBOARD, 0xe0), param2: ctx.key };
  }
  const param1 = firstValue(paramValues(b, "param1"), ctx);
  const param2 = isKeyParam(b, "param2") ? ctx.key : firstValue(paramValues(b, "param2", param1), ctx);
  return { behaviorId: b.id, param1, param2 };
}
