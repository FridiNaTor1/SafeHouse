#include "mod_vehicle_scale.h"

#if SLY3_EDITOR || defined(SLY_RUNTIME_BEHAVIOR)
#include "lo.h"
#include "mod_vehicle_appearance.h"
#include "vehicle_host.h"
#include "so.h"
#include "vehicle.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <glm/gtc/matrix_inverse.hpp>
#include <glm/gtc/matrix_transform.hpp>

namespace sly3
{
namespace
{
bool ValidSize(const glm::vec3& span)
{
    return std::isfinite(span.x) && std::isfinite(span.y) && std::isfinite(span.z)
        && span.x > 1.0f && span.y > 1.0f && span.z > 1.0f;
}

bool IsBodyHull(const SOE& entry)
{
    return !entry.f48 && !entry.f49 && !entry.f50 && !entry.geomLocal.aedge.empty()
        && !entry.bsp.abspn.empty();
}

glm::mat4 HullInChassis(const SOE& entry, const XF& chassis)
{
    return glm::affineInverse(chassis.matWorld) * (entry.pxf ? entry.pxf->matWorld : glm::mat4(1.0f));
}

bool FitBodyHulls(ALO& owner, XF& chassis, const ModVehicleSpawnSize& size, glm::vec3& stockSpan)
{
    glm::vec3 low(std::numeric_limits<float>::max()), high(-std::numeric_limits<float>::max());
    for (const SOE& entry : owner.asoe)
    {
        if (!IsBodyHull(entry)) continue;
        const auto inChassis = HullInChassis(entry, chassis);
        for (const EDGE& edge : entry.geomLocal.aedge)
        {
            const auto corner = glm::vec3(inChassis * glm::vec4(entry.geomLocal.apos[edge.ipos0], 1.0f));
            low = glm::min(low, corner);
            high = glm::max(high, corner);
        }
    }
    stockSpan = high - low;
    if (!ValidSize(stockSpan)) return false;
    for (const SOE& entry : owner.asoe)
        if (!entry.f48 && !entry.f50 && !IsBodyHull(entry)) return false;

    // Keep the native convex hull shape, faces, and contact metadata. Fit the planes and points together.
    const glm::vec3 scale = (size.bodyMax - size.bodyMin) / stockSpan;
    const auto fit = glm::translate(glm::mat4(1.0f), size.bodyMin - low * scale) * glm::scale(glm::mat4(1.0f), scale);
    for (SOE& entry : owner.asoe)
    {
        if (!IsBodyHull(entry)) continue;
        auto inChassis = HullInChassis(entry, chassis);
        const auto fitLocal = glm::affineInverse(inChassis) * fit * inChassis;
        GEOM fitted = entry.geomLocal;
        TransformGeom(fitLocal, entry.geomLocal, &fitted);
        entry.geomLocal = std::move(fitted);
        entry.geomWorld = entry.geomLocal;
        entry.sRadius = 0.0f;
        for (const glm::vec3& point : entry.geomLocal.apos)
            entry.sRadius = std::max(entry.sRadius, glm::length(point));
        entry.pmesh.reset();
        entry.nStampWorld = -1;
        if (!entry.pxf)
        {
            // Unbound stock entries use world coordinates. Bind the new hull to the moving chassis.
            GEOM local = entry.geomLocal;
            TransformGeom(inChassis, entry.geomLocal, &local);
            entry.geomLocal = std::move(local);
            entry.pxf = &chassis;
        }
    }
    return true;
}

void ResizeWheelProbes(VEHICLE& vehicle, const ModVehicleSpawnSize& size, SOE& wheelBounds)
{
    // An unfiltered sensor contributes to broad-phase bounds and has no collision faces. The four
    // native probes still compute the actual suspension contacts, including under the chassis hull.
    for (std::size_t i = 0; i < size.wheelCenters.size(); ++i)
    {
        auto& wheel = vehicle.wheels[i];
        const float suspensionScale = size.wheelRadii[i] / wheel.radius;
        wheel.radius = size.wheelRadii[i];
        wheel.position = size.wheelCenters[i];
        wheel.bottom *= suspensionScale;
        wheel.top *= suspensionScale;
        wheel.lower = wheel.position + glm::vec3(0, 0, wheel.bottom);
        wheel.upper = wheel.position + glm::vec3(0, 0, wheel.top);
        // Include all four X/Z corners so the bound remains valid as the vehicle rotates in world space.
        for (const float x : {-wheel.radius, wheel.radius})
        {
            wheelBounds.geomLocal.apos.push_back(wheel.lower + glm::vec3(x, 0, -wheel.radius));
            wheelBounds.geomLocal.apos.push_back(wheel.upper + glm::vec3(x, 0, wheel.radius));
        }
    }
    wheelBounds.geomWorld = wheelBounds.geomLocal;
    vehicle.width = vehicle.wheels[0].position.x - vehicle.wheels[2].position.x;
}
}

bool FApplyModVehicleAuthoredSize(const ModVehicleSpawnSource& source, LO* clone,
                                 ModVehicleSpawnSize& size, std::string& error)
{
    auto* vehicle = FIsRcCar3(clone) ? Pvehicle(clone) : nullptr;
    ALO* owner = vehicle ? vehicle->owner : nullptr;
    XF* chassis = owner ? PxfObj(owner) : nullptr;
    SOST* physics = owner ? Psost(owner) : nullptr;
    if (!chassis || !physics || !owner->pglobset || !vehicle->loaded || clone->fInWorld ||
        !std::isfinite(physics->m) || physics->m <= 0.0f || vehicle->wheels.size() != size.wheelCenters.size())
    {
        error = "The vehicle source needs an inactive clone with four working wheels and a physics body";
        return false;
    }
    if (!FReadModVehicleAuthoredSize(source, size) || !ValidSize(size.bodyMax - size.bodyMin) ||
        !std::isfinite(size.groundClearance) || !std::all_of(size.wheelRadii.begin(), size.wheelRadii.end(), [](float radius) {
            return std::isfinite(radius) && radius > 1.0f;
        }) || !std::all_of(vehicle->wheels.begin(), vehicle->wheels.end(), [](const VEHICLEWHEEL& wheel) {
            return wheel.node && std::isfinite(wheel.radius) && wheel.radius > 0.0f &&
                std::isfinite(wheel.bottom) && std::isfinite(wheel.top) && wheel.top > wheel.bottom;
        }))
    {
        error = "Use a three-dimensional vehicle body and four non-degenerate wheel meshes";
        return false;
    }

    glm::vec3 stockSpan;
    if (!FitBodyHulls(*owner, *chassis, size, stockSpan))
    {
        error = "The source vehicle has no scalable native collision hull";
        return false;
    }

    const float stockWheelbase = vehicle->width;
    RemoveAloSoes(owner);
    auto& wheelBounds = owner->asoe.emplace_back();
    wheelBounds.f48 = true;
    wheelBounds.pxf = chassis;
    wheelBounds.palo = owner;
    wheelBounds.nStampWorld = -1;
    ResizeWheelProbes(*vehicle, size, wheelBounds);
    // The world's regular OnAdd path registers these entries when the clone is actually parked.

    const glm::vec3 span = size.bodyMax - size.bodyMin;
    const glm::vec3 squares = span * span;
    physics->momint = glm::mat3(0.0f);
    physics->momint[0][0] = physics->m * (squares.y + squares.z) / 12.0f;
    physics->momint[1][1] = physics->m * (squares.x + squares.z) / 12.0f;
    physics->momint[2][2] = physics->m * (squares.x + squares.y) / 12.0f;
    ScaleAloMomint(owner, 1.0f);

    constexpr float centimetresPerSecondPerKmh = 100.0f / 3.6f;
    if (source.drive.speedKmh) vehicle->maxSpeed = *source.drive.speedKmh * centimetresPerSecondPerKmh;
    if (source.drive.reverseKmh) vehicle->rc.slipReverse = *source.drive.reverseKmh * centimetresPerSecondPerKmh;
    if (source.drive.steerDegrees) vehicle->rc.steerMax = glm::radians(*source.drive.steerDegrees);

    std::printf("vehicle size: %s body %.1f x %.1f x %.1f cm, wheelbase %.1f cm, wheel radii %.1f/%.1f/%.1f/%.1f cm"
                " (source body %.1f x %.1f x %.1f cm, wheelbase %.1f cm)\n",
                source.id.c_str(), span.x, span.y, span.z, vehicle->width, size.wheelRadii[0], size.wheelRadii[1],
                size.wheelRadii[2], size.wheelRadii[3], stockSpan.x, stockSpan.y, stockSpan.z, stockWheelbase);
    return true;
}
}
#endif
