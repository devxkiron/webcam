using System.Buffers.Binary;
using System.IO;

namespace PhoneCam.Desktop.Services;

public static class PacketProtocol
{
    public const int Port = 19800;
    public const byte Magic0 = 0x50; // 'P'
    public const byte Magic1 = 0x43; // 'C'
    public const int HeaderSize = 16;
    public const int MaxPayloadSize = 16 * 1024 * 1024;

    public const byte TypeVideo = 0x01;
    public const byte TypeAudio = 0x02;
    public const byte TypeControl = 0x03;

    public const byte FlagKeyframe = 0x01;

    public readonly record struct Packet(byte Type, byte Flags, long TimestampUs, byte[] Payload);

    public static async Task WritePacketAsync(
        Stream stream,
        byte type,
        byte flags,
        long timestampUs,
        byte[] payload,
        CancellationToken ct)
    {
        byte[] header = new byte[HeaderSize];
        header[0] = Magic0;
        header[1] = Magic1;
        header[2] = type;
        header[3] = flags;
        BinaryPrimitives.WriteInt64BigEndian(header.AsSpan(4, 8), timestampUs);
        BinaryPrimitives.WriteInt32BigEndian(header.AsSpan(12, 4), payload.Length);

        await stream.WriteAsync(header, ct);
        await stream.WriteAsync(payload, ct);
        await stream.FlushAsync(ct);
    }

    public static async Task<Packet?> ReadPacketAsync(Stream stream, CancellationToken ct)
    {
        byte[] header = new byte[HeaderSize];
        int read = await ReadExactAsync(stream, header, ct);
        if (read == 0) return null;

        if (header[0] != Magic0 || header[1] != Magic1)
        {
            throw new InvalidDataException($"Invalid packet magic: {header[0]:X2} {header[1]:X2}");
        }

        byte type = header[2];
        byte flags = header[3];
        long timestampUs = BinaryPrimitives.ReadInt64BigEndian(header.AsSpan(4, 8));
        int length = BinaryPrimitives.ReadInt32BigEndian(header.AsSpan(12, 4));

        if (length < 0 || length > MaxPayloadSize)
        {
            throw new InvalidDataException($"Invalid packet length: {length}");
        }

        byte[] payload = new byte[length];
        if (length > 0)
        {
            int payloadRead = await ReadExactAsync(stream, payload, ct);
            if (payloadRead < length) return null;
        }

        return new Packet(type, flags, timestampUs, payload);
    }

    private static async Task<int> ReadExactAsync(Stream stream, byte[] buffer, CancellationToken ct)
    {
        int total = 0;
        while (total < buffer.Length)
        {
            int n = await stream.ReadAsync(buffer.AsMemory(total, buffer.Length - total), ct);
            if (n == 0) return total;
            total += n;
        }
        return total;
    }
}
