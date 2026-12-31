using System.IO;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace SlySdk.Native;

internal static class GameApiCatalog
{
    internal const string CameraReadExample = """
        sly::camera::View view{};
        if (sly::camera::state(view) == SLY_OK) {
            // Use view.position, view.forward, view.up and view.fovY here.
        }
        """;
    internal const string CameraWriteExample = """
        // Inside sly_mod_update. Release the lease when your effect ends.
        static sly_handle_t cameraLease{};
        if (!cameraLease) sly::camera::acquire(cameraLease);
        if (cameraLease && sly::camera::setFov(cameraLease, 65.f) != SLY_OK) {
            sly::camera::release(cameraLease);
            cameraLease = 0;
        }
        """;

    internal const string UiDrawExample = """
        namespace ui = slyforge::ui;
        static ui::Canvas badge{};
        badge.reset();
        badge.rect(32, 54, 190, 48, 0x10172bed);
        badge.label(44, 62, 166, 15, "Harbor radio");
        badge.bar(44, 86, 166, 5, 65, 0x56e7d7ff);
        if (ui::submit(badge) != SLY_OK) return;
        """;

    internal const string UiInputExample = """
        namespace ui = slyforge::ui;
        static bool open = false;
        static ui::Canvas menu{};
        ui::Input pad{};
        if (ui::input(pad) != SLY_OK || !pad.available || (pad.pressed & ui::Back))
            open = false;
        else if (pad.pressed & ui::Toggle)
            open = !open;
        menu.reset(open);
        if (open) {
            menu.rect(160, 170, 320, 86, 0x10172bf5);
            menu.label(180, 184, 280, 20, "Harbor radio");
            menu.button(180, 218, ui::Back);
            menu.label(218, 220, 180, 14, "Close");
        } else {
            menu.rect(32, 54, 166, 36, 0x10172bed);
            menu.button(40, 62, ui::LeftStick);
            menu.label(76, 64, 14, 14, "+");
            menu.button(90, 62, ui::Previous);
            menu.label(130, 64, 62, 14, "Menu");
        }
        if (ui::submit(menu) != SLY_OK) open = false;
        """;

    internal const string PanelExample = """
        if (in.header.phase == slyforge::behavior::Presentation) {
            slyforge::behavior::PanelResult panel{in.header};
            panel.bar(462, 411, 118, 5, 75, 0x78cd91ff);
            sly_mod_submit_frame(&panel, sizeof panel);
            return;
        }
        """;

    internal const string GarageExample = """
        if (in.header.phase == Register) {
            VehicleResult reg{in.header};
            reg.action = AddToMenu;
            if (supportsGarage(in)) reg.action |= DefineGarage;
            sly_mod_submit_frame(&reg, sizeof reg);
            return;
        }
        if (in.header.phase == GarageProfile) {
            auto card = garage::car(in.header, "Cars", "Harbor Taxi", 0x62d1eaff, 0xf0af32ff);
            sly_mod_submit_frame(&card, sizeof card);
            return;
        }
        """;

    internal const string MenuExample = """
        if (in.header.phase == slyforge::behavior::MenuLayout) {
            slyforge::behavior::MenuResult menu{in.header};
            if (!(in.flags & slyforge::behavior::Driving))
                menu.add(slyforge::behavior::Place, "Spawn");
            sly_mod_submit_frame(&menu, sizeof menu);
            return;
        }
        """;

    internal enum Language { Lua, Json, Cpp, Guest, Dev, Cli, Planned, Library }

    internal sealed record Entry(Language Area, string Name, string Signature, string Usage, string Source,
        string Example = "", string Details = "", string? Anchor = null, bool RuntimeSample = false,
        string Abi = "", string Permission = "", bool Callback = false, string? Alias = null, string? Provider = null,
        string? HeaderText = null, string? SdkHeader = null)
    {
        public string Label => Area == Language.Guest ? $"{Name}  \u00b7  {Provider ?? (Callback ? "callback" : "API")}" : $"{Name}  ·  {DisplayLanguage(Area)}";

        public string Subtitle => Provider ?? Alias ?? (Area == Language.Library ? Source :
            Area == Language.Guest && Permission.Length > 0 ? Permission : DisplayLanguage(Area));

        internal bool Matches(string query) => query.Split((char[]?)null, StringSplitOptions.RemoveEmptyEntries)
            .All(word => $"{Label}\n{Alias}\n{Permission}\n{Abi}\n{DisplayLanguage(Area)}\n{Signature}\n{Usage}\n{Source}\n{SdkHeader}\n{Details}\n{Example}".Contains(word, StringComparison.OrdinalIgnoreCase)
                || HeaderText?.Contains(word, StringComparison.OrdinalIgnoreCase) == true);
    }

    // Early behavior.2 projects keep a private header from before Register
    // and Presentation. They can still use the raw frame imports.
    internal static bool SupportsTypedFrames(ProjectArchive project) =>
        GuestBehavior.Extended(project) && project.Entries.ContainsKey("include/behavior.h")
        && project.ReadText("include/behavior.h").Contains("#define SLY_BEHAVIOR_PANEL 1", StringComparison.Ordinal);

    internal static bool IsPoseHelper(string name) =>
        name is "supportsParts" or "PartLayout::add" or "PoseResult::add" or "PoseResult::hinge" or "PoseResult::move";

    // Some behavior.2 headers support Register but predate Presentation and frames.h.
    internal static bool SupportsPartPoses(ProjectArchive project)
    {
        if (!GuestBehavior.Extended(project) || !project.Entries.ContainsKey("include/behavior.h")) return false;
        var header = project.ReadText("include/behavior.h");
        return header.Contains("#define SLY_BEHAVIOR_V2 1", StringComparison.Ordinal)
            && header.Contains("AddToMenu", StringComparison.Ordinal)
            && System.Text.RegularExpressions.Regex.IsMatch(header, @"\bRegister\s*=\s*10\b");
    }

