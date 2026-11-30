// What a key shows: turns a binding (behavior + parameters) into legends, using the behavior
// catalogue from the keyboard and the characters of the active Windows layout (EurKEY, ...).

import { zmkKeyInfo } from "./keycodes";
import type { BehaviorDetails, Binding, KeyboardLayoutInfo } from "./types";

export type LegendKind = "key" | "holdtap" | "layer" | "macro" | "device" | "media" | "mouse" | "trans" | "none";

export interface Legend {
  kind: LegendKind;
  /** Big centre text. */
  main: string;
  /** Small, top left: what Shift types. */
  shift?: string;
  /** Small, top right: what AltGr types. */
  altGr?: string;
  /** Small, bottom: what holding does ("Shift", "hold" for a layer key), or a sub-label. */
  hold?: string;
  /** One line for screen readers and the inspector title. */
  description: string;
  /** The binding as the .keymap file writes it ("&hm_l LGUI A"). */
  code: string;
}

export interface LegendContext {
  behaviors: Map<number, BehaviorDetails>;
  chars: KeyboardLayoutInfo | null;
  layerName: (id: number) => string;
}

// ZMK packs modifiers into the top byte, the usage page into the next byte.
export const usageOf = (value: number) => ({
  mods: (value >>> 24) & 0xff,
  page: (value >>> 16) & 0xff || 7,
  id: value & 0xffff,
});

export const MOD_NAMES: [number, string][] = [
  [0x01, "Ctrl"], [0x02, "Shift"], [0x04, "Alt"], [0x08, "Win"],
  [0x10, "Ctrl"], [0x20, "Shift"], [0x40, "AltGr"], [0x80, "Win"],
];

const KEY_NAMES: Record<number, string> = {
  0x28: "Enter", 0x29: "Esc", 0x2a: "⌫", 0x2b: "Tab", 0x2c: "Space", 0x39: "Caps",
  0x46: "PrtSc", 0x47: "ScrLk", 0x48: "Pause", 0x49: "Ins", 0x4a: "Home", 0x4b: "PgUp", 0x4c: "Del",
  0x4d: "End", 0x4e: "PgDn", 0x4f: "→", 0x50: "←", 0x51: "↓", 0x52: "↑", 0x53: "NumLk",
  0x54: "/", 0x55: "*", 0x56: "−", 0x57: "+", 0x58: "Enter", 0x59: "1", 0x5a: "2", 0x5b: "3", 0x5c: "4",
  0x5d: "5", 0x5e: "6", 0x5f: "7", 0x60: "8", 0x61: "9", 0x62: "0", 0x63: ".", 0x65: "Menu",
  0xe0: "Ctrl", 0xe1: "Shift", 0xe2: "Alt", 0xe3: "Win", 0xe4: "R Ctrl", 0xe5: "R Shift", 0xe6: "AltGr", 0xe7: "R Win",
};
for (let i = 0; i < 12; i++) KEY_NAMES[0x3a + i] = `F${i + 1}`;
for (let i = 0; i < 12; i++) KEY_NAMES[0x68 + i] = `F${i + 13}`;

const KEYPAD = new Set([0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5a, 0x5b, 0x5c, 0x5d, 0x5e, 0x5f, 0x60, 0x61, 0x62, 0x63]);

const CONSUMER_NAMES: Record<number, string> = {
  0xe2: "Mute", 0xe9: "Vol +", 0xea: "Vol −", 0xcd: "Play", 0xb5: "Next", 0xb6: "Prev", 0xb7: "Stop",
  0x6f: "Bright +", 0x70: "Bright −", 0xb8: "Eject", 0x30: "Power", 0x183: "Media app", 0x18a: "Mail",
  0x192: "Calc", 0x194: "My PC", 0x221: "Search", 0x223: "Browser home", 0x224: "Back", 0x225: "Forward",
  0x227: "Refresh", 0x22a: "Favorites",
};

