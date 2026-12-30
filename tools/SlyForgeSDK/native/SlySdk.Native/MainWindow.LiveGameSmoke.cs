using System.IO;
using System.Diagnostics;
using System.Windows;
using System.Windows.Interop;
using System.Runtime.InteropServices;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Imaging;

namespace SlySdk.Native;

// Limit the failure test to this preview's own registration. Do not change
// desktop settings, invalidate another window or simulate global input.
public sealed partial class LiveGamePreview
{
    internal void DropSmokeRegistration()
    {
        VerifyAccess();
        if (!IsPresenting || DwmUnregisterThumbnail(thumbnail) != 0)
            throw new InvalidOperationException("Failed to revoke the test thumbnail.");
        Refresh();
        if (IsPresenting || Status != "unavailable")
            throw new InvalidOperationException("Lost DWM registration went undetected.");
    }

    [DllImport("user32.dll")] private static extern nint GetForegroundWindow();
    internal bool IsPreviewForeground => owner != null && GetForegroundWindow() == new WindowInteropHelper(owner).Handle;
    internal bool IsGameForeground => IsPresenting && game != null && Matches(source, game.Id) && GetForegroundWindow() == source;
}

public partial class MainWindow
{
    private static bool SmokeGameView => Environment.GetCommandLineArgs().Any(arg => arg is "--smoke-live-view" or "--smoke-live-camera");

