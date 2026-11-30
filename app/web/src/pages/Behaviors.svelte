<script lang="ts">
  // Hold-taps, shift variants, tap dances, sticky keys, caps word and key repeat: their settings,
  // live on the keyboard. New ones take a free slot of the firmware (config/behavior_slots.dtsi).
  import BehaviorHeader from "../components/behaviors/BehaviorHeader.svelte";
  import CapsWordEditor from "../components/behaviors/CapsWordEditor.svelte";
  import HoldTapEditor from "../components/behaviors/HoldTapEditor.svelte";
  import ModMorphEditor from "../components/behaviors/ModMorphEditor.svelte";
  import StickyKeyEditor from "../components/behaviors/StickyKeyEditor.svelte";
  import TapDanceEditor from "../components/behaviors/TapDanceEditor.svelte";
  import SaveBar from "../components/SaveBar.svelte";
  import { CAPS_WORD, HOLD_TAP, KEY_REPEAT, MOD_MORPH, STICKY_KEY, TAP_DANCE, freeSlots, keysUsing, newName, usesOf, visibleBehaviors } from "../lib/behaviors";
  import { editor } from "../lib/editor.svelte";
  import { keyboard } from "../lib/keyboard.svelte";
  import type { BehaviorDetails } from "../lib/types";

  const BUILT_IN = new Set(["mt", "lt", "sk", "sl", "gresc", "caps_word", "key_repeat"]);
  const GROUPS: { name: string; types: string[]; builtIn?: boolean }[] = [
    { name: "Tap / hold", types: [HOLD_TAP] },
    { name: "Shift variants", types: [MOD_MORPH] },
    { name: "Tap dances", types: [TAP_DANCE] },
    { name: "Sticky keys", types: [STICKY_KEY] },
    { name: "Built in", types: [HOLD_TAP, MOD_MORPH, STICKY_KEY, CAPS_WORD, KEY_REPEAT], builtIn: true },
  ];
  const NEW: { type: string; label: string; base: string }[] = [
    { type: HOLD_TAP, label: "Tap / hold", base: "Tap-hold" },
    { type: MOD_MORPH, label: "Shift variant", base: "Shift variant" },
    { type: TAP_DANCE, label: "Tap dance", base: "Tap dance" },
    { type: STICKY_KEY, label: "Sticky key", base: "Sticky key" },
  ];

  const groups = $derived.by(() => {
    const all = visibleBehaviors().filter((b) => b.configurable);
    return GROUPS.map((g) => ({
      ...g,
      list: all
        .filter((b) => g.types.includes(b.type) && BUILT_IN.has(b.label) === !!g.builtIn)
        .sort((a, b) => keyboard.behaviorName(a).localeCompare(keyboard.behaviorName(b))),
    })).filter((g) => g.list.length || g.name === "Tap dances");
  });

  let selected = $state<number | null>(null);
  $effect(() => {
    const ids = groups.flatMap((g) => g.list.map((b) => b.id));
    if (selected === null || !ids.includes(selected)) selected = ids[0] ?? null;
  });
  const config = $derived(selected === null ? undefined : keyboard.configs.get(selected));

  /** "A, S · 300 ms" under a behavior's name. */
  function sub(b: BehaviorDetails): string {
    const legends = keysUsing(b.id).flatMap((u) => u.positions.map((p) => keyboard.legends(u.layer)[p]?.main.replace("\n", " ")));
    const where = legends.length ? legends.slice(0, 3).join(", ") + (legends.length > 3 ? ` +${legends.length - 3}` : "") : usesOf(b.id).length ? "In another behavior" : "Not used";
    const c = keyboard.configs.get(b.id);
    if (c?.holdTap) return `${where} · ${c.holdTap.tappingTermMs} ms`;
    if (c?.tapDance) return `${where} · ${c.tapDance.bindings.length} taps`;
    if (c?.stickyKey) return `${where} · ${c.stickyKey.releaseAfterMs / 1000} s`;
    return where;
  }

  let menuOpen = $state(false);
  async function create(type: string, base: string) {
    menuOpen = false;
    const id = await editor.createBehavior(type, newName(base), (c) => {
      if (c.holdTap) Object.assign(c.holdTap, { flavor: "HOLD_TAP_FLAVOR_BALANCED", tappingTermMs: 200, quickTapMs: 175, requirePriorIdleMs: -1 });
    });
    if (id !== undefined) selected = id;
  }
</script>

