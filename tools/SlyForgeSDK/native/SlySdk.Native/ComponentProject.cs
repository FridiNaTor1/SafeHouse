using System.IO;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace SlySdk.Native;

[Flags]
internal enum ComponentChoice { Message = 1, Speed = 2, Distance = 4, Altitude = 8, Camera = 16 }

// Single source for the live review, the portable snapshot and the editable checkout.
// Only the new in-memory starter is replaced. Never regenerate over user source.
internal sealed record ComponentProject(ComponentChoice Parts, string Message, int Lens, bool Dutch)
{
    internal const ComponentChoice Meters = ComponentChoice.Speed | ComponentChoice.Distance | ComponentChoice.Altitude;
    internal const ComponentChoice All = Meters | ComponentChoice.Message | ComponentChoice.Camera;
    internal bool Has(ComponentChoice flags) => (Parts & flags) != 0;
    internal bool Tracks => Has(Meters | ComponentChoice.Camera);

    private string T(string nl, string en) => Dutch ? nl : en;

    internal string MeterLabel(ComponentChoice meter) => meter switch
    {
        ComponentChoice.Speed => T("Snelheid", "Speed") + " (km/h)",
        ComponentChoice.Distance => T("Afstand", "Distance") + " (m)",
        ComponentChoice.Altitude => T("Hoogte", "Height") + " (m)",
        _ => throw new ArgumentOutOfRangeException(nameof(meter))
    };

    internal string? Problem()
    {
        if (Parts == 0 || (Parts & ~All) != 0)
            return T("Kies een voorbeeld of vink minstens één optie aan.", "Choose an example or tick at least one option.");
        if (Has(ComponentChoice.Message))
        {
            if (string.IsNullOrWhiteSpace(Message))
                return T("Vul je startbericht in of vink die optie uit.", "Enter a greeting or untick the greeting option.");
            if (Message.Length > 48)
                return T("Kort je startbericht in tot 48 tekens.", "Shorten your greeting to 48 characters.");
            if (Message.Contains('&'))
                return T("Vervang & door ‘en’ in je startbericht.", "Replace & with ‘and’ in your greeting.");
            if (Message.Any(c => c is < ' ' or > '~'))
                return T("Gebruik letters zonder accenten, cijfers en gewone leestekens in je startbericht.",
                    "Use unaccented letters, numbers and basic punctuation in your greeting.");
        }
        if (Has(ComponentChoice.Camera) && Lens is not (5 or 10 or 15 or 20))
            return T("Kies een geldige kijkhoek.", "Select a valid field of view.");
        return null;
    }

    internal string? DetailsProblem(string name, string author)
    {
        if (string.IsNullOrWhiteSpace(name) || name.Length > 120)
            return T("Geef je project een naam van 1 tot 120 tekens.", "Enter a project name of 1 to 120 characters.");
        if (name != name.Trim())
            return T("Verwijder de spaties voor of na de projectnaam.", "Remove spaces at the start or end of the project name.");
        if (name.Contains('/') || name.Contains('\\'))
            return T("Vul alleen de projectnaam in. Kies de map apart.", "Enter just the project name. Choose the folder separately.");
        try { ProjectArchive.ValidatePath(name); }
        catch (InvalidDataException)
        {
            return T("Kies een andere naam die Windows als mapnaam kan gebruiken.", "Choose another name that Windows can use for a folder.");
        }
        if (string.IsNullOrWhiteSpace(author) || author.Length > 120 || author.Any(char.IsControl))
            return T("Vul een auteur van maximaal 120 tekens in.", "Enter an author of up to 120 characters.");
        return null;
    }

    internal string[] Permissions()
    {
        // Both base entries are mandatory for a standalone ABI 0.1 guest.
        var grants = new List<string> { "runtime.basic", "hud.write" };
        if (Tracks) grants.AddRange(["player.read", "entity.read"]);
        if (Has(ComponentChoice.Camera)) grants.AddRange([GuestLibrary.CameraReadPermission, GuestLibrary.CameraWritePermission]);
        if (Has(Meters)) grants.Add(GuestLibrary.UiDrawPermission);
        return grants.ToArray();
    }

