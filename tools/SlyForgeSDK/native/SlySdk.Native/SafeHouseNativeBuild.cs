using System.Diagnostics;
using System.IO;
using System.Reflection.PortableExecutable;
using System.Runtime.InteropServices;
using Microsoft.Win32.SafeHandles;

namespace SlySdk.Native;

internal static class SafeHouseNativeBuild
{
    internal const string TargetName = "Sly3-Release";
    private static readonly StringComparer Paths = OperatingSystem.IsWindows()
        ? StringComparer.OrdinalIgnoreCase : StringComparer.Ordinal;

    internal sealed record Configuration(string BuildDirectory, string SourceDirectory, string CMakePath,
        string? BuildConfiguration, IReadOnlyList<string> Configurations, bool IsMultiConfiguration)
    {
        internal string Target => TargetName;
    }

    internal sealed record BuildLine(string Text, bool IsError);
    internal sealed record Result(int ExitCode, string? RuntimePath)
    {
        internal bool Succeeded => ExitCode == 0;
    }

    private static string SdkToolchain => Path.Combine(AppContext.BaseDirectory, "Toolchain");
    internal static string BundledClangd => Path.Combine(SdkToolchain, "llvm-mingw", "bin", "clangd.exe");
    internal static bool HasBundledToolchain =>
        File.Exists(Path.Combine(SdkToolchain, "cmake", "bin", "cmake.exe"))
        && File.Exists(Path.Combine(SdkToolchain, "ninja", "ninja.exe"))
        && File.Exists(Path.Combine(SdkToolchain, "llvm-mingw", "bin", "x86_64-w64-mingw32-clang++.exe"));

    internal static async Task<Configuration> ConfigureBundledAsync(string sourceDirectory, IProgress<BuildLine>? progress,
        CancellationToken token)
    {
        token.ThrowIfCancellationRequested();
        if (!HasBundledToolchain) throw new InvalidOperationException("The SDK's bundled C++ toolchain is missing.");
        var source = Normalize(sourceDirectory);
        var mingwFile = Path.Combine(source, "cmake", "mingw-toolchain.cmake");
        if (!File.Exists(Path.Combine(source, TargetName, "gadget.cpp")) || !File.Exists(mingwFile))
            throw new InvalidDataException("Choose the SafeHouse source checkout, which contains Sly3-Release and cmake.");
        var build = Path.Combine(source, "build", "slyforge-sdk");
        var cmake = Path.Combine(SdkToolchain, "cmake", "bin", "cmake.exe");
        if (File.Exists(Path.Combine(build, "CMakeCache.txt")))
        {
            var existing = ReadConfiguration(build, source);
            if (!Paths.Equals(existing.CMakePath, cmake))
                throw new InvalidDataException("The SDK build folder already belongs to a different toolchain. Connect it as an existing CMake build.");
        }
        Directory.CreateDirectory(build);
        var bootstrap = new Configuration(build, source, cmake, "Release", ["Release"], false);
        var ninja = Path.Combine(SdkToolchain, "ninja", "ninja.exe");
        var mingw = Path.Combine(SdkToolchain, "llvm-mingw");
        string[] arguments =
        [
            "-S", source, "-B", build, "-G", "Ninja", $"-DCMAKE_MAKE_PROGRAM={ninja}",
            $"-DCMAKE_TOOLCHAIN_FILE={mingwFile}", $"-DCANE_MINGW_ROOT={mingw}",
            "-DCMAKE_BUILD_TYPE=Release", "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON",
            "-DCANE_BUILD_SLY3=ON", "-DCANE_BUILD_SLY2=OFF", "-DCANE_BUILD_BENTLEY=OFF",
            "-DCANE_BUILD_LAUNCHER=OFF", "-DBUILD_TESTING=OFF", "-DSLY3_VULKAN=OFF", "-DCANE_LTO=OFF"
        ];
        var exitCode = await RunAsync(bootstrap, arguments, progress, token).ConfigureAwait(false);
        if (exitCode != 0) throw new InvalidDataException($"CMake configuration failed (exit {exitCode}). See the build log.");
        return ReadConfiguration(build, source);
    }

