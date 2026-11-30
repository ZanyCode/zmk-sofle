<#
.SYNOPSIS
Updates both keyboard halves without touching the keyboard: over USB where a half is plugged
into this PC, over Bluetooth otherwise.

.DESCRIPTION
Run .\scripts\build.ps1 first. For each half (the right one first, since it is reached through
the left one) the script asks the keyboard to restart that half into a bootloader mode
(sofle update-mode, see zmk.device.Request.enter_update_mode), chosen by this PC:
- the left half, when Windows sees it as a USB device (plugged into this PC): the USB
  bootloader, whose NICENANO drive gets the .uf2;
- otherwise Bluetooth update mode, and flash-ble.ps1 uploads the .zip.
The choice has to be made before the reset: in Bluetooth mode the bootloader shows no drive,
and a Bluetooth upload stalls while the half is on USB. The right half's firmware is not
visible on USB, so it always goes over Bluetooth: unplug its cable before updating.
At the end it reads both halves' firmware commits back and compares them with this checkout.

Needs firmware with the update-mode command; older firmware is updated once with flash-ble.ps1
and the key combination. Both halves must be awake: after an hour without use they sleep until
a key is pressed. The script waits a minute for that.

Logs: %LOCALAPPDATA%\zmk-sofle\logs\update-<time>.log has this run (keyboard status before each
half, the USB decision, timings, results); each Bluetooth upload has its own ble-*.log (see
BleDfu.cs), and a failed one's post-mortem is copied into the update log. -Repeat runs the whole
update several times in a row, to reproduce a rare stall; it stops at the first failure.

.EXAMPLE
.\scripts\update.ps1                # right half, then left half
.\scripts\update.ps1 -Half left     # keymap changes only need the left half
.\scripts\update.ps1 -Repeat 10     # soak test: ten updates in a row, with a summary
.\scripts\update.ps1 -Half left -ForceBluetooth   # reproduce the stall on USB (see the logs)
#>
param(
    [ValidateSet("both", "left", "right")]
    [string]$Half = "both",
    # Runs of the whole update, one after the other (a soak test); stops at the first failure.
    [ValidateRange(1, 1000)]
    [int]$Repeat = 1,
    # Bluetooth even for a left half on USB: reproduces the stall seen there (diagnosis only;
    # the half then hangs in its bootloader until it is reset or unplugged).
    [switch]$ForceBluetooth,
    # How long to wait for the NICENANO drive after a USB reset.
    [int]$DriveWaitSeconds = 30,
    # How long to wait for the keyboard (and the right half) to answer.
    [int]$ConnectSeconds = 60
)

$ErrorActionPreference = "Stop"
$repo = Split-Path -Parent $PSScriptRoot
$firmware = Join-Path $repo "firmware"
$files = @{
    left  = @{ uf2 = "eyelash_sofle_studio_leftt.uf2"; zip = "eyelash_sofle_studio_leftt.zip" }
    right = @{ uf2 = "eyelash_sofle_right-zmk.uf2"; zip = "eyelash_sofle_right-zmk.zip" }
}
$logDir = Join-Path $env:LOCALAPPDATA "zmk-sofle\logs"
New-Item -ItemType Directory -Force $logDir | Out-Null
$sessionLog = Join-Path $logDir ("update-" + (Get-Date -Format "yyyyMMdd-HHmmss") + ".log")
Get-ChildItem $logDir -Filter "update-*.log" | Sort-Object LastWriteTime -Descending | Select-Object -Skip 49 |
    Remove-Item -Force -Confirm:$false

# To the log only. Shared access, so the log can be read (or tailed) during a run; logging
# retries briefly and never fails the update (a locked log once aborted a soak run).
function Write-Log([string]$Message) {
    $line = "{0}  {1}`r`n" -f (Get-Date -Format "HH:mm:ss.fff"), $Message
    $bytes = [System.Text.Encoding]::UTF8.GetBytes($line)
    for ($attempt = 1; $attempt -le 5; $attempt++) {
        try {
            $stream = [System.IO.File]::Open($sessionLog, [System.IO.FileMode]::Append, [System.IO.FileAccess]::Write,
                                             [System.IO.FileShare]::ReadWrite -bor [System.IO.FileShare]::Delete)
            try { $stream.Write($bytes, 0, $bytes.Length) } finally { $stream.Dispose() }
            return
        } catch {
            Start-Sleep -Milliseconds 50
        }
    }
}

