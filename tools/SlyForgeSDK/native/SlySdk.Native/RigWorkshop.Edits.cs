using System.Globalization;
using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using PathKind = SlySdk.Native.GltfAnimation.ChannelPath;
using Vector4 = System.Numerics.Vector4;

namespace SlySdk.Native;

public partial class RigWorkshop
{
    private float ReadNumber(TextBox field)
    {
        if (!float.TryParse(field.Text.Trim().Replace(',','.'),NumberStyles.Float,CultureInfo.InvariantCulture,out float number)
            || !float.IsFinite(number))
            throw new InvalidDataException(T("Vul een geldig getal in.","Enter a valid number."));
        return number;
    }

    private float Duration()
    {
        var seconds = ReadNumber(Seconds);
        if (seconds <= 0) throw new InvalidDataException(T("De duur moet positief zijn.","Duration must be positive."));
        return seconds;
    }

    private void SelectedClip(object sender, SelectionChangedEventArgs e)
    {
        if (syncing || Clips.SelectedIndex < 0) return;
        var index = Clips.SelectedIndex;
        if (doc.Animation.Clips[index].Error is string error)
        {
            syncing = true;
            Clips.SelectedIndex = clipIndex;
            syncing = false;
            Note(error,true);
            return;
        }
        Guard(() =>
        {
            AutoCommit();
            var channels = doc.Animation.Clips[index].Channels;
            var preferred = channels.FirstOrDefault(c => c.Node == node && c.Path == kind)
                ?? channels.FirstOrDefault(c => c.Node == node);
            if (preferred == null && levelSource?.Bound == true && channels.Length > 0)
            {
                var visible = doc.Animation.FirstSkinChannel(doc.Animation.Clips[index]);
                if (doc.Bones.Any(b => b.Id == visible.Node)) preferred = visible;
            }
            preferred ??= channels.FirstOrDefault(c => doc.Bones.Any(b => b.Id == c.Node));
            Refresh(Current with { Clip = index, Time = 0, Node = preferred?.Node ?? node, Kind = preferred?.Path ?? kind },doc);
        });
    }

    private void ClipAction(object sender, RoutedEventArgs e) => Guard(() =>
    {
        Stop();
        AutoCommit();
        if (sender == Retime)
        {
            var seconds = Duration();
            Change(doc.Retime(clipIndex,seconds),at:time/ActiveMotion.Duration * seconds);
            return;
        }
        string name = ClipName.Text.Trim();
        if (sender != Rename && name == ActiveMotion.Name)
        {
            var stem = sender == NewClip ? T("Beweging","Motion") : name[..Math.Min(name.Length,78)] + T(" · kopie"," · copy");
            int n=1;
            do name = $"{stem} {n++:00}"; while (Exists(name));
        }
        if (string.IsNullOrWhiteSpace(name) || name.Length > 96 || Exists(name))
            throw new InvalidDataException(T("Typ een unieke clipnaam.","Enter a unique clip name."));
        if (sender == Rename) Change(doc.Rename(clipIndex,name));
        else if (sender == NewClip) Change(doc.NewClip(name,Duration(),node),doc.Animation.Clips.Length,at:0,path:PathKind.Rotation);
        else Change(GltfAnimationKeyEdit.DuplicateClip(Data,clipIndex,name),doc.Animation.Clips.Length);
        bool Exists(string value) => doc.Animation.Clips.Any(c => c.Name.Equals(value,StringComparison.OrdinalIgnoreCase));
    });

    private void DescribeTracks()
    {
        var tracks = ActiveMotion.Channels.ToLookup(t => t.Node);
        foreach (var bone in doc.Bones)
        {
            var channels = tracks[bone.Id].OrderBy(t => t.Path).ToArray();
            bone.Tracks = string.Concat(channels.Select(c => "PRS"[(int)c.Path]));
            var category = bone.Joint ? T("Bot","Joint") : T("Onderdeel","Part");
            var info = channels.Length == 0 ? T("Geen sleutels in deze clip","No keys in this clip") :
                string.Join("  ·  ",channels.Select(c => $"{Timeline.Labels[(int)c.Path]} {c.Times.Length}"));
            bone.Detail = $"{category} {bone.Id}  ·  {bone.Name}\n{info}";
        }
    }

