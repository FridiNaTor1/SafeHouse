using System.IO;
using System.Numerics;
using System.Text.Json.Nodes;
using PathKind = SlySdk.Native.GltfAnimation.ChannelPath;

namespace SlySdk.Native;

// All edits produce a new portable GLB. The input and other clips' shared samplers stay intact.
internal sealed partial class RigWorkshopDocument
{
    internal enum Preset { Hover, Boost, Spin }
    internal sealed record Bone(int Id, string Name, int Parent, int Depth, bool Joint)
    {
        public string Label => new string(' ', Math.Min(Depth, 6) * 2) + (Joint ? "◆  " : "◇  ") + Name;
        public string Tracks { get; set; } = "";
        public string Detail { get; set; } = "";
    }

    internal byte[] Data { get; }
    internal GltfAnimation Animation { get; }
    internal Bone[] Bones { get; }
    internal bool Seeded { get; }
    private readonly JsonObject root;
    private readonly int jsonLength;

    internal RigWorkshopDocument(byte[] data)
    {
        root = GltfMaterialEdit.ReadDocument(data, out jsonLength);
        int scene = root["scene"]?.GetValue<int>() ?? 0;
        if (root["nodes"] is not JsonArray { Count: > 0 and <= 25_000 } nodes ||
            root["scenes"] is not JsonArray scenes || (uint)scene >= scenes.Count || scenes[scene]?["nodes"] is not JsonArray roots ||
            root["accessors"] is not JsonArray || root["buffers"] is not JsonArray || root["bufferViews"] is not JsonArray)
            throw new InvalidDataException("This GLB has no supported scene or mesh data.");
        // The animation reader also loads nodes outside the selected scene.
        foreach (var item in nodes)
        {
            if (item is not JsonObject node) throw new InvalidDataException("Missing glTF node.");
            CheckTransform(node, "matrix", 16);
            CheckTransform(node, "translation", 3);
            CheckTransform(node, "rotation", 4);
            CheckTransform(node, "scale", 3);
            if (node["matrix"] != null && (node["translation"] != null || node["rotation"] != null || node["scale"] != null))
                throw new InvalidDataException("A glTF node cannot use both matrix and TRS transforms.");
        }
        var joints = root["skins"]?.AsArray().SelectMany(skin => skin?["joints"]?.AsArray() ?? [])
            .Select(joint => joint?.GetValue<int>() ?? -1).ToHashSet() ?? [];


        var bones = new List<Bone>();
        var visited = new HashSet<int>();
        var converted = false;
        void Visit(int id, int parent, int depth)
        {
            if ((uint)id >= nodes.Count || depth > 256 || !visited.Add(id)) throw new InvalidDataException("Invalid glTF hierarchy.");
            var node = nodes[id] ?? throw new InvalidDataException("Missing glTF node.");
            // Some static assets and non-moving bones use a matrix even for identity transforms.
            // glTF animation needs TRS. Leave skins, shear and any non-equivalent matrix untouched.
            if (node["skin"] == null && node["matrix"] != null && ToTrs(node.AsObject())) converted = true;
            if (node["matrix"] is null && node["skin"] is null && !(node["extras"] is JsonObject extras && extras["slyForgeCompensation"] is not null))
            {
                bones.Add(new(id, node["name"]?.GetValue<string>() ?? $"Node {id}", parent, depth, joints.Contains(id)));
                parent = id;
            }
            foreach (var child in node["children"]?.AsArray() ?? []) Visit(child?.GetValue<int>() ?? -1, parent, depth + 1);
        }
        foreach (var sceneNode in roots) Visit(sceneNode?.GetValue<int>() ?? -1, -1, 0);
        Bones = bones.ToArray();
        if (Bones.Length == 0) throw new InvalidDataException("No editable translation / rotation / scale nodes in this model.");
        Data = converted ? GltfMaterialEdit.WriteDocument(data,jsonLength,root) : data;
        if (converted) root = GltfMaterialEdit.ReadDocument(Data,out jsonLength);
        if (root["animations"] is not JsonArray { Count: > 0 })
        {
            Seeded = true;
            Data = NewClip("Motion 01", 2, Bones.FirstOrDefault(b => b.Joint)?.Id ?? Bones[0].Id);
            root = GltfMaterialEdit.ReadDocument(Data, out jsonLength);
        }
        Animation = GltfModels.ReadAnimation(Data);
    }

