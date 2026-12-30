using System.IO;
using System.Numerics;
using System.Text.Json;
using System.Text.Json.Nodes;
using Channel = SlySdk.Native.GltfAnimation.Channel;
using Clip = SlySdk.Native.GltfAnimation.Clip;
using Kind = SlySdk.Native.GltfAnimation.ChannelPath;

namespace SlySdk.Native;

// The payload is a correction to a specific native clip. It has no mesh, bind pose,
// sampled source motion, sound, binary asset, absolute file path or playback script.
internal static class MotionOverlay
{
    internal const int MaxBytes = 1024*1024, MaxTracks = 512, MaxKeys = 16384;
    internal sealed record Target(string Region,int World,int Group,int Oid,int Cid,string Owner);
    internal sealed record Track(int Slot,int Parent,string Kind,bool Step,float[][] Keys);
    internal sealed record Payload(int V,int Aseg,int Ticks,int Slots,string Hash,Target[] Targets,Track[] Tracks);
    internal sealed record ExactTarget(Target Site, int Aseg, string Hash, int BodyOffset);
    internal sealed record ExactClip(int V, int Ticks, int Slots, ExactTarget[] Targets, Track[] Tracks);
    internal static readonly JsonSerializerOptions Encoding = new() { PropertyNamingPolicy=JsonNamingPolicy.CamelCase };

