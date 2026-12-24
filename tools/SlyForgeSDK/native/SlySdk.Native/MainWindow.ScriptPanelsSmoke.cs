using System.Diagnostics;
using System.IO;
using System.Security.Cryptography;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media.Imaging;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeScriptPanels(string output)
    {
        Run("language-en");
        var pal = installedGames.FirstOrDefault(game => game.Region == "Europe" && File.Exists(game.RuntimePath))
            ?? throw new InvalidOperationException("The live preview test requires an installed Sly 3 PAL runtime.");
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

        ScriptPreviewWorlds.SelectedItem = venice;
        if (!ScriptPreviewPlay.IsEnabled || CurrentPlaytestWorld != venice)
            throw new InvalidOperationException("The script panels did not select the same playable Venice level.");
        ScriptPreviewPlay.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        await WaitForScriptPanel(() => displayedPreviewFrame is not null, 36, "SafeHouse did not display a live Venice frame.");
        var first = displayedPreviewFrame!.Value;
        var firstHash = Fingerprint(first.Image);
        await WaitForScriptPanel(() => displayedPreviewFrame is { } next && next.Number > first.Number
            && !Fingerprint(next.Image).AsSpan().SequenceEqual(firstHash), 9, "The preview did not replace its first frame with a changed game render.");
        if (displayedPreviewFrame?.Image is not { PixelWidth: 480, PixelHeight: 270 })
            throw new InvalidOperationException("The native preview returned an unexpected render size.");

        ScriptPreviewPlay.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        var frozen = displayedPreviewFrame!.Value.Number;
        await WaitForScriptPanel(() => receivedPreviewFrame is { } incoming && incoming.Number > frozen, 7,
            "The preview runtime stopped producing frames while the image was paused.");
        if (!previewImagePaused || displayedPreviewFrame?.Number != frozen)
            throw new InvalidOperationException("Pausing the preview did not hold the displayed frame.");
        ScriptPreviewPlay.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        await WaitForScriptPanel(() => !previewImagePaused && displayedPreviewFrame?.Number > frozen, 5, "The preview did not resume.");
        Run("focus-editor");
        if (OutputWorkspace.IsVisible || !CodeEditor.IsVisible) throw new InvalidOperationException("Focus mode did not hide the preview dock.");
        Run("focus-editor");

        Width = 1510;
        Height = 905;
        await Capture(Path.Combine(output, "script-editor-live.png"));
        Width = 1280;
        Height = 720;
        await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
        EditorJump(start.Calls[0].Line);
        await Capture(Path.Combine(output, "script-editor-live-1280.png"));
        if (CodeEditor.ActualHeight < 200 || ScriptGraphPane.ActualWidth < 220 || ScriptPreviewPane.ActualWidth < 220)
            throw new InvalidOperationException("The script tools collapsed at the compact window size.");

        var preview = scriptPreviewTask;
        Run("home");
        await preview.WaitAsync(TimeSpan.FromSeconds(15));
        if (scriptPreviewRequest is not null || ScriptPreviewPane.IsVisible || ScriptGraphPane.IsVisible)
            throw new InvalidOperationException("Leaving Scripts did not stop the native preview and restore the console.");

        File.WriteAllText(Path.Combine(output, "script-panels-pass.txt"),
            "PASS · actual Lua calls and source navigation · changing PAL Venice frames · pause and resume · focus and compact layout · native session stopped on navigation");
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

    private static byte[] Fingerprint(BitmapSource image)
    {
        var stride = (image.PixelWidth * image.Format.BitsPerPixel + 7) / 8;
        var pixels = new byte[stride * image.PixelHeight];
        image.CopyPixels(pixels, stride, 0);
        return SHA256.HashData(pixels);
    }
}
