using System.Windows;
using System.Windows.Media.Media3D;
using Vector4 = System.Numerics.Vector4;
using Bone = SlySdk.Native.RigWorkshopDocument.Bone;

namespace SlySdk.Native;

public partial class RigWorkshop
{
    // One segment only. The endpoint remains at its animated local offset.
    // Rotating its direct parent also carries that parent's other descendants.
    private sealed record JointTurn(Bone Pivot,Bone Tip,Vector3D Arm,Vector3D Sight,bool Perspective);
    private Vector4? turnPreview;

    private void RefreshTurnTool()
    {
        var joints = doc.Bones.Where(b => b.Joint).Select(b => b.Id).ToHashSet();
        bool available = joints.Any(id => joints.Contains(doc.Animation.ParentOf(id)));
        MoveRotate.Visibility = available ? Visibility.Visible : Visibility.Collapsed;
        if (!available && moveAxis == MoveRotate) SetMoveAxis(MovePlane);
    }

    private Bone? TurnPivot(Bone tip)
    {
        int direct = doc.Animation.ParentOf(tip.Id);
        if (!tip.Joint || direct < 0 || direct != tip.Parent ||
            !CanEditMotionNode(tip.Id) || !CanEditMotionNode(direct)) return null;
        return doc.Bones.FirstOrDefault(b => b.Id == direct && b.Joint);
    }

    private JointTurn? StartTurn(Bone pivot,Bone tip,GltfAnimation.Frame pose,Matrix3D basis,ProjectionCamera camera)
    {
        // The pivot's own non-uniform scale precedes rotation, so it is safe.
        // Scale or shear above the rotation can make world length direction-dependent.
        var x = basis.Transform(new Vector3D(1,0,0));
        var y = basis.Transform(new Vector3D(0,1,0));
        var z = basis.Transform(new Vector3D(0,0,1));
        double unit = x.LengthSquared;
        bool Near(double n) => Math.Abs(n) <= unit * 1e-5;
        if (!(unit > 1e-20 && double.IsFinite(unit) && Near(y.LengthSquared-unit) && Near(z.LengthSquared-unit)
            && Near(Vector3D.DotProduct(x,y)) && Near(Vector3D.DotProduct(x,z)) && Near(Vector3D.DotProduct(y,z))))
        {
            Note(T("Draaien kan de botlengte niet behouden onder een scheve of ongelijk geschaalde bovenliggende groep.",
                "Cannot keep bone length under a sheared or unevenly scaled ancestor."),true);
            return null;
        }
        var joint = pose.WorldTransforms[pivot.Id];
        var origin = joint.Transform(new Point3D());
        var end = pose.WorldTransforms[tip.Id].Transform(new Point3D());
        var arm = end-origin;
        if (!joint.HasInverse || !double.IsFinite(arm.LengthSquared) || arm.LengthSquared < 1e-16)
        {
            Note(T("Kies een bot met twee verschillende uiteinden en geldige schaal.",
                "Choose a bone with distinct endpoints and a valid scale."),true);
            return null;
        }
        var forward = camera.LookDirection;
        forward.Normalize();
        if (camera is not (PerspectiveCamera or OrthographicCamera) ||
            camera.Transform is { } transform && !transform.Value.IsIdentity ||
            !(Vector3D.DotProduct(origin-camera.Position,forward) > arm.Length + camera.NearPlaneDistance))
        {
            Note(T("Breng het volledige bot in beeld en zoom wat uit.",
                "Frame the entire bone and zoom out a little."),true);
            return null;
        }
        bool perspective = camera is PerspectiveCamera;
        return new(pivot,tip,arm,perspective ? end-camera.Position : forward,perspective);
    }

    // Intersect the pointer ray with the sphere about the pivot, on the side
    // selected at mouse-down. Outside the silhouette clamp to the tangent.
    private static Vector3D OnBoneSphere(JointTurn turn,Vector3D offset)
    {
        var arm = turn.Arm;
        var ray = turn.Perspective ? turn.Sight+offset : turn.Sight;
        ray.Normalize();
        var point = turn.Perspective ? arm-turn.Sight : arm+offset;
        var nearest = point - ray*Vector3D.DotProduct(point,ray);
        double radius2 = arm.LengthSquared;
        double gap = radius2-nearest.LengthSquared;
        if (gap >= 0)
            return nearest + ray*(Vector3D.DotProduct(arm,turn.Sight) < 0 ? -Math.Sqrt(gap) : Math.Sqrt(gap));
        if (!turn.Perspective) return nearest * Math.Sqrt(radius2/nearest.LengthSquared);
        // Here point is the camera relative to the pivot. Its tangent ring
        // is offset toward the camera, not on the sphere's equatorial plane.
        double ratio = radius2/point.LengthSquared;
        var radial = ray-point*(Vector3D.DotProduct(ray,point)/point.LengthSquared);
        radial.Normalize();
        return point*ratio + radial*Math.Sqrt(Math.Max(0,radius2*(1-ratio)));
    }

    private static Vector4 TurnValue(JointDrag drag,JointTurn turn,Vector offset)
    {
        if (offset.LengthSquared == 0) return drag.Start;
        var aim = OnBoneSphere(turn,drag.Right*offset.X+drag.Down*offset.Y);
        // The inverse is the animated WORLD transform inverse of the pivot's
        // parent. Transform directions, never points, to discard translation.
        var a = drag.Inverse.Transform(turn.Arm);
        var b = drag.Inverse.Transform(aim);
        a.Normalize();
        b.Normalize();
        var axis = Vector3D.CrossProduct(a,b);
        double dot = Vector3D.DotProduct(a,b);
        double angle = Math.Atan2(axis.Length,dot) * (180/Math.PI);
        if (axis.LengthSquared < 1e-20)
        {
            if (dot >= 0) return drag.Start;
            axis = Vector3D.CrossProduct(a,Math.Abs(a.Y) < .9 ? new Vector3D(0,1,0) : new Vector3D(1,0,0));
        }
        var v = drag.Start;
        var q = new Quaternion(axis,angle) * new Quaternion(v.X,v.Y,v.Z,v.W);
        q.Normalize();
        return new((float)q.X,(float)q.Y,(float)q.Z,(float)q.W);
    }

    private void PreviewTurn(Vector4 value)
    {
        syncing = true;
        try
        {
            SetFields(value);
            // The UI shows Euler angles. Keep the actual quaternion through
            // automatic commit and manual I, including near a singularity.
            turnPreview = value;
            pending = true;
        }
        finally { syncing = false; }
        Render(value);
    }
}
