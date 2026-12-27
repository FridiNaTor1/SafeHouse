using System.IO;
using System.IO.Compression;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace SlySdk.Native;

// Import only the published samples' declared mod-owned assets. Do not copy
// scripts, binaries, cover art or arbitrary paths from the old package.
internal static class GuestBehavior
{
    // Keep the optional Select-menu icon format in sync with modgadget.cpp.
    internal static void CheckMenuIcons(JsonObject ability)
    {
        if(!ability.TryGetPropertyValue("menu",out var menu)) return;
        if(menu is not JsonObject fields || fields["icons"] is not JsonObject icons || icons.Count is <1 or >8)
            throw new InvalidDataException("Expected 1 to 8 menu icons in ability.json.");
        foreach(var (key,value) in icons) {
            if(key.Length is <1 or >31 || !key.All(c=>c is >= 'a' and <= 'z' or >= '0' and <= '9' or '_' or '-'))
                throw new InvalidDataException("Invalid menu icon key in ability.json.");
            if(value is not JsonArray layers || layers.Count is <1 or >20)
                throw new InvalidDataException($"Menu icon '{key}' requires 1 to 20 layers.");
            foreach(var node in layers) {
                if(node is not JsonObject { Count:2 } layer ||
                   layer["rgba"] is not JsonValue rgba || !rgba.TryGetValue<string>(out var color) ||
                   color.Length!=8 || !color.All(char.IsAsciiHexDigit) || color.EndsWith("00",StringComparison.Ordinal))
                    throw new InvalidDataException($"Menu icon '{key}' requires an RRGGBBAA color with nonzero alpha.");
                if(layer["points"] is not JsonArray points || points.Count is <3 or >7)
                    throw new InvalidDataException($"Menu icon '{key}' requires 3 to 7 points per layer.");
                int ax=0,ay=0,bx=0,by=0;
                bool visible=false;
                for(int i=0;i<points.Count;++i) {
                    if(points[i] is not JsonArray { Count:2 } point ||
                       point[0] is not JsonValue px || !px.TryGetValue<int>(out int x) || x is < -36 or >36 ||
                       point[1] is not JsonValue py || !py.TryGetValue<int>(out int y) || y is < -34 or >34)
                        throw new InvalidDataException($"Invalid menu icon point in '{key}'. Use integer x from -36 to 36 and y from -34 to 34.");
                    if(i==0) { ax=x; ay=y; }
                    if(i>=2) visible |= (bx-ax)*(y-ay)!=(by-ay)*(x-ax);
                    bx=x;
                    by=y;
                }
                if(!visible) throw new InvalidDataException($"Menu icon '{key}' contains an empty layer.");
            }
        }
    }

    // Standalone vehicles keep the author's JSON. Validate without regenerating the definition.
    internal static void CheckVehicleExit(JsonObject definition)
    {
        if (definition["vehicles"] is not JsonArray { Count: 1 } cars || cars[0] is not JsonObject car ||
            car["drive"] is not JsonObject drive || !drive.TryGetPropertyValue("ragdollExitKmh", out var value)) return;
        if (value is not JsonValue number || number.GetValueKind() != JsonValueKind.Number || !number.TryGetValue<double>(out var kmh) ||
            !double.IsFinite(kmh) || kmh is < 0 or > 180)
            throw new InvalidDataException("drive.ragdollExitKmh must be a number from 0 to 180 km/h. Zero disables it.");
    }

