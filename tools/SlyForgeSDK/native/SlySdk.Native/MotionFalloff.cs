using System.IO;
using System.Numerics;
using PathKind = SlySdk.Native.GltfAnimation.ChannelPath;

namespace SlySdk.Native;

// A stroke modifies only the selected local channel. Use the unedited curve as
// the reference for every sample and write once so one undo restores the lot.
internal static class MotionFalloff
{
    internal static (double[] Times, Vector4[] Values) Apply(GltfAnimation.Channel? source, PathKind path,
        float duration, float centre, float radius, Vector4 rest, Vector4 target)
    {
        if (!(radius > 0 && radius <= 1f && centre >= 0 && centre <= duration && duration > 0) ||
            !float.IsFinite(duration) || source?.Step == true || (source != null && source.Path != path))
            throw new InvalidDataException("A soft edit needs a valid time and a linear track.");

        var initial = source?.At(centre) ?? rest;
        var delta = target - initial;
        var turn = Quaternion.Identity;
        if (path == PathKind.Rotation)
        {
            static Quaternion Rotation(Vector4 v)
            {
                if (!float.IsFinite(v.LengthSquared()) || v.LengthSquared() < 1E-12f)
                    throw new InvalidDataException("Cannot rotate a zero or invalid quaternion.");
                return Quaternion.Normalize(new Quaternion(v.X,v.Y,v.Z,v.W));
            }
            var goal = Rotation(target);
            turn = Quaternion.Normalize(goal * Quaternion.Conjugate(Rotation(initial)));
            target = new(goal.X,goal.Y,goal.Z,goal.W);
        }

        // Bound both sides. Sparse curves need guard samples so the stroke
        // does not spill onto neighbouring motion or alter the clip duration.
        var left = Math.Max(0, centre-radius);
        var right = Math.Min(duration, centre+radius);
        double[] originals = source?.Times ?? [];
        var extra = new SortedSet<double> { centre, left, right };
        if (source == null) { extra.Add(0); extra.Add(duration); }
        for (int i=1;i<4;i++)
        {
            void Sample(float t)
            {
                var j = Array.BinarySearch(originals,(double)t);
                if (j >= 0) return;
                j = ~j;
                if ((j < originals.Length && originals[j]-t < 1e-5) ||
                    (j > 0 && t-originals[j-1] < 1e-5)) return;
                extra.Add(t);
            }
            Sample(centre+(left-centre)*(i*.25f));
            Sample(centre+(right-centre)*(i*.25f));
        }

        // Arithmetic in float seconds can put a boundary next to its source
        // key. Prefer that existing key over a duplicate in native tick space.
        foreach (var t in extra.ToArray())
        {
            int k = Array.BinarySearch(originals,t);
            if (k >= 0) { extra.Remove(t); continue; }
            if (t == centre) continue;
            k = ~k;
            if ((k > 0 && (float)(originals[k-1]*60) == (float)(t*60)) ||
                (k < originals.Length && (float)(originals[k]*60) == (float)(t*60))) extra.Remove(t);
        }
        var times = new double[originals.Length + extra.Count];
        var values = new Vector4[times.Length];
        int prior = 0, at = 0;
        void Output(double time, int original)
        {
            var value = original >= 0 ? source!.Stored[original] : source?.At(time) ?? rest;
            if (time == centre) value = target;
            else if (time > left && time < right)
            {
                var side = time < centre ? centre-left : right-centre;
                float r = (float)Math.Clamp(1-Math.Abs(time-centre)/side,0,1);
                float weight = r*r*(3-2*r);
                if (path == PathKind.Rotation)
                {
                    var q = new Quaternion(value.X,value.Y,value.Z,value.W);
                    var v = Quaternion.Normalize(Quaternion.Slerp(Quaternion.Identity,turn,weight)*q);
                    value = new(v.X,v.Y,v.Z,v.W);
                }
                else if (path == PathKind.Scale)
                {
                    float Scale(float v, float a, float b) => MathF.Abs(a) < 1e-6f
                        ? v + weight*(b-a) : v*(1+weight*(b/a-1));
                    value = new(Scale(value.X,initial.X,target.X),Scale(value.Y,initial.Y,target.Y),
                        Scale(value.Z,initial.Z,target.Z),0);
                }
                else value += delta * weight;
            }
            if (!float.IsFinite(value.X) || !float.IsFinite(value.Y) || !float.IsFinite(value.Z) ||
                !float.IsFinite(value.W)) throw new InvalidDataException("This change exceeds the track's numeric range.");
            times[at] = time;
            values[at++] = value;
        }

        foreach (var t in extra)
        {
            while (prior < originals.Length && originals[prior] < t) { Output(originals[prior],prior); prior++; }
            Output(t,-1);
        }
        while (prior < originals.Length) { Output(originals[prior],prior); prior++; }
        return (times,values);
    }
}
