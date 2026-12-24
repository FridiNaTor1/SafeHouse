using System.Globalization;
using System.IO;
using System.Numerics;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media.Media3D;

namespace SlySdk.Native;

public partial class MainWindow
{
    private const int MaxEditableTranslationKeys = 20_000;
    private GltfAnimation.Channel? rigKeyTrack;
    private bool updatingRigKeyEditor;
    private sealed record RigKeyChoice(int Index, double Time, string Label);

    private void RefreshRigKeyEditor(GltfRig.Joint? joint)
    {
        var visible = current == "assets" && rigAnimationClip is not null;
        RigKeyEditor.Visibility = visible ? Visibility.Visible : Visibility.Collapsed;
        var track = visible && joint is not null
            ? rigAnimationClip!.Channels.SingleOrDefault(channel => channel.Node == joint.Node
                && channel.Path == GltfAnimation.ChannelPath.Translation) : null;
        var editable = track is { Times.Length: <= MaxEditableTranslationKeys };
        RigKeyEmpty.Visibility = editable ? Visibility.Collapsed : Visibility.Visible;
        RigKeyFields.Visibility = editable ? Visibility.Visible : Visibility.Collapsed;
        RigKeyEmpty.Text = joint is null
            ? T("Kies een bot om de positiesleutels te bekijken.", "Select a joint to view its position keys.")
            : track is null ? T("Deze clip bevat geen positiesleutels voor dit bot.", "This clip has no position keys for this joint.")
            : T("Dit kanaal heeft te veel sleutels voor de editor.", "This channel has too many keys for the editor.");
        RigKeyTitle.Text = T("Positiesleutels", "Position keys");
        RigApplyKey.Content = T("Pas sleutel toe", "Apply key");
        RigApplyKey.ToolTip = T("Bewaar de lokale XYZ-positie voor deze bestaande sleutel in je projectmodel.",
            "Save the local XYZ position at this existing key in your project model.");
        RigRestoreKey.Content = T("Herstel origineel", "Restore original");
        RigRestoreKey.ToolTip = T("Zet deze positiesleutel terug naar de oorspronkelijke waarden van de clip.",
            "Reset this position key to its original clip values.");
        System.Windows.Automation.AutomationProperties.SetName(RigTranslationKeyChoices, T("Positiesleutel", "Position key"));
        SetCoordinateLabel(RigKeyX, "X");
        SetCoordinateLabel(RigKeyY, "Y");
        SetCoordinateLabel(RigKeyZ, "Z");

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
    }

    private void SetCoordinateLabel(TextBox field, string axis)
    {
        var label = T($"Lokale positie {axis}", $"Local position {axis}");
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
        RigRestoreKey.IsEnabled = false;
        if (rigKeyTrack is not { } track || choice is null) return;
        var value = track.Values[choice.Index];
        var original = track.OriginalValues?[choice.Index] ?? value;
        RigKeyX.Text = Coordinate(value.X);
        RigKeyY.Text = Coordinate(value.Y);
        RigKeyZ.Text = Coordinate(value.Z);
        RigKeyOriginal.Text = T("Origineel", "Original") +
            $"\nX {Coordinate(original.X)}  Y {Coordinate(original.Y)}  Z {Coordinate(original.Z)}";
        RigRestoreKey.IsEnabled = original != value;
    }

    private void ApplyRigTranslationKey(object sender, RoutedEventArgs e) => Try(() =>
    {
        if (RigTranslationKeyChoices.SelectedItem is not RigKeyChoice choice || rigKeyTrack is not { } track) return;
        var saved = track.Values[choice.Index];
        var value = new Vector4(ReadCoordinate(RigKeyX, saved.X), ReadCoordinate(RigKeyY, saved.Y), ReadCoordinate(RigKeyZ, saved.Z), 0);
        if (!float.IsFinite(value.X) || !float.IsFinite(value.Y) || !float.IsFinite(value.Z))
            throw new InvalidDataException(T("De positie valt buiten het GLB-bereik.", "The position is outside the GLB range."));
        SaveRigTranslationKey(value);
    });

    private static string Coordinate(float value) => value.ToString("G6", CultureInfo.InvariantCulture);

    private float ReadCoordinate(TextBox field, float saved) =>
        field.Text.Trim() == Coordinate(saved) ? saved : (float)Number(field.Text);

    private void RestoreRigTranslationKey(object sender, RoutedEventArgs e) => Try(() =>
    {
        if (RigTranslationKeyChoices.SelectedItem is RigKeyChoice choice && rigKeyTrack?.OriginalValues is { } original)
            SaveRigTranslationKey(original[choice.Index]);
    });

    private void SaveRigTranslationKey(Vector4 value)
    {
        if (rigKeyTrack is not { } track || RigTranslationKeyChoices.SelectedItem is not RigKeyChoice choice
            || rigAnimationSource is not { } source || rigAnimationClip is null) return;
        if (track.Values[choice.Index] == value)
        {
            ShowRigKeyValues();
            return;
        }

        PauseRigPlayback();
        var clip = RigClipChoices.SelectedIndex;
        var camera = Viewport.Camera;
        var output = GltfAnimationKeyEdit.WriteTranslation(ReadPortableModel(source), clip - 1, track, choice.Index, value);
        var keyAnimation = GltfModels.ReadAnimation(output);
        var keyClip = keyAnimation.Clips[clip - 1];
        if (keyClip.Error is not null) throw new InvalidDataException(keyClip.Error);
        // Validate the changed pose before writing the new GLB into the project.
        keyAnimation.Sample(keyClip, choice.Time);
        StoreModelEdit(source, output);
        rigAnimation = keyAnimation;
        RigClipChoices.SelectedIndex = clip;
        RigJoints.SelectedItem = rigPreview?.Joints.SingleOrDefault(joint => joint.Node == track.Node);
        RigJoints.ScrollIntoView(RigJoints.SelectedItem);
        RigTranslationKeyChoices.SelectedIndex = choice.Index;
        SetRigScrub(choice.Time);
        TryRigSample(choice.Time);
        Viewport.Camera = camera;
        Log(T($"Positiesleutel opgeslagen · {keyClip.Name} · {choice.Time:F3} s",
            $"Position key saved · {keyClip.Name} · {choice.Time:F3} s"));
    }
}
