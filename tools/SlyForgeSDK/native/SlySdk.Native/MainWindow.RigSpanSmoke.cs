using System.Globalization;
using System.IO;
using System.Numerics;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Threading;
using PathKind = SlySdk.Native.GltfAnimation.ChannelPath;
using Vector = System.Windows.Vector;

namespace SlySdk.Native;

public partial class MainWindow
{
    private void CheckSoftKeys(RigWorkshop editor, int node, double time, string output,
        Action<bool,string> verify)
    {
        var before = editor.Data;
        var source = new RigWorkshopDocument(before);
        var rest = source.Rest(node,PathKind.Translation);
        verify(editor.KeyRange.SelectedIndex == 0 && editor.Timeline.KeyRadius == 0,"range starts with a single key");
        editor.KeyRange.SelectedIndex = 3;
        DragRigPoint(editor,node,new Vector(32,-18));
        editor.EndJointDrag(cancel:false);
        var edited = editor.Data;
        var result = new RigWorkshopDocument(edited);
        var clip = result.Animation.Clips.Single();
        var track = clip.Channels.Single(c => c.Node == node && c.Path == PathKind.Translation);
        float offset = Vector4.Distance(rest,track.At(time));
        verify(clip.Duration == source.Animation.Clips.Single().Duration && offset > .001f &&
            Vector4.Distance(rest,track.At(time-.201)) < 1E-5 && Vector4.Distance(rest,track.At(time+.201)) < 1E-5 &&
            Math.Abs(Vector4.Distance(rest,track.At(time-.1))/offset-.5) < .001 &&
            Math.Abs(Vector4.Distance(rest,track.At(time+.1))/offset-.5) < .001,
            "soft 3D drag on an unkeyed joint fades to the bind pose on both sides");
        verify(Math.Abs(editor.Timeline.KeyRadius-.2)<1e-5 && editor.KeyRange.IsEnabled,"range drives the timeline");
        CaptureValueForm(editor,output,"rig-soft-drag.png");
        ClickRigSource(editor.Undo);
        verify(editor.Data.SequenceEqual(before),"undo a range in one action");
        ClickRigSource(editor.Redo);
        verify(editor.Data.SequenceEqual(edited),"redo a range in one action");
        ClickRigSource(editor.Undo);
        editor.KeyRange.SelectedIndex = 0;
        editor.Mode.SelectedIndex = 1;
        verify(!editor.KeyRange.IsEnabled && editor.Timeline.KeyRadius==0,"STEP track cannot spread an edit");
        editor.Mode.SelectedIndex = 0;
        RigKeyPress(editor,System.Windows.Input.Key.Escape);
        var values = Enumerable.Range(0,61).Select(i => new Vector4(i/60f,i/30f,0,0)).ToArray();
        var samples = Enumerable.Range(0,61).Select(i => (double)(i/60f)).ToArray();
        var original = new GltfAnimation.Channel(0,PathKind.Translation,false,0,samples,values,null,null);
        var curve = MotionFalloff.Apply(original,PathKind.Translation,1,.5f,.2f,rest,original.At(.5)+Vector4.UnitZ);
        var view = original with { Times=curve.Times, Values=curve.Values };
        verify(view.Times.Length == samples.Length && view.Times.SequenceEqual(samples) &&
            values.Zip(view.Values).All(p => p.First.X==p.Second.X && p.First.Y==p.Second.Y) &&
            view.At(.25)==original.At(.25) && view.At(.75)==original.At(.75) &&
            Math.Abs(view.At(.4).Z-.5)<.0001 && view.At(.5).Z == 1, "dense 60 fps track preserves timing, untouched components and neighbours");
        var turn = Quaternion.CreateFromAxisAngle(Vector3.UnitY,MathF.PI*.5f);
        var target = new Vector4(-turn.X,-turn.Y,-turn.Z,-turn.W);
        var rotation = original with { Path=PathKind.Rotation,Values=samples.Select(_ => Vector4.UnitW).ToArray() };
        var swivel = MotionFalloff.Apply(rotation,PathKind.Rotation,1,.5f,.2f,Vector4.UnitW,target);
        verify(swivel.Values.All(q=>Math.Abs(q.Length()-1)<1e-5) &&
            Math.Abs(Math.Abs(swivel.Values[24].W)-Math.Cos(Math.PI/8)) < 1e-5 &&
            swivel.Values[0]==Vector4.UnitW && swivel.Values[^1]==Vector4.UnitW, "quaternion falloff uses the short arc and retains unit rotations");
        var scale = original with { Path=PathKind.Scale,Values=samples.Select(t => new Vector4((float)(1+t),1,-1,0)).ToArray() };
        var grow = MotionFalloff.Apply(scale,PathKind.Scale,1,.5f,.2f,default,new(3,1,-1,0));
        verify(Math.Abs(grow.Values[24].X-2.1)<1e-5 && grow.Values.All(v=>v.Y==1 && v.Z==-1),"scale changes preserve an existing proportion and mirror");
        CheckOverlayBlend(source,verify);
    }

