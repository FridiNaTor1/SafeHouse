// The map / status screen: see mapmenu.h.
#include "mapmenu.h"
#include "flow.h"
#include "job.h"
#include "tuning.h"
#include "game.h"
#include "level.h"
#include "menus.h"
#include "progress.h"

#include "gui/gui_widget.h"
#include "gui/string_table.h"
#include "name_hash.h"
#include "pad_state.h"
#include "agl/agl.h"
#include "world/hud.h"
#include "world/hud3d.h"
#include "world/world.h"
#include "xmbl.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <map>
#include <vector>
#include <utility>

namespace cane::sly4 {
namespace {

constexpr auto kHud = "MapMenu";

}  // namespace

struct MapMenu::Impl {
    GameApp& app;
    LevelSession* level = nullptr;
    bool open = false, closing = false;
    int page = 0;   // 0 Map, 1 Status
    float time = 0;
    explicit Impl(GameApp& a) : app(a) {}

    // the HUDMap's 3DTextObjects (FUN_0035ca00): their text widget (parentFrame2D.textFrame2D.text2D) and frame, by iD
    // (the two without one by their parent frame: Pan, Zoom); FUN_00384ee4 sets a text by its iD
    struct Msg {
        gui::Widget* msg = nullptr;
        gui::Widget* frame = nullptr;
    };
    std::map<std::string, Msg> msgs;
    void bindTexts(const ape::Hud& hud) {
        msgs.clear();
        for (ape::XmbNode t = hud.node.FirstChild("3DTextObject"); t; t = t.NextSibling("3DTextObject")) {
            const char* id = t.GetString("iD");
            const char* pf = t.GetString("parentFrame2D");
            const char* tf = t.GetString("textFrame2D");
            const char* t2 = t.GetString("text2D");
            if (!pf || !tf || !t2) continue;
            std::string key = id ? id : pf;
            if (!id)
                if (const size_t dot = key.rfind('.'); dot != std::string::npos) key = key.substr(dot + 1);
            Msg m;
            m.frame = gui::Gui_Find(std::string(pf) + "." + tf);
            m.msg = m.frame ? m.frame->Find(t2) : nullptr;
            msgs[key] = m;
        }
    }
    void text(const std::string& key, const std::string& s) {
        if (const auto it = msgs.find(key); it != msgs.end() && it->second.msg) it->second.msg->SetString(s);
    }
    void frameVisible(const std::string& key, bool on) {
        if (const auto it = msgs.find(key); it != msgs.end() && it->second.frame) it->second.frame->SetVisible(on);
    }
    std::map<std::string, std::string> status;   // the Status page's texts by iD
    int switching = 0;   // a page clip plays (MapMenu_Status +1 / MapMenu_Map -1, FUN_00386768's states 6 / 5)
    void showPage() {
        // the Map page's texts (the level's title, Zoom / Pan, $STR_MAP_NOT_AVAILABLE) and the Status page's (FUN_00385008);
        // each page's frames only with it (the counters' DivideLine "/" is a static part of their frames: RPCS3's Map
        // page has none of them)
        const bool mapPage = page == 0, statusPage = page == 1;
        for (const char* k : {"LevelTitle", "Zoom", "Pan"}) frameVisible(k, mapPage);
        frameVisible("NotAvailable", mapPage && !hasMap);
        for (const auto& [key, t] : status) {
            text(key, t);
            frameVisible(key, statusPage);
        }
    }
    bool hasMap = false;

