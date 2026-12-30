#pragma once
// The ShadowNet page (the rail's "ShadowNet"; shadownet/): the account (a ThiefTag and a password; sign in / out, change
// the password, delete), each game's Cross-Save (view, upload a local slot with the overwrite warning, download into a
// free slot, delete), the leaderboards of Bentley's Hackpack's stages (everybody, friends, around the player), and the
// trophies of Sly 1, 2 and 3 and of Bentley's Hackpack (trophies_view.h: the local files, synced with the account when signed in).
// What it knows and asks is ../shadownet_account.h; here is how it looks.
#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

#include "../shadownet_account.h"
#include "trophies_view.h"
#include "games.h"
#include "widgets.h"

namespace cane::ui {

class ShadowNetPage : public ShadowNetAccount {
public:
    explicit ShadowNetPage(LauncherBackend& backend)
        : ShadowNetAccount(backend.locations.config / "shadownet", folders(backend)), m_trophies(folders(backend), m_client) {}

    // The page was opened.
    void open() {
        if (m_fixture) return;
        loadLocal();
        checkAccount();
        if (m_section == Saves) loadSaves();
        if (m_section == Boards) loadBoard();
        m_trophies.load(m_signedIn);   // (signed in: each game's trophies synced with the account)
    }
    bool back() {
        if (m_form != Form::SignIn && !m_signedIn) {
            m_form = Form::SignIn;
            clearMessages();
            return true;
        }
        return false;
    }
    std::vector<launcher::Hint> hints() const {
        return { { backButton(), GLFW_KEY_ESCAPE, N_("Back") }, { confirmButton(), GLFW_KEY_ENTER, N_("Select") } };
    }

    // --screenshot fixtures: shadownet[:signin|register|account|saves|boards|boards-offline|trophies|trophies-sly3|trophies-local|password|delete|upload|download]
    void fixture(const std::string& screen) {
        m_fixture = true;
        m_fixtureScreen = screen;
        m_signedIn = !(screen.empty() || screen == "signin" || screen == "register" || screen == "trophies-local");
        m_account = {{"id", 7}, {"thieftag", "FridiNaTor"}};
        if (screen == "register") {
            m_form = Form::Register;
            std::snprintf(m_tag, sizeof m_tag, "%s", "FridiNaTor");
            std::snprintf(m_password, sizeof m_password, "%s", "correct horse");
            std::snprintf(m_password2, sizeof m_password2, "%s", "correct horse");
        }
        const int64_t t = 1796087000;
        m_cloud.clear();
        m_cloud["sly2"] = {{"game", "sly2"}, {"revision", 3}, {"summary", "Episode 4: Jailbreak - 52%"}, {"safehouse_version", "0.3.153"},
                           {"platform", "steamdeck"}, {"uploaded_at", t}, {"progress", {{"percent", 52}}}};
        m_cloud["hackpack"] = {{"game", "hackpack"}, {"revision", 1}, {"summary", "64% - 120 tokens, 31 prizes"}, {"safehouse_version", "0.3.153"},
                               {"platform", "windows"}, {"uploaded_at", t - 86400}, {"progress", {{"percent", 64}}}};
        m_savesLoaded = true;
        m_local.clear();
        for (const auto& g : gameRows()) m_local[g.key] = {};
        for (int i : {0, 1, 4}) {
            shadownet::saves::Slot s;
            s.index = i;
            s.modified = t - 3600 * (i + 1);
            s.summary = i == 0 ? "Episode 5: Menace from the North, eh! - 61%" : i == 1 ? "Episode 2: The Black Chateau - 18%" : "";
            m_local["sly2"].push_back(s);
        }
        {
            shadownet::saves::Slot s;
            s.index = 0;
            s.modified = t - 7200;
            s.summary = "71% - 140 tokens, 40 prizes";
            m_local["hackpack"].push_back(s);
        }
        if (screen == "saves" || screen == "upload" || screen == "download") m_section = Saves;
        if (screen == "upload") {
            m_saveGame = "sly2";
            m_uploadSlot = 0;
            m_dialog = Dialog::Upload;
        }
        if (screen == "download") {
            m_saveGame = "hackpack";
            m_dialog = Dialog::Download;
        }
        if (screen == "boards") {
            m_section = Boards;
            json entries = json::array();
            const char* tags[] = {"Carmelita", "FridiNaTor", "Murray", "BentleyHacks", "Penelope", "DimitriLousteau"};
            const char* plats[] = {"windows", "steamdeck", "linux", "quest", "android", "macos"};
            for (int i = 0; i < 6; ++i)
                entries.push_back({{"rank", i + 1}, {"account_id", 6 + i}, {"thieftag", tags[i]}, {"value", 98000 - i * 7350},
                                   {"safehouse_version", i < 3 ? "0.6.0" : "0.6.1"}, {"platform", plats[i]}, {"created_at", t - i * 50000}});
            m_board = {{"total", 6}, {"offset", 0}, {"entries", entries}};
            m_myBest = {{"rank", 2}, {"value", 90650}};
        }
        if (screen == "boards-offline") {
            m_section = Boards;
            failed(shadownet::Error{0, "network", {}, {}});
        }
        if (screen == "trophies" || screen == "trophies-sly3" || screen == "trophies-local") {
            m_section = Trophies;
            m_trophies.fixture(m_signedIn, screen == "trophies-sly3" ? 2 : 0);
            m_trophiesBelow = screen == "trophies-local";
        }
        if (screen == "delete") m_dialog = Dialog::DeleteAccount;
        if (screen == "password") m_dialog = Dialog::ChangePassword;
    }

