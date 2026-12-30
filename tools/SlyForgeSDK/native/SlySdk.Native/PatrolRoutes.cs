using System.Globalization;
using System.IO;
using System.Text;
using System.Text.RegularExpressions;

namespace SlySdk.Native;

internal readonly record struct PatrolPoint(int X, int Y)
{
    internal double DistanceTo(PatrolPoint other) => double.Hypot((double)X - other.X, (double)Y - other.Y);
}

internal sealed record PatrolLoop(string Name, PatrolPoint[] Points)
{
    internal double Length => Points.Select((p, i) => p.DistanceTo(Points[(i + 1) % Points.Length])).Sum();
    internal PatrolLoop Move(int index, PatrolPoint point)
    {
        PatrolPoint[] copy = [.. Points];
        copy[index] = point;
        return this with { Points = copy };
    }
}

// Read only the fixed table consumed by mountWithPatrols. Preserve comments,
// line endings and unchanged loops verbatim, including each loop's stable slot.
internal sealed class PatrolRoutes
{
    internal const string SourcePath = "include/patrol_routes.hpp";
    internal const int Limit = 5150, MinPoints = 3, MaxPoints = 32, MaxLoops = 16;
    private const RegexOptions Options = RegexOptions.CultureInvariant | RegexOptions.NonBacktracking;
    private const string Integer = @"([+-]?(?:0|[1-9][0-9]{0,4}))";
    private static readonly Regex Declaration = new(
        @"\A\uFEFF?\s*#\s*pragma[ \t]+once[ \t]*\r?\n(?:\s*//[^\r\n]*\r?\n)*" +
        @"\s*namespace\s+patrol_routes\s*\{\s*struct\s+Point\s*\{\s*int\s+x\s*,\s*y\s*;\s*\}\s*;" +
        @"\s*struct\s+Loop\s*\{\s*unsigned\s+count\s*;\s*Point\s+points\s*\[\s*32\s*\]\s*;\s*\}\s*;" +
        @"\s*inline\s+constexpr\s+Loop\s+loops\s*\[\s*\]\s*=\s*\{", Options);
    private static readonly Regex Title = new(@"\s*//[ \t]*([0-9]{1,2})\.[ \t]*([^\r\n]+)\r?\n\s*", Options);
    private static readonly Regex Begin = new(@"\{\s*([1-9][0-9]?)\s*,\s*\{", Options);
    private static readonly Regex Pair = new(@"\s*\{\s*" + Integer + @"\s*,\s*" + Integer + @"\s*\}\s*,", Options);
    private static readonly Regex Finish = new(@"\s*\}\s*\}\s*,", Options);
    private static readonly Regex End = new(@"\s*\}\s*;\s*\}\s*(?://[ \t]*namespace[ \t]+patrol_routes)?\s*\z", Options);
    private readonly string source;
    private readonly (int Start, int End)[] spans;
    internal PatrolLoop[] Loops { get; }

    private PatrolRoutes(string text, PatrolLoop[] loops, (int, int)[] blocks) =>
        (source, Loops, spans) = (text, loops, blocks);

    internal static string? Error(PatrolPoint[] points, bool nl)
    {
        if (points.Length is < MinPoints or > MaxPoints)
            return nl ? "Gebruik 3 tot 32 punten per route." : "Use 3 to 32 points per route.";
        for (int i = 0; i < points.Length; i++)
        {
            var p = points[i];
            if (p.X is < -Limit or > Limit || p.Y is < -Limit or > Limit)
                return nl ? "X en Y moeten tussen −5150 en 5150 m liggen." : "X and Y must be within ±5150 m.";
            int j = (i + 1) % points.Length;
            if (p.DistanceTo(points[j]) is < 12 or > 15000)
                return nl ? $"Tussen punt {i + 1} en {j + 1} moet minstens 12 m liggen."
                          : $"Leave at least 12 m between points {i + 1} and {j + 1}.";
        }
        return null;
    }

    internal static PatrolRoutes Parse(string text, bool nl)
    {
        List<PatrolLoop> routes = [];
        List<(int, int)> spans = [];
        int offset = 0;
        InvalidDataException Bad() => new(nl
            ? $"Controleer route {routes.Count + 1} in patrol_routes.hpp. Behoud de genummerde naam, het aantal punten en de gehele X- en Y-waarden."
            : $"Check route {routes.Count + 1} in patrol_routes.hpp. Keep its numbered name, point count and integer X and Y coordinates.");
        Match Read(Regex regex)
        {
            Match match = regex.Match(text, offset);
            if (!match.Success || match.Index != offset) throw Bad();
            offset += match.Length;
            return match;
        }
        static int Value(Match match, int n = 1) => int.Parse(match.Groups[n].Value, CultureInfo.InvariantCulture);
        if (text.Length > 65536 || text.Contains("\\\n") || text.Contains("\\\r")) throw Bad();
        Read(Declaration);
        int end = End.Match(text).Index;
        while (offset < end)
        {
            var title = Read(Title);
            string name = title.Groups[2].Value.Trim();
            if (Value(title) != routes.Count || name.Length is 0 or > 120 || name.Any(char.IsControl) ||
                routes.Count >= MaxLoops) throw Bad();
            int start = offset;
            int count = Value(Read(Begin));
            if (count is < MinPoints or > MaxPoints) throw Bad();
            PatrolPoint[] points = new PatrolPoint[count];
            for (int i = 0; i < count; i++)
            {
                var point = Read(Pair);
                points[i] = new(Value(point), Value(point, 2));
            }
            Read(Finish);
            if (Error(points, nl) is { } problem) throw new InvalidDataException(name + " · " + problem);
            routes.Add(new(name, points));
            spans.Add((start, offset));
        }
        if (routes.Count == 0 || offset != end) throw Bad();
        return new(text, [.. routes], [.. spans]);
    }

    internal string Write(PatrolLoop[] edited, bool nl)
    {
        if (edited.Length != Loops.Length) throw new InvalidDataException(SourcePath);
        var output = new StringBuilder();
        string newline = source.Contains("\r\n") ? "\r\n" : "\n";
        int from = 0;
        for (int i = 0; i < edited.Length; i++)
        {
            if (edited[i].Name != Loops[i].Name) throw new InvalidDataException(SourcePath);
            var points = edited[i].Points;
            if (points.SequenceEqual(Loops[i].Points)) continue;
            if (Error(points, nl) is { } problem) throw new InvalidDataException(problem);
            var block = spans[i];
            output.Append(source, from, block.Start - from);
            output.Append(CultureInfo.InvariantCulture, $"{{{points.Length}, {{");
            for (int k = 0; k < points.Length; k++)
            {
                if (k % 5 == 0) output.Append(newline).Append("        ");
                else output.Append(' ');
                output.Append(CultureInfo.InvariantCulture, $"{{{points[k].X},{points[k].Y}}},");
            }
            output.Append(newline).Append("    }},");
            from = block.End;
        }
        string saved = output.Append(source, from, source.Length - from).ToString();
        var check = Parse(saved, nl);
        if (edited.Where((r, i) => !r.Points.SequenceEqual(check.Loops[i].Points)).Any())
            throw new InvalidDataException(nl ? "Controle van de routes mislukt." : "Route verification failed.");
        return saved;
    }
}
