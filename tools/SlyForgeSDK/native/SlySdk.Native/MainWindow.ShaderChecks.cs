using System.Text.RegularExpressions;
using System.Windows;
using System.Windows.Controls;

namespace SlySdk.Native;

public partial class MainWindow
{
    private CancellationTokenSource? shaderCheck;
    private string? shaderError;
    private bool shaderPassed;

    private void UpdateShaderFeedback()
    {
        if (shaderLink != null) UpdateShaderTest();
        bool busy = shaderCheck != null;
        CheckShaderButton.IsEnabled = IsGuestProject;
        CheckShaderButton.Content = busy ? T("Annuleren", "Cancel") : T("GLSL controleren", "Check GLSL");
        CheckShaderButton.ToolTip = busy ? T("Stop de controle.", "Stop checking.") :
            T("Ctrl+Enter · SafeHouse controleert de bronnen en compileert de GLSL voor Vulkan.",
              "Ctrl+Enter · SafeHouse checks the sources and compiles GLSL for Vulkan.");
        ShaderDiagnostics.Children.Clear();
        ShaderFeedback.Foreground = ShaderBrush(busy ? "AccentHover" : shaderError != null ? "Failure" : shaderPassed ? "Good" : "Muted");
        ShaderFeedback.Text = busy ? T("Vulkan GLSL 450 controleren…", "Checking Vulkan GLSL 450…") :
            shaderError != null ? ExplainShaderIssue(shaderError) :
            shaderPassed ? T("Vulkan GLSL 450 → SPIR-V geslaagd. Test de renderer in de game.",
                "Vulkan GLSL 450 → SPIR-V passed. Test the renderer in game.") :
            T("GLSL nog niet gecontroleerd · Vulkan 450", "GLSL not checked yet · Vulkan 450");
        ShaderFeedback.ToolTip = shaderError;
        if (shaderError == null) return;
        foreach (Match location in ShaderLocations.Matches(shaderError).Cast<Match>().Take(40))
        {
            var diagnostic = new Button {
                Content = new TextBlock { Text = location.Value.Trim(), TextWrapping = TextWrapping.Wrap },
                HorizontalContentAlignment = HorizontalAlignment.Stretch, ToolTip = shaderError,
                Margin = new Thickness(0, 0, 0, 3), Padding = new Thickness(6, 3, 6, 3) };
            diagnostic.Click += (_, _) => Try(() => GoToShaderIssue(location));
            ShaderDiagnostics.Children.Add(diagnostic);
        }
    }

    private static readonly Regex ShaderLocations = new(
        @"(?:^|\s)(?:src[/\\])?(screen\.vert|common\.glsl|post\.frag|pipeline\.json|lib/[a-z][a-z0-9_]{0,31}\.glsl):(\d+)(?::(\d+))?(?=:|\s|$)[^\r\n]*",
        RegexOptions.CultureInvariant);

    private string ExplainShaderIssue(string text)
    {
        if (text.Contains("cannot check v2 pipelines", StringComparison.OrdinalIgnoreCase))
            return T("De gebundelde runtime kan v2 nog niet controleren. Het project kan worden opgeslagen.",
                "The bundled runtime cannot check v2 yet. You can still save the project.");
        if (text.Contains("loop", StringComparison.OrdinalIgnoreCase) && HasShaderLibraries())
            return T("Gebruik een vaste bovengrens van 1 t/m 8. Ook geneste lussen en functieaanroepen tellen mee.",
                "Use a literal bound of 1–8. Nested loops and function calls also count toward the budget.");
        if (text.Contains("loop", StringComparison.OrdinalIgnoreCase))
            return T("Eén lus per fase met een vaste grens van 1 t/m 8. common.glsl en post.frag delen die lus. Probeer Lantaarn.",
                     "One loop per stage with a literal bound of 1–8. common.glsl and post.frag share that allowance. Try Lantern.");
        if (text.Contains("16 KiB", StringComparison.OrdinalIgnoreCase))
            return T("Maximaal 16 KiB UTF-8 per bestand, inclusief eventuele BOM.", "Maximum 16 KiB UTF-8 per file, including any BOM.");
        if (text.Contains("64 KiB", StringComparison.OrdinalIgnoreCase))
            return T("De shadergegevens overschrijden samen de pakketlimiet van 64 KiB.", "The encoded pack exceeds the 64 KiB section limit.");
        if (ShaderLocations.IsMatch(text)) return T("Kies een melding om naar de bron te gaan.", "Select a diagnostic to jump to the source.");
        return text.Trim();
    }

