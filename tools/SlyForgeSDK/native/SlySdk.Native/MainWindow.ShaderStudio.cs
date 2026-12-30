using System.IO;
using System.Text;
using System.Text.RegularExpressions;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;

namespace SlySdk.Native;

public partial class MainWindow
{
    private bool checkingShader;

    private void ShowShaderBar(bool visible)
    {
        ShaderBar.Visibility = visible ? Visibility.Visible : Visibility.Collapsed;
        ScriptToolbar.Visibility = visible ? Visibility.Collapsed : Visibility.Visible;
        if (!visible) return;
        CheckShaderButton.Content = T("GLSL controleren", "Check GLSL");
        CheckShaderButton.ToolTip = T("Controleer de drie bestanden met de Vulkan-compiler van SafeHouse.",
            "Validate all three files with the SafeHouse Vulkan compiler.");
        ShaderExamplesButton.Content = T("Voorbeelden ▾", "Examples ▾");
        ShaderHelpButton.Content = T("Functies ▾", "Functions ▾");
        ClearShaderStatus();
    }

    private void ClearShaderStatus()
    {
        int n = Encoding.UTF8.GetByteCount(CodeEditor.Text);
        ShaderSize.Text = $"{n:N0} / 16 384 B";
        ShaderFeedback.Text = sourcePath switch {
            GuestShaders.Vertex => T("sfVertex geeft de UV-coördinaten van de schermdriehoek terug.",
                "sfVertex returns the UV coordinates of the screen triangle."),
            GuestShaders.Common => T("Definieer hier de hulpfuncties voor post.frag.", "Define helpers for post.frag here."),
            _ => T("Test met F5 · SafeHouse → Shaders → Studio Look",
                "Test with F5 · SafeHouse → Shaders → Studio Look")
        };
        ShaderFeedback.ToolTip = null;
    }

    private void ReportShaderError(string message)
    {
        var match = Regex.Match(message, @"(?:^|\s)(?:src/)?(screen\.vert|common\.glsl|post\.frag):(\d+):[^\r\n]*");
        if (match.Success && int.TryParse(match.Groups[2].Value, out var line))
        {
            string path = "src/" + match.Groups[1].Value;
            if (project?.Entries.ContainsKey(path) == true)
            {
                OpenText(path);
                EditorJump(line);
            }
        }
        var detail = match.Success ? match.Value.Trim() : message.Trim().Split('\n').Last().Trim();
        ShaderFeedback.Text = detail.Length <= 165 ? detail : detail[..164] + "…";
        ShaderFeedback.ToolTip = message;
    }

    private async void CheckShaderClick(object sender, RoutedEventArgs e)
    {
        if (checkingShader || project is not { } currentProject || !IsGuestProject || !GuestShaders.Source(sourcePath)) return;
        var revision = guestRevision;
        bool Current() => project == currentProject && guestRevision == revision && GuestShaders.Source(sourcePath);
        CheckShaderButton.IsEnabled = false;
        checkingShader = true;
        ShaderFeedback.Text = T("Drie shaderbestanden controleren…", "Checking all three shader files…");
        try {
            await GuestShaders.Check(currentProject.Snapshot(), CancellationToken.None);
            if (Current())
            {
                ShaderFeedback.Text = T("GLSL geldig voor Vulkan. Test het resultaat met F5.",
                    "GLSL passed the Vulkan check. Press F5 to test the result.");
                ShaderFeedback.ToolTip = null;
                LogBuild(ShaderFeedback.Text);
            }
        }
        catch (Exception error) {
            if (!Current()) return;
            var text = error is OperationCanceledException
                ? T("De GLSL-controle duurde te lang.", "The GLSL check timed out.") : error.Message;
            LogBuild(text, OutputLevel.Error);
            ReportShaderError(text);
        }
        finally { checkingShader = false; CheckShaderButton.IsEnabled = true; }
    }

    private void ShaderExamples(object sender, RoutedEventArgs e)
    {
        var menu = new ContextMenu { PlacementTarget = ShaderExamplesButton, Placement = PlacementMode.Bottom };
        void Example(string title, string code)
        {
            var item = new MenuItem { Header = title };
            item.Click += (_, _) => Try(() =>
            {
                if (project?.Entries.ContainsKey(GuestShaders.Fragment) != true) return;
                OpenText(GuestShaders.Fragment);
                if (sourcePath != GuestShaders.Fragment || CodeEditor.IsReadOnly) return;
                // One undo step restores the user's source, including unsaved edits.
                CodeEditor.Document.Replace(0, CodeEditor.Document.TextLength, code.TrimEnd() + "\n");
                EditorJump(1);
            });
            menu.Items.Add(item);
        }
        menu.Items.Add(new MenuItem { Header = T("Vervang post.frag · Ctrl+Z herstelt", "Replace post.frag · Ctrl+Z restores"), IsEnabled = false });
        Example(T("Lantaarnlicht", "Lantern glow"), GuestShaders.Lantern);
        Example(T("Inktlijnen", "Ink outlines"), GuestShaders.Ink);
        Example(T("Bewegend glas", "Rippling glass"), GuestShaders.Ripple);
        menu.Items.Add(new Separator());
        Example(T("Origineel beeld", "Original picture"), "vec3 sfShade(vec3 rgb, vec2 uv) {\n    return rgb;\n}");
        menu.IsOpen = true;
    }

    private void ShaderHelp(object sender, RoutedEventArgs e)
    {
        var menu = new ContextMenu { PlacementTarget = ShaderHelpButton, Placement = PlacementMode.Bottom };
        void Row(string title, string path)
        {
            var item = new MenuItem { Header = title, IsEnabled = project?.Entries.ContainsKey(path) == true };
            item.Click += (_, _) => Try(() => OpenText(path));
            menu.Items.Add(item);
        }
        Row("post.frag   ·   vec3 sfShade(vec3 rgb, vec2 uv)", GuestShaders.Fragment);
        Row("common.glsl   ·   " + T("Hulpfuncties", "Shared functions"), GuestShaders.Common);
        Row("screen.vert   ·   vec2 sfVertex(vec2 uv)", GuestShaders.Vertex);
        menu.Items.Add(new Separator());
        var list = new [] {
            "sfSample(uv)   ·   RGB", "sfDepth(uv)   ·   " + T("Diepte", "Scene depth"),
            "sfWorld(uv)   ·   XYZ", "pixel   ·   " + T("UV per pixel", "UV per pixel"),
            "time   ·   " + T("Seconden", "Seconds"), "sfLampCount()   ·   0–8",
            "sfLampPos(i)   ·   XYZ + " + T("straal", "radius"), "sfLampColor(i)   ·   RGB",
            "for (int i = 0; i < 4; ++i) { … }   ·   1–8"
        };
        foreach (var line in list)
            menu.Items.Add(new TextBlock { Text = line, Margin = new Thickness(12, 3, 10, 3) });
        menu.IsOpen = true;
    }
}
