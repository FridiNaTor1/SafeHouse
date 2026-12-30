using System.IO;
using System.Text.Json.Nodes;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;
using ICSharpCode.AvalonEdit;

namespace SlySdk.Native;

public partial class MainWindow
{
    private void SmokeModValueForms(string output)
    {
        Run("language-en");
        CreateModProject("Jetpack forms", "SlyForge", ModKinds().Single(template => template.Id == "gadgets"));
        var archive = project!;
        const string gadget = "gadget-definitions/jetpack.json";
        ModValueForm.SeedJetpack(archive);
        var layoutPath = ModValueForm.SourcePath(gadget);
        OpenText(gadget);
        var before = ModValueForm.ReadObject(archive.ReadText(gadget));
        WithDialog("Jetpack tuning", () => OpenModValueForm(gadget), dialog =>
        {
            CaptureValueForm(dialog, output, "value-form-jetpack.png");
            Input<TextBox>(dialog, "Fuel capacity").Text = "88";
            Input<CheckBox>(dialog, "Heat meter").IsChecked = false;
            Press(dialog, "Apply values");
        });
        var after = ModValueForm.ReadObject(archive.ReadText(gadget));
        before["fuelCapacity"] = 88;
        before["showHeatMeter"] = false;
        if (!JsonNode.DeepEquals(before, after) || CodeEditor.Text != archive.ReadText(gadget))
            throw new InvalidOperationException("The generated Jetpack form did not update only its edited values and refresh the script document.");

        const string generic = "data/lighting.json";
        archive.SetText(generic, """{"lighting":{"intensity":2.5,"shadow":false},"palette":["warm","cold"],"keep":17}""");
        var custom = new ModValueForm.Layout(1, generic, "Lighting values",
        [
            new("/lighting/intensity", "Intensity", Min: 0, Max: 10),
            new("/lighting/shadow", "Shadows"),
            new("/palette/0", "Primary color", Choices: [JsonValue.Create("warm")!, JsonValue.Create("cold")!])
        ]);
        WithDialog("Design value form", () => EditModValueForm(generic), dialog =>
        {
            var editor = FormElements<TextEditor>(dialog).Single();
            if (editor.SyntaxHighlighting is null) throw new InvalidOperationException("The layout editor did not highlight JSON.");
            editor.Text = ModValueForm.Serialize(custom);
            CaptureValueForm(dialog, output, "value-form-layout-json.png");
            Press(dialog, "Save layout");
        });
        var file = Path.Combine(output, "Value forms.slyn");
        WriteProject(file, false);
        var reopened = ProjectArchive.Load(file);
        if (reopened.ReadText(ModValueForm.SourcePath(generic)) != ModValueForm.Serialize(custom)
            || !reopened.Entries.ContainsKey(layoutPath))
            throw new InvalidOperationException("The author’s JSON form did not survive a .slyn round-trip.");
        Open(file);
        archive = project!;
        WithDialog("Lighting values", () => OpenModValueForm(generic), dialog =>
        {
            Input<TextBox>(dialog, "Intensity").Text = "12";
            Press(dialog, "Apply values");
            if (!dialog.IsVisible || ModValueForm.ReadObject(archive.ReadText(generic))["lighting"]!["intensity"]!.GetValue<decimal>() != 2.5m)
                throw new InvalidOperationException("An invalid number was applied.");
            Input<TextBox>(dialog, "Intensity").Text = "7.5";
            Input<CheckBox>(dialog, "Shadows").IsChecked = true;
            Input<ComboBox>(dialog, "Primary color").SelectedIndex = 1;
            Press(dialog, "Apply values");
        });
        var expected = ModValueForm.ReadObject("""{"lighting":{"intensity":7.5,"shadow":true},"palette":["cold","cold"],"keep":17}""");
        if (!JsonNode.DeepEquals(expected, ModValueForm.ReadObject(archive.ReadText(generic)))
            || SafeHouseGadgetDefinitions.PackageEntries(archive.Entries, archive.Manifest).Any(entry => ModValueForm.IsSource(entry.Path)))
            throw new InvalidOperationException("The custom form changed unrelated data or leaked into the runtime package.");

        SmokeVehicleImpactOptions(output);
        File.WriteAllText(Path.Combine(output, "value-forms-pass.txt"),
            "PASS · actual WPF JSON designer and generated forms · Jetpack and generic nested JSON · limits · preserved fields · .slyn round-trip · vehicle impacts EN/NL");
    }

