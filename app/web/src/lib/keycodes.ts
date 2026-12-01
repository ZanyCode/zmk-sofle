// The keys a binding can send: ZMK's names (generated from keys.h, see scripts/gen-zmk-keys.mjs),
// the groups the key picker shows, and the HID usage of a key pressed on the PC keyboard.

import zmkKeys from "./zmk-keys.json";

interface ZmkKey {
  /** modifiers << 24 | page << 16 | id */
  v: number;
  /** Names, the defining one first. */
  n: string[];
  /** keys.h comment ("Keyboard a and A"). */
  d: string;
}

export const ZMK_KEYS = zmkKeys as ZmkKey[];
const BY_VALUE = new Map(ZMK_KEYS.map((k) => [k.v >>> 0, k]));

export const KEYBOARD = 7;
export const CONSUMER = 12;
export const usage = (page: number, id: number, mods = 0) => ((mods << 24) | (page << 16) | id) >>> 0;

const MOD_FUNCS: [number, string][] = [
  [0x01, "LC"], [0x02, "LS"], [0x04, "LA"], [0x08, "LG"], [0x10, "RC"], [0x20, "RS"], [0x40, "RA"], [0x80, "RG"],
];

/** How the .keymap file writes a key value: "A", "EXCLAMATION", "LC(LS(T))", or a number.
 *  `preferred` maps values to the names a file already uses ("N3" rather than "NUMBER_3"). */
export function zmkKeyName(value: number, preferred?: Map<number, string>): string {
  value >>>= 0;
  const own = preferred?.get(value);
  if (own) return own;
  const exact = BY_VALUE.get(value);
  if (exact) return exact.n[0];
  const mods = value >>> 24;
  const base = value & 0xffffff;
  // ZMK writes page 7 as 0x07xxxx; a bare id means the same key.
  const baseKey = BY_VALUE.get(base) ?? BY_VALUE.get(usage(KEYBOARD, base & 0xffff));
  if (!baseKey) return `0x${value.toString(16)}`;
  let text = preferred?.get(baseKey.v >>> 0) ?? baseKey.n[0];
  for (const [bit, fn] of [...MOD_FUNCS].reverse()) if (mods & bit) text = `${fn}(${text})`;
  return text;
}

/** ZMK names and description, for tooltips and search. */
export function zmkKeyInfo(value: number): { names: string[]; description: string } | undefined {
  const k = BY_VALUE.get(value >>> 0) ?? BY_VALUE.get((value >>> 0) & 0xffffff);
  return k && { names: k.n, description: k.d };
}

const BY_NAME = new Map(ZMK_KEYS.flatMap((k) => k.n.map((n) => [n, k.v >>> 0] as const)));

/** The key names a text uses, by value: the first name seen for each value wins. */
export function keyNamesUsedIn(text: string): Map<number, string> {
  const used = new Map<number, string>();
  for (const m of text.matchAll(/\b[A-Z][A-Z0-9_]*\b/g)) {
    const v = BY_NAME.get(m[0]);
    if (v !== undefined && !used.has(v)) used.set(v, m[0]);
  }
  return used;
}

/** `text` with every key name in its first spelling (`RGUI` -> `RIGHT_GUI`), to compare by meaning. */
export function canonicalKeyNames(text: string): string {
  return text.replace(/\b[A-Z][A-Z0-9_]*\b/g, (name) => {
    const v = BY_NAME.get(name);
    return v === undefined ? name : (BY_VALUE.get(v)?.n[0] ?? name);
  });
}

export interface PickerGroup {
  label: string;
  values: number[];
}

const range = (from: number, to: number) => Array.from({ length: to - from + 1 }, (_, i) => usage(KEYBOARD, from + i));
const kb = (...ids: number[]) => ids.map((id) => usage(KEYBOARD, id));
const cc = (...ids: number[]) => ids.map((id) => usage(CONSUMER, id));

