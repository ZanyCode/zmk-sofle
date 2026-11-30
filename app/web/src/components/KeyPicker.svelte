<script lang="ts">
  // Picks a key (a HID usage): grouped tabs with the characters each key types under the Windows
  // layout, every ZMK key name under "All keys", or a key pressed on the PC keyboard while the
  // picker has focus.
  import { keyboard } from "../lib/keyboard.svelte";
  import { PICKER_GROUPS, ZMK_KEYS, usageFromCode, zmkKeyInfo } from "../lib/keycodes";
  import { keyLegend } from "../lib/legends";

  let {
    title,
    value,
    onpick,
    focused = $bindable(false),
  }: {
    title: string;
    /** The key chosen now (modifiers ignored), or undefined. */
    value?: number;
    onpick: (usage: number) => void;
    /** True while the picker listens for PC key presses. */
    focused?: boolean;
  } = $props();

  const ALL = "All keys";
  let group = $state(PICKER_GROUPS[0].label);
  let query = $state("");

  // Start on the tab that holds the current key.
  $effect(() => {
    if (value === undefined) return;
    const base = (value & 0xffffff) >>> 0;
    if (!PICKER_GROUPS.find((g) => g.label === group)?.values.includes(base)) {
      const found = PICKER_GROUPS.find((g) => g.values.includes(base));
      if (found) group = found.label;
    }
  });

  const current = $derived(value === undefined ? undefined : (value & 0xffffff) >>> 0);

  const values = $derived.by(() => {
    if (group !== ALL) return PICKER_GROUPS.find((g) => g.label === group)?.values ?? [];
    const q = query.trim().toLowerCase();
    return ZMK_KEYS.filter((k) => k.v >>> 24 === 0)
      .filter((k) => !q || k.n.some((n) => n.toLowerCase().includes(q)) || k.d.toLowerCase().includes(q))
      .map((k) => k.v >>> 0)
      .slice(0, 160);
  });

  function cell(v: number) {
    const l = keyLegend(v, keyboard.chars);
    const info = zmkKeyInfo(v);
    return { ...l, tip: info ? `${info.names.join(", ")} · ${info.description}` : `0x${v.toString(16)}` };
  }

  function onkeydown(e: KeyboardEvent) {
    if ((e.target as HTMLElement).tagName === "INPUT") return;
    const usage = usageFromCode(e.code);
    if (usage === undefined) return;
    e.preventDefault();
    e.stopPropagation();
    onpick(usage);
  }
</script>

<!-- Listening for PC key presses is the point of focusing the picker (its buttons stay reachable). -->
<!-- svelte-ignore a11y_no_noninteractive_element_interactions -->
<section
  class="card picker"
  aria-labelledby="pick-title"
  tabindex="-1"
  onfocusin={() => (focused = true)}
  onfocusout={(e) => {
    if (!(e.currentTarget as HTMLElement).contains(e.relatedTarget as Node)) focused = false;
  }}
  {onkeydown}
>
  <div class="head">
    <h2 id="pick-title">{title}</h2>
    <span class="listen" class:on={focused}>
      <span class="dot"></span>{focused ? "Listening: press a key on your PC keyboard" : "Or click here and press any key on your PC keyboard"}
    </span>
  </div>
  <div class="groups" role="tablist" aria-label="Key groups">
    {#each [...PICKER_GROUPS.map((g) => g.label), ALL] as label (label)}
      <button role="tab" aria-selected={group === label} onclick={() => (group = label)}>{label}</button>
    {/each}
  </div>
  {#if group === ALL}
    <input class="field" type="search" placeholder="Search ZMK names, e.g. C_PLAY or Calculator" bind:value={query} aria-label="Search keys" />
  {/if}
  <div class="grid" class:wide={group === ALL || group === "Media"}>
    {#each values as v (v)}
      {@const c = cell(v)}
      <button class="kc" aria-pressed={current === v} title={c.tip} aria-label={c.tip} onclick={() => onpick(v)}>
        {#if c.shift}<span class="s">{c.shift}</span>{/if}
        {#if c.altGr}<span class="a">{c.altGr}</span>{/if}
        <span class="m" class:long={c.main.length > 4}>{group === ALL ? `${c.main}` : c.main}</span>
        {#if group === ALL}<span class="n mono">{zmkKeyInfo(v)?.names[0]}</span>{/if}
      </button>
    {/each}
  </div>
  <div class="hint">Legends show what each key types with {keyboard.chars?.name ?? "your Windows layout"}. Hover a key for its ZMK name.</div>
</section>

<style>
  .picker {
    display: flex;
    flex-direction: column;
    gap: 12px;
    min-width: 0;
    outline: none;
  }
  .head {
    display: flex;
    flex-wrap: wrap;
    align-items: center;
    justify-content: space-between;
    gap: 10px;
  }
  h2 {
    margin: 0;
    font-size: 15px;
    font-weight: 650;
  }
  .listen {
    display: inline-flex;
    align-items: center;
    gap: 8px;
    font-size: 12.5px;
    color: var(--muted);
  }
  .listen.on {
    color: var(--accent-text);
  }
  .dot {
    width: 8px;
    height: 8px;
    border-radius: 50%;
    background: var(--faint);
  }
  .on .dot {
    background: var(--accent);
    box-shadow: 0 0 0 4px var(--accent-soft);
  }
  .groups {
    display: flex;
    flex-wrap: wrap;
    gap: 4px;
    padding-bottom: 10px;
    border-bottom: 1px solid var(--border);
  }
  .groups button {
    height: 32px;
    padding: 0 11px;
    border: 0;
    border-radius: 8px;
    background: transparent;
    color: var(--muted);
    font-size: 13px;
  }
  .groups button[aria-selected="true"] {
    background: var(--surface-3);
    color: var(--text);
    font-weight: 650;
  }
  .grid {
    display: grid;
    grid-template-columns: repeat(auto-fill, minmax(52px, 1fr));
    gap: 6px;
    max-height: 330px;
    overflow-y: auto;
  }
  .grid.wide {
    grid-template-columns: repeat(auto-fill, minmax(112px, 1fr));
  }
  .kc {
    position: relative;
    height: 48px;
    border-radius: 9px;
    border: 1px solid var(--key-border);
    background: var(--key);
    display: grid;
    place-items: center;
  }
  .kc:hover {
    border-color: var(--accent);
  }
  .kc[aria-pressed="true"] {
    border-color: var(--accent);
    background: var(--accent);
    color: var(--on-accent);
  }
  .s,
  .a {
    position: absolute;
    top: 2px;
    font-size: 9.5px;
  }
  .s {
    left: 5px;
    color: var(--faint);
  }
  .a {
    right: 5px;
    font-weight: 600;
    color: var(--accent-text);
  }
  .kc[aria-pressed="true"] .s,
  .kc[aria-pressed="true"] .a {
    color: inherit;
  }
  .m {
    font-size: 15px;
    font-weight: 600;
  }
  .m.long {
    font-size: 11.5px;
  }
  .n {
    position: absolute;
    bottom: 2px;
    font-size: 9px;
    color: var(--faint);
    max-width: 100%;
    overflow: hidden;
    text-overflow: ellipsis;
    white-space: nowrap;
    padding: 0 4px;
  }
</style>
