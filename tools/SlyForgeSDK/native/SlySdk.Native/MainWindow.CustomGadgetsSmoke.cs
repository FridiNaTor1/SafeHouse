using System.IO;
using System.IO.Compression;
using System.Text.Json;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;
using ICSharpCode.AvalonEdit;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeCustomGadgets(string output, string? audioInput = null)
    {
        foreach (var edition in new[] { "Europe", "USA" })
        {
            var game = installedGames.Single(item => item.Region == edition);
            UseInstallation(game);
            CreateModProject("Outback Survey Jetpack", "SlyForge", ModKinds().Single(template => template.Id == "gadgets"));
            var archive = project!;
            var starter = SafeHouseGadgetDefinitions.Read(archive).Single();
            if (starter.Key != "jetpack" || starter.Value != NewJetpack() || !HasCustomGadgetEdits)
                throw new InvalidOperationException("The Jetpack template did not provide an editable definition.");
            SeedJetpackExample(archive);
            var draft = SafeHouseGadgetDefinitions.Read(archive).Single();
            if (draft.Key != "jetpack" || draft.Value.Attachment is null
                || !archive.Entries.ContainsKey(SafeHouseGadgetModels.ProjectPath(draft.Key)) || !HasCustomGadgetEdits)
                throw new InvalidOperationException("The Jetpack example did not provide its attachment model.");
            var jetpack = draft.Value with
            {
                Name = "Survey Jetpack",
                Description = "Reach ledges in short bursts. Let the jetpack cool between climbs.",
                FuelCapacity = 80,
                Localized = new Dictionary<string, SafeHouseGadgetDefinitions.LocalizedText>
                {
                    ["nl"] = new("Verkennersjetpack", "Bereik richels in korte vluchten. Laat de jetpack tussendoor afkoelen."),
                    ["fr"] = new("Jetpack de reconnaissance", "Atteignez les rebords par petites impulsions.")
                }
            };
            if (!SafeHouseGadgetDefinitions.Save(archive, new Dictionary<string, SafeHouseGadgetDefinitions.Definition>
                { ["jetpack"] = jetpack }))
                throw new InvalidOperationException("The edited Jetpack was not saved to the project.");
            if (edition == "Europe")
            {
                SmokeGadgetPresentation(archive, output, jetpack);
                jetpack = SmokeGadgetAttachment(archive, output);
                await SmokeGadgetDismissal();
            }

            var path = Path.Combine(output, $"Jetpack {edition}.slyn");
            WriteProject(path, false);
            var reopened = ProjectArchive.Load(path);
            var stored = SafeHouseGadgetDefinitions.Read(reopened).Single().Value;
            if (SafeHouseGadgetDefinitions.WriteJson(stored) != SafeHouseGadgetDefinitions.WriteJson(jetpack)
                || !SafeHouseGadgetDefinitions.UsesExtendedHud(reopened))
                throw new InvalidOperationException("The Jetpack settings did not survive reopening the project.");

            var package = Path.Combine(output, $"Jetpack {edition}.sly3mod");
            await SafeHouseWorldMods.Build(game, [], reopened.Manifest, new Dictionary<string, byte[]>(), package,
                assetEntries: reopened.Entries);
            using var zip = ZipFile.OpenRead(package);
            using var manifestStream = zip.GetEntry("mod.json")!.Open();
            using var manifest = JsonDocument.Parse(manifestStream);
            var id = manifest.RootElement.GetProperty("id").GetString();
            using var definitionStream = (zip.GetEntry($"files/Gadgets/Definitions/{id}/jetpack.json")
                ?? throw new InvalidOperationException("No Jetpack definition in the mod package.")).Open();
            using var definition = JsonDocument.Parse(definitionStream);
            if (!manifest.RootElement.GetProperty("regions").EnumerateArray().Select(value => value.GetString()).SequenceEqual(["Europe", "USA"])
                || definition.RootElement.GetProperty("schema").GetInt32() != 1
                || definition.RootElement.GetProperty("behavior").GetString() != jetpack.Behavior
                || definition.RootElement.GetProperty("fuelCapacity").GetDouble() != jetpack.FuelCapacity
                || definition.RootElement.GetProperty("name").GetString() != jetpack.Name
                || definition.RootElement.GetProperty("localized").GetProperty("nl").GetProperty("name").GetString() != "Verkennersjetpack")
                throw new InvalidOperationException("The mod package lost the gadget settings or its intended edition.");
            var attachment = stored.Attachment ?? throw new InvalidOperationException("The Jetpack lost its model attachment.");
            var modelBytes = reopened.Entries[SafeHouseGadgetModels.ProjectPath("jetpack")];
            using (var modelFile = (zip.GetEntry($"files/Gadgets/Definitions/{id}/Models/{attachment.File}")
                ?? throw new InvalidOperationException("No Jetpack model in the exported package.")).Open())
            {
                var packagedBytes = new byte[modelBytes.Length];
                await modelFile.ReadExactlyAsync(packagedBytes);
                if (!packagedBytes.AsSpan().SequenceEqual(modelBytes) || modelFile.ReadByte() != -1)
                    throw new InvalidOperationException("The exported Jetpack model differs from the editable project.");
            }
            await SafeHouseWorldMods.Build(game, [], reopened.Manifest, new Dictionary<string, byte[]>(),
                Path.Combine(output, $"Jetpack Minimal HUD {edition}.sly3mod"),
                assetEntries: MinimumHudAssets(reopened, stored));
            if (audioInput is not null) await ExportSoundExample(game, reopened, stored, audioInput, output);
        }
        File.WriteAllText(Path.Combine(output, "custom-gadgets-pass.txt"),
            "PASS · Jetpack template · translated text · GLB drag/drop and placement · .slyn reopen · PAL and USA packages · minimal HUD exports");

        static IReadOnlyDictionary<string, byte[]> MinimumHudAssets(ProjectArchive archive, SafeHouseGadgetDefinitions.Definition stored)
        {
            var updates = stored with { ShowFuelPercent = false, ShowHeatMeter = false };
            SafeHouseGadgetDefinitions.Save(archive, new Dictionary<string, SafeHouseGadgetDefinitions.Definition>
                { ["jetpack"] = SafeHouseGadgetDefinitions.ParseJson(SafeHouseGadgetDefinitions.WriteJson(updates)) });
            return archive.Entries;
        }

        static async Task ExportSoundExample(SafeHouseInstallations.Installation game, ProjectArchive archive,
            SafeHouseGadgetDefinitions.Definition stored, string audioInput, string output)
        {
            var files = new Dictionary<string, byte[]>();
            var definition = stored with { HeatPerSecond = 58, ShowFuelPercent = null, ShowHeatMeter = null };
            foreach (var soundEvent in SafeHouseGadgetSoundFiles.Events)
            {
                var name = SafeHouseGadgetSoundFiles.FileName("jetpack", soundEvent);
                var source = Path.Combine(audioInput, $"Jetpack QA {soundEvent}.wav");
                files.Add(SafeHouseGadgetSoundFiles.ProjectPath("jetpack", soundEvent), SafeHouseGadgetSoundFiles.Import(source));
                definition = SafeHouseGadgetSoundFiles.WithFile(definition, soundEvent, name);
            }
            SafeHouseGadgetDefinitions.Save(archive, new Dictionary<string, SafeHouseGadgetDefinitions.Definition>
                { ["jetpack"] = definition }, files);
            var projectFile = Path.Combine(output, $"Jetpack Audio {game.Region}.slyn");
            archive.Save(projectFile);
            archive = ProjectArchive.Load(projectFile);
            var destination = Path.Combine(output, $"Jetpack Audio {game.Region}.sly3mod");
            await SafeHouseWorldMods.Build(game, [], archive.Manifest, new Dictionary<string, byte[]>(), destination, assetEntries: archive.Entries);
            using var package = ZipFile.OpenRead(destination);
            foreach (var (path, file) in files)
            {
                var name = Path.GetFileName(path);
                var entry = package.Entries.Single(entry => entry.FullName.EndsWith("/Audio/" + name, StringComparison.Ordinal));
                using var sound = entry.Open();
                var bytes = new byte[file.Length];
                await sound.ReadExactlyAsync(bytes);
                if (!bytes.AsSpan().SequenceEqual(file)) throw new InvalidOperationException("The exported WAV changed.");
            }
            var courier = stored with
            {
                Name = "Courier Jetpack", FuelCapacity = 55, LiftAcceleration = 980,
                StartSoundFile = null, StopSoundFile = null, OverheatSoundFile = null, Attachment = null
            };
            SafeHouseGadgetDefinitions.Save(archive, new Dictionary<string, SafeHouseGadgetDefinitions.Definition>
                { ["jetpack"] = definition, ["courier-jetpack"] = courier });
            await SafeHouseWorldMods.Build(game, [], archive.Manifest, new Dictionary<string, byte[]>(),
                Path.Combine(output, $"Jetpack Variants {game.Region}.sly3mod"), assetEntries: archive.Entries);
        }
    }

    private async Task SmokeGadgetDismissal()
    {
        Run("overview");
        var root = ProjectTree.Items.OfType<TreeViewItem>().Single();
        var settings = root.Items.OfType<TreeViewItem>().SelectMany(branch => branch.Items.OfType<TreeViewItem>())
            .Single(item => item.Tag as string == "custom-gadgets");
        var ownerState = WindowState;
        await Dismiss(cancelButton: true);
        await Dismiss(cancelButton: false);
        if (WindowState != ownerState || editingGadgetSettings)
            throw new InvalidOperationException("Closing the Jetpack settings changed or blocked the main window.");

        async Task Dismiss(bool cancelButton)
        {
            bool selectionReturned = false;
            var finished = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
            _ = Dispatcher.BeginInvoke(DispatcherPriority.ContextIdle, new Action(() =>
            {
                var popup = Application.Current.Windows.OfType<Window>().SingleOrDefault(window => window.Owner == this);
                try
                {
                    if (popup is null || !selectionReturned || popup.WindowStyle != WindowStyle.ToolWindow)
                        throw new InvalidOperationException("The Jetpack dialog did not open after tree selection returned.");
                    if (cancelButton)
                    {
                        var container = (DockPanel)popup.Content;
                        var actions = (DockPanel)container.Children[0];
                        var commands = actions.Children.OfType<StackPanel>().Single();
                        commands.Children.OfType<Button>().Single(button => button.IsCancel)
                            .RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                    }
                    else popup.Close();
                    if (popup.IsVisible) throw new InvalidOperationException("The Jetpack dialog did not close.");
                    finished.SetResult();
                }
                catch (Exception issue) { finished.SetException(issue); }
                finally { if (popup?.IsVisible == true) popup.Close(); }
            }));
            settings.IsSelected = true;
            selectionReturned = true;
            await finished.Task;
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
        }
    }

    private void SmokeGadgetPresentation(ProjectArchive archive, string output, SafeHouseGadgetDefinitions.Definition original)
    {
        Exception? error = null;
        Dispatcher.BeginInvoke(DispatcherPriority.Background, new Action(() =>
        {
            var gadget = Application.Current.Windows.OfType<Window>().Single(window => window.Owner == this);
            try
            {
                CaptureGadgetDialog(gadget, Path.Combine(output, "jetpack-settings.png"));
                var openJson = Elements<Button>(gadget).Single(button => button.Name == "EditGadgetJson");
                if (!openJson.IsEnabled) throw new InvalidOperationException("The gadget JSON button is disabled.");
                Dispatcher.BeginInvoke(DispatcherPriority.Background, new Action(() =>
                {
                    var json = Application.Current.Windows.OfType<Window>().Single(window => window.Owner == gadget);
                    try
                    {
                        var editor = Elements<TextEditor>(json).Single();
                        var selector = Elements<ComboBox>(json).Single();
                        selector.SelectedItem = GadgetLanguages.Single(language => language.Code == "de");
                        var add = Elements<Button>(json).Single(button => Equals(button.Content, T("Voeg vertaling toe", "Add translation")));
                        add.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                        if (editor.SyntaxHighlighting is null
                            || SafeHouseGadgetDefinitions.ParseJson(editor.Text).Localized?["de"].Name != original.Name)
                            throw new InvalidOperationException("The language picker did not add an editable JSON translation.");
                        CaptureGadgetDialog(json, Path.Combine(output, "jetpack-json-languages.png"));
                    }
                    catch (Exception issue) { error = issue; }
                    finally { json.DialogResult = false; }
                }));
                openJson.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            }
            catch (Exception issue) { error = issue; }
            finally { gadget.DialogResult = false; }
        }));
        ShowCustomGadgets(archive);
        if (error is not null) throw new InvalidOperationException("The gadget presentation dialog failed verification.", error);
        if (SafeHouseGadgetDefinitions.WriteJson(SafeHouseGadgetDefinitions.Read(archive).Single().Value)
            != SafeHouseGadgetDefinitions.WriteJson(original))
            throw new InvalidOperationException("A cancelled translation edit changed the project.");

        static IEnumerable<TElement> Elements<TElement>(DependencyObject root) where TElement : DependencyObject
        {
            if (root is TElement element) yield return element;
            foreach (var child in LogicalTreeHelper.GetChildren(root).OfType<DependencyObject>())
                foreach (var match in Elements<TElement>(child)) yield return match;
        }

        static void CaptureGadgetDialog(Window window, string path)
        {
            window.UpdateLayout();
            var surface = (FrameworkElement)VisualTreeHelper.GetChild(window, 0);
            var dpi = VisualTreeHelper.GetDpi(surface);
            var bitmap = new RenderTargetBitmap((int)Math.Ceiling(surface.ActualWidth * dpi.DpiScaleX),
                (int)Math.Ceiling(surface.ActualHeight * dpi.DpiScaleY), dpi.PixelsPerInchX, dpi.PixelsPerInchY, PixelFormats.Pbgra32);
            bitmap.Render(surface);
            var encoder = new PngBitmapEncoder();
            encoder.Frames.Add(BitmapFrame.Create(bitmap));
            using var stream = File.Create(path);
            encoder.Save(stream);
        }
    }
}
