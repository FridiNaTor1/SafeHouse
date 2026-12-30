// Standalone C++17 CPU regression. Link Sly3-Release/light.cpp and include
// Libraries/include. Uses the real world registry and no graphics context.
#include "../../Sly3-Release/shader_light_fixture.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>

using namespace slyforge::packs::lightgrid;
#define CHECK(expression) do { if (!(expression)) { \
    std::fprintf(stderr, "light grid line %d: %s\n", __LINE__, #expression); std::exit(1); } } while (0)

namespace {
bool member(const Grid& grid, unsigned tile, unsigned i) {
    return (grid.block.tiles[tile][i / 32] & (uint32_t(1) << (i % 32))) != 0;
}

void verify(const Grid& grid) {
    const auto& s = grid.stats;
    CHECK(s.collected == s.invalid + s.eligible);
    CHECK(s.eligible == s.culled + s.overflow + s.submitted);
    CHECK(s.submitted <= s.capacity && s.capacity <= MaxLights && s.shadowed == 0);
    CHECK(grid.block.header == glm::vec4(s.submitted, s.capacity, s.overflow, Version));
    unsigned occupied = 0, peak = 0, refs = 0;
    for (unsigned tile = 0; tile < TileCount; ++tile) {
        unsigned n = 0;
        for (unsigned i = 0; i < MaxLights; ++i) {
            if (!member(grid, tile, i)) continue;
            CHECK(i < s.submitted);
            ++n;
        }
        CHECK(grid.occupancy[tile] == n);
        if (n) ++occupied;
        refs += n;
        peak = std::max(peak, n);
    }
    CHECK(occupied == s.occupiedTiles && peak == s.maxTile && refs == s.references);
    for (unsigned i = 0; i < MaxLights; ++i) {
        if (i < s.submitted) {
            CHECK(grid.ids[i] && (!i || grid.ids[i - 1] < grid.ids[i]));
        } else {
            CHECK(grid.ids[i] == 0);
            CHECK(grid.block.data[2 * i] == glm::vec4(0.f));
            CHECK(grid.block.data[2 * i + 1] == glm::vec4(0.f));
        }
    }
}

unsigned tileAt(const glm::vec2& uv) {
    const auto index = [](float t, unsigned count) {
        return std::min(count - 1, unsigned(std::clamp(t, 0.f, 1.f) * count));
    };
    return index(uv.y, Rows) * Columns + index(uv.x, Columns);
}

// Mirrors the host's float evaluation of the masked block, before any
// transfer function, gain from scene colour, exposure or blending.
glm::vec3 evaluate(const Grid& grid, unsigned tile, const glm::vec3& surface,
                   const glm::vec3& normal = {0, 0, 1}) {
    glm::vec3 result(0.f);
    for (unsigned i = 0; i < grid.stats.submitted; ++i) {
        if (!member(grid, tile, i)) continue;
        const auto& p = grid.block.data[2 * i];
        const auto& c = grid.block.data[2 * i + 1];
        const auto v = glm::vec3(p) - surface;
        const float d2 = glm::dot(v, v);
        if (d2 <= 1.e-8f || d2 >= p.w * p.w) continue;
        const float diffuse = std::max(0.f, glm::dot(normal, v) / std::sqrt(d2));
        const float attenuation = 1.f - d2 / (p.w * p.w);
        result += glm::vec3(c) * c.w * diffuse * attenuation * attenuation;
    }
    return result;
}

glm::vec3 evaluatePlane(const Grid& grid, float x, float y) {
    return evaluate(grid, tileAt({x / 1600.f + .5f, y / 900.f + .5f}), {x, y, 0.f});
}

// Independently evaluate every input in double precision, without masks.
glm::dvec3 reference(const Fixture& f, double x, double y) {
    glm::dvec3 sum(0.);
    for (unsigned i = 0; i < f.count; ++i) {
        const auto& s = f.sources[i];
        const double dx = s.position.x - x, dy = s.position.y - y, dz = s.position.z;
        const double distance = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (distance <= .0001 || distance >= s.radius) continue;
        const double falloff = 1. - std::pow(distance / s.radius, 2.);
        sum += glm::dvec3(s.linearRGB) * (s.power * std::max(0., dz / distance) * falloff * falloff);
    }
    return sum;
}

Grid collect(const Fixture& f, unsigned cap) {
    Grid grid;
    grid.update(f.worldToClip, f.eye, cap, 0.f, f.sources.data(), f.count);
    verify(grid);
    return grid;
}

void pools() {
    double worstError = 0.;
    for (bool overlap : {false, true}) {
        for (unsigned count : {0u, 1u, 8u, 9u, 16u, 32u, 63u, 64u, 65u, 128u}) {
            const Fixture f = fixture(count, overlap);
            const Grid full = collect(f, 128);
            CHECK(full.stats.eligible == count && full.stats.submitted == count);
            CHECK(full.stats.maxTile == (overlap ? count : (count > 16 ? 2u : count ? 1u : 0u)));
            for (unsigned cap : {0u, 8u, 16u, 32u, 64u, 128u, 256u}) {
                const Grid g = collect(f, cap);
                CHECK(g.stats.submitted == std::min(cap, count));
                CHECK(g.stats.overflow == count - g.stats.submitted);
                CHECK(g.stats.requested == cap && g.stats.capacity == std::min(cap, MaxLights));
                if (overlap) CHECK(g.stats.maxTile == g.stats.submitted);
            }
            // Sample pool centres, edges and adjacent empty space.
            for (int y = -450; y <= 450; y += 10)
                for (int x = -800; x <= 800; x += 10) {
                    const auto error = glm::dvec3(evaluatePlane(full, float(x), float(y))) - reference(f, x, y);
                    worstError = std::max(worstError, glm::length(error));
                }
            CHECK(worstError < 2.e-6);
        }
    }
    std::printf("separated / overlap, 0..128 lights, maximum linear error %.9g\n", worstError);
}

void toggles() {
    const auto all = fixture(64);
    const auto on = collect(all, 64);
    for (unsigned id : {9u, 64u}) {
        const auto off = collect(fixture(64, false, id), 64);
        CHECK(off.stats.submitted == 63);
        for (unsigned i = 0; i < 16; ++i) CHECK(on.block.data[i] == off.block.data[i]);
        const auto& s = all.sources[id - 1];
        const float x = s.position.x, y = s.position.y;
        const auto delta = evaluatePlane(on, x, y) - evaluatePlane(off, x, y);
        CHECK(glm::length(delta) > .35f);
        CHECK(glm::length(glm::dvec3(delta) - reference(all, x, y)) < 1.e-6);
        for (int j = -50; j <= 50; ++j)
            for (int k = -50; k <= 50; ++k) {
                const auto d = evaluatePlane(on, x + j, y + k) - evaluatePlane(off, x + j, y + k);
                if (j * j + k * k + 400 >= 42 * 42) CHECK(d == glm::vec3(0.f));
                else CHECK(glm::length(d) > 0.f);
            }
        std::printf("lamp %u centre linear delta %.8f %.8f %.8f, outside unchanged\n", id, delta.x, delta.y, delta.z);
    }
}

glm::mat4 perspective(float aspect = 1.f) {
    glm::mat4 m(0.f);
    m[0][0] = 1.f / aspect;
    m[1][1] = 1.f;
    m[2][3] = -1.f;
    m[3][2] = 10.f; // same reversed-Z infinite far convention as CAMERA
    return m;
}

void camera() {
    Grid g;
    Source lamps[] = {
        {1, {0, 0, -6}, 6, {1, 1, 1}},     // intersects near
        {2, {0, 0,  3}, 16, {1, 1, 1}},    // behind, reaches past near
        {3, {0, 0, 40}, 2, {1, 1, 1}},     // wholly behind
        {4, {0, 0,  0}, 100, {1, 1, 1}},   // eye inside
        {5, {112, 0, -100}, 20, {1, 1, 1}},// centre beyond right edge
        {6, {160, 0, -100}, 20, {1, 1, 1}},// outside
        {7, {0, 0, -1.e7f}, 10, {1, 1, 1}} // no finite far cutoff
    };
    g.update(perspective(), glm::vec3(0), 64, .016f, lamps, std::size(lamps));
    CHECK(g.stats.collected == 7 && g.stats.culled == 2 && g.stats.submitted == 5);
    CHECK(g.ids[0] == 1 && g.ids[1] == 2 && g.ids[2] == 4 && g.ids[3] == 5 && g.ids[4] == 7);
    CHECK(member(g, tileAt({.999f, .5f}), 3));
    CHECK(!member(g, tileAt({.001f, .5f}), 3));
    CHECK(evaluate(g, tileAt({.995f, .5f}), {99, 0, -100}, {1, 0, 0}).x > 0.f);
    for (unsigned t = 0; t < TileCount; ++t) CHECK(member(g, t, 2));
    verify(g);

    auto turn = perspective();
    turn[2][3] = 1.f;
    g.update(turn, glm::vec3(0), 64, .016f, lamps, std::size(lamps));
    CHECK(g.stats.submitted == 3 && g.ids[0] == 2 && g.ids[1] == 3 && g.ids[2] == 4);
    verify(g);

    // Every visible point inside a sphere must be included by its tile,
    // including points on boundaries during a slow pan and emitter motion.
    for (float aspect : {1.f, 16.f / 9.f, 9.f / 16.f}) {
        for (int frame = -100; frame <= 100; ++frame) {
            const float dx = frame * 1.5f;
            auto vp = perspective(aspect);
            vp[3][0] = -dx / aspect;
            Source moving{1, {dx * .25f, float(frame) * .8f, -100.f}, 40.f, {1, 1, 1}};
            g.update(vp, {dx, 0, 0}, 64, .016f, &moving, 1);
            for (int j = -36; j <= 36; j += 3)
                for (int k = -36; k <= 36; k += 3) {
                    glm::vec3 p = moving.position + glm::vec3(j, k, -10);
                    if (glm::distance(p, moving.position) >= moving.radius) continue;
                    const auto clip = vp * glm::vec4(p, 1.f);
                    const auto uv = glm::vec2(clip) * (.5f / clip.w) + .5f;
                    if (uv.x < 0.f || uv.x > 1.f || uv.y < 0.f || uv.y > 1.f) continue;
                    CHECK(g.stats.submitted == 1 && member(g, tileAt(uv), 0));
                }
        }
    }
    g.update(perspective(), glm::vec3(0), 64, .016f, nullptr, 0);
    verify(g);
    CHECK(g.stats.submitted == 0);
}

void invalidInputs() {
    Grid g;
    const auto f = fixture(1);
    const auto inf = std::numeric_limits<float>::infinity(), nan = std::numeric_limits<float>::quiet_NaN();
    const Source broken[] = {
        {1, {0, 0, 20}, -1, {1, 1, 1}}, {2, {0, 0, 20}, 0, {1, 1, 1}},
        {3, {0, 0, 20}, inf, {1, 1, 1}}, {4, {0, 0, 20}, nan, {1, 1, 1}},
        {5, {nan, 0, 20}, 10, {1, 1, 1}}, {6, {0, 0, 20}, 10, {1, nan, 1}},
        {7, {0, 0, 20}, 10, {0, 0, 0}}, {8, {0, 0, 20}, 10, {1, 1, 1}, inf}
    };
    g.update(f.worldToClip, f.eye, 16, .01f, broken, std::size(broken));
    verify(g);
    CHECK(g.stats.invalid == std::size(broken));
    for (auto m : {glm::mat4(0.f), glm::mat4(nan)}) {
        g.update(m, f.eye, 16, .01f, f.sources.data(), 1);
        CHECK(g.stats.invalidView && !g.stats.submitted);
        verify(g);
    }
    g.update(f.worldToClip, {0, 0, inf}, 16, .01f, f.sources.data(), 1);
    CHECK(g.stats.invalidView && !g.stats.submitted);
}

void ranking() {
    auto f = fixture(65, true);
    for (unsigned i = 0; i < f.count; ++i) {
        f.sources[i].position = {0, 0, 20};
        f.sources[i].power = 1.f;
    }
    std::reverse(f.sources.begin(), f.sources.begin() + f.count);
    Grid g = collect(f, 64);
    CHECK(g.ids[0] == 1 && g.ids[63] == 64 && g.stats.maxTile == 64);
    auto step = [&](float power, unsigned cap = 64) {
        f.sources[0].power = power;
        g.update(f.worldToClip, f.eye, cap, .03f, f.sources.data(), f.count);
        verify(g);
    };
    step(1.1f);
    CHECK(g.ids[63] == 64 && g.block.data[127].w == 1.f);
    step(1.25f);
    CHECK(g.ids[63] == 64 && g.block.data[127].w == .75f);
    step(1.1f);
    CHECK(g.ids[63] == 64 && g.block.data[127].w == 1.f);
    for (int i = 0; i < 8; ++i) {
        step(1.25f);
        CHECK(g.ids[63] == (i < 3 ? 64 : 65));
        const float expected = i < 3 ? 1.f - .25f * (i + 1) : 1.25f * .25f * (i - 3);
        CHECK(std::abs(g.block.data[127].w - expected) < 1.e-6f);
    }
    step(1.25f, 16);
    CHECK(g.stats.submitted == 16 && g.ids[15] == 65 && g.stats.overflow == 49);
    step(1.25f, 128);
    CHECK(g.stats.submitted == 65 && g.stats.overflow == 0 && g.stats.maxTile == 65);
    g.reset();
    CHECK(g.block.header == glm::vec4(0.f) && g.stats.submitted == 0);
}

// Both legacy arrays are bounded at 256. Feed the original registration API
// to prove the new view sees late, context-only and coincident emitters once.
void world() {
    const auto f = fixture(1);
    Grid grid;
    ResetWorldLights();
    const auto generation = WorldLightsGeneration();
    int identity[300]{};
    LIGHTREC rec{};
    rec.kind = 1;
    rec.angularOffset = .18f;
    rec.angularScale = -.41f;
    rec.distanceOffset = 1.25f;
    rec.distanceScale = -.0125f;
    rec.dirOrPos = {0, 0, 20};
    rec.rgba = {1.f, .5f, .25f, 1.f};
    SetWorldLight(&identity[0], rec, LIGHTSEL{}, true, true);
    SetWorldLight(&identity[1], rec, LIGHTSEL{}, false, true);
    SetWorldLight(&identity[2], rec, true);
    SetWorldLight(&identity[3], rec, LIGHTSEL{}, false, false);
    SetWorldLight(&identity[4], LIGHTREC{}, LIGHTSEL{}, true, true); // directional
    auto update = [&] {
        const auto version = WorldLightsVersion();
        grid.updateWorld(f.worldToClip, f.eye, 64, .016f);
        verify(grid);
        CHECK(WorldLightsVersion() == version);
    };
    update();
    CHECK(grid.stats.submitted == 3 && grid.stats.baked == 2 && grid.stats.context == 2);
    CHECK(grid.ids[0] == 1 && grid.ids[1] == 2 && grid.ids[2] == 3);
    CHECK(glm::length(grid.block.data[0] - glm::vec4(0, 0, 20, 100)) < 1.e-5f);
    CHECK(grid.block.data[1] == rec.rgba);
    rec.dirOrPos.x = 700.f;
    SetWorldLight(&identity[1], rec, LIGHTSEL{}, false, true);
    update();
    CHECK(grid.ids[1] == 2 && grid.block.data[2].x == 700.f);
    CHECK(!member(grid, tileAt({.5f, .5f}), 1));
    SetWorldLight(&identity[1], LIGHTREC{}, LIGHTSEL{}, false, false);
    rec.distanceScale = 0.f;
    SetWorldLight(&identity[0], rec, LIGHTSEL{}, true, true);
    update();
    CHECK(grid.stats.invalid == 1 && grid.stats.submitted == 1 && grid.ids[0] == 3);
    CHECK(WorldLightsGeneration() == generation);

    ResetWorldLights();
    CHECK(WorldLightsGeneration() != generation);
    rec.distanceScale = -.0125f;
    rec.dirOrPos.x = 0.f;
    for (unsigned i = 0; i < std::size(identity); ++i) {
        rec.rgba = glm::vec4(i == 299 ? 2.f : 1.f);
        SetWorldLight(&identity[i], rec, LIGHTSEL{}, true, true);
    }
    CHECK(WorldLights().alight.size() == 256 && WorldLights().actx.size() == 256);
    update();
    CHECK(grid.stats.collected == 300 && grid.stats.overflow == 236 && grid.ids[63] == 300);
    CHECK(WorldLights().alight.size() == 256 && WorldLights().actx.size() == 256);
    ResetWorldLights();
    update();
    CHECK(grid.stats.submitted == 0 && grid.stats.references == 0);
}
} // namespace

int main() {
    pools();
    toggles();
    camera();
    invalidInputs();
    ranking();
    world();
    std::puts("CPU local-light grid and world registration passed");
}
