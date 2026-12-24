// Agl: the level's own motion (RENDER.md "UV animation", "Particles"): the materials' UV animations (MTLC, ported
// from the original's AglMaterialAnim: 0x3e6dd8 / 0x3d5ae8 set up, 0x3cb8e8 step, 0x3d5d90 + 0x3d626c the UV
// transform) and the emitters' particle simulation (EMPC; the original runs it in SPU jobs, see RENDER.md).
#include "agl_internal.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace agl {

namespace {
constexpr float kPi = 3.14159265358979f;

// agl's own generator (the emitters; the materials' delays unless the engine hands over the game's)
uint32_t g_fxState = 0x2545f491u;
float ownUnit() {
    g_fxState ^= g_fxState << 13, g_fxState ^= g_fxState >> 17, g_fxState ^= g_fxState << 5;
    return float(g_fxState & 0xffffff) / float(0xffffff);
}
float (*g_materialRandom)() = ownUnit;

// the original's sine (0x3cb8e8 / 0x434758: a parabola fit, (x |x| - x) 0.225 + x on 4/pi x - 4/pi^2 x |x|)
float fastSin(float a) {
    const float pi = kPi, twoPi = 2 * kPi;
    float off = a < 0 ? -pi : pi;
    float x = off + a;
    x = -(float(int64_t(x / twoPi)) * twoPi - x) - off;
    float y = x * 1.2732395f + x * -0.4052847f * std::fabs(x);
    return (y * std::fabs(y) - y) * 0.225f + y;
}
float quantise(float v, float steps) { return steps == 0 ? v : float(int64_t(v * steps)) / steps; }

// 0x3cb7d8: 0 = wait (a random delay), 1 = play (playTime), 2 = stop
void enter(UvAnimChannel& c, int state) {
    if (state == 0) {
        const float u = g_materialRandom();
        c.state = 0;
        c.timer = (c.delayMax - c.delayMin) * u + c.delayMin;
    } else if (state == 1) {
        c.timer = c.playTime;
        c.state = 1;
    } else
        c.state = 2;
    c.phase = 0;
}

// 0x3cb8e8: one channel, dt seconds
void step(UvAnimChannel& c, float dt) {
    if (c.mode == 3) return;
    if (c.state == 0) {
        c.timer -= dt;
        if (c.timer <= 0) enter(c, 1);
        return;
    }
    if (c.state != 1) return;
    if (c.playTime > 0) {
        c.timer -= dt;
        if (c.timer <= 0) {
            dt += c.timer;
            enter(c, 0);
        }
    }
    if (c.mode == 0) {
        c.value += c.speed * dt;
        if (c.value < 0) c.value += c.limit;
        if (c.value >= c.limit) c.value -= c.limit;
    } else if (c.mode == 1) {
        if (!c.sine) {
            c.value += c.speed * dt;
            if (c.value < 0) c.speed = -c.speed, c.value = 0;
            if (c.value >= c.limit) c.speed = -c.speed, c.value = c.limit - 1e-5f;
        } else {
            const float period = c.limit / c.speed;
            c.phase += dt;
            if (period < c.phase) c.phase -= period;
            c.value = c.limit * fastSin(c.phase / period * 2 * kPi);
        }
    }
}

}  // namespace

float FxRandom() { return ownUnit(); }
bool ProceduralMotion(const Level& L, int instance, Mat4& local) {
    if (instance < 0 || size_t(instance) >= L.instances.size()) return false;
    const int a = L.instances[size_t(instance)].procAnim;
    if (a < 0) return false;
    local = L.procAnims[size_t(a)].local;
    return true;
}

bool AdoptProceduralMotion(Level& L, int instance, Mat4& local) {
    if (instance < 0 || size_t(instance) >= L.instances.size()) return false;
    const int index = L.instances[size_t(instance)].procAnim;
    if (index < 0) return false;
    ProcAnim& anim = L.procAnims[size_t(index)];
    if (anim.sourcePose) return local = anim.local, true;
    // FUN_0009075c clones the evaluated source instance, then registers its TAG2 channels again.
    anim.advance(0);
    anim.sourcePose = anim.local;
    for (ProcChannel& axis : anim.pos) axis.restart();
    for (ProcChannel& axis : anim.rot) axis.restart();
    anim.advance(0);
    local = anim.local;
    const Mat4 world = anim.base * local;
    L.instances[size_t(instance)].world = world;
    for (const auto& [follower, relative] : anim.followers) L.instances[size_t(follower)].world = world * relative;
    return true;
}

void SetMaterialRandom(float (*unit)()) { g_materialRandom = unit ? unit : ownUnit; }

// 0x3e6dd8 + 0x3d5ae8: the channel each MTLC record names, then the 2D flipbook check
void InitMaterialAnim(MaterialState& m) {
    if (!m.src || m.src->anims.empty()) return;
    MaterialAnim& a = m.anim;
    a.present = true;
    for (const hp::Record& r : m.src->anims) {
        const uint32_t ch = r.u("channel");
        if (ch > 2) continue;
        UvAnimChannel& c = a.ch[ch];
        const float speed = r.f("speed");
        if (speed == 0) {
            c.mode = 3;
        } else {
            c.speed = speed, c.steps = r.f("steps"), c.limit = r.f("limit"), c.delayMin = r.f("delayMin"), c.delayMax = r.f("delayMax");
            c.playTime = r.f("playTime");
            c.pivot[0] = ch == 2 ? r.f("uOffset") : 0, c.pivot[1] = ch == 2 ? r.f("vOffset") : 0;
            c.mode = uint8_t(r.u("mode"));
            c.sine = c.mode == 1 && c.steps == 0;
        }
        if (a.ch[0].mode != 3 && a.ch[1].mode != 3 && a.ch[0].steps > 0 && a.ch[1].steps > 0 && a.ch[1].speed < a.ch[0].speed)
            a.grid = true, a.ch[0].mode = 3;
    }
}

bool SetMaterialUv(Level& L, int instance, int channel, float value) {
    if (instance < 0 || size_t(instance) >= L.instances.size() || channel < 0 || channel > 2) return false;
    const InstanceState& in = L.instances[size_t(instance)];
    if (in.model < 0) return false;
    for (int pi : L.models[size_t(in.model)].prims) {
        const int mi = L.prims[size_t(pi)].material;
        if (mi < 0) continue;
        MaterialAnim& a = L.materials[size_t(mi)].anim;
        a.present = true;
        a.ch[channel].speed = 0;
        a.ch[channel].value = value;
    }
    return true;
}

