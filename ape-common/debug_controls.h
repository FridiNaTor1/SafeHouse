#pragma once

#include "../platform/debug_freeze.h"
#include "agl/agl.h"
#include "pad_state.h"

#include <optional>
#include <string>
#include <string_view>

namespace ape {

struct DebugCameraMouse {
    double x = 0, y = 0;
    bool look = false;
};

struct DebugCameraInput {
    PadState pad;
    bool rise = false, descend = false;
    bool faster = false, slower = false;
    std::optional<DebugCameraMouse> mouse;
};

struct DebugCameraPose {
    float pos[3]{};
    float yaw = 0, pitch = 0;
    float fov = 55;
};

struct DebugCameraView {
    agl::Mat4 world;
    float fov;
};

class DebugCamera {
public:
    bool IsFree() const { return free_; }
    cane::debugmenu::Freeze FreezeMode() const { return freeze_; }
    const DebugCameraPose* FreePose() const { return free_ && freeInitialized_ ? &freePose_ : nullptr; }

    bool SetFree(bool enabled);
    // the free camera on at a world position (the debug menu's spawn point warps without a player): the view keeps
    // the game camera's direction
    void PlaceFree(const float pos[3]);
    void SetFreeze(cane::debugmenu::Freeze mode, std::string_view level);
    bool CancelFreezeOnLevelChange(std::string_view level);

    void Move(const DebugCameraInput& input, float dt);
    // The camera world transform is Y-up and looks down its local -Z axis.
    // Supply elapsed wall time and, in Follow mode, an optional XYZ target.
    std::optional<DebugCameraView> OverrideView(const agl::Mat4& world, float fov, double now, const float* target);

private:
    bool free_ = false, freeInitialized_ = false, placePending_ = false;
    float placePos_[3]{};
    DebugCameraPose freePose_;
    cane::debugmenu::Freeze freeze_ = cane::debugmenu::Freeze::Off;
    bool freezeCaptured_ = false;
    DebugCameraPose frozenPose_;
    cane::debugmenu::FollowAim aim_;
    std::string freezeLevel_;
    double followTime_ = 0;
    double mouseX_ = -1, mouseY_ = -1;
};

class DebugTime {
public:
    bool Frozen() const { return frozen_; }
    float Speed() const { return speed_; }
    void SetFrozen(bool frozen) { frozen_ = frozen; }
    void SetSpeed(float speed);
    bool ResumeOnLevelChange(std::string_view level);

private:
    bool frozen_ = false;
    float speed_ = 1;
    std::string lastLevel_;
};

} // namespace ape
