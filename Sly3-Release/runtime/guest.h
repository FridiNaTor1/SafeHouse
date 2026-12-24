#pragma once

#include "host.h"
#ifdef SLY_RUNTIME_BEHAVIOR
#include "../../tools/SlyForgeSDK/guest/include/sly/ui.h"
#endif

#include <memory>
#include <string>
#include <vector>
#include <utility>

namespace slyforge {
namespace behavior { struct StyleResult; struct MotionResult; struct GarageResult; struct PartLayout; }
// One world-scoped instance. Calls and destruction belong to Host's thread.
// A failed callback drops the instance and its grants immediately.
class Guest {
public:
    static constexpr int UpdateBudget = 100000;
    static constexpr unsigned MaxServiceCalls = 8;
    struct Traffic { uint64_t imports{}, services{}; };
    Traffic takeTraffic() { return std::exchange(traffic, {}); }
    uint64_t memoryBytes() const;
    explicit Guest(Host& host);
    ~Guest();
    Guest(const Guest&) = delete;
    Guest& operator=(const Guest&) = delete;
    struct Services {
        bool provide{};
        // Only direct grants, bound after content and edition validation.
        std::vector<std::pair<std::string,Guest*>> targets;
        // Set by the loader after the package id has been verified.
        std::string modId{};
        void* commandOwner{};
        int32_t (*command)(void*, Context, uint32_t, const void*, uint32_t, void*, uint32_t){};
    };
    bool load(std::vector<uint8_t> module, uint32_t requested, uint32_t approved, const Services* services=nullptr);
    // After the caller validates the replacement package and exact grants.
    // Code only. Asset, permission and service graph changes require restart.
    bool replaceCode(std::vector<uint8_t> module, bool* restartRequired = nullptr);
    bool alive() const { return bool(instance); }
    Status invoke(uint32_t method, uint32_t input, uint32_t& result);
#ifdef SLY_RUNTIME_BEHAVIOR
    bool debugPaused() const;
    // Sample after beginFrame, before update. Modal canvases expire next frame.
    void setUiInput(const ui::Input& input);
    // Borrow the owner snapshot only until the next update, clear or teardown.
    const ui::Canvas* uiCanvas() const;
    void clearUi();
    // Resolve registration privately before the host publishes assets.
    unsigned registration(bool testWorld, unsigned objectMode = 0);
    bool deckEnabled() const;
    const behavior::StyleResult* style() const;
    const behavior::PartLayout* layout() const;
    const behavior::MotionResult* motion() const;
    // Borrow only for this call. Successful reload and teardown invalidate it.
    const behavior::GarageResult* garage() const;
    // Called only by the native behavior scope. Its typed adapters validate the
    // game-specific ranges before applying the returned candidate.
    static bool dispatch(void* context, float dt, const void* input, unsigned bytes, void* output, unsigned outputBytes);
#endif
    enum class WorldEvent : uint32_t { Loaded = 1, Unloading = 2 };
    bool listens() const;
    bool notify(WorldEvent type);
    bool signal(uint32_t topic, uint32_t value, uint32_t detail);
    bool update(float dt);
    bool shutdown();
    // Drop a quarantined guest without invoking untrusted shutdown code.
    void abandon();
    const std::string& error() const { return diagnostic; }
private:
    bool instantiate(std::vector<uint8_t> module, uint32_t requested, uint32_t approved,
                     const Services* services, const Context* replacing);
    struct Instance;
    std::unique_ptr<Instance> instance;
    Host& host;
    Traffic traffic{};
    std::string diagnostic;
};
} // namespace slyforge
