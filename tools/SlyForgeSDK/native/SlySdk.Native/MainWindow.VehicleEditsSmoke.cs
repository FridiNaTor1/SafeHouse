using System.IO;
using System.IO.Compression;
using System.Text.Json;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeLinkedVehicles(string output)
    {
        Directory.CreateDirectory(output);
        var report = new List<object>();
        foreach (var game in installedGames.DistinctBy(x=>x.Region))
        {
            UseInstallation(game);
            Run(game.Region == "USA" ? "language-en" : "language-nl");
            var list = SafeHouseVehicleLibrary.Read(game).Where(VehicleModelEdits.Supports).ToArray();
            if (list.Length != 8 || list.Count(v=>v.Kind=="ship") != 3 || list.Count(v=>v.Kind=="biplane") != 2 ||
                new[] {"rc-car","rc-helicopter","dump-truck"}.Any(k=>list.Count(v=>v.Kind==k)!=1))
                throw new InvalidDataException("Expected 3 ships, 2 biplanes, 2 RC models and 1 truck.");
            foreach(var v in list)
            {
                string edition = v.Region == "USA" ? "usa" : "pal";
                var id = $"{v.Kind}-{edition}-{v.WorldRecord}-{v.GroupIndex}-{v.Oid}";
                var session = Directory.CreateDirectory(Path.Combine(output,id));
                var archive = MakeObjectSample(ObjectSamples.All.Single(x=>x.Kind==v.Kind),id,v);
                var file = GuestWorkspace.CreateRecovered(archive,Path.Combine(session.FullName,"Project",id+".slyn"));
                Open(file);
                if (!VehicleModelEdits.Linked(project)) throw new InvalidDataException("Missing local model link.");
                var (original,doc) = await ResolveVehicleEdit(game,project!);
                var modelHash = GuestWorkspace.Hash(original.BuildLocalPreview());
                var packageAsset = ObjectSamples.Model(archive);
                var packageHash = GuestWorkspace.Hash(archive.Entries[packageAsset]);
                if (packageHash==modelHash || doc.Parts.Any(p=>p.LocalReference==null))
                    throw new InvalidDataException("Expected a linked model, not the SDK starter.");
                var part = doc.Parts[0];
                var updated = part with { Name="fitted_part", Hex="#3AA9E7",
                    Translation = part.Translation with { X=part.Translation.X+.1 } };
                var changed = doc with { Parts=[updated,..doc.Parts.Skip(1)] };
                var delta = VehicleModelEdits.Encode(original,changed);
                var text = System.Text.Encoding.UTF8.GetString(delta);
                if (text.Contains("Texture\":\"") || text.Contains("Points\"") || text.Contains("Faces\"") ||
                    delta.Length>32768) throw new InvalidDataException("Transform stored source geometry.");
                // Exercise the same controls as the user, including a reversible reset, a new part and a new material.
                var tools = CreateLocalVehicleWindow(changed, original);
                static void Click(Button b)
                {
                    if (!b.IsEnabled) throw new InvalidDataException("Command unavailable: "+b.Name);
                    b.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                }
                Click(tools.ResetGamePart);
                if (tools.CaptureRecoveryModel()!.Parts[0].Translation != part.Translation)
                    throw new InvalidDataException("The selected game part was not reset.");
                Click(tools.UndoEdit);
                var swatch = BitmapSource.Create(2,2,96,96,PixelFormats.Bgra32,null,
                    new byte[]{212,118,22,255,255,234,61,255,255,234,61,255,212,118,22,255},8);
                var paint = new PngBitmapEncoder();
                paint.Frames.Add(BitmapFrame.Create(swatch));
                using var buffer = new MemoryStream();
                paint.Save(buffer);
                byte[] png = buffer.ToArray();
                tools.ApplyPartTexture(png);
                Click(tools.AddBox);
                if (tools.ResetGamePart.IsEnabled || tools.PartList.SelectedIndex!=doc.Parts.Length)
                    throw new InvalidDataException("New box is not a custom part.");
                changed = tools.CaptureRecoveryModel()!;
                if (changed.Parts.Length != doc.Parts.Length + 1 || changed.Parts[^1].LocalReference != null ||
                    changed.Parts[0].Png == null || !changed.Parts[0].Png!.SequenceEqual(png))
                    throw new InvalidDataException("Box or texture did not reach the edited document.");
                delta = VehicleModelEdits.Encode(original,changed);
                project!.Entries[VehicleModelEdits.PathInProject] = delta;
                WriteProject(file,false);
                Open(file);
                var (_,restored) = await ResolveVehicleEdit(game,project!);
                if (restored.Parts[0].Name != updated.Name || restored.Parts[0].Translation!=updated.Translation ||
                    restored.Parts[0].Hex != updated.Hex || restored.Parts.Length != changed.Parts.Length ||
                    !restored.Parts[0].Png!.SequenceEqual(png) || restored.Parts[^1].LocalReference != null)
                    throw new InvalidDataException("Editing did not survive reopen.");
                try { restored.BuildGlb(); throw new InvalidOperationException("Exported a linked source."); }
                catch (InvalidDataException) {}
                if (game.Region=="Europe" || v.Control=="player")
                {
                    var editor = CreateLocalVehicleWindow(restored,original);
                    editor.Width=1170; editor.Height=720;
                    editor.Show();
                    try
                    {
                        await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
                        editor.UpdateLayout();
                        if (!editor.SaveModel.IsEnabled || editor.ExportGlb.IsVisible || editor.PartList.Items.Count!=restored.Parts.Length)
                            throw new InvalidDataException("Wrong linked editor actions or parts.");
                        var surface = (FrameworkElement)editor.Content;
                        var dpi = VisualTreeHelper.GetDpi(surface);
                        var bitmap = new RenderTargetBitmap((int)Math.Ceiling(surface.ActualWidth*dpi.DpiScaleX),
                            (int)Math.Ceiling(surface.ActualHeight*dpi.DpiScaleY),dpi.PixelsPerInchX,dpi.PixelsPerInchY,PixelFormats.Pbgra32);
                        bitmap.Render(surface);
                        var encoder=new PngBitmapEncoder();encoder.Frames.Add(BitmapFrame.Create(bitmap));
                        using var screen=File.Create(Path.Combine(session.FullName,"editor.png"));
                        encoder.Save(screen);
                    }
                    finally { editor.Close(); }
                }
                var disk = ProjectDisk.Open(file);
                var result = await GuestBuild.Build(disk.Guest!,disk.Archive,CancellationToken.None,_=>{});
                var info = GuestLibrary.InspectBuild(result);
                using var package = ZipFile.OpenRead(result.Package);
                using var glb = package.GetEntry(packageAsset)!.Open();
                using var copy = new MemoryStream(); glb.CopyTo(copy);
                byte[] embedded = copy.ToArray(), fallback = archive.Entries[packageAsset];
                static int BinStart(byte[] bytes) => 20 + System.Buffers.Binary.BinaryPrimitives.ReadInt32LittleEndian(bytes.AsSpan(12));
                if (info.Id!=id || info.LocalVehicleWorld!=v.World || info.ObjectMode!=ObjectSamples.Mode(project) ||
                    !embedded.AsSpan(BinStart(embedded)).SequenceEqual(fallback.AsSpan(BinStart(fallback))) ||
                    package.Entries.Any(e=>e.FullName.StartsWith("editor/")))
                    throw new InvalidDataException("Unexpected fallback data or vehicle identity.");
                try {
                    GuestVehicleLink.Read(embedded,[game.Region=="USA" ? "Europe":"USA"],info.ObjectMode!);
                    throw new InvalidOperationException("Accepted wrong edition.");
                } catch (InvalidDataException) {}
                var root = session.CreateSubdirectory("Mods").FullName;
                GuestLibrary.Install(root,result.Package,info.Digest);
                var current = GuestLibrary.Enable(root,id,info.Digest);
                var start = await PrepareLibraryVehicle(SafeHouseInstallations.GuestRuntime(game),root,current,session);
                var args = start.ArgumentList;
                var preview = args[args.IndexOf("--guest-object-preview")+1];
                var previewHash = ProjectArchive.FileHash(preview);
                if (previewHash==modelHash || previewHash!=GuestWorkspace.Hash(changed.BuildLocalPreview()) ||
                    !args.Contains("--guest-required") || !args.Contains(id) || !args.Contains(info.ObjectMode!) ||
                    !args.Contains("--no-mod-packages") || !args.Contains("--mod-test-world"))
                    throw new InvalidOperationException("Installed package did not resolve the edited local model.");
                GuestLibrary.Disable(root,id);
                try
                {
                    GuestLibrary.StageLinkedTest(root,current,game.Region,Path.Combine(session.FullName,"Disabled"));
                    throw new InvalidOperationException("Replayed disabled mod.");
                } catch (InvalidDataException) {}
                var temp = session.CreateSubdirectory("F5");
                var f5 = Path.Combine(temp.FullName,"Library");
                var approved = GuestLibrary.StageTest(root,result,game.Region,f5).Single();
                if (ProjectArchive.FileHash(await StageLocalVehicle(game,approved,f5,temp)) != previewHash)
                    throw new InvalidDataException("F5 and Mod Library disagree.");
                report.Add(new {v.Region,v.Kind,v.Group,v.World,v.Oid,parts=doc.Parts.Length,editedParts=changed.Parts.Length,texture=GuestWorkspace.Hash(png),delta=delta.Length,
                    original=modelHash,preview,previewHash,packageHash,info.ObjectMode,info.LocalVehicleWorld,info.Id,result.Package,result.Sha256});
                File.WriteAllText(Path.Combine(output,"linked.json"),JsonSerializer.Serialize(report,new JsonSerializerOptions{WriteIndented=true}));
            }
        }
        File.WriteAllText(Path.Combine(output,"linked-ok.txt"),"PASS");
    }
}