    internal static string? Kind(ProjectArchive p) => p.Manifest["guestBehavior"]?.GetValue<string>() switch {
        "ability" => "jetpack", "vehicle" => "coupe", var other => other
    };
    // A project keeps its original contract on reopen. Only newly imported
    // samples use the second ABI and its capability-specific file layout.
    internal static bool Extended(ProjectArchive project) => project.Manifest["policyVersion"]?.GetValue<int>() == 2;
    internal static string? Role(string? kind,bool extended) => extended ? kind switch {
        "jetpack" => "ability", "coupe" => "vehicle", _ => throw new InvalidDataException("Expected a gameplay project.")
    } : kind;
    internal static string[] Assets(string? kind,string id,bool extended=false)
    {
        if(kind==null) return [];
        ProjectArchive.ValidatePath(id);
        if(id.Contains('/')) throw new InvalidDataException("Invalid guest id.");
        string prefix="files/Gadgets/Definitions/"+id+"/";
        return Role(kind,extended) switch {
            "ability" => [prefix+"ability.json",prefix+"Models/attachment.glb",prefix+"Audio/start.wav",
                prefix+"Audio/stop.wav",prefix+"Audio/limit.wav"],
            "vehicle" => ["files/vehicles.json","files/assets/models/vehicles/body.glb"],
            "jetpack" => [prefix+"jetpack.json",prefix+"Models/jetpack.glb",prefix+"Audio/jetpack-start.wav",
                prefix+"Audio/jetpack-stop.wav",prefix+"Audio/jetpack-overheat.wav"],
            "coupe" => ["files/vehicles.json","files/assets/models/vehicles/rc-custom.glb"],
            _ => throw new InvalidDataException("Unsupported behavior ABI.")
        };
    }

    internal static JsonObject Runtime(string? kind,string id,bool extended=false)
    {
        var runtime=new JsonObject {["abi"]=kind==null?"0.1":extended?"behavior.2":"behavior.1",["entrypoint"]=GuestBuild.Module};
        if(kind!=null) {
            runtime["behavior"]=Role(kind,extended);
            runtime["key"]=kind=="jetpack"?id+(extended?":ability":":jetpack"):id;
        }
        return runtime;
    }

    internal static byte[] Read(ZipArchive zip,string name,int limit)
    {
        var entry=zip.GetEntry(name) ?? throw new InvalidDataException("Missing package entry "+name);
        if(entry.Length<=0 || entry.Length>limit || entry.Length>Math.Max(1L,entry.CompressedLength)*128 ||
           (entry.ExternalAttributes & (int)FileAttributes.ReparsePoint)!=0 || ((uint)entry.ExternalAttributes>>28)==10)
            throw new InvalidDataException("Invalid package entry: "+name);
        using var input=entry.Open();
        var body=new byte[(int)entry.Length];
        input.ReadExactly(body);
        if(input.ReadByte()!=-1) throw new InvalidDataException("Package entry length mismatch.");
        return body;
    }

