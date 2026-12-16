#include "lighting_api.h"
#include "../../tools/SlyForgeSDK/guest/include/sly/lighting.h"
#include "../gl.h"
#include "../light.h"
#include "../renderer.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace slyforge::commands::lightingApi {
namespace {
namespace api = sly::light;

// The engine keys world lights by address. Keep storage stable and bounded
// across releases, reloads and world resets. Only the game thread uses it.
struct Slot {
    const Store* owner{};
    api::Handle handle{};
    api::Point point{};
    bool published{};
};
std::array<Slot, api::MaxPerWorld> slots{};

bool valid(const api::Point& p) {
    auto coordinate = [](float f) { return std::abs(f) <= api::MaxCoordinate; };
    auto channel = [](float f) { return f >= 0.f && f <= 1.f; };
    return coordinate(p.position.x) && coordinate(p.position.y) && coordinate(p.position.z) &&
           p.radius >= api::MinRadius && p.radius <= api::MaxRadius &&
           channel(p.red) && channel(p.green) && channel(p.blue) && (p.red > 0 || p.green > 0 || p.blue > 0) &&
           p.intensity > 0.f && p.intensity <= api::MaxIntensity;
}

Status check(const Store* owner, uint32_t op, const void* input, size_t size, Slot*& slot, api::Point& point) {
    if (!input) return Status::Invalid;
    if (op == 121) {
        if (size != sizeof point) return Status::Invalid;
        std::memcpy(&point, input, size);
        if (!valid(point)) return Status::Invalid;
        unsigned owned = 0, pending = 0;
        for (auto& s : slots) {
            if (s.owner == owner) ++owned;
            if (s.owner && !s.published) ++pending;
            if (!s.owner && !slot) slot = &s;
        }
        // Existing world and vehicle lights keep their native context slots.
        if (!slot || owned >= api::MaxPerMod || WorldLights().actx.size() + pending >= 256)
            return Status::Limit;
        return Status::Ok;
    }
    if (op != 122 && op != 123) return Status::Unsupported;
    if (size != (op == 122 ? sizeof(api::Change) : sizeof(api::Handle))) return Status::Invalid;
    api::Handle handle;
    std::memcpy(&handle, input, sizeof handle);
    if (op == 122) {
        std::memcpy(&point, static_cast<const uint8_t*>(input) + sizeof handle, sizeof point);
        if (!valid(point)) return Status::Invalid;
    }
    for (auto& s : slots) if (s.owner == owner && s.handle == handle) {
        slot = &s;
        return Status::Ok;
    }
    return Status::Stale;
}
} // namespace

Status Store::dispatch(uint32_t op, const void*, uint32_t n, void* out, uint32_t m) {
    using namespace sly::render;
    if (op != 120) return Status::Unsupported;
    if (n || !out || m != sizeof(Capabilities)) return Status::Invalid;
    if (!g_gl.window || g_gl.renderWidth <= 0 || g_gl.renderHeight <= 0) return Status::NotReady;
    const Capabilities caps{
        FRendererVulkan() ? Vulkan : OpenGL, unsigned(g_gl.renderWidth), unsigned(g_gl.renderHeight),
        unsigned(std::max(g_gl.msaa, 1)), SceneRGBA8 | ForwardPointLights,
        api::MaxPerMod, api::MaxPerWorld, 4, 0
    };
    std::memcpy(out, &caps, sizeof caps);
    return Status::Ok;
}

Status Store::prepare(uint32_t op, const void* in, uint32_t n, uint32_t m, std::vector<uint8_t>& request) {
    if (m != sizeof(api::Handle)) return Status::Invalid;
    Slot* slot{};
    api::Point point{};
    auto status = check(this, op, in, n, slot, point);
    if (status != Status::Ok) return status;
    request.assign(static_cast<const uint8_t*>(in), static_cast<const uint8_t*>(in) + n);
    return Status::Ok;
}

Status Store::commit(uint32_t op, const std::vector<uint8_t>& request, uint64_t ticket) {
    if (!ticket) return Status::Invalid;
    Slot* slot{};
    api::Point point{};
    // Other sessions can take the last free slot between submission and commit.
    auto status = check(this, op, request.data(), request.size(), slot, point);
    if (status != Status::Ok) return status;
    if (op == 121) {
        slot->owner = this;
        slot->handle = ticket;
    } else if (op == 123) {
        slot->owner = nullptr;
        slot->handle = 0;
    }
    slot->point = point;
    return Status::Ok;
}

void Store::clear() {
    for (auto& slot : slots) if (slot.owner == this) {
        slot.owner = nullptr;
        slot.handle = 0;
        slot.point = {};
    }
}

void publish() {
    for (auto& slot : slots) {
        if (!slot.owner) {
            if (slot.published) SetWorldLight(&slot, LIGHTREC{}, LIGHTSEL{}, false, false);
            slot.published = false;
            continue;
        }
        const auto& p = slot.point;
        LIGHTREC record;
        record.kind = 1;
        record.dirOrPos = {p.position.x, p.position.y, p.position.z};
        record.distanceOffset = 1.f;
        record.distanceScale = -1.f / p.radius;
        record.angularOffset = .18f;
        record.angularScale = -.41f;
        record.rgba = glm::vec4(p.red, p.green, p.blue, 1.f) * p.intensity;
        LIGHTSEL selection;
        selection.pos = record.dirOrPos;
        selection.gConst = 255.f * p.intensity * std::max({p.red, p.green, p.blue});
        selection.gSlope = selection.gConst * record.distanceScale;
        selection.gBright = selection.gConst;
        selection.fShadow = 0;
        // The same forward selection as dynamic vehicle lamps. No static
        // rebake, shadow allocation, or modification of authored world lights.
        SetWorldLight(&slot, record, selection, false, true);
        slot.published = true;
    }
}
} // namespace slyforge::commands::lightingApi
