// The HUD's 3D layer: see hud3d.h and notes/GUI.md "The HUD's 3D layer".
#include "hud3d.h"

#include <GLFW/glfw3.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>

#include "../agl/agl_internal.h"
#include "../ape/ape.h"
#include "../ape/core.h"
#include "../ape/tune.h"
#include "../game/director.h"
#include "../game/display.h"
#include "../game/game.h"
#include "../ui/gui_widget.h"
#include "world.h"

namespace world {

namespace {
constexpr float kWide = 16.0f / 9.0f, kNarrow = 4.0f / 3.0f;

// one HUD entity's geometry (C8e0d88: its GeomInstance +0x2c, the anim component +0x30)
struct Geom3D {
    game::Hud* hud = nullptr;
    World* source = nullptr;
    // the animations (FUN_0027df78: "%s_Intro", "%s_OnUpdate", "%s_Idle", "%s_Outro" of the prefix, else the name)
    enum { Intro, OnUpdate, Idle, Outro };
    const AnimClip* clips[4]{};
    // the skeleton the clips carry (its bones are the prefab's instances by name: STATIC_MainMenuHandleA ...)
    const hp::hk::Skeleton* skeleton = nullptr;
    std::map<uint32_t, int> boneByName;
    std::vector<Qs> pose;
    std::vector<Mat4> model;
    struct Part {
        int instance = -1, bone = -1, scene = -1;
        Mat4 local;          // in its bone's frame (the scene's placement relative to the bone's instance)
        bool hidden = false;  // another language's title (MainMenuScreen_Lifetime's Tag_XX)
        // the game code's changes (Hud3D_SetPart*: the arcade grid's locks, the cursor's token ...)
        bool codeHidden = false, codeDrawLast = false;
        bool hasXf = false, xfWorld = false;
        Mat4 xf;              // after the part's placement, in its own frame (xfWorld: before it, in the HUD's space)
        float codeAlpha = 1;  // its fade (the instance's vf34: the grid's tokens off the cursor at 0x80), its face's too
        float faceColour[3]{1, 1, 1};   // its face's colour bytes / 256 (instance +0x13c: the grid's FUN_002c9058)
        Mat4 placed;          // its world this frame before the code's transform
        Mat4 last;            // its world this frame (the faces follow it, hidden or not)
        int8_t wide = -1;     // a wipe's part wider than 16:9 (wipeWideKind): 0 kept, 1 stretched, 2 moved out
    };
    std::vector<Part> parts;
    // another prefab's copy placed on a part (Hud3D_SetFace: STATIC_GameMenuLock on a token, the prize icons ...)
    struct Face {
        std::string geom;
        std::vector<std::pair<int, int>> clones;
        std::vector<Mat4> local;   // each copy relative to the part
    };
    std::map<int, Face> faces;   // by part index
    std::vector<std::pair<int, int>> clones;
    struct Locator {
        int bone = -1;
        Mat4 local;
        bool found = false;
    };
    std::map<std::string, Locator> locators;   // the text locators (3DTextObject text3D) by name
    AnimPlayer player;
    int phase = 0;           // 0 hidden, 1 intro, 3 idle, 4 outro (C8e0d88's state +0xc0 >> 1)
    Mat4 root;               // its place: the slot and the aspect offset
    Vec3 offset{};           // an independently moving HUD
    // a HUDMenu (C8e0f88; its def FUN_00281e64): the rotation handle's swing and the background fan
    int rotationBone = -1;
    float rotationAngle = 1, rotationDuration = 1, rotationTime = 0;
    std::string bgTexture;
    uint8_t bgColour[4]{255, 255, 255, 255};   // h_4c2e77fd: the fan's centre
    struct Corner {
        std::string name;
        uint8_t colour[4]{255, 255, 255, 255};   // VertColor
    } corners[4];                                // TL, TR, BL, BR
    bool hasBackground = false;
    float bgRef[2]{0, 0};                        // the corners' width and height when first shown (the texture's tiling)
    // a HUDMenu's size (its state's SizeX / SizeY: 0 Default, 1 A, 2 B; FUN_00281e64 through the names at 0x8a5d34):
    // the frame grows with <prefix>_XExpandA .. _XYExpandB and shrinks back with the Contract clips (FUN_002918a8)
    bool visible = true;     // a HUD hidden by its visibility callback can keep its animation state
    bool owned = false;      // the game code draws this geometry in the world (worldOwns)
    int size[2]{0, 0};
    bool sizeHold = false;   // phase 3 holds the size clip's end (an expanded page) instead of the idle loop
    bool sizeBack = false;   // the contract clip plays: the idle loop after it
    bool frozen = false;     // held at its outro's first frame (Hud3D_HoldAtOutroStart: the new level's LevelWipe)
};
std::map<const game::Hud*, std::unique_ptr<Geom3D>> g_geoms;
const agl::Level* g_level = nullptr;
std::unique_ptr<World> g_scoreWorld;

Vec3 col3(const Mat4& m, int c) { return {m.at(0, c), m.at(1, c), m.at(2, c)}; }

// the geometries belong to the level they were copied in: a new level (a minigame's stage, back to the arcade) starts
// over
void checkLevel() {
    World& w = Current();
    if (w.Render() == g_level) return;
    g_geoms.clear();
    g_scoreWorld.reset();
    g_level = w.Render();
}

// MainMenuScreen_Lifetime's "language" (the game's language index) -> the title's tag (STATIC_MainMenuTag_XX)
const char* titleTag(int language) {
    switch (language) {
        case 1: return "FR";
        case 2: return "IT";
        case 3: return "DE";
        case 4: return "ES";
        case 11: return "PL";
        case 12: return "RU";
        case 17: return "BR";
        default: return "EN";
    }
}

// the HUD's place on a screen of this aspect: off 16:9 the original adds 43Offset on a 4:3 screen (vf08 0x28b990,
// FUN_0033b55c); between those it moves in proportion; wider than 16:9: wideShift
Vec3 aspectOffset(const game::Hud& h, float aspect) {
    const float f = (kWide - aspect) / (kWide - kNarrow);   // 0 at 16:9, 1 at 4:3, < 0 wider (wideShift then)
    const float g = std::clamp(f, 0.0f, 1.0f);
    return {h.offset43[0] * g, h.offset43[1] * g, h.offset43[2] * g};
}

float g_aspect = kWide;
// the aspect the HUDs are placed for: the window's, or narrower with Settings.ini [Display] HUD Placement 4:3 / 16:9 /
// 16:10 (game/display.h; Sly 2's option: the side HUDs inside that box, centred; Match Screen, the default, the window)
float hudAspect() { return game::display::HudAspect(g_aspect); }

Mat4 placement(const game::Hud& h) {
    Vec3 p = aspectOffset(h, hudAspect());
    // FUN_00284a34 sums the space occupied by the preceding HUDs. FUN_002849b0
    // flips the offset axes so the slot grows inwards from its corner.
    if (!h.slot.empty()) {
        Vec3 occupied{};
        for (const auto& [name, o] : game::Hud_All())
            if (o->shown && o->slot == h.slot && o->slotPriority < h.slotPriority)
                for (int k = 0; k < 3; ++k) occupied[size_t(k)] += o->slotSize[k];
        if (h.slot == "TR" || h.slot == "BR") occupied[0] = -occupied[0];
        if (h.slot == "TL" || h.slot == "TR") occupied[1] = -occupied[1];
        for (int k = 0; k < 3; ++k) p[size_t(k)] += occupied[size_t(k)];
    }
    return Translate(p);
}

Vec3 wideShift(const Geom3D& g, const Vec3* anchor = nullptr);

// a wipe wider than 16:9 (the original knows 16:9 and 4:3 only; its wipe pages are 16:9): the page and the stripes that
// sweep over it (STATIC_DeathWipe / STATIC_HackingWipe at the root bone, the DeathWipe's ABars / BBars, the HackingWipe's
// black page BG and its Flash) are stretched along the screen's x about the HUD eye so they cover the whole width; the HackingWipe's falling
// code columns (Bar1..) move out with it, keeping their width; the Sly mask, its glows, the hint and the counters stay
// as they are (centred, their 16:9 size)
int8_t wipeWideKind(const std::string& n, int bone) {
    if (bone == 0) return 1;
    auto ends = [&](const char* e) { const size_t k = std::strlen(e); return n.size() >= k && n.compare(n.size() - k, k, e) == 0; };
    if (ends("Bars") || ends("Flash") || ends("BG")) return 1;
    if (n.rfind("STATIC_HackingWipeBar", 0) == 0) return 2;
    return 0;
}

Geom3D* build(game::Hud& h) {
    checkLevel();
    World& level = Current();
    if (h.name == "LeaderMenu" && level.Loaded() && !level.Instance(h.geom) && !g_scoreWorld) {
        auto source = std::make_unique<World>();
        if (source->LoadHudSource(game::FrontEnd_Level())) g_scoreWorld = std::move(source);
    }
    World& w = h.name == "LeaderMenu" && g_scoreWorld ? *g_scoreWorld : level;
    if (std::getenv("BENTLEY_HUD3D_DEBUG")) ape::Log("hud3d: show %s (geom %s, world %d)", h.name.c_str(), h.geom.c_str(), int(w.Loaded()));
    if (!w.Loaded() || h.geom.empty()) return nullptr;
    if (auto it = g_geoms.find(&h); it != g_geoms.end()) return it->second.get();
    auto g = std::make_unique<Geom3D>();
    g->hud = &h;
    g->source = &w;
    static const char* suffix[4] = {"_Intro", "_OnUpdate", "_Idle", "_Outro"};
    for (int k = 0; k < 4; ++k) {
        g->clips[k] = w.Anims().Find(h.prefix + suffix[k]);
        if (!g->skeleton && g->clips[k] && g->clips[k]->skeleton) g->skeleton = g->clips[k]->skeleton.get();
    }
    if (g->skeleton) {
        const hp::hk::Skeleton& sk = *g->skeleton;
        for (size_t b = 0; b < sk.bones.size(); ++b) g->boneByName.emplace(ape::HashName(sk.bones[b]), int(b));
        g->pose = sk.reference;
        g->model.resize(sk.reference.size());
    }
    g->clones = w.CloneTree(h.geom);
    if (g->clones.empty()) {
        if (std::getenv("BENTLEY_HUD3D_DEBUG")) ape::Log("hud3d: %s: no geometry %s in the level", h.name.c_str(), h.geom.c_str());
        g_geoms[&h] = nullptr;
        return nullptr;
    }
    const hp::Level& S = w.Scene();
    const std::string tag = std::string("Tag_") + titleTag(game::Language_Get().index);
    // a scene instance's bone: itself or its nearest parent that the skeleton names
    auto boneOf = [&](int scene, int* boneScene) {
        for (int p = scene, guard = 0; p >= 0 && guard < 64; p = S.instances[size_t(p)].parent, ++guard) {
            const auto b = g->boneByName.find(S.instances[size_t(p)].nameHash);
            if (b != g->boneByName.end()) {
                *boneScene = p;
                return b->second;
            }
        }
        *boneScene = -1;
        return -1;
    };
    // a meter (h_d22f2156) without h_b462edb6 (C8e0e48 +0xb4: the ship's and the tank's) shows no power bar: RPCS3's
    // ship / tank dishes have no power wedge, the speeder's (1) has its yellow one. Its parts: MeterPower, its
    // background (h_ea6a4861) and outline (the bar's name with Outline for Bar: STATIC_TankPMOutline)
    std::vector<uint32_t> noPower;
    if (h.node && h.node.NameHash() == 0xd22f2156u) {
        bool showPower = false;
        h.node.GetBool(0xb462edb6u, &showPower, false);
        const char* pm = h.node.GetString("MeterPower");
        const char* pbg = h.node.GetString(0xea6a4861u);
        if (!showPower && pm) {
            std::string outline = pm;
            if (const size_t at = outline.rfind("Bar"); at != std::string::npos) outline.replace(at, 3, "Outline");
            noPower = {ape::HashName(pm), ape::HashName(outline)};
            if (pbg) noPower.push_back(ape::HashName(pbg));
        }
    }
    for (const auto& [instance, scene] : g->clones) {
        Geom3D::Part part;
        if (std::find(noPower.begin(), noPower.end(), S.instances[size_t(scene)].nameHash) != noPower.end()) part.hidden = true;
        part.instance = instance;
        part.scene = scene;
        int bs = -1;
        part.bone = boneOf(scene, &bs);
        const Mat4 sw = w.InstanceWorld(S.instances[size_t(scene)]);
        part.local = bs >= 0 ? w.InstanceWorld(S.instances[size_t(bs)]).inverse() * sw : sw;
        for (int p = scene, guard = 0; p >= 0 && guard < 64; p = S.instances[size_t(p)].parent, ++guard) {
            const std::string& n = S.instances[size_t(p)].name;
            const size_t at = n.find("Tag_");
            if (at != std::string::npos && n.size() == at + 6) part.hidden = n.compare(at, 6, tag) != 0;
        }
        g->parts.push_back(part);
    }
    // the text locators: a bone, or a scene instance under one
    auto addLocator = [&](const std::string& name) {
        if (name.empty() || g->locators.count(name)) return;
        Geom3D::Locator l;
        if (const auto b = g->boneByName.find(ape::HashName(name)); b != g->boneByName.end()) {
            l.bone = b->second, l.found = true;
        } else if (const auto it = S.instanceByName.find(ape::HashName(name)); it != S.instanceByName.end()) {
            int bs = -1;
            l.bone = boneOf(it->second, &bs);
            const Mat4 sw = w.InstanceWorld(S.instances[size_t(it->second)]);
            l.local = bs >= 0 ? w.InstanceWorld(S.instances[size_t(bs)]).inverse() * sw : sw;
            l.found = true;
        }
        g->locators[name] = l;
    };
    for (const game::HudText& t : h.texts) addLocator(t.text3D);
    for (const auto& [sn, v] : h.states)
        for (const game::HudText& t : v) addLocator(t.text3D);
    // a HUDMenu's rotation handle and background (FUN_00281e64: RotationHandle, RotationAngle, RotationDuration,
    // BgTexture, h_4c2e77fd, TLPoint / TRPoint / BLPoint / BRPoint Name + VertColor)
    if (h.node && h.node.NameHash() == ape::HashName("HUDMenu")) {
        const ape::XmbNode& n = h.node;
        if (const char* rh = n.GetString("RotationHandle"))
            if (const auto b = g->boneByName.find(ape::HashName(rh)); b != g->boneByName.end()) g->rotationBone = b->second;
        n.GetFloat(ape::HashName("RotationAngle"), &g->rotationAngle, 1.0f);
        n.GetFloat(ape::HashName("RotationDuration"), &g->rotationDuration, 1.0f);
        if (const char* bg = n.GetString("BgTexture")) g->bgTexture = bg;
        const uint8_t white[4]{255, 255, 255, 255};
        n.GetColour(0x4c2e77fdu, g->bgColour, white);
        static const char* kCorner[4] = {"TLPoint", "TRPoint", "BLPoint", "BRPoint"};
        int found = 0;
        for (int k = 0; k < 4; ++k)
            if (const ape::XmbNode c = n.FirstChild(kCorner[k])) {
                if (const char* name = c.GetString("Name")) g->corners[k].name = name, addLocator(name), ++found;
                c.GetColour(ape::HashName("VertColor"), g->corners[k].colour, white);
            }
        g->hasBackground = found == 4 && !g->bgTexture.empty();
    }
    if (std::getenv("BENTLEY_HUD3D_DEBUG")) {
        ape::Log("hud3d: %s geom %s: %zu instances, skeleton %s (%zu bones), clips %d%d%d%d", h.name.c_str(), h.geom.c_str(), g->parts.size(),
                 g->skeleton ? g->skeleton->name.c_str() : "-", g->skeleton ? g->skeleton->bones.size() : size_t(0), g->clips[0] != nullptr,
                 g->clips[1] != nullptr, g->clips[2] != nullptr, g->clips[3] != nullptr);
        for (const auto& [n, l] : g->locators) ape::Log("hud3d:   locator %s bone %d found %d", n.c_str(), l.bone, int(l.found));
        for (int k = 0; k < 4; ++k) {
            const AnimClip* c = g->clips[k];
            if (!c) continue;
            ape::Log("hud3d:   clip %s %.3f s, %zu tracks", c->name.c_str(), c->duration, c->trackNames.size());
            std::vector<Qs> a, b;
            c->Sample(0, a), c->Sample(c->duration, b);
            for (size_t t = 0; t < c->trackNames.size() && t < a.size(); ++t)
                ape::Log("hud3d:     %-32s t0 (%.3f %.3f %.3f) r (%.2f %.2f %.2f %.2f) s %.2f | end (%.3f %.3f %.3f) r (%.2f %.2f %.2f %.2f) s %.2f", c->trackNames[t].c_str(),
                         a[t].t[0], a[t].t[1], a[t].t[2], a[t].r[0], a[t].r[1], a[t].r[2], a[t].r[3], a[t].s[0], b[t].t[0], b[t].t[1], b[t].t[2], b[t].r[0], b[t].r[1],
                         b[t].r[2], b[t].r[3], b[t].s[0]);
        }
    }
    Geom3D* out = g.get();
    g_geoms[&h] = std::move(g);
    return out;
}

void play(Geom3D& g, int which, bool loop) {
    // The original LevelWipe intro and outro pass 1.0 to FUN_00372660, like the other HUD clips.
    g.player.Play(g.clips[which], 1.0f, 0, loop ? EndState::Loop : EndState::Hold, false);
}

// a HUDMenu state's sizes (SizeX / SizeY: "Default" 0, "A" 1, "B" 2)
void stateSize(const game::Hud& h, const std::string& state, int out[2]) {
    out[0] = out[1] = 0;
    if (!h.node) return;
    for (ape::XmbNode s = h.node.FirstChild("state"); s; s = s.NextSibling("state")) {
        const char* n = s.GetString("Name");
        if (!n || state != n) continue;
        static const char* kAxis[2] = {"SizeX", "SizeY"};
        for (int k = 0; k < 2; ++k)
            if (const char* v = s.GetString(kAxis[k])) out[k] = !std::strcmp(v, "A") ? 1 : !std::strcmp(v, "B") ? 2 : 0;
    }
}
// the size clip between the default frame and sizes (x, y): FUN_002918a8's tables (0x8a5ae8 ...): both the same
// "XY", only y "Y", else "X", with the size's letter
const AnimClip* sizeClip(const game::Hud& h, const int sz[2], bool expand) {
    const char* axis = sz[0] == sz[1] ? "XY" : sz[0] == 0 ? "Y" : "X";
    const int n = sz[0] == 0 ? sz[1] : sz[0];
    if (n <= 0) return nullptr;
    return Current().Anims().Find(h.prefix + "_" + axis + (expand ? "Expand" : "Contract") + (n == 1 ? "A" : "B"));
}
// to the sizes of a state: the expand clip held, or the contract clip then the idle loop
void resize(Geom3D& g, const int to[2]) {
    if (to[0] == g.size[0] && to[1] == g.size[1]) return;
    const int from[2] = {g.size[0], g.size[1]};
    g.size[0] = to[0], g.size[1] = to[1];
    if (g.phase != 3) return;   // (after the intro)
    if (to[0] || to[1]) {
        if (const AnimClip* c = sizeClip(*g.hud, to, true)) g.player.Play(c, 1.0f, 0, EndState::Hold, false), g.sizeHold = true, g.sizeBack = false;
    } else if (const AnimClip* c = sizeClip(*g.hud, from, false)) {
        g.player.Play(c, 1.0f, 0, EndState::Hold, false), g.sizeHold = true, g.sizeBack = true;
    } else {
        g.sizeHold = g.sizeBack = false;
        if (g.clips[Geom3D::Idle]) play(g, Geom3D::Idle, true);
    }
}

// a HUD geometry the game code places in the world itself (System Cracker's GameMenu / ChallengeMenu / ScoreMenu as
// entities in front of its camera, game/systemcracker.cpp): the layer leaves that HUD's geometry and texts to it
bool worldOwns(const std::string& geom) {
    for (const auto& e : Current().Entities())
        if (e->def && e->def->name == geom) return true;
    return false;
}

// the pose of this frame, the instances placed and shown (or hidden)
Mat4 hudEyeWorld();
// a wipe held on its page (the loading screen: Hud3D_HoldAtOutroStart) hides the other HUDs (the level loaded under it
// shows its prompts already; RPCS3 shows only the page until the outro)
bool isWipe(const Geom3D& g) { return g.hud && g.hud->node && g.hud->node.NameHash() == 0xe131e1a4u; }
bool pageHeld() {
    for (const auto& [h, gp] : g_geoms)
        if (gp && gp->frozen && gp->phase != 0) return true;
    return false;
}
// a wipe over the screen: the other HUDs' texts (the GUI draws them after the HUD pass) are hidden while its stripes
// cover them: its intro after 0.25 s (RPCS3 gui4_a load_*: the screen black from ~20 frames after the press, the corner
// prompts under the stripes), its idle / held page, its outro until its last 0.25 s
bool wipeCovers() {
    for (const auto& [h, gp] : g_geoms) {
        if (!gp || !isWipe(*gp) || gp->phase == 0) continue;
        const float t = gp->player.time, d = gp->player.clip ? gp->player.clip->duration : 0;
        if (gp->phase == 3 || (gp->phase == 1 && t >= 0.25f) || (gp->phase == 4 && t < d - 0.25f)) return true;
    }
    return false;
}
void apply(Geom3D& g) {
    World& w = *g.source;
    agl::Level* L = w.Render();
    if (!L) return;
    if (g.skeleton && g.player.clip) {
        const hp::hk::Skeleton& sk = *g.skeleton;
        std::vector<Qs> tracks;
        g.player.clip->Sample(g.player.time, tracks);
        g.pose = sk.reference;
        const std::vector<int>& bones = g.player.clip->BoneMap(sk);
        for (size_t t = 0; t < tracks.size() && t < bones.size(); ++t)
            if (bones[t] >= 0 && size_t(bones[t]) < g.pose.size()) g.pose[size_t(bones[t])] = tracks[t];
    }
    if (g.skeleton) {
        const hp::hk::Skeleton& sk = *g.skeleton;
        // a HUDMenu's swing (C8e0f88::vf08 0x2925f8 + 0x293f50): the rotation handle turned about the y axis between
        // -RotationAngle and +RotationAngle degrees, (1 - cos(pi x the ping-pong phase of t / RotationDuration)) eased
        float swing = 0;
        if (g.rotationBone >= 0 && g.rotationDuration > 0) {
            const float x = g.rotationTime / g.rotationDuration;
            const float fl = std::floor(x), fr = x - fl;
            const float ph = (int(fl) & 1) ? 1.0f - fr : fr;
            swing = ((1.0f - std::cos(ph * 3.1415927f)) * g.rotationAngle - g.rotationAngle) * 0.017453292f;
        }
        for (size_t b = 0; b < g.pose.size(); ++b) {
            const int p = b < sk.parents.size() ? sk.parents[b] : -1;
            // (0x293f50 sets the handle instance's own local matrix to the turn; the animation's pose comes after it,
            // so the handle swings about its parent's origin: RPCS3's menus sway +-25 px at the frame's depth)
            const Mat4 local = int(b) == g.rotationBone && swing != 0 ? RotateY(swing) * FromQs(g.pose[b]) : FromQs(g.pose[b]);
            g.model[b] = p >= 0 && size_t(p) < b ? g.model[size_t(p)] * local : local;
        }
    }
    Vec3 shift = wideShift(g);
    for (int k = 0; k < 3; ++k) shift[k] += g.offset[k];
    g.root = Translate(shift) * placement(*g.hud);
    // a wipe (C8e0f08, h_e131e1a4: the LevelWipe / DeathWipe) covers the other HUDs (RPCS3 gui4_a load_*: its stripes
    // over the cabinet's grid and its prompts): its geometry scaled by 0.2 about the HUD camera's eye, so it draws in front of every other
    // HUD geometry and corner prompt with the same picture (a uniform scale about the eye does not change the projection)
    const bool wipe = isWipe(g);
    if (wipe) {
        const Mat4 eye = hudEyeWorld();
        const Vec3 e{eye.at(0, 3), eye.at(1, 3), eye.at(2, 3)};
        Mat4 sc;
        sc.at(0, 0) = sc.at(1, 1) = sc.at(2, 2) = 0.2f;
        g.root = Translate(e) * sc * Translate({-e[0], -e[1], -e[2]}) * g.root;
    }
    g.owned = g.phase != 0 && worldOwns(g.hud->geom);
    const bool on = g.phase != 0 && g.visible && !g.owned && (isWipe(g) || !pageHeld());
    const float alpha = std::clamp(g.hud->alpha, 0.0f, 1.0f);
    // (a wipe wider than 16:9: wipeWideKind; BENTLEY_WIPE_169=1: the 16:9 page as before)
    static const bool wipe169 = std::getenv("BENTLEY_WIPE_169") != nullptr;
    const bool ripple = g.hud->name == "RippleWipe";
    const float wk = (wipe || ripple) && !wipe169 && g_aspect > kWide + 1e-4f ? g_aspect / kWide : 1.0f;
    Mat4 wideStretch;
    Vec3 wx{1, 0, 0}, we{0, 0, 0};
    if (wk != 1.0f) {
        const Mat4 eye = hudEyeWorld();
        wx = col3(eye, 0), we = col3(eye, 3);
        Mat4 m;   // I + (k - 1) x x^T about the eye
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c) m.at(r, c) = (r == c ? 1.0f : 0.0f) + (wk - 1) * wx[size_t(r)] * wx[size_t(c)];
        wideStretch = Translate(we) * m * Translate({-we[0], -we[1], -we[2]});
    }
    for (Geom3D::Part& p : g.parts) {
        if (p.instance < 0 || size_t(p.instance) >= L->instances.size()) continue;
        agl::InstanceState& in = L->instances[size_t(p.instance)];
        p.placed = p.bone >= 0 && size_t(p.bone) < g.model.size() ? g.root * g.model[size_t(p.bone)] * p.local : g.root * p.local;
        if (wk != 1.0f) {
            if (p.wide < 0) p.wide = ripple ? 1 : p.scene >= 0 ? wipeWideKind(w.Scene().instances[size_t(p.scene)].name, p.bone) : 0;
            if (p.wide == 1) p.placed = wideStretch * p.placed;
            else if (p.wide == 2) {
                const Vec3 o = col3(p.placed, 3);
                const float x = (o[0] - we[0]) * wx[0] + (o[1] - we[1]) * wx[1] + (o[2] - we[2]) * wx[2];
                const float d = (wk - 1) * x;
                p.placed = Translate({wx[0] * d, wx[1] * d, wx[2] * d}) * p.placed;
            }
        }
        p.last = p.hasXf ? (p.xfWorld ? p.xf * p.placed : p.placed * p.xf) : p.placed;
        in.visible = on && !p.hidden && !p.codeHidden && alpha * p.codeAlpha > 0;
        in.drawLast = wipe || p.codeDrawLast;
        if (!in.visible) continue;
        in.world = p.last;
        std::copy_n(p.faceColour, 3, in.colour);
        in.colour[3] = alpha * p.codeAlpha;
    }
    for (auto& [pi, f] : g.faces) {
        const Mat4& at = g.parts[size_t(pi)].last;
        const float a = alpha * g.parts[size_t(pi)].codeAlpha;
        for (size_t k = 0; k < f.clones.size(); ++k) {
            const int i = f.clones[k].first;
            if (i < 0 || size_t(i) >= L->instances.size()) continue;
            agl::InstanceState& in = L->instances[size_t(i)];
            in.visible = on && a > 0;
            in.renderPass = agl::kHudRenderPass;
            in.drawLast = wipe;
            if (!in.visible) continue;
            in.world = at * f.local[k];
            in.colour[3] = a;
            for (int c = 0; c < 3; ++c) in.colour[c] = g.parts[size_t(pi)].faceColour[c];
        }
    }
}

bool show(game::Hud& h) {
    Geom3D* g = build(h);
    if (!g) return false;
    g->visible = true;
    if (g->phase == 1 || g->phase == 3) return true;
    const int first = g->clips[Geom3D::Intro] ? Geom3D::Intro : Geom3D::Idle;
    play(*g, first, first == Geom3D::Idle);
    g->phase = first == Geom3D::Intro ? 1 : 3;
    g->sizeHold = g->sizeBack = false;
    stateSize(h, h.menuState, g->size);   // (the intro's end grows it to its state's size)
    h.busy3D = false;
    apply(*g);
    return true;
}

void hide(game::Hud& h) {
    checkLevel();
    const auto it = g_geoms.find(&h);
    if (it == g_geoms.end() || !it->second) return;
    Geom3D& g = *it->second;
    if (g.clips[Geom3D::Outro]) {
        play(g, Geom3D::Outro, false);
        g.phase = 4;
        h.busy3D = true;
    } else {
        g.phase = 0;
        h.busy3D = false;
    }
    apply(g);
}

void update(float dt) {
    checkLevel();
    // (debug: BENTLEY_HUD3D_SHOW=Name[,fill]: shows that HUD once it exists (a meter at that fill))
    if (const char* d = std::getenv("BENTLEY_HUD3D_SHOW")) {
        std::string n = d;
        float v = -1;
        if (const size_t c = n.find(','); c != std::string::npos) v = float(std::atof(n.c_str() + c + 1)), n.resize(c);
        if (game::Hud* h = game::Hud_Find(n); h && !h->shown && Current().Loaded() && Current().Instance(h->geom)) game::Hud_Show(n);
        if (v >= 0) Hud3D_SetMeter(n, v, v);
    }
    for (auto& [hud, gp] : g_geoms) {
        if (!gp) continue;
        Geom3D& g = *gp;
        if (g.phase == 0 || !g.visible) {
            apply(g);
            continue;
        }
        const bool ended = g.frozen ? false : (g.player.Advance(dt) || (!g.player.clip));
        g.rotationTime += dt;
        if (g.phase == 1 && ended) {
            // FUN_00284ea8(hud, 3): the idle loop after the intro (a HUDMenu in a bigger state: that size)
            if (g.clips[Geom3D::Idle]) play(g, Geom3D::Idle, true);
            g.phase = 3;
            const int want[2] = {g.size[0], g.size[1]};
            g.size[0] = g.size[1] = 0;
            resize(g, want);
        } else if (g.phase == 3 && g.sizeBack && ended) {
            g.sizeHold = g.sizeBack = false;
            if (g.clips[Geom3D::Idle]) play(g, Geom3D::Idle, true);
        } else if (g.phase == 4 && ended) {
            g.phase = 0;
            g.hud->busy3D = false;
        }
        apply(g);
    }
}

// the HUD camera: GameApp's HUD_3D target (the ctor 0x329b38: the fov FUN_003ea3f8, the look-at FUN_00434418 from
// UI.3D.CameraPos to UI.3D.CameraTarget, up +y)
struct HudCamera {
    Mat4 view;
    float fovY = 65;
};
HudCamera camera() {
    static ape::TuneRef fov("UI.3D.FOV"), pos("UI.3D.CameraPos"), target("UI.3D.CameraTarget");
    HudCamera c;
    c.fovY = fov->f > 1 ? fov->f : 65.0f;
    const Vec3 eye{pos->v[0], pos->v[1], pos->v[2]}, at{target->v[0], target->v[1], target->v[2]};
    Vec3 z{eye[0] - at[0], eye[1] - at[1], eye[2] - at[2]};
    float zl = std::sqrt(z[0] * z[0] + z[1] * z[1] + z[2] * z[2]);
    if (zl < 1e-6f) z = {0, 0, 1}, zl = 1;
    for (float& k : z) k /= zl;
    Vec3 x{z[2], 0, -z[0]};   // up (0, 1, 0) x z
    const float xl = std::sqrt(x[0] * x[0] + x[2] * x[2]);
    if (xl < 1e-6f) x = {1, 0, 0};
    else x[0] /= xl, x[2] /= xl;
    const Vec3 y{z[1] * x[2] - z[2] * x[1], z[2] * x[0] - z[0] * x[2], z[0] * x[1] - z[1] * x[0]};
    Mat4 cam;
    for (int r = 0; r < 3; ++r) cam.at(r, 0) = x[size_t(r)], cam.at(r, 1) = y[size_t(r)], cam.at(r, 2) = z[size_t(r)], cam.at(r, 3) = eye[size_t(r)];
    c.view = cam.inverse();
    return c;
}

// wider than 16:9 (the original knows 16:9 and 4:3 only): a HUD at a side of the 16:9 screen (a corner SLOT, or its
// centre further than 0.35 of the half width from the middle: the minigames' meters) keeps its distance from that side:
// it moves out by the screen's extra half width at its depth, (aspect - 16/9) x tan(fov / 2) x depth. The centred
// ones (menus, the Timer, the wipes) stay. Before, the x of 43Offset was extrapolated: right for the corner prompts
// (theirs moves them in by just the 4:3 screen's narrowing) but the arcades' coin counter (TR, 43Offset (0, 0, -1.2))
// stayed at its 16:9 place, ~3/4 across a 32:9 screen, and Alter Ego's POW meter (0.35) went the wrong way.
// 16:9 and narrower: unchanged.
Vec3 wideShift(const Geom3D& g, const Vec3* anchor) {
    const game::Hud& h = *g.hud;
    const float aspect = hudAspect();
    if (aspect <= kWide + 1e-4f || g.parts.empty() || isWipe(g)) return {0, 0, 0};
    Vec3 c{0, 0, 0};
    for (const Geom3D::Part& p : g.parts) {
        const Mat4 m = p.bone >= 0 && size_t(p.bone) < g.model.size() ? g.model[size_t(p.bone)] * p.local : p.local;
        for (int k = 0; k < 3; ++k) c[size_t(k)] += m.at(k, 3);
    }
    for (float& k : c) k /= float(g.parts.size());
    const Vec3 off = aspectOffset(h, aspect);
    for (int k = 0; k < 3; ++k) c[size_t(k)] += off[size_t(k)];
    const HudCamera cam = camera();
    const auto v = cam.view.point({c[0], c[1], c[2]});
    const float depth = std::max(0.1f, -v[2]);
    const float t = std::tan(cam.fovY * 3.14159265f / 360.0f);
    float side = 0;
    if (h.slot.size() >= 2 && (h.slot[1] == 'R' || h.slot[1] == 'L')) side = h.slot[1] == 'R' ? 1.0f : -1.0f;
    else if (const float nx = v[0] / (depth * t * kWide); std::fabs(nx) > 0.35f) side = nx > 0 ? 1.0f : -1.0f;
    if (side == 0) return {0, 0, 0};
    // Use the anchor's depth when shifting another HUD by the same screen distance.
    const float anchorDepth = anchor ? std::max(0.1f, -cam.view.point(*anchor)[2]) : depth;
    const float dx = side * (aspect - kWide) * t * anchorDepth;
    const Mat4 inv = cam.view.inverse();
    return {inv.at(0, 0) * dx, inv.at(1, 0) * dx, inv.at(2, 0) * dx};
}

Mat4 hudEyeWorld() { return camera().view.inverse(); }

Mat4 locatorWorld(const Geom3D& g, const Geom3D::Locator& l) {
    return l.bone >= 0 && size_t(l.bone) < g.model.size() ? g.root * g.model[size_t(l.bone)] * l.local : g.root * l.local;
}

// a text locator on the screen (GUI pixels, y down): its origin projected, GUI pixels per world unit there, turned
// with the locator's up axis
bool anchor(game::Hud& h, const game::HudText& t, gui::Affine* out) {
    checkLevel();
    const auto it = g_geoms.find(&h);
    if (it == g_geoms.end() || !it->second || it->second->phase == 0 || !it->second->visible || it->second->owned) return false;
    Geom3D& g = *it->second;
    if (!isWipe(g) && (pageHeld() || wipeCovers())) return false;
    const auto li = g.locators.find(t.text3D);
    if (li == g.locators.end() || !li->second.found) return false;
    const Geom3D::Locator& l = li->second;
    Mat4 world = locatorWorld(g, l);
    // (a locator that is a part the game code moved (Hud3D_SetPartTransform: the grid's "required" bubble): where it is)
    {
        const uint32_t lh = ape::HashName(t.text3D);
        const hp::Level& S = g.source->Scene();
        for (const Geom3D::Part& p : g.parts)
            if (p.hasXf && p.scene >= 0 && S.instances[size_t(p.scene)].nameHash == lh) world = p.last;
    }
    const HudCamera cam = camera();
    const Mat4 v = cam.view * world;
    const Vec3 o = col3(v, 3), up = col3(v, 1);
    const float depth = -o[2];
    if (depth < 1e-3f) return false;
    float sx = 1, sy = 1;
    Hud3D_GuiScale(g_aspect, &sx, &sy);
    const float f = 1.0f / std::tan(cam.fovY * 3.14159265f / 360.0f);
    const float ndcX = f / g_aspect * o[0] / depth, ndcY = f * o[1] / depth;
    const float k = 360.0f * sy * f / depth;   // GUI pixels per world unit at the locator
    // the frame in the locator's plane, projected (the original draws the 3D texts with the locator's matrix): the
    // screen's change per world unit along the locator's x (the frame's +x) and its y (the frame's -y) at its origin.
    // A locator turned away from the camera foreshortens its text as it does its geometry: the title's "Press START
    // button" rides its lozenge as it flies in edge-on (before: drawn face-on at full size over the tilted lozenge)
    out->tx = 640.0f + ndcX * 640.0f * sx, out->ty = 360.0f - ndcY * 360.0f * sy;
    static const bool flat = std::getenv("BENTLEY_HUD3D_FLATTEXT") != nullptr;   // (comparisons: the face-on text as before)
    auto screenOf = [&](const Vec3& pv, float* x, float* y) {
        const float dz = std::max(-pv[2], 1e-4f);
        *x = 640.0f + f / g_aspect * pv[0] / dz * 640.0f * sx, *y = 360.0f - f * pv[1] / dz * 360.0f * sy;
    };
    const Vec3 xv = col3(v, 0);
    const float dh = 0.01f;
    float x1, y1, x2, y2;
    screenOf({o[0] + xv[0] * dh, o[1] + xv[1] * dh, o[2] + xv[2] * dh}, &x1, &y1);
    screenOf({o[0] + up[0] * dh, o[1] + up[1] * dh, o[2] + up[2] * dh}, &x2, &y2);
    if (!flat) {
        out->a = (x1 - out->tx) / dh, out->b = (y1 - out->ty) / dh;
        out->c = -(x2 - out->tx) / dh, out->d = -(y2 - out->ty) / dh;
        // (the locators' x axes point to the screen's left (the prefabs face the HUD camera from behind): the frame's
        // +x is the right of its down, as the face-on placement had it)
        if (out->a * out->d - out->b * out->c < 0) out->a = -out->a, out->b = -out->b;
    } else {
        const float ul = std::sqrt(up[0] * up[0] + up[1] * up[1]);
        const float s = std::sqrt(up[0] * up[0] + up[1] * up[1] + up[2] * up[2]);
        const float ux = ul > 1e-6f ? up[0] / ul : 0, uy = ul > 1e-6f ? up[1] / ul : 1;
        // on the screen (y down): the frame's +y is the locator's down, its +x the right of that
        const float dx = -ux, dy = uy, rx = uy, ry = ux;
        out->a = k * s * rx, out->b = k * s * ry, out->c = k * s * dx, out->d = k * s * dy;
    }
    if (const char* d = std::getenv("BENTLEY_HUD3D_ANCHORS"); d && long(ape::Frame()) == std::atol(d))
        ape::Log("hud3d anchor %s.%s (%s): at (%.1f %.1f) k %.2f depth %.3f world (%.3f %.3f %.3f)", t.parentFrame.c_str(), t.textFrame.c_str(), t.text3D.c_str(), out->tx,
                 out->ty, k, depth, world.at(0, 3), world.at(1, 3), world.at(2, 3));
    return true;
}

void menuState(game::Hud& h, const std::string& state) {
    checkLevel();
    const auto it = g_geoms.find(&h);
    if (it == g_geoms.end() || !it->second) return;
    int sz[2];
    stateSize(h, state, sz);
    resize(*it->second, sz);
}
}  // namespace

