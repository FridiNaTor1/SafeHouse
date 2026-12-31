using System.IO;
using System.Text.Json;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Input;

namespace SlySdk.Native;

public partial class MainWindow
{
    private sealed record SceneChange(SceneItem Item, int Index, Placement? Before, Placement? After);

    private static readonly JsonSerializerOptions SceneJson = new()
    {
        RespectNullableAnnotations = true,
        RespectRequiredConstructorParameters = true
    };

    private List<SceneItem> ReadProjectScene(ProjectArchive archive)
    {
        // A missing scene descriptor is the legacy single-GLB layout. An empty list
        // is an explicit edit and must survive regular saves and draft recovery.
        const string legacy = "assets/scene.glb";
        if (!archive.Entries.ContainsKey(ScenePath))
            return archive.Entries.ContainsKey(legacy)
                ? [new SceneItem(Guid.NewGuid().ToString("N"), archive.Name, legacy, new Placement(0, 0, 0, 0, 1))]
                : [];

        List<SceneItem> items;
        try
        {
            items = JsonSerializer.Deserialize<List<SceneItem>>(archive.ReadText(ScenePath), SceneJson)
                ?? throw new JsonException();
        }
        catch (JsonException error)
        {
            throw new InvalidDataException(T("Ongeldige sc\u00e8ne", "Invalid scene") + $" \u00b7 {ScenePath} {error.Path}", error);
        }
        ValidateProjectScene(archive, items);
        return items;
    }

    private void ValidateProjectScene(ProjectArchive archive, IReadOnlyList<SceneItem> items)
    {
        var ids = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        for (int i = 0; i < items.Count; i++)
        {
            var item = items[i];
            var source = $"{ScenePath}[{i}]";
            if (item == null || string.IsNullOrWhiteSpace(item.Id) || !ids.Add(item.Id))
                throw new InvalidDataException(source + T(" mist een uniek object-ID.", " requires a unique object ID."));
            if (string.IsNullOrWhiteSpace(item.Asset) || !item.Asset.EndsWith(".glb", StringComparison.OrdinalIgnoreCase)
                || !archive.Entries.ContainsKey(item.Asset))
                throw new InvalidDataException(source + T(" mist een GLB", " has no matching GLB") + $" \u00b7 {item.Asset}");
            var pose = item.Place;
            if (pose == null || !double.IsFinite(pose.X) || !double.IsFinite(pose.Y) || !double.IsFinite(pose.Z)
                || !double.IsFinite(pose.Rotation) || !double.IsFinite(pose.Scale) || pose.Scale <= 0)
                throw new InvalidDataException(source + T(" heeft een ongeldige transformatie.", " has an invalid transform."));
        }
    }

    private string? SelectedModelAsset => current switch
    {
        "scene" => selected?.Asset,
        "assets" when AssetTiles.SelectedItem is BrowserItem { FromProject: true } item => item.Value,
        _ => null
    };

    private void UpdateSceneSelectionControls()
    {
        var hasSceneSelection = current == "scene" && selected is not null;
        SceneAddButton.ToolTip = T("Maak, importeer of plaats een model.", "Create, import or place a model.");
        SceneDeleteButton.Content = T("Verwijder", "Delete");
        SceneDeleteButton.IsEnabled = hasSceneSelection;
        SceneDeleteButton.ToolTip = T("Verwijder het object uit de scène · Delete", "Remove the object from the scene · Delete");
        SceneEditModelButton.Content = T("Model bewerken…", "Edit model…");
        var canEditModel = SelectedModelAsset is { } asset && CanEditProjectMesh(asset);
        SceneToolbarEditModelButton.Visibility = hasSceneSelection ? Visibility.Visible : Visibility.Collapsed;
        SceneEditModelButton.Visibility = canEditModel || hasSceneSelection ? Visibility.Visible : Visibility.Collapsed;
        SceneEditModelButton.IsEnabled = canEditModel;
        SceneEditModelButton.ToolTip = SceneEditModelButton.IsEnabled
            ? T("Bewerk het geselecteerde projectmodel.", "Edit the selected project model.")
            : T("Deze GLB bevat geen modelbouwerbron. Je kunt het model bekijken en materialen bewerken in Assets.",
                "This GLB has no Model Builder source. View the model and edit its materials in Assets.");
        if (current == "assets" && AssetTiles.SelectedItem is BrowserItem { Vehicle: { } link })
        {
            SceneEditModelButton.IsEnabled = link.Parts != null && CurrentVehicleTile(link);
            SceneEditModelButton.ToolTip = link.Error ?? LinkedModelHint;
        }
    }

