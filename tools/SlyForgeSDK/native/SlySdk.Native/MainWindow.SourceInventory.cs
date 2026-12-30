using System.IO;

namespace SlySdk.Native;

public partial class MainWindow
{
    // The editor can replace a request while the user scrolls. Keep just the
    // latest visible page, without restarting an in-flight batch on each tick.
    private sealed class SourceInventory
    {
        internal SafeHouseSourceWorld Cache { get; } = new();
        internal SafeHouseSourceWorld.Request? Next, Active;
        internal Task Running = Task.CompletedTask;
        internal CancellationTokenSource? Cancel;

        internal async Task StopAsync()
        {
            Next = null;
            Cancel?.Cancel();
            await Running; // The session owns the link directory until the child has exited.
        }
    }

    private void PollSourceInventory(NativeWorldSession session)
    {
        var queue = session.Inventory;
        if (preparingEditorPlay || playtestRunning || EditorGame.IsPlaying || !LiveWorldVisible || current != "worlds")
        {
            if (queue.Active is { Action: "preview" or "scan" } active && queue.Cancel?.IsCancellationRequested == false)
            {
                queue.Next ??= active;
                queue.Cancel?.Cancel();
            }
            return;
        }
        if (savingNativeWorld || environmentDialogOpen || applyingEnvironment != null || closingNativeWorld) return;
        if (SafeHouseSourceWorld.Take(session.Game, session.World, session.LinkDirectory) is { } incoming)
        {
            queue.Next = incoming.Action == "cancel" ? null : incoming;
            if (incoming.Fresh || incoming.Action is "open" or "cancel" || incoming.World != queue.Active?.World ||
                incoming.Hash != queue.Active?.Hash) queue.Cancel?.Cancel();
        }
        if (!queue.Running.IsCompleted || queue.Next is not { } next) return;
        queue.Next = null;
        queue.Running = ServiceSourceInventory(session, next);
    }

    private async Task ServiceSourceInventory(NativeWorldSession session, SafeHouseSourceWorld.Request request)
    {
        var queue = session.Inventory;
        using var source = CancellationTokenSource.CreateLinkedTokenSource(session.Stop.Token);
        queue.Cancel = source;
        queue.Active = request;
        var token = source.Token;
        bool succeeded = false;
        try
        {
            await Task.Run(() => queue.Cache.ProcessAsync(session.Game, session.LinkDirectory, request, token), token);
            token.ThrowIfCancellationRequested();
            succeeded = true;
            // Only a deliberate Open command may leave this level. Use exactly
            // the same unsaved-changes dialog as the normal level browser.
            if (request.Action == "open" && session == nativeWorldSession && session.Game == activeInstallation &&
                activeWorld == session.World && current == "worlds" && LiveWorldVisible && !closingNativeWorld &&
                !playtestRunning && !preparingEditorPlay && !EditorGame.IsPlaying && !environmentDialogOpen &&
                !File.Exists(session.Link("inventory-request.json")))
                OpenWorldSelection(request.World, preferEditor: true);
        }
        catch (OperationCanceledException) when (token.IsCancellationRequested) { }
        catch (Exception issue)
        {
            if (session != nativeWorldSession || token.IsCancellationRequested) return;
            var message = issue is TimeoutException
                ? T("Het laden duurde te lang. Probeer opnieuw.", "Loading took too long. Try again.")
                : T("Kan dit bronlevel niet laden. Controleer de gekoppelde speldata en de editor.",
                    "Cannot load this source level. Check the linked game data and the editor.");
            Try(() => SafeHouseSourceWorld.Report(session.LinkDirectory, request.World, message));
            LogBuild($"{request.World.Code} · {message} {issue.Message}", OutputLevel.Warning);
        }
        finally
        {
            if (session == nativeWorldSession && !token.IsCancellationRequested)
                Try(() => SafeHouseSourceWorld.Complete(session.LinkDirectory, request, succeeded));
            queue.Active = null;
            queue.Cancel = null;
            // A declined unsaved-changes dialog leaves the old inventory open.
            // Let it submit previews again only after this request is resolved.
            if (request.Action == "open")
                Try(() => File.WriteAllText(session.Link("inventory-open.done"), ""));
        }
    }
}