# To the console and the log.
function Say([string]$Message, [string]$Color = "") {
    if ($Color) { Write-Host $Message -ForegroundColor $Color } else { Write-Host $Message }
    Write-Log "> $Message"
}

function Get-Cli {
    $ErrorActionPreference = "Continue"  # native stderr must not throw (Windows PowerShell 5.1)
    # Built into a fixed folder so the running management app does not lock it.
    $out = Join-Path $env:LOCALAPPDATA "zmk-sofle\cli"
    $output = & dotnet build (Join-Path $repo "app\SofleManager.Cli") -c Release -o $out -v q -nologo 2>&1
    if ($LASTEXITCODE -ne 0) {
        $output | Write-Host
        throw "Building the sofle command line tool failed."
    }
    return Join-Path $out "sofle.exe"
}

# Runs the sofle tool; returns its exit code and output lines (stderr included).
function Invoke-Cli([string[]]$Arguments) {
    $ErrorActionPreference = "Continue"
    $output = & $cli @Arguments 2>&1 | ForEach-Object { "$_" }
    return @{ code = $LASTEXITCODE; output = @($output) }
}

function Get-Uf2Drives {
    [System.IO.DriveInfo]::GetDrives() |
        Where-Object { $_.IsReady -and (Test-Path (Join-Path $_.RootDirectory "INFO_UF2.TXT")) } |
        ForEach-Object { $_.Name }
}

function Wait-For([scriptblock]$Condition, [int]$Seconds) {
    $deadline = (Get-Date).AddSeconds($Seconds)
    while ((Get-Date) -lt $deadline) {
        $result = & $Condition
        if ($result) { return $result }
        Start-Sleep -Milliseconds 500
    }
    return $null
}

# The left half's firmware shows up as a USB device (ZMK's VID/PID) when it is plugged into
# this PC. The right half's firmware has no USB connection, so this PC cannot see it on USB.
function Test-LeftOnUsb {
    $devices = @(Get-PnpDevice -PresentOnly -InstanceId "USB\VID_1D50&PID_615E*" -ErrorAction SilentlyContinue)
    Write-Log ("ZMK USB devices present: " + $(if ($devices.Count) { ($devices | ForEach-Object { "$($_.FriendlyName) [$($_.Status)]" }) -join ", " } else { "none" }))
    return $devices.Count -gt 0
}

# Once per run: what could matter for a stall later.
function Write-Environment {
    Write-Log "update.ps1 -Half $Half -Repeat $Repeat$(if ($ForceBluetooth) { ' -ForceBluetooth' })"
    Write-Log ("checkout " + (git -C $repo rev-parse --short=12 HEAD) + $(if (git -C $repo status --porcelain) { " (uncommitted changes)" } else { "" }))
    foreach ($h in "left", "right") {
        foreach ($kind in "uf2", "zip") {
            $f = Get-Item (Join-Path $firmware $files[$h].$kind) -ErrorAction SilentlyContinue
            if ($f) { Write-Log ("firmware {0}: {1} bytes, built {2:yyyy-MM-dd HH:mm:ss}" -f $f.Name, $f.Length, $f.LastWriteTime) }
        }
    }
    try {
        Get-PnpDevice -Class Bluetooth -PresentOnly -ErrorAction Stop |
            Where-Object { $_.InstanceId -like "USB\*" -or $_.InstanceId -like "PCI\*" } |
            ForEach-Object {
                $version = (Get-PnpDeviceProperty -InstanceId $_.InstanceId -KeyName DEVPKEY_Device_DriverVersion -ErrorAction SilentlyContinue).Data
                Write-Log "Bluetooth adapter: $($_.FriendlyName), driver $version, $($_.Status)"
            }
    } catch {
        Write-Log "Bluetooth adapter: unknown ($($_.Exception.Message))"
    }
    $power = Get-CimInstance -ClassName Win32_Battery -ErrorAction SilentlyContinue
    if ($power) { Write-Log "PC battery: $($power.EstimatedChargeRemaining) %, status $($power.BatteryStatus)" }
}

