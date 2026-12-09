#pragma once
// The fishing minigame: Fishy's "Catch Fish!" goal element h_bf16dc69, ported from the EBOOT.
//   config   FUN_00330c88 (the element's children) -> FUN_00330958 (the 0xb60 object, vtable 0xb1eab0; the config at
//            +0xa20, the code's param[0x18])
//   start    FUN_003b39a8: the spawner group (h_9d597cd8) enabled with the spawn callback FUN_003b77d8 (a 0x40 record
//            a fish), the magnet (EntityDef MagnetA) on a Havok body at the group's frame, the fishing camera (vtable
//            0xb13c58) from the level camera h_7d22bc63 (Camera_FishingAStart): its axes, its height, on the line
//            through the magnet's point (OFFSET in the magnet's frame); the counter HUD (h_521131d6 "%d" / total)
//   frame    FUN_003b6c30 (state 3): "activate" to the lifetime once every fish is there and 0.25 s passed; FUN_003b34b0
//            (the magnet follows its body), FUN_003b6420 (the camera's FOV h_0460bcbd while tracking, else FOV, eased by
//            FovInterp; its eye panned by PanInterp), FUN_003b5720 (the fish); FUN_003b6760 the stick -> the body's
//            velocity (dead zone / full / speed per axis), FUN_003b3298 the magnet's Idle / IdleFast clip by its speed
//   fish     FUN_003b5720: the nearest free fish within h_d19f7151 of the magnet in the x-z plane (FUN_003b55b8: its
//            point FUN_003b5170 = the fish + the group's rotation x h_9b49d0e5) is tracked (FUN_003b5388: OnEnterTrack,
//            MaxTrackTime); the track time grows to h_e965b9b4 through the low / med / high thresholds (FUN_003b4d24);
//            full: OnEnterCapture and the X prompt; Cross catches it (OnCaptureFish, the counter, the fish's "Death",
//            its flight to the magnet over h_a4c44a18 with a cosine ease, then gone; the last: OnCaptureLastFish and
//            the goal complete, FUN_00482d34); the capture time h_ae23bf2f running out or another single button with
//            Mechanic.Fishing.ExitCaptureOnSingleInput: onCaptureTimeout / onWrongButtonPressed; leaving the radius:
//            OnExitTrack + onExitTrackLow / Med / High (FUN_003b4a44), the fish cools down (h_660103cb); a tracked fish
//            rises h_e8f7013b x its track fraction above the group, turns at h_4a78c8ce (eased by h_810aa162) and moves
//            with TrackedMove (h_72bea0ef) instead of its IdleAnim. The events go to the magnet's lifetime, the
//            tracked fish's lifetime and the minigame's director (LifetimeScript CatchFishLifetime).
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "pad_state.h"
#include "world/world.h"
#include "xmbl.h"

namespace ape { class Director; }

