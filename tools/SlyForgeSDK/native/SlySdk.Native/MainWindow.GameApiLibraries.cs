using System.IO;
using ApiLanguage = SlySdk.Native.GameApiCatalog.Language;
using System.Text;
using System.Text.RegularExpressions;

namespace SlySdk.Native;

public partial class MainWindow
{
    private IEnumerable<GameApiCatalog.Entry> ApiLibraries(ProjectArchive? archive)
    {
        if (archive is null)
        {
            foreach (var header in PublicApiHeaders(null)) yield return header;
            yield break;
        }
        bool guest = GuestWorkspace.IsGuest(archive);
        if (guest)
        {
            foreach (var header in PublicApiHeaders(archive)) yield return header;
        }
        var symbols = new LuaProjectSymbols();
        int remaining = SafeHouseLuaLibraries.SourceLimit;
        foreach (var (path, data) in archive.Entries.OrderBy(k => k.Key, StringComparer.Ordinal))
        {
            if (guest)
            {
                if (!GuestWorkspace.Source(path) || !path.StartsWith("include/", StringComparison.Ordinal)) continue;
                string file = Path.GetFileName(path);
                string directive = $"#include \"{file}\"";
                string? preview = null;
                if (data.Length is > 0 and <= 65536)
                {
                    try { preview = archive.ReadText(path); }
                    catch (Exception issue) when (issue is ArgumentException or InvalidDataException) { }
                }
                yield return new(GameApiCatalog.Language.Library, file, directive,
                    T("Neem deze header op in een compatibel bronbestand. Ctrl+Spatie toont suggesties zodra clangd klaar is.",
                      "Include this header in a compatible source file. Use Ctrl+Space for suggestions once clangd is ready."),
                    path, directive, HeaderText: preview);
                continue;
            }

            if (!SafeHouseLuaLibraries.IsSource(path) || data.Length > remaining) continue;
            string id;
            string members;
            try
            {
                id = SafeHouseLuaLibraries.IdFromPath(path);
                var exports = symbols.Read(path, archive.ReadText(path)).Exports();
                members = string.Join("\n", exports.DistinctBy(e => e.Name)
                    .Select(e => $"library_{id}.{e.Signature}"));
            }
            catch (Exception issue) when (issue is ArgumentException or InvalidDataException)
            {
                // Incomplete or invalid text must not make unrelated API entries unavailable.
                continue;
            }
            remaining -= data.Length;
            string import = $"local library_{id} = require(\"{id}\")";
            yield return new(GameApiCatalog.Language.Library, id + ".lua", import,
                T("Importeer deze module in Runtime.lua. Typ daarna de naam van de variabele en een punt om leden te kiezen.",
                  "Import this module in Runtime.lua. Type the variable name and a dot to see its members."),
                path, import, members.Length == 0
                    ? T("Geen statisch herkenbare leden.", "No statically recognized members.")
                    : T("Geëxporteerde leden", "Exported members") + "\n" + members);
        }
    }

