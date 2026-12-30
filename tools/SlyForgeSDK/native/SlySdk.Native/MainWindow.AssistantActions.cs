using System.Text;
using System.Text.Json;
using System.Windows;
using System.Windows.Controls;

namespace SlySdk.Native;

internal sealed record StudioWalk(Action Start, Func<int,(FrameworkElement? Focus,Action Run)> Prepare);

// This surface uses editor commands and the native windows themselves. There is no
// system input, external application control, arbitrary script or path resolver.
public partial class MainWindow
{
    internal Window AssistantScope => assistantScope ?? this;
    private Window? assistantScope;
    private const string StudioRoutes = "home, recent, scene, assets, textures, scripts, worlds, docs, help-api, explorer-api, " +
        "logic-studio, builder, blender-studio, animation, hud-designer, mobility-studio, shader-studio, " +
        "new-shader, blank-sdk, blank-project, level-design-new, level-design-edit, pick-level, " +
        "world-map, world-objects, level-scripts, level-missions, guestLibrary, runtime-lua, metadata, " +
        "frame, overview, validate, undo, redo, save, test, export, install";
    internal static string StudioGuide =>
        """
        Use op=studio.open with editor set to one of the available routes in MainWindow. Use one editor per
        request. To build a mod from scratch use {"op":"studio.open","editor":"logic-studio"} FIRST and then
        all logic.* edits in the same list. Do not send studio.open when LogicStudioWindow is already open.
        In empty Blender Studio use blender.create with parts: 1..96 {shape:box|cylinder|wedge|plane,
        position:[x,y,z],size:[x,y,z],rotation?:[x,y,z] degrees,color:"#RRGGBB",name?,material?:wood|steel|brass|rubber|leather|painted-metal|fabric|stone}.
        Include detailed separate components by default. Assign materials for requested textures. Root detail: high|low.
        Alternatively use design:"crate", textured:true without parts. No replacement of loaded files.
        For C++ projects levelBudget covers saved level files only. Save pending edits and refresh before
        reporting limits. Re-save truncated files in the map editor. If a single Objects.bin or Groups.bin
        exceeds its limit check the original group and reduce new placements. For total size or part count
        split levels across packages, keeping their editions together. Never discard changes to fit.
        To review a move into a missing edition use a single action {"op":"level.reviewTransfer",
        "world":"v_ext","from":"PAL","to":"USA"} with the exact fields listed in levelBudget.reviewableTransfers.
        This opens the creator's confirmation. Wait for a fresh context to verify the result.
        MainWindow routes:
        """ + "\n" + StudioRoutes + "\n" + """
        For controls in the CURRENT window use ui.press + id for press, ui.set + id + value for toggle (boolean),
        slider (number), text (string); ui.select + id + value (zero-based integer index) for select.
        Use enabled IDs from this snapshot only. Do not invent IDs. End after an action that opens a new window.
        To save, test or export a Logic Studio design, append ONE logic.run with command save, test, export or install (hands the built package to the local review dialog).
        Dialogs require the creator. Review, test, export and installation are distinct. No paths or scripts.
        """ + "\n" + StudioLogicTools.Instructions+"\n"+StudioRigTools.Instructions;

    // WPF normally disables every visible tool window for the whole ShowDialog call.
    // Hide the assistant before the modal loop, then show it against just that editor.
    internal static bool? WithAssistant(Window view)
    {
        var main=Application.Current.Windows.OfType<MainWindow>().FirstOrDefault(w=>
            w.assistant is { ControlsStudio:true } && (view.Owner==w.AssistantScope || view.Owner==w));
        if(main?.assistant is not { IsVisible:true } panel) return view.ShowDialog();
        var previous=main.assistantScope;
        panel.Hide();
        void Opened(object? sender,EventArgs args)
        {
            view.ContentRendered-=Opened;
            if (main.assistant!=panel) return;
            main.assistantScope=view;
            panel.FollowEditor();
        }
        view.ContentRendered+=Opened;
        try { return view.ShowDialog(); }
        finally
        {
            view.ContentRendered-=Opened;
            main.assistantScope=previous;
            if(main.assistant==panel) panel.FollowEditor();
        }
    }

