using System.IO;
using System.Windows;
using System.Windows.Threading;

namespace SlySdk.Native;
public partial class MainWindow
{
    private async Task SmokeLevelClips(string output)
    {
        Width = 1280; Height = 750;
        string log = Path.Combine(output, "level-clips.txt");
        void Check(bool ok, string text)
        {
            File.AppendAllText(log, (ok ? "PASS " : "FAIL ") + text + "\n");
            if (!ok) throw new InvalidOperationException(text);
        }
        foreach (var region in new[] { "Europe", "USA" })
        {
            Run(region == "Europe" ? "language-en" : "language-nl");
            var game = installedGames.Single(x => x.Region == region);
            UseInstallation(game); Show("home"); Show("assets");
            Run("characters"); await AwaitCharacterLibrary();
            async Task<BrowserItem> SelectGroup(int id)
            {
                AssetTiles.SelectedItem = AssetTiles.Items.Cast<BrowserItem>().Single(row => CharacterSource(row)?.ClassId == id);
                await pendingCharacterPreview;
                for (var attempts = 0; attempts < 6; attempts++)
                {
                    var pending = pendingMotionIndex;
                    await pending;
                    await Dispatcher.InvokeAsync(UpdateLayout, DispatcherPriority.Background);
                    if (pending == pendingMotionIndex) break;
                }
                File.AppendAllText(log, $"{CharacterVariantStatus.Text} · {CharacterVariantStatus.ToolTip}\n");
                await Dispatcher.InvokeAsync(UpdateLayout, DispatcherPriority.Background);
                return (BrowserItem)AssetTiles.SelectedItem;
            }
            foreach (int kind in new[] { 0x35, 0x36, 0x34 })
            {
                var item = await SelectGroup(kind);
                var actual = rigPreview?.Clips.Length ?? 0;
                Check(actual > 10 && rigAnimationSource?.Value == item.Value && RigClipChoices.Items.Count == actual + 1,
                    $"{region} {item.Label} {actual} clips plus bind pose · {CharacterVariantStatus.Text}");
                Check(FocusEditorButton.IsVisible && FocusEditorButton.IsEnabled && PreviewEditModelButton.IsVisible, "Visible actions");
                ToggleEditorFocus(); UpdateLayout();
                Check(RigLibrary.IsVisible && rigMotions.Count(m => m.Ordinal >= 0) == actual, "All motions in searchable list");
                Check(levelMotions?.Bound == true, "Exact skin binding");
                if (kind == 0x35 && CharacterSource(item) is { } actor)
                {
                    var cache = Path.Combine(output, "probe", region);
                    var dir = Path.Combine(cache, "Character Previews", "Motions");
                    var model = ReadPortableModel(item);
                    var original = GltfRig.Read(new MemoryStream(model, false));
                    Task<LevelMotions?> Load() => LevelMotions.Open(game, actor, model, original,
                        item.Label, cache, CancellationToken.None);
                    var cold = await Load();
                    var files = Directory.GetFiles(dir, "*.bin").Order().ToArray();
                    var stamps = files.Select(File.GetLastWriteTimeUtc).ToArray();
                    Check(cold?.Bound == true && files.Length >= 1, "Cold cache contains verified motion data");
                    var warm = await Load();
                    Check(warm?.Model.SequenceEqual(cold!.Model) == true && stamps.SequenceEqual(files.Select(File.GetLastWriteTimeUtc)),
                        "Warm cache reused without rewrites");
                    foreach (var file in files) File.WriteAllBytes(file, new byte[55]);
                    var recovered = await Load();
                    Check(recovered?.Model.SequenceEqual(cold!.Model) == true && files.All(file => new FileInfo(file).Length > 55),
                        "Damaged private preview cache regenerated");
                }
                var matching = installedGames.Single(x => x.Region == (region == "Europe" ? "USA" : "Europe"));
                var selection = CharacterSource(item) ?? throw new InvalidOperationException("Missing actor selection.");
                await levelMotions!.SmokeMotionEditor(selection, matching, CreateSurfaceBrush, region == "Europe", Check);
                var ordinal = levelMotions!.Embedded + 2;
                SelectRigClipOrdinal(ordinal);
                await pendingLevelPreview;
                var clip = rigAnimationClip;
                Check(clip != null && clip.Duration > 0 && clip.Channels.Length > 0, $"Clip {ordinal} · {clip?.Name} · {rigAnimationError}");
                TryRigSample(clip!.Duration * .45);
                Check(rigAnimationPose != null && PhysicalMotion == levelMotions.Embedded, "Scrub the selected level clip");
                Check(GltfModels.ReadAnimation(CurrentRigData(item)).Clips[PhysicalMotion].Name == clip.Name, "Editor receives correct clip");
                SelectRigClipOrdinal(-1);
                Check(rigAnimationClip == null && selectedMotion == null, "Return to bind pose");
                ToggleEditorFocus();
            }
        }
    }
}
