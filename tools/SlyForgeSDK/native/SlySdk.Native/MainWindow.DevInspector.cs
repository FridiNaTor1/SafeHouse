using System.Windows;
using System.Windows.Controls;

namespace SlySdk.Native;

public partial class MainWindow
{
    private int? inspectorPid;
    private DevInspection? lastInspection;
    private bool inspectorBusy;
    private bool cameraOptIn;
    private CancellationTokenSource? cameraReset;
    private static readonly GridLength CameraOutputHeight = new(185);

    private void UpdateInspectorAction(string? reason)
    {
        bool live = inspectorPid.HasValue;
        DevInspectSeparator.Visibility = DevInspectMenu.Visibility =
            live || IsGuestProject ? Visibility.Visible : Visibility.Collapsed;
        DevInspectMenu.Header = live
            ? T("Teststatus vernieuwen", "Refresh Test World status")
            : T("Start test met inspectie", "Start test with inspection");
        DevInspectMenu.IsEnabled = !inspectorBusy && liveTest?.Busy != true && (live || reason == null);
        DevInspectMenu.ToolTip = live
            ? T("Vernieuw Testwereld. Volg meldingen via Gebeurtenissen en meet mods via Profiler.",
                "Refresh Test World. Follow activity in Events and measure mods in Profiler.")
            : reason ?? ShortcutTip("Sta voor deze test lokale leestoegang toe. F5 blijft privé.",
                "Allow local read access for this test. F5 keeps inspection off.");
        ToolTipService.SetShowOnDisabled(DevInspectMenu, true);
        DevCameraMenu.Visibility = IsGuestProject && !live ? Visibility.Visible : Visibility.Collapsed;
        DevCameraMenu.Header = T("Start test met camerapreview", "Start test with camera preview");
        DevCameraMenu.IsEnabled = reason == null && !inspectorBusy;
        DevCameraMenu.ToolTip = reason ?? T(
            "Sta lokale inspectie en tijdelijke wijzigingen van de beeldhoek toe in deze Testwereld.",
            "Allow local inspection and temporary field of view changes in this Test World.");
        ToolTipService.SetShowOnDisabled(DevCameraMenu, true);
    }

    private async void InspectTestWorld(object sender, RoutedEventArgs e)
    {
        if (inspectorBusy || liveTest?.Busy == true) return;
        if (inspectorPid is int pid) await ReadInspector(pid, false, CancellationToken.None);
        else if (IsGuestProject && !playtestRunning) await PlaytestAsync(testWorld:true, inspect:true);
    }

    private async void StartCameraTest(object sender, RoutedEventArgs e)
    {
        if (IsGuestProject && !playtestRunning && !inspectorBusy)
            await PlaytestAsync(testWorld:true, inspect:true, cameraPreview:true);
    }

    private void PreviewTestCamera(float fovY) => PreviewTestCamera(fovY, CancellationToken.None);

    private async void PreviewTestCamera(float fovY, CancellationToken presentation)
    {
        if (inspectorBusy || !cameraOptIn || inspectorPid is not int pid ||
            lastInspection is not { Protocol:3, Write:true, World: { Camera:not null, Paused:false } } state || state.Pid != pid) return;
        using var reset = CancellationTokenSource.CreateLinkedTokenSource(presentation);
        cameraReset = reset;
        inspectorBusy = true;
        UpdateTestWorldControls();
        OutputPane.SetWorldState(true, true);
        var countdown = new Progress<int>(left => {
            if (inspectorPid == pid && cameraReset == reset) OutputPane.SetCameraCountdown(left);
        });
        bool failed = true;
        try
        {
            await OutputPane.MonitorRead;
            if (inspectorPid != pid || reset.IsCancellationRequested) return;
            await DevClient.PreviewCameraAsync(pid, fovY, DevClient.PreviewSeconds, reset.Token, state.WorldSerial, countdown);
            failed = false;
            if (inspectorPid == pid)
                LogBuild(T($"Camera hersteld na preview van {fovY}°.", $"Camera reset after the {fovY}° preview."));
        }
        catch (OperationCanceledException) when (reset.IsCancellationRequested) { }
        catch (InvalidOperationException)
        {
            if (inspectorPid == pid)
                LogBuild(T("Preview of herstel niet bevestigd. Verbinding gesloten. Vernieuw de teststatus.",
                    "Preview or reset unconfirmed. Connection closed. Refresh Test World status."), OutputLevel.Warning);
        }
        finally
        {
            cameraReset = null;
            inspectorBusy = false;
            if (inspectorPid == pid) OutputPane.SetWorldState(true, false, failed);
            UpdateTestWorldControls();
        }
    }

