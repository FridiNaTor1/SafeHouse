#pragma once
// The launcher's Editor page (desktop only: not in the Android / iOS launcher; CANE_LAUNCHER_EDITOR). Sly 2's map
// editor: the installed worlds read without running the game (editor/core/world.h), the editor projects (each a mod
// package, platform/mod_package.h), the installed packages; it starts the 3D editor (Sly2-Release --editor W) and the
// play test (Sly2-Release --mod-package P --world W). Sly 3 (the Sly 2 / Sly 3 switch, when Sly 3's worlds are
// installed as parts): the same with Sly3-Release, its gameplay objects listed by area. The page speaks the launcher's
// languages: its strings are in launcher/editor/lang (merged by launcher/l10n.h; scripts/test-launcher-l10n.py checks
// them). Design: Sly2-Release/notes/EDITOR_2026-11-12.md.
#include "../backend.h"
#include "../native_dialog.h"
#include "../ui/widgets.h"
#include "mod_archive.h"
#include "mod_config_editor.h"
#include "mod_covers.h"
#include "mod_sdk.h"
#include "mod_review.h"

#include "core/project.h"
#include "core/spawn.h"

#include <imgui/ImGuiFileDialog.h>
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <future>
#include <map>
#include <optional>
#include <string>
#include <tuple>
#include <vector>

namespace cane::ui {

class EditorPage {
public:
    enum class Mode { Editor, Sly3Mods };
    explicit EditorPage(LauncherBackend& backend, Mode mode = Mode::Editor) : m_backend(backend), m_mode(mode) {
        if (m_mode == Mode::Sly3Mods) {
            m_game = GameId::Sly3;
            return;
        }
        // (development / screenshots: SAFEHOUSE_EDITOR_GAME=sly3 starts on Sly 3, SAFEHOUSE_EDITOR_VIEW=gameplay on its data)
        if (const char* sz = std::getenv("SAFEHOUSE_EDITOR_GAME"); sz && std::strcmp(sz, "sly3") == 0) m_game = GameId::Sly3;
        if (const char* sz = std::getenv("SAFEHOUSE_EDITOR_VIEW"); sz && std::strcmp(sz, "gameplay") == 0) m_view = 1;
    }

    void open() { m_loaded = false; }
    void releaseGraphics() { m_modCovers.clear(); }