namespace cane::sly4 {

class Critters;
class Player;

class Fishing {
public:
    static constexpr uint32_t kElement = 0xbf16dc69u;   // the goal element
    struct Host {
        world::World* world = nullptr;
        Player* player = nullptr;      // (the level's collision: the magnet's body)
        Critters* critters = nullptr;
        std::function<ape::Director*(const std::string& script)> startScript;
        std::function<void(const std::string& group, bool on)> enableSpawner;
        std::function<void()> complete;            // FUN_00482d34: the goal's element is done
        std::function<bool()> blocked;             // an IGC queued (GameApp +0x128214) or the game paused (FUN_0042c1d4)
        std::function<float(const char* name, float fallback)> tuning;
        std::function<void(const std::string&)> trace;
    };
    void Start(const ape::XmbNode& element, Host host);   // FUN_003b39a8
    void Stop();
    bool Active() const { return m_active; }
    // the spawner group's spawn callback (FUN_003b77d8): a spawned entity of the group is a fish
    void Spawned(const std::string& group, int entity);
    // pressed: the original's pad edge bits (0x80 Cross, 0x40 Circle, 0x20 Square, 0x10 Triangle ...)
    void Update(float dt, const ape::PadState& pad, uint32_t pressed);
    bool Camera(world::Mat4* out, float* fov) const;
    const std::string& Group() const { return m_cfg.group; }
    // (developers: the route pilot's fish command) the magnet, the fish to go for, the stick's axes, the prompt up
    bool PilotView(float magnet[3], float target[3], float ax[3], float az[3], bool* capture) const;

private:
    struct Config {   // the object's +0xa20 (FUN_00330c88's locals)
        std::string group, lifetime;      // +0 h_9d597cd8, +4 LifetimeScript
        bool autoCapture = false;         // +8 h_60fc5d53
        int count = 0;                    // +0xc h_e2ab5482
        std::string captureStr;           // +0x10 captureStr
        std::string promptHud, counterHud;   // +0x54 h_b908b96b, +0x58 h_521131d6
        float dead[2]{0, 0}, full[2]{0, 0}, speed[2]{0, 0};   // +0x5c h_e3848d9f, +0x64 h_e3848cb1, +0x6c h_2443dee4
        float camOffset[3]{0, 0, 0};      // +0x80 OFFSET
        std::string cameraName;           // +0xa0 h_7d22bc63
        float easeIn = 1, easeOut = 0.25f, panInterp = 0.15f, fov = 50, fovInterp = 0.4f, trackFov = 25;
        std::string magnetDef;            // +0xc0
        float fastSpeed = 10;             // +0xc4 h_25dc2804
        float height = 0;                 // +0xcc h_1f434eec: the magnet's height above the group (RPCS3 fish2: 5.0)
        std::string idleClip, fastClip;   // +0xd0 h_bc0fa89f, +0xd4 h_708ace28
        float point[3]{0, 0, 0}, offset[3]{0, 0, 0};   // +0xe0 h_9b49d0e5, +0xf0 h_c629c924
        float radius2 = 3.4028235e38f;    // +0x100 h_d19f7151 (squared)
        float rise = 0, trackTurn = 1, turnInterp = 0.1f, captureTime = 0, cooldown = 0, flight = 0;   // +0x104..+0x118
        std::string moveClip, trackClip;  // +0x11c IdleAnim, +0x120 h_72bea0ef
        float thresholds[3]{0, 0, 0};     // +0x130 low / med / high (0..1)
        float trackTime = 0;              // +0x13c h_e965b9b4
    };
    struct Fish {   // the 0x40 record
        float q0[4]{0, 0, 0, 1};   // +0x00 its rotation in the magnet's frame at the catch
        float p0[3]{0, 0, 0};      // +0x10 its position in the magnet's frame at the catch
        int entity = -1;           // +0x20
        float timer = 0;           // +0x24
        float turn = 1, turnTarget = 1;   // +0x28 / +0x2c
        int state = 0;             // +0x30: 0 free, 1 cooling, 2 caught (flying to the magnet)
    };
    void read(const ape::XmbNode& element);
    void send(world::Entity* e, uint32_t state, const char* name);   // FUN_004cfa08 on an entity's lifetime
    void sendAll(uint32_t state, const char* name);                  // the magnet, the tracked fish, the director
    void exitTrack(bool captured, bool single, bool timeout);        // FUN_003b4a44
    void thresholds(float fraction);                                 // FUN_003b4d24
    void enterTrack();                                               // FUN_003b5388
    bool trackPoint(int entity, float out[3]) const;                 // FUN_003b5170
    int nearest() const;                                             // FUN_003b55b8
    int nearestAny() const;
    void moveMagnet(float dt, const ape::PadState& pad);             // FUN_003b6760 + the body's step
    void magnetClip();                                               // FUN_003b3298
    void updateCamera(float dt);                                     // FUN_003b6420
    void fishFrame(float dt, uint32_t pressed);                      // FUN_003b5720
    void showCounter();
    world::Entity* magnet() const;

    Host m_host;
    Config m_cfg;
    bool m_active = false;
    std::vector<Fish> m_fish;
    int m_tracked = -1;        // +0x84: the tracked record (index)
    int m_level = -1;          // +0x88: the threshold reached
    int m_caught = 0;          // +0x90
    float m_captureTimer = 0;  // +0x8c
    bool m_activated = false;  // +0x95
    float m_activateDelay = 0.25f;   // +0x98
    bool m_tracking = false;   // +0x7c
    int m_magnet = -1;         // +0x68
    float m_body[3]{0, 0, 0}, m_vel[3]{0, 0, 0};   // the magnet's Havok body (+0x70): its position and velocity
    world::Mat4 m_groupFrame;  // the spawner group's frame (+0x80's transform)
    ape::Director* m_director = nullptr;   // +0x20
    // the fishing camera (+0x64): its axes from the start camera, its eye and FOV; the ease from the view before
    world::Mat4 m_cam, m_from;
    float m_camFov = 40, m_fromFov = 55, m_blend = 1;
};

}  // namespace cane::sly4