    private static float Component(JsonNode? value) =>
        value is JsonValue number && number.TryGetValue<float>(out var f) && float.IsFinite(f)
            ? f : throw new InvalidDataException("A glTF transform contains a missing or invalid number.");

    private static void CheckTransform(JsonObject node, string key, int length)
    {
        if (!node.TryGetPropertyValue(key, out var value)) return;
        if (value is not JsonArray values || values.Count != length)
            throw new InvalidDataException($"Invalid glTF {key}. Expected {length} numbers.");
        float squared = 0;
        foreach (var item in values)
        {
            var f = Component(item);
            squared += f * f;
        }
        if (key == "rotation" && (!float.IsFinite(squared) || squared < 1E-16f))
            throw new InvalidDataException("A glTF rotation has no valid quaternion.");
    }

    private static bool ToTrs(JsonObject node)
    {
        if (node["matrix"] is not JsonArray { Count:16 } matrix ||
            node["translation"] != null || node["rotation"] != null || node["scale"] != null) return false;
        var m = matrix.Select(Component).ToArray();
        if (m[3] != 0 || m[7] != 0 || m[11] != 0 || m[15] != 1) return false;
        var source = new Matrix4x4(m[0],m[1],m[2],0,m[4],m[5],m[6],0,m[8],m[9],m[10],0,m[12],m[13],m[14],1);
        if (!Matrix4x4.Decompose(source,out var s,out var q,out var t)) return false;
        q = Quaternion.Normalize(q);
        var rebuilt = Matrix4x4.CreateScale(s) * Matrix4x4.CreateFromQuaternion(q) * Matrix4x4.CreateTranslation(t);
        for (int i=0; i<16; i++)
        {
            var value = rebuilt[i/4,i%4];
            if (!float.IsFinite(value) || Math.Abs(value-m[i]) > 1e-5f * Math.Max(1f,Math.Abs(m[i]))) return false;
        }
        node.Remove("matrix");
        node["translation"] = new JsonArray(t.X,t.Y,t.Z);
        node["rotation"] = new JsonArray(q.X,q.Y,q.Z,q.W);
        node["scale"] = new JsonArray(s.X,s.Y,s.Z);
        return true;
    }

    // A LevelMotions index belongs only to the same actor. Grouping and inserting pivots append
    // nodes without renumbering existing ones. Copy tracks, never source accessor indices.
    internal byte[] AddLevelClip(GltfAnimation.Clip source,int ordinal)
    {
        if (source.Error != null || source.Channels.Length == 0) throw new InvalidDataException(source.Error ?? "Empty clip.");
        var editable = Bones.Select(b => b.Id).ToHashSet();
        if (!source.Channels.All(c => editable.Contains(c.Node)))
            throw new InvalidDataException("The selected clip has no exact match for this model.");
        return Edit(copy =>
        {
            var clip = AppendClip(copy,source.Name);
            clip["extras"]!["slyForgeCategory"] = "level";
            clip["extras"]!["slyForgeLevelOrdinal"] = ordinal;
            foreach (var channel in source.Channels)
                AddTrack(copy,clip,channel.Node,channel.Path,channel.Times.Select(t => (float)t).ToArray(),
                    channel.Stored,channel.Step);
        });
    }

    internal int? LevelOrdinal(int index) =>
        root["animations"]![index]!["extras"] is JsonObject extras &&
        extras["slyForgeLevelOrdinal"] is JsonValue value && value.TryGetValue<int>(out var id) ? id : null;

