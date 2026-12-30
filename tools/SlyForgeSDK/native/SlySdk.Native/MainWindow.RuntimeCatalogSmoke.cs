using System.IO;
using System.Text.Json.Nodes;
using System.Windows.Threading;

namespace SlySdk.Native;
public partial class MainWindow
{
    private async Task SmokeRuntimeCatalog(string output)
    {
        var guide = Path.Combine(AppContext.BaseDirectory, "Samples", "sdk", "Levels.md");
        if (!File.Exists(guide)) throw new FileNotFoundException("Missing two-zone SDK example.", guide);
        var headers = SdkHeaders.All.ToHashSet(StringComparer.Ordinal);
        int detail = headers.Count(h => h.Contains("/detail/", StringComparison.Ordinal));
        var all = GameApiCatalog.Create(true).ToArray();
        var guest = all.Where(x => x.Area == GameApiCatalog.Language.Guest).ToArray();
        int ipc = all.Count(x => x.Area == GameApiCatalog.Language.Dev);
        int cli = all.Count(x => x.Area == GameApiCatalog.Language.Cli);
        var counts = $"{headers.Count} headers ({detail} detail), {guest.Length} WASM entries, {ipc} IPC, {cli} CLI";
        if (headers.Count != 36 || detail != 2 || guest.Length != 204 || ipc != 28 || cli != 6 ||
            all.Any(x => x.Area == GameApiCatalog.Language.Planned))
            throw new InvalidOperationException("Unexpected SDK inventory. Found " + counts);
        foreach (var header in headers) _ = SdkHeaders.Read(header);
        // The voyage headers are part of the full kit, with no separate rows in the API catalog.
        foreach (var file in guest.Select(x => x.SdkHeader).Concat(new[] { "atlas.h", "plot.h", "ship.h" }).Distinct())
            if (file == null || !headers.Contains(SdkHeaders.Prefix + "sly/" + file))
                throw new InvalidOperationException("Missing SDK declaration for " + (file ?? "(unlinked API)"));

        var starter = CreateEmptyGuest("Portals", "SlyForge");
        var path = GuestWorkspace.CreateRecovered(starter, Path.Combine(output, "Level test", "Portals.slyn"));
        Open(path);
        if (!IsGuestProject || project == null || project.Entries.ContainsKey("src/message.cpp"))
            throw new InvalidOperationException("Expected a blank C++ project.");
        var hint = ApiContext(guest.First(x => x.Name == "sly_hud_set_message"));
        if (hint.Contains("src/message.cpp") || !hint.Contains("hud.write") || !hint.Contains("<sly/sdk.h>"))
            throw new InvalidOperationException("HUD hint does not apply to the current project.");
        var doc = JsonNode.Parse(project.ReadText(GuestWorkspace.Manifest))!.AsObject();
        string[] initial = ["runtime.basic", "hud.write"];
        string[] travel = ["player.read", "entity.read", "level.write", "physics.write", "player.write"];
        if (!GuestLibrary.ReadPermissions(doc).SequenceEqual(initial) ||
            GameApiCatalog.ForMod(project, all, true).Any(x => x.Name == "level.enter"))
            throw new InvalidOperationException("Unexpected permissions before adding portal travel.");
        foreach (var key in travel) doc["permissions"]!.AsArray().Add(key);
        OpenText(GuestWorkspace.Manifest);
        CodeEditor.Document.Replace(0, CodeEditor.Document.TextLength, doc.ToJsonString());
        OpenText("src/main.cpp");
        var code = File.ReadAllText(guide)
            .ReplaceLineEndings("\n").Split("```cpp\n")[1].Split("```")[0];
        CodeEditor.Document.Replace(0, CodeEditor.Document.TextLength, code);
        WriteProject(path, false);
        Open(path);
        var api = GameApiCatalog.ForMod(project!, all, true).Select(x => x.Name).ToHashSet(StringComparer.Ordinal);
        if (!api.IsSupersetOf(new[] { "level.register", "level.enter", "level.usePortal", "level.exit", "command.getResult" }) ||
            api.Contains("terrain.applyPatch") || api.Contains("level.setCheckpoint"))
            throw new InvalidOperationException("Unexpected portal, terrain or checkpoint capabilities.");
        var built=await BuildActiveGuest() ?? throw new InvalidOperationException("Portal build failed");
        var info=GuestLibrary.Inspect(built.Package);
        if (info.Enabled || !info.Permissions.SequenceEqual(initial.Concat(travel)))
            throw new InvalidOperationException("Expected an inactive portal package. Found " + string.Join(", ", info.Permissions));
        foreach (var lang in new[] {"en","nl"})
        {
            Run("language-"+lang);
            OpenHelpChapter("Runtime");
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            var text = HelpSource("Runtime");
            if (current != "docs" || helpChapter != "Runtime" ||
                !travel.Concat(new[] { "sly/level.h", "level.enter", "Samples/sdk/Levels.md" }).All(text.Contains))
                throw new InvalidOperationException("Incomplete portal guide for " + lang);
            await Capture(Path.Combine(output, "runtime-"+lang+".png"));
        }
        await SmokeHandbook(output);
        File.WriteAllText(Path.Combine(output, "catalog-pass.txt"), counts + ", level package " + built.Sha256 +
            "\n" + built.Package + "\nRequested permissions " + string.Join(", ", info.Permissions));
    }
}
