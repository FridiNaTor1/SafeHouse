using System.Diagnostics;

namespace SlySdk.Native;

public partial class MainWindow
{
    private sealed record ActorTest(NativeWorldSession Session, ActorRequest Request);

    private async Task TestLevelActor(NativeWorldSession session, LiveSceneObject row, ActorRequest request)
    {
        if (playtestRunning || actorEditorBusy || session != nativeWorldSession || current != "worlds") return;
        try
        {
            if (session.World.Code is "dvd_menu" or "sampler_menu" or SeaTrial.World ||
                SeaTrial.IsProject(project) || ObjectSamples.Mode(project) != null || IsJetpackProject || HasVehicleAppearance)
                throw new InvalidOperationException(ShortcutTip("Gebruik F5 voor de speciale speeltest van dit project.",
                    "Use F5 for this project's dedicated playtest."));
            if (row.Parent != 0 || row.Oid <= 0 || row.Instance is 0 or < -1 ||
                !row.Workshop.HasFlag(LevelAbility.Guard) ||
                session.Scene.Snapshot!.Objects.Count(x => x.Oid == row.Oid && x.Instance == row.Instance) != 1)
                throw new InvalidOperationException(T("Kies één geplaatst personage.", "Select one placed character."));

            var test = new ActorTest(session, request);
            ActorStartPosition(test);
            // A first placement can exist before a project has been created.
            if (session.Dirty && !await SaveNativeWorldEdits()) return;
            if (session != nativeWorldSession || session.Dirty || activeInstallation?.Region != session.Game.Region) return;
            await PlaytestAsync(target: session.World, actorTest: test);
        }
        catch (Exception issue)
        {
            LogBuild(issue.Message, OutputLevel.Error);
            Status.Text = issue.Message;
        }
    }

    // The native editor checks the floor. Match the request to its exact, still selected
    // placement again after saving, building and reviewing any mod permissions.
    private (float X, float Y, float Z, float Heading, float Pan) ActorStartPosition(ActorTest test)
    {
        var (session, request) = test;
        var pick = ReadSceneIndicator<LiveSceneSelection>(session.Link("scene-selection.json"));
        if (pick?.Epoch != request.Epoch || pick.Primary != request.Id ||
            pick.Ids is not [var id] || id != request.Id ||
            pick.Details?.Position is not [var x, var y, var z] ||
            request.At is not [var ax, var ay, var az] || request.Start is not [var sx, var sy, var sz] ||
            !float.IsFinite(x + y + z) || !float.IsFinite(ax + ay + az) || !float.IsFinite(sx + sy + sz) ||
            Math.Abs(ax - x) > 1 || Math.Abs(ay - y) > 1 || Math.Abs(az - z) > 1 ||
            Math.Abs(sz - z) > 225 || (sx - x) * (sx - x) + (sy - y) * (sy - y) is < 299 * 299 or > 650 * 650)
            throw new InvalidOperationException(T("Geen geldige startplaats bij dit personage. Selecteer het opnieuw.",
                "No valid starting point near this character. Select it again."));
        return (sx, sy, sz, MathF.Atan2(y - sy, x - sx), MathF.Atan2(sy - y, sx - x));
    }

    private void ConfigureActorTest(ProcessStartInfo start, ActorTest test)
    {
        var (x, y, z, heading, pan) = ActorStartPosition(test);
        if (start.ArgumentList.Contains("--mod-free-roam"))
        {
            // Venice starts with a scripted camera. Free roam skips its intro before
            // loading, keeps the other scripts and supplies the player on frame zero.
            start.Environment.Remove("SLY3_START");
            start.Environment["SLY3_SETPOS"] = FormattableString.Invariant($"0:{x:R} {y:R} {z:R}");
        }
        else
        {
            // The game treats a leading zero as a disabled override, including x = 0.
            var sign = float.IsNegative(x) ? "" : "+";
            start.Environment["SLY3_START"] = FormattableString.Invariant($"{sign}{x:R},{y:R},{z:R},{heading:R}");
            start.Environment["SLY3_START_PAN"] = FormattableString.Invariant($"{pan:R}");
            start.Environment["SLY3_START_SCRIPTS"] = "1";
        }
        var world = test.Session.World.Code;
        var oid = test.Request.Instance > 0 ? test.Request.Instance : test.Request.Oid;
        LogBuild(T($"Speeltest bij personage #{oid} in {world}", $"Playtest near character #{oid} in {world}"));
    }
}
