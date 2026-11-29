// A level's XMB resources, its HUD entities and its Directors (the front end's subset). See director.h.
#include <cctype>
#include "director.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <set>

#include "../ape/core.h"
#include "../ape/rng.h"
#include "../ape/ape.h"
#include "../middleware/sound.h"
#include "hackpack/hp_install.h"

namespace game {

// ---------------------------------------------------------------- level resources
std::vector<LevelXmb> Level_LoadXmbs(const ape::ApeLevel& level) {
    std::vector<LevelXmb> out;
    for (const auto& pack : level.packs) {
        if (!pack) continue;
        const size_t n = pack->NodeCount();
        for (size_t i = 0; i + 1 < n; ++i) {
            const ape::CookedNode& h = pack->Node(i);
            const ape::CookedNode& d = pack->Node(i + 1);
            // XXXH (the asset path) followed by XXXD (the XMB): DIRF, ENTF, LVLF, GMTF
            if (h.tag[3] != 'H' || d.tag[3] != 'D' || std::memcmp(h.tag, d.tag, 3) != 0) continue;
            if (pack->LeafCodec(i + 1) != ape::BlobCodec::Xmb) continue;
            const ape::Bytes hb = pack->LeafData(i);
            std::string path;
            for (size_t k = 0; k < hb.size(); ++k) {
                if (hb[k] >= 0x20 && hb[k] < 0x7f) path += char(hb[k]);
                else if (!path.empty() && path.size() > 4) break;
                else path.clear();
            }
            LevelXmb x;
            x.path = path;
            std::memcpy(x.kind, h.tag, 3), x.kind[3] = 'F';
            x.doc = std::make_unique<ape::XmbDoc>(path);
            if (x.doc->LoadFromBytes(pack->LeafData(i + 1))) out.push_back(std::move(x));
        }
    }
    return out;
}

std::vector<LevelResource> Level_Resources(const ape::ApeLevel& level, const char* group) {
    std::vector<LevelResource> out;
    for (const auto& pack : level.packs) {
        if (!pack) continue;
        const size_t n = pack->NodeCount();
        for (size_t i = 0; i + 1 < n; ++i) {
            const ape::CookedNode& h = pack->Node(i);
            const ape::CookedNode& d = pack->Node(i + 1);
            if (std::memcmp(h.tag, group, 3) != 0 || h.tag[3] != 'H' || std::memcmp(d.tag, group, 3) != 0 || d.tag[3] != 'D') continue;
            const ape::Bytes hb = pack->LeafData(i);
            LevelResource r;
            for (size_t k = 0; k < hb.size(); ++k) {
                if (hb[k] >= 0x20 && hb[k] < 0x7f) r.path += char(hb[k]);
                else if (r.path.size() > 4) break;
                else r.path.clear();
            }
            if (d.blob != 0xFFFFFFFF) {
                r.data = pack->LeafData(i + 1);
            } else {
                // a container (SBKD > SBXF > SBXH + SBXD): its first child's chunk, rebuilt (tag, size, payload)
                size_t k = i + 2;
                std::function<void()> node = [&] {
                    const size_t me = k++;
                    const ape::CookedNode& c = pack->Node(me);
                    r.data.insert(r.data.end(), c.tag, c.tag + 4);
                    for (int b = 0; b < 4; ++b) r.data.push_back(uint8_t(c.size >> (8 * b)));
                    if (c.blob != 0xFFFFFFFF) {
                        const ape::Bytes leaf = hp::decode(hp::Codec(uint16_t(pack->LeafCodec(me))), pack->LeafData(me));
                        r.data.insert(r.data.end(), leaf.begin(), leaf.end());
                    } else {
                        for (uint32_t ch = 0; ch < c.children; ++ch) node();
                    }
                };
                if (d.children > 0 && k < n) node();
            }
            out.push_back(std::move(r));
        }
    }
    return out;
}

int Level_LoadSoundBanks(const ape::ApeLevel& level) {
    int count = 0;
    for (LevelResource& r : Level_Resources(level, "SBK")) count += snd::SoundMgr_LoadBankData(r.path, std::move(r.data)) ? 1 : 0;
    return count;
}

// ---------------------------------------------------------------- HUD
namespace {
std::map<std::string, std::unique_ptr<Hud>> g_huds;
HudLayer g_layer;

std::string attr(const ape::XmbNode& n, const char* a) {
    const char* s = n.GetString(a);
    return s ? s : "";
}

HudText readText(const ape::XmbNode& t) {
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

void Hud_Load(const std::vector<LevelXmb>& xmbs, const std::string& only) {
    static const uint32_t kHud = ape::HashName("hud"), kSimple = ape::HashName("HUDSimple"), kMenu = ape::HashName("HUDMenu"),
                          kTip = ape::HashName("HUDTip"), kText = ape::HashName("3DTextObject"), kState = ape::HashName("state");
    for (const LevelXmb& x : xmbs) {
        if (std::memcmp(x.kind, "ENTF", 4) != 0) continue;
        const ape::XmbNode ents = x.doc->FindRoot("ENTITIES");
        for (ape::XmbNode hud = ents ? ents.FirstChild(kHud) : ape::XmbNode(); hud; hud = hud.NextSibling(kHud))
            for (ape::XmbNode e = hud.FirstChild(); e; e = e.NextSibling()) {
                // (h_d22f2156: a minigame's health meter, C8e0e48: the ship's / tank's dish, MeterHealth / MeterPower bars)
                static const uint32_t kMeter = 0xd22f2156u;
                // (HUDCountdown: Spark Runner's CountDown, its MessageObjects shown by the minigame's code; h_e131e1a4: a wipe,
                // C8e0f08: DeathWipe / LevelWipe / RestartWipe, Wipes/Death, Wipes/Hacking ...)
                static const uint32_t kCountdown = ape::HashName("HUDCountdown"), kWipe = 0xe131e1a4u;
                // (h_81de879d: Alter Ego's POW meter, STATIC_POWMeter: its digits and bit stars shown by the game code)
                static const uint32_t kPowMeter = 0x81de879du;
                // (h_91e9e41a: a freeze screen's HUD, C8e0d48's FUN_00289da0: HackComplete / JobComplete, the STATIC_JobComplete
                // backdrop and its <Name>_Intro, the message in its Pre / Post texts; GameApp state 8, game/freezescreen)
                static const uint32_t kFreeze = 0x91e9e41au;
                if (e.NameHash() != kSimple && e.NameHash() != kFreeze && e.NameHash() != kMenu && e.NameHash() != kTip && e.NameHash() != kMeter && e.NameHash() != kCountdown &&
                    e.NameHash() != kWipe && e.NameHash() != kPowMeter)
                    continue;
                auto h = std::make_unique<Hud>();
                h->name = attr(e, "Name");
                if (h->name.empty() || (!only.empty() && h->name != only) || g_huds.count(h->name)) continue;
                h->node = e;
                h->geom = e.GetString(0x2911aa63u) ? e.GetString(0x2911aa63u) : "";   // (the geometry: h_2911aa63)
                h->slot = attr(e, "SLOT");
                h->lifetime = attr(e, "LifetimeScript");
                h->prefix = attr(e, "prefix");
                if (h->prefix.empty()) h->prefix = h->name;
                // (a meter's clips are its Name + "HealthMeter": SystemCracker_ShipMurrayHealthMeter_Intro, the UI levels'
                // _UI_HealthMeter_Tank in Scripts/Levels/UI/Levels.xmb, cooked into the stage packs)
                if (e.NameHash() == kMeter) h->prefix = h->name + "HealthMeter";
                // (the POW meter's are its geometry's: POWMeter_Intro / _Idle / _Outro for STATIC_POWMeter)
                if (e.NameHash() == kPowMeter && h->geom.rfind("STATIC_", 0) == 0) h->prefix = h->geom.substr(7);
                const float zero[3]{0, 0, 0};
                e.GetVec3(ape::HashName("43Offset"), h->offset43, zero);
                e.GetVec3(ape::HashName("SlotSize"), h->slotSize, zero);
                int32_t pri = 0;
                e.GetInt(ape::HashName("SlotPriority"), &pri, 0);
                h->slotPriority = std::clamp(int(pri), 0, 4);   // ("exceeded max slot priority of %u.  forcing to max.")
                e.GetFloat(ape::HashName("DisplayTime"), &h->displayTime, -1);
                for (ape::XmbNode c = e.FirstChild(); c; c = c.NextSibling()) {
                    if (c.NameHash() == kText) h->texts.push_back(readText(c));
                    if (c.NameHash() == kState) {
                        auto& v = h->states[attr(c, "Name")];
                        for (ape::XmbNode t = c.FirstChild(kText); t; t = t.NextSibling(kText)) v.push_back(readText(t));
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
    if (!h) return ape::Log("hud: %s not in the level", name.c_str());
    ape::TraceCall("Hud_Show", "%s", name.c_str());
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
    if (!source || source->texts.empty() || !source->states.empty() || Hud_Find(name)) return false;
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
    ape::TraceCall("Hud_Retrigger", "%s", name.c_str());
    h->lifeState = "onUpdate";
    lifetimeSounds(h->lifetime, "onUpdate");
}
void Hud_LifetimeEvent(const std::string& name, const char* event) {
    Hud* h = Hud_Find(name);
    if (!h || h->lifeState.empty()) return;
    ape::TraceCall("Hud_LifetimeEvent", "%s %s", name.c_str(), event);
    if (!lifetimeEvent(h->lifetime, h->lifeState, event) && (h->lifeState == "intro" || h->lifeState == "onUpdate"))
        lifetimeEvent(h->lifetime, "idle", event);
}

void Hud_Hide(const std::string& name, const char* frameScript) {
    Hud* h = Hud_Find(name);
    if (!h || !h->shown) return;
    ape::TraceCall("Hud_Hide", "%s", name.c_str());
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

void Hud_Update(float dt) {
    pendingSoundsUpdate(dt);
    for (auto& [n, h] : g_huds) {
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
        if (seen.insert(path).second) ape::Log("anchor? %s", path.c_str());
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
                if (seen.insert(n).second) ape::Log("anchor %s: %s alpha %.2f", n.c_str(), t.text3D.c_str(), h->alpha);
            }
            return true;
        }
    }
    return false;
}

// ---------------------------------------------------------------- directors
namespace {
std::map<std::string, std::unique_ptr<Director>> g_directors;   // the defs' main instances
std::map<uint32_t, Director*> g_directorsByHash;
std::vector<std::unique_ptr<Director>> g_started;               // instances started by name (FUN_00372828)
BroadcastFn g_broadcast;
MessageBoxFn g_messageBox;
NotifyFlagFn g_notify;
ActionFn g_action;
std::map<std::string, int> g_unhandled;

ape::XmbNode findDirectorDef(const std::string& name) {
    const Director* director = Director_Find(name);
    return director ? director->def : ape::XmbNode();
}
// the def's declared variables (<int val Name>, <Hash val Name>, <Uint Name>) and objects (<object Name>)
void initDirector(Director& d) {
    static const uint32_t kFloatVar = ape::HashName("FLOAT");
    static const uint32_t kInt = ape::HashName("int"), kHash = ape::HashName("Hash"), kUint = ape::HashName("Uint"),
                          kObject = ape::HashName("object");
    for (ape::XmbNode c = d.def.FirstChild(); c; c = c.NextSibling()) {
        const uint32_t k = c.NameHash();
        const char* n = c.GetString("Name");
        if (!n) continue;
        if (k == kInt || k == kUint) {
            int32_t v = 0;
            c.GetInt(ape::HashName("val"), &v, 0);
            d.vars.ints[ape::HashName(n)] = v;
        } else if (k == kHash) {
            uint32_t v = 0;
            c.GetU32(ape::HashName("val"), &v, 0);
            d.vars.ints[ape::HashName(n)] = int32_t(v);
        } else if (k == kFloatVar) {
            float v = 0;
            c.GetFloat(ape::HashName("val"), &v, 0);
            d.vars.floats[ape::HashName(n)] = v;
        } else if (k == kObject) {
            d.objects.emplace(ape::HashName(n), -1);
        }
    }
}
} // namespace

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
std::map<LifetimeSoundSlot, snd::Handle> g_lifeSlots;
void stopLifetimeSlot(const LifetimeSoundSlot& key) {
    if (auto it = g_lifeSlots.find(key); it != g_lifeSlots.end()) {
        snd::SoundMgr_Stop(it->second, true);
        g_lifeSlots.erase(it);
    }
}
void lifetimePlay(const std::string& lifetime, const ape::XmbNode& a) {
    uint32_t slot = 0;
    a.GetU32(kSoundEvent, &slot, 0);
    if (slot) stopLifetimeSlot({lifetime, slot});
    const snd::Handle h = snd::SoundMgr_Play(attr(a, "SoundName").c_str());
    if (slot && h) g_lifeSlots.emplace(LifetimeSoundSlot{lifetime, slot}, h);
}
void lifetimeStop(const std::string& lifetime, const ape::XmbNode& a) {
    uint32_t slot = 0;
    a.GetU32(kSoundEvent, &slot, 0);
    if (slot) stopLifetimeSlot({lifetime, slot});
}
void lifetimeSounds(const std::string& lifetime, const char* stateName) {
    if (lifetime.empty()) return;
    g_pendingSounds.erase(std::remove_if(g_pendingSounds.begin(), g_pendingSounds.end(), [&](const PendingSound& p) { return p.lifetime == lifetime; }),
                          g_pendingSounds.end());
    const ape::XmbNode d = findDirectorDef(lifetime);
    static const uint32_t kState = ape::HashName("state"), kPlay = ape::HashName("PlaySound"), kTime = ape::HashName("TimeEvent"),
                          kStop = ape::HashName("StopSound");
    for (ape::XmbNode s = d ? d.FirstChild(kState) : ape::XmbNode(); s; s = s.NextSibling(kState)) {
        if (attr(s, "Name") != stateName) continue;
        for (ape::XmbNode te = s.FirstChild(kTime); te; te = te.NextSibling(kTime)) {
            float t = 0;
            te.GetFloat(ape::HashName("time"), &t, 0);
            for (ape::XmbNode a = te.FirstChild(); a; a = a.NextSibling()) {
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
    const ape::XmbNode d = findDirectorDef(lifetime);
    static const uint32_t kState = ape::HashName("state"), kPlay = ape::HashName("PlaySound"), kEvent = ape::HashName("Event");
    bool found = false;
    for (ape::XmbNode s = d ? d.FirstChild(kState) : ape::XmbNode(); s; s = s.NextSibling(kState)) {
        if (attr(s, "Name") != stateName) continue;
        for (ape::XmbNode e = s.FirstChild(kEvent); e; e = e.NextSibling(kEvent)) {
            if (attr(e, "Name") != event) continue;
            found = true;
            for (ape::XmbNode a = e.FirstChild(kPlay); a; a = a.NextSibling(kPlay)) snd::SoundMgr_Play(attr(a, "SoundName").c_str());
        }
    }
    return found;
}
void pendingSoundsClear() {
    g_pendingSounds.clear();
    for (auto& [k, h] : g_lifeSlots) snd::SoundMgr_Stop(h, true);
    g_lifeSlots.clear();
}
void pendingSoundsUpdate(float dt) {
    for (size_t i = 0; i < g_pendingSounds.size();) {
        if ((g_pendingSounds[i].time -= dt) <= 0) {
            const std::string n = g_pendingSounds[i].sound;
            g_pendingSounds.erase(g_pendingSounds.begin() + long(i));
            snd::SoundMgr_Play(n.c_str());
        } else {
            ++i;
        }
    }
}

bool lifetimeFade(const std::string& lifetime, const char* stateName, float* from, float* to, float* duration) {
    if (lifetime.empty()) return false;
    const ape::XmbNode d = findDirectorDef(lifetime);
    static const uint32_t kState = ape::HashName("state"), kCall = ape::HashName("Call"), kFade = ape::HashName("FadeObject");
    for (ape::XmbNode s = d ? d.FirstChild(kState) : ape::XmbNode(); s; s = s.NextSibling(kState)) {
        if (attr(s, "Name") != stateName) continue;
        for (ape::XmbNode te = s.FirstChild(); te; te = te.NextSibling())
            for (ape::XmbNode a = te.FirstChild(kCall); a; a = a.NextSibling(kCall)) {
                const ape::XmbNode called = findDirectorDef(attr(a, "script"));
                for (ape::XmbNode cs = called ? called.FirstChild(kState) : ape::XmbNode(); cs; cs = cs.NextSibling(kState))
                    for (ape::XmbNode ev = cs.FirstChild(); ev; ev = ev.NextSibling())
                        if (ape::XmbNode f = ev.FirstChild(kFade)) {
                            f.GetFloat(ape::HashName("FROM"), from, 0);
                            f.GetFloat(ape::HashName("To"), to, 1);
                            f.GetFloat(ape::HashName("duration"), duration, 0.25f);
                            return true;
                        }
            }
    }
    return false;
}
} // namespace

void Director::ChangeState(const std::string& s) {
    ape::TraceCall("Director_ChangeState", "%s %s", name.c_str(), s.c_str());
    state = s;
    time = 0;
    endTime = 0;
    m_timeEvents.clear();
    m_nextTimeEvent = 0;
    m_loop = false;
    m_sequences.clear();
    m_changed = true;
    static const uint32_t kState = ape::HashName("state"), kTime = ape::HashName("TimeEvent"),
                          kRelativeTime = 0x1b44af35u, kAlways = 0x0cee65cbu;
    const uint32_t stateHash = ape::HashName(s);
    m_always.clear();
    float previousTime = 0;
    for (ape::XmbNode st = def.FirstChild(kState); st; st = st.NextSibling(kState)) {
        if (ape::HashName(attr(st, "Name")) != stateHash) continue;
        st.GetBool(ape::HashName("Loop"), &m_loop, false);
        for (ape::XmbNode event = st.FirstChild(); event; event = event.NextSibling()) {
            const uint32_t kind = event.NameHash();
            if (kind == kAlways) {
                m_always.push_back(event);
            } else if (kind == kTime || kind == kRelativeTime) {
                float at = 0;
                event.GetFloat(ape::HashName("time"), &at, 0);
                // FUN_003830ec resolves relative times from the preceding authored timed block.
                // In BasementViewLoop that puts the first credit 1 s after the music at 3 s.
                if (kind == kRelativeTime) at += previousTime;
                m_timeEvents.emplace_back(at, event);
                previousTime = at;
            }
        }
    }
    std::stable_sort(m_timeEvents.begin(), m_timeEvents.end(), [](const auto& a, const auto& b) {
        return a.first < b.first;
    });
    if (!m_timeEvents.empty()) endTime = m_timeEvents.back().first;
    Update(0);
}

void Director::Update(float dt) {
    if (state.empty() || ended) return;
    time += dt;
    m_changed = false;
    runSequences(dt);
    if (m_changed || ended) return;
    for (;;) {
        while (m_nextTimeEvent < m_timeEvents.size() && m_timeEvents[m_nextTimeEvent].first <= time) {
            const ape::XmbNode event = m_timeEvents[m_nextTimeEvent++].second;
            runActions(event);
            if (m_changed || ended) return;   // a ChangeState ran its own time-0 events
        }
        if (!m_loop || endTime <= 0 || time < endTime) break;
        // FUN_003887b0 wraps the state clock and runs the events in the remaining interval.
        time = std::fmod(time, endTime);
        m_nextTimeEvent = 0;
    }
    for (size_t i = 0; i < m_always.size(); ++i) {
        runActions(m_always[i]);
        if (m_changed || ended) return;
    }
}

bool Director::Finished() const {
    return !m_loop && !state.empty() && m_nextTimeEvent >= m_timeEvents.size() && time >= endTime && m_sequences.empty();
}

bool Director::sequenceRunning(const std::string& n) const {
    for (const Sequence& q : m_sequences)
        if (q.name == n) return true;
    return false;
}

void Director::runSequences(float dt) {
    static const uint32_t kWait = ape::HashName("Wait"), kPause = ape::HashName("pause"), kSeqSound = ape::HashName("SeqPlaySound"),
                          kStartSeq = ape::HashName("StartSequence"), kEndSeq = ape::HashName("EndSequence");
    for (size_t i = 0; i < m_sequences.size();) {
        bool blocked = false;
        {
            Sequence& q = m_sequences[i];
            for (const std::string& w : q.waitFor)
                if (sequenceRunning(w)) blocked = true;
            if (!blocked) q.waitFor.clear();
        }
        while (!blocked && m_sequences[i].next < m_sequences[i].actions.size()) {
            Sequence& q = m_sequences[i];
            if (q.wait > 0) {
                q.wait -= dt;
                if (q.wait > 0) {
                    blocked = true;
                    break;
                }
            }
            // (a sound waits until it ends; at most 12 s of game time: an unpaced run's audio lags the game clock)
            if (q.sound && snd::SoundMgr_IsPlaying(snd::Handle(q.sound)) && (q.soundTime += dt) < 12.0f) {
                blocked = true;
                break;
            }
            q.soundTime = 0;
            q.sound = 0;
            const ape::XmbNode a = q.actions[q.next++];
            const uint32_t k = a.NameHash();
            if (k == kWait || k == kPause) {   // (<pause time>: the IGCs' sequences, SparkRunnerBegin's fxseq)
                a.GetFloat(ape::HashName("time"), &q.wait, 0);
                continue;
            }
            if (k == kStartSeq) {
                // a sequence inside this one: its actions to its EndSequence run in parallel from now
                Sequence inner;
                inner.name = attr(a, "Name");
                int depth = 0;
                while (q.next < q.actions.size()) {
                    const ape::XmbNode n = q.actions[q.next++];
                    if (n.NameHash() == kEndSeq && depth == 0) break;
                    if (n.NameHash() == kStartSeq) ++depth;
                    if (n.NameHash() == kEndSeq) --depth;
                    inner.actions.push_back(n);
                }
                ape::TraceCall("Director_Sequence", "%s %s %zu", name.c_str(), inner.name.c_str(), inner.actions.size());
                m_sequences.push_back(std::move(inner));   // (q is not used after this: the loop takes it again)
                continue;
            }
            const size_t me = i;
            m_runningSeq = int(i);
            const bool go = runAction(a);
            m_runningSeq = -1;
            if (m_changed || ended) return;   // (a state change cleared the sequences)
            if (k == kSeqSound) {
                const char* sn = a.GetString("SoundName");
                const auto it = vars.ints.find(ape::HashName(std::string("__sound_") + (sn ? sn : "")));
                if (it != vars.ints.end()) m_sequences[me].sound = uint32_t(it->second);
            }
            if (!go) break;
        }
        if (!blocked && m_sequences[i].next >= m_sequences[i].actions.size() && m_sequences[i].wait <= 0) {
            ape::TraceCall("Director_SequenceEnd", "%s %s", name.c_str(), m_sequences[i].name.c_str());
            m_sequences.erase(m_sequences.begin() + long(i));
            continue;
        }
        ++i;
    }
}

int Director::Object(const std::string& objectName) const {
    const auto it = objects.find(ape::HashName(objectName));
    return it == objects.end() ? -1 : it->second;
}

bool Director::Event(const std::string& eventName) {
    static const uint32_t kState = ape::HashName("state"), kEvent = ape::HashName("Event");
    if (ended) return false;
    for (ape::XmbNode st = def.FirstChild(kState); st; st = st.NextSibling(kState)) {
        if (ape::HashName(attr(st, "Name")) != ape::HashName(state)) continue;
        for (ape::XmbNode ev = st.FirstChild(kEvent); ev; ev = ev.NextSibling(kEvent))
            if (ape::HashName(attr(ev, "Name")) == ape::HashName(eventName)) {
                ape::TraceCall("Director_Event", "%s %s", name.c_str(), eventName.c_str());
                m_changed = false;
                runActions(ev);
                return true;
            }
    }
    return false;
}

bool Director::runAction(const ape::XmbNode& a) {
    static const uint32_t kChange = ape::HashName("ChangeState"), kShow = ape::HashName("Since_Where"),
                          kHide = 0xf05e4b22u, kSetText = 0x742543cfu, kCall = ape::HashName("Call"), kCallRandom = ape::HashName("CallRandom"),
                          kSetInt = ape::HashName("SetInt"), kIfEquals = ape::HashName("IfEquals"), kIfRange = ape::HashName("IfRange"),
                          kBroadcast = ape::HashName("BroadcastEvent"), kMsgBox = 0x4151629eu, kFlagIf = 0xbfb3bf12u,
                          kFlagSet = 0x19ea0bf7u, kLoadVars = 0xf77517afu, kAllowPause = 0xcb0bc14eu,
                          kParam = ape::HashName("PARAM"), kScript = ape::HashName("script"), kDebugPrint = ape::HashName("DebugPrint");
    const uint32_t k = a.NameHash();
    if (k == kChange) {
        ChangeState(attr(a, "state"));
        return false;
    } else if (k == kShow) {
        float dt = -1;
        a.GetFloat(ape::HashName("DisplayTime"), &dt, -1);
        Hud_Show(attr(a, "HUDObj"), attr(a, "msg"), dt);
    } else if (k == kHide) {
        Hud_Hide(attr(a, "HUDObj"));
    } else if (k == 0x6f88d96fu) {   // controller rumble (FUN_0005b154 / FUN_0005b258)
        int32_t port = -1;
        float strength, duration;
        a.GetInt(ape::HashName("ControllerIdx"), &port, -1);
        a.GetFloat(ape::HashName("strength"), &strength, 0);
        a.GetFloat(ape::HashName("duration"), &duration, 0);
        ape::PadRumble(port, strength, duration);
    } else if (k == kSetText) {
        // h_742543cf msg Index HUDObj: one text of a shown HUD (the credits' CreditsHeader: Index 1, its body, emptied;
        // the prize menu's X prompt every frame)
        if (Hud* h = Hud_Find(attr(a, "HUDObj"))) {
            int32_t index = 0;
            a.GetInt(ape::HashName("Index"), &index, 0);
            std::vector<HudText>& t = h->Active();
            if (index >= 0 && size_t(index) < t.size() && t[size_t(index)].frame && !t[size_t(index)].text2D.empty())
                if (gui::Widget* label = t[size_t(index)].frame->Find(t[size_t(index)].text2D)) label->SetString(attr(a, "msg"));
        }
    } else if (k == kCall || k == kCallRandom) {
        // a script started as this one's child (its own timers; OnCallScriptEnd when it ends); CallRandom picks
        // one of its <script script weight> by weight. <PARAM Name Value>: the callee's object Name = our Value.
        std::string script = attr(a, "script");
        if (k == kCallRandom) {
            // C8e31b0::vf0c: the float weights' sum x the game RNG's [0, 1] -> the first script whose running sum
            // reaches it (ape/rng.h: the same draws as the original)
            float total = 0;
            for (ape::XmbNode c = a.FirstChild(kScript); c; c = c.NextSibling(kScript)) {
                float w = 1;
                c.GetFloat(ape::HashName("weight"), &w, 1);
                total += w;
            }
            const float at = total * ape::GameRng().Unit();
            float sum = 0;
            for (ape::XmbNode c = a.FirstChild(kScript); c; c = c.NextSibling(kScript)) {
                float w = 1;
                c.GetFloat(ape::HashName("weight"), &w, 1);
                sum += w;
                if (at <= sum) {
                    script = attr(c, "script");
                    break;
                }
            }
        }
        std::map<uint32_t, int> params;
        for (ape::XmbNode p = a.FirstChild(kParam); p; p = p.NextSibling(kParam))
            params[ape::HashName(attr(p, "Name"))] = Object(attr(p, "Value"));
        // (a one-shot's / a lifetime's callee is one too: its spawns go with it)
        Director_Start(script, std::string(), this, &params, this,
                       oneShot ? Director_OneShotFlag : ownSpawns >= 1 ? Director_OwnEffectsFlag : 0u);
    } else if (k == kSetInt) {
        int32_t v = 0;
        a.GetInt(ape::HashName("Value"), &v, 0);
        uint32_t var = 0;
        a.GetU32(ape::HashName("variable"), &var, 0);
        if (const char* str = a.GetString("str")) v = int32_t(ape::HashName(str));   // a Hash variable
        vars.ints[var] = v;
        if (auto f = vars.floats.find(var); f != vars.floats.end()) f->second = float(v);   // (a <FLOAT> one)
    } else if (k == kIfEquals) {
        // (Value: an int, or a name compared as its hash with a <Hash> variable: SystemCracker_Projectile_Lifetime's
        // IfEquals Value="TankBarrier" variable="entityType"; as GetU32 reads a string, 0x3c4318. GetInt read
        // a name as 0, so every such branch ran against an unset variable)
        int32_t v = 0;
        if (const char* name = a.GetString(ape::HashName("Value")); name && *name && !(std::isdigit(uint8_t(*name)) || *name == '-'))
            v = int32_t(ape::HashName(name));
        else
            a.GetInt(ape::HashName("Value"), &v, 0);
        uint32_t var = 0;
        bool reverse = false;
        a.GetU32(ape::HashName("variable"), &var, 0);
        a.GetBool(ape::HashName("Reverse"), &reverse, false);
        // (a <FLOAT> variable compares as a float: AtomB_Lifetime's IfEquals Value="-1" variable="groupTimer")
        const auto fv = vars.floats.find(var);
        const bool eq = fv != vars.floats.end() ? fv->second == float(v) : vars.ints[var] == v;
        if (eq != reverse) runActions(a);
        if (m_changed) return false;
    } else if (k == kIfRange) {
        // IfRange MIN Max variable: MIN <= the variable <= Max (AtomB_Lifetime: the group's atoms 1..4 -> .AtomA)
        float lo = 0, hi = 0;
        a.GetFloat(ape::HashName("MIN"), &lo, 0);
        a.GetFloat(ape::HashName("Max"), &hi, 0);
        uint32_t var = 0;
        a.GetU32(ape::HashName("variable"), &var, 0);
        const auto fv = vars.floats.find(var);
        const float x = fv != vars.floats.end() ? fv->second : float(vars.ints[var]);
        if (x >= lo && x <= hi) runActions(a);
        if (m_changed) return false;
    } else if (k == kBroadcast) {
        if (g_broadcast) g_broadcast(attr(a, "group"), attr(a, "Event"), a, Object(attr(a, "Sender")));
    } else if (k == kMsgBox) {
        if (g_messageBox) g_messageBox(attr(a, "msg"), attr(a, "ContinueMsg"));
    } else if (k == kFlagIf) {
        int32_t want = 0;
        a.GetInt(ape::HashName("IsSet"), &want, 0);
        const bool set = g_notify ? g_notify(attr(a, "NotifyFlag"), -1) : false;
        if (set == (want != 0)) runActions(a);
        if (m_changed) return false;
    } else if (k == kFlagSet) {
        int32_t v = 1;
        a.GetInt(ape::HashName("SET"), &v, 1);
        if (g_notify) g_notify(attr(a, "NotifyFlag"), v ? 1 : 0);
    } else if (k == kLoadVars || k == kAllowPause || k == kDebugPrint) {
        // (the game's variables into the director: loadFromSave stays 0 for a new game; pausing: no pause menu yet)
    } else if (g_action && g_action(*this, a)) {
        // the world's (GamePlayAnim, SpawnEntity, SetVisible, PushCamera ...)
    } else {
        char buf[16];
        std::snprintf(buf, sizeof buf, "h_%08x", k);
        ++g_unhandled[buf];
    }
    return !(m_changed || ended);
}

void Director::WaitFor(float t) {
    if (m_runningSeq >= 0 && size_t(m_runningSeq) < m_sequences.size()) m_sequences[size_t(m_runningSeq)].wait = std::max(m_sequences[size_t(m_runningSeq)].wait, t);
    else ExtendTo(time + t);
}

void Director::runActions(const ape::XmbNode& block) {
    static const uint32_t kStart = ape::HashName("StartSequence"), kEnd = ape::HashName("EndSequence"), kSync = ape::HashName("SyncSequence"),
                          kSeq = ape::HashName("Seq");
    for (ape::XmbNode a = block.FirstChild(); a; a = a.NextSibling()) {
        const uint32_t k = a.NameHash();
        if (k == kStart) {
            Sequence q;
            q.name = attr(a, "Name");
            // (to its own EndSequence: a sequence started inside it (SparkRunnerBegin's fxseq) is one of its actions,
            // started in parallel when the outer one reaches it)
            int depth = 0;
            for (a = a.NextSibling(); a && (a.NameHash() != kEnd || depth > 0); a = a.NextSibling()) {
                if (a.NameHash() == kStart) ++depth;
                if (a.NameHash() == kEnd) --depth;
                q.actions.push_back(a);
            }
            ape::TraceCall("Director_Sequence", "%s %s %zu", name.c_str(), q.name.c_str(), q.actions.size());
            m_sequences.push_back(std::move(q));
            runSequences(0);   // (its first actions now)
            if (m_changed || ended) return;
            if (!a) return;
            continue;
        }
        if (k == kSync) {
            Sequence rest;
            for (ape::XmbNode s = a.FirstChild(kSeq); s; s = s.NextSibling(kSeq))
                if (sequenceRunning(attr(s, "Name"))) rest.waitFor.push_back(attr(s, "Name"));
            if (rest.waitFor.empty()) continue;
            for (ape::XmbNode n = a.NextSibling(); n; n = n.NextSibling()) rest.actions.push_back(n);
            rest.name = "__sync";
            m_sequences.push_back(std::move(rest));
            return;
        }
        if (k == kEnd) continue;
        if (!runAction(a)) return;
    }
}

namespace {
std::function<void(int)> g_release;
float g_releaseDelay = 3.0f;
std::vector<std::pair<int, float>> g_releasing;   // (entity, time left): spawned objects of ended instances
}

void Director_Load(const std::vector<LevelXmb>& xmbs) {
    static const uint32_t kDirector = ape::HashName("Director");
    for (const LevelXmb& x : xmbs) {
        if (std::memcmp(x.kind, "DIRF", 4) != 0) continue;
        const ape::XmbNode root = x.doc->FindRoot("Scripts");
        for (ape::XmbNode d = root ? root.FirstChild(kDirector) : ape::XmbNode(); d; d = d.NextSibling(kDirector)) {
            const std::string n = attr(d, "Name");
            if (n.empty() || g_directors.count(n)) continue;
            auto dir = std::make_unique<Director>();
            dir->name = n, dir->def = d;
            initDirector(*dir);
            g_directorsByHash.try_emplace(ape::HashName(n), dir.get());
            g_directors[n] = std::move(dir);
        }
    }
}

void Director_Clear() {
    g_directorsByHash.clear();
    g_directors.clear();
    g_started.clear();
    g_releasing.clear();
    g_unhandled.clear();
}

Director* Director_Find(const std::string& name) {
    const auto it = g_directors.find(name);
    if (it != g_directors.end()) return it->second.get();
    const auto hashed = g_directorsByHash.find(ape::HashName(name));
    return hashed == g_directorsByHash.end() ? nullptr : hashed->second;
}

ape::XmbNode Director_Def(const std::string& name) { return findDirectorDef(name); }

Director* Director_Start(const std::string& name, const std::string& state, const Director* bind, const std::map<uint32_t, int>* params,
                         Director* caller, unsigned flags) {
    const ape::XmbNode def = findDirectorDef(name);
    if (!def) {
        ape::Log("director: no script %s", name.c_str());
        return nullptr;
    }
    ape::TraceCall("Director_Start", "%s", name.c_str());
    auto d = std::make_unique<Director>();
    d->name = name, d->def = def;
    initDirector(*d);
    if (bind)
        for (auto& [h, id] : d->objects)
            if (const auto it = bind->objects.find(h); it != bind->objects.end()) id = it->second;
    if (params)
        for (const auto& [h, id] : *params) d->objects[h] = id;
    d->caller = caller;
    d->oneShot = (flags & Director_OneShotFlag) != 0;
    d->ownSpawns = d->oneShot ? 2 : (flags & Director_OwnEffectsFlag) ? 1 : 0;
    std::string s = state;
    if (s.empty())
        if (const ape::XmbNode st = def.FirstChild(ape::HashName("state"))) s = attr(st, "Name");
    Director* out = d.get();
    g_started.push_back(std::move(d));
    if (!s.empty()) out->ChangeState(s);
    return out;
}

void Director_Stop(Director* d) {
    if (d) d->ended = true;
}

Director* Director_OneShot(Director* d) {
    if (d) d->oneShot = true, d->ownSpawns = 2;
    return d;
}
void Director_SetRelease(std::function<void(int)> fn) { g_release = std::move(fn); }
void Director_ReleaseDelay(float seconds) { g_releaseDelay = std::max(0.0f, seconds); }
void Director_ReleaseLater(int entity, float delay) {
    if (entity >= 0) g_releasing.emplace_back(entity, delay < 0.0f ? g_releaseDelay : delay);
}
void Director_Counts(size_t* main, size_t* started, size_t* releasing) {
    *main = g_directors.size();
    *started = 0;
    for (const auto& d : g_started) *started += d->ended ? 0 : 1;
    if (releasing) *releasing = g_releasing.size();
}

void Director_UpdateAll(float dt) {
    for (auto& [n, d] : g_directors)
        if (!d->state.empty()) d->Update(dt);
    // started instances (may start more while they run: by index); a Call ends when its time is over
    for (size_t i = 0; i < g_started.size(); ++i) {
        Director* d = g_started[i].get();
        if (d->ended) continue;
        d->Update(dt);
        if (d->oneShot && !d->ended && !d->caller && d->Finished()) d->ended = true;
        if (d->caller && !d->ended && d->Finished()) {
            d->ended = true;
            Director* c = d->caller;
            for (auto& [n, m] : g_directors)
                if (m.get() == c) c->Event("OnCallScriptEnd"), c = nullptr;
            if (c)
                for (size_t j = 0; j < g_started.size(); ++j)
                    if (g_started[j].get() == c && !c->ended) c->Event("OnCallScriptEnd");
        }
    }
    // Release queued entities before retiring their lifetimes and scheduling their effects for cleanup.
    for (size_t i = 0; i < g_releasing.size();) {
        if ((g_releasing[i].second -= dt) > 0) {
            ++i;
            continue;
        }
        const int id = g_releasing[i].first;
        g_releasing.erase(g_releasing.begin() + long(i));
        if (g_release) g_release(id);
    }
    // A callee whose caller ended still ends when its time is over.
    for (auto& d : g_started)
        for (auto& o : g_started)
            if (o && d && o->caller == d.get() && d->ended) o->caller = nullptr, o->oneShot = true;
    for (auto& d : g_started)
        if (d->ended && !d->spawned.empty()) {
            for (int id : d->spawned) g_releasing.emplace_back(id, g_releaseDelay);
            d->spawned.clear();
        }
    g_started.erase(std::remove_if(g_started.begin(), g_started.end(), [](const std::unique_ptr<Director>& d) { return d->ended; }),
                    g_started.end());
}

std::vector<Director*> Director_All() {
    std::vector<Director*> out;
    for (auto& [n, d] : g_directors) out.push_back(d.get());
    for (auto& d : g_started)
        if (!d->ended) out.push_back(d.get());
    return out;
}

void Director_SetBroadcast(BroadcastFn fn) { g_broadcast = std::move(fn); }
void Director_SetMessageBox(MessageBoxFn fn) { g_messageBox = std::move(fn); }
void Director_SetNotifyFlags(NotifyFlagFn fn) { g_notify = std::move(fn); }
void Director_SetActionHandler(ActionFn fn) { g_action = std::move(fn); }
const std::map<std::string, int>& Director_Unhandled() { return g_unhandled; }

} // namespace game
