using System.Globalization;
using System.IO;
using System.Text.Json.Nodes;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media.Media3D;
using System.Windows.Shapes;
using System.Windows.Threading;
using HelixToolkit.Wpf;
using Path = System.IO.Path;
using PathKind = SlySdk.Native.GltfAnimation.ChannelPath;
using Vector4 = System.Numerics.Vector4;

namespace SlySdk.Native;

public partial class MainWindow
{
    private static Point RigDot(RigWorkshop editor, int node)
    {
        var handle = editor.Overlay.Children.OfType<Ellipse>().Single(h => h.IsVisible &&
            h.Tag is RigWorkshopDocument.Bone bone && bone.Id == node);
        return new(Canvas.GetLeft(handle) + handle.Width / 2, Canvas.GetTop(handle) + handle.Height / 2);
    }

    private static void RigKeyPress(RigWorkshop editor, Key key)
    {
        var press = new KeyEventArgs(Keyboard.PrimaryDevice, PresentationSource.FromVisual(editor)!,
            Environment.TickCount, key) { RoutedEvent = Keyboard.PreviewKeyDownEvent };
        editor.RaiseEvent(press);
        CheckRigSource(press.Handled, "unhandled editor key " + key);
    }

    private static void DragRigPoint(RigWorkshop editor, int node, Vector delta)
    {
        var start = RigDot(editor, node);
        CheckRigSource(editor.BeginJointDrag(start, capture:false) && editor.ActiveNode == node,
            "projected handle hit " + node);
        editor.MoveJointTo(start + delta * .4);
        editor.MoveJointTo(start + delta);
        CheckRigSource(editor.MoveReadout.IsVisible && editor.MoveTrail.IsVisible &&
            editor.Kind.SelectedIndex == (int)PathKind.Translation, "live translation readout");
    }

