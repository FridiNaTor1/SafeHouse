using System.IO;
using System.Text.Json;

namespace SlySdk.Native;

public partial class MainWindow
{
    // Use the same deserializer and addressing rules as the live editor link.
    private static void SmokeSceneTreeContract(string output)
    {
        var path = Path.Combine(output, "scene-tree.json");
        var passed = new List<string>();
        void Check(bool success, string label)
        {
            if (!success) throw new InvalidDataException(label);
            passed.Add(label);
        }
        var lamp = new LiveSceneObject(1, 0, 155390, 142, "v_lamp_post", 3, "Lamp post", "Instances", "PROXY",
            false, false, LevelAbility.Movable | LevelAbility.Proxy, Placement: 1, Removable: true);
        var climb = new LiveSceneObject(2, 1, 18972, 142, "v_lamp_post", 3, "Spire 18972", "Traversal", "SPIRE",
            false, false, Placement: 1, Removable: false);
        var second = lamp with { Id = 3, Placement = 3 };
        var pooled = lamp with { Id = 4, Placement = 0, ActorTemplate = true };
        var child = climb with { Id = 5, Parent = 4, Placement = 0 };
        LiveSceneSnapshot? Read(params LiveSceneObject[] rows)
        {
            File.WriteAllText(path, JsonSerializer.Serialize(new { epoch = 5, objects = rows }));
            return ReadSceneIndicator<LiveSceneSnapshot>(path);
        }
        var valid = Read(lamp, climb, second, pooled, child) ?? throw new InvalidDataException("valid snapshot");
        var visible = valid.VisibleObjects;
        Check(visible.Length == 3 && visible[2].Id == 3, "spares and children hidden, load ordinals unchanged");
        Check(visible.Count(row => row.Matches(["lamp", "post"])) == 2, "only placements for lamp post");
        Check(visible[1].Matches(["spire"]) && visible[1].Matches(["18972"]) && visible[1].Matches(["v_lamp_post"]),
            "linked object by type, OID and explicit group");
        Check(visible.Count(row => row.Matches(["#3"])) == 1, "unique placement number");
        Check(!visible[1].Allows("duplicate") && !visible[1].Allows("delete") && visible[1].Allows("placement") &&
            visible[0].Allows("delete") && visible[0].Allows("copy"), "linked objects cannot delete parent");
        Check(valid.Contains(new(5, 3, [1,3])), "selection in current load");
        Check(!valid.Contains(new(3, 3, [1,3])) && !valid.Contains(new(5, 3, [1,6])) &&
            !valid.Contains(new(5, 3, [1])) && !valid.Contains(new(5, 1, null!)), "reject invalid selection");
        var placements = Read(lamp with { Occurrence = 2 }, climb, second with { Occurrence = 11 })!;
        Check(placements.Objects[0].Label == "Lamp post (2)" && placements.Objects[2].Label == "Lamp post (11)" &&
            placements.Objects[2].Matches(["lamp","11"]) && !placements.Objects[2].Matches(["#11"]) &&
            placements.Objects[2].Matches(["#3"]), "distinct placements and stable command address");
        Check(Read(lamp with { Occurrence = -1 }) == null, "invalid placement number");
        Check(Read(lamp, lamp) == null, "duplicate ordinal");
        Check(Read(climb, lamp) == null, "reordered ordinal");
        Check(Read(lamp, null!) == null, "null row");
        Check(Read(lamp, climb with { Name = null! }) == null, "null name");
        Check(Read(lamp, climb with { Placement = 3 }) == null, "outside placement");
        Check(Read(lamp, climb with { Parent = -1 }) == null, "outside parent");
        Check(Read(lamp with { Parent = 2 }, climb) == null, "parent cycle");
        File.WriteAllText(path, "{\"epoch\":6,\"objects\":null}");
        Check(ReadSceneIndicator<LiveSceneSnapshot>(path) == null, "null array");
        File.WriteAllText(path, "{\"epoch\":6,\"objects\":[");
        Check(ReadSceneIndicator<LiveSceneSnapshot>(path) == null, "incomplete frame");
        var refreshed = Read(lamp, climb, second);
        Check(refreshed != null && refreshed.VisibleObjects.Length == 3 &&
            !ReferenceEquals(refreshed.Objects[0], valid.Objects[0]), "recovery with distinct row references");
        File.WriteAllLines(Path.Combine(output, "scene-tree-pass.txt"), passed);
    }
}