    private async Task WatchInspector(int pid, CancellationToken token, string? proof, bool cameraPreview)
    {
        inspectorPid = pid;
        OutputPane.MonitorSession = token;
        cameraOptIn = cameraPreview;
        if (cameraPreview && Shell.RowDefinitions[4].ActualHeight < CameraOutputHeight.Value)
            Shell.RowDefinitions[4].Height = CameraOutputHeight;
        lastInspection = null;
        await ReadInspector(pid, true, token);
        if (proof == null || !IsSmokeTest()) return;
        if (liveTest != null)
        {
            await SmokeLiveChanges(liveTest, proof);
            return;
        }
        if (lastInspection is not { World: not null } before || !OutputPane.WorldRefresh.IsEnabled)
            throw new InvalidOperationException("No initial inspector snapshot.");
        if (before.Write != cameraPreview)
            throw new InvalidOperationException($"Unexpected camera permission for protocol {before.Protocol}.");
        // The first switch from the build log creates the ScrollViewer's visual children during layout.
        OutputPane.UpdateLayout();
        if (OutputPane.CameraPanel.IsVisible != cameraPreview)
            throw new InvalidOperationException($"Unexpected camera panel visibility. World tab visible: {OutputPane.WorldPanel.IsVisible}.");
        if (cameraPreview) await SmokeCameraControls(proof, token);
        // A fast headless session can end while encoding the window image.
        // Issue the real refresh first. Consecutive reads can hit the same frame.
        for (int attempt = 0; attempt < 4 && !token.IsCancellationRequested; ++attempt)
        {
            await Task.Delay(50);
            if (token.IsCancellationRequested) break;
            OutputPane.WorldRefresh.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            for (var wait = 0; inspectorBusy && wait < 250; ++wait) await Task.Delay(25);
            if (lastInspection?.Frame != before.Frame) break;
        }
        if (lastInspection is not { World: not null } after || after.Frame <= before.Frame ||
            before.WorldSerial != after.WorldSerial || !OutputPane.WorldRefresh.IsEnabled)
            throw new InvalidOperationException("The inspector did not refresh during gameplay.");
        await SmokeEvents(after, proof);
        if (SmokeGameView) await SmokeGameSelection(proof, token);
        OutputPane.WorldTab.IsChecked = true;
        await Capture(System.IO.Path.Combine(proof,"connected.png"));
        System.IO.File.WriteAllText(System.IO.Path.Combine(proof,"refresh.txt"), $"{before.Frame} -> {after.Frame}");
    }

    private async Task SmokeCameraControls(string proof, CancellationToken token)
    {
        var action = OutputPane.CameraAction;
        if (!action.IsEnabled) throw new InvalidOperationException("Camera preview is unavailable.");
        OutputPane.CameraFov.Value = 78;
        action.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        for (int wait = 0; inspectorBusy && !action.IsEnabled && wait < 250; ++wait) await Task.Delay(25, token);
        if (!inspectorBusy || !action.IsEnabled || OutputPane.CameraFov.IsEnabled || OutputPane.WorldRefresh.IsEnabled)
            throw new InvalidOperationException("No camera preview acknowledgement.");
        await Capture(System.IO.Path.Combine(proof,"camera-active.png"));
        OutputPane.ProfileTab.IsChecked = true;
        if (OutputPane.ProfileRefresh.IsEnabled || !OutputPane.MonitorRead.IsCompleted || OutputPane.ProfileSample != null)
            throw new InvalidOperationException("Profiler interfered with the active camera preview.");
        OutputPane.WorldTab.IsChecked = true;
        if (!inspectorBusy || !action.IsEnabled) throw new InvalidOperationException("Preview ended before reset.");
        action.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        for (int wait = 0; inspectorBusy && wait < 250; ++wait) await Task.Delay(25, token);
        if (inspectorBusy || !action.IsEnabled || !OutputPane.CameraFov.IsEnabled || !OutputPane.WorldRefresh.IsEnabled)
            throw new InvalidOperationException("Camera reset was not confirmed.");
        Run("language-en");
        Width = 1080;
        Height = 740;
        await Capture(System.IO.Path.Combine(proof,"camera-reset-en.png"));
    }

