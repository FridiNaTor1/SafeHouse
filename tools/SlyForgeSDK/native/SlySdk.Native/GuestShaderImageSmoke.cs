using System.IO;
using System.Text;
using System.Text.Json.Nodes;

namespace SlySdk.Native;

// Data-only tests. The caller supplies its freshly reopened Studio project.
// No guest code, compiler, watcher, installer or game process is started here.
internal static class GuestShaderImageSmoke
{
    private static void Need(bool condition, string message)
    {
        if (!condition) throw new InvalidDataException("Shader images: " + message);
    }

    private static void Reject(Action action, string reason)
    {
        try { action(); }
        catch (Exception e) when (e is IOException or InvalidDataException or UnauthorizedAccessException) { return; }
        throw new InvalidDataException("Shader images accepted " + reason);
    }

    internal static void Verify(ProjectArchive p, string outputDirectory)
    {
        GuestShaderImages.Validate(p);
        foreach (var path in GuestShaderImages.Paths)
            Need(p.Entries.ContainsKey(path), "fixture lacks " + path);
        VerifySections(p);
        VerifyHelpers();
        VerifyCheckout(p, Path.Combine(outputDirectory, "copy", "Images.slyn"));
    }

    private static void VerifySections(ProjectArchive p)
    {
        var info = new GuestLibrary.Info(GuestShaders.Id, p.Name, p.Version, "", "0.1",
            ["runtime.basic", "hud.write", "world.read"], [.. p.Regions], false, false, "hud", p.Author);
        byte[] header = "\0asm\u0001\0\0\0"u8.ToArray();
        byte[] Encode(ProjectArchive project) => GuestShaders.Attach(project, info, header);
        void Review(byte[] module) => GuestModuleReport.CheckShaderPipeline(module, info);
        static byte[] Section(string name, byte[] payload)
        {
            using var stream = new MemoryStream();
            using var writer = new BinaryWriter(stream, Encoding.UTF8, true);
            writer.Write((byte)0);
            writer.Write7BitEncodedInt(1 + name.Length + payload.Length);
            writer.Write(name);
            writer.Write(payload);
            return stream.ToArray();
        }

        var bare = p.Snapshot();
        foreach (var path in GuestShaderImages.Paths) GuestShaderImages.Set(bare, path, null);
        var code = Encode(bare);
        Review(code);
        Need(GuestShaderImages.SectionBytes(bare) == 0, "orphan image section");
        for (byte flags=1; flags<=3; ++flags)
        {
            var candidate = bare.Snapshot();
            byte[] sky = (flags & 1) == 0 ? [] : p.Entries[GuestShaderImages.Sky];
            byte[] water = (flags & 2) == 0 ? [] : p.Entries[GuestShaderImages.Water];
            if (sky.Length != 0) GuestShaderImages.Set(candidate, GuestShaderImages.Sky, sky);
            if (water.Length != 0) GuestShaderImages.Set(candidate, GuestShaderImages.Water, water);
            var expected = Section("slyforge.images.1", [flags, ..sky, ..water]);
            var built = Encode(candidate);
            Need(built.AsSpan().StartsWith(code) && built.AsSpan(code.Length).SequenceEqual(expected),
                "profile, flags, order or pixels differ");
            Review(built);
        }

        var images = Encode(p)[code.Length..];
        var v1 = GuestShaders.Starter("No pipeline", "QA");
        var old = Encode(v1);
        Review(old);
        byte[] legacy = Enumerable.Repeat((byte)' ', GuestShaders.MaxSectionBytes).ToArray();
        int jsonBytes = GuestShaders.SectionBytes(v1) - 1 - GuestShaders.Section.Length;
        old.AsSpan(old.Length - jsonBytes).CopyTo(legacy);
        Review([.. header, .. Section(GuestShaders.Section, legacy)]);
        Reject(() => Review([.. header, .. Section(GuestShaders.Section, [.. legacy, 32])]), "oversized legacy v1");
        Reject(() => GuestShaderImages.Set(v1, GuestShaderImages.Sky, p.Entries[GuestShaderImages.Sky]), "v1 with images");
        Reject(() => Review([.. old, .. images]), "images after v1");
        Reject(() => Review([.. header, .. images, .. code[header.Length..]]), "images before v2");
        Reject(() => Review([.. code, .. images, .. images]), "duplicate images");
        Reject(() => Review([.. code, .. images[..^1]]), "truncated section");
        Reject(() => GuestModuleReport.CheckShaderPipeline(Encode(p), info with { Permissions = ["hud.write"] }), "missing permission");
        foreach (var flags in new byte[] { 0, 1, 3, 4, 255 })
            Reject(() => Review([.. code, .. Section("slyforge.images.1", [flags, .. p.Entries[GuestShaderImages.Water]])]), "invalid flags or byte count");
        var plain = v1.Snapshot();
        plain.SetText(GuestShaders.Pipeline, GuestShaderPipeline.Defaults);
        var profile = new JsonObject();
        foreach (var (name, value) in GuestShaders.Read(plain)) profile[name] = value;
        var profiles = new JsonObject { ["one"] = profile, ["two"] = profile.DeepClone() };
        byte[] two = [.. header, .. Section(GuestShaders.SectionV2, Encoding.UTF8.GetBytes(profiles.ToJsonString()))];
        Review(two);
        Reject(() => Review([.. two, .. images]), "ambiguous multi-profile images");
        var malformed = p.Snapshot();
        malformed.Entries["src/images/SKY.rgb"] = p.Entries[GuestShaderImages.Sky];
        Reject(() => Encode(malformed), "aliased image path");
        foreach (var path in GuestShaderImages.Paths)
        {
            int length = path == GuestShaderImages.Sky ? 512 * 256 * 3 : 256 * 256 * 3;
            var draft = bare.Snapshot();
            foreach (int size in new[] { 0, length-1, length+1 })
                Reject(() => GuestShaderImages.Set(draft, path, new byte[size]), "wrong RGB8 length");
            Need(!GuestShaderImages.Present(draft), "failed import mutated the project");
        }
    }

