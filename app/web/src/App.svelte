<script lang="ts">
  import Sidebar from "./components/Sidebar.svelte";
  import { keyboard } from "./lib/keyboard.svelte";
  import type { Page } from "./lib/pages";
  import Behaviors from "./pages/Behaviors.svelte";
  import Keymap from "./pages/Keymap.svelte";
  import Macros from "./pages/Macros.svelte";
  import Overview from "./pages/Overview.svelte";
  import Upcoming from "./pages/Upcoming.svelte";
  import type { ConnectionPreference } from "./lib/types";

  let page = $state<Page>("overview");
  const connected = $derived(keyboard.state === "connected");

  const preferences: [ConnectionPreference, string][] = [["auto", "Auto"], ["usb", "USB"], ["bluetooth", "Bluetooth"]];
</script>

<div class="app">
  <Sidebar bind:page />

  <main>
    <div class="content">
      {#if keyboard.error}
        <div class="error" role="alert">{keyboard.error}</div>
      {/if}

      {#if !connected}
        <div class="connect">
          <div class="card connect-card">
            <span class="logo" aria-hidden="true">
              <svg width="30" height="30" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.7" stroke-linecap="round" stroke-linejoin="round"
                ><path d="M3 7.5h7.5v10H3z M13.5 7.5H21v10h-7.5z M5.5 11h.01 M8 11h.01 M16 11h.01 M18.5 11h.01 M6 14.5h2 M16 14.5h2" /></svg
              >
            </span>
            <h1>Connect your keyboard</h1>
            <p>Plug the left half in by USB, or use Bluetooth if this PC is paired with it. Auto tries USB first.</p>
            <div class="segmented" role="radiogroup" aria-label="Connect over">
              {#each preferences as [id, label] (id)}
                <button role="radio" aria-checked={keyboard.preference === id} onclick={() => (keyboard.preference = id)}>{label}</button>
              {/each}
            </div>
            <button class="btn primary big" disabled={keyboard.state === "connecting"} onclick={() => keyboard.connect()}>
              {keyboard.state === "connecting" ? "Connecting …" : "Connect"}
            </button>
          </div>
        </div>
      {:else if page === "overview"}
        <Overview go={(p) => (page = p)} />
      {:else if page === "keymap"}
        <Keymap />
      {:else if page === "behaviors"}
        <Behaviors />
      {:else if page === "macros"}
        <Macros />
      {:else if page === "combos"}
        <Upcoming
          title="Combos & layer rules"
          phase="Phase 4"
          points={[
            "see and edit combos: keys pressed together that do something else, with timing and the layers they work on",
            "record a combo by pressing its keys on the keyboard",
            "edit layer rules, like System turning on while Layer 1 and Layer 2 are held",
          ]}
        />
      {:else}
        <Upcoming
          title="Device"
          phase="Phase 5"
          points={[
            "name and clear Bluetooth profiles, choose where typing goes",
            "idle and deep-sleep times, debounce",
            "underglow and backlight: effect, colour, brightness, when they switch off",
            "mouse-key speeds",
            "export everything as ZMK files, snapshots, reset to the firmware's defaults",
          ]}
        />
      {/if}
    </div>
  </main>
</div>

<style>
  .app {
    height: 100%;
    display: flex;
  }
  main {
    flex: 1;
    min-width: 0;
    overflow-y: auto;
  }
  .content {
    max-width: 1120px;
    margin: 0 auto;
    padding: 24px 36px 28px;
    display: flex;
    flex-direction: column;
    gap: 20px;
  }
  .error {
    padding: 10px 14px;
    border-radius: 10px;
    background: color-mix(in srgb, var(--bad) 12%, transparent);
    color: var(--bad);
    white-space: pre-line;
    user-select: text;
  }
  .connect {
    min-height: calc(100vh - 140px);
    display: grid;
    place-items: center;
  }
  .connect-card {
    max-width: 420px;
    padding: 34px 32px 30px;
    display: flex;
    flex-direction: column;
    align-items: center;
    text-align: center;
    gap: 14px;
  }
  .logo {
    width: 56px;
    height: 56px;
    border-radius: 16px;
    background: var(--accent);
    color: var(--on-accent);
    display: grid;
    place-items: center;
  }
  .connect-card h1 {
    margin: 4px 0 0;
    font-family: var(--font-display);
    font-size: 22px;
    font-weight: 650;
  }
  .connect-card p {
    margin: 0;
    color: var(--muted);
  }
  .big {
    width: 100%;
    height: 44px;
  }
</style>
