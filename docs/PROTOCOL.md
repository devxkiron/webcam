# PhoneCam Wire Protocol (v1)

PhoneCam uses a single TCP connection tunneled over USB via ADB:

```
adb forward tcp:19800 tcp:19800
```

The Android app runs a TCP server on `127.0.0.1:19800` (inside `StreamService`). The Windows desktop app connects to `127.0.0.1:19800`.

## Packet Framing

Every packet in both directions uses a 16-byte big-endian header followed by `length` payload bytes:

| Offset | Size | Field | Description |
|--------|------|-------|-------------|
| 0 | 2 | `magic` | `0x50 0x43` (`"PC"`) |
| 2 | 1 | `type` | `0x01` = Video (H.264 Annex-B), `0x02` = Audio (PCM), `0x03` = Control (JSON UTF-8) |
| 3 | 1 | `flags` | Video: `0x01` = Keyframe/SPS+PPS config; Audio/Control: `0x00` |
| 4 | 8 | `timestampUs` | Signed 64-bit presentation timestamp in microseconds |
| 12 | 4 | `length` | Unsigned 32-bit payload byte length (max 16 MB) |
| 16 | `length` | `payload` | Raw packet payload |

## Payload Formats

### Video (`0x01`)
- Raw H.264 Annex-B byte stream (`00 00 00 01 ...`) produced by Android `MediaCodec` (`video/avc`).
- Codec config (SPS + PPS) is sent with `flags = 0x01` before keyframes so the decoder can initialize or recover immediately.

### Audio (`0x02`)
- Raw 16-bit signed little-endian PCM (`ENCODING_PCM_16BIT`), 48000 Hz, 1 channel (mono).
- Default chunk size: 960 samples (20 ms = 1920 bytes).

### Control (`0x03`)
UTF-8 JSON objects.

#### PC -> Phone Commands
```json
{ "cmd": "set_config", "width": 1280, "height": 720, "fps": 30, "bitrate": 4000000 }
{ "cmd": "switch_camera" }
{ "cmd": "set_torch", "enabled": true }
{ "cmd": "set_mic_mute", "muted": false }
{ "cmd": "ping" }
```

#### Phone -> PC Events
```json
{ "event": "hello", "device": "Pixel 7", "width": 1280, "height": 720, "fps": 30, "sampleRate": 48000, "channels": 1 }
{ "event": "state", "facing": "back", "torch": false, "micMuted": false }
{ "event": "pong" }
```
