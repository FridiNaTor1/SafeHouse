#pragma once

#include "modmotion.h"
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <cmath>

namespace sly3::motion {
struct Change {
    glm::vec3 offset{0.f}, scale{1.f};
    glm::quat rotation{1.f, 0.f, 0.f, 0.f};
    bool edited = false;
};

// Native clocks already include playback speed, looping, reverse and seek.
inline void sample(const Track& track, float tick, Change& out)
{
    const auto& keys = track.keys;
    if (tick < keys.front().tick || tick > keys.back().tick) return;
    auto next = std::upper_bound(keys.begin(), keys.end(), tick, [](float at, const Key& k) { return at < k.tick; });
    const auto& prev = *std::prev(next);
    const auto& to = (next == keys.end() || track.step) ? prev : *next;
    const float f = to.tick == prev.tick ? 0.f : (tick - prev.tick) / (to.tick - prev.tick);
    const auto& a = prev.value;
    const auto& b = to.value;
    if (track.kind == Kind::rotation) {
        const auto qa = glm::normalize(glm::quat(a[3], a[0], a[1], a[2]));
        const auto qb = glm::normalize(glm::quat(b[3], b[0], b[1], b[2]));
        out.rotation = glm::normalize(glm::slerp(qa, qb, f));
        out.edited |= glm::length(glm::vec3(out.rotation.x, out.rotation.y, out.rotation.z)) > 1e-7f;
    } else {
        const auto v = glm::mix(glm::vec3(a[0], a[1], a[2]), glm::vec3(b[0], b[1], b[2]), f);
        if (track.kind == Kind::translation) {
            out.offset = v;
            out.edited |= v != glm::vec3(0.f);
        } else {
            out.scale = v;
            out.edited |= v != glm::vec3(1.f);
        }
    }
}

inline bool valid(const glm::mat4& m)
{
    // Reject pathological cumulative scales/coordinates before committing a pose.
    for (int i = 0; i != 4; ++i)
        for (int j = 0; j != 4; ++j)
            if (!std::isfinite(m[i][j]) || std::abs(m[i][j]) > 1.e8f) return false;
    return true;
}

inline bool correction(const glm::mat4& local, const glm::mat4& world, const Change& c, glm::mat4& delta)
{
    if (std::abs(glm::determinant(local)) < 1.e-10f || std::abs(glm::determinant(world)) < 1.e-10f) return false;
    auto edited = local;
    edited[3] += glm::vec4(c.offset, 0.f);
    // Rotate in joint space, before non-uniform scale. Translation is in parent space.
    glm::mat3 basis(local);
    glm::vec3 lengths;
    for (int i = 0; i < 3; ++i) {
        lengths[i] = glm::length(basis[i]);
        if (lengths[i] < 1.e-7f) return false;
        basis[i] /= lengths[i];
    }
    const auto rotated = basis * glm::mat3_cast(c.rotation);
    for (int i = 0; i < 3; ++i)
        edited[i] = glm::vec4(rotated[i] * (lengths[i] * c.scale[i]), 0.f);
    delta = world * glm::inverse(local) * edited * glm::inverse(world);
    return valid(delta);
}
} // namespace sly3::motion
