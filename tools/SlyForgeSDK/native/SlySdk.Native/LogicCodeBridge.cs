using System.Globalization;
using System.IO;
using System.Text;
using System.Text.RegularExpressions;
using K = SlySdk.Native.LogicKind;

namespace SlySdk.Native;

// This bridge never compiles or interprets editor input. The production emitter
// is the sole authority on what a graph means and what may replace its source.
internal static class LogicCodeBridge
{
    internal static string Generate(LogicDocument doc) => Generate(doc, false);
    internal static string Generate(LogicDocument doc, bool nl) =>
        LogicSource.Project(doc, nl).ReadText(GuestWorkspace.CppMain);

    internal static (int Start, int Length) Span(LogicDocument doc, string nodeId) =>
        Span(doc, nodeId, Generate(doc));

    // Reuse the editor's unmodified source when available. Offsets are UTF-16,
    // just like AvalonEdit. Never jump to the earlier log/confirmation case.
    internal static (int Start, int Length) Span(LogicDocument doc, string nodeId, string generated)
    {
        int index = doc.Nodes.FindIndex(n => n.Id == nodeId);
        if (index < 0 || generated.Length == 0) return default;
        var node = doc.Nodes[index];
        int number = index + 1;
        int Find(string key) => generated.IndexOf(key, StringComparison.Ordinal);
        (int Start,int Length) Lines(int first, int last = -1)
        {
            if (first < 0) return default;
            int start = generated.LastIndexOf('\n', first) + 1;
            int end = generated.IndexOf('\n', Math.Max(first, last));
            return (start, (end < 0 ? generated.Length : end) - start);
        }

        if (node.Kind == K.Object)
        {
            int target = doc.Objects.FindIndex(o => o.Id == node.Target);
            int pos = Find("constexpr ObjectSpec models[] = {");
            if (pos < 0 || target < 0) return default;
            for (int i = 0; i <= target; ++i)
            {
                pos = generated.IndexOf('\n', pos) + 1;
                if (pos == 0 || pos == generated.Length) return default;
            }
            return Lines(pos);
        }
        if (LogicGraph.IsEvent(node.Kind))
        {
            int queue = Find($"s.queue[{number}] = ");
            if (queue < 0) return default;
            if (node.Kind is K.EnterRadius or K.LeaveRadius)
                return Lines(Find($"const bool near{number} = "), Find($"s.inside[{number}] = near{number};"));
            if (node.Kind == K.OnSignal)
            {
                int declaration = Find($"void trigger_{node.Text}() {{");
                int end = generated.IndexOf("\n}", queue, StringComparison.Ordinal);
                return Lines(declaration, end < 0 ? queue : end + 1);
            }
            if (node.Kind is K.OnTrue or K.OnFalse or K.OnChange)
                return Lines(queue, Find($"s.inside[{number}] = "));
            if (node.Kind == K.NumberChanged)
                return Lines(queue, Find($"s.previous[{number}] = "));
            if (node.Kind == K.Every)
            {
                int end = generated.IndexOf("\n    }", queue, StringComparison.Ordinal);
                return Lines(Find($"s.timers[{number}] += "), end < 0 ? queue : end + 1);
            }
            return Lines(queue);
        }
        int expression = Find($"const float v{number} = ");
        if (expression < 0) expression = Find($"const bool v{number} = ");
        if (expression >= 0) return Lines(expression);
        // Earlier projects evaluated IsNear directly inside the branch.
        if (node.Kind == K.IsNear)
        {
            var branch = doc.Wires.FirstOrDefault(w => w.From == nodeId && w.Input == "condition")?.To;
            number = doc.Nodes.FindIndex(n => n.Id == branch && n.Kind == K.Branch) + 1;
            if (number == 0) return default;
        }
        string label = $"\n    case {number}: ";
        int action = generated.LastIndexOf(label, StringComparison.Ordinal);
        if (action < 0) return default;
        int stop = generated.AsSpan(action + label.Length).StartsWith("{\n", StringComparison.Ordinal)
            ? generated.IndexOf("\n    }", action + label.Length, StringComparison.Ordinal) : -1;
        return Lines(action + 1, stop < 0 ? action + 1 : stop + 1);
    }

