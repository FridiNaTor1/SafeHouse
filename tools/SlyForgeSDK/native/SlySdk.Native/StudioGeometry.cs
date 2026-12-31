using System.IO;
using System.Numerics;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Windows.Media.Imaging;
using System.Windows.Media.Media3D;
using Channel = SlySdk.Native.GltfAnimation.ChannelPath;
using Quat = System.Numerics.Quaternion;

namespace SlySdk.Native;

// The GLB is authoritative. The editable sidecar is only a hint for primitive
// types, pivot coordinates and a still-current Inspector UV transform.
internal static class StudioGeometry
{
    private sealed class Scene
    {
        internal readonly byte[] Data;
        internal readonly JsonObject Root;
        internal readonly JsonArray Nodes;
        internal readonly JsonElement Elements;
        internal readonly int[] Parents;
        internal readonly int Bin;
        internal readonly GltfModels.Part[] Parts;
        internal readonly GltfAnimation? Animation;

        internal Scene(byte[] glb)
        {
            Data = PlayerGlbBuffer.Pack(glb);
            Root = GltfMaterialEdit.ReadDocument(Data, out int json);
            Bin = 28 + json;
            Nodes = Root["nodes"]?.AsArray() ?? throw new InvalidDataException("This GLB has no objects.");
            if (Root["skins"]?.AsArray().Count > 0 || Nodes.Any(n => n?["skin"] != null))
                throw new InvalidDataException("A skinned mesh cannot be edited as rigid parts. Use the rig editor or export an unskinned copy.");
            if (Root["scenes"]?.AsArray().Count != 1 || Root["extensionsRequired"]?.AsArray().Count > 0 ||
                Nodes.Any(n => n?["camera"] != null || n?["extensions"] != null || n?["weights"] != null))
                throw new InvalidDataException("Use one GLB scene with ordinary mesh objects, without cameras, instancing or required extensions.");
            foreach (var mesh in Root["meshes"]!.AsArray())
                foreach (var primitive in mesh!["primitives"]!.AsArray())
                {
                    if (primitive!["targets"] != null || primitive["extensions"] != null ||
                        (primitive["mode"]?.GetValue<int>() ?? 4) != 4 ||
                        primitive["attributes"]!.AsObject().Any(a => a.Key is not ("POSITION" or "NORMAL" or "TEXCOORD_0")))
                        throw new InvalidDataException("Use triangle meshes with positions, normals and one UV set. Bake vertex colors and morphs first.");
                }
            foreach (var material in Root["materials"]?.AsArray() ?? [])
            {
                var pbr = material!["pbrMetallicRoughness"];
                var texture = pbr?["baseColorTexture"];
                if ((material["alphaMode"]?.GetValue<string>() ?? "OPAQUE") != "OPAQUE" ||
                    material["extensions"] != null || material["normalTexture"] != null || material["occlusionTexture"] != null ||
                    material["emissiveTexture"] != null || pbr?["metallicRoughnessTexture"] != null ||
                    texture?["extensions"] != null || (texture?["texCoord"]?.GetValue<int>() ?? 0) != 0)
                    throw new InvalidDataException("Bake the material to an opaque base color and a single texture on UV set 0 before editing.");
            }
            Elements = JsonSerializer.SerializeToElement(Nodes);
            Parents = GltfSkinning.ReadParents(Elements);
            if (Root["animations"]?.AsArray().Count > 0)
            {
                Animation = GltfModels.ReadAnimation(Data);
                foreach (var clip in Animation.Clips)
                    if (clip.Error != null) throw new InvalidDataException($"Animation '{clip.Name}' cannot be retained. {clip.Error}");
            }
            Parts = Animation?.Parts.ToArray() ?? GltfModels.Read(Data).ToArray();
            if (Parts.Length > ModelBuilderDocument.MaxParts || Parts.Sum(p => p.Triangles) > 32768)
                throw new InvalidDataException("Reduce the model to 2,048 parts and 32,768 triangles before editing.");
            if (Parts.Select(p => p.NodeOrdinal).Distinct().Count() != Nodes.Count(n => n!["mesh"] != null))
                throw new InvalidDataException("Remove hidden or unsupported mesh objects before opening this model.");
        }

        internal Matrix3D World(int id)
        {
            Matrix3D result = Matrix3D.Identity;
            for (int i = id; i >= 0; i = Parents[i]) result.Append(GltfModels.NodeTransform(Elements[i]));
            if (!result.HasInverse) throw new InvalidDataException($"Object {id} has a singular transform. Apply its scale first.");
            return result;
        }