namespace {
Geom3D* geomOf(const std::string& hudName) {
    checkLevel();
    game::Hud* h = game::Hud_Find(hudName);
    if (!h) return nullptr;
    const auto it = g_geoms.find(h);
    return it == g_geoms.end() ? nullptr : it->second.get();
}
// the parts of that name (and, with `tree`, everything under it in the prefab)
template <class F>
void forParts(Geom3D& g, const std::string& name, bool tree, F&& f) {
    const hp::Level& S = g.source->Scene();
    const uint32_t h = ape::HashName(name);
    for (size_t i = 0; i < g.parts.size(); ++i) {
        int s = g.parts[i].scene;
        bool hit = false;
        for (int guard = 0; s >= 0 && guard < 64 && !hit; s = tree ? S.instances[size_t(s)].parent : -1, ++guard) hit = S.instances[size_t(s)].nameHash == h;
        if (hit) f(int(i), g.parts[i]);
    }
}
// a point of the HUD's space on the screen (GUI pixels, y down) and GUI pixels per world unit there
bool projectHud(const Mat4& world, float* x, float* y, float* k) {
    const HudCamera cam = camera();
    const Mat4 v = cam.view * world;
    const Vec3 o = col3(v, 3);
    const float depth = -o[2];
    if (depth < 1e-3f) return false;
    float sx = 1, sy = 1;
    Hud3D_GuiScale(g_aspect, &sx, &sy);
    const float f = 1.0f / std::tan(cam.fovY * 3.14159265f / 360.0f);
    *x = 640.0f + f / g_aspect * o[0] / depth * 640.0f * sx;
    *y = 360.0f - f * o[1] / depth * 360.0f * sy;
    if (k) *k = 360.0f * sy * f / depth;
    return true;
}
}  // namespace

