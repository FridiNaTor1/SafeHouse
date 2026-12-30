using System.Globalization;
using System.IO;
using System.Numerics;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media.Media3D;

namespace SlySdk.Native;

public partial class MainWindow
{
    private const int MaxEditableRigKeys = 20_000;
    private GltfAnimation.Channel? rigKeyTrack;
    private bool updatingRigKeyEditor;
    private sealed record RigKeyChoice(int Index, double Time, string Label);
    private sealed record RigTrackChoice(GltfAnimation.Channel Track, string Label);

    private void RefreshRigKeyEditor(GltfRig.Joint? joint)
    {
        var visible = current == "assets" && rigAnimationClip is not null;
        RigKeyEditor.Visibility = visible ? Visibility.Visible : Visibility.Collapsed;
        var choices = visible && joint is not null
            ? rigAnimationClip!.Channels.Where(channel => channel.Node == joint.Node).OrderBy(channel => channel.Path)
                .Select(channel => new RigTrackChoice(channel, TrackLabel(channel.Path))).ToArray()
            : [];
        updatingRigKeyEditor = true;
        var oldPath = rigKeyTrack?.Path;
        RigTrackChoices.ItemsSource = choices;
        RigTrackChoices.SelectedItem = choices.FirstOrDefault(choice => choice.Track.Path == oldPath) ?? choices.FirstOrDefault();
        RigTrackChoices.Visibility = choices.Length == 0 ? Visibility.Collapsed : Visibility.Visible;
        System.Windows.Automation.AutomationProperties.SetName(RigTrackChoices, T("Animatiekanaal", "Animation channel"));
        updatingRigKeyEditor = false;
        RefreshRigTrackSelection(joint is not null);
    }

    private string TrackLabel(GltfAnimation.ChannelPath path) => path switch
    {
        GltfAnimation.ChannelPath.Translation => T("Positie", "Position"),
        GltfAnimation.ChannelPath.Rotation => T("Rotatie · quaternion", "Rotation · quaternion"),
        _ => T("Schaal", "Scale")
    };

    private void SelectRigTrack(object sender, SelectionChangedEventArgs e)
    {
        if (!ready || updatingRigKeyEditor) return;
        PauseRigPlayback();
        RefreshRigTrackSelection(RigJoints.SelectedItem is GltfRig.Joint);
    }

    private void RefreshRigTrackSelection(bool hasJoint)
    {
        var track = (RigTrackChoices.SelectedItem as RigTrackChoice)?.Track;
        var editable = track is { Times.Length: <= MaxEditableRigKeys };
        bool rotation = track?.Path == GltfAnimation.ChannelPath.Rotation;
        RigKeyEmpty.Visibility = editable ? Visibility.Collapsed : Visibility.Visible;
        RigKeyFields.Visibility = editable ? Visibility.Visible : Visibility.Collapsed;
        RigKeyEmpty.Text = !hasJoint
            ? T("Kies een bot om de animatiesleutels te bekijken.", "Select a joint to view its animation keys.")
            : track is null ? T("Deze clip bevat geen animatiekanaal voor dit bot.", "This clip has no animation channel for this joint.")
            : T("Dit kanaal heeft te veel sleutels voor de editor.", "This channel has too many keys for the editor.");
        RigKeyTitle.Text = T("Animatiesleutels", "Animation keys");
        RigKeyCoordinates.Columns = rotation ? 2 : 3;
        RigKeyWRow.Visibility = rotation ? Visibility.Visible : Visibility.Collapsed;
        RigApplyKey.Content = T("Pas sleutel toe", "Apply key");
        RigApplyKey.ToolTip = T("Bewaar deze waarde op de geselecteerde sleutel.", "Save this value at the selected key.");
        RigInsertKey.Content = T("Sleutel op afspeelkop", "Key at playhead");
        RigInsertKey.ToolTip = T("Voeg de getoonde waarde in op de huidige tijd. Een sleutel op dezelfde tijd wordt bijgewerkt.",
            "Insert the displayed value at the current time. An existing key at that time is updated.");
        RigRestoreKey.Content = T("Herstel origineel", "Restore original");
        RigRestoreKey.ToolTip = T("Herstel op deze tijd de waarde uit de oorspronkelijke clip.", "Restore the original clip value at this time.");
        System.Windows.Automation.AutomationProperties.SetName(RigTranslationKeyChoices, T("Animatiesleutel", "Animation key"));
        SetCoordinateLabel(RigKeyX, "X");
        SetCoordinateLabel(RigKeyY, "Y");
        SetCoordinateLabel(RigKeyZ, "Z");
        SetCoordinateLabel(RigKeyW, "W");

        if (!ReferenceEquals(rigKeyTrack, track))
        {
            rigKeyTrack = track;
            updatingRigKeyEditor = true;
            RigTranslationKeyChoices.ItemsSource = editable
                ? track!.Times.Select((time, index) => new RigKeyChoice(index, time, $"{index + 1} · {time:F3} s")).ToArray() : null;
            RigTranslationKeyChoices.SelectedIndex = editable
                ? Enumerable.Range(0, track!.Times.Length).MinBy(index => Math.Abs(track.Times[index] - RigScrub.Value)) : -1;
            updatingRigKeyEditor = false;
        }
        ShowRigKeyValues();
        UpdateRigStrip();
    }