    private void SmokeVehicleImpactOptions(string output)
    {
        const string settings = SafeHouseVehicleAppearance.SettingsPath;
        const string definition = "files/vehicles.json";
        CreateModProject("Vehicle options", "SlyForge", ModKinds().Single(template => template.Id == "rc-vehicle"));
        var archive = project!;
        var original = Export(archive);
        var initialSettings = archive.ReadText(settings);
        var defaults = ModValueForm.ReadObject(initialSettings);
        if (defaults.ContainsKey("hardImpactsOnly") || defaults.ContainsKey("pushGuards"))
            throw new InvalidOperationException("The legacy starter settings changed.");
        Check(original, false, false);
        var previous = (Hard: false, Push: false);
        Edit(english: true, hard: false, push: false);
        if (archive.ReadText(settings) != initialSettings)
            throw new InvalidOperationException("Applying the unchanged vehicle form rewrote the starter settings.");
        Edit(english: true, hard: true, push: false);
        Edit(english: false, hard: true, push: true);
        var file = Path.Combine(output, "Vehicle impact options.slyn");
        archive.Save(file);
        var enabled = Export(ProjectArchive.Load(file));
        Check(enabled, true, true);
        Edit(english: false, hard: false, push: true);
        Edit(english: true, hard: false, push: false);
        if (!original.SequenceEqual(Export(archive)))
            throw new InvalidOperationException("Switching both options off must restore the original vehicle bytes.");

        // A standalone behavior.2 project owns its vehicle JSON, including formatting and custom fields.
        var guest = ProjectArchive.Create("Canal Coupe GT", "SlyForge", "");
        guest.Manifest["guestBehavior"] = "vehicle";
        guest.Manifest["policyVersion"] = 2;
        var loose = JsonNode.Parse(enabled)!;
        var vehicle = loose["vehicles"]![0]!;
        vehicle["id"] = guest.Manifest["id"]!.GetValue<string>();
        vehicle["displayName"] = guest.Name;
        vehicle["model"] = "assets/models/vehicles/body.glb";
        vehicle["custom"] = 17;
        guest.SetText(definition, ModValueForm.Serialize(loose));
        var standalone = guest.Entries[definition].ToArray();
        guest.Entries[GuestVehicleLink.Body] = archive.Entries[SafeHouseVehicleAppearance.Read(archive)!.Asset];
        var guestFile = Path.Combine(output, "Standalone vehicle.slyn");
        guest.Save(guestFile);
        var loaded = ProjectArchive.Load(guestFile);
        if (SafeHouseVehicleAppearance.PackageEntries(loaded.Entries, loaded.Manifest).Any() ||
            !GuestBehavior.Assets(GuestBehavior.Kind(loaded), "canal-coupe-gt", GuestBehavior.Extended(loaded)).Contains(definition) ||
            !loaded.Entries[definition].SequenceEqual(standalone))
            throw new InvalidOperationException("The standalone vehicle definition was replaced or rewritten.");

        void Edit(bool english, bool hard, bool push)
        {
            Run(english ? "language-en" : "language-nl");
            WithDialog(english ? "Vehicle settings" : "Voertuiginstellingen", OpenVehicleSettings, dialog =>
            {
                var fixedOnly = Input<CheckBox>(dialog, english ? "Only fixed obstacles cause crash damage" : "Alleen botsingsschade bij vaste obstakels");
                var guards = Input<CheckBox>(dialog, english ? "Push guards without damage" : "Duw bewakers weg zonder schade");
                if (fixedOnly.IsChecked != previous.Hard || guards.IsChecked != previous.Push)
                    throw new InvalidOperationException("Vehicle impact settings changed on reopen.");
                fixedOnly.IsChecked = hard;
                guards.IsChecked = push;
                Press(dialog, english ? "Apply values" : "Pas waarden toe");
            });
            Check(Export(archive), hard, push);
            previous = (hard, push);
        }

        static byte[] Export(ProjectArchive source) =>
            SafeHouseVehicleAppearance.PackageEntries(source.Entries, source.Manifest).Single(entry => entry.Path == definition).Bytes;

        static void Check(byte[] bytes, bool hard, bool push)
        {
            var car = JsonNode.Parse(bytes)!["vehicles"]![0]!;
            var health = car["health"]!.AsObject();
            var guards = car["guardImpact"]!.AsObject();
            if (health.ContainsKey("hardImpactsOnly") != hard || hard && !health["hardImpactsOnly"]!.GetValue<bool>() ||
                guards.ContainsKey("pushOnly") != push || push && !guards["pushOnly"]!.GetValue<bool>() ||
                guards["damagePerKmh"]!.GetValue<double>() != (push ? 0 : 1.5))
                throw new InvalidOperationException("Unexpected vehicle impact policy or guard damage on export.");
        }
    }

    private void WithDialog(string title, Action show, Action<Window> inspect)
    {
        Exception? error = null;
        _ = Dispatcher.BeginInvoke(DispatcherPriority.Background, new Action(() =>
        {
            var popup = Application.Current.Windows.OfType<Window>().Single(window => window.Owner == this);
            try
            {
                if (popup.Title != title) throw new InvalidOperationException("The wrong editor dialog opened.");
                inspect(popup);
            }
            catch (Exception issue) { error = issue; }
            finally { if (popup.IsVisible) popup.DialogResult = false; }
        }));
        show();
        if (error is not null) throw new InvalidOperationException("Value form dialog check failed.", error);
    }

    private static T Input<T>(Window popup, string name) where T : FrameworkElement =>
        FormElements<T>(popup).Single(element => AutomationProperties.GetName(element) == name);

    private static void Press(Window window, string label) =>
        FormElements<Button>(window).Single(button => Equals(button.Content, label)).RaiseEvent(new RoutedEventArgs(Button.ClickEvent));

    private static IEnumerable<T> FormElements<T>(DependencyObject node) where T : DependencyObject
    {
        if (node is T element) yield return element;
        foreach (var child in LogicalTreeHelper.GetChildren(node).OfType<DependencyObject>())
            foreach (var match in FormElements<T>(child)) yield return match;
    }

    private static void CaptureValueForm(Window window, string output, string filename)
    {
        window.UpdateLayout();
        var visual = (FrameworkElement)VisualTreeHelper.GetChild(window, 0);
        var dpi = VisualTreeHelper.GetDpi(visual);
        var bitmap = new RenderTargetBitmap((int)Math.Ceiling(visual.ActualWidth * dpi.DpiScaleX), (int)Math.Ceiling(visual.ActualHeight * dpi.DpiScaleY),
            dpi.PixelsPerInchX, dpi.PixelsPerInchY, PixelFormats.Pbgra32);
        bitmap.Render(visual);
        var png = new PngBitmapEncoder();
        png.Frames.Add(BitmapFrame.Create(bitmap));
        using var stream = File.Create(Path.Combine(output, filename));
        png.Save(stream);
    }
}
