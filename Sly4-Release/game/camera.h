#pragma once
// The player's camera, ported from the original's own. The playable character is followed by the camera
// class with vtable 0xb13cb0 (RPCS3: the only camera on the manager's stack, [[0xf65ca0]+0x1281e0]+0x170, in Paris
// play), its parameters Camera.Default.* (FUN_000fd974; the character's camera component FUN_0011a608 holds them at
// +0xf8, the Camera.Follow.* block at +0x11c is for Follow camera volumes). Its frame:
//  - input (vtable +0x14, FUN_00102be8): the right stick turns the view (HorzInputRotScalar / VertInputRotScalar degrees
//    a second past AdjustJoyMin); else, the player moving faster than AdjustSqVelMin, the view turns behind him and to
//    AngleHome (HeadingInterp: a fraction a second from LowSpeedInterp at LowSpeed to HighSpeedInterp at HighSpeed, at
//    most MaxRate degrees a second); else, falling, it pitches down to FallPitch at FallPitchRate;
//  - update (vtable +0x10, FUN_00101cc0): the eye is a tether - it stays where it was and looks at the look-at point
//    (pitch within AngleMin .. AngleMax), its distance eased to GimbalRadius at Interp; the look-at point eases to the
//    target (LookAtXZInterp; y at LookAtYUpInterp / LookAtYDownInterp, never more than TargetYMinSoft / MaxSoft from it);
//    the target (FUN_00100c18) is the character's focus with PosAdjust (blended to PosAdjustMin as the distance shrinks
//    to 0.5 m, in the character's frame, smoothed by a spring over PosAjustTime), its height held at the ground's
//    through a jump until he drops TargetYMinSoft below it; a cornered camera (closer than CorneredThreshold) rises to
//    CorneredAngle.
// The easing is the original's 1 - (1 - d)^frames (FUN_004a8458) with frames = dt x 60: the same at 60 Hz and uncapped.
#include "tuning.h"
#include "../../ape-common/xmbl.h"
#include "bphys_math.h"
#include "spline.h"

#include <map>
#include <memory>
#include <utility>
#include <vector>

namespace bphys { class World; }
namespace world { class World; }

namespace cane::sly4 {

class FollowCamera {
public:
    // what the camera follows this frame
    struct Subject {
        float pos[3]{};      // the character's feet
        float yaw = 0;       // his facing (radians, +z at 0)
        // his entity's world rotation (the columns right, up, forward: the matrix at entity +0x60, tilted on a
        // pole, a swing, a sidle, a zipline ...) and the camera point in it (vtable +0x9c, FUN_00128230: the proxy's
        // offset + its half height + Entity.Character.CamPosOffset); empty: upright at yaw, Sly's (0, 0.95, 0.15)
        float right[3]{}, up[3]{}, forward[3]{};
        float anchor[3]{0, 0.95f, 0.15f};
        float speedXZ = 0;   // his ground speed (m/s)
        bool anchored = true;    // on the ground / a climb: the target's height follows him
        // in the air without the jump state's +0x30 bit 31 (set by FUN_0013b768's jump from the input, not by a
        // springboard's launch): FUN_00100c18 sets +0xc0 and the anchor follows him up as well
        bool follow = false;
        bool falling = false;    // in the air, going down (the original's air state with no move)
        bool autoTurn = true;    // the heading interp may turn the view (no: a rewind, a climb)
        bool gliding = false;
    };
    FollowCamera();
    ~FollowCamera();
    FollowCamera(FollowCamera&&) noexcept;
    FollowCamera& operator=(FollowCamera&&) noexcept;

    void SetTuning(const Tuning* t);
    // the player definition's <Camera BEHAVIOR="default"> block (FUN_00226fa8: the RC car's fov, CamInterp,
    // PosAdjust, GimbalRadius, AngleHome / Min / Max, Horz / VertInputRotScalar, LookAtYUp / DownInterp, ColRadius,
    // <HeadingInterp>) laid over Camera.Default.*; an empty node: Camera.Default.* alone
    void SetBehavior(const ape::XmbNode& block);
    // the original's reset (vtable +0x1c, FUN_00104f80): behind the character at AngleHome, the look-at on the target
    void Reset(const Subject& s);
    // the original's start from another camera's place (vtable +0x20, FUN_00105f90: a cinematic's last shot): the
    // look-at on the target, the eye where that camera was, its distance within 0.5 .. 16 m
    void ResetFrom(const Subject& s, const float eye[3]);
    bool Valid() const { return m_init; }
    void Invalidate() { m_init = false; }
    void Update(float dt, const Subject& s, float lookX, float lookY, bphys::World* scene);
    // the view: world transform (x right, y up, looks down -z)
    void Matrix(float out[16]) const;
    float Fov() const { return m_p.fov; }
    // the view's heading (radians, +z at 0: the stick moves along it) and a new one (the view turned about the look-at)
    float Yaw() const;
    void SetYaw(float yaw);
    const float* Eye() const { return m_eye; }
    const float* LookAt() const { return m_lookAt; }
    float Distance() const { return m_dist; }

