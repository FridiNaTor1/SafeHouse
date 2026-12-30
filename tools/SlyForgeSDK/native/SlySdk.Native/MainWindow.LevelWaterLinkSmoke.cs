using System.Diagnostics;
using System.IO;
using System.Text.Json.Nodes;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;
using EnvironmentStore = SlySdk.Native.SafeHouseNativeWorldProject;

namespace SlySdk.Native;

internal sealed partial class LevelAtmosphereWindow
{
    internal byte[]? CheckWaterSelection(string output,string mode,JsonObject detected)
    {
        static void Check(bool success,string error) { if (!success) throw new InvalidDataException(error); }
        ComboBox Source() => Options.Children.OfType<ComboBox>().Single(x=>Equals(x.Tag,"water-source"));
        Slider Value(string key) => Options.Children.OfType<Grid>().SelectMany(g=>g.Children.OfType<Slider>()).Single(s=>Equals(s.Tag,key));
        void Click(Button button) => button.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        void Capture()
        {
            UpdateLayout();
            var view=(FrameworkElement)VisualTreeHelper.GetChild(this,0);
            var bmp=new RenderTargetBitmap((int)Math.Ceiling(view.ActualWidth),(int)Math.Ceiling(view.ActualHeight),
                96,96,PixelFormats.Pbgra32);
            bmp.Render(view);
            var encoder=new PngBitmapEncoder();
            encoder.Frames.Add(BitmapFrame.Create(bmp));
            using var f=File.Create(Path.Combine(output,"water-"+mode+".png"));
            encoder.Save(f);
        }
        Check(LevelAtmosphere.Same(Snapshot(),initial),"Opening changed a saved profile.");
        if (mode is "cancel" or "link")
        {
            Check(initial==null && Source().SelectedIndex==0,"First use did not prefer detected water.");
            if (mode=="cancel") { Close(); return null; }
            var water=Options.Children.OfType<CheckBox>().Single(b=>Equals(b.Tag,"water"));
            water.IsChecked=true;
            water.RaiseEvent(new RoutedEventArgs(CheckBox.ClickEvent));
            foreach (var key in PlacementKeys)
                Check(JsonNode.DeepEquals(draft[key],detected[key]),"Water geometry changed: "+key);
            Value("waterOpacity").Value=.73;
            Value("waterColor.0").Value=.06;
            Value("waterColor.1").Value=.72;
            Value("waterColor.2").Value=.27;
            Check(!draft.ContainsKey("fog") && !draft.ContainsKey("sky"),"Detection changed unrelated settings.");
        }
        else if (mode=="manual")
        {
            Check(Source().SelectedIndex==0,"The editor lost the linked surface.");
            Source().SelectedIndex=1;
            Value("waterCenter.2").Value=20;
            Value("waterHalfSize.0").Value=24000;
            Value("waterHalfSize.1").Value=24000;
            Source().SelectedIndex=0;
            Check(JsonNode.DeepEquals(draft["waterAreas"],detected["waterAreas"]),"Link lost a separate basin.");
            Source().SelectedIndex=1;
            Check(Value("waterCenter.2").Value==20 && Value("waterOpacity").Value==.73 && !IsLinked(draft),
                "A manual placement or material was not retained.");
        }
        else if (mode=="keep")
        {
            Check(Source().SelectedIndex==1 && Value("waterCenter.2").Value==20,"Reopening replaced a manual placement.");
            SelectPage(1);
            Value("contrast").Value=1.15;
        }
        else if (mode=="reset") Click(ResetProfile);
        Capture();
        var result=Snapshot();
        Click(ApplyProfile);
        return result;
    }
}

