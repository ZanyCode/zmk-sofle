<script lang="ts">
  // Tap / hold settings: when it becomes a hold, its timing, and the keys that turn it into a hold.
  import { keysUsing } from "../../lib/behaviors";
  import { ABSENT_KEYS } from "../../lib/board";
  import { cloneConfig, editor } from "../../lib/editor.svelte";
  import { keyboard } from "../../lib/keyboard.svelte";
  import type { BehaviorConfig, HoldTapConfig, HoldTapFlavor } from "../../lib/types";
  import KeyboardView from "../KeyboardView.svelte";
  import BehaviorHeader from "./BehaviorHeader.svelte";

  let { id, config, onselect }: { id: number; config: BehaviorConfig; onselect: (id: number) => void } = $props();

  const ht = $derived(config.holdTap!);

  function change(label: string, mutate: (h: HoldTapConfig) => void) {
    const next = cloneConfig(config);
    mutate(next.holdTap!);
    editor.setConfig(id, next, label);
  }

  const FLAVORS: [HoldTapFlavor, string, string][] = [
    ["HOLD_TAP_FLAVOR_BALANCED", "Balanced",
      "Hold if another key is pressed and released while this one is still down; otherwise a tap. Good for home-row mods."],
    ["HOLD_TAP_FLAVOR_TAP_PREFERRED", "Prefer tap",
      "Only a hold once the time runs out, whatever else is pressed. Safest for fast typing, slowest for shortcuts."],
    ["HOLD_TAP_FLAVOR_HOLD_PREFERRED", "Prefer hold",
      "Hold as soon as any other key is pressed. Fast shortcuts, but rolling over keys while typing triggers the hold."],
    ["HOLD_TAP_FLAVOR_TAP_UNLESS_INTERRUPTED", "Tap unless interrupted",
      "A tap unless another key is pressed while it is down; the time limit does not matter."],
  ];
  const flavorHelp = $derived(FLAVORS.find((f) => f[0] === ht.flavor)?.[2] ?? "");

  // What the hold and the tap run: behaviors taking one parameter (a key or a layer).
  const single = $derived(
    [...keyboard.behaviors.values()]
      .filter((b) => b.inUse !== false && b.metadata.length > 0 && b.metadata.every((s) => s.param1.length > 0 && s.param2.length === 0))
      .sort((a, b) => a.label.localeCompare(b.label)),
  );

  // ---- Trigger keys ----
  const keys = $derived(keyboard.layout?.keys ?? []);
  const present = $derived(keys.map((_, i) => i).filter((i) => !ABSENT_KEYS.has(i)));
  const centerX = $derived.by(() => {
    const xs = present.map((i) => keys[i].x + keys[i].width / 2);
    return xs.length ? (Math.min(...xs) + Math.max(...xs)) / 2 : 0;
  });
  const isLeft = (pos: number) => keys[pos] && keys[pos].x + keys[pos].width / 2 < centerX;
  /** Which hand the keys using this behavior are on: "left", "right", "both" or none. */
  const hand = $derived.by(() => {
    const positions = keysUsing(id).flatMap((u) => u.positions);
    if (!positions.length) return undefined;
    const left = positions.filter(isLeft).length;
    return left === positions.length ? "left" : left === 0 ? "right" : "both";
  });
  const opposite = $derived(hand === "left" ? present.filter((p) => !isLeft(p)) : hand === "right" ? present.filter(isLeft) : []);
  const positions = $derived(ht.holdTriggerKeyPositions);
  const missing = $derived(positions.filter((p) => p >= keys.length || ABSENT_KEYS.has(p)));
  const sameHand = $derived(hand && hand !== "both" ? positions.filter((p) => !missing.includes(p) && (hand === "left") === isLeft(p)) : []);
  const preset = $derived(
    positions.length === 0 ? "all" : opposite.length && sameSet(positions, opposite) ? "opposite" : "custom",
  );
  function sameSet(a: number[], b: number[]) {
    const s = new Set(a);
    return a.length === b.length && b.every((x) => s.has(x));
  }
  const legends = $derived(keyboard.legends(0));

  function togglePosition(p: number) {
    change("Change trigger keys", (h) => {
      const list = h.holdTriggerKeyPositions;
      h.holdTriggerKeyPositions = list.includes(p) ? list.filter((x) => x !== p) : [...list, p].sort((a, b) => a - b);
    });
  }
  const setPositions = (list: number[], label: string) => change(label, (h) => (h.holdTriggerKeyPositions = [...list].sort((a, b) => a - b)));

  const names = (list: number[]) => list.map((p) => legends[p]?.main.replace("\n", " ") || `#${p}`).join(", ");
</script>

