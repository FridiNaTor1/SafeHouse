#pragma once
// Asks the player about a Sly 3 mod with program code before it may run: who made it, for which editions, and what it
// can do. The game enforces the same list (Sly3-Release/runtime/command_rights.h, host.h).
#include "mod_guest.h"
#include "../ui/shell.h"
#include "../ui/widgets.h"

#include <algorithm>
#include <string_view>

namespace cane::ui {

struct ModAbility {
    const char* text;
    std::vector<std::string_view> permissions;
};

// Every permission of a package belongs to one line. scripts/test-mod-permissions.py compares this with the runtime.
inline const std::vector<ModAbility>& modAbilities() {
    static const std::vector<ModAbility> abilities = {
        {N_("Show text, panels and menus"), {"hud.write", "hud.panel", "ui.draw", "ui.menu", "dialogue.write", "interaction.write"}},
        {N_("Read the game's buttons, and take over the controls while its own menu is open"), {"input.read", "ui.input"}},
        {N_("Read what happens in the game (world, characters, gadgets, camera, language)"),
         {"world.read", "player.read", "entity.read", "gadget.read", "camera.read", "physics.read", "navigation.read",
          "localization.read", "events.subscribe", "vehicle.read", "assets.read", "render.read", "render.material.read",
          "animation.read"}},
        {N_("Move your character"), {"entity.write", "player.write", "physics.write"}},
        {N_("Control the camera and play scenes"), {"camera.write", "cinematic.write"}},
        {N_("Add its own objects and characters"), {"assets.write", "mesh.write", "animation.write", "ai.write", "gameplay.write"}},
        {N_("Add a gadget"), {"behavior.ability", "behavior.jetpack", "equipment.write"}},
        {N_("Add a vehicle"), {"behavior.vehicle", "behavior.coupe", "vehicle.write"}},
        {N_("Change light, colours, water and effects"), {"render.write", "render.material.write", "effects.write"}},
        {N_("Change levels, ground and checkpoints"), {"level.write", "terrain.write", "level.patch"}},
        {N_("Add missions"), {"mission.write"}},
        {N_("Play sounds and change the volume"), {"audio.write"}},
        {N_("Keep its own progress, apart from your saved games"), {"save.read", "save.write"}},
        {N_("Work together with other mods"), {"services.provide"}},
    };
    return abilities;
}

inline bool modAbilityCovers(const ModAbility& ability, std::string_view permission) {
    if (permission.starts_with("services.call.")) permission = "services.provide";
    return std::find(ability.permissions.begin(), ability.permissions.end(), permission) != ability.permissions.end();
}

class ModReviewDialog {
public:
    bool active() const { return bool(m_review); }
    void open(std::shared_ptr<modguest::Review> review, bool shaderImport = false) {
        m_review = std::move(review);
        m_shaderImport = shaderImport;
        m_pending = true;
    }

