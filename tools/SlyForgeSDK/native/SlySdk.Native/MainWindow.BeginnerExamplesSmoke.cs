using System.IO;
using System.IO.Compression;
using System.Text.Json;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeBeginnerExamples(string output)
    {
        Width = 1280;
        Height = 800;
        var evidence = new List<string>();
        var args = Environment.GetCommandLineArgs();
        var regionFilter = Argument("--smoke-example-region");
        var kindFilter = Argument("--smoke-example-kinds")?.Split(',', StringSplitOptions.RemoveEmptyEntries);
        foreach (var region in new[] { "Europe", "USA" }.Where(region => regionFilter is null || region == regionFilter))
        {
            Run(region == "Europe" ? "language-nl" : "language-en");
            var game = installedGames.Single(item => item.Region == region) with { RuntimePath = SafeHouseInstallations.BundledRuntimePath };
            UseInstallation(game);
            var templates = ModKinds();
            var examples = ProjectExamples();
            if (examples.Select(choice => choice.Template.Id).Distinct().Count() != templates.Length)
                throw new InvalidOperationException("Each mod template must have exactly one example.");
            var folder = Directory.CreateDirectory(Path.Combine(output, region)).FullName;
            Run("home");
            var opened = false;
            _ = Dispatcher.InvokeAsync(() =>
            {
                var chooser = OwnedWindows.OfType<Window>().FirstOrDefault(window => window.IsVisible
                    && window.Title == T("Modvoorbeelden", "Mod Examples"));
                opened = chooser is not null;
                chooser?.Close();
            }, DispatcherPriority.ApplicationIdle);
            HubExamples.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            if (!opened) throw new InvalidOperationException("Welcome did not open the example picker.");
            await CaptureBeginnerExamples(folder, examples, region);
            foreach (var choice in examples.Where(item => kindFilter is null || kindFilter.Contains(item.Template.Id, StringComparer.Ordinal))
                .OrderByDescending(item => item.Template.Id == "gadgets"))
            {
                var kind = choice.Template.Id;
                await CreateBeginnerExample(choice, confirmExisting: false);
                var filename = Path.Combine(folder, SafeName(choice.Name));
                WriteProject(filename + ".slyn", export: false);
                var archive = ProjectArchive.Load(filename + ".slyn");
                string[] expected = kind is "world" or "ship" or "lighting" or "water" or "replace-model" or "missions"
                    or "stock-gadget" or "textures" or "player-model" ? [region] : ["Europe", "USA"];
                if (archive.Name != choice.Name || archive.Category != kind || !archive.Regions.SequenceEqual(expected))
                    throw new InvalidDataException("The generated .slyn project did not reopen with the selected example and edition.");

                var result = "guided project";
                var package = filename + ".sly3mod";
                if (kind == "textures")
                {
                    if (textureMappings.Count != 1 || !textureMappings.ContainsKey(BeginnerTextureAtlas))
                        throw new InvalidDataException("The original texture atlas is not mapped.");
                    WriteTexturePack(package);
                    result = "SafeHouse texture pack";
                }
                else if (kind is "lua" or "hud")
                {
                    if (archive.ReadText(SafeHouseLuaMods.ProjectSource) is not { Length: > 50 })
                        throw new InvalidDataException("The Lua example has no authored source.");
                    await SafeHouseLuaMods.Build(archive, game, [], new Dictionary<string, byte[]>(), package);
                    result = "SafeHouse Lua mod";
                }
                else if (kind is "world" or "ship" or "lighting" or "water" or "replace-model" or "missions" or "stock-gadget" or "gadgets" or "rc-vehicle")
                {
                    var existingWorlds = SafeHouseNativeWorldProject.Read(archive, game);
                    var drafts = archive.ReadText(WorldEditsPath) is { Length: > 0 } stored
                        ? JsonSerializer.Deserialize<SafeHouseWorldMods.Draft[]>(stored)!
                        : [];
                    if (kind is "ship" or "lighting" or "water" or "missions" && existingWorlds.Length != 1)
                        throw new InvalidDataException("A native example has not captured a genuine world change.");
                    await SafeHouseWorldMods.Build(game, drafts, archive.Manifest, new Dictionary<string, byte[]>(), package,
                        assetEntries: archive.Entries, nativeWorlds: existingWorlds);
                    result = "SafeHouse mod";
                }
                else if (kind is "custom" or "model-project" or "material-preview")
                {
                    if (archive.Entries.Keys.Count(path => path.StartsWith("data/ModelBuilder/", StringComparison.Ordinal)) != 1
                        || !archive.Entries.Keys.Any(path => path.EndsWith(".glb", StringComparison.Ordinal)))
                        throw new InvalidDataException("The example needs both its editable model and its GLB.");
                    result = "SDK scene or GLB";
                }

                if (File.Exists(package))
                {
                    using var zip = ZipFile.OpenRead(package);
                    using var manifest = JsonDocument.Parse(zip.GetEntry("mod.json")!.Open());
                    if (!manifest.RootElement.GetProperty("regions").EnumerateArray().Select(value => value.GetString()).SequenceEqual(expected))
                        throw new InvalidDataException("The built example targets a different edition.");
                }
                evidence.Add($"{region} · {kind} · {result}");
                File.WriteAllLines(Path.Combine(output, "example-build-results.txt"), evidence);
            }
        }
        if (evidence.Count == 0) throw new InvalidOperationException("No example matched the smoke filters.");
        File.WriteAllText(Path.Combine(output, "beginner-examples-pass.txt"),
            $"PASS · complete example catalog · localized searchable chooser · {evidence.Count} verified regional projects");

        string? Argument(string flag)
        {
            var index = Array.IndexOf(args, flag);
            return index >= 0 && index < args.Length - 1 ? args[index + 1] : null;
        }
    }

    private async Task CaptureBeginnerExamples(string folder, ExampleChoice[] choices, string region)
    {
        var dialog = CreateBeginnerExamplesDialog(choices);
        var selection = dialog.Examples;
        dialog.Show();
        try
        {
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            var search = dialog.Search;
            search.Text = region == "Europe" ? "tegelatlas" : "tile atlas";
            if (selection.Items.Count != 1 || selection.SelectedItem is not ExampleCard { Key: "textures" })
                throw new InvalidOperationException("The example search did not return the localized texture example.");
            search.Text = "C++ jetpack";
            if (selection.Items.Count != 2 || selection.Items.OfType<ExampleCard>().Any(row => !row.Requirement.Contains("v1")))
                throw new InvalidOperationException("Missing C++ import requirements.");
            search.Clear();
            if (selection.Items.Count != choices.Length + 7 + ObjectSamples.All.Length || dialog.Categories.Items.Count != 8)
                throw new InvalidOperationException("Missing categories or examples.");
            var ship = selection.Items.OfType<ExampleCard>().Single(row => row.Key == "ship");
            selection.SelectedItem = ship;
            selection.ScrollIntoView(ship);
            await Capture("mod-examples.png");
            dialog.Tools.SelectedItem = "C++ · WASM";
            if (selection.Items.Count != 6 || selection.Items.OfType<ExampleCard>().Any(row => !row.Key.EndsWith("Guest")))
                throw new InvalidOperationException("The C++ WASM filter should return three imports and three source starters.");
            search.Text = "coupe";
            if (selection.SelectedItem is not ExampleCard { Key: "newCoupeGuest" } || !dialog.Create.IsEnabled)
                throw new InvalidOperationException("The C++ vehicle import action is not available.");
            await Capture("cpp-import.png");
            dialog.Sources.SelectedItem = T("Zelfstandig · PAL + USA", "Standalone · PAL + USA");
            if (selection.HasItems || dialog.Create.IsEnabled || !dialog.Empty.IsVisible)
                throw new InvalidOperationException("Incompatible filters should not allow project creation.");
            search.Text = "Pulse Workshop";
            if (selection.Items.Count != 1 || selection.SelectedItem is not ExampleCard { Key: "newUiWorkshopGuest" } || !dialog.Create.IsEnabled)
                throw new InvalidOperationException("Built-in C++ UI sample is missing.");
            search.Text = region == "Europe" ? "beeldhoek" : "speed camera";
            if (selection.Items.Count != 1 || selection.SelectedItem is not ExampleCard { Key: "newCameraGuest" } || !dialog.Create.IsEnabled)
                throw new InvalidOperationException("Built-in C++ camera sample is missing.");
            dialog.Clear.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            dialog.Width = 640;
            dialog.Height = 435;
            dialog.FontSize = 16;
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            dialog.SmallCategory.SelectedIndex = Enumerable.Range(0, dialog.SmallCategory.Items.Count)
                .Single(index => dialog.SmallCategory.Items[index].ToString() == ship.Category);
            if (!dialog.SmallCategory.IsVisible || dialog.CategoryPane.IsVisible || !selection.Items.Contains(ship)
                || selection.Items.OfType<ExampleCard>().Any(row => row.Category != ship.Category))
                throw new InvalidOperationException("Compact category selector not synchronized.");
            selection.SelectedItem = ship;
            await Capture("compact.png");
        }
        finally { dialog.Close(); }

        async Task Capture(string filename)
        {
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            var corner = dialog.Create.TranslatePoint(new Point(dialog.Create.ActualWidth, dialog.Create.ActualHeight), dialog);
            if (dialog.Create.ActualWidth <= 0 || corner.X > dialog.ActualWidth || corner.Y > dialog.ActualHeight
                || selection.ActualHeight < 60 || dialog.DetailScroll.ActualHeight < 60)
                throw new InvalidOperationException("Example list, description or action was clipped.");
            var dpi = VisualTreeHelper.GetDpi(dialog);
            var width = (int)Math.Ceiling(dialog.ActualWidth * dpi.DpiScaleX);
            var height = (int)Math.Ceiling(dialog.ActualHeight * dpi.DpiScaleY);
            var bitmap = new RenderTargetBitmap(width, height, dpi.PixelsPerInchX, dpi.PixelsPerInchY, PixelFormats.Pbgra32);
            bitmap.Render(dialog);
            var encoder = new PngBitmapEncoder();
            encoder.Frames.Add(BitmapFrame.Create(bitmap));
            using var stream = File.Create(Path.Combine(folder, filename));
            encoder.Save(stream);
        }
    }
}