<header class="head">
  <div>
    <div class="eyebrow">{keyboard.info?.name ?? "Keyboard"}</div>
    <h1>Behaviors</h1>
  </div>
  <div class="tools">
    <button class="btn icon" aria-label="Undo" title={editor.undoLabel ? `Undo: ${editor.undoLabel}` : "Undo"} disabled={!editor.canUndo || editor.busy} onclick={() => editor.undo()}>
      <svg width="18" height="18" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="m9 14-5-5 5-5 M4 9h10a6 6 0 0 1 0 12h-3" /></svg>
    </button>
    <button class="btn icon" aria-label="Redo" title={editor.redoLabel ? `Redo: ${editor.redoLabel}` : "Redo"} disabled={!editor.canRedo || editor.busy} onclick={() => editor.redo()}>
      <svg width="18" height="18" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="m15 14 5-5-5-5 M20 9H10a6 6 0 0 0 0 12h3" /></svg>
    </button>
    <div class="menu-wrap">
      <button class="btn primary" aria-expanded={menuOpen} onclick={() => (menuOpen = !menuOpen)} disabled={editor.busy}>+ New behavior</button>
      {#if menuOpen}
        <div class="menu" role="menu">
          {#each NEW as n (n.type)}
            {@const free = freeSlots(n.type)}
            <button role="menuitem" disabled={!free} onclick={() => create(n.type, n.base)}>
              <span>{n.label}</span><span class="free">{free ? `${free} free` : "none free"}</span>
            </button>
          {/each}
        </div>
      {/if}
    </div>
  </div>
</header>

<SaveBar />

<div class="layout">
  <nav class="card list" aria-label="Behaviors">
    {#each groups as g (g.name)}
      <div class="group">{g.name}</div>
      {#each g.list as b (b.id)}
        <button class="item" aria-current={selected === b.id ? "true" : undefined} onclick={() => (selected = b.id)}>
          <span class="text">
            <span class="name">{keyboard.behaviorName(b)}</span>
            <span class="sub">{sub(b)}</span>
          </span>
          {#if b.customized}<span class="dot" title="Changed from the firmware"></span>{/if}
        </button>
      {:else}
        <div class="none">None yet. Tap once, twice, three times for different keys: "+ New behavior".</div>
      {/each}
    {/each}
  </nav>

  <div class="detail">
    {#if selected !== null && config}
      {#key selected}
        {#if config.holdTap}
          <HoldTapEditor id={selected} {config} onselect={(id) => (selected = id)} />
        {:else if config.modMorph}
          <ModMorphEditor id={selected} {config} onselect={(id) => (selected = id)} />
        {:else if config.tapDance}
          <TapDanceEditor id={selected} {config} onselect={(id) => (selected = id)} />
        {:else if config.stickyKey}
          <StickyKeyEditor id={selected} {config} onselect={(id) => (selected = id)} />
        {:else if config.capsWord || config.keyRepeat}
          <CapsWordEditor id={selected} {config} onselect={(id) => (selected = id)} />
        {:else}
          <section class="card cfg-panel"><BehaviorHeader id={selected} {config} kind="Behavior" onselect={(id) => (selected = id)} /></section>
        {/if}
      {/key}
    {:else}
      <div class="card empty">
        {keyboard.loadingKeymap ? "Reading from the keyboard …" : "The keyboard reports no behavior settings. Its firmware may be older than the app: update it to edit behaviors."}
      </div>
    {/if}
  </div>
</div>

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
  .menu-wrap {
    position: relative;
  }
  .menu {
    position: absolute;
    right: 0;
    top: calc(100% + 6px);
    z-index: 10;
    min-width: 230px;
    padding: 6px;
    border-radius: 12px;
    border: 1px solid var(--border-strong);
    background: var(--surface);
    box-shadow: var(--shadow);
    display: flex;
    flex-direction: column;
  }
  .menu button {
    display: flex;
    justify-content: space-between;
    gap: 12px;
    height: 40px;
    padding: 0 12px;
    border: 0;
    border-radius: 8px;
    background: transparent;
    color: var(--text);
    font: inherit;
    cursor: pointer;
    align-items: center;
  }
  .menu button:hover:not(:disabled) {
    background: var(--surface-2);
  }
  .menu button:disabled {
    color: var(--faint);
    cursor: default;
  }
  .free {
    font-size: 12px;
    color: var(--muted);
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
  .group {
    padding: 14px 10px 6px;
    font-size: 11.5px;
    font-weight: 650;
    letter-spacing: 0.07em;
    text-transform: uppercase;
    color: var(--muted);
  }
  .item {
    display: flex;
    align-items: center;
    justify-content: space-between;
    gap: 10px;
    width: 100%;
    min-height: 52px;
    padding: 6px 12px;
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
  .text {
    display: flex;
    flex-direction: column;
    min-width: 0;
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
    display: flex;
    flex-direction: column;
    gap: 20px;
  }
  .empty {
    color: var(--muted);
  }
</style>
