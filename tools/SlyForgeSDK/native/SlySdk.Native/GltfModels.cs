using System.Buffers.Binary;
using System.IO;
using System.Text.Json;
using System.Windows.Media;
using System.Windows.Media.Media3D;

namespace SlySdk.Native;

internal static class GltfModels
{
    internal sealed record Part(MeshGeometry3D Geometry, Color Color, int Triangles, int? MaterialIndex, string? MaterialName, GltfBaseColor.Texture? BaseColor)
    {
        internal int NodeOrdinal { get; init; } = -1;
        internal int[]? WeightedJoints { get; init; }
    }

    internal static IReadOnlyList<Part> Read(byte[] data, Func<string, byte[]>? sidecar = null, bool collectInfluences = false) =>
        Read(data, sidecar, prepareAnimation: false, collectInfluences, out _);

    internal static GltfAnimation ReadAnimation(byte[] data, Func<string, byte[]>? sidecar = null)
    {
        Read(data, sidecar, prepareAnimation: true, collectInfluences: false, out var animation);
        return animation ?? throw new InvalidDataException("This model contains no animation clips.");
    }

    private static IReadOnlyList<Part> Read(byte[] data, Func<string, byte[]>? sidecar,
        bool prepareAnimation, bool collectInfluences, out GltfAnimation? animation)
    {
        ReadOnlyMemory<byte> json = data;
        byte[]? binary = null;
        if (data.Length >= 20 && data.AsSpan(0, 4).SequenceEqual("glTF"u8))
        {
            if (BinaryPrimitives.ReadUInt32LittleEndian(data.AsSpan(4, 4)) != 2 || ReadLength(data, 8) != data.Length)
                throw new InvalidDataException("Ongeldige GLB 2.0-header.");
            var jsonLength = ReadLength(data, 12);
            if (jsonLength > data.Length - 20 || !data.AsSpan(16, 4).SequenceEqual("JSON"u8))
                throw new InvalidDataException("GLB mist de JSON-chunk.");
            json = data.AsMemory(20, jsonLength);
            var next = 20 + jsonLength;
            if (data.Length - next >= 8 && data.AsSpan(next + 4, 4).SequenceEqual(new byte[] { 66, 73, 78, 0 }))
            {
                var length = ReadLength(data, next);
                if (length > data.Length - next - 8) throw new InvalidDataException("GLB-buffer is afgekapt.");
                binary = data.AsSpan(next + 8, length).ToArray();
            }
        }

        using var document = JsonDocument.Parse(json);
        var root = document.RootElement;
        var meshes = root.GetProperty("meshes");
        var nodes = root.GetProperty("nodes");
        var scenes = root.GetProperty("scenes");
        var accessors = root.GetProperty("accessors");
        var views = root.GetProperty("bufferViews");
        if (nodes.GetArrayLength() > 25_000 || meshes.GetArrayLength() > 10_000)
            throw new InvalidDataException("De preview-scène bevat te veel onderdelen.");
        var buffers = root.GetProperty("buffers").EnumerateArray().Select(buffer =>
        {
            if (!buffer.TryGetProperty("uri", out var uri)) return binary ?? throw new InvalidDataException("GLB-buffer ontbreekt.");
            var file = uri.GetString() ?? "";
            if (file.StartsWith("data:", StringComparison.OrdinalIgnoreCase) && file.Contains(";base64,", StringComparison.Ordinal))
                return Convert.FromBase64String(file[(file.IndexOf(',') + 1)..]);
            return sidecar?.Invoke(file) ?? throw new InvalidDataException($"Externe buffer ontbreekt: {file}");
        }).ToArray();
        var baseColors = new GltfBaseColor(root, views, buffers, sidecar);
        var prepared = prepareAnimation && root.TryGetProperty("animations", out var clips) && clips.GetArrayLength() > 0
            ? new GltfAnimation(nodes, clips, accessors, GetAccessor) : null;
        var useRestPose = root.TryGetProperty("extras", out var extras) && extras.ValueKind == JsonValueKind.Object
            && extras.TryGetProperty("slySdkRigPose", out var posed) && posed.ValueKind == JsonValueKind.True;
        var skinning = (useRestPose || prepared is not null) && root.TryGetProperty("skins", out _)
            ? new GltfSkinning(root, GetAccessor) : null;
        var skinInspection = collectInfluences ? TryInspectSkin() : null;
        var result = new List<Part>();
        var path = new HashSet<int>();
        var totalVertices = 0;

        GltfSkinning? TryInspectSkin()
        {
            if (!root.TryGetProperty("skins", out _)) return null;
            try { return skinning ?? new GltfSkinning(root, GetAccessor); }
            catch (InvalidDataException) { return null; }
        }

        void Visit(int ordinal, Matrix3D parent, int depth)
        {
            if (depth > 256 || !path.Add(ordinal)) throw new InvalidDataException("Ongeldige hiërarchie in deze scène.");
            var node = nodes[ordinal];
            var world = NodeTransform(node);
            world.Append(parent);
            if (node.TryGetProperty("mesh", out var mesh))
            {
                var skinBinding = skinning?.Binding(node);
                var palette = useRestPose ? skinning?.Palette(node) : null;
                foreach (var primitive in meshes[mesh.GetInt32()].GetProperty("primitives").EnumerateArray())
                {
                    var mode = Int(primitive, "mode", 4);
                    if (mode is < 4 or > 6) continue;
                    var attributes = primitive.GetProperty("attributes");
                    var positionId = attributes.GetProperty("POSITION").GetInt32();
                    var position = GetAccessor(positionId, 12, 5126);
                    totalVertices = checked(totalVertices + position.Count);
                    if (totalVertices > 2_000_000) throw new InvalidDataException("Deze preview overschrijdt de limiet van twee miljoen vertices.");
                    if (prepared is not null && totalVertices > GltfAnimation.MaxPreviewVertices)
                        throw new InvalidDataException("Animation preview is limited to 150,000 vertices.");
                    var weights = skinBinding is not null ? skinning!.ReadWeights(attributes, 0, position.Count) : null;
                    var extraWeights = weights is not null ? skinning!.ReadWeights(attributes, 1, position.Count) : null;
                    var original = prepared is not null ? new Point3D[position.Count] : null;
                    var points = new Point3DCollection(position.Count);
                    for (int index = 0; index < position.Count; index++)
                    {
                        var bytes = position.Buffer.AsSpan(position.Offset + position.Stride * index, 12);
                        var local = new Point3D(Float(bytes), Float(bytes[4..]), Float(bytes[8..]));
                        if (original is not null) original[index] = local;
                        points.Add(GltfSkinning.TransformVertex(local, world, palette, weights, extraWeights, index));
                    }
                    var indices = primitive.TryGetProperty("indices", out var indexAccessor)
                        ? ReadIndices(indexAccessor.GetInt32()) : Enumerable.Range(0, points.Count).ToArray();
                    if (indices.Any(index => index < 0 || index >= points.Count)) throw new InvalidDataException("Meshindex ligt buiten de vertexbuffer.");
                    var triangles = new Int32Collection();
                    if (mode == 4) foreach (var item in indices) triangles.Add(item);
                    else for (int index = 2; index < indices.Length; index++)
                    {
                        triangles.Add(mode == 6 ? indices[0] : indices[index - (index % 2 == 0 ? 2 : 1)]);
                        triangles.Add(mode == 6 ? indices[index - 1] : indices[index - (index % 2 == 0 ? 1 : 2)]);
                        triangles.Add(indices[index]);
                    }
                    var geometry = new MeshGeometry3D { Positions = points, TriangleIndices = triangles };
                    var color = Color.FromRgb(175, 164, 196);
                    int? materialIndex = null;
                    string? materialName = null;
                    JsonElement binding = default;
                    var alpha = "OPAQUE";
                    var cutoff = 0.5;
                    if (primitive.TryGetProperty("material", out var material) && root.TryGetProperty("materials", out var materials))
                    {
                        materialIndex = material.GetInt32();
                        var definition = materials[materialIndex.Value];
                        color = Colors.White;
                        if (definition.TryGetProperty("name", out var name)) materialName = name.GetString();
                        if (definition.TryGetProperty("alphaMode", out var modeName)) alpha = modeName.GetString() ?? alpha;
                        if (definition.TryGetProperty("alphaCutoff", out var limit)) cutoff = limit.GetDouble();
                        if (definition.TryGetProperty("pbrMetallicRoughness", out var pbr))
                        {
                            pbr.TryGetProperty("baseColorTexture", out binding);
                            if (pbr.TryGetProperty("baseColorFactor", out var rgba))
                                color = Color.FromScRgb((float)rgba[3].GetDouble(), (float)rgba[0].GetDouble(), (float)rgba[1].GetDouble(), (float)rgba[2].GetDouble());
                        }
                    }
                    var uvChannel = binding.ValueKind == JsonValueKind.Object ? Int(binding, "texCoord") : 0;
                    if (attributes.TryGetProperty($"TEXCOORD_{uvChannel}", out var texture))
                    {
                        var uvIndex = texture.GetInt32();
                        var component = accessors[uvIndex].GetProperty("componentType").GetInt32();
                        var width = component switch { 5121 => 1, 5123 => 2, 5126 => 4, _ => 0 };
                        if (width == 0) throw new InvalidDataException("Onbekend UV-accessortype.");
                        var uv = GetAccessor(uvIndex, width * 2, component);
                        if (uv.Count == points.Count)
                        {
                            var coordinates = new PointCollection(uv.Count);
                            for (int index = 0; index < uv.Count; index++)
                            {
                                var sample = uv.Buffer.AsSpan(uv.Offset + uv.Stride * index, width * 2);
                                coordinates.Add(new System.Windows.Point(Coordinate(sample), Coordinate(sample[width..])));
                            }
                            geometry.TextureCoordinates = coordinates;
                        }

                        double Coordinate(ReadOnlySpan<byte> sample) => width switch
                        {
                            1 => sample[0] / 255.0,
                            2 => BinaryPrimitives.ReadUInt16LittleEndian(sample) / 65535.0,
                            _ => Float(sample)
                        };
                    }
                    geometry.Freeze();
                    var baseColor = binding.ValueKind == JsonValueKind.Object && geometry.TextureCoordinates.Count == points.Count
                        ? baseColors.Read(binding, color, alpha, cutoff)
                        : null;
                    var part = new Part(geometry, color, triangles.Count / 3, materialIndex, materialName, baseColor)
                    {
                        NodeOrdinal = ordinal,
                        WeightedJoints = skinInspection?.ReadInfluences(node, attributes, points.Count, triangles)
                    };
                    result.Add(part);
                    if (original is not null)
                        prepared!.AddMesh(part, ordinal, original, skinBinding, weights, extraWeights);
                }
            }
            if (node.TryGetProperty("children", out var children))
                foreach (var child in children.EnumerateArray()) Visit(child.GetInt32(), world, depth + 1);
            path.Remove(ordinal);
        }

        GltfSkinning.AccessorView GetAccessor(int ordinal, int bytes, int component)
        {
            var accessor = accessors[ordinal];
            if (accessor.GetProperty("componentType").GetInt32() != component || accessor.TryGetProperty("sparse", out _))
                throw new InvalidDataException("Dit accessortype wordt nog niet ondersteund in de preview.");
            var view = views[accessor.GetProperty("bufferView").GetInt32()];
            var buffer = buffers[view.GetProperty("buffer").GetInt32()];
            var offset = checked(Int(accessor, "byteOffset") + Int(view, "byteOffset"));
            var stride = Int(view, "byteStride", bytes);
            var count = accessor.GetProperty("count").GetInt32();
            if (count < 0 || count > 12_000_000 || offset < 0 || stride < bytes || (long)offset + (long)Math.Max(0, count - 1) * stride + bytes > buffer.LongLength)
                throw new InvalidDataException("Meshbuffer overschrijdt zijn grenzen.");
            return new GltfSkinning.AccessorView(buffer, offset, stride, count);
        }

        int[] ReadIndices(int ordinal)
        {
            var type = accessors[ordinal].GetProperty("componentType").GetInt32();
            var bytes = type switch { 5121 => 1, 5123 => 2, 5125 => 4, _ => throw new InvalidDataException("Onbekend type meshindex.") };
            var access = GetAccessor(ordinal, bytes, type);
            var result = new int[access.Count];
            for (int index = 0; index < result.Length; index++)
            {
                var span = access.Buffer.AsSpan(access.Offset + index * access.Stride, bytes);
                result[index] = bytes switch { 1 => span[0], 2 => BinaryPrimitives.ReadUInt16LittleEndian(span), _ => BinaryPrimitives.ReadInt32LittleEndian(span) };
            }
            return result;
        }

        foreach (var ordinal in scenes[Int(root, "scene")].GetProperty("nodes").EnumerateArray()) Visit(ordinal.GetInt32(), Matrix3D.Identity, 0);
        if (result.Count == 0) throw new InvalidDataException("Deze scène heeft geen ondersteunde driehoeksmeshes.");
        animation = prepared;
        return result;
    }

