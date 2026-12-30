using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Media3D;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    // Exercise the actual modal command paths. Only the test's own project is saved.
    private async Task SmokeBlankModelBuilder(string output)
    {
        var log = new List<string>();
        var work = Directory.CreateDirectory(Path.Combine(output, Guid.NewGuid().ToString("N"))).FullName;
        Width = 1280;
        Height = 800;
        foreach (var language in new[] { "nl", "en" })
        {
            // Exercise the file writer directly, with no picker and no user files.
            foreach (var ext in new[] { ".glb", ".png" })
            {
                var sentinel = Path.Combine(work, $"{language}-{ext[1..]}.slyn");
                File.WriteAllText(sentinel, "original project");
                bool invoked = false;
                try
                {
                    AssetFileExport.Write(sentinel, ext, s => { invoked = true; s.WriteByte(1); }, ext);
                    throw new InvalidOperationException("Accepted a .slyn destination.");
                }
                catch (InvalidDataException ex) when (ex.Message == ext) { }
                Check(!invoked && File.ReadAllText(sentinel) == "original project", ext + " rejects a project before encoding");
                var target = Path.ChangeExtension(sentinel, ext.ToUpperInvariant());
                AssetFileExport.Write(target, ext, s => s.WriteByte(11), ext);
                try
                {
                    AssetFileExport.Write(target, ext, s => { s.WriteByte(22); throw new IOException("partial"); }, ext);
                    throw new InvalidOperationException("Expected an encoding failure.");
                }
                catch (IOException ex) when (ex.Message == "partial") { }
                Check(File.ReadAllBytes(target) is [11] && !Directory.EnumerateFiles(work, ".sly-export-*.tmp").Any(),
                    ext + " preserves original on failure");
                AssetFileExport.Write(target, ext, s => s.WriteByte(33), ext);
                Check(File.ReadAllBytes(target) is [33], ext + " replaces confirmed output with uppercase extension");
            }
            Run("language-" + language);
            Run("home");
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            var before = project;
            bool changed = modified;
            var sample = ModelBuilderDocument.Jetpack();
            var expectedName = T("Nieuw model", "New model");
            Check(WelcomeModelCaption.Text == T("Model bouwen", "Model Builder"), "Localized home button");
            OpenModal(WelcomeModelButton, editor =>
            {
                Blank(editor);
                Check(!editor.UndoEdit.IsEnabled && !editor.RedoEdit.IsEnabled, "Clean history");
                editor.SaveModel.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                Check(editor.IsVisible && editor.SavedDocument == null && editor.SavedGlb == null, "Empty save rejected");
                CaptureValueForm(editor, output, $"blank-{language}.png");
                var size = (editor.Width, editor.Height, editor.FontSize);
                editor.Width = editor.MinWidth;
                editor.Height = editor.MinHeight;
                editor.FontSize = 16;
                editor.UpdateLayout();
                CaptureValueForm(editor, output, $"blank-compact-{language}.png");
                foreach (Button button in editor.StarterShapes.Children)
                {
                    Inside(button, editor.InspectorScroll);
                    var caption = Caption(button);
                    Check(caption != null && caption.Text.Length > 0 && caption.Text == AutomationProperties.GetName(button),
                        "Visible and accessible " + button.Name);
                }
                Inside(editor.SaveModel, (FrameworkElement)editor.Content);
                Inside(editor.ExportGlb, (FrameworkElement)editor.Content);
                Check(editor.ViewportGrid.ActualHeight >= 130, "Usable compact viewport");
                (editor.Width, editor.Height, editor.FontSize) = size;
                editor.UpdateLayout();
                foreach (Button button in new[] { editor.SelectOrCreatePart, editor.FirstWedge, editor.FirstCylinder, editor.FirstPlane })
                {
                    Click(button);
                    var doc = editor.CaptureRecoveryModel()!;
                    Check(doc.Parts is [var first] && first.Shape.ToString() == (string)button.Tag &&
                        first.Translation == default && editor.PartList.SelectedIndex == 0 &&
                        editor.MeshVisual.Content?.Bounds.IsEmpty == false && editor.SaveModel.IsEnabled && editor.ExportGlb.IsEnabled,
                        "First shape and export " + button.Name);
                    var glb = doc.BuildGlb();
                    Click(editor.UndoEdit);
                    Blank(editor);
                    Click(editor.RedoEdit);
                    Check(editor.CaptureRecoveryModel()!.BuildGlb().SequenceEqual(glb), "Byte-identical redo " + button.Name);
                    Click(editor.RemovePart);
                    Blank(editor);
                    Click(editor.UndoEdit);
                    Click(editor.UndoEdit);
                }
                Click(editor.CreateJetpack);
                Check(editor.CaptureRecoveryModel()!.BuildGlb().SequenceEqual(sample.BuildGlb()), "Explicit Astra sample");
                Click(editor.UndoEdit);
                Blank(editor);
                editor.ModelName.Text = "Workshop";
                Click(editor.CreateJetpack);
                Check(editor.ModelName.Text == "Workshop", "Sample preserves custom name");
                Click(editor.UndoEdit);
                editor.ModelName.Text = expectedName;
                Blank(editor);
                editor.DialogResult = false;
            });
            Check(project == before && modified == changed, "Cancel leaves host untouched");

            StartProject("Model workshop", "SlyForge", false, includeSourceExamples: false);
            var original = CommitBuilderModel(sample, sample.BuildGlb());
            var oldGlb = ArtifactHash(project!.Entries[original]);
            var oldSource = ArtifactHash(project.Entries[ModelBuilderSourcePath(original)]);
            ShowEditedMesh(original, false);
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            Check(SelectedModelAsset == original, "Existing Astra asset selected");
            OpenModal(ToolbarBuilder, editor =>
            {
                Blank(editor);
                Click(editor.FirstCylinder);
                editor.ModelName.Clear();
                Check(!editor.SaveModel.IsEnabled && !editor.ExportGlb.IsEnabled, "Missing name blocks export");
                editor.ModelName.Text = sample.Name;
                CaptureValueForm(editor, output, $"first-cylinder-{language}.png");
                Click(editor.SaveModel);
                Check(!editor.IsVisible && editor.SavedGlb != null, "Apply a new model from the toolbar");
            });
            var added = SelectedModelAsset!;
            Check(added != null && added != original && modified, "Separate asset despite name collision");
            var file = Path.Combine(work, language + ".slyn");
            WriteProject(file, false);
            Open(file);
            Check(ArtifactHash(project!.Entries[original]) == oldGlb &&
                ArtifactHash(project.Entries[ModelBuilderSourcePath(original)]) == oldSource, "Original GLB and source intact");
            var saved = ModelBuilderDocument.Read(project.Entries[ModelBuilderSourcePath(added!)]);
            Check(saved.Parts is [{ Shape: ModelBuilderShape.Cylinder }] && saved.BuildGlb().SequenceEqual(project.Entries[added!]) &&
                !project.Entries.ContainsKey(JetpackProject.RecipePath), "Reopened standalone GLB with editable source");
            ShowEditedMesh(original, false);
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            OpenModal(PreviewEditModelButton, editor =>
            {
                Check(editor.CaptureRecoveryModel()!.BuildGlb().SequenceEqual(project!.Entries[original]) &&
                    editor.PartList.Items.Count == sample.Parts.Length && !editor.PlaceInScene.IsVisible, "Explicit edit opens original");
                editor.DialogResult = false;
            });
            Check(!modified && SelectedModelAsset == original, "Cancelling explicit edit keeps saved project clean");

            void Blank(ModelBuilderWindow editor)
            {
                editor.UpdateLayout();
                Check(editor.CaptureRecoveryModel() is { Parts.Length: 0, AttachmentPoints: null, DoorMotions: null } &&
                    editor.ModelName.Text == expectedName && editor.PartList.Items.Count == 0 && editor.PartList.SelectedIndex < 0 &&
                    editor.MeshVisual.Content is Model3DGroup { Children.Count: 0 } && editor.SlyReferenceVisual.Content == null &&
                    !editor.SaveModel.IsEnabled && !editor.ExportGlb.IsEnabled && !editor.RemovePart.IsEnabled &&
                    !editor.MeshTools.IsEnabled && !editor.FrameAll.IsEnabled && !editor.DuplicatePart.IsEnabled &&
                    !editor.AddJetpack.IsVisible && editor.StarterShapes.IsVisible && editor.BrowseModelParts.IsVisible,
                    "Empty grid, ready to create, no editable or exportable geometry");
            }

            void Inside(FrameworkElement child, FrameworkElement container)
            {
                var origin = child.TranslatePoint(default, container);
                Check(child.IsVisible && child.ActualWidth > 0 && child.ActualHeight > 0 &&
                    origin.X >= -1 && origin.Y >= -1 && origin.X + child.ActualWidth <= container.ActualWidth + 1 &&
                    origin.Y + child.ActualHeight <= container.ActualHeight + 1, $"Compact bounds {child.Name} at {origin}");
            }

            void OpenModal(Button command, Action<ModelBuilderWindow> test)
            {
                Exception? failure = null;
                bool visited = false;
                var pending = Dispatcher.InvokeAsync(() =>
                {
                    var modal = OwnedWindows.OfType<Window>().FirstOrDefault(w => w.IsVisible && w is ModelBuilderWindow);
                    if (modal is not ModelBuilderWindow editor) return;
                    visited = true;
                    try { editor.UpdateLayout(); test(editor); }
                    catch (Exception issue) { failure = issue; }
                    finally { if (editor.IsVisible) editor.CancelBlankSmoke(); }
                }, DispatcherPriority.ApplicationIdle);
                Click(command);
                pending.Abort();
                if (failure != null) throw new InvalidOperationException(command.Name + " · " + language, failure);
                Check(visited, "Opened Model Builder via " + command.Name);
            }

            void Check(bool success, string step)
            {
                if (!success) throw new InvalidDataException(language + " · " + step + " · " + Status.Text);
                log.Add("PASS " + language + " · " + step);
            }
        }
        File.WriteAllLines(Path.Combine(output, "model-blank-pass.txt"), log);

        static TextBlock? Caption(DependencyObject node)
        {
            if (node is TextBlock text) return text;
            for (int i = 0; i < VisualTreeHelper.GetChildrenCount(node); ++i)
                if (Caption(VisualTreeHelper.GetChild(node, i)) is { } result) return result;
            return null;
        }
        static void Click(Button button)
        {
            if (!button.IsEnabled || !button.IsVisible) throw new InvalidDataException("Unavailable action " + button.Name);
            button.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        }
    }
}

public partial class ModelBuilderWindow
{
    // A failing assertion must not leave the automation blocked on a discard prompt.
    internal void CancelBlankSmoke()
    {
        dirty = false;
        DialogResult = false;
    }
}
