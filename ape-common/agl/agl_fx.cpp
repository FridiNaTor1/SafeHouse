// Agl applies material UV animation, procedural motion, light flicker and particle simulation. See RENDER.md.
#include "agl_internal.h"
#include "agl_parallel.h"

#include "../fast_trig.h"
#include "../particle_random.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace agl {

namespace {
using ape::FastCos;
using ape::FastSin;

// agl's own generator (the emitters; the materials' delays unless the engine hands over the game's)
uint32_t g_fxState = 0x2545f491u;
float ownUnit() {
    g_fxState ^= g_fxState << 13, g_fxState ^= g_fxState >> 17, g_fxState ^= g_fxState << 5;
    return float(g_fxState & 0xffffff) / float(0xffffff);
}
float (*g_materialRandom)() = ownUnit;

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
    for (auto& axis : anim.pos) axis.Restart(FxRandom);
    for (auto& axis : anim.rot) axis.Restart(FxRandom);
    anim.advance(0);
    local = anim.local;
    const Mat4 world = anim.base * local;
    L.instances[size_t(instance)].world = world;
    for (const auto& [follower, relative] : anim.followers) L.instances[size_t(follower)].world = world * relative;
    return true;
}

void SetMaterialRandom(float (*unit)()) { g_materialRandom = unit ? unit : ownUnit; }

void InitMaterialAnim(MaterialState& m) {
    if (!m.src) return;
    for (const hp::Record& r : m.src->anims) {
        m.anim.AddChannel({.speed = r.f("speed"), .steps = r.f("steps"), .limit = r.f("limit"),
                           .delayMin = r.f("delayMin"), .delayMax = r.f("delayMax"), .playTime = r.f("playTime"),
                           .uOffset = r.f("uOffset"), .vOffset = r.f("vOffset"),
                           .mode = uint8_t(r.u("mode")), .channel = uint8_t(r.u("channel"))});
    }
}

bool SetMaterialUv(Level& L, int instance, int channel, float value) {
    if (instance < 0 || size_t(instance) >= L.instances.size() || channel < 0 || channel > 2) return false;
    const InstanceState& in = L.instances[size_t(instance)];
    if (in.model < 0) return false;
    for (int pi : L.models[size_t(in.model)].prims) {
        const int mi = L.prims[size_t(pi)].material;
        if (mi < 0) continue;
        L.materials[size_t(mi)].anim.SetChannelValue(size_t(channel), value);
    }
    return true;
}

bool MaterialUvForm(const MaterialState& m, float c4[4], float c5[4]) {
    if (m.family == Family::SlyCaustics) return m.anim.Transform(m.params[0], m.params[1], c4, c5);
    return m.anim.Transform(1, 1, c4, c5);
}

// ---------------------------------------------------------------- procedural motion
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
        pos[k].Advance(dt);
        rot[k].Advance(dt);
        anyRot = anyRot || rot[k].active;
    }
    local = Mat4{};
    if (anyRot) {
        const auto rotation = ape::MotionRotation(rot);
        for (int row = 0; row < 3; ++row)
            for (int col = 0; col < 3; ++col) local.at(row, col) = rotation[row][col];
    }
    std::array<float, 3> offset{pos[0].Value(false), pos[1].Value(false), pos[2].Value(false)};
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
ape::ParticleRandom g_ptl{0x2545f491u, 0x1234};
// the parabola sine / cosine (the generators' spread turns, the job's spin matrices)
float pSin(float a) { return FastSin(a); }
float pCos(float a) { return FastCos(a); }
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

