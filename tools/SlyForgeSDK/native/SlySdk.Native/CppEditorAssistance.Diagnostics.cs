using System.Text.Json;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Threading;
using ICSharpCode.AvalonEdit.Document;
using ICSharpCode.AvalonEdit.Rendering;

namespace SlySdk.Native;

internal sealed partial class CppEditorAssistance
{
    internal sealed record Fix(string Title, int Start, int Length, string Text, string Include = "", int InsertAt = 0);
    internal sealed record Problem(int Start, int Length, int Severity, string Message, Fix? Correction = null);
    internal IReadOnlyList<Problem> Problems { get; private set; } = [];
    internal event Action? ProblemsChanged;
    internal bool CheckedByCompiler { get; private set; }
    private readonly DispatcherTimer analysis = new(DispatcherPriority.Background) { Interval = TimeSpan.FromMilliseconds(280) };
    private CppBrackets? brackets;
    private CppBrackets Index => brackets ??= new CppBrackets(editor.Text);
    internal (int At, int Mate)? Pair => currentPath() == null ? null : Index.AtCaret(editor.CaretOffset);
    private readonly Stack<(int Session, string Path, int Offset)> history = new();
    private readonly ContextMenu tools = new();
    private int lastProblem = -1;

    private void AttachTools()
    {
        editor.TextArea.TextView.BackgroundRenderers.Add(new CppMarks(this));
        editor.TextArea.Caret.PositionChanged += (_, _) =>
        {
            if (currentPath() != null) InvalidateMarks();
        };
        editor.Loaded += (_, _) => DocumentChanged();
        editor.PreviewKeyDown += (_, e) =>
        {
            if (currentPath() is null) return;
            var key = e.Key == Key.System ? e.SystemKey : e.Key;
            if (Keyboard.Modifiers == ModifierKeys.Alt && key == Key.Left && CanGoBack) Back();
            else if (Keyboard.Modifiers == ModifierKeys.Control && key == Key.OemCloseBrackets) Match();
            else if (Keyboard.Modifiers == ModifierKeys.Control && key == Key.OemPeriod) OfferFix();
            else if (key == Key.F8 && Keyboard.Modifiers is ModifierKeys.None or ModifierKeys.Shift)
                NextProblem(Keyboard.Modifiers == ModifierKeys.Shift);
            else return;
            e.Handled = true;
        };
        editor.TextArea.PreviewMouseRightButtonDown += (_, args) =>
        {
            if (currentPath() is null || editor.GetPositionFromPoint(args.GetPosition(editor)) is not { } target) return;
            int at = editor.Document.GetOffset(target.Location);
            if (editor.SelectionLength > 0 && at >= editor.SelectionStart && at < editor.SelectionStart + editor.SelectionLength) return;
            editor.Select(at, 0);
            editor.Focus();
        };
        tools.Opened += (_, _) => FillTools();
        tools.Closed += (_, _) =>
        {
            tools.ClearValue(ContextMenu.PlacementProperty);
            tools.ClearValue(ContextMenu.HorizontalOffsetProperty);
            tools.ClearValue(ContextMenu.VerticalOffsetProperty);
        };
        analysis.Tick += async (_, _) =>
        {
            analysis.Stop();
            if (currentPath() == null || lifetime.IsCancellationRequested || CheckedByCompiler || !editor.IsLoaded) return;
            if (activeRequest != null) { analysis.Start(); return; }
            await Query("sync", 0, 0, false);
        };
        AttachTyping();
    }

    internal void DocumentChanged()
    {
        analysis.Stop();
        brackets = null;
        if (closing.TryPeek(out var entry) && editor.Document != entry.Document) closing.Clear();
        var path = currentPath();
        if (path != null && editor.ContextMenu != tools) editor.ContextMenu = tools;
        else if (path == null && editor.ContextMenu == tools) editor.ClearValue(FrameworkElement.ContextMenuProperty);
        if (!CanGoBack) history.Clear();
        CheckedByCompiler = false;
        lastProblem = -1;
        Problems = [];
        InvalidateMarks();
        ProblemsChanged?.Invoke();
        if (path == null || lifetime.IsCancellationRequested) return;
        // Parse on the next dispatcher pass after AvalonEdit has replaced its document.
        if (editor.Document.TextLength <= 128 * 1024) ShowBracketErrors();
        analysis.Start();
    }

