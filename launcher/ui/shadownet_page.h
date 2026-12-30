#pragma once
// The ShadowNet page (the rail's "ShadowNet"; server/shadownet/API.md, shadownet/): the account (create with a
// ThiefTag, email, password and country; the emailed code; sign in / out; forgotten and changed passwords; delete),
// each game's Cross-Save (view, upload a local slot with the overwrite warning, download into a free slot, delete),
// the leaderboards (speedrun categories and Bentley's Hackpack's stage boards, with version and platform filters), the
// trophies of Bentley's Hackpack and Sly 4 (trophies_view.h: the local files, synced with the account when signed in),
// and, for admin accounts only, a small admin view (accounts: ban / unban / change email; entries: delete).
//
// Every request runs on a worker (shadownet/tasks.h); the page polls. The session lives in
// <config>/shadownet/session.json (shadownet.h SessionStore), which the games read through SAFEHOUSE_SHADOWNET_DIR.
#include <algorithm>
#include <array>
#include <cstring>
#include <span>
#include <string>
#include <vector>

#include "shadownet/saves.h"
#include "shadownet/shadownet.h"
#include "shadownet/speedrun.h"
#include "shadownet/tasks.h"
#include "../shadownet_countries.h"
#include "trophies_view.h"
#include "games.h"
#include "widgets.h"

namespace cane::ui {

// The API's error codes in the player's language (else the server's English message).
inline std::string shadownetError(const shadownet::Error& e) {
    const std::string& c = e.code;
    if (c == "network") return tr("Cannot reach ShadowNet. Check your internet connection and try again.");
    if (c == "unavailable") return shadownet::availability() == shadownet::Availability::NoTransport
                                       ? tr("ShadowNet is not available on this platform yet.")
                                       : tr("ShadowNet is only available in official SafeHouse builds.");
    if (c == "signed_out") return tr("Your ShadowNet session ended. Sign in again.");
    if (c == "invalid_credentials") return tr("Wrong ThiefTag, email or password.");
    if (c == "banned") {
        const std::string reason = e.data.value("reason", "");
        return reason.empty() ? tr("This account is banned.") : trf("This account is banned: %s", reason.c_str());
    }
    if (c == "rate_limited") return tr("Too many attempts. Wait a little and try again.");
    if (c == "invalid_thieftag") return tr("A ThiefTag has 3 to 16 letters, digits, dots, dashes or underscores and starts with a letter or digit.");
    if (c == "thieftag_reserved") return tr("That ThiefTag is reserved. Choose another one.");
    if (c == "thieftag_taken") return tr("That ThiefTag is taken. Choose another one.");
    if (c == "invalid_email") return tr("That email address does not look right.");
    if (c == "email_taken") return tr("An account with that email address exists already. Sign in instead.");
    if (c == "weak_password") return tr("Choose a password of at least 8 characters that is not your ThiefTag or email.");
    if (c == "invalid_country") return tr("Choose your country.");
    if (c == "code_invalid") {
        const int left = e.data.value("attempts_left", -1);
        return left >= 0 ? trf("That code is not right. %d tries left.", left) : tr("That code is not right or has expired. Ask for a new one.");
    }
    if (c == "already_verified") return tr("Your email address is verified already.");
    if (c == "email_unverified") return tr("Verify your email address first.");
    if (c == "wrong_password") return tr("Your current password is not right.");
    if (c == "no_save") return tr("There is no cloud save for this game.");
    if (c == "save_too_large") return tr("This save is too large for ShadowNet.");
    if (c == "save_conflict") return tr("The cloud save changed in the meantime. Check it and try again.");
    if (c == "checksum_mismatch") return tr("The download was damaged. Try again.");
    if (c == "cheat_flags") return tr("Leaderboards do not take runs with Debug mode or mods.");
    if (c == "implausible") return tr("ShadowNet refused this entry as implausible.");
    if (c == "storage") return tr("Cannot store the ShadowNet session on this device.");
    if (c == "forbidden") return tr("Only admins can do that.");
    if (!e.message.empty()) return e.message;
    return trf("ShadowNet answered %d", e.status);
}

class ShadowNetPage {
public:
    using json = shadownet::json;
    using R = shadownet::Result<json>;

    explicit ShadowNetPage(LauncherBackend& backend)
        : m_backend(backend), m_client("launcher", backend.locations.config / "shadownet"), m_trophies(backend, m_client) {}

    // The folder the games read the session from (main.cpp exports it as SAFEHOUSE_SHADOWNET_DIR).
    fs::path sessionDir() const { return m_client.store().dir(); }

