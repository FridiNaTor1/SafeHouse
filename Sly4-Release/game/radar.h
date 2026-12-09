#pragma once
// The radar HUD at the bottom right (the HUD definition's <HUDRadar Name="Radar" h_2911aa63="STATIC_Radar" ...>):
// the original's HUDRadar (def FUN_0035d958 / FUN_0035d708, vtable 0xb1fad8; its frame FUN_00382308):
// - shown while the profile's Radar option is on (GameApp +0x1030 bit 25), RadarDeactivateTime (2 s) after the HUDs
//   that hide it are gone (the radar component's frame FUN_0029a978, its +0x8f8 countdown);
// - blips are copies of the definition's geometries on the disc (Static_RadarDisc), the world about the player turned
//   to the camera's heading: within WorldRadius scaled into the disc, beyond it at the rim:
//   * the players (GameApp +0x1280f0, every slot, the local player too): Static_RadarPlayer (h_5ccad404) turned to
//     their heading (FUN_00381ed0), in their character's colour;
//   * the radar component's waypoints (FUN_0029ecd4: the active goal's ShowMarker entities): STATIC_RadarBlipWaypoint
//     inside (up to 12), the edge arrow Static_RadarPlayer (h_2d45a764) at the rim turned to them (up to 12), in the
//     waypoint's colour or the character's;
//   * the enemies within WorldRadius (the AI list DAT_01013b34, not dead, not waypoints, up to 12): Static_RadarBlip in
//     EnemyColor, faded by the height difference;
//   * the hideout door (h_66ddb9c0 STATIC_RadarBlipHideout at the instance Spawn_SafeHouse, 0x4c3087af, in the
//     Safehouse colour; inside WorldRadius scaled, beyond it at the rim, unturned);
//   * bottles / the safe (BottleColor / SafeColor, only with the BinocucomBottleVisible ability): not ported.
#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "../../ape-common/world/world.h"

namespace cane::sly4 {

class RadarHud {
public:
    // the level's HUDRadar definition (after the HUDs are loaded); false when the level has none
    bool Load();
    void Clear() { *this = RadarHud{}; }
    struct Frame {
        bool allowed = false;      // the option on, the player in control, no HUD that hides it up
        world::Vec3 player{};      // the player's position
        world::Vec3 camForward{};  // the camera's view direction
        world::Vec3 playerForward{0, 0, 1};   // the player's facing (its arrow at the centre)
        uint8_t playerColour[4]{255, 255, 255, 255};
        std::vector<world::Vec3> waypoints;
        uint8_t waypointColour[4]{255, 255, 255, 255};   // (the character's colour)
        std::vector<std::array<float, 3>> foes;
        // the Safehouse blip (h_66ddb9c0, STATIC_RadarBlipHideout) at Spawn_SafeHouse
        bool hideout = false;
        world::Vec3 hideoutPos{};
        uint8_t hideoutColour[4]{255, 255, 255, 255};
    };
    void Update(float dt, const Frame& f);
    bool Shown() const { return m_shown; }

private:
    void hideCopies(const char* prefix, int from, int to, const std::string& geom);

    bool m_loaded = false, m_shown = false;
    float m_wait = 0;           // RadarDeactivateTime countdown before it is shown again
    float m_deactivate = 2;
    std::string m_disc, m_waypoint, m_edge, m_enemy, m_player, m_hideout;
    float m_displayRadius = 0.9f, m_worldRadius = 35;
    float m_enemyColour[4]{1, 0, 0, 1};
    int m_wpShown = 0, m_edgeShown = 0, m_foeShown = 0;
};

}  // namespace cane::sly4
