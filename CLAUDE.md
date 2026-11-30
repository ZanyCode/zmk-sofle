# zmk-sofle

ZMK firmware for an Eyelash Sofle split keyboard (nRF52840, nice!nano-compatible). ZMK itself is
vendored in `zmk/` (git subtree with local changes), the board in `boards/eyelash/`, keymap and
config in `config/`. Build with scripts/build.ps1, update the keyboard with scripts/update.ps1
(unattended, see "Flashing" below).

## Ongoing work: management app

A Windows app (`app/`) that shows and edits the keyboard's whole configuration live, over our
own RPC protocol (`zmk/app/proto/`). Plan, decisions and **current progress** are in
`docs/management-app-plan.md`: read its Progress section first and keep it up to date.

## Build

`.\scripts\build.ps1` (Docker, `zmkfirmware/zmk-build-arm:4.1-branch`) builds every `build.yaml`
target into `firmware/`: a `.uf2` (USB) and a `.zip` (Bluetooth update package) per target.
`-Target <part of the artifact name>` builds one, `-Pristine` after removing a Kconfig/CMake
option (CMake caches `-DCONFIG_*` values). The Windows host has no Python; all Python runs in the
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
  management app may hold the COM port; the tool then uses Bluetooth, which works too.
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
- A half that is on USB and failed (stall, or it did not start the new image): within about
  30 s it shows a NICENANO drive (falls back to its USB bootloader). Copy its `.uf2` onto the
  drive (`Copy-Item firmware\eyelash_sofle_studio_leftt.uf2 E:\`; the drive disappearing means
  it is done, a copy error at the very end is normal), then check with `sofle info`.
- A half on battery that failed stays in its bootloader, often not advertising. The user must
  switch it off and on. If it then types normally, re-run update.ps1; if it stays dark it is
  waiting for an update: `.\scripts\flash-ble.ps1 -Half <half> -InUpdateMode`, or USB.
- "wrong half": `%LOCALAPPDATA%\zmk-sofle\ble-halves.txt` maps each half's bootloader address.

Known issues (details and numbers in the plan's Progress section, "Unattended firmware updates"):
- The bootloader can go silent for over 2 s while erasing; on the default 15 ms link (2 s
  supervision timeout) the link then dropped in about 1 of 5 left-half uploads. The uploader now
  uses Windows' PowerOptimized preset (6 s timeout) during the erase: no drop in 7 uploads since.
  A recurrence shows as "The Bluetooth link dropped N s into the erasing step".
- Once (1 of 7), a left-half image that validated and was activated did not start: the half came
  up in its USB bootloader with the image intact in flash. Cause unknown (bootloader valid flag,
  or its double-reset detection). Investigate if it recurs: keep its logs and the drive's
  CURRENT.UF2.
- Upload speed varies between about 10 s and 20 s per half (receipt times in the ble log).

Tools for an investigation: `update.ps1 -Repeat N` (soak test, stops at the first failure, with
a summary), `update.ps1 -Half left -ForceBluetooth` (Bluetooth although the left half is on USB).

## Flashing manually

Bluetooth, when update.ps1 cannot reach the keyboard or the firmware predates `update-mode`:

```powershell
.\scripts\flash-ble.ps1              # left, then right
.\scripts\flash-ble.ps1 -Half right
```

The user puts each half into Bluetooth update mode: hold both layer thumbs (right one first,
otherwise the right thumb types "[" on layer 1), then press "1" (left half) or "0" (right half)
on the system layer. The script finds the half, checks it is the expected one and uploads in
about 10–20 s. Do this with the half's USB cable out.

USB (`.\scripts\flash.ps1`, double-press reset or the "`" / Backspace corner keys on the system
layer) is the fallback: for a half that does not boot, the settings reset (`-Half reset`), or a
bootloader update (copy `update-nice_nano_bootloader-<ver>_nosd.uf2` from the
Adafruit_nRF52_Bootloader releases onto the NICENANO drive, then flash the firmware again).
flash.ps1 refuses to start while a drive is already there; then copy the `.uf2` by hand.

## How the Bluetooth update works, in case it needs changing

- `&ble_dfu` (keymap) is `zmk,behavior-reset` with `magic = <0xA8>`: it writes 0xA8 to GPREGRET
  and reboots, which starts the Adafruit bootloader's Bluetooth (legacy Nordic) DFU. The `magic`
  property is a local addition to `zmk/app/src/behaviors/behavior_reset.c`. The update-mode
  command finds `&ble_dfu` and `&bootloader` by devicetree (magic / bootloader flag), not by name.
- `scripts/BleDfu.cs` is the uploader, compiled on first use by flash-ble.ps1 with the .NET
  Framework `csc.exe` that ships with Windows (C# 5, only System32 `.winmd` references, nothing
  downloaded). It uses the Windows Bluetooth stack directly, and fails at the first disconnect
  (the bootloader's update session is gone then, although Windows reconnects by itself).
- Link parameters: Windows offers only presets (Balanced 30–60 ms / 4 s, ThroughputOptimized
  15 ms / 2 s, PowerOptimized 90–180 ms / 6 s); `RequestLink` switches and waits until the
  timeout is in effect.
- Speed needs Adafruit bootloader 0.10.0+ (both halves run 0.11.0): 244-byte packets, 8 per
  receipt. On older bootloaders the uploader falls back to 20-byte packets (about 4 KB/s); it
  reads the version from the bootloader's Device Information service. The limits come from the
  bootloader source; see the comment at `ImagePacketSize` in BleDfu.cs before tuning packet size
  or receipts (too many packets per receipt stalls the upload).
- flash-ble.ps1 runs the uploader with `$ErrorActionPreference = "Continue"`: with "Stop",
  Windows PowerShell 5.1 kills a native program at its first stderr line when output is
  redirected.
