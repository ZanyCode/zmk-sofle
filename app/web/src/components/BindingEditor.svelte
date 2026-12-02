<script lang="ts" module>
  /** What the key picker sets: the editor tells the page which parameter a picked key goes to. */
  export interface PickTarget {
    title: string;
    value?: number;
    set: (usage: number) => void;
  }
</script>

<script lang="ts">
  // Edits one binding: what kind of thing the key does, then that kind's settings. Keys are
  // picked in the page's key picker (`picker`), which this editor points at the right parameter.
  import { editor } from "../lib/editor.svelte";
  import { keyboard } from "../lib/keyboard.svelte";
  import { CONSUMER, KEYBOARD, usage } from "../lib/keycodes";
  import { KINDS, accepts, behaviorsFor, defaultBinding, isLayerParam, kindOf, paramValues, type Kind } from "../lib/kinds";
  import { keyLegend, usageOf } from "../lib/legends";
  import type { BehaviorDetails, Binding, ParameterValue } from "../lib/types";

  let {
    binding,
    isBase,
    below,
    onchange,
    picker = $bindable(null),
  }: {
    binding: Binding;
    /** On the base layer "falls through" means "does nothing". */
    isBase: boolean;
    /** What the key does on the layers below, for a transparent key. */
    below?: string;
    onchange: (b: Binding) => void;
    picker?: PickTarget | null;
  } = $props();

  const all = $derived([...keyboard.behaviors.values()]);
  const behavior = $derived(keyboard.behaviors.get(binding.behaviorId));
  const kind = $derived(kindOf(behavior, binding));
  const options = $derived(behaviorsFor(kind, all));
  const layers = $derived(keyboard.keymap?.layers ?? []);

  /** The key this binding sends or taps, carried over when switching kinds. */
  const currentKey = $derived.by(() => {
    if (behavior?.type === "behavior-key-press") return binding.param1;
    if (behavior?.type === "behavior-hold-tap") return binding.param2;
    return usage(KEYBOARD, 0x04);
  });

  const set = (b: Partial<Binding>) => onchange({ ...binding, ...b });

  function switchKind(k: Kind) {
    if (k === kind) return;
    const firstLayer = layers.find((_, i) => i > 0)?.id ?? 0;
    const ctx = { key: usageOf(currentKey).page === CONSUMER ? usage(KEYBOARD, 0x04) : currentKey, layer: firstLayer };
    if (k === "key") return onchange({ behaviorId: editor.behavior("behavior-key-press", "kp")!.id, param1: ctx.key, param2: 0 });
    if (k === "media") return onchange({ behaviorId: editor.behavior("behavior-key-press", "kp")!.id, param1: usage(CONSUMER, 0xe2), param2: 0 });
    const list = behaviorsFor(k, all);
    const prefer: Record<string, string> = { holdtap: "mt", layer: "mo", special: "none" };
    const pick = list.find((b) => b.label === prefer[k]) ?? list[0];
    if (pick) onchange(defaultBinding(pick, ctx));
  }

  function switchBehavior(b: BehaviorDetails) {
    if (b.id === binding.behaviorId) return;
    const firstLayer = layers.find((_, i) => i > 0)?.id ?? 0;
    // Keep the tap key and, between two of the same shape, the hold too.
    const next = defaultBinding(b, { key: currentKey, layer: isLayerParam(b) && behavior && isLayerParam(behavior) ? binding.param1 : firstLayer });
    if (behavior?.type === "behavior-hold-tap" && b.type === "behavior-hold-tap" && isLayerParam(b) === isLayerParam(behavior)) {
      next.param1 = binding.param1;
    }
    onchange(next);
  }

  // ---- Modifiers on a key (ZMK's LC(), LS() ... wrap the key value) ----
  const MODS: [number, string][] = [[0x01, "Ctrl"], [0x02, "Shift"], [0x04, "Alt"], [0x40, "AltGr"], [0x08, "Win"]];
  const toggleMod = (bit: number) => set({ param1: (binding.param1 ^ (bit << 24)) >>> 0 });

  // ---- Hold-tap: which parameter the picker sets ----
  let holdTarget = $state<"tap" | "hold">("tap");
  const HOLD_MODS: [number, string][] = [[0xe0, "Ctrl"], [0xe1, "Shift"], [0xe2, "Alt"], [0xe6, "AltGr"], [0xe3, "Win"]];
  const sharedWith = $derived.by(() => {
    if (behavior?.type !== "behavior-hold-tap") return 0;
    let n = 0;
    for (const l of layers) for (const b of l.bindings) if (b.behaviorId === behavior.id) n++;
    return n - 1;
  });

  // ---- Generic parameters (device behaviors, sticky keys, macros with parameters) ----
  const p1Values = $derived(behavior ? paramValues(behavior, "param1") : []);
  const p2Values = $derived(behavior ? paramValues(behavior, "param2", binding.param1) : []);

  const constants = (values: ParameterValue[]) => values.filter((v) => v.constant !== undefined && v.constant !== null);
  const rangeOf = (values: ParameterValue[]) => values.find((v) => v.range)?.range;
  const wantsKey = (values: ParameterValue[]) => values.some((v) => v.hidUsage);
  const wantsLayer = (values: ParameterValue[]) => values.some((v) => v.layerId);

  function setParam1(v: number) {
    const p2 = behavior ? paramValues(behavior, "param2", v) : [];
    const keep = p2.some((x) => accepts(x, binding.param2));
    const c = constants(p2)[0];
    set({ param1: v, param2: keep ? binding.param2 : c?.constant ?? rangeOf(p2)?.min ?? 0 });
  }

  // Point the page's key picker at the parameter that takes a key.
  $effect(() => {
    const b = binding;
    if (kind === "key" || kind === "media") {
      picker = { title: kind === "media" ? "Pick a media key" : "Pick a key", value: b.param1, set: (u) => set({ param1: ((b.param1 & 0xff000000) | u) >>> 0 }) };
    } else if (kind === "holdtap") {
      const layerHold = behavior ? isLayerParam(behavior) : false;
      if (holdTarget === "hold" && !layerHold) picker = { title: "Pick the hold key", value: b.param1, set: (u) => set({ param1: u }) };
      else picker = { title: "Pick the tap key", value: b.param2, set: (u) => set({ param2: u }) };
    } else if (wantsKey(p1Values)) {
      picker = { title: "Pick the key", value: b.param1, set: (u) => set({ param1: u }) };
    } else if (wantsKey(p2Values)) {
      picker = { title: "Pick the key", value: b.param2, set: (u) => set({ param2: u }) };
    } else {
      picker = null;
    }
  });

  const keyText = (v: number) => keyLegend(v, keyboard.chars).main;
  const LAYER_MODES: [string, string][] = [
    ["behavior-momentary-layer", "While held"],
    ["behavior-toggle-layer", "Toggle"],
    ["behavior-sticky-key", "One-shot"],
    ["behavior-to-layer", "Switch to"],
  ];
  const DESCRIBE: Record<string, string> = {
    "behavior-none": "Does nothing, also on the layers below.",
    "behavior-transparent": "Does what the key does on the layer below.",
    "behavior-caps-word": "Capitals until the next non-letter.",
    "behavior-key-repeat": "Sends the last key again.",
    "behavior-sticky-key": "Holds the key for the next key press.",
    "behavior-key-toggle": "Presses the key until it is pressed again.",
    "behavior-battery-text": "Types the battery voltage of both halves (L:3.92V R:3.87V).",
  };
