using System.Text.RegularExpressions;
using System.Windows.Media;
using ICSharpCode.AvalonEdit.CodeCompletion;
using ICSharpCode.AvalonEdit.Document;
using ICSharpCode.AvalonEdit.Editing;

namespace SlySdk.Native;

internal partial class LogicCodeWindow
{
    private CompletionWindow? completion;
    private static bool Identifier(char c) => c == '_' || char.IsAsciiLetterOrDigit(c);

    // Search only declarations and flag tests emitted by this graph. Text that
    // somebody pastes in the draft never advertises an extra SDK capability.
    internal static string[] NamesIn(string graphSource) =>
        Regex.Matches(graphSource, @"(?:\bvoid\s+(trigger_\w+)\s*\(\s*\)\s*\{|\bplayerFlags\s*&\s*(SLY_ENTITY_[A-Z0-9_]+)\b)",
                RegexOptions.CultureInvariant | RegexOptions.NonBacktracking)
            .Select(m => m.Groups[1].Success ? m.Groups[1].Value : m.Groups[2].Value)
            .Distinct(StringComparer.Ordinal).Order(StringComparer.Ordinal).ToArray();

    private sealed record GraphSymbol(string Text, string Hint, TextDocument Draft) : ICompletionData
    {
        public ImageSource? Image => null;
        public object Content => Text;
        public object Description => Hint;
        public double Priority => 0;
        public void Complete(TextArea textArea, ISegment segment, EventArgs args)
        {
            if (textArea.Document != Draft || segment.EndOffset > Draft.TextLength) return;
            int until = segment.EndOffset;
            while (until < Draft.TextLength && Identifier(Draft.GetCharAt(until))) ++until;
            int next = until;
            while (next < Draft.TextLength && Draft.GetCharAt(next) is ' ' or '\t') ++next;
            bool call = Text.StartsWith("trigger_",StringComparison.Ordinal) &&
                (next == Draft.TextLength || Draft.GetCharAt(next) != '(');
            Draft.Replace(segment.Offset,until-segment.Offset,call ? Text+"()" : Text);
        }
    }

    private void CompleteName()
    {
        if (generated == null || Reading) return;
        int caret = Source.CaretOffset;
        if (Source.SelectionLength != 0 || !new CppBrackets(draft.Text).InCode(caret))
        {
            Report(T("Plaats de cursor in de code, buiten opmerkingen, tekst en selecties.",
                "Place the cursor in code, outside comments, strings and selections."));
            return;
        }
        int first = caret;
        while (first > 0 && Identifier(draft.GetCharAt(first-1))) first--;
        var prefix = draft.GetText(first,caret-first);
        var names = NamesIn(generated).Where(s => s.StartsWith(prefix,StringComparison.OrdinalIgnoreCase)).ToArray();
        if (names.Length == 0)
        {
            Report(T("Geen passende trigger of spelerstatus in dit schema.",
                "No matching trigger or player flag in this graph."));
            return;
        }
        var popup = new CompletionWindow(Source.TextArea)
        {
            StartOffset = first, EndOffset = caret, Width = 352, MaxHeight = 204,
            Background = (Brush)FindResource("Panel"), Foreground = (Brush)FindResource("Text")
        };
        foreach (var name in names)
            popup.CompletionList.CompletionData.Add(new GraphSymbol(name,
                name.StartsWith("trigger_",StringComparison.Ordinal)
                    ? T("Roep een trigger uit dit schema aan.","Call a trigger in this graph.")
                    : T("Spelerstatus uit dit schema.","Player flag used by this graph."),draft));
        completion = popup;
        popup.Closed += (_,_) => { if (completion == popup) completion = null; };
        popup.Show();
        popup.CompletionList.SelectItem(prefix);
    }
}
