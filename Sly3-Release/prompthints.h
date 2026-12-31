#pragma once

// The hints, goals and dialog lines of Sly 3 that name a button, by their USA text id (region.h IdTextUsa turns a
// European / Korean id into it). A hint often shows while its player is not in control yet (another character, the safe
// house, a talk with the pad locked), so with Advanced Input Mapping its keys come from the character it speaks about and
// not from the live player. A text that is not listed (the menus, the safe house, 1751 the lemonade, 2500 the sewer traps)
// takes the pad's own state (promptglyph.cpp PromptBinding). Basic mode needs none of this: a button is one binding.

#include "../platform/sly2_action_bindings.h"
#include "pcinput.h"

#include <iterator>

namespace sly3hint
{
using cane::sly2input::Action;

// Sly: Triangle the uppercut. Bentley: Square the chair's swing, Triangle the bomb (his special). Murray: Triangle the
// uppercut. Other (a vehicle, a possessed guard, a device, Carmelita, a label of the controls): each button's own action
// (legacyButtonAction).
// (each list ascending)
inline constexpr short c_aidSly[] = {
    222, 268, 270, 272, 274, 276, 278, 280, 282, 284, 292, 293, 688, 719, 731, 734, 738, 739, 740, 741, 744, 747, 751,
    755, 757, 761, 792, 801, 802, 804, 812, 813, 869, 915, 916, 923, 927, 929, 932, 934, 935, 938, 939, 949, 954, 958,
    964, 965, 973, 978, 983, 993, 997, 1007, 1230, 1293, 1314, 1598, 1641, 1643, 1649, 1720, 1721, 1722, 1723, 1724,
    1725, 2509, 2869, 3098, 3101, 3248, 3935, 4052, 4278, 5342, 5586, 5587};
inline constexpr short c_aidBentley[] = {
    294, 693, 694, 695, 700, 706, 708, 713, 715, 720, 726, 2118, 2390, 2801};
inline constexpr short c_aidMurray[] = {
    300, 872, 873, 874, 883, 886, 889, 897, 898, 901, 902, 910, 912, 913, 1029, 1030, 1031, 1032, 1034, 1845, 1856, 1860,
    1867, 2096, 2097, 2354};
inline constexpr short c_aidOther[] = {
    514, 529, 530, 541, 560, 566, 580, 584, 585, 590, 591, 596, 668, 669, 1092, 1672, 1973, 1976, 1977, 1978, 1991, 2006,
    2047, 2048, 2119, 2171, 2180, 2225, 2240, 2241, 2247, 2343, 2367, 2450, 2469, 2470, 2478, 3093, 3145, 3214, 3321,
    3343, 3386, 3388, 3438, 3439, 3502, 3513, 3514, 3515, 3667, 3692, 3725, 3798, 3876, 3878, 3959, 4202, 4204, 4205,
    4333, 4343, 4351, 4353, 4390, 4452, 4453, 4454, 4455, 4457, 4464, 4482, 4483, 4567, 4568, 5595, 5629, 5703, 5704,
    5705, 5706};

// The buttons with an action of their own in one hint.
struct HINTBUTTON { short id; char ch; Action action; };
inline constexpr HINTBUTTON c_ahintbutton[] = {
    {293, 'R', Action::Paraglider}, {2509, 'R', Action::Paraglider},
    // (Bentley's hover pack is the second jump press in the air, as Sly's double jump)
    {294, 'X', Action::DoubleJump}, {2801, 'X', Action::DoubleJump}, {929, 'X', Action::DoubleJump},
    {938, 'x', Action::DoubleJump},   // (its second Cross: StrPromptHintGlyphs)
    {954, 'O', Action::SlyPickpocket}, {973, 'O', Action::SlyPickpocket},
    {720, 'R', Action::BentleyDart}, {726, 'R', Action::BentleyDart}, {2118, 'R', Action::BentleyDart},
    {1007, 'R', Action::Photo}, {5342, 'R', Action::Photo},
    {872, 'S', Action::MurrayFlop}, {873, 'S', Action::MurrayFlop},
    {889, 'S', Action::CarryThrow}, {897, 'S', Action::CarryThrow}, {913, 'S', Action::CarryThrow},
    {3386, 'R', Action::TurretFire},  // (the ship's gun, class 0x44)
};

constexpr bool FListed(const short* pid, size_t c, int id)
{
    for (size_t i = 0; i < c; ++i)
        if (pid[i] == id) return true;
    return false;
}

// The action the hint's button is (glyph ch, PCACTION button) with Advanced Input Mapping; false: not a listed hint.
// *paction Count: the button has no action of its own there and keeps its basic binding.
constexpr bool FActionOfHint(int idUsa, char ch, int button, Action* paction)
{
    for (const HINTBUTTON& h : c_ahintbutton)
        if (h.id == idUsa && h.ch == ch) { *paction = h.action; return true; }
    *paction = cane::sly2input::legacyButtonAction(button);
    if (FListed(c_aidSly, std::size(c_aidSly), idUsa))
    {
        if (button == PCA_Triangle) *paction = Action::SlyUppercut;
        return true;
    }
    if (FListed(c_aidBentley, std::size(c_aidBentley), idUsa))
    {
        if (button == PCA_Square) *paction = Action::BentleySwing;
        if (button == PCA_Triangle) *paction = Action::BentleySpecial;
        return true;
    }
    if (FListed(c_aidMurray, std::size(c_aidMurray), idUsa))
    {
        if (button == PCA_Triangle) *paction = Action::MurrayUppercut;
        return true;
    }
    return FListed(c_aidOther, std::size(c_aidOther), idUsa);
}
}  // namespace sly3hint
