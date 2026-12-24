using System.Globalization;
using System.IO;
using System.Numerics;
using System.Security.Cryptography;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media.Media3D;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeAnimationKeyEdit(string output, BrowserItem source, byte[] originalHash)
    {
        StartProject("Sly PAL animation key", "SlyForge SDK", false);
        Show("assets");
        Run("characters");
        await AwaitCharacterLibrary();
        AssetTiles.SelectedItem = AssetTiles.Items.Cast<BrowserItem>().Single(item => item.Value == source.Value);
        RigClipChoices.SelectedIndex = 1;

        var choices = FindName("RigTranslationKeyChoices") as ComboBox
            ?? throw new InvalidOperationException("The translation key selector is missing.");
        var position = (TextBox)FindName("RigKeyX");
        var save = (Button)FindName("RigApplyKey");
        var restore = (Button)FindName("RigRestoreKey");
        var originalAnimation = rigAnimation!;
        var clip = originalAnimation.Clips[0];
        var channel = clip.Channels.First(track => track.Path == GltfAnimation.ChannelPath.Translation && track.Times.Length > 2
            && rigPreview!.Joints.Any(joint => joint.Node == track.Node));
        var ordinal = channel.Times.Length / 2;
        var before = channel.Values[ordinal];
        RigJoints.SelectedItem = rigPreview!.Joints.Single(joint => joint.Node == channel.Node);
        choices.SelectedIndex = ordinal;
        if (!save.IsEnabled || RigScrub.Value != channel.Times[ordinal])
            throw new InvalidOperationException("Selecting a translation key did not seek to its original keyframe.");
        var geometry = RigPositions();
        position.Text = (before.X + .11f).ToString("R", CultureInfo.InvariantCulture);
        save.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        var firstCopy = (BrowserItem)AssetTiles.SelectedItem;
        if (!firstCopy.FromProject || choices.SelectedIndex != ordinal || RigScrub.Value != channel.Times[ordinal]
            || !RigPositions().Zip(geometry).Any(pair => (pair.First - pair.Second).Length > .001))
            throw new InvalidOperationException("The copied key did not change the live skinned mesh at the selected time.");
        var firstLength = project!.Entries[firstCopy.Value].Length;

        var expected = before with { X = before.X + .18f };
        position.Text = expected.X.ToString("R", CultureInfo.InvariantCulture);
        save.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        var edited = (BrowserItem)AssetTiles.SelectedItem;
        if (edited.Value != firstCopy.Value || Math.Abs(project.Entries[edited.Value].Length - firstLength) > 24)
            throw new InvalidOperationException("A repeated key edit did not reuse the existing project track.");

        var exported = Path.Combine(output, "sly-pal-edited-clip.glb");
        WriteRigModel(exported, edited);
        var editedClip = GltfModels.ReadAnimation(File.ReadAllBytes(exported));
        CheckTrack(editedClip, expected);
        if (!SHA256.HashData(File.ReadAllBytes(source.Value)).AsSpan().SequenceEqual(originalHash))
            throw new InvalidOperationException("Editing the clip modified the original glTF.");
        var archive = Path.Combine(output, "sly-pal-animation.slyn");
        WriteProject(archive, false);
        await Capture(Path.Combine(output, "sly-pal-key-editor.png"));
        Open(archive);
        Show("assets");
        AssetSource.SelectedIndex = 0;
        AssetTiles.SelectedItem = AssetTiles.Items.Cast<BrowserItem>().Single(item => item.Value == edited.Value);
        RigClipChoices.SelectedIndex = 1;
        CheckTrack(rigAnimation!, expected);
        RigJoints.SelectedItem = rigPreview!.Joints.Single(joint => joint.Node == channel.Node);
        choices.SelectedIndex = ordinal;
        if (!restore.IsEnabled) throw new InvalidOperationException("The original key is unavailable after reopening the project.");
        restore.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        CheckTrack(rigAnimation!, before);

        void CheckTrack(GltfAnimation animation, Vector4 value)
        {
            var other = animation.Clips[0].Channels.Single(track => track.Node == channel.Node && track.Path == channel.Path);
            if (other.Values[ordinal] != value || other.OriginalValues?[ordinal] != before
                || !channel.Times.SequenceEqual(other.Times) || channel.Step != other.Step
                || !other.Values.Where((_, index) => index != ordinal)
                    .SequenceEqual(channel.Values.Where((_, index) => index != ordinal)))
                throw new InvalidOperationException("The translation edit changed the wrong sample, key times, or interpolation.");
            for (int clipIndex = 0; clipIndex < originalAnimation.Clips.Length; clipIndex++)
            {
                foreach (var old in originalAnimation.Clips[clipIndex].Channels.Where(track => track != channel))
                {
                    var untouched = animation.Clips[clipIndex].Channels.Single(track => track.Node == old.Node && track.Path == old.Path);
                    if (!untouched.Values.SequenceEqual(old.Values) || !untouched.Times.SequenceEqual(old.Times) || untouched.Step != old.Step)
                        throw new InvalidOperationException("An unrelated animation channel was modified.");
                }
            }
        }

        Point3D[] RigPositions() => rigAnimatedGeometry.SelectMany(mesh => mesh.Positions).ToArray();
    }
}
