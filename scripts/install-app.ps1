<#
.SYNOPSIS
Installs the management app for everyday use: a copy that starts with Windows, in the tray.

.DESCRIPTION
Builds app\SofleManager (Release) into %LOCALAPPDATA%\zmk-sofle\app, registers it to start at
sign-in (HKCU\...\Run, value "SofleManager", with --tray: icon only, no window) and starts it.
A copy of its own, so that building the app in the repo is not blocked by the running exe. Run
it again after changing the app to update the copy (it stops the running one first). It is told
the repo's path (--repo), for Export and the Update button.

-Uninstall stops it, removes the autostart entry and the copy.

.EXAMPLE
.\scripts\install-app.ps1
.\scripts\install-app.ps1 -Uninstall
#>
param([switch]$Uninstall)

$ErrorActionPreference = "Stop"
$repo = Split-Path -Parent $PSScriptRoot
$target = Join-Path $env:LOCALAPPDATA "zmk-sofle\app"
$exe = Join-Path $target "SofleManager.exe"
$runKey = "HKCU:\Software\Microsoft\Windows\CurrentVersion\Run"
$valueName = "SofleManager"

function Stop-Installed {
    $running = Get-Process SofleManager -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq $exe }
    foreach ($p in $running) {
        Write-Host "Stopping the running copy (process $($p.Id)) ..."
        $p.CloseMainWindow() | Out-Null
        Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue
        $p.WaitForExit(5000) | Out-Null
    }
}

if ($Uninstall) {
    Stop-Installed
    Remove-ItemProperty -Path $runKey -Name $valueName -ErrorAction SilentlyContinue
    if (Test-Path $target) { Remove-Item -Recurse -Force $target }
    Write-Host "Removed: autostart entry and $target." -ForegroundColor Green
    exit 0
}

Stop-Installed
Write-Host "Building into $target ..."
$ErrorActionPreference = "Continue"
$build = & dotnet build (Join-Path $repo "app\SofleManager") -c Release -o $target -v q -nologo 2>&1
$ErrorActionPreference = "Stop"
if ($LASTEXITCODE -ne 0) { $build | ForEach-Object { "$_" } | Out-Host; throw "Building the app failed." }

$command = "`"$exe`" --tray --repo `"$repo`""
Set-ItemProperty -Path $runKey -Name $valueName -Value $command
Write-Host "Autostart: $command"

Start-Process -FilePath $exe -ArgumentList @("--tray", "--repo", "`"$repo`"")
Write-Host "Started: the icon is in the notification area (maybe behind the ^ arrow; drag it onto the taskbar to keep it visible)." -ForegroundColor Green
