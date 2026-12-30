using System.Globalization;
using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Media;

namespace SlySdk.Native;

public partial class MainWindow
{
    private void DrawWorkshopProperties(LevelWorkshop w)
    {
        w.Properties.Children.Clear();
        w.Scroll.ScrollToHome();
        void Line(string text,bool heading=false)
        {
            w.Properties.Children.Add(new TextBlock
            {
                Text=text, TextWrapping=TextWrapping.Wrap, Foreground=(Brush)FindResource(heading?"Text":"Muted"),
                FontWeight=heading?FontWeights.SemiBold:FontWeights.Normal,
                FontSize=heading?w.FontSize+1:w.FontSize, Margin=new Thickness(0,heading?5:0,0,6)
            });
        }
        WrapPanel Group()
        {
            var group=new WrapPanel();
            w.Properties.Children.Add(group);
            return group;
        }
        TextBox Input(WrapPanel group,string label,string value,int width)
        {
            group.Children.Add(new TextBlock { Text=label, VerticalAlignment=VerticalAlignment.Center, Margin=new Thickness(0,0,5,5) });
            var box=new TextBox { Text=value, Width=width, MaxLength=11, VerticalContentAlignment=VerticalAlignment.Center,
                Margin=new Thickness(0,0,9,5), ToolTip=label };
            AutomationProperties.SetName(box,label);
            group.Children.Add(box);
            return box;
        }
        if (CurrentWorkshop() is not { } session || workshopGraph is not { } graph)
        {
            Line(T("Bewerk een bestaand level","Edit an existing level"),true);
            Line(T("Open een level, zoek een object of klik erop in de 3D-weergave. Wijzigingen worden in je project opgeslagen.",
                "Open a level and find an object or click it in 3D. Changes are saved in your project."));
            return;
        }
        if (workshopRequest is { } request)
        {
            Line(session.Scene.Objects.GetValueOrDefault(request.Id)?.Label ?? $"#{request.Id}", true);
            Line(T("Eigenschappen laden…","Loading properties…"));
            return;
        }
        var sel=workshopSelection;
        var info=sel?.Details;
        var row=session.Scene.Objects.GetValueOrDefault(sel?.Primary??0);
        if (row!=null && sel?.Ids.Length==1 && w.Rows.SelectedItem is not LiveSceneObject)
        {
            Line(T("Selectie buiten filter","Selection filtered out"),true);
            Line(T("Kies een resultaat of wis de filters om de huidige 3D-selectie te bewerken.",
                "Choose a result or clear the filters to edit the current 3D selection."));
            return;
        }
        bool hasModule=graph.Objects.FirstOrDefault()?.Workshop.HasFlag(LevelAbility.Workshop)==true;
        bool StillSelected()=>workshopRequest==null && CurrentWorkshop()==session &&
            graph==workshopGraph && sel==session.Scene.Selection &&
            (row==null || w.Rows.SelectedItem is LiveSceneObject active && active.Id==row.Id);
        void Scene(string command)
        {
            if (StillSelected() && row!=null) QueueSceneCommand(session,row.Id,command);
        }
        void Send(string command)
        {
            if (StillSelected()) _=ApplyWorkshop(session,graph,sel,command);
        }
        void Native(string action)
        {
            if (CurrentWorkshop()!=session) return;
            if (current!="worlds") Show("worlds");
            if (!LiveWorldVisible) ShowNativeWorldTab();
            RunNativeWorldTool(session,action);
        }
        if (row==null || sel?.Ids.Length!=1)
        {
            Line(row==null?T("Selecteer een object","Select an object"):
                T("Meerdere objecten geselecteerd","Multiple objects selected"),true);
            Line(T("Kies één object in de lijst of in 3D om de eigenschappen te zien. Je kunt ook een object plaatsen.",
                "Select one object in the list or in 3D to view its properties. You can also place a new object."));
        }
        else
        {
            bool Has(LevelAbility flag)=>(row.Workshop&flag)!=0;
            Line(row.Label,true);
            Line($"{row.Cls}  ·  OID {row.Oid}  ·  #{row.Id}  ·  {row.Group}");
            var focus=Group();
            if (hasModule) Tool(focus,"inspect",T("Bewerk in 3D","Edit in 3D"),()=>Send("inspect"),true);
            else Tool(focus,"frame",T("Toon in 3D","Frame in 3D"),()=>Scene("frame"),true);
            if (Has(LevelAbility.Movable) || Has(LevelAbility.Use))
                Tool(focus,"duplicate",T("Dupliceer","Duplicate"),()=>Scene("duplicate"));
            if (row.MeshEditable) Tool(focus,"asset",T("Open model","Open model"),()=>Scene("edit-model"));
            if (Has(LevelAbility.Light)) Tool(focus,"lights",T("Licht","Light"),()=>Native("world-lighting"));
            if (Has(LevelAbility.Water)) Tool(focus,"water",T("Stroming","Water flow"),()=>Native("world-water"));
            if (Has(LevelAbility.Proxy))
            {
                Line(T("Gedeelde plaatsing. Verplaatsen geldt voor de hele groep. Maak de groep uniek om eigen eigenschappen in te stellen.",
                    "Shared placement. Moving affects this group. Make the group unique to edit its properties separately."));
                Tool(Group(),"unique",T("Maak groep uniek","Make group unique"),()=>Send("unique"));
            }
            if (info is { Independent:true } && Has(LevelAbility.Guard))
            {
                Line(T("Bewaker en AI","Guard and AI"),true);
                if (info.Health is int hp)
                {
                    var fields=Group();
                    var health=Input(fields,T("Max. leven","Max health"),hp<0?"":hp.ToString(CultureInfo.InvariantCulture),72);
                    health.Tag="health";
                    Tool(fields,"health",T("Toepassen","Apply"),()=>
                    {
                        if (!int.TryParse(health.Text,out int n) || n is <1 or >9999)
                        { w.Status.Text=T("Vul 1 tot 9999 in.","Enter 1 to 9999."); health.Focus(); return; }
                        Send(FormattableString.Invariant($"health {n}"));
                    });
                }
                var actions=Group();
                void Toggle(string key,string name,int? value)
                {
                    if (value==null) return;
                    var state=value<0?T("standaard","default"):value==0?T("uit","off"):T("aan","on");
                    Tool(actions,key,$"{name} · {state}",()=>Send(key+(value>0?" 0":" 1")));
                }
                Toggle("hostile",T("Altijd vijandig","Always hostile"),info.Hostile);
                Toggle("recover",T("Herstel na val","Recover after fall"),info.Recover);
            }
            if (Has(LevelAbility.Collision))
            {
                if (info?.Solid is bool solid)
                {
                    var collision=Group();
                    Tool(collision,"collision",solid?T("Botsing uitschakelen","Disable collision"):T("Botsing inschakelen","Enable collision"),
                        ()=>Send("collision"));
                }
                else Line(T("Botsingsvorm aanwezig. Alleen zelfstandige voorwerpen met één vorm hebben een schakelaar.",
                    "Collision present. Only independent props with one shape have a toggle."));
            }
            if ((Has(LevelAbility.Use) || Has(LevelAbility.Guard)) && !Has(LevelAbility.Proxy) && info?.Independent!=true)
                Line(T("Dit object heeft geen eigen opgeslagen nummer. Kies een zelfstandig exemplaar om de eigenschappen te wijzigen.",
                    "This object has no unique stored ID. Choose an independent copy to edit its properties."));
            if (Has(LevelAbility.Use) && info?.Independent==true)
            {
                Line(T("Taak bij gebruik","Task on interaction"),true);
                var actions=Group();
                var tasks=graph.Objects.Where(o=>o.Workshop.HasFlag(LevelAbility.Task)).GroupBy(o=>o.Oid)
                    .Where(g=>g.Count()==1).Select(g=>g.First()).OrderBy(o=>o.Oid).ToArray();
                var task=new ComboBox { Width=108, Tag="target", IsEditable=false, ItemsSource=tasks.Select(o=>o.Oid).ToArray(),
                    Margin=new Thickness(0,0,5,5), ToolTip=T("Taaknummer (OID)","Task ID (OID)") };
                var state=new ComboBox { Width=150, Margin=new Thickness(0,0,5,5), ItemsSource=new[]{
                    T("Vergrendeld","Locked"), T("Beschikbaar","Available"), T("Voltooid","Done"),
                    T("Afgesloten","Done and closed"), T("Activeer","Activate"), T("Deactiveer","Deactivate")},SelectedIndex=1 };
                AutomationProperties.SetName(task,(string)task.ToolTip);
                AutomationProperties.SetName(state,T("Nieuwe taakstatus","New task state"));
                actions.Children.Add(task);
                actions.Children.Add(state);
                var link=Tool(actions,"link",T("Koppel","Link"),()=>
                {
                    if (task.SelectedItem is int oid) Send(FormattableString.Invariant($"link {oid} {state.SelectedIndex}"));
                });
                link.IsEnabled=false;
                task.SelectionChanged+=(_,_)=>link.IsEnabled=task.SelectedItem!=null;
                Line(T("Kies een taaknummer en de nieuwe status. Maximaal vier koppelingen per schakelaar.",
                    "Choose a task ID and its new state. Each switch can have up to four links."));
            }
            if (info?.Position is [var x,var y,var z])
            {
                Line(T("Verplaatsing in cm","Offset in cm"),true);
                Line($"X {x:0.##}     Y {y:0.##}     Z {z:0.##}");
                var fields=Group();
                var boxes="XYZ".Select(axis=>Input(fields,axis.ToString(),"0",79)).ToArray();
                var moves=Group();
                Tool(moves,"move",T("Verplaats","Move"),()=>
                {
                    var values=new float[3];
                    for (int i=0;i<3;i++)
                    {
                        if (!float.TryParse(boxes[i].Text.Replace(',','.'),NumberStyles.Float,CultureInfo.InvariantCulture,out values[i])
                            || !float.IsFinite(values[i]) || Math.Abs(values[i])>1000000)
                        {
                            boxes[i].Focus();
                            w.Status.Text=T("Vul een geldig getal in.","Enter a valid number.");
                            return;
                        }
                    }
                    Send(FormattableString.Invariant($"move {values[0]:R} {values[1]:R} {values[2]:R}"));
                });
                Tool(moves,"ground",T("Plaats op de grond","Snap to ground"),()=>Send("ground")).ToolTip=
                    T("Zet het draaipunt op de ondergrond volgens de levelbotsing.","Align the pivot with the level collision surface.");
            }
        }
        Line(T("Toevoegen","Add to level"),true);
        var add=Group();
        if (hasModule) Tool(add,"guards",T("Bewaker of AI","Guard or AI"),()=>Send("guards"));
        else Line(T("Werk de 3D-editor bij om eigenschappen hier te bewerken.","Update the 3D editor to edit properties here."));
        Tool(add,"create",T("Object","Object"),()=>Native("world-create"));
        Tool(add,"prefabs","Prefabs",()=>Native("world-prefabs"));
        Tool(add,"missions",T("Missies","Missions"),OpenNativeMissionsWorkspace);
    }

