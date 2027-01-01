// The ability table: see abilities.h.
#include "abilities.h"

#include "progress.h"

#include "name_hash.h"

namespace cane::sly4::abilities {
namespace {

// (the EBOOT's table at 0x00ac9ab4, in its order: name, +0x00, +0x0c)
const Info kTable[kCount] = {
    {"Turn", true, false}, {"Walk", true, false}, {"Run", true, false}, {"Jump", true, false},
    {"Sprint", false, false}, {"DoubleJump", false, false}, {"TripleJump", false, false}, {"SuperJump", false, false},
    {"Glide", false, false}, {"Hover", false, true}, {"AirSprint", false, true}, {"CarrySprint", false, false},
    {"QuietSprint", false, false}, {"Sneak", false, false}, {"Skid", true, false}, {"Combat", true, false},
    {"CombatStrafe", true, false}, {"ClimbRail", false, false}, {"ClimbPoint", false, false}, {"ClimbPole", false, false},
    {"ClimbChain", false, false}, {"ClimbZipline", false, false}, {"ClimbSwing", false, false}, {"ClimbHang", false, false},
    {"ClimbGrind", false, false}, {"ClimbSpring", false, false}, {"ClimbSidle", false, false}, {"ClimbVehicle", false, false},
    {"ClimbStealth", false, false}, {"SuperRail", false, false}, {"SuperPoint", false, false}, {"SuperPole", false, false},
    {"SuperGrind", false, false}, {"SuperSpring", false, false}, {"SuperTrack", false, false}, {"SpringJump", false, false},
    {"ClimbAttack", false, false}, {"Detach", true, false}, {"EdgeGrab", false, false}, {"EdgePeer", false, false},
    {"LedgePerch", false, false}, {"CrawlView", false, false}, {"Crawl", false, false}, {"Disguise", false, false},
    {"Interact", false, false}, {"InteractTreasure", true, false}, {"Pickpocket", false, false},
    {"PickpocketMoving", false, false}, {"Carry", false, false}, {"CarryThrowAim", false, false},
    {"CarryThrow", false, false}, {"CarryShake", false, false}, {"CarrySlam", false, false}, {"LootyShake", false, false},
    {"Binocucom", false, false}, {"BinocShoot", false, false}, {"Cloak", false, true}, {"SlowTime", false, true},
    {"Archery", false, false}, {"BombPlant", false, false}, {"BombThrow", false, false}, {"BombTrigger", false, false},
    {"WallClimb", false, false}, {"WallLeap", false, false}, {"WallSlide", false, false}, {"WallPound", false, false},
    {"ShootAim", false, false}, {"SuperShot", false, true}, {"Ball", false, false}, {"AutoClimb", false, false},
    {"PlayDead", false, false}, {"Pounce", false, true}, {"Rewind", true, false}, {"CustomTakedown", false, false},
    {"LoudTakedown", false, false}, {"SprintTurbo1", false, true}, {"SprintTurbo2", false, true},
    {"SprintAttack1", false, true}, {"SprintAttack2", false, true}, {"SmokeBomb", false, true}, {"FlashBomb", false, true},
    {"SpireAttack", false, false}, {"GlideAttack", false, false}, {"HoverAttack", false, false},
    {"FastRecharge", false, false}, {"Roar", false, true}, {"ShootingAutoFire", false, false},
    {"ShootingChargeShot", false, false}, {"ShootingTripleShot", false, false}, {"ShootingUpgrade1", false, false},
    {"ShootingUpgrade2", false, false}, {"CombatUp1", false, false}, {"CombatUp2", false, false},
    {"CombatUp3", false, false}, {"CombatUp4", false, false}, {"CombatUp5", false, false}, {"CombatUp6", false, false},
    {"CombatUp7", false, false}, {"CombatUp8", false, false}, {"CombatUp9", false, false}, {"CombatUp10", false, false},
    {"CombatUp11", false, false}, {"CombatUp12", false, false}, {"CombatUp13", false, false},
    {"CombatUp14", false, false}, {"CombatUp15", false, false}, {"CombatUp16", false, false},
};

}  // namespace

const Info& Get(int index) { return kTable[index]; }

int Find(const std::string& name) {
    const uint32_t h = ape::HashName(name);
    for (int i = 0; i < kCount; ++i)
        if (ape::HashName(kTable[i].name) == h) return i;
    return -1;
}

Set FromDefinition(const ape::XmbNode& def) {
    Set s;
    ape::XmbNode a = def ? def.FirstChild("Abilities") : ape::XmbNode{};
    for (int i = 0; i < kCount; ++i) {
        bool on = kTable[i].always;
        if (a) a.GetBool(ape::HashName(kTable[i].name), &on, kTable[i].always);
        s[size_t(i)] = on;
    }
    return s;
}

Set ForPlayer(const ape::XmbNode& def) {
    Set s = FromDefinition(def);
    const char* type = def ? def.GetString("Type") : nullptr;
    if (!type || !progress::Ready()) return s;
    const uint32_t th = ape::HashName(type);
    for (const progress::UpgradeInfo& u : progress::Data().upgrades) {
        if (ape::HashName(u.type) != th || !progress::UpgradeOwned(u.id)) continue;
        if (const int i = Find(u.ability); i >= 0) s[size_t(i)] = true;
    }
    return s;
}

bool AnyPower(const Set& set) {
    for (int i = 0; i < kCount; ++i)
        if (set[size_t(i)] && kTable[i].power) return true;
    return false;
}

}  // namespace cane::sly4::abilities
