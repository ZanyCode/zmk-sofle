// Export of behavior settings into the .keymap file (phase 3). Only what differs from the
// firmware's defaults is written, property by property, so names like <HM_TAPPING_TERM> and
// comments stay where nothing changed:
// - a behavior defined in the file: its node's properties are replaced, added or removed;
// - a built-in one (&mt, &caps_word, defined in ZMK): an override block `&mt { ... };`;
// - a behavior created in the app (a free slot in use): a new node, named after it.

import { zmkKeyName } from "./keycodes";
import type { BehaviorConfig, BehaviorDetails, ConfigBinding, MacroStepType } from "./types";

export interface BehaviorExport {
  /** Current settings of the behaviors in use, by behavior id. */
  configs: Map<number, BehaviorConfig>;
  /** The firmware's settings of the customized ones. */
  defaults: Map<number, BehaviorConfig>;
}

/** Writes one binding (`&kp A`) with the export's labels and layer numbers. */
export type WriteBinding = (b: ConfigBinding) => string;

/** A property's new value: text after "=", true for a boolean property, null to remove it. */
type Value = string | true | null;

// ---- Source scanning ----

/** Marks code characters (1) as opposed to comments and strings. */
export function codeMask(text: string): Uint8Array {
  const code = new Uint8Array(text.length);
  for (let i = 0; i < text.length; i++) {
    const c = text[i];
    if (c === "/" && text[i + 1] === "/") {
      while (i < text.length && text[i] !== "\n") i++;
      continue;
    }
    if (c === "/" && text[i + 1] === "*") {
      const end = text.indexOf("*/", i + 2);
      i = end < 0 ? text.length : end + 1;
      continue;
    }
    if (c === '"') {
      code[i] = 1;
      i++;
      while (i < text.length && text[i] !== '"') {
        if (text[i] === "\\") i++;
        i++;
      }
      code[i] = 1;
      continue;
    }
    code[i] = 1;
  }
  return code;
}

/** The "}" matching the "{" at `open`, in code. */
export function closeOf(text: string, code: Uint8Array, open: number): number {
  let depth = 0;
  for (let i = open; i < text.length; i++) {
    if (!code[i]) continue;
    if (text[i] === "{") depth++;
    else if (text[i] === "}" && --depth === 0) return i;
  }
  return -1;
}

/** "{" of the first code match of `re` (which must end with "{"). */
function findOpen(text: string, code: Uint8Array, re: RegExp): number {
  for (const m of text.matchAll(re)) {
    const brace = m.index! + m[0].length - 1;
    if (code[m.index! + m[0].search(/\S/)] && code[brace]) return brace;
  }
  return -1;
}

const escapeRe = (s: string) => s.replace(/[.*+?^${}()|[\]\\]/g, "\\$&");
export const lineStart = (text: string, pos: number) => text.lastIndexOf("\n", pos - 1) + 1;
export const indentAt = (text: string, pos: number) => /^[ \t]*/.exec(text.slice(lineStart(text, pos)))![0];

interface Statement {
  name: string;
  start: number;
  end: number; // after ";"
}

