#pragma once

// A short-lived articulated body for a released vehicle occupant. World units
// are cm and seconds. No game objects, input or rendering state live here.
#include <algorithm>
#include <array>
#include <cmath>
#include <glm/glm.hpp>

namespace sly3::occupant
{
inline bool Finite(glm::vec3 p)
{
    return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
}

inline glm::vec3 Unit(glm::vec3 v, glm::vec3 fallback = glm::vec3(0))
{
    const float d = glm::dot(v, v);
    return d > .0001f && std::isfinite(d) ? v * (1.f / std::sqrt(d)) : fallback;
}

inline glm::vec3 Limit(glm::vec3 v, float maximum)
{
    return glm::dot(v, v) > maximum * maximum ? Unit(v) * maximum : v;
}

inline bool ShouldFall(float thresholdKmh, glm::vec2 travel)
{
    const float speed = glm::length(travel);
    return thresholdKmh > 0.f && thresholdKmh <= 180.f && std::isfinite(speed)
        && speed * .036f >= thresholdKmh;
}

// Place a shoe on the ground without sliding it up the shin. The possible
// knee positions form a circle normal to the thigh-to-foot direction. Pick
// the closest point on that circle which also keeps the knee above ground.
struct Chain
{
    glm::vec3 mid, tip;
};

inline Chain Plant(glm::vec3 root, glm::vec3 mid, glm::vec3 target, float upper, float lower,
                   glm::vec3 normal, float minMid)
{
    const glm::vec3 axis = Unit(target - root, -normal);
    const float d = std::clamp(glm::length(target - root), std::abs(upper - lower) + .01f,
                               upper + lower - .01f);
    const float u = (upper * upper - lower * lower + d * d) / (2.f * d);
    const glm::vec3 pivot = root + axis * u;
    const float radius = std::sqrt(std::max(0.f, upper * upper - u * u));
    const glm::vec3 up = normal - glm::dot(normal, axis) * axis;
    const auto side = Unit(glm::cross(axis, std::abs(axis.z) < .8f ? glm::vec3(0,0,1) : glm::vec3(0,1,0)));
    auto bend = Unit(mid - pivot - glm::dot(mid - pivot, axis) * axis, Unit(up, side));
    const float extent = radius * glm::length(up);
    if (extent > .01f)
    {
        const auto dir = Unit(up);
        const float amount = std::clamp((minMid - glm::dot(pivot, normal)) / extent, -1.f, 1.f);
        const float current = glm::dot(bend, dir);
        if (amount > current)
        {
            const auto across = Unit(bend - current * dir, glm::cross(axis, dir));
            bend = dir * amount + across * std::sqrt(std::max(0.f, 1.f - amount * amount));
        }
    }
    return {pivot + bend * radius, root + axis * d};
}

struct Point
{
    glm::vec3 p{}, velocity{};
    float radius = 0.f;
    float mobility = 1.f;
    // The host refreshes nearby half-spaces once per tick. The constraint
    // solver can then resolve the floor and a wall in the same substep.
    std::array<glm::vec4, 4> planes{};
    unsigned count = 0;
    void Surface(glm::vec3 normal, float height)
    {
        if (!Finite(normal) || !std::isfinite(height) || std::abs(glm::dot(normal, normal) - 1.f) > .01f) return;
        const float h = height + radius;
        unsigned farthest = 0;
        for (unsigned i = 0; i < count; ++i)
        {
            if (glm::dot(glm::vec3(planes[i]), normal) > .995f)
            {
                if (glm::dot(p, normal) - h < glm::dot(p, glm::vec3(planes[i])) - planes[i].w)
                    planes[i] = {normal, h};
                return;
            }
            if (glm::dot(p, glm::vec3(planes[i])) - planes[i].w >
                glm::dot(p, glm::vec3(planes[farthest])) - planes[farthest].w) farthest = i;
        }
        if (count < planes.size()) planes[count++] = {normal, h};
        else if (glm::dot(p, normal) - h < glm::dot(p, glm::vec3(planes[farthest])) - planes[farthest].w)
            planes[farthest] = {normal, h};
    }
};

struct Body
{
    // One point at each joint, including the four roots of the two-link
    // chains. The hip and shoulder girdles form one rigid cluster.
    enum Index { HipL, HipR, ShoulderL, ShoulderR, KneeL, KneeR, ElbowL, ElbowR,
                 AnkleL, AnkleR, WristL, WristR, Head, Sternum, Pelvis, Count };
    std::array<Point, Count> nodes{};
    std::array<glm::vec3, Count> rest{};
    std::array<float, 4> upper{}, lower{};
    glm::mat3 basis{1.f};
    glm::vec3 center{};
    unsigned grounded = 0;
    float maxError = 0.f;
    static constexpr std::array<int, 6> torso{HipL, HipR, ShoulderL, ShoulderR, Sternum, Pelvis};

