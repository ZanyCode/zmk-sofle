// Export to .keymap: writes the keyboard's current keymap into the keymap file's `keymap { }`
// node, so the next firmware build starts from what the keyboard does now. Behavior settings
// changed in the app are written too (see exportBehaviors.ts), and so are combos and conditional
// layers (exportCombos.ts) when their data is given; otherwise those stay as they are, except that
// layer numbers in the file follow the layers' new order.
//
// In the file, a layer's id is its position among the keymap node's children (reserved slots
// included). Export writes the layers in their current order, so ids change when layers were
// moved or removed: every layer reference is renumbered.

import { exportBehaviorNodes, slotLabels, type BehaviorExport } from "./exportBehaviors";
import { exportCombos, type CombosExport } from "./exportCombos";
import { canonicalKeyNames, keyNamesUsedIn, zmkKeyName } from "./keycodes";
import type { BehaviorDetails, Binding, Keymap } from "./types";

export interface ExportResult {
  text: string;
  warnings: string[];
  changed: boolean;
  /** Layers were moved or removed: layer numbers in the file changed. */
  renumbered: boolean;
  /** Behaviors whose settings were written (changed nodes, overrides, new nodes). */
  behaviorsWritten: number;
}

interface Child {
  name: string;
  /** Comment lines right above the child node. */
  comments: string[];
  start: number;
  end: number;
}

// ---- Scanning the devicetree source: comments and strings never count as structure. ----

/** Positions of code characters (not in comments or strings), and brace pairs. */
function scan(text: string) {
  const pairs = new Map<number, number>(); // "{" position -> matching "}" position
  const code = new Uint8Array(text.length); // 1 where the character is code
  const stack: number[] = [];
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
    if (c === "{") stack.push(i);
    if (c === "}") {
      const open = stack.pop();
      if (open !== undefined) pairs.set(open, i);
    }
  }
  return { pairs, code };
}

const lineStart = (text: string, pos: number) => text.lastIndexOf("\n", pos - 1) + 1;
const indentOf = (text: string, pos: number) => /^[ \t]*/.exec(text.slice(lineStart(text, pos)))![0];

function findKeymapNode(text: string) {
  const { pairs, code } = scan(text);
  const match = [...text.matchAll(/compatible\s*=\s*"zmk,keymap"\s*;/g)].find((m) => code[m.index!]);
  if (!match) throw new Error('The file has no node with compatible = "zmk,keymap".');
  const at = match.index!;
  // The innermost brace pair around it.
  let open = -1;
  for (const [o, c] of pairs) if (o < at && c > at && o > open) open = o;
  if (open < 0) throw new Error("The keymap node is not closed.");
  const close = pairs.get(open)!;

  // Its direct children: brace pairs inside it that no other inner pair contains.
  const inner = [...pairs].filter(([o, c]) => o > open && c < close).sort((a, b) => a[0] - b[0]);
  const children: Child[] = [];
  let lastEnd = at + match[0].length;
  for (const [o, c] of inner) {
    if (children.length && o < children[children.length - 1].end) continue;
    const headerStart = lineStart(text, o);
    const header = text.slice(headerStart, o);
    const name = /([A-Za-z0-9_,.+-]+)\s*$/.exec(header.replace(/^.*:\s*/, ""))?.[1] ?? `layer_${children.length}`;
    const between = text.slice(lastEnd, headerStart).split("\n").map((l) => l.trim());
    const comments: string[] = [];
    for (let i = between.length - 1; i >= 0; i--) {
      if (between[i].startsWith("//")) comments.unshift(between[i]);
      else if (between[i] !== "" || comments.length) break;
    }
    const end = text.indexOf(";", c) + 1;
    children.push({ name, comments, start: headerStart, end });
    lastEnd = end;
  }
  return { open, close, children, at };
}

/** Bindings per line in the first layer's `bindings = < ... >`: [13, 13, 13, 13, 12] here. */
function rowShape(text: string, child: Child | undefined): { rows: number[]; indent: string } {
  if (!child) return { rows: [], indent: "" };
  const body = text.slice(child.start, child.end);
  const m = /bindings\s*=\s*<([\s\S]*?)>\s*;/.exec(body);
  if (!m) return { rows: [], indent: "" };
  const lines = m[1].split("\n").filter((l) => l.includes("&"));
  return { rows: lines.map((l) => (l.match(/&/g) ?? []).length), indent: /^[ \t]*/.exec(lines[0] ?? "")![0] };
}

// ---- Bindings as text ----