    private void SetCoordinateLabel(TextBox field, string axis)
    {
        var label = T($"Lokale waarde {axis}", $"Local value {axis}");
        System.Windows.Automation.AutomationProperties.SetName(field, label);
        field.ToolTip = label;
    }

    private void SelectRigTranslationKey(object sender, SelectionChangedEventArgs e)
    {
        if (!ready || updatingRigKeyEditor || RigTranslationKeyChoices.SelectedItem is not RigKeyChoice choice) return;
        PauseRigPlayback();
        SetRigScrub(choice.Time);
        TryRigSample(choice.Time);
        ShowRigKeyValues();
    }

    private void ShowRigKeyValues()
    {
        var choice = RigTranslationKeyChoices.SelectedItem as RigKeyChoice;
        RigApplyKey.IsEnabled = rigKeyTrack is not null && choice is not null;
        RigInsertKey.IsEnabled = rigKeyTrack is { Times.Length: < MaxEditableRigKeys } && choice is not null;
        RigRestoreKey.IsEnabled = false;
        if (rigKeyTrack is not { } track || choice is null) return;
        var value = track.Values[choice.Index];
        var original = track.OriginalValues?[choice.Index] ?? value;
        RigKeyX.Text = Coordinate(value.X);
        RigKeyY.Text = Coordinate(value.Y);
        RigKeyZ.Text = Coordinate(value.Z);
        RigKeyW.Text = Coordinate(value.W);
        RigKeyOriginal.Text = T("Origineel", "Original") +
            $"\nX {Coordinate(original.X)}  Y {Coordinate(original.Y)}  Z {Coordinate(original.Z)}"
            + (track.Path == GltfAnimation.ChannelPath.Rotation ? $"  W {Coordinate(original.W)}" : "");
        RigRestoreKey.IsEnabled = original != value;
    }

    private void ApplyRigTranslationKey(object sender, RoutedEventArgs e) => Try(() =>
    {
        if (RigTranslationKeyChoices.SelectedItem is RigKeyChoice choice && rigKeyTrack is { } track)
            SaveRigKey(ReadRigKeyValue(track, choice.Index));
    });

    private void InsertRigKey(object sender, RoutedEventArgs e) => Try(() =>
    {
        if (RigTranslationKeyChoices.SelectedItem is RigKeyChoice choice && rigKeyTrack is { Times.Length: < MaxEditableRigKeys } track)
            SaveRigKey(ReadRigKeyValue(track, choice.Index), (float)RigScrub.Value);
    });