    private IEnumerable<GameApiCatalog.Entry> PublicApiHeaders(ProjectArchive? archive)
    {
        // Use the compiler's own headers. Never resolve a user-supplied path into the SDK.
        if (archive is null)
        {
            foreach (var key in SdkHeaders.All.OrderBy(k => k, StringComparer.Ordinal))
            {
                var name = Path.GetFileName(key);
                if (key == SdkHeaders.Prefix + "sly/" + name)
                    yield return Header(name, T(
                        "SDK-naslag. Open een C++-project om te zien welke functies bij de rol en de aangevraagde rechten horen.",
                        "SDK reference. Open a C++ project to see which calls match its role and requested permissions."));
            }
            yield break;
        }
        yield return Header("sdk.h", T("Hostaanroepen, foutcodes en callbacks.", "Host calls, status codes and callbacks."));
        // Match the kit fingerprint. New public helpers are visible even in a project
        // that has not requested their permissions yet. Keep role-specific headers scoped.
        foreach (var key in SdkHeaders.All.OrderBy(k => k, StringComparer.Ordinal))
        {
            var name = Path.GetFileName(key);
            if (key != SdkHeaders.Prefix + "sly/" + name ||
                name is "sdk.h" or "ui.h" or "behavior.h" or "frames.h" or "pose.h" or "motion.h"
                    or "panel.h" or "vehicle.h" or "object.h" or "menu.h" or "garage.h" or "style.h") continue;
            yield return Header(name, name switch
            {
                "debug.h" => T("Markeer onderbrekingspunten en volg waarden in de testwereld.", "Mark breakpoints and watch values in Test World."),
                "equipment.h" => T("Registreer een gadget in het oorspronkelijke menu van een personage.", "Register a gadget in a character's original menu."),
                "garage_control.h" => T("Bied voertuigen aan en bestuur de garage.", "Register vehicles and control the garage."),
                "level.h" => T("Maak zones, terrein en portalen.", "Create zones, terrain and portals."),
                "scene.h" => T("Plaats en verbind objecten en botsingsvormen.", "Spawn and attach objects and collision shapes."),
                "animation.h" => T("Speel animaties af en lees gewrichten uit.", "Play clips and inspect joints."),
                "assets.h" => T("Laad bestanden uit je mod.", "Load assets from your package."),
                "document.h" => T("Bouw HUD-schermen met focus en tekst.", "Create HUD documents with focus and text."),
                "lighting.h" => T("Maak en wijzig lichtbronnen.", "Create and update lights."),
                "environment.h" => T("Pas de lucht, mist, water en effecten aan.", "Set sky, fog, water and visual effects."),
                "gameplay.h" => T("Werk met taken, interacties, schade en AI.", "Work with tasks, interactions, damage and AI."),
                "material.h" => T("Koppel materialen en texturen aan een model.", "Bind materials and textures to a model."),
                "movement.h" => T("Verplaats spelers en objecten.", "Move players and entities."),
                "spatial.h" => T("Controleer zichtlijnen, botsingen en routes.", "Check lines of sight, collisions and routes."),
                "story.h" => T("Speel geluid, dialoog en scènes af.", "Play sound, dialogue and sequences."),
                _ => T("SDK-functies voor je mod.", "SDK functions for your mod.")
            });
        }
        if (GuestBehavior.Kind(archive) is not { } role)
        {
            yield return Header("ui.h", T("Teken je eigen HUD met ui.draw. Voeg ui.input toe voor een interactief menu.",
                "Draw your HUD with ui.draw. Add ui.input for an interactive menu."));
            yield break;
        }
        if (!GuestBehavior.Extended(archive)) yield break;
        yield return Header("behavior.h", T("Spelgedrag en callbacks. Gebruik de versie van je project als die aanwezig is.",
            "Behavior and callbacks. Use your project version when present."));
        if (GameApiCatalog.SupportsTypedFrames(archive))
            yield return Header("frames.h", T("Lees het frame met readFrame en stuur een passend antwoord met submitFrame.",
                "Read the current frame with readFrame and return the matching reply with submitFrame."));
        bool registration = GameApiCatalog.SupportsPartPoses(archive);
        if (registration)
        {
            yield return Header("pose.h", T("Kies eigen GLB-onderdelen met ModelLayout. Draai of verplaats ze per beeld met ModelPose.",
                "Select your own GLB parts in ModelLayout. Rotate or move them per frame with ModelPose."));
            yield return Header("motion.h", T("Cameraprofiel en deurscharnieren tijdens MotionProfile.",
                "Camera and hinge settings during MotionProfile."));
        }
        yield return Header("panel.h", T("HUD tekenen tijdens Presentation. Vereist hud.panel.",
            "Draw the HUD during Presentation. Requires hud.panel."));
        if (role == "coupe")
        {
            if (registration)
                yield return Header("vehicle.h", T("Plaatsing, deuren, water en aanrijdingen met bewakers. Bekijk vehicle::knockOutGuard.",
                    "Placement, doors, water and guard collisions. See vehicle::knockOutGuard."));
            if (GameApiCatalog.SupportsTypedFrames(archive))
                yield return Header("object.h", T("Testwereld voor lucht en water. Gebruik ObjectControl en kies DeckResult alleen voor een beloopbaar dek.",
                    "Test World flight and water controls. Use ObjectControl and reserve DeckResult for a walkable deck."));
            yield return Header("menu.h", T("Voertuigmenu tijdens MenuLayout. Vereist ui.menu.",
                "Vehicle menu during MenuLayout. Requires ui.menu."));
            if (registration)
                yield return Header("garage.h", T("Met garage::car geef je elk voertuig een categorie, naam en icoon. Vereist ui.menu.",
                    "Use garage::car to give each vehicle a category, name and icon. Requires ui.menu."));
        }
        if (role == "jetpack")
            yield return Header("style.h", T("Icoon en effect tijdens Appearance.", "Icon and trail during Appearance."));

        GameApiCatalog.Entry Header(string name, string description)
        {
            string? contents = null;
            try
            {
                contents = SdkHeaders.Read(SdkHeaders.Prefix + "sly/" + name);
            }
            catch (Exception issue) when (issue is IOException or UnauthorizedAccessException or InvalidDataException) { }
            var statement = $"#include <sly/{name}>";
            string note = contents == null ? T("De SDK-header ontbreekt of kon niet worden gecontroleerd. Herstel de SDK.",
                    "The SDK header is missing or could not be verified. Repair the SDK.")
                : archive == null ? T("Alleen-lezen. De header zelf verleent geen spelrechten.",
                    "Read only. A header does not grant game permissions.")
                : T("Alleen-lezen. Controleer in Deze mod welke functies het manifest aanvraagt.",
                    "Read only. Check This mod for the functions requested by the manifest.");
            if (contents != null && name is ("frames.h" or "pose.h" or "panel.h" or "vehicle.h" or "motion.h" or "style.h" or "object.h" or "menu.h" or "garage.h"))
                note += " " + T("Plaats deze include na behavior.h.", "Place this include after behavior.h.");
            return new(ApiLanguage.Library, name, statement, description, $"GuestSDK/include/sly/{name}",
                contents == null ? "" : statement, note, HeaderText: contents);
        }
    }

