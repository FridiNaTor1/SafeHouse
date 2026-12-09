#pragma once
// The page of the game selected in the rail: a large logo over a tinted
// backdrop, the title and state on the left, and the main action (Play,
// Install, or "In development") with the secondary actions on the right.
#include <array>
#include <functional>
#include <optional>
#include <string>
#include <vector>
#include "../backend.h"
#include "../desktop_shortcut.h"
#if defined(CANE_HACKPACK)
#include <imgui/ImGuiFileDialog.h>
#include "../native_dialog.h"
#endif
#include "../steam.h"
#include "../vr_probe.h"
#include "games.h"
#include "job.h"
#include "prompt_bar.h"
#include "shell.h"
#include "widgets.h"
#if defined(CANE_PRIVATE_PS3_TOOLS)
#include "private_ps3_picker.h"
#endif

namespace cane::ui {
// What the launcher knows about one game's installation.
struct GameStatus {
    bool assets = false;  // current installation manifest
    bool runtime = false; // runtime program present
    bool repair = false;  // an old or damaged installation
    std::string iso;      // disc image it was installed from
    bool inSteam = false; // its "Add to Steam" shortcut is in every Steam account
    bool onDesktop = false; // its desktop shortcut exists (desktop_shortcut.h)
    bool outdated = false;           // valid, but an update changed the asset format: re-extract
    bool texturesMissing = false;    // Sly 2 installed before the texture dump came with the install (backend.h)
    std::vector<Installation> regions; // every installed region (backend.h)
    std::string region;              // the selected one (regions[].region)
    // "Sly 1 (Europe)" style suffix for texts, "" with one region
    std::string regionName() const {
        for (const auto& r : regions)
            if (r.region == region) return r.name();
        return {};
    }
};

class GamePage {
public:
    // Actions main.cpp provides.
    // addRegion: "Add region", the install page in its "Install another region" mode (as Settings > Games).
    std::function<void(GameId)> openInstall, addRegion;
    // Re-extract the selected region from this disc image now (main.cpp: the install page, started).
    std::function<void(GameId, std::string)> reextract;
    // Sly 2's map editor (desktop: launcher/editor/editor_page.h); null where the build has none.
    std::function<void()> openEditor;
    // Sly 2's translation tool (desktop: launcher/editor/loc_page.h); null where the build has none.
    std::function<void()> openLocalisation;
    // The game the running job plays, or -1.
    int playingGame = -1;
    // Set while an install of this game runs, for the progress shortcut.
    int installingGame = -1;

    GamePage(LauncherBackend& backend, Job& job) : m_backend(backend), m_job(job) {}
    void useFixture(const std::array<GameStatus, kGameCount>& statuses) {
        m_fixture = true;
        m_status = statuses;
        // Screenshots show "Add to Steam" enabled only with a fake Steam tree (SAFEHOUSE_STEAM_ROOT), never the real one.
        if (!steam::detail::env("SAFEHOUSE_STEAM_ROOT").empty()) try {
                m_steam = steam::find();
            } catch (...) {
            }
    }
    // Re-reads the installation manifests (once a second, and when a job ends).
    const GameStatus& status(GameId game) {
        refresh();
        return m_status[static_cast<size_t>(game)];
    }
    void invalidate() { m_nextCheck = 0; }
    // Screenshots: open the re-extract prompt.
    void showReextract(GameId game) { m_confirmReextract = static_cast<int>(game); }
    // Screenshots: the desktop shortcut dialog, or its result.
    void showDesktopShortcut(GameId game, bool done) {
        if (!done) {
            m_confirmShortcut = static_cast<int>(game);
            return;
        }
        m_shortcutGame = static_cast<int>(game);
        m_shortcutOk = true;
        m_shortcutHeading = tr("Desktop shortcut added");
        try {
            m_shortcutMessage = trf("%s has a shortcut on your desktop now:", cane::game(game).title) + "\n" +
                                shortcut::displayPath(shortcut::file(game, shortcut::Where::Desktop)) + "\n\n" +
                                trf("and in the %s:", tr(shortcut::whereName(shortcut::Where::Menu))) + "\n" + shortcut::displayPath(shortcut::file(game, shortcut::Where::Menu));
        } catch (...) {
        }
        m_showShortcutResult = true;
    }
    // The page of `game` was shown (main.cpp, on a page or game change and when the window gets the focus back): Sly 2
    // checks for a VR headset (vr_probe.h; in the background, at most every few seconds) for its "Play in VR" button.
    void shown(GameId game) {
        if constexpr (!vrprobe::kSupported) return;
        if (m_fixture || game != GameId::Sly2) return;
        const auto& s = status(game);
        if (!s.assets || !s.runtime) return;
        try {
            m_vr.refresh(m_backend.binary(cane::game(game).runtime), m_backend.tools);
        } catch (...) {
        }
    }
    // Screenshots (--vr-fixture): the headset check's answer.
    void useVrFixture(vrprobe::State state, std::string runtime, std::string headset) { m_vr.fixture(state, std::move(runtime), std::move(headset)); }
    // Screenshots: the Sly 3 notice shown before Play.
    void showSly3Notice() { m_confirmSly3 = true; }
    void showSpeedrun(GameId id) { openSpeedrun(id); }
    // A game that crashed or hung (main.cpp, Job::crashed): what happened and the log folder with its report.
    void showCrash(GameId game, const std::string& message, bool report) {
        m_crashHeading = trf("%s closed unexpectedly", cane::game(game).shortName);
        m_crashText = message + "\n\n" +
                      (report ? tr("A crash report and the game's last output are saved in the log folder. Attach them when you report the problem.")
                              : tr("The game's last output is saved in the log folder (last-failure.log). Attach it when you report the problem."));
        m_showCrash = true;
    }
    // Start: the page's main action.
    void primaryAction(GameId game) {
        const auto& s = status(game);
        if (m_job.busy) return;
#if defined(CANE_PRIVATE_PS3_TOOLS)
        if (game == GameId::Sly4 && !(s.assets && s.runtime)) {
            if (m_fixture) return;
            if (!sly4::assetsUpgradable(m_backend)) m_privatePs3Picker.start(false);
            else {   // (an older install: brought up to date in place from its own files)
                installingGame = static_cast<int>(GameId::Sly4);
                m_job.start("Installation", [this](const auto& log) { sly4::installFromLauncher(m_backend, {}, m_job.cancel, log); });
            }
            return;
        }
#endif
        if (s.assets && s.runtime) play(game);
        else if (s.outdated) m_confirmReextract = static_cast<int>(game);
        else if (installable(game) && openInstall) openInstall(game);
#if defined(CANE_HACKPACK)
        else if (game == GameId::Hackpack) hackpackInstall();
#endif
    }
    std::vector<launcher::Hint> hints(GameId game) {
        using input::Button;
        std::vector<launcher::Hint> h{ { Button::LB, 0, "" }, { Button::RB, 0, N_("Games") } };
        const auto& s = status(game);
        if (!m_job.busy && s.assets && s.runtime) h.push_back({ Button::Start, 0, N_("Play") });
        else if (!m_job.busy && (installable(game) || hackpackOffered(game)))
            h.push_back({ Button::Start, 0, s.outdated ? N_("Re-extract") : s.repair ? N_("Repair") : s.assets ? N_("Reinstall") : N_("Install") });
#if defined(CANE_PRIVATE_PS3_TOOLS)
        else if (!m_job.busy && game == GameId::Sly4) h.push_back({Button::Start, 0, N_("Choose disc…")});
#endif
        h.push_back({ backButton(), GLFW_KEY_ESCAPE, N_("Back") });
        h.push_back({ confirmButton(), GLFW_KEY_ENTER, N_("Select") });
        return h;
    }

