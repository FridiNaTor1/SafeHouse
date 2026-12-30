using System.IO;
using System.IO.Compression;
using System.Text.Json.Nodes;
using System.Windows;
using System.Windows.Controls;
using Microsoft.Win32;

namespace SlySdk.Native;

public partial class MainWindow
{
    private static IEnumerable<string> BehaviorAssets(ProjectArchive? archive, string extension)
    {
        if (archive is null || !GuestWorkspace.IsGuest(archive) || GuestBehavior.Kind(archive) is not { } kind) yield break;
        foreach (var path in GuestBehavior.Assets(kind, archive.Manifest["id"]!.ToString(),GuestBehavior.Extended(archive)))
            if (path.EndsWith(extension, StringComparison.OrdinalIgnoreCase) && archive.Entries.ContainsKey(path))
                yield return path;
    }

    private void ImportBehaviorProject(string kind, string label)
    {
        var sample = kind=="dashboard" ? "Survey Jetpack" : label;
        var original = OpenFile(T($"Kies het originele {sample}-voorbeeld (.sly3mod)",
            $"Select the original {sample} sample (.sly3mod)"), "Sly 3 mod|*.sly3mod");
        if (original is null) return;
        if (kind != "dashboard")
        {
            var picker = new SaveFileDialog { Filter = "SlyForge C++|*.slyn", FileName = label + ".slyn", DefaultExt = ".slyn",
                Title = T("Kies een eigen naam voor een aparte mod-ID en projectmap.", "Choose a new name for a separate mod ID and project folder.") };
            if (picker.ShowDialog(this) != true) return;
            var name = Path.GetFileNameWithoutExtension(picker.FileName);
            var custom = !string.Equals(name, label, StringComparison.Ordinal);
            var path = Path.Combine(Path.GetDirectoryName(picker.FileName)!, name, name + ".slyn");
            GuestGarage? garage = null;
            if (kind == "coupe")
            {
                var chooser = new GarageCardWindow(this, T, name);
                if (chooser.ShowDialog() != true) return;
                garage = chooser.Selection;
            }
            if (!ConfirmClose() || !LeavePlatformMode()) return;
            Open(GuestWorkspace.Create(path, kind, original, deriveIdentity:custom, garage:garage));
            return;
        }
        var folder = new OpenFolderDialog
        {
            Title = T($"Kies waar de nieuwe map ‘{label}’ komt", $"Choose where to create the new ‘{label}’ folder"),
            Multiselect = false
        };
        if (folder.ShowDialog(this) != true || !ConfirmClose() || !LeavePlatformMode()) return;
        var file = Path.Combine(folder.FolderName, label, label + ".slyn");
        var pair=GuestDashboard.Create(Path.GetDirectoryName(file)!,original);
        Open(pair.Provider);
        System.Windows.MessageBox.Show(this,T(
            $"Bouw en activeer eerst deze Jetpack in de modbibliotheek. Open daarna {pair.Consumer} en druk op {ShortcutKey("playtest")}.",
            $"Build and enable this Jetpack in the mod library first. Then open {pair.Consumer} and press {ShortcutKey("playtest")}."),
            "Jetpack + dashboard");
    }

    private void OpenBehaviorModel()
    {
        if (VehicleModelEdits.Linked(project)) { OpenLocalVehicleModel(); return; }
        if (BehaviorAssets(project, ".glb").FirstOrDefault() is not { } model) return;
        Show("assets");
        AssetSource.SelectedIndex = 0;
        BrowserQuery.Clear();
        RefreshBrowser();
        AssetTiles.SelectedItem = AssetTiles.Items.OfType<BrowserItem>().Single(item => item.Value == model);
    }

