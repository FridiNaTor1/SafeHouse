using System.IO;
using System.Windows;

namespace SlySdk.Native;

public partial class MainWindow
{
    private string AdjustTextureLabel => T("Kleuren en alfa…", "Colors and alpha…");

    // Only loose project PNGs and images the Mod library identified as authored.
    // Preview pixels from game data and generic GLBs are never copied here.
    private byte[]? AdjustmentSource(BrowserItem? item)
    {
        if (project == null || current != "textures" || AssetSource.SelectedIndex != 0 || item == null) return null;
        if (item.Usage is { } usage) return usage.OwnedPng;
        return item.FromProject && IsPng(item.Value) ? project.Entries.GetValueOrDefault(item.Value) : null;
    }

    private void AdjustTextureClick(object sender, RoutedEventArgs e)
    {
        if (textureAsset is { } item) Try(() => AdjustTexture(item));
    }

    private void AdjustTexture(BrowserItem item)
    {
        if (!ReferenceEquals(item, textureAsset) || AdjustmentSource(item) is not { } pixels || project is not { } archive) return;
        const string folder = "assets/textures/";
        static string PathFor(string name) => folder + name + ".png";
        bool Occupied(string name) => archive.Entries.Keys.Any(path =>
            string.Equals(path.Normalize(), PathFor(name).Normalize(), StringComparison.OrdinalIgnoreCase));
        string? CheckName(string name)
        {
            if (string.IsNullOrWhiteSpace(name) || name != name.Trim() || name.Contains('/') || name.EndsWith('.')
                || name.EndsWith(".png", StringComparison.OrdinalIgnoreCase))
                return T("Kies een naam zonder pad of extensie.", "Choose a name without a path or extension.");
            try { ProjectArchive.ValidatePath(PathFor(name)); }
            catch (InvalidDataException) { return T("Ongeldige bestandsnaam.", "Invalid file name."); }
            return Occupied(name) ? T("Deze PNG bestaat al. Kies een andere naam.", "That PNG already exists. Choose another name.") : null;
        }

        var stem = (item.Label.Length <= 90 ? SafeName(item.Label) : "texture") + T("-kopie", "-copy");
        var name = stem;
        for (int i = 2; Occupied(name); i++) name = $"{stem}-{i}";
        var editor = new TextureAdjustmentWindow(this, T, item.Label, name, pixels, CheckName);
        if (editor.ShowDialog() != true || editor.Result is not { } png) return;
        name = editor.NewName.Text;
        if (!ReferenceEquals(archive, project) || !ReferenceEquals(textureAsset, item) || AdjustmentSource(item) != pixels)
            throw new InvalidOperationException(T("De projecttextuur is gewijzigd. Open de editor opnieuw.",
                "The project texture changed. Reopen the editor."));
        if (CheckName(name) is { } error) throw new InvalidDataException(error);

        // Validate the complete archive (including ambiguous paths and size)
        // before adding the independent copy. No replacement mapping changes.
        var destination = PathFor(name);
        var files = archive.Entries.Where(pair => pair.Key.StartsWith(folder, StringComparison.Ordinal)).ToDictionary();
        files.Add(destination, png);
        archive.ReplaceEntries(folder, files);
        modified = true;
        BrowserQuery.Clear();
        RefreshBrowser();
        ShowMappedTexture(destination);
        Log(T($"Nieuwe projecttextuur · {name}.png", $"New project texture · {name}.png"));
    }
}
