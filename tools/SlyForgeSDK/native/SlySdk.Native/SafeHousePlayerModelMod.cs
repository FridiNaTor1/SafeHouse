using System.IO;
using System.Text;
using System.Text.Json;
using System.Text.RegularExpressions;

namespace SlySdk.Native;

internal static class SafeHousePlayerModelMod
{
    private const string ProjectPath = "player-model/sly.json";
    private const string PackageFolder = "files/PlayerModels/";
    internal const int MaximumModelSize = 32 * 1024 * 1024;
    internal const string Version = "sly3-player-model:1";
    internal const string VersionArgument = "--sly-player-model-version";
    private static readonly JsonSerializerOptions Json = new(JsonSerializerDefaults.Web) { WriteIndented = true };

    internal sealed record Definition(string Id, string Name, string Asset, int Schema = 1, bool AuthoredPose = false);

    internal static bool HasEdits(ProjectArchive? project) => project?.Entries.ContainsKey(ProjectPath) == true;

    internal static Definition? Read(ProjectArchive project) => Read(project.Entries);

    private static Definition? Read(IReadOnlyDictionary<string, byte[]> entries)
    {
        if (!entries.TryGetValue(ProjectPath, out var bytes)) return null;
        if (bytes.Length is < 2 or > 4096) throw new InvalidDataException("Invalid Sly player model definition size.");
        var value = JsonSerializer.Deserialize<Definition>(bytes, Json)
            ?? throw new InvalidDataException("Missing Sly player model definition.");
        ValidateDefinition(value);
        if (!entries.TryGetValue(value.Asset, out var model)) throw new InvalidDataException("The selected player GLB is missing.");
        ValidateModel(model, value.AuthoredPose);
        return value;
    }

    internal static void Save(ProjectArchive project, Definition definition, byte[] model)
    {
        ValidateDefinition(definition);
        ValidateModel(model, definition.AuthoredPose);
        var metadata = JsonSerializer.SerializeToUtf8Bytes(definition, Json);
        project.Entries[definition.Asset] = model;
        project.Entries[ProjectPath] = metadata;
    }

    internal static bool Remove(ProjectArchive project) => project.Entries.Remove(ProjectPath);

    internal static IEnumerable<(string Path, byte[] Bytes)> PackageEntries(IReadOnlyDictionary<string, byte[]>? files)
    {
        if (files is null || Read(files) is not { } definition) yield break;
        var model = $"{definition.Id}.glb";
        object selector = definition.AuthoredPose
            ? new { schema = 2, pose = "authored", definition.Id, definition.Name, Model = model }
            : new { schema = 1, definition.Id, definition.Name, Model = model };
        yield return ($"{PackageFolder}sly.json", JsonSerializer.SerializeToUtf8Bytes(selector, Json));
        yield return (PackageFolder + model, PlayerGlbBuffer.Pack(files[definition.Asset]));
    }

    internal static async Task CheckRuntimeModel(SafeHouseInstallations.Installation game, ProjectArchive project,
        DirectoryInfo session, string unavailable, string invalid, CancellationToken token)
    {
        if (Read(project) is not { } definition) return;
        await SafeHousePlaytest.RequireCapability(game, VersionArgument, Version, unavailable, token);
        var path = Path.Combine(session.FullName, "player-check.glb");
        var packed = PlayerGlbBuffer.Pack(project.Entries[definition.Asset]);
        await File.WriteAllBytesAsync(path, packed, token);
        var check = definition.AuthoredPose ? "--check-sly-player-pose" : "--check-sly-player-model";
        await SafeHousePlaytest.RequireCapability(game, check, "sly3-player-model:valid",
            invalid, token, path);
    }

    internal static void ValidateModel(byte[] model, bool authoredPose = false)
    {
        if (model.Length is < 20 or > MaximumModelSize || !model.AsSpan(0, 4).SequenceEqual("glTF"u8))
            throw new InvalidDataException("Use an embedded GLB of at most 32 MiB for the Sly player model.");
        using var source = new MemoryStream(model, writable: false);
        if (GltfRig.Read(source) is not { Skins: > 0, Joints.Length: > 0 } rig)
            throw new InvalidDataException("Choose a GLB with a skin and joints.");
        if (!authoredPose && !rig.Joints.Any(joint => Regex.IsMatch(joint.Label,
                @"\s(?:Sly|PAL|USA)_XF_[0-9]+\z", RegexOptions.CultureInvariant)))
            throw new InvalidDataException("The GLB needs a skin with original Sly transform names, such as Sly_XF_73.");
    }

    private static void ValidateDefinition(Definition definition)
    {
        if (definition.Schema != 1 || string.IsNullOrEmpty(definition.Id) || definition.Id == "stock"
            || !Regex.IsMatch(definition.Id, @"\A[a-z0-9](?:[a-z0-9-]{0,62}[a-z0-9])?\z", RegexOptions.CultureInvariant)
            || string.IsNullOrWhiteSpace(definition.Name) || Encoding.UTF8.GetByteCount(definition.Name) > 96
            || definition.Name.Any(char.IsControl) || definition.Asset is null
            || !definition.Asset.StartsWith("assets/models/", StringComparison.Ordinal)
            || !definition.Asset.EndsWith(".glb", StringComparison.OrdinalIgnoreCase))
            throw new InvalidDataException("Invalid player model name, ID or asset path.");
        ProjectArchive.ValidatePath(definition.Asset);
        ProjectArchive.ValidatePath(PackageFolder + definition.Id + ".glb");
    }
}
