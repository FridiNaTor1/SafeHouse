using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;

namespace SlySdk.Native;

public partial class MainWindow
{
    private sealed record TexturePackRow(string Target, string Asset, string Detail, bool Available);

    private void RefreshTexturePackRows(string? preferredTarget = null)
    {
        var target = preferredTarget ?? (TexturePackRows.SelectedItem as TexturePackRow)?.Target;
        var rows = textureMappings.OrderBy(pair => pair.Key, StringComparer.OrdinalIgnoreCase).Select(pair =>
        {
            var available = project?.Entries.TryGetValue(pair.Value, out _) == true;
            return new TexturePackRow(pair.Key, pair.Value,
                available ? T("PNG in het project", "Project PNG") : T("PNG ontbreekt", "Missing PNG"), available);
        }).ToArray();
        TexturePackRows.ItemsSource = rows;
        TexturePackRows.SelectedItem = rows.SingleOrDefault(row => string.Equals(row.Target, target, StringComparison.OrdinalIgnoreCase))
            ?? rows.FirstOrDefault();
        TexturePackRows.Visibility = rows.Length == 0 ? Visibility.Collapsed : Visibility.Visible;
        TexturePackActions.Visibility = TexturePackRows.Visibility;
        TextureMappingStatus.Text = rows.Length == 0
            ? T("Kies een originele speltextuur en koppel je PNG om te beginnen.",
                "Choose an original game texture and map your PNG to get started.")
            : T($"{rows.Length:N0} gekoppelde vervangingen", $"{rows.Length:N0} mapped replacements");
        TexturePackExportButton.IsEnabled = rows.Length > 0 && rows.All(row => row.Available);
        UpdateTexturePackActions();
    }

    private void UpdateTexturePackLabels()
    {
        AutomationProperties.SetName(TexturePackRows, T("Gekoppelde vervangingen", "Mapped replacements"));
        TexturePackOpenButton.Content = T("Vervanging", "Replacement");
        TexturePackOpenButton.ToolTip = T("Bekijk de gekoppelde PNG in de preview", "View the mapped PNG in the preview");
        TexturePackOriginalButton.Content = T("Origineel", "Original");
        TexturePackOriginalButton.ToolTip = T("Bekijk de originele PNG uit de gekoppelde SafeHouse-installatie", "View the original PNG from the linked SafeHouse installation");
        TexturePackEditButton.Content = T("Bewerk…", "Edit…");
        TexturePackEditButton.ToolTip = T("Open de gekoppelde PNG in je foto-editor", "Open the mapped PNG in your image editor");
        TexturePackRemoveButton.Content = T("Ontkoppel", "Unmap");
        TexturePackRemoveButton.ToolTip = T("Haal deze koppeling uit het texturepack", "Remove this mapping from the texture pack");
        TexturePackExportButton.Content = T("Exporteer texturepack…", "Export texture pack…");
    }

    private void OnTexturePackSelectionChanged(object sender, SelectionChangedEventArgs e) => UpdateTexturePackActions();

    private void UpdateTexturePackActions()
    {
        var selected = TexturePackRows.SelectedItem as TexturePackRow;
        TexturePackOpenButton.IsEnabled = TexturePackEditButton.IsEnabled = selected is { Available: true };
        TexturePackOriginalButton.IsEnabled = selected is not null && OriginalTexturePath(selected.Target) is not null;
        TexturePackRemoveButton.IsEnabled = selected is not null;
    }

    private string? OriginalTexturePath(string target)
    {
        if (activeInstallation is not { } game || project?.Regions.Contains(game.Region, StringComparer.OrdinalIgnoreCase) != true
            || !SafeHouseTexturePack.IsTextureName(target)) return null;
        var path = Path.Combine(game.DataDirectory, "Textures", target);
        return File.Exists(path) ? path : null;
    }

    private void OpenTexturePackRow(object sender, RoutedEventArgs e) => Try(() =>
    {
        if (TexturePackRows.SelectedItem is TexturePackRow row) ShowMappedTexture(row.Asset);
    });

    private void OpenClickedTexturePackRow(object sender, MouseButtonEventArgs e) => Try(() =>
    {
        if (e.OriginalSource is DependencyObject clicked && ItemsControl.ContainerFromElement(TexturePackRows, clicked)
            is ListBoxItem { DataContext: TexturePackRow row }) ShowMappedTexture(row.Asset);
    });

    private void EditTexturePackRow(object sender, RoutedEventArgs e) => Try(() =>
    {
        if (TexturePackRows.SelectedItem is TexturePackRow row) BeginTextureEdit(ShowMappedTexture(row.Asset));
    });

    private void OpenOriginalTexturePackRow(object sender, RoutedEventArgs e) => Try(() =>
    {
        if (TexturePackRows.SelectedItem is not TexturePackRow row || OriginalTexturePath(row.Target) is not string path) return;
        if (AssetSource.SelectedIndex != 1) AssetSource.SelectedIndex = 1;
        BrowserQuery.Text = row.Target;
        var item = AssetTiles.Items.Cast<BrowserItem>().FirstOrDefault(candidate =>
            string.Equals(candidate.Value, path, StringComparison.OrdinalIgnoreCase));
        if (item is null) return;
        AssetTiles.SelectedItem = item;
        AssetTiles.ScrollIntoView(item);
    });

    private void RemoveTexturePackRow(object sender, RoutedEventArgs e)
    {
        if (TexturePackRows.SelectedItem is not TexturePackRow row) return;
        Try(() => RemoveTextureMapping(row.Target));
    }

    private void RemoveTextureMapping(string target)
    {
        if (!textureMappings.Remove(target)) return;
        modified = true;
        RefreshTexturePackRows();
        UpdateTextureEditControls();
        UpdatePlaytestControls();
        Log(T($"Texture ontkoppeld · {target}", $"Texture unmapped · {target}"));
    }

    private BrowserItem ShowMappedTexture(string asset)
    {
        if (project?.Entries.ContainsKey(asset) != true)
            throw new InvalidDataException(T("De gekoppelde PNG ontbreekt in het project.", "The mapped PNG is missing from this project."));
        if (AssetSource.SelectedIndex != 0) AssetSource.SelectedIndex = 0;
        BrowserQuery.Clear();
        var replacement = CurrentTile();
        if (replacement is null)
        {
            RefreshBrowser();
            replacement = CurrentTile();
        }
        if (replacement is null)
            throw new InvalidDataException(T("De gekoppelde PNG staat niet in de projectbibliotheek.", "The mapped PNG is outside the project texture library."));
        AssetTiles.SelectedItem = replacement;
        AssetTiles.ScrollIntoView(replacement);
        return replacement;

        BrowserItem? CurrentTile() => AssetTiles.Items.Cast<BrowserItem>().FirstOrDefault(item =>
            item.FromProject && string.Equals(item.Value, asset, StringComparison.OrdinalIgnoreCase));
    }

    private void HighlightTextureMapping(BrowserItem item)
    {
        var rows = TexturePackRows.Items.Cast<TexturePackRow>();
        var row = IsGameTexture(item)
            ? rows.FirstOrDefault(entry => string.Equals(entry.Target, Path.GetFileName(item.Value), StringComparison.OrdinalIgnoreCase))
            : item.FromProject ? rows.FirstOrDefault(entry => string.Equals(entry.Asset, item.Value, StringComparison.OrdinalIgnoreCase)) : null;
        if (row is null) return;
        TexturePackRows.SelectedItem = row;
        TexturePackRows.ScrollIntoView(row);
    }
}
