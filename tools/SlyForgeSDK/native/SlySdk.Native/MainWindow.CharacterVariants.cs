using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using Actor = SlySdk.Native.SafeHouseCharacterIndex.Actor;

namespace SlySdk.Native;

public partial class MainWindow
{
    private sealed record CharacterLevel(Actor Source, string Label);
    private sealed record CharacterLook(int? OutfitId, bool Catalog, string Label);

    private readonly Dictionary<string, Actor> characterSources = new(StringComparer.OrdinalIgnoreCase);
    private readonly Dictionary<string, BrowserItem> characterCatalog = new(StringComparer.OrdinalIgnoreCase);
    private bool syncingCharacterVariants;
    private bool? surfaceBeforeCharacters;
    private bool showCharacterMaterials;

    private Actor? CharacterSource(BrowserItem item)
    {
        // A catalog rig can share a target with its complete level pose. Only
        // the validated pose carries the actor and edition in the mesh gallery.
        if (item.Gallery is { } tile)
            return tile.Pose is { } pose && activeInstallation == pose.Game && item.CatalogTarget == pose.Actor.Identity
                ? pose.Actor : null;
        return item.Actor ?? (item.CatalogTarget is { } key ? characterSources.GetValueOrDefault(key) : null);
    }

    // Bentley's separate rig is useful for animation, but the actor's level pose also
    // contains his wheelchair. Keep both choices available in the same family tile.
    private bool PreferCharacterCatalog(Actor actor) =>
        actor.ClassId != 0x36 && characterCatalog.ContainsKey(actor.SourceIdentity);

    private BrowserItem CharacterTile(SafeHouseInstallations.Installation game, Actor actor, bool useCatalog)
    {
        characterSources[actor.Identity] = actor;
        if (useCatalog && characterCatalog.TryGetValue(actor.Identity, out var model))
            return model with { Thumbnail = CharacterThumbnail(model.Value) };
        var state = File.Exists(SafeHouseInstallations.BundledRuntimePath)
            ? T("In wachtrij", "Queued") : T("Bronrecord", "Source record");
        return ReadCachedCharacter(game, actor) ?? new BrowserItem(CharacterName(actor), actor.Identity,
            Source: $"{GameLabel(game)} · {state}", Actor: actor);
    }

    private string CharacterLookLabel(int id) => id switch
    {
        1881 => T("Vermomming Venetië", "Venice disguise"),
        1882 => T("Vermomming China", "China disguise"),
        1883 => T("Piraat", "Pirate disguise"),
        1884 => T("Standaard", "Default"),
        1885 => T("Silhouet", "Silhouette"),
        _ => T("Outfit", "Outfit")
    } + $" · {id}";

    private void EnterCharacterBrowser()
    {
        CharacterVariantsPanel.Visibility = Visibility.Collapsed;
        if (surfaceBeforeCharacters is not null) return;
        surfaceBeforeCharacters = SurfaceTools.Visibility == Visibility.Visible;
        SetSurfaceTools(showCharacterMaterials);
        Closed += CharacterGridClosed;
        AssetSource.SelectionChanged += CheckCharacterBrowser;
        AssetTiles.IsVisibleChanged += CheckCharacterWorkspace;
        AssetTiles.SelectionChanged += ShowCharacterVariants;
    }

    private void CheckCharacterWorkspace(object sender, DependencyPropertyChangedEventArgs e)
    {
        if (!AssetTiles.IsVisible && !BrowsingOriginalCharacters) LeaveCharacterBrowser();
    }

    private void CheckCharacterBrowser(object sender, SelectionChangedEventArgs e)
    {
        if (!BrowsingOriginalCharacters) LeaveCharacterBrowser();
    }

    private void LeaveCharacterBrowser()
    {
        if (surfaceBeforeCharacters is not bool restore) return;
        StopCharacterGrid();
        Closed -= CharacterGridClosed;
        AssetSource.SelectionChanged -= CheckCharacterBrowser;
        AssetTiles.IsVisibleChanged -= CheckCharacterWorkspace;
        AssetTiles.SelectionChanged -= ShowCharacterVariants;
        CharacterVariantsPanel.Visibility = Visibility.Collapsed;
        showCharacterMaterials = surfaceToolsBeforeAnimation ?? (SurfaceTools.Visibility == Visibility.Visible);
        surfaceBeforeCharacters = null;
        SetSurfaceTools(restore);
    }

