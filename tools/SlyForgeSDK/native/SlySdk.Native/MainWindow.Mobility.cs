using System.IO;
using System.Text.Json;
using System.Windows.Media.Media3D;

namespace SlySdk.Native;

public partial class MainWindow
{
    private void OpenMobilityStudio() => OpenMobilityStudio(null);

    private void OpenMobilityStudio(string? file, string? author = null)
    {
        if (guestCancellation != null || playtestRunning || savingNativeWorld)
        {
            Log(T("Wacht tot de lopende actie klaar is.", "Wait for the current operation to finish."));
            return;
        }

        var picker = new MobilityWindow(this, T, file == null ? QuickStartWindow.ProjectParent(settings.Recent)
            : Directory.GetParent(file)!.Parent!.FullName, ShortcutKey("playtest"), Path.GetFileNameWithoutExtension(file));
        if (MainWindow.WithAssistant(picker) != true) return;

        // Validate and prepare before asking the user to close the current document.
        // A missing guest kit or a rejected GLB must not replace the active project.
        var archive = MobilityArchive(picker, author ?? Environment.UserName);
        if (!ConfirmClose() || !LeavePlatformMode()) return;
        var target = SaveMobilityProject(archive, picker.FileName);
        Open(target);
        if (!SameProject(projectPath, target) || project == null) return;
        Log(picker.Instructions.Text);
        if (picker.Spec != null)
        {
            if (picker.OpenSource is { } source) OpenText(source);
            else
            {
                OpenBehaviorModel();
                EditModelBuilderAsset(ObjectSamples.Model(project));
            }
        }
        else if (picker.Blank.IsChecked == true)
        {
            Show("assets");
            OpenModelBuilder(ModelBuilderDocument.Blank(settings.Language == "en"));
        }
        else if (scene.Count == 1) SetSelection(scene[0]);
    }

    internal static Model3DGroup MobilityPreview(byte[] glb)
    {
        var model = new Model3DGroup();
        foreach (var part in GltfModels.Read(glb))
            if (part.Triangles > 0 && !part.Geometry.Bounds.IsEmpty)
                model.Children.Add(GadgetPreviewSurface(part));
        if (model.Bounds.IsEmpty || ((Vector3D)model.Bounds.Size).Length is not (> 0 and <= double.MaxValue))
            throw new InvalidDataException("GLB");
        return model;
    }

    private static ProjectArchive MobilityArchive(MobilityWindow picker, string author)
    {
        var name = Path.GetFileNameWithoutExtension(picker.FileName);
        if (picker.Spec is { } spec)
            return picker.Example.IsChecked == true
                ? ObjectSamples.Create(spec, name, author)
                : MobilityRig.Create(spec, name, author);

        // A model-only project has no guest, driving rig, permissions or implicit startup script.
        var project = ProjectArchive.Create(name, author, "");
        project.Manifest["category"] = "model-project";
        if (picker.Import.IsChecked == true)
        {
            var imported = picker.Imported ?? throw new InvalidDataException("GLB");
            var asset = "assets/models/" + project.Manifest["id"] + ".glb";
            project.Entries[asset] = imported;
            var item = new SceneItem(Guid.NewGuid().ToString("N"), name, asset, new Placement(0, 0, 0, 0, 1));
            project.SetText(ScenePath, JsonSerializer.Serialize(new[] { item }));
        }
        ProjectSession.Read(project).Write(project, picker.Import.IsChecked == true ? "scene" : "assets", null);
        return project;
    }

    private static string SaveMobilityProject(ProjectArchive archive, string file)
    {
        MobilityWindow.CheckDestination(file);
        if (GuestWorkspace.IsGuest(archive)) return GuestWorkspace.CreateRecovered(archive, file);
        archive.SaveChecked(file, null);
        return file;
    }
}
