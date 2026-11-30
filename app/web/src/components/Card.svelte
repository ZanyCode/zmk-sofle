<script lang="ts">
  import type { Snippet } from "svelte";

  let { title, badge, children }: { title: string; badge?: Snippet; children: Snippet } = $props();
</script>

<section class="card">
  <header>
    <h2>{title}</h2>
    {@render badge?.()}
  </header>
  {@render children()}
</section>

<style>
  .card {
    background: var(--surface);
    border: 1px solid var(--border);
    border-radius: var(--radius);
    box-shadow: var(--shadow);
    padding: 20px;
    display: flex;
    flex-direction: column;
    gap: 18px;
    min-width: 0;
  }
  header {
    display: flex;
    align-items: center;
    justify-content: space-between;
    gap: 8px;
  }
  h2 {
    margin: 0;
    font-size: 15px;
    font-weight: 600;
  }
</style>