        internal string Name(int id) => Nodes[id]!["name"]?.GetValue<string>() ?? $"Object {id + 1}";

        internal JsonObject Primitive(int slot)
        {
            int node = Parts[slot].NodeOrdinal;
            int mesh = Nodes[node]!["mesh"]!.GetValue<int>();
            int primitive = slot;
            while (primitive > 0 && Parts[primitive - 1].NodeOrdinal == node) --primitive;
            return Root["meshes"]![mesh]!["primitives"]![slot - primitive]!.AsObject();
        }

        internal byte[]? Texture(GltfModels.Part part)
        {
            if (part.MaterialIndex is not int material || Root["materials"]![material]!["pbrMetallicRoughness"]?["baseColorTexture"] is not { } binding)
                return null;
            if (part.BaseColor == null) throw new InvalidDataException("A texture is missing its image or UV coordinates.");
            var pixels = part.BaseColor.SourcePixels;
            if ((long)pixels.PixelWidth * pixels.PixelHeight > 4_194_304)
                throw new InvalidDataException("Use base color textures of up to four megapixels in the model editor.");
            int texture = binding["index"]!.GetValue<int>();
            int source = Root["textures"]![texture]!["source"]!.GetValue<int>();
            var image = Root["images"]![source]!;
            var view = Root["bufferViews"]![image["bufferView"]!.GetValue<int>()]!;
            if (image["mimeType"]?.GetValue<string>() == "image/png")
                return Data.AsSpan(Bin + (view["byteOffset"]?.GetValue<int>() ?? 0), view["byteLength"]!.GetValue<int>()).ToArray();
            // The editor stores PNG. Decode a JPEG once, without applying the color factor.
            using var stream = new MemoryStream();
            var encoder = new PngBitmapEncoder();
            encoder.Frames.Add(BitmapFrame.Create(part.BaseColor.SourcePixels));
            encoder.Save(stream);
            return stream.ToArray();
        }
    }

    private readonly record struct Pose(Vector3 Position, Quat Rotation, Vector3 Scale)
    {
        internal static Pose From(Matrix3D m)
        {
            var matrix = new Matrix4x4((float)m.M11, (float)m.M12, (float)m.M13, 0,
                (float)m.M21, (float)m.M22, (float)m.M23, 0, (float)m.M31, (float)m.M32, (float)m.M33, 0,
                (float)m.OffsetX, (float)m.OffsetY, (float)m.OffsetZ, 1);
            if (!Matrix4x4.Decompose(matrix, out var scale, out var rotation, out var position) ||
                !(scale.X >= .001 && scale.Y >= .001 && scale.Z >= .001))
                throw new InvalidDataException("Apply negative scale or shear in Blender before editing the mesh.");
            rotation = Quat.Normalize(rotation);
            var composed = Matrix4x4.CreateScale(scale) * Matrix4x4.CreateFromQuaternion(rotation);
            for (int row = 0; row < 3; row++)
                for (int col = 0; col < 3; col++)
                    if (Math.Abs(matrix[row, col] - composed[row, col]) > 1e-5 * Math.Max(1, scale[row]))
                        throw new InvalidDataException("Apply parent shear before editing this model.");
            return new(position, rotation, scale);
        }
    }

