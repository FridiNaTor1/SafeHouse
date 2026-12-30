#include "mod_vehicle_headlights.h"

#if SLY3_EDITOR || defined(SLY_RUNTIME_BEHAVIOR)
#include "alo.h"
#include "bsp.h"
#include "frontend.h"
#include "joy.h"
#include "light.h"
#include "mod_vehicle_appearance.h"
#include "vehicle_host.h"
#include "render.h"
#include "shd.h"
#include "so.h"
#include "sw.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>

void InvalidateSceneLookups(); // emitter.cpp

namespace sly3
{
namespace
{
struct Headlights
{
    const LO* vehicle = nullptr;
    uint32_t serial = 0;
    bool enabled = false;
    bool drawing = false;
};

Headlights s_headlights;
constexpr std::array<int, 6> kLights{};
constexpr std::array<const char*, 2> kMountNames{"headlight_left", "headlight_right"};
constexpr std::array<const char*, 2> kAuxNames{"headlight_left_aux", "headlight_right_aux"};
constexpr std::array<float, 3> kDistance{.20f, .52f, .83f};
constexpr std::array<float, 3> kWidth{.19f, .28f, .35f};
constexpr std::array<float, 3> kPower{.95f, .76f, .48f};

constexpr std::array<float, 12> kElevation{-.76f, -.55f, -.40f, -.28f, -.19f, -.13f, -.085f, -.055f, -.033f, -.018f, 0, .045f};
constexpr int kAcross = 9;
constexpr int kGroundVertices = (int(kElevation.size()) - 1) * (kAcross - 1) * 6;
constexpr int kSectors = 12;
constexpr std::array<float, 5> kGlowRadii{0.f, 2.8f, 5.3f, 10.2f, 22.f};
constexpr std::array<float, 5> kGlowAlpha{180.f, 119.f, 58.f, 18.f, 0.f};
constexpr std::array<float, 9> kStations{0.f, .015f, .04f, .085f, .17f, .30f, .49f, .72f, 1.f};
constexpr int kLensVertices = (kSectors * (int(kGlowRadii.size()) - 1)
                          + (kAcross - 1) * (int(kStations.size()) - 1)) * 6;
constexpr int kVerticesPerLamp = kGroundVertices + 2 * kLensVertices;

struct LightHit
{
    glm::vec3 pos{0.0f};
    glm::vec3 normal{0.0f};
    uint32_t color = 0;
    bool valid = false;
};

void ClearRecords()
{
    if (!s_headlights.drawing) return;
    for (const int& key : kLights) SetWorldLight(&key, LIGHTREC{}, LIGHTSEL{}, false, false);
    s_headlights.drawing = false;
}

LO* Vehicle(const SW* world)
{
    auto* vehicle = world ? PloModVehicleSpawned(world) : nullptr;
    const auto serial = world ? world->serial : 0;
    if (vehicle != s_headlights.vehicle || serial != s_headlights.serial)
    {
        ClearRecords();
        s_headlights = {vehicle, serial};
        if (const auto* setup = SpawnSourceForVehicle(world, vehicle))
            s_headlights.enabled = setup->headlightsEnabledAtSpawn;
    }
    return vehicle;
}

std::vector<SOE*> NearbySurfaces(const LO* vehicle, const glm::vec3& origin, float reach);

void ProjectLamp(const ModVehicleSpawnSource& setup, LO* vehicle, std::size_t lamp)
{
    glm::mat4 mount(1);
    const auto first = lamp * kDistance.size();
    if (!FModVehicleMountTransform(setup, vehicle, kMountNames[lamp], mount))
    {
        for (std::size_t i = 0; i < kDistance.size(); ++i)
            SetWorldLight(&kLights[first + i], LIGHTREC{}, LIGHTSEL{}, false, false);
        return;
    }

    auto direction = glm::vec3(mount[0]);
    const float len = glm::length(direction);
    if (!std::isfinite(len) || len <= 0.0001f) return;
    direction /= len;
    const glm::vec3 origin(mount[3]);
    float reach = setup.headlightsRangeMetres * 100.0f;
    const bool projectors = setup.beamIntensity > 0;
    if (projectors)
    {
        LSG hit{};
        const auto surfaces = NearbySurfaces(vehicle, origin, reach);
        if (!surfaces.empty() && PsoeHitTestLineObjects(0, origin, origin + direction * reach, surfaces, &hit))
            reach *= glm::clamp(hit.t0, .001f, 1.f);
    }
    // The engine has bounded point emitters. Place short overlapping lobes ahead of
    // the authored lamp, following its direction instead of lighting the whole car.
    for (std::size_t i = 0; i < kDistance.size(); ++i)
    {
        const float strength = kPower[i] * (projectors ? .68f : 1.f);
        const float radius = reach * kWidth[i] * (projectors ? .82f : 1.f);
        LIGHTREC light;
        light.kind = 1;
        light.dirOrPos = origin + direction * (reach * kDistance[i] * (projectors ? .82f : 1.f));
        light.angularOffset = .18f;
        light.angularScale = -.41f;
        light.distanceOffset = 1.0f;
        light.distanceScale = -1.0f / radius;
        // LIGHTSEL uses the authored 0..255 strength. LIGHTREC uses normalized color.
        light.rgba = (projectors ? glm::vec4(.83f, .94f, 1.f, 1.f) : glm::vec4(1.f, .94f, .76f, 1.f)) * strength;
        LIGHTSEL selection;
        selection.pos = light.dirOrPos;
        selection.gConst = 255.0f * strength;
        selection.gSlope = selection.gConst * light.distanceScale;
        selection.fShadow = 0;
        selection.gBright = selection.gConst;
        SetWorldLight(&kLights[first + i], light, selection, false, true);
    }
}

std::vector<SOE*> NearbySurfaces(const LO* vehicle, const glm::vec3& origin, float reach)
{
    std::vector<SOE*> surfaces;
    const glm::vec3 extent(reach);
    for (auto* attachment : g_physw.apoxa)
    {
        if (!attachment || glm::any(glm::greaterThan(attachment->posMin, origin + extent))
            || glm::any(glm::lessThan(attachment->posMax, origin - extent))) continue;
        for (auto* piece : attachment->apsoe)
        {
            const auto* solid = piece ? piece->palo : nullptr;
            if (solid && solid->fInWorld && !piece->f48 && !piece->f50 && !FLoInParentChain(solid, vehicle)
                && !piece->bsp.abspn.empty()) surfaces.push_back(piece);
        }
    }
    return surfaces;
}

bool SamePlane(const LightHit& a, const LightHit& b)
{
    const auto delta = b.pos - a.pos;
    return glm::dot(a.normal, b.normal) >= .985f && std::abs(glm::dot(a.normal, delta)) < 5
        && std::abs(glm::dot(b.normal, delta)) < 5;
}

// A depth-tested radial glow over the glass and a soft cross-section through
// the illuminated air. Both start at the actual lens, independently of whether
// the road below is visible. The same geometry runs on GL and Vulkan.
bool PlaceLens(const glm::mat4& mount, const glm::vec3& eye, float reach, float intensity,
               const std::vector<SOE*>& surfaces, VTXGLOB* vertex, bool auxiliary)
{
    const auto origin = glm::vec3(mount[3]);
    const auto toEye = eye - origin;
    if (!(glm::length(toEye) > 1.f)) return false;
    const auto view = glm::normalize(toEye);
    const auto forward = glm::normalize(glm::vec3(mount[0]));
    const auto up = glm::normalize(glm::vec3(mount[2]));
    const auto axis = glm::normalize(forward - (auxiliary ? .15f : .092f) * up);
    const auto facing = glm::dot(view, forward);
    if (!std::isfinite(facing)) return false;
    const float gain = intensity * (auxiliary ? .74f : 1.f);
    const float glare = gain * glm::smoothstep(-.1f, .68f, facing);
    const auto right = std::abs(glm::dot(view, up)) < .98f
        ? glm::normalize(glm::cross(up, view)) : glm::normalize(glm::cross(forward, view));
    const auto vertical = glm::cross(view, right);
    const auto centre = origin + forward * .7f;
    auto emit = [&](glm::vec3 point, float alpha, uint32_t rgb) {
        vertex->pos = point;
        vertex->normal = view;
        vertex->rgbaA = vertex->rgbaB = rgb | (uint32_t(glm::clamp(alpha + .5f, 0.f, 255.f)) << 24);
        ++vertex;
    };
    auto radial = [&](int sector) {
        const float a = 6.28318530718f * float(sector) / kSectors;
        return (auxiliary ? .82f : 1.f) * (std::cos(a) * right + std::sin(a) * vertical);
    };
    auto corner = [&](int ring, const glm::vec3& offset) {
        emit(centre + offset * kGlowRadii[ring], kGlowAlpha[ring] * glare,
             ring < 2 ? 0x00fffef7u : 0x00ffd193u);
    };
    auto first = radial(0);
    for (int i = 0; i < kSectors; ++i)
    {
        const auto next = radial((i + 1) % kSectors);
        for (int j = 1; j < int(kGlowRadii.size()); ++j)
        {
            corner(j-1, first); corner(j, first); corner(j, next);
            corner(j-1, first); corner(j, next); corner(j-1, next);
        }
        first = next;
    }

    // Sample the visibility of each ray separately. A wall stops the shaft
    // there, and the original projection still lights the receiving surface.
    const auto cross = glm::cross(view, axis);
    const float side = glm::length(cross);
    if (!(side > .025f)) return glare > 0.f;
    const auto lateral = cross / side;
    const float distance = std::min(reach * (auxiliary ? .32f : .52f), 710.f);
    struct Sample { glm::vec3 point; float opacity; };
    std::array<std::array<Sample, kAcross>, kStations.size()> strip{};
    float shortest = distance;
    for (int c = 0; c < kAcross; ++c)
    {
        const float across = 2.f * c / (kAcross - 1) - 1.f;
        const auto offset = lateral * across;
        const auto start = centre + 3.2f * offset;
        const auto ray = axis + (auxiliary ? .188f : .132f) * offset;
        LSG stop{};
        float travel = distance;
        if (!surfaces.empty() && PsoeHitTestLineObjects(0, start, start + ray * distance, surfaces, &stop))
            travel = std::max(0.f, travel * glm::clamp(stop.t0, 0.f, 1.f) - 1.f);
        shortest = std::min(shortest, travel);
        const float profile = std::pow(1.f - across * across, 2.f) * gain * glm::smoothstep(.025f, .4f, side);
        for (size_t j = 0; j < kStations.size(); ++j)
        {
            const float t = kStations[j], depth = travel * t;
            const float brightness = (auxiliary ? 51.f : 76.f) / (1.f + depth * .022f);
            strip[j][c] = {start + depth * ray, profile * brightness * (1.f - glm::smoothstep(.22f, 1.f, t))};
        }
    }
    auto point = [&](const Sample& s) { emit(s.point, s.opacity, 0x00ffe3beu); };
    for (size_t j = 1; j < strip.size(); ++j)
        for (int c = 1; c < kAcross; ++c)
        {
            point(strip[j-1][c-1]); point(strip[j][c-1]); point(strip[j][c]);
            point(strip[j-1][c-1]); point(strip[j][c]); point(strip[j-1][c]);
        }
    if (std::getenv("SLY3_VEHICLE_LIGHT_TRACE"))
        std::printf("vehicle lens: %s pos %.2f %.2f %.2f axis %.4f %.4f %.4f visible %.1f/%.1f cm gain %.2f\n",
                    auxiliary ? "aux" : "main", origin.x, origin.y, origin.z, axis.x, axis.y, axis.z,
                    shortest, distance, gain);
    return true;
}

bool PlaceProjection(const ModVehicleSpawnSource& setup, LO* vehicle, std::size_t lamp, VTXGLOB* vertex,
                     const glm::vec3& eye)
{
    std::fill_n(vertex, setup.beamIntensity > 0.f ? kVerticesPerLamp : kGroundVertices, VTXGLOB{});
    glm::mat4 mount(1);
    if (!FModVehicleMountTransform(setup, vehicle, kMountNames[lamp], mount)) return false;
    const glm::vec3 forward = glm::normalize(glm::vec3(mount[0]));
    const glm::vec3 left = glm::normalize(glm::vec3(mount[1]));
    const glm::vec3 up = glm::normalize(glm::vec3(mount[2]));
    const glm::vec3 origin = glm::vec3(mount[3]) + 3.0f * forward;
    const float reach = setup.headlightsRangeMetres * 100.0f;
    const auto surfaces = NearbySurfaces(vehicle, origin, reach);
    bool visible = false;
    if (setup.beamIntensity > 0.f)
    {
        visible = PlaceLens(mount, eye, reach, setup.beamIntensity, surfaces, vertex + kGroundVertices, false);
        glm::mat4 auxiliary(1.f);
        if (FModVehicleMountTransform(setup, vehicle, kAuxNames[lamp], auxiliary))
            visible |= PlaceLens(auxiliary, eye, reach, setup.beamIntensity, surfaces,
                                 vertex + kGroundVertices + kLensVertices, true);
    }
    if (surfaces.empty()) return visible;
    std::array<std::array<LightHit, kAcross>, kElevation.size()> hits{};
    for (std::size_t row = 0; row < hits.size(); ++row)
        for (int column = 0; column < kAcross; ++column)
        {
            const float across = 2.0f * float(column) / float(kAcross - 1) - 1.0f;
            const auto direction = glm::normalize(forward + .23f * across * left + kElevation[row] * up);
            LSG collision{};
            if (!PsoeHitTestLineObjects(0, origin, origin + reach * direction, surfaces, &collision)
                || !collision.psurf0 || collision.t0 <= 0.001f) continue;
            auto& hit = hits[row][column];
            hit.normal = glm::normalize(glm::vec3(collision.plane0));
            const float acrossFade = 1.0f - glm::smoothstep(.45f, 1.0f, std::abs(across));
            const float nearFade = glm::smoothstep(kElevation.front(), -.30f, kElevation[row]);
            const float farFade = 1.0f - glm::smoothstep(.45f, 1.0f, collision.t0);
            const float direct = glm::clamp(glm::dot(-direction, hit.normal), 0.0f, 1.0f);
            const float alpha = (setup.beamIntensity > 0.f ? 28.f : 52.f) * acrossFade * nearFade * farFade
                                * glm::smoothstep(.01f, .2f, direct);
            hit.pos = collision.pos0 + .6f * hit.normal;
            hit.color = (setup.beamIntensity > 0.f ? 0x00ffeed9u : 0x00b8e4ffu) | (uint32_t(alpha) << 24);
            hit.valid = true;
        }
    auto triangle = [&](const LightHit& a, const LightHit& b, const LightHit& c) {
        if (a.valid && b.valid && c.valid && SamePlane(a, b) && SamePlane(a, c)
            && ((a.color | b.color | c.color) >> 24))
        {
            const LightHit* corners[]{&a, &b, &c};
            for (int i = 0; i < 3; ++i)
            {
                vertex[i].pos = corners[i]->pos;
                vertex[i].normal = corners[i]->normal;
                vertex[i].rgbaA = vertex[i].rgbaB = corners[i]->color;
            }
            visible = true;
        }
        vertex += 3;
    };
    for (std::size_t row = 1; row < hits.size(); ++row)
        for (int column = 1; column < kAcross; ++column)
        {
            const auto& a = hits[row - 1][column - 1];
            const auto& b = hits[row - 1][column];
            const auto& c = hits[row][column - 1];
            const auto& d = hits[row][column];
            triangle(a, b, d);
            triangle(a, d, c);
        }
    return visible;
}

std::shared_ptr<GLOBSET> MakeProjectionMesh(int stride)
{
    static SHD shader = [] {
        SHD result;
        SHDPASS pass;
        pass.fTextured = false;
        pass.fBlend = true;
        pass.fFogBlack = true;
        pass.alpha = 0x48;  // Add source RGB scaled by its vertex alpha.
        pass.test = 0x53001; // GEQUAL with RGB_ONLY on alpha failure: never modify depth or destination alpha.
        result.apass.push_back(pass);
        result.cregs = 1;
        return result;
    }();
    auto mesh = std::make_shared<GLOBSET>();
    auto& glob = mesh->aglob.emplace_back();
    glob.fDraw = true;
    glob.grfMesh = 0x10;
    glob.rp3 = 9;
    glob.rp = Rp2FromRp3(glob.rp3);
    glob.rtck = -1;
    glob.sMRD = 1e10f;
    glob.uFog = 1.0f;
    const auto count = uint32_t(kMountNames.size() * stride);
    glob.avtx.resize(count);
    glob.aindex.reserve(count);
    for (uint32_t i = 0; i < count; ++i) glob.aindex.push_back(i);
    auto& batch = glob.asubglob.emplace_back();
    batch.pshd = &shader;
    batch.cvtx = uint32_t(count);
    batch.indexCount = uint32_t(count);
    return mesh;
}
}

void UpdateModVehicleHeadlightInput(const SW* world)
{
    auto* vehicle = Vehicle(world);
    if (!vehicle || !FModVehicleDriverActive(world, vehicle)) return;
    const auto* setup = SpawnSourceForVehicle(world, vehicle);
    if (!setup || setup->headlightsRangeMetres <= 0 || (g_joy.grfbtn & BTN_L3)
        || !GrfbtnTakePressed(GrfbtnPs2FromLibpad(BTN_R3))) return;
    s_headlights.enabled = !s_headlights.enabled;
    std::printf("vehicle headlights: %s %s\n", setup->id.c_str(), s_headlights.enabled ? "on" : "off");
}

void UpdateModVehicleHeadlightDraw(const SW* world)
{
    auto* vehicle = Vehicle(world);
    const auto* setup = SpawnSourceForVehicle(world, vehicle);
    if (!setup || !s_headlights.enabled || setup->headlightsRangeMetres <= 0)
    {
        ClearRecords();
        return;
    }
    for (std::size_t lamp = 0; lamp < kMountNames.size(); ++lamp) ProjectLamp(*setup, vehicle, lamp);
    s_headlights.drawing = true;
}

ModVehicleHeadlightDrawScope::ModVehicleHeadlightDrawScope(SCENE& scene, const SW* world, const glm::vec3& eye)
    : m_scene(scene)
{
    auto* vehicle = Vehicle(world);
    const auto* setup = SpawnSourceForVehicle(world, vehicle);
    if (!setup || !s_headlights.enabled || setup->headlightsRangeMetres <= 0) return;
    const int stride = setup->beamIntensity > 0.f ? kVerticesPerLamp : kGroundVertices;
    static std::shared_ptr<GLOBSET> meshes[2];
    auto& mesh = meshes[setup->beamIntensity > 0.f ? 1 : 0];
    if (!mesh) mesh = MakeProjectionMesh(stride);
    auto& glob = mesh->aglob.front();
    bool visible = false;
    for (std::size_t lamp = 0; lamp < kMountNames.size(); ++lamp)
        visible |= PlaceProjection(*setup, vehicle, lamp, glob.avtx.data() + lamp * stride, eye);
    if (!visible) return;

    SCENEGLOBSET instance;
    instance.pglobset = mesh;
    instance.fTransform = instance.fBounds = true;
    instance.posBounds = PosAloCenter(static_cast<ALO*>(vehicle));
    instance.sBoundsRadius = setup->headlightsRangeMetres * 100.0f + 300.0f;
    glob.posCenter = instance.posBounds;
    glob.sRadius = mesh->sRadius = instance.sBoundsRadius;
    instance.amatGlob.emplace_back(1.0f);
    instance.afVisible.push_back(1);
    if (!glob.pgl)
    {
        SCENE upload;
        upload.aglobset.push_back(instance);
        BuildSceneGpu(upload);
    }
    else UpdateGlobVerticesGpu(glob);
    if (!glob.pgl) return;
    SetGlobBoundsGpu(glob, glob.posCenter, glob.sRadius);
    if (scene.aglobset.size() == scene.aglobset.capacity()) InvalidateSceneLookups();
    scene.aglobset.push_back(std::move(instance));
    m_appended = true;
}

ModVehicleHeadlightDrawScope::~ModVehicleHeadlightDrawScope()
{
    if (m_appended) m_scene.aglobset.pop_back();
}
}
#else
namespace sly3
{
void UpdateModVehicleHeadlightInput(const SW*) {}
void UpdateModVehicleHeadlightDraw(const SW*) {}
ModVehicleHeadlightDrawScope::ModVehicleHeadlightDrawScope(SCENE& scene, const SW*, const glm::vec3&) : m_scene(scene) {}
ModVehicleHeadlightDrawScope::~ModVehicleHeadlightDrawScope() = default;
}
#endif
