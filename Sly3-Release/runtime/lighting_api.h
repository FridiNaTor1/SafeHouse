#pragma once
#include "host.h"
#include <vector>

namespace slyforge::commands::lightingApi {
// A store belongs to one game-thread command session. Its address remains
// stable for the lifetime of the slot, including code replacement.
class Store {
public:
    Store() = default;
    Store(const Store&) = delete;
    Store& operator=(const Store&) = delete;
    ~Store() { clear(); }
    Status dispatch(uint32_t op, const void* in, uint32_t n, void* out, uint32_t m);
    Status prepare(uint32_t op, const void* in, uint32_t n, uint32_t m, std::vector<uint8_t>& request);
    Status commit(uint32_t op, const std::vector<uint8_t>& request, uint64_t ticket);
    void clear();
};

// Called after native lights and vehicle lamps, before selecting forward lights.
void publish();
} // namespace slyforge::commands::lightingApi
