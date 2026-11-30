<script lang="ts">
  import BatteryRing from "./BatteryRing.svelte";
  import Badge from "./Badge.svelte";
  import Card from "./Card.svelte";
  import type { FirmwareVersion, Half } from "../lib/types";

  let {
    title,
    half,
    firmware,
    role,
    mismatch = false,
  }: { title: string; half: Half | null | undefined; firmware: FirmwareVersion | null | undefined; role: string; mismatch?: boolean } =
    $props();

  const connected = $derived(half?.connected === true);
</script>

<Card {title}>
  {#snippet badge()}
    <Badge tone={connected ? "ok" : "neutral"} text={connected ? "Connected" : "Not connected"} />
  {/snippet}

  <div class="body">
    <BatteryRing percent={connected ? (half?.batteryPercent ?? null) : null} />
    <div class="details">
      <div class="item">
        <span class="label">Role</span>
        <span>{role}</span>
      </div>
      <div class="item">
        <span class="label">Firmware</span>
        <span class="mono value" title={firmware?.zmkVersion ? `ZMK ${firmware.zmkVersion}` : undefined}>{firmware?.commit || "unknown"}</span>
      </div>
      {#if mismatch}
        <p class="warning">Runs a different build than the other half.</p>
      {/if}
    </div>
  </div>
</Card>

<style>
  .body {
    display: flex;
    align-items: center;
    gap: 22px;
  }
  .details {
    flex: 1;
    min-width: 0;
    display: flex;
    flex-direction: column;
    gap: 12px;
  }
  .item {
    display: flex;
    flex-direction: column;
    gap: 2px;
  }
  .label {
    color: var(--muted);
    font-size: 12px;
  }
  .value {
    overflow-wrap: anywhere;
    user-select: text;
  }
  .warning {
    margin: 0;
    font-size: 12.5px;
    color: var(--warn);
  }
</style>
