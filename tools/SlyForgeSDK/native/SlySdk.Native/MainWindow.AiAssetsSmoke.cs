using System.IO;
using System.Text;
using System.Text.Json;

namespace SlySdk.Native;

public partial class MainWindow
{
    // Called after the offline model example, before the existing Revert check.
    // No installation, user files, game runtime or network required.
    private void SmokeAiAssets(Action<bool,string> check)
    {
        if (!IsSmokeTest() || selected is not { } example) throw new InvalidDataException();
        var game = activeInstallation;
        var before = CaptureProject();
        var history = aiHistory;
        static string Ask(StudioAiRequest request,params object[] actions) =>
            JsonSerializer.Serialize(new {revision=request.Revision,summary="Test",actions});
        static bool Refuses(Action attempt)
        {
            try { attempt(); return false; }
            catch (StudioAiException) { return true; }
        }
        try
        {
            activeInstallation = null;
            selected = null;
            var context = AssistantContext();
            var data = AssistantSearchAssets("");
            using var page = JsonDocument.Parse(data);
            var results = page.RootElement.GetProperty("items").EnumerateArray().ToArray();
            string asset = AiAssetId('a',example.Asset), obj = AiAssetId('o',example.Id);
            check(results.Any(r => r.GetProperty("id").GetString() == asset) &&
                  results.Any(r => r.GetProperty("id").GetString() == obj && r.GetProperty("asset").GetString() == asset) &&
                  context.Context.Contains(asset) && context.Context.Contains(obj),"asset and scene IDs without selection");
            check(!data.Contains(example.Id) && !data.Contains(example.Asset) && !data.Contains(example.Name) &&
                  !context.Context.Contains(example.Id) && !context.Context.Contains(example.Asset) &&
                  Encoding.UTF8.GetByteCount(data) <= 8192,"asset response private and bounded");
            using var first = JsonDocument.Parse(AssistantSearchAssets("",0,1));
            using var second = JsonDocument.Parse(AssistantSearchAssets("",1,1));
            check(first.RootElement.GetProperty("next").GetInt32() == 1 &&
                  first.RootElement.GetProperty("items")[0].GetProperty("id").GetString() !=
                  second.RootElement.GetProperty("items")[0].GetProperty("id").GetString(),"asset pagination");
            check(AssistantSearchAssets("studio model").Contains(asset) &&
                  AiAssetWords("houten deur").Contains("door") && AiAssetWords("bewaker").Contains("guard"),
                  "asset lookup and translated keywords");
            var privateRow = new AiAssetRow("a1","project","privateword",null);
            check(!AiFindRows([privateRow],"privateword",false).Any() &&
                !AiFindRows([privateRow],"privateword",true).Any() &&
                AiFindRows([privateRow],"privateword",false,localPrompt:true).Single() == privateRow,
                "remote query and plan do not match private labels");
            var variant = context.Preview(Ask(context,new { op="model.variant",asset,x=12,
                edits=new[]{new {part=1,color="#0A65BC",position=new[]{1,2,3},size=new[]{2,1,1}}} }));
            var copy = variant.Steps.Single().Frame;
            var created = ReadProjectScene(copy)[^1];
            var source = ModelBuilderDocument.Read(copy.Entries[ModelBuilderSourcePath(created.Asset)]);
            check(data.Contains("\"builderSource\":true") && created.Asset != example.Asset && created.Place.X == 12 &&
                source.Parts[0].Hex == "#0A65BC" && source.Parts[0].Translation == new ModelBuilderPoint(1,2,3) &&
                source.Parts[0].Scale == new ModelBuilderPoint(2,1,1) && source.ArtifactSha256 == ArtifactHash(copy.Entries[created.Asset]) &&
                copy.Entries[example.Asset].AsSpan().SequenceEqual(before.Entries[example.Asset]) &&
                GltfModels.Read(copy.Entries[created.Asset]).Any(p => p.Triangles>0) &&
                SameWorkingCopy(before,CaptureProject()),"validated editable model variant preserves original");
            var proposed = context.Preview(Ask(context,
                new {op="scene.place",asset,x=4}, new {op="scene.transform",@object=obj,x=6},
                new {op="scene.duplicate",@object=obj,z=7}, new {op="scene.place",query="Studio model",x=9}));
            var after = proposed.Steps[^1].Frame;
            var items = ReadProjectScene(after);
            check(items.Count == scene.Count+3 && items.Single(i => i.Id == example.Id).Place.X == 6 &&
                items[^3].Asset == example.Asset && items[^3].Place.X == 4 &&
                items[^2].Place is { X:6, Z:7 } && items[^1].Place.X == 9 &&
                SameWorkingCopy(before,CaptureProject()),"asset place, transform, duplicate, query on detached frames");

            check(Refuses(() => context.Preview(Ask(context,new {op="scene.place",asset="../private.glb"}))) &&
                Refuses(() => context.Preview(Ask(context,new {op="scene.place",asset=obj}))) &&
                Refuses(() => context.Preview(Ask(context,new {op="scene.place",asset,query="model"}))) &&
                Refuses(() => context.Preview(Ask(context,new {op="scene.transform",@object=asset,x=2}))) &&
                Refuses(() => context.Preview(Ask(context,new {op="model.variant",asset,
                    edits=new[]{new {part=999,color="#000000"}}}))) &&
                Refuses(() => context.Preview(Ask(context,new {op="scene.place",query="nonexistentasset"}))) &&
                SameWorkingCopy(before,CaptureProject()),"asset path, mixed selector, unknown and mismatched ID rejection");

            proposed.Apply();
            check(scene.Count == items.Count && example.Place.X == 6,"reviewed asset proposal applied");
            var ambiguous = AssistantContext();
            check(Refuses(() => ambiguous.Preview(Ask(ambiguous,new {op="scene.transform",query="Studio model",z=8}))),
                "ambiguous scene query refused");
            UndoAssistantChange();
            check(SameWorkingCopy(before,CaptureProject()) && selected == null,"asset proposal single undo");
            var level = AssistantContext(AiTarget.Level);
            var design = level.Preview(Ask(level,
                new {op="level.paint",x=10,y=10,width=7,height=7,tile="land",shape="ellipse"},
                new {op="level.paint",x=13,y=13,tile="crate"},
                new {op="level.paint",x=13,y=13,tile="uncrate"},
                new {op="level.paint",x=13,y=13,tile="erase"},
                new {op="level.npc",kind="guard",x=11,y=12},
                new {op="level.npc",id=1,kind="ecto",x=12,y=13,points=new int[][] { [12,14] }}));
            var grid = LevelDesign.Read(design.Steps[^1].Frame.Entries[LevelDesign.Entry],false,playable:true);
            check(!grid.IsLand(10,10) && !grid.IsLand(13,13) && grid.IsLand(12,13) &&
                grid.Npcs.Single() is { Kind:"ecto", X:12, Y:13, Route.Count:1 },"ellipse, uncrate, erase and move guard");
            check(Refuses(() => level.Preview(Ask(level,
                    new {op="level.paint",x=2,y=2,width=5,height=5,tile="land"},
                    new {op="level.paint",x=2,y=2,tile="erase"}))) &&
                Refuses(() => level.Preview(Ask(level,
                    new {op="level.paint",x=2,y=2,width=5,height=5,tile="land"},
                    new {op="level.npc",kind="guard",x=3,y=3,points=new int[][] { [5,3] }},
                    new {op="level.paint",x=4,y=3,tile="erase"}))) &&
                SameWorkingCopy(before,CaptureProject()),"erase protects spawn and patrols");

            var empty = Path.Combine(Path.GetTempPath(),Guid.NewGuid().ToString("N"));
            activeInstallation = new SafeHouseInstallations.Installation(empty,empty,"USA",null,
                [new SafeHouseInstallations.World(2,"i_trainer")]);
            var unavailable = AssistantContext();
            var found = AssistantSearchAssets("Bentley");
            using var usa = JsonDocument.Parse(found);
            var pose = usa.RootElement.GetProperty("items").EnumerateArray().Single();
            check(pose.GetProperty("edition").GetString()=="USA" && !pose.GetProperty("placeable").GetBoolean() &&
                !found.Contains(empty) && !found.Contains("i_trainer") &&
                Refuses(() => unavailable.Preview(Ask(unavailable,new {op="scene.place",asset=pose.GetProperty("id").GetString()}))) &&
                Refuses(context.CheckCurrent),"pending USA pose and stale active game rejected without exporting");
        }
        finally
        {
            activeInstallation = game;
            selected = example;
            aiHistory = history;
        }
    }
}
