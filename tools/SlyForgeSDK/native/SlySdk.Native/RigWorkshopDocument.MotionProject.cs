using System.Text.Json.Nodes;

namespace SlySdk.Native;

internal sealed partial class RigWorkshopDocument
{
    // One rewrite of the in-memory GLB regardless of the number of clips in the project.
    // Rebuild each changed channel from the matching local source. Preserve its ordinal and
    // interpolation and never touch other clips or their shared samplers.
    internal byte[] ApplyMotionProject(MotionProject project, LevelMotions.WorkshopSource source,
        Dictionary<int,int> loaded, CancellationToken token) => Edit(copy =>
    {
        foreach (var saved in project.Clips)
        {
            token.ThrowIfCancellationRequested();
            var ordinal = source.OrdinalForOffset(saved.Offset);
            var original = source.Original(ordinal) ?? throw MotionProject.Invalid();
            JsonNode clip;
            if (loaded.TryGetValue(ordinal, out var index))
            {
                if (saved.Tracks.Length == 0) continue;
                clip = copy["animations"]![index]!;
                clip["samplers"] = new JsonArray();
                clip["channels"] = new JsonArray();
            }
            else
            {
                clip = AppendClip(copy,original.Name);
                clip["extras"]!["slyForgeCategory"] = "level";
                clip["extras"]!["slyForgeLevelOrdinal"] = ordinal;
                loaded.Add(ordinal, copy["animations"]!.AsArray().Count - 1);
            }
            var first = project.Source.First;
            var changes = saved.Tracks.ToDictionary(t => (first+t.Joint,t.Path));
            foreach (var lane in original.Channels)
            {
                if (changes.Remove((lane.Node,lane.Path),out var edit))
                {
                    var (times,values) = MotionProject.Rebuild(lane,edit);
                    AddTrack(copy,clip,lane.Node,lane.Path,times,values,lane.Step);
                }
                else AddTrack(copy,clip,lane.Node,lane.Path,lane.Times.Select(t => (float)t).ToArray(),
                    lane.Stored,lane.Step);
            }
            foreach (var edit in saved.Tracks)
            {
                var joint = first + edit.Joint;
                if (!changes.ContainsKey((joint,edit.Path))) continue;
                if (!source.ContainsNode(joint) || !Bones.Any(b => b.Id == joint)) throw MotionProject.Invalid();
                var (times,values) = MotionProject.Rebuild(null,edit);
                AddTrack(copy,clip,joint,edit.Path,times,values,edit.Step);
            }
        }
    });
}
