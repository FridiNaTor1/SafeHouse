// See debugmenu.h and notes/DEBUG.md. Sly 4's side of the shared debug menu (ape-common/world/debugmenu_core.*):
// its pages (Warps, Characters, Cheats, Noclip, Progress, Reset World), the lists from the installed data
// (Scripts/Sly4Levels.xmb: the levels and the actors; Scripts/Levels/*/Jobs/Episode*.xmb: the episodes, their jobs,
// costumes and spawn points; Scripts/Upgrades.xmb: the upgrades), the switches the game reads (game/debug.h) and the
// hooks the level game registers for what needs it (the character swap, teleports, goals).
#include "debugmenu.h"
#include "debug.h"
#include "data.h"
#include "game.h"
#include "job.h"
#include "level.h"
#include "localcoop.h"
#include "progress.h"
#include "save.h"

#include "audio/soundmgr.h"
#include "gui/string_table.h"
#include "mouse_input.h"
#include "name_hash.h"
#include "world/debugmenu_core.h"
#include "world/world.h"
#if SLY4_HACKPACK_GUEST
#include "minigames/hackpack_guest.h"
#endif

#include "platform.h"
#include "coop_menu.h"

#include <GLFW/glfw3.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace cane::sly4 {
namespace {
namespace core = ape::debugmenu;
using Rows = core::Rows;
using Page = core::Page;
using Item = core::Item;
std::string onOff(bool f) { return cane::debugmenu::strOnOff(f); }

enum PageKind {
    PK_Root, PK_Warps, PK_World, PK_Jobs, PK_Minigames, PK_MinigameKind, PK_Spawns, PK_Characters, PK_Ancestors,
    PK_Cheats, PK_Progress, PK_Upgrades, PK_UpgradesOf, PK_Costumes, PK_Episodes, PK_Coop, PK_CoopCharacter,
};

// ---------------------------------------------------------------- the game's data (read once, at the first use)
struct LevelDef {
    std::string name, path;   // "Japan Village", "Japan/Village"
    bool cooked = false;      // its combined scene is installed (the Dev/* test levels have none)
};
struct JobDef {
    std::string id, title, actor, level, spawn;   // "Japan_PhotoOp", "Photo Op", "Sly", "Japan Village", "SPAWN_SlyPhotoEnd"
};
struct EpisodeDef {
    std::string id, title, costume, hideout;      // "Japan", "Feudal Japan", "Sly_SamuraiArmor", "Japan Hideout"
    std::vector<std::string> levels;
    std::vector<JobDef> jobs;
};
struct UpgradeDef {
    std::string id, type, ability, title, job;   // "S_GLIDER", "Sly", "Glide", "Paraglider", "Paris_Prologue"
    int cost = 0;
};
struct WorldDef {
    std::string folder, title;                    // "Japan", "Feudal Japan"
    std::vector<int> levels;                      // into g.levels
    std::vector<int> episodes;                    // into g.episodes
};

struct Data {
    bool loaded = false;
    std::vector<LevelDef> levels;
    std::vector<WorldDef> worlds;                 // the registry's folders in its order (minigames, UI and Dev apart)
    std::vector<int> minigames, devLevels;
    std::vector<EpisodeDef> episodes;
    std::vector<UpgradeDef> upgrades;
    std::vector<std::string> actors;              // <Actors> in order, without repeats
};
Data g;

// the actors the Characters page shows first (the gang); the rest of <Actors> are the ancestors
const char* const kGang[] = {"Sly", "Bentley", "Murray", "CarmelitaFox"};
// the English names (the data has only the definition names)
const std::map<std::string, std::string> kActorNames = {
    {"Sly", "Sly Cooper"}, {"Bentley", "Bentley"}, {"Murray", "Murray"}, {"CarmelitaFox", "Carmelita Fox"},
    {"Rioichi", "Rioichi Cooper"}, {"KidCooper", "Tennessee Kid Cooper"}, {"SirGalleth", "Sir Galleth Cooper"},
    {"CavemanCooper", "Bob (Caveman Cooper)"}, {"Salim", "Salim al-Kupar"},
};
std::string actorName(const std::string& a) {
    const auto it = kActorNames.find(a);
    return it == kActorNames.end() ? a : it->second;
}

std::string squash(std::string s) {   // "Japan Fishing Caves" / "Japan FishingCaves" -> "japanfishingcaves"
    s.erase(std::remove_if(s.begin(), s.end(), [](unsigned char c) { return std::isspace(c); }), s.end());
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

struct State {
    bool on = false;
    GameApp* app = nullptr;
    // cheats and session unlocks (game/debug.h)
    bool invincible = false, noclip = false, items = false;
    bool allUpgrades = false, allCostumes = false, allEpisodes = false, maxCoins = false;
    std::set<std::string> upgrades;
    dbg::NoclipInput noclipIn;
    dbg::Hooks hooks;
    dbg::JobStarter jobStarter;
    std::string pendingCharacter;   // chosen before the level game could switch: applied once a hook comes
    // warps
    std::string warpLevel;
    std::string warpMinigame;   // a minigame level to play as a mission (its MiniGames job's goals)
    bool warpTitle = false;
    // the mouse in the GUI's space (the window's)
    ape::MouseState mouse;
    bool leftPrev = false, rightPrev = false;
};
State S;

std::string text(const char* key) {
    if (!key || !*key) return {};
    if (*key != '$' || !S.app) return key;
    const char* s = S.app->Strings().Find(ape::HashName(key + 1));
    return s ? s : std::string(key + 1);
}

std::string attr(const ape::XmbNode& n, const char* name) {
    const char* s = n.GetString(name);
    return s ? s : "";
}
std::string attrHash(const ape::XmbNode& n, uint32_t hash) {
    const char* s = n.GetString(hash);
    return s ? s : "";
}

// a costume's name from its definition: "Sly_SamuraiArmor" -> "Sly (Samurai Armor)", "SlyRobin" -> "Sly (Robin)"
std::string costumeName(const std::string& def) {
    std::string rest = def;
    for (const char* p : {"Sly_", "Sly"})
        if (rest.rfind(p, 0) == 0) {
            rest = rest.substr(std::strlen(p));
            break;
        }
    std::string words;
    for (size_t i = 0; i < rest.size(); ++i) {
        const char c = rest[i];
        if (c == '_') { words += ' '; continue; }
        if (i > 0 && std::isupper(static_cast<unsigned char>(c)) && rest[i - 1] != '_' && !std::isupper(static_cast<unsigned char>(rest[i - 1]))) words += ' ';
        words += c;
    }
    return words.empty() ? def : "Sly (" + words + ")";
}

void loadData() {
    if (g.loaded || !S.app) return;
    g.loaded = true;
    const Assets& archive = S.app->Archive();
    try {
        const auto registry = readXmb(archive, "Scripts/Sly4Levels.xmb");
        const auto root = registry.FindRoot("AssetBuilderConfig");
        std::map<std::string, int> worldIndex;
        for (auto l = root.FirstChild("Levels").FirstChild("Level"); l; l = l.NextSibling("Level")) {
            LevelDef d;
            d.name = attr(l, "Name"), d.path = attr(l, "path");
            if (d.path.empty()) continue;
            d.cooked = archive.contains("Levels/" + d.path + "/All_Combined.san.cooked");
            const int i = int(g.levels.size());
            g.levels.push_back(d);
            const std::string folder = d.path.substr(0, d.path.find('/'));
            if (folder == "UI") continue;
            if (folder == "MiniGames") { g.minigames.push_back(i); continue; }
            if (folder == "Dev") { g.devLevels.push_back(i); continue; }
            auto [it, fresh] = worldIndex.emplace(folder, int(g.worlds.size()));
            if (fresh) g.worlds.push_back(WorldDef{folder, folder, {}, {}});
            g.worlds[size_t(it->second)].levels.push_back(i);
        }
        for (auto a = root.FirstChild("Actors").FirstChild("Actor"); a; a = a.NextSibling("Actor")) {
            const std::string n = attr(a, "Name");
            if (!n.empty() && std::find(g.actors.begin(), g.actors.end(), n) == g.actors.end()) g.actors.push_back(n);
        }
        // the episodes (Scripts/Levels/<World>/Jobs/Episode*.xmb), matched to the worlds by their levels
        for (const WorldDef& w : std::vector<WorldDef>(g.worlds)) {
            for (const char* file : {"Episode", "EpisodePrologue", "EpisodeEpilogue"}) {
                const std::string member = "Scripts/Levels/" + w.folder + "/Jobs/" + file + ".xmb";
                if (!archive.contains(member)) continue;
                const auto doc = readXmb(archive, member);
                for (auto e = doc.FindRoot("Episode"); e; e = e.NextSibling("Episode")) {
                    EpisodeDef ep;
                    ep.id = attr(e, "iD"), ep.title = text(e.GetString("Name"));
                    ep.costume = attr(e, "DisguiseDef"), ep.hideout = attr(e, "LevelHideout");
                    for (auto l = e.FirstChild("Level"); l; l = l.NextSibling("Level")) ep.levels.push_back(attr(l, "Name"));
                    for (auto j = e.FirstChild("Job"); j; j = j.NextSibling("Job")) {
                        JobDef jd;
                        jd.id = attr(j, "iD"), jd.title = text(j.GetString("Name")), jd.actor = attr(j, "associatedDef");
                        jd.level = attrHash(j, 0x53b55808u);   // the job's level ("Japan Village")
                        jd.spawn = attrHash(j, 0x41299858u);   // its spawn point (SPAWN_SlyPhotoEnd)
                        if (jd.level.empty() && !ep.levels.empty()) jd.level = ep.levels.front();
                        ep.jobs.push_back(jd);
                    }
                    const int ei = int(g.episodes.size());
                    g.episodes.push_back(std::move(ep));
                    const std::string period = text(e.GetString(0x7cdba6ceu));   // ("1603 A.D.")
                    for (WorldDef& world : g.worlds)
                        if (world.folder == w.folder) {
                            world.episodes.push_back(ei);
                            if (world.title == world.folder && !period.empty()) world.title = world.folder + " (" + period + ")";
                        }
                }
            }
        }
        const auto up = readXmb(archive, "Scripts/Upgrades.xmb");
        for (auto u = up.FindRoot("Upgrades").FirstChild("Upgrade"); u; u = u.NextSibling("Upgrade")) {
            UpgradeDef d;
            d.id = attr(u, "iD"), d.type = attr(u, "Type"), d.ability = attr(u, "AbilityID");
            d.title = text(u.GetString("TitleID")), d.job = attrHash(u, 0xc87d4dfcu);
            int32_t cost = 0;
            if (const char* c = u.GetString("cost")) cost = std::atoi(c);
            else u.GetInt(ape::HashName("cost"), &cost, 0);
            d.cost = cost;
            g.upgrades.push_back(d);
        }
    } catch (const std::exception& error) {
        std::fprintf(stderr, "debug menu: the game's lists: %s\n", error.what());
    }
    // (the local split screen's choices: the gang, the ancestors, then the episodes' costumes of Sly)
    std::vector<coop::Character> list;
    for (const char* a : kGang) list.push_back({a, actorName(a)});
    for (const std::string& a : g.actors) list.push_back({a, actorName(a)});
    for (const EpisodeDef& e : g.episodes)
        if (!e.costume.empty()) list.push_back({e.costume, costumeName(e.costume)});
    coop::SetCharacters(std::move(list));
}

const LevelDef* levelByName(const std::string& name) {
    const std::string k = squash(name);
    for (const LevelDef& l : g.levels)
        if (squash(l.name) == k) return &l;
    return nullptr;
}

// a level warp's job: the one a new game runs there, else the first job set in that level (Japan Village: Japan_PhotoOp),
// else none (the level alone)
std::string jobForLevel(const std::string& path) {
    loadData();
    if (S.app && !DefaultJob(S.app->Archive(), path).empty()) return "default";
    const LevelDef* level = nullptr;
    for (const LevelDef& l : g.levels)
        if (l.path == path) level = &l;
    if (level)
        for (const EpisodeDef& e : g.episodes)
            for (const JobDef& j : e.jobs)
                if (squash(j.level) == squash(level->name)) return j.id;
    return "none";
}

// ---------------------------------------------------------------- the loaded level
LevelSession* level() { return S.app ? S.app->CurrentLevel() : nullptr; }
world::World* currentWorld() {
    LevelSession* l = level();
    return l && l->Loaded() ? &l->World() : nullptr;
}
std::string worldName() {
#if SLY4_HACKPACK_GUEST
    if (S.app && S.app->InMission()) return hackpack::guest::CurrentLevel();
#endif
    LevelSession* l = level();
    return l && l->Loaded() ? l->Name() : std::string();
}

struct SpawnPoint {
    std::string name;
    float pos[3];
};
// the level's spawn points: its scene's SPAWN_* / Spawn_* instances (the jobs' h_41299858 names them)
std::vector<SpawnPoint> spawnPoints() {
    std::vector<SpawnPoint> out;
    world::World* w = currentWorld();
    if (!w) return out;
    std::set<std::string> seen;
    for (const hp::Instance& in : w->Scene().instances) {
        const std::string k = squash(in.name.substr(0, 7));
        if (k.rfind("spawn", 0) != 0 || k == "spawner" || !seen.insert(in.name).second) continue;
        agl::Mat4 m;
        if (!w->PointWorld(in.name, &m)) continue;
        out.push_back({in.name, {m.at(0, 3), m.at(1, 3), m.at(2, 3)}});
    }
    // (the player's spawn points first, then by name)
    std::stable_sort(out.begin(), out.end(), [](const SpawnPoint& a, const SpawnPoint& b) {
        const bool pa = squash(a.name).find("player") != std::string::npos, pb = squash(b.name).find("player") != std::string::npos;
        if (pa != pb) return pa;
        return squash(a.name) < squash(b.name);
    });
    return out;
}

// ---------------------------------------------------------------- actions
const char* kNeedsPlayer = "needs player code";

void requestLevel(const std::string& path) {
    S.warpLevel = path, S.warpTitle = false;
    core::CameraOff();
    core::Close();
}

void goSpawn(const SpawnPoint& sp) {
    float pos[3] = {sp.pos[0], sp.pos[1], sp.pos[2]};
    if (S.hooks.teleport && S.hooks.teleport(pos)) {
        core::Status("teleported to " + sp.name);
        core::Close();
        return;
    }
    // (no player yet: the free camera goes there, at eye height)
    pos[1] += 1.7f;
    core::Camera().PlaceFree(pos);
    core::ShowNote("Free Camera: " + sp.name);
    core::Close();
}

// (the local split screen) another player's menu: its own character (game/localcoop.h); the level reloads when it lacks it
bool switchCoopCharacter(int seat, const std::string& actor) {
    coop::SetCharacterOf(seat, actor);
    coop::NotePick(seat, actor);
    const bool reload = S.hooks.coopReload && S.hooks.coopReload();
    core::Status(coop::CharacterName(actor.empty() ? std::string() : actor) + " for " + cane::coop::playerName(seat) +
                 (reload ? " (the level reloads at the last checkpoint with them)" : ""));
    core::Close();
    return true;
}

bool switchCharacter(const std::string& actor) {
    if (coop::MenuOwner() > 0) return switchCoopCharacter(coop::MenuOwner(), actor);
    if (!S.hooks.switchCharacter) {
        S.pendingCharacter = actor;
        core::Status(actorName(actor) + ": " + kNeedsPlayer + " (kept: switched once the level's player can)");
        return false;
    }
    std::string why;
    if (!S.hooks.switchCharacter(actor, &why)) {
        core::Status(actorName(actor) + ": " + (why.empty() ? std::string("could not switch here") : why));
        return false;
    }
    S.pendingCharacter.clear();
    core::Status(why.empty() ? "playing " + actorName(actor) : why);
    core::Close();
    return true;
}

void hookAction(const std::function<bool()>& fn, const std::string& done, const std::string& failed) {
    if (!fn) return core::Status(std::string(kNeedsPlayer));
    const bool ok = fn();
    core::Status(ok ? done : failed);
    if (ok) core::Close();
}

// ---------------------------------------------------------------- the pages
std::string currentCharacter() {
    if (coop::MenuOwner() > 0) return coop::CharacterOf(coop::MenuOwner());   // (another player's menu: its character)
    return S.hooks.currentCharacter ? S.hooks.currentCharacter() : std::string();
}

void characterRow(Rows& rows, const std::string& actor) {
    const bool current = currentCharacter() == actor;
    std::string value = current ? "(playing)" : !S.hooks.switchCharacter ? kNeedsPlayer : "";
    if (S.pendingCharacter == actor) value = "(chosen: waits for the player code)";
    rows.item(actorName(actor), [actor] { switchCharacter(actor); }, value);
}

void pageRows(const Page& page, Rows& rows, std::string* title) {
    loadData();
    const dbg::Hooks& h = S.hooks;
    switch (PageKind(page.kind)) {
    case PK_Root: {
        *title = "Sly Cooper: Thieves in Time PC Port (in development)";
        const std::string wn = worldName();
        rows.item("Warps...", [] { core::Push(PK_Warps); }, wn.empty() ? std::string("-") : wn);
        const std::string cur = currentCharacter();
        rows.item("Characters...", [] { core::Push(PK_Characters); },
                  !cur.empty() ? actorName(cur) : h.switchCharacter ? std::string() : std::string(kNeedsPlayer));
        rows.item("Co-Op...", [] { core::Push(PK_Coop); }, cane::coop::playersText(coop::Players()) +
                  (coop::MenuOwner() > 0 ? "  (" + cane::coop::playerName(coop::MenuOwner()) + "'s menu)" : std::string()));
        rows.item("Cheats...", [] { core::Push(PK_Cheats); });
        rows.item("Noclip", [] {
            S.noclip = !S.noclip;
            core::Status(std::string("noclip: ") + onOff(S.noclip) + (S.hooks.teleport ? "" : std::string(" (") + kNeedsPlayer + ")"));
            if (S.noclip) core::Close();
        }, onOff(S.noclip));
        rows.item("Progress...", [] { core::Push(PK_Progress); });
        core::RowSpeed(rows);
        core::RowFreeCam(rows);
        core::RowDisplay(rows);
        core::RowRender(rows);
        LevelSession* l = level();
        const std::string path = l && l->Loaded() ? l->RegistryPath() : std::string();
        Item* it = rows.item("Reset World", [path] {
            if (path == frontendLevelPath) S.warpTitle = true, core::Close();
            else requestLevel(path);
            core::Status("reset: " + path + " again");
        }, path.empty() ? std::string("(no level)") : path);
        it->fDim = path.empty();
        core::RowClose(rows);
        return;
    }
    case PK_Warps: {
        *title = "Warps";
        rows.item("Title Screen (front end)", [] {
            S.warpTitle = true, S.warpLevel.clear();
            core::CameraOff();
            core::Close();
            core::Status("warp: the title");
        });
        const size_t spawns = spawnPoints().size();
        Item* it = rows.item("Spawn Points (this level)...", [] { core::Push(PK_Spawns); },
                             std::to_string(spawns) + (h.teleport ? "" : "  (free camera: no player yet)"));
        it->fDim = spawns == 0;
        for (size_t i = 0; i < g.worlds.size(); ++i)
            rows.item(g.worlds[i].title + "...", [i] { core::Push(PK_World, int(i)); },
                      std::to_string(g.worlds[i].levels.size()) + " levels");
        rows.item("Minigames...", [] { core::Push(PK_Minigames); }, std::to_string(g.minigames.size()) + " levels");
        if (g.levels.empty()) rows.dim("(no levels in the installation's Scripts/Sly4Levels.xmb)");
        return;
    }
    case PK_World: {
        if (page.arg < 0 || page.arg >= int(g.worlds.size())) return;
        const WorldDef& w = g.worlds[size_t(page.arg)];
        *title = "Warps: " + w.title;
        size_t jobs = 0;
        for (int e : w.episodes) jobs += g.episodes[size_t(e)].jobs.size();
        if (jobs) rows.item("Jobs...", [arg = page.arg] { core::Push(PK_Jobs, arg); }, std::to_string(jobs) + (S.jobStarter ? "" : "  (needs job code)"));
        const std::string cur = level() && level()->Loaded() ? level()->RegistryPath() : std::string();
        for (int i : w.levels) {
            const LevelDef& l = g.levels[size_t(i)];
            const std::string path = l.path;
            Item* it = rows.item(l.name, [path] { requestLevel(path); core::Status("warp: " + path); },
                                 path == cur ? "(current)" : l.cooked ? "" : "(not installed)");
            it->fDim = !l.cooked;
            if (!l.cooked) it->pfn = nullptr;
        }
        return;
    }
    case PK_Jobs: {
        if (page.arg < 0 || page.arg >= int(g.worlds.size())) return;
        const WorldDef& w = g.worlds[size_t(page.arg)];
        *title = "Jobs: " + w.title;
        for (int e : w.episodes) {
            const EpisodeDef& ep = g.episodes[size_t(e)];
            if (w.episodes.size() > 1) rows.dim(ep.title);
            for (const JobDef& j : ep.jobs) {
                const LevelDef* l = levelByName(j.level);
                const std::string path = l ? l->path : std::string(), id = j.id;
                Item* it = rows.item(j.title, [path, id] {
                    if (!S.jobStarter) return core::Status(id + ": needs job code");
                    S.warpLevel.clear();
                    core::CameraOff();
                    core::Close();
                    core::Status(S.jobStarter(path, id) ? "warp: " + id : id + ": could not start");
                }, actorName(j.actor) + ", " + (l ? l->name : j.level) + (S.jobStarter ? "" : "  (needs job code)"));
                it->fDim = !S.jobStarter || !l;
            }
        }
        return;
    }
    case PK_Minigames:
        *title = "Warps: Minigames";
        rows.item("System Cracker...", [] { core::Push(PK_MinigameKind, 0); });
        rows.item("Spark Runner...", [] { core::Push(PK_MinigameKind, 1); });
        rows.item("Alter Ego...", [] { core::Push(PK_MinigameKind, 2); });
        return;
    case PK_MinigameKind: {
        static const char* const kKinds[] = {"System Cracker", "Spark Runner", "Alter Ego"};
        const int k = std::clamp(page.arg, 0, 2);
        *title = std::string("Warps: ") + kKinds[k];
        for (int i : g.minigames) {
            const LevelDef& l = g.levels[size_t(i)];
            if (l.name.rfind(kKinds[k], 0) != 0) continue;
            const std::string path = l.path;
            // (played as a mission on the shared Hackpack engine with the goals of the job that plays the level; won or
            // left, back to the level before)
            const std::string name = l.name;
            // (the MiniGames episode's Multi jobs, Minigame_SystemCracker09Multi / AlterEgo06Multi / 07Multi: their levels
            // have two LevelParams <Player>s; the second player takes seat 2 with the first press of another device)
            const bool two = name.size() > 5 && name.compare(name.size() - 5, 5, "Multi") == 0;
            Item* it = rows.item(l.name, [name] {
                S.warpMinigame = name;
                core::CameraOff();
                core::Close();
                core::Status("minigame: " + name);
            }, !l.cooked ? "(not installed)" : two ? "2 players" : "");
            it->fDim = !l.cooked;
            if (!l.cooked) it->pfn = nullptr;
        }
        return;
    }
    case PK_Spawns: {
        *title = "Spawn Points: " + worldName();
        const std::vector<SpawnPoint> sp = spawnPoints();
        for (const SpawnPoint& p : sp) {
            char b[96];
            std::snprintf(b, sizeof b, "%.1f %.1f %.1f", p.pos[0], p.pos[1], p.pos[2]);
            rows.item(p.name, [p] { goSpawn(p); }, b);
        }
        if (sp.empty()) rows.dim("(no spawn points in this level)");
        return;
    }
    case PK_Characters: {
        *title = "Characters";
        for (const char* a : kGang) characterRow(rows, a);
        size_t ancestors = 0;
        for (const std::string& a : g.actors) ancestors += std::find_if(std::begin(kGang), std::end(kGang), [&](const char* x) { return a == x; }) == std::end(kGang);
        rows.item("Ancestors...", [] { core::Push(PK_Ancestors); }, std::to_string(ancestors));
        if (!h.switchCharacter) rows.dim("  The swap waits for the level's player code");
        return;
    }
    case PK_Coop: {
        *title = coop::MenuOwner() > 0 ? "Co-Op (" + cane::coop::playerName(coop::MenuOwner()) + ")" : std::string("Co-Op");
        cane::coop::MenuHooks mh;
        mh.psettings = &coop::Settings();
        mh.setPlayers = [](int n) {
            coop::SetPlayers(n);
            // the seats' remembered characters come in with the count: one the level lacks (or whose clips it
            // did not stream) reloads it, as a character picked on the page does
            if (S.hooks.coopReload && S.hooks.coopReload()) core::Status("the level reloads at the last checkpoint with the players' characters");
        };
        mh.seatText = [](int i) { return coop::SeatText(i); };
        mh.inWorld = [](int i) { return S.hooks.coopInWorld && S.hooks.coopInWorld(i); };
        const std::vector<coop::Character>& chars = coop::Characters();
        mh.ccharacters = int(chars.size());
        mh.characterName = [](int k) {
            const auto& c = coop::Characters();
            return k >= 0 && k < int(c.size()) ? c[size_t(k)].name : std::string("?");
        };
        mh.setCharacter = [](int i, int k) {
            const auto& c = coop::Characters();
            if (k < 0 || k >= int(c.size())) return;
            coop::Settings().acharacter[size_t(i)] = k;
            coop::SetCharacterOf(i, c[size_t(k)].def);
            if (S.hooks.coopReload && S.hooks.coopReload()) core::Status(c[size_t(k)].name + ": the level reloads at the last checkpoint with them");
        };
        mh.teleportTo = [](int to) {
            const int from = coop::MenuOwner();
            const bool ok = S.hooks.coopTeleport && S.hooks.coopTeleport(from, to);
            core::Status(ok ? cane::coop::playerName(from) + " to " + cane::coop::playerName(to) : std::string("no such player in the level"));
            if (ok) core::Close();
        };
        mh.iplayerSelf = coop::MenuOwner();
        mh.save = [] { coop::SaveSettings(); };
        mh.status = [](const std::string& t) { core::Status(t); };
        // (each player's character index as the page shows it)
        for (int i = 1; i < cane::coop::kMaxPlayers; ++i) {
            int k = 0;
            for (size_t c = 1; c < chars.size(); ++c)
                if (chars[c].def == coop::CharacterOf(i)) k = int(c);
            coop::Settings().acharacter[size_t(i)] = k;
        }
        for (Item& it : cane::coop::menuRows(mh)) rows.items.push_back(std::move(it));
        if (coop::On())
            for (int i = 1; i < coop::Players(); ++i)
                rows.item(cane::coop::playerName(i) + " Character...", [i] { core::Push(PK_CoopCharacter, i); },
                          coop::CharacterName(coop::CharacterOf(i)));
        // the characters every level loads for the split screen (localcoop.h Preload)
        rows.item("Preload Characters", [] {
            const coop::Preload p = coop::PreloadPolicy();
            coop::SetPreloadPolicy(p == coop::Preload::All ? coop::Preload::Episode : p == coop::Preload::Episode ? coop::Preload::Chosen : coop::Preload::All);
            core::Status(std::string("preload: ") + coop::PreloadName(coop::PreloadPolicy()) + " (from the next level load)");
        }, coop::PreloadPolicy() == coop::Preload::All ? "All Characters" : coop::PreloadPolicy() == coop::Preload::Episode ? "This Episode's" : "Chosen Only");
        rows.dim("  Another player opens this menu for themselves with R1 + Select on their controller");
        return;
    }
    case PK_CoopCharacter: {
        const int seat = page.arg;
        *title = cane::coop::playerName(seat) + ": Character";
        for (const coop::Character& c : coop::Characters()) {
            const std::string def = c.def;
            rows.item(c.name, [seat, def] { switchCoopCharacter(seat, def); }, coop::CharacterOf(seat) == def ? "(chosen)" : "");
        }
        return;
    }
    case PK_Ancestors:
        *title = "Characters: Ancestors";
        for (const std::string& a : g.actors)
            if (std::find_if(std::begin(kGang), std::end(kGang), [&](const char* x) { return a == x; }) == std::end(kGang)) characterRow(rows, a);
        return;
    case PK_Cheats: {
        *title = "Cheats";
        rows.item("Invincible (no damage, no death)", [] { S.invincible = !S.invincible; }, onOff(S.invincible));
        rows.item("Noclip (fly through walls)", [] { S.noclip = !S.noclip; }, onOff(S.noclip));
        rows.item("Infinite Items (gadget power, ammo)", [] { S.items = !S.items; }, onOff(S.items));
        Item* it = rows.item("Teleport to the Free Camera", [] {
            const auto* pose = core::Camera().FreePose();
            if (!S.hooks.teleport) return core::Status(kNeedsPlayer);
            if (!pose) return core::Status("teleport: turn the free camera on (F1) and fly there first");
            const float pos[3] = {pose->pos[0], pose->pos[1], pose->pos[2]};
            if (S.hooks.teleport(pos)) core::SetFreeCam(false), core::Status("teleported to the free camera"), core::Close();
            else core::Status("teleport: refused");
        }, h.teleport ? "(F1, fly, then this)" : kNeedsPlayer);
        it->fDim = !h.teleport;
        it = rows.item("Teleport to the Objective", [] {
            float pos[3];
            if (!S.hooks.teleport || !S.hooks.objectivePosition) return core::Status(kNeedsPlayer);
            if (!S.hooks.objectivePosition(pos)) return core::Status("teleport: the objective has no place");
            if (S.hooks.teleport(pos)) core::Status("teleported to the objective"), core::Close();
        }, h.objective ? h.objective() : h.objectivePosition ? "" : kNeedsPlayer);
        it->fDim = !h.teleport || !h.objectivePosition;
        it = rows.item("Skip Cutscene", [] { hookAction(S.hooks.skipCutscene, "cutscene skipped", "no cutscene playing"); },
                       h.skipCutscene ? "" : "needs job code");
        it->fDim = !h.skipCutscene;
        it = rows.item("Complete Objective", [] { hookAction(S.hooks.completeObjective, "objective done", "no active objective"); },
                       h.objective ? h.objective() : h.completeObjective ? "" : "needs job code");
        it->fDim = !h.completeObjective;
        it = rows.item("Complete Job (every remaining goal)", [] { hookAction(S.hooks.completeJob, "job done", "no job running"); },
                       h.completeJob ? "" : "needs job code");
        it->fDim = !h.completeJob;
        it = rows.item("Refill Health and Items", [] { hookAction(S.hooks.refill, "health and items refilled", "nothing to refill"); },
                       h.refill ? "" : kNeedsPlayer);
        it->fDim = !h.refill;
        core::RowSpeed(rows);
        return;
    }
    case PK_Progress: {
        *title = "Progress (this session; [save]: the save slot)";
        rows.item("Unlock Every Upgrade (gadgets)", [] {
            S.allUpgrades = !S.allUpgrades;
            core::Status(std::string("every upgrade owned this session: ") + onOff(S.allUpgrades));
        }, onOff(S.allUpgrades) + "  (" + std::to_string(g.upgrades.size()) + ")");
        rows.item("Upgrades...", [] { core::Push(PK_Upgrades); }, std::to_string(S.upgrades.size()) + " picked");
        rows.item("Unlock Every Costume", [] { S.allCostumes = !S.allCostumes; }, onOff(S.allCostumes));
        rows.item("Costumes...", [] { core::Push(PK_Costumes); });
        rows.item("Unlock Every Episode and Job", [] { S.allEpisodes = !S.allEpisodes; }, onOff(S.allEpisodes));
        rows.item("Episodes...", [] { core::Push(PK_Episodes); }, std::to_string(g.episodes.size()));
        rows.item("Max Coins", [] { S.maxCoins = !S.maxCoins; }, onOff(S.maxCoins));
        // (the save's variants: they change the game in progress and save it at once; game/progress.h, game/save.h)
        const bool game = progress::Loaded() && save::CurrentSlot() >= 0;
        auto saveRow = [&](const char* label, void (*apply)(), const char* done) {
            Item* it = rows.item(label, [apply, done] {
                if (!progress::Loaded() || save::CurrentSlot() < 0) return core::Status("no game in progress (New Game or Load Game)");
                apply();
                if (S.app) S.app->RequestAutosave("debug menu", true);
                core::Status(std::string(done) + ": saved in " + save::SlotName(save::CurrentSlot()));
            }, game ? "" : "no game loaded", true);
            it->fDim = !game;
        };
        saveRow("Unlock Every Upgrade", [] { progress::UnlockEveryUpgrade(); }, "every upgrade bought");
        saveRow("Unlock Every Costume", [] { progress::UnlockEveryCostume(); }, "every costume unlocked");
        saveRow("Unlock Every Episode", [] { progress::UnlockEveryEpisode(); }, "every episode open, every job available");
        saveRow("Max Coins", [] { progress::MaxCoins(); }, "coins at the maximum");
        saveRow("Reset Progress (a new game)", [] { progress::NewGame(); }, "progress reset");
        saveRow("Save Now", [] {}, "saved");
        if (game) {
            const progress::State& st = progress::Current();
            const progress::Completion c = progress::Percentages(st);
            char line[160];
            std::snprintf(line, sizeof line, "  %s: %d coins, %d%% complete, job %s", save::SlotName(save::CurrentSlot()).c_str(),
                          progress::Coins(), int(c.game), st.job.empty() ? "-" : st.job.c_str());
            rows.dim(line);
            if (!st.goal.empty()) rows.dim("  resumes at \"" + st.goal + "\"");
        } else {
            rows.dim("  No game in progress: New Game or Load Game, then the [save] rows");
        }
        return;
    }
    case PK_Upgrades:
        *title = "Upgrades (by character)";
        for (const char* t : {"Sly", "Bentley", "Murray", "CarmelitaFox"}) {
            size_t n = 0, on = 0;
            for (const UpgradeDef& u : g.upgrades)
                if (u.type == t) ++n, on += S.allUpgrades || S.upgrades.count(u.id);
            const std::string type = t;
            rows.item(actorName(t) + "...", [type] {
                for (size_t i = 0; i < std::size(kGang); ++i)
                    if (type == kGang[i]) core::Push(PK_UpgradesOf, int(i));
            }, std::to_string(on) + " / " + std::to_string(n));
        }
        return;
    case PK_UpgradesOf: {
        const std::string type = kGang[std::clamp(page.arg, 0, int(std::size(kGang)) - 1)];
        *title = "Upgrades: " + actorName(type);
        for (const UpgradeDef& u : g.upgrades) {
            if (u.type != type) continue;
            const std::string id = u.id;
            rows.item(u.title.empty() ? u.id : u.title, [id] {
                if (!S.upgrades.erase(id)) S.upgrades.insert(id);
            }, onOff(S.allUpgrades || S.upgrades.count(id)) + "  " + u.ability + ", " + std::to_string(u.cost) + " coins" +
                   (progress::Loaded() && (progress::Current().upgrades[id] & progress::UpgradeBought) ? ", bought [save]" : ""));
        }
        return;
    }
    case PK_Costumes:
        *title = "Costumes (the episodes' disguises)";
        for (const EpisodeDef& e : g.episodes)
            if (!e.costume.empty()) rows.item(e.costume, nullptr, e.title + (S.allCostumes ? "  On" : ""))->fDim = !S.allCostumes;
        rows.dim("  The costume code reads Unlock Every Costume (Progress)");
        return;
    case PK_Episodes:
        *title = "Episodes";
        for (const EpisodeDef& e : g.episodes) {
            // (the save's state when a game is in progress: open / complete and the jobs done)
            std::string state = S.allEpisodes ? "  open" : "";
            if (progress::Loaded()) {
                int done = 0;
                for (const JobDef& j : e.jobs) done += progress::Job(j.id) == progress::JobState::Complete;
                const progress::EpisodeState es = progress::Episode(e.id);
                state = es == progress::EpisodeState::Complete ? "  complete" : es == progress::EpisodeState::Open ? "  open" : "  locked";
                state += " (" + std::to_string(done) + " done)";
            }
            rows.item(e.title, nullptr, std::to_string(e.jobs.size()) + " jobs" + (e.hideout.empty() ? "" : ", " + e.hideout) + state)
                ->fDim = !S.allEpisodes && progress::Episode(e.id) == progress::EpisodeState::Locked;
        }
        rows.dim("  Unlock Every Episode and Job (Progress) opens them all");
        return;
    }
}

// ---------------------------------------------------------------- Sly 4's side of the shared menu
class Sly4Debug final : public core::Game {
public:
    void PageRows(const Page& page, Rows& rows, std::string* title) override { pageRows(page, rows, title); }
    // the title and later (the startup cards and the movie run their own sounds' pause)
    bool CanOpen() override {
        if (!S.app) return false;
        const Phase p = S.app->CurrentPhase();
        return p != Phase::StartupCards && p != Phase::StartupMovie && p != Phase::LoadLevel && p != Phase::Unload;
    }
    std::string WorldName() override { return worldName(); }
    void ReadoutLines(std::vector<std::string>& lines) override {
        char b[256];
#if SLY4_HACKPACK_GUEST
        // a hacking mission: its minigame level, the job's goal in it, the ship / ball / Bentley (the level's lines)
        hackpack::guest::DebugInfo mi;
        if (S.app && S.app->InMission() && hackpack::guest::Debug(mi)) {
            std::snprintf(b, sizeof b, "level %s (%s)   %s %s   phase %d   frame %d", mi.level.empty() ? "-" : mi.level.c_str(),
                          mi.path.empty() ? "-" : mi.path.c_str(), mi.game.c_str(), mi.mode.empty() ? "-" : mi.mode.c_str(),
                          int(S.app->CurrentPhase()), S.app->Frame());
            lines.push_back(b);
            if (mi.hasPos) {
                std::string s = "player " + (mi.player.empty() ? std::string("-") : mi.player);
                std::snprintf(b, sizeof b, "   pos %.2f %.2f %.2f", mi.pos[0], mi.pos[1], mi.pos[2]);
                s += b;
                if (mi.health >= 0) std::snprintf(b, sizeof b, "   health %.0f / %.0f", mi.health, mi.maxHealth), s += b;
                if (mi.timeLeft >= 0) std::snprintf(b, sizeof b, "   time %.1f", mi.timeLeft), s += b;
                std::snprintf(b, sizeof b, "   score %d%s", mi.score, S.invincible ? "   invincible" : "");
                lines.push_back(s + b);
            }
            if (!mi.goal.empty()) lines.push_back("goal " + mi.goal);
            return;
        }
#endif
        LevelSession* l = level();
        std::snprintf(b, sizeof b, "level %s (%s)   phase %d   frame %d", l && l->Loaded() ? l->Name().c_str() : "-",
                      l && l->Loaded() ? l->RegistryPath().c_str() : "-", S.app ? int(S.app->CurrentPhase()) : 0, S.app ? S.app->Frame() : 0);
        lines.push_back(b);
        float pos[3];
        if (S.hooks.playerPosition && S.hooks.playerPosition(pos)) {
            const std::string c = currentCharacter();
            std::snprintf(b, sizeof b, "player %s   pos %.2f %.2f %.2f%s", c.empty() ? "-" : c.c_str(), pos[0], pos[1], pos[2],
                          S.invincible ? "   invincible" : "");
            lines.push_back(b);
        }
        if (S.hooks.objective) {
            const std::string o = S.hooks.objective();
            if (!o.empty()) lines.push_back("goal " + o);
        }
    }
    bool CameraWorld(agl::Mat4* out) override {
#if SLY4_HACKPACK_GUEST
        hackpack::guest::DebugInfo mi;
        if (S.app && S.app->InMission() && hackpack::guest::Debug(mi)) {
            if (!mi.hasCamera) return false;
            out->m = mi.camera;
            return true;
        }
#endif
        world::World* w = currentWorld();
        if (!w) return false;
        *out = w->Camera().world;
        return true;
    }
    std::string CameraSuffix() override { return S.noclip ? "   noclip" : ""; }
    bool FollowTarget(float pos[3]) override {
#if SLY4_HACKPACK_GUEST
        hackpack::guest::DebugInfo mi;
        if (S.app && S.app->InMission() && hackpack::guest::Debug(mi)) {
            if (!mi.hasPos) return false;
            std::copy(mi.pos, mi.pos + 3, pos);
            return true;
        }
#endif
        return S.hooks.playerPosition && S.hooks.playerPosition(pos);
    }
    void ApplyCheats(const std::string& s) override {
        auto has = [&](const char* n) { return s.find(n) != std::string::npos; };
        S.invincible = has("invincible"), S.noclip = has("noclip"), S.items = has("items");
        S.allUpgrades = has("upgrades"), S.allCostumes = has("costumes"), S.allEpisodes = has("episodes"), S.maxCoins = has("coins");
    }
    // TARGET a registry path ("Japan/Village"), "title", "spawnN" (the level's spawn point N), "char:ACTOR", "skip",
    // "complete" (the objective), "job:LEVELPATH@JOBID", "minigame:LEVEL" (a minigame level's mission: "Alter Ego06b")
    void TestWarp(const std::string& target) override {
        if (target == "title") S.warpTitle = true;
        else if (target.rfind("spawn", 0) == 0) {
            const std::vector<SpawnPoint> sp = spawnPoints();
            const size_t i = size_t(std::max(0, std::atoi(target.c_str() + 5)));
            if (i < sp.size()) goSpawn(sp[i]);
        } else if (target.rfind("char:", 0) == 0) switchCharacter(target.substr(5));
        else if (target.rfind("coopchar", 0) == 0 && target.find(':') != std::string::npos)   // coopcharSEAT:DEF, as the Co-Op page
            switchCoopCharacter(std::atoi(target.c_str() + 8), target.substr(target.find(':') + 1));
        else if (target == "skip") hookAction(S.hooks.skipCutscene, "cutscene skipped", "no cutscene playing");
        else if (target == "complete") hookAction(S.hooks.completeObjective, "objective done", "no active objective");
        else if (target.rfind("minigame:", 0) == 0) S.warpMinigame = target.substr(9);
        else if (target.rfind("job:", 0) == 0) {
            const std::string spec = target.substr(4);   // job:LEVELPATH@JOBID
            const size_t at = spec.find('@');
            if (S.jobStarter && at != std::string::npos) S.jobStarter(spec.substr(0, at), spec.substr(at + 1));
        }
        else requestLevel(target);
    }
    void FrameBegin(float) override {
        if (!S.app) return;
        if (!S.warpMinigame.empty()) {
            const std::string level = std::exchange(S.warpMinigame, {});
            std::string job = "Minigame_" + level;   // (an arcade job: back to this level when it ends)
            job.erase(std::remove(job.begin(), job.end(), ' '), job.end());
            S.app->RequestMission({level, {}, {}, {}, job, {}});
            S.app->Trace("debug menu: minigame %s", level.c_str());
        } else if (S.warpTitle) {
            S.warpTitle = false;
            S.app->RequestFrontend();
            S.app->Trace("debug menu: warp to the title");
        } else if (!S.warpLevel.empty()) {
            const std::string path = std::exchange(S.warpLevel, {});
            S.app->RequestLevel(path, jobForLevel(path));
            S.app->Trace("debug menu: warp");
        }
        // a character chosen before the level's player could switch
        if (!S.pendingCharacter.empty() && S.hooks.switchCharacter) {
            std::string why;
            if (S.hooks.switchCharacter(S.pendingCharacter, &why)) core::ShowNote("Playing " + actorName(S.pendingCharacter));
            S.pendingCharacter.clear();
        }
        // the free / frozen view on whichever world draws (the front end's or the level's; idempotent)
        if (world::World* w = currentWorld()) w->SetViewHook(core::ViewHook);
    }
    void PauseSounds(bool paused) override {
        if (paused) ape::audio::PauseGroups(0xffffffffu);
        else ape::audio::ContinueGroups(0xffffffffu);
    }
    void FilterGameInput(const ape::PadState& raw, ape::PadState& p, bool shift, bool ctrl) override {
        // the noclip's flight input (the raw pad; the keyboard: its bindings' stick, E / Q up / down, Shift / Ctrl)
        auto ax = [](uint8_t v) { return std::abs(int(v) - 128) < 24 ? 0.0f : (float(v) - 128.0f) / 127.0f; };
        dbg::NoclipInput& n = S.noclipIn;
        n.x = ax(raw.lx), n.y = -ax(raw.ly);
        n.up = ((raw.buttons & ape::Pad_R2) || core::Key(GLFW_KEY_E) ? 1.0f : 0.0f) - ((raw.buttons & ape::Pad_L2) || core::Key(GLFW_KEY_Q) ? 1.0f : 0.0f);
        n.speed = (raw.buttons & ape::Pad_R1) || shift ? 4.0f : (raw.buttons & ape::Pad_L1) || ctrl ? 0.25f : 1.0f;
        if (S.noclip && S.hooks.teleport) {   // (the flight's buttons are not the game's while it flies)
            const uint32_t mine = ape::Pad_L1 | ape::Pad_R1 | ape::Pad_L2 | ape::Pad_R2;
            p.buttons &= ~mine, p.pressed &= ~mine;
        }
    }
    bool LastWasGamepad() override { return ape::debugmenu::RawPad().connected && core::Game::LastWasGamepad(); }
};
Sly4Debug g_game;

// the mouse in the GUI's 1280 x 720 space (the picture fills the window: wider windows have GUI space at the sides)
ape::MouseState readMouse(GLFWwindow* w) {
    ape::MouseState m;
    if (!w) return m;
    double x = 0, y = 0;
    glfwGetCursorPos(w, &x, &y);
    int ww = 0, wh = 0;
    glfwGetWindowSize(w, &ww, &wh);
    if (ww <= 0 || wh <= 0) return m;
    const ape::GuiMousePosition p = ape::MapGuiMousePosition(x, y, ww, wh, ww, wh);
    const bool left = glfwGetMouseButton(w, GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS;
    const bool right = glfwGetMouseButton(w, GLFW_MOUSE_BUTTON_RIGHT) == GLFW_PRESS;
    m.x = p.x, m.y = p.y, m.inside = p.inside;
    m.moved = p.x != S.mouse.x || p.y != S.mouse.y;
    m.clicked = left && !S.leftPrev, m.rightClicked = right && !S.rightPrev, m.leftHeld = left;
    S.leftPrev = left, S.rightPrev = right;
    return m;
}

}  // namespace

// ---------------------------------------------------------------- game/debug.h
namespace dbg {
bool On() { return S.on; }
bool DebugActive() { return core::DebugActive(); }
bool Invincible() { return S.on && S.invincible; }
bool Noclip() { return S.on && S.noclip && !core::Menu().fOpen; }
NoclipInput NoclipPad() { return S.on ? S.noclipIn : NoclipInput{}; }
bool InfiniteItems() { return S.on && S.items; }
bool AllUpgrades() { return S.on && S.allUpgrades; }
bool UpgradeOwned(const std::string& id) { return S.on && (S.allUpgrades || S.upgrades.count(id)); }
bool AllCostumes() { return S.on && S.allCostumes; }
bool AllEpisodes() { return S.on && S.allEpisodes; }
bool MaxCoins() { return S.on && S.maxCoins; }
void SetHooks(Hooks hooks) { S.hooks = std::move(hooks); }
void ClearHooks() { S.hooks = Hooks{}; }
const Hooks& GetHooks() { return S.hooks; }
void SetJobStarter(JobStarter start) { S.jobStarter = std::move(start); }
}  // namespace dbg

void DebugMenu_Init(GameApp& app) {
    S.app = &app;
    const char* env = std::getenv("SLY4_DEBUG");
    if (env && *env) S.on = std::strcmp(env, "0") != 0;
    else S.on = cane::debugModeIn(cane::userDirectory() / "Debug Mode.ini");
    core::Setup setup;
    setup.game = &g_game;
    setup.on = S.on;
    setup.envPrefix = "SLY4";
    setup.window = [] { return S.app && !S.app->Cfg().headless ? S.app->Window() : nullptr; };
    setup.frame = [] { return S.app ? S.app->Frame() : 0; };
    setup.clock = [] {
        static const auto start = std::chrono::steady_clock::now();
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    };
    setup.fonts = {"FontDetail", "FontBicom", "FontPage"};
    setup.userDir = cane::utf8(cane::userDirectory());
    setup.renderEnvHint = "(the BENTLEY_AGL_* variables give the start values)";
    core::Init(setup);
    if (S.on) app.Trace("debug mode: on (F10 / R1 + Select: the debug menu; notes/DEBUG.md)");
    // (a remembered local split screen: its characters' names and the remembered choices now, game/localcoop.h)
    if (coop::On()) loadData();
}

void DebugMenu_Shutdown() {
    core::Shutdown();
    S = State{};
    g = Data{};
}

bool DebugMenu_On() { return S.on; }
bool DebugMenu_Open() { return S.on && core::Menu().fOpen; }

void DebugMenu_FilterInput(ape::PadState& pad) {
    if (!S.on) return;
    ape::MouseState m = readMouse(S.app && !S.app->Cfg().headless ? S.app->Window() : nullptr);
    S.mouse = m;
    core::FilterInput(pad, m);
}

void DebugMenu_Frame(float dt) {
    if (S.on) core::Frame(dt);
}
bool DebugMenu_WorldPaused() { return core::WorldPaused(); }
float DebugMenu_TimeScale() { return core::TimeScale(); }
bool DebugMenu_HudHidden() { return core::HudHidden(); }
void DebugMenu_Draw() { core::Draw(); }

}  // namespace cane::sly4
