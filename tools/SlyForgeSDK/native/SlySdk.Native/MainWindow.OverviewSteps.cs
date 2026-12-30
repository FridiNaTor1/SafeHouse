namespace SlySdk.Native;

internal sealed record OverviewStep(string Title, string Detail, params (string Command, string Label)[] Links);

public partial class MainWindow
{
    // Use the same commands as the workbench, including its confirmation,
    // permission checks and the user's configured playtest shortcut.
    private OverviewStep DescribeOverviewStep(ProjectOverviewInfo state, GuestLevelBudget? budget, string? exportIssue)
    {
        var key = ShortcutKey("playtest");
        var import = ("import", T("GLB importeren…", "Import GLB…"));
        var model = ("blender-studio", T("Nieuw in Blender Studio…", "New in Blender Studio…"));
        var sceneLink = ("scene", T("Scène openen", "Open scene"));
        var game = ("game-settings", T("Speldata kiezen", "Choose game data"));
        var assets = ("assets", T("Modellen bekijken", "Browse models"));
        var worlds = ("worlds", T("Werelden bekijken", "Browse worlds"));
        var lua = ("runtime-lua", HasLuaMod ? T("Runtime.lua openen", "Open Runtime.lua") : T("Lua toevoegen", "Add Lua"));
        var manifest = ("guestManifest", T("Rechten in manifest.json", "Permissions in manifest.json"));

        if (state.ValidationRunning || buildingWorldMod || buildingLuaMod || savingNativeWorld)
            return new(T("Even wachten", "Work in progress"),
                T("De controle of opslag loopt. In het uitvoervenster zie je de voortgang.",
                    "Checking or saving is in progress. Follow the output panel for details."));
        if (playtestRunning || liveTest != null)
            return new(T("Test in uitvoering", "Playtest running"),
                T("Controleer het resultaat in het spel. Sluit het testvenster om opnieuw te testen.",
                    "Inspect the result in the game. Close the test window before starting another test."));
        if (state.Guest && budget is { Count: > 0 } && (!budget.Fits || budget.MissingEditions))
            return new(T("Controleer je levelbestanden", "Check your level files"),
                (exportIssue ?? LevelBudgetAdvice(budget)) + "\n" + LevelBudgetSummary(budget),
                activeInstallation == null ? game : worlds,
                ("guestMain", T("Code openen", "Edit source")));
        if (state.Shader)
            return new(T("Pas het beeld aan", "Tune the image"),
                T($"Open de GLSL-code en wijzig één effect. Vergelijk bij dezelfde camera met {key}. Bewaar je bron naast het pakket.",
                    $"Open the GLSL source and adjust one effect. Compare from the same camera with {key}. Keep your source alongside the package."),
                ("shader-studio", "Shader Studio"), manifest);
        if (state.Guest)
        {
            var code = ("guestMain", T("Code openen", "Edit source") + " · " + state.GuestMain);
            if (budget is { Count: > 0 })
                return new(T("Controleer je levelwijzigingen", "Review your level edits"),
                    LevelBudgetSummary(budget) + "\n" + T($"Test de bewerking met {key} voor je exporteert.",
                        $"Test your edit with {key} before exporting."),
                    activeInstallation == null ? game : worlds, code);
            if (ObjectSamples.Of(project) is { } sample)
                return new(T("Stel je object af", "Tune your object"),
                    T($"Volg de invoer in {state.GuestMain}. Wijzig de beweging van de {sample.PartNl} in src/object_control.cpp en test met {key}.",
                        $"Trace input in {state.GuestMain}. Edit the {sample.Part} in src/object_control.cpp and test with {key}."),
                    code, assets);
            return new(T("Bewerk je code", "Edit your code"),
                T($"Volg de callbacks in {state.GuestMain}. Controleer de rechten. Bouw naar dist of start een aparte test met {key}.",
                    $"Follow the callbacks in {state.GuestMain}. Review permissions. Build to dist or start an isolated test with {key}."),
                code, ("guestApi", "Game API"));
        }
        if (HasDesignedLevel)
            return new(T("Werk je level af", "Finish your level"),
                state.LevelPackage
                    ? T("Plaats een startpunt op begaanbare grond en sla het level op. Controleer de route vóór de export.",
                        "Place a spawn point on walkable ground and save the level. Check the route before exporting.")
                    : T("Dit project bevat ook andere spelwijzigingen. Bekijk hieronder welke onderdelen de gekozen export bevat.",
                        "This project also has other game edits. Check which parts the selected export includes below."),
                ("level-design-edit", T("Levelontwerp openen", "Open Level Design")), sceneLink);
        if (state.VehicleAddon)
            return new(T("Test de besturing", "Test the controls"),
                T("Controleer eerst de wielen en koppelpunten. Probeer daarna de auto op de oefenvloer.",
                    "Check wheels and mounts first. Then try the car on the practice floor."),
                ("vehicle-model", T("Model bewerken", "Edit model")), ("vehicle-settings", T("Rijgedrag", "Handling")));
        if (IsJetpackProject)
            return new(T("Stel je gadget in", "Configure your gadget"),
                T("Wijzig één waarde voor kracht of verbruik. Controleer de toewijzing in het spel.",
                    "Adjust one power or consumption value. Check the assigned control in the game."),
                ("custom-gadgets", T("Instellingen", "Settings")), ("help-gadgets", T("Handleiding", "Guide")));
        if (HasLuaMod)
            return new(T("Bewerk je spelscript", "Edit your game script"),
                T($"Pas scripts/Runtime.lua aan en controleer met {key} of het event afgaat. Losse modellen moet je apart koppelen.",
                    $"Edit scripts/Runtime.lua and use {key} to check the event. Loose models still need a separate binding."),
                lua, ("help-scripts", T("Scripthandleiding", "Scripting guide")));
        if (state.WorldEdits > 0 || state.CategoryId is "world" or "missions" or "lighting" or "water" or "ship" or "replace-model"
            || nativeWorldSession is { Ready: true, RuntimeDirty: true })
            return new(T("Controleer het juiste level", "Check the target level"),
                T("Kies de juiste editie en open de wereld. Bewaar de wijziging in je project en controleer welke wereld hieronder staat.",
                    "Choose the matching edition and open the world. Save the change to your project and check the world listed below."),
                activeInstallation == null ? game : worlds, ("pick-level", T("Level kiezen", "Choose level")));
        if (state.CategoryId == "player-model")
            return new(T("Koppel je model", "Link your model"),
                T("Gebruik een GLB met een compatibel skelet. Controleer de botnamen en de beweging in de geselecteerde editie.",
                    "Use a GLB with a compatible skeleton. Check joint names and motion in your chosen edition."),
                ("player-model", T("Speelbaar model", "Playable model")), import);
        if (state.CategoryId == "stock-gadget")
            return new(T("Vergelijk de waarden", "Compare the settings"),
                T("Kies een bestaand gadget en verander één instelling voor de geselecteerde editie.",
                    "Choose an original gadget and edit one setting for your selected edition."),
                activeInstallation == null ? game : ("stock-gadget", T("Gadget bewerken", "Edit gadget")));
        if (state.CategoryId == "textures" || state.Textures > 0 && state.Models == 0)
            return new(T("Koppel een afbeelding", "Map an image"),
                T("Kies de oorspronkelijke texture en koppel je PNG. Alleen gekoppelde vervangingen gaan mee in het texturepakket.",
                    "Select the original texture and map your PNG. Only mapped replacements go into the texture pack."),
                ("textures", T("Texturen bekijken", "Browse textures")), ("texture-import", T("PNG importeren…", "Import PNG…")));
        if (state.Models > 0 || state.SceneObjects > 0 || state.CategoryId is "model-project" or "material-preview" or "characters")
            return new(T("Bewerk je model", "Edit your model"),
                state.SceneObjects > 0
                    ? T("Open de scène om te plaatsen en te draaien. Voor gebruik in het spel is ook een koppeling nodig.",
                        "Open the scene to position and rotate objects. In-game use also needs a binding.")
                    : T("Selecteer je GLB bij de modellen en voeg het toe aan de scène. De scène blijft in je .slyn-project.",
                        "Select a GLB under Models and add it to the scene. The scene stays in your .slyn project."),
                state.SceneObjects > 0 ? sceneLink : assets, import, model);
        if (state.PlayableChanges)
            return new(T("Controleer je mod", "Check your mod"),
                T("Controleer de pakketinhoud en test de wijziging in de gekozen editie.",
                    "Review the package contents and test the change in the selected edition."),
                ("metadata", T("Projectgegevens", "Project details")), activeInstallation == null ? game : worlds);
        return new(T("Geef je project inhoud", "Add content to your project"),
            T("Importeer een model voor je scène of voeg Lua toe voor een speelbare mod. Voor C++ start je een apart project.",
                "Import a model for your scene or add Lua for a playable mod. C++ starts a separate project."),
            import, model, sceneLink, lua, ("blank-sdk", T("Nieuw C++-project…", "New C++ project…")));
    }
}
