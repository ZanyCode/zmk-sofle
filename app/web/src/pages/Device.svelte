<script lang="ts">
  // Device settings: Bluetooth profiles and output, power, typing, lighting, firmware. The .conf
  // options (power, typing, lighting limits) work on both halves at once and are kept by Save like
  // the keymap; lighting state and profiles are kept at once, as with the keys that change them.
  import SaveBar from "../components/SaveBar.svelte";
  import { editor } from "../lib/editor.svelte";
  import { exportConf } from "../lib/exportConf";
  import { firmwareUpdate } from "../lib/firmwareUpdate.svelte";
  import { host } from "../lib/host";
  import { keyboard } from "../lib/keyboard.svelte";
  import type { Backlight, ProfilesResponse, Settings, SettingsResult, Underglow } from "../lib/types";

  const s = $derived(keyboard.settings);
  const cur = $derived(s?.current);
  const def = $derived(s?.defaults);
  const features = $derived(s?.features);

  // ---- Settings (undoable, saved with the keymap) ----

  function set<K extends keyof Settings>(key: K, value: Settings[K], label: string) {
    if (!cur) return;
    editor.setSettings({ ...cur, [key]: value }, label);
  }
  const isDefault = (key: keyof Settings) => !cur || !def || cur[key] === def[key];

  const rightState = $derived.by(() => {
    if (!s || !features?.split) return null;
    if (!keyboard.status?.right?.connected) return { tone: "muted", text: "Right half not connected: it gets these settings when it connects." };
    if (!s.right) return { tone: "warn", text: "The right half's firmware is older: update it to use these settings there too." };
    return JSON.stringify(s.right) === JSON.stringify(s.current)
      ? { tone: "ok", text: "Both halves use these settings." }
      : { tone: "muted", text: "Sending to the right half …" };
  });
  // The right half reports back over the split link: re-read shortly after a change.
  let rightTimer: ReturnType<typeof setTimeout> | undefined;
  $effect(() => {
    if (rightState?.text.startsWith("Sending")) {
      clearTimeout(rightTimer);
      rightTimer = setTimeout(() => keyboard.loadSettings(), 400);
    }
  });

  // Choices for the selects; the current value is added when it is not one of them.
  const duration = (sec: number) =>
    sec === 0 ? "Never" : sec < 60 ? `${sec} s` : sec < 3600 ? `${+(sec / 60).toFixed(1)} min` : `${+(sec / 3600).toFixed(1)} h`;
  const withCurrent = (list: number[], v: number | undefined) => (v === undefined || list.includes(v) ? list : [...list, v].sort((a, b) => a - b));
  const IDLE = [0, 30, 60, 120, 300, 600, 900, 1800];
  const SLEEP = [15, 30, 60, 120, 240, 480];
  const BATTERY = [30, 60, 120, 300, 600];
  const BAR = [0, 2000, 3000, 5000, 10000];

  // ---- Lighting (kept at once) ----

  const EFFECTS = ["Solid", "Breathe", "Spectrum", "Swirl"];
  let lightError = $state<string | null>(null);
  const explain = (r: SettingsResult | undefined) =>
    r === "SET_ERR_INVALID" ? "The keyboard refused a value out of range." : r === "SET_ERR_NOT_SUPPORTED" ? "The firmware has no such lighting." : `The keyboard refused it (${r ?? "no answer"}).`;

  async function underglow(patch: Partial<Underglow>) {
    if (!s?.underglow) return;
    const next = { ...s.underglow, ...patch };
    keyboard.settings = { ...s, underglow: next };
    const r = (await keyboard.rpc({ settings: { setUnderglow: next } })).settings?.setUnderglow;
    lightError = r === "SET_OK" ? null : explain(r);
  }
  async function backlight(patch: Partial<Backlight>) {
    if (!s?.backlight) return;
    const next = { ...s.backlight, ...patch };
    keyboard.settings = { ...s, backlight: next };
    const r = (await keyboard.rpc({ settings: { setBacklight: next } })).settings?.setBacklight;
    lightError = r === "SET_OK" ? null : explain(r);
  }
  /** What the strip shows: the brightness maps onto the allowed range. */
  const swatch = $derived.by(() => {
    const u = s?.underglow;
    if (!u || !cur) return "transparent";
    if (!u.on) return "var(--surface-3)";
    const b = cur.underglowBrightnessMin + ((cur.underglowBrightnessMax - cur.underglowBrightnessMin) * u.brightness) / 100;
    return `hsl(${u.hue} ${u.saturation}% ${Math.max(8, b / 2)}%)`;
  });

  // ---- Bluetooth profiles (kept at once) ----

  let profiles = $state<ProfilesResponse | null>(null);
  let profileError = $state<string | null>(null);
  async function loadProfiles() {
    try {
      profiles = (await keyboard.rpc({ settings: { getProfiles: true } })).settings?.getProfiles ?? null;
    } catch {
      profiles = null;
    }
  }
  $effect(() => {
    if (keyboard.state === "connected" && s) loadProfiles();
  });
  async function profileCall(request: Parameters<typeof keyboard.rpc>[0]["settings"], what: keyof NonNullable<ProfilesResponse> | string) {
    const r = (await keyboard.rpc({ settings: request })).settings;
    const result = r && (Object.values(r)[0] as SettingsResult | undefined);
    profileError = result === "SET_OK" ? null : `${what}: ${explain(result)}`;
    await loadProfiles();
  }
  const profileState = (p: ProfilesResponse["profiles"][number]) =>
    !p.paired ? "Free: choose it here, then pair from the computer" : p.connected ? "Connected" : "Paired · not connected";

  let renaming = $state<number | null>(null);
  let renameValue = $state("");

  // ---- Dialogs: forget a profile, reset, export ----

  let dialog = $state<HTMLDialogElement>();
  type Ask = { title: string; text: string; action: string; danger?: boolean; run: () => Promise<void> };
  let ask = $state<Ask | null>(null);
  let exporting = $state<{ path: string; text: string; changed: string[]; warnings: string[]; written?: string; error?: string } | null>(null);
  function confirm(a: Ask) {
    exporting = null;
    ask = a;
    dialog?.showModal();
  }

  async function startExport() {
    if (!s) return;
    ask = null;
    try {
      const file = await host.call<{ path: string; text: string }>("readConfFile");
      const crlf = file.text.includes("\r\n");
      const result = exportConf(file.text.replace(/\r\n/g, "\n"), s.current, s.defaults, s.features);
      exporting = { path: file.path, text: crlf ? result.text.replace(/\n/g, "\r\n") : result.text, changed: result.changed, warnings: result.warnings };
    } catch (e) {
      exporting = { path: "", text: "", changed: [], warnings: [], error: (e as Error).message };
    }
    dialog?.showModal();
  }
  async function writeExport() {
    if (!exporting) return;
    try {
      exporting.written = (await host.call<{ path: string }>("writeConfFile", { text: exporting.text })).path;
    } catch (e) {
      exporting.error = (e as Error).message;
    }
  }