    private async Task SmokeRigDrag(string output)
    {
        Directory.CreateDirectory(output);
        // Existing generated example, with a rotating parent and non-uniform scale.
        // No physical desktop capture is needed to exercise the WPF projection.
        var generated = RigWorkshopSample.Build();
        var json = GltfMaterialEdit.ReadDocument(generated, out int size);
        json["nodes"]![2]!["scale"] = new JsonArray(1.25f, .85f, 1.15f);
        var fixture = GltfMaterialEdit.WriteDocument(generated, size, json);
        var editor = new RigWorkshop(fixture, "Pose", false, false, CreateSurfaceBrush)
            { Owner = this, ShowInTaskbar = false, Width = 1130, Height = 750 };
        var journal = new List<string>();
        void Verify(bool success, string text)
        {
            CheckRigSource(success, text);
            journal.Add("PASS · " + text);
        }
        try
        {
            editor.Show();
            await Dispatcher.Yield(DispatcherPriority.Background);
            var view = editor.View.Viewport;
            var camera = editor.View.Camera!;
            camera.Position += new Vector3D(.025, -.04, .01);
            var eye = camera.Position;
            var original = editor.Data;
            var source = new RigWorkshopDocument(original);
            var clip = source.Animation.Clips.Single();
            const int elbow = 3;
            const double at = .625;
            var rest = source.Rest(elbow, PathKind.Translation);
            editor.Time.Text = "0,625";
            ClickRigSource(editor.Go);
            var first = RigDot(editor, elbow);
            var delta = new Vector(29, -17);
            DragRigPoint(editor, elbow, delta);
            Verify(editor.Data == original && !editor.Undo.IsEnabled && (RigDot(editor, elbow) - first - delta).Length < .25,
                "live camera-plane motion under a rotated scaled parent before release");
            var precise = new Vector(23, 12);
            editor.MoveJointTo(first + delta + precise, ModifierKeys.Shift);
            Verify((RigDot(editor, elbow) - first - delta - .1 * precise).Length < .25, "Shift refines only subsequent travel");
            CaptureValueForm(editor, output, "rig-drag-preview-nl.png");
            RigKeyPress(editor, Key.Escape);
            Verify(editor.Data == original && !editor.Undo.IsEnabled && (RigDot(editor, elbow) - first).Length < .01 &&
                !editor.MoveReadout.IsVisible, "Escape restores the pose without a key");

            CheckSoftKeys(editor,elbow,at,output,Verify);
            DragRigPoint(editor, elbow, delta);
            editor.EndJointDrag(cancel:false);
            var saved = editor.Data;
            var document = new RigWorkshopDocument(saved);
            var edited = document.Animation.Clips.Single();
            var position = edited.Channels.Single(c => c.Node == elbow && c.Path == PathKind.Translation);
            Verify(position.Times.SequenceEqual([0d, at, 2d]) && position.Values[0] == rest && position.Values[^1] == rest &&
                position.Values[1] != rest && editor.Timeline.Tracks[0]?.Times.Contains(at) == true,
                "release inserts exactly one intermediate translation and preserves endpoints");
            Verify(clip.Channels.All(before => edited.Channels.Any(after => before.Node == after.Node &&
                before.Path == after.Path && before.Times.SequenceEqual(after.Times) && before.Values.SequenceEqual(after.Values))),
                "existing rotation curves preserved");
            Verify(Vector4.Distance(position.At(at / 2), Vector4.Lerp(rest, position.Values[1], .5f)) < .00001,
                "interpolation before the new key");
            var pose = document.Animation.Sample(edited, at);
            var world = pose.WorldTransforms[elbow].Transform(new Point3D());
            Verify((view.Point3DtoPoint2D(world) - first - delta).Length < .25 && camera.Position == eye,
                "saved pose matches the pointer and preserves the camera");
            var prior = source.Animation.Sample(clip, at);
            Verify(pose.Positions.Zip(prior.Positions).Any(parts => parts.First.Zip(parts.Second).Any(pair =>
                (pair.First - pair.Second).Length > .001)), "actual skinned vertices move");
            ClickRigSource(editor.Undo);
            Verify(editor.Data.SequenceEqual(original) && !editor.Undo.IsEnabled, "one undo restores the entire gesture");
            ClickRigSource(editor.Redo);
            Verify(editor.Data.SequenceEqual(saved) && !editor.Redo.IsEnabled, "redo restores the keyed pose");

            editor.AutoKey.IsChecked = false;
            ClickRigSource(editor.MoveX);
            DragRigPoint(editor, elbow, new Vector(34, 3));
            editor.EndJointDrag(cancel:false);
            Verify(editor.Data == saved && !editor.MoveReadout.IsVisible, "manual preview holds until I");
            ClickRigSource(editor.Play);
            Verify(editor.Data == saved && editor.Status.Text.Contains("Esc"), "playback does not commit a manual preview");
            RigKeyPress(editor, Key.I);
            var revised = new RigWorkshopDocument(editor.Data).Animation.Clips.Single().Channels
                .Single(c => c.Path == PathKind.Translation && c.Node == elbow);
            Verify(revised.Times.SequenceEqual(position.Times) && revised.At(at).X != position.At(at).X &&
                revised.At(at).Y == position.At(at).Y && revised.At(at).Z == position.At(at).Z,
                "I updates the existing X component without an extra key");
            editor.AutoKey.IsChecked = true;
            editor.Snap.IsChecked = true;
            editor.Snap.RaiseEvent(new RoutedEventArgs(System.Windows.Controls.Primitives.ButtonBase.ClickEvent));
            editor.Time.Text = "1.013";
            ClickRigSource(editor.Go);
            ClickRigSource(editor.MoveY);
            DragRigPoint(editor, elbow, new Vector(3, -23));
            editor.EndJointDrag(cancel:false);
            Verify(editor.Timeline.Seconds == 1 && editor.Timeline.Tracks[0]!.Times.SequenceEqual([0d, at, 1d, 2d]),
                "30 fps snap on a typed sub-frame time");
            ClickRigSource(editor.MoveZ);
            var beforeZ = editor.Timeline.Tracks[0]!.At(1);
            DragRigPoint(editor, elbow, new Vector(17, 15));
            editor.EndJointDrag(cancel:false);
            var afterZ = editor.Timeline.Tracks[0]!.At(1);
            Verify(beforeZ.X == afterZ.X && beforeZ.Y == afterZ.Y && beforeZ.Z != afterZ.Z,
                "Z constraint and no drift on other axes");
            var target = Path.Combine(output, "rig-drag.glb");
            editor.SaveGlbCopy(target);
            var protectedProject = Path.Combine(output,$"protected-{Guid.NewGuid():N}.slyn");
            var external = Path.ChangeExtension(protectedProject,".glb");
            var revision = ProjectArchive.Create("Preserved","QA","").SaveChecked(protectedProject,null);
            try { editor.SaveGlbCopy(protectedProject); throw new InvalidOperationException("Accepted a project as a GLB."); }
            catch (InvalidDataException) { }
            Verify(ProjectDisk.Matches(protectedProject,revision,false),
                "GLB export never overwrites a project");
            var savedGlb = editor.Data;
            editor.SaveGlbCopy(external);
            File.WriteAllBytes(external,original);
            try { editor.SaveGlbCopy(external); throw new InvalidOperationException("Accepted a stale GLB."); }
            catch (IOException) { }
            Verify(File.ReadAllBytes(external).SequenceEqual(original) && editor.Data == savedGlb,
                "conflicting GLB export preserves external and in-memory edits");
            var reopened = new RigWorkshopDocument(File.ReadAllBytes(target));
            var reopenedClip = reopened.Animation.Clips.Single();
            Verify(reopenedClip.Channels.Single(c => c.Path == PathKind.Translation && c.Node == elbow).At(1) == afterZ,
                "GLB round-trip");
            editor.Time.Text = (at / 2).ToString(CultureInfo.InvariantCulture);
            ClickRigSource(editor.Go);
            var middle = reopened.Animation.Sample(reopenedClip, at / 2).WorldTransforms[elbow].Transform(new Point3D());
            Verify((RigDot(editor, elbow) - view.Point3DtoPoint2D(middle)).Length < .25, "scrub matches saved interpolation");
            var margins = (editor.GroupParts.Margin,editor.GroupParts.Padding,editor.PosePanel.Margin,
                editor.Selection.Margin,editor.KeyValue.Margin,editor.GroupParts.MinHeight,editor.BoneFilter.Margin);
            editor.Width = 800;
            editor.Height = 530;
            await Dispatcher.Yield(DispatcherPriority.Background);
            RigBounds(editor, editor.MovePlane, editor.MoveX, editor.MoveY, editor.MoveZ, editor.Timeline, editor.Play);
            CheckRigCompactSelection(editor);
            CaptureValueForm(editor, output, "rig-drag-keyed-compact-nl.png");
            editor.Status.Text = "Regel 1\nRegel 2";
            await Dispatcher.Yield(DispatcherPriority.Background);
            CheckRigCompactSelection(editor);
            CaptureValueForm(editor, output, "rig-drag-two-lines-nl.png");
            await CheckRigCompactActions(editor);
            editor.Width = 1130;
            editor.Height = 750;
            await Dispatcher.Yield(DispatcherPriority.Background);
            Verify(margins == (editor.GroupParts.Margin,editor.GroupParts.Padding,editor.PosePanel.Margin,
                editor.Selection.Margin,editor.KeyValue.Margin,editor.GroupParts.MinHeight,editor.BoneFilter.Margin) && !editor.MorePose.IsVisible,
                "both compact actions visible and reachable via Tab and scrolling, full layout restored");
        }
        finally { editor.CloseTest(); }

        var plain = new ModelBuilderDocument("Panel", [ModelBuilderDocument.Primitive(ModelBuilderShape.Box, "Panel", 0)]).BuildGlb();
        var rigid = new RigWorkshop(plain, "Panel", false, true, CreateSurfaceBrush)
            { Owner = this, ShowInTaskbar = false, Width = 1010, Height = 694 };
        try
        {
            rigid.Show();
            await Dispatcher.Yield(DispatcherPriority.Background);
            rigid.Time.Text = "0.5";
            ClickRigSource(rigid.Go);
            DragRigPoint(rigid, rigid.ActiveNode, new Vector(22, -9));
            rigid.EndJointDrag(cancel:false);
            Verify(rigid.Hierarchy.Text == "PARTS" && rigid.Timeline.Tracks[0]!.Times.Contains(.5),
                "a rigid object with no skeleton accepts the same gesture");
            await Dispatcher.Yield(DispatcherPriority.Background);
            CheckRigCompactSelection(rigid);
            CaptureValueForm(rigid, output, "rig-drag-object-en.png");
            foreach (var fps in new[] { 24, 30, 60 })
            {
                rigid.Fps.SelectedIndex = Array.IndexOf(new[] { 24, 30, 60 }, fps);
                rigid.Time.Text = "0";
                ClickRigSource(rigid.Go);
                ClickRigSource(rigid.ForwardFrame);
                var tick = (double)(1f / fps);
                Verify(rigid.Timeline.Seconds == tick, $"frame 1 at {fps} fps");
                rigid.AxisX.Text = "0.125";
                rigid.AxisY.Text = "0.12345679";
                rigid.AxisZ.Text = "-1.23500729";
                ClickRigSource(rigid.KeyValue);
                var track = rigid.Timeline.Tracks[0]!;
                ClickRigSource(rigid.Go);
                rigid.AxisX.Text = "0.375";
                ClickRigSource(rigid.KeyValue);
                var updated = rigid.Timeline.Tracks[0]!;
                Verify(rigid.Timeline.Seconds == tick && track.Times.SequenceEqual(updated.Times) &&
                    updated.At(tick) == new Vector4(.375f, .12345679f, -1.23500729f, 0),
                    $"Go then Set key updates the same float key and preserves both other axes at {fps} fps");
            }
        }
        finally { rigid.CloseTest(); }
        await SmokeJointTurn(fixture,output,Verify);
        File.WriteAllLines(Path.Combine(output, "rig-drag-pass.txt"), journal);
    }
}
