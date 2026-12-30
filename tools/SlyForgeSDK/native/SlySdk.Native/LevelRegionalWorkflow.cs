using System.IO;
using System.Text.Json.Nodes;
using Game = SlySdk.Native.SafeHouseInstallations.Installation;
using World = SlySdk.Native.SafeHouseInstallations.World;
using WorldProject = SlySdk.Native.SafeHouseNativeWorldProject;

namespace SlySdk.Native;

// Region intent belongs to the project. The playable set is derived separately
// from completed regional snapshots when building or starting the game.
internal static class GuestRegionalWorkflow
{
    internal static bool CanEdit(ProjectArchive archive, Game game) =>
        game.Region is "Europe" or "USA" && archive.Regions.Contains(game.Region);

    internal static World? Counterpart(Game game, World source)
    {
        var entries = game.Worlds.Where(w => w.Code == source.Code).Take(2).ToArray();
        return entries.Length == 1 && game.Worlds.Count(w => w.Record == entries[0].Record) == 1 ? entries[0] : null;
    }

    private static string Folder(Game game, World world) =>
        FormattableString.Invariant($"{GuestLevelParts.Root}{game.Region}/{world.Record:D3}/");

    internal static bool Occupied(ProjectArchive archive, Game game, World world) =>
        WorldProject.HasAuthoringData(archive, game, world) ||
        archive.Entries.Keys.Any(k => k.StartsWith(Folder(game,world), StringComparison.OrdinalIgnoreCase));

    internal sealed record Plan(Game Target, World Level, bool Extend,
        IReadOnlyDictionary<string,byte[]> Addition);

    // Stage against a private copy. Loading an existing destination always uses
    // its own installation. Replaying a move can only create an absent folder.
    internal static Plan? Prepare(ProjectArchive before, Game source, World world, Game target,
        bool transfer, bool allowExtension, out string reason)
    {
        reason = "edition";
        if (before.Game != "sly3" || before.Manifest["workspace"]?.ToString() != "slyforge.guest/1" ||
            !CanEdit(before,source) || source.Region == target.Region || target.Region is not ("Europe" or "USA") ||
            before.Regions is not (["Europe"] or ["USA"] or ["Europe","USA"] or ["USA","Europe"])) return null;
        var extend = !CanEdit(before,target);
        if (extend && (!allowExtension || WorldProject.Count(before, source, world) == 0)) return null;
        reason = "world";
        if (Counterpart(source,world) != world || Counterpart(target,world) is not { } other) return null;
        var copy = before.Snapshot();
        if (extend) copy.Manifest["regions"] = new JsonArray("Europe","USA");
        var folder = Folder(target,other);
        var addition = new Dictionary<string,byte[]>(StringComparer.Ordinal);
        if (transfer)
        {
            if (!GuestRegionalReplay.TryReplay(copy,source,world,target,out reason)) return null;
            foreach (var entry in copy.Entries.Where(e => e.Key.StartsWith(folder,StringComparison.Ordinal)))
                addition.Add(entry.Key,entry.Value);
            if (addition.Count != 2) throw new InvalidDataException("Invalid regional transfer.");
            var files = copy.Entries.Where(p => p.Key.StartsWith(GuestLevelParts.Root,StringComparison.Ordinal) &&
                p.Key.Contains("/files/",StringComparison.Ordinal)).ToArray();
            if (files.Length > GuestLevelParts.MaxCount || files.Sum(p => p.Value.LongLength) > GuestLevelParts.MaxTotalBytes)
            {
                reason = "budget";
                return null;
            }
        }
        else
        {
            // Validate existing snapshots before the editor restores either one.
            _ = WorldProject.Read(copy,source,world);
            _ = WorldProject.Read(copy,target,other);
        }
        reason = "";
        return new(target,other,extend,addition);
    }

    // The caller rechecks the project session, document revision and live editor
    // before applying a plan. Never replace any existing work in the destination.
    internal static bool Apply(ProjectArchive archive, Plan plan)
    {
        if (plan.Addition.Count != 0)
        {
            if (Occupied(archive,plan.Target,plan.Level)) return false;
            var folder = Folder(plan.Target,plan.Level);
            if (!archive.ReplaceEntries(folder,plan.Addition)) return false;
        }
        if (plan.Extend) archive.Manifest["regions"] = new JsonArray("Europe","USA");
        return true;
    }
}
