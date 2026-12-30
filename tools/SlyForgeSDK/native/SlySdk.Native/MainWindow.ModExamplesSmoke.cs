using System.IO;
using System.Text.Json.Nodes;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    // --smoke-examples-v2 <fresh local folder> needs the installed GuestSDK,
    // but no prior mod, game installation, build, launch or permission grant.
    private async Task SmokeExamplesV2(string output)
    {
        Directory.CreateDirectory(output);
        var report = new List<string>();
        var projects = new HashSet<Guid>();
        var run = Directory.CreateDirectory(Path.Combine(output, "projects-" + Guid.NewGuid().ToString("N")[..8])).FullName;
        foreach (var language in new[] { "nl", "en" })
        {
            Run("language-" + language);
            var choices = ProjectExamples();
            var dialog = CreateBeginnerExamplesDialog(choices);
            var picker = dialog.Examples;
            ExampleCard[] sources;
            dialog.Show();
            try
            {
                await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
                var header = Banner(dialog);
                Require(picker.SelectedItem is ExampleCard { Key: "newGuest" } && dialog.Create.IsEnabled,
                    "The first choice must work without game data or an existing mod.");
                var cards = picker.Items.Cast<ExampleCard>().ToArray();
                Require(cards.Select(c => c.Key).Distinct().Count() == cards.Length && cards.Length == choices.Length + 7 + ObjectSamples.All.Length,
                    "Missing or duplicate example.");
                Require(cards.Count(c => c.Source == T("Import uit .sly3mod", "Import from .sly3mod")) == 3,
                    "The supported package imports must remain available.");
                CheckPanel("start");
                dialog.Sources.SelectedItem = T("Zelfstandig · PAL + USA", "Standalone · PAL + USA");
                sources = picker.Items.Cast<ExampleCard>().ToArray();
                Require(sources.Length == 3 + ObjectSamples.All.Length && sources.All(c => IndependentExample(c.Key) && c.Available),
                    "Standalone filter returned an import, guide or unavailable project.");
                foreach (var card in sources)
                {
                    picker.SelectedItem = card;
                    dialog.UpdateLayout();
                    Require(dialog.Create.IsEnabled && dialog.SampleNotice.Visibility == Visibility.Visible, "Unavailable source " + card.Key);
                    if (ExampleObject(card.Key) is not null)
                        Require(dialog.PreviewArea.Visibility == Visibility.Visible && dialog.PreviewModel.Children.Count == 1,
                            "Model was not rendered for " + card.Key);
                    else
                    {
                        var preview = ((StackPanel)dialog.DetailScroll.Content).Children.OfType<Border>()
                            .Single(b => AutomationProperties.GetAutomationId(b) == "ModExamplePreview");
                        Require(preview.Visibility == Visibility.Visible && preview.Child is StackPanel code &&
                            code.Children.OfType<TextBlock>().Any(label => label.Text.Contains(ExampleSetting(card.Key).File)),
                            "Missing source preview for " + card.Key);
                    }
                }
                dialog.Search.Text = "C++ jetpack";
                Require(picker.Items.Count == 0 && !dialog.Create.IsEnabled, "An import was classified as a source starter.");
                dialog.Clear.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                dialog.Search.Text = "C++ Tide Runner";
                Require(picker.SelectedItem is ExampleCard { Key: "sdk.ship" }, "Cannot find the independent boat.");
                CheckPanel("boat");
                dialog.Width = 640;
                dialog.Height = 435;
                dialog.FontSize = 16;
                await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
                CheckPanel("compact");
                report.Add(language + " · gallery · " + cards.Length + " choices · " + sources.Length + " standalone");

                void CheckPanel(string phase)
                {
                    dialog.UpdateLayout();
                    Require(Inside(dialog, header.Blank) && Inside(dialog, header.Shader) && Inside(dialog, dialog.Create)
                        && picker.ActualHeight >= 60 && dialog.DetailScroll.ActualHeight >= 60
                        && dialog.DetailScroll.ScrollableWidth < 1, "Clipped controls at " + phase);
                    CaptureValueForm(dialog, output, $"examples-{language}-{phase}.png");
                }
            }
            finally { dialog.Close(); }

            foreach (var action in new[] { "blank-sdk", "shader-studio" })
            {
                var menu = CreateBeginnerExamplesDialog(choices);
                Modal(menu, () =>
                {
                    var banner = Banner(menu);
                    var button = action == "blank-sdk" ? banner.Blank : banner.Shader;
                    button.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                });
                Require(menu.GalleryAction == action, "Incorrect header route " + action);
            }

            // Exercise the real form, atomic project writer, loose files, workspace
            // reader and editor. Run one second copy in English to check isolation.
            foreach (var card in sources.Where(s => language == "nl" || s.Key == "newGuest"))
            {
                var setting = ExampleSetting(card.Key);
                if (setting.Maximum == 0)
                    Require((setting.Error(new string('A', 48), T) is null) == (card.Key == "newGuest") &&
                        setting.Error(new string('A', 49), T) != null, "Incorrect SDK text limit.");
                var form = NewExampleProjectDialog(card);
                var name = $"Example {projects.Count + 1}";
                var id = "qa-" + language + "-" + card.Key.ToLowerInvariant();
                var value = setting.Maximum == 0 ? "Port \"A\"" : "19";
                Modal(form, () =>
                {
                    form.ParentFolder.Text = run;
                    form.ProjectName.Text = "../not-a-project";
                    Require(!form.Create.IsEnabled, "Unsafe folder name accepted.");
                    form.ProjectName.Text = name;
                    var first = form.PackageId.Text;
                    form.NewId.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                    Require(GuestLibrary.ValidId(first) && first != form.PackageId.Text, "The regenerate ID button failed.");
                    form.PackageId.Text = "Bad ID";
                    Require(!form.Create.IsEnabled, "Invalid ID accepted.");
                    form.PackageId.Text = id;
                    form.Author.Text = "SDK test";
                    form.InitialValue.Text = setting.Maximum == 0 ? "&" : "0";
                    Require(!form.Create.IsEnabled, "Unsupported setting accepted.");
                    form.InitialValue.Text = value;
                    Require(form.Create.IsEnabled, form.Problem.Text);
                    if (card.Key is "newGuest" or "sdk.ship")
                        CaptureValueForm(form, output, $"example-new-{language}-{card.Key}.png");
                    Require(Inside(form, form.Create), "The form confirmation was clipped.");
                    form.Create.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                });
                var file = form.CreatedFile ?? throw new InvalidDataException("Creation failed. " + form.Problem.Text);
                var archive = ProjectArchive.Load(file);
                var workspace = GuestWorkspace.Load(archive, file);
                var manifest = JsonNode.Parse(archive.ReadText(GuestWorkspace.Manifest))!;
                Require(archive.Name == name && archive.Manifest["id"]?.ToString() == id && manifest["id"]?.ToString() == id &&
                    archive.Manifest["author"]?.ToString() == "SDK test" && archive.Regions.SequenceEqual(new[] { "Europe", "USA" }) &&
                    Guid.TryParse(archive.Manifest["projectGuid"]?.ToString(), out var guid) && projects.Add(guid) &&
                    JsonNode.DeepEquals(manifest["runtime"], GuestBehavior.Runtime(GuestBehavior.Kind(archive), id, GuestBehavior.Extended(archive))),
                    "Identity, ABI or region mismatch for " + card.Key);
                var expected = setting.Prefix + value.Replace("\"", "\\\"") + setting.Suffix;
                Require(archive.ReadText(setting.File).Contains(expected) && File.ReadAllText(workspace.Safe(setting.File)).Contains(expected),
                    "Custom setting missing in source " + card.Key);
                var hash = ProjectArchive.FileHash(file);
                try { GuestWorkspace.CreateRecovered(archive, file); throw new InvalidOperationException("Reused existing project folder."); }
                catch (IOException) { }
                Require(hash == ProjectArchive.FileHash(file), "Existing project changed.");
                Open(file);
                Require(IsGuestProject && sourcePath == GuestWorkspace.CppMain && !CodeEditor.IsReadOnly && projectPath == file,
                    "Project did not open with editable C++ source.");
                if (ExampleObject(card.Key) is { } spec)
                    Require(ObjectSamples.Of(archive) == spec && CanEditModelBuilderAsset(ObjectSamples.Model(archive))
                        && archive.ReadText("include/model_parts.hpp").Contains("node_actuator"), "Detached model " + card.Key);
                report.Add($"{language} · {card.Key} · {id} · {setting.File} · {file}");
            }
        }
        report.Add($"PASS · {projects.Count} distinct editable projects. No compiler or game started.");
        File.WriteAllLines(Path.Combine(output, "examples-v2-pass.txt"), report);

        static void Require(bool test, string message)
        {
            if (!test) throw new InvalidOperationException(message);
        }
        static ModGalleryHeader Banner(Window window) => ((Grid)window.Content).Children.OfType<ModGalleryHeader>().Single();
        static bool Inside(Window w, FrameworkElement control)
        {
            var end = control.TranslatePoint(new Point(control.ActualWidth, control.ActualHeight), w);
            return control.IsVisible && control.ActualWidth > 0 && end.X <= w.ActualWidth + 1 && end.Y <= w.ActualHeight + 1;
        }
        void Modal(Window window, Action click)
        {
            var operation = Dispatcher.InvokeAsync(() =>
            {
                try { click(); }
                finally { if (window.IsVisible) window.Close(); }
            }, DispatcherPriority.ApplicationIdle);
            var accepted = window.ShowDialog();
            operation.Task.GetAwaiter().GetResult();
            Require(accepted == true, window is ModExampleProjectWindow form ? form.Problem.Text : "Dialog was not accepted.");
        }
    }
}
