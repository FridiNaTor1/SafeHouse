using System.Diagnostics;
using System.IO;
using System.IO.Compression;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace SlySdk.Native;

internal static class GuestBuild
{
    internal const string Module="binaries/main.wasm";
    internal const int LinkerStackBytes=131072;
    internal static readonly string LinkOptions="-Wl,--no-entry,--export=sly_mod_init,--export=sly_mod_update,--export=sly_mod_shutdown,--export-memory,--max-memory=16777216,--initial-memory=262144,-z,stack-size="+LinkerStackBytes+",--strip-all";
    internal static string[] Flags(string root, bool c = false) => [
        "--no-default-config","--target=wasm32-unknown-unknown","-mcpu=mvp",c ? "-std=c17" : "-std=c++20",
        "-ffreestanding","-fno-exceptions","-fno-rtti","-nostdlib","-nostdinc",
        "-I",Path.Combine(GuestWorkspace.Kit,"include"),"-I",Path.Combine(root,"include"),"-Oz"
    ];

    internal sealed record Result(string Package,string Sha256,string Wasm,string Abi,GuestModuleReport Inspection,bool WorldRead=false,
        bool HasDependencies=false,bool HasServices=false,bool ReadsEntities=false,bool UsesPanel=false,bool UsesMenu=false,
        bool UsesCamera=false,bool HasLevelParts=false,bool UiDraw=false,bool UiInput=false,bool GadgetRead=false,bool UsesCommands=false)
    {
        internal bool SeaLaunch { get; init; }
        internal GuestLibrary.Info? BuiltInfo { get; init; }
        internal GuestAtmosphere.Entry[] Atmospheres { get; init; } = [];
        internal bool RequiresLibrary => BuiltInfo?.Id == GuestShaders.Id || SeaLaunch || HasDependencies || HasServices || ReadsEntities || UsesCamera || HasLevelParts || Atmospheres.Length != 0 || UiDraw || UiInput || GadgetRead || UsesCommands;
    }

    // Both compiled and imported packages must match their declared permissions.
    internal static IEnumerable<string> ValidatorFlags(GuestLibrary.Info info)
    {
        if(info.Kind!="hud") yield return "--behavior";
        if(info.ProvidesService) yield return "--provide";
        if(info.ServiceCalls.Length!=0) yield return "--call";
        if(info.GadgetRead) yield return "--gadget-read";
        if(info.CameraRead) yield return "--camera-read";
        if(info.CameraWrite) yield return "--camera-write";
        if(info.UiDraw) yield return "--ui-draw";
        if(info.UiInput) yield return "--ui-input";
    }

    internal static async Task<string> Run(string executable,string root,IEnumerable<string> args,CancellationToken cancel,byte[]? input=null)
    {
        var info = new ProcessStartInfo(executable) {
            WorkingDirectory=root,CreateNoWindow=true,UseShellExecute=false,RedirectStandardInput=true,
            RedirectStandardOutput=true,RedirectStandardError=true
        };
        info.Environment.Clear();
        info.Environment["SystemRoot"]=Environment.GetFolderPath(Environment.SpecialFolder.Windows);
        info.Environment["TEMP"]=info.Environment["TMP"]=root;
        info.Environment["PATH"]=Path.GetDirectoryName(executable);
        foreach (var arg in args) info.ArgumentList.Add(arg);
        cancel.ThrowIfCancellationRequested();
        using var proc = Process.Start(info) ?? throw new IOException("Cannot start "+executable);
        using var registration=cancel.Register(()=>{try{proc.Kill(true);}catch(InvalidOperationException){}catch(System.ComponentModel.Win32Exception){}});
        static async Task<string> Drain(StreamReader stream)
        {
            var result=new StringBuilder();
            var buffer=new char[4096];
            int n;
            while((n=await stream.ReadAsync(buffer).ConfigureAwait(false))!=0)
                if(result.Length<32768) result.Append(buffer,0,Math.Min(n,32768-result.Length));
            return result.ToString();
        }
        var stdout=Drain(proc.StandardOutput);
        var stderr=Drain(proc.StandardError);
        try {
            if(input!=null) await proc.StandardInput.BaseStream.WriteAsync(input,cancel).ConfigureAwait(false);
            proc.StandardInput.Close();
            await proc.WaitForExitAsync().ConfigureAwait(false);
            var log=(await stdout.ConfigureAwait(false)+await stderr.ConfigureAwait(false)).Replace(root+Path.DirectorySeparatorChar,"");
            cancel.ThrowIfCancellationRequested();
            if(proc.ExitCode!=0) throw new InvalidDataException($"{Path.GetFileName(executable)} ({proc.ExitCode})\n{log}");
            return log;
        } finally { if(!proc.HasExited) {proc.Kill(true); await proc.WaitForExitAsync().ConfigureAwait(false);} }
    }

