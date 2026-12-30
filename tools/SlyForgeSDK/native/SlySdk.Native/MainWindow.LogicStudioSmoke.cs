using System.Collections.Concurrent;
using System.Diagnostics;
using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    // Private QA fixture. Only the in-memory, locally generated beacon from
    // this invocation can be launched without the interactive permissions box.
    private sealed class LogicTestSession(string output, string renderer)
    {
        private string? id;
        private string? expected;
        internal string? ExportedSha256 { get; set; }
        internal bool RuntimeAccepted { get; set; }
        private readonly ConcurrentQueue<string> lines = new();

        internal void ExpectGenerated(LogicDocument doc)
        {
            if (doc.Objects is not [{ Id: "beacon" }] || doc.Nodes is not
                [{ Id:"entered", Kind:LogicKind.EnterRadius }, { Id:"hello", Kind:LogicKind.Message }, { Id:"turn", Kind:LogicKind.Rotate }]
                || !doc.Assets.Single().Value.AsSpan().SequenceEqual(LogicStudioWindow.Shape("beacon")))
                throw new InvalidDataException("Expected the built-in beacon only.");
            id=doc.PackageId;
            expected=GuestWorkspace.Hash(doc.Encode());
        }

        internal bool AcceptGeneratedSample(string package, IEnumerable<string> permissions, GuestBuild.Result build,
            string? snapshot) =>
            expected != null && snapshot==expected && package==id && File.Exists(build.Package) &&
            ProjectArchive.FileHash(build.Package)==build.Sha256 &&
            permissions.SequenceEqual(new[]{"runtime.basic","hud.write","player.read","entity.read",
                "assets.read","assets.write","entity.write","mesh.write"});

        internal void Bound(ProcessStartInfo start)
        {
            if (!start.ArgumentList.Contains("--mod-test-world") || !start.ArgumentList.Contains("--no-mod-packages") ||
                !start.ArgumentList.Contains("--guest-required") || id==null || !start.ArgumentList.Contains(id))
                throw new InvalidOperationException("Missing isolated test world.");
            expected=null;
            start.Environment.Remove("SLY2N_RENDERER");
            foreach (var arg in new[] {"--headless","--fixed-dt","--frames","115","--size","960x540",
                "--renderer", renderer, "--screenshot",Path.Combine(output,"test-world.png")})
                start.ArgumentList.Add(arg);
            File.WriteAllLines(Path.Combine(output,"arguments.txt"),start.ArgumentList);
        }

        internal void Observe(string message)
        {
            if (message.Contains("sly-mod",StringComparison.Ordinal) || message.Contains("runtime:",StringComparison.Ordinal) ||
                message.Contains("renderer",StringComparison.OrdinalIgnoreCase) || message == "Presenting through OpenGL" ||
                message.StartsWith("115 frames:",StringComparison.Ordinal)) lines.Enqueue(message);
        }

        internal void Record(string[] stdout, string[] stderr)
        {
            // ReadOutput also returns the last lines already passed to Observe.
            // Keep them separate so actual repeated activations remain countable.
            File.WriteAllLines(Path.Combine(output,"guest.log"),lines);
            File.WriteAllLines(Path.Combine(output,"guest-tail.log"),stdout.Concat(stderr));
        }

        internal bool Confirmed() =>
            RuntimeAccepted && lines.Contains(renderer == "vulkan" ? "Renderer: Vulkan (chosen)" : "Presenting through OpenGL") &&
            new[]{"Logic ready","Logic Message hello","Logic Rotate turn"}.All(x=>lines.Contains($"sly-mod [{id}] info: {x}"));
    }

    private async Task SmokeLogicStudio(string output, bool game)
    {
        output=Path.GetFullPath(output);
        if (!IsSmokeTest() || Directory.EnumerateFileSystemEntries(output).Any() ||
            game && !Environment.GetCommandLineArgs().Contains("--smoke-game-profile"))
            throw new InvalidOperationException("Use an isolated smoke profile and a new directory.");
        bool usa = Environment.GetCommandLineArgs().Contains("--usa");
        var runtime = game ? SafeHouseInstallations.GuestRuntime(installedGames.Single(
            x=>x.Region==(usa ? "USA" : "Europe"))) : null;
        LogicTestSession? test = game ? new(output,usa ? "vulkan" : "opengl") : null;
        void Require(bool ok, string action)
        {
            File.AppendAllText(Path.Combine(output,"checks.txt"),(ok ? "PASS " : "FAIL ")+action+Environment.NewLine);
            if (!ok) throw new InvalidOperationException("Logic Studio · " + action);
        }

        static void Click(Button b)
        {
            if (!b.IsEnabled) throw new InvalidOperationException("Disabled control " + b.Name);
            b.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        }

        foreach (bool nl in game ? new[] { !usa } : new[] { true,false })
        {
            string tag=nl ? "nl" : "en";
            string file=Path.Combine(output,tag+"-test.slyn");
            string blank=Path.Combine(output,tag+"-blank.slyn");
            LogicProject.Save(blank,new LogicDocument(),nl);
            var view=CreateLogicStudio(runtime,nl,test);
            view.ShowActivated=false;
            view.Width=nl ? 960 : 1330;
            view.Height=nl ? 590 : 785;
            void Shot(string name)
            {
                view.UpdateLayout();
                CaptureValueForm(view,output,tag+"-"+name+".png");
            }
            void Choose(string p)
            {
                var socket = view.Board.Children.OfType<DockPanel>().Single(x=>AutomationProperties.GetAutomationId(x)==p);
                var input=PresentationSource.FromVisual(view) ?? throw new InvalidOperationException("No visual source.");
                socket.RaiseEvent(new KeyEventArgs(Keyboard.PrimaryDevice,input,Environment.TickCount,Key.Space)
                    { RoutedEvent=Keyboard.KeyDownEvent });
            }
            try
            {
                view.Show();
                await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
                bool Fits(FrameworkElement element)
                {
                    var p=element.TranslatePoint(new Point(),view);
                    return element.IsVisible && element.ActualWidth>0 && p.X>=-1 && p.Y>=-1 &&
                        p.X+element.ActualWidth<view.ActualWidth+1 && p.Y+element.ActualHeight<view.ActualHeight+1;
                }
                Require(view.Document.Nodes.Count==0 && view.Document.Objects.Count==0 && view.Empty.IsVisible,
                    tag+" · starts blank");
                Shot("empty");
                Require(new[] {view.Export,view.SaveProject,view.Check,view.Undo,view.Play,view.Graph,view.Basic,
                    view.Advanced,view.AddFirst,view.Sample}.All(Fits),tag+" · controls fit");
                if (!game) view.CheckLogicHud(view.HudTool, (ok, label) => Require(ok, tag+" · "+label),
                    (dialog, name) => CaptureValueForm(dialog, output, tag+"-hud-"+name+".png"));
                if (!game) view.CheckAuthoringGuards(output, (ok, label) => Require(ok, tag+" · "+label));
                if (!game) await view.CheckVisualGraph(output, (ok, label) => Require(ok, tag+" · "+label), Shot);
                if (!game) await view.CheckCatalog(output, (ok, label) => Require(ok, tag+" · "+label),
                    (dialog, name) => CaptureValueForm(dialog, output, tag+"-"+name+".png"));
                if (!game && Environment.GetCommandLineArgs().Contains("--logic-own-export"))
                    await view.CheckPrivateLift(output, (ok,label) => Require(ok,tag+" · "+label), Shot);
                Click(view.AddFirst);
                Require(view.Document.Objects.Count==1,tag+" · place a box");
                if (!game)
                {
                    var lift=view.Inspector.Children.OfType<Button>().Single(b => b.Tag as string == "lift");
                    lift.BringIntoView();
                    await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
                    Click(lift);
                    var items=view.Document.Nodes;
                    Require(items.Count==4 && items[0].FixedArea && items[1].Duration==.8 &&
                        items[2].Kind==LogicKind.Delay && items[3].Kind==LogicKind.ResetPose &&
                        view.Document.Validate(nl).Length==0,tag+" · lift and return chain");
                    Click(view.Graph);
                    await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
                    Require(view.Shelf.Children.OfType<Button>().Count(b => b.Tag is LogicKind)==Enum.GetValues<LogicKind>().Length,
                        tag+" · every node in the palette");
                    Shot("timed");
                    var pin = view.Inspector.Children.OfType<CheckBox>().Single();
                    var caption = pin.Content?.ToString();
                    Require(caption == (nl ? "Vast gebied" : "Fixed area") &&
                        pin.DesiredSize.Width <= view.Inspector.ActualWidth + 1 &&
                        view.Inspector.Children.OfType<TextBlock>().Any(label => label.Text == pin.ToolTip as string &&
                            label.TextWrapping == TextWrapping.Wrap), tag+" · fixed area caption and wrapped explanation");
                    Require(view.Center.ActualWidth >= 780 || (items[2].Y > items[1].Y + 126 && items[3].Y == items[2].Y),
                        tag+" · compact lift uses two rows");
                    Click(view.Basic);
                    Click(view.Undo);
                    Require(view.Document.Objects.Count==1 && view.Document.Nodes.Count==0 && view.Document.Wires.Count==0,
                        tag+" · one undo restores placement");
                }
                Click(view.Undo);
                Require(view.Document.Objects.Count==0,tag+" · undo placement");
                Click(view.Redo);
                Require(view.Document.Objects.Count==1,tag+" · redo placement");
                Click(view.Undo);
                Click(view.Sample);
                var doc=view.Document;
                Require(doc.Validate(nl).Length==0 && doc.Nodes.Count==3 && doc.Wires.Count==2 &&
                    doc.Objects.Count==1,tag+" · example valid");
                await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
                Shot("plan");
                Click(view.Preview);
                await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
                Require(view.Models.Content is { Bounds.IsEmpty:false },tag+" · real model preview");
                Shot("model");
                if (!game)
                {
                    await view.CheckModelControls((ok,label)=>Require(ok,tag+" · "+label),Shot);
                    doc=view.Document;
                }
                Click(view.Graph);
                await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
                Require(view.InspectorTitle.Text == (nl ? "Gebied betreden" : "Enter area"),
                    tag+" · opens the selected object's event");
                Shot("graph");
                Require(view.Board.Children.OfType<DockPanel>().Count()>=7,tag+" · real ports");
                Choose("hello.next"); Choose("turn.object");
                Require(doc.Wires.Count==2 && doc.Validate(nl).Length==0,tag+" · incompatible connection refused");
                Choose("turn.next"); Choose("hello.in");
                Require(doc.Wires.Count==2,tag+" · occupied input refused");
                var add = view.Shelf.Children.OfType<Button>().Single(b => b.Tag is LogicKind.MoveUp);
                Click(add);
                Require(doc.Nodes.Last().Kind==LogicKind.MoveUp && doc.Validate(nl).Length!=0,
                    tag+" · unconnected action blocks export");
                string move=doc.Nodes.Last().Id;
                Click(view.Check);
                var fix = view.Notice.Inlines.OfType<System.Windows.Documents.Hyperlink>().FirstOrDefault();
                Require(fix != null && !view.Notice.Text.Contains(move, StringComparison.Ordinal),
                    tag+" · readable link to invalid node");
                fix!.RaiseEvent(new RoutedEventArgs(System.Windows.Documents.Hyperlink.ClickEvent));
                Require(view.InspectorTitle.Text == (nl ? "Hoogte wijzigen" : "Move vertically"),
                    tag+" · diagnostic opens the correct inspector");
                Choose("turn.next"); Choose(move+".in");
                Require(doc.Wires.Count==3 && doc.Wires.Last().To==move,tag+" · connected via keyboard");
                Click(view.Undo); Click(view.Undo);
                Require(view.Document.Validate(nl).Length==0 && view.Document.Nodes.Count==3,tag+" · undo link and action");
                string otherHash = ProjectArchive.FileHash(blank);
                bool protectedOther=false;
                try { view.SaveTo(blank); }
                catch (IOException) { protectedOther=ProjectArchive.FileHash(blank)==otherHash; }
                Require(protectedOther,tag+" · existing unrelated project protected");
                view.SaveTo(file);
                view.SaveTo(file);
                string hash=GuestWorkspace.Hash(view.Document.Encode());
                view.LoadFile(file);
                Require(view.CurrentFile?.CanReplace==true && GuestWorkspace.Hash(view.Document.Encode())==hash,
                    tag+" · reopen and compare graph and asset hashes");
                if (game)
                {
                    test!.ExpectGenerated(view.Document);
                    string release=Path.Combine(output,"beacon.sly3mod");
                    await view.ExecuteOutput(release);
                    Require(File.Exists(release) && ProjectArchive.FileHash(release) == test.ExportedSha256,
                        tag+" · export · "+view.Notice.Text+" · SHA-256 "+test.ExportedSha256);
                    var source=PresentationSource.FromVisual(view)!;
                    view.RaiseEvent(new KeyEventArgs(Keyboard.PrimaryDevice,source,Environment.TickCount,Key.F5)
                        { RoutedEvent=Keyboard.PreviewKeyDownEvent });
                    var deadline=Stopwatch.StartNew();
                    while (!view.HostPanel.IsEnabled && deadline.Elapsed<TimeSpan.FromMinutes(5)) await Task.Delay(150);
                    Require(test.Confirmed() && File.Exists(Path.Combine(output,"test-world.png")),tag+" · F5 · "+view.Notice.Text);
                }
            }
            finally
            {
                if (view.HostPanel.IsEnabled) view.LoadFile(blank);
                view.Close();
            }
        }
    }
}

