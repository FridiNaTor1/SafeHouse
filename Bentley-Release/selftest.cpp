// The bentley-engine test runs --engine-selftest on synthetic engine data.
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <limits>
#include <optional>
#include <string>
#include <vector>

#include "../ape-common/debug_controls.h"
#include "../ape-common/director.h"
#include "../ape-common/display.h"
#include "../ape-common/frame_clock.h"
#include "../ape-common/input_script.h"
#include "../ape-common/light_flicker.h"
#include "../ape-common/material.h"
#include "../ape-common/mouse_input.h"
#include "../ape-common/pad_input.h"
#include "../ape-common/particle_emission.h"
#include "../ape-common/particle_motion.h"
#include "../ape-common/particle_random.h"
#include "../ape-common/procedural_motion.h"
#include "../ape-common/rng.h"
#include "../ape-common/spline.h"
#include "../ape-common/tag2.h"
#include "../ape-common/uv_animation.h"
#include "agl/agl.h"
#include "game/save.h"
#include "ape/apefs.h"
#include "ape/leveldef.h"
#include "ape/tune.h"
#include "ape/xmb.h"
#include "ui/gui_widget.h"
#include "../ape-common/gui/gui_host.h"
#include "../ape-common/gui/hud_projection.h"
#if BENTLEY_AGL
#include "agl/agl_internal.h"
#include "../ape-common/world/actions.h"
#include "../ape-common/world/world.h"
#endif