    // ---- the map (the HUDMap runtime, FUN_00356ba0 / 00385008 / 00387188 / 00388070 / 00389570) ----
    // the level's map sections: STATIC_MapNodeUL_NN / UR / LL / LR (the def's node names + "_%02d", NN from 01 while UL
    // and LR are there, up to 10), each with its material (MapMaterial, then MapMaterial + "2" ...: the level's own
    // Mat_Map, JPVillage_C in Japan's Village) on the HUD's STATIC_MapMenuMapUL .. LR quad
    struct Section {
        world::Vec3 node[4]{};    // UL, UR, LL, LR (world)
        bool hasUR = false, hasLL = false;
        std::string material;     // "" none in the level ($STR_MAP_NOT_AVAILABLE)
    };
    std::vector<Section> sections;
    int section = 0;
    float lowY = -3.4e38f, highY = 3.4e38f;   // the section's height range (+0x1ec / +0x1f0)
    std::string quadPart[4];                  // the HUD's map quad parts (h_624ced18 UL, h_624ced1e UR, h_624ceaea LL, h_624ceaf0 LR)
    std::string playerGeom, enemyGeom;        // h_5ccad404 STATIC_MapMenuPlayer, h_1395597c Static_RadarBlip
    uint8_t mapColour[4]{255, 255, 255, 255}; // MapColor
    float enemyColour[4]{1, 0, 0, 1};         // EnemyColor
    float playerColour[4]{1, 1, 1, 1};        // the character's (FUN_004883e0: its marker type's colour)
    // the texture window (+0x220 centre, +0x238 zoom, +0x23c..+0x248 u0 v0 u1 v1) and the world / quad sizes
    float cu = 0, cv = 0, zoom = 3, uv[4]{0, 0, 1, 1};
    float depth = 1;            // +0x22c: the section's z extent (both u and v are divided by it)
    float quadAspect = 0;       // +0x230 / +0x234: the HUD quad's width over its height (0 until its parts are placed)
    bool havePlayer = false;
    float player[3]{}, yaw = 0;
    std::vector<std::array<float, 3>> foes;
    int shownFoes = 0;