    private async Task ApplyWorkshop(NativeWorldSession session,LiveSceneSnapshot graph,LiveSceneSelection? selection,string action)
    {
        if (workshopBusy || workshop is not { } w || savingNativeWorld) return;
        workshopBusy=true;
        w.IsEnabled=false;
        try
        {
            if (current!="worlds") Show("worlds");
            if (!LiveWorldVisible) ShowNativeWorldTab();
            var token=Random.Shared.Next(1,int.MaxValue);
            var path=session.Link("workshop-result.json");
            var pending=session.Link("scene-command.txt");
            await session.Commands;
            await WaitForNativeWorld(session,()=>!File.Exists(pending),TimeSpan.FromSeconds(10));
            if (session!=nativeWorldSession || graph!=session.Scene.Snapshot || selection!=session.Scene.Selection) return;
            File.Delete(path);
            var command=FormattableString.Invariant($"{graph.Epoch}\n{selection?.Primary??0}\nworkshop {token} {selection?.Details?.Revision??0} {action}");
            WriteSceneCommandFile(session,"scene-command.txt",command);
            LevelResult? result=null;
            await WaitForNativeWorld(session,()=>File.Exists(path) &&
                (result=ReadSceneIndicator<LevelResult>(path))?.Nonce==token,TimeSpan.FromSeconds(15));
            if (result!.Error.Length==0 && action is not ("inspect" or "guards"))
                await WaitForNativeWorld(session,()=>session.Scene.Selection?.Details?.Revision>=result.Revision,TimeSpan.FromSeconds(15));
            w.Status.Foreground=(Brush)FindResource(result.Error.Length==0?"Good":"Warning");
            w.Status.Text=result.Error switch
            {
                "" when action=="inspect"=>T("Eigenschappen geopend in de 3D-editor.","Properties opened in the 3D editor."),
                "" when action=="guards"=>T("Sleep een bewaker uit het 3D-paneel naar de grond.","Drag a guard from the 3D panel onto the ground."),
                ""=>T("Wijziging toegepast. Sla je project op om ze te bewaren.","Change applied. Save your project to keep it."),
                "stale"=>T("De selectie is gewijzigd. Probeer opnieuw.","Selection changed. Try again."),
                "floor"=>T("Geen ondergrond gevonden onder het draaipunt.","No ground was found under this pivot."),
                "unchanged"=>T("De waarde is al ingesteld.","The value is already set."),
                "link"=>T("Koppeling geweigerd. Controleer de taak en de vier beschikbare plaatsen.","Link refused. Check the task and four available slots."),
                _=>T("De 3D-editor kon deze wijziging niet opslaan.","The 3D editor could not record this edit.")
            };
        }
        catch (OperationCanceledException) { }
        catch (Exception issue)
        {
            w.Status.Foreground=(Brush)FindResource("Warning");
            w.Status.Text=issue.Message;
            LogBuild(issue.Message,OutputLevel.Warning);
        }
        finally
        {
            w.IsEnabled=true;
            workshopBusy=false;
            RefreshWorkshop();
        }
    }
}
