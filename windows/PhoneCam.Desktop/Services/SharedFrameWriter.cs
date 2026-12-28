using System.IO;
using System.IO.MemoryMappedFiles;
using System.Runtime.InteropServices;

namespace PhoneCam.Desktop.Services;

public sealed class SharedFrameWriter : IDisposable
{
    private static readonly string SharedFilePath = Path.Combine(
        Environment.GetFolderPath(Environment.SpecialFolder.CommonApplicationData),
        "PhoneCam",
        "frame.bin");

    private const uint SharedMagic = 0x50434631; // "PCF1"
    private const int MaxBytes = 1920 * 1080 * 3;

    [StructLayout(LayoutKind.Sequential, Pack = 1)]
    private struct SharedFrameHeader
    {
        public uint Magic;
        public uint Width;
        public uint Height;
        public uint Fps;
        public ulong Sequence;
        public uint DataBytes;
    }

    private readonly FileStream _fs;
    private readonly MemoryMappedFile _mmf;
    private readonly MemoryMappedViewAccessor _accessor;
    private readonly int _headerSize;
    private ulong _sequence;

    public SharedFrameWriter()
    {
        _headerSize = Marshal.SizeOf<SharedFrameHeader>();
        long totalSize = _headerSize + MaxBytes;

        Directory.CreateDirectory(Path.GetDirectoryName(SharedFilePath)!);
        _fs = new FileStream(SharedFilePath, FileMode.OpenOrCreate, FileAccess.ReadWrite, FileShare.ReadWrite);
        _fs.SetLength(totalSize);
        _mmf = MemoryMappedFile.CreateFromFile(_fs, null, totalSize, MemoryMappedFileAccess.ReadWrite, HandleInheritability.None, false);
        _accessor = _mmf.CreateViewAccessor(0, totalSize);
    }

    public void WriteFrame(byte[] bgr24BottomUp, int width, int height, int fps)
    {
        int dataBytes = width * height * 3;
        if (dataBytes <= 0 || dataBytes > MaxBytes || bgr24BottomUp.Length < dataBytes) return;

        _accessor.WriteArray(_headerSize, bgr24BottomUp, 0, dataBytes);
        var hdr = new SharedFrameHeader
        {
            Magic = SharedMagic,
            Width = (uint)width,
            Height = (uint)height,
            Fps = (uint)fps,
            Sequence = ++_sequence,
            DataBytes = (uint)dataBytes
        };
        _accessor.Write(0, ref hdr);
    }

    public void Dispose()
    {
        _accessor.Dispose();
        _mmf.Dispose();
        _fs.Dispose();
    }
}
