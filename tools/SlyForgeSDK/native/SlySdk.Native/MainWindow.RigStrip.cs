using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;

namespace SlySdk.Native;

public partial class MainWindow
{
    private bool updatingStrip;
    private GltfAnimation.Clip? displayedStripClip;
    private GltfAnimation.Channel? draggedTrack;
    private int draggedIndex;
    private double dragStart;
    private double PlaybackRate => RigSpeed.SelectedIndex switch { 0 => .25, 1 => .5, 3 => 2, _ => 1 };

    private void ChangeRigSpeed(object sender, SelectionChangedEventArgs e)
    {
        if (rigAnimationTimer?.IsEnabled != true) return;
        rigPlaybackStart = RigScrub.Value;
        rigAnimationClock.Restart();
    }

    private void EndRigClip(object sender, RoutedEventArgs e)
    {
        PauseRigPlayback();
        RigScrub.Value = RigScrub.Maximum;
    }

    private void UpdateRigStrip()
    {
        RefreshJointMap();
        var clip = rigAnimationClip;
        RigTrackStrip.Visibility = InAnimationWorkspace && clip is not null ? Visibility.Visible : Visibility.Collapsed;
        RigSpeed.IsEnabled = RigEnd.IsEnabled = clip is not null;
        RigDuplicateClip.Visibility = InAnimationWorkspace && (rigAnimationSource == null || !NativeCharacter(rigAnimationSource))
            ? Visibility.Visible : Visibility.Collapsed;
        RigDuplicateCaption.Text = T("Kopieer clip", "Duplicate clip");
        RigDuplicateClip.IsEnabled = clip is not null && rigKeyTrack is not null;
        Label(RigDuplicateClip, T("Maak een bewerkbare kopie van deze clip in het projectmodel.", "Create an editable copy of this clip in the project model."));
        Label(RigSpeed, T("Afspeelsnelheid", "Playback speed"));
        Label(RigEnd, T("Naar het einde", "Jump to clip end"));
        if (clip is null) { displayedStripClip = null; RigStrip.Keys = []; return; }
        if (!InAnimationWorkspace) return;

        updatingStrip = true;
        try
        {
            if (clip != displayedStripClip)
            {
                displayedStripClip = clip;
                var nodes = clip.Channels.Select(c => c.Node).ToHashSet();
                RigAnimatedJoint.ItemsSource = rigPreview!.Joints.Where(j => nodes.Contains(j.Node)).ToArray();
            }
            RigAnimatedJoint.SelectedItem = RigJoints.SelectedItem;
            RigStripChannel.ItemsSource = RigTrackChoices.Items.OfType<RigTrackChoice>()
                .Select(x => x.Label.Split(" · ")[0]).ToArray();
            RigStripChannel.SelectedIndex = RigTrackChoices.SelectedIndex;
        }
        finally { updatingStrip = false; }

        bool edit = rigKeyTrack is { Times.Length: <= MaxEditableRigKeys } && RigTranslationKeyChoices.SelectedIndex >= 0;
        RigAddSample.IsEnabled = RigCopyKey.IsEnabled = edit && rigKeyTrack!.Times.Length < MaxEditableRigKeys;
        RigDeleteKey.IsEnabled = edit && rigKeyTrack!.Times.Length > 1;
        RigStripChannel.IsEnabled = RigStripChannel.HasItems;
        RigSnap.Content = T("Raster 30 fps", "Snap 30 fps");
        Label(RigSnap, T("Lijn verplaatste en nieuwe sleutels uit op 1/30 seconde.", "Snap moved or added keys to 1/30 second."));
        Label(RigAnimatedJoint, T("Botten met animatiesleutels", "Joints animated by this clip"));
        Label(RigStripChannel, T("Actief kanaal", "Active channel"));
        Label(RigAddSample, T("Huidige pose op afspeelkop invoegen · Insert", "Key current pose at playhead · Insert"));
        Label(RigCopyKey, T("Geselecteerde sleutel naar afspeelkop kopiëren", "Copy selected key to playhead"));
        Label(RigDeleteKey, T("Geselecteerde sleutel verwijderen · Delete", "Delete selected key · Delete"));
        Label(RigUndoKey, T("Laatste sleutelbewerking ongedaan maken · Ctrl+Z", "Undo last key edit · Ctrl+Z"));
        Label(RigRedoKey, T("Sleutelbewerking herhalen · Ctrl+Y", "Redo key edit · Ctrl+Y"));
        Label(RigStrip, T("Tijdlijn · Spatie om af te spelen, pijlen om te navigeren.", "Timeline · Space to play, arrow keys to navigate."));
        RigStrip.Duration = clip.Duration;
        RigStrip.Keys = edit ? rigKeyTrack!.Times : [];
        RigStripHelp.Text = edit
            ? T("Sleep een ruit om de tijd te wijzigen. Dubbelklik op het spoor om een sleutel toe te voegen.",
                "Drag a diamond to retime it. Double-click the track to add a key.")
            : T("Kies een bot met sleutels in de lijst linksboven.", "Choose an animated joint from the list above.");
        RefreshKeyHistory();
        UpdateRigCursor();

        static void Label(FrameworkElement element, string label)
        {
            element.ToolTip = label;
            AutomationProperties.SetName(element, label);
        }
    }

