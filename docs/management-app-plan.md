# Management app: plan

Status: approved 2026-11-30; Phases 0-2 done (Phase 2: rest of the editing paths still to verify on the keyboard), Phase 3 next. **Progress and next steps: see "Progress" at
the end; update it whenever a step is done.**

## Goal

A Windows app that connects to the keyboard over USB or Bluetooth and:

- shows battery (both halves), firmware version (both halves), connection and profile state;
- draws the complete layout like keymap-drawer, with the character each key types under the
  **active Windows keyboard layout** (EurKEY here, including Shift and AltGr levels);
- highlights pressed keys and the active layers live, including what a hold-tap resolved to;
- edits **everything the keymap and .conf files configure today** and applies it live, saved on
  the keyboard, without a firmware update: bindings, encoder bindings, layers, hold-taps,
  mod-morphs, macros, combos, conditional layers, tap-dance/sticky/caps-word parameters, and the
  runtime-meaningful .conf options (idle/sleep timeouts, RGB/backlight limits and steps, battery
  bar, battery interval, debounce);
- writes the device state back to `config/eyelash_sofle.keymap` on request, so the repo stays the
  source a firmware build starts from.

Firmware updates go through `scripts/update.ps1` (unattended: the PC tells each half to enter
its bootloader); the app can call it later.

## Decisions

| Topic | Decision | Why |
|---|---|---|
| Protocol | Our own, not ZMK Studio compatible. Keep the Studio framing (0xAB/0xAC/0xAD) and the USB serial + BLE GATT transports, replace the messages. | We control both ends; Studio's messages lack events, battery, version and behavior configs. |
| Encoding | Protobuf: our `.proto` files in `zmk/app/proto/zmk/`, nanopb in the firmware (already in the build), Google.Protobuf in the app. Drop the `zmk-studio-messages` west module. | One schema for both sides, evolvable; nanopb is already wired into the build. |
| App | .NET 10 host (`app/SofleManager/`): a WPF window holding only a WebView2 control; connections, protocol and Windows APIs (keyboard layout) stay in C# (`SofleManager.Core`). UI: Svelte 5 + TypeScript + Vite in `app/web/`, built to static files that ship in the app (served from a virtual host, no server). They talk over WebView2 messages: a generic `rpc` call that passes protobuf messages as JSON (Google.Protobuf JsonFormatter), plus host calls (connect, layout characters) and events. | Modern styling is easy on the web side; Bluetooth, USB serial and Windows layout APIs are easy in C#. In development the window loads the Vite dev server (hot reload); the web app also runs in a plain browser against mock data. Downloads: NuGet Google.Protobuf, Grpc.Tools, System.IO.Ports, Microsoft.Web.WebView2; npm Svelte, Vite, TypeScript and their tooling. |
| Characters | `MapVirtualKeyEx` + `ToUnicodeEx` with the foreground keyboard layout (`GetKeyboardLayout`), per HID usage and modifier level; refresh on layout change. | Exact for any layout, including EurKEY AltGr. |
| Source of truth | The keyboard. A firmware update keeps the saved settings (as with Studio today); the app shows "differs from firmware defaults" and offers **Export to .keymap** and **Reset to firmware defaults**. | Live editing means the device holds the current state. |
| New instances | Instances become data, not devices: one device per configurable behavior type (hold-tap, mod-morph, macro, tap-dance, sticky key, caps word, key repeat), and the binding gets a new `instance` field that picks a record in that type's instance table (heap-allocated, saved in settings). Devicetree-defined instances (`hm_l`, the umlaut macros, ...) are loaded into the tables at boot as defaults. Combos and conditional layers become dynamic arrays. | Zephyr devices are fixed at build time, but nothing forces a behavior instance to be a device. No per-type limits: only RAM and the 32 KB settings area bound the count. |
| Thread safety | Every config change is applied on the system work queue (where behaviors run), via a work item the RPC thread waits for; combo/macro rebuilds are deferred until no key is held. | Active hold-taps, mod-morphs and combos keep pointers into their configs. |

## Firmware architecture

All in the vendored `zmk/` (this deepens the divergence from upstream ZMK; accepted).