</script>

<div class="editor">
  <div>
    <div class="label">What the key does</div>
    <div class="kinds" role="radiogroup" aria-label="Behavior">
      {#each KINDS as k (k.kind)}
        {@const count = k.kind === "key" || k.kind === "media" ? 1 : behaviorsFor(k.kind, all).length}
        <button
          role="radio"
          aria-checked={kind === k.kind}
          disabled={count === 0 || editor.busy}
          title={count === 0 ? "None defined yet (Phase 3 adds creating them)" : undefined}
          onclick={() => switchKind(k.kind)}>{k.label}</button
        >
      {/each}
    </div>
  </div>

  {#if kind === "key" || kind === "media"}
    <div class="row">
      <span class="muted">Sends</span>
      <strong>{keyText(binding.param1)}</strong>
    </div>
    {#if kind === "key"}
      <div class="chips">
        <span class="muted">Add held modifiers:</span>
        {#each MODS as [bit, name] (bit)}
          <button class="chip" aria-pressed={((binding.param1 >>> 24) & bit) !== 0} onclick={() => toggleMod(bit)}>{name}</button>
        {/each}
      </div>
    {/if}
  {:else if kind === "holdtap" && behavior}
    {@const layerHold = isLayerParam(behavior)}
    <div class="pair">
      <button class="slot" aria-pressed={holdTarget === "tap"} onclick={() => (holdTarget = "tap")}>
        <span class="muted">Tap</span><strong>{keyText(binding.param2)}</strong>
      </button>
      {#if layerHold}
        <label class="slot static">
          <span class="muted">Hold for layer</span>
          <select class="field" value={binding.param1} onchange={(e) => set({ param1: Number(e.currentTarget.value) })}>
            {#each layers as l (l.id)}<option value={l.id}>{keyboard.layerName(l.id)}</option>{/each}
          </select>
        </label>
      {:else}
        <button class="slot" aria-pressed={holdTarget === "hold"} onclick={() => (holdTarget = "hold")}>
          <span class="muted">Hold</span><strong class="v">{keyText(binding.param1)}</strong>
        </button>
      {/if}
    </div>
    {#if !layerHold}
      <div class="chips">
        <span class="muted">Hold for:</span>
        {#each HOLD_MODS as [id, name] (id)}
          <button class="chip" aria-pressed={binding.param1 === usage(KEYBOARD, id)} onclick={() => set({ param1: usage(KEYBOARD, id) })}>{name}</button>
        {/each}
        <span class="muted">or pick any key with "Hold" selected.</span>
      </div>
    {/if}
    <label class="col">
      <span class="label">Timing profile</span>
      <select class="field" value={behavior.id} onchange={(e) => switchBehavior(keyboard.behaviors.get(Number(e.currentTarget.value))!)}>
        {#each options as b (b.id)}
          <option value={b.id}>&{b.label}{(b.name || b.displayName) !== b.label ? ` · ${b.name || b.displayName}` : ""}{isLayerParam(b) ? " (hold: layer)" : ""}</option>
        {/each}
      </select>
    </label>
    <div class="hint">
      {sharedWith > 0 ? `Shared with ${sharedWith} other key${sharedWith === 1 ? "" : "s"}.` : "Used by no other key."} Editing timing comes with Phase 3.
    </div>
  {:else if kind === "layer" && behavior}
    <div class="segmented modes" role="radiogroup" aria-label="Layer mode">
      {#each LAYER_MODES as [type, label] (type)}
        {@const b = options.find((o) => o.type === type)}
        <button role="radio" aria-checked={behavior.type === type} disabled={!b} onclick={() => b && switchBehavior(b)}>{label}</button>
      {/each}
    </div>
    <div class="chips">
      <span class="muted">Layer:</span>
      {#each layers as l (l.id)}
        <button class="chip" aria-checked={binding.param1 === l.id} role="radio" onclick={() => set({ param1: l.id })}>{keyboard.layerName(l.id)}</button>
      {/each}
    </div>
  {:else if kind === "macro" || kind === "morph" || kind === "dance" || kind === "device" || kind === "special"}
    <div class="list" role="radiogroup" aria-label="Which one">
      {#each options as b (b.id)}
        <button role="radio" class="item" aria-checked={b.id === binding.behaviorId} onclick={() => switchBehavior(b)}>
          <span class="name">{b.type === "behavior-transparent" && isBase ? "Nothing (base layer)" : b.name || b.displayName}</span>
          <span class="mono muted">&{b.label}</span>
          {#if DESCRIBE[b.type]}<span class="desc">{DESCRIBE[b.type]}</span>{/if}
        </button>
      {/each}
    </div>
    {#if constants(p1Values).length}
      <label class="col">
        <span class="label">Action</span>
        <select class="field" value={binding.param1} onchange={(e) => setParam1(Number(e.currentTarget.value))}>
          {#each constants(p1Values) as v (v.constant)}<option value={v.constant}>{v.name}</option>{/each}
        </select>
      </label>
    {/if}
    {#if wantsLayer(p1Values)}
      <label class="col">
        <span class="label">Layer</span>
        <select class="field" value={binding.param1} onchange={(e) => set({ param1: Number(e.currentTarget.value) })}>
          {#each layers as l (l.id)}<option value={l.id}>{keyboard.layerName(l.id)}</option>{/each}
        </select>
      </label>
    {/if}
    {#if wantsKey(p1Values) || wantsKey(p2Values)}
      <div class="row"><span class="muted">Key</span><strong>{keyText(wantsKey(p1Values) ? binding.param1 : binding.param2)}</strong></div>
    {/if}
    {#if rangeOf(p2Values)}
      {@const r = rangeOf(p2Values)!}
      <label class="col">
        <span class="label">{p2Values.find((v) => v.range)?.name ?? "Value"} ({r.min}–{r.max})</span>
        <input class="field" type="number" min={r.min} max={r.max} value={binding.param2}
          onchange={(e) => set({ param2: Math.min(r.max, Math.max(r.min, Number(e.currentTarget.value))) })} />
      </label>
    {:else if constants(p2Values).length}
      <label class="col">
        <span class="label">Option</span>
        <select class="field" value={binding.param2} onchange={(e) => set({ param2: Number(e.currentTarget.value) })}>
          {#each constants(p2Values) as v (v.constant)}<option value={v.constant}>{v.name}</option>{/each}
        </select>
      </label>
    {/if}
    {#if behavior?.type === "behavior-transparent" && !isBase && below}
      <div class="trans">Nothing set on this layer: the key does what it does on the layer below ({below}).</div>
    {/if}
    {#if kind === "macro" || kind === "morph" || kind === "dance"}
      <div class="hint">Creating and editing {kind === "morph" ? "shift variants" : kind === "dance" ? "tap dances" : "macros"} comes with Phase 3; these are the ones in the firmware.</div>
    {/if}
  {/if}
</div>

<style>
  .editor {
    display: flex;
    flex-direction: column;
    gap: 14px;
  }
  .label {
    font-size: 12px;
    font-weight: 600;
    color: var(--muted);
    margin-bottom: 8px;
  }
  .col .label {
    margin: 0;
  }
  .muted {
    color: var(--muted);
    font-size: 13px;
  }
  .kinds {
    display: grid;
    grid-template-columns: repeat(3, minmax(0, 1fr));
    gap: 6px;
  }
  .kinds button {
    height: 38px;
    border-radius: 9px;
    border: 1px solid var(--border-strong);
    background: transparent;
    font-size: 13px;
  }
  .kinds button[aria-checked="true"] {
    border-color: var(--accent);
    background: var(--accent-soft);
    color: var(--accent-text);
    font-weight: 650;
  }
  .kinds button:disabled {
    opacity: 0.4;
  }
  .row,
  .slot {
    display: flex;
    align-items: center;
    justify-content: space-between;
    gap: 10px;
    padding: 12px 14px;
    border-radius: 12px;
    border: 1px solid var(--border);
    background: var(--surface-2);
  }
  .row strong {
    font-size: 15px;
  }
  .pair {
    display: grid;
    grid-template-columns: repeat(2, minmax(0, 1fr));
    gap: 10px;
  }
  .slot {
    flex-direction: column;
    align-items: flex-start;
    gap: 2px;
    text-align: left;
  }
  .slot strong {
    font-size: 17px;
  }
  .slot[aria-pressed="true"] {
    border-color: var(--accent);
    box-shadow: 0 0 0 1px var(--accent);
  }
  .slot.static .field {
    width: 100%;
    margin-top: 4px;
  }
  .v {
    color: var(--violet);
  }
  .chips {
    display: flex;
    flex-wrap: wrap;
    align-items: center;
    gap: 6px;
  }
  .col {
    display: flex;
    flex-direction: column;
    gap: 6px;
  }
  .modes {
    display: grid;
    grid-template-columns: repeat(4, minmax(0, 1fr));
  }
  .list {
    display: flex;
    flex-direction: column;
    gap: 4px;
    max-height: 260px;
    overflow-y: auto;
  }
  .item {
    display: grid;
    grid-template-columns: 1fr auto;
    gap: 0 10px;
    padding: 9px 12px;
    border-radius: 10px;
    border: 1px solid var(--border);
    background: transparent;
    text-align: left;
  }
  .item[aria-checked="true"] {
    border-color: var(--accent);
    background: var(--accent-soft);
  }
  .name {
    font-weight: 600;
  }
  .desc {
    grid-column: 1 / -1;
    font-size: 12.5px;
    color: var(--muted);
  }
  .trans {
    padding: 12px 14px;
    border-radius: 12px;
    border: 1px dashed var(--border-strong);
    font-size: 13px;
    color: var(--muted);
  }
</style>
