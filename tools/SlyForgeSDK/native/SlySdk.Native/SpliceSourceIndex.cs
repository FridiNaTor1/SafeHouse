using System.Globalization;
using System.Text.RegularExpressions;

namespace SlySdk.Native;

internal sealed class SpliceSourceIndex
{
    // This is the token syntax of Sly3-Release/worldparts.cpp. Quoted data can contain symbol IDs.
    private static readonly Regex Token = new(
        """;[^\n]*|"(?:\\[\s\S]|[^"\\])*"?|\(|\)|[^ \t\r\n\v\f();"]+""", RegexOptions.CultureInvariant | RegexOptions.NonBacktracking);
    internal sealed record Entry(int Module, uint? Symbol, int Offset);

    internal List<Entry> Entries { get; } = [];
    internal List<(int Oid, int Offset)> ObjectLookups { get; } = [];
    private readonly Dictionary<(int Module, uint Symbol), List<int>> occurrences = [];

    internal IEnumerable<int> Locations(Entry entry) => entry.Symbol is { } id
        ? occurrences[(entry.Module, id)].Where(offset => offset != entry.Offset)
        : Entries.Where(item => item.Module == entry.Module && item.Symbol is not null).Select(item => item.Offset);

    internal static SpliceSourceIndex Read(string source)
    {
        var index = new SpliceSourceIndex();
        var forms = new List<Form>();
        var module = -1;
        var debugPrefix = false;
        foreach (var token in Token.EnumerateMatches(source))
        {
            var word = source.AsSpan(token.Index, token.Length);
            if (word[0] == ';') continue;
            if (word.SequenceEqual("@"))
            {
                debugPrefix = true;
                continue;
            }
            if (word[0] == '(')
            {
                var quoted = false;
                if (forms.Count > 0 && !debugPrefix)
                {
                    var parent = forms[^1];
                    quoted = parent.Quoted || parent.Kind == FormKind.Quote;
                    parent.Cells++;
                    forms[^1] = parent;
                }
                forms.Add(new Form(token.Index, quoted, debugPrefix));
                debugPrefix = false;
                if (forms.Count > 4001) break; // The native reader limits nesting to 4,000.
                continue;
            }
            debugPrefix = false;
            if (forms.Count == 0) continue;
            if (word[0] == ')')
            {
                forms.RemoveAt(forms.Count - 1);
                if (forms.Count == 0) module = -1;
                continue;
            }

            var form = forms[^1];
            if (form.DebugPrefix) continue;
            form.Cells++;
            if (form.Cells == 1) form.Kind = word switch
            {
                "module" => FormKind.Module,
                "define" => FormKind.Define,
                "<find-object>" => FormKind.FindObject,
                "quote" => FormKind.Quote,
                _ => FormKind.Other
            };
            else if (forms.Count == 1 && form.Kind == FormKind.Module && form.Cells == 2
                && int.TryParse(word, NumberStyles.None, CultureInfo.InvariantCulture, out var moduleNumber))
            {
                module = moduleNumber;
                index.Entries.Add(new Entry(module, null, form.Offset));
            }
            forms[^1] = form;

            if (module >= 0 && form is { Cells: 2, Kind: FormKind.FindObject, Quoted: false } &&
                int.TryParse(word, NumberStyles.None, CultureInfo.InvariantCulture, out var oid) && oid > 0)
                index.ObjectLookups.Add((oid, token.Index));

            if (module < 0 || !word.StartsWith("sym", StringComparison.Ordinal)
                || !uint.TryParse(word[3..], NumberStyles.None, CultureInfo.InvariantCulture, out var symbol)) continue;
            var key = (module, symbol);
            if (!index.occurrences.TryGetValue(key, out var positions)) index.occurrences[key] = positions = [];
            positions.Add(token.Index);
            if (form is { Cells: 2, Kind: FormKind.Define, Quoted: false })
                index.Entries.Add(new Entry(module, symbol, token.Index));
        }
        return index;
    }

    private enum FormKind { Other, Module, Define, Quote, FindObject }

    private struct Form(int offset, bool quoted, bool debugPrefix)
    {
        public readonly int Offset = offset;
        public readonly bool Quoted = quoted;
        public readonly bool DebugPrefix = debugPrefix;
        public FormKind Kind;
        public int Cells;
    }
}
