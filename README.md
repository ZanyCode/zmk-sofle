- [Chinese](README.md)
- [English](README_EN.md)

# Update List

- 2024/12/21
  1. Added support for zmk-studio (just refresh the left hand to use).
- 2024/10/24
  1. Modified power supply mode to reduce power consumption.
  2. Fixed the automatic shut-off feature for RGB power supply.

> If your keyboard was updated before October 24, please update to the latest firmware.
> 
---
# Contact Me

For 3D printed model files or any issues and malfunctions with the keyboard, please contact 380465425@qq.com

# Building locally

Needs Docker Desktop. Builds the same targets as `build.yaml` / GitHub Actions and writes
the `.uf2` files to `firmware/`:

```powershell
.\scripts\build.ps1                       # all targets
.\scripts\build.ps1 -Target studio_leftt  # just the left half
```

ZMK itself lives in `zmk/` (upstream ZMK plus the battery text and battery underglow changes),
so keyboard and firmware changes go in the same commit. The first run downloads Zephyr 4.1, its
modules and the toolchain (a few GB, pinned in `zmk/app/west.yml`). Later runs are incremental.

# Updating ZMK

`zmk/` is a git subtree. To merge newer upstream ZMK into it:

```powershell
git subtree pull --prefix=zmk https://github.com/zmkfirmware/zmk.git main --squash
```

Resolve any conflicts with the local changes like a normal merge, then rebuild and test.

# Updating without touching the keyboard

```powershell
.\scripts\update.ps1                 # right half, then left half
.\scripts\update.ps1 -Half left      # keymap-only changes
```

The script asks the keyboard to restart each half into its bootloader. If the left half is
plugged into this PC, it goes into the USB bootloader and gets the `.uf2` copied onto its
NICENANO drive; otherwise a half goes into Bluetooth update mode and gets the `.zip`. The right
half always goes over Bluetooth (this PC cannot see it on USB), so unplug its cable first.
At the end it reads both halves' firmware commits back and compares them with the checkout.
Both halves must be awake: after an hour idle they sleep until a key is pressed. Needs firmware
with the update-mode command; older firmware is updated once the manual way below.

Logs of every run are in `%LOCALAPPDATA%\zmk-sofle\logs`. What to do when an update fails is in
CLAUDE.md ("When an update fails"); `-Repeat N` runs the update N times in a row as a test.

# Flashing over Bluetooth (manual)

```powershell
.\scripts\flash-ble.ps1              # left half, then right half
.\scripts\flash-ble.ps1 -Half left   # keymap-only changes
```

No cable needed. For each half, hold both layer thumb keys (the right one first) and press `1`
on the left half or `0` on the right half (system layer): the half reboots into its bootloader's
Bluetooth update mode, and the script finds it and uploads the `.zip` from `firmware/` (about
10 s per half). The first time it sees each half, it asks which half it is and then refuses to
put left firmware on the right half or vice versa.

This speed needs Adafruit bootloader 0.10.0 or newer (`INFO_UF2.TXT` on the bootloader drive
shows the version); older ones work too, at about a sixth of the speed. The uploader is compiled
on first use with the C# compiler that comes with Windows.

# Flashing over USB

```powershell
.\scripts\flash.ps1              # left half, then right half
.\scripts\flash.ps1 -Half left   # keymap-only changes
```

The script waits for a half in bootloader mode and copies the matching file. To enter bootloader
mode, hold both layer thumb keys (right one first) and press that half's top outer corner key,
or double-press the half's reset button. Put only one half into bootloader mode at a time.

To update the bootloader itself, copy `update-nice_nano_bootloader-<version>_nosd.uf2` from the
[Adafruit_nRF52_Bootloader releases](https://github.com/adafruit/Adafruit_nRF52_Bootloader/releases)
onto the bootloader drive, then flash the firmware again.

# Management app

`app/` holds a Windows app (Sofle Manager) that shows and changes the keyboard's whole
configuration live, without building firmware: keymap and knob, layers, hold-taps, mod-morphs,
macros, tap dances, sticky keys, caps word, combos, layer rules, the device settings from the
`.conf` (idle and sleep times, debounce, lighting limits, battery reading) and the Bluetooth
profiles. Changes work at once; Save keeps them on the keyboard (a firmware update keeps them too).

Needs the .NET 10 SDK, Node.js and the WebView2 runtime (part of Windows 11).

```powershell
cd app\web; npm install; cd ..\..          # once
dotnet run --project app\SofleManager       # builds the UI and opens the window
```

To have it always at hand: `.\scripts\install-app.ps1` builds a copy into
`%LOCALAPPDATA%\zmk-sofle\app`, starts it with Windows (in the tray, no window) and starts it now;
run it again after changing the app, `-Uninstall` removes it. The tray icon shows both halves'
batteries (tooltip: the levels; grey: not connected or right half away). Click it for the window,
right-click for Exit. Closing the window leaves the app in the tray.

The app connects by itself over Bluetooth as soon as Windows is connected to the keyboard, and
reads the batteries then and every 5 minutes (one small request; nothing keeps the keyboard
awake). Batteries show as voltage (app, tray tooltip, `sofle status`, the Battery Text key); the
rings, bars and Windows' battery level use the firmware's percentage, which follows a LiPo's
resting-voltage curve (`lithium_ion_mv_to_pct`, zmk/app/module/drivers/sensor/battery/battery_common.c):
4.20 V 100 %, 4.02 V 80 %, 3.84 V 50 %, 3.75 V 25 %, 3.69 V 10 %, 3.27 V 0 %. Each half
reads its battery once a minute while in use, the first time after idle once the battery bar is
over (the lit LEDs pull the voltage down). The window takes that connection over; for USB, plug the left half in and Connect. Its
log: `%LOCALAPPDATA%\zmk-sofle\logs\app.log`. Pages: Overview (battery,
versions, pressed keys and active layers live), Keymap, Behaviors, Macros, Combos & layer rules,
Device (profiles, power, typing, lighting, firmware).

- **Export** (Keymap and Device pages) writes the keyboard's state into
  `config/eyelash_sofle.keymap` and `config/eyelash_sofle.conf`, so a firmware build starts from
  what the keyboard does now. An unchanged keyboard leaves the files as they are.
- **Update** (Device page, or the link on the connect screen) builds this checkout and runs
  `scripts/update.ps1`, with its output in the window; the app reconnects afterwards.
- **Reset** deletes what the app saved on the keyboard; it then does what its firmware was built
  with.

For development: `npm run dev` in `app\web` shows the UI in a browser with sample data;
`dotnet run --project app\SofleManager -- --dev` loads that dev server in the window (hot reload).
The command line tool `sofle` (`app\SofleManager.Cli`, built by update.ps1 into
`%LOCALAPPDATA%\zmk-sofle\cli\sofle.exe`) talks to the keyboard the same way: `info`, `status`,
`keymap`, `live`, `settings`, `combos`, `behavior <label>`, `selftest` (every request once,
changes discarded), `snapshot`, `reset`. The plan, protocol decisions and progress are in
`docs/management-app-plan.md`.

`.\scripts\test-roundtrip.ps1` checks Export end to end (about 8 minutes, both halves updated twice):
it makes a change of every kind on the keyboard, exports, builds, updates, resets the keyboard and
checks the new firmware does the same; then it puts the committed files back on the keyboard.

# Sofle Keymap


<img src="keymap-drawer/eyelash_sofle.svg" >

