<script lang="ts">
  // The keymap editor (design canvas: Keymap screen). Changes work on the keyboard at once; Save
  // keeps them over a restart; Export writes them into the repo's keymap file.
  import BindingEditor, { type PickTarget } from "../components/BindingEditor.svelte";
  import KeyboardView from "../components/KeyboardView.svelte";
  import KeyPicker from "../components/KeyPicker.svelte";
  import KnobEditor from "../components/KnobEditor.svelte";
  import { whereIs } from "../lib/board";
  import { copyBinding, editor } from "../lib/editor.svelte";
  import { behaviorExportData } from "../lib/behaviors";
  import { BindingWriter, exportKeymap } from "../lib/export";
  import { host } from "../lib/host";
  import { keyboard } from "../lib/keyboard.svelte";
  import { keyLegend } from "../lib/legends";
  import type { Binding, KeymapFile } from "../lib/types";

  const KNOB = -1;

  let layerIndex = $state(0);
  let selected = $state(29);
  let view = $state<"chars" | "positions">("chars");
  let followLive = $state(true);
  let query = $state("");
  let picker = $state<PickTarget | null>(null);
  let pickerFocused = $state(false);
  let swapFrom = $state<number | null>(null);

  const layers = $derived(keyboard.keymap?.layers ?? []);
  const layer = $derived(layers[layerIndex]);
  const legends = $derived(keyboard.legends(layerIndex));
  const legend = $derived(selected === KNOB ? undefined : legends[selected]);
  const binding = $derived(selected === KNOB ? undefined : layer?.bindings[selected]);
  const hasKnob = $derived((layers[0]?.sensorBindings.length ?? 0) > 0);

  // Keep the selected layer in range when layers come and go.
  $effect(() => {
    if (layerIndex >= layers.length && layers.length) layerIndex = layers.length - 1;
  });

  /** The binding as the .keymap file writes it. */
  const codeOf = (b: Binding) => new BindingWriter(keyboard.behaviors, new Map(layers.map((l) => [l.id, l.id]))).binding(b);

  // ---- Knob ----
  function knobText(index: number): { text: string; fallsThrough: boolean } {
    for (let i = index; i >= 0; i--) {
      const s = layers[i]?.sensorBindings[0];
      if (!s || s.behaviorId === 0) continue;
      const b = keyboard.behaviors.get(s.behaviorId);
      const text = b?.type === "behavior-sensor-rotate-var"
        ? `${keyLegend(s.param2, keyboard.chars).main} / ${keyLegend(s.param1, keyboard.chars).main}`
        : (b?.name || b?.displayName || "?");
      return { text, fallsThrough: i !== index };
    }
    return { text: "Nothing", fallsThrough: index > 0 };
  }
  const knob = $derived(knobText(layerIndex));

  // ---- Pressing a key on the keyboard selects it (and the layer it is on) ----
  let lastPressed = new Set<number>();
  $effect(() => {
    const now = new Set(keyboard.pressed);
    // Only while this window has focus: typing in another app must not move the selection.
    if (followLive && !pickerFocused && document.hasFocus()) {
      for (const p of now) {
        if (!lastPressed.has(p)) {
          selected = p;
          layerIndex = keyboard.topLayerIndex;
        }
      }
    }
    lastPressed = now;
  });

  // ---- Search ----
  function matchesIn(index: number): number[] {
    const q = query.trim().toLowerCase();
    if (!q) return [];
    return keyboard
      .legends(index)
      .map((l, i) => ({ l, i }))
      .filter(({ l }) => !l.fallsThrough)
      .filter(({ l }) =>
        q.length === 1
          ? [l.main, l.shift, l.altGr].some((t) => t?.toLowerCase() === q)
          : [l.main, l.hold, l.description, l.code].some((t) => t?.toLowerCase().includes(q)),
      )
      .map(({ i }) => i);
  }
  const matches = $derived(matchesIn(layerIndex));
  const matchCounts = $derived(query.trim() ? layers.map((_, i) => matchesIn(i).length) : []);

  // ---- What turns the selected layer on ----
  const activation = $derived.by(() => {
    if (!layer) return "";
    if (layerIndex === 0) return "Default layer, always on";
    const verbs: Record<string, string> = {
      "behavior-momentary-layer": "hold",
      "behavior-toggle-layer": "toggle",
      "behavior-to-layer": "switch with",
      "behavior-sticky-key": "one-shot",
      "behavior-hold-tap": "hold",
    };
    const refs: string[] = [];
    layers.forEach((l, li) =>
      l.bindings.forEach((b, pos) => {
        const beh = keyboard.behaviors.get(b.behaviorId);
        if (!beh || b.param1 !== layer.id || !verbs[beh.type]) return;
        if (!beh.metadata.some((s) => s.param1.some((v) => v.layerId))) return;
        refs.push(`${verbs[beh.type]} key ${pos} on ${keyboard.layerName(l.id)}`);
        void li;
      }),
    );
    return refs.length ? `On with: ${refs.slice(0, 3).join(" · ")}${refs.length > 3 ? ` (+${refs.length - 3})` : ""}` : "No key turns this layer on (layer rules are not reported yet)";
  });

  // ---- Edits ----
  const change = (b: Binding) => layer && selected !== KNOB && editor.setBinding(layer.id, selected, b);
  const changeKnob = (b: Binding) => layer && editor.setSensorBinding(layer.id, 0, b);

  function pick(p: number) {
    if (swapFrom !== null && layer) {
      const a = swapFrom;
      swapFrom = null;
      if (a !== p)
        editor.setBindings(
          [
            { layerId: layer.id, position: a, binding: copyBinding(layer.bindings[p]) },
            { layerId: layer.id, position: p, binding: copyBinding(layer.bindings[a]) },
          ],
          "Swap keys",
        );
    }
    selected = p;
  }

  function copyToAllLayers() {
    if (!binding || selected === KNOB) return;
    const pos = selected;
    editor.setBindings(
      layers.filter((l) => l.id !== layer.id).map((l) => ({ layerId: l.id, position: pos, binding: copyBinding(binding) })),
      "Copy to all layers",
    );
  }

  function clear() {
    if (!layer) return;
    if (selected === KNOB) return changeKnob({ behaviorId: 0, param1: 0, param2: 0 });
    const b = layerIndex === 0 ? editor.nothing : editor.transparent;
    if (b) change(b);
  }

  let nameDraft = $state("");
  $effect(() => {
    nameDraft = layer ? keyboard.layerName(layer.id) : "";
  });
  function rename() {
    if (layer && nameDraft.trim() && nameDraft.trim() !== keyboard.layerName(layer.id)) editor.renameLayer(layer.id, nameDraft);
    else nameDraft = layer ? keyboard.layerName(layer.id) : "";
  }

  async function addLayer(copyFrom?: number) {
    const index = await editor.addLayer(copyFrom);
    if (index !== undefined) layerIndex = index;
  }

  async function move(delta: number) {
    const to = layerIndex + delta;
    await editor.moveLayer(layerIndex, to);
    if (layers[to]) layerIndex = to;
  }

  // ---- Dialogs: confirmations and Export ----
  let dialog = $state<HTMLDialogElement>();
  let ask = $state<{ title: string; text: string; ok: string; danger?: boolean; run: () => unknown } | null>(null);
  function confirmThen(a: NonNullable<typeof ask>) {
    ask = a;
    exporting = null;
    dialog?.showModal();
  }

  function removeLayer() {
    if (!layer) return;
    const refs = layers.flatMap((l) => l.bindings.filter((b) => b.param1 === layer.id && keyboard.behaviors.get(b.behaviorId)?.metadata.some((s) => s.param1.some((v) => v.layerId)))).length;
    const index = layerIndex;
    confirmThen({
      title: `Remove ${keyboard.layerName(layer.id)}?`,
      text: refs
        ? `${refs} key${refs === 1 ? "" : "s"} switch to this layer; they will do nothing until you point them elsewhere. Undo brings the layer back.`
        : "Undo brings it back, with its keys.",
      ok: "Remove layer",
      danger: true,
      run: async () => {
        await editor.removeLayer(index);
        layerIndex = Math.max(0, index - 1);
      },
    });
  }

  const discard = () =>
    confirmThen({
      title: "Discard the unsaved changes?",
      text: "The keyboard goes back to its last saved keymap. This cannot be undone.",
      ok: "Discard",
      danger: true,
      run: () => editor.discard(),
    });

  const reset = () =>
    confirmThen({
      title: "Reset to the firmware's keymap?",
      text: `Deletes the keymap changes saved on the keyboard (keys, knob, layer names, added and moved layers). The keyboard then does what the firmware was built with (commit ${keyboard.info?.left?.commit ?? "?"}). This cannot be undone: export first to keep the changes.`,
      ok: "Reset keymap",
      danger: true,
      run: () => editor.resetToDefaults(),
    });

  let exporting = $state<{ file: KeymapFile; text: string; warnings: string[]; changed: number; renumbered: boolean; behaviors: number; written?: string; error?: string } | null>(null);
  async function startExport() {
    try {
      const file = await host.call<KeymapFile>("readKeymapFile");
      const result = exportKeymap(file.text, keyboard.keymap!, keyboard.behaviors, await behaviorExportData(),
        keyboard.combosInfo ? { combos: [...keyboard.combos.values()], rules: keyboard.rules, layerName: keyboard.layerName } : undefined);
      const before = new Set(file.text.split(/\r?\n/));
      const changed = result.text.split(/\r?\n/).filter((l) => !before.has(l)).length;
      ask = null;
      exporting = { file, text: result.text, warnings: result.warnings, changed, renumbered: result.renumbered, behaviors: result.behaviorsWritten };
      dialog?.showModal();
    } catch (e) {
      editor.error = (e as Error).message;
    }
  }
  async function writeExport() {
    if (!exporting) return;
    try {
      const r = await host.call<{ path: string }>("writeKeymapFile", { text: exporting.text });
      exporting.written = r.path;
    } catch (e) {
      exporting.error = (e as Error).message;
    }
  }

  function onkeydown(e: KeyboardEvent) {
    const tag = (e.target as HTMLElement).tagName;
    if (tag === "INPUT" || tag === "SELECT" || tag === "TEXTAREA" || pickerFocused || dialog?.open) return;
    const k = e.key.toLowerCase();
    if (e.ctrlKey && k === "z" && !e.shiftKey) editor.undo();
    else if (e.ctrlKey && (k === "y" || (k === "z" && e.shiftKey))) editor.redo();
    else if (e.ctrlKey && k === "s") editor.save();
    else if (k === "escape") swapFrom = null;
    else return;
    e.preventDefault();
  }