    void draw() {
        namespace ce = cane::editor;
        if (!m_loaded) load();
        pollModImport();
        if (m_mode == Mode::Sly3Mods) {
            heading("Sly 3");
            if (!m_error.empty()) textWrapped(m_error.c_str(), fonts().body, color::warning);
            else drawPackages();
            return;
        }
        heading(tr("Map Editor"));
        if (sly3Available()) {
            static const char* const kGames[] = {"Sly 2", "Sly 3"};
            int g = sly3() ? 1 : 0;
            ImGui::BeginDisabled(modBusy());
            const bool switched = segmented("ed-game", &g, kGames, px(260));
            ImGui::EndDisabled();
            if (switched) {
                m_game = g ? GameId::Sly3 : GameId::Sly2;
                m_world = -1;
                m_loaded = false;
                return;
            }
            gap(6);
        }
        if (sly3())
            caption(tr("Sly 3. Edit a world's objects in a 3D view drawn by the game (their options, curves, jobs, scripts, buttons and "
                       "what they trigger), then play it with your changes. Projects are mod packages that Sly 3 loads on every platform. "
                       "Experimental."));
        else
            caption(tr("Sly 2. Edit a world's objects in a 3D view drawn by the game, then play it with your changes. Projects are mod "
                       "packages that every SafeHouse version of Sly 2 loads (desktop, phones, Switch). Experimental."));
        gap(8);
        if (!m_error.empty()) {
            beginCard("ed-error");
            textWrapped(m_error.c_str(), fonts().body, color::warning);
            endCard();
            return;
        }
        const float w = ImGui::GetContentRegionAvail().x;
        const float left = std::floor(w * 0.36f);
        // ---- worlds
        beginCard("ed-worlds", {left, px(470)}, 16, true);
        overline(tr("Worlds"));
        for (std::size_t i = 0; i < m_inst.worlds.size(); ++i) {
            const ce::WorldEntry& e = m_inst.worlds[i];
            char label[160];
            std::snprintf(label, sizeof(label), "%s%s##w%d", e.episode ? (trf("Ep %d", e.episode) + "  ").c_str() : "", e.name.c_str(), e.record);
            if (ImGui::Selectable(label, int(i) == m_world)) selectWorld(int(i));
        }
        endCard();
        ImGui::SameLine(0, px(12));
        // ---- the world
        beginCard("ed-world", {0, px(470)}, 16, true);
        if (m_world >= 0) {
            const ce::WorldEntry& e = m_inst.worlds[std::size_t(m_world)];
            text(e.name.c_str(), fonts().tab);
            std::size_t cobj = 0, clevel = 0, cscript = 0;
            for (const ce::GroupInfo& g : m_index.groups) {
                cobj += g.objects.size();
                clevel += g.level;
                cscript += !g.scriptsPart.empty();
            }
            const std::string facts = (sly3() ? trf("world %d", e.record) : trf("record %d", e.record)) + "  |  " + e.code + "  |  " +
                                      trf("%zu groups (%zu level), %zu top-level objects, %zu script modules", m_index.groups.size(), clevel, cobj, cscript);
            caption(facts.c_str());
            gap(4);
            if (button(tr("Open in 3D editor"), Tone::Cta, {0, 0}, Icon::ChevronRight)) start3d(std::to_string(e.record), projectFor(e));
            ImGui::SameLine(0, px(8));
            if (button(tr("Play unmodified"), Tone::Secondary)) playTest(std::to_string(e.record), {});
            if (sly3()) {
                const char* const kViews[] = {tr("Groups"), tr("Gameplay data")};
                const float tabsMin = 2 * std::max(measure(fonts().tab, kViews[0]).x, measure(fonts().tab, kViews[1]).x) + px(26);
                const float rowEnd = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
                if (rowEnd - ImGui::GetItemRectMax().x >= tabsMin + px(8)) ImGui::SameLine(0, px(8));
                segmented("ed-view", &m_view, kViews, std::min(std::max(px(300), tabsMin), ImGui::GetContentRegionAvail().x));
            }
            gap(6);
            if (sly3() && m_view == 1) {
                drawGameplay();
                endCard();
                gap(12);
                drawProjects();
                return;
            }
            ImGui::SetNextItemWidth(-1);
            ImGui::InputTextWithHint("##edfilter", tr("Filter groups"), m_filter, sizeof(m_filter));
            if (ImGui::BeginTable("ed-groups", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingStretchProp, {0, 0})) {
                ImGui::TableSetupScrollFreeze(0, 1);
                ImGui::TableSetupColumn(tr("Group"));
                ImGui::TableSetupColumn(tr("Objects"), ImGuiTableColumnFlags_WidthFixed, px(90));
                ImGui::TableSetupColumn(tr("Scripts"), ImGuiTableColumnFlags_WidthFixed, px(80));
                ImGui::TableSetupColumn(tr("Classes"));
                ImGui::TableHeadersRow();
                const std::string filter = m_filter;
                for (const ce::GroupInfo& g : m_index.groups) {
                    if (!filter.empty() && g.name.find(filter) == std::string::npos) continue;
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    if (g.level) ImGui::TextColored(vec(color::cta), "%s", g.name.c_str());
                    else ImGui::TextUnformatted(g.name.c_str());
                    ImGui::TableNextColumn();
                    ImGui::Text("%zu", g.objects.size());
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(g.scriptsPart.empty() ? "-" : tr("yes"));
                    ImGui::TableNextColumn();
                    std::string classes;
                    for (std::size_t i = 0; i < g.classNames.size() && i < 4; ++i) classes += (i ? ", " : "") + g.classNames[i];
                    if (g.classNames.size() > 4) classes += ", ...";
                    ImGui::TextColored(vec(color::text2), "%s", classes.c_str());
                }
                ImGui::EndTable();
            }
        } else caption(tr("Choose a world."));
        endCard();
        gap(12);
        drawProjects();
        gap(12);
        drawPackages();
    }

private:
    // ---- projects and installed packages (the game's own: its save folder's Editor/ and Mods/Packages)
    void drawProjects() {
        namespace ce = cane::editor;
        beginCard("ed-projects", {0, 0}, 16);
        overline(tr("Projects"));
        ImGui::SetNextItemWidth(px(260));
        ImGui::InputTextWithHint("##edname", tr("New project name"), m_name, sizeof(m_name));
        ImGui::SameLine(0, px(8));
        if (button(tr("New project"), Tone::Secondary, {0, 0}, Icon::Plus) && m_name[0] && m_world >= 0) {
            ce::Project p;
            std::string error;
            const fs::path dir = projectsDir() / ce::pathOf(cane::mods::idFromName(m_name));
            if (fs::exists(dir)) m_status = tr("A project with that name exists.");
            else if (!p.create(dir, m_name, m_inst, error)) m_status = error;
            else {
                p.manifest.extra["editor"] = {{"world", m_inst.worlds[std::size_t(m_world)].record}};
                cane::mods::writeManifest(p.manifest, error);
                m_name[0] = 0;
                m_status = trf("Made %s.", p.manifest.name.c_str());
            }
            scanProjects();
        }
        if (m_projects.empty()) caption(tr("No projects yet. \"Open in 3D editor\" makes one for the world, or name one above."));
        for (const Proj& p : m_projects) {
            ImGui::PushID(p.dir.c_str());
            ImGui::Separator();
            text(p.name.c_str(), fonts().tab);
            ImGui::SameLine();
            const std::string info = "  " + p.id + "  |  " + trf("%zu changed parts", p.parts) + (p.world >= 0 ? "  |  " + trf("world %d", p.world) : !p.worldName.empty() ? "  |  " + p.worldName : std::string());
            ImGui::TextColored(vec(color::muted), "%s", info.c_str());
            const std::string world = !p.worldName.empty() && p.world < 0 ? p.worldName
                                      : std::to_string(p.world >= 0 ? p.world : m_world >= 0 ? m_inst.worlds[std::size_t(m_world)].record : sly3() ? 3 : 2);
            if (button(tr("Edit##project"), Tone::Primary, {0, px(32)})) start3d(world, p.dir);
            ImGui::SameLine(0, px(6));
            if (button(tr("Play test"), Tone::Cta, {0, px(32)})) playTest(world, p.dir);
            ImGui::SameLine(0, px(6));
            if (button(tr("Install##project"), Tone::Secondary, {0, px(32)})) packageAction(p, 0);
            ImGui::SameLine(0, px(6));
            if (button(tr("Export .zip"), Tone::Secondary, {0, px(32)})) packageAction(p, 1);
            ImGui::SameLine(0, px(6));
            if (button(tr("Open folder##project"), Tone::Quiet, {0, px(32)}, Icon::Folder)) cane::openFolder(cane::path(p.dir));
            ImGui::PopID();
        }
        endCard();
    }

