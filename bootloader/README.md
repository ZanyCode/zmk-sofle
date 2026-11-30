# zmk-sofle bootloader

The Adafruit nRF52 bootloader 0.11.0 for the nice!nano with `sofle-ble-dfu-recovery.patch`:
Bluetooth firmware updates that recover from a lost link without a USB cable, no deliberate
radio silence during the erase, no reset in the middle of the image, and flow control that holds
on a fast link. Both halves run it (`0.11.0-sofleN` in `INFO_UF2.TXT` on the NICENANO drive, and
"Bootloader 0.11.0-sofleN s140 6.1.1" in the uploader's output).

Investigated 2026-11-30 with the uploader's logs (`scripts/BleDfu.cs`), a read probe during the
erase, simulated link losses, and soaks of `update.ps1 -Half left -ForceBluetooth`. Numbers below
are from those runs; the SoftDevice and Windows sides are inferred from timings (no sniffer).

## What upstream 0.11.0 does, and what the patch changes

1. **Silent erase** (`SPEEDUP_FLASH_WRITES`). On START the bootloader sets a local connection
   latency of 50: its SoftDevice skips connection events while it erases bank 0 (one
   `sd_flash_page_erase` per 4 KB page, ~85 ms each, 72 pages for the left firmware). The
   SoftDevice caps it below half the supervision timeout (s140 `ble_gap.h`). Measured with reads
   during the erase (`ZMK_SOFLE_DFU_PROBE=1`): answers took up to **2.9 s** on Windows' 180 ms /
   6 s link (16 skipped events), every time. With Windows as the central the link dropped during
   the erase in about 1 of 8 uploads (incident 2026-11-30, and once more on a patched build with
   the switch still on). **Patch: switch off.** Reads then answer within 0.2-0.5 s; the erase takes
   12-13 s instead of 6 s (the flash gets less radio-free time). Result of the soak with it off:
   see "Verification".
2. **A lost link strands the half.** After a disconnect upstream re-advertises, but when the erase
   or a flash write completes it notifies the peer that is gone: `APP_ERROR_CHECK` resets, the
   application is erased, GPREGRET is 0, so the next boot is USB DFU only (dark on battery, a power
   cycle does not help). Legacy DFU has no resume. **Patch:** on a disconnect after START (not
   the reset after "activate") restart at once in Bluetooth update mode (GPREGRET 0xA8, like
   `&ble_dfu`); the half advertises again within about 1-3 s and the uploader starts over. And at
   boot, no valid application and no USB power: Bluetooth update mode instead of USB.
3. **Reset at the start of the image.** Upstream answers the central's data length update request
   with `APP_ERROR_CHECK(sd_ble_gap_data_length_update(...))`. That call can return BUSY (another
   link procedure running) or RESOURCES, and the chip resets: silent from the first image packets
   on, Windows reports the supervision timeout 2.0 s later, no receipt. Seen only on the 1M PHY,
   depending on timing: 11 of 11 attempts right after a lost-link restart, 1 of 1 with the read
   probe, 0 of 9 in a plain soak. Two earlier explanations were wrong and are kept here so nobody
   retries them: the compiler (sofle3 with upstream's Arm GCC 12.3.Rel1 failed the same way as the
   Zephyr SDK GCC 12.2 builds) and the latency switch (sofle2 with it on failed the same way).
   **Patch:** the answer is not fatal; the bootloader also requests the longest packets itself
   after connecting and after the PHY update (Nordic's examples do; upstream only answers).
4. **Receipts before flash.** A packet receipt was sent when the packets were *received*, not
   written. The 16 receive buffers (`HCI_RX_BUF_QUEUE_SIZE`) wait for flash, so on a link faster
   than the flash the uploader overran them: "code 6 (operation failed)" after a few batches.
   Hidden while Windows shared its radio with a mouse (see below); 3 of 3 attempts failed with the
   mouse off. **Patch:** receipts are sent from the flash-write callback, counting bytes written;
   one receipt every 8 packets of 16 buffers can then never overflow. 6 of 6 with the mouse off.

## Upload time (why it sometimes took twice as long)

Two modes, fixed for a whole connection: receipts of 8 packets in 20-70 ms (9-11 s for the left
firmware) or in 115-172 ms every time, from the first batch on (18-21 s: one 244-byte packet per
15 ms connection event). Not the PHY (both modes on 1M and 2M), not the bootloader version, not
the data length (still there with the bootloader requesting it). The receipt is sent on reception
in the builds that showed it, so the packets themselves took one event each to arrive: the link,
not the flash.

Most likely the PC's radio, shared with another Bluetooth LE device: Windows' controller fits our
connection's events between the other link's, where they land is decided at connect or at a
connection update, and some placements leave room for only one packet per event. Evidence: it
appeared in about half the uploads while the MX Ergo S mouse was connected and (probably) in use
(4 of 10, 2 of 3), never with the mouse off (0 of 9 connections), and never in a 30-run soak with
the mouse connected but (probably) idle. **Not proven:** the test with the mouse moving during
uploads was skipped. Windows gives an application no control over connection event length or
placement, so if this is the cause it cannot be fixed on the keyboard. The uploader works around
it: on the slow pattern (the last 4 receipts all >= 100 ms) it switches the link to Windows'
Balanced preset and back, which places it anew, at most twice per upload (`SlowLink` in
BleDfu.cs). Not yet seen in action (the pattern did not occur since it was added).

Rarely Windows also takes 0.3-0.7 s just to accept a batch of writes ("writes N ms" in the log),
seen in 1 of 6 runs; that is the PC, not the link.

## Verification (2026-11-30)

- sofle7, left half (on USB, forced Bluetooth), mouse connected, read probe on: **30 of 30**
  updates, no retry, no link drop; erase 12-13 s, longest silence during the erase 0.35-0.53 s,
  upload 9-11 s (receipts 22-111 ms).
- sofle7 with the mouse off: 6 of 6 (uploads 9-15 s, faster link, no overflow).
- Erase drops with the latency switch off: none in about 40 erases (sofle6/7). With it on: 3 of
  22 on the stock bootloader and 1 more on sofle3. At 1 in 8, 0 of 40 by chance is about 0.5 %.
- Recovery from a lost link (`ZMK_SOFLE_DFU_DROP_TEST=erasing`): the half advertises again 1-3 s
  later and the next attempt completes; left on USB (several runs), right on battery (sofle7,
  `update.ps1`). Also halfway through the image (`=image`, sofle7, left). One real drop (sofle3,
  9.5 s into the erase) recovered the same way.
- Normal path: `update.ps1` for both halves (right over Bluetooth on battery, left over USB),
  twice, versions read back.
- Not verified: the left half over Bluetooth with its cable out; the boot rule "no valid
  application and no USB power" on its own (every recovery so far came through GPREGRET 0xA8).

## Build

```powershell
.\scripts\build-bootloader.ps1
```

Runs `build.sh` in the ZMK build image: clones upstream at the pinned tag and commit, the
submodules it needs, applies the patch, builds with Arm GNU Toolchain 12.3.Rel1 (what upstream
releases use; downloaded once into the Docker volume `zmk-sofle-bootloader-toolchain`, SHA-256
checked) and writes to `firmware\bootloader\`:
- `update-nice_nano_bootloader-<version>_nosd.uf2`: replaces the bootloader when copied onto the
  NICENANO drive; the firmware stays (the half restarts into it);
- `nice_nano_bootloader-<version>_nosd.hex`: for an SWD programmer.

Bump `VERSION` in `build.sh` with every change of the patch. To change the patch: clone upstream
at the tag (`git -c core.autocrlf=false clone`), apply it, edit, and write it back with
`git -c core.autocrlf=false diff > bootloader/sofle-ble-dfu-recovery.patch`;
`dfu_transport_ble.c` has CRLF line endings upstream, `main.c` LF, and the patch keeps them.

## Install (per half, USB cable in)

```powershell
& "$env:LOCALAPPDATA\zmk-sofle\cli\sofle.exe" update-mode left --to-usb   # or: right --to-usb
Copy-Item firmware\bootloader\update-nice_nano_bootloader-<version>_nosd.uf2 E:\
```

The drive disappears, the half restarts with its firmware after about 10 s. To check, enter the
USB bootloader again, read `E:\INFO_UF2.TXT` ("UF2 Bootloader 0.11.0-sofleN"), and copy the half's
firmware `.uf2` onto the drive to leave it. The right half's firmware has no USB, but its
bootloader does: plug its cable in for this step only.

## Recovery after a failed Bluetooth update

The uploader retries by itself (3 attempts, each from scratch). If all fail:
- The half is in Bluetooth update mode (it restarts there after every lost link): run
  `.\scripts\flash-ble.ps1 -Half <half> -InUpdateMode` again.
- After a power cycle without USB and without valid firmware it also waits in Bluetooth update
  mode.
- A half on USB whose application is erased and that was restarted by the patch (GPREGRET 0xA8)
  stays in Bluetooth mode, also after the 6-minute DFU timeout. For the NICENANO drive instead:
  double-press reset, or unplug it and switch it off and on (clears GPREGRET), then plug it in.

## Test switches (uploader)

- `ZMK_SOFLE_DFU_DROP_TEST=erasing|image`: the first attempt lets go of the link 2 s into the erase
  or half way through the image, as if it had dropped.
- `ZMK_SOFLE_DFU_PROBE=1`: reads during the erase, logs the answer times (the silence).
- `ZMK_SOFLE_DFU_NO_REANCHOR=1`: no new slot on a slow link (for comparison).
