#include "mod_vehicle_appearance.h"

#if SLY3_EDITOR || defined(SLY_RUNTIME_BEHAVIOR)
#include "activate.h"
#include "actor.h"
#include "clock.h"
#include "cm.h"
#include "disc.h"
#include "mod_test_world.h"
#include "mod_vehicle_scale.h"
#include "vehicle_host.h"
#ifdef SLY_RUNTIME_BEHAVIOR
#include "rigid_pose.h"
#include "mod_test_object.h"
#endif
#include "po.h"
#include "render.h"
#include "rigid_mod_model.h"
#include "so.h"
#include "sw.h"
#include "transition.h"
#include "vehicle.h"
#include "worldaccess.h"
#include "../platform/platform.h"
#ifdef __SWITCH__
#include "../platform/switch/mod_path.h"
#endif

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <nlohmann/json.hpp>
#include "../platform/mod_config.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <limits>
#include <map>
#include <optional>
#include <span>
#include <stdexcept>
#include <string_view>
#include <tuple>

void InvalidateSceneLookups();
extern int g_iframeMain;
#endif

namespace sly3
{
#if SLY3_EDITOR || defined(SLY_RUNTIME_BEHAVIOR)
namespace
{
using json = nlohmann::json;
namespace fs = std::filesystem;

// GLB +X is right and +Z is forward. The native stock RC +Y side is the same side as GLB +X.
constexpr std::array<std::string_view, 4> names{"front_right", "front_left", "rear_right", "rear_left"};

struct Appearance
{
    std::string id;
    std::string displayName;
    ModVehicleWaterBehavior waterBehavior = ModVehicleWaterBehavior::Stock;
    float waterDepthMetres = 0.5f;
    bool headlightsEnabledAtSpawn = false;
    float headlightsRangeMetres = 0.0f;
    float beamIntensity = 0.f;
    float cameraPitchOffsetDegrees = 18.0f;
    float cameraDistanceScale = 1.10f;
    ModVehicleFeedbackSettings feedback;
    ModVehicleDriveSettings drive;
    std::shared_ptr<MODRIGIDMODEL> model;
    std::map<std::string, glm::mat4, std::less<>> mounts;
    std::array<glm::vec3, 4> wheelPivots{};
    ModVehicleSpawnSize authoredSize;
    std::vector<int> wheelOfGlob;
    std::vector<std::vector<std::size_t>> doorGlobs;
#ifdef SLY_RUNTIME_BEHAVIOR
    std::optional<RigidPose> pose;
    std::shared_ptr<MODRIGIDMODEL> groundPreview;
#endif
    uint32_t reportedWorld = 0;
};

using VehicleKey = std::pair<std::string, int>;
std::map<VehicleKey, Appearance> appearances;
struct VehicleAddon
{
    VehicleKey key;
    Appearance appearance;
    bool guest = false;
};
std::map<std::string, VehicleAddon> addons;

struct DoorPlayback
{
    float time = 0, from = 0, to = 0, seconds = 0;
    bool eased = false;

    float Value(float now) const
    {
        if (seconds <= 0.f) return to;
        const float u = std::clamp((now - time) / seconds, 0.f, 1.f);
        return std::lerp(from, to, eased ? u * u * (3.f - 2.f * u) : u);
    }
};

struct VehicleDoorPlayback
{
    const LO* actor;
    const Appearance* appearance;
    std::vector<DoorPlayback> doors;
};

uint32_t doorWorldSerial = 0;
std::map<const LO*, VehicleDoorPlayback> doorPlayback;

void SyncDoorPlaybackWorld(const SW& world)
{
    if (doorWorldSerial == world.serial) return;
    doorPlayback.clear();
    doorWorldSerial = world.serial;
}

Appearance* FindSpawnAppearance(const ModVehicleSpawnSource& source)
{
    if (source.addon)
    {
        const auto entry = addons.find(source.id);
        return entry == addons.end() ? nullptr : &entry->second.appearance;
    }
    const auto entry = appearances.find({source.world, source.oid});
    return entry == appearances.end() ? nullptr : &entry->second;
}

Appearance* FindVehicleAppearance(SW* world, const LO* actor)
{
    if (const auto* source = SpawnSourceForVehicle(world, actor)) return FindSpawnAppearance(*source);
    if (FModTestWorld(world)) return nullptr;
    const auto entry = appearances.find({g_disc.SzWorldElf(g_transition.iwrecCur), actor->oid});
    return entry == appearances.end() ? nullptr : &entry->second;
}

fs::path LocalModel(const fs::path& root, const std::string& value)
{
    const auto relative = cane::path(value);
    if (relative.empty() || relative.has_root_path() || relative.extension() != ".glb")
        throw std::runtime_error("Use a package-relative GLB model");
    for (const auto& step : relative)
        if (step == ".." || step == ".") throw std::runtime_error("Invalid vehicle model path");
#ifdef __SWITCH__
    const auto file = cane::sly3mods::sdPackageFile(root, relative);
    if (file.empty()) throw std::runtime_error("Missing or unsafe vehicle model on the SD card");
#else
    const auto source = fs::canonical(root);
    const auto file = fs::canonical(source / relative);
    const auto inside = file.lexically_relative(source);
    if (inside.empty() || *inside.begin() == "..") throw std::runtime_error("Vehicle model is outside its package");
#endif
    return file;
}

struct ModelBounds
{
    glm::vec3 lo{std::numeric_limits<float>::max()}, hi{-std::numeric_limits<float>::max()};