int Hud3D_Phase(const std::string& hudName) {
    const Geom3D* g = geomOf(hudName);
    return g ? g->phase : -1;
}

void Hud3D_SetVisible(const std::string& hudName, bool visible) {
    if (Geom3D* g = geomOf(hudName)) {
        g->visible = visible;
        apply(*g);
    }
}

void Hud3D_ResizeMenu(const std::string& hudName, const std::string& state) {
    if (game::Hud* h = game::Hud_Find(hudName)) menuState(*h, state);
}

bool Hud3D_MenuResizing(const std::string& hudName) {
    const Geom3D* g = geomOf(hudName);
    return g && g->sizeHold && !g->player.done;
}

void Hud3D_SkipIntro(const std::string& hudName) {
    Geom3D* g = geomOf(hudName);
    if (!g || g->phase != 1) return;
    if (g->clips[Geom3D::Idle]) play(*g, Geom3D::Idle, true);
    else if (g->clips[Geom3D::Intro]) g->player.Play(g->clips[Geom3D::Intro], 1.0f, g->clips[Geom3D::Intro]->duration, EndState::Hold, false);
    g->phase = 3;
    apply(*g);
}

// a HUD taken away at once, without its outro (a minigame's win: the play HUD is gone the frame after the trigger)
void Hud3D_HideNow(const std::string& hudName) {
    Geom3D* g = geomOf(hudName);
    if (!g || g->phase == 0) return;
    g->phase = 0;
    if (g->hud) g->hud->busy3D = false;
    apply(*g);
}

