#pragma once

// CPU side of the optional local-light pass. This is separate from the eight
// packed v1 lamps, the bake and the four-light forward selection. World units
// are centimetres. The mask origin follows sfWorld(vertexUV), not window Y.
#include "light.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <type_traits>

namespace slyforge::packs::lightgrid {

inline constexpr unsigned Columns = 16, Rows = 9, TileCount = Columns * Rows;
inline constexpr unsigned MaxLights = 128, Version = 2;

// Same std140 layout on both backends. Never upload the surrounding Grid.
// A bit set in tiles[y*Columns+x][i/32] selects light i for that screen tile.
// Even a fully overlapping set fits, without a second per-tile truncation.
struct alignas(16) Block {
    glm::vec4 header; // submitted, capacity, overflow, version
    std::array<glm::vec4, MaxLights * 2> data; // pairs: position/radius, linear RGB/power
    std::array<glm::uvec4, TileCount> tiles;
};
static_assert(std::is_standard_layout_v<Block> && std::is_trivially_copyable_v<Block>);
static_assert(offsetof(Block, data) == 16 && offsetof(Block, tiles) == 4112 && sizeof(Block) == 6416);

struct Source {
    uint32_t id{}; // unique, stable, nonzero within a view
    glm::vec3 position{0.f};
    float radius{};
    glm::vec3 linearRGB{0.f};
    float power = 1.f;
};

struct Stats {
    unsigned requested{}, capacity{}, collected{}, invalid{}, eligible{}, culled{}, overflow{}, submitted{};
    unsigned occupiedTiles{}, maxTile{}, references{}, shadowed{};
    unsigned authored{};
    unsigned baked{}, context{}; // a registered point can participate in both
    bool invalidView{};
};

namespace detail {
template<class V> inline bool finite3(const V& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

// A tile boundary in clip space maps to a plane in world space. A sphere
// crosses the plane when its centre is within radius * |normal|. No division
// by clip.w: an emitter behind the eye can still reach a visible point.
struct Plane {
    glm::dvec4 equation;
    double scale;

    void set(const glm::dvec4& p) {
        equation = p;
        scale = glm::length(glm::dvec3(p));
    }
    bool outside(const glm::dvec4& p, double radius, double sign = 1.) const {
        return glm::dot(equation, p) * sign < -radius * scale;
    }
};

struct Frustum {
    std::array<Plane, Columns + 1> x;
    std::array<Plane, Rows + 1> y;
    Plane z0, z1;

    bool init(const glm::mat4& projection) {
        const auto row = glm::transpose(glm::dmat4(projection));
        for (int i = 0; i < 4; ++i)
            if (!finite3(row[i]) || !std::isfinite(row[i].w)) return false;
        if (glm::determinant(row) == 0.) return false;
        for (unsigned i = 0; i <= Columns; ++i)
            x[i].set(row[0] - (2. * i / Columns - 1.) * row[3]);
        for (unsigned i = 0; i <= Rows; ++i)
            y[i].set(row[1] - (2. * i / Rows - 1.) * row[3]);
        // CAMERA::MatWorldToClip uses 0 <= z <= w, reversed Z. In the
        // infinite-far projection z0 is a positive constant, which is valid.
        z0.set(row[2]);
        z1.set(row[3] - row[2]);
        return true;
    }

    bool outside(const glm::dvec4& p, double radius) const {
        return z0.outside(p, radius) || z1.outside(p, radius) ||
               x.front().outside(p, radius) || x.back().outside(p, radius, -1.) ||
               y.front().outside(p, radius) || y.back().outside(p, radius, -1.);
    }
};

struct Candidate {
    Source source;
    double score{}, bound{};
    float gain = 1.f;
    int previous = -1;
};

inline bool better(const Candidate& a, const Candidate& b) {
    return a.score > b.score || (a.score == b.score && a.source.id < b.source.id);
}
} // namespace detail

// One instance per view. No allocation or GPU readback in the frame loop.
// Reset on discontinuities (camera cuts, replacement of a diagnostic scene).
struct Grid {
    Block block;
    Stats stats;
    std::array<uint32_t, MaxLights> ids{};
    std::array<unsigned, TileCount> occupancy{};

    Grid() { reset(); }

    void reset() {
        stats = {};
        clearOutput();
        gains.fill(1.f);
        generation = 0;
        world = false;
    }

