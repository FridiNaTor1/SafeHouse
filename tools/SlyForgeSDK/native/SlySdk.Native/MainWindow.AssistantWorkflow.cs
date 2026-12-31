using System.IO;
using System.Text.Json.Nodes;
using System.Windows;
using Microsoft.Win32;

namespace SlySdk.Native;

// The creator picks the target locally. Neither a prompt nor an MCP client
// can choose a filesystem path, change the target or invoke a release action.
internal enum AiTarget { Current, Level, Shader, Model, Studio, Hud }

public partial class MainWindow
{
    internal bool AiHasProject => project != null;
    private bool AiCanStart => !GuestEditionBusy && nativeWorldSession == null &&
        !platformDeveloperMode && !recoveryOpen && !preparingGuestEdition && !shaderSync && shaderDrag == null;

    internal (bool Test,bool Package,bool Install,string Hint) AiDelivery()
    {
        if (!CanReviewAi || project == null) return (false,false,false,"");
        if (IsGuestProject)
            return (true,true,true,T("F5 test apart. Controleer voor installatie de Mods-map en de gevraagde rechten.",
                "F5 tests in isolation. Review the Mods folder and permissions before installing."));
        if (ExportsDesignedLevel)
            return (true,true,false,T("Een levelpakket open je in Studio. Kies daar Speel level.",
                "Open a level package in Studio and choose Play level."));
        bool world = IsJetpackProject || HasLuaMod || HasGadgetEdits || HasCustomGadgetEdits ||
            HasPlayerModelEdit || HasVehicleAppearance || worldEdits.Count > 0 || HasSpliceEdits ||
            SafeHouseNativeWorldProject.HasSaved(project) || SafeHouseNativeWorldProject.HasAtmosphere(project);
        return (world,world,false,world ? T("Test je wijzigingen en exporteer het pakket.",
            "Test your changes and export the package.") : T(
            "Scèneobjecten blijven in Studio totdat je ze aan een speelbare mod koppelt.",
            "Scene objects stay in Studio until you link them to a playable mod."));
    }

    internal void AssistantDeliver(string action)
    {
        var caps = AiDelivery();
        if (!CanReviewAi) throw AiStale();
        switch (action)
        {
            case "save": Run("save"); break;
            case "test" when caps.Test: RunPlaytestAction(); break;
            case "export" when caps.Package: Run("export"); break;
            case "install" when caps.Install: Run("buildToLibrary"); break;
            default: throw AiInvalid();
        }
    }

    private ProjectArchive AiStarter(AiTarget target)
    {
        string name=T("Mijn project","My project");
        if (target==AiTarget.Hud) return AiHudStarter(name);
        if (target==AiTarget.Shader)
            return CreateShaderProject(name,"Creator",ShaderSample(StudioLookTitle)!=null
                ? QuickVariant.StudioV2 : QuickVariant.Look);
        var draft=ProjectArchive.Create(name,"Creator","");
        if (target==AiTarget.Level)
        {
            draft.Manifest["category"]="world";
            draft.Manifest["regions"]=new JsonArray("Europe","USA");
            draft.Entries[LevelDesign.Entry]=new LevelDesign { Base="water" }.Encode();
        }
        else if (target==AiTarget.Model) draft.SetText(ScenePath,"[]");
        else throw AiInvalid();
        ProjectSession.Read(draft).Write(draft,target==AiTarget.Level ? "worlds" : "scene",null);
        return draft;
    }

    private static JsonObject AiStarterWorld(AiTarget target) => target switch {
        AiTarget.Level => new JsonObject { ["customLevel"]=true,["canGenerate"]=true,["environment"]="custom",
            ["base"]="water",["landCells"]=0,["npcs"]=new JsonArray() },
        AiTarget.Model => new JsonObject { ["canCreateModel"]=true },
        _ => new JsonObject()
    };

    // Publish a reviewed copy only to an unused directory, using the same
    // checkout writer as Quick Start. On cancel the live project stays open.
    private void SaveAiStarter(AiTarget target,ProjectArchive proposal,Func<bool> unchanged)
    {
        var dialog=new SaveFileDialog {
            Title=T("Kies een naam voor de nieuwe projectmap","Name the new project folder"),
            Filter="SlyForge Studio|*.slyn", DefaultExt=".slyn",AddExtension=true,
            FileName=proposal.Name+".slyn",OverwritePrompt=true,CheckPathExists=true
        };
        if (dialog.ShowDialog(assistant ?? (Window)this)!=true) throw new OperationCanceledException();
        string file=AiNewPath(dialog.FileName);
        if (!unchanged()) throw AiStale();
        if (!ConfirmClose()) throw new OperationCanceledException();
        if (!unchanged()) throw AiStale();
        WriteAiStarter(target,proposal,file);
        Open(file);
        if (!SameProject(projectPath,file)) throw AiStale();
        if (target==AiTarget.Shader) OpenShaderWorkspace();
        else if(target==AiTarget.Hud) Show("scripts");
        else Show(target==AiTarget.Model ? "scene" : "worlds");
    }

    private string AiNewPath(string selection)
    {
        string path=Path.GetFullPath(selection);
        var name=Path.GetFileNameWithoutExtension(path);
        if (Path.GetExtension(path).ToLowerInvariant()!=".slyn" || name.Trim().Length==0 ||
            name is "." or ".." || name.TrimEnd('.', ' ')!=name || Path.Exists(path))
            throw new StudioAiException(T("Kies een nieuwe projectnaam.","Choose a new project name."));
        string file=Path.Combine(Path.GetDirectoryName(path)!,name,Path.GetFileName(path));
        if (Path.Exists(Path.GetDirectoryName(file)))
            throw new StudioAiException(T("Deze projectmap bestaat al.","This project folder already exists."));
        ProjectDisk.CheckDestination(file);
        return file;
    }

    private void WriteAiStarter(AiTarget target,ProjectArchive proposal,string file)
    {
        ProjectDisk.CheckDestination(file);
        var copy=proposal.Snapshot();
        copy.Manifest["name"]=Path.GetFileNameWithoutExtension(file);
        if (target is AiTarget.Shader or AiTarget.Hud) { GuestWorkspace.CreateRecovered(copy,file); return; }
        if (target==AiTarget.Level)
            LevelDesign.Read(copy.Entries[LevelDesign.Entry],settings.Language!="en",playable:true);
        else if (target==AiTarget.Model) _=ReadProjectScene(copy);
        else throw AiInvalid();
        var parent=Path.GetDirectoryName(file)!;
        if (Path.Exists(parent)) throw AiStale();
        string temp=Path.Combine(Path.GetDirectoryName(parent)!,".sf-new-"+Guid.NewGuid().ToString("N"));
        string staged=Path.Combine(temp,Path.GetFileName(file));
        Directory.CreateDirectory(temp);
        try {
            copy.SaveChecked(staged,null);
            Directory.Move(temp,parent);
        }
        finally {
            if (File.Exists(staged)) File.Delete(staged);
            if (Directory.Exists(temp) && !Directory.EnumerateFileSystemEntries(temp).Any()) Directory.Delete(temp);
        }
    }
}