    private static byte[] Metadata(ProjectArchive p,out GuestLibrary.Info info,out SortedDictionary<string,byte[]> levels)
    {
        var kind=GuestBehavior.Kind(p);
        var config=p.ReadText(GuestWorkspace.Manifest);
        if(config.Length>16384) throw new InvalidDataException("Oversized guest manifest.");
        var doc=JsonNode.Parse(config,documentOptions:new JsonDocumentOptions{MaxDepth=6})?.AsObject()
            ?? throw new InvalidDataException("Missing manifest.json.");
        if(doc.Count!=4+(doc.ContainsKey("dependencies")?1:0)+(doc.ContainsKey("settings")?1:0)+(doc.ContainsKey("assets")?1:0)+(doc.ContainsKey("launch")?1:0) ||
           doc["id"]?.ToString()!=p.Manifest["id"]?.ToString() ||
           doc["version"]?.ToString()!=p.Version ||
           !JsonNode.DeepEquals(doc["runtime"],GuestBehavior.Runtime(kind,p.Manifest["id"]!.ToString(),GuestBehavior.Extended(p))) ||
           doc["permissions"] is not JsonArray)
            throw new InvalidDataException("Check the project id, version, runtime ABI and required permissions in manifest.json.");
        doc["format"]="safehouse-mod";
        doc["format_version"]=3;
        doc["game"]="sly3";
        foreach(string key in new[]{"name","author","description","regions"}) doc[key]=p.Manifest[key]?.DeepClone();
        levels=GuestLevelParts.Collect(p,doc);
        GuestAtmosphere.Collect(p,doc,levels);
        byte[] manifest=JsonSerializer.SerializeToUtf8Bytes(doc);
        if(manifest.Length>65536) throw new InvalidDataException("Package metadata exceeds 64 KiB.");
        info=GuestLibrary.Parse(manifest);
        return manifest;
    }

    private static byte[] Pack(byte[] meta,byte[] module,Dictionary<string,byte[]> assets,SortedDictionary<string,byte[]> levels,byte[]? cover)
    {
        var limit=levels.Count==0 ? GuestLibrary.OrdinaryPackageBytes : GuestLibrary.LevelPackageBytes;
        // Level data is stored verbatim. Reserve its space once, avoiding a 512 MiB growth step.
        long reserve=meta.Length+(long)module.Length+assets.Values.Sum(x=>(long)x.Length)
            +levels.Values.Sum(x=>(long)x.Length)+(cover?.Length??0)+65536;
        using var data=new MemoryStream((int)Math.Min(limit,reserve));
        using(var archive=new ZipArchive(data,ZipArchiveMode.Create,true)) {
            void Add(string name,byte[] content) {
                var item=archive.CreateEntry(name,CompressionLevel.NoCompression);
                item.LastWriteTime=new DateTimeOffset(1980,1,1,0,0,0,TimeSpan.Zero);
                using var output=item.Open();
                output.Write(content);
            }
            Add("mod.json",meta);
            Add(Module,module);
            foreach(var (file,asset) in assets) {
                if(file.EndsWith(".json")) {using var parsed=JsonDocument.Parse(asset);}
                Add(file,asset);
            }
            foreach(var (name,bytes) in levels) Add(name,bytes);
            if(cover!=null && data.Length+cover.Length+65536<=limit) Add(GuestLibrary.CoverEntry,cover);
        }
        if(data.Length>limit) throw new InvalidDataException($"Guest package exceeds {limit/(1024*1024)} MiB.");
        return data.ToArray();
    }