    void draw(GameId id, ImVec2 size) {
        const GameInfo& g = game(id);
        const GameStatus& s = status(id);
        const bool busy = m_job.busy.load();
        const bool playing = busy && playingGame == static_cast<int>(id);
        const bool installing = busy && installingGame == static_cast<int>(id);
        auto* dl = ImGui::GetWindowDrawList();
        const ImVec2 o = ImGui::GetWindowPos();
        // Backdrop: the game's tint glowing behind the logo, fading to the
        // page colour at the bottom where the text sits.
        dl->AddRectFilledMultiColor(o, { o.x + size.x, o.y + size.y }, u32(mix(color::bg, g.accent, 0.20f)), u32(mix(color::bg, g.accent, 0.12f)),
                                    u32(color::bg), u32(color::bg));
        const Image& logo = images().games[static_cast<int>(id)];
        const bool narrow = size.x < px(760);
        const float margin = std::round(std::clamp(size.x * 0.045f, px(24), px(56)));
        const float actionsW = narrow ? std::min(size.x - margin * 2, px(420)) : px(340);
#if defined(CANE_PRIVATE_PS3_TOOLS)
        const bool privateInstall = id == GameId::Sly4;
#else
        constexpr bool privateInstall = false;
#endif
        const bool hasActions = installable(id) || hackpackOffered(id) || privateInstall;
        // (Sly 2 runs the native port; the emulated runtime's renderer preview toggle is gone)
        const bool showNativePreview = false;
        const char* previewHelp = tr("Experimental. GS compatibility stays active; F8 switches views.");
        const float previewHelpH = fonts().caption->CalcTextSizeA(fonts().caption->FontSize, FLT_MAX,
                                                                 actionsW - px(32), previewHelp).y;
        const float previewH = px(48) + previewHelpH + px(12);
        // Bottom block heights decide how much room the logo gets.
        const bool regionRow = hasActions && s.regions.size() > 1 && !playing && !installing;
        float actionsH = !hasActions ? 0.0f : hackpackOffered(id) ? hackpackPanelH(s, installing, actionsW) : px(58) + (regionRow ? controlHeight() + px(10) : 0.0f) + (secondaryCount(id, s, busy) ? gridHeight(id, s, installing, actionsW) : 0.0f)
                                                          + shortcutRowsHeight(id, s, actionsW)
                                                          + (showNativePreview ? previewH + px(8) : 0.0f);
#if defined(CANE_PRIVATE_PS3_TOOLS)
        if (privateInstall && s.assets && s.runtime) actionsH += px(66);   // (Play above the install buttons)
#endif
        const float infoH = px(150);
        const float blockH = narrow ? infoH + (hasActions ? actionsH + px(20) : 0.0f) : std::max(infoH, actionsH);
        // Sly 3: the early-development banner across the top of the page.
        const float bannerH = id == GameId::Sly3 ? earlyBanner({ o.x + margin, o.y + margin }, size.x - margin * 2) + px(12) : 0.0f;
        const float heroTop = margin + bannerH, heroBottom = size.y - margin - blockH - px(24);
        if (logo.texture && heroBottom > heroTop + px(60)) {
            const float maxW = std::min(size.x * 0.6f, px(760)), maxH = (heroBottom - heroTop) * 0.92f;
            float lw = maxW, lh = lw / logo.aspect;
            if (lh > maxH) lh = maxH, lw = lh * logo.aspect;
            const ImVec2 c{ o.x + size.x * 0.5f, o.y + (heroTop + heroBottom) * 0.5f };
            drawGlow(dl, c, lw * 0.78f, lh * 0.82f, g.accent, 0.38f);
            dl->AddImage(logo.texture, { std::round(c.x - lw * 0.5f), std::round(c.y - lh * 0.5f) },
                         { std::round(c.x + lw * 0.5f), std::round(c.y + lh * 0.5f) });
            recordLayout("hero-logo", ImRect({ c.x - lw * 0.5f, c.y - lh * 0.5f }, { c.x + lw * 0.5f, c.y + lh * 0.5f }));
        }
        // Title block.
        const float blockTop = size.y - margin - blockH;
        const float infoW = narrow || !hasActions ? size.x - margin * 2 : size.x - margin * 2 - actionsW - px(40);
        ImGui::SetCursorPos({ margin, blockTop + (narrow ? 0.0f : std::max(0.0f, blockH - infoH)) });
        ImGui::BeginGroup();
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + infoW);
        {
            std::string pill;
            uint32_t tone = color::muted;
            if (playing) pill = tr("Playing"), tone = color::success;
            else if (installing) pill = tr("Installing"), tone = color::accent;
            else if (!hasActions) pill = tr("In development"), tone = color::accent;
            else if (s.outdated) pill = tr("Update needed"), tone = color::warning;
            else if (s.repair) pill = tr("Needs repair"), tone = color::warning;
            else if (s.assets && s.runtime) pill = tr("Ready to play"), tone = color::success;
            else if (s.assets) pill = tr("Installed"), tone = color::success;
            else pill = tr("Not installed"), tone = color::muted;
            const ImVec2 p = ImGui::GetCursorScreenPos();
            drawPill(dl, p, pill.c_str(), tone);
            float x = p.x + pillSize(pill.c_str()).x + px(8);
            if (s.assets && !s.runtime && hasActions) {
                const char* dev = tr("Port in development");
                drawPill(dl, { x, p.y }, dev, color::accent);
                x += pillSize(dev).x + px(8);
            }
            // The region, when one is installed (the dropdown picks another).
            if (!s.regions.empty() && installable(id)) drawPill(dl, { x, p.y }, s.regionName().c_str(), color::muted);
            ImGui::Dummy({ 1, pillSize("x").y });
            gap(2);
            ImFont* titleFont = measure(fonts().display, g.title).x <= infoW ? fonts().display : fonts().title;
            wrapped(g.title, titleFont, color::text);
            tighten(6);
            wrapped(tr(g.blurb), fonts().body, color::text2);
            tighten(4);
            wrapped(detail(id, s, installing).c_str(), fonts().caption, color::muted);
        }
        ImGui::PopTextWrapPos();
        ImGui::EndGroup();
#if defined(CANE_HACKPACK)
        if (id == GameId::Hackpack) {
            hackpackActions(s, size, margin, actionsW, narrow, blockTop, blockH, actionsH, busy, playing, installing);
            return;
        }
#endif
        if (!hasActions) return;
        // Actions.
        const float ax = narrow ? margin : size.x - margin - actionsW;
        const float ay = narrow ? size.y - margin - actionsH : blockTop + std::max(0.0f, blockH - actionsH);
        ImGui::SetCursorPos({ ax, ay });
        ImGui::BeginGroup();
        const ImVec2 cta{ actionsW, px(58) };
#if defined(CANE_PRIVATE_PS3_TOOLS)
        if (privateInstall) {
            if (installing) {
                progressButton(cta);
            } else if (playing) {
                if (button(tr("Stop game"), Tone::Danger, cta, Icon::Stop)) m_job.cancel = true;
                takeFocus(!input::tracker().lastWasMouse());
            } else {
                ImGui::BeginDisabled(busy);
                if (s.assets && s.runtime) {
                    if (bigButton(tr("Play"), cta, Icon::Play)) play(id);
                    takeFocus(!input::tracker().lastWasMouse());
                    gap(8);
                }
                ImGui::EndDisabled();
                ImGui::BeginDisabled(busy);
                const float width = (actionsW - px(8)) * 0.5f;
                if (button(tr("Choose disc…"), s.assets && s.runtime ? Tone::Secondary : Tone::Primary, {width, cta.y}, Icon::Disc) &&
                    !m_fixture)
                    m_privatePs3Picker.start(false);
                ImGui::SameLine(0, px(8));
                if (button(tr("Choose a folder…"), Tone::Secondary, {width, cta.y}, Icon::Folder) && !m_fixture)
                    m_privatePs3Picker.start(true);
                ImGui::EndDisabled();
            }
            ImGui::EndGroup();
            return;
        }
#endif
        if (regionRow) regionPicker(id, s, actionsW, busy);
        if (playing) {
            if (button(tr("Stop game"), Tone::Danger, cta, Icon::Stop)) m_job.cancel = true;
            takeFocus(!input::tracker().lastWasMouse());
        } else if (installing) {
            progressButton(cta);
        } else if (s.assets && !s.runtime) {
            badge(tr("In development"), cta);
        } else {
            ImGui::BeginDisabled(busy);
            const bool ready = s.assets && s.runtime;
            const char* label = ready ? tr("Play") : s.outdated ? tr("Re-extract") : s.repair ? tr("Repair") : tr("Install");
            // "Play in VR" beside Play when a PC headset answers (vr_probe.h); Play keeps the larger part of the row
            const bool vr = ready && vrAvailable(id);
            const char* vrLabel = tr("Play in VR");
            const float vrW = vr ? std::clamp(measure(fonts().tab, vrLabel).x + px(22 + 10 + 32), px(150), std::floor(actionsW * 0.5f)) : 0.0f;
            if (bigButton(label, vr ? ImVec2{ actionsW - vrW - px(8), cta.y } : cta, ready ? Icon::Play : s.outdated ? Icon::Refresh : Icon::Disc)) {
                if (ready) play(id);
                else if (s.outdated) m_confirmReextract = static_cast<int>(id);
                else if (openInstall) openInstall(id);
            }
            takeFocus(!input::tracker().lastWasMouse());
            if (vr) {
                ImGui::SameLine(0, px(8));
                if (button(vrLabel, Tone::Secondary, { vrW, cta.y }, Icon::Headset, fonts().tab)) play(id, true);
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", vrTooltip(id).c_str());
            }
            ImGui::EndDisabled();
        }
        if (showNativePreview) {
            gap(8);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
            ImGui::BeginChild("native-preview-options", {actionsW, previewH}, ImGuiChildFlags_None,
                              ImGuiWindowFlags_NavFlattened | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
            ImGui::PopStyleVar();
            ImGui::BeginDisabled(busy);
            bool enabled = m_backend.sly2NativePreviewEnabled();
            if (toggleRow(tr("Native renderer preview"), &enabled, nullptr, px(48)) && !m_fixture) {
                try {
                    m_backend.setSly2NativePreviewEnabled(enabled);
                } catch (const std::exception& e) {
                    m_previewError = e.what();
                    m_showPreviewError = true;
                }
            }
            ImGui::EndDisabled();
            ImGui::SetCursorPosX(px(16));
            ImGui::PushTextWrapPos(actionsW - px(16));
            wrapped(previewHelp, fonts().caption, color::muted);
            ImGui::PopTextWrapPos();
            ImGui::EndChild();
        }
        if (secondaryCount(id, s, busy)) {
            gap(0);
            const float half = std::floor((actionsW - px(8)) * 0.5f);
            ImGui::BeginDisabled(busy);
            int n = 0;
            const auto next = [&] {
                if (n++ % 2) ImGui::SameLine(0, px(8));
            };
            if (installing) {
                next();
                ImGui::EndDisabled();
                if (button(tr("Show progress"), Tone::Secondary, { half, 0 }, Icon::ChevronRight) && openInstall) openInstall(id);
                takeFocus(!input::tracker().lastWasMouse());
                ImGui::BeginDisabled(busy);
            }
            if (s.assets && !installing) {
                next();
                if (button(tr("Verify files"), Tone::Secondary, { half, 0 }, Icon::Check)) verify(id);
                takeFocus(!input::tracker().lastWasMouse());
                next();
                if (button(tr("Reinstall"), Tone::Secondary, { half, 0 }, Icon::Disc) && openInstall) openInstall(id);
                // Another region / release beside this one (the Region menu above Play then switches between them).
                next();
                if (button(tr("Add region"), Tone::Secondary, { half, 0 }, Icon::Plus) && addRegion) addRegion(id);
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
                    ImGui::SetTooltip("%s", trf("Install another region of %s (%s) beside this one.\n"
                                                "Your installed regions stay; pick one with the Region menu above Play.\n"
                                                "Saves and settings are shared by the regions.", game(id).shortName, supportedRegionList(id).c_str()).c_str());
                next();
                if (button(tr("Uninstall"), Tone::Secondary, { half, 0 }, Icon::Trash)) m_confirmUninstall = static_cast<int>(id);
                // (Sly 2 installed before 2026-11-04: its texture dump, a third row of the grid; gridRows)
                if (s.texturesMissing) {
                    next();
                    if (button(tr("Export textures"), Tone::Secondary, { half, 0 }, Icon::Folder)) exportTextures(id);
                    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
                        ImGui::SetTooltip("%s", tr("Write every texture of the game as a PNG into the game folder's Textures folder,\n"
                                          "for texture mods (about 80 MB, under a minute). Newer installs have it already."));
                }
            }
            ImGui::EndDisabled();
            if (!installing) {
                gap(0);
                // (the folder and tool links wrap to the panel's width: linkRows)
                const float rowW = actionsW;
                float x = 0;
                for (const Link& l : links(id, s)) {
                    const float w = linkWidth(l);
                    if (x > 0 && x + px(4) + w <= rowW) ImGui::SameLine(0, px(4)), x += px(4);
                    else if (x > 0) gap(-8), x = 0;   // (4 px between the rows: linkRows)
                    x += w;
                    if (button(tr(l.label), Tone::Quiet, { 0, px(30) }, l.icon)) {
                        switch (l.action) {
                        case 0: openFolderSafe(m_backend.userDir(id)); break;
                        case 1: openFolderSafe(m_backend.dataDir(id)); break;
                        case 2: openEditor(); break;
                        case 3: openLocalisation(); break;
                        case 4: openSpeedrun(id); break;
                        }
                    }
                }
            }
        }
        if (!installing) drawShortcutRows(id, s, actionsW, busy);
        ImGui::EndGroup();
    }
    void drawSteamDialogs() {
        if (m_confirmSteam >= 0) {
            ImGui::OpenPopup("Steam##confirm");
            m_steamGame = m_confirmSteam;
            m_steamRunning = !m_fixture && m_steam && steam::running(*m_steam);
            m_confirmSteam = -1;
        }
        ImGui::SetNextWindowSize({ px(520), 0 });
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { px(24), px(22) });
        if (ImGui::BeginPopupModal("Steam##confirm", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove)) {
            const GameId id = static_cast<GameId>(std::clamp(m_steamGame, 0, kGameCount - 1));
            heading(trf("Add %s to Steam?", game(id).shortName).c_str());
            const int accounts = m_steam ? static_cast<int>(m_steam->accounts.size()) : 0;
            textWrapped((accounts == 1 ? trf("SafeHouse adds a shortcut that starts %s directly, with its library artwork, to your Steam account. "
                                             "Steam's shortcut list is backed up first.", game(id).title)
                                       : trf("SafeHouse adds a shortcut that starts %s directly, with its library artwork, to %d Steam accounts. "
                                             "Steam's shortcut list is backed up first.", game(id).title, accounts)).c_str(), fonts().body, color::text2);
            if (m_status[static_cast<size_t>(id)].regions.size() > 1) {
                gap(4);
                textWrapped(trf("The shortcut starts the region selected here, now %s. Pick another region in SafeHouse and Steam starts that one.",
                                tr(m_status[static_cast<size_t>(id)].regionName()).c_str()).c_str(), fonts().body, color::text2);
            }
            if (m_steamRunning) {
                gap(4);
                textWrapped(tr("Steam is running. It only reads shortcuts when it starts, and it can write its own list back over the new "
                            "shortcut. Exit Steam first for the safest result, or restart Steam after adding."),
                            fonts().body, color::warning);
            }
            gap(8);
            const float w = std::floor((ImGui::GetContentRegionAvail().x - px(12)) * 0.5f);
            if (button(tr("Cancel"), Tone::Secondary, { w, 0 }) || ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
                ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false))
                ImGui::CloseCurrentPopup();
            takeFocusNow();
            ImGui::SameLine(0, px(12));
            if (button(tr("Add to Steam"), Tone::Primary, { w, 0 }, Icon::Plus)) {
                ImGui::CloseCurrentPopup();
                if (!m_fixture && m_steam) {
                    try {
                        const auto r = steam::add(*m_steam, id, steam::launcherProgram(), {}, m_backend.shortcutArtwork(id));
                        m_steamMessage = (r.addedEntries ? (r.accounts == 1 ? trf("%s was added to your Steam library.", game(id).title)
                                                                            : trf("%s was added to %d Steam libraries.", game(id).title, r.accounts))
                                                         : (r.accounts == 1 ? trf("%s is up to date in your Steam library.", game(id).title)
                                                                            : trf("%s is up to date in %d Steam libraries.", game(id).title, r.accounts)))
                                         + " " + (steam::running(*m_steam) ? tr("Restart Steam to see it.") : tr("It shows the next time Steam starts."));
                        m_steamOk = true;
                    } catch (const std::exception& e) {
                        m_steamMessage = trf("Could not add the shortcut: %s. Steam's files were not changed.", tr(std::string(e.what())).c_str());
                        m_steamOk = false;
                    }
                    m_showSteamResult = true;
                    invalidate();
                }
            }
            ImGui::EndPopup();
        }
        ImGui::PopStyleVar();
        if (m_showSteamResult) {
            ImGui::OpenPopup("Steam##result");
            m_showSteamResult = false;
        }
        ImGui::SetNextWindowSize({ px(480), 0 });
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { px(24), px(22) });
        if (ImGui::BeginPopupModal("Steam##result", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove)) {
            heading(m_steamOk ? tr("Added to Steam") : tr("Steam shortcut not added"));
            textWrapped(m_steamMessage.c_str(), fonts().body, color::text2);
            gap(8);
            if (button(tr("Close"), Tone::Secondary, { 0, 0 }) || ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
                ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false))
                ImGui::CloseCurrentPopup();
            takeFocusNow();
            ImGui::EndPopup();
        }
        ImGui::PopStyleVar();
    }
    void drawShortcutDialogs() {
        if (m_confirmShortcut >= 0) {
            ImGui::OpenPopup("Shortcut##confirm");
            m_shortcutGame = m_confirmShortcut;
            m_confirmShortcut = -1;
            const GameId id = static_cast<GameId>(std::clamp(m_shortcutGame, 0, kGameCount - 1));
            m_shortcutExists = shortcut::exists(id, shortcut::Where::Desktop);
            m_shortcutMenu = shortcut::exists(id, shortcut::Where::Menu) || m_fixture;
            try {
                m_shortcutFolder = shortcut::displayPath(shortcut::folder(shortcut::Where::Desktop));
            } catch (const std::exception& e) {
                m_shortcutFolder.clear();
            }
        }
        ImGui::SetNextWindowSize({ px(540), 0 });
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { px(24), px(22) });
        if (ImGui::BeginPopupModal("Shortcut##confirm", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove)) {
            const GameId id = static_cast<GameId>(std::clamp(m_shortcutGame, 0, kGameCount - 1));
            const auto& st = m_status[static_cast<size_t>(id)];
            heading((m_shortcutExists ? trf("Update the desktop shortcut for %s?", game(id).shortName) : trf("Add a desktop shortcut for %s?", game(id).shortName)).c_str());
            textWrapped((m_shortcutExists ? trf("SafeHouse updates the shortcut on your desktop that starts %s directly, without the launcher window. Desktop folder:", game(id).title)
                                          : trf("SafeHouse puts a shortcut on your desktop that starts %s directly, without the launcher window. Desktop folder:", game(id).title)).c_str(),
                        fonts().body, color::text2);
            caption(m_shortcutFolder.empty() ? tr("(not found)") : m_shortcutFolder.c_str(), color::text);
            if (st.regions.size() > 1) {
                gap(4);
                textWrapped(trf("The shortcut starts the region selected here, now %s. Pick another region in SafeHouse and the shortcut starts that one.",
                                tr(st.regionName()).c_str()).c_str(), fonts().body, color::text2);
            }
            gap(4);
#ifdef _WIN32
            toggleRow(tr("Also add it to the Start menu"), &m_shortcutMenu, nullptr, px(48));
#else
            toggleRow(tr("Also add it to the applications menu"), &m_shortcutMenu, nullptr, px(48));
#endif
            if (const char* credit = shortcut::iconCredit(id); *credit) caption(credit);
            gap(8);
            const float w = std::floor((ImGui::GetContentRegionAvail().x - px(12)) * 0.5f);
            if (button(tr("Cancel"), Tone::Secondary, { w, 0 }) || ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
                ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false))
                ImGui::CloseCurrentPopup();
            takeFocusNow();
            ImGui::SameLine(0, px(12));
            if (button(m_shortcutExists ? tr("Update shortcut") : tr("Add shortcut"), Tone::Primary, { w, 0 }, m_shortcutExists ? Icon::Refresh : Icon::Plus)) {
                ImGui::CloseCurrentPopup();
                if (!m_fixture) createShortcut(id);
            }
            ImGui::EndPopup();
        }
        ImGui::PopStyleVar();
        if (m_showShortcutResult) {
            ImGui::OpenPopup("Shortcut##result");
            m_showShortcutResult = false;
        }
        ImGui::SetNextWindowSize({ px(540), 0 });
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { px(24), px(22) });
        if (ImGui::BeginPopupModal("Shortcut##result", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove)) {
            heading(m_shortcutHeading.c_str());
            textWrapped(m_shortcutMessage.c_str(), fonts().body, m_shortcutOk ? color::text2 : color::warning);
            gap(8);
            if (button(tr("Close"), Tone::Secondary, { 0, 0 }) || ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
                ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false))
                ImGui::CloseCurrentPopup();
            takeFocusNow();
            ImGui::EndPopup();
        }
        ImGui::PopStyleVar();
    }
    void drawCrashDialog() {
        if (m_showCrash) {
            ImGui::OpenPopup("Crash##report");
            m_showCrash = false;
        }
        ImGui::SetNextWindowSize({px(520), 0});
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {px(24), px(22)});
        if (ImGui::BeginPopupModal("Crash##report", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove)) {
            heading(m_crashHeading.c_str());
            textWrapped(m_crashText.c_str(), fonts().body, color::text2);
            gap(8);
            const float w = std::floor((ImGui::GetContentRegionAvail().x - px(12)) * 0.5f);
            if (button(tr("Close"), Tone::Secondary, {w, 0}) || ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
                ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false))
                ImGui::CloseCurrentPopup();
            takeFocusNow();
            ImGui::SameLine(0, px(12));
            if (button(tr("Open log folder"), Tone::Primary, {w, 0}, Icon::Folder)) {
                openFolderSafe(m_backend.locations.logs);
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
        ImGui::PopStyleVar();
    }
    // Speedrunner mode (shadownet/speedrun.h, backend.h SpeedrunScope): the category, then the game in a fresh
    // temporary save folder with the timer; Debug mode or mods: timed, not submitted.
    // the games whose timer and end triggers exist (shadownet/speedrun.h: Sly1-Release safehouse/shadownet.cpp,
    // Sly2-Release / Sly3-Release speedrun.cpp, the Hackpack's game/speedrun.cpp); Sly 4 once it can be played through
    static constexpr bool speedrunSupported(GameId id) {
        return id == GameId::Hackpack || id == GameId::Sly1 || id == GameId::Sly2 || id == GameId::Sly3;
    }
    void openSpeedrun(GameId id) {
        m_speedrunGame = static_cast<int>(id);
        m_speedrunCategory = 0;
    }
    static std::vector<std::pair<const char*, const char*>> speedrunCategories(GameId id) {
        if (id == GameId::Sly1) return { { "any", N_("Any%") }, { "100", N_("100%") }, { "all-keys", N_("All Keys") } };
        return { { "any", N_("Any%") }, { "100", N_("100%") } };
    }
    void drawSpeedrunDialog() {
        if (m_speedrunGame >= 0 && !ImGui::IsPopupOpen("Speedrun##sn")) ImGui::OpenPopup("Speedrun##sn");
        ImGui::SetNextWindowSize({ px(560), 0 });
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { px(24), px(22) });
        if (ImGui::BeginPopupModal("Speedrun##sn", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove)) {
            const GameId id = static_cast<GameId>(std::clamp(m_speedrunGame, 0, kGameCount - 1));
            heading(trf("%s: Speedrunner mode", game(id).shortName).c_str());
            textWrapped(tr("The game starts from scratch in a temporary save folder for this session only, with a timer on screen. "
                           "Your own saves stay as they are. At the end you can send your time to the ShadowNet leaderboard."),
                        fonts().body, color::text2);
            gap(6);
            field(tr("Category"));
            const auto cats = speedrunCategories(id);
            for (size_t i = 0; i < cats.size(); ++i)
                if (ImGui::RadioButton(tr(cats[i].second), m_speedrunCategory == static_cast<int>(i))) m_speedrunCategory = static_cast<int>(i);
            if (debugModeIn(m_backend.debugModeFile())) {
                gap(4);
                textWrapped(tr("Debug mode is on: the run is timed, but it cannot go to the leaderboard."), fonts().body, color::warning);
            }
            gap(10);
            const float w = std::floor((ImGui::GetContentRegionAvail().x - px(12)) * 0.5f);
            if (button(tr("Cancel"), Tone::Secondary, { w, 0 }) || ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
                ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)) {
                m_speedrunGame = -1;
                ImGui::CloseCurrentPopup();
            }
            takeFocusNow();
            ImGui::SameLine(0, px(12));
            if (button(tr("Start run"), Tone::Cta, { w, 0 }, Icon::Play)) {
                m_backend.speedrunBoard = std::string(game(id).key) + "." + cats[static_cast<size_t>(std::clamp(m_speedrunCategory, 0, int(cats.size()) - 1))].first;
                m_speedrunGame = -1;
                ImGui::CloseCurrentPopup();
                if (m_fixture) m_backend.speedrunBoard.clear();
                else play(id);
            }
            ImGui::EndPopup();
        }
        ImGui::PopStyleVar();
    }
    void drawDialogs() {
        drawSpeedrunDialog();
#if defined(CANE_PRIVATE_PS3_TOOLS)
        if (auto source = m_privatePs3Picker.draw(); !source.empty() && !m_job.busy) {
            installingGame = static_cast<int>(GameId::Sly4);
            m_job.start("Installation", [this, source = std::move(source)](const auto& log) {
                sly4::installFromLauncher(m_backend, source, m_job.cancel, log);
            });
        }
#endif
#if defined(CANE_HACKPACK)
        drawHackpackReinstall();
        drawHackpackPicker();
#endif
        drawSly3Notice();
        drawCrashDialog();
        drawSteamDialogs();
        drawShortcutDialogs();
        drawReextractDialog();
        if (m_showPreviewError) {
            ImGui::OpenPopup("Renderer setting##error");
            m_showPreviewError = false;
        }
        ImGui::SetNextWindowSize({px(480), 0});
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {px(24), px(22)});
        if (ImGui::BeginPopupModal("Renderer setting##error", nullptr,
                                  ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove)) {
            heading(tr("Could not save renderer setting"));
            textWrapped(m_previewError.c_str(), fonts().body, color::text2);
            gap(8);
            if (button(tr("Close"), Tone::Secondary, {0, 0}) || ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
                ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false))
                ImGui::CloseCurrentPopup();
            takeFocusNow();
            ImGui::EndPopup();
        }
        ImGui::PopStyleVar();
        if (m_confirmUninstall >= 0) {
            ImGui::OpenPopup("Uninstall##confirm");
            m_pending = m_confirmUninstall;
            m_confirmUninstall = -1;
        }
        ImGui::SetNextWindowSize({ px(480), 0 });
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { px(24), px(22) });
        if (ImGui::BeginPopupModal("Uninstall##confirm", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove)) {
            const GameId id = static_cast<GameId>(std::clamp(m_pending, 0, kGameCount - 1));
            const auto& st = m_status[static_cast<size_t>(id)];
            const std::string which = st.regions.size() > 1 ? std::string(game(id).shortName) + " (" + tr(st.regionName()) + ")" : std::string(game(id).shortName);
            heading(trf("Uninstall %s?", which.c_str()).c_str());
            textWrapped(((st.regions.size() > 1 ? trf("The installed game files of the %s version are removed; your other regions stay.", tr(st.regionName()).c_str())
                                                : std::string(tr("The installed game files are removed."))) + " " +
                         tr("Your saves and settings are kept, and you can install again from your disc image at any time.")).c_str(),
                        fonts().body, color::text2);
            gap(8);
            const float w = std::floor((ImGui::GetContentRegionAvail().x - px(12)) * 0.5f);
            if (button(tr("Cancel"), Tone::Secondary, { w, 0 }) || ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
                ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false))
                ImGui::CloseCurrentPopup();
            takeFocusNow();
            ImGui::SameLine(0, px(12));
            if (button(tr("Uninstall"), Tone::Danger, { w, 0 }, Icon::Trash)) {
                ImGui::CloseCurrentPopup();
                if (!m_fixture)
                    m_job.start("Uninstall", [this, id](const auto& log) {
                        m_backend.uninstall(id);
                        log(std::string(game(id).title) + " uninstalled");
                    });
                invalidate();
            }
            ImGui::EndPopup();
        }
        ImGui::PopStyleVar();
    }

