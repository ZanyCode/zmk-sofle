<script lang="ts">
  // Battery as a ring: filled and coloured by the firmware's percentage, labelled with the voltage
  // (see lib/battery.ts).
  let { percent, millivolts = null, size = 112, dim = false }: { percent: number | null; millivolts?: number | null; size?: number; dim?: boolean } = $props();

  const stroke = $derived(size >= 100 ? 9 : 6);
  const r = $derived((size - stroke) / 2);
  const circumference = $derived(2 * Math.PI * r);
  const value = $derived(percent ?? 0);
  const color = $derived(dim || percent === null ? "var(--muted)" : value > 40 ? "var(--ok)" : value > 15 ? "var(--warn)" : "var(--bad)");
</script>

<div class="ring" style:width="{size}px" style:height="{size}px">
  <svg viewBox="0 0 {size} {size}" width={size} height={size} aria-hidden="true">
    <circle cx={size / 2} cy={size / 2} {r} fill="none" stroke="var(--surface-3)" stroke-width={stroke} />
    <circle
      cx={size / 2}
      cy={size / 2}
      {r}
      fill="none"
      stroke={color}
      stroke-width={stroke}
      stroke-linecap="round"
      stroke-dasharray={circumference}
      stroke-dashoffset={circumference * (1 - value / 100)}
      transform="rotate(-90 {size / 2} {size / 2})"
    />
  </svg>
  <div class="label">
    {#if percent === null}
      <span class="value muted">–</span>
    {:else}
      <span class="value" style:font-size="{Math.round(size / 4.4)}px">{millivolts ? (millivolts / 1000).toFixed(2) : "–"}<small>V</small></span>
    {/if}
    {#if size >= 100}<span class="caption">Battery</span>{/if}
  </div>
</div>

<style>
  .ring {
    position: relative;
    flex: none;
  }
  circle {
    transition: stroke-dashoffset 0.6s ease, stroke 0.3s;
  }
  .label {
    position: absolute;
    inset: 0;
    display: grid;
    place-content: center;
    text-align: center;
  }
  .value {
    font-size: 26px;
    font-weight: 650;
    letter-spacing: -0.02em;
    line-height: 1;
  }
  .value small {
    font-size: 14px;
    font-weight: 500;
    margin-left: 1px;
    color: var(--muted);
  }
  .muted {
    color: var(--muted);
  }
  .caption {
    font-size: 11px;
    color: var(--muted);
    text-transform: uppercase;
    letter-spacing: 0.08em;
    margin-top: 4px;
  }
</style>
