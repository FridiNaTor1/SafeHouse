using System.Diagnostics;
using System.IO;
using System.Text;
using System.Text.Json;
using System.Windows.Media;
using System.Windows.Media.Imaging;

namespace SlySdk.Native;

internal sealed record ShaderRayReport(string State, bool Active, int Queries, int Software, int Triangles)
{
    internal const string Fixture = "studio-test: ray ";
    internal const string Live = "studio-v2: ray ";
    internal bool Bound => Active && State == "bound" && Queries > 0 && Triangles > 0 && Software == 0;
    internal bool NoScene => State is "ready" or "no-scene" or "depth" or "colour";

    internal static ShaderRayReport? Read(string line, string prefix)
    {
        if (line.Length > 1024 || !line.StartsWith(prefix, StringComparison.Ordinal)) return null;
        try
        {
            using var json = JsonDocument.Parse(line.AsMemory(prefix.Length), new JsonDocumentOptions { MaxDepth = 2 });
            var data = json.RootElement;
            var seen = new HashSet<string>(StringComparer.Ordinal);
            if (data.EnumerateObject().Any(item => !seen.Add(item.Name))) return null;
            int Count(string key)
            {
                int n = data.GetProperty(key).GetInt32();
                return n >= 0 ? n : throw new FormatException();
            }
            string? state = data.GetProperty("state").GetString();
            if (state is not ("bound" or "unsupported" or "ready" or "no-scene" or "depth" or "colour" or
                "module" or "pipeline" or "invalid-atlas" or "scene-rejected" or "scene-upload" or "draw-preflight"))
                return null;
            bool active = data.GetProperty("active").GetBoolean();
            int triangles = Count("triangles"), queries = Count("queryDraws"), software = Count("softwareDraws");
            if (active != (state == "bound") || active != (triangles > 0) ||
                !active && queries > 0 && state != "draw-preflight") return null;
            return new(state, active, queries, software, triangles);
        }
        catch (Exception issue) when (issue is JsonException or KeyNotFoundException or FormatException or InvalidOperationException)
        { return null; }
    }
}

internal static class ShaderRayProbe
{
    internal const string Key = "SLYFORGE_VK_RAY_QUERY";
    internal const string Graph = """{"version":2,"passes":["world"],"debug":"final","params":{},"technique":"software"}""";
    internal const string Cases = """{"mode":"room","cases":[{"room":1,"count":0},{"room":2,"count":0}]}""";

    internal enum Result { Untested, Passed, Unsupported, DriverHold, Fallback, Empty, Unconfirmed, Invalid, Image, Kit, Failed, Timeout, Cancelled, Cleanup }

    // Only the two synthetic room images are decoded. Reject a fallback,
    // a stale log, a flat image or a byte-identical result.
    internal static Result Validate(string[] lines, Func<bool> different)
    {
        if (lines.Any(s => s.Contains("frame bypassed", StringComparison.OrdinalIgnoreCase) ||
            s.Contains("validation error", StringComparison.OrdinalIgnoreCase) ||
            s.Contains("device was lost", StringComparison.OrdinalIgnoreCase) ||
            s.Contains("VK_ERROR_DEVICE_LOST", StringComparison.OrdinalIgnoreCase) ||
            s.Contains("VUID-", StringComparison.Ordinal) ||
            s.Contains("studio-test: failed:", StringComparison.Ordinal))) return Result.Failed;
        var states = lines.Where(s => s.StartsWith(ShaderRayReport.Fixture, StringComparison.Ordinal))
            .Select(s => ShaderRayReport.Read(s, ShaderRayReport.Fixture)).ToArray();
        if (states.Length == 0) return Result.Unconfirmed;
        if (states.Length != 2 || states.Any(s => s == null) ||
            !lines.Contains("studio-test: passed") ||
            !lines.Any(s => s.StartsWith("shader-engine: applied studio-look (Vulkan)", StringComparison.Ordinal)))
            return Result.Invalid;
        if (lines.Contains("Vulkan post ray query: using software BVH (driver hold)"))
            return states.All(s => s!.State == "unsupported" && s.Software > 0)
                ? Result.DriverHold : Result.Invalid;
        if (states.Any(s => s!.State == "unsupported")) return Result.Unsupported;
        if (states.Any(s => s!.NoScene)) return Result.Empty;
        if (states.Any(s => s!.Software > 0)) return Result.Fallback;
        if (!states.All(s => s!.Bound)) return Result.Unconfirmed;
        return different() ? Result.Passed : Result.Image;
    }

