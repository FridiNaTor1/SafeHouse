using System.Buffers.Binary;
using System.Globalization;
using System.IO;
using System.Text.Json;
using System.Text.RegularExpressions;

namespace SlySdk.Native;

internal static class SafeHouseWorldMeshes
{
    internal const int MaxGlbBytes = 32 * 1024 * 1024;
    private const int MaxTriangles = 32_768;
    private static readonly Regex Imported = new(
        @"^editor: model import ok oid=(?<oid>[1-9]\d*) triangles=(?<triangles>[1-9]\d*)\r?$",
        RegexOptions.Multiline | RegexOptions.CultureInvariant);
    private static readonly Regex ImportFailure = new(
        @"^editor: import: (?<reason>[^\r\n]+)", RegexOptions.Multiline | RegexOptions.CultureInvariant);

    internal sealed record Draft(int Oid, int Group, string TargetPart, string Asset);
    internal sealed record Resolved(Draft Target, byte[] Glb, int Triangles);

    internal static Resolved[] Resolve(IEnumerable<Draft> drafts, IReadOnlyDictionary<string, byte[]>? entries)
    {
        var meshes = new List<Resolved>();
        var targets = new HashSet<int>();
        var assets = new Dictionary<string, (byte[] Bytes, int Triangles)>(StringComparer.Ordinal);
        foreach (var draft in drafts)
        {
            if (draft.Oid <= 0 || draft.Group < 0 || !targets.Add(draft.Oid)
                || string.IsNullOrEmpty(draft.TargetPart) || string.IsNullOrEmpty(draft.Asset)
                || !draft.Asset.StartsWith("assets/models/", StringComparison.OrdinalIgnoreCase)
                || !Path.GetExtension(draft.Asset).Equals(".glb", StringComparison.OrdinalIgnoreCase))
                throw new InvalidDataException("A world mesh edit requires a unique native object, a world part and a project GLB.");
            if (!assets.TryGetValue(draft.Asset, out var asset))
            {
                if (entries is null || !entries.TryGetValue(draft.Asset, out var glb))
                    throw new InvalidDataException($"The queued replacement model is missing from this project: {draft.Asset}");
                assets[draft.Asset] = asset = (glb, ValidateModel(glb));
            }
            meshes.Add(new Resolved(draft, asset.Bytes, asset.Triangles));
        }
        return meshes.ToArray();
    }

    internal static int ValidateModel(byte[] glb, int triangleLimit = MaxTriangles, bool allowRigidAnimation = false)
    {
        if (glb.Length is < 20 or > MaxGlbBytes || !glb.AsSpan().StartsWith("glTF"u8))
            throw new InvalidDataException("A static SafeHouse replacement requires a self-contained glTF 2.0 .glb up to 32 MiB.");
        var jsonLength = BinaryPrimitives.ReadInt32LittleEndian(glb.AsSpan(12, 4));
        if (jsonLength < 0 || jsonLength > glb.Length - 20 || !glb.AsSpan(16, 4).SequenceEqual("JSON"u8))
            throw new InvalidDataException("The binary glTF has no valid JSON chunk.");
        using var document = JsonDocument.Parse(glb.AsMemory(20, jsonLength));
        var root = document.RootElement;
        if (HasEntries("skins") || (!allowRigidAnimation && HasEntries("animations")))
            throw new InvalidDataException(allowRigidAnimation ? "Use rigid mesh animation without a skeleton for this vehicle model."
                : "World mesh replacement accepts static GLBs without skins or animation clips.");
        foreach (var group in new[] { "buffers", "images" })
            if (root.TryGetProperty(group, out var entries) && entries.EnumerateArray().Any(entry =>
                entry.TryGetProperty("uri", out var uri)
                && !(uri.GetString()?.StartsWith("data:", StringComparison.OrdinalIgnoreCase) ?? false)))
                throw new InvalidDataException("Embed all GLB buffers and images in the project model.");

        var meshes = root.GetProperty("meshes");
        var nodes = root.GetProperty("nodes");
        var scene = root.TryGetProperty("scene", out var choice) ? choice.GetInt32() : 0;
        var active = new HashSet<int>();
        foreach (var sceneNode in root.GetProperty("scenes")[scene].GetProperty("nodes").EnumerateArray())
            Visit(sceneNode.GetInt32(), 0);
        for (int id = 0; id < nodes.GetArrayLength(); id++)
        {
            if (!nodes[id].TryGetProperty("mesh", out var mesh)) continue;
            if (nodes[id].TryGetProperty("skin", out _))
                throw new InvalidDataException("World mesh replacement accepts static GLBs without skins.");
            if (!active.Contains(id))
                throw new InvalidDataException("Put all exported mesh objects in the active GLB scene.");
            foreach (var primitive in meshes[mesh.GetInt32()].GetProperty("primitives").EnumerateArray())
                if (primitive.TryGetProperty("targets", out _) || primitive.TryGetProperty("mode", out var mode) && mode.GetInt32() != 4)
                    throw new InvalidDataException("Export static triangles without morph targets for SafeHouse.");
        }
        var parts = GltfModels.Read(glb);
        if (parts.Any(part => part.Geometry.TriangleIndices.Count % 3 != 0))
            throw new InvalidDataException("A mesh primitive has an incomplete triangle.");
        var triangles = parts.Sum(part => part.Triangles);
        if (triangles < 1 || triangles > triangleLimit)
            throw new InvalidDataException(FormattableString.Invariant(
                $"A SafeHouse replacement needs between 1 and {triangleLimit:N0} triangles."));
        if (parts.Any(part => part.Geometry.Positions.Any(point => !double.IsFinite(point.X)
            || !double.IsFinite(point.Y) || !double.IsFinite(point.Z))))
            throw new InvalidDataException("A SafeHouse replacement needs finite vertex positions.");
        return triangles;

        bool HasEntries(string name) => root.TryGetProperty(name, out var values) && values.GetArrayLength() > 0;

        void Visit(int node, int depth)
        {
            if (depth > 256 || !active.Add(node))
                throw new InvalidDataException("The selected GLB contains an invalid node hierarchy.");
            if (nodes[node].TryGetProperty("children", out var children))
                foreach (var child in children.EnumerateArray()) Visit(child.GetInt32(), depth + 1);
        }
    }