    private sealed record LibraryEdit(string Path, string Source, int Offset);

    private LibraryEdit? LibraryTarget(GameApiCatalog.Entry entry)
    {
        if (project is null || entry.Area != GameApiCatalog.Language.Library ||
            !project.Entries.ContainsKey(entry.Source)) return null;
        if (IsGuestProject)
        {
            string target = sourcePath is { } path && GuestWorkspace.Source(path)
                && Path.GetExtension(path) is ".cpp" or ".c" ? path : GuestWorkspace.MainSource(project);
            if (target.EndsWith(".c", StringComparison.Ordinal) && !entry.Source.EndsWith(".h", StringComparison.Ordinal))
                return null;
            var text = project.ReadText(target);
            var file = Regex.Escape(Path.GetFileName(entry.Source));
            if (Regex.IsMatch(text, @"(?m)^[ \t]*#[ \t]*include[ \t]*[""<](?:\./)?" + file + @"["">]", RegexOptions.IgnoreCase))
                return null;
            // Keep the existing include order. Do not insert inside a conditional or multiline comment.
            int offset = 0;
            foreach (Match match in Regex.Matches(text, @"\G[ \t]*#[ \t]*include[ \t]*(?:""[^""\r\n]+""|<[^>\r\n]+>)[ \t]*\r?\n"))
                offset = match.Index + match.Length;
            return new(target, text, offset);
        }

        const string runtime = SafeHouseLuaMods.ProjectSource;
        if (!project.Entries.ContainsKey(runtime) || project.Entries[runtime].Length > SafeHouseLuaLibraries.SourceLimit) return null;
        var source = project.ReadText(runtime);
        string module = SafeHouseLuaLibraries.IdFromPath(entry.Source);
        var tokens = LuaCallGraph.Tokenize(source, default, out _);
        for (int i = 0; i < tokens.Count; ++i)
        {
            if (tokens[i].Text == "library_" + module) return null;
            if (tokens[i].Text != "require" || i + 1 >= tokens.Count) continue;
            int argument = i + (tokens[i + 1].Text == "(" ? 2 : 1);
            if (argument < tokens.Count && tokens[argument] is { Kind: LuaCallGraph.TokenKind.String } token &&
                source[token.Start..token.End].Trim('\'', '"') == module) return null;
        }
        var update = entry.Example + (source.Contains("\r\n") ? "\r\n" : "\n") + source;
        if (Encoding.UTF8.GetByteCount(update) + project.Entries.Where(x => SafeHouseLuaLibraries.IsSource(x.Key))
            .Sum(x => (long)x.Value.Length) > SafeHouseLuaLibraries.SourceLimit) return null;
        return new(runtime, source, 0);
    }

    private void InsertLibrary(GameApiCatalog.Entry entry)
    {
        if (LibraryTarget(entry) is not { } target) return;
        OpenText(target.Path);
        if (sourcePath != target.Path || CodeEditor.IsReadOnly || CodeEditor.Text != target.Source) return;
        var text = entry.Example + (target.Source.Contains("\r\n") ? "\r\n" : "\n");
        using (CodeEditor.Document.RunUpdate()) CodeEditor.Document.Insert(target.Offset, text);
        JumpToGuestPosition(target.Offset + text.Length);
    }
}