    private static void VerifyHelpers()
    {
        var sample = GuestShaders.Starter("Budget", "QA");
        var pipeline = GuestShaderPipeline.Parse(GuestShaderPipeline.Defaults);
        var libs = new JsonObject();
        foreach (var path in GuestShaderImages.Paths) libs[GuestShaderImages.Module(path)] = GuestShaderImages.Source(path);
        pipeline["libraries"] = libs;
        sample.SetText(GuestShaders.Pipeline, GuestShaderPipeline.Encode(pipeline));
        sample.SetText(GuestShaders.Common, "#include \"lib/sky.glsl\"\n#include \"lib/water.glsl\"\n");
        sample.SetText(GuestShaders.Fragment, "vec3 sfShade(vec3 rgb, vec2 uv){return studioWater(studioSky(rgb,uv),uv);}");
        var result = GuestShaderLibraries.Check(GuestShaders.Read(sample));
        Need(result?.Guest.Reads == 6, "image library texture accounting");
        void Invalid(string stage, string code)
        {
            var bad = sample.Snapshot();
            bad.SetText(stage, code);
            Reject(() => GuestShaders.SectionBytes(bad), code);
        }
        Invalid(GuestShaders.Vertex, "vec2 sfVertex(vec2 uv){return sfWaterUV(uv);}");
        Invalid(GuestShaders.Fragment, "vec3 sfShade(vec3 rgb,vec2 uv){return sfSkyImage();}");
        Invalid(GuestShaders.Fragment, "vec3 sfShade(vec3 rgb,vec2 uv){return rgb*sfHasSky(uv);}");
        Invalid(GuestShaders.Fragment, "vec3 sfShade(vec3 rgb,vec2 uv){for(int i=0;i<8;++i){for(int j=0;j<3;++j){rgb=studioSky(rgb,uv);}}return rgb;}");
    }

    private static void VerifyCheckout(ProjectArchive p, string file)
    {
        GuestWorkspace.CreateRecovered(p, file);
        var copy = ProjectArchive.Load(file);
        var ws = GuestWorkspace.Load(copy, file);
        ws.CheckBuildInputs(copy);
        var sky = GuestShaderImages.Sky;
        var water = GuestShaderImages.Water;
        string path = ws.Safe(sky);
        var original = copy.Entries[sky];
        byte[] buffer = [.. original];
        buffer[0] ^= 0x7f;
        GuestShaderImages.Set(copy, sky, buffer);
        buffer[0] ^= 0x7f;
        Need(!copy.Entries[sky].AsSpan().SequenceEqual(original), "retained a mutable import buffer");
        Reject(() => ws.CheckBuildInputs(copy), "unsaved replacement");
        ws.Save(copy, file);
        ws.CheckBuildInputs(copy);
        Need(ProjectArchive.Load(file).Entries[sky].AsSpan().SequenceEqual(copy.Entries[sky]), "archive replacement");
        string stable = ProjectArchive.FileHash(file);
        File.WriteAllBytes(path, original);
        Reject(() => ws.Save(copy, file), "external edit overwritten");
        Reject(() => ws.CheckBuildInputs(copy), "stale image during build");
        Need(ProjectArchive.FileHash(file) == stable && File.ReadAllBytes(path).AsSpan().SequenceEqual(original), "conflict damage");
        File.WriteAllBytes(path, [1]);
        Reject(() => GuestWorkspace.Load(ProjectArchive.Load(file), file), "short checkout image");
        File.Delete(path);
        Reject(() => GuestWorkspace.Load(ProjectArchive.Load(file), file), "missing checkout image");
        File.WriteAllBytes(path, copy.Entries[sky]);
        string other = ws.Safe("src/images/other.rgb");
        File.WriteAllBytes(other, [1]);
        Reject(() => ws.CheckDisk(), "unrecognized loose image");
        File.Delete(other);
        GuestShaderImages.Set(copy, sky, null);
        Reject(() => ws.CheckBuildInputs(copy), "unsaved removal");
        if (OperatingSystem.IsWindows())
        {
            using var guard = File.OpenRead(file);
            Reject(() => ws.Save(copy, file), "locked project replacement");
            ws.CheckDisk();
            Need(File.Exists(path) && ProjectArchive.FileHash(file) == stable, "rollback after locked archive");
        }
        ws.Save(copy, file);
        var reopened = ProjectArchive.Load(file);
        ws = GuestWorkspace.Load(reopened, file);
        Need(!File.Exists(path) && !reopened.Entries.ContainsKey(sky) &&
             reopened.Entries[water].AsSpan().SequenceEqual(p.Entries[water]), "single removal");
        GuestShaderImages.Set(reopened, water, null);
        ws.Save(reopened, file);
        var empty = ProjectArchive.Load(file);
        ws = GuestWorkspace.Load(empty, file);
        Need(!GuestShaderImages.Present(empty) && !File.Exists(ws.Safe(water)), "last removal");
        foreach (string name in GuestShaderImages.Paths) GuestShaderImages.Set(empty, name, p.Entries[name]);
        ws.Save(empty, file);
        ws.CheckBuildInputs(empty);
        Need(GuestShaders.SectionBytes(empty) == GuestShaders.SectionBytes(p), "changed code after reimport");
    }
}
