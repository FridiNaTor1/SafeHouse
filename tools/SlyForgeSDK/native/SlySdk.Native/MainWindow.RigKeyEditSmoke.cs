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
        var originalTile = AssetTiles.Items.Cast<BrowserItem>().Single(item => item.Value == source.Value);
        AssetTiles.SelectedItem = originalTile;
        await pendingMotionIndex;
        if (!NativeCharacter(originalTile)) throw new InvalidOperationException("The selected source lost its actor identity.");
        // This regression exercises project track persistence. The native input now opens
        // a mod dialog, so prepare the private project fixture before applying a key.
        StoreModelEdit(originalTile,ReadPortableModel(originalTile));
        if (AssetTiles.SelectedItem is not BrowserItem { FromProject:true })
            throw new InvalidOperationException("The private project motion fixture was not selected.");
        var clipOrdinal = Array.IndexOf(rigPreview?.Clips ?? [], "PAL_Sly_ASEG307");
        if (clipOrdinal < 0) throw new InvalidOperationException("The original low-input run clip is missing.");
        SelectRigClipOrdinal(clipOrdinal);

        var choices = FindName("RigTranslationKeyChoices") as ComboBox
            ?? throw new InvalidOperationException("The translation key selector is missing.");
        var position = (TextBox)FindName("RigKeyX");
        var save = (Button)FindName("RigApplyKey");
        var restore = (Button)FindName("RigRestoreKey");
        var originalAnimation = rigAnimation!;
        var clip = originalAnimation.Clips[clipOrdinal];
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
        SelectRigClipOrdinal(clipOrdinal);
        CheckTrack(rigAnimation!, expected);
        RigJoints.SelectedItem = rigPreview!.Joints.Single(joint => joint.Node == channel.Node);
        choices.SelectedIndex = ordinal;
        if (!restore.IsEnabled) throw new InvalidOperationException("The original key is unavailable after reopening the project.");
        restore.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        CheckTrack(rigAnimation!, before);

        var rotation = clip.Channels.First(track => track.Path == GltfAnimation.ChannelPath.Rotation
            && track.Times.Length > 2 && rigPreview!.Joints.Any(joint => joint.Node == track.Node));
        RigJoints.SelectedItem = rigPreview!.Joints.Single(joint => joint.Node == rotation.Node);
        RigTrackChoices.SelectedItem = RigTrackChoices.Items.OfType<RigTrackChoice>()
            .Single(item => item.Track.Path == GltfAnimation.ChannelPath.Rotation);
        var insertAt = (float)((rotation.Times[0] + rotation.Times[1]) * 0.5);
        SetRigScrub(insertAt);
        TryRigSample(insertAt);
        var beforePose = rigAnimationPose!.WorldTransforms[rotation.Node];
        var authoredRotation = Vector4.Normalize(new Vector4(0, 0, 1, 1));
        RigKeyX.Text = RigKeyY.Text = "0";
        RigKeyZ.Text = RigKeyW.Text = "1";
        RigInsertKey.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        if (rigAnimationPose!.WorldTransforms[rotation.Node] == beforePose || RigScrub.Value != insertAt)
            throw new InvalidOperationException("Inserting a rotation key did not update the pose at the playhead.");
        var rotationCopy = (BrowserItem)AssetTiles.SelectedItem;
        var rotationPath = Path.Combine(output, "sly-pal-rotation-key.slyn");
        WriteRigModel(Path.Combine(output, "sly-pal-rotation-key.glb"), rotationCopy);
        WriteProject(rotationPath, false);
        await Capture(Path.Combine(output, "sly-pal-rotation-editor.png"));
        Open(rotationPath);
        Show("assets");
        AssetSource.SelectedIndex = 0;
        AssetTiles.SelectedItem = AssetTiles.Items.Cast<BrowserItem>().Single(item => item.Value == rotationCopy.Value);
        SelectRigClipOrdinal(clipOrdinal);
        var result = rigAnimation!.Clips[clipOrdinal].Channels.Single(track => track.Node == rotation.Node && track.Path == rotation.Path);
        var added = Array.BinarySearch(result.Times, (double)insertAt);
        if (added < 0 || result.Times.Length != rotation.Times.Length + 1
            || Vector4.Distance(result.Values[added], authoredRotation) > .0001f
            || result.OriginalValues is null || Vector4.Distance(result.OriginalValues[added], rotation.At(insertAt)) > .0001f
            || !result.Times.Where((_, index) => index != added).SequenceEqual(rotation.Times)
            || !result.Values.Where((_, index) => index != added).Zip(rotation.Values).All(pair => Vector4.Distance(pair.First, pair.Second) < .0001f)
            || !SHA256.HashData(File.ReadAllBytes(source.Value)).AsSpan().SequenceEqual(originalHash))
            throw new InvalidOperationException("The rotation edit did not round-trip independently from the original rig.");

        OpenRigWorkspace(animate: true);
        RigJoints.SelectedItem = rigPreview!.Joints.Single(joint => joint.Node == rotation.Node);
        RigTrackChoices.SelectedItem = RigTrackChoices.Items.OfType<RigTrackChoice>()
            .Single(item => item.Track.Path == rotation.Path);
        RigTranslationKeyChoices.SelectedIndex = added;
        await Capture(Path.Combine(output, "rig-track.png"));
        if (!RigTrackStrip.IsVisible || RigStrip.Keys.Length != result.Times.Length || RigStrip.Selected != added
            || !RigAnimatedJoint.HasItems || !RigStripChannel.HasItems || RigStrip.ActualWidth < 240 ||
            RigTrackStrip.ActualHeight < 60 || Viewport.ActualHeight < 120)
            throw new InvalidOperationException("The selected rotation channel is missing from the timeline.");
        var movedTime = (float)((rotation.Times[0] + insertAt) * .5);
        var beforeMove = project!.Entries[rotationCopy.Value];
        ChangeRigTrack(movedTime, (bytes, index) => GltfAnimationKeyEdit.MoveKey(bytes, index, result, added, movedTime));
        if (RigStrip.Keys[added] != movedTime || rigKeyTrack!.Values[added] != result.Values[added] || !RigUndoKey.IsEnabled)
            throw new InvalidOperationException("Retiming changed the wrong key or lost the history.");
        var afterMove = project!.Entries[rotationCopy.Value];
        UndoRigKey(this, new RoutedEventArgs());
        if (!beforeMove.SequenceEqual(project.Entries[rotationCopy.Value]) || !RigRedoKey.IsEnabled)
            throw new InvalidOperationException("Undo did not reproduce the original model bytes.");
        RedoRigKey(this, new RoutedEventArgs());
        if (!afterMove.SequenceEqual(project.Entries[rotationCopy.Value]))
            throw new InvalidOperationException("Redo did not reproduce the retimed model bytes.");
        DeleteRigKey(this, new RoutedEventArgs());
        if (!rotation.Times.SequenceEqual(RigStrip.Keys))
            throw new InvalidOperationException("Deleting an inserted key disturbed the original key times.");
        RigScrub.Value = insertAt;
        AddRigSample(this, new RoutedEventArgs());
        if (RigStrip.Keys[added] != insertAt || Vector4.Distance(rigKeyTrack!.Values[added], rotation.At(insertAt)) > .0001f)
            throw new InvalidOperationException("Adding a sampled key disturbed the pose.");
        try
        {
            GltfAnimationKeyEdit.MoveKey(beforeMove, clipOrdinal, result, added, (float)result.Times[added + 1]);
            throw new InvalidOperationException("Overlapping keys were accepted.");
        }
        catch (InvalidDataException) { }
        var oldCount = rigPreview!.Clips.Length;
        var originalValues = rigKeyTrack.Values.ToArray();
        var authoredName = "Custom motion";
        CopyRigClip(authoredName);
        if (rigPreview!.Clips.Length != oldCount + 1 || rigAnimationClip!.Name != authoredName || !rigKeyTrack!.Values.SequenceEqual(originalValues))
            throw new InvalidOperationException("Copying the selected clip changed a sample or failed to select the new clip.");
        SaveRigKey(authoredRotation);
        if (rigKeyTrack!.Values.SequenceEqual(originalValues) || !rigAnimation!.Clips[clipOrdinal].Channels
            .Single(c => c.Node == rotation.Node && c.Path == rotation.Path).Values.SequenceEqual(originalValues))
            throw new InvalidOperationException("An edit to the copied clip affected the original.");
        UndoRigKey(this, new RoutedEventArgs());
        await Capture(Path.Combine(output, "rig-track-after.png"));
        await SmokeJointMap(output, rotationCopy.Value);
        await SmokeRigLibrary(output, oldCount);
        Run("language-en");
        SelectRigClipOrdinal(oldCount);
        RigJoints.SelectedItem = rigPreview!.Joints.Single(joint => joint.Node == rotation.Node);
        Width = MinWidth;
        Height = MinHeight;
        await Capture(Path.Combine(output, "rig-track-en.png"));
        if (!RigLibrary.IsVisible || RigLibraryList.ActualHeight < 110 || Viewport.ActualHeight < 110 ||
            RigTrackStrip.ActualWidth < 340 || RigTimelineTitle.ActualWidth < 100 || RigTimelineTitle.Text != authoredName)
            throw new InvalidOperationException("The compact editor lost the library, pose view, title or timeline.");

        void CheckTrack(GltfAnimation animation, Vector4 value)
        {
            var other = animation.Clips[clipOrdinal].Channels.Single(track => track.Node == channel.Node && track.Path == channel.Path);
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

    private async Task SmokeRigLibrary(string output, int custom)
    {
        if (!RigLibrary.IsVisible || RigLibraryList.SelectedValue is not int id || id != custom || RigFrame.Text.Length == 0)
            throw new InvalidOperationException("The clip library did not follow clip duplication.");
        RigLibrarySource.SelectedIndex = 2;
        if (!RigLibraryList.Items.OfType<RigMotion>().Any(m => m.Ordinal == custom && m.Project))
            throw new InvalidOperationException("The project clip filter lost the duplicate.");
        RigLibrarySource.SelectedIndex = 1;
        RigSearch.Text = "ASEG208";
        if (RigLibraryList.Items.Count != 1 || RigLibraryList.Items[0] is not RigMotion motion || motion.Project)
            throw new InvalidOperationException("An original game clip could not be found by source ID.");
        RigLibraryList.SelectedIndex = 0;
        if (rigAnimationClip?.Name != motion.Name || RigTimelineTitle.Text != motion.Label)
            throw new InvalidOperationException("The library and active pose name disagree.");
        RigSearch.Text = "ASEG308";
        RigLibraryList.SelectedIndex = 0;
        if (RigPoseName.Text != RigTimelineTitle.Text || RigPoseJoint.Text.Length == 0)
            throw new InvalidOperationException("The selected pose and joint are missing in the viewport.");
        foreach (var tag in new[] { "front", "side", "back" })
        {
            RigViews.Children.OfType<Button>().Single(button => button.Tag?.ToString() == tag)
                .RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            var look = Viewport.Camera?.LookDirection ?? throw new InvalidOperationException("No rig camera.");
            if (tag == "front" ? look.X >= 0 : tag == "back" ? look.X <= 0 : look.Z >= 0)
                throw new InvalidOperationException("Wrong viewing direction.");
            if (tag == "front") await Capture(Path.Combine(output, "rig-library-front.png"));
        }
        RigSearch.Clear();
        RigLibrarySource.SelectedIndex = 0;
        RigLibraryList.SelectedValue = custom;
        if (SelectedRigClipOrdinal != custom || !RigTimelineJoint.Text.Contains("XF_"))
            throw new InvalidOperationException("The original and custom clips lost their joint identity.");
    }

    private async Task SmokeJointMap(string output, string asset)
    {
        if (!RigJointMap.IsVisible || RigJointMap.Children.Count < 4)
            throw new InvalidOperationException("The joint picker is missing in the focused workspace.");
        var marker = RigJointMap.Children.OfType<System.Windows.Shapes.Ellipse>().First(dot =>
            dot.Tag is GltfRig.Joint joint && !ReferenceEquals(joint, RigJoints.SelectedItem) &&
            rigAnimationClip!.Channels.Any(c => c.Node == joint.Node && c.Path == GltfAnimation.ChannelPath.Rotation));
        var selected = (GltfRig.Joint)marker.Tag;
        marker.RaiseEvent(new System.Windows.Input.MouseButtonEventArgs(System.Windows.Input.Mouse.PrimaryDevice, 0,
            System.Windows.Input.MouseButton.Left) { RoutedEvent = UIElement.MouseLeftButtonDownEvent });
        if (!ReferenceEquals(RigJoints.SelectedItem, selected) || rigKeyTrack?.Node != selected.Node || !RigAxisTools.IsVisible ||
            rigKeyTrack.Path != GltfAnimation.ChannelPath.Rotation)
            throw new InvalidOperationException("Picking a projected joint did not select its rotation track.");
        var original = project!.Entries[asset];
        var geometry = rigAnimatedGeometry.SelectMany(g => g.Positions).ToArray();
        StartPose(1, 0);
        PreviewPose(60, false);
        if (!ReferenceEquals(project.Entries[asset], original) || geometry.SequenceEqual(rigAnimatedGeometry.SelectMany(g => g.Positions)))
            throw new InvalidOperationException("A pose preview must change the mesh without mutating the GLB.");
        await Capture(Path.Combine(output, "rig-joint-preview.png"));
        FinishPose(false);
        if (!ReferenceEquals(project.Entries[asset], original) || !geometry.SequenceEqual(rigAnimatedGeometry.SelectMany(g => g.Positions)))
            throw new InvalidOperationException("Cancel failed to restore the pose.");
        StartPose(0, 0);
        PreviewPose(45, true);
        var gesture = poseGesture!;
        FinishPose(true);
        var key = Array.BinarySearch(rigKeyTrack!.Times, (double)gesture.Time);
        if (key < 0 || Vector4.Distance(rigKeyTrack.Values[key], gesture.Value) > .0001f || original.SequenceEqual(project.Entries[asset]))
            throw new InvalidOperationException("A projected rotation edit was not saved to the active key.");
        UndoRigKey(this, new RoutedEventArgs());
        if (!original.SequenceEqual(project.Entries[asset])) throw new InvalidOperationException("A pose edit failed to undo.");
    }
}
