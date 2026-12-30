using System.IO;
using System.Text.Json;
using System.Text.Json.Serialization;

namespace SlySdk.Native;

// Keep the local reference in editor/vehicle-reference.json. A project stores an ordered
// list of part keys, sparse edits to these parts, and geometry the author added themselves.
internal static class VehicleModelEdits
{
    internal const string PathInProject = GuestVehicleLink.EditKey;
    private const int MaxBytes = 16 * 1024 * 1024;
    private static readonly JsonSerializerOptions Options = new()
    {
        DefaultIgnoreCondition = JsonIgnoreCondition.WhenWritingNull,
        UnmappedMemberHandling = JsonUnmappedMemberHandling.Disallow
    };

    internal static bool Supports(SafeHouseVehicleLibrary.Vehicle? v) => v is { CanExtractModel:true } &&
        (v is { World:"p_at_sea", Kind:"ship" } or { World:"h_dogfight", Kind:"biplane" }
            or { World:"c_ext", Kind:"rc-car" or "rc-helicopter" }
            or { World:"o_quarry", Kind:"dump-truck" });
    internal static bool Linked(ProjectArchive? p) => ObjectSamples.Mode(p) != null &&
        p!.Entries.ContainsKey(PathInProject);

    private sealed record Patch<T>(int Length, Dictionary<int,T> Items) where T : struct
    {
        internal static Patch<T>? Diff(T[]? source, T[]? target)
        {
            source ??= [];
            target ??= [];
            if (source.SequenceEqual(target)) return null;
            var changes = new Dictionary<int,T>();
            for (int i = 0; i < target.Length; ++i)
                if (i >= source.Length || !Equals(source[i], target[i])) changes.Add(i, target[i]);
            return new(target.Length, changes);
        }

        internal T[] Apply(T[]? source, int limit)
        {
            if (Length < 0 || Length > limit || Items == null || Items.Count > Length ||
                Items.Keys.Any(k => k < 0 || k >= Length)) throw Invalid();
            var result = new T[Length];
            for (int i = 0; i < Length; ++i)
                result[i] = Items.TryGetValue(i, out var item) ? item
                    : source != null && i < source.Length ? source[i] : throw Invalid();
            return result;
        }
    }

    private sealed record Part(string? Key, ModelBuilderPart? Added = null, string? Name = null,
        ModelBuilderPoint? Translation = null, ModelBuilderPoint? Rotation = null, ModelBuilderPoint? Scale = null,
        ModelBuilderPoint? Pivot = null, bool ResetPivot = false, string? Color = null,
        ModelBuilderUv? UvScale = null, ModelBuilderUv? UvOffset = null,
        byte[]? Texture = null, bool ClearTexture = false,
        Patch<ModelBuilderPoint>? Points = null, Patch<ModelBuilderTriangle>? Faces = null);
    private sealed record Edits(int Version, string? Name, Part[]? Parts,
        ModelBuilderAttachmentPoint[]? Attachments = null, ModelBuilderDoorMotion[]? Motions = null);

    private static InvalidDataException Invalid() =>
        new("The edits do not match this local vehicle model. Check the game edition and project revision.");

    internal static void Link(ProjectArchive project) =>
        project.Entries[PathInProject] = JsonSerializer.SerializeToUtf8Bytes(new Edits(1,null,null), Options);