    private static void CheckOverlayBlend(RigWorkshopDocument document,Action<bool,string> verify)
    {
        // Opposite 170° arcs differ by only 20° at the endpoint, but by 180° halfway.
        static Vector4 Spin(float degrees)
        {
            var q = Quaternion.CreateFromAxisAngle(Vector3.UnitX,degrees*MathF.PI/180);
            return new(q.X,q.Y,q.Z,q.W);
        }
        var one = new Vector4(1,1,1,0);
        var spin = new GltfAnimation.Channel(1,PathKind.Rotation,false,0,[0,1],[Spin(0),Spin(170)],null,null);
        var size = spin with { Path=PathKind.Scale,Values=[one,one+Vector4.UnitX] };
        var shift = spin with { Path=PathKind.Translation,Values=[Vector4.Zero,Vector4.UnitX] };
        var source = new GltfAnimation.Clip("blend",1,[spin,size,shift]);
        var edit = source with { Channels=[spin with { Values=[Spin(0),Spin(-170)] },
            size with { Values=[one,one] },shift with { Values=[Vector4.Zero,Vector4.UnitX*2] }] };
        var deltas = MotionOverlay.Changes(document,source,edit,[-1],1,60,true);
        var turns = deltas.Single(t=>t.Kind=="rotation").Keys;
        var ratios = deltas.Single(t=>t.Kind=="scale").Keys;
        var translation = deltas.Single(t=>t.Kind=="translation").Keys;
        verify(translation.Length==2 && translation[0][0]==0 && translation[1][0]==60 &&
            translation[1][1]==100 && turns.Length==3 && ratios.Length is > 2 and < 64,
            "nonlinear correction refines only the rotation and scale tracks");
        static Quaternion Rotation(float[] key) => new(key[1],key[2],key[3],key[4]);
        static (float[] a,float[] b,float f) Pair(float[][] keys,float tick)
        {
            var hi = Array.FindIndex(keys,k=>k[0]>=tick);
            if (hi < 1) throw new InvalidDataException("missing correction interval");
            return (keys[hi-1],keys[hi],(tick-keys[hi-1][0])/(keys[hi][0]-keys[hi-1][0]));
        }
        for (int i=1;i<=240;i++)
        {
            float tick = i*.25f;
            var (a,b,f) = Pair(turns,tick);
            var (x,y,t) = Pair(ratios,tick);
            var q = spin.At(tick/60d);
            var result = new Quaternion(q.X,q.Y,q.Z,q.W)*Quaternion.Slerp(Rotation(a),Rotation(b),f);
            var expected = edit.Channels[0].At(tick/60d);
            var actual = new Vector4(result.X,result.Y,result.Z,result.W);
            if (Math.Min(Vector4.DistanceSquared(actual,expected),Vector4.DistanceSquared(actual,-expected)) > 1e-8f ||
                Math.Abs(size.At(tick/60d).X*(x[1]+(y[1]-x[1])*t)-1) > .00026f)
                throw new InvalidDataException($"incorrect reconstructed pose at tick {tick}");
        }
        verify(true,"exported corrections reconstruct the two opposite arcs and changing scale at 240 subframes");
    }

