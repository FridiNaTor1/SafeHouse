#pragma once

// The same regional template can be used by a mission, a mod, and the menu
// simultaneously. Only the exact live copy owned by the menu gets free flight
// and local damage feedback. The world serial guards against address reuse.
#include "game/sly3.h"
#include "pcloader.h"
#include "regionids.h"
#include "sw.h"
#include "cm.h"
#include "dance.h"
#include "frontend.h"
#include "skipcut.h"
#include <string_view>
#include <unordered_set>

namespace sly3::debugprops
{
inline constexpr int landWorld = 23;      // c_ext
inline constexpr int alternateLand = 24;  // c_intro

inline LO* pandaRocket(int record)
{
    return PloKeptFind(record, OidFromUsa(35210), S3CID(0x52));
}

// The option sets for the current job may otherwise skip the model group.
// Only the isolated source reader calls this, never the active level.
inline bool needsGroup(int world, std::string_view group)
{
    if (world == 15)
        return group == "FK$Xh_bullet_enemy" || group == "FK$Xh_raft" || group == "FK$Xh_biplane_hero_multi"
            || group == "FK$Xjt" || group == "FK$Xmurray"
            || group == "FK$Xrc_chopper_static_geom" || group == "FK$Xrc_chopper"
            || group == "FK$Xrock_throw_ammo" || group == "FK$Xtank_ammo"
            || group == "FK$Xh_tool_chest" || group == "FK$Xh_mug"
            || group == "FK$Xh_lamp_post" || group == "FK$Xcrate_small";
    if ((world == landWorld || world == alternateLand) &&
        (group.starts_with("FK$Xpanda_king_ammo_") || group == "FK$Xpanda_king_target")) return true;
    return world == landWorld && (group == "FK$Xc_rccar" || group == "FK$Xc_rccar_bullet"
        || group == "FK$Xthrow_rock"
        || group == "FK$Xc_fb_vase" || group == "FK$Xc_lamp_post" || group == "FK$Xc_banner"
        || group == "FK$Xc_powder_keg_cart" || group == "FK$Xc_boat");
}

// A film or a scripted scene has the player and the camera: nobody may be taken
// out of it, neither into a vehicle nor into another character. The cameras the
// scripts set (a camera object, their keys) have the priorities from 10 on; those
// of the players, their gadgets and vehicles are lower.
inline bool sceneRunning()
{
    return g_fMoviePlaying || FMoviesQueued() || FCutsceneActive() || FDanceActive() ||
           (g_cm.ccpr > 0 && g_cm.acpr[0].cpp >= 10);
}

struct Ride {
    uint32_t serial = 0;
    LO* vehicle = nullptr;
    LO* pilot = nullptr;
    const std::unordered_set<const ALO*>* crew = nullptr;
};
inline Ride ride;
inline bool owns(const LO* object)
{
    return object && object == ride.vehicle && g_psw && ride.serial == g_psw->serial;
}

// The original controllers retain internal state while their vehicles are removed.
void beginFlight(LO*);
void endFlight(LO*);
void beginRowing(LO*);
void endRowing(LO*);
inline bool drawsCrew(const ALO* part)
{
    return ride.crew && owns(ride.vehicle) && ride.vehicle->fInWorld && ride.crew->contains(part);
}
void beginDriving(LO*);
}
