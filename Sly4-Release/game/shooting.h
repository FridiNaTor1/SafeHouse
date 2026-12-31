#pragma once
// The shooting component: the original's "shooting" component (h_1a119b63; its definition FUN_002c1340, the
// update FUN_002caa90: the weapon at +0x18 FUN_002cb8a0, the shot's clips FUN_002c3cd0, the aim's spine twist
// FUN_002ca150, the reticle FUN_002c96a8; the projectile fired by FUN_002cb098). Carmelita's shock pistol
// (CompShooting_CarmelitaFox) and the Kid's revolver use it.
//
// The ground state (FUN_001978f0) fills its request each frame: R1 (input action 0x19) pressed / held, L1 (0x11) pressed
// / held, the right stick. The weapon (FUN_002cb8a0): 0 idle -> 1 with a shot asked for; 1 fires (FUN_002cb098) and goes
// to 2; 2 waits 60 / the projectile entry's rate (h_c7a1516d: shots a minute) and goes back to 1 while a shot is still
// asked for, else 0. The shot: the entry's projectile (Type "default"; "upgrade1" with ShootingUpgrade1) from the muzzle
// locator (h_b510df00) along the aim: at the target (the lock-on), else the aim's direction (L1 held), else the
// character's facing; its SpawnSpeed; the entry's muzzle script (h_e3d1d420) on the character.
#include "xmbl.h"
#include "world/targeting.h"

#include <string>
#include <vector>

namespace cane::sly4 {

struct ShootingDef {
    // the shot's <attack> per mode (ground, ground aim, air, air aim, climb, climb aim)
    enum Mode { Ground, GroundAim, Air, AirAim, Climb, ClimbAim, kModes };
    std::string attack[kModes];
    std::string muzzle;           // h_b510df00 (locator_CFGunMuzzle)
    std::string aimBone;          // h_c06d2016 (Spine_2)
    std::string reticle;          // h_6350bdb4 (FX_CarmelitaReticle)
    std::string onExit;           // h_78727291 (the component's exit script)
    // the definition's numbers as FUN_002c1340 parses them and the component (FUN_00253390) copies them
    // (degrees in the data, radians here)
    float yawRate = 0, pitchRate = 0;  // h_64c9baea / h_a9fe7c7b (+0x70 / +0x74): the right stick's aim turn a second
    float onTargetScale = 0.7f;        // h_c039f34e (+0x78): the turn's scale while a target is locked
    float pitchMin = 0, pitchMax = 0;  // h_2ec61337 / h_2ec61249 (+0x7c / +0x80): the aim's pitch limits
    float aimEnter = 0.1f;             // h_566b3a00 (+0x84): L1 held this long enters the aim
    float aimExit = 0.1f;              // h_bfc64510 (+0x88): L1 let go this long leaves it
    float camIn = -1, camOut = -1;     // h_6684969d / h_6a0e54b6 (+0x8c / +0x90): the shoulder camera's blend in / out
    world::VisualTargeting targeting;  // FUN_00253390 creates CompTargeting_Shooting
    float aimTargetAngle = 0;          // h_6326647f (+0x94): normal aim camera-space angle
    float assistRate = 0;              // h_184920d6 (+0xa0): the aim turned towards the locked target a second
    float assistAngle = 0;             // h_99da72e5 (+0xa4): ... while it is within this angle (x 0.5, FUN_002c5e30)
    bool queueInShot = false;          // h_85f93e26 (+0xb8): a shot may be asked for while the last one's clips run
    float autoFireScale = 1.5f;        // (def +0xf8, the weapon's +0x20: no attribute sets it) AutoFire's rate x
    float spread = 0;                  // h_7b3b035b (def +0x12c, the weapon's +0x5c): the triple shot's side angle
    float chargeTime = 1.0f;           // h_8833485d (+0x14c): R1 held this long charges the charge shot
    struct Projectile {
        std::string type, def, muzzleScript;
        float rate = 60;           // h_c7a1516d: shots a minute
    };
    std::vector<Projectile> projectiles;
    bool valid = false;
    void Read(const ape::XmbNode& n);
    const Projectile* Find(const std::string& type) const;
};

}  // namespace cane::sly4
