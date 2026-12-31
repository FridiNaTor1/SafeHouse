using System.IO;
using System.Windows.Threading;

namespace SlySdk.Native;

public partial class MainWindow
{
    private async Task SmokeBentleyRoutes(string output)
    {
        ConfigureCharacterGridSmoke();
        characterCacheRoot = Path.Combine(output, "private-preview");
        string report = Path.Combine(output, "bentley-routes.txt");
        File.WriteAllText(report, "");
        void Check(bool ok, string detail)
        {
            File.AppendAllText(report, (ok ? "PASS " : "FAIL ") + detail + "\n");
            if (!ok) throw new InvalidDataException(detail);
        }
        Check(project is null, "Launch without a project");
        string? lastModel = null;
        foreach (var region in new[] { "Europe", "USA" })
        {
            bool en = region == "Europe";
            Run(en ? "language-en" : "language-nl");
            var game = installedGames.Single(row => row.Region == region);
            UseInstallation(game);
            Show("home");
            var builder = new ModelBuilderWindow(ModelBuilderDocument.Blank(en), en, ReadEditPng, false)
                { Owner = this, ReadLibrary = ReadModelBuilderLibrary, FontFamily = FontFamily, FontSize = FontSize };
            builder.Show();
            var dialog = new ModelBuilderWindow.ModelLibraryDialog(builder);
            if (!en) { dialog.Width = dialog.MinWidth; dialog.Height = dialog.MinHeight; }
            int triangles = 0;
            try
            {
                dialog.Show();
                dialog.Search.Text = "Bentley";
                var list = dialog.Models;
                var entries = list.Items.Cast<ModelBuilderWindow.LibraryItem>().ToArray();
                var pose = entries.Single(row => row.Name == "Bentley");
                Check(ReferenceEquals(list.SelectedItem, pose) && pose.Source.StartsWith(GameLabel(game), StringComparison.Ordinal)
                    && entries.Length == (en ? 2 : 1), region + " selected edition and full pose first");
                await dialog.Pending.WaitAsync(TimeSpan.FromSeconds(110));
                var preview = dialog.Selection;
                Check(preview is { Editable: null, Textured: > 0, Triangles: >= 1200 } && !dialog.AddParts.IsEnabled &&
                    preview.Model.Children.Count >= 60 && preview.Model.Bounds.SizeY > 1.4,
                    $"{region} full library actor · {preview?.Model.Children.Count} parts · {preview?.Triangles} triangles");
                triangles = preview!.Triangles;
                await Dispatcher.Yield(DispatcherPriority.Background);
                RigBounds(dialog, dialog.Search, list, dialog.View, dialog.AddParts);
                CaptureValueForm(dialog, output, $"bentley-library-{region}.png");
                if (en)
                {
                    var jacket = entries.Single(row => row.Name == "Bentley · Catalog rig");
                    list.SelectedItem = jacket;
                    await dialog.Pending;
                    Check(jacket.Source.Contains("Jacket only") && dialog.Selection is { } rig &&
                        rig.Model.Children.Count < preview!.Model.Children.Count, "PAL jacket explicitly isolated");
                    CaptureValueForm(dialog, output, "bentley-catalog.png");
                    list.SelectedItem = pose;
                    list.SelectedItem = jacket;
                    list.SelectedItem = pose;
                    await dialog.Pending;
                    Check(dialog.Selection?.Triangles == triangles, "Rapid switching leaves the full model selected");
                }
            }
            finally { dialog.Close(); builder.Close(); }

            Show("assets");
            BrowserQuery.Text = "Bentley";
            await Task.WhenAll(pendingGameGrid, pendingBrowserSelection).WaitAsync(TimeSpan.FromSeconds(110));
            await pendingMotionIndex.WaitAsync(TimeSpan.FromSeconds(110));
            await Dispatcher.Yield(DispatcherPriority.Background);
            var selected = (BrowserItem)AssetTiles.SelectedItem;
            var choice = CurrentRigChoice();
            Check(BrowsingPalMeshes && selected.Label == "Bentley" && selected.Value != lastModel &&
                choice?.Actor is { Identity: BentleyTrainer, ClassId: 0x36 } && choice.Edition == game &&
                ReadAsset(selected).Sum(part => part.Triangles) == triangles, region + " library and meshes use same full actor");
            lastModel = selected.Value;
            Check(ReadyToEditMotion(selected) && levelMotions!.Rig.Clips.Length > 10,
                $"{region} exact native binding · {levelMotions?.Rig.Clips.Length} clips · {CharacterVariantStatus.ToolTip}");
            await Capture(Path.Combine(output, $"bentley-mesh-{region}.png"));
            await DriveRigSource(() =>
            {
                if (en) ClickRigSource(PreviewEditModelButton);
                else Run("rig-workshop");
            }, async picker =>
            {
                await WaitRigSource(() => picker.OpenModel.IsEnabled && picker.Results.Items.Count > 0,
                    () => picker.Empty.Text + " · " + picker.Status.Text, 60);
                Check(picker.Results.SelectedItem is RigSourcePicker.Item { IsCharacter: true, Label: "Bentley" } &&
                    picker.Level.IsVisible, region + " editor preselects native Bentley");
                ClickRigSource(picker.OpenModel);
                var editor = await OpenSmokeRigEditor(picker, 110);
                Check(picker.Result?.Actor?.Identity == BentleyTrainer && picker.Result.Edition == game &&
                    editor.IsGameMotion && editor.Bones.Items.Count > 4 && editor.PosePanel.IsEnabled,
                    region + " actual workshop loaded an editable native clip");
                var animation = new RigWorkshopDocument(editor.Data).Animation;
                var clip = animation.Clips[editor.ActiveClip];
                var before = animation.Sample(clip, 0).Positions;
                Check(Enumerable.Range(1, 8).Any(step =>
                    before.Zip(animation.Sample(clip, clip.Duration * step / 9.0).Positions).Any(parts =>
                        parts.First.Zip(parts.Second).Any(pair => (pair.First - pair.Second).Length > .000001))),
                    $"{region} body vertices move · {clip.Name}");
                CaptureValueForm(editor, output, $"bentley-editor-{region}.png");
            });
            Show("home");
        }
        Check(project is null, "No project created");
        File.WriteAllText(Path.Combine(output, "bentley-routes-pass.txt"), File.ReadAllText(report));
    }
}
