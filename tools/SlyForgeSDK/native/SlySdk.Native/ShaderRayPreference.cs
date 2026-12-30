using System.IO;
using System.Security.Cryptography;
using System.Text;

namespace SlySdk.Native;

// Independent of the project archive, SDK settings, SafeHouse profile and
// shader look. An explicit local choice never stands in for the device test.
internal sealed class ShaderRayPreference
{
    private const string Marker = "slyforge/ray-query/1\n";
    private readonly string? path;
    internal bool Wanted { get; private set; }
    internal bool Temporary { get; private set; }

    internal ShaderRayPreference(string? local, string? projectPath, string? projectKey)
    {
        if (string.IsNullOrEmpty(local) || !Path.IsPathFullyQualified(local) ||
            string.IsNullOrEmpty(projectPath) || !Path.IsPathFullyQualified(projectPath) ||
            !Guid.TryParse(projectKey, out var guid)) return;
        try
        {
            string key = guid.ToString("N") + "\n" + Path.GetFullPath(projectPath).ToUpperInvariant();
            string name = Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(key))) + ".enabled";
            path = Path.Combine(local, "ShaderRayPreferences", name);
            Wanted = Active();
        }
        catch (Exception) { Temporary = true; }
    }

    private static void Plain(string file)
    {
        if ((File.GetAttributes(file) & FileAttributes.ReparsePoint) != 0) throw new IOException();
    }

    private bool Active()
    {
        if (path == null || !File.Exists(path)) return false;
        Plain(Path.GetDirectoryName(path)!);
        Plain(path);
        using var file = File.OpenRead(path);
        if (file.Length != Marker.Length) throw new InvalidDataException();
        Span<byte> value = stackalloc byte[Marker.Length];
        file.ReadExactly(value);
        return value.SequenceEqual(Encoding.ASCII.GetBytes(Marker)) ? true : throw new InvalidDataException();
    }

    internal void Set(bool wanted)
    {
        Wanted = wanted;
        Temporary = true;
        if (path == null) return;
        try
        {
            if (wanted && !Active())
            {
                string folder = Path.GetDirectoryName(path)!;
                Directory.CreateDirectory(folder);
                Plain(folder);
                using var file = new FileStream(path, FileMode.CreateNew, FileAccess.Write, FileShare.None);
                file.Write(Encoding.ASCII.GetBytes(Marker));
            }
            else if (!wanted && Active()) File.Delete(path);
            Temporary = false;
        }
        catch (Exception) { /* Unavailable preference store. Keep only the session choice. */ }
    }
}