function Write-KeyboardStatus {
    $status = Invoke-Cli @("status")
    Write-Log ("keyboard status (exit $($status.code)): " + ($status.output -join " | "))
}

function Enter-UpdateMode([string]$Which, [bool]$ToUsb) {
    $deadline = (Get-Date).AddSeconds($ConnectSeconds)
    $hinted = $false
    while ($true) {
        $modeArgs = @("update-mode", $Which) + $(if ($ToUsb) { @("--to-usb") } else { @() })
        $result = Invoke-Cli $modeArgs
        Write-Log ("sofle $($modeArgs -join ' '): exit $($result.code): " + ($result.output -join " | "))
        if ($result.code -eq 0) { return }
        if ($result.code -eq 5) { throw "$($result.output) Update it once with .\scripts\flash-ble.ps1 and the key combination." }
        if ((Get-Date) -gt $deadline) { throw "The $Which half could not be put into update mode: $($result.output)" }
        if (-not $hinted) {
            Say "Waiting for the keyboard: $($result.output | Select-Object -Last 1) Press a key to wake it if it sleeps." "Yellow"
            $hinted = $true
        }
        Start-Sleep -Seconds 2
    }
}

function Copy-Uf2([string]$Drive, [string]$File) {
    try {
        Copy-Item $File $Drive
    } catch {
        # The bootloader restarts as soon as the image is written, which can make the copy
        # report an error at the very end. Only a drive that is still there means it failed.
        Write-Log "copy reported: $($_.Exception.Message)"
        Start-Sleep -Seconds 2
        if ((Get-Uf2Drives) -contains $Drive) { throw }
    }
    if (-not (Wait-For { -not ((Get-Uf2Drives) -contains $Drive) } 30)) {
        throw "The drive $Drive did not disappear; the copy may not have worked."
    }
}

# The uploader logs written since $Since, newest last.
function Get-BleLogs([datetime]$Since) {
    @(Get-ChildItem $logDir -Filter "ble-*.log" | Where-Object { $_.LastWriteTime -ge $Since } | Sort-Object LastWriteTime)
}

function Update-Half([string]$Which) {
    $uf2 = Join-Path $firmware $files[$Which].uf2
    $zip = Join-Path $firmware $files[$Which].zip
    foreach ($f in $uf2, $zip) {
        if (-not (Test-Path $f)) { throw "$f not found. Run .\scripts\build.ps1 first." }
    }

    Say ""
    Say "== $Which half" "Cyan"
    Write-KeyboardStatus
    # The bootloader takes either a USB copy or a Bluetooth upload, chosen at the reset: in
    # Bluetooth mode it shows no drive, and a Bluetooth upload stalls while the half is on USB.
    $toUsb = $Which -eq "left" -and (Test-LeftOnUsb) -and -not $ForceBluetooth
    Write-Log "decision: $(if ($toUsb) { 'USB bootloader' } else { 'Bluetooth update mode' })"
    $before = @(Get-Uf2Drives)
    $started = Get-Date
    Enter-UpdateMode $Which $toUsb

    if ($toUsb) {
        $drive = Wait-For { Get-Uf2Drives | Where-Object { $before -notcontains $_ } | Select-Object -First 1 } $DriveWaitSeconds
        if (-not $drive) {
            throw "The $Which half restarted into its USB bootloader, but no NICENANO drive appeared within $DriveWaitSeconds s. Copy $uf2 onto it by hand."
        }
        Write-Log ("drive {0} appeared after {1:0.0} s: {2}" -f $drive, ((Get-Date) - $started).TotalSeconds,
                   ((Get-Content (Join-Path $drive "INFO_UF2.TXT") -ErrorAction SilentlyContinue) -join " | "))
        Say "Plugged in by USB: copying $(Split-Path -Leaf $uf2) to $drive ..."
        Copy-Uf2 $drive $uf2
        Say "Done: the $Which half restarted with the new firmware." "Green"
    } else {
        Say "Uploading over Bluetooth ..."
        try {
            & (Join-Path $PSScriptRoot "flash-ble.ps1") -Half $Which -InUpdateMode
        } finally {
            foreach ($bleLog in Get-BleLogs $started) {
                Write-Log "uploader log: $($bleLog.FullName)"
            }
        }
    }
    Write-Log ("{0} half took {1:0.0} s" -f $Which, ((Get-Date) - $started).TotalSeconds)
}

