<#
.SYNOPSIS
Builds the zmk-sofle bootloader (Adafruit nRF52 bootloader 0.11.0 + bootloader\sofle-ble-dfu-recovery.patch).

.DESCRIPTION
Runs bootloader\build.sh in the same Docker image as scripts\build.ps1. Downloads the upstream
source at the pinned tag (needs network), applies the patch and writes to firmware\bootloader\:
- update-nice_nano_bootloader-<version>_nosd.uf2: copy onto a half's NICENANO drive to replace its
  bootloader, then copy that half's firmware .uf2 onto the drive that appears again;
- nice_nano_bootloader-<version>_nosd.hex: for an SWD programmer.
Why the patch exists: bootloader\README.md.

.EXAMPLE
.\scripts\build-bootloader.ps1
#>
$ErrorActionPreference = "Stop"
$repo = Split-Path -Parent $PSScriptRoot
# Same image as scripts\build.ps1 (it has the ARM toolchain, make, git and Python).
$image = "zmkfirmware/zmk-build-arm:4.1-branch"

$ErrorActionPreference = "Continue"
# The Arm GNU toolchain (about 150 MB) is downloaded on the first run into this volume.
& docker run --rm -v "${repo}:/repo" -v "zmk-sofle-bootloader-toolchain:/toolchain" $image bash /repo/bootloader/build.sh
$exitCode = $LASTEXITCODE
$ErrorActionPreference = "Stop"
if ($exitCode -ne 0) {
    throw "Bootloader build failed (docker exit code $exitCode)."
}
Get-ChildItem (Join-Path $repo "firmware\bootloader") |
    Format-Table Name, LastWriteTime, @{ Name = "KB"; Expression = { [int]($_.Length / 1KB) } }