    float tune(const char* key, float def) const { return app.GameTuning().Float(key, def); }
    // FUN_00387e98: a world point's place in the texture (the projections on UL -> UR and UL -> LL when the section has
    // them, else |x - UL.x|, |z - UL.z|; both over the section's z extent)
    void toUv(const float p[3], float* u, float* v) const {
        const Section& s = sections[size_t(section)];
        const world::Vec3& o = s.node[0];
        if (s.hasUR && s.hasLL) {
            auto along = [&](const world::Vec3& to) {
                const float d[3] = {to[0] - o[0], to[1] - o[1], to[2] - o[2]};
                const float n = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
                return n > 0 ? std::fabs(((p[0] - o[0]) * d[0] + (p[1] - o[1]) * d[1] + (p[2] - o[2]) * d[2]) / n) : 0.0f;
            };
            *u = along(s.node[1]), *v = along(s.node[2]);
        } else {
            *u = std::fabs(p[0] - o[0]), *v = std::fabs(p[2] - o[2]);
        }
        *u /= depth, *v /= depth;
    }
    // FUN_00387b00: a texture point's place on the HUD quad (UL + s (UR - UL) + t (LL - UL), s / t its place in the
    // window) and the quad's frame (x along UL -> UR, y along LL -> UL)
    bool quadFrame(world::Vec3 q[4]) const {
        for (int k = 0; k < 4; ++k) {
            agl::Mat4 m;
            if (!world::Hud3D_PartWorld(kHud, quadPart[k], &m)) return false;
            q[k] = {m.at(0, 3), m.at(1, 3), m.at(2, 3)};
        }
        return true;
    }
    agl::Mat4 onQuad(const world::Vec3 q[4], float u, float v, float turn) const {
        const float s = (u - uv[0]) / std::max(1e-6f, uv[2] - uv[0]), t = (v - uv[1]) / std::max(1e-6f, uv[3] - uv[1]);
        auto norm = [](world::Vec3 a) {
            const float n = std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
            if (n > 0) a[0] /= n, a[1] /= n, a[2] /= n;
            return a;
        };
        auto cross = [](const world::Vec3& a, const world::Vec3& b) {
            return world::Vec3{a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
        };
        const world::Vec3 x = norm({q[1][0] - q[0][0], q[1][1] - q[0][1], q[1][2] - q[0][2]});
        world::Vec3 y = norm({q[0][0] - q[2][0], q[0][1] - q[2][1], q[0][2] - q[2][2]});
        const world::Vec3 z = norm(cross(x, y));
        y = cross(z, x);
        // the marker turned about the quad's normal (FUN_0056a490 (angle - pi / 2)), then the frame
        const float c = std::cos(turn), sn = std::sin(turn);
        agl::Mat4 m;
        for (int r = 0; r < 3; ++r) {
            m.at(r, 0) = x[size_t(r)] * c + y[size_t(r)] * sn;
            m.at(r, 1) = -x[size_t(r)] * sn + y[size_t(r)] * c;
            m.at(r, 2) = z[size_t(r)];
            m.at(r, 3) = q[0][size_t(r)] + s * (q[1][size_t(r)] - q[0][size_t(r)]) + t * (q[2][size_t(r)] - q[0][size_t(r)]);
        }
        return m;
    }
    // FUN_00385008's window around a texture point at the current zoom (v: 1 / zoom tall, u: the quad's aspect / zoom wide)
    void window() {
        const float h = 1.0f / zoom, w = (quadAspect > 0 ? quadAspect : 1.0f) / zoom;
        uv[0] = cu - w * 0.5f, uv[2] = cu + w * 0.5f, uv[1] = cv - h * 0.5f, uv[3] = cv + h * 0.5f;
    }
    // the backdrop (FUN_00389570's first quad: the HUDMap's BgMaterial on its TLPoint / TRPoint / BLPoint / BRPoint
    // parts with their VertColor, the texture's corners 0 0 .. 1 1)
    std::string bgMaterial, bgPart[4];
    uint8_t bgColour[4][4]{};
    // the Status page's episode mask (FUN_00388070: the EBOOT's table 0xf64f48, episode -> icon; the icon shown on the
    // HUD's mask slot h_a3dad21c, the others hidden)
    std::string maskSlot, maskIcon;
    // GameApp suspends the active HUDs on entry (FUN_00366e20), then resumes that list after the outro (FUN_00367018).
    std::vector<std::pair<std::string, bool>> suspended;
    void suspendHuds() {
        for (const auto& [name, hud] : ape::Hud_All()) {
            if (!hud || (!hud->shown && !hud->busy3D) || name == kHud) continue;
            const uint32_t hash = ape::HashName(name);
            // FX_AutoSave, LeftButton, RightButton and the fourth HUD excluded by the retail loop.
            if (hash == 0x39a21479u || hash == 0xb4d251f9u || hash == 0x8182782eu || hash == 0xc2ab44c8u) continue;
            suspended.emplace_back(name, hud->paused);
            ape::Hud_Pause(name, true);
            world::Hud3D_SetVisible(name, false);
        }
    }
    void resumeHuds() {
        for (const auto& [name, paused] : suspended) {
            ape::Hud_Pause(name, paused);
            world::Hud3D_SetVisible(name, true);
        }
        suspended.clear();
    }
    void loadMap(LevelSession& level, const ape::Hud& hud, const Job* job);
    void zoomPan(float dt, float ly, float rx, float ry);
    void drawMap();
    void hideBlips();
};

MapMenu::MapMenu(GameApp& app) : m(std::make_unique<Impl>(app)) {}
MapMenu::~MapMenu() { m->resumeHuds(); }
bool MapMenu::IsOpen() const { return m->open; }
bool MapMenu::BackdropActive() const { return m->open && !m->closing; }

void MapMenu::Open(LevelSession& level, const std::string& job, const std::string& goal, const Job* running) {
    if (!ape::Hud_Find(kHud)) {
        m->app.Trace("map: no MapMenu HUD in this level");
        return;
    }
    Impl& h = *m;
    h.level = &level;
    h.open = true, h.closing = false, h.page = 0, h.time = 0;
    const ape::Hud* hud = ape::Hud_Find(kHud);
    h.switching = 0;
    h.bindTexts(*hud);
    h.loadMap(level, *hud, running);
    // the texts (FUN_00385008; the $ keys are resolved as they are drawn)
    std::string title;
    if (const ape::XmblDocument* doc = level.Params())
        if (const ape::XmbNode p = doc->FindRoot("LevelParams"))
            if (const char* t = p.GetString("headlineString")) title = t;
    h.text("LevelTitle", title);
    h.text("NotAvailable", h.hasMap ? "" : "$STR_MAP_NOT_AVAILABLE");
    const progress::EpisodeInfo* e = flow::EpisodeOf(job);
    const progress::JobInfo* j = job.empty() ? nullptr : progress::Data().Job(job);
    h.status.clear();
    const progress::Completion c = progress::Percentages(progress::Current());
    char line[128];
    std::snprintf(line, sizeof line, "$STR_GAME_COMPLETE %d$STR_PERCENTAGE", int(std::floor(c.game)));
    h.status["GameComplete"] = line;
    if (!e) {
        h.status["EpisodeTitle"] = "$STR_EPISODE $STR_NONE";
        h.status["DateTitle"] = "";
        h.status["JobTitle"] = "$STR_JOB $STR_NONE";
        h.status["GoalTitle"] = "$STR_GOAL $STR_NONE";
        h.status["EpisodeComplete"] = "";
        for (const char* k : {"Masks", "Bottles", "Treasures", "Safes"}) {
            h.status[std::string(k) + "_Numerator"] = "$STR_NOT_AVAILABLE_01";
            h.status[std::string(k) + "_Denominator"] = "$STR_NOT_AVAILABLE_02";
        }
    } else {
        h.status["EpisodeTitle"] = "$STR_EPISODE " + e->title;
        h.status["DateTitle"] = e->timePeriod;
        h.status["JobTitle"] = "$STR_JOB " + (j ? j->title : std::string("$STR_NONE"));
        h.status["GoalTitle"] = "$STR_GOAL " + (goal.empty() ? std::string("$STR_NONE") : goal);
        const auto ec = c.episodes.find(e->id);
        std::snprintf(line, sizeof line, "$STR_EPISODE_COMPLETE %d$STR_PERCENTAGE", ec == c.episodes.end() ? 0 : int(std::floor(ec->second)));
        h.status["EpisodeComplete"] = line;
        int bottles = 0, masks = 0, treas = 0, safe = 0;
        if (const auto it = progress::Current().episodes.find(e->id); it != progress::Current().episodes.end()) {
            for (uint32_t b = it->second.bottles; b; b &= b - 1) ++bottles;
            for (const std::string& k : e->masks) masks += it->second.masks.count(k) ? 1 : 0;
            for (const std::string& k : e->treasures) treas += it->second.treasures.count(k) ? 1 : 0;
            safe = (it->second.safe & 7) == 3;
        }
        // the masks always; the bottles, treasures and safe only in an episode with treasures (FUN_002daa54)
        const bool any = !e->treasures.empty();
        auto pair = [&](const char* what, int have, int total, bool shown) {
            h.status[std::string(what) + "_Numerator"] = shown ? std::to_string(have) : std::string("$STR_NOT_AVAILABLE_01");
            h.status[std::string(what) + "_Denominator"] = shown ? std::to_string(total) : std::string("$STR_NOT_AVAILABLE_02");
        };
        pair("Masks", masks, int(e->masks.size()), true);
        pair("Bottles", bottles, e->bottles, any);
        pair("Treasures", treas, int(e->treasures.size()), any);
        pair("Safes", safe, 1, any);
    }
    h.suspendHuds();
    ape::Hud_Show(kHud);
    ape::Hud_LifetimeSounds(kHud, "intro");
    ape::Hud_Hide("RightButton");
    ape::Hud_Show("LeftButton", kBackPrompt, 0);
    {
        const float corners[4] = {0, 0, 1, 1};
        if (!h.bgMaterial.empty()) world::Hud3D_SetQuad(kHud, "Bg", h.bgPart, h.bgMaterial, corners, h.bgColour);
    }
    // (the episode: the job's, else the one whose levels hold this level: the hideout, the hub)
    if (!e)
        for (const progress::EpisodeInfo& x : progress::Data().episodes)
            if (x.hideout == level.Name() || std::find(x.levels.begin(), x.levels.end(), level.Name()) != x.levels.end()) {
                e = &x;
                break;
            }
    static const char* const kMaskIcons[7][2] = {
        {"Paris Prologue", "STATIC_MapMenuMaskIconPA"}, {"Japan", "STATIC_MapMenuMaskIconJP"}, {"West", "STATIC_MapMenuMaskIconWW"},
        {"IceAge", "STATIC_MapMenuMaskIconIA"},         {"England", "STATIC_MapMenuMaskIconEN"}, {"Arabia", "STATIC_MapMenuMaskIconAR"},
        {"Paris Epilogue", "STATIC_MapMenuMaskIconPA"}};
    h.maskIcon.clear();
    for (const auto& row : kMaskIcons) {
        world::Hud3D_SetPartHidden(kHud, row[1], true, true);
        if (e && e->id == row[0]) h.maskIcon = row[1];
    }
    h.showPage();
    m->app.Trace("map: open (%s, map %s, section %d of %zu, uv %.3f %.3f, %zu guards, episode %s, mask %s)", title.c_str(),
                 h.hasMap ? h.sections[size_t(h.section)].material.c_str() : "none", h.section, h.sections.size(), h.cu, h.cv, h.foes.size(),
                 e ? e->id.c_str() : "-", h.maskIcon.c_str());
}

void MapMenu::Update(float dt, uint32_t pressed, float lx, float ly, float rx, float ry) {
    (void)lx;
    Impl& h = *m;
    if (!h.open) return;
    if (h.closing) {
        ape::Hud_Update(dt);
        h.showPage();
        if (world::Hud3D_Phase(kHud) == 4) return;
        h.resumeHuds();
        h.open = h.closing = false;
        h.app.Trace("map: closed");
        return;
    }
    h.time += dt;
    // a page clip done (FUN_00386768: state 6 -> the Status page's state 4, state 5 -> the Map page's state 3)
    if (h.switching && !world::Hud3D_ClipPlaying(kHud)) h.switching = 0;
    if (h.page == 0 && !h.switching && h.time >= 0.25f) h.zoomPan(dt, ly, rx, ry);
    ape::Hud_Update(dt);
    // (Hud_Update shows every text frame of a shown HUD again: the page's frames after it)
    h.showPage();
    h.drawMap();
    {
        agl::Mat4 slot;
        const bool at = !h.maskIcon.empty() && world::Hud3D_PartWorld(kHud, h.maskSlot, &slot, true);
        world::Hud3D_SetCopy(kHud, "MaskIcon", h.maskIcon, at ? &slot : nullptr);
    }
    if (h.time < 0.25f) return;
    if (pressed & (ape::Pad_Circle | ape::Pad_Select)) {
        h.hideBlips();
        ape::Hud_LifetimeSounds(kHud, "outro");
        ape::Hud_Hide(kHud);
        ape::Hud_Hide("LeftButton");
        h.closing = true;
        h.app.Trace("map: closing");
        return;
    }
    // right: the Status page (MapMenu_Status), left: back to the Map (MapMenu_Map) (FUN_00387188 / FUN_00386768 state 4;
    // RPCS3 mp1: d-pad right turns to Status, L1 / R1 do nothing)
    const int want = h.switching ? -1 : (pressed & ape::Pad_Right) && h.page == 0 ? 1 : (pressed & ape::Pad_Left) && h.page == 1 ? 0 : -1;
    if (want >= 0) {
        const ape::Hud* hud = ape::Hud_Find(kHud);
        if (world::Hud3D_PlayClip(kHud, hud->prefix + (want == 1 ? "_Status" : "_Map"))) {
            h.page = want;
            h.switching = want == 1 ? 1 : -1;
            h.showPage();
            h.drawMap();
            h.app.Trace("map: page %s", h.page ? "status" : "map");
        }
    }
}

}  // namespace cane::sly4

namespace cane::sly4 {

// FUN_00356ba0 (the runtime's set-up) and FUN_00385008 (the open): the sections, the section the player is in (the
// first whose next section's UL node is above the player), the window centred on the player at Hud.Map.ZoomDefault
void MapMenu::Impl::loadMap(LevelSession& level, const ape::Hud& hud, const Job* job) {
    sections.clear();
    section = 0, lowY = -3.4e38f, highY = 3.4e38f;
    const ape::XmbNode& d = hud.node;
    auto str = [&](uint32_t key) { const char* v = d.GetString(key); return std::string(v ? v : ""); };
    const std::string nodes[4] = {str(0xc86b54edu), str(0x05d0b873u), str(0x7a962d3fu), str(0xb7fb90c5u)};
    quadPart[0] = str(0x624ced18u), quadPart[1] = str(0x624ced1eu), quadPart[2] = str(0x624ceaeau), quadPart[3] = str(0x624ceaf0u);
    playerGeom = str(0x5ccad404u), enemyGeom = str(0x1395597cu);
    const std::string material = d.GetString("MapMaterial") ? d.GetString("MapMaterial") : "";
    // (FUN_004fa01c: colour attributes, RGBA)
    static const uint8_t white[4] = {255, 255, 255, 255}, red[4] = {255, 0, 0, 255};
    d.GetColour(ape::HashName("MapColor"), mapColour, white);
    uint8_t c[4];
    d.GetColour(0x894ac0dbu, c, red);   // EnemyColor
    for (int k = 0; k < 4; ++k) enemyColour[k] = c[k] / 255.0f;
    bgMaterial = d.GetString("BgMaterial") ? d.GetString("BgMaterial") : "";
    const char* points[4] = {"TLPoint", "TRPoint", "BLPoint", "BRPoint"};
    for (int k = 0; k < 4; ++k) {
        bgPart[k].clear();
        std::fill_n(bgColour[k], 4, uint8_t(255));
        if (const ape::XmbNode n = d.FirstChild(points[k])) {
            if (const char* nm = n.GetString("Name")) bgPart[k] = nm;
            n.GetColour(ape::HashName("VertColor"), bgColour[k], white);
        }
    }
    maskSlot = str(0xa3dad21cu);
    for (int i = 1; i <= 10; ++i) {
        Section sec;
        bool have[4]{};
        for (int k = 0; k < 4; ++k) {
            char name[96];
            std::snprintf(name, sizeof name, "%s_%02d", nodes[k].c_str(), i);
            world::Mat4 m;
            if (!nodes[k].empty() && level.World().PointWorld(name, &m)) have[k] = true, sec.node[k] = {m.at(0, 3), m.at(1, 3), m.at(2, 3)};
        }
        if (!have[0] || !have[3]) break;
        sec.hasUR = have[1], sec.hasLL = have[2];
        // (the material by its name among the loaded ones: MapMaterial for the first, "%s%d" with i for the others)
        const std::string mat = i == 1 ? material : material + std::to_string(i);
        if (!material.empty() && world::Hud3D_HasMaterial(mat)) sec.material = mat;
        sections.push_back(sec);
    }
    havePlayer = false;
    foes.clear();
    if (job && job->PlayerPosition()) {
        havePlayer = true;
        std::copy_n(job->PlayerPosition(), 3, player);
        yaw = job->PlayerYaw();
        foes = job->Foes();
        uint8_t c[4];
        if (level.CharacterColour(job->PlayerActor(), c))
            for (int k = 0; k < 4; ++k) playerColour[k] = c[k] / 255.0f;
    }
    const float py = havePlayer ? player[1] : 0.0f;
    for (size_t i = 1; i < sections.size(); ++i) {
        if (py <= sections[i].node[0][1]) break;
        section = int(i);
        lowY = sections[i].node[0][1];
        highY = i + 1 < sections.size() ? sections[i + 1].node[0][1] : 3.4e38f;
    }
    if (!sections.empty() && sections.size() == 1) lowY = -3.4e38f, highY = 3.4e38f;
    if (section == 0 && sections.size() > 1) highY = sections[1].node[0][1];
    hasMap = !sections.empty() && !sections[size_t(section)].material.empty();
    if (!hasMap) return;
    const Section& sec = sections[size_t(section)];
    depth = std::max(1e-3f, std::fabs(sec.node[0][2] - sec.node[3][2]));
    zoom = tune("Hud.Map.ZoomDefault", 3.0f);
    const float origin[3] = {0, 0, 0};
    toUv(havePlayer ? player : origin, &cu, &cv);
    quadAspect = 0;
    window();
}

// FUN_00387188: the left stick zooms (Hud.Map.ZoomStep a second, between ZoomMin and ZoomMax), the right stick pans
// (Hud.Map.PanStep windows a second), the window kept on the texture (Hud.Map.UVBuffer / zoom of it inside)
void MapMenu::Impl::zoomPan(float dt, float ly, float rx, float ry) {
    if (!hasMap) return;
    // (the HUD quad's aspect, +0x230 / +0x234: from its parts once placed)
    if (quadAspect <= 0) {
        world::Vec3 q[4];
        if (!quadFrame(q)) return;
        const float w = std::fabs(q[0][0] - q[3][0]), hgt = std::fabs(q[0][1] - q[3][1]);
        if (hgt <= 0) return;
        quadAspect = w / hgt;
    }
    const float zmin = tune("Hud.Map.ZoomMin", 1.0f), zmax = tune("Hud.Map.ZoomMax", 5.0f);
    // (the stick's up is -1 in the original's axis read as in ours: up zooms in, RPCS3 mp1)
    zoom = std::clamp(zoom - tune("Hud.Map.ZoomStep", 1.25f) * dt * ly, zmin, zmax);
    window();
    const float width = std::fabs(uv[2] - uv[0]), height = std::fabs(uv[3] - uv[1]);
    const float step = tune("Hud.Map.PanStep", 0.4f) * dt;
    // (both axes move by the window's width, as the original)
    cu += rx * step * width, cv += ry * step * width;
    window();
    const float buffer = tune("Hud.Map.UVBuffer", 1.0f) / zoom, top = 1.0f - buffer;
    auto keep = [&](int lo, int hi, float* c, float size) {
        if (uv[lo] > top) {
            const float d = uv[lo] - top;
            uv[lo] -= d, uv[hi] -= d, *c -= d;
        }
        if (uv[lo] < buffer - size) {
            const float d = uv[lo] - (buffer - size);
            uv[lo] -= d, uv[hi] -= d, *c -= d;
        }
    };
    keep(0, 2, &cu, width);
    keep(1, 3, &cv, height);
}

void MapMenu::Impl::hideBlips() {
    world::Hud3D_SetCopy(kHud, "MaskIcon", maskIcon, nullptr);   // (it follows its slot only while the menu updates)
    world::Hud3D_SetCopy(kHud, "MapBlipPlayer_01", playerGeom, nullptr);
    for (int i = 0; i < shownFoes; ++i) {
        char key[32];
        std::snprintf(key, sizeof key, "MapBlipEnemy_%02d", i + 1);
        world::Hud3D_SetCopy(kHud, key, enemyGeom, nullptr);
    }
    shownFoes = 0;
    world::Hud3D_SetQuad(kHud, "Map", quadPart, "", uv, nullptr);
}

// FUN_00389570 (the picture between the HUD quad's parts in MapColor) and FUN_00388070 (the blips: the player's arrow
// in the character's colour turned to its heading, the guards in EnemyColor; only those inside the window and in the
// section's height range)
void MapMenu::Impl::drawMap() {
    // (the picture in the states after the intro, also while the page clips move it with its parts: FUN_00389570; the
    // blips only on the Map page's state 3: FUN_00388070)
    const bool on = open && hasMap && world::Hud3D_Phase(kHud) == 3;
    if (!on) {
        hideBlips();
        return;
    }
    uint8_t corner[4][4];
    for (auto& c : corner) std::copy_n(mapColour, 4, c);
    world::Hud3D_SetQuad(kHud, "Map", quadPart, sections[size_t(section)].material, uv, corner, true);   // (clamped: the clone's vf10 (3, 3))
    if (page != 0 || switching) {
        world::Hud3D_SetCopy(kHud, "MapBlipPlayer_01", playerGeom, nullptr);
        for (int i = 0; i < shownFoes; ++i) {
            char key[32];
            std::snprintf(key, sizeof key, "MapBlipEnemy_%02d", i + 1);
            world::Hud3D_SetCopy(kHud, key, enemyGeom, nullptr);
        }
        shownFoes = 0;
        return;
    }
    world::Vec3 q[4];
    if (!quadFrame(q)) return;
    auto inside = [&](float u, float v) { return uv[0] <= u && u <= uv[2] && uv[1] <= v && v <= uv[3]; };
    float u = 0, v = 0;
    bool shown = false;
    if (havePlayer && !playerGeom.empty() && lowY <= player[1] && player[1] < highY) {
        toUv(player, &u, &v);
        if (inside(u, v)) {
            const float ahead[3] = {player[0] + std::sin(yaw), player[1], player[2] + std::cos(yaw)};
            float u2 = 0, v2 = 0;
            toUv(ahead, &u2, &v2);
            const float turn = std::atan2(-(v2 - v), u2 - u) - 1.5707964f;
            const agl::Mat4 m = onQuad(q, u, v, turn);
            world::Hud3D_SetCopy(kHud, "MapBlipPlayer_01", playerGeom, &m, playerColour);
            shown = true;
        }
    }
    if (!shown) world::Hud3D_SetCopy(kHud, "MapBlipPlayer_01", playerGeom, nullptr);
    int n = 0;
    for (const auto& f : foes) {
        if (n >= 32 || enemyGeom.empty()) break;
        if (!(lowY <= f[1] && f[1] < highY)) continue;
        toUv(f.data(), &u, &v);
        if (!inside(u, v)) continue;
        const agl::Mat4 m = onQuad(q, u, v, 0);
        char key[32];
        std::snprintf(key, sizeof key, "MapBlipEnemy_%02d", ++n);
        world::Hud3D_SetCopy(kHud, key, enemyGeom, &m, enemyColour);
    }
    for (int i = n; i < shownFoes; ++i) {
        char key[32];
        std::snprintf(key, sizeof key, "MapBlipEnemy_%02d", i + 1);
        world::Hud3D_SetCopy(kHud, key, enemyGeom, nullptr);
    }
    shownFoes = n;
}

}  // namespace cane::sly4
