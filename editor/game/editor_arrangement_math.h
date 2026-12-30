#pragma once
// Translation plans for the Sly 3 editor. No LO pointers or project writes.
// All points are world-space origins in cm. Local means the direction of
// the primary placement's actual axis, independent of its scale.
#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstddef>
#include <numeric>
#include <vector>

namespace edimpl::arranging
{
using Point = glm::dvec3;
using Points = std::vector<Point>;
enum class Layout { Align, Distribute, Spacing };
enum class Result { Ready, Invalid, NoSpan, NoFloor };

inline bool Finite(Point value)
{
    return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
}

inline bool Direction(Point axis, Point& unit)
{
    const double length = glm::length(axis);
    if (!std::isfinite(length) || length <= 1e-10) return false;
    unit = axis / length;
    return true;
}

inline Result Plan(const Points& origins, std::size_t primary, Point axis, Layout layout,
                   double spacing, Points& displacements)
{
    Point unit;
    if (origins.size() < (layout == Layout::Distribute ? 3u : 2u) ||
        primary >= origins.size() || !Direction(axis, unit) ||
        (layout == Layout::Spacing && (!std::isfinite(spacing) || spacing <= 0.0)))
        return Result::Invalid;
    std::vector<double> projection;
    projection.reserve(origins.size());
    for (const Point& p : origins)
    {
        const double at = glm::dot(p - origins[primary], unit);
        if (!std::isfinite(at)) return Result::Invalid;
        projection.push_back(at);
    }

    // Sort only indices. Keep the primary anchored for fixed spacing, using
    // selection order as the tie-breaker when several origins coincide.
    std::vector<std::size_t> order(origins.size());
    std::iota(order.begin(), order.end(), std::size_t(0));
    if (layout != Layout::Align)
        std::stable_sort(order.begin(), order.end(), [&](auto a, auto b) { return projection[a] < projection[b]; });
    const auto anchor = std::find(order.begin(), order.end(), primary) - order.begin();
    const double low = projection[order.front()], span = projection[order.back()] - low;
    if (layout == Layout::Distribute && span <= 1e-8) return Result::NoSpan;

    Points plan(origins.size(), Point(0.0));
    for (std::size_t i = 0; i < order.size(); ++i)
    {
        double target = 0.0;
        if (layout == Layout::Distribute)
        {
            if (i == 0 || i + 1 == order.size()) continue;
            target = low + span * double(i) / double(order.size() - 1);
        }
        else if (layout == Layout::Spacing) target = (double(i) - double(anchor)) * spacing;
        const auto row = order[i];
        plan[row] = (target - projection[row]) * unit;
        if (!Finite(plan[row]) || !Finite(origins[row] + plan[row])) return Result::Invalid;
    }
    displacements.swap(plan);
    return Result::Ready;
}

template<class Probe>
Result Floor(const Points& origins, double offset, Probe&& probe, Points& displacements, std::size_t& failed)
{
    if (origins.empty() || !std::isfinite(offset) || offset<0.) return Result::Invalid;
    Points plan(origins.size(), Point(0.0));
    for (std::size_t i = 0; i < origins.size(); ++i)
    {
        const Point& p = origins[i];
        if (!Finite(p)) return Result::Invalid;
        double height = 0.0;
        if (!probe(p, height) || !std::isfinite(height) || height > p.z + 0.5)
        {
            failed = i;
            return Result::NoFloor;
        }
        plan[i].z = height + offset - p.z;
        if (!std::isfinite(plan[i].z)) return Result::Invalid;
    }
    displacements.swap(plan);
    return Result::Ready;
}

// World = parent * stored. Translation through a nonuniformly scaled or
// mirrored parent requires the inverse parent basis. Proxies store world space.
inline bool StoredDelta(bool proxy, const glm::dmat3& stored, const glm::dmat3& world, Point& delta)
{
    const double determinant = glm::determinant(stored);
    if (!std::isfinite(determinant) || std::abs(determinant) < 1e-10) return false;
    if (!proxy && stored != world)
    {
        const double worldDet = glm::determinant(world);
        if (!std::isfinite(worldDet) || std::abs(worldDet) < 1e-10) return false;
        delta = stored * (glm::inverse(world) * delta);
    }
    return Finite(delta);
}

inline bool Measure(const Points& origins, const glm::dmat3& basis, Point& span)
{
    if (origins.size() < 2) return false;
    for (int i = 0; i < 3; ++i)
    {
        Point axis;
        if (!Direction(basis[i], axis)) return false;
        double low = 0, high = 0;
        for (const Point& origin : origins)
        {
            const double n = glm::dot(origin - origins.front(), axis);
            if (!std::isfinite(n)) return false;
            low = std::min(low, n);
            high = std::max(high, n);
        }
        span[i] = high - low;
    }
    return Finite(span);
}
} // namespace edimpl::arranging