    private bool BoneMatch(RigWorkshopDocument.Bone bone) =>
        (AnimatedOnly.IsChecked != true || bone.Tracks.Length > 0) &&
        bone.Name.Contains(FindBone.Text.Trim(),StringComparison.OrdinalIgnoreCase);

    private void RevealBone(RigWorkshopDocument.Bone bone)
    {
        if (bone.Tracks.Length == 0 && AnimatedOnly.IsChecked == true) AnimatedOnly.IsChecked = false;
        if (!BoneMatch(bone)) FindBone.Clear();
    }

    private void FilterTracks(object sender,RoutedEventArgs e)
    {
        if (syncing) return;
        syncing = true;
        try { ReloadBones(); }
        finally { syncing = false; }
        if (AnimatedOnly.IsChecked == true && Bones.SelectedIndex < 0 && Bones.Items.Count > 0) Bones.SelectedIndex = 0;
    }

    private void FilterBones(object sender, TextChangedEventArgs e)
    {
        FindHint.Visibility = FindBone.Text.Length == 0 ? Visibility.Visible : Visibility.Collapsed;
        if (syncing) return;
        syncing = true;
        try { ReloadBones(); }
        finally { syncing = false; }
    }

    private void ReloadBones()
    {
        var visible = doc.Bones.Where(BoneMatch).ToArray();
        Bones.ItemsSource = visible;
        Bones.SelectedItem = visible.FirstOrDefault(b => b.Id == node);
        RevealSelectedBone();
    }

    private void SelectedBone(object sender,SelectionChangedEventArgs e)
    {
        if (syncing || Bones.SelectedItem is not RigWorkshopDocument.Bone bone) return;
        Guard(() =>
        {
            AutoCommit();
            node = bone.Id;
            syncing = true;
            try { Bones.SelectedItem = doc.Bones.First(b => b.Id == node); }
            finally { syncing = false; }
            RevealSelectedBone();
            UpdateTracks();
            Seek(time,Track == null ? ActiveMotion.Channels.FirstOrDefault(c => c.Node == node)?.Path ?? kind : kind);
        });
    }

    private void ToggleOffset(object sender,RoutedEventArgs e) =>
        OffsetFields.Visibility = Offset.IsChecked == true ? Visibility.Visible : Visibility.Collapsed;

    private void CreatePivot(object sender,RoutedEventArgs e) => Guard(() =>
    {
        AutoCommit();
        var name = PivotName.Text.Trim();
        if (name.Length == 0 || doc.Bones.Any(b => b.Name.Equals(name,StringComparison.OrdinalIgnoreCase)))
            throw new InvalidDataException(T("Geef het draaipunt een unieke naam.","Give the pivot a unique name."));
        var center = doc.Rest(node,PathKind.Translation);
        if (Offset.IsChecked == true) center += new Vector4(ReadNumber(OffsetX),ReadNumber(OffsetY),ReadNumber(OffsetZ),0);
        var data = doc.AddPivot(node,name,center);
        var index = GltfMaterialEdit.ReadDocument(data,out _)["nodes"]!.AsArray().Count-2;
        Change(data,joint:index);
        PivotName.Clear();
        Offset.IsChecked = false;
        OffsetFields.Visibility = Visibility.Collapsed;
        OffsetX.Text = OffsetY.Text = OffsetZ.Text = "0";
        Seek(time,PathKind.Rotation);
    });

    private void UpdateTracks()
    {
        var selected = doc.Bones.Single(b => b.Id == node);
        Selection.Text = selected.Name;
        Selection.ToolTip = selected.Detail;
        Timeline.Tracks = Enum.GetValues<PathKind>().Select(path => ActiveMotion.Channels.FirstOrDefault(c => c.Node == node && c.Path == path)).ToArray();
    }

    private void SelectedKind(object sender,SelectionChangedEventArgs e)
    {
        if (!syncing && Kind.SelectedIndex >= 0) Guard(() => Seek(time,(PathKind)Kind.SelectedIndex));
    }

