using System.Globalization;
using System.IO;
using System.Security.Cryptography;
using System.Text.Json;
using System.Windows;

namespace SlySdk.Native;

public partial class MainWindow
{
    private readonly Dictionary<string, Task<SafeHouseCharacterIndex.Actor[]>> characterIndexes = new(StringComparer.OrdinalIgnoreCase);
    private bool characterIndexPending;
    private int characterPreviewCount;
    private CancellationTokenSource? characterPreviewCancellation;
    private Task pendingCharacterPreview = Task.CompletedTask;

    private void ReadCharacterLibrary()
    {
        StopCharacterGrid();
        EnterCharacterBrowser();
        characterSources.Clear();
        characterCatalog.Clear();
        characterIndexPending = false;
        characterPreviewCount = 0;
        if (activeInstallation is not { } game) return;
        if (!characterIndexes.TryGetValue(game.ManifestPath, out var index))
        {
            characterIndexes[game.ManifestPath] = index = Task.Run(() => SafeHouseCharacterIndex.Read(game));
            _ = RefreshWhenIndexed(index, game.ManifestPath);
        }
        characterIndexPending = !index.IsCompleted;
        if (!index.IsCompletedSuccessfully) return;

        var previews = game.Region switch
        {
            "Europe" => ReadPalModelCatalog(PalWorldCodes(game)),
            "USA" => ReadUsaCharacterPreviews(game, index.Result),
            _ => []
        };
        foreach (var preview in previews)
            characterCatalog.TryAdd(preview.CatalogTarget!, preview);
        var records = new List<BrowserItem>();
        foreach (var group in index.Result.GroupBy(actor => (actor.Group, actor.ClassId)))
        {
            foreach (var actor in group) characterSources.TryAdd(actor.SourceIdentity, actor);
            var source = group.FirstOrDefault(actor => characterCatalog.ContainsKey(actor.Identity))
                ?? group.FirstOrDefault(actor => ReadCachedCharacter(game, actor) is not null)
                ?? group.FirstOrDefault(actor => actor.World == "i_trainer") ?? group.First();
            var item = CharacterTile(game, source, PreferCharacterCatalog(source));
            if (item.Actor is null || characterCatalog.ContainsKey(source.Identity)) browser.Add(item);
            else records.Add(item);
        }

        browser.Sort((left, right) => StringComparer.OrdinalIgnoreCase.Compare(left.Label, right.Label));
        browser.AddRange(records.OrderBy(record => record.Label, StringComparer.OrdinalIgnoreCase));
        characterPreviewCount = browser.Count(row => row is { Actor: null, Thumbnail: not null });
        StartCharacterGrid(game);
    }

    private BrowserItem? ReadCachedCharacter(SafeHouseInstallations.Installation game, SafeHouseCharacterIndex.Actor actor)
    {
        if (characterThumbnailStamps.Count == 0) return null;
        var path = SafeHouseCharacterPreview.CachePath(characterCacheRoot, game, actor);
        return path is not null && CharacterThumbnail(path) is { } image
            ? CharacterPose(game, actor, path) with { Thumbnail = image } : null;
    }

    private BrowserItem CharacterPose(SafeHouseInstallations.Installation game, SafeHouseCharacterIndex.Actor actor, string path) =>
        new(CharacterName(actor), path, Source: $"{GameLabel(game)} · {T("3D-pose", "3D pose")}", CatalogTarget: actor.Identity);

    private List<BrowserItem> ReadUsaCharacterPreviews(SafeHouseInstallations.Installation game,
        IReadOnlyList<SafeHouseCharacterIndex.Actor> actors)
    {
        var models = new List<BrowserItem>();
        var directory = Path.Combine(Local, "USA Catalog");
        var catalog = Path.Combine(directory, "catalog.json");
        if (!File.Exists(catalog)) return models;
        var sources = actors.ToLookup(actor => $"sly3:usa:{actor.Identity}", StringComparer.OrdinalIgnoreCase);
        var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);

