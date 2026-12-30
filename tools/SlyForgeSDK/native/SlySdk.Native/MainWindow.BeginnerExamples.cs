using System.IO;
using System.Windows.Media;

namespace SlySdk.Native;

public partial class MainWindow
{
    private sealed record BeginnerExample(string Kind, string Name, string Task, string FirstStep, string Result,
        string? GameWorld = null, bool NeedsGame = false);

    private BeginnerExample[] BeginnerExamples() =>
    [
        new("material-preview", T("Havenpaal met tegelpatroon", "Tiled harbor bollard"),
            T("Verander de tegels op een model in je eigen project.", "Change the tile pattern on a project model."),
            T("Kies Tiles onder Materiaal en UV. Verander de UV-schaal en vergelijk beide zijden.",
                "Choose Tiles under Material and UV. Change the UV scale and compare both sides."),
            T("Bewaar het project en open het opnieuw. Een los model heeft nog een spelkoppeling nodig.",
                "Save and reopen your project. A standalone model still needs a game binding.")),
        new("world", T("Venetiaanse springplank", "Venice Bouncer"),
            T("Verplaats de originele springplank bij de Venetiaanse straten.", "Move the original bounce pad in the Venice streets."),
            T("Open v_ext. Zoek v_bouncer in Objecten en vergelijk de positie met het origineel.",
                "Open v_ext. Search for v_bouncer in Objects and compare its position with the original."),
            ShortcutTip("Test de positie met F5 en exporteer een wereldmod.", "Playtest the position with F5 and export a world mod."), "v_ext", true),
        new("textures", T("Turquoise tegelatlas", "Turquoise Tile Atlas"),
            T("Koppel een zelfgemaakte tegeltexture aan een echte Sly 3-atlas.", "Map an original tile texture to an actual Sly 3 atlas."),
            T("Open Textures. Gebruik het texturepackoverzicht om het origineel en de project-PNG te vergelijken.",
                "Open Textures. Compare the original with the project PNG in the texture pack list."),
            T("Exporteer een texturepack. Het gekozen level moet de gekoppelde atlas gebruiken.",
                "Export a texture pack. The level you test must use the mapped atlas."), NeedsGame: true),
        new("ship", T("Het snelle galjoen", "The Swift Galleon"),
            T("Verplaats een origineel galjoen en geef de twee scheepskanten 150 en 175 maximale HP.",
                "Move an original galleon and set the two sides’ maximum HP to 150 and 175."),
            T("Open p_at_sea. Zoek het galjoen 44989 in de 3D-editor en bekijk zijn positie en HP in de inspector.",
                "Open p_at_sea. Find galleon 44989 in the 3D editor and inspect its position and HP."),
            ShortcutTip("Test in het originele zeelevel met F5. Besturing en kanonnen komen uit het spel.",
                "Use F5 in the original sea level. The game supplies ship controls and cannons."), PiratesSeaWorld, true),
        new("lighting", T("Outback-lantaarns", "Outback Lanterns"),
            T("Maak een koele lichtvariant bij de lantaarn in de Outback-grot.", "Make a cool lighting variant beside the lantern in the Outback cave."),
            T("Kies 3D-editor → Licht. Zoek licht 33726 en bekijk het koele accentlicht dat ernaast staat.",
                "Choose 3D editor → Lights. Find light 33726 and inspect the cool accent light beside it."),
            ShortcutTip("Sla de wereldwijziging op in je project en test die met F5.", "Save the world edit in your project and test it with F5."), "o_cave_a", true),
        new("water", T("Outback-stroming", "Outback Current"),
            T("Verander de richting of snelheid van bestaand water.", "Change the direction or speed of an existing water surface."),
            T("Kies 3D-editor → Water in o_ext. Het voorbeeld zet lokale X op 75 cm/s. Probeer daarna een andere richting.",
                "Choose 3D editor → Water in o_ext. The example sets local X to 75 cm/s. Try a different direction next."),
            T("Sla de wereldwijziging op. Test de beweging in de oorspronkelijke wereld.",
                "Save the world edit. Test the surface movement in the original world."), "o_ext", true),
        new("replace-model", T("Deur van de havenpost", "Harbor Post Door"),
            T("Wissel de geometrie van de bestaande Venetiaanse deur om voor een zelfgemaakte deur.", "Replace the geometry of the original Venice door with an authored door."),
            T("Open Objecten in v_ext en bekijk het gekoppelde GLB bij de deur. Bewerk je kopie via Modelbouwer.",
                "Open Objects in v_ext and inspect the door’s assigned GLB. Edit your copy with Model Builder."),
            ShortcutTip("Test met F5. Het originele materiaal en de originele botsing blijven van toepassing.",
                "Press F5 to test. The original material and collision still apply."), "v_ext", true),
        new("stock-gadget", T("Rocket Boots · trainingsvariant", "Rocket Boots Training Tune"),
            T("Maak de originele Rocket Boots goedkoper en wijzig het krachtverbruik.", "Lower the shop price and change power consumption for the original Rocket Boots."),
            T("Open Origineel gadget aanpassen. Bekijk bij Rocket Boots de waarden van de game en van je project.",
                "Open Tune an original gadget. Select Rocket Boots to compare the game and project values."),
            T("Exporteer voor je editie van Sly 3 en controleer de waarden in de game.", "Export for your Sly 3 edition and check the values in the game."), NeedsGame: true),
        new("hud", T("Melding aan de Venetiaanse kade", "Venice Dock Notice"),
            T("Toon een melding zodra de Venetiaanse kanalen laden.", "Show an announcement when the Venice canal level loads."),
            ShortcutTip("Open scripts/Runtime.lua. Pas de tekst aan en druk op F5 in v_canal.",
                "Open scripts/Runtime.lua. Change the message and press F5 in v_canal."),
            T("Een SafeHouse-mod met een levelgebonden HUD-bericht.", "A SafeHouse mod with a level-specific HUD message."), "v_canal", true),
        new("lua", "Venice Watch",
            T("Reageer met Lua op het laden van de originele Venetiaanse wereld.", "Use Lua to respond when the original Venice world loads."),
            T("Open scripts/Runtime.lua. Zet F9 op een regel in het event en druk op F6 voor de debugger.",
                "Open scripts/Runtime.lua. Set a breakpoint with F9 and press F6 to start the debugger."),
            T("Test het Lua-world-event en exporteer het als SafeHouse-mod.", "Test the Lua world event and export it as a SafeHouse mod."), "v_ext"),
        new("characters", T("Sly’s originele rig", "Sly’s Original Rig"),
            T("Bekijk het skelet en de beschikbare originele clips in een lokale Sly-export.", "Inspect the skeleton and available original clips in a local Sly export."),
            T("Open Animatiestudio en kies een lokaal personage of een eigen GLB met skelet en clip.",
                "Open Animation Studio and choose a local character or your own GLB with a skeleton and clip."),
            T("Bewerk een animatiesleutel en exporteer een GLB voor je eigen project.",
                "Edit an animation key and export a GLB for your own project.")),
        new("missions", T("De Outback-missiewerkbank", "Outback Mission Workshop"),
            T("Volg de taken van een echte Outback-missie en maak een eigen variant.", "Follow the tasks of a real Outback mission and make a variant."),
            T("Open Missies in o_cave_a. Bekijk de nieuwe missie op basis van ‘Search for the Guru’. Open de oorspronkelijke code via Levelscripts.",
                "Open Missions in o_cave_a. Inspect the new mission based on ‘Search for the Guru’. Open the original code through Level Scripts."),
            T("De taken zijn als missieconcept bewaard. Voeg een eigen markering en doel toe voor je het speelt.",
                "The copied tasks are saved as a mission draft. Add your own marker and goal before playing it."), "o_cave_a", true),
        new("custom", T("Werkplaats aan de kade", "Harbor Workshop"),
            T("Gebruik een klein project met een zelfgemaakte havendeur om de projectwerkstroom te leren.",
                "Learn the project workflow using a small scene with an authored harbor door."),
            T("Open Projectscène. Selecteer de deur en wijzig de positie. Open de GLB via Modelbouwer om de vorm te veranderen.",
                "Open Project Scene. Select the door and move it. Open the GLB in Model Builder to change its shape."),
            T("Bewaar de eigen scène en assets in een .slyn-project.", "Save the scene and its assets to a .slyn project.")),
        new("rc-vehicle", "Canal Coupe",
            T("Inspecteer een eigen auto met vier afzonderlijke wielen en bewerkbare koppelpunten.",
                "Inspect an authored car with four separate wheels and editable mount points."),
            T("Selecteer de auto in Projectscène en klik op Model bewerken. Kies Testwereld om de auto te plaatsen en te rijden.",
                "Select the car in Project Scene and choose Edit model. Use Test World to place and drive the car."),
            T("De export bouwt het bestuurbare voertuig met zijn GLB, koppelpunten en instellingen.",
                "The export builds the drivable vehicle with its GLB, mounts and settings.")),
        new("model-project", T("Havendeur in onderdelen", "Harbor Door Model"),
            T("Bewerk afzonderlijke delen van een zelfgemaakte deur met het modelgereedschap.",
                "Edit individual parts of an authored door with the modelling tools."),
            T("Rechterklik op de GLB en kies Open in modelbouwer. Wijzig een onderdeel, kleur of UV-schaal.",
                "Right-click the GLB and choose Open in Model Builder. Edit one part, a colour or the UV scale."),
            T("Bewaar het bouwconcept in .slyn en exporteer het model als GLB.",
                "Save the editable model source in .slyn and export the model as GLB.")),
        new("gadgets", T("Outback Survey Jetpack", "Outback Survey Jetpack"),
            T("Test een jetpack met instelbare brandstof, hitte, geluid en vertaalbare HUD-tekst.",
                "Test a jetpack with configurable fuel, heat, audio and localised HUD text."),
            ShortcutTip("Open Jetpack → Instellingen. Vergelijk de brandstofwaarden, test met F5 en wijs het gadget via Select toe.",
                "Open Jetpack → Settings. Compare fuel values, press F5 and assign the gadget through Select."),
            T("Exporteer het gadget voor SafeHouse. Je instellingen en ingevoegde media gaan mee.",
                "Export the gadget for SafeHouse. Its settings and attached media travel with the mod."), "v_canal"),
        new("player-model", "Dock Runner",
            T("Koppel je zelfgemaakte skinned GLB aan de originele besturing van Sly.",
                "Attach an authored skinned GLB to Sly’s original controls."),
            T("Open het projectmodelgereedschap en importeer een GLB met de verwachte botnamen voor Sly.",
                "Open the project model tool and import a GLB with the expected joint names for Sly."),
            ShortcutTip("Valideer de GLB voor de gekoppelde editie en controleer met F5 of het model de bewegingen volgt.",
                "Validate the GLB for the connected edition and use F5 to check that it follows the movements.")),
    ];

