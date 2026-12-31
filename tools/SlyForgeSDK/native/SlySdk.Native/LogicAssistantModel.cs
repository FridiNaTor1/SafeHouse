#if !SLY_REVIEW
using System.Text.Json;
using P = SlySdk.Native.ModelBuilderPoint;

namespace SlySdk.Native;

internal sealed partial class LogicAssistantDraft
{
    internal LogicVehicleRequest? Vehicle { get; private set; }

    private void Model()
    {
        Fields("id", "name", "x", "y", "z", "yaw", "parts", "replace", "detail");
        Id = Text("id");
        var obj = Document.Objects.Find(o => o.Id == Id);
        if (!LogicDocument.ValidId(Id) || (obj != null) != Has("replace") ||
            Has("replace") && step.GetProperty("replace").ValueKind != JsonValueKind.True)
            throw Invalid("id / replace");
        var model = ReadParts(step, dutch, out _);
        var glb = new ModelBuilderDocument(Id, model, PreservePartPivots: true).BuildGlb();
        if (glb.Length > LogicVehicle.Limit) throw Invalid("model 1 MiB");
        if (obj == null)
        {
            obj = new LogicObject { Id = Id, Name = Id, Y = 250 };
            Document.Objects.Add(obj);
        }
        var previous = obj.Asset;
        string PathFor(byte[] bytes) => LogicDocument.AssetRoot + "model" + GuestWorkspace.Hash(bytes)[..16].ToLowerInvariant() + ".glb";
        var same = Document.Assets.FirstOrDefault(e => e.Value.AsSpan().SequenceEqual(glb)).Key;
        obj.Asset = same ?? PathFor(glb);
        if (same == null && !Document.Assets.TryAdd(obj.Asset, glb)) throw Invalid("model");
        // Preserve imported library entries and assets shared with other placements.
        if (Document.Assets.TryGetValue(previous, out var old) && previous == PathFor(old)
            && !Document.Objects.Any(item => item.Asset == previous)) Document.Assets.Remove(previous);
        Transform(obj);
    }

