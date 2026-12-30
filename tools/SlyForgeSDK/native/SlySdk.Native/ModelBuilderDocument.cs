using System.IO;
using System.Security.Cryptography;
using System.Text.Json;
using System.Text.Json.Serialization;
using System.Text.RegularExpressions;
using System.Windows;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Media.Media3D;

namespace SlySdk.Native;

internal enum ModelBuilderShape { Box, Wedge, Cylinder, Plane }

[JsonConverter(typeof(JsonStringEnumConverter<ModelBuilderAttachmentKind>))]
internal enum ModelBuilderAttachmentKind { Seat, Interaction, Hinge, Light }

internal readonly record struct ModelBuilderPoint(double X, double Y, double Z)
{
    internal Point3D ToPoint() => new(X, Y, Z);
}

internal readonly record struct ModelBuilderUv(double U, double V);

internal sealed record ModelBuilderPart(
    string Name, ModelBuilderShape Shape, ModelBuilderPoint[] Vertices,
    ModelBuilderPoint Translation, ModelBuilderPoint Rotation, ModelBuilderPoint Scale,
    string Hex, ModelBuilderUv UvScale, ModelBuilderUv UvOffset, byte[]? Png = null,
    [property: JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] ModelBuilderTriangle[]? Topology = null,
    [property: JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] ModelBuilderPoint? Pivot = null)
{
    // Kept by with-expressions (including duplicates and undo), never read from a project.
    [JsonIgnore] internal string? LocalReference { get; init; }

    // User-authored GLB topology can have UV seams, disconnected shells or
    // submillimetre bevels. It is editable and exportable without a game link.
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
    public bool ImportedMesh { get; init; }
    [JsonIgnore] internal int? ImportSlot { get; init; }
    [JsonIgnore] internal bool TiledUv => ImportedMesh || LocalReference != null;
}

internal sealed record ModelBuilderAttachmentPoint(string Name, ModelBuilderAttachmentKind Kind,
    ModelBuilderPoint Position, ModelBuilderPoint Rotation);

