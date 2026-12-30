using System.IO;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace SlySdk.Native;

internal sealed record JetpackRecipe
{
    public string Name { get; init; } = "Astra Jetpack";
    public string Color { get; init; } = "#FF7800";
    public double Strength { get; init; } = 1;
    public double BackCm { get; init; } = 29;
    public double HalfSpanCm { get; init; } = 11;
    public bool Flames { get; init; } = true;
    public int Clip { get; init; } = -1;
    public double Speed { get; init; } = 1;
    public SafeHouseGadgetModels.Attachment Attachment { get; init; } = SafeHouseGadgetModels.Default("attachment");
}

// The original GLB and model-builder document travel with the .slyn. Only the
// rigid attachment, sounds, ability definition and compiled guest enter the mod.
internal static partial class JetpackProject
{
    internal const string SourcePath = "editor/jetpack/source.glb";
    internal const string BuilderPath = "editor/jetpack/model.json";
    internal const string RecipePath = "editor/jetpack/recipe.json";
    internal const string HeaderPath = "include/jetpack_design.hpp";
    private const string Description = "Hold the assigned button to fly. Land to refuel and release the button to cool down.";
    private static readonly JsonSerializerOptions Json = new()
    {
        PropertyNamingPolicy = JsonNamingPolicy.CamelCase, WriteIndented = true
    };
    private sealed record SavedDesign(int Version, JetpackRecipe Recipe, string HeaderHash, string ModelHash);

    internal static string Create(string file, byte[] glb, JetpackRecipe recipe, byte[]? builderDocument = null)
    {
        recipe = Validate(recipe);
        var project = ProjectArchive.Create(recipe.Name, Environment.UserName, Description);
        var id = project.Manifest["id"]!.ToString();
        if (!GuestLibrary.ValidId(id)) throw new InvalidDataException("Choose another jetpack name.");
        project.Manifest["regions"] = new JsonArray("Europe", "USA");
        project.Manifest["guestBehavior"] = "ability";
        project.Manifest["policyVersion"] = 2;
        var paths = GuestBehavior.Assets("jetpack", id, true);
        project.SetText(GuestWorkspace.CppMain, MainSource());
        project.SetText("include/behavior.h", File.ReadAllText(Path.Combine(GuestWorkspace.Kit, "include", "sly", "behavior.h")));
        GuestWorkspace.Initialize(project);

        var ability = new SafeHouseGadgetDefinitions.Definition(recipe.Name, Description,
            FuelCapacity: 80, HeatPerSecond: 52, LiftAcceleration: 1200, MaxRiseSpeed: 650)
        {
            Behavior = "ability", Attachment = recipe.Attachment, StartSoundFile = "start.wav",
            StopSoundFile = "stop.wav", OverheatSoundFile = "limit.wav"
        };
        project.SetText(paths[0], SafeHouseGadgetDefinitions.WriteJson(ability));
        var nodes = GltfMaterialEdit.ReadDocument(glb, out _)["nodes"]?.AsArray();
        bool pro = nodes?.Any(n => n?["name"]?.ToString() == "Astra Pro chassis") == true;
        byte[] Cue(string name) => pro ? ProResource(name + ".wav") : Sound(name == "limit" ? "overheat" : name);
        project.Entries[paths[2]] = Cue("start");
        project.Entries[paths[3]] = Cue("stop");
        project.Entries[paths[4]] = Cue("limit");
        if (pro)
        {
            var cover = ProResource("cover.png");
            project.SetCover("assets/project/cover-" + GuestWorkspace.Hash(cover).ToLowerInvariant() + ".png",cover);
        }
        WriteDesign(project, paths, glb, recipe, builderDocument);
        return GuestWorkspace.CreateRecovered(project, file);
    }

    private static byte[] ProResource(string name)
    {
        using var source = typeof(JetpackProject).Assembly.GetManifestResourceStream("SlyForge.Modeling.Astra.pro." + name)
            ?? throw new InvalidDataException($"Missing Astra Pro asset {name}.");
        using var stream = new MemoryStream();
        source.CopyTo(stream);
        return stream.ToArray();
    }

    private static byte[] Sound(string name)
    {
        using var source = typeof(JetpackProject).Assembly.GetManifestResourceStream($"SlySdk.JetpackSample.Survey-{name}.wav")
            ?? throw new InvalidDataException($"Missing jetpack sound {name}.");
        using var stream = new MemoryStream();
        source.CopyTo(stream);
        return stream.ToArray();
    }

    internal static JetpackRecipe? Read(ProjectArchive project) => Design(project)?.Recipe;
    internal static byte[] Source(ProjectArchive project) => project.Entries.TryGetValue(SourcePath, out var glb)
        ? (byte[])glb.Clone() : throw new InvalidDataException("The jetpack source model is missing.");
    internal static byte[]? BuilderDocument(ProjectArchive project) =>
        project.Entries.TryGetValue(BuilderPath, out var model) ? (byte[])model.Clone() : null;

