<script lang="ts">
  // Sticky key / sticky layer: tap it, and it stays active for the next key press.
  import { cloneConfig, editor } from "../../lib/editor.svelte";
  import { keyboard } from "../../lib/keyboard.svelte";
  import type { BehaviorConfig, StickyKeyConfig } from "../../lib/types";
  import BehaviorHeader from "./BehaviorHeader.svelte";

  let { id, config, onselect }: { id: number; config: BehaviorConfig; onselect: (id: number) => void } = $props();

  const sk = $derived(config.stickyKey!);

  function change(label: string, mutate: (s: StickyKeyConfig) => void) {
    const next = cloneConfig(config);
    mutate(next.stickyKey!);
    editor.setConfig(id, next, label);
  }

  const single = $derived(
    [...keyboard.behaviors.values()]
      .filter((b) => b.inUse !== false && b.metadata.length > 0 && b.metadata.every((s) => s.param1.length > 0 && s.param2.length === 0))
      .sort((a, b) => a.label.localeCompare(b.label)),
  );
</script>

<section class="card cfg-panel" aria-label="Sticky key">
  <BehaviorHeader {id} {config} kind="Sticky key" {onselect} />

  <div class="cfg-grid">
    <label class="cfg-field">
      <span class="cfg-label">Stays active for</span>
      <span class="num"><input class="cfg-number" type="number" min="0" max="60000" step="50" value={sk.releaseAfterMs} disabled={editor.busy}
        onchange={(e) => change("Change sticky time", (s) => (s.releaseAfterMs = Math.max(0, Number(e.currentTarget.value) || 0)))} /> ms</span>
    </label>
    <label class="cfg-field">
      <span class="cfg-label">Makes sticky</span>
      <select class="cfg-select" value={sk.behaviorId} disabled={editor.busy}
        onchange={(e) => change("Change sticky behavior", (s) => (s.behaviorId = Number(e.currentTarget.value)))}>
        {#each single as b (b.id)}<option value={b.id}>{keyboard.behaviorName(b)} (&amp;{b.label})</option>{/each}
      </select>
    </label>
  </div>

  <div class="checks">
    <label class="cfg-check"><input type="checkbox" checked={sk.quickRelease} disabled={editor.busy}
      onchange={(e) => change("Change sticky key", (s) => (s.quickRelease = e.currentTarget.checked))} />
      Let go as soon as the next key is pressed (not when it is released)</label>
    <label class="cfg-check"><input type="checkbox" checked={sk.lazy} disabled={editor.busy}
      onchange={(e) => change("Change sticky key", (s) => (s.lazy = e.currentTarget.checked))} />
      Lazy: only press it together with the next key</label>
    <label class="cfg-check"><input type="checkbox" checked={sk.ignoreModifiers} disabled={editor.busy}
      onchange={(e) => change("Change sticky key", (s) => (s.ignoreModifiers = e.currentTarget.checked))} />
      Other modifiers don't use it up (sticky Shift + Ctrl + A)</label>
  </div>
</section>

<style>
  .num {
    display: flex;
    align-items: center;
    gap: 8px;
    color: var(--muted);
  }
  .checks {
    display: flex;
    flex-direction: column;
    gap: 10px;
  }
</style>
