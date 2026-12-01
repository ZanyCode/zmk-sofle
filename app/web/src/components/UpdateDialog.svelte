<script lang="ts">
  // The firmware update dialog (state in lib/firmwareUpdate.svelte.ts); mounted once in App.svelte.
  import { firmwareUpdate as u, shortCommit } from "../lib/firmwareUpdate.svelte";
  import { keyboard } from "../lib/keyboard.svelte";

  let dialog = $state<HTMLDialogElement>();
  let log = $state<HTMLPreElement>();

  $effect(() => {
    if (u.open && !dialog?.open) dialog?.showModal();
    if (!u.open && dialog?.open) dialog.close();
  });
  $effect(() => {
    void u.lines.length;
    queueMicrotask(() => log?.scrollTo({ top: log.scrollHeight }));
  });

  const elapsed = $derived(Math.max(0, Math.round((u.now - u.started) / 1000)));
  const when = (t: string | null | undefined) => (t ? new Date(t).toLocaleString() : "never: tick “Build first”");
  const halves: [typeof u.half, string][] = [["both", "Both halves"], ["left", "Left only"], ["right", "Right only"]];
</script>

<dialog bind:this={dialog} class="update" onclose={() => (u.open = false)} oncancel={(e) => { if (u.phase === "running") e.preventDefault(); }}>
  <h2>Update the firmware</h2>
  {#if u.phase === "setup"}
    {#if u.infoError}
      <p class="err">{u.infoError}</p>
      <div class="dactions"><button class="btn" onclick={() => (u.open = false)}>Close</button></div>
    {:else}
      <p>
        Builds the firmware from this checkout{u.info?.head ? ` (commit ${u.info.head})` : ""} and puts it on the keyboard: each half
        restarts into its bootloader and gets the new firmware, nobody needs to touch the keyboard. Takes 2–3 minutes; the
        settings saved on the keyboard stay.
      </p>
      <div class="opts">
        <label class="check"><input type="checkbox" bind:checked={u.build} /> Build first
          <span class="hint">{u.build ? "Needs Docker Desktop running." : `Uses the firmware files built ${when(u.half === "right" ? u.info?.right : u.info?.left)}.`}</span></label>
        <div class="seg" role="radiogroup" aria-label="Halves">
          {#each halves as [value, label] (value)}
            <button role="radio" aria-checked={u.half === value} class:on={u.half === value} onclick={() => (u.half = value)}>{label}</button>
          {/each}
        </div>
        <label class="check"><input type="checkbox" bind:checked={u.bluetooth} /> Left half over Bluetooth even when plugged in
          <span class="hint">USB is faster; the right half always goes over Bluetooth.</span></label>
      </div>
      {#if u.half !== "left"}<p class="hint">Unplug the right half's USB cable first: this computer cannot reach it there.</p>{/if}
      {#if u.half === "left"}<p class="hint">Enough for keymap changes; changes to the protocol or the split link need both halves.</p>{/if}
      {#if keyboard.info && u.info?.head && !u.behind}<p class="hint">The keyboard already runs this checkout's commit.</p>{/if}
      {#if keyboard.unsaved}<p class="warn">The keyboard has unsaved changes: the restart loses them. Save them first to keep them.</p>{/if}
      <div class="dactions">
        <button class="btn" onclick={() => (u.open = false)}>Cancel</button>
        <button class="btn primary" onclick={() => u.start()}>{keyboard.unsaved ? "Update anyway" : "Update"}</button>
      </div>
    {/if}
  {:else}
    <p class="status" class:ok={u.result?.ok} class:bad={u.result && !u.result.ok}>
      {#if u.phase === "running"}
        {u.step || "Starting"} … {elapsed} s
      {:else if u.result?.ok}
        Done{keyboard.info?.left ? `: left half ${shortCommit(keyboard.info.left.commit)}` : ", reconnecting …"}{keyboard.info?.right ? `, right half ${shortCommit(keyboard.info.right.commit)}` : ""}.
      {:else if u.result?.cancelled}
        Stopped. A half that was being updated waits in its update mode: run the update again.
      {:else}
        {u.result?.error ?? "Failed."} What to do: CLAUDE.md, “When an update fails”.
      {/if}
    </p>
    {#if u.logFile}<p class="hint">Log: <span class="mono">{u.logFile}</span></p>{/if}
    <pre bind:this={log} class="log">{u.lines.join("\n")}</pre>
    <div class="dactions">
      {#if u.phase === "running"}
        <button class="btn danger" onclick={() => u.cancel()}>Stop</button>
      {:else}
        <button class="btn primary" onclick={() => (u.open = false)}>Close</button>
      {/if}
    </div>
  {/if}
</dialog>

<style>
  dialog {
    width: min(680px, 92vw);
    border: 1px solid var(--border);
    border-radius: 16px;
    background: var(--surface);
    color: var(--text);
    padding: 22px 24px;
    box-shadow: var(--shadow);
  }
  dialog::backdrop {
    background: rgb(0 0 0 / 0.45);
  }
  h2 {
    margin: 0;
    font-size: 18px;
  }
  p {
    margin: 10px 0 0;
  }
  .hint {
    color: var(--muted);
    font-size: 13px;
  }
  .warn {
    color: var(--warn);
  }
  .err,
  .bad {
    color: var(--bad);
  }
  .ok {
    color: var(--ok);
  }
  .opts {
    display: flex;
    flex-direction: column;
    gap: 12px;
    margin-top: 16px;
    padding: 14px;
    border-radius: 12px;
    background: var(--surface-2);
    border: 1px solid var(--border);
  }
  .check {
    display: flex;
    flex-wrap: wrap;
    align-items: baseline;
    gap: 4px 8px;
  }
  .check .hint {
    flex-basis: 100%;
    padding-left: 24px;
  }
  .seg {
    display: inline-flex;
    align-self: flex-start;
    padding: 3px;
    border-radius: 10px;
    background: var(--surface-3);
  }
  .seg button {
    border: 0;
    background: transparent;
    color: var(--muted);
    font: inherit;
    font-size: 13px;
    padding: 5px 12px;
    border-radius: 8px;
    cursor: pointer;
  }
  .seg button.on {
    background: var(--surface);
    color: var(--text);
    box-shadow: 0 1px 2px rgb(15 23 42 / 0.12);
  }
  .status {
    font-weight: 500;
  }
  .log {
    margin: 12px 0 0;
    height: 280px;
    overflow: auto;
    padding: 10px 12px;
    border-radius: 10px;
    background: var(--surface-2);
    border: 1px solid var(--border);
    font-family: var(--mono);
    font-size: 12px;
    line-height: 1.45;
    white-space: pre-wrap;
    word-break: break-word;
  }
  .dactions {
    display: flex;
    justify-content: flex-end;
    gap: 8px;
    margin-top: 18px;
  }
</style>
