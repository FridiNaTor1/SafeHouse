using System.IO;
using System.IO.Compression;
using System.Windows;
using System.Windows.Input;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task DriveReopenedMotion(Action open, Func<RigWorkshop?,MotionResumeDialog?,Task> visit)
    {
        var drive = Dispatcher.InvokeAsync(async () =>
        {
            RigWorkshop? Editor() => OwnedWindows.OfType<RigWorkshop>().SingleOrDefault(w => w.IsVisible);
            MotionResumeDialog? Loading() => OwnedWindows.OfType<MotionResumeDialog>().SingleOrDefault(w => w.IsVisible);
            try
            {
                await WaitRigSource(() => Editor() != null || Loading()?.Failed == true,
                    () => "project load timed out · " + Loading()?.Message.Text, 180);
                await Dispatcher.Yield(DispatcherPriority.Background);
                await visit(Editor(),Loading());
            }
            finally
            {
                Loading()?.Close();
                Editor()?.CloseTest();
            }
        }, DispatcherPriority.Background);
        open();
        await drive.Task.Unwrap();
    }

    private async Task<string> SmokeResumeMotion(ProjectDisk saved, string packageId, string output)
    {
        var disk = ProjectDisk.Open(saved.PathName);
        var state = MotionProject.Read(disk);
        var single = state.Clips.Length == 1;
        CheckRigSource(disk.Archive.Entries.Keys.Order().SequenceEqual([MotionProject.Entry,"editor/session.json"]) &&
            state.Clips.Length is 1 or 2 && state.Clips.All(c => c.Tracks.Length > 0),
            "project contains sparse edits and session only");
        var recent = settings.Recent.Single(r => r.Path == disk.PathName);
        CheckRigSource(RecentProjects.Items.Contains(recent), "missing on start page");
        await DriveReopenedMotion(() =>
        {
            if (single) OpenRecentProject(recent);
            else Open(disk.PathName);
        }, async (window,dialog) =>
        {
            var editor = window ?? throw new InvalidOperationException(dialog?.Message.Text);
            editor.Width = 800;
            editor.Height = 530;
            await Dispatcher.Yield(DispatcherPriority.Background);
            var active = state.Clips.Single(c => c.Offset == state.ActiveOffset);
            var document = new RigWorkshopDocument(editor.Data);
            var clip = document.Animation.Clips[editor.ActiveClip];
            CheckRigSource(MotionProject.Revision(clip with { Name = "Alternative local label" }) == active.RevisionHash,
                "clip identity must not depend on browser label");
            CheckRigSource(!editor.UnsavedMotionProject && editor.ActiveNode == state.Joint &&
                editor.Timeline.Seconds == state.Time && editor.Kind.SelectedIndex == (int)state.Path &&
                editor.Timeline.Fps == state.Fps && editor.Snap.IsChecked == state.Snap &&
                editor.AutoKey.IsChecked == state.AutoKey && MotionProject.Revision(clip) == active.RevisionHash &&
                editor.SaveMotionSet.IsEnabled == !single, "restored cursor, settings, clip, keys and bundle");
            RigBounds(editor,editor.OpenButton,editor.MotionProjectButton,editor.SaveMotionMod,editor.SaveMotionSet,
                editor.Timeline,editor.View,editor.MotionCatalogButton);
            CaptureValueForm(editor, output, $"resume-{state.Source.Region}-{state.Clips.Length}.png");
            var exported = single ? await editor.BuildMotionPackage(CancellationToken.None)
                : await editor.BuildMotionSet(CancellationToken.None);
            CheckRigSource(exported.Id == packageId, "resumed overlay has a different identity");
            var target = Path.ChangeExtension(disk.PathName,".sly3mod");
            exported.Save(target);
            using (var before = ZipFile.OpenRead(Path.Combine(output,packageId + ".sly3mod")))
            using (var after = ZipFile.OpenRead(target))
            {
                using var a = before.GetEntry(exported.Entry)!.Open();
                using var b = after.GetEntry(exported.Entry)!.Open();
                CheckRigSource(after.Entries.Count == 2 && System.Security.Cryptography.SHA256.HashData(a)
                    .SequenceEqual(System.Security.Cryptography.SHA256.HashData(b)), "resumed overlay bytes changed");
            }
            // Exercise further changes, a project keyboard save and the existing-file button.
            var lane = clip.Channels.Single(c => c.Node == state.Joint && c.Path == state.Path);
            var value = lane.At(state.Time);
            value.X += .015625f;
            editor.StageNativeEdit(document.SetKey(editor.ActiveClip,state.Joint,state.Path,state.Time,value,lane.Step),
                editor.ActiveClip,state.Joint,state.Time,state.Path);
            CheckRigSource(editor.UnsavedMotionProject && editor.HandleMotionProjectKey(Key.S,ModifierKeys.Control) &&
                !editor.UnsavedMotionProject,"Ctrl+S did not save new edit");
            var next = ProjectDisk.Open(disk.PathName);
            CheckRigSource(next.Revision != disk.Revision && MotionProject.Read(next).Clips
                .Single(c => c.Offset == state.ActiveOffset).RevisionHash != active.RevisionHash,
                "new edit missing after save");
            ClickRigSource(editor.MotionProjectButton);
            var latest = ProjectDisk.Open(disk.PathName);
            try { state.Save(disk.PathName,disk,true); throw new InvalidOperationException("stale save accepted"); }
            catch (IOException) { }
            try { state.Save(disk.PathName,null,true); throw new InvalidOperationException("save-as overwrote project"); }
            catch (IOException) { }
            CheckRigSource(ProjectDisk.Matches(latest.PathName,latest.Revision,false), "stale write damaged project");
            var corrupt = latest.Archive.Snapshot();
            corrupt.Entries[MotionProject.Entry] = [1,2,3];
            try { MotionProject.Read(latest with { Archive = corrupt }); throw new InvalidOperationException("bad digest accepted"); }
            catch (InvalidDataException) { }
            if (single)
            {
                CheckSparseMotionKeys();
                var altered = state.Source with { ActorHash = new string('0',64) };
                CheckRigSource(installedGames.Where(g => g.Region == altered.Region)
                    .All(game => ExactMotionActor(game,altered) == null), "modified actor hash accepted");
            }
        });
        return $"PASS · {state.Source.Region} · {state.Clips.Length} clips · {(single ? "Recent" : "Open")} · exact overlay · edit + Ctrl+S · conflict + digest checks";
    }

    private static void CheckSparseMotionKeys()
    {
        var raw = new System.Numerics.Vector4[] { new(.1f,.2f,.3f,.93f), new(.2f,.1f,.4f,.8f),
            new(.1f,.2f,.4f,.85f), new(.2f,.2f,.2f,.94f) };
        GltfAnimation.Channel Rotation(double[] times,System.Numerics.Vector4[] stored) =>
            new(4,GltfAnimation.ChannelPath.Rotation,false,0,times,
                stored.Select(System.Numerics.Vector4.Normalize).ToArray(),null,null) { RotationInputs = stored };
        var before = Rotation([0,.25,.5,1],raw);
        var after = Rotation([0,1f/30,.75,1],[raw[0],new(.2f,.31831258f,.1f,.9f),raw[2],raw[3]]);
        var edit = MotionProject.Diff(new("Clip",1,[before]),new("Clip",1,[after]),3).Single();
        var (times,values) = MotionProject.Rebuild(before,edit);
        CheckRigSource(edit.Joint == 1 && edit.Remove.SequenceEqual([.25f,.5f]) &&
            edit.Set is [{ Sample:null, Value:{ Length:4 } },{ Sample:2, Value:null }] &&
            times.Select(t => (double)t).SequenceEqual(after.Times) && values.SequenceEqual(after.Stored),
            "sparse rotation edit + deletion + retime must round-trip with raw quaternion precision");
    }

    private async Task<string> SmokeMissingMotionSource(string file, string output)
    {
        var games = installedGames;
        var game = activeInstallation;
        var disk = ProjectDisk.Open(file);
        var state = MotionProject.Read(disk);
        try
        {
            installedGames = [];
            activeInstallation = null;
            await DriveReopenedMotion(() => Open(file), (editor, dialog) =>
            {
                CheckRigSource(editor == null && dialog is { Failed:true } && dialog.Browse.IsVisible &&
                    dialog.Message.Text.Contains("extraction_manifest.json"),"no actionable missing-source warning");
                RigBounds(dialog!,dialog!.Cancel,dialog.Browse,dialog.Message);
                CaptureValueForm(dialog, output, $"resume-missing-{state.Source.Region}.png");
                return Task.CompletedTask;
            });
            CheckRigSource(ProjectDisk.Matches(file,disk.Revision,false),"missing source damaged project");
            return $"PASS · {state.Source.Region} · missing source warning + re-link button · unchanged file";
        }
        finally { installedGames = games; activeInstallation = game; }
    }
}
