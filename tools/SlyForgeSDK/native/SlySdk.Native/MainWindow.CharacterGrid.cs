using System.Collections.ObjectModel;
using System.IO;
using System.Text.Json;
using System.Windows;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Media.Media3D;
using System.Windows.Threading;
using Actor = SlySdk.Native.SafeHouseCharacterIndex.Actor;
using Game = SlySdk.Native.SafeHouseInstallations.Installation;

namespace SlySdk.Native;

public partial class MainWindow
{
    // One extractor per window, including manually selected variants. A click
    // interrupts speculative work and takes precedence over offscreen tiles.
    private readonly SemaphoreSlim characterWorker = new(1, 1);
    private CancellationTokenSource? characterGridCancellation, automaticCharacterRequest;
    private Task pendingCharacterGrid = Task.CompletedTask;
    private readonly Dictionary<string, string> unavailableCharacters = new(StringComparer.OrdinalIgnoreCase);
    private bool updatingCharacterTile;

    private string characterCacheRoot = Local;
    private readonly Dictionary<string, (long Size, long Stamp)> characterThumbnailStamps = new(StringComparer.OrdinalIgnoreCase);

    private ImageSource? CharacterThumbnail(string path)
    {
        if (!thumbnails.TryGetValue(path, out var image) || !characterThumbnailStamps.TryGetValue(path, out var saved))
            return null;
        var file = new FileInfo(path);
        return file.Exists && saved == (file.Length, file.LastWriteTimeUtc.Ticks) ? image : null;
    }

    private void RememberCharacterThumbnail(BrowserItem model)
    {
        if (model is not { Actor: null, Thumbnail: { } image }) return;
        var file = new FileInfo(model.Value);
        if (!file.Exists) return;
        thumbnails[model.Value] = image;
        characterThumbnailStamps[model.Value] = (file.Length, file.LastWriteTimeUtc.Ticks);
    }

    private ObservableCollection<BrowserItem> CharacterRows(IEnumerable<BrowserItem> rows) => new(rows);

    private void StopCharacterGrid()
    {
        characterPreviewCancellation?.Cancel();
        characterGridCancellation?.Cancel();
        characterGridCancellation?.Dispose();
        characterGridCancellation = null;
        unavailableCharacters.Clear();
        AssetCount.ToolTip = null;
    }

    private void CharacterGridClosed(object? sender, EventArgs e) => StopCharacterGrid();

    private void StartCharacterGrid(Game game)
    {
        characterGridCancellation = new();
        pendingCharacterGrid = WarmCharacterGrid(game, characterGridCancellation.Token);
    }

    private bool CharacterInView(BrowserItem item)
    {
        if (AssetTiles.ItemContainerGenerator.ContainerFromItem(item) is not FrameworkElement row
            || !row.IsVisible || row.ActualHeight <= 0) return false;
        var origin = row.TranslatePoint(new Point(), AssetTiles);
        return origin.Y < AssetTiles.ActualHeight && origin.Y + row.ActualHeight > 0;
    }

    private async Task WarmCharacterGrid(Game game, CancellationToken token)
    {
        bool Current() => !token.IsCancellationRequested && BrowsingOriginalCharacters && activeInstallation == game;
        try
        {
            // Complete the initial binding and let a selected source start first.
            await Dispatcher.Yield(DispatcherPriority.Background);
            if (!Current()) return;
            var bundled = File.Exists(SafeHouseInstallations.BundledRuntimePath);
            var candidates = browser.Select(row => row.Actor).OfType<Actor>().ToArray();
            var cached = await Task.Run(() =>
            {
                var ready = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
                foreach (var actor in candidates)
                {
                    token.ThrowIfCancellationRequested();
                    if (File.Exists(SafeHouseCharacterPreview.CachePath(characterCacheRoot, game, actor)))
                        ready.Add(actor.Identity);
                }
                return ready;
            }, token);
            bool LocalPreview(BrowserItem row) => row.Actor is null || cached.Contains(row.Actor.Identity);
            while (Current())
            {
                if (characterPreviewCancellation is not null)
                {
                    await pendingCharacterPreview.WaitAsync(token);
                    continue;
                }

                bool Pending(BrowserItem row) => row.Thumbnail is null && CharacterSource(row) is { } source
                    && !unavailableCharacters.ContainsKey(source.Identity) && (bundled || LocalPreview(row));
                // Consult the current filter and scroll position again after each result.
                var filtered = AssetTiles.Items.OfType<BrowserItem>().Where(Pending).ToArray();
                var visible = filtered.Where(CharacterInView).ToArray();
                var tile = visible.FirstOrDefault(LocalPreview) ?? filtered.FirstOrDefault(LocalPreview)
                    ?? browser.FirstOrDefault(row => Pending(row) && LocalPreview(row))
                    ?? visible.FirstOrDefault() ?? filtered.FirstOrDefault() ?? browser.FirstOrDefault(Pending);
                if (tile is null || CharacterSource(tile) is not { } actor) break;
                using var request = CancellationTokenSource.CreateLinkedTokenSource(token);
                automaticCharacterRequest = request;
                try
                {
                    Actor[] neighbours = tile.Actor is not { OutfitId: null } ? [] : browser.Where(Pending)
                        .Select(row => row.Actor).OfType<Actor>()
                        .Where(other => other.OutfitId is null && other.WorldRecord == actor.WorldRecord && other.Identity != actor.Identity)
                        .Take(12).ToArray();
                    var model = await PrepareCharacterPreview(game, tile, actor, request.Token, neighbours);
                    if (!Current() || request.IsCancellationRequested) continue;
                    PublishCharacterTile(tile, model, open: false);
                    // Siblings were exported at the same time. Render them
                    // before paying the startup cost for another world.
                    foreach (var sibling in neighbours) cached.Add(sibling.Identity);
                }
                catch (OperationCanceledException) when (request.IsCancellationRequested) { }
                catch (Exception issue) when (IsCharacterPreviewFailure(issue))
                {
                    if (!Current() || request.IsCancellationRequested) continue;
                    MarkCharacterUnavailable(game, tile, actor, issue);
                }
                finally
                {
                    if (ReferenceEquals(automaticCharacterRequest, request)) automaticCharacterRequest = null;
                }
                await Dispatcher.Yield(DispatcherPriority.Background);
            }
        }
        catch (OperationCanceledException) when (token.IsCancellationRequested) { }
        catch (Exception issue) when (IsCharacterPreviewFailure(issue))
        {
            if (Current()) Log(T($"Personagebibliotheek · {issue.Message}", $"Character library · {issue.Message}"), true);
        }
    }