    private void ShowBracketErrors()
    {
        Problems = Index.Errors.Take(100).Select(e => new Problem(e.Offset, 1, 1, e.Message)).ToArray();
        if (Problems.Count > 0) ProblemsChanged?.Invoke();
    }

    private void InvalidateMarks() => editor.TextArea.TextView.InvalidateLayer(KnownLayer.Selection);

    private void QueueProblems(CppLanguageServer sender, JsonElement packet)
    {
        if (lifetime.IsCancellationRequested || editor.Dispatcher.HasShutdownStarted) return;
        editor.Dispatcher.InvokeAsync(() =>
        {
            if (lifetime.IsCancellationRequested || !ReferenceEquals(server, sender) || projectGeneration() != serverGeneration ||
                currentPath() is not { } path || StringProperty(packet, "uri") is not { } uri ||
                !Number(packet, "version", out int version) || !sender.IsCurrent(path, editor.Text, uri, version) ||
                !packet.TryGetProperty("diagnostics", out var items) || items.ValueKind != JsonValueKind.Array) return;
            var problems = new List<Problem>();
            HeaderContext? context = null;
            foreach (var row in items.EnumerateArray().Take(100))
            {
                if (!Range(row, out int start, out int length, sender.LineOffset) || StringProperty(row, "message") is not { } message ||
                    !Number(row, "severity", out int severity) || severity is not (1 or 2)) continue;
                var fix = editor.IsReadOnly ? null : ReadFix(row, uri);
                if (severity == 1 && !editor.IsReadOnly && GuestWorkspace.Source(path) &&
                    (message.Contains("undeclared", StringComparison.OrdinalIgnoreCase) ||
                     message.Contains("unknown type", StringComparison.OrdinalIgnoreCase) ||
                     message.Contains("no type named", StringComparison.OrdinalIgnoreCase) ||
                     message.Contains("no member named", StringComparison.OrdinalIgnoreCase)))
                {
                    var candidate = HeaderFix(start, context ??= HeaderOptions(), compilerDiagnostic: true);
                    // Prefer a missing declaration over a spelling guess by clangd.
                    if (fix == null || candidate is { Include.Length: > 0 } &&
                        editor.Document.GetText(candidate.Start, candidate.Length) == candidate.Text)
                        fix = candidate;
                }
                problems.Add(new(start, length, severity, message, fix));
            }
            // Clang understands conditional compilation. A complete parse supersedes
            // the immediate lexical hints, even when every reported issue disappeared.
            CheckedByCompiler = true;
            Problems = problems.OrderBy(p => p.Start).ThenBy(p => p.Severity).ToArray();
            lastProblem = -1;
            InvalidateMarks();
            ProblemsChanged?.Invoke();
            if (Problems.FirstOrDefault(p => p.Severity == 1 && p.Correction == null &&
                p.Message.Contains("no member named", StringComparison.OrdinalIgnoreCase)) is { } unknown)
                _ = SuggestMember(unknown);
        }, DispatcherPriority.Background);
    }

