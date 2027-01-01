#pragma once

// A visual adjustment to a level decoration is never an edit to the underlying
// LO, its transforms, collision or activation. The draw pass takes a copy of
// the matrix before dispatching its placement workers.
#include "game/sly3.h"
#include "sw.h"
#include <cmath>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace sly3::debugprops {
struct Nearby {
    ALO* prop;
    int oid, distance;
    bool changed;
    const char* name;
    uint64_t generation;
};

namespace scenery {
struct Pose {
    uint64_t generation = 0;
    glm::vec3 center{};
    glm::mat4 delta{1.f};
};
struct State {
    uint32_t serial = 0;
    ALO* editing = nullptr;
    Pose start, draft;
    std::unordered_map<const ALO*, Pose> saved;
    std::vector<Nearby> rows;
    bool cached = false;
};
inline State state;

// Named non-streamed set dressing only. Many apparently decorative groups
// (e.g. laundry and banners) own triggers or breakable parts.
inline const char* label(const WE& group)
{
    if (group.x60 || group.x5C) return nullptr;
    const std::string_view name(group.achName, strnlen(group.achName, sizeof group.achName));
    if (name == "FK$Xv_clock") return "Clock";
    if (name == "FK$Xv_fan_ceiling") return "Ceiling fan";
    if (name == "FK$Xh_lp_windmill" || name == "FK$Xh_windmill_hotel") return "Windmill";
    if (name == "FK$Xo_light_siren" || name == "FK$Xh_light_siren") return "Beacon";
    return nullptr;
}

inline bool safe(const ALO* p)
{
    return p && p->Cid() == CID_ALO && p->nAdd && p->fInWorld && !p->fRemoved &&
        !p->fRemoveAtStart && !p->paloParent && !p->fMission && !p->fSpareNs &&
        !p->pframe && !p->psidebag && p->iframe < 0 && p->aploOwned.empty() &&
        p->aploChild.empty() && p->asoe.empty() && !p->fHasState &&
        p->pglobset && !p->pglobset->fNoDraw && !p->pglobset->aglob.empty() &&
        !p->axf.empty() && !p->dgFade;
}

inline glm::vec3 pivot(const ALO* p)
{
    const auto* xf = p->apxfRef[2] ? p->apxfRef[2] : p->axf.front().get();
    return glm::vec3(xf->matWorld * glm::vec4(p->pglobset->posCenter, 1.f));
}

inline bool drawDelta(const ALO* p, glm::mat4* out)
{
    if ((!state.editing && state.saved.empty()) || !p || !g_psw || state.serial != g_psw->serial) return false;
    const Pose* pose;
    if (state.editing == p) pose = &state.draft;
    else {
        const auto it = state.saved.find(p);
        if (it == state.saved.end()) return false;
        pose = &it->second;
    }
    if (p->nAdd != pose->generation || !safe(p) || pose->delta == glm::mat4(1.f)) return false;
    *out = pose->delta;
    return true;
}
} // namespace scenery
} // namespace sly3::debugprops