void Hud3D_HoldAtOutroStart(const std::string& hudName, bool hold) {
    Geom3D* g = geomOf(hudName);
    if (!g) return;
    // (the page between the intro and the outro: the intro's last frame; RPCS3 shows the DeathWipe's black page with
    // the hint while the FrontEnd loads, the HackingWipe's the same in a stage)
    const int at = g->clips[Geom3D::Intro] ? Geom3D::Intro : Geom3D::Outro;
    if (hold && g->clips[at]) {
        g->player.Play(g->clips[at], 1.0f, 0, EndState::Hold, false, at == Geom3D::Intro ? g->clips[at]->duration : 0.0f);
        g->phase = 3;
        g->frozen = true;
        apply(*g);
    } else {
        g->frozen = false;
    }
}

void Hud3D_PauseOutro(const std::string& hudName, bool paused) {
    if (Geom3D* g = geomOf(hudName); g && g->phase == 4)
        g->player.speed = paused ? 0.0f : 1.0f;
}

float Hud3D_ClipTime(const std::string& hudName, float* duration) {
    const Geom3D* g = geomOf(hudName);
    if (duration) *duration = g && g->player.clip ? g->player.clip->duration : 0;
    return g && g->player.clip ? g->player.time : 0;
}

bool Hud3D_PartScreen(const std::string& hudName, const std::string& part, float* x, float* y, float* k) {
    Geom3D* g = geomOf(hudName);
    if (!g || g->phase == 0) return false;
    // a part of the geometry, else a text locator
    const Mat4* at = nullptr;
    forParts(*g, part, false, [&](int, Geom3D::Part& p) {
        if (!at) at = &p.last;
    });
    if (at) return projectHud(*at, x, y, k);
    const auto li = g->locators.find(part);
    if (li != g->locators.end() && li->second.found) return projectHud(locatorWorld(*g, li->second), x, y, k);
    // (a locator the HUD's texts don't name: added on first use)
    const hp::Level& S = Current().Scene();
    const auto it = S.instanceByName.find(ape::HashName(part));
    if (it == S.instanceByName.end()) return false;
    for (const Geom3D::Part& p : g->parts)
        for (int s = it->second, guard = 0; s >= 0 && guard < 64; s = S.instances[size_t(s)].parent, ++guard)
            if (s == p.scene) {
                Geom3D::Locator l;
                l.bone = p.bone;
                const Mat4 sw = Current().InstanceWorld(S.instances[size_t(it->second)]);
                l.local = p.local * Current().InstanceWorld(S.instances[size_t(p.scene)]).inverse() * sw;
                l.found = true;
                g->locators[part] = l;
                return projectHud(locatorWorld(*g, l), x, y, k);
            }
    return false;
}

