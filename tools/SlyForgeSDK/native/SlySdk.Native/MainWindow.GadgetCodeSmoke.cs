using System.IO;
using System.Text.Json;

namespace SlySdk.Native;

public partial class MainWindow
{
    // Generate user-openable, independently built samples in fresh directories
    // and prove that every generated controller addresses precisely its own item.
    private async Task SmokeGadgetCode(string output)
    {
        foreach (var game in installedGames.DistinctBy(x=>x.Region))
        {
            var catalog = await GadgetSamples.ReadCatalogAsync(game,CancellationToken.None);
            var devices = catalog.Samples.Select(s=>(s.Id,s.Name,s.Use,s.Actor))
                .Concat(catalog.Fixed.Select(f=>(f.Id,f.Name,f.Use,f.Actor))).ToArray();
            if (devices.Length == 0 || devices.Select(x=>x.Id).Distinct().Count()!=devices.Length)
                throw new InvalidDataException("Empty or ambiguous gadget library.");
            var folder = Path.Combine(output,game.Region);
            Directory.CreateDirectory(folder);
            var log = new System.Collections.Concurrent.ConcurrentDictionary<int,object>();
            await Parallel.ForEachAsync(devices,new ParallelOptions{MaxDegreeOfParallelism=2},async (s,token) =>
            {
                string edition = game.Region=="Europe" ? "pal" : "usa";
                var id = $"gadget-{edition}-{s.Id}-observer";
                if (s.Actor is not ("Sly" or "Bentley" or "Murray")) throw new InvalidDataException("Unknown actor.");
                var project = GadgetCodeSamples.Create(s.Id,s.Name,s.Use,game.Region,"SlyForge");
                var path = GuestWorkspace.CreateRecovered(project,Path.Combine(folder,s.Actor,id,id+".slyn"));
                var p = ProjectArchive.Load(path);
                var workspace = GuestWorkspace.Load(p,path);
                string src = p.ReadText("src/main.cpp");
                if (!p.ReadText("include/item.hpp").Contains($"constexpr unsigned itemId = {s.Id}u;") ||
                    src.Contains(".heldMask") != (s.Use == 1) ||
                    src.Contains(".acceptedSerial") != (s.Use == 1 || s.Use == 2))
                    throw new InvalidDataException($"Wrong item or drive method for {id}.");
                var result = await GuestBuild.Build(workspace,p,token,_=>{});
                var info = GuestLibrary.InspectBuild(result);
                if (info.Id!=id || !info.Regions.SequenceEqual([game.Region]) ||
                    !info.Permissions.SequenceEqual(["runtime.basic","hud.write","gadget.read"]))
                    throw new InvalidDataException($"Unexpected permissions or region in {id}.");
                log[s.Id]=new {s.Actor,s.Name,s.Id,s.Use,path,result.Package,result.Sha256};
            });
            File.WriteAllText(Path.Combine(folder,"observers.json"),JsonSerializer.Serialize(log.OrderBy(x=>x.Key).Select(x=>x.Value),
                new JsonSerializerOptions{WriteIndented=true}));
        }
        File.WriteAllText(Path.Combine(output,"gadget-code-ok.txt"),"PASS");
    }
}