bool MaterialUvForm(const MaterialState& m, float c4[4], float c5[4]) {
    const MaterialAnim& a = m.anim;
    if (!a.present) return false;
    float u = quantise(a.ch[0].value, a.ch[0].steps), v = quantise(a.ch[1].value, a.ch[1].steps);
    if (a.grid) {
        const float x = a.ch[1].value * a.ch[1].steps;
        u = quantise(x - float(int64_t(x)), a.ch[0].steps);
    }
    const float turn = quantise(a.ch[2].value, a.ch[2].steps);
    // the families' scale of the transform (vf08 -> 0x3d753c): SlyCaustics x its first two parameters, else 1
    float su = 1, sv = 1;
    if (m.family == Family::SlyCaustics) su = m.params[0], sv = m.params[1];
    if (turn == 0) {
        c4[0] = su, c4[1] = 0, c4[2] = u, c4[3] = v;
        c5[0] = 0, c5[1] = sv, c5[2] = 0, c5[3] = 0;
        return true;
    }
    // the rotation about z by turn x 2 pi, about the pivot (row vectors: T(-pivot) R T(pivot)); the offsets drop out
    const float ang = turn * 2 * kPi, s = fastSin(ang), c = fastSin(ang + kPi / 2);
    const float pu = a.ch[2].pivot[0], pv = a.ch[2].pivot[1];
    // [u v 1] x | c  s 0 | rows; translation row = p - p R
    //           |-s  c 0 |
    const float tu = pu - (pu * c - pv * s), tv = pv - (pu * s + pv * c);
    c4[0] = c * su, c4[1] = s * su, c4[2] = tu, c4[3] = tv;
    c5[0] = -s * sv, c5[1] = c * sv, c5[2] = 0, c5[3] = 0;
    return true;
}

// ---------------------------------------------------------------- procedural motion
// The original evaluates ApeProceduralMatrixAnimMgr's records in the instance-update SPU job (spu_b2f480: 0x1608 the
// rotation, 0x1bf0 the position; HACKPACK_SPU.md). Per axis, a period of 0 is off. Each cycle is the delay, then the
// period; the time advances first (continuous: wraps over period + delay; ping-pong: runs to period + delay and back),
// then t = max(time - delay, 0) gives continuous = offset + amplitude x t / period and ping-pong = offset + amplitude x
// cos(2 pi t / period) (the loader halves a ping-pong's amplitude). Rotations are degrees: a half angle per axis, its
// quaternion from the game's parabola sine / cosine, x * y * z, then the matrix; positions use a minimax cosine.
namespace {
float fastCos(float a) {   // the same parabola, a quarter turn on (0x1974: wrap to [-pi, pi), + pi/2, wrap once)
    const float pi = kPi, twoPi = 2 * kPi;
    const float off = a < 0 ? -pi : pi;
    float x = off + a;
    x = -(float(int64_t(x / twoPi)) * twoPi - x) - off;
    x += 1.5707964f;
    if (x > pi) x -= twoPi;
    const float y = x * 1.2732395f + x * -0.4052847f * std::fabs(x);
    return (y * std::fabs(y) - y) * 0.225f + y;
}
float bitsF(uint32_t u) {
    float f;
    std::memcpy(&f, &u, 4);
    return f;
}
float minimaxCos(float a) {   // spu_b2f480 0x2130: quadrant reduction (pi/2 in two parts), sin / cos polynomials
    const float q = a * bitsF(0x3f22f983u);
    const int n = int(q + std::copysign(0.5f, q));
    const float x = (a - float(n) * bitsF(0x3fc90fd9u)) - float(n) * bitsF(0x33a22168u), x2 = x * x;
    const float c = ((x2 * bitsF(0xbab24992u) + bitsF(0x3d2aa035u)) * x2 + bitsF(0xbeffffdfu)) * x2 + 1.0f;
    const float s = ((x2 * bitsF(0xb94c8c6du) + bitsF(0x3c088342u)) * x2 + bitsF(0xbe2aaaa1u)) * (x2 * x) + x;
    const int r = (n & 3) + 1;
    const float v = (r & 1) ? c : s;
    return (r & 2) ? -v : v;
}
}  // namespace

void ProcChannel::restart() {
    time = randomStart ? FxRandom() * (delay + period) : startTime;
    reverse = false;
}

void ProcChannel::advance(float dt) {
    if (!active || period == 0) return;
    const float total = period + delay;
    if (!pingPong) {
        time += dt;
        while (time > total) time -= total;
    } else if (!reverse) {
        time += dt;
        if (time > total) {
            while (time > total) time -= total;
            time = total - time;
            reverse = true;
        }
    } else {
        time -= dt;
        if (time < 0) time = -time, reverse = false;
    }
}

float ProcChannel::value(bool rotation) const {
    if (!active) return 0;
    if (!(period > 0)) return offset;
    const float t = std::max(time - delay, 0.0f);
    if (!pingPong) return offset + amplitude * (t / period);
    const float a = 2 * kPi * t / period;
    return offset + amplitude * (rotation ? fastCos(a) : minimaxCos(a));
}

namespace {
// x * y * z of the axes' quaternions (half angles, the parabola sine / cosine), as the job's 0x9c0 / 0x870
Mat4 procRotation(const ProcChannel rot[3]) {
    float q[4] = {0, 0, 0, 1};   // x y z w
    for (int k = 0; k < 3; ++k) {
        const float h = rot[k].value(true) * (kPi / 180) * 0.5f, s = fastSin(h), c = fastCos(h);
        const float b[4] = {k == 0 ? s : 0, k == 1 ? s : 0, k == 2 ? s : 0, c};
        const float r[4] = {q[3] * b[0] + q[0] * b[3] + q[1] * b[2] - q[2] * b[1], q[3] * b[1] - q[0] * b[2] + q[1] * b[3] + q[2] * b[0],
                            q[3] * b[2] + q[0] * b[1] - q[1] * b[0] + q[2] * b[3], q[3] * b[3] - q[0] * b[0] - q[1] * b[1] - q[2] * b[2]};
        std::memcpy(q, r, sizeof q);
    }
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    Mat4 m;
    m.at(0, 0) = 1 - 2 * (y * y + z * z), m.at(0, 1) = 2 * (x * y - z * w), m.at(0, 2) = 2 * (x * z + y * w);
    m.at(1, 0) = 2 * (x * y + z * w), m.at(1, 1) = 1 - 2 * (z * z + x * x), m.at(1, 2) = 2 * (y * z - x * w);
    m.at(2, 0) = 2 * (x * z - y * w), m.at(2, 1) = 2 * (y * z + x * w), m.at(2, 2) = 1 - 2 * (x * x + y * y);
    return m;
}
}  // namespace

