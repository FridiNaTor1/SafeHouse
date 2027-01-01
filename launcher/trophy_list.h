#pragma once
// The trophies of every game as a launcher lists them (docs/TROPHIES.md; ui/trophies_view.h draws them in the launcher's
// window, platform/switch/launcher/shadownet.h on the Switch): per trophy game (Sly 1, 2 and 3, Bentley's Hackpack, Sly 4)
// the earned and locked trophies, from the game's local file (<user>/Saves/trophies.json, shadownet/trophies.h) when
// signed out, and the account's synced set when signed in: sync brings each game's file and the account together (union:
// the earliest unlock kept, nothing lost), and the game then also has the result offline. The sets of Sly 1, 2 and 3 come
// with the launcher (assets/trophies) and show whether the game is installed or not; the others' names, details and icons
// come from the game's install (installations/<game>/trophies/, converted from the user's own TROPHY.TRP); without them
// the trophies are listed by number.
#include <fstream>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "shadownet/tasks.h"
#include "shadownet/trophies.h"
#include "ape-common/trophies/sly_trophies.h"
#include "../platform/games.h"
#include "../platform/install.h"
#include "l10n.h"

namespace cane {

// Where a game's saves and settings are, and where it is installed.
struct GameFolders {
    std::function<fs::path(GameId)> user, install;
};

class TrophyList {
public:
    using json = shadownet::json;
    struct Trophy {
        int id = 0;
        std::string grade = "bronze", icon;
        bool hidden = false;
        int cell = -1;   // its place in a sheet of pictures (sly_trophies.h kSheetRow); -1: the icon is a file of its own
        std::map<std::string, std::string> name, detail;
    };
    struct GameData {
        const char* key;
        GameId id;
        bool installed = false, haveData = false, builtIn = false;
        std::string title;
        std::vector<Trophy> trophies;
        shadownet::trophies::Set earned;
        bool synced = false, pending = false;
    };

    TrophyList(GameFolders folders, shadownet::Client& client) : m_folders(std::move(folders)), m_client(client) {}

    // (re)read the installs and the local files; signed in: sync every game with the account on a worker
    void load(bool signedIn) {
        if (m_fixture) return;
        m_games.clear();
        for (const auto& g : shadownet::trophies::kGameSets) {
            if (!shown(g.game)) continue;
            GameData d{g.game, idOf(g.game)};
            readSet(d, g);
            readLocal(d);
            m_games.push_back(std::move(d));
        }
        if (signedIn && shadownet::trophies::canSync(m_client)) syncAll();
    }
    // after sign-in (the launcher's sync on sign-in) and when the tab opens signed in
    void syncAll() {
        if (m_fixture || m_task.running()) return;
        std::vector<std::pair<std::string, fs::path>> files;
        for (const auto& g : shadownet::trophies::kGameSets)
            if (shown(g.game)) files.push_back({g.game, fileOf(g.game)});
        m_syncing = true;
        m_task.start([this, files] {
            std::string error;
            for (const auto& [game, file] : files) {
                auto r = shadownet::trophies::sync(m_client, file, game);
                if (!r.ok() && error.empty()) error = r.error.code == "network" ? "network" : r.error.message;
            }
            return error;
        });
    }
    void poll() {
        if (!m_task.ready()) return;
        m_error = m_task.take();
        m_syncing = false;
        for (auto& d : m_games) readLocal(d);
    }