    internal Vector4 Rest(int node, PathKind path)
    {
        if (root["nodes"]![node]![PathName(path)] is not JsonArray values)
            return path switch { PathKind.Rotation => Vector4.UnitW, PathKind.Scale => new(1,1,1,0), _ => default };
        var vector = new Vector4(Component(values[0]), Component(values[1]), Component(values[2]),
            path == PathKind.Rotation ? Component(values[3]) : 0);
        return path == PathKind.Rotation ? Vector4.Normalize(vector) : vector;
    }

    internal static string PathName(PathKind path) => path.ToString().ToLowerInvariant();
    private byte[] Edit(Action<JsonObject> change)
    {
        var copy = root.DeepClone().AsObject();
        change(copy);
        return GltfMaterialEdit.WriteDocument(Data, jsonLength, copy);
    }

    private static JsonObject AppendClip(JsonObject copy, string name)
    {
        copy["animations"] ??= new JsonArray();
        var clip = new JsonObject
        {
            ["name"] = name, ["extras"] = new JsonObject { ["slyForgeCategory"] = "custom" },
            ["channels"] = new JsonArray(), ["samplers"] = new JsonArray()
        };
        copy["animations"]!.AsArray().Add(clip);
        return clip;
    }

    internal byte[] NewClip(string name, float seconds, int node) => Edit(copy =>
    {
        var clip = AppendClip(copy,name);
        var rest = Rest(node, PathKind.Rotation);
        AddTrack(copy, clip, node, PathKind.Rotation, [0, seconds], [rest, rest]);
    });

    // Keep imported clips, rest transforms and existing sampler references intact.
    // Separate quarter-turns prevent shortest-path quaternion interpolation skipping a full turn.
    internal byte[] NewMotion(string name, float seconds, int node, Preset preset, float height) => Edit(copy =>
    {
        var clip = AppendClip(copy,name);
        var rest = Rest(node,PathKind.Rotation);
        Vector4 Rotate(float x,float y)
        {
            var rotation = Quaternion.Normalize(new Quaternion(rest.X,rest.Y,rest.Z,rest.W) *
                Quaternion.CreateFromYawPitchRoll(y * MathF.PI / 180,x * MathF.PI / 180,0));
            return new(rotation.X,rotation.Y,rotation.Z,rotation.W);
        }
        if (preset == Preset.Spin)
        {
            AddTrack(copy,clip,node,PathKind.Rotation,[0,seconds*.25f,seconds*.5f,seconds*.75f,seconds],
                [rest,Rotate(0,90),Rotate(0,180),Rotate(0,270),-rest]);
            return;
        }
        var origin = Rest(node,PathKind.Translation);
        if (preset == Preset.Hover)
        {
            // Sample a cosine cycle so the tips of the bob slow down smoothly, including at the seam.
            var times = Enumerable.Range(0,17).Select(i => seconds*(i/16f)).ToArray();
            var values = Enumerable.Range(0,17).Select(i =>
                origin + Vector4.UnitY * (height * .05f * (1-MathF.Cos(i*MathF.PI/8)))).ToArray();
            AddTrack(copy,clip,node,PathKind.Translation,times,values);
            return;
        }
        float[] beats = [0,seconds*.14f,seconds*.32f,seconds*.52f,seconds*.82f,seconds];
        var displacement = Vector4.UnitY * height;
        AddTrack(copy,clip,node,PathKind.Translation,beats,
            [origin,origin-displacement*.04f,origin+displacement*.26f,origin+displacement*.31f,origin+displacement*.04f,origin]);
        AddTrack(copy,clip,node,PathKind.Rotation,beats,
            [rest,Rotate(-9,0),Rotate(15,0),Rotate(7,0),Rotate(-3,0),rest]);
    });

