// Checks Export to .keymap against the real keyboard: run `sofle keymap --json > keymap.json`
// first, then: node scripts/test-export.mjs <keymap.json> [<file.keymap>] [--write <out>]
// Without changes on the keyboard, the export must describe the same keymap as the file:
// the script prints a diff of the layer nodes (formatting may differ, bindings may not).
import { build } from "rolldown";
import fs from "node:fs";
import path from "node:path";
import { fileURLToPath, pathToFileURL } from "node:url";

const here = path.dirname(fileURLToPath(import.meta.url));
const writeAt = process.argv.indexOf("--write");
const positional = process.argv.slice(2).filter((a, i) => !a.startsWith("--") && i + 2 !== writeAt + 1);
const [jsonPath, keymapPath = path.resolve(here, "../../../config/eyelash_sofle.keymap")] = positional;

const out = path.join(here, ".test-export.bundle.mjs");
await build({ input: path.resolve(here, "../src/lib/export.ts"), platform: "node", output: { file: out, format: "esm" }, logLevel: "silent" });
const { exportKeymap } = await import(pathToFileURL(out).href);
fs.rmSync(out);

const data = JSON.parse(fs.readFileSync(jsonPath, "utf8"));
const behaviors = new Map(data.behaviors.map((b) => [b.id, b]));
const original = fs.readFileSync(keymapPath, "utf8");
const result = exportKeymap(original, data.keymap, behaviors);
if (writeAt > 0) fs.writeFileSync(process.argv[writeAt + 1], result.text);

console.log(`changed: ${result.changed}, warnings: ${result.warnings.length ? result.warnings.join(" | ") : "none"}`);

// Compare bindings token by token, layer by layer (whitespace-insensitive).
const layers = (text) => {
  const node = text.slice(text.search(/compatible\s*=\s*"zmk,keymap"/));
  return [...node.matchAll(/(\w+)\s*\{([^{}]*)\}/g)].map((m) => ({
    name: m[1],
    display: /display-name\s*=\s*"([^"]*)"/.exec(m[2])?.[1] ?? "",
    bindings: (/\bbindings\s*=\s*<([^>]*)>/.exec(m[2])?.[1] ?? "").trim().split(/\s+/).join(" "),
    sensors: (/sensor-bindings\s*=\s*<([^>]*)>/.exec(m[2])?.[1] ?? "").trim(),
    reserved: /status\s*=\s*"reserved"/.test(m[2]),
  }));
};
const a = layers(original.replace(/\r\n/g, "\n"));
const b = layers(result.text.replace(/\r\n/g, "\n"));
console.log(`layers: file ${a.length}, export ${b.length}`);
for (let i = 0; i < Math.max(a.length, b.length); i++) {
  const x = a[i], y = b[i];
  if (!x || !y) { console.log(`  #${i}: only in ${x ? "file" : "export"}`); continue; }
  for (const k of ["name", "display", "sensors", "reserved"]) if (x[k] !== y[k]) console.log(`  #${i} ${k}: file "${x[k]}" / export "${y[k]}"`);
  const xt = x.bindings.split(" "), yt = y.bindings.split(" ");
  if (x.bindings !== y.bindings) {
    // Token-level diff of the bindings: group by "&" cells.
    const cells = (t) => t.join(" ").split(/(?=&)/).map((c) => c.trim());
    const xc = cells(xt), yc = cells(yt);
    const diffs = [];
    for (let j = 0; j < Math.max(xc.length, yc.length); j++) if (xc[j] !== yc[j]) diffs.push(`${j}: ${xc[j]} -> ${yc[j]}`);
    console.log(`  #${i} ${x.name}: ${diffs.length} cells differ`);
    for (const d of diffs) console.log(`      ${d}`);
  }
}
