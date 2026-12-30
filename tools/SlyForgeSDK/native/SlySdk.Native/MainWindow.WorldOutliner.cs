using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using GlyphPath = System.Windows.Shapes.Path;

namespace SlySdk.Native;

internal partial class WorldOutliner : Window
{
    internal WorldOutliner() => InitializeComponent();
}

public partial class MainWindow
{
    // Native IDs are exact placements and must not survive the current scene epoch.
    private WorldOutliner? worldOutliner;
    private LiveSceneSnapshot? outlinerSnapshot;
    private LiveSceneSelection? outlinerSelection;
    private bool syncingOutliner;
    private string? outlinerLanguage;

    private void OpenWorldOutliner()
    {
        if (nativeWorldSession is not { Ready: true } session) return;
        if (current != "worlds") Show("worlds");
        if (!LiveWorldVisible) ShowNativeWorldTab();
        if (worldOutliner is null)
        {
            var pane = worldOutliner = new WorldOutliner { Owner = this, FontSize = FontSize };
            pane.Height = Math.Min(pane.Height, Math.Max(pane.MinHeight, SystemParameters.WorkArea.Height - 28));
            // Leave the centre of the live viewport free for placement and gizmo drags.
            pane.ContentRendered += (_, _) =>
            {
                if (pane.Left > Left + 16) pane.Left = Math.Max(SystemParameters.VirtualScreenLeft, Left + 16);
            };
            pane.Closed += (_, _) =>
            {
                worldOutliner = null;
                outlinerSnapshot = null;
                outlinerSelection = null;
                outlinerLanguage = null;
            };
            void ResetFilters()
            {
                syncingOutliner = true;
                try
                {
                    pane.Query.Clear();
                    pane.Kind.SelectedIndex = 0;
                    pane.Editable.IsChecked = false;
                }
                finally { syncingOutliner = false; }
                FilterOutliner();
            }
            pane.Reset.Click += (_, _) =>
            {
                ResetFilters();
                pane.Query.Focus();
            };
            pane.Reveal.Click += (_, _) =>
            {
                ResetFilters();
                pane.Results.Focus();
            };
            pane.Query.TextChanged += (_, _) => FilterOutliner();
            pane.Kind.SelectionChanged += (_, _) => FilterOutliner();
            pane.Editable.Checked += (_, _) => FilterOutliner();
            pane.Editable.Unchecked += (_, _) => FilterOutliner();
            pane.Results.SizeChanged += (_, _) =>
            {
                if (pane.Results.SelectedItem is { } currentRow) pane.Results.ScrollIntoView(currentRow);
            };
            pane.Results.SelectionChanged += (_, _) =>
            {
                if (!syncingOutliner) OutlinerAction("select");
                EnableOutlinerActions(pane);
            };
            pane.Results.PreviewMouseLeftButtonDown += (_, args) =>
            {
                if (args.OriginalSource is not DependencyObject source ||
                    ItemsControl.ContainerFromElement(pane.Results, source) is not ListBoxItem { DataContext: LiveSceneObject row }) return;
                if (Keyboard.Modifiers == ModifierKeys.Control)
                {
                    OutlinerAction("toggle", row);
                    args.Handled = true;
                }
                else if (args.ClickCount == 2)
                {
                    OutlinerAction("frame", row);
                    args.Handled = true;
                }
            };
            pane.Results.PreviewMouseRightButtonDown += (_, args) =>
            {
                if (args.OriginalSource is not DependencyObject source ||
                    ItemsControl.ContainerFromElement(pane.Results, source) is not ListBoxItem { DataContext: LiveSceneObject row } target ||
                    outlinerSnapshot is not { } graph) return;
                // The native command selects a new target or acts on the current group if already selected.
                var menu = new ContextMenu { PlacementTarget = target };
                void CommandItem(string nl, string en, string action, string glyph)
                {
                    AddExplorerAction(menu, T(nl, en), glyph, () =>
                    {
                        if (ReferenceEquals(graph, outlinerSnapshot)) OutlinerAction(action, row);
                    });
                }
                CommandItem("Toon in 3D", "Frame in 3D", "frame", "FrameIcon");
                CommandItem("Selecteer dit type", "Select all of this type", "same-type", "ObjectsIcon");
                CommandItem("Verberg", "Hide", "hide", "ViewportIcon");
                CommandItem("Isoleer", "Isolate", "isolate", "ViewportIcon");
                menu.Items.Add(new Separator());
                CommandItem("Kopieer", "Copy", "copy", "DocumentIcon");
                CommandItem("Dupliceer", "Duplicate", "duplicate", "CopyIcon");
                CommandItem("Verwijder", "Delete", "delete", "ObjectsIcon");
                menu.IsOpen = true;
                args.Handled = true;
            };
            pane.PreviewKeyDown += (_, e) =>
            {
                if (e.Key == Key.Escape) pane.Close();
                else if (e.Key == Key.F && Keyboard.Modifiers == ModifierKeys.Control)
                {
                    pane.Query.Focus();
                    pane.Query.SelectAll();
                }
                else if (pane.Query.IsKeyboardFocused && e.Key is Key.Down or Key.Enter && pane.Results.HasItems)
                {
                    if (pane.Results.SelectedIndex < 0) pane.Results.SelectedIndex = 0;
                    pane.Results.ScrollIntoView(pane.Results.SelectedItem);
                    pane.Results.UpdateLayout();
                    (pane.Results.ItemContainerGenerator.ContainerFromIndex(pane.Results.SelectedIndex) as ListBoxItem)?.Focus();
                    if (e.Key == Key.Enter) OutlinerAction("frame");
                }
                else if (pane.Results.IsKeyboardFocusWithin && e.Key is Key.Enter or Key.F && Keyboard.Modifiers == ModifierKeys.None)
                    OutlinerAction("frame");
                else if (pane.Results.IsKeyboardFocusWithin && e.Key is Key.Q or Key.W or Key.E or Key.R && Keyboard.Modifiers == ModifierKeys.None)
                {
                    if (!e.IsRepeat) OutlinerAction(e.Key switch { Key.W => "move", Key.E => "rotate", Key.R => "scale", _ => "pick" });
                }
                else if (pane.Results.IsKeyboardFocusWithin && e.Key == Key.Delete && Keyboard.Modifiers == ModifierKeys.None)
                {
                    if (!e.IsRepeat) OutlinerAction("delete");
                }
                else if (pane.Results.IsKeyboardFocusWithin && e.Key is Key.Z or Key.Y && Keyboard.Modifiers == ModifierKeys.Control)
                {
                    if (!e.IsRepeat) TryNativeHistory(e.Key == Key.Z ? "undo" : "redo");
                }
                else if (pane.Results.IsKeyboardFocusWithin && e.Key == Key.D && Keyboard.Modifiers == ModifierKeys.Control)
                {
                    if (!e.IsRepeat) OutlinerAction("duplicate");
                }
                else return;
                e.Handled = true;
            };
            RefreshWorldOutliner(session);
            pane.Show();
        }
        else worldOutliner.Activate();
        worldOutliner.Query.Focus();
        worldOutliner.Query.SelectAll();
    }