    void Extend(const GLOB& glob)
    {
        for (const VTXGLOB& vertex : glob.avtx)
        {
            lo = glm::min(lo, vertex.pos);
            hi = glm::max(hi, vertex.pos);
        }
    }
};

#ifdef SLY_RUNTIME_BEHAVIOR
void AttachGroundPreview(Appearance& data)
{
    // Keep the approved chassis, wheels, seat and entry mounts intact. Map the
    // temporary rigid visual into their coordinates before any GPU upload.
    auto preview = slyforge::readLocalObjectPreview();
    ModelBounds rig, local;
    for (const auto& glob : data.model->geometry->aglob) rig.Extend(glob);
    for (const auto& glob : preview->geometry->aglob) local.Extend(glob);
    rig.lo.z = -data.authoredSize.groundClearance;
    const auto source = local.hi - local.lo;
    const auto target = rig.hi - rig.lo;
    if (!(source.x > .01f && source.y > .01f && source.z > .01f &&
          target.x > 0.f && target.y > 0.f && target.z > 0.f))
        throw std::runtime_error("invalid ground preview bounds");
    const auto ratios = target / source;
    const float scale = std::min({ratios.x, ratios.y, ratios.z});
    if (!std::isfinite(scale) || scale <= 0.f) throw std::runtime_error("invalid ground preview scale");
    const glm::vec3 origin((local.lo.x + local.hi.x) * .5f, (local.lo.y + local.hi.y) * .5f, local.lo.z);
    const glm::vec3 bottom((rig.lo.x + rig.hi.x) * .5f, (rig.lo.y + rig.hi.y) * .5f, rig.lo.z);
    auto& geometry = *preview->geometry;
    geometry.sRadius = 0.f;
    for (auto& glob : geometry.aglob) {
        glob.sRadius = 0.f;
        for (auto& v : glob.avtx) {
            v.pos = (v.pos - origin) * scale + bottom;
            glob.sRadius = std::max(glob.sRadius, glm::length(v.pos));
        }
        geometry.sRadius = std::max(geometry.sRadius, glob.sRadius);
    }
    data.pose.reset();
    const auto size = source * scale;
    // Report GLB XYZ metres, rather than chassis axes in centimetres.
    std::printf("sly-runtime: guest ground preview %s meshes=%zu batches=%zu images=%zu triangles=%zu "
                "source=%.5f,%.5f,%.5f size=%.5f,%.5f,%.5f ground=%.5f scale=%.5f pose=off\n",
                data.id.c_str(), preview->parts.size(), geometry.aglob.size(), preview->bitmaps.size(), preview->triangles,
                source.y * .01f, source.z * .01f, source.x * .01f,
                size.y * .01f, size.z * .01f, size.x * .01f, bottom.z * .01f, scale);
    data.groundPreview = std::move(preview);
}
#endif

bool ValidKey(const std::string& key)
{
    return !key.empty() && key.size() <= 64 && std::all_of(key.begin(), key.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_';
    });
}

void BatchVehicleGeometry(Appearance& data, std::span<const unsigned> poseNodes)
{
    auto& geometry = data.model->geometry->aglob;
    auto& source = data.model->sourcePrimitives;
    source.resize(geometry.size());
    std::map<std::tuple<std::size_t, int, uint32_t, uint32_t>, std::size_t> batches;
    std::vector<GLOB> globs;
    std::vector<int> wheelIndices;
    std::map<std::string_view, std::size_t> doorOfPart;
    data.doorGlobs.resize(data.model->doors.size());
    for (std::size_t door = 0; door < data.model->doors.size(); ++door)
        for (const auto& name : data.model->doors[door].parts)
            if (!doorOfPart.emplace(name, door).second)
                throw std::runtime_error("vehicle mesh belongs to more than one door: " + name);
    for (const auto& part : data.model->parts)
    {
        const int wheel = data.wheelOfGlob[part.first];
        const auto door = doorOfPart.find(part.name);
        if (door != doorOfPart.end() && (wheel >= 0 || part.name == "chassis"))
            throw std::runtime_error("vehicle hinge cannot rotate the chassis, a wheel, or a hub: " + part.name);
        // A selected node needs private batches even when several nodes share a mesh or material.
        const bool posed = !poseNodes.empty() && std::find(poseNodes.begin(), poseNodes.end(), part.gltfNode) != poseNodes.end();
        const bool separate = posed || door != doorOfPart.end() || wheel >= 0 || part.name.starts_with("door_") || part.name.starts_with("headlamp_")
            || part.name.starts_with("tail_lamp_") || part.name == "hood" || part.name == "rear_deck";
        const std::size_t group = separate ? part.first + 1 : 0;
        for (std::size_t i = part.first; i < part.end; ++i)
        {
            auto& next = geometry[i];
            const auto* shader = next.asubglob.front().pshd;
            const auto image = shader->atex.empty() ? -1 : int(shader->atex.front().apbmp.front() - data.model->bitmaps.data());
            // Model conversion already baked each material's colour into its vertices.
            const auto [batch, first] = batches.try_emplace(std::tuple{group, image, next.grfMesh, next.grfMesh3}, globs.size());
            if (first && door != doorOfPart.end()) data.doorGlobs[door->second].push_back(batch->second);
            if (first)
            {
                source[i] = {batch->second, 0, uint32_t(next.aindex.size())};
                globs.push_back(std::move(next));
                wheelIndices.push_back(wheel);
                continue;
            }

            auto& dest = globs[batch->second];
            source[i] = {batch->second, uint32_t(dest.aindex.size()), uint32_t(next.aindex.size())};
            const auto firstVertex = uint32_t(dest.avtx.size());
            dest.avtx.insert(dest.avtx.end(), next.avtx.begin(), next.avtx.end());
            for (const auto index : next.aindex) dest.aindex.push_back(firstVertex + index);
            dest.sRadius = std::max(dest.sRadius, next.sRadius);
            dest.asubglob.front().cvtx = uint32_t(dest.avtx.size());
            dest.asubglob.front().indexCount = uint32_t(dest.aindex.size());
        }
    }
    geometry = std::move(globs);
    data.wheelOfGlob = std::move(wheelIndices);
}

void ReadMounts(Appearance& appearance, const json& entry)
{
    const auto item = entry.find("mounts");
    if (item == entry.end()) return;
    if (!item->is_array() || item->size() > 64) throw std::runtime_error("Invalid vehicle mount points");
    for (const auto& mount : *item)
    {
        const auto name = mount.at("name").get<std::string>();
        const auto type = mount.at("type").get<std::string>();
        if (name.empty() || name.size() > 360 || (type != "seat" && type != "interaction" && type != "hinge" && type != "light")
            || appearance.mounts.count(name)) throw std::runtime_error("Invalid or repeated vehicle mount point");
        const auto& position = mount.at("position");
        const auto& rotation = mount.at("rotation");
        if (!position.is_array() || position.size() != 3 || !rotation.is_array() || rotation.size() != 4)
            throw std::runtime_error("Invalid vehicle mount transform");
        glm::vec3 pos(position[0].get<float>(), position[1].get<float>(), position[2].get<float>());
        if (!std::isfinite(pos.x) || !std::isfinite(pos.y) || !std::isfinite(pos.z)
            || glm::any(glm::greaterThan(glm::abs(pos), glm::vec3(10))))
            throw std::runtime_error("Vehicle mount position must be within 10 metres");
        const glm::quat orientation(rotation[3].get<float>(), rotation[0].get<float>(), rotation[1].get<float>(), rotation[2].get<float>());
        const float length = glm::length(orientation);
        if (!std::isfinite(length) || std::abs(length - 1) > 0.01f)
            throw std::runtime_error("Vehicle mount rotation must be a unit quaternion");
        const auto local = glm::translate(glm::mat4(1), pos) * glm::mat4_cast(glm::normalize(orientation));
        appearance.mounts.emplace(name, kSlyFromGlb * local * glm::inverse(kSlyFromGlb));
    }
}

Appearance ParseAppearance(const fs::path& home, const json& entry, std::span<const unsigned> poseNodes = {})
{
    Appearance result;
    result.id = entry.at("id").get<std::string>();
    if (!ValidKey(result.id)) throw std::runtime_error("Invalid vehicle id");
    result.displayName = entry.value("displayName", result.id);
    if (result.displayName.empty() || result.displayName.size() > 360
        || std::any_of(result.displayName.begin(), result.displayName.end(), [](unsigned char ch) { return ch < 32; }))
        throw std::runtime_error("Invalid vehicle display name");
    if (const auto water = entry.find("water"); water != entry.end() && !water->is_null())
    {
        const auto behavior = water->at("behavior").get<std::string>();
        if (behavior == "sink") result.waterBehavior = ModVehicleWaterBehavior::Sink;
        else if (behavior == "sinkWithDriverDeath") result.waterBehavior = ModVehicleWaterBehavior::SinkWithDriverDeath;
        else if (behavior != "stock") throw std::runtime_error("Invalid vehicle water behavior");
        result.waterDepthMetres = water->at("depthThreshold").get<float>();
        if (!std::isfinite(result.waterDepthMetres) || result.waterDepthMetres < .05f || result.waterDepthMetres > 5.0f)
            throw std::runtime_error("Vehicle water depth must be between .05 and 5 metres");
    }
    if (const auto lights = entry.find("headlights"); lights != entry.end() && !lights->is_null())
    {
        result.headlightsEnabledAtSpawn = lights->at("enabledAtSpawn").get<bool>();
        result.headlightsRangeMetres = lights->at("rangeMetres").get<float>();
        result.beamIntensity = lights->value("beamIntensity", 0.f);
        if (!std::isfinite(result.beamIntensity) || result.beamIntensity < 0.f || result.beamIntensity > 2.f)
            throw std::runtime_error("Headlight beam intensity must be between 0 and 2");
        if (!std::isfinite(result.headlightsRangeMetres) || result.headlightsRangeMetres < 2 || result.headlightsRangeMetres > 40)
            throw std::runtime_error("Headlight range must be between 2 and 40 metres");
    }
    if (const auto camera = entry.find("camera"); camera != entry.end() && !camera->is_null())
    {
        result.cameraPitchOffsetDegrees = camera->value("pitchOffsetDegrees", result.cameraPitchOffsetDegrees);
        result.cameraDistanceScale = camera->value("distanceScale", result.cameraDistanceScale);
        if (!std::isfinite(result.cameraPitchOffsetDegrees) || result.cameraPitchOffsetDegrees < 0 || result.cameraPitchOffsetDegrees > 30)
            throw std::runtime_error("Vehicle camera pitch offset must be between 0 and 30 degrees");
        if (!std::isfinite(result.cameraDistanceScale) || result.cameraDistanceScale < 0.8f || result.cameraDistanceScale > 1.7f)
            throw std::runtime_error("Vehicle camera distance scale must be between 0.8 and 1.7");
    }
    if (const auto health = entry.find("health"); health != entry.end() && !health->is_null())
    {
        const auto maximum = health->at("maximum");
        if (!maximum.is_number_integer() || maximum.get<double>() < 1 || maximum.get<double>() > 5000)
            throw std::runtime_error("Vehicle health must be between 1 and 5000");
        result.feedback.maximum = maximum.get<int>();
        result.feedback.impactThresholdKmh = health->at("impactThresholdKmh").get<float>();
        result.feedback.impactDamagePerKmh = health->at("impactDamagePerKmh").get<float>();
        result.feedback.hardImpactsOnly = health->value("hardImpactsOnly", false);
        if (!std::isfinite(result.feedback.impactThresholdKmh) || result.feedback.impactThresholdKmh < 0
            || result.feedback.impactThresholdKmh > 250 || !std::isfinite(result.feedback.impactDamagePerKmh)
            || result.feedback.impactDamagePerKmh < 0 || result.feedback.impactDamagePerKmh > 100)
            throw std::runtime_error("Invalid vehicle impact damage settings");
    }
    if (const auto guard = entry.find("guardImpact"); guard != entry.end() && !guard->is_null())
    {
        result.feedback.guardImpactThresholdKmh = guard->at("impactThresholdKmh").get<float>();
        result.feedback.guardImpactDamagePerKmh = guard->at("damagePerKmh").get<float>();
        result.feedback.pushGuards = guard->value("pushOnly", false);
        if (!std::isfinite(result.feedback.guardImpactThresholdKmh) || result.feedback.guardImpactThresholdKmh < 0
            || result.feedback.guardImpactThresholdKmh > 250 || !std::isfinite(result.feedback.guardImpactDamagePerKmh)
            || result.feedback.guardImpactDamagePerKmh < 0 || result.feedback.guardImpactDamagePerKmh > 100)
            throw std::runtime_error("Invalid guard impact damage settings");
    }
    if (const auto drive = entry.find("drive"); drive != entry.end() && !drive->is_null())
    {
        if (!drive->is_object()) throw std::runtime_error("Vehicle drive settings must be an object");
        const auto read = [&](const char* key, double minimum, double maximum) -> std::optional<float>
        {
            const auto field = drive->find(key);
            if (field == drive->end()) return std::nullopt;
            if (!field->is_number()) throw std::runtime_error(std::string("Expected a numeric vehicle drive setting: ") + key);
            const auto value = field->get<double>();
            if (!std::isfinite(value) || value < minimum || value > maximum)
                throw std::runtime_error(std::string("Invalid vehicle drive setting: ") + key);
            return static_cast<float>(value);
        };
        result.drive = {read("speedKmh", 1, 180), read("reverseKmh", 1, 60), read("steerDegrees", 1, 60),
                        read("accelerationMps2", .1, 40), read("brakeMps2", .1, 60),
                        read("ragdollExitKmh", 0.f, 180.f)};
    }
    ReadMounts(result, entry);
    std::string error;
    const auto file = LocalModel(home, entry.at("model").get<std::string>());
    result.model = ReadVehicleModModel(file, error);
    if (!result.model) throw std::runtime_error(error);
    result.wheelOfGlob.assign(result.model->geometry->aglob.size(), -1);
    bool chassis = false;
    std::array<bool, 4> wheels{};
    for (const auto& part : result.model->parts)
    {
        chassis |= part.name == "chassis";
        for (std::size_t i = 0; i < names.size(); ++i)
        {
            if (part.name == "wheel_" + std::string(names[i]))
            {
                if (wheels[i]) throw std::runtime_error("Duplicate wheel model part " + part.name);
                wheels[i] = true;
                ModelBounds wheel;
                for (std::size_t glob = part.first; glob < part.end; ++glob)
                    wheel.Extend(result.model->geometry->aglob[glob]);
                const glm::vec3 span = wheel.hi - wheel.lo;
                result.wheelPivots[i] = (wheel.lo + wheel.hi) * 0.5f;
                result.authoredSize.wheelCenters[i] = result.wheelPivots[i];
                result.authoredSize.wheelRadii[i] = 0.5f * std::max(span.x, span.z);
            }
            else if (part.name != "hub_" + std::string(names[i])) continue;
            std::fill(result.wheelOfGlob.begin() + part.first, result.wheelOfGlob.begin() + part.end, int(i));
            break;
        }
    }
    if (!chassis || std::find(wheels.begin(), wheels.end(), false) != wheels.end())
        throw std::runtime_error("Vehicle GLB needs chassis and the four named wheel parts");
    const auto& p = result.wheelPivots;
    if (!(p[0].x > p[2].x + 1 && p[1].x > p[3].x + 1 && p[0].y > p[1].y + 1 && p[2].y > p[3].y + 1))
        throw std::runtime_error("Wheel parts must span a usable wheelbase and track, with the GLB nose facing +Z");
    ModelBounds body;
    for (std::size_t glob = 0; glob < result.wheelOfGlob.size(); ++glob)
        if (result.wheelOfGlob[glob] < 0)
            body.Extend(result.model->geometry->aglob[glob]);
    result.authoredSize.bodyMin = body.lo;
    result.authoredSize.bodyMax = body.hi;
    if (const auto lane = result.mounts.find("driver_approach"); lane != result.mounts.end())
    {
        const auto door = result.mounts.find("driver_entry");
        if (door == result.mounts.end())
            throw std::runtime_error("A driver_approach mount needs a driver_entry mount");
        auto& size = result.authoredSize;
        size.driverApproach = glm::vec3(lane->second[3]);
        size.driverEntry = glm::vec3(door->second[3]);
        size.reserveDoor = true;
    }
    result.authoredSize.groundClearance = -body.lo.z;
    for (std::size_t wheel = 0; wheel < p.size(); ++wheel)
        result.authoredSize.groundClearance = std::max(result.authoredSize.groundClearance,
            result.authoredSize.wheelRadii[wheel] - p[wheel].z);
    const auto sourceParts = result.wheelOfGlob.size();
    BatchVehicleGeometry(result, poseNodes);
#ifdef SLY_RUNTIME_BEHAVIOR
    if (!poseNodes.empty()) result.pose.emplace(*result.model, poseNodes);
#endif
    std::printf("vehicle appearance: %s (%s) loaded: %zu globs, four named wheels (%zu triangles), %zu render batches\n",
                result.id.c_str(), cane::utf8(file.filename()).c_str(), sourceParts, result.model->triangles, result.wheelOfGlob.size());
    for (const auto& door : result.model->doors)
        std::printf("vehicle door: %s clip %s at hinge %s, %zu movable meshes, %.3f seconds\n",
                    result.id.c_str(), door.clipName.c_str(), door.hinge.c_str(), door.parts.size(), door.duration);
    return result;
}

glm::mat4 RenderedTransform(const SCENEGLOBSET& source, const ALO& actor, const XF* joint)
{
    for (std::size_t i = 0; i < source.apxfOwner.size() && i < source.amatGlob.size() && i < source.pglobset->aglob.size(); ++i)
    {
        const XF* anchor = source.apxfOwner[i];
        if (!anchor && !actor.axf.empty()) anchor = actor.axf[0].get();
        if (anchor != joint || i >= source.afVisible.size() || !source.afVisible[i]) continue;
        const auto& group = source.pglobset->aglob[i];
        if (!group.fMatrix) return source.amatGlob[i];
        if (std::abs(glm::determinant(group.dmat)) > 1e-6f) return source.amatGlob[i] * glm::inverse(group.dmat);
    }
    return joint->matWorld;
}

std::optional<glm::vec3> FitWheelbase(const Appearance& data, const VEHICLE& rc)
{
    if (!rc.loaded || rc.wheels.size() != names.size() || !PxfObj(rc.owner)) return std::nullopt;
    for (const VEHICLEWHEEL& wheel : rc.wheels) if (!wheel.node) return std::nullopt;
    const auto& p = data.wheelPivots;
    const auto& w = rc.wheels;
    const float length = (w[0].position.x + w[1].position.x - w[2].position.x - w[3].position.x) /
                         (p[0].x + p[1].x - p[2].x - p[3].x);
    const float width = (w[0].position.y + w[2].position.y - w[1].position.y - w[3].position.y) /
                        (p[0].y + p[2].y - p[1].y - p[3].y);
    if (!(length >= 0.05f && length <= 4.0f && width >= 0.05f && width <= 4.0f)) return std::nullopt;
    return glm::vec3(length, width, length);
}

glm::mat4 DoorLocalTransform(const MODRIGIDMODEL::Door& door, float openness)
{
    const auto orientation = glm::slerp(door.closed, door.open, openness);
    const auto rotation = glm::mat3_cast(orientation * glm::conjugate(door.closed));
    glm::mat4 local(rotation);
    local[3] = glm::vec4(door.pivot - rotation * door.pivot, 1);
    return local;
}

bool Compose(SCENEGLOBSET& draw, const SCENEGLOBSET& owner, const Appearance& data, const VEHICLE& rc)
{
    const auto fit = FitWheelbase(data, rc);
    if (!fit) return false;
    const glm::vec3 scale = *fit;
    const auto& p = data.wheelPivots;
    const auto& w = rc.wheels;
    const glm::vec3 center = 0.25f * (w[0].position + w[1].position + w[2].position + w[3].position);
    const glm::vec3 modelCenter = 0.25f * (p[0] + p[1] + p[2] + p[3]);
    const glm::mat4 ownerPose = RenderedTransform(owner, *rc.owner, PxfObj(rc.owner));
    const auto body = glm::scale(glm::translate(ownerPose, center - modelCenter * scale), scale);
    std::array<glm::mat4, 4> wheels;
    for (std::size_t i = 0; i < wheels.size(); ++i)
        wheels[i] = glm::translate(glm::scale(RenderedTransform(owner, *rc.owner, w[i].node), scale), -p[i]);

    draw.pglobset = data.model->geometry;
#ifdef SLY_RUNTIME_BEHAVIOR
    if (data.groundPreview) draw.pglobset = data.groundPreview->geometry;
#endif
    draw.fTransform = draw.fBounds = true;
    draw.fForeground = owner.fForeground;
    draw.gAlpha = owner.gAlpha;
    draw.gAlpha2 = owner.gAlpha2;
    draw.irtgt = owner.irtgt;
    draw.posBounds = glm::vec3(ownerPose[3]);
    draw.sDrawScale = std::max(scale.x, scale.y);
    draw.sBoundsRadius = draw.pglobset->sRadius * draw.sDrawScale + glm::length(center - modelCenter * scale) + 32.0f;
    draw.sMRD = owner.sMRD;
    draw.fPosLight = owner.fPosLight;
    draw.posLight = owner.posLight;
    draw.sRadiusLight = owner.sRadiusLight;
#ifdef SLY_RUNTIME_BEHAVIOR
    if (data.groundPreview) {
        const auto count = draw.pglobset->aglob.size();
        draw.apglInst.resize(count);
        draw.afVisible.assign(count, 1);
        draw.amatGlob.assign(count, body);
        return true;
    }
#endif
    draw.apglInst.resize(data.wheelOfGlob.size());
    draw.afVisible.assign(data.wheelOfGlob.size(), 1);
    for (int wheel : data.wheelOfGlob) draw.amatGlob.push_back(wheel < 0 ? body : wheels[std::size_t(wheel)]);
    const auto playback = doorPlayback.find(rc.owner);
    const bool playing = playback != doorPlayback.end() && playback->second.actor == rc.owner && playback->second.appearance == &data;

    float extension = 0;
    for (std::size_t i = 0; playing && i < data.model->doors.size(); ++i)
    {
        const auto& door = data.model->doors[i];
        const auto& batches = data.doorGlobs[i];
        const float openness = playback->second.doors[i].Value(g_clock.t);
        if (openness <= 0.0f || batches.empty()) continue;
        const auto local = DoorLocalTransform(door, openness);
        const auto posed = body * local;
        for (auto index : batches) draw.amatGlob[index] = posed;
        extension = std::max(extension, glm::length(glm::vec3(local[3])));
        if (static const bool s_trace = std::getenv("SLY3_VEHICLE_DOOR_TRACE") != nullptr; s_trace)
        {
            const auto v = glm::vec4(draw.pglobset->aglob[batches.front()].avtx.front().pos, 1);
            const auto drift = glm::length(glm::vec3((posed - body) * glm::vec4(door.pivot, 1)));
            const auto movement = glm::length(glm::vec3((posed - body) * v));
            std::printf("vehicle door: frame %d oid %d hinge %s phase %.5f, %zu batches, pivot drift %.6f, mesh movement %.5f\n",
                        g_iframeMain, rc.owner->oid, door.hinge.c_str(), openness, batches.size(), drift, movement);
        }
    }
    draw.sBoundsRadius += extension * draw.sDrawScale;
#ifdef SLY_RUNTIME_BEHAVIOR
    if (data.pose)
        if (const auto* delta = slyforge::currentPose(slyforge::behavior::Vehicle, data.id))
            data.pose->Apply(draw, data.id, *delta);
#endif
    return true;
}
}