    internal static byte[] ReadSidecar(string directory, string relative)
    {
        var name = Uri.UnescapeDataString(relative);
        if (Path.IsPathRooted(name) || name.Contains(':') || name.Split('/', '\\').Contains(".."))
            throw new InvalidDataException("Gebruik een lokale glTF-buffer in dezelfde map.");
        var target = Path.GetFullPath(Path.Combine(directory, name));
        if (new FileInfo(target).Length > 128 * 1024 * 1024) throw new InvalidDataException("glTF-buffer is groter dan 128 MB.");
        return File.ReadAllBytes(target);
    }

    internal static Matrix3D NodeTransform(JsonElement value)
    {
        if (value.TryGetProperty("matrix", out var matrix))
        {
            var m = matrix.EnumerateArray().Select(item => item.GetDouble()).ToArray();
            return new Matrix3D(m[0], m[1], m[2], m[3], m[4], m[5], m[6], m[7], m[8], m[9], m[10], m[11], m[12], m[13], m[14], m[15]);
        }
        var transform = Matrix3D.Identity;
        if (value.TryGetProperty("scale", out var scale)) transform.Scale(new Vector3D(scale[0].GetDouble(), scale[1].GetDouble(), scale[2].GetDouble()));
        if (value.TryGetProperty("rotation", out var rotate)) transform.Rotate(new Quaternion(rotate[0].GetDouble(), rotate[1].GetDouble(), rotate[2].GetDouble(), rotate[3].GetDouble()));
        if (value.TryGetProperty("translation", out var translation)) transform.Translate(new Vector3D(translation[0].GetDouble(), translation[1].GetDouble(), translation[2].GetDouble()));
        return transform;
    }

    private static int Int(JsonElement item, string key, int fallback = 0) => item.TryGetProperty(key, out var value) ? value.GetInt32() : fallback;
    private static int ReadLength(byte[] data, int offset) => checked((int)BinaryPrimitives.ReadUInt32LittleEndian(data.AsSpan(offset, 4)));
    private static float Float(ReadOnlySpan<byte> data) => BinaryPrimitives.ReadSingleLittleEndian(data);
}
