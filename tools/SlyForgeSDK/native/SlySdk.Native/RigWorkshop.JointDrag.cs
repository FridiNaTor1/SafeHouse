using System.Globalization;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media.Media3D;
using System.Windows.Shapes;
using HelixToolkit.Wpf;
using PathKind = SlySdk.Native.GltfAnimation.ChannelPath;
using Vector4 = System.Numerics.Vector4;

namespace SlySdk.Native;

public partial class RigWorkshop
{
    // Translation is expressed in the parent frame, before the joint's own
    // rotation and scale. Snapshot the camera plane and the animated parent
    // once per gesture so repeated mouse events do not accumulate drift.
    private sealed record JointDrag(Point Pointer, Point Origin, Vector3D Right, Vector3D Down,
        Matrix3D Parent, Matrix3D Inverse, Vector3D Perspective, Vector3D DepthGradient,
        double At, double PreviousTime, PathKind PreviousPath, Vector4 Start, bool WasPending, int Mode)
    {
        public JointTurn? Turn { get; init; }
        public bool Moved;
        public Point Latest = Pointer;
        public Point ScaleAnchor = Pointer;
        public Vector Baseline;
        public bool Fine;
        public Vector4 Value = Start;
    }

    private JointDrag? jointDrag;
    private Button moveAxis = null!;
    private object? cameraTip;

    private void InitJointDrag()
    {
        cameraTip = View.ToolTip;
        MoveRotate.Content = T("Draai · R","Rotate · R");
        MoveRotate.ToolTip = T("Sleep een gewricht om zijn directe ouder te draaien. De hele tak draait mee. Alleen de ouder krijgt rotatiesleutels. R wisselt terug naar Vrij.",
            "Drag a joint to rotate its direct parent. The entire branch follows. Only its parent gets rotation keys. R switches back to Free.");
        AutomationProperties.SetName(MoveRotate,T("Draai bovenliggend bot","Rotate parent joint"));
        AutomationProperties.SetAcceleratorKey(MoveRotate,"R");
        MovePlane.Content = T("Vrij", "Free");
        MovePlane.ToolTip = T("Sleep een punt in het cameravlak. Shift verfijnt de beweging.",
            "Drag a point in the camera plane. Hold Shift for finer movement.");
        foreach (var (button, axis) in new[] { (MoveX, "X"), (MoveY, "Y"), (MoveZ, "Z") })
        {
            var label = T($"Sleep langs de lokale {axis}-as", $"Drag along the local {axis} axis");
            button.ToolTip = label + "  ·  " + axis;
            AutomationProperties.SetName(button, label);
        }
        SetMoveAxis(MovePlane);
        View.PreviewMouseMove += MoveJointPointer;
        View.PreviewMouseLeftButtonUp += ReleaseJointPointer;
        View.LostMouseCapture += (_, _) =>
        {
            if (jointDrag != null && !View.IsMouseCaptured) Guard(() => EndJointDrag(cancel:true));
        };
        View.PreviewMouseWheel += (_, e) => { if (jointDrag != null) e.Handled = true; };
        View.PreviewMouseDown += (_, e) => { if (jointDrag != null && e.ChangedButton != MouseButton.Left) e.Handled = true; };
        View.MouseLeave += (_, _) => { if (jointDrag == null) HoverJoint(null); };
        Deactivated += (_, _) => { if (jointDrag != null) Guard(() => EndJointDrag(cancel:true)); };
    }

    private void UpdateMoveTools()
    {
        var readOnly = ReadOnlyMotion;
        MoveTools.Visibility = readOnly ? Visibility.Collapsed : Visibility.Visible;
        MoveTools.IsEnabled = ShowRig.IsChecked == true;
        CameraHelp.Visibility = ActualWidth >= 985 || readOnly ? Visibility.Visible : Visibility.Collapsed;
        CameraHelp.Text = readOnly ? T("Alleen bekijken  ·  Spatie om af te spelen", "Preview only  ·  Space to play")
            : ActualWidth < 1140 ? T("I  ·  Sleutel", "I  ·  Set key")
            : T("Shift  ·  Fijn   I  ·  Sleutel   Esc  ·  Annuleren", "Shift  ·  Fine   I  ·  Set key   Esc  ·  Cancel");
    }

