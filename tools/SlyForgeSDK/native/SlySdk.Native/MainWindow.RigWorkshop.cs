using System.IO;
using System.Windows;

namespace SlySdk.Native;

public partial class MainWindow
{
    // Workbenches own their model bytes and decide where to store the result.
    private (byte[] Data, int Clip)? EditRigAnimation(byte[] data, string label, int clip = -1, int node = -1)
    {
        PauseRigPlayback();
        return RigWorkshop.EditAnimation(this,data,label,settings.Language == "en",CreateSurfaceBrush,clip,node);
    }

    private bool WorkshopAsset(BrowserItem item) => item.Actor == null && !LinkedTile(item) &&
        (item.Value.EndsWith(".glb",StringComparison.OrdinalIgnoreCase) || IsGltf(item)) &&
        (item.FromProject ? project?.Entries.ContainsKey(item.Value) == true : File.Exists(item.Value));

    private long nativeMotionWorkshopTicket;
    private bool NativeCharacter(BrowserItem item) => !item.FromProject && BrowsingOriginalCharacters &&
        CharacterSource(item) != null;

    // A clicked source tile becomes a local preview tile after extraction. Wait for
    // both the replacement and its own index, then check the actor and edition again.
    private void OpenRigWorkshop()
    {
        PauseRigPlayback();
        var ticket = ++nativeMotionWorkshopTicket;
        if (current == "assets" && AssetTiles.SelectedItem is BrowserItem selected)
        {
            if (NativeCharacter(selected))
            {
                _ = OpenCharacterWorkshop(selected,ticket);
                return;
            }
            if (WorkshopAsset(selected))
            {
                ShowWorkshop(selected);
                return;
            }
        }
        ShowWorkshop(null);
    }

    private async Task OpenCharacterWorkshop(BrowserItem requested,long ticket)
    {
        var actor = CharacterSource(requested)!;
        var game = activeInstallation;
        bool StillSelected() => ticket == nativeMotionWorkshopTicket && IsVisible && current == "assets" &&
            activeInstallation == game && AssetTiles.SelectedItem is BrowserItem item && NativeCharacter(item) &&
            CharacterSource(item)?.Identity == actor.Identity && guestCancellation == null;
        try
        {
            if (requested.Actor != null || motionIndexRequest != null || motionSampleRequest != null)
                Log(T("De werkplaats opent zodra het personage en de animaties geladen zijn.",
                    "The workshop will open when the character and its animations have loaded."));
            if (requested.Actor != null) await pendingCharacterPreview;
            if (!StillSelected()) return;
            await pendingMotionIndex;
            if (!StillSelected()) return;
            await pendingLevelPreview;
            if (!StillSelected()) return;
            var model = (BrowserItem)AssetTiles.SelectedItem;
            if (!WorkshopAsset(model) || !ReadyToEditMotion(model))
            {
                Log(T("Geen gekoppelde spelanimatie beschikbaar voor deze levelpose. Kies een andere pose of outfit.",
                    "No game motion could be linked to this level pose. Choose a different pose or outfit."),true);
                return;
            }
            Try(() => ShowWorkshop(model));
        }
        catch (OperationCanceledException) { }
        catch (Exception issue) when (IsCharacterPreviewFailure(issue) || RigPreviewError(issue))
        {
            if (StillSelected()) Log(issue.Message,true);
        }
    }

    private bool ReadyToEditMotion(BrowserItem item) => levelMotions is { Bound:true } &&
        motionIndexRequest == null && motionSampleRequest == null &&
        item.Value == rigAnimationSource?.Value && item.CatalogTarget == rigAnimationSource?.CatalogTarget;

    private void ShowWorkshop(BrowserItem? source,RigEditSnapshot? edit = null)
    {
        if (source != null && NativeCharacter(source) && !ReadyToEditMotion(source))
            throw new InvalidDataException(T("Geen passende spelanimatie voor deze selectie.",
                "No matching game animation for this selection."));
        var data = source == null ? RigWorkshopSample.Build() : CurrentRigData(source);
        RigWorkshop.LevelSource? library = null;
        if (source != null && source.Value == rigAnimationSource?.Value && source.CatalogTarget == rigAnimationSource.CatalogTarget &&
            levelMotions is { } level)
            library = new(level.Rig.Clips,level.Embedded,selectedMotion == null ? -1 : SelectedRigClipOrdinal,level.Bound,level.Decode,
                new LevelMotions.WorkshopSource(level,installedGames.ToArray()) { DisplayName = source.Label });
        // Keep authored Model Builder sources synchronized with their original GLBs.
        var replace = source is { FromProject: true } && !CanEditModelBuilderAsset(source.Value);
        var workshop = new RigWorkshop(data,source?.Label ?? "Orbit",replace,settings.Language == "en",CreateSurfaceBrush,
            source == null ? -1 : PhysicalMotion,source == null ? -1 : (RigJoints.SelectedItem as GltfRig.Joint)?.Node ?? -1,
            levels:library,projectSave:true)
            { Owner = this, Icon = Icon };
        if (edit != null) workshop.StageNativeEdit(edit.Data,edit.Clip,edit.Node,edit.Time,edit.Path);
        if (workshop.ShowDialog() == true && library?.Mod == null)
        {
            StoreWorkshop(workshop,source);
            if (workshop.SaveWholeProject) Save(false);
        }
    }

    private string StoreWorkshop(RigWorkshop workshop,BrowserItem? source)
    {
        var target = workshop.ReplaceProjectModel && source != null ? source : new BrowserItem(workshop.ModelLabel,"");
        var path = StoreModelEdit(target,workshop.Data);
        if (current != "assets")
        {
            Show("assets");
            AssetSource.SelectedIndex = 0;
            BrowserQuery.Clear();
            RefreshBrowser();
            AssetTiles.SelectedItem = AssetTiles.Items.Cast<BrowserItem>().Single(item => item.Value == path);
        }
        if (rigPreview != null && rigAnimationSource != null)
        {
            SelectRigClipOrdinal(workshop.ActiveClip);
            RigJoints.SelectedItem = rigPreview.Joints.FirstOrDefault(bone => bone.Node == workshop.ActiveNode);
        }
        Log(T($"Model en animaties in project bijgewerkt · {path} · Bewaar het project met Ctrl+S.",
            $"Model and animations updated in project · {path} · Save the project with Ctrl+S."));
        return path;
    }
}
