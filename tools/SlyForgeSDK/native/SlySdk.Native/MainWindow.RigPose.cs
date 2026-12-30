using System.Numerics;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Media.Media3D;
using System.Windows.Shapes;
using HelixToolkit.Wpf;
using Quaternion = System.Numerics.Quaternion;

namespace SlySdk.Native;

public partial class MainWindow
{
    private sealed record PoseGesture(GltfAnimation.Channel Track, float Time, int Axis, double Start, Vector4 Original)
    {
        public Vector4 Value = Original;
    }
    private PoseGesture? poseGesture;

    private void InitJointMap(object sender, RoutedEventArgs e)
    {
        Viewport.CameraChanged -= ResizeJointMap;
        Viewport.CameraChanged += ResizeJointMap;
        RefreshJointMap();
    }

    private void ResizeJointMap(object sender, EventArgs e) => RefreshJointMap();

    private void RefreshJointMap()
    {
        if (RigJointMap == null || RigPoseBar == null || !RigJointMap.IsLoaded) return;
        var active = InAnimationWorkspace && RigFlag.IsChecked == true && rigPreview != null && rigAnimationTimer?.IsEnabled != true;
        RigJointMap.Visibility = RigPoseBar.Visibility = active ? Visibility.Visible : Visibility.Collapsed;
        if (!active || Viewport.Viewport is not { ActualWidth: > 1, ActualHeight: > 1 } view || Viewport.Camera is not { } camera) return;
        var rig = rigPreview!;
        var selectedNode = (RigJoints.SelectedItem as GltfRig.Joint)?.Node;
        var animated = rigAnimationClip?.Channels.Select(c => c.Node).ToHashSet();
        var joints = rig.Joints.Where(j => (RigControlsFlag.IsChecked == true || rig.DeformerChain == null ||
            rig.DeformerChain.Contains(j.Node) || j.Node == selectedNode)
            && Vector3D.DotProduct(RigJointPosition(j) - camera.Position, camera.LookDirection) > 0).ToArray();
        // Keep the 2D handles visible over the mesh, including joints beneath the skin.
        var points = view.Point3DtoPoint2D(joints.Select(RigJointPosition));
        int count = 0;
        foreach (var (joint, point) in joints.Zip(points))
        {
            if (!double.IsFinite(point.X) || !double.IsFinite(point.Y) ||
                point.X < 0 || point.Y < 0 || point.X > view.ActualWidth || point.Y > view.ActualHeight) continue;
            if (count == RigJointMap.Children.Count)
            {
                var dot = new Ellipse { Stroke = Brushes.Black, StrokeThickness = 1, Cursor = Cursors.Hand };
                dot.MouseLeftButtonDown += ClickRigDot;
                ToolTipService.SetInitialShowDelay(dot, 100);
                RigJointMap.Children.Add(dot);
            }
            var marker = (Ellipse)RigJointMap.Children[count++];
            var keyed = animated?.Contains(joint.Node) == true;
            var selected = joint.Node == selectedNode;
            marker.Tag = joint;
            marker.ToolTip = joint.Label + (keyed ? T(" · met sleutels", " · keyed") : "");
            marker.Width = marker.Height = selected ? 12 : keyed ? 9 : 6;
            marker.Fill = selected ? Brushes.Cyan : keyed ? Brushes.Gold : Brushes.LightSlateGray;
            Panel.SetZIndex(marker, selected ? 2 : keyed ? 1 : 0);
            Canvas.SetLeft(marker, point.X - marker.Width / 2);
            Canvas.SetTop(marker, point.Y - marker.Height / 2);
        }
        if (count < RigJointMap.Children.Count) RigJointMap.Children.RemoveRange(count, RigJointMap.Children.Count - count);
        var editable = CanPoseJoint;
        RigAxisTools.Visibility = editable ? Visibility.Visible : Visibility.Collapsed;
        if (poseGesture != null) return;
        RigPickTip.Text = editable
            ? TrackLabel(rigKeyTrack!.Path).Split(" · ")[0] + T(" · sleep een as", " · drag an axis")
            : ActiveRigPose != null ? ShortcutTip("F5 · vaste pose met Sly’s besturing", "F5 · fixed pose with Sly’s controls")
            : rigAnimationClip == null ? T("Klik op een bot · ruststand", "Pick a joint · bind pose")
            : T("Klik op een geel bot met sleutels", "Pick a yellow joint with keys");
        RigAxisTools.ToolTip = T("Sleep horizontaal voor een lokale aanpassing op de afspeelkop. Shift werkt fijner. Esc annuleert.",
            "Drag horizontally to set a local key at the playhead. Hold Shift for precision. Esc cancels.");
    }

