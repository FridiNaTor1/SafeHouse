// Spark Runner's tilt: the original's accelerometer path (FUN_002d45b8 / FUN_00330b9c / C8e1a08::vf24) and our input
// sources mapped onto it (game/tilt.h, notes/SPARKRUNNER.md "Controls").
#include "tilt.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>

#include "../ape/core.h"
#if !defined(BENTLEY_TILT_NO_SETTINGS)
#include "hackpack_settings.h"
#endif

namespace game::tilt {

namespace {
float dot(V3 a, V3 b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
float len(V3 a) { return std::sqrt(dot(a, a)); }
V3 mul(V3 a, float k) { return {a[0] * k, a[1] * k, a[2] * k}; }
V3 sub(V3 a, V3 b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
V3 cross(V3 a, V3 b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
V3 norm(V3 a) {
    const float l = len(a);
    return l > 1e-9f ? mul(a, 1.0f / l) : V3{0, 0, 0};
}
// (x, y) clamped to the unit disc
void disc(float& x, float& y) {
    const float l = std::hypot(x, y);
    if (l > 1) x /= l, y /= l;
}
// a radial dead zone, the rest rescaled to 0..1 (a slight push past the dead zone is a slight tilt)
void deadZone(float& x, float& y, float dz) {
    const float l = std::hypot(x, y);
    if (l <= dz || l <= 1e-6f) {
        x = y = 0;
        return;
    }
    const float k = std::min(1.0f, (l - dz) / std::max(1e-3f, 1 - dz)) / l;
    x *= k, y *= k;
}
} // namespace

V3 SixaxisFromRaw(int x, int y, int z) { return {float(x - 512) / 113.0f, float(y - 512) / 113.0f, float(z - 512) / 113.0f}; }

V3 GravityFromSixaxis(V3 mean, float gravityTune) {
    // FUN_002d45b8: n = mean / |mean| (when |mean| > 1e-5); its x and z, negated, with -1: normalised, x Gravity x 2
    float nx = 0, nz = 0;
    const float l = len(mean);
    if (l > 9.999999747378752e-06f) nx = mean[0] / l, nz = mean[2] / l;
    const float k = gravityTune * 2.0f, r = 1.0f / std::sqrt(nx * nx + 1.0f + nz * nz);
    return {k * (-nx * r), k * (-1.0f * r), k * (-nz * r)};
}

V3 ClampAlongVelocity(V3 g, V3 vel, float maxVelocity) {
    const float vv = dot(vel, vel);
    if (vv < maxVelocity * maxVelocity) return g;
    const float gv = dot(g, vel);
    if (!(gv > 0)) return g;
    return sub(g, mul(vel, gv / vv));
}

V3 SixaxisForWorldTilt(float dx, float dz) {
    disc(dx, dz);
    // G ~ (-n.x, -1, -n.z): a world tilt d wants n.x = -d.x, n.z = -d.z, the rest of the unit reading on -y (a pad
    // tilted that far: |d| = sin of its tilt; the board then tilts by atan(|d|), at most 45 degrees)
    const float rest = std::sqrt(std::max(0.0f, 1 - dx * dx - dz * dz));
    return {-dx, -rest, -dz};
}

void Averager::Push(double t, V3 a) {
    m_s.emplace_back(t, a);
    while (m_s.size() > 360) m_s.pop_front();   // (the pad's ring: 360 samples)
}
bool Averager::Mean(double now, float window, V3* out) const {
    if (m_s.empty()) return false;
    V3 sum{0, 0, 0};
    int n = 0;
    for (auto it = m_s.rbegin(); it != m_s.rend(); ++it) {
        // the newest samples within the window (at least one: FUN_00330b9c takes max(1, window / period))
        if (n > 0 && now - it->first > window + 1e-6) break;
        sum = {sum[0] + it->second[0], sum[1] + it->second[1], sum[2] + it->second[2]};
        ++n;
    }
    *out = mul(sum, 1.0f / float(n));
    return true;
}

const char* SourceName(Source s) {
    switch (s) {
    case Source::Gyro: return "gyro";
    case Source::Mouse: return "mouse";
    case Source::Stick: return "stick";
    case Source::Script: return "script";
    default: return "none";
    }
}

Settings SettingsFrom(const IniKeys& keys, bool* added) {
    Settings s;
    bool write = false;
    // [Spark Runner]: keys the shared schema does not know (kept by the INI layer), written once with their defaults
    auto get = [&](const char* key, const std::string& def) {
        if (const std::string* v = keys.find ? keys.find(key) : nullptr) return *v;
        if (keys.set) keys.set(key, def);
        write = true;
        return def;
    };
    auto onOff = [](const std::string& v) { return v == "On" || v == "on" || v == "1" || v == "true" || v == "Yes"; };
    auto pct = [](const std::string& v, float def) {
        const float f = float(std::atof(v.c_str()));
        return f > 0 ? std::clamp(f / 100.0f, 0.1f, 5.0f) : def;
    };
    s.mode = get("Tilt Input", "Auto");
    s.sensitivity = pct(get("Tilt Sensitivity", "100"), 1.0f);
    s.mouseSensitivity = pct(get("Mouse Tilt Sensitivity", "100"), 1.0f);
    s.invertX = onOff(get("Invert Tilt X", "Off"));
    s.invertY = onOff(get("Invert Tilt Y", "Off"));
    const std::string mb = get("Mouse Tilt Button", "Left");
    s.mouseButton = mb == "Right" ? 1 : mb == "Middle" ? 2 : 0;
    s.gyroRecentre = onOff(get("Gyro Recentre At Countdown", "On"));
    s.stickDeadZone = std::clamp(pct(get("Stick Dead Zone", "12"), 0.12f), 0.0f, 0.6f);
    if (added) *added = write;
    return s;
}

#if !defined(BENTLEY_TILT_NO_SETTINGS)
Settings LoadSettings() {
    const std::string& dir = ape::Config().userDir;
    if (dir.empty()) return Settings{};
    cane::settings::HackpackSettings ini;
    cane::settings::loadHackpack(cane::path(dir), ini);
    IniKeys keys;
    keys.find = [&](const char* key) { return ini.unknown.find("Spark Runner", key); };
    keys.set = [&](const char* key, const std::string& v) { ini.unknown.set("Spark Runner", key, v); };
    bool write = false;
    const Settings s = SettingsFrom(keys, &write);
    if (write) cane::settings::saveHackpack(cane::path(dir), ini);
    return s;
}
#else
Settings LoadSettings() { return {}; }
#endif

void Input::Recentre() { m_recentreNext = true; }

void Input::Update(const ape::PadState& pad, double cursorX, double cursorY, bool mouseHeld, float dt) {
    (void)dt;
    const std::string& mode = m_set.mode;
    const bool allowGyro = mode == "Auto" || mode == "Gyro";
    const bool allowMouse = mode == "Auto" || mode == "Mouse";
    const bool allowStick = mode == "Auto" || mode == "Stick";
    // scripted SIXAXIS (tests, the RPCS3 routes): wins while set
    m_scripted = pad.sixaxis[0] >= 0 || pad.sixaxis[1] >= 0 || pad.sixaxis[2] >= 0;
    if (m_scripted) {
        m_scriptReading = SixaxisFromRaw(pad.sixaxis[0] >= 0 ? pad.sixaxis[0] : 512, pad.sixaxis[1] >= 0 ? pad.sixaxis[1] : 399,
                                         pad.sixaxis[2] >= 0 ? pad.sixaxis[2] : 512);
        m_active = Source::Script;
        m_right = m_forward = 0;
        return;
    }
    // the gyro pad's accelerometer (SDL: m/s^2, x right, y up out of the pad's face, z towards the player). The pad's
    // "up" relative to its level pose: tilting the right side down moves it towards -x, the far edge down towards +z
    m_gyro = allowGyro && pad.hasAccel && len(V3{pad.accel[0], pad.accel[1], pad.accel[2]}) > 2.0f;
    m_gyroR = m_gyroF = 0;
    if (m_gyro) {
        const V3 a = norm(V3{pad.accel[0], pad.accel[1], pad.accel[2]});
        m_lastAccel = a;
        if (m_recentreNext || !m_haveUp) {
            m_up = m_set.gyroRecentre && m_recentreNext ? a : V3{0, 1, 0};
            m_haveUp = true;
            m_recentreNext = false;
        }
        // the level frame: y = m_up, x = the pad's x made perpendicular, z = x cross y
        V3 ex = norm(sub(V3{1, 0, 0}, mul(m_up, m_up[0])));
        if (len(ex) < 0.5f) ex = {1, 0, 0};
        const V3 ez = cross(ex, m_up);
        float r = -dot(a, ex), f = dot(a, ez);
        // (a phone's own accelerometer: x the Vita build's gain, PadState::accelGain; a pad's: 1)
        r *= m_set.sensitivity * pad.accelGain, f *= m_set.sensitivity * pad.accelGain;
        const float l = std::hypot(r, f);
        if (l < m_set.gyroDeadZone) r = f = 0;
        disc(r, f);
        m_gyroR = r, m_gyroF = f;
    } else {
        m_haveUp = false;
    }
    // the mouse: held = tilt by the cursor's offset from where the button went down (full tilt at mouseRange px)
    if (allowMouse && mouseHeld && !m_mouseHeld) m_downX = cursorX, m_downY = cursorY;
    m_mouseHeld = allowMouse && mouseHeld;
    if (m_mouseHeld) {
        const float range = std::max(20.0f, m_set.mouseRange / std::max(0.1f, m_set.mouseSensitivity));
        float r = float(cursorX - m_downX) / range, f = float(m_downY - cursorY) / range;
        disc(r, f);
        m_mouseR = r, m_mouseF = f;
    } else {
        m_mouseR = m_mouseF = 0;   // let go: the board levels again
    }
    // the left stick (pads without gyro; on gyro pads too, while deflected): proportional, radial dead zone
    float sx = (float(pad.lx) - 128.0f) / 127.0f, sy = (float(pad.ly) - 128.0f) / 127.0f;
    sx = std::clamp(sx, -1.0f, 1.0f), sy = std::clamp(sy, -1.0f, 1.0f);
    deadZone(sx, sy, m_set.stickDeadZone);
    m_stickR = sx * m_set.sensitivity, m_stickF = -sy * m_set.sensitivity;
    disc(m_stickR, m_stickF);
    // the active source: the mouse while held, the stick while deflected, else the gyro (the last one used)
    Source s = Source::None;
    if (m_mouseHeld) s = Source::Mouse;
    else if (allowStick && (m_stickR != 0 || m_stickF != 0)) s = Source::Stick;
    else if (allowGyro && m_gyro) s = Source::Gyro;
    else if (allowStick && pad.connected) s = Source::Stick;
    m_active = s;
    float r = 0, f = 0;
    if (s == Source::Mouse) r = m_mouseR, f = m_mouseF;
    else if (s == Source::Stick) r = m_stickR, f = m_stickF;
    else if (s == Source::Gyro) r = m_gyroR, f = m_gyroF;
    if (m_set.invertX) r = -r;
    if (m_set.invertY) f = -f;
    m_right = r, m_forward = f;
}

// ---------------------------------------------------------------- the shake (Sly 4)
float SixaxisChannel(float g) {
    // FUN_0056fca8: (raw - 512) / 511, |v| <= 0.01 -> 0; the SIXAXIS's 113 counts a g (raw 0 .. 1023)
    const float v = std::clamp(g * 113.0f / 511.0f, -512.0f / 511.0f, 1.0f);
    return std::fabs(v) <= 0.01f ? 0.0f : v;
}

float ShakeInput::Magnitude() const { return len(m_ch); }

void ShakeInput::Reset() {
    m_stickSide = 0, m_mouseDir = 0, m_haveMouse = false;
    m_last = Source::None;
}

void ShakeInput::Update(const ape::PadState& pad, double cursorX, double cursorY, bool mouseOk) {
    (void)cursorY;
    const std::string& mode = m_set.mode;
    const bool allowGyro = mode == "Auto" || mode == "Gyro";
    const bool allowMouse = mode == "Auto" || mode == "Mouse";
    const bool allowStick = mode == "Auto" || mode == "Stick";
    // the pad at rest (no gyro): gravity alone, y down (raw 399)
    m_ch = {0, SixaxisChannel(-1.0f), 0};
    Source shook = Source::None;
    // scripted SIXAXIS (--input sx= / sy= / sz=): the raw channels
    if (pad.sixaxis[0] >= 0 || pad.sixaxis[1] >= 0 || pad.sixaxis[2] >= 0) {
        auto ch = [](int raw, int rest) {
            const float v = float((raw >= 0 ? raw : rest) - 512) / 511.0f;
            return std::fabs(v) <= 0.01f ? 0.0f : v;
        };
        m_ch = {ch(pad.sixaxis[0], 512), ch(pad.sixaxis[1], 399), ch(pad.sixaxis[2], 512)};
        m_active = Source::Script;
        return;
    }
    // a gyro pad: its accelerometer (SDL: m/s^2, x right, y out of the face, z towards the player; the SIXAXIS: y down
    // at rest), gravity included
    m_gyro = allowGyro && pad.hasAccel && len(V3{pad.accel[0], pad.accel[1], pad.accel[2]}) > 2.0f;
    if (m_gyro) {
        const float k = pad.accelGain / 9.80665f;
        m_ch = {SixaxisChannel(pad.accel[0] * k), SixaxisChannel(-pad.accel[1] * k), SixaxisChannel(pad.accel[2] * k)};
        if (len(m_ch) > 0.35f) shook = Source::Gyro;   // (well past rest, 0.221: the prompt follows the pad)
    }
    // the stick's waggle: a full-scale reading at each reversal from one side past shakeStick to the other
    const float sx = std::clamp((float(pad.lx) - 128.0f) / 127.0f, -1.0f, 1.0f);
    const int side = sx >= m_set.shakeStick ? 1 : sx <= -m_set.shakeStick ? -1 : 0;
    if (allowStick && side != 0) {
        if (m_stickSide != 0 && side != m_stickSide) {
            m_ch[0] = side > 0 ? 1.0f : -1.0f;
            shook = Source::Stick;
        }
        m_stickSide = side;
    }
    // the mouse's swipe: a full-scale reading at each turn of direction after shakeMouseTravel pixels
    if (allowMouse && mouseOk) {
        if (m_haveMouse) {
            const double dx = cursorX - m_mouseX;
            const int dir = dx > 0.5 ? 1 : dx < -0.5 ? -1 : 0;
            if (dir != 0 && dir != m_mouseDir) {
                if (m_mouseDir != 0 && std::fabs(m_mouseX - m_turnX) >= m_set.shakeMouseTravel) {
                    m_ch[0] = dir > 0 ? 1.0f : -1.0f;
                    shook = Source::Mouse;
                }
                m_turnX = m_mouseX, m_mouseDir = dir;
            }
        } else {
            m_turnX = cursorX, m_mouseDir = 0;
        }
        m_mouseX = cursorX, m_haveMouse = true;
    } else {
        m_haveMouse = false, m_mouseDir = 0;
    }
    if (shook != Source::None) m_last = shook;
    // the prompt's source: the last one shaken while still allowed, else the pad's gyro, its stick, the mouse
    Source a = m_last;
    if ((a == Source::Gyro && !m_gyro) || (a == Source::Stick && !(allowStick && pad.connected)) || (a == Source::Mouse && !allowMouse))
        a = Source::None;
    if (a == Source::None) {
        if (m_gyro) a = Source::Gyro;
        else if (allowStick && pad.connected) a = Source::Stick;
        else if (allowMouse) a = Source::Mouse;
        else if (allowStick) a = Source::Stick;
    }
    m_active = a;
}

// ---------------------------------------------------------------- selftest (ctest bentley-tilt)
namespace {
int g_fail = 0;
void check(bool ok, const char* what) {
    if (!ok) {
        ++g_fail;
        std::fprintf(stderr, "tilt selftest: FAIL %s\n", what);
    }
}
bool near(V3 a, V3 b, float e) { return std::fabs(a[0] - b[0]) < e && std::fabs(a[1] - b[1]) < e && std::fabs(a[2] - b[2]) < e; }
} // namespace

int Selftest() {
    g_fail = 0;
    // the RPCS3 traces (routes/sr1_physics_tilt.json -> setGravity)
    check(near(GravityFromSixaxis(SixaxisFromRaw(512, 399, 400), 9.8f), {0, -16.03f, 11.28f}, 0.02f), "raw z 400");
    check(near(GravityFromSixaxis(SixaxisFromRaw(400, 399, 512), 9.8f), {11.28f, -16.03f, 0}, 0.02f), "raw x 400");
    check(near(GravityFromSixaxis(SixaxisFromRaw(512, 399, 624), 9.8f), {0, -16.03f, -11.28f}, 0.02f), "raw z 624");
    check(near(GravityFromSixaxis(SixaxisFromRaw(430, 399, 430), 9.8f), {8.07f, -15.93f, 8.07f}, 0.03f), "raw 430 430");
    check(near(GravityFromSixaxis(SixaxisFromRaw(594, 399, 430), 9.8f), {-8.07f, -15.93f, 8.07f}, 0.03f), "raw 594 430");
    check(near(GravityFromSixaxis(SixaxisFromRaw(512, 399, 512), 9.8f), {0, -19.6f, 0}, 1e-4f), "level");
    check(near(GravityFromSixaxis({0, 0, 0}, 9.8f), {0, -19.6f, 0}, 1e-4f), "no reading");
    // the velocity clamp (frame 5481: z removed while rolling along z at the max)
    check(near(ClampAlongVelocity({0, -16.03f, 11.28f}, {0, 0, 46}, 46), {0, -16.03f, 0}, 1e-3f), "clamp at max");
    check(near(ClampAlongVelocity({0, -16.03f, 11.28f}, {0, 0, 40}, 46), {0, -16.03f, 11.28f}, 1e-6f), "below max");
    check(near(ClampAlongVelocity({0, -16.03f, -11.28f}, {0, 0, 50}, 46), {0, -16.03f, -11.28f}, 1e-6f), "against the velocity");
    // our tilts through the original's formula: full tilt = 45 degrees, a slight tilt is slight, direction kept
    {
        const V3 g = GravityFromSixaxis(SixaxisForWorldTilt(1, 0), 9.8f);
        check(std::fabs(std::atan2(g[0], -g[1]) - 0.785398f) < 1e-3f, "full tilt 45 degrees");
        const V3 h = GravityFromSixaxis(SixaxisForWorldTilt(0, -0.1f), 9.8f);
        check(h[2] < 0 && std::fabs(h[0]) < 1e-5f && std::fabs(std::atan2(-h[2], -h[1]) - std::atan(0.1f)) < 1e-3f, "slight tilt");
        const V3 d = GravityFromSixaxis(SixaxisForWorldTilt(3, 4), 9.8f);   // (clamped to the disc)
        check(std::fabs(d[0] / d[2] - 0.75f) < 1e-3f && std::fabs(std::hypot(d[0], d[2]) / -d[1] - 1) < 1e-3f, "disc clamp");
    }
    // the averaging: 0.25 s of samples
    {
        Averager av;
        for (int i = 0; i < 60; ++i) av.Push(i / 60.0, i < 45 ? V3{0, -1, 0} : V3{1, -1, 0});
        V3 m;
        check(av.Mean(59 / 60.0, 0.25f, &m) && std::fabs(m[0] - 15.0f / 16.0f) < 1e-4f, "mean of the last 0.25 s");
        Averager e;
        check(!e.Mean(0, 0.25f, &m), "no samples");
    }
    // the inputs
    {
        ape::PadState pad;
        pad.connected = true;
        Input in;
        Settings s;
        in.SetSettings(s);
        pad.lx = 255, pad.ly = 128;
        in.Update(pad, 0, 0, false, 1 / 60.0f);
        check(in.Active() == Source::Stick && std::fabs(in.Right() - 1) < 1e-3f && std::fabs(in.Forward()) < 1e-3f, "stick full right");
        pad.lx = 128 + 30;
        in.Update(pad, 0, 0, false, 1 / 60.0f);
        check(in.Right() > 0.05f && in.Right() < 0.25f, "stick slight");
        pad.lx = 128 + 10;
        in.Update(pad, 0, 0, false, 1 / 60.0f);
        check(in.Right() == 0, "stick dead zone");
        pad.lx = 128, pad.ly = 0;
        in.Update(pad, 0, 0, false, 1 / 60.0f);
        check(in.Forward() > 0.99f, "stick up = forward");
        // the mouse: held, 110 px right of where it went down = half tilt; released = level
        pad.ly = 128;
        in.Update(pad, 500, 300, true, 1 / 60.0f);
        in.Update(pad, 610, 300, true, 1 / 60.0f);
        check(in.Active() == Source::Mouse && std::fabs(in.Right() - 0.5f) < 1e-3f, "mouse half tilt");
        in.Update(pad, 610, 80, true, 1 / 60.0f);
        check(std::hypot(in.Right(), in.Forward()) <= 1.0001f && in.Forward() > 0.85f, "mouse up = forward, clamped");
        in.Update(pad, 610, 80, false, 1 / 60.0f);
        check(in.Right() == 0 && in.Forward() == 0, "mouse released");
        // the gyro (SDL axes): level, right side down, far edge down; recentred at an angle
        pad.hasAccel = true;
        pad.accel[0] = 0, pad.accel[1] = 9.81f, pad.accel[2] = 0;
        in.Recentre();
        in.Update(pad, 0, 0, false, 1 / 60.0f);
        check(in.Active() == Source::Gyro && in.Right() == 0 && in.Forward() == 0, "gyro level");
        const float s30 = 9.81f * 0.5f, c30 = 9.81f * 0.8660254f;
        pad.accel[0] = -s30, pad.accel[1] = c30, pad.accel[2] = 0;
        in.Update(pad, 0, 0, false, 1 / 60.0f);
        check(std::fabs(in.Right() - 0.5f) < 1e-3f && std::fabs(in.Forward()) < 1e-3f, "gyro right side down 30");
        pad.accel[0] = 0, pad.accel[1] = c30, pad.accel[2] = s30;
        in.Update(pad, 0, 0, false, 1 / 60.0f);
        check(std::fabs(in.Forward() - 0.5f) < 1e-3f && std::fabs(in.Right()) < 1e-3f, "gyro far edge down 30");
        // held tilted towards the player by 30 degrees at the countdown: that pose is level
        pad.accel[0] = 0, pad.accel[1] = c30, pad.accel[2] = -s30;
        in.Recentre();
        in.Update(pad, 0, 0, false, 1 / 60.0f);
        check(std::fabs(in.Forward()) < 1e-3f && std::fabs(in.Right()) < 1e-3f, "gyro recentred");
        pad.accel[0] = 0, pad.accel[1] = 9.81f, pad.accel[2] = 0;
        in.Update(pad, 0, 0, false, 1 / 60.0f);
        check(std::fabs(in.Forward() - 0.5f) < 1e-3f, "gyro forward from the recentred pose");
        // the stick still wins on a gyro pad while deflected
        pad.lx = 0;
        in.Update(pad, 0, 0, false, 1 / 60.0f);
        check(in.Active() == Source::Stick && in.Right() < -0.99f, "stick over gyro");
        s.mode = "Stick";
        in.SetSettings(s);
        pad.lx = 128;
        in.Update(pad, 0, 0, true, 1 / 60.0f);
        check(in.Active() == Source::Stick && in.Forward() == 0 && !in.GyroAvailable() && !in.MouseHeld(), "stick-only ignores motion and mouse");
        s.mode = "Auto";
        in.SetSettings(s);
        // scripted SIXAXIS
        pad.lx = 128;
        pad.sixaxis[2] = 400;
        in.Update(pad, 0, 0, false, 1 / 60.0f);
        check(in.Scripted() && near(GravityFromSixaxis(in.ScriptedReading(), 9.8f), {0, -16.03f, 11.28f}, 0.02f), "scripted raw");
        // invert
        pad.sixaxis[2] = -1;
        s.invertX = true;
        in.SetSettings(s);
        pad.hasAccel = false, pad.lx = 255;
        in.Update(pad, 0, 0, false, 1 / 60.0f);
        check(in.Right() < -0.99f, "invert x");
    }
    // the shared settings: defaults written once, kept values read back
    {
        std::map<std::string, std::string> kept;
        IniKeys keys;
        keys.find = [&](const char* k) -> const std::string* { auto it = kept.find(k); return it == kept.end() ? nullptr : &it->second; };
        keys.set = [&](const char* k, const std::string& v) { kept[k] = v; };
        bool added = false;
        Settings a = SettingsFrom(keys, &added);
        check(added && a.mode == "Auto" && kept["Tilt Input"] == "Auto" && kept["Stick Dead Zone"] == "12", "settings defaults");
        kept["Tilt Input"] = "Stick", kept["Tilt Sensitivity"] = "150";
        a = SettingsFrom(keys, &added);
        check(!added && a.mode == "Stick" && std::fabs(a.sensitivity - 1.5f) < 1e-4f, "settings read back");
    }
    // the shake (Sly 4's QTE: FUN_003d360c's |channels| > 0.5)
    {
        check(std::fabs(SixaxisChannel(-1) + 113.0f / 511.0f) < 1e-5f && SixaxisChannel(0.04f) == 0 && SixaxisChannel(9) == 1.0f, "channel scale");
        ShakeInput sh;
        Settings s;
        sh.SetSettings(s);
        ape::PadState pad;
        pad.connected = true;
        sh.Update(pad, 0, 0, false);
        check(sh.Magnitude() < 0.5f && sh.Active() == Source::Stick, "shake rest (pad)");
        // a waggle: right, left (one shake), left again (none), right (one)
        pad.lx = 255;
        sh.Update(pad, 0, 0, false);
        check(sh.Magnitude() < 0.5f, "stick first side");
        pad.lx = 0;
        sh.Update(pad, 0, 0, false);
        check(sh.Magnitude() > 0.99f && sh.Active() == Source::Stick, "stick reversal shakes");
        sh.Update(pad, 0, 0, false);
        check(sh.Magnitude() < 0.5f, "stick held: no shake");
        pad.lx = 140;
        sh.Update(pad, 0, 0, false);
        pad.lx = 255;
        sh.Update(pad, 0, 0, false);
        check(sh.Magnitude() > 0.99f, "stick back through the centre shakes");
        // the mouse: 100 px right then left = a shake at the turn; a 20 px jitter is none
        pad.lx = 128;
        pad.connected = false;
        ShakeInput m;
        m.SetSettings(s);
        m.Update(pad, 600, 300, true);
        m.Update(pad, 650, 300, true);
        m.Update(pad, 700, 300, true);
        m.Update(pad, 690, 300, true);
        check(m.Magnitude() > 0.99f && m.Active() == Source::Mouse, "mouse swipe turn shakes");
        m.Update(pad, 700, 300, true);
        check(m.Magnitude() < 0.5f, "mouse jitter: no shake");
        // a gyro pad: at rest 1 g (no shake), a 3 g jolt (a shake)
        pad.connected = true, pad.hasAccel = true;
        pad.accel[0] = 0, pad.accel[1] = 9.81f, pad.accel[2] = 0;
        ShakeInput g;
        g.SetSettings(s);
        g.Update(pad, 0, 0, false);
        check(g.Active() == Source::Gyro && std::fabs(g.Magnitude() - 0.2211f) < 1e-3f, "gyro rest");
        pad.accel[0] = 3 * 9.81f;
        g.Update(pad, 0, 0, false);
        check(g.Magnitude() > 0.5f, "gyro jolt");
        // Gyro only: the stick does nothing
        s.mode = "Gyro";
        g.SetSettings(s);
        pad.accel[0] = 0;
        pad.lx = 255;
        g.Update(pad, 0, 0, false);
        pad.lx = 0;
        g.Update(pad, 0, 0, false);
        check(g.Magnitude() < 0.5f, "gyro-only ignores the stick");
    }
    std::printf("tilt selftest: %s\n", g_fail ? "FAILED" : "ok");
    return g_fail ? 1 : 0;
}

} // namespace game::tilt
