using System.IO;
using System.IO.Compression;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;
using AtmosphereStore = SlySdk.Native.SafeHouseNativeWorldProject;
using Game = SlySdk.Native.SafeHouseInstallations.Installation;
using World = SlySdk.Native.SafeHouseInstallations.World;

namespace SlySdk.Native;

internal sealed partial class LevelAtmosphereWindow
{
    internal static async Task CheckGamePhoto(Window owner,string output,bool nl,Game game,
        World target,byte[] profile,byte[]? map)
    {
        bool custom=map!=null;
        var w=new LevelAtmosphereWindow(owner,custom?"Islands · 173":target.Code+" · "+game.Region,nl,target,
            profile,custom,custom,nl?"Alleen dit level. Bewaar je project na toepassen.":
            "Only this level. Save the project after applying.",previewGame:game,map:map)
        {
            ShowActivated=false,WindowStartupLocation=WindowStartupLocation.Manual,Left=-12000,Top=-12000
        };
        var stem=Path.Combine(output,(nl?"nl":"en")+(custom?"-level":"-canal"));
        void CheckFrame(bool neutral)
        {
            if (w.LevelPhoto.Source is not BitmapSource {PixelWidth:1200,PixelHeight:720} frame ||
                frame != (neutral?w.neutralFrame:w.currentFrame) || !w.OpenPhoto.IsEnabled ||
                w.PreviewProgress.Visibility!=Visibility.Collapsed || w.PreviewExplanation.ToolTip!=null)
                throw new Exception($"Missing game preview {target.Code}. {w.PreviewExplanation.ToolTip}");
        }
        void Photo(BitmapSource bmp,string name)
        {
            var encoder=new PngBitmapEncoder();
            encoder.Frames.Add(BitmapFrame.Create(bmp));
            using var f=File.Create(stem+"-"+name+".png");
            encoder.Save(f);
        }
        void Document(string name)
        {
            w.UpdateLayout();
            var visual=(FrameworkElement)VisualTreeHelper.GetChild(w,0);
            foreach (var b in w.PreviewControls.Children.OfType<FrameworkElement>().Append(w.PlayProfile))
                if (b.ActualWidth<8 || b.TranslatePoint(new Point(b.ActualWidth,0),visual).X>visual.ActualWidth+1)
                    throw new Exception("Clipped capture or play action.");
            var bmp=new RenderTargetBitmap((int)Math.Ceiling(visual.ActualWidth),(int)Math.Ceiling(visual.ActualHeight),
                96,96,PixelFormats.Pbgra32);
            bmp.Render(visual);
            Photo(bmp,name);
        }
        try
        {
            w.Show();
            await w.Dispatcher.InvokeAsync(()=>{},DispatcherPriority.ApplicationIdle);
            await w.pendingPhoto;
            CheckFrame(false);
            Photo(w.currentFrame!,"graded");
            foreach (string tab in new[]{"water","lighting","sky","fog"})
            {
                w.SelectPage(Array.IndexOf(new[]{"water","lighting","sky","fog"},tab));
                CheckFrame(false);
                Document(tab);
            }
            w.ComparePhoto.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            await w.pendingPhoto;
            CheckFrame(true);
            Photo(w.neutralFrame!,"original");
            w.ComparePhoto.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            CheckFrame(false);
            if (!LevelAtmosphere.Same(profile,w.Snapshot()) ||
                File.ReadAllBytes(stem+"-graded.png").SequenceEqual(File.ReadAllBytes(stem+"-original.png")))
                throw new Exception("Preview did not show a real environment change.");
            w.SelectPage(1);
            var slider=w.Options.Children.OfType<Grid>().SelectMany(g=>g.Children.OfType<Slider>())
                .Single(s=>Equals(s.Tag,"exposure"));
            slider.Value=.56;
            var superseded=w.pendingPhoto;
            slider.Value=-.3;
            await Task.WhenAll(superseded,w.pendingPhoto);
            CheckFrame(false);
            if (!LevelAtmosphere.Same(w.Snapshot(),w.displayedProfile))
                throw new Exception("Stale settings after adjusting exposure.");
            w.Width=666; w.Height=486; w.FontSize=16;
            await w.Dispatcher.InvokeAsync(()=>{},DispatcherPriority.ApplicationIdle);
            Document("compact");
            w.QueuePreview(immediate:true,refresh:true);
        }
        finally { w.Close(); await w.pendingPhoto; }
    }