    private void RefreshWorldOutliner(NativeWorldSession session)
    {
        if (worldOutliner is not { } pane || session != nativeWorldSession) return;
        var state = session.Scene;
        var snapshot = state.Snapshot;
        var selection = state.Selection?.Epoch == snapshot?.Epoch ? state.Selection : null;
        bool languageChanged = outlinerLanguage != settings.Language;
        if (languageChanged)
        {
            outlinerLanguage = settings.Language;
            pane.Title = T("Levelobjecten", "Level inventory");
            pane.Level.Text = $"{session.World.Code}  ·  {GameLabel(session.Game)}";
            pane.Placeholder.Text = T("Naam, groep, klasse, OID of #nummer", "Name, group, class, OID or #number");
            pane.Editable.Content = T("Bewerkbare modellen", "Editable models");
            pane.Editable.ToolTip = T("Toon alleen modellen die de 3D-editor kan vervangen.", "Show only models the level editor can replace.");
            pane.Empty.Text = T("Geen resultaten. Wis de filters.", "No results. Clear the filters.");
            pane.Reset.ToolTip = T("Wis alle filters", "Clear all filters");
            pane.Reveal.ToolTip = T("Wis filters en toon de actieve selectie", "Clear filters and reveal the selection");
            AutomationProperties.SetName(pane.Reveal, (string)pane.Reveal.ToolTip);
            pane.Hint.Text = T("Dubbelklik om te centreren. Ctrl+klik voor meer objecten. Sleep een as in 3D. Vlieg met rechtermuisknop + WASD.",
                               "Double-click to frame. Ctrl+click for multiple objects. Drag an axis in 3D. Fly with right mouse + WASD.");
            AutomationProperties.SetName(pane.Query, pane.Placeholder.Text);
            AutomationProperties.SetName(pane.Reset, (string)pane.Reset.ToolTip);
            AutomationProperties.SetName(pane.Kind, T("Objecttype", "Object type"));
            AutomationProperties.SetName(pane.Results, pane.Title);
            pane.Placement.Children.Clear();
            pane.Modes.Children.Clear();
            pane.Actions.Children.Clear();
            Add("world-create", "AddIcon", T("Plaats object", "Place object"),
                T("Open het plaatsingspaneel in 3D", "Open the placement panel in 3D"), pane.Placement);
            Add("world-prefabs", "ObjectsIcon", "Prefabs",
                T("Bewaar en plaats groepen in dit level", "Save and place groups in this level"), pane.Placement);
            Add("place-copy", "PasteIcon", T("Kopie bij camera", "Copy at camera"),
                T("Plaats een kopie vóór de camera", "Place a copy in front of the camera"), pane.Placement);
            Add("pick", "SelectIcon", T("Kies", "Select"), "Q", pane.Modes);
            Add("move", "MoveIcon", T("Verplaats", "Move"), "W", pane.Modes);
            Add("rotate", "RotateIcon", T("Draai", "Rotate"), "E", pane.Modes);
            Add("scale", "ScaleIcon", T("Schaal", "Scale"), "R", pane.Modes);
            Add("frame", "FrameIcon", T("Centreren", "Frame"), "F");
            Add("isolate", "ViewportIcon", T("Isoleren", "Isolate"));
            Add("show-all", "ObjectsIcon", T("Toon alles", "Show all"));
            Add("duplicate", "CopyIcon", T("Dupliceren", "Duplicate"), "Ctrl+D");
            Add("edit-model", "MeshIcon", T("Open in Assets", "Open in Assets"));
        }
        foreach (var button in pane.Modes.Children.OfType<Button>().Concat(pane.Placement.Children.OfType<Button>()))
        {
            var tool = button.Tag is "pick" ? "select" : (string)button.Tag;
            var active = tool == session.Tool || tool == session.Panel;
            if (active != (button.ReadLocalValue(Control.BackgroundProperty) != DependencyProperty.UnsetValue))
                SetToolbarActive(button, active);
        }
        if (languageChanged || !ReferenceEquals(snapshot, outlinerSnapshot))
        {
            var priorKind = pane.Kind.SelectedIndex > 0 ? pane.Kind.SelectedItem as string : null;
            // A language update renames categories without changing native placement IDs.
            if (priorKind is not null && snapshot != null && outlinerSnapshot?.Epoch == snapshot.Epoch &&
                outlinerSnapshot.VisibleObjects.FirstOrDefault(row => row.Category == priorKind) is { } representative &&
                session.Scene.Objects.TryGetValue(representative.Id, out var translated))
                priorKind = translated.Category;
            outlinerSnapshot = snapshot;
            outlinerSelection = selection;
            syncingOutliner = true;
            try
            {
                var kinds = (snapshot?.VisibleObjects ?? []).Select(row => row.Category).Distinct().Order().ToList();
                kinds.Insert(0, T("Alle types", "All types"));
                pane.Kind.ItemsSource = kinds;
                pane.Kind.SelectedIndex = priorKind is null ? 0 : Math.Max(0, kinds.IndexOf(priorKind));
            }
            finally { syncingOutliner = false; }
            FilterOutliner();
        }
        else if (!ReferenceEquals(selection, outlinerSelection))
        {
            outlinerSelection = selection;
            SelectOutlinerRow(pane);
        }

        void Add(string action, string glyph, string title, string? gesture = null, WrapPanel? group = null)
        {
            var content = new StackPanel { Orientation = Orientation.Horizontal };
            content.Children.Add(new GlyphPath { Style = (Style)FindResource("Glyph"), Data = (Geometry)FindResource(glyph),
                Height = 14, Width = 14, Margin = new Thickness(0,0,6,0) });
            content.Children.Add(new TextBlock { Text = title });
            var button = new Button { Content = content, Tag = action, ToolTip = gesture is null ? title : $"{title} · {gesture}",
                Margin = new Thickness(0,0,5,4), Padding = new Thickness(7,3,7,3) };
            if (action == "world-create") button.Style = (Style)FindResource("Primary");
            AutomationProperties.SetName(button, title);
            button.Click += (_, _) => OutlinerAction(action);
            (group ?? pane.Actions).Children.Add(button);
        }
    }

