using System.Globalization;
using System.IO;
using System.Security.Cryptography;
using System.Text.Json;
using System.Windows;
using System.Windows.Media;
using System.Windows.Media.Media3D;

namespace SlySdk.Native;

// Selection-only materials. Leave the geometry-only scene importer and project exports untouched.
internal sealed class ModelLibraryTextures
{
    private sealed record Paint(Color? Color = null, string? Image = null, string? Hash = null);
    private sealed record Mesh(string? File, string? ObjSha256);
    private sealed record Index(Mesh[] Resources);
    private sealed record Link(string Mesh, int FirstFace, int FaceCount, string Selection, string? SelectedPng);
    private sealed record MaterialLinks(Link[] Links);
    private sealed record ImageDigest(string File, string PngSha256);
    private sealed record Images(ImageDigest[] Bindings);
    private sealed record Section(int First, int Count, Paint Paint);
    private sealed record PalMesh(string Hash, Section[] Sections);
    private static readonly JsonSerializerOptions Json = new() { PropertyNamingPolicy = JsonNamingPolicy.SnakeCaseLower };
    private Dictionary<string, PalMesh>? catalog;

    internal IReadOnlyList<GltfModels.Part> Read(string path, CancellationToken token)
    {
        var parts = LocalPalMeshes.Read(path);
        token.ThrowIfCancellationRequested();
        try
        {
            var faces = new Paint?[parts.Sum(p => p.Triangles)];
            var world = new FileInfo(path).Directory!;
            bool pal = world.Parent is { Name: "meshes" } root && File.Exists(Path.Combine(root.FullName, "batch-all.json"));
            if (pal && (catalog ??= PalIndex(world.Parent!)).TryGetValue(world.Name + "/" + Path.GetFileName(path), out var linked))
            {
                if (linked.Sections.Length == 0) return parts;
                using var input = File.OpenRead(path);
                if (!Matches(input, linked.Hash)) return parts;
                foreach (var section in linked.Sections)
                    Array.Fill(faces, section.Paint, section.First, section.Count);
            }
            else { pal = false; ReadMtl(path, faces, token); }
            if (faces.All(p => p == null)) return parts;

            var surfaces = new Dictionary<Paint, GltfBaseColor.Texture?>();
            var result = new List<GltfModels.Part>();
            int start = 0;
            foreach (var part in parts)
            {
                var mesh = part.Geometry;
                bool uv = mesh.TextureCoordinates.Count == mesh.Positions.Count;
                // Helix flips OBJ V. The PAL exporter already wrote the native top-down UVs.
                var coords = pal && uv ? new PointCollection(mesh.TextureCoordinates.Select(p => new Point(p.X, 1 - p.Y)))
                    : mesh.TextureCoordinates;
                foreach (var group in Enumerable.Range(0, part.Triangles).GroupBy(i => faces[start + i]))
                {
                    token.ThrowIfCancellationRequested();
                    var paint = group.Key;
                    GltfBaseColor.Texture? texture = null;
                    if (uv && paint?.Image != null && !surfaces.TryGetValue(paint, out texture) && surfaces.Count < 64)
                        surfaces[paint] = texture = LoadTexture(paint);
                    var indices = new Int32Collection();
                    foreach (var face in group)
                        for (int n = 0; n < 3; n++) indices.Add(mesh.TriangleIndices[face * 3 + n]);
                    var geometry = new MeshGeometry3D { Positions = mesh.Positions, Normals = mesh.Normals,
                        TextureCoordinates = coords, TriangleIndices = indices };
                    geometry.Freeze();
                    result.Add(part with { Geometry = geometry, Triangles = indices.Count / 3,
                        Color = paint?.Color ?? part.Color, BaseColor = texture });
                }
                start += part.Triangles;
            }
            return result;
        }
        catch (Exception issue) when (Unavailable(issue)) { return parts; }
    }

    private static bool Unavailable(Exception issue) => issue is IOException or InvalidDataException or UnauthorizedAccessException
        or JsonException or ArgumentException or FormatException or InvalidOperationException or NotSupportedException
        or System.Runtime.InteropServices.COMException or OverflowException;

    private static bool Matches(Stream input, string hash) =>
        Convert.ToHexString(SHA256.HashData(input)).Equals(hash, StringComparison.OrdinalIgnoreCase);

    private static GltfBaseColor.Texture? LoadTexture(Paint paint)
    {
        try
        {
            using var input = File.OpenRead(paint.Image!);
            if (input.Length is <= 0 or > 32 * 1024 * 1024 || paint.Hash != null && !Matches(input, paint.Hash)) return null;
            input.Position = 0;
            var bitmap = GltfBaseColor.DecodeImage(input);
            var pixels = GltfBaseColor.StyleImage(bitmap, paint.Color ?? Colors.White, "OPAQUE", 0);
            return new(pixels, bitmap, TileMode.Tile);
        }
        catch (Exception issue) when (Unavailable(issue)) { return null; }
    }