internal partial class LogicStudioWindow
{
    internal async Task CheckModelControls(Action<bool,string> require, Action<string> shot)
    {
        // Use the live Helix projection. Only the private input samples are synthetic.
        string untouched=Revision(Document);
        var first=Document.Objects.Single();
        string firstId=first.Id;
        var original=first.Asset;
        bool sn=Snap.IsChecked==true;
        Snap.IsChecked=true;
        DropObject("asset:"+original,new Point(first.X+160,first.Y));
        require(Document.Objects.Count==2 && Document.Assets.Count==1 &&
            Thing!=null && Thing.Id!=firstId,"second placement reuses geometry");
        string copy=Thing!.Id;
        UpdateLayout();
        Fit();
        await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
        PaintHandles();
        require(new[]{"x","y","z","xy","yaw"}.All(handlePoints.ContainsKey),"five visible 3D handles");
        shot("instances");
        var old=modelInstances[firstId].Transform.Value;
        var oldSecond=modelInstances[copy].Transform.Value;
        var src=Document.Clone().Objects.Single(x=>x.Id==copy);
        string previous=Revision(Document);
        foreach (var axis in new[]{"x","y","z","xy","yaw"})
        {
            var down=handlePoints[axis];
            require(HitGrip(down)==axis && StartModelDrag(down,axis,false),"3D grip "+axis);
            Point pivot=handlePoints["xy"];
            Vector dir=down-pivot;
            Point end;
            if (axis=="yaw") end=pivot+new Vector(dir.Y,-dir.X);
            else if (axis=="xy") end=down+new Vector(-64,23);
            else { dir.Normalize(); end=down+dir*56; }
            MoveModel(end);
            var modified=Thing!;
            var changes=new List<string>();
            if(modified.X!=src.X)changes.Add("x");
            if(modified.Y!=src.Y)changes.Add("y");
            if(modified.Z!=src.Z)changes.Add("z");
            if(modified.Yaw!=src.Yaw)changes.Add("yaw");
            require((axis=="xy"?changes.Count>0 && !changes.Contains("z") && !changes.Contains("yaw"):
                changes.SequenceEqual(new[]{axis})) && modelInstances[firstId].Transform.Value==old &&
                modelInstances[copy].Transform.Value!=oldSecond,"isolated 3D drag "+axis);
            if (axis=="z")
            {
                CancelDrag();
                Refresh();
                require(Revision(Document)==previous && modelInstances[copy].Transform.Value==oldSecond,"cancel 3D move");
                continue;
            }
            CommitModel();
            var changed=Revision(Document);
            if(axis=="yaw")
            {
                require(Math.Abs(Thing!.Yaw-90)<.00001,"snapped quarter turn");
                shot("turned");
            }
            Restore(false);
            require(Revision(Document)==previous && modelInstances[copy].Transform.Value==oldSecond,"3D undo "+axis);
            Restore(true);
            require(Revision(Document)==changed && modelInstances[firstId].Transform.Value==old,"3D redo "+axis);
            Restore(false);
        }
        Restore(false);
        selected=firstId;
        Snap.IsChecked=sn;
        Refresh(true);
        require(Revision(Document)==untouched,"3D editing round trip");
    }