// FUN_00444bc0 advances the loop in game seconds, with the closest placed parameter as its phase offset.
std::array<float, 3> ProcSpline::advance(float dt) {
    if (delayLeft > 0) {
        delayLeft -= dt;
    } else {
        phase = std::fma(dt, cyclesPerSecond, phase);
        if (phase > 1) delayLeft = delay;
        phase -= std::trunc(phase);
    }
    const float parameter = phase + initialParameter;
    const auto point = curve.Sample(parameter - std::trunc(parameter));
    return {point[0] - origin[0], point[1] - origin[1], point[2] - origin[2]};
}

void ProcAnim::advance(float dt) {
    bool anyRot = false;
    for (int k = 0; k < 3; ++k) {
        pos[k].advance(dt);
        rot[k].advance(dt);
        anyRot = anyRot || rot[k].active;
    }
    local = anyRot ? procRotation(rot) : Mat4{};
    std::array<float, 3> offset{pos[0].value(false), pos[1].value(false), pos[2].value(false)};
    if (path) {
        // FUN_00446890 adds the position channels to the world-space spline sample.
        const auto displacement = path->advance(dt);
        for (int k = 0; k < 3; ++k) offset[k] += displacement[k];
        offset = path->inversePlacement.dir(offset);
    }
    for (int k = 0; k < 3; ++k) local.at(k, 3) = offset[k];
    if (sourcePose) local = *sourcePose * local;
}

namespace {
void advanceProcAnims(Level& L, float dt) {
    for (ProcAnim& a : L.procAnims) {
        if (L.eyeKnown && !a.templ && !a.updateOffScreen) {
            const float dx = a.base.at(0, 3) - L.lastEye[0], dy = a.base.at(1, 3) - L.lastEye[1], dz = a.base.at(2, 3) - L.lastEye[2];
            if (dx * dx + dy * dy + dz * dz > a.cullDist * a.cullDist) continue;
        }
        a.advance(dt);
        if (a.templ) continue;   // (an entity's part: the engine applies a.local to its copies, ProceduralMotion)
        const Mat4 w = a.base * a.local;
        L.instances[size_t(a.instance)].world = w;
        for (const auto& [i, rel] : a.followers) L.instances[size_t(i)].world = w * rel;
    }
}
}  // namespace

