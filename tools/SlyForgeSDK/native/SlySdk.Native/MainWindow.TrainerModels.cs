using System.IO;
using Actor = SlySdk.Native.SafeHouseCharacterIndex.Actor;
using Game = SlySdk.Native.SafeHouseInstallations.Installation;

namespace SlySdk.Native;

public partial class MainWindow
{
    // Both supported extractions use these trainer records. Treat these as lookup
    // keys only. Recheck group, class and object in the selected installation.
    private static readonly (string Key, string Group, int Class, string Name)[] trainerModels =
    [
        (BentleyTrainer, "bentley", 0x36, "Bentley"),
        ("i_trainer:50:19900", "doberman_guard", 0x3A, "Doberman Guard"),
        ("i_trainer:176:26", "murray", 0x35, "Murray"),
        ("i_trainer:128:24", "jt", 0x34, "Sly Cooper")
    ];

    private List<BrowserItem> GameMeshCatalog(Game game)
    {
        List<BrowserItem> items = game.Region == "Europe" ? ReadPalModelCatalog(PalWorldCodes(game)) : [];
        if (game.Region is not ("Europe" or "USA") || !game.Worlds.Any(world => world.Code == "i_trainer"))
            return items;

        var source = GameLabel(game);
        foreach (var actor in trainerModels)
        {
            int index = items.FindIndex(row => row.CatalogTarget == actor.Key);
            if (index >= 0 && actor.Key != BentleyTrainer) continue;
            var pose = new BrowserItem(actor.Name, actor.Key, Source: source + " · " + T("Levelpose", "Level pose"),
                CatalogTarget: actor.Key);
            if (index < 0) items.Add(pose);
            else
            {
                var rig = items[index];
                items[index] = pose;
                items.Add(rig with { Label = "Bentley · " + T("Catalogusrig", "Catalog rig"),
                    Source = source + " · " + T("Alleen jas", "Jacket only") });
            }
        }
        return items;
    }

    private static bool IsPendingPose(BrowserItem item) => item.CatalogTarget != null && item.Value == item.CatalogTarget;

    private static Task<Actor[]> TrainerIndex(Game game, CancellationToken token) => Task.Run(() =>
    {
        var trainer = game.Worlds.Single(world => world.Code == "i_trainer");
        return SafeHouseCharacterIndex.Read(game with { Worlds = [trainer] })
            .Where(actor => trainerModels.Any(entry => entry.Key == actor.Identity && entry.Group == actor.Group &&
                entry.Class == actor.ClassId)).ToArray();
    }, token);

    private async Task<(Actor Actor, BrowserItem Pose)> TrainerPose(Game game, BrowserItem item,
        Task<Actor[]> index, CancellationToken token, BrowserItem[]? page = null)
    {
        var actors = await index;
        token.ThrowIfCancellationRequested();
        var actor = actors.SingleOrDefault(source => source.Identity == item.CatalogTarget)
            ?? throw new InvalidDataException(T($"Geen gevalideerde levelpose voor {item.Label} in {GameLabel(game)}.",
                $"No verified level pose for {item.Label} in {GameLabel(game)}."));
        if (ReadCachedCharacter(game, actor) is { } cached) return (actor, cached);

        // The modal library already debounces selection. The gallery can have
        // several actors on a page. Export their poses in one runtime session.
        if (page != null) await Task.Delay(140, token);
        Actor[] neighbours = page == null ? [] : actors.Where(other => other.Identity != actor.Identity &&
            page.Any(row => row.CatalogTarget == other.Identity)).ToArray();
        var pose = await PrepareCharacterPreview(game, item with { Actor = actor }, actor, token, neighbours);
        token.ThrowIfCancellationRequested();
        RememberCharacterThumbnail(pose);
        return (actor, pose);
    }
}