    internal string Create(string parent, string name, string author)
    {
        if ((Problem() ?? DetailsProblem(name, author)) is { } problem) throw new InvalidDataException(problem);
        if (!Path.IsPathFullyQualified(parent) || !Directory.Exists(parent))
            throw new DirectoryNotFoundException(T("Kies een bestaande hoofdmap.", "Choose an existing parent folder."));
        string file = Path.Combine(parent, name, name + ".slyn");
        var archive = GuestWorkspace.CreateStarter(name, author: author);
        archive.Manifest["regions"] = new JsonArray("Europe", "USA");
        foreach (var key in archive.Entries.Keys.Where(GuestWorkspace.Source).ToArray()) archive.Entries.Remove(key);
        foreach (var (path, text) in Sources()) archive.SetText(path, text);

        var manifest = JsonNode.Parse(archive.ReadText(GuestWorkspace.Manifest))!.AsObject();
        manifest["permissions"] = JsonSerializer.SerializeToNode(Permissions());
        GuestLibrary.ReadPermissions(manifest);
        archive.SetText(GuestWorkspace.Manifest, manifest.ToJsonString(new JsonSerializerOptions { WriteIndented = true }) + "\n");
        return GuestWorkspace.CreateRecovered(archive, file);
    }

    internal Dictionary<string, string> Sources()
    {
        if (Problem() is { } problem) throw new InvalidDataException(problem);
        var files = new Dictionary<string, string>();
        var includes = new StringBuilder("#include <sly/sdk.h>\n");
        var updates = new StringBuilder();
        var cleanup = new StringBuilder();
        void Add(string id, string header, string source)
        {
            includes.Append($"#include \"{id}.hpp\"\n");
            files.Add($"include/{id}.hpp", "#pragma once\n" + header.ReplaceLineEndings("\n") + "\n");
            files.Add($"src/{id}.cpp", $"#include \"{id}.hpp\"\n\n" + source.ReplaceLineEndings("\n") + "\n");
        }

        bool welcome = Has(ComponentChoice.Message);
        if (welcome)
        {
            string escaped = Message.Replace("\\", "\\\\").Replace("\"", "\\\"");
            Add("message", "int show_message();\nvoid tick_message(float seconds);\nvoid clear_message();", $$"""
                #include <sly/sdk.h>

                // Edit the text here. The shared HUD line accepts up to 48 ASCII bytes.
                static float remaining;

                int show_message() {
                    remaining = 4.f;
                    return sly::hud::message("{{escaped}}");
                }

                void clear_message() {
                    if (remaining > 0.f) sly::hud::clear();
                    remaining = 0.f;
                }

                void tick_message(float seconds) {
                    if (remaining > 0.f && seconds > 0.f) {
                        if (seconds >= remaining) clear_message();
                        else remaining -= seconds;
                    }
                }
                """);
            updates.Append("    tick_message(seconds);\n");
            cleanup.Append("    clear_message();\n");
        }

        if (Tracks)
        {
            Add("motion", MotionHeader, MotionSource);
            updates.Append("    const Motion motion = read_motion(seconds);\n");
        }
        if (Has(Meters))
        {
            Add("dashboard", DashboardHeader, DashboardSource);
            updates.Append("    static Dashboard panel{};\n    panel.begin();\n    if (motion.ready) {\n");
            Meter(ComponentChoice.Speed, "speed", "motion.cmPerSecond * 0.036f");
            Meter(ComponentChoice.Distance, "distance", "meters",
                "    static float meters;\n    meters += motion.deltaCm / 100.f;\n");
            Meter(ComponentChoice.Altitude, "altitude", "motion.zCm / 100.f");
            updates.Append("    }\n    panel.submit();\n");
        }
        if (Has(ComponentChoice.Camera))
        {
            Add("speed_camera", "struct Motion;\nvoid speed_camera(const Motion& motion, float seconds);\nvoid release_camera();",
                CameraSource.Replace("EXTRA_DEGREES", Lens.ToString(System.Globalization.CultureInfo.InvariantCulture)));
            updates.Append("    speed_camera(motion, seconds);\n");
            cleanup.Append("    release_camera();\n");
        }

        files.Add(GuestWorkspace.CppMain, includes + "\n" + $$"""
            // Each component has a matching .cpp and .hpp file. Keep one update loop.
            int sly_mod_init() {
                unsigned abi{};
                int status = sly::version(abi);
                if (status != SLY_OK) return status;
                if (abi != SLY_ABI_VERSION) return SLY_E_UNSUPPORTED;
                return {{(welcome ? "show_message()" : "SLY_OK")}};
            }

            void sly_mod_update(float seconds) {
            {{updates}}}

            void sly_mod_shutdown() {
            {{cleanup}}}
            """.ReplaceLineEndings("\n") + "\n");
        return files;

        void Meter(ComponentChoice flag, string id, string expression, string setup = "")
        {
            if (!Has(flag)) return;
            string label = MeterLabel(flag);
            string signature = $"void draw_{id}(Dashboard& panel, const Motion& motion)";
            Add(id, "struct Dashboard;\nstruct Motion;\n" + signature + ";",
                "#include \"dashboard.hpp\"\n#include \"motion.hpp\"\n\n" +
                signature + " {\n" + setup + "    panel.row(\"" + label + "\", " + expression + ");\n}");
            updates.Append($"        draw_{id}(panel, motion);\n");
        }
    }

