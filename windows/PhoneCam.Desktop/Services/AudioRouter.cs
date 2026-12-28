using NAudio.Wave;

namespace PhoneCam.Desktop.Services;

public sealed class AudioRouter : IDisposable
{
    public sealed record AudioDeviceInfo(int DeviceIndex, string Name, bool IsVirtualCable);

    private BufferedWaveProvider? _buffer;
    private WaveOutEvent? _waveOut;
    private int _selectedDeviceIndex = -1;
    private bool _muted;
    private float _gain = 1.0f;

    public bool IsRunning => _waveOut is not null;

    public static List<AudioDeviceInfo> GetOutputDevices()
    {
        var list = new List<AudioDeviceInfo>();
        for (int i = 0; i < WaveOut.DeviceCount; i++)
        {
            var caps = WaveOut.GetCapabilities(i);
            bool isCable = caps.ProductName.Contains("CABLE Input", StringComparison.OrdinalIgnoreCase)
                        || caps.ProductName.Contains("Virtual", StringComparison.OrdinalIgnoreCase);
            list.Add(new AudioDeviceInfo(i, caps.ProductName, isCable));
        }
        return list;
    }

    public void Start(int deviceIndex)
    {
        Stop();
        if (deviceIndex < 0 || deviceIndex >= WaveOut.DeviceCount) return;

        _selectedDeviceIndex = deviceIndex;
        var format = new WaveFormat(48000, 16, 1);
        _buffer = new BufferedWaveProvider(format)
        {
            BufferDuration = TimeSpan.FromMilliseconds(250),
            DiscardOnBufferOverflow = true
        };

        _waveOut = new WaveOutEvent
        {
            DeviceNumber = _selectedDeviceIndex,
            DesiredLatency = 60,
            NumberOfBuffers = 3
        };
        _waveOut.Init(_buffer);
        _waveOut.Play();
    }

    public void Stop()
    {
        _waveOut?.Stop();
        _waveOut?.Dispose();
        _waveOut = null;
        _buffer = null;
    }

    public void SetMuted(bool muted) => _muted = muted;
    public void SetGain(float gain) => _gain = Math.Clamp(gain, 0.0f, 3.0f);

    public void PushPcm16(byte[] pcmData)
    {
        if (_buffer is null || _muted || pcmData.Length == 0) return;

        if (Math.Abs(_gain - 1.0f) < 0.01f)
        {
            _buffer.AddSamples(pcmData, 0, pcmData.Length);
            return;
        }

        byte[] scaled = new byte[pcmData.Length];
        for (int i = 0; i + 1 < pcmData.Length; i += 2)
        {
            short sample = BitConverter.ToInt16(pcmData, i);
            int boosted = (int)(sample * _gain);
            short clamped = (short)Math.Clamp(boosted, short.MinValue, short.MaxValue);
            BitConverter.TryWriteBytes(scaled.AsSpan(i, 2), clamped);
        }
        _buffer.AddSamples(scaled, 0, scaled.Length);
    }

    public void Dispose() => Stop();
}