    private void SmokeVehicleMenu(string original)
    {
        foreach (bool english in new[] { false, true })
        {
            var editor = new GuestDependenciesWindow(this, (nl,en) => english ? en : nl, original)
                { Width = 650, Height = 395, FontSize = 15 };
            editor.Show();
            try
            {
                editor.UpdateLayout();
                if (!editor.VehicleMenu.IsVisible || editor.VehicleMenu.IsChecked != true || editor.Result != original
                    || editor.VehicleMenu.ActualWidth < editor.VehicleMenu.DesiredSize.Width - editor.VehicleMenu.Margin.Right - 1)
                    throw new InvalidOperationException("Missing or clipped vehicle menu option.");
                editor.Provider.IsChecked = true;
                Expect("hud.panel", "ui.menu", "services.provide");
                editor.HudPanel.IsChecked = false;
                Expect("ui.menu", "services.provide");
                editor.Examples.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                editor.UpdateLayout();
                if (!editor.ExampleCode.Text.Contains(GameApiCatalog.MenuExample) || editor.ExampleCode.Text.Contains("PanelResult")
                    || !editor.ExampleCode.Text.Contains(GameApiCatalog.GarageExample) || !editor.ExampleCode.Text.Contains("<sly/garage.h>")
                    || !editor.ExampleCode.IsVisible || editor.ExampleCode.ActualHeight < 38)
                    throw new InvalidOperationException("Expected scrollable menu-only C++ example.");
                editor.VehicleMenu.IsChecked = false;
                editor.Provider.IsChecked = false;
                Expect();
                editor.HudPanel.IsChecked = true;
                Expect("hud.panel");
                var legacy = new GuestDependenciesWindow(this, T, editor.Result);
                if (legacy.VehicleMenu.IsChecked != false || legacy.Result != editor.Result)
                    throw new InvalidOperationException("Opening an existing project added ui.menu.");
                legacy.Close();
                editor.VehicleMenu.IsChecked = true;
                Expect("hud.panel", "ui.menu");
                if (editor.Result != original) throw new InvalidOperationException("Menu option drifted on round trip.");
                editor.Examples.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                if (!editor.ExampleCode.Text.Contains(GameApiCatalog.MenuExample) || !editor.ExampleCode.Text.Contains(GameApiCatalog.PanelExample))
                    throw new InvalidOperationException("Missing combined menu and panel examples.");
            }
            finally { editor.Close(); }

            void Expect(params string[] options)
            {
                var grants = GuestLibrary.ReadPermissions(JsonNode.Parse(editor.Result)!.AsObject());
                if (!editor.Apply.IsEnabled || !grants.SequenceEqual(["runtime.basic", "behavior.vehicle", ..options]))
                    throw new InvalidOperationException("Invalid vehicle permission order.");
            }
        }
    }

    private void SmokeGaragePicker(string output, string car)
    {
        foreach (var language in new[] { "nl", "en" })
        {
            var picker = new GarageCardWindow(this, (nl,en) => language == "nl" ? nl : en, "Harbor Rider")
            {
                Width = language == "nl" ? 435 : 600, FontSize = language == "nl" ? 15 : 13
            };
            picker.Show();
            try
            {
                picker.UpdateLayout();
                for (int i = 0; i < GuestGarage.Icons.Length; ++i)
                {
                    picker.Icons.SelectedIndex = i;
                    if (picker.Selection.Icon != GuestGarage.Icons[i] || picker.Category.Text != GuestGarage.DefaultCategory(picker.Selection.Icon))
                        throw new InvalidOperationException("Garage icon and default category diverged.");
                }
                picker.Category.Text = "&2X";
                if (picker.Create.IsEnabled) throw new InvalidOperationException("Game markup accepted as a category.");
                picker.Category.Text = new string('é',16);
                if (picker.Create.IsEnabled) throw new InvalidOperationException("Oversized UTF-8 category.");
                picker.Category.Text = "City rides";
                picker.Icons.SelectedIndex = 2;
                picker.UpdateLayout();
                if (picker.Selection.Icon != "Bike" || picker.Selection.Category != "City rides" || !picker.Create.IsEnabled
                    || picker.Create.DesiredSize.Width > picker.Create.ActualWidth + 1)
                    throw new InvalidOperationException("Garage category lost or action clipped.");
                var preview = GuestWorkspace.CreateStarter("Harbor Rider", "coupe", car, deriveIdentity:true, garage:picker.Selection);
                if (!preview.ReadText("src/main.cpp").Contains("garage::Shape::Bike, \"City rides\", \"Harbor Rider\""))
                    throw new InvalidOperationException("Garage selection missing from starter code.");
                var surface = picker.Surface;
                var bitmap = new System.Windows.Media.Imaging.RenderTargetBitmap((int)surface.ActualWidth,(int)surface.ActualHeight,
                    96,96,System.Windows.Media.PixelFormats.Pbgra32);
                bitmap.Render(surface);
                var encoder = new System.Windows.Media.Imaging.PngBitmapEncoder();
                encoder.Frames.Add(System.Windows.Media.Imaging.BitmapFrame.Create(bitmap));
                using var stream = File.Create(Path.Combine(output,"garage-picker-" + language + ".png"));
                encoder.Save(stream);
            }
            finally { picker.Close(); }
        }
    }

