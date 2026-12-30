using System.IO;
using System.Security.Cryptography;

namespace SlySdk.Native;

// v2 F5 uses the same executable and shaderc that were checked in Studio.
// Do not redirect the player's normal installation or permit a guest override.
internal sealed class ShaderRuntimePair : IDisposable
{
    private readonly List<FileStream> holds = [];
    private ShaderRuntimePair() { }

    internal static Task<ShaderRuntimePair> Open(string runtime, string unavailable) => Task.Run(() =>
    {
        var pair = new ShaderRuntimePair();
        try
        {
            string editor = SafeHouseInstallations.BundledRuntimePath;
            string guest = SafeHouseInstallations.GuestRuntimePath;
            if (!string.Equals(runtime, guest, StringComparison.OrdinalIgnoreCase))
                throw new InvalidDataException("A bundled F5 runtime is required.");
            var a = pair.Pin(editor);
            var b = pair.Pin(guest);
            var first = pair.Pin(Path.Combine(Path.GetDirectoryName(editor)!, "shaderc_shared.dll"));
            var second = pair.Pin(Path.Combine(Path.GetDirectoryName(guest)!, "shaderc_shared.dll"));
            SafeHousePlaytest.RequireBundledRuntime(editor, "WorldEditor");
            SafeHousePlaytest.RequireBundledRuntime(guest, "GuestRuntime");
            if (!Equal(a, b) || !Equal(first, second))
                throw new InvalidDataException("Mismatched shader test components.");
            // BuildActiveGuest calls GuestShaders.Check on the staged files
            // and requires the explicit slyforge-glsl/2 reply before packaging.
            return pair;
        }
        catch (Exception issue)
        {
            pair.Dispose();
            throw new InvalidDataException(unavailable, issue);
        }
    });

    private FileStream Pin(string file)
    {
        if ((File.GetAttributes(Path.GetDirectoryName(file)!) & FileAttributes.ReparsePoint) != 0 ||
            (File.GetAttributes(file) & FileAttributes.ReparsePoint) != 0)
            throw new InvalidDataException("Unexpected link in the shader runtime.");
        var handle = File.Open(file, FileMode.Open, FileAccess.Read, FileShare.Read);
        holds.Add(handle);
        return handle;
    }

    private static bool Equal(Stream a, Stream b) => a.Length == b.Length &&
        SHA256.HashData(a).AsSpan().SequenceEqual(SHA256.HashData(b));

    public void Dispose()
    {
        foreach (var handle in holds) handle.Dispose();
        holds.Clear();
    }
}
