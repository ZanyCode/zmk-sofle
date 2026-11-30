<script lang="ts">
  // Label/value rows.
  let { rows }: { rows: { label: string; value: string; mono?: boolean; title?: string }[] } = $props();
</script>

<dl>
  {#each rows as row (row.label)}
    <dt>{row.label}</dt>
    <dd class:mono={row.mono} title={row.title}>{row.value}</dd>
  {/each}
</dl>

<style>
  dl {
    display: grid;
    grid-template-columns: auto 1fr;
    gap: 8px 16px;
    margin: 0;
  }
  dt {
    color: var(--muted);
  }
  dd {
    margin: 0;
    text-align: right;
    overflow: hidden;
    text-overflow: ellipsis;
    white-space: nowrap;
    user-select: text;
  }
</style>
