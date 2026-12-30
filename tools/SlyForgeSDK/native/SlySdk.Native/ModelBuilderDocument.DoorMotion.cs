using System.IO;
using System.Text.Json.Serialization;
using System.Windows.Media.Media3D;

namespace SlySdk.Native;

[JsonConverter(typeof(JsonStringEnumConverter<ModelBuilderDoorAxis>))]
internal enum ModelBuilderDoorAxis { X, Y, Z }

internal sealed record ModelBuilderDoorMotion(string Name, string Part, string Hinge, ModelBuilderDoorAxis Axis,
    double OpenDegrees, double Seconds,
    [property: JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] string[]? LinkedParts = null)
{
    internal IEnumerable<string> MeshParts => new[] { Part }.Concat(LinkedParts ?? []);
}

internal sealed partial record ModelBuilderDocument
{
    internal bool ExportSeparateParts => PreservePartPivots || DoorMotions is { Length: > 0 } || Parts.Any(part => part.Pivot.HasValue);

    private void ValidateDoorMotions()
    {
        if (DoorMotions is not { Length: > 0 } motions) return;
        if (motions.Length > MaxAttachmentPoints) throw new InvalidDataException($"A model allows up to {MaxAttachmentPoints} door motions.");
        var meshes = Parts.ToLookup(part => part.Name, StringComparer.OrdinalIgnoreCase);
        var hinges = (AttachmentPoints ?? []).Where(point => point.Kind == ModelBuilderAttachmentKind.Hinge)
            .Select(point => point.Name).ToHashSet(StringComparer.OrdinalIgnoreCase);
        var names = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        var usedParts = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        var usedHinges = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (var motion in motions)
        {
            if (motion is null || string.IsNullOrWhiteSpace(motion.Name) || motion.Name.Length > MaxAttachmentName
                || motion.Name.Any(char.IsControl) || string.IsNullOrWhiteSpace(motion.Part) || string.IsNullOrWhiteSpace(motion.Hinge)
                || !Enum.IsDefined(motion.Axis) || !double.IsFinite(motion.OpenDegrees) || Math.Abs(motion.OpenDegrees) is < .01 or > 179
                || !double.IsFinite(motion.Seconds) || motion.Seconds is < .05 or > 10)
                throw new InvalidDataException("A door motion needs a name, a hinge axis, 0.01–179° of rotation and a duration of 0.05–10 seconds.");
            if (!hinges.Contains(motion.Hinge))
                throw new InvalidDataException($"'{motion.Name}' needs an existing door hinge.");
            if (!names.Add(motion.Name) || !usedHinges.Add(motion.Hinge))
                throw new InvalidDataException("Each door motion must have a unique name and hinge.");
            foreach (var part in motion.MeshParts)
            {
                if (string.IsNullOrWhiteSpace(part) || meshes[part].Count() != 1)
                    throw new InvalidDataException($"'{motion.Name}' needs uniquely named model parts.");
                if (!usedParts.Add(part))
                    throw new InvalidDataException($"'{part}' can belong to only one door motion.");
            }
        }
    }

    private GltfStaticMeshExport.RigidMotion[]? DoorMotionNodes() => DoorMotions?.Select(motion =>
    {
        var meshes = motion.MeshParts.Select(name =>
            Array.FindIndex(Parts, item => string.Equals(item.Name, name, StringComparison.OrdinalIgnoreCase))).ToArray();
        var hinge = Array.FindIndex(AttachmentPoints!, item => string.Equals(item.Name, motion.Hinge, StringComparison.OrdinalIgnoreCase));
        var opened = Orientation(AttachmentPoints![hinge].Rotation) * DoorDelta(motion, 1);
        opened.Normalize();
        return new GltfStaticMeshExport.RigidMotion(motion.Name, meshes, hinge, (float)motion.Seconds, opened);
    }).ToArray();

    internal static RotateTransform3D PreviewDoorMotion(ModelBuilderDoorMotion motion, ModelBuilderAttachmentPoint hinge, double openness)
    {
        var rotation = Orientation(hinge.Rotation);
        var inverse = rotation;
        inverse.Invert();
        return new RotateTransform3D(new QuaternionRotation3D(rotation * DoorDelta(motion, openness) * inverse), hinge.Position.ToPoint());
    }

    private static Quaternion DoorDelta(ModelBuilderDoorMotion motion, double openness)
    {
        var axis = motion.Axis switch
        {
            ModelBuilderDoorAxis.X => new Vector3D(1, 0, 0),
            ModelBuilderDoorAxis.Y => new Vector3D(0, 1, 0),
            _ => new Vector3D(0, 0, 1)
        };
        return new Quaternion(axis, motion.OpenDegrees * openness);
    }
}
