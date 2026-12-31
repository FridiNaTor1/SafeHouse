// Bentley's RC car: the entity class h_a273e6e4 (OffroadTruckSimple, ChickenTruckSimple, the vent cars).
//
// Retail (EBOOT): the definition parser FUN_00245a30 -> FUN_00244cf8 -> FUN_00244980 (the 0x410 definition object,
// vtable 0xb1bd20); the entity (0x5a0, constructor FUN_00247ab8, vtable 0xb1bd80). The car is an arcade drive on an
// hkpCharacterRigidBody (FUN_00247068): a list shape of a sphere (r = min(ColSize.x, ColSize.z) / 2, centre
// (0, r - h_08de1355, 0)) and a box (ColSize / 2 at (0, ColSize.y / 2, 0)), Mass, world up.
// Each frame:
//   vf4 0x24ba28 (before the physics step): FUN_0024a4d0 the drive (throttle, turbo, steering, wall turn, speed),
//     FUN_0024a2e0 the gun, FUN_00249c18 the reticle, FUN_00248bb0 the lifetime's drive states, FUN_00248958 the
//     turbo script's, FUN_00248470 gravity and the body's velocities (the angular one from the wanted orientation);
//   the physics step;
//   vf5 0x24c230 (after it): the entity matrix = the body's, the velocity's change by the step limited to 5 m/s^2,
//     FUN_0024bd80 the support (supported / sliding / air, the surface normal, the step push), the wanted orientation
//     = the entity's, the wall normal (the contact callback 0x24ddd0's sum of the steep contacts' normals);
//   vf12 0x24d6b0 -> FUN_0024c860: the tilt (the up axis to the surface normal and the lean, at most 45 deg off
//     world up; in the air past 0.4 s back to world up at 45 deg/s).
// The port runs post -> tilt -> pre in Player::Update; the job's physics step follows (Actors::StepPhysics).
#pragma once

#include <cstdint>
#include <functional>
#include <string>

#include "../../ape-common/physics/bphys.h"
#include "../../ape-common/xmbl.h"

namespace cane::sly4 {

struct PlayerInput;

// FUN_00244cf8's settings (runtime definition offsets in brackets)
struct RcCarDef {
    bool valid = false;
    std::string name;
    float mass = 10;                                      // [0x310] Mass
    float colSize[3]{0.6f, 0.4f, 0.9f};                   // [0x320] ColSize
    float sphereSink = 0.2f;                              // [0x330] h_08de1355
    float gravityScalar = 1.0f;                           // [0x374] h_cedd3816
    float maxSpeed = 6.7f;                                // [0x378] MaxSpeed
    float accelInterp = 0.3f;                             // [0x37c] h_34fdb56b
    float maxAccel = 10;                                  // [0x380] maxAcceleration
    float turboSpeed = 16;                                // [0x384] h_8659c161
    float turboInterp = 0.5f;                             // [0x388] h_b2858f69
    float turboAccel = 20;                                // [0x38c] h_80bf8e06
    bool turboEnabled = false;                            // [0x390] h_48bc6763
    float coastDecel = 5;                                 // [0x394] h_f477b0ac
    float airDecel = 0.3f;                                // [0x398] h_985f9b85
    float brakeDecel = 15;                                // [0x39c] h_985f5d44
    float steerAngle[3]{12, 9, 2};                        // [0x3a4] h_7701a7e3 / h_b4da8649 / h_69458c5c (deg)
    float steerRate[3]{60, 40, 10};                       // [0x3b0] h_bced0d42 / h_2d820fe8 / h_e0c6d2dd (deg/s)
    float turboMinPower = 0;                              // [0x3bc] h_f153d684
    float turboStartCost = 15;                            // [0x3c0] h_834837a3
    float turboDrain = 50;                                // [0x3c4] h_281281d6 (per second)
    float wallTurnRate[3]{45, 240, 720};                  // [0x3c8] h_c6b383e2 / h_df855e88 / h_0fcf303d (deg/s)
    std::string reticle;                                  // [0x3fc] h_6350bdb4 (FX_RCCarReticle)
    std::string turboScript, hornScript, disguiseDef;     // TurboScript, HornScript, DisguiseDef
    void Read(const ape::XmbNode& node);
};

class RcCar {
public:
    // what the car asks of its owner (the player / the job)
    struct Host {
        std::function<void(const char* state)> lifetime;           // the entity's lifetime state ("#hash" or a name)
        std::function<void*(const std::string& script)> start;     // a director bound to the car
        std::function<void(void*, const char* state)> state;
        std::function<void(void*)> end;
        std::function<float()> power;                               // the player's power (GameApp slot +0x10dc)
        std::function<void(float)> spend;                           // ... spent (the recharge held this frame)
        std::function<bool(void*, const char* state)> inState;      // the director is in that state
        std::function<bool()> ready;                                // the scripts can start (the host is set)
    };