    void draw(bool gameRunning) {
        poll();
        m_gameRunning = gameRunning;
        titleBar("ShadowNet", false, tr("Your SafeHouse account: Cross-Saves and trophies on all your devices, and the leaderboards of Bentley's Hackpack."));
        messages();
        if (!m_signedIn) {
            if (!m_trophiesBelow) signedOutForms();
            localTrophies();
            return;
        }
        accountHeader();
        gap(10);
        std::vector<const char*> labels = { tr("Account"), tr("Cross-Saves"), tr("Leaderboards"), tr("Trophies") };
        int section = m_section;
        if (segmented("sn-sections", &section, labels, std::min(ImGui::GetContentRegionAvail().x, px(640)))) {
            m_section = section;
            clearMessages();
            if (m_section == Saves) loadSaves();
            if (m_section == Boards) loadBoard();
            if (m_section == Trophies) m_trophies.load(true);
        }
        gap(14);
        switch (m_section) {
        case Account: accountSection(); break;
        case Saves: savesSection(); break;
        case Boards: boardsSection(); break;
        case Trophies: m_trophies.draw(true); break;
        }
        if (m_section == Account) poweredBy();
    }

    void drawDialogs() { dialogs(); }

private:
    enum class Form { SignIn, Register };
    enum Section { Account, Saves, Boards, Trophies };
    enum class Dialog { None, ChangePassword, DeleteAccount, Upload, Download, DeleteSave, SignOutAll };
    static GameFolders folders(LauncherBackend& backend) {
        return { [&backend](GameId id) { return backend.userDir(id); },
                 [&backend](GameId id) { return id == GameId::Hackpack ? backend.hackpackDir() : backend.baseDir(id); } };
    }

    void finished(Op op, const R& r) override {
        if (!r.ok()) {
            if (op == Op::Upload && r.error.code == "save_conflict") m_dialog = Dialog::Upload;   // (asked again, with the new cloud save)
            return;
        }
        if (op == Op::SignIn || op == Op::Register) {
            m_trophies.load(true);   // (the trophies of every game synced with the account at once)
            m_password[0] = m_password2[0] = 0;
            m_section = Account;
            m_form = Form::SignIn;   // (for after the sign-out)
        } else m_dialog = Dialog::None;
    }

