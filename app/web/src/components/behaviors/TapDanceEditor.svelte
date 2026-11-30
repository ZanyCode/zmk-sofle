<script lang="ts">
  // Tap dance: tap once for one thing, twice for another, ... within the tapping term.
  import { cloneConfig, editor } from "../../lib/editor.svelte";
  import type { BehaviorConfig, Binding, TapDanceConfig } from "../../lib/types";
  import BindingField from "../BindingField.svelte";
  import BehaviorHeader from "./BehaviorHeader.svelte";

  let { id, config, onselect }: { id: number; config: BehaviorConfig; onselect: (id: number) => void } = $props();

  const td = $derived(config.tapDance!);
  const MAX = 8;

  function change(label: string, mutate: (t: TapDanceConfig) => void) {
    const next = cloneConfig(config);
    mutate(next.tapDance!);
    editor.setConfig(id, next, label);
  }
</script>

<section class="card cfg-panel" aria-label="Tap dance">
  <BehaviorHeader {id} {config} kind="Tap dance" {onselect} />

  <label class="cfg-field slider">
    <span class="row"><span class="cfg-label">Next tap counts within</span><strong>{td.tappingTermMs} ms</strong></span>
    <input type="range" min="100" max="600" step="10" value={td.tappingTermMs} disabled={editor.busy}
      onchange={(e) => change("Change tap dance time", (t) => (t.tappingTermMs = Number(e.currentTarget.value)))} />
  </label>

  <ol class="taps">
    {#each td.bindings as binding, i (i)}
      <li>
        <span class="n">{i + 1}×</span>
        <BindingField {binding} title={`Tapped ${i + 1}×`} disabled={editor.busy}
          onchange={(b: Binding) => change("Change tap dance", (t) => (t.bindings[i] = b))} />
        <span class="grow"></span>
        <button class="btn small icon" aria-label="Remove {i + 1}×" disabled={editor.busy || td.bindings.length <= 1}
          onclick={() => change("Remove tap", (t) => t.bindings.splice(i, 1))}>✕</button>
      </li>
    {/each}
  </ol>
  <div>
    <button class="btn small" disabled={editor.busy || td.bindings.length >= MAX}
      onclick={() => change("Add tap", (t) => t.bindings.push({ ...t.bindings[t.bindings.length - 1] }))}>+ Add {td.bindings.length + 1}×</button>
    <span class="hint">Holding the last tap holds its key. Up to {MAX}.</span>
  </div>
</section>

<style>
  .row {
    display: flex;
    justify-content: space-between;
    font-size: 13px;
  }
  .row strong {
    font-variant-numeric: tabular-nums;
  }
  input[type="range"] {
    accent-color: var(--accent);
    width: 100%;
    max-width: 420px;
    margin: 0;
  }
  .slider {
    max-width: 420px;
  }
  .taps {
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
    padding: 6px 10px;
    border-radius: 11px;
    background: var(--surface-2);
    border: 1px solid var(--border);
  }
  .n {
    width: 28px;
    font-weight: 650;
    color: var(--muted);
    font-variant-numeric: tabular-nums;
  }
  .grow {
    flex: 1;
  }
</style>