private:
    static uint32_t mix(uint32_t a, uint32_t b, float t) {
        auto channel = [&](int shift) {
            const float x = static_cast<float>((a >> shift) & 255), y = static_cast<float>((b >> shift) & 255);
            return static_cast<uint32_t>(std::lround(x + (y - x) * t)) << shift;
        };
        return channel(16) | channel(8) | channel(0);
    }
    // Text wrapped at the wrap position pushed by the caller (textWrapped()
    // would wrap at the window edge, under the action buttons).
    static void wrapped(const char* value, ImFont* font, uint32_t rgb) {
        FontScope f(font);
        ColorScope c(rgb);
        ImGui::TextUnformatted(value);
    }
    // "Add to Steam" for a game that can be played.
#if defined(CANE_IOS)
    // (iOS: no Steam, no desktop, and no home-screen shortcuts an app can add: the row is left out)
    static bool steamRow(const GameStatus&) { return false; }
#else
    static bool steamRow(const GameStatus& s) { return s.assets && s.runtime; }
#endif
    // "Add desktop shortcut" on the Steam row.
    static bool shortcutRow(GameId id, const GameStatus& s) { return steamRow(s) && shortcut::supported(id); }
    static const char* steamLabel(const GameStatus& s) { return s.inSteam ? N_("Update Steam shortcut") : N_("Add to Steam"); }
    static const char* shortcutLabel(const GameStatus& s) { return s.onDesktop ? N_("Update desktop shortcut") : N_("Add desktop shortcut"); }
    static float quietWidth(const char* label) { return measure(fonts().body, label).x + px(18 + 10 + 12 * 2); }
    static bool shortcutBesideSteam(const GameStatus& s, float width) {
        return quietWidth(tr(steamLabel(s))) + px(4) + quietWidth(tr(shortcutLabel(s))) <= width;
    }
    static float shortcutRowsHeight(GameId id, const GameStatus& s, float width) {
        if (!steamRow(s)) return 0.0f;
#ifdef CANE_ANDROID
        (void)id;
        (void)width;
        return px(4 + 30);
#else
        return px(4 + 30) * (shortcutRow(id, s) && !shortcutBesideSteam(s, width) ? 2 : 1);
#endif
    }
    void drawShortcutRows(GameId id, const GameStatus& s, float actionsW, bool busy) {
        if (!steamRow(s)) return;
        gap(0);
#ifdef CANE_ANDROID
        (void)actionsW;
        ImGui::BeginDisabled(busy);
        if (button(tr("Add shortcut"), Tone::Quiet, { 0, px(30) }, Icon::Plus) && !m_fixture) pinShortcut(id);
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled | ImGuiHoveredFlags_DelayShort))
            ImGui::SetTooltip("%s", tr("Put a shortcut on your home screen that starts this game directly"));