- **RPC core** (`zmk/app/src/studio/` reworked): answer on the transport a request came from (not
  only the active output endpoint); larger RX/TX buffers; no busy-wait on full buffers (today a
  full TX ring spins on the system work queue and can hang the keyboard over BLE); events are
  opt-in per connection (`subscribe`), cleared on disconnect/port close; events go through a
  `k_msgq` and are sent by the RPC thread, never from the thread that raised them.
- **Subsystems** (one `.proto` + one C file each):
  - `device`: name, serial, firmware version + repo git hash + build time for both halves,
    bootloader version (remembered by the app from the last Bluetooth update), battery
    left/right, connection/profile/USB state.
  - `live`: subscribe; raw key position down/up (hooked at the source in `physical_layouts.c` and
    `split/central.c`, before hold-tap/combos capture them), layer state bitmask, emitted
    keycodes (shows what a hold-tap resolved to), battery and activity changes.
  - `keymap`: physical layout, layers (bindings + encoder bindings), names, order, add/remove
    (reserved layers added to the keymap so there is room), save/discard/reset.
  - `behaviors`: catalogue with local id, devicetree node label (generated table, since the
    label is not in the binary), type, display name, parameter metadata; list/create/edit/delete
    instances with typed configs.
  - `combos`, `conditional_layers`: list/add/edit/remove.
  - `settings`: typed runtime options (the .conf ones), including the ones the right half needs.
- **Behavior engine**: `struct zmk_behavior_binding` gets `uint16_t instance`. Each configurable
  type keeps an instance table (`sys_heap`, e.g. `CONFIG_HEAP_MEM_POOL_SIZE` 32 KB) of its
  configs; the type's single device reads `binding->instance` in pressed/released. Devicetree
  nodes of that type become default instances (a generated table maps node label to instance,
  so `&hm_l` in the keymap file keeps working). Touches: binding struct and its comparisons,
  keymap settings format (`instance` added to the packed binding), behavior queue, nested
  bindings inside hold-tap/mod-morph/macro configs, behavior metadata. Instances are saved under
  `cfg/<type>/<instance>` and restored in the settings commit handler (after `behavior/local_id`
  has loaded; recompute derived data there: macro release split, combo lookup, mod-morph masked
  mods). Position lists become 64-bit bitmasks. Deleting an instance that a binding still uses
  is refused; reference loops (macro -> mod-morph -> macro) are rejected on the device.
- **Right half**: a new split characteristic carries config the right half needs (debounce, idle
  and sleep timeouts, RGB/backlight limits, battery bar, `&ble_dfu`-style reset magic) and a
  read-only version string. The left half sends it on every reconnect and on change; the right
  half saves it too, so it works on its own after a reboot.
- **Storage**: stays 32 KB NVS. Keep records small (bitmasks, packed bindings) and save only on
  explicit Save. Do **not** enlarge the storage partition before checking how much of the area
  below the bootloader the Adafruit bootloader's dual-bank update overwrites
  (`DFU_APP_DATA_RESERVED`).

Free resources today: left half 517 KB flash / 181 KB RAM, right half 594 KB / 219 KB.

## Phases

Each phase ends with a flashed, working keyboard and a usable app; estimates are working time.

| # | Phase | Delivers | Estimate |
|---|---|---|---|
| 0 | Groundwork | Own proto in `zmk/app/proto/`, `zmk-studio-messages` removed, RPC core fixes, `device` subsystem, version on both halves (build.sh passes the git hash), app skeleton connecting over USB and Bluetooth, info + battery page. | 1–1.5 d |
| 1 | Live viewer | Physical layout and keymap read, behavior catalogue with node labels, characters via the Windows layout, `live` events: pressed keys, active layers, hold-tap results, battery updates. | 1.5–2 d |
| 2 | Keymap editing | Binding editor (keycode picker by character), encoder bindings, layer names/order/add/remove, save/discard/reset, Export to .keymap. | 1.5–2 d |
| 3 | Behavior engine | Binding `instance` field, instance tables, devicetree defaults; create/edit/delete hold-taps (all properties), mod-morphs, macros (steps, wait/tap times), tap-dance, sticky key, caps word, key repeat. | 4–5 d |
| 4 | Combos and conditional layers | Dynamic arrays: create/edit/delete combos (any key count up to 8, layer filters, timeouts), conditional layers; lookup rebuilt when no key is held. | 2–3 d |
| 5 | Settings | Runtime .conf options on both halves via the new split characteristic. | 1.5–2 d |
| 6 | Polish | Firmware update button (build + Bluetooth flash), docs in CLAUDE.md/README, export round-trip test. | 1 d |

