#pragma once
// The characters' abilities: the EBOOT's ability table (0x00ac9ab4, 0x6b entries of 0x1c bytes: +0x00 on
// by default, +0x04 the name, +0x08 its name hash, +0x0c "uses power", +0x14 / +0x18 the prompts), a definition's
// <Abilities Name="0|1" .../> over those defaults (FUN_0011bd90: the definition's bit set at +0xa0) and the player's
// state per ability (the character entity's byte at +0x290 + index, FUN_001205fc: 0x80 has it, 0x40 blocked).
//
// The player's set (FUN_001205fc): the definition's, then the ThiefNet upgrades bought for the definition's Type
// (FUN_0049e4bc: Upgrades.xmb AbilityID), then the selectable powers kept in the profile (+0x128 Murray's punch,
// +0x12c Bentley's dart, h_c5e921c2 upgrades).
//
// The power (GameApp's player block at +0x1070: +0x64 the maximum, +0x68 the recharge, +0x6c the power, flag 0x40 =
// spent this frame): Game.Player.Power.Max 100; the recharge runs every frame unless something spent power in it
// (FUN_00465cd8; FastRecharge: Game.Player.Power.RechargeFast); the meter's power bar is power / max (FUN_0047bc0c ->
// FUN_00369680: the bar's and its background's u offset 0.5 + 0.5 x that, PowerMeter_Max when it fills) and it shows
// while the player has an ability that uses power, or is Murray with a punch power chosen (FUN_001229c8 ->
// FUN_0036dc6c).
#include <bitset>
#include <cstdint>
#include <string>

#include "xmbl.h"

namespace cane::sly4::abilities {

constexpr int kCount = 0x6b;
struct Info {
    const char* name;
    bool always;   // on unless the definition says otherwise (+0x00: Turn, Walk, Run, Jump, Skid, Combat ...)
    bool power;    // uses power (+0x0c: Hover, Cloak, SlowTime, SuperShot, Pounce, SmokeBomb, Roar ...)
};
const Info& Get(int index);
int Find(const std::string& name);   // -1: not an ability (case as the hash: the data spells some lowercase)
using Set = std::bitset<kCount>;
// the table's defaults, then the definition's <Abilities> child (its attributes by the abilities' name hashes)
Set FromDefinition(const ape::XmbNode& def);
// the player's set (FUN_001205fc): the definition's, then the abilities of the upgrades bought for the definition's
// Type (Upgrades.xmb Type / AbilityID; the debug menu's owned upgrades too)
Set ForPlayer(const ape::XmbNode& def);
// any ability in the set that uses power (FUN_001229c8's loop)
bool AnyPower(const Set& set);

}  // namespace cane::sly4::abilities