    internal async Task CheckCatalog(string output, Action<bool,string> require, Action<Window,string> capture)
    {
        var path = Path.Combine(output, (nl ? "nl" : "en") + "-model.slyn");
        static IEnumerable<DependencyObject> Controls(DependencyObject root)
        {
            yield return root;
            foreach (var child in LogicalTreeHelper.GetChildren(root).OfType<DependencyObject>())
                foreach (var nested in Controls(child)) yield return nested;
        }
        static bool HasId(DependencyObject control, string id) => AutomationProperties.GetAutomationId(control) == id;
        async Task Drive()
        {
            var dialog = OwnedWindows.OfType<Window>().Single(w => HasId(w, "logic-catalog"));
            try
            {
                var controls = Controls(dialog).ToArray();
                var filter = controls.OfType<TextBox>().Single(x => HasId(x, "logic-catalog-search"));
                var rows = controls.OfType<ListBox>().Single(x => HasId(x, "logic-catalog-list"));
                var rule = controls.OfType<ComboBox>().Single(x => HasId(x, "logic-catalog-reaction"));
                var add = controls.OfType<Button>().Single(x => HasId(x, "logic-catalog-add"));
                filter.Text = "no-such-object";
                require(!add.IsEnabled && rows.Items.Count == 0, "empty search cannot apply stale model");
                filter.Text = "v_canal lighthouse";
                rule.SelectedIndex = 2;
                var timer = Stopwatch.StartNew();
                while (!add.IsEnabled && timer.Elapsed < TimeSpan.FromSeconds(15)) await Task.Delay(35);
                require(rows.Items.Count == 1 && add.IsEnabled && add.IsVisible, "filtered static preview accepts a private copy");
                dialog.UpdateLayout();
                capture(dialog, "catalog");
                add.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            }
            finally { if (dialog.IsVisible) dialog.Close(); }
        }
        try
        {
            require(Shelf.Children.OfType<Button>().Any(b => HasId(b, "logic-game-model")) &&
                Shelf.Children.OfType<Button>().Any(b => HasId(b, "logic-donor-open")), "separate object and vehicle shelf actions");
            Task? driven = null;
            OpenCatalog(_ =>
            {
                driven = Dispatcher.InvokeAsync(Drive, DispatcherPriority.ApplicationIdle).Task.Unwrap();
                return Task.FromResult<LogicCatalogItem[]>([
                    new("Block", "v_ext", _ => GltfModels.Read(Shape("box"))),
                    new("Lighthouse", "v_canal", _ => GltfModels.Read(Shape("beacon")))]);
            });
            await (driven ?? throw new InvalidOperationException("Catalog did not open."));
            var id = Document.Objects.Single().Id;
            var asset = Document.Objects.Single().Asset;
            string revision = Revision(Document);
            require(Document.HasGameModels && Document.Nodes.Count == 4 && Document.Wires.Count == 3 &&
                Document.Nodes[0].Target == id && Document.Nodes[1].Kind == LogicKind.MoveUp &&
                Document.Validate(nl).Length == 0 && Models.Content is { Bounds.IsEmpty:false },
                "import creates mesh and a working lift graph");
            Restore(false);
            require(Document.Objects.Count == 0 && Document.Assets.Count == 0 && Document.Nodes.Count == 0 &&
                Document.Wires.Count == 0 && !Document.HasGameModels, "one undo removes the entire import");
            Restore(true);
            require(revision == Revision(Document), "redo restores source and graph");
            SelectObject(id);
            Duplicate();
            var second = Thing!;
            var original = Document.Assets[asset].ToArray();
            var edit = Inspector.Children.OfType<Button>().Single(b => HasId(b, "logic-edit-model"));
            var editOperation = Dispatcher.InvokeAsync(() =>
            {
                var builderWindow = OwnedWindows.OfType<ModelBuilderWindow>().Single(w => w.IsVisible);
                try
                {
                    require(builderWindow.PartList.Items.Count == 7 && builderWindow.PartList.SelectedIndex == 0,
                        "Model Builder opens the selected placement with all seven parts");
                    builderWindow.ColorHex.Text = "#129843";
                    builderWindow.SaveModel.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                    require(!builderWindow.IsVisible, "Model Builder applies changes to Logic");
                }
                finally { if (builderWindow.IsVisible) builderWindow.Close(); }
            }, DispatcherPriority.ApplicationIdle);
            edit.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            await editOperation.Task;
            var draft = Document.EditableModel(second, nl);
            require(Document.Objects[0].Asset == asset && Document.Assets[asset].AsSpan().SequenceEqual(original) &&
                draft.Parts[0].Hex == "#129843" && second.Asset != asset && Document.Nodes[0].Target == id &&
                Inspector.Children.OfType<Button>().Any(b => HasId(b, "logic-edit-model")), "editing a copy retains original and links");
            var current = Revision(Document);
            capture(this, "catalog-edited");
            ReplacePlacement(second, draft, new byte[1024*1024+1]);
            require(current == Revision(Document), "oversized replacement rolls back");
            var stored = LogicProject.Save(path, Document, nl);
            var again = LogicProject.Read(path, nl);
            var source = LogicCodeBridge.Generate(again.Document, nl);
            require(stored.CanReplace && again.CanReplace && Revision(again.Document) == current &&
                again.Document.EditableModel(again.Document.Objects[1], nl).Parts[0].Hex == "#129843" &&
                LogicCodeBridge.TryConvert(again.Document, source, out var clone, out _, nl) &&
                Revision(clone) == current && LogicSource.Models(clone).Length == 2,
                "editable sources survive save, reopen and code bridge");
            var tamper = again.Archive.Entries.First(pair => pair.Key.StartsWith("editor/logic-models/", StringComparison.Ordinal));
            tamper.Value[^1] ^= 1;
            bool rejected = false;
            try { LogicDocument.Read(again.Document.Encode(), again.Archive.Entries, nl); }
            catch (InvalidDataException) { rejected = true; }
            require(rejected, "mismatched model source rejected");
        }
        finally { advanced = false; Reset(NewDocument(), null); }
    }

