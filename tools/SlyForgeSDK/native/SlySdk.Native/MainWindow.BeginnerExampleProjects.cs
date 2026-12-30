using System.IO;
using System.Text.Json;
using System.Windows;
using System.Windows.Media;
using System.Windows.Media.Imaging;

namespace SlySdk.Native;

public partial class MainWindow
{
    private const string BeginnerTextureAtlas = "128x128_000daebd420aebeb.png";

    private async Task CreateBeginnerExample(ExampleChoice choice, bool confirmExisting = true)
    {
        var example = choice.Example;
        var game = activeInstallation;
        var world = game?.Worlds.FirstOrDefault(item => item.Code == example.GameWorld);
        if (example.NeedsGame && (game is null || example.GameWorld is not null && world is null))
            throw new InvalidDataException(T("Koppel speldata met het level voor dit voorbeeld.",
                "The connected game data must contain the level for this example."));
        var previousProject = projectSession;
        SafeHouseWorldBridge.World? targetIndex = null;
        if (game is not null && world is not null && example.Kind is "world" or "replace-model")
            targetIndex = await Task.Run(() => SafeHouseWorldBridge.ReadWorld(game.DataDirectory, world.Record));
        SafeHouseGadgetTuning.Gadget? gadget = null;
        if (game is not null && example.Kind == "stock-gadget")
            gadget = (await SafeHouseGadgetTuning.ReadAsync(game, GadgetRuntimeRequired, CancellationToken.None))
                .Single(item => item.Id == 35);
        if (game is not null && example.Kind == "textures"
            && !File.Exists(Path.Combine(game.DataDirectory, "Textures", BeginnerTextureAtlas)))
            throw new InvalidDataException(T("Pak eerst de textures van deze installatie uit om de originele voorbeeldatlas te openen.",
                "Extract this installation’s textures first to open the original example atlas."));

        SafeHouseWorldMods.Draft? draft = null;
        if (game is not null && world is not null && targetIndex is not null)
        {
            var edition = game.Region;
            draft = example.Kind switch
            {
                "world" => MakeMove(0x5E, 30844, "v_bouncer"),
                "replace-model" => MakeStaticModel(),
                _ => null
            };

            SafeHouseWorldMods.Draft MakeMove(int classId, int oid, string? groupName)
            {
                var entries = targetIndex.Groups
                    .SelectMany(group => group.Objects.Select(item => (Group: group, Object: item)))
                    .Where(entry => entry.Object.ClassId == classId).ToArray();
                var target = entries.Where(entry => entry.Object.Oid == oid
                    && (groupName is null || entry.Group.Name.Equals(groupName, StringComparison.OrdinalIgnoreCase))).ToArray();
                // Some region revisions use a different OID for the same named source group.
                if (target.Length == 0 && groupName is not null)
                    target = entries.Where(entry => entry.Group.Name.Equals(groupName, StringComparison.OrdinalIgnoreCase)).ToArray();
                if (target.Length != 1)
                    throw new InvalidDataException(T("Het voorbeeldobject komt niet eenduidig voor in deze versie van de wereld.",
                        "This revision does not identify a unique source object for the example."));
                return new SafeHouseWorldMods.Draft(edition, world.Record, new(target[0].Object.Oid, 125, 0, 0));
            }

            SafeHouseWorldMods.Draft MakeStaticModel()
            {
                var oid = edition == "USA" ? 137899 : 137905;
                var group = targetIndex.Groups.SingleOrDefault(item => item.Name == "v_door_apt"
                    && item.Objects.Any(entry => entry.Oid == oid && entry.ClassId == 0x2F))
                    ?? throw new InvalidDataException(T("De originele deur ontbreekt in deze versie van v_ext.",
                        "This revision of v_ext is missing the original door."));
                return new SafeHouseWorldMods.Draft(edition, world.Record,
                    Mesh: new SafeHouseWorldMeshes.Draft(oid, group.Index, group.ObjectsPart, ""));
            }
        }

        var preparedWorld = game is not null && world is not null && File.Exists(game.RuntimePath)
            ? await PrepareBeginnerWorld(example, game, world)
            : null;
        if (game != activeInstallation || projectSession != previousProject || confirmExisting && !ConfirmClose()) return;

        if (preparedWorld is not null && world is not null)
        {
            StartProject(example.Name, "SlyForge", demo: false, includeSourceExamples: false);
            project!.Manifest["category"] = example.Kind;
            project.Manifest["regions"] = preparedWorld.Manifest["regions"]!.DeepClone();
            foreach (var (path, value) in preparedWorld.Entries) project.Entries.Add(path, value);
            Show("worlds");
            DisplayWorld(null);
            if (IsSmokeTest()) DisplayWorld(world);
            else OpenWorldSelection(world);
        }
        else CreateModProject(example.Name, "SlyForge", choice.Template);
        var archive = project!;
        archive.Manifest["description"] = example.Task;
        if (world is not null && example.Kind == "hud")
            CreateHudMessage(world, "The canal watch is on duty. Stay above the water.");
        else if (example.Kind == "textures")
        {
            var sourceAsset = "assets/textures/turquoise-tiles.png";
            archive.Entries[sourceAsset] = CreateBeginnerTilePng();
            RegisterTextureMapping(BeginnerTextureAtlas, new BrowserItem("Turquoise tiles", sourceAsset, FromProject: true));
            var replacement = textureMappings[BeginnerTextureAtlas];
            archive.Entries.Remove(sourceAsset);
            Show("textures");
            LoadTexture(new BrowserItem("Turquoise tiles", replacement, FromProject: true));
        }
        else if (example.Kind is "custom" or "model-project" or "replace-model")
        {
            var model = BeginnerHarborDoor();
            var asset = CommitBuilderModel(model, model.BuildGlb());
            if (example.Kind == "custom") PlaceModel(asset, model.Name);
            if (draft?.Mesh is { } mesh) draft = draft with { Mesh = mesh with { Asset = asset } };
            if (example.Kind == "model-project")
            {
                RefreshBrowser();
                AssetTiles.SelectedItem = AssetTiles.Items.OfType<BrowserItem>().Single(item => item.Value == asset);
            }
        }
        else if (gadget is not null)
            SafeHouseGadgetTuning.Set(archive, gadget, new SafeHouseGadgetTuning.Values(4, 10, 450));
        else if (example.Kind == "gadgets")
            SeedJetpackExample(archive);
        else if (example.Kind == "missions" && world is not null && preparedWorld is null)
        {
            Show("worlds");
            DisplayWorld(world);
        }
        else if (example.Kind == "characters" && game is not null)
            await OpenJetpackSly();

        if (draft is not null && world is not null)
        {
            worldEdits.Add(draft);
            PersistWorldMeshEdits(archive);
            var id = draft.Move?.Oid ?? draft.Mesh!.Oid;
            OpenWorldStarter(world.Code, id, draft.Mesh is not null ? 0x2F : 0x5E,
                inspectObjects: true);
        }
        UpdateTree();
        UpdateExportControl();
        RefreshProjectOverview();
        UpdatePlaytestControls();
        Log(T($"Voorbeeld · {example.Name} · {example.FirstStep}", $"Example · {example.Name} · {example.FirstStep}"));
    }

