using System.Net.Sockets;
using System.Text;
using System.Text.Json;

namespace PhoneCam.Desktop.Services;

public sealed class PhoneCamClient : IDisposable
{
    private readonly AdbManager _adb = new();
    private readonly SharedFrameWriter _sharedWriter = new();
    private readonly AudioRouter _audioRouter = new();
    private NativeDecoder? _decoder;

    private TcpClient? _tcpClient;
    private NetworkStream? _stream;
    private CancellationTokenSource? _cts;
    private readonly SemaphoreSlim _sendLock = new(1, 1);

    private readonly byte[] _bgrBuffer = new byte[1920 * 1080 * 3];
    private readonly byte[] _transformedBuffer = new byte[1920 * 1080 * 3];
    private int _currentFps = 30;
    public int RotationDegrees { get; set; } = 180; // Default 180 to fix upside-down sensor orientation
    public bool MirrorHorizontal { get; set; }

    public event Action<string>? StatusChanged;
    public event Action<bool>? ConnectionChanged;
    public event Action<byte[], int, int>? FrameDecoded;
    public event Action<string>? DeviceInfoReceived;

    public bool IsConnected => _tcpClient?.Connected == true;
    public AudioRouter Audio => _audioRouter;

    public async Task ConnectAsync(string? wifiHost = null)
    {
        Disconnect();

        string targetHost = "127.0.0.1";
        int targetPort = PacketProtocol.Port;

        if (!string.IsNullOrWhiteSpace(wifiHost))
        {
            targetHost = wifiHost.Trim();
            StatusChanged?.Invoke($"Connecting over Wi-Fi ({targetHost})...");
        }
        else
        {
            StatusChanged?.Invoke("Checking USB connection via ADB...");
            var (ok, _, localPort, msg) = await _adb.SetupUsbForwardAsync(PacketProtocol.Port);
            if (!ok)
            {
                StatusChanged?.Invoke(msg);
                return;
            }
            targetPort = localPort;
            StatusChanged?.Invoke("Connecting to PhoneCam via USB...");
        }

        try
        {
            _decoder = new NativeDecoder();
            _tcpClient = new TcpClient { NoDelay = true };
            await _tcpClient.ConnectAsync(targetHost, targetPort);
            _stream = _tcpClient.GetStream();

            _cts = new CancellationTokenSource();
            ConnectionChanged?.Invoke(true);
            StatusChanged?.Invoke(string.IsNullOrWhiteSpace(wifiHost) ? "Connected via USB" : $"Connected via Wi-Fi ({targetHost})");

            _ = Task.Run(() => ReceiveLoopAsync(_cts.Token));
        }
        catch (Exception ex)
        {
            StatusChanged?.Invoke($"Connection failed: {ex.Message}");
            Disconnect();
        }
    }

    public void Disconnect()
    {
        _cts?.Cancel();
        _cts?.Dispose();
        _cts = null;

        _stream?.Dispose();
        _stream = null;

        _tcpClient?.Dispose();
        _tcpClient = null;

        _decoder?.Dispose();
        _decoder = null;

        ConnectionChanged?.Invoke(false);
    }

    public async Task SendCommandAsync(object payloadObj)
    {
        if (_stream is null || _cts is null) return;
        string json = JsonSerializer.Serialize(payloadObj);
        byte[] bytes = Encoding.UTF8.GetBytes(json);

        await _sendLock.WaitAsync(_cts.Token);
        try
        {
            await PacketProtocol.WritePacketAsync(_stream, PacketProtocol.TypeControl, 0, 0, bytes, _cts.Token);
        }
        finally
        {
            _sendLock.Release();
        }
    }

    public Task SetConfigAsync(int width, int height, int fps, int bitrate = 4_000_000)
    {
        _currentFps = fps;
        return SendCommandAsync(new { cmd = "set_config", width, height, fps, bitrate });
    }

    public Task SwitchCameraAsync() => SendCommandAsync(new { cmd = "switch_camera" });
    public Task SetTorchAsync(bool enabled) => SendCommandAsync(new { cmd = "set_torch", enabled });
    public Task SetMicMuteAsync(bool muted) => SendCommandAsync(new { cmd = "set_mic_mute", muted });

    private async Task ReceiveLoopAsync(CancellationToken ct)
    {
        try
        {
            while (!ct.IsCancellationRequested && _stream is not null)
            {
                var pkt = await PacketProtocol.ReadPacketAsync(_stream, ct);
                if (pkt is null) break;

                switch (pkt.Value.Type)
                {
                    case PacketProtocol.TypeVideo:
                        if (_decoder is not null &&
                            _decoder.DecodeFrame(pkt.Value.Payload, _bgrBuffer, out int w, out int h))
                        {
                            byte[] frame = ApplyTransform(_bgrBuffer, w, h, out int outW, out int outH);
                            _sharedWriter.WriteFrame(frame, outW, outH, _currentFps);
                            FrameDecoded?.Invoke(frame, outW, outH);
                        }
                        break;

                    case PacketProtocol.TypeAudio:
                        _audioRouter.PushPcm16(pkt.Value.Payload);
                        break;

                    case PacketProtocol.TypeControl:
                        HandleControl(Encoding.UTF8.GetString(pkt.Value.Payload));
                        break;
                }
            }
        }
        catch (OperationCanceledException)
        {
        }
        catch (Exception ex)
        {
            StatusChanged?.Invoke($"Stream ended: {ex.Message}");
        }
        finally
        {
            Disconnect();
            StatusChanged?.Invoke("Disconnected");
        }
    }

    private void HandleControl(string json)
    {
        try
        {
            using var doc = JsonDocument.Parse(json);
            if (!doc.RootElement.TryGetProperty("event", out var evProp)) return;
            string? ev = evProp.GetString();
            if (ev == "hello" && doc.RootElement.TryGetProperty("device", out var devProp))
            {
                DeviceInfoReceived?.Invoke(devProp.GetString() ?? "Android");
            }
        }
        catch
        {
        }
    }

    private byte[] ApplyTransform(byte[] src, int w, int h, out int outW, out int outH)
    {
        int rot = RotationDegrees;
        bool mirror = MirrorHorizontal;
        if (rot == 0 && !mirror)
        {
            outW = w;
            outH = h;
            return src;
        }

        if (rot == 90 || rot == 270)
        {
            outW = h;
            outH = w;
        }
        else
        {
            outW = w;
            outH = h;
        }

        for (int y = 0; y < h; y++)
        {
            int srcRowOffset = y * w * 3;
            for (int x = 0; x < w; x++)
            {
                int sx = mirror ? (w - 1 - x) : x;
                int dx, dy;
                switch (rot)
                {
                    case 90:
                        dx = h - 1 - y;
                        dy = sx;
                        break;
                    case 180:
                        dx = w - 1 - sx;
                        dy = h - 1 - y;
                        break;
                    case 270:
                        dx = y;
                        dy = w - 1 - sx;
                        break;
                    default:
                        dx = sx;
                        dy = y;
                        break;
                }
                int sIdx = srcRowOffset + x * 3;
                int dIdx = (dy * outW + dx) * 3;
                _transformedBuffer[dIdx] = src[sIdx];
                _transformedBuffer[dIdx + 1] = src[sIdx + 1];
                _transformedBuffer[dIdx + 2] = src[sIdx + 2];
            }
        }
        return _transformedBuffer;
    }

    public void Dispose()
    {
        Disconnect();
        _audioRouter.Dispose();
        _sharedWriter.Dispose();
        _sendLock.Dispose();
    }
}
