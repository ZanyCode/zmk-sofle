<script lang="ts">
  import KeyboardView from "../components/KeyboardView.svelte";
  import BatteryRing from "../components/BatteryRing.svelte";
  import { ABSENT_KEYS } from "../lib/board";
  import { keyboard } from "../lib/keyboard.svelte";
  import type { Page } from "../lib/pages";

  let { go }: { go: (page: Page) => void } = $props();

  const info = $derived(keyboard.info);
  const status = $derived(keyboard.status);
  const top = $derived(keyboard.topLayerIndex);
  const legends = $derived(keyboard.legends(top));
  const layers = $derived(keyboard.keymap?.layers ?? []);

  const MODS: [string, number][] = [["Shift", 0x22], ["Ctrl", 0x11], ["Alt", 0x04], ["Win", 0x88], ["AltGr", 0x40]];

  const output = $derived.by(() => {
    if (!status) return "–";
    if (status.output === "OUTPUT_USB") return "USB";
    if (status.output === "OUTPUT_BLE") return `Bluetooth · profile ${status.bleProfile + 1}`;
    return "Nothing";
  });

  const sameBuild = $derived(!!info?.left?.commit && info.left.commit === info?.right?.commit);

  const counts = $derived.by(() => {
    const all = [...keyboard.behaviors.values()];
    const custom = (t: string) => all.filter((b) => b.type === t && !["lt", "mt", "gresc", "sl"].includes(b.label)).length;
    return {
      layers: layers.length,
      behaviors: custom("behavior-hold-tap") + custom("behavior-mod-morph") + custom("behavior-tap-dance"),
      macros: all.filter((b) => b.type.startsWith("behavior-macro")).length,
      keys: (keyboard.layout?.keys.length ?? 0) - ABSENT_KEYS.size,
    };
  });
</script>

<header class="head">
  <div>
    <div class="eyebrow">{info?.name ?? "Keyboard"}</div>
    <h1>Overview</h1>
  </div>
  <div class="actions">
    <span class="pill"><span class="dot"></span>Live over {keyboard.description || "…"}</span>
    <button class="btn" onclick={() => keyboard.disconnect()}>Disconnect</button>
  </div>
</header>

