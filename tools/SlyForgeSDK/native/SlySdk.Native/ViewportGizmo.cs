using System;
using System.Linq;
using System.Windows;
using System.Windows.Data;
using System.Windows.Input;
using System.Windows.Media.Media3D;
using System.Windows.Threading;
using HelixToolkit.Wpf;

namespace SlySdk.Native;

public sealed class ViewportGizmo : IDisposable
{
    private readonly HelixViewport3D _viewport;
    private readonly CombinedManipulator _visual = new() { CanRotateX = false, CanRotateZ = false };
    private readonly UIElement3D[] _handles;
    private Model3DGroup? _target;
    private Action<Matrix3D>? _commit;
    private Drag? _drag;

    public ViewportGizmo(HelixViewport3D viewport)
    {
        _viewport = viewport;
        _handles = _visual.Children.OfType<UIElement3D>().ToArray();
        foreach (var handle in _handles)
        {
            handle.AddHandler(Mouse.GotMouseCaptureEvent, new MouseEventHandler(BeginDrag), handledEventsToo: true);
            handle.AddHandler(Mouse.LostMouseCaptureEvent, new MouseEventHandler(EndDrag), handledEventsToo: true);
        }
    }

    public bool IsManipulating => _drag is not null;

    public void Attach(Model3DGroup target, Action<Matrix3D> commit)
    {
        ArgumentNullException.ThrowIfNull(target);
        ArgumentNullException.ThrowIfNull(commit);
        if (target.IsFrozen)
            throw new ArgumentException("A gizmo target must be editable.", nameof(target));

        Detach();
        _target = target;
        _commit = commit;
        SizeToTarget(target);
        BindingOperations.SetBinding(_visual, CombinedManipulator.TargetTransformProperty, new Binding(nameof(Model3D.Transform))
        {
            Source = target,
            Mode = BindingMode.TwoWay,
            UpdateSourceTrigger = UpdateSourceTrigger.PropertyChanged
        });
        _viewport.Children.Add(_visual);
    }

    public void Detach()
    {
        var drag = _drag;
        _drag = null;
        _target = null;
        _commit = null;
        foreach (var handle in _handles)
            if (handle.IsMouseCaptured) handle.ReleaseMouseCapture();
        _viewport.Children.Remove(_visual);
        BindingOperations.ClearBinding(_visual, CombinedManipulator.TargetTransformProperty);
        if (drag is not null)
            drag.Target.Transform = new MatrixTransform3D(drag.Before);
    }

    public void Dispose()
    {
        Detach();
        foreach (var handle in _handles)
        {
            handle.RemoveHandler(Mouse.GotMouseCaptureEvent, new MouseEventHandler(BeginDrag));
            handle.RemoveHandler(Mouse.LostMouseCaptureEvent, new MouseEventHandler(EndDrag));
        }
    }

    public static (double X, double Y, double Z, double YawDegrees, double Scale) PlacementFromMatrix(Matrix3D matrix)
    {
        var scale = new Vector3D(matrix.M11, matrix.M12, matrix.M13).Length;
        var yaw = Math.Atan2(matrix.M31, matrix.M11) * 180 / Math.PI;
        return (matrix.OffsetX, matrix.OffsetY, matrix.OffsetZ, yaw, scale);
    }

    private void SizeToTarget(Model3DGroup target)
    {
        var bounds = Rect3D.Empty;
        foreach (var child in target.Children)
            bounds.Union(child.Bounds);
        var center = bounds.IsEmpty ? new Point3D() :
            new Point3D(bounds.X + bounds.SizeX / 2, bounds.Y + bounds.SizeY / 2, bounds.Z + bounds.SizeZ / 2);
        var maximum = bounds.IsEmpty ? 1 : Math.Max(bounds.SizeX, Math.Max(bounds.SizeY, bounds.SizeZ));
        var dimensions = Math.Clamp(maximum, .12, 12);
        // Offset positions the handles without changing Helix's local hit-plane origin.
        _visual.Offset = new Vector3D(center.X, center.Y, center.Z);
        _visual.Pivot = center;
        var ring = _handles.OfType<RotateManipulator>().Single();
        ring.InnerDiameter = Math.Min(ring.Diameter, dimensions * 1.6) * .85;
        _visual.Diameter = dimensions * 1.6;
        ring.InnerDiameter = _visual.Diameter * .88;
        ring.Length = dimensions * .04;
        foreach (var arrow in _handles.OfType<TranslateManipulator>())
        {
            arrow.Length = dimensions * .8;
            arrow.Diameter = dimensions * .07;
        }
    }

    private void BeginDrag(object sender, MouseEventArgs args)
    {
        if (_target is not null && _drag is null && sender is UIElement3D handle)
            _drag = new Drag(_target, handle, _target.Transform.Value);
    }

    private void EndDrag(object sender, MouseEventArgs args)
    {
        if (_drag is not { } drag || !ReferenceEquals(drag.Handle, sender))
            return;

        // Wait for the capture event and the final two-way binding update to finish.
        _viewport.Dispatcher.BeginInvoke(DispatcherPriority.Input, (Action)(() =>
        {
            if (!ReferenceEquals(drag, _drag))
                return;
            _drag = null;
            var after = drag.Target.Transform.Value;
            if (!after.Equals(drag.Before))
                _commit?.Invoke(after);
        }));
    }

    private sealed record Drag(Model3DGroup Target, UIElement3D Handle, Matrix3D Before);
}
