using System.IO;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Windows.Media.Media3D;

namespace SlySdk.Native;

internal static partial class JetpackProject
{
    private readonly record struct Plume(int Node, int Outlet, Vector3D Shift, double Strength = 0);

    // Native trails are actor-relative. Add a pair of solid tapered cores
    // only on the known Astra rig, so they follow the animated exhaust lips.
    // In the bind pose each core fits inside a closed tank. Hosts without
    // ModelPose support and idle frames therefore show only the original pack.
    private static Plume[] AddAstraPlumes(ref byte[] model, JsonElement nodes,
        GltfModels.Part[] parts, JetpackRecipe recipe, GltfAnimation.Clip? clip)
    {
        if (!recipe.Flames || recipe.Strength <= 0) return [];
        if (FindNode(nodes, "Astra Pro chassis") >= 0)
            return AddProPlumes(ref model, nodes, parts, recipe, clip);
        if (nodes.GetArrayLength() != 43 || parts.Length != 43 ||
            model.Length > 1024 * 1024 - 16384 || parts.Sum(p => p.Triangles) > 16000 ||
            parts.Sum(p => p.Geometry.Positions.Count) > 98000 ||
            !Named(0,"Backplate") || !Named(7,"Pulse") || !Named(3,"Power core")) return [];
        // Never inject a core into an arbitrary imported model or a changed
        // housing. The standard two-particle emitter remains available there.
        var centers = new Point3D[2];
        var outlets = new Point3D[2];
        for (int i = 0; i < 2; i++)
        {
            string side = i == 0 ? "_L" : "_R";
            int tank = 11 + i * 16, lip = tank + 12;
            if (!Named(tank, "Tank" + side) || !Named(lip, "Exhaust lip" + side) ||
                !Named(lip - 1, "Nozzle" + side) || !Named(lip - 3, "Ignition" + side) ||
                parts.FirstOrDefault(p => p.NodeOrdinal == tank)?.Geometry.Bounds is not { } box ||
                parts.FirstOrDefault(p => p.NodeOrdinal == lip)?.Geometry.Bounds is not { } port ||
                box.SizeX is < .21 or > .23 || box.SizeZ is < .21 or > .23 || box.SizeY is < .56 or > .58 ||
                Math.Abs(box.Y - .397) > .005 || Math.Abs(port.Y) > .005 ||
                Math.Abs(box.X + box.SizeX / 2 - (i == 0 ? -.164 : .164)) > .005 ||
                Math.Abs(box.Z + box.SizeZ / 2 + .020) > .005) return [];
            centers[i] = new(box.X + box.SizeX / 2, box.Y + box.SizeY - .025, box.Z + box.SizeZ / 2);
            outlets[i] = new(port.X + port.SizeX / 2, port.Y + .0055, port.Z + port.SizeZ / 2);
        }
        if (clip != null)
        {
            var parents = GltfSkinning.ReadParents(nodes);
            var active = clip.Channels.Select(c => c.Node).ToHashSet();
            // The parked cores require two free pose slots.
            if (parts.Count(part => Moving(part.NodeOrdinal)) > 30) return [];
            bool Moving(int index)
            {
                while (index >= 0 && !active.Contains(index)) index = parents[index];
                return index >= 0;
            }
        }

        var root = GltfMaterialEdit.ReadDocument(model, out int jsonSize);
        var meshes = root["meshes"]!.AsArray();
        int mesh = meshes.Count;
        meshes.Add(PlumeMesh(root, recipe));
        var drawn = root["scenes"]![root["scene"]?.GetValue<int>() ?? 0]!["nodes"]!.AsArray();
        var result = new Plume[2];
        for (int i = 0; i < 2; i++)
        {
            var center = centers[i];
            var outlet = outlets[i];
            double cm = recipe.Attachment.Scale * 100;
            outlet.X = (outlets[0].X + outlets[1].X) / 2 + (i == 0 ? -1 : 1) * recipe.HalfSpanCm / cm;
            outlet.Z += (recipe.BackCm - 29) / cm;
            int index = root["nodes"]!.AsArray().Count;
            root["nodes"]!.AsArray().Add(new JsonObject
            {
                ["name"] = i == 0 ? "Astra flame L" : "Astra flame R", ["mesh"] = mesh,
                ["translation"] = new JsonArray(center.X, center.Y, center.Z)
            });
            drawn.Add(index);
            result[i] = new(index, 23 + i * 16, outlet - center);
        }
        var expanded = PlayerGlbBuffer.Pack(GltfMaterialEdit.WriteDocument(model, jsonSize, root));
        if (expanded.Length > 1024 * 1024) return [];
        SafeHouseGadgetModels.ValidateGlb(expanded);
        model = expanded;
        return result;

        bool Named(int index, string name) =>
            nodes[index].TryGetProperty("name", out var value) && value.GetString() == name;
    }

