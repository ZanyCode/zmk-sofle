<script lang="ts">
  // Pages whose data the keyboard does not report yet: what they will do, and when.
  let { title, phase, points }: { title: string; phase: string; points: string[] } = $props();
</script>

<header>
  <div class="eyebrow">Coming in {phase}</div>
  <h1>{title}</h1>
</header>

<section class="card">
  <p>The keyboard does not report these settings to the app yet. Once it does, this page will let you:</p>
  <ul>
    {#each points as point (point)}
      <li>{point}</li>
    {/each}
  </ul>
  <p class="muted">Until then they are set in <span class="mono">config/</span> and need a firmware update.</p>
</section>

<style>
  h1 {
    margin: 4px 0 0;
    font-family: var(--font-display);
    font-size: 30px;
    font-weight: 650;
    letter-spacing: -0.015em;
  }
  p {
    margin: 0 0 10px;
  }
  ul {
    margin: 0 0 14px;
    padding-left: 20px;
    display: flex;
    flex-direction: column;
    gap: 6px;
  }
  .muted {
    color: var(--muted);
    margin: 0;
  }
  .card {
    max-width: 760px;
  }
</style>