    private void UpdateRigCursor()
    {
        if (RigTrackStrip.Visibility != Visibility.Visible) return;
        UpdateRigFrameLabel();
        RigStrip.Playhead = RigScrub.Value;
        RigStrip.Selected = RigTranslationKeyChoices.SelectedIndex;
        RigStrip.InvalidateVisual();
    }

    private void DuplicateRigClip(object sender, RoutedEventArgs e) => Try(() =>
    {
        if (rigAnimationClip is not { } clip || rigKeyTrack is null || rigPreview is null) return;
        PauseRigPlayback();
        var label = T("Nieuwe clipnaam", "New clip name");
        var name = new TextBox { MaxLength = 96, Text = clip.Name[..Math.Min(clip.Name.Length, 80)] + T(" kopie", " copy"), Margin = new Thickness(0, 6, 0, 8) };
        AutomationProperties.SetName(name, label);
        var save = new Button { Content = RigDuplicateCaption.Text, IsDefault = true, Style = (Style)FindResource("Primary") };
        var buttons = new StackPanel { Orientation = Orientation.Horizontal, HorizontalAlignment = HorizontalAlignment.Right };
        buttons.Children.Add(new Button { IsCancel = true, Content = T("Annuleer", "Cancel"), Margin = new Thickness(0, 0, 6, 0) });
        buttons.Children.Add(save);
        var panel = new StackPanel { Margin = new Thickness(16) };
        panel.Children.Add(new TextBlock { Text = label });
        panel.Children.Add(name);
        panel.Children.Add(buttons);
        var dialog = new Window
        {
            Owner = this, Title = RigDuplicateCaption.Text, Icon = Icon, Background = Background, Foreground = Foreground,
            FontSize = FontSize, Content = panel, Width = 420, SizeToContent = SizeToContent.Height, ResizeMode = ResizeMode.NoResize,
            WindowStartupLocation = WindowStartupLocation.CenterOwner, ShowInTaskbar = false
        };
        void ValidateName() => save.IsEnabled = name.Text.Trim().Length > 0 &&
            !rigPreview.Clips.Contains(name.Text.Trim(), StringComparer.OrdinalIgnoreCase);
        name.TextChanged += (_, _) => ValidateName();
        ValidateName();
        dialog.Loaded += (_, _) => { name.Focus(); name.SelectAll(); };
        save.Click += (_, _) => dialog.DialogResult = true;
        if (dialog.ShowDialog() == true) CopyRigClip(name.Text.Trim());
    });

    private void CopyRigClip(string name)
    {
        ChangeRigTrack(RigScrub.Value, (model, clip) => GltfAnimationKeyEdit.DuplicateClip(model, clip, name), rigAnimation!.Clips.Length);
        if (rigAnimationClip?.Name == name && RigLibraryList.SelectedItem is null)
        {
            RigSearch.Clear();
            if (RigLibrarySource.SelectedIndex == 1) RigLibrarySource.SelectedIndex = 0;
        }
    }

    private void SelectAnimatedJoint(object sender, SelectionChangedEventArgs e)
    {
        if (updatingStrip || RigAnimatedJoint.SelectedItem is not GltfRig.Joint joint) return;
        PauseRigPlayback();
        RigJoints.SelectedItem = joint;
        RigJoints.ScrollIntoView(joint);
    }

    private void SelectStripChannel(object sender, SelectionChangedEventArgs e)
    {
        if (!updatingStrip && RigStripChannel.SelectedIndex >= 0)
            RigTrackChoices.SelectedIndex = RigStripChannel.SelectedIndex;
    }

    private float SnapRigTime(double value) => (float)Math.Clamp(RigSnap.IsChecked == true
        ? Math.Round(value * 30) / 30 : value, 0, RigScrub.Maximum);

    private void AddRigSample(object sender, RoutedEventArgs e) => Try(() =>
    {
        if (!RigAddSample.IsEnabled || rigKeyTrack is not { } track) return;
        var time = SnapRigTime(RigScrub.Value);
        var existing = Array.BinarySearch(track.Times, (double)time);
        if (existing >= 0) { RigTranslationKeyChoices.SelectedIndex = existing; RigScrub.Value = time; }
        else SaveRigKey(track.At(time), time);
    });

    private void CopyRigKey(object sender, RoutedEventArgs e) => Try(() =>
    {
        if (!RigCopyKey.IsEnabled || rigKeyTrack is not { } track) return;
        var time = SnapRigTime(RigScrub.Value);
        var index = RigTranslationKeyChoices.SelectedIndex;
        if (track.Times[index] != time) SaveRigKey(track.Values[index], time);
    });