    private void Seek(double at,PathKind path,bool playing = false)
    {
        if (!playing)
        {
            Stop();
            AutoCommit();
        }
        if (pending) Note(T("Voorbeeld gewist. Plaats een sleutel om een pose vast te leggen.",
            "Preview cleared. Set a key to keep a pose."));
        syncing = true;
        try
        {
            pending = false;
            time = Math.Clamp((double)(float)at,0,ActiveMotion.Duration);
            kind = path;
            Timeline.Selected = path;
            Timeline.Seconds = time;
            Timeline.Reveal();
            Timeline.InvalidateVisual();
            Kind.SelectedIndex = (int)kind;
            Mode.SelectedIndex = Track?.Step == true ? 1 : 0;
            // Go reads this field back and native keys use exact float timestamps.
            Time.Text = ((float)time).ToString("R",CultureInfo.CurrentCulture);
            ClockLabel.Text = $"{time:0.000} / {ActiveMotion.Duration:0.###} s";
            SetFields(Track?.At(time) ?? doc.Rest(node,kind));
            if (!playing && nativeMod) RefreshNativeTrack();
            if (!playing) UpdateKeyRange();
            var index = KeyIndex;
            Delete.IsEnabled = index >= 0 && Track!.Times.Length > 1;
            Ghost.IsEnabled = Ghost.IsChecked == true || (Track != null && time > Track.Times[0]);
            CloneKey.IsEnabled = index >= 0 && DuplicateTarget(index) != null;
            BackFrame.IsEnabled = Start.IsEnabled = time > 0;
            ForwardFrame.IsEnabled = End.IsEnabled = time < ActiveMotion.Duration;
            KeyValue.Content = index >= 0 ? T("Sleutel bijwerken","Update key") : Track == null
                ? T("Spoor en sleutel maken","Create track and key") : T("Sleutel plaatsen","Set key");
            Previous.IsEnabled = Track != null && time > Track.Times[0];
            Next.IsEnabled = Track != null && time < Track.Times[^1];
            Render();
        }
        finally { syncing = false; }
    }

    private string[] displayed = [];
    private void SetFields(Vector4 value)
    {
        turnPreview = null;
        var axes = kind == PathKind.Rotation ? RigWorkshopDocument.Degrees(value) : value;
        displayed = [Format(axes.X),Format(axes.Y),Format(axes.Z)];
        AxisX.Text = displayed[0]; AxisY.Text = displayed[1]; AxisZ.Text = displayed[2];
        // Editing one axis reads all three. Keep untouched components bit-exact.
        static string Format(float f) => f.ToString("R",CultureInfo.CurrentCulture);
    }

    private Vector4 ReadValue()
    {
        if (AxisX.Text == displayed[0] && AxisY.Text == displayed[1] && AxisZ.Text == displayed[2])
            return turnPreview ?? Track?.At(time) ?? doc.Rest(node,kind);
        var value = new Vector4(ReadNumber(AxisX),ReadNumber(AxisY),ReadNumber(AxisZ),0);
        return kind == PathKind.Rotation ? RigWorkshopDocument.FromDegrees(value) : value;
    }

    private void WriteKey(object sender,RoutedEventArgs e) => Guard(SetKey);
    // Saving or starting playback must not turn a manual preview into a hidden key.
    private void ResolvePendingPose()
    {
        if (!pending) return;
        if (AutoKey.IsChecked != true)
            throw new InvalidDataException(T("Leg je voorbeeld eerst vast met I of annuleer met Esc.",
                "Set the pending preview with I or cancel it with Esc."));
        SetKey();
    }

    private void SetKey()
    {
        Stop();
        if (ReadOnlyMotion) { Note(MotionTarget.Text); return; }
        var value = ReadValue();
        Change(doc.SetKey(clipIndex,node,kind,(float)time,value,Mode.SelectedIndex == 1,(float)Timeline.KeyRadius),at:(float)time);
    }
    private void DeleteKey(object sender,RoutedEventArgs e) => Guard(() =>
    {
        if (Track is { Times.Length: > 1 } track && KeyIndex is >= 0 and var key)
            Change(GltfAnimationKeyEdit.DeleteKey(Data,clipIndex,track,key));
    });
    private void ResetPose(object sender,RoutedEventArgs e) => Guard(() =>
        Change(doc.SetKey(clipIndex,node,kind,(float)time,doc.Rest(node,kind),Mode.SelectedIndex == 1),at:(float)time));