#ifdef SLY_RUNTIME_BEHAVIOR
bool RegisterGuestVehicle(const fs::path& home, const std::string& id, bool scripted,
                          const slyforge::behavior::PartLayout* layout)
{
    // The guest garage and legacy spawn menu cannot claim the same controls.
    try {
        if (!addons.empty() && !addons.begin()->second.guest) throw std::runtime_error("legacy vehicle menu already in use");
        const auto path = home / "vehicles.json";
        if (fs::file_size(path) > 32768) throw std::runtime_error("oversized vehicle definition");
        std::ifstream input(path);
        auto payload = json::parse(input);
        const auto& defs = payload.at("vehicles");
        if (payload.at("schemaVersion") != 1 || !defs.is_array() || defs.size() != 1)
            throw std::runtime_error("expected a single vehicle");
        if (scripted) cane::mods::config::apply(payload.at("vehicles").at(0), home, true);
        const auto& entry = defs.front();
        const auto world = entry.at("world").get<std::string>();
        const auto oid = entry.at("oid").get<int>();
        if (entry.at("id") != id || !entry.at("spawn").at("enabled").get<bool>() ||
            entry.at("model") != (scripted ? "assets/models/vehicles/body.glb" : "assets/models/vehicles/rc-custom.glb") || !ValidKey(world) || oid <= 0)
            throw std::runtime_error("vehicle identity, source or asset does not match the grant");
        std::span<const unsigned> poseNodes;
        if (layout)
        {
            using namespace slyforge::behavior;
            if (!scripted || !valid(Header{Vehicle, ModelLayout}, *layout))
                throw std::runtime_error("invalid vehicle part layout");
            poseNodes = std::span(layout->nodes, layout->count);
        }
        auto appearance = ParseAppearance(home, entry, poseNodes);
        if (slyforge::requestedGroundPreview) AttachGroundPreview(appearance);
        return addons.try_emplace(id, VehicleAddon{{world, oid}, std::move(appearance), true}).second;
    } catch (const std::exception& issue) {
        std::fprintf(stderr, "sly-runtime: vehicle %s: %s\n", id.c_str(), issue.what());
        return false;
    }
}

