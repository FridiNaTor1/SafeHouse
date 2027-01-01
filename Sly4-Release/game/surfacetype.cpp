#include "surfacetype.h"

#include "havok_native.h"
#include "havok_ps3_2011.h"
#include "hkx.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <array>
#include <span>
#include <string>
#include <unordered_map>

namespace cane::sly4 {
namespace {
constexpr uint32_t kSurfaceType = 0x2cc3f147u;   // HashName("SurfaceType")

bool hasKey(std::span<const uint8_t> bytes, uint32_t key) {
    const std::array<uint8_t, 4> le{uint8_t(key), uint8_t(key >> 8), uint8_t(key >> 16), uint8_t(key >> 24)};
    return std::search(bytes.begin(), bytes.end(), le.begin(), le.end()) != bytes.end() ||
           std::search(bytes.begin(), bytes.end(), le.rbegin(), le.rend()) != bytes.end();
}
}  // namespace

void SurfaceTypes::Load(const hp::Bytes& native, const std::vector<bphys::BodyCinfo>& bodies) {
    if (bodies.empty()) return;
    // (HKN1's physics table leaves out the bodies' hkpProperty arrays: read them from the retained packfile)
    const auto header = hp::hkn::header(native.data(), native.size());
    if (!header) return;
    if (!hasKey(std::span(native).subspan(header->nativeSize, header->tailSize), kSurfaceType)) return;
    uint32_t codec = 0;
    const auto file = hp::hkn::tailForm(native, &codec);
    const auto& layout = hp::hk::ps3Havok2011Layout();
    const auto doc = hp::hk::read(file, layout);
    std::unordered_map<std::string, uint8_t> byName;
    for (const auto* body : doc.all("hkpRigidBody", layout))
        if (const auto* props = body->get("properties"))
            for (const auto& prop : props->a) {
                if (!prop.st || uint32_t(prop.st->i("key")) != kSurfaceType) continue;
                const auto* value = prop.st->get("value");
                if (value && value->st) byName[body->s("name")] = uint8_t(value->st->i("data"));
            }
    for (const auto& body : bodies) {
        if (!body.shape || body.trigger) continue;
        if (const auto it = byName.find(body.name); it != byName.end()) {
            m_byShape[body.shape] = it->second;
            if (std::getenv("SLY4_COLLISION_DEBUG")) std::fprintf(stderr, "surface %s %d\n", body.name.c_str(), int(it->second));
        }
    }
}

uint8_t SurfaceTypes::Of(const bphys::World& world, bphys::BodyId id) const {
    const bphys::Body* b = world.body(id);
    if (!b || !b->shape) return 0;
    const auto it = m_byShape.find(b->shape);
    return it == m_byShape.end() ? 0 : it->second;
}

}  // namespace cane::sly4