    void drawPackages() {
        beginCard("ed-packages", {0, 0}, 16);
        overline(tr("Installed mod packages"));
        ImGui::BeginDisabled(modBusy());
        if (button(tr("Import mod…"), Tone::Secondary, {0, px(32)}, Icon::Folder)) startModPicker();
        ImGui::EndDisabled();
        if (sly3() && !modguest::supported()) caption(tr("Mods with program code do not run on this device. Other mods do."));
        if (m_modImport.valid()) caption(tr("Importing mod package…"));
        else if (m_sdk.busy() && (m_sdk.action() == modsdk::Action::Import || m_sdk.action() == modsdk::Action::Approve))
            caption(tr("Importing mod package…"));
        else if (m_sdk.busy() && m_sdk.action() != modsdk::Action::List) caption("SlyForge…");
        else if (m_packages.empty()) caption(tr("No installed mod packages."));
        if (sly3() && !m_status.empty()) caption(m_status.c_str(), color::text2);
        drawPackageCards();
        if (!m_conflicts.empty()) {
            gap(6);
            caption(tr("Mod conflicts"), color::warning);
            for (const auto& conflict : m_conflicts)
                caption(trf("%s overrides %s for %s", conflict.winner.c_str(), conflict.previous.c_str(), conflict.path.c_str()).c_str(), color::warning);
        }
        endCard();
        if (sly3()) {
            m_configEditor.draw(m_status);
            if (auto review = m_review.draw()) startSdk(modsdk::Action::Approve, {}, {}, std::move(review));
        }
        if (!sly3() && !m_status.empty()) {
            gap(6);
            caption(m_status.c_str(), color::text2);
        }
    }

    // ---- (Sly 3, read only) the world's gameplay objects by area, from its index: jobs, hacking, two-player, ...
    struct Area {
        const char* name;
        const char* note;
        std::vector<const char*> classes;
    };
    static const std::vector<Area>& sly3Areas() {
        static const std::vector<Area> a = {
            {N_("Jobs"), N_("missions and their tasks (the story's job graph), task counters"), {"MISSION", "TASK", "TASKCOUNTER"}},
            {N_("Buttons and switches"), N_("uses (what they trigger is edited in the 3D editor: task states, state machines, scripts), pads"),
             {"USE", "CARRYUSE", "PAD", "NEW_PAD_5E"}},
            {N_("Hacking"), N_("the hacking minigames' ships, enemies, pieces and docks"), {"HACKSO", "HACKSHIP", "HACKENEMY", "HACKPIECE", "HACKDOCK"}},
            {N_("Rides and vehicles"), N_("the RC car, planes, the dump truck, racers, the Guru's ride links"),
             {"VEHICLE", "NEW_SO_51", "NEW_SO_52", "NEW_SO_55", "NEW_LO_98", "NEW_ALO_7A"}},
            {N_("Two-player"), N_("booty stands (Cops and Robbers) and spawn points"), {"BOOTYSTAND", "SPAWNER"}},
            {N_("Pickups and progress"), N_("coins, charms, loot, clue bottles, power-ups, vaults, booty, checkpoints"),
             {"COIN", "CHARM", "LOOT", "CLUEBOTTLE", "PICKUP_6C", "NEW_PICKUP_BASE_6C", "POCKET", "VAULT", "BOOTY", "PRIZE", "CHECKPOINT", "SAFEHOUSE"}},
            {N_("Characters"), N_("the gang, guards and bosses placed in the world"),
             {"BENTLEY", "MURRAY", "GURU", "PENELOPE", "PANDA_KING", "DIMITRI", "CARMELITA", "RAJAN", "CONTESSA", "STEPGUARD",
              "GUNGUARD", "GUARD_3E", "GUARD_42", "GUARD_43"}},
            {N_("Traversal"), N_("paths, pipes, ledges, rails, spires, grips and climbing surfaces"),
             {"PATH", "PIPE", "LEDGE", "RAIL", "SPIRE", "GRIP", "CLIMBSURF", "CRAWLHOOK", "NAVPATH"}},
            {N_("Triggers and exits"), N_("volumes, triggers, exits, warps, lasers and barriers"),
             {"VOLTRIGGER", "VOLUME", "EXIT", "WARP", "LASER", "BARRIER"}},
        };
        return a;
    }
    void drawGameplay() {
        namespace ce = cane::editor;
        caption(tr("The objects of each gameplay area in this world (class, object number). Open the 3D editor to change them."), color::text2);
        if (!ImGui::BeginChild("ed-gameplay", {0, 0})) { ImGui::EndChild(); return; }
        for (const Area& area : sly3Areas()) {
            struct Hit { std::string cls, group; int oid; };
            std::vector<Hit> hits;
            for (const ce::GroupInfo& g : m_index.groups)
                for (std::size_t i = 0; i < g.objects.size() && i < g.classNames.size(); ++i)
                    for (const char* c : area.classes)
                        if (g.classNames[i] == c) hits.push_back({g.classNames[i], g.name, g.objects[i].oid});
            char head[160];
            std::snprintf(head, sizeof(head), "%s  (%zu)###%s", tr(area.name), hits.size(), area.name);
            if (!ImGui::CollapsingHeader(head, !hits.empty() && &area == &sly3Areas().front() ? ImGuiTreeNodeFlags_DefaultOpen : 0)) continue;
            ImGui::TextColored(vec(color::muted), "%s", tr(area.note));
            std::map<std::string, std::vector<const Hit*>> byClass;
            for (const Hit& h : hits) byClass[h.cls].push_back(&h);
            for (const auto& [cls, a] : byClass) {
                std::string oids;
                for (std::size_t i = 0; i < a.size() && i < 24; ++i) oids += (i ? " " : "") + std::to_string(a[i]->oid);
                if (a.size() > 24) oids += " ...";
                ImGui::TextColored(vec(color::cta), "%s", cls.c_str());
                ImGui::SameLine();
                ImGui::TextColored(vec(color::text2), "x%zu", a.size());
                ImGui::SameLine();
                ImGui::TextWrapped("%s", oids.c_str());
            }
        }
        ImGui::EndChild();
    }