    internal bool CanGroup => SceneRoots(root).Count > 1 && root["scenes"]!.AsArray().Count == 1;
    private static JsonArray SceneRoots(JsonObject model) =>
        model["scenes"]![model["scene"]?.GetValue<int>() ?? 0]!["nodes"]!.AsArray();

    // The new parent has an identity transform. All existing node indices (including skins) remain stable.
    internal byte[] GroupParts(string name,out int id)
    {
        if (!CanGroup) throw new InvalidOperationException("Grouping needs multiple roots in a single scene.");
        id = root["nodes"]!.AsArray().Count;
        return Edit(copy =>
        {
            var roots = SceneRoots(copy);
            var nodes = copy["nodes"]!.AsArray();
            nodes.Add(new JsonObject { ["name"] = name, ["children"] = roots.DeepClone() });
            roots.Clear();
            roots.Add(nodes.Count-1);
        });
    }

    internal byte[] Rename(int index, string name) => Edit(copy => copy["animations"]![index]!["name"] = name);

    internal byte[] SetKey(int index, int node, PathKind path, float time, Vector4 value, bool step, float radius = 0)
    {
        var clip = Animation.Clips[index];
        var track = clip.Channels.FirstOrDefault(c => c.Node == node && c.Path == path);
        if (radius > 0 && !step && track?.Step != true)
        {
            var span = MotionFalloff.Apply(track,path,(float)clip.Duration,time,radius,Rest(node,path),value);
            if (track != null)
                return GltfAnimationKeyEdit.WriteTrack(Data,index,track,span.Times,span.Values,span.Times.Length != track.Times.Length);
            return Edit(copy => AddTrack(copy,copy["animations"]![index]!,node,path,
                span.Times.Select(t => (float)t).ToArray(),span.Values));
        }
        if (track is not null)
        {
            var changed = GltfAnimationKeyEdit.WriteKey(Data, index, track, -1, value, time);
            if (step == track.Step) return changed;
            // WriteKey has already isolated this sampler, even if another channel shared it.
            var changedRoot = GltfMaterialEdit.ReadDocument(changed, out var length);
            var definition = changedRoot["animations"]![index]!;
            var channel = definition["channels"]![Array.IndexOf(clip.Channels, track)]!;
            definition["samplers"]![channel["sampler"]!.GetValue<int>()]!["interpolation"] = step ? "STEP" : "LINEAR";
            return GltfMaterialEdit.WriteDocument(changed, length, changedRoot);
        }
        // Start missing channels at the bind value so keying a wrist at 1 s does not move it at 0 s.
        var end = (float)clip.Duration;
        var rest = Rest(node, path);
        float[] times = time > 0 && time < end ? [0, time, end] : [0, end];
        var values = times.Select(t => t == time ? value : rest).ToArray();
        return Edit(copy => AddTrack(copy, copy["animations"]![index]!, node, path, times, values, step));
    }

    internal static void AddTrack(JsonObject copy, JsonNode clip, int node, PathKind path, float[] times, Vector4[] values, bool step = false)
    {
        var samplers = clip["samplers"]!.AsArray();
        clip["channels"]!.AsArray().Add(new JsonObject
        {
            ["sampler"] = samplers.Count, ["target"] = new JsonObject { ["node"] = node, ["path"] = PathName(path) }
        });
        samplers.Add(new JsonObject
        {
            ["input"] = Samples(copy, times.Select(t => new Vector4(t,0,0,0)).ToArray(), 1),
            ["output"] = Samples(copy, values, path == PathKind.Rotation ? 4 : 3),
            ["interpolation"] = step ? "STEP" : "LINEAR"
        });
    }