void Hud3D_SetPartHidden(const std::string& hudName, const std::string& part, bool hidden, bool tree) {
    Geom3D* g = geomOf(hudName);
    if (!g) return;
    forParts(*g, part, tree, [&](int, Geom3D::Part& p) { p.codeHidden = hidden; });
}

void Hud3D_SetPartDrawLast(const std::string& hudName, const std::string& part, bool last, bool tree) {
    if (Geom3D* g = geomOf(hudName))
        forParts(*g, part, tree, [&](int, Geom3D::Part& p) { p.codeDrawLast = last; });
}

void Hud3D_SetPartTransform(const std::string& hudName, const std::string& part, const Mat4* xf, bool hudSpace, bool tree) {
    Geom3D* g = geomOf(hudName);
    if (!g) return;
    forParts(*g, part, tree, [&](int, Geom3D::Part& p) {
        p.hasXf = xf != nullptr, p.xfWorld = hudSpace;
        if (xf) p.xf = *xf;
    });
}

void Hud3D_SetWidthScale(const std::string& hudName, float k) {
    Geom3D* g = geomOf(hudName);
    if (!g) return;
    Mat4 m;
    m.at(0, 0) = k;
    for (Geom3D::Part& p : g->parts) {
        if (p.hasXf && !p.xfWorld) continue;   // (a part the game code turns itself keeps its own)
        p.hasXf = k != 1.0f, p.xfWorld = true, p.xf = m;
    }
}