/** Name of a HID usage as one key shows it, e.g. "A", "Enter", "Vol +". */
export function usageName(page: number, id: number, chars: KeyboardLayoutInfo | null): string {
  if (page === 12) return CONSUMER_NAMES[id] ?? zmkKeyInfo((12 << 16) | id)?.description.replace(/^Consumer (AL |AC )?/, "") ?? `Media ${id.toString(16)}`;
  if (page !== 7) return zmkKeyInfo((page << 16) | id)?.description ?? `0x${id.toString(16)}`;
  const c = chars?.keys[String(id)];
  if (c && c.base) return isLetter(c) ? c.shift : c.base;
  return KEY_NAMES[id] ?? `0x${id.toString(16)}`;
}

const isLetter = (c: { base: string; shift: string }) =>
  c.base.length === 1 && c.base !== c.base.toUpperCase() && c.shift === c.base.toUpperCase();

/** The character a usage types with the given modifiers, or "" if it types none. */
export function typedChar(id: number, mods: number, chars: KeyboardLayoutInfo | null): string {
  if (id === 0x2c) return " ";
  const c = chars?.keys[String(id)];
  if (!c) return "";
  const shift = (mods & 0x22) !== 0;
  const altGr = (mods & 0x40) !== 0 || ((mods & 0x11) !== 0 && (mods & 0x04) !== 0);
  if ((mods & 0x88) !== 0 || ((mods & 0x11) !== 0 && !altGr)) return "";
  return altGr ? (shift ? c.shiftAltGr : c.altGr) : shift ? c.shift : c.base;
}

function modsPrefix(mods: number): string {
  const names: string[] = [];
  for (const [bit, name] of MOD_NAMES) if (mods & bit && !names.includes(name)) names.push(name);
  return names.join("+");
}

/** Legend for a key code (the &kp parameter): character levels from the Windows layout. */
export function keyLegend(value: number, chars: KeyboardLayoutInfo | null): Omit<Legend, "kind" | "code" | "description"> {
  const { mods, page, id } = usageOf(value);
  if (page === 7 && mods && (mods & ~0x62) === 0) {
    // Shift and/or AltGr only: show the character it types.
    const ch = typedChar(id, mods, chars);
    if (ch) return { main: ch };
  }
  const name = usageName(page, id, chars);
  if (mods) return { main: `${modsPrefix(mods)}+${name}` };
  if (page !== 7) return { main: name };
  const c = chars?.keys[String(id)];
  if (c && c.base) {
    const letter = isLetter(c);
    return {
      main: name,
      shift: letter || c.shift === c.base ? undefined : c.shift,
      altGr: c.altGr && c.altGr !== c.base ? c.altGr : undefined,
    };
  }
  return { main: name, hold: KEYPAD.has(id) ? "keypad" : undefined };
}

function holdName(value: number, chars: KeyboardLayoutInfo | null): string {
  const { mods, page, id } = usageOf(value);
  // Left or right does not matter for what a hold does: "Ctrl", not "R Ctrl".
  if (page === 7 && id >= 0xe0 && id <= 0xe7 && !mods) return KEY_NAMES[id].replace(/^R /, "");
  return keyLegend(value, chars).main;
}

/** The name a constant parameter has in the behavior's metadata ("Next Profile"). */
function constantName(b: BehaviorDetails, param: number, which: "param1" | "param2"): string | undefined {
  for (const set of b.metadata) {
    const v = set[which].find((d) => d.constant === param);
    if (v) return v.name;
  }
  return undefined;
}

export const DEVICE_TYPES = new Set([
  "behavior-bluetooth", "behavior-outputs", "behavior-reset", "behavior-soft-off", "behavior-ext-power",
  "behavior-backlight", "behavior-rgb-underglow", "behavior-studio-unlock",
]);

