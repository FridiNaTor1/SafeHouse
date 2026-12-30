using SlySdk.Native;
using System.Globalization;

try {
    if (args is ["shader-info", ..]) {
        Console.WriteLine(System.Text.Json.JsonSerializer.Serialize(ShaderProjectCli.Inspect(args)));
        return 0;
    }
    if (args is ["unpack", var archive, var unpackDestination]) {
        // Explicit snapshot recovery never reads or overwrites loose edits.
        var snapshot = ProjectArchive.Load(Path.GetFullPath(archive));
        Console.WriteLine(GuestWorkspace.CreateRecovered(snapshot, Path.GetFullPath(unpackDestination)));
        return 0;
    }
    if (args is ["sync", var workspaceFile]) {
        var file = Path.GetFullPath(workspaceFile);
        var project = ProjectArchive.Load(file);
        var workspace = GuestWorkspace.Load(project, file);
        workspace.Save(project, file);
        Console.WriteLine(file);
        return 0;
    }
    if (args is ["copy", var sourceProject, var newProject]) {
        var file = Path.GetFullPath(sourceProject);
        var project = ProjectArchive.Load(file);
        var workspace = GuestWorkspace.Load(project, file);
        var target = Path.GetFullPath(newProject);
        var relative = Path.GetRelativePath(workspace.Root, target);
        if (!Path.IsPathRooted(relative) && !relative.StartsWith(".." + Path.DirectorySeparatorChar, StringComparison.Ordinal))
            throw new InvalidDataException("Choose a new folder outside the source project.");
        // Snapshot the loose source files as well. A copy has its own recovery
        // identity but intentionally retains the mod ID and its dependencies.
        Console.WriteLine(GuestWorkspace.CreateRecovered(project, target));
        return 0;
    }
    if (args is ["model-header", _] or ["model-header", _, _, _] or ["model-header", _, _, _, "--include"]) {
        var file = Path.GetFullPath(args[1]);
        var project = ProjectArchive.Load(file);
        var workspace = GuestWorkspace.Load(project, file);
        var models = project.Entries.Keys.Where(path => path.EndsWith(".glb", StringComparison.OrdinalIgnoreCase))
            .Order(StringComparer.Ordinal).ToArray();
        if (args.Length == 2) {
            Console.WriteLine(System.Text.Json.JsonSerializer.Serialize(models));
            return 0;
        }
        var model = args[2].Replace('\\', '/');
        if (!models.Contains(model, StringComparer.Ordinal))
            throw new InvalidDataException("Choose a GLB in this project. List the available paths with model-header <file.slyn>.");
        var bindings = ModelBindings.Generate(project.Entries[model], "project:" + model, args[3]);
        if (args.Length == 5 && !project.Entries.ContainsKey(ModelBindings.Main))
            throw new InvalidDataException("C++ model bindings require src/main.cpp for --include.");
        bindings.Apply(project, args.Length == 5);
        workspace.Save(project, file);
        Console.WriteLine(System.Text.Json.JsonSerializer.Serialize(new {
            path = bindings.PathInProject, bindings.Scope, bindings.Nodes, bindings.Joints,
            bindings.Attachments, bindings.Clips, bindings.Example
        }));
        return 0;
    }
    if (args is ["doctor"]) {
        using var cts = new CancellationTokenSource();
        Console.CancelKeyPress += (_, e) => { e.Cancel = true; cts.Cancel(); };
        var report = await GuestDoctor.Check(cts.Token);
        Console.WriteLine(System.Text.Json.JsonSerializer.Serialize(report,new System.Text.Json.JsonSerializerOptions { WriteIndented=true }));
        return 0;
    }
    if (args is ["discover"]) {
        Console.WriteLine(System.Text.Json.JsonSerializer.Serialize(new { pids = DevClient.Discover() }));
        return 0;
    }
    if (args is ["debug" or "capture" or "profile.capture", ..]) {
        if (args.Length < 3 || !int.TryParse(args[1], NumberStyles.None, CultureInfo.InvariantCulture, out int targetPid) ||
            targetPid <= 0 || (args[0] != "debug" && args.Length != 3)) {
            Console.Error.WriteLine("SlyForge.Cli debug <pid> <mod-id> [pause|inspect|into|over|out|resume|break=main.cpp:25 ...]");
            Console.Error.WriteLine("SlyForge.Cli capture <pid> <frames 1-120>");
            return 2;
        }
        using var cts = new CancellationTokenSource();
        Console.CancelKeyPress += (_, e) => { e.Cancel = true; cts.Cancel(); };
        object report = args[0] == "debug"
            ? await DevClient.DebugAsync(targetPid, args[2], args[3..], cts.Token)
            : await DevClient.CaptureAsync(targetPid, int.TryParse(args[2], NumberStyles.None,
                CultureInfo.InvariantCulture, out int frames) ? frames : 0, cts.Token);
        Console.WriteLine(System.Text.Json.JsonSerializer.Serialize(report, System.Text.Json.JsonSerializerOptions.Web));
        return 0;
    }
    if (args is ["events", ..]) {
        ulong cursor = 0;
        if (args.Length is not (2 or 4) ||
            !int.TryParse(args[1], NumberStyles.None, CultureInfo.InvariantCulture, out int targetPid) || targetPid <= 0 ||
            (args.Length == 4 && (!DevClient.ValidHandle(args[2]) ||
                !ulong.TryParse(args[3], NumberStyles.None, CultureInfo.InvariantCulture, out cursor)))) {
            Console.Error.WriteLine("SlyForge.Cli events <pid> [<stream> <cursor>]   Use stream and next from the previous page.");
            return 2;
        }
        using var cts = new CancellationTokenSource();
        Console.CancelKeyPress += (_, e) => { e.Cancel = true; cts.Cancel(); };
        var page = await DevClient.EventsAsync(targetPid, args.Length == 4 ? args[2] : null, cursor, cts.Token);
        Console.WriteLine(System.Text.Json.JsonSerializer.Serialize(page, System.Text.Json.JsonSerializerOptions.Web));
        return 0;
    }
    if (args is ["reload", ..]) {
        if (args.Length != 6 ||
            !int.TryParse(args[1], NumberStyles.None, CultureInfo.InvariantCulture, out int targetPid) || targetPid <= 0 ||
            args[5] is not ("Europe" or "USA") || args[4].Length != 64 || !args[4].All(char.IsAsciiHexDigitUpper)) {
            Console.Error.WriteLine("SlyForge.Cli reload <pid> <initial-test-library> <package.sly3mod> <approved-digest> <Europe|USA>   Review the Digest from library inspect. Requires --dev-inspect --dev-reload.");
            return 2;
        }
        using var cts = new CancellationTokenSource();
        Console.CancelKeyPress += (_, e) => { e.Cancel = true; cts.Cancel(); };
        var reply = await GuestReload.ReloadAsync(targetPid, args[2], Path.GetFullPath(args[3]), args[4], args[5], cts.Token);
        Console.WriteLine(System.Text.Json.JsonSerializer.Serialize(reply, System.Text.Json.JsonSerializerOptions.Web));
        return reply.Applied ? 0 : 1;
    }
    if (args is ["camera-preview", ..]) {
        int seconds = DevClient.PreviewSeconds;
        if (args.Length is not (3 or 4) ||
            !int.TryParse(args[1], NumberStyles.None, CultureInfo.InvariantCulture, out int targetPid) || targetPid <= 0 ||
            !float.TryParse(args[2], NumberStyles.AllowDecimalPoint, CultureInfo.InvariantCulture, out float fovY) ||
            !float.IsFinite(fovY) || fovY is < 20 or > 110 ||
            (args.Length == 4 && (!int.TryParse(args[3], NumberStyles.None, CultureInfo.InvariantCulture, out seconds)
                || seconds is < 1 or > DevClient.PreviewSeconds))) {
            Console.Error.WriteLine("SlyForge.Cli camera-preview <pid> <fovY 20–110> [seconds 1–8]   Requires --dev-inspect --dev-edit.");
            return 2;
        }
        using var reset = new CancellationTokenSource();
        Console.CancelKeyPress += (_, e) => { e.Cancel = true; reset.Cancel(); };
        Console.Error.WriteLine($"Requesting a {seconds} s camera preview. Press Ctrl+C to reset early.");
        await DevClient.PreviewCameraAsync(targetPid, fovY, seconds, reset.Token);
        Console.WriteLine(System.Text.Json.JsonSerializer.Serialize(new { pid = targetPid, fovY, reset = true }));
        return 0;
    }
    if (args is ["inspect" or "profile", ..]) {
        if (args.Length != 2 || !int.TryParse(args[1], NumberStyles.None, CultureInfo.InvariantCulture, out int pid) || pid <= 0) {
            Console.Error.WriteLine($"SlyForge.Cli {args[0]} <pid>   Requires --dev-inspect.");
            return 2;
        }
        using var cts = new CancellationTokenSource();
        Console.CancelKeyPress += (_, e) => { e.Cancel = true; cts.Cancel(); };
        object runtime = args[0] == "profile" ? await DevClient.ProfileAsync(pid, cts.Token)
            : await DevClient.InspectAsync(pid, cts.Token);
        Console.WriteLine(System.Text.Json.JsonSerializer.Serialize(runtime, System.Text.Json.JsonSerializerOptions.Web));
        return 0;
    }
    if(args is ["library",..] || args is [var method,..] && method.StartsWith("package.",StringComparison.Ordinal)) {
        var command=args[0]=="library" ? args[1..] : args;
        object? response=command switch {
            ["inspect", var file] => GuestLibrary.Inspect(Path.GetFullPath(file)),
            ["inspect", var file, var root] => GuestLibrary.Validate(root,Path.GetFullPath(file)),
            ["package.validate", var root, var file] => GuestLibrary.Validate(root,Path.GetFullPath(file)),
            ["list", var root] => GuestLibrary.List(root),
            ["install" or "package.install", var root, var file, var digest] => GuestLibrary.Install(root,Path.GetFullPath(file),digest),
            ["install" or "package.install", var root, var file, var digest, "--replace-legacy", var review] =>
                GuestLibrary.Install(root,Path.GetFullPath(file),digest,review),
            ["enable" or "package.enable", var root, var id, var digest] => GuestLibrary.Enable(root,id,digest),
            ["rollback" or "package.rollback", var root, var id, var digest] => GuestLibrary.Rollback(root,id,digest),
            ["remove" or "package.remove", var root, var id, var digest] => GuestLibrary.Remove(root,id,digest),
            ["stage-enabled", var root, var edition, var destination] => GuestLibrary.StageEnabled(root,edition,destination),
            _ => null
        };
        if(command is ["disable" or "package.disable",var folder,var mod]) {
            GuestLibrary.Disable(folder,mod);
            response=new { Id=mod, Enabled=false };
        }
        if(command is ["stage-test",var library,var package,var stamp,var region,var output]) {
            GuestLibrary.StageTest(library,Path.GetFullPath(package),stamp,region,output);
            response=new { Folder=output, Region=region };
        }
        if(response==null) {
            Console.Error.WriteLine("""
                SlyForge.Cli package.validate <absolute-mods-root> <archive>
                SlyForge.Cli package.install <root> <archive> <digest> [--replace-legacy <ReplacesLegacy.ReviewCode>]
                SlyForge.Cli package.enable <root> <id> <digest>
                SlyForge.Cli package.disable <root> <id>
                SlyForge.Cli package.rollback <root> <id> <current-digest>
                SlyForge.Cli package.remove <root> <id> <current-digest>
                Review the digest and permissions before enabling. Use library list to review installed packages.
                SlyForge.Cli library inspect <archive> [root] | list <absolute-mods-root>
                SlyForge.Cli library install|enable|disable|rollback|remove <same arguments as package.*>
                SlyForge.Cli library stage-test <root> <archive> <digest> <Europe|USA> <new-absolute-mods-root>
                SlyForge.Cli library stage-enabled <root> <Europe|USA> <new-absolute-mods-root>
                """);
            return 2;
        }
        Console.WriteLine(System.Text.Json.JsonSerializer.Serialize(response));
        return 0;
    }
    if(args is ["--version"]) {
        Console.WriteLine("SlyForge guest tools · ABI 0.1 · WASI SDK 35 · development");
        return 0;
    }
    if(args is ["sample", "camera", var cameraFile]) {
        Console.WriteLine(GuestWorkspace.Create(Path.GetFullPath(cameraFile), speedCamera:true));
        return 0;
    }
    if(args is ["sample", "ui-workshop", var uiFile]) {
        Console.WriteLine(GuestWorkspace.Create(Path.GetFullPath(uiFile), uiWorkshop:true));
        return 0;
    }
    if(args is ["sample", "dashboard", var source, var folderName]) {
        var pair=GuestDashboard.Create(Path.GetFullPath(folderName),source);
        Console.WriteLine(pair.Provider);
        Console.WriteLine(pair.Consumer);
        return 0;
    }
    if(args is ["sample", "jetpack" or "coupe", var original, var dest]) {
        Console.WriteLine(GuestWorkspace.Create(Path.GetFullPath(dest),args[1],original));
        return 0;
    }
    if(args is ["new","ability" or "vehicle",var assets,var projectFile, .. var options]) {
        string? icon=null, category=null;
        for(int i=0; i<options.Length; i+=2) {
            if(args[1]!="vehicle" || i+1==options.Length || options[i+1].StartsWith("--",StringComparison.Ordinal))
                throw new ArgumentException("Only a new vehicle accepts --icon <shape> and --category <label>.");
            if(options[i]=="--icon" && icon==null) icon=options[i+1];
            else if(options[i]=="--category" && category==null) category=options[i+1];
            else throw new ArgumentException("Use each vehicle option at most once. Available options are --icon and --category.");
        }
        var garage=options.Length>0 ? new GuestGarage(icon ?? "Car",category) : null;
        Console.WriteLine(GuestWorkspace.Create(Path.GetFullPath(projectFile),
            args[1]=="ability" ? "jetpack" : "coupe",assets,deriveIdentity:true,garage:garage));
        return 0;
    }
    if(args is ["new","c",var cFile]) {
        Console.WriteLine(GuestWorkspace.CreateC(Path.GetFullPath(cFile)));
        return 0;
    }
    if(args is ["new",var editionName,"--region","Europe" or "USA"]) {
        var file=Path.GetFullPath(editionName);
        var starter=GuestWorkspace.CreateStarter(Path.GetFileNameWithoutExtension(file));
        starter.Manifest["regions"]=new System.Text.Json.Nodes.JsonArray(args[3]);
        Console.WriteLine(GuestWorkspace.CreateRecovered(starter,file));
        return 0;
    }
    if(args is ["new",var name]) {
        Console.WriteLine(GuestWorkspace.Create(Path.GetFullPath(name)));
        return 0;
    }
    if(args is ["build",_] or ["build",_,"--stage-test",_]) {
        string file=Path.GetFullPath(args[1]);
        var project=ProjectArchive.Load(file);
        var workspace=GuestWorkspace.Load(project,file);
        using var cts=new CancellationTokenSource();
        Console.CancelKeyPress+=(_,e)=>{e.Cancel=true; cts.Cancel();};
        var result=await GuestBuild.Build(workspace,project,cts.Token,Console.WriteLine);
        Console.WriteLine(result.Package+" SHA256 "+result.Sha256);
        if(args.Length==4) GuestBuild.Stage(result,Path.GetFullPath(args[3]));
        return 0;
    }
    Console.Error.WriteLine("SlyForge.Cli doctor | --version | unpack <snapshot.slyn> <new-folder>/Mod.slyn | sync <project.slyn> | copy <source.slyn> <new-folder>/Mod.slyn | model-header <file.slyn> [<project.glb> <name> [--include]] | new <new-folder>/Mod.slyn [--region Europe|USA] | new c <new-folder>/Mod.slyn | new ability|vehicle <original-jetpack-or-coupe.sly3mod> <new-folder>/MyMod.slyn (vehicle options [--icon car|ship|bike|plane|helicopter|rocket] [--category <label>]) | build <file.slyn> [--stage-test <new-folder>] | discover | inspect <pid> | profile <pid> | capture <pid> <frames> | debug <pid> <mod-id> [actions...] | events <pid> [<stream> <cursor>] | camera-preview <pid> <fovY> [seconds] | reload <pid> <initial-test-library> <package.sly3mod> <approved-digest> <Europe|USA> | sample camera <new-folder>/SpeedCamera.slyn | sample ui-workshop <new-folder>/Workshop.slyn | sample dashboard <original-jetpack.sly3mod> <new-folder> | library");
    Console.Error.WriteLine("SlyForge.Cli " + ShaderProjectCli.Usage);
    return 2;
} catch(Exception e) {
    Console.Error.WriteLine(e.Message);
    return 1;
}
