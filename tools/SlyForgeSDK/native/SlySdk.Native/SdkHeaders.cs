using System.IO;
using System.Text;
using System.Text.RegularExpressions;

namespace SlySdk.Native;

// Virtual documents are deliberately outside src/ and include/. Only paths in the
// installed SDK's embedded list may open, including when clangd returns a file URI.
internal static class SdkHeaders
{
    internal const string Prefix = "SDK Headers/";
    private static readonly Dictionary<string, string> Headers = GuestToolchain.Fingerprints()
        .Where(e => e.Name.StartsWith("include/sly/", StringComparison.Ordinal) && e.Name.EndsWith(".h", StringComparison.Ordinal))
        .ToDictionary(e => Prefix + e.Name["include/".Length..], e => e.Hash, StringComparer.Ordinal);
    internal static IEnumerable<string> All => Headers.Keys;
    internal static bool Is(string? name) => name?.StartsWith(Prefix, StringComparison.Ordinal) == true && Headers.ContainsKey(name);
    internal static string Read(string name)
    {
        if (!Headers.TryGetValue(name, out var digest)) throw new InvalidDataException("Unknown SDK header.");
        var file = Path.Combine(GuestWorkspace.Kit, "include", name[Prefix.Length..]);
        var bytes = File.ReadAllBytes(file);
        if (GuestWorkspace.Hash(bytes) != digest) throw new InvalidDataException($"SDK header changed. Repair the SDK to restore {name}.");
        return new UTF8Encoding(false, true).GetString(bytes).TrimStart('\uFEFF');
    }

    internal static string? ForFile(string file)
    {
        var relative = Path.GetRelativePath(Path.Combine(GuestWorkspace.Kit, "include"), file).Replace('\\', '/');
        return Headers.Keys.FirstOrDefault(name => name.AsSpan(Prefix.Length).Equals(relative, StringComparison.OrdinalIgnoreCase));
    }

    internal static string? Include(string line, string current, IEnumerable<string> project)
    {
        var match = Regex.Match(line, """^\s*#\s*include\s*(?:<(?<file>[^>]+)>|"(?<file>[^"]+)")""", RegexOptions.CultureInvariant);
        if (!match.Success) return null;
        var path = match.Groups["file"].Value;
        if (path.Length > 256 || path.Contains('\\') || path.Split('/').Any(s => s is "" or "." or "..")) return null;
        if (match.Value.EndsWith('"') && current.LastIndexOf('/') is var i && i > 0)
        {
            string sibling = current[..(i + 1)] + path;
            if (Is(sibling) || project.Contains(sibling, StringComparer.Ordinal)) return sibling;
        }
        if (Is(Prefix + path)) return Prefix + path;
        return project.FirstOrDefault(file => file == "include/" + path);
    }
}
