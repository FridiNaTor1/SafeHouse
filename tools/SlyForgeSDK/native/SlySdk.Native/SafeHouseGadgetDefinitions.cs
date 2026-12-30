using System.IO;
using System.Text;
using System.Text.Encodings.Web;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Text.Json.Serialization;
using System.Text.RegularExpressions;

namespace SlySdk.Native;

internal static class SafeHouseGadgetDefinitions
{
    private const string ProjectFolder = "gadget-definitions/";
    internal const string Version = "sly3-gadget-definition:1";
    internal const string VersionArgument = "--gadget-definition-version";
    internal const string HudVersion = "sly3-gadget-hud:1";
    internal const string HudVersionArgument = "--gadget-hud-version";
    internal const string AudioVersion = "sly3-gadget-audio:1";
    internal const string AudioVersionArgument = "--gadget-audio-version";
    private const int MaxDefinitionBytes = 8192;
    private static readonly UTF8Encoding Utf8 = new(false, true);

    private static readonly JsonSerializerOptions Json = new()
    {
        PropertyNamingPolicy = JsonNamingPolicy.CamelCase,
        UnmappedMemberHandling = JsonUnmappedMemberHandling.Disallow,
        NumberHandling = JsonNumberHandling.Strict,
        DefaultIgnoreCondition = JsonIgnoreCondition.WhenWritingNull,
        Encoder = JavaScriptEncoder.UnsafeRelaxedJsonEscaping,
        WriteIndented = true
    };

    internal sealed record LocalizedText([property: JsonRequired] string Name, [property: JsonRequired] string Description);

    internal sealed record Definition(
        [property: JsonRequired] string Name,
        [property: JsonRequired] string Description,
        double FuelCapacity = 100, double FuelPerSecond = 30, double FuelRecoveryPerSecond = 26,
        double HeatPerSecond = 36, double HeatRecoveryPerSecond = 45,
        double LiftAcceleration = 1200, double MaxRiseSpeed = 650,
        int? StartSound = null, int? StopSound = null, int? OverheatSound = null)
    {
        [JsonRequired]
        public int Schema { get; init; } = 1;
        [JsonRequired]
        public string Behavior { get; init; } = "jetpack";
        public bool? ShowFuelPercent { get; init; }
        public bool? ShowHeatMeter { get; init; }
        public IReadOnlyDictionary<string, LocalizedText>? Localized { get; init; }
        public string? StartSoundFile { get; init; }
        public string? StopSoundFile { get; init; }
        public string? OverheatSoundFile { get; init; }
        public SafeHouseGadgetModels.Attachment? Attachment { get; init; }
    }

    internal static string ProjectPath(string id) => $"{ProjectFolder}{id}.json";
    internal static bool IsSource(string path) => path.StartsWith(ProjectFolder, StringComparison.Ordinal)
        && path.EndsWith(".json", StringComparison.Ordinal);

    internal static bool HasEdits(ProjectArchive? project) =>
        project?.Entries.Keys.Any(path => path.StartsWith(ProjectFolder, StringComparison.Ordinal)) == true;

    internal static Dictionary<string, Definition> Read(ProjectArchive project) =>
        ReadEntries(project.Entries).ToDictionary(entry => entry.Id, entry => ReadDefinition(entry.Id, entry.Bytes), StringComparer.Ordinal);

    internal static bool UsesExtendedHud(ProjectArchive project) => Read(project).Values.Any(definition =>
        definition.ShowFuelPercent.HasValue || definition.ShowHeatMeter.HasValue || definition.Localized is not null);
    internal static bool UsesCustomAudio(ProjectArchive project) => Read(project).Values.Any(definition =>
        definition.StartSoundFile is not null || definition.StopSoundFile is not null || definition.OverheatSoundFile is not null);
    internal static bool UsesAttachment(ProjectArchive project) => Read(project).Values.Any(definition => definition.Attachment is not null);

    internal static bool IsOwnedAsset(string path) => path.StartsWith(SafeHouseGadgetSoundFiles.ProjectFolder, StringComparison.Ordinal)
        || path.StartsWith(SafeHouseGadgetModels.ProjectFolder, StringComparison.Ordinal);

    internal static string WriteJson(Definition definition) => JsonSerializer.Serialize(definition, Json);

    internal static Definition ParseJson(string text)
    {
        if (Utf8.GetByteCount(text) > MaxDefinitionBytes)
            throw new InvalidDataException("A gadget definition can contain up to 8192 UTF-8 bytes.");
        return Parse(Utf8.GetBytes(text));
    }

