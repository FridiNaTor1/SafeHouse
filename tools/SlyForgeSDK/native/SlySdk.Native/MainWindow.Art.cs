using Microsoft.Win32;
using System.IO;
using System.Windows;
using System.Windows.Media.Media3D;

namespace SlySdk.Native;

public partial class MainWindow
{
    partial void OpenBlenderWorkspace()
    {
        if (platformDeveloperMode) throw new InvalidOperationException(T(
            "Sluit de platformeditor om een model te bewerken.","Exit the platform editor to edit a model."));
        var previous = project;
        bool existing = IsGuestProject && JetpackProject.Read(previous!) != null;
        BlenderStudioWindow.Draft? start = null;
        if (existing)
            start = new(JetpackProject.Source(previous!),JetpackProject.Read(previous!)!, JetpackProject.BuilderDocument(previous!));
        else if (current == "assets" && previous != null &&
            AssetTiles.SelectedItem is BrowserItem { FromProject:true, Usage:null } item &&
            item.Value.EndsWith(".glb", StringComparison.OrdinalIgnoreCase) && !LinkedTile(item) &&
            previous.Entries.TryGetValue(item.Value,out var data))
        {
            var name = Path.GetFileNameWithoutExtension(item.Value);
            start = new(data, new JetpackRecipe { Name = name[..Math.Min(name.Length,48)], Flames = false },
                previous.Entries.GetValueOrDefault(ModelBuilderSourcePath(item.Value)));
        }

        // Resolve the local reference only if requested. No reference geometry is
        // ever passed to the Blender worker, saved to the project or exported.
        var rig = new Lazy<GadgetPreviewRig?>(LoadGadgetPreviewRig);
        (Model3DGroup?,Matrix3D) Place(SafeHouseGadgetModels.Attachment attachment)
        {
            if (rig.Value is not { } reference || !reference.Joints.TryGetValue(attachment.Joint,out var joint))
                return (null, Matrix3D.Identity);
            return (reference.Character,GadgetPreviewPlacement(attachment,joint));
        }

        bool SaveDesign(BlenderStudioWindow owner,BlenderStudioWindow.Draft draft,bool copy)
        {
            if (project != previous) throw new InvalidOperationException(T("Het geopende project is gewijzigd.","The open project changed."));
            if (existing && !copy)
            {
                if (project == null || projectPath == null || documentSession == null || guestWorkspace == null)
                    throw new InvalidOperationException(T("Open het project opnieuw.","Reopen the project."));
                guestWorkspace.CheckDisk();
                var snapshot = CaptureProject();
                JetpackProject.Apply(snapshot,draft.Glb,draft.Recipe,draft.Builder);
                documentSession.Write(snapshot,current,sourcePath);
                var file = projectPath;
                SaveDocument(file,snapshot,ProjectSession.Read(snapshot),null);
                Open(file);
            }
            else
            {
                var picker = new SaveFileDialog { Filter = "SlyForge Studio|*.slyn", DefaultExt = ".slyn",
                    AddExtension = true, FileName = SafeName(draft.Recipe.Name)+".slyn",
                    Title = T("Geef je jetpack een naam. SlyForge maakt een eigen submap.",
                        "Name your jetpack. SlyForge creates a new subfolder.") };
                if (picker.ShowDialog(owner) != true) return false;
                string name = Path.GetFileNameWithoutExtension(picker.FileName);
                var folder = Path.Combine(Path.GetDirectoryName(picker.FileName)!,name);
                var file = Path.Combine(folder,name+".slyn");
                if (File.Exists(file) || (Directory.Exists(folder) && Directory.EnumerateFileSystemEntries(folder).Any()))
                    throw new IOException(T("Kies een nieuwe naam om je bestaande project te behouden.",
                        "Choose a new name to preserve the existing project."));
                if (!ConfirmClose() || !LeavePlatformMode()) return false;
                Open(JetpackProject.Create(file,draft.Glb,draft.Recipe,draft.Builder));
            }
            LogBuild(T("Jetpack bewaard   ·   Eén pakket voor PAL en USA",
                "Jetpack saved   ·   One package for PAL and USA"),OutputLevel.Info);
            return true;
        }

        string? added = null;
        bool StoreAsset(BlenderStudioWindow owner,BlenderStudioWindow.Draft draft,bool copy)
        {
            if (project == null || project != previous) throw new InvalidOperationException(T(
                "Open eerst het doelproject.","Open the destination project first."));
            if (draft.Recipe.Flames && MessageBox.Show(owner,
                T("Een GLB bevat het model, materialen en animaties. Kies Jetpack opslaan als je ook vlieggedrag en de uitlaat wilt bewaren. Alleen het model toevoegen?",
                  "A GLB includes the model, materials and animations. Use Save jetpack to keep flight and exhaust settings too. Add the model only?"),
                "Model Studio", MessageBoxButton.OKCancel, MessageBoxImage.Information) != MessageBoxResult.OK)
                return false;
            var target = FreeModelAsset(draft.Recipe.Name);
            added = StoreModelEdit(new BrowserItem(draft.Recipe.Name,target,FromProject:true),draft.Glb);
            UpdateTree();
            Log(T($"Model toegevoegd · {added} · Bewaar met Ctrl+S.",
                $"Model added · {added} · Press Ctrl+S to save."));
            return true;
        }

        var editor = new BlenderStudioWindow(this,settings.Language == "en",start,existing,
            CreateSurfaceBrush,Place,SaveDesign,previous == null || existing ? null : StoreAsset);
        if (editor.ShowDialog() != true) return;
        if (added != null) ShowEditedMesh(added,false);
        if (editor.PlaytestRequested)
            Dispatcher.BeginInvoke(new Action(() => StartPlaytest(testWorld:true)));
    }
}
