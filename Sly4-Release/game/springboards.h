#pragma once
// The springboards: every trampoline, awning, haystack, pillow pile, bouncy mushroom and catapult the players
// bounce off (the entity class "Springboard", 0x554fc0d9: Japan's CanopyTrampolineA / ClothTrampolineA / DrumTrampolineA
// ..., Arabia's tents and baskets, England's awnings, haystacks and ENCatapultA, IceAge's IAClothTrampolineA /
// MushroomBounceA / IACatapultA, the West's awnings and wagons ...). Ported from the EBOOT:
// - the definition (FUN_000ca038 -> FUN_001bd668, 0x150 bytes, vtable 0xb16510): LaunchVel h_7ddb32ea (+0x130) and
//   LaunchRot 0x7ddb2524 (+0x140, degrees), both inherited from a parent definition;
// - the instance record (FUN_001bddc0, 0x110 bytes, vtable 0xb16540; an <instances> entry of class Springboard):
//   LaunchRot (+0xf0) and LaunchVel (+0x100) defaulting to the definition's, h_e14281cc (+0x104, -1), the flags
//   h_7d0d427b / h_e019565d / h_846b9da2 (+0x108 / 0x109 / 0x10a, false; only the catapults set them);
// - the entity (vf 0x1c FUN_001bdae8, 0x1d0 bytes, vtable 0xb16558): LaunchRot +0x1b0, LaunchVel +0x1c0, h_e14281cc
//   +0x1c4, the flags +0x1c8 / 0x1c9 / 0x1ca;
// - its frame (vf 0x10 FUN_001be078): for every player whose character proxy stands (controller state 1) on the
//   springboard's first collision body: velocity = (the entity's frame x the LaunchRot quaternion)'s y row x LaunchVel
//   (no jump input is involved), the controller in the air (FUN_00261328 2), "Jump" from its start, the jump state
//   with the three flags (Player::Springboard), and the springboard's lifetime gets "entity" = the player and
//   "activate" (its <name>_Bounce clip, .Prop_Bounce, the rumble, the bounce impact particles). Only the players
//   (DAT_00f65ca0's slots, the split screen's too): the AI is never launched.
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "../../ape-common/world/world.h"
#include "xmbl.h"

namespace cane::sly4 {

class Player;

class Springboards {
public:
    static constexpr uint32_t kClass = 0x554fc0d9u;   // "Springboard" (FUN_000ca038's type switch)
    struct Host {
        world::World* world = nullptr;
        std::function<void(const std::string&)> trace;
        std::function<ape::XmbNode(const std::string& entity)> instanceRecord;   // its <instances> entry
    };
    void Load(Host host);
    void Clear() { m_params.clear(); }
    // one frame: the players (their Player and character entity) standing on a springboard are launched
    struct User {
        Player* player = nullptr;
        int entity = -1;
    };
    void Update(Player& collision, const std::vector<User>& users);

private:
    struct Params {
        float rot[3]{0, 0, 0};   // LaunchRot (degrees)
        float vel = 0;           // LaunchVel
        float settle = -1;       // h_e14281cc (no data sets it: FUN_004a2630's time for the jump state's +0x50, not ported)
        bool noControl = false, orientToVel = false, noAirMoves = false;
    };
    const Params& params(const world::Entity& e);
    Host m_host;
    std::map<std::string, Params> m_params;   // by entity name
};

}  // namespace cane::sly4