    // ------------------------------------------------------------------ pieces
    void messages() {
        if (!m_error.empty() && banner("sn-error", m_error, BannerTone::Error)) m_error.clear();
        if (!m_notice.empty() && banner("sn-notice", m_notice, BannerTone::Success)) m_notice.clear();
        if (!m_error.empty() || !m_notice.empty()) gap(6);
    }
    // A labelled field
    bool labelled(const char* label, const char* id, char* buf, size_t cap, launcher::Charset cs, const char* hint, bool password = false,
                  float width = 0) {
        field(label);
        return inputField(id, buf, cap, cs, hint, width,
                          (password ? ImGuiInputTextFlags_Password : 0) | ImGuiInputTextFlags_EnterReturnsTrue);
    }
    float formWidth() const { return std::min(ImGui::GetContentRegionAvail().x, px(560)); }
    bool primary(const char* label, bool enabled, Tone tone = Tone::Cta, Icon icon = Icon::None) {
        ImGui::BeginDisabled(!enabled || busy());
        const bool pressed = button(label, tone, { 0, 0 }, icon);
        ImGui::EndDisabled();
        return pressed;
    }
    void working() {
        if (!busy()) return;
        ImGui::SameLine(0, px(16));
        const ImVec2 p = ImGui::GetCursorScreenPos();
        spinner(ImGui::GetWindowDrawList(), { p.x + px(10), p.y + controlHeight() * 0.5f }, px(8));
        ImGui::Dummy({ px(20), controlHeight() });
    }

    // ------------------------------------------------------------------ signed out
    void signedOutForms() {
        const float w = formWidth();
        if (m_form == Form::SignIn || m_form == Form::Register) {
            int tab = m_form == Form::Register ? 1 : 0;
            const char* labels[] = { tr("Sign in"), tr("Create account") };
            if (segmented("sn-form", &tab, labels, w)) {
                m_form = tab ? Form::Register : Form::SignIn;
                clearMessages();
            }
            gap(12);
        }
        beginCard("sn-form-card", { w, 0 });
        switch (m_form) {
        case Form::SignIn: signInForm(); break;
        case Form::Register: registerForm(); break;
        }
        endCard();
        gap(10);
        caption(tr("ShadowNet is optional: every game works without an account. Your saves stay on this device until you upload them, your trophies until you sign in."));
        poweredBy();
    }
    void poweredBy() {
        gap(6);
        caption("powered by WarriorSpy", color::muted);
    }
    void signInForm() {
        heading(tr("Sign in to ShadowNet"));
        gap(4);
        bool go = labelled(tr("ThiefTag"), "##sn-login", m_login, sizeof m_login, launcher::Charset::Name, "FridiNaTor");
        go |= labelled(tr("Password"), "##sn-password", m_password, sizeof m_password, launcher::Charset::Password, "", true);
        gap(10);
        go |= primary(tr("Sign in"), m_login[0] && m_password[0]);
        working();
        if (go && m_login[0] && m_password[0] && !busy()) {
            signIn(m_login, m_password);
        }
    }
    void registerForm() {
        heading(tr("Create your ShadowNet account"));
        gap(4);
        labelled(tr("ThiefTag"), "##sn-tag", m_tag, sizeof m_tag, launcher::Charset::Name, tr("3 to 16 letters or digits"));
        labelled(tr("Password"), "##sn-pw1", m_password, sizeof m_password, launcher::Charset::Password, tr("8 to 30 characters"), true);
        labelled(tr("Repeat the password"), "##sn-pw2", m_password2, sizeof m_password2, launcher::Charset::Password, "", true);
        const bool mismatch = m_password2[0] && std::strcmp(m_password, m_password2) != 0;
        if (mismatch) caption(tr("The passwords do not match."), color::danger);
        gap(10);
        const bool ready = m_tag[0] && std::strlen(m_password) >= 8 && !mismatch && m_password2[0];
        if (primary(tr("Create account"), ready)) createAccount(m_tag, m_password);
        working();
        gap(6);
        caption(tr("Your ThiefTag is shown on the leaderboards. Keep your password safe: ShadowNet cannot send you a new one yet."));
    }

