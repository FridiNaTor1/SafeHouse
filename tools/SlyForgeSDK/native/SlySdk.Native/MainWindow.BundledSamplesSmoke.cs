using System.IO;
using System.Windows;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeBundledSamples(string output)
    {
        var offline = new GameExamplesView(this, null, CancellationToken.None);
        try
        {
            var cards = offline.Browser.Examples.Items.OfType<ExampleCard>()
                .Where(card => card.Key.StartsWith("mod.", StringComparison.Ordinal)).ToArray();
            var starters = BundledStarters(null).Select(entry => entry.Sample).ToArray();
            if (cards.Length != starters.Length || cards.Select(card => card.Title).Distinct().Count() != cards.Length ||
                starters.Select(sample => sample.Id).Distinct().Count() != 5 ||
                starters.GroupBy(sample => sample.Id).Any(group => !group.SelectMany(sample => sample.Regions)
                    .Order(StringComparer.Ordinal).SequenceEqual(["Europe", "USA"])))
                throw new InvalidDataException("Each of the five starter projects must support PAL and USA without duplicate entries.");
        }
        finally { offline.Browser.Close(); }

        var evidence = new List<string>();
        var tested = new HashSet<string>();
        foreach (var region in new[] { "Europe", "USA" })
        {
            var game = installedGames.First(item => item.Region == region);
            UseInstallation(game);
            bool pal = region == "Europe";
            Run(pal ? "language-nl" : "language-en");
            var view = new GameExamplesView(this, game, CancellationToken.None);
            var browser = view.Browser;
            var selected = new List<BundledSample>();
            try
            {
                browser.Width = pal ? 660 : 1060;
                browser.Height = pal ? 500 : 665;
                browser.Show();
                browser.Categories.SelectedItem = browser.Categories.Items.Cast<object>()
                    .Single(item => item.ToString() == (pal ? "C++-mods" : "C++ mods"));
                // The selected category must survive both asynchronous catalog updates.
                await view.Load();
                var cards = browser.Examples.Items.OfType<ExampleCard>().ToArray();
                if (cards.Length != 5 || !cards.Any(card => card.Key.StartsWith("mod.npc-arena.")) ||
                    !cards.Any(card => card.Key == "mod.pip-vs-cinder.all") || !browser.Examples.IsVisible)
                    throw new InvalidDataException($"Missing C++ mod cards for {region}.");
                foreach (var card in cards)
                {
                    browser.Examples.SelectedItem = card;
                    await view.PreviewReady;
                    await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
                    browser.UpdateLayout();
                    var end = browser.Create.TranslatePoint(new Point(browser.Create.ActualWidth, browser.Create.ActualHeight), browser);
                    if (view.Selected?.Bundled is not { } sample || !sample.Regions.Contains(region) ||
                        !browser.Create.IsEnabled || !browser.Create.IsVisible || browser.Create.ActualWidth <= 0 ||
                        browser.Create.DesiredSize.Width > browser.Create.ActualWidth + 1 ||
                        end.X > browser.ActualWidth || end.Y > browser.ActualHeight ||
                        !browser.PreviewArea.IsVisible || browser.PreviewModel.Children.Count != 1)
                        throw new InvalidDataException($"Missing preview or copy action for {card.Key}. {browser.SampleNotice.Text}");
                    selected.Add(sample);
                    CaptureValueForm(browser, output, card.Key + "-" + region + ".png");
                }
            }
            finally { browser.Close(); }

            foreach (var sample in selected)
            {
                if (!tested.Add(sample.Key)) continue;
                var digest = ProjectArchive.FileHash(sample.Source);
                var original = sample.Read();
                bool offered = false;
                var cancelled = ProjectDisk.Open(sample.Source, name => { offered = name == sample.CopyFolder; return null; });
                if (cancelled != null || !offered)
                    throw new InvalidDataException("Opening an installed sample must offer a separate project.");
                var fromExplorer = ProjectDisk.Open(sample.Source, _ => Path.Combine(output, "Explorer"));
                if (fromExplorer?.Guest == null || fromExplorer.PathName != Path.Combine(output, "Explorer", sample.CopyFolder, Path.GetFileName(sample.Source)) ||
                    fromExplorer.Archive.ReadText(GuestWorkspace.CppMain) != original.ReadText(GuestWorkspace.CppMain) ||
                    fromExplorer.Archive.Manifest["projectGuid"]?.ToString() == original.Manifest["projectGuid"]?.ToString())
                    throw new InvalidDataException("Opening a shipped .slyn did not create an editable copy.");
                var file = sample.CopyTo(output);
                Open(file);
                if (!IsGuestProject || project == null || projectPath != file || sourcePath != GuestWorkspace.CppMain ||
                    CodeEditor.IsReadOnly || project.ReadText(sourcePath) != original.ReadText(sourcePath) ||
                    project.Manifest["projectGuid"]?.ToString() == original.Manifest["projectGuid"]?.ToString())
                    throw new InvalidDataException($"Could not open an independent C++ copy of {sample.CopyFolder}.");
                try
                {
                    sample.CopyTo(output);
                    throw new InvalidOperationException("The same target accepted a second copy.");
                }
                catch (IOException) { }
                bool arena = sample.Folder is "npc-arena" or "pip-vs-cinder";
                if (ArenaTestWorld != arena || arena && (PreferFreeRoam || FreeRoamMenu.IsEnabled ||
                    File.Exists(SafeHouseInstallations.GuestRuntime(game).RuntimePath) &&
                    (!ModTestWorldButton.IsEnabled || !DescribePlaytestAction().ToolTip.Contains(ArenaHint))))
                    throw new InvalidDataException($"Wrong F5 destination for {sample.CopyFolder}.");
                var build = await BuildActiveGuest()
                    ?? throw new InvalidOperationException($"Build failed for {sample.CopyFolder}. {Status.Text}");
                var info = GuestLibrary.InspectBuild(build);
                if (info.Id != sample.Id || !info.Regions.Order(StringComparer.Ordinal).SequenceEqual(sample.Regions) ||
                    ProjectArchive.FileHash(sample.Source) != digest)
                    throw new InvalidDataException($"Wrong package identity or changed original for {sample.CopyFolder}.");
                evidence.Add($"{sample.CopyFolder}  {string.Join(",", info.Regions)}  {build.Sha256}  {build.Package}");
            }
        }
        File.WriteAllLines(Path.Combine(output, "bundled-samples-pass.txt"), evidence);
    }
}
