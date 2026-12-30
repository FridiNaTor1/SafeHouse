using System.Text.Json;
using System.Text.Json.Nodes;
using System.Windows.Media.Media3D;

namespace SlySdk.Native;

internal static partial class JetpackProject
{
    // Blender may reorder nodes or split one node into several materials.
    // Resolve only unique names and check the active geometry in model space.
    private static int FindNode(JsonElement nodes, string name)
    {
        int found = -1, index = -1;
        foreach (var node in nodes.EnumerateArray())
        {
            index++;
            if (!node.TryGetProperty("name", out var value) || value.ValueKind != JsonValueKind.String ||
                !value.ValueEquals(name)) continue;
            if (found >= 0) return -1;
            found = index;
        }
        return found;
    }

    private static Plume[] AddProPlumes(ref byte[] model, JsonElement nodes, GltfModels.Part[] parts,
        JetpackRecipe recipe, GltfAnimation.Clip? clip)
    {
        const int layers = 4;
        if (parts.Length + 2 * layers > 64 || Bounds("Astra Pro chassis", out _).IsEmpty ||
            parts.Any(p => nodes[p.NodeOrdinal].TryGetProperty("name", out var name) &&
                name.ValueKind == JsonValueKind.String && name.GetString()!.StartsWith("Astra flame ", StringComparison.Ordinal)))
            return [];

        Rect3D Bounds(string name, out int index)
        {
            index = FindNode(nodes, name);
            var box = Rect3D.Empty;
            foreach (var part in parts)
                if (part.NodeOrdinal == index) box.Union(part.Geometry.Bounds);
            return box;
        }

        var lips = new int[2];
        var parked = new Point3D[2];
        var ports = new Point3D[2];
        double cm = recipe.Attachment.Scale * 100;
        for (int i = 0; i < 2; i++)
        {
            int sign = i == 0 ? -1 : 1;
            string side = i == 0 ? "_L" : "_R";
            var tank = Bounds("Tank" + side, out _);
            var nozzle = Bounds("Nozzle" + side, out _);
            var lip = Bounds("Exhaust lip" + side, out lips[i]);
            bool OnAxis(Rect3D b) => !b.IsEmpty && Math.Abs(b.X + b.SizeX * .5 - sign * .164) < .005
                && Math.Abs(b.Z + b.SizeZ * .5 + .020) < .005;
            if (!OnAxis(tank) || !OnAxis(nozzle) || !OnAxis(lip) ||
                tank.SizeX is < .20 or > .25 || tank.SizeZ is < .20 or > .25 ||
                tank.Y > .45 || tank.Y + tank.SizeY < .85 || Math.Abs(lip.Y) > .005 ||
                lip.SizeX is < .145 or > .26 || lip.SizeZ is < .145 or > .26)
                return [];
            // The closed tank encloses Y=.45..85. Each segment fits there
            // independently, even at full strength on hosts with no pose API.
            parked[i] = new(tank.X + tank.SizeX / 2, .837, tank.Z + tank.SizeZ / 2);
            ports[i] = new(sign * recipe.HalfSpanCm / cm, lip.Y + .0055,
                lip.Z + lip.SizeZ / 2 + (recipe.BackCm - 29) / cm);
        }
        if (clip != null)
        {
            var parents = GltfSkinning.ReadParents(nodes);
            var active = clip.Channels.Select(c => c.Node).ToHashSet();
            bool Moving(int node)
            {
                while (node >= 0 && !active.Contains(node)) node = parents[node];
                return node >= 0;
            }
            if (parts.Select(p => p.NodeOrdinal).Distinct().Count(Moving) + 2 * layers > 32) return [];
        }

        var root = GltfMaterialEdit.ReadDocument(model, out int jsonSize);
        var meshes = root["meshes"]!.AsArray();
        var scene = root["scenes"]![root["scene"]?.GetValue<int>() ?? 0]!["nodes"]!.AsArray();
        var targets = root["nodes"]!.AsArray();
        int mesh = meshes.Count;
        var offsets = new double[layers];
        int triangles = parts.Sum(p => p.Triangles), vertices = parts.Sum(p => p.Geometry.Positions.Count);
        for (int layer = 0; layer < layers; layer++)
            meshes.Add(ProPlumeMesh(root, recipe, layer, out offsets[layer], ref triangles, ref vertices));
        if (triangles > 16384 || vertices > 98304) return [];

        var result = new List<Plume>();
        for (int side = 0; side < 2; side++)
        for (int layer = 0; layer < layers; layer++)
        {
            int node = targets.Count;
            var center = parked[side];
            targets.Add(new JsonObject
            {
                ["name"] = "Astra flame " + (side == 0 ? "L " : "R ") + layer,
                ["mesh"] = mesh + layer,
                ["translation"] = new JsonArray(center.X, center.Y, center.Z)
            });
            scene.Add(node);
            var shift = ports[side] - center;
            shift.Y -= offsets[layer];
            result.Add(new(node, lips[side], shift, recipe.Strength));
        }
        var expanded = PlayerGlbBuffer.Pack(GltfMaterialEdit.WriteDocument(model, jsonSize, root));
        if (expanded.Length > 1024 * 1024) return [];
        SafeHouseGadgetModels.ValidateGlb(expanded);
        model = expanded;
        return result.ToArray();
    }

    private static double JetLength(double strength) => .445 * Math.Sqrt(strength);
    private static double JetRadius(double strength) => .068 * Math.Min(1, strength * 2);