    // The page was opened: the account checked with the server once in a while.
    void open() {
        if (m_fixture) return;
        loadLocal();
        if (m_signedIn && shadownet::availability() == shadownet::Availability::Available &&
            (m_lastCheck == 0 || ImGui::GetTime() - m_lastCheck > 60)) {
            m_lastCheck = ImGui::GetTime();
            run(Op::CheckAccount, [this] { return m_client.refreshAccount(); });
        }
        if (m_section == Saves) loadSaves();
        if (m_section == Boards) loadBoards();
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

    // --screenshot fixtures: shadownet[:signin|register|forgot|verify|account|saves|boards|trophies|trophies-local|country|delete|upload|download|admin|unofficial]
    void fixture(const std::string& screen) {
        m_fixture = true;
        m_fixtureScreen = screen;
        m_fixtureUnavailable = screen == "unofficial";
        m_signedIn = !(screen.empty() || screen == "signin" || screen == "register" || screen == "forgot" || screen == "country" ||
                       screen == "unofficial" || screen == "trophies-local");
        m_account = {{"id", 7}, {"thieftag", "FridiNaTor"}, {"email", "fridi@example.com"}, {"email_verified", screen != "verify"},
                     {"country", "FO"}, {"country_name", "Faroe Islands"}, {"role", screen == "admin" ? "admin" : "user"},
                     {"created_at", 1796087984}};
        if (screen == "register" || screen == "country") {
            m_form = Form::Register;
            std::snprintf(m_tag, sizeof m_tag, "%s", "FridiNaTor");
            std::snprintf(m_email, sizeof m_email, "%s", "fridi@example.com");
            std::snprintf(m_password, sizeof m_password, "%s", "correct horse");
            std::snprintf(m_password2, sizeof m_password2, "%s", "correct horse");
            m_country = "FO";
            if (screen == "country") {
                m_countryPicker = CountryTarget::Register;
                std::snprintf(m_countrySearch, sizeof m_countrySearch, "%s", "fa");
            }
        }
        if (screen == "forgot") {
            m_form = Form::Reset;
            std::snprintf(m_email, sizeof m_email, "%s", "fridi@example.com");
            m_notice = tr("If an account has that address, a code is on its way. Enter it below with your new password.");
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
            m_boardGame = 3;  // Hackpack (index into kGames); its boards are the per-stage score boards
            m_boardsList = json::array({{{"id", "hackpack.SparkRunner.SparkRunnerA"}, {"title", "SparkRunnerA"}, {"kind", "score"}}});
            m_boardIndex = 0;
            json entries = json::array();
            const char* tags[] = {"Carmelita", "FridiNaTor", "Murray_", "Bentley.Hacks", "Penelope", "DimitriLousteau"};
            const char* countries[] = {"US", "FO", "AU", "CA", "GB", "FR"};
            const char* plats[] = {"windows", "steamdeck", "linux", "quest", "android", "macos"};
            for (int i = 0; i < 6; ++i)
                entries.push_back({{"rank", i + 1}, {"entry_id", 100 + i}, {"thieftag", tags[i]}, {"country", countries[i]}, {"value", 98000 - i * 7350},
                                   {"safehouse_version", i < 3 ? "0.3.153" : "0.3.150"}, {"platform", plats[i]}, {"created_at", t - i * 50000}});
            m_board = {{"board", {{"id", "hackpack.SparkRunner.SparkRunnerA"}, {"kind", "score"}, {"title", "SparkRunnerA"}}},
                       {"total", 6}, {"offset", 0}, {"entries", entries}};
            m_myBest = {{"rank", 2}, {"value", 90650}};
        }
        if (screen == "admin") {
            m_section = Admin;
            std::snprintf(m_adminQuery, sizeof m_adminQuery, "%s", "sly");
            m_adminAccounts = json::array({{{"id", 12}, {"thieftag", "SlyFan"}, {"email", "slyfan@example.com"}, {"country", "SE"}, {"banned", false}},
                                           {{"id", 15}, {"thieftag", "SlyCheater"}, {"email", "cheat@example.com"}, {"country", "DE"},
                                            {"banned", true}, {"ban_reason", "Impossible times"}}});
        }
        if (screen == "trophies" || screen == "trophies-local") {
            m_section = Trophies;
            m_trophies.fixture(m_signedIn);
            m_trophiesBelow = screen == "trophies-local";
        }
        if (screen == "delete") m_dialog = Dialog::DeleteAccount;
        if (screen == "password") m_dialog = Dialog::ChangePassword;
    }

    void draw(bool gameRunning) {
        poll();
        m_gameRunning = gameRunning;
        titleBar("ShadowNet", false, tr("Your SafeHouse account: Cross-Saves between your devices and the leaderboards of Bentley's Hackpack."));
        if (unavailable()) {
            banner("sn-unavailable", shadownetError({0, "unavailable", {}, {}}), BannerTone::Info, false);
            gap(8);
            caption(tr("The games and the launcher work as before; ShadowNet only adds online features."));
            localTrophies();
            return;
        }
        messages();
        if (!m_signedIn) {
            if (!m_trophiesBelow) signedOutForms();
            localTrophies();
            return;
        }
        accountHeader();
        if (!verified()) {
            verifyCard();
            return;
        }
        gap(10);
        std::vector<const char*> labels = { tr("Account"), tr("Cross-Saves"), tr("Leaderboards"), tr("Trophies") };
        if (admin()) labels.push_back(tr("Admin"));
        int section = m_section;
        if (segmented("sn-sections", &section, labels, std::min(ImGui::GetContentRegionAvail().x, px(admin() ? 760 : 640)))) {
            m_section = section;
            clearMessages();
            if (m_section == Saves) loadSaves();
            if (m_section == Boards) loadBoards();
            if (m_section == Trophies) m_trophies.load(true);
        }
        gap(14);
        switch (m_section) {
        case Account: accountSection(); break;
        case Saves: savesSection(); break;
        case Boards: boardsSection(); break;
        case Trophies: m_trophies.draw(true); break;
        case Admin: adminSection(); break;
        }
    }

    void drawDialogs() {
        countryPicker();
        dialogs();
    }

private:
    enum class Form { SignIn, Register, Forgot, Reset };
    enum Section { Account, Saves, Boards, Trophies, Admin };
    enum class Op {
        None, CheckAccount, SignIn, Register, Verify, Resend, Forgot, Reset, SignOut, SignOutAll, ChangePassword, ChangeCountry,
        DeleteAccount, Upload, Download, DeleteSave, AdminSearch, AdminBan, AdminUnban, AdminEmail, AdminDeleteEntry
    };
    enum class Dialog { None, ChangePassword, DeleteAccount, Upload, Download, DeleteSave, AdminBan, AdminEmail, AdminDeleteEntry, SignOutAll };
    enum class CountryTarget { None, Register, Change };
    struct GameRow {
        const char* key;
        GameId id;
    };
    static constexpr GameRow kGames[] = { { "sly1", GameId::Sly1 }, { "sly2", GameId::Sly2 }, { "sly3", GameId::Sly3 },
                                          { "hackpack", GameId::Hackpack }, { "sly4", GameId::Sly4 } };
    // (Sly 4, the last, only with SAFEHOUSE_SLY4=1: platform/games.h sly4Open)
    static std::span<const GameRow> gameRows() { return std::span<const GameRow>(kGames).first(sly4Open() ? 5 : 4); }

    // ------------------------------------------------------------------ state
    bool unavailable() const { return m_fixture ? m_fixtureUnavailable : shadownet::availability() != shadownet::Availability::Available; }
    bool verified() const { return m_account.value("email_verified", false); }
    bool admin() const { return m_account.value("role", "") == "admin"; }
    void loadLocal() {
        m_signedIn = m_client.signedIn();
        m_account = m_client.account();
        if (!m_account.is_object()) m_account = json::object();
    }
    void clearMessages() {
        m_error.clear();
        m_notice.clear();
    }
    bool busy() const { return m_op != Op::None; }
    template <class F>
    void run(Op op, F&& fn) {
        if (m_fixture) return;
        m_op = op;
        m_error.clear();
        m_task.start(std::forward<F>(fn));
    }
    void poll() {
        if (m_task.ready()) {
            const Op op = m_op;
            m_op = Op::None;
            finish(op, m_task.take());
        }
        if (m_savesTask.ready()) {
            auto r = m_savesTask.take();
            m_savesLoading = false;
            m_cloud.clear();
            if (r.ok())
                for (const auto& s : r.value.value("saves", json::array())) m_cloud[s.value("game", "")] = s;
            else
                failed(r.error);
            m_savesLoaded = r.ok();
        }
        if (m_boardsTask.ready()) {
            auto r = m_boardsTask.take();
            m_boardsList = r.ok() ? r.value.value("boards", json::array()) : json::array();
            if (!shadownet::speedrun::offered() && m_boardsList.is_array())
                m_boardsList.erase(std::remove_if(m_boardsList.begin(), m_boardsList.end(),
                                                  [](const json& b) { return b.value("kind", "") == "speedrun"; }), m_boardsList.end());
            if (!r.ok()) failed(r.error);
            m_boardIndex = std::clamp(m_boardIndex, 0, std::max(0, static_cast<int>(m_boardsList.size()) - 1));
            loadBoard();
        }
        if (m_boardTask.ready()) {
            auto r = m_boardTask.take();
            m_board = r.ok() ? r.value : json::object();
            if (!r.ok()) failed(r.error);
        }
        if (m_bestTask.ready()) {
            auto r = m_bestTask.take();
            m_myBest = r.ok() && r.value.contains("best") && r.value["best"].is_object() ? r.value["best"] : json();
        }
    }
    // An error that ended the session: back to the sign-in form.
    void failed(const shadownet::Error& e) {
        m_error = shadownetError(e);
        if (e.code == "signed_out" || e.code == "banned") {
            m_signedIn = false;
            m_account = json::object();
            m_form = Form::SignIn;
        }
    }
    void finish(Op op, R r) {
        if (!r.ok()) {
            if (op == Op::Upload && r.error.code == "save_conflict") {
                // the cloud save changed: show the new one and ask again
                if (r.error.data.contains("current")) m_cloud[m_saveGame] = r.error.data["current"];
                m_error = shadownetError(r.error);
                m_dialog = Dialog::Upload;
                return;
            }
            if (op == Op::CheckAccount && r.error.code == "network") return;   // (offline: keep the stored account)
            failed(r.error);
            return;
        }
        switch (op) {
        case Op::SignIn:
        case Op::Register:
            m_signedIn = true;
            m_account = r.value.value("account", json::object());
            m_trophies.load(true);   // (the trophies of every game synced with the account at once)
            m_password[0] = m_password2[0] = 0;
            m_section = Account;
            m_notice = op == Op::Register ? trf("Welcome, %s! We emailed you a 6-digit code to verify your address.", m_account.value("thieftag", "").c_str())
                                          : trf("Signed in as %s.", m_account.value("thieftag", "").c_str());
            break;
        case Op::CheckAccount:
        case Op::Verify:
        case Op::ChangeCountry:
            if (r.value.contains("account")) m_account = r.value["account"];
            m_signedIn = true;
            if (op == Op::Verify) m_notice = tr("Your email address is verified. Cross-Saves and leaderboards are ready.");
            if (op == Op::ChangeCountry) m_notice = tr("Your country was changed.");
            m_code[0] = 0;
            break;
        case Op::Resend: m_notice = tr("A new code is on its way."); break;
        case Op::Forgot:
            m_form = Form::Reset;
            m_notice = tr("If an account has that address, a code is on its way. Enter it below with your new password.");
            break;
        case Op::Reset:
            m_form = Form::SignIn;
            m_password[0] = m_password2[0] = m_code[0] = 0;
            m_notice = tr("Your password was changed. Sign in with the new one.");
            break;
        case Op::SignOut:
        case Op::SignOutAll:
            m_signedIn = false;
            m_account = json::object();
            m_cloud.clear();
            m_form = Form::SignIn;
            m_notice = tr("Signed out.");
            break;
        case Op::ChangePassword:
            m_dialog = Dialog::None;
            m_notice = tr("Your password was changed. Your other devices are signed out.");
            break;
        case Op::DeleteAccount:
            m_dialog = Dialog::None;
            m_signedIn = false;
            m_account = json::object();
            m_cloud.clear();
            m_form = Form::SignIn;
            m_notice = tr("Your ShadowNet account and everything stored for it were deleted.");
            break;
        case Op::Upload:
            m_dialog = Dialog::None;
            if (r.value.contains("save")) m_cloud[m_saveGame] = r.value["save"];
            m_notice = tr("Uploaded to the cloud.");
            break;
        case Op::Download:
            m_dialog = Dialog::None;
            m_notice = r.value.value("message", std::string(tr("Downloaded.")));
            m_local[m_saveGame] = shadownet::saves::list(m_saveGame, m_backend.userDir(*gameFromKey(m_saveGame)));
            break;
        case Op::DeleteSave:
            m_dialog = Dialog::None;
            m_cloud.erase(m_saveGame);
            m_notice = tr("The cloud save was deleted.");
            break;
        case Op::AdminSearch: m_adminAccounts = r.value.value("accounts", json::array()); break;
        case Op::AdminBan:
        case Op::AdminUnban:
        case Op::AdminEmail:
            m_dialog = Dialog::None;
            m_notice = tr("Done.");
            adminSearch();
            break;
        case Op::AdminDeleteEntry:
            m_dialog = Dialog::None;
            m_notice = tr("The entry was deleted.");
            loadBoard();
            break;
        case Op::None: break;
        }
    }

    // ------------------------------------------------------------------ pieces
    void messages() {
        if (!m_error.empty() && banner("sn-error", m_error, BannerTone::Error)) m_error.clear();
        if (!m_notice.empty() && banner("sn-notice", m_notice, BannerTone::Success)) m_notice.clear();
        if (!m_error.empty() || !m_notice.empty()) gap(6);
    }
    static int countryIndex(const std::string& code) {
        for (size_t i = 0; i < std::size(shadownet_ui::kCountries); ++i)
            if (code == shadownet_ui::kCountries[i].code) return static_cast<int>(i);
        return -1;
    }
    static const char* countryName(const std::string& code) {
        const int i = countryIndex(code);
        return i >= 0 ? shadownet_ui::kCountries[i].name : code.c_str();
    }
    // A flag from the atlas (launcher/assets/flags.png), h pixels high (4:3); the code when there is none.
    static float drawFlag(ImDrawList* dl, const std::string& code, ImVec2 at, float h) {
        const float w = std::round(h * 4.0f / 3.0f);
        const int i = countryIndex(code);
        const auto& img = images().flags;
        if (i < 0 || !img.texture) {
            dl->AddText(fonts().label, fonts().label->FontSize, at, ink(color::text2), code.c_str());
            return w;
        }
        using namespace shadownet_ui;
        const float cw = 1.0f / kFlagColumns, ch = 1.0f / kFlagRows;
        const ImVec2 uv0{ (i % kFlagColumns) * cw, (i / kFlagColumns) * ch };
        dl->AddImageRounded(img.texture, at, { at.x + w, at.y + h }, uv0, { uv0.x + cw, uv0.y + ch }, IM_COL32_WHITE, px(2));
        dl->AddRect(at, { at.x + w, at.y + h }, ink(color::border), px(2), 0, px(1));
        return w;
    }
    void flagText(const std::string& code, const std::string& textValue, ImFont* font, uint32_t rgb = color::text) {
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const float h = std::round(font->FontSize * 0.8f);
        const float w = drawFlag(ImGui::GetWindowDrawList(), code, { at.x, at.y + std::round((font->FontSize - h) * 0.5f) + px(1) }, h);
        ImGui::SetCursorScreenPos({ at.x + w + px(8), at.y });
        text(textValue.c_str(), font, rgb);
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
        case Form::Forgot: forgotForm(); break;
        case Form::Reset: resetForm(); break;
        }
        endCard();
        gap(10);
        caption(tr("ShadowNet is optional: every game works without an account. Your saves and runs stay on this device until you upload them."));
    }
    void signInForm() {
        heading(tr("Sign in to ShadowNet"));
        gap(4);
        bool go = labelled(tr("ThiefTag or email"), "##sn-login", m_login, sizeof m_login, launcher::Charset::Name, "FridiNaTor");
        go |= labelled(tr("Password"), "##sn-password", m_password, sizeof m_password, launcher::Charset::Password, "", true);
        gap(10);
        go |= primary(tr("Sign in"), m_login[0] && m_password[0]);
        working();
        if (go && m_login[0] && m_password[0] && !busy()) {
            const std::string login = m_login, password = m_password;
            run(Op::SignIn, [this, login, password] { return m_client.login(login, password, deviceName()); });
        }
        ImGui::SameLine(0, px(12));
        if (button(tr("Forgot password?"), Tone::Quiet)) {
            m_form = Form::Forgot;
            clearMessages();
            if (std::strchr(m_login, '@')) std::snprintf(m_email, sizeof m_email, "%s", m_login);
        }
    }
    void registerForm() {
        heading(tr("Create your ShadowNet account"));
        gap(4);
        labelled(tr("ThiefTag"), "##sn-tag", m_tag, sizeof m_tag, launcher::Charset::Name, tr("3 to 16 letters or digits"));
        labelled(tr("Email"), "##sn-email", m_email, sizeof m_email, launcher::Charset::Free, "name@example.com");
        labelled(tr("Password"), "##sn-pw1", m_password, sizeof m_password, launcher::Charset::Password, tr("At least 8 characters"), true);
        labelled(tr("Repeat the password"), "##sn-pw2", m_password2, sizeof m_password2, launcher::Charset::Password, "", true);
        field(tr("Country"));
        countryButton("##sn-country", m_country, CountryTarget::Register);
        const bool mismatch = m_password2[0] && std::strcmp(m_password, m_password2) != 0;
        if (mismatch) caption(tr("The passwords do not match."), color::danger);
        gap(10);
        const bool ready = m_tag[0] && m_email[0] && std::strlen(m_password) >= 8 && !mismatch && m_password2[0] && !m_country.empty();
        if (primary(tr("Create account"), ready)) {
            const std::string tag = m_tag, email = m_email, password = m_password, country = m_country;
            run(Op::Register, [this, tag, email, password, country] { return m_client.registerAccount(tag, email, password, country, deviceName()); });
        }
        working();
        gap(6);
        caption(tr("We email you a code to verify your address. Your ThiefTag and country are shown on the leaderboards; your email is never shown."));
    }
    void forgotForm() {
        heading(tr("Forgot your password?"));
        caption(tr("Enter your account's email address. We send you a code to choose a new password."));
        gap(4);
        const bool go = labelled(tr("Email"), "##sn-forgot", m_email, sizeof m_email, launcher::Charset::Free, "name@example.com");
        gap(10);
        if ((primary(tr("Send code"), m_email[0]) || go) && m_email[0] && !busy()) {
            const std::string email = m_email;
            run(Op::Forgot, [this, email] { return m_client.forgotPassword(email); });
        }
        working();
        ImGui::SameLine(0, px(12));
        if (button(tr("Back to sign in"), Tone::Quiet)) m_form = Form::SignIn, clearMessages();
    }
    void resetForm() {
        heading(tr("Choose a new password"));
        caption(trf("The code was sent to %s. It is valid for 30 minutes.", m_email).c_str());
        gap(4);
        labelled(tr("Code"), "##sn-reset-code", m_code, sizeof m_code, launcher::Charset::Name, "123456");
        labelled(tr("New password"), "##sn-reset-pw", m_password, sizeof m_password, launcher::Charset::Password, tr("At least 8 characters"), true);
        labelled(tr("Repeat the password"), "##sn-reset-pw2", m_password2, sizeof m_password2, launcher::Charset::Password, "", true);
        const bool mismatch = m_password2[0] && std::strcmp(m_password, m_password2) != 0;
        if (mismatch) caption(tr("The passwords do not match."), color::danger);
        gap(10);
        if (primary(tr("Change password"), m_code[0] && std::strlen(m_password) >= 8 && m_password2[0] && !mismatch)) {
            const std::string email = m_email, code = m_code, password = m_password;
            run(Op::Reset, [this, email, code, password] { return m_client.resetPassword(email, code, password); });
        }
        working();
        ImGui::SameLine(0, px(12));
        if (button(tr("Back to sign in"), Tone::Quiet)) m_form = Form::SignIn, clearMessages();
    }