    private const string MotionHeader = """
        // One horizontal position sample per frame, shared by every component.
        struct Motion {
            bool ready;
            float cmPerSecond, deltaCm, zCm;
        };
        Motion read_motion(float seconds);
        """;

    private const string MotionSource = """
        #include <sly/sdk.h>

        Motion read_motion(float seconds) {
            static sly_handle_t actor;
            static sly_vec3_t previous;
            sly_handle_t current{};
            sly_vec3_t position{};
            if (!(seconds > 0.f && seconds <= 0.5f) ||
                sly::player::entity(current) != SLY_OK ||
                sly::entity::position(current, position) != SLY_OK) {
                actor = 0;
                return {};
            }

            const float dx = position.x - previous.x, dy = position.y - previous.y;
            previous = position;
            if (actor != current) { // Start a fresh baseline after a control change.
                actor = current;
                return {};
            }
            const float distance = __builtin_sqrtf(dx * dx + dy * dy);
            const float speed = distance / seconds;
            if (!(speed <= 6000.f)) return {}; // Skip teleports.
            return {true, speed, distance, position.z};
        }
        """;

    private const string DashboardHeader = """
        #include <sly/ui.h>

        struct Dashboard {
            slyforge::ui::Canvas frame;
            int y;
            void begin();
            void row(const char* label, float value);
            void submit();
        };
        """;

    private const string DashboardSource = """
        // Coordinates use the 640 x 448 game canvas. No input is captured.
        constexpr int Left = 28;
        constexpr unsigned Accent = 0x70E5D4FF;

        void Dashboard::begin() {
            frame.reset();
            // Reserve the shared notification line above the dashboard.
            y = 146;
        }

        void Dashboard::row(const char* label, float value) {
            // Keep the conversion bounded, including invalid or missing samples.
            if (!(value >= -999999.f && value <= 999999.f)) return;
            int n = static_cast<int>(value + (value < 0.f ? -0.5f : 0.5f));
            const bool negative = n < 0;
            if (negative) n = -n;
            char text[10]{};
            char* pos = text + sizeof(text) - 1;
            do {
                *--pos = static_cast<char>('0' + n % 10);
                n /= 10;
            } while (n);
            if (negative) *--pos = '-';

            frame.rect(Left, y, 222, 28, 0x10172BE8);
            frame.rect(Left, y, 3, 28, Accent);
            frame.label(Left + 12, y + 7, 136, 14, label);
            frame.label(Left + 150, y + 7, 66, 14, pos, Accent);
            y += 30;
        }

        void Dashboard::submit() {
            // An empty frame removes the panel while the player is unavailable.
            slyforge::ui::submit(frame);
        }
        """;

    private const string CameraSource = """
        #include "motion.hpp"
        #include <sly/sdk.h>

        // Only change the lens. The game still controls the camera position.
        constexpr float Start = 80.f, Full = 550.f; // cm/s
        constexpr float ExtraDegrees = EXTRA_DEGREES.f;
        static sly_handle_t lease;
        static float original, weight;

        void release_camera() {
            if (lease) sly::camera::release(lease);
            lease = 0;
            weight = 0.f;
        }

        void speed_camera(const Motion& motion, float seconds) {
            if (!motion.ready) { release_camera(); return; }
            const float speed = motion.cmPerSecond;
            const float target = speed <= Start ? 0.f : speed >= Full ? 1.f :
                (speed - Start) / (Full - Start);
            if (!lease) {
                sly::camera::View view{};
                if (!target || sly::camera::state(view) != SLY_OK ||
                    sly::camera::acquire(lease) != SLY_OK) return;
                original = view.fovY;
            }
            weight += (target - weight) * seconds / (0.18f + seconds);
            if (!target && weight < 0.005f) { release_camera(); return; }
            const float degrees = original + weight * ExtraDegrees;
            if (sly::camera::setFov(lease, degrees > 110.f ? 110.f : degrees) != SLY_OK)
                release_camera();
        }
        """;
}