    internal static ProjectArchive FromSample(string kind,string original,string? customName=null,GuestGarage? garage=null)
    {
        if(new FileInfo(original).Length>16*1024*1024) throw new InvalidDataException("Oversized sample.");
        using var zip=ZipFile.OpenRead(original);
        string id=kind=="jetpack"?"outback-survey-jetpack":"canal-coupe";
        var metadata=JsonNode.Parse(Read(zip,"mod.json",65536))!.AsObject();
        byte[][] assets;
        byte[]? cover = null;
        string? sampleVersion = null;
        JsonNode regions;
        if (metadata["format_version"]?.GetValue<int>() == 3)
        {
            var sample = GuestLibrary.ReadBehaviorSample(original, kind, id);
            regions = JsonSerializer.SerializeToNode(sample.Details.Regions)!;
            sampleVersion = sample.Details.Version;
            assets = sample.Assets;
            cover = sample.Cover;
        }
        else
        {
            var files=Assets(kind,id);
            var allowed=files.Concat(["mod.json","cover.png"]).ToHashSet(StringComparer.Ordinal);
            if(zip.Entries.Any(e=>!allowed.Remove(e.FullName))) throw new InvalidDataException("Unexpected file in sample.");
            if(metadata["format"]?.ToString()!="safehouse-mod" || metadata["format_version"]?.GetValue<int>()!=1 ||
               metadata["id"]?.ToString()!=id || metadata["game"]?.ToString()!="sly3")
                throw new InvalidDataException("Choose the matching original SlyForge v1 or v3 sample.");
            regions = metadata["regions"]!.DeepClone();
            assets = files.Select(file => Read(zip, file, 1024*1024)).ToArray();
        }
        var project=ProjectArchive.Create(customName ?? (kind=="jetpack"?"Outback Survey Jetpack":"Canal Coupe"),
            customName == null ? "SlyForge" : Environment.UserName,"");
        if(customName != null) {
            if(string.IsNullOrWhiteSpace(customName) || customName.Length>48 || customName.Any(char.IsControl))
                throw new InvalidDataException("Choose a mod name of 1 to 48 characters.");
            id=project.Manifest["id"]!.ToString();
            if(!GuestLibrary.ValidId(id)) throw new InvalidDataException("Choose another mod name.");
        }
        project.Manifest["id"]=id;
        project.Manifest["regions"]=regions;
        if (customName == null && sampleVersion != null)
        {
            project.Manifest["version"] = sampleVersion;
            if (cover != null) project.SetCover($"assets/project/cover-{GuestWorkspace.Hash(cover).ToLowerInvariant()}.png", cover);
        }
        project.Manifest["guestBehavior"]=Role(kind,true);
        project.Manifest["policyVersion"]=2;
        var samples=Path.Combine(GuestWorkspace.Kit,"samples");
        var source=File.ReadAllText(Path.Combine(samples,kind=="jetpack"?"jetpack":"canal-coupe","src","main.cpp"));
        if(kind=="coupe" && (customName!=null || garage!=null))
            source=(garage ?? new GuestGarage("Car")).ApplyToStarter(source,project.Name,id);
        project.SetText("src/main.cpp",source);
        project.SetText("include/behavior.h",File.ReadAllText(Path.Combine(GuestWorkspace.Kit,"include","sly","behavior.h")));
        var destinations=Assets(kind,id,true);
        for(int i=0;i<assets.Length;i++) {
            var bytes=assets[i];
            if(i==0) {
                var data=JsonNode.Parse(bytes)!.AsObject();
                if(kind=="jetpack") {
                    if(customName != null) {
                        data["name"]=customName;
                        if(data["localized"] is JsonObject locales)
                            foreach(var translation in locales) translation.Value!["name"]=customName;
                    }
                    data["behavior"]="ability";
                    data["attachment"]!["file"]="attachment.glb";
                    data["startSoundFile"]="start.wav";
                    data["stopSoundFile"]="stop.wav";
                    data["overheatSoundFile"]="limit.wav";
                } else {
                    var car=data["vehicles"]![0]!.AsObject();
                    car["id"]=id;
                    if(customName != null) car["displayName"]=customName;
                    car["model"]="assets/models/vehicles/body.glb";
                }
                bytes=JsonSerializer.SerializeToUtf8Bytes(data,new JsonSerializerOptions{WriteIndented=true});
            }
            project.Entries[destinations[i]]=bytes;
        }
        return project;
    }

    internal static void Stage(ZipArchive zip,string root,byte[] meta)
    {
        var info=GuestLibrary.Parse(meta);
        if(info.Dependencies.Length!=0 || info.HasServices || info.ReadsEntities || info.GadgetRead || info.UsesCamera || info.UsesCommands)
            throw new InvalidDataException("Use library stage-test for dependencies, services or player, entity, gadget and camera access.");
        var doc=JsonNode.Parse(meta)!.AsObject();
        var kind=doc["runtime"]?["behavior"]?.GetValue<string>();
        var files=Assets(kind,doc["id"]!.GetValue<string>());
        var artwork=zip.GetEntry(GuestLibrary.CoverEntry);
        if(zip.Entries.Count!=files.Length+2+(artwork==null?0:1)) throw new InvalidDataException("Unexpected files in guest package.");
        if(artwork!=null && !GuestLibrary.IsCover(Read(zip,GuestLibrary.CoverEntry,4*1024*1024)))
            throw new InvalidDataException("Invalid PNG cover.");
        if(kind==null) return;
        // Only legacy content enters the native overlay resolver. The sandbox
        // reads the original v3 metadata and binary, never the projected v1.
        doc.Remove("runtime");
        doc.Remove("permissions");
        doc["format_version"]=1;
        string folder=Path.Combine(root,"Overlay");
        Directory.CreateDirectory(folder);
        foreach(var name in files) {
            string path=Path.Combine(folder,name);
            Directory.CreateDirectory(Path.GetDirectoryName(path)!);
            GuestWorkspace.Write(path,Read(zip,name,1024*1024),false);
        }
        GuestWorkspace.Write(Path.Combine(folder,"mod.json"),JsonSerializer.SerializeToUtf8Bytes(doc),false);
    }
}