    private async Task SmokeGameSelection(string proof, CancellationToken token)
    {
        var path = Path.Combine(proof, "selection.txt");
        void Record(string line) => File.AppendAllText(path, line + Environment.NewLine);
        static void Click(Button button)
        {
            if (!button.IsEnabled) throw new InvalidOperationException("Command unavailable: " + button.Name);
            button.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        }
        async Task Wait(Func<bool> done, string text)
        {
            for (int attempt = 0; attempt < 160 && !done(); ++attempt) await Task.Delay(35, token);
            if (!done()) throw new InvalidOperationException(text + " · " + liveView?.Preview.Status + " · " + liveView?.Hint.Text);
            Record(text + " · pass");
        }
        if (liveView != null || activePlayWindow is not { Inspect:true }) throw new InvalidOperationException("Missing opt-in.");
        Run("language-nl");
        Click(GameToolbarButton);
        var first = liveView ?? throw new InvalidOperationException("Live view did not open.");
        await Wait(() => first.Preview.IsPresenting, "Real game window registered with DWM");
        if (first.Lens.IsVisible != cameraOptIn) throw new InvalidOperationException("Incorrect camera access.");
        var playerRequested = Stopwatch.GetTimestamp();
        Click(first.Player);
        await Wait(() => !inspectorBusy && first.Selection?.Entity.Controlled == true, "Player readback");
        var before = first.Selection!;
        if (before.Entity.Oid != 24 || !before.Matrix.AsSpan(12, 3).SequenceEqual(before.Entity.Position))
            throw new InvalidOperationException("Incorrect controlled transform.");
        Record($"Player roundtrip · {Stopwatch.GetElapsedTime(playerRequested).TotalMilliseconds:F2} ms including poll");
        WriteLayout(first, "selection-nl.png");
        first.Width = first.MinWidth;
        first.Height = first.MinHeight;
        first.FontSize = 16;
        await Task.Delay(250, token);
        WriteLayout(first, "selection-compact.png");
        first.StateChanged += (_, _) => Record("Host " + first.WindowState);
        first.WindowState = WindowState.Minimized;
        await Wait(() => !first.Preview.IsPresenting, "Minimized view detached");
        if (first.Selection != null || first.Entities.Items.Count != 0 || first.Player.IsEnabled || first.Pick.IsEnabled)
            throw new InvalidOperationException("Stale entities or actions survived a lost preview.");
        first.WindowState = WindowState.Normal;
        await Wait(() => first.Preview.IsPresenting, "Restored view registered");
        Click(first.Player);
        await Wait(() => !inspectorBusy && first.Selection != null, "Fresh player on restore");
        if (first.Selection!.Inspection.Frame <= before.Inspection.Frame || first.Selection.Entity.Oid != before.Entity.Oid)
            throw new InvalidOperationException("Player position was not read back from a new frame.");
        Click(first.Pick);
        await Wait(() => first.IsPicking && first.Entities.Items.Count > 0, "Pinned list");
        var disconnected = first.Presentation;
        first.Preview.DropSmokeRegistration();
        if (!disconnected.IsCancellationRequested || first.Player.IsEnabled || first.Pick.IsEnabled)
            throw new InvalidOperationException("A revoked thumbnail kept an active session.");
        await Wait(() => !first.IsPicking && !inspectorBusy && first.Preview.IsPresenting && first.Pick.IsEnabled,
            "DWM registration reacquired after handle loss");
        if (first.Selection != null || first.Entities.Items.Count != 0 || first.Details.Text != "" ||
            first.Presentation == disconnected || first.Presentation.IsCancellationRequested)
            throw new InvalidOperationException("Lost DWM handle restored stale data.");
        Click(first.Pick);
        await Wait(() => first.IsPicking && first.Entities.Items.Count > 0, "New picker after handle loss");
        first.Preview.Visibility = Visibility.Hidden;
        await Wait(() => !first.IsPicking && !inspectorBusy && !first.Preview.IsPresenting, "Disconnected picker released");
        if (first.Entities.Items.Count != 0 || first.Selection != null || first.Details.Text != "")
            throw new InvalidOperationException("Picker data survived preview loss.");
        first.Preview.Visibility = Visibility.Visible;
        await Wait(() => first.Preview.IsPresenting && first.Pick.IsEnabled, "Picker restored");
        Click(first.Pick);
        await Wait(() => first.IsPicking && first.Entities.Items.Count > 0, "Repinned list");
        if (first.Selection != null) throw new InvalidOperationException("Selection crossed a connection.");
        first.Filter.Text = "OID 24 ";
        if (first.Entities.Items.Count == 0) throw new InvalidOperationException("Filter missed player.");
        first.Close();
        await Wait(() => !inspectorBusy && !first.Preview.IsAttached && first.Selection == null && liveView == null,
            "Closing while choosing released the pin and viewer");
        Run("language-en");
        Click(GameToolbarButton);
        var next = liveView ?? throw new InvalidOperationException("Game view did not reopen.");
        await Wait(() => next.Preview.IsPresenting, "Reattached to the same process");
        if (next.Entities.Items.Count != 0 || next.Selection != null)
            throw new InvalidOperationException("Reopening restored a snapshot from an old window.");
        Click(next.Pick);
        await Wait(() => next.IsPicking && next.Entities.Items.Count > 0, "Fresh pin");
        next.Entities.SelectedIndex = next.Entities.Items.Count - 1;
        await Wait(() => !inspectorBusy && next.Selection != null, "Selected row read back");
        var after = next.Selection!;
        if (ReferenceEquals(after.Entity, before.Entity) || after.Inspection.Frame <= before.Inspection.Frame ||
            after.Inspection.Pid != before.Inspection.Pid || after.Inspection.WorldSerial != before.Inspection.WorldSerial ||
            !after.Matrix.AsSpan(12, 3).SequenceEqual(after.Entity.Position))
            throw new InvalidOperationException("Selection reuse or mismatched readback.");
        Record($"PID {after.Inspection.Pid} · world {after.Inspection.WorldSerial} · frame {before.Inspection.Frame} -> {after.Inspection.Frame} · OID {before.Entity.Oid} -> {after.Entity.Oid}");
        await Task.Delay(650, token);
        WriteLayout(next, "selection-en.png");
        Click(next.Pick);
        await Wait(() => next.IsPicking && next.Selection == null, "Previous selection cleared");
        Click(next.Pick);
        await Wait(() => !inspectorBusy && next.Entities.Items.Count == 0, "Pick cancelled");
        if (cameraOptIn)
        {
            await Wait(() => next.Lens.IsVisible && next.LensAngle.IsEnabled && next.LensAction.IsEnabled,
                "Camera available after opt-in");
            var initial = after.Inspection.World?.Camera?.FovY ?? throw new InvalidOperationException("Camera unavailable");
            foreach (bool disconnect in new[] { false, true })
            {
                double angle = disconnect ? 88 : 46;
                next.LensAngle.SetCurrentValue(Slider.ValueProperty, angle);
                if (OutputPane.CameraFov.Value != angle) throw new InvalidOperationException("Live field of view out of sync.");
                Click(next.LensAction);
                await Wait(() => inspectorBusy && cameraReset != null && !next.LensAngle.IsEnabled && next.LensAction.IsEnabled,
                    $"Live FOV {angle} acknowledged");
                if (!Equals(next.LensAction.Content, OutputPane.CameraAction.Content))
                    throw new InvalidOperationException("Incorrect countdown.");
                if (disconnect) next.Preview.Visibility = Visibility.Hidden;
                else Click(next.LensAction);
                await Wait(() => !inspectorBusy && cameraReset == null && OutputPane.CameraFov.IsEnabled,
                    disconnect ? "Camera reset on preview loss" : "Camera reset by user");
                if (disconnect) next.Preview.Visibility = Visibility.Visible;
                await Wait(() => next.Player.IsEnabled, "Camera test player enabled");
                Click(next.Player);
                await Wait(() => !inspectorBusy && next.Selection?.Inspection.World?.Camera != null, "Camera state reread");
                var fov = next.Selection!.Inspection.World!.Camera!.FovY;
                if (Math.Abs(fov-initial) > .1f || next.Selection.Inspection.WorldSerial != after.Inspection.WorldSerial)
                    throw new InvalidOperationException($"Camera still overridden after reset ({initial} → {fov}).");
                Record($"Camera FOV · {initial}° → {angle}° → {fov}°");
            }
        }
        if (Environment.GetEnvironmentVariable("SLYFORGE_SMOKE_TIME_RESTORE") == "1")
        {
            // The test runner captures only this SDK window. Wait until it has
            // finished sampling uninterrupted gameplay before hiding the surface.
            var ready = Path.Combine(Directory.GetParent(proof)!.FullName, "capture.ready");
            await Wait(() => File.Exists(ready), "Capture listener ready");
            var container = (Grid)next.Preview.Parent;
            var oldBrush = container.Background;
            var trace = new List<string> { $"frequency {Stopwatch.Frequency}", $"pid {Environment.ProcessId}" };
            try
            {
                for (int i = 0; i < 3; ++i)
                {
                    // WGC emits on change. Two distinct shades give the checker two
                    // independent samples while the DWM thumbnail is unregistered.
                    container.Background = new SolidColorBrush(Color.FromRgb(60, 38, 107));
                    next.Preview.Visibility = Visibility.Hidden;
                    if (next.Preview.IsPresenting || next.Selection != null || next.Player.IsEnabled)
                        throw new InvalidOperationException("The detached preview still exposes a stale view.");
                    await Task.Delay(180, token);
                    container.Background = new SolidColorBrush(Color.FromRgb(70, 48, 117));
                    await Task.Delay(180, token);
                    var start = Stopwatch.GetTimestamp();
                    next.Preview.Visibility = Visibility.Visible;
                    await Wait(() => next.Preview.IsPresenting && next.Player.IsEnabled, "Restored live surface");
                    var clicked = Stopwatch.GetTimestamp();
                    Click(next.Player);
                    await Wait(() => !inspectorBusy && next.Selection?.Entity.Controlled == true, "Player reread");
                    var result = next.Selection!;
                    if (result.Inspection.Frame <= after.Inspection.Frame || result.Inspection.Pid != after.Inspection.Pid ||
                        result.Inspection.WorldSerial != after.Inspection.WorldSerial || result.Entity.Oid != before.Entity.Oid ||
                        !result.Matrix.AsSpan(12, 3).SequenceEqual(result.Entity.Position))
                        throw new InvalidOperationException("Invalid post-restore readback.");
                    trace.Add($"restore {start} {clicked} {Stopwatch.GetTimestamp()} {result.Inspection.Frame}");
                    after = result;
                    await Task.Delay(280, token);
                }
            }
            finally
            {
                container.Background = oldBrush;
                next.Preview.Visibility = Visibility.Visible;
                File.WriteAllLines(Path.Combine(proof, "restore.txt"), trace);
            }
        }
        if (Environment.GetEnvironmentVariable("SLYFORGE_SMOKE_FOCUS") == "1")
        {
            if (next.Preview.IsPreviewForeground)
            {
                Click(next.FocusButton);
                await Wait(() => next.Preview.IsGameForeground, "Focus game selected this test process");
            }
            else Record("Focus check skipped because the preview was not in the foreground.");
        }
        // Close on process exit exercises the same owner cleanup as a manual test.

        void WriteLayout(LiveGameWindow view, string file)
        {
            // WPF only. The DWM-composited surface is a separate native visual.
            view.UpdateLayout();
            foreach (var b in new[] { view.FocusLabel, view.PlayerLabel, view.PickLabel, view.DisplayStatus })
                if (!b.IsVisible || b.ActualWidth + b.Margin.Left + b.Margin.Right + 1 < b.DesiredSize.Width ||
                    b.ActualHeight + b.Margin.Top + b.Margin.Bottom + 1 < b.DesiredSize.Height)
                    throw new InvalidOperationException($"Clipped control: {b.Name} {b.RenderSize} vs {b.DesiredSize}.");
            if (cameraOptIn && (!view.Lens.IsVisible || view.Lens.ActualWidth + 1 < view.Lens.DesiredSize.Width - view.Lens.Margin.Left - view.Lens.Margin.Right
                || view.LensAction.ActualWidth < 99 || view.LensAngle.ActualWidth < 114))
                throw new InvalidOperationException("Live camera controls clipped.");
            var element = (FrameworkElement)view.Content;
            var dpi = VisualTreeHelper.GetDpi(element);
            var bitmap = new RenderTargetBitmap((int)(element.ActualWidth*dpi.DpiScaleX), (int)(element.ActualHeight*dpi.DpiScaleY),
                dpi.PixelsPerInchX, dpi.PixelsPerInchY, PixelFormats.Pbgra32);
            bitmap.Render(element);
            var encoder = new PngBitmapEncoder();
            encoder.Frames.Add(BitmapFrame.Create(bitmap));
            using var stream = File.Create(Path.Combine(proof, file));
            encoder.Save(stream);
        }
    }
}
