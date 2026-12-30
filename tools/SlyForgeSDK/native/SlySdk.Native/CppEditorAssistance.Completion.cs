using System.Text.RegularExpressions;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using ICSharpCode.AvalonEdit.CodeCompletion;
using ICSharpCode.AvalonEdit.Document;
using ICSharpCode.AvalonEdit.Editing;

namespace SlySdk.Native;

internal sealed partial class CppEditorAssistance
{
    private sealed record InlineCompletion(string Text, string Source, string Details, Action<ISegment> Apply) : ICompletionData
    {
        public ImageSource? Image => null;
        public object Content
        {
            get
            {
                var row = new StackPanel { MaxWidth = 370, Margin = new Thickness(0, 2, 0, 3) };
                row.Children.Add(new TextBlock { Text = Text, FontWeight = FontWeights.SemiBold, TextWrapping = TextWrapping.Wrap });
                var source = new TextBlock { Text = Source, FontSize = 11, TextWrapping = TextWrapping.Wrap };
                source.SetResourceReference(TextBlock.ForegroundProperty, "AccentHover");
                row.Children.Add(source);
                return row;
            }
        }
        public object Description => new TextBlock { Text = Details, TextWrapping = TextWrapping.Wrap, MaxWidth = 400 };
        public double Priority => -1;
        public void Complete(TextArea textArea, ISegment completionSegment, EventArgs insertionRequestEventArgs) =>
            Apply(completionSegment);
    }

    private const string InputMarker = "%{input:";
    private static readonly string[] InputButtons =
    [
        "Select", "L3", "R3", "Start", "Up", "Right", "Down", "Left", "L2", "R2", "L1", "R1",
        "Triangle", "Circle", "Cross", "Square"
    ];

    // The bracket index also hides comments and character literals. Require
    // an open double-quoted string at the caret before offering any HUD token.
    private bool InHudString(int caret)
    {
        if (editor.IsReadOnly || caret == 0 || Index.InCode(caret) || Index.InCode(caret - 1)) return false;
        var doc = editor.Document;
        var line = doc.GetLineByOffset(caret);
        if (doc.GetText(line).TrimStart().StartsWith('#')) return false;
        int start = caret;
        while (start > line.Offset && !Index.InCode(start - 1)) start--;
        return Regex.IsMatch(doc.GetText(start, caret - start),
            """\A(?:u8|u|U|L)?"(?:\\.|[^"\\\r\n])*\z""", RegexOptions.NonBacktracking);
    }

    private void ShowInputTokens(int caret, bool manual)
    {
        var doc = editor.Document;
        int session = projectGeneration();
        string? path = currentPath();
        int from = Math.Max(0, caret - 32);
        var match = Regex.Match(doc.GetText(from, caret - from), @"%\{input:(\w*)\z");
        if (!manual && !match.Success) return;
        int start = match.Success ? from + match.Index : caret;
        string prefix = match.Groups[1].Value;
        int nameStart = caret - prefix.Length;
        if (!match.Success)
        {
            // Ctrl+Space can also finish a partially typed marker, e.g. "%{in".
            for (int n = Math.Min(InputMarker.Length - 1, caret); n >= 2; n--)
                if (doc.GetText(caret - n, n) == InputMarker[..n]) { start = caret - n; break; }
        }
        string before = doc.GetText(start, caret - start);
        var items = new List<ICompletionData>();
        foreach (var button in InputButtons)
        {
            string token = InputMarker + button + "}";
            items.Add(new InlineCompletion(button, token,
                T("Toont de actuele knop in de HUD. Tab of Enter voegt de code in.",
                  "Shows the current button in the HUD. Tab or Enter inserts the token."), segment =>
            {
                if (editor.Document != doc || currentPath() != path || projectGeneration() != session ||
                    segment.Offset != nameStart || segment.EndOffset > doc.TextLength || segment.EndOffset < caret ||
                    doc.GetText(start, before.Length) != before || !InHudString(segment.EndOffset)) return;
                int end = segment.EndOffset;
                if (match.Success)
                {
                    int tail = end;
                    while (tail < doc.TextLength && Identifier(doc.GetCharAt(tail))) tail++;
                    if (tail < doc.TextLength && doc.GetCharAt(tail) == '}') end = tail + 1;
                }
                ApplyCorrection(new Fix(button, start, end - start, token));
            }));
        }
        OpenCompletion(items, nameStart, caret, prefix, true);
    }

    private void AddHeaderCompletions(List<ICompletionData> choices, int start, string prefix)
    {
        var document = editor.Document;
        if (start > 0 && document.GetCharAt(start - 1) is '.' or '>' ||
            ReferenceAt(start) is not { } reference || reference.Start > start) return;
        string scope = document.GetText(reference.Start, start - reference.Start);
        if (scope.Length == 0 && prefix.Length < 2 || scope.Length > 0 && !scope.EndsWith("::", StringComparison.Ordinal)) return;
        var context = HeaderOptions();
        if (context == null || context.InsertAt > start) return;
        int session = projectGeneration();
        string? path = currentPath();

        var options = context.Symbols.Where(s => s.Name.StartsWith(scope, StringComparison.Ordinal))
            .Select(s => (Symbol: s, Value: s.Name[scope.Length..]))
            .Where(item => item.Value.StartsWith(prefix, StringComparison.OrdinalIgnoreCase) || scope.Length == 0 &&
                item.Value[(item.Value.LastIndexOf(':') + 1)..].StartsWith(prefix, StringComparison.OrdinalIgnoreCase))
            .OrderBy(item => item.Value.Length).ThenBy(item => item.Value, StringComparer.Ordinal).Take(256);
        foreach (var (symbol, value) in options)
        {
            bool add = !context.Visible.Contains(symbol.Header);
            if (!add && choices.Any(row => row.Text == value)) continue;
            // Keep overloads and member completions from clangd intact. If it
            // indexed a missing global, the local version also adds its include.
            if (add && (scope.Length != 0 || value.StartsWith("sly_", StringComparison.OrdinalIgnoreCase)))
                choices.RemoveAll(row => row is Suggestion && row.Text == value);
            string source = add ? "+ " + symbol.Include : symbol.Header;
            string detail = symbol.Signature + "\n" + source + "\n" +
                T("Tab of Enter om toe te voegen. Ctrl+Z maakt dit ongedaan.", "Tab or Enter to insert. Ctrl+Z to undo.");
            choices.Add(new InlineCompletion(value, source, detail, segment =>
            {
                if (editor.IsReadOnly || session != projectGeneration() || currentPath() != path ||
                    document != editor.Document || segment.Offset != start || segment.EndOffset > document.TextLength ||
                    !document.GetText(segment).StartsWith(prefix, StringComparison.Ordinal) ||
                    ReferenceAt(start) is not { } current || current.Start != reference.Start ||
                    !current.Word.StartsWith(scope, StringComparison.Ordinal) ||
                    HeaderOptions() is not { } live || !live.Symbols.Contains(symbol) || live.InsertAt > start) return;
                // Recheck the include graph and replace the whole identifier even
                // if completion was invoked halfway through it.
                string include = live.Visible.Contains(symbol.Header) ? "" : symbol.Include + live.NewLine;
                int end = segment.EndOffset;
                while (end < document.TextLength && Identifier(document.GetCharAt(end))) end++;
                ApplyCorrection(new Fix(source, start, end - start, value, include, live.InsertAt));
            }));
        }
    }
}