const RGB = ["RGB_TOG", "RGB_ON", "RGB_OFF", "RGB_HUI", "RGB_HUD", "RGB_SAI", "RGB_SAD", "RGB_BRI", "RGB_BRD", "RGB_SPI", "RGB_SPD", "RGB_EFF", "RGB_EFR", "RGB_EFS", "RGB_COLOR_HSB", "RGB_BAT"];
const BT = ["BT_CLR", "BT_NXT", "BT_PRV", "BT_SEL", "BT_CLR_ALL", "BT_DISC"];
const OUT = ["OUT_TOG", "OUT_USB", "OUT_BLE", "OUT_NONE"];
const BL = ["BL_ON", "BL_OFF", "BL_TOG", "BL_INC", "BL_DEC", "BL_CYCLE", "BL_SET"];
const EP = ["EP_OFF", "EP_ON", "EP_TOG"];

const hasLayerParam = (b: BehaviorDetails, which: "param1" | "param2") => b.metadata.some((s) => s[which].some((v) => v.layerId));
const hasKeyParam = (b: BehaviorDetails, which: "param1" | "param2") => b.metadata.some((s) => s[which].some((v) => v.hidUsage));
const paramCount = (b: BehaviorDetails) =>
  b.metadata.some((s) => s.param2.length) ? 2 : b.metadata.some((s) => s.param1.length) ? 1 : 0;

export class BindingWriter {
  warnings: string[] = [];

  constructor(
    private behaviors: Map<number, BehaviorDetails>,
    /** Old layer id -> new layer id. */
    private layerIds: Map<number, number>,
    /** Key names the file already uses, by value. */
    private keyNames?: Map<number, string>,
    /** Labels that replace a behavior's own (free slots written as new nodes), by id. */
    private labels?: Map<number, string>,
  ) {}

  layer(id: number): string {
    const mapped = this.layerIds.get(id);
    if (mapped === undefined) {
      this.warnings.push(`A key refers to layer ${id}, which no longer exists.`);
      return String(id);
    }
    return String(mapped);
  }

  binding(b: Binding): string {
    const behavior = this.behaviors.get(b.behaviorId);
    if (!behavior) {
      this.warnings.push(`Unknown behavior #${b.behaviorId}; written as &none.`);
      return "&none";
    }
    const label = this.labels?.get(b.behaviorId) ?? behavior.label;
    return [`&${label}`, ...this.params(behavior, b.param1 >>> 0, b.param2 >>> 0)].join(" ");
  }

  private params(b: BehaviorDetails, p1: number, p2: number): string[] {
    const key = (v: number) => zmkKeyName(v, this.keyNames);
    switch (b.type) {
      case "behavior-key-press":
      case "behavior-key-toggle":
        return [key(p1)];
      case "behavior-momentary-layer":
      case "behavior-toggle-layer":
      case "behavior-to-layer":
        return [this.layer(p1)];
      case "behavior-sticky-key":
        return [hasLayerParam(b, "param1") ? this.layer(p1) : key(p1)];
      case "behavior-hold-tap":
        return [hasLayerParam(b, "param1") ? this.layer(p1) : key(p1), key(p2)];
      case "behavior-sensor-rotate-var":
        return [key(p1), key(p2)];
      case "behavior-rgb-underglow":
        return p2 === 0 && RGB[p1] && p1 !== 14 ? [RGB[p1]] : [`${RGB[p1] ?? p1}_CMD`.replace(/^(\d+)_CMD$/, "$1"), String(p2)];
      case "behavior-bluetooth":
        return p1 === 3 || p1 === 5 ? [BT[p1], String(p2)] : [BT[p1] ?? String(p1)];
      case "behavior-outputs":
        return [OUT[p1] ?? String(p1)];
      case "behavior-backlight":
        return p1 === 6 ? [BL[p1], String(p2)] : [BL[p1] ?? String(p1)];
      case "behavior-ext-power":
        return [EP[p1] ?? String(p1)];
    }
    // Anything else: as many parameters as the metadata declares.
    const out: string[] = [];
    const count = paramCount(b);
    if (count >= 1) out.push(hasLayerParam(b, "param1") ? this.layer(p1) : hasKeyParam(b, "param1") ? key(p1) : String(p1));
    if (count >= 2) out.push(hasLayerParam(b, "param2") ? this.layer(p2) : hasKeyParam(b, "param2") ? key(p2) : String(p2));
    if (count === 0 && (p1 || p2)) this.warnings.push(`&${b.label} has parameters the keyboard does not describe; they were left out.`);
    return out;
  }
}

