#pragma once

#include "../game/sly3.h"
#include "../sw.h"
#ifdef SLY_RUNTIME_BEHAVIOR
#include "voyage.h"
#endif

namespace slyforge::crew {
// The trial carries only the native character's OID between worlds. Each
// destination has its own rig, physics and animation state for that OID.
inline constexpr int sly = 24, bentley = 25, murray = 26;

// Selection and actor lookup have different rules. Room scripts still
// manipulate dormant actors before the player can choose them.
inline constexpr bool member(int oid) { return oid >= sly && oid <= murray; }
#ifdef SLY_RUNTIME_BEHAVIOR
inline bool available(int oid) {
    return member(oid) && (!voyage::active() || voyage::crewAvailable(oid));
}

// Venice seats Bentley from the outset. Murray joins after the heist.
inline bool seated(int oid) { return oid == bentley || available(oid); }
#endif

inline LO* resolve(SW* world, int oid) {
    if (!world) return nullptr;
    int cid;
    switch (oid) {
    case sly: cid = sly3::CID_JT; break;
    case bentley: cid = sly3::CID_BENTLEY; break;
    case murray: cid = sly3::CID_MURRAY; break;
    default: return nullptr;
    }
    LO* player = nullptr;
    for (auto* object : AploOfOid(world, oid)) {
        // A proxy can have the same OID. Real crew begin as removed roots.
        if (!object || object->oid != oid || object->Cid() != cid) continue;
        if (player) return nullptr;
        player = object;
    }
    return player;
}

// Set only around a validated Open Seas transition into m_ext. The loader
// also serves the game, editor and background scenery readers.
inline thread_local bool loadMurrayAtPrologue = false;
inline thread_local bool arriveAtIsle = false;
} // namespace slyforge::crew
