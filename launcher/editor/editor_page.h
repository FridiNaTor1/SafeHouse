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
#include "../../platform/sly3_mod_library.h"
#include "mod_config_editor.h"
#include "pack_picker.h"
#include "mod_covers.h"
#include "mod_play.h"
#include "mod_removal.h"
#include "mod_sdk.h"
#include "mod_review.h"

#include "core/project.h"
#include "core/spawn.h"

#include <imgui/ImGuiFileDialog.h>
#include <algorithm>
#include <cstring>
#include <deque>
#include <filesystem>
#include <future>
#include <map>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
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

    void open() {
        m_loaded = false;
        m_removal.reset();
        m_openRemoval = false;
    }

    // Only the desktop Sly 3 page offers the sample at startup and after an installation.
    // The library keeps one marker per profile, shared across all supported regions.
    void seedInstalledJetpack() {
#ifdef CANE_BUNDLED_JETPACK
        if (m_mode != Mode::Sly3Mods) return;
        const auto install = m_backend.installation(m_game, m_backend.selectedRegion(m_game));
        if (install && install->current)
            seedJetpack({modsDir(), regionName(install->region), sly3mods::filesFormat(install->dir)});
#endif
    }
    void releaseGraphics() { m_modCovers.clear(); }
    bool processingImport() const {
        return m_modImport.valid() || m_resources.busy() || m_sdk.busy() || m_refreshSdk;
    }
    bool importing() const {
        return m_pickerKind != PickerKind::Closed || m_modImport.valid() || m_resources.active() || m_review.active() ||
               !m_dropped.empty() || (m_sdk.busy() && m_sdk.action()!=modsdk::Action::List);
    }
    void queueDrops(std::vector<std::string> files) {
        // Review the loader first when both are dropped. A filename can
        // only affect the order, never the manifest checks or permissions.
        std::stable_partition(files.begin(),files.end(),[](const auto& file) {
            return mods::archive_detail::asciiLower(cane::utf8(cane::path(file).filename()))=="shader-engine.sly3mod";
        });
        for (auto& f:files) m_dropped.push_back(std::move(f));
    }
    static const char* dropHint() { return tr("Drop a .sly3mod file here or choose Import mod."); }

    std::function<void(modsdk::SeaLaunch)> playSea;
    std::function<void(modsdk::LevelLaunch)> playLevel;

    void draw(bool taskBusy = false) {
        namespace ce = cane::editor;
        m_taskBusy = taskBusy;
        if (!m_loaded) load();
        pollModImport();
        if (!m_error.empty()) m_dropped.clear();
        if (!m_dropPaused && !m_dropped.empty() && !modBusy() && !m_review.active() && !m_refreshSdk && GImGui->OpenPopupStack.empty()) {
            auto path=std::move(m_dropped.front());
            m_dropped.pop_front();
            finishModPick(path);
        }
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
        bool shaderEnabled=false;
        Pkg* engine=nullptr;
        const bool routeShaders=sly3() && supportsPackShaders();
        // AutoResizeY clips at the parent boundary. Give a long library a
        // real scroll range while keeping the page heading outside it.
        const bool libraryPage = m_mode == Mode::Sly3Mods;
        const float height = libraryPage ? std::max(px(124), ImGui::GetContentRegionAvail().y) : 0.f;
        beginCard("ed-packages", {0, height}, 16, true);
        // The side rail shares our flattened nav root. Keep Page/Home/End and
        // exhausted vertical arrows inside this list, never on a rail shortcut.
        auto& nav = *GImGui;
        auto* list = ImGui::GetCurrentWindow();
        const bool vertical = libraryPage && nav.NavWindow == list && nav.OpenPopupStack.empty() &&
            !nav.ActiveId && !nav.NavWindowingTarget && nav.NavMoveScoringItems &&
            !(nav.NavMoveFlags & ImGuiNavMoveFlags_IsTabbing) &&
            (nav.NavMoveDir == ImGuiDir_Up || nav.NavMoveDir == ImGuiDir_Down);
        const bool page = (nav.NavMoveFlags & ImGuiNavMoveFlags_IsPageMove) != 0;
        const bool jump = page || (nav.NavMoveFlags & ImGuiNavMoveFlags_ScrollToEdgeY);
        // ImGui scores page and edge jumps in the opposite direction.
        const bool down = (nav.NavMoveDir == ImGuiDir_Down) != jump;
        const float step = std::max(px(32), list->InnerClipRect.GetHeight() - px(48));
        const float target = page ? std::clamp(list->Scroll.y + (down ? step : -step), 0.f, list->ScrollMax.y)
                                  : down ? list->ScrollMax.y : 0.f;
        ImGuiID anchor = 0, scope = 0, finalRemove = 0;
        ImRect rect;
        const auto remember = [&](bool lastCompact = false) {
            if (!vertical || (anchor && !down)) return;
            const auto& item = nav.LastItemData;
            if (!item.ID || (item.InFlags & ImGuiItemFlags_Disabled)) return;
            ImRect next = item.NavRect;
            next.TranslateY(list->Scroll.y - target);
            if (!list->InnerClipRect.Contains(next)) return;
            anchor = item.ID;
            // Keep repeated Down from cycling between Details and Remove at
            // the compact list end. Left/Right, Tab and explicit clicks still work.
            if (lastCompact) finalRemove = ImGui::GetID(tr("Remove"));
            scope = nav.CurrentFocusScopeId;
            rect = ImGui::WindowRectAbsToRel(list, next);
        };

        overline(tr("Installed mod packages"));
        ImGui::BeginDisabled(modBusy());
        const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
        const float width = ImGui::GetContentRegionAvail().x;
        const float importWidth = measure(fonts().body, tr("Import mod…")).x + px(68);
        if (button(tr("Import mod…"), Tone::Secondary, {std::min(width, importWidth), px(32)}, Icon::Folder)) startModPicker();
        remember(); // Import, or a harmless details button. Never Remove or a toggle.
        if (libraryPage && m_packages.empty()) takeFocus(!input::tracker().lastWasMouse());
#ifdef CANE_BUNDLED_JETPACK
        if (sly3() && m_inst.game == "sly3" && !m_hasJetpack && (modRegion() == "Europe" || modRegion() == "USA")) {
            const float restoreWidth = measure(fonts().body, tr("Restore Jetpack")).x + px(52);
            if (importWidth + px(8) + restoreWidth <= width) ImGui::SameLine(0, px(8));
            if (button(tr("Restore Jetpack"), Tone::Quiet, {std::min(width, restoreWidth), px(32)}, Icon::Refresh)) {
                std::string error;
                const bool restored = modLibrary().restore(error);
                if (restored && m_mode == Mode::Sly3Mods) requestFocus();
                m_status = restored ? tr("Jetpack restored. It is off.") : tr("Could not install the Jetpack.");
                m_modCovers.clear();
                scanPackages();
            }
        }
#endif
        if (sly3()) {
            const auto& lang=slyforge::packs::labels(l10n::current());
            const auto next = [&](const char* label) {
                if (ImGui::GetItemRectMax().x + px(56) + measure(fonts().body,label).x < right)
                    ImGui::SameLine(0,px(8));
                return button(label, Tone::Secondary, {std::min(width, measure(fonts().body, label).x + px(48)), px(32)});
            };
            if (routeShaders) {
                // Keep the installed package in the inventory for grants and dependencies.
                // Its controls live with its looks, including when it is disabled.
                for (auto& package:m_packages) if (package.shader) { engine=&package; break; }
                shaderEnabled=engine && engine->sdkEnabled.value_or(false) && engine->warning.empty();
                const bool reveal=m_revealShader && !modBusy() && !m_refreshSdk && !m_review.active() &&
                                  m_dropped.empty() && GImGui->OpenPopupStack.empty();
                if (next(lang.shaders) || (reveal && engine)) {
                    if (engine) m_picker.openShaders(modsDir(),engine->dir,engine->name);
                    else m_picker.openShaders(modsDir());
                }
                if (reveal) m_revealShader=false;
                if (libraryPage && engine && m_packages.size()==1) takeFocus(!input::tracker().lastWasMouse());
            }
            if (next(lang.resources)) m_picker.open(modsDir());
        }
        ImGui::EndDisabled();
        if (sly3() && !modguest::supported()) caption(tr("Mods with program code do not run on this device. Other mods do."));
        if (m_sdk.busy() && (m_sdk.action() == modsdk::Action::ImportShader ||
                             (m_sdk.action() == modsdk::Action::Approve && m_shaderApproval)))
            caption(tr("Importing shader…"));
        else if (m_modImport.valid()) caption(tr("Importing mod package…"));
        else if (m_sdk.busy() && (m_sdk.action() == modsdk::Action::Import || m_sdk.action() == modsdk::Action::Approve))
            caption(tr("Importing mod package…"));
        else if (m_sdk.busy() && m_sdk.action() != modsdk::Action::List) caption("SlyForge…");
        else if (m_packages.empty() && !m_activePack) caption(tr("No installed mod packages."));
        if (sly3() && m_mode==Mode::Sly3Mods) {
            if (m_activePack) {
                const auto& lang=slyforge::packs::labels(l10n::current());
                textWrapped((std::string(lang.resources)+"  ·  "+m_activePack->name+"  "+m_activePack->version).c_str(),
                            fonts().tab,color::text);
                resourceDependency(*m_activePack,shaderEnabled);
            } else if (m_status.empty() && !modBusy()) caption(dropHint());
        }
        if (sly3() && !m_status.empty()) textWrapped(m_status.c_str(),fonts().body,m_statusError?color::warning:color::text2);
        if (m_dropPaused && !m_dropped.empty()) {
            caption(utf8(cane::path(m_dropped.front()).filename()).c_str(),color::text2);
            if (button(tr("Next"),Tone::Primary)) m_dropPaused=false;
            ImGui::SameLine();
            if (button(tr("Cancel"),Tone::Quiet)) {
                m_dropped.clear();
                m_dropPaused=false;
            }
        }
        drawPackageCards(remember,engine);
        if (!m_conflicts.empty()) {
            gap(6);
            caption(tr("Mod conflicts"), color::warning);
            for (const auto& conflict : m_conflicts)
                caption(trf("%s overrides %s for %s", conflict.winner.c_str(), conflict.previous.c_str(), conflict.path.c_str()).c_str(), color::warning);
        }
        if (vertical && nav.NavWindow == list && nav.OpenPopupStack.empty() &&
            (jump || !nav.NavMoveResultLocal.ID ||
             (down && finalRemove && nav.NavId == anchor && nav.NavMoveResultLocal.ID == finalRemove))) {
            ImGui::NavMoveRequestCancel();
            ImGui::SetScrollY(target);
            ImGui::SetNavID(anchor, ImGuiNavLayer_Main, scope, rect);
            nav.NavDisableHighlight = false;
            nav.NavDisableMouseHover = true;
        }
        if (libraryPage) padScrollHere();
        endCard();
        if (sly3()) {
            m_configEditor.draw(m_status);
            bool importShader=false;
            m_picker.draw(m_resources,shaderEnabled,[&] {
                drawShaderPackage(engine,importShader);
            });
            // The file dialog and reviews must open on the page, outside the picker ID stack.
            if (importShader) startModPicker(PickerKind::Shader);
            if (m_picker.saved) {
                m_picker.saved=false;
                m_status.clear();
                refreshSelectedPack();
            }
            if (m_resources.draw(modsDir(),shaderEnabled,m_status)) {
                m_statusError=false;
                scanPackages();
            }
            if (auto review = m_review.draw()) startSdk(modsdk::Action::Approve, {}, {}, std::move(review));
        }
        drawRemoval();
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
        bool removable = false;
        bool regional = false;
        bool shader = false;
        bool atmosphere = false;
        bool sea = false;
        bool level = false;
        std::optional<bool> sdkEnabled;
        std::string digest, dependent;
    };

    void drawShaderPackage(Pkg* engine,bool& importShader) {
        const float width=ImGui::GetContentRegionAvail().x;
        const auto action=[&](const char* label, Icon icon, Tone tone=Tone::Quiet) {
            const float size=std::min(width,measure(fonts().body,label).x+px(tone==Tone::Secondary ? 68 : 56));
            const float left=ImGui::GetCursorScreenPos().x;
            if (ImGui::GetItemRectMax().x+px(8)+size<=left+width) ImGui::SameLine(0,px(8));
            return button(label,tone,{size,px(32)},icon);
        };
        bool leave=false;
        if (engine) {
            if (!engine->warning.empty()) textWrapped(engine->warning.c_str(),fonts().body,color::warning);
            ImGui::BeginDisabled(modBusy() || !engine->sdkEnabled || !modguest::supported());
            bool on=engine->sdkEnabled.value_or(false);
            const auto toggle=std::string(on ? tr("Enabled") : tr("Disabled"))+"###shader-grant";
            if (ImGui::Checkbox(toggle.c_str(),&on)) {
                startSdk(on ? modsdk::Action::Manage : modsdk::Action::Disable,engine->id);
                leave=true;
            }
            ImGui::EndDisabled();
            if (action(tr("Mod details"),Icon::Info)) ImGui::OpenPopup(tr("Mod details"));
            drawPackageDetails(*engine);
        }
        ImGui::BeginDisabled(modBusy());
        if (action(tr("Import shader…"),Icon::Folder,Tone::Secondary)) {
            importShader=true;
            leave=true;
        }
        if (engine && ImGui::TreeNode(tr("Manage mods"))) {
            textWrapped(engine->name.c_str(),fonts().tab,color::text);
            if (engine->configurable && action(tr("Edit config"),Icon::Cog)) {
                m_configEditor.open(modsDir(),engine->dir,engine->id,engine->name);
                leave=true;
            }
#ifdef _WIN32
            if (modguest::supported() && !modsdk::findSdk().empty() && action("SlyForge",Icon::None)) {
                startSdk(modsdk::Action::OpenSdk,engine->id);
                leave=true;
            }
#endif
            if (engine->removable && !m_refreshSdk && action(tr("Remove"),Icon::Trash)) {
                requestRemoval(*engine);
                leave=true;
            }
            ImGui::TreePop();
        }
        ImGui::EndDisabled();
        if (leave) ImGui::CloseCurrentPopup();
    }

    template<class Remember> void drawPackageCards(const Remember& remember,const Pkg* engine) {
        if (m_packages.size()==(engine ? 1u : 0u)) return;
        const auto last=std::find_if(m_packages.rbegin(),m_packages.rend(),
            [engine](const Pkg& package) { return &package!=engine; });
        gap(5);
        const auto flags = ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_PadOuterX;
        const auto toggleWidth = std::max(measure(fonts().body, tr("Enabled")).x, measure(fonts().body, tr("Disabled")).x);
        const float stateWidth = std::max({toggleWidth + ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x + px(4),
                                           measure(fonts().body, "SlyForge").x + px(28), measure(fonts().body, tr("Remove")).x + px(56)});
        const auto detailsWidth = measure(fonts().body, tr("Mod details")).x + px(52);
        const auto editWidth = measure(fonts().body, tr("Edit config")).x + px(52);
        // At high text scales the controls fit under the cover, leaving room for the translated labels.
        const float width = ImGui::GetContentRegionAvail().x;
        const bool compact = width < stateWidth + px(420);
        const float minimum = std::max(measure(fonts().caption, tr("Mod details")).x, measure(fonts().caption, tr("Edit config")).x);
        const bool stacked = compact && width < stateWidth + minimum + px(52);
        if (!ImGui::BeginTable("ed-package-cards", stacked ? 1 : compact ? 2 : 3, flags)) return;
        if (!stacked) ImGui::TableSetupColumn("package art", ImGuiTableColumnFlags_WidthFixed, compact ? stateWidth : px(120));
        ImGui::TableSetupColumn("package information", ImGuiTableColumnFlags_WidthStretch);
        if (!compact) ImGui::TableSetupColumn("package state", ImGuiTableColumnFlags_WidthFixed, stateWidth);
        Pkg* change = nullptr;
        bool newState = false;
        for (auto& package : m_packages) {
            if (&package==engine) continue;
            const auto directoryId = utf8(package.dir);
            ImGui::PushID(directoryId.c_str());
            ImGui::TableNextRow(ImGuiTableRowFlags_None, px(87));
            ImGui::TableSetColumnIndex(0);
            if (compact) ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {px(6), px(5)});
            const auto coverSize = compact ? ImVec2{std::min(stateWidth, ImGui::GetContentRegionAvail().x), px(50)} : ImVec2{px(112), px(70)};
            const bool openFromCover = drawPackageCover(package, coverSize, true);
            if (compact && m_mode == Mode::Sly3Mods &&
                ImGui::GetCurrentWindow()->ClipRect.Contains(GImGui->LastItemData.Rect))
                takeFocus(!input::tracker().lastWasMouse());
            if (compact) drawPackageActions(package, stateWidth, change, newState);
            if (!stacked) ImGui::TableSetColumnIndex(1);
            textWrapped(package.name.c_str(), fonts().tab, color::text);
            std::string subtitle = package.version.empty() ? "" : std::string(tr("Version")) + " " + package.version;
            if (!package.author.empty()) {
                if (!subtitle.empty()) subtitle += " · ";
                subtitle += package.author;
            }
            if (!subtitle.empty()) caption(subtitle.c_str());
            if (package.atmosphere)
                caption((std::string(tr("Lighting and environment"))+" · "+tr("Changed levels")).c_str(),color::text2);
            if (!package.warning.empty()) caption(package.warning.c_str(), color::warning);
            const float available = ImGui::GetContentRegionAvail().x;
            const bool icons = !compact || minimum + px(40) <= available;
            if ((playLevel && package.level) ||
                (playSea && modguest::supported() && package.sea && package.sdkEnabled.value_or(false) && !package.digest.empty())) {
                ImGui::BeginDisabled(modBusy() || m_refreshSdk || !package.enabled || !package.warning.empty());
                const float playWidth = std::max(px(138), measure(fonts().tab, tr("Play")).x + px(68));
                if (button(tr("Play"), Tone::Cta, {std::min(available, playWidth), px(34)}, icons ? Icon::Play : Icon::None)) {
                    if (package.level) playLevel({package.id, modRegion()});
                    else playSea({package.id, package.digest, modRegion(), l10n::current()});
                }
                ImGui::EndDisabled();
            }
            if (button(tr("Mod details"), Tone::Quiet, {std::min(detailsWidth, available), px(28)},
                       icons ? Icon::Info : Icon::None) || openFromCover)
                ImGui::OpenPopup(tr("Mod details"));
            remember(compact && &package == &*last);
            // The import button can be disabled while permissions are loading. Details remain safe to focus.
            if (m_mode == Mode::Sly3Mods) takeFocus(!input::tracker().lastWasMouse());
            if (sly3() && !package.level) {
                const auto* edit = tr("Edit config");
                if (ImGui::GetItemRectSize().x + px(6) + editWidth <= available) ImGui::SameLine(0, px(6));
                else if (!compact) tighten(6);
                ImGui::BeginDisabled(!package.configurable || modBusy());
                if (button(edit, Tone::Quiet, {std::min(editWidth, available), px(28)}, icons ? Icon::Cog : Icon::None))
                    m_configEditor.open(modsDir(), package.dir, package.id, package.name);
                if (!package.configurable && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                    ImGui::SetTooltip("%s", tr("This mod has no editable settings."));
                ImGui::EndDisabled();
            }
            drawPackageDetails(package);

            if (compact) ImGui::PopStyleVar();
            else {
                ImGui::TableSetColumnIndex(2);
                ImGui::SetCursorPosY(ImGui::GetCursorPosY() + px(4));
                drawPackageActions(package, stateWidth, change, newState);
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
        if (change) setEnabled(*change, newState);
    }

    void drawPackageActions(Pkg& package, float stateWidth, Pkg*& change, bool& newState) {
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
                    if (button("SlyForge", Tone::Quiet, {std::min(stateWidth, ImGui::GetContentRegionAvail().x), px(28)}))
                        startSdk(modsdk::Action::OpenSdk, package.id);
                    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tr("Manage mods"));
                    ImGui::EndDisabled();
                }
#endif
            }
        } else {
            bool enabled = package.enabled;
            const auto toggle = std::string(enabled ? tr("Enabled") : tr("Disabled")) + "###mod-enabled";
            ImGui::BeginDisabled(modBusy());
            if (ImGui::Checkbox(toggle.c_str(), &enabled)) {
                change = &package;
                newState = enabled;
            }
            ImGui::EndDisabled();
        }
        if (package.removable) {
            ImGui::BeginDisabled(modBusy() || (package.managedBySdk && m_refreshSdk));
            if (button(tr("Remove"), Tone::Quiet, {std::min(stateWidth, ImGui::GetContentRegionAvail().x), px(28)}, Icon::Trash)) {
                // Mouse-wheel scrolling can leave keyboard focus on an off-screen row.
                if (m_mode != Mode::Sly3Mods || ImGui::GetCurrentWindow()->ClipRect.Contains(GImGui->LastItemData.Rect))
                    requestRemoval(package);
            }
            ImGui::EndDisabled();
        }
    }

    bool drawPackageCover(const Pkg& package, ImVec2 size, bool interactive) {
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
        if (const auto* picture = m_modCovers.get(package.cover)) {
            const float width = std::min(size.x, size.y * picture->aspect());
            const float height = width / picture->aspect();
            dl->AddImageRounded(picture->im(), {center.x - width * 0.5f, center.y - height * 0.5f},
                {center.x + width * 0.5f, center.y + height * 0.5f}, {0, 0}, {1, 1}, IM_COL32_WHITE, radius);
        } else if (package.managedBySdk && package.id==slyforge::packs::engine) {
            // A loader can serve many presets. Use a neutral layers glyph
            // without changing the package or its approval digest.
            const float s=std::min(size.x,size.y)/64.f;
            auto pt=[&](float x,float y) { return ImVec2{center.x+s*x,center.y+s*y}; };
            const auto layer=[&](float y,ImU32 left,ImU32 right) {
                const auto top=pt(0,y-9), bottom=pt(0,y+9);
                dl->AddTriangleFilled(top,bottom,pt(-22,y),left);
                dl->AddTriangleFilled(top,pt(22,y),bottom,right);
            };
            layer(12,IM_COL32(46,102,220,255),IM_COL32(31,70,169,255));
            layer(1,IM_COL32(59,188,255,255),IM_COL32(29,145,230,255));
            layer(-10,IM_COL32(183,250,255,255),IM_COL32(113,225,249,255));
            const auto glow=IM_COL32(255,209,87,255);
            dl->AddQuadFilled(pt(19,-23),pt(21,-16),pt(19,-9),pt(17,-16),glow);
            dl->AddQuadFilled(pt(12,-16),pt(19,-18),pt(26,-16),pt(19,-14),glow);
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
        drawPackageCover(package, {std::min(px(420), ImGui::GetContentRegionAvail().x), px(140)}, false);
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

    std::string modRegion() const {
        return regionName(sdkRegion());
    }
    sly3mods::Library modLibrary() const {
        return {modsDir(), modRegion(), m_inst.filesFormat};
    }
    void seedJetpack(sly3mods::Library library) {
        std::string error;
        if (!library.seed(error)) m_status = tr("Could not install the Jetpack.");
    }

    static const char* removalFailed() {
        return tr("Could not remove the mod. Close the game and check the package files.");
    }

    void requestRemoval(const Pkg& package) {
        m_removal = package;
        m_removalProblem.clear();
        m_legacyReview.clear();
        if (package.managedBySdk) {
            if (package.digest.empty()) m_removalProblem = m_sdkStatus == modsdk::Status::Failed || modguest::supported() ?
                removalFailed() : tr("Install the latest SlyForge SDK to manage these mods.");
        } else {
            m_legacyReview = modremoval::reviewLegacy(modsDir(), package.dir, package.id, m_inst.game);
            if (m_legacyReview.empty()) m_removalProblem = removalFailed();
            else try {
                m_removal->dependent = modremoval::legacyDependent(package.dir.parent_path(), package.id);
            } catch (const std::exception&) {
                m_removalProblem = removalFailed();
            }
        }
        if (!m_removal->dependent.empty())
            m_removalProblem = trf("Disable %s first. It needs this mod.", m_removal->dependent.c_str());
        m_openRemoval = true;
    }

    // The sample may have been imported manually, without a first-run marker.
    // A confirmed removal must survive a restart until the player chooses Restore.
    bool rememberSampleRemoval() const try {
        if (!sly3() || m_removal->id != sly3mods::kJetpack) return true;
        const auto samples = modsDir() / ".samples";
        mods::config::ensureDirectory(samples);
        const auto marker = samples / sly3mods::kJetpack;
        if (fs::exists(fs::symlink_status(marker))) {
            mods::config::safePath(marker);
            return fs::is_regular_file(marker);
        }
        mods::config::writeAtomic(marker, "Offered once. Removing the sample is permanent until a manual import.\n");
        return true;
    } catch (const std::exception&) {
        return false;
    }

    // Draw outside the table so sorting, clipping or an SDK refresh cannot move the confirmation to another row.
    void drawRemoval() {
        if (!m_removal) return;
        const char* title = tr("Remove mod?");
        if (m_openRemoval) {
            ImGui::OpenPopup(title);
            m_openRemoval = false;
        }
        const auto* screen = ImGui::GetMainViewport();
        const float pageHeight = ImGui::GetWindowHeight();
        ImGui::SetNextWindowPos({screen->GetWorkCenter().x, ImGui::GetWindowPos().y + pageHeight * .5f},
                                ImGuiCond_Always, {.5f, .5f});
        ImGui::SetNextWindowSize({std::min(px(520), screen->WorkSize.x - px(32)), std::min(px(300), pageHeight - px(24))});
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {px(18), px(16)});
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, px(12));
        const bool visible = ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                                                                  ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoTitleBar);
        ImGui::PopStyleVar(2);
        if (!visible) {
            m_removal.reset();
            return;
        }
        heading(title);
        const bool blocked = !m_removalProblem.empty();
        beginCard("mod-removal", {0, -controlHeight() - ImGui::GetStyle().ItemSpacing.y}, 12, true);
        if (ImGui::IsWindowAppearing()) ImGui::SetScrollY(0);
        textWrapped(m_removal->name.c_str(), fonts().tab, color::text);
        caption((m_removal->id + (m_removal->version.empty() ? "" : " · " + m_removal->version)).c_str());
        if (blocked) textWrapped(m_removalProblem.c_str(), fonts().body, color::warning);
        else textWrapped(m_removal->managedBySdk ?
            tr("The mod, permissions and previous versions will be removed for all regions. Saves and settings are kept.") :
            tr("The mod moves to Mods/Removed for all regions. Saves and settings are kept."), fonts().body);
        endCard();
        const float width = std::floor((ImGui::GetContentRegionAvail().x - px(12)) * .5f);
        const bool cancel = button(blocked ? tr("Close") : tr("Cancel"), Tone::Secondary, {width, 0}) ||
                            ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false);
        if (ImGui::IsWindowAppearing())
            setFocus(GImGui->LastItemData.ID, ImGui::GetCurrentWindow(), !input::tracker().lastWasMouse());
        bool remove = false;
        if (!blocked && !cancel) {
            ImGui::SameLine(0, px(12));
            ImGui::BeginDisabled(modBusy());
            remove = button(tr("Remove"), Tone::Danger, {width, 0}, Icon::Trash);
            ImGui::EndDisabled();
        }
        if (cancel || remove) {
            ImGui::CloseCurrentPopup();
            if (remove) {
                if (!rememberSampleRemoval()) m_status = removalFailed();
                else if (m_removal->managedBySdk)
                    startSdk(modsdk::Action::Remove, m_removal->id, {}, {}, m_removal->digest);
                else {
                    const bool removed = modremoval::retireLegacy(modsDir(), m_removal->dir, m_removal->id, m_inst.game, m_legacyReview);
                    if (removed && m_mode == Mode::Sly3Mods) requestFocus();
                    m_status = removed ? tr("Mod removed.") : removalFailed();
                    m_modCovers.clear();
                    scanPackages();
                }
            }
            m_removal.reset();
        }
        ImGui::EndPopup();
    }

    enum class PickerKind { Closed, Mod, Shader };
    const char* modPickerTitle() const {
        return m_pickerKind == PickerKind::Shader ? tr("Choose a shader package (.sly3mod or .zip)") : tr("Choose a mod archive");
    }

    bool modBusy() const {
        return (sly3() && m_taskBusy) || m_pickerKind != PickerKind::Closed || m_modImport.valid() || m_sdk.busy() || m_resources.active();
    }

    std::string sdkRegion() const {
        return m_inst.region.empty() ? m_backend.selectedRegion(m_game) : regionKey(m_inst.region);
    }

    void startSdk(modsdk::Action action, std::string id = {}, fs::path archive = {},
                  std::shared_ptr<modguest::Review> review = {}, std::string digest = {}) {
        if (!sly3() || m_inst.game != "sly3" || m_sdk.busy()) return;
        const auto key = sdkRegion();
        if (action == modsdk::Action::Remove && !modguest::supported() && key != "europe" && key != "usa") {
            m_status = tr("Select Europe or USA for Sly 3 first.");
            return;
        }
        if (key.empty()) return;
        if (action != modsdk::Action::List) { m_status.clear(); m_statusError=false; }
        const bool regional = std::any_of(m_packages.begin(), m_packages.end(), [](const Pkg& p) { return p.regional; });
        if (action==modsdk::Action::Approve)
            m_shaderApproval=review && review->id==slyforge::packs::engine;
        m_sdk.start({action, modsDir(), regionName(key), std::move(id), std::move(archive), std::move(review),
                     std::move(digest), regional});
    }

    void pollSdk() {
        using namespace modsdk;
        Result result;
        if (m_sdk.poll(result)) {
            if (m_sdk.action() == Action::List) {
                if (!m_refreshSdk) {
                    m_sdkStatus = result.status;
                    for (auto& package : m_packages) {
                        if (!package.managedBySdk) continue;
                        const auto found = result.enabled.find(package.id);
                        if (found != result.enabled.end()) package.sdkEnabled = found->second;
                        if (std::find(result.blocked.begin(), result.blocked.end(), package.id) != result.blocked.end())
                            package.warning = tr("Does not run: another mod is missing, or does the same.");
                        package.sea = package.sea && result.sea.contains(package.id);
                        if (auto it = result.digests.find(package.id); it != result.digests.end()) package.digest = it->second;
                        if (auto it = result.dependents.find(package.id); it != result.dependents.end()) package.dependent = it->second;
                    }
                }
            } else {
                if (m_sdk.action()==Action::Approve) {
                    if (m_shaderApproval && result.status==Status::Done) m_revealShader=true;
                    m_shaderApproval=false;
                }
                switch (result.status) {
                    case Status::Missing:
                        m_status = m_sdk.action() == Action::Remove ? tr("Install the latest SlyForge SDK to manage these mods.")
                                                                   : tr("This mod has program code, which does not run on this device.");
                        break;
                    case Status::Cancelled: m_status = tr("Cancelled"); break;
                    case Status::NotShader:
                        m_status = tr("This is not a shader package. Import other packages under Mods.");
                        break;
                    case Status::Failed:
                        if (m_sdk.action() == Action::Remove) m_status = removalFailed();
                        else if (m_sdk.action() == Action::ImportShader && !result.error.empty())
                            m_status = trf("Could not import the shader: %s", result.error.c_str());
                        else m_status = result.error.empty() ? tr("SlyForge could not complete the request.")
                                                             : trf("Could not use the mod: %s", result.error.c_str());
                        break;
                    case Status::Review:
                        m_review.open(std::move(result.review), m_sdk.action() == Action::ImportShader);
                        return;
                    case Status::Done:
                        if (m_sdk.action() == Action::Remove) {
                            if (m_mode == Mode::Sly3Mods) requestFocus();
                            m_status = result.cleanupPending ? tr("Mod removed. Some files are still in use.") : tr("Mod removed.");
                        } else m_status = m_sdk.action() == Action::Import ? tr("Mod installed.") : tr("Done");
                        break;
                }
                if (result.status==Status::Failed || result.status==Status::Missing || result.status==Status::NotShader) {
                    m_statusError=true;
                    m_dropPaused=!m_dropped.empty();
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

    void startModPicker(PickerKind kind = PickerKind::Mod) {
        m_pickerKind = kind;
        if (!m_modPicker.start(filedialog::Kind::OpenFile, modPickerTitle(), filedialog::startFolder({})))
            openModPicker();
    }

    void openModPicker() {
        ImGuiFileDialog::Instance()->OpenDialog("ed-mod-import", modPickerTitle(), ".sly3mod,.zip,.SLY3MOD,.ZIP",
            utf8(filedialog::startFolder({})), "", 1, nullptr, ImGuiFileDialogFlags_Modal);
    }

    void finishModPick(const std::string& selected) {
        // Consume the mode even on cancellation. Dropped files never inherit a picker.
        const auto kind = std::exchange(m_pickerKind, PickerKind::Closed);
        if (selected.empty()) return;
        if (kind == PickerKind::Shader) {
            // Never route a shader selection to the legacy installer or resource pack importer.
            startSdk(modsdk::Action::ImportShader, {}, cane::path(selected));
            return;
        }
        m_status.clear();
        m_statusError=false;
        m_modImport = std::async(std::launch::async,
            [file = cane::path(selected), mods = modsDir(), game = m_inst.game, region = m_inst.region,
             key = sly3()?modRegion():std::string{}, format = m_inst.filesFormat] {
                return cane::mods::importArchive(file, mods, game, region, format, [&](auto& archive) {
                    throw ResourceReady{packsui::reviewInstall(archive,file,mods,key)};
                });
            });
    }

    void pollModImport() {
        pollSdk();
        if (m_modImport.valid() && m_modImport.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            try {
                const auto installed = m_modImport.get();
                m_status = (sly3() || installed.extra.contains("level_design")) ? tr("Mod installed.") :
                    trf("Installed: %s loads %s now (Mods/Packages).", sly3() ? "Sly 3" : "Sly 2", installed.id.c_str());
                scanProjects();
            } catch (const ResourceReady& ready) {
                try { m_resources.open(ready.review,modsDir()); }
                catch (const std::exception& e) {
                    m_status=resourceError(e);
                    m_statusError=true;
                    m_dropPaused=!m_dropped.empty();
                }
            } catch (const cane::mods::SdkReviewRequired& review) {
                startSdk(modsdk::Action::Import, {}, review.archive);
            } catch (const std::exception& e) {
                m_statusError=true;
                m_status = trf("Could not import the mod: %s",e.what());
                m_dropPaused=sly3() && !m_dropped.empty();
                if (!m_dropPaused) m_dropped.clear();
            }
        }
        if (m_pickerKind == PickerKind::Closed) return;
        if (const auto result = m_modPicker.poll()) {
            if (result->status == filedialog::Status::Unavailable || result->status == filedialog::Status::Failed)
                openModPicker();
            else {
                finishModPick(result->status == filedialog::Status::Chosen ? result->path : std::string{});
                return;
            }
        }
        auto* picker = ImGuiFileDialog::Instance();
        const auto work = ImGui::GetMainViewport()->WorkSize;
        const ImVec2 limit{std::min(px(1100), work.x - px(24)), std::min(px(760), work.y - px(24))};
        if (!picker->Display("ed-mod-import", ImGuiWindowFlags_NoCollapse,
                             {std::min(px(650), limit.x), std::min(px(400), limit.y)}, limit)) return;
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
#ifdef CANE_BUNDLED_JETPACK
        if (sly3() && m_inst.game == "sly3" && !modBusy()) seedJetpack(modLibrary());
#endif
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
        k.regional = modsdk::regionalManifest(meta);
        // UI hints only. An atmosphere is tied to level records, not a global
        // shader. Never route a file by its archive name or its display name.
        k.atmosphere = meta.contains("atmospheres") && meta["atmospheres"].is_object() &&
                       !meta["atmospheres"].empty();
        k.shader = mods::archive_detail::shaderManifest(meta, slyforge::packs::engine);
        k.sea = meta["launch"] == "sea" && meta["runtime"].is_object() &&
                meta["runtime"]["abi"] == "0.1" && !meta["runtime"].contains("behavior");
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

    void refreshSelectedPack() {
        m_activePack.reset();
        if (sly3()) {
            try {
                packsui::recover(modsDir());
                const auto path=slyforge::packs::selectedResources(modsDir());
                if (!path.empty() && packsui::occupied(path/mods::kManifestName))
                    m_activePack=packsui::installed(modsDir(),packsui::portable(path.filename()));
            } catch (const std::exception& e) { m_statusError=true; m_status=resourceError(e); }
        }
    }
    // A classic overlay can contain only files/levels/<record>/atmosphere.json.
    // Its worlds list can be empty. Check names during discovery, never per frame.
    static bool hasClassicAtmosphere(const fs::path& package) {
        const auto files=package/mods::kFilesFolder, levels=files/"levels";
        if (!modsdk::plainPath(package,true) || !modsdk::plainPath(files,true) ||
            !modsdk::plainPath(levels,true)) return false;
        std::error_code ec;
        for (fs::directory_iterator it(levels,ec), end; !ec && it!=end; it.increment(ec)) {
            const auto& folder=it->path();
            const auto record=folder.filename().native();
            // Sly 3 requests the canonical decimal spelling of worlds 0..39.
            if (record.empty() || record.size()>2 || record.back()<'0' || record.back()>'9' ||
                (record.size()==2 && (record.front()<'1' || record.front()>'3'))) continue;
            if (modsdk::plainPath(folder,true) && modsdk::plainPath(folder/"atmosphere.json",false)) return true;
        }
        return false;
    }

    void scanPackages() {
        std::error_code ec;
        refreshSelectedPack();
        m_packages.clear();
        m_refreshSdk = false;
        m_hasJetpack = false;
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
                k.level = sly3() && m.extra.contains("level_design");
                k.atmosphere = sly3() && !k.level && (m.game.empty() || m.game=="sly3") &&
                               hasClassicAtmosphere(k.dir);
                k.warning = cane::mods::mismatch(m, m_inst.game, k.level ? modRegion() : m_inst.region, m_inst.filesFormat);
                if (k.level && k.enabled && k.warning.empty()) {
                    try { k.atmosphere = cane::mods::levels::installed(k.dir, modRegion()).environment.has_value(); }
                    catch (const std::exception& e) { k.warning = e.what(); }
                }
            } else {
                k.name = folder;
                k.warning = std::move(error);
                if (sly3() && m.formatVersion == 3) {
                    readSdkDetails(k);
                    if (!k.id.empty()) m_refreshSdk = true;
                }
            }
            // A directory with an unrelated name must never remove another item with the same manifest ID.
            k.removable = (k.managedBySdk || m.game.empty() || m.game == m_inst.game) && !k.id.empty() &&
                          folder == k.id + (k.enabled ? "" : ".disabled");
            if (sly3() && m_inst.game == "sly3" && k.id == sly3mods::kJetpack) m_hasJetpack = true;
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
    PackPicker m_picker;
    bool m_shaderApproval=false, m_revealShader=false;
    struct ResourceReady { packsui::Review review; };
    ResourceDialog m_resources;
    std::optional<packsui::Info> m_activePack;
    std::deque<std::string> m_dropped;
    bool m_dropPaused=false;
    bool m_statusError=false;
    filedialog::Async m_modPicker;
    PickerKind m_pickerKind = PickerKind::Closed;
    std::future<cane::mods::Manifest> m_modImport;
    ModReviewDialog m_review;
    modsdk::Job m_sdk;
    modsdk::Status m_sdkStatus = modsdk::Status::Failed;
    std::string m_removalProblem, m_legacyReview;
    bool m_refreshSdk = false;
    bool m_taskBusy = false;
    bool m_hasJetpack = false;
    bool m_openRemoval = false;
    std::optional<Pkg> m_removal;
};

}  // namespace cane::ui