    internal static Configuration ReadConfiguration(string buildDirectory, string? expectedSourceDirectory = null)
    {
        var build = Normalize(buildDirectory);
        var cachePath = Path.Combine(build, "CMakeCache.txt");
        if (!File.Exists(cachePath))
            throw new InvalidDataException("Choose a configured CMake build directory containing CMakeCache.txt.");
        var cache = ReadCache(cachePath);

        if (!cache.TryGetValue("CMAKE_HOME_DIRECTORY", out var home) || !Path.IsPathFullyQualified(home))
            throw new InvalidDataException("The CMake cache does not identify a source checkout.");
        var source = Normalize(home);
        if (expectedSourceDirectory is not null && !Paths.Equals(source, Normalize(expectedSourceDirectory)))
            throw new InvalidDataException($"This build is configured for a different source checkout: {source}");
        if (cache.TryGetValue("CMAKE_CACHEFILE_DIR", out var originalBuild)
            && (!Path.IsPathFullyQualified(originalBuild) || !Paths.Equals(build, Normalize(originalBuild))))
            throw new InvalidDataException("This CMake build directory was moved. Select the original build directory or configure it again.");

        var target = Path.Combine(source, TargetName);
        bool standalone = Paths.Equals(Path.GetFileName(source), TargetName) && File.Exists(Path.Combine(source, "main.cpp"));
        if (!File.Exists(Path.Combine(source, "CMakeLists.txt"))
            || (!standalone && !File.Exists(Path.Combine(target, "CMakeLists.txt"))))
            throw new InvalidDataException("The selected build does not point to a SafeHouse Sly 3 source checkout.");
        if (Disabled(cache, "CANE_BUILD_SLY3"))
            throw new InvalidDataException("Sly 3 is disabled in this CMake configuration.");
        var targetList = Path.Combine(build, "CMakeFiles", "TargetDirectories.txt");
        if (File.Exists(targetList)
            && !File.ReadLines(targetList).Any(path => Paths.Equals(Path.GetFileName(path.Trim()), TargetName + ".dir")))
            throw new InvalidDataException("The selected CMake build does not contain the Sly3-Release target.");

        if (!cache.TryGetValue("CMAKE_COMMAND", out var cmake) || !Path.IsPathFullyQualified(cmake)
            || !Paths.Equals(Path.GetFileName(cmake), OperatingSystem.IsWindows() ? "cmake.exe" : "cmake")
            || !File.Exists(cmake))
            throw new InvalidDataException("The CMake executable recorded by this build is unavailable. Reconfigure the build with an installed CMake.");

        var configurations = (cache.GetValueOrDefault("CMAKE_CONFIGURATION_TYPES") ?? "")
            .Split(';', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries)
            .Distinct(StringComparer.OrdinalIgnoreCase).ToArray();
        bool multi = configurations.Length > 0;
        if (!multi && cache.GetValueOrDefault("CMAKE_BUILD_TYPE") is { Length: > 0 } single)
            configurations = [single];
        if (configurations.Any(value => value != Path.GetFileName(value) || value is "." or ".."))
            throw new InvalidDataException("The CMake cache contains an invalid build configuration name.");
        var selected = configurations.FirstOrDefault(value => value.Equals("Release", StringComparison.OrdinalIgnoreCase))
            ?? configurations.FirstOrDefault();
        return new Configuration(build, source, Path.GetFullPath(cmake), selected, Array.AsReadOnly(configurations), multi);
    }

    internal static async Task<Result> BuildAsync(Configuration configuration, IProgress<BuildLine>? progress = null,
        CancellationToken cancellationToken = default)
    {
        cancellationToken.ThrowIfCancellationRequested();
        var live = ReadConfiguration(configuration.BuildDirectory, configuration.SourceDirectory);
        var selected = configuration.BuildConfiguration ?? live.BuildConfiguration;
        if (selected is not null)
        {
            selected = live.Configurations.FirstOrDefault(value => value.Equals(selected, StringComparison.OrdinalIgnoreCase));
            if (selected is null)
                throw new InvalidDataException("The selected CMake configuration has changed. Choose the build directory again.");
        }

        var arguments = new List<string> { "--build", live.BuildDirectory, "--target", live.Target, "--parallel", "2" };
        if (live.IsMultiConfiguration && selected is not null)
        {
            arguments.Add("--config");
            arguments.Add(selected);
        }
        progress?.Report(new BuildLine($"CMake | {live.Target} | {selected ?? "default"} | {live.BuildDirectory}", false));
        int exitCode = await RunAsync(live, arguments, progress, cancellationToken).ConfigureAwait(false);
        return new Result(exitCode, exitCode == 0 ? FindRuntime(live, selected) : null);
    }

