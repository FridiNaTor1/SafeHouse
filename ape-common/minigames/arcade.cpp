// The arcade cabinets' shared front end (game/arcade.h; notes/ALTEREGO.md "The menus"). Ported from the original's
// game menu class C8e1988 (vf5c the grid's faces, FUN_002c8e3c / FUN_002ca26c the cells), the challenge functions
// both game modes call at a win (0x2c3668 Win, 0x2c33b0 Damage, 0x2c328c Health, 0x2c316c Time, 0x2bcccc / 0x2c2e54
// the score), and System Cracker's port of them (game/systemcracker.cpp, hp-syscrack / hp-syscrack2) generalised to
// any arcade: the FrontEnd LevelParams' <arcade Name ArcadeIndex> games, the save's records, the 3D menus with the
// arcade's own token art (the prefabs carry SC / AE / SR variants).
#include "arcade.h"
#include "minigame_host.h"

#if BENTLEY_AGL
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iomanip>
#include <memory>
#include <sstream>

#include "agl/agl_internal.h"

namespace game {
namespace arcade {

namespace {

using world::Mat4;
using V3 = std::array<float, 3>;
V3 posOf(const Mat4& m) { return {m.at(0, 3), m.at(1, 3), m.at(2, 3)}; }

uint32_t key(const char* a) {
    if (a[0] == 'h' && a[1] == '_' && std::strlen(a) == 10) return uint32_t(std::strtoul(a + 2, nullptr, 16));
    return ape::HashName(a);
}
std::string attr(const ape::XmbNode& n, const char* a) {
    const char* s = n ? n.GetString(key(a)) : nullptr;
    return s ? s : "";
}
float fattr(const ape::XmbNode& n, const char* a, float def) {
    float v = def;
    if (n) n.GetFloat(key(a), &v, def);
    return v;
}
int iattr(const ape::XmbNode& n, const char* a, int def) {
    int32_t v = def;
    if (n) n.GetInt(key(a), &v, def);
    return v;
}

ape::TuneRef s_unlockCheat("Game.GameMenu.UnlockCheat");

// ---------------------------------------------------------------- the labels (GUI space)
struct Labels {
    std::unique_ptr<gui::Widget> root;
    std::vector<gui::Widget*> lines;
};
Labels g_labels;
gui::Widget* addLabel(gui::Widget* parent, float x, float y, float scale, const uint8_t rgba[4], const char* align = "MC") {
    auto w = std::make_unique<gui::Widget>();
    w->kind = gui::WidgetKind::Label;
    w->font = gui::Font_Find("FontMinigames");
    w->position[0] = x, w->position[1] = y;
    w->scale[0] = w->scale[1] = scale;
    std::memcpy(w->color, rgba, 4);
    w->align = gui::detail_ParseAlign(align);
    w->anchor = gui::detail_ParseAlign("TL");
    w->leading = 0.5f;
    w->tracking = -0.35f;
    w->parent = parent;
    gui::Widget* out = w.get();
    parent->children.push_back(std::move(w));
    return out;
}
void labelsBuild() {
    if (g_labels.root) return;
    g_labels.root = std::make_unique<gui::Widget>();
    g_labels.root->name = "ArcadeMenuLabels";
    static const uint8_t green[4] = {0x8c, 0xff, 0x32, 0xff};
    for (int i = 0; i < 36; ++i) g_labels.lines.push_back(addLabel(g_labels.root.get(), 0, 0, 0.5f, green, "MC"));
}
void labelsClear() {
    for (gui::Widget* w : g_labels.lines)
        w->align = gui::detail_ParseAlign("MC"), w->string.clear(), w->color[0] = 0x8c, w->color[1] = 0xff, w->color[2] = 0x32, w->color[3] = 255;
}
void setLine(size_t i, const std::string& text, uint8_t alpha = 255, float x = 640, float y = -1, float scale = 0.5f) {
    if (i >= g_labels.lines.size()) return;
    gui::Widget* w = g_labels.lines[i];
    w->string = text, w->color[3] = alpha;
    w->leading = 0.5f;
    w->position[0] = x, w->position[1] = y >= 0 ? y : 120 + 46.0f * float(i);
    w->scale[0] = w->scale[1] = scale;
}
void panelLine(size_t i, const std::string& text, float x, float y, float scale, float width,
               const char* align = "MC", uint8_t alpha = 255) {
    setLine(i, text, alpha, x, y, scale);
    gui::Widget& w = *g_labels.lines[i];
    w.align = gui::detail_ParseAlign(align);
    w.leading = 1.2f;
    float measuredWidth, measuredHeight;
    gui::Label_Measure(w, &measuredWidth, &measuredHeight);
    if (measuredWidth * scale > width) scale = width / measuredWidth;
    if (measuredHeight * scale > 64) scale = 64 / measuredHeight;
    w.scale[0] = w.scale[1] = scale;
}

constexpr int kChallengeRows = 5;
constexpr float kBonusCountTime = 1.0f;
constexpr uint8_t kPanelFill[4] = {8, 26, 23, 246};
constexpr uint8_t kPanelRule[4] = {59, 104, 77, 255};
constexpr uint8_t kSelectedRow[4] = {29, 65, 38, 255};
constexpr uint8_t kAwarded[4] = {255, 208, 94, 255};

void drawChallengeStar(float x, float y, bool awarded) {
    gui::GuiVertex points[10];
    const uint8_t* color = awarded ? kAwarded : kPanelRule;
    for (size_t i = 0; i < std::size(points); ++i) {
        const float a = float(i) * 0.62831853f;
        const float r = i % 2 == 0 ? 14.0f : 6.0f;
        points[i] = {x + std::sin(a) * r, y - std::cos(a) * r, 0, 0, {color[0], color[1], color[2], color[3]}};
    }
    const gui::GuiVertex center{x, y, 0, 0, {color[0], color[1], color[2], color[3]}};
    gui::GuiVertex triangles[30];
    for (size_t i = 0; i < std::size(points); ++i) {
        triangles[i * 3] = center;
        triangles[i * 3 + 1] = points[i];
        triangles[i * 3 + 2] = points[(i + 1) % std::size(points)];
    }
    gui::Renderer().DrawTriangles(0, triangles, int(std::size(triangles)), gui::GuiBlend::Alpha);
}
// a string table entry as text, its first number placeholder filled
std::string str(const std::string& k0, long number = -1) {
    std::string k = !k0.empty() && k0[0] == '$' ? k0.substr(1) : k0;
    const char* t = gui::Strings_Get(ape::HashName(k));
    std::string out = t ? t : k;
    if (number >= 0)
        for (const char* ph : {"%d", "%i", "%u", "%s", "%ld"})
            if (const size_t at = out.find(ph); at != std::string::npos) {
                out.replace(at, std::strlen(ph), std::to_string(number));
                break;
            }
    return out;
}
std::string challengeText(const Challenge& c) {
    long n = -1;
    if (c.type == "Score") n = c.score;
    else if (c.type == "Time") n = long(c.time);
    else if (c.count > 0) n = c.count;
    return str(c.msg, n);
}
// the corner prompts (Common.3DElements' corner buttons)
std::string g_shown[3];
void prompts(const char* left1, const char* left2, const char* right1) {
    const char* want[3] = {left1, left2, right1};
    static const char* huds[3] = {"LeftButtonInfoPrimary", "LeftButtonInfoSecondary", "RightButtonInfoPrimary"};
    for (int i = 0; i < 3; ++i) {
        const std::string w = want[i] ? want[i] : "";
        if (w == g_shown[i]) continue;
        g_shown[i] = w;
        if (w.empty()) Hud_Hide(huds[i]);
        else Hud_Show(huds[i], w);
    }
}

// ---------------------------------------------------------------- the 3D menus (the stage pack's HUD prefabs)
// Fallback for stages without a ChallengeMenu HUD. Place the prefab in front of the stage camera.
struct Menu3D {
    int entity = -1;
    std::string geom;
    std::vector<Mat4> base;
    std::vector<bool> hidden;
};
Menu3D g_menu;
// the parts not drawn: handles, text locators, strobes, the other arcades' slots / tokens
bool menuHiddenPart(const std::string& n, const std::string& tag) {
    static const char* kHide[] = {"Handle", "Strobe", "Shine", "TokenSlot", "Required", "MenuReq", "MenuTitle", "MenuBody",
                                  "MenuCounter", "ChalMenuChallenge", "ChalMenuBonus"};
    for (const char* h : kHide)
        if (n.find(h) != std::string::npos && n.find("BG") == std::string::npos) return true;
    for (const char* other : {"SC", "AE", "SR"}) {
        if (tag == other) continue;
        for (const char* kind : {"Slots", "Token", "Open"})
            if (n.find(std::string(other) + kind) != std::string::npos) return true;
    }
    return false;
}
Mat4 cameraWorld() { return world::Current().View(16.0f / 9.0f).view.inverse(); }
void menuHide() {
    world::World& w = world::Current();
    if (g_menu.entity >= 0) w.Remove(g_menu.entity);
    g_menu = Menu3D{};
}
Mat4 challengeMenuPlace(float yOffset, float distK) {
    const float f = 1.0f / std::tan(world::Current().View(16.0f / 9.0f).fovY * 3.14159265f / 360.0f);
    const float D = 8.565f * f / 1.9209f;   // (1 / tan 27.5 deg)
    // narrower than 16:9: the menu's HUD's 43Offset, as the original's HUD prefab gets it (C8e0d88 vf08; GameMenu
    // (0, 0.55, -1.2): smaller and higher on 4:3, RPCS3 gui43 "grid2"), in the HUD camera's units: its depth through
    // the scene -> HUD mapping (World::SetSceneToHud scales the depth by f_hud / f_scene)
    float o[3]{0, 0, 0};
    world::Hud3D_AspectOffset("ChallengeMenu", o);
    const float fh = 1.0f / std::tan(65.0f * 3.14159265f / 360.0f);
    return cameraWorld() * world::Translate({o[0], yOffset + o[1], -D * distK + o[2] * f / fh});
}
void menuShow(const std::string& geom, const std::string& tag, float yOffset, float distK = 1) {
    if (g_menu.geom == geom && g_menu.entity >= 0) return;
    menuHide();
    world::World& w = world::Current();
    world::Entity* e = w.SpawnGeom(geom, challengeMenuPlace(yOffset, distK));
    if (!e) return ape::Log("arcade: no menu %s", geom.c_str());
    g_menu.entity = e->id, g_menu.geom = geom;
    // (the HUD's pass: sharp over the level's depth of field, as the original's HUD prefabs; BENTLEY_MENU_SCENE=1: in the
    // scene as before, hp-gui4)
    static const bool inScene = std::getenv("BENTLEY_MENU_SCENE") != nullptr;
    e->hudPass = !inScene;
    const hp::Level& S = w.Scene();
    const agl::Level* L = w.Render();
    for (world::Part& p : e->parts) {
        if (p.instance < 0) {
            g_menu.hidden.push_back(false);
            continue;
        }
        const auto it = S.instanceByName.find(L->instances[size_t(p.instance)].nameHash);
        if (it == S.instanceByName.end()) {
            g_menu.hidden.push_back(false);
            continue;
        }
        for (int q = it->second, guard = 0; q >= 0 && guard < 16; q = S.instances[size_t(q)].parent, ++guard) {
            const auto& parent = S.instances[size_t(q)];
            if (parent.name.find("Handle") == std::string::npos || parent.name.find("HandleA") != std::string::npos) continue;
            const float shift = -w.InstanceWorld(parent).at(0, 3);
            if (shift != 0) p.local = world::Translate({shift, 0, 0}) * p.local;
            break;
        }
        const std::string& own = S.instances[size_t(it->second)].name;
        g_menu.hidden.push_back(menuHiddenPart(own, tag) || own == geom);
    }
    for (const world::Part& p : e->parts) g_menu.base.push_back(p.local);
    w.SetTransform(*e, challengeMenuPlace(yOffset, distK));
}
world::Part* menuPart(const std::string& name) {
    world::Entity* e = world::Current().Get(g_menu.entity);
    if (!e) return nullptr;
    const agl::Level* L = world::Current().Render();
    const uint32_t h = ape::HashName(name);
    for (world::Part& p : e->parts)
        if (p.instance >= 0 && L->instances[size_t(p.instance)].nameHash == h) return &p;
    return nullptr;
}
bool menuPartWorld(const std::string& name, Mat4* out) {
    world::Entity* e = world::Current().Get(g_menu.entity);
    world::Part* p = menuPart(name);
    if (!e || !p) return false;
    const size_t i = size_t(p - e->parts.data());
    *out = e->world * (i < g_menu.base.size() ? g_menu.base[i] : p->local);
    return true;
}
bool project(V3 p, float* x, float* y, float* k = nullptr) {
    const agl::View v = world::Current().View(16.0f / 9.0f);
    const V3 c = v.view.point({p[0], p[1], p[2]});
    if (c[2] > -0.01f) return false;
    const float f = 360.0f / std::tan(v.fovY * 3.14159265f / 360.0f);
    *x = 640 + f * c[0] / -c[2], *y = 360 - f * c[1] / -c[2];
    if (k) *k = f / -c[2];
    return true;
}
void labelAt(size_t line, const std::string& locator, const std::string& text, float size, uint8_t alpha = 255, float dx = 0,
             const char* align = "MC") {
    Mat4 at;
    float x, y, k;
    if (!menuPartWorld(locator, &at) || !project(posOf(at), &x, &y, &k)) return;
    setLine(line, text, alpha, x + dx * k, y, std::clamp(size * k / 100.0f, 0.2f, 1.2f));
    if (line < g_labels.lines.size()) g_labels.lines[line]->align = gui::detail_ParseAlign(align);
}
void partsReset() {
    world::World& w = world::Current();
    world::Entity* e = w.Get(g_menu.entity);
    if (!e) return;
    for (size_t i = 0; i < e->parts.size() && i < g_menu.base.size(); ++i) {
        e->parts[i].local = g_menu.base[i];
        if (i < g_menu.hidden.size() && g_menu.hidden[i]) e->parts[i].local = world::Translate({0, -10000, 0}) * e->parts[i].local;
    }
}

} // namespace

// ---------------------------------------------------------------- the games, the save, the board
Arcade::Arcade(std::string name, std::string tag, std::string trace)
    : m_name(std::move(name)), m_tag(std::move(tag)), m_trace(std::move(trace)) {}

void Arcade::Load() {
    if (games.empty()) {
        ape::XmbDoc doc("Scripts/Levels/UI/Frontend/LevelParams.xml");
        if (!doc.Load()) return ape::Log("arcade: no FrontEnd LevelParams");
        const ape::XmbNode lp = doc.Root(0);
        const ape::XmbNode mech = lp ? lp.FirstChild("Mechanic") : ape::XmbNode();
        for (ape::XmbNode ar = mech ? mech.FirstChild("arcade") : ape::XmbNode(); ar; ar = ar.NextSibling("arcade")) {
            if (attr(ar, "Name") != m_name) continue;
            arcadeIndex = iattr(ar, "ArcadeIndex", 0);
            games.clear();   // (an arcade may appear twice in the file: the last, complete one wins)
            for (ape::XmbNode g = ar.FirstChild("Game"); g; g = g.NextSibling("Game")) {
                Game G;
                G.job = attr(g, "Job");
                G.title = attr(g, "Title");
                G.coins = iattr(g, "Coins", 0);
                G.locked = iattr(g, "Locked", 1) != 0;
                G.secret = G.job == "?";
                G.prizeMessage = attr(g, "PrizeMessage");
                G.prizePackage = attr(g, "PrizePackage"), G.prizeIcon = attr(g, "PrizeIcon");
                G.prizeCoins = iattr(g, "PrizeCoins", 0);
                if (G.job.rfind("Minigame_", 0) == 0) G.level = G.job.substr(9);
                for (ape::XmbNode c = g.FirstChild("challenge"); c; c = c.NextSibling("challenge")) {
                    Challenge C;
                    C.msg = attr(c, "msg"), C.type = attr(c, "Type"), C.cls = attr(c, "class");
                    C.bonus = iattr(c, "bonus", 1000), C.count = iattr(c, "count", 0), C.score = iattr(c, "Score", 0);
                    C.time = fattr(c, "time", 0);
                    G.challenges.push_back(C);
                }
                games.push_back(G);
            }
        }
        ape::Log("arcade %s: %zu games (ArcadeIndex %d)", m_name.c_str(), games.size(), arcadeIndex);
    }
    saveLoad();
    boardLoad();
}

// the records live in the progression save (game/save.h: 0x200 + (ArcadeIndex x 24 + cell) x 12)
void Arcade::saveLoad() {
    if (!save::Loaded()) save::Load();
    records.assign(games.size(), Record{});
    for (size_t i = 0; i < games.size(); ++i) {
        const save::Record r = save::GetRecord(arcadeIndex, int(i));
        records[i].bits = r.bits, records[i].opened = r.opened, records[i].coins = r.coins;
    }
}
void Arcade::SaveStore() {
    for (size_t i = 0; i < records.size(); ++i) {
        save::Record r = save::GetRecord(arcadeIndex, int(i));
        if (records[i].opened && !r.opened) save::OpenCell(arcadeIndex, int(i), games[i].secret), r = save::GetRecord(arcadeIndex, int(i));
        r.bits = records[i].bits, r.opened = records[i].opened, r.coins = records[i].coins;
        save::SetRecord(arcadeIndex, int(i), r);
    }
    save::Store(m_name.c_str());
    ape::TraceCall((m_trace + "_Save").c_str(), "%zu games", records.size());
}
int Arcade::Tokens() const {
    int n = 0;
    for (const Record& r : records) {
        for (int b = 0; b < 5; ++b) n += (r.bits >> b) & 1;   // (C8e1988::vf5c: the five challenge bits)
        if (r.opened) n += int(r.coins);
    }
    return n;
}
bool Arcade::Unlocked(size_t i) const {
    if (i >= games.size()) return false;
    if (!games[i].locked || (i < records.size() && records[i].opened)) return true;
    if (dbg::UnlockSession()) return true;   // (the debug menu: every stage open for this session, the save untouched)
    return s_unlockCheat->i && (std::getenv("BENTLEY_SC_UNLOCK") || std::getenv("BENTLEY_AE_UNLOCK"));
}
// The grid's unlocks, as C8e1988::vf5c does them when the GameMenu opens (hp-syscrack3, notes/SYSTEMCRACKER.md "The
// "?" blocks"): every stage whose Coins the token count (taken once, before) reaches opens (FUN_002c8e3c(cell, 0): the
// record's opened byte); then FUN_002c9ef0: a "?" block opens when all eight cells around it (6 x 4, diagonals, "?"
// blocks included) are unlocked, one pass in column order, storing its PrizeCoins in the record.
void Arcade::RefreshUnlocks() {
    if (dbg::UnlockSession() || records.size() < games.size()) return;
    const int have = Tokens();
    bool changed = false;
    for (size_t i = 0; i < games.size(); ++i)
        if (!games[i].secret && !Unlocked(i) && games[i].coins <= have) records[i].opened = true, changed = true;
    const int cols = 6, rows = 4;
    auto locked = [&](int c, int r) {
        const size_t j = size_t(r * cols + c);
        return j < games.size() && !Unlocked(j);
    };
    for (int c = 0; c < cols; ++c)
        for (int r = 0; r < rows; ++r) {
            const size_t i = size_t(r * cols + c);
            if (i >= games.size() || !games[i].secret || records[i].opened) continue;
            bool open = true;
            for (int dc = -1; dc <= 1 && open; ++dc)
                for (int dr = -1; dr <= 1; ++dr) {
                    if ((dc == 0 && dr == 0) || c + dc < 0 || c + dc >= cols || r + dr < 0 || r + dr >= rows) continue;
                    if (locked(c + dc, r + dr)) open = false;
                }
            if (!open) continue;
            records[i].opened = true;
            records[i].coins = uint32_t(std::max(0, games[i].prizeCoins));
            changed = true;
            ape::TraceCall((m_trace + "_Prize").c_str(), "%zu coins %d package %s", i, int(records[i].coins), games[i].prizePackage.c_str());
        }
    if (changed) SaveStore();
}
void Arcade::boardLoad() {
    m_boardData.clear();
    std::istringstream f(save::Leaderboard(arcadeIndex));
    std::string stage, name;
    uint32_t score;
    while (f >> stage >> score >> std::quoted(name)) m_boardData[stage].push_back({name, score});
    for (auto& [st, v] : m_boardData) {
        std::sort(v.begin(), v.end(), [](const ScoreEntry& a, const ScoreEntry& b) { return a.score > b.score; });
        if (v.size() > 5) v.resize(5);
    }
}
void Arcade::boardStore() {
    std::ostringstream f;
    for (const auto& [st, v] : m_boardData) {
        for (const ScoreEntry& e : v) {
            f << st << ' ' << e.score << ' ';
            if (e.name.find(' ') != std::string::npos) f << std::quoted(e.name);
            else f << e.name;
            f << '\n';
        }
    }
    save::StoreLeaderboard(arcadeIndex, f.str());
}
int Arcade::boardRank(const std::string& stage, uint32_t score) {
    const auto& v = m_boardData[stage];
    for (size_t i = 0; i < v.size(); ++i)
        if (score > v[i].score) return int(i);
    return v.size() < 5 && score > 0 ? int(v.size()) : -1;
}
void Arcade::boardInsert(const std::string& stage, const std::string& name, uint32_t score) {
    auto& v = m_boardData[stage];
    v.push_back({name, score});
    std::stable_sort(v.begin(), v.end(), [](const ScoreEntry& a, const ScoreEntry& b) { return a.score > b.score; });
    if (v.size() > 5) v.resize(5);
    boardStore();
}
// the Scores page's rows: the slot's five local entries, or the shown lines of ShadowNet's board (game/cloud.h)
std::vector<ScoreEntry> Arcade::boardRows(const std::string& stage) {
    if (m_board == Board::Local) return m_boardData[stage];
    std::vector<ScoreEntry> rows;
    const auto& all = cloud::BoardRows(nullptr, nullptr);
    for (size_t i = size_t(m_boardTop); i < all.size() && rows.size() < 5; ++i) rows.push_back({all[i].name, all[i].score, all[i].rank, all[i].me});
    return rows;
}
// ShadowNet is asked only here: the player opened one of its boards
void Arcade::boardOpen() {
    m_boardTop = 0;
    m_boardLoading = m_board != Board::Local;
    if (!m_boardLoading) return;
    cloud::FetchBoard(m_name, games[size_t(m_boardStage)].level,
                      m_board == Board::Friends ? cloud::View::Friends : m_board == Board::Around ? cloud::View::Around : cloud::View::Global);
}
std::string Arcade::boardName(Board b) {
    switch (b) {
    case Board::Global: return str("STR_GLOBAL_INFO");   // (the game's own words)
    case Board::Friends: return str("STR_FRIEND_INFO");
    case Board::Around: return qol::Text(qol::Txt::ScoresAround);
    default: return qol::Text(qol::Txt::ScoresLocal);
    }
}
uint32_t Arcade::BestScore(const std::string& stage) const {
    const auto it = m_boardData.find(stage);
    return it == m_boardData.end() || it->second.empty() ? 0 : it->second.front().score;
}

// the trophies the tokens and challenges give (Scripts/Awards.xmb; thresholds Game.Awards.*), counted over this
// arcade's records (each arcade checks its own)
void Arcade::awards() { save::CheckAwards(); }

void Arcade::Win(int gameIndex, const RunStats& run) {
    game = gameIndex;
    const Game& G = games[size_t(gameIndex)];
    resultsBits = 0;
    bonus.assign(G.challenges.size(), 0);
    m_resultsProgress.assign(G.challenges.size(), 0);
    runScore = run.score;
    finalScore = run.score;
    auto count = [&](const std::string& cls) {
        const auto it = run.collected.find(cls);
        return it == run.collected.end() ? 0 : it->second;
    };
    for (size_t i = 0; i < G.challenges.size(); ++i) {
        const Challenge& c = G.challenges[i];
        bool done = false;
        float progress = 0;
        if (c.type == "Win") done = run.won;
        else if (c.type == "Collect") {
            // (vf5c: a Collect with no count wants every one the stage has: the masks, the bits ...)
            int want = c.count;
            if (want <= 0) {
                const auto t = run.totals.find(c.cls);
                want = t == run.totals.end() ? 1 : t->second;
            }
            done = want > 0 && count(c.cls) >= want;
            if (want > 0) progress = float(count(c.cls)) / float(want);
        } else if (c.type == "Score" && c.score > 0) progress = float(run.score) / float(c.score);
        else if (c.type == "Health") done = run.health >= run.maxHealth;
        else if (c.type == "Damage") done = count(c.cls + "Damage") == 0;
        else if (c.type == "Time") {
            done = run.timeLeft >= 0 ? run.timeLeft >= c.time : run.time <= c.time;
            if (run.timeLeft >= 0 && c.time > 0) progress = run.timeLeft / c.time;
        }
        else if (c.type == "DontCollect") done = count(c.cls) <= c.count;
        m_resultsProgress[i] = done ? 1.0f : std::clamp(progress, 0.0f, 1.0f);
        if (done && c.type != "Score") resultsBits |= 1 << i, bonus[i] = c.bonus, finalScore += c.bonus;
    }
    for (size_t i = 0; i < G.challenges.size(); ++i)
        if (G.challenges[i].type == "Score" && finalScore >= G.challenges[i].score)
            resultsBits |= 1 << i, bonus[i] = G.challenges[i].bonus, finalScore += G.challenges[i].bonus;
    if (size_t(gameIndex) < records.size()) {
        save::ApplyChallenges(arcadeIndex, gameIndex, uint8_t(resultsBits));   // (the score / mask counters)
        records[size_t(gameIndex)].bits |= uint8_t(resultsBits);
    }
    SaveStore();
    awards();
    cloud::SubmitScore(m_name, G.level, uint32_t(std::max(0, finalScore)));   // (the online stage board, game/cloud.h)
    ape::TraceCall((m_trace + "_Results").c_str(), "%s score %d final %d bits %x", G.level.c_str(), run.score, finalScore, resultsBits);
}

// ---------------------------------------------------------------- the menus
void Arcade::SetMenu(Menu m) {
    static const char* names[] = {"None", "Grid", "Challenges", "Results", "NameEntry", "Leaderboard", "Prize"};
    ape::TraceCall((m_trace + "_Menu").c_str(), "%s @%d", names[int(m)], ape::Frame());
    if (menu == Menu::Results && m != Menu::Results) ChallengeHudHide();
    if (menu == Menu::Grid && m != Menu::Grid) {
        Hud_Hide("GameMenu");
        Hud_Hide(m_tag + "CoinCounter");
    }
    if ((menu == Menu::Leaderboard || menu == Menu::NameEntry) && m != menu) {
        if (m_stageScoresBlur) ScreenFx_PauseOff(), m_stageScoresBlur = false;
        Hud_Hide("LeaderMenu");
        ClearPrompts();
        Hud_Hide("RightButtonInfoSecondary");
    }
    menu = m;
    menuTime = 0;
    resultsLine = 0, resultsLineT = -1;
    if (m == Menu::Leaderboard) {
        ClearPrompts();
        scoresHud();
    } else if (m == Menu::Grid) {
        menuHide();
        RefreshUnlocks();
        snd::SoundMgr_SetMusic(("MUS_" + m_name + "_Menu").c_str(), false);
    }
}

bool Arcade::ShowScores(int stage) {
    if (stage < 0 || size_t(stage) >= games.size()) return false;
    // FUN_002ce85c rejects question blocks. FUN_002c2c5c selects the current stage's board.
    if (games[size_t(stage)].secret) {
        snd::SoundMgr_Play(".Invalid");
        return false;
    }
    m_boardStage = stage;
    m_board = Board::Local;
    m_boardTop = 0;
    SetMenu(Menu::Leaderboard);
    ape::TraceCall("Arcade_Scores", "%s %s @%d", m_name.c_str(), games[size_t(stage)].level.c_str(), ape::Frame());
    return true;
}

bool Arcade::ScoresReady() const {
    const Hud* h = Hud_Find("LeaderMenu");
    return !h || !h->has3D || world::Hud3D_Phase("LeaderMenu") == 3;
}

void Arcade::scoresHud() {
    if (!Hud_Find("LeaderMenu")) {
        // The cabinet supplies this HUD definition even when Scores opens from a stage.
        static const auto defs = Level_LoadXmbs(FrontEnd_Level());
        Hud_Load(defs, "LeaderMenu");
    }
    Hud* h = Hud_Find("LeaderMenu");
    if (!h || size_t(m_boardStage) >= games.size()) return;
    if (!h->shown) Hud_Show("LeaderMenu");
    if (!h->has3D) return;

    // FUN_002f4520 supplies the stage title and FUN_002f4ee8 fills the authored columns.
    const Game& stage = games[size_t(m_boardStage)];
    const std::vector<ScoreEntry> board = boardRows(stage.level);
    std::string onlineNote;
    if (m_board != Board::Local) {
        bool loading = false;
        cloud::BoardRows(&loading, &onlineNote);
        if (loading) onlineNote = qol::Text(qol::Txt::ScoresLoading);
    }
    for (HudText& t : h->Active()) {
        if (!t.frame) continue;
        if (t.textFrame == "Ranks" || t.textFrame == "PlayerIDs" || t.textFrame == "Scores") {
            size_t row = 0;
            for (const auto& child : t.frame->children) {
                if (child->kind != gui::WidgetKind::Label) continue;
                std::string text;
                if (row < board.size()) {
                    const ScoreEntry& entry = board[row];
                    if (t.textFrame == "Ranks") text = std::to_string(entry.rank ? size_t(entry.rank) : row + 1);
                    else if (t.textFrame == "PlayerIDs") text = entry.name;
                    else text = std::to_string(entry.score);
                } else if (board.empty() && row == 2 && t.textFrame == "PlayerIDs") {
                    text = onlineNote;   // (why there is nothing, in the middle of the panel)
                    child->wrap = 1000;
                } else if (row == 7 && t.textFrame == "PlayerIDs" && m_board != Board::Local && DebugMenu_On()) {
                    text = qol::Text(qol::Txt::ScoresNoDebug);   // (under the five rows: this run's score won't be here)
                    child->wrap = 780;
                }
                child->SetString(text);
                // (the player's own line stands out; the save slot's board, always the first one shown, has none)
                if (m_board == Board::Local) std::copy_n(child->color, 3, m_boardInk);
                const bool me = row < board.size() && board[row].me;
                for (int i = 0; i < 3; ++i) child->color[i] = me ? 255 : m_boardInk[i];
                ++row;
            }
        } else if (t.textFrame == "Slider") {
            if (gui::Widget* slider = t.frame->Find("SliderPosition")) slider->visible = false;
        } else if (gui::Widget* label = t.frame->Find(t.text2D)) {
            if (t.textFrame == "Info") label->SetString(str(stage.title));
            else if (t.textFrame == "PlayerInfo") {
                const char* name = gui::Strings_Get(ape::HashName("STR_NAME"));
                label->SetString(name ? name : "Name");
            } else if (t.textFrame == "GlobalOption") {
                label->wrap = 0;   // (on one line)
                label->SetString("$BUTTON_TRIANGLE " + boardName(m_board));
            } else if (t.textFrame == "FriendOption") {
                label->SetString("");   // (Triangle names the shown board on the other one)
            }
        }
    }
    // This board displays the save slot's five local entries on one page.
    for (const char* part : {"STATIC_LeaderMenuHandleA", "STATIC_LeaderMenuHandleB"})
        world::Hud3D_SetPartHidden("LeaderMenu", part, true, true);
}

void Arcade::Reset() { g_menu = Menu3D{}; }
void Arcade::HideMenu() { menuHide(); }
void Arcade::ClearPrompts() {
    prompts(nullptr, nullptr, nullptr);
    Hud_Hide("RightButtonPrimary");
    Hud_Hide("RightButtonSecondary");
}
void Arcade::Prompts(const char* l1, const char* l2, const char* r1) { prompts(l1, l2, r1); }
std::string Arcade::ChallengeText(const Challenge& c) { return challengeText(c); }

bool Arcade::ChallengeHud(int gi, bool blur) {
    const char* kHud = "ChallengeMenu";
    Hud* h = Hud_Find(kHud);
    if (!h || games.empty()) return false;
    gi = std::clamp(gi, 0, int(games.size()) - 1);
    const Game& G = games[size_t(gi)];
    const Record& r = records[size_t(gi)];
    const bool results = menu == Menu::Results;
    menuHide();
    if (!h->shown) Hud_Show(kHud);
    if (results && !h->has3D) {
        Hud_Hide(kHud);
        return false;
    }
    if (blur && !m_chalBlur) ScreenFx_PauseOn(), m_chalBlur = true;
    std::array<std::string, kChallengeRows> bonusLabels;
    int visibleScore = runScore;
    if (results) {
        const int rows = int(std::min(bonus.size(), size_t(kChallengeRows)));
        for (int i = 0; i < rows; ++i) {
            if (i < resultsLine) {
                bonusLabels[i] = std::to_string(bonus[i]);
                visibleScore += bonus[i];
            } else if (i == resultsLine && resultsLineT >= 0) {
                const float elapsed = std::min(resultsLineT, kBonusCountTime);
                bonusLabels[i] = std::to_string(int(100.0f * m_resultsProgress[i] * elapsed / kBonusCountTime)) + "%";
            }
        }
        if (resultsLine >= rows) visibleScore = finalScore;
    }
    for (HudText& t : h->Active()) {
        if (!t.frame) continue;
        gui::Widget* label = t.frame->Find(t.text2D);
        if (!label) continue;
        std::string text;
        bool settledBonus = false;
        const std::string& pf = t.parentFrame;
        if (pf.size() > 10 && std::isdigit(uint8_t(pf.back())) && pf.compare(pf.size() - 10, 10, "Challenge" + std::string(1, pf.back())) == 0) {
            const size_t k = size_t(pf.back() - '1');
            if (k < G.challenges.size()) text = challengeText(G.challenges[k]);
        } else if (results && pf.ends_with(".FinalScore")) {
            text = std::to_string(visibleScore);
        } else if (results && pf.size() > 6 && pf.back() >= '1' && pf.back() <= '5' &&
                   pf.compare(pf.size() - 6, 5, "Bonus") == 0) {
            const int row = pf.back() - '1';
            text = bonusLabels[size_t(row)];
            settledBonus = row == resultsLine - 1;
        } else if (pf.size() > 6 && pf.compare(pf.size() - 6, 6, ".Title") == 0) {
            text = str("STR_CHALLENGES");
        }
        if (label->string != text) {
            label->SetString(text);
            // FUN_002bf4c0 runs the authored Pulse script when the percentage becomes an award amount.
            if (settledBonus) t.frame->RunScript("Pulse");
        }
    }
    // FUN_002be7ac gives completed rows the arcade's authored gold token.
    for (int k = 1; k <= 5; ++k) {
        const std::string row = std::to_string(k);
        const std::string challengePart = "STATIC_ChalMenuToken" + row;
        // Results use the saved challenge tokens even when this run earns no bonus for a row.
        const bool done = (r.bits >> (k - 1)) & 1;
        world::Hud3D_SetPartHidden(kHud, challengePart, true);
        world::Hud3D_SetFace(kHud, challengePart, done ? "STATIC_ChalMenu" + m_tag + "Token" : "");
        world::Hud3D_SetPartHidden(kHud, "STATIC_ChalMenuTokenShine" + row, true);
    }
    // the other arcades' slot art, and the final score's panel (the results'; the challenges have none)
    for (const char* other : {"AE", "SC", "SR"}) {
        if (m_tag == other) continue;
        world::Hud3D_SetPartHidden(kHud, std::string("STATIC_ChalMenu") + other + "Token", true, true);
        for (int k = 1; k <= 5; ++k) world::Hud3D_SetPartHidden(kHud, std::string("STATIC_ChalMenu") + other + "Open" + std::to_string(k), true, true);
    }
    for (const char* l : {"A", "B", "C", "D", "E", "F"})
        world::Hud3D_SetPartHidden(kHud, std::string("STATIC_ChalMenuFSLoz") + l, !results, true);
    return true;
}

void Arcade::ChallengeHudHide() {
    if (const Hud* h = Hud_Find("ChallengeMenu"); h && h->shown) Hud_Hide("ChallengeMenu");
    if (m_chalBlur) ScreenFx_PauseOff(), m_chalBlur = false;
}

MenuAction Arcade::Update(float dt, uint32_t pressed) {
    menuTime += dt;
    const int n = int(games.size()), cols = 6;
    if (menu != Menu::None)
        pressed |= gui::Prompt_MouseButtons(ape::Pad_Cross | ape::Pad_Circle | ape::Pad_Triangle | ape::Pad_L1 | ape::Pad_R1);
    switch (menu) {
    case Menu::None:
        return MenuAction::None;
    case Menu::Grid: {
        if (const Hud* h = Hud_Find("GameMenu"); h && !h->shown) {
            Hud_Show("GameMenu");
            ArcadeGridHud_Begin(m_tag, Tokens());
        }
        int c = ArcadeGrid_Mouse(cursor, n, pressed);
        if (pressed & ape::Pad_Left) c = std::max(0, c - 1);
        if (pressed & ape::Pad_Right) c = std::min(n - 1, c + 1);
        if (pressed & ape::Pad_Up) c = c - cols >= 0 ? c - cols : c;
        if (pressed & ape::Pad_Down) c = c + cols < n ? c + cols : c;
        // (the grid's sounds as the FrontEnd's (cabinetgrid.cpp, the GameMenu director's PlaySound): .GridMove, against
        // the edge .GridMove_Negative, a stage .PauseMenu_Enter, a locked one .Invalid)
        if (pressed & (ape::Pad_Left | ape::Pad_Right | ape::Pad_Up | ape::Pad_Down)) snd::SoundMgr_Play(c != cursor ? ".GridMove" : ".GridMove_Negative");
        else if (c != cursor) snd::SoundMgr_Play(".GridMove");
        cursor = c;
        if (n == 0) return (pressed & ape::Pad_Circle) ? MenuAction::Leave : MenuAction::None;
        if ((pressed & ape::Pad_Cross) && Unlocked(size_t(cursor)) && !games[size_t(cursor)].secret) {
            snd::SoundMgr_Play(".PauseMenu_Enter");
            SetMenu(Menu::Challenges);
        } else if ((pressed & ape::Pad_Cross) && games[size_t(cursor)].secret && Unlocked(size_t(cursor))) {
            // (an opened "?" block: its prize, given when it opened)
            snd::SoundMgr_Play(".PauseMenu_Enter");
            SetMenu(Menu::Prize);
        } else if (pressed & ape::Pad_Cross) {
            snd::SoundMgr_Play(".Invalid");
        }
        if (pressed & ape::Pad_Triangle) ShowScores(cursor);
        if (pressed & ape::Pad_Circle) return MenuAction::Leave;
        if (menu == Menu::Grid) ArcadeGridHud_Update(*this, m_tag, cursor, dt);
        return MenuAction::None;
    }
    case Menu::Challenges:
        // (C8e1a08::vf24: × / ○ on the challenge screen send the ChallengeMenu HUD's lifetime OnButtonX / OnButtonCircle:
        // .Confirm / .PauseMenu_Back)
        if ((pressed & ape::Pad_Cross) || (!(pressed & ape::Pad_Circle) && gui::Prompt_Touch() && ape::Mouse().clicked && ape::Mouse().inside && menuTime > 0.3f)) {
            Hud_LifetimeEvent("ChallengeMenu", "OnButtonX");
            game = cursor;
            return MenuAction::Play;
        }
        if (pressed & ape::Pad_Circle) {
            Hud_LifetimeEvent("ChallengeMenu", "OnButtonCircle");
            if (fromCabinet) return MenuAction::Leave;   // (back to the arcade: the cabinet's grid is the FrontEnd's)
            SetMenu(Menu::Grid);
        }
        return MenuAction::None;
    case Menu::Results:
        if (LevelWipe_Active()) return MenuAction::None;
        // FUN_002bf4c0 settles on the first update that begins at or past one second.
        // A zero-progress row goes directly to the end of the timer without starting the sound.
        if (resultsLine < int(m_resultsProgress.size()) && resultsLine < kChallengeRows) {
            if (resultsLineT >= kBonusCountTime) {
                const bool done = (resultsBits >> resultsLine) & 1;
                Hud_LifetimeSounds("ChallengeMenu", done ? "BonusAchieved" : "BonusFailed");
                int settledScore = runScore;
                for (int i = 0; i <= resultsLine; ++i) settledScore += bonus[i];
                const auto& challenges = games[size_t(game)].challenges;
                for (size_t i = 0; i < challenges.size(); ++i) {
                    const Challenge& challenge = challenges[i];
                    if (challenge.type == "Score" && challenge.score > 0)
                        m_resultsProgress[i] = std::min(float(settledScore) / float(challenge.score), 1.0f);
                }
                ++resultsLine, resultsLineT = -1;
            } else {
                if (resultsLineT < 0) {
                    resultsLineT = 0;
                    if (m_resultsProgress[resultsLine] > 0) Hud_LifetimeSounds("ChallengeMenu", "BonusCounter");
                    else resultsLineT = kBonusCountTime;
                }
                resultsLineT += dt;
            }
        }
        if (pressed & (ape::Pad_Cross | ape::Pad_Circle)) {
            Hud_LifetimeEvent("ChallengeMenu", (pressed & ape::Pad_Cross) ? "OnButtonX" : "OnButtonCircle");
            if (resultsLineT >= 0) Hud_LifetimeSounds("ChallengeMenu", "outro");
            m_rank = boardRank(games[size_t(game)].level, uint32_t(finalScore));
            if (m_rank >= 0) {
                m_initial = 0;
                SetMenu(Menu::NameEntry);
                return MenuAction::None;
            }
            return MenuAction::BackToGrid;
        }
        return MenuAction::None;
    case Menu::NameEntry: {
        if (ape::Mouse().scroll) pressed |= ape::Mouse().scroll > 0 ? ape::Pad_Up : ape::Pad_Down;
        char& c = m_initials[m_initial];
        // (FUN_002c0570, the name entry: each of its buttons (× the next letter, ○ back one, the letter up / down) puts the
        // ScoreMenu HUD's lifetime in "highscorebutton": .HighScore_Menu; ours' left / right the same)
        if (pressed & (ape::Pad_Up | ape::Pad_Down | ape::Pad_Left | ape::Pad_Right | ape::Pad_Cross | ape::Pad_Circle | ape::Pad_Start))
            Hud_LifetimeSounds("ScoreMenu", "highscorebutton");
        if (pressed & ape::Pad_Up) c = c == ' ' ? 'A' : c == 'Z' ? ' ' : char(c + 1);
        if (pressed & ape::Pad_Down) c = c == ' ' ? 'Z' : c == 'A' ? ' ' : char(c - 1);
        if (pressed & ape::Pad_Left) m_initial = std::max(0, m_initial - 1);
        if (pressed & ape::Pad_Right) m_initial = std::min(InitialCount - 1, m_initial + 1);
        if ((pressed & ape::Pad_Circle) && m_initial > 0) m_initials[m_initial--] = ' ';
        const bool done = (pressed & ape::Pad_Start) || ((pressed & ape::Pad_Cross) && m_initial == InitialCount - 1);
        if ((pressed & ape::Pad_Cross) && !done) ++m_initial;
        if (done) {
            const std::string initials(m_initials, InitialCount);
            boardInsert(games[size_t(game)].level, initials, uint32_t(finalScore));
            ape::TraceCall((m_trace + "_HighScore").c_str(), "%s %d %s rank %d", games[size_t(game)].level.c_str(), finalScore, initials.c_str(), m_rank);
            return MenuAction::BackToGrid;
        }
        return MenuAction::None;
    }
    case Menu::Leaderboard: {
        if (ape::Mouse().scroll) pressed |= ape::Mouse().scroll > 0 ? ape::Pad_L1 : ape::Pad_R1;
        if (pressed & ape::Pad_Circle) {
            SetMenu(Menu::Grid);
            return MenuAction::None;
        }
        if (!ScoresReady()) return MenuAction::None;
        // (ShadowNet) Triangle: the next board; its rows land when the request finishes
        if (pressed & ape::Pad_Triangle) {
            m_board = Board((int(m_board) + 1) % int(Board::Count));
            snd::SoundMgr_Play(".PauseMenu_Scroll");
            boardOpen();
            scoresHud();
        }
        if (m_board != Board::Local) {
            bool loading = false;
            const auto& rows = cloud::BoardRows(&loading, nullptr);
            const int last = std::max(0, int(rows.size()) - 5);
            if (m_boardLoading && !loading) {
                m_boardLoading = false;
                if (m_board == Board::Around)   // (the player's line in the middle of the five)
                    for (size_t i = 0; i < rows.size(); ++i)
                        if (rows[i].me) m_boardTop = std::clamp(int(i) - 2, 0, last);
                scoresHud();
            }
            const int top = std::clamp(m_boardTop + ((pressed & ape::Pad_Down) ? 1 : 0) - ((pressed & ape::Pad_Up) ? 1 : 0), 0, last);
            if (top != m_boardTop) {
                m_boardTop = top;
                snd::SoundMgr_Play(".PauseMenu_Scroll");
                scoresHud();
            }
        }
        // FUN_002f5888 moves within the current cabinet's boards, stopping at both ends.
        // Arrow keys and touch swipes supply left or right through the port's menu input.
        const uint32_t previous = ape::Pad_L1 | ape::Pad_Left;
        const uint32_t next = ape::Pad_R1 | ape::Pad_Right;
        if (pressed & (previous | next)) {
            const int step = (pressed & previous) ? -1 : 1;
            int stage = m_boardStage + step;
            while (stage >= 0 && stage < n && games[size_t(stage)].secret) stage += step;
            if (stage >= 0 && stage < n) {
                m_boardStage = stage;
                snd::SoundMgr_Play(".PauseMenu_Scroll");
                boardOpen();
                scoresHud();
                ape::TraceCall("Arcade_Scores", "%s %s @%d", m_name.c_str(), games[size_t(stage)].level.c_str(), ape::Frame());
            } else {
                snd::SoundMgr_Play(".Invalid");
            }
        }
        return MenuAction::None;
    }
    case Menu::Prize:
        if (menuTime > 0.5f && (pressed & (ape::Pad_Cross | ape::Pad_Circle))) SetMenu(Menu::Grid);
        return MenuAction::None;
    }
    return MenuAction::None;
}

void Arcade::Draw(bool cabinetScores) {
    labelsBuild();
    labelsClear();
    if (menu == Menu::None || games.empty()) {
        gui::Gui_Draw(g_labels.root.get());
        return;
    }
    const uint8_t panel[4] = {6, 24, 6, 225}, edge[4] = {60, 160, 40, 255};
    auto box = [&](float x0, float y0, float x1, float y1) {
        gui::DrawRect(0, x0 - 4, y0 - 4, x1 + 4, y1 + 4, edge);
        gui::DrawRect(0, x0, y0, x1, y1, panel);
    };
    world::World& w = world::Current();
    switch (menu) {
    case Menu::Grid:
        prompts("$STR_EXIT $BUTTON_CIRCLE", "$STR_LEADERBOARD $BUTTON_TRIANGLE", "$BUTTON_X $STR_PLAY");
        break;
    case Menu::Challenges: {
        const Game& G = games[size_t(cursor)];
        const Record& r = records[size_t(cursor)];
        menuShow("STATIC_ChallengeMenu", m_tag, 0.0f, 1.11f);
        partsReset();
        if (world::Entity* e = w.Get(g_menu.entity)) {
            // FUN_002be7ac resolves the challenge's token from the authored row key.
            for (int k = 0; k < kChallengeRows; ++k) {
                const std::string row = std::to_string(k + 1);
                if (world::Part* token = menuPart("STATIC_ChalMenuToken" + row))
                    token->hidden = (r.bits & (1u << k)) == 0;
                if (world::Part* shine = menuPart("STATIC_ChalMenuTokenShine" + row))
                    shine->hidden = true;
            }
            w.SetTransform(*e, e->base);
        }
        labelAt(0, "STATIC_ChalMenuTitle", str("STR_CHALLENGES"), 0.6f);
        for (size_t i = 0; i < G.challenges.size() && i < kChallengeRows; ++i) {
            const bool done = (r.bits >> i) & 1;
            labelAt(1 + i, "STATIC_ChalMenuChallenge" + std::to_string(i + 1), challengeText(G.challenges[i]), 0.42f, done ? 255 : 200, 0, "ML");
        }
        prompts("$STR_EXIT $BUTTON_CIRCLE", nullptr, "$BUTTON_X $STR_PLAY");
        break;
    }
    case Menu::Results: {
        // Alter Ego and Spark Runner use the pause post effects behind the result HUD
        // (FUN_002d1f30 and FUN_002e08a0). System Cracker leaves the scene in full colour.
        const bool authoredHud = ChallengeHud(game, m_tag != "SC");
        if (LevelWipe_Active()) {
            ClearPrompts();
            break;
        }
        if (authoredHud) {
            prompts(nullptr, nullptr, "$BUTTON_X $STR_GAME_GRID");
            break;
        }
        menuHide();
        const Game& stage = games[size_t(game)];
        gui::DrawRect(0, 240, 94, 1040, 584, kPanelFill);
        gui::DrawRect(0, 280, 170, 1000, 172, kPanelRule);
        gui::DrawRect(0, 280, 512, 1000, 514, kPanelRule);
        panelLine(0, str("STR_HACK_COMPLETE"), 640, 133, 1.35f, 700);
        int countedBonus = 0;
        const int rows = int(std::min(stage.challenges.size(), size_t(kChallengeRows)));
        for (int i = 0; i < rows; ++i) {
            const float y = 212 + 63.0f * float(i);
            const bool awarded = ((resultsBits >> i) & 1) != 0;
            const bool settled = i < resultsLine;
            const bool counting = i == resultsLine && resultsLineT >= 0;
            if (counting) gui::DrawRect(0, 276, y - 24, 1004, y + 24, kSelectedRow);
            drawChallengeStar(303, y, awarded && settled);
            panelLine(1 + i, challengeText(stage.challenges[i]), 337, y, 0.9f, 510, "ML", settled && !awarded ? 170 : 255);
            if (!awarded || (!settled && !counting)) continue;
            const int amount = settled ? bonus[i] : int(double(bonus[i]) * (std::min(resultsLineT, kBonusCountTime) / kBonusCountTime));
            countedBonus += amount;
            panelLine(6 + i, "+" + std::to_string(amount), 984, y, 0.9f, 128, "MR");
        }
        const int total = resultsLine >= rows ? finalScore : runScore + countedBonus;
        panelLine(11, std::to_string(runScore) + "  +  " + std::to_string(total - runScore) + "  =  " +
                      std::to_string(total), 640, 557, 1.15f, 680);
        prompts(nullptr, nullptr, "$BUTTON_X $STR_CONTINUE");
        break;
    }
    case Menu::NameEntry:
    case Menu::Leaderboard: {
        menuHide();
        const bool entry = menu == Menu::NameEntry;
        if (!cabinetScores && !m_stageScoresBlur) {
            ScreenFx_PauseOn();
            m_stageScoresBlur = true;
        }
        if (!entry) {
            if (!cabinetScores && ScoresReady()) {
                prompts("$STR_BACK $BUTTON_CIRCLE", nullptr, "$BUTTON_RTRIG1 $STR_NEXT_BOARD");
                const Hud* previous = Hud_Find("RightButtonInfoSecondary");
                if (!previous || !previous->shown)
                    Hud_Show("RightButtonInfoSecondary", "$BUTTON_LTRIG1 $STR_PREV_BOARD");
            }
            if (const Hud* h = Hud_Find("LeaderMenu"); h && h->shown && h->has3D) break;
        }
        const int st = entry ? game : m_boardStage;
        const std::string stage = games[size_t(st)].level;
        gui::DrawRect(0, 315, 94, 965, 584, kPanelFill);
        panelLine(0, str(games[size_t(st)].title), 640, 132, 1.35f, 560);
        panelLine(1, entry ? "Enter initials" : str("STR_LEADERBOARD"), 640, 177, 0.9f, 560);
        const char* score = gui::Strings_Get(ape::HashName("STR_SCORE"));
        const char* name = gui::Strings_Get(ape::HashName("STR_NAME"));
        panelLine(2, "Rank", 389, 237, 0.85f, 70);
        panelLine(3, name ? name : "Name", 561, 237, 0.85f, 184);
        panelLine(4, score ? score : "Score", 894, 237, 0.85f, 210, "MR");
        std::vector<ScoreEntry> v = entry ? m_boardData[stage] : boardRows(stage);
        const int editRank = entry ? m_rank : -1;
        if (editRank >= 0) {
            v.insert(v.begin() + std::min<long>(editRank, long(v.size())), ScoreEntry{std::string(m_initials, InitialCount), uint32_t(finalScore)});
            if (v.size() > 5) v.resize(5);
        }
        for (size_t i = 0; i < 5; ++i) {
            const float y = 292 + 61.0f * float(i);
            const bool editing = int(i) == editRank;
            if (editing) gui::DrawRect(0, 350, y - 25, 930, y + 25, kSelectedRow);
            gui::DrawRect(0, 350, y - 28, 930, y - 26, kPanelRule);
            const size_t firstLabel = 5 + i * 3;
            panelLine(firstLabel, std::to_string(i < v.size() && v[i].rank ? size_t(v[i].rank) : i + 1), 389, y, 0.85f, 70);
            panelLine(firstLabel + 1, i < v.size() ? std::to_string(v[i].score) : "-", 894, y, 1.05f, 210, "MR");
            if (editing) {
                for (int j = 0; j < InitialCount; ++j) {
                    const float x = 561 + 36.0f * (float(j) - 1.5f);
                    const char initial = m_initials[j] == ' ' && j == m_initial ? '.' : m_initials[j];
                    panelLine(20 + j, std::string(1, initial), x, y, 1.05f, 30);
                    if (j == m_initial) gui::DrawRect(0, x - 11, y + 17, x + 11, y + 20, kAwarded);
                }
            } else {
                panelLine(firstLabel + 2, i < v.size() ? v[i].name : "---", 561, y, 1.05f, 184);
            }
        }
        if (entry) prompts(nullptr, nullptr, "$BUTTON_X $STR_CONTINUE");
        break;
    }
    case Menu::Prize: {
        menuHide();
        const Game& G = games[size_t(cursor)];
        box(330, 250, 950, 450);
        setLine(0, str(G.prizeMessage.empty() ? "STR_QUESTION_PRIZE_AWARD" : G.prizeMessage, G.prizeCoins), 255, 640, 350, 0.45f);
        prompts(nullptr, nullptr, "$BUTTON_X $STR_CONTINUE");
        break;
    }
    case Menu::None:
        break;
    }
    gui::Gui_Draw(g_labels.root.get());
}

// the leaderboard after a name entry: the caller reloaded the grid's level
} // namespace arcade
} // namespace game

#else   // no render layer

namespace game::arcade {
Arcade::Arcade(std::string name, std::string tag, std::string trace)
    : m_name(std::move(name)), m_tag(std::move(tag)), m_trace(std::move(trace)) {}
void Arcade::Load() {}
int Arcade::Tokens() const { return 0; }
bool Arcade::Unlocked(size_t) const { return false; }
void Arcade::RefreshUnlocks() {}
void Arcade::SaveStore() {}
uint32_t Arcade::BestScore(const std::string&) const { return 0; }
void Arcade::Win(int, const RunStats&) {}
void Arcade::SetMenu(Menu m) { menu = m; }
bool Arcade::ShowScores(int) { return false; }
bool Arcade::ScoresReady() const { return false; }
MenuAction Arcade::Update(float, uint32_t) { return MenuAction::None; }
void Arcade::Draw(bool) {}
void Arcade::HideMenu() {}
void Arcade::Reset() {}
void Arcade::ClearPrompts() {}
void Arcade::Prompts(const char*, const char*, const char*) {}
std::string Arcade::ChallengeText(const Challenge&) { return {}; }
bool Arcade::ChallengeHud(int, bool) { return false; }
void Arcade::ChallengeHudHide() {}
} // namespace game::arcade

#endif
