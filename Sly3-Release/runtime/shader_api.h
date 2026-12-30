#pragma once

#include "dev_snapshot.h"
#include <nlohmann/json_fwd.hpp>
#include <atomic>
#include <chrono>
#include <functional>
#include <string_view>
#include <utility>

namespace slyforge::dev {
// Fixed RGBA8 scene input, RGB output. The fourth column is a constant bias.
using ShaderRows = std::array<std::array<float, 4>, 3>;
enum class ShaderBackend { Unavailable, OpenGL, Vulkan };

// Called only on the game's render/simulation thread. No graphics handles,
// shader strings or engine objects cross the development pipe.
void setShaderRenderer(ShaderBackend backend, bool (*prepare)());
const ShaderRows* activeShaderPass();

class ShaderQueue {
    using Clock = std::chrono::steady_clock;
    struct Pass {
        uint64_t owner{}, epoch{}, handle{};
        unsigned serial{};
        ShaderBackend backend{};
        ShaderRows rows{};
    } lease;
    struct Command {
        Pass pass;
        bool release{};
        Clock::time_point deadline{};
    } command;
    enum class Phase { Idle, Pending, Running, Done };
    std::atomic<Phase> phase{Phase::Idle};
    std::atomic<uint64_t> owner{1};
    std::function<bool()> connected;
    int result{};
    uint64_t frame{};
    int submit(Command request);
    void clear();
    friend const ShaderRows* activeShaderPass();
    friend void setShaderRenderer(ShaderBackend, bool (*)());
public:
    explicit ShaderQueue(std::function<bool()> probe = {}) : connected(std::move(probe)) {}
    ~ShaderQueue();
    void revoke() { ++owner; }
    void pump(const Snapshot&);
    std::string respond(const nlohmann::json& id, std::string_view method, const nlohmann::json& params,
                        uint64_t& next, uint64_t world, const Snapshot& pinned, const Snapshot& state,
                        std::chrono::milliseconds timeout);
};
}