    // ------------------------------------------------------------------ signed in
    void accountHeader() {
        const ImVec2 at = ImGui::GetCursorScreenPos();
        auto* dl = ImGui::GetWindowDrawList();
        const float h = px(30);
        const float fw = drawFlag(dl, m_account.value("country", ""), { at.x, at.y + px(4) }, h);
        ImGui::SetCursorScreenPos({ at.x + fw + px(14), at.y });
        ImGui::BeginGroup();
        text(m_account.value("thieftag", "").c_str(), fonts().heading);
        tighten(4);
        caption((m_account.value("email", "") + "  ·  " + countryName(m_account.value("country", ""))).c_str(), color::text2);
        ImGui::EndGroup();
        const float bw = std::max(px(130), measure(fonts().body, tr("Sign out")).x + px(40));
        ImGui::SameLine(ImGui::GetContentRegionMax().x - bw);
        ImGui::BeginDisabled(busy());
        if (button(tr("Sign out"), Tone::Secondary, { bw, 0 }, Icon::Power)) run(Op::SignOut, [this] { return m_client.logout(); });
        ImGui::EndDisabled();
        gap(6);
    }
    void verifyCard() {
        gap(6);
        beginCard("sn-verify", { formWidth(), 0 });
        heading(tr("Verify your email address"));
        caption(trf("Enter the 6-digit code we sent to %s. Cross-Saves and leaderboards need a verified address.",
                    m_account.value("email", "").c_str()).c_str());
        gap(4);
        const bool go = labelled(tr("Code"), "##sn-code", m_code, sizeof m_code, launcher::Charset::Name, "123456", false, px(200));
        gap(10);
        if ((primary(tr("Verify"), std::strlen(m_code) == 6) || (go && std::strlen(m_code) == 6)) && !busy()) {
            const std::string code = m_code;
            run(Op::Verify, [this, code] { return m_client.verifyEmail(code); });
        }
        working();
        ImGui::SameLine(0, px(12));
        ImGui::BeginDisabled(busy());
        if (button(tr("Send a new code"), Tone::Quiet)) run(Op::Resend, [this] { return m_client.resendVerification(); });
        ImGui::EndDisabled();
        endCard();
        gap(8);
        caption(tr("No mail? Look in your spam folder. Accounts that are never verified are deleted after 7 days."));
    }

