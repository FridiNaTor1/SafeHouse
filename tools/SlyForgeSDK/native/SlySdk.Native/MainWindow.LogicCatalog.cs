using System.IO;
using System.Windows.Media.Imaging;
using System.Windows.Media.Media3D;

namespace SlySdk.Native;

internal sealed record LogicCatalogItem(string Name, string World, Func<CancellationToken, IReadOnlyList<GltfModels.Part>> Read)
{
    public string Caption => $"{Name} · {World}";
}

public partial class MainWindow
{
    internal async Task<LogicCatalogItem[]> LogicCatalog(CancellationToken token)
    {
        var game = activeInstallation ?? throw new InvalidOperationException(ChooseGameFilesTip);
        var items = new List<LogicCatalogItem>();
        var paths = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        var paint = new ModelLibraryTextures();
        void Add(BrowserItem row, string world)
        {
            if (IsPendingPose(row) || LinkedTile(row) || !paths.Add(row.Value)) return;
            RequirePortableAsset(row);
            items.Add(new(row.Label, world, cancel => IsPalObj(row)
                ? paint.Read(row.Value, cancel) : ReadGameMesh(row, false)));
        }

        // Index only existing geometry, never start a renderer to extract a pose.
        foreach (var row in GameMeshCatalog(game))
            Add(row, row.CatalogTarget?.Split(':')[0] ?? row.Source);
        if (game.Region == "Europe")
            foreach (var (mesh, world) in LinkedPalObjects(PalWorldCodes(game)))
                Add(new BrowserItem(mesh.Label, mesh.Path), world);

        if (!characterIndexes.TryGetValue(game.ManifestPath, out var index))
            characterIndexes[game.ManifestPath] = index = Task.Run(() => SafeHouseCharacterIndex.Read(game));
        try
        {
            var actors = await index.WaitAsync(token);
            if (game.Region == "USA")
                foreach (var row in ReadUsaCharacterPreviews(game, actors))
                    Add(row, row.CatalogTarget?.Split(':')[0] ?? row.Source);
            foreach (var actor in actors)
            {
                token.ThrowIfCancellationRequested();
                if (SafeHouseCharacterPreview.CachePath(characterCacheRoot, game, actor) is { } file && File.Exists(file))
                    Add(CharacterPose(game, actor, file), actor.World);
            }
        }
        catch (Exception ex) when (items.Count > 0 && ex is IOException or InvalidDataException or UnauthorizedAccessException)
        { Log(ex.Message, true); }
        return items.OrderBy(i => i.Name, StringComparer.OrdinalIgnoreCase).ThenBy(i => i.World).ToArray();
    }

    internal static Model3DGroup LogicCatalogPreview(byte[] glb)
    {
        var group = new Model3DGroup();
        foreach (var part in GltfModels.Read(glb)) group.Children.Add(GadgetPreviewSurface(part));
        group.Freeze();
        return group;
    }
}

internal partial class LogicStudioWindow
{
    private static ModelBuilderDocument CopyGeometry(LogicCatalogItem row, bool textures, bool nl, CancellationToken token)
    {
        var surfaces = row.Read(token);
        token.ThrowIfCancellationRequested();
        // The GLB exporter emits an unshared position, normal, UV and index per corner.
        if (surfaces.Sum(p => (long)p.Triangles) * 108 > 1024 * 1024)
            throw new InvalidDataException(nl ? "Deze vorm is te groot voor een bewerkbaar model van 1 MiB."
                : "This shape exceeds the 1 MiB limit for an editable model.");
        var bounds = Rect3D.Empty;
        foreach (var surface in surfaces)
            foreach (var index in surface.Geometry.TriangleIndices)
                bounds.Union(surface.Geometry.Positions[index]);
        if (bounds.IsEmpty) throw new InvalidDataException(nl ? "Geen geometrie." : "No geometry.");
        var origin = new Point3D(bounds.X + bounds.SizeX / 2, bounds.Y, bounds.Z + bounds.SizeZ / 2);
        var parts = new List<ModelBuilderPart>();
        foreach (var surface in surfaces)
        {
            token.ThrowIfCancellationRequested();
            var mesh = surface.Geometry;
            var indices = mesh.TriangleIndices;
            bool mapped = mesh.TextureCoordinates.Count == mesh.Positions.Count;
            byte[]? png = null;
            if (mapped && textures && surface.BaseColor is { } image)
            {
                using var output = new MemoryStream();
                var encoder = new PngBitmapEncoder();
                encoder.Frames.Add(BitmapFrame.Create(image.SourcePixels));
                encoder.Save(output);
                png = output.ToArray();
            }

            var points = new List<ModelBuilderPoint>();
            var ids = new Dictionary<Point3D, int>();
            var faces = new List<ModelBuilderTriangle>();
            ModelBuilderCorner Corner(int id)
            {
                var point = mesh.Positions[id];
                if (!ids.TryGetValue(point, out int index))
                {
                    ids[point] = index = points.Count;
                    var p = point - origin;
                    points.Add(new(p.X, p.Y, p.Z));
                }
                var uv = mapped ? mesh.TextureCoordinates[id] : default;
                return new(index, new(uv.X, uv.Y));
            }
            void Flush()
            {
                if (faces.Count == 0) return;
                var c = surface.Color;
                parts.Add(new ModelBuilderPart($"Mesh {parts.Count + 1}", ModelBuilderShape.Box, points.ToArray(),
                    default, default, new(1,1,1), $"#{c.R:X2}{c.G:X2}{c.B:X2}", new(1,1), default, png,
                    faces.ToArray()) { ImportedMesh = true });
                points.Clear(); ids.Clear(); faces.Clear();
            }
            for (int i = 0; i < indices.Count; i += 3)
            {
                int a = indices[i], b = indices[i + 1], c = indices[i + 2];
                var p = mesh.Positions[a];
                if (Vector3D.CrossProduct(mesh.Positions[b] - p, mesh.Positions[c] - p).LengthSquared <= 1e-28) continue;
                if (points.Count > 2045 || faces.Count == 4096) Flush();
                faces.Add(new(faces.Count, Corner(a), Corner(b), Corner(c)));
            }
            Flush();
        }
        var name = string.Concat(row.Name.Where(c => !char.IsControl(c))).Trim();
        if (name.Length > 60) name = name[..60];
        return new(name.Length == 0 ? "Model" : name, parts.ToArray(), PreservePartPivots: true);
    }
}
