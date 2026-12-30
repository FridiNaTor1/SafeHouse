using System.IO;
using System.Windows.Automation;
using System.Windows.Input;

namespace SlySdk.Native;

public partial class MainWindow
{
    private CppEditorAssistance? assistance;
    private CppEditorAssistance.Problem? displayedCppIssue;
    private void InitializeCppAssistance()
    {
        assistance = new CppEditorAssistance(CodeEditor,
            () => current == "scripts" && sourcePath is { } path && (IsNativeSource(path) || IsCheckoutSource(path) || SdkHeaders.Is(path)) ? path : null,
            () => project is { } archive
                ? ProjectScriptPaths().Where(IsNativeSource).Select(path => (path, archive.ReadText(path))) : [],
            () => projectSession, () => settings.ClangdPath,
            (path, line) => Try(() => { OpenText(path); if (sourcePath == path) EditorJump(line); }),
            message => Log(message), () => settings.Language == "en", OutputPane.CopyPlainText, checkout: CurrentCppCheckout);
        assistance.ProblemsChanged += ShowCppProblems;
        Closed += (_, _) => assistance.Dispose();
    }

    private void OpenIdeActions()
    {
        if (current != "scripts" || sourcePath is not { } path ||
            !(IsNativeSource(path) || IsCheckoutSource(path) || SdkHeaders.Is(path)))
        {
            Log(T("Open eerst een C- of C++-bestand.", "Open a C or C++ file first."));
            return;
        }
        CodeEditor.Focus();
        assistance?.OfferFix();
    }

    private void NextCppIssue(object sender, System.Windows.RoutedEventArgs e) => assistance?.NextProblem();

    private void CopyCppIssue(object sender, System.Windows.RoutedEventArgs e)
    {
        if (displayedCppIssue is { } problem) assistance?.CopyProblem(problem);
    }

    private void CopyCppIssueWithKeyboard(object sender, KeyEventArgs e)
    {
        if (e.Key != Key.C || Keyboard.Modifiers != ModifierKeys.Control || CppIssue.SelectionLength > 0) return;
        CopyCppIssue(sender, e);
        e.Handled = true;
    }

    private void FixCppIssue(object sender, System.Windows.RoutedEventArgs e)
    {
        if (displayedCppIssue is { } problem) assistance?.ApplyFix(problem);
    }

    private void ShowCppProblems()
    {
        if (assistance?.ActiveProblem is not { } issue || current != "scripts")
        {
            displayedCppIssue = null;
            OutputPane.SetLiveProblems([]);
            CppIssuePanel.Visibility = System.Windows.Visibility.Collapsed;
            return;
        }
        displayedCppIssue = issue;
        OutputPane.SetLiveProblems(assistance.Problems.Select(p =>
        {
            var position = CodeEditor.Document.GetLocation(p.Start);
            return (new OutputLocation(sourcePath!, position.Line, projectSession, position.Column),
                p.Message, p.Severity == 1 ? OutputLevel.Error : OutputLevel.Warning);
        }).ToArray());
        var where = CodeEditor.Document.GetLocation(issue.Start);
        int count = assistance.Problems.Count;
        var label = issue.Severity == 1 ? T("Fout", "Error") : T("Waarschuwing", "Warning");
        CppIssue.Text = $"{label} · {where.Line},{where.Column}  {issue.Message.ReplaceLineEndings(" ")}" +
            (issue.Correction is { Include.Length: > 0 } fix ? "\n" + fix.Title : "");
        CppCopyIssue.ToolTip = T("Melding kopiëren met bestand, regel en kolom", "Copy diagnostic with file, line and column");
        AutomationProperties.SetName(CppCopyIssue, T("Melding kopiëren", "Copy diagnostic"));
        CppIssuePanel.BorderBrush = issue.Severity == 1 ? System.Windows.Media.Brushes.Salmon : System.Windows.Media.Brushes.Gold;
        CppFixIssue.Visibility = issue.Correction == null ? System.Windows.Visibility.Collapsed : System.Windows.Visibility.Visible;
        CppFixIssue.Content = T("Herstel", "Fix") + " · Ctrl+.";
        CppFixIssue.ToolTip = issue.Correction?.Title;
        CppNextIssue.Content = count == 1 ? T("Ga naar · F8", "Go to · F8") : T($"Volgende ({count}) · F8", $"Next ({count}) · F8");
        CppNextIssue.ToolTip = T("Naar fout of waarschuwing. Shift+F8 gaat terug. Ctrl+. toont een voorgestelde correctie.",
            "Go to the issue. Shift+F8 goes back. Ctrl+. shows a suggested correction.");
        CppIssuePanel.Visibility = System.Windows.Visibility.Visible;
    }

    private void ChooseCppLanguageServer()
    {
        if (OpenFile(T("Kies clangd.exe", "Choose clangd.exe"), "Clang language server|clangd.exe") is not { } executable)
            return;
        if (!string.Equals(Path.GetFileName(executable), "clangd.exe", StringComparison.OrdinalIgnoreCase))
        {
            Log(T("Selecteer het programma clangd.exe.", "Select the clangd.exe application."));
            return;
        }
        settings.ClangdPath = Path.GetFullPath(executable);
        WriteSettings();
        Log(T($"C++-taalserver ingesteld · {executable}", $"C++ language server configured · {executable}"));
    }
}
