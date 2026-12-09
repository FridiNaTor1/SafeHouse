// ShadowNet Cross-Saves in Sly 4. See cloud.h (the Hackpack's ape-common/hackpack-engine/game/cloud.cpp, the saves part).
#include "cloud.h"
#include "progress.h"
#include "save.h"
#include "savetext.h"

#include "platform.h"
#include "shadownet/game.h"
#include "shadownet/saves.h"
#include "shadownet/tasks.h"

#include <cstdio>

namespace cane::sly4::cloud {
namespace {

using json = shadownet::json;
constexpr const char* kGame = "sly4";

shadownet::Client& client() {
    static shadownet::Client c(kGame);
    return c;
}
std::string errorText(const shadownet::Error& e) {
    if (e.code == "network") return text::kCloudNetwork;
    if (e.code == "signed_out") return text::kCloudSignIn;
    if (e.code == "email_unverified") return text::kCloudVerify;
    if (e.code == "unavailable") return text::kCloudOfficial;
    if (e.code == "no_save") return text::kCloudNoSave;
    return std::string(text::kCloudFailed) + (e.message.empty() ? "" : "\n" + e.message);
}
Meta metaOf(const json& j) {
    Meta m;
    if (!j.is_object()) return m;
    m.exists = true;
    m.revision = j.value("revision", 0);
    m.summary = j.value("summary", "");
    m.date = shadownet::formatTime(j.value("uploaded_at", int64_t(0)));
    return m;
}

shadownet::Task<Result> g_task;
json g_lastMeta;   // (a download writes its summary next to the slot)

}  // namespace

std::string Unavailable() {
    switch (shadownet::game::accountState(client())) {
    case shadownet::game::Account::Ready: return {};
    case shadownet::game::Account::Unverified: return text::kCloudVerify;
    case shadownet::game::Account::Unofficial:
    case shadownet::game::Account::NoTransport: return text::kCloudOfficial;
    default: return text::kCloudSignIn;
    }
}

bool Busy() { return g_task.running(); }

void FetchMeta() {
    g_task.start([] {
        Result r;
        r.op = Op::Meta;
        auto m = client().saveMeta(kGame);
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
    // (the summary the slot's side file holds: written with the save, save.cpp)
    const auto file = save::SlotFile(slot);
    std::string summary;
    json progress = json::object();
    int64_t savedAt = 0;
    for (const auto& s : shadownet::saves::list(kGame, userDirectory()))
        if (s.index == slot) summary = s.summary, progress = s.progress, savedAt = s.modified;
    g_task.start([file, summary, progress, savedAt, replaceRevision] {
        Result r;
        r.op = Op::Upload;
        std::string data;
        if (!shadownet::saves::readFile(file, data)) {
            r.message = text::kUnreadable;
            return r;
        }
        auto u = client().uploadSave(kGame, data, summary, progress, savedAt, replaceRevision);
        if (u.ok()) {
            r.ok = true;
            r.meta = metaOf(u.value.value("save", json()));
            r.message = text::kCloudUploaded;
        } else if (u.error.code == "save_conflict") {
            r.conflict = true;
            r.meta = metaOf(u.error.data.value("current", json()));
        } else {
            r.message = errorText(u.error);
        }
        return r;
    });
}

int DownloadSlot() { return shadownet::saves::freeSlot(kGame, userDirectory()); }

void Download() {
    const auto dir = userDirectory();
    const json meta = g_lastMeta;
    g_task.start([dir, meta] {
        Result r;
        r.op = Op::Download;
        auto d = client().downloadSave(kGame);
        if (!d.ok()) {
            r.message = errorText(d.error);
            return r;
        }
        // (only a Sly 4 save goes into a slot)
        progress::State check;
        std::string why;
        if (!save::Decode(d.value.data, check, &why)) {
            r.message = std::string(text::kUnreadable) + "\n" + why;
            return r;
        }
        int slot = shadownet::saves::freeSlot(kGame, dir);
        if (slot < 0) slot = 0;   // (all 30 used: over Save File #1, as the warning said; a backup is kept)
        std::string error;
        if (!shadownet::saves::writeSlot(kGame, dir, slot, d.value.data, meta.value("summary", ""), meta.value("progress", json::object()),
                                         meta.value("client_saved_at", int64_t(0)), error)) {
            r.message = text::kSaveFailed;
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
    if (out.op == Op::Download && out.ok) std::printf("shadownet: the cloud save downloaded into slot %d\n", out.slot);
    return true;
}

}  // namespace cane::sly4::cloud
