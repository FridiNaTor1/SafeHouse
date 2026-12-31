using System.Buffers.Binary;
using System.IO;
using System.Numerics;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;

namespace SlySdk.Native;

// Matches scripts/sly3/export_studio_capture.py. Only the typed fields,
// uncompressed pixels and a digest leave the private playtest directory.
internal static partial class ShaderCaptureFile
{
    internal const int Frame = 86;
    internal const string Metadata = "frame-86-lights.json";
    private const int HeaderSize = 192;
    private const int Stride = 36;
    private const int Tiles = 16 * 9;
    // Session-only diagnostics. The binary archive carries no occlusion report.
    internal sealed record Summary(string Backend, int Width, int Height, int World, int Submitted,
        ShaderLampShadows? Shadows);
    private sealed record Light(uint Id, float[] Position, float[] Colour);

    private static void Require(bool condition, string field)
    {
        if (!condition) throw new InvalidDataException("SFCAP2 · " + field);
    }

    private static byte[] Read(string path, int limit)
    {
        Require((File.GetAttributes(Path.GetDirectoryName(path)!) & FileAttributes.ReparsePoint) == 0 &&
            (File.GetAttributes(path) & (FileAttributes.Directory | FileAttributes.ReparsePoint)) == 0, "input");
        using var stream = File.Open(path, FileMode.Open, FileAccess.Read, FileShare.Read);
        Require(stream.Length > 0 && stream.Length <= limit, "size");
        var bytes = new byte[(int)stream.Length];
        stream.ReadExactly(bytes);
        return bytes;
    }

    private static void Unique(JsonElement item)
    {
        if (item.ValueKind == JsonValueKind.Object)
        {
            var names = new HashSet<string>(StringComparer.Ordinal);
            foreach (var pair in item.EnumerateObject())
            {
                Require(names.Add(pair.Name), "duplicate field");
                Unique(pair.Value);
            }
        }
        else if (item.ValueKind == JsonValueKind.Array)
            foreach (var child in item.EnumerateArray()) Unique(child);
    }

    private static int Count(JsonElement item, string name, int maximum)
    {
        int value = item.GetProperty(name).GetInt32();
        Require(value >= 0 && value <= maximum, name);
        return value;
    }

    private static float[] Vector(JsonElement item, int length, double limit = 1e9, int offset = 0)
    {
        Require(item.GetArrayLength() == length + offset, "vector");
        var result = new float[length];
        for (int i = 0; i < length; ++i)
        {
            double value = item[i + offset].GetDouble();
            Require(Math.Abs(value) <= limit, "component");
            result[i] = (float)value;
        }
        return result;
    }

    // Column-major matrices. Validate both multiplication orders and require
    // a reversed-Z perspective with a matching camera position.
    private static void ValidateView(float[] m, float[] inverse, float[] eye)
    {
        static double Sq(double v) => v * v;
        Require(m[2] == 0 && m[6] == 0 && m[10] == 0 && m[14] > 0 &&
            Math.Abs(Math.Sqrt(Sq(m[3]) + Sq(m[7]) + Sq(m[11])) - 1) < .05, "perspective");
        foreach (int i in new int[] { 0, 1, 3 })
        {
            double sum = 0, length = 0;
            for (int j = 0; j < 4; ++j)
            {
                double term = (double)m[i + j * 4] * (j == 3 ? 1 : eye[j]);
                sum += term;
                length += Math.Abs(term);
            }
            Require(Math.Abs(sum) <= .001 + 5e-6 * length, "eye");
        }
        static void ValidateProduct(float[] a, float[] b)
        {
            for (int i = 0; i < 4; ++i)
            for (int j = 0; j < 4; ++j)
            {
                double sum = 0, length = 0;
                for (int k = 0; k < 4; ++k)
                {
                    double term = (double)a[i + 4 * k] * b[k + 4 * j];
                    sum += term;
                    length += Math.Abs(term);
                }
                Require(Math.Abs(sum - (i == j ? 1 : 0)) <= .001 + 1e-5 * length, "inverse");
            }
        }
        ValidateProduct(m, inverse);
        ValidateProduct(inverse, m);
    }

    // Use the exporter's double-precision sphere tests including the
    // tolerance for host float32 coordinates. Each row begins at the left.
    private static uint[] RecreateTiles(Light[] lights, float[] m, float[] eye)
    {
        var result = new uint[Tiles * 4];
        double[] Plane(int axis, double edge) => Enumerable.Range(0, 4)
            .Select(k => m[axis + 4 * k] - edge * m[3 + 4 * k]).ToArray();
        var columns = Enumerable.Range(0, 17).Select(i => Plane(0, 2.0 * i / 16 - 1)).ToArray();
        var rows = Enumerable.Range(0, 10).Select(i => Plane(1, 2.0 * i / 9 - 1)).ToArray();
        var z = Plane(2, 0);
        var far = Plane(2, 1);
        for (int slot = 0; slot < lights.Length; ++slot)
        {
            var p = lights[slot].Position;
            double size = Math.Max(1f, p.Take(3).Concat(eye).Max(v => Math.Abs(v)));
            double bound = p[3] + 4e-6 * size;
            bool Inside(double[] plane, int sign = 1)
            {
                double norm = Math.Sqrt(plane[0]*plane[0] + plane[1]*plane[1] + plane[2]*plane[2]);
                double distance = plane[0]*p[0] + plane[1]*p[1] + plane[2]*p[2] + plane[3];
                return sign * distance >= -bound * norm;
            }
            Require(Inside(z) && Inside(far, -1), "light depth");
            bool reachable = false;
            for (int j = 0; j < 9; ++j)
            {
                if (!Inside(rows[j]) || !Inside(rows[j + 1], -1)) continue;
                for (int i = 0; i < 16; ++i)
                {
                    if (!Inside(columns[i]) || !Inside(columns[i + 1], -1)) continue;
                    result[(16*j + i) * 4 + slot / 32] |= 1u << (slot % 32);
                    reachable = true;
                }
            }
            Require(reachable, "light outside view");
        }
        return result;
    }