Total about 13–17 days. Per the time-budget rule, each phase is its own round: estimate,
build, flash, verify, report; at twice a phase's estimate, stop and decide.

Build-time only, not planned: enabling subsystems (pointing, NKRO, display), the BLE TX power
default (possible later via `BT_CTLR_TX_PWR_DYNAMIC_CONTROL`), the USB descriptor, input
processors.

## Verification per phase

- Build both halves (`.\scripts\build.ps1`), flash over Bluetooth, confirm typing works before
  touching the app.
- Protocol: a test command in the app (`--selftest`) runs every request once against the
  keyboard and checks the responses.
- Live events: press each key once, every position must light up exactly once on the right key;
  hold each layer key, the layer view must follow.
- Characters: compare the app's legends with keymap-drawer's SVG for the base layer under EurKEY,
  then switch Windows to German and check that the legends follow.
- Editing: change a value, test it by typing, power-cycle, confirm it persisted; Reset restores
  the firmware defaults; Export produces a `.keymap` that builds and behaves the same after a
  settings reset.
- Robustness: stream events over BLE while typing fast for a minute (no hang); unplug USB with
  the app attached; connect with no subscriber and type (no stall).

## Found on the way (fix separately, small)

- The `*upper` umlaut macros likely never type: `&macro_release` stays in effect for every step
  after it (a `&macro_tap` is missing after `&kp RIGHT_SHIFT`).
- `KEYS_R` contains 26 (Tab, left half) and 64-70 (not keys). (6, 19, 32, 45, 52, 58 are the
  layout's middle 5-way switch and knob, which this keyboard does not have.)
- `&ouml` and `&eszett` are defined but not bound; the `&msc`/`&mmv` overrides do nothing
  (pointing is off).
- CLAUDE.md says the host has no Python; PlatformIO's Python is on PATH (the build still uses
  the container).

## Progress

Newest first. Each entry says what is done, what is verified on the keyboard, and what is next.

### Reliable Bluetooth updates: own bootloader (done 2026-11-30, side session)

Both halves run the zmk-sofle bootloader `0.11.0-sofle7` (`bootloader/`: Adafruit 0.11.0 + a
patch, built by `scripts/build-bootloader.ps1`; causes, numbers and what was ruled out in
`bootloader/README.md`). Found in the upstream source and with a read probe during the erase:
- The link drops during the erase came from upstream's `SPEEDUP_FLASH_WRITES`: the bootloader
  skips connection events for up to 2.9 s at a time while erasing. Off now: no drop in ~40
  erases (before about 1 in 8); the erase takes 12-13 s instead of 6 s.
- After a drop upstream reset into USB-only DFU with the application erased (dark on battery).
  Now it restarts in Bluetooth update mode, and the uploader retries from scratch (3 attempts).
- Two more upstream bugs surfaced on the way: a reset at the start of the image (the data length
  request answered with `APP_ERROR_CHECK`, 1M PHY), and receipts sent before the flash write, which
  overran the 16 buffers on a fast link. Both fixed.
- The upload taking twice as long (18-21 s instead of 9-11 s) is one packet per connection event
  for a whole connection; most likely Windows sharing its radio with the mouse in use (not
  proven). The uploader asks for a new slot when it sees that pattern (not yet seen in action).
- Verified: 30 of 30 left-half Bluetooth updates (mouse connected), 6 of 6 with the mouse off,
  simulated link losses recovered on both halves (right on battery), `update.ps1` for both halves
  twice. Not verified: left half over Bluetooth with its cable out; the "no firmware and no USB
  power" boot rule on its own.