    internal static byte[] Encode(ModelBuilderDocument original, ModelBuilderDocument edited)
    {
        edited.Validate();
        var byKey = original.Parts.ToDictionary(p => p.LocalReference ?? throw Invalid());
        var parts = edited.Parts.Select(p =>
        {
            if (p.LocalReference is not { } key) return new Part(null, p);
            if (!byKey.TryGetValue(key, out var basis)) throw Invalid();
            var replaceTexture = p.Png != null && !p.Png.AsSpan().SequenceEqual(basis.Png);
            return new Part(key, Name:p.Name != basis.Name ? p.Name : null,
                Translation:p.Translation != basis.Translation ? p.Translation : null,
                Rotation:p.Rotation != basis.Rotation ? p.Rotation : null,
                Scale:p.Scale != basis.Scale ? p.Scale : null,
                Pivot:p.Pivot != basis.Pivot ? p.Pivot : null,
                ResetPivot:p.Pivot == null && basis.Pivot != null,
                Color:p.Hex != basis.Hex ? p.Hex : null,
                UvScale:p.UvScale != basis.UvScale ? p.UvScale : null,
                UvOffset:p.UvOffset != basis.UvOffset ? p.UvOffset : null,
                Texture:replaceTexture ? p.Png : null, ClearTexture:p.Png == null && basis.Png != null,
                Points:Patch<ModelBuilderPoint>.Diff(basis.Vertices,p.Vertices),
                Faces:Patch<ModelBuilderTriangle>.Diff(basis.Topology,p.Topology));
        }).ToArray();
        var bytes = JsonSerializer.SerializeToUtf8Bytes(
            new Edits(1,edited.Name,parts,edited.AttachmentPoints,edited.DoorMotions), Options);
        if (bytes.Length > MaxBytes) throw Invalid();
        return bytes;
    }

    internal static IEnumerable<(int Index, string Name, byte[] Png)> Textures(byte[] bytes)
    {
        if (bytes.Length > MaxBytes) throw Invalid();
        var edits = JsonSerializer.Deserialize<Edits>(bytes, Options);
        if (edits?.Version != 1 || edits.Parts?.Length > ModelBuilderDocument.MaxParts) throw Invalid();
        if (edits.Parts == null) yield break;
        for (int i = 0; i < edits.Parts.Length; ++i)
        {
            var change = edits.Parts[i] ?? throw Invalid();
            var png = change.Key == null ? change.Added?.Png : change.Texture;
            if (png != null && !change.ClearTexture)
                yield return (i, change.Name ?? change.Added?.Name ?? change.Key ?? $"#{i+1}", png);
        }
    }

    internal static ModelBuilderDocument Apply(ModelBuilderDocument original, byte[] bytes)
    {
        if (bytes.Length > MaxBytes) throw Invalid();
        var edits = JsonSerializer.Deserialize<Edits>(bytes, Options);
        if (edits?.Version != 1) throw Invalid();
        if (edits.Parts == null && edits.Name == null) return original;
        if (edits.Name == null || edits.Parts is not { Length: >0 and <= ModelBuilderDocument.MaxParts }) throw Invalid();
        var byKey = original.Parts.ToDictionary(p => p.LocalReference ?? throw Invalid());
        var parts = edits.Parts.Select(change =>
        {
            if (change == null) throw Invalid();
            if (change.Key == null) return change.Added ?? throw Invalid();
            if (change.Added != null || !byKey.TryGetValue(change.Key, out var basis)) throw Invalid();
            return basis with {
                Name = change.Name ?? basis.Name,
                Translation = change.Translation ?? basis.Translation,
                Rotation = change.Rotation ?? basis.Rotation,
                Scale = change.Scale ?? basis.Scale,
                Pivot = change.ResetPivot ? null : change.Pivot ?? basis.Pivot,
                Hex = change.Color ?? basis.Hex,
                UvScale = change.UvScale ?? basis.UvScale,
                UvOffset = change.UvOffset ?? basis.UvOffset,
                Png = change.ClearTexture ? null : change.Texture ?? basis.Png,
                Vertices = change.Points?.Apply(basis.Vertices, 2048) ?? basis.Vertices,
                Topology = change.Faces?.Apply(basis.Topology, 4096) ?? basis.Topology
            };
        }).ToArray();
        var doc = new ModelBuilderDocument(edits.Name, parts, PreservePartPivots:true,
            AttachmentPoints:edits.Attachments, DoorMotions:edits.Motions);
        doc.Validate();
        return doc;
    }
}
