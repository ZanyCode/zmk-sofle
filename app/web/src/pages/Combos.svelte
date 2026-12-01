<script lang="ts">
  // Combos (keys pressed together do something else) and layer rules (a layer that turns on while
  // other layers are on: ZMK's conditional layers). Live on the keyboard, saved with the keymap.
  import BindingField from "../components/BindingField.svelte";
  import KeyboardView from "../components/KeyboardView.svelte";
  import SaveBar from "../components/SaveBar.svelte";
  import { cloneCombo, editor } from "../lib/editor.svelte";
  import { keyboard } from "../lib/keyboard.svelte";
  import { legendFor } from "../lib/legends";
  import type { Combo, ConditionalLayer } from "../lib/types";

  const info = $derived(keyboard.combosInfo);
  const keys = $derived(keyboard.layout?.keys ?? []);
  const legends = $derived(keyboard.legends(0));
  const layers = $derived(keyboard.keymap?.layers ?? []);
  const ctx = $derived({ behaviors: keyboard.behaviors, chars: keyboard.chars, layerName: keyboard.layerName });

  const combos = $derived([...keyboard.combos.values()].sort((a, b) => a.slot - b.slot));
  let selected = $state<number | null>(null);
  $effect(() => {
    if (selected === null || !keyboard.combos.has(selected)) selected = combos[0]?.slot ?? null;
  });
  const combo = $derived(selected === null ? undefined : keyboard.combos.get(selected));

  const keyName = (p: number) => legends[p]?.main.replace("\n", " ") || `#${p}`;
  const keyNames = (c: Combo) => c.keyPositions.map(keyName).join(" + ");
  const does = (c: Combo) => legendFor(c.binding, ctx).main.replace("\n", " ") || "nothing";
  const title = (c: Combo) => c.name || keyNames(c);

  function change(label: string, mutate: (c: Combo) => void) {
    if (!combo) return;
    notice = null;
    const next = cloneCombo(combo);
    mutate(next);
    editor.setCombo(next, label);
  }

  let notice = $state<string | null>(null);
  function toggleKey(p: number) {
    notice = null;
    if (recording) {
      draft = draft.includes(p) ? draft.filter((x) => x !== p) : [...draft, p];
      return;
    }
    if (!combo || editor.busy) return;
    const has = combo.keyPositions.includes(p);
    if (has && combo.keyPositions.length <= 2) {
      notice = "A combo needs at least two keys. Add another key first, or delete the combo.";
      return;
    }
    if (!has && combo.keyPositions.length >= (info?.maxKeysPerCombo ?? 8)) {
      notice = `A combo can have at most ${info?.maxKeysPerCombo ?? 8} keys.`;
      return;
    }
    change("Change combo keys", (c) => (c.keyPositions = has ? c.keyPositions.filter((x) => x !== p) : [...c.keyPositions, p]));
  }

  /** Other combos on exactly the same keys: only one of them can ever run. */
  const sameKeys = $derived.by(() => {
    if (!combo) return [];
    const mine = [...combo.keyPositions].sort((a, b) => a - b).join(",");
    return combos.filter((c) => c.slot !== combo.slot && [...c.keyPositions].sort((a, b) => a - b).join(",") === mine);
  });

  // ---- Layers a combo works on ----
  const allLayers = $derived(!combo || combo.layers === 0);
  function toggleLayer(id: number) {
    change("Change combo layers", (c) => {
      const mask = c.layers === 0 ? 0 : c.layers;
      c.layers = (mask ^ (1 << id)) >>> 0;
    });
  }

  // ---- New combo: press the keys together on the keyboard, or click them ----
  let recording = $state(false);
  let draft = $state<number[]>([]);
  let held = new Set<number>();

  function startRecording() {
    notice = null;
    draft = [];
    held = new Set();
    recording = true;
  }
  function stopRecording() {
    recording = false;
    draft = [];
  }

  $effect(() => {
    if (!recording) return;
    const now = [...keyboard.pressed];
    if (now.length) {
      // Keys going down together: collect them until all are released.
      for (const p of now) held.add(p);
      draft = [...held];
    } else if (held.size) {
      const keysDown = [...held];
      held = new Set();
      if (keysDown.length >= 2) createFrom(keysDown);
      else draft = [];
    }
  });

  function nextName(): string {
    const names = new Set(combos.map((c) => c.name));
    for (let i = 1; ; i++) if (!names.has(`combo_${i}`)) return `combo_${i}`;
  }

  async function createFrom(positions: number[]) {
    const max = info?.maxKeysPerCombo ?? 8;
    if (positions.length > max) {
      notice = `A combo can have at most ${max} keys; ${positions.length} were pressed.`;
      draft = [];
      return;
    }
    recording = false;
    draft = [];
    const slot = await editor.addCombo({
      name: nextName(),
      keyPositions: [...positions].sort((a, b) => a - b),
      binding: editor.nothing ?? { behaviorId: 0, param1: 0, param2: 0 },
      timeoutMs: 50,
      requirePriorIdleMs: -1,
      layers: 0,
      slowRelease: false,
    });
    if (slot !== undefined) {
      selected = slot;
      notice = "New combo. Choose what it does below.";
    }
  }

  const boardMarked = $derived(recording ? draft : (combo?.keyPositions ?? []));

  // ---- Layer rules ----
  const rules = $derived(keyboard.rules);
  const layerIds = $derived(layers.map((l) => l.id));
  const bits = (mask: number) => layerIds.filter((id) => mask & (1 << id));

  function setRule(index: number, mutate: (r: ConditionalLayer) => void, label: string) {
    const next = rules.map((r) => ({ ...r }));
    mutate(next[index]);
    if (next[index].ifLayers & (1 << next[index].thenLayer)) {
      notice = "A rule cannot turn on one of the layers it waits for.";
      return;
    }
    if (!next[index].ifLayers) {
      notice = "A rule needs at least one layer to wait for.";
      return;
    }
    notice = null;
    editor.setRules(next, label);
  }

  function addRule() {
    notice = null;
    const others = layerIds.filter((id) => id !== layerIds[0]);
    if (others.length < 2) {
      notice = "A layer rule needs at least two layers besides the base layer.";
      return;
    }
    const ifLayers = (1 << others[0]) | (others.length > 2 ? 1 << others[1] : 0);
    const then = others.find((id) => !(ifLayers & (1 << id)))!;
    editor.setRules([...rules.map((r) => ({ ...r })), { ifLayers, thenLayer: then }], "New layer rule");
  }

  const removeRule = (index: number) => editor.setRules(rules.filter((_, i) => i !== index), "Delete layer rule");
