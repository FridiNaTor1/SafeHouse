using System.IO;
using System.Security.Cryptography;
using System.Text.Json;

namespace SlySdk.Native;

// Keep the exact tool files open without write or delete sharing for the full build.
// Imported packages only need the validator. They do not depend on a C++ installation.
internal sealed class GuestToolchain : IDisposable
{
    private readonly List<FileStream> pins = [];
    internal SortedDictionary<string,string> Inputs { get; } = new(StringComparer.Ordinal);
#if SLYFORGE_PORTABLE
    internal static string Name => OperatingSystem.IsLinux() ? "linux-llvm" : "wasi-sdk-35";
    private static string Bin => PortableTools.CompilerDirectory();
    internal string Compiler => Path.Combine(Bin, OperatingSystem.IsLinux() ? "clang" : "clang.exe");
    internal string Linker => Path.Combine(Bin, OperatingSystem.IsLinux() ? "wasm-ld" : "wasm-ld.exe");
    internal string Validator => PortableTools.Validator;
#else
    internal const string Name = "wasi-sdk-35";
    private static readonly string Bin = Path.Combine(AppContext.BaseDirectory, "Toolchain", "wasm32", "bin");
    internal string Compiler => Path.Combine(Bin, "clang.exe");
    internal string Linker => Path.Combine(Bin, "wasm-ld.exe");
    internal string Validator => Path.Combine(GuestWorkspace.Kit, "sly-validate.exe");
#endif

    internal GuestToolchain(bool validatorOnly = false, bool starter = false)
    {
        try
        {
#if SLYFORGE_PORTABLE
            if (OperatingSystem.IsLinux())
            {
                PortableTools.PinLinux(this, pins, validatorOnly, starter);
                return;
            }
#endif
            if (!validatorOnly)
            {
                Pin(Compiler, "clang.exe", "D5A4FEB2372C76B393CB55659D9CF785F5B3C1A0388BB8158155FE2BDB8B5611");
                Pin(Linker, "wasm-ld.exe", "9A5B8E6B5D8DF6DFFDD8736610EA00892EB66C1D64B35E76FEB1112E914AAD0D");
                Pin(Path.Combine(Bin,"libxml2.dll"), "libxml2.dll", "4C47528E309B2995DFEB1F652296823E72F25324B6FCF472F096FE2DE1F3D988");
            }
            foreach (var (name, hash) in Fingerprints())
            {
                if (!starter && name.StartsWith("starter/",StringComparison.Ordinal)) continue;
                if (!validatorOnly || name == "sly-validate.exe")
                    Pin(Path.Combine(GuestWorkspace.Kit,name), name, hash);
            }
            if (!Inputs.ContainsKey("sly-validate.exe"))
                throw new InvalidDataException("The guest validator was not packaged with this SDK. Repair the installation.");
        }
        catch { Dispose(); throw; }
    }

    internal static IEnumerable<(string Name, string Hash)> Fingerprints()
    {
        using var index = typeof(GuestToolchain).Assembly.GetManifestResourceStream("SlyForge.Guest.inputs")
            ?? throw new InvalidDataException("This build has no SDK fingerprint list.");
        using var reader = new StreamReader(index);
        while (reader.ReadLine() is { } line)
        {
            if (line.Length <= 65 || line[64] != ' ') throw new InvalidDataException("Invalid SDK fingerprint.");
            yield return (line[65..].Replace('\\','/'), line[..64]);
        }
    }

    internal void Pin(string path, string name, string expected)
    {
        if (!File.Exists(path)) throw new FileNotFoundException($"Missing SDK file {name}. Repair the installation.", path);
        if ((File.GetAttributes(path) & FileAttributes.ReparsePoint) != 0)
            throw new InvalidDataException("Linked SDK file: " + name);
        var file = File.OpenRead(path);
        pins.Add(file);
        if (file.Length > 128 * 1024 * 1024 || Convert.ToHexString(SHA256.HashData(file)) != expected)
            throw new InvalidDataException($"SDK checksum mismatch for {name}. Repair the installation.");
        Inputs.Add(name,expected);
    }

    internal const string Overlay = "guest-inputs.json";
    internal void WriteOverlay(string root, IEnumerable<string> sources)
    {
        // Clang's redirect-only filesystem also covers macro-generated includes and
        // __has_include. Only explicitly named files can be preprocessor inputs.
        var files = sources.Select(name => Path.Combine(root,name))
            .Concat(Inputs.Keys.Where(name => name.StartsWith("include/",StringComparison.Ordinal)
                && name.EndsWith(".h",StringComparison.Ordinal)).Select(name => Path.Combine(GuestWorkspace.Kit,name)))
            .Select(name => Path.GetFullPath(name).Replace('\\','/'));
        var overlay = new Dictionary<string,object> {
            ["version"] = 0, ["case-sensitive"] = !OperatingSystem.IsWindows(),
            ["use-external-names"] = false, ["redirecting-with"] = "redirect-only",
            ["roots"] = files.Select(path => new Dictionary<string,string> {
                ["type"]="file", ["name"]=path, ["external-contents"]=path
            })
        };
        File.WriteAllBytes(Path.Combine(root,Overlay), JsonSerializer.SerializeToUtf8Bytes(overlay));
    }

    public void Dispose()
    {
        foreach (var file in pins) file.Dispose();
        pins.Clear();
    }
}
