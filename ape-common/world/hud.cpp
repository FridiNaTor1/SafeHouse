// A level's HUD entities (shared). See hud.h.
#include "hud.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>

#include "../diagnostics.h"

namespace ape {

namespace {
// (function-local: hosts may install themselves from static initialisers)
HudHost& host() {
    static HudHost h;
    return h;
}
XmbNode Director_Def(const std::string& name) { return host().directorDef ? host().directorDef(name) : XmbNode(); }
}  // namespace

void Hud_SetHost(HudHost h) { host() = std::move(h); }

// ---------------------------------------------------------------- HUD
namespace {
std::map<std::string, std::unique_ptr<Hud>> g_huds;
HudLayer g_layer;

std::string attr(const XmbNode& n, const char* a) {
    const char* s = n.GetString(a);
    return s ? s : "";
}

HudText readText(const XmbNode& t) {
    HudText h;
    h.parentFrame = attr(t, "parentFrame2D"), h.textFrame = attr(t, "textFrame2D"), h.text2D = attr(t, "text2D");
    h.text3D = attr(t, "text3D"), h.introScript = attr(t, "IntroScript"), h.outroScript = attr(t, "OutroScript");
    // (FUN_0027fa6c: the frames fade with GUI_Common's Hud_Default_FadeIn / FadeOut unless the text names its own)
    if (h.introScript.empty()) h.introScript = "Hud_Default_FadeIn";
    if (h.outroScript.empty()) h.outroScript = "Hud_Default_FadeOut";
    h.frame = gui::Gui_Find(h.parentFrame + "." + h.textFrame);
    return h;
}

void releaseClonedFrames(const Hud& h) {
    for (const HudText& text : h.texts) {
        if (!text.frame || !text.frame->parent) continue;
        auto& siblings = text.frame->parent->children;
        siblings.erase(std::remove_if(siblings.begin(), siblings.end(), [&](const auto& frame) { return frame.get() == text.frame; }), siblings.end());
    }
}

// a LifetimeScript's fade for a state ("intro" / "outro"): the Called director's FadeObject (FROM, To, duration)
bool lifetimeFade(const std::string& lifetime, const char* stateName, float* from, float* to, float* duration);
void lifetimeSounds(const std::string& lifetime, const char* stateName);
bool lifetimeEvent(const std::string& lifetime, const std::string& stateName, const char* event);
void pendingSoundsUpdate(float dt);
void pendingSoundsClear();
} // namespace

void Hud_SetLayer(HudLayer layer) { g_layer = std::move(layer); }
const std::map<std::string, std::unique_ptr<Hud>>& Hud_All() { return g_huds; }

std::string Hud_ClipPrefix(const XmbNode& e) {
    static const uint32_t kMeter = 0xd22f2156u, kPowMeter = 0x81de879du, kFail = 0x50ef70f0u;
    const std::string name = attr(e, "Name"), own = attr(e, "prefix");
    const char* g = e.GetString(0x2911aa63u);
    const std::string geom = g ? g : "";
    // (a meter's clips are its prefix (else its Name) + "HealthMeter": SystemCracker_ShipMurrayHealthMeter_Intro, the UI
    // levels' _UI_HealthMeter_Tank in Scripts/Levels/UI/Levels.xmb, cooked into the stage packs; Sly 4's prefix="Carmelita"
    // -> CarmelitaHealthMeter_Intro, MadMurray, SlySamurai)
    if (e.NameHash() == kMeter) return (own.empty() ? name : own) + "HealthMeter";
    // The Hackpack's POW constructor (FUN_00286800) requests the literal POWMeter_Intro / Idle / Outro clips.
    if (e.NameHash() == kPowMeter) return "POWMeter";
    // Sly 4's fail menu uses the geometry's name to select FailMenu_IntroA and FailMenu_Idle.
    if (e.NameHash() == kFail && geom.rfind("STATIC_", 0) == 0) return geom.substr(7);
    return own.empty() ? name : own;
}

void Hud_Load(const std::vector<const XmblDocument*>& entityDocs, const std::string& only) {
    static const uint32_t kHud = HashName("hud"), kSimple = HashName("HUDSimple"), kMenu = HashName("HUDMenu"),
                          kTip = HashName("HUDTip"), kText = HashName("3DTextObject"), kState = HashName("state");
    for (const XmblDocument* doc : entityDocs) {
        const XmbNode ents = doc->FindRoot("ENTITIES");
        for (XmbNode hud = ents ? ents.FirstChild(kHud) : XmbNode(); hud; hud = hud.NextSibling(kHud))
            for (XmbNode e = hud.FirstChild(); e; e = e.NextSibling()) {
                // (h_d22f2156: a minigame's health meter, C8e0e48: the ship's / tank's dish, MeterHealth / MeterPower bars)
                static const uint32_t kMeter = 0xd22f2156u;
                // (HUDCountdown: Spark Runner's CountDown, its MessageObjects shown by the minigame's code; h_e131e1a4: a wipe,
                // C8e0f08: DeathWipe / LevelWipe / RestartWipe, Wipes/Death, Wipes/Hacking ...)
                static const uint32_t kCountdown = HashName("HUDCountdown"), kWipe = 0xe131e1a4u;
                // (h_81de879d: Alter Ego's POW meter, STATIC_POWMeter: its digits and bit stars shown by the game code)
                static const uint32_t kPowMeter = 0x81de879du;
                // (h_91e9e41a: a freeze screen's HUD, C8e0d48's FUN_00289da0: HackComplete / JobComplete, the STATIC_JobComplete
                // backdrop and its <Name>_Intro, the message in its Pre / Post texts; GameApp state 8, game/freezescreen)
                static const uint32_t kFreeze = 0x91e9e41au;
                // (Sly 4's hideout menus: h_3d883554 ThiefNetMenu, h_043a35dd ReplayMenu, h_fc34bc83 TravelMenu: a slot list
                // the game code fills, its texts bound like any HUD's; the Hackpack has none)
                static const uint32_t kThiefNet = 0x3d883554u, kReplay = 0x043a35ddu, kTravel = 0xfc34bc83u;
                // (Sly 4's job-fail screen, h_50ef70f0 JobFailScreen: FUN_003602d4 reads the title / message / accept
                // texts as GUI paths, titleText2D / msgText2D / acceptMsgText2D, at the geometry's text locators
                // h_d6a44c96 / h_85be0aff / h_a23d0af7; the Hackpack has none)
                static const uint32_t kFail = 0x50ef70f0u;
                // (Sly 4's map / status screen, HUDMap MapMenu: its texts bound like any HUD's, the map and the pages
                // driven by the game code, game/mapmenu.cpp; loading it shows nothing until the game shows it)
                static const uint32_t kMap = HashName("HUDMap");
                // (Sly 4's radar, HUDRadar Radar: its blips placed by the game code, game/radar.cpp)
                static const uint32_t kRadar = HashName("HUDRadar");
                if (e.NameHash() != kSimple && e.NameHash() != kMap && e.NameHash() != kRadar && e.NameHash() != kFreeze && e.NameHash() != kMenu && e.NameHash() != kTip && e.NameHash() != kMeter && e.NameHash() != kCountdown &&
                    e.NameHash() != kWipe && e.NameHash() != kPowMeter && e.NameHash() != kThiefNet && e.NameHash() != kReplay &&
                    e.NameHash() != kTravel && e.NameHash() != kFail)
                    continue;
                auto h = std::make_unique<Hud>();
                h->name = attr(e, "Name");
                if (h->name.empty() || (!only.empty() && h->name != only) || g_huds.count(h->name)) continue;
                h->node = e;
                h->geom = e.GetString(0x2911aa63u) ? e.GetString(0x2911aa63u) : "";   // (the geometry: h_2911aa63)
                h->slot = attr(e, "SLOT");
                h->lifetime = attr(e, "LifetimeScript");
                h->prefix = Hud_ClipPrefix(e);
                if (e.NameHash() == kFail) {
                    // (its clips are its geometry's, Hud_ClipPrefix; the message first, so Hud_Show's msg is the failure's
                    // text)
                    for (auto [path, locator] : {std::pair{"msgText2D", 0x85be0affu}, {"titleText2D", 0xd6a44c96u}, {"acceptMsgText2D", 0xa23d0af7u}}) {
                        const std::string full = attr(e, path);
                        const size_t dot = full.rfind('.');
                        if (dot == std::string::npos) continue;
                        HudText t;
                        t.parentFrame = full.substr(0, dot), t.textFrame = full.substr(dot + 1);
                        t.text3D = e.GetString(locator) ? e.GetString(locator) : "";
                        t.introScript = "Hud_Default_FadeIn", t.outroScript = "Hud_Default_FadeOut";
                        t.frame = gui::Gui_Find(full);
                        h->texts.push_back(std::move(t));
                    }
                }
                const float zero[3]{0, 0, 0};
                e.GetVec3(HashName("43Offset"), h->offset43, zero);
                e.GetVec3(HashName("SlotSize"), h->slotSize, zero);
                int32_t pri = 0;
                e.GetInt(HashName("SlotPriority"), &pri, 0);
                h->slotPriority = std::clamp(int(pri), 0, 4);   // ("exceeded max slot priority of %u.  forcing to max.")
                e.GetFloat(HashName("DisplayTime"), &h->displayTime, -1);
                for (XmbNode c = e.FirstChild(); c; c = c.NextSibling()) {
                    if (c.NameHash() == kText) h->texts.push_back(readText(c));
                    if (c.NameHash() == kState) {
                        auto& v = h->states[attr(c, "Name")];
                        for (XmbNode t = c.FirstChild(kText); t; t = t.NextSibling(kText)) v.push_back(readText(t));
                    }
                }
                if (!h->states.empty()) h->menuState = h->states.begin()->first;
                g_huds[h->name] = std::move(h);
            }
    }
}

void Hud_Clear() {
    pendingSoundsClear();
    // (each HUD's node and texts point into its level's XMBs: a level reload must not keep them)
    if (g_layer.clear) g_layer.clear();
    for (const auto& [name, h] : g_huds)
        if (h->cloned) releaseClonedFrames(*h);
    g_huds.clear();
}

Hud* Hud_Find(const std::string& name) {
    const auto it = g_huds.find(name);
    return it == g_huds.end() ? nullptr : it->second.get();
}

namespace {
void showFrames(Hud& h, bool on, const char* script = nullptr) {
    for (HudText& t : h.Active()) {
        if (!t.frame) continue;
        t.frame->visible = on;
        // its frames up to the scene's "3DElements" (hidden in the scene until a HUD uses them)
        if (on)
            for (gui::Widget* p = t.frame->parent; p && !p->is3D; p = p->parent) p->visible = true;
        if (on) t.frame->RunScript(script ? script : t.introScript);
    }
}
} // namespace

void Hud_Show(const std::string& name, const std::string& msg, float displayTime, const char* frameScript) {
    Hud* h = Hud_Find(name);
    if (!h) return Log("hud: %s not in the level", name.c_str());
    TraceCall("Hud_Show", "%s", name.c_str());
    if (!msg.empty())
        for (HudText& t : h->Active())
            if (t.frame && !t.text2D.empty())
                if (gui::Widget* label = t.frame->Find(t.text2D)) {
                    label->SetString(msg);
                    break;
                }
    const bool again = h->shown;
    h->shown = true;
    h->shownTime = 0;
    if (displayTime >= 0) h->displayTime = displayTime;
    if (again) return;   // (already up: the new message only)
    static uint64_t showCount = 0;
    h->showSeq = ++showCount;
    h->has3D = g_layer.show && g_layer.show(*h);
    h->lifeState = "intro";
    lifetimeSounds(h->lifetime, "intro");
    // the lifetime script's intro fade (FadeObject on the HUD), else none: the geometry's intro animation brings it in
    float from = 0, to = 1, duration = 0.25f;
    if (!lifetimeFade(h->lifetime, "intro", &from, &to, &duration)) from = 1, to = 1, duration = 0;
    h->fadeFrom = from, h->fadeTo = std::min(1.0f, to), h->fadeDuration = duration, h->fadeTime = 0, h->alpha = from;
    showFrames(*h, true, frameScript);
}

bool Hud_ShowClone(const std::string& prefab, const std::string& name, const std::string& msg) {
    const Hud* source = Hud_Find(prefab);
    if (!source || (source->texts.empty() && source->geom.empty()) || !source->states.empty() || Hud_Find(name)) return false;
    auto h = std::make_unique<Hud>(*source);
    h->name = name;
    h->shown = false;
    h->cloned = true;
    for (HudText& text : h->texts)
        if (text.frame) text.frame = gui::Gui_CloneChild(*text.frame, text.frame->parent, name + "_" + text.textFrame);
    Hud* instance = h.get();
    g_huds.emplace(name, std::move(h));
    Hud_Show(name, msg);
    if (instance->has3D) return true;
    Hud_RemoveClone(name);
    return false;
}

void Hud_RemoveClone(const std::string& name) {
    const auto it = g_huds.find(name);
    if (it == g_huds.end() || !it->second->cloned) return;
    Hud& h = *it->second;
    if (g_layer.release) g_layer.release(h);
    releaseClonedFrames(h);
    g_huds.erase(it);
}

void Director_ScriptSounds(const std::string& script, const char* state) { lifetimeSounds(script, state); }
void Hud_LifetimeSounds(const std::string& name, const char* state) {
    if (Hud* h = Hud_Find(name)) lifetimeSounds(h->lifetime, state);
}
void Hud_Retrigger(const std::string& name) {
    Hud* h = Hud_Find(name);
    if (!h || !h->shown) return;
    TraceCall("Hud_Retrigger", "%s", name.c_str());
    h->lifeState = "onUpdate";
    lifetimeSounds(h->lifetime, "onUpdate");
}
void Hud_LifetimeEvent(const std::string& name, const char* event) {
    Hud* h = Hud_Find(name);
    if (!h || h->lifeState.empty()) return;
    TraceCall("Hud_LifetimeEvent", "%s %s", name.c_str(), event);
    if (!lifetimeEvent(h->lifetime, h->lifeState, event) && (h->lifeState == "intro" || h->lifeState == "onUpdate"))
        lifetimeEvent(h->lifetime, "idle", event);
}

void Hud_Hide(const std::string& name, const char* frameScript) {
    Hud* h = Hud_Find(name);
    if (!h || !h->shown) return;
    TraceCall("Hud_Hide", "%s", name.c_str());
    float from = 1, to = 0, duration = 0.25f;
    const bool fade = lifetimeFade(h->lifetime, "outro", &from, &to, &duration);
    lifetimeSounds(h->lifetime, "outro");
    h->lifeState = "outro";
    h->shown = false;
    if (fade) h->fadeFrom = std::min(h->alpha, 1.0f), h->fadeTo = 0, h->fadeDuration = duration, h->fadeTime = 0;
    else h->fadeFrom = h->fadeTo = h->alpha, h->fadeDuration = 0, h->fadeTime = 0;   // (the outro animation takes it away)
    if (h->has3D && g_layer.hide) g_layer.hide(*h);
    for (HudText& t : h->Active())
        if (t.frame) t.frame->RunScript(frameScript ? frameScript : t.outroScript);
}

void Hud_Pause(const std::string& name, bool paused) {
    if (Hud* h = Hud_Find(name)) h->paused = paused;
}

void Hud_SetMenuState(const std::string& name, const std::string& state, const char* frameScript) {
    Hud* h = Hud_Find(name);
    if (!h || !h->states.count(state)) return;
    if (h->shown) {
        for (HudText& t : h->Active())
            if (t.frame) t.frame->visible = false;
    }
    h->menuState = state;
    if (h->shown && g_layer.menuState) g_layer.menuState(*h, state);
    if (h->shown) showFrames(*h, true, frameScript);
}

namespace {
// the focusable rows under a frame: the span of their y (first to last) in the frame's own units
bool rowSpan(const gui::Widget* w, float y0, float* lo, float* hi) {
    bool any = false;
    for (const auto& c : w->children) {
        if (!c->visible && !c->takeFocus) continue;
        const float y = y0 + c->position[1];
        if (c->takeFocus && c->visible) *lo = std::min(*lo, y), *hi = std::max(*hi, y), any = true;
        any |= rowSpan(c.get(), y, lo, hi);
    }
    return any;
}
// a state's list span on the board: the largest of its text frames' row spans, each times its frame's scale
float stateSpan(Hud& h, const std::string& state) {
    float best = 0;
    for (const HudText& t : h.states[state]) {
        const gui::Widget* f = t.frame ? t.frame : gui::Gui_Find(t.parentFrame + "." + t.textFrame);
        if (!f) continue;
        float lo = 1e30f, hi = -1e30f;
        if (rowSpan(f, 0, &lo, &hi)) best = std::max(best, (hi - lo) * std::fabs(f->scale[1]));
    }
    return best;
}
std::array<int, 2> definedSize(const Hud& h, const std::string& state) {
    std::array<int, 2> out{0, 0};
    for (XmbNode s = h.node ? h.node.FirstChild("state") : XmbNode(); s; s = s.NextSibling("state")) {
        const char* n = s.GetString("Name");
        if (!n || state != n) continue;
        static const char* kAxis[2] = {"SizeX", "SizeY"};
        for (int k = 0; k < 2; ++k)
            if (const char* v = s.GetString(kAxis[k])) out[k] = !std::strcmp(v, "A") ? 1 : !std::strcmp(v, "B") ? 2 : 0;
    }
    return out;
}
std::map<std::string, std::vector<std::pair<float, std::array<int, 2>>>> g_authoredSpans;   // by HUD name
}  // namespace

std::array<int, 2> Hud_FitMenuState(const std::string& name, const std::string& state) {
    Hud* h = Hud_Find(name);
    if (!h || !h->states.count(state)) return {0, 0};
    auto& spans = g_authoredSpans[name];
    if (spans.empty())
        for (auto& [s, texts] : h->states)
            if (s != state) spans.push_back({stateSpan(*h, s), definedSize(*h, s)});
    const float need = stateSpan(*h, state);
    // the smallest authored list on this board that holds the page (equal spans: the smaller size); none: as defined
    std::array<int, 2> size = definedSize(*h, state);
    float fit = 1e30f;
    for (const auto& [span, sz] : spans) {
        if (span + 1e-4f < need) continue;
        const bool smaller = span < fit - 1e-4f, tie = std::fabs(span - fit) < 1e-4f;
        if (smaller || (tie && sz[0] + sz[1] < size[0] + size[1])) fit = span, size = sz;
    }
    h->sizeFor[state] = size;
    Log("hud %s: state %s list %.3f -> size %d %d", name.c_str(), state.c_str(), need, size[0], size[1]);
    if (h->shown && h->menuState == state && g_layer.menuState) g_layer.menuState(*h, state);
    return size;
}

void Hud_Update(float dt) {
    pendingSoundsUpdate(dt);
    for (auto& [n, h] : g_huds) {
        if (h->paused) continue;
        if (h->fadeDuration > 0 && h->fadeTime < h->fadeDuration) {
            h->fadeTime = std::min(h->fadeDuration, h->fadeTime + dt);
            h->alpha = h->fadeFrom + (h->fadeTo - h->fadeFrom) * (h->fadeTime / h->fadeDuration);
        } else {
            // shown: the fade's end; hidden: gone, unless the geometry's outro still plays (at the fade's end until then)
            h->alpha = h->shown ? h->fadeTo : h->busy3D ? h->fadeTo : 0.0f;
        }
        if (h->shown) {
            // RippleWipe's DisplayTime is the hold after the intro (C8e0d88::vf08 -> vf24).
            if (n == "RippleWipe" && g_layer.introPlaying && g_layer.introPlaying(*h)) continue;
            h->shownTime += dt;
            if (h->displayTime > 0 && h->shownTime >= h->displayTime) Hud_Hide(n);
        } else if (h->alpha <= 0 && !h->busy3D) {
            for (HudText& t : h->Active())
                if (t.frame) t.frame->visible = false;
        }
    }
    // (two HUDs can share text frames: the stage's ChallengeMenu and ChallengePause; the hidden one's must not hide
    // the shown one's)
    for (auto& [n, h] : g_huds)
        if (h->shown)
            for (HudText& t : h->Active())
                if (t.frame) t.frame->visible = true;
    if (g_layer.update) g_layer.update(dt);
}

bool Hud_Anchor(const gui::Widget& frame, gui::Affine* toScreen, float* alpha) {
    // BENTLEY_GUI_DEBUG=1: every 3D frame asked for an anchor, and each HUD's first anchored frame (once)
    if (std::getenv("BENTLEY_GUI_DEBUG")) {
        static std::set<std::string> seen;
        std::string path = frame.name;
        for (const gui::Widget* p = frame.parent; p; p = p->parent) path = p->name + "." + path;
        if (seen.insert(path).second) Log("anchor? %s", path.c_str());
    }
    for (auto& [n, h] : g_huds) {
        if (!h->shown && h->alpha <= 0 && !h->busy3D) continue;
        for (HudText& t : h->Active()) {
            if (t.frame != &frame) continue;
            // the text locator's projection by the HUD camera (world/hud3d.cpp)
            if (!g_layer.anchor || !g_layer.anchor(*h, t, toScreen)) return false;
            *alpha = h->alpha;
            if (std::getenv("BENTLEY_GUI_DEBUG")) {
                static std::set<std::string> seen;
                if (seen.insert(n).second) Log("anchor %s: %s alpha %.2f", n.c_str(), t.text3D.c_str(), h->alpha);
            }
            return true;
        }
    }
    return false;
}

namespace {
// a HUD's LifetimeScript state's sounds (RightButton_Lifetime_Sound "intro": PlaySound .HintText, the button prompts'
// sound as they come up; the original runs the lifetime as a director, its other actions are the fades above)
// the state's TimeEvents' PlaySound actions: at once for time 0, later ones from Hud_Update (a new state of the same
// lifetime drops those still waiting); its <Event> blocks only on that event (lifetimeEvent)
struct PendingSound {
    std::string lifetime, sound;
    float time = 0;
};
std::vector<PendingSound> g_pendingSounds;
// The results lifetime stores ~BonusCounter in SFX_Counter and stops that slot on
// BonusAchieved, BonusFailed, or outro. The XMB attribute is stored by hash.
constexpr uint32_t kSoundEvent = 0x3404783cu;
using LifetimeSoundSlot = std::pair<std::string, uint32_t>;
std::map<LifetimeSoundSlot, uint32_t> g_lifeSlots;
void stopLifetimeSlot(const LifetimeSoundSlot& key) {
    if (auto it = g_lifeSlots.find(key); it != g_lifeSlots.end()) {
        (host().stopSound ? host().stopSound(it->second, true) : void());
        g_lifeSlots.erase(it);
    }
}
void lifetimePlay(const std::string& lifetime, const XmbNode& a) {
    uint32_t slot = 0;
    a.GetU32(kSoundEvent, &slot, 0);
    if (slot) stopLifetimeSlot({lifetime, slot});
    const uint32_t h = (host().playSound ? host().playSound(attr(a, "SoundName").c_str()) : 0u);
    if (slot && h) g_lifeSlots.emplace(LifetimeSoundSlot{lifetime, slot}, h);
}
void lifetimeStop(const std::string& lifetime, const XmbNode& a) {
    uint32_t slot = 0;
    a.GetU32(kSoundEvent, &slot, 0);
    if (slot) stopLifetimeSlot({lifetime, slot});
}
void lifetimeSounds(const std::string& lifetime, const char* stateName) {
    if (lifetime.empty()) return;
    g_pendingSounds.erase(std::remove_if(g_pendingSounds.begin(), g_pendingSounds.end(), [&](const PendingSound& p) { return p.lifetime == lifetime; }),
                          g_pendingSounds.end());
    const XmbNode d = Director_Def(lifetime);
    static const uint32_t kState = HashName("state"), kPlay = HashName("PlaySound"), kTime = HashName("TimeEvent"),
                          kStop = HashName("StopSound");
    for (XmbNode s = d ? d.FirstChild(kState) : XmbNode(); s; s = s.NextSibling(kState)) {
        if (HashName(attr(s, "Name")) != HashName(stateName)) continue;   // (state names by Xmb_HashName: "Intro" is "intro")
        for (XmbNode te = s.FirstChild(kTime); te; te = te.NextSibling(kTime)) {
            float t = 0;
            te.GetFloat(HashName("time"), &t, 0);
            for (XmbNode a = te.FirstChild(); a; a = a.NextSibling()) {
                if (a.NameHash() == kStop && t <= 0) lifetimeStop(lifetime, a);
                if (a.NameHash() != kPlay) continue;
                if (t <= 0) lifetimePlay(lifetime, a);
                else g_pendingSounds.push_back({lifetime, attr(a, "SoundName"), t});
            }
        }
    }
}
bool lifetimeEvent(const std::string& lifetime, const std::string& stateName, const char* event) {
    if (lifetime.empty()) return false;
    const XmbNode d = Director_Def(lifetime);
    static const uint32_t kState = HashName("state"), kPlay = HashName("PlaySound"), kEvent = HashName("Event");
    bool found = false;
    for (XmbNode s = d ? d.FirstChild(kState) : XmbNode(); s; s = s.NextSibling(kState)) {
        if (HashName(attr(s, "Name")) != HashName(stateName)) continue;   // (state names by Xmb_HashName: "Intro" is "intro")
        for (XmbNode e = s.FirstChild(kEvent); e; e = e.NextSibling(kEvent)) {
            if (attr(e, "Name") != event) continue;
            found = true;
            for (XmbNode a = e.FirstChild(kPlay); a; a = a.NextSibling(kPlay)) (host().playSound ? host().playSound(attr(a, "SoundName").c_str()) : 0u);
        }
    }
    return found;
}
void pendingSoundsClear() {
    g_pendingSounds.clear();
    for (auto& [k, h] : g_lifeSlots) (host().stopSound ? host().stopSound(h, true) : void());
    g_lifeSlots.clear();
}
void pendingSoundsUpdate(float dt) {
    for (size_t i = 0; i < g_pendingSounds.size();) {
        if ((g_pendingSounds[i].time -= dt) <= 0) {
            const std::string n = g_pendingSounds[i].sound;
            g_pendingSounds.erase(g_pendingSounds.begin() + long(i));
            (host().playSound ? host().playSound(n.c_str()) : 0u);
        } else {
            ++i;
        }
    }
}

bool lifetimeFade(const std::string& lifetime, const char* stateName, float* from, float* to, float* duration) {
    if (lifetime.empty()) return false;
    const XmbNode d = Director_Def(lifetime);
    static const uint32_t kState = HashName("state"), kCall = HashName("Call"), kFade = HashName("FadeObject");
    for (XmbNode s = d ? d.FirstChild(kState) : XmbNode(); s; s = s.NextSibling(kState)) {
        if (HashName(attr(s, "Name")) != HashName(stateName)) continue;   // (state names by Xmb_HashName: "Intro" is "intro")
        for (XmbNode te = s.FirstChild(); te; te = te.NextSibling())
            for (XmbNode a = te.FirstChild(kCall); a; a = a.NextSibling(kCall)) {
                const XmbNode called = Director_Def(attr(a, "script"));
                for (XmbNode cs = called ? called.FirstChild(kState) : XmbNode(); cs; cs = cs.NextSibling(kState))
                    for (XmbNode ev = cs.FirstChild(); ev; ev = ev.NextSibling())
                        if (XmbNode f = ev.FirstChild(kFade)) {
                            f.GetFloat(HashName("FROM"), from, 0);
                            f.GetFloat(HashName("To"), to, 1);
                            f.GetFloat(HashName("duration"), duration, 0.25f);
                            return true;
                        }
            }
    }
    return false;
}
} // namespace

bool Hud_SetText(const std::string& name, int index, const std::string& msg) {
    Hud* h = Hud_Find(name);
    if (!h) return false;
    std::vector<HudText>& t = h->Active();
    if (index < 0 || size_t(index) >= t.size() || !t[size_t(index)].frame || t[size_t(index)].text2D.empty()) return false;
    gui::Widget* label = t[size_t(index)].frame->Find(t[size_t(index)].text2D);
    if (!label) return false;
    label->SetString(msg);
    return true;
}

namespace {
// a message attribute as text: the cooker stores a number-only value as an Int / Float (PhotoOp's
// SetPhotoCounterDisplayTo*: h_742543cf msg="0" .. "5"), which the action's string parameter still takes as its digits
std::string msgAttr(const XmbNode& n, const char* key) {
    if (const char* s = n.GetString(key)) return s;
    XmbType type;
    const uint8_t* value = nullptr;
    if (!n.Find(HashName(key), &type, &value)) return {};
    char t[32] = "";
    if (type == XmbType::Int) {
        int32_t v = 0;
        n.GetInt(HashName(key), &v, 0);
        std::snprintf(t, sizeof t, "%d", int(v));
    } else if (type == XmbType::Float) {
        float v = 0;
        n.GetFloat(HashName(key), &v, 0);
        std::snprintf(t, sizeof t, "%g", double(v));
    }
    return t;
}
} // namespace

bool Hud_RunAction(const XmbNode& a) {
    static const uint32_t kShow = HashName("Since_Where"), kHide = 0xf05e4b22u, kSetText = 0x742543cfu;
    const uint32_t k = a.NameHash();
    if (k == kShow) {
        float dt = -1;
        a.GetFloat(HashName("DisplayTime"), &dt, -1);
        Hud_Show(attr(a, "HUDObj"), msgAttr(a, "msg"), dt);
    } else if (k == kHide) {
        Hud_Hide(attr(a, "HUDObj"));
    } else if (k == kSetText) {
        // h_742543cf msg Index HUDObj: one text of a shown HUD (the credits' CreditsHeader: Index 1, its body, emptied;
        // the prize menu's X prompt every frame)
        int32_t index = 0;
        a.GetInt(HashName("Index"), &index, 0);
        Hud_SetText(attr(a, "HUDObj"), index, msgAttr(a, "msg"));
    } else {
        return false;
    }
    return true;
}

} // namespace ape