    private ModelBuilderDocument BeginnerHarborDoor()
    {
        return new ModelBuilderDocument(T("Havendeur", "Harbor door"),
        [
            Box("Stile left", new(-.46, 0, 0), new(.15, 2.08, .19), "#5B3F31"),
            Box("Stile right", new(.46, 0, 0), new(.15, 2.08, .19), "#5B3F31"),
            Box("Cap", new(0, 1.94, 0), new(1.09, .18, .19), "#70503A"),
            Box("Panel", new(0, .03, -.01), new(.77, 1.91, .11), "#326D70"),
            Box("Top brace", new(0, 1.56, .06), new(.77, .12, .07), "#6B4E37"),
            Box("Bottom brace", new(0, .36, .06), new(.77, .12, .07), "#6B4E37"),
            Box("Latch", new(.27, .93, .10), new(.16, .08, .11), "#DDB068")
        ]);

        static ModelBuilderPart Box(string name, ModelBuilderPoint location, ModelBuilderPoint scale, string color) =>
            ModelBuilderDocument.Primitive(ModelBuilderShape.Box, name, 0) with
            { Translation = location, Scale = scale, Hex = color };
    }

    private static byte[] CreateBeginnerTilePng()
    {
        const int size = 128;
        var graphic = new DrawingVisual();
        using (var context = graphic.RenderOpen())
        {
            context.DrawRectangle(new SolidColorBrush(Color.FromRgb(25, 30, 43)), null, new Rect(0, 0, size, size));
            var dark = new SolidColorBrush(Color.FromRgb(48, 113, 118));
            var light = new SolidColorBrush(Color.FromRgb(82, 166, 162));
            var ink = new SolidColorBrush(Color.FromRgb(224, 179, 104));
            for (var y = 0; y < 4; y++)
            for (var x = 0; x < 4; x++)
            {
                var tile = new Rect(x * 32 + 1, y * 32 + 1, 30, 30);
                context.DrawRectangle((x + y) % 2 == 0 ? dark : light, null, tile);
                context.DrawEllipse(ink, null, new Point(tile.X + 15, tile.Y + 15), 4, 4);
                context.DrawEllipse(ink, null, new Point(tile.X + 8, tile.Y + 8), 1.5, 1.5);
                context.DrawEllipse(ink, null, new Point(tile.X + 22, tile.Y + 22), 1.5, 1.5);
            }
        }
        var image = new RenderTargetBitmap(size, size, 96, 96, PixelFormats.Pbgra32);
        image.Render(graphic);
        var png = new PngBitmapEncoder();
        png.Frames.Add(BitmapFrame.Create(image));
        using var buffer = new MemoryStream();
        png.Save(buffer);
        return buffer.ToArray();
    }
}