    // Read the in-memory manifest, including unsaved edits. A request is not a runtime grant.
    internal static Entry[] ForMod(ProjectArchive project, Entry[] catalog, bool english)
    {
        if (!GuestWorkspace.IsGuest(project)) return [];
        var text = project.ReadText(GuestWorkspace.Manifest);
        if (text.Length > 16384) return [];
        try
        {
            var doc = JsonNode.Parse(text, documentOptions: new JsonDocumentOptions { MaxDepth = 6 })?.AsObject();
            var id = project.Manifest["id"]?.ToString();
            var kind = GuestBehavior.Kind(project);
            if (doc is null || id is null || doc["id"]?.GetValue<string>() != id
                || !JsonNode.DeepEquals(doc["runtime"], GuestBehavior.Runtime(kind, id, GuestBehavior.Extended(project)))) return [];
            string abi = doc["runtime"]!["abi"]!.GetValue<string>();
            var permissions = GuestLibrary.ReadPermissions(doc);
            var results = new List<Entry>();
            bool typed = SupportsTypedFrames(project);
            bool registration = SupportsPartPoses(project);
            var available = catalog.Where(x => x.Area == Language.Guest && (x.Abi == "command.1" || Alternatives(x.Abi).Contains(abi))).ToArray();
            // The project view links an import to its C++ wrapper. Keep both records in the full reference.
            var wrappers = available.Where(x => x.Name.StartsWith("sly_", StringComparison.Ordinal) && x.Alias?.StartsWith("sly::", StringComparison.Ordinal) == true)
                .Select(x => (Name: x.Alias![5..], x.Permission)).ToHashSet();
            foreach (var item in available)
            {
                // The command table extends each WASM project. Its version describes the
                // command protocol, while runtime.abi describes the project's callbacks.
                if (item.Abi == "command.1" || item.Source.EndsWith("/document.h", StringComparison.Ordinal))
                {
                    var grants = item.Name == "sly_mod_command" ? new[] { "runtime.basic" }
                        : item.Permission.Split(',', StringSplitOptions.TrimEntries);
                    if (grants.All(permissions.Contains))
                        results.Add(item);
                    continue;
                }
                if (wrappers.Contains((item.Name, item.Permission))) continue;
                if (!typed && item.Name is "behavior::readFrame" or "behavior::submitFrame" or "supportsObject" or "supportsDeck") continue;
                if (!registration && item.Name is "supportsMotion" or "supportsObject" or "supportsDeck" or "StyleResult::polygon") continue;
                if (!typed && (item.Name.StartsWith("PanelResult::", StringComparison.Ordinal)
                    || item.Name.StartsWith("Readout::", StringComparison.Ordinal))) continue;
                // The first behavior.2 header also predates Placement and the garage flags.
                if (!registration && (IsPoseHelper(item.Name) || item.Name.StartsWith("vehicle::", StringComparison.Ordinal)
                    || item.Permission == GuestLibrary.MenuPermission)) continue;
                if ((item.Name is "setApproach" or "vehicle::approach") && !project.ReadText("include/behavior.h")
                    .Contains("#define SLY_VEHICLE_APPROACH 1", StringComparison.Ordinal)) continue;
                foreach (var grant in permissions)
                {
                    const string call = "services.call.";
                    string? provider = grant.StartsWith(call, StringComparison.Ordinal) ? grant[call.Length..] : null;
                    string required = provider is null ? grant : call + "<id>";
                    if (!Alternatives(item.Permission).Contains(required)) continue;
                    var record = abi=="behavior.2" ? (kind=="coupe" ? "Vehicle" : "Ability") : (kind=="coupe" ? "Coupe" : "Jetpack");
                    string example = item.Name switch
                    {
                        "sly_mod_event" when permissions.Contains("hud.write") => item.Example.Replace(
                            "// Initialize your local world state.", "sly::hud::message(\"World ready\");", StringComparison.Ordinal),
                        "sly_camera_get_state" => CameraReadExample,
                        "sly_camera_set_fov" => CameraWriteExample,
                        "sly_player_get_entity" => PlayerExample,
                        "sly_entity_get_position" when permissions.Contains("player.read") => PositionExample,
                        "sly_entity_get_position" => T("// Gebruik een geldige verwijzing in entity.", "// Supply a valid handle in entity.")
                            + "\n" + ReadPosition,
                        "behavior::readFrame" => $"using namespace slyforge::behavior;\n{record}Frame frame{{}};\n"
                            + "if (readFrame(frame) != SLY_OK) return;",
                        "behavior::submitFrame" => "using namespace slyforge::behavior;\n" + (kind == "coupe"
                            ? "if (frame.header.phase == Placement) {\n    VehicleResult result{frame.header};\n"
                              + "    result.action = Ahead;\n    result.clearanceCm = 115.f;\n"
                            : "if (frame.header.phase == Eligibility) {\n    AbilityResult result{frame.header};\n"
                              + "    result.actions = frame.fuel > 0 && !frame.overheated ? GadgetAllow : 0;\n")
                            + "    if (submitFrame(result) != SLY_OK) return;\n    return;\n}",
                        "sly_mod_read_frame" => $"using namespace slyforge::behavior;\n{record}Frame frame{{}};\n"
                            + $"if (sly_mod_read_frame(&frame, sizeof frame) != SLY_OK\n    || frame.header.kind != {record}) return;",
                        "sly_mod_submit_frame" => $"using namespace slyforge::behavior;\n{record}Result result{{frame.header}};\n"
                            + T("// Vul het resultaat voor frame.header.phase in.", "// Fill in the result for frame.header.phase.")
                            + "\nif (sly_mod_submit_frame(&result, sizeof result) != SLY_OK) return;",
                        "sly_mod_call" when provider != null => GuestDependenciesWindow.CallerCode(provider)
                            + "\nif (status != SLY_OK) return;",
                        _ => item.Example
                    };
                    if (item.Name == "sly_mod_submit_frame" && permissions.Contains(GuestLibrary.PanelPermission))
                        example = T("// Voeg bovenaan toe", "// Include at file scope") + " #include <sly/panel.h>\n"
                            + PanelExample.Replace("in.header", "frame.header", StringComparison.Ordinal) + "\n" + example;
                    if (item.Name == "sly_mod_submit_frame" && permissions.Contains(GuestLibrary.MenuPermission))
                        example = T("// Voeg na behavior.h toe", "// Include after behavior.h") + " #include <sly/menu.h>\n"
                            + MenuExample.Replace("in.", "frame.", StringComparison.Ordinal) + "\n" + example;
                    string role = item.Callback ? T("Callback van het spel", "Game callback") : T("Aanroep vanuit je mod", "Call from your mod");
                    var alias = item.Alias == null ? "" : $"  \u00b7  {item.Alias}";
                    var detail = item.Name switch
                    {
                        "sly_mod_read_frame" => T($"Lees eenmaal per update. Gebruik {record}Frame uit include/behavior.h.",
                            $"Read once per update. Use {record}Frame from include/behavior.h."),
                        "sly_mod_submit_frame" when permissions.Contains(GuestLibrary.PanelPermission) =>
                            T($"Gebruik PanelResult uit <sly/panel.h> voor Presentation en {record}Result voor de spelregels. Binnen 640 x 448 blijven x en y tussen 12 en 628 en 12 en 436. Wijzig de balk van 0 tot 100%.",
                              $"Use PanelResult from <sly/panel.h> for Presentation and {record}Result for gameplay. Keep drawings inside x 12 to 628 and y 12 to 436 on the 640 x 448 canvas. Bars take 0 to 100%."),
                        "sly_mod_submit_frame" => T($"Gebruik {record}Result uit include/behavior.h. Vul alleen de velden voor de huidige fase in.",
                            $"Use {record}Result from include/behavior.h. Fill only the fields for this phase."),
                        "sly_mod_service" => T("De service kan zelf geen andere service of hostfunctie aanroepen.",
                            "The service cannot call another service or host function."),
                        "sly_mod_call" => T("Maximaal 8 verzoeken per mod per simulatietick. De aanbieder moet services.provide aanvragen.",
                            "At most eight requests per mod per simulation tick. The provider must request services.provide."),
                        _ => item.Details.Replace(item.Permission + " \u00b7 ", "", StringComparison.Ordinal)
                    };
                    if (item.Name == "supportsMotion" && grant == "behavior.ability")
                        example = example.Replace("out.action", "out.actions", StringComparison.Ordinal);
                    if (item.Name == "gadget::state" && !permissions.Contains("hud.write"))
                        example = example.Split("if (s.heldMask)", StringSplitOptions.None)[0].TrimEnd();
                    if (example.Contains("submitFrame(", StringComparison.Ordinal) && item.Name != "behavior::submitFrame")
                    {
                        if (typed)
                            detail = T("Neem <sly/frames.h> op na behavior.h.", "Include <sly/frames.h> after behavior.h.") + "\n" + detail;
                        else
                            example = System.Text.RegularExpressions.Regex.Replace(example, @"\bsubmitFrame\((\w+)\)", "sly_mod_submit_frame(&$1, sizeof $1)");
                    }
                    if (IsPoseHelper(item.Name))
                    {
                        bool car = grant == "behavior.vehicle";
                        var header = car ? "model_body.hpp" : "model_attachment.hpp";
                        var model = car ? "body.glb" : "attachment.glb";
                        if (!car)
                        {
                            example = example.Replace("out.action", "out.actions", StringComparison.Ordinal)
                                .Replace("model_body::node_rear_deck", "model_attachment::node_jetpack_caps", StringComparison.Ordinal)
                                .Replace("{0.f, .8f, -1.02f}", "{0.f, 0.f, 0.f}", StringComparison.Ordinal)
                                .Replace("{1.f, 0.f, 0.f}", "{1.f, 1.f, 0.f}", StringComparison.Ordinal);
                        }
                        if (typed)
                        {
                            example = example.Replace("sly_mod_submit_frame(&layout, sizeof layout)", "submitFrame(layout)", StringComparison.Ordinal)
                                .Replace("sly_mod_submit_frame(&pose, sizeof pose)", "submitFrame(pose)", StringComparison.Ordinal);
                            detail = T("Gebruik <sly/frames.h> voor submitFrame.", "Use <sly/frames.h> for submitFrame.") + "\n" + detail;
                        }
                        if (item.Name != "supportsParts")
                        {
                            detail = T($"Genereer {header} uit {model} in Project. Neem de header op en kies je eigen mesh. Voeg dit blok toe na het lezen van in.",
                                $"Use Project to generate {header} from {model}. Include it and select your own mesh. Put this block after reading in.") + "\n" + detail;
                        }
                    }
                    if (item.Name == "sly_mod_submit_frame" && permissions.Contains(GuestLibrary.MenuPermission))
                        detail = T("Met ui.menu stel je acties in via MenuLayout en MenuResult uit <sly/menu.h>. Gebruik garage::car uit <sly/garage.h> voor de naam, categorie en het icoon tijdens GarageProfile.",
                            "With ui.menu, choose actions in MenuLayout using MenuResult from <sly/menu.h>. Use garage::car from <sly/garage.h> for the name, category and icon during GarageProfile.") + "\n" + detail;
                    if (item.Name == "sly_mod_submit_frame" && registration && grant == "behavior.ability")
                        detail = T("Gebruik <sly/style.h> voor je icoon en deeltjeseffect. Vraag bij Register met SupportsStyle de optie DefineStyle aan. Geef bij Appearance een StyleResult terug.",
                            "Include <sly/style.h> for your icon and particle trail. If Register advertises SupportsStyle, add DefineStyle to the selected slot. Reply to Appearance with StyleResult.") + "\n" + detail;
                    if (item.Name == "sly_mod_submit_frame" && registration)
                    {
                        bool car = grant == "behavior.vehicle";
                        detail += "\n" + T("Vraag DefineParts aan via supportsParts(in). Antwoord met PartLayout voor ModelLayout en PoseResult voor ModelPose.",
                            "Request DefineParts through supportsParts(in). Reply with PartLayout for ModelLayout and PoseResult for ModelPose.");
                        detail += "\n" + T("Vraag bij Register de optie DefineMotion aan als supportsMotion(frame) waar is. Geef bij MotionProfile een MotionResult terug.",
                            "In Register, add DefineMotion to an accepted slot if supportsMotion(frame) is true. Reply to MotionProfile with MotionResult.");
                        example = T("// Voeg na behavior.h toe", "// Include after behavior.h") + " #include <sly/motion.h>\n"
                            + "using namespace slyforge::behavior;\nif (frame.header.phase == MotionProfile) {\n    MotionResult motion{frame.header};\n"
                            + (car ? "    motion.pitchDeltaDegrees = 5.f;\n    motion.distanceMultiplier = 1.1f;\n    motion.openSeconds = .65f;\n    motion.closeSeconds = .45f;\n    motion.swing = .9f;\n"
                                   : "    motion.lowerCm = -45.f;\n    motion.upperCm = 130.f;\n    motion.followSeconds = .12f;\n")
                            + "    sly_mod_submit_frame(&motion, sizeof motion);\n    return;\n}\n" + example;
                    }
                    results.Add(item with
                    {
                        Permission = grant, Provider = provider, Abi = abi, Example = example,
                        Source = $"{role}{alias}  \u00b7  ABI {abi}  \u00b7  {grant}",
                        Usage = english ? item.Usage : DutchUsage(item.Name) ?? item.Usage,
                        Details = detail
                    });
                }
            }
            return results.ToArray();
        }
        catch (Exception issue) when (issue is InvalidDataException or JsonException or InvalidOperationException or ArgumentException)
        {
            return [];
        }

        string T(string nl, string en) => english ? en : nl;
        static string[] Alternatives(string field) => field.Split('/', StringSplitOptions.TrimEntries);
    }

