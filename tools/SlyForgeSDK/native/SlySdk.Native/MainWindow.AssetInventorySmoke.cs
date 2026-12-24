using System.IO;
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
            else if (originalModelCount != 0 || !AssetEmpty.IsVisible || !AssetEmpty.Text.Contains("Sly 3 USA", StringComparison.Ordinal))
                throw new InvalidOperationException("PAL mesh exports leaked into the USA inventory.");
            await Capture(Path.Combine(output, $"game-meshes-{region}.png"));

            Run("characters");
            await AwaitCharacterLibrary();
            if (!BrowsingOriginalCharacters || BrowserQuery.Text.Length != 0 || !AuthoritativeSource(CharacterAssetChoice.Content, game))
                throw new InvalidOperationException("The Characters action did not open the correct original source.");
            var characterCount = assetMatchTotal;
            var previewCount = characterPreviewCount;
            if (characterCount != 41 || (isPal && previewCount < 4))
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
                var actor = AssetTiles.Items.Cast<BrowserItem>().Single(item => item.Actor is { Group: "ecto_swarmer", Oid: 56250 });
                AssetTiles.SelectedItem = actor;
                AssetTiles.ScrollIntoView(actor);
                if (SceneVisual.Content is not null || !InspectorDetails.Text.Contains("OID 56250", StringComparison.Ordinal)
                    || GalleryAdd.IsEnabled || SceneWorkspace.IsVisible || !CharacterSourcePreview.IsVisible)
                    throw new InvalidOperationException("A USA source record masqueraded as an editable renderable model.");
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
        File.WriteAllLines(Path.Combine(output, "asset-inventory-pass.txt"), counts);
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