    private void SetMoveAxis(Button button)
    {
        moveAxis = button;
        foreach (var axis in new[] { MovePlane, MoveX, MoveY, MoveZ, MoveRotate })
            axis.Tag = button == axis ? "active" : null;
    }

    private void ChooseMoveAxis(object sender, RoutedEventArgs e)
    {
        if (jointDrag != null) return;
        SetMoveAxis(sender == moveAxis ? MovePlane : (Button)sender);
        if (moveAxis == MoveRotate)
            Note(T("Sleep een uiteinde. De ouder draait en de hele tak volgt. Shift verfijnt de beweging.",
                "Drag an endpoint. Its parent rotates and the entire branch follows. Hold Shift to fine-tune."));
        Timeline.Focus();
    }

    private bool JointDragKey(KeyEventArgs e)
    {
        if (LibraryPanel.IsVisible || exportingMotion != null) return false;
        if (e.Key == Key.Escape && jointDrag != null)
        {
            Guard(() => EndJointDrag(cancel:true));
            return true;
        }
        if (e.Key == Key.Escape && pending && !Timeline.IsMouseCaptured)
        {
            pending = false;
            Guard(() => Seek(time, kind));
            Timeline.Focus();
            Note(T("Voorbeeld geannuleerd.", "Preview cancelled."));
            return true;
        }
        if (jointDrag?.Turn != null) return true;
        if (e.Key == Key.R && jointDrag == null && !Timeline.IsMouseCaptured && MoveRotate.IsVisible &&
            MoveRotate.IsEnabled && Keyboard.Modifiers == ModifierKeys.None &&
            Keyboard.FocusedElement is not (TextBox or ComboBox))
        {
            if (!e.IsRepeat) ChooseMoveAxis(MoveRotate,e);
            return true;
        }
        if ((jointDrag != null || Keyboard.FocusedElement is not (TextBox or ComboBox)) &&
            !ReadOnlyMotion && Keyboard.Modifiers is ModifierKeys.None or ModifierKeys.Shift &&
            e.Key is Key.X or Key.Y or Key.Z)
        {
            if (!e.IsRepeat)
            {
                var axis = e.Key == Key.X ? MoveX : e.Key == Key.Y ? MoveY : MoveZ;
                SetMoveAxis(axis == moveAxis ? MovePlane : axis);
                if (jointDrag != null) Guard(() => MoveJointTo(jointDrag.Latest, Keyboard.Modifiers));
            }
            return true;
        }
        // While captured no timeline, clip or history operation may replace the document.
        return jointDrag != null;
    }

    private Ellipse? HandleAt(Point pointer)
    {
        if (ShowRig.IsChecked != true || Overlay.Visibility != Visibility.Visible) return null;
        Ellipse? nearest = null;
        double best = double.PositiveInfinity;
        foreach (var marker in handles)
        {
            if (marker.Visibility != Visibility.Visible) continue;
            var center = new Point(Canvas.GetLeft(marker) + marker.Width * .5, Canvas.GetTop(marker) + marker.Height * .5);
            var radius = marker.Width * .5 + 2;
            var distance = (pointer - center).LengthSquared;
            if (distance > radius * radius || distance > best ||
                distance == best && nearest != null && Panel.GetZIndex(marker) <= Panel.GetZIndex(nearest)) continue;
            nearest = marker;
            best = distance;
        }
        return nearest;
    }

    private void HoverJoint(Ellipse? handle)
    {
        bool editable = handle?.Tag is RigWorkshopDocument.Bone bone && CanEditMotionNode(bone.Id);
        View.Cursor = handle == null ? null : editable ? Cursors.SizeAll : Cursors.Hand;
        View.ToolTip = handle == null ? cameraTip : !editable ? handle.ToolTip :
            handle.ToolTip + (moveAxis == MoveRotate
                ? T("  ·  Sleep om de ouder te draaien","  ·  Drag to rotate the parent")
                : T("  ·  Sleep om te verplaatsen", "  ·  Drag to move"));
    }