    internal static bool TryConvert(LogicDocument doc, string edited, out LogicDocument result, out string error) =>
        TryConvert(doc, edited, out result, out error, false);

    internal static bool TryConvert(LogicDocument doc, string edited, out LogicDocument result, out string error, bool nl)
    {
        result = doc;
        error = "";
        try
        {
            var original = Generate(doc, nl);
            if (edited is null || edited.Length == 0 || edited.Length > original.Length + 1024 * LogicDocument.MaxNodes)
                throw InvalidEdit(nl);
            var candidate = doc.Clone();
            if (!string.Equals(edited, original, StringComparison.Ordinal))
            {
                // Borrow the already validated, read-only model bytes while generating
                // the probes. The returned document still owns a deep copy of each GLB.
                var privateAssets = candidate.Assets;
                candidate.Assets = doc.Assets;
                try
                {
                    var (marked, slots) = Probe(doc, candidate, original, nl);
                    string canonical = Apply(candidate, original, marked, slots, edited, nl);
                    if (!string.Equals(Generate(candidate, nl), canonical, StringComparison.Ordinal))
                        throw InvalidEdit(nl);
                }
                finally { candidate.Assets = privateAssets; }
            }
            result = candidate;
            return true;
        }
        catch (Exception issue) when (issue is InvalidDataException or IOException or InvalidOperationException or
            ArgumentException or FormatException or OverflowException or KeyNotFoundException or
            System.Text.Json.JsonException or NotSupportedException)
        {
            error = issue.Message;
            return false;
        }
    }

    private static InvalidDataException InvalidEdit(bool nl) => new(nl
        ? "De code komt niet meer exact overeen met het schema. Bewerk alleen bestaande waarden. Behoud de spaties, regels en f achter getallen. Laat andere C++ in een aparte kopie staan."
        : "The code no longer matches the graph exactly. Edit existing values only. Keep spacing, line breaks and the f after numbers. Save other C++ in a separate copy.");

    private readonly record struct Slot(int Node, string Port);
    private static readonly Regex Markers = new(
        """\b[0-9]+\.[0-9]+f\b|"(?:\\x[0-9A-F]{2})+"|\btrigger_[a-z][a-z0-9_]*\b|^    const bool (?:v|near)(?<id>[0-9]+) = (?:(?<flag>true|false);|(?<area>insideStart|inside)\()""",
        RegexOptions.Multiline | RegexOptions.CultureInvariant | RegexOptions.NonBacktracking);

    // Mark all local inputs in one pass. Distinct in-range values reveal the
    // actual emitted positions even if many fields have the same default or a
    // parameter appears several times. No guessing from neighbouring numbers.
    private static (string Source, Dictionary<string,Slot> Slots) Probe(
        LogicDocument original, LogicDocument copy, string source, bool nl)
    {
        var occupied = Markers.Matches(source).Select(m => m.Value).ToHashSet(StringComparer.Ordinal);
        var slots = new Dictionary<string,Slot>(StringComparer.Ordinal);
        var wired = copy.Wires.Select(w => (w.To, w.Input)).ToHashSet();
        int serial = 0;
        // A signal's declaration and all of its senders must change together.
        // Mark a whole name group, never one sender at a time.
        foreach (var group in copy.Nodes.Where(n => LogicGraph.IsSignal(n.Kind)).GroupBy(n => n.Text))
        {
            string name;
            do { name = "sf" + (++serial).ToString(CultureInfo.InvariantCulture); }
            while (!occupied.Add("trigger_" + name));
            slots.Add("trigger_" + name, new(copy.Nodes.IndexOf(group.First()), "signal"));
            foreach (var node in group) node.Text = name;
        }
        for (int i = 0; i < copy.Nodes.Count; ++i)
        {
            var n = copy.Nodes[i];
            if (n.Kind == K.Message)
            {
                string key;
                do
                {
                    n.Text = "SF" + (++serial).ToString(CultureInfo.InvariantCulture);
                    key = Literal(n.Text);
                } while (!occupied.Add(key));
                slots.Add(key, new(i, "text"));
            }
            if (n.Kind == K.Number) Mark("value");
            foreach (var port in LogicGraph.Inputs(n.Kind))
                if (port.Type == LogicType.Number && !wired.Contains((n.Id, port.Name))) Mark(port.Name);

            void Mark(string input)
            {
                // In the legacy emitter instantaneous movement has no duration
                // literal. Giving it a duration would generate a different program.
                if (input == "duration" && n.Duration == 0 &&
                    source.Contains($"\n    case {i+1}: return changePose(", StringComparison.Ordinal)) return;
                var (min, max, _) = LogicGraph.Limits(n.Kind, input);
                float marker;
                string key;
                do
                {
                    marker = (float)Math.Max(0, Math.Ceiling(min)) + .125f + ++serial / 65536f;
                    if (marker > max) return;
                    key = marker.ToString("R", CultureInfo.InvariantCulture) + "f";
                } while (!occupied.Add(key));
                LogicGraph.SetNumber(n, input, marker);
                slots.Add(key, new(i, input));
            }
        }
        var marked = Generate(copy, nl);
        for (int i = 0; i < copy.Nodes.Count; ++i)
            if (LogicGraph.IsSignal(copy.Nodes[i].Kind)) copy.Nodes[i].Text = original.Nodes[i].Text;
        foreach (var slot in slots.Values)
        {
            var n = copy.Nodes[slot.Node];
            var before = original.Nodes[slot.Node];
            if (slot.Port is "text" or "signal") n.Text = before.Text;
            else LogicGraph.SetNumber(n, slot.Port, LogicGraph.Number(before, slot.Port));
        }
        return (marked, slots);
    }