    private void FilterOutliner()
    {
        if (syncingOutliner || worldOutliner is not { } pane) return;
        var terms = pane.Query.Text.Split(' ', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);
        pane.Placeholder.Visibility = pane.Query.Text.Length == 0 ? Visibility.Visible : Visibility.Collapsed;
        var kind = pane.Kind.SelectedIndex > 0 ? pane.Kind.SelectedItem as string : null;
        bool editable = pane.Editable.IsChecked == true;
        var rows = outlinerSnapshot?.VisibleObjects ?? [];
        syncingOutliner = true;
        try
        {
            pane.Results.ItemsSource = rows.Where(row => (!editable || row.MeshEditable) &&
                (kind is null || kind == row.Category) && row.Matches(terms)).ToArray();
        }
        finally { syncingOutliner = false; }
        pane.Empty.Visibility = pane.Results.HasItems ? Visibility.Collapsed : Visibility.Visible;
        SelectOutlinerRow(pane);
    }

    private void SelectOutlinerRow(WorldOutliner pane)
    {
        syncingOutliner = true;
        try
        {
            var total = outlinerSnapshot?.VisibleObjects.Length ?? 0;
            int selected = outlinerSelection?.Ids.Length ?? 0;
            pane.Count.Text = T($"{pane.Results.Items.Count:N0} van {total:N0}  ·  {selected:N0} geselecteerd",
                                $"{pane.Results.Items.Count:N0} of {total:N0}  ·  {selected:N0} selected");
            pane.Results.SelectedItem = outlinerSelection is { Primary: > 0 } current
                ? pane.Results.Items.OfType<LiveSceneObject>().FirstOrDefault(row => row.Id == current.Primary) : null;
            pane.Reveal.Visibility = selected > 0 && pane.Results.SelectedItem is null ? Visibility.Visible : Visibility.Collapsed;
            if (pane.Results.SelectedItem is { } item) pane.Results.ScrollIntoView(item);
            else if (pane.Results.HasItems) pane.Results.ScrollIntoView(pane.Results.Items[0]);
            EnableOutlinerActions(pane);
        }
        finally { syncingOutliner = false; }
    }

