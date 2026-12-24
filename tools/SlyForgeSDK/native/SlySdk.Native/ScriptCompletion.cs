using System.Text.RegularExpressions;
using System.Windows.Input;
using System.Windows.Media;
using ICSharpCode.AvalonEdit;
using ICSharpCode.AvalonEdit.CodeCompletion;
using ICSharpCode.AvalonEdit.Document;
using ICSharpCode.AvalonEdit.Editing;

namespace SlySdk.Native;

internal sealed class ScriptCompletion
{
    private static readonly string[] Keywords = ["local", "function", "return", "if", "then", "elseif", "else", "end", "for", "in", "do", "while", "repeat", "until", "true", "false", "nil"];
    private static readonly string[] JsonValues = ["true", "false", "null"];
    private static readonly Regex Identifiers = new(@"\b[A-Za-z_][A-Za-z0-9_]*\b", RegexOptions.Compiled | RegexOptions.CultureInvariant);
    private readonly TextEditor editor;
    private readonly Func<bool> isJson;
    private readonly Func<bool> isEnglish;
    private readonly Func<bool> isRuntimeSource;
    private CompletionWindow? active;

    internal ScriptCompletion(TextEditor editor, Func<bool> isJson, Func<bool> isEnglish, Func<bool> isRuntimeSource, Func<bool>? canComplete = null)
    {
        this.editor = editor;
        this.isJson = isJson;
        this.isEnglish = isEnglish;
        this.isRuntimeSource = isRuntimeSource;
        editor.PreviewKeyDown += (_, args) =>
        {
            if (args.Key != Key.Space || Keyboard.Modifiers != ModifierKeys.Control || editor.IsReadOnly || canComplete?.Invoke() == false) return;
            args.Handled = true;
            Show();
        };
        editor.TextArea.TextEntering += (_, args) =>
        {
            if (active is not null && args.Text.Length > 0 && !char.IsLetterOrDigit(args.Text[0]) && args.Text[0] != '_')
                active.CompletionList.RequestInsertion(args);
        };
    }

    private void Show()
    {
        active?.Close();
        var caret = editor.CaretOffset;
        var line = editor.Document.GetLineByOffset(caret);
        var prefixText = editor.Document.GetText(line.Offset, caret - line.Offset);
        var json = isJson();
        var prefix = Regex.Match(prefixText, json ? @"[A-Za-z_][A-Za-z0-9_]*$" : @"[A-Za-z_][A-Za-z0-9_.]*$").Value;
        var keywords = json ? JsonValues : Keywords;
        var api = json ? [] : isRuntimeSource() ? ScriptApi.Lua.Concat(ScriptApi.WorldReady) : ScriptApi.Lua;
        var local = Identifiers.Matches(editor.Text).Cast<Match>().Select(match => match.Value).Distinct(StringComparer.Ordinal);
        var rows = keywords.Select(word => new Suggestion(word, json ? "JSON literal" : "Lua keyword"))
            .Concat(api.Select(entry => new Suggestion(entry.Name,
                $"{entry.Signature}\n{(isEnglish() ? entry.English : entry.Dutch)}")))
            .Concat(local.Where(word => !keywords.Contains(word)).Select(word => new Suggestion(word, isEnglish() ? "In this file" : "In huidig bestand")))
            .DistinctBy(item => item.Text, StringComparer.Ordinal)
            .Where(item => item.Text.StartsWith(prefix, StringComparison.OrdinalIgnoreCase)).OrderBy(item => item.Text, StringComparer.OrdinalIgnoreCase).Take(100).ToArray();
        if (rows.Length == 0) return;
        var window = new CompletionWindow(editor.TextArea) { StartOffset = caret - prefix.Length, EndOffset = caret, Width = 260, MaxHeight = 260 };
        window.Background = (Brush)editor.FindResource("Panel");
        window.Foreground = (Brush)editor.FindResource("Text");
        foreach (var row in rows) window.CompletionList.CompletionData.Add(row);
        active = window;
        window.Closed += (_, _) => { if (active == window) active = null; };
        window.Show();
        window.CompletionList.SelectItem(prefix);
    }

    private sealed record Suggestion(string Text, string Kind) : ICompletionData
    {
        public ImageSource? Image => null;
        public object Content => Text;
        public object Description => Kind;
        public double Priority => 0;
        public void Complete(TextArea textArea, ISegment completionSegment, EventArgs insertionRequestEventArgs)
            => textArea.Document.Replace(completionSegment, Text);
    }
}