    internal byte[] Retime(int index, float seconds) => Edit(copy =>
    {
        var clip = Animation.Clips[index];
        var definition = copy["animations"]![index]!;
        var inputs = new Dictionary<int, int>();
        var processed = new HashSet<int>();
        for (int i = 0; i < clip.Channels.Length; i++)
        {
            var ordinal = definition["channels"]![i]!["sampler"]!.GetValue<int>();
            if (!processed.Add(ordinal)) continue;
            var sampler = definition["samplers"]![ordinal]!;
            var input = sampler["input"]!.GetValue<int>();
            if (!inputs.TryGetValue(input, out int target))
            {
                var times = clip.Channels[i].Times.Select(t => new Vector4((float)(t / clip.Duration * seconds),0,0,0)).ToArray();
                target = inputs[input] = Samples(copy, times, 1);
            }
            sampler["input"] = target;
        }
    });

    // Keep the child and its animation channels untouched. The two static offsets cancel in the rest pose.
    internal byte[] AddPivot(int node, string name, Vector4 center) => Edit(copy =>
    {
        var nodes = copy["nodes"]!.AsArray();
        var pivot = nodes.Count;
        foreach (var source in nodes.Concat(copy["scenes"]!.AsArray()))
            if ((source!["children"] ?? source["nodes"]) is JsonArray children)
                for (int i = 0; i < children.Count; i++)
                    if (children[i]!.GetValue<int>() == node) children[i] = pivot;
        nodes.Add(new JsonObject { ["name"] = name, ["translation"] = new JsonArray(center.X, center.Y, center.Z),
            ["children"] = new JsonArray(pivot + 1) });
        nodes.Add(new JsonObject { ["name"] = name + " · origin", ["translation"] = new JsonArray(-center.X, -center.Y, -center.Z),
            ["children"] = new JsonArray(node), ["extras"] = new JsonObject { ["slyForgeCompensation"] = true } });
    });

    private static int Samples(JsonObject copy, Vector4[] values, int width)
    {
        var data = GltfAnimationKeyEdit.PackKeys(values, width, out var min, out var max);
        return AddAccessor(copy, data, values.Length, width == 1 ? "SCALAR" : $"VEC{width}", 5126, min, max);
    }

    internal static int AddAccessor(JsonObject copy, byte[] data, int count, string layout, int component,
        JsonArray? min = null, JsonArray? max = null)
    {
        var accessors = copy["accessors"]!.AsArray();
        var views = copy["bufferViews"]!.AsArray();
        var buffers = copy["buffers"]!.AsArray();
        var accessor = new JsonObject { ["componentType"] = component, ["type"] = layout, ["count"] = count, ["bufferView"] = views.Count };
        if (min is not null && max is not null) { accessor["min"] = min; accessor["max"] = max; }
        accessors.Add(accessor);
        views.Add(new JsonObject { ["buffer"] = buffers.Count, ["byteLength"] = data.Length });
        buffers.Add(new JsonObject { ["byteLength"] = data.Length, ["uri"] = "data:application/octet-stream;base64," + Convert.ToBase64String(data) });
        return accessors.Count - 1;
    }

    internal static Vector4 FromDegrees(Vector4 degrees)
    {
        var q = ModelBuilderDocument.Orientation(new(degrees.X, degrees.Y, degrees.Z));
        return Vector4.Normalize(new((float)q.X, (float)q.Y, (float)q.Z, (float)q.W));
    }

    internal static Vector4 Degrees(Vector4 q)
    {
        double x = q.X, y = q.Y, z = q.Z, w = q.W;
        double sinY = Math.Clamp(2 * (w*y-z*x), -1, 1);
        var singular = Math.Abs(sinY) > .9999998;
        var a = singular ? 2 * Math.Atan2(x, w) : Math.Atan2(2*(w*x+y*z), 1-2*(x*x+y*y));
        var b = singular ? Math.CopySign(Math.PI / 2, sinY) : Math.Asin(sinY);
        var c = singular ? 0 : Math.Atan2(2*(w*z+x*y), 1-2*(y*y+z*z));
        return new Vector4((float)a, (float)b, (float)c, 0) * (180 / MathF.PI);
    }
}
