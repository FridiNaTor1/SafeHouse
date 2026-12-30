using System.Windows;

namespace SlySdk.Native;

public partial class MainWindow
{
    // Keep an edit local to the same model byte array, so material or project changes cannot be overwritten.
    private sealed record RigEditSnapshot(byte[] Data, int Clip, int Node, GltfAnimation.ChannelPath Path, double Time, int Index);
    private readonly List<RigEditSnapshot> rigUndo = [], rigRedo = [];
    private byte[]? lastRigOutput;
    private const int RigHistoryBytes = 64 * 1024 * 1024;

    private void RecordRigHistory(RigEditSnapshot before, byte[] output)
    {
        if (before.Data != lastRigOutput) rigUndo.Clear();
        rigRedo.Clear();
        rigUndo.Add(before);
        lastRigOutput = output;
        LimitRigHistory();
        RefreshKeyHistory();
    }

    private void LimitRigHistory()
    {
        while (rigUndo.Count + rigRedo.Count > 24 ||
               rigUndo.Sum(s => s.Data.LongLength) + rigRedo.Sum(s => s.Data.LongLength) > RigHistoryBytes)
        {
            var stack = rigUndo.Count > rigRedo.Count ? rigUndo : rigRedo;
            stack.RemoveAt(0);
        }
    }

    private bool HasRigHistory => lastRigOutput is not null && rigAnimationSource is { FromProject: true } source
        && project?.Entries.GetValueOrDefault(source.Value) == lastRigOutput;

    private void RefreshKeyHistory()
    {
        RigUndoKey.IsEnabled = rigKeyTrack is not null && HasRigHistory && rigUndo.Count > 0;
        RigRedoKey.IsEnabled = rigKeyTrack is not null && HasRigHistory && rigRedo.Count > 0;
    }

    private void UndoRigKey(object sender, RoutedEventArgs e) => Try(() => RestoreRigState(rigUndo, rigRedo));
    private void RedoRigKey(object sender, RoutedEventArgs e) => Try(() => RestoreRigState(rigRedo, rigUndo));

    private void RestoreRigState(List<RigEditSnapshot> from, List<RigEditSnapshot> to)
    {
        if (!HasRigHistory || from.Count == 0 || rigAnimationSource is not { } source || rigKeyTrack is not { } track) return;
        PauseRigPlayback();
        var previous = new RigEditSnapshot(lastRigOutput!, SelectedRigClipOrdinal, track.Node, track.Path,
            RigScrub.Value, RigTranslationKeyChoices.SelectedIndex);
        var target = from[^1];
        ApplyRigSnapshot(source, target);
        lastRigOutput = target.Data;
        from.RemoveAt(from.Count - 1);
        to.Add(previous);
        LimitRigHistory();
        RefreshKeyHistory();
    }
}