    private static SavedDesign? Design(ProjectArchive project)
    {
        if (!project.Entries.TryGetValue(RecipePath, out var bytes)) return null;
        if (!GuestWorkspace.IsGuest(project) || GuestBehavior.Kind(project) != "jetpack" || !GuestBehavior.Extended(project)
            || bytes.Length > 16384 || JsonSerializer.Deserialize<SavedDesign>(bytes, Json) is not { Version: 1, Recipe: {} } data)
            throw new InvalidDataException("Unsupported jetpack design.");
        return data with { Recipe = Validate(data.Recipe) };
    }

    internal static void Apply(ProjectArchive project, byte[] glb, JetpackRecipe recipe, byte[]? builderDocument = null)
    {
        var existing = Design(project) ?? throw new InvalidDataException("Open a jetpack workbench project first.");
        var paths = GuestBehavior.Assets("jetpack", project.Manifest["id"]!.ToString(), true);
        // Keep handwritten flight logic intact. Never overwrite manual edits to
        // either generated file, even if the corresponding checkout is clean.
        CheckGenerated(HeaderPath, existing.HeaderHash);
        CheckGenerated(paths[1], existing.ModelHash);
        WriteDesign(project, paths, glb, Validate(recipe), builderDocument);

        void CheckGenerated(string path, string expected)
        {
            if (!project.Entries.TryGetValue(path, out var contents) || GuestWorkspace.Hash(contents) != expected)
                throw new InvalidDataException($"Manual edits to {path} would be lost. Save this design as a new project.");
        }
    }

    private static void WriteDesign(ProjectArchive project, string[] paths, byte[] glb, JetpackRecipe recipe, byte[]? builderDocument)
    {
        if (builderDocument is { Length: > ProjectArchive.MaxEntrySize })
            throw new InvalidDataException("The source document exceeds the project limit.");
        var (model, animation, hasPlumes) = PrepareModel(glb, recipe);
        var header = Encoding.UTF8.GetBytes(DesignHeader(recipe, animation, hasPlumes));
        var ability = GuestLibrary.Object(project.Entries[paths[0]], 32);
        ability["name"] = recipe.Name;
        ability["attachment"] = JsonSerializer.SerializeToNode(recipe.Attachment, Json);
        var definition = JsonSerializer.SerializeToUtf8Bytes(ability, Json);
        if (definition.Length > 8192) throw new InvalidDataException("The ability definition exceeds 8192 bytes.");
        var document = JsonSerializer.SerializeToUtf8Bytes(new SavedDesign(1, recipe,
            GuestWorkspace.Hash(header), GuestWorkspace.Hash(model)), Json);

        // Validate first. Apply only the fields owned by the workbench, leaving
        // the project id, user code, audio and custom flight tuning unchanged.
        project.UpdateMetadata(recipe.Name, project.Author, project.Version, project.Description);
        project.Entries[paths[0]] = definition;
        project.Entries[paths[1]] = model;
        project.Entries[HeaderPath] = header;
        project.Entries[RecipePath] = document;
        if (builderDocument is not null) project.Entries[BuilderPath] = (byte[])builderDocument.Clone();
        else if (!project.Entries.TryGetValue(SourcePath, out var prior) || !glb.AsSpan().SequenceEqual(prior))
            project.Entries.Remove(BuilderPath);
        project.Entries[SourcePath] = (byte[])glb.Clone();
    }

    private static JetpackRecipe Validate(JetpackRecipe recipe)
    {
        if (string.IsNullOrWhiteSpace(recipe.Name) || recipe.Name.Any(char.IsControl) ||
            recipe.Name.Contains('&') || Encoding.UTF8.GetByteCount(recipe.Name.Trim()) > 48)
            throw new InvalidDataException("Choose a plain jetpack name of up to 48 UTF-8 bytes without '&'.");
        var rgb = recipe.Color?.Trim();
        if (rgb?.StartsWith('#') == true) rgb = rgb[1..];
        if (rgb is not { Length: 6 } || !rgb.All(char.IsAsciiHexDigit))
            throw new InvalidDataException("Choose a flame color in #RRGGBB format.");
        if (!(recipe.Strength >= 0 && recipe.Strength <= 2 && recipe.BackCm >= -300 && recipe.BackCm <= 300
            && recipe.HalfSpanCm >= 0 && recipe.HalfSpanCm <= 150))
            throw new InvalidDataException("Use strength 0–2, back offset ±300 cm and half span 0–150 cm.");
        if (recipe.Clip < -1 || !(recipe.Speed >= .1 && recipe.Speed <= 4))
            throw new InvalidDataException("Choose a clip and a playback speed of 0.1–4.");
        if (recipe.Attachment is null) throw new InvalidDataException("Missing jetpack mount.");
        var mount = recipe.Attachment with { File = "attachment.glb" };
        SafeHouseGadgetModels.Validate(mount, "attachment");
        return recipe with { Name = recipe.Name.Trim(), Color = "#" + rgb.ToUpperInvariant(), Attachment = mount };
    }
}
