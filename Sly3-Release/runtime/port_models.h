#pragma once

#include "world_tile.h"
#include "../rigid_mod_model.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace slyforge::commands::atlasApi::harbour {
// Immutable CPU resources. Scenes own their transformed vertex buffers and
// retain this shared kit until after their private GPU arenas are released.
struct Models {
    std::array<std::shared_ptr<const sly3::MODRIGIDMODEL>,sly::atlas::Beacon+2> entries{};
    static constexpr unsigned Ramp=sly::atlas::Beacon+1;
    unsigned rampSectionCm{},wetBandCm{},tint{0xffffff};
    // Both spans have the same across axis. Measure board spacing normal
    // to the plank edge, including the slope, even on a skewed approach.
    unsigned modules(glm::vec3 run,glm::vec3 across) const {
        if (!rampSectionCm) return 1;
        const auto axis=glm::normalize(across);
        const float length=glm::length(run-axis*glm::dot(axis,run));
        if (!std::isfinite(length)) return 1;
        unsigned vertices=0;
        for(const auto& part:entries[Ramp]->geometry->aglob) vertices+=unsigned(part.avtx.size());
        const unsigned limit=std::clamp(30000u/std::max(vertices,1u),1u,20u);
        return unsigned(std::clamp(std::round(length/rampSectionCm),1.f,float(limit)));
    }
    // BuildPackageModel presents GLB (X,Y,Z) as native (Z,X,Y) in cm.
    // Flatten submeshes in one glob per placement, retaining each material.
    void emit(unsigned slot,GLOB& target,const glm::mat3& basis,glm::vec3 origin,unsigned copies=1) const {
        const auto& source=*entries[slot]->geometry;
        const auto normals=glm::transpose(glm::inverse(basis));
        const bool flip=glm::determinant(basis)<0;
        for(const auto& part:source.aglob) {
            const uint32_t first=uint32_t(target.avtx.size());
            for(unsigned k=0;k<copies;++k) for(auto vertex:part.avtx) {
                auto local=vertex.pos*.01f;
                // Repeat complete UV islands, never scale an atlas UV into
                // the next material. Adjacent +Z/-Z edges coincide exactly.
                local.x=(local.x+.5f+float(k))/float(copies)-.5f;
                vertex.pos=origin+basis*local;
                const auto n=normals*vertex.normal;
                vertex.normal=glm::dot(n,n)>1e-14f ? glm::normalize(n) : glm::vec3(0,0,1);
                // Static harbour meshes use the same baked lighting path as
                // the streamed scenery. Preserve the GLB albedo and tint.
                const float sun=.75f+.25f*std::clamp(glm::dot(vertex.normal,glm::vec3(.32f,-.41f,.84f)),0.f,1.f);
                const float wet=(wetBandCm && slot!=Ramp && origin.z<=0.f) ?
                    1.f-std::clamp(vertex.pos.z/float(wetBandCm),0.f,1.f) : 0.f;
                uint32_t lit=0x80000000u;
                for(int s=0;s<24;s+=8) {
                    const float light=float((tint>>(16-s))&255)/255.f;
                    const float water=1.f-wet*(s==0?.39f:s==8?.30f:.23f);
                    lit|=uint32_t(sun*light*water*float((vertex.rgbaA>>s)&255))<<s;
                }
                vertex.rgbaA=lit;
                vertex.rgbaB=0x80000000u;
                vertex.fUnbaked=0;
                target.sRadius=std::max(target.sRadius,glm::distance(vertex.pos,target.posCenter));
                target.avtx.push_back(vertex);
            }
            // Keep a single draw range per material, independent of length.
            for(auto surface:part.asubglob) {
                const auto start=surface.firstIndex;
                surface.firstIndex=uint32_t(target.aindex.size());
                for(unsigned k=0;k<copies;++k) {
                    const auto base=first+uint32_t(k*part.avtx.size());
                    for(size_t j=start;j+2<start+surface.indexCount;j+=3) {
                        target.aindex.push_back(base+part.aindex[j]);
                        target.aindex.push_back(base+part.aindex[j+(flip?2:1)]);
                        target.aindex.push_back(base+part.aindex[j+(flip?1:2)]);
                    }
                }
                surface.indexCount*=copies;
                surface.ivtxFirst+=first;
                surface.cvtx*=copies;
                target.asubglob.push_back(surface);
            }
        }
    }
};
}
