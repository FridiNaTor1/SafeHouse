using System.IO;
using System.IO.Compression;
using System.Text.Json;

namespace SlySdk.Native;

public partial class RigWorkshop
{
    // Called after saving both fixtures. This is still the original, live editor window.
    internal async Task<string> SmokeMotionReplacement(string output, MotionProject one, MotionProject both)
    {
        if (motionDisk == null || levelSource?.Mod is not { } source || Changed) throw MotionProject.Invalid();
        var baseline = motionDisk;
        var folder = Directory.CreateDirectory(Path.Combine(output,"replace-"+Guid.NewGuid().ToString("N"))).FullName;
        var file = Path.Combine(folder,"overlay.sly3mod");

        void Edit(MotionProject state)
        {
            var ordinal = source.OrdinalForOffset(state.ActiveOffset);
            Clips.SelectedIndex = Enumerable.Range(0,doc.Animation.Clips.Length).Single(i => NativeOrdinal(i) == ordinal);
            var prior = ActiveMotion.Channels.Single(c => c.Node == state.Joint && c.Path == state.Path);
            var value = prior.At(state.Time);
            value.X += .03125f;
            StageNativeEdit(doc.SetKey(clipIndex,state.Joint,state.Path,state.Time,value,prior.Step),
                clipIndex,state.Joint,state.Time,state.Path);
        }

        void AssertUnpublished(string action)
        {
            if (!Changed || MotionChanges(true).Count() != 2 || !ProjectDisk.Matches(baseline.PathName,baseline.Revision,false))
                throw new InvalidOperationException(action+" changed the editable project's saved state");
        }

        void Export(ProjectArchive.MotionPackage package)
        {
            SaveMotionExport(package,file,package.Regions);
            using var zip = ZipFile.OpenRead(file);
            using var manifest = JsonDocument.Parse(zip.GetEntry("mod.json")!.Open());
            if (zip.Entries.Count != 2 || zip.GetEntry(package.Entry)?.Length != package.Bytes ||
                manifest.RootElement.GetProperty("id").GetString() != package.Id)
                throw new InvalidOperationException("Replaced overlay did not match the selected clip");
            AssertUnpublished("Export "+package.Id);
        }

        Edit(both);
        var b = await BuildMotionPackage(CancellationToken.None);
        Edit(one);
        var a = await BuildMotionPackage(CancellationToken.None);
        if (a.Id == b.Id) throw new InvalidOperationException("Expected two independent edits");
        var bundle = await BuildMotionSet(CancellationToken.None);
        Export(a);
        Export(b);
        Export(bundle);
        Export(a);

        // A Windows read handle permits the preflight hash but prevents replacing the
        // destination. This exercises the real post-write failure and temp-file cleanup.
        var revision = ProjectArchive.FileHash(file);
        using (var guard = new FileStream(file,FileMode.Open,FileAccess.Read,FileShare.Read))
        {
            try
            {
                SaveMotionExport(b,file,b.Regions);
                throw new InvalidOperationException("A locked overlay was replaced");
            }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { }
        }
        if (ProjectArchive.FileHash(file) != revision || Directory.EnumerateFiles(folder).Count() != 1)
            throw new InvalidOperationException("A failed export modified the prior file or leaked its temporary package");
        AssertUnpublished("Failed export");

        using (var guard = new FileStream(baseline.PathName,FileMode.Open,FileAccess.Read,FileShare.Read))
        {
            try
            {
                StoreMotionProject(baseline.PathName);
                throw new InvalidOperationException("A locked project was replaced");
            }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { }
        }
        AssertUnpublished("Failed project save");
        SmokeNativeKeyTiming();
        AssertUnpublished("Timeline regression");
        return $"PASS · {one.Source.Region} · mod A → B → bundle → A · failed export and project save preserve both edits and prior files" +
            "\nPASS · native inner key moved alone · stale drag ignored · sole end protected on move and delete";
    }

    private void SmokeNativeKeyTiming()
    {
        var before = Current;
        var document = doc;
        var past = undo.ToArray();
        var future = redo.ToArray();
        try
        {
            // The previous Edit(one) selected ASEG 751's inserted sub-frame translation.
            var lane = Track ?? throw MotionProject.Invalid();
            int key = KeyIndex;
            if (key <= 0 || key >= lane.Times.Length-1 || ReadOnlyMotion) throw MotionProject.Invalid();
            var times = (double[])lane.Times.Clone();
            var at = (float)((times[key-1]+times[key])*.5);
            times[key] = at;
            var expected = ActiveMotion with { Channels = ActiveMotion.Channels.Select(c =>
                ReferenceEquals(c,lane) ? c with { Times = times } : c).ToArray() };
            Timeline.CompleteRetime(kind,key,lane,at);
            if (time != at || ActiveMotion.Duration != expected.Duration ||
                MotionProject.Revision(ActiveMotion) != MotionProject.Revision(expected))
                throw new InvalidOperationException("Moving one inner key changed its values, a neighbour or another channel");
            var moved = Current;
            int depth = undo.Count;
            Timeline.CompleteRetime(kind,key,lane,(float)before.Time);
            if (Current != moved || undo.Count != depth) throw new InvalidOperationException("Stale timeline release applied");

            // Native channels often share their endpoint. Isolate one in memory so losing
            // this end really changes the clip duration. Never save or export this fixture.
            var root = GltfMaterialEdit.ReadDocument(Data,out var size);
            var clip = root["animations"]![clipIndex]!;
            clip["channels"]!.AsArray().Clear();
            clip["samplers"]!.AsArray().Clear();
            float end = (float)ActiveMotion.Duration;
            RigWorkshopDocument.AddTrack(root,clip,node,kind,[0,end/2,end],[lane.At(0),lane.At(at),lane.At(end)]);
            var data = GltfMaterialEdit.WriteDocument(Data,size,root);
            Refresh(new(data,clipIndex,node,kind,end),new RigWorkshopDocument(data));
            var final = Current;
            if (KeyIndex != 2 || ReadOnlyMotion || !Delete.IsEnabled) throw MotionProject.Invalid();
            void Blocked(Action attempt)
            {
                Note("");
                attempt();
                if (Current != final || undo.Count != depth || redo.Count != 0 ||
                    Status.Text != T("Behoud de oorspronkelijke duur voor een spelanimatie.",
                        "Keep the original duration for a game animation."))
                    throw new InvalidOperationException("Sole end was not protected before committing a change");
            }
            Blocked(() => Timeline.CompleteRetime(kind,2,Track,end*.75f));
            Blocked(() => DeleteKey(Delete,new System.Windows.RoutedEventArgs()));
        }
        finally
        {
            undo.Clear(); undo.AddRange(past);
            redo.Clear(); redo.AddRange(future);
            Refresh(before,document);
        }
    }
}