// 0x5981b8: a particle into the ring (none when it is full), `offset` seconds into the step
void spawn(const EmitterDef& d, EmitterState& e, float offset) {
    if (int(e.particles.size()) >= d.ring) return;
    {
        ape::Particle p;
        if (d.spawn) ape::SampleParticleSpawn(*d.spawn, g_ptl, p.p0, p.v0);
        if (d.worldSpace) {   // through the emitter's matrix, moved back along its motion by the offset
            const auto lp = p.p0, lv = p.v0;
            p.p0 = e.world.point(lp);
            for (int k = 0; k < 3; ++k) {
                p.p0[size_t(k)] -= e.velocity[size_t(k)] * offset;
                p.v0[size_t(k)] = e.world.at(k, 0) * lv[0] + e.world.at(k, 1) * lv[1] + e.world.at(k, 2) * lv[2] + e.velocity[size_t(k)] * d.inherit;
            }
        }
        p.birth = e.time;
        ape::ParticleRandom::Batch r(g_ptl);
        p.lifeByte = uint8_t(int(1.0f / (1 - d.ttlVar * r.Unit()) * 127));
        p.scaleByte = d.hasScale ? uint8_t(int((1 - d.scaleVar * r.Unit()) * 255)) : 255;
        if (d.hasSpin) {
            float f = 1 - d.spinVar * r.Unit();
            if (d.spinRandomDir && r.Unit() * 65535 - 32768 >= 0) f = -f;
            p.spinByte = int8_t(int(f * 127));
            p.angleByte = int8_t(int(r.Unit() * d.angleRange * 127));
        }
        e.particles.push_back(p);
    }
    e.particles.back().rnd = g_ptl.State();   // +0x20: the generator's state once the draws are stored
}

// C8e4380::vf08: the clock, the bursts and the spawn count; the emitter's velocity (world-space emitters)
void stepEmitter(const EmitterDef& d, EmitterState& e, float dt) {
    e.first = false;
    e.time += dt;
    e.emission.Advance(d.emission, e.rate, dt, g_ptl);
    if (d.worldSpace) {
        const std::array<float, 3> now{e.world.at(0, 3), e.world.at(1, 3), e.world.at(2, 3)};
        for (int k = 0; k < 3; ++k) e.velocity[size_t(k)] = e.started && dt > 0 ? (now[size_t(k)] - e.lastPos[size_t(k)]) / dt : 0;
        e.lastPos = now;
    }
    e.started = true;
}

// 0x3d0250: the particles that crossed an EPCP plane bounce (at the current age; nudged a 60th of a second out)
void collide(const EmitterDef& d, EmitterState& e) {
    for (ape::Particle& p : e.particles) {
        const float age = e.time - p.birth;
        for (const auto& pl : d.planes) {
            const auto pos = ape::ParticlePositionAt(p, d.force, age, d.noForceTime);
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
    ape::ParticleRandom::Batch d(g_ptl);
    return d.Unit();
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
        l.intensity = f.waveform.Advance(step, flickerUnit);
    }
}
}  // namespace

void InitLightFlicker(LightState& l) {
    LightState::Flicker& f = l.flicker;
    if (!f.on) return;
    float initial0, initial1;
    {   // 0x45bfd0: the stored value and step A's, then commit the batch before the next draw.
        ape::ParticleRandom::Batch d(g_ptl);
        initial0 = d.Unit();
        initial1 = d.Unit();
    }
    l.intensity = f.waveform.Reset(initial0, initial1, flickerUnit);
}

void Advance(Level& L, float dt) {
    dt = std::clamp(dt, 0.0f, 0.25f);
    L.elapsedSeconds += dt;
    advanceProcAnims(L, dt);
    advanceLightFlicker(L, dt);
    // the materials drawn since the last step (0x597c3c steps a material's animation once per frame it draws)
    for (MaterialState& m : L.materials) {
        if (!m.anim.Present() || !m.animDrawn) continue;
        m.animDrawn = false;
        m.anim.Advance(dt, g_materialRandom);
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
            e.emission.Reset(d.emission);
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
        e.emission.SpawnPending(dt, [&](float offset) { spawn(d, e, offset); });
        if (!d.planes.empty() && e.listed) collide(d, e);
    }
}

