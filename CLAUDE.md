# zmk-sofle

ZMK firmware for an Eyelash Sofle split keyboard (nRF52840, nice!nano-compatible). ZMK itself is
vendored in `zmk/` (git subtree with local changes), the board in `boards/eyelash/`, keymap and
config in `config/`. Build with scripts/build.ps1, update the keyboard with scripts/update.ps1
(unattended, see "Flashing" below).

## Management app

A Windows app (`app/`) that shows and edits the keyboard's whole configuration live, over our
own RPC protocol (`zmk/app/proto/`). Plan, decisions and progress are in
`docs/management-app-plan.md`: read its Progress section first and keep it up to date.

- Layout: `app/SofleManager` (WPF + WebView2 host, `WebBridge.cs`: host methods and events),
  `app/SofleManager.Core` (transports, RPC client, protobuf from `zmk/app/proto`),
  `app/SofleManager.Cli` (the `sofle` tool), `app/web` (Svelte UI; `npm run dev` runs it on mock
  data, `src/lib/mock*.ts`). Run: `dotnet run --project app\SofleManager` (`-- --dev`: the Vite
  dev server). README "Management app" has the user's view.
- A protocol or firmware change: add its check to `sofle selftest` (changes are discarded, it
  skips editing when the keyboard has unsaved changes) and run it after the update.
- An Export change (`app/web/src/lib/export*.ts`): run `.\scripts\test-roundtrip.ps1
  -ForceBluetooth` (about 8 min; needs `config/` committed and a keyboard holding nothing the files
  lack; puts everything back at the end). `app/web/scripts/roundtrip.mjs export <snapshot>
  --dry-run` shows what an export of a `sofle snapshot` would change without writing.
- The app's Update button runs build.ps1 and update.ps1 (without -ForceBluetooth unless ticked);
  during development keep using update.ps1 directly as described below.
- The user runs an installed copy all the time (`scripts/install-app.ps1`: autostart, tray icon,
  connected over Bluetooth, which the `sofle` tool shares). After changing the app, run
  install-app.ps1 again to update that copy; a development build (`dotnet run`) runs beside it
  (one instance per exe folder). Its log: `%LOCALAPPDATA%\zmk-sofle\logs\app.log`.

## Build

`.\scripts\build.ps1` (Docker, `zmkfirmware/zmk-build-arm:4.1-branch`) builds every `build.yaml`
target into `firmware/`: a `.uf2` (USB) and a `.zip` (Bluetooth update package) per target.
`-Target <part of the artifact name>` builds one, `-Pristine` after removing a Kconfig/CMake
option (CMake caches `-DCONFIG_*` values) or changing a Kconfig default (the old value stays in
the build's `.config`; check it there, e.g. the RPC thread's stack size). The Windows host has no Python; all Python runs in the
container (scripts/build.sh).

## Flashing: unattended, with update.ps1

To get a build onto the keyboard, run (nobody needs to touch the keyboard):

```powershell
.\scripts\build.ps1                  # first; -Target studio_leftt for the left half only
.\scripts\update.ps1                 # right half, then left half
.\scripts\update.ps1 -Half left      # keymap or app-protocol changes only touch the left half
```

During development, use the Bluetooth path for both halves (`.\scripts\update.ps1 -ForceBluetooth`,
also when the left half is plugged in), so it gets exercised. When a Bluetooth update fails,
collect what there is (update and ble logs with their post-mortem, `sofle status`, the drive's
CURRENT.UF2 if a half fell back to its USB bootloader) and hand it to the user for a separate
session; only then recover (see below) and go on.

Success ends with both halves' commits in green ("Checking the firmware versions"): each half
reports the commit it was built from, compared with HEAD (first 12 hex digits; "-dirty" depends
on line endings in the build container and means nothing).

Preconditions:
- The left half answers the `sofle` tool, over USB (serial) or Bluetooth (Studio service). The
  management app may hold the COM port; the tool then uses Bluetooth, which works too (the app's
  Bluetooth connection is shared, its tray copy is connected that way all the time).