<section class="card live" aria-labelledby="live-title">
  <div class="row">
    <div class="titles">
      <h2 id="live-title">Live</h2>
      <span class="hint">Type on the keyboard: pressed keys, layers and modifiers show here as they happen.</span>
    </div>
    <div class="chips" aria-label="Modifiers held">
      {#each MODS as [name, bits] (name)}
        <span class="mod" class:on={(keyboard.modifiers & bits) !== 0}>{name}</span>
      {/each}
    </div>
  </div>

  <div class="board-wrap">
    {#if keyboard.layout && keyboard.keymap}
      <KeyboardView keys={keyboard.layout.keys} {legends} pressed={keyboard.pressed} />
    {:else}
      <div class="loading">{keyboard.loadingKeymap ? "Reading the keymap …" : "No keymap"}</div>
    {/if}
  </div>

  <div class="row bottom">
    <div class="chips">
      <span class="eyebrow">Layers</span>
      {#each layers as layer, i (layer.id)}
        {@const on = (keyboard.activeLayers & (1 << layer.id)) !== 0}
        <span class="layer" class:on class:top={i === top}><span class="ldot"></span>{keyboard.layerName(layer.id)}</span>
      {/each}
    </div>
    <div class="typed-row">
      <span class="eyebrow">Typed</span>
      <span class="typed">{keyboard.typed}<span class="caret"></span></span>
    </div>
  </div>
</section>

<div class="cards">
  <section class="card half" aria-label="Left half">
    <div class="half-head"><h2>Left half</h2><span class="tag accent">Central</span></div>
    <div class="battery">
      <BatteryRing percent={status?.left?.batteryPercent ?? null} millivolts={status?.left?.batteryMillivolts ?? null} size={72} />
      <div class="power">{status ? (status.usbPowered ? "Charging over USB" : "On battery") : "–"}</div>
    </div>
    <dl>
      <dt>Firmware</dt><dd class="mono">{info?.left?.commit || "–"}</dd>
      <dt>ZMK</dt><dd>{info?.left?.zmkVersion || "–"}</dd>
    </dl>
  </section>

  <section class="card half" aria-label="Right half">
    <div class="half-head">
      <h2>Right half</h2>
      {#if status?.right?.connected}<span class="tag ok">Linked</span>{:else}<span class="tag warn">Not linked</span>{/if}
    </div>
    <div class="battery">
      <BatteryRing percent={status?.right?.connected ? status.right.batteryPercent : null} millivolts={status?.right?.connected ? (status.right.batteryMillivolts ?? null) : null} size={72} />
      <div class="power">{status?.right?.connected ? "On battery" : "Waiting for the right half"}</div>
    </div>
    <dl>
      <dt>Firmware</dt><dd class="mono">{info?.right?.commit || "–"}</dd>
      <dt>Match</dt>
      <dd class:good={sameBuild} class:bad={!sameBuild && !!info?.right?.commit}>
        {!info?.right?.commit ? "–" : sameBuild ? "Same build as the left half" : "Different build: update both halves"}
      </dd>
    </dl>
  </section>

  <section class="card half" aria-label="Connection">
    <div class="half-head"><h2>Typing goes to</h2></div>
    <div class="output">{output}</div>
    <div class="eyebrow">Bluetooth profiles</div>
    <div class="profiles">
      {#each [0, 1, 2, 3, 4] as p (p)}
        <span class="profile" class:active={status?.bleProfile === p} aria-label="Profile {p + 1}{status?.bleProfile === p ? ', selected' : ''}">{p + 1}</span>
      {/each}
    </div>
    <p class="small">{status?.bleProfileConnected ? "The selected profile is connected." : "The selected profile has no host connected."}</p>
  </section>

  <section class="card half" aria-labelledby="config-title">
    <div class="half-head"><h2 id="config-title">On the keyboard now</h2></div>
    <div class="tiles">
      <button class="tile" onclick={() => go("keymap")}><span class="n">{counts.layers}</span><span>Layers</span></button>
      <button class="tile" onclick={() => go("behaviors")}><span class="n">{counts.behaviors}</span><span>Behaviors</span></button>
      <button class="tile" onclick={() => go("macros")}><span class="n">{counts.macros}</span><span>Macros</span></button>
      <button class="tile" onclick={() => go("keymap")}><span class="n">{counts.keys}</span><span>Keys</span></button>
    </div>
  </section>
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
  h2 {
    margin: 0;
    font-size: 15px;
    font-weight: 650;
  }
  .actions {
    display: flex;
    flex-wrap: wrap;
    align-items: center;
    gap: 10px;
  }
  .pill {
    display: inline-flex;
    align-items: center;
    gap: 8px;
    height: 34px;
    padding: 0 13px;
    border-radius: 999px;
    background: var(--ok-soft);
    color: var(--ok);
    font-size: 13px;
    font-weight: 600;
  }
  .dot {
    width: 8px;
    height: 8px;
    border-radius: 50%;
    background: var(--ok);
  }
  .live {
    display: flex;
    flex-direction: column;
    gap: 14px;
  }
  .row {
    display: flex;
    flex-wrap: wrap;
    align-items: center;
    justify-content: space-between;
    gap: 12px;
  }
  .titles {
    display: flex;
    align-items: baseline;
    flex-wrap: wrap;
    gap: 12px;
  }
  .live h2 {
    font-size: 16px;
  }
  .hint {
    font-size: 13px;
    color: var(--muted);
  }
  .chips {
    display: flex;
    flex-wrap: wrap;
    align-items: center;
    gap: 6px;
  }
  .mod {
    display: inline-flex;
    align-items: center;
    height: 28px;
    padding: 0 10px;
    border-radius: 8px;
    font-size: 12.5px;
    font-weight: 600;
    border: 1px solid var(--border);
    color: var(--faint);
  }
  .mod.on {
    background: var(--accent);
    border-color: var(--accent);
    color: var(--on-accent);
  }
  .board-wrap {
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
  .bottom {
    border-top: 1px solid var(--border);
    padding-top: 14px;
  }
  .bottom .eyebrow {
    margin-right: 4px;
  }
  .layer {
    display: inline-flex;
    align-items: center;
    gap: 7px;
    height: 28px;
    padding: 0 11px;
    border-radius: 999px;
    font-size: 12.5px;
    border: 1px solid var(--border);
    color: var(--faint);
  }
  .layer.on {
    color: var(--text);
  }
  .layer.top {
    background: var(--accent-soft);
    border-color: var(--accent-line);
    font-weight: 650;
  }
  .ldot {
    width: 7px;
    height: 7px;
    border-radius: 50%;
    background: var(--surface-3);
  }
  .layer.on .ldot {
    background: var(--accent);
  }
  .typed-row {
    display: flex;
    align-items: center;
    gap: 10px;
  }
  .typed {
    font-family: var(--mono);
    font-size: 14px;
    padding: 5px 12px;
    min-width: 200px;
    border-radius: 8px;
    background: var(--surface-2);
    border: 1px solid var(--border);
    white-space: pre;
  }
  .caret {
    display: inline-block;
    width: 2px;
    height: 15px;
    margin-left: 1px;
    vertical-align: -2px;
    background: var(--accent);
    animation: blink 1.1s steps(1) infinite;
  }
  @keyframes blink {
    50% {
      opacity: 0;
    }
  }
  .cards {
    display: flex;
    flex-wrap: wrap;
    gap: 20px;
  }
  .half {
    flex: 1 1 230px;
    display: flex;
    flex-direction: column;
    gap: 14px;
  }
  .half-head {
    display: flex;
    align-items: center;
    justify-content: space-between;
  }
  .tag {
    font-size: 12px;
    font-weight: 600;
    padding: 3px 9px;
    border-radius: 999px;
  }
  .tag.accent {
    background: var(--accent-soft);
    color: var(--accent-text);
  }
  .tag.ok {
    background: var(--ok-soft);
    color: var(--ok);
  }
  .tag.warn {
    background: var(--warn-soft);
    color: var(--warn);
  }
  .battery {
    display: flex;
    align-items: center;
    gap: 16px;
  }
  .power {
    font-size: 13px;
    color: var(--muted);
  }
  dl {
    margin: 0;
    display: grid;
    grid-template-columns: max-content minmax(0, 1fr);
    gap: 6px 16px;
    font-size: 13px;
  }
  dt {
    color: var(--muted);
  }
  dd {
    margin: 0;
    user-select: text;
  }
  dd.good {
    color: var(--ok);
  }
  dd.bad {
    color: var(--warn);
  }
  .output {
    font-size: 22px;
    font-weight: 650;
  }
  .profiles {
    display: grid;
    grid-template-columns: repeat(5, minmax(0, 1fr));
    gap: 6px;
  }
  .profile {
    height: 38px;
    border-radius: 10px;
    border: 1px dashed var(--border-strong);
    display: grid;
    place-items: center;
    color: var(--faint);
    font-weight: 600;
  }
  .profile.active {
    border: 1px solid var(--accent);
    background: var(--accent-soft);
    color: var(--accent-text);
  }
  .small {
    margin: 0;
    font-size: 12.5px;
    color: var(--muted);
  }
  .tiles {
    display: grid;
    grid-template-columns: repeat(2, minmax(0, 1fr));
    gap: 10px;
  }
  .tile {
    display: flex;
    flex-direction: column;
    align-items: flex-start;
    gap: 2px;
    padding: 10px 12px;
    border-radius: 12px;
    border: 1px solid var(--border);
    background: transparent;
    color: var(--muted);
    font-size: 13px;
    text-align: left;
  }
  .tile:hover {
    border-color: var(--border-strong);
    background: var(--surface-2);
  }
  .n {
    font-size: 26px;
    font-weight: 650;
    line-height: 1.15;
    color: var(--text);
  }
</style>
