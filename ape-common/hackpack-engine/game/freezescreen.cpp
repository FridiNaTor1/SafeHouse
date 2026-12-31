// The freeze screen: see freezescreen.h.
#include "freezescreen.h"

#include <algorithm>
#include <cstring>

#include "../ape/ape.h"
#include "../ape/core.h"
#include "../ui/gui_widget.h"
#include "director.h"
#if BENTLEY_AGL
#include "../world/hud3d.h"
#include "../world/world.h"
#endif

namespace game {
namespace {
struct State {
    bool active = false;
    std::string hud;                       // FreezeScreenType (+0xb0 of the action: the HUD's name)
    std::vector<std::string> entities;     // <FreezeEntity Name> (at most 6: the action's array, FUN_000716d4)
    float time = 0;
    int ended = 0;
};
State s;

std::string attr(const ape::XmbNode& n, const char* a) {
    const char* v = n.GetString(a);
    return v ? v : "";
}
}  // namespace

float FreezeScreen_Start(const ape::XmbNode& a) {
    // FUN_00356b70: only when no freeze screen is up (GameApp +0x128a54 bit 30)
    if (s.active) return 0;
    const std::string type = attr(a, "FreezeScreenType");
    const std::string msg = attr(a, "message"), msg2 = attr(a, "message2");
    s.entities.clear();
    for (ape::XmbNode c = a.FirstChild("FreezeEntity"); c && s.entities.size() < 6; c = c.NextSibling("FreezeEntity")) s.entities.push_back(attr(c, "Name"));
    Hud* h = type.empty() ? nullptr : Hud_Find(type);
    ape::TraceCall("FreezeScreen", "%s \"%s\" entities %zu hud %d @%d", type.c_str(), msg.c_str(), s.entities.size(), h != nullptr, ape::Frame());
    if (!h) return 0;
    // FUN_00289da0: the message in the HUD's texts 0 and 1 (3DText_MsgPre / _MsgPost), message2 in 2 and 3
    for (size_t i = 0; i < h->texts.size() && i < 4; ++i) {
        HudText& t = h->texts[i];
        const std::string& m = i < 2 ? msg : msg2;
        if (m.empty() || !t.frame || t.text2D.empty()) continue;
        if (gui::Widget* label = t.frame->Find(t.text2D)) label->SetString(m);
    }
    Hud_Show(type);
    s.active = true;
    s.hud = type;
    s.time = 0;
    float duration = 0;
#if BENTLEY_AGL
    world::Hud3D_ClipTime(type, &duration);
    // GameApp state 8 holds the game but its FreezeEntities (and what hangs on them): the world's entities hold
    // (RPCS3 scC_win: the Panzer's win shells meet nothing for the whole freeze, FUN_000ad588 never called; Sly 4's
    // freeze is the same state, World::SetFreeze)
    std::vector<int> running;
    for (const std::string& n : s.entities)
        if (const world::Entity* e = world::Current().Find(n)) running.push_back(e->id);
    world::Current().SetFreeze(std::move(running));
#endif
    return duration;
}

bool FreezeScreen_Active() { return s.active; }

bool FreezeScreen_Runs(const std::string& entityName) {
    return std::find(s.entities.begin(), s.entities.end(), entityName) != s.entities.end();
}
const std::vector<std::string>& FreezeScreen_Entities() { return s.entities; }

void FreezeScreen_Update(float dt) {
#if BENTLEY_AGL
    // (wider than 16:9: the swirl backdrop is stretched across so the stage does not show at the sides -- the
    // original has 16:9 only; the HUD stays up after the freeze until the wipe covers it)
    if (!s.hud.empty()) world::Hud3D_SetWidthScale(s.hud, std::max(1.0f, world::Hud3D_Aspect() / (16.0f / 9.0f)));
#endif
    if (!s.active) return;
    s.time += dt;
    // FUN_003579e8: GameApp goes back to the game once the HUD has left its intro (state 1); the HUD itself stays on
    // its last frame (the win's hacking wipe covers it, RPCS3 scN_win3 5381 -> 5393)
    int phase = 0;
#if BENTLEY_AGL
    phase = world::Hud3D_Phase(s.hud);
#endif
    if (phase == 1) return;
    ape::TraceCall("FreezeScreen_End", "%s %.2f s @%d", s.hud.c_str(), s.time, ape::Frame());
    s.active = false;
#if BENTLEY_AGL
    world::Current().ClearFreeze();
#endif
    ++s.ended;
}

void FreezeScreen_Clear() {
#if BENTLEY_AGL
    if (s.active) world::Current().ClearFreeze();
#endif
    s.active = false;
    s.entities.clear();
    s.hud.clear();
}

int FreezeScreen_Ended() { return s.ended; }

}  // namespace game