- Both halves awake: after 1 h idle they sleep, and the script waits 60 s for a key press
  ("Waiting for the keyboard ..."). The right half must be connected to the left one.
- The right half's USB cable is out (see below). The left half may be plugged in or not.
- Firmware from the "unattended update" commit on (has `update-mode`); older firmware needs
  one manual update (below).

What it does, per half (right first: it is reached through the left one):
1. `sofle update-mode left|right [--to-usb]` (`zmk.device.Request.enter_update_mode`, in
   `device_subsystem.c`): the keyboard runs a reset behavior on that half, `&bootloader` (USB
   bootloader, NICENANO drive) or `&ble_dfu` (Bluetooth update mode, magic 0xA8). The PC picks
   which before the reset, because the bootloader takes only one: in Bluetooth mode it shows no
   drive.
2. Left half visible as a USB device here (ZMK VID/PID 1D50:615E): `--to-usb`, then the `.uf2`
   is copied onto the drive. Otherwise Bluetooth: `flash-ble.ps1 -InUpdateMode` uploads the
   `.zip` (scripts/BleDfu.cs). The right half's firmware has no USB connection, so the PC
   cannot see whether it is plugged in: it always goes over Bluetooth, hence cable out.
3. One update of both halves takes about 1.5 min.

The `sofle` tool is built by update.ps1 into `%LOCALAPPDATA%\zmk-sofle\cli\sofle.exe`
(`info [--json]`, `status`, `update-mode`, `selftest`, ...). Do not call it, or tail the logs
with a tool that locks them, while an update runs: the calls compete for the keyboard's port.

### When an update fails

Read the logs first: `%LOCALAPPDATA%\zmk-sofle\logs\update-<time>.log` (the run: keyboard
status, USB decision, timings, the uploader's post-mortem) and `ble-<time>-<half>.log` (each
Bluetooth upload, with a post-mortem: link events, late answers, whether the bootloader still
answers and advertises). How to read them: "Diagnosing a stalled upload" in
docs/management-app-plan.md. Then, by symptom:
- "could not be put into update mode" / "not connected": the keyboard sleeps or the right half
  is off. Ask the user to press a key (or switch the half on), then re-run.
- A Bluetooth upload that lost its link or stalled is retried by the uploader (3 attempts, each
  from scratch: "Attempt N failed ..., starting over"). Both halves run the zmk-sofle bootloader
  (bootloader/README.md), which restarts in Bluetooth update mode when the link drops, also on
  battery. If all attempts fail, the half waits in Bluetooth update mode: run
  `.\scripts\flash-ble.ps1 -Half <half> -InUpdateMode` again.
