using System.Buffers.Binary;
using System.IO;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Text.Json.Serialization;
using System.Text;

namespace SlySdk.Native;

internal static class SafeHouseVehicleAppearance
{
    internal const string ProjectPath = "vehicle/appearance.json";
    internal const string SettingsPath = "data/vehicles/VehicleSettings.json";
    internal const string World = "c_tilt_hall";
    internal const int ActorOid = 38546;
    internal const string PlaytestArgument = "--vehicle-appearance-playtest";
    internal const string VersionArgument = "--vehicle-appearance-version";
    internal const string Version = "sly3-vehicle-appearance:2";
    internal const string SpawnArgument = "--vehicle-spawn-playtest";
    internal const string SpawnVersionArgument = "--vehicle-spawn-version";
    internal const string SpawnVersion = "sly3-vehicle-spawn:1";
    private const int MaxRuntimeParts = 2048;
    private const int MaxRuntimeTriangles = 131072;
    private const string ModelFolder = "assets/models/vehicles/";
    private static readonly JsonSerializerOptions Json = new(JsonSerializerDefaults.Web)
    {
        DefaultIgnoreCondition = JsonIgnoreCondition.WhenWritingNull
    };
    private static readonly string[] WheelNames = ["wheel_front_left", "wheel_front_right", "wheel_rear_left", "wheel_rear_right"];

