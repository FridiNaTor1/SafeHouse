// The shooting component's definition: see shooting.h.
#include "shooting.h"

#include "name_hash.h"

#include <algorithm>

namespace cane::sly4 {

void ShootingDef::Read(const ape::XmbNode& n) {
    *this = ShootingDef{};
    if (!n) return;
    auto str = [&](uint32_t key) {
        const char* s = n.GetString(key);
        return std::string(s ? s : "");
    };
    // (FUN_002c1340: the attack names in its order 5 .. 0xc; 0x0be3e3e6 / 0x17163228 / 0x6df00d33 are the super shot's)
    const uint32_t attacks[kModes]{0xc9d1d9cfu, 0xfb929cf6u, 0x898c95e2u, 0xbf170403u, 0x58dc194du, 0xb52544b8u};
    for (int i = 0; i < kModes; ++i) attack[i] = str(attacks[i]);
    muzzle = str(0xb510df00u);
    aimBone = str(0xc06d2016u);
    reticle = str(0x6350bdb4u);
    onExit = str(0x78727291u);
    // (FUN_002c1340's defaults and clamps; x 0.0174533 where it converts degrees)
    constexpr float kDeg = 0.017453292f;
    auto deg = [&](uint32_t key, float def) {
        float v = def;
        n.GetFloat(key, &v, def);
        return v * kDeg;
    };
    yawRate = deg(0x64c9baeau, 0.785398f), pitchRate = deg(0xa9fe7c7bu, 0.785398f);
    n.GetFloat(0xc039f34eu, &onTargetScale, 0.7f);
    {
        float a = 0.785398f, b = 0.785398f;
        n.GetFloat(0x2ec61337u, &a, a), n.GetFloat(0x2ec61249u, &b, b);
        a = std::clamp(a, -89.9f, 89.9f) * kDeg, b = std::clamp(b, -89.9f, 89.9f) * kDeg;
        pitchMin = std::min(a, b), pitchMax = std::max(a, b);
    }
    n.GetFloat(0x566b3a00u, &aimEnter, 0.1f);
    n.GetFloat(0xbfc64510u, &aimExit, 0.1f);
    n.GetFloat(0x6684969du, &camIn, -1.0f);
    n.GetFloat(0x6a0e54b6u, &camOut, -1.0f);
    // FUN_00253390 creates the weapon's Targeting component separately from the
    // character's. Its Visual channel uses twice h_5ebe4369 as the full cone.
    float targetingAngle = 60.0f;
    n.GetFloat(0x5ebe4369u, &targetingAngle, targetingAngle);
    targeting.angleDegrees = 2.0f * targetingAngle;
    targeting.radius = 100.0f;
    targeting.angleWeight = 0.9f;
    targeting.maxTargets = 10;
    aimTargetAngle = deg(0x6326647fu, 15.0f);
    assistRate = deg(0x184920d6u, 1.0f);
    assistAngle = deg(0x99da72e5u, 8.0f);
    n.GetBool(0x85f93e26u, &queueInShot, false);
    spread = std::clamp(deg(0x7b3b035bu, 5.0f), 0.0f, 90.0f * kDeg);
    n.GetFloat(0x8833485du, &chargeTime, 1.0f);
    static const uint32_t kEntry = 0x001eb6ceu;
    for (auto e = n.FirstChild(kEntry); e; e = e.NextSibling(kEntry)) {
        Projectile p;
        const char* t = e.GetString(ape::HashName("Type"));
        const char* d = e.GetString(0x161851f3u);   // ProjDefName
        const char* m = e.GetString(0xe3d1d420u);
        p.type = t ? t : "default";
        p.def = d ? d : "";
        p.muzzleScript = m ? m : "";
        e.GetFloat(0xc7a1516du, &p.rate, 60.0f);
        if (!p.def.empty()) projectiles.push_back(p);
    }
    valid = !projectiles.empty();
}

const ShootingDef::Projectile* ShootingDef::Find(const std::string& type) const {
    for (const Projectile& p : projectiles)
        if (p.type == type) return &p;
    return nullptr;
}

}  // namespace cane::sly4
