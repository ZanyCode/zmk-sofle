// Mock of the keyboard's runtime behavior settings (behaviors.proto getConfig/setConfig) for the
// browser preview: the configurable behaviors of config/eyelash_sofle.keymap plus free slots.

import type { BehaviorConfig, BehaviorDetails, ConfigBinding, MacroStep, MacroStepType } from "./types";

const KP = 1;
const MO = 4;
const NONE = 3;
const kp = (value: number): ConfigBinding => ({ behaviorId: KP, param1: value, param2: 0 });
const b = (behaviorId: number, param1 = 0, param2 = 0): ConfigBinding => ({ behaviorId, param1, param2 });
const KEYS_L = [0, 1, 2, 3, 4, 5, 13, 14, 15, 16, 17, 18, 26, 27, 28, 29, 30, 31, 39, 40, 41, 42, 43, 44, 52, 53, 54, 55, 56, 57];
const KEYS_R = [7, 8, 9, 10, 11, 12, 20, 21, 22, 23, 24, 25, 33, 34, 35, 36, 37, 38, 46, 47, 48, 49, 50, 51, 58, 59, 60, 61, 62, 63, 64, 65, 66, 67, 68, 69, 70, 26];
const LSFT = 0x02;
const RSFT = 0x20;
const KPN = (d: number) => (7 << 16) | (d === 0 ? 0x62 : 0x58 + d);
const LALT = (7 << 16) | 0xe2;
const LSHIFT = (7 << 16) | 0xe1;
const RSHIFT = (7 << 16) | 0xe5;
const KT = 33; // &kt (key toggle), added below

const step = (type: MacroStepType, binding: ConfigBinding = b(0)): MacroStep => ({ type, binding });
const altCode = (digits: string): MacroStep[] => [
  step("MACRO_STEP_BEHAVIOR", b(KT, LALT)),
  ...digits.split("").map((d) => step("MACRO_STEP_BEHAVIOR", kp(KPN(Number(d))))),
  step("MACRO_STEP_BEHAVIOR", b(KT, LALT)),
];
const upper = (digits: string): MacroStep[] => [
  step("MACRO_STEP_RELEASE"),
  step("MACRO_STEP_BEHAVIOR", kp(LSHIFT)),
  step("MACRO_STEP_BEHAVIOR", kp(RSHIFT)),
  ...altCode(digits),
];
const macro = (steps: MacroStep[]): BehaviorConfig => ({ name: "", inUse: true, macro: { waitMs: 15, tapMs: 30, params: 0, steps } });

const holdTap = (term: number, positions: number[], hold = KP, tap = KP, extra: Partial<NonNullable<BehaviorConfig["holdTap"]>> = {}): BehaviorConfig => ({
  name: "",
  inUse: true,
  holdTap: {
    tappingTermMs: term,
    quickTapMs: 175,
    requirePriorIdleMs: 70,
    flavor: "HOLD_TAP_FLAVOR_BALANCED",
    holdWhileUndecided: false,
    holdWhileUndecidedLinger: false,
    retroTap: false,
    holdTriggerOnRelease: true,
    holdBehaviorId: hold,
    tapBehaviorId: tap,
    holdTriggerKeyPositions: positions,
    ...extra,
  },
});

/** Behaviors added to the mock's list: the umlaut macros, &kt, and free slots. */
export const EXTRA_BEHAVIORS: BehaviorDetails[] = [
  { id: 29, label: "uumllower", type: "behavior-macro", displayName: "UUMLLOWER", metadata: [] },
  { id: 30, label: "uumlupper", type: "behavior-macro", displayName: "UUMLUPPER", metadata: [] },
  { id: 31, label: "aumllower", type: "behavior-macro", displayName: "AUMLLOWER", metadata: [] },
  { id: 32, label: "aumlupper", type: "behavior-macro", displayName: "AUMLUPPER", metadata: [] },
  { id: KT, label: "kt", type: "behavior-key-toggle", displayName: "Key Toggle", metadata: [{ param1: [{ name: "Key", hidUsage: { keyboardMax: 255, consumerMax: 1023 } }], param2: [] }] },
  { id: 34, label: "ouml", type: "behavior-mod-morph", displayName: "OUML", metadata: [] },
  ...slots("slot_ht", "behavior-hold-tap", 100, 4),
  ...slots("slot_mm", "behavior-mod-morph", 110, 3),
  ...slots("slot_td", "behavior-tap-dance", 120, 2),
  ...slots("slot_sk", "behavior-sticky-key", 130, 2),
  ...slots("slot_mc", "behavior-macro", 140, 4),
];

function slots(prefix: string, type: string, first: number, count: number): BehaviorDetails[] {
  const hid = { name: "Key", hidUsage: { keyboardMax: 255, consumerMax: 1023 } };
  const metadata = type === "behavior-hold-tap" ? [{ param1: [hid], param2: [hid] }] : type === "behavior-sticky-key" ? [{ param1: [hid], param2: [] }] : [];
  return Array.from({ length: count }, (_, i) => ({ id: first + i, label: `${prefix}${i}`, type, displayName: `${prefix}${i}`, metadata }));
}

