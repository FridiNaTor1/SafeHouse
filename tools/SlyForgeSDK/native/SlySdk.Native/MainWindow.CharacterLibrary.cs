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

    private void ReadCharacterLibrary()
    {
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
        var byTarget = previews.ToDictionary(model => model.CatalogTarget!, StringComparer.OrdinalIgnoreCase);
        var records = new List<BrowserItem>();
        foreach (var group in index.Result.GroupBy(actor => (actor.Group, actor.ClassId)))
        {
            var source = group.FirstOrDefault(actor => byTarget.ContainsKey(actor.Identity))
                ?? group.FirstOrDefault(actor => actor.World == "i_trainer") ?? group.First();
            if (byTarget.Remove(source.Identity, out var model))
            {
                browser.Add(model);
                continue;
            }
            records.Add(new BrowserItem(CharacterName(source), source.Identity,
                Source: $"{GameLabel(game)} · {T("Bronrecord", "Source record")}", Actor: source));
        }

        browser.Sort((left, right) => StringComparer.OrdinalIgnoreCase.Compare(left.Label, right.Label));
        characterPreviewCount = browser.Count;
        browser.AddRange(records.OrderBy(record => record.Label, StringComparer.OrdinalIgnoreCase));
    }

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
        CharacterSourceMessage.Text = T("Geen lokale 3D-export", "No local 3D export");
        CharacterSourceLevel.Content = T("Open bronlevel", "Open source level");
        CharacterSourceLevel.ToolTip = T("Open het originele level en zoek dit object-ID in de wereldeditor.",
            "Open the original level and look up this object ID in the world editor.");
        CharacterSourceLevel.Visibility = SafeHouseWorldEditorModule.IsInstalled && actor.Oid > 0
            ? Visibility.Visible : Visibility.Collapsed;
        InspectorName.Text = item.Label;
        InspectorDetails.Text = $"{item.Source}\n{actor.World} · {actor.Group}\n{actor.ClassName} · OID {actor.Oid}";
        InspectorDetails.ToolTip = actor.Part;
    }

    private void OpenCharacterSourceLevel(object sender, RoutedEventArgs e)
    {
        if (AssetTiles.SelectedItem is BrowserItem { Actor: { } actor })
            Try(() => OpenCharacterInWorld(actor));
    }
}
