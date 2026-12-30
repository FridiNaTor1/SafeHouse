using System.Text.RegularExpressions;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Documents;
using System.Windows.Media;
using ICSharpCode.AvalonEdit.Document;
using ICSharpCode.AvalonEdit.Highlighting;
using ICSharpCode.AvalonEdit.Utils;

namespace SlySdk.Native;

internal sealed partial class CppEditorAssistance
{
    // clangd marks declarations with fences and types, names and arguments with
    // backticks. Render that subset as inert WPF text, including user comments.
    private FrameworkElement HoverContent(string markdown)
    {
        var rows = new StackPanel();
        Brush Ink(string key) => (Brush)editor.FindResource(key);
        var lines = markdown.ReplaceLineEndings("\n").Split('\n');
        bool gap = false;
        for (int i = 0; i < lines.Length; i++)
        {
            string line = lines[i].TrimEnd();
            if (line is "" or "---") { gap = true; continue; }
            var row = new TextBlock { TextWrapping = TextWrapping.Wrap };
            double top = rows.Children.Count == 0 ? 0 : gap ? 7 : 2;
            gap = false;

            if (line.StartsWith("```", StringComparison.Ordinal))
            {
                int first = ++i;
                while (i < lines.Length && lines[i].TrimEnd() != "```") i++;
                string code = string.Join("\n", lines, first, i - first);
                AddCode(row, code, line is "```cpp" or "```c" or "```c++");
                rows.Children.Add(new Border
                {
                    Background = Ink("Raised"), CornerRadius = new CornerRadius(4),
                    Padding = new Thickness(8, 6, 8, 6), Margin = new Thickness(0, top, 0, 0), Child = row
                });
                continue;
            }

            bool title = line.StartsWith("### ", StringComparison.Ordinal);
            bool header = line.StartsWith("provided by `", StringComparison.Ordinal);
            if (title)
            {
                line = line[4..];
                row.FontWeight = FontWeights.SemiBold;
                row.Foreground = Ink("Muted");
                int at = line.IndexOf('`');
                if (at > 0) line = KindLabel(line[..at].TrimEnd()) + "  " + line[at..];
            }
            else if (header)
            {
                line = "Header  " + line["provided by ".Length..];
                row.Foreground = Ink("Muted");
                top = 2;
            }
            else if (line == "Parameters:")
            {
                line = "Parameters";
                row.FontWeight = FontWeights.SemiBold;
                row.Foreground = Ink("Muted");
            }
            else if (line.StartsWith("- ", StringComparison.Ordinal))
            {
                row.Inlines.Add(new Run("•  ") { Foreground = Ink("AccentHover") });
                line = line[2..];
                top = 2;
            }
            else if (line.StartsWith("Value = `", StringComparison.Ordinal))
                line = T("Waarde", "Value") + line[5..];

            int offset = 0;
            foreach (Match token in Regex.Matches(line, @"\\([!-/:-@\[-`{-~])|`([^`]+)`", RegexOptions.NonBacktracking))
            {
                if (token.Index > offset) row.Inlines.Add(line[offset..token.Index]);
                if (token.Groups[1].Success) row.Inlines.Add(token.Groups[1].Value);
                else if (title || header)
                    row.Inlines.Add(new Run(token.Groups[2].Value)
                    {
                        FontFamily = editor.FontFamily, FontSize = title ? 15 : 13,
                        Foreground = title ? Ink("AccentHover") :
                            editor.SyntaxHighlighting?.GetNamedColor("Directive")?.Foreground?.GetBrush(null) ?? Ink("Text")
                    });
                else AddCode(row, token.Groups[2].Value, true);
                offset = token.Index + token.Length;
            }
            if (offset < line.Length) row.Inlines.Add(line[offset..]);
            row.Margin = new Thickness(0, top, 0, 0);
            rows.Children.Add(row);
        }
        return rows;
    }

    private string KindLabel(string kind) => kind switch
    {
        "static-method" => T("Statische methode", "Static method"),
        "instance-method" => T("Methode", "Method"),
        "function" => T("Functie", "Function"),
        "param" => "Parameter",
        "field" => T("Veld", "Field"),
        "variable" => T("Variabele", "Variable"),
        "class" => T("Klasse", "Class"),
        _ => kind
    };

    private void AddCode(TextBlock row, string code, bool cpp)
    {
        if (!cpp || editor.SyntaxHighlighting is not { } definition)
        {
            row.Inlines.Add(new Run(code) { FontFamily = editor.FontFamily });
            return;
        }
        var source = new TextDocument(code);
        using var highlighter = new DocumentHighlighter(source, definition);
        foreach (var run in DocumentPrinter.ConvertTextDocumentToRichText(source, highlighter).CreateRuns())
        {
            run.FontFamily = editor.FontFamily;
            run.FontSize = 13;
            row.Inlines.Add(run);
        }
    }
}