bool ReadGuestVehicle(const std::string& id, ModVehicleSpawnSource& source)
{
    auto it = addons.find(id);
    if (it == addons.end() || !it->second.guest) return false;
    const auto& [key, a, guest] = it->second;
    source = {id, key.first, key.second, a.waterBehavior, a.waterDepthMetres, a.displayName,
              a.headlightsEnabledAtSpawn, a.headlightsRangeMetres, a.cameraPitchOffsetDegrees,
              a.cameraDistanceScale, true, a.feedback, a.drive, a.beamIntensity};
    return true;
}

void RemoveGuestVehicle(const std::string& id)
{
    auto it = addons.find(id);
    if (it == addons.end() || !it->second.guest) return;
    std::erase_if(doorPlayback, [&](const auto& pair) { return pair.second.appearance == &it->second.appearance; });
    addons.erase(it);
}
#endif

void LoadModVehicleAppearances(const std::vector<std::string>& roots)
{
    doorPlayback.clear();
    appearances.clear();
    addons.clear();
    for (const auto& name : roots)
    {
        const auto home = cane::path(name);
        const auto path = home / "vehicles.json";
        std::error_code ec;
        if (!fs::is_regular_file(path, ec)) continue;
        try
        {
            if (fs::file_size(path) > 32768) throw std::runtime_error("Vehicle definition exceeds 32 KiB");
            std::ifstream input(path);
            const auto payload = json::parse(input);
            const auto& defs = payload.at("vehicles");
            if (payload.at("schemaVersion") != 1 || !defs.is_array() || defs.size() > 8)
                throw std::runtime_error("Unsupported vehicle definition");
            for (const auto& entry : defs)
            {
                const auto world = entry.at("world").get<std::string>();
                const auto oid = entry.at("oid").get<int>();
                if (!ValidKey(world) || oid <= 0) throw std::runtime_error("Invalid vehicle world or OID");
                if (const auto spawn = entry.find("spawn"); spawn != entry.end() && spawn->at("enabled").get<bool>())
                {
                    auto addon = ParseAppearance(home, entry);
                    auto id = addon.id;
                    if (!addons.try_emplace(id, VehicleAddon{{world, oid}, std::move(addon)}).second)
                        std::fprintf(stderr, "vehicle appearance: duplicate vehicle addon id %s ignored\n", id.c_str());
                }
                else appearances.insert_or_assign({world, oid}, ParseAppearance(home, entry));
            }
        }
        catch (const std::exception& issue)
        {
            std::fprintf(stderr, "vehicle appearance: %s: %s\n", name.c_str(), issue.what());
        }
    }
}

