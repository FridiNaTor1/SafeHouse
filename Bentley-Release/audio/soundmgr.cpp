// The game's SoundMgr on our SCREAM (soundmgr.h).
#include "soundmgr.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>

#include "audio_out.h"

namespace hpaudio {

uint32_t XmbHash(const char* s) {
    uint32_t h = 0;
    for (; *s; ++s) {
        int c = static_cast<signed char>(*s);
        if (c > '`' && c < '{') c -= 0x20;
        h = h * 31 + uint32_t(c);
    }
    return h;
}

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
    std::vector<std::string> groupNames;
    std::vector<MixState> mixStates;
    std::vector<std::string> activeMix;   // (ActivateMixState: the active states, oldest first)
    std::array<float, scream::kGroups> mixVol{}, mixTarget{}, mixStep{};
    std::array<float, 3> user{1, 1, 1};  // SFX, Music, Dialog
    std::vector<Zone> zones;
    Zone zone;
};
Mgr* M = nullptr;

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

// past the definition's cut-off (+0x28, the SPMD audible range x 3 x 0.9; Default 60) from the listener
bool Beyond(const Live& l) {
    const float dx = l.req.pos.x - M->listener.pos.x, dy = l.req.pos.y - M->listener.pos.y, dz = l.req.pos.z - M->listener.pos.z;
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

scream::PlayParams ParamsFor(Live& l) {
    scream::PlayParams pp;
    pp.mask = scream::PlayParams::kVolume | scream::PlayParams::kPitch;
    float vol = (l.req.flags & PlayRequest::kVolume) ? std::max(0.0f, l.req.volume) : 1.0f;
    int pitch = int(l.req.pitchMod);
    if (l.is3D && l.def) {
        const Spatial s = Compute3D(*l.def, M->listener, l.req.pos, l.req.vel, (l.req.flags & PlayRequest::kDoppler) != 0);
        vol *= M->zone.volume;
        pp.effectGain = s.volume;  // (the game: the effect chain's gain, SndPlayParams +0x90)
        pp.mask |= scream::PlayParams::kPan | scream::PlayParams::kEffect | scream::PlayParams::kSpread;
        pp.pan = s.pan;
        pp.spread = 0;
        pp.lowpassHz = std::min(s.lowpassHz, M->zone.occludeLowpass);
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
    s.lowpassHz = Curve(t, def.lowpassCurve) * (23999.0f - def.lowpassFar) + def.lowpassFar;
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
#if defined(__SWITCH__)
    c.loadInBackground = true;
#endif
    scream::Init(c);
    scream::SetStreamRoot(2, "Audio/Stream/VO/" + (p.language.empty() ? std::string("English") : p.language));
    if (p.openOutput) bentley::audio::OpenOutput(p.outputDevice);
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
    bentley::audio::CloseOutput();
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
        d->nameHash = XmbHash(name.c_str());
        d->looping = scream::BankSoundLoops(b, i);   // +0x64 (0x319e68: 0x4dad70, the sound record's loop flag)
        static const bool list = std::getenv("BENTLEY_SOUND_LIST") != nullptr;   // (dev: every bank's sound names)
        if (list) Log("sound " + bankId + " " + name);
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
}

const SoundDef* FindSoundByHash(uint32_t h) {
    if (!M) return nullptr;
    std::lock_guard<std::recursive_mutex> lk(M->mu);
    auto it = M->byHash.find(h);
    return it == M->byHash.end() ? nullptr : it->second;
}
const SoundDef* FindSound(const std::string& name) { return FindSoundByHash(XmbHash(name.c_str())); }
SoundDef* EditSound(const std::string& name) { return const_cast<SoundDef*>(FindSound(name)); }

Handle Play(const SoundDef* def, const PlayRequest& req) {
    if (!M || !def) return 0;
    std::lock_guard<std::recursive_mutex> lk(M->mu);
    const bool is3D = (req.flags & PlayRequest::k3D) != 0;
    if (is3D && !def->looping) {  // too far / inaudible: not started (0x311eb0: < 0.1 volume and < 0.2 send)
        const float dx = req.pos.x - M->listener.pos.x, dy = req.pos.y - M->listener.pos.y, dz = req.pos.z - M->listener.pos.z;
        if (def->maxAudible * def->maxAudible < dx * dx + dy * dy + dz * dz) return 0;
        const Spatial s = Compute3D(*def, M->listener, req.pos, req.vel, false);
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
    const SoundDef* d = FindSound(name);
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
void StopAllBut(Handle keep) {
    if (!M) return;
    std::lock_guard<std::recursive_mutex> lk(M->mu);
    Live* k = FromHandle(keep);
    for (Live& l : M->live)
        if (l.used && &l != k) {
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
    Log(std::string("mix state ") + name + (on ? " on" : " off"));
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
            Log("mix state " + name);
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
            if (XmbHash(s.name.c_str()) == h) name = s.name;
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

bool SetSoundZone(const std::string& name) {
    if (!M) return false;
    std::lock_guard<std::recursive_mutex> lk(M->mu);
    if (name.empty()) {   // (none: FUN_00316038(0) at a level switch)
        M->zone = Zone{};
        scream::SetReverb(0, 0.5f);
        return true;
    }
    for (const Zone& z : M->zones)
        if (z.name == name) {
            M->zone = z;
            // (the original's reverb presets are Boomrang's, Audio/Sly4.bus; ours is a generic room)
            const bool rev = !z.reverb.empty() && z.reverb != "none";
            scream::SetReverb(rev ? 0.3f : 0.0f, 0.6f);
            Log("sound zone " + name);
            return true;
        }
    M->zone = Zone{};
    scream::SetReverb(0, 0.5f);
    return false;
}

}  // namespace hpaudio
