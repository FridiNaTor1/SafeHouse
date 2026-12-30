using System.Globalization;
using System.IO;
using System.IO.Compression;
using System.Reflection;
using System.Text.Json;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Threading;
using ICSharpCode.AvalonEdit;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeJetpackWalkthrough(string output, string audio, string coverFile)
    {
        Width = 1280;
        Height = 790;
        Run("language-nl");
        var pal = installedGames.Single(game => game.Region == "Europe");
        UseInstallation(pal);
        Show("home");
        await Capture(Shot("00-pallet-start"));

        const string title = "Outback Survey Jetpack";
        const string author = "SlyForge";
        const string source = "gadget-definitions/jetpack.json";
        var template = ModKinds().Single(kind => kind.Id == "gadgets");
        var picker = BuildNewProjectDialog();
        WithDialog("Nieuw modproject", () => picker.Dialog.ShowDialog(), dialog =>
        {
            picker.Search.Text = "Jetpack";
            picker.Templates.SelectedItem = picker.Templates.Items.OfType<ModKind>().Single(kind => kind.Id == template.Id);
            picker.Name.Text = title;
            picker.Author.Text = author;
            CaptureValueForm(dialog, output, "01-nieuw-jetpackproject.png");
            Press(dialog, "Project maken");
            if (dialog.IsVisible) throw new InvalidOperationException("The selected Jetpack template did not confirm.");
        });
        CreateModProject(picker.Name.Text, picker.Author.Text, (ModKind)picker.Templates.SelectedItem);
        var archive = project!;
        await Capture(Shot("02-jetpackproject"));

        WithDialog("Jetpack-waarden", () => OpenModValueForm(source), dialog =>
        {
            Input<TextBox>(dialog, "Brandstofcapaciteit").Text = "80";
            Input<TextBox>(dialog, "Hitte / sec").Text = "58";
            CaptureValueForm(dialog, output, "03-waardenformulier.png");
            Press(dialog, "Pas waarden toe");
        });
        WithDialog("Ontwerp waardenformulier", () => EditModValueForm(source), dialog =>
        {
            CaptureValueForm(dialog, output, "04-formulier-ontwerpen-in-json.png");
            Press(dialog, "Bewaar vormgeving");
        });

        Exception? settingsError = null;
        WithDialog("Eigen gadgets", () => ShowCustomGadgets(archive), dialog =>
        {
            Input<TextBox>(dialog, "Naam in gadgetmenu").Text = "Survey Jetpack";
            Input<TextBox>(dialog, "Beschrijving").Text = "Reach ledges in short bursts.";
            var soundSlots = FormElements<DockPanel>(dialog).Where(panel => panel.AllowDrop).ToArray();
            if (soundSlots.Length != SafeHouseGadgetSoundFiles.Events.Length)
                throw new InvalidOperationException("The real Jetpack settings window is missing audio drop slots.");
            for (int i = 0; i < soundSlots.Length; i++)
                DropWav(soundSlots[i], Path.Combine(audio, $"Jetpack QA {SafeHouseGadgetSoundFiles.Events[i]}.wav"));
            CaptureValueForm(dialog, output, "05-hud-en-wav-instellingen.png");

            _ = Dispatcher.BeginInvoke(DispatcherPriority.Background, new Action(() =>
            {
                var json = Application.Current.Windows.OfType<Window>().Single(window => window.Owner == dialog);
                try
                {
                    if (json.Title != "Gadget-JSON en vertalingen")
                        throw new InvalidOperationException("The real translation editor did not appear.");
                    var editor = FormElements<TextEditor>(json).Single();
                    var definition = SafeHouseGadgetDefinitions.ParseJson(editor.Text);
                    editor.Text = SafeHouseGadgetDefinitions.WriteJson(definition with
                    {
                        Localized = new Dictionary<string, SafeHouseGadgetDefinitions.LocalizedText>
                        {
                            ["nl"] = new("Verkennersjetpack", "Bereik richels in korte vluchten.")
                        }
                    });
                    CaptureValueForm(json, output, "06-vertalingen-in-gadget-json.png");
                    Press(json, "Pas JSON toe");
                }
                catch (Exception issue) { settingsError = issue; }
                finally { if (json.IsVisible) json.DialogResult = false; }
            }));
            Press(dialog, "JSON en talen…");
            if (settingsError is not null) throw new InvalidOperationException("Translation walkthrough failed.", settingsError);
            Press(dialog, "Pas toe in project");
        });

        OpenText(source);
        if (sourcePath != source || !CodeEditor.Text.Contains("80", StringComparison.Ordinal))
            throw new InvalidOperationException("The actual Jetpack source is not active.");
        await Capture(Shot("07-jetpackbron"));
        await OpenJetpackSly();
        if (!BrowsingOriginalCharacters || AssetTiles.SelectedItem is not BrowserItem { Label: "Sly Cooper" })
            throw new InvalidOperationException("The original Sly entry was not selected.");
        await Capture(Shot("08-originele-sly-rig-en-clips"));

        var cover = SafeHouseModCover.Import(coverFile);
        archive.SetCover(SafeHouseModCover.ProjectPath(cover), cover);
        ProjectDetails? details = null;
        Show("overview");
        WithDialog("Bouw Jetpack-mod", () => details = PromptProjectMetadata(archive, forExport: true), dialog =>
        {
            Input<TextBox>(dialog, "Versie").Text = "1.1.0";
            Input<TextBox>(dialog, "Korte beschrijving").Text =
                "Vlieg in korte stoten met Sly. Brandstof, hitte, geluid en vertalingen zijn instelbaar.";
            CaptureValueForm(dialog, output, "10-exportgegevens-en-omslag.png");
            Press(dialog, "Verder…");
        });
        if (details is null || !ApplyProjectMetadata(archive, details))
            throw new InvalidOperationException("The real export details did not return valid changes.");
        var projectFile = Path.Combine(output, title + ".slyn");
        var modFile = Path.Combine(output, title + ".sly3mod");
        WriteProject(projectFile, false);
        await SafeHouseWorldMods.Build(pal, [], archive.Manifest, GetTextureReplacements(archive), modFile,
            cover: SafeHouseModCover.ReadFrom(archive), assetEntries: archive.Entries);
        RecordPackageExport(modFile, archive);
        LogBuild($"Mod geëxporteerd · {modFile}");
        await Capture(Shot("11-gebouwd-modpakket"));

        var reopened = ProjectArchive.Load(projectFile);
        var saved = SafeHouseGadgetDefinitions.Read(reopened)["jetpack"];
        if (saved.FuelCapacity != 80 || saved.HeatPerSecond != 58 || saved.Localized?["nl"].Name != "Verkennersjetpack"
            || !reopened.Entries.ContainsKey(ModValueForm.SourcePath(source)))
            throw new InvalidOperationException("The editable project lost its authored data after reopening.");
        using var package = ZipFile.OpenRead(modFile);
        var definitionEntry = package.Entries.Single(entry => entry.FullName.EndsWith("/jetpack.json", StringComparison.Ordinal));
        using var jsonStream = definitionEntry.Open();
        using var jsonResult = JsonDocument.Parse(jsonStream);
        if (package.GetEntry(SafeHouseModCover.EntryName) is null
            || jsonResult.RootElement.GetProperty("fuelCapacity").GetDouble() != saved.FuelCapacity
            || SafeHouseGadgetSoundFiles.Events.Any(cue => package.Entries.All(entry =>
                !entry.FullName.EndsWith("/Audio/jetpack-" + cue + ".wav", StringComparison.Ordinal))))
            throw new InvalidOperationException("The package did not include the edited value, cover or imported WAVs.");
        File.WriteAllText(Path.Combine(output, "jetpack-walkthrough-pass.txt"),
            $"PASS · real Jetpack template · generated value form · WAV drops · localized gadget source · PAL package and .slyn round-trip\n{modFile}");
        Run("help-gadget-runtime");
        await Capture(Shot("09-cpp-runtimereferentie"));

        string Shot(string name) => Path.Combine(output, name + ".png");

        static void DropWav(DockPanel slot, string path)
        {
            // WPF's drop-event constructor is internal. Exercise the actual target handler
            // in the test window without emitting input on the user's desktop.
            var data = new DataObject(DataFormats.FileDrop, new[] { path });
            if (Activator.CreateInstance(typeof(DragEventArgs), BindingFlags.Instance | BindingFlags.NonPublic,
                    null, [data, DragDropKeyStates.None, DragDropEffects.Copy, slot, new Point()], CultureInfo.InvariantCulture)
                is not DragEventArgs args)
                throw new InvalidOperationException("Could not construct the WPF file drop event.");
            args.RoutedEvent = DragDrop.DropEvent;
            slot.RaiseEvent(args);
        }
    }
}