float PlayVehicleDoor(SW* world, LO* vehicle, std::string_view hingeName, bool open, float gripSeconds)
{
    if (!world || !vehicle || !g_transition.fWorldDataLoaded || g_transition.iwrecCur <= 0 || !FIsRcCar3(vehicle)) return 0;
    const auto* entry = FindVehicleAppearance(world, vehicle);
    if (!entry) return 0;
    const auto& data = *entry;
    const auto& doors = data.model->doors;
    const auto door = std::find_if(doors.begin(), doors.end(), [hingeName](const auto& item) { return item.hinge == hingeName; });
    if (door == doors.end()) return 0;

    SyncDoorPlaybackWorld(*world);
    auto playback = doorPlayback.find(vehicle);
    if (playback == doorPlayback.end() || playback->second.actor != vehicle || playback->second.appearance != &data)
        playback = doorPlayback.insert_or_assign(vehicle, VehicleDoorPlayback{vehicle, &data,
            std::vector<DoorPlayback>(doors.size())}).first;
    auto& motion = playback->second.doors[std::size_t(door - doors.begin())];
    const float from = motion.Value(g_clock.t);
    float swing = 1.f, duration = door->duration;
#ifdef SLY_RUNTIME_BEHAVIOR
    const auto* source = SpawnSourceForVehicle(world, vehicle);
    if (source && source->addon)
        if (const auto* m = slyforge::currentMotion(slyforge::behavior::Vehicle, source->id)) {
            swing = m->swing;
            duration = open ? m->openSeconds : m->closeSeconds;
        }
#endif
    // Freeze the accepted segment so a reload cannot teleport the hinge or
    // desynchronize the animation and entry wait during a reversal.
    const float to = open ? swing : 0.f;
    // Let the actor take the handle before a closed door begins to swing.
    // Never hold a partially open door when a transaction is interrupted.
    const bool staged = data.authoredSize.reserveDoor;
    const float lead = staged && open && from == 0.f ? std::min(.23f, gripSeconds * .23f) : 0.f;
    motion = {g_clock.t + lead, from, to, duration * std::min(1.f, std::abs(to - from) / swing), staged};
    return lead + motion.seconds;
}

