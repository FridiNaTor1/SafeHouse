#pragma once

// Synthetic, opt-in measurement scene shared with scripts/sly3 and the web
// lighting reference. No registry writes, game data or sampled scene colours.
#include "shader_light_grid.h"

namespace slyforge::packs::lightgrid {

struct Fixture {
    std::array<Source, MaxLights> sources{};
    unsigned count{};
    glm::vec3 eye{0.f, 0.f, 1200.f};
    glm::mat4 worldToClip{1.f};
};

// The flat receiver has N=(0,0,1), depth=0.5 and position
// ((uv.x-.5)*1600, (uv.y-.5)*900, 0) cm. Indices are 1-based. Omitting
// one light does not move or renumber the rest. Use a fresh view per capture.
inline Fixture fixture(unsigned count, bool overlap = false, unsigned omittedId = 0) {
    Fixture result;
    result.worldToClip[0][0] = 1.f / 800.f;
    result.worldToClip[1][1] = 1.f / 450.f;
    result.worldToClip[2][2] = 1.f / 2400.f;
    result.worldToClip[3][2] = .5f;
    const glm::vec3 colours[] = {
        {1.f, .42f, .18f}, {.24f, .64f, 1.f}, {.28f, 1.f, .46f}, {.89f, .32f, 1.f}
    };
    for (unsigned j = 0; j < std::min(count, MaxLights); ++j) {
        if (j + 1 == omittedId) continue;
        const float x = float(j % 16) - 7.5f, y = float(j / 16) - 3.5f;
        const auto position = overlap ? glm::vec3(x * 2.f, y * 2.f, 50.f) : glm::vec3(x * 100.f, y * 100.f, 20.f);
        result.sources[result.count++] = {j + 1, position, overlap ? 240.f : 42.f, colours[j % 4],
                                          overlap ? .0075f : .65f};
    }
    return result;
}
} // namespace slyforge::packs::lightgrid
