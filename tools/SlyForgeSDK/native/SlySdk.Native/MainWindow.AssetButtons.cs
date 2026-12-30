using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Media;
using Glyph = System.Windows.Shapes.Path;

namespace SlySdk.Native;

public partial class MainWindow
{
    // Keep every action reachable when the dock gets narrow. Full labels remain
    // available to keyboard navigation and accessibility tools.
    private void FitAssetButtons()
    {
        if (!ready || !InAssetLibrary) return;
        bool characters = BrowsingOriginalCharacters;
        var category = current == "textures" ? TexturesCategory : characters ? CharactersCategory : MeshesCategory;
        double scale = Math.Max(1, FontSize / 12d);
        var width = Math.Max(0, AssetCategories.ActualWidth);
        foreach (var (button, label, icon) in new[]
        {
            (MeshesCategory, "Meshes", "MeshIcon"), (TexturesCategory, "Textures", "TextureIcon"),
            (CharactersCategory, T("Personages", "Characters"), "CharacterIcon")
        })
            FitAction(button, label, icon, width >= 328 * scale || (width >= 216 * scale && button == category));
        var footer = Math.Max(0, GalleryButtons.ActualWidth);
        FitAction(GalleryImport, T("Importeer GLB", "Import GLB"), "FolderIcon", footer >= 280 * scale);
        FitAction(GalleryAdd, T("Voeg toe aan scène", "Add to scene"), "AddIcon", footer >= 195 * scale);
        FitAction(ImportTextureButton, T("Importeer PNG…", "Import PNG…"), "FolderIcon", footer >= 158 * scale);
    }

    private void FitAction(Button button, string label, string icon, bool showText)
    {
        if (button.Content is not StackPanel { Tag: "responsive" } panel)
        {
            panel = new StackPanel { Orientation = Orientation.Horizontal, Tag = "responsive" };
            panel.Children.Add(new Glyph { Data = (Geometry)FindResource(icon), Style = (Style)FindResource("Glyph"),
                Width = 16, Height = 16, Stretch = Stretch.Uniform });
            panel.Children.Add(new TextBlock { VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(5,0,0,0) });
            button.Content = panel;
            button.Padding = new Thickness(6, 3, 6, 3);
            ToolTipService.SetShowOnDisabled(button, true);
        }
        var text = (TextBlock)panel.Children[1];
        text.Text = label;
        text.Visibility = showText ? Visibility.Visible : Visibility.Collapsed;
        button.ToolTip = label;
        AutomationProperties.SetName(button, label);
    }
}