    // One white-hot throat, a pulsing train of shock cells and two staggered
    // sets of thin curved filaments. All four rigid sections overlap, so the
    // guest can vary the exposed length without scaling or moving the mouth.
    private static JsonObject ProPlumeMesh(JsonObject root, JetpackRecipe recipe, int layer,
        out double offset, ref int triangles, ref int vertices)
    {
        (double Depth, double Width, double White, double Drift)[] rings = layer switch
        {
            0 => [
                (0,.90,.96,0), (.04,.97,1,0), (.08,.99,.97,0), (.15,.88,.62,0),
                (.22,.73,.77,0), (.26,.68,.98,0), (.34,.65,.49,0), (.40,.61,.23,0),
                (.47,.54,.36,0), (.53,.39,.2,0), (.575,.02,.22,0)
            ],
            1 => [
                (.39,.21,.26,0), (.46,.46,.31,0), (.545,.43,.65,0), (.635,.35,.17,0),
                (.71,.34,.06,0), (.742,.29,.36,0), (.83,.19,.015,0), (.91,.10,.06,0), (.965,.008,0,0)
            ],
            _ => [
                (.175,.06,.86,.46), (.26,.14,.67,.67), (.34,.16,.29,.73), (.43,.135,.12,.66),
                (.55,.102,.22,.52), (.635,.064,.03,.45), (.70,.033,0,.39), (.75,.006,0,.31)
            ]
        };
        int sides = layer == 0 ? 20 : layer == 1 ? 14 : 8;
        int strands = layer < 2 ? 1 : 3;
        var radius = JetRadius(recipe.Strength);
        var length = JetLength(recipe.Strength);
        offset = rings[0].Depth * length;
        var rgb = Convert.FromHexString(recipe.Color[1..]);
        var positions = new List<float>();
        var colors = new List<float>();
        var indices = new List<ushort>();
        var box = Rect3D.Empty;
        for (int strand = 0; strand < strands; strand++)
        for (int row = 0; row < rings.Length; row++)
        {
            var (depth, width, white, drift) = rings[row];
            var angle = strand * Math.Tau / strands + layer * 1.07 + depth * 1.18;
            int first = positions.Count / 3;
            for (int side = 0; side < sides; side++)
            {
                double theta = side * Math.Tau / sides;
                double eddy = .66 * Math.Sin(3 * theta + 5 * depth) + .34 * Math.Cos(5 * theta - 8 * depth);
                double extent = width * (1 + eddy * depth * .23);
                float x = (float)(radius * (extent * Math.Cos(theta) + drift * Math.Cos(angle)));
                float y = (float)((offset - length * depth) * (1 - .055 * strand));
                float z = (float)(radius * (extent * Math.Sin(theta) + drift * Math.Sin(angle)));
                positions.AddRange([x, y, z]);
                box.Union(new Point3D(x, y, z));
                // The attachment renderer reads opaque linear vertex colours.
                double hot = Math.Clamp(white + eddy * .23 * Math.Sin(Math.PI * depth), 0, 1);
                foreach (var channel in rgb)
                {
                    double color = hot + (1 - hot) * channel / 255.0;
                    colors.Add((float)(color <= .04045 ? color / 12.92 : Math.Pow((color + .055) / 1.055, 2.4)));
                }
                if (row == 0) continue;
                int a = first - sides + side, b = first - sides + (side + 1) % sides;
                foreach (int index in new[] { a, b, a + sides, b, b + sides, a + sides }) indices.Add((ushort)index);
            }
        }
        vertices += 2 * positions.Count / 3;
        triangles += 2 * indices.Count / 3;
        return PackPlume(root, positions, colors, indices, new(box.X, box.Y, box.Z),
            new(box.X + box.SizeX, box.Y + box.SizeY, box.Z + box.SizeZ));
    }

    // Animation speed controls the authored clip only. Derive gas motion from
    // simulation seconds, using smooth periodic waves without a WASM math import.
    private static string ExhaustMotion(Plume jet) => $$"""
        inline float burnTime = 0.f;
        inline void advanceFlow(bool active, float dt) {
            burnTime = active ? burnTime + dt : 0.f;
            if (burnTime >= 8.f) burnTime -= 8.f;
        }
        inline float wave(float phase) {
            const float x = 1.f - 4.f * __builtin_fabsf(phase - __builtin_floorf(phase + .5f));
            return x * (1.5f - .5f * x * x);
        }
        inline PoseVector flow(const Part& part) {
            constexpr unsigned first = {{jet.Node}};
            constexpr float radius = {{Float(JetRadius(jet.Strength))}};
            constexpr float length = {{Float(JetLength(jet.Strength))}};
            auto d = part.shift;
            if (part.node < first) return d;
            const unsigned id = part.node - first;
            if (id % 4 == 0) return d;  // Core stays centred on the animated lip.
            const float t = burnTime;
            const float phase = id * .319f;
            const float pressure = .55f * wave(t * 4.875f + (id / 4) * .267f)
                                 + .31f * wave(t * 9.625f + phase) + .14f * wave(t * 16.25f - phase);
            const bool tail = id % 4 == 1;
            const float rise = t < .1f ? .1f - t : 0.f;
            d.y += length * (rise - (tail ? .083f : .056f) * pressure);
            d.x += radius * .072f * wave(t * 6.875f + phase);
            d.z += radius * .064f * wave(t * 8.25f - phase);
            return d;
        }
        """;
}
