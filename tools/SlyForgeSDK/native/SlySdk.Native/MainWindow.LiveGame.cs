using System.Windows;
using System.Windows.Automation;
using System.Windows.Media;

namespace SlySdk.Native;

public partial class MainWindow
{
    private sealed record PlayWindow(int Pid, DateTime Started, bool Inspect, bool TestWorld, bool FreeRoam,
        string? LevelCode, CancellationToken Stop);

    private string ViewTitle(PlayWindow game) => game.TestWorld ? T("Testwereld", "Test World")
        : game.FreeRoam ? FreeRoamLabel : game.LevelCode ?? T("Start van de game", "Game boot");
    private PlayWindow? activePlayWindow;
    private LiveGameWindow? liveView;

    private void PlayOrView(object sender, RoutedEventArgs e)
    {
        if (activePlayWindow is not { } game) { Command(sender, e); return; }
        if (game.Stop.IsCancellationRequested) return;
        Try(() =>
        {
            if (liveView is { } open)
            {
                if (open.WindowState == WindowState.Minimized) open.WindowState = WindowState.Normal;
                open.Activate();
                return;
            }
            var view = new LiveGameWindow(settings.Language == "en", game.Pid, game.Started, game.Inspect, ViewTitle(game))
            {
                Owner = this, FontSize = FontSize
            };
            liveView = view;
            view.Closed += (_, _) => { if (liveView == view) liveView = null; };
            if (game.Inspect)
            {
                // A new connection must read a new snapshot, even for the same PID.
                view.ReadRequested += player => _ = ReadLiveSelection(game, view, player);
                if (cameraOptIn)
                    view.ConnectCamera(OutputPane, () =>
                    {
                        if (view != liveView || game != activePlayWindow || !view.Preview.IsPresenting ||
                            game.Stop.IsCancellationRequested || !cameraOptIn || inspectorPid != game.Pid) return;
                        if (cameraReset is { } preview) preview.Cancel();
                        else PreviewTestCamera((float)OutputPane.CameraFov.Value, view.Presentation);
                    });
            }
            view.Show();
        });
    }

    private void UpdateLiveGameButton()
    {
        if (activePlayWindow is not { } game || game.Stop.IsCancellationRequested) return;
        GameToolbarLabel.Text = T("Live game", "Live Game");
        GameToolbarGlyph.Data = (Geometry)FindResource("ViewportIcon");
        GameToolbarButton.IsEnabled = true;
        GameToolbarButton.ToolTip = ViewTitle(game) + "\n" + T(
            "Toon het gamevenster in SlyForge. Sluit de weergave om het delen te stoppen.",
            "Show this game window inside SlyForge. Close the preview to stop sharing.");
        AutomationProperties.SetName(GameToolbarButton, GameToolbarLabel.Text);
    }

    private async Task ReadLiveSelection(PlayWindow game, LiveGameWindow view, bool player)
    {
        if (!game.Inspect || activePlayWindow != game || view != liveView || game.Stop.IsCancellationRequested) return;
        var presentation = view.Presentation;
        if (presentation.IsCancellationRequested) return;
        if (inspectorBusy || inspectorPid != game.Pid || liveTest?.Busy == true)
        {
            view.Failed(T("Wacht tot de huidige testactie klaar is.", "Wait for the current test operation to finish."));
            return;
        }
        using var session = CancellationTokenSource.CreateLinkedTokenSource(game.Stop, view.ClosedToken, presentation);
        var token = session.Token;
        bool allowCamera = cameraOptIn, allowReload = liveTest != null;
        inspectorBusy = true;
        OutputPane.SetWorldState(true, true);
        UpdateTestWorldControls();
        view.BeginRead();
        bool failed = false;
        try
        {
            await OutputPane.MonitorRead;
            var selection = await Task.Run(() => DevClient.SelectAsync(game.Pid, (sample, cancel) =>
            {
                if (sample.Pid != game.Pid || sample.World == null || !sample.Read ||
                    (sample.Write && !(allowCamera && sample.Protocol == 3 || allowReload && SupportsLiveReload(sample))))
                    throw new InvalidOperationException();
                if (player) return Task.FromResult(sample.World.Entities.SingleOrDefault(row => row.Controlled));
                return Dispatcher.InvokeAsync(() => view.Choose(sample, cancel),
                    System.Windows.Threading.DispatcherPriority.Normal, cancel).Task.Unwrap();
            }, token), token);
            if (token.IsCancellationRequested || game != activePlayWindow || view != liveView) return;
            if (selection == null)
            {
                view.Failed(player ? T("Geen bestuurde speler in deze opname.", "No controlled player in this frame.")
                    : T("Geen object gekozen.", "No object selected."));
                return;
            }

            view.Complete(selection);
            lastInspection = selection.Inspection;
            var code = activeInstallation?.Worlds.FirstOrDefault(w => w.Record == lastInspection.World?.Record)?.Code;
            OutputPane.ShowInspection(lastInspection, code);
        }
        catch (OperationCanceledException) when (token.IsCancellationRequested) { }
        catch (Exception issue)
        {
            if (token.IsCancellationRequested || game != activePlayWindow || view != liveView) return;
            failed = issue is not TimeoutException;
            if (failed) lastInspection = null;
            var message = failed
                ? T("Opname niet meer beschikbaar. Probeer opnieuw zodra de test draait.",
                    "Snapshot unavailable. Try again once the test is running.")
                : T("Keuzetijd verlopen. Kies opnieuw voor een nieuwe opname.",
                    "Selection expired. Pick again to read a fresh snapshot.");
            view.Failed(message);
            LogBuild(message, OutputLevel.Warning);
        }
        finally
        {
            inspectorBusy = false;
            if (view == liveView) view.EndRead();
            if (inspectorPid == game.Pid && !game.Stop.IsCancellationRequested)
                OutputPane.SetWorldState(true, false, failed);
            UpdateTestWorldControls();
        }
    }
}
