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

# Flashing

```powershell
.\scripts\flash.ps1              # left half, then right half
.\scripts\flash.ps1 -Half left   # keymap-only changes
```

The script waits for a half in bootloader mode and copies the matching file. To enter bootloader
mode, hold both layer thumb keys and press that half's top outer corner key, or double-press
the half's reset button. Put only one half into bootloader mode at a time.
ZMK comes from the `zephyr-4.1` branch of ZanyCode/zmk (see `config/west.yml`).

# Sofle Keymap


<img src="keymap-drawer/eyelash_sofle.svg" >

