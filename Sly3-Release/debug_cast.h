#pragma once

#include "game/sly3.h"
#include <array>
#include <cstdint>
#include <string>
#include <vector>

struct SW;
struct LO;

namespace debugcast
{
struct Entry
{
    int index;
    const char* name;
    std::string value;
    std::string description;
    LO* preview;    // read-only, scoped to this frame
    bool enabled;
};

std::vector<Entry> list(SW* world);
void requestPreview(SW* world, int index); // game-thread update, also while paused
std::string select(SW* world, int index);
std::string step(SW* world, bool debugEnabled);

namespace detail
{
// The complete, non-streaming groups on the player's own disc. Same identifiers
// in both editions. The diver is a first-person controller, not a land actor.
struct Role
{
    int cid, oid;
    const char *name, *group, *action;
};
inline constexpr Role roles[] = {
    {sly3::CID_JT,        24, "Sly Cooper",    "FK$Xjt",          "Cane and stealth"},
    {sly3::CID_BENTLEY,   25, "Bentley",       "FK$Xbentley",     "Darts and gadgets"},
    {sly3::CID_MURRAY,    26, "Murray",        "FK$Xmurray",      "Punch and throw"},
    {sly3::CID_GURU,      29, "The Guru",      "FK$Xshaman",      "Possess guards"},
    {sly3::CID_PANDA_KING,30, "Panda King",    "FK$Xpanda_king",  "Fireworks"},
    {sly3::CID_PENELOPE,  31, "Penelope",      "FK$Xpenelope",    "On foot"},
    {sly3::CID_CARMELITA, 28, "Carmelita Fox", "FK$Xcarmelita",   "Shock pistol"},
    {0x57,             27666, "Dimitri",       "FK$Xdmitri_swimmer", "First-person diving"},
};
inline thread_local const SW* sourceBeingRead = nullptr;
inline thread_local const LO* startingPlayer = nullptr;
inline thread_local const LO* importedPanda = nullptr;
inline thread_local uint32_t pandaSerial = 0;
inline thread_local std::array<LO*, 4> pandaMarkers{};
// JOBRIDE3 returns the pad outside the scoped debug handoff. That return
// must not select the borrowed Guru as the next campaign player.
inline thread_local const LO* borrowedGuru = nullptr;
inline thread_local uint32_t guruSerial = 0;
}
}
