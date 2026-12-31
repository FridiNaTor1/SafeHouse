// See trophies.h.
#include "trophies.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <mutex>
#include <thread>

#include "shadownet/tasks.h"
#include "shadownet/trophies.h"

#include "trophy_ui_internal.h"

namespace ape::trophies {
namespace {
namespace st = shadownet::trophies;
using json = shadownet::json;

struct State {
    bool init = false;
    Config cfg;
    const st::GameSet* set = nullptr;
    std::filesystem::path file;
    std::vector<Trophy> list;
    bool haveData = false;
    std::map<std::string, std::string> title;
    std::string iconFile;
    // the earned set: the file's, and what is on its way there
    std::mutex mutex;
    st::Set earned;
    // The file is written by a worker: a write waits for the disk (and for the launcher, when it has the file), which
    // may take longer than a frame.
    st::Set unwritten;
    shadownet::Task<st::Local> writer;
    // sync
    std::unique_ptr<shadownet::Client> client;
    shadownet::Task<shadownet::Result<st::Set>> task;
    bool syncAgain = false;      // an unlock during a running sync: once more afterwards
    SyncState state = SyncState::Off;
    std::string message;
    float retry = 0;
};
State& S() {
    static State s;
    return s;
}

Grade gradeOf(const std::string& g) {
    if (g == "platinum") return Grade::Platinum;
    if (g == "gold") return Grade::Gold;
    if (g == "silver") return Grade::Silver;
    return Grade::Bronze;
}

void loadSet() {
    State& s = S();
    s.list.clear();
    s.title.clear();
    s.iconFile.clear();
    s.haveData = false;
    const std::filesystem::path dir = s.cfg.dataDir / "trophies";
    json j;
    if (!s.cfg.setText.empty()) j = json::parse(s.cfg.setText, nullptr, false);
    else if (std::ifstream f(dir / "trophies.json", std::ios::binary); f) j = json::parse(f, nullptr, false);
    if (j.is_object() && j.contains("trophies") && j["trophies"].is_array() && (!s.set || j.value("npcommid", "") == s.set->npcommid)) {
        for (const auto& e : j["trophies"]) {
            if (!e.is_object() || !e.contains("id") || !e["id"].is_number_integer()) continue;
            Trophy t;
            t.id = e["id"].get<int>();
            t.grade = gradeOf(e.value("grade", "bronze"));
            t.hidden = e.value("hidden", false);
            t.pid = e.value("pid", -1);
            if (e.contains("icon") && e["icon"].is_string()) t.icon = (dir / e["icon"].get<std::string>()).string();
            for (const char* key : {"name", "detail"})
                if (e.contains(key) && e[key].is_object())
                    for (const auto& [code, text] : e[key].items())
                        if (text.is_string()) (key[0] == 'n' ? t.name : t.detail)[code] = text.get<std::string>();
            s.list.push_back(std::move(t));
        }
        if (j.contains("icon") && j["icon"].is_string()) s.iconFile = (dir / j["icon"].get<std::string>()).string();
        if (j.contains("title") && j["title"].is_object())
            for (const auto& [code, text] : j["title"].items())
                if (text.is_string()) s.title[code] = text.get<std::string>();
        s.haveData = !s.list.empty();
    }
    if (!s.haveData && s.set) {
        // (no installed data: the ids of the built-in size; the platinum's id from the table)
        for (int i = 0; i < s.set->count; ++i) {
            Trophy t;
            t.id = i;
            t.grade = i == s.set->platinum ? Grade::Platinum : Grade::Bronze;
            t.pid = s.set->platinum >= 0 && i != s.set->platinum ? s.set->platinum : -1;
            s.list.push_back(std::move(t));
        }
    }
}

std::string pick(const std::map<std::string, std::string>& m, const std::string& lang) {
    if (m.empty()) return {};
    auto has = [&](const std::string& k) -> const std::string* {
        auto it = m.find(k);
        return it == m.end() ? nullptr : &it->second;
    };
    if (const auto* v = has(lang)) return *v;
    // "en-GB" -> "en", "pt-BR" -> "pt" (and the other way round), then the pack's default language
    const std::string base = lang.substr(0, lang.find('-'));
    if (const auto* v = has(base)) return *v;
    for (const auto& [k, v] : m)
        if (k.rfind(base + "-", 0) == 0) return v;
    if (const auto* v = has("default")) return *v;
    if (const auto* v = has("en")) return *v;
    return m.begin()->second;
}

void refreshEarned() {
    State& s = S();
    const st::Local l = st::load(s.file);
    std::lock_guard g(s.mutex);
    s.earned = st::merge(s.earned, l.unlocked);
}

// (the game's thread: Frame, Shutdown)
void write() {
    State& s = S();
    if (!s.writer.idle()) return;
    st::Set ids;
    {
        std::lock_guard g(s.mutex);
        ids.swap(s.unwritten);
    }
    if (ids.empty()) return;
    s.writer.start([file = s.file, game = s.cfg.game, ids] {
        return st::update(file, [&](st::Local& l) {
            if (l.game.empty()) l.game = game;
            for (const auto& [id, at] : ids) l.dirty |= l.unlocked.emplace(id, at).second;
        });
    });
}
// a finished write: what the file holds now (the launcher may have added to it), then the next one
void written() {
    State& s = S();
    if (!s.writer.ready()) return;
    const st::Local l = s.writer.take();
    {
        std::lock_guard g(s.mutex);
        s.earned = st::merge(s.earned, l.unlocked);
    }
    write();
}

bool canSync() {
    State& s = S();
    return s.cfg.sync && s.client && st::canSync(*s.client);
}
void updateIdleState() {
    State& s = S();
    if (s.task.running()) return;
    if (!s.cfg.sync) s.state = SyncState::Off;
    else if (!s.client || !st::canSync(*s.client)) s.state = SyncState::SignedOut;
}

// (the platinum: every trophy that counts towards it earned)
void checkPlatinum() {
    State& s = S();
    std::vector<int> platinums;
    for (const auto& t : s.list)
        if (t.grade == Grade::Platinum) platinums.push_back(t.id);
    for (int p : platinums) {
        if (Unlocked(p)) continue;
        bool all = true, any = false;
        for (const auto& t : s.list)
            if (t.id != p && t.pid == p) {
                any = true;
                if (!Unlocked(t.id)) all = false;
            }
        if (any && all) Unlock(p);
    }
}
} // namespace

void Init(const Config& c) {
    State& s = S();
    s.cfg = c;
    s.set = st::gameSet(c.game);
    s.file = st::file(st::directory(c.userDir));
    loadSet();
    s.earned.clear();
    s.unwritten.clear();
    refreshEarned();
    detail::SetFonts(c.fonts);
    s.client = std::make_unique<shadownet::Client>(c.component.empty() ? c.game : c.component);
    s.init = true;
    s.state = SyncState::Off;
    updateIdleState();
    std::printf("trophies: %s, %d trophies%s, %d earned, file %s\n", c.game.c_str(), Count(), s.haveData ? "" : " (ids only: no installed set)",
                EarnedCount(), s.file.string().c_str());
    // (a platinum whose set was completed by a sync elsewhere, or before the platinum rule existed)
    checkPlatinum();
    SyncNow();   // the start's sync (queued unlocks of an offline session go up now)
}

void Shutdown() {
    State& s = S();
    detail::ReleaseUi();
    Flush();
    s.task.cancel();
    s.init = false;
}
bool Initialized() { return S().init; }

bool Unlock(int id) {
    State& s = S();
    if (!s.init || id < 0 || id >= 256) return false;
    if (s.set && id >= s.set->count) return false;
    {
        std::lock_guard g(s.mutex);
        if (s.earned.count(id)) return false;
    }
    return !UnlockAll({id}).empty();
}
std::vector<int> UnlockAll(const std::vector<int>& ids) {
    State& s = S();
    std::vector<int> added;
    if (!s.init) return added;
    const int64_t at = shadownet::now();
    {
        std::lock_guard g(s.mutex);
        for (int id : ids) {
            if (id < 0 || id >= (s.set ? s.set->count : 256) || !s.earned.emplace(id, at).second) continue;
            s.unwritten.emplace(id, at);
            added.push_back(id);
        }
    }
    if (added.empty()) return added;
    for (int id : added) {
        const Trophy* t = Find(id);
        std::printf("trophies: earned %d (%s)\n", id, t ? GradeName(t->grade) : "?");
        detail::QueuePopup(id);
    }
    std::fflush(stdout);
    checkPlatinum();
    return added;   // (Frame writes them, and the sync follows)
}
void Flush() {
    State& s = S();
    write();
    while (!s.writer.idle()) {
        while (s.writer.running()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        written();
    }
}
bool Unlocked(int id) {
    State& s = S();
    std::lock_guard g(s.mutex);
    return s.earned.count(id) != 0;
}
int64_t UnlockedAt(int id) {
    State& s = S();
    std::lock_guard g(s.mutex);
    auto it = s.earned.find(id);
    return it == s.earned.end() ? 0 : std::max<int64_t>(it->second, 1);
}
int Count() { return int(S().list.size()); }
int EarnedCount() {
    int n = 0;
    for (const auto& t : S().list) n += Unlocked(t.id) ? 1 : 0;
    return n;
}
const std::vector<Trophy>& List() { return S().list; }
const Trophy* Find(int id) {
    for (const auto& t : S().list)
        if (t.id == id) return &t;
    return nullptr;
}
bool HaveData() { return S().haveData; }
std::string Language() {
    const State& s = S();
    std::string l = s.cfg.language ? s.cfg.language() : std::string();
    return l.empty() ? "en" : l;
}
std::string Title() { return pick(S().title, Language()); }
std::string Name(const Trophy& t) { return pick(t.name, Language()); }
std::string Detail(const Trophy& t) { return pick(t.detail, Language()); }
const char* GradeName(Grade g) {
    switch (g) {
    case Grade::Platinum: return "platinum";
    case Grade::Gold: return "gold";
    case Grade::Silver: return "silver";
    default: return "bronze";
    }
}

SyncState Sync() { return S().state; }
namespace detail {
std::string SetIconFile() { return S().iconFile; }
}
std::string SyncMessage() { return S().message; }

void SyncNow() {
    State& s = S();
    if (!s.init) return;
    if (s.task.running()) {
        s.syncAgain = true;
        return;
    }
    if (!canSync()) {
        updateIdleState();
        return;
    }
    s.state = SyncState::Syncing;
    s.syncAgain = false;
    shadownet::Client* c = s.client.get();
    const auto file = s.file;
    const std::string game = s.cfg.game;
    s.task.start([c, file, game] { return st::sync(*c, file, game); });
}

void Frame(float dt) {
    State& s = S();
    if (!s.init) return;
    detail::PopupFrame(dt);
    if (s.writer.ready()) {
        written();
        if (s.writer.idle()) SyncNow();
    }
    write();
    if (s.task.ready()) {
        auto r = s.task.take();
        if (r.ok()) {
            const size_t before = s.earned.size();
            refreshEarned();
            s.state = st::load(s.file).dirty ? SyncState::Pending : SyncState::Synced;
            s.message.clear();
            std::printf("trophies: synced with ShadowNet (%zu earned, %zu from the account)\n", s.earned.size(),
                        s.earned.size() > before ? s.earned.size() - before : size_t(0));
            checkPlatinum();
        } else {
            s.state = r.error.code == "signed_out" ? SyncState::SignedOut : SyncState::Failed;
            s.message = r.error.message;
            std::printf("trophies: sync failed (%s); kept for the next try\n", r.error.code.c_str());
            s.retry = 180;   // (offline: again in a few minutes)
        }
        std::fflush(stdout);
        if (s.syncAgain) SyncNow();
    }
    if (s.state == SyncState::Failed || s.state == SyncState::Pending) {
        if ((s.retry -= dt) <= 0) {
            s.retry = 180;
            SyncNow();
        }
    }
}

// ---------------------------------------------------------------- tests
bool SelfTest(const std::filesystem::path& scratch) {
    bool ok = true;
    auto check = [&](bool c, const char* what) {
        if (!c) std::fprintf(stderr, "trophies selftest FAILED: %s\n", what), ok = false;
    };
    std::error_code ec;
    std::filesystem::remove_all(scratch, ec);
    // a small installed set: a platinum (id 0) and three that count towards it, one hidden
    const auto data = scratch / "install";
    std::filesystem::create_directories(data / "trophies", ec);
    json set = {{"version", 1}, {"npcommid", "NPWR03581_00"}, {"title", {{"default", "Set"}, {"fr", "Ensemble"}}}, {"trophies", json::array()}};
    set["trophies"].push_back({{"id", 0}, {"grade", "platinum"}, {"hidden", false}, {"pid", -1}, {"name", {{"default", "All"}}}});
    set["trophies"].push_back({{"id", 1}, {"grade", "bronze"}, {"hidden", false}, {"pid", 0}, {"name", {{"default", "One"}, {"pt-BR", "Um (BR)"}}}});
    set["trophies"].push_back({{"id", 2}, {"grade", "gold"}, {"hidden", true}, {"pid", 0}, {"name", {{"default", "Two"}, {"fr", "Deux"}}}});
    set["trophies"].push_back({{"id", 3}, {"grade", "silver"}, {"hidden", false}, {"pid", 0}, {"name", {{"en", "Three"}}}});
    std::ofstream(data / "trophies" / "trophies.json") << set.dump();
    std::string lang = "fr";
    Config c;
    c.game = "sly4";
    c.dataDir = data;
    c.userDir = scratch / "user";
    c.language = [&] { return lang; };
    c.sync = false;
    Init(c);
    check(HaveData() && Count() == 4 && EarnedCount() == 0, "the installed set");
    check(Title() == "Ensemble" && Name(*Find(2)) == "Deux" && Name(*Find(1)) == "One", "the language and its fallback");
    lang = "pt";
    check(Name(*Find(1)) == "Um (BR)", "a regional variant for the base language");
    lang = "de";
    check(Name(*Find(3)) == "Three", "en when the pack has no default");
    check(Unlock(1) && !Unlock(1) && Unlocked(1) && UnlockedAt(1) > 0, "unlock once");
    check(!Unlock(50) && !Unlock(-1), "ids outside the set");
    check(Unlock(2) && !Unlocked(0), "no platinum yet");
    check(Unlock(3) && Unlocked(0) && EarnedCount() == 4, "the platinum with the last one");
    Flush();
    const st::Local l = st::load(st::file(st::directory(c.userDir)));
    check(l.game == "sly4" && l.dirty && l.unlocked.size() == 4, "the local file");
    Shutdown();
    // the same user folder again: the progress is kept; without installed data the built-in size (ids only)
    std::filesystem::remove_all(data / "trophies", ec);
    Init(c);
    check(!HaveData() && Count() == 50 && EarnedCount() == 4 && Find(0)->grade == Grade::Platinum && Find(7)->pid == 0, "ids only");
    Shutdown();
    // the Hackpack: no platinum at all
    c.game = "hackpack";
    c.userDir = scratch / "hp";
    Init(c);
    for (int i = 0; i < 15; ++i) Unlock(i);
    check(EarnedCount() == 15 && Count() == 15 && !Unlock(15), "the Hackpack's 15");
    Shutdown();
    std::filesystem::remove_all(scratch, ec);
    detail::ClearPopups();
    std::printf("trophies selftest: %s\n", ok ? "ok" : "FAILED");
    return ok;
}

} // namespace ape::trophies
