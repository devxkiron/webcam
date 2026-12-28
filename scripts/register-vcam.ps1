param(
    [switch]$Unregister,
    [ValidateSet("Release", "Debug")]
    [string]$Configuration = "Release"
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$dllPath = Join-Path $root "windows\build-native\PhoneCam.VirtualCam\$Configuration\PhoneCamVirtualCam.dll"

if (-not (Test-Path $dllPath)) {
    Write-Error "PhoneCamVirtualCam.dll not found at $dllPath. Run scripts\build-windows.ps1 first."
}

$principal = New-Object Security.Principal.WindowsPrincipal([Security.Principal.WindowsIdentity]::GetCurrent())
if (-not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    Write-Error "Please run this script in an Administrator PowerShell window."
}

if ($Unregister) {
    regsvr32 /u /s $dllPath
    Write-Host "Unregistered PhoneCam Virtual Camera." -ForegroundColor Yellow
} else {
    regsvr32 /s $dllPath
    Write-Host "Registered PhoneCam Virtual Camera ($dllPath)." -ForegroundColor Green
}