</script>

<svelte:window {onkeydown} />

<header class="head">
  <div>
    <div class="eyebrow">{keyboard.info?.name ?? "Keyboard"}</div>
    <h1>Keymap</h1>
  </div>
  <div class="tools">
    <label class="search">
      <svg width="16" height="16" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" aria-hidden="true"
        ><path d="M11 4a7 7 0 1 0 0 14a7 7 0 1 0 0-14 M20 20l-4-4" /></svg
      >
      <input type="search" placeholder="Find a key, e.g. “ä” or “Ctrl”" aria-label="Find a key" bind:value={query}
        onkeydown={(e) => e.key === "Enter" && matches.length && (selected = matches[0])} />
    </label>
    <button class="btn icon" aria-label="Undo" title={editor.undoLabel ? `Undo: ${editor.undoLabel} (Ctrl+Z)` : "Undo"} disabled={!editor.canUndo || editor.busy} onclick={() => editor.undo()}>
      <svg width="18" height="18" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="M9 14 4 9l5-5 M4 9h10a6 6 0 0 1 0 12h-3" /></svg>
    </button>
    <button class="btn icon" aria-label="Redo" title={editor.redoLabel ? `Redo: ${editor.redoLabel} (Ctrl+Y)` : "Redo"} disabled={!editor.canRedo || editor.busy} onclick={() => editor.redo()}>
      <svg width="18" height="18" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="m15 14 5-5-5-5 M20 9H10a6 6 0 0 0 0 12h3" /></svg>
    </button>
    <button class="btn" onclick={startExport} disabled={!keyboard.keymap}>Export to .keymap</button>
    <button class="btn" onclick={reset} disabled={editor.busy}>Reset…</button>
  </div>