#else
        // Disabled without Steam; the tooltip says why (also over the disabled button).
        ImGui::BeginDisabled(busy || !m_steam);
        if (button(s.inSteam ? tr("Update Steam shortcut") : tr("Add to Steam"), Tone::Quiet, { 0, px(30) }, s.inSteam ? Icon::Refresh : Icon::Plus))
            m_confirmSteam = static_cast<int>(id);
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled | ImGuiHoveredFlags_DelayShort))
            ImGui::SetTooltip("%s", !m_steam ? tr("Steam was not found on this computer")
                                   : s.inSteam ? tr("The shortcut is in Steam. Update it (for example after moving SafeHouse)")
                                               : tr("Add a Steam shortcut that starts this game directly, with its artwork"));
        // Put both actions on one row when their labels fit.
        if (shortcutRow(id, s)) {
            if (shortcutBesideSteam(s, actionsW)) ImGui::SameLine(0, px(4));
            ImGui::BeginDisabled(busy);
            if (button(tr(shortcutLabel(s)), Tone::Quiet, { 0, px(30) }, s.onDesktop ? Icon::Refresh : Icon::Plus))
                m_confirmShortcut = static_cast<int>(id);
            ImGui::EndDisabled();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled | ImGuiHoveredFlags_DelayShort))
                ImGui::SetTooltip("%s", s.onDesktop ? tr("The shortcut is on your desktop. Update it (for example after moving SafeHouse)")
                                                    : tr("Put a shortcut that starts this game directly on your desktop"));
        }
