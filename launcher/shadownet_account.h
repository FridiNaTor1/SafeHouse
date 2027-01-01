#pragma once
// A launcher's part of ShadowNet without its picture (shadownet/): the account, each game's cloud save beside the saves of
// this device, the leaderboards of Bentley's Hackpack's stages, and what is said of all that. The page of the launcher's
// window (ui/shadownet_page.h) and the Switch's (platform/switch/launcher/shadownet.h) are made on it.
//
// Every request runs on a worker (shadownet/tasks.h); the page polls. The session lives in
// <config>/shadownet/session.json (shadownet.h SessionStore), which the games read through SAFEHOUSE_SHADOWNET_DIR.
#include <algorithm>
#include <chrono>
#include <map>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "shadownet/saves.h"
#include "shadownet/shadownet.h"
#include "shadownet/tasks.h"
#include "trophy_list.h"

namespace cane {

// The client's error codes in the player's language (else its English message).
inline std::string shadownetError(const shadownet::Error& e) {
    const std::string& c = e.code;
    if (c == "network") return tr("Cannot reach ShadowNet. Check your internet connection and try again.");
    if (c == "signed_out") return tr("Your ShadowNet session ended. Sign in again.");
    if (c == "invalid_credentials") return tr("Wrong ThiefTag or password.");
    if (c == "banned") return tr("This account is banned.");
    if (c == "rate_limited") return tr("Too many attempts. Wait a little and try again.");
    if (c == "invalid_thieftag") return tr("A ThiefTag has 3 to 16 letters and digits and starts with a letter.");
    if (c == "thieftag_taken") return tr("That ThiefTag is taken. Choose another one.");
    if (c == "weak_password") return tr("Choose a password of 8 to 30 letters, digits and signs.");
    if (c == "wrong_password") return tr("Your current password is not right.");
    if (c == "no_save") return tr("There is no cloud save for this game.");
    if (c == "save_too_large") return tr("This save is too large for ShadowNet.");
    if (c == "save_conflict") return tr("The cloud save changed in the meantime. Check it and try again.");
    if (c == "checksum_mismatch") return tr("The download was damaged. Try again.");
    if (c == "storage") return tr("Cannot store the ShadowNet session on this device.");
    if (c == "update_required") return tr("This version of SafeHouse is too old for ShadowNet. Update SafeHouse.");
    if (!e.message.empty()) return e.message;
    return trf("ShadowNet answered %d", e.status);
}

class ShadowNetAccount {
public:
    using json = shadownet::json;
    using R = shadownet::Result<json>;

    // The folder the games read the session from (main.cpp exports it as SAFEHOUSE_SHADOWNET_DIR).
    fs::path sessionDir() const { return m_client.store().dir(); }

protected:
    enum class Op { None, SignIn, Register, SignOut, SignOutAll, ChangePassword, DeleteAccount, Upload, Download, DeleteSave };

    ShadowNetAccount(const fs::path& sessionDir, GameFolders folders) : m_client("launcher", sessionDir), m_folders(std::move(folders)) {}
    ~ShadowNetAccount() = default;

    // The page's own part of an answer, after this one's (m_error, m_notice and the state are set).
    virtual void finished(Op op, const R& r) = 0;