bool Hud3D_PartWorld(const std::string& hudName, const std::string& part, Mat4* out, bool placed) {
    Geom3D* g = geomOf(hudName);
    if (!g || g->phase == 0) return false;
    bool found = false;
    forParts(*g, part, false, [&](int, Geom3D::Part& p) {
        if (!found) *out = placed ? p.placed : p.last, found = true;
    });
    if (!found && placed) {
        const auto bone = g->boneByName.find(ape::HashName(part));
        if (bone != g->boneByName.end() && size_t(bone->second) < g->model.size()) {
            *out = g->root * g->model[size_t(bone->second)];
            found = true;
        }
    }
    return found;
}

void Hud3D_SetFaceColour(const std::string& hudName, const std::string& part, const float rgb[3]) {
    Geom3D* g = geomOf(hudName);
    if (!g) return;
    forParts(*g, part, false, [&](int, Geom3D::Part& p) { std::copy(rgb, rgb + 3, p.faceColour); });
}

void Hud3D_SetPartAlpha(const std::string& hudName, const std::string& part, float alpha, bool tree) {
    Geom3D* g = geomOf(hudName);
    if (!g) return;
    forParts(*g, part, tree, [&](int, Geom3D::Part& p) { p.codeAlpha = std::clamp(alpha, 0.0f, 1.0f); });
}

void Hud3D_SetFace(const std::string& hudName, const std::string& part, const std::string& geom) {
    Geom3D* g = geomOf(hudName);
    if (!g) return;
    World& w = Current();
    const hp::Level& S = w.Scene();
    int at = -1;
    forParts(*g, part, false, [&](int i, Geom3D::Part&) {
        if (at < 0) at = i;
    });
    if (at < 0) return;
    auto it = g->faces.find(at);
    if (it != g->faces.end() && it->second.geom == geom) return;
    if (it != g->faces.end()) {
        w.ReleaseClones(it->second.clones);
        g->faces.erase(it);
    }
    if (geom.empty()) return;
    const auto root = S.instanceByName.find(ape::HashName(geom));
    if (root == S.instanceByName.end()) return;
    Geom3D::Face f;
    f.geom = geom;
    f.clones = w.CloneTree(geom);
    const Mat4 inv = w.InstanceWorld(S.instances[size_t(root->second)]).inverse();
    for (const auto& [instance, scene] : f.clones) f.local.push_back(inv * w.InstanceWorld(S.instances[size_t(scene)]));
    g->faces[at] = std::move(f);
    apply(*g);
}

