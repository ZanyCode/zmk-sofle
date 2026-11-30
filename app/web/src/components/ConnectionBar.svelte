<script lang="ts">
  import { keyboard } from "../lib/keyboard.svelte";
  import type { ConnectionPreference } from "../lib/types";
  import Badge from "./Badge.svelte";

  const options: { value: ConnectionPreference; label: string }[] = [
    { value: "auto", label: "Auto" },
    { value: "usb", label: "USB" },
    { value: "bluetooth", label: "Bluetooth" },
  ];
</script>

<div class="bar">
  {#if keyboard.state === "connected"}
    <Badge tone="ok" text={keyboard.description} />
    <button class="ghost" onclick={() => keyboard.refresh(true)}>Refresh</button>
    <button class="ghost" onclick={() => keyboard.disconnect()}>Disconnect</button>
  {:else}
    <div class="segmented" role="radiogroup" aria-label="Connection">
      {#each options as option (option.value)}
        <button
          role="radio"
          aria-checked={keyboard.preference === option.value}
          class:active={keyboard.preference === option.value}
          disabled={keyboard.state === "connecting"}
          onclick={() => (keyboard.preference = option.value)}>{option.label}</button
        >
      {/each}
    </div>
    <button class="primary" disabled={keyboard.state === "connecting"} onclick={() => keyboard.connect()}>
      {keyboard.state === "connecting" ? "Connecting …" : "Connect"}
    </button>
  {/if}
</div>

<style>
  .bar {
    display: flex;
    align-items: center;
    gap: 8px;
  }
  .segmented {
    display: flex;
    padding: 3px;
    border-radius: 10px;
    background: var(--surface-2);
    border: 1px solid var(--border);
  }
  .segmented button {
    border: 0;
    background: transparent;
    padding: 5px 12px;
    border-radius: 7px;
    color: var(--muted);
    cursor: pointer;
  }
  .segmented button.active {
    background: var(--surface);
    color: var(--text);
    box-shadow: 0 1px 3px rgb(0 0 0 / 0.12);
  }
  .primary,
  .ghost {
    border-radius: 10px;
    padding: 7px 16px;
    cursor: pointer;
    font-weight: 550;
  }
  .primary {
    border: 0;
    background: var(--accent);
    color: white;
  }
  .primary:hover:not(:disabled) {
    filter: brightness(1.08);
  }
  .ghost {
    border: 1px solid var(--border);
    background: var(--surface);
  }
  .ghost:hover {
    background: var(--surface-2);
  }
  button:disabled {
    opacity: 0.6;
    cursor: default;
  }
</style>
