using ICSharpCode.AvalonEdit.Document;

namespace SlySdk.Native;

public partial class MainWindow
{
    private ITextSourceVersion? spliceIndexVersion;
    private SpliceSourceIndex spliceIndex = new();

    private CodeSymbol[] ReadSpliceSymbols(string query)
    {
        var document = CodeEditor.Document;
        if (!ReferenceEquals(spliceIndexVersion, document.Version))
        {
            spliceIndex = SpliceSourceIndex.Read(document.Text);
            spliceIndexVersion = document.Version;
        }
        return spliceIndex.Entries.Select(entry => new CodeSymbol(
                entry.Symbol is { } id ? $"sym{id}" : $"Module {entry.Module}", "",
                document.GetLineByOffset(entry.Offset).LineNumber, entry))
            .Where(item => item.Signature.Contains(query, StringComparison.OrdinalIgnoreCase)).ToArray();
    }

    private void ShowSpliceSymbolDetails(SpliceSourceIndex.Entry entry)
    {
        var document = CodeEditor.Document;
        var locations = spliceIndex.Locations(entry).ToArray();
        var count = locations.Length <= ScriptSearchLimit
            ? locations.Length.ToString()
            : T($"eerste {ScriptSearchLimit} van {locations.Length}", $"first {ScriptSearchLimit} of {locations.Length}");
        SymbolReferencesLabel.Text = entry.Symbol is null
            ? T($"Definities in module ({count})", $"Definitions in module ({count})")
            : T($"Vindplaatsen in module ({count})", $"Source occurrences in module ({count})");
        SymbolReferencesLabel.ToolTip = entry.Symbol is null ? null : T(
            "Vermeldingen van hetzelfde ID in deze module, inclusief bindingsposities en geciteerde data.",
            "Occurrences of the same ID in this module, including bindings and quoted data.");
        SymbolReferences.ItemsSource = locations.Take(ScriptSearchLimit).Select(offset =>
        {
            var line = document.GetLineByOffset(offset);
            var column = offset - line.Offset + 1;
            var preview = document.GetText(offset, line.EndOffset - offset).TrimEnd();
            return new SpliceOccurrence($"L{line.LineNumber}:{column} · {preview}", document.GetText(line).Trim(), offset);
        }).ToArray();
    }

    private void JumpSpliceLocation(int offset)
    {
        if (!IsSpliceDocument || offset >= CodeEditor.Document.TextLength) return;
        updatingSymbols = true;
        try
        {
            CodeEditor.CaretOffset = offset;
            CodeEditor.Focus();
            CodeEditor.TextArea.Caret.BringCaretToView();
        }
        finally { updatingSymbols = false; }
    }

    private sealed record SpliceOccurrence(string Label, string Value, int Offset);
}