    private void MoveJointPointer(object sender, MouseEventArgs e)
    {
        var pointer = e.GetPosition(View.Viewport);
        if (jointDrag == null)
        {
            if (e.LeftButton == MouseButtonState.Released && e.RightButton == MouseButtonState.Released &&
                e.MiddleButton == MouseButtonState.Released) HoverJoint(HandleAt(pointer));
            return;
        }
        e.Handled = true;
        Guard(() => MoveJointTo(pointer, Keyboard.Modifiers));
    }

    private void ReleaseJointPointer(object sender, MouseButtonEventArgs e)
    {
        if (jointDrag == null) return;
        e.Handled = true;
        Guard(() =>
        {
            try { MoveJointTo(e.GetPosition(View.Viewport), Keyboard.Modifiers); }
            catch { EndJointDrag(cancel:true); throw; }
            EndJointDrag(cancel:false);
        });
    }

    // The smoke uses the same projected hit test and moves without taking over
    // the desktop mouse. Normal input always captures until release or Escape.
    internal bool BeginJointDrag(Point point, bool capture = true)
    {
        if (jointDrag != null || HandleAt(point)?.Tag is not RigWorkshopDocument.Bone clicked ||
            View.Viewport is not { } view || View.Camera is not { } camera) return false;
        Stop();
        bool turning = moveAxis == MoveRotate;
        if (pending && AutoKey.IsChecked != true && (turning || clicked.Id != node || kind != PathKind.Translation))
        {
            Note(T("Leg je voorbeeld eerst vast met I of annuleer met Esc.",
                "Set the pending preview with I or cancel it with Esc."));
            return true;
        }
        AutoCommit();
        var tip = doc.Bones.Single(b => b.Id == clicked.Id);
        var target = turning ? TurnPivot(tip) : tip;
        if (target == null)
        {
            Note(T("Kies een gewricht met een rechtstreeks verbonden, bewerkbaar ouderbot.",
                "Choose a joint with a directly connected, editable parent joint."),true);
            return true;
        }
        PickBone(tip);
        Timeline.Focus();
        if (ReadOnlyMotion || frame == null) return true;
        var path = turning ? PathKind.Rotation : PathKind.Translation;
        var track = ActiveMotion.Channels.FirstOrDefault(c => c.Node == target.Id && c.Path == path);
        double at = time;
        if (!pending && Snap.IsChecked == true && at != ActiveMotion.Duration &&
            (track == null || Array.BinarySearch(track.Times, at) < 0))
            at = Math.Clamp((double)(float)(Math.Round(at * Timeline.Fps) / Timeline.Fps), 0, ActiveMotion.Duration);
        var pose = at == time ? frame : doc.Animation.Sample(ActiveMotion, at, transformsOnly:true);
        var parentIndex = doc.Animation.ParentOf(target.Id);
        var parent = parentIndex < 0 ? Matrix3D.Identity : pose.WorldTransforms[parentIndex];
        if (!parent.HasInverse)
        {
            Note(T("Verplaatsen kan niet met een ingeklapte bovenliggende as.",
                "Cannot move this joint while a parent axis is collapsed."), true);
            return true;
        }
        var inverse = parent;
        inverse.Invert();
        var turn = turning ? StartTurn(target,tip,pose,parent,camera) : null;
        if (turning && turn == null) return true;
        var center = pose.WorldTransforms[tip.Id].Transform(new Point3D());
        var look = camera.LookDirection;
        var depth = Vector3D.DotProduct(center - camera.Position, look);
        if (!double.IsFinite(depth) || depth <= 0 ||
            view.UnProject(point, center, look) is not { } anchor ||
            view.UnProject(point + new Vector(1, 0), center, look) is not { } alongX ||
            view.UnProject(point + new Vector(0, 1), center, look) is not { } alongY) return true;
        var right = alongX - anchor;
        var down = alongY - anchor;
        if (!(right.LengthSquared > 0 && down.LengthSquared > 0)) return true;
        var value = pending ? ReadValue() : track?.At(at) ?? doc.Rest(target.Id,path);
        var gradient = camera is PerspectiveCamera ? look / depth : new Vector3D();
        var origin = view.Point3DtoPoint2D(center);
        if (capture && !View.CaptureMouse()) return true;
        jointDrag = new(point, origin, right, down, parent, inverse, center - camera.Position, gradient,
            at, time, kind, value, pending, Mode.SelectedIndex) { Turn = turn };
        View.Cursor = Cursors.SizeAll;
        View.ToolTip = null;
        return true;
    }