    void infoRow(const char* label, const std::string& value, const std::string& flag = {}) {
        const float labelW = px(200);
        const ImVec2 start = ImGui::GetCursorPos();
        text(label, fonts().body, color::text2);
        ImGui::SetCursorPos({ start.x + labelW, start.y });
        if (!flag.empty()) flagText(flag, value, fonts().body);
        else text(value.c_str(), fonts().body);
        gap(2);
    }
    void accountSection() {
        beginCard("sn-account", { std::min(ImGui::GetContentRegionAvail().x, px(760)), 0 });
        heading(tr("Your account"));
        gap(6);
        infoRow(tr("ThiefTag"), m_account.value("thieftag", ""));
        infoRow(tr("Email"), m_account.value("email", ""));   // (verified: an unverified account sees the code card instead)
        infoRow(tr("Country"), countryName(m_account.value("country", "")), m_account.value("country", ""));
        infoRow(tr("Member since"), shadownet::formatTime(m_account.value("created_at", int64_t(0))));
        if (admin()) infoRow(tr("Role"), tr("Admin"));
        gap(10);
        ImGui::BeginDisabled(busy());
#if !defined(__ANDROID__)
        // (Android's HTTP stack cannot send PATCH: the country is changed on a desktop)
        if (button(tr("Change country"), Tone::Secondary)) openCountryPicker(CountryTarget::Change);
        ImGui::SameLine(0, px(10));
#endif
        if (button(tr("Change password"), Tone::Secondary, { 0, 0 }, Icon::Lock)) openDialog(Dialog::ChangePassword);
        ImGui::SameLine(0, px(10));
        if (button(tr("Sign out everywhere"), Tone::Secondary)) openDialog(Dialog::SignOutAll);
        ImGui::EndDisabled();
        working();
        endCard();
        gap(14);
        beginCard("sn-danger", { std::min(ImGui::GetContentRegionAvail().x, px(760)), 0 });
        heading(tr("Delete account"));
        caption(tr("Deletes your account, your cloud saves and your leaderboard entries at once. This cannot be undone. Your local saves stay."));
        gap(8);
        ImGui::BeginDisabled(busy());
        if (button(tr("Delete account…"), Tone::Danger, { 0, 0 }, Icon::Trash)) openDialog(Dialog::DeleteAccount);
        ImGui::EndDisabled();
        endCard();
    }