    private void SyncSceneListSelection()
    {
        var wasSelecting = selecting;
        selecting = true;
        BrowserRows.SelectedItem = selected is { } item
            ? BrowserRows.Items.Cast<BrowserItem>().FirstOrDefault(row => row.Value == item.Id)
            : null;
        selecting = wasSelecting;
    }

    private void OpenSceneHierarchyMenu(object sender, ContextMenuEventArgs e)
    {
        if (current != "scene")
        {
            e.Handled = true;
            return;
        }
        var source = e.CursorLeft < 0 && e.CursorTop < 0
            ? Keyboard.FocusedElement as DependencyObject
            : e.OriginalSource as DependencyObject;
        if (source is null) return;
        var row = ItemsControl.ContainerFromElement(BrowserRows, source) as ListBoxItem;
        var target = row is { DataContext: BrowserItem entry } ? scene.FirstOrDefault(item => item.Id == entry.Value) : null;
        if (target is not null)
        {
            SetSelection(target);
            row!.Focus();
        }
        PopulateSceneMenu(BrowserRows.ContextMenu, target);
    }

    private void OpenSceneAddMenu(object sender, RoutedEventArgs e)
    {
        var menu = new ContextMenu { Placement = PlacementMode.Bottom, PlacementTarget = SceneAddButton };
        PopulateSceneMenu(menu, null);
        SceneAddButton.ContextMenu = menu;
        menu.IsOpen = true;
    }

    private void PopulateSceneMenu(ContextMenu menu, SceneItem? item)
    {
        menu.Items.Clear();
        if (item is not null)
        {
            AddMenuAction(menu, (string)SceneEditModelButton.Content, () => EditProjectMesh(item.Asset, fromScene: true),
                CanEditProjectMesh(item.Asset));
            var edit = (MenuItem)menu.Items[0];
            edit.ToolTip = SceneEditModelButton.ToolTip;
            ToolTipService.SetShowOnDisabled(edit, true);
            AddMenuAction(menu, T("Dupliceer object", "Duplicate object"), () => DuplicateSceneObject(item));
            AddMenuAction(menu, T("Verwijder uit scène", "Remove from scene"), () => DeleteSceneObject(item));
            ((MenuItem)menu.Items[^1]).InputGestureText = "Del";
            menu.Items.Add(new Separator());
        }
        AddMenuAction(menu, T("Maak nieuw model…", "Create model…"), () =>
            OpenModelBuilder(new ModelBuilderDocument(T("Nieuw model", "New model"), []), fromScene: true));
        AddMenuAction(menu, T("Importeer GLB…", "Import GLB…"), ImportModel);
        AddMenuAction(menu, T("Kies uit Assets…", "Choose from Assets…"), OpenSceneAssetLibrary);
    }

    private void OpenSceneAssetLibrary()
    {
        Show("assets");
        if (project?.Entries.Keys.Any(path => path.StartsWith("assets/", StringComparison.OrdinalIgnoreCase)
            && path.EndsWith(".glb", StringComparison.OrdinalIgnoreCase)) == true)
            AssetSource.SelectedIndex = 0;
    }

    private void EditSceneModelFromButton(object sender, RoutedEventArgs e)
    {
        if (SelectedModelAsset is { } asset) Try(() => EditProjectMesh(asset, fromScene: current == "scene"));
    }

