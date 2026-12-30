#if !SLY_REVIEW
using System.IO;
using System.Text.Json;
using System.Windows;
using PathKind = SlySdk.Native.GltfAnimation.ChannelPath;
using Vector4 = System.Numerics.Vector4;

namespace SlySdk.Native;

internal static class StudioRigTools
{
    internal static string Instructions { get; } = """
        Use rig.* only in an open, ready RigWorkshop. Edit the active clip in memory. Use the listed numeric joint ids.
        rig.select: joint, optional track and time. rig.seek: time. These preview the pose without writing keys.
        rig.key: joint, track, time, x, y, z. Use absolute local values, track position (model units), rotation
        (XYZ degrees) or scale (factors). Time is in seconds from zero through duration, without frame snapping.
        Optional interpolation linear or step affects the entire track. Omit to keep the current mode.
        Each joint lists its current local position, rotation and scale as XYZ arrays. Keep unspecified axes.
        Never change a locked interpolation or key a non-editable joint. On game clips keep position within
        50 m per axis of the original and scale within 0.05..20 times its original value.
        Plan distinct keys at several times for motion. End with rig.seek to preview an intermediate pose.
        """;

    internal static string Context(Window target) => target is RigWorkshop rig ? rig.RigContext() : "";

    private static RigWorkshop Editor(Window target) => target as RigWorkshop ??
        throw new StudioAiException("Open the Model & Animation Studio first.");

    internal static void Validate(Window target, JsonElement[] actions) => Editor(target).StageRig(actions);
    internal static Action Prepare(Window target, JsonElement action) => Editor(target).StageRig([action]);
}

public partial class RigWorkshop
{
    private bool RigReady => IsLoaded && IsVisible && IsEnabled && Surface.IsEnabled && doc != null && !syncing && !pending &&
        !timer.IsEnabled && jointDrag == null && !Timeline.IsMouseCaptured && !LibraryPanel.IsVisible &&
        loadingClip == null && switchingClip == null && exportingMotion == null && ActiveMotion.Error == null &&
        ClipName.Text == ActiveMotion.Name && float.TryParse(Seconds.Text, out float seconds) && seconds == (float)ActiveMotion.Duration &&
        float.TryParse(Time.Text, out float cursor) && cursor == (float)time;

    private static string RigTrack(PathKind path) => path == PathKind.Translation ? "position" :
        path == PathKind.Rotation ? "rotation" : "scale";

    internal string RigContext()
    {
        Dispatcher.VerifyAccess();
        if (doc == null) return "";
        // A node name may come from an imported file. Never include a filename, source label or local path.
        static string Label(string name) => name.IndexOfAny(['/', '\\', ':']) >= 0 ? "" :
            new string(name.Where(c => !char.IsControl(c) && !char.IsSurrogate(c)).Take(32).ToArray());
        var originalClip = levelSource?.Mod?.Original(NativeOrdinal(clipIndex));
        var selected = doc.Bones.Single(b => b.Id == node);
        var list = doc.Bones.Where(b => b.Id != node).Prepend(selected).Take(56);
        var channels = ActiveMotion.Channels.ToLookup(lane => lane.Node);
        float[] Pose(int id, PathKind path)
        {
            var value = channels[id].FirstOrDefault(c => c.Path == path)?.At(time) ?? doc.Rest(id, path);
            if (path == PathKind.Rotation) value = RigWorkshopDocument.Degrees(value);
            return [value.X, value.Y, value.Z];
        }
        var tracks = Enum.GetValues<PathKind>().Select(path =>
        {
            var lane = channels[node].FirstOrDefault(c => c.Path == path);
            return new
            {
                track = RigTrack(path),
                interpolation = lane?.Step == true ? "step" : "linear",
                locked = originalClip?.Channels.Any(c => c.Node == node && c.Path == path) == true,
                count = lane?.Times.Length ?? 0, times = lane?.Times.Take(24).ToArray()
            };
        });
        return JsonSerializer.Serialize(new
        {
            kind = "rig", ready = RigReady, revision = GuestWorkspace.Hash(Data), native = nativeMod,
            clip = clipIndex, duration = ActiveMotion.Duration, time, joint = node, track = RigTrack(kind),
            tracks, jointCount = doc.Bones.Length,
            joints = list.Select(b => new
            {
                id = b.Id, name = Label(b.Name), parent = b.Parent, editable = CanEditMotionNode(b.Id),
                position = Pose(b.Id, PathKind.Translation), rotation = Pose(b.Id, PathKind.Rotation), scale = Pose(b.Id, PathKind.Scale)
            })
        });
    }

