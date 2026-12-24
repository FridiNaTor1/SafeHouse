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
        var overlay = MaterialUvOverlay.IsChecked == true;
        var uv = UvPreview.Create(swatch?.Parts ?? [], overlay ? texture : null, out var truncated);
        UvImage.Source = uv;
        UvEmpty.Text = uv is null && swatch is not null
            ? T("Geen UV-coördinaten in dit materiaal.", "This material has no UV coordinates.") : "";
        UvImage.ToolTip = truncated ? T("Eerste 20.000 UV-driehoeken", "First 20,000 UV triangles") : null;
        MaterialTextureImage.Source = texture;
        MaterialTextureHint.Text = texture is not null ? "" : T("Effen basiskleur", "Solid base color");
        MaterialTextureHint.Background = texture is null ? swatch?.Brush : null;
        MaterialTextureHint.Foreground = swatch is { Brush: SolidColorBrush fill } && fill.Color.ScR * .21 + fill.Color.ScG * .72 + fill.Color.ScB * .07 > .36
            ? Brushes.Black : (Brush)FindResource("Text");
        MaterialInfo.Text = texture is not null ? $"{texture.PixelWidth} × {texture.PixelHeight} · Albedo" : "";
        MaterialUvOverlay.IsEnabled = texture is not null && uv is not null;
        MaterialColorButton.IsEnabled = swatch?.Index is not null;
        MaterialReplaceButton.IsEnabled = swatch is { Index: not null, HasUv: true };
        MaterialEditButton.IsEnabled = swatch is { Index: not null, Albedo: not null };
        MaterialApplyButton.IsEnabled = GetMaterialEdit() is not null;
    }

    private void ToggleMaterialUv(object sender, RoutedEventArgs e) => DisplayMaterial();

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
        if (material.Albedo is not { } albedo) return;
        var picker = new SaveFileDialog { Filter = "PNG|*.png", DefaultExt = ".png",
            FileName = SafeName($"{model.Label}-{material.Label}") + ".png" };
        if (picker.ShowDialog(this) != true) return;
        var encoder = new PngBitmapEncoder();
        encoder.Frames.Add(BitmapFrame.Create(albedo.SourcePixels));
        using var target = File.Create(picker.FileName);
        encoder.Save(target);
    }

    private string ApplyMaterial(BrowserItem model, int index, Color? color, byte[]? png)
    {
        var source = ReadPortableModel(model);
        var data = GltfMaterialEdit.Update(source, index, color, png);
        var destination = StoreModelEdit(model, data);
        if (current == "assets") ShowMaterials(shapes[destination], index);
        Log(T($"Materiaal bijgewerkt · {model.Label}", $"Material updated · {model.Label}"));
        return destination;
    }

    private string StoreModelEdit(BrowserItem model, byte[] data)
    {
        var parts = GltfModels.Read(data);
        EnsureAssetProject();
        var destination = model.FromProject ? model.Value : NextModelAsset($"{model.Label}-edit");
        project!.Entries[destination] = data;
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