bool StartModVehicleAppearancePlaytest(SW* world, std::string& error)
{
    if (!world || !g_transition.fWorldDataLoaded || g_transition.iwrecCur <= 0)
    {
        error = "The vehicle's Playtest level did not load";
        return false;
    }
    const auto code = g_disc.SzWorldElf(g_transition.iwrecCur);
    const auto entry = appearances.lower_bound({code, 0});
    if (entry == appearances.end() || entry->first.first != code)
    {
        error = "The active package needs a valid vehicle appearance for " + code;
        return false;
    }
    const auto next = std::next(entry);
    if (next != appearances.end() && next->first.first == code)
    {
        error = "Playtest expects one package vehicle in the selected level";
        return false;
    }
    LO* car = PloFindSwPlayerByOid3(world, entry->first.second);
    auto* vehicle = car && FIsRcCar3(car) ? Pvehicle(car) : nullptr;
    if (!vehicle || !vehicle->owner->pglobset || !FitWheelbase(entry->second, *vehicle))
    {
        error = "The model's wheelbase and track must fit a loaded stock RC car with four wheels";
        return false;
    }

    LO* previous = PloPoCurrent(world);
    AddLo(world, car);
    EnablePo(world, car, 1);
    CheckLoRootNow(world, PloRoot(car));
    CutCm(&g_cm);
    if (PloPoCurrent(world) != car || NPoEnabled(car) != 1)
    {
        error = "The stock RC car did not take player control";
        return false;
    }
    // The test boots directly into the car, so the launcher's default actor isn't participating.
    if (previous && previous != car && PactorFromLo(previous)) RemoveLo(world, previous);
    std::printf("vehicle appearance: Playtest started %s in %s, oid=%d, stock pad and camera\n",
                entry->second.id.c_str(), code.c_str(), car->oid);
    return true;
}