    internal static ModelBuilderPart[] ReadParts(JsonElement action, bool nl, out string summary)
    {
        static StudioAiException Error(string key) => new($"logic.model · {key}");
        if (!action.TryGetProperty("parts", out var array) || array.ValueKind != JsonValueKind.Array ||
            array.GetArrayLength() is < 1 or > 96) throw Error("parts 1…96");
        bool high = AiModelDetail.High(action);
        static double Scalar(JsonElement n, double lo, double hi)
        {
            if (n.ValueKind != JsonValueKind.Number || !n.TryGetDouble(out var v) || !double.IsFinite(v) || v < lo || v > hi)
                throw Error($"{lo}…{hi}");
            return v;
        }
        static P Point(JsonElement item, string key, double lo, double hi)
        {
            if (!item.TryGetProperty(key, out var a) || a.ValueKind != JsonValueKind.Array || a.GetArrayLength() != 3)
                throw Error($"{key} [x,y,z]");
            return new(Scalar(a[0],lo,hi),Scalar(a[1],lo,hi),Scalar(a[2],lo,hi));
        }
        static string XYZ(P p) => FormattableString.Invariant($"({p.X}, {p.Y}, {p.Z})");
        var parts = new List<ModelBuilderPart>();
        var report = new List<string>();
        var names = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (var item in array.EnumerateArray())
        {
            if (item.ValueKind != JsonValueKind.Object || !item.TryGetProperty("shape", out var s)
                || s.ValueKind != JsonValueKind.String) throw Error("shape");
            string shape = s.GetString()!;
            var keys = new HashSet<string>(StringComparer.Ordinal);
            foreach (var f in item.EnumerateObject())
                if (!keys.Add(f.Name) || f.Name is not ("name" or "shape" or "position" or "rotation" or "color" or "material")
                    && f.Name != (shape == "loft" ? "sections" : "size")) throw Error("fields");
            var color = item.TryGetProperty("color", out var c) && c.ValueKind == JsonValueKind.String ? c.GetString() : null;
            if (color is not { Length: 7 } || color[0] != '#' || !color.Skip(1).All(char.IsAsciiHexDigit))
                throw Error("color #RRGGBB");
            string name = item.TryGetProperty("name", out var n) ?
                n.ValueKind == JsonValueKind.String ? n.GetString()! : "" : $"part_{parts.Count+1}";
            if (string.IsNullOrWhiteSpace(name) || name.Length > 32 || name.Any(ch => !char.IsLetterOrDigit(ch)
                && ch is not ('_' or ' ' or '-')) || !names.Add(name)) throw Error("part name");
            var pos = Point(item, "position", -50, 50);
            var rotation = keys.Contains("rotation") ? Point(item, "rotation", -360, 360) : default;
            var kind = shape switch {
                "box" or "loft" => ModelBuilderShape.Box, "wedge" => ModelBuilderShape.Wedge,
                "cylinder" => ModelBuilderShape.Cylinder, "plane" => ModelBuilderShape.Plane, _ => throw Error("shape")
            };
            var part = ModelBuilderDocument.Primitive(kind, name, 0) with
                { Translation = pos, Rotation = rotation, Hex = color.ToUpperInvariant() };
            string detail;
            if (shape == "loft")
            {
                if (!item.TryGetProperty("sections", out var rows) || rows.ValueKind != JsonValueKind.Array ||
                    rows.GetArrayLength() is < 2 or > 16) throw Error("sections 2…16");
                var points = new List<P>();
                var faces = new List<ModelBuilderTriangle>();
                void Quad(int a, int b, int c, int d)
                {
                    int face = faces.Count;
                    faces.Add(new(face, new(a, new(0,0)), new(b, new(1,0)), new(c, new(1,1))));
                    faces.Add(new(face, new(a, new(0,0)), new(c, new(1,1)), new(d, new(0,1))));
                }
                foreach (var row in rows.EnumerateArray())
                {
                    if (row.ValueKind != JsonValueKind.Array || row.GetArrayLength() != 5)
                        throw Error("[z, bottomHalfWidth, floorY, roofY, roofHalfWidth]");
                    double z = Scalar(row[0],-50,50), w = Scalar(row[1],.005,25), y = Scalar(row[2],-50,50),
                        top = Scalar(row[3],-50,50), t = Scalar(row[4],.005,25);
                    int start = points.Count;
                    if (top-y < .005 || start>0 && z-points[^1].Z < .005) throw Error("sections ↑z, roofY > floorY");
                    points.AddRange([new(-w,y,z),new(w,y,z),new(t,top,z),new(-t,top,z)]);
                    if (start==0) Quad(3,2,1,0);
                    else for (int i=0; i<4; i++)
                    {
                        int a=start+i, b=start+(i+1)%4;
                        Quad(a-4,b-4,b,a);
                    }
                }
                int end=points.Count-4;
                Quad(end,end+1,end+2,end+3);
                part=part with { Vertices=[..points], Topology=[..faces] };
                detail=rows.GetArrayLength()+(nl ? " doorsneden" : " sections");
            }
            else
            {
                var size = Point(item,"size",.005,50);
                part=part with { Scale=size };
                detail="×"+XYZ(size);
            }
            parts.Add(AiModelDetail.Finish(part,item,parts.Count,high,out var finish));
            report.Add($"{name} · {shape}{finish} · {part.Hex} · {XYZ(pos)} m · {detail} · {XYZ(rotation)}°");
        }
        summary=string.Join("\n",report);
        return [..parts];
    }

    private void VehicleReview()
    {
        Id = Text("id");
        string chassis = Text("chassis");
        if (chassis is not ("car" or "truck" or "jetpack")) throw Invalid("chassis car/truck/jetpack");
        bool flight = chassis == "jetpack";
        var layout = flight ? LogicVehicle.Flight : LogicVehicle.Tuning;
        string Key(ModValueForm.Field f) => f.Path.Split('/')[^1];
        Fields(["id","chassis","turns","fit",..layout.Fields.Select(Key)]);
        string fit = Has("fit") ? Text("fit") : "body";
        if (fit is not ("body" or "accessory") || flight && Has("fit")) throw Invalid("fit");
        int turns = Has("turns") ? Pixel("turns") : 0;
        if (turns is <0 or >3) throw Invalid("turns");
        var values = new Dictionary<string,decimal>();
        foreach (var field in layout.Fields)
        {
            string key = Key(field);
            if (!step.TryGetProperty(key, out var item)) continue;
            if (item.ValueKind != JsonValueKind.Number || !item.TryGetDecimal(out var v) || v < field.Min!.Value
                || v > field.Max!.Value || (v-field.Min.Value) % field.Step!.Value != 0) throw Invalid(key);
            values.Add(field.Path,v);
        }
        if (Document.Objects.SingleOrDefault(obj => obj.Id == Id) is not { } target ||
            !Document.Assets.TryGetValue(target.Asset, out var glb)) throw Invalid("vehicle model id");
        var source = LogicVehicle.ReadModel(glb,dutch);
        var design = LogicVehicle.Assemble(chassis=="truck",source,fit=="body",turns,dutch,flight);
        Vehicle = new(chassis,fit=="body",turns,values,GuestWorkspace.Hash(design.Glb));
    }
}
#endif
