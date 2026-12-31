#pragma once
#include <glm/glm.hpp>
#include <array>
#include <cstdlib>
#include "shader_studio_motion.h"
struct SCENEGLOBSET;

namespace slyforge::packs::projection {
// Allocation and replay must agree on the one shared coverage target.
// Diagnostic overrides are opt-outs. These paths only run for an enhanced
// sky on a single-sample surface whose depth and actor ownership are known.
struct SkyCoverage {
    bool stars, particles;
};
inline const SkyCoverage& skyCoverage() {
    static const SkyCoverage options=[] {
        const auto enabled=[](const char* name) {
            const char* value=std::getenv(name);
            return !value || (value[0]=='1' && !value[1]);
        };
        return SkyCoverage{enabled("SLYFORGE_SKY_STARS"),enabled("SLYFORGE_SKY_PARTICLES")};
    }();
    return options;
}
// Only the game's single main view arms this one-shot handoff. Shadow maps,
// insets, thumbnails, editor cameras and multiview passes never participate.
struct SkyCapture {
    unsigned target{}, actors{}, draws{}, foreign{};
    unsigned layers{}, layerRuns{}, layerDraws{};
    unsigned stars{}, starRuns{}, starDraws{};
    unsigned rainDraws{};
    glm::vec3 clear{0.f};
    bool copied{};
};
struct MainView {
    // These identities exist only until Effect::draw consumes this view.
    SkyCapture sky;
    motion::Tracker* objectMotion{}; // single-use, main view only
    std::array<const SCENEGLOBSET*,64> domes{};
    void addSky(const SCENEGLOBSET* g) {
        if(sky.actors<domes.size()) domes[sky.actors++]=g;
    }
    bool ownsSky(const SCENEGLOBSET* g) const {
        for(unsigned i=0;i<sky.actors;++i) if(domes[i]==g) return true;
        return false;
    }
    bool armed{},valid{};
    glm::vec2 shift{0.f};
    glm::mat4 projection{1.f};
};
inline thread_local MainView mainView;
inline void apply(glm::mat4& matrix) {
    auto& view=mainView;
    if(!view.armed) return;
    view.armed=false;
    for(int col=0;col<4;++col) {
        matrix[col].x+=view.shift.x*matrix[col].w;
        matrix[col].y+=view.shift.y*matrix[col].w;
    }
    view.projection=matrix;
    view.valid=true;
}
} // namespace slyforge::packs::projection