function defaults(): Map<number, BehaviorConfig> {
  const m = new Map<number, BehaviorConfig>([
    [6, holdTap(300, KEYS_R)],
    [7, holdTap(300, KEYS_L)],
    [8, holdTap(200, KEYS_R, KP, KP, { holdTriggerOnRelease: false })],
    [9, holdTap(200, KEYS_L, KP, KP, { holdTriggerOnRelease: false })],
    [10, holdTap(300, [...KEYS_R, 28, 40, 41, 42, 43])],
    [18, holdTap(200, [], KP, KP, { flavor: "HOLD_TAP_FLAVOR_HOLD_PREFERRED", quickTapMs: -1, requirePriorIdleMs: -1, holdTriggerOnRelease: false })],
    [23, holdTap(200, [], MO, KP, { flavor: "HOLD_TAP_FLAVOR_TAP_PREFERRED", quickTapMs: -1, requirePriorIdleMs: -1, holdTriggerOnRelease: false })],
    [11, { name: "", inUse: true, modMorph: { normal: b(29), morph: b(30), mods: LSFT | RSFT, keepMods: 0 } }],
    [12, { name: "", inUse: true, modMorph: { normal: b(31), morph: b(32), mods: LSFT | RSFT, keepMods: 0 } }],
    [34, { name: "", inUse: true, modMorph: { normal: b(NONE), morph: b(NONE), mods: LSFT | RSFT, keepMods: 0 } }],
    [27, { name: "", inUse: true, modMorph: { normal: kp((7 << 16) | 0x29), morph: kp((7 << 16) | 0x35), mods: 0x0a | 0xa0, keepMods: 0 } }],
    [28, macro(altCode("225"))],
    [29, macro(altCode("0252"))],
    [30, macro(upper("0220"))],
    [31, macro(altCode("0228"))],
    [32, macro(upper("0196"))],
    [22, { name: "", inUse: true, stickyKey: { releaseAfterMs: 1000, quickRelease: false, lazy: false, ignoreModifiers: false, behaviorId: MO } }],
    [24, { name: "", inUse: true, stickyKey: { releaseAfterMs: 1000, quickRelease: false, lazy: false, ignoreModifiers: true, behaviorId: KP } }],
    [19, { name: "", inUse: true, capsWord: { mods: LSFT, continueList: [(LSFT << 24) | (7 << 16) | 0x2d, (7 << 16) | 0x2a, (7 << 16) | 0x4c] } }],
    [25, { name: "", inUse: true, keyRepeat: { usagePages: [7, 12] } }],
  ]);
  const slot = (first: number, count: number, c: () => BehaviorConfig) => {
    for (let i = 0; i < count; i++) m.set(first + i, c());
  };
  slot(100, 4, () => ({ ...holdTap(200, [], KP, KP, { quickTapMs: -1, requirePriorIdleMs: -1, holdTriggerOnRelease: false, flavor: "HOLD_TAP_FLAVOR_HOLD_PREFERRED" }), inUse: false }));
  slot(110, 3, () => ({ name: "", inUse: false, modMorph: { normal: b(NONE), morph: b(NONE), mods: 0, keepMods: 0 } }));
  slot(120, 2, () => ({ name: "", inUse: false, tapDance: { tappingTermMs: 200, bindings: [b(NONE)] } }));
  slot(130, 2, () => ({ name: "", inUse: false, stickyKey: { releaseAfterMs: 1000, quickRelease: false, lazy: false, ignoreModifiers: false, behaviorId: KP } }));
  slot(140, 4, () => ({ name: "", inUse: false, macro: { waitMs: 15, tapMs: 30, params: 0, steps: [step("MACRO_STEP_BEHAVIOR", b(NONE))] } }));
  return m;
}

const clone = <T>(v: T): T => JSON.parse(JSON.stringify(v));
const same = (a: unknown, b: unknown) => JSON.stringify(a) === JSON.stringify(b);
const kindOf = (c: BehaviorConfig) => Object.keys(c).find((k) => k !== "name" && k !== "inUse");

/** Settings state of the mock keyboard: now, saved, and the firmware's defaults. */
export function createMockConfigs() {
  const stock = defaults();
  let saved = clone([...stock]);
  let state = new Map(clone(saved));
  let dirty = false;

  return {
    details(d: BehaviorDetails): BehaviorDetails {
      const c = state.get(d.id);
      if (!c) return { ...d, configurable: false, inUse: true };
      const slot = d.id >= 100;
      return { ...d, configurable: true, slot, inUse: c.inUse, name: c.name, customized: !same(c, stock.get(d.id)) };
    },
    get(id: number, wantDefaults: boolean): BehaviorConfig | undefined {
      const c = wantDefaults ? stock.get(id) : state.get(id);
      return c && clone(c);
    },
    set(id: number, config: BehaviorConfig): string {
      const current = state.get(id);
      if (!current) return "SET_BEHAVIOR_CONFIG_ERR_NOT_CONFIGURABLE";
      if (kindOf(config) !== kindOf(current)) return "SET_BEHAVIOR_CONFIG_ERR_INVALID";
      if (!config.inUse && id < 100) return "SET_BEHAVIOR_CONFIG_ERR_INVALID";
      state.set(id, clone(config));
      dirty = true;
      return "SET_BEHAVIOR_CONFIG_OK";
    },
    get unsaved() {
      return dirty;
    },
    save() {
      saved = clone([...state]);
      dirty = false;
    },
    discard() {
      state = new Map(clone(saved));
      dirty = false;
    },
    reset() {
      saved = clone([...stock]);
      state = new Map(clone(saved));
      dirty = false;
    },
  };
}
