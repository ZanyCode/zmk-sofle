# Management app: plan

Status: approved 2026-11-30; Phase 0 in progress.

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

Firmware updates keep going through `scripts/flash-ble.ps1`; the app can call it later.

## Decisions

| Topic | Decision | Why |
|---|---|---|
| Protocol | Our own, not ZMK Studio compatible. Keep the Studio framing (0xAB/0xAC/0xAD) and the USB serial + BLE GATT transports, replace the messages. | We control both ends; Studio's messages lack events, battery, version and behavior configs. |
| Encoding | Protobuf: our `.proto` files in `proto/` of this repo, nanopb in the firmware (already in the build), Google.Protobuf in the app. Drop the `zmk-studio-messages` west module. | One schema for both sides, evolvable; nanopb is already wired into the build. |
| App | .NET 10 (LTS, installed), WPF, `app/SofleManager/` in this repo. WinRT Bluetooth via the `net10.0-windows10.0.22621.0` target, USB serial via System.IO.Ports. | Everything needed is on this PC except three NuGet packages (Google.Protobuf, Grpc.Tools for codegen, System.IO.Ports): approving this plan approves those downloads. |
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
| 0 | Groundwork | Own proto in `proto/`, `zmk-studio-messages` removed, RPC core fixes, `device` subsystem, version on both halves (build.sh passes the git hash), app skeleton connecting over USB and Bluetooth, info + battery page. | 1–1.5 d |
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
- `KEYS_R` lacks the right-half arrow column (6, 19, 32, 45) and contains 26 (Tab, left half)
  and 64-70 (not keys).
- `&ouml` and `&eszett` are defined but not bound; the `&msc`/`&mmv` overrides do nothing
  (pointing is off).
- CLAUDE.md says the host has no Python; PlatformIO's Python is on PATH (the build still uses
  the container).
