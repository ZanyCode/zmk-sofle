<script lang="ts">
  // Shift variant (mod-morph): one binding normally, another while certain modifiers are held.
  import { cloneConfig, editor } from "../../lib/editor.svelte";
  import type { BehaviorConfig, Binding, ModMorphConfig } from "../../lib/types";
  import BindingField from "../BindingField.svelte";
  import BehaviorHeader from "./BehaviorHeader.svelte";

  let { id, config, onselect }: { id: number; config: BehaviorConfig; onselect: (id: number) => void } = $props();

  const mm = $derived(config.modMorph!);

  function change(label: string, mutate: (m: ModMorphConfig) => void) {
    const next = cloneConfig(config);
    mutate(next.modMorph!);
    editor.setConfig(id, next, label);
  }

  // Modifier bits: left in the low nibble, right in the high one.
  const MODS: [number, string][] = [[0x01, "Ctrl"], [0x02, "Shift"], [0x04, "Alt"], [0x08, "Win"]];
  const both = (bit: number) => bit | (bit << 4);
  const has = (mask: number, bit: number) => (mask & both(bit)) !== 0;
  const toggle = (mask: number, bit: number) => (has(mask, bit) ? mask & ~both(bit) : mask | both(bit));
  const modNames = $derived(MODS.filter(([bit]) => has(mm.mods, bit)).map(([, n]) => n).join(" or ") || "no modifier");
</script>

<section class="card cfg-panel" aria-label="Shift variant">
  <BehaviorHeader {id} {config} kind="Shift variant" {onselect} />

  <div class="pair">
    <div class="cfg-field">
      <span class="cfg-label">Normally</span>
      <BindingField binding={mm.normal} title="Normally" disabled={editor.busy}
        onchange={(b: Binding) => change("Change shift variant", (m) => (m.normal = b))} />
    </div>
    <div class="cfg-field">
      <span class="cfg-label">With {modNames} held</span>
      <BindingField binding={mm.morph} title={`With ${modNames} held`} disabled={editor.busy}
        onchange={(b: Binding) => change("Change shift variant", (m) => (m.morph = b))} />
    </div>
  </div>

  <div class="cfg-field">
    <span class="cfg-label">Switches while one of these is held (left or right)</span>
    <div class="chips">
      {#each MODS as [bit, name] (bit)}
        <button class="chip" aria-pressed={has(mm.mods, bit)} disabled={editor.busy}
          onclick={() => change("Change modifiers", (m) => { m.mods = toggle(m.mods, bit); m.keepMods &= m.mods; })}>{name}</button>
      {/each}
    </div>
  </div>

  <div class="cfg-field">
    <span class="cfg-label">Keep these held for the variant (otherwise they are let go while it types)</span>
    <div class="chips">
      {#each MODS.filter(([bit]) => has(mm.mods, bit)) as [bit, name] (bit)}
        <button class="chip" aria-pressed={has(mm.keepMods, bit)} disabled={editor.busy}
          onclick={() => change("Change kept modifiers", (m) => (m.keepMods = toggle(m.keepMods, bit) & m.mods))}>{name}</button>
      {:else}
        <span class="hint">Pick a modifier above first.</span>
      {/each}
    </div>
  </div>
</section>

<style>
  .pair {
    display: grid;
    grid-template-columns: 1fr 1fr;
    gap: 18px;
  }
  .chips {
    display: flex;
    flex-wrap: wrap;
    gap: 6px;
  }
  @media (max-width: 900px) {
    .pair {
      grid-template-columns: 1fr;
    }
  }
</style>