    internal static async Task<string?> PrepareIntelliSenseAsync(Configuration configuration,
        IProgress<BuildLine>? progress = null, CancellationToken cancellationToken = default)
    {
        cancellationToken.ThrowIfCancellationRequested();
        var live = ReadConfiguration(configuration.BuildDirectory, configuration.SourceDirectory);
        var database = Path.Combine(live.BuildDirectory, "compile_commands.json");
        if (File.Exists(database)) return database;

        var cache = ReadCache(Path.Combine(live.BuildDirectory, "CMakeCache.txt"));
        var generator = cache.GetValueOrDefault("CMAKE_GENERATOR") ?? "";
        if (!generator.StartsWith("Ninja", StringComparison.Ordinal)
            && !generator.Contains("Makefiles", StringComparison.Ordinal))
        {
            progress?.Report(new BuildLine($"CMake | The {generator} generator does not export compile_commands.json.", false));
            return null;
        }

        progress?.Report(new BuildLine("CMake | Generating compile commands for C++ IntelliSense.", false));
        string[] arguments = ["-S", live.SourceDirectory, "-B", live.BuildDirectory, "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON"];
        int exitCode = await RunAsync(live, arguments, progress, cancellationToken).ConfigureAwait(false);
        if (exitCode != 0)
            throw new InvalidDataException($"CMake could not prepare C++ IntelliSense (exit {exitCode}). See the build log.");
        if (!File.Exists(database))
            throw new InvalidDataException("CMake did not produce compile_commands.json. See the build log.");
        return database;
    }

    internal static IReadOnlyList<string> RuntimeDependencyDirectories(Configuration configuration, string runtimePath)
    {
        var live = ReadConfiguration(configuration.BuildDirectory, configuration.SourceDirectory);
        var cache = ReadCache(Path.Combine(live.BuildDirectory, "CMakeCache.txt"));
        var directories = new List<string>();
        AddDirectory(Path.GetDirectoryName(runtimePath));
        if (!OperatingSystem.IsWindows()) return directories.AsReadOnly();

        var checkout = Paths.Equals(Path.GetFileName(live.SourceDirectory), TargetName)
            ? Path.GetDirectoryName(live.SourceDirectory) ?? live.SourceDirectory : live.SourceDirectory;
        var ffmpeg = cache.GetValueOrDefault("CANE_FFMPEG_ROOT");
        if (string.IsNullOrEmpty(ffmpeg) || Disabled(cache, "CANE_FFMPEG_ROOT"))
            ffmpeg = Path.Combine(checkout, "Libraries", "ffmpeg", "ffmpeg-master-latest-win64-lgpl-shared");
        AddDirectory(Path.Combine(ffmpeg, "bin"));

        var mingw = cache.GetValueOrDefault("CANE_MINGW_ROOT");
        if (!string.IsNullOrEmpty(mingw))
        {
            var architecture = cache.GetValueOrDefault("CANE_MINGW_ARCH");
            if (architecture is not ("x86_64" or "i686" or "aarch64" or "armv7" or "arm64ec"))
                architecture = ReadMingwArchitecture(runtimePath);
            if (architecture is not null)
                AddDirectory(Path.Combine(mingw, architecture + "-w64-mingw32", "bin"));
            AddDirectory(Path.Combine(mingw, "bin"));
        }

        foreach (var key in new[] { "CMAKE_CXX_COMPILER", "CMAKE_OBJDUMP" })
            if (cache.TryGetValue(key, out var tool) && Path.IsPathFullyQualified(tool) && File.Exists(tool))
                AddDirectory(Path.GetDirectoryName(tool));
        return directories.AsReadOnly();

        void AddDirectory(string? directory)
        {
            if (string.IsNullOrEmpty(directory) || !Path.IsPathFullyQualified(directory) || !Directory.Exists(directory)) return;
            directory = Normalize(directory);
            if (!directories.Contains(directory, Paths)) directories.Add(directory);
        }
    }

    private static string? ReadMingwArchitecture(string executable)
    {
        try
        {
            using var stream = File.OpenRead(executable);
            using var image = new PEReader(stream);
            return image.PEHeaders.CoffHeader.Machine switch
            {
                Machine.Amd64 => "x86_64",
                Machine.I386 => "i686",
                Machine.Arm64 => "aarch64",
                Machine.ArmThumb2 => "armv7",
                _ => null
            };
        }
        catch (Exception error) when (error is IOException or BadImageFormatException or UnauthorizedAccessException)
        {
            return null;
        }
    }

