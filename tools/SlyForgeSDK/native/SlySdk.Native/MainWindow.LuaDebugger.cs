using System.Windows;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Threading;
using ICSharpCode.AvalonEdit.Document;
using ICSharpCode.AvalonEdit.Rendering;

namespace SlySdk.Native;

public partial class MainWindow
{
    private TextAnchor? luaBreakpoint;
    private SafeHouseLuaDebug? luaDebugger;
    private SafeHouseLuaDebug.Update? luaPause;
    private bool luaDebugging;
    private bool luaDebugResuming;

    private bool IsLuaDebugDocument => current == "scripts" && sourcePath == SafeHouseLuaMods.ProjectSource;
    private string LuaLibraryDebugUnavailable => ShortcutTip(
        "Gebruik F5 voor mods met Lua-bibliotheken. Breakpoints zijn beschikbaar voor mods met alleen Runtime.lua.",
        "Use F5 for mods with Lua libraries. Breakpoints are available for mods with just Runtime.lua.");
    private int? LuaBreakpointLine => luaBreakpoint is { IsDeleted: false } anchor
        && scriptDocuments.TryGetValue(SafeHouseLuaMods.ProjectSource, out var document)
        ? document.Source.GetLineByOffset(anchor.Offset).LineNumber : null;

    private void InitializeLuaDebugger()
    {
        LuaDebuggerPane.CommandRequested += action => Run("lua-debug-" + action);
        LuaDebuggerPane.JumpRequested += EditorJump;
        CodeEditor.TextArea.TextView.BackgroundRenderers.Add(new LuaDebugLineRenderer(this));
    }

    private void StartLuaDebugger()
    {
        if (!HasLuaMod || scriptPreviewRequest is not null) return;
        if (HasLuaLibraries) { LogBuild(LuaLibraryDebugUnavailable, OutputLevel.Warning); return; }
        if (restoreWorkspaceLayout is not null) ToggleEditorFocus();
        OpenText(SafeHouseLuaMods.ProjectSource);
        StartScriptPreview(LuaBreakpointLine ?? 0);
    }

    private void ToggleLuaBreakpoint()
    {
        if (!IsLuaDebugDocument || luaDebugging) return;
        if (HasLuaLibraries) { LogBuild(LuaLibraryDebugUnavailable, OutputLevel.Warning); return; }
        var line = CodeEditor.Document.GetLineByNumber(CodeEditor.TextArea.Caret.Line);
        if (line.LineNumber == LuaBreakpointLine) luaBreakpoint = null;
        else
        {
            luaBreakpoint = CodeEditor.Document.CreateAnchor(line.Offset);
            luaBreakpoint.MovementType = AnchorMovementType.AfterInsertion;
        }
        UpdateLuaDebuggerControls();
    }

    private void ResetLuaBreakpoint()
    {
        luaBreakpoint = null;
        if (luaDebugging) CancelScriptPreview();
    }

    private bool TryLuaDebuggerKey(Key key)
    {
        var action = key switch
        {
            Key.F6 when HasLuaMod => "lua-debug-start",
            Key.F8 when luaPause is not null => "lua-debug-continue",
            Key.F9 when IsLuaDebugDocument => "lua-debug-breakpoint",
            Key.F10 when luaPause is not null => "lua-debug-step",
            _ => null
        };
        if (action is null) return false;
        Run(action);
        return true;
    }

    private void QueueLuaDebuggerUpdate(CancellationTokenSource request, string line)
    {
        if (Dispatcher.HasShutdownStarted || SafeHouseLuaDebug.ReadLine(line) is not { } update) return;
        Dispatcher.InvokeAsync(() =>
        {
            if (request != scriptPreviewRequest || request.IsCancellationRequested) return;
            if (update.Event == "paused")
            {
                luaPause = update;
                luaDebugResuming = false;
                OpenText(SafeHouseLuaMods.ProjectSource);
                EditorJump(update.Line);
            }
            else if (luaPause?.Sequence == update.Sequence)
            {
                luaPause = null;
                luaDebugResuming = false;
            }
            UpdateScriptPreviewControls();
        }, DispatcherPriority.Background);
    }

    private void ResumeLuaDebugger(bool step)
    {
        if (luaDebugger is not { } connection || luaPause is not { } pause || luaDebugResuming
            || scriptPreviewRequest?.IsCancellationRequested != false) return;
        connection.Resume(pause.Sequence, step);
        luaDebugResuming = true;
        UpdateLuaDebuggerControls();
    }

