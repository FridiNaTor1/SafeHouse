using System.Text;
using System.Text.RegularExpressions;

namespace SlySdk.Native;

internal static class SafeHouseLuaLibraries
{
    internal const string SourceDirectory = "scripts/lib/";
    internal const int SourceLimit = 64 * 1024;
    private static readonly Regex ModuleId = new(@"\A[a-z][a-z0-9_]{0,62}\z", RegexOptions.CultureInvariant);
    private static readonly Regex DeviceName = new(@"\A(?:con|prn|aux|nul|com[1-9]|lpt[1-9])\z", RegexOptions.CultureInvariant);

    internal sealed record Module(string Id, string Path, string Source);
    internal sealed record Program(string Source, SourceMap Map);
    internal sealed record SourceLocation(string Path, int Line, string Source);
    internal sealed record SourceRange(string Path, int Start, int Count, string Source);
    internal sealed class SourceMap(IReadOnlyList<SourceRange> ranges)
    {
        internal bool HasLibraries => ranges.Count > 1;

        internal SourceLocation? Find(int line)
        {
            foreach (var range in ranges)
                if (line >= range.Start && line - range.Start < range.Count)
                    return new SourceLocation(range.Path, line - range.Start + 1, range.Source);
            return null;
        }
    }

    internal static bool IsSource(string path) => path.StartsWith(SourceDirectory, StringComparison.OrdinalIgnoreCase)
        && path.EndsWith(".lua", StringComparison.OrdinalIgnoreCase);

    internal static string IdFromPath(string path)
    {
        if (!IsSource(path)) throw new ArgumentException("Expected a Lua library source path.", nameof(path));
        var id = path[SourceDirectory.Length..^4];
        if (!ModuleId.IsMatch(id) || DeviceName.IsMatch(id))
            throw new ArgumentException($"Unsupported Lua module name in '{path}'. Use lower-case letters, digits and underscores.", nameof(path));
        return id;
    }

    internal static string IdFromFileStem(string name)
    {
        var id = Regex.Replace(name.ToLowerInvariant(), @"[^a-z0-9_]+", "_", RegexOptions.CultureInvariant).Trim('_');
        if (id.Length == 0) return "library";
        if (char.IsAsciiDigit(id[0]) || DeviceName.IsMatch(id)) id = "library_" + id;
        return id.Length <= 63 ? id : id[..63];
    }

    internal static string PathFor(string id) => SourceDirectory + id + ".lua";

    internal static Program Bundle(string runtime, IReadOnlyList<Module> libraries)
    {
        var ranges = new List<SourceRange>();
        var runtimeLines = LineCount(runtime);
        ranges.Add(new SourceRange(SafeHouseLuaMods.ProjectSource, 1, runtimeLines, runtime));
        if (libraries.Count == 0) return new Program(runtime, new SourceMap(ranges));

        // The wrapper starts on line one so Runtime.lua keeps its authored line numbers.
        var output = new StringBuilder("return (function(require, ...) ");
        AppendSource(runtime);
        output.Append("end)((function()\nlocal factories = {\n");
        var line = runtimeLines + 3;
        foreach (var library in libraries)
        {
            var count = LineCount(library.Source);
            ranges.Add(new SourceRange(library.Path, line, count, library.Source));
            output.Append("[\"").Append(library.Id).Append("\"] = function(require, ...) ");
            AppendSource(library.Source);
            output.Append("end,\n");
            line += count + 1;
        }
        output.Append(RegistryLoader);
        return new Program(output.ToString(), new SourceMap(ranges));

        void AppendSource(string source)
        {
            output.Append(source);
            // End an authored trailing comment without merging the newline with a final CR.
            output.Append(source.EndsWith('\r') ? '\r' : '\n');
        }
    }

    private static int LineCount(string source)
    {
        int lines = 1;
        for (int index = 0; index < source.Length; index++)
        {
            if (source[index] is not ('\r' or '\n')) continue;
            lines++;
            if (index + 1 < source.Length && source[index + 1] is ('\r' or '\n') && source[index] != source[index + 1])
                index++;
        }
        return lines;
    }

    private const string RegistryLoader = """
        }
        local loading, loaded = {}, {}
        local check, fail = type, error
        local function require_project_library(name)
            if check(name) ~= "string" then fail("Expected a project Lua library name", 2) end
            if loading[name] then fail("Circular project library: " .. name, 2) end
            if loaded[name] ~= nil then return loaded[name] end
            local factory = factories[name]
            if not factory then fail("Project Lua library is missing: " .. name, 2) end
            loading[name] = true
            local result = factory(require_project_library, name)
            loading[name] = nil
            if result == nil then result = true end
            loaded[name] = result
            return result
        end
        return require_project_library
        end)())

        """;
}
