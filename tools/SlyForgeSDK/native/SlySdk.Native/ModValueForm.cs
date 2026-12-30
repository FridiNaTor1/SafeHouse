using System.Globalization;
using System.IO;
using System.Security.Cryptography;
using System.Text;
using System.Text.Encodings.Web;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Text.Json.Serialization;

namespace SlySdk.Native;

internal static class ModValueForm
{
    private const string Folder = "editor/forms/";
    private const string JetpackTarget = "gadget-definitions/jetpack.json";
    private const string JetpackLayout = Folder + "jetpack.json";
    private static readonly JsonSerializerOptions Json = new()
    {
        PropertyNamingPolicy = JsonNamingPolicy.CamelCase,
        UnmappedMemberHandling = JsonUnmappedMemberHandling.Disallow,
        DefaultIgnoreCondition = JsonIgnoreCondition.WhenWritingNull,
        Encoder = JavaScriptEncoder.UnsafeRelaxedJsonEscaping,
        WriteIndented = true
    };

    internal sealed record Layout(
        [property: JsonRequired] int Version,
        [property: JsonRequired] string Target,
        [property: JsonRequired] string Title,
        [property: JsonRequired] Field[] Fields,
        string? TitleNl = null);

    internal sealed record Field(
        [property: JsonRequired] string Path,
        [property: JsonRequired] string Label,
        string? LabelNl = null, string? Section = null, string? SectionNl = null,
        string? Help = null, string? HelpNl = null, string? Widget = null,
        decimal? Min = null, decimal? Max = null, decimal? Step = null,
        JsonNode? Default = null, JsonNode[]? Choices = null);

    internal sealed record Binding(Field Field, JsonNode Parent, string Key, JsonNode Value)
    {
        internal void Write(JsonNode value)
        {
            if (Parent is JsonObject obj) obj[Key] = value;
            else ((JsonArray)Parent)[int.Parse(Key, CultureInfo.InvariantCulture)] = value;
        }
    }

    internal static bool IsSource(string path) => path.StartsWith(Folder, StringComparison.Ordinal)
        && path.EndsWith(".json", StringComparison.OrdinalIgnoreCase);

    internal static bool IsTarget(string path) => path.EndsWith(".json", StringComparison.OrdinalIgnoreCase)
        && !path.StartsWith("editor/", StringComparison.OrdinalIgnoreCase)
        && !string.Equals(path, "mod.json", StringComparison.OrdinalIgnoreCase);