    private void UpdateLuaDebuggerControls()
    {
        var runtimeSourceOpen = IsLuaDebugDocument;
        var usesLibraries = HasLuaLibraries;
        var canStart = HasLuaMod && !usesLibraries && scriptPreviewRequest is null;
        var active = luaDebugging && scriptPreviewRequest?.IsCancellationRequested == false;
        var canResume = active && !luaDebugResuming && luaPause is not null;
        LuaDebugStartMenu.Header = T("Start Lua-debugger", "Start Lua debugger");
        LuaDebugBreakpointMenu.Header = LuaBreakpointLine is { } line
            ? T($"Breakpoint wisselen · regel {line}", $"Toggle breakpoint · line {line}")
            : T("Breakpoint instellen", "Set breakpoint");
        LuaDebugContinueMenu.Header = T("Ga verder", "Continue");
        LuaDebugStepMenu.Header = T("Volgende Lua-regel", "Step to next Lua line");
        LuaDebugStopMenu.Header = T("Stop debugger", "Stop debugger");
        LuaDebugStartMenu.IsEnabled = ScriptDebugStart.IsEnabled = canStart;
        LuaDebugBreakpointMenu.IsEnabled = runtimeSourceOpen && !usesLibraries && !luaDebugging;
        LuaDebugContinueMenu.IsEnabled = LuaDebugStepMenu.IsEnabled = canResume;
        LuaDebugStopMenu.IsEnabled = active;
        RefreshWorkBar();
        ScriptDebugStart.Visibility = HasLuaMod ? Visibility.Visible : Visibility.Collapsed;
        ScriptDebugStart.ToolTip = usesLibraries ? LuaLibraryDebugUnavailable : T("Debug Runtime.lua in het geselecteerde level (F6). Zet het breakpoint met F9 op een uitvoerbare regel.",
            "Debug Runtime.lua in the selected level (F6). Use F9 to set a breakpoint on an executable line.");
        LuaDebugStartMenu.ToolTip = LuaDebugBreakpointMenu.ToolTip = usesLibraries ? LuaLibraryDebugUnavailable : null;
        System.Windows.Controls.ToolTipService.SetShowOnDisabled(ScriptDebugStart, usesLibraries);
        System.Windows.Controls.ToolTipService.SetShowOnDisabled(LuaDebugStartMenu, usesLibraries);
        System.Windows.Controls.ToolTipService.SetShowOnDisabled(LuaDebugBreakpointMenu, usesLibraries);

        LuaDebuggerPane.Visibility = scriptOutputVisible && luaDebugging ? Visibility.Visible : Visibility.Collapsed;
        var showGraph = scriptOutputVisible && sourcePath is { } source && IsLuaSource(source);
        SetScriptGraphLayout(showGraph || LuaDebuggerPane.Visibility == Visibility.Visible);
        ScriptGraphPane.Visibility = showGraph && !luaDebugging ? Visibility.Visible : Visibility.Collapsed;
        if (runtimeSourceOpen) CodeEditor.IsReadOnly = active;
        CodeEditor.TextArea.TextView.InvalidateLayer(KnownLayer.Background);
        if (!luaDebugging) return;

        string status = luaDebugResuming ? T("Lua wordt hervat…", "Resuming Lua…")
            : luaPause is { } pause ? T($"Gepauzeerd · Runtime.lua regel {pause.Line}", $"Paused · Runtime.lua line {pause.Line}")
            : LuaBreakpointLine is { } marked ? T($"Actief · breakpoint op regel {marked}", $"Running · breakpoint at line {marked}")
            : T("Actief · eerste regel van de wereldhook", "Running · first line of the world hook");
        LuaDebuggerPane.Refresh(settings.Language == "en", status, luaPause, active, luaDebugResuming);
    }

    private sealed class LuaDebugLineRenderer(MainWindow window) : IBackgroundRenderer
    {
        private static readonly Brush Breakpoint = Paint(Color.FromArgb(110, 142, 49, 88));
        private static readonly Brush Paused = Paint(Color.FromArgb(115, 177, 115, 37));
        private static readonly Brush BreakpointMark = Paint(Color.FromRgb(255, 121, 160));
        private static readonly Brush PausedMark = Paint(Color.FromRgb(255, 195, 106));

        public KnownLayer Layer => KnownLayer.Background;

        public void Draw(TextView view, DrawingContext drawing)
        {
            if (!window.IsLuaDebugDocument || !view.VisualLinesValid) return;
            if (window.LuaBreakpointLine is { } marked) DrawLine(marked, Breakpoint, BreakpointMark);
            if (window.luaPause is { } pause) DrawLine(pause.Line, Paused, PausedMark);

            void DrawLine(int line, Brush fill, Brush edge)
            {
                if (line < 1 || line > view.Document.LineCount || view.GetVisualLine(line) is not { } visual) return;
                var top = visual.VisualTop - view.VerticalOffset;
                drawing.DrawRectangle(fill, null, new Rect(0, top, view.ActualWidth, visual.Height));
                drawing.DrawRectangle(edge, null, new Rect(0, top, 2, visual.Height));
            }
        }

        private static Brush Paint(Color color)
        {
            var brush = new SolidColorBrush(color);
            brush.Freeze();
            return brush;
        }
    }
}
