<script lang="ts">
  // Caps word: shifts letters until a key outside the "keeps going" list is pressed. Also key
  // repeat, which has one setting: the key kinds it repeats.
  import { cloneConfig, editor } from "../../lib/editor.svelte";
  import { keyboard } from "../../lib/keyboard.svelte";
  import { keyLegend } from "../../lib/legends";
  import { zmkKeyName } from "../../lib/keycodes";
  import type { BehaviorConfig } from "../../lib/types";
  import type { PickTarget } from "../BindingEditor.svelte";
  import KeyPicker from "../KeyPicker.svelte";
  import BehaviorHeader from "./BehaviorHeader.svelte";

  let { id, config, onselect }: { id: number; config: BehaviorConfig; onselect: (id: number) => void } = $props();

  function change(label: string, mutate: (c: BehaviorConfig) => void) {
    const next = cloneConfig(config);
    mutate(next);
    editor.setConfig(id, next, label);
  }

  const MODS: [number, string][] = [[0x02, "Shift"], [0x01, "Ctrl"], [0x04, "Alt"], [0x40, "AltGr"], [0x08, "Win"]];
  let picker = $state<PickTarget | null>(null);
  const PAGES: [number, string][] = [[7, "Keyboard keys"], [12, "Media keys (volume, play, ...)"]];
</script>

{#if config.capsWord}
  {@const cw = config.capsWord}
  <section class="card cfg-panel" aria-label="Caps word">
    <BehaviorHeader {id} {config} kind="Caps word" {onselect} />
    <p class="hint">Letters are typed with the modifier below until a key that is not a letter, number or in the list is pressed.</p>

    <div class="cfg-field">
      <span class="cfg-label">Adds to letters</span>
      <div class="chips">
        {#each MODS as [bit, name] (bit)}
          <button class="chip" aria-pressed={(cw.mods & bit) !== 0} disabled={editor.busy}
            onclick={() => change("Change caps word", (c) => (c.capsWord!.mods ^= bit))}>{name}</button>
        {/each}
      </div>
    </div>

    <div class="cfg-field">
      <span class="cfg-label">Also keeps going on</span>
      <div class="chips">
        {#each cw.continueList as value, i (i)}
          <span class="keychip" title={zmkKeyName(value)}>
            {keyLegend(value, keyboard.chars).main || zmkKeyName(value)}
            <button class="x" aria-label="Remove {zmkKeyName(value)}" disabled={editor.busy}
              onclick={() => change("Change caps word", (c) => c.capsWord!.continueList.splice(i, 1))}>✕</button>
          </span>
        {/each}
        <button class="chip" disabled={editor.busy || cw.continueList.length >= 32}
          onclick={() => (picker = { title: "Keeps caps word going", set: (u) => { picker = null; change("Change caps word", (c) => c.capsWord!.continueList.push(u)); } })}>+ Add key</button>
      </div>
    </div>
    {#if picker}
      <KeyPicker title={picker.title} onpick={(u) => picker?.set(u)} />
    {/if}
  </section>
{:else if config.keyRepeat}
  {@const kr = config.keyRepeat}
  <section class="card cfg-panel" aria-label="Key repeat">
    <BehaviorHeader {id} {config} kind="Key repeat" {onselect} />
    <p class="hint">Sends the last key again. It remembers keys of these kinds:</p>
    <div class="checks">
      {#each PAGES as [page, label] (page)}
        <label class="cfg-check"><input type="checkbox" checked={kr.usagePages.includes(page)} disabled={editor.busy}
          onchange={(e) => change("Change key repeat", (c) => {
            const pages = c.keyRepeat!.usagePages.filter((p) => p !== page);
            c.keyRepeat!.usagePages = e.currentTarget.checked ? [...pages, page] : pages;
          })} />{label}</label>
      {/each}
    </div>
  </section>
{/if}

<style>
  .chips {
    display: flex;
    flex-wrap: wrap;
    align-items: center;
    gap: 6px;
  }
  .keychip {
    display: inline-flex;
    align-items: center;
    gap: 6px;
    height: 32px;
    padding: 0 4px 0 10px;
    border-radius: 8px;
    background: var(--key);
    border: 1px solid var(--key-border);
    font-weight: 600;
    font-size: 13px;
  }
  .x {
    width: 24px;
    height: 24px;
    border: 0;
    border-radius: 6px;
    background: transparent;
    color: var(--muted);
    cursor: pointer;
  }
  .x:hover {
    background: var(--surface-3);
    color: var(--text);
  }
  .checks {
    display: flex;
    flex-direction: column;
    gap: 10px;
  }
  p {
    margin: 0;
  }
</style>
