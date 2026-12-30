using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeCppEditing(string output)
    {
        if (Environment.GetEnvironmentVariable("SLYFORGE_SMOKE_CLANGD") is { Length: > 0 } clangd)
            settings.ClangdPath = clangd;
        Run("language-en");
        Open(CreateHudProject(Path.GetFullPath(Path.Combine(output, "MissionControl", "MissionControl.slyn")), "Studio"));
        OpenText(HudLayout.ScriptPath);
        await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
        static void Check(bool success, string label)
        {
            if (!success) throw new InvalidOperationException("C++ editor: " + label);
        }
        Check(ScriptTreeHas(ProjectTree, "SDK Headers/sly/sdk.h") && ScriptTreeHas(ProjectTree, "SDK Headers/sly/ui.h"),
            "Public headers missing from Project Explorer");
        var ide = assistance!;
        var report = new List<string>();
        var reportPath = Path.Combine(output, "cpp-editing.txt");
        void Step(bool ok, string step)
        {
            report.Add((ok ? "PASS " : "FAIL ") + step);
            File.WriteAllLines(reportPath, report);
            Check(ok, step);
        }
        async Task WaitFor(Func<bool> ok, string step)
        {
            var stop = System.Diagnostics.Stopwatch.StartNew();
            while (!ok() && stop.Elapsed < TimeSpan.FromSeconds(28)) await Task.Delay(70);
            if (!ok()) File.AppendAllText(Path.Combine(output, "details.txt"), sourcePath + "\n" +
                CppIssue.Text + "\n" + ide.CheckedByCompiler + "/" + ide.Problems.Count + "\n" + CodeEditor.Text);
            Step(ok(), step);
        }
        void Locate(string fragment, int plus = 0)
        {
            int offset = CodeEditor.Text.IndexOf(fragment, StringComparison.Ordinal);
            Check(offset >= 0, "Missing " + fragment);
            CodeEditor.Select(offset + plus, 0);
            CodeEditor.ScrollToLine(CodeEditor.TextArea.Caret.Line);
        }
        async Task JumpAt(string fragment)
        {
            Locate(fragment, 1);
            await ide.Jump(CodeEditor.TextArea.Caret.Line - 1, CodeEditor.TextArea.Caret.Column - 1);
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
        }
        Width = 1280;
        Height = 760;
        string original = CodeEditor.Text;
        Step(!platformDeveloperMode && sourcePath == HudLayout.ScriptPath && original.Contains("hud::on_apply("),
            "HUD source belongs to this project");
        Step(SdkHeaders.All.Count() >= 10 && SdkHeaders.All.All(s => SdkHeaders.Read(s).Length > 0) &&
            !SdkHeaders.Is("SDK Headers/sly/../sdk.h") &&
            SdkHeaders.Include("#include \"../main.cpp\"", "src/main.cpp", []) == null &&
            SdkHeaders.ForFile(Path.Combine(output, "sdk.h")) == null, "SDK headers are restricted to the installed list");
        await WaitFor(() => ide.CheckedByCompiler, "Compiler completed the initial parse");
        Step(ide.Problems.Count == 0, "New HUD callback compiles without diagnostics");
        Locate("hud_design.hpp", 1);
        int start = CodeEditor.CaretOffset;
        ide.FillTools();
        var open = CodeEditor.ContextMenu.Items.OfType<MenuItem>().Single(i => i.InputGestureText == "F12");
        Step(Equals(open.Header, "Open header"), "Context menu recognizes the include");
        open.RaiseEvent(new RoutedEventArgs(MenuItem.ClickEvent));
        Step(sourcePath == HudLayout.HeaderPath, "Open project header from context menu");
        await JumpAt("sly/ui.h");
        Step(sourcePath == "SDK Headers/sly/ui.h" && CodeEditor.IsReadOnly && !CanFloatCode(sourcePath)
            && CodeEditor.Text == SdkHeaders.Read(sourcePath), "SDK ui.h is read-only");
        ExplorerSearch.Text = "sdk.h";
        await Capture(Path.Combine(output, "sdk-header.png"));
        ExplorerSearch.Text = "";
        ide.Back();
        Step(sourcePath == HudLayout.HeaderPath, "Return to the generated header");
        await JumpAt("sly/sdk.h");
        Step(sourcePath == "SDK Headers/sly/sdk.h" && CodeEditor.IsReadOnly, "SDK sdk.h is read-only");
        ide.Back();
        ide.Back();
        Step(sourcePath == HudLayout.ScriptPath && CodeEditor.CaretOffset == start && !CodeEditor.IsReadOnly,
            "Return to the original caret and editable document");
        Step(!modified && !project!.Entries.Keys.Any(SdkHeaders.Is), "Navigation never embeds a copy or marks the mod dirty");
        await JumpAt("Event&");
        Step(sourcePath == HudLayout.HeaderPath && CodeEditor.Document.GetText(CodeEditor.Document.GetLineByOffset(
            CodeEditor.CaretOffset)).Contains("struct Event"), "F12 resolves a project type");
        ide.Back();
        OpenText(HudLayout.MainPath);
        await JumpAt("SLY_OK");
        Step(sourcePath == "SDK Headers/sly/sdk.h" && CodeEditor.IsReadOnly &&
            CodeEditor.Document.GetText(CodeEditor.Document.GetLineByOffset(CodeEditor.CaretOffset)).Contains("SLY_OK"),
            "F12 resolves public SDK symbols to the correct line");
        ide.Back();
        foreach (var header in SdkHeaders.All.OrderByDescending(h => h.EndsWith("/frames.h") || h.EndsWith("/garage_icons.h")))
        {
            OpenText(header);
            await WaitFor(() => sourcePath == header && CodeEditor.IsReadOnly && ide.CheckedByCompiler &&
                ide.Problems.Count == 0 && !CppIssuePanel.IsVisible, $"Clean SDK parse · {header}");
            if (header.EndsWith("/frames.h"))
            {
                await JumpAt("VehicleFrame&");
                Step(sourcePath == "SDK Headers/sly/behavior.h", "F12 resolves VehicleFrame in the SDK");
                ide.Back();
            }
            if (header.EndsWith("/garage_icons.h"))
            {
                await JumpAt("SLY_GARAGE_SHAPE(Car)");
                Step(sourcePath == "SDK Headers/sly/garage.h" && CodeEditor.Document.GetText(CodeEditor.Document.GetLineByOffset(
                    CodeEditor.CaretOffset)).Contains("#define SLY_GARAGE_SHAPE"), "F12 resolves the X-macro at its real definition");
                ide.Back();
            }
        }
        OpenText(HudLayout.ScriptPath);
        Locate("{", 1);
        Step(ide.Pair is { Mate: >= 0 } && CodeEditor.Text[ide.Pair.Value.Mate] == '}', "Matching pair");
        ide.Match();
        Step(CodeEditor.CaretOffset == original.LastIndexOf('}') + 1, "Jump to closing brace");
        await Capture(Path.Combine(output, "cpp-pair.png"));
        CodeEditor.CaretOffset = original.Length;
        Step(ide.TryPair('(') && ide.TryPair('[') && ide.TryPair(']') && ide.TryPair(')') &&
            CodeEditor.Text == original + "([])", "Nested automatic pairs and overtype");
        CodeEditor.Document.Remove(original.Length, 4);
        CodeEditor.AppendText("// [ ignored }");
        CodeEditor.CaretOffset = CodeEditor.Document.TextLength;
        Step(!ide.TryPair('{') && ide.Pair == null, "No automatic pairs in comments");
        CodeEditor.Document.Remove(original.Length, CodeEditor.Document.TextLength - original.Length);
        int end = original.LastIndexOf('}');
        CodeEditor.Document.Remove(end, 1);
        Step(ide.Pair is null || ide.Pair.Value.Mate == -1, "No phantom match for a missing brace");
        await WaitFor(() => ide.CheckedByCompiler && ide.Problems.Any(p => p.Message.Contains('}')), "Clang diagnoses missing }");
        CodeEditor.Undo();
        await WaitFor(() => ide.CheckedByCompiler && ide.Problems.Count == 0 && CodeEditor.Text == original,
            "Undo clears the error");
        Locate("(void)event;");
        CodeEditor.Document.Replace(CodeEditor.CaretOffset, "(void)event;".Length, "event.clsoe = true;");
        await WaitFor(() => ide.CheckedByCompiler && ide.Problems.Any(p => p.Message.Contains("clsoe")), "Unknown member underlined");
        await WaitFor(() => ide.Problems.Any(p => p.Correction?.Text == "close"), "Unique compiler member suggestion");
        Step(OutputPane.FindName("ErrorsTab") is RadioButton { Content: "Errors (1)" }, "Live count visible in error list");
        ide.NextProblem();
        Step(CodeEditor.Text[CodeEditor.CaretOffset..].StartsWith("clsoe", StringComparison.Ordinal) &&
            CppIssuePanel.IsVisible, "F8 reaches the unknown member");
        // Capture the exact strings sent to WPF without touching the user's clipboard.
        string clipboard = "";
        var writer = OutputPane.WriteClipboard;
        OutputPane.WriteClipboard = text => clipboard = text;
        OutputPane.ErrorsTab.IsChecked = true;
        var entries = OutputPane.Entries;
        entries.SelectedIndex = 0;
        entries.UpdateLayout();
        var firstRow = (ListBoxItem)entries.ItemContainerGenerator.ContainerFromIndex(0);
        Step(OutputPane.ResultCount.Text == "1 entry" && ApplicationCommands.Copy.CanExecute(null, firstRow),
            "The focused error row accepts the copy command");
        ApplicationCommands.Copy.Execute(null, firstRow);
        var at = CodeEditor.Document.GetLocation(CodeEditor.CaretOffset);
        var diagnostic = $"C++  [Error]  {sourcePath}:{at.Line}:{at.Column}  {ide.ActiveProblem!.Message.ReplaceLineEndings()}";
        Step(clipboard == diagnostic, "Ctrl+C copies the current compiler error with file, line and column");
        clipboard = "";
        CppCopyIssue.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        Step(clipboard == diagnostic && CppIssue.IsReadOnly, "Inline copy includes the complete compiler diagnostic");
        ide.FillTools();
        clipboard = "";
        CodeEditor.ContextMenu.Items.OfType<MenuItem>().Single(i => Equals(i.Header, "Copy diagnostic"))
            .RaiseEvent(new RoutedEventArgs(MenuItem.ClickEvent));
        Step(clipboard == diagnostic, "Editor context menu copies the issue at the caret");
        OutputPane.Append("second test error", OutputLevel.Error, true);
        OutputPane.Append("third test error · één\nnext line", OutputLevel.Error, true);
        OutputPane.Append("hidden by filter", OutputLevel.Warning, true);
        entries.UnselectAll();
        entries.SelectedItems.Add(entries.Items[2]);
        entries.SelectedItems.Add(entries.Items[0]);
        ApplicationCommands.Copy.Execute(null, entries);
        var selection = clipboard;
        Step(selection.StartsWith(diagnostic + Environment.NewLine) && !selection.Contains("second test error")
            && selection.EndsWith("één" + Environment.NewLine + "next line"), "Extended selection preserves display order, Unicode and line breaks");
        clipboard = "";
        OutputPane.CopySelectionItem.RaiseEvent(new RoutedEventArgs(MenuItem.ClickEvent));
        Step(clipboard == selection, "Context menu copies only selected errors");
        OutputPane.CopyAllItem.RaiseEvent(new RoutedEventArgs(MenuItem.ClickEvent));
        Step(clipboard.StartsWith(diagnostic) && clipboard.Contains("second test error") && clipboard.Contains("third test error")
            && !clipboard.Contains("hidden by filter"), "Copy all respects the visible error filter");
        OutputPane.SelectAllItem.RaiseEvent(new RoutedEventArgs(MenuItem.ClickEvent));
        Step(entries.SelectedItems.Count == 3, "Select all excludes hidden warnings");
        entries.UnselectAll();
        entries.SelectedIndex = 0;
        OutputPane.Clear();
        OutputPane.WriteClipboard = writer;
        await Capture(Path.Combine(output, "cpp-diagnostic.png"));
        Step(CppCopyIssue.IsVisible && CppIssue.ActualWidth > 80 && CppIssue.ExtentWidth <= CppIssue.ViewportWidth + 1,
            "Inline error text wraps alongside copy, fix and navigation");
        CppFixIssue.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        await WaitFor(() => ide.CheckedByCompiler && ide.Problems.Count == 0 && CodeEditor.Text.Contains("event.close = true;") &&
            OutputPane.FindName("ErrorsTab") is RadioButton { Content: "Errors (0)" }, "Correction clears live count");
        CodeEditor.Undo();
        CodeEditor.Undo();
        Locate("(void)event;");
        CodeEditor.Document.Remove(CodeEditor.CaretOffset + "(void)event".Length, 1);
        await WaitFor(() => ide.CheckedByCompiler && ide.Problems.Any(p => p.Correction?.Text == ";"), "Clang offers a semicolon");
        var fix = ide.Problems.First(p => p.Correction?.Text == ";");
        ide.ApplyFix(fix);
        await WaitFor(() => ide.CheckedByCompiler && ide.Problems.Count == 0 && original == CodeEditor.Text,
            "Apply the proposed fix in the active buffer");
        ide.ApplyFix(fix);
        Step(CodeEditor.Text == original, "Stale action ignored");
        CodeEditor.AppendText("\nint typo = missing_symbol;\n");
        await WaitFor(() => ide.Problems.Any(p => p.Message.Contains("missing_symbol")), "Missing variable reported");
        OpenText(GuestWorkspace.Manifest);
        await Task.Delay(400);
        Step(!CppIssuePanel.IsVisible && ide.Problems.Count == 0 && CodeEditor.ContextMenu == null,
            "C++ messages and actions leave with the source tab");
        OpenText(HudLayout.ScriptPath);
        await WaitFor(() => ide.CheckedByCompiler && ide.Problems.Any(p => p.Message.Contains("missing_symbol")),
            "The same unsaved diagnostic is restored on return to the tab");
        CodeEditor.Undo();
        await WaitFor(() => ide.CheckedByCompiler && ide.Problems.Count == 0, "Reopen and repair without a stale diagnostic");
        Run("language-nl");
        Step(Equals(OutputPane.CopySelectionItem.Header, "Selectie kopiëren") && Equals(OutputPane.CopyAllItem.Header, "Alles kopiëren"),
            "Dutch output actions");
        ide.FillTools();
        Step(CodeEditor.ContextMenu!.Items.OfType<MenuItem>().Any(item => Equals(item.Header,"Ga naar definitie")),
            "Dutch context menu");
        await Capture(Path.Combine(output, "cpp-nl.png"));
        WriteProject(projectPath!, false);
        Step(!ProjectArchive.Load(projectPath!).Entries.Keys.Any(SdkHeaders.Is) && CodeEditor.Text == original,
            "Project save excludes SDK references and keeps code");
        static bool ScriptTreeHas(ItemsControl root, string file) =>
            root.Items.OfType<TreeViewItem>().Any(item => Equals(item.Tag, ScriptFileAction + file) || ScriptTreeHas(item, file));
    }
}
