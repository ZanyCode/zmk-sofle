<#
.SYNOPSIS
Copies the built firmware onto a keyboard half that is in bootloader mode.

.DESCRIPTION
Run .\scripts\build.ps1 first. For each half, the script waits until a UF2 bootloader
drive appears, copies that half's .uf2 onto it and waits for the half to restart.

To put a half into bootloader mode, connect it by USB, then either:
- hold both layer thumb keys and press that half's top outer corner key (system layer), or
- double-press the reset button on that half (needed on firmware without the key).

Only put one half into bootloader mode at a time: both halves look the same to Windows.

.EXAMPLE
.\scripts\flash.ps1               # left half, then right half
.\scripts\flash.ps1 -Half left    # keymap changes only need the left half
.\scripts\flash.ps1 -Half reset   # settings reset (flash each half with it, then normal firmware)
.\scripts\flash.ps1 -Firmware .\firmware\old-zephyr-3.5   # flash another folder, e.g. the old firmware
#>
param(
    [ValidateSet("both", "left", "right", "reset")]
    [string]$Half = "both",
    [string]$Firmware = "",
    [int]$TimeoutSeconds = 180
)

$ErrorActionPreference = "Stop"
$repo = Split-Path -Parent $PSScriptRoot
if (-not $Firmware) {
    $Firmware = Join-Path $repo "firmware"
}

$files = @{
    left  = "eyelash_sofle_studio_leftt.uf2"
    right = "eyelash_sofle_right-zmk.uf2"
    reset = "settings_reset-eyelash_sofle_leftt-zmk.uf2"
}

function Find-Uf2Drive {
    [System.IO.DriveInfo]::GetDrives() |
        Where-Object { $_.IsReady -and (Test-Path (Join-Path $_.RootDirectory "INFO_UF2.TXT")) } |
        Select-Object -First 1
}

function Wait-Until([scriptblock]$Condition, [string]$Failure) {
    $deadline = (Get-Date).AddSeconds($TimeoutSeconds)
    while (-not (& $Condition)) {
        if ((Get-Date) -gt $deadline) {
            throw $Failure
        }
        Start-Sleep -Milliseconds 500
    }
}

function Send-Firmware([string]$Label, [string]$FileName) {
    $file = Join-Path $Firmware $FileName
    if (-not (Test-Path $file)) {
        throw "$file not found. Run .\scripts\build.ps1 first."
    }
    if (Find-Uf2Drive) {
        throw "A bootloader drive is already connected. Unplug it or let it finish, then run this again."
    }

    Write-Host ""
    Write-Host "== $Label" -ForegroundColor Cyan
    Write-Host "Connect it by USB and put it into bootloader mode (system layer corner key, or double-press reset)."
    Wait-Until { Find-Uf2Drive } "No bootloader drive appeared within $TimeoutSeconds seconds."
    $drive = Find-Uf2Drive

    Write-Host "Found bootloader drive $($drive.Name), copying $FileName ..."
    try {
        Copy-Item $file $drive.RootDirectory.FullName
    } catch {
        # The bootloader restarts as soon as the image is written, which can make the copy
        # report an error at the very end. Only a drive that is still there means it failed.
        Start-Sleep -Seconds 2
        if (Find-Uf2Drive) {
            throw
        }
    }
    Wait-Until { -not (Find-Uf2Drive) } "The drive did not disappear; the copy may not have worked."
    Write-Host "Done: $Label restarted with the new firmware." -ForegroundColor Green
}

switch ($Half) {
    "left"  { Send-Firmware "Left half" $files.left }
    "right" { Send-Firmware "Right half" $files.right }
    "reset" {
        Send-Firmware "Settings reset: first half" $files.reset
        Send-Firmware "Settings reset: second half" $files.reset
        Write-Host "Now flash the normal firmware: .\scripts\flash.ps1" -ForegroundColor Yellow
    }
    "both"  {
        Send-Firmware "Left half" $files.left
        Send-Firmware "Right half" $files.right
    }
}
