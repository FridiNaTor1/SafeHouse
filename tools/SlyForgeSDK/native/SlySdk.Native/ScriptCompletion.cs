using System.Text.RegularExpressions;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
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
    private static readonly Regex ApiNames = new(@"[A-Za-z_][A-Za-z0-9_]*(?:[.:][A-Za-z_][A-Za-z0-9_]*)*",
        RegexOptions.Compiled | RegexOptions.CultureInvariant);
    private static readonly Regex LuaPrefix = new(@"(?<![\w.:])[A-Za-z_][A-Za-z0-9_]*(?:[.:][A-Za-z_][A-Za-z0-9_]*)*[.:]?$",
        RegexOptions.Compiled | RegexOptions.CultureInvariant);
    private static readonly ScriptApi.Entry RequireApi = new("require", "require(moduleId)",
        "Laadt een Lua-bibliotheek uit scripts/lib/ op basis van zijn module-ID.",
        "Loads a Lua library from scripts/lib/ by its module ID.");
    private readonly TextEditor editor;
    private readonly Func<bool> isJson;
    private readonly Func<bool> isEnglish;
    private readonly Func<bool> isRuntimeSource;
    private readonly Func<bool>? canComplete;
    private readonly Func<IEnumerable<(string Path, string Source)>>? luaSources;
    private readonly Func<string?>? currentPath;
    private readonly Action<string, int>? goToDefinition;
    private readonly LuaProjectSymbols projectSymbols = new();
    private CompletionWindow? active;
    private ToolTip? apiTip;

    internal ScriptCompletion(TextEditor editor, Func<bool> isJson, Func<bool> isEnglish, Func<bool> isRuntimeSource,
        Func<bool>? canComplete = null, Func<IEnumerable<(string Path, string Source)>>? luaSources = null,
        Func<string?>? currentPath = null, Action<string, int>? goToDefinition = null)
    {
        this.editor = editor;
        this.isJson = isJson;
        this.isEnglish = isEnglish;
        this.isRuntimeSource = isRuntimeSource;
        this.canComplete = canComplete;
        this.luaSources = luaSources;
        this.currentPath = currentPath;
        this.goToDefinition = goToDefinition;
        editor.MouseHover += ShowSymbolTip;
        editor.MouseHoverStopped += (_, _) => CloseApiTip();
        editor.TextChanged += (_, _) => CloseApiTip();
        editor.Unloaded += (_, _) => CloseApiTip();
        editor.PreviewKeyDown += (_, args) =>
        {
            if (args.Key != Key.Space || Keyboard.Modifiers != ModifierKeys.Control || editor.IsReadOnly || canComplete?.Invoke() == false) return;
            args.Handled = true;
            CloseApiTip();
            Show();
        };
        editor.TextArea.TextEntering += (_, args) =>
        {
            if (active is not null && args.Text.Length > 0 && !char.IsLetterOrDigit(args.Text[0]) && args.Text[0] != '_')
                active.CompletionList.RequestInsertion(args);
        };
        editor.TextArea.TextEntered += (_, args) =>
        {
            if (args.Text is not ("." or ":") || editor.IsReadOnly || isJson() || canComplete?.Invoke() == false) return;
            CloseApiTip();
            ShowCore(memberTrigger: true);
        };
        editor.TextArea.PreviewMouseLeftButtonDown += (_, args) =>
        {
            if (this.goToDefinition is null || Keyboard.Modifiers != ModifierKeys.Control
                || !TryReadToken(args.GetPosition(editor), out var file, out var token, out var offset)) return;
            var symbol = FindExactSymbol(file, token, offset);
            if (symbol is not { Path.Length: > 0 }) return;
            args.Handled = true;
            CloseApiTip();
            active?.Close();
            this.goToDefinition(symbol.Path, symbol.Line);
        };
    }

    private void Show() => ShowCore();

    private void ShowCore(bool memberTrigger = false)
    {
        active?.Close();
        var caret = editor.CaretOffset;
        var line = editor.Document.GetLineByOffset(caret);
        var prefixText = editor.Document.GetText(line.Offset, caret - line.Offset);
        var json = isJson();
        bool knownSchema = json && currentPath?.Invoke() is { } path && JsonSchemaAssistance.Supports(path);
        if (knownSchema && ShowJsonKeys(caret)) return;
        var prefix = json ? Regex.Match(prefixText, @"[A-Za-z_][A-Za-z0-9_]*$").Value : LuaPrefix.Match(prefixText).Value;
        var qualified = !json && prefix.IndexOfAny(['.', ':']) >= 0;
        if (memberTrigger && !qualified) return;
        var file = json ? null : CurrentFile();
        if (file is not null && !file.IsCode(caret)) return;
        var keywords = json ? JsonValues : Keywords;
        var api = json ? [] : AvailableApi();
        var typed = file is null
            ? knownSchema ? [] : Identifiers.Matches(editor.Text).Select(match => new Suggestion(match.Value, isEnglish() ? "In this file" : "In huidig bestand"))
            : projectSymbols.Find(file, caret, prefix, luaSources).Select(symbol => new Suggestion(symbol.Name, Describe(symbol)));
        var rows = typed
            .Concat(qualified ? [] : keywords.Select(word => new Suggestion(word, json ? "JSON literal" : "Lua keyword")))
            .Concat(api.Select(entry => new Suggestion(entry.Name,
                Describe(entry))))
            .DistinctBy(item => item.Text, StringComparer.Ordinal)
            .Where(item => item.Text.StartsWith(prefix, StringComparison.OrdinalIgnoreCase)).OrderBy(item => item.Text, StringComparer.OrdinalIgnoreCase).Take(100).ToArray();
        if (rows.Length == 0) return;
        OpenWindow(rows, caret - prefix.Length, caret, prefix);
    }

    private bool ShowJsonKeys(int caret)
    {
        if (currentPath?.Invoke() is not { } path) return false;
        var source = editor.Text;
        var keys = JsonSchemaAssistance.Keys(path, source, caret, isEnglish());
        if (keys.Count == 0) return false;
        var first = keys[0];
        int start = first.Start < caret && source[first.Start] == '"' ? first.Start + 1 : first.Start;
        if (start > caret) return false;
        var rows = keys.Select(key => new JsonSuggestion(key.Name, key.InsertText, key.Description,
            start - key.Start, Math.Max(0, key.Start + key.Length - caret)));
        OpenWindow(rows, start, caret, source[start..caret]);
        return true;
    }

    private void OpenWindow(IEnumerable<ICompletionData> rows, int start, int end, string prefix)
    {
        var window = new CompletionWindow(editor.TextArea) { StartOffset = start, EndOffset = end, Width = 260, MaxHeight = 260 };
        window.Background = (Brush)editor.FindResource("Panel");
        window.Foreground = (Brush)editor.FindResource("Text");
        foreach (var row in rows) window.CompletionList.CompletionData.Add(row);
        active = window;
        window.Closed += (_, _) => { if (active == window) active = null; };
        window.Show();
        window.CompletionList.SelectItem(prefix);
    }

    private IEnumerable<ScriptApi.Entry> AvailableApi()
    {
        if (isRuntimeSource()) return ScriptApi.Lua.Concat(ScriptApi.WorldReady).Append(RequireApi);
        return SafeHouseLuaLibraries.IsSource(currentPath?.Invoke() ?? "") ? ScriptApi.Lua.Append(RequireApi) : ScriptApi.Lua;
    }

    private string Describe(ScriptApi.Entry entry) => $"{entry.Signature}\n{(isEnglish() ? entry.English : entry.Dutch)}";

    private string Describe(LuaProjectSymbols.Match symbol) =>
        symbol.Path.Length == 0 ? symbol.Signature : $"{symbol.Signature}\n{symbol.Path}:{symbol.Line}";

    private LuaProjectSymbols.FileScope CurrentFile() => projectSymbols.Read(currentPath?.Invoke() ?? "", editor.Text);

    private LuaProjectSymbols.Match? FindExactSymbol(LuaProjectSymbols.FileScope file, string token, int offset) =>
        projectSymbols.Find(file, offset, token, luaSources).FirstOrDefault(item => item.Name == token);

    private bool TryReadToken(Point point, out LuaProjectSymbols.FileScope file, out string token, out int offset)
    {
        file = null!;
        token = "";
        offset = 0;
        if (isJson() || canComplete?.Invoke() == false || editor.GetPositionFromPoint(point) is not { } position) return false;
        var line = editor.Document.GetLineByNumber(position.Line);
        var text = editor.Document.GetText(line);
        var column = position.Column - 1;
        var match = ApiNames.Matches(text).FirstOrDefault(word => column >= word.Index && column < word.Index + word.Length);
        if (match is null) return false;
        offset = line.Offset + column;
        file = CurrentFile();
        token = match.Value;
        return file.IsCode(offset);
    }

    private void ShowSymbolTip(object sender, MouseEventArgs e)
    {
        if (active is not null || canComplete?.Invoke() == false) return;
        var point = e.GetPosition(editor);
        if (isJson())
        {
            if (currentPath?.Invoke() is { } path && editor.GetPositionFromPoint(point) is { } position)
            {
                var line = editor.Document.GetLineByNumber(position.Line);
                var index = line.Offset + position.Column - 1;
                if (JsonSchemaAssistance.Hover(path, editor.Text, index, isEnglish()) is { } help) ShowTip(help);
            }
            return;
        }
        if (!TryReadToken(point, out var file, out var token, out var offset)) return;
        var symbol = FindExactSymbol(file, token, offset);
        var entry = AvailableApi().FirstOrDefault(item => item.Name == token);
        var description = symbol is not null ? Describe(symbol) : entry is not null ? Describe(entry) : null;
        if (description is not null) ShowTip(description);
    }

    private void ShowTip(string description)
    {
        CloseApiTip();
        apiTip = new ToolTip
        {
            PlacementTarget = editor,
            Placement = PlacementMode.Mouse,
            Background = (Brush)editor.FindResource("Panel"),
            Foreground = (Brush)editor.FindResource("Text"),
            BorderBrush = (Brush)editor.FindResource("Line"),
            Content = new TextBlock { Text = description, TextWrapping = TextWrapping.Wrap, MaxWidth = 340 }
        };
        apiTip.IsOpen = true;
    }

    private void CloseApiTip()
    {
        if (apiTip is null) return;
        apiTip.IsOpen = false;
        apiTip = null;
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

    private sealed record JsonSuggestion(string Text, string Value, string Help, int Head, int Tail) : ICompletionData
    {
        public ImageSource? Image => null;
        public object Content => Text;
        public object Description => Help;
        public double Priority => 0;
        public void Complete(TextArea textArea, ISegment completionSegment, EventArgs insertionRequestEventArgs)
        {
            int start = Math.Max(0, completionSegment.Offset - Head);
            int end = Math.Min(textArea.Document.TextLength, completionSegment.EndOffset + Tail);
            textArea.Document.Replace(start, end - start, Value);
        }
    }
}