public partial class MainWindow
{
    private async Task SmokeWaterLink(string output,string manifest)
    {
        var proof=new List<string>();
        static void Check(bool ok,string error) { if (!ok) throw new InvalidDataException(error); }
        var game=SafeHouseInstallations.Parse(manifest);
        var world=game.Worlds.Single(v=>v.Record==4 && v.Code=="v_canal");
        installedGames=[game];
        UseInstallation(game);
        Run(game.Region=="USA"?"language-en":"language-nl");
        StartProject("Water link","Studio QA",false,false);
        Run("worlds");
        Width=1152; Height=776;
        OpenWorldSelection(world,"waterpick:30387;wait:8;top;wait:8");
        var session=nativeWorldSession ?? throw new InvalidOperationException("The private editor did not start.");
        try
        {
            await WaitForNativeWorld(session,()=>session.Ready && session.Above && session.Scene.Selection is { Primary:>0 } selected && selected.Ids.Contains(selected.Primary),
                TimeSpan.FromSeconds(110));
            Check(await EnvironmentLinkReady(session),"Missing environment bridge v1.");
            var primary=session.Scene.Selection!.Primary;
            var epoch=session.Scene.Snapshot!.Epoch;
            var revision=session.Scene.Selection.Details?.Revision;
            var bounds=await DetectWater(session) ?? throw new InvalidDataException("No canal water detected.");
            File.WriteAllText(Path.Combine(output,"bounds.json"),bounds.ToJsonString());
            var disk=EnvironmentStore.AtmospherePath(session.ProjectDirectory,world);
            Check(!session.Dirty && !File.Exists(disk),"Detection created edits.");
            void SameScene()
            {
                Check(session==nativeWorldSession && session.Ready && session.Above && !session.Dirty &&
                    session.Scene.Selection?.Primary==primary && session.Scene.Snapshot?.Epoch==epoch &&
                    session.Scene.Selection?.Details?.Revision==revision &&
                    PlayableEditor==session,"Reload disturbed the selected object, editor, revision, or play target.");
            }
            SameScene();
            async Task Exercise(string mode)
            {
                byte[]? expected=null;
                Exception? failure=null;
                bool shown=false;
                async void Opened(LevelAtmosphereWindow w)
                {
                    if (shown) return;
                    shown=true;
                    try
                    {
                        expected=w.CheckWaterSelection(output,mode,bounds);
                        var wait=Stopwatch.StartNew();
                        while (w.IsVisible && !w.IsEnabled && wait.ElapsedMilliseconds<18000) await Task.Delay(30);
                        if (w.IsVisible) throw new InvalidDataException(w.Warning.Text);
                    }
                    catch (Exception issue) { failure=issue; if (w.IsVisible) w.Close(); }
                }
                var clock=Stopwatch.StartNew();
                await OpenEnvironment(this,game,world,session,Opened);
                if (failure!=null) throw failure;
                Check(shown,"No environment dialog.");
                await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
                SyncNativeAtmosphere();
                SameScene();
                Check(LevelAtmosphere.Same(expected,EnvironmentStore.LoadAtmosphere(project,game,world)) &&
                    LevelAtmosphere.Same(expected,EnvironmentStore.ReadEditorAtmosphere(game,world,session.ProjectDirectory)),
                    "The rendered and saved environments differ.");
                if (expected!=null) File.WriteAllBytes(Path.Combine(output,mode+".json"),expected);
                proof.Add("PASS "+mode+" · "+clock.ElapsedMilliseconds+" ms including dialog capture");
            }
            await Exercise("cancel");
            await Exercise("link");
            var good=File.ReadAllBytes(disk);
            var candidate=JsonNode.Parse(good)!.AsObject();
            candidate["waterOpacity"]=.2;
            var fault=System.Text.Json.JsonSerializer.SerializeToUtf8Bytes(candidate);
            bool rejected=false;
            try
            {
                await ReloadEnvironment(session,good,fault,()=>{},()=>
                {
                    SyncNativeAtmosphere();
                    Check(LevelAtmosphere.Same(good,EnvironmentStore.LoadAtmosphere(project,game,world)),
                        "Polling published an unconfirmed profile.");
                    throw new InvalidOperationException("rollback test");
                });
            }
            catch (InvalidOperationException failure) when (failure.Message=="rollback test") { rejected=true; }
            Check(rejected && LevelAtmosphere.Same(good,File.ReadAllBytes(disk)),"Rollback failed.");
            proof.Add("PASS rollback after simulated publication failure");
            File.WriteAllText(session.Link("atmosphere-loaded.txt"),"error");
            await Exercise("manual");
            await Exercise("keep");
            await Exercise("reset");
            Check(!File.Exists(disk) && !EnvironmentStore.HasAtmosphere(project,game,world),"Reset retained a profile.");
            proof.Add("PASS "+game.Region+" · same scene, selection, camera mode, revision and play target");
            File.WriteAllLines(Path.Combine(output,"water-link.txt"),proof);
        }
        finally
        {
            modified=false;
            if (nativeWorldSession==session) StopNativeWorld();
            await nativeWorldTask;
        }
    }
}