    internal sealed record Binding(string Asset, bool Addon = false);
    internal sealed record VehicleOptions(string WaterBehavior, double WaterDepthMetres,
        bool HeadlightsEnabledAtSpawn = false, double HeadlightsRangeMetres = 12,
        double CameraPitchOffsetDegrees = 18, double CameraDistanceScale = 1.10,
        int MaximumHealth = 100, double ImpactThresholdKmh = 12, double ImpactDamagePerKmh = 1.25,
        double GuardImpactThresholdKmh = 16, double GuardDamagePerKmh = 1.5,
        double? SpeedKmh = null, double? ReverseKmh = null, double? SteerDegrees = null,
        double? AccelerationMps2 = null, double? BrakeMps2 = null,
        [property: JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)] bool HardImpactsOnly = false,
        [property: JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)] bool PushGuards = false,
        [property: JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)] double BeamIntensity = 0,
        [property: JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault), JsonNumberHandling(JsonNumberHandling.Strict)]
        double RagdollExitKmh = 0);

    internal static void SeedOptions(ProjectArchive archive) => archive.Entries.TryAdd(SettingsPath,
        Encoding.UTF8.GetBytes(DefaultSettingsJson()));

    internal static string DefaultSettingsJson() =>
        JsonSerializer.Serialize(new VehicleOptions("sinkWithDriverDeath", .5, SpeedKmh: 40, ReverseKmh: 18,
            SteerDegrees: 20, AccelerationMps2: 12, BrakeMps2: 18), new JsonSerializerOptions(Json) { WriteIndented = true });

    internal static void ValidateSettings(string source) => ParseOptions(Encoding.UTF8.GetBytes(source));

    private static VehicleOptions? ReadOptions(IReadOnlyDictionary<string, byte[]> entries) =>
        entries.TryGetValue(SettingsPath, out var source) ? ParseOptions(source) : null;

    private static VehicleOptions ParseOptions(byte[] source)
    {
        if (source.Length is < 2 or > 4096) throw new InvalidDataException("Invalid vehicle settings.");
        var options = JsonSerializer.Deserialize<VehicleOptions>(source, Json);
        if (options is null || options.WaterBehavior is not ("stock" or "sink" or "sinkWithDriverDeath")
            || !double.IsFinite(options.WaterDepthMetres) || options.WaterDepthMetres is < .05 or > 5)
            throw new InvalidDataException("Select a water behavior and a depth of .05–5 metres.");
        if (!double.IsFinite(options.HeadlightsRangeMetres) || options.HeadlightsRangeMetres is < 2 or > 40)
            throw new InvalidDataException("Choose a headlight range of 2–40 metres.");
        if (!double.IsFinite(options.BeamIntensity) || options.BeamIntensity is < 0 or > 2)
            throw new InvalidDataException("Choose a headlight beam intensity of 0–2.");
        if (!double.IsFinite(options.CameraPitchOffsetDegrees) || options.CameraPitchOffsetDegrees is < 0 or > 30
            || !double.IsFinite(options.CameraDistanceScale) || options.CameraDistanceScale is < .8 or > 1.7)
            throw new InvalidDataException("Choose a camera pitch offset of 0–30° and a distance scale of 0.8–1.7.");
        if (options.MaximumHealth is < 1 or > 5000
            || !double.IsFinite(options.ImpactThresholdKmh) || options.ImpactThresholdKmh is < 0 or > 250
            || !double.IsFinite(options.ImpactDamagePerKmh) || options.ImpactDamagePerKmh is < 0 or > 100)
            throw new InvalidDataException("Choose 1–5000 vehicle health, a 0–250 km/h impact threshold and damage of 0–100 per km/h.");
        if (!double.IsFinite(options.GuardImpactThresholdKmh) || options.GuardImpactThresholdKmh is < 0 or > 250
            || !double.IsFinite(options.GuardDamagePerKmh) || options.GuardDamagePerKmh is < 0 or > 100)
            throw new InvalidDataException("Choose a 0–250 km/h guard impact threshold and 0–100 damage per km/h.");
        if (OutsideRange(options.SpeedKmh, 1, 180) || OutsideRange(options.ReverseKmh, 1, 60)
            || OutsideRange(options.SteerDegrees, 1, 60) || OutsideRange(options.AccelerationMps2, .1, 40)
            || OutsideRange(options.BrakeMps2, .1, 60))
            throw new InvalidDataException("Vehicle controls require 1–180 km/h forward, 1–60 km/h reverse, 1–60° steering, 0.1–40 m/s² acceleration and 0.1–60 m/s² braking.");
        if (OutsideRange(options.RagdollExitKmh, 0, 180))
            throw new InvalidDataException("Choose a ragdoll exit speed of 0–180 km/h. Zero disables it.");
        return options;

        static bool OutsideRange(double? value, double min, double max) =>
            value is { } number && (!double.IsFinite(number) || number < min || number > max);
    }
    internal static bool HasBinding(ProjectArchive? project) => project?.Entries.ContainsKey(ProjectPath) == true;

    internal static bool HasAddon(ProjectArchive? project)
    {
        try { return ReadBinding(project?.Entries)?.Addon == true; }
        catch (Exception issue) when (issue is InvalidDataException or JsonException) { return false; }
    }

    internal static Binding? Read(ProjectArchive? project) => Read(project?.Entries);

    internal static async Task RequireRuntime(SafeHouseInstallations.Installation game, ProjectArchive? project,
        CancellationToken token = default)
    {
        await SafeHousePlaytest.RequireCapability(game, VersionArgument, Version,
            "Use a SlyForge runtime with vehicle model support.", token);
        if (project is null || Read(project) is not { } binding) return;
        if (binding.Addon)
            await SafeHousePlaytest.RequireCapability(game, SpawnVersionArgument, SpawnVersion,
                "Use a SlyForge runtime with full-size vehicle support.", token);
        using var document = ReadModelJson(project.Entries[binding.Asset]);
        if (document.RootElement.TryGetProperty("animations", out var animations) && animations.GetArrayLength() > 0)
            await SafeHousePlaytest.RequireCapability(game, "--vehicle-door-animation-version", "sly3-vehicle-door-animation:1",
                "Use a SlyForge runtime with vehicle door animation support.", token);
    }

    private static Binding? Read(IReadOnlyDictionary<string, byte[]>? entries)
    {
        if (ReadBinding(entries) is not { } binding) return null;
        ValidateAsset(entries!, binding.Asset, binding.Addon);
        _ = ReadOptions(entries!);
        return binding;
    }

    private static Binding? ReadBinding(IReadOnlyDictionary<string, byte[]>? entries)
    {
        if (entries is null || !entries.TryGetValue(ProjectPath, out var source)) return null;
        if (source.Length is < 2 or > 4096) throw new InvalidDataException("Invalid vehicle binding.");
        return JsonSerializer.Deserialize<Binding>(source, Json) ?? throw new InvalidDataException("Invalid vehicle binding.");
    }

    internal static void Save(ProjectArchive project, string asset, bool addon = false)
    {
        ValidateAsset(project.Entries, asset, addon);
        project.Entries[ProjectPath] = JsonSerializer.SerializeToUtf8Bytes(new Binding(asset, addon), Json);
        if (addon) SeedOptions(project);
    }

    internal static IEnumerable<(string Path, byte[] Bytes)> PackageEntries(IReadOnlyDictionary<string, byte[]>? entries,
        JsonObject metadata)
    {
        if (Read(entries) is not { } binding) yield break;
        const string model = ModelFolder + "rc-custom.glb";
        var bytes = entries![binding.Asset];
        using var document = ReadModelJson(bytes);
        var mounts = ReadMounts(document.RootElement);
        var options = ReadOptions(entries);
        var water = options is null ? null : new { behavior = options.WaterBehavior, depthThreshold = options.WaterDepthMetres };
        var headlights = options is null ? null : new
        {
            enabledAtSpawn = options.HeadlightsEnabledAtSpawn,
            rangeMetres = options.HeadlightsRangeMetres,
            beamIntensity = options.BeamIntensity == 0 ? (double?)null : options.BeamIntensity
        };
        var camera = options is null ? null : new { pitchOffsetDegrees = options.CameraPitchOffsetDegrees, distanceScale = options.CameraDistanceScale };
        var health = !binding.Addon || options is null ? null : new
        {
            maximum = options.MaximumHealth,
            impactThresholdKmh = options.ImpactThresholdKmh,
            impactDamagePerKmh = options.ImpactDamagePerKmh,
            hardImpactsOnly = options.HardImpactsOnly ? true : (bool?)null
        };
        var guardImpact = !binding.Addon || options is null ? null : new
        {
            impactThresholdKmh = options.GuardImpactThresholdKmh,
            // Older runtimes only read the damage rate. Keep the author's rate in the project for later.
            damagePerKmh = options.PushGuards ? 0 : options.GuardDamagePerKmh,
            pushOnly = options.PushGuards ? true : (bool?)null
        };
        var drive = !binding.Addon || options is null ? null : new
        {
            options.SpeedKmh, options.ReverseKmh, options.SteerDegrees, options.AccelerationMps2, options.BrakeMps2,
            ragdollExitKmh = options.RagdollExitKmh == 0 ? (double?)null : options.RagdollExitKmh
        };
        var spawn = binding.Addon ? new { enabled = true } : null;
        var id = binding.Addon ? (metadata["id"]?.GetValue<string>() ?? "custom-vehicle").ToLowerInvariant().Replace('.', '-') : "rc-custom";
        var displayName = metadata["name"]?.GetValue<string>() ?? "Custom vehicle";
        var definition = new
        {
            schemaVersion = 1,
            vehicles = new[] { new { id, displayName, world = World, oid = ActorOid, model, mounts, water, headlights, camera, health, guardImpact, drive, spawn } }
        };
        yield return ("files/vehicles.json", JsonSerializer.SerializeToUtf8Bytes(definition, Json));
        yield return ("files/" + model, bytes);
    }

    private static void ValidateAsset(IReadOnlyDictionary<string, byte[]> entries, string? asset, bool addon)
    {
        if (asset is null || !asset.StartsWith("assets/models/", StringComparison.OrdinalIgnoreCase)
            || !asset.EndsWith(".glb", StringComparison.OrdinalIgnoreCase) || !entries.TryGetValue(asset, out var model))
            throw new InvalidDataException("Choose a GLB from the project assets.");
        ProjectArchive.ValidatePath(asset);
        SafeHouseWorldMeshes.ValidateModel(model, MaxRuntimeTriangles, allowRigidAnimation: true);
        using var document = ReadModelJson(model);
        var root = document.RootElement;
        if (!root.TryGetProperty("nodes", out var nodes) || nodes.ValueKind != JsonValueKind.Array)
            throw new InvalidDataException("The vehicle needs named mesh nodes. Use Keep parts and pivots in Model Builder.");
        var meshes = root.GetProperty("meshes");
        var parts = nodes.EnumerateArray().Sum(node => node.TryGetProperty("mesh", out var mesh)
            ? meshes[mesh.GetInt32()].GetProperty("primitives").GetArrayLength() : 0);
        if (parts > MaxRuntimeParts)
            throw new InvalidDataException($"An RC model supports at most {MaxRuntimeParts} drawable parts.");
        foreach (var part in WheelNames.Prepend("chassis"))
        {
            if (nodes.EnumerateArray().Count(node => node.ValueKind == JsonValueKind.Object
                && node.TryGetProperty("name", out var name) && name.ValueKind == JsonValueKind.String && name.GetString() == part
                && node.TryGetProperty("mesh", out var mesh) && mesh.ValueKind == JsonValueKind.Number) != 1)
                throw new InvalidDataException($"The vehicle needs exactly one mesh node named '{part}'. Use Keep parts and pivots in Model Builder.");
        }
        var mounts = ReadMounts(root);
        if (addon && (!mounts.Any(mount => mount is { Name: "driver_seat", Type: "seat" })
            || !mounts.Any(mount => mount is { Name: "driver_entry", Type: "interaction" })))
            throw new InvalidDataException("Create a Seat mount named driver_seat and an Interaction mount named driver_entry in Model Builder.");
    }

    private static JsonDocument ReadModelJson(byte[] model)
    {
        int jsonLength = BinaryPrimitives.ReadInt32LittleEndian(model.AsSpan(12, 4));
        if (jsonLength <= 0 || jsonLength > model.Length - 20 || !model.AsSpan(16, 4).SequenceEqual("JSON"u8))
            throw new InvalidDataException("The vehicle's GLB metadata is invalid.");
        return JsonDocument.Parse(model.AsMemory(20, jsonLength));
    }

    private sealed record Mount(string Name, string Type, double[] Position, double[] Rotation);

    private static Mount[] ReadMounts(JsonElement root)
    {
        var nodes = root.GetProperty("nodes");
        var scene = root.TryGetProperty("scene", out var selected) ? selected.GetInt32() : 0;
        var roots = root.GetProperty("scenes")[scene].GetProperty("nodes").EnumerateArray().Select(node => node.GetInt32()).ToHashSet();
        var mounts = new List<Mount>();
        var names = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        for (int index = 0; index < nodes.GetArrayLength(); index++)
        {
            var node = nodes[index];
            if (!node.TryGetProperty("extras", out var extras) || extras.ValueKind != JsonValueKind.Object
                || !extras.TryGetProperty("slyForgeAttachmentType", out var kind)) continue;
            if (kind.ValueKind != JsonValueKind.String || kind.GetString() is not ("seat" or "interaction" or "hinge" or "light")
                || !roots.Contains(index) || node.TryGetProperty("matrix", out _) || !node.TryGetProperty("name", out var label)
                || label.ValueKind != JsonValueKind.String || label.GetString() is not { Length: > 0 and <= 90 } name
                || string.IsNullOrWhiteSpace(name) || name.Any(char.IsControl) || !names.Add(name) || mounts.Count >= 64)
                throw new InvalidDataException("Vehicle mount points must be unique named root transforms with a supported type.");
            var position = Vector(node, "translation", [0, 0, 0], 10);
            var rotation = Vector(node, "rotation", [0, 0, 0, 1], 1.01);
            var length = Math.Sqrt(rotation.Sum(value => value * value));
            if (Math.Abs(length - 1) > .01) throw new InvalidDataException("Vehicle mount rotation is not a unit quaternion.");
            mounts.Add(new Mount(name, kind.GetString()!, position, rotation.Select(value => value / length).ToArray()));
        }
        return mounts.ToArray();

        static double[] Vector(JsonElement node, string key, double[] fallback, double limit)
        {
            if (!node.TryGetProperty(key, out var array)) return fallback;
            if (array.ValueKind != JsonValueKind.Array || array.GetArrayLength() != fallback.Length)
                throw new InvalidDataException($"Invalid vehicle mount {key}.");
            var values = new double[fallback.Length];
            for (int i = 0; i < values.Length; i++)
                if (array[i].ValueKind != JsonValueKind.Number || !array[i].TryGetDouble(out values[i])
                    || !double.IsFinite(values[i]) || Math.Abs(values[i]) > limit)
                    throw new InvalidDataException($"Invalid vehicle mount {key}.");
            return values;
        }
    }
}