    internal static ModelBuilderDocument Read(byte[] packedGlb, string name, byte[]? builder,
        string? ambiguousBindingError = null)
    {
        var scene = new Scene(packedGlb);
        ModelBuilderDocument? hint = null;
        if (builder is { Length: > 0 })
        {
            try { hint = ModelBuilderDocument.Read(builder); }
            catch (Exception ex) when (ex is InvalidDataException or JsonException or ArgumentException)
            { /* An obsolete source must not replace the current GLB. */ }
        }
        var names = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        var mounts = new List<ModelBuilderAttachmentPoint>();
        for (int i = 0; i < scene.Nodes.Count; i++)
        {
            var node = scene.Nodes[i]!;
            if (!IsMount(node)) continue;
            var kind = node["extras"]!["slyForgeAttachmentType"]!.GetValue<string>();
            if (!Enum.TryParse<ModelBuilderAttachmentKind>(kind, true, out var type) || !names.Add(scene.Name(i)))
                throw new InvalidDataException("Give each mount a unique name and a valid attachment type.");
            var pose = Pose.From(scene.World(i));
            mounts.Add(new(scene.Name(i), type, Point(pose.Position), Angles(pose.Rotation)));
        }
        var parts = new ModelBuilderPart[scene.Parts.Length];
        for (int slot = 0; slot < parts.Length; slot++)
        {
            int id = scene.Parts[slot].NodeOrdinal;
            string stem = scene.Name(id);
            // Auto-generated labels are suitable for display only. When restoring a rig,
            // the next primitive of Door must not take over a missing Door_2 binding.
            if (ambiguousBindingError != null &&
                (scene.Nodes[id]?["name"] == null || string.IsNullOrWhiteSpace(stem) || names.Contains(stem)))
                throw new InvalidDataException(ambiguousBindingError);
            if (string.IsNullOrWhiteSpace(stem)) stem = $"Object {id + 1}";
            if (stem.Length > 90) throw new InvalidDataException("Shorten GLB object names to 90 characters before editing.");
            string label = stem;
            for (int n = 2; !names.Add(label); n++)
            {
                var suffix = $"_{n}";
                label = stem[..Math.Min(stem.Length, 90 - suffix.Length)] + suffix;
            }
            var basis = hint?.Parts.FirstOrDefault(p => p.Name.Equals(label, StringComparison.OrdinalIgnoreCase));
            parts[slot] = Part(scene, slot, label, basis);
        }
        var result = new ModelBuilderDocument(name, parts, PreservePartPivots: true,
            AttachmentPoints: mounts.Count == 0 ? null : mounts.ToArray());
        result.Validate();
        return result;
    }

    private static bool IsMount(JsonNode node) => node["mesh"] == null &&
        node["extras"] is JsonObject extras && extras["slyForgeAttachmentType"] != null;
    private static ModelBuilderPoint Point(Vector3 v) => new(v.X, v.Y, v.Z);
    private static ModelBuilderPoint Angles(Quat q)
    {
        var d = RigWorkshopDocument.Degrees(new(q.X, q.Y, q.Z, q.W));
        return new(d.X, d.Y, d.Z);
    }

    private static ModelBuilderPart Part(Scene scene, int slot, string name, ModelBuilderPart? basis)
    {
        var original = scene.Parts[slot];
        var mesh = original.Geometry;
        var indices = mesh.TriangleIndices;
        if (original.Triangles is < 1 or > 4096 || indices.Count % 3 != 0)
            throw new InvalidDataException($"'{name}' needs between 1 and 4,096 complete triangles. Split this object first.");
        var world = scene.World(original.NodeOrdinal);
        var pose = Pose.From(world);
        var inverse = world;
        inverse.Invert();
        var pivot = basis == null ? default : ModelBuilderDocument.PivotOf(basis);
        var origin = world.Transform(new Point3D(-pivot.X, -pivot.Y, -pivot.Z));
        var vertices = new List<ModelBuilderPoint>();
        var byPoint = new Dictionary<Point3D, int>();
        var color = original.Color;
        var hex = original.MaterialIndex == null ? "#FFFFFF" : $"#{color.R:X2}{color.G:X2}{color.B:X2}";
        var uvScale = new ModelBuilderUv(1, 1);
        ModelBuilderUv offset = default;
        if (basis != null && mesh.TextureCoordinates.Count != 0 &&
            (basis.UvScale != uvScale || basis.UvOffset != default))
        {
            var expected = ModelBuilderDocument.Mesh(basis).Geometry.TextureCoordinates;
            if (expected.Count == indices.Count && indices.Select((i, j) => (mesh.TextureCoordinates[i] - expected[j]).Length < .00001).All(ok => ok))
            {
                uvScale = basis.UvScale;
                offset = basis.UvOffset;
            }
        }
        ModelBuilderCorner Corner(int index)
        {
            int i = indices[index];
            var p = mesh.Positions[i];
            if (!byPoint.TryGetValue(p, out int vertex))
            {
                var local = inverse.Transform(p);
                byPoint[p] = vertex = vertices.Count;
                vertices.Add(new(local.X + pivot.X, local.Y + pivot.Y, local.Z + pivot.Z));
            }
            var uv = mesh.TextureCoordinates.Count > 0 ? mesh.TextureCoordinates[i] : default;
            return new(vertex, new((uv.X - offset.U) / uvScale.U, (uv.Y - offset.V) / uvScale.V));
        }

        var triangles = new ModelBuilderTriangle[original.Triangles];
        for (int i = 0; i < triangles.Length; i++)
            triangles[i] = new(i, Corner(3 * i), Corner(3 * i + 1), Corner(3 * i + 2));
        if (vertices.Count > 2048) throw new InvalidDataException($"Split '{name}' into parts of at most 2,048 vertices.");
        GroupFaces(vertices, triangles);
        var result = new ModelBuilderPart(name, basis?.Shape ?? ModelBuilderShape.Box, vertices.ToArray(),
            new(origin.X, origin.Y, origin.Z), Angles(pose.Rotation), Point(pose.Scale), hex, uvScale, offset,
            scene.Texture(original), triangles, pivot) { ImportedMesh = true, ImportSlot = slot };
        if (ModelBuilderDocument.Mesh(result).Geometry.TriangleIndices.Count != indices.Count)
            throw new InvalidDataException($"'{name}' contains a collapsed triangle. Repair it before opening the model.");
        return result;
    }

