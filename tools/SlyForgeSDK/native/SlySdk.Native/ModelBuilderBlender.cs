using System.Diagnostics;
using System.IO;
using System.Text;

namespace SlySdk.Native;

// Blender owns the editable file. Only a temporary GLB crosses back into the
// draft, on the user's explicit request. Never pass a game or project path.
internal static class ModelBuilderBlender
{
    private const int MaxBlend = 128 * 1024 * 1024;

    private const string Empty = """
        import bpy, os
        bpy.ops.wm.read_factory_settings(use_empty=True)
        bpy.ops.wm.save_as_mainfile(filepath=os.environ['SLYFORGE_RESULT'], compress=True, check_existing=False)
        """;

    private const string Export = """
        import bpy, os
        objects = list(bpy.context.scene.objects)
        if not any(o.type == 'MESH' for o in objects):
            raise ValueError("No mesh. Add a mesh and save your working copy in Blender (Ctrl+S).")
        if bpy.data.libraries or any(o.type not in {'MESH', 'EMPTY'} or o.instance_type != 'NONE'
                                     or o.animation_data or (o.type == 'MESH' and o.data.shape_keys)
                                     for o in objects):
            raise ValueError("Use static meshes only. Convert curves, realize instances and remove rigs or animation before importing.")
        if any(image.source == 'FILE' and not image.packed_file and image.users for image in bpy.data.images):
            raise ValueError("Pack external textures with File > External Data > Pack Resources and save again.")
        if 'FINISHED' not in bpy.ops.export_scene.gltf(
            filepath=os.environ['SLYFORGE_RESULT'], export_format='GLB', check_existing=False,
            use_active_scene=True, export_apply=True, export_yup=True, export_texcoords=True,
            export_normals=True, export_materials='EXPORT', export_skins=False,
            export_animations=False, export_cameras=False, export_lights=False):
            raise ValueError("Blender could not export this mesh.")
        """;

    internal static async Task CreateAsync(string executable, string destination, ModelBuilderDocument document,
        CancellationToken token)
    {
        if (!Path.GetExtension(destination).Equals(".blend",StringComparison.OrdinalIgnoreCase) || Path.Exists(destination))
            throw new IOException("Choose a new .blend filename.");
        var bytes = document.Parts.Length == 0
            ? await RunAsync(executable,null,Empty,"blank.blend",MaxBlend,token)
            : await BlenderBackend.TransformAsync(MeshOnly(document).BuildGlb(),BlenderBackend.Tool.Blend,0,token,executable);
        var temporary = Path.Combine(Path.GetDirectoryName(destination)!, ".slyforge-" + Guid.NewGuid().ToString("N") + ".tmp");
        try
        {
            await File.WriteAllBytesAsync(temporary,bytes,token);
            token.ThrowIfCancellationRequested();
            File.Move(temporary,destination,overwrite:false);
        }
        finally { if (File.Exists(temporary)) File.Delete(temporary); }
    }

    // Keep game-specific attachments and motion bindings in the owning draft.
    internal static ModelBuilderDocument MeshOnly(ModelBuilderDocument source) =>
        source with { PreservePartPivots = true, AttachmentPoints = null, DoorMotions = null, ArtifactSha256 = null };

    internal static async Task<byte[]> ReadSavedAsync(string executable, string workFile, CancellationToken token)
    {
        if (!Path.GetExtension(workFile).Equals(".blend",StringComparison.OrdinalIgnoreCase) ||
            new FileInfo(workFile) is not { Exists:true, Length: >= 12 and <= MaxBlend })
            throw new InvalidDataException("Save a Blender working copy of up to 128 MiB.");
        var result = await RunAsync(executable,workFile,Export,"result.glb",BlenderBackend.MaxGlb,token);
        BlenderBackend.ValidateSource(result);
        return result;
    }

    // This process belongs to the user. Closing Model Builder never closes Blender.
    internal static void OpenEditor(string executable, string workFile)
    {
        var start = StartInfo(executable,workFile,background:false);
        using var editor = Process.Start(start) ?? throw new IOException("Blender could not start.");
    }

