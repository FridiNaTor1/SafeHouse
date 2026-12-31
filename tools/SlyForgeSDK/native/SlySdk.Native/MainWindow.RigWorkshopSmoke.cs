using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Controls.Primitives;
using System.Windows.Threading;
using HelixToolkit.Wpf;
using PathKind = SlySdk.Native.GltfAnimation.ChannelPath;
using Vector4 = System.Numerics.Vector4;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeRigV1(string output)
    {
        Directory.CreateDirectory(output);
        var original = RigWorkshopSample.Build();
        var originalCopy = original.ToArray();
        var initial = new RigWorkshopDocument(original);
        var clip = initial.Animation.Clips.Single();
        Test(clip.Error == null && initial.Bones.Length == 4 && clip.Channels.Length == 3,"sample rig");
        var before = initial.Animation.Sample(clip,0).Positions.SelectMany(p => p).ToArray();
        var after = initial.Animation.Sample(clip,1).Positions.SelectMany(p => p).ToArray();
        Test(before.Zip(after).Any(pair => (pair.First-pair.Second).Length > .1),"skinned vertex deformation");
        foreach (var angles in new[] { new Vector4(45,33,-90,0),new Vector4(-15,90,30,0),new Vector4(10,-90,-50,0) })
        {
            var rotation = RigWorkshopDocument.FromDegrees(angles);
            var recovered = RigWorkshopDocument.FromDegrees(RigWorkshopDocument.Degrees(rotation));
            Test(Math.Abs(Vector4.Dot(rotation,recovered)) > .99999,"rotation roundtrip");
        }
        var plain = new ModelBuilderDocument("Block",[ModelBuilderDocument.Primitive(ModelBuilderShape.Box,"Block",0)]).BuildGlb();
        var seeded = new RigWorkshopDocument(plain);
        Test(seeded.Seeded && seeded.Animation.Clips[0].Duration == 2 && seeded.Bones.Length == 1,"static GLB seed clip");

        StartProject("Orbit Studio","SlyForge",false,includeSourceExamples:false);
        Show("assets");
        var studio = new RigWorkshop(original,"Orbit",false,false,CreateSurfaceBrush) { Owner = this, Width = 1190,Height = 808 };
        string asset;
        try
        {
            studio.Show();
            await CaptureStudio(studio,"rig-v1-nl.png");
            studio.ClipName.Text = "Sweep";
            Click(studio.NewClip);
            Test(studio.ActiveClip == 1,"named clip creation");
            studio.Seconds.Text = "3,5";
            Click(studio.Retime);
            Test(studio.Timeline.Duration == 3.5,"retime");
            studio.Time.Text = "1,25";
            Click(studio.Go);
            studio.AxisZ.Text = "32";
            Click(studio.KeyValue);
            var edited = studio.Data;
            Click(studio.Undo);
            Test(!studio.Data.SequenceEqual(edited),"undo");
            Click(studio.Redo);
            Test(studio.Data.SequenceEqual(edited),"redo");
            studio.Kind.SelectedIndex = 0;
            studio.AxisX.Text = "0,35";
            studio.Mode.SelectedIndex = 1;
            Click(studio.KeyValue);
            Test(studio.Timeline.Tracks[0] is { Step: true, Times.Length: 3 },"new translation and STEP");
            Click(studio.CopyPose);
            studio.Time.Text = "2";
            Click(studio.Go);
            Click(studio.PastePose);
            Test(studio.Timeline.Tracks.All(t => t?.Times.Contains(2) == true),"paste TRS");
            Click(studio.Delete);
            Test(studio.Timeline.Tracks[0]?.Times.Contains(2) == false,"delete key");
            var snapshot = new RigWorkshopDocument(studio.Data);
            studio.PivotName.Text = "Tilt";
            studio.Offset.IsChecked = true;
            studio.OffsetX.Text = "0,25";
            Click(studio.Pivot);
            var pivoted = new RigWorkshopDocument(studio.Data);
            Test(pivoted.Bones.Any(b => b.Name == "Tilt"),"add pivot");
            var prev = snapshot.Animation.Sample(snapshot.Animation.Clips[1],1.25);
            var next = pivoted.Animation.Sample(pivoted.Animation.Clips[1],1.25);
            Test(prev.Positions.SelectMany(p => p).Zip(next.Positions.SelectMany(p => p))
                .All(pair => (pair.First-pair.Second).Length < .00001),"pivot preserves clip");
            studio.Hex.Text = "#AC87FC";
            Click(studio.Tint);
            studio.ClipName.Text = "Sweep 2";
            Click(studio.Duplicate);
            Test(studio.ActiveClip == 2,"duplicate");
            studio.ClipName.Text = "Sweep B";
            Click(studio.Rename);
            studio.AxisX.Text = "20";
            Click(studio.KeyValue);
            Test(studio.Timeline.Seconds == 2,"playback start position");
            studio.Loop.IsChecked = false;
            Click(studio.Play);
            // The first timer tick can wait behind a WPF layout pass on a busy machine.
            for (int wait=0; wait<120 && studio.Timeline.Seconds == 2; wait++) await Task.Delay(40);
            if (studio.Timeline.Seconds < studio.Timeline.Duration) Click(studio.Play);
            Test(studio.Timeline.Seconds > 2,"playback");
            studio.Clips.SelectedIndex = 1;
            studio.Bones.SelectedItem = studio.Bones.Items.Cast<RigWorkshopDocument.Bone>().Single(b => b.Name == "Shoulder");
            studio.Time.Text = "1,25";
            Click(studio.Go);
            await CaptureStudio(studio,"rig-v1-edited.png");
            asset = StoreWorkshop(studio,null);
            File.WriteAllBytes(Path.Combine(output,"rig-v1.glb"),studio.Data);
        }
        finally { studio.CloseTest(); }

        var path = Path.Combine(output,"rig-v1.slyn");
        WriteProject(path,false);
        Open(path);
        var saved = project!.Entries[asset];
        var loaded = new RigWorkshopDocument(saved);
        Test(original.SequenceEqual(originalCopy) && saved.SequenceEqual(File.ReadAllBytes(Path.Combine(output,"rig-v1.glb"))),"project GLB integrity");
        Test(loaded.Animation.Clips.Select(c => c.Name).SequenceEqual(["Orbit","Sweep","Sweep B"]),"named clip roundtrip");
        var sweep = loaded.Animation.Clips[1];
        var track = sweep.Channels.Single(c => c.Path == PathKind.Rotation);
        Test(sweep.Duration == 3.5 && Math.Abs(RigWorkshopDocument.Degrees(track.At(1.25)).Z - 32) < .001 &&
            loaded.Animation.Clips[2].Channels.Length == sweep.Channels.Length+1,"independent keyframes");
        Test(loaded.Animation.Parts.First().Color == Color.FromRgb(172,135,252),"material tint");
        var compact = new RigWorkshop(saved,"Orbit",true,true,CreateSurfaceBrush,1,2)
            { Owner = this,Width = 864,Height = 590 };
        try
        {
            compact.Show();
            await CaptureStudio(compact,"rig-v1-compact-en.png");
            Test(compact.View.ActualWidth >= 280 && compact.View.ActualHeight >= 145 && compact.Timeline.ActualWidth >= 720,"compact viewport");
        }
        finally { compact.CloseTest(); }
        var source = ExampleAsset("Survey-Jetpack.glb");
        var sampleBefore = source.ToArray();
        var pack = new RigWorkshop(source,"Survey Jetpack",false,false,CreateSurfaceBrush,bound:true)
            { Owner = this,Width = 1280,Height = 812,ShowActivated = false,ShowInTaskbar = false };
        try
        {
            pack.Show();
            await Dispatcher.Yield(DispatcherPriority.Loaded);
            Test(pack.OpenButton.Visibility == Visibility.Collapsed && pack.GroupParts.IsVisible,"bound model workflow");
            var view = pack.View.Viewport;
            var surfaces = new HashSet<int>();
            for (int y=2; y<=14 && surfaces.Count<2; y++)
                for (int x=2; x<=14 && surfaces.Count<2; x++)
                    if (pack.PartAt(view,new Point(view.ActualWidth*x/16,view.ActualHeight*y/16)) is { } hit)
                        surfaces.Add(hit.Id);
            Test(surfaces.Count >= 2,"pick separate surfaces with coincident pivots");
            await CaptureStudio(pack,"rig-jetpack-selection-nl.png");
            Click(pack.GroupParts);
            Test(pack.ActiveNode == 4 && !pack.GroupParts.IsVisible,"single common pivot");
            Click(pack.AddMotion);
            Click(pack.Play);
            Test(pack.ActiveClip == 1 && pack.Timeline.Tracks[0]?.Times.Length == 17,"hover loop");
            var generated = new RigWorkshopDocument(pack.Data);
            var hover = generated.Animation.Clips[1];
            var start = generated.Animation.Sample(hover,0).Positions;
            var peak = generated.Animation.Sample(hover,1).Positions;
            var finish = generated.Animation.Sample(hover,2).Positions;
            Test(start.Length == 4 && start.Zip(peak).All(p => p.Second[0].Y > p.First[0].Y)
                && start.Zip(finish).All(p => (p.Second[0]-p.First[0]).Length < .00001),"all four meshes follow the same loop");
            pack.Motion.SelectedIndex = 1;
            Click(pack.AddMotion);
            Click(pack.Play);
            Test(pack.Timeline.Tracks[0]?.Times.Length == 6 && pack.Timeline.Tracks[1]?.Times.Length == 6,"boost preset");
            pack.Time.Text = "0,64";
            Click(pack.Go);
            pack.Ghost.IsChecked = true;
            Click(pack.ZoomIn);
            Click(pack.ZoomIn);
            Test(pack.Timeline.Zoom == 4 && pack.TimelineScroll.IsVisible && pack.Timeline.Start <= .64,"zoom");
            pack.Kind.SelectedIndex = 1;
            Test(pack.GhostModel.Content != null,"previous pose preview");
            await CaptureStudio(pack,"rig-jetpack-nl.png");
            var visible = ((System.Windows.Media.Media3D.Model3DGroup)pack.Model.Content).Children
                .OfType<System.Windows.Media.Media3D.GeometryModel3D>()
                .SelectMany(part => ((System.Windows.Media.Media3D.MeshGeometry3D)part.Geometry).Positions).ToArray();
            Test(view.Point3DtoPoint2D(visible).All(p => p.X > 1 && p.X < view.ActualWidth-1 &&
                p.Y > 1 && p.Y < view.ActualHeight-1),"thrust fits inside viewport");
            Click(pack.ZoomReset);
            pack.Motion.SelectedIndex = 2;
            Click(pack.AddMotion);
            Click(pack.Play);
            Test(pack.ActiveClip == 3 && pack.Timeline.Tracks[1]?.Times.Length == 5,"spin preset");
            pack.Time.Text = "0,5";
            Click(pack.Go);
            pack.AxisZ.Text = "17";
            pack.Kind.SelectedIndex = 0;
            var changed = pack.Timeline.Tracks[1]!.At(.5);
            Test(pack.Kind.SelectedIndex == 0 && Math.Abs(changed.Z) > .05,"auto-key before track switch");
            pack.AxisX.Text = "xyz";
            Click(pack.ForwardFrame);
            Test(pack.AxisX.Text == "xyz" && pack.Timeline.Seconds == .5,"reject invalid auto-key");
            pack.AxisX.Text = "0,25";
            Click(pack.ForwardFrame);
            Test(pack.Timeline.Tracks[0]?.At(.5).X == .25,"auto-key before frame step");
            Click(pack.BackFrame);
            foreach (var (index,fps) in new[] { (0,24),(1,30),(2,60) })
            {
                pack.Fps.SelectedIndex = index;
                Click(pack.ForwardFrame);
                Test(Math.Abs(pack.Timeline.Seconds-.5-1d/fps)<.00001,"frame forward " + fps);
                Click(pack.BackFrame);
                Test(pack.Timeline.Seconds == .5,"frame backward " + fps);
            }
            Click(pack.CloneKey);
            Test(!pack.Timeline.Tracks[0]!.Times.SequenceEqual(new double[] { 0,.5,2 }) &&
                pack.Timeline.Tracks[0]!.At(pack.Timeline.Seconds).X == .25,"clone one frame");
            Click(pack.PoseKey);
            Test(pack.Timeline.Tracks.All(track => track?.Times.Contains(pack.Timeline.Seconds) == true),"stamp local pose");
            Click(pack.Undo);
            Test(pack.Timeline.Tracks[2] == null,"stamp undo in single operation");
            Click(pack.Redo);
            Test(pack.Timeline.Tracks[2] != null,"stamp redo");
            var reopened = new RigWorkshopDocument(pack.Data);
            Test(source.SequenceEqual(sampleBefore) && reopened.Animation.Clips.Length == 4
                && reopened.Animation.Clips.All(c => c.Error == null) && reopened.Animation.Clips[3].Channels.Length == 3,
                "jetpack GLB reopen and original integrity");
            File.WriteAllBytes(Path.Combine(output,"rig-jetpack.glb"),pack.Data);
            pack.Width = 864;
            pack.Height = 590;
            Click(pack.ZoomIn);
            await CaptureStudio(pack,"rig-jetpack-compact-nl.png");
            Test(pack.View.ActualHeight >= 145 && pack.View.ActualWidth >= 280,"compact zoomed viewport");
            Test(pack.MoreClip.IsVisible && !pack.ClipDetails.IsVisible,"compact clip menu");
            Click(pack.MoreClip);
            Test(pack.ClipName.IsVisible && pack.Seconds.IsVisible,"expand compact clip controls");
            Click(pack.MoreClip);
        }
        finally { pack.CloseTest(); }
        await SmokeRigLibrary(output);
        File.WriteAllText(Path.Combine(output,"rig-jetpack-pass.txt"),
            "PASS · GLB · surface picking · common pivot · hover / boost / spin · ghost · zoom · frame steps · auto-key · clone · pose undo/redo");
        File.WriteAllText(Path.Combine(output,"rig-v1-pass.txt"),"PASS · skinned lamp · TRS · clips · pivots · timeline · playback · material · undo/redo · project reopen · EN/NL");

        static void Click(Button b)
        {
            Test(b.IsEnabled,$"disabled control {b.Name}");
            b.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        }
        static void Test(bool valid,string step)
        {
            if (!valid) throw new InvalidOperationException("Rig Studio regression · " + step);
        }
        async Task CaptureStudio(RigWorkshop window,string name)
        {
            void Trace(string stage) => File.AppendAllText(Path.Combine(output,"rig-capture.log"),
                $"{DateTime.UtcNow:O} {name} {stage}{Environment.NewLine}");
            Trace($"await-loaded · {System.Windows.Media.RenderOptions.ProcessRenderMode}");
            await Dispatcher.Yield(DispatcherPriority.Loaded);
            Trace("layout");
            window.UpdateLayout();
            File.AppendAllText(Path.Combine(output,"rig-layout.txt"),
                $"{name} · viewport {window.View.ActualWidth:0} × {window.View.ActualHeight:0} · timeline {window.Timeline.ActualWidth:0} × {window.Timeline.ActualHeight:0}{Environment.NewLine}");
            Trace("check-buttons");
            foreach (var button in FormElements<Button>(window.Surface).Where(b => b.IsVisible))
            {
                var origin = button.TranslatePoint(new Point(),window.Surface);
                Test(origin.X >= -1 && origin.X + button.ActualWidth <= window.Surface.ActualWidth + 1 &&
                    button.ActualWidth > 0 && LayoutInformation.GetLayoutClip(button) == null, "clipped button · " + button.Content);
            }
            Trace("buttons-ok");
            CaptureValueForm(window,output,name,Trace);
            Trace("complete");
        }
    }
}
