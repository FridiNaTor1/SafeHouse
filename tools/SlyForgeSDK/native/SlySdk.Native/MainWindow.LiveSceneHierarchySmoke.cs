using System.Globalization;
using System.IO;
using System.Windows.Controls;
using System.Windows.Input;

namespace SlySdk.Native;

public partial class MainWindow
{
    private static void PressInventoryButton(WrapPanel group, string action)
    {
        var button = group.Children.OfType<Button>().Single(item => Equals(item.Tag, action));
        if (!button.IsEnabled) throw new InvalidOperationException($"Inventory action disabled: {action}.");
        button.RaiseEvent(new System.Windows.RoutedEventArgs(Button.ClickEvent));
    }

    private async Task SmokeLevelPlacement(string output, NativeWorldSession session)
    {
        OpenWorldOutliner();
        var pane = worldOutliner ?? throw new InvalidOperationException("The level inventory did not open.");
        try
        {
            foreach (var action in new[] { "duplicate", "place-copy" })
            {
                var snapshot = session.Scene.Snapshot!;
                var shared = snapshot.VisibleObjects.First(item => item.Instance >= 0);
                pane.Query.Text = $"#{shared.Id}";
                pane.Results.SelectedIndex = 0;
                await WaitForNativeWorld(session, () => session.Scene.Selection?.Primary == shared.Id, TimeSpan.FromSeconds(15));
                pane.Reset.RaiseEvent(new System.Windows.RoutedEventArgs(Button.ClickEvent));
                PressInventoryButton(action == "duplicate" ? pane.Actions : pane.Placement, action);
                await WaitForNativeWorld(session, () => session.Dirty && session.Scene.Snapshot!.Objects.Length > snapshot.Objects.Length,
                    TimeSpan.FromSeconds(20));
                int added = session.Scene.Snapshot!.Objects.Length - snapshot.Objects.Length;
                if (action == "place-copy")
                    await WaitForNativeWorld(session, () => session.Tool == "move", TimeSpan.FromSeconds(10));
                if (!TryNativeHistory("undo")) throw new InvalidOperationException("The active level rejected undo.");
                await WaitForNativeWorld(session, () => session.Scene.Snapshot!.Objects.Length == snapshot.Objects.Length, TimeSpan.FromSeconds(20));
                File.AppendAllText(Path.Combine(output, "placement-pass.txt"),
                    $"{session.Game.Region} · {action} · {added} objects added · {snapshot.Objects.Length} restored after undo{Environment.NewLine}");
            }
        }
        finally { pane.Close(); }
    }