    private static void GroupFaces(List<ModelBuilderPoint> points, ModelBuilderTriangle[] triangles)
    {
        // Weld positions, but keep one UV per corner. Merge a triangulation
        // diagonal only when the two triangles share a plane and a UV edge.
        var normal = new Vector3D[triangles.Length];
        var parents = Enumerable.Range(0, triangles.Length).ToArray();
        var edges = new Dictionary<(ModelBuilderCorner, ModelBuilderCorner), int>();
        int Head(int i)
        {
            while (parents[i] != i) { parents[i] = parents[parents[i]]; i = parents[i]; }
            return i;
        }
        for (int i = 0; i < triangles.Length; i++)
        {
            var t = triangles[i];
            var a = points[t.A.Vertex].ToPoint();
            normal[i] = Vector3D.CrossProduct(points[t.B.Vertex].ToPoint() - a, points[t.C.Vertex].ToPoint() - a);
            if (normal[i].LengthSquared <= 1e-28) throw new InvalidDataException("Repair zero-area triangles before editing this model.");
            normal[i].Normalize();
            for (int c = 0; c < 3; c++)
            {
                var start = t.Corner(c);
                var end = t.Corner((c + 1) % 3);
                if (edges.TryGetValue((end, start), out int other) && Vector3D.DotProduct(normal[i], normal[other]) > 1 - 1e-9)
                    parents[Head(i)] = Head(other);
                edges[(start, end)] = i;
            }
        }
        var faces = new Dictionary<int, int>();
        for (int i = 0; i < triangles.Length; i++)
        {
            int root = Head(i);
            faces.TryAdd(root, faces.Count);
            triangles[i] = triangles[i] with { Face = faces[root] };
        }
    }