#endif
    }
#ifdef CANE_ANDROID
    void pinShortcut(GameId id) {
        m_shortcutGame = static_cast<int>(id);
        m_shortcutHeading = tr("Add shortcut");
        try {
            const std::string icon = shortcut::iconImage(id, m_backend.shortcutArtwork(id));
            m_shortcutOk = android::pinShortcut(std::string("play-") + game(id).key, game(id).shortName, icon, { "--play", game(id).key });
            m_shortcutMessage = m_shortcutOk ? trf("Confirm the shortcut in the window that opens. It starts %s directly, without the launcher, "
                                                   "and closes the app when you quit the game.", game(id).title)
                                             : std::string(tr("This device's home screen does not take shortcuts from apps."));
        } catch (const std::exception& e) {
            m_shortcutOk = false;
            m_shortcutMessage = trf("Could not add the shortcut: %s.", tr(std::string(e.what())).c_str());
        }
        if (!m_shortcutOk) m_showShortcutResult = true;  // (on success Android shows its own confirmation)
    }
#endif
    void createShortcut(GameId id) {
        try {
            const auto artwork = m_backend.shortcutArtwork(id);
            const auto program = steam::launcherProgram();
            const auto desktop = shortcut::create(id, shortcut::Where::Desktop, program, artwork);
            std::string text = (desktop.existed ? trf("The desktop shortcut for %s is up to date:", game(id).title) : trf("%s has a shortcut on your desktop now:", game(id).title)) +
                               "\n" + shortcut::displayPath(desktop.file);
            if (m_shortcutMenu) {
                const auto menu = shortcut::create(id, shortcut::Where::Menu, program, artwork);
                text += "\n\n" + trf("and in the %s:", tr(shortcut::whereName(shortcut::Where::Menu))) + "\n" + shortcut::displayPath(menu.file);
            }
#ifndef _WIN32
            if (!desktop.trusted)
                text += std::string("\n\n") + tr("If your desktop shows it as a file, right-click it and choose \"Allow Launching\".");
#endif
            m_shortcutHeading = desktop.existed ? tr("Desktop shortcut updated") : tr("Desktop shortcut added");
            m_shortcutMessage = text;
            m_shortcutOk = true;
        } catch (const std::exception& e) {
            m_shortcutHeading = tr("Desktop shortcut not added");
            m_shortcutMessage = trf("Could not create the shortcut: %s", tr(std::string(e.what())).c_str());
            m_shortcutOk = false;
        }
        m_showShortcutResult = true;
        invalidate();
    }
    static int secondaryCount(GameId id, const GameStatus& s, bool) { return installable(id) && (s.assets || s.repair) ? 1 : 0; }
    // The 2-column button grid under Play: "Show progress" while installing; else Verify files / Reinstall /
    // Add region / Uninstall (+ Export textures on a Sly 2 install from before 2026-11-04) once installed.
    static int gridRows(const GameStatus& s, bool installing) {
        if (installing) return 1;
        return s.assets ? (4 + (s.texturesMissing ? 1 : 0) + 1) / 2 : 0;
    }
    // The links under the grid: the folders, then (Sly 2, desktop) the Map Editor and the translation tool.
    struct Link {
        const char* label;
        Icon icon;
        int action;
    };
    std::vector<Link> links(GameId id, const GameStatus& s) const {
        std::vector<Link> out{{N_("Open save folder"), Icon::Folder, 0}};
        if (s.assets || s.repair) out.push_back({N_("Open game folder"), Icon::Folder, 1});
        if (id == GameId::Sly2 && s.assets && openEditor) out.push_back({N_("Map editor"), Icon::Cog, 2});
        if (id == GameId::Sly2 && s.assets && openLocalisation) out.push_back({N_("Translate"), Icon::Chat, 3});
        if (s.assets && s.runtime && speedrunSupported(id)) out.push_back({N_("Speedrunner mode"), Icon::Star, 4});
        return out;
    }
    // (button(): a Quiet button's body text, its icon and gap, 12 px each side)
    static float linkWidth(const Link& l) { return measure(fonts().body, tr(l.label)).x + px(18) + px(10) + px(12) * 2; }
    // The rows the links take in a panel `width` wide (they wrap: a long translation or a narrow window).
    int linkRows(GameId id, const GameStatus& s, float width) const {
        int rows = 1;
        float x = 0;
        for (const Link& l : links(id, s)) {
            const float w = linkWidth(l);
            if (x > 0 && x + px(4) + w <= width) x += px(4) + w;
            else {
                if (x > 0) ++rows;
                x = w;
            }
        }
        return rows;
    }
    // The grid and, when not installing, the links under it.
    float gridHeight(GameId id, const GameStatus& s, bool installing, float width) const {
        const int rows = gridRows(s, installing);
        const int linkRowCount = installing ? 0 : linkRows(id, s, width);
        return px(12) + px(38) * rows + px(8) * std::max(rows - 1, 0) + (installing ? 0.0f : px(8) + px(30) * linkRowCount + px(4) * (linkRowCount - 1));
    }
    void takeFocusNow() {
        if (ImGui::IsWindowAppearing()) setFocus(GImGui->LastItemData.ID, ImGui::GetCurrentWindow(), !input::tracker().lastWasMouse());
    }
    std::string detail(GameId id, const GameStatus& s, bool installing) const {
        const GameInfo& g = game(id);
#if defined(CANE_HACKPACK)
        if (id == GameId::Hackpack) return hackpackDetail(s, installing);
#endif
#if defined(CANE_PRIVATE_PS3_TOOLS)
        if (id == GameId::Sly4)
            return installing ? tr("Installing your game files. Keep the launcher open until it finishes.") :
                sly4::assetsUpgradable(m_backend) ? "Installed by an older version of SafeHouse: Start (or choosing the disc again) converts it in place." :
                s.assets ? "Game files installed. Reinstall from a decrypted USA PS3 disc image or a game folder with BCUS98247 data." :
                "Install from a decrypted USA PS3 disc image or a game folder with BCUS98247 data.";
#endif
        if (!installable(id)) return trf("A native port of %s is in development. There is nothing to install yet.", g.title);
        if (installing) return tr("Installing your game files. Keep the launcher open until it finishes.");
        if (s.outdated)
            return trf("A SafeHouse update changed the format of the %s game files, so they must be extracted from your disc "
                       "again before you can play. It takes a few minutes; your saves and settings are kept.", g.shortName);
        if (s.repair) return trf("This installation is damaged or incomplete. Repair it from your %s disc image.", g.shortName);
        if (s.assets) {
            std::string from = s.iso.empty() ? std::string(tr("Game files installed")) : trf("Installed from %s", utf8(path(s.iso).filename()).c_str());
            if (!s.runtime) from += ". " + trf("The %s port is not ready to play yet; your files are ready for it.", g.shortName);
            return from;
        }
        std::string text = trf("Install from your own %s disc image (%s). Needs %s of free space.", g.shortName, supportedRegionList(id).c_str(),
                               spaceRange(id).c_str());
        if (!s.runtime) text += std::string(" ") + tr("The port itself is still in development.");
        return text;
    }
    // The region dropdown (shown with two or more installed regions). The choice is remembered at once
    // (launcher.json "regions"): Play, the folders, Verify and Add to Steam then use that region.
    void regionPicker(GameId id, const GameStatus& s, float width, bool busy) {
        const float labelW = px(84);
        const ImVec2 p = ImGui::GetCursorPos();
        ImGui::SetCursorPosY(p.y + (controlHeight() - fonts().caption->FontSize) * 0.5f);
        text(tr("Region"), fonts().tab, color::text2);
        ImGui::SetCursorPos({ p.x + labelW, p.y });
        ImGui::BeginDisabled(busy);
        pushComboStyle();
        ImGui::SetNextItemWidth(width - labelW);
        const std::string preview = tr(s.regionName()) + (s.outdated ? std::string("  ·  ") + tr("update needed") : std::string());
        const ImVec2 at = ImGui::GetCursorScreenPos();
        if (beginCombo("##region", preview.c_str())) {
            for (const auto& r : s.regions) {
                const std::string label = tr(r.name()) + (r.outdated ? std::string("  ·  ") + tr("update needed") : !r.current ? std::string("  ·  ") + tr("needs repair") : std::string());
                if (ImGui::Selectable(label.c_str(), r.region == s.region) && r.region != s.region && !m_fixture) {
                    try {
                        m_backend.setSelectedRegion(id, r.region);
                    } catch (...) {
                    }
                    invalidate();
                }
                if (r.region == s.region && ImGui::IsWindowAppearing()) ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }
        recordLayout("region", ImRect(at, { at.x + width - labelW, at.y + controlHeight() }));
        popComboStyle();
        ImGui::EndDisabled();
        ImGui::SetCursorPos({ p.x, p.y + controlHeight() + px(10) });
    }
    // "Re-extract": the asset format changed. With the remembered disc image: extract it again now, or choose
    // another; without it: choose the disc image on the install page.
    void drawReextractDialog() {
        if (m_confirmReextract >= 0) {
            ImGui::OpenPopup("Re-extract##confirm");
            m_reextractGame = m_confirmReextract;
            m_confirmReextract = -1;
            const GameId id = static_cast<GameId>(m_reextractGame);
            const auto& st = m_status[static_cast<size_t>(id)];
            m_reextractIso = st.iso;
            if (m_reextractIso.empty() && !m_fixture) m_reextractIso = m_backend.rememberedIso(id);
            std::error_code ec;
            m_reextractIsoFound = !m_reextractIso.empty() && (m_fixture || fs::is_regular_file(path(m_reextractIso), ec));
        }
        ImGui::SetNextWindowSize({ px(560), 0 });
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { px(24), px(22) });
        if (ImGui::BeginPopupModal("Re-extract##confirm", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove)) {
            const GameId id = static_cast<GameId>(std::clamp(m_reextractGame, 0, kGameCount - 1));
            const auto& st = m_status[static_cast<size_t>(id)];
            const std::string region = st.regionName();
            heading(trf("Re-extract %s?", (std::string(game(id).shortName) + (region.empty() ? "" : " (" + tr(region) + ")")).c_str()).c_str());
            textWrapped(trf("A SafeHouse update changed the format of the %s game files. The files installed from your disc are in the old format, so the disc must be extracted again "
                            "before you can play. This takes a few minutes. Your saves and settings are not touched.", game(id).shortName).c_str(),
                        fonts().body, color::text2);
            gap(6);
            if (m_reextractIsoFound) {
                text(tr("Disc image"), fonts().caption, color::muted);
                tighten(4);
                textWrapped(utf8(path(m_reextractIso).filename()).c_str(), fonts().tab, color::text);
                tighten(4);
                textWrapped(utf8(path(m_reextractIso).parent_path()).c_str(), fonts().caption, color::muted);
            } else if (!m_reextractIso.empty())
                textWrapped(trf("The disc image it was installed from was not found: %s. Choose your disc image.", m_reextractIso.c_str()).c_str(),
                            fonts().body, color::warning);
            gap(8);
            const float w = std::floor((ImGui::GetContentRegionAvail().x - px(12) * 2) / 3.0f);
            if (button(tr("Cancel"), Tone::Secondary, { w, 0 }) || ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
                ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false))
                ImGui::CloseCurrentPopup();
            ImGui::SameLine(0, px(12));
            if (button(m_reextractIsoFound ? tr("Other disc…") : tr("Choose disc…"), m_reextractIsoFound ? Tone::Secondary : Tone::Primary, { w, 0 },
                       Icon::Disc)) {
                ImGui::CloseCurrentPopup();
                if (!m_fixture && openInstall) openInstall(id);
            }
            if (!m_reextractIsoFound) takeFocusNow();
            if (m_reextractIsoFound) {
                ImGui::SameLine(0, px(12));
                if (button(tr("Re-extract"), Tone::Cta, { w, 0 }, Icon::Refresh)) {
                    ImGui::CloseCurrentPopup();
                    if (!m_fixture && reextract) {
                        installingGame = static_cast<int>(id);
                        reextract(id, m_reextractIso);
                    }
                }
                takeFocusNow();
            }
            ImGui::EndPopup();
        }
        ImGui::PopStyleVar();
    }
    // Sly 3's warning banner (brand::sly3Notice) at the top of its page; returns its height.
    float earlyBanner(ImVec2 p, float width) {
        auto* dl = ImGui::GetWindowDrawList();
        ImFont* f = fonts().body;
        const float iw = px(20), padX = px(16), textW = width - padX * 2 - iw - px(12);
        const auto t = f->CalcTextSizeA(f->FontSize, FLT_MAX, textW, tr(brand::sly3Notice));
        const float h = std::max(px(44), t.y + px(20));
        const ImVec2 b{ p.x + width, p.y + h };
        dl->AddRectFilled(p, b, ink(color::warning, 0.12f), px(10));
        dl->AddRect(p, b, ink(color::warning, 0.55f), px(10), 0, px(1));
        drawIcon(dl, Icon::Warning, { p.x + padX + iw * 0.5f, p.y + h * 0.5f }, iw, ink(color::warning));
        dl->AddText(f, f->FontSize, { p.x + padX + iw + px(12), std::round(p.y + (h - t.y) * 0.5f) }, ink(color::text), tr(brand::sly3Notice),
                    nullptr, textW);
        recordLayout("sly3-notice", ImRect(p, b));
        return h;
    }
    // The one-time confirmation before Sly 3 starts ("Don't show again": launcher.json "sly3_notice_hidden").
    void drawSly3Notice() {
        if (m_confirmSly3) {
            ImGui::OpenPopup("Sly 3##notice");
            m_confirmSly3 = false;
            m_sly3DontShow = false;
        }
        ImGui::SetNextWindowSize({ px(540), 0 });
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { px(24), px(22) });
        if (ImGui::BeginPopupModal("Sly 3##notice", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove)) {
            heading(tr("Sly 3 is in early development"));
            textWrapped(tr("Sly 3: Honor Among Thieves is not fully playable yet. Expect missing features, visual and audio problems, "
                        "and crashes. Progress may stop at points the port cannot handle yet."),
                        fonts().body, color::text2);
            gap(4);
            toggleRow(tr("Don't show again"), &m_sly3DontShow, nullptr, px(48));
            gap(8);
            const float w = std::floor((ImGui::GetContentRegionAvail().x - px(12)) * 0.5f);
            if (button(tr("Cancel"), Tone::Secondary, { w, 0 }) || ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
                ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false))
                ImGui::CloseCurrentPopup();
            ImGui::SameLine(0, px(12));
            if (button(tr("Play anyway"), Tone::Cta, { w, 0 }, Icon::Play)) {
                ImGui::CloseCurrentPopup();
                if (m_sly3DontShow && !m_fixture) try {
                        m_backend.hideSly3Notice();
                    } catch (...) {
                    }
                m_sly3Confirmed = true;
                play(GameId::Sly3);
            }
            takeFocusNow();
            ImGui::EndPopup();
        }
        ImGui::PopStyleVar();
    }
    // The call-to-action button (Play / Install), larger than the others.
    static bool bigButton(const char* label, ImVec2 size, Icon icon) {
        return button(label, Tone::Cta, size, icon, fonts().heading);
    }
    // A non-interactive plate in place of the main action.
    static void badge(const char* label, ImVec2 size) {
        auto* dl = ImGui::GetWindowDrawList();
        const ImVec2 p = ImGui::GetCursorScreenPos();
        dl->AddRectFilled(p, { p.x + size.x, p.y + size.y }, ink(color::surface, 0.85f), px(8));
        dl->AddRect(p, { p.x + size.x, p.y + size.y }, ink(color::borderStrong), px(8), 0, px(1));
        const auto t = measure(fonts().heading, label);
        const float iw = px(22), x = std::round(p.x + (size.x - t.x - iw - px(10)) * 0.5f);
        drawIcon(dl, Icon::Wrench, { x + iw * 0.5f, p.y + size.y * 0.5f }, iw, ink(color::text2));
        dl->AddText(fonts().heading, fonts().heading->FontSize, { x + iw + px(10), std::round(p.y + (size.y - t.y) * 0.5f) }, ink(color::text2), label);
        recordLayout(label, ImRect(p, { p.x + size.x, p.y + size.y }));
        ImGui::Dummy(size);
    }
    void progressButton(ImVec2 size) {
        float progress = 0;
        std::string stage;
        {
            std::lock_guard lock(m_job.mutex);
            progress = m_job.progress;
            stage = m_job.stage;
        }
        auto* dl = ImGui::GetWindowDrawList();
        const ImVec2 p = ImGui::GetCursorScreenPos();
        dl->AddRectFilled(p, { p.x + size.x, p.y + size.y }, ink(color::surface), px(8));
        dl->AddRectFilled(p, { p.x + size.x * std::clamp(progress, 0.0f, 1.0f), p.y + size.y }, ink(color::primary, 0.55f), px(8));
        dl->AddRect(p, { p.x + size.x, p.y + size.y }, ink(color::borderStrong), px(8), 0, px(1));
        char label[96];
        std::snprintf(label, sizeof(label), "%s · %.0f%%", stage.empty() ? tr("Installing") : stageLabel(stage).c_str(), progress * 100);
        const auto t = measure(fonts().tab, label);
        dl->AddText(fonts().tab, fonts().tab->FontSize, { std::round(p.x + (size.x - t.x) * 0.5f), std::round(p.y + (size.y - t.y) * 0.5f) },
                    ink(color::text), label);
        ImGui::Dummy(size);
    }
    // Sly 2's "Play in VR" button: a PC build, the game ready, a headset (or SteamVR, which the game starts) found
    bool vrAvailable(GameId id) {
        if constexpr (!vrprobe::kSupported) return false;
        const auto& s = status(id);
        return id == GameId::Sly2 && s.assets && s.runtime && m_vr.available();
    }
    std::string vrTooltip(GameId id) const {
        const auto r = m_vr.result();
        std::string text = trf("Start %s on your VR headset.", game(id).shortName);
        if (r.state == vrprobe::State::SteamVrIdle) text += "\n" + std::string(tr("SteamVR starts with the game."));
        else if (!r.headset.empty() || !r.runtime.empty())
            text += "\n" + (r.headset.empty() ? r.runtime : r.runtime.empty() ? r.headset : r.headset + " (" + r.runtime + ")");
        return text;
    }
    void play(GameId id, bool vr = false) {
        if (m_job.busy) return;
        // Sly 3 asks first (until "Don't show again").
        if (id == GameId::Sly3 && !m_sly3Confirmed && !m_backend.sly3NoticeHidden()) {
            m_confirmSly3 = true;
            return;
        }
        m_sly3Confirmed = false;
        if (m_fixture) return;
#if defined(CANE_PRIVATE_PS3_TOOLS)
        if (id == GameId::Sly4) {
            playingGame = static_cast<int>(id);
            m_job.start(std::string("Playing ") + game(id).shortName,
                        [this](const auto& log) { sly4::play(m_backend, m_job.cancel, log); });
            return;
        }
#endif
        playingGame = static_cast<int>(id);
        m_job.start(std::string("Playing ") + game(id).shortName,
                    [this, id, vr](const auto& log) { m_backend.play(id, m_job.cancel, log, {}, vr); });
    }
    // Bentley's Hackpack is offered in builds that have it (CANE_BUILD_BENTLEY: the launcher's CANE_HACKPACK); it
    // installs from the PSN download or an RPCS3 game folder, not from a disc image (games.h installable()).
    static constexpr bool hackpackOffered(GameId id) {
#if defined(CANE_HACKPACK)
        return id == GameId::Hackpack;
#else
        (void)id;
        return false;
#endif
    }