    private Vector3D JointOffset(JointDrag drag, Vector offset)
    {
        if (moveAxis == MovePlane)
            return drag.Inverse.Transform(drag.Right * offset.X + drag.Down * offset.Y);
        var axis = moveAxis == MoveX ? new Vector3D(1, 0, 0) : moveAxis == MoveY ? new Vector3D(0, 1, 0) : new Vector3D(0, 0, 1);
        var world = drag.Parent.Transform(axis);
        // Project the local axis at the grab point. If it faces the camera the
        // projected direction is ambiguous, so vertical travel controls depth.
        var depthChange = Vector3D.DotProduct(world, drag.DepthGradient);
        var tangent = world - drag.Perspective * depthChange;
        var projected = new Vector(Vector3D.DotProduct(tangent, drag.Right) / drag.Right.LengthSquared,
            Vector3D.DotProduct(tangent, drag.Down) / drag.Down.LengthSquared);
        if (projected.LengthSquared * drag.Right.LengthSquared < .025 * world.LengthSquared)
        {
            double travel = -offset.Y * drag.Down.Length / world.Length;
            return axis * (travel * depthChange < -.95 ? -.95 / depthChange : travel);
        }
        // A perspective camera divides projected travel by the new depth.
        // Invert it so the constrained handle stays under the cursor. Bound
        // travel before reaching the vanishing point or crossing the camera.
        var along = Vector.Multiply(projected, offset) / projected.LengthSquared;
        if (along * depthChange >= .90) return axis * (9 / depthChange);
        return axis * (along / (1 - along * depthChange));
    }