/** Property statements directly in the node body between `open` and `close`. */
function statements(text: string, code: Uint8Array, open: number, close: number): Statement[] {
  const out: Statement[] = [];
  let start = -1;
  let depth = 0;
  for (let i = open + 1; i < close; i++) {
    if (!code[i]) continue;
    const c = text[i];
    if (c === "{") depth++;
    else if (c === "}") depth--;
    else if (depth === 0 && start < 0 && /\S/.test(c)) start = i;
    if (depth === 0 && c === ";" && start >= 0) {
      const name = /^[#A-Za-z0-9_,.+-]+/.exec(text.slice(start, i))?.[0] ?? "";
      out.push({ name, start, end: i + 1 });
      start = -1;
    }
    // A child node: its statements are not this node's.
    if (c === "}" && depth === 0) start = -1;
  }
  return out;
}

/** Applies property changes to the node body; returns the new text. */
function editNode(text: string, open: number, changes: [string, Value][]): string {
  const code = codeMask(text);
  const close = closeOf(text, code, open);
  const stmts = statements(text, code, open, close);
  const indent = stmts.length ? indentAt(text, stmts[0].start) : indentAt(text, close) + "    ";
  type Edit = { from: number; to: number; insert: string };
  const edits: Edit[] = [];
  const inserts: string[] = [];
  for (const [name, value] of changes) {
    const s = stmts.find((x) => x.name === name);
    const statement = value === true ? `${name};` : `${name} = ${value};`;
    if (s && value === null) {
      // The whole line, with a comment after it (it was about this property).
      const from = lineStart(text, s.start);
      const rest = text.slice(s.end).match(/^[ \t]*(\/\/[^\n]*)?\n?/)![0];
      const own = text.slice(from, s.start).trim() === "";
      edits.push(own ? { from, to: s.end + rest.length, insert: "" } : { from: s.start, to: s.end, insert: "" });
    } else if (s) {
      edits.push({ from: s.start, to: s.end, insert: statement.replace(/\n/g, `\n${indent}`) });
    } else if (value !== null) {
      inserts.push(`${indent}${statement.replace(/\n/g, `\n${indent}`)}\n`);
    }
  }
  if (inserts.length) {
    const at = lineStart(text, close);
    const before = text.slice(at, close).trim() === "" ? at : close;
    edits.push({ from: before, to: before, insert: (before === close ? "\n" : "") + inserts.join("") });
  }
  edits.sort((a, b) => b.from - a.from);
  let out = text;
  for (const e of edits) out = out.slice(0, e.from) + e.insert + out.slice(e.to);
  return out;
}

// ---- Values ----

const FLAVOR: Record<string, string> = {
  HOLD_TAP_FLAVOR_HOLD_PREFERRED: "hold-preferred",
  HOLD_TAP_FLAVOR_BALANCED: "balanced",
  HOLD_TAP_FLAVOR_TAP_PREFERRED: "tap-preferred",
  HOLD_TAP_FLAVOR_TAP_UNLESS_INTERRUPTED: "tap-unless-interrupted",
};
const MOD_NAMES: [number, string][] = [
  [0x01, "MOD_LCTL"], [0x02, "MOD_LSFT"], [0x04, "MOD_LALT"], [0x08, "MOD_LGUI"],
  [0x10, "MOD_RCTL"], [0x20, "MOD_RSFT"], [0x40, "MOD_RALT"], [0x80, "MOD_RGUI"],
];
const mods = (mask: number) => {
  const names = MOD_NAMES.filter(([bit]) => mask & bit).map(([, n]) => n);
  return names.length === 0 ? "<0>" : names.length === 1 ? `<${names[0]}>` : `<(${names.join("|")})>`;
};
const CONTROL: Partial<Record<MacroStepType, string>> = {
  MACRO_STEP_TAP: "&macro_tap",
  MACRO_STEP_PRESS: "&macro_press",
  MACRO_STEP_RELEASE: "&macro_release",
  MACRO_STEP_TAP_TIME: "&macro_tap_time",
  MACRO_STEP_WAIT_TIME: "&macro_wait_time",
  MACRO_STEP_PAUSE_FOR_RELEASE: "&macro_pause_for_release",
  MACRO_STEP_PARAM_1TO1: "&macro_param_1to1",
  MACRO_STEP_PARAM_1TO2: "&macro_param_1to2",
  MACRO_STEP_PARAM_2TO1: "&macro_param_2to1",
  MACRO_STEP_PARAM_2TO2: "&macro_param_2to2",
};
const PAGE_NAMES: Record<number, string> = { 7: "HID_USAGE_KEY", 12: "HID_USAGE_CONSUMER" };
const ms = (n: number) => `<${n}>`;
const optMs = (n: number): Value => (n < 0 ? null : ms(n));
const bool = (v: boolean): Value => (v ? true : null);
const same = (a: unknown, b: unknown) => JSON.stringify(a) === JSON.stringify(b);

/** Every property of a config, as written into the file. */
function properties(c: BehaviorConfig, write: WriteBinding, label: (id: number) => string): [string, Value][] {
  const props: [string, Value][] = [];
  const add = (name: string, value: Value) => props.push([name, value]);
  if (c.holdTap) {
    const h = c.holdTap;
    add("bindings", `<&${label(h.holdBehaviorId)}>, <&${label(h.tapBehaviorId)}>`);
    add("flavor", `"${FLAVOR[h.flavor] ?? "hold-preferred"}"`);
    add("tapping-term-ms", ms(h.tappingTermMs));
    add("quick-tap-ms", optMs(h.quickTapMs));
    add("require-prior-idle-ms", optMs(h.requirePriorIdleMs));
    add("hold-trigger-key-positions", h.holdTriggerKeyPositions.length ? `<${h.holdTriggerKeyPositions.join(" ")}>` : null);
    add("hold-trigger-on-release", bool(h.holdTriggerOnRelease));
    add("retro-tap", bool(h.retroTap));
    add("hold-while-undecided", bool(h.holdWhileUndecided));
    add("hold-while-undecided-linger", bool(h.holdWhileUndecidedLinger));
  } else if (c.modMorph) {
    const m = c.modMorph;
    add("bindings", `<${write(m.normal)}>, <${write(m.morph)}>`);
    add("mods", mods(m.mods));
    add("keep-mods", m.keepMods ? mods(m.keepMods) : null);
  } else if (c.macro) {
    const m = c.macro;
    const steps = m.steps.map((s) => {
      const control = CONTROL[s.type];
      if (!control) return `<${write(s.binding)}>`;
      return s.type === "MACRO_STEP_TAP_TIME" || s.type === "MACRO_STEP_WAIT_TIME" ? `<${control} ${s.binding.param1}>` : `<${control}>`;
    });
    // One step per line, continuation lines one level deeper.
    add("bindings", steps.length ? steps.join(",\n    ") : "<&none>");
    add("wait-ms", ms(m.waitMs));
    add("tap-ms", ms(m.tapMs));
  } else if (c.tapDance) {
    add("bindings", c.tapDance.bindings.map((b) => `<${write(b)}>`).join(", "));
    add("tapping-term-ms", ms(c.tapDance.tappingTermMs));
  } else if (c.stickyKey) {
    const s = c.stickyKey;
    add("bindings", `<&${label(s.behaviorId)}>`);
    add("release-after-ms", ms(s.releaseAfterMs));
    add("quick-release", bool(s.quickRelease));
    add("lazy", bool(s.lazy));
    add("ignore-modifiers", bool(s.ignoreModifiers));
  } else if (c.capsWord) {
    add("mods", mods(c.capsWord.mods));
    add("continue-list", `<${c.capsWord.continueList.map((k) => zmkKeyName(k)).join(" ")}>`);
  } else if (c.keyRepeat) {
    add("usage-pages", `<${c.keyRepeat.usagePages.map((p) => PAGE_NAMES[p] ?? String(p)).join(" ")}>`);
  }
  return props;
}

const BINDING_CELLS: Record<string, number> = {
  "behavior-hold-tap": 2,
  "behavior-mod-morph": 0,
  "behavior-macro": 0,
  "behavior-macro-one-param": 1,
  "behavior-macro-two-param": 2,
  "behavior-tap-dance": 0,
  "behavior-sticky-key": 1,
};

/** Identifier for a new behavior node from its name: "Copy of ä" -> "copy_of_a". */
export function behaviorLabel(name: string, taken: Set<string>): string {
  let base = name
    .normalize("NFKD")
    .replace(/[̀-ͯ]/g, "")
    .toLowerCase()
    .replace(/[^a-z0-9_]+/g, "_")
    .replace(/^_+|_+$/g, "");
  if (!/^[a-z]/.test(base)) base = `b_${base}`;
  base = base.slice(0, 24).replace(/_+$/, "") || "behavior";
  let label = base;
  for (let i = 2; taken.has(label); i++) label = `${base}_${i}`;
  taken.add(label);
  return label;
}

/** Labels for slots in use (they are written as new nodes), by behavior id. */
export function slotLabels(behaviors: Map<number, BehaviorDetails>, configs: Map<number, BehaviorConfig>): Map<number, string> {
  const taken = new Set([...behaviors.values()].map((b) => b.label));
  const labels = new Map<number, string>();
  for (const b of behaviors.values()) {
    const c = configs.get(b.id);
    if (b.slot && c?.inUse) labels.set(b.id, behaviorLabel(c.name || b.displayName, taken));
  }
  return labels;
}

/**
 * Writes the behavior settings into `text` (LF line endings). `labels` names the new nodes of
 * slots in use (see slotLabels); `write` writes bindings with those labels.
 */
export function exportBehaviorNodes(
  text: string,
  behaviors: Map<number, BehaviorDetails>,
  data: BehaviorExport,
  labels: Map<number, string>,
  write: WriteBinding,
): { text: string; warnings: string[]; written: number } {
  const label = (id: number) => labels.get(id) ?? behaviors.get(id)?.label ?? "none";
  const warnings: string[] = [];
  let written = 0;
  const newNodes: { macro: boolean; text: string }[] = [];

  for (const b of [...behaviors.values()].sort((x, y) => x.id - y.id)) {
    const c = data.configs.get(b.id);
    if (!c || !b.customized) continue;

    if (b.slot) {
      if (!c.inUse) continue;
      const l = labels.get(b.id)!;
      const lines = [`${l}: ${l} {`, `    compatible = "zmk,${b.type}";`, `    #binding-cells = <${BINDING_CELLS[b.type] ?? 0}>;`];
      if (c.name) lines.push(`    display-name = "${c.name.replace(/"/g, "'")}";`);
      for (const [name, value] of properties(c, write, label)) {
        if (value === null) continue;
        lines.push(`    ${value === true ? `${name};` : `${name} = ${value.replace(/\n/g, "\n    ")};`}`);
      }
      lines.push("};");
      newNodes.push({ macro: b.type.startsWith("behavior-macro"), text: lines.join("\n") });
      written++;
      continue;
    }

    const d = data.defaults.get(b.id);
    if (!d) {
      warnings.push(`&${b.label}: the firmware's settings could not be read; its changes were not written.`);
      continue;
    }
    const now = properties(c, write, label);
    const was = new Map(properties(d, write, label));
    const changes = now.filter(([name, value]) => !same(value, was.get(name)));
    if (c.name !== d.name) changes.push(["display-name", c.name ? `"${c.name.replace(/"/g, "'")}"` : null]);
    if (!changes.length) continue;

    const code = codeMask(text);
    const open = findOpen(text, code, new RegExp(`(?:^|[\\s;{])${escapeRe(b.label)}\\s*:\\s*[A-Za-z0-9_,.+-]+\\s*\\{`, "g"));
    const override = open < 0 ? findOpen(text, code, new RegExp(`&${escapeRe(b.label)}\\s*\\{`, "g")) : -1;
    if (open >= 0 || override >= 0) {
      text = editNode(text, open >= 0 ? open : override, changes.map(([n, v]) => [n, v]));
    } else {
      // Built into ZMK: override block at the end of the file.
      const body = changes
        .filter(([, v]) => v !== null)
        .map(([n, v]) => `    ${v === true ? `${n};` : `${n} = ${(v as string).replace(/\n/g, "\n    ")};`}`);
      const removed = changes.filter(([, v]) => v === null).map(([n]) => n);
      if (removed.length) warnings.push(`&${b.label}: ${removed.join(", ")} cannot be turned off in an override; set it in a copy instead.`);
      if (body.length) text = `${text.replace(/\n*$/, "\n")}\n&${b.label} {\n${body.join("\n")}\n};\n`;
    }
    written++;
  }

  // New nodes go into the root node's behaviors { } and macros { } blocks.
  for (const macro of [false, true]) {
    const nodes = newNodes.filter((n) => n.macro === macro).map((n) => n.text);
    if (!nodes.length) continue;
    const name = macro ? "macros" : "behaviors";
    const code = codeMask(text);
    const open = findOpen(text, code, new RegExp(`(?:^|\\n)[ \\t]*${name}\\s*\\{`, "g"));
    if (open >= 0) {
      const close = closeOf(text, code, open);
      const indent = indentAt(text, close) + "    ";
      const block = nodes.map((n) => n.replace(/^/gm, indent)).join("\n\n");
      const at = lineStart(text, close);
      text = `${text.slice(0, at).replace(/\n*$/, "\n")}\n${indent}// Made in the management app.\n${block}\n${text.slice(at)}`;
    } else {
      const block = nodes.map((n) => n.replace(/^/gm, "        ")).join("\n\n");
      text = `${text.replace(/\n*$/, "\n")}\n/ {\n    ${name} {\n        // Made in the management app.\n${block}\n    };\n};\n`;
    }
  }

  if (newNodes.length) {
    warnings.push(
      "Behaviors made in the app are written as their own nodes. After flashing, use Reset: the keyboard still keeps them in its free slots and the keys point there.",
    );
  }
  return { text, warnings, written };
}
