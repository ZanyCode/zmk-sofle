<script lang="ts">
  // A binding inside a behavior (a shift variant's keys, a tap dance's taps, a macro step): shown
  // as a key, changed in a dialog with the same editor and key picker as the keymap.
  import { untrack } from "svelte";
  import { keyboard } from "../lib/keyboard.svelte";
  import { legendFor } from "../lib/legends";
  import type { Binding } from "../lib/types";
  import BindingEditor, { type PickTarget } from "./BindingEditor.svelte";
  import KeyPicker from "./KeyPicker.svelte";

  let {
    binding,
    title,
    onchange,
    disabled = false,
    compact = false,
    autoOpen = false,
  }: {
    binding: Binding;
    /** Dialog title: "Normal", "Tap 2×", "Step 4". */
    title: string;
    onchange: (b: Binding) => void;
    disabled?: boolean;
    compact?: boolean;
    /** Opens the dialog when it appears (a step just added). */
    autoOpen?: boolean;
  } = $props();

  const ctx = $derived({ behaviors: keyboard.behaviors, chars: keyboard.chars, layerName: keyboard.layerName });
  const legend = $derived(legendFor(binding, ctx));

  let dialog = $state<HTMLDialogElement>();
  let draft = $state<Binding>({ behaviorId: 0, param1: 0, param2: 0 });
  let picker = $state<PickTarget | null>(null);
  let isOpen = $state(false);
  const draftLegend = $derived(legendFor(draft, ctx));

  function open() {
    draft = { ...binding };
    picker = null;
    isOpen = true;
    dialog?.showModal();
  }

  $effect(() => {
    if (autoOpen && dialog) untrack(open);
  });

  function ok() {
    dialog?.close();
    onchange({ ...draft });
  }
</script>

<button class="field-btn" class:compact onclick={open} {disabled} title={legend.description}>
  <span class="key">{legend.main || "—"}</span>
  {#if !compact}<span class="desc">{legend.description}</span>{/if}
  <span class="code mono">{legend.code}</span>
</button>

<dialog bind:this={dialog} onclose={() => { picker = null; isOpen = false; }}>
  {#if isOpen}
  <div class="head">
    <div>
      <div class="eyebrow">{title}</div>
      <h2>{draftLegend.description || "Nothing"}</h2>
    </div>
    <span class="code mono">{draftLegend.code}</span>
  </div>
  <div class="body">
    <BindingEditor binding={draft} isBase={false} onchange={(b) => (draft = b)} bind:picker />
    {#if picker}
      <KeyPicker title={picker.title} value={picker.value} onpick={(u) => picker?.set(u)} />
    {/if}
  </div>
  <div class="actions">
    <button class="btn" onclick={() => dialog?.close()}>Cancel</button>
    <button class="btn primary" onclick={ok}>Use this</button>
  </div>
  {/if}
</dialog>

<style>
  .field-btn {
    display: inline-flex;
    align-items: center;
    gap: 10px;
    min-height: 40px;
    max-width: 100%;
    padding: 4px 12px 4px 6px;
    border-radius: 10px;
    border: 1px solid var(--border-strong);
    background: var(--surface);
    color: var(--text);
    cursor: pointer;
    text-align: left;
  }
  .field-btn:hover:not(:disabled) {
    background: var(--surface-2);
  }
  .field-btn.compact {
    min-height: 34px;
    padding: 2px 10px 2px 4px;
  }
  .key {
    min-width: 32px;
    height: 30px;
    padding: 0 8px;
    border-radius: 7px;
    display: inline-grid;
    place-items: center;
    background: var(--key);
    border: 1px solid var(--key-border);
    font-weight: 650;
    font-size: 13px;
    white-space: pre;
  }
  .compact .key {
    height: 26px;
  }
  .desc {
    font-size: 13px;
    overflow: hidden;
    text-overflow: ellipsis;
    white-space: nowrap;
  }
  .code {
    font-size: 12px;
    color: var(--violet);
    white-space: nowrap;
  }
  dialog {
    width: min(920px, calc(100vw - 48px));
    max-height: calc(100vh - 48px);
    border: 1px solid var(--border-strong);
    border-radius: 18px;
    background: var(--surface);
    color: var(--text);
    padding: 22px 24px;
  }
  dialog::backdrop {
    background: rgba(0, 0, 0, 0.45);
  }
  .head {
    display: flex;
    justify-content: space-between;
    align-items: flex-start;
    gap: 12px;
    margin-bottom: 14px;
  }
  h2 {
    margin: 2px 0 0;
    font-size: 19px;
  }
  .body {
    display: flex;
    flex-direction: column;
    gap: 16px;
  }
  .actions {
    display: flex;
    justify-content: flex-end;
    gap: 10px;
    margin-top: 18px;
  }
</style>
