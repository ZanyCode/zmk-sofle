<script lang="ts">
  import Badge from "./components/Badge.svelte";
  import Card from "./components/Card.svelte";
  import ConnectionBar from "./components/ConnectionBar.svelte";
  import Facts from "./components/Facts.svelte";
  import HalfCard from "./components/HalfCard.svelte";
  import { keyboard } from "./lib/keyboard.svelte";

  const info = $derived(keyboard.info);
  const status = $derived(keyboard.status);

  const output = $derived.by(() => {
    if (!status) return "–";
    switch (status.output) {
      case "OUTPUT_USB":
        return "USB";
      case "OUTPUT_BLE":
        return `Bluetooth, profile ${status.bleProfile + 1}${status.bleProfileConnected ? "" : " (no host)"}`;
      default:
        return "None";
    }
  });

  const serial = $derived(
    info?.serialNumber
      ? Array.from(atob(info.serialNumber), (c) => c.charCodeAt(0).toString(16).padStart(2, "0").toUpperCase()).join("")
      : "–",
  );

  const mismatch = $derived(!!info?.left?.commit && !!info?.right?.commit && info.left.commit !== info.right.commit);
</script>

<div class="shell">
  <header class="top">
    <div class="brand">
      <img src="./favicon.svg" alt="" width="26" height="26" />
      <span>Sofle Manager</span>
      {#if keyboard.isMock}<Badge tone="accent" text="Mock data" />{/if}
    </div>
    <ConnectionBar />
  </header>

  {#if keyboard.error}
    <div class="error" role="alert">{keyboard.error}</div>
  {/if}

  <main>
    {#if keyboard.state !== "connected"}
      <div class="empty">
        <div class="empty-card">
          <img src="./favicon.svg" alt="" width="56" height="56" />
          <h1>Connect your keyboard</h1>
          <p>
            Plug the left half in by USB, or use Bluetooth if this PC is paired with it. <strong>Auto</strong> tries
            USB first.
          </p>
          <button class="connect" disabled={keyboard.state === "connecting"} onclick={() => keyboard.connect()}>
            {keyboard.state === "connecting" ? "Connecting …" : "Connect"}
          </button>
        </div>
      </div>
    {:else}
      <div class="grid">
        <HalfCard title="Left half" role="Central" half={status?.left} firmware={info?.left} {mismatch} />
        <HalfCard title="Right half" role="Peripheral" half={status?.right} firmware={info?.right} {mismatch} />
        <Card title="Keyboard">
          <Facts
            rows={[
              { label: "Name", value: info?.name ?? "–" },
              { label: "Output", value: output },
              { label: "Power", value: status ? (status.usbPowered ? "USB cable" : "Battery") : "–" },
              { label: "ZMK", value: info?.left?.zmkVersion ?? "–" },
              { label: "Serial", value: serial, mono: true },
              { label: "Protocol", value: info ? `v${info.protocolVersion}` : "–" },
            ]}
          />
        </Card>
      </div>
    {/if}
  </main>
</div>

<style>
  .shell {
    height: 100%;
    display: flex;
    flex-direction: column;
  }
  .top {
    display: flex;
    align-items: center;
    justify-content: space-between;
    gap: 16px;
    padding: 14px 24px;
    border-bottom: 1px solid var(--border);
    background: color-mix(in srgb, var(--surface) 70%, transparent);
    backdrop-filter: blur(12px);
  }
  .brand {
    display: flex;
    align-items: center;
    gap: 10px;
    font-weight: 650;
    font-size: 15px;
  }
  .error {
    margin: 16px 24px 0;
    padding: 10px 14px;
    border-radius: 10px;
    background: color-mix(in srgb, var(--bad) 10%, transparent);
    color: var(--bad);
    white-space: pre-line;
    user-select: text;
  }
  main {
    flex: 1;
    padding: 24px;
    overflow: auto;
  }
  .grid {
    display: grid;
    grid-template-columns: repeat(auto-fill, minmax(300px, 1fr));
    gap: 16px;
    max-width: 1200px;
  }
  .empty {
    height: 100%;
    display: grid;
    place-items: center;
  }
  .empty-card {
    text-align: center;
    max-width: 380px;
  }
  .empty-card h1 {
    font-size: 22px;
    margin: 16px 0 6px;
    letter-spacing: -0.01em;
  }
  .empty-card p {
    color: var(--muted);
    margin: 0;
  }
  .connect {
    margin-top: 20px;
    border: 0;
    border-radius: 10px;
    padding: 9px 22px;
    background: var(--accent);
    color: white;
    font-weight: 550;
    cursor: pointer;
  }
  .connect:disabled {
    opacity: 0.6;
  }
</style>