    internal void MoveJointTo(Point point, ModifierKeys modifiers = ModifierKeys.None)
    {
        if (jointDrag is not { } drag) return;
        var fine = (modifiers & ModifierKeys.Shift) != 0;
        if (drag.Fine != fine)
        {
            // Switching precision mid-gesture must not rescale earlier travel.
            drag.Baseline += (drag.Latest - drag.ScaleAnchor) * (drag.Fine ? .1 : 1);
            drag.ScaleAnchor = drag.Latest;
            drag.Fine = fine;
        }
        drag.Latest = point;
        var offset = point - drag.Pointer;
        if (!drag.Moved && Math.Abs(offset.X) < SystemParameters.MinimumHorizontalDragDistance &&
            Math.Abs(offset.Y) < SystemParameters.MinimumVerticalDragDistance) return;
        if (!drag.Moved)
        {
            drag.Moved = true;
            if (drag.Turn is { } turn)
            {
                PickBone(turn.Pivot);
                if (node != turn.Pivot.Id || ReadOnlyMotion) { EndJointDrag(cancel:true); return; }
                Seek(drag.At,PathKind.Rotation);
            }
            else if (!drag.WasPending) Seek(drag.At, PathKind.Translation);
        }
        offset = drag.Baseline + (point - drag.ScaleAnchor) * (drag.Fine ? .1 : 1);
        Vector4 value;
        if (drag.Turn is { } arm) value = TurnValue(drag,arm,offset);
        else
        {
            var delta = JointOffset(drag, offset);
            value = drag.Start + new Vector4((float)delta.X, (float)delta.Y, (float)delta.Z, 0);
        }
        if (!float.IsFinite(value.LengthSquared())) { EndJointDrag(cancel:true); return; }
        if (drag.Value == value) return;
        drag.Value = value;
        if (drag.Turn != null) PreviewTurn(value);
        else PreviewTranslation(value);
        if (frame == null) return;
        var target = View.Viewport.Point3DtoPoint2D(frame.WorldTransforms[drag.Turn?.Tip.Id ?? node].Transform(new Point3D()));
        if (double.IsFinite(target.X) && double.IsFinite(target.Y))
        {
            MoveTrail.X1 = drag.Origin.X;
            MoveTrail.Y1 = drag.Origin.Y;
            MoveTrail.X2 = target.X;
            MoveTrail.Y2 = target.Y;
            MoveTrail.Visibility = Visibility.Visible;
        }
        if (drag.Turn != null)
        {
            var angles = RigWorkshopDocument.Degrees(value);
            MoveValues.Text = $"{MoveRotate.Content} · {time:0.000} s\nX {angles.X:0.#}°  Y {angles.Y:0.#}°  Z {angles.Z:0.#}°";
        }
        else
        {
            var label = moveAxis == MovePlane ? MovePlane.Content : moveAxis == MoveX ? "X" : moveAxis == MoveY ? "Y" : "Z";
            MoveValues.Text = $"{label} · {time:0.000} s\nX {value.X:0.####}  Y {value.Y:0.####}  Z {value.Z:0.####}";
        }
        MoveReadout.Visibility = Visibility.Visible;
        Note(AutoKey.IsChecked == true
            ? Timeline.KeyRadius > 0
                ? T($"Laat los voor een zachte overgang van ±{Timeline.KeyRadius*1000:0} ms  ·  Esc annuleert",
                    $"Release to blend over ±{Timeline.KeyRadius*1000:0} ms  ·  Esc cancels")
                : drag.Turn != null
                    ? T("Laat los voor één rotatiesleutel op de ouder  ·  Esc annuleert","Release for one parent rotation key  ·  Esc cancels")
                    : T("Laat los om één positiesleutel te plaatsen  ·  Esc annuleert", "Release to set one position key  ·  Esc cancels")
            : T("Voorbeeld  ·  Druk na het loslaten op I voor een sleutel of op Esc om te annuleren.",
                "Preview  ·  After release press I to set a key or Esc to cancel."));
    }

    private void PreviewTranslation(Vector4 value)
    {
        syncing = true;
        try
        {
            AxisX.Text = value.X.ToString("R", CultureInfo.CurrentCulture);
            AxisY.Text = value.Y.ToString("R", CultureInfo.CurrentCulture);
            AxisZ.Text = value.Z.ToString("R", CultureInfo.CurrentCulture);
            pending = true;
        }
        finally { syncing = false; }
        Render(value);
    }

    internal void EndJointDrag(bool cancel)
    {
        if (jointDrag is not { } drag) return;
        jointDrag = null;
        if (View.IsMouseCaptured) View.ReleaseMouseCapture();
        HoverJoint(null);
        MoveTrail.Visibility = MoveReadout.Visibility = Visibility.Collapsed;
        if (!drag.Moved) return;
        if (cancel || drag.Value == drag.Start)
        {
            pending = false;
            if (drag.Turn != null) PickBone(drag.Turn.Tip);
            Seek(drag.PreviousTime, drag.PreviousPath);
            if (drag.WasPending)
            {
                syncing = true;
                try { Mode.SelectedIndex = drag.Mode; }
                finally { syncing = false; }
                PreviewTranslation(drag.Start);
            }
            Note(drag.Turn != null ? T("Draaiing geannuleerd.","Rotation cancelled.")
                : T("Verplaatsing geannuleerd.", "Move cancelled."));
        }
        else if (AutoKey.IsChecked == true) SetKey();
        else
        {
            KeyValue.BringIntoView();
            Note(drag.Turn != null
                ? T("Voorbeeld  ·  I plaatst de rotatiesleutel  ·  Esc herstelt de pose",
                    "Preview  ·  I sets the rotation key  ·  Esc restores the pose")
                : T("Voorbeeld  ·  I plaatst de positiesleutel  ·  Esc herstelt de pose",
                    "Preview  ·  I sets the position key  ·  Esc restores the pose"));
        }
    }
}