    private async Task SmokeBehaviorProjects(string output, string pack, string car)
    {
        Width = 1280;
        Height = 720;
        var root = Path.GetFullPath(Path.Combine(output, Guid.NewGuid().ToString("N")));
        foreach (var (wrongKind, path) in new[] { ("coupe",pack), ("jetpack",car) })
        {
            try { GuestBehavior.FromSample(wrongKind,path); }
            catch (InvalidDataException) { continue; }
            throw new InvalidOperationException("Accepted the wrong behavior template.");
        }
        SmokeGaragePicker(output, car);
        var evidence = new List<string> { "PASS Six vehicle icons, custom category, UTF-8 validation and NL/EN picker" };
        foreach (var (kind, original) in new[] { ("jetpack", pack), ("coupe", car) })
        {
            Run(kind == "jetpack" ? "language-nl" : "language-en");
            var hash = GuestWorkspace.Hash(File.ReadAllBytes(original));
            var file = GuestWorkspace.Create(Path.Combine(root, kind, kind + ".slyn"), kind, original);
            Open(file);
            var json = BehaviorAssets(project, ".json").Single();
            var model = BehaviorAssets(project, ".glb").Single();
            if (sourcePath != "src/main.cpp" || !IsGuestProject || platformDeveloperMode || !GuestCompileButton.IsVisible
                || !VisibleScriptFiles().Contains(json) || VisibleScriptFiles().Any(path => IsCheckoutSource(path) || IsRuntimeReference(path)))
                throw new InvalidOperationException("The behavior project exposed incorrect sources.");
            using (var z = ZipFile.OpenRead(original))
            {
                if (z.GetEntry(GuestBuild.Module) != null)
                {
                    var template = GuestLibrary.Inspect(original);
                    if (template.Version != project!.Version || !template.Regions.SequenceEqual(project.Regions) ||
                        project.Entries.ContainsKey(GuestBuild.Module) || template.HasCover && SafeHouseModCover.TryPreview(project) == null)
                        throw new InvalidOperationException("The behavior sample version, region, sources or cover changed.");
                    evidence.Add("PASS format 3 · " + template.Id + " · local source, validated assets, region and cover");
                }
            }
            await SmokeGuestApi(output);
            if (kind == "coupe")
            {
                SmokeVehicleMenu(project!.ReadText(GuestWorkspace.Manifest));
                evidence.Add("PASS Vehicle menu grants, ordering, compact layout, examples and legacy opt-in");
            }
            CodeEditor.AppendText("\n// sample roundtrip\n");
            Run(ScriptFileAction + json);
            if (sourcePath != json || CodeEditor.IsReadOnly) throw new InvalidOperationException("Missing editable settings.");
            CodeEditor.AppendText("\n ");
            var edited = CodeEditor.Text;
            var bytes = project!.Entries[model];
            Run("save");
            Open(file);
            if (sourcePath != json || CodeEditor.Text != edited || project!.ReadText(json) != edited
                || !project.Entries[model].AsSpan().SequenceEqual(bytes) || File.ReadAllText(Path.Combine(Path.GetDirectoryName(file)!, json)) != edited)
                throw new InvalidOperationException("Reopening did not restore the edited settings and original GLB.");
            Run(ScriptFileAction + "src/main.cpp");
            if (sourcePath != "src/main.cpp" || !CodeEditor.Text.Contains("// sample roundtrip"))
                throw new InvalidOperationException("Reopening did not preserve the C++ edits.");
            await Capture(Path.Combine(output, kind + "-source.png"));
            Run("behavior-model");
            if (AssetTiles.SelectedItem is not BrowserItem { FromProject: true } tile || tile.Value != model
                || SceneVisual.Content?.Bounds.IsEmpty != false || ReadAsset(tile).Sum(part => part.Triangles) == 0)
                throw new InvalidOperationException("The project GLB did not render.");
            await Capture(Path.Combine(output, kind + "-model.png"));
            var result = await BuildActiveGuest() ?? throw new InvalidOperationException("Behavior build failed. " + Status.Text);
            var info = GuestLibrary.InspectBuild(result);
            if (result.UsesMenu != (kind == "coupe") || info.UsesMenu != result.UsesMenu)
                throw new InvalidOperationException("The menu permission did not match the sample type.");
            if (!result.UsesPanel || !info.UsesPanel)
                throw new InvalidOperationException("The new sample did not request its custom HUD panel.");
            using var package = ZipFile.OpenRead(result.Package);
            if (package.GetEntry(model)?.Length != bytes.Length || package.GetEntry(json) is not { Length: > 0 }
                || package.GetEntry("binaries/main.wasm") is not { Length: > 0 } || GuestWorkspace.Hash(File.ReadAllBytes(original)) != hash)
                throw new InvalidOperationException("Behavior package is incomplete or modified its input.");
            evidence.Add($"PASS {kind} source, settings, GLB preview, original preserved, WASM package {result.Sha256}");
        }
        File.WriteAllLines(Path.Combine(output, "behavior-projects-pass.txt"), evidence);
    }
}
