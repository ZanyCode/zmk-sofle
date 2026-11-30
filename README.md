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

# Sofle Keymap


<img src="keymap-drawer/eyelash_sofle.svg" >

