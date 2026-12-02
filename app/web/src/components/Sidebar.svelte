<script lang="ts">
  import { keyboard } from "../lib/keyboard.svelte";
  import { volts } from "../lib/battery";
  import type { Page } from "../lib/pages";

  let { page = $bindable() }: { page: Page } = $props();

  const behaviorCount = $derived(
    [...keyboard.behaviors.values()].filter((b) => b.inUse !== false && ["behavior-hold-tap", "behavior-mod-morph", "behavior-tap-dance"].includes(b.type) && !["lt", "mt", "gresc", "sl"].includes(b.label)).length,
  );
  const macroCount = $derived([...keyboard.behaviors.values()].filter((b) => b.inUse !== false && b.type.startsWith("behavior-macro")).length);

  const items = $derived<{ id: Page; label: string; count?: number; icon: string }[]>([
    { id: "overview", label: "Overview", icon: "M4 4h7v7H4z M13 4h7v7h-7z M4 13h7v7H4z M13 13h7v7h-7z" },
    { id: "keymap", label: "Keymap", count: keyboard.keymap?.layers.length, icon: "M3 6.5h18v11H3z M7 10.5h.01 M10.5 10.5h.01 M14 10.5h.01 M17.5 10.5h.01 M8 14h8" },
    { id: "behaviors", label: "Behaviors", count: behaviorCount || undefined, icon: "M4 7h9 M17 7h3 M15 5v4 M4 12h3 M11 12h9 M9 10v4 M4 17h11 M19 17h1 M17 15v4" },
    { id: "macros", label: "Macros", count: macroCount || undefined, icon: "M4 6h11 M4 11h11 M4 16h6 M15 14.5l5 3-5 3z" },
    { id: "combos", label: "Combos & layer rules", icon: "M3 8h7v8H3z M14 8h7v8h-7z M10 12h4" },
    { id: "device", label: "Device", icon: "M12 9a3 3 0 1 0 0 6a3 3 0 1 0 0-6 M12 2.5v3 M12 18.5v3 M2.5 12h3 M18.5 12h3 M5.3 5.3l2.1 2.1 M16.6 16.6l2.1 2.1 M5.3 18.7l2.1-2.1 M16.6 7.4l2.1-2.1" },
  ]);

  const connected = $derived(keyboard.state === "connected");
  const left = $derived(keyboard.status?.left?.batteryPercent ?? null);
  const right = $derived(keyboard.status?.right?.connected ? keyboard.status.right.batteryPercent : null);
  const leftMv = $derived(keyboard.status?.left?.batteryMillivolts ?? null);
  const rightMv = $derived(keyboard.status?.right?.connected ? (keyboard.status.right.batteryMillivolts ?? null) : null);
  const via = $derived(keyboard.description.startsWith("Bluetooth") ? "Bluetooth" : "USB");
</script>

<aside>
  <div class="brand">
    <span class="logo" aria-hidden="true">
      <svg width="20" height="20" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.9" stroke-linecap="round" stroke-linejoin="round"
        ><path d="M3 7.5h7.5v10H3z M13.5 7.5H21v10h-7.5z M5.5 11h.01 M8 11h.01 M16 11h.01 M18.5 11h.01 M6 14.5h2 M16 14.5h2" /></svg
      >
    </span>
    <div>
      <div class="name">Sofle Manager</div>
      <div class="sub">{keyboard.info?.name ?? "Eyelash Sofle"}{keyboard.isMock ? " · mock data" : ""}</div>
    </div>
  </div>

  <nav aria-label="Sections">
    {#each items as item (item.id)}
      <button class="nav" class:active={page === item.id} aria-current={page === item.id ? "page" : undefined} onclick={() => (page = item.id)}>
        <svg width="18" height="18" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"
          ><path d={item.icon} /></svg
        >
        <span class="label">{item.label}</span>
        {#if item.count}<span class="count">{item.count}</span>{/if}
      </button>
    {/each}
  </nav>

  <div class="foot">
    <div class="device">
      <div class="state">
        <span class="dot" class:on={connected}></span>
        {connected ? `Connected · ${via}` : keyboard.state === "connecting" ? "Connecting …" : "Not connected"}
      </div>
      {#if connected}
        <div class="bars">
          <span>Left</span>
          <span class="bar"><span style:width="{left ?? 0}%"></span></span>
          <span class="pct">{volts(leftMv)}</span>
          <span>Right</span>
          <span class="bar"><span style:width="{right ?? 0}%"></span></span>
          <span class="pct">{volts(rightMv)}</span>
        </div>
      {/if}
    </div>
    <p class="note">Changes work on the keyboard at once; Save keeps them over a restart. Keymap, behaviors, macros, combos and device settings are all editable here.</p>
  </div>
</aside>

<style>
  aside {
    width: 248px;
    flex: none;
    display: flex;
    flex-direction: column;
    gap: 26px;
    padding: 22px 14px 18px;
    background: var(--surface);
    border-right: 1px solid var(--border);
    overflow-y: auto;
  }
  .brand {
    display: flex;
    align-items: center;
    gap: 11px;
    padding: 0 8px;
  }
  .logo {
    width: 34px;
    height: 34px;
    border-radius: 10px;
    background: var(--accent);
    color: var(--on-accent);
    display: grid;
    place-items: center;
    flex: none;
  }
  .name {
    font-weight: 650;
    font-size: 15px;
  }
  .sub {
    font-size: 12px;
    color: var(--muted);
  }
  nav {
    display: flex;
    flex-direction: column;
    gap: 2px;
  }
  .nav {
    display: flex;
    align-items: center;
    gap: 12px;
    height: 40px;
    padding: 0 10px;
    border: 0;
    border-radius: 10px;
    background: transparent;
    color: var(--muted);
    font-weight: 500;
    text-align: left;
  }
  .nav:hover {
    background: var(--surface-2);
    color: var(--text);
  }
  .nav.active {
    background: var(--accent-soft);
    color: var(--accent-text);
    font-weight: 600;
  }
  .label {
    flex: 1;
  }
  .count {
    font-size: 12px;
    color: var(--faint);
    font-variant-numeric: tabular-nums;
  }
  .foot {
    margin-top: auto;
    display: flex;
    flex-direction: column;
    gap: 12px;
  }
  .device {
    border: 1px solid var(--border);
    border-radius: 12px;
    padding: 12px;
    display: flex;
    flex-direction: column;
    gap: 10px;
    background: var(--surface-2);
  }
  .state {
    display: flex;
    align-items: center;
    gap: 8px;
    font-size: 12.5px;
    font-weight: 600;
  }
  .dot {
    width: 8px;
    height: 8px;
    border-radius: 50%;
    background: var(--faint);
  }
  .dot.on {
    background: var(--ok);
  }
  .bars {
    display: grid;
    grid-template-columns: 38px minmax(0, 1fr) 36px;
    align-items: center;
    gap: 8px;
    font-size: 12px;
    color: var(--muted);
  }
  .bar {
    height: 5px;
    border-radius: 3px;
    background: var(--surface-3);
    overflow: hidden;
  }
  .bar span {
    display: block;
    height: 100%;
    background: var(--ok);
    transition: width 0.6s;
  }
  .pct {
    text-align: right;
    color: var(--text);
    font-variant-numeric: tabular-nums;
  }
  .note {
    margin: 0;
    padding: 0 6px;
    font-size: 12px;
    color: var(--muted);
  }
</style>
