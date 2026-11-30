<script lang="ts">
  // "Unsaved changes" bar with Discard / Save, and the editor's last error. Behaviors, macros and
  // the keymap share one save: the keyboard saves everything together.
  import { editor } from "../lib/editor.svelte";
  import { keyboard } from "../lib/keyboard.svelte";

  let dialog = $state<HTMLDialogElement>();
</script>

{#if keyboard.unsaved}
  <div class="bar unsaved" role="status">
    <span class="dot"></span>
    <span><strong>Unsaved changes.</strong> They work on the keyboard now; a restart undoes them until you save.</span>
    <span class="grow"></span>
    <button class="btn small" onclick={() => dialog?.showModal()} disabled={editor.busy}>Discard</button>
    <button class="btn small primary" onclick={() => editor.save()} disabled={editor.busy}>Save to keyboard</button>
  </div>
{/if}
{#if editor.error}
  <div class="bar error" role="alert">
    {editor.error}
    <span class="grow"></span>
    <button class="btn small" onclick={() => (editor.error = null)}>Dismiss</button>
  </div>
{/if}

<dialog bind:this={dialog}>
  <h2>Discard the unsaved changes?</h2>
  <p>The keyboard goes back to what it last saved: keymap, behaviors and macros. This cannot be undone.</p>
  <div class="actions">
    <button class="btn" onclick={() => dialog?.close()}>Cancel</button>
    <button class="btn primary danger-fill" onclick={() => { dialog?.close(); editor.discard(); }}>Discard</button>
  </div>
</dialog>

<style>
  .bar {
    display: flex;
    flex-wrap: wrap;
    align-items: center;
    gap: 10px 14px;
    padding: 10px 14px 10px 16px;
    border-radius: 12px;
    border: 1px solid var(--warn);
    background: var(--warn-soft);
    font-size: 13.5px;
    position: sticky;
    top: 8px;
    z-index: 5;
    backdrop-filter: blur(8px);
  }
  .error {
    border-color: var(--bad);
    background: color-mix(in srgb, var(--bad) 12%, transparent);
  }
  .dot {
    width: 8px;
    height: 8px;
    border-radius: 50%;
    background: var(--warn);
  }
  .grow {
    flex: 1;
  }
  dialog {
    max-width: 480px;
    border: 1px solid var(--border-strong);
    border-radius: 16px;
    background: var(--surface);
    color: var(--text);
    padding: 22px 24px;
  }
  dialog::backdrop {
    background: rgba(0, 0, 0, 0.45);
  }
  dialog h2 {
    margin: 0 0 8px;
    font-size: 18px;
  }
  .actions {
    display: flex;
    justify-content: flex-end;
    gap: 10px;
    margin-top: 18px;
  }
  .danger-fill {
    background: var(--bad);
    color: #fff;
  }
</style>