// ---------------------------------------------------------------- particles
// The original's particles, as its PPU emitter code and the particles SPU job run them (HACKPACK_SPU.md section 5):
// - the emitter step (C8e43e0::vf08 0x3d0700 + C8e4380::vf08 0x3cacd0): its clock, the bursts, the spawn count, the
//   ring's retirement and the spawns (0x5981b8 with the EPIB generators 0x599c10 / 0x59a100 / 0x59a6c0 / 0x59acc8);
// - the EPCP planes (0x3d0250, PPU, before the job);
// - per drawn particle the job (spu_b5c080 0x1258): life, position, colour, scale, frame, spin; then the quads / meshes.
namespace {
// the particle generator (state 0xf95690, value 0xf95688): a function's draws are the stored value, then step A from
// the state, then step B from the last; the last step becomes the stored value and (turned by 16) the state
struct PtlRng {
    uint32_t s = 0x2545f491u;
    uint16_t v = 0x1234;
};
PtlRng g_ptl;
uint32_t rngA(uint32_t x) { return ((((x & 0xfffffffu) << 4) | (x >> 28)) + (((x & 0xffffu) << 16) | (x >> 16))) ^ 0x87654321u; }
uint32_t rngB(uint32_t y) { return ((((y & 0xfffu) << 20) | (y >> 12)) + y) ^ 0x87654321u; }
struct Draws {
    uint32_t y = 0;
    int n = 0;
    float u() {   // [0, 1]: x 1.5259022e-05
        uint16_t r;
        if (n == 0) r = g_ptl.v;
        else y = n == 1 ? rngA(g_ptl.s) : rngB(y), r = uint16_t(y);
        ++n;
        return float(r) * 1.5259022e-05f;
    }
    ~Draws() {
        y = n <= 1 ? rngA(g_ptl.s) : rngB(y);
        g_ptl.v = uint16_t(y), g_ptl.s = (y << 16) | (y >> 16);
    }
};
// the parabola sine / cosine (the generators' spread turns, the job's spin matrices)
float pSin(float a) { return fastSin(a); }
float pCos(float a) { return fastCos(a); }
std::array<float, 3> norm3(std::array<float, 3> v) {
    const float l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (l > 1e-12f) v[0] /= l, v[1] /= l, v[2] /= l;
    return v;
}
// EPCT keys as the job interpolates them (0x1500): t x (n - 1) x 256 in 8.8 fixed point, k0 + ((k1 - k0) x frac >> 8)
std::array<uint8_t, 4> colourAt(const std::vector<std::array<uint8_t, 4>>& k, float t) {
    if (k.empty()) return {255, 255, 255, 255};
    const uint32_t pos = uint32_t(std::max(0.0f, std::clamp(t, 0.0f, 1.0f) * float((k.size() - 1) * 256)));
    const size_t i = std::min<size_t>(pos >> 8, k.size() - 1), j = std::min(i + 1, k.size() - 1);
    const int f = int(pos & 255);
    std::array<uint8_t, 4> out{};
    for (int c = 0; c < 4; ++c) {
        const int a = k[i][size_t(c)], b = k[j][size_t(c)];
        out[size_t(c)] = uint8_t(a + (((b - a) * f) >> 8));
    }
    return out;
}
// a float table at s x (n - 1): truncated index, linear fraction (the job's EPTS 0x1aa4 / EPTR 0x1bd0)
float tableAt(const std::vector<float>& k, float s) {
    if (k.empty()) return 0;
    if (k.size() == 1) return k[0];
    const float x = s * float(k.size() - 1);
    const size_t i = std::min(size_t(std::max(0, int(x))), k.size() - 2);
    return k[i] + (x - float(i)) * (k[i + 1] - k[i]);
}

// the EPIB generator: a start position and velocity in the emitter's space
void generate(const EmitterDef& d, std::array<float, 3>& pos, std::array<float, 3>& vel) {
    pos = {}, vel = {};
    if (!d.hasEpib) return;
    {
        Draws r;
        std::array<float, 3> dir{};
        if (d.volume != 3) {
            for (auto& c : dir) c = r.u() * 2 - 1;
            const float l = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
            const float inv = l > 0 ? 1 / l : 0;
            for (auto& c : dir) c *= inv;
        }
        if (d.volume == 0) {   // inside the sphere: radius x u along the direction (0x59a100)
            const float rad = d.radius * r.u();
            for (int k = 0; k < 3; ++k) pos[size_t(k)] = dir[size_t(k)] * rad;
        } else if (d.volume == 1) {   // on the sphere, moving out (0x599c10)
            for (int k = 0; k < 3; ++k) pos[size_t(k)] = dir[size_t(k)] * d.radius;
        } else if (d.volume == 2) {   // on the box: the largest component reaches its half extent (0x59a6c0)
            const float ax = std::fabs(dir[0]), ay = std::fabs(dir[1]), az = std::fabs(dir[2]);
            const int k = (ax < ay || ax < az) ? ((ay < ax || ay < az) ? 2 : 1) : 0;
            const float f = std::fabs(dir[size_t(k)]) > 0 ? d.half[size_t(k)] / std::fabs(dir[size_t(k)]) : 0;
            for (int c = 0; c < 3; ++c) pos[size_t(c)] = dir[size_t(c)] * f;
        } else {   // inside the box (0x59acc8)
            for (int c = 0; c < 3; ++c) pos[size_t(c)] = (r.u() * 2 - 1) * d.half[size_t(c)];
        }
        const float speed = d.speed - d.speedVar * r.u();
        if (d.volume == 1) vel = {dir[0] * speed, dir[1] * speed, dir[2] * speed};
        else vel = {0, speed, 0};
    }
    if (!d.hasSpread) return;
    Draws r;
    if (const float a = d.spreadX * r.u() + d.angleX0; a != 0) {   // about x
        const float c = pCos(a), s = pSin(a), y = vel[1], z = vel[2];
        vel[1] = c * y - s * z, vel[2] = s * y + c * z;
    }
    if (const float a = d.spreadZ * r.u() + d.angleZ0; a != 0) {   // then about z
        const float c = pCos(a), s = pSin(a), x = vel[0], y = vel[1];
        vel[0] = c * x - s * y, vel[1] = s * x + c * y;
    }
}

// 0x5981b8: a particle into the ring (none when it is full), `offset` seconds into the step
void spawn(const EmitterDef& d, EmitterState& e, float offset) {
    if (int(e.particles.size()) >= d.ring) return;
    {
        Particle p;
        generate(d, p.p0, p.v0);
        if (d.worldSpace) {   // through the emitter's matrix, moved back along its motion by the offset
            const auto lp = p.p0, lv = p.v0;
            p.p0 = e.world.point(lp);
            for (int k = 0; k < 3; ++k) {
                p.p0[size_t(k)] -= e.velocity[size_t(k)] * offset;
                p.v0[size_t(k)] = e.world.at(k, 0) * lv[0] + e.world.at(k, 1) * lv[1] + e.world.at(k, 2) * lv[2] + e.velocity[size_t(k)] * d.inherit;
            }
        }
        p.birth = e.time;
        Draws r;
        p.lifeByte = uint8_t(int(1.0f / (1 - d.ttlVar * r.u()) * 127));
        p.scaleByte = d.hasScale ? uint8_t(int((1 - d.scaleVar * r.u()) * 255)) : 255;
        if (d.hasSpin) {
            float f = 1 - d.spinVar * r.u();
            if (d.spinRandomDir && r.u() * 65535 - 32768 >= 0) f = -f;
            p.spinByte = int8_t(int(f * 127));
            p.angleByte = int8_t(int(r.u() * d.angleRange * 127));
        }
        e.particles.push_back(p);
    }
    e.particles.back().rnd = g_ptl.s;   // +0x20: the generator's state once the draws are stored
}

// the particle's position at `age` (emitter or world space): p0 + v tau + 1/2 f tau^2, tau = max(age - noForceTime, 0)
std::array<float, 3> positionAt(const EmitterDef& d, const Particle& p, float age) {
    const float tau = std::max(age - d.noForceTime, 0.0f), h = tau * tau * 0.5f;
    return {p.p0[0] + p.v0[0] * tau + d.force[0] * h, p.p0[1] + p.v0[1] * tau + d.force[1] * h, p.p0[2] + p.v0[2] * tau + d.force[2] * h};
}

// C8e4380::vf08: the clock, the bursts and the spawn count; the emitter's velocity (world-space emitters)
void stepEmitter(const EmitterDef& d, EmitterState& e, float dt) {
    e.first = false;
    e.time += dt;
    float add = 0;
    auto rate = [&](float t) {
        Draws r;
        return t * e.rate * (1 - d.rateVar * r.u());
    };
    if (e.burst == 1) {   // emitting for the duration
        const float left = e.burstTimer - dt;
        if (left <= 0) {
            const float before = e.burstTimer;
            e.burst = 2;
            {
                Draws r;
                e.burstTimer = d.burstDelay * (1 - d.burstDelayVar * r.u());
            }
            if (e.burstEntered) add = rate(before);
            e.burstEntered = false;
        } else {
            e.burstTimer = left, e.burstEntered = false;
            add = rate(dt);
        }
    } else if (e.burst == 2) {   // waiting
        e.burstTimer -= dt;
        if (e.burstTimer <= 0) {
            e.burst = 1, e.burstEntered = true;
            Draws r;
            e.burstTimer = d.burstDuration * (1 - d.burstDurationVar * r.u());
        }
    } else
        add = rate(dt);
    e.acc += add;
    if (d.worldSpace) {
        const std::array<float, 3> now{e.world.at(0, 3), e.world.at(1, 3), e.world.at(2, 3)};
        for (int k = 0; k < 3; ++k) e.velocity[size_t(k)] = e.started && dt > 0 ? (now[size_t(k)] - e.lastPos[size_t(k)]) / dt : 0;
        e.lastPos = now;
    }
    e.started = true;
}

// 0x3d0250: the particles that crossed an EPCP plane bounce (at the current age; nudged a 60th of a second out)
void collide(const EmitterDef& d, EmitterState& e) {
    for (Particle& p : e.particles) {
        const float age = e.time - p.birth;
        for (const auto& pl : d.planes) {
            const auto pos = positionAt(d, p, age);
            if (pl[0] * pos[0] + pl[1] * pos[1] + pl[2] * pos[2] + pl[3] >= 0) continue;
            std::array<float, 3> v{};
            for (int k = 0; k < 3; ++k) v[size_t(k)] = age * d.force[size_t(k)] + p.v0[size_t(k)];
            const float dn = (pl[0] * v[0] + pl[1] * v[1] + pl[2] * v[2]) * -2;
            for (int k = 0; k < 3; ++k) {
                const float nv = d.bounce * (pl[size_t(k)] * dn + v[size_t(k)]);
                p.v0[size_t(k)] = nv - age * d.force[size_t(k)];
                p.p0[size_t(k)] = nv * 0.016666668f + (pos[size_t(k)] - (age * p.v0[size_t(k)] + age * age * 0.5f * d.force[size_t(k)]));
            }
        }
    }
}

// ---------------------------------------------------------------- light flicker
// The lights' intensity animation (TAG2 type 0x83a25112): 0x45bfd0 / 0x46cac0 make a 0x50-byte record per light
// (0x45bdc0 / 0x45b9b0 fill it), 0x4616c0 steps and evaluates every record once per frame (from 0x462e44, after the
// procedural-motion job is queued, before the emitters) and sets the light's intensity (+0x178) to the square root of
// the value. Random draws: the game's generator (the particles' copy here: the flicker is never script-visible).
// One draw (the stored value, then step A), as the inlined sequences take it.
float flickerUnit() {
    Draws d;
    return d.u();
}
// the time (0x4616c0's first half; dt 0 at the record's creation)
void flickerStep(LightState::Flicker& f, float dt) {
    const float p = f.period;
    switch (f.mode) {
    case 3:   // once: up to the period, then hold
        f.time += dt;
        if (p > 0 && p < f.time) f.time = p;
        break;
    case 0:   // saw
        f.time += dt;
        if (p > 0)
            while (p < f.time) f.time -= p;
        break;
    case 1:   // ping-pong
        if (!(p > 0)) break;
        if (!f.reverse) {
            f.time += dt;
            if (p < f.time) {
                while (p < f.time) f.time -= p;
                f.reverse = true, f.time = p - f.time;
            }
        } else {
            f.time -= dt;
            if (f.time < 0) f.reverse = false, f.time = -f.time;
        }
        break;
    case 2:   // random steps: each period a new random level, lerped from the last
        f.time += dt;
        if (p > 0 && p < f.time) {
            f.u0 = f.u1, f.u1 = flickerUnit();
            do f.time -= p;
            while (p < f.time);
        }
        break;
    default: break;
    }
}
// the value (0x4616c0's second half): offset + amplitude x shape(t / period) + jitter x 2 (u^2 - 0.5), >= 0
float flickerValue(const LightState::Flicker& f) {
    const float u = flickerUnit();
    float noise = (u * u - 0.5f) * 2.0f * f.jitter;
    float v = f.offset;
    if (f.period > 0) {
        const float t = std::min(std::max(f.time, 0.0f), f.period);
        if (f.mode == 1) {
            v += f.amp * (fastCos(t * 6.2831855f / f.period) + 1.0f) * 0.5f;
        } else if (f.mode == 2) {
            noise = (t / f.period * f.u1 + (1.0f - t / f.period) * f.u0) * f.amp;   // (no jitter: the level replaces it)
        } else {
            v += f.amp * t / f.period;
        }
        v = std::max(v + noise, 0.0f);
    }
    return v;
}
// 0x4616c0's gate: a record steps only when its light is within range of the camera (squared distance <= range^2) and
// not wholly behind it (the camera plane + the light's reach); within the last 5 m of the range time slows to a stop
void advanceLightFlicker(Level& L, float dt) {
    for (LightState& l : L.lights) {
        LightState::Flicker& f = l.flicker;
        if (!f.on) continue;
        float step = dt;
        if (!f.always && L.eyeKnown) {
            const bool far = l.type < 2;
            const float px = far ? 0 : l.pos[0], py = far ? 0 : l.pos[1], pz = far ? 0 : l.pos[2];
            const float dx = px - L.lastEye[0], dy = py - L.lastEye[1], dz = pz - L.lastEye[2];
            const float d2 = dx * dx + dy * dy + dz * dz;
            const float reach = far ? 10000.0f : l.endAtten;
            if (!(d2 <= f.range2) || dx * L.lastFwd[0] + dy * L.lastFwd[1] + dz * L.lastFwd[2] + reach < 0) continue;
            if (f.inner2 < d2) step = dt * std::min((f.range - std::sqrt(d2)) / 5.0f, 1.0f);
        }
        flickerStep(f, step);
        l.intensity = std::sqrt(flickerValue(f));
    }
}
}  // namespace