    // Only the material linker's invariant bindings select a specific palette and frame.
    // Index local manifests once per library dialog, never while populating the list.
    private static Dictionary<string, PalMesh> PalIndex(DirectoryInfo meshes)
    {
        static T Load<T>(string path) where T : class
        {
            using var file = File.OpenRead(path);
            if (file.Length > 64 * 1024 * 1024) throw new InvalidDataException();
            return JsonSerializer.Deserialize<T>(file, Json) ?? throw new InvalidDataException();
        }
        var assets = meshes.Parent!.FullName;
        var textures = Path.Combine(assets, "textures", "batch");
        var links = Load<MaterialLinks>(Path.Combine(meshes.Parent.Parent!.FullName, "analysis", "pal-mesh-material-links.json"))
            .Links.Where(x => x.Selection == "invariant" && x.SelectedPng != null)
            .ToLookup(x => x.Mesh.Replace('\\', '/'), StringComparer.OrdinalIgnoreCase);
        var images = Load<Images>(Path.Combine(textures, "batch-all.json")).Bindings.DistinctBy(x => x.File)
            .ToDictionary(x => x.File, x => x.PngSha256);
        var paints = links.SelectMany(group => group).Select(link => link.SelectedPng!).Distinct()
            .Where(images.ContainsKey).ToDictionary(file => file, file =>
                new Paint(Image: LocalFile(textures, file, ".png"), Hash: images[file]));
        return Load<Index>(Path.Combine(meshes.FullName, "batch-all.json")).Resources
            .Where(x => x.File != null && x.ObjSha256 != null)
            .ToDictionary(x => x.File!.Replace('\\', '/'), x => new PalMesh(x.ObjSha256!,
                links[x.File!.Replace('\\', '/')].Where(link => paints.ContainsKey(link.SelectedPng!))
                .Select(link => new Section(link.FirstFace, link.FaceCount, paints[link.SelectedPng!])).ToArray()),
                StringComparer.OrdinalIgnoreCase);
    }

    private static string? LocalFile(string directory, string relative, params string[] extensions)
    {
        relative = relative.Trim('"');
        if (Path.IsPathRooted(relative) || relative.Contains(':') ||
            !extensions.Contains(Path.GetExtension(relative), StringComparer.OrdinalIgnoreCase)) return null;
        var file = directory;
        foreach (var segment in relative.Split('/', '\\'))
        {
            if (segment == ".." || segment.EndsWith(' ')) return null;
            file = Path.Combine(file, segment);
            if (!Path.Exists(file) || (File.GetAttributes(file) & FileAttributes.ReparsePoint) != 0) return null;
        }
        return file;
    }

    private static void ReadMtl(string path, Paint?[] faces, CancellationToken token)
    {
        var colors = new Dictionary<string, Paint>(StringComparer.Ordinal);
        Paint? current = null;
        int offset = 0;
        foreach (var (key, value) in Statements(path))
        {
            token.ThrowIfCancellationRequested();
            if (key == "mtllib" && LocalFile(Path.GetDirectoryName(path)!, value, ".mtl") is { } file)
            {
                if (new FileInfo(file).Length > 1024 * 1024) continue;
                string? name = null;
                foreach (var (field, data) in Statements(file))
                {
                    if (field == "newmtl") colors[name = data] = new Paint();
                    else if (name != null && field == "Kd" && data.Split((char[]?)null, StringSplitOptions.RemoveEmptyEntries)
                        is [var r, var g, var b])
                    {
                        static float Unit(string s) => Math.Clamp(float.Parse(s, CultureInfo.InvariantCulture), 0, 1);
                        colors[name] = colors[name] with { Color = Color.FromScRgb(1, Unit(r), Unit(g), Unit(b)) };
                    }
                    else if (name != null && field == "map_Kd")
                        colors[name] = colors[name] with { Image = LocalFile(Path.GetDirectoryName(file)!, data, ".png", ".jpg", ".jpeg") };
                }
            }
            else if (key == "usemtl") current = colors.GetValueOrDefault(value);
            else if (key == "f")
            {
                int count = value.Split((char[]?)null, StringSplitOptions.RemoveEmptyEntries).Length - 2;
                Array.Fill(faces, current, offset, count);
                offset += count;
            }
        }
        if (offset != faces.Length) throw new InvalidDataException();

        static IEnumerable<(string Key, string Value)> Statements(string file)
        {
            foreach (var raw in File.ReadLines(file))
            {
                var line = raw.Split('#', 2)[0].Trim();
                int at = line.IndexOfAny([' ', '\t']);
                if (at > 0) yield return (line[..at], line[at..].Trim());
            }
        }
    }
}
