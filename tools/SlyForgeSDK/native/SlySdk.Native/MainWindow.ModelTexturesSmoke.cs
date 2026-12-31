using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeModelTextures(string output)
    {
        static void Check(bool success, string why)
        {
            if (!success) throw new InvalidDataException(why);
        }
        static void Click(Button b)
        {
            Check(b.IsEnabled, "Disabled " + b.Name);
            b.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
        }

        smokeVehicleCache = Path.Combine(output, "Cache");
        var report = new List<string>();
        Check(installedGames.Any(), "Provide --smoke-game-profile with Sly 3 data for a model texture test.");
        Width = 1280;
        Height = 750;
        foreach (var game in installedGames.DistinctBy(g => g.Region))
        {
            UseInstallation(game);
            Run(game.Region == "USA" ? "language-en" : "language-nl");
            var vehicle = SafeHouseVehicleLibrary.Read(game).Single(v => v.World == "p_at_sea" && v.Kind == "ship" && v.GroupIndex == 40);
            var name = "texture-" + game.Region.ToLowerInvariant();
            var sample = MakeObjectSample(ObjectSamples.All.Single(x => x.Kind == "ship"), name, vehicle);
            var file = GuestWorkspace.CreateRecovered(sample, Path.Combine(output, name, name + ".slyn"));
            Open(file);
            Show("assets");
            await pendingVehicleTile;
            var (original, _) = await ResolveVehicleEdit(game,project!);
            var wanted = original.Parts.Where(p => p.Png != null).Select(p => GuestWorkspace.Hash(p.Png!)).Distinct().Count();
            Show("textures");
            await pendingTextureInventory;
            Check(AssetSource.SelectedIndex == ModelSource && wanted > 0 && wanted == AssetTiles.Items.Count &&
                textureAsset?.Usage != null && !TextureMapButton.IsVisible && !modified, $"Linked texture mismatch ({wanted}, {AssetTiles.Items.Count})");
            Check(AssetTiles.Items.Cast<BrowserItem>().Sum(x => x.Usage!.Users.Length) == original.Parts.Count(p => p.Png != null),
                "A part is missing or counted twice.");
            var shared = AssetTiles.Items.Cast<BrowserItem>().MaxBy(i => i.Usage!.Users.Length)!;
            AssetTiles.SelectedItem = shared;
            var users = shared.Usage!.Users;
            TextureUsers.SelectedIndex = users.Length - 1;
            var index = users[^1].Index;
            BrowserQuery.Text = users[^1].Label;
            Check(AssetTiles.Items.Cast<BrowserItem>().Contains(shared), "Search by shared part name failed.");
            BrowserQuery.Clear();
            AssetTiles.SelectedItem = shared;
            TextureUsers.SelectedIndex = users.Length - 1;
            await Capture(Path.Combine(output, name + "-model.png"));
            Check(TexturePartButton.IsVisible && TextureUsers.IsVisible && TexturePartButton.ActualWidth + TexturePartButton.Margin.Right >= TexturePartButton.DesiredSize.Width - 1 &&
                TextureSources.ActualWidth + TextureSources.Margin.Left + TextureSources.Margin.Right >= TextureSources.DesiredSize.Width - 1 &&
                TextureZoom.Value > 1, "Texture controls clipped or preview too small.");
            await SmokeEditLinkedAsset(() => Click(TexturePartButton), original.Parts.Length, index);
            Run("texture-mod");
            await pendingTextureInventory;
            Check(AssetTiles.Items.Count == 0 && AssetEmpty.IsVisible, "Stock pixels appeared in the mod library.");
            var paint = BitmapSource.Create(2,2,96,96,PixelFormats.Bgra32,null,
                new byte[]{212,118,22,255,255,234,61,255,255,234,61,255,212,118,22,255},8);
            var encoder = new PngBitmapEncoder();
            encoder.Frames.Add(BitmapFrame.Create(paint));
            var source = Path.Combine(output, "My sails.png");
            using (var stream = File.Create(source)) encoder.Save(stream);
            AddModTexture(source);
            var path = textureAsset!.Value;
            var png = File.ReadAllBytes(source);
            Check(textureAsset.FromProject && textureAsset.Usage == null && TextureEditButton.IsVisible &&
                !TexturePartButton.IsVisible && texture?.PixelWidth == 2, "The imported file did not become editable.");
            await Capture(Path.Combine(output, name + "-mod.png"));
            await SmokeEditLinkedAsset(() => Click(AssignModButton), original.Parts.Length, 0, tools =>
            {
                tools.ShowSurface(index);
                Check(tools.TextureLibrary.Items.Count == 1 && tools.PartList.SelectedIndex == index, "Wrong builder palette.");
                Click(tools.UseTexture);
                Check(tools.CaptureRecoveryModel()!.Parts[index].Png!.SequenceEqual(png), "Mod assignment failed.");
                Click(tools.RestoreTexture);
                Check(tools.CaptureRecoveryModel()!.Parts[index].Png!.SequenceEqual(original.Parts[index].Png!), "Texture reset failed.");
                Click(tools.UndoEdit);
                var changed = tools.CaptureRecoveryModel()!;
                Check(changed.Parts[index].Png!.SequenceEqual(png), "Reset was not undoable.");
            });
            await pendingTextureInventory;
            var delta = project!.Entries[VehicleModelEdits.PathInProject];
            Check(!modified && VehicleModelEdits.Textures(delta).Single().Index == index, "Wrong texture in saved edits.");
            Open(file);
            Check(project!.Entries[path].SequenceEqual(png), "Project PNG missing on reopen.");
            var body = project.Entries[GuestVehicleLink.Body];
            var link = GuestVehicleLink.Read(GuestVehicleLink.ForPackage(project,body),[game.Region],"water")!;
            Check(VehicleModelEdits.Apply(original,link.Edits).Parts[index].Png!.SequenceEqual(png), "Package lost assigned texture.");
            Run("texture-model");
            await pendingTextureInventory;
            var custom = AssetTiles.Items.Cast<BrowserItem>().Single(i => i.Usage!.Users.Any(u => u.Index == index));
            Check(custom.Source.StartsWith("Mod") && custom.Usage!.Pixels.PixelWidth == 2, "Reopened model did not show custom PNG.");
            Run("texture-mod");
            await pendingTextureInventory;
            Check(AssetTiles.Items.Count == 1 && textureAsset?.Value == path, "Assignment duplicated a project PNG.");
            Run("texture-model");
            var pending = pendingTextureInventory;
            Run("texture-game");
            await pending;
            await pendingBrowserSelection;
            Check(BrowsingGameTextures && IsGameTexture(textureAsset) && assetMatchTotal > 0, "Stale request replaced the game library.");
            report.Add($"{game.Region} · {wanted} unique images · {original.Parts.Length} parts · {assetMatchTotal} game PNGs · project / assignment / undo / reopen / package / cancellation PASS");
            File.WriteAllLines(Path.Combine(output, "textures.txt"), report);
        }

        StartProject("Model inventory", "SlyForge", false, includeSourceExamples:false);
        var sourcePng = File.ReadAllBytes(Path.Combine(output,"My sails.png"));
        var model = MakeObjectSample(ObjectSamples.All.Single(x => x.Kind == "ship"),"portable-ship",null);
        var draft = ModelBuilderDocument.Read(model.Entries[ModelBuilderSourcePath(ObjectSamples.Model(model))]);
        draft.Parts[0] = draft.Parts[0] with { Png = sourcePng };
        var pathGlb = CommitBuilderModel(draft,draft.BuildGlb(),null);
        Run("texture-model");
        await pendingTextureInventory;
        Check(textureAsset?.Usage?.Model == pathGlb && textureAsset.Usage.Users[0].Index == 0 && texture?.PixelWidth == 2,
            "Embedded GLB texture missing.");
        Run("texture-mod");
        await pendingTextureInventory;
        Check(AssetTiles.Items.Count == 1 && textureAsset?.Usage?.Model == pathGlb &&
            textureAsset.Usage.Users[0].Index == 0 && AssignModButton.IsVisible &&
            ModPngLibrary().First().Png.SequenceEqual(sourcePng), "Builder image missing from reusable mod textures.");
        AddModTexture(Path.Combine(output, "My sails.png"));
        await pendingTextureInventory;
        Check(AssetTiles.Items.Count == 1 && textureAsset?.FromProject == true, "Duplicated a builder texture.");
        report.Add("Portable model · GLB image, material index, reuse and deduplication PASS");
        File.WriteAllLines(Path.Combine(output, "textures.txt"), report);
        modified = false;
    }
}
