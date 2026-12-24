#pragma once
#include "host.h"
#include <vector>

namespace slyforge::commands {
struct Session;
namespace environmentApi {
// The address of a verified session's store identifies its layer and emitter
// ownership. Only the game thread mutates or reads these records.
class Store {
public:
    Store() = default;
    Store(const Store&) = delete;
    Store& operator=(const Store&) = delete;
    ~Store() { clear(); }
    Status prepare(Session&, uint32_t op, const void* input, uint32_t n,
                   uint32_t outputSize, std::vector<uint8_t>& bytes);
    Status commit(Session&, uint32_t op, const std::vector<uint8_t>& bytes, uint64_t ticket);
    Status query(Session&, uint32_t, const void*, uint32_t, void*, uint32_t) { return Status::Unsupported; }
    void tick(Session&, float dt);
    void clear();
};
void publish();
}
}
