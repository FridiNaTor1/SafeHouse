using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;
using HelixToolkit.Wpf;

namespace SlySdk.Native;

public partial class MainWindow
{
    private static string? smokeVehicleCache;

    private async Task SmokeLinkedVehicleAssets(string output)
    {
        smokeVehicleCache = Path.Combine(output, "Cache");
        const string body = GuestVehicleLink.Body;
        var report = new List<string>();
        static void Check(bool success, string detail)
        {
            if (!success) throw new InvalidDataException(detail);
        }
        static void Blocked(Action action)
        {
            try { action(); }
            catch (InvalidOperationException) { return; }
            throw new InvalidDataException("A linked asset entered the portable editing path.");
        }
        async Task<BrowserItem> LoadedTile()
        {
            await pendingVehicleTile.WaitAsync(TimeSpan.FromMinutes(4));
            await Dispatcher.Yield(DispatcherPriority.ApplicationIdle);
            return AssetTiles.SelectedItem as BrowserItem ?? throw new InvalidDataException("Missing linked asset selection.");
        }

        Width = 1280;
        Height = 750;
        foreach (var game in installedGames.DistinctBy(x => x.Region))
        {
            UseInstallation(game);
            Run(game.Region == "USA" ? "language-en" : "language-nl");
            var list = SafeHouseVehicleLibrary.Read(game).Where(VehicleModelEdits.Supports)
                .OrderBy(v => v.Kind == "ship" && v.GroupIndex == 40 ? 0 : 1).ToArray();
            Check(list.Length == 8, "Missing game vehicles.");
            foreach (var vehicle in list)
            {
                var name = $"{vehicle.Kind}-{game.Region}-{vehicle.GroupIndex}-{vehicle.Oid}";
                var sample = MakeObjectSample(ObjectSamples.All.Single(x => x.Kind == vehicle.Kind), name, vehicle);
                var file = GuestWorkspace.CreateRecovered(sample, Path.Combine(output, name, name + ".slyn"));
                Open(file);
                var fallback = sample.Entries[body];
                var source = sample.Entries[ModelBuilderSourcePath(body)];
                var tile = PreviewExplorerAsset(body);
                Check(tile.Vehicle != null && tile.Thumbnail == null && SceneVisual.Content == null,
                    "Starter shown while resolving the local model.");
                tile = await LoadedTile();
                Check(AssetCount.Text == "1 model", "Incorrect model count.");
                Check(tile.Vehicle?.Parts != null && tile.Thumbnail != null && SceneVisual.Content?.Bounds.IsEmpty == false
                    && SceneEditModelButton.IsEnabled && !GalleryAdd.IsEnabled && !MaterialColorButton.IsEnabled
                    && !MaterialEditButton.IsEnabled && !MaterialReplaceButton.IsEnabled && rigPreview == null
                    && LinkedMaterialButton.IsVisible && LinkedMaterialButton.IsEnabled,
                    $"Incorrect asset controls or linked model for {name}. {tile.Vehicle?.Error}");
                var (_, doc) = await ResolveVehicleEdit(game, project!);
                var expected = GltfModels.Read(doc.BuildLocalPreview());
                var shown = ReadAsset(tile);
                var view = Viewport.Viewport;
                var projected = view.Point3DtoPoint2D(shown.SelectMany(part => part.Geometry.Positions)).ToArray();
                Check(projected.All(p => p.X >= 2 && p.Y >= 2 && p.X <= view.ActualWidth - 2 && p.Y <= view.ActualHeight - 2),
                    $"A linked model was clipped in Assets for {name}.");
                Check(shown.Count == expected.Count && shown.Zip(expected).All(pair =>
                    pair.First.Geometry.Positions.SequenceEqual(pair.Second.Geometry.Positions) &&
                    pair.First.Geometry.TriangleIndices.SequenceEqual(pair.Second.Geometry.TriangleIndices) &&
                    pair.First.Color == pair.Second.Color && pair.First.BaseColor?.Pixels.PixelWidth == pair.Second.BaseColor?.Pixels.PixelWidth),
                    $"Asset geometry or materials differ from the F5 model for {name}.");
                Blocked(() => ReadPortableModel(tile));
                Blocked(() => StoreModelEdit(tile, fallback));
                Blocked(() => ApplyMaterial(tile, 0, null, null));
                AddSelectedAsset();
                Check(current == "assets" && !modified, "Viewing a linked model modified the project.");
                if (vehicle.Kind == "ship" && vehicle.GroupIndex == 40)
                {
                    await Capture(Path.Combine(output, name + ".png"));
                    if (AssetTiles.ItemContainerGenerator.ContainerFromItem(tile) is not ListBoxItem row)
                        throw new InvalidDataException("No visible linked asset tile.");
                    OpenAssetTileContextMenu(row, null!);
                    var edit = row.ContextMenu.Items.OfType<MenuItem>().Single();
                    var first = tile;
                    await SmokeEditLinkedAsset(() => edit.RaiseEvent(new RoutedEventArgs(MenuItem.ClickEvent)), shown.Count);
                    tile = await LoadedTile();
                    Check(tile.Vehicle?.Parts?.Count == shown.Count + 1 && !ReferenceEquals(tile.Thumbnail, first.Thumbnail),
                        "The edited model or thumbnail was not refreshed.");
                    Blocked(() => ReadAsset(first));
                    var saved = ProjectDisk.Open(file)!.Archive;
                    Check(saved.Entries[body].SequenceEqual(fallback) && saved.Entries[ModelBuilderSourcePath(body)].SequenceEqual(source)
                        && saved.Entries[VehicleModelEdits.PathInProject].Length < 32768, "Linked edit changed the starter or stored game data.");
                    Open(file);
                    PreviewExplorerAsset(body);
                    tile = await LoadedTile();
                    Check(ReadAsset(tile).Count == shown.Count + 1, "The local edit was lost on reopen.");
                    MaterialSwatches.SelectedIndex = 3;
                    await SmokeEditLinkedAsset(() => LinkedMaterialButton.RaiseEvent(new RoutedEventArgs(Button.ClickEvent)),
                        shown.Count + 1, surface: 3);
                    Check(Status.Text == T("Model gesloten zonder wijzigingen.", "Model closed without changes."),
                        "Cancelled editor left a stale status.");
                    await Capture(Path.Combine(output, name + "-edited.png"));
                    activeInstallation = null;
                    RefreshLinkedVehicleAssets();
                    tile = await LoadedTile();
                    Check(tile.Vehicle?.Error != null && tile.Thumbnail == null && !SceneEditModelButton.IsEnabled
                        && CharacterSourcePreview.IsVisible && SceneVisual.Content == null, "Missing game showed the fallback.");
                    if (installedGames.FirstOrDefault(other => other.Region != game.Region) is { } wrong)
                    {
                        UseInstallation(wrong);
                        tile = await LoadedTile();
                        Check(tile.Vehicle?.Error != null && tile.Thumbnail == null && SceneVisual.Content == null,
                            "Wrong edition displayed stale geometry.");
                        await Capture(Path.Combine(output, name + "-wrong-game.png"));
                    }
                    UseInstallation(game);
                    BrowserQuery.Text = "not-a-match";
                    await pendingVehicleTile;
                    Check(AssetTiles.SelectedItem == null && SceneVisual.Content == null, "A hidden tile stole focus.");
                    BrowserQuery.Clear();
                    Check(SceneVisual.Content?.Bounds.IsEmpty == false, "A filtered linked tile did not recover.");
                    RefreshLinkedVehicleAssets();
                    var pending = pendingVehicleTile;
                    Show("scripts");
                    await pending;
                    Check(current == "scripts", "Stale vehicle preview changed workspaces.");
                }
                report.Add($"{name} · {shown.Count} parts · {shown.Sum(p => p.Triangles)} triangles");
                File.WriteAllLines(Path.Combine(output, "linked-assets.txt"), report);
            }
        }
        var plain = MakeObjectSample(ObjectSamples.All.Single(x => x.Kind == "ship"), "Plain-ship", null);
        Open(GuestWorkspace.CreateRecovered(plain, Path.Combine(output, "Plain-ship", "Plain-ship.slyn")));
        var ordinary = PreviewExplorerAsset(body);
        Check(ordinary.Vehicle == null && ordinary.Thumbnail != null && SceneEditModelButton.IsEnabled && GalleryAdd.IsEnabled
            && MaterialColorButton.IsEnabled && ReadPortableModel(ordinary).SequenceEqual(plain.Entries[body]),
            "Standalone ship editing regressed.");
        await Capture(Path.Combine(output, "standalone.png"));
        var png = new PngBitmapEncoder();
        png.Frames.Add(BitmapFrame.Create(BitmapSource.Create(1,1,96,96,PixelFormats.Bgra32,null,new byte[]{128,32,220,255},4)));
        using var buffer = new MemoryStream();
        png.Save(buffer);
        project!.Entries["assets/textures/sample.png"] = buffer.ToArray();
        Show("textures");
        AssetSource.SelectedIndex = 0;
        Check(AssetCount.Text == T("1 textuur", "1 texture"), "Incorrect texture count.");
        Run(settings.Language == "nl" ? "language-en" : "language-nl");
        Check(AssetCount.Text == T("1 textuur", "1 texture"), "Translated texture count is incorrect.");
        project.Entries["assets/textures/second.png"] = buffer.ToArray();
        RefreshBrowser();
        Check(AssetCount.Text == T("2 texturen", "2 textures"), "Incorrect plural texture count.");
        File.WriteAllText(Path.Combine(output, "linked-assets-ok.txt"), $"PASS · {report.Count} linked vehicles + standalone");
    }