void Hud3D_ClearParts(const std::string& hudName) {
    Geom3D* g = geomOf(hudName);
    if (!g) return;
    for (Geom3D::Part& p : g->parts) p.codeHidden = false, p.codeDrawLast = false, p.hasXf = false, p.codeAlpha = 1, p.faceColour[0] = p.faceColour[1] = p.faceColour[2] = 1;
    for (auto& [i, f] : g->faces) Current().ReleaseClones(f.clones);
    g->faces.clear();
    apply(*g);
}

void Hud3D_SetMeter(const std::string& hudName, float health, float power) {
    checkLevel();
    game::Hud* h = game::Hud_Find(hudName);
    if (!h) return;
    const auto it = g_geoms.find(h);
    if (it == g_geoms.end() || !it->second || !h->node) return;
    agl::Level* L = Current().Render();
    const hp::Level& S = Current().Scene();
    // FUN_00286d90 (C8e0e48::vf08, the meter's own update): the bar (MeterHealth) and its background (h_edb0120a:
    // STATIC_TankHMBarBG, the red under it) both get u offset 0.5 + 0.5 x the value: at 1 the red is gone, at 0 the
    // dish is all red. The power bar the same (FUN_0028a290's pair), shown only on a meter with h_b462edb6 (build()).
    auto fill = [&](uint32_t barAttr, uint32_t bgAttr, float v) {
        if (v < 0) return;
        const char* bar = h->node.GetString(barAttr);
        const char* bg = h->node.GetString(bgAttr);
        const uint32_t bh = bar ? ape::HashName(bar) : 0, gh = bg ? ape::HashName(bg) : 0;
        for (const auto& [instance, scene] : it->second->clones) {
            const uint32_t n = S.instances[size_t(scene)].nameHash;
            if ((bh && n == bh) || (gh && n == gh)) agl::SetMaterialUv(*L, instance, 0, 0.5f + 0.5f * std::clamp(v, 0.0f, 1.0f));
        }
    };
    fill(ape::HashName("MeterHealth"), 0xedb0120au, health);
    fill(ape::HashName("MeterPower"), 0xea6a4861u, power);
    fill(ape::HashName("POWMeter"), 0xc9566036u, power);   // (Alter Ego's POW meter, h_81de879d: its bar and background)
}

float Hud3D_Aspect() { return g_aspect; }

void Hud3D_SetPosition(const std::string& hudName, const Vec3& position) {
    if (Geom3D* g = geomOf(hudName)) {
        g->offset = position;
        apply(*g);
    }
}

void Hud3D_AspectOffset(const std::string& hudName, float out[3]) {
    out[0] = out[1] = out[2] = 0;
    if (const game::Hud* h = game::Hud_Find(hudName)) {
        const Vec3 o = aspectOffset(*h, hudAspect());
        out[0] = o[0], out[1] = o[1], out[2] = o[2];
    }
}

void Hud3D_GuiScale(float aspect, float* sx, float* sy) {
    *sx = std::max(1.0f, aspect / kWide);
    *sy = std::max(1.0f, kWide / std::max(aspect, 0.1f));
}

agl::Mat4 Hud3D_FromScene(const agl::Mat4& scene) {
    const agl::View sv = Current().View(g_aspect);
    const HudCamera hc = camera();
    Mat4 v = sv.view * scene;
    const float k = (hc.fovY - sv.fovY) / 100.0f + 1.0f;
    for (int r = 0; r < 3; ++r) v.at(r, 3) *= k;
    return hc.view.inverse() * v;
}

agl::View Hud3D_Camera(float aspect) {
    const HudCamera c = camera();
    agl::View v;
    v.view = c.view;
    v.fovY = c.fovY;
    v.nearZ = 0.1f, v.farZ = 100.0f;
    v.aspect = aspect;
    return v;
}

Vec3 PointPickups::TargetPosition(const Vec3& authored) const {
    const Geom3D* target = targetHud_ ? geomOf(targetHud_) : nullptr;
    if (!target) return authored;
    const Vec3 placed = placement(*target->hud).point(authored);
    const Vec3 wide = wideShift(*target, &placed);
    return {placed[0] + wide[0], placed[1] + wide[1], placed[2] + wide[2]};
}

void PointPickups::Spawn(const Vec3& source, int points, const PointPickupMotion& motion, const char* trace) {
    const float aspect = Hud3D_Aspect();
    const Vec3 cameraPoint = Current().View(aspect).view.point(source);
    if (cameraPoint[2] >= 0) return;
    // FUN_00226638 uses the gameplay point at 30% of its distance in the HUD camera's axes.
    const Vec3 position = Hud3D_Camera(aspect).view.inverse().point({cameraPoint[0] * 0.3f, cameraPoint[1] * 0.3f, cameraPoint[2] * 0.3f});
    const Vec3 target = TargetPosition(motion.target);
    const float dx = target[0] - position[0], dy = target[1] - position[1];
    const float distance = std::hypot(dx, dy);
    Vec3 velocity{};
    if (motion.startSpeed > 0) {
        Vec3 random;
        for (float& v : random) {
            rng_.Step();
            v = 2 * (float(rng_.last16) * 1.5259022e-05f) - 1;
        }
        const float length = std::sqrt(random[0] * random[0] + random[1] * random[1] + random[2] * random[2]);
        const float scale = length > 1e-6f ? 1.0f / length : 0.0f;
        velocity = {random[0] * scale, random[1] * scale, 0};
    }
    if (distance > 0.1f) {
        const float scale = motion.startSpeed / distance;
        velocity[0] -= dy * scale;
        velocity[1] += dx * scale;
    }
    std::string name = "Scoring" + std::to_string(++nextId_);
    if (!game::Hud_ShowClone("PointPickup", name, std::to_string(points))) return;
    Hud3D_SetPosition(name, position);
    ape::TraceCall(trace, "%s %d from %.2f %.2f %.2f to %.2f %.2f %.2f @%d", name.c_str(), points, source[0], source[1], source[2],
                   motion.target[0], motion.target[1], motion.target[2], ape::Frame());
    popups_.push_back({std::move(name), position, velocity, motion});
}

void PointPickups::Update(float dt) {
    std::erase_if(popups_, [this, dt](Popup& popup) {
        // FUN_0028b6f8 integrates the spring acceleration and releases the HUD at rest.
        const Vec3 target = TargetPosition(popup.motion.target);
        float distance2 = 0, speed2 = 0;
        for (size_t i = 0; i < popup.position.size(); ++i) {
            const float delta = target[i] - popup.position[i];
            const float dv = (delta * popup.motion.spring - popup.velocity[i] * popup.motion.damping) * dt;
            popup.position[i] += (popup.velocity[i] + dv * 0.5f) * dt;
            popup.velocity[i] += dv;
            const float remaining = target[i] - popup.position[i];
            distance2 += remaining * remaining;
            speed2 += popup.velocity[i] * popup.velocity[i];
        }
        if (std::sqrt(distance2) < 0.1f && std::sqrt(speed2) < 1.0f) {
            game::Hud_RemoveClone(popup.name);
            return true;
        }
        Hud3D_SetPosition(popup.name, popup.position);
        return false;
    });
}

void PointPickups::Clear() {
    for (const Popup& popup : popups_) game::Hud_RemoveClone(popup.name);
    popups_.clear();
    nextId_ = 0;
    rng_ = {0x12345678u};
}

void Hud3D_Install() {
    game::HudLayer l;
    l.show = show;
    l.hide = hide;
    l.introPlaying = [](const game::Hud& h) {
        const auto it = g_geoms.find(&h);
        return it != g_geoms.end() && it->second && it->second->phase == 1;
    };
    l.release = [](game::Hud& h) {
        checkLevel();
        const auto it = g_geoms.find(&h);
        if (it == g_geoms.end()) return;
        if (it->second) {
            auto& source = *it->second->source;
            source.ReleaseClones(it->second->clones);
            for (const auto& [i, face] : it->second->faces) source.ReleaseClones(face.clones);
        }
        g_geoms.erase(it);
    };
    l.update = update;
    l.anchor = anchor;
    l.menuState = menuState;
    l.clear = [] {
        // (the HUDs reloaded on the same level (a minigame's grid / stage, back to the arcade's HUDs): their copies'
        // instance slots go back to the world for the next copies; they were left behind, hidden, for good)
        if (g_level && Current().Render() == g_level)
            for (auto& [h, g] : g_geoms)
                if (g) g->source->ReleaseClones(g->clones);
        g_geoms.clear();
        g_scoreWorld.reset();
        g_level = nullptr;
    };
    game::Hud_SetLayer(std::move(l));
}

