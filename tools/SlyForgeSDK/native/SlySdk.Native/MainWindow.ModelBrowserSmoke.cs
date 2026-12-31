using System.Diagnostics;
using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Media.Media3D;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeMeshBrowserV2(string output)
    {
        ConfigureCharacterGridSmoke();
        characterCacheRoot = Path.Combine(output, "browser-cache");
        Run("language-en");
        var game = installedGames.Single(row => row.Region == "Europe");
        var report = Path.Combine(output, "mesh-browser.txt");
        File.WriteAllText(report, "");
        void Check(bool success, string detail)
        {
            File.AppendAllText(report, (success ? "PASS " : "FAIL ") + detail + "\n");
            if (!success) throw new InvalidDataException(detail);
        }
        BrowserItem[] Rows() => AssetTiles.Items.Cast<BrowserItem>().ToArray();
        async Task Ready()
        {
            await Task.WhenAll(pendingBrowserSelection, pendingGameGrid).WaitAsync(TimeSpan.FromSeconds(110));
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            UpdateLayout();
        }
        void CheckImages(string what)
        {
            var rows = Rows();
            var missing = rows.Where(row => row.Thumbnail is not BitmapSource { IsFrozen: true, PixelWidth: > 0, PixelHeight: > 0 }
                || row.Gallery?.Status != "").Select(row => $"{row.Label} · {row.Gallery?.Error}").ToArray();
            Check(rows.Length > 0 && missing.Length == 0,
                $"{what} · {rows.Length - missing.Length}/{rows.Length} frozen thumbnails · {string.Join(", ", missing)}");
            var visible = rows.Where(CharacterInView).ToArray();
            Check(visible.Length > 0 && visible.All(row =>
                    AssetTiles.ItemContainerGenerator.ContainerFromItem(row) is DependencyObject container &&
                    ShowsImage(container, row.Thumbnail!)), $"{what} · {visible.Length} visible tiles show the decoded images");
        }
        static bool ShowsImage(DependencyObject root, ImageSource source)
        {
            if (root is Image { IsVisible: true, ActualWidth: > 0, ActualHeight: > 0 } picture &&
                ReferenceEquals(picture.Source, source)) return true;
            for (int i = 0; i < VisualTreeHelper.GetChildrenCount(root); i++)
                if (ShowsImage(VisualTreeHelper.GetChild(root, i), source)) return true;
            return false;
        }
        UseInstallation(game);
        Show("home");
        int pulses = 0;
        var timer = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(100) };
        timer.Tick += (_, _) => ++pulses;
        timer.Start();
        var elapsed = Stopwatch.StartNew();
        try
        {
            Show("assets");
            var first = Rows();
            var returned = elapsed.ElapsedMilliseconds;
            bool decoding = !pendingGameGrid.IsCompleted;
            Check(BrowsingPalMeshes && activeInstallation == game, $"PAL mesh source · selected {AssetSource.SelectedIndex}");
            Check(indexedMeshDirectory != null && linkedPalMeshes.Length > 0,
                $"PAL OBJ source · {palMeshFiles.Count} indexed · {linkedPalMeshes.Length} linked · supply SLYFORGE_QA_MESHES for an isolated profile");
            Check(first.Length == GameTexturePageSize, $"first PAL page · {first.Length}/{GameTexturePageSize} entries");
            Check(first.Any(IsPalObj), $"first PAL page · {first.Count(IsPalObj)} local OBJ entries");
            Check(first.Any(IsPendingPose), $"first PAL page · {first.Count(IsPendingPose)} pending poses");
            Check(decoding, $"first PAL page returned before decoding · {returned} ms");
            await Ready();
        }
        finally { timer.Stop(); elapsed.Stop(); }
        Check(elapsed.Elapsed.TotalSeconds < 2 || pulses >= elapsed.Elapsed.TotalSeconds,
            $"dispatcher · {pulses} ticks in {elapsed.ElapsedMilliseconds} ms");
        CheckImages("first PAL mesh page");
        var bentley = Rows().Single(row => row.Label == "Bentley");
        var rig = Rows().Single(row => row.CatalogTarget == BentleyTrainer && row.Value != bentley.Value);
        Check(ReferenceEquals(AssetTiles.SelectedItem, bentley) && bentley.CatalogTarget == BentleyTrainer
            && bentley.Value.EndsWith(".glb", StringComparison.OrdinalIgnoreCase) && IsGltf(rig)
            && SceneVisual.Content?.Bounds.IsEmpty == false && GalleryAdd.IsEnabled,
            "Bentley uses the trainer GLB and the original catalog rig remains a separate choice");
        var parts = ReadAsset(bentley);
        var triangles = parts.Sum(part => part.Triangles);
        var maps = parts.Select(part => part.BaseColor?.Pixels).OfType<BitmapSource>().Distinct().Count();
        Check(parts.Count >= 60 && triangles >= 1200 && maps >= 6 && SceneVisual.Content!.Bounds.SizeY > 1.4
            && SceneVisual.Content is Model3DGroup model && model.Children.OfType<GeometryModel3D>().Count() == parts.Count,
            $"Bentley · {parts.Count} rendered parts, {triangles} triangles, {maps} albedos");
        await Capture(Path.Combine(output, "browser-bentley.png"));

        AssetTiles.SelectedItem = rig;
        await pendingBrowserSelection;
        Check(rigPreview is { Skins: > 0 } && ReadAsset(rig).Count < parts.Count && !NativeCharacter(rig),
            "catalog animation rig remains independent of the full actor");
        var door = Rows().First(IsPalObj);
        AssetTiles.SelectedItem = door;
        var old = pendingBrowserSelection;
        AssetTiles.SelectedItem = bentley;
        await Task.WhenAll(old, pendingBrowserSelection);
        Check(ReferenceEquals(AssetTiles.SelectedItem, bentley) && InspectorName.Text == "Bentley" &&
            CurrentRigChoice()?.Actor?.Identity == BentleyTrainer && SceneVisual.Content?.Bounds.SizeY > 1.4,
            "a stale OBJ selection cannot replace Bentley");
        int hits = gameTileCacheHits;
        PageGameTextures(1);
        await Ready();
        CheckImages("second PAL mesh page");
        await Capture(Path.Combine(output, "browser-objects.png"));
        PageGameTextures(-1);
        await Ready();
        Check(gameTileCacheHits - hits >= GameTexturePageSize / 2, $"return to first page · {gameTileCacheHits - hits} cache hits");

        BrowserQuery.Text = "c_door_square";
        await Ready();
        CheckImages("filtered OBJ search");
        Check(AssetTiles.SelectedItem is BrowserItem currentDoor && IsPalObj(currentDoor) && GalleryAdd.IsEnabled
            && SceneVisual.Content?.Bounds.IsEmpty == false && BrowserQuery.Text == "c_door_square",
            "filtered door opens in the viewport");
        BrowserQuery.Clear();
        var oldPage = pendingGameGrid;
        var oldModel = pendingBrowserSelection;
        Show("textures");
        Check(BrowsingGameTextures && Rows().Length == GameTexturePageSize && !pendingGameGrid.IsCompleted, "texture page is asynchronous");
        await Task.WhenAll(oldPage, oldModel).WaitAsync(TimeSpan.FromSeconds(15));
        await Ready();
        CheckImages("first PAL texture page");
        Check(IsGameTexture(textureAsset) && texture != null && InspectorName.Text.EndsWith(".png", StringComparison.OrdinalIgnoreCase),
            "old model work cannot replace the texture inspector");
        await Capture(Path.Combine(output, "browser-textures.png"));
        var firstTexture = Rows()[0].Value;
        PageGameTextures(1);
        var oldTexture = pendingBrowserSelection;
        BrowserQuery.Text = "128x128_000daebd420aebeb.png";
        await oldTexture;
        await Ready();
        Check(Rows().Length == 1 && textureAsset?.Value == Path.Combine(game.DataDirectory, "Textures", BrowserQuery.Text)
            && texture is { PixelWidth: 128, PixelHeight: 128 }, "last PNG search wins");
        var selectedPng = textureAsset!.Value;
        BrowserQuery.Clear();
        await Ready();
        Check(gameTexturePage == 0 && Rows().Length == GameTexturePageSize && Rows()[0].Value == firstTexture,
            "clearing a search restores the first page in the same order");
        Check(Rows().Any(row => row.Value == selectedPng) && textureAsset?.Value == selectedPng &&
            AssetTiles.SelectedItem is BrowserItem selectedTile && selectedTile.Value == selectedPng,
            "the matching selection and preview survive clearing a search on the first page");
        BrowserQuery.Text = Path.GetFileName(gameTextureFiles[GameTexturePageSize + 1]);
        await Ready();
        Check(Rows().Length == 1 && textureAsset?.Value == gameTextureFiles[GameTexturePageSize + 1],
            "a result from the next page opens its own texture");
        BrowserQuery.Clear();
        await Ready();
        Check(gameTexturePage == 0 && textureAsset?.Value == firstTexture &&
            AssetTiles.SelectedItem is BrowserItem restoredTile && restoredTile.Value == firstTexture,
            "a selection outside the restored page falls back to the first visible texture");
        Check(gameTileCache.Count <= GameTileLimit, $"thumbnail cache bounded · {gameTileCache.Count}/{GameTileLimit}");
        Run("language-nl");
        Show("assets");
        var pendingPose = pendingGameGrid;
        BrowserQuery.Text = "no-matches-49b710";
        await pendingPose.WaitAsync(TimeSpan.FromSeconds(15));
        Check(Rows().Length == 0 && AssetEmpty.IsVisible && SceneVisual.Content == null && !GalleryAdd.IsEnabled,
            "empty filter cancels the real level pose without leaving stale geometry");
        BrowserQuery.Text = "Bentley";
        await Ready();
        CheckImages("Dutch Bentley search");
        Check(InspectorName.Text == "Bentley" && AssetTiles.SelectedItem is BrowserItem selectedPose && selectedPose.Value == bentley.Value,
            "Dutch page reuses the same extracted model");
        await Capture(Path.Combine(output, "browser-bentley-nl.png"));
        Show("home");
        Check(gameGridRequest == null && gameSelectionRequest == null, "workspace exit stops all page requests");
        await SmokePersonalObj(output, Check);
        File.WriteAllText(Path.Combine(output, "mesh-browser-pass.txt"), File.ReadAllText(report));
    }

    private async Task SmokePersonalObj(string output, Action<bool, string> check)
    {
        const string privateMarker = "private-obj-folder-b1788";
        const string secret = "unrelated-document-cf5f";
        var folder = Directory.CreateDirectory(Path.Combine(output, privateMarker)).FullName;
        var subfolder = Directory.CreateDirectory(Path.Combine(folder, "parts")).FullName;
        var file = Path.Combine(folder, "Triangle.obj");
        const string obj = "# " + privateMarker + "\nv 0 0 0\nv 100 0 0\nv 0 0 100\nf 1 2 3\n";
        File.WriteAllText(file, obj);
        File.WriteAllText(Path.Combine(subfolder, "Unused.obj"), obj);
        File.WriteAllText(Path.Combine(folder, "Notes.txt"), secret);
        var game = activeInstallation;
        try
        {
            activeInstallation = null;
            StartProject("OBJ import", "SlyForge", false, includeSourceExamples: false);
            Show("assets");
            UsePersonalObjFolder(folder);
            await Task.WhenAll(pendingBrowserSelection, pendingGameGrid).WaitAsync(TimeSpan.FromSeconds(15));
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            RigBounds(this, PalMeshSourcePicker, AssetSource);
            check(BrowsingPersonalObj && AssetTiles.Items.Count == 2 && GalleryAdd.IsEnabled &&
                AssetTiles.SelectedItem is BrowserItem { Label: "Triangle" } &&
                AssetTiles.Items.Cast<BrowserItem>().All(item => IsPalObj(item) && item.Thumbnail != null) &&
                SceneVisual.Content?.Bounds.IsEmpty == false, "Local OBJ root and subfolder without game data");
            await Capture(Path.Combine(output, "browser-local-obj-nl.png"));
            check(ReadModelBuilderLibrary().Any(row => row.Name == "Triangle") &&
                (await RigItems(RigSourcePicker.Group.Objects, null)).Any(row => row.Label == "Triangle"),
                "Local OBJ is available in both model and animation libraries");
            AddSelectedAsset();
            var package = Path.Combine(output, "triangle.sly3mod");
            WriteProject(package, export: true);
            var archive = ProjectArchive.Load(package);
            var model = archive.Entries.Single(entry => entry.Key.EndsWith(".glb", StringComparison.OrdinalIgnoreCase));
            bool PrivateDataAbsent(string content) => !content.Contains(privateMarker) && !content.Contains(secret)
                && !content.Contains("Unused.obj") && !content.Contains("Notes.txt");
            check(GltfModels.Read(model.Value).Sum(part => part.Triangles) == 1 &&
                PrivateDataAbsent(archive.Manifest.ToJsonString()) && archive.Entries.All(entry =>
                    PrivateDataAbsent(entry.Key + "\n" + System.Text.Encoding.UTF8.GetString(entry.Value))),
                "Package contains only the chosen geometry, without folder, comments or neighbouring documents");
            ForgetPersonalObjFolder();
            check(settings.PersonalObjDirectory == null && File.ReadAllText(file) == obj,
                "Disconnect keeps the original OBJ intact");
        }
        finally { activeInstallation = game; }
    }
}