    // Test/diagnostic emitters are supplied directly, never installed in the
    // world's light registry or mixed with gameplay sources.
    void update(const glm::mat4& worldToClip, const glm::vec3& eye, unsigned capacity, float deltaSeconds,
                const Source* sources, std::size_t count) {
        Builder build(*this, worldToClip, eye, capacity, deltaSeconds, false, 0);
        for (std::size_t i = 0; i < count; ++i) build.consider(sources[i]);
        build.finish();
    }

    void updateWorld(const glm::mat4& worldToClip, const glm::vec3& eye, unsigned capacity, float deltaSeconds,
                     const Source* extra=nullptr, std::size_t extraCount=0) {
        Builder build(*this, worldToClip, eye, capacity, deltaSeconds, true, WorldLightsGeneration());
        VisitWorldPointLights(&build, [](void* user, uint32_t slot, const LIGHTREC& light, bool baked, bool context) {
            static_cast<Builder*>(user)->native(slot, light, baked, context);
        });
        // The extra lights share the same culling, hysteresis, tile lists
        // and quality budget. No world registration or guest-side API calls.
        for(std::size_t i=0;i<extraCount;++i) build.consider(extra[i]);
        stats.authored=static_cast<unsigned>(extraCount);
        build.finish();
    }

private:
    std::array<float, MaxLights> gains{};
    uint32_t generation{};
    bool world{};

    void clearOutput() {
        block.header = glm::vec4(0.f);
        block.data.fill(glm::vec4(0.f));
        block.tiles.fill(glm::uvec4(0));
        ids.fill(0);
        occupancy.fill(0);
    }

    struct Builder {
        Grid& grid;
        detail::Frustum frustum;
        glm::dvec3 eye;
        unsigned previous{};
        float step{};
        std::array<detail::Candidate, MaxLights> best, incumbents;
        unsigned count{};

        Builder(Grid& output, const glm::mat4& matrix, const glm::vec3& position, unsigned requested,
                float elapsed, bool world, uint32_t generation) : grid(output), eye(position) {
            const unsigned cap = std::min(requested, MaxLights);
            // Do not interpolate across world reloads, mode changes or time jumps.
            if (grid.world == world && grid.generation == generation && grid.stats.capacity == cap &&
                elapsed >= 0.f && elapsed < .25f) {
                previous = grid.stats.submitted;
                step = std::min(1.f, elapsed / .12f);
            }
            grid.world = world;
            grid.generation = generation;
            grid.stats = {};
            grid.stats.requested = requested;
            grid.stats.capacity = cap;
            grid.stats.invalidView = !detail::finite3(eye) || !frustum.init(matrix);
        }

        void native(uint32_t slot, const LIGHTREC& light, bool baked, bool context) {
            auto& stats = grid.stats;
            stats.baked += baked;
            stats.context += context;
            if (!(light.distanceScale < 0.f && light.distanceOffset > 0.f) ||
                !std::isfinite(light.angularOffset) || !std::isfinite(light.angularScale) ||
                !detail::finite3(light.rgba)) {
                ++stats.collected;
                ++stats.invalid;
                return;
            }
            // lightsw.cpp stores a normalised relative RGB weight. Restore
            // peak response once. This is not a calibrated radiometric value.
            const float peak = std::clamp(light.angularOffset + 2.f * std::abs(light.angularScale), 0.f, 1.f);
            consider({slot, light.dirOrPos, -light.distanceOffset / light.distanceScale,
                      glm::max(glm::vec3(light.rgba), glm::vec3(0.f)), peak});
        }

