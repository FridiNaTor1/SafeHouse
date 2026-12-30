using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using Microsoft.Win32;

namespace SlySdk.Native;

public partial class MainWindow
{
    private sealed record MaterialSwatch(int? Index, string Label, Brush Brush, IReadOnlyList<GltfModels.Part> Parts)
    {
        public GltfBaseColor.Texture? Albedo => Parts.Select(part => part.BaseColor).FirstOrDefault(texture => texture is not null);
        public BitmapSource? Texture => Albedo?.Pixels;
        public bool HasUv => Parts.All(part => part.Geometry.TextureCoordinates.Count > 0);
    }

    private void ShowMaterials(IReadOnlyList<GltfModels.Part> parts, int? selectedIndex = null)
    {
        var materials = parts.GroupBy(part => part.MaterialIndex).Select(group =>
        {
            var first = group.First();
            var name = first.MaterialName ?? (group.Key is int index
                ? T($"Materiaal {index + 1}", $"Material {index + 1}") : T("Standaardmateriaal", "Default material"));
            return new MaterialSwatch(group.Key, name, new SolidColorBrush(first.Color), group.ToArray());
        }).ToArray();
        MaterialSwatches.ItemsSource = materials;
        MaterialSwatches.SelectedItem = materials.FirstOrDefault(material => selectedIndex.HasValue && material.Index == selectedIndex)
            ?? materials.FirstOrDefault(material => material.Texture is not null) ?? materials.FirstOrDefault();
    }

    private void SelectMaterial(object sender, SelectionChangedEventArgs e) => DisplayMaterial();

    private void DisplayMaterial()
    {
        var swatch = MaterialSwatches.SelectedItem as MaterialSwatch;
        var texture = swatch?.Texture;
        var linked = AssetTiles.SelectedItem is BrowserItem tile && LinkedTile(tile);
        var overlay = MaterialUvOverlay.IsChecked == true;
        var uv = UvPreview.Create(swatch?.Parts ?? [], overlay ? texture : null, out var truncated);
        UvImage.Source = uv;
        UvEmpty.Text = uv is null && swatch is not null
            ? T("Geen UV-coördinaten in dit materiaal.", "This material has no UV coordinates.") : "";
        UvImage.ToolTip = linked ? LinkedModelHint : uv is null ? null : truncated
            ? T("Rechtsklik om UV’s te bewerken · eerste 20.000 driehoeken", "Right-click to edit UVs · first 20,000 triangles")
            : T("Rechtsklik om UV’s te bewerken", "Right-click to edit UVs");
        MaterialTextureImage.Source = texture;
        MaterialTextureHint.Text = texture is not null ? "" : T("Effen basiskleur", "Solid base color");
        MaterialTextureHint.Background = texture is null ? swatch?.Brush : null;
        MaterialTextureHint.Foreground = swatch is { Brush: SolidColorBrush fill } && fill.Color.ScR * .21 + fill.Color.ScG * .72 + fill.Color.ScB * .07 > .36
            ? Brushes.Black : (Brush)FindResource("Text");
        MaterialInfo.Text = texture is not null ? $"{texture.PixelWidth} × {texture.PixelHeight} · Albedo" : "";
        MaterialUvOverlay.IsEnabled = texture is not null && uv is not null;
        MaterialColorButton.Visibility = MaterialReplaceButton.Visibility = MaterialEditButton.Visibility =
            MaterialApplyButton.Visibility = linked ? Visibility.Collapsed : Visibility.Visible;
        LinkedMaterialButton.Visibility = linked ? Visibility.Visible : Visibility.Collapsed;
        LinkedMaterialButton.Content = T("Bewerk in modelbouwer…", "Edit in Model Builder…");
        LinkedMaterialButton.IsEnabled = linked && swatch?.Index != null;
        MaterialColorButton.IsEnabled = !linked && swatch?.Index is not null;
        MaterialReplaceButton.IsEnabled = !linked && swatch is { Index: not null, HasUv: true };
        MaterialEditButton.IsEnabled = !linked && swatch is { Index: not null, Albedo: not null };
        MaterialApplyButton.IsEnabled = !linked && GetMaterialEdit() is not null;
    }

