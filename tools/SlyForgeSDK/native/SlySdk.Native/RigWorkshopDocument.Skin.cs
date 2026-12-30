using System.Buffers.Binary;
using System.IO;
using System.Text.Json.Nodes;
using System.Windows.Media.Media3D;

namespace SlySdk.Native;

internal sealed partial class RigWorkshopDocument
{
    // Geometry can cover many bones, including ones hidden behind the visible surface.
    // Interpolate the actual three vertices' normalized weights at the click position.
    internal Bone? JointAt(int node,int primitive,RayMeshGeometry3DHitTestResult hit)
    {
        if (root["nodes"]![node] is not JsonObject mesh || mesh["skin"] is not JsonValue skinIndex ||
            mesh["mesh"] is not JsonValue meshIndex || root["skins"]![skinIndex.GetValue<int>()]!["joints"] is not JsonArray joints)
            return null;
        var face = root["meshes"]![meshIndex.GetValue<int>()]!["primitives"]!.AsArray()
            .Where(p => (p!["mode"]?.GetValue<int>() ?? 4) is 4 or 5 or 6).ElementAtOrDefault(primitive);
        if (face?["attributes"] is not JsonObject attributes || attributes["WEIGHTS_0"] == null) return null;
        var totals = new Dictionary<int,double>();
        AddVertex(hit.VertexIndex1,hit.VertexWeight1);
        AddVertex(hit.VertexIndex2,hit.VertexWeight2);
        AddVertex(hit.VertexIndex3,hit.VertexWeight3);
        if (totals.Count == 0) return null;
        var id = totals.MaxBy(entry => entry.Value).Key;
        return Bones.FirstOrDefault(bone => bone.Id == id && bone.Joint);

        void AddVertex(int vertex,double amount)
        {
            if (!(amount > 0) || vertex < 0) return;
            Span<int> nodes = stackalloc int[8];
            Span<double> values = stackalloc double[8];
            var count = 0;
            double sum = 0;
            for (int set=0; set<2; set++)
            {
                if (attributes["JOINTS_"+set] is not JsonValue joint || attributes["WEIGHTS_"+set] is not JsonValue weight) break;
                var ids = Row(joint.GetValue<int>(),vertex,out var jointType);
                var weights = Row(weight.GetValue<int>(),vertex,out var type);
                for (int k=0; k<4; k++)
                {
                    var value = type switch
                    {
                        5121 => weights[k]/255d,
                        5123 => BinaryPrimitives.ReadUInt16LittleEndian(weights[(2*k)..])/65535d,
                        5126 => BinaryPrimitives.ReadSingleLittleEndian(weights[(4*k)..]),
                        _ => 0
                    };
                    if (!double.IsFinite(value) || value <= 0) continue;
                    int palette = jointType == 5121 ? ids[k] : BinaryPrimitives.ReadUInt16LittleEndian(ids[(2*k)..]);
                    if ((uint)palette >= joints.Count) continue;
                    nodes[count] = joints[palette]!.GetValue<int>();
                    values[count++] = value;
                    sum += value;
                }
            }
            for (int i=0; i<count; i++)
                totals[nodes[i]] = totals.GetValueOrDefault(nodes[i]) + amount*values[i]/sum;
        }
    }

    private readonly Dictionary<int,ReadOnlyMemory<byte>> skinBuffers = [];

    // Accessors have already passed GltfSkinning validation. Keep embedded buffers lazy,
    // cache only touched weight/index buffers and never read an external file from here.
    private ReadOnlySpan<byte> Row(int accessor,int vertex,out int component)
    {
        var entry = root["accessors"]![accessor]!;
        component = entry["componentType"]!.GetValue<int>();
        var width = component switch { 5121 => 4,5123 => 8,5126 => 16,_ => throw new InvalidDataException("Invalid skin component.") };
        var view = root["bufferViews"]![entry["bufferView"]!.GetValue<int>()]!;
        int bufferId = view["buffer"]!.GetValue<int>();
        if (!skinBuffers.TryGetValue(bufferId,out var bytes))
        {
            var uri = root["buffers"]![bufferId]!["uri"]?.GetValue<string>();
            if (uri == null) bytes = Data.AsMemory(checked(jsonLength+28));
            else if (uri.StartsWith("data:",StringComparison.OrdinalIgnoreCase) && uri.IndexOf(',') is > 0 and var comma)
                bytes = Convert.FromBase64String(uri[(comma+1)..]);
            else throw new InvalidDataException("Skin data must be embedded.");
            skinBuffers[bufferId] = bytes;
        }
        var offset = checked((entry["byteOffset"]?.GetValue<int>() ?? 0) + (view["byteOffset"]?.GetValue<int>() ?? 0)
            + vertex*(view["byteStride"]?.GetValue<int>() ?? width));
        return bytes.Span.Slice(offset,width);
    }
}
