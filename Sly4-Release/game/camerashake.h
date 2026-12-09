#pragma once
// Camera shake, as the original's effects manager runs it (DAT_00f64c38, built by FUN_002ee304 "Effects1"):
// up to 16 active shakes of 0x60 bytes (FUN_002f2140 adds one: "Too many active camera shakes"), updated once a frame
// after the camera (GameApp's frame FUN_00491730 -> FUN_002eed60 -> FUN_002ee7d0):
//  - FUN_002ee488 picks the strongest: magnitude x the distance scale (radius > 0: player 1's distance to the shake's
//    point; outside the radius 0, inside 1, from FalloffStartDistance (>= 0) out to the radius a linear fade), then,
//    once the elapsed time passes FalloffStartTime, x (1 - x) with phase = (t - start) / (duration - start) and
//    x = phase^2 (exponential), phase (linear), sin(pi phase) (smooth), 1 - phase with the result moved to run from
//    StartMagnitude (hash 0x9f9d6710, unused in the data), else 0 ("none"), x clamped to 0..1;
//  - the camera's view matrix (camera +0x2f0) times the rotations about x by Pitch, y by Yaw, z by Roll (degrees x
//    sin(2 pi frequency t) x that strength; FUN_0056a490's parabola sine for the rotation matrices) in that order
//    (row vectors: view x Rp x Ry x Rr), set back with FUN_00520230;
//  - every shake's time += the frame's dt, a finished one (t >= duration) dropped.
// Its sources: the directors' CameraShake action (parse FUN_0006f094, run FUN_0006f3f8: RefObject's position), the
// anim event RCameraShake (FUN_003958c8: the entity's position), the Paris chase's van hits (FUN_00436eb8 with
// Goal.ParisChase.CameraShake.*). The action CameraShakeStop (h_a1d6f663, FUN_0006f600) clears them all (the
// zipline / hover FX end states: their shakes last 9999 s).
//
// The port: an additive layer on whatever camera the frame ended with (follow, cinematic, fishing, binocucom), applied
// to the camera's world (camera -> world) matrix as world x Rp^-1 x Ry^-1 x Rr^-1. Retail has one view; the local split
// screen's other views get the same shakes, scaled by their own player's distance.
#include <cstdint>

#include "world/world.h"
#include "xmbl.h"

namespace cane::sly4::camshake {

struct Shake {
    float elapsed = 0;            // +0x00
    float duration = 1;           // +0x04 Duration
    float magnitude = 1;          // +0x08 Magnitude
    float startMagnitude = 0;     // +0x0c StartMagnitude (h_793e3fee)
    uint32_t falloff = 0;         // +0x10 FalloffMode (default "LINEAR")
    float falloffStart = 0;       // +0x14 FalloffStartTime
    float axes[3]{1, 0, 1};       // +0x18 Pitch, Yaw, Roll (degrees)
    float frequency[3]{4, 6.5f, 2.5f};   // +0x24 PitchFrequency, YawFrequency, RollFrequency
    float radius = 0;             // +0x30 radius (0: everywhere)
    float position[3]{0, 0, 0};   // +0x40 the point the radius is measured from
    float falloffDistance = -1;   // +0x50 FalloffStartDistance (h_9b9106c3)
};

// the action's / anim event's attributes over FUN_0006f094's defaults
Shake Parse(const ape::XmbNode& node);
void Add(const Shake& shake);   // FUN_002f2140 (ignored past 16)
void Clear();                   // a level's start / end (and FUN_0006f600)
bool Active();
// the frame's start (before the directors): the shakes' time advanced by the previous frame's dt, finished ones
// dropped (FUN_002ee7d0's tail runs after the frame's rotation; deferring it to the next frame lets the split screen's
// views, drawn after the update, see the same times; a shake added this frame starts at t = 0 as in the original)
void Frame(float dt);
// the shake's rotation on a camera world matrix; player: that view's player position (null: no distance scale)
void Apply(world::Mat4& cameraWorld, const float* player);

}  // namespace cane::sly4::camshake