    private static void EnableOutlinerActions(WorldOutliner pane)
    {
        var row = pane.Results.SelectedItem as LiveSceneObject;
        foreach (var button in pane.Actions.Children.OfType<Button>().Concat(pane.Placement.Children.OfType<Button>()))
            button.IsEnabled = button.Tag is "show-all" or "world-create" or "world-prefabs" || row != null && (button.Tag is not "edit-model" || row.MeshEditable);
    }

    private void OutlinerAction(string action, LiveSceneObject? row = null)
    {
        if (nativeWorldSession is not { } session || worldOutliner is not { } pane ||
            outlinerSnapshot is null || !ReferenceEquals(outlinerSnapshot, session.Scene.Snapshot)) return;
        if (action is "world-create" or "world-prefabs" or "pick" or "move" or "rotate" or "scale")
        {
            if (current != "worlds") Show("worlds");
            if (!LiveWorldVisible) ShowNativeWorldTab();
            RunNativeWorldTool(session, action == "pick" ? "select" : action);
            return;
        }
        row ??= pane.Results.SelectedItem as LiveSceneObject;
        if (row is null && action != "show-all") return;
        if (action == "place-copy" && row is not null)
        {
            if (current != "worlds") Show("worlds");
            if (!LiveWorldVisible) ShowNativeWorldTab();
            session.Commands = PlaceOutlinerCopy(session, session.Commands, outlinerSnapshot, row.Id);
            return;
        }
        QueueSceneCommand(session, row?.Id ?? 0, action);
    }

    private async Task PlaceOutlinerCopy(NativeWorldSession session, Task previous, LiveSceneSnapshot snapshot, int id)
    {
        // Scene commands address exact placements. The viewport consumes paste separately.
        try
        {
            await previous;
            var file = session.Link("scene-command.txt");
            await WaitForNativeWorld(session, () => !File.Exists(file), TimeSpan.FromSeconds(15));
            if (nativeWorldSession != session || !ReferenceEquals(snapshot, session.Scene.Snapshot)) return;
            WriteSceneCommandFile(session, "scene-command.txt", FormattableString.Invariant($"{snapshot.Epoch}\n{id}\ncopy"));
            await WaitForNativeWorld(session, () => !File.Exists(file), TimeSpan.FromSeconds(15));
            if (nativeWorldSession != session || !ReferenceEquals(snapshot, session.Scene.Snapshot)) return;
            await SendNativeWorldCommand(session, Task.CompletedTask, "paste");
            await SendNativeWorldCommand(session, Task.CompletedTask, "move");
        }
        catch (OperationCanceledException) { }
        catch (Exception issue) { Log(issue.Message, true); }
    }
}
