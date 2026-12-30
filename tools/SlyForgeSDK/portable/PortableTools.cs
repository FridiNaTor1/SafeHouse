using Microsoft.Win32.SafeHandles;
using System.Runtime.InteropServices;
using System.Security.Cryptography;

namespace SlySdk.Native;

// Paths come from the trusted SDK installation or an explicit host setting.
// Never resolve a tool relative to a project, its contents or the working directory.
internal static class PortableTools
{
    private static readonly Lazy<string> CompilerRoot = new(FindCompiler);
    private static readonly Lazy<string> LinuxValidator = new(FindValidator);
    internal static string Validator => OperatingSystem.IsLinux() ? LinuxValidator.Value :
        Path.Combine(GuestWorkspace.Kit, "sly-validate.exe");

    internal static string CompilerDirectory() => CompilerRoot.Value;
    private static string FindCompiler()
    {
        if (Environment.GetEnvironmentVariable("SLYFORGE_LLVM_BIN") is { Length: >0 } path)
        {
            if (!Path.IsPathFullyQualified(path))
                throw new InvalidDataException("SLYFORGE_LLVM_BIN must be an absolute directory.");
            return Path.GetFullPath(path);
        }
        if (OperatingSystem.IsWindows())
        {
            var bundled = Path.Combine(AppContext.BaseDirectory, "Toolchain", "wasm32", "bin");
            if (Directory.Exists(bundled)) return bundled;
            return Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
                "Programs", "SlyForge Studio", "Toolchain", "wasm32", "bin");
        }
        foreach (var bin in Directory.EnumerateDirectories("/usr/lib", "llvm-*")
            .Select(path => (path, version: int.TryParse(Path.GetFileName(path).AsSpan(5), out var n) ? n : 0))
            .OrderByDescending(item => item.version)
            .Select(item => Path.Combine(item.path, "bin")).Append("/usr/bin"))
            if (File.Exists(Path.Combine(bin, "clang")) && File.Exists(Path.Combine(bin, "wasm-ld"))) return bin;
        throw new FileNotFoundException("Install LLVM clang and wasm-ld or specify SLYFORGE_LLVM_BIN.");
    }

    private static string FindValidator()
    {
        var native = GuestToolchain.Fingerprints().FirstOrDefault(f => f.Name is "sly-validate" or "sly-validate.exe");
        if (native.Name != null) return Path.Combine(GuestWorkspace.Kit, native.Name);

        // Only a cross-published app has these embedded resources. Build the trusted
        // validator in a private folder, independently of any mod or project inputs.
        var temp = Directory.CreateTempSubdirectory("slyforge-validator-");
        AppDomain.CurrentDomain.ProcessExit += (_, _) => {
            try { temp.Delete(true); } catch (IOException) { } catch (UnauthorizedAccessException) { }
        };
        temp.CreateSubdirectory("include-host");
        foreach (var name in new[] { "validate.cpp", "include-host/guest_preflight.h" })
        {
            using var input = typeof(PortableTools).Assembly.GetManifestResourceStream(name)
                ?? throw new InvalidDataException("Build the Linux CLI with its native validator.");
            using var output = File.Create(Path.Combine(temp.FullName, name));
            input.CopyTo(output);
        }
        using var limit = new CancellationTokenSource(TimeSpan.FromMinutes(2));
        GuestBuild.Run("/usr/bin/c++", temp.FullName, ["-std=c++20", "validate.cpp", "-o", "sly-validate"], limit.Token)
            .GetAwaiter().GetResult();
        return Path.Combine(temp.FullName, "sly-validate");
    }

    internal static void PinLinux(GuestToolchain tools, List<FileStream> pins, bool validatorOnly, bool starter)
    {
        foreach (var (name, hash) in GuestToolchain.Fingerprints())
        {
            if (!starter && name.StartsWith("starter/", StringComparison.Ordinal)) continue;
            if (!validatorOnly || name is "sly-validate" or "sly-validate.exe")
                tools.Pin(Path.Combine(GuestWorkspace.Kit, name), name, hash);
        }
        // Distro LLVM files may be symbolic links to the platform's multicall lld.
        // Preserve the wasm-ld invocation name and record the actual binary hashes.
        void AddHostTool(string path)
        {
            var stream = File.OpenRead(path);
            pins.Add(stream);
            tools.Inputs.Add(Path.GetFileName(path), Convert.ToHexString(SHA256.HashData(stream)));
        }
        if (!validatorOnly)
        {
            AddHostTool(tools.Compiler);
            AddHostTool(tools.Linker);
        }
        if (!tools.Inputs.ContainsKey(Path.GetFileName(Validator))) AddHostTool(Validator);
    }

    // https://man7.org/linux/man-pages/man2/statx.2.html
    // https://github.com/torvalds/linux/blob/master/include/uapi/linux/stat.h
    [StructLayout(LayoutKind.Explicit, Size=256)]
    private struct Statx
    {
        [FieldOffset(0)] public uint Mask;
        [FieldOffset(16)] public uint Links;
        [FieldOffset(28)] public ushort Mode;
    }

    [DllImport("libc", EntryPoint="statx", SetLastError=true)]
    private static extern int Stat(SafeFileHandle fd, string name, int flags, uint mask, out Statx stat);

    internal static void CheckRegularFile(SafeFileHandle file, string path)
    {
        const int emptyPath = 0x1000;
        const uint typeAndLinks = 0x0001 | 0x0004;
        if (Stat(file, "", emptyPath, typeAndLinks, out var s) != 0 ||
            (s.Mask & typeAndLinks) != typeAndLinks || (s.Mode & 0xf000) != 0x8000 || s.Links != 1)
            throw new InvalidDataException("Invalid or linked file: " + path);
    }
}