    // Validate the entire sequence against successive private documents. Only a
    // prepared single step reaches Change, the editor's undo and preview path.
    internal Action StageRig(JsonElement[] actions)
    {
        void Ready()
        {
            Dispatcher.VerifyAccess();
            if (!RigReady) throw new StudioAiException(T(
                "Pauzeer de animatie en rond de huidige bewerking af.",
                "Pause playback and finish the current edit first."));
        }
        Ready();
        var owner = doc;
        var before = Current;
        var state = before;
        var draft = owner;
        try
        {
            foreach (var action in actions)
                (state, draft) = StageRigStep(action, state, draft);
        }
        catch (Exception issue) when (issue is InvalidDataException or InvalidOperationException or ArgumentException
            or JsonException or OverflowException or KeyNotFoundException or IndexOutOfRangeException)
        {
            throw new StudioAiException(issue.Message);
        }
        bool used = false;
        return () =>
        {
            Ready();
            if (used || !ReferenceEquals(owner, doc) || Current != before)
                throw new StudioAiException(T("De animatie is gewijzigd. Vraag een nieuw voorstel.",
                    "The animation changed. Request a new proposal."));
            used = true;
            if (!ReferenceEquals(draft, owner))
                Change(draft.Data, joint:state.Node, at:state.Time, path:state.Kind);
            else if (node != state.Node) Refresh(state, doc);
            else Seek(state.Time, state.Kind);
        };
    }

    private (Snapshot, RigWorkshopDocument) StageRigStep(JsonElement action, Snapshot state, RigWorkshopDocument draft)
    {
        StudioAiException Invalid(string field) => new(T($"Controleer de animatiestap ({field}).",
            $"Check the animation action ({field})."), $"Check the rig parameter {field} at the selected time.");
        float Number(string name) => action.TryGetProperty(name, out var item) && item.ValueKind == JsonValueKind.Number &&
            item.TryGetSingle(out var number) && float.IsFinite(number) ? number : throw Invalid(name);
        if (action.ValueKind != JsonValueKind.Object || !action.TryGetProperty("op", out var operation) ||
            operation.ValueKind != JsonValueKind.String) throw Invalid("op");
        var op = operation.GetString();
        string[] fields = op switch
        {
            "rig.select" => ["op", "joint", "track", "time"],
            "rig.seek" => ["op", "time"],
            "rig.key" => ["op", "joint", "track", "time", "x", "y", "z", "interpolation"],
            _ => throw Invalid("op")
        };
        var seen = new HashSet<string>(StringComparer.Ordinal);
        foreach (var field in action.EnumerateObject())
            if (!fields.Contains(field.Name) || !seen.Add(field.Name)) throw Invalid("fields");
        int joint = state.Node;
        if (op != "rig.seek" && (!action.TryGetProperty("joint", out var id) || id.ValueKind != JsonValueKind.Number ||
            !id.TryGetInt32(out joint) || !draft.Bones.Any(b => b.Id == joint))) throw Invalid("joint");
        var path = action.TryGetProperty("track", out var track) ? track.GetString() switch
        {
            "position" => PathKind.Translation, "rotation" => PathKind.Rotation, "scale" => PathKind.Scale,
            _ => throw Invalid("track")
        } : op == "rig.key" ? throw Invalid("track") : state.Kind;
        float at = op == "rig.select" && !seen.Contains("time") ? (float)state.Time : Number("time");
        var clip = draft.Animation.Clips[state.Clip];
        if (at < 0 || at > clip.Duration) throw Invalid("time");
        var next = state with { Node = joint, Kind = path, Time = at };
        if (op != "rig.key") return (next, draft);
        if (!CanEditMotionNode(joint) || !CanEditMotionNode(state.Node))
            throw new StudioAiException(T("Selecteer eerst een bewerkbaar bot.", "Select an editable joint first."));
        var lane = clip.Channels.FirstOrDefault(c => c.Node == joint && c.Path == path);
        var step = action.TryGetProperty("interpolation", out var mode) ? mode.GetString() switch
        {
            "linear" => false, "step" => true, _ => throw Invalid("interpolation")
        } : lane?.Step == true;
        var xyz = new Vector4(Number("x"), Number("y"), Number("z"), 0);
        if (!float.IsFinite(xyz.LengthSquared())) throw Invalid("x, y, z");
        var value = path == PathKind.Rotation ? RigWorkshopDocument.FromDegrees(xyz) : xyz;
        var data = draft.SetKey(state.Clip, joint, path, at, value, step);
        var edited = new RigWorkshopDocument(data);
        var result = edited.Animation.Clips[state.Clip];
        if (result.Error != null || result.Duration != clip.Duration) throw Invalid("clip");
        if (levelSource?.Mod is { } source)
        {
            int ordinal = NativeOrdinal(state.Clip);
            var originalClip = source.Original(ordinal) ?? throw Invalid("clip");
            var prior = originalClip.Channels.FirstOrDefault(c => c.Node == joint && c.Path == path);
            if (prior != null && prior.Step != step) throw Invalid("interpolation");
            var motion = source.Source(ordinal) ?? throw Invalid("clip");
            source.ProjectSource.ValidateRigEdit(edited, originalClip, result, motion.Ticks, english);
        }
        return (next with { Data = edited.Data }, edited);
    }
}

internal sealed partial class LevelMotions
{
    // Use the native delta validator without opening a game installation or exporting a package.
    internal void ValidateRigEdit(RigWorkshopDocument document, GltfAnimation.Clip original,
        GltfAnimation.Clip edited, int ticks, bool english)
    {
        var tracks = MotionOverlay.Changes(document, original, edited, parents, first, ticks, english);
        if (JsonSerializer.SerializeToUtf8Bytes(tracks, MotionOverlay.Encoding).Length > MotionOverlay.MaxBytes)
            throw new InvalidDataException(english ? "Animation changes exceed 1 MiB." : "De animatiewijzigingen zijn groter dan 1 MiB.");
    }
}
#endif
