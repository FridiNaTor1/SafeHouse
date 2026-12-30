using System.IO;
using System.Text;
using System.Text.Json;
using System.Windows;

namespace SlySdk.Native;

public partial class MainWindow
{
    private sealed record ActorRequest(int Epoch, int Id, int Oid, int Instance, string Action,
        float[]? At = null, float[]? Start = null);
    private bool actorEditorBusy;

    private static GuestActorScripts.Target ActorKey(NativeWorldSession session, LiveSceneObject row) =>
        new(session.Game.Region, session.World.Record, row.Oid, row.Instance, (row.Workshop & LevelAbility.Guard) != 0);

    // Re-resolve the row in the same live scene. No file name, source text or assignment
    // comes from the marker. Only the exact selection can create or disconnect a script.
    private static LiveSceneObject? SingleActor(NativeWorldSession session)
    {
        if (session.Scene.Selection is not { Ids.Length: 1 } pick ||
            session.Scene.Snapshot is not { } tree || pick.Epoch != tree.Epoch ||
            pick.Primary != pick.Ids[0] || pick.Primary < 1 || pick.Primary > tree.Objects.Length) return null;
        var row = tree.Objects[pick.Primary - 1];
        return row.Id == pick.Primary ? row : null;
    }

    private void PollActorEditor(NativeWorldSession session)
    {
        var row = SingleActor(session);
        var epoch = session.Scene.Snapshot?.Epoch ?? 0;
        var stamp = (epoch, row?.Id ?? 0, guestRevision);
        if (session.ActorStamp != stamp) {
            if (row != null) {
                int status = 0;
                if (project != null && IsGuestProject && row.Oid > 0 &&
                    GuestActorScripts.IsAttached(project, ActorKey(session, row)))
                    status = GuestActorScripts.IsHooked(project) ? 1 : 2;
                var file = session.Link("actor-status.txt");
                File.WriteAllText(file + ".tmp", FormattableString.Invariant(
                    $"{epoch} {row.Id} {row.Oid} {row.Instance} {status}"), new UTF8Encoding(false));
                File.Move(file + ".tmp", file, true);
            }
            session.ActorStamp = stamp;
        }
        var marker = session.Link("actor-request.json");
        if (!File.Exists(marker) || savingNativeWorld || actorEditorBusy) return;
        var claim = session.Link("actor-request-reading.json");
        File.Move(marker, claim, true);
        try {
            if (new FileInfo(claim).Length is not (> 0 and <= 512)) return;
            var request = JsonSerializer.Deserialize<ActorRequest>(File.ReadAllText(claim), liveSceneJson);
            if (row == null || request == null || request.Epoch != epoch || row.Id != request.Id ||
                request.Oid != row.Oid || request.Instance != row.Instance ||
                request.Action is not ("attach" or "open" or "detach" or "project" or "test")) return;
            if (request.Action == "test") _ = TestLevelActor(session, row, request);
            else _ = EditLevelActor(session, row, request.Action);
        } finally { File.Delete(claim); }
    }

