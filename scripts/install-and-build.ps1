$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot

Write-Host "=== PhoneCam One-Time Setup & Build ===" -ForegroundColor Cyan

# 1. Install required tools via winget if missing
if (-not (Get-Command dotnet -ErrorAction SilentlyContinue)) {
    Write-Host "Installing .NET 8 SDK..." -ForegroundColor Yellow
    winget install Microsoft.DotNet.SDK.8 --accept-package-agreements --accept-source-agreements
}

if (-not (Get-Command cmake -ErrorAction SilentlyContinue)) {
    Write-Host "Installing CMake..." -ForegroundColor Yellow
    winget install Kitware.CMake --accept-package-agreements --accept-source-agreements
}

if (-not (Get-Command adb -ErrorAction SilentlyContinue)) {
    Write-Host "Installing Android Platform Tools (ADB)..." -ForegroundColor Yellow
    winget install Google.PlatformTools --accept-package-agreements --accept-source-agreements
}

$vsPath = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\2022\BuildTools"
$vsFull = "${env:ProgramFiles}\Microsoft Visual Studio\2022"
if (-not (Test-Path $vsPath) -and -not (Test-Path $vsFull)) {
    Write-Host "Installing Visual Studio 2022 C++ Build Tools..." -ForegroundColor Yellow
    winget install Microsoft.VisualStudio.2022.BuildTools --override "--wait --quiet --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended" --accept-package-agreements --accept-source-agreements
}

Write-Host "Installing VB-CABLE Virtual Audio Driver..." -ForegroundColor Yellow
winget install VB-Audio.Voicemeeter.VBCABLE --accept-package-agreements --accept-source-agreements 2>$null

Write-Host "`nBuilding Windows apps..." -ForegroundColor Cyan
& (Join-Path $PSScriptRoot "build-windows.ps1")

Write-Host "`nSetup complete! Now run scripts\register-vcam.ps1 as Administrator (or click 'Enable Virtual Camera' inside the app)." -ForegroundColor Green