internal sealed partial record ModelBuilderDocument(string Name, ModelBuilderPart[] Parts, string? ArtifactSha256 = null,
    [property: JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)] bool PreservePartPivots = false,
    [property: JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] ModelBuilderAttachmentPoint[]? AttachmentPoints = null,
    [property: JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] ModelBuilderDoorMotion[]? DoorMotions = null)
{
    internal const int MaxParts = 2048;
    internal const int MaxAttachmentPoints = 32;
    internal const int MaxAttachmentName = 60;
    internal const int MaxPartPngBytes = 4 * 1024 * 1024;
    internal const int MaxAllPngBytes = 16 * 1024 * 1024;
    internal const int MaxPreviewParts = 256;
    internal const int MaxPreviewImages = 128;
    internal const int MaxPreviewPixels = 2 * 1024 * 1024;
    private const int MaxDocumentBytes = 24 * 1024 * 1024;
    private const int CylinderSides = 12;

    internal static ModelBuilderDocument Blank(bool english) => new(english ? "New model" : "Nieuw model", []);

    private sealed record Template(ModelBuilderPoint[] Points, int[][] Faces);

    private static readonly IReadOnlyDictionary<ModelBuilderShape, Template> Templates = new Dictionary<ModelBuilderShape, Template>
    {
        [ModelBuilderShape.Box] = new(
            [new(-.5, 0, -.5), new(.5, 0, -.5), new(.5, 1, -.5), new(-.5, 1, -.5),
                new(-.5, 0, .5), new(.5, 0, .5), new(.5, 1, .5), new(-.5, 1, .5)],
            [[0, 3, 2, 1], [4, 5, 6, 7], [0, 1, 5, 4], [3, 7, 6, 2], [0, 4, 7, 3], [1, 2, 6, 5]]),
        [ModelBuilderShape.Wedge] = new(
            [new(-.5, 0, -.5), new(.5, 0, -.5), new(-.5, 0, .5), new(.5, 0, .5), new(-.5, 1, .5), new(.5, 1, .5)],
            [[0, 1, 3, 2], [2, 3, 5, 4], [0, 2, 4], [1, 5, 3], [0, 4, 5, 1]]),
        [ModelBuilderShape.Cylinder] = Cylinder(),
        [ModelBuilderShape.Plane] = new(
            [new(-.5, 0, -.5), new(.5, 0, -.5), new(.5, 0, .5), new(-.5, 0, .5)], [[0, 3, 2, 1]])
    };

    internal static ModelBuilderPart Primitive(ModelBuilderShape shape, string name, int order) => new(
        name, shape, Templates[shape].Points.ToArray(), new(order * .28, 0, order * .28), default, new(1, 1, 1),
        "#AD90EB", new(1, 1), default);

    internal static ModelBuilderDocument Read(byte[] data)
    {
        if (data.Length is 0 or > MaxDocumentBytes) throw new InvalidDataException("The model source is too large.");
        var source = JsonSerializer.Deserialize<ModelBuilderDocument>(data)
            ?? throw new InvalidDataException("The project model source is empty.");
        source.Validate();
        return source;
    }

    internal byte[] Encode()
    {
        RequireExportable();
        Validate();
        var bytes = JsonSerializer.SerializeToUtf8Bytes(this);
        if (bytes.Length > MaxDocumentBytes) throw new InvalidDataException("The model source is too large.");
        return bytes;
    }

    internal byte[] BuildGlb()
    {
        RequireExportable();
        return BuildGeometry(localPreview: false);
    }

    private void RequireExportable()
    {
        if (Parts?.Any(part => part?.LocalReference is not null) == true)
            throw new InvalidDataException("Local vehicle parts can only be previewed. Save the edits with their local reference.");
    }

    // Only the private Test World session may consume these bytes. Bake all part
    // transforms and omit the rig, mount nodes and clips for the static preview.
    internal byte[] BuildLocalPreview() => BuildGeometry(localPreview: true);

    private byte[] BuildGeometry(bool localPreview)
    {
        Validate();
        if (Parts.Length == 0) throw new InvalidDataException("Add at least one valid model part.");
        if (localPreview)
        {
            if (Parts.Length > MaxPreviewParts || Parts.Sum(p => TrianglesOf(p).Count()) > MaxCustomModelTriangles)
                throw new InvalidDataException("A Test World preview allows up to 256 parts and 32,768 triangles.");
            ValidatePreviewImages();
        }
        var placements = localPreview || ExportSeparateParts ? new GltfStaticMeshExport.Placement[Parts.Length] : null;
        var parts = Parts.Select((part, index) =>
        {
            ModelBuilderPoint? pivot = null;
            if (localPreview)
                placements![index] = new(part.Name, default, Quaternion.Identity, new(1, 1, 1));
            else if (placements is not null)
            {
                var partPivot = PivotOf(part);
                pivot = partPivot;
                var scale = new Vector3D(part.Scale.X, part.Scale.Y, part.Scale.Z);
                placements[index] = new(part.Name, Transform(part, partPivot), Orientation(part.Rotation), scale);
            }
            var geometry = Mesh(part, pivot).Geometry;
            if (geometry.TriangleIndices.Count == 0) throw new InvalidDataException($"'{part.Name}' has no usable triangles.");
            if (localPreview && geometry.Positions.Any(point => ((Vector3D)point).LengthSquared > 100))
                throw new InvalidDataException($"Keep all of '{part.Name}' within 10 metres of the Test World origin.");
            return new GltfModels.Part(geometry, ReadColor(part.Hex), geometry.TriangleIndices.Count / 3, index, part.Name, null);
        }).ToArray();
        var attachmentNodes = localPreview ? null : AttachmentPoints?.Select(point => new GltfStaticMeshExport.Attachment(
            point.Name, point.Kind.ToString().ToLowerInvariant(), point.Position.ToPoint(), Orientation(point.Rotation))).ToArray();
        var glb = GltfStaticMeshExport.Write(parts, Name, placements, attachmentNodes, localPreview ? null : DoorMotionNodes());
        var result = GltfMaterialEdit.AttachPngs(glb, Parts);
        if (localPreview && result.Length > 32 * 1024 * 1024)
            throw new InvalidDataException("The Test World preview exceeds 32 MiB.");
        return result;
    }

    private void ValidatePreviewImages()
    {
        // AttachPngs shares equal image bytes and texture bindings across materials.
        var images = new HashSet<string>(StringComparer.Ordinal);
        long pixels = 0;
        foreach (var part in Parts)
        {
            if (part.Png is not { } png || !images.Add(Convert.ToHexString(SHA256.HashData(png)))) continue;
            using var stream = new MemoryStream(png, writable: false);
            var image = new PngBitmapDecoder(stream, BitmapCreateOptions.IgnoreColorProfile, BitmapCacheOption.None).Frames[0];
            pixels += (long)image.PixelWidth * image.PixelHeight;
            if (images.Count > MaxPreviewImages || image.PixelWidth > 1024 || image.PixelHeight > 1024 || pixels > MaxPreviewPixels)
                throw new InvalidDataException($"A Test World preview allows {MaxPreviewImages} PNGs up to 1024 pixels per side and 2,097,152 pixels in total.");
        }
    }

    internal static ModelBuilderPoint PivotOf(ModelBuilderPart part)
    {
        if (part.Pivot is { } pivot) return pivot;
        var vertices = part.Vertices;
        return new ModelBuilderPoint(
            (vertices.Min(point => point.X) + vertices.Max(point => point.X)) / 2,
            (vertices.Min(point => point.Y) + vertices.Max(point => point.Y)) / 2,
            (vertices.Min(point => point.Z) + vertices.Max(point => point.Z)) / 2);
    }

    internal static Quaternion Orientation(ModelBuilderPoint degrees)
    {
        var orientX = new Quaternion(new Vector3D(1, 0, 0), degrees.X);
        var orientY = new Quaternion(new Vector3D(0, 1, 0), degrees.Y);
        var orientZ = new Quaternion(new Vector3D(0, 0, 1), degrees.Z);
        var orientation = orientZ * orientY * orientX;
        orientation.Normalize();
        return orientation;
    }

    internal void Validate()
    {
        if (string.IsNullOrWhiteSpace(Name) || Name.Length > 90 || Parts is null || Parts.Length > MaxParts)
            throw new InvalidDataException($"A model needs a name and can contain at most {MaxParts} parts.");
        long pngBytes = 0;
        int customTriangles = 0;
        foreach (var part in Parts)
        {
            if (part is null || string.IsNullOrWhiteSpace(part.Name) || part.Name.Length > 90 || !Templates.TryGetValue(part.Shape, out var template)
                || part.Vertices is null || !ValidTopology(part, template.Points.Length)
                || !VectorInside(part.Translation, -10_000, 10_000) || !VectorInside(part.Rotation, -3600, 3600)
                || !VectorInside(part.Scale, .001, 1000) || part.Vertices.Any(point => !VectorInside(point, -1000, 1000))
                || !Inside(part.UvScale.U, .001, 64) || !Inside(part.UvScale.V, .001, 64)
                || !Inside(part.UvOffset.U, -64, 64) || !Inside(part.UvOffset.V, -64, 64))
                throw new InvalidDataException("A model part contains unsupported geometry or transform values.");
            if (part.Pivot is { } pivot && !VectorInside(pivot, -1000, 1000))
                throw new InvalidDataException($"'{part.Name}' needs finite local pivot coordinates between -1000 and 1000.");
            ReadColor(part.Hex);
            customTriangles += part.Topology?.Length ?? 0;
            if (part.Png is { Length: > MaxPartPngBytes } || (pngBytes += part.Png?.Length ?? 0) > MaxAllPngBytes)
                throw new InvalidDataException("A model allows a 4 MiB PNG per part and up to 16 MiB of PNGs in total.");
        }
        if (customTriangles > MaxCustomModelTriangles)
            throw new InvalidDataException($"A model allows up to {MaxCustomModelTriangles} custom triangles.");
        if (AttachmentPoints is { Length: > 0 } points)
        {
            if (points.Length > MaxAttachmentPoints) throw new InvalidDataException($"A model allows up to {MaxAttachmentPoints} mount points.");
            var names = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            names.UnionWith(ExportSeparateParts ? Parts.Select(part => part.Name) : [Name]);
            foreach (var point in points)
            {
                if (point is null || string.IsNullOrWhiteSpace(point.Name) || point.Name.Length > MaxAttachmentName
                    || point.Name.Any(char.IsControl) || !Enum.IsDefined(point.Kind) || !VectorInside(point.Position, -10_000, 10_000)
                    || !VectorInside(point.Rotation, -3600, 3600))
                    throw new InvalidDataException("A mount point needs a name, a valid type, and finite local coordinates and rotation.");
                if (!names.Add(point.Name)) throw new InvalidDataException($"The model already has a node named '{point.Name}'.");
            }
        }
        ValidateDoorMotions();

        static bool VectorInside(ModelBuilderPoint point, double min, double max) =>
            Inside(point.X, min, max) && Inside(point.Y, min, max) && Inside(point.Z, min, max);
        static bool Inside(double value, double min, double max) => value >= min && value <= max;
    }

    internal static Color ReadColor(string text)
    {
        if (text is null || !Regex.IsMatch(text, @"\A#[0-9A-Fa-f]{6}\z"))
            throw new InvalidDataException("Enter a color as #RRGGBB.");
        return (Color)ColorConverter.ConvertFromString(text);
    }

    internal static (MeshGeometry3D Geometry, int[] Vertices) Mesh(ModelBuilderPart part, ModelBuilderPoint? pivot = null)
    {
        var worldPoints = part.Vertices.Select(point => Transform(part, point)).ToArray();
        var points = pivot is { } center
            ? part.Vertices.Select(point => new Point3D(point.X - center.X, point.Y - center.Y, point.Z - center.Z)).ToArray()
            : worldPoints;
        var geometry = new MeshGeometry3D();
        var vertexMap = new List<int>();
        foreach (var triangle in TrianglesOf(part))
        {
            var normal = TriangleNormal(worldPoints, triangle);
            if (normal.LengthSquared < RenderThreshold(part)) continue;
            if (pivot.HasValue) normal = TriangleNormal(points, triangle);
            normal.Normalize();
            AddVertex(triangle.A);
            AddVertex(triangle.B);
            AddVertex(triangle.C);

            void AddVertex(ModelBuilderCorner corner)
            {
                geometry.TriangleIndices.Add(geometry.Positions.Count);
                geometry.Positions.Add(points[corner.Vertex]);
                geometry.Normals.Add(normal);
                geometry.TextureCoordinates.Add(new Point(corner.Uv.U * part.UvScale.U + part.UvOffset.U,
                    corner.Uv.V * part.UvScale.V + part.UvOffset.V));
                vertexMap.Add(corner.Vertex);
            }
        }
        geometry.Freeze();
        return (geometry, vertexMap.ToArray());
    }

    internal static Point3D Transform(ModelBuilderPart part, ModelBuilderPoint point) => PartTransform(part).Transform(point.ToPoint());

    internal static Matrix3D PartTransform(ModelBuilderPart part)
    {
        var transform = Matrix3D.Identity;
        transform.Scale(new Vector3D(part.Scale.X, part.Scale.Y, part.Scale.Z));
        transform.Rotate(new Quaternion(new Vector3D(1, 0, 0), part.Rotation.X));
        transform.Rotate(new Quaternion(new Vector3D(0, 1, 0), part.Rotation.Y));
        transform.Rotate(new Quaternion(new Vector3D(0, 0, 1), part.Rotation.Z));
        transform.Translate(new Vector3D(part.Translation.X, part.Translation.Y, part.Translation.Z));
        return transform;
    }

    private static Point FaceUv(int count, int corner)
    {
        if (count <= 4) return corner switch { 0 => new(0, 1), 1 => new(1, 1), 2 => new(1, 0), _ => new(0, 0) };
        var angle = corner * 2 * Math.PI / count;
        return new Point(.5 + .5 * Math.Cos(angle), .5 + .5 * Math.Sin(angle));
    }

    private static Template Cylinder()
    {
        var points = new ModelBuilderPoint[CylinderSides * 2];
        var faces = new List<int[]> { Enumerable.Range(0, CylinderSides).ToArray(),
            Enumerable.Range(CylinderSides, CylinderSides).Reverse().ToArray() };
        for (int index = 0; index < CylinderSides; index++)
        {
            var angle = index * 2 * Math.PI / CylinderSides;
            var next = (index + 1) % CylinderSides;
            points[index] = new(.5 * Math.Cos(angle), 0, .5 * Math.Sin(angle));
            points[index + CylinderSides] = points[index] with { Y = 1 };
            faces.Add([index, index + CylinderSides, next + CylinderSides, next]);
        }
        return new Template(points, faces.ToArray());
    }
}
