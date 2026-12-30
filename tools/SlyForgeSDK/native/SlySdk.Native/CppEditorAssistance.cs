using System.IO;
using System.Text.Json;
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

internal sealed partial class CppEditorAssistance : IDisposable
{
    private readonly TextEditor editor;
    private readonly Func<string?> currentPath;
    private readonly Func<IEnumerable<(string Path, string Source)>> sources;
    private readonly Func<int> projectGeneration;
    private readonly Func<string?> configuredTool;
    private readonly Action<string, int> goToDefinition;
    private readonly Action<string> status;
    private readonly Func<bool> english;
    private readonly Action<string> copyText;
    private readonly Func<(string Source, string Build)?>? checkout;
    private readonly SemaphoreSlim serial = new(1, 1);
    private readonly CancellationTokenSource lifetime = new();
    private CppLanguageServer? server;
    private int serverGeneration = -1;
    private string? serverExecutable;
    private (string Source, string Build)? serverCheckout;
    private CancellationTokenSource? activeRequest;
    private CompletionWindow? active;
    internal CompletionWindow? Completion => active;
    private readonly System.Windows.Threading.DispatcherTimer typingPause = new()
        { Interval = TimeSpan.FromMilliseconds(210) };
    private int completionRevision;
    private ToolTip? tooltip;
    private int hoverRevision;

    internal CppEditorAssistance(TextEditor editor, Func<string?> currentPath,
        Func<IEnumerable<(string Path, string Source)>> sources, Func<int> projectGeneration,
        Func<string?> configuredTool, Action<string, int> goToDefinition, Action<string> status, Func<bool> english,
        Action<string> copyText, Func<(string Source, string Build)?>? checkout = null)
    {
        this.editor = editor;
        this.currentPath = currentPath;
        this.sources = sources;
        this.projectGeneration = projectGeneration;
        this.configuredTool = configuredTool;
        this.goToDefinition = goToDefinition;
        this.status = status;
        this.english = english;
        this.copyText = copyText;
        this.checkout = checkout;
        AttachTools();
        typingPause.Tick += (_, _) =>
        {
            typingPause.Stop();
            if (editor.IsKeyboardFocusWithin && active == null && currentPath() != null)
                _ = ShowCompletion(report: false, typing: true);
        };
        int typedAt = -1;
        editor.TextArea.Caret.PositionChanged += (_, _) =>
        {
            if (typedAt != editor.CaretOffset) typingPause.Stop();
        };
        editor.LostKeyboardFocus += (_, _) => typingPause.Stop();

        editor.PreviewKeyDown += (_, args) =>
        {
            if (currentPath() is null) return;
            if (args.Key == Key.Escape)
            {
                typingPause.Stop();
                completionRevision++;
                DismissHover();
            }
            if (args.Key == Key.Space && Keyboard.Modifiers == ModifierKeys.Control && !editor.IsReadOnly)
            {
                args.Handled = true;
                _ = ShowCompletion(report: true);
            }
            else if (args.Key == Key.F12 && Keyboard.Modifiers == ModifierKeys.None)
            {
                args.Handled = true;
                _ = Jump(editor.TextArea.Caret.Line - 1, editor.TextArea.Caret.Column - 1);
            }
        };
        editor.TextArea.TextEntered += (_, args) =>
        {
            if (editor.IsReadOnly || currentPath() is null) return;
            int offset = editor.CaretOffset;
            if (args.Text.Length == 1 && Identifier(args.Text[0]))
            {
                if (active == null && offset >= 3 && Identifier(editor.Document.GetCharAt(offset - 2)) &&
                    Identifier(editor.Document.GetCharAt(offset - 3)) && !char.IsDigit(args.Text[0]))
                {
                    typedAt = offset;
                    typingPause.Start();
                }
                return;
            }
            if (args.Text is not ("." or ">" or ":")) return;
            var trigger = args.Text == "." && (offset < 2 || !char.IsDigit(editor.Document.GetCharAt(offset - 2)))
                || offset >= 2 && editor.Document.GetText(offset - 2, 2) is "->" or "::";
            if (trigger || args.Text == ":" && offset >= InputMarker.Length &&
                editor.Document.GetText(offset - InputMarker.Length, InputMarker.Length) == InputMarker &&
                !Index.InCode(offset)) _ = ShowCompletion(report: false);
        };
        editor.TextArea.TextEntering += (_, args) =>
        {
            if (active is not null && args.Text.Length > 0 && !Identifier(args.Text[0]))
            {
                // Punctuation must never accept a guessed word or add a header.
                if (active.CompletionList.SelectedItem is InlineCompletion || explicitAcceptance)
                {
                    active.Close();
                    if (args.Text.Length == 1 && TryPair(args.Text[0])) args.Handled = true;
                }
                else active.CompletionList.RequestInsertion(args);
            }
        };
        editor.MouseHover += (_, args) =>
        {
            if (active is not null || currentPath() is null || editor.GetPositionFromPoint(args.GetPosition(editor)) is not { } position)
                return;
            if (!ShowProblem(position.Line, position.Column))
                _ = ShowHover(position.Line - 1, position.Column - 1);
        };
        editor.MouseHoverStopped += (_, _) => DismissHover();
        editor.PreviewMouseWheel += (_, args) =>
        {
            // WPF tooltips close as soon as the mouse leaves the hovered symbol.
            if (Keyboard.Modifiers != ModifierKeys.None ||
                tooltip is not { IsOpen: true, Content: ScrollViewer { ScrollableHeight: > 0 } view }) return;
            view.ScrollToVerticalOffset(view.VerticalOffset - args.Delta * 0.4);
            args.Handled = true;
        };
        editor.TextChanged += (_, _) =>
        {
            typingPause.Stop();
            activeRequest?.Cancel();
            DismissHover();
            DocumentChanged();
        };
        editor.Unloaded += (_, _) =>
        {
            analysis.Stop();
            typingPause.Stop();
            completionRevision++;
            activeRequest?.Cancel();
            active?.Close();
            DismissHover();
        };
        editor.TextArea.PreviewMouseLeftButtonDown += (_, args) =>
        {
            if (Keyboard.Modifiers != ModifierKeys.Control || currentPath() is null
                || editor.GetPositionFromPoint(args.GetPosition(editor)) is not { } position) return;
            args.Handled = true;
            _ = Jump(position.Line - 1, position.Column - 1);
        };
    }

