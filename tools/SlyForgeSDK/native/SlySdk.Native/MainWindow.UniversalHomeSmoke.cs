using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    // Use the ordinary start page and routed buttons, with private paths and no input injection.
    private async Task SmokeUniversalHome(string output)
    {
        if (!IsSmokeTest()) throw new InvalidOperationException();
        output = Directory.CreateDirectory(Path.GetFullPath(output)).FullName;
        var report = Path.Combine(output, "steps.txt");
        void Check(bool ok, string step)
        {
            File.AppendAllText(report, (ok ? "PASS " : "FAIL ") + step + Environment.NewLine);
            if (!ok) throw new InvalidDataException(step + " · " + Status.Text);
        }
        void Fits(FrameworkElement child, FrameworkElement within)
        {
            var p = child.TranslatePoint(new Point(), within);
            Check(child.IsVisible && child.ActualWidth >= 8 && child.ActualHeight >= 8 &&
                p.X >= -1 && p.Y >= -1 && p.X + child.ActualWidth <= within.ActualWidth + 1 &&
                p.Y + child.ActualHeight <= within.ActualHeight + 1,
                (child.Name == "" ? AutomationProperties.GetName(child) : child.Name) + " within " + within.GetType().Name);
        }
        static void Click(Button b)
        {
            if (!b.IsEnabled || !b.IsVisible) throw new InvalidOperationException("Unavailable button " + b.Name);
            b.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        }
        async Task Shot(Window window, string name)
        {
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            window.UpdateLayout();
            CaptureValueForm(window, output, name + ".png");
        }

        foreach (var lang in new[] { "nl", "en" })
        {
            Run("language-" + lang);
            Run("home");
            Width = lang == "nl" ? MinWidth : 1440;
            Height = lang == "nl" ? MinHeight : 900;
            FontSize = lang == "nl" ? 16 : 13;
            await Shot(this, "home-" + lang);
            Check(WelcomeAssetRow.IsVisible == (project != null || activeInstallation != null),
                "Hide empty asset status row " + lang);
            foreach (var b in new[] { WelcomeNewButton, WelcomeOpenButton, WelcomeLogic, WelcomeBlender, ToolbarShader, HubShader, HubLogic })
                Fits(b, this);
            var palette = CreateExplorerPalette();
            try
            {
                foreach (var (query, expected) in new[]
                {
                    (NewCaption.Text, NewCaption.Text),
                    (WelcomeLogicCaption.Text, HubLogicCaption.Text),
                    (T("Mijn mods", "My mods"), HubLibraryText.Text),
                    (T("Nieuw shaderproject", "New shader project"), NewShaderMenu.Header.ToString()!.TrimEnd('…')),
                    ("Shader Studio", "Shader Studio")
                })
                {
                    palette.Query.Text = query;
                    Check(palette.Choice?.Title == expected, $"Tool search · {query} → {expected}");
                }
            }
            finally { palette.Close(); }
            Check(WelcomeActions.Children.Count == 9 && WelcomeShaderButton.IsEnabled &&
                WelcomeCodeButton.IsEnabled && WelcomeCampaignButton.IsEnabled, "Tool selection " + lang);
            foreach (Button b in WelcomeActions.Children)
            {
                Fits(b, WelcomeActions);
                Check(!string.IsNullOrEmpty(AutomationProperties.GetName(b)), "Label " + b.Tag);
            }
            Check(!ProjectTasksMenu.Items.OfType<MenuItem>().Any(item => item.Tag is "newJetpackGuest" or
                "newCoupeGuest" or "newDashboardGuest"), "Independent project choices");
        }

        foreach (var lang in new[] { "nl", "en" })
        {
            Run("language-" + lang);
            Width = lang == "nl" ? MinWidth : 1440;
            Height = lang == "nl" ? MinHeight : 900;
            FontSize = lang == "nl" ? 16 : 13;
            var parent = Directory.CreateDirectory(Path.Combine(output, lang + "-projects")).FullName;
            Directory.CreateDirectory(Path.Combine(parent, "Taken"));
            foreach (var goal in new[] { QuickGoal.Blank, QuickGoal.Code, QuickGoal.Shader })
            {
                Run("home");
                await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
                var name = $"Project {goal} {lang}";
                var file = Path.Combine(parent, name, name + ".slyn");
                // The worker is dispatched by the real modal window's message loop.
                var inspect = Dispatcher.InvokeAsync<Task>(async () =>
                {
                    var picker = OwnedWindows.OfType<QuickStartWindow>().Single();
                    try
                    {
                        if (lang == "nl") { picker.Width = 780; picker.Height = 485; picker.FontSize = 16; }
                        picker.SetParent(parent);
                        if (goal == QuickGoal.Blank)
                        {
                            await Shot(picker, "new-" + lang);
                            var goals = picker.Goals.Children.OfType<Button>().ToList();
                            Check(goals.Select(b => b.Tag).Distinct().Count() == goals.Count &&
                                goals.Any(b => b.Tag is QuickGoal.Logic) && goals.Any(b => b.Tag is QuickGoal.Shader) && goals.Any(b => b.Tag is QuickGoal.Vehicle),
                                "General purpose workspaces");
                            foreach (var button in goals) Fits(button, picker.Goals);
                            Click(goals.Single(b => b.Tag is QuickGoal.Blank));
                            picker.ProjectName.Text = name;
                            Click(picker.Back);
                            Click(goals.Single(b => b.Tag is QuickGoal.Blank));
                            Check(picker.ProjectName.Text == name, "Back preserves the name");
                        }
                        Check(picker.Goal == goal, "Opened " + goal);
                        picker.ProjectName.Text = "Taken";
                        Check(!picker.Create.IsEnabled && picker.Feedback.Text.Length > 0, "No existing folder overwrite");
                        picker.ProjectName.Text = "..";
                        Check(!picker.Create.IsEnabled, "No parent folder traversal");
                        picker.ProjectName.Text = name;
                        Check(picker.Create.IsEnabled && picker.FileName == file && picker.Hint.Length > 0,
                            "Writable project and next step " + goal + " " + picker.Feedback.Text);
                        await Shot(picker, $"setup-{goal}-{lang}");
                        if (picker.Scroll.ScrollableHeight > 1)
                        {
                            picker.Scroll.ScrollToBottom();
                            await Shot(picker, $"setup-end-{goal}-{lang}");
                        }
                        Fits(picker.Create, picker);
                        Fits(picker.Cancel, picker);
                        Fits(picker.Back, picker);
                        Click(picker.Create);
                    }
                    finally { if (picker.IsVisible) picker.Close(); }
                }, DispatcherPriority.ApplicationIdle);
                Click(goal == QuickGoal.Blank ? WelcomeNewButton : goal == QuickGoal.Code ?
                    WelcomeCodeButton : lang == "nl" ? ToolbarShader : WelcomeShaderButton);
                await inspect.Task.Unwrap();
                Check(projectPath == file && File.Exists(file) && project != null && !modified, "Saved " + goal);
                Open(file);
                Check(projectPath == file && project!.Name == name && project.Regions.Contains("Europe") &&
                    project.Regions.Contains("USA"), "Reopened PAL + USA " + name);
                switch (goal)
                {
                    case QuickGoal.Blank:
                        Check(!IsGuestProject && scene.Count == 0 && !project!.Entries.Keys.Any(path =>
                            path.EndsWith(".glb", StringComparison.OrdinalIgnoreCase) || ScriptFiles.Contains(path)),
                            "Empty model and script collections");
                        Run("home");
                        await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
                        Check(WelcomeAssetRow.IsVisible && AssetStatus.IsVisible && AssetStatus.Text.Length > 0,
                            "Show asset counts for an empty project " + lang);
                        Show("overview");
                        break;
                    case QuickGoal.Code:
                        Check(IsGuestProject && project!.ReadText(GuestWorkspace.CppMain).Trim() == BlankCpp.Trim() &&
                            !project.Entries.ContainsKey("src/message.cpp") && !project.Entries.ContainsKey("include/message.hpp"),
                            "Editable C++ starting point without a sample");
                        OpenText(GuestWorkspace.CppMain);
                        var untouched = CaptureProject();
                        foreach (var addLua in new Action[] { OpenLuaModStarter, () => AddProjectSource("extra", ".lua", "--test") })
                        {
                            bool refused = false;
                            try { addLua(); }
                            catch (InvalidOperationException issue) when (issue.Message.Contains("Lua")) { refused = true; }
                            Check(refused && SameWorkingCopy(untouched, CaptureProject()) && !modified,
                                "C++ project remains unchanged after incompatible script requests");
                        }
                        break;
                    case QuickGoal.Shader:
                        Run("home");
                        Click(ToolbarShader);
                        Check(projectPath == file && ShaderEditing && sourcePath == GuestShaders.Fragment &&
                            CodeEditor.Text.Contains("return rgb;") && !CodeEditor.IsReadOnly && ShaderProject.Text.Contains(name),
                            "Toolbar reuses the active neutral shader");
                        break;
                }
                await Shot(this, $"opened-{goal}-{lang}");
                if (goal == QuickGoal.Blank)
                {
                    foreach (bool export in new[] { false, true })
                    {
                        string kind = export ? "export" : "metadata";
                        var title = export ? T("Mod exporteren", "Export mod") : T("Projectgegevens", "Project details");
                        ProjectDetails? result = null;
                        WithDialog(title, () => result = PromptProjectMetadata(project!, export), popup =>
                        {
                            popup.Width = 350;
                            popup.Height = 318;
                            popup.FontSize = 16;
                            popup.UpdateLayout();
                            var form = (FrameworkElement)popup.Content;
                            var scroll = FormElements<ScrollViewer>(popup).Single(s => s.Name == "MetadataScroll");
                            var warning = FormElements<TextBlock>(popup).Single(t => t.Name == "MetadataError");
                            var submit = FormElements<Button>(popup).Single(button => button.IsDefault);
                            var cancel = FormElements<Button>(popup).Single(button => button.IsCancel);
                            var version = Input<TextBox>(popup, T("Versie", "Version"));
                            Check(scroll.ViewportHeight > 30 && scroll.ScrollableHeight > 0, kind + " scrolls on a small display");
                            Fits(submit, form);
                            Fits(cancel, form);
                            scroll.ScrollToEnd();
                            popup.UpdateLayout();
                            Check(scroll.VerticalOffset > 0, kind + " cover controls reachable");
                            CaptureValueForm(popup, output, kind + "-end-" + lang + ".png");
                            version.Text = "1.2";
                            Click(submit);
                            popup.UpdateLayout();
                            Check(warning.IsVisible && warning.Text == T("Gebruik een versie zoals 1.2.0.",
                                "Use a version such as 1.2.0."), kind + " localized validation");
                            Check(AutomationProperties.GetLabeledBy(version) is TextBlock caption &&
                                caption.Text == T("Versie", "Version") && caption.TranslatePoint(new Point(), scroll).Y >= -1 &&
                                version.TranslatePoint(new Point(0, version.ActualHeight), scroll).Y <= scroll.ActualHeight + 1,
                                kind + " caption and invalid field visible together");
                            Fits(warning, form);
                            Fits(submit, form);
                            Fits(cancel, form);
                            CaptureValueForm(popup, output, kind + "-invalid-" + lang + ".png");
                            version.Text = "1.2.0";
                            Click(submit);
                        });
                        Check(result?.Version == "1.2.0" && project!.Name == name && project.Version != "1.2.0" && !modified,
                            kind + " accepts a correction and leaves the original intact");
                    }
                }
            }
        }
    }
}
