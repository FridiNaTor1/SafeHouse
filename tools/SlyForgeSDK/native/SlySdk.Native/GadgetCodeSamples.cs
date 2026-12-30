using System.IO;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace SlySdk.Native;

// A separate ABI 0.1 mod. The tuning project's original files stay untouched.
internal static class GadgetCodeSamples
{
    internal static ProjectArchive Create(int id, string name, int use, string region, string author)
    {
        if (id is < 6 or > 49 || region is not ("Europe" or "USA") ||
            (region == "Europe" && id == 37) || use is not (-1 or 1 or 2))
            throw new InvalidDataException("Choose a named gadget from this game's catalog.");

        // Do not embed unchecked game strings into source files or HUD text.
        string title = name is { Length: > 0 and <= 27 } &&
            name.All(c => char.IsAsciiLetterOrDigit(c) || c is ' ' or '\'' or '-' or '(' or ')')
            ? name : $"Gadget {id}";
        string edition = region == "Europe" ? "PAL" : "USA";
        string description = $"Sly 3 {edition} item {id}. " + (use == -1
            ? "React to availability changes for this passive item. It has no slot action."
            : "React to accepted slot actions and availability changes. Original controls and effects stay in the game.");
        var project = ProjectArchive.Create($"{title} - C++ observer", author, description);
        project.Manifest["id"] = $"gadget-{edition.ToLowerInvariant()}-{id}-observer";
        project.Manifest["regions"] = new JsonArray(region);
        GuestWorkspace.Initialize(project);

        var manifest = GuestWorkspace.Manifest;
        var options = JsonNode.Parse(project.ReadText(manifest))!.AsObject();
        options["permissions"]!.AsArray().Add(GuestLibrary.GadgetReadPermission);
        project.SetText(manifest, options.ToJsonString(new JsonSerializerOptions { WriteIndented = true }) + "\n");
        project.Entries.Remove("src/message.cpp");
        project.Entries.Remove("include/message.hpp");
        project.SetText("include/item.hpp", $$"""
            #pragma once
            // {{edition}} - {{title}}. Item IDs are separate from model and character IDs.
            constexpr unsigned itemId = {{id}}u;

            """);
        project.SetText(GuestWorkspace.CppMain, ControllerText(title, use));
        ProjectSession.Read(project).Write(project, "scripts", GuestWorkspace.CppMain);
        return project;
    }

    private static string ControllerText(string title, int use)
    {
        var release = use == 1 ? $$"""
            else if (seen && last.heldMask && !now.heldMask)
                sly::hud::message("{{title}} - released");

            """ : "";
        var input = use == -1 ? "// This item has no slot. Only its availability changes are observable." :
            $$"""
            // {{(use == 1 ? "Hold" : "Press")}} the assigned control. Native input checks still apply.
            // This serial counts accepted slot actions, even if an effect resolves later.
            if (seen && now.acceptedSerial != last.acceptedSerial)
                sly::hud::message("{{title}} - action accepted");
            {{release}}else if (seen && now.assignedMask != last.assignedMask) {
                // Bits 0 to 2 identify slots on the current character.
                if (now.assignedMask) sly::hud::message("{{title}} - equipped");
                else sly::hud::message("{{title}} - unequipped");
            }
            """;

        return $$"""
            #include <sly/sdk.h>
            #include "item.hpp"

            // Edit the messages or react to these changes in your own C++ code.
            // gadget.read never changes inventory, controls or the original effect.
            static sly::gadget::State last{};
            static bool seen = false;

            int sly_mod_init() { return SLY_OK; }

            void sly_mod_update(float) {
                sly::gadget::State now{};
                if (sly::gadget::state(itemId, now) != SLY_OK) return;

                {{input.Replace("\n", "\n    ")}}
                {{(use == -1 ? "" : "else ")}}if (!seen || now.owned != last.owned) {
                    // A mission may lend the item temporarily.
                    if (now.owned) sly::hud::message("{{title}} - available");
                    else sly::hud::message("{{title}} - unavailable");
                }
                last = now;
                seen = true;
            }

            // The host releases our HUD automatically. Imports are disabled during shutdown.
            void sly_mod_shutdown() {}

            """;
    }
}