### Phase 2: keymap editing (2026-11-30)

Firmware (`zmk/`; Studio's keymap requests already covered set binding, save/discard, layer
add/remove/move/restore and names):
- Encoder bindings: `Layer.sensor_bindings` (one per sensor, behavior id 0 = falls through) and
  `keymap.Request.set_sensor_binding` (`SetSensorBindingRequest`, tag 13). `keymap.c` keeps a
  stock copy, a pending bit per sensor, saves `keymap/s/<layer>/<sensor>`, and restores them on
  discard and reset; `zmk_keymap_sensor_count/get_sensor_binding/set_sensor_binding`.
- Free layer slots: four `status = "reserved"` layers (`reserved_1..4`, all `&trans` via
  `EMPTY_LAYER`) at the end of `config/eyelash_sofle.keymap`; existing layer ids are unchanged.
- Upstream bugs fixed: with reserved layers the saved layer order never matched (always "unsaved
  changes"; `load_stock_keymap_layer_ordering`); a rename alone was no unsaved change; discard and
  reset did not restore layer names; reset compared only part of a binding and could keep a
  changed one (now deletes every saved binding); ZMK's own `strlcpy` (`src/stdlib.c`) terminated
  only at the buffer end, so a shorter name kept the tail of the longer one ("systemst").
- Behavior details send the last devicetree label (ZMK lists deprecated aliases first:
  `inc_dec_cp: inc_dec_kp:`), because Export writes it.

App:
- `web/src/lib/editor.svelte.ts`: every edit goes to the keyboard at once and onto an undo stack
  (set binding(s), knob, rename, add/duplicate/remove/move layer; undo of add/remove uses
  remove/restore). Save (flash), Discard (back to saved, clears history), Reset to firmware
  defaults (`core.reset_settings`). `keyboard.unsaved` from `check_unsaved_changes` and the
  keymap notification.
- `pages/Keymap.svelte` (design canvas Keymap screen): search with matches per layer, undo/redo
  (Ctrl+Z/Y, Ctrl+S saves), unsaved bar, layer tabs + New layer, layer strip (name, what turns it
  on, knob, move, duplicate, remove), board, inspector (`components/BindingEditor.svelte`: kinds
  Key / Tap-hold / Layer / Macro / Shift variant / Tap dance / Media / Device / Special, parameters
  from the behavior metadata; `KnobEditor.svelte`), key picker (`KeyPicker.svelte`: groups,
  Windows-layout legends, "All keys" with every ZMK name, or press a key on the PC keyboard),
  copy to all layers, swap, clear. Pressed keys select only while the window has focus.
- Export to .keymap (`lib/export.ts`): rewrites only the `keymap { }` node of
  `config/eyelash_sofle.keymap` (host methods `readKeymapFile` / `writeKeymapFile` find it from
  the app's folder upwards): layers in their current order (keeps node names and the comments
  above them), names, knob, free slots as reserved; renumbers layer references in bindings and in
  the rest of the file (`layers`, `if-layers`, `then-layer`, `&mo/&tog/&to/&sl/&lt N`) when
  layers moved or were removed; keeps the key names the file already uses (`N3`, not
  `NUMBER_3`). Key names come from `lib/zmk-keys.json`, generated from ZMK's keys.h by
  `web/scripts/gen-zmk-keys.mjs`. `web/scripts/test-export.mjs <keymap.json>` compares an export
  with the file layer by layer (`sofle keymap --json` gives the keyboard's state).
- CLI: `sofle keymap --json`; `keymap` prints encoder bindings and free slots; `selftest` checks
  set binding, encoder binding, rename and add/remove layer, each followed by discard (skipped if
  the keyboard already has unsaved changes).

Verified on the keyboard (app connected over USB): selftest passes (incl. the editing checks);
in the window a key changed on layer 2 and the layer renamed, saved; both survived two restarts;
Export wrote exactly those changes into the keymap file (rest: column alignment only; the test
export was reverted); Reset brought back the firmware's keymap. Export of an unchanged keyboard
matches the file except for alternative spellings of one key (`RGUI` / `RIGHT_GUI`); with moved
and removed layers (test data) combos and conditional layers are renumbered, comments untouched.
In the browser (mock): key picker, undo, new layer, knob editor, export dialog.

Not verified yet: hold-tap, layer and device editing, moving and duplicating layers on the real
keyboard; editing over Bluetooth; building and flashing an exported keymap.

Bluetooth update during this phase (`update.ps1 -ForceBluetooth`): right half fine; the left half
(plugged in, forced to Bluetooth) dropped the link again in the erase, now on the 6 s
PowerOptimized link (silent > 6 s). Collected in
`%LOCALAPPDATA%\zmk-sofle\incidents\20261130-1852-left-erase-drop\` (logs, CURRENT.UF2, flash
compare, erase history, README with the open questions) for a separate session; recovered over
USB.

### Unattended firmware updates (done 2026-11-30, between phases 1 and 2)

`.\scripts\update.ps1` updates both halves without anyone touching the keyboard.
- Protocol: `zmk.device.Request.enter_update_mode {side, usb}` → `UpdateModeResult`
  (`device_subsystem.c`). The left half runs a reset behavior 500 ms later (so the answer gets
  out); the right half gets it through the split link (`zmk_behavior_invoke_binding` with the
  peripheral as source), or NOT_CONNECTED if it is off or asleep. `usb` picks `&bootloader`
  (USB drive), otherwise `&ble_dfu` (magic 0xA8); found by devicetree, not by label.
- CLI: `sofle update-mode left|right [--to-usb]`, `sofle info --json`.
- Script: right half first, then left. The PC decides the mode: `--to-usb` for the left half
  when Windows sees ZMK's USB device (1D50:615E), Bluetooth otherwise. Ends by comparing the
  halves' commits with HEAD.
- Learned: in Bluetooth mode the bootloader shows **no** drive, even on USB. A Bluetooth upload with the half on USB
  erases fine but stalls during the transfer. The right half cannot be seen on USB, so it
  always goes over Bluetooth; its cable must be out.
- Changed in BleDfu.cs: the fast connection is requested only after the erase. The left half's
  erase had once never finished ("no answer to 0x01", bootloader hung until power-cycled), and a
  7.5 ms interval during the erase was the suspect. But the logs since show Windows keeps the
  interval at 15 ms even after the request, so that theory is unproven; erases take 7–15 s.
- Instrumentation (for the next stall): see "Diagnosing a stalled upload" below. Soak test
  `update.ps1 -Repeat 3`: 3 of 3 ok (right over Bluetooth, left over USB, 40 s per run;
  receipts 35–156 ms, average 63 ms; link 15 ms, latency 0, 1M PHY, PDU 247).

- First stalls caught with the logs (2026-11-30, left half, forced Bluetooth on USB: 2 drops
  in 13 uploads; the right half had none in 5, but its erase is shorter):
  - The link drops during the **erase**, about 4 s in. Windows raises the slave latency from 0
    to 4 about 2 s into the erase (no traffic then, so it saves power); in the failed run the
    link dropped exactly 2.0 s later, which is the supervision timeout. So the bootloader most
    likely missed that connection update while its SoftDevice was erasing flash. Successful
    runs get the same update and survive it, so it is a collision, not a rule.
  - Windows then reconnects by itself (MaintainConnection), but the bootloader's update
    session is gone; the half drops again and stops advertising. On USB it then shows its
    NICENANO drive (falls back to the USB bootloader), so a `.uf2` copy restores it without
    touching the keyboard; on battery it needs a power cycle.
  - USB is **not** the cause: 11 of 13 forced Bluetooth uploads with the left half on USB
    worked. The stall seen earlier on USB (during the image, "packet receipt") was not
    reproduced and stays open.
  - Fixed: the uploader now fails at the first disconnect with "the link dropped N s into the
    erasing step" instead of waiting 90 s.
  - Tried, did not help: reads during the erase (every 500 ms, or back to back) do not stop
    Windows raising the latency; letting the latency settle at 4 *before* the erase still
    dropped 3.6 s into it, with no change during the erase. So the latency update is not the
    cause: the bootloader itself goes silent for over 2 s while erasing (the supervision
    timeout of the 15 ms link Windows uses).
  - Done: the uploader switches the link to Windows' PowerOptimized preset (90–180 ms
    interval, **6 s** supervision timeout) for the erase and back to ThroughputOptimized
    (15 ms, 2 s) for the image (`RequestLink`, waits until the timeout is in effect). The erase
    also got faster: 6 s instead of 12–14 s. No link drop in the 7 uploads since (before: 3 in
    14), not yet enough runs to call it fixed.
  - New, open: 1 of those 7 uploads validated and activated cleanly, but the left half then
    came up in its USB bootloader (drive) instead of the firmware. The application area in
    `CURRENT.UF2` matched the image byte for byte, so the transfer was fine. Candidates: the
    bootloader's valid flag (the settings page is not in the UF2 dump), or its double-reset
    detection (a reset within ~0.5 s of the firmware starting). On USB a `.uf2` copy restores
    it; on battery it would need a power cycle and a manual update.
  - Upload speed varies between runs: 10–11 s (receipts from 23 ms) or 20 s (every receipt
    ≥ 119 ms, about one packet per 15 ms event), in both directions after the link switch.
  - A soak once aborted because reading the run log locked it; update.ps1 now writes its log
    with shared access and logging can no longer fail an update.
  - Possible next steps: more soak runs to confirm the drop fix; find out why a validated
    image does not start (read the settings page from the bootloader, or watch the reset
    reasons); let update.ps1 restore a left half on USB from its drive after any failure.

#### Diagnosing a stalled upload

Logs are in `%LOCALAPPDATA%\zmk-sofle\logs` (newest 50 of each kind):
- `update-<time>.log` (update.ps1): checkout and firmware files, Bluetooth adapter and driver,
  keyboard status (batteries, USB power, right half connected) before each half, the USB or
  Bluetooth decision with the USB devices seen, the `sofle update-mode` answer, timings, and on
  failure the post-mortem lines copied from the uploader log.
- `ble-<time>-<half>.log` (BleDfu.cs): advertisements, connection/session/link-parameter/PHY
  events, every control write and notification with timestamps, one line per batch of image
  packets (bytes sent, write time, receipt time), receipt statistics. On failure a post-mortem:
  bytes sent vs confirmed, last notification, link state, notifications arriving in the next
  10 s, whether a plain GATT read still gets an answer, and whether the bootloader advertises
  again within 15 s of the disconnect.

How to read the post-mortem (since the zmk-sofle bootloader, a failed attempt is retried and
logged as "attempt N"; the full post-mortem only comes after the last one; the probe and the
test switches are in bootloader/README.md):
- "The Bluetooth link dropped N s into the ... step": look at the `event: link parameters
  changed` lines before the drop; a drop exactly one supervision timeout (2.0 s) after a change
  means the bootloader missed that connection update (see the erase stalls above).
- Late notifications arrive: the bootloader was slow, not stuck (flash writes behind); fewer
  packets per receipt (`flash-ble.ps1 -PacketsPerReceipt 4`) should help.
- No notifications, but the GATT read is answered: the link and SoftDevice are fine, the DFU
  code in the bootloader stopped (lost packet, full buffer); look at the last batches' timings.
- GATT read not answered, connection still "Connected": Windows thinks the link is up but the
  half is gone or hung; compare with the link events just before.
- Advertising again after the disconnect: the bootloader recovered and a re-run can work;
  not advertising: it hung and needs a power cycle (or unplugging, if it is on USB).

Reproducing: `update.ps1 -Repeat N` (soak), `update.ps1 -Half left -ForceBluetooth` (the stall
with the left half on USB; afterwards double-press its reset or unplug it).
- Verified: right half over Bluetooth and left half over USB, both unattended, versions read
  back; the left half over Bluetooth (forced, while on USB) in the soaks above. Not verified:
  the left half over Bluetooth with its cable out via `update.ps1`, and the NOT_CONNECTED path
  (right half asleep).
- Stopped here (2026-11-30, user decision): the image-did-not-start case is investigated only
  if it recurs. The update paths and the recovery steps are in CLAUDE.md ("Flashing").

### Phase 1: live viewer (done 2026-11-30)

Done first (2026-11-30): the UI moved from WPF to a web app (user preference: modern styling).

- `app/web/`: Svelte 5 + TypeScript + Vite (TypeScript 6: svelte-check does not support 7
  yet). `src/lib/host.ts` is the bridge to C#; outside the app it falls back to
  `src/lib/mock.ts` (sample data), so `npm run dev` in a normal browser shows the UI.
  `src/lib/keyboard.svelte.ts` holds connection and device state; `src/lib/types.ts` mirrors the
  protobuf JSON. Design tokens (light/dark from the system theme) in `src/app.css`.
- `app/SofleManager/`: WPF window with only a WebView2 control (`MainWindow.xaml.cs`) and
  `WebBridge.cs` (methods `connect`, `disconnect`, generic `rpc` passing protobuf JSON; events
  `disconnected`, `notification`). The build runs `npm run build` in `app/web` when it changed
  and copies `dist` to `wwwroot`; the window serves it from `https://app.sofle/`.
- Development: `npm run dev` in `app/web` (or the `web` entry in `.claude/launch.json`), then
  `SofleManager.exe --dev` loads the dev server with hot reload and dev tools.
- Testing the real window: start it with the environment variable
  `WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS=--remote-debugging-port=9222`, then drive it over the
  DevTools protocol (Node 22 has `fetch` and `WebSocket` built in: `http://127.0.0.1:9222/json`,
  `Runtime.evaluate`, `Page.captureScreenshot`).
- Verified on the keyboard: the window connects over USB and over Bluetooth and shows both
  halves (battery, commit) and the keyboard card.

Then (2026-11-30) the viewer itself, built to the design canvas "Sofle Manager — app design"
(claude.ai artifact BynJNiiycNNCMSLe46zgEN: all screens incl. the editing ones, the target look
for Phases 2–5):

- Firmware: `zmk_behavior_metadata` gained `labels` (devicetree node labels, NULL terminated)
  and `type` (first compatible without vendor, via `DT_NODE_MODEL_BY_IDX_OR`; `compatible` is
  not a generated property). `GetBehaviorDetailsResponse` has `label` and `type`. New `live`
  subsystem (`live.proto`, `src/studio/live_subsystem.c`): `subscribe` true/false returns the
  active layer mask (default layer bit OR'ed in: ZMK keeps it out of the layer state);
  notifications `position` (hooked via `zmk_studio_live_position()` in `physical_layouts.c` and
  `split/central.c`, before hold-taps/combos capture events), `active_layers` (bitmask of layer
  ids), `keycode` (what hold-taps resolved to), `battery` (left/right). Subscription lasts until
  unsubscribe or restart (not cleared on disconnect yet). `zmk_rpc_queue_notification()` is
  public. Studio locking is off in `build.yaml`, so the keymap reads need no unlock.
- App: `SofleManager.Core/WindowsKeyboardLayout.cs` reads the characters of the layout of the
  window in front (HID usage -> scan code -> `MapVirtualKeyEx` -> `ToUnicodeEx` with flag 4, per
  level: base, Shift, AltGr, Shift+AltGr, dead keys); the bridge has `keyboardLayout` and a
  `keyboardLayoutChanged` event (checked every second while the window is active). CLI:
  `sofle keymap`, `sofle live`, `sofle chars [--json]`; `selftest` covers the new requests.
- Web: sidebar shell (`components/Sidebar.svelte`), `pages/Overview.svelte` (live keyboard,
  modifiers, layers, typed text, halves, output), `pages/Keymap.svelte` (layer tabs, keys
  selectable by click or by pressing them, read-only inspector with the levels a key types),
  `pages/Catalogue.svelte` (behaviors, macros, where used), `pages/Upcoming.svelte` (combos,
  device). Legends in `lib/legends.ts` (binding + behavior type + Windows characters);
  `lib/board.ts` lists the layout positions this keyboard does not have (the middle 5-way
  switch 6/19/32/45/58 and knob 52), which are not drawn. `lib/mock.ts` mirrors the real
  keymap and live events; `lib/eurkey.json` is the real EurKEY table (`sofle chars --json`).
- Verified on the keyboard (USB): selftest passes; the window shows all 64 keys with EurKEY
  legends; pressing keys lights them up, home-row holds show their modifier, the left thumb
  shows Layer 1, both thumbs show System. Not yet checked: AltGr typing in the "Typed" line,
  Bluetooth with live events, switching the Windows layout while the app runs.
- Look: dark by default (light tokens exist under `:root.light`, no switch yet); the window
  opens at 1440x1000 (capped to the work area), which fits the overview and keymap pages.
- Not reported by the keyboard yet, so not shown: combos,
  conditional layers, hold-tap/macro configs (Phases 3–5 add them).

Next: Phase 2 (keymap editing), following the design canvas's Keymap screen. The Bluetooth
DFU of the left half stalled once at "Erasing" (no answer to START within 60 s); USB worked.

### Phase 0: groundwork (done 2026-11-30)

Verified on the keyboard: `sofle selftest` passes over USB and over Bluetooth (also Bluetooth
while USB is plugged in); both halves' commits and batteries show in the CLI and the WPF window
(connected over USB).

- **Protocol** moved into the repo: `zmk/app/proto/zmk/*.proto` (copy of zmk-studio-messages,
  MIT licence in `zmk/app/proto/LICENSE`); the `zmk-studio-messages` west project is gone
  (`zmk/app/west.yml`). Headers are generated as `<proto/zmk/*.pb.h>` (`zmk/app/CMakeLists.txt`).
- **`device` subsystem** (`device.proto`, `zmk/app/src/studio/device_subsystem.c`, oneof tag 6):
  `get_info` (protocol version 1, name, serial, ZMK version, commit of each half) and `get_status`
  (battery and connection of each half, output, BLE profile, USB power).
- **Firmware commit**: `scripts/build.sh` passes `-DZMK_FIRMWARE_COMMIT=<12-char hash>[-dirty]`;
  only `zmk/app/src/firmware_version.c` sees it. The right half serves it on a new read-only split
  characteristic (`ZMK_SPLIT_BT_FIRMWARE_COMMIT_UUID`, ...0100, last in `split/bluetooth/service.c`);
  the left half reads it once per connection (`split/bluetooth/central.c`).
- **RPC core** (`zmk/app/src/studio/rpc.c`, transports): replies go to the transport the request
  came from (USB and Bluetooth both always listen); TX waits with a 1 s stall timeout instead of
  spinning; notifications are queued and sent from their own thread; USB output is dropped while
  DTR is low; a full USB FIFO no longer makes the TX interrupt spin; Bluetooth writes that do not
  fit the 512-byte RX buffer get ATT error 0x11 (the app retries); indications use the ATT MTU
  (up to 64 bytes). The keymap event mapper no longer swallows every event.
- **App** in `app/` (`SofleManager.slnx`, .NET 10): `SofleManager.Core` (framing, USB serial and
  Bluetooth transports, RPC client, C# messages generated from the same .proto files),
  `SofleManager.Cli` (`sofle info|status|selftest [--usb|--ble]`), `SofleManager` (WPF window:
  connection bar, both halves' battery and firmware, output, power).

Notes:

- A Bluetooth update of the right half failed once at 20 % ("operation failed", code 6) with
  244-byte packets, 8 per receipt; afterwards its bootloader refused every new start ("invalid
  state") even after a power switch cycle, and the half was updated over USB. Cause unknown
  (possibly flash writes falling behind). If it recurs, try `-PacketsPerReceipt 4`.
- The keyboard shows up as two COM ports (COM10 answers, COM11 does not; probably an old
  USB interface number left in the registry). The connector tries each and takes the one
  that answers.
- Not tested yet: what the window does when the keyboard goes away (unplug, out of range).
- WPF: `ProgressBar.Value` binds two-way by default; bindings to read-only view-model
  properties need `Mode=OneWay` (crashed at start otherwise).
