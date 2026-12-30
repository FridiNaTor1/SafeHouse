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
    private async Task SmokeHelloWorld(string output)
    {
        Run("language-en");
        await CheckProjectStatus();
        var picker = BuildNewProjectDialog();
        if (picker.Templates.SelectedItem is not ModKind { Id:"wasm" } || picker.HelloWorld.Visibility != Visibility.Collapsed)
            throw new InvalidOperationException("The C++ starter must not offer a second Lua starter.");
        picker.Templates.SelectedItem = picker.Templates.Items.OfType<ModKind>().First(k => k.Id == "hud-designer");
        if (picker.HelloWorld.Visibility != Visibility.Collapsed || !picker.CreateButton.IsEnabled)
            throw new InvalidOperationException("The HUD Designer must create a standalone C++ project.");
        picker.Templates.SelectedItem = picker.Templates.Items.OfType<ModKind>().First(k => k.Id == "ui-workshop");
        if (picker.HelloWorld.Visibility != Visibility.Collapsed || !picker.CreateButton.IsEnabled)
            throw new InvalidOperationException("The C++ menu template must be ready without a Lua starter.");
        picker.Templates.SelectedItem = picker.Templates.Items.OfType<ModKind>().First(k => k.Id == "world");
        picker.Templates.ScrollIntoView(picker.Templates.SelectedItem);
        picker.Dialog.Width = 495;
        picker.Dialog.Height = 390;
        picker.Dialog.Show();
        try
        {
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            if (picker.HelloWorld.IsChecked != false || !picker.HelloWorld.IsVisible || picker.HelloWorld.ActualHeight <= 0
                || picker.Templates.Items.Count != ModKinds().Length + 4 || picker.Templates.ActualHeight <= 25)
                throw new InvalidOperationException("The world template must show the optional Lua starter unchecked.");
            var surface = picker.Dialog;
            var dpi = VisualTreeHelper.GetDpi(surface);
            var image = new RenderTargetBitmap((int)Math.Ceiling(surface.ActualWidth * dpi.DpiScaleX),
                (int)Math.Ceiling(surface.ActualHeight * dpi.DpiScaleY), dpi.PixelsPerInchX, dpi.PixelsPerInchY, PixelFormats.Pbgra32);
            image.Render(surface);
            var png = new PngBitmapEncoder();
            png.Frames.Add(BitmapFrame.Create(image));
            using var imageFile = File.Create(Path.Combine(output, "hello-world-new-project.png"));
            png.Save(imageFile);
            picker.HelloWorld.IsChecked = true;
            picker.Templates.SelectedItem = picker.Templates.Items.OfType<ModKind>().First(k => k.Id == "custom");
            if (picker.HelloWorld.IsChecked != false) throw new InvalidOperationException("Blank projects must start without Lua.");
            picker.Templates.SelectedItem = picker.Templates.Items.OfType<ModKind>().First(k => k.Id == "model-project");
            if (picker.HelloWorld.IsChecked != false) throw new InvalidOperationException("Asset projects must start without Lua.");
            picker.Templates.SelectedItem = picker.Templates.Items.OfType<ModKind>().First(k => k.Id == "lua");
            if (picker.HelloWorld.IsChecked != true) throw new InvalidOperationException("The Lua starter lost its advertised script.");
            picker.Templates.SelectedItem = picker.Templates.Items.OfType<ModKind>().First(k => k.Id == "world");
            if (picker.HelloWorld.IsChecked != true) throw new InvalidOperationException("Lost the explicit Lua option.");
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
        }
        finally { picker.Dialog.Close(); }

        async Task CheckProjectStatus()
        {
            var games = installedGames;
            var currentGame = activeInstallation;
            try
            {
                foreach (var language in new[] { "en", "nl" })
                {
                    Run("language-" + language);
                    var setup = BuildNewProjectDialog();
                    setup.Dialog.Show();
                    try
                    {
                        await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
                        await setup.Setup.Checking;
                        if (setup.Setup.SelectedGame == null || !setup.Setup.Verified)
                            throw new InvalidOperationException("The installed preview could not verify the editor, runtime and compiler.");
                        var editions = setup.Setup.Children.OfType<ComboBox>().Single();
                        if (editions.Items.Count != 2) throw new InvalidOperationException("Missing edition in new project window.");
                        editions.SelectedIndex = 1 - editions.SelectedIndex;
                        if (setup.Setup.SelectedGame == currentGame || activeInstallation != currentGame)
                            throw new InvalidOperationException("Changing the wizard target must be tentative until creation.");
                        await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
                        CaptureValueForm(setup.Dialog, output, "new-cpp-" + language + ".png");
                        setup.Templates.SelectedItem = setup.Templates.Items.OfType<ModKind>().First(k => k.Id == "wasm-c");
                        if (setup.HelloWorld.Visibility != Visibility.Collapsed || !setup.CreateButton.IsEnabled)
                            throw new InvalidOperationException("Unexpected Lua code or disabled C starter.");
                        setup.Dialog.Width = 560;
                        setup.Dialog.Height = 435;
                        await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
                        CaptureValueForm(setup.Dialog, output, "new-c-small-" + language + ".png");
                    }
                    finally { setup.Dialog.Close(); }
                }
                installedGames = [];
                activeInstallation = null;
                var offline = BuildNewProjectDialog();
                offline.Dialog.Show();
                try
                {
                    await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
                    await offline.Setup.Checking;
                    if (offline.Setup.SelectedGame != null || !offline.CreateButton.IsEnabled)
                        throw new InvalidOperationException("Offline authoring requires a game.");
                    CaptureValueForm(offline.Dialog, output, "new-offline-nl.png");
                }
                finally { offline.Dialog.Close(); }
            }
            finally
            {
                installedGames = games;
                activeInstallation = currentGame;
                Run("language-en");
            }
        }

        var templates = ModKinds();
        var reports = new List<string>();
        var gameSession = Directory.CreateTempSubdirectory("sly-sdk-playtest-");
        try
        {
            foreach (var region in new[] { "Europe", "USA" })
            {
                var game = installedGames.Single(item => item.Region == region) with { RuntimePath = SafeHouseInstallations.BundledRuntimePath };
                UseInstallation(game);
                var folder = Directory.CreateDirectory(Path.Combine(output, region)).FullName;
                var world = game.Worlds.First(item => item.Code == "v_ext");
                DisplayWorld(game.Worlds.First(item => item.Code == "dvd_menu"));
                foreach (var template in templates)
                {
                    CreateModProject("Hello World " + template.Id, "SlyForge", template, includeHelloWorld: true);
                    if (project?.ReadText(SafeHouseLuaMods.ProjectSource) != SafeHouseLuaMods.HelloWorldSource)
                        throw new InvalidOperationException($"New template {template.Id} lost its editable starter.");
                    if (template.Id == "custom" && CurrentPlaytestWorld is not null)
                        throw new InvalidOperationException("The new Custom project retained the previous project's DVD menu.");
                    var filename = Path.Combine(folder, template.Id + ".slyn");
                    WriteProject(filename, export: false);
                    var archive = ProjectArchive.Load(filename);
                    if (archive.Category != template.Id || archive.ReadText(SafeHouseLuaMods.ProjectSource) != SafeHouseLuaMods.HelloWorldSource)
                        throw new InvalidDataException($"Template {template.Id} lost the code or its category on reopening.");
                    var package = Path.ChangeExtension(filename, ".sly3mod");
                    await SafeHouseLuaMods.Build(archive, game, [], new Dictionary<string, byte[]>(), package);
                    using (var zip = ZipFile.OpenRead(package))
                    using (var details = JsonDocument.Parse(zip.GetEntry("mod.json")!.Open()))
                    using (var source = new StreamReader(zip.GetEntry("scripts/main.lua")!.Open()))
                    {
                        if (details.RootElement.GetProperty("runtime").GetProperty("api").GetInt32() != 1
                            || source.ReadToEnd() != SafeHouseLuaMods.HelloWorldSource)
                            throw new InvalidDataException($"Template {template.Id} did not export the actual starter hook.");
                        if (template.Id == "gadgets" && !zip.Entries.Any(entry => entry.FullName.StartsWith("files/Gadgets/Definitions/", StringComparison.Ordinal)))
                            throw new InvalidDataException("Adding the Hello world script lost the native Jetpack definition.");
                        if (template.Id == "rc-vehicle" && (zip.GetEntry("files/vehicles.json") is null
                            || zip.GetEntry("files/assets/models/vehicles/rc-custom.glb") is null))
                            throw new InvalidDataException("Adding the Hello world script lost the drivable vehicle.");
                    }

                    if (template.Id == "custom")
                    {
                        var test = gameSession.CreateSubdirectory(region);
                        var packages = test.CreateSubdirectory("Profile/Mods/Packages");
                        ZipFile.ExtractToDirectory(package, Path.Combine(packages.FullName, "hello-world-custom"));
                        var result = await CaptureLuaGame(game, world, test, Path.Combine(folder, "hello-world-in-game.png"));
                        File.WriteAllText(Path.Combine(folder, "hello-world-in-game.log"), result);
                        if (!result.Contains("Hello world", StringComparison.Ordinal))
                            throw new InvalidOperationException($"SafeHouse {region} did not display the starter Lua message.");
                    }
                    reports.Add($"{region} · {template.Id} · editable Runtime.lua · SDK export");
                }

                CreateModProject("HUD replacement", "SlyForge", templates.Single(item => item.Id == "hud"), includeHelloWorld: true);
                if (CodeEditor.IsReadOnly || sourcePath != SafeHouseLuaMods.ProjectSource)
                    throw new InvalidOperationException("A fresh HUD project did not open its editable starter.");
                var acceptPreset = Dispatcher.InvokeAsync(() =>
                {
                    var dialog = OwnedWindows.OfType<Window>().Single(window => window.IsVisible && window.Title == "Create HUD message");
                    var form = (StackPanel)dialog.Content;
                    form.Children.OfType<TextBox>().Single().Text = "Welcome to my test level";
                    form.Children.OfType<StackPanel>().Last().Children.OfType<Button>().Single(button => button.IsDefault)
                        .RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                }, DispatcherPriority.ApplicationIdle);
                HudMessagePresetMenu.RaiseEvent(new RoutedEventArgs(MenuItem.ClickEvent));
                await acceptPreset.Task;
                if (!CodeEditor.Text.Contains("Welcome to my test level", StringComparison.Ordinal)
                    || project?.ReadText(SafeHouseLuaMods.ProjectSource) != CodeEditor.Text)
                    throw new InvalidOperationException("The explicit HUD wizard did not replace and refresh the stock starter.");
                CodeEditor.Text += "\n-- author edit\n";
                var authored = CodeEditor.Text;
                CreateHudMessage(world, "This should leave an existing author script alone");
                if (project?.ReadText(SafeHouseLuaMods.ProjectSource) != authored)
                    throw new InvalidOperationException("The HUD wizard overwrote an authored runtime script.");
            }

            CreateModProject("Blank without starter", "SlyForge", templates.Single(item => item.Id == "custom"), includeHelloWorld: false);
            if (project?.Entries.ContainsKey(SafeHouseLuaMods.ProjectSource) == true)
                throw new InvalidOperationException("Disabling Hello world did not leave the blank project unscripted.");
        }
        finally { SafeHousePlaytest.RemoveSession(gameSession); }

        File.WriteAllLines(Path.Combine(output, "hello-world-template-results.txt"), reports);
        File.WriteAllText(Path.Combine(output, "hello-world-pass.txt"),
            $"PASS · {reports.Count} editable project round-trips and SafeHouse SDK packages · real PAL and USA Hello world HUDs · opt-out · HUD wizard preserves authored scripts");
    }
}