    internal static bool Save(ProjectArchive project, IReadOnlyDictionary<string, Definition> definitions,
        IReadOnlyDictionary<string, byte[]>? draftAssets = null)
    {
        var stored = ReadEntries(project.Entries).ToDictionary(entry => ProjectPath(entry.Id), entry => entry.Bytes);
        var updates = definitions.ToDictionary(entry => ProjectPath(entry.Key), entry =>
        {
            ValidateId(entry.Key);
            Validate(entry.Value);
            var bytes = JsonSerializer.SerializeToUtf8Bytes(entry.Value, Json);
            _ = ReadDefinition(entry.Key, bytes);
            return bytes;
        });
        foreach (var (id, definition) in definitions)
        {
            foreach (var soundEvent in SafeHouseGadgetSoundFiles.Events)
            {
                if (SafeHouseGadgetSoundFiles.GetFile(definition, soundEvent) is null) continue;
                var path = SafeHouseGadgetSoundFiles.ProjectPath(id, soundEvent);
                var file = GetSoundFile(draftAssets, project.Entries, path);
                updates.Add(path, file);
            }
            if (definition.Attachment is not null)
            {
                var path = SafeHouseGadgetModels.ProjectPath(id);
                updates.Add(path, GetModelFile(draftAssets, project.Entries, path));
            }
        }
        foreach (var (path, file) in project.Entries.Where(item => IsOwnedAsset(item.Key)))
            stored.Add(path, file);
        if (stored.Count == updates.Count && updates.All(entry =>
                stored.TryGetValue(entry.Key, out var previous) && previous.AsSpan().SequenceEqual(entry.Value)))
            return false;
        foreach (var path in stored.Keys.Where(path => !updates.ContainsKey(path))) project.Entries.Remove(path);
        foreach (var (path, bytes) in updates) project.Entries[path] = bytes;
        return true;
    }

    internal static IEnumerable<(string Path, byte[] Bytes)> PackageEntries(
        IReadOnlyDictionary<string, byte[]>? files, JsonObject manifest)
    {
        if (files is null) yield break;
        foreach (var (id, bytes) in ReadEntries(files))
        {
            var definition = ReadDefinition(id, bytes);
            string owner = manifest["id"]?.GetValue<string>() ?? throw new InvalidDataException("A gadget mod needs a package ID.");
            string path = $"files/Gadgets/Definitions/{owner}/{id}.json";
            if (ProjectArchive.ValidatePath(path).Length != 5)
                throw new InvalidDataException("Invalid gadget package owner.");
            yield return (path, bytes);
            foreach (var soundEvent in SafeHouseGadgetSoundFiles.Events)
            {
                if (SafeHouseGadgetSoundFiles.GetFile(definition, soundEvent) is not { } name) continue;
                var source = SafeHouseGadgetSoundFiles.ProjectPath(id, soundEvent);
                yield return ($"files/Gadgets/Definitions/{owner}/Audio/{name}", GetSoundFile(null, files, source));
            }
            if (definition.Attachment is { } attachment)
                yield return ($"files/Gadgets/Definitions/{owner}/Models/{attachment.File}",
                    GetModelFile(null, files, SafeHouseGadgetModels.ProjectPath(id)));
        }
    }

    private static IEnumerable<(string Id, byte[] Bytes)> ReadEntries(IReadOnlyDictionary<string, byte[]> entries)
    {
        foreach (var (path, bytes) in entries.OrderBy(item => item.Key, StringComparer.Ordinal))
        {
            if (!path.StartsWith(ProjectFolder, StringComparison.Ordinal)) continue;
            string id = Path.GetFileNameWithoutExtension(path);
            ValidateId(id);
            if (path != ProjectPath(id)) throw new InvalidDataException("Invalid gadget project path: " + path);
            yield return (id, bytes);
        }
    }

    internal static void ValidateId(string id)
    {
        if (!Regex.IsMatch(id, @"\A[a-z0-9](?:[a-z0-9-]{0,46}[a-z0-9])?\z", RegexOptions.CultureInvariant))
            throw new InvalidDataException("A gadget ID must have 1–48 lowercase letters, digits or internal hyphens.");
        ProjectArchive.ValidatePath(ProjectPath(id));
    }

    private static Definition ReadDefinition(string id, byte[] bytes)
    {
        var definition = Parse(bytes);
        foreach (var soundEvent in SafeHouseGadgetSoundFiles.Events)
        {
            var name = SafeHouseGadgetSoundFiles.GetFile(definition, soundEvent);
            if (name is not null && name != SafeHouseGadgetSoundFiles.FileName(id, soundEvent))
                throw new InvalidDataException($"Use the WAV picker for the {soundEvent} sound of ‘{id}’.");
        }
        if (definition.Attachment is { } attachment) SafeHouseGadgetModels.Validate(attachment, id);
        return definition;
    }

