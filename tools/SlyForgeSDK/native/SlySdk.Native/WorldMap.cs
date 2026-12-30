using System.Globalization;
using System.IO;
using System.Text;
using System.Text.RegularExpressions;

namespace SlySdk.Native;

// Stored as an ordinary guest header. Only this fixed data schema is editable.
// Never execute C++ or discard declarations we don't recognise.
internal sealed record MapIsland(string Code, string Name, int X, int Y, int Z, int PortX, int PortY, int Range)
{
    internal MapIsland Move(int dx, int dy)
    {
        dx = Math.Clamp(dx, -WorldMap.Limit - Math.Min(X, PortX), WorldMap.Limit - Math.Max(X, PortX));
        dy = Math.Clamp(dy, -WorldMap.Limit - Math.Min(Y, PortY), WorldMap.Limit - Math.Max(Y, PortY));
        return this with { X = X + dx, Y = Y + dy, PortX = PortX + dx, PortY = PortY + dy };
    }
}

internal static class WorldMap
{
    internal const string SourcePath = "include/worldmap.hpp";
    internal const int Limit = 20000, MaxHeight = 1000, MinRange = 100, MaxRange = 5000;
    private const string Prefix = """
        #pragma once
        // SlyForge World Map 1
        namespace worldmap {
        struct Island { const char* code; const char* name; int x, y, z, portX, portY, range; };
        inline constexpr Island islands[] = {
        """;
    private const RegexOptions Options = RegexOptions.CultureInvariant | RegexOptions.NonBacktracking;
    private static readonly Regex Declaration = new(
        @"\A\s*#\s*pragma[ \t]+once[ \t]*\n\s*//[ \t]*SlyForge[ \t]+World[ \t]+Map[ \t]+1[ \t]*\n" +
        @"\s*namespace\s+worldmap\s*\{\s*struct\s+Island\s*\{\s*" +
        @"const\s+char\s*\*\s*code\s*;\s*const\s+char\s*\*\s*name\s*;\s*" +
        @"int\s+x\s*,\s*y\s*,\s*z\s*,\s*portX\s*,\s*portY\s*,\s*range\s*;\s*\}\s*;\s*" +
        @"inline\s+constexpr\s+Island\s+islands\s*\[\s*\]\s*=\s*\{", Options);
    private static readonly Regex End = new(@"\}\s*;\s*\}\s*\z", Options);
    private static readonly Regex Code = new(@"\A[a-z][a-z0-9_]{0,14}\z", Options);
    private const string Number = @"([+-]?(?:0|[1-9][0-9]{0,4}))\s*";
    private static readonly Regex Row = new(
        """\s*\{\s*"([a-z][a-z0-9_]{0,14})"\s*,\s*"((?:[ !#-\[\]-~]|\\["\\]){1,28})"\s*""" +
        string.Concat(Enumerable.Repeat(@",\s*" + Number, 6)) + @"\}\s*,", Options);

    internal static bool ValidName(string name) =>
        name.Length is > 0 and <= 28 && !string.IsNullOrWhiteSpace(name) && name.All(c => c >= ' ' && c <= '~');

    internal static bool Valid(MapIsland i) =>
        Code.IsMatch(i.Code) && ValidName(i.Name) && i.X is >= -Limit and <= Limit && i.Y is >= -Limit and <= Limit &&
        i.Z is >= -MaxHeight and <= MaxHeight && i.PortX is >= -Limit and <= Limit &&
        i.PortY is >= -Limit and <= Limit && i.Range is >= MinRange and <= MaxRange;

    internal static MapIsland[] Parse(string header, bool nl)
    {
        string text = header.TrimStart('\uFEFF').ReplaceLineEndings("\n");
        var first = Declaration.Match(text);
        var end = End.Match(text);
        if (!first.Success || !end.Success || first.Length >= end.Index)
            throw new InvalidDataException(nl
                ? "Open include/worldmap.hpp en controleer de declaraties voor SlyForge World Map 1. Andere C++-code hoort in een apart bestand."
                : "Check the SlyForge World Map 1 declarations in include/worldmap.hpp. Keep other C++ code in a separate file.");
        List<MapIsland> islands = [];
        for (int offset = first.Length; offset < end.Index;)
        {
            if (string.IsNullOrWhiteSpace(text[offset..end.Index])) break;
            var row = Row.Match(text, offset);
            if (!row.Success || row.Index != offset || row.Index + row.Length > end.Index)
                throw new InvalidDataException(nl
                    ? $"Controleer eiland {islands.Count + 1} in worldmap.hpp. Gebruik een geldige code, een ASCII-naam, zes gehele meters en een afsluitende komma."
                    : $"Check island {islands.Count + 1} in worldmap.hpp. Use a valid code, an ASCII name, six integer metre values and a trailing comma.");
            int Value(int n) => int.Parse(row.Groups[n].Value, CultureInfo.InvariantCulture);
            islands.Add(new MapIsland(row.Groups[1].Value, Regex.Unescape(row.Groups[2].Value),
                Value(3), Value(4), Value(5), Value(6), Value(7), Value(8)));
            offset += row.Length;
            if (islands.Count > 8) break;
        }
        Validate(islands, nl);
        return [.. islands];
    }

    private static void Validate(IReadOnlyList<MapIsland> islands, bool nl)
    {
        if (islands.Count is < 1 or > 8)
            throw new InvalidDataException(nl ? "Gebruik 1 tot 8 eilanden." : "Use 1 to 8 islands.");
        HashSet<string> seen = new(StringComparer.Ordinal);
        foreach (var i in islands)
        {
            if (!seen.Add(i.Code))
                throw new InvalidDataException(nl ? $"Dubbele wereldcode {i.Code}." : $"Duplicate world code {i.Code}.");
            if (!Valid(i))
                throw new InvalidDataException(nl
                    ? $"Controleer {i.Code}. X en Y liggen tussen −20000 en 20000 m, Z tussen −1000 en 1000 m en de activeringsafstand tussen 100 en 5000 m."
                    : $"Check {i.Code}. X and Y must be within ±20000 m, Z within ±1000 m and activation distance between 100 and 5000 m.");
        }
    }

    internal static string Write(IReadOnlyList<MapIsland> islands, bool nl)
    {
        Validate(islands, nl);
        var text = new StringBuilder(Prefix.ReplaceLineEndings("\n")).Append('\n');
        foreach (var i in islands)
        {
            string name = i.Name.Replace("\\", "\\\\").Replace("\"", "\\\"");
            text.Append(CultureInfo.InvariantCulture, $"    {{\"{i.Code}\", \"{name}\", {i.X}, {i.Y}, {i.Z}, {i.PortX}, {i.PortY}, {i.Range}}},\n");
        }
        return text.Append("};\n}\n").ToString();
    }
}