    // Opt in with --smoke-logic-studio <fresh-folder> --logic-own-export.
    // No game profile, automatic grants or files from outside this smoke.
    internal async Task CheckPrivateLift(string output, Action<bool,string> require, Action<string> shot)
    {
        string prefix = nl ? "nl" : "en";
        string model = Path.Combine(output, prefix + "-Ramp.glb");
        string path = Path.Combine(output, prefix + "-lift.slyn");
        string export = Path.Combine(output, prefix + "-lift.sly3mod");
        TextBox NumberField(string label) => Inspector.Children.OfType<TextBox>().Single(b =>
            AutomationProperties.GetName(b).StartsWith(label + "   ", StringComparison.Ordinal));
        void F5()
        {
            var source = PresentationSource.FromVisual(this) ?? throw new InvalidOperationException("No visual source.");
            RaiseEvent(new KeyEventArgs(Keyboard.PrimaryDevice,source,Environment.TickCount,Key.F5)
                { RoutedEvent=Keyboard.PreviewKeyDownEvent });
        }
        try
        {
            require(edition == null && !Play.IsEnabled && Document.Objects.Count == 0 &&
                Document.Nodes.Count == 0, "private lift starts from an empty editor without a game");
            byte[] glb = new ModelBuilderDocument("Ramp", [
                ModelBuilderDocument.Primitive(ModelBuilderShape.Wedge,"Ramp",0) with
                    { Hex="#26BA96", Scale=new(1.6,.6,1.1) }]).BuildGlb();
            using (var stream = new FileStream(model, FileMode.CreateNew, FileAccess.Write)) stream.Write(glb);
            ImportModelFile(model);
            require(Document.Objects.Single().Name == prefix + "-Ramp" &&
                Document.Assets.Single().Value.SequenceEqual(glb) && Document.Nodes.Count == 0,
                "imported a standalone model with no sample rule");
            var lift = Inspector.Children.OfType<Button>().Single(b => b.Tag as string == "lift");
            lift.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            NumberField(T("Straal (cm)", "Radius (cm)")).Text = "325";
            NumberField(T("Verplaatsing Z (cm)", "Offset Z (cm)")).Text = "165";
            var duration = NumberField(T("Duur (s)", "Duration (s)"));
            duration.Text = "12";
            duration.Text = "125";
            F5();
            require(Notice.Text == NumberWarning && HostPanel.IsEnabled, "F5 blocked before runtime lookup on invalid duration");
            await ExecuteOutput(export);
            require(Notice.Text == NumberWarning && !File.Exists(export), "invalid duration blocked export");
            duration.Text = nl ? "1,75" : "1.75";
            F5();
            require(Notice.Text.Contains(T("Gamegegevens", "Game data"), StringComparison.Ordinal) &&
                HostPanel.IsEnabled, "valid F5 without data points to game data");
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            shot("own-easy");

            SelectNode(Document.Nodes.Single(n => n.Kind == LogicKind.Delay).Id);
            NumberField(T("Wachttijd (s)", "Wait (s)")).Text = nl ? "0,35" : "0.35";
            SelectNode(Document.Nodes.Single(n => n.Kind == LogicKind.ResetPose).Id);
            NumberField(T("Duur (s)", "Duration (s)")).Text = nl ? "1,25" : "1.25";
            Restore(false);
            require(Document.Nodes.Last().Duration == .8, "undo return duration");
            Restore(true);
            require(Document.Nodes is [{ Kind:LogicKind.EnterRadius, FixedArea:true, Value:325 },
                { Kind:LogicKind.MoveUp, Value:165, Duration:1.75 }, { Kind:LogicKind.Delay, Value:.35 },
                { Kind:LogicKind.ResetPose, Duration:1.25 }] && Valid(), "edited fixed area, lift, wait and return");
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            shot("own-return");
            string revision = Revision(Document);
            SaveTo(path);
            advanced = false;
            LoadFile(path);
            require(CurrentFile?.CanReplace == true && !Dirty && Revision(Document) == revision &&
                Document.Assets.Single().Value.SequenceEqual(glb), "edited lift reopened with its exact GLB");
            await ExecuteOutput(export);
            require(File.Exists(export) && Revision(Document) == revision && !Dirty &&
                ProjectArchive.FileHash(model) == GuestWorkspace.Hash(glb), "export leaves source and project unchanged");
            var info = GuestLibrary.Inspect(export);
            require(!info.Enabled && info.Id == Document.PackageId && info.Regions.SequenceEqual(new[]{"Europe","USA"}) &&
                info.Permissions.SequenceEqual(LogicSource.Permissions(Document)) &&
                info.Assets.SequenceEqual(new[]{Document.Objects.Single().Asset}),
                "one inactive PAL and USA export · " + ProjectArchive.FileHash(export));
        }
        finally
        {
            advanced = false;
            Reset(NewDocument(), null);
        }
    }

