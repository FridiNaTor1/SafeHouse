#include "debug_controls.h"

#include "../platform/debug_menu.h"

#include <algorithm>
#include <cmath>

namespace ape {
namespace {

using cane::debugmenu::Freeze;

constexpr float kDeg = 57.29577951f;

DebugCameraPose PoseFromWorld(const agl::Mat4& world, float fov) {
    DebugCameraPose pose;
    for (int i = 0; i < 3; ++i) pose.pos[i] = world.at(i, 3);
    const float x = -world.at(0, 2), y = -world.at(1, 2), z = -world.at(2, 2);
    pose.yaw = std::atan2(x, z) * kDeg;
    pose.pitch = std::asin(std::clamp(y / std::max(1e-6f, std::sqrt(x * x + y * y + z * z)), -1.0f, 1.0f)) * kDeg;
    pose.fov = fov;
    return pose;
}

agl::Mat4 WorldFromPose(const DebugCameraPose& pose) {
    const float yaw = pose.yaw / kDeg, pitch = pose.pitch / kDeg;
    const float forward[3] = {std::sin(yaw) * std::cos(pitch), std::sin(pitch), std::cos(yaw) * std::cos(pitch)};
    const float z[3] = {-forward[0], -forward[1], -forward[2]};
    float x[3] = {z[2], 0, -z[0]};
    const float length = std::max(1e-6f, std::sqrt(x[0] * x[0] + x[2] * x[2]));
    x[0] /= length;
    x[2] /= length;
    const float up[3] = {z[1] * x[2] - z[2] * x[1], z[2] * x[0] - z[0] * x[2], z[0] * x[1] - z[1] * x[0]};
    agl::Mat4 world;
    for (int row = 0; row < 3; ++row) {
        world.at(row, 0) = x[row];
        world.at(row, 1) = up[row];
        world.at(row, 2) = z[row];
        world.at(row, 3) = pose.pos[row];
    }
    return world;
}

float StickAxis(uint8_t value) {
    return std::abs(int(value) - 128) < 20 ? 0.0f : (float(value) - 128.0f) / 127.0f;
}

} // namespace

bool DebugCamera::SetFree(bool enabled) {
    if (enabled == free_) return false;
    free_ = enabled;
    freeInitialized_ = false;
    placePending_ = false;
    if (enabled) freeze_ = Freeze::Off;
    return true;
}

void DebugCamera::PlaceFree(const float pos[3]) {
    if (!free_) SetFree(true);
    if (freeInitialized_) {
        std::copy(pos, pos + 3, freePose_.pos);
        return;
    }
    std::copy(pos, pos + 3, placePos_);
    placePending_ = true;
}

void DebugCamera::SetFreeze(Freeze mode, std::string_view level) {
    if (freeze_ == Freeze::Off || mode == Freeze::Off) freezeCaptured_ = false;
    if (freeze_ == Freeze::Off) freezeLevel_ = level;
    freeze_ = mode;
}

bool DebugCamera::CancelFreezeOnLevelChange(std::string_view level) {
    if (freeze_ == Freeze::Off || level == freezeLevel_) return false;
    freeze_ = Freeze::Off;
    return true;
}

void DebugCamera::Move(const DebugCameraInput& input, float dt) {
    if (!FreePose()) return;
    dt = std::clamp(dt, 0.0f, 0.1f);
    const PadState& pad = input.pad;
    const float up = ((pad.buttons & Pad_R2) || input.rise ? 1.0f : 0.0f) -
                     ((pad.buttons & Pad_L2) || input.descend ? 1.0f : 0.0f);
    float speed = 12.0f;
    if ((pad.buttons & Pad_R1) || input.faster) speed *= 5.0f;
    if ((pad.buttons & Pad_L1) || input.slower) speed *= 0.25f;
    if (input.mouse) {
        const auto& mouse = *input.mouse;
        if (mouse.look && mouseX_ >= 0) {
            freePose_.yaw -= float(mouse.x - mouseX_) * 0.15f;
            freePose_.pitch -= float(mouse.y - mouseY_) * 0.15f;
        }
        mouseX_ = mouse.x;
        mouseY_ = mouse.y;
    }
    freePose_.yaw -= StickAxis(pad.rx) * cane::debugmenu::kFreeCamYawRate * dt;
    const float lookUp = -StickAxis(pad.ry);
    freePose_.pitch = std::clamp(freePose_.pitch + lookUp * cane::debugmenu::kFreeCamPitchRate * dt, -89.0f, 89.0f);
    const float yaw = freePose_.yaw / kDeg, pitch = freePose_.pitch / kDeg;
    const float forward[3] = {std::sin(yaw) * std::cos(pitch), std::sin(pitch), std::cos(yaw) * std::cos(pitch)};
    const float right[3] = {-std::cos(yaw), 0, std::sin(yaw)};
    const float strafe = StickAxis(pad.lx), advance = -StickAxis(pad.ly);
    for (int i = 0; i < 3; ++i)
        freePose_.pos[i] += (forward[i] * advance + right[i] * strafe + (i == 1 ? up : 0.0f)) * speed * dt;
}

std::optional<DebugCameraView> DebugCamera::OverrideView(const agl::Mat4& world, float fov, double now, const float* target) {
    if (freeze_ != Freeze::Off) {
        if (!freezeCaptured_) {
            frozenPose_ = FreePose() ? freePose_ : PoseFromWorld(world, fov);
            freezeCaptured_ = true;
            aim_.reset(90.0f - frozenPose_.yaw, frozenPose_.pitch);
            free_ = false;
        }
        if (freeze_ == Freeze::Follow) {
            const float dt = followTime_ > 0 ? float(std::clamp(now - followTime_, 0.0, 0.25)) : 1.0f / 60.0f;
            followTime_ = now;
            if (target) {
                // FollowAim uses Z-up and measures yaw from +X.
                aim_.step(frozenPose_.pos[0], frozenPose_.pos[2], frozenPose_.pos[1], target[0], target[2], target[1], dt);
                frozenPose_.yaw = 90.0f - aim_.yaw;
                frozenPose_.pitch = aim_.pitch;
            }
        }
        return DebugCameraView{WorldFromPose(frozenPose_), frozenPose_.fov};
    }
    if (!free_) return std::nullopt;
    if (!freeInitialized_) {
        freePose_ = PoseFromWorld(world, fov);
        freeInitialized_ = true;
        if (placePending_) std::copy(placePos_, placePos_ + 3, freePose_.pos);
        placePending_ = false;
    }
    return DebugCameraView{WorldFromPose(freePose_), freePose_.fov};
}

void DebugTime::SetSpeed(float speed) {
    speed_ = speed;
    frozen_ = false;
}

bool DebugTime::ResumeOnLevelChange(std::string_view level) {
    if (level == lastLevel_) return false;
    const bool resume = frozen_ && !lastLevel_.empty();
    lastLevel_ = level;
    if (resume) frozen_ = false;
    return resume;
}

} // namespace ape