namespace {

int g_fail = 0;
void check(bool ok, const char* what) {
    if (!ok) std::fprintf(stderr, "engine selftest: %s\n", what), ++g_fail;
}

void checkDebugControls() {
    using cane::debugmenu::Freeze;
    ape::DebugCamera camera;
    agl::Mat4 world;
    world.at(0, 3) = 10;
    world.at(1, 3) = 20;
    world.at(2, 3) = 30;
    check(!camera.OverrideView(world, 60, 0, nullptr), "debug camera starts disabled");
    check(camera.SetFree(true) && !camera.FreePose(), "free camera waits for its first view");
    const auto free = camera.OverrideView(world, 60, 0, nullptr);
    check(free && free->fov == 60 && free->world.at(1, 3) == 20, "free camera captures the view and FOV");

    ape::DebugCameraInput input;
    input.pad.buttons = ape::Pad_R2 | ape::Pad_R1;
    input.pad.lx = 145;
    input.mouse = ape::DebugCameraMouse{100, 100, true};
    camera.Move(input, 1.0f);
    const auto* pose = camera.FreePose();
    check(pose && pose->pos[0] == 10 && pose->pos[1] == 26 && pose->pos[2] == 30,
          "free camera clamps flight time and applies boost, ascent and stick deadzone");

    const float oldYaw = pose ? pose->yaw : 0;
    input.pad = {};
    input.mouse = ape::DebugCameraMouse{120, -600, true};
    camera.Move(input, 0.0f);
    check(pose && std::fabs(pose->yaw - (oldYaw - 3.0f)) < 0.001f && pose->pitch == 89,
          "free camera applies mouse look and clamps pitch");

    camera.SetFreeze(Freeze::Fixed, "one");
    world.at(1, 3) = 100;
    const auto fixed = camera.OverrideView(world, 45, 0, nullptr);
    check(fixed && fixed->fov == 60 && fixed->world.at(1, 3) == 26 && !camera.IsFree(),
          "fixed camera keeps the free camera pose and returns input");
    camera.SetFreeze(Freeze::Follow, "one");
    const float target[]{26, 26, 30};
    const auto waiting = camera.OverrideView(world, 45, 1.0, nullptr);
    const auto following = camera.OverrideView(world, 45, 1.2, target);
    check(waiting && fixed && waiting->world.m == fixed->world.m && following &&
          following->world.at(1, 3) == 26 && following->world.at(0, 2) < waiting->world.at(0, 2),
          "follow camera pans from the fixed pose when a target becomes available");
    check(!camera.CancelFreezeOnLevelChange("one") && camera.CancelFreezeOnLevelChange("two") &&
          !camera.OverrideView(world, 45, 2.0, target), "level change clears the camera override");
    camera.SetFreeze(Freeze::Fixed, "two");
    const auto recaptured = camera.OverrideView(world, 45, 2.0, nullptr);
    check(recaptured && recaptured->world.at(1, 3) == 100 && recaptured->fov == 45 &&
          camera.SetFree(true) && camera.FreezeMode() == Freeze::Off,
          "a new freeze captures the live view and free camera cancels it");

    ape::DebugTime time;
    time.SetFrozen(true);
    check(!time.ResumeOnLevelChange("one") && time.Frozen(), "time stays frozen on the first level load");
    check(!time.ResumeOnLevelChange("one") && time.ResumeOnLevelChange("two") && !time.Frozen(),
          "a later level change resumes time");
    time.SetFrozen(true);
    time.SetSpeed(cane::debugmenu::speedFaster(time.Speed()));
    check(!time.Frozen() && time.Speed() == 1.5f, "changing the speed resumes time");
}

void checkDisplayPolicy() {
    namespace display = ape::display;
    const auto native = display::FitPicture({1280, 360}, {0, 0});
    const auto wide = display::FitPicture({1280, 360}, {16, 9});
    const auto tall = display::FitPicture({640, 360}, {32, 9});
    const auto odd = display::FitPicture({801, 600}, {16, 9});
    const auto minimized = display::FitPicture({0, 0}, {4, 3});
    const auto extreme = display::FitPicture({std::numeric_limits<int>::max(), 360}, {4, 3});
    check(native.width == 1280 && native.height == 360 && wide.width == 640 && wide.height == 360 &&
          tall.width == 640 && tall.height == 180 && odd.width == 801 && odd.height == 451 &&
          minimized.width == 1 && minimized.height == 1 && extreme.width == 480 && extreme.height == 360,
          "display picture fit, rounded bands and framebuffer bounds");
    check(display::HudAspect(32.0f / 9.0f, 0) == 4.0f / 3.0f &&
          display::HudAspect(32.0f / 9.0f, 2) == 16.0f / 10.0f &&
          display::HudAspect(4.0f / 3.0f, 1) == 4.0f / 3.0f &&
          display::HudAspect(32.0f / 9.0f, 3) == 32.0f / 9.0f,
          "HUD aspect stays within the fitted picture");
    const auto scaled = display::InternalResolution(wide, 720);
    const auto unscaled = display::InternalResolution(wide, 0);
    check(scaled.width == 1280 && scaled.height == 720 && unscaled.width == 640 && unscaled.height == 360,
          "display resolution label follows fitted picture");
    check(display::StepFrameRate(75, -1) == 60 && display::StepFrameRate(75, 1) == 120 &&
          display::StepFrameRate(1000, 1) == 1000 && display::StepInternalHeight(0, -1) == 2160 &&
          display::StepInternalHeight(480, 1) == 720 && display::StepMsaa(16, -1) == 8 &&
          display::StepMsaa(8, 1) == 0, "display choice stepping preserves clamps and wraparound");

    const auto options = display::ToRenderOptions({
        .internalHeight = 720, .msaaEnabled = false, .msaaSamples = 8,
        .upscale = true, .upscalePreset = 2, .upscaleSharpness = 60,
    });
    check(options.internalHeight == 720 && options.msaa == 0 && options.upscale &&
          options.upscalePreset == 2 && options.upscaleSharpness == 60 &&
          display::EffectiveMsaa(true, 16) == 16 && display::EffectiveMsaa(true, 1) == 0,
          "display render settings preserve preset and disable remembered MSAA samples");

    display::SwapPolicy swap;
    swap.Configure(false, 60, 60, 0, "Primary");
    check(swap.Interval() == 0 && !swap.Paces() && swap.Generation() == 1, "VSync off uses timer pacing");
    swap.Configure(false, 60, 120, 0, "Primary");
    check(swap.Generation() == 1, "refresh rate is ignored with VSync off");
    swap.Configure(true, 60, 120, 0, "Primary");
    check(swap.Interval() == 2 && swap.Paces() && swap.Generation() == 2, "half refresh rate uses interval two");
    swap.Configure(true, 60, 60, 0, "Primary");
    check(swap.Interval() == 1 && swap.Paces() && swap.Generation() == 3, "matched refresh rate uses interval one");
    swap.Configure(true, 60, 59, 0, "Primary");
    check(swap.Interval() == 1 && !swap.Paces() && swap.Generation() == 4, "truncated refresh rate retains timer pacing");
    swap.Configure(true, 60, 0, 0, "Primary");
    check(swap.Interval() == 1 && !swap.Paces() && swap.Generation() == 5, "unknown refresh rate retains timer pacing");
    swap.Configure(true, 90, 0, 0, "Primary");
    swap.Configure(true, 90, 0, 1, "Primary");
    swap.Configure(true, 90, 0, 1, "External");
    swap.Configure(true, 90, 0, 1, "External");
    check(swap.Generation() == 8, "cap, window mode and monitor each reset pacing once");
}

void checkPadInput() {
    using namespace ape;
    constexpr int bindings[] = {
        -1, -1, -1, 5000, -1, -1, 0, -1, -1, -1, -1, -1,
        PadLeftTriggerBinding, PadRightTriggerBinding, -1, -1,
    };
    PhysicalPadButtons physical{};
    physical[8] = physical[15] = physical[16] = true;
    PadState device{.connected = true, .buttons = MapPadButtons(physical, bindings)};
    check(device.buttons == (Pad_L2 | Pad_R2), "pad maps both trigger bindings");

    PadInput pad;
    auto status = pad.TrackPhysical(device, physical);
    check(status.connected && status.active && status.cursorPressed && status.binding == PadLeftTriggerBinding,
          "pad tracks physical activity and skips Guide as a remapping candidate");
    status = pad.TrackPhysical(device, physical);
    check(!status.cursorPressed, "held physical buttons do not retrigger cursor input");
    pad.Read(device, std::nullopt);
    check(pad.State().connected && pad.State().pressed == device.buttons, "newly connected pad reports held button edges");

    physical = {};
    status = pad.TrackPhysical({}, physical);
    pad.Read({}, std::nullopt);
    check(!status.connected && !status.active && status.binding == -1 && !pad.State().connected &&
              pad.State().buttons == 0 && pad.State().pressed == 0,
          "pad disconnect clears held buttons and physical status");

    physical[0] = true;
    device.buttons = MapPadButtons(physical, bindings);
    status = pad.TrackPhysical(device, physical);
    pad.Read(device, std::nullopt);
    check(status.cursorPressed && status.binding == 0 && pad.State().pressed == Pad_Cross,
          "reconnect reports new cursor and gameplay edges");

    device.buttons = 0;
    device.rx = 146;
    status = pad.TrackPhysical(device, {});
    check(!status.active && !status.cursorPressed, "stick starts within both activity thresholds");
    device.rx = 147;
    status = pad.TrackPhysical(device, {});
    check(!status.active && status.cursorPressed, "cursor reacts to a smaller stick movement");
    device.rx = 169;
    status = pad.TrackPhysical(device, {});
    check(status.active && !status.cursorPressed, "further movement crosses the activity threshold without a new edge");

    InputScript replay("start@5+2,lx=64@5+2");
    pad.Read({}, Pad_Left | Pad_Right | Pad_Up | Pad_Down, &replay, 5);
    const uint32_t directions = Pad_Left | Pad_Right | Pad_Up | Pad_Down;
    check(pad.State().connected && pad.State().buttons == (directions | Pad_Start) &&
              pad.State().pressed == pad.State().buttons && pad.State().lx == 64 && pad.State().ly == 255,
          "replay overlays keyboard input before the button edges are computed");

    MouseState mouse;
    const auto touch = [](PadState& state, MouseState& pointer) {
        state.buttons |= Pad_Triangle;
        pointer.clicked = true;
    };
    const auto debug = [](PadState& state, MouseState& pointer) {
        check(pointer.clicked && (state.pressed & Pad_Triangle), "debug filter observes the touch button edge");
        state.buttons &= ~Pad_Start;
        state.pressed &= ~Pad_Start;
    };
    pad.ApplyFilters(mouse, touch, debug);
    check(!(pad.State().buttons & Pad_Start) && (pad.State().pressed & Pad_Triangle), "debug filter can consume input");

    pad.Read({}, 0, &replay, 6);
    pad.ApplyFilters(mouse, touch, nullptr);
    check(pad.State().pressed == Pad_Start && pad.State().buttons == (Pad_Start | Pad_Triangle),
          "button edges use the previous frame after both filters");
    pad.Read({}, 0, &replay, 7);
    check(pad.State().connected && pad.State().buttons == 0 && pad.State().pressed == 0 && pad.State().lx == 128,
          "idle keyboard keeps the pad connected after replay expiration");
}

void checkPadRumble() {
    using namespace std::chrono_literals;
    using ape::PadRumbleRequest;
    const auto clamped = PadRumbleRequest::Normalize(2.0f, 0);
    check(clamped && clamped->strength == 1.0f && clamped->duration == 1.0f / 60.0f,
          "rumble clamps strength and defaults nonpositive duration");
    check(!PadRumbleRequest::Normalize(1.0f, std::numeric_limits<float>::infinity()) &&
              !PadRumbleRequest::Normalize(std::numeric_limits<float>::quiet_NaN(), 0.125f),
          "rumble rejects nonfinite commands");

    ape::PadRumbleEnvelope envelope;
    const ape::FrameClock::TimePoint now{};
    const auto pulse = PadRumbleRequest::Normalize(1.0f, 0.125f);
    check(envelope.Start(*pulse, now) == 65535, "rumble writes full strength immediately");
    check(!envelope.Step(0.03125f, now + 15ms), "rumble throttles a write within 16 milliseconds");
    check(envelope.Step(0.03125f, now + 16ms) == 32768, "rumble decay counts throttled simulation steps");
    check(!envelope.Step(0.03125f, now + 17ms), "rumble throttles from the last write");
    check(envelope.Step(0.03125f, now + 18ms) == 0 && !envelope.Step(0.03125f, now + 19ms),
          "rumble writes zero at expiration even within the throttle window");
    envelope.Start(*pulse, now + 20ms);
    const auto stop = PadRumbleRequest::Normalize(-0.5f, 0.125f);
    check(envelope.Start(*stop, now + 21ms) == 0 && !envelope.Step(0.03125f, now + 40ms),
          "a zero-strength command cancels an active envelope");
}

void checkParticleRandom() {
    ape::ParticleRandom random(0x2545f491u, 0x1234);
    auto checkBatch = [&](std::initializer_list<uint16_t> words, uint32_t nextState) {
        const uint32_t state = random.State();
        {
            ape::ParticleRandom::Batch batch(random);
            for (uint16_t word : words)
                check(batch.Unit() == float(word) * 1.5259022e-05f, "particle random draws match the recorded words");
            check(random.State() == state, "particle random batch defers updating the stream");
        }
        check(random.State() == nextState, "particle random batch stores the next state");
    };
    checkBatch({}, 0x2d76cf95u);
    checkBatch({0x2d76}, 0x65e92067u);
    checkBatch({0x65e9, 0x2f7e}, 0x8a6176eeu);
    checkBatch({0x8a61, 0xba68, 0x2352, 0xdf65, 0xde73}, 0x70915bf6u);
    checkBatch({0x7091}, 0x6cd9e269u);
}

void checkParticleEmission() {
    ape::ParticleEmission emission;
    ape::ParticleRandom random(0x2545f491u, 0x1234);
    ape::ParticleEmissionTiming timing{.burstDuration = 1};
    const auto tick = [&](float dt, float rate) {
        std::vector<float> offsets;
        emission.Advance(timing, rate, dt, random);
        emission.SpawnPending(dt, [&](float offset) { offsets.push_back(offset); });
        return offsets;
    };

    emission.Reset(timing);
    check(tick(0.25f, 10) == std::vector<float>{0, 0.25f / 2.5f} && random.State() == 0x2d76cf95u,
          "continuous emitter spaces spawns using the fractional count and draws even at zero variance");
    check(tick(0.25f, 2) == std::vector<float>{0} && tick(0.25f, 2).empty(),
          "continuous emitter carries a fractional spawn across steps");

    timing = {.burstDelay = 0.5f, .burstDuration = 0.25f};
    emission.Reset(timing);
    random = ape::ParticleRandom(0x2545f491u, 0x1234);
    check(tick(0.125f, 8) == std::vector<float>{0} && random.State() == 0x2d76cf95u,
          "burst reset schedules an immediate spawn and draws the first duration");
    check(tick(0.125f, 8) == std::vector<float>{0} && random.State() == 0x65e92067u,
          "active burst accrues a full step of spawns");
    check(tick(0.125f, 8).empty() && random.State() == 0x2f7ef99cu,
          "established burst switches to delay at the exact boundary");
    check(tick(0.25f, 8).empty() && random.State() == 0x2f7ef99cu,
          "waiting keeps the random stream unchanged until the delay expires");
    check(tick(0.25f, 8).empty() && random.State() == 0x8a6176eeu &&
              tick(0.125f, 8) == std::vector<float>{0},
          "waiting ends at the exact boundary and rate accrues on the next step");

    timing.rateVariance = timing.burstDelayVariance = timing.burstDurationVariance = 0.5f;
    emission.Reset(timing);
    random = ape::ParticleRandom(0x2545f491u, 0x1234);
    tick(0.125f, 16);
    const auto offsets = tick(0.25f, 16);
    const float duration = 0.25f * (1 - 0.5f * (0x1234 / 65535.0f));
    const float due = duration * 16 * (1 - 0.5f * (0x65e9 / 65535.0f));
    check(offsets.size() == 3 && offsets[0] == 0 && std::abs(offsets[1] - 0.25f / due) < 1e-6f &&
              random.State() == 0x2f7ef99cu,
          "burst ending within its first step accrues only its duration and draws delay before rate");
    check(tick(0.22f, 16).empty() && tick(0.22f, 16).empty() && random.State() == 0x2f7ef99cu &&
              tick(0.02f, 16).empty() && random.State() == 0x8a6176eeu,
          "randomized delay controls when the next burst starts");
}

void checkParticleMotion() {
    using ape::ParticleVolume;
    const auto near = [](float actual, float expected, float tolerance = 1e-5f) {
        return std::fabs(actual - expected) < tolerance;
    };
    const auto length = [](const std::array<float, 3>& v) {
        return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    };

    ape::Particle particle;
    ape::ParticleSpawn spawn{.radius = 4, .halfExtents = {2, 3, 4}, .speed = 3, .speedVariance = 1};
    const auto sample = [&](ParticleVolume volume) {
        spawn.volume = volume;
        ape::ParticleRandom random(0x2545f491u, 0x1234);
        ape::SampleParticleSpawn(spawn, random, particle.p0, particle.v0);
        return random.State();
    };

    const uint32_t sphereState = sample(ParticleVolume::Sphere);
    check(near(length(particle.p0), 4.0f * 0x2f7e / 65535.0f) &&
              near(particle.v0[1], 3.0f - 0x8a61 / 65535.0f) && sphereState == 0xba689a60u,
          "sphere samples its radius before speed");
    const uint32_t surfaceState = sample(ParticleVolume::SphereSurface);
    const float speed = 3.0f - 0x2f7e / 65535.0f;
    check(near(length(particle.p0), 4) && near(length(particle.v0), speed) &&
              near(particle.v0[0], particle.p0[0] * speed / 4) &&
              near(particle.v0[1], particle.p0[1] * speed / 4) &&
              near(particle.v0[2], particle.p0[2] * speed / 4) && surfaceState == 0x8a6176eeu,
          "sphere surface emits radially");
    const uint32_t boxSurfaceState = sample(ParticleVolume::BoxSurface);
    check(near(particle.p0[0], -2) && std::fabs(particle.p0[1]) < 3 && std::fabs(particle.p0[2]) < 4 &&
              boxSurfaceState == surfaceState,
          "box surface projects the sampled direction onto its dominant face");
    const uint32_t boxState = sample(ParticleVolume::Box);
    check(near(particle.p0[0], (2.0f * 0x1234 / 65535.0f - 1) * 2) &&
              near(particle.p0[1], (2.0f * 0x2d76 / 65535.0f - 1) * 3) &&
              near(particle.p0[2], (2.0f * 0x65e9 / 65535.0f - 1) * 4) && boxState == surfaceState,
          "box samples each axis independently");

    spawn.hasSpread = true;
    spawn.angleX = 0.25f;
    spawn.spreadX = 0.5f;
    spawn.angleZ = -0.25f;
    spawn.spreadZ = 0.75f;
    const uint32_t spreadState = sample(ParticleVolume::Box);
    check(near(particle.v0[0], -0.713f, 0.01f) && near(particle.v0[1], 2.336f, 0.01f) &&
              near(particle.v0[2], 1.399f, 0.01f) && spreadState == 0x2352c78fu,
          "particle spread draws in a new batch and rotates around X before Z");

    particle.p0 = {1, 2, 3};
    particle.v0 = {2, -1, 4};
    const std::array<float, 3> force = {4, 0, -6};
    check(ape::ParticlePositionAt(particle, force, 0.25f, 0.5f) == particle.p0 &&
              ape::ParticlePositionAt(particle, force, 0.5f, 0.5f) == particle.p0,
          "particle holds its starting position through the delay");
    check(ape::ParticlePositionAt(particle, force, 1, 0.5f) == std::array<float, 3>{2.5f, 1.5f, 4.25f},
          "particle position uses velocity and constant acceleration after the delay");
}

void checkLightFlicker() {
    const auto fixedUnit = [] { return 0.5f; };
    // Lamp-post light values from the arcade RSX capture (RENDER.md, "Light flicker").
    struct CapturedLight { float time, u0, u1, intensity; };
    const CapturedLight captured[] = {
        {0.14587320f, 0.18428321f, 0.48142213f, 1.2134f},
        {0.10872475f, 0.96472114f, 0.27534905f, 1.2036f},
        {0.08147613f, 0.80503547f, 0.64266425f, 1.4761f},
    };
    for (const auto& c : captured) {
        ape::LightFlicker light{.mode = 2, .time = c.time, .period = 0.15f, .jitter = 0.15f,
                                .u0 = c.u0, .u1 = c.u1, .offset = 0.1f, .amp = 2.9f};
        check(std::fabs(light.Advance(0, fixedUnit) - c.intensity) < 1e-4f, "random light intensity matches RSX capture");
    }

    ape::LightFlicker saw{.time = 0.75f, .period = 1, .jitter = 0.5f, .offset = 1, .amp = 2};
    check(saw.Advance(0.25f, fixedUnit) == std::sqrt(2.75f) && saw.time == 1, "saw reaches its peak before wrapping");
    check(saw.Advance(0.25f, fixedUnit) == std::sqrt(1.25f) && saw.time == 0.25f, "saw wraps and applies jitter");

    ape::LightFlicker pingPong{.mode = 1, .time = 0.75f, .period = 1, .offset = 1, .amp = 3};
    check(pingPong.Advance(0.5f, fixedUnit) > 1 && pingPong.reverse && pingPong.time == 0.75f,
          "light ping-pong reflects at the end");
    check(std::fabs(pingPong.Advance(0.25f, fixedUnit) - 1) < 1e-5f && pingPong.time == 0.5f,
          "light ping-pong uses a cosine waveform");
    pingPong.Advance(0.75f, fixedUnit);
    check(!pingPong.reverse && pingPong.time == 0.25f, "light ping-pong reflects at zero");

    ape::LightFlicker once{.mode = 3, .time = 0.75f, .period = 1, .offset = 1, .amp = 3};
    check(once.Advance(0.5f, fixedUnit) == 2 && once.time == 1, "one-shot light holds the final value");
    ape::LightFlicker dark{.period = 1, .jitter = 4};
    check(dark.Advance(0, fixedUnit) == 0, "light clamps negative jitter before taking the square root");

    static constexpr float units[] = {0.25f, 0.125f, 0.75f, 0.875f, 0.5f};
    static size_t draws;
    draws = 0;
    const auto randomUnit = [] {
        const size_t index = draws++;
        return index < std::size(units) ? units[index] : 0.0f;
    };
    ape::LightFlicker random{.mode = 2, .reverse = true, .randomStart = true,
                             .time = 5, .period = 1, .jitter = 9, .offset = 1, .amp = 4};
    const float startingIntensity = random.Reset(0, 0.5f, randomUnit);
    check(startingIntensity == std::sqrt(1.5f) && !random.reverse && random.time == 0.25f && draws == 2,
          "light reset uses the supplied level pair, then draws phase and evaluation noise");
    const float nextIntensity = random.Advance(2, randomUnit);
    check(nextIntensity == std::sqrt(3.25f) && random.time == 0.25f && random.u0 == 0.5f && random.u1 == 0.75f && draws == 4,
          "random light draws one new level per update before evaluation noise");
    ape::LightFlicker constant{.jitter = 9, .offset = 4};
    check(constant.Reset(0, 0, randomUnit) == 2 && draws == 5,
          "zero-period light consumes evaluation noise and keeps its intensity");
}

// a little-endian XMB writer (the install's XMBL; Bentley-Release/notes/FORMATS.md)
struct Writer {
    std::vector<uint8_t> b;
    uint32_t pos() const { return uint32_t(b.size()); }
    void u32(uint32_t v) { for (int i = 0; i < 4; ++i) b.push_back(uint8_t(v >> (8 * i))); }
    void u16(uint16_t v) { b.push_back(uint8_t(v)), b.push_back(uint8_t(v >> 8)); }
    void put32(uint32_t at, uint32_t v) { for (int i = 0; i < 4; ++i) b[at + i] = uint8_t(v >> (8 * i)); }
    void str(const char* s) {
        b.insert(b.end(), s, s + std::strlen(s) + 1);
        while (b.size() % 4) b.push_back(0);
    }
    struct Attr { const char* name; ape::XmbType type; uint32_t words[3]; const char* s; };
    // a node with attributes (sorted here) and children (offsets patched by the caller); returns its offset
    uint32_t node(const char* name, uint32_t parent, std::vector<Attr> attrs, uint16_t children, uint32_t* childTable) {
        std::sort(attrs.begin(), attrs.end(), [](const Attr& a, const Attr& c) { return ape::HashName(a.name) < ape::HashName(c.name); });
        const uint32_t at = pos();
        u32(ape::HashName(name)), u32(0), u32(parent), u16(children), u16(uint16_t(attrs.size()));
        const uint32_t ct = pos();
        u32(0);
        const uint32_t atab = pos();
        u32(0);
        std::vector<uint32_t> typeWords((attrs.size() + 7) / 8, 0);
        for (size_t i = 0; i < attrs.size(); ++i) typeWords[i / 8] |= uint32_t(attrs[i].type) << (4 * (i % 8));
        for (uint32_t w : typeWords) u32(w);
        put32(ct, pos());
        *childTable = pos();
        for (int i = 0; i < children; ++i) u32(0);
        put32(atab, pos());
        const uint32_t pairs = pos();
        for (size_t i = 0; i < attrs.size(); ++i) u32(ape::HashName(attrs[i].name)), u32(0);
        for (size_t i = 0; i < attrs.size(); ++i) {
            put32(pairs + 8 * uint32_t(i) + 4, pos());
            const Attr& a = attrs[i];
            if (a.type == ape::XmbType::String) u32(ape::HashName(a.s)), str(a.s);
            else {
                const int n = a.type == ape::XmbType::Vec2 ? 2 : a.type == ape::XmbType::Vec3 ? 3 : 1;
                for (int k = 0; k < n; ++k) u32(a.words[k]);
            }
        }
        return at;
    }
};

uint32_t fbits(float f) {
    uint32_t u;
    std::memcpy(&u, &f, 4);
    return u;
}

void checkGuiScene() {
    using ape::XmbType;
    Writer w;
    w.b = {'X', 'M', 'B', 'L'};
    w.u32(0x00040000), w.b.insert(w.b.end(), {'P', 'S', '3', ' '}), w.u32(0);
    w.u16(1), w.u16(0), w.u32(0);
    struct Branch { uint32_t node, children; };
    const auto append = [&](uint32_t slot, uint32_t parent, const char* tag,
                            std::vector<Writer::Attr> attrs, uint16_t children) {
        Branch b{};
        b.node = w.node(tag, parent, std::move(attrs), children, &b.children);
        w.put32(slot, b.node);
        return b;
    };
    const auto named = [](const char* name) { return Writer::Attr{"Name", XmbType::String, {}, name}; };
    const auto root = append(0x14, 0, "H6I", {}, 2);
    const auto scripts = append(root.children, root.node, "Scripts", {}, 1);
    const auto script = append(scripts.children, scripts.node, "script", {named("Slide")}, 1);
    append(script.children, script.node, "Interp",
           {{"Property", XmbType::String, {}, "position"}, {"duration", XmbType::Float, {fbits(1)}, nullptr},
            {"To", XmbType::Vec3, {fbits(24), fbits(16), 0}, nullptr}}, 0);
    const auto instances = append(root.children + 4, root.node, "instances", {}, 1);
    const auto frame = append(instances.children, instances.node, "Frame", {named("FixtureGui")}, 3);
    append(frame.children, frame.node, "Frame",
           {named("First"), {"Size", XmbType::Vec2, {fbits(16), fbits(12)}, nullptr},
            {"TakeFocus", XmbType::Int, {1}, nullptr}}, 0);
    append(frame.children + 4, frame.node, "Frame",
           {named("Second"), {"position", XmbType::Vec3, {0, fbits(40), 0}, nullptr},
            {"TakeFocus", XmbType::Int, {1}, nullptr}}, 0);
    const auto group = append(frame.children + 8, frame.node, "Frame",
                              {named("Optional"), {"Visible", XmbType::Int, {0}, nullptr}}, 1);
    append(group.children, group.node, "Frame",
           {named("Item"), {"position", XmbType::Vec3, {0, fbits(28), 0}, nullptr},
            {"TakeFocus", XmbType::Int, {1}, nullptr}}, 0);
    w.put32(0xC, w.pos());

    ape::XmblDocument document;
    const bool loaded = document.LoadFromBytes(std::move(w.b));
    check(loaded, "GUI fixture loads");
    if (!loaded) return;
    gui::SetHost({.lookupString = [](uint32_t key) -> const char* {
        return key == ape::HashName("STR_FIXTURE") ? "Synthetic label" : nullptr;
    }});
    check(gui::ResolveText("$STR_FIXTURE") == U"Synthetic label", "GUI uses the host's string lookup");
    gui::Scene_Build("Fixture", document);
    auto* panel = gui::Gui_Find("FixtureGui");
    auto* first = gui::Gui_Find("FixtureGui.First");
    auto* second = gui::Gui_Find("FixtureGui.Second");
    auto* optional = gui::Gui_Find("FixtureGui.Optional");
    auto* optionalRow = gui::Gui_Find("FixtureGui.Optional.Item");
    check(panel && first && second && optional && optionalRow && gui::Gui_WidgetCount() == 5,
          "GUI builds a widget tree from borrowed XMBL");
    if (panel && first && second && optional && optionalRow) {
        check(first->RunScript("Slide"), "GUI finds a script in the borrowed document");
        gui::Gui_Update(0.5f);
        gui::Gui_Draw(panel);
        check(first->position[0] == 12 && first->position[1] == 8 &&
              gui::Widget_Hit(*first, 13, 9) && !gui::Widget_Hit(*first, 1, 1), "GUI lays out the tweened widget");
        gui::Gui_Update(0.5f);
        check(first->position[0] == 24 && first->position[1] == 16, "GUI completes the widget tween");

        gui::MenuNav nav;
        nav.Build(panel);
        check(nav.items == std::vector<gui::Widget*>{first, second} && first->focused,
              "GUI starts at the first focusable widget and omits hidden subtrees");
        check(nav.Update(0, ape::Pad_Down, ape::Pad_Cross) == 1 && second->focused && !optionalRow->focused,
              "GUI skips a hidden group when moving focus before accepting");
        optional->SetVisible(true);
        nav.Build(panel);
        check(nav.items == std::vector<gui::Widget*>{first, optionalRow, second},
              "GUI includes the optional row in vertical order after its group is revealed");
    }
    gui::Scene_Clear();
    gui::SetHost({});
    check(gui::Gui_WidgetCount() == 0, "GUI releases its borrowed widget tree");

    gui::Affine anchor;
    check(gui::ProjectHudAnchor({0, 0, -2}, {-1, 0, 0}, {0, 1, 0}, 90, 32.0f / 9.0f, false, &anchor) &&
          anchor.tx == 640 && anchor.ty == 360 && std::abs(anchor.a - 180) < 0.01f &&
          std::abs(anchor.d - 180) < 0.01f, "HUD anchor projects in centered canvas coordinates");
    float x = 0, y = 0;
    check(!gui::ProjectHudPoint({0, 0, 1}, 90, 16.0f / 9.0f, &x, &y, nullptr),
          "HUD rejects points behind the camera");
}

void checkDirectorTransition() {
    using ape::XmbType;
    Writer w;
    w.b = {'X', 'M', 'B', 'L'};
    w.u32(0x00040000), w.b.insert(w.b.end(), {'P', 'S', '3', ' '}), w.u32(0);
    w.u16(1), w.u16(0), w.u32(0);
    // A sequence changes state after a wait. Its old block must stop and the
    // new state's time-zero action must run before the instance is retired.
    struct Branch { uint32_t node, children; };
    const auto append = [&](uint32_t slot, uint32_t parent, const char* tag,
                            std::vector<Writer::Attr> attrs, uint16_t children) {
        Branch b{};
        b.node = w.node(tag, parent, std::move(attrs), children, &b.children);
        w.put32(slot, b.node);
        return b;
    };
    const auto named = [](const char* name) { return Writer::Attr{"Name", XmbType::String, {}, name}; };
    const auto scripts = append(0x14, 0, "Scripts", {}, 1);
    const auto script = append(scripts.children, scripts.node, "Director", {named("Fixture")}, 2);
    const auto idle = append(script.children, script.node, "state", {named("Idle")}, 1);
    const auto timed = append(idle.children, idle.node, "TimeEvent", {}, 6);
    append(timed.children, timed.node, "StartSequence", {named("Transition")}, 0);
    append(timed.children + 4, timed.node, "Wait", {{"time", XmbType::Int, {1}, nullptr}}, 0);
    append(timed.children + 8, timed.node, "ChangeState", {{"state", XmbType::String, {}, "Done"}}, 0);
    append(timed.children + 12, timed.node, "EndSequence", {}, 0);
    append(timed.children + 16, timed.node, "Mark", {named("after-start")}, 0);
    append(timed.children + 20, timed.node, "SetMusic",
           {{"Music", XmbType::String, {}, "FixtureCue"}, {"ForcePlay", XmbType::Int, {1}, nullptr}}, 0);
    const auto done = append(script.children + 4, script.node, "state", {named("Done")}, 1);
    const auto enter = append(done.children, done.node, "TimeEvent", {}, 2);
    append(enter.children, enter.node, "Mark", {named("entered")}, 0);
    append(enter.children + 4, enter.node, "StopMusic", {}, 0);
    w.put32(0xC, w.pos());

    ape::XmblDocument doc;
    check(doc.LoadFromBytes(std::move(w.b)), "director fixture loads");
    ape::Rng rng;
    ape::DirectorRuntime runtime(rng);
#if BENTLEY_AGL
    world::World scene(rng);
    std::vector<std::string> musicEvents;
    world::ActionHost host;
    host.world = [&]() -> world::World& { return scene; };
    host.setMusic = [&](const char* cue, bool force) {
        musicEvents.emplace_back(cue);
        check(force, "director forwards the ForcePlay attribute");
    };
    host.stopMusic = [&] { musicEvents.emplace_back("stopped"); };
    world::Actions_SetHost(std::move(host));
#endif
    std::vector<std::string> markers;
    runtime.Hooks().action = [&](ape::Director& director, const ape::XmbNode& action) {
#if BENTLEY_AGL
        if (world::Actions_Run(director, action)) return true;
#endif
        if (action.NameHash() != ape::HashName("Mark")) return false;
        markers.emplace_back(action.GetString("Name"));
        return true;
    };
    std::vector<int> released;
    runtime.Hooks().release = [&](int entity) { released.push_back(entity); };
    runtime.SetReleaseDelay(0.5f);
    runtime.Load(doc.FindRoot("Scripts"));
    ape::Director* d = runtime.Start("Fixture", {}, nullptr, nullptr, nullptr, ape::Director_OneShotFlag);
    check(d && d->SequencesRunning(), "director starts its sequence at time zero");
    if (!d) {
#if BENTLEY_AGL
        world::Actions_SetHost({});
#endif
        return;
    }
#if BENTLEY_AGL
    check(musicEvents == std::vector<std::string>{"FixtureCue"}, "director starts the cue on state entry");
#endif
    check(markers == std::vector<std::string>{"after-start"}, "starting a waiting sequence leaves its enclosing block active");
    markers.clear();
    d->spawned = {11, 12};
    runtime.Update(0.5f);
    check(markers.empty(), "director sequence waits for the configured time");
#if BENTLEY_AGL
    check(musicEvents.size() == 1, "director leaves the cue running while the scene is active");
#endif
    runtime.ReleaseLater(10, 0);
    runtime.Update(0.5f);
    check(markers == std::vector<std::string>{"entered"} && released == std::vector<int>{10},
          "state changes retire the old sequence and release queued entities before owned spawns");
    runtime.Update(0.5f);
    check(released == std::vector<int>{10, 11, 12}, "director releases retired spawns in insertion order");
#if BENTLEY_AGL
    check(musicEvents == std::vector<std::string>{"FixtureCue", "stopped"}, "director stops the cue when the scene ends");
    world::Actions_SetHost({});
#endif
}

} // namespace

