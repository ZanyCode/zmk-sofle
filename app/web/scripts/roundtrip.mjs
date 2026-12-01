// Export round trip (scripts/test-roundtrip.ps1 runs it): Export must write files that build into
// a firmware doing what the keyboard did. Snapshots come from `sofle snapshot <file>`.
//
//   node scripts/roundtrip.mjs export <snapshot.json> [--dry-run]
//       Writes config/eyelash_sofle.keymap and .conf as the app's Export does (keymap with
//       behaviors, combos and layer rules; device settings). --dry-run writes nothing and exits 3
//       when a file would change (the keyboard holds something the files do not).
//   node scripts/roundtrip.mjs compare <before.json> <after.json>
//       Compares what the keyboard does, not how: layers by position, behaviors by their settings
//       (a new behavior in a free slot becomes a devicetree node of its own after the build),
//       combos and layer rules as sets, device settings on both halves. Exits 1 on a difference.
import { build } from "rolldown";
import fs from "node:fs";
import path from "node:path";
import { fileURLToPath, pathToFileURL } from "node:url";

const here = path.dirname(fileURLToPath(import.meta.url));
const configDir = path.resolve(here, "../../../config");
const [command, ...rest] = process.argv.slice(2);
const files = rest.filter((a) => !a.startsWith("--"));
const read = (file) => JSON.parse(fs.readFileSync(file, "utf8"));

if (command === "export" && files.length === 1) process.exit(await exportFiles(read(files[0]), rest.includes("--dry-run")));
if (command === "compare" && files.length === 2) process.exit(compare(read(files[0]), read(files[1])));
console.error("Usage: roundtrip.mjs export <snapshot.json> [--dry-run] | compare <before.json> <after.json>");
process.exit(2);

async function exportFiles(snap, dryRun) {
  const entry = path.join(here, ".roundtrip-entry.ts");
  const out = path.join(here, ".roundtrip.bundle.mjs");
  fs.writeFileSync(entry, 'export { exportKeymap } from "../src/lib/export";\nexport { exportConf } from "../src/lib/exportConf";\n');
  try {
    await build({ input: entry, platform: "node", output: { file: out, format: "esm" }, logLevel: "silent" });
  } finally {
    fs.rmSync(entry);
  }
  const { exportKeymap, exportConf } = await import(pathToFileURL(out).href);
  fs.rmSync(out);

  // The same inputs the app's Export dialogs build (Keymap.svelte, Device.svelte, behaviors.ts).
  const behaviors = new Map(snap.behaviors.map((b) => [b.id, b]));
  const configs = new Map(snap.configs.map((c) => [c.id, c.config]));
  const defaults = new Map(snap.defaults.map((c) => [c.id, { ...c.config, name: "" }]));
  const keymap = snap.keymap;
  for (const layer of keymap.layers) layer.sensorBindings ??= [];
  const layerName = (id) => {
    const index = keymap.layers.findIndex((l) => l.id === id);
    const name = keymap.layers[index]?.name?.trim();
    return name || (index <= 0 ? (index === 0 ? "Base" : `Layer ${id}`) : `Layer ${index}`);
  };
  const combos = snap.combosInfo ? { combos: snap.combos.filter((c) => c.keyPositions?.length), rules: snap.combosInfo.conditionalLayers ?? [], layerName } : undefined;

  let status = 0;
  const keymapPath = path.join(configDir, "eyelash_sofle.keymap");
  const keymapText = fs.readFileSync(keymapPath, "utf8");
  const k = exportKeymap(keymapText, keymap, behaviors, { configs, defaults }, combos);
  report(keymapPath, keymapText, k.text, k.warnings, `${k.behaviorsWritten} behaviors written${k.renumbered ? ", layers renumbered" : ""}`);

  if (snap.settings?.current) {
    const confPath = path.join(configDir, "eyelash_sofle.conf");
    const confText = fs.readFileSync(confPath, "utf8");
    const crlf = confText.includes("\r\n");
    const s = snap.settings;
    const c = exportConf(confText.replace(/\r\n/g, "\n"), s.current, s.defaults, s.features);
    const text = crlf ? c.text.replace(/\n/g, "\r\n") : c.text;
    report(confPath, confText, text, c.warnings, c.changed.length ? `options: ${c.changed.join(", ")}` : "no options");
  }
  return status;

  function report(file, before, after, warnings, what) {
    const name = path.basename(file);
    for (const w of warnings) console.log(`  warning (${name}): ${w}`);
    if (before === after) {
      console.log(`${name}: unchanged`);
      return;
    }
    const old = new Set(before.split(/\r?\n/));
    const lines = after.split(/\r?\n/).filter((l) => !old.has(l));
    console.log(`${name}: ${lines.length} new or changed lines (${what})${dryRun ? " [dry run]" : ""}`);
    for (const l of lines.slice(0, 40)) console.log(`    ${l}`);
    if (dryRun) status = 3;
    else fs.writeFileSync(file, after);
  }
}

