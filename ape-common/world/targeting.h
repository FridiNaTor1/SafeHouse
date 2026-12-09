#pragma once

#include <array>
#include <limits>
#include <span>
#include <vector>

namespace world {

using TargetVector = std::array<float, 3>;

// The Visual channel of an entity's Targeting component. The other channels
// have their own candidate sources and are independent of this query.
struct VisualTargeting {
    float radius = 0.0f;
    float angleDegrees = 90.0f;
    float minHeight = -std::numeric_limits<float>::max();
    float maxHeight = std::numeric_limits<float>::max();
    float angleWeight = 0.5f;
    int maxTargets = 0;
};

struct TargetFrame {
    TargetVector position;
    TargetVector forward;
};

struct VisualTarget {
    int entityId;
    TargetVector position;
    float scoreScale = 1.0f;   // the candidate's accept step scales its score (Sly 4 FUN_001fc6e8: an Item's throw bias)
};

// The candidate source supplies active entities that accept the Visual
// channel. Shootability and visibility are evaluated after ranking.
std::vector<VisualTarget> RankVisualTargets(const VisualTargeting& channel, const TargetFrame& frame,
                                            std::span<const VisualTarget> candidates);
bool InTargetView(const TargetFrame& view, const TargetVector& point, float angleRadians);

}  // namespace world
