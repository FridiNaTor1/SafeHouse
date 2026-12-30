using System.IO;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace SlySdk.Native;
public partial class MainWindow
{
    private async Task SmokeActorV1(string output)
    {
        Run("language-en");
        Width=1510; Height=925;
        Run("home");
        await Dispatcher.InvokeAsync(() => UpdateLayout(), System.Windows.Threading.DispatcherPriority.ApplicationIdle);
        if (!WelcomeVersion.Text.StartsWith("v1.") || !SdkVersion.Text.EndsWith(WelcomeVersion.Text) ||
            WelcomeVersion.Text.Contains("alpha", StringComparison.OrdinalIgnoreCase))
            throw new InvalidDataException("Studio version mismatch " + SdkVersion.Text);
        await Capture(Path.Combine(output, "studio-en.png"));
        var game=installedGames.Single(g=>g.Region=="Europe");
        var world=game.Worlds.Single(g=>g.Code=="v_canal");
        installedGames=[game];
        UseInstallation(game);
        recoveryFolder=Path.Combine(output,"drafts");
        string PathFor(string name)=>Path.Combine(output,name);
        void Pass(string text)=>File.AppendAllText(PathFor("actor.txt"),text+Environment.NewLine);
        var fixture=Environment.GetEnvironmentVariable("SLY_ACTOR_FIXTURE") ?? throw new InvalidOperationException("Missing actor test fixture.");
        var pattern=GuestWorkspace.CreateStarter("Static Guard",author:"Studio test");
        pattern.Manifest["regions"]=new JsonArray(game.Region);
        if (!SafeHouseNativeWorldProject.Capture(pattern,game,world,fixture)) throw new InvalidDataException("Missing level parts.");
        var copy=PathFor("StaticGuard/StaticGuard.slyn");
        Open(GuestWorkspace.CreateRecovered(pattern,copy));
        var ws=guestWorkspace??throw new InvalidOperationException("No C++ project.");
        var one=new GuestActorScripts.Target(game.Region,4,56253,152318,true);
        var two=one with { Instance=152319 };
        var src=GuestActorScripts.PathFor(two);
        Show("worlds");
        var context = PathFor("context.png");
        OpenWorldSelection(world,$"wait:8;select:152319;frame;wait:35;selprint;shot:{PathFor("selected.png")};scenegesture:open;wait:40;shot:{context};scenegesture:script;wait:3");
        var session=nativeWorldSession ?? throw new InvalidOperationException("No live level.");
        try {
            await WaitForNativeWorld(session,()=>File.Exists(context),TimeSpan.FromSeconds(110));
            Pass($"Right click {SingleActor(session)} · {ReadNativeIndicator(session.Link("actor-status.txt"))}");
            for(int i=0;i<110 && sourcePath!=src;i++) await Task.Delay(100);
            if(sourcePath!=src || CodeEditor.IsReadOnly || !GuestActorScripts.IsAttached(project!,two) ||
                GuestActorScripts.IsAttached(project!,one) || !GuestActorScripts.IsHooked(project!))
                throw new InvalidOperationException($"Failed to open {src}, current={sourcePath}, {Status.Text} · {SingleActor(session)}.");
            Pass($"Editable and hooked {src}. Other instance untouched.");
            await Capture(PathFor("code.png"));
            var f5=Directory.CreateDirectory(PathFor("f5")).FullName;
            await SendPlaytestShortcut(f5);
            File.WriteAllText(PathFor("result-status.txt"),Status.Text);
            var pack=Directory.GetFiles(ws.Safe("dist"),"*.sly3mod").Single();
            var info=GuestLibrary.Inspect(pack);
            Pass($"{info.Id} · {info.Digest} · {info.LevelParts.Length} parts · {string.Join(", ",info.Permissions)}");
            var log=File.ReadAllText(Path.Combine(f5,"game.log"));
            if(!log.Contains("applied 2 level parts") || !log.Contains("Actor active: Europe level 4, OID 56253, instance 152319") ||
                log.Contains("Actor active: Europe level 4, OID 56253, instance 152318") || log.Contains("quarantined") ||
                !log.Contains("instance 152318 hp") || !log.Contains("instance 152319 hp") || !File.Exists(Path.Combine(f5,"flight.png")))
                throw new InvalidOperationException("Missing targeted callback with both native instances alive.");
            Pass("F5 confirmed both live guards and just the selected callback.");
            var saved=ProjectArchive.Load(copy);
            if(!GuestActorScripts.IsAttached(saved,two) || GuestActorScripts.IsAttached(saved,one) ||
                !GuestActorScripts.IsHooked(saved)) throw new InvalidDataException("Missing binding on reopen.");
            var code=saved.ReadText(src);
            if(!GuestActorScripts.Detach(saved,two) || GuestActorScripts.IsAttached(saved,two) || code!=saved.ReadText(src))
                throw new InvalidDataException("Disconnect changed source.");
            if(!GuestActorScripts.Attach(saved,two).Hooked || code!=saved.ReadText(src)) throw new InvalidDataException("Reattach changed source.");
            Pass("Reload, detach and reattach preserved the original code.");
        } finally {
            var closing=nativeWorldTask;
            StopNativeWorld();
            await closing.WaitAsync(TimeSpan.FromSeconds(20));
        }
    }
}
