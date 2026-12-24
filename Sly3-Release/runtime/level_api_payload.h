#pragma once
#include "host.h"
#include "../../tools/SlyForgeSDK/guest/include/sly/level.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace slyforge::commands::levelApi {
namespace api = ::sly::level;
using Patch = ::sly::terrain::Patch;

inline bool valid(const api::Descriptor& d) {
    if (d.version != 1 || !d.id || !d.zones || d.zones > api::MaxZones ||
        !d.spawns || d.spawns > api::MaxSpawns || d.portals > api::MaxPortals) return false;
    for (unsigned i=0; i<d.zones; ++i) {
        const auto& z=d.zone[i];
        if (!(std::abs(z.x)<=90000 && std::abs(z.y)<=90000 && std::abs(z.z)<=30000 &&
              z.cellSize>=150 && z.cellSize<=2000 && z.rgb<=0xffffff)) return false;
        for (unsigned j=0; j<i; ++j) {
            const auto& p=d.zone[j];
            if (p.x+api::Side*p.cellSize>z.x && p.y+api::Side*p.cellSize>z.y &&
                z.x+api::Side*z.cellSize>p.x && z.y+api::Side*z.cellSize>p.y) return false;
        }
    }
    for (unsigned i=0; i<d.spawns; ++i) {
        const auto& p=d.spawn[i];
        if (p.zone>=d.zones || !(std::abs(p.yaw)<=6.283186f)) return false;
        const auto& z=d.zone[p.zone];
        float limit=api::Side*z.cellSize-64.f;
        if (!(p.x>=64 && p.y>=64 && p.x<=limit && p.y<=limit)) return false;
    }
    for (unsigned i=0; i<d.portals; ++i) {
        const auto& p=d.portal[i];
        if (p.from>=d.spawns || p.to>=d.spawns || p.from==p.to ||
            !(p.radius>=40 && p.radius<=800)) return false;
    }
    return true;
}
inline bool valid(const Patch& p) {
    for (unsigned i=0; i<api::Cells; ++i)
        if (p.heights[i]<-200 || p.heights[i]>600 || p.rgb[i]>0xffffff) return false;
    return true;
}
inline unsigned cellIndex(const api::Zone& z, float x, float y) {
    return unsigned(y/z.cellSize)*api::Side+unsigned(x/z.cellSize);
}
}