export function legendFor(binding: Binding, ctx: LegendContext): Legend {
  const b = ctx.behaviors.get(binding.behaviorId);
  const label = b?.label || b?.displayName || `#${binding.behaviorId}`;
  const p1 = binding.param1, p2 = binding.param2;
  const type = b?.type ?? "";

  switch (type) {
    case "behavior-transparent":
      return { kind: "trans", main: "", description: "Falls through to the layer below", code: "&trans" };
    case "behavior-none":
      return { kind: "none", main: "", description: "Does nothing", code: "&none" };
    case "behavior-key-press":
    case "behavior-key-toggle": {
      const l = keyLegend(p1, ctx.chars);
      const media = usageOf(p1).page === 12;
      return { kind: media ? "media" : "key", ...l, description: (type === "behavior-key-toggle" ? "Toggle " : "") + l.main,
        code: `&${label} ${l.main}` };
    }
    case "behavior-hold-tap": {
      const layerHold = b!.metadata.some((s) => s.param1.some((d) => d.layerId));
      const tap = keyLegend(p2, ctx.chars);
      const hold = layerHold ? ctx.layerName(p1) : holdName(p1, ctx.chars);
      return { kind: "holdtap", ...tap, hold, description: `${tap.main}, hold for ${hold}`, code: `&${label} ${hold} ${tap.main}` };
    }
    case "behavior-momentary-layer":
      return { kind: "layer", main: ctx.layerName(p1), hold: "hold", description: `${ctx.layerName(p1)} while held`, code: `&${label} ${p1}` };
    case "behavior-toggle-layer":
      return { kind: "layer", main: ctx.layerName(p1), hold: "toggle", description: `Toggle ${ctx.layerName(p1)}`, code: `&${label} ${p1}` };
    case "behavior-to-layer":
      return { kind: "layer", main: ctx.layerName(p1), hold: "switch", description: `Switch to ${ctx.layerName(p1)}`, code: `&${label} ${p1}` };
    case "behavior-sticky-layer":
      return { kind: "layer", main: ctx.layerName(p1), hold: "one-shot", description: `${ctx.layerName(p1)} for the next key`, code: `&${label} ${p1}` };
    case "behavior-sticky-key": {
      if (b!.metadata.some((s) => s.param1.some((d) => d.layerId)))
        return { kind: "layer", main: ctx.layerName(p1), hold: "one-shot", description: `${ctx.layerName(p1)} for the next key`, code: `&${label} ${p1}` };
      const name = holdName(p1, ctx.chars);
      return { kind: "holdtap", main: name, hold: "sticky", description: `${name} for the next key`, code: `&${label} ${name}` };
    }
    case "behavior-caps-word":
      return { kind: "key", main: "Caps\nword", description: "Caps word", code: `&${label}` };
    case "behavior-key-repeat":
      return { kind: "key", main: "Repeat", description: "Repeats the last key", code: `&${label}` };
  }

  if (DEVICE_TYPES.has(type) || type.startsWith("behavior-mouse")) {
    const param = constantName(b!, p1, "param1");
    const isBt = type === "behavior-bluetooth";
    let main = param ?? (b!.name || b!.displayName);
    if (isBt && p2 !== 0 && param) main = `${param.replace(/ Profile$/, "")} ${p2 + 1}`;
    return { kind: type.startsWith("behavior-mouse") ? "mouse" : "device", main: shorten(main),
      hold: param ? shorten((b!.name || b!.displayName)) : undefined, description: param ? `${(b!.name || b!.displayName)}: ${main}` : (b!.name || b!.displayName),
      code: `&${label}${b!.metadata.length && p1 ? ` ${p1}` : ""}${p2 ? ` ${p2}` : ""}` };
  }

  // Macros, mod-morphs, tap dances and anything custom: its name as the keymap writes it.
  const name = b?.name || b?.label || b?.displayName || "?";
  return { kind: "macro", main: name, description: `${kindName(type)}: ${b?.name || b?.displayName || name}`, code: `&${label}` };
}

export function kindName(type: string): string {
  return {
    "behavior-mod-morph": "Shift variant",
    "behavior-macro": "Macro",
    "behavior-macro-one-param": "Macro",
    "behavior-macro-two-param": "Macro",
    "behavior-tap-dance": "Tap dance",
    "behavior-hold-tap": "Tap / hold",
  }[type] ?? (type.replace(/^behavior-/, "").replace(/-/g, " ").replace(/^./, (c) => c.toUpperCase()) || "Behavior");
}

const shorten = (s: string) =>
  s.replace(/^Toggle On\/Off$/, "Toggle").replace(/Brightness/, "Bright").replace(/Increase /, "").replace(/Decrease /, "−")
    .replace(/Bluetooth DFU/, "BT update").replace(/Bootloader/, "USB update");