    // ------------------------------------------------------------------ the account
    // the account checked with the server once in a while
    void checkAccount() {
        const auto now = std::chrono::steady_clock::now();
        if (!m_signedIn || (m_checked && now - m_lastCheck <= std::chrono::seconds(60))) return;
        m_checked = true;
        m_lastCheck = now;
        m_checkTask.start([this] { return m_client.refreshAccount(); });
    }
    void signIn(const std::string& login, const std::string& password) {
        run(Op::SignIn, [this, login, password] { return m_client.login(login, password); });
    }
    void createAccount(const std::string& tag, const std::string& password) {
        run(Op::Register, [this, tag, password] { return m_client.registerAccount(tag, password); });
    }
    void signOut() { run(Op::SignOut, [this] { return m_client.logout(); }); }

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
        m_task.start(std::forward<F>(fn), shadownet::AtEnd::Finish);   // (what the player asked for, also when they quit at once)
    }
    void poll() {
        if (m_task.ready()) {
            const Op op = m_op;
            m_op = Op::None;
            finish(op, m_task.take());
        }
        // (does the session still count? On its own: nothing waits for it, and offline the stored account stays)
        if (m_checkTask.ready()) {
            auto r = m_checkTask.take();
            const bool current = m_signedIn && !busy();   // (not signed out, or about to be, meanwhile)
            if (current && r.ok()) m_account = r.value.value("account", json::object());
            else if (current && (r.error.code == "signed_out" || r.error.code == "banned")) failed(r.error);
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
        if (m_boardTask.ready()) {
            auto r = m_boardTask.take();
            m_board = r.ok() ? r.value : json::object();
            m_boardLoaded = r.ok();
            if (!r.ok()) failed(r.error);
        }
        if (m_bestTask.ready()) {
            auto r = m_bestTask.take();
            m_myBest = r.ok() && r.value.contains("best") && r.value["best"].is_object() ? r.value["best"] : json();
        }
    }
    // (an error may have ended the session)
    void failed(const shadownet::Error& e) {
        m_error = shadownetError(e);
        if (e.code == "signed_out" || e.code == "banned") signedOut();
    }
    void finish(Op op, const R& r) {
        if (!r.ok()) {
            failed(r.error);
            // the cloud save changed: the new one is shown
            if (op == Op::Upload && r.error.code == "save_conflict" && r.error.data.contains("current")) m_cloud[m_saveGame] = r.error.data["current"];
            finished(op, r);
            return;
        }
        switch (op) {
        case Op::SignIn:
        case Op::Register:
            m_signedIn = true;
            m_account = r.value.value("account", json::object());
            m_checkTask.cancel();
            m_notice = op == Op::Register ? trf("Welcome, %s!", m_account.value("thieftag", "").c_str())
                                          : trf("Signed in as %s.", m_account.value("thieftag", "").c_str());
            break;
        case Op::SignOut:
        case Op::SignOutAll:
            signedOut();
            m_notice = tr("Signed out.");
            break;
        case Op::ChangePassword: m_notice = tr("Your password was changed. Your other devices are signed out."); break;
        case Op::DeleteAccount:
            signedOut();
            m_notice = tr("Your ShadowNet account and everything stored for it were deleted.");
            break;
        case Op::Upload:
            if (r.value.contains("save")) m_cloud[m_saveGame] = r.value["save"];
            m_notice = tr("Uploaded to the cloud.");
            break;
        case Op::Download:
            m_notice = r.value.value("message", std::string(tr("Downloaded.")));
            m_local[m_saveGame] = shadownet::saves::list(m_saveGame, m_folders.user(*gameFromKey(m_saveGame)));
            break;
        case Op::DeleteSave:
            m_cloud.erase(m_saveGame);
            m_notice = tr("The cloud save was deleted.");
            break;
        case Op::None: break;
        }
        finished(op, r);
    }
    void signedOut() {
        m_signedIn = false;
        m_account = json::object();
        m_cloud.clear();
    }

    // ------------------------------------------------------------------ Cross-Saves
    struct GameRow {
        const char* key;
        GameId id;
    };
    static constexpr GameRow kGames[] = { { "sly1", GameId::Sly1 }, { "sly2", GameId::Sly2 }, { "sly3", GameId::Sly3 },
                                          { "hackpack", GameId::Hackpack }, { "sly4", GameId::Sly4 } };
    // (Sly 4, the last, only with SAFEHOUSE_SLY4=1: platform/games.h sly4Open)
    static std::span<const GameRow> gameRows() { return std::span<const GameRow>(kGames).first(sly4Open() ? 5 : 4); }

    void loadSaves() {
        if (m_fixture || m_savesLoading) return;
        m_local.clear();
        for (const auto& g : gameRows()) m_local[g.key] = shadownet::saves::list(g.key, m_folders.user(g.id));
        m_savesLoading = true;
        m_savesLoaded = false;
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
    static std::string slotName(const std::string& game, int slot) {
        return game == "hackpack" ? trf("Save File #%d", slot + 1) : trf("Save %d", slot + 1);
    }
    std::string localName(const std::string& game, const shadownet::saves::Slot& s) const {
        return slotName(game, s.index);
    }
    // the local save of m_saveGame chosen with m_uploadSlot (its place in m_local) over the cloud save that is shown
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
        const fs::path userDir = m_folders.user(*gameFromKey(game));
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
            return { { { "message", trf("Downloaded into %s.", slotName(game, slot).c_str()) } }, {} };
        });
    }

    void deleteSave() {
        run(Op::DeleteSave, [this, game = m_saveGame] { return m_client.deleteSave(game); });
    }

    // ------------------------------------------------------------------ leaderboards: a board for each stage of
    // Bentley's Hackpack
    static constexpr const char* kArcadeNames[] = { "Spark Runner", "System Cracker", "Alter Ego" };
    std::string boardId() const {
        const std::string arcade = shadownet::kArcades[m_boardArcade];
        return "hackpack." + arcade + "." + arcade + static_cast<char>('A' + m_boardStage);
    }
    void loadBoard() {
        if (m_fixture) return;
        const std::string id = boardId();
        const int offset = m_boardOffset;
        const auto view = static_cast<shadownet::View>(m_boardView);
        m_board = json::object();
        m_boardLoaded = false;
        m_boardTask.start([this, id, offset, view] { return m_client.board(id, offset, 50, view); });
        m_myBest = json();
        m_bestTask.start([this, id] { return m_client.myBest(id); });
    }

    shadownet::Client m_client;
    GameFolders m_folders;
    shadownet::Task<R> m_task, m_checkTask, m_savesTask, m_boardTask, m_bestTask;
    Op m_op = Op::None;
    bool m_fixture = false;   // (--screenshot: a made-up account; nothing is asked)
    bool m_checked = false;
    std::chrono::steady_clock::time_point m_lastCheck{};
    bool m_signedIn = false;
    json m_account = json::object();
    std::string m_error, m_notice;
    // Cross-Saves
    std::map<std::string, json> m_cloud;
    std::map<std::string, std::vector<shadownet::saves::Slot>> m_local;
    bool m_savesLoading = false, m_savesLoaded = false;
    std::string m_saveGame;
    int m_uploadSlot = -1;
    // leaderboards
    int m_boardArcade = 0, m_boardStage = 0, m_boardView = 0, m_boardOffset = 0;
    json m_board = json::object(), m_myBest;
    bool m_boardLoaded = false;   // the server answered: an empty board has no entries
};

} // namespace cane