    private static byte[] ReadRoom(string path)
    {
        var file = new FileInfo(path);
        if (!file.Exists || file.Length is < 32 or > 3 * 1024 * 1024 ||
            file.Attributes.HasFlag(FileAttributes.ReparsePoint)) throw new InvalidDataException();
        using var stream = file.OpenRead();
        Span<byte> header = stackalloc byte[24];
        stream.ReadExactly(header);
        if (!header[..8].SequenceEqual(new byte[] { 137, 80, 78, 71, 13, 10, 26, 10 }) ||
            !header[12..16].SequenceEqual("IHDR"u8) ||
            System.Buffers.Binary.BinaryPrimitives.ReadUInt32BigEndian(header[16..]) != 640 ||
            System.Buffers.Binary.BinaryPrimitives.ReadUInt32BigEndian(header[20..]) != 360)
            throw new InvalidDataException();
        stream.Position = 0;
        var decoder = new PngBitmapDecoder(stream, BitmapCreateOptions.IgnoreColorProfile, BitmapCacheOption.OnLoad);
        var image = new FormatConvertedBitmap(decoder.Frames[0], PixelFormats.Bgra32, null, 0);
        if (decoder.Frames.Count != 1 || image.PixelWidth != 640 || image.PixelHeight != 360)
            throw new InvalidDataException();
        var pixels = new byte[640 * 360 * 4];
        image.CopyPixels(pixels, 640 * 4, 0);
        bool varied = false;
        for (int i = 0; i < pixels.Length; i += 4)
        {
            if (pixels[i + 3] != 255) throw new InvalidDataException();
            if (pixels[i] != pixels[0] || pixels[i + 1] != pixels[1] || pixels[i + 2] != pixels[2]) varied = true;
        }
        return varied ? pixels : throw new InvalidDataException();
    }

    internal static ProcessStartInfo Prepare(DirectoryInfo temp)
    {
        var start = new ProcessStartInfo(SafeHouseInstallations.GuestRuntimePath)
        {
            UseShellExecute = false, CreateNoWindow = true, WorkingDirectory = temp.FullName,
            RedirectStandardOutput = true, RedirectStandardError = true
        };
        foreach (var key in start.Environment.Keys.ToArray())
            if (new[] { "SLY", "SAFEHOUSE", "CANE_", "VK_", "XDG_" }.Any(k => key.StartsWith(k, StringComparison.OrdinalIgnoreCase)))
                start.Environment.Remove(key);
        foreach (var key in new[] { "APPDATA", "LOCALAPPDATA", "USERPROFILE", "TEMP", "TMP", "XDG_DATA_HOME", "XDG_CONFIG_HOME" })
            start.Environment[key] = temp.CreateSubdirectory(key).FullName;
        start.Environment[Key] = "1";
        start.Environment["SLY2N_HIDDENWINDOW"] = "1";
        string profile = temp.CreateSubdirectory("Profile").FullName;
        string mods = Directory.CreateDirectory(Path.Combine(profile, "Mods")).FullName;
        foreach (var item in new[] { "--studio-selftest", "--renderer", "vulkan", "--user-dir", profile,
            "--mods", mods, "--out", "verification.png" }) start.ArgumentList.Add(item);
        // Invariant sources compiled into Studio. Never read the current document.
        void Put(string name, string body) => File.WriteAllText(Path.Combine(temp.FullName, name), body, new UTF8Encoding(false));
        Put("screen.vert", GuestShaders.PassThrough);
        Put("common.glsl", GuestShaders.Helpers + "\n");
        Put("post.frag", "vec3 sfShade(vec3 rgb, vec2 uv) { return rgb; }\n");
        Put("pipeline.json", Graph);
        Put("studio-fixture.json", Cases);
        return start;
    }