    private bool explicitAcceptance;

    internal async Task ShowCompletion(bool report, bool typing = false)
    {
        typingPause.Stop();
        DismissHover();
        active?.Close();
        if (editor.IsReadOnly || currentPath() is not { } path || editor.SelectionLength > 0) return;
        int caret = editor.CaretOffset;
        var document = editor.Document;
        int start = caret;
        while (start > 0 && Identifier(document.GetCharAt(start - 1))) start--;
        bool includeLine = document.GetText(document.GetLineByOffset(caret)).TrimStart().StartsWith("#include", StringComparison.Ordinal);
        if (!Index.InCode(caret) && !includeLine)
        {
            if (InHudString(caret)) ShowInputTokens(caret, report);
            return;
        }
        string prefix = document.GetText(start, caret - start);
        if (typing && (prefix.Length < 3 || char.IsDigit(prefix[0]) || includeLine)) return;

        int revision = ++completionRevision, generation = projectGeneration();
        var version = document.Version;
        var result = await Query("textDocument/completion", editor.TextArea.Caret.Line - 1, editor.TextArea.Caret.Column - 1, report);
        if (revision != completionRevision || lifetime.IsCancellationRequested || editor.IsReadOnly || caret != editor.CaretOffset ||
            editor.Document != document || document.Version != version || generation != projectGeneration() ||
            currentPath() != path || !editor.IsLoaded || !report && !editor.IsKeyboardFocusWithin) return;
        var choices = new List<ICompletionData>();
        if (result != null)
        {
            var data = result.Data;
            if (data.ValueKind == JsonValueKind.Object) data.TryGetProperty("items", out data);
            if (data.ValueKind == JsonValueKind.Array)
                choices.AddRange(data.EnumerateArray().Select(CompletionItem).OfType<Suggestion>());
        }
        if (!includeLine) AddHeaderCompletions(choices, start, prefix);
        OpenCompletion(choices, start, caret, prefix, typing);
    }

