<#
.SYNOPSIS
Builds the firmware locally in Docker, the same targets as build.yaml / GitHub Actions.

.DESCRIPTION
Needs Docker Desktop. The first run downloads ZMK, Zephyr and the toolchain image
(a few GB, about 10 minutes). After that, rebuilds take seconds to a minute.
The .uf2 files are written to firmware\.

.EXAMPLE
.\scripts\build.ps1                      # all targets
.\scripts\build.ps1 -Target studio_leftt # only entries whose artifact name contains "studio_leftt"
.\scripts\build.ps1 -Pristine            # clean rebuild
.\scripts\build.ps1 -ZmkSource ..\zmk    # build against a local ZMK checkout (its current branch)
#>
param(
    [string]$Target = "",
    [switch]$Pristine,
    [switch]$Update,
    [string]$ZmkSource = ""
)

$ErrorActionPreference = "Stop"
$repo = Split-Path -Parent $PSScriptRoot
# Keep in step with the ZMK revision in config/west.yml (Zephyr 4.1).
$image = "zmkfirmware/zmk-build-arm:4.1-branch"

$dockerArgs = @(
    "run", "--rm",
    "-v", "zmk-sofle-ws:/ws",
    "-v", "${repo}:/repo",
    "-e", "TARGET=$Target",
    "-e", "PRISTINE=$([int]$Pristine.IsPresent)",
    "-e", "FORCE_UPDATE=$([int]$Update.IsPresent)"
)
if ($ZmkSource) {
    $zmkPath = (Resolve-Path $ZmkSource).Path
    $dockerArgs += @("-v", "${zmkPath}:/zmk-src:ro")
}
$dockerArgs += @($image, "bash", "/repo/scripts/build.sh")

# Docker and west write progress to stderr. With "Stop", Windows PowerShell would treat
# that as a terminating error whenever output is redirected, so judge by exit code only.
$ErrorActionPreference = "Continue"
& docker @dockerArgs
$exitCode = $LASTEXITCODE
$ErrorActionPreference = "Stop"
if ($exitCode -ne 0) {
    throw "Build failed (docker exit code $exitCode)."
}
Get-ChildItem (Join-Path $repo "firmware") -Filter *.uf2 |
    Sort-Object LastWriteTime -Descending |
    Format-Table Name, LastWriteTime, @{ Name = "KB"; Expression = { [int]($_.Length / 1KB) } }