    internal const string PlayerExample = "sly_handle_t entity{};\nif (sly::player::entity(entity) != SLY_OK) return;";
    private const string ReadPosition = "sly_vec3_t position{};\nif (sly::entity::position(entity, position) != SLY_OK) return;";
    internal const string PositionExample = PlayerExample + "\n" + ReadPosition;

    private static string? DutchLimit(string name) => name switch
    {
        "level.enter" => "Begin te voet buiten de zones, met vrije besturing en geldige ondergrond. De game controleert de landing en aanvaardt per frame de eerste geslaagde verplaatsing.",
        "command.getResult" => "Eén openstaande schrijfopdracht per mod. Alleen de laatste acht resultaten in deze wereld blijven beschikbaar. SLY_E_NOT_READY betekent dat je moet wachten.",
        "sly_mod_command" => "Maximaal 1024 bytes per richting. De host controleert de rechten per opdracht en laat de uitvoer bij een fout ongemoeid.",
        "sly_mod_read_frame" => "Eén geslaagde leesactie per update. AbilityFrame 64 bytes, VehicleFrame 76 en ObjectFrame 60. ABI 1 gebruikt JetpackFrame of CoupeFrame. Bij verkeerde grootte (-3) blijft het frame beschikbaar. Een tweede of geweigerde leesactie geeft -2.",
        "vehicle::knockOutGuard" => "Vereist Driving zonder Parked, positieve gezondheid en een positieve eindige schadefactor. Haal minKmh en overschrijd de ingestelde niet-negatieve botsingsdrempel. Oudere hosts bieden deze optie niet.",
        "hud::message" => "Maximaal 48 afdrukbare ASCII-bytes zonder afsluitende nul. Ongeldige tekst geeft SLY_E_INVALID_ARGUMENT. Een andere eigenaar geeft SLY_E_CONFLICT.",
        "behavior::readFrame" => "Eén keer per update. Een verkeerd frametype geeft -3. Opnieuw lezen of ontbrekende rechten geeft -2.",
        "behavior::submitFrame" => "Eén antwoord per gelezen frame. Gebruik de oorspronkelijke header. Verkeerd type of verkeerde fase geeft -3, een tweede antwoord geeft -2. De host controleert ook alle waarden.",
        "supportsParts" => "Alleen tijdens Register in behavior.2 met ondersteuning voor onderdelen. Oudere runtimes slaan ModelLayout en ModelPose over.",
        "PartLayout::add" => "Voeg 1 tot 32 unieke knopen met een zichtbare mesh toe. Dubbele knopen, een volle lijst of een index boven 2147483647 geven false. Start de wereld opnieuw als je de lijst wijzigt.",
        "PoseResult::add" => "Eén beweging per aangemelde knoop. Alleen eindige waarden. Per component maximaal ±1000 voor draaipunt en as, ±100 m voor verplaatsing, hoek ±3600°. Bij een draaiing moet de gekwadrateerde aslengte minstens 1e-10 zijn. De host controleert deze grenzen.",
        "PoseResult::hinge" => "Dezelfde grenzen als PoseResult::add. Gebruik de as in modelruimte. Meerdere knopen mogen hetzelfde draaipunt delen. Botsingen, fysica en skeletgewichten blijven gelijk.",
        "PoseResult::move" => "Maximaal ±100 m per component. Gebruik een knoop één keer. Laat hem weg om de verschuiving te wissen. Combineer draaien en verplaatsen met add of hinge.",
        "vehicle::placement" => "Sites biedt None, Front, Left, Right, FrontLeft, FrontRight, Sides en All. Houd 75–600 cm vrij. Bij ongeldige invoer blijft out ongewijzigd.",
        "vehicle::interaction" => "Alleen tijdens Interaction. Afstand en hoogte zijn elk 0–300 cm. Instappen vereist positieve gezondheid. De game bewaakt de besturing en controleert de vloer.",
        "vehicle::approach" => "Vereist Parked, AllowDoor en SupportsApproach. Bereik 5–150 cm, snelheid 0,1–1 en duur 0,2–5 seconden. Als aanpassen niet kan, blijft out ongewijzigd.",
        "vehicle::water" => "Zinken vereist SinkEnabled en voldoende diepte. Duur 0,1–5 seconden en snelheid 1–500 cm/s. KeepGoing voegt geen drijfvermogen toe.",
        "sly_ui_input" or "ui::input" => "Lees eenmaal per frame binnen sly_mod_update. Input gebruikt 16 bytes. Vraag ui.draw en daarna ui.input aan. Controleer available voor je toetsen verwerkt.",
        "sly_ui_submit" or "ui::submit" => "Verstuur eenmaal per frame binnen sly_mod_update. Canvas gebruikt 2440 bytes. Een interactief menu vereist ui.input en beschikbare invoer in hetzelfde frame.",
        "ui::valid" or "ui::Canvas::reset" => "Maximaal 32 items. Een interactief menu vereist ui.input en minstens één item. Een leeg canvas met modal op 0 wist je tekening.",
        "ui::Canvas::bar" => "Percentage 0–100. Blijf binnen 640 × 448 en gebruik 0xRRGGBBAA met zichtbare dekking.",
        "ui::Canvas::label" => "Gebruik 1–47 afdrukbare ASCII-tekens zonder &. Tekstgrootte 8–32. Blijf binnen 640 × 448.",
        "ui::Canvas::button" => "Gebruik Confirm, Back, Previous, Next of LeftStick. LeftStick is enkel een symbool. Het symbool neemt 36 × 20 pixels in binnen 640 × 448.",
        "ui::Canvas::add" or "ui::Canvas::rect" => "Maximaal 32 items binnen 640 × 448. Gebruik 0xRRGGBBAA met zichtbare dekking. Een ongeldige toevoeging verandert niets.",
        "sly_camera_get_state" => "40 schrijfbare bytes. Wacht bij SLY_E_NOT_READY op een geldige camera.",
        "sly_camera_set_view" => "Gebruik eindige coördinaten tot 1.000.000 cm per as. De kijkrichting en bovenkant mogen niet evenwijdig zijn.",
        "sly_camera_set_fov" => "De verticale beeldhoek moet tussen 20 en 110 graden liggen.",
        "sly_camera_acquire" => "Eén eigenaar tegelijk. SLY_E_CONFLICT betekent dat een andere mod of de editor de camera gebruikt.",
        "sly_camera_release" => "De verwijzing vervalt ook bij een wereldwissel of herladen van de mod.",
        "supportsGarage" => "Alleen voor behavior.2 met ui.menu. Vraag DefineGarage eenmaal aan als je de registratie accepteert.",
        "garage::icon" => "Wijzigt alleen het menu-icoon. Gebruik 1–31 UTF-8-bytes voor de categorie en 1–47 voor de naam. Vermijd &, stuurtekens en spaties aan de randen. Gebruik zichtbare kleuren in 0xRRGGBBAA.",
        "garage::car" => "Gebruik gewone UTF-8-tekst voor de categorie (1–31 bytes) en de naam (1–47 bytes). Vermijd &, stuurtekens en spaties aan de randen. Gebruik 0xRRGGBBAA met zichtbare kleuren. De categorie bepaalt alleen de indeling van het menu.",
        "GarageResult::polygon" => "Teken 1–20 lagen van 3–7 punten. Meet vanaf het midden met x van -36 tot 36 naar rechts en y van -34 tot 34 naar onder. Gebruik 0xRRGGBBAA met zichtbare kleuren. Bij te veel lagen of ongeldige invoer krijg je false.",
        "setApproach" => "Afstand 5–150 cm, snelheid 0,1–1 en tijd 0,2–5 seconden. Houd rekening met de botsingsgrens van het voertuig.",
        "sly_runtime_log" => "Maximaal vier regels per 60 hostframes. Gebruik 1 tot 160 afdrukbare ASCII-tekens.",
        "sly_entity_get_state" => "Vereist player.read en entity.read. Vraag de speler opnieuw op na het in- of uitstappen.",
        "sly_runtime_get_api_version" => "Reserveer vier schrijfbare bytes.",
        "sly_hud_set_message" => "Ongeldige tekst geeft -3 terug en te lange tekst -6.",
        "sly_world_get_current" => "Reserveer acht schrijfbare bytes. Toegang geweigerd geeft -2 terug.",
        "sly_player_get_entity" => "Gebruik het resultaat alleen als de status SLY_OK is. Vraag de speler opnieuw op na een wissel.",
        "sly_entity_get_position" => "Gebruik een geldige verwijzing. Om de speler op te vragen is ook player.read nodig.",
        "sly_mod_init" => "Een foutcode stopt het activeren.",
        "sly_mod_update" => "Maximaal 100.000 instructies per callback en 128 hostverzoeken per mod per simulatietick. Bewaar geen verwijzingen naar invoergegevens na deze callback.",
        "sly_mod_event" => "100000 instructies per melding. Bij het afsluiten zijn hostaanroepen uitgeschakeld.",
        "sly_mod_shutdown" => "Hostaanroepen zijn uitgeschakeld. Bij een crash is deze callback niet gegarandeerd.",
        _ => null
    };

