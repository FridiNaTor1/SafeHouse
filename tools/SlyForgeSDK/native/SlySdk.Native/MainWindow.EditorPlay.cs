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
        ObjectSamples.Mode(project) == null && !SeaTrial.IsProject(project) &&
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
        preparingEditorPlay = true;
        try
        {
            // Complete any queued inspector action. Flush the live scene to the
            // in-memory archive even if this was the first edit since opening.
            await view.Commands;
            if (PlayableEditor != view || playtestRunning) return;
            SyncNativeAtmosphere();
            if (view.Dirty && !await SaveNativeWorldEdits()) return;
            if (PlayableEditor != view || view.Dirty) return;
            var action = DescribePlaytestAction();
            if (!action.Enabled) { LogBuild(action.ToolTip, OutputLevel.Warning); return; }
            await PlaytestAsync(target: view.World, originalWorld: action.Original, editorSession: view, inEditor: EditorGame);
        }
        catch (OperationCanceledException) when (view.Stop.IsCancellationRequested) { }
        catch (Exception issue) { LogBuild(issue.Message, OutputLevel.Error); }
        finally { preparingEditorPlay = false; }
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
        try
        {
            await SafeHousePlaytest.RequireCapability(game, "--mod-editor-preview-support", unsupported, unsupported,
                view?.Stop.Token ?? CancellationToken.None);
        }
        catch (InvalidOperationException ex) when (ex.Message == unsupported)
        {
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
            WorldEditorSurface.Focus();
    }
}