bool FReadModVehicleSpawnSource(ModVehicleSpawnSource& source, std::string& error, bool addonOnly)
{
    if (!addonOnly && appearances.size() + addons.size() != 1)
    {
        error = "Vehicle spawn Playtest needs one valid vehicle appearance in the active package";
        return false;
    }
    if (addonOnly && addons.empty()) return false;
    const bool addon = !addons.empty();
    const auto& key = addon ? addons.begin()->second.key : appearances.begin()->first;
    const auto& appearance = addon ? addons.begin()->second.appearance : appearances.begin()->second;
    source = {appearance.id, key.first, key.second, appearance.waterBehavior, appearance.waterDepthMetres, appearance.displayName,
              appearance.headlightsEnabledAtSpawn, appearance.headlightsRangeMetres,
              appearance.cameraPitchOffsetDegrees, appearance.cameraDistanceScale, addon, appearance.feedback, appearance.drive,
              appearance.beamIntensity};
    if (addonOnly && addons.size() > 1)
        std::printf("vehicle spawn: %zu addons registered; this menu uses %s\n", addons.size(), appearance.id.c_str());
    return true;
}

bool FModVehicleAppearanceFits(const ModVehicleSpawnSource& source, LO* actor)
{
    auto* vehicle = FIsRcCar3(actor) ? Pvehicle(actor) : nullptr;
    const auto* appearance = FindSpawnAppearance(source);
    return vehicle && appearance && vehicle->owner && vehicle->owner->pglobset
        && FitWheelbase(*appearance, *vehicle).has_value();
}

bool FReadModVehicleAuthoredSize(const ModVehicleSpawnSource& source, ModVehicleSpawnSize& size)
{
    const auto* appearance = FindSpawnAppearance(source);
    if (!appearance) return false;
    size = appearance->authoredSize;
    return true;
}

bool FModVehicleDoorMountTransform(const ModVehicleSpawnSource& source, LO* actor, std::string_view name,
                                  std::string_view hingeName, glm::mat4& world)
{
    const auto* appearance = FindSpawnAppearance(source);
    auto* vehicle = FIsRcCar3(actor) ? Pvehicle(actor) : nullptr;
    if (!vehicle || !appearance) return false;
    const auto& data = *appearance;
    const auto mount = data.mounts.find(name);
    const auto fit = FitWheelbase(data, *vehicle);
    if (mount == data.mounts.end() || !fit) return false;
    const auto& wheels = vehicle->wheels;
    const glm::vec3 center = 0.25f * (wheels[0].position + wheels[1].position + wheels[2].position + wheels[3].position);
    const auto& p = data.wheelPivots;
    const glm::vec3 modelCenter = 0.25f * (p[0] + p[1] + p[2] + p[3]);
    const auto pose = glm::scale(glm::translate(PxfObj(vehicle->owner)->matWorld, center - modelCenter * *fit), *fit);
    world = pose * mount->second;
    if (hingeName.empty()) return true;
    const auto playback = doorPlayback.find(actor);
    if (playback == doorPlayback.end() || playback->second.actor != actor || playback->second.appearance != appearance)
        return true;
    for (std::size_t i = 0; i < data.model->doors.size(); ++i)
    {
        const auto& door = data.model->doors[i];
        if (door.hinge != hingeName) continue;
        const float openness = playback->second.doors[i].Value(g_clock.t);
        if (openness > 0) world = pose * DoorLocalTransform(door, openness) * mount->second;
        break;
    }
    return true;
}