void InitLightFlicker(LightState& l) {
    LightState::Flicker& f = l.flicker;
    if (!f.on) return;
    {   // 0x45bfd0: the stored value and step A's (two steps)
        Draws d;
        f.u0 = d.u(), f.u1 = d.u();
    }
    f.time = 0, f.reverse = false;
    if (f.randomStart) f.time = flickerUnit() * f.period;   // 0x45b9b0
    flickerStep(f, 0);
    l.intensity = std::sqrt(flickerValue(f));
}

// three FrontEnd lamp posts (STATICLIGHT_PARLampostA, mode 2) the arcade frame of the RSX capture (hp-render4's rf1)
// left unstepped (out of range / behind the camera): their records in the heap and the intensity their draws carry
int LightFlickerSelftest() {
    struct Case { float t, p, u0, u1, off, amp, intensity; };
    static const Case cases[] = {{0.14587320f, 0.15f, 0.18428321f, 0.48142213f, 0.1f, 2.9f, 1.2134f},
                                 {0.10872475f, 0.15f, 0.96472114f, 0.27534905f, 0.1f, 2.9f, 1.2036f},
                                 {0.08147613f, 0.15f, 0.80503547f, 0.64266425f, 0.1f, 2.9f, 1.4761f}};
    int fail = 0;
    for (const Case& c : cases) {
        LightState::Flicker f;
        f.on = true, f.mode = 2, f.time = c.t, f.period = c.p, f.u0 = c.u0, f.u1 = c.u1, f.offset = c.off, f.amp = c.amp, f.jitter = 0.15f;
        const float i = std::sqrt(flickerValue(f));
        if (std::fabs(i - c.intensity) > 1e-4f) std::fprintf(stderr, "light flicker: %.5f, the capture %.4f\n", i, c.intensity), ++fail;
    }
    // the modes' time: saw wraps, ping-pong turns, once holds, random steps draw a new level
    LightState::Flicker f;
    f.on = true, f.period = 1, f.amp = 1;
    f.mode = 0, f.time = 0.9f, flickerStep(f, 0.3f);
    if (std::fabs(f.time - 0.2f) > 1e-5f) ++fail, std::fprintf(stderr, "light flicker: saw\n");
    f.mode = 1, f.time = 0.9f, flickerStep(f, 0.3f);
    if (!f.reverse || std::fabs(f.time - 0.8f) > 1e-5f) ++fail, std::fprintf(stderr, "light flicker: ping-pong\n");
    f.mode = 3, f.time = 0.9f, flickerStep(f, 0.3f);
    if (f.time != 1.0f) ++fail, std::fprintf(stderr, "light flicker: once\n");
    f.mode = 2, f.time = 0.9f, f.u1 = 0.25f, flickerStep(f, 0.3f);
    if (f.u0 != 0.25f || std::fabs(f.time - 0.2f) > 1e-5f) ++fail, std::fprintf(stderr, "light flicker: random step\n");
    return fail;
}

