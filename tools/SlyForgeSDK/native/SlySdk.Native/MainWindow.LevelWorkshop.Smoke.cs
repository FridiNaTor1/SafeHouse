using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeLevelV1(string output)
    {
        if (output.Contains(';') || Directory.EnumerateFileSystemEntries(output).Any())
            throw new InvalidOperationException("Use an empty evidence directory without a semicolon.");
        Run("language-en");
        Width=1440;
        Height=890;
        var game=installedGames.Single(g=>g.Region=="Europe") with { RuntimePath=null };
        var world=game.Worlds.Single(g=>g.Code=="v_canal");
        installedGames=[game];
        UseInstallation(game);
        StartProject("Level workshop","SlyForge",demo:false,includeSourceExamples:false);
        project!.UpdateMetadata(project.Name,project.Author,"1.0.0","Level workshop regression",null,"world");
        recoveryFolder=Path.Combine(output,"drafts");
        string PathFor(string file)=>Path.Combine(output,file);
        void Pass(string text)=>File.AppendAllText(PathFor("level-v1.txt"),text+Environment.NewLine);
        Run("worlds");
        var files=Directory.EnumerateFiles(Path.Combine(game.DataDirectory,"Worlds",world.Code),"Objects.bin",SearchOption.AllDirectories)
            .ToDictionary(f=>f,File.ReadAllBytes);
        var shot=PathFor("venice.png");
        OpenWorldSelection(world,$"create:56253;frame;wait:8;shot:{shot}");
        var session=nativeWorldSession??throw new InvalidOperationException("Missing level session.");
        var state=session.Scene;
        async Task Wait(Func<bool> test,int seconds=15)=>await WaitForNativeWorld(session,test,TimeSpan.FromSeconds(seconds));
        try
        {
            await Wait(()=>session.Ready && session.Dirty && File.Exists(shot) && state.Selection?.Details!=null &&
                state.Snapshot?.Epoch==state.Selection.Epoch,135);
            RequireSdkEditorWindow(session);
            OpenLevelWorkshop();
            var w=workshop??throw new InvalidOperationException("Missing level workshop.");
            IEnumerable<Control> Controls()=>w.Properties.Children.OfType<WrapPanel>().SelectMany(g=>g.Children.OfType<Control>()).Concat(w.FileTools.Children.OfType<Control>());
            async Task Press(string tag)
            {
                var b=Controls().OfType<Button>().SingleOrDefault(b=>Equals(b.Tag,tag));
                if (b?.IsEnabled!=true) throw new InvalidOperationException($"Missing or disabled {tag} on {state.Selection?.Primary} · {state.Selection?.Details}");
                b.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                await Wait(()=>!workshopBusy,34);
                if (w.Status.Foreground==(Brush)FindResource("Warning")) throw new InvalidOperationException($"{tag} · {w.Status.Text}");
                RefreshWorkshop();
            }
            async Task Select(LiveSceneObject row,int index)
            {
                w.Category.SelectedIndex=index;
                w.Query.Text=$"#{row.Id}";
                if (w.Rows.Items.Count!=1) throw new InvalidOperationException($"Filter {index} did not locate #{row.Id}.");
                bool switching=state.Selection?.Primary!=row.Id;
                if (switching && (w.Rows.SelectedIndex!=-1 || w.Properties.Children.OfType<WrapPanel>().Any()))
                    throw new InvalidOperationException("Stale details left active under the filter.");
                w.Rows.SelectedIndex=0;
                if (switching && (w.Properties.Children.OfType<TextBlock>().FirstOrDefault()?.Text!=row.Label ||
                    w.Properties.Children.OfType<WrapPanel>().Any()))
                    throw new InvalidOperationException("Selection exposed actions for a different object.");
                await Wait(()=>state.Selection?.Primary==row.Id && state.Selection.Epoch==state.Snapshot?.Epoch);
                RefreshWorkshop();
                if (w.Rows.SelectedItem is not LiveSceneObject ready || ready.Id!=row.Id ||
                    w.Properties.Children.OfType<TextBlock>().FirstOrDefault()?.Text!=row.Label)
                    throw new InvalidOperationException("Selected row and inspector must match.");
                Pass($"Selection #{row.Id} linked to {row.Label}. No stale controls.");
                w.Query.Clear();
            }
            async Task Capture(string language)
            {
                Run("language-"+language);
                await Wait(()=>ReadNativeIndicator(session.Link("ui-language.txt"))==language &&
                    workshopLanguage==language && workshopGraph==state.Snapshot && workshopSelection==state.Selection &&
                    state.Snapshot!.Objects.Any(r=>r.Kind==(language=="nl"?"Overig":"Other")));
                await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
                w.UpdateLayout();
                if (w.Rows.ActualHeight<85 || w.Scroll.ActualHeight<96 || w.Query.ActualWidth<105 ||
                    Controls().Any(c=>c.ActualWidth<=0 || c.ActualWidth>w.ActualWidth-32))
                    throw new InvalidOperationException("Clipped controls in level workshop.");
                CaptureValueForm(w,output,"level-"+language+".png");
            }
            var guard=state.Snapshot!.Objects.Single(o=>o.Workshop.HasFlag(LevelAbility.Guard) && o.Cls=="STEPGUARD" && o.Oid!=56253);
            await Select(guard,1);
            Pass($"Created {guard.Cls} {guard.Oid} from 56253. {state.Selection!.Details}");
            if (state.Selection.Details?.Health!=40) throw new InvalidOperationException("Missing initial health.");
            await Capture("en");
            Controls().OfType<TextBox>().Single(b=>Equals(b.Tag,"health")).Text="73";
            await Press("health");
            if (state.Selection.Details?.Health!=73) throw new InvalidOperationException("Health was not updated.");
            await Press("undo");
            await Wait(()=>state.Selection?.Details?.Health==40);
            RefreshWorkshop();
            await Press("redo");
            await Wait(()=>state.Selection?.Details?.Health==73);
            RefreshWorkshop();
            Pass("Native guard health 40 -> 73 -> 40 -> 73.");
            var initial=state.Selection!.Details!.Position![0];
            var inputs=Controls().OfType<TextBox>().Where(b=>b.Tag==null).ToArray();
            inputs[0].Text="12,5";
            await Press("move");
            if (Math.Abs(state.Selection!.Details!.Position![0]-initial-12.5)>0.01) throw new InvalidOperationException("Position was not updated.");
            Pass("Translated X by 12.5 cm.");
            w.Width=w.MinWidth;
            w.Height=Math.Max(w.MinHeight,670);
            w.FontSize=16;
            await Capture("nl");
            if (state.Selection.Details.Hostile!=null)
            {
                var old=state.Selection.Details.Hostile;
                await Press("hostile");
                if (state.Selection?.Details?.Hostile!=(old>0?0:1)) throw new InvalidOperationException("Hostility was not recorded.");
                Pass($"Always hostile {old} -> {state.Selection.Details.Hostile}.");
            }
            var objects=state.Snapshot!.Objects;
            Pass($"Native groups: AI {objects.Count(o=>o.Workshop.HasFlag(LevelAbility.Ai))}, use {objects.Count(o=>o.Workshop.HasFlag(LevelAbility.Use))}, collision {objects.Count(o=>o.Workshop.HasFlag(LevelAbility.Collision))}, editable collision {objects.Count(o=>o.Workshop.HasFlag(LevelAbility.EditableCollision))}.");
            if (objects.FirstOrDefault(o=>o.Workshop.HasFlag(LevelAbility.EditableCollision)) is { } prop)
            {
                await Select(prop,8);
                var solid=state.Selection!.Details!.Solid;
                await Press("collision");
                if (solid==null || state.Selection?.Details?.Solid!=!solid) throw new InvalidOperationException("Collision switch failed.");
                Pass($"Collision changed on {prop.Cls} {prop.Oid}.");
            }
            // The six use records share an OID. Duplicate only the newly placed guard's nested use,
            // selected by scene ID. The duplicate gets a fresh OID and its own task link.
            var liveGuard=state.Snapshot!.Objects.Single(o=>o.Oid==guard.Oid);
            var use=state.Snapshot.Objects.Single(o=>o.Parent==liveGuard.Id && o.Workshop.HasFlag(LevelAbility.Use));
            await Select(use,2);
            if (Controls().Any(b=>Equals(b.Tag,"link"))) throw new InvalidOperationException("Shared use permitted an ambiguous edit.");
            var epoch=state.Snapshot.Epoch;
            await Press("duplicate");
            await Wait(()=>state.Snapshot?.Epoch!=epoch && state.Selection?.Epoch==state.Snapshot?.Epoch && state.Selection?.Details?.Independent==true);
            RefreshWorkshop();
            var target=Controls().OfType<ComboBox>().Single(b=>Equals(b.Tag,"target"));
            target.SelectedItem=2064;
            if (target.SelectedItem is not 2064) throw new InvalidOperationException("Missing task 2064.");
            await Press("link");
            Pass($"Linked independent CARRYUSE to task 2064 with state Available. Shared use {use.Oid} was protected.");
            if (!await SaveNativeWorldEdits() || session.Dirty) throw new InvalidOperationException("Native save failed.");
            var path=PathFor("level-v1.slyn");
            WriteProject(path,false);
            var saved=SafeHouseNativeWorldProject.Read(ProjectArchive.Load(path),game,world).Single();
            if (saved.Parts.Count==0 || files.Count==0 || files.Any(p=>!p.Value.AsSpan().SequenceEqual(File.ReadAllBytes(p.Key))))
                throw new InvalidOperationException("Project was empty or original data was modified.");
            // EOPID 1170, two S32 CRefs of kind 6, task 2064, state 1.
            byte[] pattern=[0x92,4,6,0,0x10,8,0,0,6,0,1,0,0,0];
            if (!saved.Parts.Values.Any(bytes=>bytes.AsSpan().IndexOf(pattern)>=0))
                throw new InvalidOperationException("Missing interaction in the saved project.");
            Pass($"Reloaded .slyn with {saved.Parts.Count} level parts. {files.Count} original object files unchanged.");
        }
        finally
        {
            workshop?.Close();
            if (session==nativeWorldSession)
            {
                session.DiscardOnClose=true;
                var task=nativeWorldTask;
                StopNativeWorld();
                await task.WaitAsync(TimeSpan.FromSeconds(25));
            }
        }
    }
}
