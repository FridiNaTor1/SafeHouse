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

struct Answer {
    Result result;
    json meta;     // Op::Meta: the save as the server describes it
};
shadownet::Task<Answer> g_task;
Op g_op = Op::None;
json g_lastMeta;   // (the download writes its summary next to the slot)

struct BoardState {
    shadownet::Task<shadownet::Result<json>> task;
    std::string message;
    std::vector<Row> rows;
};
BoardState g_board;
} // namespace

std::string Unavailable() {
    return shadownet::game::accountState(client()) == shadownet::game::Account::Ready ? "" : qol::Text(qol::Txt::CloudSignIn);
}
bool Ready() { return Unavailable().empty(); }

bool Busy() { return g_task.running(); }
Op Running() { return g_op; }
void Cancel() {
    g_task.cancel();
    g_op = Op::None;
}

void FetchMeta() {
    g_op = Op::Meta;
    g_task.start([] {
        Answer a;
        Result& r = a.result;
        r.op = Op::Meta;
        auto m = client().saveMeta("hackpack");
        if (m.ok()) {
            r.ok = true;
            r.meta = metaOf(m.value.value("save", json()));
            a.meta = m.value.value("save", json());
        } else if (m.error.code == "no_save") {
            r.ok = true;   // (no cloud save: meta.exists false)
        } else {
            r.message = errorText(m.error);
        }
        return a;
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
        Answer a;
        Result& r = a.result;
        r.op = Op::Upload;
        std::string data;
        if (!shadownet::saves::readFile(file, data)) {
            r.message = qol::Text(qol::Txt::UnreadableSave);
            return a;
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
        return a;
    }, shadownet::AtEnd::Finish);
}

int DownloadSlot() { return shadownet::saves::freeSlot("hackpack", userDir()); }

void Download() {
    const auto dir = userDir();
    const json meta = g_lastMeta;
    g_op = Op::Download;
    g_task.start([dir, meta] {
        Answer a;
        Result& r = a.result;
        r.op = Op::Download;
        auto d = client().downloadSave("hackpack");
        if (!d.ok()) {
            r.message = errorText(d.error);
            return a;
        }
        int slot = shadownet::saves::freeSlot("hackpack", dir);
        if (slot < 0) slot = 0;   // (all 30 used: over Save File #1, as the warning said; a backup is kept)
        std::string error;
        if (!shadownet::saves::writeSlot("hackpack", dir, slot, d.value.data, meta.value("summary", ""), meta.value("progress", json::object()),
                                         meta.value("client_saved_at", int64_t(0)), error)) {
            r.message = qol::Text(qol::Txt::SaveFailed);
            return a;
        }
        r.ok = true;
        r.slot = slot;
        return a;
    });
}

bool Poll(Result& out) {
    if (!g_task.ready()) return false;
    Answer a = g_task.take();
    out = std::move(a.result);
    g_op = Op::None;
    if (out.op == Op::Meta) g_lastMeta = std::move(a.meta);
    if (out.op == Op::Download && out.ok) {
        save::MarkChanged();
        ape::Log("shadownet: the cloud save downloaded into slot %d", out.slot);
    }
    return true;
}

// ---------------------------------------------------------------- boards
void HandInWaitingScores() {
    if (!Ready()) return;
    shadownet::Task<int> t;
    t.start([] {
        const auto e = client().handInWaitingScores();
        if (e) ape::Log("shadownet: scores wait: %s", e.code.c_str());
        return 0;
    });
}
void SubmitScore(const std::string& arcade, const std::string& level, uint32_t score) {
    if (score == 0 || !Ready()) return;
    if (DebugMenu_On()) {
        ape::Log("shadownet: %s", qol::Text(qol::Txt::ScoresNoDebug));
        return;
    }
    const std::string id = "hackpack." + arcade + "." + level;
    // (a detached task: the result is only logged. Without an answer the best score waits on this device, for the next
    // one that is sent, the next look at a board or the next start)
    shadownet::Task<int> t;
    t.start([id, score] {
        auto r = client().submit(id, score, false, {});
        if (r.ok()) ape::Log("shadownet: %s %u sent%s", id.c_str(), score, r.value.value("personal_best", false) ? " (personal best)" : "");
        else ape::Log("shadownet: %s %u not sent: %s", id.c_str(), score, r.error.code.c_str());
        return 0;
    });
}

void FetchBoard(const std::string& arcade, const std::string& level, View view) {
    const std::string id = "hackpack." + arcade + "." + level;
    g_board.rows.clear();
    g_board.message.clear();
    // (the world's list needs no account)
    if (view != View::Global && !Ready()) {
        g_board.message = Unavailable();
        g_board.task.cancel();
        return;
    }
    g_board.task.start([id, view] {
        shadownet::Result<json> r;
        r.error = client().handInWaitingScores();
        if (r.error.code == "network") return r;
        return client().board(id, 0, 100, view == View::Friends ? shadownet::View::Friends : view == View::Around ? shadownet::View::Around : shadownet::View::Global);
    });
}

const std::vector<Row>& BoardRows(bool* loading, std::string* message) {
    if (g_board.task.ready()) {
        auto r = g_board.task.take();
        g_board.rows.clear();
        if (r.ok()) {
            const int64_t me = client().account().value("id", int64_t(0));
            for (const auto& e : r.value.value("entries", json::array()))
                g_board.rows.push_back({e.value("rank", 0), e.value("thieftag", ""), uint32_t(e.value("value", int64_t(0))),
                                        me && e.value("account_id", int64_t(0)) == me});
            if (g_board.rows.empty()) g_board.message = qol::Text(qol::Txt::ScoresNone);
        } else {
            g_board.message = errorText(r.error);
        }
    }
    if (loading) *loading = g_board.task.running();
    if (message) *message = g_board.message;
    return g_board.rows;
}

} // namespace game::cloud
