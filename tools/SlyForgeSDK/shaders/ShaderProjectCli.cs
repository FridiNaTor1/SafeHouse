using System.Text.Json;

namespace SlySdk.Native;

// Data-only path shared by the two command-line builders. Deliberately never
// load a checkout, use loose files, open a DLL or compile any imported source.
internal static class ShaderProjectCli
{
    internal const string Usage = "shader-info <snapshot.slyn> [--save-copy <new-file.slyn>]";

    internal static object Inspect(string[] args)
    {
        if (args is not (["shader-info", _] or ["shader-info", _, "--save-copy", _]))
            throw new ArgumentException(Usage);
        static string PathToArchive(string name)
        {
            string path = Path.GetFullPath(name);
            if (!Path.GetExtension(path).Equals(".slyn", StringComparison.OrdinalIgnoreCase))
                throw new InvalidDataException("Expected a .slyn project.");
            return path;
        }

        var project = ProjectArchive.Load(PathToArchive(args[1]));
        if (!GuestWorkspace.IsGuest(project) || project.Game != "sly3" ||
            project.Manifest["id"]?.ToString() != GuestShaders.Id || project.Manifest["apiVersion"]?.GetValue<int>() != 1)
            throw new InvalidDataException("Expected a Sly 3 Shader Studio project.");
        var files = GuestShaders.Read(project);
        var fragment = files["post.frag"];
        int sectionBytes = GuestShaders.SectionBytes(project);
        if (!project.Entries.TryGetValue(GuestWorkspace.Manifest, out var manifest) || manifest.Length > 65536)
            throw new InvalidDataException("Missing or oversized manifest.json.");
        using var doc = JsonDocument.Parse(project.ReadText(GuestWorkspace.Manifest), new JsonDocumentOptions { MaxDepth = 6 });
        var root = doc.RootElement;
        if (root.GetProperty("id").GetString() != GuestShaders.Id || root.GetProperty("version").GetString() != project.Version ||
            root.GetProperty("runtime").GetProperty("abi").GetString() != "0.1")
            throw new InvalidDataException("Unsupported Shader Studio manifest or project version.");
        double intensity = root.GetProperty("settings").GetProperty("sf_shader_strength").GetProperty("default").GetDouble();
        if (!double.IsFinite(intensity) || intensity is < 0 or > 1 || Math.Abs(intensity*20 - Math.Round(intensity*20)) > 1e-8)
            throw new InvalidDataException("Expected sf_shader_strength.default in [0,1] with step 0.05.");
        var pipeline = files.TryGetValue("pipeline.json", out string? text) ? GuestShaderPipeline.Parse(text) : null;
        var report = new {
            id = GuestShaders.Id, section = pipeline==null ? GuestShaders.Section : GuestShaders.SectionV2, sectionBytes,
            pipeline, pipelineValues = pipeline==null ? null : GuestShaderPipeline.Values(pipeline),
            preset = ShaderCatalog.Identify(fragment), values = ShaderCatalog.Read(fragment),
            author = project.Author, intensity, regions = project.Regions,
            permissions = root.GetProperty("permissions").EnumerateArray().Select(p => p.GetString()).ToArray(),
            stageBytes = files.Keys.ToDictionary(name => "src/"+name, name => project.Entries["src/"+name].Length),
            imageSection = GuestShaderImages.Present(project) ? GuestShaderImages.Section : null,
            imageSectionBytes = GuestShaderImages.SectionBytes(project),
            images = GuestShaderImages.Paths.Where(project.Entries.ContainsKey).ToDictionary(path => path, path => new {
                width = GuestShaderImages.Width(path), height = GuestShaderImages.Height(path),
                bytes = project.Entries[path].Length, sha256 = GuestWorkspace.Hash(project.Entries[path])
            }),
            copied = args.Length == 4, glslCompiled = false, runtimeTested = false
        };
        if (args.Length == 4) {
            var destination = PathToArchive(args[3]);
            ProjectArchive.ValidatePath(Path.GetFileName(destination));
            for (string? path=destination; path!=null; path=Path.GetDirectoryName(path))
                if ((File.Exists(path) || Directory.Exists(path)) && (File.GetAttributes(path) & FileAttributes.ReparsePoint) != 0)
                    throw new IOException("Choose a destination without linked files or directories.");
            // Atomically create a new archive, even if another writer races us.
            project.SaveChecked(destination, null);
        }
        return report;
    }
}