    internal static byte[] Apply(byte[] previousGlb, ModelBuilderDocument before, ModelBuilderDocument edited)
    {
        var scene = new Scene(previousGlb);
        if (before.Parts.Length != scene.Parts.Length)
            throw new InvalidDataException("This model changed outside the editor. Reopen it before applying your changes.");
        if (edited.DoorMotions is { Length: > 0 })
            throw new InvalidDataException("Keep the existing GLB animation and edit additional clips in the rig editor.");
        if ((before with { ArtifactSha256 = null }).Encode().AsSpan()
            .SequenceEqual((edited with { ArtifactSha256 = null }).Encode())) return scene.Data;
        var export = edited with { PreservePartPivots = true };
        var bytes = export.BuildGlb();
        var root = GltfMaterialEdit.ReadDocument(bytes, out int json);
        var nodes = root["nodes"]!.AsArray();
        var mapped = Enumerable.Range(0, scene.Nodes.Count).Select(_ => new List<int>()).ToArray();
        var originalNames = before.Parts.Select((part, i) => (part.Name, i)).ToDictionary(x => x.Name, x => x.i,
            StringComparer.OrdinalIgnoreCase);
        var names = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        for (int i = 0; i < edited.Parts.Length; i++)
        {
            var part = edited.Parts[i];
            if (!names.Add(part.Name)) throw new InvalidDataException($"Choose a unique name for '{part.Name}'.");
            int slot = part.ImportSlot ?? originalNames.GetValueOrDefault(part.Name, -1);
            if ((uint)slot >= scene.Parts.Length) continue;
            var old = before.Parts[slot];
            int oldId = scene.Parts[slot].NodeOrdinal;
            if (old.Name == part.Name || !edited.Parts.Any(p => p.Name == old.Name && p.ImportSlot == slot))
                mapped[oldId].Add(i);
            if (scene.Nodes[oldId]!["extras"] is { } extras) nodes[i]!["extras"] = extras.DeepClone();
            PreserveMaterial(scene, root, i, slot, old, part);
            PreserveNormals(scene, root, i, slot, old, part, bytes, 28 + json);
        }

        // Preserve empty rig pivots and their compensation nodes. New parts
        // stay at scene level. Builder coordinates are world-space, so child
        // transforms must be put back into the original parent space.
        for (int id = 0; id < scene.Nodes.Count; id++)
        {
            var original = scene.Nodes[id]!;
            if (original["mesh"] != null) continue;
            if (IsMount(original))
            {
                int mount = Array.FindIndex(edited.AttachmentPoints ?? [], a => a.Name == scene.Name(id));
                if (mount >= 0) mapped[id].Add(edited.Parts.Length + mount);
                continue;
            }
            var empty = original.DeepClone().AsObject();
            empty.Remove("children");
            mapped[id].Add(nodes.Count);
            nodes.Add(empty);
        }
        var children = new HashSet<int>();
        for (int id = 0; id < scene.Nodes.Count; id++)
        {
            int parent = scene.Parents[id];
            if (parent < 0 || mapped[id].Count == 0) continue;
            if (mapped[parent].Count != 1 || scene.Nodes[parent]!["mesh"] != null || IsMount(scene.Nodes[parent]!))
                throw new InvalidDataException($"'{scene.Name(id)}' has a mesh or mount parent. Parent it to a separate empty pivot before editing.");
            var holder = nodes[mapped[parent][0]]!;
            holder["children"] ??= new JsonArray();
            foreach (int child in mapped[id])
            {
                holder["children"]!.AsArray().Add(child);
                children.Add(child);
                if (scene.Nodes[id]!["mesh"] == null && !IsMount(scene.Nodes[id]!)) continue;
                var parentBasis = scene.World(parent);
                parentBasis.Invert();
                var local = GltfModels.NodeTransform(JsonSerializer.SerializeToElement(nodes[child])) * parentBasis;
                var pose = Pose.From(local);
                nodes[child]!["translation"] = new JsonArray(pose.Position.X, pose.Position.Y, pose.Position.Z);
                nodes[child]!["rotation"] = new JsonArray(pose.Rotation.X, pose.Rotation.Y, pose.Rotation.Z, pose.Rotation.W);
                nodes[child]!["scale"] = new JsonArray(pose.Scale.X, pose.Scale.Y, pose.Scale.Z);
            }
        }
        var roots = new JsonArray();
        for (int i = 0; i < nodes.Count; i++) if (!children.Contains(i)) roots.Add(i);
        root["scenes"]![0]!["nodes"] = roots;
        if (scene.Root["extras"] is { } metadata) root["extras"] = metadata.DeepClone();
        if (scene.Animation != null) RestoreClips(scene, root, mapped);
        var result = PlayerGlbBuffer.Pack(GltfMaterialEdit.WriteDocument(bytes, json, root));
        if (scene.Animation != null)
        {
            var motion = GltfModels.ReadAnimation(result);
            if (motion.Clips.Any(c => c.Error != null) || motion.Clips.Length != scene.Animation.Clips.Length)
                throw new InvalidDataException("The edited mesh could not retain every animation clip.");
        }
        return result;
    }

    private static void PreserveMaterial(Scene source, JsonObject root, int index, int slot,
        ModelBuilderPart original, ModelBuilderPart edit)
    {
        if (source.Parts[slot].MaterialIndex is not int id) return;
        var material = source.Root["materials"]![id]!.DeepClone().AsObject();
        var current = root["materials"]![index]!["pbrMetallicRoughness"]!;
        material["pbrMetallicRoughness"] ??= new JsonObject();
        var pbr = material["pbrMetallicRoughness"]!.AsObject();
        if (!string.Equals(edit.Hex, original.Hex, StringComparison.OrdinalIgnoreCase))
            pbr["baseColorFactor"] = current["baseColorFactor"]!.DeepClone();
        if (current["baseColorTexture"] is not { } image) pbr.Remove("baseColorTexture");
        else
        {
            var binding = image.DeepClone();
            if (pbr["baseColorTexture"]?["index"] is { } oldIndex &&
                source.Root["textures"]![oldIndex.GetValue<int>()]!["sampler"] is { } sampler)
            {
                root["samplers"] ??= source.Root["samplers"]!.DeepClone();
                var textures = root["textures"]!.AsArray();
                var texture = textures[binding["index"]!.GetValue<int>()]!.DeepClone();
                texture["sampler"] = sampler.DeepClone();
                binding["index"] = textures.Count;
                textures.Add(texture);
            }
            pbr["baseColorTexture"] = binding;
        }
        root["materials"]![index] = material;
    }

