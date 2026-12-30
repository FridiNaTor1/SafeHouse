using System.Windows;
using System.Windows.Automation;

namespace SlySdk.Native;

public partial class MainWindow
{
    private void ResizeModelHeader(object sender, SizeChangedEventArgs e)
    {
        if (ready && e.WidthChanged) UpdatePreviewEditButton();
    }

    private void UpdatePreviewEditButton()
    {
        if (PreviewEditModelButton is null) return;
        var item = current == "assets" ? AssetTiles?.SelectedItem as BrowserItem : null;
        var visible = item is { Actor: null } && SceneVisual?.Content != null &&
            (item.FromProject && CanEditProjectMesh(item.Value) || WorkshopAsset(item) || IsPalObj(item));
        PreviewEditModelButton.Visibility = visible ? Visibility.Visible : Visibility.Collapsed;
        if (!visible || item is null) return;
        var label = PreviewEditCaption.Text = NativeCharacter(item)
            ? T("Animatie als mod", "Animation mod") : T("Model bewerken", "Edit model");
        AutomationProperties.SetName(PreviewEditModelButton, label);
        PreviewEditCaption.Visibility = PreviewDock.ActualWidth >= (CanFocusEditor ? 388 : 232) * Math.Max(1, FontSize/12)
            ? Visibility.Visible : Visibility.Collapsed;
        PreviewEditModelButton.ToolTip = NativeCharacter(item)
            ? T($"Bewerk een clip van {item.Label} en bewaar de wijzigingen als .sly3mod.",
                $"Edit a clip for {item.Label} and save its changes as a .sly3mod.")
            : item.FromProject
            ? $"{label} · {item.Label}"
            : T($"Bewerk een projectkopie van {item.Label}. De bron blijft intact.",
                $"Edit a project copy of {item.Label}. The source stays unchanged.");
    }

    private void EditPreviewMesh(object sender, RoutedEventArgs e)
    {
        if (current != "assets" || AssetTiles.SelectedItem is not BrowserItem { Actor: null } item ||
            guestCancellation != null || SceneVisual.Content is null) return;
        Try(() =>
        {
            if (item.FromProject && CanEditProjectMesh(item.Value)) EditProjectMesh(item.Value);
            else if (IsPalObj(item)) MakeEditablePalModelCopy(item);
            else if (WorkshopAsset(item)) OpenRigWorkshop();
        });
    }
}
