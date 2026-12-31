#include "targeting.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace world {

namespace {

TargetVector difference(const TargetVector& a, const TargetVector& b) {
    return {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
}

float dot(const TargetVector& a, const TargetVector& b) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

float angleTo(const TargetVector& forward, const TargetVector& delta, float distance) {
    return std::acos(std::clamp(dot(forward, delta) / distance, -1.0f, 1.0f));
}

}  // namespace

// The Visual channel keeps the lowest scores in encounter order on ties.
// Range, signed height and angle qualify a candidate before it takes a slot.
std::vector<VisualTarget> RankVisualTargets(const VisualTargeting& channel, const TargetFrame& frame,
                                            std::span<const VisualTarget> candidates) {
    const float halfAngle = channel.angleDegrees * (std::numbers::pi_v<float> / 360.0f);
    if (channel.maxTargets <= 0 || channel.radius <= 0.0f || halfAngle <= 0.0f) return {};

    struct Ranked {
        VisualTarget target;
        float score;
    };
    const size_t capacity = std::min(size_t(channel.maxTargets), candidates.size());
    std::vector<Ranked> ranked;
    ranked.reserve(capacity);
    for (const VisualTarget& candidate : candidates) {
        const TargetVector delta = difference(candidate.position, frame.position);
        if (delta[1] < channel.minHeight || delta[1] > channel.maxHeight) continue;
        const float distance = std::sqrt(dot(delta, delta));
        if (distance > channel.radius) continue;
        const float angle = distance > 1.0e-5f ? angleTo(frame.forward, delta, distance) : 0.0f;
        if (angle > halfAngle) continue;
        const float score = ((angle / halfAngle) * channel.angleWeight
                          + (distance / channel.radius) * (1.0f - channel.angleWeight)) * candidate.scoreScale;
        const auto slot = std::upper_bound(ranked.begin(), ranked.end(), score,
                                           [](float value, const Ranked& entry) { return value < entry.score; });
        if (ranked.size() == capacity && slot == ranked.end()) continue;
        ranked.insert(slot, {candidate, score});
        if (ranked.size() > capacity) ranked.pop_back();
    }
    std::vector<VisualTarget> result;
    result.reserve(ranked.size());
    for (const Ranked& entry : ranked) result.push_back(entry.target);
    return result;
}

bool InTargetView(const TargetFrame& view, const TargetVector& point, float angleRadians) {
    const TargetVector delta = difference(point, view.position);
    const float distanceSquared = dot(delta, delta);
    if (distanceSquared < 1.0e-5f) return false;
    return angleRadians <= 0.0f || angleTo(view.forward, delta, std::sqrt(distanceSquared)) < angleRadians;
}

}  // namespace world