    private void DeleteRigKey(object sender, RoutedEventArgs e) => Try(() =>
    {
        if (!RigDeleteKey.IsEnabled || rigKeyTrack is not { Times.Length: > 1 } track) return;
        var index = RigTranslationKeyChoices.SelectedIndex;
        var time = track.Times[index + 1 == track.Times.Length ? index - 1 : index + 1];
        ChangeRigTrack(time, (model, clip) => GltfAnimationKeyEdit.DeleteKey(model, clip, track, index));
    });

    private void RigStripDown(object sender, MouseButtonEventArgs e)
    {
        if (rigAnimationClip is null) return;
        e.Handled = true;
        RigStrip.Focus();
        PauseRigPlayback();
        var pos = e.GetPosition(RigStrip);
        draggedIndex = RigStrip.HitKey(pos);
        if (draggedIndex >= 0)
        {
            RigTranslationKeyChoices.SelectedIndex = draggedIndex;
            RigScrub.Value = RigStrip.Keys[draggedIndex];
            draggedTrack = rigKeyTrack;
            dragStart = pos.X;
        }
        else
        {
            RigScrub.Value = RigStrip.TimeAt(pos.X);
            if (e.ClickCount == 2) { AddRigSample(sender, e); return; }
        }
        RigStrip.CaptureMouse();
    }

    private void RigStripMove(object sender, MouseEventArgs e)
    {
        var pos = e.GetPosition(RigStrip);
        if (!RigStrip.IsMouseCaptured)
        {
            RigStrip.Cursor = RigStrip.HitKey(pos) >= 0 ? Cursors.SizeWE : Cursors.Cross;
            return;
        }
        if (e.LeftButton != MouseButtonState.Pressed) { RigStrip.ReleaseMouseCapture(); return; }
        if (draggedTrack is not { } track) { RigScrub.Value = RigStrip.TimeAt(pos.X); return; }
        if (track != rigKeyTrack || RigTranslationKeyChoices.SelectedIndex != draggedIndex)
        {
            RigStrip.ReleaseMouseCapture();
            return;
        }
        var time = SnapRigTime(RigStrip.TimeAt(pos.X));
        bool inside = (draggedIndex == 0 || time > track.Times[draggedIndex - 1])
            && (draggedIndex + 1 == track.Times.Length || time < track.Times[draggedIndex + 1]);
        RigStrip.DragTime = inside && Math.Abs(pos.X - dragStart) >= SystemParameters.MinimumHorizontalDragDistance ? time : null;
        RigStrip.Cursor = inside ? Cursors.SizeWE : Cursors.No;
        RigClipTime.Text = $"{RigStrip.DragTime ?? RigScrub.Value:F3} / {RigScrub.Maximum:F3} s";
        RigStrip.InvalidateVisual();
    }

    private void RigStripUp(object sender, MouseButtonEventArgs e)
    {
        var track = draggedTrack;
        var key = draggedIndex;
        var time = RigStrip.DragTime;
        RigStrip.ReleaseMouseCapture();
        if (track is not null && track == rigKeyTrack && time.HasValue && time.Value != track.Times[key])
            Try(() => ChangeRigTrack(time.Value, (model, clip) =>
                GltfAnimationKeyEdit.MoveKey(model, clip, track, key, (float)time.Value)));
    }

    private void RigStripLost(object sender, MouseEventArgs e)
    {
        draggedTrack = null;
        RigStrip.DragTime = null;
        RigStrip.Cursor = Cursors.Cross;
        UpdateRigCursor();
        UpdateRigTimelineLabels();
    }

    private void RigStripKeyDown(object sender, KeyEventArgs e)
    {
        if (RigStrip.IsMouseCaptured) { RigStrip.ReleaseMouseCapture(); e.Handled = true; return; }
        if (Keyboard.Modifiers == ModifierKeys.Control && e.Key is Key.Z or Key.Y)
        {
            if (e.Key == Key.Z) UndoRigKey(sender, e); else RedoRigKey(sender, e);
        }
        else if (Keyboard.Modifiers == ModifierKeys.None)
        {
            switch (e.Key)
            {
                case Key.Space: if (!e.IsRepeat) ToggleRigPlayback(sender, e); break;
                case Key.Left: PrevRigKey(sender, e); break;
                case Key.Right: NextRigKey(sender, e); break;
                case Key.Home: RewindRigClip(sender, e); break;
                case Key.End: EndRigClip(sender, e); break;
                case Key.Delete: if (!e.IsRepeat) DeleteRigKey(sender, e); break;
                case Key.Insert: if (!e.IsRepeat) AddRigSample(sender, e); break;
                default: return;
            }
        }
        else return;
        e.Handled = true;
    }
}
