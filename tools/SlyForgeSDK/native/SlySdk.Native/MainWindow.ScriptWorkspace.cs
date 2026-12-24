using System.IO;
using System.Text;
using System.Text.RegularExpressions;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Threading;
using ICSharpCode.AvalonEdit.Document;

namespace SlySdk.Native;

public partial class MainWindow
{
    private const int ScriptSearchLimit = 120;
    private const string ScriptFileAction = "script-file:";
    private static readonly Regex LuaFunction = new(
        @"^\s*(?:local\s+)?(?:function\s+(?<name>[\w.:]+)|(?<name>[\w.:]+)\s*=\s*function)\s*\((?<args>[^)]*)\)",
        RegexOptions.CultureInvariant);
    private bool updatingSymbols;
    private DispatcherTimer? scriptAnalysisTimer;
    private readonly Dictionary<string, ScriptDocumentState> scriptDocuments = new(StringComparer.Ordinal);
    private ScriptDocumentState? activeScriptDocument;

    private static bool IsLuaSource(string file) => file.EndsWith(".lua", StringComparison.OrdinalIgnoreCase);

    private static bool IsProjectScriptFile(string path) =>
        SafeHouseSpliceScripts.IsSource(path)
        || IsNativeSource(path)
        || (path.StartsWith("scripts/", StringComparison.OrdinalIgnoreCase) && IsLuaSource(path))
        || ((path.StartsWith("data/", StringComparison.OrdinalIgnoreCase) || path.StartsWith("scripts/", StringComparison.OrdinalIgnoreCase))
            && path.EndsWith(".json", StringComparison.OrdinalIgnoreCase)
            && !string.Equals(path, ScenePath, StringComparison.OrdinalIgnoreCase)
            && !string.Equals(path, TextureMapPath, StringComparison.OrdinalIgnoreCase)
            && !string.Equals(path, WorldEditsPath, StringComparison.OrdinalIgnoreCase)
            && !string.Equals(path, SafeHouseSpliceScripts.SourceIndex, StringComparison.OrdinalIgnoreCase));

    private string[] ProjectScriptPaths()
    {
        var files = project?.Entries.Keys.Where(IsProjectScriptFile).Order(StringComparer.OrdinalIgnoreCase).ToArray() ?? [];
        return ScriptFiles.Intersect(files, StringComparer.Ordinal).Concat(files.Except(ScriptFiles, StringComparer.Ordinal)).ToArray();
    }

    private void ResetScriptDocuments()
    {
        ResetLuaBreakpoint();
        scriptAnalysisTimer?.Stop();
        scriptDocuments.Clear();
        activeScriptDocument = null;
    }

    private ScriptDocumentState GetScriptDocument(string path)
    {
        if (!scriptDocuments.TryGetValue(path, out var document))
        {
            document = new ScriptDocumentState(new TextDocument(project?.ReadText(path) ?? ""));
            scriptDocuments.Add(path, document);
        }
        return document;
    }

    private void SetCodeDocument(ScriptDocumentState? document, string fallback)
    {
        var source = document?.Source ?? new TextDocument(fallback);
        if (activeScriptDocument is { } previous) previous.CaretOffset = CodeEditor.CaretOffset;
        activeScriptDocument = document;
        CodeEditor.Document = source;
        CodeEditor.CaretOffset = Math.Min(document?.CaretOffset ?? 0, source.TextLength);
        CodeEditor.ScrollToLine(CodeEditor.TextArea.Caret.Line);
    }

    private void OpenScriptTab(object sender, RoutedEventArgs e)
    {
        if (sender is Button { Tag: string file }) Try(() => OpenText(file));
    }

    private void ImportScript()
    {
        if (OpenFile(T("Importeer bronbestand", "Import source file"), "Lua, JSON, C++|*.lua;*.json;*.cpp;*.h;*.hpp") is string file)
            ImportScriptSource(file);
    }

    private void ImportScriptSource(string file)
    {
        var path = AddProjectSource(Path.GetFileNameWithoutExtension(file), Path.GetExtension(file).ToLowerInvariant(), File.ReadAllText(file));
        Log(T($"Bron geïmporteerd · {path}", $"Source imported · {path}"));
    }

