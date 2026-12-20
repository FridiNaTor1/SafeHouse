#pragma once

#include "../disc.h"

namespace sly3 {

// Native exceptions that look up a particular object outside its script.
// The two discs do not have one common offset, even within a single world.
struct CampaignObjectIds
{
    int coffeehousePainting;  // v_apt_disguise, viewed through 140051 / 140057
    int boardingPath;         // h_ext_heist_rowboat, script 3282 [28]
    int rcHook;               // rc_chopper, sym4492
    int tankTurret;           // npc_tank, hook collision target
};

inline constexpr CampaignObjectIds usaCampaignObjects{148695, 94179, 88859, 92371};
inline constexpr CampaignObjectIds palCampaignObjects{148703, 94185, 88865, 92377};

inline const CampaignObjectIds& CampaignObjects()
{
    return g_disc.Region() == DISCREGION::Europe ? palCampaignObjects : usaCampaignObjects;
}

}  // namespace sly3