/** The key picker's tabs (as in the design); "All keys" lists every name ZMK knows. */
export const PICKER_GROUPS: PickerGroup[] = [
  { label: "Letters", values: range(0x04, 0x1d) },
  { label: "Numbers & symbols", values: [...range(0x1e, 0x27), ...kb(0x2d, 0x2e, 0x2f, 0x30, 0x31, 0x33, 0x34, 0x35, 0x36, 0x37, 0x38, 0x64, 0x32)] },
  { label: "Modifiers", values: range(0xe0, 0xe7) },
  { label: "Editing", values: kb(0x28, 0x29, 0x2a, 0x4c, 0x2b, 0x2c, 0x49, 0x39, 0x65, 0x46, 0x47, 0x48) },
  { label: "Navigation", values: kb(0x50, 0x52, 0x51, 0x4f, 0x4a, 0x4d, 0x4b, 0x4e) },
  { label: "F-keys", values: [...range(0x3a, 0x45), ...range(0x68, 0x73)] },
  { label: "Keypad", values: kb(0x5f, 0x60, 0x61, 0x5c, 0x5d, 0x5e, 0x59, 0x5a, 0x5b, 0x62, 0x63, 0x57, 0x56, 0x55, 0x54, 0x58, 0x53, 0x67) },
  { label: "Media", values: cc(0xe2, 0xea, 0xe9, 0xcd, 0xb5, 0xb6, 0xb7, 0xb8, 0x70, 0x6f, 0x183, 0x18a, 0x192, 0x194, 0x221, 0x223, 0x224, 0x225, 0x227, 0x22a) },
];

/** KeyboardEvent.code -> HID keyboard usage id. */
const CODE_TO_ID: Record<string, number> = {
  Enter: 0x28, Escape: 0x29, Backspace: 0x2a, Tab: 0x2b, Space: 0x2c, Minus: 0x2d, Equal: 0x2e,
  BracketLeft: 0x2f, BracketRight: 0x30, Backslash: 0x31, IntlHash: 0x32, Semicolon: 0x33, Quote: 0x34,
  Backquote: 0x35, Comma: 0x36, Period: 0x37, Slash: 0x38, CapsLock: 0x39, PrintScreen: 0x46,
  ScrollLock: 0x47, Pause: 0x48, Insert: 0x49, Home: 0x4a, PageUp: 0x4b, Delete: 0x4c, End: 0x4d,
  PageDown: 0x4e, ArrowRight: 0x4f, ArrowLeft: 0x50, ArrowDown: 0x51, ArrowUp: 0x52, NumLock: 0x53,
  NumpadDivide: 0x54, NumpadMultiply: 0x55, NumpadSubtract: 0x56, NumpadAdd: 0x57, NumpadEnter: 0x58,
  Numpad0: 0x62, NumpadDecimal: 0x63, IntlBackslash: 0x64, ContextMenu: 0x65, NumpadEqual: 0x67,
  ControlLeft: 0xe0, ShiftLeft: 0xe1, AltLeft: 0xe2, MetaLeft: 0xe3,
  ControlRight: 0xe4, ShiftRight: 0xe5, AltRight: 0xe6, MetaRight: 0xe7,
};
for (let i = 0; i < 26; i++) CODE_TO_ID[`Key${String.fromCharCode(65 + i)}`] = 0x04 + i;
for (let i = 1; i <= 9; i++) CODE_TO_ID[`Digit${i}`] = 0x1d + i;
CODE_TO_ID.Digit0 = 0x27;
for (let i = 1; i <= 9; i++) CODE_TO_ID[`Numpad${i}`] = 0x58 + i;
for (let i = 1; i <= 12; i++) CODE_TO_ID[`F${i}`] = 0x39 + i;
for (let i = 13; i <= 24; i++) CODE_TO_ID[`F${i}`] = 0x68 + i - 13;

/** The HID usage (page 7) of a key pressed on the PC keyboard, by position, not character. */
export function usageFromCode(code: string): number | undefined {
  const id = CODE_TO_ID[code];
  return id === undefined ? undefined : usage(KEYBOARD, id);
}
