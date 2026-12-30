using System.Collections.Concurrent;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Numerics;
using System.Runtime.InteropServices;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    private ConcurrentQueue<string>? smokeEditorInputTrace;

    [DllImport("user32.dll", EntryPoint="PostMessageW", ExactSpelling=true)]
    private static extern bool PostPlaytestMessage(nint hwnd, uint message, nuint key, nint data);

    [DllImport("kernel32.dll", EntryPoint="GetCurrentThreadId", ExactSpelling=true)]
    private static extern uint InputSmokeThreadId();
    [DllImport("user32.dll", EntryPoint="GetThreadDesktop", ExactSpelling=true)]
    private static extern nint InputSmokeDesktop(uint threadId);
    [DllImport("user32.dll", EntryPoint="GetUserObjectInformationW", ExactSpelling=true)]
    private static extern bool InputSmokeInfo(nint desktop, int index, out int receivesInput, uint count, out uint required);
    [DllImport("user32.dll", EntryPoint="GetUserObjectInformationW", ExactSpelling=true, CharSet=CharSet.Unicode)]
    private static extern bool InputSmokeName(nint desktop, int index, [Out] System.Text.StringBuilder name, uint count, out uint required);
    [DllImport("user32.dll", EntryPoint="GetForegroundWindow", ExactSpelling=true)]
    private static extern nint InputSmokeForeground();

    private static bool PrivateInputLab()
    {
        var desktop = InputSmokeDesktop(InputSmokeThreadId());
        var name = new System.Text.StringBuilder(256);
        return desktop != 0 && InputSmokeInfo(desktop, 6 /* UOI_IO */, out var io, sizeof(int), out _) && io == 0 &&
            InputSmokeName(desktop, 2 /* UOI_NAME */, name, (uint)name.Capacity * 2, out _) &&
            System.Text.RegularExpressions.Regex.IsMatch(name.ToString(), @"^SlyForgeSeaQA_[a-f0-9]{32}$") &&
            InputSmokeForeground() == 0;
    }

    // --smoke-editor-input DIR [--usa] [--profile-only | --inactive-guard-only]. No desktop-wide
    // injection: the only target is this Studio instance's own F5 child.
    private async Task SmokeEditorPlayInput(string output, string[] arguments)
    {
        if (Directory.EnumerateFileSystemEntries(output).Any() || output.Contains(';'))
            throw new InvalidOperationException("Use an empty evidence directory without a semicolon.");
        var us = arguments.Contains("--usa");
        var game = installedGames.Single(item => item.Region == (us ? "USA" : "Europe"));
        var world = game.Worlds.Single(item => item.Code == "v_ext");
        var trace = new ConcurrentQueue<string>();
        void Check(bool success, string label)
        {
            File.AppendAllText(Path.Combine(output, "input.txt"), (success ? "PASS " : "FAIL ") + label + Environment.NewLine);
            if (!success) throw new InvalidOperationException(label);
        }
        var scratch = Directory.CreateTempSubdirectory("sly-sdk-playtest-");
        try
        {
            // Deliberately swap left and right in the advanced profile. Both
            // checks would fail on a build that copies Settings.ini alone.
            const string settings = "[Graphics]\nInternal Resolution = 480\n[Mouse]\nMouse Camera = On\nRaw Input = Off\n" +
                "Camera Sensitivity = 110\n[Keyboard]\nCamera Right = J\n";
            const string actions = """
                {"version":1,"revision":2,"enabled":true,"actions":{"move_left":{"keyboard":68,"controller":14},"move_right":{"keyboard":65,"controller":12}}}
                """;
            var source = scratch.CreateSubdirectory("Fixture");
            var saves = source.CreateSubdirectory("Saves");
            var ini = Path.Combine(source.FullName, "Settings.ini");
            var controls = Path.Combine(saves.FullName, "advanced_controls.json");
            File.WriteAllText(ini, settings);
            File.WriteAllText(controls, actions);
            File.WriteAllText(Path.Combine(saves.FullName, "slot.dat"), "private");
            File.WriteAllText(Path.Combine(source.FullName, "Debug Mode.ini"), "private");
            game = game with { SettingsPath = ini };
            var runtime = SafeHouseInstallations.GuestRuntime(game);
            var proof = scratch.CreateSubdirectory("Copy");
            var start = SafeHousePlaytest.Prepare(runtime, world, proof, null, new Dictionary<string,byte[]>());
            var profile = Path.Combine(proof.FullName, "Profile");
            var copied = Path.Combine(profile, "Saves", "advanced_controls.json");
            Check(File.ReadAllText(Path.Combine(profile, "Settings.ini")) == settings && File.ReadAllText(copied) == actions &&
                Directory.GetFiles(profile, "*", SearchOption.AllDirectories).Length == 2, "Only settings and action mappings copied");
            File.WriteAllText(copied, "{}");
            Check(File.ReadAllText(controls) == actions, "Changing the test mapping leaves the source intact");
            start.Environment["SLY2N_ROUTE"] = start.Environment["SLY2N_FREECAMAT"] = start.Environment["SLY2N_PCOPT"] = "stale";
            SafeHousePlaytest.UseInteractiveInput(start);
            Check(!start.Environment.ContainsKey("SLY2N_ROUTE") && !start.Environment.ContainsKey("SLY2N_FREECAMAT") &&
                !start.Environment.ContainsKey("SLY2N_PCOPT") && start.ArgumentList.Contains("--world") &&
                !start.ArgumentList.Contains("--camera") && !start.ArgumentList.Contains("--dev-edit"), "Gameplay camera and live input");
            var inactiveOnly = arguments.Contains("--inactive-guard-only");
            if (arguments.Contains("--profile-only"))
            {
                if (inactiveOnly) throw new InvalidOperationException("Choose only one input smoke mode.");
                return;
            }
            if (inactiveOnly)
                Check(PrivateInputLab(), "Inactive guard requires a private non-input QA desktop");
            else
                Check(InputSmokeInfo(InputSmokeDesktop(InputSmokeThreadId()), 6, out var io, sizeof(int), out _) && io != 0,
                    "The foreground input test requires an input desktop. A private guard-only run cannot certify gameplay input.");
            await SafeHousePlaytest.RequireCapability(runtime, "--mod-editor-preview-support", "slyforge-editor-preview/1",
                "This test needs a runtime with embedded input support.", CancellationToken.None, additionalVersion:"slyforge-editor-input/1");

            installedGames = [game];
            UseInstallation(game);
            Run(us ? "language-en" : "language-nl");
            StartProject("Editor input", "Studio QA", demo:false, includeSourceExamples:false);
            recoveryFolder = Path.Combine(output, "drafts");
            Run("worlds");
            Width = 1110; Height = 660;
            OpenWorldSelection(world, "selectnear:-3100,3800,800;wait:22;top;wait:14");
            var session = nativeWorldSession ?? throw new InvalidOperationException("Missing live level editor.");
            await WaitForNativeWorld(session, () => session.Ready && session.Above && session.Scene.Selection?.Primary > 0 &&
                session.Scene.Snapshot != null, TimeSpan.FromSeconds(110));
            var original = RequireSdkEditorWindow(session, dataOnly:false);
            int selected = session.Scene.Selection!.Primary;
            OpenWorldOutliner();
            var inventory = worldOutliner ?? throw new InvalidOperationException("Missing level inventory.");
            inventory.Query.Text = $"#{selected}";
            OpenLevelWorkshop();
            var tools = workshop ?? throw new InvalidOperationException("Missing workshop.");
            tools.Query.Text = $"#{selected}";
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            RefreshWorkshop();
            var play = tools.FileTools.Children.OfType<Button>().Single(button => button.Tag is "play");
            Check(play.IsEnabled && play.IsVisible && play.Content.ToString()!.Contains("F5"), "Workshop offers Play for the loaded level");
            void PressF5(UIElement target)
            {
                var key = new KeyEventArgs(Keyboard.PrimaryDevice, PresentationSource.FromVisual(target)!, Environment.TickCount, Key.F5)
                    { RoutedEvent = Keyboard.PreviewKeyDownEvent };
                target.RaiseEvent(key);
                Check(key.Handled, "F5 handled by " + target.GetType().Name);
            }

            void CheckEditorState(string phase)
            {
                Check(nativeWorldSession == session && WorldEditorSurface.IsVisible &&
                    RequireSdkEditorWindow(session, dataOnly:false) == original, phase + " · same editor viewport");
                Check(session.Above && ReadNativeIndicator(session.Link("projection.txt")) == "top",
                    phase + " · native top view and Studio indicator agree");
                Check(session.Scene.Selection?.Primary == selected, phase + " · same selected object");
                Check(tools.IsVisible && inventory.IsVisible &&
                    tools.Query.Text == $"#{selected}" && inventory.Query.Text == $"#{selected}",
                    phase + " · workshop and inventory visible with both filters");
            }
            CheckEditorState("Before F5");
            smokeEditorInputTrace = trace;
            PressF5(tools);
            var playing = currentEditorPlay ?? throw new InvalidOperationException("Workshop did not launch a test.");
            async Task Until(Func<bool> done, string label, int seconds = 12)
            {
                var clock = Stopwatch.StartNew();
                while (!done() && !playing.IsCompleted && clock.Elapsed.TotalSeconds < seconds) await Task.Delay(35);
                Check(done(), label);
            }
            await Until(() => EditorGame.Attached && IsWindowVisible(EditorGame.View),
                "Game attached and visible inside the Studio host", 100);
            Check(!tools.IsVisible && !inventory.IsVisible && !WorldEditorSurface.IsVisible,
                "Both tool windows and editable scene hidden");
            Check(File.Exists(session.Link("saved.txt")) && !session.Dirty, "Native level snapshot acknowledged before launch");
            Check(ReadNativeIndicator(session.Link("projection.txt")) == "top",
                "Launching the game preserved the editor projection");
            var view = EditorGame.View;
            Check(GetWindowThreadProcessId(view, out var pid) != 0 && pid != Environment.ProcessId &&
                pid == activePlayWindow?.Pid, "The child belongs to this playtest");
            bool Fits() => GetClientRect(view, out var frame) && GetClientRect(EditorGame.Surface.Handle, out var panel) &&
                frame.Right > 300 && frame.Bottom > 220 && Math.Abs(frame.Right-panel.Right)<=1 && Math.Abs(frame.Bottom-panel.Bottom)<=1;
            await Until(Fits, "Viewport fits at minimum width");
            if (inactiveOnly)
            {
                var first = trace.Count;
                bool Bound() => PrivateInputLab() && EditorGame.Attached && !EditorGame.Stopping && EditorGame.View == view &&
                    GetParent(view) == EditorGame.Surface.Handle && IsWindowVisible(view) &&
                    GetWindowThreadProcessId(view, out var now) != 0 && now == pid && now == activePlayWindow?.Pid;
                Check(Bound(), "Private game child and host still match");
                await Until(() => Bound() && EditorGame.Resume.IsVisible && !EditorGame.GameFocused &&
                    trace.Skip(first).Count(line => line.StartsWith("studio-input: focus=")) >= 12 &&
                    trace.Skip(first).Count(line => line.StartsWith("campr ")) >= 12,
                    "Inactive desktop renders with controls released");
                var samples = trace.Where(line => line.StartsWith("studio-input: focus=")).ToArray();
                Check(Bound() && samples.Length >= 12 && samples.All(line =>
                    line.Replace("-0.00", "0.00").StartsWith("studio-input: focus=0 captured=0 mouse=0.00,0.00")),
                    "Inactive desktop never captures or consumes mouse movement");
                CaptureInputHeader("inactive.png", EditorGame.Resume);
                EditorGame.RequestStop();
                await playing.WaitAsync(TimeSpan.FromSeconds(50));
                await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
                Check(!EditorGame.Attached && EditorGame.View == 0 && activePlayWindow == null,
                    "Stop detached the private game");
                CheckEditorState("After Stop");
                Check(!EditorGame.IsPlaying && !playtestRunning && tools.IsVisible && inventory.IsVisible &&
                    WorldEditorSurface.IsVisible && session == nativeWorldSession && session.Above &&
                    session.Scene.Selection?.Primary == selected && RequireSdkEditorWindow(session, dataOnly:false) == original,
                    "Stop restored the same editor and selection");
                Check(File.ReadAllText(controls) == actions && File.ReadAllText(ini) == settings, "No source profile writes");
                File.AppendAllText(Path.Combine(output, "input.txt"),
                    "OPEN Foreground keyboard, capture, release, Resume, camera and Shift+F5 were not exercised." + Environment.NewLine);
                return;
            }
            await Until(() => EditorGame.GameFocused, "Foreground Studio and child keyboard focus");
            await Until(() => EditorGame.ReleaseHint.IsVisible && trace.Any(s => s.StartsWith("studio-input: focus=1 captured=1")) &&
                trace.Count(s => s.StartsWith("campr ")) >= 12, "Real runtime captured focus and rendered gameplay", 50);
            CaptureInputHeader("playing.png", EditorGame.ReleaseHint);
            await ExerciseEditorInput(EditorGame, view, pid, trace, Until, Check, PressF5, () => CaptureInputHeader("released.png", EditorGame.Resume));
            Check(currentEditorPlay == playing && EditorGame.View == view && !tools.IsVisible, "Resuming kept the same game and scene");
            Width = 1310; Height = 790;
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            await Until(Fits, "Child follows the resized Studio client");
            PostEditorInput(EditorGame, view, pid, 0x100, 0x10, 0x002A0001); // Shift
            PostEditorInput(EditorGame, view, pid, 0x100, 0x74, 0x003F0001); // F5
            await playing.WaitAsync(TimeSpan.FromSeconds(50));
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            Check(!EditorGame.Attached && EditorGame.View == 0 && activePlayWindow == null,
                "Shift+F5 detached the game");
            CheckEditorState("After Shift+F5");
            Check(!EditorGame.IsPlaying && !playtestRunning && tools.IsVisible && tools.Query.Text == $"#{selected}" &&
                inventory.IsVisible && inventory.Query.Text == $"#{selected}" &&
                WorldEditorSurface.IsVisible && session == nativeWorldSession && session.Above && session.Scene.Selection?.Primary == selected &&
                RequireSdkEditorWindow(session, dataOnly:false) == original, "Shift+F5 restored the same viewport, projection, selection and filter");
            Check(File.ReadAllText(controls) == actions && File.ReadAllText(ini) == settings, "No source profile writes");
        }
        finally
        {
            if (smokeEditorInputTrace != null && currentEditorPlay is { IsCompleted:false } pending)
            {
                EditorGame.RequestStop();
                await pending.WaitAsync(TimeSpan.FromSeconds(50));
            }
            smokeEditorInputTrace = null;
            File.WriteAllLines(Path.Combine(output, "input-trace.txt"), trace);
            workshop?.Close();
            if (nativeWorldSession is { } open)
            {
                open.DiscardOnClose = true;
                var editor = nativeWorldTask;
                StopNativeWorld();
                await editor.WaitAsync(TimeSpan.FromSeconds(25));
            }
            SafeHousePlaytest.RemoveSession(scratch);
        }

        void CaptureInputHeader(string name, FrameworkElement action)
        {
            UpdateLayout();
            var header = EditorGame.Header;
            var stop = EditorGame.Stop;
            Check(action.IsVisible && action.ActualWidth >= action.DesiredSize.Width - action.Margin.Left - action.Margin.Right - 1 &&
                action.TranslatePoint(new Point(action.ActualWidth,0),header).X <= stop.TranslatePoint(new Point(),header).X &&
                stop.TranslatePoint(new Point(stop.ActualWidth,0),header).X <= header.ActualWidth + 1,
                $"No clipping of input hint or stop action in {name}");
            var dpi = VisualTreeHelper.GetDpi(header);
            var image = new RenderTargetBitmap((int)Math.Ceiling(header.ActualWidth*dpi.DpiScaleX),
                (int)Math.Ceiling(header.ActualHeight*dpi.DpiScaleY),dpi.PixelsPerInchX,dpi.PixelsPerInchY,PixelFormats.Pbgra32);
            image.Render(header);
            var png = new PngBitmapEncoder();
            png.Frames.Add(BitmapFrame.Create(image));
            using var file = File.Create(Path.Combine(output,name));
            png.Save(file);
        }
    }

    private static void PostEditorInput(EditorPlayHost host, nint view, uint pid, uint message, nuint key, nint data)
    {
        if (!host.Attached || host.Stopping || host.View != view || GetParent(view) != host.Surface.Handle ||
            GetWindowThreadProcessId(view, out var current) == 0 || current != pid || !IsWindowVisible(view) ||
            Window.GetWindow(host)?.IsActive != true || !PostPlaytestMessage(view, message, key, data))
            throw new InvalidOperationException("The private foreground game target changed.");
    }

    private static async Task ExerciseEditorInput(EditorPlayHost host, nint view, uint pid, ConcurrentQueue<string> trace,
        Func<Func<bool>,string,int,Task> until, Action<bool,string> check, Action<UIElement> f5, Action captureReleased)
    {
        void KeyEvent(int code, int scan, bool down) => PostEditorInput(host, view, pid, down ? 0x100u : 0x101u,
            (nuint)code, (nint)(1 | (scan << 16) | (down ? 0 : unchecked((int)0xC0000000))));
        bool Seen(int after, string text) => trace.Skip(after).Any(line => line.Replace("-0.00", "0.00").Contains(text, StringComparison.Ordinal));
        Vector3 Position(int first)
        {
            var sample = trace.Last(s => s.StartsWith("campr ",StringComparison.Ordinal)).Split(' ', StringSplitOptions.RemoveEmptyEntries);
            float Value(int index) => float.Parse(sample[index], CultureInfo.InvariantCulture);
            return new(Value(first),Value(first+1),Value(first+2));
        }
        bool HasFrames(int after, int count) => trace.Skip(after).Count(s => s.StartsWith("campr ", StringComparison.Ordinal)) >= count;
        // campr fields 11..13 are the rendered player root, 15..17 are camera direction.
        var oldDirection = Position(15);
        var firstMouse = trace.Count;
        check(GetClientRect(view, out var rect), "Game coordinates available");
        var move = (rect.Right/2 + 38) | ((rect.Bottom/2 - 7) << 16);
        for (int n=0; n<16; n++)
        {
            PostEditorInput(host, view, pid, 0x200, 0, move); // WM_MOUSEMOVE, no global cursor injection
            await Task.Delay(45);
            if (Seen(firstMouse, "mouse=38.00,-7.00") && Vector3.Distance(oldDirection,Position(15)) > .03f) break;
        }
        await until(() => Seen(firstMouse, "mouse=38.00,-7.00") && HasFrames(firstMouse,3),
            "The game sampled the client mouse delta", 10);
        var mouseTurn = Vector3.Distance(oldDirection, Position(15));
        check(mouseTurn > .005f, FormattableString.Invariant($"Mouse changed rendered camera direction by {mouseTurn:F5}"));

        oldDirection = Position(15);
        var firstLook = trace.Count;
        KeyEvent('J', 0x24, true);
        try
        {
            await until(() => Seen(firstLook,"look=1.00,0.00") && HasFrames(firstLook,8) &&
                Vector3.Distance(oldDirection,Position(15)) > .01f, "Remapped Camera Right (J) rotated the rendered view", 10);
        }
        finally { KeyEvent('J', 0x24, false); }
        var distance = 0f;
        foreach (var (key, scan, axis) in new[] {
            ('W', 0x11, "0.00,1.00"), ('A', 0x1E, "1.00,0.00"),
            ('S', 0x1F, "0.00,-1.00"), ('D', 0x20, "-1.00,0.00") })
        {
            var before = Position(11);
            var first = trace.Count;
            KeyEvent(key, scan, true);
            try
            {
                await until(() => Seen(first,"move=" + axis) && HasFrames(first,7), $"{key} reached the assigned movement axis {axis}", 10);
                distance = Math.Max(distance, Vector3.Distance(before, Position(11)));
            }
            finally { KeyEvent(key, scan, false); }
            var released = trace.Count;
            await until(() => Seen(released,"move=0.00,0.00"), $"{key} released", 10);
        }
        check(distance > 1, FormattableString.Invariant($"Rendered player moved up to {distance:F2} cm per press"));

        for (int pass = 0; pass < 3; pass++)
        {
            var start = trace.Count;
            KeyEvent(0x10,0x2A,true); // left Shift
            KeyEvent(0x70,0x3B,true); // F1
            try
            {
                await until(() => !host.GameFocused && host.Resume.IsVisible && Seen(start,"focus=0 captured=0"),
                    "Shift+F1 releases capture and exposes Resume", 10);
            }
            finally { KeyEvent(0x70,0x3B,false); KeyEvent(0x10,0x2A,false); }
            if (pass == 0) captureReleased();
            var resume = trace.Count;
            if (pass == 0) f5(Window.GetWindow(host)!);
            else if (pass == 1) host.Resume.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            else
            {
                PostEditorInput(host, view, pid, 0x201, 1, move); // WM_LBUTTONDOWN / UP
                PostEditorInput(host, view, pid, 0x202, 0, move);
            }
            var method = pass == 0 ? "F5" : pass == 1 ? "Resume button" : "Click in game";
            await until(() => host.GameFocused && host.ReleaseHint.IsVisible && Seen(resume,"focus=1 captured=1"),
                method + " returned control", 10);
        }
    }
}
