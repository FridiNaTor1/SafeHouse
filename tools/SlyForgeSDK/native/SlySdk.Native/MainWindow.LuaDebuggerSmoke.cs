using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeLuaDebugger(string output, string executable)
    {
        Run("language-en");
        var pal = installedGames.Single(game => game.Region == "Europe") with { RuntimePath = executable };
        UseInstallation(pal);
        StartProject("Venice Watch", "SlyForge SDK", false);
        Run("runtime-lua");
        CodeEditor.Text = """
            local Mod = {}

            local function describe(context)
                local lookout = context.world .. " observation"
                return lookout
            end

            function Mod.on_world_ready(context)
                local reminder = describe(context)
                return reminder
            end

            return Mod
            """;
        const int breakpoint = 4;
        EditorJump(breakpoint);
        Run("lua-debug-breakpoint");
        if (LuaBreakpointLine != breakpoint)
            throw new InvalidOperationException("The selected source line was not marked as a breakpoint.");
        Run("lua-debug-start");
        await WaitForScriptPanel(() => luaPause?.Line == breakpoint, 50, "The native world hook did not stop at the breakpoint.");
        if (!LuaDebuggerPane.IsVisible || ScriptGraphPane.IsVisible || CodeEditor.TextArea.Caret.Line != breakpoint
            || !CodeEditor.IsReadOnly || luaPause?.Stack?.Count(frame => frame.Line > 0) is not >= 2)
            throw new InvalidOperationException("The paused runtime did not show the source line and real Lua stack.");

        var previous = luaPause!.Sequence;
        Run("lua-debug-step");
        await WaitForScriptPanel(() => luaPause is { Line: 5 } paused && paused.Sequence > previous,
            8, "The debugger did not pause at the next executed Lua line.");
        var value = luaPause!.Locals?.SingleOrDefault(local => local.Name == "lookout")?.Value;
        if (value is null || !value.Contains("v_ext observation", StringComparison.Ordinal))
            throw new InvalidOperationException("The real local variable was not exposed by the debugger.");
        Width = 1280;
        Height = 720;
        await Capture(Path.Combine(output, "lua-debugger-1280.png"));
        Run("lua-debug-continue");
        await WaitForScriptPanel(() => luaPause is null && displayedPreviewFrame is not null,
            30, "Continuing Lua did not resume the native Venice runtime.");

        Run("lua-debug-stop");
        await scriptPreviewTask.WaitAsync(TimeSpan.FromSeconds(15));
        if (luaDebugging || CodeEditor.IsReadOnly || !ScriptGraphPane.IsVisible)
            throw new InvalidOperationException("Stopping detached the Lua debugger incorrectly.");

        CodeEditor.Text = """
            local Mod = {}
            function Mod.on_world_ready(context)
                error("Venice error navigation fixture")
            end
            return Mod
            """;
        StartScriptPreview();
        var messages = (ListBox)OutputPane.FindName("Entries");
        object? error = null;
        await WaitForScriptPanel(() => (error = messages.Items.Cast<object>()
            .FirstOrDefault(row => row.ToString()?.Contains("Venice error navigation fixture", StringComparison.Ordinal) == true)) is not null,
            45, "SafeHouse did not stream the real Lua error to the console.");
        OpenText(ScriptFiles[0]);
        messages.SelectedItem = error;
        messages.RaiseEvent(new KeyEventArgs(Keyboard.PrimaryDevice, PresentationSource.FromVisual(messages), 0, Key.Enter)
        {
            RoutedEvent = KeyDownEvent
        });
        if (sourcePath != SafeHouseLuaMods.ProjectSource || CodeEditor.TextArea.Caret.Line != 3)
            throw new InvalidOperationException("The console error did not open the correct Runtime.lua source line.");
        await Capture(Path.Combine(output, "lua-error-source-1280.png"));
        CancelScriptPreview();
        await scriptPreviewTask.WaitAsync(TimeSpan.FromSeconds(15));
        File.WriteAllText(Path.Combine(output, "lua-debugger-pass.txt"),
            "PASS · actual PAL world hook breakpoint · Lua step, locals and stack · continue to a real game frame · stop · live native error to source line");
    }
}