    // ------------------------------------------------------------------ signed in
    void accountHeader() {
        text(m_account.value("thieftag", "").c_str(), fonts().heading);
        const float bw = std::max(px(130), measure(fonts().body, tr("Sign out")).x + px(40));
        ImGui::SameLine(ImGui::GetContentRegionMax().x - bw);
        ImGui::BeginDisabled(busy());
        if (button(tr("Sign out"), Tone::Secondary, { bw, 0 }, Icon::Power)) signOut();
        ImGui::EndDisabled();
        gap(6);
    }
    void accountSection() {
        const float w = std::min(ImGui::GetContentRegionAvail().x, px(760));
        beginCard("sn-account", { w, 0 });
        heading(tr("Your account"));
        gap(8);
        ImGui::BeginDisabled(busy());
        if (button(tr("Change password"), Tone::Secondary, { 0, 0 }, Icon::Lock)) openDialog(Dialog::ChangePassword);
        ImGui::SameLine(0, px(10));
        if (button(tr("Sign out everywhere"), Tone::Secondary)) openDialog(Dialog::SignOutAll);
        ImGui::EndDisabled();
        working();
        endCard();
        gap(14);
        beginCard("sn-danger", { w, 0 });
        heading(tr("Delete account"));
        caption(tr("Deletes your account, your cloud saves and your leaderboard entries at once. This cannot be undone. Your local saves stay."));
        gap(8);
        ImGui::BeginDisabled(busy());
        if (button(tr("Delete account…"), Tone::Danger, { 0, 0 }, Icon::Trash)) openDialog(Dialog::DeleteAccount);
        ImGui::EndDisabled();
        endCard();
    }

