using System.Buffers.Binary;
using System.IO;
using System.Security.Cryptography;
using System.Windows.Media;
using System.Windows.Media.Imaging;

namespace SlySdk.Native;

internal static partial class ShaderCaptureFile
{
    internal sealed record SurfacePosition(int World, int X, int Y, int Z);

    // One session-local view. Never expose the depth plane or camera to a
    // project. A pick is a point in the recorded view, not object identity.
    internal sealed partial class SurfaceView
    {
        private readonly float[] inverse;
        private readonly byte[] depth;
        internal BitmapSource Image { get; }
        internal int World { get; }
        internal uint Index { get; }
        internal string Backend { get; }
        internal int Width => Image.PixelWidth;
        internal int Height => Image.PixelHeight;

        private SurfaceView(BitmapSource image, int world, uint index, string backend, float[] inverse, byte[] depth)
        {
            Image = image;
            World = world;
            Index = index;
            Backend = backend;
            this.inverse = inverse;
            this.depth = depth;
        }

        // Match the web picker's top-down pixel centres, reversed RGB24 depth
        // and Math.round ties. A hit is never inferred from colour or a PNG.
        internal SurfacePosition? Measure(int x, int y)
        {
            if (x < 0 || y < 0 || x >= Width || y >= Height) return null;
            int k = (y * Width + x) * 3;
            double d = (depth[k] | depth[k + 1] << 8 | depth[k + 2] << 16) / 16777215.0;
            if (d <= .000001) return null;
            double u = (x + .5) * 2 / Width - 1;
            double v = 1 - (y + .5) * 2 / Height;
            double Row(int i) => inverse[i]*u + inverse[i+4]*v + inverse[i+8]*d + inverse[i+12];
            double w = Row(3);
            if (!(w > 1e-12)) return null;
            double a = Row(0) / w, b = Row(1) / w, c = Row(2) / w;
            if (!(Math.Abs(a) <= 1e6 && Math.Abs(b) <= 1e6 && Math.Abs(c) <= 1e6)) return null;
            static int Cm(double n) => (int)Math.Floor(n + .5);
            return new(World, Cm(a), Cm(b), Cm(c));
        }

        private sealed record Shape(int Width, int Height, int World, int Submitted, uint Index, string Backend);

        private static Shape Header(byte[] raw, long length)
        {
            uint U32(int i) => BinaryPrimitives.ReadUInt32LittleEndian(raw.AsSpan(i));
            ushort U16(int i) => BinaryPrimitives.ReadUInt16LittleEndian(raw.AsSpan(i));
            Require(raw.Length >= HeaderSize && raw.AsSpan(0, 8).SequenceEqual("SFCAP2\r\n"u8) &&
                U16(8) == 1 && raw[10] is 1 or 2 && raw[11] == 1 && U16(36) == 1 &&
                U16(38) == 0 && U32(60) == HeaderSize, "game capture");
            uint width = U32(12), height = U32(16), world = U32(20);
            int capacity = U16(32), submitted = U16(34);
            Require(width is >= 1 and <= 4096 && height is >= 1 and <= 4096 && width * height <= 4096*2160 &&
                world <= 39 && capacity <= 128 && submitted <= capacity, "world and size");
            long pixels = width * height;
            Require(U32(40) == pixels * 4 && U32(44) == pixels * 3 &&
                length == HeaderSize + submitted * Stride + Tiles * 16 + pixels * 7 + 32, "plane sizes");
            return new((int)width, (int)height, (int)world, submitted, U32(28), raw[10] == 1 ? "OpenGL" : "Vulkan");
        }

        internal static SurfaceView Open(string path)
        {
            Require(Path.IsPathFullyQualified(path) && !path.StartsWith(@"\\", StringComparison.Ordinal) &&
                path.EndsWith(".sfcapture", StringComparison.OrdinalIgnoreCase) && !path.AsSpan(2).Contains(':') &&
                new DriveInfo(Path.GetPathRoot(path)!).DriveType is DriveType.Fixed or DriveType.Removable or DriveType.Ram, "local file");
            for (var dir = Directory.GetParent(path); dir != null; dir = dir.Parent)
                Require((dir.Attributes & FileAttributes.ReparsePoint) == 0, "linked folder");
            Require((File.GetAttributes(path) & (FileAttributes.Directory | FileAttributes.ReparsePoint)) == 0, "linked file");
            using var input = File.Open(path, FileMode.Open, FileAccess.Read, FileShare.Read);
            Require(input.Length is >= 2535 and <= 67108864, "size");
            byte[] header = new byte[HeaderSize];
            input.ReadExactly(header);
            _ = Header(header, input.Length);
            input.Position = 0;
            var raw = new byte[(int)input.Length];
            input.ReadExactly(raw);
            return Decode(raw);
        }

        internal static SurfaceView Decode(byte[] raw)
        {
            var info = Header(raw, raw.Length);
            Require(SHA256.HashData(raw.AsSpan(0, raw.Length - 32)).AsSpan().SequenceEqual(raw.AsSpan(raw.Length - 32)),
                "integrity");
            float[] ReadVector(int offset, int count, double limit)
            {
                var values = new float[count];
                for (int i = 0; i < count; ++i)
                {
                    values[i] = BinaryPrimitives.ReadSingleLittleEndian(raw.AsSpan(offset + i * 4));
                    Require(Math.Abs(values[i]) <= limit, "numeric range");
                }
                return values;
            }
            var eye = ReadVector(48, 3, 1e8);
            var matrix = ReadVector(64, 16, 1e9);
            var inverse = ReadVector(128, 16, 1e9);
            ValidateView(matrix, inverse, eye);
            var lights = new Light[info.Submitted];
            int cursor = HeaderSize;
            for (int i = 0; i < lights.Length; ++i, cursor += Stride)
            {
                uint id = BinaryPrimitives.ReadUInt32LittleEndian(raw.AsSpan(cursor));
                var p = ReadVector(cursor + 4, 4, 1e8);
                var c = ReadVector(cursor + 20, 4, 65504);
                Require(id > (i == 0 ? 0u : lights[i-1].Id) && p[3] > .0001 &&
                    c.Min() >= 0 && c.Take(3).Max() > 0, "submitted light");
                lights[i] = new(id, p, c);
            }
            foreach (uint mask in RecreateTiles(lights, matrix, eye))
            {
                Require(BinaryPrimitives.ReadUInt32LittleEndian(raw.AsSpan(cursor)) == mask, "light grid");
                cursor += 4;
            }
            int pixels = info.Width * info.Height;
            var colour = new byte[pixels * 4];
            for (int i = 0; i < colour.Length; i += 4, cursor += 4)
            {
                Require(raw[cursor + 3] == 255, "opaque alpha");
                colour[i] = raw[cursor + 2];
                colour[i + 1] = raw[cursor + 1];
                colour[i + 2] = raw[cursor];
                colour[i + 3] = 255;
            }
            var image = BitmapSource.Create(info.Width, info.Height, 96, 96, PixelFormats.Bgra32, null, colour, info.Width * 4);
            image.Freeze();
            return new SurfaceView(image, info.World, info.Index, info.Backend, inverse, raw.AsSpan(cursor, pixels * 3).ToArray());
        }
    }
}