void Hud3D_Count(size_t* geoms, size_t* clones) {
    *geoms = 0, *clones = 0;
    for (const auto& [h, g] : g_geoms)
        if (g) ++*geoms, *clones += g->clones.size();
}

void Hud3D_Draw(int width, int height) {
    checkLevel();
    bool any3D = false;
    // (debug: BENTLEY_HUD3D_FINDTEX=substring: once, the materials whose diffuse texture's name has it and the instances
    // drawing them)
    if (const char* ft = std::getenv("BENTLEY_HUD3D_FINDTEX"); ft && Current().Render()) {
        static bool done = false;
        if (!done) {
            done = true;
            const agl::Level& L = *Current().Render();
            for (size_t mi = 0; mi < L.materials.size(); ++mi) {
                const agl::MaterialState& m = L.materials[mi];
                if (!m.src) continue;
                std::string tex;
                if (auto t = L.draw.level.textures.find(m.src->diffuseHash); t != L.draw.level.textures.end()) tex = t->second.name;
                if (tex.find(ft) == std::string::npos && m.src->name.find(ft) == std::string::npos) continue;
                ape::Log("findtex: material %s (%s) visible %d", m.src->name.c_str(), tex.c_str(), int(m.visible));
                for (size_t pi = 0; pi < L.prims.size(); ++pi) {
                    if (L.prims[pi].material != int(mi)) continue;
                    for (size_t i = 0; i < L.instances.size(); ++i) {
                        const agl::InstanceState& in = L.instances[i];
                        if (in.model < 0) continue;
                        const auto& pr = L.models[size_t(in.model)].prims;
                        if (std::find(pr.begin(), pr.end(), int(pi)) == pr.end()) continue;
                        ape::Log("findtex:   instance %s flags %x visible %d pass %x at (%.2f %.2f %.2f)", in.name.c_str(), in.flags, int(in.visible), in.renderPass,
                                 in.world.at(0, 3), in.world.at(1, 3), in.world.at(2, 3));
                    }
                }
            }
            for (const auto& em : L.emitters) {
                (void)em;
            }
        }
    }
    // (debug: BENTLEY_HUD3D_DUMP=N: the shown geometries' parts at frame N)
    if (const char* d = std::getenv("BENTLEY_HUD3D_DUMP"); d && long(ape::Frame()) == std::atol(d))
        if (const agl::Level* L = Current().Render())
            for (const auto& [h, g] : g_geoms) {
                if (!g || g->phase == 0) continue;
                ape::Log("hud3d dump %s phase %d clip %s t %.3f slot %s pri %d 43Offset (%.3f %.3f %.3f) root (%.3f %.3f %.3f)", h->name.c_str(), g->phase,
                         g->player.clip ? g->player.clip->name.c_str() : "-", g->player.time, h->slot.c_str(), h->slotPriority, h->offset43[0], h->offset43[1],
                         h->offset43[2], g->root.at(0, 3), g->root.at(1, 3), g->root.at(2, 3));
                for (const Geom3D::Part& p : g->parts) {
                    const agl::InstanceState& in = L->instances[size_t(p.instance)];
                    const Vec3 o = col3(in.world, 3), z = col3(in.world, 2), x = col3(in.world, 0);
                    ape::Log("  %-34s bone %2d vis %d model %d at (%.3f %.3f %.3f) x (%.2f %.2f %.2f) z (%.2f %.2f %.2f) a %.2f", in.name.c_str(), p.bone, int(in.visible),
                             in.model, o[0], o[1], o[2], x[0], x[1], x[2], z[0], z[1], z[2], in.colour[3]);
                }
            }
    g_aspect = float(std::max(1, width)) / float(std::max(1, height));
    const agl::Level* L = Current().Render();
    if (!L) return;
    // the hudPass entities (a minigame's menus in front of its camera): the scene camera's view into the HUD camera's,
    // depth scaled so they keep their size on the screen under the HUD camera's field of view
    {
        const agl::View sv = Current().View(g_aspect);
        const HudCamera hc = camera();
        const float fs = 1.0f / std::tan(sv.fovY * 3.14159265f / 360.0f), fh = 1.0f / std::tan(hc.fovY * 3.14159265f / 360.0f);
        Mat4 sz;
        sz.at(2, 2) = fs > 0 ? fh / fs : 1.0f;
        Current().SetSceneToHud(hc.view.inverse() * sz * sv.view);
    }
    for (const auto& e : Current().Entities())
        if (e->hudPass) {
            any3D = true;
            break;
        }
    bool any = any3D;
    for (const auto& [h, g] : g_geoms) any = any || (g && g->phase != 0 && !g->owned);
    if (!any) return;
    // the HUD menus' backgrounds (C8e0f88's FUN_002941a8): a fan of four triangles from the corners' centre, the
    // texture tiled UI.MainMenu.UV Scaling times across the menu's first size (more when a page widens it)
    static ape::TuneRef uvScaling("UI.MainMenu.UV Scaling");
    for (const auto& [h, gp] : g_geoms) {
        if (!gp || gp->phase == 0 || !gp->visible || gp->owned || !gp->hasBackground) continue;
        Geom3D& g = *gp;
        Vec3 p[4];
        bool ok = true;
        for (int k = 0; k < 4 && ok; ++k) {
            const auto li = g.locators.find(g.corners[k].name);
            ok = li != g.locators.end() && li->second.found;
            if (ok) p[k] = col3(locatorWorld(g, li->second), 3);
        }
        if (!ok) continue;
        const Vec3 c{(p[0][0] + p[1][0] + p[2][0] + p[3][0]) / 4, (p[0][1] + p[1][1] + p[2][1] + p[3][1]) / 4, (p[0][2] + p[1][2] + p[2][2] + p[3][2]) / 4};
        const float w = std::max(1e-3f, ((p[1][0] - p[0][0]) + (p[3][0] - p[2][0])) * 0.5f), hgt = std::max(1e-3f, ((p[0][1] - p[2][1]) + (p[1][1] - p[3][1])) * 0.5f);
        if (g.bgRef[0] <= 0 && g.phase == 3) g.bgRef[0] = w, g.bgRef[1] = hgt;
        const float rw = g.bgRef[0] > 0 ? g.bgRef[0] : w, rh = g.bgRef[1] > 0 ? g.bgRef[1] : hgt;
        const float k = uvScaling->f > 0 ? uvScaling->f : 2.0f;
        const float alpha = std::clamp(h->alpha, 0.0f, 1.0f);
        auto vert = [&](const Vec3& q, const uint8_t col[4], agl::HudVertex* out) {
            out->x = q[0], out->y = q[1], out->z = q[2];
            out->u = 0.5f + k * (q[0] - c[0]) / rw;
            out->v = 0.5f - 0.75f * k * (q[1] - c[1]) / rh;
            out->r = col[0], out->g = col[1], out->b = col[2], out->a = uint8_t(float(col[3]) * alpha);
            if (std::getenv("BENTLEY_HUD3D_RED")) out->r = 255, out->g = 0, out->b = 0, out->a = 255;
        };
        // the fan: (centre, TL, TR), (centre, TR, BR), (centre, BR, BL), (centre, BL, TL)
        static const int order[5] = {0, 1, 3, 2, 0};
        agl::HudVertex v[12];
        for (int t = 0; t < 4; ++t) {
            vert(c, g.bgColour, &v[t * 3]);
            vert(p[order[t]], g.corners[order[t]].colour, &v[t * 3 + 1]);
            vert(p[order[t + 1]], g.corners[order[t + 1]].colour, &v[t * 3 + 2]);
        }
        agl::HudTriangles(*L, g.bgTexture, v, 12);
    }
    agl::DrawHud(*L, Hud3D_Camera(g_aspect));
    if (const auto* board = geomOf("LeaderMenu"); board && board->phase && board->source == g_scoreWorld.get())
        agl::DrawHudOverlay(*board->source->Render());
}

}  // namespace world
