<script lang="ts">
  // Top of a behavior editor: kind, name (editable), what uses it, Duplicate / Delete / Reset.
  import { usesOf } from "../../lib/behaviors";
  import { cloneConfig, editor } from "../../lib/editor.svelte";
  import { keyboard } from "../../lib/keyboard.svelte";
  import type { BehaviorConfig } from "../../lib/types";

  let {
    id,
    config,
    kind,
    onselect,
  }: {
    id: number;
    config: BehaviorConfig;
    /** "Tap / hold", "Macro", ... */
    kind: string;
    /** Selects another behavior (the duplicate). */
    onselect: (id: number) => void;
  } = $props();

  const b = $derived(keyboard.behaviors.get(id));
  const uses = $derived(usesOf(id));
  const MAX = 23;

  let name = $state("");
  $effect(() => {
    name = keyboard.behaviorName(b);
  });

  function rename() {
    const wanted = name.trim().slice(0, MAX);
    // Empty, or the firmware's own name: no name of its own.
    const value = !wanted || wanted === b?.displayName ? "" : wanted;
    if (value === config.name) return void (name = keyboard.behaviorName(b));
    const next = cloneConfig(config);
    next.name = value;
    editor.setConfig(id, next, "Rename behavior");
  }

  async function duplicate() {
    const copy = await editor.createBehavior(b!.type, `Copy of ${keyboard.behaviorName(b)}`.slice(0, MAX), undefined, id);
    if (copy !== undefined) onselect(copy);
  }
</script>

<div class="head">
  <div class="title">
    <div class="eyebrow">{kind}</div>
    <input
      type="text"
      aria-label="Name"
      maxlength={MAX}
      bind:value={name}
      onchange={rename}
      onkeydown={(e) => e.key === "Enter" && (e.currentTarget as HTMLInputElement).blur()}
    />
    <div class="uses">
      {#if uses.length}
        Used by {uses.join(" · ")}
      {:else}
        Not on any key yet. Put it on a key in the Keymap page (kind "{kind}").
      {/if}
    </div>
  </div>
  <div class="buttons">
    <span class="code mono" title="How the .keymap file names it">&amp;{b?.label}</span>
    <button class="btn small" onclick={duplicate} disabled={editor.busy}>Duplicate</button>
    {#if b?.slot}
      <button class="btn small" onclick={() => editor.deleteBehavior(id)} disabled={editor.busy || uses.length > 0}
        title={uses.length ? "Remove it from its keys first" : "Delete this behavior"}>Delete</button>
    {:else if b?.customized}
      <button class="btn small" onclick={() => editor.resetBehavior(id)} disabled={editor.busy}
        title="Back to the settings in the keymap file">Reset to firmware</button>
    {/if}
  </div>
</div>

<style>
  .head {
    display: flex;
    flex-wrap: wrap;
    align-items: flex-start;
    justify-content: space-between;
    gap: 12px;
  }
  .title {
    min-width: 0;
    flex: 1 1 320px;
  }
  input {
    margin: 2px 0 0 -8px;
    height: 38px;
    width: 340px;
    max-width: 100%;
    padding: 0 8px;
    border-radius: 8px;
    border: 1px solid transparent;
    background: transparent;
    color: var(--text);
    font: inherit;
    font-size: 21px;
    font-weight: 650;
  }
  input:hover,
  input:focus {
    border-color: var(--border-strong);
    background: var(--surface-2);
    outline: 0;
  }
  .uses {
    font-size: 13px;
    color: var(--muted);
  }
  .buttons {
    display: flex;
    align-items: center;
    gap: 8px;
  }
  .code {
    font-size: 12.5px;
    color: var(--violet);
    margin-right: 4px;
  }
</style>