    // ------------------------------------------------------------------ Cross-Saves
    void loadSaves() {
        if (m_fixture || m_savesLoading) return;
        m_local.clear();
        for (const auto& g : gameRows()) m_local[g.key] = shadownet::saves::list(g.key, m_backend.userDir(g.id));
        m_savesLoading = true;
        m_savesTask.start([this] { return m_client.saves(); });
    }
    std::string cloudLine(const json& meta) const {
        return trf("Uploaded %s · SafeHouse %s · %s", shadownet::formatTime(meta.value("uploaded_at", int64_t(0))).c_str(),
                   meta.value("safehouse_version", "").c_str(), platformName(meta.value("platform", "")).c_str());
    }
    static std::string platformName(const std::string& p) {
        static const std::pair<const char*, const char*> names[] = {
            { "linux", "Linux" }, { "windows", "Windows" }, { "macos", "macOS" }, { "android", "Android" }, { "ios", "iOS" }, { "switch", "Switch" },
            { "quest", "Meta Quest" }, { "steamframe", "Steam Frame" }, { "steamdeck", "Steam Deck" }, { "other", "Other" } };
        for (const auto& [k, v] : names)
            if (p == k) return v;
        return p;
    }
    std::string localName(const std::string& game, const shadownet::saves::Slot& s) const {
        return game == "hackpack" ? trf("Save File #%d", s.index + 1) : trf("Save %d", s.index + 1);
    }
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
                text(m_savesLoaded ? tr("No cloud save") : tr("Cloud save not checked yet"), fonts().body, color::text2);
            }
            const bool localSupported = shadownet::saves::supported(g.key);
            caption(!localSupported ? tr("Local saves of this game cannot be moved yet.")
                    : local.empty() ? tr("No local saves on this device")
                                    : trf("%d local saves on this device", static_cast<int>(local.size())).c_str());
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
    void upload() {
        const auto& local = m_local[m_saveGame];
        if (m_uploadSlot < 0 || m_uploadSlot >= static_cast<int>(local.size())) return;
        const auto slot = local[static_cast<size_t>(m_uploadSlot)];
        const auto cloud = m_cloud.find(m_saveGame);
        const int seen = cloud != m_cloud.end() ? cloud->second.value("revision", 0) : 0;
        const std::string game = m_saveGame;
        const std::string summary = slot.summary.empty() ? localName(game, slot) + " · " + shadownet::formatTime(slot.modified) : slot.summary;
        run(Op::Upload, [this, game, slot, summary, seen]() -> R {
            std::string data;
            if (!shadownet::saves::readFile(slot.file, data)) return { {}, { 0, "local", "Cannot read the save", {} } };
            return m_client.uploadSave(game, data, summary, slot.progress, slot.modified, seen);
        });
    }
    void download() {
        const std::string game = m_saveGame;
        const fs::path userDir = m_backend.userDir(*gameFromKey(game));
        const json meta = m_cloud.count(game) ? m_cloud[game] : json::object();
        run(Op::Download, [this, game, userDir, meta]() -> R {
            auto d = m_client.downloadSave(game);
            if (!d.ok()) return { {}, d.error };
            int slot = shadownet::saves::freeSlot(game, userDir);
            if (slot < 0) slot = 0;   // (all 30 used: over Save 1, which the dialog said; its backup is kept)
            std::string error;
            if (!shadownet::saves::writeSlot(game, userDir, slot, d.value.data, meta.value("summary", ""), meta.value("progress", json::object()),
                                             meta.value("client_saved_at", int64_t(0)), error))
                return { {}, { 0, "local", error, {} } };
            const std::string name = game == "hackpack" ? trf("Save File #%d", slot + 1) : trf("Save %d", slot + 1);
            return { { { "message", trf("Downloaded into %s.", name.c_str()) } }, {} };
        });
    }

