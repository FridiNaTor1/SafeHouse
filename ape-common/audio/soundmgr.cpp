// The game's SoundMgr on our SCREAM (soundmgr.h).
#include "soundmgr.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <string_view>

#include "../name_hash.h"
#include "audio_out.h"

namespace ape::audio {

namespace {

struct Live {
    bool used = false;
    uint16_t serial = 0;
    scream::SoundHandle sh = 0;
    const SoundDef* def = nullptr;
    PlayRequest req;
    bool is3D = false;
    bool virt = false;   // +0x1d: a looping 3D sound past its cut-off, stopped and kept: started again when back in range
};

struct MixState {
    std::string name;
    std::array<float, scream::kGroups> set{};
    std::array<bool, scream::kGroups> has{};
};
struct Zone {
    std::string name, reverb;
    float volume = 1, duckVolume = 1, duckAttack = 0.1f, duckRelease = 0.1f, occludeVolume = 1, occludeLowpass = 23999;
};

struct Mgr {
    InitParams p;
    std::recursive_mutex mu;
    std::map<std::string, scream::BankHandle> banks;   // by BankID
    std::vector<std::unique_ptr<SoundDef>> defs;
    std::map<uint32_t, SoundDef*> byHash;
    std::vector<Live> live = std::vector<Live>(256);
    bool cull = true;   // PTR_DAT_00d059dc: 3D sounds past their cut-off stopped (on but in the prize counter's view)
    uint16_t serial = 0;
    Listener listener;
    std::vector<Listener> extraListeners;   // (SetExtraListeners)
    Handle music = 0;
    std::string musicName;
    // the music request (0xf65b74 the pending cue, 0x10afea8 release, 0x10afea9 force, 0x10afeaa waiting for the
    // old cue's streams, 0x10afeac the start delay)
    bool requests = false, reqSet = false, reqRelease = false, reqForce = false, reqWaiting = false;
    std::string reqName;
    float reqDelay = 0;
    uint32_t reqOld = 0;   // the stopped cue's SCREAM handle while the request waits for it
    std::vector<std::string> groupNames;
    std::vector<MixState> mixStates;
    std::vector<std::string> activeMix;   // (ActivateMixState: the active states, oldest first)
    std::array<float, scream::kGroups> mixVol{}, mixTarget{}, mixStep{};
    std::array<float, 3> user{1, 1, 1};  // SFX, Music, Dialog
    std::vector<Zone> zones;
    Zone zone;
    bool zoneHasVolume = false;   // the zone's trigger volume (occlusion: sources outside it)
    ZoneVolume zoneVolume;
    std::map<std::string, scream::ReverbPreset> busPresets;   // by lower-case name
    // the multistate music (Sly 4's SoundMgr, FUN_0044a990): per bank, the SNED chunk's tables by the music's name
    // hash; the playing cue's table, its state (0 normal, 1 sneak, 2 excite), the meters and the three registers
    std::map<std::string, std::map<uint32_t, MultistateTable>> sned;
    bool multistate = false, msActive = false;
    MultistateTuning msTune;
    MultistateTable msTable;
    int msState = 0;
    float msSneak = 0, msExcite = 0;
    std::array<float, 3> msCur{}, msTarget{}, msRate{};
};
Mgr* M = nullptr;
float s_lpfMax = 23999.0f, s_lpfQ = 0.1f;   // Audio.GlobalLPFMaxFrequency / Audio.GlobalLPFResonance

void Log(const std::string& s) {
    if (M && M->p.log) M->p.log("[soundmgr] " + s);
}

Live* FromHandle(Handle h) {
    if (!M || !(h & 0xFFFF)) return nullptr;
    const size_t slot = h >> 16;
    if (slot >= M->live.size()) return nullptr;
    Live& l = M->live[slot];
    return (l.used && l.serial == (h & 0xFFFF)) ? &l : nullptr;
}

// the ear a sound at pos is heard from: the listener, or the nearest of the extra ears (SetExtraListeners)
const Listener& EarFor(const Vec3& pos) {
    const Listener* best = &M->listener;
    if (M->extraListeners.empty()) return *best;
    auto d2 = [&](const Listener& l) {
        const float dx = pos.x - l.pos.x, dy = pos.y - l.pos.y, dz = pos.z - l.pos.z;
        return dx * dx + dy * dy + dz * dz;
    };
    float bestD = d2(*best);
    for (const Listener& l : M->extraListeners)
        if (const float d = d2(l); d < bestD) bestD = d, best = &l;
    return *best;
}

// past the definition's cut-off (+0x28, the SPMD audible range x 3 x 0.9; Default 60) from the listener
bool Beyond(const Live& l) {
    const Listener& ear = EarFor(l.req.pos);
    const float dx = l.req.pos.x - ear.pos.x, dy = l.req.pos.y - ear.pos.y, dz = l.req.pos.z - ear.pos.z;
    return l.def->maxAudible * l.def->maxAudible < dx * dx + dy * dy + dz * dz;
}

float Curve(float t, float c) {  // 1 - t^c (0x30fcb0: the engine's fast pow)
    if (t <= 0) return 1;
    if (t >= 1) return 0;
    if (c == 0) return 0;
    return 1.0f - std::pow(t, c);
}

void ApplyGroupVolumes() {
    for (int g = 0; g < scream::kGroups; ++g) {
        float u = 1;
        if (g == 0 || g >= 3) u = M->user[0];
        if (g == 1) u = M->user[1];
        if (g == 2) u = M->user[2];
        scream::SetGroupVolume(g, M->mixVol[size_t(g)] * u);
    }
}

// FUN_00442c30: the current zone's trigger (+0x70) asked whether the sound's position is inside it (vtable
// +0x13c, FUN_00214570 -> FUN_0020fd30 for a box / sphere); outside -> the zone's occlusion. (Its crossfade border,
// FUN_00213870's partial weight, and the per-second ramp of +0x8c / +0x94 are not ported: the zone triggers here
// are plain boxes.)
bool InsideZoneVolume(const Vec3& p) {
    const ZoneVolume& b = M->zoneVolume;
    const float v[3] = {p.x - b.pos.x, p.y - b.pos.y, p.z - b.pos.z};
    const float x = -b.rot[0], y = -b.rot[1], z = -b.rot[2], w = b.rot[3];   // the inverse rotation
    const float cx = y * v[2] - z * v[1], cy = z * v[0] - x * v[2], cz = x * v[1] - y * v[0];
    const float ccx = y * cz - z * cy, ccy = z * cx - x * cz, ccz = x * cy - y * cx;
    const float l[3] = {v[0] + 2 * (w * cx + ccx), v[1] + 2 * (w * cy + ccy), v[2] + 2 * (w * cz + ccz)};
    const float lo[3] = {b.lo.x, b.lo.y, b.lo.z}, hi[3] = {b.hi.x, b.hi.y, b.hi.z};
    for (int k = 0; k < 3; ++k)
        if (l[k] < lo[k] || l[k] > hi[k]) return false;
    return true;
}

scream::PlayParams ParamsFor(Live& l) {
    scream::PlayParams pp;
    // the filter slot 1 on every sound (Sly 4 FUN_00444630 -> FUN_00441d88 / Hackpack 0x311eb0 -> 0x30f548,
    // mask 2: type 1, the frequency, Audio.GlobalLPFResonance): a 2D sound keeps the 3D block's initial 23999 Hz
    pp.mask = scream::PlayParams::kVolume | scream::PlayParams::kPitch | scream::PlayParams::kLowpass;
    pp.lowpassHz = 23999.0f, pp.lowpassQ = s_lpfQ;
    float vol = (l.req.flags & PlayRequest::kVolume) ? std::max(0.0f, l.req.volume) : 1.0f;
    int pitch = int(l.req.pitchMod);
    if (l.is3D && l.def) {
        const Spatial s = Compute3D(*l.def, EarFor(l.req.pos), l.req.pos, l.req.vel, (l.req.flags & PlayRequest::kDoppler) != 0);
        vol *= M->zone.volume;
        const bool occluded = M->zoneHasVolume && (M->zone.occludeVolume < 1 || M->zone.occludeLowpass < 23999) &&
                              !InsideZoneVolume(l.req.pos);
        if (occluded) vol *= M->zone.occludeVolume;
        pp.effectGain = s.volume;  // (the game: the effect chain's gain, SndPlayParams +0x90)
        pp.mask |= scream::PlayParams::kPan | scream::PlayParams::kEffect | scream::PlayParams::kSpread;
        pp.pan = s.pan;
        pp.spread = 0;
        pp.lowpassHz = occluded ? std::min(s.lowpassHz, M->zone.occludeLowpass) : s.lowpassHz;
        pp.reverbSend = M->zone.reverb.empty() || M->zone.reverb == "none" ? 0.0f : s.send;
        pitch += s.pitchMod;
        if (l.def->distPerReg > 0) {  // the distance in steps -> local register 2 (+0x25)
            pp.mask |= scream::PlayParams::kReg0 << 1;
            pp.regs[1] = int8_t(std::clamp(int(s.distance / l.def->distPerReg), 0, 127));
        }
    }
    pp.volume = std::min(1.0f, vol);
    pp.pitchMod = pitch;
    if (l.req.hasBend) pp.mask |= scream::PlayParams::kBend, pp.bend = l.req.bend;
    for (int i = 0; i < 4; ++i)
        if (l.req.regMask & (1u << i)) pp.mask |= scream::PlayParams::kReg0 << i, pp.regs[i] = l.req.regs[i];
    return pp;
}

}  // namespace

Spatial Compute3D(const SoundDef& def, const Listener& L, const Vec3& pos, const Vec3& vel, bool doppler) {
    Spatial s;
    const float dx = pos.x - L.pos.x, dy = pos.y - L.pos.y, dz = pos.z - L.pos.z;
    s.distance = std::sqrt(dx * dx + dy * dy + dz * dz);
    float t = 0;
    if (def.maxDist > def.minDist && s.distance > def.minDist) t = (s.distance - def.minDist) / (def.maxDist - def.minDist);
    s.volume = Curve(t, def.volCurve);
    s.send = Curve(def.sendRange > 0 ? t / def.sendRange : 1.0f, def.sendCurve);
    if (s.volume <= 0 && s.send <= 0) return s;
    s.lowpassHz = Curve(t, def.lowpassCurve) * (s_lpfMax - def.lowpassFar) + def.lowpassFar;   // (0x442498: DAT_010b0358)
    // listener space: right = forward x up; the pan angle clockwise from ahead (0x30fcb0's atan2(x, -z))
    const Vec3 f = L.forward, u = L.up;
    const Vec3 r{f.y * u.z - f.z * u.y, f.z * u.x - f.x * u.z, f.x * u.y - f.y * u.x};
    const float lx = dx * r.x + dy * r.y + dz * r.z, ly = dx * u.x + dy * u.y + dz * u.z, lz = dx * f.x + dy * f.y + dz * f.z;
    float ang = std::atan2(lx, lz) * 57.2957763671875f;
    if (ang < 0) ang += 360;
    if (ang >= 360) ang -= 360;
    s.pan = int(std::clamp(ang, 0.0f, 359.9f));
    const float len = std::sqrt(lx * lx + ly * ly + lz * lz);
    s.elevation = len > 0 ? int(ly / len * 90.0f) : 0;
    if (doppler && s.distance > 0) {  // the speed toward the listener (x3: DAT_00e952e8) -> 0x4dbec8
        const float ux = -dx / s.distance, uy = -dy / s.distance, uz = -dz / s.distance;
        const float v = (ux * (vel.x - L.vel.x) + uy * (vel.y - L.vel.y) + uz * (vel.z - L.vel.z)) * 3.0f;
        s.pitchMod = scream::DopplerPitch(v);
    }
    return s;
}

bool Init(const InitParams& p) {
    if (M) return true;
    M = new Mgr();
    M->p = p;
    M->mixVol.fill(1.0f), M->mixTarget.fill(1.0f), M->mixStep.fill(0.0f);
    scream::Config c;
    c.readFile = p.readFile;
    c.hevagTable = p.hevagTable;
    c.log = p.log;
    c.logSounds = p.logSounds;
    // with an output device the mixer runs on its callback: the streams' files load on scream's loader thread
    // so the callback never waits for a read under the engine's lock (the clicks / garbling at 35-49 FPS); the
    // renders without one (headless, the game clock) keep the read at the grain (deterministic)
    c.asyncStreams = p.openOutput;
    scream::Init(c);
    if (!p.voiceStreamRoot.empty()) scream::SetStreamRoot(2, p.voiceStreamRoot);
    if (p.openOutput) OpenOutput(p.outputDevice);
    scream::SetMasterVolume(0.5f);   // (the game's master, 0xd2b79c: 0.5, written every frame by 0x3146b0; peeked)
    ApplyGroupVolumes();
    return true;
}

void Counts(int* live, int* defs, int* banks) {
    *live = *defs = *banks = 0;
    if (!M) return;
    std::lock_guard<std::recursive_mutex> lk(M->mu);
    for (const Live& l : M->live) *live += l.used ? 1 : 0;
    *defs = int(M->defs.size()), *banks = int(M->banks.size());
}

void Shutdown() {
    if (!M) return;
    CloseOutput();
    scream::Shutdown();
    delete M;
    M = nullptr;
}

bool LoadBankFromMemory(Bytes sbxf, const std::string& bankId) {
    if (!M) return false;
    std::lock_guard<std::recursive_mutex> lk(M->mu);
    if (M->banks.count(bankId)) return true;
    const Bytes sbxfCopy = sbxf;   // (the SPMD chunk is read after the engine takes the bank)
    const scream::BankHandle b = scream::BankLoad(std::move(sbxf), bankId);
    if (!b) {
        Log("SoundMgr::LoadMiddlewareBank failed for '" + bankId + "'");
        return false;
    }
    M->banks[bankId] = b;
    // the bank's SPMD chunk (SBXF > SPMH + SPMD, after SBXH / SBXD; little-endian): u32 count, then 68-byte packed
    // records: u32 the sound's name hash, f32 min / max distance, 6 x f32 (an ambient volume's extents), u8 x 3,
    // f32 the dry outer radius, the volume curve, the wet/dry radius ratio, the send curve, the far low-pass,
    // its curve, u8, f32 the distance register step. FUN_0030e9a8 scales the distances and uses the largest
    // dry radius or box extent length, extended by the wet/dry ratio when it exceeds one, for the cut-off.
    struct Spm {
        float minD, maxD, range, volCurve, sendRange, sendCurve, lpFar, lpCurve, reg;
        float ext[6];
    };
    std::map<uint32_t, Spm> spm;
    {
        auto le32 = [&](size_t o) { return uint32_t(sbxfCopy[o]) | uint32_t(sbxfCopy[o + 1]) << 8 | uint32_t(sbxfCopy[o + 2]) << 16 | uint32_t(sbxfCopy[o + 3]) << 24; };
        auto lef = [&](size_t o) { const uint32_t u = le32(o); float f; std::memcpy(&f, &u, 4); return f; };
        size_t o = 8;
        while (o + 8 <= sbxfCopy.size()) {
            const uint32_t sz = le32(o + 4);
            if (std::memcmp(&sbxfCopy[o], "SPMD", 4) == 0 && o + 8 + 4 <= sbxfCopy.size()) {
                const size_t base = o + 8;
                const uint32_t count = le32(base);
                for (uint32_t i = 0; i < count && base + 4 + size_t(i + 1) * 68 <= sbxfCopy.size(); ++i) {
                    const size_t e = base + 4 + size_t(i) * 68;
                    constexpr float kScale = 0.9f;
                    Spm p{lef(e + 4) * kScale, lef(e + 39) * kScale, 0.0f, lef(e + 43), lef(e + 47),
                          lef(e + 51), lef(e + 55), lef(e + 59), lef(e + 64),
                          {lef(e + 12) * kScale, lef(e + 16) * kScale, lef(e + 20) * kScale,
                           lef(e + 24) * kScale, lef(e + 28) * kScale, lef(e + 32) * kScale}};
                    const float boxMin = std::hypot(p.ext[0], p.ext[1], p.ext[2]);
                    const float boxMax = std::hypot(p.ext[3], p.ext[4], p.ext[5]);
                    p.range = std::max({p.maxD, boxMin, boxMax}) * std::max(1.0f, p.sendRange);
                    spm[le32(e)] = p;
                }
            }
            // SNED (the multistate music): u32 count, then per cue its name hash and [from][to][register 1..3]
            // (u8 value, f32 seconds); FUN_0044a3f4 looks the cue up, then "Default", in the cue's bank
            if (std::memcmp(&sbxfCopy[o], "SNED", 4) == 0 && o + 12 <= sbxfCopy.size()) {
                const size_t base = o + 8;
                const uint32_t count = le32(base);
                auto& tables = M->sned[bankId];
                for (uint32_t i = 0; i < count && base + 4 + size_t(i + 1) * 139 <= sbxfCopy.size(); ++i) {
                    const size_t e = base + 4 + size_t(i) * 139;
                    MultistateTable t;
                    for (int k = 0; k < 27; ++k) t.value[k] = float(sbxfCopy[e + 4 + 5 * size_t(k)]), t.time[k] = lef(e + 5 + 5 * size_t(k));
                    tables[le32(e)] = t;
                }
            }
            if (sz < 4) break;
            o += 4 + sz;
        }
    }
    const int n = scream::BankSoundCount(b);
    for (int i = 0; i < n; ++i) {  // 0x319e68: a definition per named sound
        const std::string name = scream::BankSoundName(b, i);
        if (name.empty()) continue;
        auto d = std::make_unique<SoundDef>();
        d->name = name, d->bankId = bankId, d->bank = b, d->index = i;
        d->nameHash = HashName(name.c_str());
        d->looping = scream::BankSoundLoops(b, i);   // +0x64 (0x319e68: 0x4dad70, the sound record's loop flag)
        if (M->p.logBankSounds) Log("sound " + bankId + " " + name + (d->looping ? " (loops)" : ""));
        if (auto it = spm.find(d->nameHash); it != spm.end()) {
            const Spm& p = it->second;
            d->minDist = p.minD, d->maxDist = p.maxD, d->maxAudible = p.range, d->volCurve = p.volCurve;
            d->sendRange = p.sendRange, d->sendCurve = p.sendCurve, d->lowpassFar = p.lpFar, d->lowpassCurve = p.lpCurve;
            d->distPerReg = p.reg;
            for (int k = 0; k < 6; ++k) d->extents[k] = p.ext[k];
        }
        M->byHash[d->nameHash] = d.get();
        M->defs.push_back(std::move(d));
    }
    return true;
}

bool LoadBank(const std::string& path, const std::string& bankId) {
    if (!M || !M->p.readFile) return false;
    Bytes b;
    std::string p = path;
    std::replace(p.begin(), p.end(), '\\', '/');
    if (!M->p.readFile(p, b)) {
        Log("bank file not found: " + p);
        return false;
    }
    return LoadBankFromMemory(std::move(b), bankId);
}

void UnloadBank(const std::string& bankId) {
    if (!M) return;
    std::lock_guard<std::recursive_mutex> lk(M->mu);
    auto it = M->banks.find(bankId);
    if (it == M->banks.end()) return;
    for (Live& l : M->live)
        if (l.used && l.def && l.def->bank == it->second) l.used = false;
    for (auto d = M->defs.begin(); d != M->defs.end();)
        if ((*d)->bank == it->second) {
            if (M->byHash[(*d)->nameHash] == d->get()) M->byHash.erase((*d)->nameHash);
            d = M->defs.erase(d);
        } else
            ++d;
    scream::BankUnload(it->second);
    M->banks.erase(it);
    M->sned.erase(bankId);
}

const SoundDef* FindSoundByHash(uint32_t h) {
    if (!M) return nullptr;
    std::lock_guard<std::recursive_mutex> lk(M->mu);
    auto it = M->byHash.find(h);
    return it == M->byHash.end() ? nullptr : it->second;
}
const SoundDef* FindSound(const std::string& name) { return FindSoundByHash(HashName(name.c_str())); }
SoundDef* EditSound(const std::string& name) { return const_cast<SoundDef*>(FindSound(name)); }

const SoundDef* FindSoundForPlayback(const std::string& name) {
    if (name.empty()) return nullptr;
    if (const auto* exact = FindSound(name)) return exact;
    if (name.front() == '.' || name.front() == '~') {
        const size_t unmarked = name.find_first_not_of(".~");
        if (unmarked == std::string::npos) return nullptr;
        return FindSoundByHash(HashName(std::string_view(name).substr(unmarked)));
    }
    if (const auto* dot = FindSound("." + name)) return dot;
    return FindSound("~" + name);
}

Handle Play(const SoundDef* def, const PlayRequest& req) {
    if (!M || !def) return 0;
    std::lock_guard<std::recursive_mutex> lk(M->mu);
    const bool is3D = (req.flags & PlayRequest::k3D) != 0;
    if (is3D && !def->looping) {  // too far / inaudible: not started (0x311eb0: < 0.1 volume and < 0.2 send)
        const Listener& ear = EarFor(req.pos);
        const float dx = req.pos.x - ear.pos.x, dy = req.pos.y - ear.pos.y, dz = req.pos.z - ear.pos.z;
        if (def->maxAudible * def->maxAudible < dx * dx + dy * dy + dz * dz) return 0;
        const Spatial s = Compute3D(*def, ear, req.pos, req.vel, false);
        if (s.volume < 0.1f && s.send < 0.2f) return 0;
    }
    Live* previous = nullptr;
    if (req.exclusivityGroup) {
        // FUN_00311eb0 keeps the current sound for equal or lower priority requests.
        for (Live& sound : M->live) {
            if (!sound.used || sound.req.exclusivityGroup != req.exclusivityGroup) continue;
            if (!sound.virt && !scream::IsSoundAlive(sound.sh)) continue;
            if (req.exclusivityPriority <= sound.req.exclusivityPriority) return 0;
            previous = &sound;
            break;
        }
    }
    size_t slot = 0;
    for (; slot < M->live.size(); ++slot)
        if (!M->live[slot].used) break;
    if (slot == M->live.size()) return 0;
    Live& l = M->live[slot];
    l = Live{};
    l.def = def, l.req = req, l.is3D = is3D;
    // a looping 3D sound past its cut-off: the original starts it and its next update (0x3193e8) stops it into the
    // virtual state at once; here it starts virtual (the same, without the frame of an inaudible voice)
    if (is3D && def->looping && M->cull && Beyond(l)) {
        l.virt = true;
    } else {
        const scream::PlayParams pp = ParamsFor(l);
        l.sh = scream::PlaySound(def->bank, def->index, &pp);
        if (!l.sh) return 0;
    }
    if (previous) {
        // FUN_00311078 stops the old sound after the higher priority one starts.
        if (previous->sh) scream::StopSound(previous->sh, false);
        previous->used = false;
    }
    l.used = true;
    if (++M->serial == 0) M->serial = 1;
    l.serial = M->serial;
    return Handle(slot << 16 | l.serial);
}

Handle PlayByName(const std::string& name, const PlayRequest& req) {
    const SoundDef* d = FindSoundForPlayback(name);
    if (!d) Log("no sound " + name);
    return Play(d, req);
}

void Stop(Handle h, bool immediate) {
    if (!M) return;
    std::lock_guard<std::recursive_mutex> lk(M->mu);
    if (Live* l = FromHandle(h)) {
        if (l->sh) scream::StopSound(l->sh, immediate);
        l->used = false;
    }
}
bool IsPlaying(Handle h) {
    if (!M) return false;
    std::lock_guard<std::recursive_mutex> lk(M->mu);
    Live* l = FromHandle(h);
    return l && (l->virt || scream::IsSoundAlive(l->sh));
}
Handle SetMusic(const char* name, bool force, Handle (*play)(const char*)) {
    if (!M) return 0;
    std::lock_guard<std::recursive_mutex> lk(M->mu);
    if (!name || !*name) {
        StopMusic();
        return 0;
    }
    if (!force && M->musicName == name && IsPlaying(M->music)) return M->music;
    StopMusic();
    M->musicName = name;
    if (M->multistate && !play) {
        // FUN_0044a3f4: the cue's table (else its bank's "Default", else the built-in one), state 0, the meters reset
        // (sneak 0, excite 0; the unused first meter 100), the registers at table[0][0], given with the request
        const SoundDef* def = FindSoundForPlayback(name);
        M->msTable = MultistateTable{};
        if (def) {
            auto bt = M->sned.find(def->bankId);
            if (bt != M->sned.end()) {
                auto t = bt->second.find(def->nameHash);
                if (t == bt->second.end()) t = bt->second.find(HashName("Default"));
                if (t != bt->second.end()) M->msTable = t->second;
            }
        }
        M->msState = 0, M->msSneak = 0, M->msExcite = 0, M->msActive = true;
        PlayRequest req;
        for (int r = 0; r < 3; ++r) {
            M->msCur[size_t(r)] = M->msTarget[size_t(r)] = M->msTable.value[size_t(r)], M->msRate[size_t(r)] = 0;
            req.regs[r] = int8_t(std::clamp(int(M->msCur[size_t(r)]), -128, 127)), req.regMask |= 1u << r;
        }
        M->music = def ? Play(def, req) : 0;
        return M->music;
    }
    M->music = play ? play(name) : PlayByName(name);
    return M->music;
}

void EnableMusicRequests(bool on) {
    if (!M) return;
    std::lock_guard<std::recursive_mutex> lk(M->mu);
    M->requests = on, M->reqSet = M->reqWaiting = false, M->reqDelay = 0;
}

// FUN_00449e68: the request replaces any pending one (a request object per cue; ForcePlay +0x19, h_83f172b0 +0x18)
void RequestMusic(const char* name, bool force, bool release) {
    if (!M) return;
    std::lock_guard<std::recursive_mutex> lk(M->mu);
    if (!M->requests) {
        if (name && *name) SetMusic(name, force);
        else StopMusic(release);
        return;
    }
    M->reqSet = name && *name, M->reqName = name ? name : "", M->reqForce = force, M->reqRelease = release;
}

// FUN_0044a990's request part (after the multistate registers): runs once a frame
void UpdateMusic(float dt) {
    if (!M || !M->requests) return;
    std::lock_guard<std::recursive_mutex> lk(M->mu);
    if (!M->reqSet) return;
    auto start = [] {   // FUN_0044a3f4
        M->reqSet = false;
        const std::string name = M->reqName;
        SetMusic(name.c_str(), true);
    };
    if (M->reqDelay > 0) {
        M->reqDelay -= dt;
        if (M->reqDelay <= 0) M->reqDelay = 0, start();
        return;
    }
    if (!M->reqWaiting) {
        if (!M->reqForce && M->reqName == M->musicName) {   // the same request object as the cue's (0xf65b70)
            M->reqSet = false;
            return;
        }
        // the cue's child handles (FUN_006d652c / FUN_006d6594): more than 4 started streams (FUN_006fa404) -> wait
        M->reqOld = 0;
        if (Live* l = FromHandle(M->music); l && l->sh) {
            int streams = 0;
            for (int i = 0, n = scream::ChildCount(l->sh); i < n; ++i)
                if (const scream::SoundHandle c = scream::Child(l->sh, i); c && scream::GetStreamInfo(c).ready && ++streams > 4) {
                    M->reqWaiting = true, M->reqOld = l->sh;
                    break;
                }
        }
        StopMusic(M->reqRelease);   // FUN_00443444(0x10afea4, 0x10afea8): killed now, or released (the handle kept)
        if (!M->reqWaiting) start();
    } else if (!M->reqOld || !scream::IsSoundAlive(M->reqOld)) {   // the old cue has gone: 0.1 s, then the new one
        M->reqOld = 0;
        M->reqDelay = 0.1f, M->reqWaiting = false;
    }
}

void EnableMultistateMusic(bool on, const MultistateTuning& t) {
    if (!M) return;
    std::lock_guard<std::recursive_mutex> lk(M->mu);
    M->multistate = on, M->msTune = t;
}
void SetMultistateActive(bool on) {   // the director's h_c0f6b7a8 (enable): FUN_00073588
    if (!M) return;
    std::lock_guard<std::recursive_mutex> lk(M->mu);
    M->msActive = on;
}
int MultistateState() { return M ? M->msState : 0; }

void SetMusicRegister(int index, float value, float seconds) {
    if (!M || index < 0 || index > 2) return;
    std::lock_guard<std::recursive_mutex> lk(M->mu);
    const size_t r = size_t(index);
    M->msTarget[r] = value;
    if (std::fabs(seconds) < 1e-5f || seconds <= 0) M->msCur[r] = value, M->msRate[r] = 0;
    else M->msRate[r] = (value - M->msCur[r]) / seconds;
}

// FUN_0044a990, every frame: the sneak / excite meters fill while their input is on (x the increment per second, to
// 100) and drain otherwise (to 0); excite >= its turn-on wins, then sneak >= its turn-on; a state is left when its
// meter falls to its turn-off. A change aims each register at table[old][new] over its seconds (0: at once); the
// registers move to their targets and go to the music's sound every frame (snd_SetSoundReg, registers 1..3).
void UpdateMultistateMusic(float dt, bool sneaking, bool excited) {
    if (!M || !M->multistate) return;
    std::lock_guard<std::recursive_mutex> lk(M->mu);
    const MultistateTuning& t = M->msTune;
    if (M->msActive) {
        auto meter = [dt](float& m, bool on, float inc, float decay) {
            if (on) {
                m += inc * dt;
                if (m > 100.0f) m = 100.0f;
            } else {
                m -= decay * dt;
                if (m < 0.0f) m = 0.0f;
            }
        };
        meter(M->msSneak, sneaking, t.sneakIncrement, t.sneakDecay);
        meter(M->msExcite, excited, t.exciteIncrement, t.exciteDecay);
        const int old = M->msState;
        int next = old;
        if (old != 2 && M->msExcite >= t.exciteTurnOn) next = 2;
        else if (old == 2 && M->msExcite <= t.exciteTurnOff) next = M->msSneak >= t.sneakTurnOn ? 1 : 0;
        else if (old == 0 && M->msSneak >= t.sneakTurnOn) next = 1;
        else if (old == 1 && M->msSneak <= t.sneakTurnOff) next = 0;
        if (next != old) {
            for (int r = 0; r < 3; ++r) {
                const size_t k = size_t(old * 9 + next * 3 + r);
                const float v = M->msTable.value[k], s = M->msTable.time[k];
                M->msTarget[size_t(r)] = v;
                if (std::fabs(s) < 1e-5f || s <= 0) M->msCur[size_t(r)] = v, M->msRate[size_t(r)] = 0;
                else M->msRate[size_t(r)] = (v - M->msCur[size_t(r)]) / s;
            }
            M->msState = next;
            if (M->p.logSounds) Log("multistate music " + std::to_string(old) + " -> " + std::to_string(next));
        }
    }
    for (size_t r = 0; r < 3; ++r) {
        float& c = M->msCur[r];
        const float tg = M->msTarget[r];
        if (std::fabs(c - tg) < 1e-5f) continue;
        c += M->msRate[r] * dt;
        if ((M->msRate[r] >= 0 && c >= tg) || (M->msRate[r] < 0 && c <= tg)) c = tg;
    }
    if (IsPlaying(M->music))
        for (int r = 0; r < 3; ++r) SetRegister(M->music, r + 1, int8_t(std::clamp(int(M->msCur[size_t(r)]), -128, 127)));
}

void StopMusic() {
    if (!M) return;
    std::lock_guard<std::recursive_mutex> lk(M->mu);
    Stop(M->music);
    M->music = 0;
    M->musicName.clear();
}
void StopMusic(bool release) {
    if (!M) return;
    std::lock_guard<std::recursive_mutex> lk(M->mu);
    Stop(M->music, !release);
    M->music = 0;
    M->musicName.clear();
}

void StopNonMusic() {
    if (!M) return;
    std::lock_guard<std::recursive_mutex> lk(M->mu);
    Live* music = FromHandle(M->music);
    for (Live& l : M->live)
        if (l.used && &l != music) {
            if (l.sh) scream::StopSound(l.sh, true);
            l.used = false;
        }
}
bool StopExclusivityGroup(uint32_t group) {
    if (!M || !group) return false;
    std::lock_guard<std::recursive_mutex> lk(M->mu);
    // (Play keeps one live sound per group: a new one stops the previous)
    for (Live& l : M->live) {
        if (!l.used || l.req.exclusivityGroup != group) continue;
        if (l.sh) scream::StopSound(l.sh, true);
        l.used = false;
        return true;
    }
    return false;
}
void StopGroup(int group) {
    if (!M || group < 0) return;
    std::lock_guard<std::recursive_mutex> lk(M->mu);
    for (Live& l : M->live)
        if (l.used && l.def && l.def->group == group) {
            if (l.sh) scream::StopSound(l.sh, true);
            l.used = false;
        }
}
void ResetMixStates() {
    if (!M) return;
    std::lock_guard<std::recursive_mutex> lk(M->mu);
    M->activeMix.clear();
    for (int g = 0; g < scream::kGroups; ++g) M->mixTarget[size_t(g)] = M->mixVol[size_t(g)] = 1.0f, M->mixStep[size_t(g)] = 0;
    ApplyGroupVolumes();
}
void SetGlobalLowpass(float maxHz, float resonance) {
    s_lpfMax = maxHz, s_lpfQ = resonance;
}

void SetCulling(bool on) {
    if (!M) return;
    std::lock_guard<std::recursive_mutex> lk(M->mu);
    M->cull = on;
}
void SetPosition(Handle h, const Vec3& pos, const Vec3& vel) {
    if (!M) return;
    std::lock_guard<std::recursive_mutex> lk(M->mu);
    if (Live* l = FromHandle(h)) l->req.pos = pos, l->req.vel = vel;
}
void SetVolume(Handle h, float v) {
    if (!M) return;
    std::lock_guard<std::recursive_mutex> lk(M->mu);
    if (Live* l = FromHandle(h)) l->req.volume = v, l->req.flags |= PlayRequest::kVolume;
}
void SetPitch(Handle h, float pm) {
    if (!M) return;
    std::lock_guard<std::recursive_mutex> lk(M->mu);
    if (Live* l = FromHandle(h)) l->req.pitchMod = pm;
}
void SetBend(Handle h, float bend) {
    if (!M) return;
    std::lock_guard<std::recursive_mutex> lk(M->mu);
    if (Live* l = FromHandle(h)) l->req.bend = bend, l->req.hasBend = true;
}
void SetRegister(Handle h, int reg, int8_t value) {
    if (!M) return;
    std::lock_guard<std::recursive_mutex> lk(M->mu);
    if (Live* l = FromHandle(h)) scream::SetSoundReg(l->sh, reg, value);
}
float StreamPosition(Handle h) {
    if (!M) return 0;
    std::lock_guard<std::recursive_mutex> lk(M->mu);
    Live* l = FromHandle(h);
    if (!l) return 0;
    float best = 0;
    for (int i = 0, n = scream::ChildCount(l->sh); i < n; ++i) best = std::max(best, scream::StreamPosition(scream::Child(l->sh, i)));
    return best;
}
float StreamLength(Handle h) {
    if (!M) return 0;
    std::lock_guard<std::recursive_mutex> lk(M->mu);
    Live* l = FromHandle(h);
    if (!l) return 0;
    float best = 0;
    for (int i = 0, n = scream::ChildCount(l->sh); i < n; ++i) best = std::max(best, scream::StreamLength(scream::Child(l->sh, i)));
    return best;
}
scream::SoundHandle ScreamHandle(Handle h) {
    if (!M) return 0;
    std::lock_guard<std::recursive_mutex> lk(M->mu);
    Live* l = FromHandle(h);
    return l ? l->sh : 0;
}

void SetListener(const Listener& l) {
    if (!M) return;
    std::lock_guard<std::recursive_mutex> lk(M->mu);
    M->listener = l;
}
void SetExtraListeners(std::vector<Listener> ears) {
    if (!M) return;
    std::lock_guard<std::recursive_mutex> lk(M->mu);
    M->extraListeners = std::move(ears);
}
void PauseGroups(uint32_t mask) { scream::PauseGroups(mask); }
void ContinueGroups(uint32_t mask) { scream::ContinueGroups(mask); }
void SetUserVolumes(float sfx, float music, float dialog) {
    if (!M) return;
    std::lock_guard<std::recursive_mutex> lk(M->mu);
    M->user = {sfx, music, dialog};
    ApplyGroupVolumes();
}

void Update(float dt) {
    if (!M) return;
    std::lock_guard<std::recursive_mutex> lk(M->mu);
    for (Live& l : M->live) {
        if (!l.used) continue;
        // 0x3193e8: a virtual sound comes back when the listener is within its cut-off again (0x311b5c: started anew
        // from its request); a live 3D sound past its cut-off (def +0x28) is killed (mode 1), a looping one kept virtual
        if (l.virt) {
            if (!M->cull || !Beyond(l)) {
                const scream::PlayParams pp = ParamsFor(l);
                if ((l.sh = scream::PlaySound(l.def->bank, l.def->index, &pp))) l.virt = false;
            }
            continue;
        }
        if (!scream::IsSoundAlive(l.sh)) {
            l.used = false;
            continue;
        }
        if (l.is3D && M->cull && Beyond(l)) {
            scream::StopSound(l.sh, true);
            l.sh = 0;
            if (l.def->looping) l.virt = true;
            else l.used = false;
            continue;
        }
        if (l.is3D || l.req.hasBend || (l.req.flags & PlayRequest::kVolume)) scream::SetSoundParams(l.sh, ParamsFor(l));
    }
    bool changed = false;
    for (int g = 0; g < scream::kGroups; ++g) {
        float& v = M->mixVol[size_t(g)];
        const float t = M->mixTarget[size_t(g)];
        if (v == t) continue;
        const float st = M->mixStep[size_t(g)] > 0 ? M->mixStep[size_t(g)] * dt : 1.0f;
        v = v < t ? std::min(t, v + st) : std::max(t, v - st);
        changed = true;
    }
    if (changed) ApplyGroupVolumes();
}

int GroupIndex(const std::string& name) {
    if (!M) return -1;
    for (size_t i = 0; i < M->groupNames.size(); ++i)
        if (M->groupNames[i] == name) return int(i);
    return -1;
}

void LoadMixStates(const std::vector<std::vector<std::string>>& rows) {
    if (!M) return;
    std::lock_guard<std::recursive_mutex> lk(M->mu);
    M->mixStates.clear();
    if (rows.empty()) return;
    M->groupNames = rows[0];  // SFX, Music, Dialog, Ambience, ...
    for (size_t r = 1; r < rows.size(); ++r) {
        const auto& row = rows[r];
        if (row.empty() || row[0].empty() || row[0] == "MixState" || row[0] == "comment") continue;
        MixState s;
        s.name = row[0];
        for (size_t c = 1; c < row.size() && c <= size_t(scream::kGroups); ++c)
            if (row[c].size() > 1 && row[c][0] == '=') s.has[c - 1] = true, s.set[c - 1] = std::strtof(row[c].c_str() + 1, nullptr);
        M->mixStates.push_back(std::move(s));
    }
}

bool ActivateMixState(const std::string& name, bool on, float fade) {
    if (!M) return false;
    std::lock_guard<std::recursive_mutex> lk(M->mu);
    bool known = false;
    for (const MixState& s : M->mixStates) known = known || s.name == name;
    if (!known) return false;
    auto& a = M->activeMix;
    a.erase(std::remove(a.begin(), a.end(), name), a.end());
    if (on) a.push_back(name);
    // each group: the value of the latest active state that sets it, else full volume
    for (int g = 0; g < scream::kGroups; ++g) {
        float v = 1.0f;
        for (const std::string& n : a)
            for (const MixState& s : M->mixStates)
                if (s.name == n && s.has[size_t(g)]) v = s.set[size_t(g)];
        M->mixTarget[size_t(g)] = v;
        M->mixStep[size_t(g)] = fade > 0 ? std::abs(v - M->mixVol[size_t(g)]) / fade : 0.0f;
        if (fade <= 0) M->mixVol[size_t(g)] = v;
    }
    ApplyGroupVolumes();
    if (M->p.logSounds) Log(std::string("mix state ") + name + (on ? " on" : " off"));
    return true;
}
bool SetMixState(const std::string& name, float fade) {
    if (!M) return false;
    std::lock_guard<std::recursive_mutex> lk(M->mu);
    for (const MixState& s : M->mixStates)
        if (s.name == name) {
            for (int g = 0; g < scream::kGroups; ++g)
                if (s.has[size_t(g)]) {
                    M->mixTarget[size_t(g)] = s.set[size_t(g)];
                    M->mixStep[size_t(g)] = fade > 0 ? std::abs(s.set[size_t(g)] - M->mixVol[size_t(g)]) / fade : 0.0f;
                    if (fade <= 0) M->mixVol[size_t(g)] = s.set[size_t(g)];
                }
            ApplyGroupVolumes();
            if (M->p.logSounds) Log("mix state " + name);
            return true;
        }
    return false;
}

bool SetMixStateByHash(uint32_t h, float fade) {
    if (!M) return false;
    std::string name;
    {
        std::lock_guard<std::recursive_mutex> lk(M->mu);
        for (const MixState& s : M->mixStates)
            if (HashName(s.name.c_str()) == h) name = s.name;
    }
    return !name.empty() && SetMixState(name, fade);
}

void LoadSoundZones(const std::vector<std::vector<std::string>>& rows) {
    if (!M) return;
    std::lock_guard<std::recursive_mutex> lk(M->mu);
    M->zones.clear();
    auto f = [](const std::vector<std::string>& r, size_t i, float d) { return i < r.size() && !r[i].empty() ? std::strtof(r[i].c_str(), nullptr) : d; };
    for (const auto& r : rows) {
        if (r.empty() || r[0].empty() || r[0] == "NAME") continue;
        Zone z;
        z.name = r[0];
        z.volume = f(r, 1, 1), z.duckVolume = f(r, 2, 1), z.duckAttack = f(r, 3, 0.1f), z.duckRelease = f(r, 4, 0.1f);
        z.reverb = r.size() > 5 ? r[5] : "none";
        z.occludeVolume = f(r, 10, 1), z.occludeLowpass = f(r, 11, 23999);
        M->zones.push_back(std::move(z));
    }
}

// BXL2 (Boomrang's buss data): "BXL2", u32, then records: u8 kind, u8 type, u16 size (big-endian). Kind 1 opens an
// element (u32 the CRC-32 of its name), 2 closes it, 4 holds the open element's value (type 1 int, 3 float, 4 a string;
// padded to 4 bytes). The presets: BussPresets > Preset { Name, BRB > ReverbBuss { ..., Preset {params}, Output {Level ...} } }
// (the PS3's Boomrang reverb; NGS is the Vita's).
int LoadBusPresets(const Bytes& d) {
    if (!M || d.size() < 8 || std::memcmp(d.data(), "BXL2", 4) != 0) return 0;
    std::lock_guard<std::recursive_mutex> lk(M->mu);
    auto crc = [](const char* s) {
        uint32_t c = 0xFFFFFFFFu;
        for (; *s; ++s) {
            c ^= uint8_t(*s);
            for (int k = 0; k < 8; ++k) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1)));
        }
        return ~c;
    };
    static const uint32_t kPreset = crc("Preset"), kName = crc("Name"), kBrb = crc("BRB"), kOutput = crc("Output"), kLevel = crc("Level");
    std::vector<uint32_t> path;
    scream::ReverbPreset cur;
    bool inPreset = false;
    const std::pair<uint32_t, float scream::ReverbPreset::*> params[] = {
        {crc("WetLevel"), &scream::ReverbPreset::wetLevel}, {crc("ReflectionsLevel"), &scream::ReverbPreset::reflectionsLevel},
        {crc("ReflectionsDelayTime"), &scream::ReverbPreset::reflectionsDelay}, {crc("ReflectionsDelaySpread"), &scream::ReverbPreset::reflectionsSpread},
        {crc("ReflectionsAbsorption"), &scream::ReverbPreset::reflectionsAbsorption}, {crc("ReverbTime"), &scream::ReverbPreset::reverbTime},
        {crc("ReverbLevel"), &scream::ReverbPreset::reverbLevel}, {crc("ReverbAbsorption"), &scream::ReverbPreset::reverbAbsorption},
        {crc("ReverbDiffusion"), &scream::ReverbPreset::diffusion}, {crc("ReverbLowPass"), &scream::ReverbPreset::lowPass},
        {crc("ReverbHighPass"), &scream::ReverbPreset::highPass}};
    auto be32 = [&](size_t o) { return uint32_t(d[o]) << 24 | uint32_t(d[o + 1]) << 16 | uint32_t(d[o + 2]) << 8 | uint32_t(d[o + 3]); };
    int count = 0;
    size_t o = 8;
    while (o + 4 <= d.size()) {
        const uint8_t kind = d[o], type = d[o + 1];
        const size_t size = size_t(d[o + 2]) << 8 | d[o + 3];
        if (size < 4 || o + size > d.size()) break;
        if (kind == 1 && size >= 8) {
            const uint32_t h = be32(o + 4);
            path.push_back(h);
            if (h == kPreset && path.size() == 2) inPreset = true, cur = scream::ReverbPreset{};
        } else if (kind == 2) {
            if (path.size() == 2 && path.back() == kPreset && inPreset) {
                if (!cur.name.empty()) {
                    std::string key = cur.name;
                    std::transform(key.begin(), key.end(), key.begin(), [](unsigned char c) { return char(std::tolower(c)); });
                    M->busPresets[key] = cur, ++count;
                }
                inPreset = false;
            }
            if (!path.empty()) path.pop_back();
        } else if (kind == 4 && inPreset && !path.empty()) {
            const uint32_t h = path.back();
            if (type == 4 && h == kName && path.size() == 3)
                cur.name.assign(reinterpret_cast<const char*>(&d[o + 4]), strnlen(reinterpret_cast<const char*>(&d[o + 4]), size - 4));
            // only the BRB branch (the PS3's): Preset (2) > BRB (3) > ReverbBuss (4) > Preset (5) / Output (5)
            const bool brb = path.size() >= 3 && path[2] == kBrb;
            if (brb && type == 3 && size >= 8) {
                const uint32_t u = be32(o + 4);
                float f;
                std::memcpy(&f, &u, 4);
                if (path.size() == 6 && path[4] == kPreset)
                    for (const auto& [ph, member] : params)
                        if (ph == h) cur.*member = f;
                if (path.size() == 6 && path[4] == kOutput && h == kLevel) cur.outputLevel = f;
            }
        }
        o += kind == 4 ? (size + 3) & ~size_t(3) : size;
    }
    Log("buss presets: " + std::to_string(count));
    return count;
}

