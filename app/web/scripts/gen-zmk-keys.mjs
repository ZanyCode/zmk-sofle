// Generates src/lib/zmk-keys.json from ZMK's keys.h: every key name the .keymap file can use,
// with its value (modifiers << 24 | page << 16 | id, as bindings carry it) and its description.
// Run after updating zmk/: node scripts/gen-zmk-keys.mjs
import fs from "node:fs";
import path from "node:path";
import { fileURLToPath } from "node:url";

const here = path.dirname(fileURLToPath(import.meta.url));
const dir = path.resolve(here, "../../../zmk/app/include/dt-bindings/zmk");
const read = (f) => fs.readFileSync(path.join(dir, f), "utf8").replace(/\\\r?\n/g, " ");

// Numeric constants: HID usage pages and ids, modifier bits.
const consts = {};
for (const f of ["hid_usage.h", "hid_usage_pages.h", "modifiers.h"]) {
  for (const m of read(f).matchAll(/^#define\s+(\w+)\s+\(?\s*(0x[0-9a-fA-F]+|\d+)\s*\)?/gm)) consts[m[1]] = Number(m[2]);
}
const MODS = { LC: 0x01, LS: 0x02, LA: 0x04, LG: 0x08, RC: 0x10, RS: 0x20, RA: 0x40, RG: 0x80 };

const names = {}; // name -> expression
const comments = {}; // name -> description
const deprecated = new Set();
let lastComment = "";
for (const line of read("keys.h").split(/\r?\n/)) {
  const c = line.match(/^\/\*\s*(.*?)\s*\*\/$/);
  if (c) {
    lastComment = c[1];
    continue;
  }
  const d = line.match(/^#define\s+(\w+)\s+(.*?)\s*(\/\/.*)?$/);
  if (!d) continue;
  names[d[1]] = d[2];
  comments[d[1]] = lastComment;
  if (d[3]?.includes("DEPRECATED")) deprecated.add(d[1]);
}

function evaluate(expr) {
  expr = expr.trim();
  while (expr.startsWith("(") && expr.endsWith(")") && balanced(expr.slice(1, -1))) expr = expr.slice(1, -1).trim();
  let m = expr.match(/^ZMK_HID_USAGE\((\w+),\s*(\w+)\)$/);
  if (m) return (value(m[1]) << 16) | value(m[2]);
  m = expr.match(/^(LC|LS|LA|LG|RC|RS|RA|RG)\((.*)\)$/);
  if (m) return ((MODS[m[1]] << 24) | evaluate(m[2])) >>> 0;
  return value(expr);
}
function value(token) {
  if (/^(0x[0-9a-fA-F]+|\d+)$/.test(token)) return Number(token);
  if (token in consts) return consts[token];
  if (token in names) return evaluate(names[token]);
  throw new Error(`Unknown token ${token}`);
}
function balanced(s) {
  let depth = 0;
  for (const ch of s) {
    if (ch === "(") depth++;
    if (ch === ")" && --depth < 0) return false;
  }
  return depth === 0;
}

// Group the names by value, the defining name first, then its aliases.
const byValue = new Map();
for (const name of Object.keys(names)) {
  if (deprecated.has(name)) continue;
  let v;
  try {
    v = evaluate(names[name]);
  } catch {
    continue;
  }
  if (!byValue.has(v)) byValue.set(v, { v, n: [], d: comments[name] });
  byValue.get(v).n.push(name);
}

const out = [...byValue.values()];
fs.writeFileSync(path.resolve(here, "../src/lib/zmk-keys.json"), JSON.stringify(out));
console.log(`${out.length} key values, ${out.reduce((a, k) => a + k.n.length, 0)} names`);
