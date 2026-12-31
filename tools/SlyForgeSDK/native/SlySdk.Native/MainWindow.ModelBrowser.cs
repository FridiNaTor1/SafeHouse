using System.Collections.ObjectModel;
using System.ComponentModel;
using System.Buffers.Binary;
using System.IO;
using System.Windows;
using System.Windows.Media.Imaging;
using System.Windows.Threading;
using Game = SlySdk.Native.SafeHouseInstallations.Installation;

namespace SlySdk.Native;

public partial class MainWindow
{
    // One state object per displayed row. A completed thumbnail never replaces
    // the selected item, restarts an animation or moves the keyboard focus.
    private sealed class GameTile(string loading) : INotifyPropertyChanged
    {
        public BitmapSource? Image { get; private set; }
        public string Status { get; private set; } = loading;
        public string? Error { get; private set; }
        internal (Game Game, SafeHouseCharacterIndex.Actor Actor)? Pose { get; set; }
        internal Task<BrowserItem?>? LoadingPose { get; set; }
        public event PropertyChangedEventHandler? PropertyChanged;

        internal void Publish(BitmapSource? image, string status = "", string? error = null)
        {
            Image = image;
            Status = status;
            Error = error;
            PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(string.Empty));
        }
    }

    private const int GameTileLimit = GameTexturePageSize * 4;
    private const string BentleyTrainer = "i_trainer:97:25";
    private readonly record struct TileSource(string File, long Size, long Stamp)
    {
        internal static TileSource Read(string file)
        {
            var info = new FileInfo(file);
            return new(file, info.Length, info.LastWriteTimeUtc.Ticks);
        }
        internal bool Current() => this == Read(File);
    }

    private readonly Dictionary<string, (TileSource[] Files, BitmapSource Image)> gameTileCache = new(StringComparer.OrdinalIgnoreCase);
    private readonly Queue<string> gameTileKeys = new();
    private readonly SemaphoreSlim gameTileWorker = new(1, 1), gameSelectionWorker = new(1, 1);
    private CancellationTokenSource? gameGridRequest, gameSelectionRequest;
    private Task pendingGameGrid = Task.CompletedTask, pendingBrowserSelection = Task.CompletedTask;
    private int gameTileCacheHits;

    private void CancelGameSelection()
    {
        gameSelectionRequest?.Cancel();
        gameSelectionRequest = null;
        pendingBrowserSelection = Task.CompletedTask;
    }

    private void StopGameBrowser()
    {
        CancelGameSelection();
        gameGridRequest?.Cancel();
        gameGridRequest?.Dispose();
        gameGridRequest = null;
        pendingGameGrid = Task.CompletedTask;
        Closed -= CloseGameBrowser;
    }

    private void CloseGameBrowser(object? sender, EventArgs e) => StopGameBrowser();

    private BrowserItem[] StartGamePage(IEnumerable<BrowserItem> source)
    {
        var rows = source.Select(row => row with { Gallery = new GameTile(T("Laden…", "Loading…")) }).ToArray();
        if (rows.Length == 0 || activeInstallation == null && !BrowsingPersonalObj) return rows;
        Closed += CloseGameBrowser;
        gameGridRequest = new();
        var token = gameGridRequest.Token;
        var poses = rows.Where(IsPendingPose).ToArray();
        var jobs = new List<Task> { WarmGamePage(rows, token) };
        if (poses.Length != 0 && activeInstallation is { } game)
        {
            var index = TrainerIndex(game, token);
            foreach (var row in poses)
                jobs.Add(row.Gallery!.LoadingPose = ResolveGamePose(game, row, index, poses, token));
        }
        pendingGameGrid = Task.WhenAll(jobs);
        return rows;
    }

    private async Task<BrowserItem?> ResolveGamePose(Game game, BrowserItem item,
        Task<SafeHouseCharacterIndex.Actor[]> indexTask, BrowserItem[] page, CancellationToken token)
    {
        try
        {
            await Dispatcher.Yield(DispatcherPriority.Background);
            token.ThrowIfCancellationRequested();
            var (actor, pose) = await TrainerPose(game, item, indexTask, token, page);
            token.ThrowIfCancellationRequested();
            if (!BrowsingPalMeshes || activeInstallation != game ||
                AssetTiles.ItemsSource is not ObservableCollection<BrowserItem> rows) return null;
            int index = rows.IndexOf(item);
            if (index < 0) return null;
            item.Gallery!.Pose = (game, actor);
            var model = pose with { Gallery = item.Gallery, Source = item.Source };
            var selected = ReferenceEquals(AssetTiles.SelectedItem, item);
            var wasSelecting = selecting;
            selecting = true;
            try
            {
                // Only this transition changes the actual asset path (actor → GLB).
                rows[index] = model;
                if (selected) AssetTiles.SelectedItem = model;
            }
            finally { selecting = wasSelecting; }
            item.Gallery!.Publish((BitmapSource)pose.Thumbnail!);
            return model;
        }
        catch (OperationCanceledException) when (token.IsCancellationRequested) { }
        catch (Exception issue) when (IsCharacterPreviewFailure(issue))
        {
            if (!token.IsCancellationRequested) FailGameTile(item, issue);
        }
        return null;
    }

    private async Task WarmGamePage(BrowserItem[] items, CancellationToken token)
    {
        try
        {
            // Let WPF bind the page and finish layout before testing which tiles are visible.
            await Dispatcher.Yield(DispatcherPriority.Background);
            var pending = items.Where(row => !IsPendingPose(row)).ToList();
            while (pending.Count != 0 && !token.IsCancellationRequested)
            {
                var row = pending.FirstOrDefault(item => ReferenceEquals(item, AssetTiles.SelectedItem))
                    ?? pending.FirstOrDefault(CharacterInView) ?? pending[0];
                pending.Remove(row);
                try
                {
                    await gameTileWorker.WaitAsync(token);
                    BitmapSource image;
                    try { image = await Task.Run(() => ReadGameTile(row, token), token); }
                    finally { gameTileWorker.Release(); }
                    token.ThrowIfCancellationRequested();
                    row.Gallery!.Publish(image);
                }
                catch (Exception issue) when (IsCharacterPreviewFailure(issue))
                {
                    if (!token.IsCancellationRequested) FailGameTile(row, issue);
                }
                await Dispatcher.Yield(DispatcherPriority.Background);
            }
        }
        catch (OperationCanceledException) when (token.IsCancellationRequested) { }
    }

    // Only the single thumbnail worker touches this bounded in-memory cache.
    // glTF buffers and textures can change independently from the main file.
    private BitmapSource ReadGameTile(BrowserItem row, CancellationToken token)
    {
        if (gameTileCache.TryGetValue(row.Value, out var saved) && saved.Files.All(source => source.Current()))
        {
            Interlocked.Increment(ref gameTileCacheHits);
            return saved.Image;
        }
        token.ThrowIfCancellationRequested();
        var files = new List<TileSource> { TileSource.Read(row.Value) };
        var image = IsGameTexture(row) ? ReadGamePngTile(row.Value) : RenderMeshTile(ReadGameMesh(row, false, files), token);
        token.ThrowIfCancellationRequested();
        if (!gameTileCache.ContainsKey(row.Value))
        {
            if (gameTileKeys.Count == GameTileLimit) gameTileCache.Remove(gameTileKeys.Dequeue());
            gameTileKeys.Enqueue(row.Value);
        }
        gameTileCache[row.Value] = (files.Distinct().ToArray(), image);
        return image;
    }

    private static BitmapSource ReadGamePngTile(string file)
    {
        using var source = File.OpenRead(file);
        Span<byte> header = stackalloc byte[24];
        source.ReadExactly(header);
        int width = BinaryPrimitives.ReadInt32BigEndian(header[16..]);
        int height = BinaryPrimitives.ReadInt32BigEndian(header[20..]);
        if (!header[12..16].SequenceEqual("IHDR"u8) || width <= 0 || height <= 0)
            throw new InvalidDataException("Invalid PNG dimensions.");
        source.Position = 0;
        var image = new BitmapImage();
        image.BeginInit();
        image.CacheOption = BitmapCacheOption.OnLoad;
        image.StreamSource = source;
        if (100L * width >= 144L * height) image.DecodePixelWidth = Math.Min(width, 144);
        else image.DecodePixelHeight = Math.Min(height, 100);
        image.EndInit();
        image.Freeze();
        return image;
    }

    private static IReadOnlyList<GltfModels.Part> ReadGameMesh(BrowserItem row, bool influences, List<TileSource>? files = null)
    {
        if (IsPalObj(row)) return LocalPalMeshes.Read(row.Value);
        var directory = Path.GetDirectoryName(row.Value)!;
        return GltfModels.Read(File.ReadAllBytes(row.Value), relative =>
        {
            var bytes = GltfModels.ReadSidecar(directory, relative);
            files?.Add(TileSource.Read(Path.GetFullPath(Path.Combine(directory, Uri.UnescapeDataString(relative)))));
            return bytes;
        }, influences);
    }

    private void FailGameTile(BrowserItem item, Exception issue)
    {
        item.Gallery!.Publish(null, T("Geen voorbeeld", "Unavailable"), issue.Message);
    }

    private void BeginGamePreview(BrowserItem item)
    {
        CancelGameSelection();
        WorkspaceTitle.Text = T($"Laden… · {item.Label}", $"Loading… · {item.Label}");
        UpdatePreviewEditButton();
        pendingBrowserSelection = ShowGameSelection(item);
    }

    private async Task ShowGameSelection(BrowserItem item)
    {
        using var request = new CancellationTokenSource();
        gameSelectionRequest = request;
        var token = request.Token;
        var game = activeInstallation;
        bool Current() => !token.IsCancellationRequested && ReferenceEquals(request, gameSelectionRequest)
            && game == activeInstallation && (BrowsingGameTextures || BrowsingPalMeshes)
            && AssetTiles.SelectedItem is BrowserItem row && ReferenceEquals(row.Gallery, item.Gallery);
        try
        {
            await Dispatcher.Yield(DispatcherPriority.Background);
            if (!Current()) return;
            if (IsPendingPose(item))
            {
                var ready = await item.Gallery!.LoadingPose!.WaitAsync(token);
                if (!Current()) return;
                if (ready is null)
                    throw new InvalidDataException(T($"De levelpose van {item.Label} ontbreekt. Controleer de spelbestanden en de runtime.",
                        $"{item.Label}’s level pose is unavailable. Check your game files and runtime."));
                item = ready;
            }

            // Selected assets have a separate lane. A slow offscreen OBJ must never
            // hold up the image or model the user has just clicked.
            await gameSelectionWorker.WaitAsync(token);
            BitmapSource? pixels = null;
            IReadOnlyList<GltfModels.Part>? parts = null;
            try
            {
                if (IsGameTexture(item)) pixels = await Task.Run(() => DecodeTexture(item), token);
                else parts = await Task.Run(() => ReadGameMesh(item, true), token);
            }
            finally { gameSelectionWorker.Release(); }
            if (!Current()) return;
            if (pixels is not null) LoadTexture(item, pixels);
            else if (parts is not null)
            {
                if (IsPalObj(item)) { previewedObj = item.Value; objPreview = parts; }
                PreviewAsset(item, prepared: parts);
            }
        }
        catch (OperationCanceledException) when (token.IsCancellationRequested) { }
        catch (Exception issue) when (IsCharacterPreviewFailure(issue))
        {
            if (!Current()) return;
            var detail = item.Gallery!.Error ?? issue.Message;
            ClearAssetPreview();
            UpdatePreviewEditButton();
            WorkspaceTitle.Text = T($"Geen voorbeeld · {item.Label}", $"Unavailable · {item.Label}");
            InspectorName.Text = item.Label;
            InspectorDetails.Text = issue.Message;
            InspectorDetails.ToolTip = detail;
            if (BrowsingPalMeshes)
            {
                SceneWorkspace.Visibility = CharacterSourceLevel.Visibility = Visibility.Collapsed;
                CharacterSourcePreview.Visibility = Visibility.Visible;
                CharacterSourceMessage.Text = issue.Message;
                CharacterSourceMessage.ToolTip = detail;
            }
            Log($"{item.Label} · {detail}", true);
        }
        finally
        {
            if (ReferenceEquals(gameSelectionRequest, request)) gameSelectionRequest = null;
        }
    }
}