    private IEnumerable<string> StudioCommands()
    {
        if (AssistantScope!=this) yield break;
        var caps=AiDelivery();
        foreach (var name in StudioRoutes.Split(", "))
        {
            bool available=name switch {
                "save" or "metadata" or "validate" or "overview" or "undo" or "redo"=>CanReviewAi,
                "test"=>caps.Test,"export"=>caps.Package,"install"=>caps.Install,
                "level-design-edit"=>HasDesignedLevel,
                _=>true
            };
            if(available) yield return name;
        }
    }

    private void InvokeStudioRoute(string name)
    {
        if(!StudioCommands().Contains(name)) throw AiStale();
        switch (name)
        {
            case "animation": OpenRigWorkshop(); break;
            case "hud-designer":
                if(HasHudDesign || HasVehicleHud) OpenHudDesigner();
                else NewProject(designHud:true);
                break;
            case "save": case "test": case "export": case "install": AssistantDeliver(name); break;
            default: Run(name); break;
        }
    }

    private string DescribeStudioStep(string op,JsonElement step)
    {
        string Read(string name,string fallback="") => step.TryGetProperty(name,out var v) ? v.ToString() : fallback;
        if(op=="logic.model")
        {
            LogicAssistantDraft.ReadParts(step,settings.Language!="en",out var description);
            var title=step.TryGetProperty("replace",out _) ? T("Model vervangen","Replace model") : T("Model bouwen","Build model");
            string values=string.Join(" · ",step.EnumerateObject().Where(f=>f.Name is not ("op" or "replace" or "parts"))
                .Select(f=>f.Name+" "+f.Value));
            if(values.Length>360 || values.Any(char.IsControl)) throw AiInvalid();
            return title+" · "+values+"\n"+description;
        }
        if(op is "logic.connect" or "logic.disconnect")
        {
            string verb=op=="logic.connect" ? T("Verbind","Connect") : T("Verbreek","Disconnect");
            return $"{verb}   {Read("from")}.{Read("output","next")} → {Read("to")}.{Read("input","in")}";
        }
        var label=op switch {
            "logic.object"=>Read("shape")!="" || Read("copy")!="" ? T("Plaats object","Place object") : T("Bewerk object","Edit object"),
            "logic.project"=>T("Projectinstellingen","Project settings"),
            "logic.vehicle"=>T("Aparte voertuigkopie controleren · logica en HUD blijven in de bron",
                "Review a separate vehicle copy · logic and HUD stay in the source"),
            "logic.validate"=>T("Controleer het schema","Validate graph"),
            "logic.hud"=>T("HUD-element","HUD element"),
            "logic.node"=>T("Bewerk knoop","Edit node"),
            "rig.key"=>T("Keyframe instellen","Set keyframe"),
            "rig.seek"=>T("Bekijk pose","Preview pose"),
            "rig.select"=>T("Selecteer gewricht","Select joint"),
            _=>op
        };
        bool known=op=="logic.node" && step.TryGetProperty("kind",out _);
        LogicKind kind=default;
        if(known)
        {
            kind=Enum.Parse<LogicKind>(Read("kind"));
            label=LogicStudioWindow.PlanTitle(kind,settings.Language!="en");
        }
        var fields=new List<string> {label};
        foreach(var field in step.EnumerateObject())
        {
            string key=field.Name;
            if(key=="op" || (key=="kind" && known)) continue;
            string value=field.Value.ToString();
            string unit=key switch {
                "duration" or "time"=>"s", "yaw"=>"°",
                "x" or "y" or "z" when op=="logic.object"=>"cm",
                "x" or "y" or "width" or "height" when op=="logic.hud"=>"px",
                "x" or "y" or "z" when op=="rig.key" && Read("track")=="rotation"=>"°",
                "value" or "a" or "b" or "c" when known=>LogicGraph.Limits(kind,key).Unit,
                _=>""
            };
            var title=key switch {
                "id"=>"", "shape"=>T("vorm","shape"), "copy"=>T("kopie van","copy of"),
                "name"=>T("naam","name"), "target"=>T("doel","target"), "kind"=>"type",
                "duration"=>T("duur","duration"), "time"=>T("tijd","time"), "track"=>T("spoor","track"),
                "joint"=>T("gewricht","joint"), "color"=>T("kleur","colour"), "width"=>T("breedte","width"),
                "height"=>T("hoogte","height"), "text"=>T("tekst","text"), "value"=>T("waarde","value"),
                "x" or "y" or "z"=>key.ToUpperInvariant(),_=>key
            };
            if(field.Value.ValueKind==JsonValueKind.String && key!="id") value="“"+value+"”";
            fields.Add((title=="" ? "" : title+" ")+value+(unit==""?"":unit=="°"?unit:" "+unit));
        }
        return string.Join("  ·  ",fields);
    }