    // ------------------------------------------------------------------ leaderboards
    void loadBoards() {
        if (m_fixture) return;
        if (!shadownet::speedrun::offered()) m_boardGame = 3;   // (score boards: Bentley's Hackpack alone has them)
        const std::string g = kGames[static_cast<size_t>(std::clamp(m_boardGame, 0, 4))].key;
        m_boardsTask.start([this, g] { return m_client.boards(g); });
    }
    std::string boardId() const {
        if (!m_boardsList.is_array() || m_boardsList.empty()) return {};
        return m_boardsList[static_cast<size_t>(std::clamp(m_boardIndex, 0, static_cast<int>(m_boardsList.size()) - 1))].value("id", "");
    }
    static std::string boardTitle(const json& b) {
        const std::string id = b.value("id", "");
        if (id.rfind("hackpack.", 0) == 0 && std::count(id.begin(), id.end(), '.') == 2) {
            const size_t a = id.find('.') + 1, c = id.find('.', a);
            const std::string arcade = id.substr(a, c - a), stage = id.substr(c + 1);
            const char* name = arcade == "SparkRunner" ? "Spark Runner" : arcade == "SystemCracker" ? "System Cracker" : arcade == "AlterEgo" ? "Alter Ego" : arcade.c_str();
            return std::string(name) + " · " + stage;
        }
        return b.value("title", id);
    }
    void loadBoard() {
        const std::string id = boardId();
        if (m_fixture || id.empty()) {
            if (!m_fixture) m_board = json::object();
            return;
        }
        static const char* platforms[] = { "", "linux", "windows", "macos", "android", "quest", "steamdeck", "steamframe", "ios", "switch" };
        const std::string platform = platforms[std::clamp(m_platformFilter, 0, 9)];
        const std::string version = m_versionFilter == 1 ? shadownet::version() : std::string();
        const int offset = m_boardOffset;
        m_boardTask.start([this, id, offset, platform, version] { return m_client.board(id, offset, 50, platform, version); });
        m_myBest = json();
        if (verified()) m_bestTask.start([this, id] { return m_client.myBest(id); });
    }
    void boardsSection() {
        const float w = ImGui::GetContentRegionAvail().x;
        if (shadownet::speedrun::offered()) {
            const char* games[] = { "Sly 1", "Sly 2", "Sly 3", "Hackpack", "Sly 4" };
            if (segmented("sn-board-game", &m_boardGame, std::span<const char* const>(games).first(gameRows().size()), std::min(w, px(640)))) {
                m_boardIndex = 0;
                m_boardOffset = 0;
                m_boardsList = json::array();
                m_board = json::object();
                loadBoards();
            }
        } else {
            text(game(GameId::Hackpack).title, fonts().heading);
        }
        gap(10);
        // category, version, platform
        const float comboW = std::min(px(320), (w - px(24)) / 3);
        pushComboStyle();
        ImGui::SetNextItemWidth(comboW);
        const std::string current = m_boardsList.is_array() && !m_boardsList.empty() ? boardTitle(m_boardsList[static_cast<size_t>(std::clamp(m_boardIndex, 0, static_cast<int>(m_boardsList.size()) - 1))]) : std::string(tr("No boards yet"));
        if (beginCombo("##sn-board", current.c_str())) {
            for (size_t i = 0; m_boardsList.is_array() && i < m_boardsList.size(); ++i)
                if (ImGui::Selectable(boardTitle(m_boardsList[i]).c_str(), static_cast<int>(i) == m_boardIndex)) {
                    m_boardIndex = static_cast<int>(i);
                    m_boardOffset = 0;
                    loadBoard();
                }
            ImGui::EndCombo();
        }
        ImGui::SameLine(0, px(12));
        ImGui::SetNextItemWidth(comboW);
        const std::string versions[] = { tr("All versions"), trf("This version (%s)", shadownet::version().c_str()) };
        if (beginCombo("##sn-version", versions[m_versionFilter].c_str())) {
            for (int i = 0; i < 2; ++i)
                if (ImGui::Selectable(versions[i].c_str(), i == m_versionFilter)) m_versionFilter = i, m_boardOffset = 0, loadBoard();
            ImGui::EndCombo();
        }
        ImGui::SameLine(0, px(12));
        ImGui::SetNextItemWidth(comboW);
        static const char* platformLabels[] = { "", "Linux", "Windows", "macOS", "Android", "Meta Quest", "Steam Deck", "Steam Frame", "iOS", "Switch" };
        const std::string allPlatforms = tr("All platforms");
        if (beginCombo("##sn-platform", m_platformFilter == 0 ? allPlatforms.c_str() : platformLabels[m_platformFilter])) {
            for (int i = 0; i < 10; ++i)
                if (ImGui::Selectable(i == 0 ? allPlatforms.c_str() : platformLabels[i], i == m_platformFilter)) m_platformFilter = i, m_boardOffset = 0, loadBoard();
            ImGui::EndCombo();
        }
        popComboStyle();
        gap(10);
        if (m_myBest.is_object() && m_myBest.contains("value")) {
            caption(trf("Your best: %s (rank %d)", valueText(m_myBest.value("value", int64_t(0))).c_str(), m_myBest.value("rank", 0)).c_str(), color::cta);
            gap(4);
        }
        const json entries = m_board.value("entries", json::array());
        if (entries.empty()) {
            caption(m_boardTask.running() || m_boardsTask.running() ? tr("Loading…") : tr("No entries yet. Be the first!"));
            return;
        }
        const bool canDelete = admin() && !m_fixture;
        const int columns = canDelete ? 7 : 6;
        ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, { px(10), px(7) });
        if (ImGui::BeginTable("sn-board-table", columns, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingStretchProp,
                              { std::min(w, px(1040)), 0 })) {
            ImGui::TableSetupColumn(tr("Rank"), ImGuiTableColumnFlags_WidthFixed, px(64));
            ImGui::TableSetupColumn(tr("Player"), ImGuiTableColumnFlags_WidthStretch, 3.0f);
            ImGui::TableSetupColumn(isSpeedrun() ? tr("Time") : tr("Score"), ImGuiTableColumnFlags_WidthStretch, 1.6f);
            ImGui::TableSetupColumn(tr("Version"), ImGuiTableColumnFlags_WidthStretch, 1.2f);
            ImGui::TableSetupColumn(tr("Platform"), ImGuiTableColumnFlags_WidthStretch, 1.4f);
            ImGui::TableSetupColumn(tr("Date"), ImGuiTableColumnFlags_WidthStretch, 1.8f);
            if (canDelete) ImGui::TableSetupColumn("##del", ImGuiTableColumnFlags_WidthFixed, px(40));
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
                const bool me = e.value("thieftag", "") == m_account.value("thieftag", "-");
                flagText(e.value("country", ""), e.value("thieftag", ""), me ? fonts().tab : fonts().body, me ? color::accent : color::text);
                ImGui::TableNextColumn();
                text(valueText(e.value("value", int64_t(0))).c_str(), fonts().body);
                ImGui::TableNextColumn();
                text(e.value("safehouse_version", "").c_str(), fonts().body, color::text2);
                ImGui::TableNextColumn();
                text(platformName(e.value("platform", "")).c_str(), fonts().body, color::text2);
                ImGui::TableNextColumn();
                text(shadownet::formatTime(e.value("created_at", int64_t(0))).c_str(), fonts().body, color::text2);
                if (canDelete) {
                    ImGui::TableNextColumn();
                    ImGui::PushID(e.value("entry_id", 0));
                    if (iconButton(tr("Delete entry"), Icon::Trash, px(28), color::danger)) {
                        m_adminEntry = e.value("entry_id", int64_t(0));
                        m_adminEntryText = e.value("thieftag", "") + " · " + valueText(e.value("value", int64_t(0)));
                        openDialog(Dialog::AdminDeleteEntry);
                    }
                    ImGui::PopID();
                }
            }
            ImGui::EndTable();
        }
        ImGui::PopStyleVar();
        const int total = m_board.value("total", 0);
        if (total > 50) {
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
    bool isSpeedrun() const { return m_board.contains("board") && m_board["board"].value("kind", "") == "speedrun"; }
    std::string valueText(int64_t v) const { return isSpeedrun() ? shadownet::formatTimeMs(v) : std::to_string(v); }

    // ------------------------------------------------------------------ admin
    void adminSearch() {
        const std::string q = m_adminQuery;
        run(Op::AdminSearch, [this, q] { return m_client.adminAccounts(q); });
    }
    void adminSection() {
        beginCard("sn-admin", { std::min(ImGui::GetContentRegionAvail().x, px(1000)), 0 });
        heading(tr("Accounts"));
        caption(tr("Only admins see this. Leaderboard entries are deleted from the Leaderboards tab."));
        gap(4);
        const bool go = inputField("##sn-admin-q", m_adminQuery, sizeof m_adminQuery, launcher::Charset::Free, tr("ThiefTag or email"), px(360),
                                   ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::SameLine(0, px(10));
        if (primary(tr("Search"), true, Tone::Secondary, Icon::Search) || go) adminSearch();
        working();
        gap(8);
        for (const auto& a : m_adminAccounts) {
            ImGui::PushID(a.value("id", 0));
            const bool banned = a.value("banned", false);
            flagText(a.value("country", ""), a.value("thieftag", "") + "  ·  " + a.value("email", ""), fonts().body, banned ? color::danger : color::text);
            if (banned) caption(trf("Banned: %s", a.value("ban_reason", "").c_str()).c_str(), color::danger);
            ImGui::BeginDisabled(busy());
            if (!banned && button(tr("Ban…"), Tone::Danger)) {
                m_adminTarget = a;
                m_adminReason[0] = 0;
                m_adminDays = 0;
                openDialog(Dialog::AdminBan);
            }
            if (banned && button(tr("Unban"), Tone::Secondary)) {
                const int64_t id = a.value("id", int64_t(0));
                run(Op::AdminUnban, [this, id] { return m_client.adminUnban(id); });
            }
            ImGui::SameLine(0, px(10));
            if (button(tr("Change email…"), Tone::Secondary)) {
                m_adminTarget = a;
                std::snprintf(m_adminEmail, sizeof m_adminEmail, "%s", a.value("email", "").c_str());
                openDialog(Dialog::AdminEmail);
            }
            ImGui::EndDisabled();
            divider(8);
            ImGui::PopID();
        }
        endCard();
    }

    // ------------------------------------------------------------------ the country picker
    void countryButton(const char* id, const std::string& code, CountryTarget target) {
        const float w = ImGui::GetContentRegionAvail().x;
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const std::string label = code.empty() ? std::string(tr("Choose…")) : std::string("      ") + countryName(code);
        pushComboStyle();
        if (button((label + id).c_str(), Tone::Secondary, { w, 0 })) openCountryPicker(target);
        popComboStyle();
        if (!code.empty()) drawFlag(ImGui::GetWindowDrawList(), code, { at.x + px(14), at.y + std::round((controlHeight() - px(18)) * 0.5f) }, px(18));
    }
    void openCountryPicker(CountryTarget target) {
        m_countryPicker = target;
        m_countrySearch[0] = 0;
    }
    void countryPicker() {
        if (m_countryPicker != CountryTarget::None && !ImGui::IsPopupOpen("Country##sn")) ImGui::OpenPopup("Country##sn");
        const ImVec2 view = ImGui::GetMainViewport()->Size;
        ImGui::SetNextWindowSize({ std::min(px(560), view.x - px(40)), std::min(px(620), view.y - px(80)) });
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { px(24), px(22) });
        if (ImGui::BeginPopupModal("Country##sn", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove)) {
            heading(tr("Choose your country"));
            caption(tr("Your flag is shown next to your ThiefTag on the leaderboards."));
            gap(4);
            inputField("##sn-country-search", m_countrySearch, sizeof m_countrySearch, launcher::Charset::Free, tr("Search"));
            if (ImGui::IsWindowAppearing() && !m_fixture) setFocus(ImGui::GetItemID(), ImGui::GetCurrentWindow(), !input::tracker().lastWasMouse());
            gap(6);
            ImGui::BeginChild("sn-countries", { 0, ImGui::GetContentRegionAvail().y - controlHeight() - px(16) }, ImGuiChildFlags_Border);
            std::string needle = m_countrySearch;
            std::transform(needle.begin(), needle.end(), needle.begin(), [](unsigned char c) { return char(std::tolower(c)); });
            const std::string current = m_countryPicker == CountryTarget::Register ? m_country : m_account.value("country", "");
            std::vector<int> order;
            for (size_t i = 0; i < std::size(shadownet_ui::kCountries); ++i) order.push_back(static_cast<int>(i));
            std::sort(order.begin(), order.end(), [](int a, int b) { return std::strcmp(shadownet_ui::kCountries[a].name, shadownet_ui::kCountries[b].name) < 0; });
            for (int i : order) {
                const auto& c = shadownet_ui::kCountries[i];
                std::string name = c.name;
                std::string lowerName = name, lowerCode = c.code;
                std::transform(lowerName.begin(), lowerName.end(), lowerName.begin(), [](unsigned char ch) { return char(std::tolower(ch)); });
                std::transform(lowerCode.begin(), lowerCode.end(), lowerCode.begin(), [](unsigned char ch) { return char(std::tolower(ch)); });
                if (!needle.empty() && lowerName.find(needle) == std::string::npos && lowerCode != needle) continue;
                const ImVec2 at = ImGui::GetCursorScreenPos();
                ImGui::PushID(c.code);
                if (ImGui::Selectable(("##c" + std::string(c.code)).c_str(), current == c.code, 0, { 0, px(32) })) {
                    if (m_countryPicker == CountryTarget::Register) m_country = c.code;
                    else {
                        const std::string code = c.code;
                        run(Op::ChangeCountry, [this, code] { return m_client.updateAccount({ { "country", code } }); });
                    }
                    m_countryPicker = CountryTarget::None;
                    ImGui::CloseCurrentPopup();
                }
                ImGui::PopID();
                auto* dl = ImGui::GetWindowDrawList();
                const float fw = drawFlag(dl, c.code, { at.x + px(6), at.y + px(7) }, px(18));
                dl->AddText(fonts().body, fonts().body->FontSize, { at.x + fw + px(18), at.y + std::round((px(32) - fonts().body->FontSize) * 0.5f) },
                            ink(color::text), c.name);
            }
            ImGui::EndChild();
            gap(8);
            if (button(tr("Cancel"), Tone::Secondary) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
                m_countryPicker = CountryTarget::None;
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
        ImGui::PopStyleVar();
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
                case Dialog::AdminBan: close = adminBanDialog(); break;
                case Dialog::AdminEmail: close = adminEmailDialog(); break;
                case Dialog::AdminDeleteEntry: close = adminDeleteEntryDialog(); break;
                case Dialog::None: break;
                }
                if (close || (!busy() && ImGui::IsKeyPressed(ImGuiKey_Escape, false))) {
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
        ImGui::BeginDisabled(busy());
        if (button(tr("Cancel"), Tone::Secondary, { bw, 0 }) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)) result = -1;
        if (ImGui::IsWindowAppearing() && !m_fixture) setFocus(GImGui->LastItemData.ID, ImGui::GetCurrentWindow(), !input::tracker().lastWasMouse());
        ImGui::EndDisabled();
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
        labelled(tr("New password"), "##sn-new", m_dialogPassword2, sizeof m_dialogPassword2, launcher::Charset::Password, tr("At least 8 characters"), true);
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
        const int b = dialogButtons(tr("Sign out everywhere"), Tone::Danger, true);
        if (b == 1) run(Op::SignOutAll, [this] { return m_client.logout(true); });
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
        const int slot = m_fixture ? (m_saveGame == "hackpack" ? 1 : -1) : shadownet::saves::freeSlot(m_saveGame, m_backend.userDir(id));
        if (slot >= 0) {
            const std::string name = m_saveGame == "hackpack" ? trf("Save File #%d", slot + 1) : trf("Save %d", slot + 1);
            textWrapped(trf("It goes into %s, a free slot: none of your saves is replaced.", name.c_str()).c_str(), fonts().body, color::text2);
        } else {
            const std::string name = m_saveGame == "hackpack" ? trf("Save File #%d", 1) : trf("Save %d", 1);
            textWrapped(trf("All 30 save slots are in use: this overwrites %s (a backup copy is kept). Delete another save in the game first to keep it.",
                            name.c_str()).c_str(), fonts().body, color::warning);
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
        if (b == 1) {
            const std::string g = m_saveGame;
            run(Op::DeleteSave, [this, g] { return m_client.deleteSave(g); });
        }
        return b < 0;
    }
    bool adminBanDialog() {
        heading(trf("Ban %s?", m_adminTarget.value("thieftag", "").c_str()).c_str());
        caption(tr("The account is signed out everywhere and its entries are hidden while the ban lasts."));
        field(tr("Reason"));
        inputField("##sn-ban-reason", m_adminReason, sizeof m_adminReason, launcher::Charset::Free, tr("Shown to the player"));
        field(tr("Days (0 = permanent)"));
        ImGui::SetNextItemWidth(px(160));
        ImGui::InputInt("##sn-ban-days", &m_adminDays);
        m_adminDays = std::clamp(m_adminDays, 0, 3650);
        const int b = dialogButtons(tr("Ban"), Tone::Danger, m_adminReason[0] != 0);
        if (b == 1) {
            const int64_t id = m_adminTarget.value("id", int64_t(0));
            const std::string reason = m_adminReason;
            const int days = m_adminDays;
            run(Op::AdminBan, [this, id, reason, days] { return m_client.adminBan(id, reason, days); });
        }
        return b < 0;
    }
    bool adminEmailDialog() {
        heading(trf("Change %s's email", m_adminTarget.value("thieftag", "").c_str()).c_str());
        field(tr("Email"));
        inputField("##sn-admin-email", m_adminEmail, sizeof m_adminEmail, launcher::Charset::Free, "name@example.com");
        ImGui::Checkbox(tr("Mark as verified"), &m_adminVerified);
        const int b = dialogButtons(tr("Change email"), Tone::Primary, m_adminEmail[0] != 0);
        if (b == 1) {
            const int64_t id = m_adminTarget.value("id", int64_t(0));
            const std::string email = m_adminEmail;
            const bool v = m_adminVerified;
            run(Op::AdminEmail, [this, id, email, v] { return m_client.adminSetEmail(id, email, v); });
        }
        return b < 0;
    }
    bool adminDeleteEntryDialog() {
        heading(tr("Delete this leaderboard entry?"));
        textWrapped(m_adminEntryText.c_str(), fonts().body, color::text2);
        const int b = dialogButtons(tr("Delete entry"), Tone::Danger, true);
        if (b == 1) {
            const int64_t e = m_adminEntry;
            run(Op::AdminDeleteEntry, [this, e] { return m_client.adminDeleteEntry(e); });
        }
        return b < 0;
    }

    // signed out / no ShadowNet in this build: the trophies on this device, under the forms
    void localTrophies() {
        gap(18);
        heading(tr("Trophies on this device"));
        gap(6);
        m_trophies.draw(false);
    }

    static std::string deviceName() {
        const std::string p = shadownet::platform();
        return "SafeHouse launcher (" + platformName(p) + ")";
    }

    LauncherBackend& m_backend;
    shadownet::Client m_client;
    shadownet::Task<R> m_task, m_savesTask, m_boardsTask, m_boardTask, m_bestTask;
    Op m_op = Op::None;
    bool m_fixture = false, m_fixtureUnavailable = false, m_gameRunning = false;
    std::string m_fixtureScreen;
    bool m_trophiesBelow = false;   // (the trophies-local fixture: only the trophies under the title)
    double m_lastCheck = 0;
    bool m_signedIn = false;
    json m_account = json::object();
    Form m_form = Form::SignIn;
    int m_section = Account;
    std::string m_error, m_notice;
    char m_login[128] = {}, m_password[257] = {}, m_password2[257] = {}, m_tag[17] = {}, m_email[128] = {}, m_code[16] = {};
    std::string m_country;
    CountryTarget m_countryPicker = CountryTarget::None;
    char m_countrySearch[64] = {};
    Dialog m_dialog = Dialog::None;
    char m_dialogPassword[257] = {}, m_dialogPassword2[257] = {}, m_dialogPassword3[257] = {};
    // Cross-Saves
    std::map<std::string, json> m_cloud;
    std::map<std::string, std::vector<shadownet::saves::Slot>> m_local;
    bool m_savesLoading = false, m_savesLoaded = false;
    std::string m_saveGame;
    int m_uploadSlot = -1;
    // leaderboards
    int m_boardGame = 1, m_boardIndex = 0, m_boardOffset = 0, m_versionFilter = 0, m_platformFilter = 0;
    json m_boardsList = json::array(), m_board = json::object(), m_myBest;
    // admin
    char m_adminQuery[128] = {}, m_adminReason[200] = {}, m_adminEmail[128] = {};
    int m_adminDays = 0;
    bool m_adminVerified = true;
    json m_adminAccounts = json::array(), m_adminTarget = json::object();
    int64_t m_adminEntry = 0;
    std::string m_adminEntryText;
    // trophies (declared after m_client: it keeps a reference)
    TrophiesView m_trophies;
};

} // namespace cane::ui