bool SetSoundZone(const std::string& name, const ZoneVolume* volume) {
    if (!M) return false;
    std::lock_guard<std::recursive_mutex> lk(M->mu);
    M->zoneHasVolume = volume != nullptr && !name.empty();
    if (volume) M->zoneVolume = *volume;
    if (name.empty()) {   // (none: FUN_00316038(0) at a level switch)
        M->zone = Zone{};
        scream::SetReverb(0, 0.5f);
        return true;
    }
    for (const Zone& z : M->zones)
        if (z.name == name) {
            M->zone = z;
            // the zone's buss preset (snd_bfgApplyBussPresetByName: Audio/Sly4.bus); a generic room without the presets
            std::string key = z.reverb;
            std::transform(key.begin(), key.end(), key.begin(), [](unsigned char c) { return char(std::tolower(c)); });
            if (auto pr = M->busPresets.find(key); pr != M->busPresets.end()) scream::SetReverbPreset(&pr->second);
            else if (!M->busPresets.empty()) scream::SetReverbPreset(nullptr);
            else {
                const bool rev = !z.reverb.empty() && z.reverb != "none";
                scream::SetReverb(rev ? 0.3f : 0.0f, 0.6f);
            }
            if (M->p.logSounds) Log("sound zone " + name);
            return true;
        }
    M->zone = Zone{};
    scream::SetReverb(0, 0.5f);
    return false;
}

}  // namespace ape::audio