    private void CheckNumberGuards(string output, Action<bool,string> require)
    {
        var box = Document.Objects.Single();
        Edit(() => AddLift(box));
        var motion = Document.Nodes.Single(n => n.Kind == LogicKind.MoveUp);
        SelectNode(motion.Id);
        var duration = Inspector.Children.OfType<TextBox>().Last();
        var original = Revision(Document);
        duration.Text = "1";
        duration.Text = "12";
        duration.Text = "125";
        require(!Valid() && duration.Text == "125" && Revision(Document) == original,
            "invalid duration rejects a valid prefix without changing the model");
        var target = Path.Combine(output, nl ? "invalid-nl.slyn" : "invalid-en.slyn");
        bool blocked = false;
        try { SaveTo(target); }
        catch (InvalidDataException ex) { blocked = ex.Message == NumberWarning; }
        require(blocked && !File.Exists(target), "invalid number prevents saving stale values");
        var input = PresentationSource.FromVisual(this) ?? throw new InvalidOperationException("No visual source.");
        duration.RaiseEvent(new KeyEventArgs(Keyboard.PrimaryDevice,input,Environment.TickCount,Key.Escape)
            { RoutedEvent = Keyboard.PreviewKeyDownEvent });
        require(Valid() && motion.Duration == .8 && duration.Text == N(.8), "Esc restores the full original duration");
        duration.Text = nl ? "1,75" : "1.75";
        require(Valid() && motion.Duration == 1.75, "valid duration after correction");
        duration.Text = "12";
        duration.Text = "125";
        require(!Valid() && motion.Duration == 1.75, "second edit preserves last validated duration");
        SelectObject(box.Id);
        require(Valid() && motion.Duration == 1.75, "changing inspector discards only invalid input");
    }