    private static string Apply(LogicDocument candidate, string original, string marked,
        Dictionary<string,Slot> slots, string edited, bool nl)
    {
        int mark = 0, old = 0, pos = 0;
        var normalized = new StringBuilder(edited.Length);
        var seen = new Dictionary<Slot,string>();
        var signals = candidate.Nodes.Where(n => LogicGraph.IsSignal(n.Kind)).ToLookup(n => n.Text);
        // Only scan trusted output from the generator. Match every unchanged
        // interval literally against both the original and the editor contents.
        foreach (Match match in Markers.Matches(marked))
        {
            Group token = match;
            Slot slot;
            if (match.Groups["id"].Success)
            {
                int index = int.Parse(match.Groups["id"].Value, CultureInfo.InvariantCulture) - 1;
                if ((uint)index >= candidate.Nodes.Count) throw InvalidEdit(nl);
                var kind = candidate.Nodes[index].Kind;
                if (match.Groups["flag"].Success && kind is K.True or K.False)
                {
                    slot = new(index, "flag");
                    token = match.Groups["flag"];
                }
                else if (match.Groups["area"].Success && kind is K.EnterRadius or K.LeaveRadius or K.IsNear)
                {
                    slot = new(index, "area");
                    token = match.Groups["area"];
                }
                else continue;
            }
            else if (!slots.TryGetValue(match.Value, out slot)) continue;

            CopyUntil(token.Index);
            mark = token.Index + token.Length;
            var node = candidate.Nodes[slot.Node];
            var before = Read(original, ref old, slot.Port, nl);
            var after = Read(edited, ref pos, slot.Port, nl);
            if (seen.TryGetValue(slot, out var previous) && previous != after)
                throw new InvalidDataException(nl
                    ? $"Knoop {slot.Node+1} gebruikt deze waarde meermaals. Wijzig alle vermeldingen op dezelfde manier."
                    : $"Node {slot.Node+1} uses this value more than once. Change all occurrences consistently.");
            seen[slot] = after;

            // Preserve untouched doubles, including extra precision that cannot
            // be represented in the emitted single-precision literal.
            if (after != before)
            {
                switch (slot.Port)
                {
                    case "text": node.Text = after; break;
                    case "signal":
                        foreach (var part in signals[before]) part.Text = after;
                        break;
                    case "flag": node.Kind = after == "true" ? K.True : K.False; break;
                    case "area": node.FixedArea = after == "insideStart"; break;
                    default:
                        if (!double.TryParse(after.AsSpan(0, after.Length - 1), NumberStyles.Float,
                            CultureInfo.InvariantCulture, out double value) || !double.IsFinite(value)) throw InvalidEdit(nl);
                        // Optional zero fields are omitted from project JSON. A
                        // negative zero there would silently lose its sign on reopen.
                        if (value == 0 && double.IsNegative(value) && (slot.Port is "b" or "c" or "duration"))
                            throw new InvalidDataException(nl
                                ? "Gebruik 0.0f. Bij heropenen zou het minteken van −0.0f verloren gaan."
                                : "Use 0.0f. The minus sign of −0.0f would be lost on reopen.");
                        LogicGraph.SetNumber(node, slot.Port, value);
                        break;
                }
            }
            normalized.Append(slot.Port switch
            {
                "text" => Literal(after),
                "signal" => "trigger_" + after,
                _ => after
            });
        }
        CopyUntil(marked.Length);
        if (old != original.Length || pos != edited.Length) throw InvalidEdit(nl);
        return normalized.ToString();

        void CopyUntil(int offset)
        {
            var fixedText = marked.AsSpan(mark, offset - mark);
            if (!original.AsSpan(old).StartsWith(fixedText, StringComparison.Ordinal) ||
                !edited.AsSpan(pos).StartsWith(fixedText, StringComparison.Ordinal)) throw InvalidEdit(nl);
            normalized.Append(fixedText);
            old += fixedText.Length;
            pos += fixedText.Length;
        }
    }

