# zmk-sofle

ZMK firmware for an Eyelash Sofle split keyboard (nRF52840, nice!nano-compatible). ZMK itself is
vendored in `zmk/` (git subtree with local changes), the board in `boards/eyelash/`, keymap and
config in `config/`. See README.md for the build/flash commands.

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

## Flashing: use Bluetooth by default

Update the halves over Bluetooth from the PC, not over USB:

```powershell
.\scripts\flash-ble.ps1              # left, then right
.\scripts\flash-ble.ps1 -Half right
```

The user puts each half into Bluetooth update mode: hold both layer thumbs (right one first,
otherwise the right thumb types "[" on layer 1), then press "1" (left half) or "0" (right half)
on the system layer. The script finds the half, checks it is the expected one
(`%LOCALAPPDATA%\zmk-sofle\ble-halves.txt` remembers each half's address) and uploads in about
10 s per half. A half whose upload failed stays in update mode until powered off and on, so a
re-run just works.

How it works, in case it needs changing:
- `&ble_dfu` (keymap) is `zmk,behavior-reset` with `magic = <0xA8>`: it writes 0xA8 to GPREGRET
  and reboots, which starts the Adafruit bootloader's Bluetooth (legacy Nordic) DFU. The `magic`
  property is a local addition to `zmk/app/src/behaviors/behavior_reset.c`.
- `scripts/BleDfu.cs` is the uploader, compiled on first use by flash-ble.ps1 with the .NET
  Framework `csc.exe` that ships with Windows (C# 5, only System32 `.winmd` references, nothing
  downloaded). It uses the Windows Bluetooth stack directly.
- Speed needs Adafruit bootloader 0.10.0+ (both halves run 0.11.0): 244-byte packets, 8 per
  receipt, about 25 KB/s. On older bootloaders the uploader falls back to 20-byte packets
  (about 4 KB/s); it reads the version from the bootloader's Device Information service. The
  limits come from the bootloader source; see the comment at `ImagePacketSize` in BleDfu.cs
  before tuning packet size or receipts (too many packets per receipt stalls the upload).

USB (`.\scripts\flash.ps1`, double-press reset or the "`" / Backspace corner keys on the system
layer) is the fallback: for a half that does not boot, the settings reset (`-Half reset`), or a
bootloader update (copy `update-nice_nano_bootloader-<ver>_nosd.uf2` from the
Adafruit_nRF52_Bootloader releases onto the NICENANO drive, then flash the firmware again).