    private static string? DutchUsage(string name) => name switch
    {
        "world.getZone" => "De geladen zone op een bepaalde positie vinden.",
        "level.register" => "Een voorbereid eigen level controleren en registreren.",
        "level.enter" => "Een level betreden via een gekozen startpunt.",
        "level.loadZone" => "Een zone op de achtergrond laten laden.",
        "level.unloadZone" => "Een ongebruikte zone vrijgeven zodra alle afhankelijke objecten losgekoppeld zijn.",
        "level.usePortal" => "Via een toegestaan portaal naar de bestemming gaan.",
        "level.setCheckpoint" => "De voortgang van de mod bij een geldig startpunt vastleggen.",
        "level.exit" => "Het level verlaten en de bijbehorende middelen vrijgeven.",
        "entity.setPosition" => "Een object verplaatsen met controle op botsingen.",
        "entity.setTransform" => "Positie, rotatie en schaal gecontroleerd aanpassen.",
        "entity.spawn" => "Een object plaatsen uit een vooraf gedefinieerd sjabloon.",
        "entity.despawn" => "Een eigen object verwijderen en de koppelingen ongeldig maken.",
        "entity.attach" => "Een object aan een gewricht of bevestigingspunt koppelen.",
        "entity.detach" => "Een object losmaken met behoud van zijn positie en oriëntatie in de wereld.",
        "player.teleport" => "De speler naar een veilig startpunt verplaatsen.",
        "camera.acquire" => "Tijdelijk een vrije of volgende camera besturen.",
        "camera.setView" => "Positie, oriëntatie en beeldhoek van de camera samen instellen.",
        "camera::release" => "De besturing aan de game teruggeven.",
        "input.getAction" => "De status van een toegewezen knop of as uitlezen.",
        "input.getGlyph" => "Het juiste knoppictogram voor het actieve apparaat opvragen.",
        "assets.resolve" => "Een toegestane bron opzoeken op basis van ID en type.",
        "assets.getInfo" => "Afmetingen, begrenzing en laadstatus opvragen.",
        "assets.request" => "Een bron van de mod gecontroleerd laten laden.",
        "assets.release" => "De eigen verwijzing naar een bron vrijgeven.",
        "mesh.bind" => "Een voorbereid statisch model aan een object koppelen.",
        "mesh.setLod" => "Instellen wanneer het model van detailniveau wisselt.",
        "mesh.setPartPose" => "Een onderdeel zoals een wiel of scharnier rond zijn draaipunt bewegen.",
        "texture.override" => "Een afbeelding tijdelijk vervangen door een geschikte textuur.",
        "texture.release" => "De eerdere textuur herstellen.",
        "terrain.applyPatch" => "Hoogte en lagen van een terreintegel aanpassen en afhankelijke gegevens bijwerken.",
        "physics.raycast" => "Met een straal het eerste geraakte object of oppervlak vinden.",
        "physics.overlap" => "Bepalen welke objecten een vorm overlappen.",
        "physics.sweep" => "Testen of een vorm tussen twee posities ergens tegenaan botst.",
        "physics.bindCollider" => "Een voorbereide botsingsvorm aan een eigen object koppelen.",
        "physics.applyImpulse" => "Een begrensde impuls aan een object geven.",
        "navigation.findPath" => "Een route door begaanbaar gebied berekenen.",
        "animation.listClips" => "Compatibele animaties en hun categorieën opvragen.",
        "animation.getJoint" => "Een gewricht op naam vinden.",
        "animation.getPose" => "De actuele positie en oriëntatie van een gewricht uitlezen.",
        "animation.bindRig" => "Een compatibel skelet met huidvervorming aan een object koppelen.",
        "animation.play" => "Geleidelijk naar een animatie overgaan.",
        "animation.setState" => "Een overgang in het animatiesysteem aanvragen.",
        "animation.stop" => "Een animatie geleidelijk stoppen.",
        "material.get" => "Texturen en materiaaleigenschappen uitlezen.",
        "material.create" => "Een materiaal aanmaken binnen het beschikbare grafische geheugen.",
        "material.setFactors" => "Kleur, metaalgehalte en ruwheid aanpassen.",
        "material.setRoughness" => "De ruwheid tussen 0 en 1 instellen.",
        "material.setTexture" => "Een textuur koppelen aan een materiaalkanaal.",
        "material.bindToMesh" => "Tijdelijk een materiaal op een deel van een model toepassen.",
        "material.release" => "Een materiaal na de laatste tekenopdracht vrijgeven.",
        "render.getCapabilities" => "Ondersteunde beeldfuncties, kleuropties en limieten opvragen.",
        "render.setEffect" => "Een toegestaan beeldfilter aanpassen.",
        "render.setWeather" => "Geleidelijk naar een ander weertype overgaan.",
        "render.setEnvironment" => "Omgevingslicht, reflecties en atmosfeer instellen.",
        "render.setTime" => "Het uur van de dag instellen voor de dagcyclus van de mod.",
        "render.setFog" => "Mistkleur en dichtheid aanpassen.",
        "render.setSky" => "Een vooraf opgegeven hemel selecteren.",
        "light.create" => "Een lichtbron zoals een koplamp aanmaken.",
        "light.update" => "De lichtbron binnen de toegestane grenzen aanpassen.",
        "light.release" => "Een eigen lichtbron verwijderen.",
        "shader.validate" => "Een shadergrafiek controleren voor de gekozen renderer.",
        "shader.installPass" => "Een goedgekeurde renderstap installeren met expliciete toestemming.",
        "shader.releasePass" => "Een renderstap verwijderen en de vorige instellingen herstellen.",
        "water.setParameters" => "Golven, reflecties en schuim van een eigen wateroppervlak regelen.",
        "water.getDepth" => "De waterdiepte op een positie meten.",
        "vfx.spawn" => "Een vooraf gedefinieerd deeltjeseffect starten.",
        "vfx.update" => "De instellingen van het effect bijwerken.",
        "vfx.stop" => "De uitstoot stoppen en tijdelijke middelen vrijgeven.",
        "gadget.register" => "Een gadget toevoegen aan de inventaris van het actieve personage.",
        "gadget.equip" => "Een gadget aan een knopslot toewijzen.",
        "gadget.setEnabled" => "Een gadget aan- of uitzetten met behoud van de knoptoewijzing.",
        "gadget.unregister" => "Een gadget verwijderen en de eerdere slotindeling herstellen.",
        "vehicle.spawn" => "Een voertuig op een geschikt oppervlak plaatsen.",
        "vehicle.enter" => "Een personage via de instapinteractie op een vrije stoel laten plaatsnemen.",
        "vehicle.drive" => "Gas, rem en stuurstand doorgeven.",
        "vehicle.exit" => "Een veilige uitstapplaats zoeken en de besturing vrijgeven.",
        "vehicle.despawn" => "De inzittenden loskoppelen en het voertuig verwijderen.",
        "vehicle.getState" => "Snelheid, contacten, bezetting en resterende duurzaamheid opvragen.",
        "interaction.register" => "Een interactie met het juiste knoppictogram aanmaken.",
        "interaction.remove" => "Een interactiemelding verwijderen en de invoer vrijgeven.",
        "damage.apply" => "Schade aanvragen volgens de spelregels voor het doelwit en de missie.",
        "ai.setGoal" => "Een personage een doel geven.",
        "ai.followPath" => "Een personage een geschikte route laten volgen.",
        "mission.start" => "Een toegestane missie starten.",
        "mission.setTask" => "Een taak binnen de missie van toestand laten veranderen.",
        "mission.complete" => "Een missie afsluiten en het resultaat bewaren.",
        "mission.abort" => "Een missie afbreken en de eerdere besturing herstellen.",
        "save.read" => "Een waarde uit de eigen opslag van de mod lezen.",
        "save.write" => "Gegevens apart van het originele opslagbestand bewaren.",
        "save.remove" => "Een eigen opgeslagen waarde wissen.",
        "audio.play" => "Een geluidsfragment starten, eventueel in een lus.",
        "audio.setEmitter" => "De geluidsbron in de wereld plaatsen en het bereik instellen.",
        "audio.setGain" => "Het volume van een geluidskanaal regelen.",
        "audio.stop" => "Een geluid laten uitfaden en stoppen.",
        "language.getCurrent" => "De actieve taal van SafeHouse uitlezen.",
        "language.resolve" => "Vertaalde tekst opvragen met een terugvaltaal.",
        "dialogue.start" => "Een vertaald gesprek starten.",
        "dialogue.choose" => "Een beschikbare gesprekstak kiezen.",
        "dialogue.close" => "Het gesprek sluiten en camera en besturing herstellen.",
        "timeline.play" => "Animatie, camera en geluid synchroon afspelen.",
        "timeline.seek" => "Naar een tijdstip springen en de scène daar herstellen.",
        "timeline.skip" => "Een scène overslaan en de bijbehorende gebeurtenissen afhandelen.",
        "timeline.stop" => "Het afspelen stoppen en de vorige scène herstellen.",
        "ui.show" => "Een vooraf ontworpen HUD of menu tonen.",
        "ui.setText" => "De tekst van een element via een vertaalsleutel wijzigen.",
        "ui.setValue" => "Een teller of meter bijwerken.",
        "ui.focus" => "De invoerfocus aan een bedieningselement geven.",
        "ui.hide" => "Een scherm verbergen en de invoerfocus teruggeven.",
        "debug.attach" => "Verbinding maken met een geactiveerde debugsessie.",
        "debug.setBreakpoint" => "Een onderbrekingspunt op een bronregel instellen.",
        "debug.pause" => "De mod op een veilig punt pauzeren.",
        "debug.step" => "Eén stap in de broncode uitvoeren.",
        "debug.inspect" => "Zichtbare variabelen van het gepauzeerde programma bekijken.",
        "debug.resume" => "De uitvoering hervatten.",
        "debug.detach" => "De debugger loskoppelen en onderbrekingspunten wissen.",
        "profile.capture" => "CPU-tijd, uitvoeringstijd van de mod en waar beschikbaar GPU-tijd meten.",
        "package.validate" => "Manifest, module, afhankelijkheden en bestanden controleren.",
        "package.install" => "Een goedgekeurd pakket als één bewerking installeren.",
        "package.enable" => "Een compatibele mod activeren.",
        "package.disable" => "Machtigingen intrekken en gebruikte middelen vrijgeven.",
        "package.rollback" => "De vorige compatibele pakketversie herstellen.",
        "package.remove" => "De mod verwijderen met behoud van de eigen opgeslagen gegevens.",
        "command.getResult" => "De eindstatus van een eerder aangevraagde bewerking opvragen.",
        "guest.onEvent" => "Je mod abonneren op spelgebeurtenissen naast het laden en verlaten van de wereld.",
        "supportsObject" => "Controleer tijdens Register of dit voertuig een vrij lucht- of waterobject in de testwereld mag zijn. Lees ObjectFrame eerst en probeer VehicleFrame alleen bij fout -3.",
        "supportsDeck" => "Vraag DefineDeck alleen aan bij een waterobject met een beloopbaar dek. Beantwoord ObjectControl dan met DeckResult en zet de oorspronkelijke header in motion.header.",
        "supportsMotion" => "Vraag tijdens Register een bewegingsprofiel aan. Geef je camerastand of de beweging van je deuren door tijdens MotionProfile.",
        "vehicle::knockOutGuard" => "Vraag een knock-out aan bij een geldige botsing tijdens GuardImpact. Het spel controleert de snelheid, het contact en de bewaker.",
        "behavior::readFrame" => "Lees een AbilityFrame, VehicleFrame of ObjectFrame (testwereld) met <sly/frames.h>. Vervang de bestaande leesaanroep in sly_mod_update en controleer de fase voordat je de gegevens gebruikt.",
        "behavior::submitFrame" => "Verstuur je antwoord met het juiste type en de oorspronkelijke header. Gebruik PartLayout voor ModelLayout en PoseResult voor ModelPose.",
        "supportsParts" => "Controleer na je keuze in Register of de host bewegende onderdelen ondersteunt. Voeg DefineParts toe aan out.action voor een voertuig of out.actions voor een gadget. Behoud je overige opties.",
        "PartLayout::add" => "Geef bij ModelLayout op welke onderdelen van je GLB mogen bewegen. Gebruik de knoopindex van de mesh uit de gegenereerde header. De eerste knoop heeft index nul.",
        "PoseResult::add" => "Draai tijdens ModelPose een aangemeld onderdeel om een vrij draaipunt en verschuif het daarna. Gebruik modelruimte in meter met +Y omhoog, +Z vooruit en rechtshandige hoeken in graden.",
        "PoseResult::hinge" => "Kies bij ModelPose een mesh en een draaipunt in modelruimte. Gebruik eigen coördinaten of node.model_pivot van een bevestigingspunt. Meld de mesh vooraf aan via ModelLayout.",
        "PoseResult::move" => "Verschuif bij ModelPose een aangemeld onderdeel. Het voorbeeld tilt de mesh 12 cm op. Geef bij elke simulatiestap de gewenste verschuiving door.",
        "vehicle::placement" => "Kies bij Placement waar het voertuig mag verschijnen. De game probeert achtereenvolgens voor, links en rechts. Kies None om te annuleren.",
        "vehicle::interaction" => "Kies wanneer je het menu toont, instappen toestaat en de bestuurder laat uitstappen. Stel in Access de maximale afstand en hoogte in. Pas knop en tekst aan via MenuLayout met ui.menu.",
        "vehicle::approach" => "Stel na vehicle::interaction in hoe je naar het portier loopt. Geef bereik, wandelsnelheid en tijd op. Oudere runtimes gebruiken hun standaardwaarden.",
        "vehicle::water" => "Kies KeepGoing om door te rijden of Sink voor zinken met een veilige uitstap. SinkIfFatalAllowed vraagt alleen bij Driving en FatalEnabled om de dood van de bestuurder. Anders zinkt het voertuig zonder dat verzoek.",
        "sly_ui_input" => "Lees de toegewezen menuacties in Input. De C++-functie ui::input geeft het adres en de grootte automatisch door.",
        "sly_ui_submit" => "Verstuur het HUD of een menu van je mod met een Canvas. In C++ geeft ui::submit het adres en de grootte automatisch door.",
        "ui::input" => "Lees pressed voor nieuwe acties en held voor ingedrukte knoppen. Open met Toggle (L3 ingedrukt houden en L1 aantikken) en sluit bij Back of als de invoer wegvalt. Verstuur het menu elk frame opnieuw.",
        "ui::submit" => "Toon je Canvas. Een gewone HUD laat de besturing vrij. Verstuur een leeg canvas om je eigen tekening te wissen.",
        "ui::valid" => "Controleer je tekening lokaal vóór verzending. Dit controleert alle actieve items zonder de tekening te versturen.",
        "ui::Canvas::reset" => "Begin opnieuw met dezelfde opslagruimte. Zet interactive alleen op true terwijl je menu de besturing heeft.",
        "ui::Canvas::add" => "Voeg een volledig item toe. Items verschijnen in de volgorde waarin je ze toevoegt.",
        "ui::Canvas::rect" => "Teken een rechthoek vanaf de linkerbovenhoek. Voeg die eerst toe om een achtergrond voor tekst te maken.",
        "ui::Canvas::bar" => "Toon een horizontale percentagebalk. Plaats er een donkere rechthoek achter voor het lege deel.",
        "ui::Canvas::label" => "Schrijf één regel tekst. De breedte begrenst de tekst. Gebruik button voor een toegewezen knop.",
        "ui::Canvas::button" => "Teken het symbool voor een toegewezen knop. Lees de acties apart met ui::input en het recht ui.input.",
        "sly_camera_get_state" => "Lees de actieve spelcamera met positie in centimeter, kijkrichting, bovenkant en verticale beeldhoek in graden.",
        "sly_camera_acquire" => "Vraag tijdelijk de besturing van de spelcamera aan. Bewaar de verwijzing zolang het effect duurt.",
        "sly_camera_set_fov" => "Wijzig de beeldhoek. De camera blijft de speler volgen totdat je een vaste positie kiest.",
        "sly_camera_set_view" => "Kies een vaste camerapositie en kijkrichting. Geef de camera vrij om de speler weer te volgen.",
        "sly_camera_release" => "Herstel de normale spelcamera en wis de lokale verwijzing.",
        "supportsGarage" => "Controleer tijdens Register of je garagekaart wordt ondersteund. Voeg <sly/garage.h> toe na behavior.h. Behoud AddToMenu bij een oudere runtime. Je kunt DefineGarage en DefineMotion combineren.",
        "garage::icon" => "Kies Car, Ship, Bike, Plane, Helicopter of Rocket. Voeg <sly/garage.h> toe na behavior.h. Vraag bij Register de optie DefineGarage aan via supportsGarage. Verstuur de kaart eenmaal tijdens GarageProfile.",
        "garage::car" => "Maak een auto-icoon met een eigen kleur voor lak en sierlijst. Voeg <sly/garage.h> toe na behavior.h. Vraag bij Register de optie DefineGarage aan via supportsGarage. Verstuur je kaart eenmaal tijdens GarageProfile. Gelijke categorieën groeperen voertuigen uit verschillende mods.",
        "GarageResult::polygon" => "Teken je eigen garage-icoon van achter naar voren. Voeg <sly/garage.h> toe na behavior.h. Vraag bij Register de optie DefineGarage aan en verstuur je kaart eenmaal tijdens GarageProfile.",
        "setApproach" => "Bepaal hoe je personage naar het portier loopt. Roep deze functie aan tijdens Interaction na AllowDoor voor een geparkeerd voertuig. Verstuur daarna hetzelfde resultaat. Bij een ongeldige invoer blijft het resultaat ongewijzigd.",
        "sly_runtime_log" => "Schrijf een bericht met de naam van de mod en het niveau in het spellogboek.",
        "sly_entity_get_state" => "Lees het bestuurde object, het type, de positie, snelheid en voertuigstatus.",
        "sly_runtime_get_api_version" => "Lees de ABI-versie en controleer die voordat je de mod activeert.",
        "sly_hud_set_message" => "Toon maximaal 48 afdrukbare ASCII-tekens. Gebruik sly::hud::clear() om de tekst te wissen.",
        "sly_world_get_current" => "Vraag een verwijzing naar de huidige wereld op. Deze vervalt zodra de wereld wordt afgesloten.",
        "sly_player_get_entity" => "Vraag een verwijzing naar de actieve speler op. Met entity.read kun je daarna de positie lezen.",
        "sly_entity_get_position" => "Lees de positie van een entiteit in de huidige wereld in centimeters.",
        "sly_mod_init" => "Wordt eenmaal aangeroepen bij het activeren. Geef SLY_OK terug om door te gaan.",
        "sly_mod_update" => "Verwerk het tijdsinterval in seconden. Deze callback kan meermaals per beeld worden aangeroepen.",
        "sly_mod_event" => "Definieer SLY_EVENT eenmaal buiten andere functies. De game meldt wanneer de wereld geladen is en wanneer deze gaat sluiten. Beide gegevensvelden zijn nul.",
        "sly_mod_shutdown" => "Ruim de eigen gegevens van de mod op bij normaal afsluiten.",
        "sly_mod_read_frame" => "Lees de invoer eenmaal per update. Controleer het type en de fase voordat je het resultaat berekent.",
        "sly_mod_submit_frame" => "Stuur na het lezen precies een resultaat terug. Behoud het type en de fase uit de invoer.",
        "sly_mod_call" => "Roep een service van een vereiste mod aan. Gebruik het resultaat alleen als de status SLY_OK is.",
        "sly_mod_service" => "Definieer deze callback met SLY_SERVICE buiten andere functies. Leg per methode de invoer en het resultaat vast.",
        _ => null
    };