# Both halves report the commit they were built from; compare the first 12 hex digits
# ("-dirty" depends on line endings in the build container). Returns true if both match.
function Test-Versions([string[]]$Halves) {
    $expected = (git -C $repo rev-parse --short=12 HEAD).Trim()
    Say ""
    Say "Checking the firmware versions ..."
    $info = Wait-For {
        $result = Invoke-Cli @("info", "--json")
        if ($result.code -ne 0) { return $null }
        $i = ($result.output | Select-Object -Last 1) | ConvertFrom-Json
        if ($Halves -contains "right" -and -not $i.right) { return $null }
        return $i
    } $ConnectSeconds
    if (-not $info) {
        Say "Could not read the versions back (keyboard or right half not answering)." "Yellow"
        return $false
    }
    $allOk = $true
    foreach ($h in $Halves) {
        $commit = $info.$h.commit
        $ok = $commit -and $commit.StartsWith($expected)
        $allOk = $allOk -and $ok
        Say ("  {0,-5} {1}{2}" -f $h, $commit, $(if ($ok) { "" } else { "  (this checkout: $expected)" })) $(if ($ok) { "Green" } else { "Yellow" })
    }
    return $allOk
}

$cli = Get-Cli
Write-Environment
$halves = switch ($Half) { "both" { "right", "left" } default { $Half } }
$results = @()
$failure = $null
for ($run = 1; $run -le $Repeat; $run++) {
    if ($Repeat -gt 1) { Say ""; Say "##### Run $run of $Repeat" "Magenta" }
    $runStarted = Get-Date
    try {
        foreach ($h in $halves) { Update-Half $h }
        $versionsOk = Test-Versions $halves
        $seconds = ((Get-Date) - $runStarted).TotalSeconds
        $results += [pscustomobject]@{ Run = $run; Result = $(if ($versionsOk) { "ok" } else { "versions?" }); Seconds = [int]$seconds }
        Write-Log ("run {0}: ok, {1:0} s, versions {2}" -f $run, $seconds, $(if ($versionsOk) { "match" } else { "not confirmed" }))
    } catch {
        $failure = $_
        $results += [pscustomobject]@{ Run = $run; Result = "FAILED"; Seconds = [int]((Get-Date) - $runStarted).TotalSeconds }
        Write-Log "run ${run}: FAILED: $($_.Exception.Message)"
        # The uploader's own view of the failure, so this log tells the whole story.
        foreach ($bleLog in Get-BleLogs $runStarted) {
            $lines = Get-Content $bleLog.FullName | Where-Object { $_ -match "post-mortem|FAILED|timeout|event:|> " }
            if ($lines) {
                Write-Log "--- from $($bleLog.Name):"
                $lines | ForEach-Object { Write-Log "    $_" }
            }
        }
        break
    }
}

if ($Repeat -gt 1) {
    Say ""
    Say ("Summary: {0} of {1} runs ok" -f @($results | Where-Object { $_.Result -eq "ok" }).Count, $results.Count)
    $results | Format-Table -AutoSize | Out-String | ForEach-Object { Write-Host $_; Write-Log $_ }
}
Say "Log: $sessionLog"
if ($failure) {
    Say "Uploader logs (with a post-mortem when a Bluetooth upload failed): $logDir\ble-*.log" "Yellow"
    throw $failure
}
