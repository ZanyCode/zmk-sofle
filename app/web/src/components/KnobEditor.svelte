<script lang="ts">
  // Edits an encoder binding: a key for each turn direction (&inc_dec_kp), another sensor
  // behavior, or nothing on this layer (falls through to the layers below).
  import { keyboard } from "../lib/keyboard.svelte";
  import { CONSUMER, usage } from "../lib/keycodes";
  import { keyLegend } from "../lib/legends";
  import type { Binding } from "../lib/types";
  import type { PickTarget } from "./BindingEditor.svelte";

  let {
    binding,
    isBase,
    below,
    onchange,
    picker = $bindable(null),
  }: {
    binding: Binding;
    isBase: boolean;
    below?: string;
    onchange: (b: Binding) => void;
    picker?: PickTarget | null;
  } = $props();

  const sensors = $derived([...keyboard.behaviors.values()].filter((b) => b.type.startsWith("behavior-sensor")));
  const behavior = $derived(keyboard.behaviors.get(binding.behaviorId));
  const twoKeys = $derived(behavior?.type === "behavior-sensor-rotate-var");
  let target = $state<"cw" | "ccw">("cw");

  const keyText = (v: number) => keyLegend(v, keyboard.chars).main;

  function choose(id: number) {
    const b = keyboard.behaviors.get(id);
    if (id === 0) onchange({ behaviorId: 0, param1: 0, param2: 0 });
    else if (b?.type === "behavior-sensor-rotate-var")
      onchange({ behaviorId: id, param1: twoKeys ? binding.param1 : usage(CONSUMER, 0xe9), param2: twoKeys ? binding.param2 : usage(CONSUMER, 0xea) });
    else onchange({ behaviorId: id, param1: 0, param2: 0 });
  }

  $effect(() => {
    const b = binding;
    picker = twoKeys
      ? target === "cw"
        ? { title: "Pick the key for turning right", value: b.param1, set: (u) => onchange({ ...b, param1: u }) }
        : { title: "Pick the key for turning left", value: b.param2, set: (u) => onchange({ ...b, param2: u }) }
      : null;
  });
</script>

<div class="knob">
  <div class="list" role="radiogroup" aria-label="Knob">
    <button role="radio" class="item" aria-checked={binding.behaviorId === 0} onclick={() => choose(0)}>
      <span class="name">{isBase ? "Nothing" : "Falls through"}</span>
      <span class="desc">{isBase ? "Turning the knob does nothing." : `Does what it does on the layer below${below ? ` (${below})` : ""}.`}</span>
    </button>
    {#each sensors as b (b.id)}
      <button role="radio" class="item" aria-checked={binding.behaviorId === b.id} onclick={() => choose(b.id)}>
        <span class="name">{b.type === "behavior-sensor-rotate-var" ? "A key per direction" : b.displayName}</span>
        <span class="mono muted">&{b.label}</span>
      </button>
    {/each}
  </div>
  {#if twoKeys}
    <div class="pair">
      <button class="slot" aria-pressed={target === "ccw"} onclick={() => (target = "ccw")}>
        <span class="muted">Turn left</span><strong>{keyText(binding.param2)}</strong>
      </button>
      <button class="slot" aria-pressed={target === "cw"} onclick={() => (target = "cw")}>
        <span class="muted">Turn right</span><strong>{keyText(binding.param1)}</strong>
      </button>
    </div>
  {/if}
</div>

<style>
  .knob {
    display: flex;
    flex-direction: column;
    gap: 14px;
  }
  .list {
    display: flex;
    flex-direction: column;
    gap: 4px;
  }
  .item {
    display: grid;
    grid-template-columns: 1fr auto;
    gap: 0 10px;
    padding: 9px 12px;
    border-radius: 10px;
    border: 1px solid var(--border);
    background: transparent;
    text-align: left;
  }
  .item[aria-checked="true"] {
    border-color: var(--accent);
    background: var(--accent-soft);
  }
  .name {
    font-weight: 600;
  }
  .desc {
    grid-column: 1 / -1;
    font-size: 12.5px;
    color: var(--muted);
  }
  .muted {
    color: var(--muted);
    font-size: 13px;
  }
  .pair {
    display: grid;
    grid-template-columns: repeat(2, minmax(0, 1fr));
    gap: 10px;
  }
  .slot {
    display: flex;
    flex-direction: column;
    align-items: flex-start;
    gap: 2px;
    padding: 12px 14px;
    border-radius: 12px;
    border: 1px solid var(--border);
    background: var(--surface-2);
    text-align: left;
  }
  .slot strong {
    font-size: 17px;
  }
  .slot[aria-pressed="true"] {
    border-color: var(--accent);
    box-shadow: 0 0 0 1px var(--accent);
  }
</style>