    private async Task SmokeRigSpan(string output,string edition,string world,string id,string tick)
    {
        var region = edition == "pal" ? "Europe" : edition == "usa" ? "USA" : throw new InvalidDataException("edition");
        if (world is not ("v_ext" or "i_trainer") || !int.TryParse(id,out int number) || number<1 ||
            !int.TryParse(tick,out int center) || center<0) throw new InvalidDataException("clip");
        // Verify the metadata prefilter without touching asset files or the shared game profile.
        using (var probe = System.Text.Json.JsonDocument.Parse("""
            [[], [{"cid":48,"oid":1},{"cid":68,"oid":24},{"cid":52,"oid":0}],
             [{"cid":48,"oid":1},{"cid":51,"oid":24}], [{"cid":67,"oid":2}],
             [{"cid":48}], [{"cid":"52","oid":24}], null]
            """))
        {
            CheckRigSource(probe.RootElement.EnumerateArray().Select(SafeHouseCharacterIndex.MayContainActor)
                .SequenceEqual(new[] { false,false,true,true,true,true,true }),"actor metadata prefilter");
        }
        var game = installedGames.Single(g=>g.Region==region);
        var old = activeInstallation;
        var previous = characterCacheRoot;
        try
        {
            characterCacheRoot = Path.Combine(output,"private-preview");
            activeInstallation = game;
            Run(region == "Europe" ? "language-nl" : "language-en");
            Run("home");
            await DriveRigSource(() => WelcomeRigButton.RaiseEvent(new RoutedEventArgs(Button.ClickEvent)), async picker =>
            {
                if (!picker.GameFolder.IsVisible) ClickRigSource(picker.Characters);
                // The picker indexes all worlds before it can populate a single character row.
                // Keep that asynchronous disk work separate from the UI readiness check.
                var watch = System.Diagnostics.Stopwatch.StartNew();
                string State()
                {
                    var task = characterIndexes.GetValueOrDefault(game.ManifestPath);
                    var state = task?.Status.ToString() ?? "not requested";
                    return $"{watch.Elapsed.TotalSeconds:0.0}s · {region} · index={state} · rows={picker.Results.Items.Count} · " +
                        $"edition={picker.Edition.SelectedIndex} · reader={LevelMotions.Available} · {picker.Empty.Text} · {picker.Status.Text}";
                }
                void Report(string stage) => File.AppendAllText(Path.Combine(output,"rig-index.txt"),
                    $"{DateTime.UtcNow:O} {stage} · {State()}{Environment.NewLine}");
                Report("start");
                try
                {
                    if (characterIndexes.TryGetValue(game.ManifestPath,out var index))
                    {
                        var actors = await index.WaitAsync(TimeSpan.FromSeconds(180));
                        Report($"actors={actors.Length}");
                        CheckRigSource(actors.Length>0,"empty actor index · "+State());
                    }
                    await WaitRigSource(()=>picker.Results.Items.Count>0,State,60);
                    CheckRigSource(LevelMotions.Available,"SlyMotionReader.exe missing · "+State());
                }
                catch (TimeoutException issue)
                {
                    throw new TimeoutException("character indexing · "+State(),issue);
                }
                finally { Report("end"); }
                var record = game.Worlds.Single(w => w.Code == world).Record;
                picker.Search.Text = "Sly Cooper i_trainer";
                CheckRigSource(picker.SelectedLevelActor?.World=="i_trainer","trainer search");
                picker.Search.Text = "Sly Cooper "+world;
                var selected = picker.SelectedLevelActor ?? throw new InvalidDataException("No actor in "+world);
                CheckRigSource(picker.Results.Items.Count==1 && picker.Level.Items.Count>0 &&
                    selected.Oid==24 && selected.World==world && selected.WorldRecord==record,
                    "same character, level filter "+world+" selected "+selected.World);
                picker.Search.Text = "Sly Cooper";
                CheckRigSource(picker.SelectedLevelActor?.SourceIdentity==selected.SourceIdentity,
                    "widening the search keeps the chosen level and group");
                picker.Search.Text = "Sly Cooper "+world;
                ClickRigSource(picker.OpenModel);
                var editor = await OpenSmokeRigEditor(picker,180);
                CheckRigSource(picker.Result?.Actor?.SourceIdentity==selected.SourceIdentity && picker.Result?.Edition==game,
                    "opened the selected level, group and edition");
                if (!editor.LibraryPanel.IsVisible) ClickRigSource(editor.Library);
                editor.LibrarySearch.Text = $"ASEG {number} ·";
                CheckRigSource(editor.LibraryItems.Items.Count==1,"unique "+id+" in "+world);
                ClickRigSource(editor.LibraryOpen);
                await WaitRigSource(()=>!editor.LibraryPanel.IsVisible || editor.LibraryOpen.IsEnabled,()=>editor.LibraryStatus.Text,40);
                CheckRigSource(!editor.LibraryPanel.IsVisible && editor.SaveMotionMod.IsEnabled,editor.MotionTarget.Text);
                var before=editor.Data;
                var source = new RigWorkshopDocument(before);
                var clip = source.Animation.Clips[editor.ActiveClip];
                var at = center/60f;
                bool veniceIdle = world == "v_ext" && number == 8212;
                if (veniceIdle)
                {
                    // The first native channel addresses an unweighted helper. Use the actual hierarchy list
                    // to select the same visible, weighted joint in both editions, independent of GLB node offset.
                    editor.AnimatedOnly.IsChecked = false;
                    editor.FindBone.Text = "Joint 73";
                    var visible = editor.Bones.Items.Cast<RigWorkshopDocument.Bone>()
                        .Single(b => b.Joint && b.Name == "Joint 73");
                    editor.Bones.SelectedItem = visible;
                    CheckRigSource(editor.ActiveNode == visible.Id && source.Bones.Any(b =>
                        b.Id == visible.Parent && b.Name == "Joint 72"),"weighted v_ext joint 73 / parent 72");
                }
                CheckRigSource(at<=clip.Duration,"outside clip duration "+clip.Duration);
                editor.Time.Text=at.ToString("R",CultureInfo.InvariantCulture);
                ClickRigSource(editor.Go);
                editor.KeyRange.SelectedIndex=4;
                await Dispatcher.Yield(DispatcherPriority.Background);
                DragRigPoint(editor,editor.ActiveNode,new Vector(18,-12));
                editor.EndJointDrag(cancel:false);
                CheckRigSource(editor.Timeline.KeyRadius > .399 && editor.Data!=before,"range applied · "+editor.Status.Text);
                var changed = editor.Data;
                if (veniceIdle)
                {
                    var updated = new RigWorkshopDocument(changed);
                    var originalPose = source.Animation.Sample(clip,at);
                    var editedPose = updated.Animation.Sample(updated.Animation.Clips[editor.ActiveClip],at);
                    int moved = originalPose.Positions.Zip(editedPose.Positions).Sum(parts =>
                        parts.First.Zip(parts.Second).Count(pair => (pair.First-pair.Second).Length > .001));
                    CheckRigSource(moved >= 100,"range edit must move real skinned vertices, moved "+moved);
                    File.WriteAllText(Path.Combine(output,"range-skin.txt"),$"{region} {world} {number} {center} · joint 73 · moved {moved}");
                }
                ClickRigSource(editor.Undo);
                CheckRigSource(editor.Data.SequenceEqual(before),"single undo");
                ClickRigSource(editor.Redo);
                CheckRigSource(editor.Data.SequenceEqual(changed),"single redo");
                var package = await editor.BuildMotionPackage(CancellationToken.None);
                CheckRigSource(package.Aseg==number && package.TrackCount==1,"single change");
                var saved = MotionProject.Read(editor.StoreMotionProject(Path.Combine(output,"range.slyn")));
                CheckRigSource(saved.Source.World==world && saved.Source.WorldRecord==record &&
                    saved.Source.GroupIndex==selected.GroupIndex && saved.Source.Oid==selected.Oid &&
                    saved.Source.Region==region,"project must bind to "+world+" #"+record);
                package.Save(Path.Combine(output,"range.sly3mod"));
                CaptureValueForm(editor,output,"range.png");
                File.WriteAllText(Path.Combine(output,"range.txt"),
                    $"{region} {world} {number} {center} · {editor.ModelLabel} · {package.Id} · {package.Regions}");
            });
            if (world == "v_ext" && number == 8212)
            {
                // Reopen the editable project through the same command as File > Open.
                // Keep both original files immutable. A runtime package only carries additive changes.
                var projectFile = Path.Combine(output,"range.slyn");
                var originalFile = Path.Combine(output,"range.sly3mod");
                var copyFile = Path.Combine(output,"range-reopened.sly3mod");
                var originalBytes = File.ReadAllBytes(originalFile);
                var disk = ProjectDisk.Open(projectFile);
                var saved = MotionProject.Read(disk);
                var edited = saved.Clips.Single();
                var lane = edited.Tracks.Single();
                CheckRigSource(edited.Aseg == number && edited.Offset == saved.ActiveOffset &&
                    saved.Joint == saved.Source.First+73 && lane.Joint == 73 &&
                    saved.Path == PathKind.Translation && lane.Path == saved.Path &&
                    Math.Abs(saved.Time-center/60f)<1e-5, "project slot, selected channel and cursor");
                await DriveReopenedMotion(() => Open(projectFile),async (window,dialog) =>
                {
                    var editor = window ?? throw new InvalidOperationException(dialog?.Message.Text);
                    var doc = new RigWorkshopDocument(editor.Data);
                    var restored = doc.Animation.Clips[editor.ActiveClip];
                    CheckRigSource(!editor.UnsavedMotionProject && editor.ActiveNode == saved.Joint &&
                        editor.Kind.SelectedIndex == (int)saved.Path && editor.Timeline.Seconds == saved.Time &&
                        editor.Snap.IsChecked == saved.Snap && editor.AutoKey.IsChecked == saved.AutoKey &&
                        editor.Timeline.Fps == saved.Fps && MotionProject.Revision(restored) == edited.RevisionHash,
                        "restored active clip, all keys, selection, cursor and editing settings");
                    var package = await editor.BuildMotionPackage(CancellationToken.None);
                    CheckRigSource(package.Aseg == number && package.TrackCount == 1 && !File.Exists(copyFile),
                        "expected a single new re-export");
                    package.Save(copyFile);
                    using var original = System.IO.Compression.ZipFile.OpenRead(originalFile);
                    using var copy = System.IO.Compression.ZipFile.OpenRead(copyFile);
                    using var first = original.GetEntry(package.Entry)?.Open() ?? throw MotionProject.Invalid();
                    using var second = copy.GetEntry(package.Entry)?.Open() ?? throw MotionProject.Invalid();
                    CheckRigSource(original.Entries.Count == 2 && copy.Entries.Count == 2 &&
                        System.Security.Cryptography.SHA256.HashData(first)
                            .SequenceEqual(System.Security.Cryptography.SHA256.HashData(second)) &&
                        !editor.UnsavedMotionProject,"reopened overlay payload or saved state changed");
                });
                CheckRigSource(ProjectDisk.Matches(projectFile,disk.Revision,false) &&
                    File.ReadAllBytes(originalFile).SequenceEqual(originalBytes),"reopen changed the source files");
                File.WriteAllText(Path.Combine(output,"range-reopened.txt"),
                    $"{region} {world} {number} {center} · joint 73 · identical motion payload · original files preserved");
            }
        }
        finally {activeInstallation=old;characterCacheRoot=previous;}
    }
}
