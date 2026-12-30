using System.IO;
using System.Security.Cryptography;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using Game = SlySdk.Native.SafeHouseInstallations.Installation;

namespace SlySdk.Native;

public partial class MainWindow
{
    // Do the expensive binary checks once per wizard, off the dispatcher.
    // These are informational. Offline creation never needs a running game.
    private sealed record ProjectReadiness(string? ToolsIssue, string? WasmIssue, string? ClassicIssue)
    {
        internal static ProjectReadiness Read()
        {
            static string? Check(Action action)
            {
                try { action(); return null; }
                catch (Exception issue) when (issue is IOException or InvalidDataException or UnauthorizedAccessException
                    or CryptographicException or ArgumentException) { return issue.Message; }
            }

            static string? Runtime(string path, string kind) =>
                Check(() => SafeHousePlaytest.RequireBundledRuntime(path, kind));

            return new(Check(() => { using var kit = new GuestToolchain(starter: true); }),
                Runtime(SafeHouseInstallations.GuestRuntimePath, "GuestRuntime"),
                Runtime(SafeHouseInstallations.BundledRuntimePath, "WorldEditor"));
        }
    }

    private sealed class ProjectSetup : StackPanel
    {
        private readonly MainWindow shell;
        private readonly Window dialog;
        private readonly ComboBox editions = new() { Margin = new Thickness(0, 3, 0, 4) };
        private readonly TextBlock editionLabel = Line();
        private readonly TextBlock runtime = Line();
        private readonly TextBlock tools = Line();
        private readonly TextBlock guidance = Line();
        private readonly Button diagnostics = new() { HorizontalAlignment = HorizontalAlignment.Left, Margin = new Thickness(0, 5, 0, 0) };
        private readonly Game[] games;
        private bool wasm;
        private bool closed;
        private ProjectReadiness? checks;
        internal Game? SelectedGame => editions.SelectedIndex >= 0 ? games[editions.SelectedIndex] : null;
        internal Task Checking { get; private set; } = Task.CompletedTask;
        internal bool Verified => checks is not null && checks.ToolsIssue is null && checks.WasmIssue is null && checks.ClassicIssue is null;

        private static TextBlock Line() => new() { TextWrapping = TextWrapping.Wrap, Margin = new Thickness(0, 2, 0, 0) };

        internal ProjectSetup(MainWindow shell, Window dialog)
        {
            this.shell = shell;
            this.dialog = dialog;
            Margin = new Thickness(0, 4, 0, 7);
            games = shell.installedGames.ToArray();
            editions.ItemsSource = games.Select(shell.GameLabel).ToArray();
            editions.SelectedIndex = games.Length == 0 ? -1 : Math.Max(0, Array.FindIndex(games,
                game => game.ManifestPath.Equals(shell.activeInstallation?.ManifestPath, StringComparison.OrdinalIgnoreCase)));
            editions.Visibility = games.Length == 0 ? Visibility.Collapsed : Visibility.Visible;
            editions.SelectionChanged += (_, _) => Refresh();
            if (games.Length > 0) Children.Add(editionLabel);
            Children.Add(editions);
            Children.Add(runtime);
            Children.Add(tools);
            Children.Add(guidance);
            diagnostics.Content = new TextBlock { Text = shell.T("Test C- en C++-tools…", "Test C and C++ tools…"), TextWrapping = TextWrapping.Wrap };
            diagnostics.Click += (_, _) =>
            {
                new GuestInspectionWindow(dialog, shell.T).ShowDialog();
                Checking = CheckAsync();
            };
            Children.Add(diagnostics);
            dialog.Loaded += (_, _) => Checking = CheckAsync();
            dialog.Closed += (_, _) => closed = true;
        }

        internal void Describe(bool needsCompiler, bool selected, bool originalEdition = false)
        {
            wasm = needsCompiler;
            editionLabel.Text = originalEdition ? shell.T("Bron- en testeditie", "Source and test edition")
                : shell.ShortcutTip("Testeditie voor F5", "Test edition for F5");
            System.Windows.Automation.AutomationProperties.SetName(editions, editionLabel.Text);
            Visibility = selected ? Visibility.Visible : Visibility.Collapsed;
            Refresh();
        }

        private async Task CheckAsync()
        {
            diagnostics.IsEnabled = false;
            checks = null;
            Refresh();
            try { checks = await Task.Run(ProjectReadiness.Read); }
            catch (Exception error) { checks = new(error.Message, error.Message, error.Message); }
            if (closed) return;
            diagnostics.IsEnabled = true;
            Refresh();
        }

        private void Refresh()
        {
            string T(string nl, string en) => shell.T(nl, en);
            var game = SelectedGame;
            var executable = game == null ? null : (wasm ? SafeHouseInstallations.GuestRuntime(game) : game).RuntimePath;
            var expected = wasm ? SafeHouseInstallations.GuestRuntimePath : SafeHouseInstallations.BundledRuntimePath;
            var issue = wasm ? checks?.WasmIssue : checks?.ClassicIssue;
            var bundled = string.Equals(executable, expected, StringComparison.OrdinalIgnoreCase);
            bool ready = game != null && bundled && checks != null && issue == null;
            var host = wasm ? T("WASM-runtime", "WASM runtime") : "SafeHouse";
            runtime.Text = game == null ? T("Offline bewerken", "Edit offline")
                : !File.Exists(executable) ? T("Testprogramma ontbreekt", "Test runtime missing")
                : !bundled ? T("Externe runtime · niet geverifieerd", "External runtime · unverified")
                : checks == null ? T("Runtime controleren…", "Checking runtime…")
                : ready ? T($"{host} · gecontroleerd", $"{host} · verified")
                : T($"{host} · controle mislukt", $"{host} · check failed");
            runtime.ToolTip = bundled && issue != null ? issue : executable;
            runtime.Foreground = (Brush)shell.FindResource(ready ? "Good" : "Muted");
            editions.ToolTip = game?.DataDirectory;
            tools.Visibility = diagnostics.Visibility = wasm ? Visibility.Visible : Visibility.Collapsed;
            tools.Text = checks == null ? T("Compiler controleren…", "Checking compiler…")
                : checks.ToolsIssue == null ? T("C/C++ · wasm32 gecontroleerd", "C/C++ · wasm32 verified")
                : T("Herstel de compiler", "Repair the compiler");
            tools.ToolTip = checks?.ToolsIssue;
            tools.Foreground = (Brush)shell.FindResource(checks == null ? "Muted" : checks.ToolsIssue == null ? "Good" : "Failure");
            guidance.Text = game == null ? T("Koppel je game op Start om te testen.", "Link your game on Start to playtest.")
                : !ready && checks != null ? T("Je kunt al bewerken. Controleer de runtime op Start vóór de speltest.",
                    "You can edit now. Check the runtime on Start before playtesting.") : "";
            guidance.Visibility = guidance.Text.Length == 0 ? Visibility.Collapsed : Visibility.Visible;
        }
    }
}
