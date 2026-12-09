#pragma once
// The directors' actions on the world (shared by the Sanzaru games; the list of actions is in actions.cpp):
// GamePlayAnim, SpawnEntity, SetVisible, StopAnim, PushCamera / PopCamera, SetPos, the sound actions, SpawnObject,
// MoveObject, AttachObject ... The host supplies the world, its directors and its sound manager.
#include <cstdint>
#include <functional>
#include <vector>

#include "../director.h"

namespace world {

class World;

struct ActionHost {
    std::function<World&()> world;                                   // required
    std::function<std::vector<ape::Director*>()> directors;          // every running instance (object sharing)
    std::function<void(int entity, float delay)> releaseLater;       // a spawned entity removed after a delay
    std::function<int()> frame;
    std::function<int(const std::string&)> adoptNamedEntity;         // a placed entity referenced by Entity=
    // the sound manager (all optional)
    std::function<uint32_t(const char* name, float volume, uint32_t exclusivityGroup, int priority)> playSound;
    std::function<void(uint32_t handle, bool immediate)> stopSound;
    std::function<void(const char* music, bool force)> setMusic;
    // (Sly 4) SetMusic with its KeyOff (FUN_0008c4e4: h_83f172b0, default 1 = the old cue released, 0 = killed);
    // when set it is used instead of setMusic
    std::function<void(const char* music, bool force, bool keyOff)> requestMusic;
    std::function<void()> stopMusic;
    std::function<void(const char* state, bool on, float fade)> mixState;
    std::function<void(int reg, int value)> globalRegister;
};
void Actions_SetHost(ActionHost host);
// one action of a director: true when it was a world action
bool Actions_Run(ape::Director& d, const ape::XmbNode& action);

}  // namespace world