    // ------------------------------------------------------------------ Cross-Saves
    void savesSection() {
        if (m_gameRunning) {
            banner("sn-saves-running", tr("Close the game to move saves between this device and the cloud."), BannerTone::Info, false);
            gap(6);
        }
        ImGui::BeginDisabled(busy() || m_savesLoading);
        if (button(tr("Refresh"), Tone::Quiet, { 0, 0 }, Icon::Refresh)) loadSaves();
        ImGui::EndDisabled();
        if (m_savesLoading) working();
        gap(6);
        const float w = std::min(ImGui::GetContentRegionAvail().x, px(1000));
        for (const auto& g : gameRows()) {
            ImGui::PushID(g.key);
            beginCard("sn-game", { w, 0 }, 18);
            text(game(g.id).title, fonts().heading);
            const auto cloud = m_cloud.find(g.key);
            const bool hasCloud = cloud != m_cloud.end();
            const auto& local = m_local[g.key];
            if (hasCloud) {
                text(cloud->second.value("summary", "").empty() ? tr("Cloud save") : cloud->second.value("summary", "").c_str(), fonts().body);
                caption(cloudLine(cloud->second).c_str(), color::text2);
            } else {
                text(m_savesLoading ? tr("Loading…") : m_savesLoaded ? tr("No cloud save") : tr("Cloud save not checked yet"), fonts().body, color::text2);
            }
            const bool localSupported = shadownet::saves::supported(g.key);
            caption(!localSupported ? tr("Local saves of this game cannot be moved yet.")
                    : local.empty() ? tr("No local saves on this device")
                                    : trf("Local saves on this device: %d", static_cast<int>(local.size())).c_str());
            gap(4);
            ImGui::BeginDisabled(busy() || m_gameRunning || !m_savesLoaded);
            ImGui::BeginDisabled(!localSupported || local.empty());
            if (button(tr("Upload a save…"), Tone::Secondary)) {
                m_saveGame = g.key;
                m_uploadSlot = local.empty() ? -1 : 0;
                openDialog(Dialog::Upload);
            }
            ImGui::EndDisabled();
            ImGui::SameLine(0, px(10));
            ImGui::BeginDisabled(!hasCloud || !localSupported);
            if (button(tr("Download"), Tone::Secondary)) {
                m_saveGame = g.key;
                openDialog(Dialog::Download);
            }
            ImGui::EndDisabled();
            ImGui::SameLine(0, px(10));
            ImGui::BeginDisabled(!hasCloud);
            if (button(tr("Delete cloud save"), Tone::Quiet, { 0, 0 }, Icon::Trash)) {
                m_saveGame = g.key;
                openDialog(Dialog::DeleteSave);
            }
            ImGui::EndDisabled();
            ImGui::EndDisabled();
            endCard();
            gap(10);
            ImGui::PopID();
        }
    }
    // ------------------------------------------------------------------ leaderboards: a board for each stage of
    // Bentley's Hackpack
    void showBoard() {
        m_boardOffset = 0;
        clearMessages();
        loadBoard();
    }
    void boardsSection() {
        const float w = std::min(ImGui::GetContentRegionAvail().x, px(1040));
        heading("Bentley's Hackpack");
        gap(4);
        if (segmented("sn-board-arcade", &m_boardArcade, kArcadeNames, std::min(w, px(640)))) showBoard();
        gap(10);
        const char* views[] = { tr("Global"), tr("Friends"), tr("Around me") };
        if (segmented("sn-board-view", &m_boardView, views, std::min(w - px(232), px(408)))) showBoard();
        ImGui::SameLine(0, px(12));
        pushComboStyle();
        ImGui::SetNextItemWidth(px(220));
        const auto stage = [](int i) { return trf("Stage %d", i + 1); };
        if (beginCombo("##sn-board", stage(m_boardStage).c_str())) {
            for (int i = 0; i < shadownet::kStages; ++i)
                if (ImGui::Selectable(stage(i).c_str(), i == m_boardStage)) m_boardStage = i, showBoard();
            ImGui::EndCombo();
        }
        popComboStyle();
        gap(10);
        if (m_myBest.is_object() && m_myBest.contains("value")) {
            caption(trf("Your best: %s (rank %d)", std::to_string(m_myBest.value("value", int64_t(0))).c_str(), m_myBest.value("rank", 0)).c_str(), color::cta);
            gap(4);
        }
        const json entries = m_board.value("entries", json::array());
        if (entries.empty()) {
            if (m_boardTask.running() || m_boardLoaded)   // (without an answer: only the error above)
                caption(m_boardTask.running() ? tr("Loading…") : m_boardView == int(shadownet::View::Global) ? tr("No entries yet. Be the first!")
                                                                                                            : tr("You have no score on this board yet."));
            return;
        }
        ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, { px(10), px(7) });
        if (ImGui::BeginTable("sn-board-table", 6, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingStretchProp, { w, 0 })) {
            ImGui::TableSetupColumn(tr("Rank"), ImGuiTableColumnFlags_WidthFixed, px(64));
            ImGui::TableSetupColumn(tr("Player"), ImGuiTableColumnFlags_WidthStretch, 3.0f);
            ImGui::TableSetupColumn(tr("Score"), ImGuiTableColumnFlags_WidthStretch, 1.6f);
            ImGui::TableSetupColumn(tr("Version"), ImGuiTableColumnFlags_WidthStretch, 1.2f);
            ImGui::TableSetupColumn(tr("Platform"), ImGuiTableColumnFlags_WidthStretch, 1.4f);
            ImGui::TableSetupColumn(tr("Date"), ImGuiTableColumnFlags_WidthStretch, 1.8f);
            {
                FontScope f(fonts().label);
                ColorScope c(color::muted);
                ImGui::TableHeadersRow();
            }
            for (const auto& e : entries) {
                ImGui::TableNextRow(0, px(34));
                ImGui::TableNextColumn();
                const int rank = e.value("rank", 0);
                text(("#" + std::to_string(rank)).c_str(), fonts().tab, rank == 1 ? color::cta : color::text);
                ImGui::TableNextColumn();
                const bool me = e.value("account_id", int64_t(-1)) == m_account.value("id", int64_t(0));
                text(e.value("thieftag", "").c_str(), me ? fonts().tab : fonts().body, me ? color::accent : color::text);
                ImGui::TableNextColumn();
                text(std::to_string(e.value("value", int64_t(0))).c_str(), fonts().body);
                ImGui::TableNextColumn();
                text(e.value("safehouse_version", "").c_str(), fonts().body, color::text2);
                ImGui::TableNextColumn();
                text(platformName(e.value("platform", "")).c_str(), fonts().body, color::text2);
                ImGui::TableNextColumn();
                text(shadownet::formatTime(e.value("created_at", int64_t(0))).c_str(), fonts().body, color::text2);
            }
            ImGui::EndTable();
        }
        ImGui::PopStyleVar();
        const int total = m_board.value("total", 0);
        if (total > 50 && m_boardView != int(shadownet::View::Around)) {
            gap(6);
            ImGui::BeginDisabled(m_boardOffset == 0);
            if (button(tr("Previous"), Tone::Secondary, { 0, 0 }, Icon::ChevronLeft)) m_boardOffset = std::max(0, m_boardOffset - 50), loadBoard();
            ImGui::EndDisabled();
            ImGui::SameLine(0, px(10));
            ImGui::BeginDisabled(m_boardOffset + 50 >= total);
            if (button(tr("Next"), Tone::Secondary, { 0, 0 }, Icon::ChevronRight)) m_boardOffset += 50, loadBoard();
            ImGui::EndDisabled();
            ImGui::SameLine(0, px(16));
            caption(trf("%d – %d of %d", m_boardOffset + 1, std::min(total, m_boardOffset + 50), total).c_str());
        }
    }