    // A camera behaviour trigger's parameters (the entity class h_fdc69c0f, BehaviorType "default": its <DefaultParams>,
    // parsed by FUN_00217470 into a block with the present fields' mask at +0xdc). Entering such a trigger (FUN_00218dd8,
    // a player entity) pushes the block on the player camera's override stack (FUN_000fef54: cam +0x218 count, +0x21c
    // entries), leaving it (FUN_002194dc -> FUN_001071cc) removes it; each frame FUN_000fe3e8 builds the parameters from
    // Camera.Default.* with every entry's present fields laid over them, oldest first. Japan Village's hideout door
    // (TriggerCamHideout_Hideout: AngleHome 20, GimbalRadius 3.5, PosAdjust (0, 0.75, 0.75)) is one of 108.
    struct Override {
        enum : uint32_t {   // FUN_00217470's mask bits (the ones this camera has fields for)
            Interp = 0x1, Fov = 0x4, PosAdjust = 0x8, GimbalRadius = 0x20, AngleHome = 0x40, AngleMin = 0x80,
            AngleMax = 0x100, HorzRot = 0x2000, LookXZ = 0x4000, LookYUp = 0x8000, LookYDown = 0x10000, VertRot = 0x20000,
            ColRadius = 0x80000,
        };
        uint32_t mask = 0;
        float interp = 0, fov = 0, posAdjust[3]{}, gimbalRadius = 0, angleHome = 0, angleMin = 0, angleMax = 0;
        float horzRot = 0, lookXZ = 0, lookYUp = 0, lookYDown = 0, vertRot = 0, colRadius = 0;
    };
    void PushOverride(uint32_t key, const Override& o);
    void RemoveOverride(uint32_t key);
    void ClearOverrides();
    size_t Overrides() const { return m_overrides.size(); }

private:
    struct Params {
        float interp = 0.015f, fov = 53.5f;
        float posAdjust[3]{0, 0.95f, 0.5f}, posAdjustMin[3]{0, 1.5f, 0}, posAdjustThreshold = 5, posAdjustTime = 2;
        float gimbalRadius = 6.1f, angleHome = 6.5f, angleMin = -15, angleMax = 75;
        float yMinSoft = -1.5f, yMaxSoft = 3.5f;
        float horzRot = 150, vertRot = 90, joyMin = 0.25f;
        float lookXZ = 0.5f, lookYUp = 0.045f, lookYDown = 0.115f;
        float colRadius = 0.325f, colMaxAngularVelocity = 1.0f, colAngularRate = 113.0f;
        float headMaxRate = 75, headLowSpeed = 2, headHighSpeed = 5, headLowInterp = 0.2f, headHighInterp = 1.2f;
        float sqVelMin = 1, fallPitch = 45, fallPitchRate = 90;
        float corneredThreshold = 2, corneredAngle = 15;
        float springDamping = 1.1f;
        float glideRadius = 10.5f, glideInterp = 0.35f, glideHeading = 1.5f;
    } m_p, m_base;   // the parameters in use (Camera.Default.* with the overrides over them), Camera.Default.* alone
    const Tuning* m_tuningSrc = nullptr;
    ape::XmbNode m_behavior;
    Params m_live;   // the live block +0x260: the fields FUN_000fdb88 eases to m_p (blendLive)
    void blendLive(float dt);
    std::vector<std::pair<uint32_t, Override>> m_overrides;   // oldest first
    void applyOverrides();
    void focus(const Subject& s, float out[3]) const;
    void targetOffset(const Subject& s, float out[3]) const;
    void updateTarget(float dt, const Subject& s);
    struct CollisionRig;
    std::unique_ptr<CollisionRig> m_rig;

    bool m_init = false, m_placed = false;
    float m_eye[3]{}, m_fwd[3]{0, 0, 1};   // the eye (its body's place) and the wanted forward (towards the look-at)
    float m_view[3]{0, 0, 1};              // the view's forward (from the eye at the look-at)
    float m_lookAt[3]{}, m_target[3]{};    // (+0x120 / +0x130)
    float m_anchor[3]{};                   // the target's ground point (+0xb0)
    bool m_follow = false;                 // the anchor follows him (+0xc0: dropped below it, ...)
    float m_dist = 6.1f;                   // (+0x284)
    float m_off[3]{}, m_offVel[3]{};       // the target offset's spring (+0x3a0 / +0x3b0)
};

// The normal Spline camera's eye path and optional target path from TriggerCamera (FUN_00215128).
struct SplineCameraVolume {
    ape::Spline eye, target;
    float length = 0;
    float speed = 0, interpolation = 0, fov = 0, enter = 0, leave = 0;
};

std::map<uint32_t, SplineCameraVolume> LoadSplineCameras(const world::World& world, const Tuning& tuning);

class SplineCamera {
public:
    void Update(const SplineCameraVolume* volume, const std::array<float, 3>& focus,
                const float fallback[16], float fallbackFov, float damping, float dt);
    bool Active() const { return m_volume || m_remaining > 0; }
    const SplineCameraVolume* Volume() const { return m_volume; }
    void Reset() { m_volume = nullptr; m_remaining = 0; }
    // the camera manager's blend from another camera's last view (a cinematic's, popped with EaseOutTime: FUN_0042d4c8
    // sets the manager's blend time +0x250 and pops it): the next Updates spring from it to the game's view over time
    void Ease(const float view[16], float fov, float time);
    void Matrix(float out[16]) const;
    float Fov() const { return m_fov; }
private:
    const SplineCameraVolume* m_volume = nullptr;
    float m_parameter = 0, m_remaining = 0, m_fov = 0, m_fovVelocity = 0;
    bphys::Vec3 m_eye{}, m_velocity{}, m_targetEye{}, m_angularVelocity{};
    bphys::Quat m_rotation{}, m_targetRotation{};
};

}  // namespace cane::sly4
