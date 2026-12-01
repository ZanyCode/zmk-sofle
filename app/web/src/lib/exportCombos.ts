// Export of combos and layer rules (phase 4): rewrites the keymap file's `combos { }` node
// (compatible "zmk,combos") and `conditional_layers { }` node (compatible
// "zmk,conditional-layers") from what the keyboard has now. Comment lines above a child stay
// with it (combos by name, rules by position). A missing node is added before the keymap node.

import { closeOf, codeMask, indentAt, lineStart } from "./exportBehaviors";
import type { Binding, Combo, ConditionalLayer } from "./types";

export interface CombosExport {
  combos: Combo[];
  rules: ConditionalLayer[];
  /** A layer's name, for naming new rules. */
  layerName: (id: number) => string;
}

interface Writer {
  binding(b: Binding): string;
  /** A layer id as the new file numbers it. */
  layer(id: number): string;
}

interface Child {
  name: string;
  comments: string[];
}

/** The "{" of the node whose body says compatible = "<compatible>"; -1 if none. */
function nodeOpen(text: string, code: Uint8Array, compatible: string): number {
  const re = new RegExp(`compatible\\s*=\\s*"${compatible.replace(/[.,]/g, "\\$&")}"`, "g");
  for (const m of text.matchAll(re)) {
    if (!code[m.index!]) continue;
    let depth = 0;
    for (let i = m.index! - 1; i >= 0; i--) {
      if (!code[i]) continue;
      if (text[i] === "}") depth++;
      else if (text[i] === "{" && depth-- === 0) return i;
    }
  }
  return -1;
}

/** Child nodes directly in the body between `open` and `close`, with the comment lines above. */
function children(text: string, code: Uint8Array, open: number, close: number): Child[] {
  const out: Child[] = [];
  for (let i = open + 1; i < close; i++) {
    if (!code[i] || text[i] !== "{") continue;
    const head = text.slice(lineStart(text, i), i).trim().replace(/^[A-Za-z0-9_]+\s*:\s*/, "");
    const comments: string[] = [];
    let line = lineStart(text, i);
    while (line > open + 1) {
      const prev = lineStart(text, line - 1);
      const content = text.slice(prev, line - 1).trim();
      if (!content.startsWith("//")) break;
      comments.unshift(content);
      line = prev;
    }
    out.push({ name: head, comments });
    i = closeOf(text, code, i);
    if (i < 0) break;
  }
  return out;
}

const nodeName = (name: string) => name.toLowerCase().replace(/[^a-z0-9_]+/g, "_").replace(/^_+|_+$/g, "");

function uniqueNames() {
  const used = new Set<string>();
  return (name: string) => {
    let n = name, i = 2;
    while (used.has(n)) n = `${name}_${i++}`;
    used.add(n);
    return n;
  };
}

const ids = (mask: number) => [...Array(32).keys()].filter((i) => (mask >>> 0) & (1 << i));

/** Replaces (or adds) the node with `compatible`; `blocks` builds its children. */
function writeNode(
  text: string,
  compatible: string,
  nodeLabel: string,
  blocks: (old: Child[], child: string, prop: string) => string[],
): string {
  const code = codeMask(text);
  let open = nodeOpen(text, code, compatible);
  if (open < 0) {
    // Add it before the keymap node.
    const keymap = nodeOpen(text, code, "zmk,keymap");
    if (keymap < 0) return text;
    const at = lineStart(text, keymap);
    const indent = indentAt(text, keymap);
    text = `${text.slice(0, at)}${indent}${nodeLabel} {\n${indent}    compatible = "${compatible}";\n${indent}};\n\n${text.slice(at)}`;
    return writeNode(text, compatible, nodeLabel, blocks);
  }
  const close = closeOf(text, code, open);
  const indent = indentAt(text, open);
  const child = indent + "    ";
  const list = blocks(children(text, code, open, close), child, child + "    ");
  const body = `{\n${child}compatible = "${compatible}";\n${list.length ? "\n" + list.join("\n\n") + "\n" : ""}${indent}}`;
  return text.slice(0, open) + body + text.slice(close + 1);
}

/** `text` with LF line ends; returns the new text. */
export function exportCombos(text: string, data: CombosExport, writer: Writer): string {
  text = writeNode(text, "zmk,combos", "combos", (old, child, prop) => {
    const unique = uniqueNames();
    return [...data.combos]
      .sort((a, b) => a.slot - b.slot)
      .map((c) => {
        const name = unique(nodeName(c.name) || `combo_${c.slot}`);
        const comments = old.find((o) => o.name === name)?.comments ?? [];
        const lines = [...comments.map((l) => child + l), `${child}${name} {`];
        lines.push(`${prop}bindings = <${writer.binding(c.binding)}>;`);
        lines.push(`${prop}key-positions = <${c.keyPositions.join(" ")}>;`);
        if (c.timeoutMs !== 50) lines.push(`${prop}timeout-ms = <${c.timeoutMs}>;`);
        if (c.requirePriorIdleMs >= 0) lines.push(`${prop}require-prior-idle-ms = <${c.requirePriorIdleMs}>;`);
        if (c.layers) lines.push(`${prop}layers = <${ids(c.layers).map((id) => writer.layer(id)).join(" ")}>;`);
        if (c.slowRelease) lines.push(`${prop}slow-release;`);
        lines.push(`${child}};`);
        return lines.join("\n");
      });
  });

  text = writeNode(text, "zmk,conditional-layers", "conditional_layers", (old, child, prop) => {
    const unique = uniqueNames();
    return data.rules.map((r, i) => {
      const name = unique(old[i]?.name || nodeName(data.layerName(r.thenLayer)) || `rule_${i + 1}`);
      const lines = [...(old[i]?.comments ?? []).map((l) => child + l), `${child}${name} {`];
      lines.push(`${prop}if-layers = <${ids(r.ifLayers).map((id) => writer.layer(id)).join(" ")}>;`);
      lines.push(`${prop}then-layer = <${writer.layer(r.thenLayer)}>;`);
      lines.push(`${child}};`);
      return lines.join("\n");
    });
  });
  return text;
}
