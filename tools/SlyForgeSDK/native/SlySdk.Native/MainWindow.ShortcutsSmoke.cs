using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeShortcuts(string output)
    {
        if (!IsSmokeTest()) throw new InvalidOperationException("Run the isolated shortcuts smoke.");
        static void Check(bool success, string reason)
        {
            if (!success) throw new InvalidOperationException(reason);
        }

        static bool Send(Window target, Key key)
        {
            var args = new KeyEventArgs(Keyboard.PrimaryDevice, PresentationSource.FromVisual(target)!,
                Environment.TickCount, key) { RoutedEvent = Keyboard.PreviewKeyDownEvent };
            target.RaiseEvent(args);
            return args.Handled;
        }

        static void Click(Button button) => button.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        static Button Bind(ShortcutDialog dialog, string action, bool reset = false) =>
            dialog.Rows.Children.OfType<Grid>().SelectMany(g => g.Children.OfType<Button>()).Single(b =>
                AutomationProperties.GetAutomationId(b) == (reset ? "ShortcutReset." : "Shortcut.") + action);

        async Task Edit(Func<ShortcutDialog,Task> test)
        {
            var verify = Dispatcher.InvokeAsync(async () =>
            {
                var dialog = OwnedWindows.OfType<ShortcutDialog>().Single(w => w.IsVisible);
                try { await test(dialog); }
                finally { if (dialog.IsVisible) dialog.Close(); }
            }, DispatcherPriority.ApplicationIdle);
            ShortcutSettingsMenu.RaiseEvent(new RoutedEventArgs(MenuItem.ClickEvent));
            await verify.Task.Unwrap();
        }

        Run("language-en");
        Show("home");
        Check(!Send(this, Key.F5), "Home intercepted playtest.");
        Check(ShortcutChord(Key.D3, ModifierKeys.Control) == "Ctrl+3"
            && ShortcutChord(Key.B, ModifierKeys.Control | ModifierKeys.Shift) == "Ctrl+Shift+B"
            && ShortcutChord(Key.W, ModifierKeys.None) == null
            && ShortcutChord(Key.B, ModifierKeys.Control | ModifierKeys.Alt) == null, "Modifier conversion.");
        await Edit(async dialog =>
        {
            Check(dialog.Title == "Keyboard shortcuts", "Missing English shortcut settings.");
            await CapturePermissions(dialog.Surface, output, "shortcuts-en");
            dialog.Filter.Text = "Save";
            var save = Bind(dialog, "save");
            Check(dialog.Rows.Children.OfType<Grid>().Count(row => row.Visibility == Visibility.Visible) == 1
                && save.IsVisible, "Search did not isolate Save.");
            Click(save);
            Check(Send(dialog, Key.F5) && dialog.Draft["save"] == "Ctrl+S"
                && dialog.Feedback.Text.Contains("Start playtest"), "Duplicate key was accepted or not explained.");
            await CapturePermissions(dialog.Surface, output, "shortcuts-conflict");
            Click(save);
            Check(Send(dialog, Key.F8) && dialog.Draft["save"] == "Ctrl+S"
                && dialog.Feedback.Text.Contains("reserved"), "Accepted debugger key.");
            Click(save);
            Check(Send(dialog, Key.Escape) && dialog.IsVisible && dialog.ApplyButton.IsEnabled,
                "Escape should stop capture first.");
            Click(save);
            Check(Send(dialog, Key.F2) && dialog.Draft["save"] == "F2", "Rebind failed.");
            Click(Bind(dialog, "save", true));
            Check(dialog.Draft["save"] == "Ctrl+S", "Per-action reset failed.");
            Click(save);
            Send(dialog, Key.F2);
            dialog.Filter.Text = "API reference";
            Click(Bind(dialog, "help-api"));
            Send(dialog, Key.F7);
            dialog.Filter.Text = "Start playtest";
            Click(Bind(dialog, "playtest"));
            Send(dialog, Key.F1);
            Click(dialog.ApplyButton);
        });
        Check(settings.Shortcuts.Count == 3 && WorkspaceSaveMenu.InputGestureText == "F2"
            && ApiReferenceMenu.InputGestureText == "F7" && SaveProjectButton.ToolTip?.ToString()?.Contains("F2") == true
            && AutomationProperties.GetAcceleratorKey(SaveProjectButton) == "F2", "Apply missed the menu, tooltip or accessible key.");
        void CheckPlaytestHints(string key, string former)
        {
            Check(ShortcutKey("playtest") == key && ShellShortcuts.Action(key) == "playtest" &&
                ShellShortcuts.Action(former) != "playtest", "Playtest binding did not change to " + key);
            Check(FreeRoamMenu.Header?.ToString()?.Contains("(" + key + ")") == true, "Free roam menu · " + key);
            Check(TestDestination.ToolTip?.ToString()?.Contains(key) == true, "Test destination · " + key);
            Check(GuestLevelTestHint.Contains(key), "Level test hint · " + key);
            // The catalogue can start with an offline exercise. Select the actual playtest by stable ID.
            var examples = BeginnerExamples();
            Check(examples.Single(x => x.Kind == "world").Result.Contains(key), "Venice Bouncer · " + key);
            foreach (var example in examples)
                Check(!example.Result.Contains(former) && !example.FirstStep.Contains(former),
                    "Stale playtest hint · " + example.Kind + " · " + former);
            var savedBindings = new ShortcutMap(settings.Shortcuts);
            Check(!savedBindings.InvalidPreferences && savedBindings.Action(key) == "playtest" &&
                savedBindings.Action(former) != "playtest", "Reconstructed settings · " + key);
            foreach (var mode in new[] { "air", "water", "ground" })
                Check(VehicleTestHint(mode).Contains(key) && VehicleTestHint(mode).Contains(VehicleTestLocation(mode)),
                    "Dedicated test hint · " + mode + " · " + key);
            var expected = DescribePlaytestAction();
            Check(DefaultPlaytestMenu.Header?.ToString() == expected.Label &&
                DefaultPlaytestMenu.IsEnabled == expected.Enabled && Equals(DefaultPlaytestMenu.ToolTip, expected.ToolTip),
                "Playtest command out of sync · " + key);
        }
        void CheckWizardShortcut(string language)
        {
            CheckPlaytestHints("F1", "F5");
            Check(WelcomeSubtitle.Text.Contains("F1") && !WelcomeSubtitle.Text.Contains("F5"), "Start shows the remapped playtest key.");
            WithDialog(T("Nieuw project", "New project") + " · SlyForge Studio", () => Run("blank-sdk"), popup =>
            {
                var picker = (QuickStartWindow)popup;
                picker.Width = 410;
                picker.Height = 355;
                picker.FontSize = 16;
                picker.ProjectName.Text = "F5";
                Check(picker.Hint.Contains("F1") && !picker.Hint.Contains("F5") && picker.ProjectName.Text == "F5",
                    "Wizard shortcuts must not rewrite a project name.");
                picker.ProjectName.Text = "..";
                picker.Scroll.ScrollToTop();
                picker.UpdateLayout();
                var feedback = picker.Feedback.TranslatePoint(new Point(), picker.Surface);
                Check(!picker.Create.IsEnabled && picker.Feedback.IsVisible && feedback.Y >= 0 &&
                    feedback.Y + picker.Feedback.ActualHeight <= picker.Create.TranslatePoint(new Point(), picker.Surface).Y + 1 &&
                    picker.Create.TranslatePoint(new Point(picker.Create.ActualWidth, picker.Create.ActualHeight), picker.Surface).Y <= picker.Surface.ActualHeight + 1,
                    "Wizard error and action must remain visible together.");
                CaptureValueForm(picker, output, "new-project-invalid-" + language + ".png");
                Click(picker.Back);
                Check(!picker.Feedback.IsVisible, "Old project validation leaked into goal selection.");
            });
        }
        CheckWizardShortcut("en");
        Check(!Send(this, Key.F1) && Send(this, Key.F7) && current == "docs" && helpChapter == "API",
            "The original binding remained active or the new one missed the built-in API command.");
        await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
        Check(handbookKeyGuide is { IsVisible: true } && handbookKeyGuide.Text.Contains("F5 → F1") &&
            handbookKeyGuide.Text.Contains("Ctrl+S → F2"), "The guide missed the active playtest or save key.");
        Run("language-nl");
        CheckWizardShortcut("nl");
        await Edit(async dialog =>
        {
            dialog.Width = 456;
            dialog.Height = 390;
            dialog.FontSize = 16;
            dialog.Filter.Text = "Project";
            Check(dialog.Title == "Sneltoetsen" && dialog.Draft["save"] == "F2", "Locale switch lost shortcut.");
            await CapturePermissions(dialog.Surface, output, "shortcuts-nl-small");
            Check(dialog.Viewport.ViewportHeight > 70 && dialog.Viewport.ScrollableWidth == 0 &&
                  dialog.ResetAll.TranslatePoint(new Point(dialog.ResetAll.ActualWidth,0),dialog.CancelButton).X <= 1,
                  "Narrow shortcut dialog clipped the table or overlapped actions.");
            Click(dialog.ResetAll);
            Check(dialog.Draft.Overrides().Count == 0 && dialog.Filter.Text.Length == 0, "Reset missed filtered actions.");
            dialog.DialogResult = false;
        });
        Check(settings.Shortcuts.Count == 3 && ShortcutKey("save") == "F2", "Cancel persisted a draft.");

        var starter = GuestWorkspace.CreateStarter("Keys");
        var folder = Path.GetFullPath(Path.Combine(output, "Source-" + Guid.NewGuid().ToString("N")));
        var file = GuestWorkspace.CreateRecovered(starter, Path.Combine(folder, "Keys.slyn"));
        Open(file);
        await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
        const string main = "src/main.cpp";
        OpenSourceWindow(main);
        var source = sourceWindows[main];
        var bar = ((DockPanel)source.Content).Children.OfType<WrapPanel>().Single();
        bool Shows(string chord) => bar.Children.OfType<Button>().Any(b =>
            AutomationProperties.GetAcceleratorKey(b) == chord && b.ToolTip?.ToString()?.EndsWith(" · " + chord) == true);
        Check(Shows("F2") && Shows("F1") && !Shows("Ctrl+S"), "Wrong detached source shortcuts.");
        CodeEditor.AppendText("\n// Verify detached save\n");
        Check(Send(source, Key.F2) && ProjectArchive.Load(file).ReadText(main).Contains("Verify detached save"),
            "The remapped detached save did not persist the shared source.");
        await Edit(dialog =>
        {
            Click(dialog.ResetAll);
            Click(dialog.ApplyButton);
            return Task.CompletedTask;
        });
        Check(Shows("Ctrl+S") && Shows("F5") && !Shows("F2") && !Send(source, Key.F2),
            "An open source window retained stale shortcuts.");
        source.Close();
        CheckPlaytestHints("F5", "F1");
        Check(settings.Shortcuts.Count == 0 && WorkspaceSaveMenu.InputGestureText == "Ctrl+S"
            && ShortcutKey("help-api") == "F1" && !Send(this, Key.F7) && Send(this, Key.F1),
            "Reset did not restore original dispatch and labels.");
        Check(handbookKeyGuide is { Visibility: Visibility.Collapsed }, "Default shortcuts kept an obsolete guide note.");
        File.WriteAllText(Path.Combine(output, "shortcuts-ok.txt"),
            "PASS shell route, playtest tips, detached save and rebinding, local keys, collision feedback, search, capture, Escape, Apply, cancel, defaults and EN/NL layout.");
    }
}
