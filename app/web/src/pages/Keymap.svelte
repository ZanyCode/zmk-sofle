<script lang="ts">
  import KeyboardView from "../components/KeyboardView.svelte";
  import { whereIs } from "../lib/board";
  import { keyboard } from "../lib/keyboard.svelte";
  import { kindName, usageOf } from "../lib/legends";

  let layerIndex = $state(0);
  let selected = $state(29);
  let view = $state<"chars" | "positions">("chars");
  let followLive = $state(true);

  const layers = $derived(keyboard.keymap?.layers ?? []);
  const legends = $derived(keyboard.legends(layerIndex));
  const legend = $derived(legends[selected]);
  const binding = $derived(layers[layerIndex]?.bindings[selected]);
  const behavior = $derived(binding ? keyboard.behaviors.get(binding.behaviorId) : undefined);

  // Pressing a key on the keyboard selects it here (and follows the layer it is on).
  let lastPressed = new Set<number>();
  $effect(() => {
    const now = new Set(keyboard.pressed);
    if (followLive) {
      for (const p of now) {
        if (!lastPressed.has(p)) {
          selected = p;
          layerIndex = keyboard.topLayerIndex;
        }
      }
    }
    lastPressed = now;
  });

  // What the selected key types under the Windows layout, level by level.
  const levels = $derived.by(() => {
    if (!binding || !behavior || !keyboard.chars) return [];
    const usage =
      behavior.type === "behavior-key-press" ? binding.param1 : behavior.type === "behavior-hold-tap" ? binding.param2 : null;
    if (usage === null) return [];
    const { page, id, mods } = usageOf(usage);
    const c = keyboard.chars.keys[String(id)];
    if (page !== 7 || !c || mods) return [];
    return [
      ["Alone", c.base, c.dead & 1],
      ["Shift", c.shift, c.dead & 2],
      ["AltGr", c.altGr, c.dead & 4],
      ["Shift + AltGr", c.shiftAltGr, c.dead & 8],
    ].filter(([, ch]) => ch) as [string, string, number][];
  });
</script>

<header class="head">
  <div>
    <div class="eyebrow">{keyboard.info?.name ?? "Keyboard"}</div>
    <h1>Keymap</h1>
  </div>
  <div class="tools">
    <label class="follow"><input type="checkbox" bind:checked={followLive} /> Select keys by pressing them</label>
    <div class="segmented" role="radiogroup" aria-label="Legends">
      <button role="radio" aria-checked={view === "chars"} onclick={() => (view = "chars")}>Characters</button>
      <button role="radio" aria-checked={view === "positions"} onclick={() => (view = "positions")}>Positions</button>
    </div>
  </div>
</header>

<div class="tabs" role="tablist" aria-label="Layers">
  {#each layers as layer, i (layer.id)}
    {@const active = (keyboard.activeLayers & (1 << layer.id)) !== 0}
    <button role="tab" class="tab" aria-selected={i === layerIndex} onclick={() => (layerIndex = i)}>
      <span class="badge">{i}</span>{keyboard.layerName(layer.id)}
      {#if active && i !== 0}<span class="live-dot" title="Active now"></span>{/if}
    </button>
  {/each}
</div>

<section class="card board" aria-label="Layer {keyboard.layerName(layers[layerIndex]?.id ?? 0)}">
  <div class="strip">
    <span><span class="eyebrow">Layer</span> <strong>{keyboard.layerName(layers[layerIndex]?.id ?? 0)}</strong></span>
    <span class="muted">id {layers[layerIndex]?.id ?? "–"}{layerIndex === 0 ? " · default layer, always on" : ""}</span>
    <span class="muted">Layer rules (like System) are not reported by the keyboard yet.</span>
  </div>
  <div class="board-wrap">
    {#if keyboard.layout && keyboard.keymap}
      <KeyboardView
        keys={keyboard.layout.keys}
        {legends}
        pressed={keyboard.pressed}
        {selected}
        showPositions={view === "positions"}
        onpick={(p) => (selected = p)}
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
  </div>
</section>

{#if legend && binding}
  <section class="card inspector" aria-labelledby="sel-title">
    <div class="ins-head">
      <div>
        <div class="eyebrow">{whereIs(selected)}</div>
        <h2 id="sel-title">{legend.description || "Nothing"}</h2>
      </div>
      <span class="code mono">{legend.code}</span>
    </div>

    <div class="facts">
      <div class="fact">
        <div class="label">Behavior</div>
        <div class="value">{behavior ? kindName(behavior.type) : "Unknown"}</div>
        <div class="sub">{behavior ? `&${behavior.label} · ${behavior.displayName}` : `id ${binding.behaviorId}`}</div>
      </div>
      {#if legend.kind === "holdtap" && behavior?.type === "behavior-hold-tap"}
        <div class="fact"><div class="label">Tap</div><div class="value">{legend.main}</div></div>
        <div class="fact"><div class="label">Hold</div><div class="value v">{legend.hold}</div></div>
      {/if}
      {#each levels as [name, ch, dead] (name)}
        <div class="fact small">
          <div class="label">{name}</div>
          <div class="value">{ch}</div>
          {#if dead}<div class="sub">accent, waits for the next key</div>{/if}
        </div>
      {/each}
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
  .tools {
    display: flex;
    flex-wrap: wrap;
    align-items: center;
    gap: 14px;
  }
  .follow {
    display: flex;
    align-items: center;
    gap: 8px;
    font-size: 13px;
    color: var(--muted);
  }
  .follow input {
    width: 16px;
    height: 16px;
    accent-color: var(--accent);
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
    gap: 8px 22px;
    padding: 13px 20px;
    border-bottom: 1px solid var(--border);
    background: var(--surface-2);
    font-size: 13px;
  }
  .muted {
    color: var(--muted);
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
  .inspector {
    display: flex;
    flex-direction: column;
    gap: 16px;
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
  .facts {
    display: grid;
    grid-template-columns: repeat(auto-fill, minmax(170px, 1fr));
    gap: 10px;
  }
  .fact {
    padding: 12px 14px;
    border-radius: 12px;
    border: 1px solid var(--border);
    background: var(--surface-2);
  }
  .label {
    font-size: 12px;
    color: var(--muted);
  }
  .value {
    font-weight: 650;
    font-size: 17px;
  }
  .fact.small .value {
    font-size: 20px;
  }
  .sub {
    font-size: 12px;
    color: var(--muted);
  }
</style>
