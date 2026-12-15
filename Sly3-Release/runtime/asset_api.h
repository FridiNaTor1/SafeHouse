#pragma once
#include "host.h"
#include "../../tools/SlyForgeSDK/guest/include/sly/assets.h"
#include <string>
#include <utility>
#include <vector>

namespace slyforge::commands::assetApi {
using Bytes = std::vector<uint8_t>;
using Files = std::vector<std::pair<std::string, Bytes>>;

struct Decoded {
    std::vector<std::array<float, 3>> positions;
    std::vector<uint32_t> indices;
    Bytes rgba;
};

// Bound to one authenticated guest instance before its first import. Retain
// the approved bytes across release, never reopen a path supplied by a guest.
class Store {
public:
    Store() = default;
    Store(const Store&) = delete;
    Store& operator=(const Store&) = delete;
    bool bind(const Files& files);
    void clear() { entries.clear(); }
    void resetHandles() { for (auto& entry : entries) entry.release(); }
    Status dispatch(uint32_t op, const void* in, uint32_t n, void* out, uint32_t m);
    Status prepare(const void* in, uint32_t n, uint32_t m, Bytes& request);
    Status load(const Bytes& request);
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