        Try(() =>
        {
            using var contents = JsonDocument.Parse(File.ReadAllText(catalog));
            foreach (var row in contents.RootElement.EnumerateArray())
            {
                if (!TryCatalogText(row, "target", out var target) || !TryCatalogText(row, "file", out var relative)
                    || !TryCatalogText(row, "objectsSha256", out var expectedObjects)
                    || !TryCatalogText(row, "graphicsSha256", out var expectedGraphics)
                    || Path.IsPathRooted(relative) || sources[target].FirstOrDefault() is not { } actor) continue;

                var file = Path.GetFullPath(Path.Combine(directory, relative));
                if (Path.GetRelativePath(directory, file).StartsWith("..", StringComparison.Ordinal)
                    || !File.Exists(file) || (Path.GetExtension(file).ToLowerInvariant() is not (".gltf" or ".glb"))) continue;

                var source = Path.Combine(game.DataDirectory, actor.Part);
                var graphics = Path.Combine(Path.GetDirectoryName(source)!, "Graphics.bin");
                if (!MatchesPreviewSource(source, expectedObjects) || !MatchesPreviewSource(graphics, expectedGraphics)
                    || !seen.Add(actor.Identity)) continue;
                models.Add(new BrowserItem(CharacterName(actor), file, Source: GameLabel(game), CatalogTarget: actor.Identity));
            }
        });
        return models;
    }

    private static bool TryCatalogText(JsonElement row, string property, out string value)
    {
        value = row.ValueKind == JsonValueKind.Object && row.TryGetProperty(property, out var text)
            && text.ValueKind == JsonValueKind.String ? text.GetString() ?? "" : "";
        return !string.IsNullOrWhiteSpace(value);
    }

    private static bool MatchesPreviewSource(string path, string expected)
    {
        if (expected.Length != 64 || !File.Exists(path)) return false;
        using var stream = File.OpenRead(path);
        return Convert.ToHexString(SHA256.HashData(stream)).Equals(expected, StringComparison.OrdinalIgnoreCase);
    }

    private async Task RefreshWhenIndexed(Task<SafeHouseCharacterIndex.Actor[]> task, string manifest)
    {
        try { await task; }
        catch (Exception issue) when (issue is IOException or UnauthorizedAccessException or JsonException
            or ArgumentException or InvalidOperationException or KeyNotFoundException)
        {
            Log(T($"Personage-index onleesbaar · {issue.Message}", $"Character index unreadable · {issue.Message}"), true);
        }
        if (BrowsingOriginalCharacters && string.Equals(activeInstallation?.ManifestPath, manifest, StringComparison.OrdinalIgnoreCase))
            RefreshBrowser();
    }

    private static string CharacterName(SafeHouseCharacterIndex.Actor actor)
    {
        var name = actor.Group switch
        {
            "jt" => "Sly Cooper",
            "shaman" => "The Guru",
            "npc_baron" => "Black Baron",
            "npc_le_fwee" => "LeFwee",
            "npc_doctor_m" => "Dr. M",
            _ => actor.Group
        };
        if (name.StartsWith("npc_", StringComparison.Ordinal)) name = name[4..];
        return CultureInfo.InvariantCulture.TextInfo.ToTitleCase(name.Replace('_', ' '));
    }

    private void DisplayCharacterSource(BrowserItem item, SafeHouseCharacterIndex.Actor actor)
    {
        WorkspaceTitle.Text = item.Label;
        SceneWorkspace.Visibility = Visibility.Collapsed;
        CharacterSourcePreview.Visibility = Visibility.Visible;
        CharacterSourceMessage.Text = T("Geen lokaal model. Open het bronlevel om het personage op te zoeken.",
            "No local model. Open the source level to find this character.");
        CharacterSourceMessage.ToolTip = null;
        CharacterSourceLevel.Content = T("Open bronlevel", "Open source level");
        CharacterSourceLevel.ToolTip = T("Open het originele level en zoek dit object-ID in de wereldeditor.",
            "Open the original level and look up this object ID in the world editor.");
        CharacterSourceLevel.Visibility = SafeHouseWorldEditorModule.IsInstalled && actor.Oid > 0
            ? Visibility.Visible : Visibility.Collapsed;
        InspectorName.Text = item.Label;
        InspectorDetails.Text = $"{item.Source}\n{actor.World} · {actor.Group}\n{actor.ClassName} · OID {actor.Oid}";
        InspectorDetails.ToolTip = actor.Part;
        if (activeInstallation is { } game && File.Exists(SafeHouseCharacterPreview.PreviewRuntime(game)))
            pendingCharacterPreview = LoadCharacterPose(item, game, actor);
        else
            CharacterSourceMessage.Text = T("Koppel een spelinstallatie met de SlyForge-runtime voor de 3D-preview.",
                "Connect a game installation with the SlyForge runtime for the 3D preview.");
    }

    private async Task LoadCharacterPose(BrowserItem item, SafeHouseInstallations.Installation game,
        SafeHouseCharacterIndex.Actor actor)
    {
        characterPreviewCancellation?.Cancel();
        automaticCharacterRequest?.Cancel();
        using var request = new CancellationTokenSource();
        characterPreviewCancellation = request;
        CharacterSourceMessage.Text = T("3D-pose laden uit het originele level…",
            "Loading the 3D pose from the original level…");
        bool StillSelected() => !request.IsCancellationRequested && BrowsingOriginalCharacters
            && activeInstallation?.ManifestPath == game.ManifestPath && Equals(AssetTiles.SelectedItem, item);
        try
        {
            var model = await PrepareCharacterPreview(game, item, actor, request.Token);
            if (StillSelected()) PublishCharacterTile(item, model, open: true);
        }
        catch (OperationCanceledException) when (request.IsCancellationRequested) { }
        catch (Exception issue) when (IsCharacterPreviewFailure(issue))
        {
            if (!StillSelected()) return;
            CharacterSourceMessage.Text = actor.OutfitId is int outfit
                && issue.Message.Contains("outfit unavailable", StringComparison.OrdinalIgnoreCase)
                ? T($"Outfit {outfit} staat in het bronrecord, maar heeft geen beschikbare 3D-preview in {actor.World}. Kies een andere outfit of levelpose.",
                    $"Outfit {outfit} is listed in the source record but has no available 3D preview in {actor.World}. Choose another outfit or the level pose.")
                : T("3D-preview kon niet worden gemaakt. Open het bronlevel of verbind een bijgewerkte runtime.",
                    "Could not create a 3D preview. Open the source level or connect an updated runtime.");
            CharacterSourceMessage.ToolTip = issue.Message;
            UpdateCharacterVariantStatus(actor, T("Geen preview", "Unavailable"));
            MarkCharacterUnavailable(game, item, actor, issue);
        }
        finally
        {
            if (ReferenceEquals(characterPreviewCancellation, request)) characterPreviewCancellation = null;
        }
    }

    private void OpenCharacterSourceLevel(object sender, RoutedEventArgs e)
    {
        if (AssetTiles.SelectedItem is BrowserItem { Actor: { } actor })
            Try(() => OpenCharacterInWorld(actor));
    }
}