    struct Proj {
        std::string dir, name, id;
        int world = -1;
        std::string worldName;   // (a project's own new world: named, its record depends on the packages loaded)
        std::size_t parts = 0;
    };
    struct Pkg {
        fs::path dir, cover;
        std::string name, id, version, author, description, warning;
        bool enabled = true;
        bool managedBySdk = false;
        bool configurable = false;
        std::optional<bool> sdkEnabled;
    };

    void drawPackageCards() {
        if (m_packages.empty()) return;
        gap(5);
        const auto flags = ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_PadOuterX;
        const auto toggleWidth = std::max(measure(fonts().body, tr("Enabled")).x, measure(fonts().body, tr("Disabled")).x);
        const auto stateWidth = sly3() ? std::max(toggleWidth + px(42), measure(fonts().body, "SlyForge").x + px(28))
                                       : toggleWidth + px(42);
        // At high UI scales keep the controls below the description instead of squeezing the text column.
        const bool compact = sly3() && ImGui::GetContentRegionAvail().x < stateWidth + px(420);
        if (!ImGui::BeginTable("ed-package-cards", compact ? 2 : 3, flags)) return;
        ImGui::TableSetupColumn("package art", ImGuiTableColumnFlags_WidthFixed, px(120));
        ImGui::TableSetupColumn("package information", ImGuiTableColumnFlags_WidthStretch);
        if (!compact) ImGui::TableSetupColumn("package state", ImGuiTableColumnFlags_WidthFixed, stateWidth);
        Pkg* change = nullptr;
        bool newState = false;
        for (auto& package : m_packages) {
            const auto directoryId = utf8(package.dir);
            ImGui::PushID(directoryId.c_str());
            ImGui::TableNextRow(ImGuiTableRowFlags_None, px(87));
            ImGui::TableSetColumnIndex(0);
            const bool openFromCover = drawPackageCover(package.cover, {px(112), px(70)}, true);
            ImGui::TableSetColumnIndex(1);
            textWrapped(package.name.c_str(), fonts().tab, color::text);
            std::string subtitle = package.version.empty() ? "" : std::string(tr("Version")) + " " + package.version;
            if (!package.author.empty()) {
                if (!subtitle.empty()) subtitle += " · ";
                subtitle += package.author;
            }
            if (!subtitle.empty()) caption(subtitle.c_str());
            if (!package.warning.empty()) caption(package.warning.c_str(), color::warning);
            const float available = ImGui::GetContentRegionAvail().x;
            if (button(tr("Mod details"), Tone::Quiet, {0, px(28)}, Icon::Info) || openFromCover)
                ImGui::OpenPopup(tr("Mod details"));
            if (sly3()) {
                const auto* edit = tr("Edit config");
                const float editWidth = measure(fonts().body, edit).x + px(18) + px(10) + 2 * px(12);
                if (ImGui::GetItemRectSize().x + px(6) + editWidth <= available) ImGui::SameLine(0, px(6));
                else tighten(6);
                ImGui::BeginDisabled(!package.configurable || modBusy());
                if (button(edit, Tone::Quiet, {std::min(editWidth, available), px(28)}, Icon::Cog))
                    m_configEditor.open(modsDir(), package.dir, package.id, package.name);
                if (!package.configurable && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                    ImGui::SetTooltip("%s", tr("This mod has no editable settings."));
                ImGui::EndDisabled();
            }
            drawPackageDetails(package);

            if (!compact) {
                ImGui::TableSetColumnIndex(2);
                ImGui::SetCursorPosY(ImGui::GetCursorPosY() + px(package.sdkEnabled ? 7 : 17));
            }
            if (package.managedBySdk) {
                // Without the runtime there is nothing to turn on (the card says so).
                if (modguest::supported()) {
                    ImGui::BeginDisabled(modBusy() || package.id.empty() || !package.sdkEnabled);
                    bool enabled = package.sdkEnabled.value_or(false);
                    const auto toggle = std::string(enabled ? tr("Enabled") : tr("Disabled")) + "###sdk-enabled";
                    if (ImGui::Checkbox(toggle.c_str(), &enabled))
                        startSdk(enabled ? modsdk::Action::Manage : modsdk::Action::Disable, package.id);
                    if (ImGui::IsItemHovered())
                        ImGui::SetTooltip("%s", package.sdkEnabled.value_or(false) ? tr("Disable this mod in all regions")
                                                                                   : tr("Review what this mod can do, then turn it on"));
                    ImGui::EndDisabled();
#ifdef _WIN32
                    if (!modsdk::findSdk().empty()) {
                        ImGui::BeginDisabled(modBusy() || package.id.empty());
                        if (button("SlyForge", Tone::Quiet, {0, px(28)})) startSdk(modsdk::Action::Manage, package.id);
                        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tr("Manage mods"));
                        ImGui::EndDisabled();
                    }
#endif
                }
                ImGui::PopID();
                continue;
            }
            bool enabled = package.enabled;
            const auto toggle = std::string(enabled ? tr("Enabled") : tr("Disabled")) + "###mod-enabled";
            if (ImGui::Checkbox(toggle.c_str(), &enabled)) {
                change = &package;
                newState = enabled;
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
        if (change) setEnabled(*change, newState);
    }

    bool drawPackageCover(const fs::path& path, ImVec2 size, bool interactive) {
        bool clicked = false;
        if (interactive) clicked = ImGui::InvisibleButton("mod-cover", size);
        else ImGui::Dummy(size);
        if (!ImGui::IsItemVisible()) return false;
        auto* dl = ImGui::GetWindowDrawList();
        const auto from = ImGui::GetItemRectMin();
        const auto to = ImGui::GetItemRectMax();
        const auto center = ImVec2{(from.x + to.x) * 0.5f, (from.y + to.y) * 0.5f};
        const float radius = px(7);
        const bool highlighted = interactive && (ImGui::IsItemHovered() || ImGui::IsItemFocused());
        dl->AddRectFilled(from, to, ink(color::raised), radius);
        if (const auto* picture = m_modCovers.get(path)) {
            const float width = std::min(size.x, size.y * picture->aspect());
            const float height = width / picture->aspect();
            dl->AddImageRounded(picture->im(), {center.x - width * 0.5f, center.y - height * 0.5f},
                {center.x + width * 0.5f, center.y + height * 0.5f}, {0, 0}, {1, 1}, IM_COL32_WHITE, radius);
        } else drawIcon(dl, Icon::Disc, center, px(28), ink(color::muted));
        dl->AddRect(from, to, ink(highlighted ? color::accent : color::border), radius, 0, px(1));
        if (highlighted && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tr("Mod details"));
        return clicked;
    }

    void drawPackageDetails(const Pkg& package) {
        const char* title = tr("Mod details");
        if (!ImGui::IsPopupOpen(title)) return;
        const auto screen = ImGui::GetMainViewport()->WorkSize;
        ImGui::SetNextWindowSize({std::min(px(520), screen.x * 0.90f), std::min(px(430), screen.y * 0.84f)}, ImGuiCond_Appearing);
        bool open = true;
        if (!ImGui::BeginPopupModal(title, &open, ImGuiWindowFlags_NoSavedSettings)) return;
        drawPackageCover(package.cover, {std::min(px(420), ImGui::GetContentRegionAvail().x), px(140)}, false);
        gap(7);
        textWrapped(package.name.c_str(), fonts().tab, color::text);
        if (!package.version.empty()) caption((std::string(tr("Version")) + " · " + package.version).c_str());
        if (!package.author.empty()) caption((std::string(tr("Author")) + " · " + package.author).c_str());
        if (!package.id.empty()) caption(package.id.c_str());
        if (!package.description.empty()) {
            gap(5);
            textWrapped(package.description.c_str(), fonts().body);
        }
        if (!package.warning.empty()) caption(package.warning.c_str(), color::warning);
        gap(8);
        if (button(tr("Close"), Tone::Quiet)) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    static const char* modPickerTitle() { return tr("Choose a mod archive"); }

    bool modBusy() const { return m_modPickerOpen || m_modImport.valid() || m_sdk.busy(); }

    void startSdk(modsdk::Action action, std::string id = {}, fs::path archive = {}, std::shared_ptr<modguest::Review> review = {}) {
        if (!sly3() || m_inst.game != "sly3" || m_sdk.busy()) return;
        const auto key = m_inst.region.empty() ? m_backend.selectedRegion(m_game) : regionKey(m_inst.region);
        if (key.empty()) return;
        if (action != modsdk::Action::List) m_status.clear();
        m_sdk.start({action, modsDir(), regionName(key), std::move(id), std::move(archive), std::move(review)});
    }

    void pollSdk() {
        using namespace modsdk;
        Result result;
        if (m_sdk.poll(result)) {
            if (m_sdk.action() == Action::List) {
                if (!m_refreshSdk) {
                    for (auto& package : m_packages) {
                        if (!package.managedBySdk) continue;
                        const auto found = result.enabled.find(package.id);
                        if (found != result.enabled.end()) package.sdkEnabled = found->second;
                        if (std::find(result.blocked.begin(), result.blocked.end(), package.id) != result.blocked.end())
                            package.warning = tr("Does not run: another mod is missing, or does the same.");
                    }
                }
            } else {
                switch (result.status) {
                    case Status::Missing: m_status = tr("This mod has program code, which does not run on this device."); break;
                    case Status::Cancelled: m_status = tr("Cancelled"); break;
                    case Status::Failed:
                        m_status = result.error.empty() ? tr("SlyForge could not complete the request.")
                                                        : trf("Could not use the mod: %s", result.error.c_str());
                        break;
                    case Status::Review: m_review.open(std::move(result.review)); break;
                    case Status::Done: m_status = m_sdk.action() == Action::Import ? tr("Mod installed.") : tr("Done"); break;
                }
                m_modCovers.clear();
                scanPackages();
            }
        }
        if (m_refreshSdk && !modBusy()) {
            m_refreshSdk = false;
            startSdk(Action::List);
        }
    }

    void startModPicker() {
        m_modPickerOpen = true;
        if (!m_modPicker.start(filedialog::Kind::OpenFile, modPickerTitle(), filedialog::startFolder({})))
            openModPicker();
    }

    void openModPicker() {
        ImGuiFileDialog::Instance()->OpenDialog("ed-mod-import", modPickerTitle(), ".sly3mod,.zip,.SLY3MOD,.ZIP",
            utf8(filedialog::startFolder({})), "", 1, nullptr, ImGuiFileDialogFlags_Modal);
    }

    void finishModPick(const std::string& selected) {
        m_modPickerOpen = false;
        if (selected.empty()) return;
        m_status.clear();
        m_modImport = std::async(std::launch::async,
            [file = cane::path(selected), mods = modsDir(), game = m_inst.game, region = m_inst.region, format = m_inst.filesFormat] {
                return cane::mods::importArchive(file, mods, game, region, format);
            });
    }

    void pollModImport() {
        pollSdk();
        if (m_modImport.valid() && m_modImport.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            try {
                const auto installed = m_modImport.get();
                m_status = trf("Installed: %s loads %s now (Mods/Packages).", sly3() ? "Sly 3" : "Sly 2", installed.id.c_str());
                scanProjects();
            } catch (const cane::mods::SdkReviewRequired& review) {
                startSdk(modsdk::Action::Import, {}, review.archive);
            } catch (const std::exception& e) {
                m_status = trf("Could not import the mod: %s", e.what());
            }
        }
        if (!m_modPickerOpen) return;
        if (const auto result = m_modPicker.poll()) {
            if (result->status == filedialog::Status::Unavailable || result->status == filedialog::Status::Failed)
                openModPicker();
            else {
                finishModPick(result->status == filedialog::Status::Chosen ? result->path : std::string{});
                return;
            }
        }
        auto* picker = ImGuiFileDialog::Instance();
        if (!picker->Display("ed-mod-import", ImGuiWindowFlags_NoCollapse, {px(650), px(400)}, {px(1100), px(760)})) return;
        const auto selected = picker->IsOk() ? picker->GetFilePathName() : std::string{};
        picker->Close();
        finishModPick(selected);
    }

    // (SAFEHOUSE_EDITOR_DATA=<a Sly 2 installation>, SAFEHOUSE_EDITOR_DATA3=<a Sly 3 installation: the disc image's folder
    // with Worlds/>: that one instead of the selected region's; development / screenshots)
    bool sly3() const { return m_game == GameId::Sly3; }
    const char* envData() const { return sly3() ? "SAFEHOUSE_EDITOR_DATA3" : "SAFEHOUSE_EDITOR_DATA"; }
    fs::path dataDir() const {
        if (const char* sz = std::getenv(envData()); sz && *sz) return cane::path(sz);
        return m_backend.dataDir(m_game);
    }
    // Both the converted installation and the older world index contain editable parts.
    bool sly3Available() const {
        if (const char* sz = std::getenv("SAFEHOUSE_EDITOR_DATA3"); sz && *sz) return true;
        if (!m_backend.assetsInstalled(GameId::Sly3)) return false;
        std::error_code ec;
        const auto dir = m_backend.dataDir(GameId::Sly3);
        return fs::is_regular_file(dir / "extraction_manifest.json", ec) ||
               fs::is_regular_file(dir / "Worlds" / "worlds.json", ec);
    }
    fs::path projectsDir() const { return m_backend.userDir(m_game) / "Editor" / (sly3() ? "Sly 3" : "Sly 2"); }
    fs::path modsDir() const { return m_backend.userDir(m_game) / "Mods"; }

    void load() {
        m_loaded = true;
        m_error.clear();
        if (!std::getenv(envData()) && !m_backend.assetsInstalled(m_game)) {
            m_error = sly3() ? tr("Install Sly 3 first (its game page).") : tr("Install Sly 2 first (its game page).");
            return;
        }
        if (!m_inst.open(dataDir(), m_error)) return;
        if (m_mode == Mode::Sly3Mods) {
            scanPackages();
            return;
        }
        if (m_world < 0 || m_world >= int(m_inst.worlds.size()))
            for (std::size_t i = 0; i < m_inst.worlds.size(); ++i)
                if (m_inst.worlds[i].record == (sly3() ? 3 : 2)) m_world = int(i);
        if (m_world >= 0) selectWorld(m_world);
        scanProjects();
    }

    void selectWorld(int i) {
        m_world = i;
        std::string error;
        if (!m_index.load(m_inst, m_inst.worlds[std::size_t(i)], error)) m_status = error;
    }

    void scanProjects() {
        scanPackages();
        if (m_mode == Mode::Sly3Mods) return;
        m_projects.clear();
        std::error_code ec;
        for (const auto& e : fs::directory_iterator(projectsDir(), ec)) {
            cane::mods::Manifest m;
            std::string error;
            if (!e.is_directory() || !cane::mods::readManifest(e.path(), m, error)) continue;
            Proj p;
            p.dir = cane::editor::utf8(e.path());
            p.name = m.name;
            p.id = m.id;
            if (m.extra.contains("editor")) p.world = m.extra["editor"].value("world", -1);
            if (p.world < 0 && !m.worlds.empty()) p.world = m.worlds[0].value("record", -1);
            if (p.world < 0 && !m.worlds.empty()) p.worldName = m.worlds[0].value("new_world", std::string());
            for (const auto& f : fs::recursive_directory_iterator(e.path() / cane::mods::kFilesFolder, ec))
                if (f.is_regular_file()) ++p.parts;
            m_projects.push_back(p);
        }
        std::sort(m_projects.begin(), m_projects.end(), [](const Proj& a, const Proj& b) { return a.name < b.name; });
    }

    // Format 3 permissions are bound to a digest. A folder rename cannot enable these packages, only a review can.
    static void readSdkDetails(Pkg& k) {
        k.managedBySdk = true;
        if (!modguest::supported()) k.warning = tr("This mod has program code, which does not run on this device.");
        std::error_code ec;
        const auto file = k.dir / cane::mods::kManifestName;
        if (fs::file_size(file, ec) > 65536 || ec) return;
        std::ifstream in(file);
        auto meta = nlohmann::json::parse(in, nullptr, false);
        if (!meta.is_object() || meta["format"] != cane::mods::kFormat || meta["format_version"] != 3 ||
            meta["game"] != "sly3" || !meta["id"].is_string()) return;
        const auto field = [&](const char* key) {
            return meta[key].is_string() ? meta[key].get<std::string>() : std::string{};
        };
        const auto id = field("id");
        if (!modsdk::validId(id) || k.dir.filename() != id || !modsdk::plainPath(k.dir, true)) return;
        k.id = id;
        k.configurable = cane::mods::config::hasConfig(k.dir);
        k.name = field("name");
        if (k.name.empty()) k.name = k.id;
        k.author = field("author");
        k.version = field("version");
        k.description = field("description");
        if (modguest::supported()) k.warning.clear();
        cane::mods::Manifest cover;
        cover.dir = k.dir;
        cover.extra = std::move(meta);
        k.cover = modCoverPath(cover);
        if (k.cover.empty()) k.cover = modsdk::sidecarCover(k.dir, k.id);
    }

    void scanPackages() {
        std::error_code ec;
        m_packages.clear();
        m_refreshSdk = false;
        for (const auto& e : fs::directory_iterator(modsDir() / cane::mods::kPackagesFolder, ec)) {
            if (!e.is_directory()) continue;
            const std::string folder = cane::editor::utf8(e.path().filename());
            if (folder.empty() || folder.front() == '.') continue;
            Pkg k;
            k.dir = e.path();
            k.enabled = !(folder.size() > 9 && folder.compare(folder.size() - 9, 9, ".disabled") == 0);
            cane::mods::Manifest m;
            std::string error;
            if (cane::mods::readManifest(e.path(), m, error)) {
                k.cover = modCoverPath(m);
                k.id = std::move(m.id);
                k.name = m.name.empty() ? k.id : std::move(m.name);
                k.version = std::move(m.version);
                k.author = std::move(m.author);
                k.description = std::move(m.description);
                k.warning = cane::mods::mismatch(m, m_inst.game, m_inst.region, m_inst.filesFormat);
            } else {
                k.name = folder;
                k.warning = std::move(error);
                if (sly3() && m.formatVersion == 3) {
                    readSdkDetails(k);
                    if (!k.id.empty()) m_refreshSdk = true;
                }
            }
            m_packages.push_back(std::move(k));
        }
        std::sort(m_packages.begin(), m_packages.end(), [](const Pkg& a, const Pkg& b) {
            return std::tie(a.name, a.dir) < std::tie(b.name, b.dir);
        });
        m_conflicts = cane::mods::findPackageConflicts(modsDir() / cane::mods::kPackagesFolder,
            m_inst.game, m_inst.region, m_inst.filesFormat, 20);
    }

    std::string projectFor(const cane::editor::WorldEntry& e) {
        for (const Proj& p : m_projects)
            if (p.world == e.record) return p.dir;
        // a new one for the world (the 3D editor makes it)
        return cane::editor::utf8(projectsDir() / cane::editor::pathOf(cane::mods::idFromName(e.name)));
    }

    std::vector<std::string> baseArgs() const {
        return {"--data-dir", utf8(dataDir()), "--user-dir", utf8(m_backend.userDir(m_game)), "--languages-dir",
                utf8(m_backend.languagesDir(m_game))};
    }

    void start3d(const std::string& world, const std::string& project) {
        std::vector<std::string> a = baseArgs();
        a.insert(a.end(), {"--editor", world, "--editor-project", project});
        a.insert(a.end(), {"--editor-language", l10n::current()});   // (the 3D editor's strings in the launcher's language)
        std::error_code ec;
        fs::create_directories(projectsDir(), ec);
        if (!cane::editor::spawnDetached(m_backend.binary(cane::game(m_game).runtime), a)) m_status = tr("The 3D editor did not start.");
        else m_status = tr("The 3D editor is starting in its own window.");
        m_loaded = false;   // (its projects again when it is closed and this page shown)
    }

    void playTest(const std::string& world, const std::string& project) {
        std::vector<std::string> a = baseArgs();
        if (!project.empty()) a.insert(a.end(), {"--mod-package", project});
        a.insert(a.end(), {"--world", world});
        const std::string name = sly3() ? "Sly 3" : "Sly 2";
        if (!cane::editor::spawnDetached(m_backend.binary(cane::game(m_game).runtime), a)) m_status = trf("%s did not start.", name.c_str());
        else m_status = project.empty() ? trf("%s is starting.", name.c_str()) : trf("%s is starting with the project loaded.", name.c_str());
    }

    void packageAction(const Proj& p, int action) {
        cane::editor::Project proj;
        std::string error;
        if (!proj.open(cane::path(p.dir), m_inst, error)) { m_status = error; return; }
        if (action == 0) {
            if (proj.install(modsDir(), error)) m_status = trf("Installed: %s loads %s now (Mods/Packages).", sly3() ? "Sly 3" : "Sly 2", proj.manifest.id.c_str());
            else m_status = error;
        } else {
            const fs::path zip = projectsDir() / cane::editor::pathOf(proj.manifest.id + ".zip");
            if (proj.exportZip(zip, error)) m_status = trf("Exported %s", utf8(zip).c_str());
            else m_status = error;
        }
        scanProjects();
    }

    void setEnabled(Pkg& k, bool on) {
        std::string folder = cane::editor::utf8(k.dir.filename());
        if (!on) folder += ".disabled";
        else if (folder.size() > 9) folder.resize(folder.size() - 9);
        std::error_code ec;
        fs::rename(k.dir, k.dir.parent_path() / cane::editor::pathOf(folder), ec);
        if (ec) m_status = ec.message();
        scanProjects();
    }

    LauncherBackend& m_backend;
    const Mode m_mode;
    GameId m_game = GameId::Sly2;
    int m_view = 0;   // (Sly 3) 0 the groups, 1 the gameplay data
    bool m_loaded = false;
    std::string m_error, m_status;
    cane::editor::Installation m_inst;
    cane::editor::WorldIndex m_index;
    int m_world = -1;
    char m_filter[64] = "";
    char m_name[64] = "";
    std::vector<Proj> m_projects;
    std::vector<Pkg> m_packages;
    std::vector<cane::mods::PackageConflict> m_conflicts;
    ModCoverCache m_modCovers;
    ModConfigEditor m_configEditor;
    filedialog::Async m_modPicker;
    bool m_modPickerOpen = false;
    std::future<cane::mods::Manifest> m_modImport;
    ModReviewDialog m_review;
    modsdk::Job m_sdk;
    bool m_refreshSdk = false;
};

}  // namespace cane::ui
