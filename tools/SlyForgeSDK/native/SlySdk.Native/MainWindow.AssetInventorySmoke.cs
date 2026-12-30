using System.IO;
using System.Security.Cryptography;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media.Media3D;
using System.Windows.Threading;
using HelixToolkit.Wpf;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeAssets(string output)
    {
        const string KnownTexture = "128x128_000daebd420aebeb.png";
        Width = 1280;
        Height = 720;
        Run("language-en");

        var counts = new List<string>();
        foreach (var region in new[] { "Europe", "USA" })
        {
            var game = installedGames.SingleOrDefault(installation => installation.Region == region)
                ?? throw new InvalidOperationException($"Asset smoke requires an installed Sly 3 {region} extraction.");
            UseInstallation(game);
            Show("home");
            Show("assets");
            var isPal = region == "Europe";
            if (!BrowsingPalMeshes || !AuthoritativeSource(GameAssetChoice.Content, game))
                throw new InvalidOperationException("The selected game is not the default mesh source.");

            var originalModelCount = assetMatchTotal;
            if (isPal)
            {
                if (originalModelCount <= GameTexturePageSize || AssetTiles.Items.Count != GameTexturePageSize
                    || AssetTiles.Items.Cast<BrowserItem>().Any(item => item.FromProject || item.Source == "SDK"))
                    throw new InvalidOperationException("Original PAL meshes must be paged and use the local game exports.");
                BrowserQuery.Text = "v_door_apt";
                if (AssetTiles.Items.Cast<BrowserItem>().FirstOrDefault(IsPalObj) is not { } door
                    || ReadAsset(door).Sum(part => part.Triangles) == 0)
                    throw new InvalidOperationException("The original Venice door mesh did not render.");
                var authoredGlb = ReadPortableModel(door);
                if (SafeHouseWorldMeshes.ValidateModel(authoredGlb) != ReadAsset(door).Sum(part => part.Triangles))
                    throw new InvalidOperationException("The SDK's exported original mesh lost triangles before native staging.");
            }
            else
            {
                var models = AssetTiles.Items.Cast<BrowserItem>().ToArray();
                if (originalModelCount != trainerModels.Length || AssetEmpty.IsVisible ||
                    models.Any(item => IsPalObj(item) || !IsPendingPose(item) || !item.Source.StartsWith("Sly 3 USA", StringComparison.Ordinal)))
                    throw new InvalidOperationException("PAL mesh exports leaked into the USA inventory.");
                await Task.WhenAll(pendingBrowserSelection, pendingGameGrid).WaitAsync(TimeSpan.FromSeconds(110));
                if (AssetTiles.Items.Cast<BrowserItem>().Any(item => item.Gallery?.Pose?.Game != game || item.Thumbnail is null))
                    throw new InvalidOperationException("A USA trainer pose did not resolve from its own game.");
            }
            await Capture(Path.Combine(output, $"game-meshes-{region}.png"));

            Run("characters");
            await AwaitCharacterLibrary();
            if (!BrowsingOriginalCharacters || BrowserQuery.Text.Length != 0 || !AuthoritativeSource(CharacterAssetChoice.Content, game))
                throw new InvalidOperationException("The Characters action did not open the correct original source.");
            var characterCount = assetMatchTotal;
            if (isPal)
            {
                var readyUntil = DateTime.UtcNow.AddSeconds(60);
                while (characterPreviewCount < 4 && !pendingCharacterGrid.IsCompleted && DateTime.UtcNow < readyUntil)
                    await Task.WhenAny(pendingCharacterGrid, Task.Delay(100));
            }
            var previewCount = characterPreviewCount;
            if (characterCount != 41 || previewCount != browser.Count(item => item.Actor is null && item.Thumbnail is not null)
                || (isPal && previewCount < 4))
                throw new InvalidOperationException("The selected edition's actor records or the verified preview count is incorrect.");
            if (isPal)
            {
                AssetTiles.SelectedItem = AssetTiles.Items.Cast<BrowserItem>().Single(item => item.Label == "Sly Cooper");
                if (SceneVisual.Content?.Bounds.IsEmpty != false || rigPreview is not { Skins: > 0, Clips.Length: > 0 })
                    throw new InvalidOperationException("The original PAL character rig and clips did not load.");
                var bounds = SceneVisual.Content.Bounds;
                var corners = from x in new[] { bounds.X, bounds.X + bounds.SizeX }
                              from y in new[] { bounds.Y, bounds.Y + bounds.SizeY }
                              from z in new[] { bounds.Z, bounds.Z + bounds.SizeZ }
                              select new Point3D(x, y, z);
                var viewport = Viewport.Viewport;
                if (viewport.Point3DtoPoint2D(corners).Any(point => !double.IsFinite(point.X) || !double.IsFinite(point.Y)
                    || point.X < 3 || point.X > viewport.ActualWidth - 3 || point.Y < 3 || point.Y > viewport.ActualHeight - 3))
                    throw new InvalidOperationException("The original PAL character is clipped in the compact viewport.");
                await Capture(Path.Combine(output, "pal-characters.png"));
            }
            else
            {
                var actor = AssetTiles.Items.Cast<BrowserItem>().Single(item => CharacterSource(item) is { Group: "ecto_swarmer", Oid: 56250 });
                AssetTiles.SelectedItem = actor;
                AssetTiles.ScrollIntoView(actor);
                if (actor.Actor is not null)
                {
                    if (SceneVisual.Content is not null || !InspectorDetails.Text.Contains("OID 56250", StringComparison.Ordinal)
                        || GalleryAdd.IsEnabled || SceneWorkspace.IsVisible || !CharacterSourcePreview.IsVisible)
                        throw new InvalidOperationException("A USA source record masqueraded as an editable renderable model.");
                }
                else if (actor.Thumbnail is null || SceneVisual.Content?.Bounds.IsEmpty != false || !File.Exists(actor.Value))
                    throw new InvalidOperationException("A USA cached character has no valid preview.");
                await Capture(Path.Combine(output, "usa-character-sources.png"));

                if (File.Exists(Path.Combine(Local, "USA Catalog", "npc-bunny-swarmer.gltf")))
                {
                    var bunny = AssetTiles.Items.Cast<BrowserItem>().Single(item => item.Label == "Bunny Swarmer");
                    AssetTiles.SelectedItem = bunny;
                    AssetTiles.ScrollIntoView(bunny);
                    if (bunny.CatalogTarget != "h_ext:56:101530" || SceneVisual.Content?.Bounds.IsEmpty != false
                        || rigPreview is not { Skins: 9, Joints.Length: > 20 }
                        || ReadAsset(bunny).Where(part => part.BaseColor is not null).Select(part => part.MaterialIndex).Distinct().Count() != 4)
                        throw new InvalidOperationException("The original USA Bunny Swarmer did not render with its rig and textures.");
                    RigFlag.IsChecked = true;
                    ShowRigLines(this, new System.Windows.RoutedEventArgs());
                    await Capture(Path.Combine(output, "usa-bunny-swarmer.png"));
                }
            }

            Show("textures");
            var directory = Path.Combine(game.DataDirectory, "Textures");
            var expected = Directory.EnumerateFiles(directory, "*.png")
                .Count(file => SafeHouseTexturePack.IsTextureName(Path.GetFileName(file)));
            if (!BrowsingGameTextures || expected == 0 || expected != assetMatchTotal || !AuthoritativeSource(GameAssetChoice.Content, game))
                throw new InvalidOperationException("The linked game's PNG inventory or count is incorrect.");
            var initial = ((BrowserItem)AssetTiles.Items[0]).Value;
            PageGameTextures(1);
            if (((BrowserItem)AssetTiles.Items[0]).Value == initial)
                throw new InvalidOperationException("The texture pager did not change the displayed page.");
            BrowserQuery.Text = KnownTexture;
            await pendingBrowserSelection;
            if (AssetTiles.Items.Count != 1 || textureAsset?.Value != Path.Combine(directory, KnownTexture)
                || texture is not { PixelWidth: 128, PixelHeight: 128 } || !IsGameTexture(textureAsset))
                throw new InvalidOperationException("The original game PNG did not load from the selected edition's extraction.");
            BrowserQuery.Clear();
            await Capture(Path.Combine(output, $"game-textures-{region}.png"));
            counts.Add($"{GameLabel(game)} · {originalModelCount} renderable models · {characterCount} genuine actor groups ({previewCount} renderable characters) · {expected} original PNGs");

            Show("assets");
            AssetSource.SelectedIndex = 0;
            if (AssetTiles.Items.Count != 0 || !AssetEmpty.IsVisible)
                throw new InvalidOperationException("A bundled example or game export appeared in an empty project library.");
        }

        Run("language-nl");
        Show("textures");
        if (!((string)GameAssetChoice.Content).StartsWith("Speltexturen", StringComparison.Ordinal)
            || !AssetCount.Text.EndsWith("texturen", StringComparison.Ordinal))
            throw new InvalidOperationException("The asset source and count did not switch to Dutch.");
        await SmokeEditablePalModel(output);
        counts.Add("PAL China door · created an editable model through its context menu, assigned and saved a replacement PNG.");
        File.WriteAllLines(Path.Combine(output, "asset-inventory-pass.txt"), counts);
    }

    private async Task SmokeEditablePalModel(string output)
    {
        UseInstallation(installedGames.Single(game => game.Region == "Europe"));
        StartProject("China door UV check", "Sly Forge", demo: false, includeSourceExamples: false);
        Show("assets");
        BrowserQuery.Text = "c_door_square";
        var source = AssetTiles.Items.Cast<BrowserItem>().Single(item => IsPalObj(item) && item.Source == "PAL OBJ · c_ext");
        AssetTiles.SelectedItem = source;
        await pendingBrowserSelection;
        var originalHash = SHA256.HashData(File.ReadAllBytes(source.Value));
        var original = ReadAsset(source);
        AssetTiles.ScrollIntoView(source);
        await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
        if (AssetTiles.ItemContainerGenerator.ContainerFromItem(source) is not ListBoxItem row)
            throw new InvalidOperationException("The original China door does not have a model tile.");
        OpenAssetTileContextMenu(row, null!);
        var copy = row.ContextMenu.Items.OfType<MenuItem>().Single(item => (string)item.Header == "Maak bewerkbare modelkopie");
        copy.RaiseEvent(new RoutedEventArgs(MenuItem.ClickEvent));
        if (AssetTiles.SelectedItem is not BrowserItem { FromProject: true } editable || AssetSource.SelectedIndex != 0
            || SceneVisual.Content?.Bounds.IsEmpty != false || !MaterialReplaceButton.IsEnabled
            || MaterialSwatches.SelectedItem is not MaterialSwatch { Index: int material, Albedo: null })
            throw new InvalidOperationException("Creating an editable copy did not open the project mesh and its texture assignment.");
        var initial = ReadAsset(editable);
        if (initial.Count != original.Count || initial.Sum(part => part.Triangles) != original.Sum(part => part.Triangles)
            || initial.Sum(part => part.Geometry.TextureCoordinates.Count) != original.Sum(part => part.Geometry.TextureCoordinates.Count)
            || initial.Any(part => part.BaseColor is not null))
            throw new InvalidOperationException("The geometry-only copy lost shapes/UVs or claimed a source texture.");
        var png = File.ReadAllBytes(Path.Combine(Assets, "Textures", "dark-wood-albedo.png"));
        var destination = ApplyMaterial(editable, material, null, png);
        if (destination != editable.Value || shapes[destination].All(part => part.BaseColor is null))
            throw new InvalidOperationException("The new texture did not reach the editable project model.");
        await Capture(Path.Combine(output, "pal-china-door-editable.png"));
        var saved = Path.Combine(output, "china-door-editable.slyn");
        WriteProject(saved, export: false);
        var reloaded = ProjectArchive.Load(saved).Entries[destination];
        if (GltfModels.Read(reloaded).All(part => part.BaseColor is null)
            || !originalHash.AsSpan().SequenceEqual(SHA256.HashData(File.ReadAllBytes(source.Value))))
            throw new InvalidOperationException("The assigned texture was not persisted or the original OBJ changed.");
    }

    private bool AuthoritativeSource(object caption, SafeHouseInstallations.Installation game) =>
        caption is string label && label.EndsWith($" · {GameLabel(game)}", StringComparison.Ordinal);

    private async Task AwaitCharacterLibrary()
    {
        if (activeInstallation is { } game && characterIndexes.TryGetValue(game.ManifestPath, out var index))
            await index;
        await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
    }
}
