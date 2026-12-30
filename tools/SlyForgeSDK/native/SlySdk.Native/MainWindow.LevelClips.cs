using System.IO;
using System.Windows;

namespace SlySdk.Native;
public partial class MainWindow
{
    private LevelMotions? levelMotions;
    private byte[]? selectedMotion;
    private Task pendingMotionIndex = Task.CompletedTask;
    private Task pendingLevelPreview = Task.CompletedTask;
    private CancellationTokenSource? motionIndexRequest, motionSampleRequest;

    private void CancelLevelClips()
    {
        motionIndexRequest?.Cancel();
        motionSampleRequest?.Cancel();
        levelMotions = null;
        selectedMotion = null;
        pendingMotionIndex = pendingLevelPreview = Task.CompletedTask;
    }

    private int PhysicalMotion => selectedMotion != null && levelMotions != null ? levelMotions.Embedded : SelectedRigClipOrdinal;
    private byte[] CurrentRigData(BrowserItem item) => item.Value == rigAnimationSource?.Value && item.CatalogTarget == rigAnimationSource?.CatalogTarget && levelMotions is { } level
        ? selectedMotion ?? level.Model : ReadPortableModel(item);

    private bool BeginLevelClips(BrowserItem item)
    {
        if (item.FromProject || item.Actor != null || !BrowsingOriginalCharacters || activeInstallation is not { } game ||
            !LevelMotions.Available || CharacterSource(item) is not { } actor || !WorkshopAsset(item)) return false;
        pendingMotionIndex = ReadLevelIndex();
        return true;

        async Task ReadLevelIndex()
        {
            using var request = new CancellationTokenSource();
            motionIndexRequest = request;
            var token = request.Token;
            var initial = rigPreview;
            bool IsCurrent() => !token.IsCancellationRequested && current == "assets" && activeInstallation == game &&
                AssetTiles.SelectedItem is BrowserItem currentItem && currentItem.Value == item.Value &&
                currentItem.CatalogTarget == item.CatalogTarget && !currentItem.FromProject;
            try
            {
                await Task.Delay(130, token);
                if (!IsCurrent()) return;
                UpdateCharacterVariantStatus(actor, T("Animaties lezen…", "Reading motions…"));
                var root = characterCacheRoot;
                var loaded = await Task.Run(() => LevelMotions.Open(game, actor, ReadPortableModel(item), initial,
                    item.Label, root, token), token);
                if (!IsCurrent()) return;
                if (loaded == null)
                {
                    UpdateCharacterVariantStatus(actor, initial is { Clips.Length: > 0 } ?
                        $"{initial.Clips.Length} clips" : T("Geen lichaamsanimaties", "No body motions"));
                    return;
                }
                // Thumbnail generation can replace the selected tile without changing the model.
                item = (BrowserItem)AssetTiles.SelectedItem;
                levelMotions = loaded;
                rigPreview = loaded.Rig;
                var oldOrdinal = SelectedRigClipOrdinal;
                if (oldOrdinal >= 0 && rigAnimationSource == item)
                {
                    updatingRigTimeline = true;
                    try
                    {
                        RigClipChoices.ItemsSource = BuildRigClipChoices(item);
                        SelectRigClipOrdinal(oldOrdinal);
                    }
                    finally { updatingRigTimeline = false; }
                }
                else SetRigTimelineSource(item);
                UpdateRigPanel();
                if (!loaded.Bound) RigFlag.IsChecked = true;
                UpdatePreviewEditButton();
                var status = loaded.Bound ? $"Rig · {loaded.Rig.Clips.Length} clips" :
                    T($"Alleen skelet · {loaded.Rig.Clips.Length} clips", $"Skeleton only · {loaded.Rig.Clips.Length} clips");
                UpdateCharacterVariantStatus(actor, status);
                CharacterVariantStatus.ToolTip = loaded.Bound ? $"{actor.World} · {status}" :
                    T("Geen exacte koppeling met het model. Alleen de botten bewegen.", "No exact mesh binding. Only the skeleton moves.");
            }
            catch (OperationCanceledException) when (token.IsCancellationRequested) { }
            catch (Exception issue) when (RigPreviewError(issue) || issue is System.ComponentModel.Win32Exception or UnauthorizedAccessException)
            {
                if (!IsCurrent()) return;
                var message = T("Levelclips niet beschikbaar", "Level motions unavailable");
                UpdateCharacterVariantStatus(actor, message);
                CharacterVariantStatus.ToolTip = issue.Message;
                Log($"{item.Label} · {message} · {issue.Message}", true);
            }
            finally { if (motionIndexRequest == request) motionIndexRequest = null; }
        }
    }
}
