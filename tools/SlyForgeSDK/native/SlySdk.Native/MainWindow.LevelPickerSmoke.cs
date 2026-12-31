using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Threading;
using World = SlySdk.Native.SafeHouseInstallations.World;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeLevelPicker(string output)
    {
        if (!IsSmokeTest()) throw new InvalidOperationException();
        static void Check(bool ok, string issue)
        {
            if (!ok) throw new InvalidOperationException(issue);
        }
        static void Press(StudioLevelPicker picker, Key key)
        {
            var args = new KeyEventArgs(Keyboard.PrimaryDevice, PresentationSource.FromVisual(picker)!,
                Environment.TickCount, key) { RoutedEvent = Keyboard.PreviewKeyDownEvent };
            picker.Search.RaiseEvent(args);
            Check(args.Handled, "Unhandled picker key " + key);
        }
        Check(LevelCatalog.Describe(new World(3, "different"), "Europe", true).Kind == LevelRole.Other,
            "An unknown code was assigned to a known map.");
        var report = new List<string>();
        foreach (var region in new[] { "Europe", "USA" })
        {
            var game = installedGames.FirstOrDefault(g => g.Region == region)
                ?? throw new InvalidOperationException("Use --smoke-game-profile with PAL and USA data.");
            var nl = region == "Europe";
            var edition = nl ? "PAL" : "USA";
            Run(nl ? "language-nl" : "language-en");
            UseInstallation(game);
            var originalProject = projectSession;
            var originalWorld = activeWorld;
            var canal = game.Worlds.Single(w => w.Record == 4 && w.Code == "v_canal");
            var exercise = Dispatcher.InvokeAsync(() =>
            {
                var picker = OwnedWindows.OfType<StudioLevelPicker>().Single(p => p.IsVisible);
                try
                {
                    var rows = picker.Levels.Items.Cast<LevelDescription>().ToArray();
                    Check(rows.Length == 38 && rows.All(row => row.Kind is not (LevelRole.Other or LevelRole.Menu)
                        && row.Edition == edition && row.Title != row.Code && game.Worlds.Any(w => ReferenceEquals(w, row.World)))
                        && rows.Select(row => row.World.Record).SequenceEqual(Enumerable.Range(2, 38)),
                        "Unexpected level roster for " + region);
                    Check(picker.Episodes.Items.Count == 8 && picker.EpisodePanel.IsVisible, "Missing episode rail.");
                    CaptureValueForm(picker, output, $"levels-{edition}.png");
                    picker.Search.Text = "v_ext";
                    picker.Search.Text = "venetie";
                    Check(picker.Levels.Items.Count == 5 && picker.Choice?.Record == 3, "Venice search lost selection.");
                    Press(picker, Key.Down);
                    Check(ReferenceEquals(picker.Choice, canal), "Down did not select the original local world.");
                    Press(picker, Key.Up);
                    Check(picker.Choice?.Record == 3, "Up did not select Venice.");
                    picker.Search.Text = "#04 " + edition + " kanaal";
                    Check(picker.Levels.Items.Count == 1 && ReferenceEquals(picker.Choice, canal), "Mixed query failed.");
                    picker.Search.Clear();
                    picker.RoleMenu.SelectedIndex = 1;
                    Check(picker.Levels.Items.Count == 6, "Unexpected number of open worlds.");
                    picker.Episodes.SelectedIndex = 2;
                    Check(picker.EpisodeMenu.SelectedIndex == 2 && picker.Levels.Items.Count == 1
                        && picker.Choice?.Code == "v_ext", "Combined filters did not select Venice.");
                    picker.Search.Text = "v_apt";
                    Check(picker.Choice == null && !picker.OpenButton.IsEnabled && picker.Empty.IsVisible,
                        "Empty results can still be opened.");
                    picker.ShowAll.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                    Check(picker.Levels.Items.Count == 38 && !picker.Reset.IsEnabled, "Reset did not clear all filters.");
                    picker.Search.Text = "prelude 35";
                    Check(picker.Levels.Items.Count == 1 && picker.Choice?.Code == "m_ext", "Prelude mapping failed.");
                    Press(picker, Key.Escape);
                }
                finally { if (picker.IsVisible) picker.Close(); }
            }, DispatcherPriority.ApplicationIdle);
            Run("pick-level");
            await exercise.Task;
            Check(originalProject == projectSession && originalWorld == activeWorld && game == activeInstallation,
                "Cancel changed the current workspace.");

            var compact = new StudioLevelPicker(this, game, canal, previewCache, nl, GameLabel(game),
                nl ? "Objectwijzigingen in de 3D-editor gaan mee met je C++-mod. F5 opent het bewerkte level."
                   : "3D object edits ship with your C++ mod. F5 opens the edited level.")
                { Width = 420, Height = 395, FontSize = 16, ShowActivated = false };
            var accept = Dispatcher.InvokeAsync(() =>
            {
                try
                {
                    Check(ReferenceEquals(compact.Choice, canal) && compact.EpisodeMenu.IsVisible
                        && !compact.EpisodePanel.IsVisible, "Compact layout or active world lost.");
                    compact.EpisodeMenu.SelectedIndex = 5;
                    compact.Search.Text = "flashback";
                    compact.UpdateLayout();
                    Check(compact.Choice?.Record == 25 && compact.Episodes.SelectedIndex == 5
                        && compact.Levels.ActualHeight >= 72 && compact.Search.ActualWidth >= 200,
                        "Unusable compact level filter.");
                    CaptureValueForm(compact, output, $"levels-compact-{edition}.png");
                    Press(compact, Key.Enter);
                }
                finally { if (compact.IsVisible) compact.Close(); }
            }, DispatcherPriority.ApplicationIdle);
            var result = compact.ShowDialog();
            await accept.Task;
            Check(result == true && ReferenceEquals(compact.Choice, game.Worlds.Single(w => w.Record == 25)),
                "Enter returned the wrong local world.");
            ChooseExplorerScope(ExplorerScope.Worlds);
            ExplorerSearch.Text = "venetie canal";
            Check(ExplorerResults.Items.OfType<ExplorerResult>().Any(r => ReferenceEquals(r.Node.Tag, canal)),
                "The explorer cannot find the canal by name.");
            ExplorerSearch.Clear();
            report.Add($"{edition} · 38 levels · episode, role, number, name, edition and code search · keys · cancel · compact · explorer");
        }
        File.WriteAllLines(Path.Combine(output, "level-picker-pass.txt"), report);
    }
}