- A half on USB that shows a NICENANO drive (USB update failed, or it did not start the new
  image): copy its `.uf2` onto the drive (`Copy-Item firmware\eyelash_sofle_studio_leftt.uf2 E:\`;
  the drive disappearing means it is done, a copy error at the very end is normal), then check
  with `sofle info`. A left half on USB with erased firmware that keeps advertising instead
  (restarted in Bluetooth mode): upload over Bluetooth as above, or double-press reset for the
  drive.
- A dark half on battery: switch it off and on. Without valid firmware it then waits in
  Bluetooth update mode (zmk-sofle bootloader): `flash-ble.ps1 -Half <half> -InUpdateMode`.
- "wrong half": `%LOCALAPPDATA%\zmk-sofle\ble-halves.txt` maps each half's bootloader address.

Known issues (causes and numbers in bootloader/README.md):
- The stock bootloader dropped the link during the erase (about 1 in 8), reset at the start of the
  image (1M PHY), overran its buffers on a fast link, and could only be recovered by USB after a
  drop. All four are fixed in the zmk-sofle bootloader (30 of 30 soak runs, no retry needed).
  The erase takes 12-13 s now (no deliberate radio silence), the image 9-11 s.
- Upload time can double (one packet per connection event, receipts >= 115 ms), most likely when
  Windows shares its radio with another Bluetooth LE device in use (the mouse); not proven. The
  uploader then asks Windows for a new slot ("Slow link ..."), at most twice.
- Once (1 of 7, stock bootloader), a left-half image that validated and was activated did not
  start: the half came up in its USB bootloader with the image intact in flash. Cause unknown.
  Investigate if it recurs: keep its logs and the drive's CURRENT.UF2.

Tools for an investigation: `update.ps1 -Repeat N` (soak test, stops at the first failure, with
a summary), `update.ps1 -Half left -ForceBluetooth` (Bluetooth although the left half is on USB),
and the uploader's environment switches `ZMK_SOFLE_DFU_DROP_TEST=erasing|image` (simulated link
loss), `ZMK_SOFLE_DFU_PROBE=1` (radio silence during the erase), `ZMK_SOFLE_DFU_NO_REANCHOR=1`.

## Flashing manually

Bluetooth, when update.ps1 cannot reach the keyboard or the firmware predates `update-mode`:

```powershell
.\scripts\flash-ble.ps1              # left, then right
.\scripts\flash-ble.ps1 -Half right
```

The user puts each half into Bluetooth update mode: hold both layer thumbs (right one first,
otherwise the right thumb types "[" on layer 1), then press "1" (left half) or "0" (right half)
on the system layer. The script finds the half, checks it is the expected one and uploads in
about 20–25 s. The right half's USB cable must be out; the left half may be plugged in.

USB (`.\scripts\flash.ps1`, double-press reset or the "`" / Backspace corner keys on the system
layer) is the fallback: for a half that does not boot, the settings reset (`-Half reset`), or a
bootloader update: `.\scripts\build-bootloader.ps1`, then copy
`firmware\bootloader\update-nice_nano_bootloader-<ver>_nosd.uf2` onto the NICENANO drive (the
firmware stays; how to check the version: bootloader/README.md).
flash.ps1 refuses to start while a drive is already there; then copy the `.uf2` by hand.

## How the Bluetooth update works, in case it needs changing

- `&ble_dfu` (keymap) is `zmk,behavior-reset` with `magic = <0xA8>`: it writes 0xA8 to GPREGRET
  and reboots, which starts the Adafruit bootloader's Bluetooth (legacy Nordic) DFU. The `magic`
  property is a local addition to `zmk/app/src/behaviors/behavior_reset.c`. The update-mode
  command finds `&ble_dfu` and `&bootloader` by devicetree (magic / bootloader flag), not by name.
- `scripts/BleDfu.cs` is the uploader, compiled on first use by flash-ble.ps1 with the .NET
  Framework `csc.exe` that ships with Windows (C# 5, only System32 `.winmd` references, nothing
  downloaded). It uses the Windows Bluetooth stack directly. An attempt fails at the first
  disconnect (the bootloader's update session is gone then, although Windows reconnects by
  itself); the uploader then releases every GATT object (otherwise Windows keeps the link and the
  bootloader never notices), waits for the half to advertise again and starts over.
- The bootloader is ours: Adafruit 0.11.0 plus `bootloader/sofle-ble-dfu-recovery.patch`, built
  by `scripts/build-bootloader.ps1` with upstream's compiler. Its README lists what each change
  fixes and what was tried and ruled out; read it before changing the erase, the link or the
  receipts.
- Link parameters: Windows offers only presets (Balanced 30–60 ms / 4 s, ThroughputOptimized
  15 ms / 2 s, PowerOptimized 90–180 ms / 6 s); `RequestLink` switches and waits until the
  timeout is in effect.
- Speed needs Adafruit bootloader 0.10.0+ (both halves run 0.11.0): 244-byte packets, 8 per
  receipt. On older bootloaders the uploader falls back to 20-byte packets (about 4 KB/s); it
  reads the version from the bootloader's Device Information service. The limits come from the
  bootloader source; see the comment at `ImagePacketSize` in BleDfu.cs before tuning packet size
  or receipts (more than 8 packets per receipt can overflow the bootloader's 16 buffers).
- flash-ble.ps1 runs the uploader with `$ErrorActionPreference = "Continue"`: with "Stop",
  Windows PowerShell 5.1 kills a native program at its first stderr line when output is
  redirected.