    internal static string[] Stage(IReadOnlyList<Resolved> meshes, string worldCode, string session)
    {
        var commands = new string[meshes.Count];
        var staged = new Dictionary<string, string>(StringComparer.Ordinal);
        for (int index = 0; index < meshes.Count; index++)
        {
            var mesh = meshes[index];
            var part = mesh.Target.TargetPart;
            if (!part.StartsWith($"Worlds/{worldCode}/", StringComparison.OrdinalIgnoreCase)
                || !part.EndsWith("/Objects.bin", StringComparison.OrdinalIgnoreCase)
                || part.Contains('\\') || part.Contains(':') || part.Split('/').Any(piece => piece is "." or ".." or ""))
                throw new InvalidDataException($"The queued mesh target OID {mesh.Target.Oid} is not an object part of {worldCode}.");
            if (!staged.TryGetValue(mesh.Target.Asset, out var file))
            {
                staged[mesh.Target.Asset] = file = Path.Combine(session, $"model-{index}.glb");
                File.WriteAllBytes(file, mesh.Glb);
            }
            commands[index] = FormattableString.Invariant($"select:{mesh.Target.Oid};import:{file}");
        }
        return commands;
    }

    internal static void Verify(IReadOnlyList<Resolved> meshes, string runtimeOutput, IReadOnlyList<string> changedParts)
    {
        var markers = Imported.Matches(runtimeOutput);
        if (markers.Count != meshes.Count)
            throw new InvalidDataException(ReadFailure(runtimeOutput)
                ?? "SafeHouse did not confirm every static mesh import. Use a runtime with Sly 3 model import support.");
        for (int index = 0; index < meshes.Count; index++)
        {
            var mesh = meshes[index];
            var marker = markers[index];
            if (marker.Groups["oid"].Value != mesh.Target.Oid.ToString(CultureInfo.InvariantCulture)
                || marker.Groups["triangles"].Value != mesh.Triangles.ToString(CultureInfo.InvariantCulture)
                || !changedParts.Contains("files/" + mesh.Target.TargetPart, StringComparer.OrdinalIgnoreCase))
                throw new InvalidDataException($"SafeHouse imported a different object or triangle count for OID {mesh.Target.Oid}.");
        }
    }

    internal static string? ReadFailure(string runtimeOutput) => ImportFailure.Match(runtimeOutput) is { Success: true } failure
        ? failure.Groups["reason"].Value : null;
}
