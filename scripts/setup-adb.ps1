$ErrorActionPreference = "Stop"

Write-Host "Checking connected Android devices..." -ForegroundColor Cyan
adb devices

Write-Host "Setting up USB TCP tunnel (port 19800)..." -ForegroundColor Cyan
adb forward tcp:19800 tcp:19800
Write-Host "USB tunnel active: PC 127.0.0.1:19800 -> Android 127.0.0.1:19800" -ForegroundColor Green