void Advance(Level& L, float dt) {
    dt = std::clamp(dt, 0.0f, 0.25f);
    advanceProcAnims(L, dt);
    advanceLightFlicker(L, dt);
    // the materials drawn since the last step (0x597c3c steps a material's animation once per frame it draws)
    for (MaterialState& m : L.materials) {
        if (!m.anim.present || !m.anim.drawn) continue;
        m.anim.drawn = false;
        for (UvAnimChannel& c : m.anim.ch) step(c, dt);
    }
    const auto& eye = L.lastEye;
    for (EmitterState& e : L.emitters) {
        if (e.def < 0) continue;
        const EmitterDef& d = L.emitterDefs[size_t(e.def)];
        if (!e.visible) continue;   // (not in the scene: neither listed nor stepped)
        // listed for drawing last frame (C8e5870::vf14: within emitFarZCull of the camera); only listed emitters step
        // unless renderFlags 0x10 (0x3d0700)
        if (e.hud) e.listed = true;
        else if (L.eyeKnown) {
            const float dx = e.world.at(0, 3) - eye[0], dy = e.world.at(1, 3) - eye[1], dz = e.world.at(2, 3) - eye[2];
            e.listed = dx * dx + dy * dy + dz * dz < d.farCull * d.farCull;
        }
        if (!e.listed && !d.alwaysStep) continue;
        if (e.first) {
            // the state byte's start (0x3cab60): bursting emitters wait (timer 0) with one particle due
            if (d.burstDuration != 0 && d.burstDelay != 0) e.burst = 2, e.burstTimer = 0, e.acc = 1;
            if (d.prewarm) {   // fill the ring, a ttl / ring apart (the birth times run up to the clock)
                const float step = d.ttl / float(d.ring);
                e.time -= step;
                while (int(e.particles.size()) < d.ring) {
                    e.time += step;
                    spawn(d, e, 0);
                }
            }
        }
        stepEmitter(d, e, dt);
        // retire from the tail: (clock - birth) + 0.01 >= ttl
        while (!e.particles.empty() && (e.time - e.particles.front().birth) + 0.01f >= d.ttl) e.particles.pop_front();
        if (e.acc >= 1) {
            const float step = dt / e.acc;
            float off = 0;
            while (e.acc >= 1) {
                spawn(d, e, off);
                off += step, e.acc -= 1;
            }
        }
        if (!d.planes.empty() && e.listed) collide(d, e);
    }
}

namespace {
// An emitter's light (0x3cb108 over the light set FUN_0044c438 / 0x44c9a8 give its instance, the geometry's rules
// at a point): the first ambient light of the groups (colour x intensity), the strongest directional light (its
// colour: no N.L), up to three point lights in reach (the highest priority, then the nearest), each colour x
// max(intensity / (intensity / (end - start) x d + end), 0); the sum clamped to 0..1 per channel.
std::array<float, 3> emitterLight(const Level& L, uint32_t groups, const std::array<float, 3>& at) {
    std::array<float, 3> sum{0, 0, 0};
    const LightState* ambient = nullptr;
    const LightState* directional = nullptr;
    float dirKey = -1;
    struct Near { uint32_t key; float d; const LightState* l; };
    std::vector<Near> points;
    for (const LightState& l : L.lights) {
        if (!l.enabled || !(l.lightGroup & groups)) continue;
        if (l.type == 0) {
            if (!ambient) ambient = &l;
        } else if (l.type == 1) {
            const float i2 = l.intensity * l.intensity;
            const float k = i2 * i2 * std::sqrt(l.colour[0] * l.colour[0] + l.colour[1] * l.colour[1] + l.colour[2] * l.colour[2]);
            if (k > dirKey) dirKey = k, directional = &l;
        } else if (l.type == 2) {
            const float dx = l.pos[0] - at[0], dy = l.pos[1] - at[1], dz = l.pos[2] - at[2], d2 = dx * dx + dy * dy + dz * dz;
            if (d2 >= l.endAtten * l.endAtten) continue;
            points.push_back({(uint32_t(255 - l.priority) << 24) | (uint32_t(int64_t(d2)) & 0xffffffu), std::sqrt(d2), &l});
        }
    }
    if (ambient)
        for (int k = 0; k < 3; ++k) sum[size_t(k)] += ambient->colour[k] * ambient->intensity;
    if (directional)
        for (int k = 0; k < 3; ++k) sum[size_t(k)] += directional->colour[k];
    std::stable_sort(points.begin(), points.end(), [](const Near& a, const Near& b) { return a.key < b.key; });
    for (size_t i = 0; i < points.size() && i < 3; ++i) {
        const LightState& l = *points[i].l;
        const float range = std::max(l.endAtten - l.startAtten, 1e-3f);
        const float f = std::max(l.intensity / (l.intensity / range * points[i].d + l.endAtten), 0.0f);
        for (int k = 0; k < 3; ++k) sum[size_t(k)] += l.colour[k] * f;
    }
    for (float& v : sum) v = std::clamp(v, 0.0f, 1.0f);
    return sum;
}
}  // namespace