<section class="card panel" aria-label="Tap / hold">
  <BehaviorHeader {id} {config} kind="Tap / hold" {onselect} />

  <div class="group">
    <div class="label">When another key is pressed while this one is down</div>
    <div class="segmented four" role="radiogroup" aria-label="Flavor">
      {#each FLAVORS as [flavor, label] (flavor)}
        <button role="radio" aria-checked={ht.flavor === flavor} disabled={editor.busy}
          onclick={() => ht.flavor !== flavor && change("Change flavor", (h) => (h.flavor = flavor))}>{label}</button>
      {/each}
    </div>
    <div class="hint">{flavorHelp}</div>
  </div>

  <div class="sliders">
    <label class="slider">
      <span class="row"><span class="muted">Hold after</span><strong>{ht.tappingTermMs} ms</strong></span>
      <input type="range" min="50" max="1000" step="10" value={ht.tappingTermMs} disabled={editor.busy}
        onchange={(e) => change("Change hold time", (h) => (h.tappingTermMs = Number(e.currentTarget.value)))} />
      <span class="sub">Tapping term</span>
    </label>
    <div class="slider">
      <span class="row">
        <label class="check"><input type="checkbox" checked={ht.quickTapMs >= 0} disabled={editor.busy}
          onchange={(e) => change("Change quick tap", (h) => (h.quickTapMs = e.currentTarget.checked ? 175 : -1))} />Repeat if tapped again within</label>
        <strong>{ht.quickTapMs >= 0 ? `${ht.quickTapMs} ms` : "off"}</strong>
      </span>
      <input type="range" min="0" max="500" step="5" value={Math.max(0, ht.quickTapMs)} disabled={editor.busy || ht.quickTapMs < 0}
        aria-label="Quick tap"
        onchange={(e) => change("Change quick tap", (h) => (h.quickTapMs = Number(e.currentTarget.value)))} />
      <span class="sub">Quick tap: tap, then hold, keeps tapping</span>
    </div>
    <div class="slider">
      <span class="row">
        <label class="check"><input type="checkbox" checked={ht.requirePriorIdleMs >= 0} disabled={editor.busy}
          onchange={(e) => change("Change prior idle", (h) => (h.requirePriorIdleMs = e.currentTarget.checked ? 70 : -1))} />Always tap when typing faster than</label>
        <strong>{ht.requirePriorIdleMs >= 0 ? `${ht.requirePriorIdleMs} ms` : "off"}</strong>
      </span>
      <input type="range" min="0" max="500" step="5" value={Math.max(0, ht.requirePriorIdleMs)} disabled={editor.busy || ht.requirePriorIdleMs < 0}
        aria-label="Require prior idle"
        onchange={(e) => change("Change prior idle", (h) => (h.requirePriorIdleMs = Number(e.currentTarget.value)))} />
      <span class="sub">Require prior idle</span>
    </div>
  </div>

  <div class="pair">
    <label class="select">
      <span class="label">Hold does</span>
      <select value={ht.holdBehaviorId} disabled={editor.busy}
        onchange={(e) => change("Change hold behavior", (h) => (h.holdBehaviorId = Number(e.currentTarget.value)))}>
        {#each single as b (b.id)}<option value={b.id}>{keyboard.behaviorName(b)} (&amp;{b.label})</option>{/each}
      </select>
    </label>
    <label class="select">
      <span class="label">Tap does</span>
      <select value={ht.tapBehaviorId} disabled={editor.busy}
        onchange={(e) => change("Change tap behavior", (h) => (h.tapBehaviorId = Number(e.currentTarget.value)))}>
        {#each single as b (b.id)}<option value={b.id}>{keyboard.behaviorName(b)} (&amp;{b.label})</option>{/each}
      </select>
    </label>
    <div class="hint">The key sets what they hold and tap: "Key Press" sends a key, "Momentary Layer" holds a layer. Changing these changes what every key with this behavior does.</div>
  </div>
</section>

<section class="card panel" aria-labelledby="trig-title">
  <div class="trig-head">
    <div>
      <h2 id="trig-title">Keys that turn it into a hold</h2>
      <div class="hint">
        {#if positions.length}
          Pressing a marked key while this one is down makes it a hold; any other key keeps it a tap. Click keys to change the list.
        {:else}
          Every key can turn it into a hold. Pick "Opposite hand" or click keys to limit it.
        {/if}
      </div>
    </div>
    <div class="segmented" role="radiogroup" aria-label="Preset">
      <button role="radio" aria-checked={preset === "opposite"} disabled={editor.busy || !opposite.length}
        title={opposite.length ? "" : "Put it on a key first"} onclick={() => setPositions(opposite, "Trigger keys: opposite hand")}>Opposite hand</button>
      <button role="radio" aria-checked={preset === "all"} disabled={editor.busy} onclick={() => setPositions([], "Trigger keys: all keys")}>All keys</button>
      <button role="radio" aria-checked={preset === "custom"} disabled>Custom</button>
    </div>
  </div>

  {#if missing.length || sameHand.length}
    <div class="warn" role="alert">
      <span>
        {#if sameHand.length}{names(sameHand)} {sameHand.length === 1 ? "is" : "are"} on the same hand but count{sameHand.length === 1 ? "s" : ""} as a trigger.{/if}
        {#if missing.length}The list names {missing.length} position{missing.length === 1 ? "" : "s"} this keyboard doesn't have ({missing.join(", ")}).{/if}
      </span>
      {#if opposite.length}
        <button class="btn small warn-btn" disabled={editor.busy} onclick={() => setPositions(opposite, "Trigger keys: opposite hand")}>Use opposite hand</button>
      {:else if missing.length}
        <button class="btn small warn-btn" disabled={editor.busy} onclick={() => setPositions(positions.filter((p) => !missing.includes(p)), "Remove missing trigger keys")}>Remove them</button>
      {/if}
    </div>
  {/if}

  {#if keys.length}
    <div class="board">
      <KeyboardView {keys} {legends} marked={positions} selected={keysUsing(id)[0]?.positions[0] ?? -1} dimOthers={positions.length > 0} unit={48}
        onpick={(p) => !editor.busy && togglePosition(p)} />
    </div>
  {/if}

  <div class="checks">
    <label class="check"><input type="checkbox" checked={ht.holdTriggerOnRelease} disabled={editor.busy}
      onchange={(e) => change("Change trigger timing", (h) => (h.holdTriggerOnRelease = e.currentTarget.checked))} />
      Decide when the other key is released, not pressed</label>
    <label class="check"><input type="checkbox" checked={ht.retroTap} disabled={editor.busy}
      onchange={(e) => change("Change retro tap", (h) => (h.retroTap = e.currentTarget.checked))} />
      Retro tap: a lone hold still types the tap</label>
    <label class="check"><input type="checkbox" checked={ht.holdWhileUndecided} disabled={editor.busy}
      onchange={(e) => change("Change hold while undecided", (h) => (h.holdWhileUndecided = e.currentTarget.checked))} />
      Hold right away while undecided (modifiers apply to mouse clicks at once)</label>
    {#if ht.holdWhileUndecided}
      <label class="check"><input type="checkbox" checked={ht.holdWhileUndecidedLinger} disabled={editor.busy}
        onchange={(e) => change("Change hold while undecided", (h) => (h.holdWhileUndecidedLinger = e.currentTarget.checked))} />
        …and keep it held until the key is released</label>
    {/if}
  </div>
</section>

<style>
  .panel {
    padding: 22px 24px;
    display: flex;
    flex-direction: column;
    gap: 20px;
  }
  .group {
    display: flex;
    flex-direction: column;
    gap: 8px;
  }
  .label {
    font-size: 12px;
    font-weight: 600;
    color: var(--muted);
  }
  .segmented.four {
    display: grid;
    grid-template-columns: repeat(4, minmax(0, 1fr));
  }
  .sliders {
    display: grid;
    grid-template-columns: repeat(3, minmax(0, 1fr));
    gap: 18px;
  }
  .slider {
    display: flex;
    flex-direction: column;
    gap: 6px;
  }
  .row {
    display: flex;
    justify-content: space-between;
    gap: 8px;
    font-size: 13px;
  }
  .row strong {
    font-variant-numeric: tabular-nums;
    white-space: nowrap;
  }
  .muted {
    color: var(--muted);
  }
  .sub {
    font-size: 12px;
    color: var(--faint);
  }
  input[type="range"] {
    accent-color: var(--accent);
    width: 100%;
    height: 24px;
    margin: 0;
  }
  .check {
    display: flex;
    align-items: center;
    gap: 8px;
    font-size: 13px;
    cursor: pointer;
    color: var(--muted);
  }
  .checks .check {
    color: var(--text);
  }
  .check input {
    width: 17px;
    height: 17px;
    accent-color: var(--accent);
    margin: 0;
  }
  .pair {
    display: grid;
    grid-template-columns: 1fr 1fr;
    gap: 8px 18px;
  }
  .pair .hint {
    grid-column: 1 / -1;
  }
  .select {
    display: flex;
    flex-direction: column;
    gap: 6px;
  }
  select {
    height: 40px;
    padding: 0 10px;
    border-radius: 10px;
    border: 1px solid var(--border-strong);
    background: var(--surface);
    color: var(--text);
    font: inherit;
  }
  .trig-head {
    display: flex;
    flex-wrap: wrap;
    align-items: center;
    justify-content: space-between;
    gap: 12px;
  }
  h2 {
    margin: 0;
    font-size: 15px;
    font-weight: 650;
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
  .board {
    overflow-x: auto;
  }
  .checks {
    display: flex;
    flex-wrap: wrap;
    gap: 10px 26px;
    border-top: 1px solid var(--border);
    padding-top: 14px;
  }
  @media (max-width: 900px) {
    .sliders,
    .pair,
    .segmented.four {
      grid-template-columns: 1fr;
    }
  }
</style>
