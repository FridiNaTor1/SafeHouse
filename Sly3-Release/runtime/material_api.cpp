#include "material_api.h"
#include "command_session.h"
#include "../rigid_mod_model.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <unordered_map>

namespace slyforge::commands::materialApi {
namespace {
namespace api = sly::material;
using Handle = api::Handle;
constexpr size_t MaxModBytes = 32u << 20, MaxWorldBytes = 128u << 20;
struct Map {
    Handle base{}, temporary{}, lease{};
    Handle effective() const { return lease ? temporary : base; }
};
struct Material {
    const Store* owner{};
    Handle handle{};
    Surface surface{};
    std::array<Map,api::RoleCount> maps{};
    size_t bytes() const { return 16u * surface.width * surface.height; }
};
struct Binding {
    Material* material;
    Handle lease, mesh;
    std::weak_ptr<sly3::MODRIGIDMODEL> model;
    size_t first, end;
};
// Only the game thread publishes changes or builds draw commands. One slot
// address stays stable for the whole lifetime of a material and all its leases.
std::array<Material,64> materials{};
std::unordered_multimap<const GLOBSET*, Binding> bindings;

bool unit(float f) { return std::isfinite(f) && f >= 0.f && f <= 1.f; }
bool valid(const api::Factors& f) {
    return unit(f.red) && unit(f.green) && unit(f.blue) && unit(f.alpha) &&
           unit(f.metallic) && unit(f.roughness) && unit(f.emission) && unit(f.normalScale);
}
template<typename T> T read(const void* input) {
    T value;
    std::memcpy(&value, input, sizeof value);
    return value;
}
Material* find(const Store* owner, Handle handle) {
    for (auto& m : materials) if (m.owner == owner && m.handle == handle) return &m;
    return nullptr;
}
void remove(Material& m) {
    std::erase_if(bindings, [&](const auto& item) { return item.second.material == &m; });
    bindingCount = unsigned(bindings.size());
    if (m.surface.atlas) retire(m.surface.atlas);
    m = {};
}

Status image(Session& s, Handle handle, const assetApi::Decoded*& decoded, const sly::assets::Info*& info) {
    const assetApi::Bytes* source{};
    if (!s.assets.view(handle, decoded, info, source)) return Status::Stale;
    if (info->role != sly::assets::Image || !info->width || !info->height ||
        info->width > api::MaxDimension || info->height > api::MaxDimension ||
        decoded->rgba.size() != 4u * info->width * info->height) return Status::Invalid;
    return Status::Ok;
}

// Pack equal-sized maps as four tiles of a single, private RGBA8 texture.
// This preserves the renderer's single sampler, array and bindless paths.
// No source pointer is retained across the commit or an asset release.
Status remap(Session& s, Material& m, const std::array<Map,api::RoleCount>& maps, bool apply) {
    unsigned width = 0, height = 0;
    std::array<const assetApi::Decoded*,api::RoleCount> images{};
    for (unsigned i = 0; i < maps.size(); ++i) {
        if (!maps[i].effective()) continue;
        const sly::assets::Info* info{};
        if (auto rc = image(s, maps[i].effective(), images[i], info); rc != Status::Ok) return rc;
        if (width && (width != info->width || height != info->height)) return Status::Invalid;
        width = info->width;
        height = info->height;
    }
    const size_t bytes = 16u * width * height;
    size_t world = bytes, mod = bytes;
    for (const auto& other : materials) if (&other != &m) {
        world += other.bytes();
        if (other.owner == m.owner) mod += other.bytes();
    }
    if (mod > MaxModBytes || world > MaxWorldBytes) return Status::Limit;
    if (!apply) return Status::Ok;
    uint32_t atlas{};
    if (bytes) {
        std::vector<uint8_t> pixels(bytes);
        constexpr uint8_t defaults[][4] = {
            {255,255,255,255}, {128,128,255,255}, {255,255,255,255}, {0,0,0,255}
        };
        for (unsigned i = 0; i < images.size(); ++i) {
            for (unsigned y = 0; y < height; ++y) {
                auto* dst = pixels.data() + ((i / 2 * height + y) * 2 + i % 2) * width * 4;
                if (images[i]) std::memcpy(dst, images[i]->rgba.data() + 4 * y * width, 4 * width);
                else for (unsigned x = 0; x < width; ++x) std::memcpy(dst + 4 * x, defaults[i], 4);
            }
        }
        atlas = upload(width * 2, height * 2, pixels.data());
        if (!atlas) return Status::Internal; // Keep the last working texture on upload failure.
    }
    if (m.surface.atlas) retire(m.surface.atlas);
    m.surface = {m.surface.factors, atlas, width, height};
    m.maps = maps;
    return Status::Ok;
}

Status change(Session& s, Store* owner, uint32_t op, const void* input, size_t size, Handle ticket) {
    if (!(s.rights & MaterialWrite)) return Status::Denied;
    constexpr size_t lengths[] = {sizeof(api::Factors), sizeof(api::Change), sizeof(api::Finish),
        sizeof(api::Texture), sizeof(api::Binding), sizeof(Handle), sizeof(api::Texture), sizeof(Handle)};
    if (op < 220 || op > 227) return Status::Unsupported;
    if (!input || size != lengths[op-220]) return Status::Invalid;
    if (op == 220) {
        auto factors = read<api::Factors>(input);
        if (!valid(factors)) return Status::Invalid;
        if (!prepareRenderer()) return Status::Unsupported;
        Material* slot{};
        unsigned owned = 0;
        for (auto& m : materials) {
            if (m.owner == owner) ++owned;
            if (!m.owner && !slot) slot = &m;
        }
        if (!slot || owned >= api::MaxMaterials) return Status::Limit;
        if (ticket) *slot = {owner, ticket, {factors}};
        return Status::Ok;
    }
    const auto handle = read<Handle>(input);
    if (!handle) return Status::Invalid;
    if (op == 227) {
        for (auto& m : materials) if (m.owner == owner) {
            auto maps = m.maps;
            for (auto& map : maps) if (map.lease == handle) {
                map.lease = map.temporary = 0;
                return remap(s, m, maps, ticket != 0);
            }
        }
        return Status::Stale;
    }
    auto* material = find(owner, handle);
    if (!material) {
        if (op == 225) {
            for (auto it = bindings.begin(); it != bindings.end(); ++it) {
                const auto& b = it->second;
                if (b.material->owner == owner && b.lease == handle) {
                    if (ticket) {
                        bindings.erase(it);
                        bindingCount = unsigned(bindings.size());
                    }
                    return Status::Ok;
                }
            }
        }
        return Status::Stale;
    }
    auto& m = *material;
    if (op == 225) {
        if (ticket) remove(m);
        return Status::Ok;
    }
    if (op == 221) {
        auto factors = read<api::Change>(input).factors;
        if (!valid(factors)) return Status::Invalid;
        if (ticket) m.surface.factors = factors;
        return Status::Ok;
    }
    if (op == 222) {
        auto finish = read<api::Finish>(input);
        if (finish.reserved || !unit(finish.roughness)) return Status::Invalid;
        if (ticket) m.surface.factors.roughness = finish.roughness;
        return Status::Ok;
    }
    if (op == 224) {
        auto request = read<api::Binding>(input);
        if (request.reserved || !request.mesh) return Status::Invalid;
        auto model = s.scene.model(request.mesh);
        if (!model || !model->geometry) return Status::Stale;
        if (request.part >= model->parts.size()) return Status::Invalid;
        auto& part = model->parts[request.part];
        if (!model->sourcePrimitives.empty() || part.first >= part.end ||
            part.end > model->geometry->aglob.size()) return Status::Unsupported;
        unsigned owned = 0;
        for (const auto& [key, b] : bindings) {
            if (b.material->owner == owner) ++owned;
            if (key == model->geometry.get() && part.first < b.end && part.end > b.first)
                return Status::Conflict;
        }
        if (owned >= api::MaxBindings || bindings.size() >= 128) return Status::Limit;
        if (ticket) {
            bindings.emplace(model->geometry.get(), Binding{&m, ticket, request.mesh, model, part.first, part.end});
            bindingCount = unsigned(bindings.size());
        }
        return Status::Ok;
    }
    auto edit = read<api::Texture>(input);
    if (edit.reserved || edit.role >= api::RoleCount || (op == 226 && !edit.image)) return Status::Invalid;
    auto maps = m.maps;
    auto& map = maps[edit.role];
    if (map.lease) return Status::Conflict;
    if (op == 226) {
        map.temporary = edit.image;
        map.lease = ticket ? ticket : 1; // local candidate only, never published by prepare()
        // Restoring this map must always fit with the remaining tiles.
        if (m.surface.width) {
            const assetApi::Decoded* data{};
            const sly::assets::Info* info{};
            if (auto rc = image(s, edit.image, data, info); rc != Status::Ok) return rc;
            if (info->width != m.surface.width || info->height != m.surface.height) return Status::Invalid;
        }
    } else map.base = edit.image;
    return remap(s, m, maps, ticket != 0);
}
} // namespace

Status Store::prepare(Session& s, uint32_t op, const void* input, uint32_t n,
                      uint32_t output, std::vector<uint8_t>& bytes) {
    if (!(s.rights & MaterialWrite)) return Status::Denied;
    if (output != sizeof(Handle)) return Status::Invalid;
    auto rc = change(s, this, op, input, n, 0);
    if (rc == Status::Ok) {
        const auto* data = static_cast<const uint8_t*>(input);
        bytes.assign(data, data + n);
    }
    return rc;
}
Status Store::commit(Session& s, uint32_t op, const std::vector<uint8_t>& bytes, uint64_t ticket) {
    if (!ticket) return Status::Invalid;
    return change(s, this, op, bytes.data(), bytes.size(), ticket);
}
Status Store::query(Session& s, uint32_t op, const void* in, uint32_t n, void* out, uint32_t size) {
    if (!(s.rights & MaterialRead)) return Status::Denied;
    if (op != 235) return Status::Unsupported;
    if (!in || !out || n != sizeof(Handle) || size != sizeof(api::Parameters)) return Status::Invalid;
    auto* m = find(this, read<Handle>(in));
    if (!m) return Status::Stale;
    api::Parameters result{m->surface.factors, {}, 0, 0};
    for (const auto& [key, b] : bindings) if (b.material == m && !b.model.expired()) ++result.bindings;
    for (unsigned i = 0; i < m->maps.size(); ++i) {
        result.images[i] = m->maps[i].effective();
        if (m->maps[i].lease) result.overriddenMask |= 1u << i;
    }
    std::memcpy(out, &result, sizeof result);
    return Status::Ok;
}
void Store::clear() {
    for (auto& m : materials) if (m.owner == this) remove(m);
}
void Store::tick(Session& s, float) {
    std::erase_if(bindings, [&](const auto& item) {
        const auto& b = item.second;
        return b.material->owner == this && (b.model.expired() || s.scene.model(b.mesh) != b.model.lock());
    });
    bindingCount = unsigned(bindings.size());
    for (auto& m : materials) if (m.owner == this && m.surface.atlas) {
        auto maps = m.maps;
        bool dirty = false;
        for (auto& map : maps) {
            const assetApi::Decoded* data{};
            const sly::assets::Info* info{};
            if (map.base && image(s, map.base, data, info) != Status::Ok) {
                map.base = 0;
                dirty = true;
            }
            if (map.lease && image(s, map.temporary, data, info) != Status::Ok) {
                map.lease = map.temporary = 0;
                dirty = true;
            }
        }
        if (dirty && remap(s, m, maps, true) != Status::Ok) remap(s, m, {}, true);
    }
}
const Surface* lookup(const GLOBSET* geometry, size_t glob) {
    const auto [first, end] = bindings.equal_range(geometry);
    for (auto it = first; it != end; ++it) {
        const auto& b = it->second;
        if (glob >= b.first && glob < b.end && !b.model.expired()) return &b.material->surface;
    }
    return nullptr;
}
} // namespace slyforge::commands::materialApi