    // Ask clangd at the member access operator. Asking after a misspelt
    // identifier can filter out the exact candidate we need. Only propose a
    // unique one-edit match, never a guess based on unrelated project names.
    private async Task SuggestMember(Problem problem)
    {
        if (editor.IsReadOnly || problem.Length is < 2 or > 64 || problem.Start < 1 ||
            editor.Document.GetCharAt(problem.Start - 1) is not ('.' or '>' or ':')) return;
        var word = editor.Document.GetText(problem.Start, problem.Length);
        if (!word.All(Identifier)) return;
        bool Current() => Problems.Any(p => ReferenceEquals(p, problem)) && !lifetime.IsCancellationRequested;
        while (Current() && activeRequest != null) await Task.Delay(60);
        if (!Current()) return;
        var position = editor.Document.GetLocation(problem.Start);
        var result = await Query("textDocument/completion", position.Line - 1, position.Column - 1, false);
        if (!Current() || result == null) return;
        var data = result.Data;
        if (data.ValueKind == JsonValueKind.Object && !data.TryGetProperty("items", out data)) return;
        if (data.ValueKind != JsonValueKind.Array) return;
        var options = data.EnumerateArray().Select(CompletionItem).OfType<Suggestion>()
            .Select(s => s.Text).Where(candidate => candidate.All(Identifier) && OneEdit(word, candidate))
            .Distinct(StringComparer.Ordinal).Take(2).ToArray();
        if (options.Length != 1) return;
        var title = T($"Vervang {word} door {options[0]}", $"Replace {word} with {options[0]}");
        var replacement = problem with
        {
            Message = problem.Message + T($" · Bedoel je {options[0]}?", $" · Did you mean {options[0]}?"),
            Correction = new Fix(title, problem.Start, problem.Length, options[0])
        };
        Problems = Problems.Select(p => ReferenceEquals(p, problem) ? replacement : p).ToArray();
        ProblemsChanged?.Invoke();
    }

    private static bool OneEdit(string word, string other)
    {
        if (other.Length < word.Length) (word, other) = (other, word);
        if (other.Length > word.Length + 1 || word == other) return false;
        int i = 0;
        while (i < word.Length && word[i] == other[i]) i++;
        if (word.Length < other.Length) return word.AsSpan(i).SequenceEqual(other.AsSpan(i + 1));
        if (word.AsSpan(i + 1).SequenceEqual(other.AsSpan(i + 1))) return true;
        return i + 1 < word.Length && word[i] == other[i + 1] && word[i + 1] == other[i]
            && word.AsSpan(i + 2).SequenceEqual(other.AsSpan(i + 2));
    }

    private static bool Number(JsonElement node, string key, out int n)
    {
        n = -1;
        return node.ValueKind == JsonValueKind.Object && node.TryGetProperty(key, out var item) &&
            item.ValueKind == JsonValueKind.Number && item.TryGetInt32(out n);
    }

    private bool Range(JsonElement row, out int start, out int length, int lineOffset = 0)
    {
        start = length = 0;
        if (row.ValueKind != JsonValueKind.Object || !row.TryGetProperty("range", out var range) ||
            range.ValueKind != JsonValueKind.Object || !Point(range, "start", out start) ||
            !Point(range, "end", out int end) || end < start) return false;
        length = end - start;
        return true;

        bool Point(JsonElement range, string key, out int offset)
        {
            offset = 0;
            if (!range.TryGetProperty(key, out var pos) || !Number(pos, "line", out int line) || !Number(pos, "character", out int col)
                || line < lineOffset || line - lineOffset >= editor.Document.LineCount || col < 0) return false;
            var source = editor.Document.GetLineByNumber(line - lineOffset + 1);
            if (col > source.Length) return false;
            offset = source.Offset + col;
            return true;
        }
    }

    private Fix? ReadFix(JsonElement row, string uri)
    {
        // An explicit choice can apply a single edit to this buffer only. Never run
        // commands, write files, or apply a subset of a multi-document operation.
        if (!row.TryGetProperty("codeActions", out var actions) || actions.ValueKind != JsonValueKind.Array) return null;
        foreach (var action in actions.EnumerateArray())
        {
            if (StringProperty(action, "kind") != "quickfix" || StringProperty(action, "title") is not { } title ||
                action.TryGetProperty("command", out _) || !action.TryGetProperty("edit", out var edit) ||
                edit.ValueKind != JsonValueKind.Object || edit.EnumerateObject().Count() != 1 ||
                !edit.TryGetProperty("changes", out var changes) || changes.ValueKind != JsonValueKind.Object ||
                changes.EnumerateObject().Count() != 1 || !changes.TryGetProperty(uri, out var edits) ||
                edits.ValueKind != JsonValueKind.Array || edits.GetArrayLength() != 1 ||
                !Range(edits[0], out int start, out int length) || StringProperty(edits[0], "newText") is not { } text) continue;
            return new Fix(title, start, length, text);
        }
        return null;
    }

