using System.IO;
using System.Text.Json.Nodes;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Media.Media3D;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    internal string VehicleProjectFolder => QuickStartWindow.ProjectParent(settings.Recent);

    private void OpenLogicVehicle(string file) => Try(() =>
    {
        if (guestCancellation != null || playtestRunning || savingNativeWorld || !ConfirmClose())
        {
            Log(T("Je voertuigkopie is bewaard. Open ze later via Bestand.", "Your vehicle copy was saved. Open it later from File.") + " · " + file);
            return;
        }
        Open(file);
        if (!SameProject(projectPath, file) || !IsGuestProject) return;
        var sample=ObjectSamples.Of(project);
        if (sample?.Ability==true)
        {
            OpenBehaviorModel();
            Log(PlaytestShortcut + T(" · Bouw en test je eigen gadget. Bewerk het model bij de projectonderdelen.",
                " · Build and test your gadget. Edit the model in the project assets."));
            return;
        }
        if(sample?.Road!=true) return;
        OpenBehaviorModel();
        Log(PlaytestShortcut + T(" · Bouw en test. Open de garage met L3 + R3. Pas het rijgedrag aan via het waardenformulier van vehicles.json.",
            " · Build and test. Open the garage with L3 + R3. Edit handling in the values form for vehicles.json."));
    });

    // WPF handoff and checkout proof only. No compiler, game, profile or grants.
    private void SmokeLogicVehicle(string output)
    {
        if (!IsSmokeTest()) throw new InvalidOperationException("Run the isolated smoke command.");
        var root = Directory.CreateDirectory(Path.Combine(output, "vehicles-" + Guid.NewGuid().ToString("N"))).FullName;
        var report = new List<string>();
        var ids = new HashSet<string>();
        static void Click(Button b)
        {
            if (!b.IsEnabled) throw new InvalidOperationException("Disabled control " + b.Name);
            b.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        }
        void Check(bool ok, string detail)
        {
            if (!ok) throw new InvalidDataException("Vehicle · " + detail);
            report.Add("PASS " + detail);
        }
        foreach (bool nl in new[] { true, false })
        {
            var tag = nl ? "nl" : "en";
            var folder = Directory.CreateDirectory(Path.Combine(root, tag)).FullName;
            var input = Path.Combine(folder, "input.glb");
            var logic = Path.Combine(folder, "source.slyn");
            var bytes = LogicStudioWindow.Shape("beacon");
            File.WriteAllBytes(input, bytes);
            var view = CreateLogicStudio(null, nl);
            view.ShowActivated = false;
            view.Show();
            Click(view.AddFirst);
            view.SaveTo(logic);
            var before = ProjectArchive.FileHash(logic);
            var snapshot = view.Document.Encode();
            void Visit(Action<LogicVehicleWindow> inspect)
            {
                var job = Dispatcher.InvokeAsync(() =>
                {
                    var editor = view.OwnedWindows.OfType<LogicVehicleWindow>().Single();
                    try { editor.SetFolder(folder); inspect(editor); }
                    finally { if (editor.IsVisible) editor.DialogResult = false; }
                }, DispatcherPriority.ApplicationIdle);
                Click(view.VehicleTool);
                if (job.Status == DispatcherOperationStatus.Pending)
                {
                    job.Abort();
                    throw new InvalidDataException("Missing vehicle picker. " + view.Notice.Text);
                }
                job.Task.GetAwaiter().GetResult();
            }

            Visit(w =>
            {
                Check(w.SourceModel.SelectedIndex == 1 && w.Create.IsEnabled && w.Vehicle.Content is Model3DGroup,
                    tag + " · selected prop fitted to car · " + w.Problem.Text);
                w.ProjectName.Text = "Cancelled";
                w.DialogResult = false;
            });
            Check(view.IsVisible && view.VehicleProject == null && !Directory.Exists(Path.Combine(folder, "Cancelled")),
                tag + " · cancelled without writing");
            Visit(w =>
            {
                w.FontSize = 16;
                w.Width = w.MinWidth;
                w.Height = 470;
                w.UpdateLayout();
                Check(Grid.GetRow(w.ControlsPanel) == 1 && w.Scroll.ScrollableHeight > 0 &&
                    w.Scroll.ExtentWidth <= w.Scroll.ViewportWidth + 1 &&
                    w.Create.IsVisible && w.Create.ActualWidth + 1 >= w.Create.DesiredSize.Width &&
                    w.Preview.Camera is OrthographicCamera { Width: > 0 }, tag + " · compact layout");
                CaptureValueForm(w, root, tag + "-compact.png");
                w.Width = 994;
                w.Height = 790;
                w.FontSize = 13;
                w.LoadModel(logic);
                Check(!w.Create.IsEnabled && w.Vehicle.Content == null, tag + " · invalid input clears preview");
                if (nl) w.SourceModel.SelectedIndex = 1;
                else
                {
                    w.LoadModel(input);
                    w.Chassis.SelectedIndex = 1;
                }
                var existing = Directory.CreateDirectory(Path.Combine(folder, "Existing"));
                var sentinel = Path.Combine(existing.FullName, "keep.bin");
                File.WriteAllBytes(sentinel, bytes);
                foreach (string bad in new[] { "Existing", "../wrong", "aux", "test.", new string('x', 49) })
                {
                    w.ProjectName.Text = bad;
                    Check(!w.Create.IsEnabled, tag + " · refused " + bad);
                }
                w.ProjectName.Text = "My Vehicle";
                if (nl) w.Fit.SelectedIndex = 1;
                Click(w.Turn);
                var sliders = FormElements<Slider>(w.TuningPanel).ToArray();
                var speed = sliders.Single(item => AutomationProperties.GetAutomationId(item) == "speedKmh");
                speed.Value = 48;
                Click(w.Defaults);
                Check(sliders.Length == 6 && speed.Value == (nl ? 40 : 27), tag + " · handling defaults");
                speed.Value = 46;
                w.UpdateLayout();
                Check(w.Create.IsEnabled && w.Vehicle.Content != null && File.ReadAllBytes(sentinel).SequenceEqual(bytes),
                    tag + " · valid vehicle · " + w.Problem.Text);
                CaptureValueForm(w, root, tag + "-vehicle.png");
                Click(w.Create);
                Check(w.CreatedFile != null, tag + " · checkout · " + w.Problem.Text);
            });
            var file = view.VehicleProject ?? throw new InvalidDataException("No handoff. " + view.Notice.Text);
            Check(!view.IsVisible && view.Document.Encode().SequenceEqual(snapshot) &&
                ProjectArchive.FileHash(logic) == before && File.ReadAllBytes(input).SequenceEqual(bytes),
                tag + " · original graph, project and GLB unchanged");
            var disk = ProjectDisk.Open(file);
            var archive = disk.Archive;
            var id = archive.Manifest["id"]!.ToString();
            var meta = GuestLibrary.Object(archive.Entries[GuestWorkspace.Manifest]);
            Check(disk.Guest != null && archive.Regions.SequenceEqual(["Europe", "USA"]) && ids.Add(id) &&
                id != view.Document.PackageId && !archive.Entries.ContainsKey(LogicDocument.Entry) &&
                ObjectSamples.Of(archive) == LogicVehicle.Road(!nl) && ObjectSamples.Mode(archive) == null &&
                JsonNode.DeepEquals(meta["runtime"], GuestBehavior.Runtime("coupe", id, true)) &&
                GuestLibrary.ReadPermissions(meta).SequenceEqual(["runtime.basic", "behavior.vehicle", "hud.panel", "ui.menu"]),
                tag + " · independent behavior.2 vehicle, PAL and USA · " + id);
            var glb = archive.Entries[GuestVehicleLink.Body];
            var draft = ModelBuilderDocument.Read(archive.Entries[LogicVehicle.Draft]);
            Check(glb.Length <= LogicVehicle.Limit && draft.BuildGlb().SequenceEqual(glb) &&
                draft.ArtifactSha256 == GuestWorkspace.Hash(glb) && draft.Parts.Count(p => p.Name.StartsWith("custom_")) == (nl ? 1 : 7) &&
                archive.ReadText("include/model_parts.hpp").Contains("node_actuator") &&
                archive.ReadText(GuestWorkspace.CppMain).Contains("handling::traction") &&
                archive.ReadText(GuestWorkspace.CppMain).Contains("DefineGarage"), tag + " · editable vehicle geometry and controller");
            var config = ModValueForm.ReadObject(archive.ReadText(LogicVehicle.Config));
            var vehicle = config["vehicles"]![0]!;
            var schema = ModValueForm.ParseLayout(ModValueForm.ReadLayout(archive, LogicVehicle.Config), LogicVehicle.Config);
            var fields = ModValueForm.Bind(schema, config).ToArray();
            Check(fields.Length == 6 && vehicle["id"]!.ToString() == id && vehicle["drive"]!["speedKmh"]!.GetValue<double>() == 46 &&
                vehicle["health"]!["hardImpactsOnly"]!.GetValue<bool>() && vehicle["guardImpact"]!["pushOnly"]!.GetValue<bool>() &&
                vehicle["guardImpact"]!["damagePerKmh"]!.GetValue<double>() == 0, tag + " · persisted drive settings and impact rules");
            var reused = false;
            try { GuestWorkspace.CreateRecovered(archive, file); reused = true; }
            catch (IOException) { }
            Check(!reused && ProjectDisk.Open(file).Revision == disk.Revision, tag + " · no replacement of existing checkout");
            OpenLogicVehicle(file);
            Check(IsGuestProject && SameProject(projectPath, file) && CanEditModelBuilderAsset(GuestVehicleLink.Body) &&
                current == "assets" && AssetTiles.SelectedItem is BrowserItem { Value: GuestVehicleLink.Body } &&
                ShortcutMap.Available("playtest", false, true, CanFocusEditor), tag + " · Studio asset selected and playtest shortcut routed");
            report.Add(file);
        }
        File.WriteAllLines(Path.Combine(output, "logic-vehicle-ok.txt"), report);
    }
}