    glm::vec3 Hips() const { return (nodes[HipL].p + nodes[HipR].p) * .5f; }
    glm::vec3 Shoulders() const { return (nodes[ShoulderL].p + nodes[ShoulderR].p) * .5f; }

    bool Fit()
    {
        const auto up = Unit(Shoulders() - Hips());
        const auto across = nodes[ShoulderL].p - nodes[ShoulderR].p + nodes[HipL].p - nodes[HipR].p;
        const auto forward = Unit(glm::cross(across, up));
        if (glm::dot(forward, forward) < .99f) return false;
        basis = glm::mat3(forward, glm::cross(up, forward), up);
        center = {};
        for (const int i : torso) center += nodes[i].p;
        center *= 1.f / float(torso.size());
        return Finite(center);
    }

    bool Launch(glm::vec3 travel, glm::vec3 out)
    {
        if (!Finite(travel) || !Finite(out)) return false;
        nodes[Sternum].p = Shoulders();
        nodes[Pelvis].p = Hips();
        if (!Fit()) return false;
        const float height = glm::length(Shoulders() - Hips());
        if (!(height >= 12.f && height < 110.f)) return false;
        for (int i = 0; i < Count; ++i)
        {
            if (!Finite(nodes[i].p)) return false;
            rest[i] = glm::transpose(basis) * (nodes[i].p - center);
        }
        for (int i = 0; i < 4; ++i)
        {
            upper[i] = glm::distance(rest[i], rest[i + 4]);
            lower[i] = glm::distance(rest[i + 4], rest[i + 8]);
            if (std::min(upper[i], lower[i]) < 3.f || std::max(upper[i], lower[i]) > 120.f) return false;
        }
        const float speed = glm::length(travel);
        const float u = std::clamp(speed / 1000.f, 0.f, 1.f);
        const glm::vec3 up(0, 0, 1);
        // The feet catch first. The upper body carries the tangential speed
        // through contact. The impulse is handedness-independent in reverse.
        const auto omega = glm::cross(up, Unit(travel)) * (2.5f + 4.f * u)
                         + glm::cross(up, Unit(out)) * (1.f + u);
        const auto linear = Limit(travel * .84f, 780.f) + Unit(out) * (155.f * u) + up * (65.f * u);
        for (int i = 0; i < Count; ++i)
        {
            auto& node = nodes[i];
            node.mobility = i < 4 || i >= Sternum ? .4f : (i == Head ? .7f : 1.f);
            node.velocity = linear + glm::cross(omega, node.p - center);
            if (i == AnkleL || i == AnkleR) node.velocity *= .45f;
        }
        return true;
    }

    void Link(int a, int b, float minLength, float maxLength)
    {
        auto& x = nodes[a];
        auto& y = nodes[b];
        const auto diff = y.p - x.p;
        const float d = glm::length(diff);
        const float target = std::clamp(d, minLength, maxLength);
        if (target == d) return;
        const auto impulse = Unit(diff, basis * Unit(rest[b] - rest[a])) *
            ((d - target) / (x.mobility + y.mobility));
        x.p += impulse * x.mobility;
        y.p -= impulse * y.mobility;
    }

