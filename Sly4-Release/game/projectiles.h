#pragma once
// The level's projectiles: the original's <projectile> entities (Entities.xmb; the definition parser
// FUN_000c4020, the spawn FUN_000ede30 "EntityCompWeapon_Proj_%i", the item update FUN_000ec5b8 and the projectile's
// FUN_000eb978) as one system for everything that fires them: Bentley's darts (the binocucom shoot, FUN_0013fe78),
// the shooting component (Carmelita's pistol, the Kid's revolver), the directors' <FireProjectile> (the smoke bombs)
// and <Blast>.
//
// A projectile is an entity of its definition (its geometry, its ScriptLifetime started in "spawn") flying from where
// it was fired at the definition's SpawnSpeed (or the shooter's speed), MaxSpeed at most, under the level's gravity
// (Havok.Default.Gravity) x GravityScalar. Its life: LifetimeMax seconds, then its lifetime's "destroy"; a hit (the
// level's solid bodies, or a target: the player's projectiles hit the actors, the others the player) applies its
// ImpactDamage / ReactType and goes to "destroy" too (the lifetimes' blasts, sounds, sparks). Sticky ones stay where
// they hit (Bentley's sleep darts in the guard). After "destroy" the entity goes when its lifetime has finished (the
// item's state 5 -> 6).
#include "player.h"

#include <functional>
#include <map>
#include <string>
#include <vector>

namespace world { class World; }

namespace cane::sly4 {

class Tuning;

class Projectiles {
public:
    struct Host {
        world::World* world = nullptr;
        const Tuning* tuning = nullptr;
        // the level's solid collision between a and b: the first hit's fraction and normal; false none
        std::function<bool(const float a[3], const float b[3], float* frac, float normal[3])> ray;
        // a player's projectile through the actors (a capsule from its last position: Actors::Hit): the targets hit
        std::function<int(const Player::HitVolume&)> hitActors;
        // another projectile through the player: true when it hit (Player::Damage; of its ReactType, the
        // SentryLights' "electric")
        std::function<bool(const float a[3], const float b[3], float damage, const std::string& reactType)> hitPlayer;
        // a reflectEnable projectile met by a reflecting player's attack (FUN_000f0e48): true when it turned
        // (vel: -v x the character's scale); body / turn: its colObjName's shape as it flies
        std::function<bool(const float a[3], const float b[3], const bphys::ConvexShape* body, const bphys::Quat& turn, float vel[3])> reflect;
        std::function<void(const std::string&)> trace;
        // a target's centre (the entity's vf 0x11c: its targeting point) while it can still be followed; false:
        // gone (FUN_000eb978 lets go of a target whose +0xac bit 18 is clear)
        std::function<bool(int entity, float out[3])> targetCentre;
        // the definition's colObjName shape (the projectile's rigid body); null: none
        std::function<const bphys::ConvexShape*(const std::string& colObjName)> shape;
    };
    void SetHost(Host h) { m_host = std::move(h); }
    void Clear();

    // a projectile definition's numbers (through its FROM chain)
    struct Def {
        std::string name;
        float speed = 0, maxSpeed = 0, gravityScalar = 1, lifetimeMax = 0, impactDamage = 0;
        uint16_t damageTypes = 0;
        bool sticky = false, trackTarget = false;
        bool reflect = false;   // reflectEnable (def +0x154 bit 26 -> the item's +0x174: FUN_000f0e48)
        // the homing (FUN_000c4020 -> FUN_000ef750 / FUN_000eb978): h_38d66ecb the turning radius (+0x114),
        // h_6c01b0dc the distance it stops steering inside (+0x118), h_7dead86b the angle off its heading past which it
        // lets go of the target (as the cosine, +0x11c; 360 or more: never), h_92a78501 (flag bit 19) no steering,
        // 0xdd16ac83 the speed keeping's gain (+0x128, 0 unless given)
        float turnRadius = 0, steerMinDistance = 0, keepCos = -2, speedGain = 0;
        bool noSteer = false;
        std::string colObjName;
        std::string reactType;
        bool valid = false;
    };
    const Def* Find(const std::string& def);

    // fires a projectile of the definition from pos along dir (normalised here); speed <= 0: its SpawnSpeed; fromPlayer:
    // it hits the actors (else the player); returns its entity id (-1: no such definition)
    // target: the entity it follows (FUN_000ede30's 8th argument: the shooter's lock-on, FUN_002cb098), -1 none
    int Fire(const std::string& def, const float pos[3], const float dir[3], float speed, bool fromPlayer, int target = -1);
    void Update(float dt);
    size_t Count() const { return m_shots.size(); }

private:
    struct Shot {
        int entity = -1;
        const Def* def = nullptr;
        float pos[3]{}, vel[3]{};
        float age = 0;
        int target = -1;
        float spawnSpeed = 0;   // ([0x9a]: what the speed keeping keeps)
        bool fromPlayer = true, destroyed = false, stuck = false;
        bool reflected = false;   // sent back by a character: its hits carry ReflectProj
        uint32_t id = 0;
    };
    void destroy(Shot& s, const char* why);
    void place(Shot& s);
    void steer(Shot& s, float dt);
    Host m_host;
    std::map<std::string, Def> m_defs;
    std::vector<Shot> m_shots;
    uint32_t m_serial = 0x40000000u;   // (the hit ids: apart from the attacks')
};

}  // namespace cane::sly4