</script>

<header class="head">
  <div>
    <div class="eyebrow">{keyboard.info?.name ?? "Keyboard"}</div>
    <h1>Combos &amp; layer rules</h1>
  </div>
  <div class="tools">
    <button class="btn icon" aria-label="Undo" title={editor.undoLabel ? `Undo: ${editor.undoLabel}` : "Undo"} disabled={!editor.canUndo || editor.busy} onclick={() => editor.undo()}>
      <svg width="18" height="18" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="m9 14-5-5 5-5 M4 9h10a6 6 0 0 1 0 12h-3" /></svg>
    </button>
    <button class="btn icon" aria-label="Redo" title={editor.redoLabel ? `Redo: ${editor.redoLabel}` : "Redo"} disabled={!editor.canRedo || editor.busy} onclick={() => editor.redo()}>
      <svg width="18" height="18" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="m15 14 5-5-5-5 M20 9H10a6 6 0 0 0 0 12h3" /></svg>
    </button>
    {#if info}
      <button class="record" class:on={recording} disabled={editor.busy || keyboard.combos.size >= info.maxCombos}
        onclick={() => (recording ? stopRecording() : startRecording())}>
        <span class="rec-dot"></span>{recording ? "Listening … click to stop" : "Record a new combo"}
      </button>
    {/if}
  </div>
</header>

<SaveBar />

{#if !info}
  <div class="card empty">
    {keyboard.loadingKeymap ? "Reading from the keyboard …" : "The keyboard reports no combos. Its firmware may be older than the app: update it to edit combos and layer rules."}
  </div>
{:else}
  <section class="card combos" aria-labelledby="combo-title">
    <div class="bar">
      <h2 id="combo-title">Combos</h2>
      {#each combos as c (c.slot)}
        <button class="chip" aria-current={!recording && selected === c.slot ? "true" : undefined} onclick={() => { stopRecording(); notice = null; selected = c.slot; }}>
          {title(c)} <span class="arrow">→</span> {does(c)}
        </button>
      {:else}
        <span class="muted">No combos yet.</span>
      {/each}
      <span class="muted count">{keyboard.combos.size} of {info.maxCombos}</span>
    </div>

    {#if recording}
      <div class="banner rec" role="status">
        <span>Press the keys of the new combo together on the keyboard, or click them below{draft.length ? `: ${draft.map(keyName).join(" + ")}` : ""}.</span>
        <button class="btn small" disabled={draft.length < 2 || editor.busy} onclick={() => createFrom(draft)}>Create combo</button>
        <button class="btn small" onclick={stopRecording}>Cancel</button>
      </div>
    {/if}
    {#if notice || editor.error}
      <div class="banner" role="alert">{editor.error ?? notice}</div>
    {/if}
    {#if !recording && combo && sameKeys.length}
      <div class="banner warn" role="alert">
        {sameKeys.map(title).join(", ")} use{sameKeys.length === 1 ? "s" : ""} the same keys: only one of them can run. Change the keys or the layers they work on.
      </div>
    {/if}

    {#if keys.length}
      <div class="board">
        <KeyboardView {keys} {legends} pressed={keyboard.pressed} marked={boardMarked} dimOthers={boardMarked.length > 0} unit={52}
          onpick={toggleKey} />
      </div>
    {/if}

    {#if combo && !recording}
      <div class="fields">
        <label class="cf">
          <span class="label">Name</span>
          <input type="text" maxlength="23" value={combo.name} disabled={editor.busy} placeholder={keyNames(combo)}
            onchange={(e) => change("Rename combo", (c) => (c.name = e.currentTarget.value.trim().replace(/[^A-Za-z0-9_]/g, "_")))} />
        </label>
        <div class="cf">
          <span class="label">Does</span>
          <BindingField binding={combo.binding} title="Combo {title(combo)}" disabled={editor.busy}
            onchange={(b) => change("Change what the combo does", (c) => (c.binding = b))} />
        </div>
        <label class="cf">
          <span class="label">Keys must go down within</span>
          <span class="unit-input"><input type="number" min="1" max="2000" value={combo.timeoutMs} disabled={editor.busy}
            onchange={(e) => {
              const v = Math.round(Number(e.currentTarget.value));
              if (v > 0) change("Change combo time", (c) => (c.timeoutMs = v));
            }} /><span>ms</span></span>
        </label>
        <label class="cf">
          <span class="label">Ignore while typing faster than</span>
          <span class="unit-input"><input type="number" min="0" max="2000" placeholder="off" value={combo.requirePriorIdleMs >= 0 ? combo.requirePriorIdleMs : ""} disabled={editor.busy}
            onchange={(e) => {
              const raw = e.currentTarget.value.trim();
              change("Change prior idle", (c) => (c.requirePriorIdleMs = raw === "" ? -1 : Math.max(0, Math.round(Number(raw)))));
            }} /><span>ms</span></span>
        </label>
        <div class="cf wide">
          <span class="label">Works on</span>
          <div class="chips">
            <button class="layer-chip" aria-pressed={allLayers} disabled={editor.busy || allLayers}
              onclick={() => change("Combo on all layers", (c) => (c.layers = 0))}>All layers</button>
            {#each layers as l (l.id)}
              <button class="layer-chip" aria-pressed={!allLayers && !!(combo.layers & (1 << l.id))} disabled={editor.busy}
                onclick={() => toggleLayer(l.id)}>{keyboard.layerName(l.id)}</button>
            {/each}
          </div>
          <span class="hint">Only the top active layer counts.</span>
        </div>
        <div class="cf wide row">
          <label class="check"><input type="checkbox" checked={combo.slowRelease} disabled={editor.busy}
            onchange={(e) => change("Change combo release", (c) => (c.slowRelease = e.currentTarget.checked))} />
            Keep it held until the last of its keys is released (otherwise the first)</label>
          <button class="btn danger" disabled={editor.busy} onclick={() => editor.removeCombo(combo!.slot)}>Delete combo</button>
        </div>
      </div>
    {:else if !recording}
      <div class="fields muted">Record a combo, or press "Record a new combo" and click two or more keys.</div>
    {/if}
  </section>

  <section class="card rules" aria-labelledby="rules-title">
    <div class="rules-head">
      <div>
        <h2 id="rules-title">Layer rules</h2>
        <div class="muted">A layer that turns on by itself while other layers are on.</div>
      </div>
      <button class="btn" disabled={editor.busy || rules.length >= info.maxConditionalLayers} onclick={addRule}>+ New rule</button>
    </div>
    {#each rules as r, i (i)}
      <div class="rule">
        <span class="muted">When</span>
        {#each layers.filter((l) => l.id !== layerIds[0]) as l (l.id)}
          {#if l.id !== r.thenLayer}
            <button class="layer-chip" aria-pressed={!!(r.ifLayers & (1 << l.id))} disabled={editor.busy}
              onclick={() => setRule(i, (x) => (x.ifLayers = (x.ifLayers ^ (1 << l.id)) >>> 0), "Change layer rule")}>{keyboard.layerName(l.id)}</button>
          {/if}
        {/each}
        <span class="muted">{bits(r.ifLayers).length === 1 ? "is" : "are all"} on, also turn on</span>
        <select value={r.thenLayer} disabled={editor.busy}
          onchange={(e) => setRule(i, (x) => (x.thenLayer = Number(e.currentTarget.value)), "Change layer rule")}>
          {#each layers as l (l.id)}
            {#if !(r.ifLayers & (1 << l.id))}<option value={l.id}>{keyboard.layerName(l.id)}</option>{/if}
          {/each}
        </select>
        <button class="btn icon remove" aria-label="Delete rule" disabled={editor.busy} onclick={() => removeRule(i)}>
          <svg width="16" height="16" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" aria-hidden="true"><path d="M6 6l12 12 M18 6 6 18" /></svg>
        </button>
      </div>
    {:else}
      <div class="muted">No layer rules.</div>
    {/each}
    <div class="hint">
      Highlighted layers must all be on. Classic use: hold Lower and Raise together for an Adjust layer. A combo on the same two
      layer keys fires instead when they go down at the same instant.
    </div>
  </section>
{/if}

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
  h2 {
    margin: 0;
    font-size: 15px;
    font-weight: 650;
  }
  .tools {
    display: flex;
    align-items: center;
    gap: 8px;
  }
  .record {
    display: inline-flex;
    align-items: center;
    gap: 9px;
    height: 40px;
    padding: 0 16px;
    border-radius: 10px;
    font: inherit;
    font-weight: 650;
    cursor: pointer;
    border: 0;
    background: var(--accent);
    color: var(--on-accent);
  }
  .record.on {
    border: 1px solid var(--bad);
    background: transparent;
    color: var(--text);
  }
  .record:disabled {
    opacity: 0.5;
    cursor: default;
  }
  .rec-dot {
    width: 10px;
    height: 10px;
    border-radius: 50%;
    background: var(--bad);
  }
  .record.on .rec-dot {
    box-shadow: 0 0 0 4px color-mix(in srgb, var(--bad) 25%, transparent);
  }
  .combos {
    padding: 0;
    overflow: hidden;
  }
  .bar {
    display: flex;
    flex-wrap: wrap;
    align-items: center;
    gap: 10px 12px;
    padding: 14px 20px;
    border-bottom: 1px solid var(--border);
    background: var(--surface-2);
  }
  .bar h2 {
    margin-right: 6px;
  }
  .count {
    margin-left: auto;
    font-size: 12.5px;
  }
  .chip {
    height: 34px;
    padding: 0 12px;
    border-radius: 9px;
    border: 1px solid var(--border-strong);
    background: var(--surface);
    color: var(--text);
    font: inherit;
    font-size: 13px;
    font-weight: 600;
    cursor: pointer;
  }
  .chip[aria-current="true"] {
    border-color: color-mix(in srgb, var(--accent) 45%, transparent);
    background: var(--accent-soft);
    color: var(--accent-text);
  }
  .arrow {
    color: var(--muted);
  }
  .banner {
    margin: 16px 20px 0;
    padding: 12px 14px;
    border-radius: 12px;
    border: 1px solid var(--border-strong);
    background: var(--surface-2);
    font-size: 13px;
    display: flex;
    flex-wrap: wrap;
    align-items: center;
    gap: 10px;
  }
  .banner span {
    flex: 1 1 320px;
  }
  .banner.rec {
    border-color: color-mix(in srgb, var(--bad) 40%, transparent);
    background: color-mix(in srgb, var(--bad) 10%, transparent);
  }
  .banner.warn {
    border-color: var(--warn);
    background: var(--warn-soft);
  }
  .board {
    padding: 16px 12px 4px;
    overflow-x: auto;
    display: flex;
    justify-content: center;
  }
  .fields {
    display: grid;
    grid-template-columns: repeat(auto-fit, minmax(230px, 1fr));
    gap: 16px 20px;
    padding: 16px 20px 20px;
    border-top: 1px solid var(--border);
  }
  .cf {
    display: flex;
    flex-direction: column;
    gap: 6px;
    min-width: 0;
  }
  .cf.wide {
    grid-column: 1 / -1;
  }
  .cf.row {
    flex-direction: row;
    flex-wrap: wrap;
    align-items: center;
    justify-content: space-between;
    gap: 12px;
  }
  .label {
    font-size: 12px;
    font-weight: 600;
    color: var(--muted);
  }
  input[type="text"],
  select {
    height: 40px;
    padding: 0 10px;
    border-radius: 10px;
    border: 1px solid var(--border-strong);
    background: var(--surface);
    color: var(--text);
    font: inherit;
  }
  .unit-input {
    display: flex;
    align-items: center;
    height: 40px;
    padding: 0 12px;
    border-radius: 10px;
    border: 1px solid var(--border-strong);
    background: var(--surface);
  }
  .unit-input input {
    width: 100%;
    border: 0;
    outline: 0;
    background: transparent;
    color: var(--text);
    font: inherit;
  }
  .unit-input span {
    color: var(--muted);
    font-size: 13px;
  }
  .chips {
    display: flex;
    flex-wrap: wrap;
    gap: 6px;
  }
  .layer-chip {
    height: 32px;
    padding: 0 11px;
    border-radius: 8px;
    border: 1px dashed var(--border-strong);
    background: transparent;
    color: var(--muted);
    font: inherit;
    font-size: 13px;
    cursor: pointer;
  }
  .layer-chip[aria-pressed="true"] {
    border: 1px solid transparent;
    background: var(--accent-soft);
    color: var(--accent-text);
    font-weight: 600;
  }
  .layer-chip:disabled {
    cursor: default;
  }
  .check {
    display: flex;
    align-items: center;
    gap: 8px;
    font-size: 13px;
    cursor: pointer;
  }
  .check input {
    width: 17px;
    height: 17px;
    accent-color: var(--accent);
    margin: 0;
  }
  .danger {
    color: var(--bad);
  }
  .rules {
    padding: 20px 22px;
    display: flex;
    flex-direction: column;
    gap: 14px;
  }
  .rules-head {
    display: flex;
    flex-wrap: wrap;
    align-items: center;
    justify-content: space-between;
    gap: 12px;
  }
  .rule {
    display: flex;
    flex-wrap: wrap;
    align-items: center;
    gap: 8px 10px;
    padding: 14px 16px;
    border-radius: 14px;
    background: var(--surface-2);
    border: 1px solid var(--border);
  }
  .rule select {
    height: 34px;
  }
  .remove {
    margin-left: auto;
  }
  .muted {
    color: var(--muted);
    font-size: 13px;
  }
  .hint {
    font-size: 12.5px;
    color: var(--faint);
  }
  .empty {
    color: var(--muted);
  }
</style>