bool FModVehicleMountTransform(const ModVehicleSpawnSource& source, LO* actor, std::string_view name, glm::mat4& world)
{
    return FModVehicleDoorMountTransform(source, actor, name, {}, world);
}

ModVehicleAppearanceDrawScope::ModVehicleAppearanceDrawScope(SCENE& scene, const std::vector<ALO*>& actors, SW* world) : m_scene(scene)
{
    if ((appearances.empty() && addons.empty()) || !world || !g_transition.fWorldDataLoaded || g_transition.iwrecCur <= 0) return;
    SyncDoorPlaybackWorld(*world);
    const auto worldCode = g_disc.SzWorldElf(g_transition.iwrecCur);
    for (std::size_t i = 0; i < actors.size() && i < scene.aglobset.size(); ++i)
    {
        ALO* actor = actors[i];
        if (!actor || !actor->fInWorld || !FIsRcCar3(actor)) continue;
        auto* entry = FindVehicleAppearance(world, actor);
        if (!entry) continue;
        auto& data = *entry;
        auto& stock = scene.aglobset[i];
        if (stock.gAlpha <= 0.0f || std::none_of(stock.afVisible.begin(), stock.afVisible.end(), [](uint8_t visible) { return visible != 0; })) continue;
        auto* rc = Pvehicle(actor);
        SCENEGLOBSET model;
        if (!rc || !Compose(model, stock, data, *rc)) continue;
        if (!model.pglobset->aglob.front().pgl)
        {
            SCENE upload;
            upload.aglobset.push_back(model);
            BuildSceneGpu(upload);
        }
        if (!model.pglobset->aglob.front().pgl) continue;

        auto visible = stock.afVisible;
#ifdef SLY_RUNTIME_BEHAVIOR
        if (data.groundPreview) std::fill(visible.begin(), visible.end(), 0);
#endif
        for (std::size_t glob = 0; glob < visible.size() && glob < stock.pglobset->aglob.size(); ++glob)
        {
            const auto kind = stock.pglobset->aglob[glob].meshk;
            if (kind == MESHK_Strips || kind == MESHK_CelBorder) visible[glob] = 0;
        }
        m_oldVisibility.emplace_back(i, std::move(visible));
        if (scene.aglobset.size() == scene.aglobset.capacity()) InvalidateSceneLookups();
        scene.aglobset.push_back(std::move(model));
        ++m_appended;

        if (data.reportedWorld != world->serial)
        {
            data.reportedWorld = world->serial;
#ifdef SLY_RUNTIME_BEHAVIOR
            if (data.groundPreview)
                std::printf("vehicle appearance: %s bound %s/%d to body XF with static ground preview\n",
                            data.id.c_str(), worldCode.c_str(), actor->oid);
            else
#endif
            std::printf("vehicle appearance: %s bound %s/%d to body XF and wheel XFs %d %d %d %d\n", data.id.c_str(),
                        worldCode.c_str(), actor->oid, rc->wheels[0].node->tag, rc->wheels[1].node->tag,
                        rc->wheels[2].node->tag, rc->wheels[3].node->tag);
        }
        if (static const bool s_trace = std::getenv("SLY3_VEHICLE_APPEARANCE_TRACE") != nullptr; s_trace && g_iframeMain % 30 == 0)
        {
            const auto pos = scene.aglobset.back().posBounds;
#ifdef SLY_RUNTIME_BEHAVIOR
            if (data.groundPreview)
                std::printf("guest ground draw: frame=%d key=%s batches=%zu stock=hidden\n",
                            g_iframeMain, data.id.c_str(), scene.aglobset.back().amatGlob.size());
#endif
            std::printf("vehicle appearance: %s frame %d xyz %.2f %.2f %.2f steering %.3f roll %.3f controlled %d\n",
                        data.id.c_str(), g_iframeMain, pos.x, pos.y, pos.z, rc->wheels[0].tilt, rc->wheels[0].angle,
                        int(PloPoCurrent(world) == actor));
        }
    }
    for (auto& [i, visible] : m_oldVisibility) visible.swap(scene.aglobset[i].afVisible);
}

ModVehicleAppearanceDrawScope::~ModVehicleAppearanceDrawScope()
{
    for (auto& [i, visible] : m_oldVisibility) visible.swap(m_scene.aglobset[i].afVisible);
    for (std::size_t i = 0; i < m_appended; ++i) m_scene.aglobset.pop_back();
}
#else
void LoadModVehicleAppearances(const std::vector<std::string>&) {}
bool StartModVehicleAppearancePlaytest(SW*, std::string& error) { error = "Vehicle Playtest is unavailable in this runtime"; return false; }
bool FReadModVehicleSpawnSource(ModVehicleSpawnSource&, std::string&, bool) { return false; }
bool FModVehicleAppearanceFits(const ModVehicleSpawnSource&, LO*) { return false; }
bool FModVehicleMountTransform(const ModVehicleSpawnSource&, LO*, std::string_view, glm::mat4&) { return false; }
bool FModVehicleDoorMountTransform(const ModVehicleSpawnSource&, LO*, std::string_view, std::string_view, glm::mat4&) { return false; }
float PlayVehicleDoor(SW*, LO*, std::string_view, bool, float) { return 0; }
ModVehicleAppearanceDrawScope::ModVehicleAppearanceDrawScope(SCENE& scene, const std::vector<ALO*>&, SW*) : m_scene(scene) {}
ModVehicleAppearanceDrawScope::~ModVehicleAppearanceDrawScope() = default;
#endif
}
