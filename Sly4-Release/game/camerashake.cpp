// Camera shake: see camerashake.h.
#include "camerashake.h"

#include "name_hash.h"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace cane::sly4::camshake {
namespace {

constexpr float kPi = 3.14159265f;
constexpr size_t kMaxShakes = 0x10;   // FUN_002f2140's limit (the list's capacity, FUN_002ee304)
constexpr uint32_t kLinear = ape::HashName("linear");             // 0x85d98325
constexpr uint32_t kExponential = ape::HashName("exponential");   // 0x17197d25
constexpr uint32_t kSmooth = ape::HashName("smooth");             // 0x920469ae
constexpr uint32_t kFromStart = 0x9f9d6710u;                      // (name unknown: to StartMagnitude)

struct State {
    std::vector<Shake> shakes;
    float pending = 0;   // the previous frame's dt, not yet added
};
State& S() {
    static State s;
    return s;
}

// FUN_002ee488's per-shake strength
float strength(const Shake& s, const float* player) {
    float scale = 1;
    if (s.radius > 0 && player) {
        const float d[3]{player[0] - s.position[0], player[1] - s.position[1], player[2] - s.position[2]};
        const float d2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
        scale = 0;
        if (d2 <= s.radius * s.radius) {
            scale = 1;
            const float span = s.radius - s.falloffDistance, past = std::sqrt(d2) - s.falloffDistance;
            if (s.falloffDistance >= 0 && span > 0 && past > 0) scale = 1 - past / span;
        }
    }
    float v = s.magnitude * scale;
    if (s.falloffStart < s.elapsed) {
        const float phase = (s.elapsed - s.falloffStart) / (s.duration - s.falloffStart);
        float x = 0;
        if (s.falloff == kExponential) x = phase * phase;
        else if (s.falloff == kFromStart) v -= s.startMagnitude, x = 1 - phase;
        else if (s.falloff == kSmooth) x = std::sin(phase * kPi);
        else if (s.falloff == kLinear) x = phase;
        if (1 - x < 0) x = 1;   // (fsel: the two clamps as the original orders them)
        if (x < 0) x = 0;
        v *= 1 - x;
        if (s.falloff == kFromStart) v += s.startMagnitude;
    }
    return v;
}

// FUN_0056a490: the rotation about a unit axis (here x, y or z) with its parabola sine / cosine, as a column-vector
// matrix (the original's row-vector matrix transposed)
world::Mat4 axisRotation(int axis, float angle) {
    const auto parabola = [](float x) {
        const float y = x * 1.2732395f - x * 0.4052847f * std::fabs(x);
        return (y * std::fabs(y) - y) * 0.225f + y;
    };
    const float sign = angle < 0 ? -kPi : kPi;
    const float shifted = sign + angle;
    const float wrapped = shifted - std::trunc(shifted / (2 * kPi)) * (2 * kPi) - sign;
    float cosArg = wrapped + kPi / 2;
    if (cosArg > kPi) cosArg -= 2 * kPi;
    const float s = parabola(wrapped), c = parabola(cosArg);
    world::Mat4 r;
    const int u = (axis + 1) % 3, v = (axis + 2) % 3;
    r.at(u, u) = r.at(v, v) = c;
    r.at(v, u) = s;
    r.at(u, v) = -s;
    return r;
}

} // namespace

Shake Parse(const ape::XmbNode& a) {
    Shake s;
    a.GetFloat(ape::HashName("Duration"), &s.duration, s.duration);
    a.GetFloat(ape::HashName("Magnitude"), &s.magnitude, s.magnitude);
    a.GetFloat(ape::HashName("StartMagnitude"), &s.startMagnitude, s.startMagnitude);
    s.falloff = kLinear;
    if (const char* m = a.GetString("FalloffMode"); m && *m) s.falloff = ape::HashName(m);
    a.GetFloat(ape::HashName("FalloffStartTime"), &s.falloffStart, s.falloffStart);
    a.GetFloat(ape::HashName("Pitch"), &s.axes[0], s.axes[0]);
    a.GetFloat(ape::HashName("Yaw"), &s.axes[1], s.axes[1]);
    a.GetFloat(ape::HashName("Roll"), &s.axes[2], s.axes[2]);
    a.GetFloat(ape::HashName("PitchFrequency"), &s.frequency[0], s.frequency[0]);
    a.GetFloat(ape::HashName("YawFrequency"), &s.frequency[1], s.frequency[1]);
    a.GetFloat(ape::HashName("RollFrequency"), &s.frequency[2], s.frequency[2]);
    a.GetFloat(ape::HashName("radius"), &s.radius, s.radius);
    // (FUN_0006f094 leaves it at -1; the anim event's schema reads it: RCameraShake h_9b9106c3="20")
    a.GetFloat(ape::HashName("FalloffStartDistance"), &s.falloffDistance, s.falloffDistance);
    return s;
}

void Add(const Shake& shake) {
    State& st = S();
    if (st.shakes.size() >= kMaxShakes) return;   // ("Too many active camera shakes")
    st.shakes.push_back(shake);
}

void Clear() {
    S().shakes.clear();
    S().pending = 0;
}

bool Active() { return !S().shakes.empty(); }

void Frame(float dt) {
    State& st = S();
    const float step = std::exchange(st.pending, dt);
    // (FUN_002ee7d0's loop: time += dt; t >= duration -> the last one moved into its place)
    for (size_t i = 0; i < st.shakes.size();) {
        Shake& s = st.shakes[i];
        s.elapsed += step;
        if (s.duration <= s.elapsed) {
            s = st.shakes.back();
            st.shakes.pop_back();
        } else {
            ++i;
        }
    }
}

void Apply(world::Mat4& cameraWorld, const float* player) {
    const State& st = S();
    if (st.shakes.empty()) return;
    size_t best = 0;
    float strongest = 0;
    for (size_t i = 0; i < st.shakes.size(); ++i) {
        const float v = strength(st.shakes[i], player);
        if (strongest < v) best = i, strongest = v;
    }
    const Shake& s = st.shakes[best];
    float angle[3];
    for (int k = 0; k < 3; ++k)
        angle[k] = s.axes[k] * 0.017453292f * std::sin(s.frequency[k] * s.elapsed * 6.2831855f) * strongest;
    // view' = Rr Ry Rp view (column vectors) -> world' = world Rp^-1 Ry^-1 Rr^-1
    const world::Mat4 r = axisRotation(2, angle[2]) * axisRotation(1, angle[1]) * axisRotation(0, angle[0]);
    cameraWorld = cameraWorld * r.inverseAffine();
}

} // namespace cane::sly4::camshake
