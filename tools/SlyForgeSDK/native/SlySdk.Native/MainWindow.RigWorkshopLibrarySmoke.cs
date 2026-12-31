using System.IO;
using System.Text.Json.Nodes;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Threading;
using HelixToolkit.Wpf;
using PathKind = SlySdk.Native.GltfAnimation.ChannelPath;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeRigLibrary(string output)
    {
        static void Test(bool valid,string step)
        {
            if (!valid) throw new InvalidOperationException("Workshop library · " + step);
        }
        static void Click(Button b)
        {
            Test(b.IsEnabled,"disabled " + b.Name);
            b.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        }
        static async Task WaitFor(Func<bool> done,string step)
        {
            for (int i=0; i<500 && !done(); i++) await Task.Delay(20);
            Test(done(),step);
        }
        async Task Capture(RigWorkshop editor,string file)
        {
            await Dispatcher.Yield(DispatcherPriority.Loaded);
            editor.UpdateLayout();
            foreach (var b in FormElements<Button>(editor).Where(b => b.IsVisible))
            {
                var point = b.TranslatePoint(new Point(),editor);
                Test(point.X >= -1 && point.X+b.ActualWidth <= editor.ActualWidth+1 &&
                    b.ActualWidth > 0 && LayoutInformation.GetLayoutClip(b) == null,"button bounds " + b.Name);
            }
            CaptureValueForm(editor,output,file);
        }

        // Deliberately generated fixtures only. Exercise a local decoder without game assets.
        var model = RigWorkshopSample.Build();
        var original = model.ToArray();
        var rig = new RigWorkshopDocument(model);
        {
            // Node 5 carries the whole existing model. Node 6 is an isolated helper.
            var fixture = GltfMaterialEdit.ReadDocument(model,out var length);
            var list = fixture["nodes"]!.AsArray();
            list.Add(new JsonObject { ["children"] = new JsonArray(1) });
            list.Add(new JsonObject { ["name"] = "Helper" });
            fixture["scenes"]![0]!["nodes"] = new JsonArray(0,5,6);
            var animated = GltfModels.ReadAnimation(GltfMaterialEdit.WriteDocument(model,length,fixture));
            var originalClip = animated.Clips[0];
            var bound = originalClip.Channels[0];
            var helper = bound with { Node=6 };
            var ancestor = bound with { Node=5 };
            var mix = originalClip with { Channels=[helper,ancestor,bound] };
            Test(ReferenceEquals(animated.FirstSkinChannel(mix),bound) && mix.Channels[0] == helper,
                "a weighted joint is selected without reordering channels");
            Test(ReferenceEquals(animated.FirstSkinChannel(mix with { Channels=[helper,ancestor] }),ancestor),
                "an animated parent can move its weighted descendants");
            Test(ReferenceEquals(animated.FirstSkinChannel(mix with { Channels=[helper] }),helper),
                "helper-only clips remain accessible");
        }
        {
            // Include the helper in the joint palette, with a real track but no vertex weights.
            // Equal rotation key counts used to make the helper win a direct catalogue open.
            var fixture = GltfMaterialEdit.ReadDocument(model,out var length);
            fixture["nodes"]!.AsArray().Add(new JsonObject { ["name"] = "Helper" });
            fixture["nodes"]![1]!["children"]!.AsArray().Add(5);
            fixture["skins"]![0]!["joints"]!.AsArray().Add(5);
            fixture["skins"]![0]!.AsObject().Remove("inverseBindMatrices");
            var animations = fixture["animations"]!.AsArray();
            var other = animations[0]!.DeepClone();
            other["name"] = "Other";
            var tracks = other["channels"]!.AsArray();
            tracks.RemoveAt(0);
            tracks.RemoveAt(0);
            animations.Add(other);
            var first = animations[0]!["channels"]!.AsArray();
            first.RemoveAt(2);
            first.RemoveAt(1);
            var helper = first[0]!.DeepClone();
            helper["target"]!["node"] = 5;
            first.Insert(0,helper);
            var bytes = GltfMaterialEdit.WriteDocument(model,length,fixture);
            var catalog = new RigWorkshop.LevelSource(["Orbit","Other"],2,-1,true,
                (_,_) => throw new InvalidOperationException("Unexpected external decode"));
            foreach (var explicitJoint in new[] { -1,5 })
            {
                var view = new RigWorkshop(bytes,"Test",false,true,CreateSurfaceBrush,0,explicitJoint,levels:catalog);
                try
                {
                    Test(view.ActiveNode == (explicitJoint < 0 ? 2 : 5),
                        "direct level selection prefers real weights and keeps an explicit helper selection");
                    view.Clips.SelectedIndex = 1;
                    Test(view.ActiveNode == 4,"second clip with a different joint");
                    view.Clips.SelectedIndex = 0;
                    Test(view.ActiveNode == 2 && view.Data.SequenceEqual(bytes),
                        "switching back selects the weighted channel and preserves all input bytes");
                }
                finally { view.CloseTest(); }
            }
        }
        var source = rig.NewMotion("Wave · 201",2,4,RigWorkshopDocument.Preset.Spin,1);
        var requested = new List<int>();
        var cancelled = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
        async Task<byte[]> Decode(int ordinal,CancellationToken cancel)
        {
            lock(requested) requested.Add(ordinal);
            if (ordinal == 3)
            {
                try { await Task.Delay(Timeout.Infinite,cancel); }
                finally { cancelled.TrySetResult(); }
            }
            if (ordinal == 2) throw new InvalidDataException("Unavailable decoder fixture");
            return source;
        }
        var level = new RigWorkshop.LevelSource(["Orbit","Wave · 201","Empty · 202","Cancel · 203"],1,-1,true,Decode);
        var studio = new RigWorkshop(model,"Orbital control",false,false,CreateSurfaceBrush,levels:level,projectSave:true)
            { Owner=this,Width=864,Height=590,ShowActivated=false,ShowInTaskbar=false };
        try
        {
            studio.Show();
            await Dispatcher.Yield(DispatcherPriority.Loaded);
            studio.UpdateLayout();
            var mesh = studio.View.Viewport;
            var selected = new HashSet<int>();
            for (int y=1; y<20 && selected.Count<3; y++)
                for (int x=1; x<20 && selected.Count<3; x++)
                    if (studio.PartAt(mesh,new Point(mesh.ActualWidth*x/20,mesh.ActualHeight*y/20)) is { Joint:true } bone)
                        selected.Add(bone.Id);
            Test(selected.Count >= 2,"picking different actual skin influences on a shared mesh");
            Test(studio.SaveProject.IsVisible && studio.Clips.Items.Count == 1,"project save and initial clip");
            studio.AnimatedOnly.IsChecked = true;
            studio.AnimatedOnly.RaiseEvent(new RoutedEventArgs(ButtonBase.ClickEvent));
            Test(studio.Bones.Items.Count == 3 && studio.Bones.Items.Cast<RigWorkshopDocument.Bone>().All(b => b.Joint && b.Tracks == "R"),"keyed joints");
            studio.Time.Text = "1";
            Click(studio.Go);
            studio.AxisZ.Text = "35";
            Click(studio.Library);
            var edited = studio.Data;
            Test(studio.LibraryItems.Items.Count == 4 && requested.Count == 0,"lazy catalog");
            studio.LibraryScope.SelectedIndex = 2;
            Test(studio.LibraryItems.Items.Count == 3,"level scope");
            await Capture(studio,"library-compact-nl.png");
            studio.LibrarySearch.Text = "202";
            Click(studio.LibraryOpen);
            await WaitFor(() => studio.LibraryOpen.IsEnabled,"decoder failure");
            Test(studio.LibraryStatus.Text.Contains("Unavailable decoder") && studio.Data == edited,"failed import is atomic");
            studio.LibrarySearch.Text = "203";
            Click(studio.LibraryOpen);
            await WaitFor(() => { lock(requested) return requested.Contains(3); },"decoder started");
            Click(studio.LibraryCancel);
            await WaitFor(() => cancelled.Task.IsCompleted && studio.LibrarySearch.IsEnabled,"cancel");
            Test(studio.Data == edited && studio.Surface.IsEnabled,"cancel leaves edits intact");
            Click(studio.Library);
            studio.LibrarySearch.Text = "201";
            Click(studio.LibraryOpen);
            await WaitFor(() => !studio.LibraryPanel.IsVisible || studio.LibraryOpen.IsEnabled,"new clip");
            Test(studio.ActiveClip == 1 && studio.ActiveNode == 4 && studio.Timeline.Tracks[1]?.Times.Length == 5,
                "selected decoded motion · " + studio.LibraryStatus.Text);
            Click(studio.Undo);
            Test(studio.Data == edited,"single undo removes only decoded motion");
            Click(studio.Redo);
            Click(studio.Library);
            Test(studio.LibraryItems.Items.Count == 4,"imported clip not offered twice");
            studio.LibraryScope.SelectedIndex = 1;
            Test(studio.LibraryItems.Items.Count == 2,"embedded scope");
            Click(studio.LibraryCancel);
            studio.Time.Text = "0,75";
            Click(studio.Go);
            studio.AxisX.Text = "25";
            var target = Path.Combine(output,"animated-skeleton.glb");
            studio.SaveGlbCopy(target);
            var again = new RigWorkshopDocument(File.ReadAllBytes(target));
            Test(again.Animation.Clips.Length == 2 && again.Animation.Clips[1].Channels.Single().Times.Contains(.75),"inserted key survives GLB reopen");
            Test(Math.Abs(RigWorkshopDocument.Degrees(again.Animation.Clips[0].Channels.First().At(1)).Z - 35) < .001,
                "existing joint edit survives second clip import");
            Test(again.Animation.Clips[0].Channels.Skip(1).Zip(rig.Animation.Clips[0].Channels.Skip(1)).All(pair =>
                pair.First.Times.SequenceEqual(pair.Second.Times) && pair.First.Values.SequenceEqual(pair.Second.Values)),
                "other bones untouched");
            Test(model.SequenceEqual(original) && requested.SequenceEqual([2,3,1]),"source preserved, only requested clips decoded");
            await Capture(studio,"animated-skeleton-compact-nl.png");
        }
        finally { studio.CloseTest(); }

        var sourceBox = new ModelBuilderDocument("Panel",[ModelBuilderDocument.Primitive(ModelBuilderShape.Box,"Panel",0)]).BuildGlb();
        var json = GltfMaterialEdit.ReadDocument(sourceBox,out var size);
        var part = json["nodes"]![0]!.AsObject();
        part.Remove("translation"); part.Remove("rotation"); part.Remove("scale");
        part["matrix"] = new JsonArray(0f,2f,0f,0f, -3f,0f,0f,0f, 0f,0f,1f,0f, 1f,2f,3f,1f);
        var stationary = GltfMaterialEdit.WriteDocument(sourceBox,size,json);
        var before = GltfModels.Read(stationary).First().Geometry.Positions;
        var document = new RigWorkshopDocument(stationary);
        var pose = document.Animation.Sample(document.Animation.Clips.Single(),0).Positions[0];
        Test(before.Count == pose.Count && before.Zip(pose).All(p => (p.First-p.Second).Length < .00001),"matrix conversion retains geometry");
        var panel = new RigWorkshop(stationary,"Instrument panel",false,true,CreateSurfaceBrush,projectSave:true)
            { Owner=this,Width=1120,Height=790,ShowActivated=false,ShowInTaskbar=false };
        try
        {
            panel.Show();
            await Dispatcher.Yield(DispatcherPriority.Loaded);
            panel.UpdateLayout();
            Test(panel.Bones.Items.Count == 1 && panel.Hierarchy.Text == "PARTS","no skeleton needed");
            panel.Kind.SelectedIndex = 0;
            panel.Time.Text = "1";
            Click(panel.Go);
            panel.AxisX.Text = "4";
            Click(panel.KeyValue);
            panel.AxisX.Text = "5";
            var target = Path.Combine(output,"animated-part.glb");
            panel.SaveGlbCopy(target);
            var again = new RigWorkshopDocument(File.ReadAllBytes(target));
            var motion = again.Animation.Clips.Single();
            var track = motion.Channels.Single(c => c.Path == PathKind.Translation);
            Test(track.Times.Length == 3 && track.At(0).X == 1 && track.At(1).X == 5 && track.At(2).X == 1,
                "existing rigid key updated without duplicate after reopen");
            var moved = again.Animation.Sample(motion,1).Positions[0];
            Test(moved.Zip(pose).All(p => Math.Abs((p.First-p.Second).X-4) < .0001),"actual object vertex displacement");
            await Capture(panel,"animated-part-en.png");
            var view = panel.View.Viewport;
            Test(view.Point3DtoPoint2D(moved.Concat(pose).ToArray()).All(p => p.X > 0 && p.Y > 0 &&
                p.X < view.ActualWidth && p.Y < view.ActualHeight),"manual move and rest position stay inside the viewport");
            var camera = panel.View.Camera ?? throw new InvalidOperationException("Workshop camera missing.");
            var userView = camera.Position + new System.Windows.Media.Media3D.Vector3D(.25,0,0);
            camera.Position = userView;
            panel.AxisX.Text = "15";
            Click(panel.KeyValue);
            Test(panel.View.Camera?.Position == userView,"a manual camera is never reset");
            Click(panel.Library);
            await Capture(panel,"library-en.png");
            Click(panel.LibraryCancel);
        }
        finally { panel.CloseTest(); }
        File.WriteAllText(Path.Combine(output,"rig-library-pass.txt"),
            "PASS · generated GLB fixtures · keyed joints · on-demand decode · filter · fault/cancel · undo/redo · edit and insert · matrix to TRS · actual vertices · GLB reopen · NL/EN");
    }
}