    private async Task SmokeEditLinkedAsset(Action open, int count, int? surface = null, Action<ModelBuilderWindow>? apply = null)
    {
        var timer = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(100) };
        bool seen = false;
        Exception? error = null;
        timer.Tick += (_, _) =>
        {
            if (OwnedWindows.OfType<ModelBuilderWindow>().SingleOrDefault(w => w.IsVisible) is not { } editor) return;
            timer.Stop();
            try
            {
                if (editor.ExportGlb.IsVisible || !editor.ResetGamePart.IsVisible || editor.PartList.Items.Count != count)
                    throw new InvalidDataException("The tile opened the starter instead of the linked model editor.");
                if (surface is int expected)
                {
                    if (editor.PartList.SelectedIndex != expected) throw new InvalidDataException("Material opened a different part.");
                    if (apply == null)
                    {
                        editor.Close();
                        seen = true;
                        return;
                    }
                    apply(editor);
                }
                else editor.AddBox.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                editor.SaveModel.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                if (editor.IsVisible) throw new InvalidDataException(editor.BuilderStatus.Text);
                seen = true;
            }
            catch (Exception issue) { error = issue; editor.Close(); }
        };
        timer.Start();
        try
        {
            open();
            using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(60));
            while (editingLocalVehicle) await Task.Delay(50, timeout.Token);
        }
        finally { timer.Stop(); }
        if (error != null) throw error;
        if (!seen) throw new InvalidDataException("No linked model editor opened.");
    }
}