#if defined(CANE_HACKPACK)
    // Hackpack installs from RPCS3, a package folder, or a ZIP containing the packages and license.
    enum class HackpackPick { Folder, Zip };
    filedialog::Async m_hpNativePicker;
    std::optional<HackpackPick> m_hpPick;
    std::string m_hpNote;
    bool m_hpReinstallMenu = false;
    static const char* hackpackPickerTitle(HackpackPick kind) {
        return kind == HackpackPick::Folder ? tr("Choose the USA game .pkg, unlock .pkg and .rap folder or RPCS3 game folder")
                                          : tr("Choose the USA Hackpack ZIP");
    }
    void openHackpackPicker(HackpackPick kind) {
        ImGuiFileDialog::Instance()->OpenDialog("hackpack-source", hackpackPickerTitle(kind),
                                                kind == HackpackPick::Folder ? nullptr : ".*",
                                                utf8(filedialog::startFolder({})), "", 1, nullptr, ImGuiFileDialogFlags_Modal);
    }
    void startHackpackPicker(HackpackPick kind) {
        m_hpPick = kind;
        const auto nativeKind = kind == HackpackPick::Folder ? filedialog::Kind::PickFolder : filedialog::Kind::OpenFile;
        if (!m_hpNativePicker.start(nativeKind, hackpackPickerTitle(kind), filedialog::startFolder({}))) openHackpackPicker(kind);
    }
    bool m_hpImporting = false;   // (Android: the document picker's copy in progress)
    bool m_hpWatch = false;       // (an install job of the page: its failure becomes the note)
    void startHackpackInstall(const std::string& source) {
        if (m_fixture || m_job.busy) return;
        m_hpNote.clear();
        installingGame = static_cast<int>(GameId::Hackpack);
        m_hpWatch = true;
        m_job.start("Installation", [this, source](const auto& log) { m_backend.installHackpack(source, m_job.cancel, log); });
    }
    void finishHackpackPick(HackpackPick kind, const std::string& selected) {
        m_hpPick.reset();
        if (selected.empty()) return;
        if (kind == HackpackPick::Folder) {
            std::error_code ec;
            if (!fs::is_directory(path(selected), ec)) {
                m_hpNote = tr("That folder does not exist.");
                return;
            }
        }
        startHackpackInstall(selected);
    }
    void drawHackpackPicker() {
        if (!m_hpPick) return;
        const HackpackPick kind = *m_hpPick;
        if (auto result = m_hpNativePicker.poll()) {
            if (result->status == filedialog::Status::Unavailable || result->status == filedialog::Status::Failed) {
                openHackpackPicker(kind);
            } else {
                finishHackpackPick(kind, result->status == filedialog::Status::Chosen ? result->path : std::string{});
                return;
            }
        }
        auto* picker = ImGuiFileDialog::Instance();
        if (!picker->Display("hackpack-source", ImGuiWindowFlags_NoCollapse, { px(650), px(400) }, { px(1100), px(760) }))
            return;
        const std::string selected = !picker->IsOk() ? std::string{} :
            kind == HackpackPick::Folder ? picker->GetCurrentPath() : picker->GetFilePathName();
        picker->Close();
        finishHackpackPick(kind, selected);
    }
    void hackpackInstall() {
        if (m_fixture || m_job.busy || m_hpPick || m_hpImporting) return;
        const std::string source = m_backend.findHackpackSource();
#if !defined(CANE_ANDROID)
        if (source.empty()) {
            m_hpNote = hp::kNoRpcs3Game;
            return;
        }
        if (hp::findFullRap(hp::rpcs3RapFolders(path(source))).empty()) {
            m_hpNote = hp::missingFullRap();
            return;
        }
#endif
#if defined(CANE_ANDROID)
        if (source.empty()) {
            m_hpImporting = true;
            android::requestHackpackImport(false);
            return;
        }
#endif
        startHackpackInstall(source);
    }
    // "Install from a folder…": the folder with the .pkg and the .rap, or RPCS3's game folder
    void hackpackInstallFromFolder() {
        if (m_fixture || m_job.busy || m_hpPick) return;
#if defined(CANE_ANDROID)
        if (!m_hpImporting) m_hpImporting = true, android::requestHackpackImport(true);   // (a folder: RPCS3's / the .pkg's)
#else
        startHackpackPicker(HackpackPick::Folder);
#endif
    }
    void hackpackInstallFromZip() {
        if (m_fixture || m_job.busy || m_hpPick) return;
#if defined(CANE_ANDROID)
        if (!m_hpImporting) m_hpImporting = true, android::requestHackpackImport(false);
#else
        startHackpackPicker(HackpackPick::Zip);
#endif
    }
    bool drawHackpackSourceButtons(float width) {
        const bool folder = button(tr("Install from a folder…"), Tone::Secondary, { width, 0 }, Icon::Folder);
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
            ImGui::SetTooltip("%s", tr("A folder with the PSN download (the .pkg and its .rap license), or RPCS3's game folder\n"
                                       "(dev_hdd0/game/NPUA80882), when it is not found automatically."));
        gap(-4);
        const bool zip = button(tr("Install from ZIP…"), Tone::Secondary, { width, 0 }, Icon::Folder);
        if (folder) hackpackInstallFromFolder();
        if (zip) hackpackInstallFromZip();
        return folder || zip;
    }
    void drawHackpackReinstall() {
        if (m_hpReinstallMenu) {
            ImGui::OpenPopup("Hackpack##reinstall");
            m_hpReinstallMenu = false;
        }
        ImGui::SetNextWindowSize({ px(420), 0 });
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { px(24), px(22) });
        if (ImGui::BeginPopupModal("Hackpack##reinstall", nullptr,
                                   ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove)) {
            heading(tr("Reinstall"));
            gap(4);
            const float width = ImGui::GetContentRegionAvail().x;
#if defined(CANE_ANDROID)
            const std::string automatic = tr("Install");
#else
            const std::string automatic = std::string(tr("Install")) + " (RPCS3)";
#endif
            const bool useAutomatic = button(automatic.c_str(), Tone::Primary, { width, 0 }, Icon::Disc);
            takeFocusNow();
            gap(-4);
            const bool picked = drawHackpackSourceButtons(width);
            gap(4);
            const bool cancel = button(tr("Cancel"), Tone::Quiet, { 0, 0 }) ||
                ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false);
            if (useAutomatic || picked || cancel) ImGui::CloseCurrentPopup();
            if (useAutomatic) hackpackInstall();
            ImGui::EndPopup();
        }
        ImGui::PopStyleVar();
    }
    std::string hackpackDetail(const GameStatus& s, bool installing) const {
        if (installing) return tr("Installing your game files. Keep the launcher open until it finishes.");
        if (s.assets) {
            const std::string license = m_backend.hackpackLicense();
            if (m_backend.hackpackOutdated())
                return m_backend.hackpackInstalledVersion() < hackpackUpgradableFrom
                           ? std::string(tr("These game files are from an older SafeHouse version: reinstall the game to keep playing."))
                           : std::string(tr("A SafeHouse update changed the game files' format: Play updates them first (a minute or two)."));
            std::string text = license == "full" ? tr("Game files installed: the full game.")
                                                 : tr("Game files installed: the trial. Add your license (.rap) beside the .pkg and reinstall for the full game.");
            if (!s.runtime) text += " " + trf("The %s port is not ready to play yet; your files are ready for it.", game(GameId::Hackpack).shortName);
            return text;
        }
        std::string text = tr("Use the USA version (NPUA80882). Install looks for RPCS3 first. You can also choose a folder or ZIP "
                              "containing your game .pkg, unlock .pkg and full-game .rap.");
        if (!s.runtime) text += std::string(" ") + tr("The port itself is still in development.");
        return text;
    }
    // Play / Install, source or reinstall actions, links, and any wrapped installation note.
    float hackpackPanelH(const GameStatus& s, bool installing, float width) const {
        float note = 0.0f;
        if (!m_hpNote.empty()) {
            ImFont* font = fonts().caption;
            note = px(4) + std::max(px(24), font->CalcTextSizeA(font->FontSize, FLT_MAX, width, m_hpNote.c_str()).y + px(4));
        }
        const float rows = installing ? 0.0f : (s.assets ? 0.0f : px(8 + 38)) + px(12 + 30) +
                                               shortcutRowsHeight(GameId::Hackpack, s, width);
        return px(58 + 12 + 38) + rows + note;
    }
    void hackpackActions(const GameStatus& s, ImVec2 size, float margin, float actionsW, bool narrow, float blockTop, float blockH,
                         float actionsH, bool busy,
                         bool playing, bool installing) {
        if (m_hpWatch && !m_job.busy) {
            m_hpWatch = false;
            std::lock_guard lock(m_job.mutex);
            if (m_job.message != "Completed" && m_job.message != "Ready") m_hpNote = m_job.message;
        }
#if defined(CANE_ANDROID)
        // Android: the files picked with the document picker are copied into the app first (NativeBridge.importHackpack)
        if (m_hpImporting) {
            const android::ImportStatus st = android::hackpackImport();
            if (!st.pending) {
                m_hpImporting = false;
                if (!st.error.empty()) m_hpNote = st.error;
                else if (!st.path.empty()) startHackpackInstall(st.path);
                else m_hpNote.clear();
            } else {
                char text[96];
                std::snprintf(text, sizeof text, "%d%%", int(st.progress * 100));
                m_hpNote = text;
            }
        }
#endif
        const bool ready = s.assets && s.runtime;
        // (Play / Install, the grid of two rows, the note)
        const float ax = narrow ? margin : size.x - margin - actionsW;
        const float ay = narrow ? size.y - margin - actionsH : blockTop + std::max(0.0f, blockH - actionsH);
        ImGui::SetCursorPos({ ax, ay });
        ImGui::BeginGroup();
        const ImVec2 cta{ actionsW, px(58) };
        if (playing) {
            if (button(tr("Stop game"), Tone::Danger, cta, Icon::Stop)) m_job.cancel = true;
            takeFocus(!input::tracker().lastWasMouse());
        } else if (installing) {
            progressButton(cta);
        } else if (s.assets && !s.runtime) {
            badge(tr("In development"), cta);
        } else {
            ImGui::BeginDisabled(busy);
            if (bigButton(ready ? tr("Play") : tr("Install"), cta, ready ? Icon::Play : Icon::Disc)) {
                if (ready) play(GameId::Hackpack);
                else hackpackInstall();
            }
            takeFocus(!input::tracker().lastWasMouse());
            ImGui::EndDisabled();
        }
        gap(0);
        const float half = std::floor((actionsW - px(8)) * 0.5f);
        ImGui::BeginDisabled(busy);
        if (installing) {
            ImGui::EndDisabled();
            if (button(tr("Show progress"), Tone::Secondary, { actionsW, 0 }, Icon::ChevronRight) && openInstall) openInstall(GameId::Hackpack);
            ImGui::BeginDisabled(busy);
        } else if (s.assets) {
            if (button(tr("Reinstall"), Tone::Secondary, { half, 0 }, Icon::Disc)) m_hpReinstallMenu = true;
            ImGui::SameLine(0, px(8));
            if (button(tr("Uninstall"), Tone::Secondary, { half, 0 }, Icon::Trash)) m_confirmUninstall = static_cast<int>(GameId::Hackpack);
        } else {
            drawHackpackSourceButtons(actionsW);
        }
        ImGui::EndDisabled();
        if (!installing) {
            gap(0);
            if (button(tr("Open save folder"), Tone::Quiet, { 0, px(30) }, Icon::Folder)) openFolderSafe(m_backend.userDir(GameId::Hackpack));
            if (s.assets) {
                ImGui::SameLine(0, px(4));
                if (button(tr("Open game folder"), Tone::Quiet, { 0, px(30) }, Icon::Folder)) openFolderSafe(m_backend.dataDir(GameId::Hackpack));
            }
            if (ready) {
                ImGui::SameLine(0, px(4));
                ImGui::BeginDisabled(busy);
                if (button(tr("Speedrunner mode"), Tone::Quiet, { 0, px(30) }, Icon::Star)) openSpeedrun(GameId::Hackpack);
                ImGui::EndDisabled();
            }
            drawShortcutRows(GameId::Hackpack, s, actionsW, busy);
        }
        if (!m_hpNote.empty()) {
            gap(4);
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + actionsW);
            wrapped(m_hpNote.c_str(), fonts().caption, color::muted);
            ImGui::PopTextWrapPos();
        }
        ImGui::EndGroup();
    }
