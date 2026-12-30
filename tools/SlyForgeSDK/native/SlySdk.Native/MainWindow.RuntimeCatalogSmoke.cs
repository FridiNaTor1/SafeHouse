using System.IO;
using System.Text.Json.Nodes;
using System.Windows.Threading;

namespace SlySdk.Native;
public partial class MainWindow
{
    private async Task SmokeRuntimeCatalog(string output)
    {
        var path = GuestWorkspace.Create(Path.Combine(output, "Level test", "Portals.slyn"));
        Open(path);
        if (!IsGuestProject || project == null || SdkHeaders.All.Count()!=33)
            throw new InvalidOperationException("Missing project or headers.");
        foreach (var header in SdkHeaders.All) _ = SdkHeaders.Read(header);
        var all = GameApiCatalog.Create(true);
        if (all.Count(x=>x.Area==GameApiCatalog.Language.Guest)!=204 ||
            all.Count(x=>x.Area==GameApiCatalog.Language.Dev)!=28 ||
            all.Count(x=>x.Area==GameApiCatalog.Language.Cli)!=6 ||
            all.Any(x=>x.Area==GameApiCatalog.Language.Planned))
            throw new InvalidOperationException("Catalog not synchronized.");
        var doc = JsonNode.Parse(project.ReadText(GuestWorkspace.Manifest))!.AsObject();
        foreach(var key in new[]{"player.read","entity.read","level.write","physics.write","player.write"})
            doc["permissions"]!.AsArray().Add(key);
        OpenText(GuestWorkspace.Manifest);
        CodeEditor.Document.Replace(0, CodeEditor.Document.TextLength, doc.ToJsonString());
        OpenText("src/main.cpp");
        var code = File.ReadAllText(Path.Combine(AppContext.BaseDirectory, "Samples", "sdk", "Levels.md"))
            .ReplaceLineEndings("\n").Split("```cpp\n")[1].Split("```")[0];
        CodeEditor.Document.Replace(0, CodeEditor.Document.TextLength, code);
        WriteProject(path, false);
        Open(path);
        var api = GameApiCatalog.ForMod(project!,all.ToArray(),true);
        if(!api.Any(x=>x.Name=="level.enter") || api.Any(x=>x.Name=="terrain.applyPatch"))
            throw new InvalidOperationException("Unexpected capabilities.");
        var built=await BuildActiveGuest() ?? throw new InvalidOperationException("Portal build failed");
        var info=GuestLibrary.Inspect(built.Package);
        if(!info.Permissions.Contains("level.write") || info.Permissions.Contains("terrain.write"))
            throw new InvalidOperationException("Package permission mismatch.");
        foreach (var lang in new[] {"en","nl"})
        {
            Run("language-"+lang);
            OpenHelpChapter("Runtime");
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            if(current!="docs" || helpChapter!="Runtime" || !HelpSource("Runtime").Contains("sly/level.h"))
                throw new InvalidOperationException("Missing help");
            await Capture(Path.Combine(output, "runtime-"+lang+".png"));
        }
        File.WriteAllText(Path.Combine(output,"catalog-pass.txt"),"33 headers, 204 WASM entries, 28 IPC, 6 CLI, level package "+built.Sha256+"\n"+built.Package);
    }
}