    private async Task SmokeLiveSceneHierarchy(string output, NativeWorldSession session)
    {
        if (CompactLevel) LevelHeaderPanels.RaiseEvent(new System.Windows.RoutedEventArgs(Button.ClickEvent));
        await WaitForNativeWorld(session, () => session.Scene.Snapshot is { Objects.Length: > 0 }
            && session.Scene.AcknowledgedEpoch > 0, TimeSpan.FromSeconds(15));
        var state = session.Scene;
        var snapshot = state.Snapshot!;
        if (state.Tree is not { IsExpanded: true } tree || tree.Items[0] is not TextBox search
            || ItemsControl.ItemsControlFromItemContainer(tree) != activeLevelBranch)
            throw new InvalidOperationException("The live scene hierarchy is missing under the level in Project Explorer.");

        // Resolve both actual placements by the live hierarchy IDs, even when their native OIDs are identical.
        if (snapshot.Objects.Where((row,index) => row.Id != index + 1).Any() ||
            snapshot.VisibleObjects.Any(row => row.ActorTemplate ||
                (row.Parent > 0 && snapshot.Objects[row.Parent - 1].ActorTemplate)))
            throw new InvalidOperationException("Scene row ordinals or placement parents are invalid.");
        var shared = snapshot.VisibleObjects.Where(item => item.Instance >= 0)
            .GroupBy(item => item.Oid)
            .First(group => group.Select(item => item.Instance).Distinct().Count() >= 2)
            .DistinctBy(item => item.Instance).Take(2).ToArray();
        search.Text = "#" + shared[0].Id.ToString(CultureInfo.InvariantCulture);
        if (!state.SearchOrder.SequenceEqual(new[] {shared[0].Id}) || !MoveSceneTreeSelection(session, -1, Key.Enter))
            throw new InvalidOperationException("The selected search result does not resolve to exactly one placement.");
        await WaitForNativeWorld(session, () => state.Selection?.Primary == shared[0].Id, TimeSpan.FromSeconds(15));
        search.Text = shared[0].Oid.ToString(CultureInfo.InvariantCulture);
        int start = state.SearchOrder.IndexOf(shared[0].Id);
        if (start < 0 || state.SearchOrder.Count < 2)
            throw new InvalidOperationException("The two placements are not reachable from search.");
        bool forward = start + 1 < state.SearchOrder.Count;
        int target = state.SearchOrder[start + (forward ? 1 : -1)];
        if (!MoveSceneTreeSelection(session, shared[0].Id, forward ? Key.NumPad2 : Key.NumPad8))
            throw new InvalidOperationException("Keypad navigation failed.");
        await WaitForNativeWorld(session, () => state.Selection?.Primary == target, TimeSpan.FromSeconds(15));
        if (!MoveSceneTreeSelection(session, target, forward ? Key.Up : Key.Down))
            throw new InvalidOperationException("Arrow navigation failed.");
        await WaitForNativeWorld(session, () => state.Selection?.Primary == shared[0].Id, TimeSpan.FromSeconds(15));
        var first = RevealLiveSceneRow(state, shared[0].Id)
            ?? throw new InvalidOperationException("Searching the live hierarchy by OID could not reveal the first instance.");
        first.IsSelected = true;
        await WaitForNativeWorld(session, () => state.Selection?.Primary == shared[0].Id, TimeSpan.FromSeconds(15));
        var second = RevealLiveSceneRow(state, shared[1].Id)
            ?? throw new InvalidOperationException("Searching the live hierarchy by OID could not reveal the second instance.");
        second.IsSelected = true;
        await WaitForNativeWorld(session, () => state.Selection?.Primary == shared[1].Id, TimeSpan.FromSeconds(15));
        if (first.IsSelected || !second.IsSelected)
            throw new InvalidOperationException("The SDK did not distinguish two placements of the same original object.");

        search.Clear();
        if (!WorldOutlinerButton.IsVisible || !WorldSelectionStrip.IsVisible)
            throw new InvalidOperationException("The level toolbar did not expose live scene controls.");
        WorldOutlinerButton.RaiseEvent(new System.Windows.RoutedEventArgs(Button.ClickEvent));
        var pane = worldOutliner ?? throw new InvalidOperationException("The outliner did not open.");
        try
        {
            await System.Windows.Threading.Dispatcher.Yield(System.Windows.Threading.DispatcherPriority.ApplicationIdle);
            if (pane.Results.Items.Count != snapshot.VisibleObjects.Length || pane.Results.SelectedItem is not LiveSceneObject row || row.Id != shared[1].Id)
                throw new InvalidOperationException("The outliner lost the native scene or active instance.");
            pane.Query.Text = "antenna particle";
            if (!pane.Results.HasItems || pane.Results.Items.OfType<LiveSceneObject>().Any(record => record.Cls != "PE"))
                throw new InvalidOperationException("The level inventory cannot find effects by group and friendly type.");
            pane.Query.Text = $"#{shared[0].Id}";
            if (pane.Results.Items.Count != 1 || pane.Results.SelectedItem is not null)
                throw new InvalidOperationException("Filtering should neither retain a hidden row nor change the scene.");
            pane.Reveal.RaiseEvent(new System.Windows.RoutedEventArgs(Button.ClickEvent));
            if (pane.Results.SelectedItem is not LiveSceneObject revealed || revealed.Id != shared[1].Id)
                throw new InvalidOperationException("The selected object could not be revealed from filtered results.");
            pane.Query.Text = $"#{shared[0].Id}";
            pane.Results.SelectedIndex = 0;
            await WaitForNativeWorld(session, () => state.Selection?.Primary == shared[0].Id, TimeSpan.FromSeconds(15));
            pane.Reset.RaiseEvent(new System.Windows.RoutedEventArgs(Button.ClickEvent));
            pane.Editable.IsChecked = true;
            if (pane.Results.Items.Count != snapshot.VisibleObjects.Count(item => item.MeshEditable))
                throw new InvalidOperationException("The editable model filter lost native capability flags.");
            pane.Reset.RaiseEvent(new System.Windows.RoutedEventArgs(Button.ClickEvent));
            if (pane.Results.Items.Count != snapshot.VisibleObjects.Length || state.Selection?.Primary != shared[0].Id || session.Dirty)
                throw new InvalidOperationException("Clearing filters changed the native selection or level.");
            pane.Kind.SelectedItem = shared[0].Category;
            if (pane.Results.Items.Count != snapshot.VisibleObjects.Count(item => item.Category == shared[0].Category) ||
                pane.Results.SelectedItem is not LiveSceneObject { Id: var exact } || exact != shared[0].Id)
                throw new InvalidOperationException("Type filter lost the selected instance.");
            pane.Query.Text = shared[0].Oid.ToString(CultureInfo.InvariantCulture);
            if (session.Game.Region == "USA")
            {
                Run("language-nl");
                await WaitForNativeWorld(session, () => outlinerLanguage == "nl" &&
                    session.Scene.Snapshot!.VisibleObjects.Any(r => r.Category == "Deeltjeseffecten"), TimeSpan.FromSeconds(15));
                if (pane.Kind.SelectedIndex < 1 || pane.Results.SelectedItem is not LiveSceneObject translated || translated.Id != exact)
                    throw new InvalidOperationException("Switching language lost the selected category or instance.");
            }
            pane.Width = pane.MinWidth;
            pane.Height = pane.MinHeight;
            pane.FontSize = 16;
            await System.Windows.Threading.Dispatcher.Yield(System.Windows.Threading.DispatcherPriority.ApplicationIdle);
            if (pane.Results.ItemContainerGenerator.ContainerFromItem(pane.Results.SelectedItem) is not ListBoxItem visible ||
                visible.ActualWidth <= 0 || visible.ActualWidth > pane.Results.ActualWidth ||
                pane.Results.ActualHeight < 105 || pane.Kind.ActualWidth < 55 ||
                pane.Actions.Children.OfType<Button>().Any(item => item.ActualWidth <= 0))
                throw new InvalidOperationException("The compact outliner controls are clipped.");
            var image = new System.Windows.Media.Imaging.RenderTargetBitmap((int)pane.ActualWidth, (int)pane.ActualHeight,
                96, 96, System.Windows.Media.PixelFormats.Pbgra32);
            image.Render(pane);
            var encoder = new System.Windows.Media.Imaging.PngBitmapEncoder();
            encoder.Frames.Add(System.Windows.Media.Imaging.BitmapFrame.Create(image));
            using var png = File.Create(Path.Combine(output, $"outliner-{session.Game.Region}.png"));
            encoder.Save(png);
            if (session.Game.Region == "USA")
            {
                Run("language-en");
                await WaitForNativeWorld(session, () => outlinerLanguage == "en" &&
                    session.Scene.Snapshot!.VisibleObjects.Any(r => r.Category == "Particle effects"), TimeSpan.FromSeconds(15));
            }
            foreach (var mode in new[] { "move", "rotate", "scale", "pick" })
            {
                PressInventoryButton(pane.Modes, mode);
                await WaitForNativeWorld(session, () => session.Tool == (mode == "pick" ? "select" : mode), TimeSpan.FromSeconds(10));
            }
            PressInventoryButton(pane.Placement, "world-create");
            await WaitForNativeWorld(session, () => session.Panel == "world-create", TimeSpan.FromSeconds(10));
            if (OutputWorkspace.IsVisible || Shell.RowDefinitions[4].ActualHeight != 0 || !WorldOutput.IsVisible)
                throw new InvalidOperationException("The level loaded without the compact console.");
            WorldOutput.RaiseEvent(new System.Windows.RoutedEventArgs(Button.ClickEvent));
            UpdateLayout();
            if (!OutputWorkspace.IsVisible || Shell.RowDefinitions[4].ActualHeight < 72)
                throw new InvalidOperationException("The editor could not expand the console.");
            Run("focus-editor");
            await WaitForNativeWorld(session, () => ReadNativeIndicator(session.Link("canvas.txt")) == "full", TimeSpan.FromSeconds(10));
            var water = WorldEditorTools.Children.OfType<Button>().Single(item => Equals(item.Tag, "world-water"));
            water.RaiseEvent(new System.Windows.RoutedEventArgs(Button.ClickEvent));
            await session.Commands.WaitAsync(TimeSpan.FromSeconds(15));
            await WaitForNativeWorld(session, () => !File.Exists(session.Link("action.txt")), TimeSpan.FromSeconds(15));
            if (restoreWorkspaceLayout is null || OutputWorkspace.IsVisible || WorldOutput.IsVisible)
                throw new InvalidOperationException("Opening the water panel exited focus mode.");
            Run("focus-editor");
            await WaitForNativeWorld(session, () => session.Panel == "world-water", TimeSpan.FromSeconds(10));
            UpdateLayout();
            if (!OutputWorkspace.IsVisible || !WorldOutput.IsVisible)
                throw new InvalidOperationException("Leaving focus mode lost the expanded console.");
            WorldOutput.RaiseEvent(new System.Windows.RoutedEventArgs(Button.ClickEvent));
            UpdateLayout();
            if (OutputWorkspace.IsVisible || Shell.RowDefinitions[4].ActualHeight != 0)
                throw new InvalidOperationException("The editor could not collapse the console.");
        }
        finally { pane.Close(); }
        if (worldOutliner is not null) throw new InvalidOperationException("The outliner did not detach from the level.");
        var specific = snapshot.VisibleObjects.Where(item => item.Oid > 0)
            .GroupBy(item => item.Oid).Where(group => group.Count() == 1)
            .Select(group => group.Single()).First(item => item.Instance < 0 && item.Parent == 0);
        int targetOid = specific.Oid;
        session.Commands = SendNativeWorldCommand(session, session.Commands, FormattableString.Invariant($"focus:{targetOid}"));
        await WaitForNativeWorld(session, () => state.Selection?.Primary == specific.Id
            && state.Rows.TryGetValue(specific.Id, out var item) && item.IsSelected, TimeSpan.FromSeconds(15));
        if (state.Rows[specific.Id].ContextMenu?.Items.OfType<MenuItem>().All(item =>
            !Equals(item.Header, "Frame in 3D")) != false)
            throw new InvalidOperationException("The exact live object has no contextual 3D action.");

        File.AppendAllText(Path.Combine(output, "live-scene-hierarchy-pass.txt"),
            $"{session.Game.Region} · {snapshot.Objects.Length} real objects · shared OID {shared[0].Oid}: instances {shared[0].Instance}, {shared[1].Instance} · bidirectional exact selection{Environment.NewLine}");
    }
}
