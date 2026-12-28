param(
    [ValidateSet("Release", "Debug")]
    [string]$Configuration = "Release"
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$winDir = Join-Path $root "windows"
$nativeBuild = Join-Path $winDir "build-native"

Write-Host "1. Building C++ native libraries (PhoneCamVirtualCam.dll + PhoneCamDecoder.dll)..." -ForegroundColor Cyan
cmake -S $winDir -B $nativeBuild -A x64
cmake --build $nativeBuild --config $Configuration

$decoderDll = Join-Path $nativeBuild "PhoneCam.Decoder\$Configuration\PhoneCamDecoder.dll"
$vcamDll = Join-Path $nativeBuild "PhoneCam.VirtualCam\$Configuration\PhoneCamVirtualCam.dll"
$mfVcamDll = Join-Path $nativeBuild "PhoneCam.MFVirtualCam\$Configuration\PhoneCamMFVirtualCam.dll"

Write-Host "2. Building PhoneCam.Desktop (.NET 8 WPF)..." -ForegroundColor Cyan
$desktopProj = Join-Path $winDir "PhoneCam.Desktop\PhoneCam.Desktop.csproj"
dotnet build $desktopProj -c $Configuration -p:Platform=x64

$desktopOut = Join-Path $winDir "PhoneCam.Desktop\bin\x64\$Configuration\net8.0-windows"
if (-not (Test-Path $desktopOut)) {
    $desktopOut = Join-Path $winDir "PhoneCam.Desktop\bin\$Configuration\net8.0-windows"
}

Copy-Item $decoderDll -Destination $desktopOut -Force
Copy-Item $vcamDll -Destination $desktopOut -Force
Copy-Item $mfVcamDll -Destination $desktopOut -Force
Write-Host "Copied PhoneCamDecoder.dll, PhoneCamVirtualCam.dll, PhoneCamMFVirtualCam.dll -> $desktopOut" -ForegroundColor Green
Write-Host "Virtual Camera DLL: $vcamDll" -ForegroundColor Green
Write-Host "Next: Run scripts\register-vcam.ps1 as Administrator to register PhoneCam Virtual Camera." -ForegroundColor Yellow
