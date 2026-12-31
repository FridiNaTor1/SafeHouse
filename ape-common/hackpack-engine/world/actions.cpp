// The Hackpack's services for the shared director world actions (ape-common/world/actions.cpp).
#include "../../world/actions.h"

#include "../ape/core.h"
#include "../middleware/sound.h"
#include "world.h"

namespace world {

void Actions_Install() {
    ActionHost host;
    host.world = []() -> World& { return Current(); };
    host.directors = [] { return game::Director_All(); };
    host.releaseLater = [](int entity, float delay) { game::Director_ReleaseLater(entity, delay); };
    host.frame = [] { return int(ape::Frame()); };
    host.playSound = [](const char* name, float volume, uint32_t group, int priority) {
        return uint32_t(snd::SoundMgr_Play(name, nullptr, volume, group, priority));
    };
    host.stopSound = [](uint32_t handle, bool immediate) { snd::SoundMgr_Stop(snd::Handle(handle), immediate); };
    host.setMusic = [](const char* music, bool force) { snd::SoundMgr_SetMusic(music, force); };
    host.stopMusic = [] { snd::SoundMgr_StopMusic(); };
    host.mixState = [](const char* state, bool on, float fade) { snd::SoundMgr_ActivateMixState(state, on, fade); };
    host.globalRegister = [](int reg, int value) { snd::SoundMgr_SetGlobalRegister(reg, value); };
    Actions_SetHost(std::move(host));
    game::Director_SetActionHandler(Actions_Run);
    game::Director_SetRelease([](int id) { Current().Remove(id); });
}

}  // namespace world