    internal static byte[] CheckControls(Window owner,string output,bool nl,bool generated)
    {
        string lang=nl?"nl":"en";
        var world=generated?LevelAtmosphere.World:new World(4,"v_canal");
        var w=new LevelAtmosphereWindow(owner,generated?"Islands · 173":"v_canal · USA",nl,world,null,generated,true,
            nl?"Alleen dit level. Bewaar je project na toepassen.":"Only this level. Save the project after applying.");
        w.ShowActivated=false;
        w.WindowStartupLocation=WindowStartupLocation.Manual;
        w.Left=w.Top=-12000;
        w.Width=generated?884:666;
        w.Height=generated?662:486;
        if (!generated) w.FontSize=16;
        try
        {
            w.Show();
            if (w.Snapshot()!=null) throw new Exception("Opening created an implicit environment.");
            void Set(string key,double value)
            {
                var item=w.Options.Children.OfType<Grid>().SelectMany(g=>g.Children.OfType<Slider>()).Single(s=>Equals(s.Tag,key));
                if (!item.IsEnabled) throw new Exception("Unexpected disabled slider "+key);
                item.Value=value;
            }
            void Switch(string name,bool value)
            {
                var item=w.Options.Children.OfType<CheckBox>().Single(b=>Equals(b.Tag,name));
                item.IsChecked=value;
                item.RaiseEvent(new RoutedEventArgs(CheckBox.ClickEvent));
            }
            void Capture(string name)
            {
                w.Dispatcher.Invoke(()=>{},DispatcherPriority.ApplicationIdle);
                w.UpdateLayout();
                foreach (var slider in w.Options.Children.OfType<Grid>().SelectMany(g=>g.Children.OfType<Slider>()))
                    if (slider.Template.FindName("PART_Track",slider) is not Track track || track.Thumb.ActualWidth<8 ||
                        Math.Abs(track.Value-slider.Value)>.00001 || track.ActualWidth<55)
                        throw new Exception("Unusable slider "+slider.Tag);
                var visual=(FrameworkElement)VisualTreeHelper.GetChild(w,0);
                var bmp=new RenderTargetBitmap((int)Math.Ceiling(visual.ActualWidth),(int)Math.Ceiling(visual.ActualHeight),
                    96,96,PixelFormats.Pbgra32);
                bmp.Render(visual);
                var encoder=new PngBitmapEncoder();
                encoder.Frames.Add(BitmapFrame.Create(bmp));
                using var f=File.Create(Path.Combine(output,$"{lang}-{(generated?"custom":"original")}-{name}.png"));
                encoder.Save(f);
                if (w.PlayProfile.ActualWidth<=1 || w.PlayProfile.TranslatePoint(new Point(w.PlayProfile.ActualWidth,0),visual).X>visual.ActualWidth+1)
                    throw new Exception("F5 action clipped.");
            }
            Switch("water",true);
            Set("waterColor.0",.06); Set("waterColor.1",.72); Set("waterColor.2",.27);
            Set("waveHeight",18); Set("waterOpacity",1); Set("waterReflection",.1);
            if (generated) Set("waterCenter.2",-70);
            else
            {
                // In v_canal the native ripple layer obscures a free plane at 0 cm.
                // Only this test raises and extends the plane. No UI defaults change.
                Set("waterCenter.2",20);
                Set("waterHalfSize.0",24000); Set("waterHalfSize.1",24000);
            }
            Capture("water");
            w.SelectPage(1);
            var input=w.Options.Children.OfType<Grid>().First().Children.OfType<TextBox>().Single();
            input.Text="2";
            if (w.PlayProfile.IsEnabled || w.ApplyProfile.IsEnabled || w.Tabs.IsEnabled)
                throw new Exception("Invalid exposure could be applied.");
            input.Text=nl?"0,35":"0.35";
            if (!w.PlayProfile.IsEnabled || !w.ApplyProfile.IsEnabled || !w.Tabs.IsEnabled ||
                LevelAtmosphere.Number(w.draft,"exposure",0)!=.35) throw new Exception("Typed exposure did not apply.");
            Set("contrast",1.14); Set("warmth",.42); Set("saturation",.94);
            Switch("moon",true);
            Set("moonLight",1.55); Set("moonSize",9); Set("moonYaw",45); Set("moonElevation",24);
            Set("moonColor.0",1); Set("moonColor.1",.65); Set("moonColor.2",.35);
            Capture("lighting");
            w.SelectPage(2); Switch("sky",true); Switch("clouds",false);
            Set("horizon.0",.78); Set("horizon.1",.20); Set("horizon.2",.09);
            Set("zenith.0",.05); Set("zenith.1",.01); Set("zenith.2",.16);
            Capture("sky");
            w.SelectPage(3); Capture("fog");
            var result=w.Snapshot() ?? throw new Exception("Changes were not captured.");
            Switch("fog",true);
            Set("fogNear",17000);
            if (w.PlayProfile.IsEnabled || w.ApplyProfile.IsEnabled) throw new Exception("Inverted fog distances were accepted.");
            w.ResetProfile.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            if (w.Snapshot()!=null) throw new Exception("Reset did not remove the profile.");
            return result;
        }
        finally { w.Close(); }
    }
}

