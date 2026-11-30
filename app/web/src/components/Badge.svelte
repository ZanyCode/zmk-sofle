<script lang="ts">
  let { tone = "neutral", text }: { tone?: "ok" | "warn" | "bad" | "neutral" | "accent"; text: string } = $props();
</script>

<span class="badge {tone}"><i></i>{text}</span>

<style>
  .badge {
    display: inline-flex;
    align-items: center;
    gap: 6px;
    padding: 3px 10px 3px 8px;
    border-radius: 999px;
    font-size: 12px;
    font-weight: 500;
    background: var(--surface-2);
    color: var(--muted);
    white-space: nowrap;
  }
  i {
    width: 7px;
    height: 7px;
    border-radius: 50%;
    background: currentColor;
  }
  .ok {
    color: var(--ok);
    background: color-mix(in srgb, var(--ok) 12%, transparent);
  }
  .warn {
    color: var(--warn);
    background: color-mix(in srgb, var(--warn) 14%, transparent);
  }
  .bad {
    color: var(--bad);
    background: color-mix(in srgb, var(--bad) 12%, transparent);
  }
  .accent {
    color: var(--accent);
    background: var(--accent-soft);
  }
</style>