    private void DeleteSceneObjectFromButton(object sender, RoutedEventArgs e)
    {
        if (current != "scene" || selected is not { } item) return;
        BrowserRows.Focus();
        Try(() => DeleteSceneObject(item));
    }

    private bool TrySceneShortcut(Key key, ModifierKeys modifiers, DependencyObject? source, bool repeat)
    {
        if (current != "scene" || source is TextBoxBase or PasswordBox or ComboBox
            || Keyboard.FocusedElement is TextBoxBase or PasswordBox or ComboBox) return false;
        if (key == Key.Delete && modifiers == ModifierKeys.None && selected is { } item)
        {
            if (!repeat) Try(() => DeleteSceneObject(item));
            return true;
        }
        if (modifiers == ModifierKeys.Control && key is Key.Z or Key.Y)
        {
            if (!repeat) Try(() => ChangeHistory(redoAction: key == Key.Y));
            return true;
        }
        return false;
    }

    private void PlaceModel(string asset, string label)
    {
        var item = new SceneItem(Guid.NewGuid().ToString("N"), label, asset, new Placement(0, 0, 0, 0, 1));
        if (current == "scene") BrowserQuery.Clear();
        RecordSceneChange(new SceneChange(item, scene.Count, null, item.Place));
        if (current != "scene") Show("scene");
        FitModels();
        Log(T($"Model geplaatst · {item.Name}", $"Model placed · {item.Name}"));
    }

    private void DuplicateSceneObject(SceneItem item)
    {
        int index = scene.IndexOf(item);
        if (index < 0) return;
        var copy = new SceneItem(Guid.NewGuid().ToString("N"), T($"{item.Name} · kopie", $"{item.Name} · copy"), item.Asset, item.Place);
        RecordSceneChange(new SceneChange(copy, index + 1, null, copy.Place));
        Log(T($"Object gedupliceerd · {item.Name}", $"Object duplicated · {item.Name}"));
    }

    private void DeleteSceneObject(SceneItem item)
    {
        int index = scene.IndexOf(item);
        if (index < 0) return;
        RecordSceneChange(new SceneChange(item, index, item.Place, null));
        Log(T($"Object verwijderd uit scène · {item.Name}", $"Object removed from scene · {item.Name}"));
    }

    private void ApplyTransform(SceneItem item, Placement next)
    {
        if (item.Place == next) return;
        RecordSceneChange(new SceneChange(item, -1, item.Place, next));
        Log(T($"Transform bijgewerkt · {item.Name}", $"Transform updated · {item.Name}"));
    }

    private void RecordSceneChange(SceneChange change)
    {
        ApplySceneChange(change, forward: true);
        undo.Push(change);
        redo.Clear();
        RefreshAfterSceneChange(change);
    }

    private void ChangeHistory(bool redoAction)
    {
        if (current is "scene" or "worlds" or "overview" or "assets" && AssistantUndo(redoAction,false)) return;
        if (current == "scripts" && !CodeEditor.IsReadOnly)
        {
            if (redoAction) CodeEditor.Redo(); else CodeEditor.Undo();
            return;
        }
        if (current != "scene") return;
        var source = redoAction ? redo : undo;
        if (!source.TryPeek(out var change)) return;
        ApplySceneChange(change, forward: redoAction);
        source.Pop();
        (redoAction ? undo : redo).Push(change);
        RefreshAfterSceneChange(change);
    }

    private void ApplySceneChange(SceneChange change, bool forward)
    {
        var before = forward ? change.Before : change.After;
        var after = forward ? change.After : change.Before;
        if (after is null) scene.Remove(change.Item);
        else
        {
            if (before is null) scene.Insert(change.Index, change.Item);
            change.Item.Place = after;
        }
        modified = true;
        selected = after is null ? null : change.Item;
    }

    private void RefreshAfterSceneChange(SceneChange change)
    {
        if (current == "scene")
        {
            if (change.Before is null || change.After is null) RefreshBrowser();
            DrawScene();
            SetSelection(selected);
        }
        else if (current == "overview") RefreshProjectOverview();
    }
}
