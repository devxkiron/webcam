# PhoneCam (Android + Windows USB Webcam & Microphone)

Use your Android phone's camera and microphone on Windows over a USB cable — exposed system-wide to **Zoom, Microsoft Teams, Discord, OBS, and browsers** as **PhoneCam Virtual Camera** and a virtual microphone.

## Architecture

- **`android/`** — Native Android app (Kotlin):
  - Captures video via **Camera2 + `MediaCodec` H.264** hardware encoder (720p/1080p, 30/60fps).
  - Captures microphone audio via **`AudioRecord`** (48 kHz, 16-bit PCM mono).
  - Streams both over a single framed TCP socket (`127.0.0.1:19800`) inside a Foreground Service.
- **`windows/PhoneCam.VirtualCam/`** — Native C++ DirectShow Source Filter (`PhoneCamVirtualCam.dll`):
  - Registers as **PhoneCam Virtual Camera** (`CLSID_VideoInputDeviceCategory`).
  - Reads decoded BGR24 frames from Windows Shared Memory (`Local\PhoneCamVideoFrame`).
- **`windows/PhoneCam.Decoder/`** — Native C++ Windows Media Foundation H.264 decoder (`PhoneCamDecoder.dll`):
  - Uses Windows' built-in `CLSID_CMSH264DecoderMFT` (no external FFmpeg binaries required).
- **`windows/PhoneCam.Desktop/`** — Windows WPF Desktop App (.NET 8):
  - Auto-detects your phone via `adb` and runs `adb forward tcp:19800 tcp:19800`.
  - Decodes H.264 video for live preview and writes frames to `PhoneCam Virtual Camera`.
  - Routes phone mic audio via **NAudio** to **VB-CABLE** (`CABLE Input`) so apps can use `CABLE Output` as your microphone.

See [docs/PROTOCOL.md](docs/PROTOCOL.md) for the wire protocol specification.

## Prerequisites

1. **Android**:
   - **Android Studio** (JDK 17, Android SDK 34) to build & install `android/` onto your phone.
   - Enable **Developer Options → USB Debugging** on your Android phone.
2. **Windows**:
   - **.NET 8 SDK**
   - **Visual Studio 2022** (with **Desktop development with C++** and **CMake**)
   - **Android Platform Tools (`adb`)** (included with Android Studio, or standalone)
   - **VB-CABLE Virtual Audio Device** (free from vb-audio.com) for system-wide virtual microphone routing.

## Build & Run

### 1. Build & Install the Android App
1. Open `android/` in **Android Studio**.
2. Connect your Android phone via USB and click **Run** (or `./gradlew installDebug`).
3. Grant **Camera** and **Microphone** permissions when prompted.

### 2. Build the Windows Apps & Virtual Camera
Run in PowerShell from the repository root:
```powershell
.\scripts\build-windows.ps1
```

### 3. Register the Virtual Camera (One-Time, Administrator PowerShell)
```powershell
.\scripts\register-vcam.ps1
```

### 4. Start Using It
1. Open **PhoneCam** on your Android phone.
2. Connect the USB cable to your PC.
3. Launch **PhoneCam.Desktop.exe** and click **Connect via USB**.
4. In Zoom / Teams / Discord / OBS:
   - **Camera**: Select `PhoneCam Virtual Camera`
   - **Microphone**: Select `CABLE Output (VB-Audio Virtual Cable)`