    internal static Track[] Changes(RigWorkshopDocument document,Clip original,Clip edited,int[] parents,
        int first,int ticks,bool english)
    {
        string T(string nl,string en) => english ? en : nl;
        if (ticks is < 1 or > 3600 || original.Error != null || edited.Error != null ||
            original.Duration <= 0 || !double.IsFinite(original.Duration) ||
            Math.Abs(edited.Duration-original.Duration) > 1e-5)
            throw new InvalidDataException(T("Behoud de oorspronkelijke duur voor een spelanimatie.",
                "Keep the original duration for a game animation."));
        var previous = original.Channels.ToDictionary(c => (c.Node,c.Path));
        var result = new List<Track>();
        int keys = 0;
        var hierarchy = document.Bones.ToDictionary(b => b.Id);
        foreach (var channel in edited.Channels)
        {
            previous.TryGetValue((channel.Node,channel.Path),out var prior);
            if (prior != null && channel.Step == prior.Step &&
                channel.Times.AsSpan().SequenceEqual(prior.Times) && channel.Values.AsSpan().SequenceEqual(prior.Values)) continue;
            var slot = channel.Node-first;
            if ((uint)slot >= parents.Length || !hierarchy.TryGetValue(channel.Node,out var bone) ||
                bone.Parent != (parents[slot] < 0 ? -1 : first+parents[slot]))
                throw new InvalidDataException(T("Deze sleutel hoort niet bij een origineel bot. Gebruik een bot uit het spel.",
                    "This key does not belong to an original joint. Select a joint from the game."));
            // An inserted pivot high up in the chain can change the meaning of local coordinates.
            for (var p=parents[slot]; p>=0; p=parents[p])
                if (!hierarchy.TryGetValue(p+first,out var ancestor) ||
                    ancestor.Parent != (parents[p] < 0 ? -1 : first+parents[p]))
                    throw new InvalidDataException(T("Herstel de oorspronkelijke botstructuur vóór het exporteren.",
                        "Restore the original joint hierarchy before exporting."));
            var rest = document.Rest(channel.Node,channel.Path);
            var samples = Difference(prior,channel,rest,original.Duration,ticks);
            if (samples.Length == 0) continue;
            keys = checked(keys+samples.Length);
            if (result.Count >= MaxTracks || keys > MaxKeys)
                throw new InvalidDataException(T("Deze clip bevat te veel wijzigingen voor één animatiemod.",
                    "This clip has too many changes for a single animation mod."));
            result.Add(new(slot,parents[slot],RigWorkshopDocument.PathName(channel.Path),channel.Step,samples));
        }
        if (result.Count == 0)
            throw new InvalidDataException(T("Pas eerst een sleutel van deze originele clip aan.",
                "Change a key in this original clip first."));
        return result.ToArray();

        float[][] Difference(Channel? before,Channel after,Vector4 rest,double duration,int ticks)
        {
            var times = new SortedSet<double>(after.Times) { 0,duration };
            if (before != null) times.UnionWith(before.Times);
            // Equal adjacent keys around each changed run stop interpolation leaking out of the edit.
            // Values at unchanged boundaries are always zero or identity, never source samples.
            var changes = new List<(float Tick,Vector4 Delta,bool Changed)>();
            var identity = after.Path switch
            {
                Kind.Rotation => Vector4.UnitW,
                Kind.Scale => new Vector4(1,1,1,0),
                _ => Vector4.Zero
            };
            Vector4 DeltaAt(double time)
            {
                var old = before?.At(time) ?? rest;
                var current = after.At(time);
                Vector4 d;
                if (after.Path == Kind.Rotation)
                {
                    var q = Quaternion.Normalize(Quaternion.Inverse(new(old.X,old.Y,old.Z,old.W)) *
                        new Quaternion(current.X,current.Y,current.Z,current.W));
                    d = new(q.X,-q.Z,q.Y,q.W);
                    if (d.W < 0) d = -d;
                }
                else if (after.Path == Kind.Translation)
                {
                    var offset = (current-old)*100;
                    d = new(offset.X,-offset.Z,offset.Y,0);
                    if (Math.Max(Math.Abs(d.X),Math.Max(Math.Abs(d.Y),Math.Abs(d.Z))) > 5000)
                        throw new InvalidDataException(T("De verschuiving per as mag maximaal 50 m zijn.",
                            "The offset on each axis must be at most 50 m."));
                }
                else
                {
                    float Ratio(float a,float b) => a==b ? 1f : Math.Abs(b)<1e-7f ? float.NaN : a/b;
                    d = new(Ratio(current.X,old.X),Ratio(current.Z,old.Z),Ratio(current.Y,old.Y),0);
                    if (d.X is < .05f or > 20f || d.Y is < .05f or > 20f || d.Z is < .05f or > 20f)
                        throw new InvalidDataException(T("Houd de schaal per as tussen 5% en 2000% van het origineel.",
                            "Keep each axis between 5% and 2000% of its original scale."));
                }
                if (!float.IsFinite(d.LengthSquared()))
                    throw new InvalidDataException(T("Ongeldige schaal of sleutel.","Invalid scale or key."));
                return d;
            }

            float Tick(double time) => (float)Math.Clamp(time/duration*ticks,0,ticks);
            void Append(double time,Vector4 d)
            {
                var changed = Vector4.DistanceSquared(d,identity) > (after.Path == Kind.Translation ? 1e-8f : 1e-12f);
                var tick = Tick(time);
                if (changes.Count > 0 && tick <= changes[^1].Tick)
                {
                    if (changes[^1].Changed != changed || changed && Vector4.DistanceSquared(changes[^1].Delta,d) > 1e-8f)
                        throw new InvalidDataException(T("Twee sleutels liggen te dicht bij elkaar.","Two keys are too close together."));
                    return;
                }
                changes.Add((tick,changed ? d : identity,changed));
            }

            // Runtime interpolates corrections, then composes them with the moving source.
            // Dividing linear scale or composing two shortest arcs is not itself linear.
            int inserted = 0;
            void Refine(double start, Vector4 a, double end, Vector4 b, int depth)
            {
                var mid = start + (end-start)*.5;
                var actual = DeltaAt(mid);
                if (after.Path == Kind.Rotation)
                {
                    var q = Quaternion.Normalize(Quaternion.Slerp(new(a.X,a.Y,a.Z,a.W),new(b.X,b.Y,b.Z,b.W),.5f));
                    var predicted = new Vector4(q.X,q.Y,q.Z,q.W);
                    // q and -q represent the same pose. Threshold is about 0.012 degrees.
                    if (Math.Min(Vector4.DistanceSquared(actual,predicted),
                        Vector4.DistanceSquared(actual,-predicted)) <= 1e-8f) return;
                }
                else
                {
                    var predicted = Vector4.Lerp(a,b,.5f);
                    static bool Near(float x,float y) => Math.Abs(x-y) <= .00025f*Math.Abs(x);
                    if (Near(actual.X,predicted.X) && Near(actual.Y,predicted.Y) && Near(actual.Z,predicted.Z)) return;
                }
                if (depth >= 12 || ++inserted > MaxKeys || Tick(mid) <= Tick(start) || Tick(mid) >= Tick(end))
                    throw new InvalidDataException(T("De veranderde beweging vraagt meer precisie. Pas de rotatie of schaal in kleinere stappen aan.",
                        "The edited motion needs more precision. Adjust rotation or scale in smaller steps."));
                Refine(start,a,mid,actual,depth+1);
                Append(mid,actual);
                Refine(mid,actual,end,b,depth+1);
            }

            double last = 0;
            Vector4 priorDelta = default;
            bool refine = before is { Step: false } && !after.Step && after.Path != Kind.Translation;
            foreach (var time in times)
            {
                var delta = DeltaAt(time);
                if (refine && changes.Count > 0) Refine(last,priorDelta,time,delta,0);
                Append(time,delta);
                last = time;
                priorDelta = delta;
            }
            var output = new List<float[]>();
            for (int i=0; i<changes.Count; i++)
            {
                var (tick,d,changed) = changes[i];
                if (!changed && (i == 0 || !changes[i-1].Changed) &&
                    (i+1 == changes.Count || !changes[i+1].Changed)) continue;
                output.Add(after.Path == Kind.Rotation ? [tick,d.X,d.Y,d.Z,d.W] : [tick,d.X,d.Y,d.Z]);
            }
            return output.ToArray();
        }
    }

    internal static byte[] Encode(Payload payload)
    {
        var bytes = JsonSerializer.SerializeToUtf8Bytes(payload,Encoding);
        if (bytes.Length > MaxBytes) throw new InvalidDataException("Animation changes exceed 1 MiB.");
        return bytes;
    }
}