    private sealed record ExampleChoice(ModKind Template, BeginnerExample Example)
    {
        public string Name => Example.Name;
    }

    private ExampleChoice[] ProjectExamples()
    {
        var templates = ModKinds().ToDictionary(template => template.Id);
        return BeginnerExamples().Select(example => new ExampleChoice(templates[example.Kind], example)).ToArray();
    }

    private async void OpenBeginnerExamples()
    {
        var choices = ProjectExamples();
        var dialog = CreateBeginnerExamplesDialog(choices);
        if (dialog.ShowDialog() != true) return;
        if (dialog.GalleryAction is { } action) { Run(action); return; }
        if (dialog.Examples.SelectedItem is not ExampleCard chosen) return;
        if (IndependentExample(chosen.Key))
        {
            Try(() => StartIndependentExample(chosen));
            return;
        }
        if (chosen.Key is "game-samples" or "newJetpackGuest" or "newCoupeGuest" or "newDashboardGuest")
        {
            Run(chosen.Key);
            return;
        }

        try { await CreateBeginnerExample(choices.Single(choice => choice.Example.Kind == chosen.Key)); }
        catch (Exception issue) { LogBuild(issue.Message, OutputLevel.Error); }
    }

    private BeginnerExamplesWindow CreateBeginnerExamplesDialog(ExampleChoice[] choices)
    {
        var game = activeInstallation;
        var levels = T("Levels en missies", "Levels and missions");
        var models = T("Modellen en textures", "Models and textures");
        var vehicles = T("Voertuigen", "Vehicles");
        var scripts = T("Scripts en HUD", "Scripts and HUD");
        var characters = T("Personages", "Characters");
        var builtIn = T("Bewerkbare data", "Editable data");
        var gameData = T("Vereist speldata", "Requires game data");
        var sourceProjects = T("Eigen C++-projecten", "C++ projects");
        var sourceLabel = T("Zelfstandig · PAL + USA", "Standalone · PAL + USA");
        var builder = T("Modelbouwer", "Model Builder");
        var editor = T("Leveleditor", "Level editor");
        var tools = new Dictionary<string, (string category, string icon, string tool)>
        {
            ["world"] = (levels, "WorldIcon", editor),
            ["water"] = (levels, "WaterIcon", editor),
            ["lighting"] = (levels, "LightIcon", editor),
            ["missions"] = (levels, "BookIcon", "Splice"),
            ["textures"] = (models, "TextureIcon", "PNG"),
            ["material-preview"] = (models, "TextureIcon", "UV · GLB"),
            ["replace-model"] = (models, "MeshIcon", editor),
            ["model-project"] = (models, "MeshIcon", builder),
            ["custom"] = (models, "ObjectsIcon", builder),
            ["rc-vehicle"] = (vehicles, "MoveIcon", "JSON · GLB"),
            ["ship"] = (vehicles, "WaterIcon", editor),
            ["stock-gadget"] = ("Gadgets", "BuildIcon", T("Gadgeteditor", "Gadget editor")),
            ["gadgets"] = ("Gadgets", "RotateIcon", "JSON · GLB"),
            ["characters"] = (characters, "CharacterIcon", T("Animatie-editor", "Animation editor")),
            ["player-model"] = (characters, "CharacterIcon", "GLB"),
            ["hud"] = (scripts, "ViewportIcon", "Lua"),
            ["lua"] = (scripts, "CodeIcon", "Lua")
        };
        var categoryIcons = new Dictionary<string, string>
        {
            [sourceProjects] = "CodeIcon", [levels] = "WorldIcon", [models] = "MeshIcon", [vehicles] = "MoveIcon",
            [scripts] = "CodeIcon", [characters] = "CharacterIcon", ["Gadgets"] = "BuildIcon"
        };
        var cards = new List<ExampleCard>();
        foreach (var choice in choices)
        {
            var example = choice.Example;
            var (category, icon, tool) = tools[example.Kind];
            var source = example.NeedsGame ? gameData : builtIn;
            var guided = example.Kind is "characters" or "player-model";
            if (guided) source = T("Oefening · eigen GLB", "Guided · bring a GLB");
            if (example.Kind == "missions") source = T("Missieconcept · speldata", "Mission draft · game data");
            if (example.Kind == "lua") source = T("Lua-bron · PAL + USA", "Lua source · PAL + USA");
            if (example.Kind == "hud") source = T("Lua-bron · speldata", "Lua source · game data");
            if (example.Kind is "custom" or "model-project" or "material-preview")
                source = T("Modelstudie", "Model study");
            var issue = example.NeedsGame ? MissingInput(example) : null;
            var requirement = issue ?? (example.NeedsGame ? GameLabel(game!) + (example.GameWorld is null ? "" : $" · {example.GameWorld}")
                : guided ? T("Je kunt nu beginnen. Gebruik je eigen GLB met skelet voor het model.", "Start now and supply your own rigged GLB for the model.")
                : T("Ingebouwd voorbeeld. Je kunt het project zonder spelbestanden maken.", "Built-in example. You can create this project without game files."));
            cards.Add(new ExampleCard(example.Kind, choice.Name, category, (Geometry)FindResource(icon), tool,
                source, $"{choice.Template.Label} · {tool}", example.Task, example.FirstStep, example.Result, requirement,
                guided ? T("Start begeleid project", "Start guided project") : T("Maak voorbeeldproject", "Create example project"),
                issue is null, example.GameWorld));
        }

        cards.Add(new ExampleCard("game-samples", T("Spelvoorbeelden", "Game samples"), vehicles,
            (Geometry)FindResource("ObjectsIcon"), "C++ \u00b7 GLB", T("Bibliotheek", "Library"), T("Voertuigen en gadgets", "Vehicles and gadgets"),
            T("Start met een programmeerbaar object of bekijk de voertuigen en gadgets uit jouw spel.",
              "Start with a programmable object or browse vehicles and gadgets from your game."),
            T("Kies een categorie en maak een project in een eigen map.", "Choose a category and create a project in its own folder."),
            T("Bewerk de C++-code en het model, of test de eigenschappen van een bestaande gadget.",
              "Edit the C++ and model, or test a change to an existing gadget."),
            T("Voor de spelcatalogus heb je de bijbehorende installatie nodig.", "The game catalog needs your installed edition."),
            T("Open bibliotheek", "Open library"), true, null));
        cards.Add(new ExampleCard("newGuest", T("Mijn eerste HUD-bericht", "My first HUD message"), sourceProjects,
            (Geometry)FindResource("CodeIcon"), "C++ · WASM", sourceLabel, "C++ · WASM · PAL + USA",
            T("Toon je eigen tekst in het spel. Je krijgt de volledige C++-bron en een eigen manifest.",
                "Show your own text in the game. Get the full C++ source and your own manifest."),
            T("Stel je bericht in of bewerk show_message() in src/message.cpp. Volg de aanroep vanuit src/main.cpp.",
                "Set your message or edit show_message() in src/message.cpp. Follow the call from src/main.cpp."),
            ShortcutTip("Start met F5. Controleer of je eigen tekst verschijnt.", "Press F5 and look for your message."),
            T("Vraagt runtime.basic en hud.write aan.", "Requests runtime.basic and hud.write."),
            T("Eigen project maken…", "Create my project…"), true, null));
        cards.Add(new ExampleCard("newUiWorkshopGuest", "Pulse Workshop", sourceProjects,
            (Geometry)FindResource("ViewportIcon"), "C++ · WASM", sourceLabel, "C++ · WASM · PAL + USA",
            T("Maak een interactief menu met een bewegende meter en eigen kleuren.",
                "Create an interactive menu with an animated meter and custom colors."),
            ShortcutTip("Wijzig Title en Aqua in src/main.cpp. Test met F5 of in de Testwereld.",
                "Edit Title and Aqua in src/main.cpp. Press F5 or open Test World."),
            T("Houd L3 ingedrukt en tik op L1. Kies een rij met omhoog of omlaag. Wijzig de waarde met links of rechts en bevestig.",
                "Hold L3 and tap L1. Choose a row with Up or Down. Change it with Left or Right and confirm."),
            T("Ingebouwd voorbeeld met ui.draw en ui.input. Geen import nodig.",
                "Built-in example with ui.draw and ui.input. No import needed."),
            T("Eigen project maken…", "Create my project…"), true, null));
        cards.Add(new ExampleCard("newCameraGuest", T("Dynamische beeldhoek", "Speed camera"), sourceProjects,
            (Geometry)FindResource("ViewportIcon"), "C++ · WASM", sourceLabel, "C++ · WASM · PAL + USA",
            T("Verbreed het camerabeeld als de speler sneller beweegt.", "Widen the field of view as the player speeds up."),
            T("Open src/main.cpp en wijzig ExtraDegrees.", "Open src/main.cpp and edit ExtraDegrees."),
            ShortcutTip("Test met F5. Ren en stop om de beeldhoek weer te herstellen.", "Press F5, run and stop to restore the normal view."),
            T("Geen import nodig. Kies een Sly 3-installatie om te testen.", "No import needed. Choose a Sly 3 installation to playtest."),
            T("Eigen project maken…", "Create my project…"), true, null));
        cards.AddRange(IndependentObjectCards(sourceProjects, sourceLabel));
        AddImport("newJetpackGuest", "Survey Jetpack", "Gadgets", "Survey Jetpack",
            T("Wijzig de stuwkracht en het brandstofverbruik in C++.", "Change thrust and fuel consumption in C++."),
            T("Kies het pakket en de projectnaam. Open src/main.cpp en bewerk de vliegcode.",
                "Choose the package and project name. Open src/main.cpp and edit the flight logic."));
        AddImport("newCoupeGuest", "Canal Coupe", vehicles, "Canal Coupe",
            T("Bewerk de C++-besturing van de auto naast het model en de instellingen.",
                "Edit the C++ driving controls alongside the car model and settings."),
            T("Kies het pakket en de projectnaam. Open src/main.cpp voor de besturing en vehicles.json voor de instellingen.",
                "Choose the package and project name. Open src/main.cpp for controls and vehicles.json for settings."));
        AddImport("newDashboardGuest", T("Jetpack en dashboard", "Jetpack and dashboard"), scripts, "Survey Jetpack",
            T("Lees in een tweede C++-mod de brandstof van de jetpack uit.", "Read jetpack fuel from a second C++ mod."),
            T("Kies een map. Bouw en activeer eerst de jetpack via de modbibliotheek en open daarna het dashboard.",
                "Choose a folder. Build and enable the jetpack in the mod library first, then open the dashboard."),
            ShortcutTip("Twee .slyn-projecten. Test met F5 of het dashboard de brandstof toont.",
                "Two .slyn projects. Press F5 to test the dashboard fuel display."));

        var dialog = new BeginnerExamplesWindow(this, T, cards.OrderBy(card => card.Category == sourceProjects ? 0 : 1)
            .ThenBy(card => card.Category).ThenBy(card => card.Category == sourceProjects ? "" : card.Title).ToArray(),
            category => (Geometry)FindResource(categoryIcons[category]));
        ConfigureModGallery(dialog);
        return dialog;

        string? MissingInput(BeginnerExample example)
        {
            if (game is null)
                return T("Kies op Start een uitgepakte PAL- of USA-installatie.", "Choose extracted PAL or USA game data on Start.");
            if (example.GameWorld is { } level && !game.Worlds.Any(w => w.Code == level))
                return T($"Level {level} ontbreekt in {GameLabel(game)}.", $"Level {level} is missing in {GameLabel(game)}.");
            if (example.Kind is "ship" or "lighting" or "water" or "missions" or "stock-gadget" && !File.Exists(game.RuntimePath))
                return T("De SafeHouse-runtime ontbreekt. Controleer je installatie op Start.",
                    "SafeHouse runtime missing. Check the installation on Start.");
            if (example.Kind == "textures" && !File.Exists(Path.Combine(game.DataDirectory, "Textures", BeginnerTextureAtlas)))
                return T("Pak de textures voor deze editie uit om de tegelatlas te gebruiken.",
                    "Extract textures for this edition to use the tile atlas.");
            return null;
        }

        void AddImport(string action, string title, string category, string package, string description, string step, string? result = null)
        {
            cards.Add(new ExampleCard(action, $"{title} · C++", category, (Geometry)FindResource("CodeIcon"), "C++ · WASM",
                T("Import uit .sly3mod", "Import from .sly3mod"), $"{category} · C++ · WebAssembly", description, step,
                result ?? ShortcutTip("Bouw de mod met Ctrl+Shift+B. Druk op F5 voor Venetië of kies Testwereld voor de oefenvloer.",
                    "Build with Ctrl+Shift+B. Press F5 for Venice or choose Test World for the practice floor."),
                T($"Alleen het ondersteunde {package}-voorbeeld (.sly3mod, v1 of v3). De SDK levert de broncode. Gebruik een eigen C++-project om zonder pakket te beginnen.",
                    $"Only the supported {package} sample (.sly3mod, v1 or v3). The SDK supplies the source. Choose a standalone C++ project to start without a package."),
                T("Kies pakket…", "Choose package…"), true, null));
        }
    }
}
