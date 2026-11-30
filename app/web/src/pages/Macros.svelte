<script lang="ts">
  // Macros: their steps and timing, live on the keyboard. New macros take a free slot of the
  // firmware (config/behavior_slots.dtsi).
  import BehaviorHeader from "../components/behaviors/BehaviorHeader.svelte";
  import BindingField from "../components/BindingField.svelte";
  import KeyPicker from "../components/KeyPicker.svelte";
  import SaveBar from "../components/SaveBar.svelte";
  import { freeSlots, isMacro, newName, textToKeys, usesOf, visibleBehaviors } from "../lib/behaviors";
  import { cloneConfig, editor } from "../lib/editor.svelte";
  import { keyboard } from "../lib/keyboard.svelte";
  import { zmkKeyName } from "../lib/keycodes";
  import type { BehaviorConfig, Binding, MacroConfig, MacroStep, MacroStepType } from "../lib/types";

  const macros = $derived(
    visibleBehaviors()
      .filter((b) => isMacro(b) && b.configurable)
      .sort((a, b) => keyboard.behaviorName(a).localeCompare(keyboard.behaviorName(b))),
  );
  let filter = $state("");
  const shown = $derived(macros.filter((b) => keyboard.behaviorName(b).toLowerCase().includes(filter.trim().toLowerCase())));

  let selected = $state<number | null>(null);
  $effect(() => {
    if (selected === null || !macros.some((b) => b.id === selected)) selected = macros[0]?.id ?? null;
  });
  const config = $derived(selected === null ? undefined : keyboard.configs.get(selected));
  const m = $derived(config?.macro);

  function change(label: string, mutate: (m: MacroConfig) => void) {
    if (selected === null || !config) return;
    const next = cloneConfig(config);
    mutate(next.macro!);
    return editor.setConfig(selected, next, label);
  }

  // ---- Steps as people read them ----
  type Mode = "Tap" | "Press" | "Release";
  const MODE_OF: Partial<Record<MacroStepType, Mode>> = { MACRO_STEP_TAP: "Tap", MACRO_STEP_PRESS: "Press", MACRO_STEP_RELEASE: "Release" };
  const PARAM_TEXT: Partial<Record<MacroStepType, string>> = {
    MACRO_STEP_PARAM_1TO1: "Next step's 1st value comes from the key's 1st value",
    MACRO_STEP_PARAM_1TO2: "Next step's 2nd value comes from the key's 1st value",
    MACRO_STEP_PARAM_2TO1: "Next step's 1st value comes from the key's 2nd value",
    MACRO_STEP_PARAM_2TO2: "Next step's 2nd value comes from the key's 2nd value",
  };
  const isModifier = (b: Binding) => {
    const page = (b.param1 >>> 16) & 0xff;
    const id = b.param1 & 0xffff;
    return keyboard.behaviors.get(b.behaviorId)?.type === "behavior-key-press" && page === 7 && id >= 0xe0 && id <= 0xe7;
  };
  const sameBinding = (a: Binding, b: Binding) => a.behaviorId === b.behaviorId && a.param1 >>> 0 === b.param1 >>> 0 && a.param2 >>> 0 === b.param2 >>> 0;

  /** Each step with the mode it runs in and whether it does anything. */
  const rows = $derived.by(() => {
    if (!m) return [];
    let mode: Mode = "Tap";
    let afterPause = false;
    const pressed: Binding[] = [];
    return m.steps.map((s, i) => {
      const modeStep = MODE_OF[s.type];
      if (modeStep) mode = modeStep;
      if (s.type === "MACRO_STEP_PAUSE_FOR_RELEASE") {
        afterPause = true;
        mode = "Tap";
      }
      let noEffect = false;
      if (s.type === "MACRO_STEP_BEHAVIOR") {
        if (mode === "Press") pressed.push(s.binding);
        // Releasing what this macro never pressed: nothing happens (unless the key was held).
        // Modifiers are excepted: a macro may let go of a Shift the user holds.
        if (mode === "Release" && !isModifier(s.binding) && !pressed.some((p) => sameBinding(p, s.binding))) noEffect = true;
      }
      return { step: s, index: i, mode, noEffect, afterPause };
    });
  });
  const stuckRelease = $derived(rows.filter((r) => r.noEffect).length);
  const firstStuck = $derived(rows.find((r) => r.noEffect));

  // ---- Adding steps ----
  /** The mode in effect after the last step. */
  const endMode = $derived(rows.length ? rows[rows.length - 1].mode : "Tap");
  const control = (type: MacroStepType, ms = 0): MacroStep => ({ type, binding: { behaviorId: 0, param1: ms, param2: 0 } });
  const kpId = $derived(editor.behavior("behavior-key-press", "kp")?.id ?? 0);
  const noneId = $derived(editor.behavior("behavior-none")?.id ?? 0);
  const MAX_STEPS = 32;

  let picking = $state<{ mode: Mode; title: string } | null>(null);
  let autoOpenIndex = $state(-1);

  function addKeys(mode: Mode, keys: number[], label: string) {
    change(label, (mc) => {
      if (endMode !== mode) mc.steps.push(control(`MACRO_STEP_${mode.toUpperCase()}` as MacroStepType));
      for (const k of keys) mc.steps.push({ type: "MACRO_STEP_BEHAVIOR", binding: { behaviorId: kpId, param1: k, param2: 0 } });
    });
  }

  function addBehavior() {
    const index = m!.steps.length;
    change("Add step", (mc) => mc.steps.push({ type: "MACRO_STEP_BEHAVIOR", binding: { behaviorId: noneId, param1: 0, param2: 0 } }))?.then(() => (autoOpenIndex = index));
  }

  let textDialog = $state<HTMLDialogElement>();
  let text = $state("");
  const typed = $derived(textToKeys(text, keyboard.chars));
  function addText() {
    textDialog?.close();
    if (typed.keys.length) addKeys("Tap", typed.keys, "Type text");
    text = "";
  }

  const move = (i: number, by: number) =>
    change("Move step", (mc) => {
      const [s] = mc.steps.splice(i, 1);
      mc.steps.splice(i + by, 0, s);
    });

  async function create() {
    const id = await editor.createBehavior("behavior-macro", newName("Macro"), (c: BehaviorConfig) => {
      c.macro!.steps = [];
    });
    if (id !== undefined) selected = id;
  }

  const glyph = (name: string) => [...name.trim()][0] ?? "?";