    void ProjectBody()
    {
        // Preserve the character's actual bone lengths. The chord bounds
        // prevent hyperextension or folding a wrist back into its shoulder.
        for (int i = 0; i < 4; ++i)
        {
            const float total = upper[i] + lower[i];
            Link(i, i + 8, std::max(std::abs(upper[i] - lower[i]) + .5f, total * .32f), total * .998f);
            Link(i, i + 4, upper[i], upper[i]);
            Link(i + 4, i + 8, lower[i], lower[i]);
        }
        // Keep the head on a short neck and within a cone. The limb roots
        // and the two body masses transmit ground impulses to the spine.
        const float neck = glm::distance(rest[Head], rest[Sternum]);
        Link(Sternum, Head, neck, neck);
        const auto neutral = nodes[Sternum].p + basis * (rest[Head] - rest[Sternum]);
        nodes[Head].p = neutral + Limit(nodes[Head].p - neutral, neck * .64f);
        Link(KneeL, KneeR, 14.f, 190.f);
        Link(ElbowL, ElbowR, 15.f, 220.f);
        for (int i = 0; i < 2; ++i)
        {
            Link(Pelvis, WristL + i, 19.f, 280.f);
            Link(Head, WristL + i, 25.f, 280.f);
            Link(Sternum, KneeL + i, 22.f, 280.f);
        }
    }

    // Substep position-based dynamics. The game retains its normal locomotion
    // capsule, which provides a swept, wall-safe limit on horizontal travel.
    bool Advance(float seconds, glm::vec3 anchor)
    {
        if (!(seconds > 0.f && seconds <= .1f && Finite(anchor))) return false;
        const int steps = std::clamp(int(std::ceil(seconds * 120.f)), 1, 12);
        const float dt = seconds / float(steps);
        std::array<glm::vec3, Count> previous;
        for (int step = 0; step < steps; ++step)
        {
            for (int i = 0; i < Count; ++i)
            {
                auto& node = nodes[i];
                previous[i] = node.p;
                node.velocity.z -= 1450.f * dt;
                node.p += dt * node.velocity;
            }
            for (int iteration = 0; iteration < 9; ++iteration)
            {
                ProjectBody();
                if (!Fit()) return false;
                for (int i : torso) nodes[i].p = center + basis * rest[i];
                auto offset = center - anchor;
                offset.z = 0;
                const auto correction = Limit(offset, 36.f) - offset;
                for (auto& node : nodes)
                {
                    node.p += correction;
                    // Correcting a wall can put the joint back below an
                    // inclined road. Iterate the contact manifold together.
                    const int passes = node.count > 1 ? 4 : 1;
                    for (int pass = 0; pass < passes; ++pass)
                    {
                        bool clear = true;
                        for (unsigned j = 0; j < node.count; ++j)
                        {
                            const auto plane = node.planes[j];
                            const glm::vec3 n(plane);
                            const float depth = plane.w - glm::dot(n, node.p);
                            if (depth <= 0.f) continue;
                            node.p += n * depth;
                            clear = false;
                        }
                        if (clear) break;
                    }
                }
            }
            grounded = 0;
            for (int i = 0; i < Count; ++i)
            {
                auto& node = nodes[i];
                if (!Finite(node.p) || glm::length(node.p - anchor) > 320.f) return false;
                auto velocity = (node.p - previous[i]) / dt;
                bool floor = false;
                for (unsigned j = 0; j < node.count; ++j)
                {
                    const auto plane = node.planes[j];
                    const glm::vec3 n(plane);
                    if (glm::dot(n, node.p) - plane.w > .2f) continue;
                    floor |= n.z > .55f;
                    const float impact = std::max(0.f, -glm::dot(node.velocity, n));
                    const float outward = std::max(0.f, glm::dot(velocity, n));
                    const auto tangent = velocity - glm::dot(velocity, n) * n;
                    const float friction = i == AnkleL || i == AnkleR ? 1.1f : .65f;
                    velocity = tangent - Limit(tangent, friction * (impact + 800.f * dt))
                             + n * std::max(outward, .09f * impact);
                }
                grounded += unsigned(floor);
                node.velocity = Limit(velocity, 1350.f) * std::exp(-1.25f * dt);
            }
        }
        maxError = 0.f;
        for (int i = 0; i < 4; ++i)
        {
            maxError = std::max(maxError, std::abs(glm::distance(nodes[i].p, nodes[i+4].p) - upper[i]));
            maxError = std::max(maxError, std::abs(glm::distance(nodes[i+4].p, nodes[i+8].p) - lower[i]));
        }
        return Fit();
    }
};
}
