#pragma once
#include "host.h"
#include "../../tools/SlyForgeSDK/guest/include/sly/material.h"
#include <vector>

struct GLOBSET;
namespace slyforge::commands {
struct Session;

namespace materialApi {
class Store {
public:
    Store() = default;
    Store(const Store&) = delete;
    Store& operator=(const Store&) = delete;
    ~Store() { clear(); }
    Status prepare(Session&, uint32_t, const void*, uint32_t, uint32_t, std::vector<uint8_t>&);
    Status commit(Session&, uint32_t, const std::vector<uint8_t>&, uint64_t);
    Status query(Session&, uint32_t, const void*, uint32_t, void*, uint32_t);
    void clear();
    void tick(Session&, float);
};

// Game-thread renderer interface. Tokens never cross the guest ABI. The
// native draw scope keeps the geometry alive until this pass has finished.
struct Surface {
    sly::material::Factors factors;
    uint32_t atlas{}, width{}, height{};
};
inline bool rendererReady{};   // (this renderer can have the material program; prepareRenderer builds it)
bool prepareRenderer();        // the material program, built on first use; false: none here
inline unsigned bindingCount{};
const Surface* lookup(const GLOBSET* geometry, size_t glob);
uint32_t upload(unsigned width, unsigned height, const uint8_t* rgba);
void retire(uint32_t texture);
}
}