    internal Problem? ActiveProblem
    {
        get
        {
            if (Problems.Count == 0) return null;
            if (lastProblem >= 0 && lastProblem < Problems.Count && editor.CaretOffset == Problems[lastProblem].Start)
                return Problems[lastProblem];
            return Problems.FirstOrDefault(p => p.Severity == 1) ?? Problems[0];
        }
    }

    private Problem? At(int offset) =>
        Problems.FirstOrDefault(p => p.Start <= offset && offset <= p.Start + p.Length) ??
        Problems.Where(p => editor.Document.GetLineByOffset(p.Start).LineNumber == editor.Document.GetLineByOffset(offset).LineNumber)
            .MinBy(p => Math.Abs(p.Start - offset));

    private bool ShowProblem(int line, int column)
    {
        if (line > editor.Document.LineCount || At(editor.Document.GetOffset(line, column)) is not { } issue) return false;
        DismissHover();
        ShowTip(issue.Message + (issue.Correction is { } fix ? "\nCtrl+.  " + fix.Title : ""));
        return true;
    }

    internal void NextProblem(bool previous = false)
    {
        if (Problems.Count == 0) return;
        if (lastProblem < 0) lastProblem = previous ? Problems.Count - 1 : 0;
        else lastProblem = (lastProblem + (previous ? -1 : 1) + Problems.Count) % Problems.Count;
        var issue = Problems[lastProblem];
        Move(issue.Start);
        ProblemsChanged?.Invoke();
        ShowTip(issue.Message + (issue.Correction is { } fix ? "\nCtrl+.  " + fix.Title : ""));
    }

    private void Move(int position)
    {
        editor.Select(Math.Clamp(position, 0, editor.Document.TextLength), 0);
        editor.TextArea.Caret.BringCaretToView();
        editor.Focus();
    }

    private bool CanGoBack => history.TryPeek(out var entry) && entry.Session == projectGeneration();

    private void Navigate(string target, int line)
    {
        if (currentPath() is not { } source) return;
        history.Push((projectGeneration(), source, editor.CaretOffset));
        goToDefinition(target, line);
    }

    internal void Back()
    {
        if (!CanGoBack) return;
        var entry = history.Pop();
        goToDefinition(entry.Path, 1);
        if (currentPath() == entry.Path) Move(entry.Offset);
    }

    internal void Match()
    {
        if (Pair is { Mate: >= 0 } pair) Move(pair.Mate + 1);
    }

    internal void ApplyFix(Problem issue)
    {
        if (editor.IsReadOnly || issue.Correction is not { } fix || !Problems.Any(p => ReferenceEquals(p, issue))) return;
        ApplyCorrection(fix);
    }

    private void ApplyCorrection(Fix fix)
    {
        if (editor.IsReadOnly || currentPath() == null || lifetime.IsCancellationRequested) return;
        var doc = editor.Document;
        using (doc.RunUpdate())
        {
            if (doc.GetText(fix.Start, fix.Length) != fix.Text)
                doc.Replace(fix.Start, fix.Length, fix.Text);
            if (fix.Include.Length > 0) doc.Insert(fix.InsertAt, fix.Include);
        }
        Move(fix.Start + fix.Text.Length + fix.Include.Length);
    }

    internal void CopyProblem(Problem issue)
    {
        if (currentPath() is not { } path || !Problems.Any(p => ReferenceEquals(p, issue))) return;
        var where = editor.Document.GetLocation(issue.Start);
        var level = issue.Severity == 1 ? T("Fout", "Error") : T("Waarschuwing", "Warning");
        copyText($"C++  [{level}]  {path}:{where.Line}:{where.Column}  {issue.Message}");
    }

