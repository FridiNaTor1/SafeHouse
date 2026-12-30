using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;

namespace SlySdk.Native;

public partial class MainWindow
{
    private Button? spliceCppButton;

    private void UpdateSpliceCppAction()
    {
        if (spliceCppButton == null)
        {
            spliceCppButton = new Button
            {
                Style = (Style)FindResource("Primary"), Margin = new Thickness(0,0,3,0),
                Padding = new Thickness(7,2,7,2)
            };
            AutomationProperties.SetAutomationId(spliceCppButton, "SpliceToCpp");
            spliceCppButton.Click += (_, _) => Try(() => ConvertSplicePart());
            ScriptActions.Children.Insert(ScriptActions.Children.IndexOf(SpliceCheckButton) + 1, spliceCppButton);
        }
        spliceCppButton.Content = T("Naar C++…", "Convert to C++…");
        spliceCppButton.ToolTip = T("Selecteer Splice-code of kies een definitie. Bekijk de C++-code en voeg die toe aan je project.",
            "Select Splice code or choose a definition. Preview the C++ code and add it to your project.");
        spliceCppButton.Visibility = current == "scripts" && IsSpliceDocument ? Visibility.Visible : Visibility.Collapsed;
        spliceCppButton.IsEnabled = !checkingSplice;
    }

    private void ConvertSplicePart(int? mission = null, int? task = null)
    {
        if (checkingSplice || current != "scripts" || !IsSpliceDocument ||
            project is not { } archive || sourcePath is not { } path) return;
        var document = CodeEditor.Document;
        var version = document.Version;
        var text = document.Text;
        int length = mission != null ? 0 : CodeEditor.SelectionLength;
        if (length > 0 && CodeEditor.TextArea.Selection is ICSharpCode.AvalonEdit.Editing.RectangleSelection)
            throw new InvalidOperationException(T("Selecteer één aaneengesloten stuk Splice-code.",
                "Select a single continuous block of Splice code."));
        int start = length > 0 ? CodeEditor.SelectionStart : CodeEditor.CaretOffset;
        var index = ReferenceEquals(spliceIndexVersion, version) ? spliceIndex : SpliceSourceIndex.Read(text);
        var dialog = new SpliceCppWindow(path, document, index, start, length, IsGuestProject, settings.Language != "en", mission, task)
        {
            Owner = this, ShowActivated = ShowActivated
        };
        dialog.Original.SyntaxHighlighting = splice;
        dialog.Generated.SyntaxHighlighting = cppHighlighting;
        if (dialog.ShowDialog() != true || dialog.Result is not { Code.Length: > 0 } result) return;
        if (project != archive || current != "scripts" || sourcePath != path ||
            CodeEditor.Document != document || !ReferenceEquals(document.Version, version))
            throw new InvalidOperationException(T("De Splice-bron is gewijzigd. Open de omzetting opnieuw.",
                "The Splice source changed. Open the converter again."));

        // Reopening an unchanged conversion must not duplicate it or overwrite an edited version.
        string folder = IsGuestProject ? "include/" : "native/";
        var stem = "splice_" + SafeName(result.Identifier);
        var existing = archive.Entries.Keys.FirstOrDefault(name =>
            name.StartsWith(folder + stem, StringComparison.OrdinalIgnoreCase) &&
            name.EndsWith(".hpp", StringComparison.OrdinalIgnoreCase) && archive.ReadText(name) == result.Code);
        if (existing != null) OpenText(existing);
        else AddProjectSource(stem, ".hpp", result.Code);
        CodeEditor.Focus();
        Log(existing == null
            ? ShortcutTip($"C++ toegevoegd aan {sourcePath}. Bewaar het project met Ctrl+S.",
                $"C++ added to {sourcePath}. Save the project with Ctrl+S.")
            : T($"Bestaande C++-code geopend · {existing}", $"Opened existing C++ code · {existing}"));
    }
}
