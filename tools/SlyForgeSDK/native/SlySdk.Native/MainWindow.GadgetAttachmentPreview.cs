using System.Buffers.Binary;
using System.Globalization;
using System.IO;
using System.Text.Json;
using System.Windows.Media.Media3D;

namespace SlySdk.Native;

public partial class MainWindow
{
    private sealed record GadgetPreviewRig(Model3DGroup Character, IReadOnlyDictionary<int, Matrix3D> Joints);

    private GadgetPreviewRig? LoadGadgetPreviewRig()
    {
        var source = ReadPalModelCatalog(new HashSet<string>(StringComparer.OrdinalIgnoreCase) { "i_trainer" })
            .FirstOrDefault(item => item.CatalogTarget == "i_trainer:128:24");
        if (source is null) return null;
        try
        {
            var bytes = File.ReadAllBytes(source.Value);
            ReadOnlyMemory<byte> json = bytes;
            if (bytes.AsSpan().StartsWith("glTF"u8))
            {
                if (bytes.Length < 20 || !bytes.AsSpan(16, 4).SequenceEqual("JSON"u8))
                    throw new InvalidDataException("Invalid Sly GLB metadata.");
                var length = BinaryPrimitives.ReadInt32LittleEndian(bytes.AsSpan(12, 4));
                if (length <= 0 || length > bytes.Length - 20) throw new InvalidDataException("Invalid Sly GLB JSON length.");
                json = bytes.AsMemory(20, length);
            }
            using var document = JsonDocument.Parse(json);
            var root = document.RootElement;
            var extras = root.GetProperty("extras");
            var basis = extras.GetProperty("palBasis");
            var provenance = extras.GetProperty("palSource");
            if (basis.GetProperty("gltf").GetString() != "(x,z,-y)" || basis.GetProperty("metersPerPalUnit").GetDouble() != 0.01
                || provenance.GetProperty("resourceId").GetString() != "SCES-53409:2:128"
                || provenance.GetProperty("objectKey").GetInt32() != 24)
                return null;
            var nodes = root.GetProperty("nodes");
            var parents = GltfSkinning.ReadParents(nodes);
            var matrices = new Dictionary<int, Matrix3D>();
            var joints = new Dictionary<int, Matrix3D>();
            const string prefix = "PAL_XF_";
            for (int index = 0; index < nodes.GetArrayLength(); index++)
            {
                if (nodes[index].TryGetProperty("name", out var name) && name.GetString() is { } label
                    && label.StartsWith(prefix, StringComparison.Ordinal)
                    && int.TryParse(label.AsSpan(prefix.Length), NumberStyles.None, CultureInfo.InvariantCulture, out var slot))
                    joints.Add(slot, WorldTransform(index, 0));
            }
            if (joints.Count == 0) return null;
            var character = new Model3DGroup();
            var directory = Path.GetDirectoryName(source.Value)!;
            foreach (var part in GltfModels.Read(bytes, relative => GltfModels.ReadSidecar(directory, relative)))
                character.Children.Add(GadgetPreviewSurface(part));
            character.Freeze();
            return new GadgetPreviewRig(character, joints);

            Matrix3D WorldTransform(int index, int depth)
            {
                if (depth > 256) throw new InvalidDataException("Invalid Sly joint hierarchy.");
                if (matrices.TryGetValue(index, out var world)) return world;
                world = GltfModels.NodeTransform(nodes[index]);
                if (parents[index] >= 0) world.Append(WorldTransform(parents[index], depth + 1));
                matrices[index] = world;
                return world;
            }
        }
        catch (Exception issue) when (IsGadgetPreviewError(issue))
        {
            LogBuild(T($"Sly PAL-modelpreview · {issue.Message}", $"Sly PAL model preview · {issue.Message}"), OutputLevel.Warning);
            return null;
        }
    }

    private static Matrix3D GadgetPreviewPlacement(SafeHouseGadgetModels.Attachment attachment, Matrix3D joint)
    {
        // SafeHouse converts attachment (x,y,z) to game (z,x,y). The PAL catalog converts
        // game (x,y,z) back to (x,z,-y). In the preview the two bases compose to Y +90°.
        var transform = Matrix3D.Identity;
        transform.Scale(new Vector3D(attachment.Scale, attachment.Scale, attachment.Scale));
        transform.Rotate(new Quaternion(new Vector3D(1, 0, 0), attachment.Rotation[0]));
        transform.Rotate(new Quaternion(new Vector3D(0, 1, 0), attachment.Rotation[1]));
        transform.Rotate(new Quaternion(new Vector3D(0, 0, 1), attachment.Rotation[2]));
        transform.Translate(new Vector3D(attachment.Offset[0], attachment.Offset[1], attachment.Offset[2]));
        transform.Rotate(new Quaternion(new Vector3D(0, 1, 0), 90));
        transform.Append(joint);
        return transform;
    }

    private static GeometryModel3D GadgetPreviewSurface(GltfModels.Part part)
    {
        var material = new DiffuseMaterial(CreateSurfaceBrush(part));
        return new GeometryModel3D(part.Geometry, material) { BackMaterial = material };
    }

    private static bool IsGadgetPreviewError(Exception issue) => issue is IOException or InvalidDataException
        or UnauthorizedAccessException or JsonException or InvalidOperationException or ArgumentException or NotSupportedException
        or KeyNotFoundException or IndexOutOfRangeException or OverflowException or FormatException;
}
