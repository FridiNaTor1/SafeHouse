using System.IO;
using System.Text.Json;
using System.Windows;
using Microsoft.Win32;

namespace SlySdk.Native;

public partial class MainWindow
{
    private string? indexedMeshDirectory, previewedObj;
    private IReadOnlyList<LocalPalMeshes.Entry> palMeshFiles = [];
    private BrowserItem[] linkedPalMeshes = [];
    private IReadOnlyList<GltfModels.Part> objPreview = [];

    private bool BrowsingPalMeshes => current == "assets" && (AssetSource.SelectedIndex == 1 || BrowsingPersonalObj);
    private bool BrowsingOriginalCharacters => current == "assets" && AssetSource.SelectedIndex == 2;
    private bool PagedAssetSource => BrowsingGameTextures || BrowsingPalMeshes || BrowsingOriginalCharacters;
    private static bool IsPalObj(BrowserItem item) => !item.FromProject && Path.GetExtension(item.Value)
        .Equals(".obj", StringComparison.OrdinalIgnoreCase);
    private static bool IsGltf(BrowserItem item) => Path.GetExtension(item.Value).Equals(".gltf", StringComparison.OrdinalIgnoreCase);

    private string? FindPalMeshDirectory()
    {
        if (Directory.Exists(settings.PalMeshDirectory)) return settings.PalMeshDirectory;
        // Isolated UI runs have an empty Documents folder and no saved settings.
        // Never interpret that as permission to index the working directory.
        if (IsSmokeTest() && Environment.GetEnvironmentVariable("SLYFORGE_QA_MESHES") is { Length: > 0 } fixture)
            return Path.IsPathFullyQualified(fixture) && Directory.Exists(fixture) ? fixture : null;
        var documents = Environment.GetFolderPath(Environment.SpecialFolder.MyDocuments);
        if (string.IsNullOrEmpty(documents)) return null;
        var known = Path.Combine(documents, "ps4", "Sly3Recomp", "assets", "meshes");
        return Directory.Exists(known) ? known : null;
    }

    private void IndexPalMeshes()
    {
        var directory = FindPalMeshDirectory();
        if (indexedMeshDirectory == directory) return;
        try { palMeshFiles = directory is null ? [] : LocalPalMeshes.Index(directory); }
        catch (Exception issue) when (issue is IOException or UnauthorizedAccessException)
        {
            palMeshFiles = [];
            Log(issue.Message, true);
        }
        indexedMeshDirectory = directory;
    }

    private void ReadLinkedGameModels()
    {
        linkedPalMeshes = [];
        if (BrowsingPersonalObj)
        {
            browser.AddRange(PersonalObjModels());
            return;
        }
        if (BrowsingOriginalCharacters)
        {
            ReadCharacterLibrary();
            return;
        }
        if (activeInstallation is not { } game) return;
        browser.AddRange(GameMeshCatalog(game));
        if (game.Region != "Europe") return;

        var worlds = PalWorldCodes(game);
        linkedPalMeshes = LinkedPalObjects(worlds)
            .Select(item => new BrowserItem(item.Mesh.Label, item.Mesh.Path, Source: $"PAL OBJ · {item.World}"))
            .ToArray();
    }

    private static HashSet<string> PalWorldCodes(SafeHouseInstallations.Installation pal) =>
        pal.Worlds.Select(world => world.Code).ToHashSet(StringComparer.OrdinalIgnoreCase);

    private IEnumerable<(LocalPalMeshes.Entry Mesh, string World)> LinkedPalObjects(IReadOnlySet<string> worlds)
    {
        IndexPalMeshes();
        var rootWorld = Path.GetFileName(Path.TrimEndingDirectorySeparator(indexedMeshDirectory ?? ""));
        return palMeshFiles.Select(mesh => (Mesh: mesh, World: mesh.World.Length > 0 ? mesh.World : rootWorld))
            .Where(item => worlds.Contains(item.World));
    }

    private static bool MatchesPalCatalogSource(JsonElement row, IReadOnlySet<string> linkedWorlds) =>
        row.TryGetProperty("world", out var world) && world.ValueKind == JsonValueKind.String
        && world.GetString() is { } code && linkedWorlds.Contains(code)
        && row.TryGetProperty("target", out var target) && target.ValueKind == JsonValueKind.String
        && target.GetString()!.StartsWith($"sly3:pal:{code}:", StringComparison.OrdinalIgnoreCase);

    private void ChoosePalGameExports()
    {
        var dialog = new OpenFolderDialog
        {
            Title = T("Kies de map met PAL-meshexports", "Choose the folder with PAL mesh exports"),
            InitialDirectory = FindPalMeshDirectory() ?? Environment.GetFolderPath(Environment.SpecialFolder.MyDocuments)
        };
        if (dialog.ShowDialog(this) != true) return;
        var files = LocalPalMeshes.Index(dialog.FolderName);
        if (files.Count == 0) throw new InvalidDataException(T("Deze map bevat geen OBJ-meshexports.", "This folder contains no OBJ mesh exports."));
        settings.PalMeshDirectory = indexedMeshDirectory = dialog.FolderName;
        palMeshFiles = files;
        WriteSettings();
        gameTexturePage = 0;
        if (AssetSource.SelectedIndex == 1) RefreshBrowser();
        else AssetSource.SelectedIndex = 1;
    }

    private IReadOnlyList<GltfModels.Part> ReadPalObj(string file)
    {
        if (previewedObj == file) return objPreview;
        var parts = LocalPalMeshes.Read(file);
        previewedObj = file;
        objPreview = parts;
        return objPreview;
    }

    private byte[] ReadPortableModel(BrowserItem model)
    {
        RequirePortableAsset(model);
        if (model.FromProject) return project!.Entries[model.Value];
        if (IsPalObj(model)) return GltfStaticMeshExport.Write(ReadAsset(model), model.Label);
        var source = File.ReadAllBytes(model.Value);
        return IsGltf(model) ? GltfMaterialEdit.EmbedGltf(source,
            file => GltfModels.ReadSidecar(Path.GetDirectoryName(model.Value)!, file)) : source;
    }

    private void MakeEditablePalModelCopy(BrowserItem model)
    {
        var destination = StoreModelEdit(model, ReadPortableModel(model));
        SetSurfaceTools(true);
        if (MaterialSwatches.Items.OfType<MaterialSwatch>().FirstOrDefault(slot => slot.HasUv) is { } mappedSlot)
        {
            MaterialSwatches.SelectedItem = mappedSlot;
            Log(T($"Bewerkbare geometriekopie · {Path.GetFileName(destination)} · Gebruik ‘Vervang PNG…’ om je eigen albedo toe te wijzen.",
                $"Editable geometry copy · {Path.GetFileName(destination)} · Use ‘Replace PNG…’ to assign your own albedo."));
        }
        else
        {
            Log(T($"Bewerkbare geometriekopie · {Path.GetFileName(destination)} · Dit model heeft geen UV-coördinaten.",
                $"Editable geometry copy · {Path.GetFileName(destination)} · This model has no UV coordinates."));
        }
    }
}