    private void PoseAction(object sender,RoutedEventArgs e) => Guard(() =>
    {
        Stop();
        if (sender == CopyPose || sender == PoseKey)
        {
            var pose = Enum.GetValues<PathKind>().Select(path => path == kind ? ReadValue() :
                Timeline.Tracks[(int)path]?.At(time) ?? doc.Rest(node,path)).ToArray();
            if (sender == PoseKey) { Stamp(pose); return; }
            clipboard = pose;
            PastePose.IsEnabled = true;
            Note(T("Lokale pose gekopieerd · ","Local pose copied · ") + Selection.Text);
        }
        else if (clipboard != null) Stamp(clipboard);

        void Stamp(Vector4[] values)
        {
            var current = doc;
            foreach (var path in Enum.GetValues<PathKind>())
            {
                var step = path == kind ? Mode.SelectedIndex == 1 : Timeline.Tracks[(int)path]?.Step == true;
                var data = current.SetKey(clipIndex,node,path,(float)time,values[(int)path],step);
                if (path == PathKind.Scale) Change(data,at:(float)time);
                else current = new RigWorkshopDocument(data);
            }
        }
    });

    private bool ValidTint => Hex.Text.Length == 7 && Hex.Text[0] == '#' && Hex.Text.Skip(1).All(Uri.IsHexDigit);
    private void SelectMaterial(object sender,SelectionChangedEventArgs e)
    {
        if (Materials.SelectedItem is SurfaceChoice material)
            Hex.Text = $"#{material.Color.R:X2}{material.Color.G:X2}{material.Color.B:X2}";
    }
    private void ApplyTint(object sender,RoutedEventArgs e) => Guard(() =>
    {
        if (Materials.SelectedItem is not SurfaceChoice material || !ValidTint) return;
        var color = (Color)ColorConverter.ConvertFromString(Hex.Text);
        color.A = material.Color.A;
        AutoCommit();
        Change(GltfMaterialEdit.Update(Data,material.Index,color,null));
    });

    private void Navigate(object sender,RoutedEventArgs e) => Guard(() =>
    {
        double target = sender == Go ? ReadNumber(Time) : sender == Start ? 0 : sender == End ? ActiveMotion.Duration
            : sender == Previous ? Track?.Times.LastOrDefault(t => t < (float)time,time) ?? time
            : Track?.Times.FirstOrDefault(t => t > (float)time,time) ?? time;
        Seek(target,kind);
    });
    private void SeekTyped(object sender,KeyEventArgs e)
    {
        if (e.Key == Key.Enter) { Navigate(Go,e); e.Handled = true; }
    }

    private void Stop()
    {
        timer.Stop();
        clock.Stop();
        Play.Content = T("▶  Afspelen","▶  Play");
    }

    private void TogglePlay(object sender,RoutedEventArgs e) => Guard(() =>
    {
        if (timer.IsEnabled) { Stop(); return; }
        ResolvePendingPose();
        playedFrom = time >= ActiveMotion.Duration ? 0 : time;
        clock.Restart();
        timer.Start();
        Play.Content = T("Ⅱ  Pauze","Ⅱ  Pause");
    });

    private void Advance()
    {
        var t = playedFrom + clock.Elapsed.TotalSeconds * rates[Math.Max(0,Rate.SelectedIndex)];
        if (t >= ActiveMotion.Duration && Loop.IsChecked == true) t %= ActiveMotion.Duration;
        Seek(t,kind,playing:t < ActiveMotion.Duration);
    }

