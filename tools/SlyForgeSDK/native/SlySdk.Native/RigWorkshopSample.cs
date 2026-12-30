using System.IO;
using System.Numerics;
using System.Text.Json.Nodes;

namespace SlySdk.Native;

// A self-contained desktop lamp with one rigid influence per vertex, built with the public model primitives.
internal static class RigWorkshopSample
{
    internal static byte[] Build()
    {
        const string ink = "#34445F", brass = "#FFB459", mint = "#36CEB9", ivory = "#E8F0E7";
        var parts = new List<ModelBuilderPart>();
        var joints = new List<int>();
        void Part(string name, int joint, string color, ModelBuilderPoint pos, ModelBuilderPoint size, double turn = 0, bool round = false)
        {
            parts.Add(ModelBuilderDocument.Primitive(round ? ModelBuilderShape.Cylinder : ModelBuilderShape.Box, name, 0)
                with { Translation = pos, Scale = size, Hex = color, Rotation = new(0,0,turn) });
            joints.Add(joint);
        }
        void Hinge(string name, int joint, double x, double y)
        {
            var pivot = ModelBuilderDocument.Primitive(ModelBuilderShape.Cylinder, name, 0);
            parts.Add(pivot with { Translation = new(x,y,-.19), Scale = new(.35,.38,.35), Hex = ink, Rotation = new(90,0,0) });
            joints.Add(joint);
            parts.Add(pivot with { Name = name + " · cap", Translation = new(x,y,.19), Scale = new(.18,.04,.18),
                Hex = brass, Rotation = new(90,0,0) });
            joints.Add(joint);
        }
        Part("Base",0,ink,new(0,0,0),new(1.7,.16,1.7), round:true);
        Part("Collar",0,mint,new(0,.15,0),new(1.4,.11,1.4), round:true);
        Part("Stem",0,ink,new(0,.25,0),new(.45,.3,.45), round:true);
        Hinge("Shoulder",1,0,.53);
        Part("Arm · front",1,brass,new(0,.53,.105),new(.16,1.56,.075),24);
        Part("Arm · back",1,brass,new(0,.53,-.105),new(.16,1.56,.075),24);
        Hinge("Elbow",2,-.635,1.954);
        Part("Beam",2,ivory,new(-.635,1.954,0),new(.17,1.78,.2),-67);
        Part("Stripe",2,mint,new(-.635,1.954,.106),new(.065,1.78,.02),-67);
        Hinge("Neck",3,1.004,2.65);
        Part("Socket",3,ink,new(1.004,2.28,0),new(.28,.34,.28), round:true);
        Part("Shade",3,mint,new(1.004,1.96,0),new(1,.38,1), round:true);
        Part("Rim",3,brass,new(1.004,1.92,0),new(1.06,.07,1.06), round:true);
        Part("Diffuser",3,"#FFF9D1",new(1.004,1.84,0),new(.82,.09,.82), round:true);

        var data = new ModelBuilderDocument("Orbit", parts.ToArray()).BuildGlb();
        var root = GltfMaterialEdit.ReadDocument(data, out int length);
        var nodes = root["nodes"]!.AsArray();
        nodes[0]!["skin"] = 0;
        var origins = new Vector3[] { new(), new(0,.53f,0), new(-.635f,1.954f,0), new(1.004f,2.65f,0) };
        string[] names = ["Base", "Shoulder", "Elbow", "Neck"];
        using var bind = new MemoryStream();
        using var writer = new BinaryWriter(bind);
        for (var i = 0; i < origins.Length; i++)
        {
            var delta = origins[i] - (i == 0 ? Vector3.Zero : origins[i-1]);
            var node = new JsonObject { ["name"] = names[i], ["translation"] = new JsonArray(delta.X, delta.Y, delta.Z) };
            if (i < origins.Length - 1) node["children"] = new JsonArray(i + 2);
            nodes.Add(node);
            for (int k = 0; k < 12; k++) writer.Write(k % 5 == 0 ? 1f : 0f);
            writer.Write(-origins[i].X); writer.Write(-origins[i].Y); writer.Write(-origins[i].Z); writer.Write(1f);
        }
        root["scenes"]![0]!["nodes"] = new JsonArray(0,1);
        root["skins"] = new JsonArray(new JsonObject { ["skeleton"] = 1, ["joints"] = new JsonArray(1,2,3,4),
            ["inverseBindMatrices"] = RigWorkshopDocument.AddAccessor(root,bind.ToArray(),4,"MAT4",5126) });
        var primitives = root["meshes"]![0]!["primitives"]!.AsArray();
        for (int i = 0; i < primitives.Count; i++)
        {
            var attributes = primitives[i]!["attributes"]!;
            var n = root["accessors"]![attributes["POSITION"]!.GetValue<int>()]!["count"]!.GetValue<int>();
            var ids = new byte[4*n];
            var weights = new byte[4*n];
            for (int v = 0; v < n; v++) { ids[4*v] = (byte)joints[i]; weights[4*v] = 255; }
            attributes["JOINTS_0"] = RigWorkshopDocument.AddAccessor(root, ids, n, "VEC4", 5121);
            var weight = RigWorkshopDocument.AddAccessor(root, weights, n, "VEC4", 5121);
            root["accessors"]![weight]!["normalized"] = true;
            attributes["WEIGHTS_0"] = weight;
        }
        var clip = new JsonObject { ["name"] = "Orbit", ["channels"] = new JsonArray(), ["samplers"] = new JsonArray(),
            ["extras"] = new JsonObject { ["slyForgeCategory"] = "custom" } };
        root["animations"] = new JsonArray(clip);
        void Swing(int node, float angle) => RigWorkshopDocument.AddTrack(root, clip, node, GltfAnimation.ChannelPath.Rotation,
            [0,1,2], [Vector4.UnitW, RigWorkshopDocument.FromDegrees(new(0,0,angle,0)), Vector4.UnitW]);
        Swing(2,-18); Swing(3,29); Swing(4,-36);
        return GltfMaterialEdit.WriteDocument(data, length, root);
    }
}
