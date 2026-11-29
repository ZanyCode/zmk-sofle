<#
.SYNOPSIS
Builds the firmware locally in Docker, the same targets as build.yaml / GitHub Actions.

.DESCRIPTION
Needs Docker Desktop. ZMK comes from the zmk\ folder of this repository. Zephyr and its
modules are downloaded into a Docker volume on the first run (about 3 GB, roughly 10 minutes);
after that, rebuilds take seconds to a minute. The .uf2 files are written to firmware\.

.EXAMPLE
.\scripts\build.ps1                      # all targets
.\scripts\build.ps1 -Target studio_leftt # only entries whose artifact name contains "studio_leftt"
.\scripts\build.ps1 -Pristine            # clean rebuild
.\scripts\build.ps1 -Update              # re-run west update (normally automatic when zmk\app\west.yml changes)
#>
param(
    [string]$Target = "",
    [switch]$Pristine,
    [switch]$Update
)

$ErrorActionPreference = "Stop"
$repo = Split-Path -Parent $PSScriptRoot
# Keep in step with the Zephyr version in zmk\app\west.yml and .github\workflows\build.yml.
$image = "zmkfirmware/zmk-build-arm:4.1-branch"

$dockerArgs = @(
    "run", "--rm",
    "-v", "zmk-sofle-workspace:/ws",
    "-v", "${repo}:/repo",
    "-v", "${repo}\zmk:/ws/zmk:ro",
    "-e", "TARGET=$Target",
    "-e", "PRISTINE=$([int]$Pristine.IsPresent)",
    "-e", "FORCE_UPDATE=$([int]$Update.IsPresent)",
    $image, "bash", "/repo/scripts/build.sh"
)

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