    private static bool IsCharacterPreviewFailure(Exception issue) => issue is IOException or UnauthorizedAccessException
        or InvalidDataException or InvalidOperationException or ArgumentException or System.ComponentModel.Win32Exception
        or TimeoutException or JsonException or NotSupportedException or KeyNotFoundException or FormatException
        or OverflowException or IndexOutOfRangeException or System.Runtime.InteropServices.COMException;

    private async Task<BrowserItem> PrepareCharacterPreview(Game game, BrowserItem item, Actor actor,
        CancellationToken token, Actor[]? neighbours = null)
    {
        await characterWorker.WaitAsync(token);
        try
        {
            var (path, image) = await Task.Run(async () =>
            {
                token.ThrowIfCancellationRequested();
                if (item.Actor is null) return (item.Value, RenderCharacterTile(item.Value, token));
                var file = SafeHouseCharacterPreview.CachePath(characterCacheRoot, game, actor)
                    ?? throw new InvalidDataException("The actor, graphics or preview runtime is missing.");
                if (File.Exists(file))
                {
                    try { return (file, RenderCharacterTile(file, token, actor)); }
                    catch (Exception issue) when (IsCharacterPreviewFailure(issue))
                    {
                        // Only the generated cache is replaceable. A catalog
                        // model and the installed game data stay read-only.
                    }
                }
                var others = new List<(Actor, string)>();
                if (neighbours is not null)
                    foreach (var other in neighbours)
                        if (SafeHouseCharacterPreview.CachePath(characterCacheRoot, game, other) is { } target)
                            others.Add((other, target));
                await SafeHouseCharacterPreview.Extract(game, actor, file, token, others).ConfigureAwait(false);
                return (file, RenderCharacterTile(file, token, actor));
            }, token);
            token.ThrowIfCancellationRequested();
            return (item.Actor is null ? item : CharacterPose(game, actor, path)) with { Thumbnail = image };
        }
        finally { characterWorker.Release(); }
    }

    // No controls, UI resources or shared WPF objects on the worker. A frozen
    // bitmap is the only object that crosses back to the window dispatcher.
    private static BitmapSource RenderCharacterTile(string path, CancellationToken token, Actor? pose = null)
    {
        token.ThrowIfCancellationRequested();
        var parts = GltfModels.Read(File.ReadAllBytes(path), name => GltfModels.ReadSidecar(Path.GetDirectoryName(path)!, name));
        // The trainer catalog jacket is valid glTF, but is never a full actor.
        // Reject it if an old or replaced pose cache contains that geometry.
        if (pose?.Identity == BentleyTrainer &&
            parts.Where(part => part.Triangles > 0 && !part.Geometry.Bounds.IsEmpty).Take(2).Count() < 2)
            throw new InvalidDataException("Bentley’s level pose is incomplete. Check your game files and runtime.");
        return RenderMeshTile(parts, token);
    }

