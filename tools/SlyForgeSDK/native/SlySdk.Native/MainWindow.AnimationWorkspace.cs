using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    private double[] rigWorkspaceKeyTimes = [];

    private void RefreshAnimationWorkspaceLayout()
    {
        var editing = InAnimationWorkspace;
        if (current == "assets" && rigPreview is not null)
        {
            AssetInspector.Visibility = editing ? Visibility.Collapsed : Visibility.Visible;
            UpdateSurfaceToolsForAnimation(editing || rigAnimationClip is not null);
        }
        RigTimelineHeading.Visibility = editing ? Visibility.Visible : Visibility.Collapsed;
        ArrangeRigTimelineTools();
        RigJoints.MaxHeight = editing ? Math.Clamp(ActualHeight - 560, 92, 220) : 118;
        RigClipChoices.Width = editing ? 218 : 140;
        RigSpeed.Visibility = RigEnd.Visibility = editing ? Visibility.Visible : Visibility.Collapsed;
        if (editing && RigJoints.SelectedItem is null) SelectFirstAnimatedJoint();
        UpdateRigStrip();
        if (current == "assets" && AssetTiles.SelectedItem is BrowserItem model && rigPreview is not null)
            WorkspaceTitle.Text = !editing ? $"Preview · {model.Label}"
                : rigAnimationSource is null ? T($"Skelet · {model.Label}", $"Skeleton · {model.Label}")
                : T($"Animatie · {model.Label}", $"Animation · {model.Label}");
        RefreshRigLibrary();
        RefreshAnimationWorkspaceLabels();
    }

    private void SelectFirstAnimatedJoint()
    {
        if (rigAnimationClip is not { } clip || rigPreview is null) return;
        var joints = rigPreview.Joints.ToDictionary(j => j.Node);
        // Prefer an animated joint on the visible mesh over a detached rig control.
        var track = clip.Channels.Where(c => joints.ContainsKey(c.Node))
            .OrderByDescending(c => rigPreview.DeformerChain?.Contains(c.Node) != false)
            .ThenByDescending(c => c.Path == GltfAnimation.ChannelPath.Rotation)
            .ThenByDescending(c => c.Times.Length).FirstOrDefault();
        if (track is null) return;
        RigJoints.SelectedItem = joints[track.Node];
        RigJoints.ScrollIntoView(RigJoints.SelectedItem);
    }

    private void ResizeRigTimeline(object sender, SizeChangedEventArgs e)
    {
        if (e.WidthChanged) ArrangeRigTimelineTools();
    }

    private void ArrangeRigTimelineTools()
    {
        var stacked = InAnimationWorkspace || RigTimeline.ActualWidth < 495;
        var dock = stacked ? Dock.Top : Dock.Left;
        if (DockPanel.GetDock(RigTimelineTools) != dock) DockPanel.SetDock(RigTimelineTools, dock);
        var margin = stacked ? new Thickness(0, 0, 0, 4) : new Thickness(0);
        if (RigTimelineTools.Margin != margin) RigTimelineTools.Margin = margin;
    }

    private void RefreshAnimationWorkspaceLabels()
    {
        UpdateRigMotionLabel();
        RigTimelineJoint.Text = RigJoints.SelectedItem is GltfRig.Joint joint
            ? T($"{joint.Label} · {rigWorkspaceKeyTimes.Length} sleuteltijden", $"{joint.Label} · {rigWorkspaceKeyTimes.Length} key times")
            : T("Selecteer een bot voor de sleutels", "Select a joint to see its keys");
        RigTimelineJoint.ToolTip = RigTimelineJoint.Text;
        RigPreviousKey.IsEnabled = RigNextKey.IsEnabled = rigWorkspaceKeyTimes.Length > 0;
        Label(RigPreviousKey, T("Vorige sleutel", "Previous key"),
            T("Spring naar de vorige sleuteltijd van dit bot.", "Jump to this joint’s previous key time."));
        Label(RigNextKey, T("Volgende sleutel", "Next key"),
            T("Spring naar de volgende sleuteltijd van dit bot.", "Jump to this joint’s next key time."));
        TestGameCharacterButton.Visibility = CanPlaySelectedGameCharacter ? Visibility.Visible : Visibility.Collapsed;
        TestGameCharacterButton.Content = IsJetpackProject ? T("Test Jetpack in de game", "Playtest Jetpack") : T("Test Sly in de game", "Test Sly in game");
        Label(TestGameCharacterButton, TestGameCharacterButton.Content.ToString()!,
            IsJetpackProject ? T("Start SafeHouse met dit Jetpack-project.", "Launch SafeHouse with this Jetpack project.")
                : T("Speel Sly in het originele level via SafeHouse.", "Play Sly in the original level through SafeHouse."));

        static void Label(FrameworkElement element, string title, string tip)
        {
            AutomationProperties.SetName(element, title);
            element.ToolTip = tip;
        }
    }

    private void PrevRigKey(object sender, RoutedEventArgs e) => StepRigKey(previous: true);
    private void NextRigKey(object sender, RoutedEventArgs e) => StepRigKey(previous: false);

    private void StepRigKey(bool previous)
    {
        if (rigAnimationClip is null || rigWorkspaceKeyTimes.Length == 0) return;
        PauseRigPlayback();
        const double tolerance = 0.00001;
        var time = RigScrub.Value;
        var keys = InAnimationWorkspace && rigKeyTrack is { } selected ? selected.Times : rigWorkspaceKeyTimes;
        var target = previous ? keys.LastOrDefault(key => key < time - tolerance, time)
            : keys.FirstOrDefault(key => key > time + tolerance, time);
        RigScrub.Value = target;
        if (rigKeyTrack is not { } track || !RigKeyFields.IsVisible) return;
        var index = Array.BinarySearch(track.Times, target);
        if (index >= 0) RigTranslationKeyChoices.SelectedIndex = index;
    }

    private void OpenAssetTileContextMenu(object sender, ContextMenuEventArgs e)
    {
        if (current == "textures")
        {
            SetTextureFileMenu(sender, e);
            return;
        }
        if (current != "assets" || sender is not ListBoxItem { DataContext: BrowserItem model } row)
        {
            e.Handled = true;
            return;
        }
        row.IsSelected = true;
        var menu = new ContextMenu();
        if (LinkedTile(model))
        {
            if (model.Vehicle is { Parts: not null } link && CurrentVehicleTile(link))
                AddMenuAction(menu, T("Open in modelbouwer…", "Open in Model Builder…"), () =>
                {
                    if (ReferenceEquals(AssetTiles.SelectedItem, model) && CurrentVehicleTile(link))
                        EditModelBuilderAsset(model.Value);
                });
            else AddMenuAction(menu, T("Model opnieuw laden", "Reload model"), RefreshLinkedVehicleAssets);
            row.ContextMenu = menu;
            return;
        }
        if (NativeCharacter(model))
            AddMenuAction(menu, T("Skelet en levelanimaties…", "Skeleton and level animations…"), () => Try(OpenSelectedRigWorkshop), guestCancellation == null);
        else if (WorkshopAsset(model))
            AddMenuAction(menu, T("Model- en animatiestudio…", "Model & Animation Studio…"), () => Try(OpenSelectedRigWorkshop), guestCancellation == null);
        if (rigPreview is not null)
        {
            AddMenuAction(menu, T("Open skeleteditor", "Open skeleton editor"), () => OpenRigWorkspace(animate: false));
            AddMenuAction(menu, T("Open animatie-editor", "Open animation editor"), () => OpenRigWorkspace(animate: true),
                rigAnimationSource is not null);
            AddMenuAction(menu, RigFlag.IsChecked == true ? T("Verberg skelet", "Hide skeleton") : T("Toon skelet", "Show skeleton"), () =>
            {
                RigFlag.IsChecked = RigFlag.IsChecked != true;
                ShowRigLines(this, new RoutedEventArgs());
            });
            AddMenuAction(menu, T("Exporteer model als GLB…", "Export model as GLB…"), ExportRigModel);
            AddMenuAction(menu, T("Gebruik als speelbaar Sly-model…", "Use as playable Sly model…"), () => OpenPlayerModel(model, fixedPose: ActiveRigPose?.Value == model.Value));
            if (CanPlaySelectedGameCharacter)
                AddMenuAction(menu, TestGameCharacterButton.Content.ToString()!, () => PlaySelectedGameCharacter(this, new RoutedEventArgs()));
            menu.Items.Add(new Separator());
        }
        AddWorldObjectModelMenu(menu, model);
        AddModelBuilderMenu(menu, model);
        AddVehicleAppearanceMenu(menu, model);
        if (IsPalObj(model))
            AddMenuAction(menu, T("Maak bewerkbare modelkopie", "Make editable model copy"), () => MakeEditablePalModelCopy(model));
        AddMenuAction(menu, T("Voeg toe aan scène", "Add to scene"), AddSelectedAsset, GalleryAdd.IsEnabled);
        AddMenuAction(menu, T("Importeer GLB in scène…", "Import GLB into scene…"), ImportModel);
        row.ContextMenu = menu;
    }

    private void OpenRigJointContextMenu(object sender, ContextMenuEventArgs e)
    {
        if (sender is not ListBoxItem { DataContext: GltfRig.Joint } row)
        {
            e.Handled = true;
            return;
        }
        row.IsSelected = true;
        var menu = new ContextMenu();
        AddMenuAction(menu, T("Bewerk rustpositie", "Edit bind position"), () =>
        {
            OpenRigWorkspace(animate: false);
            FocusRigField(RigX);
        });
        AddMenuAction(menu, T("Bewerk positiesleutel", "Edit position key"), () =>
        {
            OpenRigWorkspace(animate: true);
            FocusRigField(RigTranslationKeyChoices);
        }, rigAnimationSource is not null);
        AddMenuAction(menu, T("Vorige sleutel", "Previous key"), () => StepRigKey(previous: true), rigWorkspaceKeyTimes.Length > 0);
        AddMenuAction(menu, T("Volgende sleutel", "Next key"), () => StepRigKey(previous: false), rigWorkspaceKeyTimes.Length > 0);
        row.ContextMenu = menu;
    }

    private void OpenRigWorkspace(bool animate)
    {
        if (current != "assets" || rigPreview is null) return;
        if (!InAnimationWorkspace) ToggleEditorFocus();
        if (rigAnimationSource is not null)
            RigClipChoices.SelectedIndex = animate ? Math.Max(1, RigClipChoices.SelectedIndex) : 0;
        RigFlag.IsChecked = true;
        ShowRigLines(this, new RoutedEventArgs());
    }

    private void FocusRigField(FrameworkElement field) =>
        Dispatcher.InvokeAsync(() =>
        {
            if (!field.IsVisible || !field.IsEnabled) return;
            field.BringIntoView();
            field.Focus();
        }, DispatcherPriority.Loaded);
}