    private void OpenCompletion(List<ICompletionData> choices, int start, int caret, string prefix, bool typing)
    {
        if (choices.Count == 0) return;
        var window = new CompletionWindow(editor.TextArea) { StartOffset = start, EndOffset = caret, Width = 430, MaxHeight = 272 };
        window.Background = (Brush)editor.FindResource("Panel");
        window.Foreground = (Brush)editor.FindResource("Text");
        foreach (var choice in choices) window.CompletionList.CompletionData.Add(choice);
        active = window;
        explicitAcceptance = typing;
        window.Closed += (_, _) => { if (active == window) active = null; };
        window.Show();
        window.CompletionList.SelectItem(prefix);
    }

    internal async Task<ToolTip?> ShowHover(int line, int column)
    {
        if (activeRequest is not null) return null;
        int revision = ++hoverRevision;
        var result = await Query("textDocument/hover", line, column, report: false);
        if (hoverRevision != revision || result is null || result.Data.ValueKind != JsonValueKind.Object
            || !result.Data.TryGetProperty("contents", out var contents))
            return null;
        string? text = PayloadText(contents);
        if (string.IsNullOrWhiteSpace(text)) return null;
        return ShowTip(text, StringProperty(contents, "kind") == "markdown");
    }

    private ToolTip ShowTip(string text, bool markdown = false)
    {
        CloseHover();
        var view = new ScrollViewer
        {
            MaxWidth = Math.Min(markdown ? 600 : 460, SystemParameters.WorkArea.Width * .8),
            MaxHeight = Math.Min(500, SystemParameters.WorkArea.Height * .65),
            VerticalScrollBarVisibility = ScrollBarVisibility.Auto,
            HorizontalScrollBarVisibility = ScrollBarVisibility.Disabled,
            Content = markdown ? HoverContent(text) : new TextBlock { Text = text, TextWrapping = TextWrapping.Wrap }
        };
        tooltip = new ToolTip
        {
            PlacementTarget = editor, Placement = PlacementMode.Mouse,
            Background = (Brush)editor.FindResource("Panel"), Foreground = (Brush)editor.FindResource("Text"),
            BorderBrush = (Brush)editor.FindResource("Line"),
            Padding = new Thickness(10, 8, 10, 8), FontSize = 12.5, Content = view
        };
        tooltip.IsOpen = true;
        return tooltip;
    }

    internal async Task Jump(int line, int column)
    {
        active?.Close();
        DismissHover();
        if (currentPath() is not { } path || line < 0 || line >= editor.Document.LineCount) return;
        var source = editor.Document.GetText(editor.Document.GetLineByNumber(line + 1));
        if (source.TrimStart().StartsWith('#') && (GuestWorkspace.Source(path) || SdkHeaders.Is(path))
            && SdkHeaders.Include(source, path, sources().Select(f => f.Path)) is { } include)
        {
            Navigate(include, 1);
            return;
        }
        var result = await Query("textDocument/definition", line, column, report: true);
        if (result?.Definition is { } location) Navigate(location.Path, location.Line);
        else if (result is not null)
            status(T("Geen definitie gevonden in dit project of de SDK.", "No definition found in this project or the SDK."));
    }