/** Bindings in rows, each column padded to its widest cell. */
function formatRows(cells: string[], rows: number[], indent: string): string {
  const shape = rows.length && rows.reduce((a, b) => a + b, 0) === cells.length ? rows : [cells.length];
  const lines: string[][] = [];
  let i = 0;
  for (const n of shape) {
    lines.push(cells.slice(i, i + n));
    i += n;
  }
  const widths: number[] = [];
  for (const line of lines) line.forEach((c, col) => (widths[col] = Math.max(widths[col] ?? 0, c.length)));
  return lines.map((line) => indent + line.map((c, col) => c.padEnd(widths[col])).join("  ").trimEnd()).join("\n");
}

/** Devicetree source without comments and whitespace differences: equal tokens, same meaning. */
const tokens = (s: string) => s.replace(/\/\/[^\n]*|\/\*[\s\S]*?\*\//g, " ").split(/\s+/).filter(Boolean).join(" ");

/** What a layer node says (name, bindings cell by cell, knob), however it is formatted. */
function layerContent(node: string): string {
  const code = node.replace(/\/\/[^\n]*|\/\*[\s\S]*?\*\//g, " ");
  const cells = (prop: string) => {
    const v = new RegExp(`(?<![-\\w])${prop}\\s*=\\s*<([^>]*)>`).exec(code)?.[1];
    return v === undefined ? "" : v.split("&").map((c) => tokens(canonicalKeyNames(c))).filter(Boolean).join(" & ");
  };
  return JSON.stringify([
    /^\s*([\w-]+)/.exec(code)?.[1],
    /display-name\s*=\s*"([^"]*)"/.exec(code)?.[1] ?? "",
    cells("bindings"),
    cells("sensor-bindings"),
    /status\s*=\s*"reserved"/.test(code),
  ]);
}

const nodeName = (name: string) => name.toLowerCase().replace(/[^a-z0-9_]+/g, "_").replace(/^_+|_+$/g, "") || "layer";