    // The review when the player allows the mod, once.
    std::shared_ptr<modguest::Review> draw() {
        if (!m_review) return {};
        const char* title = m_shaderImport ? tr("Review shader") : tr("Review mod");
        if (m_pending) {
            ImGui::OpenPopup(title);
            m_pending = false;
        }
        const auto* screen = ImGui::GetMainViewport();
        const float pageHeight = ImGui::GetWindowHeight();
        ImGui::SetNextWindowPos({screen->GetWorkCenter().x, ImGui::GetWindowPos().y + pageHeight * 0.5f}, ImGuiCond_Always, {0.5f, 0.5f});
        ImGui::SetNextWindowSize({std::min(px(680), screen->WorkSize.x - px(32)), std::min(px(620), pageHeight - px(24))});
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, px(12));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, px(1));
        bool open = true;
        const bool visible = ImGui::BeginPopupModal(title, &open, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoResize |
                                                                      ImGuiWindowFlags_NoMove);
        ImGui::PopStyleVar(2);
        if (!visible) {   // closed with the title bar's button
            m_review.reset();
            return {};
        }
        const auto& mod = *m_review;
        const bool fits = mod.runsHere;
        const char* allow = mod.staged.empty() ? tr("Allow and turn on") : tr("Install and turn on");
        const float width = ImGui::GetContentRegionAvail().x;
        const float buttons = measure(fonts().body, tr("Cancel")).x + measure(fonts().tab, allow).x + 4 * px(20) + px(8);
        const bool stacked = buttons > width;
        const float footer = controlHeight() + px(12) + (stacked ? controlHeight() + ImGui::GetStyle().ItemSpacing.y : 0);
        beginCard("mod-review", {0, -footer}, 14, true);
        // Keep the stick on the text while the modal's action buttons have focus.
        if (ImGui::IsWindowAppearing()) ImGui::SetScrollY(0.f);
        else padScrollHere(ImGuiFocusedFlags_RootAndChildWindows | ImGuiFocusedFlags_NoPopupHierarchy);
        textWrapped(mod.name.c_str(), fonts().heading, color::text);
        std::string line = std::string(tr("Version")) + " " + mod.version;
        if (!mod.author.empty()) line += " · " + mod.author;
        for (const auto& region : mod.regions) line += " · " + (region == "Europe" ? std::string("Europe (PAL)") : region);
        caption(line.c_str(), color::text2);
#ifdef CANE_MOBILE_GUEST
        caption(mod.id.c_str(), color::text2);
#endif
        if (!mod.description.empty()) {
            gap(4);
            textWrapped(mod.description.c_str(), fonts().body, color::text);
        }
        if (!fits) caption(tr("This mod is for another region of the game."), color::warning);
        if (mod.replaces) caption(tr("This replaces the installed version of this mod."), color::warning);
        gap(8);
        textWrapped(tr("This mod runs its own program code inside the game. It cannot reach your files, other programs or the internet."),
                    fonts().body, color::text2);
        gap(4);
        textWrapped(tr("It can:"), fonts().tab, color::text);
        for (const auto& ability : modAbilities())
            if (std::any_of(mod.permissions.begin(), mod.permissions.end(), [&](const auto& p) { return modAbilityCovers(ability, p); }))
                bullet(tr(ability.text));
        for (const auto& permission : mod.permissions)   // never hide one this launcher does not know
            if (permission != "runtime.basic" && std::none_of(modAbilities().begin(), modAbilities().end(),
                                                              [&](const auto& a) { return modAbilityCovers(a, permission); }))
                bullet(permission.c_str());
        if (!mod.levels.empty()) caption((std::string(tr("Changed levels")) + ": " + joined(mod.levels)).c_str(), color::text2);
        for (const auto& [edition, records] : mod.atmospheres) {
            std::string label = edition == "Europe" ? "Europe (PAL)" : edition;
            label += " · ";
            if (records.empty()) label += tr("No lighting changes");
            else label += std::string(tr("Lighting and environment")) + " · " + joined(records);
            textWrapped(label.c_str(), fonts().body, color::text2);
        }
        if (!mod.needs.empty()) {
            std::vector<std::string> needs;
            for (const auto& [id, version] : mod.needs) needs.push_back(version.empty() ? id : id + " " + version);
            caption((std::string(tr("Needs these mods")) + ": " + joined(needs)).c_str(), color::text2);
        }
        gap(6);
        caption(joined(mod.permissions).c_str());
        caption(("SHA-256 " + mod.digest).c_str());
        endCard();

        std::shared_ptr<modguest::Review> allowed;
        const bool back = ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false);
        const ImVec2 action{stacked ? width : 0.f, controlHeight()};
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.f, width - buttons));
        const bool cancel = button(tr("Cancel"), Tone::Secondary, action) || back || !open;
        if (!stacked) ImGui::SameLine(0, px(8));
        ImGui::BeginDisabled(!fits);
        if (button(allow, Tone::Primary, action) && !cancel) allowed = m_review;
        ImGui::EndDisabled();
        if (cancel || allowed) {
            ImGui::CloseCurrentPopup();
            m_review.reset();
        }
        ImGui::EndPopup();
        return allowed;
    }

private:
    static std::string joined(const std::vector<std::string>& parts) {
        std::string text;
        for (const auto& part : parts) text += (text.empty() ? "" : ", ") + part;
        return text;
    }
    static void bullet(const char* text) { textWrapped((std::string("•  ") + text).c_str(), fonts().body, color::text); }

    std::shared_ptr<modguest::Review> m_review;
    bool m_pending = false;
    bool m_shaderImport = false;
};

}  // namespace cane::ui