    private void ToggleMaterialUv(object sender, RoutedEventArgs e) => DisplayMaterial();

    private void EditLinkedMaterial(object sender, RoutedEventArgs e)
    {
        if (AssetTiles.SelectedItem is BrowserItem { Vehicle: { Parts: not null } link } model
            && CurrentVehicleTile(link) && MaterialSwatches.SelectedItem is MaterialSwatch { Index: int index })
            Try(() => EditModelBuilderAsset(model.Value, surface: index));
    }

    private void EditMaterialColor()
    {
        if (MaterialSwatches.SelectedItem is not MaterialSwatch { Index: not null } material
            || AssetTiles.SelectedItem is not BrowserItem model) return;
        var original = material.Parts[0].Color;
        var picker = new Window
        {
            Owner = this, Title = T("Basiskleur", "Base color"), Width = 285, SizeToContent = SizeToContent.Height,
            ResizeMode = ResizeMode.NoResize, WindowStartupLocation = WindowStartupLocation.CenterOwner,
            Background = (Brush)FindResource("Panel"), Foreground = Foreground
        };
        var value = new TextBox { Text = $"#{original.R:X2}{original.G:X2}{original.B:X2}", MaxLength = 7 };
        var apply = new Button { Content = T("Pas toe", "Apply"), Margin = new Thickness(0, 7, 0, 0), IsDefault = true };
        var form = new StackPanel { Margin = new Thickness(12) };
        form.Children.Add(new TextBlock { Text = T("Basiskleur (#RRGGBB)", "Base color (#RRGGBB)") });
        form.Children.Add(value);
        form.Children.Add(apply);
        picker.Content = form;
        var color = original;
        value.TextChanged += (_, _) => apply.IsEnabled = System.Text.RegularExpressions.Regex.IsMatch(value.Text, @"\A#[0-9A-Fa-f]{6}\z");
        apply.Click += (_, _) =>
        {
            color = (Color)ColorConverter.ConvertFromString(value.Text);
            color.A = original.A;
            picker.DialogResult = true;
        };
        picker.Loaded += (_, _) => { value.Focus(); value.SelectAll(); };
        if (picker.ShowDialog() == true) ApplyMaterial(model, material.Index.Value, color, null);
    }

    private void ReplaceMaterialTexture()
    {
        if (MaterialSwatches.SelectedItem is not MaterialSwatch { Index: not null, HasUv: true } material
            || AssetTiles.SelectedItem is not BrowserItem model) return;
        if (OpenFile(T("Kies een nieuwe albedo-texture", "Choose a new albedo texture"), "PNG|*.png") is string file)
            ApplyMaterial(model, material.Index.Value, null, ReadEditPng(file));
    }

    private void OpenMaterialMenu(object sender, ContextMenuEventArgs e)
    {
        if (sender is not Border surface || AssetTiles.SelectedItem is not BrowserItem model
            || MaterialSwatches.SelectedItem is not MaterialSwatch material)
        {
            e.Handled = true;
            return;
        }
        var menu = new ContextMenu();
        if (LinkedTile(model))
        {
            AddMenuAction(menu, T("Open in modelbouwer…", "Open in Model Builder…"), () =>
            {
                if (ReferenceEquals(AssetTiles.SelectedItem, model) && ReferenceEquals(MaterialSwatches.SelectedItem, material))
                    EditLinkedMaterial(LinkedMaterialButton, new RoutedEventArgs());
            });
            surface.ContextMenu = menu;
            return;
        }
        AddMenuAction(menu, T("UV bewerken…", "Edit UVs…"), () => EditMaterialUv(model, material),
            material.Parts.Any(part => part.Geometry.TextureCoordinates.Count > 0));
        AddMenuAction(menu, T("Bewerk albedo in foto-editor…", "Edit albedo in image editor…"),
            () => BeginTextureEdit(model, material), material is { Index: not null, Albedo: not null });
        AddMenuAction(menu, T("Vervang albedo door PNG…", "Replace albedo with PNG…"),
            ReplaceMaterialTexture, material is { Index: not null, HasUv: true });
        AddMenuAction(menu, T("Bewaar albedo als PNG…", "Save albedo as PNG…"),
            () => ExportMaterialAlbedo(model, material), material.Albedo is not null);
        surface.ContextMenu = menu;
    }