    private async Task ReadInspector(int pid, bool starting, CancellationToken token)
    {
        inspectorBusy = true;
        UpdateTestWorldControls();
        // A main-window refresh can race a minimized or replaced preview.
        var view = liveView;
        var presentation = view?.Presentation;
        if (starting) OutputPane.ShowBuildLog();
        OutputPane.SetWorldState(true, true);
        bool failed = true;
        try
        {
            // Poll for a published session only during startup. Never attach to a different game.
            await OutputPane.MonitorRead;
            for (int i = 0; i < (starting ? 120 : 1) && inspectorPid == pid; ++i)
            {
                if (starting) await Task.Delay(250, token);
                if (inspectorPid != pid) return;
                if (starting && !await Task.Run(() => DevClient.Discover().Contains(pid), token)) continue;
                var state = await Task.Run(() => DevClient.InspectAsync(pid, token), token);
                if (inspectorPid != pid || token.IsCancellationRequested) return;
                if (liveTest != null ? !SupportsLiveReload(state) : state.Write && (!cameraOptIn || state.Protocol != 3))
                    throw new InvalidOperationException();
                if (starting && (state.Frame == 0 || liveTest != null && !state.InWorld)) continue;
                lastInspection = state;
                failed = false;
                var worldCode = activeInstallation?.Worlds.FirstOrDefault(w => w.Record == state.World?.Record)?.Code;
                OutputPane.ShowInspection(state, worldCode);
                if (presentation is { IsCancellationRequested:false } && view == liveView)
                    view!.ShowSnapshot(state);
                var location = state.InWorld ? T($"wereldinstantie {state.WorldSerial}", $"world instance {state.WorldSerial}")
                    : T("wereld wordt geladen", "loading world");
                LogBuild($"SafeHouse · PID {pid} · {location} · frame {state.Frame} · " +
                    (liveTest != null ? "live test" :
                        state.Write ? T("camerapreview toegestaan", "camera preview allowed") : T("alleen lezen", "read only")));
                if (cameraOptIn && !state.Write) LogBuild(T("Deze runtime ondersteunt alleen lezen.",
                    "This runtime only supports inspection."), OutputLevel.Warning);
                if (starting && liveTest != null)
                    LogBuild(T("Bewerk je C++-code en kies Herladen om de wijziging in deze test te gebruiken.",
                        "Edit your C++ code and choose Reload to apply changes in this test."));
                else if (starting) LogBuild(T("Debug → Teststatus vernieuwen om opnieuw te lezen.",
                    "Use Debug → Refresh Test World status to read again."));
                return;
            }
            if (inspectorPid == pid) LogBuild(T("Testwereld nog niet bereikbaar. Vernieuw via Debug.",
                "Test World is not ready yet. Refresh from Debug."), OutputLevel.Warning);
        }
        catch (OperationCanceledException) when (token.IsCancellationRequested) { }
        catch (InvalidOperationException)
        {
            if (inspectorPid == pid && !token.IsCancellationRequested)
                LogBuild(T("Geen verbinding met de lokale test. Vernieuw via Debug.",
                    "Cannot connect to the local test. Refresh from Debug."), OutputLevel.Warning);
        }
        finally
        {
            inspectorBusy = false;
            if (failed && inspectorPid == pid)
            {
                lastInspection = null;
                if (presentation is { IsCancellationRequested:false } && view == liveView)
                    view!.Failed(T("Verbinding verbroken. Kies opnieuw om een verse opname te laden.",
                    "Disconnected. Pick again to load a fresh snapshot."));
            }
            if (inspectorPid == pid) OutputPane.SetWorldState(true, false, failed);
            UpdateTestWorldControls();
        }
    }
}
