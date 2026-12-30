using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Documents;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeIdeV1(string output)
    {
        if (Environment.GetEnvironmentVariable("SLYFORGE_SMOKE_CLANGD") is { Length: > 0 } clangd)
            settings.ClangdPath = clangd;
        Width = 1280;
        Height = 760;
        Open(CreateHudProject(Path.GetFullPath(Path.Combine(output, "IdeDemo", "IdeDemo.slyn")), "Studio"));
        OpenText(HudLayout.ScriptPath);
        await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
        var ide = assistance!;
        var report = Path.Combine(output, "ide-v1.txt");
        File.WriteAllText(report, "");
        void Check(bool success, string name)
        {
            File.AppendAllText(report, (success ? "PASS " : "FAIL ") + name.ReplaceLineEndings(" ") + Environment.NewLine);
            if (!success) throw new InvalidOperationException($"IDE · {name}\n{CppIssue.Text}\n{CodeEditor.Text}");
        }
        async Task Until(Func<bool> ready, string step)
        {
            var timer = System.Diagnostics.Stopwatch.StartNew();
            while (!ready() && timer.Elapsed < TimeSpan.FromSeconds(24)) await Task.Delay(60);
            Check(ready(), step);
        }
        void Edit(string text, string word)
        {
            CodeEditor.Document.Replace(0, CodeEditor.Document.TextLength, text);
            CodeEditor.Select(text.IndexOf(word, StringComparison.Ordinal) + word.Length, 0);
            CodeEditor.Focus();
            CodeEditor.ScrollToLine(CodeEditor.TextArea.Caret.Line);
        }
        IEnumerable<MenuItem> Actions() =>
            CodeEditor.ContextMenu.Items.OfType<MenuItem>().Where(item => item.InputGestureText == "Ctrl+.");
        bool Clean() => ide.CheckedByCompiler && ide.Problems.Count == 0;
        void PopupImage(FrameworkElement view, string name)
        {
            view.UpdateLayout();
            Check(view.ActualWidth > 100 && view.ActualHeight > 15, "Popup layout · " + name);
            var dpi = VisualTreeHelper.GetDpi(view);
            var bitmap = new RenderTargetBitmap((int)Math.Ceiling(view.ActualWidth * dpi.DpiScaleX),
                (int)Math.Ceiling(view.ActualHeight * dpi.DpiScaleY), dpi.PixelsPerInchX, dpi.PixelsPerInchY, PixelFormats.Pbgra32);
            bitmap.Render(view);
            var encoder = new PngBitmapEncoder();
            encoder.Frames.Add(BitmapFrame.Create(bitmap));
            using var stream = File.Create(Path.Combine(output, name + ".png"));
            encoder.Save(stream);
        }
        string original = CodeEditor.Text;
        await Until(Clean, "Original HUD script compiles");
        const string preamble = "// Studio · café 🚗\r\n#include <sly/sdk.h>\r\n";
        const string spawn = "sly::player::Spawn spawn{};\r\n";
        const string movement = "#include <sly/movement.h>\r\n";
        foreach (var language in new[] { "nl", "en" })
        {
            Run("language-" + language);
            Edit("#include <sly/menu.h>\nvoid demo(slyforge::behavior::MenuResult& menu) { menu.text(menu.notice, \"Hi\"); }\n",
                "menu.te");
            await Until(Clean, "SDK hover example compiles · " + language);
            var caret = CodeEditor.TextArea.Caret;
            ToolTip? tip = null;
            for (int attempt = 0; attempt < 8 && tip == null; attempt++)
            {
                if (attempt > 0) await Task.Delay(80); // A pending outline request can briefly own clangd.
                tip = await ide.ShowHover(caret.Line - 1, caret.Column - 1);
            }
            if (tip?.Content is not ScrollViewer { Content: StackPanel rows } view)
                throw new InvalidOperationException("Missing C++ hover for menu.text");
            try
            {
                if (language == "nl") view.MaxWidth = 320;
                await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
                PopupImage(tip, "ide-hover-" + language);
                var signature = (TextBlock)rows.Children.OfType<Border>().Last().Child;
                var body = rows.Children.OfType<TextBlock>().ToArray();
                static string Contents(TextBlock block) => new TextRange(block.ContentStart, block.ContentEnd).Text;
                bool Colored(TextBlock block, string word, string token) =>
                    block.Inlines.OfType<Run>().Any(r => r.Text == word &&
                        r.Foreground.ToString() == CodeEditor.SyntaxHighlighting.GetNamedColor(token).Foreground.GetBrush(null).ToString());
                Check(Contents(body[0]).Contains(language == "nl" ? "Statische methode" : "Static method") &&
                    body.Any(row => Contents(row).Contains("<sly/menu.h>")) &&
                    body.Any(row => Colored(row, "bool", "Type")) && body.Any(row => Colored(row, "const", "Keyword")) &&
                    body.Any(row => Contents(row).Contains("Plain UTF-8 only.") && row.FontFamily != CodeEditor.FontFamily),
                    "Localized symbol, header, typed parameters and readable prose · " + language);
                Check(Colored(signature, "static", "Keyword") && Colored(signature, "char", "Type") &&
                    Colored(signature, "96U", "Number") && Colored(signature, "// In MenuResult", "Comment") &&
                    Contents(signature).EndsWith("const char *value)", StringComparison.Ordinal) &&
                    signature.TextWrapping == TextWrapping.Wrap && view.ScrollableWidth <= 1 && view.ScrollableHeight <= 1,
                    "Complete wrapped C++ declaration with editor syntax colors · " + language);
            }
            finally { tip.IsOpen = false; }
            Edit(preamble + spawn, "Spawn");
            await Until(() => ide.CheckedByCompiler && ide.Problems.Any(p => p.Correction?.Include == movement),
                "Missing public SDK declaration · " + language);
            var problem = ide.Problems.First(p => p.Correction?.Include == movement);
            Check(problem.Correction!.Title.StartsWith(language == "nl" ? "Voeg " : "Add ", StringComparison.Ordinal),
                "Localized correction · " + language);
            await Capture(Path.Combine(output, "ide-quickfix-" + language + ".png"));
            Check(CppIssuePanel.IsVisible && CppFixIssue.IsVisible && CppIssue.ExtentWidth <= CppIssue.ViewportWidth + 1 &&
                CppIssue.ExtentHeight <= CppIssue.ViewportHeight + 1 && CppIssue.Text.Contains("\n" + problem.Correction.Title),
                "Wrapped diagnostic · " + language);
            OpenIdeActions();
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            var menu = CodeEditor.ContextMenu;
            Check(menu.IsOpen && Actions().Any(), "Ctrl+. at a qualified name · " + language);
            PopupImage(menu, "ide-actions-" + language);
            var action = Actions().First();
            menu.IsOpen = false;
            action.RaiseEvent(new RoutedEventArgs(MenuItem.ClickEvent));
            Check(CodeEditor.Text == preamble + movement + spawn, "Keep licence, include order and CRLF");
            await Until(Clean, "Compiler accepts proposed header");
            ide.ApplyFix(problem);
            Check(CodeEditor.Text == preamble + movement + spawn, "No stale duplicate edit");
            CodeEditor.Undo();
            Check(CodeEditor.Text == preamble + spawn, "Undo header in one step");
        }

        const string call = "void demo() { sly_runtime_lgo(0, \"Hi\", 2); }\n";
        Edit(call, "sly_runtime_lgo");
        ide.FillTools();
        var typo = Actions().Single();
        Check(typo.Header.ToString()!.Contains("sly/sdk.h", StringComparison.Ordinal), "Typo + missing include");
        typo.RaiseEvent(new RoutedEventArgs(MenuItem.ClickEvent));
        await Until(Clean, "Corrected SDK function compiles");
        Check(CodeEditor.Text == "#include <sly/sdk.h>\n" + call.Replace("_lgo", "_log"), "Combined spelling and include fix");
        CodeEditor.Undo();
        Check(CodeEditor.Text == call, "One undo removes both edits");
        CodeEditor.AppendText("// newer edit\n");
        typo.RaiseEvent(new RoutedEventArgs(MenuItem.ClickEvent));
        Check(CodeEditor.Text == call + "// newer edit\n", "Ignore stale menu after typing");

        const string partial = "void demo() { sly_runtime_lo(0, \"Hi\", 2); }\n";
        Edit(partial, "sly_runtime_lo");
        await ide.ShowCompletion(true);
        var window = ide.Completion;
        Check(window != null, "Ctrl+Space opens completion");
        var list = window!.CompletionList;
        var item = list.CompletionData.FirstOrDefault(entry => entry.Text == "sly_runtime_log");
        Check(item != null, "SDK function exposed before importing its header");
        list.SelectedItem = item!;
        list.ScrollIntoView(item!);
        PopupImage(window, "ide-completion");
        list.RequestInsertion(EventArgs.Empty);
        await Until(Clean, "Completed call compiles");
        Check(CodeEditor.Text == "#include <sly/sdk.h>\n" + partial.Replace("_lo(", "_log("), "Completion auto-includes");
        CodeEditor.Undo();
        Check(CodeEditor.Text == partial, "Undo completion and header together");

        const string prompt = "const char* label = \"Press  to continue\";\n";
        Edit(prompt, "Press ");
        int insertionPoint = CodeEditor.CaretOffset;
        const string crossToken = "%{input:Cross}";
        ide.FillTools();
        Check(CodeEditor.ContextMenu.Items.OfType<MenuItem>().Any(i => Equals(i.Header, "Insert HUD button")),
            "String menu offers HUD input tokens");
        OpenIdeActions();
        var buttons = ide.Completion?.CompletionList ?? throw new InvalidOperationException("HUD button list missing");
        Check(buttons.CompletionData.Select(entry => entry.Text).Order().SequenceEqual(
            "Select L3 R3 Start Up Right Down Left L2 R2 L1 R1 Triangle Circle Cross Square".Split(' ').Order()),
            "All 16 input tokens in C++ strings");
        buttons.SelectedItem = buttons.CompletionData.Single(entry => entry.Text == "Cross");
        buttons.ScrollIntoView(buttons.SelectedItem);
        PopupImage(ide.Completion!, "ide-hud-buttons");
        buttons.RequestInsertion(EventArgs.Empty);
        Check(CodeEditor.Text == prompt.Insert(insertionPoint, crossToken) &&
            CodeEditor.CaretOffset == insertionPoint + crossToken.Length, "Insert input token without touching adjacent text");
        CodeEditor.Undo();
        Check(CodeEditor.Text == prompt, "One-step undo for HUD button");
        Edit("const char* label = \"Press %{input:Cro} now\";\n", "%{input:Cro");
        await ide.ShowCompletion(false);
        var filtered = ide.Completion?.CompletionList ?? throw new InvalidOperationException("Missing input completion");
        filtered.SelectedItem = filtered.CompletionData.Single(entry => entry.Text == "Cross");
        filtered.RequestInsertion(EventArgs.Empty);
        Check(CodeEditor.Text == "const char* label = \"Press %{input:Cross} now\";\n", "Complete partial token without a duplicate brace");
        await Until(Clean, "HUD string compiles");
        Edit("// \"%{input:Cro}\"\n", "%{input:Cro");
        await ide.ShowCompletion(true);
        Check(ide.Completion == null, "No button suggestions in a quoted comment");

        Edit("hud::Event* selected;\n", "Event");
        ide.FillTools();
        var projectFix = Actions().Single();
        projectFix.RaiseEvent(new RoutedEventArgs(MenuItem.ClickEvent));
        Check(CodeEditor.Text.StartsWith("#include \"hud_design.hpp\"\n", StringComparison.Ordinal),
            "Use a quoted project include");
        await Until(Clean, "Project type compiles");

        foreach (var (source, token) in new[]
        {
            ("// sly_runtime_log\n", "sly_runtime_log"),
            ("const char* text = \"sly_runtime_log\";\n", "sly_runtime_log"),
            ("/* sly::player::Spawn */\n", "Spawn"),
            ("State value{};\n", "State"),
            ("# include \"sly/sdk.h\"\nint ok = SLY_OK;\n", "SLY_OK"),
            ("#include \"hud_design.hpp\"\nint ok = SLY_OK;\n", "SLY_OK"),
            ("obj.sly_runtime_log();\n", "sly_runtime_log"),
            ("sly::entity::detail::Motion hidden{};\n", "Motion")
        })
        {
            Edit(source, token);
            ide.FillTools();
            Check(!Actions().Any(), "No unsafe import · " + source.Trim());
        }
        Edit(original, "hud::");
        OpenText(SdkHeaders.Prefix + "sly/sdk.h");
        ide.FillTools();
        Check(CodeEditor.IsReadOnly && !Actions().Any(), "SDK source remains read-only");
        OpenText(HudLayout.ScriptPath);
        await Until(Clean, "Original script restored without diagnostics");
        Check(CodeEditor.Text == original, "No fixture edits in the restored buffer");
    }
}
