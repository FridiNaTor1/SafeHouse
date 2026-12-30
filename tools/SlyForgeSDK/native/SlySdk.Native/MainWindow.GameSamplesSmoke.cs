using System.IO;
using System.IO.Compression;
using System.Text.Json;
using System.Windows;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeGameSamples(string output)
    {
        Directory.CreateDirectory(output);
        var report = new List<object>();
        foreach(var game in installedGames.DistinctBy(x=>x.Region))
        {
            UseInstallation(game);
            Run(game.Region == "USA" ? "language-en" : "language-nl");
            var view = new GameExamplesView(this,game,CancellationToken.None);
            var browser = view.Browser;
            browser.Show();
            try
            {
                await view.Load();
                browser.UpdateLayout();
                var cards = browser.Examples.Items.OfType<ExampleCard>().ToArray();
                var vehicles = SafeHouseVehicleLibrary.Read(game);
                if (cards.Count(x=>x.Key.StartsWith("vehicle.")) != vehicles.Length || vehicles.Length==0 ||
                    cards.Count(x=>x.Key.StartsWith("gadget.")) == 0 || !browser.Create.IsEnabled)
                    throw new InvalidDataException("Game samples catalog incomplete.");
                foreach (var vehicle in vehicles)
                {
                    var p = ProjectArchive.Create("Test","SlyForge","");
                    SafeHouseVehicleLibrary.Store(p,vehicle);
                    if (SafeHouseVehicleLibrary.Resolve(p,vehicles)?.Oid != vehicle.Oid)
                        throw new InvalidDataException("Wrong vehicle reference.");
                }
                report.Add(new {game.Region, cards=cards.Length,vehicles=vehicles.Length,starts=vehicles.Sum(x=>x.Placements.Length)});
                foreach (string key in new[]{"object.dump-truck","object.ship","gadget.", "sea","flight"})
                {
                    var sample = key == "sea" ? cards.First(x=>x.Key.StartsWith("vehicle.") && x.Tools.Contains("#44092") && x.Level=="p_at_sea")
                        : key == "flight" ? cards.First(x=>x.Tools.Contains("h_biplane_hero_multi") && x.Level=="h_dogfight")
                        : cards.First(x=>x.Key.StartsWith(key,StringComparison.Ordinal));
                    browser.Search.Text=sample.Key;
                    browser.Examples.SelectedItem=sample;
                    if(view.Selected?.Card != sample) throw new InvalidDataException("Search did not select " + key);
                    if(key=="sea" && browser.SampleActions.Children.Count < 3) throw new InvalidDataException("Sailing actions unavailable.");
                    await view.PreviewReady;
                    if ((key is "sea" or "flight") && (browser.PreviewModel.Children.Count != 1 ||
                        !browser.SampleNotice.Text.Contains("meshes"))) throw new InvalidDataException(browser.SampleNotice.Text);
                    if(key=="object.ship") {browser.Width=660;browser.Height=500;}
                    else {browser.Width=1060;browser.Height=665;}
                    await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
                    browser.UpdateLayout();
                    if (browser.Create.ActualWidth<=0 || browser.Create.ActualWidth>browser.ActualWidth ||
                        (key.StartsWith("object.") && (browser.PreviewModel.Children.Count != 1 || browser.PreviewArea.Visibility != Visibility.Visible)))
                        throw new InvalidDataException("Sample inspector is missing the model or command.");
                    var corner = browser.Create.TranslatePoint(new Point(browser.Create.ActualWidth,browser.Create.ActualHeight), browser);
                    if (corner.X > browser.ActualWidth || corner.Y > browser.ActualHeight || browser.DetailScroll.ActualHeight < 60)
                        throw new InvalidOperationException("The selected example's action or preview was clipped.");
                    var dpi = VisualTreeHelper.GetDpi(browser);
                    var png = new RenderTargetBitmap((int)Math.Ceiling(browser.ActualWidth*dpi.DpiScaleX),
                        (int)Math.Ceiling(browser.ActualHeight*dpi.DpiScaleY),dpi.PixelsPerInchX,dpi.PixelsPerInchY,PixelFormats.Pbgra32);
                    png.Render(browser);
                    var encoder=new PngBitmapEncoder();
                    encoder.Frames.Add(BitmapFrame.Create(png));
                    using var file = File.Create(Path.Combine(output,game.Region+"-"+key.TrimEnd('.')+".png"));
                    encoder.Save(file);
                    browser.Search.Clear();
                }
            }
            finally {browser.Close();}
        }
        foreach (var spec in ObjectSamples.All)
        {
            var p=MakeObjectSample(spec,spec.Title,null);
            var folder=Path.Combine(output,spec.Kind);
            var file=GuestWorkspace.CreateRecovered(p, Path.Combine(folder,spec.Title+".slyn"));
            Open(file);
            string asset=ObjectSamples.Model(p), header="include/model_parts.hpp";
            if (!IsGuestProject || project == null || !CanEditModelBuilderAsset(asset) ||
                !project.ReadText(header).Contains("node_actuator") || !File.Exists(Path.Combine(folder,header)))
                throw new InvalidDataException("Missing C++ or editable model for "+spec.Kind);
            var loose = Path.Combine(output, "single", spec.Title+".slyn");
            Directory.CreateDirectory(Path.GetDirectoryName(loose)!);
            File.Copy(file,loose);
            var digest=ProjectArchive.FileHash(loose);
            if (ProjectDisk.Open(loose,_=>null) != null) throw new InvalidDataException("Copy cancellation failed.");
            string copies=Path.Combine(output,"copies");
            var unpacked=ProjectDisk.Open(loose, _=>copies);
            if (unpacked?.Guest == null || !File.Exists(Path.Combine(unpacked.Guest.Root,"src","object_control.cpp")) ||
                !unpacked.Archive.Entries[asset].SequenceEqual(project.Entries[asset]))
                throw new InvalidDataException("Incomplete standalone project.");
            try { ProjectDisk.Open(loose,_=>copies); throw new InvalidDataException("Copy overwrote a workspace."); }
            catch (IOException) { }
            if (digest!=ProjectArchive.FileHash(loose)) throw new InvalidDataException("Standalone file changed.");
            OpenText(header);
            var previous=project.ReadText(header);
            var doc=ModelBuilderDocument.Read(project.Entries[ModelBuilderSourcePath(asset)]);
            var pivot=doc.Parts.Single(x=>x.Name=="actuator");
            if (doc.Parts.Length<8 || !doc.BuildGlb().SequenceEqual(project.Entries[asset]))
                throw new InvalidDataException("Inconsistent sample model.");
            // A real part edit must update the loose GLB, archive and generated node map.
            var changed=doc with { Parts=[..doc.Parts.Reverse()] };
            CommitBuilderModel(changed,changed.BuildGlb(),asset);
            if (CodeEditor.Text != project.ReadText(header)) throw new InvalidDataException("Stale open node map.");
            if (project.ReadText(header)==previous || !project.ReadText(header).Contains("node_actuator"))
                throw new InvalidDataException("Stale model symbols after reorder.");
            WriteProject(file,false);
            Open(file);
            if (!project!.Entries[asset].SequenceEqual(changed.BuildGlb()) || !File.ReadAllBytes(Path.Combine(folder,asset)).SequenceEqual(changed.BuildGlb()) ||
                project.ReadText(header)!=File.ReadAllText(Path.Combine(folder,header)))
                throw new InvalidDataException("Model, workspace and .slyn disagree.");
            CommitBuilderModel(doc,doc.BuildGlb(),asset);
            WriteProject(file,false);
            Open(file);
            if (project!.ReadText(header) != previous) throw new InvalidDataException("Node order did not round trip.");
            Run("behavior-model");
            if (AssetTiles.SelectedItem is not BrowserItem tile || tile.Value!=asset || SceneVisual.Content?.Bounds.IsEmpty!=false)
                throw new InvalidDataException("Model is unavailable in Assets.");
            await Capture(Path.Combine(output,spec.Kind+".png"));
            OpenText("src/main.cpp");
            var result=await BuildActiveGuest() ?? throw new InvalidOperationException("Controller build failed for "+spec.Kind+" "+Status.Text);
            var info=GuestLibrary.InspectBuild(result);
            using var package=ZipFile.OpenRead(result.Package);
            if(package.GetEntry(asset) is not { } entry || package.GetEntry("binaries/main.wasm")==null ||
                package.Entries.Any(e=>e.FullName.StartsWith("editor/")))
                throw new InvalidDataException("Invalid package contents.");
            using var glb=entry.Open();
            using var bytes=new MemoryStream();
            glb.CopyTo(bytes);
            if (!bytes.ToArray().SequenceEqual(doc.BuildGlb())) throw new InvalidDataException("Packaged GLB mismatch.");
            report.Add(new {spec.Kind,info.Id,parts=doc.Parts.Length,file,result.Package,result.Sha256});
            File.WriteAllText(Path.Combine(output,"game-samples.json"),JsonSerializer.Serialize(report,new JsonSerializerOptions{WriteIndented=true}));
        }
        foreach (var game in installedGames.DistinctBy(x=>x.Region))
        {
            var vehicles = SafeHouseVehicleLibrary.Read(game);
            var results = new System.Collections.Concurrent.ConcurrentBag<object>();
            string edition = game.Region=="Europe" ? "pal" : "usa";
            await Parallel.ForEachAsync(vehicles, new ParallelOptions { MaxDegreeOfParallelism = 2 }, async (v, ct) =>
            {
                var spec = ObjectSamples.All.Single(x=>x.Kind == (v.Kind=="raft" ? "ship" : v.Kind));
                string name = $"{v.Kind}-{edition}-{v.WorldRecord}-{v.GroupIndex}-{v.Oid}";
                var path = Path.Combine(output,"linked",game.Region,v.Kind,name,name+".slyn");
                var file = GuestWorkspace.CreateRecovered(MakeObjectSample(spec,name,v), path);
                var disk = ProjectDisk.Open(file);
                if (SafeHouseVehicleLibrary.Resolve(disk.Archive,vehicles) != v ||
                    disk.Archive.ReadText("include/source_vehicle.h") != SafeHouseVehicleLibrary.ReferenceHeader(v))
                    throw new InvalidDataException("Stale regional reference in "+name);
                var build = await GuestBuild.Build(disk.Guest!,disk.Archive,ct,_=>{});
                var actual = GuestLibrary.InspectBuild(build);
                if (!actual.Regions.SequenceEqual([game.Region]) || actual.Id!=name)
                    throw new InvalidDataException("Unexpected vehicle project identity in "+name);
                results.Add(new {name,v.Region,v.World,v.Kind,v.Group,v.Control,v.Oid,v.CanExtractModel,
                                 starts=v.Placements.Length,file,build.Package,build.Sha256});
            });
            File.WriteAllText(Path.Combine(output,edition+"-vehicles.json"),
                JsonSerializer.Serialize(results,new JsonSerializerOptions{WriteIndented=true}));
        }
        File.WriteAllText(Path.Combine(output,"game-samples-ok.txt"),"PASS");
    }
}
