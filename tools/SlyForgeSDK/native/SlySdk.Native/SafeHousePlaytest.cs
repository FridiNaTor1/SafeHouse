using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.IO.Compression;
using System.Text.Json.Nodes;

namespace SlySdk.Native;

internal static class SafeHousePlaytest
{
    internal static ProcessStartInfo Prepare(
        SafeHouseInstallations.Installation installation, SafeHouseInstallations.World? world, DirectoryInfo session,
        JsonObject? manifest, IReadOnlyDictionary<string, byte[]> replacements, string? worldArchive = null)
    {
        var executable = installation.RuntimePath ?? throw new InvalidOperationException("SafeHouse runtime missing.");
        RequireBundledDependencies(executable);
        var profile = Path.Combine(session.FullName, "Profile");
        var mods = Path.Combine(profile, "Mods");
        Directory.CreateDirectory(mods);

        var start = new ProcessStartInfo(executable)
        {
            UseShellExecute = false,
            CreateNoWindow = true,
            WorkingDirectory = Path.GetDirectoryName(executable)!,
            RedirectStandardOutput = true,
            RedirectStandardError = true
        };
        Add("--data-dir", installation.DataDirectory);
        Add("--user-dir", profile);
        Add("--mods", mods);
        if (world is { } selected)
            Add("--world", selected.Record.ToString(CultureInfo.InvariantCulture));

        // Avoid inherited mod overrides from a SafeHouse session that launched the SDK.
        start.Environment.Remove("SLY3_MOD_PACKAGE");
        start.Environment.Remove("SLY2_MODS");
        start.Environment.Remove("SLY3_MOD_LUA_DEBUG_ID");
        start.Environment.Remove("SLY3_MOD_LUA_DEBUG_LINE");
        start.Environment.Remove("SLY3_MOD_LUA_DEBUG_DIR");
        if (worldArchive is not null || replacements.Count > 0)
        {
            var archive = worldArchive ?? Path.Combine(session.FullName, "playtest.sly3mod");
            var package = Path.Combine(session.FullName, "Package");
            if (worldArchive is null) SafeHouseTexturePack.Save(archive, manifest!, replacements);
            ZipFile.ExtractToDirectory(archive, package);
            File.Delete(archive);
            Add("--mod-package", package);
        }
        else
            start.ArgumentList.Add("--no-mod-packages");

        return start;

        void Add(string option, string value)
        {
            start.ArgumentList.Add(option);
            start.ArgumentList.Add(value);
        }
    }

    internal static async Task RequireCapability(SafeHouseInstallations.Installation game, string argument,
        string version, string unavailable, CancellationToken token)
    {
        token.ThrowIfCancellationRequested();
        var executable = game.RuntimePath;
        if (!File.Exists(executable)) throw new InvalidOperationException(unavailable);
        RequireBundledDependencies(executable!);
        var start = new ProcessStartInfo(executable!)
        {
            UseShellExecute = false, CreateNoWindow = true,
            WorkingDirectory = Path.GetDirectoryName(executable)!,
            RedirectStandardOutput = true, RedirectStandardError = true
        };
        start.ArgumentList.Add(argument);
        using var timeout = CancellationTokenSource.CreateLinkedTokenSource(token);
        timeout.CancelAfter(TimeSpan.FromSeconds(8));
        using var process = Process.Start(start) ?? throw new InvalidOperationException(unavailable);
        var output = ReadOutput(process.StandardOutput);
        var errors = ReadOutput(process.StandardError);
        try { await process.WaitForExitAsync(timeout.Token).ConfigureAwait(false); }
        catch (OperationCanceledException)
        {
            try { if (!process.HasExited) process.Kill(entireProcessTree: true); }
            catch (InvalidOperationException) { }
            await process.WaitForExitAsync().ConfigureAwait(false);
            token.ThrowIfCancellationRequested();
            throw new InvalidOperationException(unavailable);
        }
        await Task.WhenAll(output, errors).ConfigureAwait(false);
        if (process.ExitCode != 0 || !output.Result.Contains(version, StringComparer.Ordinal))
            throw new InvalidOperationException(unavailable);
    }

    private static void RequireBundledDependencies(string executable)
    {
        if (!string.Equals(executable, SafeHouseInstallations.BundledRuntimePath, StringComparison.OrdinalIgnoreCase)) return;
        var folder = Path.GetDirectoryName(executable)!;
        var manifest = Path.Combine(folder, "playtest-dependencies.txt");
        if (!File.Exists(manifest)) throw new InvalidDataException("This SlyForge installation is missing the Playtest dependency list.");
        foreach (var name in File.ReadLines(manifest))
        {
            if (Path.GetFileName(name) != name || !name.EndsWith(".dll", StringComparison.OrdinalIgnoreCase))
                throw new InvalidDataException("This SlyForge installation has an invalid Playtest dependency list.");
            if (!File.Exists(Path.Combine(folder, name)))
                throw new InvalidDataException($"The SlyForge Playtest runtime is missing {name}.");
        }
    }

    internal static void RemoveSession(DirectoryInfo session)
    {
        var temp = Path.TrimEndingDirectorySeparator(Path.GetFullPath(Path.GetTempPath()));
        if (!string.Equals(session.Parent?.FullName, temp, StringComparison.OrdinalIgnoreCase)
            || !session.Name.StartsWith("sly-sdk-playtest-", StringComparison.Ordinal)) return;
        try { session.Delete(recursive: true); }
        catch (IOException) { }
        catch (UnauthorizedAccessException) { }
    }

    internal static async Task<string[]> ReadOutput(StreamReader reader, Action<string>? onLine = null)
    {
        const int retainedLines = 22;
        var lines = new Queue<string>(retainedLines);
        while (await reader.ReadLineAsync().ConfigureAwait(false) is { } line)
        {
            if (string.IsNullOrWhiteSpace(line)) continue;
            if (lines.Count == retainedLines) lines.Dequeue();
            var message = line.Trim();
            lines.Enqueue(message);
            onLine?.Invoke(message);
        }
        return lines.ToArray();
    }
}
