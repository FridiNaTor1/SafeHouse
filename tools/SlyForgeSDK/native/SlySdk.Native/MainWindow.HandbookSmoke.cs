using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    // Also called by --smoke-runtime-catalog with its existing temporary guest.
    private async Task SmokeHandbook(string output)
    {
        var sdk = ApiLibraries(null).Single(e => e.Name == "sdk.h");
        if (sdk.HeaderText?.Contains("sly_hud_set_message", StringComparison.Ordinal) != true)
            throw new InvalidOperationException("The standalone SDK reference is missing its public declarations.");
        if (!IsGuestProject)
            Open(GuestWorkspace.Create(Path.Combine(output, "Handbook", "Handbook.slyn")));
        if (!IsGuestProject || project == null) throw new InvalidOperationException("Missing handbook smoke project.");
        var main = project.ReadText("src/main.cpp");
        var manifest = project.ReadText(GuestWorkspace.Manifest);
        var dirty = modified;
        var report = new List<string>();
        foreach (var lang in new[] { "en", "nl" })
        {
            Width = lang == "en" ? 1280 : 1120;
            Height = 720;
            Run("language-" + lang);
            HandbookChapter("SDK");
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            Check(HandbookView.IsVisible && !CodeEditor.IsVisible && HelpSource("SDK").Contains("show_message()"),
                "Project explorer handbook " + lang);
            var menu = Visuals<Button>(HandbookContent).Where(button => button.Tag is string).ToArray();
            foreach (var id in new[] { "logic-studio", "component-builder", "builder", "pick-level", "shader-studio", "game-samples", "api.on_world_ready" })
                Check(menu.Any(b => b.Tag as string == id && b.IsVisible && b.IsEnabled), "Handbook action " + id);
            foreach (var (sample, _, _, _) in BundledStarters(activeInstallation?.Region))
                Check(menu.Any(b => b.Tag as string == sample.Key), "Installed sample " + sample.Key);
            CheckWidth(HandbookContent, menu);
            await Capture(Path.Combine(output, $"handbook-{lang}.png"));

            Click(menu.Single(b => b.Tag as string == "Shaders"));
            Check(helpChapter == "Shaders" && Visuals<Button>(HandbookContent).Any(b => b.Tag as string == "shader-studio"),
                "Open desktop shader lesson");
            Check(!Visuals<Button>(HandbookContent).Any(b => b.Tag as string == "shader-project"),
                "A regular C++ project has no fragment shader shortcut");
            await CheckHandbookRoutes(lang);
            BrowserQuery.Text = "SLY_E_NOT_READY checkArrival";
            Check(sectionChoices.Any(s => s.Chapter == "Runtime") && handbookMatches.Children.Count > 0,
                "Search across words, sections and languages");
            await Capture(Path.Combine(output, $"handbook-search-{lang}.png"));
            StepHandbook(1);
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            Check(helpChapter == "Runtime" && handbookSections.SelectedIndex >= 0 &&
                sectionChoices[handbookSections.SelectedIndex].Text.Contains("checkArrival") &&
                handbookMatches.Children.Count == 0, "Enter navigates to the matching section");
            BrowserQuery.Text = "not-a-handbook-keyword-000";
            Check(sectionChoices.Length == 0 && !handbookSections.IsEnabled &&
                Visuals<Button>(handbookMatches).Any(b => b.Tag as string == "search-api"), "Search fallback to full API");
            BrowserQuery.Clear();
            Check(handbookSections.IsEnabled && BrowserRows.Items.Count == HelpChapters.Length, "Clear restores chapters");

            var api = CreateGameApiBrowser("sly_hud_set_message");
            try
            {
                api.Width = lang == "nl" ? 560 : 890;
                api.Height = lang == "nl" ? 470 : 620;
                api.Show();
                await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
                api.UpdateLayout();
                Check(api.Entry.Text == "sly_hud_set_message" && api.Signature.Text.Contains("const char *text")
                    && api.Rights.Text.Contains("hud.write") && api.Example.Text.Contains("sly::hud::message")
                    && api.Details.Text.Length > 0 && api.Declaration.IsVisible, "HUD signature, grant, example, constraints and header");
                var view = (Border)api.Content;
                CheckWidth(view, new[] { api.Library, api.Declaration, api.Copy, api.Dismiss, api.Insert, api.OpenSource, api.Manage });
                var dpi = VisualTreeHelper.GetDpi(view);
                var bitmap = new RenderTargetBitmap((int)(view.ActualWidth * dpi.DpiScaleX),
                    (int)(view.ActualHeight * dpi.DpiScaleY), dpi.PixelsPerInchX, dpi.PixelsPerInchY, PixelFormats.Pbgra32);
                bitmap.Render(view);
                var encoder = new PngBitmapEncoder();
                encoder.Frames.Add(BitmapFrame.Create(bitmap));
                using (var stream = File.Create(Path.Combine(output, $"handbook-api-{lang}.png"))) encoder.Save(stream);
                Click(api.Declaration);
                Check(api.Entry.Text == "sdk.h" && api.HeaderViewer.IsReadOnly && api.HeaderViewer.SelectedText == "sly_hud_set_message"
                    && !api.Insert.IsVisible, "SDK declaration is read-only");
                api.Languages.SelectedIndex = 1; // All languages for the guest fixture.
                api.Search.Text = "level.enter";
                Check(api.Entry.Text == "level.enter" && api.Rights.Text.Contains("level.write") && api.Related.IsVisible,
                    "Level helper and its required permissions");
                Click(api.Related);
                Check(api.Entry.Text == "command.getResult" && api.ContextHint.Text.Contains("ticket"),
                    "Queued request opens result lookup");
                api.Languages.SelectedIndex = 1;
                api.Search.Text = "on_world_ready";
                Check(api.Entry.Text == "on_world_ready" && api.Example.Text.Contains("Mod.on_world_ready")
                    && api.Rights.Text == "" && !api.Insert.IsVisible, "Lua callback stays outside C++ insertion");
            }
            finally { api.Close(); }
        }
        Check(project is not null && project.ReadText("src/main.cpp") == main && project.ReadText(GuestWorkspace.Manifest) == manifest && modified == dirty,
            "Browsing preserved source and manifest");
        if (!dirty && projectPath is { } original)
        {
            var shader = CreateShaderProject("Neutral", "SlyForge", QuickVariant.Neutral);
            var shaderPath = GuestWorkspace.CreateRecovered(shader,
                Path.Combine(output, "Handbook-" + Guid.NewGuid().ToString("N")[..8], "Neutral.slyn"));
            try
            {
                Open(shaderPath);
                foreach (var lang in new[] { "en", "nl" })
                {
                    Run("language-" + lang);
                    HandbookChapter("Shaders");
                    await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
                    var link = Shortcut("shader-project");
                    Check(AutomationProperties.GetName(link) == GuestShaders.Fragment, "Neutral shader uses the file name " + lang);
                    Click(link);
                    Check(current == "scripts" && sourcePath == GuestShaders.Fragment && CodeEditor.Text == shader.ReadText(GuestShaders.Fragment),
                        "Open the current fragment source " + lang);
                }
            }
            finally { Open(original); }
        }
        File.WriteAllLines(Path.Combine(output, "handbook-pass.txt"), report);

        Button Shortcut(string id) => Visuals<Button>(HandbookContent).Single(b => b.IsVisible && b.Tag as string == id);

        async Task CheckHandbookRoutes(string lang)
        {
            HandbookChapter("Worlds");
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            Check(Shortcut("pick-level").IsEnabled, "World editor shortcut " + lang);
            HandbookChapter("Logic");
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            await Inspect("logic-studio", w => w is LogicStudioWindow { Document.Objects.Count: 0, Document.Nodes.Count: 0 });
            HandbookChapter("Campaign");
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            Check(!Visuals<Button>(HandbookContent).Any(b => b.Tag as string == "pick-level"), "Campaign does not open a single level");
            var previous = recentCampaign;
            try
            {
                recentCampaign = null;
                await Inspect("campaign-studio", w => w is CampaignStudioWindow);
            }
            finally { recentCampaign = previous; }

            HandbookChapter("Wasm");
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            CheckWidth(HandbookContent, Visuals<Button>(HandbookContent));
            await Inspect("blank-sdk", w =>
            {
                if (w is not QuickStartWindow { Goal: QuickGoal.Code, Bare: true } picker) return false;
                var message = picker.Variants.Children.OfType<RadioButton>().Single(b => b.Tag is QuickVariant.Hello);
                message.IsChecked = true;
                return !picker.Bare && Equals(message.Content, T("Eerste bericht", "First message"));
            });
            await Inspect("mod-examples", w => w is BeginnerExamplesWindow browser &&
                new[] { "newJetpackGuest", "newCoupeGuest", "newDashboardGuest", "newCameraGuest", "newUiWorkshopGuest" }
                    .All(key => browser.Examples.Items.OfType<ExampleCard>().Any(c => c.Key == key && c.Available)));
            var wasm = HelpSource("Wasm");
            var first = T("Ctrl+N → C++-mod → Eerste bericht", "Ctrl+N → C++ mod → First message");
            var templates = T("Ctrl+N → Alle sjablonen → Code en HUD → ", "Ctrl+N → All templates → Code and HUD → ");
            Check(wasm.Contains(first) && HelpSource("SDK").Contains(first) && HelpSource("API").Contains(first)
                && wasm.Contains(templates + T("HUD-ontwerper · C++", "HUD Designer · C++"))
                && wasm.Contains(templates + T("Interactief menu · C++", "Interactive menu · C++"))
                && !wasm.Contains(T("C++-mod uit voorbeeld", "C++ mod from sample"))
                && HelpSource("Models").Contains(T("Alle sjablonen → Voertuigen → Eigen bestuurbaar voertuig",
                    "All templates → Vehicles → Custom drivable vehicle")), "Instructions match the current project picker " + lang);

            async Task Inspect(string command, Func<Window, bool> matches)
            {
                var button = Shortcut(command);
                var previousWindows = OwnedWindows.OfType<Window>().ToHashSet();
                var inspect = Dispatcher.InvokeAsync(() =>
                {
                    var modal = OwnedWindows.OfType<Window>().FirstOrDefault(w => w.IsVisible && !previousWindows.Contains(w));
                    try { return modal != null && matches(modal); }
                    finally { modal?.Close(); }
                }, DispatcherPriority.ApplicationIdle);
                Click(button);
                Check(await inspect.Task, "Open and cancel " + command + " from handbook " + lang);
            }
        }

        void Check(bool success, string stage)
        {
            if (!success) throw new InvalidOperationException(stage);
            report.Add("PASS " + stage);
        }

        static void Click(Button button) => button.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));

        void CheckWidth(FrameworkElement panel, IEnumerable<Button> buttons)
        {
            foreach (var button in buttons.Where(b => b.IsVisible))
            {
                var bounds = button.TransformToAncestor(panel).TransformBounds(new Rect(button.RenderSize));
                Check(bounds.Left >= -1 && bounds.Right <= panel.ActualWidth + 1 && bounds.Width > 0,
                    "Action fits horizontally " + AutomationProperties.GetAutomationId(button));
            }
        }

        static IEnumerable<T> Visuals<T>(DependencyObject node) where T : DependencyObject
        {
            for (int index = 0; index < VisualTreeHelper.GetChildrenCount(node); index++)
            {
                var child = VisualTreeHelper.GetChild(node, index);
                if (child is T match) yield return match;
                foreach (var nested in Visuals<T>(child)) yield return nested;
            }
        }
    }
}