    private void KeyCommand(object sender,KeyEventArgs e)
    {
        if (switchingClip != null)
        {
            if (e.Key == Key.Escape) switchingClip.Cancel();
            e.Handled = true;
            return;
        }
        if (JointDragKey(e)) { e.Handled = true; return; }
        if (exportingMotion != null)
        {
            if (e.Key == Key.Escape) exportingMotion.Cancel();
            e.Handled = true;
            return;
        }
        if (LibraryPanel.IsVisible)
        {
            if (e.Key == Key.Escape) DismissLibrary(LibraryCancel,e);
            else if (e.Key == Key.Enter && !LibraryScope.IsDropDownOpen) OpenLibrarySelection(LibraryOpen,e);
            else if (Keyboard.FocusedElement == LibrarySearch && e.Key is Key.Down or Key.Up && LibraryItems.Items.Count > 0)
            {
                LibraryItems.SelectedIndex = Math.Clamp(LibraryItems.SelectedIndex + (e.Key == Key.Down ? 1 : -1),0,LibraryItems.Items.Count-1);
                LibraryItems.ScrollIntoView(LibraryItems.SelectedItem);
            }
            else return;
        }
        else if (Keyboard.Modifiers == ModifierKeys.Control && e.Key == Key.O && OpenButton.IsVisible) OpenFile(OpenButton,e);
        else if (Keyboard.Modifiers == ModifierKeys.Control && e.Key == Key.J)
        {
            FindBone.BringIntoView();
            FindBone.Focus();
            FindBone.SelectAll();
        }
        else if (Keyboard.Modifiers == ModifierKeys.Control && e.Key == Key.F) ShowLibrary(Library,e);
        else if (HandleMotionProjectKey(e.Key, Keyboard.Modifiers)) { }
        else if (Keyboard.Modifiers == (ModifierKeys.Control | ModifierKeys.Shift) && e.Key == Key.S) ExportModel(Export,e);
        else if (Keyboard.Modifiers == ModifierKeys.Control && e.Key == Key.S) Commit(SaveProject.IsVisible ? SaveProject : Save,e);
        else if (e.Key == Key.Escape && Timeline.IsMouseCaptured) Timeline.ReleaseMouseCapture();
        else if (Keyboard.FocusedElement is TextBox input)
        {
            if (e.Key == Key.Enter && (input == AxisX || input == AxisY || input == AxisZ))
            {
                WriteKey(KeyValue,e);
                if (!pending) Timeline.Focus();
            }
            else if (e.Key == Key.Escape)
            {
                pending = false;
                Guard(() => Seek(time,kind));
                Timeline.Focus();
            }
            else if (e.Key is Key.Up or Key.Down && (input == AxisX || input == AxisY || input == AxisZ))
                Guard(() => AdjustAxis(input,ReadNumber(input),e.Key == Key.Up ? 1 : -1));
            else return;
        }
        else if (Keyboard.FocusedElement is ComboBox { IsDropDownOpen:true }) return;
        else if (Keyboard.Modifiers == ModifierKeys.Control && e.Key == Key.Z) UndoEdit(Undo,e);
        else if (Keyboard.Modifiers == ModifierKeys.Control && e.Key == Key.Y) RedoEdit(Redo,e);
        else if (Keyboard.Modifiers == ModifierKeys.Control && e.Key == Key.C) PoseAction(CopyPose,e);
        else if (Keyboard.Modifiers == ModifierKeys.Control && e.Key == Key.V) PoseAction(PastePose,e);
        else if (Keyboard.Modifiers == ModifierKeys.Control && e.Key == Key.D && CloneKey.IsEnabled) DuplicateKey(CloneKey,e);
        else if (Keyboard.Modifiers == ModifierKeys.Shift && e.Key == Key.I) PoseAction(PoseKey,e);
        else if (Keyboard.Modifiers == ModifierKeys.Shift && e.Key == Key.Left) Navigate(Previous,e);
        else if (Keyboard.Modifiers == ModifierKeys.Shift && e.Key == Key.Right) Navigate(Next,e);
        else if (Keyboard.Modifiers != ModifierKeys.None) return;
        else if (e.Key == Key.I) WriteKey(KeyValue,e);
        else if (e.Key == Key.Left) StepFrame(BackFrame,e);
        else if (e.Key == Key.Right) StepFrame(ForwardFrame,e);
        else if (e.Key is Key.Home or Key.End && Timeline.IsKeyboardFocused) Navigate(e.Key == Key.Home ? Start : End,e);
        else if (e.Key == Key.Space) TogglePlay(Play,e);
        else if (e.Key == Key.Delete) DeleteKey(Delete,e);
        else return;
        e.Handled = true;
    }
}
