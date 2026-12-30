#pragma once
#include "host.h"
#include "../../tools/SlyForgeSDK/guest/include/sly/scene.h"
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace slyforge::commands::sceneApi {
namespace api = sly::scene;

inline glm::vec3 vector(api::Vector p) { return {p.x, p.y, p.z}; }
inline bool bounded(glm::vec3 value, float limit) {
    return glm::all(glm::lessThanEqual(glm::abs(value), glm::vec3(limit)));
}
inline bool validPose(api::Pose pose, float limit) {
    return bounded(vector(pose.position), limit) && bounded(vector(pose.degrees), 360.f);
}
inline bool validBox(api::Box box) {
    const auto half = vector(box.halfExtent);
    if (half == glm::vec3(0)) return vector(box.center) == glm::vec3(0);
    return glm::all(glm::greaterThanEqual(half, glm::vec3(1))) &&
           bounded(half, 2000.f) && bounded(vector(box.center), 2000.f);
}
inline bool validLod(api::Lod lod) {
    const bool switching = lod.distantAsset != 0;
    return (switching ? (lod.switchCm >= 10.f && lod.switchCm <= 100000.f) : lod.switchCm == 0.f) &&
        (lod.hideCm == 0.f || (lod.hideCm >= 10.f && lod.hideCm <= 100000.f && lod.hideCm > lod.switchCm));
}
inline glm::mat4 matrix(api::Pose pose) {
    const auto d = glm::radians(vector(pose.degrees));
    auto m = glm::translate(glm::mat4(1), vector(pose.position));
    m = glm::rotate(m, d.z, glm::vec3(0,0,1));
    m = glm::rotate(m, d.y, glm::vec3(0,1,0));
    return glm::rotate(m, d.x, glm::vec3(1,0,0));
}
inline api::Pose poseOf(const glm::mat4& m) {
    const float h = std::hypot(m[0].x, m[0].y);
    const auto y = std::atan2(-m[0].z, h);
    const auto x = h > 1e-6f ? std::atan2(m[1].z, m[2].z) : 0.f;
    const auto z = h > 1e-6f ? std::atan2(m[0].y, m[0].x) : std::atan2(-m[1].x, m[1].y);
    return {{m[3].x, m[3].y, m[3].z}, {glm::degrees(x),glm::degrees(y),glm::degrees(z)}};
}
inline bool rigid(const glm::mat4& m) {
    if (!bounded(glm::vec3(m[3]), 1000000.f) || m[3].w != 1.f) return false;
    const glm::mat3 r(m);
    const auto delta = glm::transpose(r) * r - glm::mat3(1);
    for (unsigned i = 0; i < 3; ++i)
        if (m[i].w != 0.f || !bounded(delta[i], .001f)) return false;
    return glm::determinant(r) > 0.f;
}
template<class T> inline bool unpack(const void* input, size_t n, T& out) {
    if (!input || n != sizeof(T)) return false;
    std::memcpy(&out, input, n);
    return true;
}
inline bool validSocket(const api::Attachment& request) {
    const std::string_view s(request.socket, sizeof request.socket);
    const auto end = s.find('\0');
    // Keep a single canonical encoding of each byte-exact node name.
    return end == s.npos || s.find_first_not_of('\0', end) == s.npos;
}
} // namespace slyforge::commands::sceneApi