    private void ExportMaterialAlbedo(BrowserItem model, MaterialSwatch material)
    {
        RequirePortableAsset(model);
        if (material.Albedo is not { } albedo) return;
        var picker = new SaveFileDialog { Filter = "PNG|*.png", DefaultExt = ".png", CreateTestFile = false, OverwritePrompt = true,
            FileName = SafeName($"{model.Label}-{material.Label}") + ".png" };
        if (picker.ShowDialog(this) != true) return;
        var encoder = new PngBitmapEncoder();
        encoder.Frames.Add(BitmapFrame.Create(albedo.SourcePixels));
        AssetFileExport.Write(picker.FileName, ".png", encoder.Save,
            T("Kies een nieuw .png-bestand.", "Choose a new .png file."));
    }

    private string ApplyMaterial(BrowserItem model, int index, Color? color, byte[]? png, byte[]? verifiedSource = null)
    {
        // An external PNG edit must patch the exact bytes that passed validation,
        // even if its original .gltf or one of its sidecars changes on disk.
        var source = verifiedSource ?? ReadPortableModel(model);
        // Preserve the editable source when the selected GLB is still its exact output.
        // Foreign GLBs and models with other edits keep the lossless GLB edit path.
        var authored = MaterialSource(model, source, index, color, png);
        var data = authored?.BuildGlb() ?? GltfMaterialEdit.Update(source, index, color, png);
        var updated = authored == null ? null : (authored with { ArtifactSha256 = ArtifactHash(data) }).Encode();
        var destination = StoreModelEdit(model, data, updated);
        if (current == "assets") ShowMaterials(shapes[destination], index);
        Log(T($"Materiaal bijgewerkt · {model.Label}", $"Material updated · {model.Label}"));
        return destination;
    }

    private ModelBuilderDocument? MaterialSource(BrowserItem model, byte[] source, int index, Color? color, byte[]? png)
    {
        if (!model.FromProject || color is { A: < 255 } ||
            png is { Length: > ModelBuilderDocument.MaxPartPngBytes }) return null;
        ModelBuilderDocument document;
        try
        {
            if (EditableModelSource(model.Value, source) is not { } draft) return null;
            document = draft;
            if ((uint)index >= document.Parts.Length || !string.Equals(document.ArtifactSha256, ArtifactHash(source), StringComparison.OrdinalIgnoreCase)
                || !document.BuildGlb().AsSpan().SequenceEqual(source)) return null;
        }
        catch (Exception issue) when (issue is InvalidDataException or System.Text.Json.JsonException or FormatException)
        {
            return null;
        }
        var part = document.Parts[index];
        document.Parts[index] = part with {
            Hex = color is { } tint ? $"#{tint.R:X2}{tint.G:X2}{tint.B:X2}" : part.Hex,
            Png = png ?? part.Png
        };
        return document;
    }

    private string StoreModelEdit(BrowserItem model, byte[] data, byte[]? authoredSource = null)
    {
        RequirePortableAsset(model);
        var parts = GltfModels.Read(data);
        EnsureAssetProject();
        var destination = model.FromProject ? model.Value : NextModelAsset($"{model.Label}-edit");
        ValidatePrivateAssetEdit(destination, data);
        RefreshSampleSources(destination, data);
        project!.Entries[destination] = data;
        if (authoredSource != null) project.Entries[ModelBuilderSourcePath(destination)] = authoredSource;
        shapes[destination] = parts;
        thumbnails.Remove(destination);
        modified = true;
        if (current == "assets")
        {
            var camera = Viewport.Camera;
            if (AssetSource.SelectedIndex != 0) AssetSource.SelectedIndex = 0;
            BrowserQuery.Clear();
            RefreshBrowser();
            AssetTiles.SelectedItem = AssetTiles.Items.Cast<BrowserItem>().Single(item => item.Value == destination);
            Viewport.Camera = camera;
        }
        return destination;
    }

    private string NextModelAsset(string label)
    {
        var stem = "assets/models/" + SafeName(label);
        var key = stem + ".glb";
        for (int number = 2; project!.Entries.ContainsKey(key); number++) key = $"{stem}-{number}.glb";
        return key;
    }
}