    // ------------------------------------------------------------------ dialogs
    void openDialog(Dialog d) {
        m_dialog = d;
        m_dialogPassword[0] = m_dialogPassword2[0] = m_dialogPassword3[0] = 0;
        clearMessages();
    }
    void dialogs() {
        if (m_dialog != Dialog::None && !ImGui::IsPopupOpen("Dialog##sn")) ImGui::OpenPopup("Dialog##sn");
        ImGui::SetNextWindowSize({ std::min(px(m_dialog == Dialog::Upload ? 720 : 560), ImGui::GetMainViewport()->Size.x - px(40)), 0 });
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { px(24), px(22) });
        if (ImGui::BeginPopupModal("Dialog##sn", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove)) {
            if (m_dialog == Dialog::None) ImGui::CloseCurrentPopup();
            else {
                bool close = false;
                if (!m_error.empty()) {
                    textWrapped(m_error.c_str(), fonts().body, color::danger);
                    gap(4);
                }
                switch (m_dialog) {
                case Dialog::ChangePassword: close = changePasswordDialog(); break;
                case Dialog::DeleteAccount: close = deleteAccountDialog(); break;
                case Dialog::Upload: close = uploadDialog(); break;
                case Dialog::Download: close = downloadDialog(); break;
                case Dialog::DeleteSave: close = deleteSaveDialog(); break;
                case Dialog::SignOutAll: close = signOutAllDialog(); break;
                case Dialog::None: break;
                }
                // (also while the server is asked: its answer is then shown on the page)
                if (close || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
                    m_dialog = Dialog::None;
                    ImGui::CloseCurrentPopup();
                }
            }
            ImGui::EndPopup();
        }
        ImGui::PopStyleVar();
    }
    // Cancel + an action button side by side; returns 1 action, -1 cancel, 0 nothing
    int dialogButtons(const char* action, Tone tone, bool enabled) {
        gap(10);
        const float bw = std::floor((ImGui::GetContentRegionAvail().x - px(12)) * 0.5f);
        int result = 0;
        if (button(tr("Cancel"), Tone::Secondary, { bw, 0 }) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)) result = -1;
        if (ImGui::IsWindowAppearing() && !m_fixture) setFocus(GImGui->LastItemData.ID, ImGui::GetCurrentWindow(), !input::tracker().lastWasMouse());
        ImGui::SameLine(0, px(12));
        ImGui::BeginDisabled(!enabled || busy());
        if (button(action, tone, { bw, 0 })) result = 1;
        ImGui::EndDisabled();
        if (busy()) {
            gap(6);
            const ImVec2 p = ImGui::GetCursorScreenPos();
            spinner(ImGui::GetWindowDrawList(), { p.x + px(10), p.y + px(10) }, px(8));
            ImGui::SetCursorScreenPos({ p.x + px(28), p.y });
            caption(tr("Working…"));
        }
        return result;
    }
    bool changePasswordDialog() {
        heading(tr("Change password"));
        caption(tr("Your other devices are signed out afterwards."));
        labelled(tr("Current password"), "##sn-cur", m_dialogPassword, sizeof m_dialogPassword, launcher::Charset::Password, "", true);
        labelled(tr("New password"), "##sn-new", m_dialogPassword2, sizeof m_dialogPassword2, launcher::Charset::Password, tr("8 to 30 characters"), true);
        labelled(tr("Repeat the password"), "##sn-new2", m_dialogPassword3, sizeof m_dialogPassword3, launcher::Charset::Password, "", true);
        const bool mismatch = m_dialogPassword3[0] && std::strcmp(m_dialogPassword2, m_dialogPassword3) != 0;
        if (mismatch) caption(tr("The passwords do not match."), color::danger);
        const int b = dialogButtons(tr("Change password"), Tone::Primary,
                                    m_dialogPassword[0] && std::strlen(m_dialogPassword2) >= 8 && m_dialogPassword3[0] && !mismatch);
        if (b == 1) {
            const std::string cur = m_dialogPassword, next = m_dialogPassword2;
            run(Op::ChangePassword, [this, cur, next] { return m_client.changePassword(cur, next); });
        }
        return b < 0;
    }
    bool deleteAccountDialog() {
        heading(tr("Delete your ShadowNet account?"));
        textWrapped(trf("%s, your cloud saves and your leaderboard entries are deleted at once and for good. Your local saves stay on this device.",
                        m_account.value("thieftag", "").c_str()).c_str(), fonts().body, color::text2);
        labelled(tr("Password"), "##sn-del-pw", m_dialogPassword, sizeof m_dialogPassword, launcher::Charset::Password, "", true);
        const int b = dialogButtons(tr("Delete account"), Tone::Danger, m_dialogPassword[0] != 0);
        if (b == 1) {
            const std::string pw = m_dialogPassword;
            run(Op::DeleteAccount, [this, pw] { return m_client.deleteAccount(pw); });
        }
        return b < 0;
    }
    bool signOutAllDialog() {
        heading(tr("Sign out everywhere?"));
        textWrapped(tr("Every device and game signed in to your account is signed out, this one too."), fonts().body, color::text2);
        labelled(tr("Password"), "##sn-all-pw", m_dialogPassword, sizeof m_dialogPassword, launcher::Charset::Password, "", true);
        const int b = dialogButtons(tr("Sign out everywhere"), Tone::Danger, m_dialogPassword[0] != 0);
        if (b == 1) {
            const std::string pw = m_dialogPassword;
            run(Op::SignOutAll, [this, pw] { return m_client.signOutEverywhere(pw); });
        }
        return b < 0;
    }
    void cloudBox(const json& meta) {
        beginCard("sn-cloud-box", { 0, 0 }, 14);
        text(meta.value("summary", "").c_str(), fonts().tab);
        caption(cloudLine(meta).c_str(), color::text2);
        endCard();
    }
    bool uploadDialog() {
        const auto& local = m_local[m_saveGame];
        const GameId id = *gameFromKey(m_saveGame);
        heading(trf("Upload a %s save", game(id).shortName).c_str());
        caption(tr("Choose the save to upload. Each game has one cloud save."));
        gap(4);
        for (size_t i = 0; i < local.size(); ++i) {
            const auto& s = local[i];
            const std::string label = localName(m_saveGame, s) + (s.summary.empty() ? std::string() : "  ·  " + s.summary) + "  ·  " +
                                      shadownet::formatTime(s.modified);
            if (ImGui::RadioButton(label.c_str(), m_uploadSlot == static_cast<int>(i))) m_uploadSlot = static_cast<int>(i);
        }
        const auto cloud = m_cloud.find(m_saveGame);
        if (cloud != m_cloud.end()) {
            gap(8);
            textWrapped(tr("This replaces your cloud save:"), fonts().body, color::warning);
            cloudBox(cloud->second);
        }
        const int b = dialogButtons(cloud != m_cloud.end() ? tr("Replace cloud save") : tr("Upload"), cloud != m_cloud.end() ? Tone::Danger : Tone::Primary,
                                    m_uploadSlot >= 0);
        if (b == 1) upload();
        return b < 0;
    }
    bool downloadDialog() {
        const GameId id = *gameFromKey(m_saveGame);
        heading(trf("Download the %s cloud save", game(id).shortName).c_str());
        const auto cloud = m_cloud.find(m_saveGame);
        if (cloud != m_cloud.end()) cloudBox(cloud->second);
        gap(6);
        const int slot = m_fixture ? (m_saveGame == "hackpack" ? 1 : -1) : shadownet::saves::freeSlot(m_saveGame, m_folders.user(id));
        if (slot >= 0) {
            textWrapped(trf("It goes into %s, a free slot: none of your saves is replaced.", slotName(m_saveGame, slot).c_str()).c_str(), fonts().body, color::text2);
        } else {
            textWrapped(trf("All 30 save slots are in use: this overwrites %s (a backup copy is kept). Delete another save in the game first to keep it.",
                            slotName(m_saveGame, 0).c_str()).c_str(), fonts().body, color::warning);
        }
        const int b = dialogButtons(tr("Download"), slot >= 0 ? Tone::Primary : Tone::Danger, cloud != m_cloud.end());
        if (b == 1) download();
        return b < 0;
    }
    bool deleteSaveDialog() {
        const GameId id = *gameFromKey(m_saveGame);
        heading(trf("Delete the %s cloud save?", game(id).shortName).c_str());
        const auto cloud = m_cloud.find(m_saveGame);
        if (cloud != m_cloud.end()) cloudBox(cloud->second);
        textWrapped(tr("Only the cloud copy is deleted; the saves on your devices stay."), fonts().body, color::text2);
        const int b = dialogButtons(tr("Delete cloud save"), Tone::Danger, true);
        if (b == 1) deleteSave();
        return b < 0;
    }
    // signed out: the trophies on this device, under the forms
    void localTrophies() {
        gap(18);
        heading(tr("Trophies on this device"));
        gap(6);
        m_trophies.draw(false);
    }

    bool m_gameRunning = false;
    std::string m_fixtureScreen;
    bool m_trophiesBelow = false;   // (the trophies-local fixture: only the trophies under the title)
    Form m_form = Form::SignIn;
    int m_section = Account;
    char m_login[31] = {}, m_password[31] = {}, m_password2[31] = {}, m_tag[17] = {};
    Dialog m_dialog = Dialog::None;
    char m_dialogPassword[31] = {}, m_dialogPassword2[31] = {}, m_dialogPassword3[31] = {};
    TrophiesView m_trophies;
};

} // namespace cane::ui
