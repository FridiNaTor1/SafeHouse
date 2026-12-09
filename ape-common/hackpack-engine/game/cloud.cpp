// ShadowNet in Bentley's Hackpack (game/cloud.h).
#include "cloud.h"

#include <filesystem>
#include <mutex>

#include "shadownet/game.h"
#include "shadownet/saves.h"
#include "shadownet/tasks.h"

#include "../ape/ape.h"
#include "../ape/core.h"
#include "debugmenu.h"
#include "qol.h"
#include "save.h"

namespace game::cloud {
namespace {
using json = shadownet::json;

shadownet::Client& client() {
    static shadownet::Client c("hackpack");
    return c;
}
std::filesystem::path userDir() {
    const std::string& u = ape::Config().userDir;
    return u.empty() ? std::filesystem::path(".") : std::filesystem::path(u);
}
std::string errorText(const shadownet::Error& e) {
    if (e.code == "network") return qol::Text(qol::Txt::CloudNetwork);
    if (e.code == "signed_out") return qol::Text(qol::Txt::CloudSignIn);
    if (e.code == "email_unverified") return qol::Text(qol::Txt::CloudVerify);
    if (e.code == "unavailable") return qol::Text(qol::Txt::CloudOfficial);
    if (e.code == "no_save") return qol::Text(qol::Txt::CloudNoSave);
    return std::string(qol::Text(qol::Txt::CloudFailed)) + (e.message.empty() ? "" : "\n" + e.message);
}
Meta metaOf(const json& j) {
    Meta m;
    if (!j.is_object()) return m;
    m.exists = true;
    m.revision = j.value("revision", 0);
    m.summary = j.value("summary", "");
    m.date = shadownet::formatTime(j.value("uploaded_at", int64_t(0)));
    m.version = j.value("safehouse_version", "");
    m.platform = j.value("platform", "");
    return m;
}

shadownet::Task<Result> g_task;
Op g_op = Op::None;
json g_lastMeta;   // (the download writes its summary next to the slot)

struct BoardState {
    shadownet::Task<shadownet::Result<json>> task;
    std::string id, message;
    std::vector<Row> rows;
};
BoardState g_board;
bool g_noticeShown = false;
} // namespace

std::string Unavailable() {
    switch (shadownet::game::accountState(client())) {
    case shadownet::game::Account::Ready: return {};
    case shadownet::game::Account::Unverified: return qol::Text(qol::Txt::CloudVerify);
    case shadownet::game::Account::Unofficial:
    case shadownet::game::Account::NoTransport: return qol::Text(qol::Txt::CloudOfficial);
    default: return qol::Text(qol::Txt::CloudSignIn);
    }
}
bool Ready() { return Unavailable().empty(); }

bool Busy() { return g_task.running(); }

void FetchMeta() {
    g_op = Op::Meta;
    g_task.start([] {
        Result r;
        r.op = Op::Meta;
        auto m = client().saveMeta("hackpack");
        if (m.ok()) {
            r.ok = true;
            r.meta = metaOf(m.value.value("save", json()));
            g_lastMeta = m.value.value("save", json());
        } else if (m.error.code == "no_save") {
            r.ok = true;   // (no cloud save: meta.exists false)
            g_lastMeta = json();
        } else {
            r.message = errorText(m.error);
        }
        return r;
    });
}

void Upload(int slot, int replaceRevision) {
    // (the slot's info for the summary: as the Load screen shows it)
    std::string summary;
    json progress = json::object();
    int64_t savedAt = 0;
    for (const auto& s : save::Slots())
        if (s.slot == slot && s.readable) {
            summary = std::to_string(s.percent) + "% - " + std::to_string(s.tokens) + " tokens, " + std::to_string(s.prizes) + " prizes";
            progress = {{"percent", s.percent}, {"coins", s.tokens}, {"prizes", s.prizes},
                        {"stages", s.stages[0] + s.stages[1] + s.stages[2]}};
            savedAt = shadownet::saves::unixTime(s.modified);
        }
    const auto file = shadownet::saves::slotFile("hackpack", userDir(), slot);
    g_op = Op::Upload;
    g_task.start([file, summary, progress, savedAt, replaceRevision] {
        Result r;
        r.op = Op::Upload;
        std::string data;
        if (!shadownet::saves::readFile(file, data)) {
            r.message = qol::Text(qol::Txt::UnreadableSave);
            return r;
        }
        auto u = client().uploadSave("hackpack", data, summary, progress, savedAt, replaceRevision);
        if (u.ok()) {
            r.ok = true;
            r.meta = metaOf(u.value.value("save", json()));
            r.message = qol::Text(qol::Txt::CloudUploaded);
        } else if (u.error.code == "save_conflict") {
            r.conflict = true;
            r.meta = metaOf(u.error.data.value("current", json()));
        } else {
            r.message = errorText(u.error);
        }
        return r;
    });
}

int DownloadSlot() { return shadownet::saves::freeSlot("hackpack", userDir()); }

void Download() {
    const auto dir = userDir();
    const json meta = g_lastMeta;
    g_op = Op::Download;
    g_task.start([dir, meta] {
        Result r;
        r.op = Op::Download;
        auto d = client().downloadSave("hackpack");
        if (!d.ok()) {
            r.message = errorText(d.error);
            return r;
        }
        int slot = shadownet::saves::freeSlot("hackpack", dir);
        if (slot < 0) slot = 0;   // (all 30 used: over Save File #1, as the warning said; a backup is kept)
        std::string error;
        if (!shadownet::saves::writeSlot("hackpack", dir, slot, d.value.data, meta.value("summary", ""), meta.value("progress", json::object()),
                                         meta.value("client_saved_at", int64_t(0)), error)) {
            r.message = qol::Text(qol::Txt::SaveFailed);
            return r;
        }
        r.ok = true;
        r.slot = slot;
        return r;
    });
}

bool Poll(Result& out) {
    if (!g_task.ready()) return false;
    out = g_task.take();
    g_op = Op::None;
    if (out.op == Op::Download && out.ok) {
        save::MarkChanged();
        ape::Log("shadownet: the cloud save downloaded into slot %d", out.slot);
    }
    return true;
}

// ---------------------------------------------------------------- boards
void SubmitScore(const std::string& arcade, const std::string& level, uint32_t score) {
    if (score == 0 || !Ready()) return;
    if (DebugMenu_On()) {
        ape::Log("shadownet: %s", qol::Text(qol::Txt::ScoresNoDebug));
        return;
    }
    const std::string id = "hackpack." + arcade + "." + level;
    // (a detached task: the result is only logged)
    shadownet::Task<int> t;
    t.start([id, score] {
        auto r = client().submit(id, score, false, {});
        if (r.ok()) ape::Log("shadownet: %s %u sent%s", id.c_str(), score, r.value.value("personal_best", false) ? " (personal best)" : "");
        else ape::Log("shadownet: %s %u not sent: %s", id.c_str(), score, r.error.code.c_str());
        return 0;
    });
}

void FetchBoard(const std::string& arcade, const std::string& level) {
    const std::string id = "hackpack." + arcade + "." + level;
    g_board.id = id;
    g_board.rows.clear();
    g_board.message.clear();
    // (reading a board needs no account, only ShadowNet itself)
    if (shadownet::availability() != shadownet::Availability::Available) {
        g_board.message = qol::Text(qol::Txt::CloudOfficial);
        g_board.task.cancel();
        return;
    }
    g_board.task.start([id] { return client().board(id, 0, 10); });
}

const std::vector<Row>& BoardRows(bool* loading, std::string* message) {
    if (g_board.task.ready()) {
        auto r = g_board.task.take();
        g_board.rows.clear();
        if (r.ok()) {
            for (const auto& e : r.value.value("entries", json::array()))
                g_board.rows.push_back({e.value("thieftag", ""), uint32_t(e.value("value", int64_t(0)))});
        } else if (r.error.code == "unknown_board") {
            g_board.message.clear();   // (no score yet: the board is made by its first)
        } else {
            g_board.message = errorText(r.error);
        }
    }
    if (loading) *loading = g_board.task.running();
    if (message) *message = g_board.message;
    return g_board.rows;
}

bool TakeStartupNotice() {
    if (g_noticeShown) return false;
    g_noticeShown = true;
    const auto s = shadownet::game::accountState(client());
    // (builds and platforms without ShadowNet: no notice, as the PS3 game without a network said nothing either)
    return s == shadownet::game::Account::NoLauncher || s == shadownet::game::Account::SignedOut;
}

} // namespace game::cloud
