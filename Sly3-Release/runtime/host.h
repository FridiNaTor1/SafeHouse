#pragma once

#include <array>
#include <cstdint>
#include <string_view>
#include <thread>
#include <unordered_map>

namespace slyforge {
enum class Status : int32_t {
    Ok = 0, Unsupported = -1, Denied = -2, Invalid = -3, Stale = -4,
    NotReady = -5, Limit = -6, Internal = -8, Busy = -9, Conflict = -11
};
enum class Phase { Disabled, Initializing, Ready, WorldReady, Unloading, Stopping, Stopped };
enum Permission : uint32_t {
    Basic = 1, WorldRead = 2, HudWrite = 4, AbilityControl = 16, VehicleControl = 32,
    PlayerRead = 64, EntityRead = 128, HudPanel = 256, UiMenu = 512,
    CameraRead = 1024, CameraWrite = 2048, UiDraw = 4096, UiInput = 8192, GadgetRead = 16384
};
struct Context {
    uint64_t session{}, owner{}, epoch{};
};
struct Position { float x{}, y{}, z{}; };
struct EntityState {
    static constexpr uint32_t Controlled = 1, DrivenVehicle = 2, HasVelocity = 4;
    int32_t oid{}, cid{};
    uint32_t flags{};
    Position position{}, velocity{};
};
static_assert(sizeof(EntityState) == 36);
struct StockGadget {
    uint32_t owned{}, assignedMask{}, heldMask{}, acceptedSerial{};
};
struct CameraView {
    Position position{}, forward{}, up{};
    float fovY{};
};
struct World {
    uint64_t handle{};
    int32_t record{-1};
};

// For engine-thread adapters only. Neither grants nor contexts are guest inputs.
// World changes revoke all scoped grants, even for an in-place restart.
class Host {
public:
    static constexpr uint32_t Version = 1; // major << 16 | minor
    static constexpr size_t MaxMessage = 48;
    static constexpr uint32_t MaxCalls = 128;
    Host() = default;
    Host(const Host&) = delete;
    Host& operator=(const Host&) = delete;
    ~Host() { stop(); }

    Status start();
    Status loadWorld(int32_t record);
    Status unloadWorld();
    Status stop();
    Phase phase() const { return onThread() ? state : Phase::Disabled; }

    Status grant(uint32_t requested, uint32_t approved, Context& result);
    // Private to the engine inspector. No requested permissions or guest callbacks.
    Status grantInspector(Context& result);
    // Only the engine can stage a replacement. It inherits the current
    // grant set and gets fresh, non-transferable world handles.
    Status stageReplacement(Context current, Context& candidate);
    Status commitReplacement(Context current, Context candidate);
    Status revoke(Context who);
    bool canInvoke(Context who);
    Status authorizeUi(Context who, Permission permission);
    // Drawing can happen after endFrame. Check ownership without charging an import.
    bool ownsUi(Context who);
    // A generation names a single host execution window, not a game frame
    // number (which can repeat during interpolation or after transitions).
    uint64_t frameSerial() const { return frameId; }
    Status beginFrame();
    Status endFrame();
    Status version(Context who, uint32_t& result);
    Status world(Context who, World& result);
    Status checkWorld(Context who, uint64_t handle);
    // Activation serials are engine-only. A guest receives its own identifier.
    Status samplePlayer(uint64_t activation, Position position);
    Status samplePlayerState(uint64_t activation, EntityState sample);
    Status getPlayer(Context who, uint64_t& result);
    Status getPosition(Context who, uint64_t handle, Position& result);
    Status getEntityState(Context who, uint64_t handle, EntityState& result);
    // Check an opaque actor handle against the live add serial before a queued write.
    Status checkActivation(Context who, uint64_t handle, uint64_t liveSerial);
    // The adapter runs on the game thread after permission and quota checks.
    // No script receives an actor pointer or a reference to progress data.
    using GadgetReader = bool (*)(uint32_t item, StockGadget& result);
    static constexpr uint32_t GadgetCount = 67;
    void bindGadgets(GadgetReader read);
    void acceptedGadget(uint32_t item);
    Status getGadget(Context who, uint32_t item, StockGadget& result);
    void sampleCamera(CameraView view);
    Status getCamera(Context, CameraView&);
    Status acquireCamera(Context, uint64_t& lease);
    Status acquireTimelineCamera(Context, uint64_t& lease);
    void releaseTimelineCamera(Context, uint64_t lease);
    Status acquireCameraMode(Context, bool freeView, uint64_t& lease);
    Status setCamera(Context, uint64_t lease, CameraView);
    Status setCameraFov(Context, uint64_t lease, float degrees);
    Status releaseCamera(Context, uint64_t lease);
    // Private to the engine. A zero value drops only the inspector's override.
    bool previewFov(float degrees);
    bool applyCamera(CameraView& view) const;
    Status setMessage(Context who, std::string_view text);
    std::string_view message() const;

private:
    struct Lease {
        uint64_t id{};
        CameraView view{};
        bool fixed{}, timeline{};
    };
    struct Principal {
        uint64_t owner{}, world{};
        uint32_t permissions{}, calls{};
        uint64_t replacing{}, player{};
        std::array<char, MaxMessage> pendingHud{};
        size_t pendingLength{};
        Lease lease{};
        uint64_t partner{}; // replacement during staging, retiring instance after commit
    };
    GadgetReader gadgetReader{};
    std::array<uint32_t, GadgetCount> gadgetSerial{};
    CameraView baseCamera{};
    float preview{};
    const Principal* cameraOwner() const;
    Status checkLease(Context, uint64_t, Principal*&);
    bool onThread() const { return thread == std::this_thread::get_id(); }
    Status issue(uint32_t permissions, Context& result, uint64_t replacing = 0);
    Status resolve(Context who, Principal*& result);
    Status authorize(Context who, Permission permission, Principal*& result);
    Status checkEntity(Context who, uint64_t handle);
    const std::thread::id thread = std::this_thread::get_id();
    Phase state{Phase::Disabled};
    uint64_t session{}, epoch{}, hudOwner{}, frameId{};
    int32_t record{-1};
    uint64_t controlled{};
    EntityState playerState{};
    bool inFrame{};
    // One entry per live grant. References remain valid when another mod is
    // added during staging. The inspector has a separate, read-only identity.
    std::unordered_map<uint64_t, Principal> owners;
    uint64_t inspectorOwner{};
    std::array<char, MaxMessage> hud{};
    size_t length{};
};
} // namespace slyforge