    private void FilterScriptFiles(string query)
    {
        var paths = ProjectScriptPaths();
        var files = paths.Where(path => path.Contains(query, StringComparison.OrdinalIgnoreCase))
            .Select(path => new BrowserItem(Path.GetFileName(path), path, Source: path[..path.LastIndexOf('/')]));
        var results = query.Length == 0 ? files.ToArray()
            : files.Concat(FindScriptLines(text => text.Contains(query, StringComparison.OrdinalIgnoreCase), ScriptSearchLimit))
                .Take(ScriptSearchLimit).ToArray();
        ScriptFilesList.ItemsSource = results;
        ScriptFilesList.SelectedItem = query.Length == 0 ? results.FirstOrDefault(row => row.Value == sourcePath) : null;
        ScriptResultCount.Text = query.Length == 0
            ? T($"{results.Length} bronbestanden", $"{results.Length} source files")
            : results.Length != ScriptSearchLimit ? T($"{results.Length} resultaten", $"{results.Length} results")
                : T($"Eerste {ScriptSearchLimit} resultaten", $"First {ScriptSearchLimit} results");
    }

    private IEnumerable<BrowserItem> FindScriptLines(Func<string, bool> matches, int limit)
    {
        if (project is not { } archive) yield break;
        int count = 0;
        foreach (var path in ProjectScriptPaths())
        {
            string textSource;
            try { textSource = archive.ReadText(path); }
            catch (DecoderFallbackException) { continue; }
            using var source = new StringReader(textSource);
            int line = 0;
            while (source.ReadLine() is { } text)
            {
                line++;
                if (!matches(text)) continue;
                yield return new BrowserItem($"{Path.GetFileName(path)}:{line}", path, line, Source: text.Trim());
                if (++count == limit) yield break;
            }
        }
    }

    private void UpdateScriptWorkspaceLanguage()
    {
        ImportScriptButton.Content = T("Importeer bron…", "Import source…");
        ImportScriptButton.ToolTip = T("Kopieer een Lua-, JSON- of C++-bestand naar het project.", "Copy a Lua, JSON or C++ file into the project.");
        NewSourceButton.Content = T("＋ Nieuw…", "＋ New…");
        NewSourceButton.ToolTip = T("Maak een Lua-, JSON- of C++-bronbestand in het project.", "Create a Lua, JSON or C++ source file in the project.");
        AutomationProperties.SetName(NewSourceButton, T("Nieuw bronbestand", "New source file"));
        InsertButton.ToolTip = T("Voeg een voorbeeld toe. Ctrl+Spatie toont codevoorstellen.", "Insert a snippet. Ctrl+Space shows code suggestions.");
        InspectorHeading.Text = T("Symboolbrowser", "Symbol Browser");
        SymbolDetailsHeading.Text = T("Details", "Details");
        SymbolQueryHint.Text = T("Filter symbolen…", "Filter symbols…");
        AutomationProperties.SetName(SymbolQuery, SymbolQueryHint.Text);
        UpdateSpliceEditorControl();
    }

    private void FilterSymbols(object sender, TextChangedEventArgs e)
    {
        if (!ready || current != "scripts") return;
        UpdateSymbols();
    }

    private void QueueScriptAnalysis()
    {
        scriptAnalysisTimer ??= new DispatcherTimer(TimeSpan.FromMilliseconds(160), DispatcherPriority.Background, (_, _) =>
        {
            scriptAnalysisTimer!.Stop();
            if (current != "scripts") return;
            if (IsSpliceDocument) UpdatePlaytestControls();
            UpdateSymbols();
            UpdateScriptGraphSource();
            if (BrowserQuery.Text.Length > 0) FilterRows();
        }, Dispatcher);
        scriptAnalysisTimer.Stop();
        scriptAnalysisTimer.Start();
    }