internal sealed partial class LevelDesignWindow
{
    internal static void VerifyEnvironmentEdits(Window owner,byte[] map,byte[] profile,string output)
    {
        byte[]? outcome=null;
        var editor=new LevelDesignWindow(owner,"Islands",true,map,null,(m,p)=>outcome=p);
        editor.ShowActivated=false;
        editor.WindowStartupLocation=WindowStartupLocation.Manual;
        editor.Left=editor.Top=-12000;
        editor.Width=786; editor.Height=536;
        editor.Show();
        void Capture(string name,Panel panel)
        {
            editor.Dispatcher.Invoke(()=>{},DispatcherPriority.ApplicationIdle);
            editor.UpdateLayout();
            var button=panel.Children.OfType<Button>().Single(b=>Equals(b.Content,"Water en licht…"));
            if (!button.IsVisible || !button.IsEnabled || button.ActualWidth<50 ||
                button.TranslatePoint(new Point(button.ActualWidth,button.ActualHeight),panel).X>panel.ActualWidth+1)
                throw new Exception("Level editor environment action missing or clipped.");
            var visual=(FrameworkElement)VisualTreeHelper.GetChild(editor,0);
            var bmp=new RenderTargetBitmap((int)Math.Ceiling(visual.ActualWidth),(int)Math.Ceiling(visual.ActualHeight),96,96,PixelFormats.Pbgra32);
            bmp.Render(visual);
            var encoder=new PngBitmapEncoder();
            encoder.Frames.Add(BitmapFrame.Create(bmp));
            using var f=File.Create(Path.Combine(output,name+".png"));
            encoder.Save(f);
        }
        editor.ApplyEnvironment(profile);
        editor.History(editor.undo,editor.redo);
        if (editor.Changed || editor.environment!=null) throw new Exception("Undo lost the initial map.");
        editor.History(editor.redo,editor.undo);
        if (!editor.Commit(true) || !LevelAtmosphere.Same(profile,outcome)) throw new Exception("Redo/save lost water and lighting.");
        Capture("map-profile",editor.EditTools);
        editor.Toggle3D();
        Capture("3d-profile",editor.ViewTools);
        if (!LevelAtmosphere.Same(editor.renderedEnvironment,profile)) throw new Exception("3D view used a stale profile.");
        editor.Toggle3D();
        editor.Close();
    }
}

