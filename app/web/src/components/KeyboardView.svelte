<script lang="ts">
  // Draws the physical layout the keyboard reports, with legends per key: keymap-drawer style,
  // characters from the Windows layout, live pressed keys, a selection and marked keys.
  import type { Legend } from "../lib/legends";
  import { ABSENT_KEYS } from "../lib/board";
  import type { KeyPhysicalAttrs } from "../lib/types";

  type KeyLegend = Legend & { fallsThrough?: boolean };

  let {
    keys,
    legends,
    pressed = new Set<number>(),
    selected = -1,
    marked = [],
    dimOthers = false,
    showPositions = false,
    unit = 56,
    onpick,
  }: {
    keys: KeyPhysicalAttrs[];
    legends: KeyLegend[];
    pressed?: Set<number>;
    selected?: number;
    marked?: number[];
    dimOthers?: boolean;
    showPositions?: boolean;
    /** Pixels per key unit. */
    unit?: number;
    onpick?: (position: number) => void;
  } = $props();

  const PAD = 10;

  // Keys this keyboard really has (see lib/board.ts), with their positions in the keymap.
  const present = $derived(keys.map((k, i) => ({ k, i })).filter(({ i }) => !ABSENT_KEYS.has(i)));

  const s = $derived(unit / 100);

  // Bounding box of all keys, rotation included.
  const bounds = $derived.by(() => {
    let minX = Infinity, minY = Infinity, maxX = -Infinity, maxY = -Infinity;
    for (const { k } of present) {
      const a = (k.r / 100) * (Math.PI / 180);
      for (const [cx, cy] of [[k.x, k.y], [k.x + k.width, k.y], [k.x, k.y + k.height], [k.x + k.width, k.y + k.height]]) {
        const dx = cx - k.rx, dy = cy - k.ry;
        const x = k.r ? k.rx + dx * Math.cos(a) - dy * Math.sin(a) : cx;
        const y = k.r ? k.ry + dx * Math.sin(a) + dy * Math.cos(a) : cy;
        minX = Math.min(minX, x); minY = Math.min(minY, y); maxX = Math.max(maxX, x); maxY = Math.max(maxY, y);
      }
    }
    return present.length ? { minX, minY, width: maxX - minX, height: maxY - minY } : { minX: 0, minY: 0, width: 0, height: 0 };
  });

  function fontSize(text: string) {
    const n = text.replace("\n", "").length;
    return n <= 1 ? 16 : n <= 3 ? 13 : n <= 5 ? 11 : 9.5;
  }
</script>

<div class="board" style:width="{bounds.width * s + PAD * 2}px" style:height="{bounds.height * s + PAD * 2}px">
  {#each present as { k, i } (i)}
    {@const l = legends[i]}
    {@const isPressed = pressed.has(i)}
    {@const isMarked = marked.includes(i)}
    {@const main = showPositions ? String(i) : (l?.main ?? "")}
    <div
      class="slot"
      style:left="{(k.x - bounds.minX) * s + PAD}px"
      style:top="{(k.y - bounds.minY) * s + PAD}px"
      style:width="{k.width * s}px"
      style:height="{k.height * s}px"
      style:transform-origin="{(k.rx - k.x) * s}px {(k.ry - k.y) * s}px"
      style:transform={k.r ? `rotate(${k.r / 100}deg)` : undefined}
    >
      <button
        type="button"
        class="key {l?.kind ?? 'none'}"
        class:faded={l?.fallsThrough && !showPositions}
        class:pressed={isPressed}
        class:selected={selected === i}
        class:marked={isMarked}
        class:dim={dimOthers && !isMarked && selected !== i}
        aria-label="Key {i}: {l?.description ?? ''}"
        aria-pressed={onpick ? selected === i : undefined}
        tabindex={onpick ? 0 : -1}
        onclick={() => onpick?.(i)}
      >
        {#if !showPositions && !l?.fallsThrough}
          {#if l?.shift}<span class="shift">{l.shift}</span>{/if}
          {#if l?.altGr}<span class="altgr">{l.altGr}</span>{/if}
        {/if}
        <span class="main" class:lifted={!!l?.hold && !showPositions && !l?.fallsThrough} style:font-size="{fontSize(main)}px">{main}</span>
        {#if l?.hold && !showPositions && !l?.fallsThrough}<span class="hold">{l.hold}</span>{/if}
      </button>
    </div>
  {/each}
</div>

<style>
  .board {
    position: relative;
    flex: none;
  }
  .slot {
    position: absolute;
  }
  .key {
    position: absolute;
    inset: 2.5px;
    margin: 0;
    padding: 0;
    border-radius: 9px;
    background: var(--key);
    border: 1px solid var(--key-border);
    color: var(--text);
    box-shadow: 0 1px 0 rgb(0 0 0 / 0.25);
    transition: background 0.1s, box-shadow 0.12s, transform 0.08s, opacity 0.15s;
    cursor: default;
  }
  .key[tabindex="0"] {
    cursor: pointer;
  }
  .key.layer {
    background: var(--accent-soft);
    border-color: var(--accent-line);
    color: var(--accent-text);
  }
  .key.macro {
    color: var(--violet);
  }
  .key.device {
    color: var(--warn);
  }
  .key.media,
  .key.mouse {
    color: var(--ok);
  }
  .key.trans,
  .key.none,
  .key.faded {
    background: transparent;
    border-style: dashed;
    color: var(--faint);
    box-shadow: none;
  }
  .key.marked {
    background: var(--ok-soft);
    border: 1px solid var(--ok);
    color: var(--text);
  }
  .key.selected {
    box-shadow: 0 0 0 2px var(--accent), 0 6px 18px rgb(0 0 0 / 0.3);
  }
  .key.selected:not(.faded):not(.marked) {
    background: var(--key-hi);
  }
  .key.pressed {
    background: var(--accent);
    border: 1px solid var(--accent);
    border-style: solid;
    color: var(--on-accent);
    box-shadow: 0 0 0 4px var(--accent-soft), 0 6px 20px rgb(125 139 255 / 0.35);
    transform: translateY(1px);
    transition: none;
  }
  .key.dim {
    opacity: 0.35;
  }
  .main {
    position: absolute;
    left: 0;
    right: 0;
    top: 50%;
    transform: translateY(-50%);
    text-align: center;
    font-weight: 600;
    line-height: 1.05;
    white-space: pre-line;
    overflow: hidden;
    text-overflow: ellipsis;
    padding: 0 2px;
  }
  .main.lifted {
    top: 42%;
  }
  .shift,
  .altgr {
    position: absolute;
    top: 3px;
    font-size: 9.5px;
    line-height: 1.2;
  }
  .shift {
    left: 6px;
    color: var(--faint);
    font-weight: 500;
  }
  .altgr {
    right: 6px;
    color: var(--accent-text);
    font-weight: 600;
  }
  .hold {
    position: absolute;
    left: 2px;
    right: 2px;
    bottom: 4px;
    text-align: center;
    font-size: 8.5px;
    font-weight: 700;
    letter-spacing: 0.04em;
    text-transform: uppercase;
    color: var(--violet);
    white-space: nowrap;
    overflow: hidden;
    text-overflow: ellipsis;
  }
  .layer .hold {
    color: var(--accent-text);
  }
  .pressed .shift,
  .pressed .altgr,
  .pressed .hold {
    color: var(--on-accent);
  }
</style>
