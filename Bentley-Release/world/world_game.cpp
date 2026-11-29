// The world in the game: the FrontEnd level's mechanic (Bentley's Arcade and its street: the EBOOT's class C8e1b48,
// LevelParams <Mechanic Type="FrontEnd" ControlScript="FrontEndManager">), the world's frame behind the GUI, and the
// way from a cabinet into a minigame's level. notes/WORLD.md.
#include "ape/perfzones.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>

#include <GLFW/glfw3.h>

#include "../agl/agl_internal.h"
#include "../ape/ape.h"
#include "../ape/core.h"
#include "../ape/rng.h"
#include "../ape/tune.h"
#include "../game/arcade.h"
#include "../game/game.h"
#include "../game/debugmenu.h"
#include "../middleware/sound.h"
#include "../physics/bphys_math.h"
#include "../ui/gui_widget.h"
#include "../game/gui.h"
#include "../game/alterego.h"
#include "../game/save.h"
#include "../game/sparkrunner.h"
#include "../game/systemcracker.h"
#include "hud3d.h"
#include "world.h"

namespace game {
using world::Mat4;

namespace {
uint32_t H(const char* s) { return ape::HashName(s); }
struct Vignette {                      // LevelParams <VignetteEntity> (the table at 0xe2ac1c, 0x82 bytes each)
    std::string def, spawn, anim, name;
    bool alwaysVisible = false;        // +0x80
    bool animCorrection = false;       // +0x81
    int entity = -1;                   // this+0xbc
    world::Mat4 at;                    // its spawn point (this+0xd0)
};
struct VignetteScript {                // LevelParams <Vignette Name script Suffix> (0xe2c06c, 0x50 bytes each)
    std::string name, script;
    char suffix = 'A';                 // +0x48
};
struct Mechanic {
    bool started = false;
    std::vector<Vignette> vignettes;
    std::vector<VignetteScript> scripts;
    std::vector<int> order;            // this+0xe4: the vignette scripts in play order (FUN_002e5e38 shuffles it)
    int vignette = 0;                  // this+0xfc: the index in `order` playing
    float vignetteTimer = 0;           // this+0x90
    Director* vignetteFx = nullptr;    // this+0x78: "Vignette<c>_FX"
    std::vector<int> indoor;           // this+0x64: IndoorEntities' objects' entities (FUN_002e60d4)
    Director* indoorDirector = nullptr;   // this+0x60
    Director* shot = nullptr;          // the exterior camera shot's script (this+0x100)
    int outsideCamera = 0;             // this+0x104
    int outsideCameras = 5;            // DAT_00e789a4: ExteriorView01..05 (LevelParams <Mechanic h_642a6ca8="5">)
    // Dimitri behind the prize counter (FUN_002e9858): his fade (the fader at this+0x94: value +0xb0, target +0xac,
    // from +0xa8, time +0x98; 0.5 s) and the counter clip last played (this+0x108)
    float fade = 1, fadeFrom = 1, fadeTo = 1, fadeTime = 0;
    int counter = 0;
    bool arcadeOpen = false;           // the menu was up before this frame
    std::string arcade;                // h_89a3e693 arcade="SystemCracker": the cabinet whose game menu is up
    std::string scoreReturnState;
    std::vector<std::pair<std::string, std::string>> games;   // the arcade's <Game Job Title>
    ape::ApeLevel minigame;            // the level entered from a cabinet
    std::vector<LevelXmb> minigameXmbs;
};
Mechanic g_m;

// ---- the prize counter (LevelParams <Prize X Y Coins Prize Package ZoomTitle ZoomMessage UnlockedMessage
// LockedMessage ZoomRotate>; the cells at 0xe789c0: 15 x 5, 0x1180 per X, 0x380 per Y) and its menu (C8e1be0:
// vf5c / vf64, FUN_002f0d58 the select mode, FUN_002eff48 the zoom, FUN_002ee168 a cell's texts, FUN_002ee530 the
// shelf from the save, FUN_002f0a68 the camera)
struct PrizeCell {
    bool exists = false;               // +0x00
    bool locked = true;                // +0x01: the package stands on the shelf
    int coins = 0;                     // +0x16c: the tokens it needs (0: a "?" block's prize)
    std::string prize, package, zoomTitle, zoomMessage, unlockedMessage, lockedMessage;
    float zoomRotate[3]{0, 0, 0};
    int prizeEnt = -1, packageEnt = -1;
    world::Mat4 prizeAt, packageAt;
};
struct PrizeMenu {
    PrizeCell cells[save::kPrizeX][save::kPrizeY];
    bool open = false;
    bool openCamDone = false;          // the opening move's OnCameraDone sent (FUN_002ecf60, state 6 -> 7)
    int mode = 0;                      // +0xf8: 0 select, 1 zoom, 2 leaving
    int x = 0, y = 0;                  // +0x48 / +0x4c
    float camT = 1;                    // +0xfc: the camera's move to the selected row
    world::Mat4 camFrom, camTo;
    float zoomT = 0;
    bphys::Quat orbit;
    ape::MouseOrbit mouseOrbit;
    bool zoomSettled = false;
    bool stickUsed = false;            // +0x109: the stick turned the zoomed prize (its spin stops)
    float leaveT = 0;
    float activeT = -1;                // (vf24: the menu starts 0.2 s after the control script activates it)
    uint32_t generation = 0;           // the save block the shelf shows
    int indicator = -1, indicatorLock = -1;
    bool savedCam = false;
    world::Mat4 savedCamWorld;
    int sparkles = -1;                 // STATIC_PrizeSparkles adopted (the zoom's particles), -2: not in the level
    int accentLight = -1;
};
PrizeMenu g_pm;

Director* manager() { return Director_Find("FrontEndManager"); }
std::string attr(const ape::XmbNode& n, const char* a) {
    const char* s = n.GetString(a);
    return s ? s : "";
}
uint32_t location() {
    Director* d = manager();
    if (!d) return 0;
    const auto it = d->vars.ints.find(H("Location"));
    return it == d->vars.ints.end() ? 0 : uint32_t(it->second);
}
void setLocation(const char* loc) {
    if (Director* d = manager()) d->vars.ints[H("Location")] = int32_t(H(loc));
}
// the street's locations (FUN_002e9628 / FUN_002e9858 / FUN_002e8c88)
bool outside(uint32_t loc) {
    for (const char* s : {"outsideStart", "Outside", "Start", "FrontEndIntro", "FrontEndPlay", "Title"})
        if (loc == H(s)) return true;
    return false;
}
bool basement(uint32_t loc) { return loc == H("basementStart") || loc == H("Basement"); }
world::Entity* entity(int id) { return world::Current().Get(id); }
void setVisible(int id, bool on) {
    if (world::Entity* e = entity(id)) world::Current().SetVisible(*e, on);
}
// FUN_000960c0: the entity's animation has ended (or it has none)
bool animDone(int id) {
    const world::Entity* e = entity(id);
    return !e || !e->player.clip || e->player.done;
}
void stopAnim(int id) {
    if (world::Entity* e = entity(id)) world::Current().StopAnim(*e);
}
// FUN_00395188: a script's called children end (no OnCallScriptEnd)
void stopChildren(Director* d) {
    for (Director* o : Director_All())
        if (o->caller == d && !o->ended) stopChildren(o), Director_Stop(o);
}
// the lifetime script of an indoor entity through the location's states (FUN_002e813c)
void lifetimeStates(int id, std::initializer_list<const char*> states) {
    world::Entity* e = entity(id);
    if (!e || !e->lifetime) return;
    Director& lifetime = *e->lifetime;
    stopChildren(&lifetime);
    if (lifetime.name == "BentleyHackPack_Lifetime") {
        // Leaving the basement ends the band and any instrument fade still in progress.
        for (const char* slot : {"Keyboard", "Hologram", "Keytar"}) {
            const uint32_t key = H(slot);
            auto spawned = lifetime.slotSpawns.find(key);
            if (spawned == lifetime.slotSpawns.end()) continue;
            const int prop = spawned->second;
            lifetime.slotSpawns.erase(spawned);
            if (lifetime.Object(slot) == prop) lifetime.objects[key] = -1;
            std::erase(lifetime.spawned, prop);
            world::Current().Remove(prop);
        }
    }
    for (const char* s : states) lifetime.ChangeState(s);
}
void vignettesVisible(bool all) {
    for (const Vignette& v : g_m.vignettes) setVisible(v.entity, all || v.alwaysVisible);
}
void indoorVisible(bool on) {
    for (int id : g_m.indoor) setVisible(id, on);
}

// FUN_002e5e38: the vignette scripts' play order, shuffled with the game's RNG (a double step per swap)
void shuffleVignettes() {
    const uint32_t n = uint32_t(g_m.scripts.size());
    g_m.order.resize(n);
    for (uint32_t i = 0; i < n; ++i) g_m.order[i] = int(i);
    ape::Rng& r = ape::GameRng();
    for (uint32_t k = 0; k < n; ++k) {
        const uint32_t s = r.state;
        const uint32_t lo1 = (ape::Rng::rotl(s, 4) + ape::Rng::rotl(s, 16)) ^ 0x87654321u;
        uint32_t j = ape::Rng::rotl(lo1, 16) % n;
        const uint32_t i = s % n;
        const uint32_t lo2 = (ape::Rng::rotl(lo1, 20) + lo1) ^ 0x87654321u;
        r.last16 = lo2 & 0xffff;
        r.state = ape::Rng::rotl(lo2, 16);
        if (j == i && ++j >= n) j = 0;
        std::swap(g_m.order[i], g_m.order[j]);
    }
    ape::TraceCall("FE_ShuffleVignettes", "%08x", r.state);
}

// FUN_002ea038: vignette `index` of the order: its FX script, every vignette entity back at its spawn point playing
// FrontEnd_Exterior_<AnimSuffix>_Vignette_<c> (or its clip Vignette<c>); the ones without one hidden (unless
// AlwaysVisible)
void startVignette(int index) {
    if (g_m.vignetteFx) Director_Stop(g_m.vignetteFx), g_m.vignetteFx = nullptr;
    g_m.vignette = index;
    g_m.vignetteTimer = 0;
    if (index >= int(g_m.order.size())) g_m.vignette = index = 0;
    if (g_m.order.empty()) return;
    const char c = g_m.scripts[size_t(g_m.order[size_t(index)])].suffix;
    ape::TraceCall("FE_StartVignette", "%c %08x", c, ape::GameRng().state);
    char name[96];
    std::snprintf(name, sizeof name, "Vignette%c_FX", c);
    g_m.vignetteFx = Director_Start(name);
    world::World& w = world::Current();
    for (Vignette& v : g_m.vignettes) {
        world::Entity* e = entity(v.entity);
        if (!e) continue;
        w.StopAnim(*e);
        w.SetVisible(*e, true);
        e->base = v.at;
        std::snprintf(name, sizeof name, "FrontEnd_Exterior_%s_Vignette_%c", v.anim.c_str(), c);
        char clip[16];
        std::snprintf(clip, sizeof clip, "Vignette%c", c);
        const bool played = (w.Anims().Find(name) && w.PlayAnim(*e, name, 1, 0, world::EndState::Hold, true)) ||
                            (e->animSet && e->animSet->clips.count(ape::HashName(clip)) && w.PlayAnim(*e, clip, 1, 0, world::EndState::Hold, true));
        if (!played) {
            w.StopAnim(*e);
            if (!v.alwaysVisible) w.SetVisible(*e, false);
        }
    }
}

// FUN_002ea71c: outside, the next vignette once every vignette entity's animation has ended (a new order after the
// last one)
void updateVignettes(float dt) {
    const uint32_t loc = location();
    if (loc != H("Outside") && loc != H("outsideStart")) return;
    for (const Vignette& v : g_m.vignettes)
        if (v.entity > 0 && !animDone(v.entity)) {
            g_m.vignetteTimer = std::min(g_m.vignetteTimer + dt, 1.0f);   // (the AnimCorrection blend: not ported)
            return;
        }
    int next = g_m.vignette + 1;
    if (next >= int(g_m.order.size())) shuffleVignettes(), next = 0;
    startVignette(next);
}

// FUN_002e94b0: the outside camera N (its 6-frame clip played back at -1000: held on its first frame) and its shot
// script (RippleWipe after 8 s)
void setOutsideCamera(int n) {
    if (n < 0 || n >= g_m.outsideCameras) return;
    ape::TraceCall("FE_SetOutsideCamera", "%d %08x", n, ape::GameRng().state);
    if (g_m.shot) Director_Stop(g_m.shot), g_m.shot = nullptr;
    char name[64];
    std::snprintf(name, sizeof name, "FrontEnd_Camera_ExteriorView0%i", n + 1);
    world::Current().PlayCamera(name, -1000.0f, 0);
    g_m.outsideCamera = n;
    std::snprintf(name, sizeof name, "ExteriorCamShot0%i", n + 1);
    g_m.shot = Director_Start(name);
}

// FUN_002e9628: outside, the next exterior shot (a different one) once the current one's script is over
void updateOutsideCamera() {
    if (!outside(location()) || !g_m.shot || !g_m.shot->Finished()) return;
    int n = int(ape::GameRng().Mod(uint32_t(g_m.outsideCameras)));
    if (n == g_m.outsideCamera) ++n;
    if (n >= g_m.outsideCameras) n = 0;
    // BENTLEY_FE_SHOTS=0,4,...: the shots an RPCS3 run picked (hp_boot_compare.py --hub), to line the pictures up (the
    // original draws its RNG for other things between the picks)
    static int forced = 0;
    if (const char* f = std::getenv("BENTLEY_FE_SHOTS")) {
        std::vector<int> list;
        for (const char* p = f; p && *p; p = std::strchr(p, ','), p = p ? p + 1 : nullptr) list.push_back(std::atoi(p));
        if (size_t(forced + 1) < list.size()) n = list[size_t(forced + 1)];   // (the first one is the broadcast's)
        ++forced;
    }
    setOutsideCamera(n);
}

// FUN_002e9858: Dimitri fades out while the camera looks at the prizes (the control script's prize states) and plays
// CounterA..C at random (never the same twice) behind his counter inside
void updateDimitri(float dt) {
    const uint32_t loc = location();
    Director* m = manager();
    bool show = outside(loc) || basement(loc);
    if (!show) {
        const uint32_t st = m ? H(m->state.c_str()) : 0;
        show = st != H("PrizeViewCenter") && st != H("PrizeViewTransition") && st != H("PrizeZoomObject") && st != H("PrizeSelectObject");
    }
    const float target = show ? 1.0f : 0.0f;
    if (target != g_m.fadeTo) g_m.fadeTo = target, g_m.fadeFrom = g_m.fade, g_m.fadeTime = 0;
    g_m.fadeTime = std::min(g_m.fadeTime + dt, 0.5f);
    g_m.fade = g_m.fadeFrom + (g_m.fadeTo - g_m.fadeFrom) * (g_m.fadeTime / 0.5f);
    const int id = m ? m->Object("Dimitri") : -1;
    world::Entity* e = entity(id);
    if (!e) return;
    world::Current().SetAlpha(*e, g_m.fade);
    if (outside(loc) || basement(loc) || !animDone(id)) return;
    int c = int(ape::GameRng().Mod(3));
    if (c == g_m.counter && ++c > 2) c = 0;
    if (e->lifetime) e->lifetime->ChangeState("PlayerOn");
    static const char* const kCounter[3] = {"CounterA", "CounterB", "CounterC"};
    world::Current().PlayAnim(*e, kCounter[c], 1, 0, world::EndState::Hold, true);
    g_m.counter = c;
}

// FUN_002e813c: the location's transitions (the control script sets outsideStart / insideStart / basementStart)
void updateLocation() {
    const uint32_t loc = location();
    world::World& w = world::Current();
    if (loc == H("outsideStart")) {
        // the street: the vignette entities back at their points, the arcade's entities off and hidden
        for (const Vignette& v : g_m.vignettes) stopAnim(v.entity);
        for (const Vignette& v : g_m.vignettes)
            if (world::Entity* e = entity(v.entity)) e->base = v.at;
        if (g_m.indoorDirector) g_m.indoorDirector->ChangeState("disablePrep");
        setLocation("Outside");
        for (int id : g_m.indoor) lifetimeStates(id, {"fxOff", "BasementOff", "ArcadeOff", "PlayerOff"});
        indoorVisible(false);
        vignettesVisible(true);
    } else if (loc == H("insideStart")) {
        // (the indoor entities' lifetime scripts start at their first update: right after FrontEndMechanic_Start (back
        // from a minigame, FrontEnd_Resume) they are not running yet, and ArcadeOn / PlayerOn would be lost: Murray's
        // MurrayHackPack_Lifetime spawns his System Cracker cabinet in its "spawn" state, hidden, and shows both in
        // ArcadeOn / PlayerOn; the original's level has run for many frames by then)
        for (int id : g_m.indoor)
            if (const world::Entity* e = entity(id); e && e->lifetimePending) return;
        // the arcade: every indoor entity on (its cabinet and its play: ArcadeOn, PlayerOn)
        if (g_m.vignetteFx) Director_Stop(g_m.vignetteFx), g_m.vignetteFx = nullptr;
        if (g_m.indoorDirector) g_m.indoorDirector->ChangeState("enable");
        setLocation("Inside");
        for (int id : g_m.indoor)
            if (world::Entity* e = entity(id); e && e->lifetime && H(e->name.c_str()) != H("SecretCabinet_01")) {
                w.StopAnim(*e);
                lifetimeStates(id, {"fxOff", "BasementOff", "ArcadeOn", "PlayerOn"});
            }
        vignettesVisible(false);
        indoorVisible(true);
        g_m.counter = 0;
    } else if (loc == H("basementStart")) {
        // the basement band
        if (g_m.indoorDirector) g_m.indoorDirector->ChangeState("enable");
        setLocation("Basement");
        const int lastEntity = w.Entities().empty() ? -1 : w.Entities().back()->id;
        for (int id : g_m.indoor) {
            world::Entity* e = entity(id);
            if (!e) continue;
            if (e->lifetime) stopChildren(e->lifetime), e->lifetime->ChangeState("fxOff"), e->lifetime->ChangeState("ArcadeOn");
            if (H(e->name.c_str()) != H("SecretCabinet_01")) w.StopAnim(*e);
            if (e->lifetime) e->lifetime->ChangeState("BasementOn");
        }
        // Props created by the transition have yet to run their lifetime's startup actions.
        for (auto it = w.Entities().rbegin(); it != w.Entities().rend() && (*it)->id > lastEntity; ++it) {
            world::Entity& e = **it;
            if (!e.lifetimePending) continue;
            const ape::XmbNode def = Director_Def(e.def->lifetime);
            for (ape::XmbNode state = def ? def.FirstChild("state") : ape::XmbNode(); state; state = state.NextSibling("state")) {
                const char* name = state.GetString("Name");
                if (name && H(name) == H("BasementOn")) {
                    e.pendingLifetimeState = name;
                    break;
                }
            }
        }
        vignettesVisible(false);
        indoorVisible(true);
        // the basement seen (+1 in the completion: FUN_0024a420)
        if (!save::U8(save::kBasementSeen)) save::SetU8(save::kBasementSeen, 1), save::Store("Basement");
    }
}

// ---------------------------------------------------------------- the prize counter
using world::Mat4;
using V3 = std::array<float, 3>;
V3 posOf(const Mat4& m) { return {m.at(0, 3), m.at(1, 3), m.at(2, 3)}; }
bool hudShown(const char* name) {
    const Hud* h = Hud_Find(name);
    return h && h->shown;
}
// a HUD's text frame by its index (PrizeMenu: 0 the title, 1 the body)
void hudText(const char* name, size_t index, const std::string& text) {
    Hud* h = Hud_Find(name);
    if (!h) return;
    std::vector<HudText>& t = h->Active();
    if (index >= t.size() || !t[index].frame) return;
    if (gui::Widget* label = t[index].frame->Find(t[index].text2D)) label->SetString(text);
}
void lifetimeState(int id, const char* state) {
    if (world::Entity* e = entity(id); e && e->lifetime) e->lifetime->ChangeState(state);
}
PrizeCell& cell() { return g_pm.cells[g_pm.x][g_pm.y]; }
// the cell's own matrix (+0x60, FUN_002ee530: its package's, whether the package or the prize stands there): the
// menu's camera and cursor go by it (RPCS3 prog1 prize_r1..r3: an unwrapped prize's own height moved ours)
const Mat4& cellMatrix(const PrizeCell& c) { return c.packageEnt >= 0 || c.prizeEnt < 0 ? c.packageAt : c.prizeAt; }

// FUN_002ee530: the shelf from the save (a prize unwrapped stands on the shelf, else its package; the trial: every
// prize wrapped)
void prizeShelf() {
    world::World& w = world::Current();
    for (auto& col : g_pm.cells)
        for (PrizeCell& c : col) {
            if (!c.exists) continue;
            c.locked = !License_IsFull() || !save::PrizeUnwrapped(int(&col - g_pm.cells), int(&c - col));
            auto show = [&](int ent, const std::string& inst, bool on) {
                if (world::Entity* e = entity(ent)) w.SetVisible(*e, on);
                else w.SetInstanceTreeVisible(inst, on);
            };
            show(c.prizeEnt, c.prize, !c.locked);
            show(c.packageEnt, c.package, c.locked);
        }
}

// the shelves (LevelParams <Prize>), their prizes and packages adopted as entities (their lifetimes: select, locked,
// unlocked -> the confetti)
void prizeSetup(const ape::XmbNode& mech, const std::vector<LevelXmb>& xmbs) {
    world::World& w = world::Current();
    const auto& lights = w.Render()->lights;
    const auto accent = std::find_if(lights.begin(), lights.end(), [](const agl::LightState& light) {
        return light.name == "STATICLIGHT_PrizeMenuAccent";
    });
    if (accent != lights.end()) g_pm.accentLight = int(accent - lights.begin());
    std::map<uint32_t, std::string> byGeom;
    for (const LevelXmb& x : xmbs) {
        if (std::memcmp(x.kind, "ENTF", 4) != 0) continue;
        const ape::XmbNode ents = x.doc->FindRoot("ENTITIES");
        for (ape::XmbNode defs = ents ? ents.FirstChild("Defs") : ape::XmbNode(); defs; defs = defs.NextSibling("Defs"))
            for (ape::XmbNode d = defs.FirstChild(); d; d = d.NextSibling()) {
                const world::EntityDef* ed = w.Def(attr(d, "Name"));
                if (!ed) continue;
                if (!ed->objInstName.empty()) byGeom.emplace(ape::HashName(ed->objInstName), ed->name);
                if (!ed->objDefName.empty()) byGeom.emplace(ape::HashName(ed->objDefName), ed->name);
            }
    }
    auto adopt = [&](const std::string& inst, Mat4* at) {
        const hp::Instance* in = w.Instance(inst);
        if (!in) return -1;
        *at = w.InstanceWorld(*in);
        const auto it = byGeom.find(in->defHash);
        world::Entity* e = w.Adopt(inst, it == byGeom.end() ? std::string() : it->second);
        return e ? e->id : -1;
    };
    int n = 0;
    for (ape::XmbNode p = mech.FirstChild("Prize"); p; p = p.NextSibling("Prize")) {
        int32_t x = 0, y = 0, coins = 0;
        p.GetInt(H("X"), &x, 0), p.GetInt(H("Y"), &y, 0), p.GetInt(H("Coins"), &coins, 0);
        if (x < 0 || x >= save::kPrizeX || y < 0 || y >= save::kPrizeY) continue;
        PrizeCell& c = g_pm.cells[x][y];
        c.exists = true, c.coins = coins;
        c.prize = attr(p, "Prize"), c.package = attr(p, "Package");
        c.zoomTitle = attr(p, "ZoomTitle"), c.zoomMessage = attr(p, "ZoomMessage");
        c.unlockedMessage = attr(p, "UnlockedMessage"), c.lockedMessage = attr(p, "LockedMessage");
        if (const char* r = p.GetString("ZoomRotate")) std::sscanf(r, " (%f , %f , %f", &c.zoomRotate[0], &c.zoomRotate[1], &c.zoomRotate[2]);
        c.prizeEnt = adopt(c.prize, &c.prizeAt);
        c.packageEnt = adopt(c.package, &c.packageAt);
        ++n;
    }
    prizeShelf();
    ape::TraceCall("FE_Prizes", "%d unwrapped %d", n, save::PrizesUnwrapped());
}

// the cell's prize can be unwrapped: its tokens collected, or a "?" block that gives it opened (any arcade's record
// whose package is this one); never in the trial
bool unwrappable(const PrizeCell& c) {
    if (!License_IsFull()) return false;
    if (c.coins != 0 && c.coins <= save::TotalTokens()) return true;
    const uint32_t pkg = ape::HashName(c.package);
    for (int a = 0; a < save::kArcades; ++a)
        for (int i = 0; i < save::kCells; ++i) {
            const save::Record r = save::GetRecord(a, i);
            if (r.opened && r.package == pkg) return true;
        }
    return false;
}

// FUN_002ee168: the selected cell's texts (SimpleMenu, the X prompt) and the control script's "locked"
void cellTexts() {
    const PrizeCell& c = cell();
    Director* m = manager();
    if (!c.locked) {
        Hud_Show("RightButtonInfoPrimary", "$BUTTON_X $STR_SELECT");
        if (m) m->vars.ints[H("locked")] = 0;
        Hud_Show("SimpleMenu", c.unlockedMessage);
        return;
    }
    Hud_Show("RightButtonInfoPrimary", "$BUTTON_X $STR_UNWRAP");
    std::string text = c.coins ? std::to_string(c.coins) + " " + c.lockedMessage : c.lockedMessage;
    if (unwrappable(c)) text = "$STR_QUESTION_PRIZE_UNLOCKED";
    if (!License_IsFull()) text = "$STR_QUESTION_PRIZE_LOCKED";
    Hud_Show("SimpleMenu", text);
    if (m) m->vars.ints[H("locked")] = 1;
}

// FUN_002f0a68: the menu's camera. Its place is fixed by the middle shelf (cell 7, 2: its matrix's position + 6 x its z
// axis + 0.3 up) at the selected row's height (row 4: 0.4 x row 4 + 0.6 x row 3); it turns to look at the selected
// cell level (the look direction's y is 0), so the cell is centred across the screen (RPCS3 prog1 prize_r1..r4: the
// camera turns, the hanging lamp keeps its place against the shelves)
Mat4 prizeCamera() {
    const PrizeCell& ref = g_pm.cells[7][2].exists ? g_pm.cells[7][2] : cell();
    const Mat4 r = cellMatrix(ref), m = cellMatrix(cell());
    float zl = std::sqrt(r.at(0, 2) * r.at(0, 2) + r.at(1, 2) * r.at(1, 2) + r.at(2, 2) * r.at(2, 2));
    if (zl < 1e-6f) zl = 1;
    const V3 z{r.at(0, 2) / zl, r.at(1, 2) / zl, r.at(2, 2) / zl};
    float rowY = m.at(1, 3);
    if (g_pm.y == 4 && g_pm.cells[g_pm.x][3].exists) rowY = rowY * 0.4f + cellMatrix(g_pm.cells[g_pm.x][3]).at(1, 3) * 0.6f;
    const V3 p{r.at(0, 3) + 6 * z[0], rowY + 6 * z[1] + 0.3f, r.at(2, 3) + 6 * z[2]};
    float fx = m.at(0, 3) - p[0], fz = m.at(2, 3) - p[2];
    const float fl = std::sqrt(fx * fx + fz * fz);
    if (fl > 1e-6f) fx /= fl, fz /= fl;
    else fx = -z[0], fz = -z[2];
    // (ours looks down -z: z = -forward, y up, x = y x z)
    Mat4 cam;
    cam.at(0, 0) = -fz, cam.at(1, 0) = 0, cam.at(2, 0) = fx;
    cam.at(0, 1) = 0, cam.at(1, 1) = 1, cam.at(2, 1) = 0;
    cam.at(0, 2) = -fx, cam.at(1, 2) = 0, cam.at(2, 2) = -fz;
    cam.at(0, 3) = p[0], cam.at(1, 3) = p[1], cam.at(2, 3) = p[2];
    return cam;
}
// a rotation's quaternion (x, y, z, w) and back
std::array<float, 4> quatOf(const Mat4& m) {
    std::array<float, 4> q{};
    const float t = m.at(0, 0) + m.at(1, 1) + m.at(2, 2);
    if (t > 0) {
        const float s = std::sqrt(t + 1) * 2;
        q = {(m.at(2, 1) - m.at(1, 2)) / s, (m.at(0, 2) - m.at(2, 0)) / s, (m.at(1, 0) - m.at(0, 1)) / s, s / 4};
    } else if (m.at(0, 0) > m.at(1, 1) && m.at(0, 0) > m.at(2, 2)) {
        const float s = std::sqrt(1 + m.at(0, 0) - m.at(1, 1) - m.at(2, 2)) * 2;
        q = {s / 4, (m.at(0, 1) + m.at(1, 0)) / s, (m.at(0, 2) + m.at(2, 0)) / s, (m.at(2, 1) - m.at(1, 2)) / s};
    } else if (m.at(1, 1) > m.at(2, 2)) {
        const float s = std::sqrt(1 + m.at(1, 1) - m.at(0, 0) - m.at(2, 2)) * 2;
        q = {(m.at(0, 1) + m.at(1, 0)) / s, s / 4, (m.at(1, 2) + m.at(2, 1)) / s, (m.at(0, 2) - m.at(2, 0)) / s};
    } else {
        const float s = std::sqrt(1 + m.at(2, 2) - m.at(0, 0) - m.at(1, 1)) * 2;
        q = {(m.at(0, 2) + m.at(2, 0)) / s, (m.at(1, 2) + m.at(2, 1)) / s, s / 4, (m.at(1, 0) - m.at(0, 1)) / s};
    }
    return q;
}
Mat4 matOf(std::array<float, 4> q) {
    const float l = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    for (float& c : q) c /= l > 0 ? l : 1;
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    Mat4 m;
    m.at(0, 0) = 1 - 2 * (y * y + z * z), m.at(0, 1) = 2 * (x * y - z * w), m.at(0, 2) = 2 * (x * z + y * w);
    m.at(1, 0) = 2 * (x * y + z * w), m.at(1, 1) = 1 - 2 * (x * x + z * z), m.at(1, 2) = 2 * (y * z - x * w);
    m.at(2, 0) = 2 * (x * z - y * w), m.at(2, 1) = 2 * (y * z + x * w), m.at(2, 2) = 1 - 2 * (x * x + y * y);
    return m;
}
// the rotation part of a matrix without its scale
Mat4 rotOf(const Mat4& a) {
    Mat4 r;
    for (int k = 0; k < 3; ++k) {
        const float l = std::max(1e-6f, std::sqrt(a.at(0, k) * a.at(0, k) + a.at(1, k) * a.at(1, k) + a.at(2, k) * a.at(2, k)));
        for (int i = 0; i < 3; ++i) r.at(i, k) = a.at(i, k) / l;
    }
    return r;
}
// FUN_002ef970: the camera's move (+0xfc, 0.5 s): x and z linear, y eased in (t^2; leaving: eased out, 1 - (1 - t)^2),
// the rotation's quaternion lerped on the short arc and normalised
Mat4 lerpCam(const Mat4& a, const Mat4& b, float t, bool leaving) {
    std::array<float, 4> qa = quatOf(rotOf(a)), qb = quatOf(rotOf(b));
    if (qa[0] * qb[0] + qa[1] * qb[1] + qa[2] * qb[2] + qa[3] * qb[3] < 0)
        for (float& c : qb) c = -c;
    std::array<float, 4> q;
    for (int i = 0; i < 4; ++i) q[size_t(i)] = qa[size_t(i)] + (qb[size_t(i)] - qa[size_t(i)]) * t;
    Mat4 r = matOf(q);
    const float fy = leaving ? 1 - (1 - t) * (1 - t) : t * t;
    r.at(0, 3) = a.at(0, 3) + (b.at(0, 3) - a.at(0, 3)) * t;
    r.at(1, 3) = a.at(1, 3) + (b.at(1, 3) - a.at(1, 3)) * fy;
    r.at(2, 3) = a.at(2, 3) + (b.at(2, 3) - a.at(2, 3)) * t;
    return r;
}
// FUN_002f0d58's end: the cursor (STATIC_PrizeIndicator, or ...Lock when it can't be unwrapped) is a HUD piece: the
// cell's position moved into the HUD's space (Hud3D_FromScene), 0.7 up there, unturned (RPCS3: the green corner
// brackets around the cell at the screen's size of the cell)
void indicator() {
    world::World& w = world::Current();
    const PrizeCell& c = cell();
    const bool lockIcon = c.locked && !unwrappable(c);
    const Mat4 cellPos = world::Translate({cellMatrix(c).at(0, 3), cellMatrix(c).at(1, 3), cellMatrix(c).at(2, 3)});
    Mat4 at = world::Hud3D_FromScene(cellPos);
    for (int r = 0; r < 3; ++r)
        for (int k = 0; k < 3; ++k) at.at(r, k) = r == k ? 1.0f : 0.0f;
    at.at(1, 3) += 0.7f;
    for (int* id : {&g_pm.indicator, &g_pm.indicatorLock}) {
        const bool lock = id == &g_pm.indicatorLock;
        if (*id < 0)
            if (world::Entity* e = w.SpawnGeom(lock ? "STATIC_PrizeIndicatorLock" : "STATIC_PrizeIndicator", at)) *id = e->id;
        if (world::Entity* e = entity(*id)) {
            e->hudPass = e->hudSpace = true;
            w.SetTransform(*e, at);
            w.SetVisible(*e, g_pm.mode == 0 && lock == lockIcon);
        }
    }
}
void prizeMove(int dx, int dy) {
    const int nx = g_pm.x + dx, ny = g_pm.y + dy;
    // (the PrizeMenu HUD's lifetime states: OnMoveCursorBorder .PauseMenu_Negative against the shelf's edge,
    // OnMoveCursor .Prize_Shake onto a package; an unwrapped prize's own lifetime "select" plays its wiggle: RPCS3 sfx_hub)
    if (nx < 0 || nx >= save::kPrizeX || ny < 0 || ny >= save::kPrizeY || !g_pm.cells[nx][ny].exists) {
        game::Hud_LifetimeSounds("PrizeMenu", "OnMoveCursorBorder");
        return;
    }
    g_pm.x = nx, g_pm.y = ny;
    cellTexts();
    const PrizeCell& c = cell();
    if (!c.locked) lifetimeState(c.prizeEnt, "select");
    else game::Hud_LifetimeSounds("PrizeMenu", "OnMoveCursor");
    g_pm.camFrom = world::Current().Camera().world, g_pm.camTo = prizeCamera(), g_pm.camT = 0;
}
void prizeOpen() {
    g_pm.open = true, g_pm.mode = 0, g_pm.leaveT = 0, g_pm.openCamDone = false;
    if (!g_pm.cells[g_pm.x][g_pm.y].exists) g_pm.x = g_pm.y = 0;
    prizeShelf();
    Hud_Show("PrizeCoinCounter", std::to_string(save::TotalTokens()));
    cellTexts();
    g_pm.savedCamWorld = world::Current().Camera().world, g_pm.savedCam = true;
    g_pm.camFrom = world::Current().Camera().world, g_pm.camTo = prizeCamera(), g_pm.camT = 0;
    ape::TraceCall("FE_PrizeMenu", "open %d %d tokens %d", g_pm.x, g_pm.y, save::TotalTokens());
}
// FUN_002ed470 converts the shelf pose into HUD space. FUN_002ecf60 moves it to STATIC_PrizeMenuObject and doubles
// its scale over 0.5 s. The prize and sparkle emitters share the pose in the HUD pass.
void zoomPlace(float t) {
    PrizeCell& c = cell();
    world::Entity* e = entity(c.prizeEnt);
    if (!e) return;
    world::World& w = world::Current();
    // the sparkles (FUN_002ed470 / FUN_002ecf60 / FUN_002ec2d8: STATIC_PrizeSparkles shown and hung under the prize
    // while it zooms in, stays and zooms back; FUN_002edea0 state 10, back on the shelf, hides it): its two spinning
    // STATIC_PrizeSparklesA / B (procedural motion) carry the emitters STATICParticle_PrizeSparklesA / B, drawn in the
    // HUD's pass
    if (g_pm.sparkles == -1) {
        world::Entity* sp = w.Adopt("STATIC_PrizeSparkles", "");
        g_pm.sparkles = sp ? sp->id : -2;
        if (sp) {
            for (world::Part& p : sp->parts) p.ownMotion = p.instance >= 0;
            sp->hudPass = sp->hudSpace = true;
            w.SetVisible(*sp, false);
        }
    }
    world::Entity* sp = g_pm.sparkles >= 0 ? w.Get(g_pm.sparkles) : nullptr;
    if (t <= 0) {
        e->hudPass = e->hudSpace = false;
        e->hudAccentLight = -1;
        w.SetTransform(*e, c.prizeAt);
        if (sp) w.SetVisible(*sp, false);
        return;
    }
    const float aspect = world::Hud3D_Aspect();
    const agl::View scene = w.View(aspect);
    const agl::View hud = world::Hud3D_Camera(aspect);
    const Mat4 from = hud.view.inverse() * scene.view * c.prizeAt;
    const float fovScale = 1 + (hud.fovY - scene.fovY) / 100;
    // FUN_002ed470 scales the converted position around the translation in the HUD view matrix.
    const V3 hudOrigin = posOf(hud.view);
    V3 p0 = posOf(from);
    for (int i = 0; i < 3; ++i) p0[size_t(i)] = hudOrigin[size_t(i)] + (p0[size_t(i)] - hudOrigin[size_t(i)]) * fovScale;
    Mat4 target;
    V3 to = p0;
    if (world::Hud3D_PartWorld("PrizeMenu", "STATIC_PrizeMenuObject", &target)) to = posOf(target);
    // FUN_002ecf60 composes the accumulated orbit, the shelf orientation in HUD space and the authored ZoomRotate.
    constexpr float radians = 3.14159265f / 180;
    const bphys::Quat zoom = bphys::axisAngle({0, 1, 0}, c.zoomRotate[1] * radians) *
                            bphys::axisAngle({1, 0, 0}, c.zoomRotate[0] * radians);
    const float signedT = zoom.w < 0 ? -t : t;
    const Mat4 zoomRot = matOf({zoom.x * signedT, zoom.y * signedT, zoom.z * signedT, 1 - t + zoom.w * signedT});
    const bphys::Quat& orbit = g_pm.orbit;
    Mat4 grow;
    grow.at(0, 0) = grow.at(1, 1) = grow.at(2, 2) = fovScale * (1 + t);
    Mat4 at = matOf({orbit.x, orbit.y, orbit.z, orbit.w}) * rotOf(from) * zoomRot * grow;
    for (int i = 0; i < 3; ++i) at.at(i, 3) = p0[size_t(i)] + (to[size_t(i)] - p0[size_t(i)]) * t;
    e->hudPass = e->hudSpace = true;
    e->hudAccentLight = g_pm.accentLight;
    w.SetTransform(*e, at);
    if (sp) {
        w.SetVisible(*sp, true);
        w.SetTransform(*sp, at);
    }
}

// FUN_002eff48 uses the stick's square gate and rotates from the forward axis toward the deflection.
void updatePrizeOrbit(float dt, const ape::PadState& pad) {
    static ape::TuneRef autoRate("Game.PrizeMenu.DefaultRotateScale");
    static ape::TuneRef stickRate("Game.PrizeMenu.RotateScale");
    const auto axis = [](int raw) {
        // The PS3 pad reader scales the two ranges beyond the ten-count center dead zone separately.
        return float(std::max(raw - 138, 0) + std::min(raw - 117, 0)) / 117;
    };
    const auto [sx, sy] = g_pm.mouseOrbit.Apply(axis(pad.lx), axis(pad.ly));
    const float magnitude = std::hypot(sx, sy);
    const float deflection = std::min(1.0f, std::max(std::abs(sx), std::abs(sy)));
    const float gate = magnitude > 0 ? deflection / magnitude : 0;
    bphys::Quat delta;
    if (deflection >= 0.05f) {
        g_pm.stickUsed = true;
        const bphys::Vec3 forward{0, 0, 1};
        for (float steps = stickRate->f; steps > 0; steps -= 1) {
            const float amount = dt * gate * std::min(steps, 1.0f);
            const bphys::Vec3 halfway = bphys::normalized(forward + bphys::normalized({sx * amount, -sy * amount, 1}));
            const bphys::Vec3 axis = bphys::cross(forward, halfway);
            delta = delta * bphys::Quat{axis.x, axis.y, axis.z, halfway.z};
        }
    } else if (!g_pm.stickUsed) {
        delta = bphys::axisAngle({0, 1, 0}, dt * 3.1415f * autoRate->f);
    }
    // The intro composes the delta in the current orbit's axes. The settled view (FUN_002ecca8) uses HUD axes.
    g_pm.orbit = bphys::normalized(g_pm.zoomSettled ? delta * g_pm.orbit : g_pm.orbit * delta);
}

// the prize menu's frame (C8e1be0 vf24 -> FUN_002f2580: FUN_002f0d58 / FUN_002eff48)
void prizeUpdate(float dt, uint32_t pressed, const ape::PadState& pad) {
    world::World& w = world::Current();
    Director* m = manager();
    if (g_pm.activeT < 0) g_pm.activeT = 0;
    g_pm.activeT += dt;
    if (!g_pm.open && g_pm.activeT <= 0.2f) return;
    if (!g_pm.open) {
        if (g_pm.mode == 2) return;   // (left: until the control script closes it)
        prizeOpen();
        pressed = 0;
    }
    // the camera's move (FUN_002ef970)
    g_pm.camT = std::min(1.0f, g_pm.camT + dt / 0.5f);
    const float fov = w.Camera().fov;
    w.SetCamera(lerpCam(g_pm.camFrom, g_pm.camTo, g_pm.camT, g_pm.mode == 2), fov);
    // the opening move done: OnCameraDone to the control script (FUN_002ecf60, the menu object's state 6 -> 7), whose
    // PrizeViewTransition waits for it to go on to PrizeViewCenter (Back / OnPrizeMenuDone are handled there; without
    // it the menu could never be left: gui3_a's Back at the prize counter)
    if (g_pm.camT >= 1 && !g_pm.openCamDone && g_pm.mode == 0) {
        g_pm.openCamDone = true;
        if (m) m->Event("OnCameraDone");
    }
    PrizeCell& c = cell();
    // (the stick as the d-pad in the select mode, once per push)
    static bool stickHeld = false;
    uint32_t dirs = pressed;
    if (g_pm.mode == 0) {
        const float sx = (float(pad.lx) - 128) / 127.0f, sy = (float(pad.ly) - 128) / 127.0f;
        const bool push = std::abs(sx) > 0.6f || std::abs(sy) > 0.6f;
        if (push && !stickHeld) dirs |= std::abs(sx) > std::abs(sy) ? (sx > 0 ? ape::Pad_Right : ape::Pad_Left) : (sy > 0 ? ape::Pad_Down : ape::Pad_Up);
        stickHeld = push;
    }
    if (g_pm.mode == 0) {
        if (pressed & ape::Pad_L1) {
            if (m) m->Event("OnButtonL1");
        } else if (pressed & ape::Pad_R1) {
            if (m) m->Event("OnButtonR1");
        } else if (pressed & ape::Pad_Cross) {
            if (c.locked && unwrappable(c)) {
                // the unwrap: the save's flag, +1 prize (the prize trophies), the package's confetti, the prize on the
                // shelf
                save::SetPrizeUnwrapped(g_pm.x, g_pm.y);
                save::Store("Prize");
                c.locked = false;
                lifetimeState(c.packageEnt, "unlocked");
                if (world::Entity* e = entity(c.prizeEnt)) w.SetVisible(*e, true);
                else w.SetInstanceTreeVisible(c.prize, true);
                if (world::Entity* e = entity(c.packageEnt)) w.SetVisible(*e, false);
                else w.SetInstanceTreeVisible(c.package, false);
                if (m) m->ChangeState("PrizeViewCenter");
                Hud_Show("PrizeCoinCounter", std::to_string(save::TotalTokens()));
                cellTexts();
                ape::TraceCall("FE_PrizeUnwrap", "%d %d %s", g_pm.x, g_pm.y, c.prize.c_str());
            } else if (c.locked) {
                lifetimeState(c.packageEnt, "locked");
                if (!License_IsFull() && m) m->Event("OnButtonTriangle");   // (the trial: the upsell)
            } else {
                // the zoom (PrizeZoomObject): the prize in front of the camera, its title and description
                g_pm.mode = 1, g_pm.zoomT = 0, g_pm.orbit = {}, g_pm.zoomSettled = g_pm.stickUsed = false;
                g_pm.mouseOrbit = {};
                Hud_Hide("SimpleMenu");
                Hud_Hide("PrizeCoinCounter");
                Hud_Show("PrizeMenu", c.zoomTitle);
                hudText("PrizeMenu", 1, c.zoomMessage);
                if (m) m->ChangeState("PrizeZoomObject");
                ape::TraceCall("FE_PrizeZoom", "%d %d %s", g_pm.x, g_pm.y, c.prize.c_str());
            }
        } else if (pressed & ape::Pad_Circle) {
            // leave: the camera back, then OnPrizeMenuDone (C8e1b48 vf10)
            g_pm.mode = 2, g_pm.leaveT = 0;
            if (m) m->Event("OnButtonCircle");
            Hud_Hide("SimpleMenu");
            Hud_Hide("PrizeCoinCounter");
            if (g_pm.savedCam) g_pm.camFrom = w.Camera().world, g_pm.camTo = g_pm.savedCamWorld, g_pm.camT = 0;
        } else if (pressed & ape::Pad_Triangle) {
            if (m) m->Event("OnButtonTriangle");
        } else if (pressed & ape::Pad_Square) {
            if (m) m->Event("OnButtonSquare");
        } else if (dirs & ape::Pad_Right) prizeMove(1, 0);
        else if (dirs & ape::Pad_Left) prizeMove(-1, 0);
        else if (dirs & ape::Pad_Up) prizeMove(0, -1);
        else if (dirs & ape::Pad_Down) prizeMove(0, 1);
    } else if (g_pm.mode == 1) {
        // FUN_002eff48: the stick turns it; X or O puts it back (PrizeSelectObject)
        g_pm.zoomT = std::min(1.0f, g_pm.zoomT + dt / 0.5f);
        updatePrizeOrbit(dt, pad);
        zoomPlace(g_pm.zoomT);
        if (!g_pm.zoomSettled && g_pm.zoomT >= 1 && world::Hud3D_Phase("PrizeMenu") == 3) {
            g_pm.zoomSettled = true;
            if (m) m->Event("OnCameraDone");   // PrizeZoomObject displays Back and Orbit.
        }
        if (pressed & (ape::Pad_Circle | ape::Pad_Cross)) {
            g_pm.mode = 3;   // (back to the shelf, then the select mode)
            Hud_Hide("PrizeMenu");
            if (m) m->ChangeState("PrizeSelectObject"), m->Event("OnButtonCircle");
        }
    } else if (g_pm.mode == 3) {
        g_pm.zoomT = std::max(0.0f, g_pm.zoomT - dt / 0.5f);
        // FUN_002ec2d8 eases the orbit back toward the shelf orientation on each return update.
        bphys::Quat& q = g_pm.orbit;
        q = bphys::normalized({0.9f * q.x, 0.9f * q.y, 0.9f * q.z, 0.9f * q.w + std::copysign(0.1f, q.w)});
        zoomPlace(g_pm.zoomT);
        if (g_pm.zoomT <= 0) {
            if (world::Entity* e = entity(c.prizeEnt)) w.SetTransform(*e, c.prizeAt);
            g_pm.mode = 0;
            if (m) m->Event("OnCameraDone");   // (PrizeSelectObject: Back / Move / the X prompt)
            Hud_Show("PrizeCoinCounter", std::to_string(save::TotalTokens()));
            cellTexts();
        }
    } else if (g_pm.mode == 2) {
        g_pm.leaveT += dt;
        if (g_pm.leaveT >= 0.5f) {
            g_pm.open = false;
            if (m) m->Event("OnPrizeMenuDone");
        }
    }
    indicator();
}
void prizeClose() {
    g_pm.activeT = -1;
    if (g_pm.mode == 2) g_pm.mode = 0;
    if (!g_pm.open) return;
    g_pm.open = false;
    for (int id : {g_pm.indicator, g_pm.indicatorLock})
        if (world::Entity* e = entity(id)) world::Current().SetVisible(*e, false);
}

// C8e1b48 vf24 / vf10: the director's "unlocked" (the full game), "hasKey" (the MechWolf key unwrapped: the basement)
// and the hub's token counters
void progressVars() {
    if (g_pm.generation != save::Generation()) g_pm.generation = save::Generation(), prizeShelf();
    Director* m = manager();
    if (!m) return;
    m->vars.ints[H("unlocked")] = License_IsFull() ? 1 : 0;
    m->vars.ints[H("hasKey")] = save::HasBasementKey() || std::getenv("BENTLEY_BASEMENT_KEY") ? 1 : 0;
    static int last = -1;
    const int total = save::TotalTokens();
    if (total != last) {
        last = total;
        // (vf10: the counters' texts when they are up; AECoinCounter is the hub's name for arcade 0's sum)
        for (const char* c : {"CoinCounter", "PrizeCoinCounter"}) hudText(c, 0, std::to_string(total));
        hudText("AECoinCounter", 0, std::to_string(save::Tokens(0)));
        hudText("SCCoinCounter", 0, std::to_string(save::Tokens(1)));
        hudText("SRCoinCounter", 0, std::to_string(save::Tokens(2)));
    }
}
} // namespace

bool FrontEndMechanic_Action(Director& d, const ape::XmbNode& a);
static void arcadeBlur(bool on);

// LevelParams' mechanic (vf5c): the world, IndoorEntities, the control script's camera, the vignette entities, the
// objects shared between the two scripts, the indoor list, the vignettes' first order
void FrontEndMechanic_Start(const ape::ApeLevel& level, const std::vector<LevelXmb>& xmbs) {
    arcadeBlur(false);
    g_m = Mechanic{};
    g_pm = PrizeMenu{};
    std::string error;
    if (!world::Current().Load(level, xmbs, &error)) {
        ape::Log("world: the FrontEnd level: %s", error.c_str());
        return;
    }
    // the level's prefab placements: the street's signs (INST_PARSignMonkey1 = STATIC_PARSignMonkey: the Sanzaru
    // monkey's face, bulbs and its neon "Sanzaru" scribble beside the title; the jewel, cafe and club signs ...)
    world::Current().ExpandPrefabs(true);
    // the FrontEnd level's own sound banks (the street's and the arcade's ambience and effects; the stages load theirs,
    // only the hub's were never loaded: Bentley's Arcade was silent but for the music)
    const int banks = Level_LoadSoundBanks(level);
    ape::Log("world: FrontEnd: %d sound banks", banks);
    snd::SoundMgr_SetSoundZone("FrontEnd");
    world::Actions_Install();
    Director_SetActionHandler(FrontEndMechanic_Action);
    g_m.started = true;
    // the control script's "Camera" is the app's camera (vf5c: the object's entity = the camera at app+0x1287c0)
    if (Director* d = manager()) d->objects[H("Camera")] = 0;
    world::Current().onCameraDone = [] {
        if (Director* d = manager(); d && d->state != "SwitchToInside") d->Event("OnCameraDone");
    };
    // IndoorEntities: started in "Start" (its SpawnEntity actions), then "disable"
    g_m.indoorDirector = Director_Start("IndoorEntities", "Start");
    if (g_m.indoorDirector) g_m.indoorDirector->ChangeState("disable");
    ape::TraceCall("Director_Start", "FrontEndManager");   // (the control script: vf5c starts it after IndoorEntities)
    for (const LevelXmb& x : xmbs) {
        if (std::memcmp(x.kind, "LVLF", 4) != 0) continue;
        const ape::XmbNode lp = x.doc->Root(0);
        const ape::XmbNode mech = lp ? lp.FirstChild("Mechanic") : ape::XmbNode();
        if (!mech) continue;
        int32_t cams = 5;
        if (mech.GetInt(0x642a6ca8u, &cams, 5) && cams > 0) g_m.outsideCameras = cams;
        // the vignette entities at SPAWN_FrontEnd_<suffix> or SPAWN_<suffix>_FrontEnd, bound to the control script
        for (ape::XmbNode v = mech.FirstChild("VignetteEntity"); v; v = v.NextSibling("VignetteEntity")) {
            Vignette g;
            g.def = attr(v, "DefName"), g.spawn = attr(v, "SpawnSuffix"), g.anim = attr(v, "AnimSuffix"), g.name = attr(v, "nameOverride");
            v.GetBool(H("AlwaysVisible"), &g.alwaysVisible, false);
            v.GetBool(H("AnimCorrection"), &g.animCorrection, false);
            if (!world::Current().PointWorld("SPAWN_FrontEnd_" + g.spawn, &g.at) && !world::Current().PointWorld("SPAWN_" + g.spawn + "_FrontEnd", &g.at)) {
                ape::Log("failed to spawn vignette entity %s", g.def.c_str());
                continue;
            }
            if (world::Entity* e = world::Current().Spawn(g.def, g.at, g.name, g.anim)) {
                g.entity = e->id;
                if (Director* d = manager())
                    if (auto it = d->objects.find(H(g.anim.c_str())); it != d->objects.end()) it->second = e->id;
            }
            g_m.vignettes.push_back(g);
        }
        // the prize shelves (LevelParams <Prize Prize Package Coins X Y ...>): the save's unwrapped prizes stand on
        // the shelves, the others' packages (FUN_002ee530)
        prizeSetup(mech, xmbs);
        for (ape::XmbNode v = mech.FirstChild("Vignette"); v; v = v.NextSibling("Vignette")) {
            VignetteScript vs;
            vs.name = attr(v, "Name"), vs.script = attr(v, "script");
            const std::string suf = attr(v, "Suffix");
            vs.suffix = suf.empty() ? 'A' : suf[0];
            g_m.scripts.push_back(vs);
        }
    }
    // FUN_002e6374 both ways: an object bound in one of the two scripts is bound in the other (the vignette
    // characters become IndoorEntities' Sly, BaboonGuard ...)
    if (Director* m = manager(); m && g_m.indoorDirector) {
        for (auto [a, b] : {std::pair<Director*, Director*>{g_m.indoorDirector, m}, {m, g_m.indoorDirector}})
            for (auto& [h, id] : a->objects)
                if (id < 0)
                    if (auto it = b->objects.find(h); it != b->objects.end() && it->second > 0) id = it->second;
    }
    // FUN_002e60d4: the indoor list = IndoorEntities' bound entities (its object tree in order)
    if (g_m.indoorDirector)
        for (const auto& [h, id] : g_m.indoorDirector->objects)
            if (id > 0) g_m.indoor.push_back(id);
    // BENTLEY_RNG_SEED=hex: the game RNG's state here (RPCS3's at FUN_002e5e38, e.g. f0e30f20 in hub_trace.json: the
    // original draws it ~3 times a frame for other things, so the picks only match from the same state)
    if (const char* seed = std::getenv("BENTLEY_RNG_SEED")) ape::GameRng().state = uint32_t(std::strtoul(seed, nullptr, 16));
    shuffleVignettes();
    g_m.vignette = 0;
    indoorVisible(false);
    vignettesVisible(false);
}

// the control script's broadcasts to the mechanic (C8e1b48 vf78 0x2ebb90); true if handled here
bool FrontEndMechanic_Broadcast(const std::string& ev, const ape::XmbNode& action) {
    if (!g_m.started) return false;
    const uint32_t h = ape::HashName(ev);
    if (h == H("HideAllEntities")) {
        indoorVisible(false);
        vignettesVisible(false);
        return true;
    }
    if (h == H("SetOutsideCamera")) {
        int32_t n = 0;
        action.GetInt(H("Data"), &n, 0);
        if (!g_m.shot) setOutsideCamera(n);
        return true;
    }
    if (h == H("RippleWipe")) {
        // (C8e1b48::vf78: FUN_0028930c shows the HUD RippleWipe: STATIC_RippleWipe's strips over the screen for its
        // DisplayTime 0.4 s, Intro / Outro clips; the exterior shots' cuts happen under it: ExteriorCamShot0N's
        // broadcast at 8 s, the next shot at 9 s; the title's start)
        Hud_Show("RippleWipe");
        return true;
    }
    if (h == H("TransitionInsideCamera")) {
        if (g_m.shot) Director_Stop(g_m.shot), g_m.shot = nullptr;
        char name[64];
        std::snprintf(name, sizeof name, "FrontEnd_Camera_ExteriorView0%i_To_GeneralView", g_m.outsideCamera + 1);
        world::Current().PlayCamera(name, 1.0f, 0);
        std::snprintf(name, sizeof name, "ExteriorCamTransition0%i", g_m.outsideCamera + 1);
        Director_Start(name);
        return true;
    }
    if (h == H("SetLocation")) {
        // the variable only: the mechanic's update follows it (FUN_002e813c)
        const char* data = action.GetString("Data");
        if (Director* d = manager()) d->vars.ints[H("Location")] = int32_t(data ? ape::HashName(data) : 0);
        return true;
    }
    return false;
}

static void arcadeBlur(bool on) {
    static bool active = false;
    if (on == active) return;
    active = on;
    if (on) ScreenFx_PauseOn();
    else ScreenFx_PauseOff();
}

// h_89a3e693 arcade="NAME": the cabinet's game menu (its <arcade> games); "" closes it
bool FrontEndMechanic_Action(Director& d, const ape::XmbNode& a) {
    if (a.NameHash() == H("ShowScores")) {
        if (CabinetGrid_ShowScores()) d.ChangeState(attr(a, "state"));
        return true;
    }
    if (a.NameHash() == H("HideScores")) {
        CabinetGrid_HideScores();
        // Let the score state's remaining actions hide its prompts before Zoom shows the grid's prompts.
        g_m.scoreReturnState = attr(a, "state");
        return true;
    }
    if (a.NameHash() == H("GiveAward")) {   // (the basement: RockOn)
        save::GiveAward(attr(a, "AwardName").c_str());
        return true;
    }
    if (a.NameHash() != 0x89a3e693u) return world::Actions_Run(d, a);
    const std::string was = g_m.arcade;
    g_m.arcade = attr(a, "arcade");
    // the cabinet's grid (game/cabinetgrid.cpp: the GameMenu HUD the director just showed, dressed with the arcade's)
    if (was != g_m.arcade) {
        CabinetGrid_Close();
        if (!g_m.arcade.empty() && g_m.arcade != "Prizes") CabinetGrid_Open(g_m.arcade);
    }
    // a cabinet's game menu up: the pause screen's blur and tint behind it (C8e1988::vf5c, the arcade menu's open,
    // FUN_00332c14; RPCS3's Spark Runner / Alter Ego zooms); off with the menu (the prizes' menu has none)
    arcadeBlur(!g_m.arcade.empty() && g_m.arcade != "Prizes");
    g_m.games.clear();
    ape::TraceCall("FrontEnd_Arcade", "%s", g_m.arcade.c_str());
    return true;
}

namespace {
// a cabinet's first game -> its level (Job "Minigame_SystemCrackerA" -> the level SystemCrackerA)
void enterMinigame(const std::string& arcade) {
    arcadeBlur(false);
    std::string level = arcade + "A";
    ape::ApeLevelDef* def = ape::ApeLevelDef_Find(ape::HashName(level));
    if (!def) return ape::Log("world: no level %s", level.c_str());
    ape::TraceCall("World_EnterLevel", "%s", level.c_str());
    ape::ApeLevelDef_LoadLevelXml(*def);
    g_m.minigame = ape::ApeLevel{};
    if (!ape::ApeLevel_Load(*def, g_m.minigame)) return;
    for (const char* hud : {"GameMenu", "RightButtonInfoPrimary", "RightButtonInfoSecondary", "LeftButtonInfoPrimary", "LeftButtonInfoSecondary",
                            "LeftButtonInfoTertiary", "Ticker"})
        Hud_Hide(hud);
    g_m.minigameXmbs = Level_LoadXmbs(g_m.minigame);
    Director_Clear();
    Director_Load(g_m.minigameXmbs);
    std::string error;
    world::World& w = world::Current();
    if (!w.Load(g_m.minigame, g_m.minigameXmbs, &error)) return ape::Log("world: %s: %s", level.c_str(), error.c_str());
    world::Actions_Install();
    // the level's camera (LevelParams Camera="Camera_001" -> CAMH; the minigame's own cameras are the next step)
    std::string cam = "Camera_001";
    for (const LevelXmb& x : g_m.minigameXmbs)
        if (std::memcmp(x.kind, "LVLF", 4) == 0)
            if (const ape::XmbNode lp = x.doc->Root(0))
                if (const char* c = lp.GetString("Camera")) cam = c;
    const agl::Level* L = w.Render();
    const agl::CameraState* c = L->camera(cam);
    if (!c && !L->cameras.empty()) c = &L->cameras.front();
    if (c) w.SetStaticCamera(c->world, c->fovY);
    g_m.arcade.clear();
    g_m.started = false;
}
} // namespace

void FrontEndMechanic_Update(GameApp& app, float dt, uint32_t pressed) {
    world::World& w = world::Current();
    if (!w.Loaded()) return;
    const ape::PadState& pad = ape::Pad(0);
    const float sx = (float(pad.lx) - 128) / 127.0f, sy = (float(pad.ly) - 128) / 127.0f;
    if (g_m.started) {
        if (!g_m.scoreReturnState.empty()) {
            std::string state;
            state.swap(g_m.scoreReturnState);
            if (Director* d = manager()) d->ChangeState(state);
        }
        // vf24's order: the vignettes, Dimitri, the exterior shots, (the buttons: the director's), the locations
        updateVignettes(dt);
        updateDimitri(dt);
        updateOutsideCamera();
        updateLocation();
        progressVars();
        // the prize counter's menu while the control script has it up (h_89a3e693 arcade="Prizes")
        if (g_m.arcade == "Prizes" && app.State(0) == 1) prizeUpdate(dt, pressed, pad);
        else prizeClose();
        // the cabinet's game menu (game/cabinetgrid.cpp): the grid's cursor; × on an open stage plays it: the minigame's
        // LevelWipe, then the stage's challenges in its own level (not on the press that opened the menu: the
        // director's OnButtonX runs first in the same frame)
        const int cell = CabinetGrid_IsOpen() && g_m.arcadeOpen && app.State(0) == 1 ? CabinetGrid_Update(dt, pressed) : -1;
        if (cell >= 0) {
            const std::string arcade = g_m.arcade;
            if (arcade == "SystemCracker" || arcade == "SparkRunner" || arcade == "AlterEgo") {
                // (the HUDs stay until the wipe covers the screen; the minigame's load clears them)
                CabinetGrid_Close(true);
                g_m.arcade.clear();
                arcadeBlur(false);
                g_m.started = false;
                if (arcade == "SystemCracker") sc::EnterStageFromCabinet(app, cell);
                else if (arcade == "SparkRunner") sr::EnterStageFromCabinet(app, cell);
                else ae::EnterStageFromCabinet(app, cell);
                return;
            }
            CabinetGrid_Close(true);
            LevelWipe_Start([arcade] {
                enterMinigame(arcade);
                return true;
            });
        }
        g_m.arcadeOpen = !g_m.arcade.empty();
    }
    w.Update(dt, std::abs(sx) > 0.2f ? sx : 0, std::abs(sy) > 0.2f ? sy : 0);
    // FUN_002e8c88 waits for the visible RippleWipe before sending the camera completion event inside.
    if (g_m.started && w.Camera().animDone && world::Hud3D_Phase("RippleWipe") <= 0)
        if (Director* d = manager(); d && d->state == "SwitchToInside") d->Event("OnCameraDone");
}

void FrontEndMechanic_ResumeAtCabinet(const std::string& arcade, bool zoomed) {
    if (!g_m.started) return;
    // (insideStart: the next update's FUN_002e813c turns the arcade on: every indoor entity ArcadeOn / PlayerOn)
    if (Director* d = manager()) d->vars.ints[ape::HashName("Location")] = int32_t(ape::HashName("insideStart"));
    // the cabinet's view: its zoom clip's first frame (FrontEnd_Camera_<arcade>_To_CloseUp at -1000); zoomed: its last
    world::Current().PlayCamera("FrontEnd_Camera_" + arcade + "_To_CloseUp", zoomed ? 1000.0f : -1000.0f, 0);
}

void FrontEndMechanic_DebugWarp(const std::string& location, const std::string& clip, float speed) {
    if (!g_m.started) return;
    if (Director* d = manager()) d->vars.ints[ape::HashName("Location")] = int32_t(ape::HashName(location));
    if (!clip.empty()) world::Current().PlayCamera(clip, speed, 0);
}

void World_Unload() { world::Current().Unload(); }

void World_Dump(const char* path) {
    if (FILE* f = std::fopen(path, "w")) {
        world::Current().Dump(f);
        for (const auto& [name, n] : Director_Unhandled()) std::fprintf(f, "unhandled %s %d\n", name.c_str(), n);
        std::fclose(f);
    }
}

bool World_Draw(int pictureWidth, int pictureHeight) {
    world::World& w = world::Current();
    if (!w.Loaded()) return false;
    ape::perf::Scope zone(ape::perf::WorldDraw);
    sc::QueueWorldEffects();
    w.Draw(pictureWidth, pictureHeight);
    if (!DebugMenu_HudHidden()) world::Hud3D_Draw(pictureWidth, pictureHeight);
    agl::EndFrame(ape::ApeCore_Window(), true, false, true);
    return true;
}

} // namespace game
