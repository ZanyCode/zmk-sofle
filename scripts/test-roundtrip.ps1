<#
.SYNOPSIS
Export round-trip test: what the management app exports builds into a firmware that does what
the keyboard did.

.DESCRIPTION
1. Checks that config\ has no uncommitted changes and that the keyboard holds nothing the files
   lack (an export of it would change nothing), so the test cannot lose anything.
2. Makes one change for each thing Export writes (sofle test-changes: a key, a layer name, a new
   layer, a hold-tap setting, a new macro and hold-tap, a combo, a layer rule, device settings)
   and saves it on the keyboard.
3. Exports keymap and .conf the way the app does (app\web\scripts\roundtrip.mjs), builds, updates
   both halves, resets the keyboard's saved settings (sofle reset) and compares: keys, layers,
   behaviors by their settings, combos, layer rules, device settings on both halves.
4. Puts config\ back (git), builds, updates and resets again, and checks the keyboard is as
   before. -KeepExport stops after step 3 and leaves the exported files and firmware in place.

Takes about 8 minutes (two builds and two updates). Snapshots, the exported files and a log are
kept in %LOCALAPPDATA%\zmk-sofle\roundtrip\<time>\. Needs what update.ps1 needs (both halves
awake, the right half's cable out) and Node (app\web with npm install done).

.EXAMPLE
.\scripts\test-roundtrip.ps1
.\scripts\test-roundtrip.ps1 -ForceBluetooth   # both halves over Bluetooth (development)
.\scripts\test-roundtrip.ps1 -KeepExport       # look at the exported files and the keyboard after
#>
param(
    [switch]$ForceBluetooth,
    [switch]$KeepExport
)

$ErrorActionPreference = "Stop"
$repo = Split-Path -Parent $PSScriptRoot
$roundtrip = Join-Path $repo "app\web\scripts\roundtrip.mjs"
$configFiles = @("config/eyelash_sofle.keymap", "config/eyelash_sofle.conf")
$runDir = Join-Path $env:LOCALAPPDATA ("zmk-sofle\roundtrip\" + (Get-Date -Format "yyyyMMdd-HHmmss"))
New-Item -ItemType Directory -Force $runDir | Out-Null
Start-Transcript -Path (Join-Path $runDir "run.log") | Out-Null

function Step([string]$Text) { Write-Host ""; Write-Host "== $Text" -ForegroundColor Cyan }

# Runs a native program (stderr must not throw in Windows PowerShell 5.1); returns its exit code.
function Run([string]$Exe, [string[]]$Arguments) {
    $ErrorActionPreference = "Continue"
    & $Exe @Arguments 2>&1 | ForEach-Object { "$_" } | Out-Host
    return $LASTEXITCODE
}
function Sofle([string[]]$Arguments) {
    $code = Run $cli $Arguments
    if ($code -ne 0) { throw "sofle $($Arguments -join ' ') failed (exit $code)." }
}
function Snapshot([string]$Name) {
    $file = Join-Path $runDir "$Name.json"
    Sofle @("snapshot", $file)
    return $file
}
function Script([string]$Name, [string[]]$Arguments) {
    $code = Run "powershell.exe" (@("-NoProfile", "-ExecutionPolicy", "Bypass", "-File", (Join-Path $PSScriptRoot $Name)) + $Arguments)
    if ($code -ne 0) { throw "$Name failed (exit $code)." }
}
function Flash([string]$What) {
    Step "Build ($What)"
    Script "build.ps1" @()
    Step "Update both halves ($What)"
    Script "update.ps1" $(if ($ForceBluetooth) { @("-ForceBluetooth") } else { @() })
    Step "Reset the keyboard's saved settings"
    Start-Sleep -Seconds 5  # the right half reconnects to the left one after its restart
    Sofle @("reset")
    Start-Sleep -Seconds 3  # the right half gets the reset device settings over the split link
}

$failed = $false
try {
    Step "Preconditions"
    $dirty = & git -C $repo status --porcelain -- $configFiles
    if ($dirty) { throw "config\ has uncommitted changes; commit or stash them first:`n$($dirty -join "`n")" }
    $ErrorActionPreference = "Continue"
    $out = Join-Path $env:LOCALAPPDATA "zmk-sofle\cli"
    $build = & dotnet build (Join-Path $repo "app\SofleManager.Cli") -c Release -o $out -v q -nologo 2>&1
    $ErrorActionPreference = "Stop"
    if ($LASTEXITCODE -ne 0) { $build | Out-Host; throw "Building the sofle command line tool failed." }
    $cli = Join-Path $out "sofle.exe"

    $s0 = Snapshot "0-before"
    if ((Get-Content $s0 -Raw | ConvertFrom-Json).unsaved) { throw "The keyboard has unsaved changes: save or discard them in the app first." }
    $code = Run "node" @($roundtrip, "export", $s0, "--dry-run")
    if ($code -eq 3) { throw "The keyboard holds changes the files do not have (see above). Export them in the app and commit, or reset the keyboard, then run this again." }
    if ($code -ne 0) { throw "roundtrip.mjs export --dry-run failed (exit $code)." }

    Step "Test changes on the keyboard"
    Sofle @("test-changes")
    $s1 = Snapshot "1-changed"

    Step "Export"
    if ((Run "node" @($roundtrip, "export", $s1)) -ne 0) { throw "Export failed." }
    foreach ($f in $configFiles) { Copy-Item (Join-Path $repo $f) (Join-Path $runDir ("exported-" + (Split-Path $f -Leaf))) }
    & git -C $repo --no-pager diff --stat -- $configFiles | Out-Host

    Flash "exported files"
    $s2 = Snapshot "2-exported-firmware"
    Step "Compare: keyboard with the test changes / firmware built from the export, after a reset"
    $same = (Run "node" @($roundtrip, "compare", $s1, $s2)) -eq 0
    if (-not $same) { $failed = $true }
    Write-Host $(if ($same) { "ROUND TRIP OK" } else { "ROUND TRIP FAILED" }) -ForegroundColor $(if ($same) { "Green" } else { "Red" })

    if ($KeepExport) {
        Write-Host "Kept: the exported files in config\ and that firmware on the keyboard. To go back: git checkout -- config, build, update, sofle reset." -ForegroundColor Yellow
    } else {
        Step "Back to the committed files"
        & git -C $repo checkout -- $configFiles
        Flash "committed files"
        $s3 = Snapshot "3-restored"
        Step "Compare: keyboard before the test / now"
        $restored = (Run "node" @($roundtrip, "compare", $s0, $s3)) -eq 0
        if (-not $restored) { $failed = $true }
        Write-Host $(if ($restored) { "RESTORED" } else { "NOT RESTORED: the keyboard differs from before the test" }) -ForegroundColor $(if ($restored) { "Green" } else { "Red" })
    }
} catch {
    $failed = $true
    Write-Host "STOPPED: $($_.Exception.Message)" -ForegroundColor Red
    if (& git -C $repo status --porcelain -- $configFiles) {
        Write-Host "config\ holds the exported files; git checkout -- config puts the committed ones back." -ForegroundColor Yellow
    }
} finally {
    Write-Host "Snapshots and log: $runDir"
    Stop-Transcript | Out-Null
}
if ($failed) { exit 1 }