        void consider(const Source& source) {
            auto& stats = grid.stats;
            ++stats.collected;
            const auto& c = source.linearRGB;
            const double peak = double(std::max({c.r, c.g, c.b})) * source.power;
            const double r2 = double(source.radius) * source.radius;
            if (!source.id || !detail::finite3(source.position) || !detail::finite3(c) ||
                std::min({c.r, c.g, c.b}) < 0.f || !(source.radius > 0.f) ||
                !(r2 > 1e-8 && r2 <= std::numeric_limits<float>::max()) ||
                !(peak > 0. && peak < std::numeric_limits<float>::max() / MaxLights)) {
                ++stats.invalid;
                return;
            }
            ++stats.eligible;
            const glm::dvec4 p(source.position, 1.);
            // Pad only the culling volume for matrix rounding at large world
            // coordinates. The shader still tests the exact unpadded radius.
            const double bound = source.radius + 4.e-6 * std::max({1., std::abs(p.x), std::abs(p.y), std::abs(p.z),
                                                                   std::abs(eye.x), std::abs(eye.y), std::abs(eye.z)});
            if (stats.invalidView || frustum.outside(p, bound)) {
                ++stats.culled;
                return;
            }
            if (!stats.capacity) return;
            const auto diff = glm::dvec3(p) - eye;
            detail::Candidate candidate{source, peak / (1. + glm::dot(diff, diff) / r2), bound};
            const auto end = grid.ids.begin() + previous;
            const auto old = std::lower_bound(grid.ids.begin(), end, source.id);
            if (old != end && *old == source.id) {
                candidate.previous = int(old - grid.ids.begin());
                candidate.score *= 1.15; // small variations at the budget boundary do not switch lights
                candidate.gain = std::min(1.f, grid.gains[candidate.previous] + step);
                incumbents[candidate.previous] = candidate;
            }
            // Keep the weakest accepted source at the root of a fixed-size
            // heap. Unlike a truncated source array this visits every entry.
            if (count == stats.capacity) {
                if (!detail::better(candidate, best.front())) return;
                std::pop_heap(best.begin(), best.begin() + count, detail::better);
                --count;
            }
            best[count++] = candidate;
            std::push_heap(best.begin(), best.begin() + count, detail::better);
        }

        void fadeReplacements() {
            if (!previous || !grid.stats.overflow) return;
            // Keep a displaced, still visible source until its 120 ms fade
            // has finished. Brighten the replacement over the same interval.
            // A disabled, invalid or culled source is never resubmitted.
            for (unsigned i = 0; i < count; ++i)
                if (best[i].previous >= 0) incumbents[best[i].previous].previous = -1;
            unsigned old = 0;
            for (unsigned i = 0; i < count; ++i) {
                if (best[i].previous >= 0) continue;
                while (old < previous && incumbents[old].previous < 0) ++old;
                if (old == previous) break;
                const float remaining = grid.gains[old] - step;
                if (remaining > 0.f) {
                    best[i] = incumbents[old];
                    best[i].gain = remaining;
                } else {
                    best[i].gain = -remaining;
                }
                ++old;
            }
        }

        void stage(unsigned i) {
            const auto& candidate = best[i];
            const auto& source = candidate.source;
            grid.ids[i] = source.id;
            grid.gains[i] = candidate.gain;
            grid.block.data[2 * i] = glm::vec4(source.position, source.radius);
            grid.block.data[2 * i + 1] = glm::vec4(source.linearRGB, source.power * candidate.gain);
            const glm::dvec4 p(source.position, 1.);
            const double bound = candidate.bound;
            // Intersect independent strips. Corner false positives are safe:
            // a surface still needs to pass the shader's metric radius test.
            std::array<bool, Columns> columns{};
            for (unsigned x = 0; x < Columns; ++x)
                columns[x] = !frustum.x[x].outside(p, bound) && !frustum.x[x + 1].outside(p, bound, -1.);
            for (unsigned y = 0; y < Rows; ++y) {
                if (frustum.y[y].outside(p, bound) || frustum.y[y + 1].outside(p, bound, -1.)) continue;
                for (unsigned x = 0; x < Columns; ++x) {
                    if (!columns[x]) continue;
                    const unsigned tile = y * Columns + x;
                    grid.block.tiles[tile][i / 32] |= uint32_t(1) << (i % 32);
                    unsigned& n = grid.occupancy[tile];
                    if (!n) ++grid.stats.occupiedTiles;
                    grid.stats.maxTile = std::max(grid.stats.maxTile, ++n);
                    ++grid.stats.references;
                }
            }
        }

        void finish() {
            auto& stats = grid.stats;
            stats.submitted = count;
            stats.overflow = stats.eligible - stats.culled - count;
            fadeReplacements();
            // The same IDs always produce the same accumulation order, even
            // when their relative importance changes as the camera moves.
            std::sort(best.begin(), best.begin() + count, [](const auto& a, const auto& b) {
                return a.source.id < b.source.id;
            });
            grid.clearOutput();
            grid.block.header = glm::vec4(float(count), float(stats.capacity), float(stats.overflow), float(Version));
            for (unsigned i = 0; i < count; ++i) stage(i);
        }
    };
};
} // namespace slyforge::packs::lightgrid
