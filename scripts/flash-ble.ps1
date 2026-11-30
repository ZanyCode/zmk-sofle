<#
.SYNOPSIS
Updates a keyboard half over Bluetooth from this PC, without a USB cable.

.DESCRIPTION
Run .\scripts\build.ps1 first: next to each .uf2 it writes a .zip update package.

To put a half into Bluetooth update mode, hold both layer thumb keys (right one first) and press
that half's second top-row key from the outside: 1 on the left half, 0 on the right (system layer). The half disconnects and
reboots into its bootloader, which waits for an upload until you power it off and on. The
script then finds it, uploads the firmware and the half restarts with it. Update one half at
a time.

Both halves look the same in update mode. The first time each half is found, the script asks
which half it is and remembers its address in %LOCALAPPDATA%\zmk-sofle\ble-halves.txt; after
that it refuses to upload left firmware to the right half and vice versa (-Package skips this).

Speed depends on the bootloader: from Adafruit bootloader 0.10.0 on, about 25 KB/s (10 s per
half); older ones only take 20-byte packets, about 4 KB/s. To update the bootloader, copy
update-nice_nano_bootloader-<version>_nosd.uf2 (Adafruit_nRF52_Bootloader releases on GitHub)
onto the NICENANO drive, then flash the firmware again by USB.

The uploader (scripts\BleDfu.cs) is compiled on first use with the .NET Framework compiler
that comes with Windows; nothing is downloaded.

Without touching the keyboard: .\scripts\update.ps1 puts the halves into update mode itself.

.EXAMPLE
.\scripts\flash-ble.ps1                  # left half, then right half
.\scripts\flash-ble.ps1 -Half right
.\scripts\flash-ble.ps1 -Package .\firmware\old.zip
.\scripts\flash-ble.ps1 -Half left -PacketSize 20   # small packets (~4 KB/s), if big ones stall
#>
param(
    [ValidateSet("both", "left", "right")]
    [string]$Half = "both",
    [string]$Package = "",
    [int]$TimeoutSeconds = 120,
    # Upload tuning, normally automatic (0) from the bootloader version: 244-byte packets,
    # 8 per receipt on bootloader 0.10.0+; 20-byte packets, 40 per receipt on older ones.
    # See ImagePacketSize in BleDfu.cs. If an upload stalls ("No answer ... packet receipt"),
    # try -PacketsPerReceipt 4, or -PacketSize 20 for the slow but proven way.
    [ValidateRange(0, 250)]
    [int]$PacketsPerReceipt = 0,
    [ValidateRange(0, 244)]
    [int]$PacketSize = 0,
    # The half is already in update mode (scripts\update.ps1 put it there): no instructions.
    [switch]$InUpdateMode
)

$ErrorActionPreference = "Stop"
$repo = Split-Path -Parent $PSScriptRoot

$packages = @{
    left  = "eyelash_sofle_studio_leftt.zip"
    right = "eyelash_sofle_right-zmk.zip"
}

function Get-Uploader {
    $source = Join-Path $PSScriptRoot "BleDfu.cs"
    $hash = (Get-FileHash $source -Algorithm SHA256).Hash.Substring(0, 12)
    $dir = Join-Path $env:LOCALAPPDATA "zmk-sofle"
    $exe = Join-Path $dir "BleDfu-$hash.exe"
    if (Test-Path $exe) {
        return $exe
    }

    New-Item -ItemType Directory -Force $dir | Out-Null
    $fw = [Runtime.InteropServices.RuntimeEnvironment]::GetRuntimeDirectory()
    $winmd = Join-Path $env:windir "System32\WinMetadata"
    $references = @(
        "$fw\System.Runtime.dll", "$fw\System.Threading.Tasks.dll",
        "$fw\System.Runtime.InteropServices.WindowsRuntime.dll",
        "$fw\System.IO.Compression.dll", "$fw\System.IO.Compression.FileSystem.dll",
        "$winmd\Windows.Foundation.winmd", "$winmd\Windows.Devices.winmd", "$winmd\Windows.Storage.winmd"
    ) | ForEach-Object { "-r:$_" }

    Write-Host "Compiling the Bluetooth uploader (first run only) ..."
    $output = & "$fw\csc.exe" -nologo -optimize "-out:$exe" @references $source 2>&1
    if ($LASTEXITCODE -ne 0) {
        $output | Write-Host
        throw "Compiling $source failed."
    }
    return $exe
}

function Send-Package([string]$Label, [string]$File, [string]$Which = "") {
    if (-not (Test-Path $File)) {
        throw "$File not found. Run .\scripts\build.ps1 first."
    }
    Write-Host ""
    if (-not $InUpdateMode) {
        Write-Host "== $Label" -ForegroundColor Cyan
        Write-Host "Put it into Bluetooth update mode: hold both layer thumbs (right one first) and press its"
        Write-Host "second key from the outside in the top row (1 on the left half, 0 on the right half)."
    }
    # The uploader checks that the half it finds is $Which ("-": no check, see BleDfu.cs).
    if (-not $Which) { $Which = "-" }
    # With "Stop", Windows PowerShell 5.1 turns the uploader's first stderr line into an error
    # and kills it when the caller redirects output (then no post-mortem and no log path).
    $ErrorActionPreference = "Continue"
    & $uploader (Resolve-Path $File).Path $TimeoutSeconds $Which $halvesFile $PacketsPerReceipt $PacketSize
    $ErrorActionPreference = "Stop"
    if ($LASTEXITCODE -eq 3) {
        throw "$Label was not updated: wrong half. A half in update mode stays there: power it off and on to leave."
    }
    if ($LASTEXITCODE -ne 0) {
        throw ("$Label was not updated. A half in update mode stays there. If the upload had not started, " +
               "run this again. If it stopped partway (or the bootloader reports 'invalid state'), the " +
               "bootloader must restart first: switch the half off and on with no USB cable in, put it " +
               "into update mode again if it starts normally, then run this again. Still failing: update " +
               "it over USB (.\scripts\flash.ps1).")
    }
    Write-Host "Done: $Label restarted with the new firmware." -ForegroundColor Green
}

$uploader = Get-Uploader
# Bluetooth address of each half in update mode, learned on its first update (one "ADDRESS=half" per line).
$halvesFile = Join-Path $env:LOCALAPPDATA "zmk-sofle\ble-halves.txt"

if ($Package) {
    Send-Package "Keyboard half" $Package
} else {
    $firmware = Join-Path $repo "firmware"
    if ($Half -in "both", "left") { Send-Package "Left half" (Join-Path $firmware $packages.left) "left" }
    if ($Half -in "both", "right") { Send-Package "Right half" (Join-Path $firmware $packages.right) "right" }
}
