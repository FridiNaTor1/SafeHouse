#pragma once
#include "host.h"
#include "../../tools/SlyForgeSDK/guest/include/sly/assets.h"
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace slyforge::commands::animationApi { struct Rig; }
namespace slyforge::commands::assetApi {
using Bytes = std::vector<uint8_t>;
using Files = std::vector<std::pair<std::string, Bytes>>;

struct Decoded {
    std::vector<std::array<float, 3>> positions;
    std::vector<uint32_t> indices;
    Bytes rgba;
    std::shared_ptr<const animationApi::Rig> rig;
};

// Bound to one authenticated guest instance before its first import. Retain
// the approved bytes across release, never reopen a path supplied by a guest.
class Store {
public:
    Store() = default;
    Store(const Store&) = delete;
    Store& operator=(const Store&) = delete;
    bool bind(const Files& files);
    // Construct an isolated replacement on the loader thread. No live handles
    // are touched, even when the last file fails validation.
    static std::shared_ptr<Store> stageReload(const Files& files);
    void swap(Store& other) noexcept { entries.swap(other.entries); }
    void clear() { entries.clear(); }
    void resetHandles() { for (auto& entry : entries) entry.release(); }
    Status dispatch(uint32_t op, const void* in, uint32_t n, void* out, uint32_t m);
    Status prepare(const void* in, uint32_t n, uint32_t m, Bytes& request);
    Status load(const Bytes& request);

    // Borrowed only for the current host call. Release and reload invalidate
    // these views. A retained asset must be copied or resolved again.
    bool view(uint64_t handle, const Decoded*& decoded, const sly::assets::Info*& info, const Bytes*& source) const {
        decoded = nullptr;
        info = nullptr;
        source = nullptr;
        for (const auto& entry : entries) {
            if (!handle || entry.handle != handle || !entry.info.ready) continue;
            decoded = &entry.data;
            info = &entry.info;
            source = &entry.source;
            return true;
        }
        return false;
    }
    const Bytes* wave(uint64_t handle) const {
        const Decoded* decoded;
        const sly::assets::Info* info;
        const Bytes* source;
        return view(handle, decoded, info, source) && info->role == sly::assets::Audio ? source : nullptr;
    }
private:
    struct Entry {
        std::string id;
        Bytes source;
        sly::assets::Handle handle{};
        sly::assets::Info info{};
        Decoded data;
        void release() {
            handle = 0;
            data = {};
            info = {info.role, unsigned(source.size())};
        }
    };
    std::vector<Entry> entries;
    Entry* lookup(const void* in);
};
} // namespace slyforge::commands::assetApi