public partial class MainWindow
{
    private static async Task SmokeSharedEnvironment(string output)
    {
        static void Check(bool ok,string message) { if (!ok) throw new InvalidDataException(message); }
        // Metadata only. Record 1 (sampler_menu) has no extracted world path.
        var codes = ("i_trainer v_ext v_canal v_apt v_gauntlet v_interpol o_ext o_quarry o_arena o_cave_a " +
            "o_cave_b o_bar o_cave_murray h_ext h_hotel h_hangar_a h_hangar_b h_hangar_c h_sewer h_dogfight " +
            "h_hack c_ext c_intro c_flashback c_forest c_apt c_hall_a c_hall_b c_tilt_hall p_ext p_at_sea " +
            "p_dive p_island_map m_ext m_underwater m_vault m_gauntlet m_boss").Split(' ');
        var worlds = codes.Select((code,i) => new World(i+2,code)).Prepend(new World(0,"dvd_menu")).ToArray();
        var pal = new Game("","","Europe",null,worlds);
        var usa = pal with { Region="USA" };
        var changed = usa with { Worlds=worlds.Select(w => w.Record==4 ? w with { Code="other" } : w).ToArray() };
        var data = Encoding.UTF8.GetBytes("""{"version":1,"world":4,"sky":true,"exposure":0.2,"fog":true,"water":true,"waterOid":0,"waterGroup":-1,"waterCenter":[1,2,3],"waterHalfSize":[500,250]}""");
        var canal = worlds.Single(w => w.Record==4);
        var street = worlds.Single(w => w.Record==3);
        foreach (var owner in new[] {pal,usa})
        {
            var project = ProjectArchive.Create("Common sky","Studio QA","Atmosphere only");
            var peer = owner==pal ? usa : pal;
            AtmosphereStore.CaptureAtmosphere(project,owner,canal,data);
            AtmosphereStore.CaptureAtmosphere(project,owner,street,Encoding.UTF8.GetBytes("""{"version":1,"world":3,"moon":true}"""));
            bool Share(Game game,ProjectArchive p) => AtmosphereStore.CanShareAtmosphere(game,p.Manifest,p.Entries);
            Check(Share(owner,project) && !Share(changed,project) &&
                !Share(owner with { Worlds=worlds.SkipLast(1).ToArray() },project) &&
                !AtmosphereStore.CanShareAtmosphere(owner,project.Manifest,project.Entries,[pal,changed]),
                "Unverified world table accepted or known world table rejected.");
            var file=Path.Combine(output,"common-"+owner.Region+".sly3mod");
            await SafeHouseWorldMods.Build(owner,[],project.Manifest,new Dictionary<string,byte[]>(),file,assetEntries:project.Entries);
            Check(project.Entries.Count==2 && !AtmosphereStore.HasAtmosphere(project,peer) &&
                project.Regions.SequenceEqual(["Europe","USA"]),"An export changed the source project.");
            using (var zip=ZipFile.OpenRead(file))
            {
                Check(zip.Entries.Count==3 && zip.GetEntry("files/levels/3/atmosphere.json")!=null &&
                    zip.GetEntry("files/levels/4/atmosphere.json")!=null,"Unexpected package contents.");
                Check(zip.Entries.All(entry=>entry.LastWriteTime.DateTime==new DateTime(1980,1,1)),
                    "A world package contains a machine-dependent export time.");
                using var header=zip.GetEntry("mod.json")!.Open();
                var doc=JsonNode.Parse(header)!.AsObject();
                Check(doc["format_version"]!.GetValue<int>()==1 && doc["worlds"] is JsonArray { Count:0 } &&
                    !doc.ContainsKey("runtime") && !doc.ContainsKey("files_format"),"Expected a classic environment.");
            }
            var restored=ProjectDisk.Open(file).Archive;
            Check(restored.Regions.SequenceEqual(["Europe","USA"]) && Share(peer,restored) &&
                new[]{pal,usa}.All(game => AtmosphereStore.LoadAtmosphere(restored,game,canal)!.SequenceEqual(data)),
                "Common environment failed to reopen.");
            AtmosphereStore.RemoveAtmosphere(restored,peer,street);
            Check(!Share(owner,restored) && !Share(peer,restored),"Partial profile sets were merged.");
            var other=project.Snapshot();
            AtmosphereStore.CaptureAtmosphere(other,peer,canal,Encoding.UTF8.GetBytes("""{"version":1,"world":4,"sky":false}"""));
            Check(!Share(owner,other),"An explicit profile was overwritten.");
            var restricted=project.Snapshot();
            restricted.Manifest["regions"]=new JsonArray(owner.Region);
            Check(!Share(owner,restricted),"An explicit edition was widened.");
            var menu=project.Snapshot();
            AtmosphereStore.CaptureAtmosphere(menu,owner,worlds[0],Encoding.UTF8.GetBytes("""{"version":1,"world":0,"sky":true}"""));
            Check(!Share(owner,menu),"A menu was treated as a shared level.");
            var mixed=project.Snapshot();
            mixed.Entries[$"editor/native-worlds/{peer.Region}/004/mod.json"]=Encoding.UTF8.GetBytes("{}");
            Check(!Share(owner,mixed),"A native object snapshot was treated as common.");
            var single=Path.Combine(output,"bound-"+owner.Region+".sly3mod");
            foreach (var placement in new[] { """{"waterOid":45}""", """{"waterGroup":0}""",
                """{"waterAreas":[1,2,3,200,300]}""" })
            {
                var bound=project.Snapshot();
                var profile=JsonNode.Parse(placement)!.AsObject();
                profile["version"]=1;
                profile["world"]=4;
                profile["water"]=true;
                AtmosphereStore.CaptureAtmosphere(bound,owner,canal,JsonSerializer.SerializeToUtf8Bytes(profile));
                Check(!Share(owner,bound),"An edition-specific water placement was shared.");
                await SafeHouseWorldMods.Build(owner,[],bound.Manifest,new Dictionary<string,byte[]>(),single,assetEntries:bound.Entries);
                Check(ProjectDisk.Open(single).Archive.Regions.SequenceEqual([owner.Region]),"Water placement lost its region.");
            }
            // A changed region label alone cannot turn a native placement into a shared profile.
            var forged=Path.Combine(output,"invalid-"+owner.Region+".sly3mod");
            File.Copy(single,forged);
            using (var zip=ZipFile.Open(forged,ZipArchiveMode.Update))
            {
                var old=zip.GetEntry("mod.json")!;
                JsonObject header;
                using (var input=old.Open()) header=JsonNode.Parse(input)!.AsObject();
                old.Delete();
                header["regions"]=new JsonArray("Europe","USA");
                using var target=zip.CreateEntry("mod.json").Open();
                JsonSerializer.Serialize(target,header);
            }
            bool rejected=false;
            try { ProjectArchive.Load(forged); }
            catch (InvalidDataException) { rejected=true; }
            Check(rejected,"A relabelled water placement reopened as universal.");
            File.Delete(forged);
        }
        Check(File.ReadAllBytes(Path.Combine(output,"common-Europe.sly3mod")).SequenceEqual(
            File.ReadAllBytes(Path.Combine(output,"common-USA.sly3mod"))),
            "The same world environment produced different bytes for PAL and USA.");
    }