    private void UpdateSymbols()
    {
        if (current != "scripts") return;
        var luaFile = sourcePath is { } path && IsLuaSource(path);
        var selectedSymbol = SymbolRows.SelectedItem as CodeSymbol;
        var query = SymbolQuery.Text.Trim();
        var symbols = IsSpliceDocument ? ReadSpliceSymbols(query) : luaFile ? CodeEditor.Document.Lines
            .Select(line => (line.LineNumber, Match: LuaFunction.Match(CodeEditor.Document.GetText(line))))
            .Where(item => item.Match.Success)
            .Select(item => new CodeSymbol(item.Match.Groups["name"].Value, item.Match.Groups["args"].Value.Trim(), item.LineNumber))
            .Where(item => item.Signature.Contains(query, StringComparison.OrdinalIgnoreCase)).ToArray() : [];
        SymbolEmpty.Text = IsSpliceDocument
            ? T("Geen Splice-modules of definities gevonden.", "No Splice modules or definitions found.")
            : T("Geen Lua-functies gevonden.", "No Lua functions found.");
        SymbolEmpty.Visibility = symbols.Length == 0 ? Visibility.Visible : Visibility.Collapsed;
        SymbolQueryHint.Visibility = SymbolQuery.Text.Length == 0 ? Visibility.Visible : Visibility.Collapsed;
        updatingSymbols = true;
        try
        {
            SymbolRows.ItemsSource = symbols;
            SymbolRows.SelectedItem = symbols.FirstOrDefault(symbol => symbol.Name == selectedSymbol?.Name
                && symbol.Native?.Module == selectedSymbol?.Native?.Module) ?? (luaFile ? symbols.FirstOrDefault() : null);
        }
        finally { updatingSymbols = false; }
        ShowSymbolDetails(SymbolRows.SelectedItem as CodeSymbol);
    }

    private void JumpSymbol(object sender, SelectionChangedEventArgs e)
    {
        if (updatingSymbols || !ready || current != "scripts") return;
        var symbol = SymbolRows.SelectedItem as CodeSymbol;
        ShowSymbolDetails(symbol);
        if (symbol?.Native is { } entry) JumpSpliceLocation(entry.Offset);
        else if (symbol is not null) EditorJump(symbol.Line);
    }

    private void SelectCaretFunction(int line)
    {
        if (current != "scripts" || updatingSymbols) return;
        var match = SymbolRows.Items.OfType<CodeSymbol>().FirstOrDefault(symbol => symbol.Line == line);
        if (match is null || match == SymbolRows.SelectedItem as CodeSymbol) return;
        updatingSymbols = true;
        try { SymbolRows.SelectedItem = match; }
        finally { updatingSymbols = false; }
        ShowSymbolDetails(match);
    }

    private void ShowSymbolDetails(CodeSymbol? symbol)
    {
        SymbolDetails.Visibility = symbol is null ? Visibility.Collapsed : Visibility.Visible;
        if (symbol is null) { SymbolReferences.ItemsSource = null; return; }
        SymbolSignature.Text = symbol.Signature;
        if (symbol.Native is { } entry)
        {
            ShowSpliceSymbolDetails(entry);
            return;
        }
        SymbolReferencesLabel.ToolTip = null;
        var name = new Regex($@"(?<![\w.:]){Regex.Escape(symbol.Name)}(?![\w.:])", RegexOptions.CultureInvariant);
        var references = FindScriptLines(name.IsMatch, ScriptSearchLimit).ToArray();
        var count = references.Length < ScriptSearchLimit ? references.Length.ToString() : $"{ScriptSearchLimit}+";
        SymbolReferencesLabel.Text = T($"Vindplaatsen in broncode ({count})", $"Source occurrences ({count})");
        SymbolReferences.ItemsSource = references;
    }

    private void JumpReference(object sender, SelectionChangedEventArgs e)
    {
        if (!ready) return;
        if (SymbolReferences.SelectedItem is SpliceOccurrence occurrence)
            JumpSpliceLocation(occurrence.Offset);
        else if (SymbolReferences.SelectedItem is BrowserItem location)
            Try(() => { OpenText(location.Value); EditorJump(location.Line); });
    }

    private sealed record SourceTab(string Label, string Value, bool IsActive);

    private sealed class ScriptDocumentState(TextDocument source)
    {
        public TextDocument Source { get; } = source;
        public int CaretOffset { get; set; }
    }

    private sealed record CodeSymbol(string Name, string Arguments, int Line, SpliceSourceIndex.Entry? Native = null)
    {
        public string Signature => Native is null ? $"function {Name}({Arguments})"
            : Native.Symbol is null ? Name : $"(define {Name} …) · Module {Native.Module}";
        public string Label => Native is null ? $"ƒ  {Name}({Arguments})"
            : Native.Symbol is null ? $"▣  {Name}" : $"◇  {Name} · Module {Native.Module}";
    }
}