    private Vector4 ReadRigKeyValue(GltfAnimation.Channel track, int index)
    {
        var saved = track.Values[index];
        return new Vector4(ReadCoordinate(RigKeyX, saved.X), ReadCoordinate(RigKeyY, saved.Y),
            ReadCoordinate(RigKeyZ, saved.Z), track.Path == GltfAnimation.ChannelPath.Rotation ? ReadCoordinate(RigKeyW, saved.W) : 0);
    }

    private static string Coordinate(float value) => value.ToString("G6", CultureInfo.InvariantCulture);

    private float ReadCoordinate(TextBox field, float saved) =>
        field.Text.Trim() == Coordinate(saved) ? saved : (float)Number(field.Text);

    private void RestoreRigTranslationKey(object sender, RoutedEventArgs e) => Try(() =>
    {
        if (RigTranslationKeyChoices.SelectedItem is RigKeyChoice choice && rigKeyTrack?.OriginalValues is { } original)
            SaveRigKey(original[choice.Index]);
    });

    private void SaveRigKey(Vector4 value, float? insertTime = null)
    {
        if (rigKeyTrack is not { } track || RigTranslationKeyChoices.SelectedItem is not RigKeyChoice choice
            || rigAnimationSource is null || rigAnimationClip is null) return;
        if (insertTime is null && track.Values[choice.Index] == value)
        {
            ShowRigKeyValues();
            return;
        }

        ChangeRigTrack(insertTime is float insertion ? insertion : choice.Time, (model, clip) =>
            GltfAnimationKeyEdit.WriteKey(model, clip, track, choice.Index, value, insertTime));
    }

    private void ChangeRigTrack(double time, Func<byte[], int, byte[]> transform, int? destinationClip = null)
    {
        if (rigKeyTrack is not { } track || rigAnimationSource is not { } source) return;
        PauseRigPlayback();
        var clip = PhysicalMotion;
        if (clip < 0) return;
        var original = CurrentRigData(source);
        var output = transform(original, clip);
        if (NativeCharacter(source))
        {
            // Game keys belong to a motion package. Never stage the entire actor as a project GLB.
            ShowWorkshop(source,new RigEditSnapshot(output,clip,track.Node,track.Path,time,-1));
            return;
        }
        var before = new RigEditSnapshot(original, clip, track.Node, track.Path, RigScrub.Value, RigTranslationKeyChoices.SelectedIndex);
        ApplyRigSnapshot(source, new RigEditSnapshot(output, destinationClip ?? clip, track.Node, track.Path, time, -1));
        RecordRigHistory(before, output);
    }

    private void ApplyRigSnapshot(BrowserItem source, RigEditSnapshot change)
    {
        var (output, clip, node, path, time, index) = change;
        if (clip < 0) return;
        var focusStrip = RigStrip.IsKeyboardFocused;
        var camera = Viewport.Camera;
        var keyAnimation = GltfModels.ReadAnimation(output);
        var keyClip = keyAnimation.Clips[clip];
        if (keyClip.Error is not null) throw new InvalidDataException(keyClip.Error);
        // Validate the changed pose before writing the new GLB into the project.
        keyAnimation.Sample(keyClip, time);
        StoreModelEdit(source, output);
        rigAnimation = keyAnimation;
        SelectRigClipOrdinal(clip);
        RigJoints.SelectedItem = rigPreview?.Joints.SingleOrDefault(joint => joint.Node == node);
        RigJoints.ScrollIntoView(RigJoints.SelectedItem);
        RigTrackChoices.SelectedItem = RigTrackChoices.Items.OfType<RigTrackChoice>().SingleOrDefault(item => item.Track.Path == path);
        if (rigKeyTrack is { } activeTrack)
        {
            var selectedKey = index >= 0 ? index : Array.BinarySearch(activeTrack.Times, time);
            if (selectedKey >= 0) RigTranslationKeyChoices.SelectedIndex = selectedKey;
        }
        SetRigScrub(time);
        TryRigSample(time);
        Viewport.Camera = camera;
        if (focusStrip) RigStrip.Focus();
        Log(T($"Animatiesleutel opgeslagen · {keyClip.Name} · {time:F3} s",
            $"Animation key saved · {keyClip.Name} · {time:F3} s"));
    }
}