    const std::vector<GameData>& games() const { return m_games; }
    // What the page says of a game's trophies
    const char* stateText(const GameData& d, bool signedIn) const {
        return !d.installed && !d.builtIn       ? tr("Install the game to see its trophies.")
               : m_syncing                      ? tr("Syncing with your ShadowNet account…")
               : signedIn && d.synced && !d.pending ? tr("Synced with your ShadowNet account.")
               : signedIn ? tr("Saved on this device; syncs with your ShadowNet account when you are online.")
                          : tr("Saved on this device. Sign in to sync your trophies across devices.");
    }
    std::string errorText() const {
        return m_error == "network" ? tr("Cannot reach ShadowNet. Check your internet connection and try again.") : m_error.c_str();
    }
    static std::string pick(const std::map<std::string, std::string>& m, const std::string& lang) {
        if (m.empty()) return {};
        if (auto it = m.find(lang); it != m.end()) return it->second;
        const std::string base = lang.substr(0, lang.find('-'));
        if (auto it = m.find(base); it != m.end()) return it->second;
        for (const auto& [k, v] : m)
            if (k.rfind(base + "-", 0) == 0) return v;
        if (auto it = m.find("default"); it != m.end()) return it->second;
        if (auto it = m.find("en"); it != m.end()) return it->second;
        return m.begin()->second;
    }
    // the launcher's language in a set (Norwegian is "no" in the packs, "nb" in the sets that come with the launcher; the
    // packs have no Japanese / Korean: their default, English)
    static std::string trophyLanguage(const GameData& d) {
        const std::string c = l10n::current();
        return !d.builtIn && (c == "nb" || c == "nn") ? "no" : c;
    }
    static int earnedCount(const GameData& d) {
        int n = 0;
        for (const auto& t : d.trophies) n += d.earned.count(t.id) ? 1 : 0;
        return n;
    }
    static int gradeIndex(const std::string& g) { return g == "platinum" ? 3 : g == "gold" ? 2 : g == "silver" ? 1 : 0; }
    // (Sly 4 only with SAFEHOUSE_SLY4=1: platform/games.h sly4Open; its file stays as it is)
    static bool shown(const std::string& game) { return game != "sly4" || sly4Open(); }

protected:
    static GameId idOf(const std::string& game) {
        for (const auto& g : cane::games())
            if (game == g.key) return g.id;
        return GameId::Sly4;
    }
    fs::path fileOf(const std::string& game) const {
        return shadownet::trophies::file(shadownet::trophies::directory(m_folders.user(idOf(game))));
    }
    void readSet(GameData& d, const shadownet::trophies::GameSet& g) {
        const fs::path install = m_folders.install(d.id);
        std::error_code ec;
        d.installed = fs::is_regular_file(install / "installation.json", ec);
        d.title = game(d.id).title;
        d.trophies.clear();
        json j;
        const cane::trophies::Set set = cane::trophies::SetOf(d.key);
        d.builtIn = set.json != nullptr;
        if (d.builtIn) j = json::parse(set.json, set.json + set.jsonSize, nullptr, false);
        else if (std::ifstream f(install / "trophies" / "trophies.json", std::ios::binary); f) j = json::parse(f, nullptr, false);
        if (j.is_object() && j.value("npcommid", "") == g.npcommid && j.contains("trophies") && j["trophies"].is_array()) {
            for (const auto& e : j["trophies"]) {
                if (!e.is_object() || !e.contains("id")) continue;
                Trophy t;
                t.id = e.value("id", 0);
                t.grade = e.value("grade", "bronze");
                t.hidden = e.value("hidden", false);
                if (e.contains("icon") && e["icon"].is_string()) t.icon = utf8(install / "trophies" / fs::path(e["icon"].get<std::string>()));
                if (d.builtIn) {
                    t.icon = std::string("sheet:") + d.key;
                    t.cell = t.id;
                }
                for (const char* key : { "name", "detail" })
                    if (e.contains(key) && e[key].is_object())
                        for (const auto& [code, v] : e[key].items())
                            if (v.is_string()) (key[0] == 'n' ? t.name : t.detail)[code] = v.get<std::string>();
                d.trophies.push_back(std::move(t));
            }
            d.haveData = !d.trophies.empty();
        }
        if (!d.haveData)
            for (int i = 0; i < g.count; ++i) {
                Trophy t;
                t.id = i;
                t.grade = i == g.platinum ? "platinum" : "bronze";
                d.trophies.push_back(t);
            }
    }
    void readLocal(GameData& d) {
        const auto l = shadownet::trophies::load(fileOf(d.key));
        d.earned = l.unlocked;
        d.synced = l.syncedAt > 0;
        d.pending = l.dirty;
    }

    GameFolders m_folders;
    shadownet::Client& m_client;
    std::vector<GameData> m_games;
    shadownet::Task<std::string> m_task;
    bool m_syncing = false, m_fixture = false;
    std::string m_error;
};

} // namespace cane