    private async Task EditLevelActor(NativeWorldSession session, LiveSceneObject row, string action)
    {
        if (actorEditorBusy || session != nativeWorldSession || current != "worlds") return;
        actorEditorBusy = true;
        try {
            if (action == "project") {
                if (project == null) Log(T("Nog geen project. Kies ‘Eigen C++-script maken…’ om te beginnen.",
                    "No project yet. Choose ‘Create C++ script…’ to get started."));
                else if (IsGuestProject) OpenText(GuestWorkspace.MainSource(project));
                else if (sourcePath != null && project.Entries.ContainsKey(sourcePath) && CanOpenSource(sourcePath)) OpenText(sourcePath);
                else Show("scripts");
                return;
            }
            var actor = ActorKey(session, row);
            if (row.Oid <= 0 || row.Instance is 0 or < -1 || row.Parent != 0 ||
                session.Scene.Snapshot!.Objects.Count(x => x.Oid == row.Oid && x.Instance == row.Instance) != 1)
                throw new InvalidOperationException(T("Selecteer één unieke plaatsing in de wereld.", "Select a single unique placement in the level."));
            if (action == "open") {
                if (project == null || !GuestActorScripts.IsAttached(project, actor)) return;
                ShowActorScript(actor, GuestActorScripts.IsHooked(project));
                return;
            }
            if (action == "detach" && project == null) return;
            // Saving the first placement from Edit level creates the level project.
            var beforeSave = project;
            if (session.Dirty && !await SaveNativeWorldEdits()) return;
            if (nativeWorldSession != session || session.Dirty || current != "worlds" ||
                (beforeSave != null && project != beforeSave) || SingleActor(session) != row) return;
            if (project == null || (action == "attach" && SafeHouseNativeWorldProject.Count(project, session.Game, session.World) == 0))
                throw new InvalidOperationException(T("Plaats of bewerk eerst een object in dit level. De code wordt aan die levelwijziging gekoppeld.",
                    "Place or edit an object in this level first. The script runs with that level edit."));
            if (!IsGuestProject) {
                if (action != "attach") return;
                // The normal level workflow creates an independent C++ project. Keep the
                // original level project intact on cancel, failure or a successful copy.
                var original = project;
                await NewGuestLevelCopy();
                if (project == null || project == original || !IsGuestProject ||
                    SafeHouseNativeWorldProject.Count(project, session.Game, session.World) == 0) return;
            }
            if (guestWorkspace == null || projectPath == null || documentSession == null)
                throw new InvalidOperationException(T("Sla dit C++-project op en probeer opnieuw.", "Save this C++ project and try again."));
            var snapshot = CaptureProject();
            bool detach = action == "detach";
            bool hooked = false;
            if (detach) {
                if (!GuestActorScripts.Detach(snapshot, actor)) return;
            } else {
                var link = GuestActorScripts.Attach(snapshot, actor);
                hooked = link.Hooked;
            }
            var changed = snapshot.Entries.Where(item => GuestWorkspace.Source(item.Key) || item.Key == GuestWorkspace.Manifest)
                .Where(item => !project.Entries.TryGetValue(item.Key, out var prev) || !prev.AsSpan().SequenceEqual(item.Value))
                .Select(item => item.Key).ToArray();
            if (changed.Length > 0)
                CommitGeneratedSources(snapshot, changed, detach ? sourcePath : GuestActorScripts.PathFor(actor));
            session.ActorStamp = null;
            if (detach) Log(T("Standaardgedrag hersteld. Het script blijft in je project.", "Default behavior restored. Script kept in project."));
            else ShowActorScript(actor, hooked);
        }
        catch (Exception issue) {
            LogBuild(issue.Message, OutputLevel.Error);
            Status.Text = issue.Message;
        }
        finally { actorEditorBusy = false; }
    }

    private void ShowActorScript(GuestActorScripts.Target actor, bool hooked)
    {
        var path = GuestActorScripts.PathFor(actor);
        if (project?.Entries.ContainsKey(path) != true) throw new InvalidDataException(T("Het script ontbreekt in het project.", "Missing script in project."));
        OpenText(path);
        string target = $"{actor.Record} · #{(actor.Instance > 0 ? actor.Instance : actor.Oid)}";
        if (!hooked) {
            var instructions = T("Je bestaande update kon niet automatisch worden gekoppeld. Voeg dit toe aan src/main.cpp en roep update aan in sly_mod_update.",
                "Could not safely connect your existing loop. Add this include to src/main.cpp and call update in sly_mod_update.");
            var text = $"{instructions}\n#include \"sly_actor_scripts.hpp\"\nsly_actor_scripts::update(seconds);";
            LogBuild(text, OutputLevel.Warning);
            MessageBox.Show(this, text, target, MessageBoxButton.OK, MessageBoxImage.Information);
        } else {
            Log(ShortcutTip($"C++ gekoppeld aan level {target}. F5 gebruikt de normale levelstart.",
                $"C++ linked to level {target}. F5 uses the normal level start."));
            if (actor.Guard)
                Log(T("Rechtsklik in de 3D-editor op het personage en kies ‘Test bij dit personage’.",
                    "Right-click the character in the 3D editor and choose ‘Test near this character’."));
        }
    }
}