    internal static async Task<Result> Build(GuestWorkspace ws,ProjectArchive project,CancellationToken token,Action<string> log,
        Action<GuestLibrary.Info, GuestModuleReport>? observeImports = null)
    {
        ws.CheckBuildInputs(project);
        byte[] meta=Metadata(project,out var info,out var levels);
#if SLYFORGE_DESKTOP_GLSL
        if (GuestShaders.Present(project) && File.Exists(SafeHouseInstallations.BundledRuntimePath)) {
            await GuestShaders.Check(project, token);
            log("GLSL · Vulkan GLSL 450 → SPIR-V OK (offline)");
        }
        else
#endif
        if (GuestShaders.Present(project))
            log("GLSL · package only. Native compilation requires the full Studio kit.");
        if(info.Kind=="jetpack" && info.Abi=="behavior.2")
            GuestBehavior.CheckMenuIcons(GuestLibrary.Object(project.Entries[$"files/Gadgets/Definitions/{info.Id}/ability.json"],32));
        if(info.Kind=="coupe")
            GuestBehavior.CheckVehicleExit(GuestLibrary.Object(project.Entries["files/vehicles.json"],32));
        var snapshot=project.Entries.Where(x=>GuestWorkspace.Source(x.Key)).OrderBy(x=>x.Key,StringComparer.Ordinal).ToArray();
        if(snapshot.Length>127 || GuestWorkspace.EntrySource(snapshot.Select(x=>x.Key)) == null) throw new InvalidDataException("Invalid guest source list.");
        var stage=Directory.CreateTempSubdirectory("slyforge-guest-");
        try {
            using var timeout=CancellationTokenSource.CreateLinkedTokenSource(token);
            timeout.CancelAfter(TimeSpan.FromMinutes(2));
            var cancel=timeout.Token;
            using var tools=new GuestToolchain();
            string root=stage.FullName;
            stage.CreateSubdirectory("include");
            stage.CreateSubdirectory("src");
            foreach(var (name,content) in snapshot) {
                if(!File.ReadAllBytes(ws.Safe(name)).AsSpan().SequenceEqual(content))
                    throw new IOException("Unsaved or changed source: "+name);
                if (!GuestShaders.Source(name)) File.WriteAllBytes(Path.Combine(root,name),content);
            }
            var native = snapshot.Where(x => !GuestShaders.Source(x.Key)).ToArray();
            tools.WriteOverlay(root,native.Select(x=>x.Key));
            var objects=new List<string>();
            foreach(var (name,_) in native.Where(x=>x.Key.StartsWith("src/"))) {
                string obj="unit"+objects.Count+".o";
                log("Compiling "+name);
                var output=await Run(tools.Compiler,root,[..Flags(root,name.EndsWith(".c")),"-ivfsoverlay",GuestToolchain.Overlay,"-c",name,"-o",obj],cancel);
                if(output.Length>0) log(output);
                objects.Add(obj);
            }
            // wasm32 MVP may emit memset / memcpy / memmove for ordinary C++.
            // Treat fallback symbols as a library so existing modules are unchanged.
            var memory = File.ReadAllBytes(Path.Combine(GuestWorkspace.Kit,"include","sly","detail","memory.c"));
            await Run(tools.Compiler,root,[..Flags(root,true),"-ivfsoverlay",GuestToolchain.Overlay,"-x","c","-c","-","-o","memory.o"],cancel,memory);
            var abi = info.Abi;
            log("Linking wasm32 · ABI " + abi);
            await Run(tools.Linker,root,[..LinkOptions[4..].Split(','),..objects,"--start-lib","memory.o","--end-lib","-o","main.wasm"],cancel);
            var wasm=Path.Combine(root,"main.wasm");
            if(new FileInfo(wasm).Length>8388608) throw new InvalidDataException("Guest exceeds 8 MiB.");
            byte[] binary=GuestShaders.Attach(project,info,File.ReadAllBytes(wasm));
            if (GuestShaders.Present(project)) log("GLSL · Studio Look · screen.vert + common.glsl + post.frag" +
                (project.Entries.ContainsKey(GuestShaders.Pipeline) ? " + pipeline.json (v2)" : ""));
            if (GuestShaderImages.Present(project))
                log("RGB8 · " + string.Join(" + ", GuestShaderImages.Paths.Where(project.Entries.ContainsKey)));
            try { log((await Run(tools.Validator,root,ValidatorFlags(info),cancel,binary)).Trim()); }
            catch (InvalidDataException) when (observeImports != null)
            {
                // Studio can explain a missing grant, but must never override the validator's rejection.
                try { observeImports(info, GuestModuleReport.Read(binary)); }
                catch (Exception issue) when (issue is InvalidDataException or ArgumentOutOfRangeException) { }
                throw;
            }
            var inspection=GuestModuleReport.Read(binary);
            if (GuestShaders.Present(project)) GuestModuleReport.CheckShaderPipeline(binary, info);
            observeImports?.Invoke(info, inspection);
            log(inspection.Summary);
            var assets=new Dictionary<string,byte[]>(StringComparer.Ordinal);
            foreach(string name in GuestBehavior.Assets(GuestBehavior.Kind(project),info.Id,GuestBehavior.Extended(project)))
                assets[name]=name==GuestVehicleLink.Body ? GuestVehicleLink.ForPackage(project,project.Entries[name]) : project.Entries[name];
            long privateBytes=0;
            foreach (var name in info.Assets) {
                if(!project.Entries.TryGetValue(name,out var bytes)) throw new InvalidDataException("Missing asset: "+name);
                GuestLibrary.CheckAsset(name,bytes);
                GuestLibrary.CheckAssetTotal(privateBytes+=bytes.Length);
                assets.Add(name,bytes);
            }
            if (project.Entries.ContainsKey(GuestVehicleLink.EditKey) && !assets.ContainsKey(GuestVehicleLink.Body))
                throw new InvalidDataException("This linked model requires a vehicle project.");
            project.Entries.TryGetValue(project.Cover,out var cover);
            if(cover!=null && !GuestLibrary.IsCover(cover)) {
                log("Launcher cover omitted. Use a PNG up to 4 MiB and 4096 pixels per side.");
                cover=null;
            }
            byte[] package=Pack(meta,binary,assets,levels,cover);
            string hash=GuestWorkspace.Hash(package);
            ws.CheckBuildInputs(project);
            cancel.ThrowIfCancellationRequested();
            string build=ws.Safe("build"),dist=ws.Safe("dist");
            Directory.CreateDirectory(build);
            Directory.CreateDirectory(dist);
            using var locked=new FileStream(ws.Safe("build/guest.lock"),FileMode.OpenOrCreate,FileAccess.ReadWrite,FileShare.None);
            var path=ws.Safe("dist/"+project.Manifest["id"]!.ToString()+".sly3mod");
            var module=ws.Safe("build/main.wasm");
            var report=JsonSerializer.SerializeToUtf8Bytes(new {
                toolchain=GuestToolchain.Name,abi,sha256=hash,module=GuestWorkspace.Hash(binary),
                sources=snapshot.Concat(project.Entries.Where(x => GuestShaderImages.IsImage(x.Key)))
                    .OrderBy(x => x.Key, StringComparer.Ordinal).ToDictionary(x=>x.Key,x=>GuestWorkspace.Hash(x.Value)),
                memorySupport=GuestWorkspace.Hash(memory),sdk=tools.Inputs["include/sly/sdk.h"],
                inputs=tools.Inputs,includePolicy="redirect-only",inspection,
                packagedFiles=assets.Concat(levels)
                    .ToDictionary(item=>item.Key,item=>GuestWorkspace.Hash(item.Value)),
                manifest=GuestWorkspace.Hash(meta)
            },new JsonSerializerOptions{WriteIndented=true});
            ws.CheckBuildInputs(project);
            cancel.ThrowIfCancellationRequested();
            Publish(ws,cancel,[(module,binary),(ws.Safe("build/build-report.json"),report),(path,package)]);
            return new(path,hash,module,abi,inspection,info.Permissions.Contains("world.read"),info.Dependencies.Length!=0,
                info.HasServices,info.ReadsEntities,info.UsesPanel,info.UsesMenu,info.UsesCamera,info.LevelParts.Length!=0,
                info.UiDraw,info.UiInput,info.GadgetRead,info.UsesCommands)
                { BuiltInfo=info, SeaLaunch=info.Launch=="sea", Atmospheres=info.Atmospheres };
        } finally { stage.Delete(true); }
    }