</header>

{#if keyboard.unsaved}
  <div class="unsaved" role="status">
    <span class="dot"></span>
    <span><strong>Unsaved changes.</strong> They work on the keyboard now; a restart undoes them until you save.</span>
    <span class="grow"></span>
    <button class="btn small" onclick={discard} disabled={editor.busy}>Discard</button>
    <button class="btn small primary" onclick={() => editor.save()} disabled={editor.busy}>Save to keyboard</button>
  </div>
{/if}
{#if editor.error}
  <div class="error" role="alert">
    {editor.error}
    <button class="btn small" onclick={() => (editor.error = null)}>Dismiss</button>
  </div>
{/if}

<div class="tabs-row">
  <div class="tabs" role="tablist" aria-label="Layers">
    {#each layers as l, i (l.id)}
      {@const active = (keyboard.activeLayers & (1 << l.id)) !== 0}
      <button role="tab" class="tab" aria-selected={i === layerIndex} onclick={() => (layerIndex = i)}>
        <span class="badge">{i}</span>{keyboard.layerName(l.id)}
        {#if matchCounts[i]}<span class="count" title="Matches on this layer">{matchCounts[i]}</span>{/if}
        {#if active && i !== 0}<span class="live-dot" title="Active now"></span>{/if}
      </button>
    {/each}
    <button class="tab new" onclick={() => addLayer()} disabled={editor.busy || !keyboard.keymap?.availableLayers}
      title={keyboard.keymap?.availableLayers ? `${keyboard.keymap.availableLayers} free slots` : "No free layer slots"}>+ New layer</button>
  </div>
  <div class="segmented" role="radiogroup" aria-label="Legends">
    <button role="radio" aria-checked={view === "chars"} onclick={() => (view = "chars")}>Characters</button>
    <button role="radio" aria-checked={view === "positions"} onclick={() => (view = "positions")}>Positions</button>
  </div>
</div>

<section class="card board" aria-label="Layer {layer ? keyboard.layerName(layer.id) : ''}">
  {#if layer}
    <div class="strip">
      <label class="name">
        <span class="eyebrow">Name</span>
        <input class="field" type="text" maxlength={(keyboard.keymap?.maxLayerNameLength ?? 20) - 1} bind:value={nameDraft}
          onblur={rename} onkeydown={(e) => e.key === "Enter" && (e.currentTarget as HTMLInputElement).blur()} />
      </label>
      <span class="activation">
        <svg width="16" height="16" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="m12 3 9 5-9 5-9-5 9-5z M3 13l9 5 9-5" /></svg>
        {activation}
      </span>
      {#if hasKnob}
        <button class="chip knob" aria-pressed={selected === KNOB} onclick={() => (selected = KNOB)} title="Edit what the knob does on this layer">
          Knob: <span class:faded={knob.fallsThrough}>{knob.text}</span>
        </button>
      {/if}
      <span class="grow"></span>
      <button class="btn small icon-sm" aria-label="Move layer left" title="Move left (lower priority)" disabled={layerIndex <= 1 || editor.busy} onclick={() => move(-1)}>←</button>
      <button class="btn small icon-sm" aria-label="Move layer right" title="Move right (higher priority)" disabled={layerIndex === 0 || layerIndex >= layers.length - 1 || editor.busy} onclick={() => move(1)}>→</button>
      <button class="btn small" disabled={editor.busy || !keyboard.keymap?.availableLayers} onclick={() => addLayer(layer.id)}>Duplicate</button>
      <button class="btn small danger" disabled={layerIndex === 0 || editor.busy} onclick={removeLayer}>Remove</button>
    </div>
  {/if}
  <div class="board-wrap">
    {#if keyboard.layout && keyboard.keymap}
      <KeyboardView
        keys={keyboard.layout.keys}
        {legends}
        pressed={keyboard.pressed}
        selected={selected === KNOB ? -1 : selected}
        marked={matches}
        dimOthers={!!query.trim()}
        showPositions={view === "positions"}
        onpick={pick}
      />
    {:else}
      <div class="loading">{keyboard.loadingKeymap ? "Reading the keymap …" : "No keymap"}</div>
    {/if}
  </div>
  <div class="legend">
    <span><i class="sw key"></i>Key</span>
    <span><b class="v">CTRL</b>Hold for</span>
    <span><i class="sw layer"></i>Layer</span>
    <span><i class="sw macro"></i>Macro, shift variant</span>
    <span><i class="sw device"></i>Device</span>
    <span><i class="sw trans"></i>Falls through</span>
    <span><b class="f">~</b><b class="a">ä</b>Shift · AltGr in {keyboard.chars?.name ?? "the Windows layout"}</span>
    <span class="grow"></span>
    {#if swapFrom !== null}
      <span class="swap">Click the key to swap with key {swapFrom} (Esc cancels)</span>
    {:else}
      <label class="follow"><input type="checkbox" bind:checked={followLive} /> Select keys by pressing them</label>
    {/if}
  </div>
</section>

<div class="work">
  <section class="card inspector" aria-labelledby="sel-title">
    {#if selected === KNOB && layer}
      <div class="ins-head">
        <div>
          <div class="eyebrow">Knob · {keyboard.layerName(layer.id)}</div>
          <h2 id="sel-title">{knob.fallsThrough ? `Falls through: ${knob.text}` : knob.text}</h2>
        </div>
        {#if layer.sensorBindings[0]?.behaviorId}<span class="code mono">{codeOf(layer.sensorBindings[0])}</span>{/if}
      </div>
      <KnobEditor binding={layer.sensorBindings[0]} isBase={layerIndex === 0} below={knobText(layerIndex - 1).text} onchange={changeKnob} bind:picker />
    {:else if legend && binding}
      <div class="ins-head">
        <div>
          <div class="eyebrow">{whereIs(selected)}</div>
          <h2 id="sel-title">{legend.fallsThrough ? "Falls through" : legend.description || "Nothing"}</h2>
        </div>
        <span class="code mono">{codeOf(binding)}</span>
      </div>
      <BindingEditor {binding} isBase={layerIndex === 0} below={legend.fallsThrough ? legend.description.replace(/^Falls through to /, "") : undefined}
        onchange={change} bind:picker />
      <div class="actions">
        <button class="btn small" disabled={editor.busy} onclick={copyToAllLayers}>Copy to all layers</button>
        <button class="btn small" aria-pressed={swapFrom !== null} disabled={editor.busy} onclick={() => (swapFrom = swapFrom === null ? selected : null)}>
          {swapFrom === null ? "Swap with…" : "Cancel swap"}
        </button>
        <button class="btn small" disabled={editor.busy} onclick={clear}>Clear</button>
        {#if editor.busy}<span class="hint">Sending …</span>{/if}
      </div>
    {/if}
  </section>

  {#if picker}
    <KeyPicker title={picker.title} value={picker.value} onpick={(u) => picker?.set(u)} bind:focused={pickerFocused} />
  {/if}
</div>

<dialog bind:this={dialog} onclose={() => { ask = null; exporting = null; }}>
  {#if ask}
    <h2>{ask.title}</h2>
    <p>{ask.text}</p>
    <div class="dlg-actions">
      <button class="btn" onclick={() => dialog?.close()}>Cancel</button>
      <button class="btn primary" class:danger-fill={ask.danger} onclick={() => { const run = ask!.run; dialog?.close(); run(); }}>{ask.ok}</button>
    </div>
  {:else if exporting}
    <h2>Export to .keymap</h2>
    {#if exporting.written}
      <p>
        Written to <span class="mono">{exporting.written}</span>. Build the firmware and update the keyboard to make it the
        new default. Then use Reset: the changes saved on the keyboard are in the firmware now{exporting.renumbered ? ", and with moved layers they would land on the wrong ones" : ""}.
      </p>
      <div class="dlg-actions"><button class="btn primary" onclick={() => dialog?.close()}>Done</button></div>
    {:else}
      <p>
        Writes what the keyboard does now (all layers, names, order, knob{exporting.behaviors ? `, and ${exporting.behaviors} changed behavior${exporting.behaviors === 1 ? "" : "s"}` : ""}) into
        <span class="mono">{exporting.file.path}</span>. The rest of the file stays as it is.
        {exporting.changed ? `${exporting.changed} line${exporting.changed === 1 ? "" : "s"} change.` : "Nothing changes: the file already matches."}
      </p>
      {#if exporting.warnings.length}
        <ul class="warnings">{#each exporting.warnings as w (w)}<li>{w}</li>{/each}</ul>
      {/if}
      {#if exporting.error}<p class="err">{exporting.error}</p>{/if}
      <details>
        <summary>Show the new file</summary>
        <pre class="mono">{exporting.text}</pre>
      </details>
      <div class="dlg-actions">
        <button class="btn" onclick={() => dialog?.close()}>Cancel</button>
        <button class="btn primary" disabled={!exporting.changed} onclick={writeExport}>Write file</button>
      </div>
    {/if}
  {/if}
</dialog>

<style>
  .head {
    display: flex;
    flex-wrap: wrap;
    align-items: flex-end;
    justify-content: space-between;
    gap: 16px;
  }
  h1 {
    margin: 4px 0 0;
    font-family: var(--font-display);
    font-size: 30px;
    font-weight: 650;
    letter-spacing: -0.015em;
  }
  .tools {
    display: flex;
    flex-wrap: wrap;
    align-items: center;
    gap: 8px;
  }
  .search {
    display: flex;
    align-items: center;
    gap: 8px;
    height: 40px;
    padding: 0 12px;
    border-radius: 10px;
    border: 1px solid var(--border-strong);
    background: var(--surface);
    min-width: 240px;
    color: var(--muted);
  }
  .search input {
    border: 0;
    outline: 0;
    background: transparent;
    color: var(--text);
    font: inherit;
    width: 100%;
  }
  .unsaved,
  .error {
    display: flex;
    flex-wrap: wrap;
    align-items: center;
    gap: 10px 14px;
    padding: 10px 14px 10px 16px;
    border-radius: 12px;
    border: 1px solid var(--warn);
    background: var(--warn-soft);
    font-size: 13.5px;
    position: sticky;
    top: 8px;
    z-index: 5;
    backdrop-filter: blur(8px);
  }
  .error {
    border-color: var(--bad);
    background: color-mix(in srgb, var(--bad) 12%, transparent);
  }
  .unsaved .dot {
    width: 8px;
    height: 8px;
    border-radius: 50%;
    background: var(--warn);
  }
  .grow {
    flex: 1;
  }
  .tabs-row {
    display: flex;
    flex-wrap: wrap;
    align-items: center;
    justify-content: space-between;
    gap: 12px;
  }
  .tabs {
    display: flex;
    flex-wrap: wrap;
    gap: 6px;
  }
  .tab {
    display: inline-flex;
    align-items: center;
    gap: 8px;
    height: 40px;
    padding: 0 14px 0 8px;
    border-radius: 10px;
    border: 1px solid var(--border-strong);
    background: var(--surface);
    font-weight: 500;
  }
  .tab[aria-selected="true"] {
    border-color: var(--accent);
    background: var(--accent-soft);
    color: var(--accent-text);
    font-weight: 650;
  }
  .tab.new {
    padding: 0 14px;
    border-style: dashed;
    background: transparent;
    color: var(--muted);
  }
  .badge {
    display: inline-grid;
    place-items: center;
    width: 22px;
    height: 22px;
    border-radius: 6px;
    font-size: 11.5px;
    font-weight: 700;
    background: var(--surface-3);
    color: var(--muted);
  }
  .tab[aria-selected="true"] .badge {
    background: var(--accent);
    color: var(--on-accent);
  }
  .count {
    font-size: 11px;
    font-weight: 700;
    padding: 1px 6px;
    border-radius: 999px;
    background: var(--ok-soft);
    color: var(--ok);
  }
  .live-dot {
    width: 7px;
    height: 7px;
    border-radius: 50%;
    background: var(--ok);
  }
  .board {
    padding: 0;
    overflow: hidden;
  }
  .strip {
    display: flex;
    flex-wrap: wrap;
    align-items: center;
    gap: 10px 18px;
    padding: 12px 20px;
    border-bottom: 1px solid var(--border);
    background: var(--surface-2);
    font-size: 13px;
  }
  .name {
    display: flex;
    align-items: center;
    gap: 10px;
  }
  .name .field {
    height: 34px;
    width: 160px;
    font-weight: 600;
  }
  .activation {
    display: inline-flex;
    align-items: center;
    gap: 8px;
    color: var(--muted);
  }
  .activation svg {
    color: var(--accent-text);
    flex: none;
  }
  .knob .faded {
    color: var(--faint);
  }
  .icon-sm {
    width: 34px;
    padding: 0;
  }
  .board-wrap {
    padding: 14px 12px 4px;
    overflow-x: auto;
    display: flex;
    justify-content: safe center;
  }
  .loading {
    height: 340px;
    display: grid;
    place-items: center;
    color: var(--muted);
  }
  .legend {
    display: flex;
    flex-wrap: wrap;
    gap: 6px 16px;
    padding: 8px 20px 14px;
    font-size: 12.5px;
    color: var(--muted);
  }
  .legend span {
    display: inline-flex;
    align-items: center;
    gap: 6px;
  }
  .follow input {
    width: 15px;
    height: 15px;
    accent-color: var(--accent);
  }
  .swap {
    color: var(--accent-text);
    font-weight: 600;
  }
  .sw {
    width: 10px;
    height: 10px;
    border-radius: 3px;
  }
  .sw.key {
    background: var(--key);
    border: 1px solid var(--key-border);
  }
  .sw.layer {
    background: var(--accent-soft);
    border: 1px solid var(--accent);
  }
  .sw.macro {
    background: var(--violet);
  }
  .sw.device {
    background: var(--warn);
  }
  .sw.trans {
    border: 1px dashed var(--faint);
  }
  .legend b {
    font-size: 10px;
  }
  .v {
    color: var(--violet);
  }
  .f {
    color: var(--faint);
  }
  .a {
    color: var(--accent-text);
  }
  .work {
    display: flex;
    flex-wrap: wrap;
    gap: 18px;
    align-items: flex-start;
  }
  .inspector {
    flex: 1 1 380px;
    display: flex;
    flex-direction: column;
    gap: 16px;
  }
  .work > :global(.picker) {
    flex: 2 1 520px;
  }
  .ins-head {
    display: flex;
    flex-wrap: wrap;
    align-items: flex-start;
    justify-content: space-between;
    gap: 12px;
  }
  h2 {
    margin: 2px 0 0;
    font-size: 20px;
    font-weight: 650;
  }
  .code {
    padding: 4px 8px;
    border-radius: 6px;
    background: var(--surface-2);
    border: 1px solid var(--border);
    color: var(--muted);
    user-select: text;
  }
  .actions {
    display: flex;
    flex-wrap: wrap;
    align-items: center;
    gap: 8px;
    border-top: 1px solid var(--border);
    padding-top: 14px;
  }
  .actions [aria-pressed="true"] {
    border-color: var(--accent);
    color: var(--accent-text);
  }
  dialog {
    max-width: 640px;
    width: calc(100% - 48px);
    padding: 22px 24px;
    border-radius: var(--radius);
    border: 1px solid var(--border-strong);
    background: var(--surface);
    color: var(--text);
    box-shadow: var(--shadow);
  }
  dialog::backdrop {
    background: rgb(0 0 0 / 0.5);
  }
  dialog h2 {
    margin: 0 0 8px;
  }
  dialog p {
    color: var(--muted);
    line-height: 1.5;
  }
  .dlg-actions {
    display: flex;
    justify-content: flex-end;
    gap: 8px;
    margin-top: 16px;
  }
  .danger-fill {
    background: var(--bad);
  }
  .warnings {
    color: var(--warn);
    font-size: 13px;
  }
  .err {
    color: var(--bad);
  }
  pre {
    max-height: 300px;
    overflow: auto;
    padding: 10px;
    border-radius: 8px;
    background: var(--surface-2);
    font-size: 11px;
    user-select: text;
  }
</style>
