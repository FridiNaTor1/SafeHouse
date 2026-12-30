using System.Diagnostics;
using System.IO;
using System.Text;
using System.Text.Json;

namespace SlySdk.Native;

// Blender owns its own Python interpreter. A crash or cancellation cannot corrupt
// the WPF document. Each edit is previewed from a self-contained, private GLB.
internal static class BlenderBackend
{
    internal enum Tool { Unwrap, Cube, Pack, Bevel, Reduce, Mirror, Repair, Pulse, Blend, Copy }
    internal const int MaxGlb = 32 * 1024 * 1024;
    internal static string? Locate()
    {
        string programs = Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles);
        string local = Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData);
        return new[] {
            Path.Combine(AppContext.BaseDirectory, "Blender", "blender.exe"),
            Path.Combine(local, "Programs", "SlyForge Studio", "Blender", "blender.exe"),
            Path.Combine(programs,"Blender Foundation","Blender 4.5","blender.exe"),
            Environment.GetEnvironmentVariable("SLYFORGE_BLENDER")
        }.FirstOrDefault(p => !string.IsNullOrWhiteSpace(p) && Path.IsPathFullyQualified(p) &&
            string.Equals(Path.GetFileName(p),"blender.exe",StringComparison.OrdinalIgnoreCase) && File.Exists(p));
    }

    internal static void ValidateSource(byte[] glb)
    {
        if (glb.Length is < 28 or > MaxGlb || !glb.AsSpan().StartsWith("glTF"u8))
            throw new InvalidDataException("Choose a self-contained GLB (up to 32 MiB).");
        var root = GltfMaterialEdit.ReadDocument(glb, out _);
        foreach (var key in new[] {"images","buffers"})
        {
            if (root[key] is not { } array) continue;
            foreach (var item in array.AsArray())
                if (item?["uri"] != null)
                    throw new InvalidDataException("Pack the textures and buffers in the GLB to edit it in Studio.");
        }
    }

    internal static async Task<byte[]> TransformAsync(byte[] source, Tool tool, double value,
        CancellationToken token, string? executable = null)
    {
        var path = executable ?? Locate() ?? throw new FileNotFoundException(
            "Install the SlyForge Blender tools or Blender 4.5 LTS.");
        ValidateSource(source);
        token.ThrowIfCancellationRequested();
        var job = Directory.CreateTempSubdirectory("SlyForgeModel-");
        string Entry(string file) => Path.Combine(job.FullName, file);
        try
        {
            var op = tool.ToString().ToLowerInvariant();
            await File.WriteAllBytesAsync(Entry("source.glb"), source, token);
            await File.WriteAllBytesAsync(Entry("request.json"),
                JsonSerializer.SerializeToUtf8Bytes(new { op, amount = value }), token);
            await using (var python = typeof(BlenderBackend).Assembly.GetManifestResourceStream(
                             "SlyForge.Modeling.Blender.py") ?? throw new FileNotFoundException("Missing Blender bridge."))
            await using (var script = File.Create(Entry("job.py")))
                await python.CopyToAsync(script, token);
            using var timeout = CancellationTokenSource.CreateLinkedTokenSource(token);
            timeout.CancelAfter(TimeSpan.FromMinutes(3));
            var start = new ProcessStartInfo
            {
                FileName = path, WorkingDirectory = job.FullName, UseShellExecute = false,
                RedirectStandardOutput = true, RedirectStandardError = true, CreateNoWindow = true,
                StandardOutputEncoding = Encoding.UTF8, StandardErrorEncoding = Encoding.UTF8
            };
            foreach (var arg in new[] { "--background", "--factory-startup", "--disable-autoexec",
                "--offline-mode", "--threads", "2", "--python-exit-code", "17", "--python",
                Entry("job.py"), "--", job.FullName })
                start.ArgumentList.Add(arg);
            foreach (var key in new[] { "PYTHONHOME", "PYTHONPATH", "PYTHONSTARTUP", "BLENDER_SYSTEM_SCRIPTS",
                "BLENDER_SYSTEM_PYTHON", "BLENDER_SYSTEM_EXTENSIONS", "BLENDER_USER_RESOURCES" })
                start.Environment.Remove(key);
            foreach (var key in new[] { "BLENDER_USER_SCRIPTS", "BLENDER_USER_CONFIG", "BLENDER_USER_EXTENSIONS",
                "BLENDER_USER_DATAFILES" })
                start.Environment[key] = Directory.CreateDirectory(Entry(key)).FullName;
            start.Environment["TMP"] = start.Environment["TEMP"] = job.FullName;
            using var proc = Process.Start(start) ?? throw new IOException("Blender could not start.");
            var log = Drain(proc.StandardOutput);
            var errors = Drain(proc.StandardError);
            try { await proc.WaitForExitAsync(timeout.Token); }
            catch (OperationCanceledException)
            {
                try { if (!proc.HasExited) proc.Kill(entireProcessTree: true); }
                catch (InvalidOperationException) { }
                await proc.WaitForExitAsync();
                await Task.WhenAll(log,errors);
                token.ThrowIfCancellationRequested();
                throw new TimeoutException("Blender took more than three minutes. Try a lighter model.");
            }
            string text = await log, error = await errors;
            if (proc.ExitCode != 0 || !text.Contains("SLYFORGE_OK ", StringComparison.Ordinal))
            {
                var message = text.Split('\n').FirstOrDefault(l => l.StartsWith("SLYFORGE_ERROR "))?[15..].Trim();
                message ??= (error + "\n" + text).Trim().Split('\n').LastOrDefault();
                throw new InvalidDataException($"Blender · {message ?? proc.ExitCode.ToString()}");
            }
            var output = new FileInfo(Entry(tool == Tool.Blend ? "result.blend" : "result.glb"));
            if (!output.Exists || output.Length < 20 || output.Length > (tool == Tool.Blend ? 128 * 1024 * 1024 : MaxGlb))
                throw new InvalidDataException("Blender produced no usable model or the file is too large.");
            var bytes = await File.ReadAllBytesAsync(output.FullName, token);
            if (tool != Tool.Blend) ValidateSource(bytes);
            return bytes;
        }
        finally
        {
            // This directory is unique to this invocation and never contains a project.
            try { job.Delete(recursive: true); } catch (IOException) { } catch (UnauthorizedAccessException) { }
        }
    }

    private static async Task<string> Drain(StreamReader stream)
    {
        var tail = new StringBuilder();
        var chunk = new char[2048];
        while (await stream.ReadAsync(chunk) is int read && read > 0)
        {
            tail.Append(chunk,0,read);
            if (tail.Length > 16384) tail.Remove(0,tail.Length - 16384);
        }
        return tail.ToString();
    }
}
