using System.IO;
using System.Windows.Media;
using System.Windows.Media.Media3D;
using HelixToolkit.Wpf;

namespace SlySdk.Native;

internal static class LocalPalMeshes
{
    private const int MaxObjBytes = 8 * 1024 * 1024;
    private const int MaxVertices = 250_000;
    private static readonly EnumerationOptions VisibleLocalFiles = new()
    {
        AttributesToSkip = FileAttributes.Hidden | FileAttributes.System | FileAttributes.ReparsePoint
    };

    internal sealed record Entry(string Path, string Label, string World);

    internal static IReadOnlyList<Entry> Index(string directory)
    {
        if (!Directory.Exists(directory)) return [];
        var root = Path.GetFullPath(directory);
        var entries = new List<Entry>();
        AddFolder(root, "");
        foreach (var folder in Directory.EnumerateDirectories(root, "*", VisibleLocalFiles).Order(StringComparer.OrdinalIgnoreCase))
            AddFolder(folder, Path.GetFileName(folder));
        return entries;

        void AddFolder(string path, string world)
        {
            foreach (var file in Directory.EnumerateFiles(path, "*.obj", VisibleLocalFiles).Order(StringComparer.OrdinalIgnoreCase))
            {
                var name = Path.GetFileNameWithoutExtension(file);
                var label = name.StartsWith("SM_", StringComparison.OrdinalIgnoreCase) ? name[3..] : name;
                var separator = label.IndexOf('-');
                if (separator > 0 && separator < label.Length - 1 && label.AsSpan(0, separator).IndexOfAnyExceptInRange('0', '9') < 0)
                    label = label[(separator + 1)..];
                entries.Add(new Entry(file, label, world));
            }
        }
    }

    internal static IReadOnlyList<GltfModels.Part> Read(string path)
    {
        using var source = File.OpenRead(path);
        if (source.Length == 0 || source.Length > MaxObjBytes)
            throw new InvalidDataException("A local PAL mesh must be a non-empty OBJ under 8 MiB.");

        var reader = new ObjReader();
        var model = reader.Read(source, []);
        var parts = new List<GltfModels.Part>();
        var count = 0;
        foreach (var node in model.Children.OfType<GeometryModel3D>())
        {
            if (node.Geometry is not MeshGeometry3D { Positions.Count: > 0, TriangleIndices.Count: > 0 } mesh) continue;
            count += mesh.Positions.Count;
            if (count > MaxVertices) throw new InvalidDataException("The PAL mesh exceeds 250,000 preview vertices.");

            var geometry = new MeshGeometry3D
            {
                Positions = new Point3DCollection(mesh.Positions.Select(point =>
                    new Point3D(point.X * 0.01, point.Z * 0.01, -point.Y * 0.01))),
                Normals = mesh.Normals == null ? new Vector3DCollection() :
                    new Vector3DCollection(mesh.Normals.Select(normal => new Vector3D(normal.X, normal.Z, -normal.Y))),
                TextureCoordinates = mesh.TextureCoordinates ?? new PointCollection(),
                TriangleIndices = mesh.TriangleIndices
            };
            geometry.Freeze();
            parts.Add(new GltfModels.Part(geometry, Color.FromRgb(175, 164, 196), mesh.TriangleIndices.Count / 3,
                MaterialIndex: null, MaterialName: null, BaseColor: null));
        }

        if (parts.Count == 0) throw new InvalidDataException("The PAL mesh contains no preview triangles.");
        return parts;
    }
}