    private const string RuntimePath = SafeHouseLuaMods.ProjectSource;
    private const string GadgetPath = "gadget-definitions/jetpack.json";
    private const string FormPath = "editor/forms/jetpack.json";

    internal static string DisplayLanguage(Language language) => language switch
    {
        Language.Lua => "Lua",
        Language.Json => "JSON",
        Language.Guest => "C++ · WASM",
        Language.Dev => "SDK · IPC",
        Language.Cli => "SDK · CLI",
        Language.Planned => "Roadmap",
        Language.Library => "Project",
        _ => "C++"
    };

    internal static IReadOnlyList<Entry> Create(bool english)
    {
        var entries = new List<Entry>
        {
            new(Language.Lua, "on_world_ready", "function Mod.on_world_ready(context)",
                T("SafeHouse roept deze functie aan wanneer het speelbare level klaar is. Geef maximaal 80 gewone ASCII-tekens terug voor de HUD, of nil om niets te tonen.",
                  "SafeHouse calls this function when the playable world is ready. Return up to 80 printable ASCII characters for the HUD, or nil to show nothing."),
                RuntimePath, SafeHouseHudMessage.CreateSource("v_canal", "Venice Watch: inspect the boats by the canal"),
                T("Druk op F5 in v_canal om het bericht te zien. Dit is de gamecallback van Lua API 1.",
                  "Press F5 in v_canal to see the message. This is the game callback exposed by Lua API 1."), RuntimeSample: true),
            new(Language.Lua, "require", "require(moduleId) → module",
                T("Importeer messages.lua via Scripts → Nieuw → Importeer Lua-bibliotheken. Laat dat bestand een tabel teruggeven. Export bundelt de projectmodules met Runtime.lua.",
                  "Create or import messages.lua as a project Lua library first. Return a table from it. Export bundles project modules with Runtime.lua."),
                SafeHouseLuaLibraries.PathFor("messages"), "local messages = require(\"messages\")",
                T("Test geïmporteerde bibliotheken met F5. Regelstappen via F6 werken voor een losse Runtime.lua.",
                  "Test imported libraries with F5. Single-step debugging with F6 is available for a standalone Runtime.lua.")),
            new(Language.Json, T("Jetpack-definitie", "Jetpack definition"), "{ \"schema\": 1, \"behavior\": \"jetpack\", … }",
                T("SafeHouse leest deze gadgetdefinitie uit het geëxporteerde pakket. Iedere variant krijgt eigen waarden, HUD, vertalingen en optionele bijlagen.",
                  "SafeHouse reads this gadget definition from the exported package. Each variant has its own settings, HUD, translations and optional attachments."),
                GadgetPath, SafeHouseGadgetDefinitions.WriteJson(new SafeHouseGadgetDefinitions.Definition("Survey Jetpack",
                    "Reach ledges in short bursts.", FuelCapacity: 80)
                {
                    ShowFuelPercent = true, ShowHeatMeter = true,
                    Localized = new Dictionary<string, SafeHouseGadgetDefinitions.LocalizedText>
                    {
                        ["nl"] = new("Verkennersjetpack", "Bereik richels in korte vluchten.")
                    }
                }), JsonSchemaAssistance.DescribeSchema(GadgetPath, english)),
            new(Language.Json, T("Voertuiginstellingen", "Vehicle settings"), "{ \"cameraPitchOffsetDegrees\": 18, … }",
                T("Stel de volgcamera, koplampen, zinken en botsschade in. SlyForge neemt deze instellingen bij het bouwen op in het voertuigpakket.",
                  "Configure the follow camera, headlights, sinking and impact damage. SlyForge includes these settings in the vehicle package."),
                SafeHouseVehicleAppearance.SettingsPath, SafeHouseVehicleAppearance.DefaultSettingsJson(),
                JsonSchemaAssistance.DescribeSchema(SafeHouseVehicleAppearance.SettingsPath, english)),
            new(Language.Json, T("Waardenformulier", "Values form"), "{ \"version\": 1, \"target\": \"…\", \"fields\": […] }",
                T("SlyForge bouwt een formulier voor een JSON-bestand in het project. De schuifregelaar hieronder wijzigt /fuelCapacity in de Jetpack-definitie.",
                  "SlyForge builds a form for a project JSON file. The slider below edits /fuelCapacity in the jetpack definition."),
                FormPath, ModValueForm.Serialize(new ModValueForm.Layout(1, GadgetPath, "Jetpack", [
                    new("/fuelCapacity", "Fuel capacity", LabelNl: "Brandstofcapaciteit", Widget: "slider", Min: 1, Max: 1000, Step: 1)
                ])), JsonSchemaAssistance.DescribeSchema(FormPath, english)),
            Native("sly3::GadgetDefinitionId", "int GadgetDefinitionId(const std::string& key)", "modgadget.cpp",
                T("Zoek na het laden van de mods op <mod-id>:<variant-id>. Geeft -1 terug als de variant ontbreekt.",
                  "Look up <mod-id>:<variant-id> after mods load. Returns -1 if the variant is missing."),
                "const int id = sly3::GadgetDefinitionId(\"outback-survey:jetpack\");"),
            Native("sly3::FindGadgetDefinition", "const MODGADGET* FindGadgetDefinition(int id)", "modgadget.cpp",
                T("Lees de effectieve gadgetdefinitie van deze variant. Controleer op nullptr en bewaar de pointer niet over een herlaadactie.",
                  "Read the effective gadget definition for the variant. Check for nullptr and use the pointer before a reload."),
                "if (const auto* gadget = sly3::FindGadgetDefinition(id))\n    capacity = gadget->fuelCapacity;"),
            Native("sly3::GadgetText", "const MODGADGETTEXT& GadgetText(const MODGADGET& gadget)", "modgadget.cpp",
                T("Lees de naam en beschrijving in de actieve speltaal. Het spel valt terug op de basistekst als de taal ontbreekt.",
                  "Read the name and description in the current game language. The game falls back to the base text when needed."),
                "const auto& text = sly3::GadgetText(*gadget);"),
            Native("sly3::FGadgetHud", "bool sly3::FGadgetHud(ACTOR* actor, GadgetMeter& hud)", "gadget.cpp",
                T("Lees de HUD-toestand van de uitgeruste gadget. Gebruik de velden alleen als de functie true teruggeeft.",
                  "Read the equipped gadget's HUD state. Use its fields when the function returns true."),
                "sly3::GadgetMeter hud{};\nif (sly3::FGadgetHud(actor, hud)) {\n    // Draw the current gadget meters.\n}"),
            Native("sly3::ApplyGadgetMotion", "void sly3::ApplyGadgetMotion(SLY* sly)", "gadget.cpp",
                T("Past stuwkracht toe vanuit Sly’s bestaande bewegingsupdate. Bewerk de WASM-vluchtformule in src/main.cpp van de mod.",
                  "Applies thrust from Sly's existing movement update. Edit the WASM flight formula in the mod's src/main.cpp.")),
            Native("FShipHp3", "bool FShipHp3(const LO* plo, int* pport, int* pstarboard, int* pmaxPort, int* pmaxStarboard)", "game/ship3.cpp",
                T("Lees huidige en maximale HP voor bakboord en stuurboord op een levend schipobject. De functie controleert het objecttype.",
                  "Read current and maximum port and starboard HP from a live ship object. The function checks the object type."),
                "int port{}, starboard{}, maxPort{}, maxStarboard{};\nif (FShipHp3(ship, &port, &starboard, &maxPort, &maxStarboard)) {\n    // Use the ship's current and maximum HP.\n}"),
            Native("sly3::FPlayGadgetSound", "bool FPlayGadgetSound(const std::shared_ptr<const MODGADGETSOUND>& clip, const glm::vec3& position)", "gadget_audio.cpp",
                T("Speel een geladen gadgetsound af op een positie in de wereld.",
                  "Play a loaded gadget sound at a position in the world."),
                "const bool played = sly3::FPlayGadgetSound(clip, position);"),
            Native("sly3::FModVehicleMountTransform",
                "bool FModVehicleMountTransform(const ModVehicleSpawnSource& source, LO* vehicle, std::string_view name, glm::mat4& world)",
                "mod_vehicle_appearance.cpp",
                T("Lees de wereldmatrix van een koppel­punt op een actief modvoertuig.",
                  "Read the world transform of a mount on an active mod vehicle."),
                "glm::mat4 seat(1.0f);\nconst bool found = sly3::FModVehicleMountTransform(source, vehicle, \"driver_seat\", seat);"),
            Native("SetAloMatrix", "void SetAloMatrix(ALO* palo, const glm::mat4& mat)", "alo.cpp",
                T("Pas de matrix van een geldig live ALO-object aan. Open de implementatie en controleer de oudertransformatie van je object.",
                  "Apply a matrix to a valid live ALO object. Open the implementation and check the object's parent transform."),
                "SetAloMatrix(object, matrix);"),
            Native("sly3::SlyPlayerVariant::Check",
                "bool SlyPlayerVariant::Check(const std::string& filename, const std::string& idleAnimation, std::string& error)", "modcharacter3.cpp",
                T("Valideer een aan Sly gekoppelde GLB en, indien opgegeven, de gekozen idleanimatie.",
                  "Validate a GLB linked to Sly and the requested idle animation when one is supplied."),
                "std::string error;\nconst bool valid = sly3::SlyPlayerVariant::Check(filename, idleAnimation, error);"),
            Native("sly3mod::WorldReady", "void WorldReady(int record, const std::string& code, const char* region)", "modlua.cpp",
                T("Het native laadproces gebruikt dit om de wereldgegevens aan Lua API 1 door te geven.",
                  "The native loading sequence uses this to pass the world information to Lua API 1."))
        };
        entries.InsertRange(1, ScriptApi.WorldReady.Select(entry => new Entry(Language.Lua, entry.Name, entry.Signature,
            T(entry.Dutch, entry.English), RuntimePath, entry.Name switch
            {
                "context.world" => "if context.world == \"v_canal\" then\n    return \"Venice Watch\"\nend",
                "context.record" => "return string.format(\"World record %d\", context.record)",
                _ => "return \"Game edition: \" .. context.region"
            }, T("Gebruik dit binnen on_world_ready(context).", "Use this inside on_world_ready(context)."))));
        entries.AddRange(ScriptApi.Lua.Select(entry => new Entry(Language.Lua, entry.Name, entry.Signature,
            T(entry.Dutch, entry.English), T("Standaardbibliotheek · Lua-runtime", "Standard library · Lua runtime"), entry.Name switch
            {
                "assert" => "assert(context.world, \"Expected a world\")",
                "ipairs" => "for index, name in ipairs({\"v_ext\", \"v_canal\"}) do\n    if context.world == name then return tostring(index) end\nend",
                "pairs" => "for key, value in pairs(context) do\n    if key == \"region\" then return tostring(value) end\nend",
                "tonumber" => "local amount = tonumber(\"42\") or 0",
                "tostring" => "local level = tostring(context.record)",
                "type" => "if type(context.world) == \"string\" then return context.world end",
                "table.insert" => "local levels = {}\ntable.insert(levels, context.world)",
                "table.remove" => "local levels = {context.world}\nlocal first = table.remove(levels, 1)",
                "math.min" => "local capped = math.min(100, 125)",
                "math.max" => "local positive = math.max(0, -1)",
                "string.format" => "return string.format(\"Level %s\", context.world)",
                _ => ""
            }, T("Binnen on_world_ready(context).", "Inside on_world_ready(context)."))));
        using var stream = typeof(GameApiCatalog).Assembly.GetManifestResourceStream("SlyForge.API.json")
            ?? throw new InvalidOperationException("Missing SDK API catalog.");
        using var catalog = System.Text.Json.JsonDocument.Parse(stream);
        foreach (var row in catalog.RootElement.EnumerateArray())
        {
            string Field(string key) => row.TryGetProperty(key, out var value) ? value.GetString() ?? "" : "";
            bool tested = Field("status") == "test";
            if (tested && Field("type") == "cli")
            {
                entries.Add(new Entry(Language.Cli, Field("name"), Field("signature"), english ? Field("description") : DutchUsage(Field("name")) ?? Field("description"),
                    "SlyForge.Cli.exe", Field("example"), Field("limit"), Abi: Field("abi"), Permission: Field("permission")));
                continue;
            }
            if (tested && Field("type") == "ipc")
            {
                entries.Add(new Entry(Language.Dev, Field("name"), Field("signature"), english ? Field("description") : DutchUsage(Field("name")) ?? Field("description"),
                    Field("permission") == "developer.debug" ? T("Testwereld · C++-debugger", "Test World · C++ debugger") :
                    Field("permission") == "developer.profile" ? T("Testwereld · Prestatiemeting", "Test World · Performance capture") :
                    Field("permission") == "developer.trusted" ? T("Testwereld · Kleurfilters", "Test World · Color passes") :
                    Field("permission") == "dev.profile" ? T("Testwereld · Profiler · alleen lezen", "Test World · Profiler · read only") :
                    Field("permission") == "dev.events" ? T("Testwereld · Gebeurtenissen · alleen lezen", "Test World · Events · read only") :
                    Field("permission") == "developer.deploy" ? T("Live test → Herladen · CLI · alleen code", "Live test → Reload · CLI · code only") :
                    Field("permission") == "dev.camera" ? T("Debug · Cameravoorbeeld", "Debug · Camera preview") :
                    T("Debug → Start test met inspectie · CLI · alleen lezen", "Debug → Start test with inspection · CLI · read only"),
                    Field("example"), Field("limit"), Abi: Field("abi"), Permission: Field("permission")));
                continue;
            }
            bool callback = Field("type") == "export";
            string? alias = Field("name") switch {
                "sly_camera_get_state" => "sly::camera::state",
                "sly_camera_acquire" => "sly::camera::acquire",
                "sly_camera_set_view" => "sly::camera::setView",
                "sly_camera_set_fov" => "sly::camera::setFov",
                "sly_camera_release" => "sly::camera::release",
                "sly_ui_input" => "ui::input",
                "sly_ui_submit" => "ui::submit",
                "sly_hud_set_message" => "sly::hud::message",
                "sly_runtime_log" => "sly::log",
                "sly_entity_get_state" => "sly::entity::state",
                "sly_runtime_get_api_version" => "sly::version",
                "sly_world_get_current" => "sly::currentWorld",
                "sly_player_get_entity" => "sly::player::entity",
                "sly_entity_get_position" => "sly::entity::position",
                "sly_mod_service" => "SLY_SERVICE",
                "sly_mod_event" => "SLY_EVENT",
                "behavior::readFrame" => "readFrame",
                "behavior::submitFrame" => "submitFrame",
                "sly_mod_call" => "sly::call",
                _ => null
            };
            if (Field("type") == "helper" && Field("name").Contains('.'))
            {
                var function = System.Text.RegularExpressions.Regex.Match(Field("signature"),
                    @"\b(?:sly|slyforge)(?:::\w+)+(?=\()");
                if (function.Success) alias = function.Value;
            }
            string role = callback ? T("SafeHouse roept je code aan", "SafeHouse calls your code")
                : T("Aanroep vanuit je mod", "Call from your mod");
            string availability = tested
                ? $"{role} · ABI {Field("abi")} · {Field("proof")}"
                : T("Gepland of nog in test. Geen bevestigde aanroep.", "Planned or under review. No verified binding.");
            string scope = tested
                ? (callback ? T("Gebruik de callback van de gekozen ABI.", "Use the callback for the selected ABI.")
                    : T("Gebruik een compatibele runtime en controleer de retourcode.",
                        "Use a compatible runtime and check the return code."))
                : T("Ontwerpvoorstel. Rechten en parameters kunnen wijzigen.",
                    "Proposed contract. Permissions and parameters may change.");
            if (Field("type") == "helper" || Field("source") == "guest/include/sly/ui.h")
            {
                string header = Path.GetFileName(Field("source"));
                scope = header switch
                {
                    "sdk.h" => T("Gebruik <sly/sdk.h> voor de C++-functies.", "Include <sly/sdk.h> for the C++ helpers."),
                    "behavior.h" => T("C++-functie uit je projectheader.", "C++ helper from your project header."),
                    "ui.h" => T("Voeg #include <sly/ui.h> toe aan je HUD-mod.", "Add #include <sly/ui.h> to your HUD mod."),
                    _ when Field("abi") == "command.1" || header == "document.h" =>
                        T($"Voeg #include <sly/{header}> toe.", $"Add #include <sly/{header}>."),
                    _ => T($"Voeg <sly/{header}> toe na behavior.h.", $"Include <sly/{header}> after behavior.h.")
                };
            }
            entries.Add(new Entry(tested ? Language.Guest : Language.Planned, Field("name"),
                Field("signature"), english ? Field("description") : DutchUsage(Field("name")) ?? Field("description"), $"{availability} · {Field("source")}",
                tested ? Field("example") : "", $"{Field("permission")} \u00b7 {scope} {(english ? Field("limit") : DutchLimit(Field("name")) ?? Field("limit"))}",
                Abi: Field("abi"), Permission: Field("permission"), Callback: callback, Alias: alias,
                SdkHeader: Field("source").StartsWith("guest/include/sly/", StringComparison.Ordinal)
                    ? Path.GetFileName(Field("source")) : null));
        }
        return entries;

        string T(string dutch, string en) => english ? en : dutch;

        Entry Native(string name, string signature, string file, string usage, string example = "")
        {
            return new Entry(Language.Cpp, name, signature, usage, $"Sly3-Release/{file}", example,
                T("Interne enginefunctie. Gebruik een gekoppelde SafeHouse-checkout en compileer de runtime om C++-wijzigingen in-game te testen.",
                  "Internal engine function. Use a connected SafeHouse checkout and build the runtime to test C++ changes in-game."),
                Anchor: signature[..signature.IndexOf('(')] + "(");
        }
    }
}
