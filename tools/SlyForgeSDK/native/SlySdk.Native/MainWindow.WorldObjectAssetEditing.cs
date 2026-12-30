using System.Globalization;
using System.IO;
using System.Text;
using System.Windows.Controls;

namespace SlySdk.Native;

public partial class MainWindow
{
    private sealed record WorldObjectModelEdit(
        NativeWorldSession Session, ProjectArchive Project, int Oid, int Instance, string Part, string Asset);
    private WorldObjectModelEdit? worldObjectModelEdit;
    private bool applyingWorldObjectModel;

    private void PollNativeWorldObjectModelEdit(NativeWorldSession session)
    {
        var request = session.Link("edit-object.txt");
        if (!File.Exists(request)) return;
        Try(() =>
        {
            try
            {
                if (nativeWorldSession != session) return;
                if (new FileInfo(request).Length > 4096) throw new InvalidDataException("Invalid world model selection.");
                var target = File.ReadAllLines(request);
                if (target.Length != 3 || !int.TryParse(target[0], NumberStyles.None, CultureInfo.InvariantCulture, out var oid)
                    || oid <= 0 || !int.TryParse(target[1], NumberStyles.Integer, CultureInfo.InvariantCulture, out var instance)
                    || !target[2].StartsWith($"Worlds/{session.World.Code}/", StringComparison.OrdinalIgnoreCase)
                    || !target[2].EndsWith("/Objects.bin", StringComparison.OrdinalIgnoreCase))
                    throw new InvalidDataException("Invalid world model selection.");
                ProjectArchive.ValidatePath(target[2]);
                var source = session.Link("edit-object.glb");
                if (new FileInfo(source).Length > SafeHouseWorldMeshes.MaxGlbBytes)
                    throw new InvalidDataException("The selected world model exceeds the static model size limit.");
                var bytes = File.ReadAllBytes(source);
                SafeHouseWorldMeshes.ValidateModel(bytes);
                EnsureAssetProject();
                var archive = project!;
                Show("assets");
                string asset;
                if (worldObjectModelEdit is { } existing && existing.Session == session && existing.Project == archive
                    && existing.Oid == oid && existing.Instance == instance && existing.Part.Equals(target[2], StringComparison.Ordinal)
                    && archive.Entries.ContainsKey(existing.Asset))
                {
                    asset = existing.Asset;
                    if (AssetSource.SelectedIndex != 0) AssetSource.SelectedIndex = 0;
                    BrowserQuery.Clear();
                    RefreshBrowser();
                    AssetTiles.SelectedItem = AssetTiles.Items.Cast<BrowserItem>().Single(item => item.Value == asset);
                }
                else
                {
                    var label = $"{session.World.Code}-{oid}";
                    asset = StoreModelEdit(new BrowserItem(label, source), bytes);
                }
                worldObjectModelEdit = new WorldObjectModelEdit(session, archive, oid, instance, target[2], asset);
                Log(T($"Modelkopie geopend · {session.World.Code} · OID {oid}. Gebruik het modelmenu om aangepaste geometrie terug te plaatsen.",
                    $"Opened model copy · {session.World.Code} · OID {oid}. Use the model menu to apply edited geometry to the level."));
            }
            finally
            {
                File.Delete(request);
            }
        });
    }

    private void AddWorldObjectModelMenu(ContextMenu menu, BrowserItem model)
    {
        if (worldObjectModelEdit is not { } edit || !model.FromProject || model.Value != edit.Asset
            || project != edit.Project || nativeWorldSession != edit.Session) return;
        AddMenuAction(menu, T("Gebruik geometrie in level", "Apply geometry to level"), () => ApplyWorldObjectModel(edit),
            !applyingWorldObjectModel);
    }

    private async void ApplyWorldObjectModel(WorldObjectModelEdit edit)
    {
        if (applyingWorldObjectModel || worldObjectModelEdit != edit || project != edit.Project
            || nativeWorldSession != edit.Session) return;
        applyingWorldObjectModel = true;
        try
        {
            byte[] data = edit.Project.Entries[edit.Asset];
            SafeHouseWorldMeshes.ValidateModel(data);
            var session = edit.Session;
            Show("worlds");
            ShowNativeWorldTab();
            if (nativeWorldSession != session) return;
            var request = session.Link("apply-object.txt");
            var staging = session.Link("apply-object-pending.txt");
            var reading = session.Link("apply-object-reading.txt");
            var reply = session.Link("applied-object.txt");
            await WaitForNativeWorld(session, () => !File.Exists(request) && !File.Exists(reading), TimeSpan.FromSeconds(15));
            File.Delete(reply);
            File.WriteAllBytes(session.Link("apply-object.glb"), data);
            File.WriteAllText(staging, FormattableString.Invariant($"{edit.Oid}\n{edit.Instance}\n{edit.Part}\n"),
                new UTF8Encoding(encoderShouldEmitUTF8Identifier: false));
            File.Move(staging, request);
            await WaitForNativeWorld(session, () => File.Exists(reply), TimeSpan.FromSeconds(40));
            var status = ReadNativeIndicator(reply) ?? "";
            if (status != "ok")
            {
                Log(status.StartsWith("error", StringComparison.Ordinal) ? status[5..].Trim() :
                    T("Het spel kon de aangepaste geometrie niet toepassen.", "The game could not apply the edited geometry."), true);
                return;
            }
            Log(T($"Geometrie toegepast · {session.World.Code} · OID {edit.Oid}. Sla het project op of exporteer de mod.",
                $"Applied geometry · {session.World.Code} · OID {edit.Oid}. Save the project or export the mod."));
        }
        catch (OperationCanceledException) { }
        catch (Exception issue) { Log(issue.Message, true); }
        finally { applyingWorldObjectModel = false; }
    }
}
