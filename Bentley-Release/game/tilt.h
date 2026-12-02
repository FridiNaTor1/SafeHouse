#pragma once
// Spark Runner's tilt (notes/SPARKRUNNER.md "Controls"). The original reads the SIXAXIS accelerometer and nothing else:
// FUN_002d45b8 averages the last 0.25 s of samples (FUN_00330b9c: the pad's ring of 360 x (x, y, z), 0.25 s / the
// sample period of them), normalises the mean, and turns its x and z into the world's gravity
//   G = Mechanic.SparkRunner.Gravity x 2 x normalize(-n.x, -1, -n.z)          (19.6 m/s^2, tilted up to 45 degrees)
// which C8e1a08::vf24 hands to hkpWorld::setGravity every frame (the ball's gravity factor 9.75 makes it 191 m/s^2),
// after removing the part along the ball's velocity once it rolls at Mechanic.SparkRunner.MaxVelocity or faster.
// Verified against RPCS3 (routes/sr1_physics_tilt.json, the traced setGravity): raw (512, 399, 400) -> (0, -16.03,
// 11.28), raw (400, 399, 512) -> (11.28, -16.03, 0), raw (430, 399, 430) -> (8.07, -15.93, 8.07).
//
// Ours feeds that same accelerometer path from whatever the player has (the user's decision, HACKPACK_COMMON.md):
//  - gyro pads (DualShock 4 / DualSense / Switch / Steam Deck / Steam Controller ...): SDL's accelerometer, mapped to
//    the pad's tilt right / forward, optionally relative to the pose at the countdown (recentre);
//  - the mouse: hold the button and move to tilt (the farther from where the button went down, the more tilt; full
//    tilt at the range), let go to level the board again;
//  - the left stick on pads without gyro (proportional: a slight push is a slight tilt, full is full);
// each becomes a pad tilt (right, forward) in the unit disc, then a SIXAXIS reading of a pad tilted that way, which
// goes through the original's averaging and formula unchanged, so the ball's response is the original's.
#include <array>
#include <cstdint>
#include <deque>
#include <string>

namespace ape { struct PadState; }

namespace game::tilt {

using V3 = std::array<float, 3>;

// ---------------------------------------------------------------- the original's maths (FUN_002d45b8, vf24)
// a SIXAXIS sample in g (the pad's frame: x right, y = -1 at rest, z towards the player; raw (v - 512) / 113)
V3 SixaxisFromRaw(int x, int y, int z);
// G from the averaged reading (a = the mean, gravityTune = Mechanic.SparkRunner.Gravity, 9.8)
V3 GravityFromSixaxis(V3 mean, float gravityTune);
// vf24 0x2d5ae8: at MaxVelocity or faster, no gravity along the velocity (the ball cannot be tilted faster)
V3 ClampAlongVelocity(V3 g, V3 vel, float maxVelocity);
// the SIXAXIS reading of a pad whose gravity tilt (the world's x, z of -n) is d (|d| <= 1)
V3 SixaxisForWorldTilt(float dx, float dz);

// FUN_00330b9c: the mean of the samples of the last `window` seconds (at least one sample)
class Averager {
public:
    void Push(double t, V3 a);
    bool Mean(double now, float window, V3* out) const;   // false: no sample yet (the original: straight down)
    void Clear() { m_s.clear(); }
private:
    std::deque<std::pair<double, V3>> m_s;
};

// ---------------------------------------------------------------- our inputs
enum class Source { None, Gyro, Mouse, Stick, Script };
const char* SourceName(Source s);

struct Settings {
    std::string mode = "Auto";   // Auto / Gyro / Mouse / Stick ([Spark Runner] Tilt Input)
    float sensitivity = 1.0f;    // gyro / stick: the tilt per degree / deflection, x (Tilt Sensitivity %)
    float mouseRange = 220;      // the mouse's full tilt, in pixels of the 1280 x 720 GUI space / sensitivity
    float mouseSensitivity = 1.0f;
    bool invertX = false, invertY = false;
    int mouseButton = 0;         // GLFW mouse button held to tilt (0 left, 1 right, 2 middle)
    bool gyroRecentre = true;    // the gyro's level = the pad's pose at each countdown (Off: the original's absolute)
    float stickDeadZone = 0.12f; // radial, rescaled (a slight push past it is a slight tilt)
    float gyroDeadZone = 0.02f;  // (sin of ~1 degree: a pad lying still reads as level)
};
Settings LoadSettings();         // Settings.ini [Spark Runner] (unknown to the shared schema: kept keys, defaults written)

// the per-frame tilt: (right, forward) in the unit disc, from the active source
class Input {
public:
    void SetSettings(const Settings& s) { m_set = s; }
    const Settings& GetSettings() const { return m_set; }
    // one frame: the pad (its accelerometer / stick), the mouse (window cursor in pixels, the button), dt
    void Update(const ape::PadState& pad, double cursorX, double cursorY, bool mouseHeld, float dt);
    void Recentre();                // the gyro's level := now; the mouse / stick are already relative
    float Right() const { return m_right; }
    float Forward() const { return m_forward; }
    Source Active() const { return m_active; }
    bool GyroAvailable() const { return m_gyro; }
    bool MouseHeld() const { return m_mouseHeld; }
    // scripted SIXAXIS (--input sx= / sy= / sz=, the RPCS3 routes' tilt): the raw reading wins while set
    bool Scripted() const { return m_scripted; }
    V3 ScriptedReading() const { return m_scriptReading; }
private:
    Settings m_set;
    float m_right = 0, m_forward = 0;
    Source m_active = Source::None, m_last = Source::None;
    bool m_gyro = false, m_mouseHeld = false, m_scripted = false;
    V3 m_scriptReading{0, -1, 0};
    V3 m_up{0, 1, 0};                 // the gyro's level (the pad's "up" in its own frame, SDL axes, normalised)
    bool m_haveUp = false, m_recentreNext = true;
    V3 m_lastAccel{0, 1, 0};
    double m_downX = 0, m_downY = 0;  // where the mouse button went down
    float m_mouseR = 0, m_mouseF = 0;
    float m_stickR = 0, m_stickF = 0, m_gyroR = 0, m_gyroF = 0;
};

int Selftest();   // ctest bentley-tilt: the formula against the RPCS3 traces, the mappings (no game data)

} // namespace game::tilt
