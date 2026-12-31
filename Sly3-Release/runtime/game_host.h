#pragma once

#include "host.h"
#ifdef SLY_RUNTIME_WASM
#include "guest.h"
#include "work_budget.h"
#include <filesystem>
#endif
#ifdef SLY_RUNTIME_BEHAVIOR
#include "behavior_bridge.h"
#include "command_session.h"
#include "../../tools/SlyForgeSDK/guest/include/sly/ui.h"
#include "dev_history.h"
#include <optional>
#endif

struct CAMERA;
struct SW;
namespace slyforge {
struct VehicleCard;
struct ArenaCard;
struct TestObject;
class GameHost {
public:
    GameHost();
    ~GameHost();
    bool worldReady(int record, bool testWorld);
    void beginSimulation(int frame);
    void update(float seconds);
    void unload();
    static std::string_view message();
#ifdef SLY_RUNTIME_BEHAVIOR
    friend TestObject* currentTestObject(SW* world);
    bool previewFov(float degrees) { return host.previewFov(degrees); }
    static std::shared_ptr<commands::assetApi::Store> stageReloadAssets(const commands::assetApi::Files&);
    dev::ReloadStatus reload(std::vector<uint8_t> code, int frame,
                             std::shared_ptr<commands::assetApi::Store> assets = {});
    void applyCamera(CAMERA&) const;
    static void acceptedGadget(uint32_t item);
    static bool uiEnabled();
    static std::vector<ArenaCard> arenaGallery();
    static bool openArena(std::string_view id, bool watch);
    static bool activePackage(std::string_view id, bool requireMap = false);
    bool preloadSea();
    static bool uiModal();
    static void sampleUi(const ui::Input& input);
    static void drawUi(void (*draw)(const ui::Canvas&));
    void track(dev::History&, const dev::Snapshot&);
    dev::Snapshot inspect(int frame, unsigned int serial, bool paused);
    static std::vector<VehicleCard> vehicles();
    static const behavior::PoseResult* pose(behavior::Kind kind, std::string_view key);
    static const behavior::MotionResult* motion(behavior::Kind kind, std::string_view key);
    static const behavior::StyleResult* style(std::string_view key);
    static const behavior::PanelResult* panel(behavior::Kind kind, std::string_view key);
#endif
private:
    Host host;
#ifdef SLY_RUNTIME_WASM
    WorkBudget budget;
    bool simulation{};
    uint64_t currentFrame{};
    struct Slot {
        Slot(Host& host, WorkBudget& budget, size_t index) : guest(host), budget(budget), index(index) {}
        Guest guest;
        WorkBudget& budget;
        const size_t index;
        bool active{};
#ifdef SLY_RUNTIME_BEHAVIOR
        commands::Session commands;
        std::optional<behavior::Scope> scope;
        bool simulation{}, failureReported{}, canvas{}, interactive{};
        std::optional<behavior::PanelResult> panel;
        void preparePanel();
        std::optional<behavior::PoseResult> pose;
        std::shared_ptr<TestObject> object;
        void preparePose(float seconds);
        unsigned completed{};
        bool dependencyStopped{};
        const char* stopReason() const;
        std::string kind, id, key, arenaTitle;
        int gadgetId = -1;
        void detach();
        // Slots are heap-stable and point only to earlier providers in load order.
        std::vector<Slot*> providers;
        bool usable();
#endif
    };
    std::vector<std::unique_ptr<Slot>> slots;
    bool start(std::vector<uint8_t> module, const std::string& kind, const std::string& key,
               uint32_t readGrants, int record, bool testWorld, const Guest::Services* services=nullptr,
               const std::filesystem::path& content = {}, bool extended = false, bool panelGranted = false, bool menuGranted = false);
#ifdef SLY_RUNTIME_BEHAVIOR
    ui::Input pendingUi{};
    static constexpr size_t NoRecipient = SIZE_MAX;
    size_t modal = NoRecipient, nextUi{};
    size_t arenaRecipient = NoRecipient;
    bool watchArena{};
    size_t uiRecipient();
    void releaseUi();
    Context inspector{};
    dev::History* history{};
    void reap();
    void replayAt(int frame);
    static bool dispatch(void*, float, const void*, unsigned, void*, unsigned);
#endif
#endif
};
} // namespace slyforge
