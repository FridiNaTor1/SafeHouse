// A level's XMB resources, its HUD entities and its Directors (the front end's subset). See director.h.
#include "director.h"

#include <algorithm>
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

// ---------------------------------------------------------------- HUD (the shared runtime: ape-common/world/hud.h)
void Hud_InstallHost() {
    ape::HudHost host;
    host.directorDef = [](const std::string& name) { return Director_Def(name); };
    host.playSound = [](const char* sound) { return uint32_t(snd::SoundMgr_Play(sound)); };
    host.stopSound = [](uint32_t handle, bool immediate) { snd::SoundMgr_Stop(snd::Handle(handle), immediate); };
    ape::Hud_SetHost(std::move(host));
}

void Hud_Load(const std::vector<LevelXmb>& xmbs, const std::string& only) {
    std::vector<const ape::XmblDocument*> entities;
    for (const LevelXmb& x : xmbs)
        if (std::memcmp(x.kind, "ENTF", 4) == 0) entities.push_back(x.doc.get());
    ape::Hud_Load(entities, only);
}

namespace {
// the shared HUD runtime's services: the level's directors and the SoundMgr
[[maybe_unused]] const bool g_hudHosted = [] {
    Hud_InstallHost();
    return true;
}();

std::string attr(const ape::XmbNode& n, const char* a) {
    const char* s = n.GetString(a);
    return s ? s : "";
}
}  // namespace

// ---------------------------------------------------------------- directors
namespace {
ActionFn g_action;

bool runGameAction(Director& d, const ape::XmbNode& a) {
    static const uint32_t kLoadVars = 0xf77517afu, kAllowPause = 0xcb0bc14eu,
                          kDebugPrint = ape::HashName("DebugPrint");
    const uint32_t k = a.NameHash();
    if (ape::Hud_RunAction(a)) {
    } else if (k == 0x6f88d96fu) {   // controller rumble (FUN_0005b154 / FUN_0005b258)
        int32_t port = -1;
        float strength, duration;
        a.GetInt(ape::HashName("ControllerIdx"), &port, -1);
        a.GetFloat(ape::HashName("strength"), &strength, 0);
        a.GetFloat(ape::HashName("duration"), &duration, 0);
        ape::PadRumble(port, strength, duration);
    } else if (k != kLoadVars && k != kAllowPause && k != kDebugPrint) {
        return g_action && g_action(d, a);
    }
    return true;
}

uint32_t sequenceSound(const Director& d, const ape::XmbNode& a) {
    const auto it = d.vars.ints.find(ape::HashName("__sound_" + attr(a, "SoundName")));
    return it == d.vars.ints.end() ? 0 : uint32_t(it->second);
}

ape::DirectorRuntime& directors() {
    static ape::DirectorRuntime runtime(ape::GameRng(), [] {
        ape::DirectorHooks hooks;
        hooks.action = runGameAction;
        hooks.sequenceSound = sequenceSound;
        hooks.soundPlaying = [](uint32_t sound) { return snd::SoundMgr_IsPlaying(snd::Handle(sound)); };
        return hooks;
    }());
    return runtime;
}
} // namespace

void Director_Load(const std::vector<LevelXmb>& xmbs) {
    for (const LevelXmb& x : xmbs)
        if (std::memcmp(x.kind, "DIRF", 4) == 0) directors().Load(x.doc->FindRoot("Scripts"));
}

void Director_Clear() { directors().Clear(); }
Director* Director_Find(const std::string& name) { return directors().Find(name); }
ape::XmbNode Director_Def(const std::string& name) { return directors().Def(name); }

Director* Director_Start(const std::string& name, const std::string& state, const Director* bind,
                         const std::map<uint32_t, int>* params, Director* caller, unsigned flags,
                         const std::map<uint32_t, int>* ints) {
    return directors().Start(name, state, bind, params, caller, flags, ints);
}

void Director_Stop(Director* d) {
    if (d) d->ended = true;
}

Director* Director_OneShot(Director* d) {
    if (d) d->oneShot = true, d->ownSpawns = 2;
    return d;
}
void Director_SetRelease(std::function<void(int)> fn) { directors().Hooks().release = std::move(fn); }
void Director_ReleaseDelay(float seconds) { directors().SetReleaseDelay(seconds); }
void Director_ReleaseLater(int entity, float delay) { directors().ReleaseLater(entity, delay); }
void Director_Counts(size_t* main, size_t* started, size_t* releasing) { directors().Counts(main, started, releasing); }
void Director_UpdateAll(float dt) { directors().Update(dt); }
std::vector<Director*> Director_All() { return directors().All(); }
void Director_SetBroadcast(BroadcastFn fn) { directors().Hooks().broadcast = std::move(fn); }
void Director_SetMessageBox(MessageBoxFn fn) { directors().Hooks().messageBox = std::move(fn); }
void Director_SetNotifyFlags(NotifyFlagFn fn) { directors().Hooks().notify = std::move(fn); }
void Director_SetActionHandler(ActionFn fn) { g_action = std::move(fn); }
const std::map<std::string, int>& Director_Unhandled() { return directors().Unhandled(); }

} // namespace game