    internal static (Summary Info, byte[] Bytes) Encode(string metadata, string? expectedBackend = null)
    {
        Require(Path.GetFileName(metadata) == Metadata, "filename");
        string folder = Path.GetDirectoryName(Path.GetFullPath(metadata))!;
        var json = Read(metadata, 256 * 1024);
        int start = json.AsSpan().StartsWith(Encoding.UTF8.Preamble) ? 3 : 0;
        using var document = JsonDocument.Parse(json.AsMemory(start), new JsonDocumentOptions { MaxDepth = 12 });
        var data = document.RootElement;
        Unique(data);
        var capture = data.GetProperty("capture");
        int width = Count(data, "width", 4096), height = Count(data, "height", 4096);
        Require(width * height is > 0 and <= 8847360, "dimensions");
        Require(Count(data, "frame", Frame) == Frame && Count(capture, "version", 1) == 1 &&
            capture.GetProperty("depth").GetString() == "reverse-z-rgb24-le", "format");
        string backend = data.GetProperty("backend").GetString() ?? "";
        Require(backend is "opengl" or "vulkan" && (expectedBackend == null || backend == expectedBackend) &&
            data.GetProperty("fixture").ValueKind == JsonValueKind.False &&
            capture.GetProperty("input").GetString() == "scene-pre-hud", "provenance");
        int world = Count(capture, "world", 65535);
        uint serial = capture.GetProperty("serial").GetUInt32();
        var eye = Vector(capture.GetProperty("eye"), 3, 1e8);
        var matrix = Vector(capture.GetProperty("worldToClip"), 16);
        var inverse = Vector(capture.GetProperty("clipToWorld"), 16);
        ValidateView(matrix, inverse, eye);
        int count = Count(data, "submitted", 128), capacity = Count(data, "capacity", 128);
        var entries = data.GetProperty("lights");
        var colours = capture.GetProperty("colours");
        Require(count <= capacity && entries.GetArrayLength() == count && colours.GetArrayLength() == count, "light count");
        var shadows = ShaderLampShadows.Read(data, count, capture: true);
        var lights = new Light[count];
        for (int i = 0; i < count; ++i)
        {
            var entry = entries[i];
            uint id = entry[0].GetUInt32();
            Require(id > (i == 0 ? 0u : lights[i - 1].Id), "light ID");
            var position = Vector(entry, 4, 1e8, 1);
            var colour = Vector(colours[i], 4, 65504);
            Require(position[3] > .0001 && colour.Min() >= 0 && colour.Take(3).Max() > 0, "light values");
            lights[i] = new(id, position, colour);
        }
        var masks = data.GetProperty("tileMasks");
        var tiles = data.GetProperty("tiles");
        Require(masks.GetArrayLength() == Tiles && tiles.GetArrayLength() == Tiles, "grid size");
        var grid = RecreateTiles(lights, matrix, eye);
        for (int i = 0; i < Tiles; ++i)
        {
            var cell = masks[i];
            Require(cell.GetArrayLength() == 4, "tile shape");
            int population = 0;
            for (int j = 0; j < 4; ++j)
            {
                uint mask = grid[i * 4 + j];
                Require(cell[j].GetUInt32() == mask, "tile mask");
                population += BitOperations.PopCount(mask);
            }
            Require(tiles[i].GetInt32() == population, "tile count");
        }
        int pixels = width * height;
        int length = checked(HeaderSize + count * Stride + Tiles * 16 + pixels * 7 + 32);
        Require(length <= 64 * 1024 * 1024, "file size");
        var output = new byte[length];
        using var stream = new MemoryStream(output);
        using var writer = new BinaryWriter(stream, Encoding.UTF8, leaveOpen: true);
        writer.Write("SFCAP2\r\n"u8);
        writer.Write((ushort)1);
        writer.Write((byte)(backend == "opengl" ? 1 : 2));
        writer.Write((byte)1);
        writer.Write(width);
        writer.Write(height);
        writer.Write(world);
        writer.Write(serial);
        writer.Write(Frame);
        writer.Write((ushort)capacity);
        writer.Write((ushort)count);
        writer.Write((ushort)1);
        writer.Write((ushort)0);
        writer.Write(pixels * 4);
        writer.Write(pixels * 3);
        foreach (float f in eye) writer.Write(f);
        writer.Write(HeaderSize);
        foreach (float f in matrix) writer.Write(f);
        foreach (float f in inverse) writer.Write(f);
        Require(stream.Position == HeaderSize, "header size");
        foreach (Light light in lights)
        {
            writer.Write(light.Id);
            foreach (float f in light.Position) writer.Write(f);
            foreach (float f in light.Colour) writer.Write(f);
        }
        foreach (uint mask in grid) writer.Write(mask);
        int offset = (int)stream.Position;
        ReadPixels(Path.Combine(folder, "frame-86-colour.png"), capture.GetProperty("colourSha256").GetString(),
            width, height, output.AsSpan(offset, pixels * 4), false);
        ReadPixels(Path.Combine(folder, "frame-86-depth.png"), capture.GetProperty("depthSha256").GetString(),
            width, height, output.AsSpan(offset + pixels * 4, pixels * 3), true);
        SHA256.HashData(output.AsSpan(0, length - 32), output.AsSpan(length - 32));
        return (new Summary(backend, width, height, world, count, shadows), output);
    }
}