ParticleCount CountParticles(const Level& L) {
    ParticleCount c;
    c.emitters = L.emitters.size();
    for (const EmitterState& e : L.emitters) {
        if (e.def >= 0 && e.visible && e.listed) ++c.stepped;
        c.particles += e.particles.size();
    }
    return c;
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

void BuildParticles(const Level& L, const Mat4& view, std::map<int, std::vector<ParticleVertex>>& out, std::set<int>* meshMaterials, bool hud,
                    std::map<int, std::vector<ParticleVertex>>* pool) {
    // a material's list (made on first use, as out[material]; with a pool, with the memory of its last frame's list)
    auto list = [&](int material) -> std::vector<ParticleVertex>& {
        const auto [it, made] = out.try_emplace(material);
        if (made && pool)
            if (const auto old = pool->find(material); old != pool->end()) it->second.swap(old->second);
        return it->second;
    };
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
    // the emitters [first, last) into the lists list(material) gives
    auto build = [&](size_t first, size_t last, auto& list, std::set<int>* meshMaterials) {
    for (size_t ei = first; ei < last; ++ei) {
        const EmitterState& e = L.emitters[ei];
        if (e.def < 0 || e.particles.empty() || !e.visible || !e.listed || e.hud != hud) continue;
        const EmitterDef& d = L.emitterDefs[size_t(e.def)];
        if (print)
            std::fprintf(stderr, "emitter %-34s at (%.2f %.2f %.2f) +y (%.2f %.2f %.2f) %zu particles type %d align %d mat %d model %d light %08x\n", e.name.c_str(),
                         e.world.at(0, 3), e.world.at(1, 3), e.world.at(2, 3), e.world.at(0, 1), e.world.at(1, 1), e.world.at(2, 1), e.particles.size(),
                         d.objType, d.alignment, d.material, d.model, e.lightGroup);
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
        std::vector<ParticleVertex>* spriteOut = nullptr;
        for (const ape::Particle& p : e.particles) {
            const float age = e.time - p.birth, s = age / d.ttl;   // s: the life on the emitter's ttl (scale, spin, frames)
            const float t = s * float(p.lifeByte) * 0.007874016f;  // t: the particle's own life (death, colour)
            if (!(t < 1)) continue;
            const auto lp = ape::ParticlePositionAt(p, d.force, age, d.noForceTime);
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
                    auto& o = list(P.material);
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
            // (the emitter's sprite material's list looked up once per emitter, at its first drawn sprite)
            if (!spriteOut) spriteOut = &list(d.material);
            auto& o = *spriteOut;
            auto corner = [&](float sx, float sy, float u, float v) {
                o.push_back({pos[0] + X[0] * sx + Y[0] * sy, pos[1] + X[1] * sx + Y[1] * sy, pos[2] + X[2] * sx + Y[2] * sy, u, v, r, g, bl, a});
            };
            corner(-1, -1, u0, 1), corner(1, -1, u1, 1), corner(1, 1, u1, 0);
            corner(-1, -1, u0, 1), corner(1, 1, u1, 0), corner(-1, 1, u0, 0);
        }
    }
    };
    // (the emitters in chunks on the helper threads, agl_parallel.h, each chunk into its own lists; a material's
    // list is then its chunks' lists joined in chunk order: the emitters' order, as one loop gives it. The debug lines
    // keep one thread)
    const size_t minChunk = print ? L.emitters.size() + 1 : 16;
    const int chunks = ParallelChunks(L.emitters.size(), minChunk);
    if (chunks <= 1) {
        build(0, L.emitters.size(), list, meshMaterials);
        return;
    }
    struct Entry {
        std::vector<ParticleVertex> v;
        unsigned gen = 0;
    };
    struct Chunk {
        std::map<int, Entry> lists;
        std::vector<int> touched;   // (the materials it used this time, in first-use order)
        std::set<int> mesh;
        unsigned gen = 0;
    };
    static std::vector<Chunk> chunkOut;
    if (chunkOut.size() < size_t(chunks)) chunkOut.resize(size_t(chunks));
    ParallelFor(L.emitters.size(), minChunk, [&](int c, size_t first, size_t last) {
        Chunk& ch = chunkOut[size_t(c)];
        ++ch.gen;
        ch.touched.clear();
        ch.mesh.clear();
        auto chunkList = [&](int material) -> std::vector<ParticleVertex>& {
            Entry& en = ch.lists[material];
            if (en.gen != ch.gen) en.gen = ch.gen, en.v.clear(), ch.touched.push_back(material);
            return en.v;
        };
        build(first, last, chunkList, meshMaterials ? &ch.mesh : nullptr);
    });
    for (int c = 0; c < chunks; ++c) {
        Chunk& ch = chunkOut[size_t(c)];
        for (const int material : ch.touched) {
            std::vector<ParticleVertex>& dst = list(material);
            std::vector<ParticleVertex>& src = ch.lists[material].v;
            if (dst.empty()) dst.swap(src);   // (the chunk keeps the other list's memory for next time)
            else dst.insert(dst.end(), src.begin(), src.end());
        }
        if (meshMaterials) meshMaterials->insert(ch.mesh.begin(), ch.mesh.end());
    }
}
}  // namespace agl