    internal async Task<List<(string Name, int Line)>?> Outline(Func<bool> current)
    {
        // Wait for foreground requests without cancelling F12, completion or hover.
        // On rapid tab changes only the most recent request may start or retry.
        QueryResult? reply = null;
        for (int attempt = 0; attempt < 2; ++attempt)
        {
            while (current() && !lifetime.IsCancellationRequested && activeRequest != null)
                await Task.Delay(60);
            if (!current() || lifetime.IsCancellationRequested) return null;
            reply = await Query("textDocument/documentSymbol", 0, 0, false);
            if (reply != null || activeRequest == null) break;
        }
        if (reply is null || reply.Data.ValueKind!=JsonValueKind.Array) return null;
        var items=new List<(string,int)>();
        foreach (var row in reply.Data.EnumerateArray())
        {
            if (items.Count>=512) break;
            if (row.ValueKind!=JsonValueKind.Object || !row.TryGetProperty("name",out var name) ||
                name.ValueKind!=JsonValueKind.String || !row.TryGetProperty("location",out var location) ||
                location.ValueKind!=JsonValueKind.Object || !location.TryGetProperty("range",out var range) ||
                range.ValueKind!=JsonValueKind.Object || !range.TryGetProperty("start",out var start) ||
                start.ValueKind!=JsonValueKind.Object || !start.TryGetProperty("line",out var line) ||
                line.ValueKind!=JsonValueKind.Number || !line.TryGetInt32(out int index)) continue;
            index -= reply.LineOffset;
            if (index >= 0 && index < editor.Document.LineCount) items.Add((name.GetString()!,index+1));
        }
        return items;
    }

    private async Task<QueryResult?> Query(string method, int line, int column, bool report)
    {
        if (line < 0 || column < 0 || lifetime.IsCancellationRequested || currentPath() is not { } path) return null;
        activeRequest?.Cancel();
        using var request = CancellationTokenSource.CreateLinkedTokenSource(lifetime.Token);
        activeRequest = request;
        var document = editor.Document;
        string text = document.Text;
        int generation = projectGeneration();
        try
        {
            var executable = CppLanguageServer.Find(configuredTool());
            if (executable is null)
            {
                if (report) status(T("Kies clangd.exe via Instellingen → C++-taalserver.", "Choose clangd.exe in Settings → C++ language server."));
                return null;
            }
            var linked = checkout?.Invoke();
            var snapshot = linked is null
                ? sources().ToDictionary(file => file.Path, file => file.Source, StringComparer.OrdinalIgnoreCase) : null;
            if (snapshot is not null) snapshot[path] = text;
            await serial.WaitAsync(request.Token);
            try
            {
                using var timeout = CancellationTokenSource.CreateLinkedTokenSource(lifetime.Token);
                timeout.CancelAfter(TimeSpan.FromSeconds(10));
                if (server is not { IsAlive: true } || generation != serverGeneration || executable != serverExecutable
                    || linked != serverCheckout)
                {
                    server?.Dispose();
                    server = null;
                    var started = linked is { } location
                        ? await CppLanguageServer.StartCheckoutAsync(executable, location.Source, location.Build, timeout.Token)
                        : await CppLanguageServer.StartAsync(executable, timeout.Token);
                    if (lifetime.IsCancellationRequested)
                    {
                        started.Dispose();
                        return null;
                    }
                    started.Published += packet => QueueProblems(started, packet);
                    server = started;
                    serverGeneration = generation;
                    serverExecutable = executable;
                    serverCheckout = linked;
                }
                if (request.IsCancellationRequested) return null;
                if (snapshot is not null) await server.SyncAsync(snapshot, path, timeout.Token, method == "sync");
                else await server.SyncCheckoutAsync(path, text, timeout.Token, method == "sync");
                if (method == "sync") return null;
                using var query = CancellationTokenSource.CreateLinkedTokenSource(timeout.Token, request.Token);
                var result = await server.QueryAsync(method, path, line, column, query.Token);
                if (request.IsCancellationRequested || generation != projectGeneration() || currentPath() != path || checkout?.Invoke() != linked
                    || !ReferenceEquals(document, editor.Document) || document.Text != text) return null;
                return new QueryResult(result, method == "textDocument/definition" ? FindDefinition(server, result) : null, server.LineOffset);
            }
            catch (Exception issue) when (issue is IOException or InvalidDataException or InvalidOperationException or ArgumentException or JsonException
                or System.ComponentModel.Win32Exception or UnauthorizedAccessException
                || issue is OperationCanceledException && !request.IsCancellationRequested)
            {
                server?.Dispose();
                server = null;
                if (report) status(T($"C++-taalserver · {issue.Message}", $"C++ language server · {issue.Message}"));
                return null;
            }
            finally { serial.Release(); }
        }
        catch (OperationCanceledException) when (request.IsCancellationRequested) { return null; }
        finally { if (ReferenceEquals(activeRequest, request)) activeRequest = null; }
    }