    RcCar() = default;
    ~RcCar();
    RcCar(const RcCar&) = delete;
    RcCar& operator=(const RcCar&) = delete;

    // the body at the entity's place (yaw: +z forward at 0); filter: the player's collision filter
    bool Create(bphys::World& phys, const ape::XmbNode& def, const float pos[3], float yaw, uint32_t filter, Host host);
    void Destroy();
    // one frame: after the last physics step (vf5), the tilt (vf12), then the drive for the next step (vf4)
    void Update(float dt, const PlayerInput& in, bool control, const bphys::Vec3& gravity);

    const RcCarDef& Def() const { return m_def; }
    bphys::BodyId Body() const { return m_body; }
    // the entity's matrix (columns right, up, forward, position)
    void Matrix(float out[16]) const;
    const bphys::Vec3& Position() const { return m_pos; }
    const bphys::Vec3& Velocity() const { return m_vel; }
    const bphys::Vec3& Forward() const { return m_fwd; }
    bool Supported() const { return m_supported; }
    bool Sliding() const { return m_sliding; }
    bool Turbo() const { return m_turbo; }
    float Speed() const { return m_speed; }
    // the gun's fire request (FUN_0024a2e0: the weapon's +0x4f4 bit 30): R1 held once the car has run 0.25 s
    bool FireRequest() const { return m_fire; }
    void Place(const float pos[3], float yaw);

private:
    void post(float dt);
    void tilt(float dt);
    void drive(float dt, const PlayerInput& in);
    void scripts();
    void startScripts();
    void gravityAndVelocity(float dt, const bphys::Vec3& g);

    RcCarDef m_def;
    Host m_host;
    bphys::World* m_phys = nullptr;
    bphys::BodyId m_body = bphys::kNoBody;
    float m_sphereR = 0.3f;
    // the entity matrix (+0x60 right, +0x70 up, +0x80 forward, +0x90 position) and the wanted orientation (+0x450)
    bphys::Vec3 m_right{1, 0, 0}, m_up{0, 1, 0}, m_fwd{0, 0, 1}, m_pos;
    bphys::Vec3 m_wantRight{1, 0, 0}, m_wantUp{0, 1, 0}, m_wantFwd{0, 0, 1};
    bphys::Vec3 m_vel, m_prevVel;     // +0x4a0 the wanted / actual velocity, +0x490 the last frame's
    bphys::Vec3 m_leanVel;            // +0x1c0 (the tilt's last velocity)
    float m_lean = 0;                 // +0x1d0
    float m_tiltRate = 90;            // +0x200 (deg/s)
    bphys::Vec3 m_normal{0, 1, 0};    // +0x1e0 the support's surface normal
    bool m_supported = false;         // +0x1f4
    bool m_sliding = false;           // +0x1f5
    float m_excess = 0;               // +0x1f0 (the surface's distance excess)
    float m_airTime = 0;              // +0x1f8
    float m_push = 0;                 // +0x1fc
    bphys::Vec3 m_wall;               // +0x4e0
    float m_throttle = 0;             // +0x1b0
    float m_speed = 0;                // +0x1b4
    float m_steer = 0;                // +0x1b8
    bool m_turbo = false;             // +0x4c0
    uint8_t m_dir = 0;                // +0x4c1 (0 idle, 1 forward, 2 backward)
    uint32_t m_lifeState = 0;         // +0x560
    uint32_t m_turboState = 0;        // +0x54c
    void* m_turboFx = nullptr;        // +0x548
    void* m_hornFx = nullptr;         // +0x154
    bool m_scriptsStarted = false;
    float m_fireT = 0;                // +0x564
    bool m_fire = false;
};

}  // namespace cane::sly4
