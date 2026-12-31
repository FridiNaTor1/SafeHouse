using System.Buffers.Binary;
using System.IO;
using System.IO.Compression;
using System.Security.Cryptography;

namespace SlySdk.Native;

internal static partial class ShaderCaptureFile
{
    // Reject metadata and colour transforms. The three depth bytes represent
    // an integer. A display colour conversion would corrupt the replay.
    private static readonly uint[] PngCrcTable = Enumerable.Range(0, 256).Select(index =>
    {
        uint crc = (uint)index;
        for (int bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ ((crc & 1) != 0 ? 0xedb88320u : 0u);
        return crc;
    }).ToArray();

    private static uint PngCrc(ReadOnlySpan<byte> data)
    {
        uint crc = uint.MaxValue;
        foreach (byte value in data) crc = PngCrcTable[(crc ^ value) & 255] ^ (crc >> 8);
        return ~crc;
    }

    private static int Paeth(int left, int top, int diagonal)
    {
        int p = left + top - diagonal;
        int a = Math.Abs(p - left), b = Math.Abs(p - top), c = Math.Abs(p - diagonal);
        return a <= b && a <= c ? left : b <= c ? top : diagonal;
    }

    private static void ReadPixels(string path, string? expected, int width, int height, Span<byte> output, bool depth)
    {
        byte[] raw = Read(path, 48 * 1024 * 1024);
        Require(Convert.ToHexStringLower(SHA256.HashData(raw)) == expected, "PNG digest");
        ReadOnlySpan<byte> png = raw;
        Require(png.Length >= 57 && png[..8].SequenceEqual(new byte[] { 137, 80, 78, 71, 13, 10, 26, 10 }) &&
            BinaryPrimitives.ReadUInt32BigEndian(png[8..]) == 13 && png[12..16].SequenceEqual("IHDR"u8) &&
            BinaryPrimitives.ReadInt32BigEndian(png[16..]) == width && BinaryPrimitives.ReadInt32BigEndian(png[20..]) == height &&
            png[24..29].SequenceEqual(new byte[] { 8, 6, 0, 0, 0 }) &&
            PngCrc(png[12..29]) == BinaryPrimitives.ReadUInt32BigEndian(png[29..]), "RGBA8 header");
        // Compact consecutive IDAT payloads in place to bound peak allocations.
        int offset = 33, used = 0, chunks = 0;
        while (png.Length - offset >= 12 && png.Slice(offset + 4, 4).SequenceEqual("IDAT"u8))
        {
            int length = BinaryPrimitives.ReadInt32BigEndian(png[offset..]);
            Require(++chunks <= 1024 && length >= 0 && length <= png.Length - offset - 12, "IDAT size");
            Require(PngCrc(png.Slice(offset + 4, length + 4)) ==
                BinaryPrimitives.ReadUInt32BigEndian(png[(offset + 8 + length)..]), "IDAT check");
            png.Slice(offset + 8, length).CopyTo(raw.AsSpan(used));
            used += length;
            offset += length + 12;
        }
        Require(used > 0 && png[offset..].SequenceEqual(new byte[] { 0, 0, 0, 0, 73, 69, 78, 68, 174, 66, 96, 130 }), "IEND");
        using var buffer = new MemoryStream(raw, 0, used, writable: false);
        using var stream = new ZLibStream(buffer, CompressionMode.Decompress);
        byte[] previous = new byte[width * 4], current = new byte[width * 4];
        int cursor = 0;
        for (int y = 0; y < height; ++y)
        {
            int filter = stream.ReadByte();
            Require(filter is >= 0 and <= 4, "PNG filter");
            stream.ReadExactly(current);
            if (filter != 0)
                for (int x = 0; x < current.Length; ++x)
                {
                    int left = x < 4 ? 0 : current[x - 4];
                    int top = previous[x];
                    int delta = filter switch
                    {
                        1 => left,
                        2 => top,
                        3 => (left + top) >> 1,
                        _ => Paeth(left, top, x < 4 ? 0 : previous[x - 4])
                    };
                    current[x] = unchecked((byte)(current[x] + delta));
                }
            for (int x = 0; x < current.Length; x += 4)
            {
                Require(current[x + 3] == 255, "opaque alpha");
                output[cursor++] = current[x];
                output[cursor++] = current[x + 1];
                output[cursor++] = current[x + 2];
                if (!depth) output[cursor++] = 255;
            }
            (current, previous) = (previous, current);
        }
        Require(cursor == output.Length && stream.ReadByte() == -1, "scanline count");
    }
}