    private void CloseHover()
    {
        if (tooltip is null) return;
        tooltip.IsOpen = false;
        tooltip = null;
    }

    private void DismissHover()
    {
        hoverRevision++;
        CloseHover();
    }

    private string T(string nl, string en) => english() ? en : nl;
    private static bool Identifier(char character) => char.IsLetterOrDigit(character) || character == '_';
    private static string? StringProperty(JsonElement data, string key) =>
        data.ValueKind == JsonValueKind.Object && data.TryGetProperty(key, out var value) && value.ValueKind == JsonValueKind.String
            ? value.GetString() : null;

    private static string? PayloadText(JsonElement value) =>
        value.ValueKind == JsonValueKind.String ? value.GetString() : StringProperty(value, "value");

    private static Suggestion? CompletionItem(JsonElement item)
    {
        if (StringProperty(item, "label")?.Trim() is not { Length: > 0 } label) return null;
        var name = StringProperty(item, "filterText") ?? label;
        var edit = item.TryGetProperty("textEdit", out var replacement) ? StringProperty(replacement, "newText") : null;
        var text = edit ?? StringProperty(item, "insertText") ?? name;
        var detail = StringProperty(item, "detail");
        var documentation = item.TryGetProperty("documentation", out var help) ? PayloadText(help) : null;
        return new Suggestion(name, text, label, string.Join("\n", new[] { detail, documentation }.OfType<string>()));
    }

    private static (string Path, int Line)? FindDefinition(CppLanguageServer server, JsonElement result)
    {
        foreach (var location in result.ValueKind == JsonValueKind.Array ? result.EnumerateArray().ToArray() : [result])
        {
            var uri = StringProperty(location, "uri") ?? StringProperty(location, "targetUri");
            if (uri is null || server.ProjectPath(uri) is not { } path) continue;
            var range = location.TryGetProperty("targetSelectionRange", out var selection) ? selection : location.GetProperty("range");
            return server.DefinitionLocation(path, range.GetProperty("start").GetProperty("line").GetInt32());
        }
        return null;
    }

    public void Dispose()
    {
        analysis.Stop();
        typingPause.Stop();
        active?.Close();
        lifetime.Cancel();
        server?.Dispose();
        server = null;
    }

    private sealed record QueryResult(JsonElement Data, (string Path, int Line)? Definition, int LineOffset);

    private sealed record Suggestion(string Text, string Value, string Label, string Details) : ICompletionData
    {
        public ImageSource? Image => null;
        public object Content => new TextBlock { Text = Label, MaxWidth = 370, TextTrimming = TextTrimming.CharacterEllipsis };
        public object Description => new TextBlock
        {
            Text = Label + (Details.Length > 0 ? "\n" + Details : ""), TextWrapping = TextWrapping.Wrap, MaxWidth = 430
        };
        public double Priority => 0;
        public void Complete(TextArea textArea, ISegment completionSegment, EventArgs insertionRequestEventArgs) =>
            textArea.Document.Replace(completionSegment, Value);
    }
}