    // Called only by the UI smoke. Synthetic state models a captured drag.
    internal void CheckAuthoringGuards(string output, Action<bool, string> require)
    {
        try
        {
            AddShape("box");
            var item = Document.Objects.Single();
            var before = Revision(Document);
            drag = new(new Point(), item.Id, false, item.X, item.Y, Document.Clone(), "xy");
            item.X += 100;
            var input = PresentationSource.FromVisual(this) ?? throw new InvalidOperationException("No visual source.");
            RaiseEvent(new KeyEventArgs(Keyboard.PrimaryDevice, input, Environment.TickCount, Key.Escape)
                { RoutedEvent = Keyboard.PreviewKeyDownEvent });
            require(drag == null && Revision(Document) == before, "Escape restores the placement");
            Inspector.Children.OfType<TextBox>().First().Text = "Marker QA";
            require(Document.Objects.Single().Name == "Marker QA", "inspector edits the restored document");
            Restore(false);
            require(Revision(Document) == before, "undo edit after Escape");

            SelectObject(item.Id);
            ChoosePage(Graph, new RoutedEventArgs());
            Duplicate();
            require(Revision(Document) == before, "empty graph selection cannot duplicate the scene object");
            RemoveSelected();
            require(Revision(Document) == before, "empty graph selection cannot delete the scene object");
            SelectObject(item.Id);
            var count = history.Count;
            AddInstance(LogicDocument.AssetRoot+"invalid.glb", "Invalid", bytes:new byte[32]);
            require(Revision(Document) == before && history.Count == count && Document.Validate(nl).Length == 0,
                "invalid model leaves scene and undo stack intact");

            CheckNumberGuards(output, require);
            Reset(NewDocument(), null);
            advanced = false;
            AddShape("box");
            var box = Document.Objects.Single();
            Edit(() => AddRule(box, false));
            var message = Document.Nodes.Single(n => n.Kind == LogicKind.Message);
            require(message.Text.Length == 0 && Document.Validate(nl).Length != 0,
                "a user's own object never receives the beacon text");
            message.Text = "Marker in range";
            require(Document.Validate(nl).Length == 0, "custom trigger with own message");

            Reset(NewDocument(), null);
            AddNode(LogicKind.Start);
            AddNode(LogicKind.Message);
            var nodes = Document.Nodes;
            require(nodes[1].Text.Length == 0, "a standalone HUD action starts blank");
            nodes[1].Text = "Start!";
            Document.Wires.Add(new(nodes[0].Id, "next", nodes[1].Id, "in"));
            require(Document.Validate(nl).Length == 0 && LogicSource.Models(Document).Length == 0 &&
                LogicSource.Permissions(Document).SequenceEqual(new[] {"runtime.basic", "hud.write"}),
                "a HUD graph requires only the baseline permissions and no model");
        }
        finally
        {
            CancelDrag();
            advanced = false;
            Reset(NewDocument(), null);
        }
    }
}