    private static void PreserveNormals(Scene source, JsonObject root, int index, int slot, ModelBuilderPart original,
        ModelBuilderPart edit, byte[] output, int offset)
    {
        // Builder export expands indexed triangles. Keep smooth source normals
        // per corner for color, UV, pivot and TRS edits, even across a UV seam.
        if (source.Primitive(slot)["attributes"]?["NORMAL"] is not { } attribute ||
            !original.Vertices.SequenceEqual(edit.Vertices) || original.Topology is not { } old ||
            edit.Topology is not { } next || old.Length != next.Length) return;
        for (int i = 0; i < old.Length; i++)
            for (int j = 0; j < 3; j++)
                if (old[i].Corner(j).Vertex != next[i].Corner(j).Vertex) return;
        var accessor = source.Root["accessors"]![attribute.GetValue<int>()]!;
        if (accessor["componentType"]!.GetValue<int>() != 5126 || accessor["type"]!.GetValue<string>() != "VEC3" ||
            accessor["sparse"] != null) throw new InvalidDataException("Use ordinary floating point normals on this mesh.");
        var view = source.Root["bufferViews"]![accessor["bufferView"]!.GetValue<int>()]!;
        int stride = view["byteStride"]?.GetValue<int>() ?? 12;
        int length = view["byteLength"]!.GetValue<int>();
        int start = source.Bin + (view["byteOffset"]?.GetValue<int>() ?? 0);
        int entry = accessor["byteOffset"]?.GetValue<int>() ?? 0;
        var outputId = root["meshes"]![index]!["primitives"]![0]!["attributes"]!["NORMAL"]!.GetValue<int>();
        var target = root["accessors"]![outputId]!;
        var targetView = root["bufferViews"]![target["bufferView"]!.GetValue<int>()]!;
        int destination = offset + targetView["byteOffset"]!.GetValue<int>();
        var corners = source.Parts[slot].Geometry.TriangleIndices;
        if (target["count"]!.GetValue<int>() != corners.Count || stride < 12 || entry < 0)
            throw new InvalidDataException("The authored normals cannot be mapped to the edited mesh.");
        for (int i = 0; i < corners.Count; i++)
        {
            long cursor = entry + (long)corners[i] * stride;
            if (cursor > length - 12) throw new InvalidDataException("A vertex normal is outside the GLB buffer.");
            source.Data.AsSpan(start + (int)cursor, 12).CopyTo(output.AsSpan(destination + i * 12, 12));
        }
    }

    private static void RestoreClips(Scene scene, JsonObject root, List<int>[] mapped)
    {
        var clips = new JsonArray();
        var nodes = JsonSerializer.SerializeToElement(root["nodes"]);
        foreach (var clip in scene.Animation!.Clips)
        {
            var target = new JsonObject { ["name"] = clip.Name, ["samplers"] = new JsonArray(), ["channels"] = new JsonArray() };
            if (scene.Root["animations"]![clips.Count]!["extras"] is { } extras) target["extras"] = extras.DeepClone();
            clips.Add(target);
            foreach (var channel in clip.Channels)
            {
                if (mapped[channel.Node].Count == 0)
                    throw new InvalidDataException($"'{scene.Name(channel.Node)}' is used by '{clip.Name}'. Keep the animated object or remove its track first.");
                foreach (int id in mapped[channel.Node])
                {
                    var old = Pose.From(GltfModels.NodeTransform(scene.Elements[channel.Node]));
                    var next = Pose.From(GltfModels.NodeTransform(nodes[id]));
                    var change = next.Rotation * Quat.Inverse(old.Rotation);
                    Vector4 Rebase(Vector4 v)
                    {
                        var xyz = new Vector3(v.X, v.Y, v.Z);
                        if (channel.Path == Channel.Translation) return new(next.Position + (xyz - old.Position), 0);
                        if (channel.Path == Channel.Scale) return new(next.Scale * (xyz / old.Scale), 0);
                        var q = Quat.Normalize(change * new Quat(xyz, v.W));
                        return new(q.X, q.Y, q.Z, q.W);
                    }
                    RigWorkshopDocument.AddTrack(root, target, id, channel.Path,
                        channel.Times.Select(t => (float)t).ToArray(), channel.Values.Select(Rebase).ToArray(), channel.Step);
                }
            }
        }
        root["animations"] = clips;
    }
}
