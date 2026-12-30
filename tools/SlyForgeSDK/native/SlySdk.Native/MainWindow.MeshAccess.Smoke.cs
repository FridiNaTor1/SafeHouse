using System.IO;
using System.Text.Json.Nodes;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    internal void SmokeMeshAccess(string samplesRoot, string outputRoot)
    {
        const string body = GuestVehicleLink.Body;
        var evidence = new List<string>();
        var output = Path.GetFullPath(outputRoot);
        Directory.CreateDirectory(output);
        var work = Path.Combine(output, Guid.NewGuid().ToString("N"));
        Width = 1280;
        Height = 750;
        foreach (var (sample, name, edition) in new[] {
            ("canal-coupe", "Canal Coupe", "PAL"), ("canal-coupe", "Canal Coupe", "USA"), ("canal-taxi", "Canal Taxi", "PAL") })
        {
            bool native = sample == "canal-coupe";
            Run(edition == "USA" ? "language-en" : "language-nl");
            var tag = sample + "-" + edition;
            var input = Path.Combine(samplesRoot, sample, edition, name + ".slyn");
            var hash = ProjectArchive.FileHash(input);
            var file = GuestWorkspace.CreateRecovered(ProjectArchive.Load(input), Path.Combine(work, tag, name + ".slyn"));
            Open(file);
            if (edition == "PAL") PreviewExplorerAsset(body);
            else Run("behavior-model");
            UpdateLayout();
            Check(projectPath == file && IsGuestProject && AssetTiles.SelectedItem is BrowserItem { FromProject: true, Value: body }
                && SceneVisual.Content?.Bounds.IsEmpty == false, "Opened project mesh " + tag);
            Check(PreviewEditModelButton.IsEnabled && PreviewEditModelButton.IsVisible && PreviewEditModelButton.ActualWidth > 35,
                "Visible edit command " + tag);
            CaptureValueForm(this, output, tag + "-preview.png");
            var original = project!.Entries[body];
            var settingsBytes = project.Entries["files/vehicles.json"];
            Check(!project.Entries.ContainsKey(ModelBuilderSourcePath(body)) && CanEditProjectMesh(body), "Source-less project " + tag);
            if (tag == "canal-coupe-PAL")
            {
                var previous = modified;
                ShowModal(dialog => dialog.DialogResult = false);
                Check(modified == previous && project.Entries[body] == original &&
                    !project.Entries.ContainsKey(ModelBuilderSourcePath(body)), "Cancel keeps the original project unchanged");
                var colorEdit = MaterialSource((BrowserItem)AssetTiles.SelectedItem, original, 0,
                    System.Windows.Media.Colors.Red, null);
                Check(colorEdit?.Parts[0].Hex == "#FF0000", "Initial material edit retains the full builder source");
            }
            ShowModal(window =>
            {
                if (native)
                {
                    var editor = (ModelBuilderWindow)window;
                    var first = editor.CaptureRecoveryModel()!;
                    Check(editor.PartList.Items.Count == 78 && first.AttachmentPoints?.Length == 12 && first.DoorMotions?.Length == 2 &&
                        first.BuildGlb().SequenceEqual(original), "Exact source and doors " + tag);
                    CaptureValueForm(editor, output, tag + "-editor.png");
                    editor.PosX.Text = "0.125";
                    Click(editor.ApplyPart);
                    Click(editor.UndoEdit);
                    var undone = editor.CaptureRecoveryModel()!.Parts[0].Translation == first.Parts[0].Translation;
                    Click(editor.RedoEdit);
                    var redone = editor.CaptureRecoveryModel()!.Parts[0].Translation.X == .125;
                    Click(editor.SaveModel);
                    Check(!editor.IsVisible && undone && redone, "Model Builder edit, undo and redo " + tag + " " + editor.BuilderStatus.Text);
                }
                else
                {
                    Check(window.Name == "RigidMeshEditor", "Taxi keeps its own paint");
                    var apply = FormElements<Button>(window).Single(b => b.Name == "ApplyMesh");
                    var x = FormElements<TextBox>(window).Single(f => f.Name == "PositionX");
                    x.Text = "NaN";
                    Check(!apply.IsEnabled, "Rejected non-finite position");
                    x.Text = "0.125";
                    Check(apply.IsEnabled, "Accepted rigid transform");
                    CaptureValueForm(window, output, tag + "-editor.png");
                    Click(apply);
                }
            });
            var updated = project.Entries[body];
            Check(modified && !original.SequenceEqual(updated) && SelectedModelAsset == body && projectPath == file &&
                project.Entries["files/vehicles.json"].SequenceEqual(settingsBytes), "Model applied, path and settings retained " + tag);
            var before = GltfMaterialEdit.ReadDocument(original, out var n);
            var after = GltfMaterialEdit.ReadDocument(updated, out var m);
            Check(JsonNode.DeepEquals(before["animations"], after["animations"]) && JsonNode.DeepEquals(before["materials"], after["materials"])
                && JsonNode.DeepEquals(before["images"], after["images"]) && after["nodes"]![0]!["translation"]![0]!.GetValue<double>() == .125
                && original.AsSpan(20+n).SequenceEqual(updated.AsSpan(20+m)), "Geometry buffers, paint and clips preserved " + tag);
            Run("save");
            Open(file);
            Check(!modified && updated.SequenceEqual(project!.Entries[body]) && updated.SequenceEqual(File.ReadAllBytes(Path.Combine(work, tag, body)))
                && ProjectArchive.Load(file).Entries[body].SequenceEqual(updated) && ProjectArchive.FileHash(input) == hash,
                "Saved .slyn and loose file agree, input unchanged " + tag);
            Check(project!.Entries.ContainsKey(ModelBuilderSourcePath(body)) == native &&
                (!native || ModelBuilderDocument.Read(project.Entries[ModelBuilderSourcePath(body)]).BuildGlb().SequenceEqual(updated)),
                "Reopened editable source " + tag);
        }
        Check(ReadMeshNodes(RigWorkshopSample.Build()).Length == 0 && ReadMeshNodes([0,1,2]).Length == 0,
            "No rigid editing of skinned or truncated files");
        File.WriteAllLines(Path.Combine(output, "mesh-access-pass.txt"), evidence);

        void ShowModal(Action<Window> test)
        {
            Exception? error = null;
            bool opened = false;
            var pending = Dispatcher.InvokeAsync(() =>
            {
                var dialog = OwnedWindows.OfType<Window>().SingleOrDefault(w => w.IsVisible);
                if (dialog == null) return;
                opened = true;
                try { dialog.UpdateLayout(); test(dialog); }
                catch (Exception issue) { error = issue; }
                finally { if (dialog.IsVisible) dialog.DialogResult = false; }
            }, DispatcherPriority.ApplicationIdle);
            Click(PreviewEditModelButton);
            pending.Abort();
            if (error != null) throw new InvalidOperationException("Edit model failed.", error);
            Check(opened, "Preview command opened editor " + Status.Text);
        }

        static void Click(Button b) => b.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        void Check(bool success, string step)
        {
            if (!success) throw new InvalidDataException(step);
            evidence.Add("PASS " + step);
        }
    }
}
