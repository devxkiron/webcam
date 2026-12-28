$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$androidDir = Join-Path $root "android"
$sdkDir = Join-Path $env:LOCALAPPDATA "Android\Sdk"

Write-Host "=== PhoneCam Android Build (No Android Studio Needed) ===" -ForegroundColor Cyan

# 1. Install JDK 17 if missing
if (-not (Get-Command java -ErrorAction SilentlyContinue)) {
    Write-Host "Installing OpenJDK 17..." -ForegroundColor Yellow
    winget install Microsoft.OpenJDK.17 --accept-package-agreements --accept-source-agreements
}

# 2. Download Gradle 8.7 if missing
$gradleExe = Get-Command gradle -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Source -ErrorAction SilentlyContinue
if (-not $gradleExe) {
    $gradleHome = Join-Path $env:LOCALAPPDATA "Gradle\gradle-8.7"
    $gradleBat = Join-Path $gradleHome "bin\gradle.bat"
    if (-not (Test-Path $gradleBat)) {
        Write-Host "Downloading Gradle 8.7 (~130 MB)..." -ForegroundColor Yellow
        $gZip = Join-Path $env:TEMP "gradle-8.7-bin.zip"
        $ProgressPreference = 'SilentlyContinue'
        Invoke-WebRequest -Uri "https://services.gradle.org/distributions/gradle-8.7-bin.zip" -OutFile $gZip
        $ProgressPreference = 'Continue'
        New-Item -ItemType Directory -Path (Join-Path $env:LOCALAPPDATA "Gradle") -Force | Out-Null
        Expand-Archive -Path $gZip -DestinationPath (Join-Path $env:LOCALAPPDATA "Gradle") -Force
        Remove-Item $gZip -Force -ErrorAction SilentlyContinue
    }
    $gradleExe = $gradleBat
}

# Refresh PATH
$env:Path = [System.Environment]::GetEnvironmentVariable("Path", "Machine") + ";" + [System.Environment]::GetEnvironmentVariable("Path", "User")

# 3. Install Android Command-Line Tools + SDK 34 if missing
$platform34 = Join-Path $sdkDir "platforms\android-34"
if (-not (Test-Path $platform34)) {
    $cmdlineLatest = Join-Path $sdkDir "cmdline-tools\latest"
    $sdkManager = Join-Path $cmdlineLatest "bin\sdkmanager.bat"

    if (-not (Test-Path $sdkManager)) {
        Write-Host "Downloading Android Command-Line Tools (~130 MB)..." -ForegroundColor Yellow
        $zipPath = Join-Path $env:TEMP "cmdline-tools.zip"
        Invoke-WebRequest -Uri "https://dl.google.com/android/repository/commandlinetools-win-11076708_latest.zip" -OutFile $zipPath

        $tempExtract = Join-Path $env:TEMP "cmdline-extract"
        if (Test-Path $tempExtract) { Remove-Item $tempExtract -Recurse -Force }
        Expand-Archive -Path $zipPath -DestinationPath $tempExtract -Force

        New-Item -ItemType Directory -Path (Join-Path $sdkDir "cmdline-tools") -Force | Out-Null
        if (Test-Path $cmdlineLatest) { Remove-Item $cmdlineLatest -Recurse -Force }
        Move-Item (Join-Path $tempExtract "cmdline-tools") $cmdlineLatest
        Remove-Item $zipPath, $tempExtract -Recurse -Force -ErrorAction SilentlyContinue
    }

    Write-Host "Installing Android SDK 34 & Build-Tools..." -ForegroundColor Yellow
    $env:ANDROID_HOME = $sdkDir
    $env:ANDROID_SDK_ROOT = $sdkDir
    "y`ny`ny`ny`ny`ny`ny`ny" | & $sdkManager --sdk_root=$sdkDir --licenses | Out-Null
    & $sdkManager --sdk_root=$sdkDir "platforms;android-34" "build-tools;34.0.0"
}

# Write local.properties for Gradle
$escapedSdk = $sdkDir -replace '\\', '\\'
Set-Content -Path (Join-Path $androidDir "local.properties") -Value "sdk.dir=$escapedSdk" -Encoding ASCII

# 4. Build APK
Write-Host "Building PhoneCam APK..." -ForegroundColor Cyan
Push-Location $androidDir
try {
    & $gradleExe assembleDebug
} finally {
    Pop-Location
}

$apkPath = Join-Path $androidDir "app\build\outputs\apk\debug\app-debug.apk"
if (Test-Path $apkPath) {
    Write-Host "`nAPK ready: $apkPath" -ForegroundColor Green

    $adb = Get-Command adb -ErrorAction SilentlyContinue
    if ($adb) {
        $devices = & adb devices | Select-String "\tdevice$"
        if ($devices) {
            Write-Host "Phone detected! Installing APK via ADB..." -ForegroundColor Cyan
            & adb install -r $apkPath
            Write-Host "Installed PhoneCam on your phone!" -ForegroundColor Green
        } else {
            Write-Host "Connect your phone with USB Debugging ON and run: adb install -r `"$apkPath`"" -ForegroundColor Yellow
        }
    }
}