    private static async Task<int> RunAsync(Configuration configuration, IEnumerable<string> arguments,
        IProgress<BuildLine>? progress, CancellationToken cancellationToken)
    {
        cancellationToken.ThrowIfCancellationRequested();
        var start = new ProcessStartInfo(configuration.CMakePath)
        {
            WorkingDirectory = configuration.BuildDirectory,
            UseShellExecute = false, CreateNoWindow = true, RedirectStandardOutput = true, RedirectStandardError = true
        };
        foreach (var argument in arguments) start.ArgumentList.Add(argument);
        using var job = OperatingSystem.IsWindows() ? CreateJobObject(IntPtr.Zero, IntPtr.Zero) : null;
        using var process = Process.Start(start) ?? throw new IOException("Unable to start CMake.");
        // A Windows job keeps grandchildren tracked when Ninja exits before its compiler or shell.
        bool tracksChildren = job is { IsInvalid: false } && AssignProcessToJobObject(job, process.SafeHandle);
        var output = ReadLines(process.StandardOutput, false);
        var errors = ReadLines(process.StandardError, true);
        var logs = Task.WhenAll(output, errors);
        try
        {
            await process.WaitForExitAsync(cancellationToken).ConfigureAwait(false);
            await logs.WaitAsync(cancellationToken).ConfigureAwait(false);
        }
        catch (OperationCanceledException)
        {
            if (!tracksChildren || !TerminateJobObject(job!, 1))
            {
                try { if (!process.HasExited) process.Kill(entireProcessTree: true); }
                catch (InvalidOperationException) { }
            }
            await process.WaitForExitAsync().ConfigureAwait(false);
            await logs.ConfigureAwait(false);
            throw;
        }
        return process.ExitCode;

        async Task ReadLines(StreamReader reader, bool isError)
        {
            while (await reader.ReadLineAsync().ConfigureAwait(false) is { } line)
                progress?.Report(new BuildLine(line, isError));
        }
    }

    internal static string? FindRuntime(Configuration configuration, string? selected)
    {
        var build = configuration.BuildDirectory;
        string[] roots = [Path.Combine(build, "bin"), Path.Combine(build, TargetName), build];
        var name = OperatingSystem.IsWindows() ? TargetName + ".exe" : TargetName;
        return roots.Select(root => configuration.IsMultiConfiguration && selected is not null
                ? Path.Combine(root, selected, name) : Path.Combine(root, name))
            .FirstOrDefault(File.Exists);
    }

    private static Dictionary<string, string> ReadCache(string file)
    {
        var entries = new Dictionary<string, string>(StringComparer.Ordinal);
        foreach (var line in File.ReadLines(file))
        {
            if (line.Length == 0 || line[0] is '/' or '#') continue;
            var separator = line.IndexOf(':');
            var assignment = line.IndexOf('=');
            if (separator <= 0 || assignment <= separator) continue;
            entries[line[..separator]] = line[(assignment + 1)..];
        }
        return entries;
    }

    private static bool Disabled(Dictionary<string, string> cache, string option) =>
        cache.TryGetValue(option, out var value) &&
        (value.ToUpperInvariant() is "0" or "FALSE" or "OFF" or "NO" or "N" or "IGNORE" or "NOTFOUND" or ""
            || value.EndsWith("-NOTFOUND", StringComparison.OrdinalIgnoreCase));

    private static string Normalize(string path) => Path.TrimEndingDirectorySeparator(Path.GetFullPath(path));

    [DllImport("kernel32.dll", EntryPoint = "CreateJobObjectW")]
    [DefaultDllImportSearchPaths(DllImportSearchPath.System32)]
    private static extern SafeFileHandle CreateJobObject(IntPtr attributes, IntPtr name);

    [DllImport("kernel32.dll")]
    [DefaultDllImportSearchPaths(DllImportSearchPath.System32)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool AssignProcessToJobObject(SafeFileHandle job, SafeProcessHandle process);

    [DllImport("kernel32.dll")]
    [DefaultDllImportSearchPaths(DllImportSearchPath.System32)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool TerminateJobObject(SafeFileHandle job, uint exitCode);
}
