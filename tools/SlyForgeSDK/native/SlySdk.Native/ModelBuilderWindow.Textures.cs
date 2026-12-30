using System.Windows;
using System.Windows.Media.Imaging;

namespace SlySdk.Native;

public partial class ModelBuilderWindow
{
    internal Func<IEnumerable<(string Label, byte[] Png)>>? ReadModTextures { get; init; }
    private sealed record PaletteEntry(string Label, byte[] Png, BitmapSource Image);

    internal void ShowSurface(int index)
    {
        if ((uint)index >= parts.Length) return;
        PartList.SelectedIndex = index;
        PartList.ScrollIntoView(PartList.SelectedItem);
        SetMeshTool(MeshEditTool.Select);
        SetInspectorTab("surface");
    }

    private ModelBuilderPart? SurfaceBase => SelectedPart?.LocalReference is { } key && baseParts != null
        ? baseParts.GetValueOrDefault(key) : null;

    private void RefreshTextureOrigin()
    {
        var basis = SurfaceBase;
        RestoreTexture.Visibility = basis != null ? Visibility.Visible : Visibility.Collapsed;
        RestoreTexture.IsEnabled = basis != null && !SamePng(SelectedPart?.Png, basis.Png);
        TextureLibraryLabel.Text = SelectedPart?.Png == null ? T("Effen kleur", "Solid color")
            : basis != null && SamePng(SelectedPart.Png, basis.Png) ? T("Speltextuur · lokaal", "Game texture · local")
            : T("Modtextuur", "Mod texture");
    }

    private static bool SamePng(byte[]? a, byte[]? b) => ReferenceEquals(a,b) || a != null && b != null && a.AsSpan().SequenceEqual(b);

    internal void RefreshTexturePalette()
    {
        var selected = (TextureLibrary.SelectedItem as PaletteEntry)?.Png;
        var choices = new List<PaletteEntry>();
        var seen = new HashSet<string>();
        var skipped = 0;
        void Add(string label, byte[] png)
        {
            if (!seen.Add(GuestWorkspace.Hash(png))) return;
            try { choices.Add(new PaletteEntry(label, png, ReadTexture(png).Source)); }
            catch (Exception ex) when (ex is System.IO.IOException or FormatException or NotSupportedException or System.IO.InvalidDataException)
            { ++skipped; }
        }
        if (ReadModTextures != null)
            foreach (var (name,png) in ReadModTextures()) Add(name, png);
        // Keep stock game pixels out of the author palette and the package.
        foreach (var part in parts)
            if (part.Png is { } png && !(part.LocalReference is { } key && baseParts != null &&
                baseParts.TryGetValue(key, out var original) && SamePng(original.Png,png)))
                Add(part.Name, png);

        TextureLibrary.ItemsSource = choices;
        TextureLibrary.SelectedItem = choices.FirstOrDefault(e => SamePng(e.Png,selected)) ?? choices.FirstOrDefault();
        TextureLibrary.Visibility = UseTexture.Visibility = choices.Count > 0 ? Visibility.Visible : Visibility.Collapsed;
        TextureLibrary.ToolTip = T("Eigen PNG’s in dit project en op dit model", "Your project PNGs and model textures");
        System.Windows.Automation.AutomationProperties.SetName(TextureLibrary, TextureLibrary.ToolTip.ToString()!);
        UseTexture.Content = T("Gebruik op onderdeel", "Assign to part");
        RestoreTexture.Content = T("Herstel textuur", "Reset texture");
        RestoreTexture.ToolTip = T("Herstel alleen de originele afbeelding.", "Restore only the original image.");
        RefreshTextureOrigin();
        if (skipped > 0) TextureLibraryLabel.Text += T($" · {skipped} PNG’s te groot of ongeldig", $" · {skipped} oversized or invalid PNGs");
    }

    private void UseTextureClick(object sender, RoutedEventArgs e) => TryEdit(() =>
    {
        if (TextureLibrary.SelectedItem is PaletteEntry entry) ApplyPartTexture(entry.Png);
    });

    private void RestoreTextureClick(object sender, RoutedEventArgs e) => TryEdit(() =>
    {
        if (SurfaceBase is { } original) EditPart(part => part with { Png = original.Png });
    });
}
