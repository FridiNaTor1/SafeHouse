using System.IO;
using System.Text;
using System.Text.Json;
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
        || SafeHouseGadgetDefinitions.IsSource(path)
        || IsNativeSource(path)
        || GuestShaders.Source(path)
        || path == "manifest.json"
        || path == SafeHouseVehicleAppearance.ProjectPath
        || (path.StartsWith("scripts/", StringComparison.OrdinalIgnoreCase) && IsLuaSource(path))
        || ((path.StartsWith("data/", StringComparison.OrdinalIgnoreCase) || path.StartsWith("scripts/", StringComparison.OrdinalIgnoreCase))
            && path.EndsWith(".json", StringComparison.OrdinalIgnoreCase)
            && !path.StartsWith(ModelBuilderSourceFolder, StringComparison.OrdinalIgnoreCase)
            && !string.Equals(path, ScenePath, StringComparison.OrdinalIgnoreCase)
            && !string.Equals(path, TextureMapPath, StringComparison.OrdinalIgnoreCase)
            && !string.Equals(path, WorldEditsPath, StringComparison.OrdinalIgnoreCase)
            && !string.Equals(path, SafeHouseSpliceScripts.SourceIndex, StringComparison.OrdinalIgnoreCase));

    private string[] ProjectScriptPaths()
    {
        var files = project?.Entries.Keys.Where(IsProjectScriptFile)
            .Concat(BehaviorAssets(project, ".json")).Order(StringComparer.OrdinalIgnoreCase).ToArray() ?? [];
        return ScriptFiles.Intersect(files, StringComparer.Ordinal).Concat(files.Except(ScriptFiles, StringComparer.Ordinal)).ToArray();
    }

    private void ResetScriptDocuments()
    {
        ResetShaderSession();
        ResetLuaBreakpoint();
        spliceComparison?.Close();
        scriptAnalysisTimer?.Stop();
        foreach (var window in sourceWindows.Values.ToArray()) window.Close();
        scriptDocuments.Clear();
        activeScriptDocument = null;
    }

    private ScriptDocumentState GetScriptDocument(string path)
    {
        if (!CanOpenSource(path)) throw new InvalidOperationException();
        if (IsCheckoutSource(path)) return GetCheckoutDocument(path);
        if (!scriptDocuments.TryGetValue(path, out var document))
        {
            var text = SdkHeaders.Is(path) ? SdkHeaders.Read(path) : IsRuntimeReference(path) ? ReadRuntimeReference(path) : project?.ReadText(path) ?? "";
            document = new ScriptDocumentState(new TextDocument(text));
            scriptDocuments.Add(path, document);
            ConnectShaderDocument(path, document.Source);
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

    private void RevealActiveScriptTab(object sender, RoutedEventArgs e)
    {
        if (sender is Button { DataContext: SourceTab { IsActive: true } } tab)
            Dispatcher.InvokeAsync(() => { if (tab.IsVisible) tab.BringIntoView(); },DispatcherPriority.Loaded);
    }

    private void ResizeScriptTabStrip(object sender, ScrollChangedEventArgs e)
    {
        // Loaded handles new tabs. Recheck existing ones when the window, pane or text size changes.
        // Leave offset-only changes alone so the user can scroll to a different file.
        if (e.OriginalSource != sender || e.ViewportWidth <= 0 ||
            (e.ViewportWidthChange == 0 && e.ExtentWidthChange == 0)) return;
        var active = ScriptTabItems.Items.OfType<SourceTab>().FirstOrDefault(tab => tab.IsActive);
        if (active != null && ScriptTabItems.ItemContainerGenerator.ContainerFromItem(active)
            is FrameworkElement { IsVisible: true } header)
            header.BringIntoView();
    }

    private void OpenScriptTab(object sender, RoutedEventArgs e)
    {
        if (sender is Button { Tag: string file }) Try(() => { OpenText(file); if (ShaderEditing) RevealShaderCode(); });
    }

    private void ImportScript()
    {
        if (OpenFile(T("Importeer bronbestand", "Import source file"), IsGuestProject ? "C/C++|*.c;*.cpp;*.h;*.hpp" : "Lua, JSON, C/C++|*.lua;*.json;*.c;*.cpp;*.h;*.hpp") is string file)
            ImportScriptSource(file);
    }

    private void ImportScriptSource(string file)
    {
        var path = AddProjectSource(Path.GetFileNameWithoutExtension(file), Path.GetExtension(file).ToLowerInvariant(), File.ReadAllText(file));
        Log(T($"Bron geïmporteerd · {path}", $"Source imported · {path}"));
    }

    private void FilterScriptFiles(string query)
    {
        var paths = VisibleScriptFiles().Concat(IsGuestProject && query.Length > 0 ? SdkHeaders.All : []).Distinct(StringComparer.Ordinal);
        var files = paths.Where(path => path.Contains(query, StringComparison.OrdinalIgnoreCase))
            .Select(path => new BrowserItem(Path.GetFileName(path), path, Source: ScriptFileOrigin(path)));
        var results = query.Length == 0 ? files.ToArray()
            : files.Concat(FindScriptLines(text => text.Contains(query, StringComparison.OrdinalIgnoreCase), ScriptSearchLimit))
                .Take(ScriptSearchLimit).ToArray();
        ScriptFilesList.ItemsSource = results;
        ScriptFilesList.SelectedItem = query.Length == 0 ? results.FirstOrDefault(row => row.Value == sourcePath) : null;
        ScriptResultCount.Text = query.Length == 0
            ? results.Length == 1 ? T("1 bronbestand", "1 source file") : T($"{results.Length} bronbestanden", $"{results.Length} source files")
            : results.Length != ScriptSearchLimit ? T($"{results.Length} resultaten", $"{results.Length} results")
                : T($"Eerste {ScriptSearchLimit} resultaten", $"First {ScriptSearchLimit} results");
    }

    private IEnumerable<string> VisibleScriptFiles() => ProjectScriptPaths()
        .Concat(ModRuntimeSources().Select(RuntimeSourceKey))
        .Concat(scriptDocuments.Keys.Where(SdkHeaders.Is))
        .Concat(platformDeveloperMode ? checkoutDocuments.Keys : Enumerable.Empty<string>())
        .Distinct(StringComparer.Ordinal);

    private IEnumerable<BrowserItem> FindScriptLines(Func<string, bool> matches, int limit)
    {
        int count = 0;
        foreach (var path in VisibleScriptFiles())
        {
            string textSource;
            try
            {
                if (SdkHeaders.Is(path)) textSource = scriptDocuments[path].Source.Text;
                else if (IsRuntimeReference(path)) textSource = ReadRuntimeReference(path);
                else if (IsCheckoutSource(path)) textSource = checkoutDocuments.GetValueOrDefault(path)?.Editor.Source.Text
                    ?? (ResolveCheckoutSource(path) is { } file ? File.ReadAllText(file, NativeEncoding) : "");
                else textSource = project?.ReadText(path) ?? "";
            }
            catch (Exception issue) when (issue is IOException or UnauthorizedAccessException or DecoderFallbackException) { continue; }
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
        GadgetSourceSettings.Content = T("HUD en instellingen…", "HUD and settings…");
        UpdateSourceTools();
        ImportScriptButton.ToolTip = T("Kopieer een Lua-, JSON-, C- of C++-bestand naar het project.", "Copy a Lua, JSON, C or C++ file into the project.");
        NewSourceButton.Content = T("Nieuw", "New");
        NewSourceButton.ToolTip = T("Maak een nieuw bronbestand in het project.", "Create a new source file in the project.");
        AutomationProperties.SetName(NewSourceButton, T("Nieuw bronbestand", "New source file"));
        InsertButton.ToolTip = T("Voeg een voorbeeld toe. Ctrl+Spatie toont codevoorstellen.", "Insert a snippet. Ctrl+Space shows code suggestions.");
        GameApiButton.ToolTip = T("Zoek gamefuncties, JSON-velden en codevoorbeelden.", "Find game functions, JSON fields and code examples.");
        AutomationProperties.SetName(InsertButton, T("Codefragment invoegen", "Insert snippet"));
        AutomationProperties.SetName(ImportScriptButton, T("Bron importeren", "Import source"));
        GameApiButton.Content = "Game API";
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
            if (IsSpliceDocument) { UpdateSpliceEditorControl(); UpdatePlaytestControls(); }
            UpdateSymbols();
            UpdateScriptGraphSource();
            if (BrowserQuery.Text.Length > 0) FilterRows();
        }, Dispatcher);
        scriptAnalysisTimer.Stop();
        scriptAnalysisTimer.Start();
    }

    private int symbolRevision;
    private async void UpdateSymbols()
    {
        if (current != "scripts") return;
        var revision=++symbolRevision;
        SymbolQueryHint.Text = IsSpliceDocument
            ? T("Zoek module of symbool…", "Find module or symbol…") : T("Filter symbolen…", "Filter symbols…");
        AutomationProperties.SetName(SymbolQuery, SymbolQueryHint.Text);
        var luaFile = sourcePath is { } path && IsLuaSource(path);
        var jsonFile = sourcePath?.EndsWith(".json", StringComparison.OrdinalIgnoreCase) == true;
        var selectedSymbol = SymbolRows.SelectedItem as CodeSymbol;
        var query = SymbolQuery.Text.Trim();
        var symbols = IsSpliceDocument ? ReadSpliceSymbols(query)
            : jsonFile ? ReadJsonOutline(CodeEditor.Text, query) : luaFile ? CodeEditor.Document.Lines
            .Select(line => (line.LineNumber, Match: LuaFunction.Match(CodeEditor.Document.GetText(line))))
            .Where(item => item.Match.Success)
            .Select(item => new CodeSymbol(item.Match.Groups["name"].Value, item.Match.Groups["args"].Value.Trim(), item.LineNumber))
            .Where(item => item.Signature.Contains(query, StringComparison.OrdinalIgnoreCase)).ToArray() : [];
        SymbolEmpty.Text = IsCheckoutSource(sourcePath)
            ? T("Ctrl+Spatie voor C++-suggesties. F12 opent een definitie vanuit de SafeHouse-checkout.",
                "Ctrl+Space shows C++ suggestions. F12 opens a definition in the SafeHouse checkout.")
            : SdkHeaders.Is(sourcePath)
            ? T("SDK-header · alleen-lezen. Alt+Links gaat terug.", "Read-only SDK header. Alt+Left goes back.")
            : IsRuntimeReference(sourcePath)
            ? T("Doorzoek de C++-referentie via de zoekbalk. Koppel de SafeHouse-bron om enginecode te bewerken.",
                "Search the C++ reference with the search bar. Connect SafeHouse source to edit the engine code.")
            : sourcePath == GuestShaders.Pipeline
            ? T("Pas de stappen en instellingen aan in de Shader Studio-inspecteur.",
                "Edit passes and settings in the Shader Studio inspector.")
            : GuestShaders.Source(sourcePath)
            ? ShortcutTip("GLSL · Bewerk post.frag, controleer je shader en test met F5.",
                "GLSL · Edit post.frag, check your shader and press F5 to test.")
            : sourcePath is { } native && IsNativeSource(native)
            ? T("Ctrl+Spatie voor suggesties. F12 zoekt definities in de projectbron.",
                "Ctrl+Space shows suggestions. F12 finds definitions in the project source.")
            : sourcePath is { } source && SafeHouseGadgetDefinitions.IsSource(source)
            ? T("Deze JSON bevat instellingen voor het Jetpack-gedrag van SafeHouse.", "This JSON configures SafeHouse’s native Jetpack behavior.")
            : IsSpliceDocument
            ? T("Geen Splice-modules of definities gevonden.", "No Splice modules or definitions found.")
            : sourcePath is { } config && config.EndsWith(".json", StringComparison.OrdinalIgnoreCase)
            ? T("Bewerk de JSON-waarden en controleer het project.", "Edit the JSON values and validate the project.")
            : T("Geen Lua-functies gevonden.", "No Lua functions found.");
        if (jsonFile && query.Length > 0) SymbolEmpty.Text = T("Geen overeenkomende velden.", "No matching fields.");
        if (!jsonFile && GuestShaders.Source(sourcePath))
        {
            symbols = CodeEditor.Document.Lines
                .Select(line => (line.LineNumber, Match: System.Text.RegularExpressions.Regex.Match(
                    CodeEditor.Document.GetText(line), @"^\s*(?:void|bool|u?int|float|[biu]?vec[234]|mat[234])\s+(\w+)\s*\(")))
                .Where(x => x.Match.Success && x.Match.Groups[1].Value.Contains(query, StringComparison.OrdinalIgnoreCase))
                .Select(x => new CodeSymbol(x.Match.Groups[1].Value, "", x.LineNumber, Cpp:true)).ToArray();
        }
        else if (IsGuestProject && sourcePath is { } guestFile && (GuestWorkspace.Source(guestFile) || SdkHeaders.Is(guestFile)))
        {
            symbols = ReadProjectOutline(guestFile, currentDocument:true)
                .Where(x=>x.Name.Contains(query,StringComparison.OrdinalIgnoreCase)).ToArray();
            if (query.Length>0) SymbolEmpty.Text=T("Geen overeenkomende symbolen.","No matching symbols.");
            BindSymbols();
            if (assistance==null) return;
            int session = projectSession;
            bool IsCurrent() => revision == symbolRevision && session == projectSession &&
                current == "scripts" && guestFile == sourcePath;
            List<(string Name, int Line)>? outline;
            try { outline = await assistance.Outline(IsCurrent); }
            catch (Exception issue) when (issue is IOException or InvalidOperationException or ArgumentException or UnauthorizedAccessException)
            {
                if (IsCurrent()) Log($"C++ · {issue.Message}");
                return;
            }
            if (!IsCurrent()) return;
            if (outline==null) return;
            selectedSymbol=SymbolRows.SelectedItem as CodeSymbol ?? selectedSymbol;
            symbols=outline.Where(x=>x.Name.Contains(query,StringComparison.OrdinalIgnoreCase))
                .Select(x=>new CodeSymbol(x.Name,"",x.Line,Cpp:true)).ToArray();
        }
        BindSymbols();

        void BindSymbols()
        {
            SymbolEmpty.Visibility = symbols.Length == 0 ? Visibility.Visible : Visibility.Collapsed;
            SymbolQueryHint.Visibility = SymbolQuery.Text.Length == 0 ? Visibility.Visible : Visibility.Collapsed;
            updatingSymbols = true;
            try
            {
                SymbolRows.ItemsSource = symbols;
                SymbolRows.SelectedItem = symbols.FirstOrDefault(symbol => symbol.Name == selectedSymbol?.Name
                    && symbol.Field == selectedSymbol?.Field && symbol.Native?.Module == selectedSymbol?.Native?.Module) ?? (luaFile ? symbols.FirstOrDefault() : null);
            }
            finally { updatingSymbols = false; }
            ShowSymbolDetails(SymbolRows.SelectedItem as CodeSymbol);
        }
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

    // Keep the valid prefix visible while a JSON value is being typed. JSON offsets are UTF-8 bytes.
    private static CodeSymbol[] ReadJsonOutline(string text, string query)
    {
        var bytes = Encoding.UTF8.GetBytes(text);
        var reader = new Utf8JsonReader(bytes, new JsonReaderOptions
        {
            AllowTrailingCommas = true, CommentHandling = JsonCommentHandling.Skip
        });
        var result = new List<CodeSymbol>();
        int line = 1, cursor = 0;
        var path = new Stack<string>();
        var indexes = new Stack<int>();
        string? pending = null;
        try
        {
            while (result.Count < 2048 && reader.Read())
            {
                if (reader.TokenType is JsonTokenType.EndObject or JsonTokenType.EndArray)
                {
                    indexes.Pop();
                    path.Pop();
                    continue;
                }
                if (reader.TokenType==JsonTokenType.PropertyName)
                {
                    pending = reader.GetString();
                    while (cursor < reader.TokenStartIndex)
                        if (bytes[cursor++] == '\n') line++;
                    if (string.IsNullOrEmpty(pending)) continue;
                    var field = string.Concat(path.Reverse()) + "." + pending;
                    if (field.Contains(query,StringComparison.OrdinalIgnoreCase))
                        result.Add(new CodeSymbol(pending, "", line, Field:field));
                    continue;
                }
                string step = pending == null ? "$" : "." + pending;
                pending = null;
                if (indexes.TryPeek(out int index) && index >= 0)
                {
                    step = $"[{index}]";
                    indexes.Pop();
                    indexes.Push(index+1);
                }
                if (reader.TokenType is JsonTokenType.StartObject or JsonTokenType.StartArray)
                {
                    path.Push(step);
                    indexes.Push(reader.TokenType == JsonTokenType.StartArray ? 0 : -1);
                }
            }
        }
        catch (JsonException) { /* Editing an incomplete field is expected. Validation reports syntax errors. */ }
        return result.ToArray();
    }

    private sealed record SourceTab(string Label, string Value, bool IsActive);

    private sealed class ScriptDocumentState(TextDocument source)
    {
        public TextDocument Source { get; } = source;
        public int CaretOffset { get; set; }
    }

    private sealed record CodeSymbol(string Name, string Arguments, int Line, SpliceSourceIndex.Entry? Native = null, bool Cpp=false, string? Field=null)
    {
        public string Signature => Field != null ? $"{Field}  ·  {Line}" : Cpp ? $"{Name}  ·  {Line}" : Native is null ? $"function {Name}({Arguments})"
            : Native.Symbol is null ? Name : $"(define {Name} …) · Module {Native.Module}";
        public string Label => Field != null ? Field.TrimStart('$','.') : Cpp ? Name : Native is null ? $"ƒ  {Name}({Arguments})"
            : Native.Symbol is null ? $"▣  {Name}" : $"◇  {Name} · Module {Native.Module}";
    }
}