    private static ProcessStartInfo StartInfo(string executable,string? scene,bool background)
    {
        var start = new ProcessStartInfo
        {
            FileName = executable, UseShellExecute = false, CreateNoWindow = true,
            WorkingDirectory = Path.GetDirectoryName(executable)!
        };
        if (background) start.ArgumentList.Add("--background");
        foreach (var option in new[] { "--factory-startup","--disable-autoexec","--offline-mode" })
            start.ArgumentList.Add(option);
        if (background)
            foreach (var option in new[] { "--threads","2","--python-exit-code","17" })
                start.ArgumentList.Add(option);
        if (scene != null) start.ArgumentList.Add(Path.GetFullPath(scene));
        foreach (var variable in new[] { "PYTHONHOME", "PYTHONPATH", "PYTHONSTARTUP", "BLENDER_SYSTEM_SCRIPTS",
            "BLENDER_SYSTEM_PYTHON", "BLENDER_SYSTEM_EXTENSIONS", "BLENDER_USER_RESOURCES" })
            start.Environment.Remove(variable);
        return start;
    }

    // Only the isolated worker (or the explicit UI smoke instance) can be cancelled.
    internal static async Task<byte[]> RunAsync(string executable,string? scene,string script,string output,
        int limit,CancellationToken token,bool background = true)
    {
        token.ThrowIfCancellationRequested();
        var job = Directory.CreateTempSubdirectory("SlyForgeBuilder-");
        try
        {
            var start = StartInfo(executable,scene,background);
            var result = Path.Combine(job.FullName,output);
            start.WorkingDirectory = job.FullName;
            start.Environment["SLYFORGE_RESULT"] = result;
            foreach (var key in new[] { "BLENDER_USER_SCRIPTS","BLENDER_USER_CONFIG","BLENDER_USER_EXTENSIONS","BLENDER_USER_DATAFILES" })
                start.Environment[key] = Directory.CreateDirectory(Path.Combine(job.FullName,key)).FullName;
            start.Environment["TMP"] = start.Environment["TEMP"] = job.FullName;
            start.ArgumentList.Add("--python-expr");
            start.ArgumentList.Add(script);
            start.RedirectStandardOutput = start.RedirectStandardError = true;
            start.StandardOutputEncoding = start.StandardErrorEncoding = Encoding.UTF8;
            using var timeout = CancellationTokenSource.CreateLinkedTokenSource(token);
            timeout.CancelAfter(TimeSpan.FromMinutes(3));
            using var process = Process.Start(start) ?? throw new IOException("Blender could not start.");
            var log = Drain(process.StandardOutput);
            var errors = Drain(process.StandardError);
            try { await process.WaitForExitAsync(timeout.Token); }
            catch (OperationCanceledException)
            {
                try { if (!process.HasExited) process.Kill(entireProcessTree:true); }
                catch (InvalidOperationException) { }
                await process.WaitForExitAsync();
                await Task.WhenAll(log,errors);
                token.ThrowIfCancellationRequested();
                throw new TimeoutException("Blender took more than three minutes.");
            }
            var detail = (await log + "\n" + await errors).Split('\n',StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);
            if (process.ExitCode != 0 || !File.Exists(result))
                throw new InvalidDataException(detail.LastOrDefault(line => line.StartsWith("ValueError:") ||
                    line.StartsWith("RuntimeError:")) ?? "Blender could not process this model.");
            var size = new FileInfo(result).Length;
            if (size == 0 || size > limit)
                throw new InvalidDataException($"Choose a smaller model (up to {limit / 1048576} MiB).");
            return await File.ReadAllBytesAsync(result,token);
        }
        finally
        {
            try { job.Delete(recursive:true); } catch (IOException) { } catch (UnauthorizedAccessException) { }
        }
    }

    private static async Task<string> Drain(StreamReader stream)
    {
        var tail = new StringBuilder();
        var buffer = new char[2048];
        while (await stream.ReadAsync(buffer) is int read && read > 0)
        {
            tail.Append(buffer,0,read);
            if (tail.Length > 8192) tail.Remove(0,tail.Length-8192);
        }
        return tail.ToString();
    }
}
