// Mechanics only. No game files or renderer are needed.
#include "vehicle_ragdoll.h"
#include <cassert>
#include <cstdio>
#include <limits>
using namespace sly3::occupant;

Body sample()
{
    Body body;
    for (int i = 0; i != 2; ++i)
    {
        const float side = i == 0 ? 1.f : -1.f;
        body.nodes[i].p = {0, 12 * side, 75};
        body.nodes[i + 4].p = {10, 12 * side, 43};
        body.nodes[i + 8].p = {0, 12 * side, 12};
        body.nodes[i + 2].p = {0, 20 * side, 119};
        body.nodes[i + 6].p = {-5, 28 * side, 88};
        body.nodes[i + 10].p = {17, 26 * side, 70};
    }
    body.nodes[Body::Head].p = {4, 0, 143};
    for (auto& node : body.nodes) node.radius = 11.f;
    body.nodes[Body::Head].radius = 21.f;
    return body;
}

void surface(float dt, float speed, float slope, bool wall)
{
    auto body = sample();
    const float sign = speed > 0 ? 1.f : -1.f;
    assert(body.Launch({speed, 0, 0}, {0, -1, 0}));
    const auto normal = Unit({-slope, 0, 1});
    float tilt = 1.f;
    bool touchesRoad = false, touchesWall = false;
    float worst = 0;
    for (int i = 0; i < int(1.f / dt); ++i)
    {
        const float t = (i + 1) * dt;
        for (auto& node : body.nodes)
        {
            node.count = 0;
            node.Surface(normal, 0);
            if (wall) node.Surface({-sign, 0, 0}, -168.f);
        }
        const float time = std::min(t, .7f);
        const float distance = std::min(wall ? 132.f : 230.f, 540.f * time * (1.f - time / 1.4f));
        assert(body.Advance(dt, {sign * distance, -25 * time, 75.f + slope * sign * distance}));
        tilt = std::min(tilt, body.basis[2].z);
        worst = std::max(worst, body.maxError);
        touchesRoad |= body.grounded >= 2;
        for (const auto& node : body.nodes)
        {
            assert(Finite(node.p) && Finite(node.velocity));
            assert(glm::dot(normal, node.p) + .002f >= node.radius);
            if (wall)
            {
                assert(sign * node.p.x + node.radius <= 168.002f);
                touchesWall |= sign * node.p.x + node.radius > 167.95f;
            }
        }
    }
    std::printf("dt=%.4f speed=%.1f slope=%.3f wall=%d contact=%d minUp=%.3f maxBoneError=%.3f\n",
        dt, speed, slope, wall, touchesWall, tilt, worst);
    std::fflush(stdout);
    assert(touchesRoad && (!wall || touchesWall));
    assert(tilt < .65f);
    assert(worst < 4.f);
}

int main()
{
    // Keep length and contact even with the knee initially below a slope.
    for (float slope : {-.12f, 0.f, .12f})
    {
        const auto n = Unit(glm::vec3(-slope, 0, 1));
        const glm::vec3 hip(0,0,35), knee(18,9,-3), ankle(42,0,11);
        const auto leg = Plant(hip, knee, ankle, 32, 35, n, 9);
        assert(glm::distance(leg.tip, ankle) < .001f);
        assert(glm::dot(leg.mid, n) >= 8.999f);
        assert(std::abs(glm::distance(leg.mid, hip) - 32) < .001f);
        assert(std::abs(glm::distance(leg.mid, leg.tip) - 35) < .001f);
        for (const auto& unreachable : {hip, hip - n * 180.f})
        {
            const auto limited = Plant(hip, hip, unreachable, 32, 35, n, 9);
            assert(Finite(limited.mid) && Finite(limited.tip));
            assert(std::abs(glm::distance(limited.mid, limited.tip) - 35) < .01f);
        }
    }
    assert(!ShouldFall(0.f, {1300, 0}));
    assert(!ShouldFall(-1.f, {1100, 0}));
    assert(!ShouldFall(181.f, {10000, 0}));
    assert(!ShouldFall(22.f, {600, 0}));
    assert(ShouldFall(22.f, {610, 42}));
    assert(ShouldFall(22.f, {-650.f, 0}));
    assert(!ShouldFall(22.f, {std::numeric_limits<float>::infinity(), 0}));
    assert(!ShouldFall(22.f, {0, std::numeric_limits<float>::quiet_NaN()}));
    auto invalid = sample();
    invalid.nodes[Body::KneeL].p = invalid.nodes[Body::HipL].p;
    assert(!invalid.Launch({500, 0, 0}, {0, -1, 0}));
    assert(!sample().Advance(0.f, {}));
    for (float dt : {1.f/30, 1001.f/60000, 1.f/120})
    {
        surface(dt, 840, 0, false);
        surface(dt, 720, .055f, false);
        surface(dt, -810, .045f, true);
        surface(dt, 990, -.07f, true);
    }
}
