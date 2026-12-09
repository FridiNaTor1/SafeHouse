#pragma once

#include "../../world/world.h"
#include "../ape/core.h"
#include "../game/director.h"

namespace world {

class BentleyWorld final : public World {
public:
    BentleyWorld();
    bool Load(const ape::ApeLevel& level, const std::vector<game::LevelXmb>& xmbs, std::string* error);
    bool LoadHudSource(const ape::ApeLevel& level);
    bool EnableHudMarker(int entity, uint32_t component, bool enabled) override;
    uint32_t PlayEntitySound(Entity& e, const std::string& sound, uint32_t attach, bool is3D = true,
                             float volume = 1.0f, const std::string& part = {}, uint32_t exclusivityGroup = 0,
                             int exclusivityPriority = 0, int surfaceType = -1) override;
    void StopEntitySounds(Entity& e, uint32_t nameHash = 0) override;

private:
    void beforeUnload() override;
    void entitySpawned(const Entity& entity) override;
    void removeHudMarkers(int id) override;
    void updateHudMarkers() override;
    game::Director* startLifetime(Entity& entity) override;
    void applyPendingLifetimeState(Entity& entity) override;
    void stopLifetime(Entity& entity) override;
    void animEvent(int id, const ape::XmbNode& event) override;
    int frameNumber() const override;
    ape::MouseState mouseState() const override;
    void afterAdvance(const Vec3* listenerTarget) override;

    struct HudMarker {
        int entity;
        const HudMarkerDef* def;
        std::string name;
        bool enabled;
    };
    std::vector<HudMarker> m_hudMarkers;
    // the level's ambient sound triggers (h_e65ddb0f, C8dd910: Bank, sound, objPrefix) and sound zone triggers
    // (h_184a4683, FUN_001ca4d0: SoundZone, objPrefix): the HVK bodies named after the prefix, boxes in their own space
    struct AmbTrigger {
        std::string name, sound, zone;
        std::array<float, 4> rot{0, 0, 0, 1};   // the body's rotation (x, y, z, w) and position
        std::array<float, 3> pos{0, 0, 0}, lo{0, 0, 0}, hi{0, 0, 0};
        uint32_t handle = 0;
        bool active = false;
        bool settings = false;                   // (its sound's SPMD fade distances read)
        std::array<float, 6> ext{0, 0, 0, 0, 0, 0};
        float curve = 1;
    };
    std::vector<AmbTrigger> m_ambient;
    std::string m_zoneBefore;
    void loadAmbient(const ape::ApeLevel& level);
    void updateAmbient();
    void stopAmbient();
};

BentleyWorld& Current();
void SetViewHook(World::ViewHook hook);

// Registers the world actions with Hackpack's director.
void Actions_Install();
bool Actions_Run(game::Director& d, const ape::XmbNode& action);

} // namespace world
