<script lang="ts">
  // Behaviors or macros as the keyboard reports them, with where each one is used.
  import { keyboard } from "../lib/keyboard.svelte";
  import { kindName } from "../lib/legends";
  import type { BehaviorDetails } from "../lib/types";

  let { show }: { show: "behaviors" | "macros" } = $props();

  const BUILT_IN = new Set(["kp", "trans", "none", "mo", "tog", "to", "sl", "sk", "lt", "mt", "kt", "gresc", "caps_word", "key_repeat"]);
  const isMacro = (b: BehaviorDetails) => b.type.startsWith("behavior-macro");

  const groups = $derived.by(() => {
    const all = [...keyboard.behaviors.values()].filter((b) => (show === "macros" ? isMacro(b) : !isMacro(b)));
    const byGroup = new Map<string, BehaviorDetails[]>();
    for (const b of all) {
      let group = kindName(b.type);
      if (show === "behaviors") {
        if (b.type.startsWith("behavior-sensor")) group = "Knob";
        else if (BUILT_IN.has(b.label)) group = "Built in";
        else if (["behavior-reset", "behavior-bluetooth", "behavior-outputs", "behavior-ext-power", "behavior-backlight", "behavior-rgb-underglow", "behavior-studio-unlock", "behavior-soft-off"].includes(b.type)) group = "Device";
      }
      byGroup.set(group, [...(byGroup.get(group) ?? []), b]);
    }
    const order = ["Tap / hold", "Shift variant", "Tap dance", "Macro", "Built in", "Device", "Knob"];
    return [...byGroup.entries()]
      .sort(([a], [b]) => (order.indexOf(a) + 99 * +(order.indexOf(a) < 0)) - (order.indexOf(b) + 99 * +(order.indexOf(b) < 0)))
      .map(([name, list]) => ({ name, list: list.sort((a, b) => a.label.localeCompare(b.label)) }));
  });

  /** "Base: A, S · Layer 1: 4" for a behavior. */
  function usedOn(id: number): string {
    const parts: string[] = [];
    keyboard.keymap?.layers.forEach((layer, i) => {
      const legends = keyboard.legends(i);
      const keys = layer.bindings.flatMap((b, pos) => (b.behaviorId === id ? [legends[pos]?.main.replace("\n", " ") || String(pos)] : []));
      if (keys.length) parts.push(`${keyboard.layerName(layer.id)}: ${keys.slice(0, 6).join(", ")}${keys.length > 6 ? ` +${keys.length - 6}` : ""}`);
    });
    return parts.join(" · ");
  }
</script>

<header class="head">
  <div>
    <div class="eyebrow">{keyboard.info?.name ?? "Keyboard"}</div>
    <h1>{show === "macros" ? "Macros" : "Behaviors"}</h1>
  </div>
</header>

<p class="intro">
  {#if show === "macros"}
    Every macro on the keyboard and the keys that run it. Editing steps, waits and taps arrives with Phase 3.
  {:else}
    Everything a key can do on this keyboard, as the keymap names it. Tuning hold-taps (timing, which keys turn them into a hold),
    shift variants and new behaviors arrives with Phase 3.
  {/if}
</p>

{#each groups as group (group.name)}
  <section class="card group" aria-labelledby="g-{group.name}">
    <h2 id="g-{group.name}">{group.name} <span class="count">{group.list.length}</span></h2>
    <ul>
      {#each group.list as b (b.id)}
        {@const used = usedOn(b.id)}
        <li>
          <span class="label mono">&amp;{b.label || "?"}</span>
          <span class="name">{b.displayName}</span>
          <span class="used" class:unused={!used}>{used || "Not on any key"}</span>
        </li>
      {/each}
    </ul>
  </section>
{:else}
  <div class="card empty">{keyboard.loadingKeymap ? "Reading from the keyboard …" : "Nothing reported."}</div>
{/each}

<style>
  .head h1 {
    margin: 4px 0 0;
    font-family: var(--font-display);
    font-size: 30px;
    font-weight: 650;
    letter-spacing: -0.015em;
  }
  .intro {
    margin: 0;
    color: var(--muted);
    max-width: 760px;
  }
  .group {
    padding: 16px 20px 8px;
  }
  h2 {
    margin: 0 0 6px;
    font-size: 15px;
    font-weight: 650;
  }
  .count {
    font-size: 12px;
    color: var(--faint);
    font-weight: 500;
    margin-left: 4px;
  }
  ul {
    list-style: none;
    margin: 0;
    padding: 0;
  }
  li {
    display: grid;
    grid-template-columns: 150px minmax(140px, 220px) minmax(0, 1fr);
    gap: 16px;
    align-items: center;
    min-height: 44px;
    border-top: 1px solid var(--border);
    font-size: 13.5px;
  }
  .label {
    color: var(--violet);
  }
  .name {
    font-weight: 600;
  }
  .used {
    color: var(--muted);
    font-size: 13px;
  }
  .used.unused {
    color: var(--faint);
    font-style: italic;
  }
  .empty {
    color: var(--muted);
  }
  @media (max-width: 760px) {
    li {
      grid-template-columns: 1fr;
      gap: 2px;
      padding: 8px 0;
    }
  }
</style>
