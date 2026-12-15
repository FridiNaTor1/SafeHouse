using System.IO;
using System.IO.Compression;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace SlySdk.Native;

// Import only the published samples' declared mod-owned assets. Do not copy
// scripts, binaries, cover art or arbitrary paths from the old package.
internal static class GuestBehavior
{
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
        var files=Assets(kind,id);
        var allowed=files.Concat(["mod.json","cover.png"]).ToHashSet(StringComparer.Ordinal);
        if(zip.Entries.Any(e=>!allowed.Remove(e.FullName))) throw new InvalidDataException("Unexpected file in sample.");
        var metadata=JsonNode.Parse(Read(zip,"mod.json",65536))!.AsObject();
        if(metadata["format"]?.ToString()!="safehouse-mod" || metadata["format_version"]?.GetValue<int>()!=1 ||
           metadata["id"]?.ToString()!=id || metadata["game"]?.ToString()!="sly3")
            throw new InvalidDataException("Choose the matching original SlyForge v1 asset package.");
        var project=ProjectArchive.Create(customName ?? (kind=="jetpack"?"Outback Survey Jetpack":"Canal Coupe"),
            customName == null ? "SlyForge" : Environment.UserName,"");
        if(customName != null) {
            if(string.IsNullOrWhiteSpace(customName) || customName.Length>48 || customName.Any(char.IsControl))
                throw new InvalidDataException("Choose a mod name of 1 to 48 characters.");
            id=project.Manifest["id"]!.ToString();
            if(!GuestLibrary.ValidId(id)) throw new InvalidDataException("Choose another mod name.");
        }
        project.Manifest["id"]=id;
        project.Manifest["regions"]=metadata["regions"]!.DeepClone();
        project.Manifest["guestBehavior"]=Role(kind,true);
        project.Manifest["policyVersion"]=2;
        var samples=Path.Combine(GuestWorkspace.Kit,"samples");
        var source=File.ReadAllText(Path.Combine(samples,kind=="jetpack"?"jetpack":"canal-coupe","src","main.cpp"));
        if(kind=="coupe" && (customName!=null || garage!=null))
            source=(garage ?? new GuestGarage("Car")).ApplyToStarter(source,project.Name,id);
        project.SetText("src/main.cpp",source);
        project.SetText("include/behavior.h",File.ReadAllText(Path.Combine(GuestWorkspace.Kit,"include","sly","behavior.h")));
        var destinations=Assets(kind,id,true);
        for(int i=0;i<files.Length;i++) {
            var bytes=Read(zip,files[i],1024*1024);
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