</script>

<header class="head">
  <div>
    <div class="eyebrow">{keyboard.info?.name ?? "Keyboard"}</div>
    <h1>Device</h1>
  </div>
  <nav aria-label="Sections" class="sections">
    <a href="#bt">Bluetooth</a>
    <a href="#power">Power</a>
    <a href="#typing">Typing</a>
    <a href="#light">Lighting</a>
    <a href="#fw">Firmware</a>
  </nav>
</header>

<SaveBar />

{#if !s || !cur || !def || !features}
  <div class="card empty">
    {keyboard.loadingKeymap ? "Reading from the keyboard …" : "The keyboard reports no device settings. Its firmware may be older than the app: update it to change these settings without a firmware build."}
    {#if !keyboard.loadingKeymap && !keyboard.isMock}
      <div><button class="btn small" onclick={() => firmwareUpdate.show()}>Update firmware …</button></div>
    {/if}
  </div>
{:else}
  {#if rightState}
    <div class="halves {rightState.tone}" role="status"><span class="dot"></span>{rightState.text}</div>
  {/if}

  <div class="cols">
    <div class="col">
      <section id="bt" class="card" aria-labelledby="bt-title">
        <h2 id="bt-title">Bluetooth</h2>
        <p class="hint">Changes here work at once and are kept without saving.</p>
        {#if profiles}
          {#each profiles.profiles as p (p.index)}
            <div class="profile">
              <span class="badge" class:on={p.index === profiles.active} class:empty={!p.paired}>{p.index + 1}</span>
              <span class="pname">
                {#if renaming === p.index}
                  <input class="field" maxlength="14" bind:value={renameValue} aria-label="Profile name"
                    onkeydown={(e) => { if (e.key === "Enter") e.currentTarget.blur(); if (e.key === "Escape") renaming = null; }}
                    onblur={() => { if (renaming === p.index) { renaming = null; profileCall({ renameProfile: { index: p.index, name: renameValue.trim() } }, "Rename"); } }} />
                {:else}
                  <strong>{p.name || (p.paired ? `Profile ${p.index + 1}` : "Empty")}{p.index === profiles.active ? " · in use" : ""}</strong>
                  <span class="hint">{profileState(p)}{p.paired ? ` · ${p.address}` : ""}</span>
                {/if}
              </span>
              <span class="actions">
                {#if p.index !== profiles.active}
                  <button class="btn small" onclick={() => profileCall({ selectProfile: p.index }, "Switch")}>Use</button>
                {/if}
                {#if p.paired}
                  <button class="btn small" onclick={() => { renaming = p.index; renameValue = p.name; }}>Rename</button>
                  <button class="btn small danger" onclick={() => confirm({
                    title: `Forget profile ${p.index + 1}?`,
                    text: `The keyboard unpairs ${p.name || "this computer"} (${p.address}). To use it again, remove the keyboard in that computer's Bluetooth settings and pair it anew.${p.connected ? " If the app is connected over this profile, the connection ends." : ""}`,
                    action: "Forget", danger: true,
                    run: () => profileCall({ clearProfile: p.index }, "Forget"),
                  })}>Forget</button>
                {/if}
              </span>
            </div>
          {/each}
          <div class="row top">
            <span><span class="rl">Typing goes to</span><span class="hint">When both USB and Bluetooth are connected</span></span>
            <div class="segmented" role="radiogroup" aria-label="Typing goes to">
              <button role="radio" aria-checked={profiles.output === "OUTPUT_USB"} onclick={() => profileCall({ selectOutput: "OUTPUT_USB" }, "Output")}>USB</button>
              <button role="radio" aria-checked={profiles.output === "OUTPUT_BLE"} onclick={() => profileCall({ selectOutput: "OUTPUT_BLE" }, "Output")}>Bluetooth</button>
            </div>
          </div>
          {#if profileError}<div class="banner" role="alert">{profileError}</div>{/if}
        {:else}
          <p class="hint">Reading the profiles …</p>
        {/if}
      </section>

      <section id="power" class="card" aria-labelledby="power-title">
        <h2 id="power-title">Power</h2>
        <label class="row">
          <span><span class="rl">Idle after</span><span class="hint">Lights go off as set below{features.underglow && cur.batteryBarMs ? "; the battery bar shows when you type again" : ""}</span></span>
          <span class="ctl">
            <select class="field" value={cur.idleSeconds} disabled={editor.busy} onchange={(e) => set("idleSeconds", +e.currentTarget.value, "Change idle time")}>
              {#each withCurrent(IDLE, cur.idleSeconds) as v (v)}<option value={v}>{duration(v)}{v === def.idleSeconds ? " (default)" : ""}</option>{/each}
            </select>
          </span>
        </label>
        {#if features.sleep}
          <div class="row top">
            <span><span class="rl">Deep sleep</span><span class="hint">Both halves switch off on battery; a key press wakes them</span></span>
            <span class="ctl">
              {#if cur.sleepMinutes}
                <select class="field" aria-label="Deep sleep after" value={cur.sleepMinutes} disabled={editor.busy} onchange={(e) => set("sleepMinutes", +e.currentTarget.value, "Change sleep time")}>
                  {#each withCurrent(SLEEP, cur.sleepMinutes) as v (v)}<option value={v}>{duration(v * 60)}{v === def.sleepMinutes ? " (default)" : ""}</option>{/each}
                </select>
              {/if}
              <button class="switch" role="switch" aria-label="Deep sleep" aria-checked={cur.sleepMinutes > 0} disabled={editor.busy}
                onclick={() => set("sleepMinutes", cur.sleepMinutes ? 0 : def.sleepMinutes || 60, cur.sleepMinutes ? "Turn off deep sleep" : "Turn on deep sleep")}><span></span></button>
            </span>
          </div>
        {/if}
        {#if features.battery}
          <label class="row top">
            <span><span class="rl">Battery reading</span><span class="hint">How often each half measures its charge</span></span>
            <select class="field" value={cur.batteryIntervalSeconds} disabled={editor.busy} onchange={(e) => set("batteryIntervalSeconds", +e.currentTarget.value, "Change battery interval")}>
              {#each withCurrent(BATTERY, cur.batteryIntervalSeconds) as v (v)}<option value={v}>every {duration(v)}{v === def.batteryIntervalSeconds ? " (default)" : ""}</option>{/each}
            </select>
          </label>
        {/if}
      </section>

      <section id="typing" class="card" aria-labelledby="typing-title">
        <h2 id="typing-title">Typing</h2>
        <div class="grid2">
          {#each [["debouncePressMs", "Ignore bounce on press"], ["debounceReleaseMs", "Ignore bounce on release"]] as [key, label] (key)}
            {@const k = key as "debouncePressMs" | "debounceReleaseMs"}
            <label class="slider">
              <span class="sl"><span class="muted">{label}</span><span class="val">{cur[k]} ms{isDefault(k) ? "" : ` · default ${def[k]}`}</span></span>
              <input type="range" min="0" max={Math.max(30, cur[k])} value={cur[k]} disabled={editor.busy}
                onchange={(e) => set(k, +e.currentTarget.value, "Change debounce")} />
            </label>
          {/each}
        </div>
        <p class="hint">Raise these if a key sometimes types twice; lower them for a quicker response. Both halves use them at once.</p>
      </section>
    </div>

    <div class="col">
      <section id="light" class="card" aria-labelledby="light-title">
        {#if features.underglow && s.underglow}
          {@const u = s.underglow}
          <div class="titlerow">
            <h2 id="light-title">Underglow</h2>
            <span class="swatch" style:background={swatch} aria-hidden="true"></span>
            <span class="grow"></span>
            <button class="switch" role="switch" aria-label="Underglow on" aria-checked={u.on} onclick={() => underglow({ on: !u.on })}><span></span></button>
          </div>
          <p class="hint">Colour and effect are kept at once, like the lighting keys; the limits below are saved with Save.</p>
          <div class="segmented wide" role="radiogroup" aria-label="Effect">
            {#each EFFECTS.slice(0, features.underglowEffects || EFFECTS.length) as label, i (label)}
              <button role="radio" aria-checked={u.effect === i} onclick={() => underglow({ effect: i })}>{label}</button>
            {/each}
          </div>
          <label class="slider">
            <span class="sl"><span class="muted">Colour</span><span class="val">{u.hue}°</span></span>
            <input type="range" class="hue" min="0" max="359" value={u.hue} onchange={(e) => underglow({ hue: +e.currentTarget.value })} />
          </label>
          <div class="grid2">
            <label class="slider">
              <span class="sl"><span class="muted">Saturation</span><span class="val">{u.saturation}%</span></span>
              <input type="range" min="0" max="100" value={u.saturation} onchange={(e) => underglow({ saturation: +e.currentTarget.value })} />
            </label>
            <label class="slider">
              <span class="sl"><span class="muted">Brightness</span><span class="val">{u.brightness}%</span></span>
              <input type="range" min="0" max="100" value={u.brightness} onchange={(e) => underglow({ brightness: +e.currentTarget.value })} />
            </label>
            {#if u.effect > 0}
              <label class="slider">
                <span class="sl"><span class="muted">Speed</span><span class="val">{u.speed} of 5</span></span>
                <input type="range" min="1" max="5" value={u.speed} onchange={(e) => underglow({ speed: +e.currentTarget.value })} />
              </label>
            {/if}
          </div>

          <h3>Limits and automatic off</h3>
          <div class="grid2">
            <label class="slider">
              <span class="sl"><span class="muted">Brightest allowed</span><span class="val">{cur.underglowBrightnessMax}%{isDefault("underglowBrightnessMax") ? "" : ` · default ${def.underglowBrightnessMax}`}</span></span>
              <input type="range" min={Math.max(1, cur.underglowBrightnessMin)} max="100" value={cur.underglowBrightnessMax} disabled={editor.busy}
                onchange={(e) => set("underglowBrightnessMax", +e.currentTarget.value, "Change brightest underglow")} />
            </label>
            <label class="slider">
              <span class="sl"><span class="muted">Dimmest allowed</span><span class="val">{cur.underglowBrightnessMin}%{isDefault("underglowBrightnessMin") ? "" : ` · default ${def.underglowBrightnessMin}`}</span></span>
              <input type="range" min="0" max={cur.underglowBrightnessMax} value={cur.underglowBrightnessMin} disabled={editor.busy}
                onchange={(e) => set("underglowBrightnessMin", +e.currentTarget.value, "Change dimmest underglow")} />
            </label>
          </div>
          <div class="toggles">
            <div class="trow"><span>Off while idle</span>
              <button class="switch" role="switch" aria-label="Underglow off while idle" aria-checked={cur.underglowOffIdle} disabled={editor.busy}
                onclick={() => set("underglowOffIdle", !cur.underglowOffIdle, "Change underglow idle")}><span></span></button></div>
            <div class="trow"><span>Off on battery <span class="hint">(no USB power)</span></span>
              <button class="switch" role="switch" aria-label="Underglow off on battery" aria-checked={cur.underglowOffBattery} disabled={editor.busy}
                onclick={() => set("underglowOffBattery", !cur.underglowOffBattery, "Change underglow on battery")}><span></span></button></div>
            <label class="trow"><span>Battery bar after start and idle</span>
              <select class="field" value={cur.batteryBarMs} disabled={editor.busy} onchange={(e) => set("batteryBarMs", +e.currentTarget.value, "Change battery bar")}>
                {#each withCurrent(BAR, cur.batteryBarMs) as v (v)}<option value={v}>{v ? `${v / 1000} s` : "Off"}{v === def.batteryBarMs ? " (default)" : ""}</option>{/each}
              </select></label>
          </div>
          <details class="steps">
            <summary>What one press of a lighting key changes</summary>
            <div class="grid3">
              {#each [["underglowHueStep", "Colour", "°", 180], ["underglowSaturationStep", "Saturation", "%", 100], ["underglowBrightnessStep", "Brightness", "%", 100]] as [key, label, unit, max] (key)}
                {@const k = key as "underglowHueStep" | "underglowSaturationStep" | "underglowBrightnessStep"}
                <label class="cfg-field"><span class="cfg-label">{label} ({unit})</span>
                  <input class="cfg-number" type="number" min="1" max={max} value={cur[k]} disabled={editor.busy}
                    onchange={(e) => { const v = Math.round(+e.currentTarget.value); if (v >= 1 && v <= +max) set(k, v, "Change lighting key step"); else e.currentTarget.value = String(cur[k]); }} /></label>
              {/each}
            </div>
          </details>
        {:else}
          <h2 id="light-title">Underglow</h2>
          <p class="hint">This firmware has no underglow.</p>
        {/if}

        {#if features.backlight && s.backlight}
          {@const b = s.backlight}
          <div class="titlerow sep">
            <h2>Backlight</h2>
            <span class="grow"></span>
            <button class="switch" role="switch" aria-label="Backlight on" aria-checked={b.on} onclick={() => backlight({ on: !b.on })}><span></span></button>
          </div>
          <label class="slider">
            <span class="sl"><span class="muted">Brightness</span><span class="val">{b.brightness}%</span></span>
            <input type="range" min="0" max="100" value={b.brightness} onchange={(e) => backlight({ brightness: +e.currentTarget.value })} />
          </label>
          <div class="toggles">
            <div class="trow"><span>Off while idle</span>
              <button class="switch" role="switch" aria-label="Backlight off while idle" aria-checked={cur.backlightOffIdle} disabled={editor.busy}
                onclick={() => set("backlightOffIdle", !cur.backlightOffIdle, "Change backlight idle")}><span></span></button></div>
            <div class="trow"><span>Off on battery <span class="hint">(no USB power)</span></span>
              <button class="switch" role="switch" aria-label="Backlight off on battery" aria-checked={cur.backlightOffBattery} disabled={editor.busy}
                onclick={() => set("backlightOffBattery", !cur.backlightOffBattery, "Change backlight on battery")}><span></span></button></div>
            <label class="trow"><span>One press of a backlight key changes</span>
              <input class="cfg-number" type="number" min="1" max="100" value={cur.backlightBrightnessStep} disabled={editor.busy}
                onchange={(e) => { const v = Math.round(+e.currentTarget.value); if (v >= 1 && v <= 100) set("backlightBrightnessStep", v, "Change backlight key step"); else e.currentTarget.value = String(cur.backlightBrightnessStep); }} /></label>
          </div>
        {/if}
        {#if lightError}<div class="banner" role="alert">{lightError}</div>{/if}
      </section>

      <section id="fw" class="card" aria-labelledby="fw-title">
        <h2 id="fw-title">Firmware &amp; files</h2>
        <p class="hint">Settings live on the keyboard, apart from the firmware: an update keeps them.</p>
        <div class="versions">
          <div><span class="hint">Left half</span><span class="mono">{keyboard.info?.left?.commit || "?"}</span></div>
          <div><span class="hint">Right half</span><span class="mono">{keyboard.info?.right?.commit || "not connected"}</span></div>
        </div>
        <div class="fwrow">
          <span><span class="rl">Update the firmware</span><span class="hint">Builds this checkout and puts it on both halves over USB or Bluetooth; nobody touches the keyboard.</span></span>
          <button class="btn small" onclick={() => firmwareUpdate.show()}>Update …</button>
        </div>
        <div class="fwrow">
          <span><span class="rl">Write to config/eyelash_sofle.conf</span><span class="hint">So the next firmware build starts with these settings (the keymap has its own export).</span></span>
          <button class="btn small" onclick={startExport}>Export …</button>
        </div>
        <div class="fwrow">
          <span><span class="rl">Firmware defaults</span><span class="hint">Deletes everything saved on the keyboard: keymap, behaviors, combos and these settings.</span></span>
          <button class="btn small danger" disabled={editor.busy} onclick={() => confirm({
            title: "Reset to the firmware's defaults?",
            text: `Deletes the keymap changes, behaviors, combos and device settings saved on the keyboard. It then does what the firmware was built with (commit ${keyboard.info?.left?.commit ?? "?"}). This cannot be undone: export first to keep the changes.`,
            action: "Reset", danger: true,
            run: () => editor.resetToDefaults().then(() => undefined),
          })}>Reset …</button>
        </div>
      </section>
    </div>
  </div>
{/if}

<dialog bind:this={dialog} onclose={() => { ask = null; exporting = null; }}>
  {#if ask}
    <h2>{ask.title}</h2>
    <p>{ask.text}</p>
    <div class="dactions">
      <button class="btn" onclick={() => dialog?.close()}>Cancel</button>
      <button class="btn primary" class:danger-fill={ask.danger} onclick={async () => { const a = ask; dialog?.close(); await a?.run(); }}>{ask.action}</button>
    </div>
  {:else if exporting}
    <h2>Export to .conf</h2>
    {#if exporting.error}
      <p class="err">{exporting.error}</p>
      <div class="dactions"><button class="btn" onclick={() => dialog?.close()}>Close</button></div>
    {:else if exporting.written}
      <p>Written to <span class="mono">{exporting.written}</span>. Build the firmware to make these the defaults.</p>
      <div class="dactions"><button class="btn primary" onclick={() => dialog?.close()}>Done</button></div>
    {:else}
      <p>
        Writes the device settings into <span class="mono">{exporting.path}</span>; the rest of the file stays as it is.
        {exporting.changed.length ? `${exporting.changed.length} option${exporting.changed.length === 1 ? "" : "s"} change: ${exporting.changed.join(", ")}.` : "Nothing changes: the file already matches."}
      </p>
      {#each exporting.warnings as w (w)}<p class="warn">{w}</p>{/each}
      <div class="dactions">
        <button class="btn" onclick={() => dialog?.close()}>Cancel</button>
        <button class="btn primary" disabled={!exporting.changed.length} onclick={writeExport}>Write file</button>
      </div>
    {/if}
  {/if}
</dialog>

<style>
  .head {
    display: flex;
    flex-wrap: wrap;
    align-items: flex-end;
    justify-content: space-between;
    gap: 16px;
  }
  h1 {
    margin: 4px 0 0;
    font-family: var(--font-display);
    font-size: 30px;
    font-weight: 650;
    letter-spacing: -0.015em;
  }
  h2 {
    margin: 0;
    font-size: 15px;
    font-weight: 650;
  }
  h3 {
    margin: 4px 0 0;
    padding-top: 14px;
    border-top: 1px solid var(--border);
    font-size: 13.5px;
    font-weight: 650;
  }
  .sections {
    display: flex;
    flex-wrap: wrap;
    gap: 6px;
  }
  .sections a {
    display: inline-flex;
    align-items: center;
    height: 34px;
    padding: 0 12px;
    border-radius: 9px;
    border: 1px solid var(--border-strong);
    color: var(--text);
    text-decoration: none;
    font-size: 13px;
  }
  .sections a:hover {
    background: var(--surface-2);
  }
  .empty {
    color: var(--muted);
  }
  .halves {
    display: flex;
    align-items: center;
    gap: 10px;
    font-size: 13px;
    color: var(--muted);
  }
  .halves .dot {
    width: 8px;
    height: 8px;
    border-radius: 50%;
    background: var(--faint);
  }
  .halves.ok .dot {
    background: var(--ok);
  }
  .halves.warn {
    color: var(--warn);
  }
  .halves.warn .dot {
    background: var(--warn);
  }
  .cols {
    display: flex;
    flex-wrap: wrap;
    gap: 20px;
    align-items: flex-start;
  }
  .col {
    flex: 1 1 440px;
    min-width: 0;
    display: flex;
    flex-direction: column;
    gap: 20px;
  }
  .card {
    display: flex;
    flex-direction: column;
    gap: 14px;
    scroll-margin-top: 16px;
  }
  .hint {
    margin: 0;
  }
  .muted {
    color: var(--muted);
  }
  .row {
    display: flex;
    align-items: center;
    justify-content: space-between;
    gap: 12px;
  }
  .row.top,
  .fwrow {
    border-top: 1px solid var(--border);
    padding-top: 14px;
  }
  .row > span:first-child,
  .fwrow > span:first-child {
    display: flex;
    flex-direction: column;
    min-width: 0;
  }
  .rl {
    font-weight: 500;
  }
  .ctl {
    display: flex;
    align-items: center;
    gap: 10px;
  }
  .fwrow {
    display: flex;
    align-items: center;
    justify-content: space-between;
    gap: 12px;
  }
  .profile {
    display: flex;
    align-items: center;
    gap: 12px;
    min-height: 52px;
    padding: 4px 0;
    border-top: 1px solid var(--border);
  }
  .badge {
    flex: none;
    width: 30px;
    height: 30px;
    border-radius: 8px;
    display: grid;
    place-items: center;
    font-weight: 700;
    font-size: 13px;
    background: var(--surface-3);
  }
  .badge.on {
    background: var(--accent);
    color: var(--on-accent);
  }
  .badge.empty {
    color: var(--faint);
  }
  .pname {
    flex: 1;
    min-width: 0;
    display: flex;
    flex-direction: column;
  }
  .pname .hint {
    overflow: hidden;
    text-overflow: ellipsis;
    white-space: nowrap;
  }
  .pname .field {
    height: 34px;
    max-width: 220px;
  }
  .actions {
    display: flex;
    gap: 6px;
  }
  .grid2 {
    display: grid;
    grid-template-columns: repeat(2, minmax(0, 1fr));
    gap: 16px 18px;
  }
  .grid3 {
    display: grid;
    grid-template-columns: repeat(3, minmax(0, 1fr));
    gap: 12px;
    margin-top: 12px;
  }
  .grid3 .cfg-number {
    width: 100%;
  }
  .slider {
    display: flex;
    flex-direction: column;
    gap: 6px;
  }
  .sl {
    display: flex;
    justify-content: space-between;
    gap: 8px;
    font-size: 13px;
  }
  .val {
    font-weight: 650;
    font-variant-numeric: tabular-nums;
  }
  input[type="range"] {
    accent-color: var(--accent);
    width: 100%;
    height: 24px;
    margin: 0;
  }
  input.hue {
    -webkit-appearance: none;
    appearance: none;
    height: 14px;
    border-radius: 7px;
    background: linear-gradient(90deg, #f00, #ff0, #0f0, #0ff, #00f, #f0f, #f00);
  }
  input.hue::-webkit-slider-thumb {
    -webkit-appearance: none;
    width: 20px;
    height: 20px;
    border-radius: 50%;
    background: #fff;
    border: 2px solid rgb(0 0 0 / 0.35);
  }
  .titlerow {
    display: flex;
    align-items: center;
    gap: 12px;
  }
  .titlerow.sep {
    border-top: 1px solid var(--border);
    padding-top: 16px;
    margin-top: 4px;
  }
  .grow {
    flex: 1;
  }
  .swatch {
    width: 22px;
    height: 22px;
    border-radius: 50%;
    border: 1px solid var(--border-strong);
  }
  .segmented.wide {
    display: grid;
    grid-template-columns: repeat(4, minmax(0, 1fr));
  }
  .toggles {
    display: flex;
    flex-direction: column;
  }
  .trow {
    display: flex;
    align-items: center;
    justify-content: space-between;
    gap: 12px;
    min-height: 46px;
  }
  .trow .field {
    height: 34px;
  }
  .trow .cfg-number {
    width: 90px;
    height: 34px;
  }
  .switch {
    position: relative;
    flex: none;
    width: 44px;
    height: 26px;
    border-radius: 13px;
    border: 0;
    padding: 0;
    background: var(--surface-3);
    transition: background 0.15s;
  }
  .switch span {
    position: absolute;
    top: 3px;
    left: 3px;
    width: 20px;
    height: 20px;
    border-radius: 50%;
    background: var(--muted);
    transition: left 0.15s;
  }
  .switch[aria-checked="true"] {
    background: var(--accent);
  }
  .switch[aria-checked="true"] span {
    left: 21px;
    background: var(--on-accent);
  }
  .switch:disabled {
    opacity: 0.55;
  }
  .steps summary {
    cursor: pointer;
    font-size: 13px;
    color: var(--muted);
  }
  .versions {
    display: grid;
    grid-template-columns: repeat(2, minmax(0, 1fr));
    gap: 12px;
  }
  .versions div {
    display: flex;
    flex-direction: column;
    gap: 2px;
    padding: 10px 12px;
    border-radius: 10px;
    background: var(--surface-2);
    border: 1px solid var(--border);
  }
  .banner {
    padding: 10px 12px;
    border-radius: 10px;
    background: var(--warn-soft);
    color: var(--warn);
    font-size: 13px;
  }
  dialog {
    max-width: 520px;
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
  dialog p {
    margin: 10px 0 0;
  }
  dialog .warn {
    color: var(--warn);
  }
  dialog .err {
    color: var(--bad);
  }
  .dactions {
    display: flex;
    justify-content: flex-end;
    gap: 8px;
    margin-top: 18px;
  }
  .danger-fill {
    background: var(--bad);
  }
</style>
