using System.Diagnostics;
using System.IO;
using System.Text;
using System.Text.Json;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    // Run under --smoke-studio-assistant in a fresh test directory. No real
    // account, prompt, existing project, profile, game, or external app is used.
    private async Task SmokeAssistant(string output)
    {
        if (!IsSmokeTest()) throw new InvalidOperationException();
        output = Path.GetFullPath(output);
        // The last line must survive an external timeout. Never log the prompt,
        // protocol payloads, local paths or account information.
        using var progress = new StreamWriter(new FileStream(Path.Combine(output, "assistant-progress.txt"),
            FileMode.CreateNew, FileAccess.Write, FileShare.Read), new UTF8Encoding(false)) { AutoFlush = true };
        var clock = Stopwatch.StartNew();
        string phase = "setup";
        void Step(string name) => progress.WriteLine($"{clock.ElapsedMilliseconds,7} ms {phase} {name}");
        List<string> checks = [];
        void Check(bool success, string name)
        {
            if (!success)
            {
                Step("FAIL " + name);
                throw new InvalidDataException("Assistant · "+name);
            }
            checks.Add(name);
            if (!name.StartsWith("control ", StringComparison.Ordinal)) Step("PASS " + name);
        }
        static void Press(Button b) => b.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        static async Task Pump() => await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
        static void Refused(Action run)
        {
            try { run(); }
            catch (StudioAiException) { return; }
            throw new InvalidDataException("Invalid proposal accepted.");
        }
        async Task Photo(StudioAssistant wnd,string label)
        {
            Step("capture " + label);
            await Pump();
            wnd.UpdateLayout();
            var view = (FrameworkElement)wnd.Content;
            var dpi = VisualTreeHelper.GetDpi(view);
            var shot = new RenderTargetBitmap((int)Math.Ceiling(view.ActualWidth*dpi.DpiScaleX),
                (int)Math.Ceiling(view.ActualHeight*dpi.DpiScaleY),dpi.PixelsPerInchX,dpi.PixelsPerInchY,PixelFormats.Pbgra32);
            shot.Render(view);
            var enc = new PngBitmapEncoder();
            enc.Frames.Add(BitmapFrame.Create(shot));
            using var file = new FileStream(Path.Combine(output,label+".png"),FileMode.CreateNew);
            enc.Save(file);
            Check(wnd.BodyScroll.ScrollableWidth < 1 && wnd.BodyScroll.ViewportHeight > 30, "layout "+label);
            foreach (var b in new[]{wnd.Connect, wnd.Apply,wnd.Discard,wnd.RunExample,wnd.ContextButton,wnd.Revert,
                wnd.CopyConfig,wnd.Prev,wnd.Play,wnd.Next,wnd.Bridge,wnd.UsePrompt,
                wnd.SaveWork,wnd.TestWork,wnd.ExportWork,wnd.InstallWork})
                Check(!b.IsVisible || b.ActualWidth >= b.DesiredSize.Width - b.Margin.Left - b.Margin.Right - 1,"control "+label+" "+b.Name);
        }
        static string Ask(StudioAiRequest c,string actions) =>
            "{\"revision\":\""+c.Revision+"\",\"summary\":\"Test\",\"actions\":"+actions+"}";
        StudioAssistant WindowForSmoke(string id)
        {
            var client = new ChatGptPlanClient(settings.Language != "en",Path.Combine(output,id),
                new DenyAssistantInternet(), _=>throw new InvalidOperationException("No browser in smoke."));
            assistant = new StudioAssistant(this,settings.Language != "en",client);
            assistant.Show();
            assistant.Closed += (_,_) => assistant = null;
            return assistant;
        }

        Step("locate Cinematic v2.slyn");
        string source = ShaderSample(CinematicTitle) ?? throw new FileNotFoundException(
            "Missing Cinematic v2.slyn in Samples/shader-studio or GuestSDK/samples/shader-studio.");
        var hash = ProjectArchive.FileHash(source);
        Step("validate Cinematic v2.slyn");
        var fixture = ReadShaderSample(source);
        var guids = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        Check(Guid.TryParse(fixture.Manifest["projectGuid"]?.ToString(), out var sampleId)
            && guids.Add(sampleId.ToString("D")), "valid sample identity");
        foreach (var language in new[]{"nl","en"})
        {
            phase = language;
            Step("start level");
            Run("language-"+language);
            var id=language+"-";
            modified=false;
            string file=Path.Combine(output,id+"custom.slyn");
            Check(CreateDesignedLevel(file,true),"created local level");
            var wnd=WindowForSmoke(id+"offline");
            await Pump();
            Check(!wnd.Composer.IsVisible && wnd.Connect.IsVisible, "no account");
            await Photo(wnd,id+"home");
            var original=CaptureProject();
            foreach (var target in new[]{AiTarget.Level,AiTarget.Shader,AiTarget.Model,AiTarget.Hud})
            {
                wnd.Destination.SelectedIndex=(int)target;
                var start=AssistantContext(target);
                Check(!start.Context.Contains(output,StringComparison.OrdinalIgnoreCase) &&
                    !start.Context.Contains("private-source") && start.Walkthrough!=null, "new project context "+target);
                Refused(()=>start.Preview(Ask(start,"[{\"op\":\"scene.duplicate\"}]")));
                Refused(()=>start.Preview(Ask(start,"[{\"op\":\"install\",\"path\":\"not-allowed\"}]")));
                var preview=start.Preview(start.Walkthrough!);
                var approved=preview.Steps[^1].Frame;
                var chosen=Path.Combine(output,id+"new-"+target+".slyn");
                var path=AiNewPath(chosen);
                Check(!File.Exists(path) && SameWorkingCopy(original,CaptureProject()),"no mutation on preview "+target);
                WriteAiStarter(target,approved,path);
                var saved=ProjectArchive.Load(path);
                Check(target switch {
                    AiTarget.Shader=>GuestWorkspace.IsGuest(saved) && GuestShaders.Present(saved) &&
                        File.Exists(Path.Combine(Path.GetDirectoryName(path)!,GuestWorkspace.Marker)),
                    AiTarget.Hud=>AiHudPresent(saved),
                    AiTarget.Model=>ReadProjectScene(saved).Count>0,
                    _=>LevelDesign.Read(saved.Entries[LevelDesign.Entry],language=="nl",playable:true).Npcs.Count==1
                },"new project round trip "+target);
                Refused(()=>AiNewPath(chosen));
                Check(SameWorkingCopy(original,CaptureProject()),"original unchanged "+target);
                await Pump();
                if (target==AiTarget.Shader) await Photo(wnd,id+"new-shader");
            }
            wnd.Destination.SelectedIndex=0;
            await Pump();
            Check(wnd.SaveWork.IsVisible && !wnd.InstallWork.IsVisible,"level package route");
            var c=AssistantContext();
            Check(!c.Context.Contains(output,StringComparison.OrdinalIgnoreCase) && !c.Context.Contains("private-source"),
                "no filenames");
            Refused(()=>c.Preview(Ask(c,"[{\"op\":\"level.paint\",\"x\":1,\"x\":4,\"y\":1,\"tile\":\"land\"}]")));
            Refused(()=>c.Preview(Ask(c,"[{\"op\":\"level.paint\",\"x\":0,\"y\":1,\"tile\":\"land\"},{\"op\":\"shell\"}]")));
            Refused(()=>c.Preview(Ask(c,"[{\"op\":\"level.npc\",\"kind\":\"ecto\",\"x\":9,\"y\":9}]")));
            Refused(()=>c.Preview(Ask(c,"[{\"op\":\"level.generate\",\"layout\":\"canals\",\"seed\":42,\"guards\":17,\"crates\":1}]")));
            Check(SameWorkingCopy(original,CaptureProject()), "invalid proposals atomic");
            int retries=0;
            var bad=Ask(c,"[{\"op\":\"level.generate\",\"layout\":\"canals\",\"seed\":42,\"guards\":17,\"crates\":1}]");
            var fixedPlan=await StudioPlanRepair.ValidateAsync(c,bad,hint=>{
                Check(!hint.Contains(output,StringComparison.OrdinalIgnoreCase),"no path in repair request");
                retries++;
                return Task.FromResult(c.Walkthrough!);
            },_=>{},CancellationToken.None);
            Check(retries==1 && fixedPlan.Steps.Count==3 && SameWorkingCopy(original,CaptureProject()), "repair validated and pending");
            try {
                await StudioPlanRepair.ValidateAsync(c,bad,_=>{retries++;return Task.FromResult(bad);},_=>{},CancellationToken.None);
                throw new InvalidDataException("repair exceeded bounds");
            } catch(StudioAiException) { Check(retries==2,"failed repair stops"); }
            try {
                await StudioPlanRepair.ValidateAsync(c,bad.Replace(c.Revision,"expired"),_=>throw new InvalidDataException(),_=>{},CancellationToken.None);
                throw new InvalidDataException("stale repair");
            } catch(StudioAiException issue) { Check(issue.Stale,"no retry on stale revision"); }
            using(var stop=new CancellationTokenSource()) {
                try {
                    await StudioPlanRepair.ValidateAsync(c,bad,_=>{stop.Cancel();return Task.FromResult(c.Walkthrough!);},_=>{},stop.Token);
                    throw new InvalidDataException("cancelled repair");
                } catch(OperationCanceledException) { Check(SameWorkingCopy(original,CaptureProject()),"cancellation leaves original"); }
            }
            var plan=c.Preview(c.Walkthrough!);
            Check(plan.Steps.Count==3 && SameWorkingCopy(original,CaptureProject()),"three real frames");
            Press(wnd.OpenExample);
            await Pump();
            Check(wnd.Apply.IsVisible && wnd.Steps.Children.Count==3,"review shown");
            for (int i=0;i<3;i++)
            {
                Press((Button)wnd.Steps.Children[i]);
                await Photo(wnd,id+"stage-"+(i+1));
            }
            wnd.Width=354;
            wnd.Height=506;
            await Photo(wnd,id+"narrow");
            wnd.Width=496;
            wnd.Height=745;
            Press(wnd.Apply);
            var level=LevelDesign.Read(project!.Entries[LevelDesign.Entry],language=="nl",playable:true);
            Check(level.Npcs.Count==1 && level.CountLand()==144 && level.Npcs[0].Route.Count>=3 && modified,
                "island + guard + linked path");
            Refused(plan.Apply);
            var state=AssistantContext();
            Check(state.Context.Contains("\"grid\"") && state.Context.Contains("\"points\""),"updated grid/route context");
            var env=state.Preview(state.Walkthrough!);
            Check(env.Steps.Count==2,"local environment proposal");
            ChangeHistory(false);
            Check(SameWorkingCopy(original,CaptureProject()),"one-step undo");
            Refused(env.Apply);
            ChangeHistory(true);
            Check(SameWorkingCopy(plan.Steps[^1].Frame,CaptureProject()),"one-step redo");
            Press(wnd.Revert);
            Check(SameWorkingCopy(original,CaptureProject()),"revert proposal");
            var generated=AssistantContext();
            var next=generated.Preview(Ask(generated,"[{\"op\":\"level.generate\",\"layout\":\"islands\",\"seed\":42,\"guards\":3,\"crates\":8}]"));
            next.Apply();
            Check(LevelDesign.Read(project!.Entries[LevelDesign.Entry],language=="nl",playable:true).Npcs.Count==3,
                "generate + guards");
            UndoAssistantChange();
            Check(SameWorkingCopy(original,CaptureProject()),"undo generator");
            modified=false;
            StartProject("Studio scene", "QA", false, includeSourceExamples:false);
            Show("scene");
            await Pump();
            Refused(plan.Apply);
            var blank=CaptureProject();
            var sceneRequest=AssistantContext();
            Check(sceneRequest.Walkthrough!=null,"scene model available");
            Press(wnd.RunExample);
            await Pump();
            Check(wnd.Steps.Children.Count==1,"one model");
            Press(wnd.Next);
            await Photo(wnd,id+"model");
            Press(wnd.Apply);
            Check(selected!=null && selected.Asset.EndsWith(".glb",StringComparison.OrdinalIgnoreCase)
                && project!.Entries.ContainsKey(selected.Asset), "new GLB");
            var built = ModelBuilderDocument.Read(project!.Entries[ModelBuilderSourcePath(selected!.Asset)]);
            var crateView = AiPreviewScene(project,true);
            Check(built.Parts.Length >= 50 && built.Parts.Any(p=>p.Png is {Length:>100}) &&
                crateView is { Triangles:>2000 } && built.BuildGlb().SequenceEqual(project.Entries[selected.Asset]),
                "editable detailed crate · textured GLB round trip");
            SmokeAiAssets(Check);
            if (language=="nl")
            {
                wnd.AppsTab.IsChecked=true;
                await Pump();
                await SmokeAssistantBridge(wnd,output,Step,assets:true);
                wnd.DemoTab.IsChecked=true;
                await Pump();
            }
            Check(wnd.Revert.IsVisible && wnd.Revert.IsEnabled,"undo model available after switching tabs");
            Press(wnd.Revert);
            Check(SameWorkingCopy(blank,CaptureProject()),"undo model");
            modified=false;
            // Opening a standalone guest .slyn asks the user to select a parent.
            // Publish a complete, uniquely identified checkout per language first.
            var capacity = fixture.Snapshot();
            const string samplePal = GuestLevelParts.Root + "Europe/003/files/Worlds/v_ext/World/";
            const string sampleUsa = GuestLevelParts.Root + "USA/003/files/Worlds/v_ext/World/";
            capacity.Entries.Add(samplePal + "329 v_ext/Objects.bin", [0,0]);
            capacity.Entries.Add(sampleUsa + "328 v_ext/Objects.bin", [0,0]);
            capacity.Entries.Add(samplePal + "Groups.bin", new byte[GuestLevelParts.TableBytes]);
            var measured = GuestLevelBudget.Read(capacity);
            Check(measured is { Count:3, Pal:2, Usa:1, Fits:true, MissingEditions:false }
                && measured.Bytes == 4 + GuestLevelParts.TableBytes, "saved edition budgets");
            Check(!JsonSerializer.Serialize(measured.Report(true)).Contains("v_ext"), "level budget omits saved file names");
            capacity.Entries[samplePal+"Groups.bin"] = new byte[GuestLevelParts.TableBytes + 1];
            Check(!GuestLevelBudget.Read(capacity).Fits, "oversized group table");
            capacity.Entries.Add(samplePal.Replace("v_ext","v_canal")+"333 v_canal/Objects.bin", []);
            Check(GuestLevelBudget.Read(capacity) is { Truncated:true, MissingEditions:true }, "incomplete level preflight");
            Check((measured with { LargestObject=GuestLevelParts.MaxBytes, Bytes=GuestLevelParts.MaxTotalBytes, Pal=15 }).Fits
                && !(measured with { LargestObject=GuestLevelParts.MaxBytes+1 }).Fits
                && !(measured with { Bytes=GuestLevelParts.MaxTotalBytes+1L }).Fits
                && !(measured with { Pal=16 }).Fits, "level file, count and total boundaries");
            Step("create shader checkout");
            var shaderRoot = Path.Combine(output, id + "shader");
            var shaderFile = GuestWorkspace.CreateRecovered(fixture, Path.Combine(shaderRoot, id + "shader.slyn"));
            Check(File.Exists(Path.Combine(shaderRoot, GuestWorkspace.Marker)), "shader checkout marker");
            Step("open shader checkout");
            Open(shaderFile);
            Check(projectPath == shaderFile && guestWorkspace?.Root == shaderRoot &&
                Guid.TryParse(project?.Manifest["projectGuid"]?.ToString(), out var copyId)
                && guids.Add(copyId.ToString("D")), "independent shader checkout");
            // Exercise the real Control Studio proposal and stale-selection guard without
            // opening a dialog or reading a game installation in the offline test.
            var live = project ?? throw new InvalidDataException();
            var known = installedGames;
            var active = activeInstallation;
            var reviewProject = live.Snapshot();
            try
            {
                reviewProject.Manifest["regions"] = new System.Text.Json.Nodes.JsonArray("Europe","USA");
                reviewProject.Entries.Add(samplePal+"329 v_ext/Objects.bin",[0,0]);
                reviewProject.Entries.Add(GuestLevelParts.Root+"Europe/003/mod.json",[123,125]);
                var transferLevel = new SafeHouseInstallations.World(3,"v_ext");
                var eu = new SafeHouseInstallations.Installation("","", "Europe",null,[transferLevel]);
                var us = new SafeHouseInstallations.Installation("","", "USA",null,[transferLevel]);
                installedGames = [eu,us];
                activeInstallation = eu;
                project = reviewProject;
                var transferReview = StudioContext();
                using var details = JsonDocument.Parse(transferReview.Context);
                var offered = details.RootElement.GetProperty("levelBudget").GetProperty("reviewableTransfers");
                Check(offered.GetArrayLength()==1 && offered[0].GetProperty("to").GetString()=="USA",
                    "level review offers only a missing region");
                const string askMove = "[{\"op\":\"level.reviewTransfer\",\"world\":\"v_ext\",\"from\":\"PAL\",\"to\":\"USA\"}]";
                var transferMove = transferReview.Preview(Ask(transferReview,askMove));
                Check(transferMove.Steps.Count==1 && transferMove.Walk!=null,"review opens via one visible step");
                Refused(()=>transferReview.Preview(Ask(transferReview,askMove.Replace("v_ext","m_ext"))));
                Refused(()=>transferReview.Preview(Ask(transferReview,askMove.Replace("USA","PAL"))));
                Refused(()=>transferReview.Preview(Ask(transferReview,askMove.Replace("}]",",\"force\":true}]"))));
                transferMove.Walk!.Start();
                installedGames = [eu];
                Refused(transferMove.Walk.Prepare(0).Run);
                installedGames = [eu,us];
                reviewProject.Entries.Add(sampleUsa+"328 v_ext/Objects.bin",[0,0]);
                Check(!AssistantMoveReviews(GuestLevelBudget.Read(reviewProject)).Any(),"occupied region stays unavailable");
            }
            finally
            {
                project = live;
                installedGames = known;
                activeInstallation = active;
            }
            Step("open shader fragment");
            OpenText(GuestShaders.Fragment);
            await Pump();
            Check(wnd.TestWork.IsVisible && wnd.ExportWork.IsVisible && wnd.InstallWork.IsVisible,"shader package route");
            wnd.Width=354;
            wnd.Height=506;
            await Photo(wnd,id+"shader-actions");
            wnd.Width=496;
            wnd.Height=745;
            Check(ShaderEditing && HasPipeline(project) && sourcePath == GuestShaders.Fragment &&
                !CodeEditor.IsReadOnly, "editable Cinematic v2 fragment");
            Step("verify shader authoring");
            await SmokeAssistantShaders(output,id);
            Step("review shader actions");
            var prior=CaptureProject();
            var req=AssistantContext();
            Check(!req.Context.Contains("sfShade") && !req.Context.Contains("src/") && !req.Context.Contains("shaderFile"),"no shader source");
            Refused(()=>req.Preview(Ask(req,"[{\"op\":\"shader.pipeline\",\"values\":{\"airRayBlue\":3}}]")));
            Refused(()=>req.Preview(Ask(req,"[{\"op\":\"shader.pipeline\",\"passes\":[\"water\",\"water\"]}]")));
            Refused(()=>req.Preview(Ask(req,"[{\"op\":\"shader.point\",\"row\":[1,4,0,0,0,6,255,255,255,50]}]")));
            Refused(()=>req.Preview(Ask(req,"[{\"op\":\"shader.look\",\"values\":{\"intensity\":0.61}}]")));
            var snapped=await StudioPlanRepair.ValidateAsync(req,Ask(req,"[{\"op\":\"shader.look\",\"values\":{\"intensity\":0.61}}]"),
                _=>throw new InvalidDataException("unneeded retry"),local=>Check(local,"local repair"),CancellationToken.None);
            var expectedLook=req.Preview(Ask(req,"[{\"op\":\"shader.look\",\"values\":{\"intensity\":0.60}}]"));
            Check(SameWorkingCopy(expectedLook.Steps[0].Frame,snapped.Steps[0].Frame) &&
                  SameWorkingCopy(prior,CaptureProject()),"local shader snap pending");
            var edits=req.Preview(Ask(req,"[{\"op\":\"shader.look\",\"values\":{\"intensity\":0.60}},{\"op\":\"shader.point\",\"row\":[214,4,0,0,0,80,255,202,144,50]}]"));
            edits.Apply();
            Check(SameWorkingCopy(edits.Steps[^1].Frame,CaptureProject()),"look and point");
            UndoAssistantChange();
            Check(SameWorkingCopy(prior,CaptureProject()),"shader undo");
            Press(wnd.RunExample);
            await Pump();
            Check(wnd.Steps.Children.Count==2,"shader steps");
            Press((Button)wnd.Steps.Children[1]);
            await Photo(wnd,id+"shader");
            Press(wnd.Apply);
            Check(!SameWorkingCopy(prior,CaptureProject()),"applied shader");
            Press(wnd.Revert);
            Check(SameWorkingCopy(prior,CaptureProject()),"shader restored");
            wnd.AppsTab.IsChecked=true;
            await Pump();
            await Photo(wnd,id+"apps");
            if (language=="nl") await SmokeAssistantBridge(wnd,output,Step);
            Step("review SDK entries and reject untrusted commands");
            Check(StudioKnowledge.Search("sly_camera_get_state",1).Contains("api:guest:sly_camera_get_state") &&
                StudioKnowledge.Read("api:guest:sly_camera_get_state").Contains("camera.read") &&
                StudioKnowledge.Read("node:EnterRadius").Contains("object:Object") &&
                StudioKnowledge.Read("shader:param:waterRain").Contains("waterRain"),"grounded SDK");
            Press(wnd.CollapseChat);
            await Pump();
            Check(wnd.CompactPanel.IsVisible && !wnd.FullPanel.IsVisible,"mini chat");
            Press(wnd.ExpandChat);
            wnd.Destination.SelectedIndex=(int)AiTarget.Studio;
            wnd.DemoTab.IsChecked=true;
            await Pump();
            var control=StudioContext();
            Refused(()=>control.Preview(Ask(control,"[{\"op\":\"studio.open\",\"editor\":\"shell\"}]")));
            Refused(()=>control.Preview(Ask(control,"[{\"op\":\"ui.press\",\"id\":\"not-displayed\"}]")));
            Refused(()=>control.Preview(Ask(control,"[{\"op\":\"studio.open\",\"editor\":\"logic-studio\"},{\"op\":\"logic.connect\",\"from\":\"a\",\"to\":\"b\"}]")));
            Check(control.Walkthrough!=null && control.Preview(control.Walkthrough).Walk!=null,"real action list");
            Press(wnd.RunExample);
            await Pump();
            Check(wnd.Apply.IsEnabled && wnd.Steps.Children.Count==12,"beacon review");
            await Photo(wnd,id+"steps");
            Press(wnd.Apply);
            async Task WaitFor(Func<bool> ready,string label,int seconds=35)
            {
                var since=Stopwatch.StartNew();
                while(!ready() && since.Elapsed.TotalSeconds<seconds) await Task.Delay(50);
                if(!ready()) Step("timeout "+label+" "+wnd.Notice.Text);
                Check(ready(),label);
            }
            await WaitFor(()=>AssistantScope is LogicStudioWindow && wnd.IsVisible,"opened logic editor");
            var logic=(LogicStudioWindow)AssistantScope;
            Press(wnd.MiniPause);
            await Pump();
            Check(wnd.MiniPause.IsVisible && wnd.MiniStop.IsVisible && wnd.ExpandChat.IsVisible &&
                wnd.MiniStop.ActualWidth>=wnd.MiniStop.DesiredSize.Width-1,"compact progress controls");
            await PhotoMini();
            async Task PhotoMini()
            {
                await Pump();
                var view=wnd.CompactPanel;
                view.UpdateLayout();
                var shot=new RenderTargetBitmap((int)Math.Ceiling(view.ActualWidth),(int)Math.Ceiling(view.ActualHeight),
                    96,96,PixelFormats.Pbgra32);
                shot.Render(view);
                var encoder=new PngBitmapEncoder();
                encoder.Frames.Add(BitmapFrame.Create(shot));
                using var file=new FileStream(Path.Combine(output,id+"compact.png"),FileMode.CreateNew);
                encoder.Save(file);
            }
            Press(wnd.MiniPause);
            await WaitFor(()=>wnd.AfterApply.IsVisible,"walk completed");
            Step("walk "+wnd.Notice.Text);
            Check(logic.Document.Objects.Count==1 && logic.Document.Nodes.Count==3 &&
                logic.Document.Wires.Count==2 && logic.Document.Hud!=null &&
                !logic.Document.Problems(language=="nl").Any(),"visible model, graph, score and HUD");
            string logicFile=Path.Combine(output,id+"ai.slyn");
            var expected=logic.Document.Encode();
            logic.SaveTo(logicFile);
            logic.LoadFile(logicFile);
            Check(logic.Document.Encode().SequenceEqual(expected),"logic saved and reopened");
            Press(wnd.ClearReview);
            await Pump();
            var graph=StudioContext();
            using(var ui=JsonDocument.Parse(graph.Context))
            {
                string key=ui.RootElement.GetProperty("ui").GetProperty("controls").EnumerateArray()
                    .First(v=>v.GetProperty("name").GetString()=="TopTab").GetProperty("id").GetString()!;
                var change=graph.Preview(Ask(graph,JsonSerializer.Serialize(new[]{new{op="ui.press",id=key}})));
                change.Walk!.Start();
                var item=change.Walk.Prepare(0);
                Check(item.Focus==logic.TopTab,"scoped control matches editor");
                item.Run();
                await Pump();
                Check(logic.TopTab.IsVisible && logic.Document.Encode().SequenceEqual(expected),"viewport switched without edits");
            }
            if(language=="nl")
            {
                var install=StudioContext();
                var route=install.Preview(Ask(install,"[{\"op\":\"logic.run\",\"command\":\"install\"}]"));
                route.Walk!.Start();
                route.Walk.Prepare(0).Run();
                GuestLibraryWindow? Review()=>Application.Current.Windows.OfType<GuestLibraryWindow>()
                    .SingleOrDefault(w=>w.Owner==logic && w.IsVisible);
                await WaitFor(()=>Review() is { Install.IsVisible:true,Install.IsEnabled:true },"package review",100);
                var library=Review()!;
                Check(library.Rights.Text.Contains("ui.draw") && library.Installed.Items.Count==0,"no implicit install");
                library.Close();
                await WaitFor(()=>logic.HostPanel.IsEnabled,"library closed");
            }
            SmokeAssistantVehicles(logic,output,id,Step);
            logic.Close();
            await WaitFor(()=>AssistantScope==this && wnd.IsVisible,"return to editor");
            Check(SameWorkingCopy(prior,CaptureProject()),"shader unchanged after another editor");
            var sample=RigWorkshopSample.Build();
            var rigEditor=new RigWorkshop(sample,"Pose",false,language=="en",CreateSurfaceBrush) {
                Owner=this,ShowInTaskbar=false,Width=1100,Height=690 };
            rigEditor.Show();
            await Pump();
            var pose=JsonSerializer.Deserialize<JsonElement[]>("""
                [{"op":"rig.select","joint":2,"track":"rotation"},
                 {"op":"rig.key","joint":2,"track":"rotation","time":0.5,"x":0,"y":0,"z":24,"interpolation":"linear"},
                 {"op":"rig.seek","time":0.25}]
                """)!;
            var first=rigEditor.Data.ToArray();
            StudioRigTools.Validate(rigEditor,pose);
            Check(first.SequenceEqual(rigEditor.Data),"rig validation is read only");
            foreach(var action in pose) StudioRigTools.Prepare(rigEditor,action)();
            Check(Math.Abs(RigWorkshopDocument.Degrees(rigEditor.Timeline.Tracks[1]!.At(.25)).Z-12)<.01,"rig interpolation");
            Press(rigEditor.Undo);
            Check(first.SequenceEqual(rigEditor.Data),"rig undo");
            rigEditor.Close();
            Step("close assistant");
            wnd.Close();
            await Pump();
            Check(assistant==null,"close");
            modified=false;
        }
        SmokeAiHud(output);
        phase = "finish";
        Check(ProjectArchive.FileHash(source)==hash,"no change to sample");
        File.WriteAllLines(Path.Combine(output,"assistant-ok.txt"),checks);
    }

    private sealed class DenyAssistantInternet : System.Net.Http.HttpMessageHandler
    {
        protected override Task<System.Net.Http.HttpResponseMessage> SendAsync(
            System.Net.Http.HttpRequestMessage request,CancellationToken token) => throw new InvalidOperationException("Network disabled.");
    }

    private async Task SmokeAssistantBridge(StudioAssistant wnd,string output,Action<string> step,bool assets=false)
    {
        if (!IsSmokeTest() || project == null) throw new InvalidOperationException();
        static void Press(Button b) => b.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        step("bridge setup");
        Press(wnd.Bridge);
        wnd.Format.SelectedIndex = 2;
        using var cfg=JsonDocument.Parse(wnd.Config.Text);
        var server=cfg.RootElement.GetProperty("mcpServers").EnumerateObject().Single().Value;
        var start=new ProcessStartInfo(Environment.ProcessPath!) { UseShellExecute=false,CreateNoWindow=true,
            RedirectStandardInput=true,RedirectStandardOutput=true,StandardInputEncoding=new UTF8Encoding(false),
            StandardOutputEncoding=new UTF8Encoding(false),WorkingDirectory=output };
        start.ArgumentList.Add("--studio-mcp");
        start.ArgumentList.Add(server.GetProperty("args")[1].GetString()!);
        using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(60));
        using var child=Process.Start(start) ?? throw new InvalidOperationException();
        try
        {
            void Send(object message) {child.StandardInput.WriteLine(JsonSerializer.Serialize(message));child.StandardInput.Flush();}
            async Task<JsonElement> Receive(int id)
            {
                step("bridge wait for reply " + id);
                string response=await child.StandardOutput.ReadLineAsync(timeout.Token) ?? throw new EndOfStreamException();
                var doc=JsonSerializer.Deserialize<JsonElement>(response);
                if(doc.GetProperty("id").GetInt32()!=id || !doc.TryGetProperty("result",out var result))
                    throw new InvalidDataException("MCP reply "+id);
                return result;
            }
            Task<JsonElement> Call(int id,string tool,object input, bool error=false)
            {
                Send(new{jsonrpc="2.0",id,method="tools/call",@params=new{name=tool,arguments=input}});
                return Answer(id,error);
            }
            async Task<JsonElement> Answer(int id,bool error)
            {
                var response=await Receive(id);
                bool actual=response.TryGetProperty("isError",out var flag) && flag.GetBoolean();
                if (actual!=error) throw new InvalidDataException("MCP interaction "+id);
                return actual ? default :
                    JsonSerializer.Deserialize<JsonElement>(response.GetProperty("content")[0].GetProperty("text").GetString()!);
            }
            async Task Approval(bool consent)
            {
                step(consent ? "bridge wait for consent" : "bridge wait for refusal");
                while(!wnd.JoinNotice.IsVisible) await Task.Delay(28,timeout.Token);
                Press(consent ? wnd.AllowClient : wnd.RejectClient);
                while(wnd.JoinNotice.IsVisible) await Task.Delay(28,timeout.Token);
            }
            Send(new{jsonrpc="2.0",id=0,method="initialize",@params=new{protocolVersion="2025-11-25",
                capabilities=new{},clientInfo=new{name="Offline Fixture",version="1.0"}}});
            await Receive(0);
            Send(new{jsonrpc="2.0",method="notifications/initialized"});
            var denied=Call(1,"get_context",new{},true);
            await Approval(false);
            await denied;
            var granted=Call(2,"get_context",new{});
            await Approval(true);
            var context=(await granted).GetProperty("context");
            if(assets)
            {
                var before=CaptureProject();
                var first=await Call(10,"search_assets",new {query="",limit=1});
                var second=await Call(11,"search_assets",new {query="",offset=first.GetProperty("next").GetInt32(),limit=1});
                var model=first.GetProperty("items")[0];
                var item=second.GetProperty("items")[0];
                string? asset=model.GetProperty("id").GetString();
                if(model.GetProperty("source").GetString()!="project" || item.GetProperty("source").GetString()!="scene" ||
                    item.GetProperty("asset").GetString()!=asset || asset==item.GetProperty("id").GetString())
                    throw new InvalidDataException("MCP asset pagination");
                var check=await Call(12,"validate_plan",new {plan=new {revision=context.GetProperty("revision").GetString(),
                    summary="Asset check",actions=new[]{new {op="scene.place",asset,x=10}}}});
                if(!check.GetProperty("valid").GetBoolean() || check.GetProperty("applied").GetBoolean() ||
                    !SameWorkingCopy(before,CaptureProject())) throw new InvalidDataException("MCP asset reference");
                Press(wnd.Bridge);
                child.StandardInput.Close();
                await child.WaitForExitAsync(timeout.Token);
                if(child.ExitCode!=0) throw new InvalidDataException("MCP asset bridge exit");
                step("external MCP asset pages and dry run");
                return;
            }
            await Call(19,"search_assets",new {query=""},true);
            var refs=await Call(20,"search_sdk",new {query="sly_camera_get_state",limit=1});
            if(!refs.GetProperty("sources").GetString()!.Contains("api:guest:sly_camera_get_state"))
                throw new InvalidDataException("MCP search");
            var help=await Call(21,"read_sdk",new {id="node:EnterRadius"});
            if(!help.GetProperty("page").GetString()!.Contains("object:Object"))
                throw new InvalidDataException("MCP read");
            var snapshot=CaptureProject();
            var proposal=new {revision=context.GetProperty("revision").GetString(),summary="Offline",
                actions=new[]{new {op="shader.look",values=new{intensity=0.40}}}};
            var invalid=await Call(22,"validate_plan",new {plan=new {revision=proposal.revision,summary="Invalid",
                actions=new[]{new {op="shader.look",values=new{intensity=0.61}}}}});
            var valid=await Call(23,"validate_plan",new{plan=proposal});
            if(invalid.GetProperty("valid").GetBoolean() || !invalid.GetProperty("hint").GetString()!.Contains("0.05") ||
                !valid.GetProperty("valid").GetBoolean() || valid.GetProperty("applied").GetBoolean() ||
                wnd.Apply.IsVisible || !SameWorkingCopy(snapshot,CaptureProject())) throw new InvalidDataException("MCP validation");
            var review=await Call(3,"plan_changes",new{plan=proposal});
            var proposalId=review.GetProperty("id").GetString();
            if (review.GetProperty("status").GetString()!="pending" || !wnd.Apply.IsVisible ||
                !SameWorkingCopy(snapshot,CaptureProject())) throw new InvalidDataException("MCP premature application");
            Press(wnd.Apply);
            var status=await Call(4,"proposal_status",new{id=proposalId});
            if (status.GetProperty("status").GetString()!="applied" ||
                SameWorkingCopy(snapshot,CaptureProject())) throw new InvalidDataException("MCP review");
            Press(wnd.Revert);
            status=await Call(5,"proposal_status",new{id=proposalId});
            if(status.GetProperty("status").GetString()!="undone" ||
               !SameWorkingCopy(snapshot,CaptureProject())) throw new InvalidDataException("MCP undo");
            Press(wnd.Bridge);
            await Call(6,"get_context",new{},true);
            step("bridge wait for exit");
            child.StandardInput.Close();
            await child.WaitForExitAsync(timeout.Token);
            if(child.ExitCode!=0) throw new InvalidDataException("MCP bridge exit");
            File.WriteAllText(Path.Combine(output,"mcp-live-ui.txt"),"denied → accepted → context → pending → applied → undone → revoked\n");
        }
        finally
        {
            if (!child.HasExited) { child.StandardInput.Close(); await child.WaitForExitAsync().WaitAsync(TimeSpan.FromSeconds(15)); }
        }
    }
}
