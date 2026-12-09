#pragma once
// Cross-Saves inside a game's own Load menu (Sly 1 / Sly 2 / Sly 3; the Hackpack's game/cloud.cpp is the first of
// them): one request at a time on a worker, polled from the game loop. The game draws the questions in its own menu
// style and language; this file only fetches, uploads and downloads, and says what happened as a code the game
// translates (Outcome), never as English text on screen.
//
//   Upload to cloud   FetchMeta() first; when a cloud save exists the game shows its summary / progress / date and
//                     asks; then Upload(slot, ..., revision the player saw). A conflict (the cloud save changed
//                     meanwhile) comes back with the new meta: ask again.
//   Cross-Saves       FetchMeta(), show the cloud save, then Download(target): the game picks the target, a free slot
//                     by its own rule (Sly 2 / Sly 3 keep empty records in save1..3, so "a file exists" is not "used"),
//                     or with all 30 used Save 1 after the warning. The slot file is replaced with a backup kept
//                     (shadownet/saves.h writeSlot), then the game reads the slot again.
#include <cstdint>
#include <filesystem>
#include <string>
#include <utility>

#include "shadownet/game.h"
#include "shadownet/saves.h"
#include "shadownet/tasks.h"

namespace shadownet::crosssave {

enum class Op { None, Meta, Upload, Download };
enum class Outcome {
    Ok,
    Conflict,      // (an upload) the cloud save changed since the player saw it: meta is the new one
    NoSave,        // (meta) there is no cloud save
    Network,       // no answer
    SignedOut,     // not signed in (or the session ended)
    Unverified,    // email not verified
    Unavailable,   // unofficial build / no HTTPS transport on this platform
    Unreadable,    // the local save could not be read
    WriteFailed,   // the download could not be written
    Failed,        // anything else (message: the server's English text, for the log)
};

struct Meta {
    bool exists = false;
    int revision = 0;
    std::string summary, version, platform;
    json progress = json::object();
    int64_t uploadedAt = 0, savedAt = 0;
};
struct Result {
    Op op = Op::None;
    Outcome outcome = Outcome::Failed;
    std::string message;   // English detail for the log
    Meta meta;
    int slot = -1;         // a download's slot
    bool ok() const { return outcome == Outcome::Ok; }
};

inline Outcome outcomeOf(const Error& e) {
    if (e.code == "network") return Outcome::Network;
    if (e.code == "signed_out" || e.code == "unauthorized" || e.code == "token_invalid" || e.code == "refresh_invalid" ||
        e.code == "refresh_reused" || e.code == "banned")
        return Outcome::SignedOut;
    if (e.code == "email_unverified") return Outcome::Unverified;
    if (e.code == "unavailable" || e.code == "app_key_invalid") return Outcome::Unavailable;
    if (e.code == "no_save") return Outcome::NoSave;
    if (e.code == "save_conflict") return Outcome::Conflict;
    return Outcome::Failed;
}
inline Meta metaOf(const json& j) {
    Meta m;
    if (!j.is_object()) return m;
    m.exists = true;
    m.revision = j.value("revision", 0);
    m.summary = j.value("summary", "");
    m.version = j.value("safehouse_version", "");
    m.platform = j.value("platform", "");
    if (j.contains("progress") && j["progress"].is_object()) m.progress = j["progress"];
    m.uploadedAt = j.value("uploaded_at", int64_t(0));
    m.savedAt = j.value("client_saved_at", int64_t(0));
    return m;
}

// Before any request: can this player use Cross-Saves at all (no request; Outcome::Ok when yes)
inline Outcome readiness(const Client& c) {
    switch (game::accountState(c)) {
    case game::Account::Ready: return Outcome::Ok;
    case game::Account::Unverified: return Outcome::Unverified;
    case game::Account::Unofficial:
    case game::Account::NoTransport: return Outcome::Unavailable;
    default: return Outcome::SignedOut;
    }
}

class Session {
public:
    Session(std::string game, std::filesystem::path userDir) : m_game(std::move(game)), m_dir(std::move(userDir)), m_client(m_game) {}

    Client& client() { return m_client; }
    Outcome readiness() const { return crosssave::readiness(m_client); }
    bool busy() const { return m_task.running(); }
    const std::string& game() const { return m_game; }

    void fetchMeta() {
        Client* c = &m_client;
        const std::string g = m_game;
        m_task.start([c, g] {
            Result r;
            r.op = Op::Meta;
            auto m = c->saveMeta(g);
            if (m.ok()) {
                r.outcome = Outcome::Ok;
                r.meta = metaOf(m.value.value("save", json()));
            } else if (m.error.code == "no_save") {
                r.outcome = Outcome::Ok;   // (meta.exists false)
            } else {
                r.outcome = outcomeOf(m.error);
                r.message = m.error.message;
            }
            return r;
        });
    }
    // slot: 0-based; summary / progress: the game's description of the slot (English summary for the launcher and
    // the other games; progress: the fields the games show in their own words); savedAt: UNIX seconds
    void upload(int slot, const std::string& summary, const json& progress, int64_t savedAt, int replaceRevision) {
        Client* c = &m_client;
        const std::string g = m_game;
        const auto file = saves::slotFile(m_game, m_dir, slot);
        m_task.start([c, g, file, summary, progress, savedAt, replaceRevision] {
            Result r;
            r.op = Op::Upload;
            std::string data;
            if (!saves::readFile(file, data) || data.empty()) {
                r.outcome = Outcome::Unreadable;
                return r;
            }
            auto u = c->uploadSave(g, data, summary, progress, savedAt, replaceRevision);
            if (u.ok()) {
                r.outcome = Outcome::Ok;
                r.meta = metaOf(u.value.value("save", json()));
            } else {
                r.outcome = outcomeOf(u.error);
                r.message = u.error.message;
                if (r.outcome == Outcome::Conflict) r.meta = metaOf(u.error.data.value("current", json()));
            }
            return r;
        });
    }
    // into slot target (0-based), with the cloud save's meta as the slot's side file
    void download(int target, const Meta& meta) {
        Client* c = &m_client;
        const std::string g = m_game;
        const auto dir = m_dir;
        m_task.start([c, g, dir, target, meta] {
            Result r;
            r.op = Op::Download;
            auto d = c->downloadSave(g);
            if (!d.ok()) {
                r.outcome = outcomeOf(d.error);
                r.message = d.error.message;
                return r;
            }
            std::string error;
            if (!saves::writeSlot(g, dir, target, d.value.data, meta.summary, meta.progress, meta.savedAt, error)) {
                r.outcome = Outcome::WriteFailed;
                r.message = error;
                return r;
            }
            r.outcome = Outcome::Ok;
            r.slot = target;
            r.meta = meta;
            return r;
        });
    }
    // true once when the running request finished
    bool poll(Result& out) {
        if (!m_task.ready()) return false;
        out = m_task.take();
        return true;
    }
    void cancel() { m_task.cancel(); }

private:
    std::string m_game;
    std::filesystem::path m_dir;
    Client m_client;
    Task<Result> m_task;
};

} // namespace shadownet::crosssave
