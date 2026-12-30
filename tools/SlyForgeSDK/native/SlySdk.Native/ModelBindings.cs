using System.Buffers.Binary;
using System.Globalization;
using System.IO;
using System.Numerics;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.RegularExpressions;

namespace SlySdk.Native;

// Read metadata only. In particular, never resolve a GLB's buffer or image URIs.
internal sealed record ModelBindings(string Scope, string Header, string Example, int Nodes, int Joints,
    int Attachments, int Clips)
{
    internal const string Main = "src/main.cpp";
    private const int MaxGlb = 128 * 1024 * 1024, MaxHeader = 1024 * 1024;
    internal string FileName => Scope + ".hpp";
    internal string PathInProject => "include/" + FileName;
    internal string Include => $"#include \"{FileName}\"";
    internal static string ScopeName(string alias) => "model_" + Slug(alias);

    internal static byte[] ReadGlb(string path)
    {
        using var input = File.OpenRead(path);
        if (input.Length > MaxGlb) throw new InvalidDataException("GLB exceeds 128 MiB.");
        var bytes = new byte[(int)input.Length];
        input.ReadExactly(bytes);
        return bytes;
    }

    private static string Hash(ReadOnlySpan<byte> bytes) => Convert.ToHexString(SHA256.HashData(bytes));

    private static string Slug(string name)
    {
        var slug = Regex.Replace(name, "[^A-Za-z0-9]+", "_").Trim('_').ToLowerInvariant();
        return slug.Length == 0 ? "unnamed" : slug[..Math.Min(slug.Length, 48)].TrimEnd('_');
    }

    private static string Literal(string value)
    {
        var result = new StringBuilder("\"");
        foreach (var b in Encoding.UTF8.GetBytes(value))
        {
            if (b is >= 32 and < 127 && b != '"' && b != '\\' && b != '?') result.Append((char)b);
            else result.Append('\\').Append(Convert.ToString(b, 8).PadLeft(3, '0'));
        }
        return result.Append('"').ToString();
    }

    private static string Float(float value)
    {
        if (!float.IsFinite(value)) throw new InvalidDataException("Non-finite model coordinate or time.");
        var text = value.ToString("R", CultureInfo.InvariantCulture);
        return text + (text.Contains('.') || text.Contains('E') ? "f" : ".0f");
    }

    private static string Position(Matrix4x4 m) => $"{{{Float(m.M41)}, {Float(m.M42)}, {Float(m.M43)}}}";

    // System.Numerics transforms row vectors. Rows 1-3 are the transformed unit axes.
    private static string Basis(Matrix4x4 m) =>
        $"{{{Float(m.M11)}, {Float(m.M12)}, {Float(m.M13)}}}, " +
        $"{{{Float(m.M21)}, {Float(m.M22)}, {Float(m.M23)}}}, " +
        $"{{{Float(m.M31)}, {Float(m.M32)}, {Float(m.M33)}}}";

    private const string Types = """
    struct Vec3 { float x, y, z; };
    inline constexpr Vec3 axis_x{1,0,0}, axis_y{0,1,0}, axis_z{0,0,1};

    // The axes include scale and any shear inherited from parent nodes.
    struct Transform { Vec3 x = axis_x, y = axis_y, z = axis_z, origin{}; };

    struct Mesh { int index; const char* name; };
    struct Node {
        int index, parent, mesh, skin;
        Vec3 pivot, model_pivot;
        const char* name;
        Transform local{axis_x,axis_y,axis_z,pivot};
        Transform model{local.x,local.y,local.z,model_pivot};
    };
    struct Skin { int index, root; const char* name; };
    struct Joint { const Skin& skin; int slot; const Node& node; };
    struct Attachment { const char* kind; const Node& node; };
    struct Clip { int index, channels; const char* name; bool has_range; float start_s, end_s; };
    """;

    private const string Geometry = """
    constexpr Vec3 operator+(Vec3 a, Vec3 b) { return {a.x+b.x,a.y+b.y,a.z+b.z}; }
    constexpr Vec3 operator-(Vec3 a, Vec3 b) { return {a.x-b.x,a.y-b.y,a.z-b.z}; }
    constexpr Vec3 operator*(Vec3 a, float scale) { return {a.x*scale,a.y*scale,a.z*scale}; }
    constexpr Vec3 operator*(float scale, Vec3 a) { return a*scale; }
    constexpr float dot(Vec3 a, Vec3 b) { return a.x*b.x+a.y*b.y+a.z*b.z; }
    constexpr Vec3 cross(Vec3 a, Vec3 b) { return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x}; }
    constexpr bool finite(float v) { return v >= -0x1.fffffep127f && v <= 0x1.fffffep127f; }
    constexpr bool finite(Vec3 v) { return finite(v.x) && finite(v.y) && finite(v.z); }
    constexpr bool normalized(Vec3 v, Vec3& out) {
        if (!finite(v)) return false;
        // Scale before squaring to handle tiny and very large axes without a library call.
        float m = v.x < 0 ? -v.x : v.x;
        if (v.y > m || v.y < -m) m = v.y < 0 ? -v.y : v.y;
        if (v.z > m || v.z < -m) m = v.z < 0 ? -v.z : v.z;
        if (m == 0) return false;
        Vec3 w{v.x/m, v.y/m, v.z/m};
        float square = dot(w,w), length = 1;
        // square lies in [1,3]. Five Newton steps suffice for float precision.
        for (int i=0; i<5; ++i) length = (length + square/length)*.5f;
        out = w * (1.f/length);
        return true;
    }

    constexpr Vec3 direction(const Transform& t, Vec3 v) { return t.x*v.x + t.y*v.y + t.z*v.z; }
    constexpr Vec3 point(const Transform& t, Vec3 p) { return t.origin + direction(t,p); }
    constexpr Transform compose(const Transform& parent, const Transform& local) {
        return {direction(parent,local.x), direction(parent,local.y), direction(parent,local.z), point(parent,local.origin)};
    }

    namespace detail {
    struct Rotation {
        Vec3 axis;
        float sine, cosine;
        constexpr Vec3 apply(Vec3 v) const {
            return v*cosine + cross(axis,v)*sine + axis*(dot(axis,v)*(1.f-cosine));
        }
        constexpr Vec3 at(Vec3 position, Vec3 pivot) const {
            if (sine == 0 && cosine == 1) return position;
            return pivot + apply(position-pivot);
        }
    };
    // Freestanding wasm32 has no math library. Reduce to +/-45 degrees, then evaluate
    // bounded polynomials. Binary reduction also handles large finite float angles.
    constexpr bool rotation(Vec3 axis, float degrees, Rotation& out) {
        if (!finite(degrees) || !normalized(axis,out.axis)) return false;
        double d = degrees < 0 ? -degrees : degrees;
        if (d >= 360) {
            double turn = 360;
            while (turn * 2 <= d) turn *= 2;
            for (; turn >= 360; turn *= .5) if (d >= turn) d -= turn;
        }
        int quadrant = int((d+45)/90);
        double r = (d - 90*quadrant)*0.017453292519943295, q = r*r;
        double s = r*(1 + q*(-1./6 + q*(1./120 + q*(-1./5040 + q/362880))));
        double c = 1 + q*(-1./2 + q*(1./24 + q*(-1./720 + q*(1./40320 - q/3628800))));
        if (quadrant & 1) { double t = s; s = c; c = -t; }
        if (quadrant & 2) { s = -s; c = -c; }
        out.sine = float(degrees < 0 ? -s : s);
        out.cosine = float(c);
        return true;
    }
    }

    // Right-handed positive angles. The output stays intact if the operation fails.
    constexpr bool rotate_point(Vec3 position, Vec3 pivot, Vec3 axis, float degrees, Vec3& out) {
        detail::Rotation r{};
        if (!finite(pivot) || !detail::rotation(axis,degrees,r)) return false;
        Vec3 p = r.at(position,pivot);
        if (!finite(p)) return false;
        out = p;
        return true;
    }
    constexpr bool rotate_part(const Transform& part, Vec3 pivot, Vec3 axis, float degrees, Transform& out) {
        detail::Rotation r{};
        if (!finite(pivot) || !detail::rotation(axis,degrees,r)) return false;
        Vec3 p = r.at(part.origin,pivot);
        Vec3 x = r.apply(part.x), y = r.apply(part.y), z = r.apply(part.z);
        if (!finite(p) || !finite(x) || !finite(y) || !finite(z)) return false;
        out.x = x; out.y = y; out.z = z; out.origin = p;
        return true;
    }

    // A hinge can be any node, attachment or joint. Its axis is local to the hinge.
    // The result is a model-space transform, computed from the default GLB pose.
    constexpr bool around_hinge(const Node& part, const Node& hinge, Vec3 local_axis, float degrees, Transform& out) {
        return rotate_part(part.model,hinge.model_pivot,direction(hinge.model,local_axis),degrees,out);
    }
    constexpr bool around_hinge(const Node& part, const Attachment& hinge, Vec3 local_axis, float degrees, Transform& out) {
        return around_hinge(part,hinge.node,local_axis,degrees,out);
    }
    constexpr bool around_hinge(const Node& part, const Joint& hinge, Vec3 local_axis, float degrees, Transform& out) {
        return around_hinge(part,hinge.node,local_axis,degrees,out);
    }
    """;

    private static Matrix4x4 Transform(JsonElement node)
    {
        float[] Values(string key, params float[] defaults)
        {
            if (!node.TryGetProperty(key, out var a)) return defaults;
            if (a.GetArrayLength() != defaults.Length) throw new InvalidDataException("Invalid glTF " + key);
            return a.EnumerateArray().Select(v =>
                v.TryGetSingle(out var n) && float.IsFinite(n) ? n : throw new InvalidDataException("Invalid glTF coordinate.")).ToArray();
        }
        if (node.TryGetProperty("matrix", out _))
        {
            if (node.TryGetProperty("translation", out _) || node.TryGetProperty("rotation", out _) || node.TryGetProperty("scale", out _))
                throw new InvalidDataException("A glTF node cannot have both a matrix and TRS.");
            // glTF column-major data becomes a row-vector transform in System.Numerics.
            var m = Values("matrix", new float[16]);
            if (m[3] != 0 || m[7] != 0 || m[11] != 0 || m[15] != 1) throw new InvalidDataException("Invalid glTF matrix.");
            return new(m[0],m[1],m[2],m[3], m[4],m[5],m[6],m[7], m[8],m[9],m[10],m[11], m[12],m[13],m[14],m[15]);
        }
        var s = Values("scale", 1, 1, 1);
        var r = Values("rotation", 0, 0, 0, 1);
        var t = Values("translation", 0, 0, 0);
        var q = new Quaternion(r[0], r[1], r[2], r[3]);
        if (Math.Abs(q.LengthSquared() - 1) > .01f) throw new InvalidDataException("Invalid glTF quaternion.");
        return Matrix4x4.CreateScale(s[0],s[1],s[2]) * Matrix4x4.CreateFromQuaternion(Quaternion.Normalize(q))
            * Matrix4x4.CreateTranslation(t[0],t[1],t[2]);
    }

    internal static ModelBindings Generate(byte[] glb, string sourceKey, string alias)
    {
        if (string.IsNullOrWhiteSpace(sourceKey) || string.IsNullOrWhiteSpace(alias)) throw new InvalidDataException("Choose a model and header name.");
        uint U32(int at) => BinaryPrimitives.ReadUInt32LittleEndian(glb.AsSpan(at));
        if (glb.Length is < 20 or > MaxGlb || U32(0) != 0x46546C67 || U32(4) != 2 || U32(8) != glb.Length || U32(16) != 0x4E4F534A)
            throw new InvalidDataException("Choose a complete GLB 2.0 file.");
        for (int offset = 12; offset < glb.Length;)
        {
            if (glb.Length - offset < 8 || U32(offset) % 4 != 0 || U32(offset) > glb.Length - offset - 8 ||
                (offset > 12 && U32(offset + 4) == 0x4E4F534A))
                throw new InvalidDataException("Invalid GLB chunk.");
            offset += 8 + (int)U32(offset);
        }
        try
        {
            using var json = JsonDocument.Parse(glb.AsMemory(20, (int)U32(12)));
            return Create(json.RootElement, sourceKey, ScopeName(alias));
        }
        catch (Exception ex) when (ex is JsonException or InvalidOperationException or KeyNotFoundException or FormatException or IndexOutOfRangeException)
        {
            throw new InvalidDataException("Invalid GLB metadata. " + ex.Message, ex);
        }
    }

    private static ModelBindings Create(JsonElement root, string sourceKey, string scope)
    {
        if (root.GetProperty("asset").GetProperty("version").GetString() != "2.0")
            throw new InvalidDataException("Expected glTF 2.0 metadata.");
        // Indexed JsonElement reads walk past all previous non-trivial objects. Materialize
        // the arrays used for lookups once, including rigs with thousands of nodes.
        static JsonElement[] Items(JsonElement obj, string key)
        {
            if (!obj.TryGetProperty(key, out var array)) return [];
            if (array.GetArrayLength() > 262144) throw new InvalidDataException($"Too many GLB {key}.");
            return array.EnumerateArray().ToArray();
        }
        var nodes = Items(root, "nodes");
        int count = nodes.Length;
        if (count is < 1 or > 16384) throw new InvalidDataException("Expected 1 to 16384 glTF nodes.");
        var meshes = Items(root, "meshes");
        var skins = Items(root, "skins");
        var clips = Items(root, "animations");
        var accessors = clips.Length > 0 ? Items(root, "accessors") : [];
        static int Index(JsonElement v, int bound) => v.TryGetInt32(out int i) && i >= 0 && i < bound
            ? i : throw new InvalidDataException("Invalid glTF index.");
        static int Ref(JsonElement obj, string key, int bound) => obj.TryGetProperty(key, out var v) ? Index(v, bound) : -1;
        static string TextValue(JsonElement str) => str.GetString() is { Length: <= 4096 } value && !value.Contains('\0')
            ? value : throw new InvalidDataException("Invalid or oversized GLB name.");
        static string Name(JsonElement obj) => obj.TryGetProperty("name", out var v) ? TextValue(v) : "";

        var body = new StringBuilder();
        void Line(string text)
        {
            body.Append(text).Append('\n');
            if (body.Length > MaxHeader) throw new InvalidDataException("Generated header exceeds 1 MiB. Split this model.");
        }
        void Data(FormattableString line) => Line(FormattableString.Invariant(line));
        var used = new HashSet<string>();
        var next = new Dictionary<string, int>();
        string Symbol(string prefix, string name)
        {
            var stem = prefix + "_" + Slug(name);
            var id = stem;
            int n = next.GetValueOrDefault(stem, 1);
            while (!used.Add(id)) id = stem + "_" + (++n).ToString(CultureInfo.InvariantCulture);
            next[stem] = n;
            return id;
        }

        Line("#pragma once");
        Line("// GLB metadata at rest. Indices belong to this model. Regenerate after editing it.");
        Line($"namespace {scope} {{");
        Line(Types.ReplaceLineEndings("\n"));
        var parents = Enumerable.Repeat(-1, count).ToArray();
        var local = new Matrix4x4[count];
        for (int i = 0; i < count; ++i)
        {
            var node = nodes[i];
            local[i] = Transform(node);
            if (!node.TryGetProperty("children", out var children)) continue;
            foreach (var child in children.EnumerateArray())
            {
                int j = Index(child, count);
                if (parents[j] != -1) throw new InvalidDataException("A GLB node has multiple parents.");
                parents[j] = i;
            }
        }
        // Some rigs store children before parents. Walk each chain iteratively, once.
        var model = new Matrix4x4[count];
        var state = new byte[count];
        var stack = new Stack<int>();
        for (int i = 0; i < count; i++)
        {
            for (int j = i; j != -1 && state[j] != 2; j = parents[j])
            {
                if (state[j] == 1) throw new InvalidDataException("Cycle in GLB node hierarchy.");
                state[j] = 1;
                stack.Push(j);
            }
            while (stack.TryPop(out int j))
            {
                model[j] = parents[j] == -1 ? local[j] : local[j] * model[parents[j]];
                state[j] = 2;
            }
        }
        int joints = 0, attachments = 0;
        for (int i = 0; i < meshes.Length; ++i)
        {
            var name = Name(meshes[i]);
            Data($"inline constexpr Mesh {Symbol("mesh", name)}{{{i}, {Literal(name)}}};");
        }
        var ids = new string[count];
        var identity = Basis(Matrix4x4.Identity);
        Line("// pivot is relative to the parent. model_pivot includes all ancestors. Missing indices are -1.");
        for (int i = 0; i < count; ++i)
        {
            var node = nodes[i];
            var name = Name(node);
            ids[i] = Symbol("node", name);
            var localAxes = Basis(local[i]);
            var modelAxes = Basis(model[i]);
            // Reuse the aggregate defaults for identity axes and unchanged parent bases.
            var frames = localAxes == identity && modelAxes == localAxes ? "" : $", {{{localAxes}, {Position(local[i])}}}";
            if (modelAxes != localAxes) frames += $", {{{modelAxes}, {Position(model[i])}}}";
            Data($"inline constexpr Node {ids[i]}{{{i}, {parents[i]}, {Ref(node,"mesh",meshes.Length)}, {Ref(node,"skin",skins.Length)}, {Position(local[i])}, {Position(model[i])}, {Literal(name)}{frames}}};");
            if (node.TryGetProperty("extras", out var extras) && extras.ValueKind == JsonValueKind.Object &&
                extras.TryGetProperty("slyForgeAttachmentType", out var kind))
            {
                Data($"inline constexpr Attachment {Symbol("attachment",name)}{{{Literal(TextValue(kind))}, {ids[i]}}};");
                ++attachments;
            }
        }
        for (int i = 0; i < skins.Length; ++i)
        {
            var skin = skins[i];
            var name = Name(skin);
            var skinId = Symbol("skin", name);
            Data($"inline constexpr Skin {skinId}{{{i}, {Ref(skin,"skeleton",count)}, {Literal(name)}}};");
            var seen = new HashSet<int>();
            foreach (var joint in skin.GetProperty("joints").EnumerateArray())
            {
                int j = Index(joint, count);
                if (!seen.Add(j)) throw new InvalidDataException("Duplicate joint in glTF skin.");
                Data($"inline constexpr Joint {Symbol("joint",Name(nodes[j]))}{{{skinId}, {seen.Count-1}, {ids[j]}}};");
                ++joints;
            }
            if (seen.Count == 0) throw new InvalidDataException("GLB skin has no joints.");
        }
        for (int i = 0; i < clips.Length; ++i)
        {
            var clip = clips[i];
            var name = Name(clip);
            var channels = clip.GetProperty("channels");
            var samplers = Items(clip, "samplers");
            int size = channels.GetArrayLength();
            if (size == 0) throw new InvalidDataException("Empty animation.");
            bool known = true;
            float start = float.PositiveInfinity, end = 0;
            foreach (var channel in channels.EnumerateArray())
            {
                Ref(channel.GetProperty("target"), "node", count);
                var sampler = samplers[Index(channel.GetProperty("sampler"), samplers.Length)];
                var accessor = accessors[Index(sampler.GetProperty("input"), accessors.Length)];
                Index(sampler.GetProperty("output"), accessors.Length);
                if (accessor.GetProperty("type").GetString() != "SCALAR" || accessor.GetProperty("componentType").GetInt32() != 5126)
                    throw new InvalidDataException("Expected scalar float animation times.");
                if (accessor.TryGetProperty("min", out var min) && accessor.TryGetProperty("max", out var max))
                {
                    float lo = min[0].GetSingle(), hi = max[0].GetSingle();
                    if (lo < 0 || hi < lo) throw new InvalidDataException("Invalid animation time range.");
                    start = Math.Min(start, lo);
                    end = Math.Max(end, hi);
                }
                else known = false;
            }
            var range = known ? $"true, {Float(start)}, {Float(end)}" : "false, 0.0f, 0.0f";
            Data($"inline constexpr Clip {Symbol("clip",name)}{{{i}, {size}, {Literal(name)}, {range}}};");
        }
        Data($"inline constexpr int nodes_count = {count}, joints_count = {joints}, attachments_count = {attachments}, clips_count = {clips.Length};");
        Line("");
        Line(Geometry.ReplaceLineEndings("\n"));
        Line("}");
        var content = body.ToString();
        var marker = "// SlyForge GLB v1 " + Hash(Encoding.UTF8.GetBytes(sourceKey)) + " " + Hash(Encoding.UTF8.GetBytes(content));
        var header = marker + "\n" + content;
        if (header.Length > MaxHeader) throw new InvalidDataException("Generated header exceeds 1 MiB. Split this model.");
        return new(scope, header, ids[0], count, joints, attachments, clips.Length);
    }

    internal void CheckTarget(ProjectArchive project)
    {
        foreach (var (path, data) in project.Entries)
        {
            if (!path.Equals(PathInProject, StringComparison.OrdinalIgnoreCase)) continue;
            int split = Array.IndexOf(data, (byte)'\n');
            var prefix = Header[..(Header.IndexOf('\n') - 64)];
            if (path != PathInProject || split != prefix.Length + 64 ||
                !data.AsSpan(0, split).SequenceEqual(Encoding.ASCII.GetBytes(prefix + Hash(data.AsSpan(split + 1)))))
                throw new InvalidDataException($"Keep {path} intact. It was edited or belongs to a different source. Choose another header name.");
        }
    }

    // Only operate on a project snapshot. GuestWorkspace performs the transactional disk/conflict checks.
    internal void Apply(ProjectArchive snapshot, bool addInclude)
    {
        CheckTarget(snapshot);
        if (addInclude)
        {
            var bytes = snapshot.Entries[Main];
            var text = snapshot.ReadText(Main);
            if (!Regex.IsMatch(text, @"(?m)^[ \t]*#[ \t]*include[ \t]*[""<]" + Regex.Escape(FileName) + @"["">]"))
            {
                int offset = bytes.AsSpan().StartsWith(Encoding.UTF8.Preamble) ? Encoding.UTF8.Preamble.Length : 0;
                var firstLine = text.IndexOf('\n');
                var eol = firstLine > 0 && text[firstLine - 1] == '\r' ? "\r\n" : "\n";
                byte[] directive = Encoding.ASCII.GetBytes(Include + eol);
                snapshot.Entries[Main] = [..bytes[..offset], ..directive, ..bytes[offset..]];
            }
        }
        snapshot.SetText(PathInProject, Header);
    }
}
