using System.Diagnostics;
using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeScriptPanels(string output)
    {
        Run("language-en");
        var pal = installedGames.FirstOrDefault(game => game.Region == "Europe")
            ?? throw new InvalidOperationException("The script panels test requires a linked Sly 3 PAL installation.");
        var venice = pal.Worlds.Single(world => world.Code == "v_ext");
        UseInstallation(pal);
        StartProject("Venice mission example", "SlyForge SDK", false);
        var source = MissionTemplate.Replace("local state = new_state()",
            "local state = new_state()\n    assert(type(state.current) == \"string\")", StringComparison.Ordinal);
        project!.SetText(ScriptFiles[0], source);
        Run("scripts");
        Run("validate");
        if (lastValidationPassed != true) throw new InvalidOperationException("The mission example did not pass syntax validation.");

        var start = LuaCallGraph.Parse(source).Functions.Single(function => function.Name == "Mission.on_start");
        if (!start.Calls.Select(call => call.Name).SequenceEqual(new[] { "new_state", "assert", "type" }))
            throw new InvalidOperationException("The graph did not find the actual calls in Mission.on_start.");
        EditorJump(start.Line);
        var calls = (ListBox)ScriptGraphPane.FindName("CallList");
        await WaitForScriptPanel(() => calls.Items.Count == 3, 5, "The call graph did not follow the cursor into Mission.on_start.");
        await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
        var call = FindButton(calls, start.Calls[0].Line) ?? throw new InvalidOperationException("The call node was not rendered.");
        call.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        if (CodeEditor.TextArea.Caret.Line != start.Calls[0].Line)
            throw new InvalidOperationException("The call graph did not jump to the Lua call.");
        if (SymbolRows.SelectedItem is not CodeSymbol { Name: "Mission.on_start" })
            throw new InvalidOperationException("The selected graph function did not reach the symbol browser.");

        if (ScriptPreviewPane.IsVisible || CurrentPlaytestWorld != venice)
            throw new InvalidOperationException("The graph workspace should default to Venice with no preview pane.");

        Run("focus-editor");
        if (OutputWorkspace.IsVisible || !CodeEditor.IsVisible) throw new InvalidOperationException("Focus mode did not hide the output dock.");
        Run("focus-editor");

        Width = 1510;
        Height = 905;
        await Capture(Path.Combine(output, "script-editor.png"));
        Width = 1280;
        Height = 720;
        await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
        EditorJump(start.Calls[0].Line);
        await Capture(Path.Combine(output, "script-editor-1280.png"));
        if (CodeEditor.ActualHeight < 200 || ScriptGraphPane.ActualWidth < 220)
            throw new InvalidOperationException("The script tools collapsed at the compact window size.");

        Run("home");
        if (scriptPreviewRequest is not null || ScriptPreviewPane.IsVisible || ScriptGraphPane.IsVisible)
            throw new InvalidOperationException("Leaving Scripts did not restore the standalone console.");

        File.WriteAllText(Path.Combine(output, "script-panels-pass.txt"),
            "PASS · actual Lua calls and source navigation · no level preview in Scripts · focus and compact layout · standalone console restored");
    }

    private async Task WaitForScriptPanel(Func<bool> satisfied, int seconds, string issue)
    {
        var timer = Stopwatch.StartNew();
        while (!satisfied())
        {
            if (scriptPreviewError is not null || timer.Elapsed >= TimeSpan.FromSeconds(seconds))
                throw new TimeoutException(scriptPreviewError is null ? issue : $"{issue} {scriptPreviewError}");
            await Task.Delay(85);
        }
    }

}