/** What the keyboard does, in a form that does not depend on behavior ids or layer ids. */
function normalize(snap) {
  const behaviors = new Map(snap.behaviors.map((b) => [b.id, b]));
  const configs = new Map(snap.configs.map((c) => [c.id, c.config]));
  const layerIndex = new Map(snap.keymap.layers.map((l, i) => [l.id, i]));
  const layer = (id) => (layerIndex.has(id) ? `L${layerIndex.get(id)}` : `L?${id}`);
  const layerMask = (mask) => snap.keymap.layers.flatMap((l, i) => ((mask >>> l.id) & 1 ? [i] : [])).join(",") || "-";
  const hasLayerParam = (b, which) => (b.metadata ?? []).some((s) => (s[which] ?? []).some((v) => v.layerId));

  const described = new Map();
  /** A behavior: its label, or its settings for a configurable one (nested behaviors resolved). */
  function behavior(id) {
    if (described.has(id)) return described.get(id);
    const b = behaviors.get(id);
    let text;
    if (!b) text = `?${id}`;
    else if (!b.configurable || !configs.has(id)) text = `&${b.label}`;
    else {
      const c = structuredClone(configs.get(id));
      delete c.name;
      delete c.inUse;
      const ht = c.holdTap;
      if (ht) {
        ht.holdBehaviorId = behavior(ht.holdBehaviorId);
        ht.tapBehaviorId = behavior(ht.tapBehaviorId);
        ht.holdTriggerKeyPositions = [...(ht.holdTriggerKeyPositions ?? [])].sort((x, y) => x - y);
      }
      if (c.modMorph) {
        c.modMorph.normal = binding(c.modMorph.normal);
        c.modMorph.morph = binding(c.modMorph.morph);
      }
      if (c.macro) c.macro.steps = c.macro.steps.map((s) => (s.type === "MACRO_STEP_BEHAVIOR" ? `${binding(s.binding)}` : `${s.type}(${s.binding?.param1 ?? 0})`));
      if (c.tapDance) c.tapDance.bindings = c.tapDance.bindings.map(binding);
      if (c.stickyKey) c.stickyKey.behaviorId = behavior(c.stickyKey.behaviorId);
      text = `${b.type.replace("behavior-", "")}${JSON.stringify(c)}`;
    }
    described.set(id, text);
    return text;
  }
  function binding(x) {
    if (!x || !x.behaviorId) return "&trans";
    const b = behaviors.get(x.behaviorId);
    const p = (which, v) => (b && hasLayerParam(b, which) ? layer(v) : String(v ?? 0));
    return `${behavior(x.behaviorId)} ${p("param1", x.param1)} ${p("param2", x.param2)}`;
  }

  return {
    layers: snap.keymap.layers.map((l, i) => ({
      index: i,
      name: l.name ?? "",
      bindings: l.bindings.map(binding),
      sensors: (l.sensorBindings ?? []).map(binding),
    })),
    availableLayers: snap.keymap.availableLayers,
    combos: snap.combos
      .filter((c) => c.keyPositions?.length)
      .map((c) => JSON.stringify({
        name: c.name, keys: [...c.keyPositions].sort((x, y) => x - y), binding: binding(c.binding), timeoutMs: c.timeoutMs,
        requirePriorIdleMs: c.requirePriorIdleMs, layers: layerMask(c.layers), slowRelease: !!c.slowRelease,
      }))
      .sort(),
    rules: (snap.combosInfo?.conditionalLayers ?? []).map((r) => `${layerMask(r.ifLayers)} -> ${layer(r.thenLayer)}`).sort(),
    settings: snap.settings?.current ? JSON.stringify(snap.settings.current) : "-",
    rightSettings: snap.settings?.right ? JSON.stringify(snap.settings.right) : "-",
  };
}

function compare(a, b) {
  const x = normalize(a), y = normalize(b);
  const diffs = [];
  const diff = (what, p, q) => {
    if (JSON.stringify(p) !== JSON.stringify(q)) diffs.push(`${what}:\n      before ${typeof p === "string" ? p : JSON.stringify(p)}\n      after  ${typeof q === "string" ? q : JSON.stringify(q)}`);
  };
  diff("layer count", x.layers.length, y.layers.length);
  for (let i = 0; i < Math.min(x.layers.length, y.layers.length); i++) {
    const p = x.layers[i], q = y.layers[i];
    diff(`layer ${i} name`, p.name, q.name);
    for (let k = 0; k < Math.max(p.bindings.length, q.bindings.length); k++) diff(`layer ${i} key ${k}`, p.bindings[k], q.bindings[k]);
    for (let k = 0; k < Math.max(p.sensors.length, q.sensors.length); k++) diff(`layer ${i} knob ${k}`, p.sensors[k], q.sensors[k]);
  }
  diff("free layer slots", x.availableLayers, y.availableLayers);
  for (const c of x.combos.filter((c) => !y.combos.includes(c))) diffs.push(`combo only before: ${c}`);
  for (const c of y.combos.filter((c) => !x.combos.includes(c))) diffs.push(`combo only after: ${c}`);
  for (const r of x.rules.filter((r) => !y.rules.includes(r))) diffs.push(`layer rule only before: ${r}`);
  for (const r of y.rules.filter((r) => !x.rules.includes(r))) diffs.push(`layer rule only after: ${r}`);
  diff("device settings (left)", x.settings, y.settings);
  diff("device settings (right)", x.rightSettings, y.rightSettings);
  if (b.unsaved) diffs.push("after: the keyboard has unsaved changes");

  console.log(`Compared ${x.layers.length} layers, ${x.combos.length} combos, ${x.rules.length} layer rules, device settings.`);
  if (!diffs.length) {
    console.log("Same: the keyboard does the same before and after.");
    return 0;
  }
  console.log(`${diffs.length} difference(s):`);
  for (const d of diffs) console.log(`  ${d}`);
  return 1;
}