int EngineSelftest() {
    {
        using Point = std::array<float, 3>;
        constexpr std::array<ape::SplinePoint, 3> points{{
            {0, 0, 0, 1, 0, 0, 2, 0, 0},
            {3, 0, 0, 6, 0, 0, 9, 0, 0},
            {12, 0, 0},
        }};
        const auto spline = ape::BuildSpline(points, true);
        check(spline.knots == std::vector{0.f, 0.25f, 1.f}, "spline uses segment lengths for nonuniform knots");
        check(spline.Sample(-1) == Point{0, 0, 0} && spline.Sample(2) == Point{12, 0, 0} && !spline.Closed(),
              "open spline clamps at both endpoints");
        check(spline.Sample(0.25f) == Point{3, 0, 0} && spline.Sample(0.625f) == Point{7.5f, 0, 0},
              "spline samples at a knot and within the longer segment");
        check(spline.Closest({7.5f, 2, 0}) == 0.625f && spline.Closest({-2, 1, 0}) == 0 &&
              spline.Closest({13, 1, 0}) == 1, "spline projects onto a chord and clamps past the endpoints");

        auto bent = points;
        bent[0][7] = bent[1][4] = 1.f;
        const auto independent = ape::BuildSpline(bent, true);
        const auto aligned = ape::BuildSpline(bent, false);
        check(independent.segments[0][2][1] == 1.f && independent.segments[1][1][1] == 1.f &&
              aligned.segments[0][2][1] == 0.f && aligned.segments[1][1][1] == 0.f,
              "spline handle alignment respects the authored flag");

        auto repeated = points;
        repeated[0] = {3, 0, 0, 3, 0, 0, 3, 0, 0};
        const auto withZeroLengthSegment = ape::BuildSpline(repeated, true);
        check(withZeroLengthSegment.knots == std::vector{0.f, 0.f, 1.f} &&
              withZeroLengthSegment.Sample(0.5f) == Point{7.5f, 0, 0} &&
              withZeroLengthSegment.Closest({3, 2, 0}) == 0, "spline handles a zero-length segment and repeated knots");

        constexpr std::array<ape::SplinePoint, 3> zeros{};
        const auto stationary = ape::BuildSpline(zeros, true);
        check(stationary.knots == std::vector{0.f, 0.5f, 1.f} && stationary.Sample(0.75f) == Point{} &&
              stationary.Closest({1, 0, 0}) == 0 && stationary.Closed(),
              "stationary spline uses uniform knots and keeps the first nearest match");
        const auto empty = ape::BuildSpline(std::span(points).first(1), true);
        check(empty.segments.empty() && empty.Sample(0.5f) == Point{} && empty.Closest({}) == 0 && !empty.Closed(),
              "spline with fewer than two points is empty");
    }
    {
        std::array<uint8_t, 0x1d + 36 + 9> bytes{
            // Version, little-endian type, six properties and table offsets.
            2, 0x78, 0x56, 0x34, 0xf2, 0, 0, 0, 0, 6, 0, 0, 0, 24, 0, 36, 0,
            0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
            // Big-endian hashes, offsets relative to the value area, and values.
            0xab, 0, 0, 1, 0xab, 0, 0, 2, 0xab, 0, 0, 3,
            0xab, 0, 0, 3, 0xab, 0, 0, 4, 0xab, 0, 0, 3,
            0, 0, 0, 0, 0, 0, 0, 4, 0, 8, 0, 9,
            0xbf, 0xc0, 0, 0, 0xee, 0xcc, 0x88, 0x11, 0xfa,
        };
        constexpr uint32_t first = 0xab000001, alias = 0xab000002;
        constexpr uint32_t repeated = 0xab000003, shortValue = 0xab000004, missing = 0xab000005;
        const auto tag = hp::Tag2::parse(bytes);
        check(tag && tag->version() == 2 && tag->type() == 0xf2345678, "TAG2 decodes version and type");
        if (tag) {
            check(tag->f(first, 1.f) == -1.5f && tag->f(alias, 1.f) == -1.5f,
                  "TAG2 reads aliased floats");
            check(tag->u32(repeated, 0) == 0xeecc8811, "TAG2 uses the last valid duplicate value");
            check(tag->has(shortValue) && tag->u8(shortValue, 0) == 0xfa &&
                  tag->u32(shortValue, 42) == 42 && tag->f(shortValue, 42.f) == 0.f,
                  "TAG2 bounds typed reads and retains short-value defaults");
            check(!tag->has(missing) && tag->u8(missing, 42) == 42 && tag->f(missing, 42.f) == 42.f,
                  "TAG2 returns fallbacks for missing properties");
        }

        bytes[0] = 3;
        const auto nextVersion = hp::Tag2::parse(bytes);
        check(nextVersion && nextVersion->version() == 3 && nextVersion->u32(repeated, 0) == 0xeecc8811,
              "TAG2 reports versions that use the same table layout");
        const auto view = std::span<const uint8_t>(bytes);
        check(!hp::Tag2::parse(view.first(0x1c)), "TAG2 rejects a truncated header");
        check(!hp::Tag2::parse(view.first(0x1d + 35)), "TAG2 rejects a truncated offset table");
        const auto empty = hp::Tag2::parse(view.first(0x1d + 36));
        check(empty && empty->properties().empty(), "TAG2 skips offsets with no bytes in the payload");
        bytes[15] = 46;
        check(!hp::Tag2::parse(bytes), "TAG2 rejects a value area past the payload");
        bytes[15] = 36;
        bytes[13] = 23;
        check(!hp::Tag2::parse(bytes), "TAG2 rejects a name table that overlaps the offsets");
    }
    {
        static int randomCalls;
        randomCalls = 0;
        const auto randomUnit = [] { ++randomCalls; return 0.25f; };

        ape::MotionChannel inactive{.time = 1, .period = 2, .offset = 3};
        inactive.Advance(0.5f);
        check(inactive.time == 1 && inactive.Value(false) == 0, "inactive motion leaves the pose and clock alone");

        ape::MotionChannel linear{.active = true, .reverse = true, .startTime = 0.125f,
                                  .period = 1, .delay = 0.5f, .offset = 2, .amplitude = 4};
        linear.Restart(randomUnit);
        check(randomCalls == 0 && linear.time == 0.125f && !linear.reverse, "motion restart uses the authored time");
        linear.Advance(0.375f);
        check(linear.Value(false) == 2, "motion holds its offset during the delay");
        linear.Advance(0.25f);
        check(linear.Value(false) == 3, "motion ramps after its delay");
        linear.Advance(0.75f);
        check(linear.Value(false) == 6, "motion evaluates the exact end of the cycle before wrapping");
        linear.Advance(3.25f);
        check(linear.time == 0.25f && linear.Value(false) == 2, "motion wraps across multiple cycles");

        ape::MotionChannel pingPong{.active = true, .pingPong = true, .period = 2,
                                    .delay = 0.5f, .offset = 3, .amplitude = 2};
        pingPong.Advance(0.5f);
        check(pingPong.Value(false) == 5 && pingPong.Value(true) == 5, "ping-pong holds its starting peak during the delay");
        pingPong.Advance(0.5f);
        check(std::fabs(pingPong.Value(false) - 3) < 1e-5f && std::fabs(pingPong.Value(true) - 3) < 1e-5f,
              "position and rotation ping-pong cross the midpoint");
        pingPong.Advance(0.5f);
        check(std::fabs(pingPong.Value(false) - 1) < 1e-5f, "position ping-pong reaches the opposite peak");
        pingPong.Advance(1.125f);
        check(pingPong.reverse && pingPong.time == 2.375f, "ping-pong reflects at the end");
        pingPong.Advance(2.5f);
        check(!pingPong.reverse && pingPong.time == 0.125f, "ping-pong reflects at the start");
        pingPong.reverse = true;
        pingPong.randomStart = true;
        pingPong.Restart(randomUnit);
        check(randomCalls == 1 && pingPong.time == 0.625f && !pingPong.reverse, "motion random start uses the caller's RNG");

        std::array<ape::MotionChannel, 3> axes{};
        axes[0] = axes[1] = {.active = true, .offset = 90};
        axes[0].Advance(1);
        check(axes[0].time == 0 && axes[0].Value(true) == 90, "zero-period motion keeps its fixed value");
        const auto rotation = ape::MotionRotation(axes);
        const float expected[3][3] = {{0, 0, 1}, {1, 0, 0}, {0, 1, 0}};
        for (int row = 0; row < 3; ++row)
            for (int col = 0; col < 3; ++col)
                check(std::fabs(rotation[row][col] - expected[row][col]) < 0.006f, "motion composes X then Y rotation");
    }
    {
        ape::UvAnimation wrap;
        float row0[4]{}, row1[4]{};
        check(!wrap.Transform(1, 1, row0, row1), "UV animation requires a record or a script value");
        const auto randomUnit = [] { return 0.25f; };
        wrap.AddChannel({.speed = 1, .limit = 1});
        wrap.AddChannel({.speed = -1, .limit = 1, .channel = 1});
        wrap.Advance(0.25f, randomUnit);
        check(wrap.Transform(2, 3, row0, row1) && row0[0] == 2 && row1[1] == 3 &&
              row0[2] == 0.25f && row0[3] == 0.75f, "UV wrap with signed speed and caller's scale");
        wrap.Advance(1.0f, randomUnit);
        wrap.Transform(1, 1, row0, row1);
        check(row0[2] == 0.25f && row0[3] == 0.75f, "UV wrap on crossing the limit");

        ape::UvAnimation pingPong;
        pingPong.AddChannel({.speed = 1, .steps = 4, .limit = 1, .mode = 1});
        pingPong.AddChannel({.speed = 1, .limit = 1, .mode = 1, .channel = 1});
        pingPong.Advance(0.25f, randomUnit);
        pingPong.Transform(1, 1, row0, row1);
        check(row0[2] == 0.25f && std::fabs(row0[3] - 1) < 1e-5f, "UV linear and sine ping-pong");
        pingPong.Advance(1.0f, randomUnit);
        pingPong.Advance(0.25f, randomUnit);
        pingPong.Transform(1, 1, row0, row1);
        check(row0[2] == 0.5f && std::fabs(row0[3]) < 1e-5f, "UV ping-pong reverses and wraps its phase");
        pingPong.Advance(1.0f, randomUnit);
        pingPong.Advance(0.25f, randomUnit);
        pingPong.Transform(1, 1, row0, row1);
        check(row0[2] == 0.25f, "UV ping-pong reverses at zero");

        ape::UvAnimation delayed;
        delayed.AddChannel({.speed = 1, .limit = 1, .delayMin = 0.5f, .delayMax = 1.5f, .playTime = 0.25f});
        static int randomCalls;
        randomCalls = 0;
        const auto sampleDelay = [] { ++randomCalls; return 0.25f; };
        delayed.Advance(0.125f, sampleDelay);
        delayed.Advance(0.5f, sampleDelay);
        delayed.Transform(1, 1, row0, row1);
        check(randomCalls == 1 && row0[2] == 0, "UV animation waits for a delay from the caller's RNG");
        delayed.Advance(0.25f, sampleDelay);
        delayed.Advance(0.125f, sampleDelay);
        delayed.Transform(1, 1, row0, row1);
        check(randomCalls == 1 && row0[2] == 0.125f, "UV animation resumes on the frame after the delay");
        delayed.Advance(0.25f, sampleDelay);
        delayed.Transform(1, 1, row0, row1);
        check(randomCalls == 2 && row0[2] == 0.25f, "UV animation steps only the remaining play time");

        ape::UvAnimation flipbook;
        flipbook.AddChannel({.speed = 1, .steps = 4, .limit = 1, .channel = 1});
        flipbook.AddChannel({.speed = 2, .steps = 4, .limit = 1});
        flipbook.Advance(0.375f, randomUnit);
        flipbook.Transform(1, 1, row0, row1);
        check(row0[2] == 0.5f && row0[3] == 0.25f, "UV flipbook gets its column from the fractional row");

        ape::UvAnimation rotation;
        rotation.SetChannelValue(0, 0.125f);
        rotation.SetChannelValue(1, 0.25f);
        rotation.AddChannel({.speed = 1, .limit = 1, .uOffset = 0.25f, .vOffset = 0.5f, .channel = 2});
        rotation.Advance(0.25f, randomUnit);
        rotation.Transform(2, 3, row0, row1);
        check(std::fabs(row0[0]) < 1e-5f && std::fabs(row0[1] - 2) < 1e-5f &&
              std::fabs(row0[2] - 0.75f) < 1e-5f && std::fabs(row0[3] - 0.25f) < 1e-5f &&
              std::fabs(row1[0] + 3) < 1e-5f && std::fabs(row1[1]) < 1e-5f && row1[2] == 0 && row1[3] == 0,
              "UV rotation uses its pivot, replaces the offsets and scales the linear terms");
        rotation.SetChannelValue(2, 0);
        rotation.Advance(0.25f, randomUnit);
        rotation.Transform(1, 1, row0, row1);
        check(row0[2] == 0.125f && row0[3] == 0.25f, "scripted UV values hold on subsequent steps");
    }

    {
        const uint8_t bytes[] = {10, 20, 30};
        uint8_t out[4] = {};
        ape::MemoryFileCursor cursor;
        check(cursor.Read(bytes, nullptr, 0) == 0 && cursor.Tell() == 0, "zero-byte read");
        check(cursor.Read(bytes, out, 2) == 2 && out[0] == 10 && out[1] == 20 && cursor.Tell() == 2,
              "memory read advances the cursor");
        check(cursor.Read(bytes, out, sizeof out) == 1 && out[0] == 30 && cursor.Tell() == 3,
              "memory read stops at the end of the file");
        check(cursor.Read(bytes, nullptr, 1) == 0 && cursor.Tell() == 3, "memory read at EOF");
        check(cursor.Seek(sizeof bytes, -2, SEEK_END) && cursor.Tell() == 1, "seek from EOF");
        check(cursor.Seek(sizeof bytes, 1, SEEK_CUR) && cursor.Tell() == 2, "seek relative to current position");
        check(!cursor.Seek(sizeof bytes, 0, -1), "invalid seek origin");
        check(!cursor.Seek(sizeof bytes, -1, SEEK_SET), "seek before start");
        check(!cursor.Seek(sizeof bytes, 4, SEEK_SET), "seek past EOF");
        check(!cursor.Seek(sizeof bytes, std::numeric_limits<int64_t>::max(), SEEK_CUR), "seek with maximum offset");
        check(!cursor.Seek(sizeof bytes, std::numeric_limits<int64_t>::min(), SEEK_CUR), "seek with minimum offset");
        check(cursor.Tell() == 2, "failed seeks preserve the cursor");
        check(cursor.Seek(sizeof bytes, 0, SEEK_SET) && cursor.Tell() == 0, "seek to start");
        check(cursor.Seek(0, 0, SEEK_END) && cursor.Read({}, nullptr, 1) == 0, "empty memory file");

        check(ape::ApeFs::Normalize("\\Foo//./bAr/../FiLe.XMB/") == "foo/file.xmb", "normalize archive path");
        check(ape::ApeFs::Normalize("../../Folder/../.Hidden") == ".hidden", "normalize parent traversal at archive root");
        check(ape::ApeFs::Normalize("./a/..//").empty(), "normalize empty archive key");
    }

    {
        using namespace std::chrono_literals;
        ape::FrameClock clock{1.0f / 60.0f};
        const auto start = ape::FrameClock::TimePoint{} + 1s;
        clock.Start(start);
        check(clock.StepSeconds() == 1.0f / 60.0f && clock.Frame() == 0, "initial frame clock");
        clock.Sample(start + 125ms, 0.25f, std::nullopt);
        check(clock.StepSeconds() == 0.125f, "frame clock measures a variable step");
        clock.Sample(start + 1s, 0.25f, std::nullopt);
        check(clock.StepSeconds() == 0.25f, "frame clock caps a variable step");
        clock.Sample(start + 2s, 0.25f, 0.5f);
        check(clock.StepSeconds() == 0.5f, "fixed step overrides the cap");
        check(clock.LastSample() == start + 2s && clock.ElapsedSeconds(start + 2125ms) == 2.125,
              "fixed-step clock keeps the frame timestamp and real elapsed time");
        clock.Sample(start + 2125ms, 0.25f, std::nullopt);
        check(clock.StepSeconds() == 0.125f, "variable step resumes from the last fixed-step sample");
        check(clock.Frame() == 0, "sampling leaves the main loop frame unchanged");
        clock.AdvanceFrame();
        check(clock.Frame() == 1, "main loop advances the frame explicitly");
    }

    {
        const ape::InputScript script(
            "cross@4,,circle@7+3,square@7+0,unknown@7,select,lx=-1@6+3,lx=25@7,ry=999@7,"
            "sx=-5@7,sy=123@7,sz=999999999999999999999@7,");
        ape::PadState sampled;
        sampled.connected = true;
        sampled.buttons = ape::Pad_Start;
        sampled.pressed = ape::Pad_Start;
        sampled.lx = 32;
        sampled.hasAccel = true;
        sampled.accel[1] = 9.8f;
        auto frame = [&](int number) {
            auto pad = sampled;
            script.Apply(number, pad);
            return pad;
        };
        check(frame(3).buttons == ape::Pad_Start && frame(3).lx == 32, "input replay waits for its first frame");
        check(frame(4).buttons == (ape::Pad_Start | ape::Pad_Cross), "input replay starts on the requested frame");
        check(frame(6).lx == 0 && frame(6).sixaxis[0] == -1, "stick clamps at zero and sensors default to absent");
        const auto overlap = frame(7);
        check(overlap.buttons == (ape::Pad_Start | ape::Pad_Cross | ape::Pad_Circle | ape::Pad_Square),
              "input replay merges overlapping buttons with live input");
        check(overlap.lx == 25 && overlap.ry == 255 && overlap.ly == 128 && overlap.rx == 128,
              "input replay clamps sticks and applies the last active override");
        check(overlap.sixaxis[0] == 0 && overlap.sixaxis[1] == 123 && overlap.sixaxis[2] == 1023,
              "input replay maps and clamps raw sensors");
        check(overlap.pressed == sampled.pressed && overlap.connected && overlap.hasAccel && overlap.accel[1] == 9.8f,
              "input replay preserves connection, button edges and sampled acceleration");
        check(frame(8).buttons == (ape::Pad_Start | ape::Pad_Cross | ape::Pad_Circle),
              "zero duration holds a button for one frame");
        check(frame(9).buttons == (ape::Pad_Start | ape::Pad_Cross | ape::Pad_Circle) &&
                  frame(10).buttons == ape::Pad_Start,
              "default and explicit holds stop at their exclusive end frame");
        const auto after = frame(13);
        check(after.lx == 32 && after.ry == 128 && after.sixaxis[0] == -1 &&
                  after.sixaxis[1] == -1 && after.sixaxis[2] == -1,
              "expired axis and sensor overrides restore the sampled values");

        const int lastFrame = std::numeric_limits<int>::max();
        const ape::InputScript longHold("up@" + std::to_string(lastFrame) + "+6");
        auto last = sampled;
        longHold.Apply(lastFrame, last);
        check(last.buttons == (ape::Pad_Start | ape::Pad_Up), "input replay supports a hold at the frame number limit");
    }

    {
        const auto center = ape::MapGuiMousePosition(1280, 360, 2560, 720, 960, 720);
        check(center.inside && center.x == 640 && center.y == 360, "mouse maps the center of a fitted picture");
        const auto corner = ape::MapGuiMousePosition(800, 90, 2560, 720, 960, 720);
        check(corner.inside && corner.x == 0 && corner.y == 0, "mouse includes the upper left GUI edge");
        const auto topBar = ape::MapGuiMousePosition(800, 89, 2560, 720, 960, 720);
        check(!topBar.inside && topBar.y < 0, "mouse preserves coordinates outside the letterbox");
        check(!ape::MapGuiMousePosition(1760, 360, 2560, 720, 960, 720).inside &&
              !ape::MapGuiMousePosition(1280, 630, 2560, 720, 960, 720).inside,
              "mouse excludes the right and bottom GUI edges");
        const auto sideBar = ape::MapGuiMousePosition(0, 360, 1601, 720, 1601, 720);
        check(!sideBar.inside && sideBar.x == -160.5f, "mouse preserves half-pixel centering with side bars");
        check(ape::MapGuiMousePosition(0, 0, 1, 1, 1, 1).inside, "mouse maps a one-pixel picture");

        ape::MouseOrbit orbit;
        ape::MouseState mouse{.x = 500, .y = 300, .leftHeld = true};
        const std::array<float, 2> stick{0.25f, -0.5f};
        check(orbit.Apply(mouse, stick[0], stick[1]) == stick, "mouse orbit waits for a click");
        mouse.clicked = true;
        check(orbit.Apply(mouse, stick[0], stick[1]) == std::array{0.0f, 0.0f},
              "mouse orbit starts at the click position");
        mouse.clicked = false;
        mouse.x += 110;
        mouse.y -= 55;
        check(orbit.Apply(mouse, stick[0], stick[1]) == std::array{0.5f, -0.25f},
              "mouse orbit measures displacement from the click");
        mouse.x += 220;
        mouse.y -= 220;
        check(orbit.Apply(mouse, stick[0], stick[1]) == std::array{1.0f, -1.0f},
              "mouse orbit clamps both axes");
        mouse.leftHeld = false;
        check(orbit.Apply(mouse, stick[0], stick[1]) == stick, "mouse orbit release restores stick input");
        mouse.leftHeld = true;
        check(orbit.Apply(mouse, stick[0], stick[1]) == stick, "mouse orbit requires a new click after release");
    }

    // the hash (hp-decomp's checks)
    check(ape::HashName("Name") == 0x0024728bu, "hash Name");
    check(ape::HashName("Small") == 0x04b59ce7u, "hash Small");
    check(ape::HashName("GenericSpawnParams") == 0xcf1d3a8au, "hash GenericSpawnParams");
    check(ape::HashName("name") == ape::HashName("NAME"), "hash case");

    // <Tuning><var Name="Game.Type" Value="-1"/><var Name="Game.LoadingScreen.ZoomScale" Value="0.5"/>
    //   <var Name="Game.LevelName" Value="FrontEnd"/></Tuning>
    Writer w;
    w.b = {'X', 'M', 'B', 'L'};
    w.u32(0x00040000), w.b.insert(w.b.end(), {'P', 'S', '3', ' '}), w.u32(0);
    w.u16(1), w.u16(0), w.u32(0);
    uint32_t rootChildren = 0, dummy = 0;
    const uint32_t root = w.node("Tuning", 0, {}, 3, &rootChildren);
    w.put32(0x14, root);
    const uint32_t v1 = w.node("var", root, {{"Name", ape::XmbType::String, {}, "Game.Type"}, {"Value", ape::XmbType::Int, {uint32_t(-1)}, nullptr}}, 0, &dummy);
    const uint32_t v2 = w.node("var", root, {{"Name", ape::XmbType::String, {}, "Game.LoadingScreen.ZoomScale"}, {"Value", ape::XmbType::Float, {fbits(0.5f)}, nullptr}}, 0, &dummy);
    const uint32_t v3 = w.node("var", root, {{"Name", ape::XmbType::String, {}, "Game.LevelName"}, {"Value", ape::XmbType::String, {}, "FrontEnd"}}, 0, &dummy);
    w.put32(rootChildren, v1), w.put32(rootChildren + 4, v2), w.put32(rootChildren + 8, v3);
    w.put32(0xC, w.pos());

    ape::XmbDoc doc("synthetic.xml");
    check(doc.LoadFromBytes(w.b), "XMBL load");
    const ape::XmbNode t = doc.FindRoot("Tuning");
    check(bool(t) && t.ChildCount() == 3, "root / children");
    const ape::XmbNode a = t.FirstChild("var");
    const ape::XmbNode b = a.NextSibling("var");
    check(b.Offset() == v2 && b.NextSibling("var").Offset() == v3 && !b.NextSibling("var").NextSibling("var"), "siblings");
    int32_t i = 0;
    float f = 0;
    uint32_t u = 0;
    check(a.GetInt(ape::HashName("Value"), &i, 7) == 0 && i == -1, "GetInt int");
    check(b.GetInt(ape::HashName("Value"), &i, 7) == 0 && i == 0, "GetInt float truncates");
    check(a.GetFloat(ape::HashName("Value"), &f, 2.0f) == 0 && f == -1.0f, "GetFloat int");
    check(a.GetFloat(ape::HashName("Missing"), &f, 2.0f) == 1 && f == 2.0f, "GetFloat missing -> 1");
    check(a.GetU32(ape::HashName("Name"), &u, 0) == 0 && u == ape::HashName("Game.Type"), "GetU32 string -> hash");
    float vec[2];
    const float zero2[2] = {0, 0};
    check(b.GetVec2(ape::HashName("Value"), vec, zero2) == 2, "GetVec2 wrong type -> 2");
    check(std::strcmp(a.GetString("Name"), "Game.Type") == 0, "GetString");
    check(a.GetString("Value") == nullptr, "GetString non-string");

    // the tuning registry and the loader on this document
    auto& reg = ape::Tune_Registry();
    check(reg.size() == 1735, "registry size");
    ape::TuneVar* zoom = ape::Tune_Find("Game.LoadingScreen.ZoomScale");
    check(zoom && zoom->type == ape::TuneType::Float && zoom->f == 0.85f, "ZoomScale default");
    ape::TuneVar* enable = ape::Tune_Find("Game.LoadingScreen.Enable");
    check(enable && enable->type == ape::TuneType::Bool && enable->b, "LoadingScreen.Enable default");

    // the level-def handler tree: a registered path resolves, an unregistered parent drops the handler
    ape::LevelDefXml_RegisterHandlers();
    int called = 0;
    ape::LevelDefXml_RegisterHandler("Nowhere.Child", [&](const ape::XmbNode&) { return ++called, 1; }, false);
    check(called == 0, "handler registry");

#if BENTLEY_AGL
    {
        // spawning and removing a skinned entity over and over keeps one bone palette per slot (hp-alterego: the
        // recycled slot took its template's boneRow, SetBones appended a palette per spawn, the bone buffer the frame
        // uploads grew without end: a stage's thousand NanoBots filled the GPU's GTT)
        agl::Level L;
        agl::InstanceState templ;
        templ.name = "template";
        L.instances.push_back(templ);   // the template
        L.instances.push_back(templ);   // its clone's slot
        std::vector<float> rows(20 * 12, 1.0f);
        check(agl::SetBones(L, 1, rows.data(), 20), "SetBones first palette");
        const size_t baseline = L.bones.size();
        for (int k = 0; k < 1000; ++k) {
            agl::ReuseInstance(L, 1, L.instances[0]);   // removed, spawned again in the same slot
            agl::SetBones(L, 1, rows.data(), 20);
        }
        check(L.bones.size() == baseline, "bone palettes flat over 1000 respawns");
    }
#endif
    g_fail += gui::GuiSelftest();
    checkGuiScene();
    // the progression save's layout (game/save.h)
    check(game::save::SelfTest(), "save layout");
    checkDirectorTransition();
    checkDebugControls();
    checkDisplayPolicy();
    checkPadInput();
    checkPadRumble();
    checkParticleRandom();
    checkParticleEmission();
    checkParticleMotion();
    checkLightFlicker();
    std::printf("engine selftest: %s\n", g_fail ? "FAILED" : "ok");
    return g_fail ? 1 : 0;
}