    internal StudioAiRequest StudioContext()
    {
        if(!AiCanStart) throw AiStale();
        var view=AssistantScope;
        var controls=new StudioControlMap(view);
        var routes=StudioCommands().ToArray();
        var logic=StudioLogicTools.Context(view);
        var rig=StudioRigTools.Context(view);
        var startProject=project;
        var startSelection=AiWorldSelection();
        int epoch=projectSession;
        var copy=project==null ? null : CaptureProject();
        string page=current;
        string revision=Guid.NewGuid().ToString("N");
        string context=JsonSerializer.Serialize(new {
            revision, language=T("nl","en"), kind="studio", page, routes, levelBudget=AssistantLevelBudget(), ui=controls.List(limit:160),
            logic=logic.Length is >0 and <30000 ? JsonSerializer.Deserialize<JsonElement>(logic) : (JsonElement?)null,
            rig=rig.Length is >0 and <30000 ? JsonSerializer.Deserialize<JsonElement>(rig) : (JsonElement?)null,
            logicTooLarge=logic.Length>=30000, emptyBlender=view is BlenderStudioWindow {AssistantEmpty:true}
        });
        if(Encoding.UTF8.GetByteCount(context)>65536) throw new StudioAiException(T(
            "De selectie is te groot om te delen.","The selection is too large to share."));
        void Check()
        {
            if(!AiCanStart || AssistantScope!=view || !view.IsVisible || !view.IsEnabled || projectSession!=epoch ||
                !ReferenceEquals(project,startProject) || page!=current || !Equals(startSelection,AiWorldSelection()) ||
                StudioRigTools.Context(view)!=rig || StudioLogicTools.Context(view)!=logic || (copy!=null && !SameWorkingCopy(copy,CaptureProject()))) throw AiStale();
        }
        var example=T("Plaats een baken. Geef me tien punten zodra ik binnen bereik ben, draai het baken en toon de score.",
            "Add a beacon. Give me ten points when I am in range, rotate the beacon and show the score.");
        string? demo=null;
        if(view==this || view is LogicStudioWindow { Document.Objects.Count:0,Document.Nodes.Count:0, Document.Hud:null })
        {
            var actions=StudioLogicTools.Example().ToList();
            if(view==this) actions.Insert(0,JsonSerializer.SerializeToElement(new {op="studio.open",editor="logic-studio"}));
            demo=JsonSerializer.Serialize(new{revision,summary=example,actions});
        }
        else example=T("Welke bediening is hier beschikbaar?","Which controls are available here?");
        StudioAiPlan Parse(string json)
        {
            Check();
            if (json.Length>49152) throw AiInvalid();
            using var doc=JsonDocument.Parse(json,new JsonDocumentOptions { MaxDepth=12 });
            var root=doc.RootElement;
            AiUniqueFields(root);
            AiProperties(root,"revision","summary","actions");
            if (root.GetProperty("revision").GetString()!=revision) throw AiStale();
            var summary=root.GetProperty("summary").GetString() ?? "";
            if(summary.Length>1500 || summary.Any(c=>char.IsControl(c) && c is not '\n' and not '\r' and not '\t' ||
                char.GetUnicodeCategory(c)==System.Globalization.UnicodeCategory.Format)) throw AiInvalid();
            var actions=root.GetProperty("actions").EnumerateArray().Select(e=>e.Clone()).ToArray();
            if(actions.Length>48) throw AiInvalid();
            var initial=ProjectArchive.Create("Studio","Creator","");
            var labels=new List<StudioAiStep>();
            var calls=new List<Func<(FrameworkElement?,Action)>>();
            var edits=new List<JsonElement>();
            var poses=new List<JsonElement>();
            string expectedRig=rig;
            Window? destination=view;
            string? opening=null;
            string? expectedState=null;
            bool beganLogic=false;
            void Append(string op,string label,Func<(FrameworkElement?,Action)> action)
            {
                labels.Add(new(op,label,initial));
                calls.Add(action);
            }
            void CheckEditor()
            {
                if(destination==null && opening!=null && AssistantScope!=view) destination=AssistantScope;
                if(destination!=AssistantScope || !destination.IsVisible || !destination.IsEnabled ||
                    projectSession!=epoch || !ReferenceEquals(project,startProject) || !AiCanStart) throw AiStale();
                if(expectedRig.Length>0 && StudioRigTools.Context(destination)!=expectedRig) throw AiStale();
                if(expectedState!=null && StudioLogicTools.Context(destination)!=expectedState) throw AiStale();
            }
            foreach (var step in actions)
            {
                string op=step.GetProperty("op").GetString() ?? "";
                bool last=calls.Count+1==actions.Length;
                if (op=="studio.open")
                {
                    AiProperties(step,"op","editor");
                    var editor=step.GetProperty("editor").GetString() ?? "";
                    if (calls.Count!=0 || !routes.Contains(editor) ||
                        (!last && editor is not ("logic-studio" or "blender-studio"))) throw AiInvalid();
                    opening=editor;
                    Append(op,T("Openen","Open")+" · "+(editor=="logic-studio" ? "Logic Studio" : editor),()=> (null,()=>{
                        Check(); destination=null; InvokeStudioRoute(editor);
                    }));
                }
                else if (op=="level.reviewTransfer")
                {
                    if (actions.Length != 1 || view != this || startProject == null) throw AiInvalid();
                    AiProperties(step,"op","world","from","to");
                    var review = AssistantMoveReviews(GuestLevelBudget.Read(startProject)).SingleOrDefault(x =>
                        x.Level.Code == step.GetProperty("world").GetString() &&
                        EditionLabel(x.Source) == step.GetProperty("from").GetString() &&
                        EditionLabel(x.Target) == step.GetProperty("to").GetString()) ?? throw AiInvalid();
                    var direction = $"{review.Level.Code} · {EditionLabel(review.Source)} → {EditionLabel(review.Target)}";
                    Append(op,T("Overdracht controleren","Review move")+" · "+direction,()=> (null,()=>{
                        Check();
                        if (!AssistantMoveReviews(GuestLevelBudget.Read(startProject)).Contains(review)) throw AiStale();
                        _ = EditGuestEdition(review.Source,review.Level,review.Target,true);
                    }));
                }
                else if (op=="blender.create")
                {
                    if(!last || !(opening=="blender-studio" || (opening==null && view is BlenderStudioWindow {AssistantEmpty:true}))) throw AiInvalid();
                    AiProperties(step,"op","parts","detail","design","textured");
                    var parts=AiParts(step,out var description);
                    var model=new ModelBuilderDocument("Studio model",parts,PreservePartPivots:true);
                    _=model.BuildGlb();
                    Append(op,"Blender · "+description,()=> (null,()=>{
                        CheckEditor();
                        if(destination is not BlenderStudioWindow blender) throw AiStale();
                        blender.AssistantCreate(model);
                    }));
                }
                else if (op.StartsWith("rig.",StringComparison.Ordinal))
                {
                    if(view is not RigWorkshop || opening!=null || poses.Count!=calls.Count) throw AiInvalid();
                    poses.Add(step);
                    Append(op,DescribeStudioStep(op,step),()=>{
                        CheckEditor();
                        var apply=StudioRigTools.Prepare(view,step);
                        return (null,()=>{ CheckEditor(); apply(); expectedRig=StudioRigTools.Context(view); });
                    });
                }
                else if (op=="logic.run")
                {
                    AiProperties(step,"op","command");
                    if(!last || (opening!="logic-studio" && view is not LogicStudioWindow)) throw AiInvalid();
                    var key=step.GetProperty("command").GetString() switch {
                        "test"=>"Play","save"=>"SaveProject","export"=>"Export","install"=>"ToLibrary",_=>throw AiInvalid()
                    };
                    var commandLabel=key switch {
                        "Play"=>T("Testen met F5","Test with F5"), "SaveProject"=>T("Project opslaan","Save project"),
                        "Export"=>T("Mod exporteren","Export mod"),_=>T("Open de modbibliotheek","Open mod library")
                    };
                    Append(op,"Logic Studio · "+commandLabel,()=>{
                        CheckEditor();
                        if(destination is not LogicStudioWindow editor ||
                            editor.FindName(key) is not Button { IsVisible:true,IsEnabled:true } b) throw AiStale();
                        return (b,()=>{ CheckEditor(); if(!b.IsEnabled) throw AiStale();
                            b.RaiseEvent(new RoutedEventArgs(Button.ClickEvent,b)); });
                    });
                }
                else if (op.StartsWith("logic.",StringComparison.Ordinal))
                {
                    if (opening!="logic-studio" && view is not (LogicStudioWindow or HudDesignerWindow) ||
                        edits.Count+(opening==null?0:1)!=calls.Count || op=="logic.vehicle" && !last) throw AiInvalid();
                    edits.Add(step);
                    var fields=string.Join("  ·  ",step.EnumerateObject().Where(p=>p.Name!="op" &&
                        !(op=="logic.model" && p.Name=="parts")).Select(p=>p.Name+" "+p.Value));
                    if(fields.Length>620 || fields.Any(char.IsControl)) throw AiInvalid();
                    Append(op,DescribeStudioStep(op,step),()=>{
                        CheckEditor();
                        if(!beganLogic) { StudioLogicTools.Validate(destination!,edits.ToArray()); beganLogic=true; }
                        var apply=StudioLogicTools.Prepare(destination!,step);
                        return (null,()=>{ CheckEditor(); apply(); expectedState=StudioLogicTools.Context(destination!); });
                    });
                }
                else if(op is "ui.set" or "ui.select" or "ui.press")
                {
                    if(opening!=null || edits.Count!=0 || poses.Count!=0 || (op=="ui.press" && !last)) throw AiInvalid();
                    var item=controls.Prepare(step);
                    Append(op,item.Label,()=> (item.View,()=>{CheckEditor(); item.Apply();}));
                }
                else throw AiInvalid();
            }
            if(poses.Count!=0) StudioRigTools.Validate(view,poses.ToArray());
            if(edits.Count!=0 && opening==null) StudioLogicTools.Validate(view,edits.ToArray());
            if(edits.Count!=0 && opening=="logic-studio")
                StudioLogicTools.ValidateNew(edits.ToArray(),settings.Language!="en");
            bool started=false;
            void Start()
            {
                if(started || calls.Count==0) throw AiStale();
                Check();
                started=true;
                if(logic.Length!=0) expectedState=logic;
            }
            return new(summary,initial,labels,()=>throw AiInvalid(),new(Start,i=>calls[i]()));
        }
        StudioAiPlan Guard(string json)
        {
            try { return Parse(json); }
            catch (StudioAiException) { throw; }
            catch(Exception e) when (e is not OutOfMemoryException) { throw AiInvalid(); }
        }
        return new(revision,AiInstructions.Replace("16 actions","48 actions")+"\n"+StudioGuide,context,Guard,demo,example,Check,controls);
    }
}

public partial class BlenderStudioWindow
{
    internal bool AssistantEmpty => !HasModel && !IsJetpack;
    internal void AssistantCreate(ModelBuilderDocument model)
    {
        if(!AssistantEmpty) throw new InvalidOperationException();
        ApplyGeometry(model,null);
        if(!HasModel) throw new InvalidOperationException();
    }
}