    internal static string SourcePath(string target) => target == JetpackTarget ? JetpackLayout
        : Folder + Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(target)))[..16].ToLowerInvariant() + ".json";

    internal static void SeedJetpack(ProjectArchive archive)
    {
        if (archive.Entries.ContainsKey(JetpackTarget) && !archive.Entries.ContainsKey(JetpackLayout))
            archive.SetText(JetpackLayout, Serialize(Jetpack(JetpackTarget)));
    }

    internal static string ReadLayout(ProjectArchive archive, string target)
    {
        var source = SourcePath(target);
        if (archive.Entries.ContainsKey(source)) return archive.ReadText(source);
        if (target == SafeHouseVehicleAppearance.SettingsPath)
            return Serialize(new Layout(1, target, "Vehicle settings", [
                new Field("/speedKmh", "Top speed (km/h)", "Topsnelheid (km/u)", Min: 1, Max: 180, Default: JsonValue.Create(40)),
                new Field("/reverseKmh", "Reverse speed (km/h)", "Achteruitrijsnelheid (km/u)", Min: 1, Max: 60, Default: JsonValue.Create(18)),
                new Field("/steerDegrees", "Maximum steering angle (°)", "Maximale stuurhoek (°)", Min: 1, Max: 60, Default: JsonValue.Create(20)),
                new Field("/accelerationMps2", "Acceleration (m/s²)", "Versnelling (m/s²)", Min: .1m, Max: 40, Default: JsonValue.Create(12)),
                new Field("/brakeMps2", "Braking (m/s²)", "Remvertraging (m/s²)", Min: .1m, Max: 60, Default: JsonValue.Create(18)),
                new Field("/ragdollExitKmh", "Ragdoll exit speed (km/h)", "Val bij uitstappen (km/u)", Min: 0, Max: 180,
                    Help: "Minimum speed for a fall when the driver leaves the vehicle. Set to 0 to disable.",
                    HelpNl: "Minimumsnelheid voor een val zodra de bestuurder loskomt van de auto. Kies 0 om uit te schakelen.",
                    Default: JsonValue.Create(0)),
                new Field("/waterBehavior", "Water behavior", "Gedrag in water", Help: "Choose stock behavior, sinking, or sinking with the driver's game death.",
                    HelpNl: "Kies het originele gedrag, zinken, of zinken waarbij de bestuurder doodgaat.",
                    Choices: [JsonValue.Create("stock")!, JsonValue.Create("sink")!, JsonValue.Create("sinkWithDriverDeath")!]),
                new Field("/waterDepthMetres", "Submersion depth (m)", "Dompeldiepte (m)", Min: .05m, Max: 5m),
                new Field("/headlightsEnabledAtSpawn", "Headlights on at spawn", "Koplampen aan bij plaatsen",
                    Help: "Toggle the headlights while driving with R3. Use mount names headlight_left and headlight_right.",
                    HelpNl: "Schakel de koplampen tijdens het rijden met R3. Gebruik de koppelpunten headlight_left en headlight_right.",
                    Default: JsonValue.Create(false)),
                new Field("/headlightsRangeMetres", "Headlight range (m)", "Koplampbereik (m)", Min: 2, Max: 40,
                    Default: JsonValue.Create(12)),
                new Field("/beamIntensity", "Headlight beam intensity", "Sterkte van de lichtbundel", Min: 0, Max: 2,
                    Help: "0 keeps only the surface light. Use 1 for lens glow and visible beams. Optional second lenses use headlight_left_aux and headlight_right_aux.",
                    HelpNl: "0 verlicht enkel de omgeving. Kies 1 voor gloed en zichtbare bundels. Extra lenzen heten headlight_left_aux en headlight_right_aux.",
                    Default: JsonValue.Create(0)),
                new Field("/cameraPitchOffsetDegrees", "Follow camera angle (+°)", "Volgcamerahoek (+°)", Min: 0, Max: 30,
                    Help: "Raise the driver's external camera while driving.", HelpNl: "Verhoog de volgcamera tijdens het rijden.",
                    Default: JsonValue.Create(18)),
                new Field("/cameraDistanceScale", "Follow camera distance (×)", "Volgcamera-afstand (×)", Min: .8m, Max: 1.7m,
                    Default: JsonValue.Create(1.10)),
                new Field("/maximumHealth", "Vehicle health", "Voertuiggezondheid", Min: 1, Max: 5000,
                    Default: JsonValue.Create(100)),
                new Field("/impactThresholdKmh", "Damage threshold (km/h)", "Schadedrempel (km/u)", Min: 0, Max: 250,
                    Default: JsonValue.Create(12)),
                new Field("/impactDamagePerKmh", "Impact damage per km/h", "Botsschade per km/u", Min: 0, Max: 100,
                    Default: JsonValue.Create(1.25)),
                new Field("/hardImpactsOnly", "Only fixed obstacles cause crash damage", "Alleen botsingsschade bij vaste obstakels",
                    Help: "Hitting guards or breakable objects leaves the vehicle undamaged.",
                    HelpNl: "De auto loopt geen schade op bij een botsing met bewakers of breekbare voorwerpen.",
                    Default: JsonValue.Create(false)),
                new Field("/guardImpactThresholdKmh", "Guard impact threshold (km/h)", "Botsdrempel bewakers (km/u)", Min: 0, Max: 250,
                    Default: JsonValue.Create(16)),
                new Field("/pushGuards", "Push guards without damage", "Duw bewakers weg zonder schade",
                    Help: "Above the guard impact threshold, push patrol guards away. The damage rate applies again when you turn this off.",
                    HelpNl: "Boven de botsdrempel duw je patrouillerende bewakers weg. Bij uitschakelen geldt de ingestelde schade weer.",
                    Default: JsonValue.Create(false)),
                new Field("/guardDamagePerKmh", "Damage to guards per km/h", "Schade aan bewakers per km/u", Min: 0, Max: 100,
                    Default: JsonValue.Create(1.5))
            ], "Voertuiginstellingen"));
        if (SafeHouseGadgetDefinitions.IsSource(target))
        {
            var inherited = archive.Entries.ContainsKey(JetpackLayout)
                ? ParseLayout(archive.ReadText(JetpackLayout), JetpackTarget)
                : Jetpack(target);
            return Serialize(inherited with { Target = target });
        }
        var fields = ReadObject(archive.ReadText(target))
            .Where(item => item.Value is JsonValue value && IsScalar(value.GetValueKind()))
            .Take(40)
            .Select(item => new Field("/" + item.Key.Replace("~", "~0").Replace("/", "~1"),
                string.IsNullOrWhiteSpace(item.Key) ? "Value" : item.Key))
            .ToArray();
        return Serialize(new Layout(1, target, Path.GetFileNameWithoutExtension(target), fields));
    }

    internal static Layout ParseLayout(string text, string target)
    {
        var schema = ReadObject(text).Deserialize<Layout>(Json);
        if (schema is not { Version: 1 } || schema.Target != target || !IsTarget(target))
            throw new InvalidDataException("A version 1 form must target the selected project JSON file.");
        _ = ProjectArchive.ValidatePath(target);
        if (string.IsNullOrWhiteSpace(schema.Title) || schema.Fields is null or { Length: > 80 })
            throw new InvalidDataException("Give the form a title and include up to 80 fields.");
        var paths = new HashSet<string>(StringComparer.Ordinal);
        foreach (var field in schema.Fields)
        {
            if (field is null || string.IsNullOrWhiteSpace(field.Label) || field.Path is null || !paths.Add(field.Path))
                throw new InvalidDataException("Every field needs a label and a unique JSON path.");
            _ = Segments(field.Path);
            if (field.Widget is not (null or "slider") || field.Min > field.Max || field.Step is <= 0
                || (field.Widget == "slider" && (field.Min is null || field.Max is null || field.Min >= field.Max))
                || (field.Step.HasValue && field.Widget != "slider"))
                throw new InvalidDataException($"{field.Label}: invalid control or numeric limits.");
            if (field.Choices is { Length: 0 or > 40 } || (field.Widget == "slider" && field.Choices is not null))
                throw new InvalidDataException($"{field.Label}: use 1–40 choices or a slider.");
        }
        return schema;
    }

    internal static JsonObject ReadObject(string text)
    {
        if (text.Length > 1024 * 1024)
            throw new InvalidDataException("The value form supports JSON files up to one million characters.");
        return JsonNode.Parse(text) as JsonObject
            ?? throw new InvalidDataException("The root of the JSON file must be an object.");
    }

    internal static IEnumerable<Binding> Bind(Layout schema, JsonObject data)
    {
        foreach (var field in schema.Fields)
        {
            var path = Segments(field.Path);
            JsonNode? parent = data;
            foreach (var segment in path[..^1])
                parent = ReadMember(parent, segment);
            if (parent is not (JsonObject or JsonArray))
                throw new InvalidDataException($"{field.Label}: no object or array exists at {field.Path}.");
            var key = path[^1];
            if (parent is JsonArray array && !ArrayIndex(array, key, out _))
                throw new InvalidDataException($"{field.Label}: no array item exists at {field.Path}.");
            var value = ReadMember(parent, key) ?? field.Default;
            if (value is not JsonValue || !IsScalar(value.GetValueKind()))
                throw new InvalidDataException($"{field.Label}: {field.Path} must point to a text, number or boolean.");
            var binding = new Binding(field, parent, key, value);
            CheckValue(binding, value);
            if (field.Choices is { } choices)
            {
                if (choices.Any(choice => choice is not JsonValue || Kind(choice) != Kind(value)))
                    throw new InvalidDataException($"{field.Label}: choices must match the JSON field type.");
                if (!choices.Any(choice => JsonNode.DeepEquals(choice, value)))
                    throw new InvalidDataException($"{field.Label}: the current value is missing from choices.");
            }
            yield return binding;
        }
    }

    internal static string Serialize(object value) => JsonSerializer.Serialize(value, Json) + "\n";

    internal static void CheckValue(Binding binding, JsonNode value)
    {
        var field = binding.Field;
        var kind = Kind(value);
        if (kind != Kind(binding.Value))
            throw new InvalidDataException($"{field.Label}: the value must retain its JSON type.");
        if (kind != JsonValueKind.Number && (field.Min.HasValue || field.Max.HasValue || field.Widget == "slider"))
            throw new InvalidDataException($"{field.Label}: a numeric control needs a number in the JSON file.");
        if (kind != JsonValueKind.Number) return;
        if (!decimal.TryParse(value.ToJsonString(), NumberStyles.Float, CultureInfo.InvariantCulture, out var number)
            || number < field.Min || number > field.Max)
            throw new InvalidDataException($"{field.Label}: enter a number within the form’s limits.");
    }

    internal static decimal NumberValue(JsonNode value) =>
        decimal.Parse(value.ToJsonString(), NumberStyles.Float, CultureInfo.InvariantCulture);

    private static JsonValueKind Kind(JsonNode value) => value.GetValueKind() == JsonValueKind.False
        ? JsonValueKind.True : value.GetValueKind();

    private static bool IsScalar(JsonValueKind kind) =>
        kind is JsonValueKind.String or JsonValueKind.Number or JsonValueKind.True or JsonValueKind.False;

    private static string[] Segments(string path)
    {
        if (path.Length is 0 or > 512 || path[0] != '/')
            throw new InvalidDataException($"Use a JSON pointer starting with / for '{path}'.");
        for (var index = 0; index < path.Length; index++)
            if (path[index] == '~' && (index + 1 == path.Length || path[index + 1] is not ('0' or '1')))
                throw new InvalidDataException($"Invalid JSON pointer escape in '{path}'.");
        return path[1..].Split('/').Select(segment => segment.Replace("~1", "/").Replace("~0", "~")).ToArray();
    }

    private static JsonNode? ReadMember(JsonNode? parent, string key) => parent switch
    {
        JsonObject obj => obj[key],
        JsonArray array when ArrayIndex(array, key, out var index) => array[index],
        _ => null
    };

    private static bool ArrayIndex(JsonArray array, string key, out int index) =>
        int.TryParse(key, NumberStyles.None, CultureInfo.InvariantCulture, out index)
        && key == index.ToString(CultureInfo.InvariantCulture) && index >= 0 && index < array.Count;

    private static Layout Jetpack(string target) => new(1, target, "Jetpack tuning",
    [
        new("/name", "Name in gadget menu", "Naam in gadgetmenu", "Identity", "Naam en beschrijving"),
        new("/description", "Description", "Beschrijving", "Identity", "Naam en beschrijving"),
        Flight("/fuelCapacity", "Fuel capacity", "Brandstofcapaciteit", 1, 1000),
        Flight("/fuelPerSecond", "Fuel use / sec", "Brandstofverbruik / sec", 0.1m, 1000),
        Flight("/fuelRecoveryPerSecond", "Fuel recovery / sec", "Brandstofherstel / sec", 0, 1000),
        Flight("/heatPerSecond", "Heat / sec", "Hitte / sec", 0.1m, 1000),
        Flight("/heatRecoveryPerSecond", "Cooling / sec", "Afkoeling / sec", 0.1m, 1000),
        Flight("/liftAcceleration", "Lift acceleration", "Stijgversnelling", 100, 10000),
        Flight("/maxRiseSpeed", "Maximum rise speed", "Maximale stijgsnelheid", 50, 3000) with { Widget = "slider", Step = 10 },
        new("/showFuelPercent", "Fuel percentage", "Brandstofpercentage", "HUD", "HUD", Default: JsonValue.Create(true)),
        new("/showHeatMeter", "Heat meter", "Hittemeter", "HUD", "HUD", Default: JsonValue.Create(true))
    ], "Jetpack-waarden");

    private static Field Flight(string path, string label, string nl, decimal min, decimal max) =>
        new(path, label, nl, "Flight", "Vlucht", Min: min, Max: max);
}