    private async Task SmokeWaterLight(string output,string[] parameters)
    {
        if (Directory.EnumerateFileSystemEntries(output).Any()) throw new IOException("New output directory required.");
        if (parameters is ["live",var manifest])
        {
            await SmokeWaterLink(output,manifest);
            return;
        }
        var proof=new List<string>();
        static void Check(bool success,string error) { if (!success) throw new InvalidDataException(error); }
        var a=LevelAtmosphereWindow.CheckControls(this,output,true,true);
        var b=LevelAtmosphereWindow.CheckControls(this,output,false,true);
        Check(a.SequenceEqual(b),"Localisation changed the profile.");
        var c=LevelAtmosphereWindow.CheckControls(this,output,true,false);
        var d=LevelAtmosphereWindow.CheckControls(this,output,false,false);
        Check(c.SequenceEqual(d),"Classic profile changed with language.");
        var map=LevelDesignGenerator.Create(LevelLayout.Islands,173,3,12).Encode();
        LevelDesignWindow.VerifyEnvironmentEdits(this,map,a,output);
        var level=ProjectArchive.Create("Islands 173","Studio QA","Water and lighting");
        level.Manifest["category"]="world";
        level.Manifest["regions"]=new JsonArray("Europe","USA");
        level.Entries[LevelDesign.Entry]=map;
        var bare=Path.Combine(output,"plain.sly3mod");
        level.BuildLevelPackage(false).Save(bare);
        Check(LevelAtmosphere.Read(ProjectDisk.Open(bare).Archive)==null,"Plain map gained defaults.");
        LevelAtmosphere.Store(level,a);
        var path=Path.Combine(output,"islands.slyn");
        level.SaveChecked(path,null);
        var package=Path.Combine(output,"islands.sly3mod");
        var plan=ProjectDisk.Open(path).Archive.BuildLevelPackage(true);
        plan.Save(package);
        var reopened=ProjectDisk.Open(package).Archive;
        Check(LevelAtmosphere.Same(a,LevelAtmosphere.Read(reopened)) && map.SequenceEqual(reopened.Entries[LevelDesign.Entry]),
            "Custom package lost the environment or map.");
        var copy=Path.Combine(output,"islands-copy.sly3mod");
        reopened.BuildLevelPackage(false).Save(copy);
        Check(ProjectArchive.FileHash(copy)==ProjectArchive.FileHash(package),"Re-export changed the package.");
        bool rejected=false;
        try { plan.Stage(new DirectoryInfo(output),false); }
        catch (InvalidOperationException) { rejected=true; }
        Check(rejected,"A legacy host silently dropped the profile.");
        var oldPlayer=Path.Combine(output,"plain-v1.bin");
        File.WriteAllBytes(oldPlayer,Encoding.ASCII.GetBytes(SafeHousePlaytest.AtmosphereVariable+"\0"));
        var probe=new System.Diagnostics.ProcessStartInfo(oldPlayer);
        rejected=false;
        try { await SafeHousePlaytest.StageAtmosphere(probe,new DirectoryInfo(output),new World(4,"v_canal"),c,"legacy"); }
        catch (InvalidOperationException ex) when (ex.Message=="legacy") { rejected=true; }
        Check(rejected && !probe.Environment.ContainsKey(SafeHousePlaytest.AtmosphereVariable),
            "A legacy host silently dropped custom lighting.");
        var plain=Encoding.UTF8.GetBytes("""{"version":1,"world":4,"sky":true}""");
        await SafeHousePlaytest.StageAtmosphere(probe,new DirectoryInfo(output),new World(4,"v_canal"),plain,"legacy");
        Check(File.ReadAllBytes(probe.Environment[SafeHousePlaytest.AtmosphereVariable]!).SequenceEqual(plain),
            "Plain v1 sky no longer works with a legacy host.");
        foreach (var bad in new [] { "{}", """{"version":1,"world":4}""", """{"version":1,"world":3,"waterOid":1}""",
            """{"version":1,"world":3,"exposure":2}""","""{"version":1,"world":3,"contrast":0}""",
            """{"version":1,"world":3,"water":false,"water":true}""",new string(' ',16385) })
        {
            rejected=false;
            try { LevelAtmosphere.Store(level,Encoding.UTF8.GetBytes(bad)); }
            catch (InvalidDataException) { rejected=true; }
            Check(rejected && LevelAtmosphere.Same(a,LevelAtmosphere.Read(level)),"Bad profile replaced the last good one.");
        }
        proof.Add("PASS NL/EN, unchanged default, sliders, reset, undo/redo, validation, .slyn and .sly3mod import/export "+ProjectArchive.FileHash(package));
        var canal=new World(4,"v_canal");
        var original=ProjectArchive.Create("Original profiles","Studio QA","Two records and two editions.");
        original.Manifest["regions"]=new JsonArray("Europe","USA");
        var pal=new Game("","","Europe",null,[canal,LevelAtmosphere.World]);
        var usa=pal with { Region="USA" };
        var alternate=JsonNode.Parse(d)!.AsObject();
        alternate["contrast"]=.77;
        var bytes=JsonSerializer.SerializeToUtf8Bytes(alternate);
        AtmosphereStore.CaptureAtmosphere(original,pal,canal,c);
        AtmosphereStore.CaptureAtmosphere(original,pal,LevelAtmosphere.World,a);
        AtmosphereStore.CaptureAtmosphere(original,usa,canal,bytes);
        var classic=Path.Combine(output,"original.slyn");
        original.SaveChecked(classic,null);
        original=ProjectDisk.Open(classic).Archive;
        foreach (var game in new[]{pal,usa})
        {
            var file=Path.Combine(output,game.Region+".sly3mod");
            await SafeHouseWorldMods.Build(game,[],original.Manifest,new Dictionary<string,byte[]>(),file,assetEntries:original.Entries);
            var imported=ProjectDisk.Open(file).Archive;
            Check(LevelAtmosphere.Same(game==pal?c:bytes,AtmosphereStore.LoadAtmosphere(imported,game,canal)) &&
                AtmosphereStore.HasAtmosphere(imported,game,LevelAtmosphere.World)==(game==pal) &&
                !AtmosphereStore.HasAtmosphere(imported,game==pal?usa:pal),"A level or region leaked across a classic package.");
        }
        AtmosphereStore.RemoveAtmosphere(original,usa,canal);
        Check(!AtmosphereStore.HasAtmosphere(original,usa) && AtmosphereStore.HasAtmosphere(original,pal,canal),"Removing one region affected another.");
        proof.Add("PASS original PAL + USA, independent profiles, classic export, reopen, selective removal");
        await SmokeSharedEnvironment(output);
        proof.Add("PASS one classic environment for PAL and USA, isolated region-bound edits and water references");
        bool legacy=parameters is [_,_,"legacy"];
        if (parameters.Length==2 || legacy)
        {
            foreach (var region in new[] {"pal","usa"})
            {
                var game=SafeHouseInstallations.Parse(Path.Combine(parameters[1],"sly3-"+region,"extraction_manifest.json"),parameters[0])
                    with { RuntimePath=parameters[0],SettingsPath=null };
                Check(string.Equals(Path.GetFullPath(SafeHouseInstallations.GuestRuntime(game).RuntimePath!),Path.GetFullPath(parameters[0]),
                    StringComparison.OrdinalIgnoreCase),"Wrong bundled guest runtime.");
                installedGames=[game];
                activeInstallation=game;
                settings.Language=region=="pal"?"nl":"en";
                UpdateInstallationControls();
                if (!legacy)
                {
                    await LevelAtmosphereWindow.CheckGamePhoto(this,output,region=="pal",game,canal,c,null);
                    await LevelAtmosphereWindow.CheckGamePhoto(this,output,region=="pal",game,LevelAtmosphere.World,a,map);
                    proof.Add("PASS "+region+" real level stills, original comparison, refresh and cancellation");
                }
                if (legacy)
                {
                    rejected=false;
                    try { await UseNativeLevelPackage(game,true); }
                    catch (InvalidOperationException) { rejected=true; }
                    Check(rejected,"A profiled level was accepted by a plain v1 runtime.");
                    rejected=false;
                    try { await SafeHousePlaytest.StageAtmosphere(new System.Diagnostics.ProcessStartInfo(parameters[0]),
                        new DirectoryInfo(output),canal,c,"legacy"); }
                    catch (InvalidOperationException ex) when (ex.Message=="legacy") { rejected=true; }
                    Check(rejected,"An old player accepted unsupported exposure settings.");
                }
                Open(legacy?bare:package);
                var customProof=Directory.CreateDirectory(Path.Combine(output,region+"-level")).FullName;
                await SendPlaytestShortcut(customProof);
                string[] customArgs=File.ReadAllLines(Path.Combine(customProof,"arguments.txt"));
                string log=File.ReadAllText(Path.Combine(customProof,"game.log"));
                bool Applied(string text,int record,string source) => legacy
                    ? text.Contains($"atmosphere applied world={record} source=preview")
                    : text.Split('\n').Any(line=>
                    line.Contains($"atmosphere applied world={record} source={source} ") &&
                    line.Contains("sky=1 water=1 moon=1 fog=0 exposure=0.35"));
                Check(customArgs.Contains("--mod-level-package")!=legacy && customArgs.Contains("--no-mod-packages") &&
                    Applied(log,3,"package") && log.Contains("Level NPC born"),"Missing custom environment.");
                StartProject("Original "+region,"Studio QA",false,false);
                project!.Manifest["regions"]=new JsonArray(game.Region);
                var profile=region=="pal"?c:bytes;
                if (legacy)
                {
                    var plainV1=JsonNode.Parse(profile)!.AsObject();
                    foreach (var item in new[] {"contrast","exposure","saturation","warmth"}) plainV1.Remove(item);
                    profile=JsonSerializer.SerializeToUtf8Bytes(plainV1);
                }
                AtmosphereStore.CaptureAtmosphere(project,game,canal,profile);
                DisplayWorld(canal);
                var originalProof=Directory.CreateDirectory(Path.Combine(output,region+"-original")).FullName;
                await SendPlaytestShortcut(originalProof);
                string[] originalArgs=File.ReadAllLines(Path.Combine(originalProof,"arguments.txt"));
                int target=Array.IndexOf(originalArgs,"--world");
                Check(target>=0 && originalArgs[target+1]=="4" && !originalArgs.Contains("--mod-level-package") &&
                    Applied(File.ReadAllText(Path.Combine(originalProof,"game.log")),4,"preview"),"Wrong classic launch.");
                modified=false;
                proof.Add("PASS "+region+(legacy?" legacy WPF F5, plain map, original canal v1 and explicit grade rejection":
                    " WPF F5 on generated map and original canal, sky, water, moon and +0.35 EV"));
            }
        }
        File.WriteAllLines(Path.Combine(output,"water-light.txt"),proof);
    }
}
