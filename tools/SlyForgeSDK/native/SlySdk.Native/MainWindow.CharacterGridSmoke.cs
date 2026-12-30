using System.IO;
using System.Windows;
using System.Windows.Media.Imaging;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    private void ConfigureCharacterGridSmoke()
    {
        // WPF can show a Window even if Start-Process requested Hidden.
        // Capture renders Shell directly, so it needs no desktop activation.
        ShowActivated = false;
        ShowInTaskbar = false;
        IsHitTestVisible = false;
        WindowStartupLocation = WindowStartupLocation.Manual;
        Width = 1280;
        Height = 720;
        Left = SystemParameters.VirtualScreenLeft - 4096;
        Top = SystemParameters.VirtualScreenTop - 4096;
    }

    private async Task SmokeCharacterGrid(string output)
    {
        if (Environment.GetCommandLineArgs().Contains("--cold")) characterCacheRoot = Path.Combine(output, "cache");
        ConfigureCharacterGridSmoke();
        Run("language-en");
        var region = Environment.GetCommandLineArgs().Contains("--usa") ? "USA" : "Europe";
        var game = installedGames.Single(row => row.Region == region);
        var log = Path.Combine(output, "character-grid.txt");
        File.WriteAllText(log, "");
        void Check(bool success, string detail)
        {
            File.AppendAllText(log, $"{(success ? "PASS" : "FAIL")} {region} {detail}\n");
            if (!success) throw new InvalidOperationException(detail);
        }
        UseInstallation(game);
        Show("home");
        Show("assets");
        Run("characters");
        await AwaitCharacterLibrary();
        Check(browser.Count == 41 && AssetTiles.Items.Count == browser.Count, "41 character groups before extraction");
        var priorGrid = pendingCharacterGrid;
        var priorSelection = pendingCharacterPreview;
        Show("home");
        await Task.WhenAll(priorGrid, priorSelection).WaitAsync(TimeSpan.FromSeconds(15));
        Check(characterGridCancellation is null && !CharacterVariantsPanel.IsVisible, "Closed grid cancelled without stale updates");

        Run("characters");
        await AwaitCharacterLibrary();
        BrowserQuery.Text = "Bentley";
        await pendingCharacterPreview.WaitAsync(TimeSpan.FromSeconds(60));
        Check(AssetTiles.SelectedItem is BrowserItem { Label: "Bentley", Actor: null, Thumbnail: not null } driver
            && CharacterSource(driver) is { Group: "bentley" } && CharacterVariantOutfit.SelectedItem is CharacterLook { Catalog: false }
            && SceneVisual.Content?.Bounds.IsEmpty == false, "Bentley level pose replaces selected source");
        await Capture(Path.Combine(output, $"character-grid-{region}-bentley.png"));
        BrowserQuery.Clear();
        var selected = (BrowserItem)AssetTiles.SelectedItem;
        var sceneAtStart = SceneVisual.Content;
        var maxReady = characterPreviewCount;
        var ticks = 0;
        var elapsed = System.Diagnostics.Stopwatch.StartNew();
        var timer = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(100) };
        timer.Tick += (_, _) => ++ticks;
        void RecordSelection(object sender, System.Windows.Controls.SelectionChangedEventArgs args) =>
            File.AppendAllText(log, $"Changed selection after {ticks} ticks · {(AssetTiles.SelectedItem as BrowserItem)?.Label}\n{Environment.StackTrace}\n");
        AssetTiles.SelectionChanged += RecordSelection;
        var grid = pendingCharacterGrid;
        timer.Start();
        try
        {
            while (!pendingCharacterGrid.IsCompleted)
            {
                await Task.WhenAny(pendingCharacterGrid, Task.Delay(250));
                if (maxReady != characterPreviewCount)
                {
                    if (maxReady > characterPreviewCount) throw new InvalidOperationException("Character grid progress regressed.");
                    maxReady = characterPreviewCount;
                    File.AppendAllText(log, $"Progress {maxReady}/{browser.Count} after {ticks} dispatcher ticks\n");
                }
            }
            await pendingCharacterGrid;
        }
        finally { timer.Stop(); elapsed.Stop(); AssetTiles.SelectionChanged -= RecordSelection; }
        Check(elapsed.Elapsed.TotalSeconds < 2 || ticks >= elapsed.Elapsed.TotalSeconds,
            $"Dispatcher remained active through {elapsed.Elapsed.TotalSeconds:F2}s of loading");
        File.AppendAllText(log, $"Finished {current}, active={activeInstallation?.Region}, grid={characterGridCancellation is not null}, " +
            $"browser={browser.Count}, tiles={AssetTiles.Items.Count}, selected={(AssetTiles.SelectedItem as BrowserItem)?.Label}, " +
            $"filter={BrowserQuery.Text}, total={AssetCount.Text}, sameGrid={grid == pendingCharacterGrid}, status={Status.Text}\n");
        Check(Equals(AssetTiles.SelectedItem, selected), "Other previews preserve selection");
        Check(ReferenceEquals(SceneVisual.Content, sceneAtStart), "Other previews preserve the displayed 3D model");
        Check(BrowserQuery.Text.Length == 0, "Other previews preserve the active filter");
        var loaded = browser.Where(tile => tile.Actor is null).ToArray();
        foreach (var tile in browser)
        {
            var original = CharacterSource(tile) ?? throw new InvalidDataException("A tile lost its source identity.");
            if (tile.Actor is null)
            {
                if (tile.Thumbnail is not BitmapSource { IsFrozen: true } image || !File.Exists(tile.Value))
                    throw new InvalidDataException($"Missing thumbnail for {tile.Label}.");
                var pixels = new byte[image.PixelWidth * image.PixelHeight * 4];
                image.CopyPixels(pixels, image.PixelWidth * 4, 0);
                if (!pixels.Any(value => value != 0)) throw new InvalidDataException($"Empty thumbnail for {tile.Label}.");
                for (var y = 0; y < image.PixelHeight; y++)
                    for (var x = 0; x < image.PixelWidth; x++)
                        if ((x == 0 || y == 0 || x == image.PixelWidth - 1 || y == image.PixelHeight - 1)
                            && pixels[4 * (y * image.PixelWidth + x) + 3] != 0)
                            throw new InvalidDataException($"Clipped thumbnail for {tile.Label}.");
            }
            else if (!unavailableCharacters.ContainsKey(original.Identity) || tile.Thumbnail is not null)
                throw new InvalidDataException($"Unresolved source for {tile.Label}.");
            File.AppendAllText(log, $"{tile.Label} {original.Identity} {tile.Source} {unavailableCharacters.GetValueOrDefault(original.Identity)}\n");
        }
        Check(browser.Count == 41 && loaded.Length == characterPreviewCount && loaded.Length + unavailableCharacters.Count == 41
            && AssetCount.Text.Contains($"{loaded.Length} previews"), $"All groups accounted for, {loaded.Length} rendered, {ticks} dispatcher ticks");
        await Capture(Path.Combine(output, $"character-grid-{region}.png"));
        AssetTiles.ScrollIntoView(AssetTiles.Items[^1]);
        await Capture(Path.Combine(output, $"character-grid-{region}-last.png"));

        if (CharacterVariantOutfit.Items.OfType<CharacterLook>().FirstOrDefault(look => look.Catalog) is { } catalog)
        {
            CharacterVariantOutfit.SelectedItem = catalog;
            await pendingCharacterGrid.WaitAsync(TimeSpan.FromSeconds(15));
            Check(AssetTiles.SelectedItem is BrowserItem { Label: "Bentley", Actor: null, Thumbnail: not null }
                && rigPreview is { Skins: > 0 } && characterPreviewCount == loaded.Length,
                "Switching to the catalog rig refreshes the tile after the background queue is idle");
            CharacterVariantOutfit.SelectedItem = CharacterVariantOutfit.Items.OfType<CharacterLook>()
                .Single(look => !look.Catalog && look.OutfitId is null);
            await pendingCharacterPreview.WaitAsync(TimeSpan.FromSeconds(15));
            Check(AssetTiles.SelectedItem is BrowserItem { Thumbnail: not null } restored
                && restored.Value == selected.Value && characterPreviewCount == loaded.Length,
                "Switching back restores the full Bentley pose and thumbnail");
        }

        var files = loaded.ToDictionary(tile => tile.Value, tile => File.GetLastWriteTimeUtc(tile.Value));
        Show("home");
        Run("characters");
        await AwaitCharacterLibrary();
        Check(browser.Count == 41 && characterPreviewCount == loaded.Length &&
            browser.Where(tile => tile.Actor is null).All(tile => files.TryGetValue(tile.Value, out var stamp) &&
                File.GetLastWriteTimeUtc(tile.Value) == stamp), "Verified cache reused without regenerating valid previews");
        Show("home");
        await pendingCharacterGrid.WaitAsync(TimeSpan.FromSeconds(15));
        Check(loaded.Length == 41, "Every character in this reference installation has a verified preview");
    }
}
