using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Windows;
using System.Windows.Input;

namespace SlySdk.Native;

public partial class MainWindow
{
    private bool preparingEditorPlay;
    private Task? currentEditorPlay;

    // These samples have their own launch world and their own input contract.
    // The regular scene editor always plays the selected record, never a fallback.
    private NativeWorldSession? PlayableEditor =>
        current == "worlds" && LiveWorldVisible && !PlayDesignedLevel &&
        nativeWorldSession is { Ready: true } view && view.World == activeWorld &&
        view.Game.Region == activeInstallation?.Region && !view.Stop.IsCancellationRequested &&
        ObjectSamples.Mode(project) == null && !SeaTrial.IsProject(project) && !ArenaTestWorld &&
        !IsJetpackProject && !(HasVehicleAppearance && !HasVehicleAddon) &&
        view.World.Code is not ("dvd_menu" or "sampler_menu") ? view : null;

    private void PollEditorPlay(NativeWorldSession session)
    {
        var path = session.Link("play.request");
        if (!File.Exists(path)) return;
        var marker = ReadNativeIndicator(path);
        if (marker == null) return;
        try { File.Delete(path); }
        catch (IOException) { return; }
        catch (UnauthorizedAccessException) { return; }
        if (!ulong.TryParse(marker, NumberStyles.None, CultureInfo.InvariantCulture, out var serial) ||
            serial <= session.LastPlayRequest) return;
        session.LastPlayRequest = serial;
        if (current != "worlds" || !LiveWorldVisible || session != nativeWorldSession ||
            activeWorld != session.World || preparingEditorPlay || playtestRunning || savingNativeWorld ||
            !IsEnabled || !session.Ready || session.Stop.IsCancellationRequested) return;
        Run("playtest");
    }

    private async Task PlayCurrentLevel(NativeWorldSession view)
    {
        if (preparingEditorPlay || playtestRunning || savingNativeWorld) return;
        if (workshopBusy)
        {
            LogBuild(T("Wacht even tot de objectwijziging is toegepast.", "Wait for the object edit to finish."), OutputLevel.Warning);
            return;
        }
        preparingEditorPlay = true;
        // Owned tool windows otherwise stay on top of the game and can
        // still edit the snapshot. Hide without losing filters or drafts.
        var panes = new Window?[] { workshop, worldOutliner }.OfType<Window>().Where(pane => pane.IsVisible)
            .Select(pane => (Window:pane, Active:pane.IsActive)).OrderBy(pane => pane.Active).ToArray();
        try
        {
            // The workshop can own the keyboard when the user presses F5.
            // Transfer activation to its owner before hiding the active tool.
            // This happens synchronously, never after loading or after Alt+Tab.
            if (panes.Any(pane => pane.Active && pane.Window.Owner == this) && IsVisible)
                Activate();
            foreach (var pane in panes) pane.Window.Hide();
            // Commands completes when the files are posted. The engine claims
            // them before it applies them, then checks save.txt on that same
            // thread. Await the native save ACK even if dirty.txt hasn't been
            // written yet, or F5 immediately after Duplicate can miss an edit.
            await view.Commands;
            await WaitForNativeWorld(view, () => !File.Exists(view.Link("scene-command.txt")) &&
                !File.Exists(view.Link("action.txt")), TimeSpan.FromSeconds(15));
            if (PlayableEditor != view || playtestRunning) return;
            SyncNativeAtmosphere();
            if (!await SaveNativeWorldEdits()) return;
            if (PlayableEditor != view || view.Dirty) return;
            var action = DescribePlaytestAction();
            if (!action.Enabled) { LogBuild(action.ToolTip, OutputLevel.Warning); return; }
            await PlaytestAsync(target: view.World, originalWorld: action.Original, editorSession: view, inEditor: EditorGame);
        }
        catch (OperationCanceledException) when (view.Stop.IsCancellationRequested) { }
        catch (Exception issue) { LogBuild(issue.Message, OutputLevel.Error); }
        finally
        {
            preparingEditorPlay = false;
            foreach (var (pane, active) in panes)
            {
                if (!IsVisible || closingNativeWorld || (pane != workshop && pane != worldOutliner)) continue;
                var previous = pane.ShowActivated;
                try
                {
                    pane.ShowActivated = active && IsActive;
                    pane.Show();
                    if (pane == workshop) RefreshWorkshop();
                }
                finally { pane.ShowActivated = previous; }
            }
        }
    }

    private void CheckEditorPlay(NativeWorldSession? view, SafeHouseInstallations.Installation game,
        SafeHouseInstallations.World? world)
    {
        if (view == null) return;
        if (PlayableEditor != view || view.Dirty || view.Game.Region != game.Region || view.World != world)
            throw new InvalidOperationException(T("Het level is intussen gewijzigd. Start opnieuw met Spelen.",
                "The level changed while preparing this test. Press Play again."));
    }

    private async Task<bool> PrepareGameView(EditorPlayHost host, NativeWorldSession? view,
        SafeHouseInstallations.Installation game, SafeHouseInstallations.World? world,
        ProcessStartInfo start, string title)
    {
        const string unsupported = "slyforge-editor-preview/1";
        if (!IsSmokeTest() || smokeEditorInputTrace != null) SafeHousePlaytest.UseInteractiveInput(start);
        try
        {
            // Older viewport builds present a picture, but treat the top-level
            // Studio window as the input target. Let those play standalone.
            await SafeHousePlaytest.RequireCapability(game, "--mod-editor-preview-support", unsupported, unsupported,
                view?.Stop.Token ?? CancellationToken.None, additionalVersion: "slyforge-editor-input/1");
        }
        catch (InvalidOperationException ex) when (ex.Message == unsupported)
        {
            if (host == ShaderGame) throw new InvalidOperationException(PipelinePlaytestWarning);
            LogBuild(T("Deze oudere SafeHouse-versie opent een apart speelvenster. Je editor blijft open.",
                       "This earlier SafeHouse build opens a separate play window. Your editor stays open."), OutputLevel.Warning);
            return false;
        }
        CheckEditorPlay(view, game, world);
        if (host == EditorGame)
        {
            Shell.IsHitTestVisible = false;
            WorldEditorSurface.Visibility = Visibility.Hidden;
        }
        await host.Prepare(start, title, GameLabel(game), settings.Language != "en");
        CheckEditorPlay(view, game, world);
        return true;
    }

    private void RestoreGameView(EditorPlayHost? host)
    {
        if (host == null) return;
        bool active = host.IsPlaying;
        host.End();
        if (host != EditorGame) return;
        Shell.IsHitTestVisible = true;
        UpdateWorldLoading();
        if (active && LiveWorldVisible && IsActive && WorldEditorSurface.IsVisible)
            EditorPlayHost.RestoreEditorFocus(WorldEditorSurface);
    }
}
