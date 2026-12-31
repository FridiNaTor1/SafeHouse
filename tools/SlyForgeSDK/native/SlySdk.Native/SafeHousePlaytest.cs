using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.IO.Compression;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json.Nodes;

namespace SlySdk.Native;

internal static class SafeHousePlaytest
{
    internal static ProcessStartInfo Prepare(
        SafeHouseInstallations.Installation installation, SafeHouseInstallations.World? world, DirectoryInfo session,
        JsonObject? manifest, IReadOnlyDictionary<string, byte[]> replacements, string? worldArchive = null,
        bool testWorld = false, bool vehicleAppearance = false, bool vehicleAddon = false)
    {
        var executable = installation.RuntimePath ?? throw new InvalidOperationException("SafeHouse runtime missing.");
        RequireBundledDependencies(executable);
        var profile = Path.Combine(session.FullName, "Profile");
        var mods = Path.Combine(profile, "Mods");
        Directory.CreateDirectory(mods);
        CopyPlaySettings(installation.SettingsPath, profile);

        var start = new ProcessStartInfo(executable)
        {
            UseShellExecute = false,
            CreateNoWindow = true,
            WorkingDirectory = Path.GetDirectoryName(executable)!,
            RedirectStandardOutput = true,
            RedirectStandardError = true
        };
        ApplyRuntimeDependencyPath(start, installation);
        Add("--data-dir", installation.DataDirectory);
        Add("--user-dir", profile);
        Add("--mods", mods);
        if (!testWorld && world is { } selected)
            Add("--world", selected.Record.ToString(CultureInfo.InvariantCulture));
        if (testWorld) start.ArgumentList.Add("--mod-test-world");
        if (vehicleAppearance) start.ArgumentList.Add(SafeHouseVehicleAppearance.PlaytestArgument);
        if (vehicleAddon) start.ArgumentList.Add(SafeHouseVehicleAppearance.SpawnArgument);

        // Avoid inherited mod overrides from a SafeHouse session that launched the SDK.
        foreach (var key in new[] { "SLY3_START", "SLY3_STARTOID", "SLY3_START_AT", "SLY3_ADDLO", "SLY3_SETPOS", "SLY3_CAMAT", "SLY2N_SETPROGRESS", "SLY2N_SAVEAT" })
            start.Environment.Remove(key);
        start.Environment.Remove("SLY3_RUNTIME_TEST_WORLD_READ");
        start.Environment.Remove("SLYFORGE_COVERAGE_FRAME");
        start.Environment.Remove("SLYFORGE_VK_RAY_QUERY");
        start.Environment.Remove("SLYFORGE_STUDIO_LIGHTS");
        start.Environment.Remove("SLY3_RUNTIME_TEST_MODULE");
        start.Environment.Remove("SLY3_RUNTIME_TEST_BEHAVIOR");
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

    // FLoadDisplaySettings reads both Settings.ini and sly2input::profilePath.
    // The second file holds action overrides for keyboard and controller. Keep
    // the allowlist explicit: no game saves, mod grants or debug settings.
    private static void CopyPlaySettings(string? settings, string profile)
    {
        if (settings == null || Path.GetDirectoryName(settings) is not { Length: > 0 } source) return;
        CopyIfPresent(settings, "Settings.ini");
        var actions = Path.Combine("Saves", "advanced_controls.json");
        CopyIfPresent(Path.Combine(source, actions), actions);

        void CopyIfPresent(string file, string relative)
        {
            if (!File.Exists(file)) return;
            try
            {
                using var input = new FileStream(file, FileMode.Open, FileAccess.Read, FileShare.Read | FileShare.Delete);
                var target = Path.Combine(profile, relative);
                Directory.CreateDirectory(Path.GetDirectoryName(target)!);
                // Keep the disposable copy writable even for a read-only source.
                using var output = File.Create(target);
                input.CopyTo(output);
            }
            catch (Exception issue) when (issue is FileNotFoundException or DirectoryNotFoundException) { }
        }
    }

    // A Studio launched from a capture/route shell must still use the real
    // controls and the gameplay camera. Keep instrumentation for explicit tests.
    internal static void UseInteractiveInput(ProcessStartInfo start)
    {
        foreach (var key in new[] { "SLY2N_PCOPT", "SLY2N_TESTKEYS", "SLY2N_TESTMOUSE", "SLY2N_TESTCURSOR",
            "SLY2N_ROUTE", "SLY2N_FREECAMAT", "SLY2N_TELEPORT", "SLY2N_HIDDENWINDOW" })
            start.Environment.Remove(key);
    }

    // Older runtimes can terminate on an unknown option. Check for both string
    // literals before launching, then require the actual probe's reply as usual.
    private static async Task<bool> ContainsProbe(FileStream image, string argument, string? version, CancellationToken token)
    {
        var option = Encoding.ASCII.GetBytes(argument + '\0');
        // The Windows host uses _wgetenv so a Unicode project path survives
        // staging. Only this marker may be a UTF-16 literal in the executable.
        var wide = argument == AtmosphereVariable ? Encoding.Unicode.GetBytes(argument + '\0') : null;
        var marker = version == null ? Array.Empty<byte>() : Encoding.ASCII.GetBytes(version + '\0');
        var buffer = new byte[64 * 1024];
        var overlap = Math.Max(Math.Max(option.Length, marker.Length), wide?.Length ?? 0) - 1;
        bool hasOption = false, hasMarker = version == null;
        int kept = 0;
        while (true)
        {
            int read = await image.ReadAsync(buffer.AsMemory(kept), token).ConfigureAwait(false);
            if (read == 0) return false;
            int length = kept + read;
            hasOption = hasOption || buffer.AsSpan(0, length).IndexOf(option) >= 0
                || (wide != null && buffer.AsSpan(0, length).IndexOf(wide) >= 0);
            hasMarker = hasMarker || buffer.AsSpan(0, length).IndexOf(marker) >= 0;
            if (hasOption && hasMarker) return true;
            kept = Math.Min(length, overlap);
            Buffer.BlockCopy(buffer, length - kept, buffer, 0, kept);
        }
    }

    internal const string AtmosphereVariable = "SLY3_STUDIO_ATMOSPHERE";

    internal static async Task StageAtmosphere(ProcessStartInfo start, DirectoryInfo session,
        SafeHouseInstallations.World world, byte[] bytes, string unavailable)
    {
        SafeHouseNativeWorldProject.ValidateAtmosphere(world,bytes);
        using var image = new FileStream(start.FileName, FileMode.Open, FileAccess.Read, FileShare.Read, 4096,
            FileOptions.Asynchronous | FileOptions.SequentialScan);
        if (!await ContainsProbe(image, AtmosphereVariable, null, CancellationToken.None).ConfigureAwait(false))
            throw new InvalidOperationException(unavailable);
        // Earlier players understand the preview variable but ignore grading.
        // Keep plain v1 previews available and reject silently altered colours.
        var fields = JsonNode.Parse(bytes)!.AsObject();
        bool Changed(string key,double neutral) => (fields[key]?.GetValue<double>() ?? neutral) != neutral;
        if (Changed("exposure",0) || Changed("contrast",1) || Changed("warmth",0) || Changed("saturation",1))
        {
            image.Position = 0;
            if (!await ContainsProbe(image,"--mod-level-atmosphere-support","slyforge-level-atmosphere/1",
                CancellationToken.None).ConfigureAwait(false)) throw new InvalidOperationException(unavailable);
        }
        start.Environment[AtmosphereVariable] = SafeHouseNativeWorldProject.WriteAtmosphere(session.FullName, world, bytes);
    }

    private const string AssetReloadProbe = "--sly-runtime-asset-reload-version";

    internal static async Task<bool> SupportsLiveAssets(SafeHouseInstallations.Installation game)
    {
        try
        {
            await RequireCapability(game, AssetReloadProbe, "sly3-runtime-asset-reload:1",
                "Private asset reload unavailable.", CancellationToken.None).ConfigureAwait(false);
            return true;
        }
        catch (Exception e) when (e is IOException or InvalidOperationException or UnauthorizedAccessException
            or System.ComponentModel.Win32Exception) { return false; }
    }

    internal static async Task RequireCapability(SafeHouseInstallations.Installation game, string argument,
        string version, string unavailable, CancellationToken token, string? value = null, string? additionalVersion = null)
    {
        token.ThrowIfCancellationRequested();
        var executable = game.RuntimePath;
        if (!File.Exists(executable)) throw new InvalidOperationException(unavailable);
        RequireBundledDependencies(executable!);
        using var image = argument is "--guest-ground-preview-support" or "--guest-object-preview-support" or "--guest-object-support" or "--mod-sea-test-support" or "--mod-level-design-support" or "--mod-level-package-support" or "--mod-level-atmosphere-support" or "--mod-editor-preview-support" or "--guest-level-atmosphere-support" or "--sly-runtime-gadgets-version" or AssetReloadProbe
            ? new FileStream(executable!, FileMode.Open, FileAccess.Read, FileShare.Read, 4096,
                FileOptions.Asynchronous | FileOptions.SequentialScan)
            : null;
        if (image != null && !await ContainsProbe(image, argument, version, token).ConfigureAwait(false))
            throw new InvalidOperationException(unavailable);
        token.ThrowIfCancellationRequested();
        var start = new ProcessStartInfo(executable!)
        {
            UseShellExecute = false, CreateNoWindow = true,
            WorkingDirectory = Path.GetDirectoryName(executable)!,
            RedirectStandardOutput = true, RedirectStandardError = true
        };
        ApplyRuntimeDependencyPath(start, game);
        start.ArgumentList.Add(argument);
        if (value is not null) start.ArgumentList.Add(value);
        using var timeout = CancellationTokenSource.CreateLinkedTokenSource(token);
        using var process = Process.Start(start) ?? throw new InvalidOperationException(unavailable);
        // Cold starts of the bundled player on an external drive can outlast the normal probe.
        bool bundled = string.Equals(executable, SafeHouseInstallations.GuestRuntimePath, StringComparison.OrdinalIgnoreCase) ||
            string.Equals(executable, SafeHouseInstallations.BundledRuntimePath, StringComparison.OrdinalIgnoreCase);
        int seconds = bundled ? 30 : 8;
        timeout.CancelAfter(TimeSpan.FromSeconds(seconds));
        var output = ReadOutput(process.StandardOutput);
        var errors = ReadOutput(process.StandardError);
        try { await process.WaitForExitAsync(timeout.Token).ConfigureAwait(false); }
        catch (OperationCanceledException)
        {
            try { if (!process.HasExited) process.Kill(entireProcessTree: true); }
            catch (InvalidOperationException) { }
            await process.WaitForExitAsync().ConfigureAwait(false);
            token.ThrowIfCancellationRequested();
            throw new InvalidOperationException($"SafeHouse · {argument} · timeout ({seconds} s)");
        }
        await Task.WhenAll(output, errors).ConfigureAwait(false);
        if (process.ExitCode != 0 || !output.Result.Contains(version, StringComparer.Ordinal) ||
            (additionalVersion != null && !output.Result.Contains(additionalVersion, StringComparer.Ordinal)))
        {
            var detail = value is null ? null : errors.Result.FirstOrDefault(line => !string.IsNullOrWhiteSpace(line));
            throw new InvalidOperationException(detail is null ? unavailable : $"{unavailable}\n{detail}");
        }
    }

    internal static void ApplyRuntimeDependencyPath(ProcessStartInfo start, SafeHouseInstallations.Installation game)
    {
        start.Environment.Remove("SLY3_STUDIO_VIEWPORT");
        start.Environment.Remove(AtmosphereVariable);
        start.Environment.Remove("SLY3_LEVEL_DESIGN");
        if (game.RuntimeDependencyDirectories is not { Count: > 0 } directories) return;
        var existing = start.Environment.TryGetValue("PATH", out var path) ? path : null;
        start.Environment["PATH"] = string.Join(Path.PathSeparator, directories.Append(existing ?? ""));
    }

    internal static void RequireBundledRuntime(string path, string kind)
    {
        RequireBundledDependencies(path);
        using var manifest = typeof(SafeHousePlaytest).Assembly.GetManifestResourceStream("SlyForge.Runtime.inputs")
            ?? throw new InvalidDataException("Missing runtime fingerprints.");
        using var reader = new StreamReader(manifest);
        using var stream = File.OpenRead(path);
        var expected = kind + " " + Convert.ToHexString(SHA256.HashData(stream));
        while (reader.ReadLine() is { } line)
            if (line.Equals(expected, StringComparison.OrdinalIgnoreCase)) return;
        throw new InvalidDataException(Path.GetFullPath(path));
    }

    internal static void RequireBundledDependencies(string executable)
    {
        if (!string.Equals(executable, SafeHouseInstallations.BundledRuntimePath, StringComparison.OrdinalIgnoreCase)
            && !string.Equals(executable, SafeHouseInstallations.GuestRuntimePath, StringComparison.OrdinalIgnoreCase)) return;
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