</script>

<header class="head">
  <div>
    <div class="eyebrow">{keyboard.info?.name ?? "Keyboard"}</div>
    <h1>Macros</h1>
  </div>
  <div class="tools">
    <button class="btn icon" aria-label="Undo" title={editor.undoLabel ? `Undo: ${editor.undoLabel}` : "Undo"} disabled={!editor.canUndo || editor.busy} onclick={() => editor.undo()}>
      <svg width="18" height="18" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="m9 14-5-5 5-5 M4 9h10a6 6 0 0 1 0 12h-3" /></svg>
    </button>
    <button class="btn icon" aria-label="Redo" title={editor.redoLabel ? `Redo: ${editor.redoLabel}` : "Redo"} disabled={!editor.canRedo || editor.busy} onclick={() => editor.redo()}>
      <svg width="18" height="18" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="m15 14 5-5-5-5 M20 9H10a6 6 0 0 0 0 12h3" /></svg>
    </button>
    <button class="btn primary" onclick={create} disabled={editor.busy || !freeSlots("behavior-macro")}
      title={freeSlots("behavior-macro") ? `${freeSlots("behavior-macro")} free` : "No free macro slot left"}>+ New macro</button>
  </div>
</header>

<SaveBar />

<div class="layout">
  <nav class="card list" aria-label="Macros">
    <label class="filter">
      <svg width="15" height="15" viewBox="0 0 24 24" fill="none" stroke="var(--muted)" stroke-width="2" stroke-linecap="round" aria-hidden="true"><path d="M11 4a7 7 0 1 0 0 14a7 7 0 1 0 0-14 M20 20l-4-4" /></svg>
      <input type="search" aria-label="Filter macros" placeholder="Filter" bind:value={filter} />
    </label>
    {#each shown as b (b.id)}
      {@const uses = usesOf(b.id)}
      <button class="item" aria-current={selected === b.id ? "true" : undefined} onclick={() => (selected = b.id)}>
        <span class="glyph">{glyph(keyboard.behaviorName(b))}</span>
        <span class="text">
          <span class="name">{keyboard.behaviorName(b)}</span>
          <span class="sub">{uses[0] ?? "Not on a key"}</span>
        </span>
        {#if b.customized}<span class="dot" title="Changed from the firmware"></span>{/if}
      </button>
    {:else}
      <div class="none">{macros.length ? "No macro matches." : "No macros yet."}</div>
    {/each}
  </nav>

  <div class="detail">
    {#if selected !== null && config && m}
      {#key selected}
        <section class="card cfg-panel" aria-label="Macro">
          <BehaviorHeader id={selected} {config} kind="Macro" onselect={(id) => (selected = id)} />

          {#if stuckRelease && firstStuck}
            <div class="warn" role="alert">
              <span>
                From step {firstStuck.index + 1} on, {stuckRelease} step{stuckRelease === 1 ? " only releases" : "s only release"} keys the macro never pressed,
                so nothing is typed there. Add a "Tap" mode step before step {firstStuck.index + 1}?
              </span>
              <button class="btn small warn-btn" disabled={editor.busy}
                onclick={() => change("Add tap mode", (mc) => mc.steps.splice(firstStuck.index, 0, control("MACRO_STEP_TAP")))}>Add it</button>
            </div>
          {/if}

          <ol class="steps" aria-label="Steps">
            {#each rows as r (r.index)}
              {@const s = r.step}
              <li class:dim={r.noEffect}>
                <span class="n">{r.index + 1}</span>
                {#if s.type === "MACRO_STEP_BEHAVIOR"}
                  <span class="op {r.mode.toLowerCase()}">{r.mode}</span>
                  <BindingField binding={s.binding} title="Step {r.index + 1}" compact disabled={editor.busy} autoOpen={autoOpenIndex === r.index}
                    onchange={(b: Binding) => { autoOpenIndex = -1; change("Change step", (mc) => (mc.steps[r.index].binding = b)); }} />
                  {#if r.noEffect}<span class="flag">no effect</span>{/if}
                {:else if MODE_OF[s.type]}
                  <span class="op mode">Mode</span>
                  <span class="note">From here keys are <strong>{{ Tap: "tapped", Press: "pressed", Release: "released" }[MODE_OF[s.type]!]}</strong>{MODE_OF[s.type] === "Tap" ? " (pressed and released)" : MODE_OF[s.type] === "Press" ? " (and stay down)" : ""}</span>
                {:else if s.type === "MACRO_STEP_WAIT_TIME" || s.type === "MACRO_STEP_TAP_TIME"}
                  <span class="op time">{s.type === "MACRO_STEP_WAIT_TIME" ? "Pause" : "Hold"}</span>
                  <span class="note">
                    {s.type === "MACRO_STEP_WAIT_TIME" ? "From here, pause between steps for" : "From here, hold each tap for"}
                    <input class="cfg-number small" type="number" min="0" max="10000" value={s.binding.param1} disabled={editor.busy}
                      onchange={(e) => change("Change step", (mc) => (mc.steps[r.index].binding.param1 = Math.max(0, Number(e.currentTarget.value) || 0)))} /> ms
                  </span>
                {:else if s.type === "MACRO_STEP_PAUSE_FOR_RELEASE"}
                  <span class="op mode">Wait</span>
                  <span class="note">Until the key is released: the steps below run on release</span>
                {:else}
                  <span class="op mode">Value</span>
                  <span class="note">{PARAM_TEXT[s.type]}</span>
                {/if}
                <span class="grow"></span>
                <span class="row-tools">
                  <button class="btn icon tiny" aria-label="Move step {r.index + 1} up" disabled={editor.busy || r.index === 0} onclick={() => move(r.index, -1)}>↑</button>
                  <button class="btn icon tiny" aria-label="Move step {r.index + 1} down" disabled={editor.busy || r.index === m.steps.length - 1} onclick={() => move(r.index, 1)}>↓</button>
                  <button class="btn icon tiny" aria-label="Remove step {r.index + 1}" disabled={editor.busy} onclick={() => change("Remove step", (mc) => mc.steps.splice(r.index, 1))}>✕</button>
                </span>
              </li>
            {:else}
              <li class="empty">No steps yet: add some below.</li>
            {/each}
          </ol>

          <div class="add">
            <span class="cfg-label">Add step</span>
            {#each ["Tap", "Press", "Release"] as mode (mode)}
              <button class="btn small dashed" disabled={editor.busy || m.steps.length >= MAX_STEPS}
                onclick={() => (picking = { mode: mode as Mode, title: `${mode} which key?` })}>{mode === "Tap" ? "Tap key" : mode}</button>
            {/each}
            <button class="btn small dashed" disabled={editor.busy || m.steps.length >= MAX_STEPS} onclick={() => textDialog?.showModal()}>Type text</button>
            <button class="btn small dashed" disabled={editor.busy || m.steps.length >= MAX_STEPS} onclick={addBehavior}>Run behavior</button>
            <button class="btn small dashed" disabled={editor.busy || m.steps.length >= MAX_STEPS}
              onclick={() => change("Add pause", (mc) => mc.steps.push(control("MACRO_STEP_WAIT_TIME", 100)))}>Pause</button>
            <button class="btn small dashed" disabled={editor.busy || m.steps.length >= MAX_STEPS}
              onclick={() => change("Add wait for release", (mc) => mc.steps.push(control("MACRO_STEP_PAUSE_FOR_RELEASE")))}>Wait for release</button>
            <span class="hint">{m.steps.length} of {MAX_STEPS} steps</span>
          </div>
          {#if picking}
            <KeyPicker title={picking.title} onpick={(u) => { const p = picking!; picking = null; addKeys(p.mode, [u], `Add ${p.mode.toLowerCase()} step`); }} />
          {/if}

          <div class="timing">
            <label class="cfg-field">
              <span class="cfg-label">Pause between steps</span>
              <span class="num"><input class="cfg-number" type="number" min="0" max="10000" value={m.waitMs} disabled={editor.busy}
                onchange={(e) => change("Change pause", (mc) => (mc.waitMs = Math.max(0, Number(e.currentTarget.value) || 0)))} /> ms</span>
            </label>
            <label class="cfg-field">
              <span class="cfg-label">Hold each tap for</span>
              <span class="num"><input class="cfg-number" type="number" min="0" max="10000" value={m.tapMs} disabled={editor.busy}
                onchange={(e) => change("Change tap time", (mc) => (mc.tapMs = Math.max(0, Number(e.currentTarget.value) || 0)))} /> ms</span>
            </label>
            <div class="cfg-field">
              <span class="cfg-label">Takes from the key</span>
              <span class="fixed">{["Nothing", "One value", "Two values"][m.params] ?? m.params} <span class="hint">(fixed by the firmware)</span></span>
            </div>
          </div>
        </section>
      {/key}
    {:else}
      <div class="card empty">
        {keyboard.loadingKeymap ? "Reading from the keyboard …" : macros.length ? "Pick a macro." : "No macros yet. \"+ New macro\" makes one."}
      </div>
    {/if}
  </div>
</div>

<dialog bind:this={textDialog}>
  <h2>Type text</h2>
  <p class="hint">Adds a tap for each character, with the keys of your Windows layout ({keyboard.chars?.name ?? "unknown"}).</p>
  <textarea rows="3" bind:value={text} aria-label="Text"></textarea>
  {#if typed.missing.length}
    <p class="warn-text">No key types {typed.missing.map((c) => `"${c}"`).join(", ")}: {typed.missing.length === 1 ? "it is" : "they are"} left out.</p>
  {/if}
  {#if typed.keys.length}
    <p class="hint">{typed.keys.length} taps: {typed.keys.slice(0, 12).map((k) => zmkKeyName(k)).join(" ")}{typed.keys.length > 12 ? " …" : ""}</p>
  {/if}
  <div class="actions">
    <button class="btn" onclick={() => textDialog?.close()}>Cancel</button>
    <button class="btn primary" disabled={!typed.keys.length || (m?.steps.length ?? 0) + typed.keys.length > MAX_STEPS} onclick={addText}>
      {(m?.steps.length ?? 0) + typed.keys.length > MAX_STEPS ? `Too long (max ${MAX_STEPS} steps)` : "Add"}
    </button>
  </div>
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
    align-items: center;
    gap: 8px;
  }
  .layout {
    display: flex;
    flex-wrap: wrap;
    gap: 20px;
    align-items: flex-start;
  }
  .list {
    flex: 1 1 260px;
    max-width: 340px;
    padding: 10px;
    display: flex;
    flex-direction: column;
    gap: 2px;
  }
  .filter {
    display: flex;
    align-items: center;
    gap: 8px;
    height: 38px;
    margin: 2px 2px 8px;
    padding: 0 10px;
    border-radius: 9px;
    background: var(--surface-2);
    border: 1px solid var(--border);
  }
  .filter input {
    border: 0;
    outline: 0;
    background: transparent;
    color: var(--text);
    font: inherit;
    font-size: 13px;
    width: 100%;
  }
  .item {
    display: flex;
    align-items: center;
    gap: 12px;
    width: 100%;
    min-height: 52px;
    padding: 6px 10px;
    border-radius: 11px;
    border: 1px solid transparent;
    background: transparent;
    color: var(--text);
    font: inherit;
    font-size: 13.5px;
    cursor: pointer;
    text-align: left;
  }
  .item:hover {
    background: var(--surface-2);
  }
  .item[aria-current="true"] {
    border-color: color-mix(in srgb, var(--accent) 45%, transparent);
    background: var(--accent-soft);
  }
  .glyph {
    width: 34px;
    height: 34px;
    flex: none;
    border-radius: 9px;
    display: grid;
    place-items: center;
    font-weight: 700;
    font-size: 16px;
    background: var(--surface-3);
    color: var(--violet);
  }
  .text {
    display: flex;
    flex-direction: column;
    min-width: 0;
    flex: 1;
  }
  .name {
    font-weight: 600;
    white-space: nowrap;
    overflow: hidden;
    text-overflow: ellipsis;
  }
  .sub {
    font-size: 12px;
    color: var(--muted);
    white-space: nowrap;
    overflow: hidden;
    text-overflow: ellipsis;
  }
  .dot {
    flex: none;
    width: 8px;
    height: 8px;
    border-radius: 50%;
    background: var(--accent);
  }
  .none {
    padding: 6px 12px 10px;
    font-size: 12.5px;
    color: var(--faint);
  }
  .detail {
    flex: 3 1 600px;
    min-width: 0;
  }
  .empty {
    color: var(--muted);
  }
  .warn {
    display: flex;
    flex-wrap: wrap;
    align-items: center;
    gap: 10px 14px;
    padding: 12px 14px;
    border-radius: 12px;
    background: var(--warn-soft);
    border: 1px solid var(--warn);
    font-size: 13px;
  }
  .warn span {
    flex: 1 1 320px;
  }
  .warn-btn {
    background: var(--warn);
    color: #1a1205;
    border: 0;
    font-weight: 650;
  }
  .steps {
    list-style: none;
    margin: 0;
    padding: 0;
    display: flex;
    flex-direction: column;
    gap: 6px;
  }
  li {
    display: flex;
    align-items: center;
    gap: 12px;
    min-height: 46px;
    padding: 4px 8px 4px 12px;
    border-radius: 11px;
    background: var(--surface-2);
    border: 1px solid var(--border);
  }
  li.dim {
    opacity: 0.65;
  }
  li.empty {
    color: var(--faint);
    font-size: 13px;
  }
  .n {
    width: 22px;
    flex: none;
    font-size: 12px;
    color: var(--faint);
    font-variant-numeric: tabular-nums;
    text-align: right;
  }
  .op {
    flex: none;
    width: 64px;
    font-size: 12px;
    font-weight: 700;
    letter-spacing: 0.04em;
    text-transform: uppercase;
  }
  .op.tap {
    color: var(--accent-text);
  }
  .op.press {
    color: var(--ok);
  }
  .op.release {
    color: var(--warn);
  }
  .op.mode,
  .op.time {
    color: var(--violet);
  }
  .note {
    font-size: 13px;
    color: var(--muted);
    display: inline-flex;
    align-items: center;
    gap: 6px;
    flex-wrap: wrap;
  }
  .cfg-number.small {
    height: 32px;
    width: 90px;
  }
  .flag {
    font-size: 11.5px;
    font-weight: 650;
    color: var(--warn);
  }
  .grow {
    flex: 1;
  }
  .row-tools {
    display: flex;
    gap: 2px;
  }
  .tiny {
    width: 30px;
    height: 30px;
    min-width: 0;
    padding: 0;
    font-size: 13px;
  }
  .add {
    display: flex;
    flex-wrap: wrap;
    gap: 6px;
    align-items: center;
  }
  .dashed {
    border-style: dashed;
    background: transparent;
  }
  .timing {
    display: grid;
    grid-template-columns: repeat(3, minmax(0, 1fr));
    gap: 14px;
    border-top: 1px solid var(--border);
    padding-top: 16px;
  }
  .num {
    display: flex;
    align-items: center;
    gap: 8px;
    color: var(--muted);
  }
  .fixed {
    height: 40px;
    display: flex;
    align-items: center;
    gap: 6px;
  }
  dialog {
    width: min(560px, calc(100vw - 48px));
    border: 1px solid var(--border-strong);
    border-radius: 16px;
    background: var(--surface);
    color: var(--text);
    padding: 22px 24px;
  }
  dialog::backdrop {
    background: rgba(0, 0, 0, 0.45);
  }
  dialog h2 {
    margin: 0 0 6px;
    font-size: 18px;
  }
  textarea {
    width: 100%;
    box-sizing: border-box;
    padding: 10px;
    border-radius: 10px;
    border: 1px solid var(--border-strong);
    background: var(--surface-2);
    color: var(--text);
    font: inherit;
    resize: vertical;
  }
  .warn-text {
    color: var(--warn);
    font-size: 13px;
  }
  .actions {
    display: flex;
    justify-content: flex-end;
    gap: 10px;
    margin-top: 14px;
  }
  @media (max-width: 900px) {
    .timing {
      grid-template-columns: 1fr;
    }
  }
</style>