export function exportKeymap(
  original: string,
  keymap: Keymap,
  behaviors: Map<number, BehaviorDetails>,
  /** Behavior settings to write as well (phase 3); without it only the keymap is written. */
  behaviorData?: BehaviorExport,
  /** Combos and layer rules to write (phase 4); without it the file's stay. */
  combosData?: CombosExport,
): ExportResult {
  const eol = original.includes("\r\n") ? "\r\n" : "\n";
  const text = original.replace(/\r\n/g, "\n");
  const node = findKeymapNode(text);

  // New ids: the layers' current positions.
  const layerIds = new Map(keymap.layers.map((l, i) => [l.id, i]));
  const identity = keymap.layers.every((l, i) => l.id === i);
  const labels = behaviorData ? slotLabels(behaviors, behaviorData.configs) : new Map<number, string>();
  const writer = new BindingWriter(behaviors, layerIds, keyNamesUsedIn(text.slice(node.open, node.close)), labels);

  const childIndent = node.children[0] ? indentOf(text, node.children[0].start) : indentOf(text, node.at);
  const propIndent = childIndent + "    ";
  const shape = rowShape(text, node.children.find((c) => /bindings\s*=/.test(text.slice(c.start, c.end))));
  const hasEmptyLayer = /#define\s+EMPTY_LAYER\b/.test(text);

  const used = new Set<string>();
  const unique = (name: string) => {
    let n = name, i = 2;
    while (used.has(n)) n = `${name}_${i++}`;
    used.add(n);
    return n;
  };

  const blocks: string[] = [];
  for (const layer of keymap.layers) {
    const original = node.children[layer.id];
    const isNew = !original || original.name.startsWith("reserved");
    const name = unique(isNew ? nodeName(layer.name || `layer_${layerIds.get(layer.id)}`) : original.name);
    const comments = (isNew ? [] : original.comments).map((c) => childIndent + c);
    const lines: string[] = [`${childIndent}${name} {`];
    if (layer.name) lines.push(`${propIndent}display-name = "${layer.name.replace(/"/g, "'")}";`);
    lines.push(`${propIndent}bindings = <`, formatRows(layer.bindings.map((b) => writer.binding(b)), shape.rows, shape.indent), `${propIndent}>;`);
    const sensors = layer.sensorBindings ?? [];
    if (sensors.some((s) => s.behaviorId !== 0)) {
      const cells = sensors.map((s) => (s.behaviorId === 0 ? "&trans" : writer.binding(s)));
      lines.push(`${propIndent}sensor-bindings = <${cells.join(" ")}>;`);
    }
    lines.push(`${childIndent}};`);
    // An unchanged layer keeps its text (alignment, property order, comments inside), so the file
    // only changes where the keyboard does.
    const kept = isNew ? undefined : text.slice(original.start, original.end);
    const block = kept !== undefined && layerContent(kept) === layerContent(lines.join("\n")) ? kept : lines.join("\n");
    blocks.push([...comments, block].join("\n"));
  }
  // Free slots the file already has (and no layer took) stay as they are.
  const takenIds = new Set(keymap.layers.map((l) => l.id));
  const spare = node.children.filter((c, i) => !takenIds.has(i) && /status\s*=\s*"reserved"/.test(text.slice(c.start, c.end)));

  const free = keymap.availableLayers;
  if (free > 0) {
    const reserved: string[] = [];
    for (let i = 0; i < free; i++) {
      const old = spare[i];
      if (old && !used.has(old.name)) {
        used.add(old.name);
        reserved.push([...old.comments.map((c) => childIndent + c), text.slice(old.start, old.end)].join("\n"));
        continue;
      }
      const name = unique(`reserved_${i + 1}`);
      const body = hasEmptyLayer
        ? `${propIndent}bindings = <EMPTY_LAYER>;`
        : `${propIndent}bindings = <\n${formatRows(Array(keymap.layers[0]?.bindings.length ?? 0).fill("&trans"), shape.rows, shape.indent)}\n${propIndent}>;`;
      reserved.push(`${childIndent}${name} {\n${propIndent}status = "reserved";\n${body}\n${childIndent}};`);
    }
    const note = "// Free slots for layers added in the management app (or ZMK Studio).";
    if (!reserved[0].includes(note)) reserved[0] = `${childIndent}${note}\n` + reserved[0];
    blocks.push(...reserved);
  }

  const keymapIndent = indentOf(text, node.open);
  const rebuilt = `{\n${childIndent}compatible = "zmk,keymap";\n\n${blocks.join("\n\n")}\n${keymapIndent}}`;
  // Nothing changed in the node (free slots and spacing included): it stays exactly as it is.
  const unchanged = text.slice(node.open, node.close + 1);
  const body = tokens(unchanged) === tokens(rebuilt) ? unchanged : rebuilt;
  let before = text.slice(0, node.open);
  let after = text.slice(node.close + 1);

  // Layer numbers elsewhere in the file follow the new order.
  if (!identity) {
    const layerLabels = [...behaviors.values()]
      .filter((b) => ["behavior-momentary-layer", "behavior-toggle-layer", "behavior-to-layer"].includes(b.type) || hasLayerParam(b, "param1"))
      .map((b) => b.label);
    const remap = (s: string) =>
      s
        .replace(/\b((?:if-)?layers|then-layer)(\s*=\s*<)([^>]*)>/g, (_, prop, eq, list: string) =>
          `${prop}${eq}${list.replace(/\d+/g, (n) => writer.layer(Number(n)))}>`)
        .replace(new RegExp(`&(${layerLabels.join("|")})(\\s+)(\\d+)\\b`, "g"), (_, label, space, n) => `&${label}${space}${writer.layer(Number(n))}`);
    // Code only: comments keep their text.
    const remapCode = (s: string) =>
      s.replace(/\/\/[^\n]*|\/\*[\s\S]*?\*\/|[^/]+|\//g, (chunk) => (chunk.startsWith("//") || chunk.startsWith("/*") ? chunk : remap(chunk)));
    before = remapCode(before);
    after = remapCode(after);
  }

  let lf = before + body + after;
  if (combosData) {
    const comboWriter = new BindingWriter(behaviors, layerIds, keyNamesUsedIn(text), labels);
    lf = exportCombos(lf, combosData, comboWriter);
    writer.warnings.push(...comboWriter.warnings);
  }
  const behaviorWarnings: string[] = [];
  let behaviorsWritten = 0;
  if (behaviorData) {
    const behaviorWriter = new BindingWriter(behaviors, layerIds, keyNamesUsedIn(text), labels);
    const r = exportBehaviorNodes(lf, behaviors, behaviorData, labels, (b) => behaviorWriter.binding(b));
    lf = r.text;
    behaviorsWritten = r.written;
    behaviorWarnings.push(...r.warnings, ...behaviorWriter.warnings);
  }

  const result = lf.replace(/\n/g, eol);
  const warnings = [...new Set([...writer.warnings, ...behaviorWarnings])];
  if (!identity) {
    // The keyboard saves changes by layer id; the new firmware numbers the layers differently.
    warnings.unshift(
      "Layers were moved or removed, so their numbers change in the file. After flashing it, use Reset: otherwise the changes saved on the keyboard land on the wrong layers.",
    );
  }
  return { text: result, warnings, changed: result !== original, renumbered: !identity, behaviorsWritten };
}