    private static string Read(string code, ref int pos, string port, bool nl)
    {
        var remaining = code.AsSpan(pos);
        if (port == "text") return Message(code, ref pos, nl);
        if (port == "signal")
        {
            const string prefix = "trigger_";
            int open = remaining[..Math.Min(remaining.Length, prefix.Length + 25)].IndexOf('(');
            if (open <= prefix.Length || !remaining.StartsWith(prefix, StringComparison.Ordinal)) throw InvalidEdit(nl);
            var name = remaining[prefix.Length..open].ToString();
            if (!LogicGraph.ValidSignal(name)) throw InvalidEdit(nl);
            pos += open;
            return name;
        }
        if (port is "flag" or "area")
        {
            string first = port == "flag" ? "true" : "insideStart";
            string second = port == "flag" ? "false" : "inside";
            string value = remaining.StartsWith(first, StringComparison.Ordinal) ? first :
                remaining.StartsWith(second, StringComparison.Ordinal) ? second : throw InvalidEdit(nl);
            pos += value.Length;
            return value;
        }
        int end = remaining[..Math.Min(remaining.Length, 32)].IndexOf('f');
        if (end < 1) throw InvalidEdit(nl);
        pos += end + 1;
        return remaining[..(end+1)].ToString();
    }

    private static string Literal(string text)
    {
        var result = new StringBuilder(2 + 4 * text.Length).Append('"');
        foreach (char c in text) result.Append("\\x").Append(((int)c).ToString("X2", CultureInfo.InvariantCulture));
        return result.Append('"').ToString();
    }

    private static string Message(string code, ref int pos, bool nl)
    {
        // Accept ordinary printable text or exact byte escapes. In C++ \x41B is
        // one longer escape, so it must never be treated as the two bytes A,B.
        InvalidDataException Invalid() => new(nl
            ? "Zet een bericht van 1–48 afdrukbare ASCII-tekens tussen dubbele aanhalingstekens. Gebruik voor codes telkens \\xHH."
            : "Enclose 1–48 printable ASCII characters in double quotes. Use exactly two hex digits per \\xHH escape.");
        if (pos >= code.Length || code[pos++] != '"') throw Invalid();
        var result = new StringBuilder();
        while (pos < code.Length)
        {
            char c = code[pos++];
            if (c == '"') return result.Length != 0 ? result.ToString() : throw Invalid();
            if (c == '\\')
            {
                if (pos >= code.Length) throw Invalid();
                c = code[pos++];
                if (c == 'x')
                {
                    if (pos + 2 > code.Length ||
                        !byte.TryParse(code.AsSpan(pos, 2), NumberStyles.AllowHexSpecifier, CultureInfo.InvariantCulture, out byte value))
                        throw Invalid();
                    pos += 2;
                    if (pos < code.Length && char.IsAsciiHexDigit(code[pos])) throw Invalid();
                    c = (char)value;
                }
                else if (c is not ('\\' or '"' or '\'' or '?')) throw Invalid();
            }
            if (c is < ' ' or > '~' || result.Length == LogicDocument.MaxMessage) throw Invalid();
            result.Append(c);
        }
        throw Invalid();
    }
}
