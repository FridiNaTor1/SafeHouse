using System.IO;
using System.Text;
using System.Text.Json.Nodes;

namespace SlySdk.Native;

// Fixed sRGB8 pixels, top row first. Keep binary entries out of the text
// editor, the native compiler's overlay and the 64 KiB shader JSON budget.
internal static class GuestShaderImages
{
    internal const string Folder = "src/images";
    internal const string Sky = Folder + "/sky.rgb";
    internal const string Water = Folder + "/water.rgb";
    internal const string Section = "slyforge.images.1";
    internal static IReadOnlyList<string> Paths { get; } = Array.AsReadOnly(new[] { Sky, Water });
    internal static bool IsImage(string? path) => path is Sky or Water;
    private static bool Reserved(string path) => path.Equals(Folder, StringComparison.OrdinalIgnoreCase) ||
        path.StartsWith(Folder + "/", StringComparison.OrdinalIgnoreCase);
    internal static bool Present(ProjectArchive project) => project.Entries.Keys.Any(Reserved);

    private static InvalidDataException BadPath(string path) =>
        new($"Unknown shader image '{path}'. Use {Sky} or {Water}.");
    internal static int Width(string path) => path switch {
        Sky => 512, Water => 256, _ => throw BadPath(path)
    };
    internal static int Height(string path) => IsImage(path) ? 256 : throw BadPath(path);
    internal static int Bytes(string path) => Width(path) * Height(path) * 3;
    internal static string Module(string path) => path switch {
        Sky => "lib/sky.glsl", Water => "lib/water.glsl", _ => throw BadPath(path)
    };
    internal static string Source(string path) => path switch {
        Sky => "vec3 studioSky(vec3 rgb, vec2 uv) {\n" +
               "    return mix(rgb, sfSkyImage(sfSkyUV(uv)), sfSkyMask(uv) * sfHasSky());\n}\n",
        Water => "vec3 studioWater(vec3 rgb, vec2 uv) {\n" +
                 "    return mix(rgb, sfWaterImage(sfWaterUV(uv)), sfWaterMask(uv) * sfHasWater() * 0.72);\n}\n",
        _ => throw BadPath(path)
    };

    internal static void CheckEntry(string name, long size)
    {
        if (!Reserved(name)) return;
        if (size != Bytes(name))
            throw new InvalidDataException($"{name} requires exactly {Bytes(name)} bytes ({Width(name)} × {Height(name)} RGB8).");
    }

    private static void RequirePipeline(ProjectArchive p)
    {
        if (!GuestWorkspace.IsGuest(p) || p.Game != "sly3" || p.Manifest["id"]?.ToString() != GuestShaders.Id ||
            p.Manifest["apiVersion"]?.GetValue<int>() != 1 || !p.Entries.ContainsKey(GuestShaders.Pipeline) ||
            !GuestShaders.Stages.All(p.Entries.ContainsKey))
            throw new InvalidDataException("Shader images require a complete Shader Studio v2 project with src/pipeline.json.");
    }

    internal static void Validate(ProjectArchive p)
    {
        if (!Present(p)) return;
        RequirePipeline(p);
        foreach (var (name, data) in p.Entries) CheckEntry(name, data.Length);
    }

    internal static void Set(ProjectArchive project, string path, byte[]? rgb)
    {
        if (!IsImage(path)) throw BadPath(path);
        if (rgb == null) { project.Entries.Remove(path); return; }
        RequirePipeline(project);
        CheckEntry(path, rgb.Length);
        // Project snapshots share byte arrays. Replace the whole value on each
        // import, and never keep a mutable buffer owned by the image decoder.
        project.Entries[path] = (byte[])rgb.Clone();
    }

    private static int PixelBytes(byte flags) =>
        ((flags & 1) != 0 ? Bytes(Sky) : 0) + ((flags & 2) != 0 ? Bytes(Water) : 0);

    // Bytes after the custom section's LEB length, including its short name.
    internal static int SectionBytes(ProjectArchive p)
    {
        Validate(p);
        byte flags = Flags(p);
        return flags == 0 ? 0 : 1 + Encoding.UTF8.GetByteCount(Section) + 1 + PixelBytes(flags);
    }
    private static byte Flags(ProjectArchive p) => (byte)((p.Entries.ContainsKey(Sky) ? 1 : 0) |
        (p.Entries.ContainsKey(Water) ? 2 : 0));

    internal static void Append(ProjectArchive p, BinaryWriter writer)
    {
        int size = SectionBytes(p);
        if (size == 0) return;
        writer.Write((byte)0);
        writer.Write7BitEncodedInt(size);
        writer.Write(Section);
        writer.Write(Flags(p));
        foreach (var path in Paths)
            if (p.Entries.TryGetValue(path, out var data)) writer.Write(data);
    }

    internal static void ValidatePayload(ReadOnlySpan<byte> payload)
    {
        if (payload.IsEmpty || payload[0] is < 1 or > 3 || payload.Length != 1 + PixelBytes(payload[0]))
            throw new InvalidDataException("Invalid slyforge.images.1 flags or RGB8 byte count.");
    }

    // Only called on a fresh isolated compiler or F5 staging folder. The live
    // selector changes after all writes succeed, never between two images.
    internal static void Stage(ProjectArchive p, string root, CancellationToken token)
    {
        Validate(p);
        if (!Present(p)) return;
        string folder = Path.Combine(root, "images");
        if (Path.Exists(folder)) throw new IOException("The shader image staging folder is already in use.");
        if ((Directory.CreateDirectory(folder).Attributes & FileAttributes.ReparsePoint) != 0)
            throw new IOException("Unexpected link in the shader image staging folder.");
        foreach (var path in Paths)
        {
            if (!p.Entries.TryGetValue(path, out var data)) continue;
            token.ThrowIfCancellationRequested();
            using var output = new FileStream(Path.Combine(folder, Path.GetFileName(path)),
                FileMode.CreateNew, FileAccess.Write, FileShare.None);
            output.Write(data);
        }
    }
}

// Allow the generic archive reader to reject oversized binary entries before
// decompression. Unrelated project formats have their own entry rules.
public sealed partial class ProjectArchive
{
    static partial void CheckGuestEntry(JsonObject manifest, string name, long size)
    {
        if (manifest["workspace"]?.ToString() == GuestWorkspace.Schema)
            GuestShaderImages.CheckEntry(name, size);
    }

    partial void CheckGuestFiles()
    {
        if (GuestWorkspace.IsGuest(this)) GuestShaderImages.Validate(this);
    }
}