    private static JsonObject PlumeMesh(JsonObject root, JetpackRecipe recipe)
    {
        const int sides = 12;
        var rings = new (double Y, double Radius, double White)[]
        {
            (0,.60,.92), (.12,1,.75), (.34,.68,.4), (.58,.44,.12), (.8,.25,0), (1,.008,0)
        };
        var radius = .082 * Math.Min(1, recipe.Strength * 2);
        var length = Math.Min(.5, .374 * Math.Sqrt(recipe.Strength));
        var rgb = Convert.FromHexString(recipe.Color[1..]);
        var positions = new List<float>();
        var colors = new List<float>();
        var indices = new List<ushort>();
        for (int row = 0; row < rings.Length; row++)
        {
            var ring = rings[row];
            for (int side = 0; side < sides; side++)
            {
                var angle = side * Math.Tau / sides;
                positions.Add((float)(Math.Cos(angle) * radius * ring.Radius));
                positions.Add((float)(-length * ring.Y));
                positions.Add((float)(Math.Sin(angle) * radius * ring.Radius));
                foreach (var channel in rgb)
                {
                    double color = ring.White + (1 - ring.White) * channel / 255.0;
                    colors.Add((float)(color <= .04045 ? color / 12.92 : Math.Pow((color + .055) / 1.055, 2.4)));
                }
                if (row == 0) continue;
                int a = (row - 1) * sides + side, b = (row - 1) * sides + (side + 1) % sides;
                foreach (int index in new[] { a, b, a + sides, b, b + sides, a + sides }) indices.Add((ushort)index);
            }
        }
        return PackPlume(root, positions, colors, indices, new(-radius, -length, -radius), new(radius, 0, radius));
    }

    private static JsonObject PackPlume(JsonObject root, List<float> positions, List<float> colors,
        List<ushort> indices, JsonArray min, JsonArray max)
    {
        int pos = Accessor(positions.ToArray(), 5126), colorIndex = Accessor(colors.ToArray(), 5126);
        root["accessors"]![pos]!["min"] = min;
        root["accessors"]![pos]!["max"] = max;
        return new JsonObject
        {
            ["name"] = "Astra exhaust",
            ["primitives"] = new JsonArray(new JsonObject
            {
                ["attributes"] = new JsonObject { ["POSITION"] = pos, ["COLOR_0"] = colorIndex },
                ["indices"] = Accessor(indices.ToArray(), 5123)
            })
        };

        int Accessor(Array values, int component)
        {
            var buffers = root["buffers"]!.AsArray();
            var views = root["bufferViews"]!.AsArray();
            var accessors = root["accessors"]!.AsArray();
            var bytes = new byte[Buffer.ByteLength(values)];
            Buffer.BlockCopy(values, 0, bytes, 0, bytes.Length);
            int index = accessors.Count;
            accessors.Add(new JsonObject
            {
                ["bufferView"] = views.Count, ["componentType"] = component,
                ["count"] = component == 5126 ? values.Length / 3 : values.Length,
                ["type"] = component == 5126 ? "VEC3" : "SCALAR"
            });
            views.Add(new JsonObject { ["buffer"] = buffers.Count, ["byteLength"] = bytes.Length });
            buffers.Add(new JsonObject
            {
                ["byteLength"] = bytes.Length,
                ["uri"] = "data:application/octet-stream;base64," + Convert.ToBase64String(bytes)
            });
            return index;
        }
    }
}