    private bool CanPoseJoint => rigAnimationClip != null && rigKeyTrack is { Times.Length: < MaxEditableRigKeys } track
        && RigJoints.SelectedItem is GltfRig.Joint joint && joint.Node == track.Node && RigTranslationKeyChoices.SelectedIndex >= 0;

    private void ClickRigDot(object sender, MouseButtonEventArgs e)
    {
        if (sender is not Ellipse { Tag: GltfRig.Joint joint }) return;
        e.Handled = true;
        RigJoints.SelectedItem = joint;
        RigJoints.ScrollIntoView(joint);
    }

    private void StartPoseAxis(object sender, MouseButtonEventArgs e)
    {
        if (e.OriginalSource is not TextBlock { Tag: string tag } || !CanPoseJoint || !int.TryParse(tag, out var axis)) return;
        RigAxisTools.Focus();
        if (!RigAxisTools.CaptureMouse()) return;
        e.Handled = true;
        StartPose(axis, e.GetPosition(RigJointMap).X);
    }

    private void StartPose(int axis, double x)
    {
        var time = SnapRigTime(RigScrub.Value);
        poseGesture = new PoseGesture(rigKeyTrack!, time, axis, x, rigKeyTrack!.At(time));
    }

    private void DragPoseAxis(object sender, MouseEventArgs e)
    {
        if (poseGesture == null) return;
        if (e.LeftButton != MouseButtonState.Pressed) { FinishPose(false); return; }
        e.Handled = true;
        try { PreviewPose(e.GetPosition(RigJointMap).X, Keyboard.Modifiers.HasFlag(ModifierKeys.Shift)); }
        catch (Exception issue) when (RigPreviewError(issue)) { FinishPose(false); Log(issue.Message, true); }
    }

    private void PreviewPose(double x, bool precise)
    {
        var drag = poseGesture!;
        if (!ReferenceEquals(drag.Track, rigKeyTrack) || !CanPoseJoint) { FinishPose(false); return; }
        float dx = (float)(x - drag.Start) * (precise ? .1f : 1f);
        var v = drag.Original;
        string delta;
        switch (drag.Track.Path)
        {
            case GltfAnimation.ChannelPath.Rotation:
                var axis = drag.Axis switch { 0 => Vector3.UnitX, 1 => Vector3.UnitY, _ => Vector3.UnitZ };
                var step = Quaternion.CreateFromAxisAngle(axis, dx * MathF.PI / 360);
                var rotation = Quaternion.Normalize(new Quaternion(v.X, v.Y, v.Z, v.W) * step);
                v = new Vector4(rotation.X, rotation.Y, rotation.Z, rotation.W);
                delta = $"{dx * .5:+0.0;-0.0;0}°";
                break;
            case GltfAnimation.ChannelPath.Translation:
                v[drag.Axis] += dx * .002f;
                delta = $"{v[drag.Axis]:0.000} m";
                break;
            default:
                v[drag.Axis] *= Math.Clamp(1 + dx * .005f, .01f, 10f);
                delta = $"{v[drag.Axis]:0.000}×";
                break;
        }
        // Preview against the original channel. Never rewrite a project GLB on mouse move.
        drag.Value = dx == 0 ? drag.Original : v;
        rigAnimationPose = rigAnimation!.Sample(rigAnimationClip!, drag.Time, drag.Track, drag.Value);
        ApplyRigAnimationVisual();
        ShowRigLines(this, new RoutedEventArgs());
        RigPickTip.Text = $"{"XYZ"[drag.Axis]}  {delta}  ·  {drag.Time:F3} s";
    }

    private void ReleasePoseAxis(object sender, MouseButtonEventArgs e)
    {
        if (poseGesture == null) return;
        e.Handled = true;
        FinishPose(true);
    }

    private void KeyPoseAxis(object sender, KeyEventArgs e)
    {
        if (e.Key != Key.Escape || poseGesture == null) return;
        e.Handled = true;
        FinishPose(false);
    }

    private void CancelPoseAxis(object sender, MouseEventArgs e) => FinishPose(false);

    private void FinishPose(bool commit)
    {
        if (poseGesture is not { } drag) return;
        poseGesture = null;
        if (RigAxisTools.IsMouseCaptured) RigAxisTools.ReleaseMouseCapture();
        if (!ReferenceEquals(drag.Track, rigKeyTrack)) return;
        TryRigSample(RigScrub.Value);
        if (commit && drag.Value != drag.Original && CanPoseJoint)
            Try(() => SaveRigKey(drag.Value, drag.Time));
    }
}