    // Publish the deployable archive last. Revert the module and its matching
    // report if another program locks the archive or publication is cancelled.
    private static void Publish(GuestWorkspace ws,CancellationToken cancel,(string path,byte[] content)[] outputs)
    {
        string suffix = "." + Guid.NewGuid().ToString("N");
        int published = 0;
        var backups = new string?[outputs.Length];
        static void Discard(string file)
        {
            try { File.Delete(file); }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException) { }
        }
        try
        {
            foreach(var (path,content) in outputs)
            {
                cancel.ThrowIfCancellationRequested();
                GuestWorkspace.Write(path+suffix+".ready",content,false);
            }
            ws.CheckDisk();
            foreach(var (path,_) in outputs)
            {
                cancel.ThrowIfCancellationRequested();
                string ready=path+suffix+".ready";
                if (File.Exists(path))
                {
                    string backup=path+suffix+".previous";
                    try { File.Replace(ready,path,backup); }
                    catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
                    {
                        throw new IOException($"Cannot publish {Path.GetFileName(path)}. {ex.Message}",ex);
                    }
                    backups[published]=backup;
                }
                else File.Move(ready,path);
                ++published;
            }
        }
        catch(Exception failure)
        {
            List<Exception> errors=[failure];
            while(published>0)
            {
                int i=--published;
                try
                {
                    if(backups[i] is { } backup) File.Move(backup,outputs[i].path,true);
                    else File.Delete(outputs[i].path);
                }
                catch(Exception recovery) { errors.Add(recovery); }
            }
            if(errors.Count>1)
                throw new AggregateException($"Build output recovery incomplete. Keep the {suffix}.previous files.",errors);
            throw;
        }
        finally
        {
            foreach(var (path,_) in outputs) Discard(path+suffix+".ready");
        }
        foreach(var backup in backups) if(backup!=null) Discard(backup);
    }

    // Only the allowlisted entries from this build may reach the isolated test profile.
    internal static void Stage(Result result,string directory)
    {
        if(result.RequiresLibrary) throw new InvalidDataException("This build requires explicit permission approval. Use library stage-test with the Mods folder and target region.");
        if(Directory.Exists(directory)) throw new IOException("Test staging folder already exists.");
        if(new FileInfo(result.Package).Length>GuestLibrary.OrdinaryPackageBytes) throw new InvalidDataException("Oversize guest package.");
        var bytes=File.ReadAllBytes(result.Package);
        if(GuestWorkspace.Hash(bytes)!=result.Sha256) throw new InvalidDataException("Package changed after build.");
        using var zip=new ZipArchive(new MemoryStream(bytes),ZipArchiveMode.Read);
        GuestBehavior.Stage(zip,directory,GuestBehavior.Read(zip,"mod.json",65536));
        foreach(string name in new[]{"mod.json",Module}) {
            var item=zip.GetEntry(name) ?? throw new InvalidDataException("Missing "+name);
            if(item.Length<=0 || item.Length>(name==Module ? 8388608 : 65536) || item.Length!=item.CompressedLength)
                throw new InvalidDataException("Invalid guest package entry.");
            using var input=item.Open();
            var body=new byte[(int)item.Length];
            input.ReadExactly(body);
            if(input.ReadByte()!=-1) throw new InvalidDataException("Guest package entry length mismatch.");
            string path=Path.Combine(directory,name);
            Directory.CreateDirectory(Path.GetDirectoryName(path)!);
            GuestWorkspace.Write(path,body,false);
        }
    }
}
