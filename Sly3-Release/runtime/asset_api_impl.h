#pragma once
#include "asset_api.h"
#include "asset_limits.h"
#include "../../Libraries/cgltf/cgltf.h"
#include "animation_cook.h"
#include "story_wave.h"
#include "../../Libraries/miniz/miniz.h"
#include "../../editor/core/model.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <memory>

namespace slyforge::commands::assetApi {
namespace sdk = sly::assets;

inline bool validName(std::string_view id) {
    return !id.empty() && id.size() <= sdk::MaxId &&
        id.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_-") == id.npos;
}

inline bool Store::bind(const Files& files) {
    clear();
    if (files.size() > assetLimits::privateCount + 1) return false;
    std::vector<Entry> next;
    next.reserve(files.size());
    size_t remaining = assetLimits::privateBytes;
    unsigned custom = 0, builtIn = 0;
    for (const auto& [key, bytes] : files) {
        if (bytes.empty() || bytes.size() > assetLimits::fileBytes) return false;
        std::string_view id(key);
        auto role = sdk::Model;
        if (id == "attachment" || id == "body") {
            if (++builtIn > 1) return false;
        } else {
            if (++custom > assetLimits::privateCount || bytes.size() > remaining) return false;
            remaining -= bytes.size();
            if (id.ends_with(".png")) role = sdk::Image;
            else if (id.ends_with(".wav")) role = sdk::Audio;
            else if (!id.ends_with(".glb")) return false;
            id.remove_suffix(4);
            if (!assetLimits::privateId(id)) return false;
        }
        for (const auto& e : next) if (e.id == id) return false;
        auto& e = next.emplace_back();
        e.id = id;
        e.source = bytes;
        e.info.role = role;
        e.info.bytes = unsigned(bytes.size());
    }
    entries = std::move(next);
    return true;
}

inline Store::Entry* Store::lookup(const void* in) {
    sdk::Handle handle{};
    std::memcpy(&handle, in, sizeof handle);
    if (handle) for (auto& e : entries) if (handle == e.handle) return &e;
    return nullptr;
}

inline Status Store::dispatch(uint32_t op, const void* in, uint32_t n, void* out, uint32_t m) {
    if (!in || (m && !out)) return Status::Invalid;
    if (op == sdk::Resolve) {
        if (n != sizeof(sdk::Lookup) || m != sizeof(sdk::Handle)) return Status::Invalid;
        sdk::Lookup key;
        std::memcpy(&key, in, n);
        if (key.role != sdk::Model && key.role != sdk::Image && key.role != sdk::Audio) return Status::Invalid;
        const std::string_view name(key.id, sizeof key.id);
        const auto end = name.find('\0');
        const auto id = name.substr(0, end);
        if (!validName(id) || (end != name.npos && name.find_first_not_of('\0', end) != name.npos))
            return Status::Invalid;
        for (auto& e : entries) if (e.id == id) {
            if (key.role != e.info.role) return Status::Invalid;
            // A process-wide sequence prevents aliases on reload and across slots.
            static std::atomic<sdk::Handle> next{0xa500000000000001ULL};
            if (!e.handle) e.handle = next.fetch_add(1, std::memory_order_relaxed);
            std::memcpy(out, &e.handle, m);
            return Status::Ok;
        }
        return Status::Stale;
    }
    if (op != sdk::GetInfo && op != sdk::Release) return Status::Unsupported;
    if (n != sizeof(sdk::Handle) || m != (op == sdk::GetInfo ? sizeof(sdk::Info) : 0)) return Status::Invalid;
    auto* entry = lookup(in);
    if (!entry) return Status::Stale;
    if (op == sdk::GetInfo) std::memcpy(out, &entry->info, m);
    else entry->release();
    return Status::Ok;
}

inline Status Store::prepare(const void* in, uint32_t n, uint32_t m, Bytes& request) {
    if (!in || n != sizeof(sdk::Handle) || m != 8) return Status::Invalid;
    if (!lookup(in)) return Status::Stale;
    request.assign(static_cast<const uint8_t*>(in), static_cast<const uint8_t*>(in) + n);
    return Status::Ok;
}

inline Status decodeModel(const Bytes&, Decoded&, sdk::Info&);
inline Status decodeImage(const Bytes&, Decoded&, sdk::Info&);

inline Status decodeAsset(const Bytes& bytes, Decoded& data, sdk::Info& info) {
    if (info.role == sdk::Audio) return storyApi::validateWave(bytes);
    return info.role == sdk::Model ? decodeModel(bytes, data, info) : decodeImage(bytes, data, info);
}

inline std::shared_ptr<Store> Store::stageReload(const Files& files) {
    auto next = std::make_shared<Store>();
    if (!next->bind(files)) return {};
    bool hasPrivate = false;
    for (const auto& entry : next->entries) {
        if (entry.id == "body" || entry.id == "attachment") continue;
        // Decoding one at a time bounds peak memory. A new guest still has
        // to resolve and request its own resources after the swap.
        Decoded scratch;
        auto info = entry.info;
        if (decodeAsset(entry.source, scratch, info) != Status::Ok) return {};
        hasPrivate = true;
    }
    return hasPrivate ? next : nullptr;
}

inline Status Store::load(const Bytes& request) {
    if (request.size() != sizeof(sdk::Handle)) return Status::Invalid;
    auto* entry = lookup(request.data());
    if (!entry) return Status::Stale; // Released between request and commit.
    if (entry->info.ready) return Status::Ok;
    Decoded data;
    auto info = entry->info;
    auto status = decodeAsset(entry->source, data, info);
    if (status != Status::Ok) return status;
    if (info.role == sdk::Image) {
        // Compressed PNG size is a poor bound on resident pixels. Released
        // images immediately make room for a different scene's textures.
        size_t remaining = assetLimits::residentImageBytes;
        for (const auto& e : entries) remaining -= e.data.rgba.size();
        if (data.rgba.size() > remaining) return Status::Limit;
    }
    info.ready = 1;
    entry->data = std::move(data);
    entry->info = info;
    return Status::Ok;
}

inline Status decodeImage(const Bytes& bytes, Decoded& data, sdk::Info& info) {
    // stb_image accepts damaged CRCs and can inflate beyond the nominal
    // dimensions. Verify the complete PNG and exact scanline budget first.
    if (bytes.size() < 33 || std::memcmp(bytes.data(), "\x89PNG\r\n\x1a\n", 8)) return Status::Invalid;
    auto u32 = [&](size_t i) {
        return uint32_t(bytes[i]) << 24 | uint32_t(bytes[i+1]) << 16 |
               uint32_t(bytes[i+2]) << 8 | bytes[i+3];
    };
    Bytes compressed;
    size_t stride = 0;
    unsigned chunks = 0;
    bool end = false, pastData = false;
    for (size_t i = 8; i < bytes.size();) {
        if (++chunks > 1024) return Status::Limit;
        if (bytes.size() - i < 12 || end) return Status::Invalid;
        const auto size = u32(i);
        const auto* p = bytes.data() + i + 8;
        if (size > bytes.size() - i - 12 || mz_crc32(0, p-4, size+4) != u32(i+8+size)) return Status::Invalid;
        const std::string_view type(reinterpret_cast<const char*>(p-4), 4);
        if (i == 8) {
            if (size != 13 || type != "IHDR") return Status::Invalid;
            info.width = u32(i+8);
            info.height = u32(i+12);
            if (!info.width || !info.height) return Status::Invalid;
            if (info.width > 1024 || info.height > 1024) return Status::Limit;
            if (p[8] != 8 || (p[9] != 2 && p[9] != 6) || p[10] || p[11] || p[12]) return Status::Unsupported;
            stride = 1 + info.width * (p[9] == 6 ? 4 : 3);
        } else if (type == "IDAT") {
            if (pastData) return Status::Invalid;
            compressed.insert(compressed.end(), p, p+size);
        } else if (type == "IEND") {
            if (size || compressed.empty()) return Status::Invalid;
            end = true;
        } else {
            if (!(p[-4] & 32) || type == "acTL" || type == "fdAT" || type == "fcTL") return Status::Unsupported;
            pastData = !compressed.empty();
        }
        i += size + 12;
    }
    if (!end) return Status::Invalid;
    {
        Bytes scanlines(stride * info.height);
        mz_ulong n = mz_ulong(scanlines.size()), m = mz_ulong(compressed.size());
        if (mz_uncompress2(scanlines.data(), &n, compressed.data(), &m) != MZ_OK ||
            n != scanlines.size() || m != compressed.size()) return Status::Invalid;
    }
    cane::editor::model::Image image;
    if (!cane::editor::model::loadEmbeddedImage(bytes.data(), bytes.size(), 1024, image) ||
        unsigned(image.w) != info.width || unsigned(image.h) != info.height ||
        image.rgba.size() != info.width * info.height * 4) return Status::Invalid;
    data.rgba = std::move(image.rgba);
    return Status::Ok;
}

inline Status meshPart(const cgltf_primitive& part, const float transform[16], Decoded& data, sdk::Info& info) {
    if (part.type != cgltf_primitive_type_triangles || part.targets_count || part.has_draco_mesh_compression)
        return Status::Unsupported;
    const cgltf_accessor* positions = nullptr;
    for (size_t i = 0; i < part.attributes_count; ++i) {
        const auto& attr = part.attributes[i];
        if (attr.type != cgltf_attribute_type_position) continue;
        if (positions || attr.index) return Status::Invalid;
        positions = attr.data;
    }
    if (!positions || positions->type != cgltf_type_vec3 || positions->component_type != cgltf_component_type_r_32f ||
        positions->normalized || (part.indices && part.indices->normalized)) return Status::Invalid;
    const auto count = part.indices ? part.indices->count : positions->count;
    if (!count || count % 3) return Status::Invalid;
    if (info.parts >= 256 || positions->count > 65536 - info.vertices || count / 3 > 32768 - info.triangles)
        return Status::Limit;
    for (size_t i = 0; i < positions->count; ++i) {
        float p[3];
        if (!cgltf_accessor_read_float(positions, i, p, 3)) return Status::Invalid;
        auto& world = data.positions.emplace_back();
        for (size_t a = 0; a < 3; ++a) {
            const float v = transform[a] * p[0] + transform[a+4] * p[1] + transform[a+8] * p[2] + transform[a+12];
            if (!std::isfinite(v)) return Status::Invalid;
            world[a] = v;
            if (data.positions.size() == 1 || v < info.min[a]) info.min[a] = v;
            if (data.positions.size() == 1 || v > info.max[a]) info.max[a] = v;
        }
    }
    for (size_t i = 0; i < count; ++i) {
        const auto index = part.indices ? cgltf_accessor_read_index(part.indices, i) : i;
        if (index >= positions->count) return Status::Invalid;
        data.indices.push_back(info.vertices + uint32_t(index));
    }
    ++info.parts;
    info.vertices += unsigned(positions->count);
    info.triangles += unsigned(count / 3);
    return Status::Ok;
}

inline Status decodeModel(const Bytes& bytes, Decoded& data, sdk::Info& info) {
    auto u32 = [&](size_t i) {
        uint32_t v;
        std::memcpy(&v, bytes.data() + i, sizeof v);
        return v;
    };
    if (bytes.size() < 32 || bytes.size() % 4 || u32(8) != bytes.size()) return Status::Invalid;
    const auto jsonSize = u32(12);
    if (jsonSize % 4 || jsonSize > bytes.size() - 28 || u32(20+jsonSize) != bytes.size() - 28 - jsonSize)
        return Status::Invalid;
    if (jsonSize > 256 * 1024) return Status::Limit;
    if (!nlohmann::json::accept(bytes.data()+20, bytes.data()+20+jsonSize)) return Status::Invalid;
    size_t budget = 8 * 1024 * 1024;
    cgltf_options opt{};
    opt.type = cgltf_file_type_glb;
    opt.memory.user_data = &budget;
    opt.memory.alloc_func = [](void* user, size_t n) -> void* {
        auto& left = *static_cast<size_t*>(user);
        if (n > left) return nullptr;
        left -= n;
        return std::malloc(n);
    };
    opt.memory.free_func = [](void*, void* p) { std::free(p); };
    cgltf_data* raw = nullptr;
    const auto result = cgltf_parse(&opt, bytes.data(), bytes.size(), &raw);
    if (result != cgltf_result_success)
        return result == cgltf_result_out_of_memory ? Status::Limit : Status::Invalid;
    std::unique_ptr<cgltf_data, decltype(&cgltf_free)> guard(raw, cgltf_free);
    auto& d = *raw;
    if (!d.asset.version || std::strcmp(d.asset.version, "2.0") || !d.bin || !d.bin_size ||
        d.buffers_count != 1 || d.buffers[0].uri || d.buffers[0].size > d.bin_size ||
        d.bin_size - d.buffers[0].size > 3) return Status::Invalid;
    if (d.extensions_required_count) return Status::Unsupported;
    if (d.nodes_count > 512 || d.meshes_count > 256 || d.accessors_count > 2048) return Status::Limit;
    for (size_t i = 0; i < d.images_count; ++i) {
        const auto& image = d.images[i];
        if (image.uri && !std::string_view(image.uri).starts_with("data:image/")) return Status::Unsupported;
        if (bool(image.uri) == bool(image.buffer_view)) return Status::Invalid;
    }
    for (size_t i = 0; i < d.buffer_views_count; ++i) {
        const auto& v = d.buffer_views[i];
        if (v.has_meshopt_compression) return Status::Unsupported;
        if (v.buffer != d.buffers || v.offset > v.buffer->size || !v.size || v.size > v.buffer->size - v.offset ||
            (v.stride && (v.stride % 4 || v.stride > 252))) return Status::Invalid;
    }
    for (size_t i = 0; i < d.accessors_count; ++i) {
        const auto& a = d.accessors[i];
        if (a.is_sparse || !a.buffer_view) return Status::Unsupported;
        const auto unit = cgltf_component_size(a.component_type), elem = cgltf_calc_size(a.type, a.component_type);
        const auto& v = *a.buffer_view;
        if (!unit || !elem || !a.count || a.offset > v.size || (v.offset + a.offset) % unit ||
            a.stride < elem || elem > v.size - a.offset || a.count - 1 > (v.size - a.offset - elem) / a.stride)
            return Status::Invalid;
    }
    // Validate the graph before exposing BIN. Check actual indices once per
    // decoded part, within the active-scene limits. Never call a URI loader.
    if (cgltf_validate(raw) != cgltf_result_success) return Status::Invalid;
    d.buffers[0].data = const_cast<void*>(d.bin);
    const auto* scene = d.scene ? d.scene : d.scenes_count ? d.scenes : nullptr;
    if (!scene || !scene->nodes_count || scene->nodes_count > d.nodes_count) return Status::Invalid;
    std::vector<cgltf_node*> pending(scene->nodes, scene->nodes + scene->nodes_count);
    std::vector<bool> visited(d.nodes_count);
    while (!pending.empty()) {
        const auto* node = pending.back();
        pending.pop_back();
        auto index = size_t(node - d.nodes);
        if (visited[index] || node->children_count > d.nodes_count - pending.size()) return Status::Invalid;
        visited[index] = true;
        for (size_t i = 0; i < node->children_count; ++i) pending.push_back(node->children[i]);
        if (!node->mesh) continue;
        if (node->has_mesh_gpu_instancing) return Status::Unsupported;
        float matrix[16];
        cgltf_node_transform_world(node, matrix);
        for (size_t i = 0; i < node->mesh->primitives_count; ++i) {
            auto status = meshPart(node->mesh->primitives[i], matrix, data, info);
            if (status != Status::Ok) return status;
        }
    }
    return info.triangles ? animationApi::cook(d, data.rig) : Status::Invalid;
}

} // namespace slyforge::commands::assetApi