    internal void OfferFix()
    {
        if (currentPath() == null) return;
        active?.Close();
        DismissHover();
        if (InHudString(editor.CaretOffset)) { _ = ShowCompletion(true); return; }
        if (editor.IsReadOnly || At(editor.CaretOffset) is { Correction: not null } ||
            HeaderFix(editor.CaretOffset, HeaderOptions()) != null)
        {
            tools.PlacementTarget = editor;
            tools.Placement = System.Windows.Controls.Primitives.PlacementMode.RelativePoint;
            tools.HorizontalOffset = Math.Max(0, editor.TextArea.Caret.CalculateCaretRectangle().X - editor.HorizontalOffset);
            tools.VerticalOffset = Math.Max(0, editor.TextArea.Caret.CalculateCaretRectangle().Bottom - editor.VerticalOffset);
            tools.IsOpen = true;
        }
        else _ = ShowCompletion(true);
    }

    internal void FillTools()
    {
        tools.Items.Clear();
        void Item(string label, string keys, Action handler, bool enabled = true)
        {
            var item = new MenuItem { Header = label, InputGestureText = keys, IsEnabled = enabled };
            item.Click += (_, _) => handler();
            tools.Items.Add(item);
        }
        bool hudString = InHudString(editor.CaretOffset);
        if (hudString)
            Item(T("HUD-knop invoegen", "Insert HUD button"), "Ctrl+Space", () => _ = ShowCompletion(true));
        var problem = At(editor.CaretOffset);
        var suggestion = HeaderFix(editor.CaretOffset, HeaderOptions());
        void AddFix(Fix fix, Action action)
        {
            // AccessText treats underscores in C identifiers as keyboard mnemonics.
            Item(T("Herstel", "Fix") + " · " + fix.Title.Replace("_", "__"), "Ctrl+.", action);
        }
        if (suggestion != null && suggestion != problem?.Correction)
        {
            var document = editor.Document;
            var version = document.Version;
            var path = currentPath();
            int session = projectGeneration();
            AddFix(suggestion, () =>
            {
                if (session == projectGeneration() && path == currentPath() && editor.Document == document &&
                    version == document.Version && HeaderFix(suggestion.Start, HeaderOptions()) == suggestion)
                    ApplyCorrection(suggestion);
            });
        }
        if (problem != null)
        {
            if (problem.Correction is { } fix && !editor.IsReadOnly) AddFix(fix, () => ApplyFix(problem));
            Item(T("Melding kopiëren", "Copy diagnostic"), "", () => CopyProblem(problem));
        }
        var caret = editor.TextArea.Caret;
        int line = caret.Line - 1, column = caret.Column - 1;
        string row = editor.Document.GetText(editor.Document.GetLineByNumber(line + 1));
        Item(row.TrimStart().StartsWith("#include", StringComparison.Ordinal) ? T("Open header", "Open header")
            : T("Ga naar definitie", "Go to definition"), "F12", () => _ = Jump(line, column));
        if (CanGoBack) Item(T("Terug", "Go back"), "Alt+←", Back);
        if (Pair is { Mate: >= 0 }) Item(T("Naar bijbehorend haakje", "Go to matching bracket"), "Ctrl+]", Match);
        if (Problems.Count != 0) Item(T("Volgend probleem", "Next problem"), "F8", () => NextProblem());
        if (!editor.IsReadOnly && !hudString)
            Item(T("Codevoorstellen", "Show suggestions"), "Ctrl+Space", () => _ = ShowCompletion(true));
        tools.Items.Add(new Separator());
        void Edit(string label, RoutedUICommand action, string key) =>
            Item(label, key, () => action.Execute(null, editor.TextArea), action.CanExecute(null, editor.TextArea));
        if (!editor.IsReadOnly)
        {
            Edit(T("Ongedaan maken", "Undo"), ApplicationCommands.Undo, "Ctrl+Z");
            Edit(T("Opnieuw", "Redo"), ApplicationCommands.Redo, "Ctrl+Y");
            Edit(T("Knippen", "Cut"), ApplicationCommands.Cut, "Ctrl+X");
        }
        Edit(T("Kopiëren", "Copy"), ApplicationCommands.Copy, "Ctrl+C");
        if (!editor.IsReadOnly) Edit(T("Plakken", "Paste"), ApplicationCommands.Paste, "Ctrl+V");
        Edit(T("Alles selecteren", "Select all"), ApplicationCommands.SelectAll, "Ctrl+A");
    }
}