    private static byte[] GetSoundFile(IReadOnlyDictionary<string, byte[]>? draft,
        IReadOnlyDictionary<string, byte[]> stored, string path)
    {
        var file = GetAsset(draft, stored, path);
        SafeHouseGadgetSoundFiles.Validate(file);
        return file;
    }

    private static byte[] GetModelFile(IReadOnlyDictionary<string, byte[]>? draft,
        IReadOnlyDictionary<string, byte[]> stored, string path)
    {
        var file = GetAsset(draft, stored, path);
        SafeHouseGadgetModels.ValidateGlb(file);
        return file;
    }

    private static byte[] GetAsset(IReadOnlyDictionary<string, byte[]>? draft, IReadOnlyDictionary<string, byte[]> stored, string path)
    {
        if (draft?.TryGetValue(path, out var file) != true && !stored.TryGetValue(path, out file))
            throw new InvalidDataException("Missing gadget asset: " + path);
        return file!;
    }

    private static Definition Parse(byte[] bytes)
    {
        if (bytes.Length is < 2 or > MaxDefinitionBytes) throw new InvalidDataException("Invalid gadget definition size.");
        using var document = JsonDocument.Parse(bytes);
        var node = document.RootElement;
        if (node.ValueKind != JsonValueKind.Object) throw new InvalidDataException("A gadget definition must be a JSON object.");
        CheckJsonFields(node);
        var definition = node.Deserialize<Definition>(Json) ?? throw new InvalidDataException("Missing gadget definition.");
        Validate(definition);
        return definition;
    }

    internal static void Validate(Definition definition)
    {
        if (definition.Schema != 1 || definition.Behavior != "jetpack")
            throw new InvalidDataException("The supported gadget behavior is jetpack (schema 1).");
        ValidateText(definition.Name, "name", 48);
        ValidateText(definition.Description, "description", 180);
        if (definition.Attachment is { } attachment) SafeHouseGadgetModels.Validate(attachment);
        if (definition.Localized is { } locales)
        {
            if (locales.Count > 20) throw new InvalidDataException("Use up to 20 gadget localizations.");
            foreach (var (locale, text) in locales)
            {
                if (locale.Length > 35 || !Regex.IsMatch(locale, @"\A[a-z]{2,8}(?:-[a-z0-9]{1,8})*\z", RegexOptions.CultureInvariant))
                    throw new InvalidDataException($"Invalid language code ‘{locale}’. Use lowercase codes such as nl or nl-be.");
                if (text is null) throw new InvalidDataException($"Missing translation for ‘{locale}’.");
                ValidateText(text.Name, $"{locale} name", 48);
                ValidateText(text.Description, $"{locale} description", 180);
            }
        }
        InRange(definition.FuelCapacity, 1, 1000, "fuelCapacity");
        InRange(definition.FuelPerSecond, 0.1, 1000, "fuelPerSecond");
        InRange(definition.FuelRecoveryPerSecond, 0, 1000, "fuelRecoveryPerSecond");
        InRange(definition.HeatPerSecond, 0.1, 1000, "heatPerSecond");
        InRange(definition.HeatRecoveryPerSecond, 0.1, 1000, "heatRecoveryPerSecond");
        InRange(definition.LiftAcceleration, 100, 10000, "liftAcceleration");
        InRange(definition.MaxRiseSpeed, 50, 3000, "maxRiseSpeed");
        if (definition.StartSound is < 0 or > 65535 || definition.StopSound is < 0 or > 65535
            || definition.OverheatSound is < 0 or > 65535)
            throw new InvalidDataException("Sound IDs must be whole numbers from 0 to 65535.");
    }

    private static void ValidateText(string? value, string label, int limit)
    {
        if (string.IsNullOrWhiteSpace(value) || Utf8.GetByteCount(value) > limit
            || value.Any(character => char.IsControl(character) || character == '&'))
            throw new InvalidDataException($"Use 1–{limit} UTF-8 bytes of plain text for the gadget {label}.");
    }

    private static void CheckJsonFields(JsonElement value)
    {
        var names = new HashSet<string>(StringComparer.Ordinal);
        foreach (var property in value.EnumerateObject())
        {
            if (!names.Add(property.Name) || property.Value.ValueKind == JsonValueKind.Null)
                throw new InvalidDataException($"Use a unique field with a value for ‘{property.Name}’.");
            if (property.Value.ValueKind == JsonValueKind.Object) CheckJsonFields(property.Value);
        }
    }

    private static void InRange(double value, double minimum, double maximum, string field)
    {
        if (!double.IsFinite(value) || value < minimum || value > maximum)
            throw new InvalidDataException(FormattableString.Invariant($"{field} must be {minimum}–{maximum}."));
    }
}