    private static async Task<Result> RunCore(DirectoryInfo temp, CancellationToken token)
    {
        var start = Prepare(temp);
        using var process = new Process { StartInfo = start };
        token.ThrowIfCancellationRequested();
        if (!process.Start()) return Result.Failed;
        var trace = new System.Collections.Concurrent.ConcurrentQueue<string>();
        int count = 0;
        void Record(string line)
        {
            if (Interlocked.Increment(ref count) <= 8192 && line.Length <= 2048) trace.Enqueue(line);
        }
        var stdout = SafeHousePlaytest.ReadOutput(process.StandardOutput, Record);
        var stderr = SafeHousePlaytest.ReadOutput(process.StandardError, Record);
        using var stop = token.Register(() =>
        {
            try { if (!process.HasExited) process.Kill(entireProcessTree: true); }
            catch (Exception issue) when (issue is System.ComponentModel.Win32Exception or InvalidOperationException) { }
        });
        await Task.WhenAll(process.WaitForExitAsync(), stdout, stderr).ConfigureAwait(false);
        token.ThrowIfCancellationRequested();
        if (process.ExitCode != 0 || count > 8192) return Result.Failed;
        return Validate(trace.ToArray(), () =>
        {
            try
            {
                var a = ReadRoom(Path.Combine(temp.FullName, "verification.png"));
                var b = ReadRoom(Path.Combine(temp.FullName, "verification-1.png"));
                return !a.AsSpan().SequenceEqual(b);
            }
            catch (Exception) { return false; }
        });
    }

    internal static async Task<Result> Run(CancellationToken cancel)
    {
        using var timeout = CancellationTokenSource.CreateLinkedTokenSource(cancel);
        timeout.CancelAfter(TimeSpan.FromSeconds(60));
        DirectoryInfo? temp = null;
        Result result;
        try
        {
            timeout.Token.ThrowIfCancellationRequested();
            using var pair = await ShaderRuntimePair.Open(SafeHouseInstallations.GuestRuntimePath, "Vulkan")
                .ConfigureAwait(false);
            timeout.Token.ThrowIfCancellationRequested();
            using var shaderc = File.OpenRead(Path.Combine(Path.GetDirectoryName(SafeHouseInstallations.GuestRuntimePath)!,
                "shaderc_shared.dll"));
            var hash = await System.Security.Cryptography.SHA256.HashDataAsync(shaderc, timeout.Token).ConfigureAwait(false);
            if (Convert.ToHexString(hash) != GuestShaders.CompilerHash) return Result.Kit;
            timeout.Token.ThrowIfCancellationRequested();
            temp = Directory.CreateTempSubdirectory("sly-sdk-playtest-");
            result = await RunCore(temp, timeout.Token).ConfigureAwait(false);
        }
        catch (InvalidDataException) when (temp == null) { result = Result.Kit; }
        catch (OperationCanceledException) { result = cancel.IsCancellationRequested ? Result.Cancelled : Result.Timeout; }
        catch (Exception) { result = Result.Failed; }
        if (temp != null)
        {
            for (int i = 0; i < 5; i++)
            {
                SafeHousePlaytest.RemoveSession(temp);
                if (!Directory.Exists(temp.FullName)) break;
                await Task.Delay(120).ConfigureAwait(false);
            }
            if (Directory.Exists(temp.FullName)) result = Result.Cleanup;
        }
        return result;
    }
}