#else
    void hackpackActions(const GameStatus&, ImVec2, float, float, bool, float, float, float, bool, bool, bool) {}
    float hackpackPanelH(const GameStatus&, bool, float) const { return 0.0f; }
#endif
    void verify(GameId id) {
        if (m_fixture || m_job.busy) return;
        m_job.start("Verification", [this, id](const auto& log) {
            verifyInstallation(
                m_backend.dataDir(id),
                [&](size_t n, size_t total, const std::string& name) {
                    log(json({ { "stage", "verify" }, { "completed", n }, { "total", total }, { "item", name } }).dump());
                },
                [&] { return m_job.cancel.load(); });
        });
    }
    void exportTextures(GameId id) {
        if (m_fixture || m_job.busy) return;
        m_job.start("Texture export", [this, id](const auto& log) { m_backend.exportTextures(id, m_job.cancel, log); });
    }
    void openFolderSafe(const fs::path& folder) {
        if (m_fixture) return;
        try {
            fs::create_directories(folder);
            openFolder(folder);
        } catch (const std::exception& e) {
            std::lock_guard lock(m_job.mutex);
            m_job.message = e.what();
        }
    }
    void refresh() {
        if (m_fixture) return;
        const double now = ImGui::GetCurrentContext() ? ImGui::GetTime() : 0.0;
        const bool busy = m_job.busy.load();
        if (!((m_wasBusy && !busy) || now >= m_nextCheck)) {
            m_wasBusy = busy;
            return;
        }
        m_wasBusy = busy;
        m_nextCheck = now + 1.0;
        try {
            m_steam = steam::find();
        } catch (...) {
            m_steam.reset();
        }
        for (const auto& g : games()) {
            auto& s = m_status[static_cast<size_t>(g.id)];
            s.regions = m_backend.installations(g.id);
            s.region = m_backend.selectedRegion(g.id);
            s.assets = (installable(g.id) || hackpackOffered(g.id)) && m_backend.assetsInstalled(g.id);
#if defined(CANE_PRIVATE_PS3_TOOLS)
            if (g.id == GameId::Sly4) s.assets = sly4::assetsInstalled(m_backend);
#endif
            s.runtime = m_backend.runtimeAvailable(g.id);
#if defined(CANE_PRIVATE_PS3_TOOLS)
            if (g.id == GameId::Sly4) s.runtime = sly4::runtimeAvailable(m_backend);
#endif
            s.repair = installable(g.id) && !s.assets && m_backend.needsRepair(g.id);
            s.outdated = installable(g.id) && m_backend.needsReextract(g.id);
#if defined(CANE_HACKPACK)
            if (g.id == GameId::Hackpack) s.outdated = s.assets && m_backend.hackpackOutdated();   // (Play updates it)
#endif
            s.texturesMissing = m_backend.texturesMissing(g.id);
            s.iso = s.assets || s.outdated ? m_backend.rememberedIso(g.id) : std::string{};
            s.inSteam = m_steam && s.assets && s.runtime && steam::added(*m_steam, g.id);
            s.onDesktop = s.assets && s.runtime && shortcut::supported(g.id) && shortcut::exists(g.id, shortcut::Where::Desktop);
        }
    }