void BuildParticles(const Level& L, const Mat4& view, std::map<int, std::vector<ParticleVertex>>& out, std::set<int>* meshMaterials, bool hud) {
    const Mat4 camWorld = view.inverse();
    const std::array<float, 3> right{camWorld.at(0, 0), camWorld.at(1, 0), camWorld.at(2, 0)}, up{camWorld.at(0, 1), camWorld.at(1, 1), camWorld.at(2, 1)},
        back{camWorld.at(0, 2), camWorld.at(1, 2), camWorld.at(2, 2)}, eye{camWorld.at(0, 3), camWorld.at(1, 3), camWorld.at(2, 3)};
    if (!hud) {   // (the scene's camera: the emitters' distance culling; the HUD camera's space is another)
        L.lastEye = eye, L.eyeKnown = true;
        L.lastFwd = {-back[0], -back[1], -back[2]};
    }
    static const bool dbg = std::getenv("BENTLEY_AGL_EMITTERS") != nullptr;
    static int dbgFrames = 0;
    const bool print = dbg && (++dbgFrames % 120) == 1;
    for (const EmitterState& e : L.emitters) {
        if (e.def < 0 || e.particles.empty() || !e.visible || !e.listed || e.hud != hud) continue;
        const EmitterDef& d = L.emitterDefs[size_t(e.def)];
        if (print)
            std::fprintf(stderr, "emitter %-34s at (%.2f %.2f %.2f) +y (%.2f %.2f %.2f) %zu particles type %d align %d mat %d model %d\n", e.name.c_str(),
                         e.world.at(0, 3), e.world.at(1, 3), e.world.at(2, 3), e.world.at(0, 1), e.world.at(1, 1), e.world.at(2, 1), e.particles.size(),
                         d.objType, d.alignment, d.material, d.model);
        // the record's tint (0x3d0410): white, alpha = the far fade by the emitter's view depth (world-space emitters:
        // none); nothing is drawn at 0
        int tintA = 255;
        if (!d.worldSpace) {
            const float z = view.at(2, 0) * e.world.at(0, 3) + view.at(2, 1) * e.world.at(1, 3) + view.at(2, 2) * e.world.at(2, 3) + view.at(2, 3);
            float f = (z + d.farCull) / d.farFade;
            if (1 - f < 0) f = 1;
            if (f < 0) f = 0;
            tintA = int(f * 255);
        }
        if (!(tintA & 0xff)) continue;
        // a lit emitter (its instance has a light group: the draw list gives it a light set) is tinted by the light
        // at its position (0x3cb108): ambient + each light (points x their fall-off), clamped, x 255 into the bytes
        int tint[3]{255, 255, 255};
        if (!d.worldSpace && e.lightGroup) {
            const auto c = emitterLight(L, e.lightGroup, {e.world.at(0, 3), e.world.at(1, 3), e.world.at(2, 3)});
            for (int k = 0; k < 3; ++k) tint[k] = int(c[size_t(k)] * 255.0f) & 0xff;
            tintA = (tintA * 255) >> 8;
            if (print) std::fprintf(stderr, "emitter %s lit (group %08x): tint %d %d %d\n", e.name.c_str(), e.lightGroup, tint[0], tint[1], tint[2]);
        }
        // the frame of the particles: the emitter's matrix now (emitter space) or the world
        const Mat4 M = d.worldSpace ? Mat4{} : e.world;
        for (const Particle& p : e.particles) {
            const float age = e.time - p.birth, s = age / d.ttl;   // s: the life on the emitter's ttl (scale, spin, frames)
            const float t = s * float(p.lifeByte) * 0.007874016f;  // t: the particle's own life (death, colour)
            if (!(t < 1)) continue;
            const auto lp = positionAt(d, p, age);
            const auto pos = M.point(lp);
            const float vz = view.at(2, 0) * pos[0] + view.at(2, 1) * pos[1] + view.at(2, 2) * pos[2] + view.at(2, 3);
            if (vz > -d.ptlNearZCull || vz < -d.ptlFarZCull) continue;
            // colour: keys at t, the fades, the shade (by the random word's low byte), x the tint
            auto c = colourAt(d.colours, t);
            const int fade = int(std::min(t * d.fadeInK, 1.0f) * std::min((1 - t) * d.fadeOutK, 1.0f) * 256);
            c[3] = uint8_t((fade * c[3]) >> 8);
            if (d.shade256) {
                const int m = (d.shade256 * int(p.rnd & 0xff)) >> 8;
                for (int k = 0; k < 3; ++k) c[size_t(k)] = uint8_t(c[size_t(k)] - ((c[size_t(k)] * m) >> 8));
            }
            for (int k = 0; k < 3; ++k) c[size_t(k)] = uint8_t((c[size_t(k)] * tint[k]) >> 8);
            c[3] = uint8_t((c[3] * tintA) >> 8);
            if (!c[3]) continue;
            const float scale = d.hasScale && !d.scales.empty() ? tableAt(d.scales, s) * float(p.scaleByte) * 0.003921569f : 1.0f;
            // spin: the cumulative turn at s x the particle's factor, plus its start angle in [-range/2, range/2)
            float ang = 0;
            if (d.hasSpin)
                ang = float(p.spinByte) * 0.007874016f * tableAt(d.spinCum, s) + (float(p.angleByte) * 0.007874016f - d.angleRange * 0.5f) * 6.2831855f;
            // the spin matrix about the EPTR axis (0xb48 x, 0x1098 y, 0xef8 z, 0xce8 any; the parabola sine / cosine):
            // R columns, applied to the particle's local (x, y, z)
            const float ca = pCos(ang), sa = pSin(ang);
            std::array<float, 9> R{1, 0, 0, 0, 1, 0, 0, 0, 1};
            if (d.hasSpin) {
                const auto& a = d.spinAxis;
                const float x = a[0], y = a[1], z = a[2], k = 1 - ca;
                R = {ca + k * x * x, k * x * y + sa * z, k * x * z - sa * y, k * x * y - sa * z, ca + k * y * y, k * y * z + sa * x,
                     k * x * z + sa * y, k * y * z - sa * x, ca + k * z * z};
            }
            auto rot = [&](float x, float y, float z) -> std::array<float, 3> {
                return {R[0] * x + R[3] * y + R[6] * z, R[1] * x + R[4] * y + R[7] * z, R[2] * x + R[5] * y + R[8] * z};
            };
            const uint8_t r = c[0], g = c[1], bl = c[2], a = c[3];
            if (d.objType == 1) {
                // a mesh (GeoParticle: vertex colour x the particle colour) in the frame's axes, spun, scaled
                // the mesh: one of the emitter's list by the particle's state byte (+0x23) x the count >> 8 (0x1c0)
                const int nm = int(d.models.size());
                const int mi = nm > 1 ? d.models[size_t((int(p.rnd & 0xff) * nm) >> 8)] : d.model;
                if (mi < 0) continue;
                const Model& Mo = L.models[size_t(mi)];
                // alignment 5 (0x2fd0; the other alignments share 0x3630: the frame's axes): the mesh's y along the
                // particle's velocity v0 + force tau in the frame, z = normalize(y x X) (y x Y when |y.x| > 0.95),
                // x = z x y; applied before the spin and the scale (rows (x, y, z) x the spin-scale matrix)
                std::array<float, 9> B{1, 0, 0, 0, 1, 0, 0, 0, 1};   // rows
                if (d.alignment == 5) {
                    const float tau = std::max(age - d.noForceTime, 0.0f);
                    const std::array<float, 3> v{p.v0[0] + d.force[0] * tau, p.v0[1] + d.force[1] * tau, p.v0[2] + d.force[2] * tau};
                    const float l2 = v[0] * v[0] + v[1] * v[1] + v[2] * v[2];
                    if (l2 > 0) {
                        const float il = 1.0f / std::sqrt(l2);
                        const std::array<float, 3> y{v[0] * il, v[1] * il, v[2] * il};
                        const auto z = norm3(std::fabs(y[0]) > 0.95f ? std::array<float, 3>{-y[2], 0, y[0]}    // y x (0, 1, 0)
                                                                     : std::array<float, 3>{0, y[2], -y[1]});  // y x (1, 0, 0)
                        const std::array<float, 3> x{z[1] * y[2] - z[2] * y[1], z[2] * y[0] - z[0] * y[2], z[0] * y[1] - z[1] * y[0]};
                        B = {x[0], x[1], x[2], y[0], y[1], y[2], z[0], z[1], z[2]};
                    }
                }
                const auto it = L.draw.models.find(Mo.geomHash);
                if (it == L.draw.models.end()) continue;
                // frame (M) x spin (rot) x scale x alignment (B's rows), as one matrix
                float T[3][3];
                for (int axis = 0; axis < 3; ++axis) {
                    const auto rv = rot(B[size_t(axis * 3)] * scale, B[size_t(axis * 3 + 1)] * scale, B[size_t(axis * 3 + 2)] * scale);
                    for (int k = 0; k < 3; ++k) T[k][axis] = M.at(k, 0) * rv[0] + M.at(k, 1) * rv[1] + M.at(k, 2) * rv[2];
                }
                size_t pi = 0;
                for (const auto& dp : it->second.prims) {
                    if (pi >= Mo.prims.size()) break;
                    const Prim& P = L.prims[size_t(Mo.prims[pi++])];
                    if (dp.shadow || P.material < 0) continue;
                    if (meshMaterials) meshMaterials->insert(P.material);
                    auto& o = out[P.material];
                    const auto& geo = dp.geo;
                    // each vertex once, then the triangles copy them
                    static thread_local std::vector<ParticleVertex> made;
                    const size_t count = geo.pos.size(), colours = geo.col.size(), uvs = geo.uv[0].size();
                    made.resize(count);
                    ParticleVertex* const m = made.data();
                    const auto* const from = geo.pos.data();
                    for (size_t k = 0; k < count; ++k) {
                        const float x = from[k][0], y = from[k][1], z = from[k][2];
                        m[k].x = pos[0] + T[0][0] * x + T[0][1] * y + T[0][2] * z;
                        m[k].y = pos[1] + T[1][0] * x + T[1][1] * y + T[1][2] * z;
                        m[k].z = pos[2] + T[2][0] * x + T[2][1] * y + T[2][2] * z;
                    }
                    for (size_t k = 0; k < count; ++k) {
                        const auto uv = k < uvs ? geo.uv[0][k] : std::array<float, 2>{0, 0};
                        const auto vc = k < colours ? geo.col[k] : std::array<uint8_t, 4>{255, 255, 255, 255};
                        m[k].u = uv[0], m[k].v = uv[1];
                        m[k].r = uint8_t(vc[0] * r / 255), m[k].g = uint8_t(vc[1] * g / 255), m[k].b = uint8_t(vc[2] * bl / 255), m[k].a = uint8_t(vc[3] * a / 255);
                    }
                    const size_t first = o.size();
                    o.resize(first + geo.indices.size());
                    ParticleVertex* to = o.data() + first;
                    for (uint32_t idx : geo.indices)
                        if (idx < count) *to++ = m[idx];
                    o.resize(size_t(to - o.data()));
                }
                continue;
            }
            if (d.material < 0) continue;
            // a sprite: camera-facing, or flat in the frame's xz plane (alignment 2, 5: ripples, speaker rings); the
            // corners at centre +- (x +- y) x the half extents (scale x the texture / frame aspect), spun in its plane
            std::array<float, 3> ex = right, ey = up, ez = back;
            if (d.alignment == 2 || d.alignment == 5) {
                ex = norm3({M.at(0, 0), M.at(1, 0), M.at(2, 0)}), ey = norm3({M.at(0, 2), M.at(1, 2), M.at(2, 2)});
                ez = norm3({M.at(0, 1), M.at(1, 1), M.at(2, 1)});
            }
            const float hx = scale * d.aspect[0], hy = scale * d.aspect[1];
            const auto qx = rot(hx, 0, 0), qy = rot(0, hy, 0);
            std::array<float, 3> X{}, Y{};
            for (int k = 0; k < 3; ++k) {
                X[size_t(k)] = ex[size_t(k)] * qx[0] + ey[size_t(k)] * qx[1] + ez[size_t(k)] * qx[2];
                Y[size_t(k)] = ex[size_t(k)] * qy[0] + ey[size_t(k)] * qy[1] + ez[size_t(k)] * qy[2];
            }
            // the frame (u0, u1 - 1e-5 across, v 0..1)
            float u0 = 0, u1 = 1;
            if (d.uvMode) {
                float f = 0;
                if (d.uvMode == 1) f = float(int(s * d.frames));
                else if (d.uvMode == 2) {
                    const float x = age * d.frameRate;
                    f = float(int((x - float(int(x))) * d.frames));
                } else if (d.uvMode == 3) {
                    const float x = age * d.frameRate;
                    const float k = float(int((x - float(int(x))) * d.pingFrames));
                    f = k - std::max(2 * (k - d.frames + 1), 0.0f);
                } else
                    f = std::floor(float(p.rnd & 0xff) * 0.003921569f * d.frames);
                u0 = f * d.invFrames, u1 = u0 + d.invFrames - 1e-5f;
            }
            auto& o = out[d.material];
            auto corner = [&](float sx, float sy, float u, float v) {
                o.push_back({pos[0] + X[0] * sx + Y[0] * sy, pos[1] + X[1] * sx + Y[1] * sy, pos[2] + X[2] * sx + Y[2] * sy, u, v, r, g, bl, a});
            };
            corner(-1, -1, u0, 1), corner(1, -1, u1, 1), corner(1, 1, u1, 0);
            corner(-1, -1, u0, 1), corner(1, 1, u1, 0), corner(-1, 1, u0, 0);
        }
    }
}
}  // namespace agl