    private static BitmapSource RenderMeshTile(IReadOnlyList<GltfModels.Part> parts, CancellationToken token)
    {
        var model = new Model3DGroup();
        foreach (var part in parts)
        {
            token.ThrowIfCancellationRequested();
            if (part.Triangles <= 0 || part.Geometry.Bounds.IsEmpty) continue;
            var material = new DiffuseMaterial(CreateSurfaceBrush(part));
            model.Children.Add(new GeometryModel3D(part.Geometry, material) { BackMaterial = material });
        }
        var bounds = model.Bounds;
        var radius = new Vector3D(bounds.SizeX, bounds.SizeY, bounds.SizeZ).Length;
        if (bounds.IsEmpty || !(radius > 0) || !double.IsFinite(radius))
            throw new InvalidDataException("The asset has no visible mesh.");
        var center = new Point3D(bounds.X + bounds.SizeX / 2, bounds.Y + bounds.SizeY / 2, bounds.Z + bounds.SizeZ / 2);
        model.Children.Add(new AmbientLight(Color.FromRgb(155, 159, 184)));
        model.Children.Add(new DirectionalLight(Colors.Wheat, new Vector3D(-3, -5, -4)));
        var direction = new Vector3D(.65, .35, 1); direction.Normalize();
        const int width = 144, height = 100;
        // Fit the projected silhouette, including long tails or wheelchairs.
        // A bounding sphere would leave many thumbnails half empty.
        var right = Vector3D.CrossProduct(new Vector3D(0, 1, 0), direction);
        right.Normalize();
        var up = Vector3D.CrossProduct(direction, right);
        var extent = Rect.Empty;
        foreach (var part in parts)
        {
            token.ThrowIfCancellationRequested();
            if (part.Triangles <= 0) continue;
            foreach (var point in part.Geometry.Positions)
            {
                var delta = point - center;
                extent.Union(new Point(Vector3D.DotProduct(delta, right), Vector3D.DotProduct(delta, up)));
            }
        }
        var span = Math.Max(extent.Width, extent.Height * width / height);
        if (!(span > 0) || !double.IsFinite(span)) throw new InvalidDataException("Invalid projected bounds.");
        center += right * (extent.X + extent.Width / 2) + up * (extent.Y + extent.Height / 2);
        var view = new Viewport3DVisual
        {
            Viewport = new Rect(0, 0, width, height),
            Camera = new OrthographicCamera(center + direction * radius * 2, -direction, up, span * 1.14)
                { NearPlaneDistance = radius * .1, FarPlaneDistance = radius * 4 }
        };
        view.Children.Add(new ModelVisual3D { Content = model });
        var bitmap = new RenderTargetBitmap(width, height, 96, 96, PixelFormats.Pbgra32);
        bitmap.Render(view);
        var pixels = new byte[width * height * 4];
        bitmap.CopyPixels(pixels, width * 4, 0);
        if (!pixels.AsSpan().ContainsAnyExcept((byte)0))
            throw new InvalidDataException("The mesh preview is empty.");
        bitmap.Freeze();
        return bitmap;
    }

    private void MarkCharacterUnavailable(Game game, BrowserItem item, Actor actor, Exception issue)
    {
        if (!browser.Contains(item)) return;
        unavailableCharacters[actor.Identity] = issue.Message;
        var source = new BrowserItem(CharacterName(actor), actor.Identity, Actor: actor,
            Source: $"{GameLabel(game)} · {T("Geen preview", "Unavailable")}");
        PublishCharacterTile(item, source, open: false);
        Log(T($"Personagepreview · {item.Label} · {issue.Message}", $"Character preview · {item.Label} · {issue.Message}"), true);
    }

    private void PublishCharacterTile(BrowserItem previous, BrowserItem next, bool open)
    {
        var index = browser.IndexOf(previous);
        if (index < 0 || !BrowsingOriginalCharacters) return;
        browser[index] = next;
        if (next is { Actor: null, Thumbnail: not null })
        {
            RememberCharacterThumbnail(next);
            unavailableCharacters.Remove(next.CatalogTarget!);
        }
        // Replacing an unselected item must not rebind the whole list, reset
        // scroll, interrupt a rig animation or change the search query.
        if (AssetTiles.ItemsSource is ObservableCollection<BrowserItem> rows && rows.Contains(previous))
        {
            var row = rows.IndexOf(previous);
            var selected = Equals(AssetTiles.SelectedItem, previous);
            updatingCharacterTile = true;
            selecting = true;
            try
            {
                rows[row] = next;
                if (selected)
                {
                    AssetTiles.SelectedItem = open ? null : next;
                    if (!open && rigAnimationSource == previous) rigAnimationSource = next;
                }
            }
            finally { selecting = false; updatingCharacterTile = false; }
            if (selected && open) AssetTiles.SelectedItem = next;
        }
        characterPreviewCount = browser.Count(row => row is { Actor: null, Thumbnail: not null });
        var failures = browser.Count(row => row.Actor is { } actor && unavailableCharacters.ContainsKey(actor.Identity));
        AssetCount.ToolTip = T($"{characterPreviewCount} previews · {failures} niet beschikbaar · kies een kaart om opnieuw te proberen",
            $"{characterPreviewCount} previews · {failures} unavailable · select a tile to retry");
        UpdateAssetSummary(AssetTiles.Items.Count);
    }
}
