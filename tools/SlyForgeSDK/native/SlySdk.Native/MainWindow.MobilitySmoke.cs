using System.IO;
using System.Text.Json.Nodes;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media.Media3D;

namespace SlySdk.Native;

public partial class MainWindow
{
    // A real WPF picker plus the same project factory and on-disk checkout as the
    // command. No game installation, compilation, permission grant or user project.
    private void SmokeMobilityStudio(string output)
    {
        var root = Directory.CreateDirectory(Path.Combine(output, "vehicles-" + Guid.NewGuid().ToString("N"))).FullName;
        var before = (project, projectPath, modified);
        var report = new List<string>();
        var cancelled = Path.Combine(root, "Cancelled", "Cancelled.slyn");
        WithDialog(T("Voertuigen", "Vehicles") + " · SlyForge Studio",
            () => OpenMobilityStudio(cancelled, "Studio"), dialog =>
            {
                var picker = (MobilityWindow)dialog;
                picker.Flight.IsChecked = true;
                Check(picker.FileName == cancelled && picker.Spec?.Kind == "biplane", "modal project handoff");
                picker.DialogResult = false;
            });
        Check(!Directory.Exists(Path.GetDirectoryName(cancelled)), "cancel created a project");
        foreach (var language in new[] { "nl", "en" })
        {
            string Text(string nl, string en) => language == "nl" ? nl : en;
            var parent = Directory.CreateDirectory(Path.Combine(root, language)).FullName;
            var view = new MobilityWindow(this, Text, parent, "F8") { FontSize = 16 };
            view.Show();
            try
            {
                Check(view.Headline.Text == Text("Voertuigen", "Vehicles"), "language");
                foreach (var (domain, choice, kind, mode) in new (RadioButton, RadioButton, string, string?)[]
                {
                    (view.Road, view.Car, "rc-car", null), (view.Road, view.Truck, "dump-truck", null),
                    (view.Water, view.Ship, "ship", "water"), (view.Flight, view.Plane, "biplane", "air"),
                    (view.Flight, view.Rotor, "rc-helicopter", "air")
                })
                {
                    domain.IsChecked = true;
                    view.UpdateLayout();
                    Check(choice.IsVisible, kind + " hidden");
                    choice.IsChecked = true;
                    view.UpdateLayout();
                    Check(view.Spec?.Kind == kind && view.Create.IsEnabled && view.Route.IsVisible == (mode != null),
                        "wrong starter or editor list " + kind);
                    Check(view.Vehicle.Content is Model3DGroup model && !model.Bounds.IsEmpty &&
                          view.Preview.Camera is OrthographicCamera { Width: > 0 }, "missing preview " + kind);
                    Check(view.Instructions.Text.Contains(mode == null ? "L3 + R3" : "F8"), "wrong test route");
                    view.Geometry.IsChecked = true;
                    Check(view.OpenSource == null, "model entry");
                    view.Controls.IsChecked = true;
                    Check(view.OpenSource == GuestWorkspace.CppMain, "controller entry");
                    view.Actuator.IsChecked = true;
                    Check(view.OpenSource == "src/object_control.cpp", "part entry");
                    if (mode != null)
                    {
                        view.Route.IsChecked = true;
                        Check(view.OpenSource == "src/pilot.cpp", "route entry");
                    }
                    CaptureValueForm(view, output, $"mobility-{language}-{kind}.png");
                    var archive = MobilityArchive(view, "SlyForge");
                    var file = SaveMobilityProject(archive, view.FileName);
                    var disk = ProjectDisk.Open(file);
                    var p = disk.Archive;
                    Check(disk.Guest != null && p.Regions.SequenceEqual(["Europe", "USA"]) &&
                          ObjectSamples.Of(p)?.Kind == kind && ObjectSamples.Mode(p) == mode, "reopen " + kind);
                    var asset = ObjectSamples.Model(p);
                    var draft = ModelBuilderDocument.Read(p.Entries[ModelBuilderSourcePath(asset)]);
                    Check(draft.BuildGlb().SequenceEqual(p.Entries[asset]) &&
                          draft.Parts.Any(part => part.Name == "actuator") &&
                          p.ReadText("include/model_parts.hpp").Contains("node_actuator"), "editable GLB and binding");
                    var code = p.ReadText(GuestWorkspace.CppMain);
                    Check(view.Example.IsChecked == false && !code.Contains(view.Spec!.Title), "template chosen by default");
                    var edited = draft with { Parts = [.. draft.Parts.Reverse()] };
                    var previousMap = p.ReadText("include/model_parts.hpp");
                    ObjectSamples.Refresh(p, asset, edited.BuildGlb());
                    Check(previousMap != p.ReadText("include/model_parts.hpp"), "model edit did not refresh the C++ node map");
                    view.Example.IsChecked = true;
                    var example = MobilityArchive(view, "SlyForge");
                    Check(example.ReadText(GuestWorkspace.CppMain).Contains(view.Spec!.Title) &&
                          !example.Entries[asset].SequenceEqual(p.Entries[asset]), "example is not distinct");
                    view.Example.IsChecked = false;
                    var config = JsonNode.Parse(p.ReadText("files/vehicles.json"))!;
                    Check(mode == null
                        ? config["vehicles"]!.AsArray().Count == 1 && config["object"] == null &&
                          !p.Entries.ContainsKey("src/pilot.cpp") && code.Contains("DefineGarage")
                        : config["vehicles"]!.AsArray().Count == 0 && config["object"]!["mode"]!.ToString() == mode &&
                          p.ReadText("src/pilot.cpp").Contains("ObjectTriangle") &&
                          code.Contains(mode == "water" ? "ObjectWater" : "ObjectAir"), "C++ route " + kind);
                    var previous = disk.Revision;
                    var rejected = false;
                    try { SaveMobilityProject(archive, file); }
                    catch (Exception issue) when (issue is IOException or InvalidDataException) { rejected = true; }
                    Check(rejected && ProjectDisk.Open(file).Revision == previous, "existing project changed");
                    report.Add($"{language} · {kind} · {file}");
                }

                view.ProjectName.Text = "Personal vehicle";
                view.Road.IsChecked = true;
                Check(view.Truck.IsChecked == true && view.OpenSource != "src/pilot.cpp" &&
                      view.ProjectName.Text == "Personal vehicle", "remember choices and remove hidden pilot");
                foreach (var bad in new[] { "", "../escape", "aux", "test.", new string('a', 49) })
                {
                    view.ProjectName.Text = bad;
                    Check(!view.Create.IsEnabled && view.FileName == "", "unsafe destination");
                }
                view.ModelOnly.IsChecked = true;
                view.ProjectName.Text = "Empty";
                Check(view.Vehicle.Content == null && !view.Opening.IsVisible && view.OpenSource == null, "stale preview or source");
                var blank = ProjectDisk.Open(SaveMobilityProject(MobilityArchive(view, "Studio"), view.FileName));
                Check(blank.Guest == null && ReadProjectScene(blank.Archive).Count == 0 &&
                      !blank.Archive.Entries.Keys.Any(k => k.EndsWith(".glb") || k.EndsWith(".cpp")), "blank project");

                view.Import.IsChecked = true;
                view.ProjectName.Text = "Imported";
                Check(!view.Create.IsEnabled, "missing GLB");
                var local = Path.Combine(parent, "local.glb");
                var bytes = SampleObjectModels.Create("ship", "Studio").BuildGlb();
                File.WriteAllBytes(local, bytes);
                view.LoadModel(local);
                Check(view.Create.IsEnabled && view.Spec == null, "valid import");
                var imported = ProjectDisk.Open(SaveMobilityProject(MobilityArchive(view, "Studio"), view.FileName));
                var item = ReadProjectScene(imported.Archive).Single();
                Check(imported.Guest == null && imported.Archive.Entries[item.Asset].SequenceEqual(bytes) &&
                      File.ReadAllBytes(local).SequenceEqual(bytes) && !imported.Archive.Entries.ContainsKey("files/vehicles.json"),
                      "model-only GLB");
                File.WriteAllText(local, "invalid");
                view.ProjectName.Text = "Invalid";
                view.LoadModel(local);
                Check(view.Imported == null && view.Vehicle.Content == null && !view.Create.IsEnabled, "stale import");
                view.Water.IsChecked = true;
                view.Width = view.MinWidth;
                view.Height = 470;
                view.UpdateLayout();
                Check(view.Domains.Columns == 2 && Grid.GetRow(view.Card) == 1 && view.Scroll.ScrollableHeight > 0 &&
                      view.Create.ActualWidth + 1 >= view.Create.DesiredSize.Width - view.Create.Margin.Left &&
                      view.Scroll.ExtentWidth <= view.Scroll.ViewportWidth + 1,
                      "compact viewport or clipped action");
                CaptureValueForm(view, output, $"mobility-{language}-compact.png");
            }
            finally { view.Close(); }
        }
        Check(before == (project, projectPath, modified), "active project changed");
        File.WriteAllLines(Path.Combine(output, "mobility-ok.txt"), report);
        static void Check(bool success, string message)
        {
            if (!success) throw new InvalidDataException("Mobility · " + message);
        }
    }
}