    private void GoToShaderIssue(Match match, bool interactive = true)
    {
        if (GuestShaderPipeline.ValidLibraryName(match.Groups[1].Value))
        {
            if (interactive && int.TryParse(match.Groups[2].Value, out var rowNumber))
                OpenShaderLibraries(match.Groups[1].Value, rowNumber,
                    int.TryParse(match.Groups[3].Value, out var colNumber) ? colNumber : 1);
            return;
        }
        string path = "src/" + match.Groups[1].Value;
        if (project?.Entries.ContainsKey(path) != true || !int.TryParse(match.Groups[2].Value, out int line)) return;
        OpenText(path);
        if (!ShaderEditing || sourcePath != path) return;
        RevealShaderCode();
        EditorJump(line);
        if (int.TryParse(match.Groups[3].Value, out int column) && column > 0)
        {
            var row = CodeEditor.Document.GetLineByNumber(CodeEditor.TextArea.Caret.Line);
            CodeEditor.CaretOffset = row.Offset + Math.Min(column - 1, row.Length);
            CodeEditor.TextArea.Caret.BringCaretToView();
        }
    }

    private void ReportShaderError(string message)
    {
        shaderPassed = false;
        shaderError = message;
        if (ShaderLocations.Match(message) is { Success: true } match) GoToShaderIssue(match, interactive: false);
        if (ShaderEditing) UpdateShaderFeedback();
    }

    private void CancelShaderCheck()
    {
        var pending = shaderCheck;
        shaderCheck = null;
        pending?.Cancel();
    }

    private async void CheckShaderClick(object sender, RoutedEventArgs e)
    {
        if (shaderCheck != null)
        {
            CancelShaderCheck();
            shaderError = T("Controle geannuleerd.", "Check cancelled.");
            UpdateShaderFeedback();
            return;
        }
        await CheckShaderSources();
    }

    private async Task<bool> CheckShaderSources(bool portableCopy = false, ProjectArchive? liveSource = null)
    {
        if (!ShaderEditing || project is not { } p) return false;
        if (portableCopy && !ShaderCopy.IsEnabled) return false;
        CancelShaderCheck();
        using var request = new CancellationTokenSource();
        shaderCheck = request;
        shaderPassed = false;
        shaderError = null;
        UpdateShaderFeedback();
        var copy = liveSource ?? p.Snapshot();
        if (portableCopy) copy.Entries.Remove(GuestShaders.Pipeline);
        bool Current() => shaderCheck == request && project == p && ShaderEditing;
        try
        {
            await GuestShaders.Check(copy, request.Token);
            if (!Current()) return false;
            shaderPassed = !portableCopy;
            return true;
        }
        catch (Exception issue)
        {
            if (!Current()) return false;
            var text = issue switch {
                TimeoutException => T("De GLSL-controle duurde langer dan 25 seconden.", "The GLSL check exceeded 25 seconds."),
                OperationCanceledException => T("Controle geannuleerd.", "Check cancelled."),
                _ => issue.Message };
            LogBuild(text, OutputLevel.Error);
            ReportShaderError(text);
            return false;
        }
        finally
        {
            if (Current())
            {
                shaderCheck = null;
                UpdateShaderFeedback();
                if (shaderPassed) LogBuild(ShaderFeedback.Text);
            }
            else if (shaderCheck == request) shaderCheck = null;
        }
    }
}