    private void ShowCharacterVariants(object sender, SelectionChangedEventArgs e)
    {
        if (updatingCharacterTile) return;
        if (AssetTiles.SelectedItem is not BrowserItem { Actor: not null }) characterPreviewCancellation?.Cancel();
        if (!BrowsingOriginalCharacters || activeInstallation is not { } game
            || AssetTiles.SelectedItem is not BrowserItem item
            || CharacterSource(item) is not { } source)
        {
            CharacterVariantsPanel.Visibility = Visibility.Collapsed;
            return;
        }
        syncingCharacterVariants = true;
        try
        {
            var levels = characterSources.Values
                .Where(actor => actor.OutfitId is null && actor.ClassId == source.ClassId && actor.Group == source.Group)
                .OrderBy(actor => actor.World, StringComparer.OrdinalIgnoreCase)
                .ThenBy(actor => actor.GroupIndex).ThenBy(actor => actor.Oid)
                .Select(actor => new CharacterLevel(actor, $"{actor.World} · {actor.Group} #{actor.GroupIndex}"
                    + (characterCatalog.ContainsKey(actor.Identity) ? T(" · Catalogus", " · Catalog") : "")))
                .ToArray();
            CharacterVariantLevel.ItemsSource = levels;
            CharacterVariantLevel.SelectedItem = levels.FirstOrDefault(row => row.Source.Identity == source.SourceIdentity);
            var levelLabel = T("Level en groep", "Level and group");
            AutomationProperties.SetName(CharacterVariantLevel, levelLabel);
            CharacterVariantLevel.ToolTip = $"{levelLabel} · {source.World} · {source.Group} #{source.GroupIndex} · OID {source.Oid}";

            var hasCatalog = characterCatalog.TryGetValue(source.SourceIdentity, out var catalog);
            var selectedCatalog = hasCatalog && item.Value == catalog!.Value;
            var looks = new List<CharacterLook>();
            looks.Add(new(null, false, T("Levelpose", "Level pose")));
            if (hasCatalog) looks.Add(new(null, true, source.Identity == BentleyTrainer
                ? T("Catalogusrig · jas", "Catalog rig · jacket") : T("Catalogusmodel", "Catalog model")));
            foreach (var id in source.Outfits)
                if (id != 1884 || source.ClassId == 0x34) looks.Add(new(id, false, CharacterLookLabel(id)));

            CharacterVariantOutfit.ItemsSource = looks;
            CharacterVariantOutfit.SelectedItem = looks.FirstOrDefault(look =>
                look.OutfitId == source.OutfitId && look.Catalog == selectedCatalog);
            CharacterVariantOutfit.Visibility = looks.Count > 1 ? Visibility.Visible : Visibility.Collapsed;
            var lookLabel = T("Model of outfit", "Model or outfit");
            AutomationProperties.SetName(CharacterVariantOutfit, lookLabel);
            CharacterVariantOutfit.ToolTip = T("Kies een outfit of model dat in dit level beschikbaar is.",
                "Choose a model or outfit available for this level.");
            var status = item.Actor is not null
                ? File.Exists(SafeHouseCharacterPreview.PreviewRuntime(game))
                    ? T("Laden…", "Loading…") : T("Bronrecord", "Source record")
                : rigPreview is { Skins: > 0 } rig ? $"Rig · {rig.Clips.Length} {(rig.Clips.Length == 1 ? "clip" : "clips")}"
                : SceneVisual.Content?.Bounds.IsEmpty == false ? T("3D-pose", "3D pose")
                : T("Geen preview", "Unavailable");
            UpdateCharacterVariantStatus(source, status);
            CharacterVariantsPanel.Visibility = Visibility.Visible;
            AssetTiles.ScrollIntoView(item);
        }
        finally { syncingCharacterVariants = false; }
    }

    private void UpdateCharacterVariantStatus(Actor source, string status)
    {
        var count = CharacterVariantLevel.Items.Count;
        CharacterVariantStatus.Text = $"{CharacterName(source)} · {count} {(count == 1 ? "level" : "levels")} · {status}";
    }

    private void ChangeCharacterVariant(object sender, SelectionChangedEventArgs e)
    {
        if (syncingCharacterVariants || selecting || !BrowsingOriginalCharacters || activeInstallation is not { } game
            || CharacterVariantLevel.SelectedItem is not CharacterLevel level
            || CharacterVariantOutfit.SelectedItem is not CharacterLook look
            || AssetTiles.SelectedItem is not BrowserItem item) return;
        var actor = level.Source;
        if (look.OutfitId is int outfit && actor.Outfits.Contains(outfit))
            actor = actor with { OutfitId = outfit };
        var useCatalog = actor.OutfitId is null && (sender == CharacterVariantLevel
            ? PreferCharacterCatalog(actor) : look.Catalog);
        characterPreviewCancellation?.Cancel();
        Try(() =>
        {
            var next = CharacterTile(game, actor, useCatalog);
            PublishCharacterTile(item, next, open: true);
            // After the initial pass, a newly requested rig or outfit may
            // still need its own thumbnail, even if the user clicks away.
            if (next.Thumbnail is null && pendingCharacterGrid.IsCompleted
                && characterGridCancellation is { IsCancellationRequested: false } grid)
                pendingCharacterGrid = WarmCharacterGrid(game, grid.Token);
        });
    }
}