#if defined(CANE_PRIVATE_PS3_TOOLS)
    sly4::InstallPicker m_privatePs3Picker;
#endif
    LauncherBackend& m_backend;
    Job& m_job;
    std::array<GameStatus, kGameCount> m_status{};
    double m_nextCheck = 0;
    bool m_wasBusy = false, m_fixture = false;
    bool m_showPreviewError = false;
    std::string m_previewError;
    bool m_showCrash = false;
    std::string m_crashHeading, m_crashText;
    int m_confirmUninstall = -1, m_pending = -1;
    int m_speedrunGame = -1, m_speedrunCategory = 0;
    bool m_confirmSly3 = false, m_sly3Confirmed = false, m_sly3DontShow = false;
    std::optional<steam::Installation> m_steam;
    vrprobe::Probe m_vr;
    int m_confirmSteam = -1, m_steamGame = -1;
    int m_confirmReextract = -1, m_reextractGame = -1;
    std::string m_reextractIso;
    bool m_reextractIsoFound = false;
    bool m_steamRunning = false, m_showSteamResult = false, m_steamOk = false;
    std::string m_steamMessage;
    int m_confirmShortcut = -1, m_shortcutGame = -1;
    bool m_shortcutExists = false, m_shortcutMenu = false, m_showShortcutResult = false, m_shortcutOk = false;
    std::string m_shortcutFolder, m_shortcutHeading, m_shortcutMessage;
};
} // namespace cane::ui
