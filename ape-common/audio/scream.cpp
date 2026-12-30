// Our SCREAM (see scream.h). Function addresses are the original's (EBOOT, hp-decomp's Ghidra project); the
// grain numbers are the original's grain table (0xd2af1c, 52 entries; notes/AUDIO.md lists them all).
#include "scream.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <list>
#include <map>
#include <mutex>
#include <sstream>
#include <thread>

#include "xvag.h"

namespace scream {

namespace {

inline uint16_t be16(const uint8_t* p) { return uint16_t(p[0] << 8 | p[1]); }
inline uint32_t be32(const uint8_t* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }
inline uint32_t le32(const uint8_t* p) { return uint32_t(p[3]) << 24 | uint32_t(p[2]) << 16 | uint32_t(p[1]) << 8 | p[0]; }
inline float bef(const uint8_t* p) {
    const uint32_t v = be32(p);
    float f;
    std::memcpy(&f, &v, 4);
    return f;
}
inline int mod360(int v) {
    v %= 360;
    return v < 0 ? v + 360 : v;
}
std::string lower(std::string s) {
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// ---------------------------------------------------------------- banks (klBS v5 / v8 inside SBXF)
struct Bank {
    BankHandle handle = 0;
    std::string name;
    Bytes data;
    size_t k = 0, kEnd = 0;  // klBS
    uint32_t version = 0, flags = 0;
    int nSounds = 0;
    size_t soundTable = 0, grainTable = 0, grainData = 0, nameBlock = 0;
    size_t block1 = 0, block1Size = 0;
    std::vector<std::string> names;
    std::map<uint32_t, std::shared_ptr<const Bytes>> mpegSamples;  // type-2 samples (MP3 frames), by offset

    const uint8_t* Sound(int i) const { return &data[k + soundTable + 12 * size_t(i)]; }
    int GrainCount(int i) const { return Sound(i)[4]; }
    const uint8_t* Grain(int i, int g) const {
        const size_t a = k + grainTable + be32(Sound(i) + 8) + 8 * size_t(g);
        return a + 8 <= kEnd ? &data[a] : nullptr;
    }
    // grain data at a grain's u24 (nullptr when outside the definitions)
    const uint8_t* GrainData(const uint8_t* grain, size_t need) const {
        const size_t a = k + grainData + (be32(grain) & 0xFFFFFF);
        return a + need <= kEnd ? &data[a] : nullptr;
    }
    int FindSound(const std::string& n) const {
        const std::string l = lower(n);
        for (int i = 0; i < nSounds; ++i)
            if (lower(names[size_t(i)]) == l) return i;
        return -1;
    }
};

bool ParseBank(Bank& b, std::string& err) {
    const Bytes& d = b.data;
    if (d.size() < 0x40 || std::memcmp(d.data(), "SBXF", 4) != 0) return err = "no SBXF", false;
    size_t o = 8, sbxd = 0, sbxdSize = 0;
    const size_t end = std::min(d.size(), size_t(4) + le32(&d[4]));
    while (o + 8 <= end) {
        const uint32_t z = le32(&d[o + 4]);
        if (std::memcmp(&d[o], "SBXD", 4) == 0) sbxd = o + 8, sbxdSize = z - 4;
        if (z < 4) break;
        o += 4 + z;
    }
    if (!sbxd || sbxd + sbxdSize > d.size() || sbxdSize < 0x20) return err = "no SBXD", false;
    const uint32_t blocks = be32(&d[sbxd + 4]);
    if (blocks < 1 || blocks > 8) return err = "bad block count", false;
    b.k = sbxd + be32(&d[sbxd + 8]);
    b.kEnd = b.k + be32(&d[sbxd + 12]);
    if (b.kEnd > sbxd + sbxdSize || b.k + 0x40 > b.kEnd || std::memcmp(&d[b.k], "klBS", 4) != 0) return err = "no klBS", false;
    if (blocks >= 2) {
        b.block1 = sbxd + be32(&d[sbxd + 16]);
        b.block1Size = be32(&d[sbxd + 20]);
        if (b.block1 + b.block1Size > d.size()) b.block1Size = b.block1 < d.size() ? d.size() - b.block1 : 0;
    }
    const uint8_t* k = &d[b.k];
    b.version = be32(k + 4), b.flags = be32(k + 8);
    b.nSounds = be16(k + 0x16);
    b.soundTable = be32(k + 0x1C), b.grainTable = be32(k + 0x20), b.grainData = be32(k + 0x34);
    if (b.k + b.soundTable + 12 * size_t(b.nSounds) > b.kEnd) return err = "sound table outside klBS", false;
    b.names.assign(size_t(b.nSounds), {});
    if (b.flags & 0x100) {
        b.nameBlock = be32(k + 0x38);
        const size_t nb = b.k + b.nameBlock;
        if (nb + 16 <= b.kEnd) {
            const size_t table = nb + be32(&d[nb + 8]), strings = nb + be32(&d[nb + 12]);
            for (int i = 0; i < b.nSounds && table + 16 * size_t(i) + 16 <= b.kEnd; ++i) {
                const uint8_t* r = &d[table + 16 * size_t(i)];
                const size_t so = strings + be32(r);
                const int16_t idx = int16_t(be16(r + 12));
                if (so < b.kEnd && idx >= 0 && idx < b.nSounds)
                    b.names[size_t(idx)] = std::string(reinterpret_cast<const char*>(&d[so]), strnlen(reinterpret_cast<const char*>(&d[so]), b.kEnd - so));
            }
        }
    }
    return true;
}

// ---------------------------------------------------------------- envelopes
// The tone's envelope: module 10 (every sample tone of the game has one) holds it as floats, the same layout
// 0x4e33e8 makes from the SPU ADSR words: attack s, attack mode (0 linear, 1 exp), decay s, decay mode, sustain
// level, sustain target, sustain s, sustain mode (0 linear, 1 / 2 exp), hold flag, release s, release mode.
struct EnvelopeDef {
    float attack = 0, decay = 0, sustainLevel = 1, sustainTarget = 1, sustainTime = 0, release = 0;
    int attackMode = 0, decayMode = 0, sustainMode = 0, releaseMode = 0;
    bool hold = true;
};
// SPU ADSR words -> the same (0x4e33e8, for a tone without module 10): times from the SPU's rate law
float SpuRateSeconds(int rate, bool decreasing) {
    if (rate >= 0x7F) return 0;  // (no change)
    const int shift = rate >> 2;
    const int step = decreasing ? 8 - (rate & 3) : 7 - (rate & 3);
    const double cycles = double(1 << std::max(0, shift - 11));
    const double inc = double(step << std::max(0, 11 - shift));
    return float(32767.0 * cycles / inc / kSampleRate);
}
EnvelopeDef EnvelopeFromAdsr(uint16_t a1, uint16_t a2) {
    EnvelopeDef e;
    e.attackMode = (a1 & 0x8000) ? 1 : 0;
    e.attack = SpuRateSeconds((a1 >> 8) & 0x7F, false);
    e.decayMode = 2;
    e.decay = SpuRateSeconds(((a1 >> 4) & 0xF) << 2, true);
    e.sustainLevel = float((a1 & 0xF) + 1) / 16.0f;
    const int srate = (a2 >> 6) & 0x7F;
    const bool sdec = (a2 & 0x4000) != 0;
    e.sustainMode = (a2 & 0x8000) ? 2 : 0;
    e.sustainTime = srate >= 0x7F ? 0 : SpuRateSeconds(srate, sdec);
    e.sustainTarget = srate >= 0x7F ? e.sustainLevel : (sdec ? 0.0f : 1.0f);
    e.hold = !sdec;
    e.releaseMode = (a2 & 0x20) ? 2 : 0;
    e.release = SpuRateSeconds((a2 & 0x1F) << 2, true);
    return e;
}

struct Envelope {
    enum Phase { Attack, Decay, Sustain, Release, Done } phase = Attack;
    EnvelopeDef def;
    float level = 0, releaseFrom = 0, t = 0;
    float decayStep = 1, sustainStep = 1, releaseStep = 1;   // the exponential modes: -60 dB in the phase's time
    void Start(const EnvelopeDef& d) {
        constexpr float dt = 1.0f / kSampleRate;
        def = d, phase = Attack, level = 0, t = 0;
        if (def.decayMode && def.decay > 0) decayStep = std::pow(0.001f, dt / def.decay);
        if (def.sustainMode && def.sustainTime > 0) sustainStep = std::pow(0.001f, dt / def.sustainTime);
        if (def.releaseMode && def.release > 0) releaseStep = std::pow(0.001f, dt / def.release);
        if (def.attack <= 0) level = 1, phase = Decay;
    }
    void KeyOff() {
        if (phase == Done || phase == Release) return;
        phase = Release, releaseFrom = level, t = 0;
    }
    // Step() leaves the level as it is until KeyOff
    bool Steady() const { return phase == Sustain && !(def.sustainTime > 0 && level != def.sustainTarget) && (def.hold || level > 1e-5f); }
    // one output sample
    float Step() {
        constexpr float dt = 1.0f / kSampleRate;
        switch (phase) {
        case Attack:
            if (def.attackMode == 1) {  // the SPU's "exponential" attack: a quarter as fast above 0.75
                const float r = 1.75f / def.attack;
                level += (level < 0.75f ? r : r * 0.25f) * dt;
            } else
                level += dt / def.attack;
            if (level >= 1) level = 1, phase = Decay, t = 0;
            break;
        case Decay:
            if (def.decay <= 0 || level <= def.sustainLevel) {
                level = std::min(level, def.sustainLevel), phase = Sustain, t = 0;
                break;
            }
            if (def.decayMode) level *= decayStep;
            else level -= dt / def.decay;
            if (level <= def.sustainLevel) level = def.sustainLevel, phase = Sustain, t = 0;
            break;
        case Sustain:
            if (def.sustainTime > 0 && level != def.sustainTarget) {
                if (def.sustainTarget < level) {
                    if (def.sustainMode) level *= sustainStep;
                    else level -= dt / def.sustainTime;
                    if (level <= def.sustainTarget + 1e-5f) level = def.sustainTarget;
                } else {
                    level += dt / def.sustainTime;
                    if (level >= def.sustainTarget) level = def.sustainTarget;
                }
            }
            if (!def.hold && level <= 1e-5f) level = 0, phase = Done;
            break;
        case Release:
            if (def.release <= 0) level = 0;
            else if (def.releaseMode) level *= releaseStep;
            else level -= dt / def.release;
            if (level <= 1e-5f) level = 0, phase = Done;
            break;
        case Done: level = 0; break;
        }
        return level;
    }
};

// ---------------------------------------------------------------- handlers (block sounds 0x24c bytes, streams)
struct Lfo {  // 0x4eaafc / 0x4ea720: 4 per handler (+0x5c + n * 0x30)
    uint8_t target = 0, targetParam = 0, wave = 0;
    uint16_t flags = 0;
    int depth = 0, depthBase = 0;
    uint32_t phase = 0, rate = 0, rateBase = 0;
    int duty = 0;  // the square wave's switch point (+0x74)
    int randValue = 0, randState = 0;
    int Value(uint32_t (*rnd)()) {  // 0x4ea4b8..0x4ea60c: 0 none, 1 sine, 2 square, 3 triangle, 4 saw, 5 random
        const int s = int(phase >> 16) & 0x7FF;
        switch (wave) {
        case 1: return int(std::lround(std::sin(s * 3.14159265358979323846 / 1024.0) * 32767.0));
        case 2: return s < duty ? 0x7FFF : -0x7FFF;
        case 3:
            if (s < 0x200) return (s * 0x7FFF) / 0x200;
            if (s < 0x600) return 0x7FFF - ((s - 0x200) * 0xFFFE) / 0x400;
            return ((s - 0x600) * 0x7FFF) / 0x200 - 0x7FFF;
        case 4: return s < 0x400 ? (s * 0x7FFF) / 0x3FF : ((s - 0x400) * 0x7FFF) / 0x400 - 0x7FFF;
        case 5:
            if (s >= 0x400 && randState == 1) randState = 0, randValue = int(rnd() % 32768) * 2 - 0x7FFE;
            else if (s < 0x400 && randState == 0) randState = 1, randValue = int(rnd() % 32768) * ((rnd() % 2) ? -1 : 1);
            return randValue;
        default: return 0;
        }
    }
};

// (asyncStreams) a stream file the loader thread reads and opens; `done` hands it to the mixer (AdoptStreams)
struct PendingStream {
    std::string path;
    std::shared_ptr<const Bytes> file;
    std::unique_ptr<PcmSource> source;
    std::string error;
    std::atomic<bool> done{false};
};

struct Voice;
struct Handler {
    bool used = false;
    uint32_t serial = 0;
    int type = 5;                   // 5 block sound, 4 stream
    uint32_t flags = 0;             // +4: 0x2 paused, 0x10 a tone this tick, 0x20 stopping, 0x40 loop pass this tick
    Bank* bank = nullptr;
    int sound = -1, soundOrig = -1;
    int group = 0;
    float vol = 1, appVol = 1, lfoVol = 1;  // +0x11c sound / start volume, +0x120 SndPlayParams, the LFO's
    int soundPan = 0, appPan = 0, lfoPan = 0, spread = 0;
    bool spreadSet = false;
    int pitchMod = 0, lfoPitch = 0;  // +0x144, +0x148
    float bend = 0, grainBend = 0, lfoBend = 0;  // +0x154, +0x158, +0x15c
    std::array<int8_t, 4> regs{};   // +0x164
    uint32_t user = 0;
    float lowpassHz = 23999, lowpassQ = 0.1f, reverbSend = 0, effectGain = 1;
    bool lowpassSet = false;        // the game's filter slot 1 given (kLowpass: the distance / occlusion LPF)
    int16_t nextGrain = 0, countdown = 0;
    bool skip = false;
    int16_t toPlay = 0, toSkip = 0;
    uint16_t stopFlags = 0;         // +0x23e: 1 an on-stop marker was passed
    std::array<Lfo, 4> lfos{};
    Handler* parent = nullptr;
    std::vector<Handler*> children;
    uint64_t startTick = 0;
    float timeCarry = 0;
    Handler* lastStream = nullptr;  // +0x248: the stream a queued one follows
    SoundHandle Handle(int slot) const { return 0x80000000u | uint32_t(type) << 24 | uint32_t(slot) << 16 | (serial & 0xFFFF); }
};

struct Voice {
    bool used = false;
    Handler* owner = nullptr;
    int8_t priority = 0, effPriority = 0;
    int group = 0;
    uint64_t start = 0;
    float toneVol = 1, prioScale = 0;
    int pan = 0;  // degrees or kPanSpeaker*
    int bendUp = 0, bendDown = 0;  // 1536ths
    double baseRate = 48000;
    bool paused = false;
    // VAG sample
    const uint8_t* adpcm = nullptr;
    size_t adpcmFrames = 0, frame = 0;
    long loopFrame = -1;
    int h1 = 0, h2 = 0;
    std::array<int16_t, 28> dec{};
    int decPos = 28;
    bool sourceEnd = false;
    // stream
    std::unique_ptr<PcmSource> stream;
    std::shared_ptr<struct PendingStream> pending;   // (asyncStreams) its file still loading: not mixed yet
    int loopsLeft = 0;          // stream repeats (-1 forever)
    bool waiting = false;       // queued after another stream (that voice's `chained`)
    Voice* chained = nullptr;
    std::vector<int16_t> sbuf;
    size_t spos = 0, sframes = 0;
    uint64_t streamPlayed = 0;
    int channels = 1;
    // multitrack streams (stream module 9 at the start, grain 50 later): the channels are stereo layers, each at a
    // volume from a fixed value or one of the sound's local registers (the multistate music's layers)
    bool multitrack = false;
    std::array<float, 8> chanSrc{}, chanScale{};   // source (< 0: local register -n, 0..127), divisor / scale
    std::array<float, 8> chanGain{}, chanTarget{};
    // resampler: the current and next source frame
    double frac = 0;
    std::array<std::array<float, 8>, 4> win{};  // the resampler's 4 source frames (previous, current, next, after)
    int tail = 0;                               // frames past the source's end (zeros fed)
    bool primed = false;
    Envelope env;
    float gainL = 0, gainR = 0, targetL = 0, targetR = 0;
    // the tone's / stream's own filter stages (record module 1, FUN_006f2cbc): slots 0..4 of the voice's
    // biquad cascade, each with its state per channel; filtMask the slots set, filtOn those run this tick
    // (UpdateVoice: the speaker group's slots 2 / 3 run in its own chain). The game's slot 1 (kLowpass)
    // overwrites the record's, as FUN_006ed608 does; gameHz / gameQ the parameters filt[1] was set from
    struct Biquad { float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0; };
    std::array<Biquad, 5> filt{};
    float filtZ[5][2][2]{};
    uint8_t filtMask = 0, filtOn = 0;
    float gameHz = -1, gameQ = -1;
    float spk[2][2][2]{};   // the speaker effect's two biquads' states per channel
    float spkEnv = 0;       // its compressor's envelope
    float send = 0;
    float pitchMod = 0;  // this tick's pitch modifier (1536 an octave)
};

uint32_t s_rand = 0x2545F491u;
uint32_t Rand() {  // (FUN_004ec1d4: the engine's own generator; ours is an LCG)
    s_rand = s_rand * 1103515245u + 12345u;
    return (s_rand >> 1) & 0x7FFFFFFF;
}

struct Engine {
    Config cfg;
    std::recursive_mutex mu;
    std::map<BankHandle, std::unique_ptr<Bank>> banks;
    BankHandle nextBank = 1;
    std::array<Handler, kHandlers> handlers{};
    std::vector<int> order;  // handler slots in start order (0x4ecf80 appends to the list)
    std::array<Voice, kVoices> voices{};
    std::vector<std::unique_ptr<Voice>> streamVoices;
    std::array<int8_t, kGlobalRegs> globalRegs{};
    std::array<float, kGroups> groupVol{}, groupScale{};
    std::array<bool, kGroups> groupPaused{};
    struct External {   // (PlayExternal)
        uint32_t id = 0;
        std::shared_ptr<PcmSource> source;
        float volume = 1;
        double phase = 0;              // (resampling: the position between `last` and `next`)
        float last[2]{}, next[2]{};
        bool primed = false;
    };
    std::vector<External> externals;
    uint32_t nextExternal = 1;
    float master = 1;
    uint64_t tick = 0;
    int tickPhase = 0;
    uint32_t serial = 0;
    int loopGuard = 0;  // DAT_01005398: at most 8 jumps per tick
    struct DuckSlot {
        bool used = false, releasing = false;
        Ducker d;
        float level = 1;
    };
    std::array<DuckSlot, 32> duckers{};
    std::array<float, kGroups> duck{};
    HevagTable hevag;
    std::array<std::string, 16> roots{"Audio", "Audio/Stream/Music", "Audio/Stream/VO/English"};
    std::map<std::string, std::shared_ptr<const Bytes>> fileCache;
    std::deque<std::string> fileOrder;
    // (asyncStreams) the loader thread and its queue (its own lock: never the engine's)
    std::thread loader;
    std::mutex loadMu;
    std::condition_variable loadCv;
    std::deque<std::shared_ptr<struct PendingStream>> loadQueue;
    bool loadStop = false;
    // reverb (our own; the original's Boomrang reverb presets are in Audio/Sly4.bus)
    float reverbWet = 0, reverbRoom = 0.5f;
    struct Comb {
        std::vector<float> buf;
        size_t i = 0;
        float store = 0;
    };
    std::array<std::array<Comb, 4>, 2> combs;
    std::array<std::array<Comb, 2>, 2> allpasses;
    // the zone's buss preset (SetReverbPreset): a band-limited input, a tapped early-reflection line and an 8-line
    // feedback delay network whose loop gain gives the preset's reverb time and whose loop low-pass its absorption
    SpeakerEffect speaker;
    struct Biquad { float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0; } spkLp, spkHp;
    float spkAtt = 0, spkRel = 0, spkMakeUp = 1, spkPass = 0;
    bool presetOn = false;
    ReverbPreset preset;
    struct Brb {
        std::vector<float> pre;              // the input delay line (reflections and the late part's start)
        size_t prePos = 0;
        float hpState = 0, hpPrev = 0, lpState = 0, erLp[2]{};
        std::array<std::vector<float>, 8> line;
        std::array<size_t, 8> pos{};
        std::array<float, 8> damp{}, gain{};
        std::array<std::vector<float>, 4> ap;  // input diffusers
        std::array<size_t, 4> apPos{};
        float hpCoef = 0, lpCoef = 1, erLpCoef = 1, dampCoef = 0, apCoef = 0;
        float erGain = 0, lateGain = 0, wet = 0;
        std::array<int, 8> erTap{};
        std::array<float, 8> erTapGain{};
        int lateTap = 0;
    } brb;
    bool init = false;
};
Engine* E = nullptr;

void Log(const std::string& s) {
    if (E && E->cfg.log) E->cfg.log("t" + std::to_string(E->tick) + " " + s);
}
// (a line for every sound: only where the log was asked for)
bool LogSounds() { return E && E->cfg.log && E->cfg.logSounds; }

Handler* FromHandle(SoundHandle h) {
    if (!E || !(h & 0x80000000u)) return nullptr;
    const int slot = int((h >> 16) & 0xFF);
    Handler& r = E->handlers[size_t(slot)];
    if (!r.used || (r.serial & 0xFFFF) != (h & 0xFFFF) || uint32_t(r.type) != ((h >> 24) & 0x1F)) return nullptr;
    return &r;
}
int SlotOf(const Handler* h) { return int(h - E->handlers.data()); }
SoundHandle HandleOf(const Handler* h) { return h->Handle(SlotOf(h)); }

int8_t ReadRegForValue(Handler& h, int8_t v, int randMod) {
    // tone / child volume and pan: -1..-4 local registers, -5 (or below -69) random, -6..-69 global registers
    if (v >= 0) return v;
    const int n = -v;
    if (n < 5) return h.regs[size_t(n - 1)];
    if (n == 5 || n > 0x45) return int8_t(int(Rand() % uint32_t(randMod)));
    return E->globalRegs[size_t(n - 6)];
}
int8_t& RegRef(Handler& h, int8_t r) {  // register grains: >= 0 local, < 0 global -r
    static int8_t dummy;
    if (r >= 0) return r < 4 ? h.regs[size_t(r)] : dummy;
    const int n = -int(r);
    return n <= kGlobalRegs ? E->globalRegs[size_t(n - 1)] : dummy;
}

bool HasVoices(const Handler& h) {
    for (const Voice& v : E->voices)
        if (v.used && v.owner == &h) return true;
    for (const auto& v : E->streamVoices)
        if (v && v->used && v->owner == &h) return true;
    return false;
}

void FreeVoice(Voice& v) {
    for (auto& o : E->streamVoices)  // a stream queued after this one: now after the one before it
        if (o && o->chained == &v) o->chained = v.chained;
    if (v.chained && !std::any_of(E->streamVoices.begin(), E->streamVoices.end(), [&](const std::unique_ptr<Voice>& o) { return o && o->chained == v.chained; }))
        v.chained->waiting = false;
    v.chained = nullptr;
    v.used = false;
    v.owner = nullptr;
    v.stream.reset();
    v.pending.reset();
    v.sbuf.clear();
}

void KeyOffVoices(Handler& h) {  // 0x4f1608
    for (Voice& v : E->voices)
        if (v.used && v.owner == &h) v.env.KeyOff();
    for (auto& v : E->streamVoices)
        if (v && v->used && v->owner == &h) {
            if (v->waiting || v->pending) FreeVoice(*v);   // (not started yet: nothing to release)
            else v->env.KeyOff();
        }
}
void KillVoices(Handler& h) {  // 0x4f1f8c
    for (Voice& v : E->voices)
        if (v.used && v.owner == &h) FreeVoice(v);
    for (auto& v : E->streamVoices)
        if (v && v->used && v->owner == &h) FreeVoice(*v);
}

void FreeHandler(Handler& h);
void StopHandler(Handler& h, bool immediate);

Handler* NewHandler(int type) {  // 0x4ecb60
    for (size_t i = 0; i < E->handlers.size(); ++i) {
        Handler& h = E->handlers[i];
        if (h.used) continue;
        h = Handler{};
        h.used = true;
        h.type = type;
        h.serial = ++E->serial;
        if ((h.serial & 0xFFFF) == 0) h.serial = ++E->serial;
        h.startTick = E->tick;
        E->order.push_back(int(i));
        return &h;
    }
    return nullptr;
}

void Unlink(Handler& h) {
    if (h.parent) {
        auto& c = h.parent->children;
        c.erase(std::remove(c.begin(), c.end(), &h), c.end());
        h.parent = nullptr;
    }
}

void FreeHandler(Handler& h) {
    for (Handler* c : std::vector<Handler*>(h.children)) {
        c->parent = nullptr;
        StopHandler(*c, true);
    }
    h.children.clear();
    KillVoices(h);
    Unlink(h);
    const int slot = SlotOf(&h);
    E->order.erase(std::remove(E->order.begin(), E->order.end(), slot), E->order.end());
    h.used = false;
}

// ---------------------------------------------------------------- voices
float GroupGain(int g) { return E->groupVol[size_t(g & 31)] * E->duck[size_t(g & 31)]; }

// 0x4f0900: a free voice, else the lowest (effective) priority voice no higher than ours, the oldest of equals;
// never one of our own sound's voices. Effective priority: quiet voices lose some (tone flags bits 1-2 scale).
int AllocVoice(Handler& h, int8_t priority, float vol, float prioScale) {
    int8_t eff = priority;
    if (priority < 0x7E && prioScale != 0) {
        const float f = vol * GroupGain(h.group) * h.vol * h.appVol;
        if (f < 0.9f) eff = int8_t(priority - int8_t(int(float(priority) * ((0.9f - f / 0.9f) * prioScale))));
    }
    int best = -1;
    for (int i = 0; i < kVoices; ++i)
        if (!E->voices[size_t(i)].used) {
            best = i;
            break;
        }
    if (best < 0) {
        for (int i = 0; i < kVoices; ++i) {
            const Voice& v = E->voices[size_t(i)];
            if (v.owner == &h || v.start == E->tick) continue;
            if (best < 0) {
                if (v.effPriority <= eff) best = i;
            } else {
                const Voice& b = E->voices[size_t(best)];
                if (v.effPriority < b.effPriority || (v.effPriority == b.effPriority && v.start < b.start)) best = i;
            }
        }
        if (best < 0) return -1;
        if (LogSounds()) Log("steal voice " + std::to_string(best));
        FreeVoice(E->voices[size_t(best)]);
    }
    Voice& v = E->voices[size_t(best)];
    v = Voice{};
    v.used = true;
    v.owner = &h;
    v.priority = priority, v.effPriority = eff;
    v.group = h.group;
    v.start = E->tick;
    v.toneVol = vol;
    v.prioScale = prioScale;
    return best;
}

// tone modules (flag 0x100): (u32 id, u32 size) records after the tone's floats, id 0 ends
const uint8_t* FindModule(const uint8_t* tone, const uint8_t* limit, uint32_t id) {
    const uint16_t fl = be16(tone + 0xE);
    if (!(fl & 0x100)) return nullptr;
    int o = (fl & 0x4000) ? 0x24 : 0x20;
    if (!(fl & 0x8000)) o -= 8;
    const uint8_t* p = tone + o;
    for (int guard = 0; guard < 16 && p + 8 <= limit; ++guard) {
        const uint32_t mid = be32(p), sz = be32(p + 4);
        if (mid == 0 || sz < 8 || p + sz > limit) return nullptr;
        if (mid == id) return p;
        p += sz;
    }
    return nullptr;
}

EnvelopeDef ToneEnvelope(const uint8_t* tone, const uint8_t* limit) {
    if (const uint8_t* m = FindModule(tone, limit, 10); m && be32(m + 4) >= 8 + 44) {
        const uint8_t* f = m + 8;
        EnvelopeDef e;
        e.attack = bef(f), e.attackMode = int(be32(f + 4));
        e.decay = bef(f + 8), e.decayMode = int(be32(f + 12));
        e.sustainLevel = bef(f + 16), e.sustainTarget = bef(f + 20), e.sustainTime = bef(f + 24), e.sustainMode = int(be32(f + 28));
        e.hold = be32(f + 32) != 0;
        e.release = bef(f + 36), e.releaseMode = int(be32(f + 40));
        auto fix = [](float& v) {
            if (!std::isfinite(v) || v < 0) v = 0;
        };
        fix(e.attack), fix(e.decay), fix(e.sustainTime), fix(e.release);
        e.sustainLevel = std::clamp(std::isfinite(e.sustainLevel) ? e.sustainLevel : 1.0f, 0.0f, 1.0f);
        e.sustainTarget = std::clamp(std::isfinite(e.sustainTarget) ? e.sustainTarget : e.sustainLevel, 0.0f, 1.0f);
        return e;
    }
    return EnvelopeFromAdsr(be16(tone + 0xA), be16(tone + 0xC));
}

// 0x4e306c: the tone's pan
int TonePan(Handler& h, const uint8_t* tone) {
    if (be16(tone + 0xE) & 0x400) return kPanSpeakerFirst + 4;  // 0x80000005
    const int16_t p = int16_t(be16(tone + 4));
    if (p <= -20000 && p >= -20007) return kPanSpeakerFirst + (-20000 - p);  // -20000 -> 0x80000001 ...
    int v = p;
    if (p < 0) {
        const int n = -p;
        if (n < 5) v = h.regs[size_t(n - 1)] * 360 / 127;
        else if (n == 5 || n > 0x45) v = int(Rand() % 360);
        else v = E->globalRegs[size_t(n - 6)] * 360 / 127;
    }
    return mod360(v);
}

// the SCREAM pitch (0x4e3d50's print): note / fine around 60 -> Hz
double ToneRate(int8_t noteByte, int8_t fineByte) {
    static const auto semi = [] {
        std::array<int, 12> t{};
        for (int i = 0; i < 12; ++i) t[size_t(i)] = int(std::floor(32768.0 * std::pow(2.0, i / 12.0)));
        return t;
    }();
    static const auto fine = [] {
        std::array<int, 128> t{};
        for (int i = 0; i < 128; ++i) t[size_t(i)] = int(std::floor(32768.0 * std::pow(2.0, i / 1536.0)));
        return t;
    }();
    const int note = noteByte < 0 ? -int(noteByte) : int(noteByte);
    int f = int(fineByte) - 0x7F, base = 0x3C;
    while (f < 0) f += 0x7F, --base;
    const int n = base - note;
    int mul, p;
    if (n < 0) {
        int oct = -(n / 12), rem = n % 12;
        if (rem) ++oct, rem += 12;
        mul = semi[size_t(rem)], p = 0x1000 >> std::min(oct, 31);
    } else
        mul = semi[size_t(n % 12)], p = 0x1000 << std::min(n / 12, 16);
    const int pitch = ((p * mul >> 15) * fine[size_t(f & 0x7F)]) >> 15;
    return double(pitch) * 69450.0 / 65536.0 / 4096.0 * 48000.0;
}

// a filter stage's coefficients: Boomrang's _flt_biquad_rbj_setup (the voice plugin pack's SPU code, Sly 4
// EBOOT; the disassembly of the aux pack's copy 0xad40). The RBJ cookbook forms, w = 2 pi f / 48000 clamped to
// 0.003..2.9416; 1 low-pass, 2 high-pass, 3 all-pass (alpha = sin w / 2Q); 4 band-pass (0 dB peak), 5 notch,
// 6 peaking (alpha = sin w sinh(ln2 / 2 * bw * w / sin w), bw = the octaves); 7 low shelf, 8 high shelf (the slope S);
// A = sqrt(gain), the gain linear. false: type 0 (off) or an unknown type
bool FilterCoefs(uint32_t type, float gain, float hz, float q, Voice::Biquad& out) {
    if (type < 1 || type > 8) return false;
    const double w = std::clamp(2.0 * 3.14159265358979323846 * double(hz) / kSampleRate, 0.0030, 2.9416);
    const double sw = std::sin(w), cw = std::cos(w);
    double b0, b1, b2, a0, a1, a2;
    if (type <= 3) {
        const double alpha = sw / (2.0 * double(q));
        a0 = 1 + alpha, a1 = -2 * cw, a2 = 1 - alpha;
        if (type == 1) b1 = 1 - cw, b0 = b2 = b1 / 2;
        else if (type == 2) b1 = -(1 + cw), b0 = b2 = (1 + cw) / 2;
        else b0 = 1 - alpha, b1 = -2 * cw, b2 = 1 + alpha;
    } else if (type <= 6) {
        const double alpha = sw * std::sinh(0.34657359 * double(q) * w / (sw != 0 ? sw : 1.0e-9));
        const double A = std::sqrt(std::max(0.0, double(gain)));
        a1 = -2 * cw;
        if (type == 4) b0 = alpha, b1 = 0, b2 = -alpha, a0 = 1 + alpha, a2 = 1 - alpha;
        else if (type == 5) b0 = 1, b1 = -2 * cw, b2 = 1, a0 = 1 + alpha, a2 = 1 - alpha;
        else {
            const double aA = alpha * A, adA = A > 0 ? alpha / A : alpha * 1e9;
            b0 = 1 + aA, b1 = -2 * cw, b2 = 1 - aA, a0 = 1 + adA, a2 = 1 - adA;
        }
    } else {
        const double A = std::sqrt(std::max(0.0, double(gain)));
        const double r = 2 * std::sqrt(A) * (sw / 2) * std::sqrt(std::max(0.0, (A + 1 / std::max(A, 1e-9)) * (1 / double(q) - 1) + 2));
        const double ap = A + 1, am = A - 1;
        if (type == 7) {
            b0 = A * (ap - am * cw + r), b1 = 2 * A * (am - ap * cw), b2 = A * (ap - am * cw - r);
            a0 = ap + am * cw + r, a1 = -2 * (am + ap * cw), a2 = ap + am * cw - r;
        } else {
            b0 = A * (ap + am * cw + r), b1 = -2 * A * (am + ap * cw), b2 = A * (ap + am * cw - r);
            a0 = ap - am * cw + r, a1 = 2 * (am - ap * cw), a2 = ap - am * cw - r;
        }
    }
    if (a0 == 0 || !std::isfinite(a0)) return false;
    out.b0 = float(b0 / a0), out.b1 = float(b1 / a0), out.b2 = float(b2 / a0), out.a1 = float(a1 / a0), out.a2 = float(a2 / a0);
    return std::isfinite(out.b0) && std::isfinite(out.b1) && std::isfinite(out.b2) && std::isfinite(out.a1) && std::isfinite(out.a2);
}

// the record's filter modules (id 1, 0x1c bytes: +0xa u16 the slot 0..4, +0xc the frequency, +0x10 Q / octaves /
// slope, +0x14 the gain, +0x18 the type) onto the voice: FUN_006f2cbc at the tone's start (FUN_006dc4d8 -> 0x6e9580)
// passes them as {type, gain, frequency, Q} to FUN_006ed608, which takes Q 0 as 1.92e-8 (0x6ed600). The modules
// start at `modules` (after the record's floats); the game's own filter parameters replace a slot (UpdateVoice).
// E.g. the Paris window lines behind glass (VO_PA_PRO_GP_SLYWINDOW_PARADOX: a 600 Hz low-pass, Q 5.76), Bentley's
// shrunken voice (a 6 kHz high-pass), the far gunshots (band-passes), the VO lifts (a low shelf at 23999 Hz).
void ApplyFilterModules(Voice& v, const uint8_t* modules, const uint8_t* limit) {
    for (int guard = 0; guard < 16 && modules + 8 <= limit; ++guard) {
        const uint32_t mid = be32(modules), sz = be32(modules + 4);
        if (mid == 0 || sz < 8 || modules + sz > limit) break;
        if (mid == 1 && sz >= 0x1c) {
            const unsigned slot = be16(modules + 0xA);
            float q = bef(modules + 0x10);
            if (q == 0.0f) q = 1.92e-8f;
            if (slot < 5 && FilterCoefs(be32(modules + 0x18), bef(modules + 0x14), bef(modules + 0xC), q, v.filt[slot]))
                v.filtMask = uint8_t(v.filtMask | 1u << slot);
        }
        modules += sz;
    }
}

// grain 1 / 9 (0x4e3d50): start a sample tone
int StartTone(Handler& h, const uint8_t* grain) {
    if (h.flags & 0x20) return 0;
    const uint8_t* t = h.bank->GrainData(grain, 0x18);
    if (!t) return 0;
    const uint8_t* limit = h.bank->data.data() + h.bank->kEnd;
    const uint16_t fl = be16(t + 0xE);
    const bool hasLoopPoint = (fl & 0x40) != 0;
    const bool loopWholeSample = (fl & 0x2000) != 0;
    int8_t vb = ReadRegForValue(h, int8_t(t[1]), 128);
    const float vol = std::clamp(float(vb), 0.0f, 127.0f) / 127.0f;
    const int pan = TonePan(h, t);
    const int bits = (fl >> 1) & 3;
    const float prioScale = bits == 1 ? 0.2f : bits == 2 ? 0.5f : bits == 3 ? 1.0f : 0.0f;
    const uint32_t so = be32(t + 0x10), ss = be32(t + 0x14);
    if (h.bank->block1Size < 32 || so >= h.bank->block1Size) {
        Log("tone sample outside block 1 (" + h.bank->name + ")");
        return 0;
    }
    const uint8_t* s = h.bank->data.data() + h.bank->block1 + so;
    const size_t avail = std::min<size_t>(ss, h.bank->block1Size - so);
    // StartTone (Sly 4 FUN_006dc4d8) reads the type word when flag 0x800 is set.
    // Without the type word, flag 0x1000 selects legacy MPEG when flag 0x80 is clear.
    const bool hasTypeHeader = (fl & 0x800) != 0;
    if (hasTypeHeader && avail < 4) return 0;
    const uint32_t stype = hasTypeHeader ? be32(s) : (fl & 0x80) ? 1 : (fl & 0x1000) ? 2 : 0;
    std::unique_ptr<PcmSource> mpeg;
    if (stype == 2 || stype == 3) {
        // Tones marked MPEG by their flags carry the codec header directly.
        // The explicitly typed form has an extra type and offset word before it.
        constexpr size_t kMpegHeaderSize = 0x80;
        constexpr size_t kSampleCountOffset = 0x24;
        const size_t prefix = hasTypeHeader ? 8 : 0;
        const size_t dataOffset = prefix + kMpegHeaderSize;
        if (avail < dataOffset + 4) return 0;
        auto& cached = h.bank->mpegSamples[so];
        if (!cached) cached = std::make_shared<const Bytes>(s + dataOffset, s + avail);
        std::string err;
        mpeg = OpenMpegFrames(cached, be32(s + prefix + kSampleCountOffset), &err);
        if (!mpeg) {
            Log("tone sample (MPEG): " + err);
            return 0;
        }
    } else if (stype > 3) {
        Log("tone sample type " + std::to_string(stype) + " (none in this game's banks)");
        return 0;
    }
    const int vi = AllocVoice(h, int8_t(t[0]), vol, prioScale);
    if (vi < 0) return 0;
    Voice& v = E->voices[size_t(vi)];
    v.pan = pan;
    v.bendUp = t[8] * 128, v.bendDown = t[9] * 128;
    if (fl & 0x100) ApplyFilterModules(v, t + ((fl & 0x4000) ? 0x24 : 0x20) - ((fl & 0x8000) ? 0 : 8), limit);
    v.baseRate = ToneRate(int8_t(t[2]), int8_t(t[3]));
    if (mpeg) {
        v.channels = std::min(8, mpeg->Channels());
        if (hasTypeHeader) v.baseRate = double(mpeg->Rate()) * v.baseRate / ToneRate(-60, 0);
        v.loopsLeft = hasLoopPoint || loopWholeSample ? -1 : 0;
        v.stream = std::move(mpeg);
        v.env.Start(ToneEnvelope(t, limit));
        h.flags |= 0x10;
        if (LogSounds()) Log("tone " + h.bank->name + ":" + h.bank->names[size_t(h.sound)] + " (MPEG) voice " + std::to_string(vi));
        return 0;
    }
    // VAG data: a 16-byte header (u32 type 0 ...), then the frames from a silent one; flag 1 ends, 2 loops
    v.adpcm = s + 16;
    v.adpcmFrames = avail > 16 ? (avail - 16) / 16 : 0;
    v.loopFrame = -1;
    if (hasLoopPoint) {  // the loop start from the trailer (ffffffff, samples), else the 6 flag
        for (size_t f = 0; f < v.adpcmFrames; ++f)
            if (v.adpcm[f * 16 + 1] & 1) {
                if (f + 1 < v.adpcmFrames && be32(v.adpcm + (f + 1) * 16) == 0xFFFFFFFFu) {
                    const uint32_t ls = be32(v.adpcm + (f + 1) * 16 + 4);
                    v.loopFrame = long(ls * 4 / 7 / 16);
                }
                break;
            }
        if (v.loopFrame < 0)
            for (size_t f = 0; f < v.adpcmFrames; ++f)
                if ((v.adpcm[f * 16 + 1] & 6) == 6) {
                    v.loopFrame = long(f);
                    break;
                }
        if (v.loopFrame < 0) v.loopFrame = 0;
    } else if (loopWholeSample) {
        v.loopFrame = 0;
    }
    v.env.Start(ToneEnvelope(t, limit));
    h.flags |= 0x10;
    if (LogSounds()) {
        char b[200];
        std::snprintf(b, sizeof b, "tone %s:%s voice %d vol %.3f pan %d rate %.0f prio %d loop %ld", h.bank->name.c_str(),
                      h.bank->names[size_t(h.sound)].c_str(), vi, double(vol), pan, v.baseRate, int(t[0]), v.loopFrame);
        Log(b);
    }
    return 0;
}

// streams: the file under a registered root (0x4d9b4c; the stream record's +0x20): 0 Audio, 1 Audio/Stream/Music,
// 2 Audio/Stream/VO/<language> (SoundMgr init 0x3164e0 / 0x3169f0)
std::string StreamPath(uint32_t root, const std::string& rel) {
    std::string base = root < E->roots.size() && !E->roots[root].empty() ? E->roots[root] : E->roots[0];
    std::string path = base + "/" + rel;
    for (size_t i; (i = path.find("//")) != std::string::npos;) path.erase(i, 1);
    return path;
}

void CacheStreamFile(const std::string& path, std::shared_ptr<const Bytes> file);

std::unique_ptr<PcmSource> OpenStream(uint32_t root, const std::string& rel, std::string& error) {
    const std::string path = StreamPath(root, rel);
    const auto it = E->fileCache.find(path);
    const bool cached = it != E->fileCache.end();
    std::shared_ptr<const Bytes> file;
    if (cached) {
        file = it->second;
    } else {
        auto bytes = std::make_shared<Bytes>();
        if (!E->cfg.readFile || !E->cfg.readFile(path, *bytes)) {
            error = "file not found";
            return nullptr;
        }
        file = std::move(bytes);
    }
    auto source = OpenXvag(file, E->hevag.empty() ? nullptr : &E->hevag, &error);
    if (!source) return nullptr;
    if (cached) {
        // (the most recently used last)
        E->fileOrder.erase(std::find(E->fileOrder.begin(), E->fileOrder.end(), path));
        E->fileOrder.push_back(path);
        return source;
    }
    // Cache only a stream that can be opened, so a failed cue can retry the resource read.
    CacheStreamFile(path, std::move(file));
    return source;
}

void CacheStreamFile(const std::string& path, std::shared_ptr<const Bytes> file) {
    if (E->fileCache.count(path)) return;   // (two loads of one file: the first one's)
    E->fileCache[path] = std::move(file);
    E->fileOrder.push_back(path);
    // a few music / ambience files stay cached, up to kFileCacheBytes: the cap was 24 files, and the stream files
    // (the music, the voices) are 5-40 MB each: a session that played many kept up to ~1 GB (hp-leaks 2026-11-25:
    // +19 MB of heap per arcade <-> stage round, one new voice file each). A playing stream keeps its own reference.
    constexpr size_t kFileCacheBytes = size_t(64) << 20;
    size_t total = 0;
    for (const auto& [k, v] : E->fileCache) total += v->size();
    while (E->fileOrder.size() > 1 && (E->fileOrder.size() > 24 || total > kFileCacheBytes)) {
        const auto old = E->fileCache.find(E->fileOrder.front());
        if (old != E->fileCache.end()) total -= old->second->size(), E->fileCache.erase(old);
        E->fileOrder.pop_front();
    }
}

// (asyncStreams) the loader thread: each queued file read (cfg.readFile) and opened, outside the engine's lock; a load
// whose voice is gone already (the queue holds the last reference) is skipped
void LoaderMain(Engine* e) {
    for (;;) {
        std::shared_ptr<PendingStream> p;
        {
            std::unique_lock<std::mutex> lk(e->loadMu);
            e->loadCv.wait(lk, [e] { return e->loadStop || !e->loadQueue.empty(); });
            if (e->loadStop) return;
            p = std::move(e->loadQueue.front());
            e->loadQueue.pop_front();
        }
        if (p.use_count() > 1) {
            auto bytes = std::make_shared<Bytes>();
            if (!e->cfg.readFile || !e->cfg.readFile(p->path, *bytes)) {
                p->error = "file not found";
            } else {
                p->file = std::move(bytes);
                p->source = OpenXvag(p->file, e->hevag.empty() ? nullptr : &e->hevag, &p->error);
            }
        }
        p->done.store(true, std::memory_order_release);
    }
}

// (asyncStreams, each tick) the loaded streams' voices take their source; a failed one is dropped
void AdoptStreams() {
    for (auto& v : E->streamVoices) {
        if (!v || !v->used || !v->pending || !v->pending->done.load(std::memory_order_acquire)) continue;
        const std::shared_ptr<PendingStream> p = std::move(v->pending);
        if (!p->source) {
            Log("stream " + p->path + " failed: " + p->error);
            FreeVoice(*v);
            continue;
        }
        v->channels = std::min(8, p->source->Channels());
        v->baseRate = p->source->Rate();
        v->stream = std::move(p->source);
        CacheStreamFile(p->path, p->file);
    }
}

// grain 45 (0x4e8238 -> 0x4e7770): a stream child (type 4) with its own voice. The stream record: +0 priority, +1
// volume, +4 pan, +0xa ADSR, +0xe flags, +0x10 the path (block 1), +0x14 stream flags (2 / 4: after the sound's
// previous stream, seamlessly: an intro then its loop), +0x18 loops (-1 forever), +0x20 the root.
// a multitrack stream's channel volumes: register sources (-1..-4 the owning block sound's local registers, 0..127)
// over the divisor (grain 50: 127), fixed sources as they are times the scale (module 9: 1)
void UpdateChannelTargets(Voice& v) {
    if (!v.multitrack || !v.owner) return;
    Handler* top = v.owner->type == 4 && v.owner->parent ? v.owner->parent : v.owner;
    for (size_t c = 0; c < 8; ++c) {
        const float s = v.chanSrc[c];
        float g;
        if (s < 0) {
            const int n = int(-s + 0.5f);
            const float r = n >= 1 && n <= 4 ? float(top->regs[size_t(n - 1)]) : 0.0f;
            g = v.chanScale[c] > 1.5f ? r / v.chanScale[c] : r / 127.0f * v.chanScale[c];
        } else
            g = v.chanScale[c] > 1.5f ? s / v.chanScale[c] : s * v.chanScale[c];
        v.chanTarget[c] = std::clamp(g, 0.0f, 1.0f);
    }
}

int StartStream(Handler& h, const uint8_t* grain) {
    if (h.flags & 0x20) return 0;
    const uint8_t* t = h.bank->GrainData(grain, 0x24);
    if (!t) return 0;
    const uint8_t* limit = h.bank->data.data() + h.bank->kEnd;
    const uint16_t fl = be16(t + 0xE);
    const uint32_t so = be32(t + 0x10), sflags = be32(t + 0x14), loops = be32(t + 0x18), root = be32(t + 0x20);
    if (so >= h.bank->block1Size) return 0;
    const char* p = reinterpret_cast<const char*>(h.bank->data.data() + h.bank->block1 + so);
    const std::string path(p, strnlen(p, h.bank->block1Size - so));
    std::string err;
    std::unique_ptr<PcmSource> src;
    std::shared_ptr<PendingStream> pending;
    if (E->cfg.asyncStreams && !E->fileCache.count(StreamPath(root, path))) {
        // (the file is read on the loader thread; the voice waits for it, AdoptStreams)
        pending = std::make_shared<PendingStream>();
        pending->path = StreamPath(root, path);
    } else {
        src = OpenStream(root, path, err);
        if (!src) {
            Log("stream " + path + " failed: " + err);
            return 0;
        }
    }
    Handler* s = NewHandler(4);
    if (!s) return 0;
    s->bank = h.bank, s->sound = h.sound, s->group = h.group;
    s->vol = 1, s->parent = &h;
    h.children.push_back(s);
    auto v = std::make_unique<Voice>();
    v->used = true;
    v->owner = s;
    v->group = h.group;
    v->start = E->tick;
    v->toneVol = std::clamp(float(ReadRegForValue(h, int8_t(t[1]), 128)), 0.0f, 127.0f) / 127.0f;
    v->pan = TonePan(h, t);
    v->channels = src ? std::min(8, src->Channels()) : 1;
    v->baseRate = src ? src->Rate() : kSampleRate;
    v->loopsLeft = loops == 0xFFFFFFFFu ? -1 : int(std::min<uint32_t>(loops, 1000));
    v->stream = std::move(src);
    v->pending = pending;
    // the envelope: module 10 after the record's floats (and the 9-word block of stream flag 0x40), else the ADSR
    int mo = (fl & 0x4000) ? 0x30 : 0x2C;
    if (!(fl & 0x8000)) mo -= 8;
    if (sflags & 0x40) mo += 36;
    EnvelopeDef env = EnvelopeFromAdsr(be16(t + 0xA), be16(t + 0xC));
    if (fl & 0x100)
        for (const uint8_t* q = t + mo; q + 8 <= limit;) {
            const uint32_t mid = be32(q), sz = be32(q + 4);
            if (mid == 0 || sz < 8 || q + sz > limit) break;
            if (mid == 9 && sz >= 72) {   // per-channel volumes: 8 sources (< 0 a local register), 8 scales
                v->multitrack = true;
                for (size_t c = 0; c < 8; ++c) v->chanSrc[c] = bef(q + 8 + 4 * c), v->chanScale[c] = bef(q + 40 + 4 * c);
            }
            if (mid == 10 && sz >= 52) {
                const uint8_t* f = q + 8;
                env.attack = std::max(0.0f, bef(f)), env.attackMode = int(be32(f + 4)), env.decay = std::max(0.0f, bef(f + 8));
                env.decayMode = int(be32(f + 12)), env.sustainLevel = std::clamp(bef(f + 16), 0.0f, 1.0f);
                env.sustainTarget = std::clamp(bef(f + 20), 0.0f, 1.0f), env.sustainTime = std::max(0.0f, bef(f + 24));
                env.sustainMode = int(be32(f + 28)), env.hold = be32(f + 32) != 0, env.release = std::max(0.0f, bef(f + 36));
                env.releaseMode = int(be32(f + 40));
            }
            q += sz;
        }
    if (fl & 0x100) ApplyFilterModules(*v, t + mo, limit);
    v->env.Start(env);
    if (v->multitrack) UpdateChannelTargets(*v), v->chanGain = v->chanTarget;
    Voice* prev = nullptr;
    if ((sflags & 6) && h.lastStream)
        for (auto& o : E->streamVoices)
            if (o && o->used && o->owner == h.lastStream) prev = o.get();
    while (prev && prev->chained) prev = prev->chained;
    if (prev) v->waiting = true, prev->chained = v.get();
    h.lastStream = s;
    E->streamVoices.push_back(std::move(v));
    if (pending) {
        {
            std::lock_guard<std::mutex> lk(E->loadMu);
            E->loadQueue.push_back(pending);
        }
        E->loadCv.notify_one();
    }
    h.flags |= 0x10;
    if (LogSounds())
        Log("stream " + h.bank->name + ":" + h.bank->names[size_t(h.sound)] + " " + path + (prev ? " (queued)" : "") + " handle " +
            std::to_string(HandleOf(s)));
    return 0;
}

SoundHandle StartSound(Bank* b, int index, float vol, int group, int pan, const PlayParams* params, Handler* parent);

// grain 5 (0x4e8720): start a child sound
int StartChild(Handler& h, const uint8_t* grain) {
    if (h.flags & 0x20) return 0;
    const uint8_t* d = h.bank->GrainData(grain, 0x14);
    if (!d) return 0;
    const int8_t volByte = int8_t(be32(d));
    const int16_t panWord = int16_t(be32(d + 4));
    const uint8_t mode = d[8];
    if (h.vol == 0 && ((mode & 0xF) == 0 || (mode & 0xF) == 2)) return 0;
    Bank* bank = h.bank;
    int idx = int32_t(be32(d + 12));
    if (idx < 0) {  // by name: v < 4 a 16-char name at +0x10, else a hash at +0x10 and the name at +0x14
        const char* n = reinterpret_cast<const char*>(bank->version < 4 ? d + 0x10 : d + 0x14);
        const std::string name(n, strnlen(n, std::min<size_t>(64, size_t(bank->data.data() + bank->kEnd - reinterpret_cast<const uint8_t*>(n)))));
        idx = bank->FindSound(name);
        if (idx < 0)
            for (auto& [bh, bp] : E->banks)
                if ((idx = bp->FindSound(name)) >= 0) {
                    bank = bp.get();
                    break;
                }
        if (idx < 0) {
            Log("child sound " + name + " not found");
            return 0;
        }
    }
    if (idx >= bank->nSounds) return 0;
    const uint8_t* cs = bank->Sound(idx);
    const float childArg = std::clamp(float(ReadRegForValue(h, volByte, 128)), 0.0f, 127.0f) / 127.0f;
    const float soundVol = std::clamp(float(int8_t(cs[0])), 0.0f, 127.0f) / 127.0f;
    float vol = childArg;
    switch (mode & 0xF) {
    case 0: vol = childArg * h.vol; break;
    case 1: vol = soundVol * childArg; break;
    case 2: vol = h.vol * soundVol * childArg; break;
    default: break;
    }
    int pan = panWord;
    if (panWord < 0) {
        const int n = -panWord;
        if (n < 5) pan = h.regs[size_t(n - 1)];
        else if (n == 5 || n > 0x45) pan = int(Rand() % 360);
        else pan = E->globalRegs[size_t(n - 6)];
    }
    pan = mod360(pan);
    switch ((mode >> 4) & 7) {
    case 0: pan += h.soundPan; break;
    case 1: pan += int16_t(be16(cs + 2)); break;
    case 2: pan += h.soundPan + int16_t(be16(cs + 2)); break;
    default: break;
    }
    pan = mod360(pan);
    const int group = (mode & 0x80) ? h.group : int(int8_t(cs[1]));
    PlayParams p;
    p.mask = PlayParams::kEffect | (h.lowpassSet ? PlayParams::kLowpass : 0u);
    p.lowpassHz = h.lowpassHz, p.lowpassQ = h.lowpassQ, p.reverbSend = h.reverbSend, p.effectGain = h.effectGain;
    StartSound(bank, idx, std::clamp(vol, 0.0f, 1.0f), group, pan, &p, &h);
    return 0;
}

// grain 6 (0x4e907c): stop our children playing that sound
int StopChild(Handler& h, const uint8_t* grain) {
    const uint8_t* d = h.bank->GrainData(grain, 0x14);
    if (!d) return 0;
    int idx = int32_t(be32(d + 12));
    Bank* bank = h.bank;
    if (idx < 0) {
        const char* n = reinterpret_cast<const char*>(bank->version < 4 ? d + 0x10 : d + 0x14);
        idx = bank->FindSound(std::string(n, strnlen(n, std::min<size_t>(64, size_t(bank->data.data() + bank->kEnd - reinterpret_cast<const uint8_t*>(n))))));
        if (idx < 0) return 0;
    }
    for (Handler* c : std::vector<Handler*>(h.children))
        if (c->type == 5 && c->bank == bank && c->sound == idx) StopHandler(*c, false);
    return 0;
}

// grain 8 (0x4e71c0): this handler continues with another sound's program
int Branch(Handler& h, const uint8_t* grain) {
    const uint8_t* d = h.bank->GrainData(grain, 0x14);
    if (!d) return -1;
    int idx = int32_t(be32(d + 12));
    Bank* bank = h.bank;
    if (idx < 0) {
        const char* n = reinterpret_cast<const char*>(bank->version < 4 ? d + 0x10 : d + 0x14);
        idx = bank->FindSound(std::string(n, strnlen(n, std::min<size_t>(64, size_t(bank->data.data() + bank->kEnd - reinterpret_cast<const uint8_t*>(n))))));
    }
    if (idx < 0 || idx >= bank->nSounds) return -1;
    if (d[9] == 0) KillVoices(h);
    const uint8_t* ns = bank->Sound(idx);
    if (ns[4] == 0) return -1;
    const int oldSound = h.sound;
    h.sound = idx;
    h.vol = std::clamp(float(int8_t(ns[0])), 0.0f, 127.0f) / 127.0f;
    h.soundPan = mod360(int16_t(be16(ns + 2)));
    h.group = int8_t(ns[1]) & 31;
    h.nextGrain = -1, h.countdown = 0, h.skip = false, h.toPlay = 0, h.toSkip = 0;
    for (Voice& v : E->voices)
        if (v.used && v.owner == &h) v.group = h.group;
    if (LogSounds()) Log("branch " + bank->name + ":" + bank->names[size_t(oldSound)] + " -> " + bank->names[size_t(idx)]);
    return int16_t(be32(bank->Grain(idx, 0) + 4));
}

// grain 10 (0x4e92e0): a master volume ducker
int DuckerGrain(Handler& h, const uint8_t* grain) {
    const uint8_t* d = h.bank->GrainData(grain, 0x18);
    if (!d) return 0;
    const uint16_t w = be16(d);
    if (w & 0x8000) {
        SetDucker(w & 0xFF, nullptr);
        return 0;
    }
    Ducker dk;
    dk.group = be16(d + 2) & 31;
    dk.mask = be32(d + 4);
    dk.amount = float(be32(d + 8)) / 65536.0f;
    dk.attack = float(be32(d + 12)) / 65536.0f;
    dk.release = float(be32(d + 16)) / 65536.0f;
    SetDucker(w & 0xFF, &dk);
    return 0;
}

// grain 4 (0x4e4984 -> 0x4eaafc): LFO settings
int LfoGrain(Handler& h, const uint8_t* grain) {
    const uint8_t* d = h.bank->GrainData(grain, 0x10);
    if (!d) return 0;
    Lfo& l = h.lfos[d[0] & 3];
    l.target = d[1];
    if (!l.target) {
        l = Lfo{};
        return 0;
    }
    l.targetParam = d[2];
    l.wave = d[3];
    l.duty = l.wave == 2 ? be16(d + 4) : 0;
    l.depth = l.depthBase = be16(d + 6);
    l.flags = be16(d + 8);
    l.rate = l.rateBase = be32(d + 12);
    l.phase = (l.flags & 2) ? (Rand() % 0x800) << 16 : uint32_t(be16(d + 10)) << 16;
    if (l.wave == 1) {  // (the sine starts a quarter on)
        l.phase += 0x2000000;
        if (l.phase > 0x7FFFFFF) l.phase -= 0x8000000;
    }
    if (l.wave == 5) l.randValue = int(Rand() % 32768) * ((Rand() % 2) ? -1 : 1), l.randState = 1;
    return 0;
}

void TickLfos(Handler& h) {  // 0x4ea720, per tick
    for (Lfo& l : h.lfos) {
        if (!l.target) continue;
        const uint32_t ph = l.phase;
        l.phase += l.rate * 2 / 2;  // (the original steps 2x every other tick: DAT_00d2b4a8 = 2)
        if (l.phase > 0x7FFFFFF) l.phase -= 0x8000000;
        const uint32_t keep = l.phase;
        l.phase = ph;
        int v = l.Value(&Rand);
        l.phase = keep;
        if (l.flags & 0x100) v = -v;
        switch (l.target) {
        case 1: h.lfoVol = std::clamp(1.0f - (float(v + 0x7FFF) / 65534.0f) * float(l.depth) / 1024.0f, 0.0f, 1.0f); break;
        case 2: h.lfoPan = mod360(int(float(l.depth) / 1024.0f * 360.0f * (float(v) / 32767.0f))); break;
        case 3: h.lfoPitch = std::clamp(int(float(v) / 32767.0f * float(l.depth) / 1024.0f * 7680.0f), -0x1E00, 0x1E00); break;
        case 4: h.lfoBend = std::clamp(float(v) / 32767.0f * float(l.depth) / 1024.0f, -1.0f, 1.0f); break;
        case 5: {
            Lfo& o = h.lfos[l.targetParam & 3];
            o.rate = o.rateBase + uint32_t((v * int(((o.rateBase >> 8) * uint32_t(l.depth)) >> 10)) >> 15) * 0x100;
            break;
        }
        case 6: {
            Lfo& o = h.lfos[l.targetParam & 3];
            o.depth = o.depthBase + ((v * ((o.depthBase * l.depth) >> 10)) >> 15);
            break;
        }
        default: break;
        }
    }
}

// rand play (48, 0x4e4f2c): pick 1 of `count` groups of `per` grains, mode 1 avoiding the last `depth` picks
int RandPlay(Handler& h, const uint8_t* grain) {
    if (h.skip) return -1;
    if (++E->loopGuard > 8) {
        --h.nextGrain;
        return 1;
    }
    uint8_t* d = const_cast<uint8_t*>(h.bank->GrainData(grain, 0x16));
    if (!d) return -1;
    const int count = int8_t(d[0]), per = int8_t(d[1]), mode = int8_t(d[2]);
    if (count <= 0) return 0;
    int depth = std::min<int>(int8_t(d[3]), 16);
    depth = std::min(depth, count - 1);
    int pick = 0;
    if (mode == 0 || depth <= 0) pick = int(Rand() % uint32_t(count));
    else {
        for (int tries = 0; tries < 32; ++tries) {
            pick = int(Rand() % uint32_t(count));
            bool recent = false;
            for (int k = 1; k <= depth; ++k)
                if (d[5 + size_t((int(d[4]) - k + 16) % 16)] == pick) recent = true;
            if (!recent) break;
        }
    }
    d[5 + (d[4] & 15)] = uint8_t(pick);
    d[4] = uint8_t((d[4] + 1) % 16);
    h.nextGrain = int16_t(h.nextGrain + pick * per);
    h.toPlay = int16_t(per + 1);
    h.toSkip = int16_t((count - pick) * per - per);
    h.skip = true;
    return 0;
}

int ExecGrain(Handler& h);

// 0x4e94e8: one grain, then the next one's countdown
int ExecGrain(Handler& h) {
    Bank& b = *h.bank;
    const int count = b.GrainCount(h.sound);
    if (h.nextGrain < 0 || h.nextGrain >= count) {
        h.nextGrain = -1;
        return 1;
    }
    const int soundAtStart = h.sound;
    const uint8_t* g = b.Grain(h.sound, h.nextGrain);
    if (!g) {
        h.nextGrain = -1;
        return 1;
    }
    const int type = g[0];
    const uint32_t word = be32(g);
    auto p1 = int8_t(g[1]), p2 = int8_t(g[2]), p3 = int8_t(g[3]);
    int ret = 0;
    switch (type) {
    case 1:
    case 9: ret = StartTone(h, g); break;
    case 4: ret = LfoGrain(h, g); break;
    case 5: ret = StartChild(h, g); break;
    case 6: ret = StopChild(h, g); break;
    case 8: ret = Branch(h, g); break;
    case 10: ret = DuckerGrain(h, g); break;
    case 0: case 2: case 3: case 7: case 11: case 20: case 21: case 35: break;  // null, xref, plugin msg, reverb, markers
    case 22: {  // loop end: back to the loop start, once per tick
        int i = h.nextGrain - 1;
        for (; i >= 0; --i)
            if (b.Grain(h.sound, i)[0] == 21) break;
        if (i < 0) ret = -1;
        else {
            h.nextGrain = int16_t(i - 1);
            if (h.flags & 0x40) ret = 1;
            else h.flags |= 0x40;
        }
        break;
    }
    case 23: {  // loop continue: on to the loop end
        int i = h.nextGrain + 1;
        for (; i < count; ++i)
            if (b.Grain(h.sound, i)[0] == 22) break;
        if (i >= count) ret = -1;
        else h.nextGrain = int16_t(i);
        break;
    }
    case 24: ret = -1; break;  // stop
    case 25: {  // rand play (old form: the grain word holds count / per / last)
        if (h.skip) {
            ret = -1;
            break;
        }
        const int cnt = uint8_t(g[1]), per = uint8_t(g[2]);
        if (!cnt || !per) break;
        int r = int(Rand() % uint32_t(cnt));
        if (r == uint8_t(g[3]) && ++r == cnt) r = 0;
        const_cast<uint8_t*>(g)[3] = uint8_t(r);
        h.nextGrain = int16_t(h.nextGrain + r * per);
        h.toPlay = int16_t(per + 1);
        h.toSkip = int16_t((cnt - r) * per - per);
        h.skip = true;
        break;
    }
    case 26: {  // rand delay: 0..u24
        const uint32_t range = (word & 0xFFFFFF) + 1;
        ret = int(Rand() % range);
        break;
    }
    case 27: {  // rand pitch bend: +-byte1 %
        const float r = std::clamp(float((Rand() & 0x7FFF) << 1) / 65535.0f - 1.0f, -1.0f, 1.0f);  // (rand() is 15-bit)
        h.grainBend = r * (float(p1) / 100.0f);
        break;
    }
    case 28: h.grainBend = std::clamp(p1 < 0 ? float(p1) / 128.0f : float(p1) / 127.0f, -1.0f, 1.0f); break;
    case 29: h.grainBend = std::clamp(h.grainBend + (p1 < 0 ? float(p1) / 128.0f : float(p1) / 127.0f), -1.0f, 1.0f); break;
    case 30: RegRef(h, p1) = p2; break;
    case 31: {
        const int lo = p2, hi = p3;
        RegRef(h, p1) = int8_t(lo + int(Rand() % uint32_t(std::max(1, hi - lo + 1))));
        break;
    }
    case 32: RegRef(h, p1) = int8_t(std::min(127, RegRef(h, p1) + 1)); break;
    case 33: RegRef(h, p1) = int8_t(std::max(-128, RegRef(h, p1) - 1)); break;
    case 34: {  // test register: skip the next grain unless (0) reg < v (1) reg == v (2) reg > v (3) reg != v
        const int r = RegRef(h, p1), v = p3;
        bool skipNext = false;
        switch (p2) {
        case 0: skipNext = v <= r; break;
        case 1: skipNext = r != v; break;
        case 2: skipNext = r <= v; break;
        case 3: skipNext = r == v; break;
        default: break;
        }
        if (skipNext) ++h.nextGrain;
        break;
    }
    case 36:
    case 37: {  // go to (random) marker
        if (++E->loopGuard > 8) {
            --h.nextGrain;
            ret = 1;
            break;
        }
        int mark = p1;
        if (type == 37) mark = p1 + int(Rand() % uint32_t(std::max(1, p2 - p1 + 1)));
        int i = 0;
        for (; i < count; ++i) {
            const uint8_t* m = b.Grain(h.sound, i);
            if (m[0] == 35 && int8_t(m[1]) == mark) break;
        }
        if (i >= count) ret = -1;
        else h.nextGrain = int16_t(i - 1);
        break;
    }
    case 38:  // wait for all voices (and children; a tone started this tick counts)
        if (HasVoices(h) || (h.flags & 0x10) || !h.children.empty()) {
            --h.nextGrain;
            ret = 1;
        }
        break;
    case 39: {  // play cycle: the next of `count` groups each time
        if (h.skip) {
            ret = -1;
            break;
        }
        const int cnt = p1, per = p2, cur = p3;
        int nx = cur + 1;
        if (nx == cnt) nx = 0;
        const_cast<uint8_t*>(g)[3] = uint8_t(nx);
        h.toPlay = int16_t(per + 1);
        h.toSkip = int16_t((cnt - cur) * per - per);
        h.nextGrain = int16_t(h.nextGrain + cur * per);
        h.skip = true;
        break;
    }
    case 40: RegRef(h, p2) = int8_t(std::clamp(RegRef(h, p2) + p1, -128, 127)); break;
    case 41:  // key off voices (and our streams)
        KeyOffVoices(h);
        for (Handler* c : h.children)
            if (c->type == 4) KeyOffVoices(*c);
        break;
    case 42:
        KillVoices(h);
        for (Handler* c : h.children)
            if (c->type == 4) KillVoices(*c);
        break;
    case 43:  // on-stop marker: the rest runs when the sound is stopped
        h.nextGrain = int16_t(count - 1);
        h.stopFlags |= 1;
        break;
    case 44: RegRef(h, p2) = RegRef(h, p1); break;
    case 45: ret = StartStream(h, g); break;
    case 47: {  // rand delay (new form): 1 none, bit 2 random to u16 (or a register with bit 4), 4 a register
        if (++E->loopGuard > 8) {
            --h.nextGrain;
            ret = 1;
            break;
        }
        const uint8_t* d = b.GrainData(g, 4);
        if (!d) break;
        const uint8_t m = d[0];
        if (m == 1) ret = 0;
        else if (m & 2) {
            const uint32_t maxv = (m & 4) ? uint32_t(RegRef(h, int8_t(d[1]))) : be16(d + 2);
            ret = int(Rand() % (maxv + 1));
        } else if (m == 4)
            ret = RegRef(h, int8_t(d[1]));
        break;
    }
    case 48: ret = RandPlay(h, g); break;
    case 50: {  // multitrack volumes: u32 channel mask, 8 sources (< 0 a local register), 8 divisors -> the streams' layers
        const uint8_t* d = h.bank->GrainData(g, 0x44);
        if (!d) break;
        const uint32_t mask = be32(d);
        for (auto& sv : E->streamVoices) {
            if (!sv || !sv->used || !sv->owner || sv->owner->parent != &h) continue;
            sv->multitrack = true;
            for (size_t c = 0; c < 8; ++c)
                if (mask & (1u << c)) sv->chanSrc[c] = bef(d + 4 + 4 * c), sv->chanScale[c] = bef(d + 36 + 4 * c);
            UpdateChannelTargets(*sv);
        }
        break;
    }
    case 49: case 51: break;  // multitrack volumes (deprecated), wait for sync
    default:
        Log("grain type " + std::to_string(type) + " (none in this game's banks)");
        break;
    }
    if (ret < 0) {
        h.nextGrain = -1;
        return 1;
    }
    if (h.sound != soundAtStart) {  // a branch: the next grain is the new sound's first
        h.nextGrain = 0;
        h.countdown = int16_t(int16_t(be32(b.Grain(soundAtStart, 0) + 4)) + ret);
        return 0;
    }
    if (h.skip && --h.toPlay == 0) {
        h.skip = false;
        h.nextGrain = int16_t(h.nextGrain + h.toSkip);
    }
    ++h.nextGrain;
    if (h.nextGrain > count - 1) {
        h.nextGrain = -1;
        return (!HasVoices(h) && h.children.empty()) ? 1 : 0;
    }
    h.countdown = int16_t(int16_t(be32(b.Grain(h.sound, h.nextGrain) + 4)) + ret);
    return 0;
}

// 0x4dde18: a block sound's tick; 1 = finished
int TickHandler(Handler& h) {
    if (h.nextGrain == -1) return (h.children.empty() && !HasVoices(h)) ? 1 : 0;
    h.flags &= ~0x50u;
    --h.countdown;
    E->loopGuard = 0;
    int ret = 0;
    while (ret == 0 && h.nextGrain != -1 && h.countdown <= 0) {
        if (h.flags & 2) {
            ++h.countdown;
            return 0;
        }
        ret = ExecGrain(h);
        if (h.countdown < 0) h.countdown = 0;
    }
    return ret;
}

// 0x4edfbc: stop a sound. Not immediate: an on-stop section runs first, voices are released.
void StopHandler(Handler& h, bool immediate) {
    if (!h.used) return;
    if (immediate) {
        FreeHandler(h);
        return;
    }
    if (h.flags & 0x20) {  // stopped twice: gone
        FreeHandler(h);
        return;
    }
    KeyOffVoices(h);
    for (Handler* c : std::vector<Handler*>(h.children)) StopHandler(*c, false);
    if (h.type == 5 && (h.stopFlags & 1) && h.bank) {
        const int count = h.bank->GrainCount(h.sound);
        int mark = -1;
        for (int i = 0; i < count; ++i)
            if (h.bank->Grain(h.sound, i)[0] == 43) mark = i;
        h.stopFlags &= ~1;
        if (mark >= 0) {
            h.nextGrain = int16_t(mark + 1);
            h.skip = false;
            for (int n = 0; n < 64 && h.nextGrain != -1 && h.used; ++n)
                if (ExecGrain(h)) break;
        }
    }
    h.flags |= 0x20;
    h.nextGrain = -1;
}

void ApplyParams(Handler& h, const PlayParams& p) {  // 0x4ec630 (children too)
    for (Handler* c : h.children) ApplyParams(*c, p);
    if (p.mask & PlayParams::kUser) h.user = p.user;
    for (int i = 0; i < 4; ++i)
        if (p.mask & (PlayParams::kReg0 << i)) h.regs[size_t(i)] = p.regs[i];
    if (p.mask & PlayParams::kVolume) h.appVol = std::clamp(p.volume, 0.0f, 1.0f);
    if (p.mask & PlayParams::kPan) h.appPan = p.pan < 0 ? p.pan : std::clamp(p.pan, 0, 359);
    if (p.mask & PlayParams::kSpread) h.spread = std::clamp(p.spread, 0, 360), h.spreadSet = true;
    if (p.mask & PlayParams::kPitch) h.pitchMod = std::clamp(p.pitchMod, -0x1E00, 0x1E00);
    if (p.mask & PlayParams::kBend) h.bend = std::clamp(p.bend, -1.0f, 1.0f);
    if (p.mask & PlayParams::kEffect)
        h.reverbSend = std::clamp(p.reverbSend, 0.0f, 1.0f), h.effectGain = std::clamp(p.effectGain, 0.0f, 1.0f);
    if (p.mask & PlayParams::kLowpass) h.lowpassHz = p.lowpassHz, h.lowpassQ = p.lowpassQ, h.lowpassSet = true;
}

// 0x4dd878: a block sound for bank / index (a child when parent is given)
SoundHandle StartSound(Bank* b, int index, float vol, int group, int pan, const PlayParams* params, Handler* parent) {
    if (!b || index < 0 || index >= b->nSounds) return 0;
    const uint8_t* s = b->Sound(index);
    if (s[4] == 0) {
        Log("sound " + b->name + ":" + b->names[size_t(index)] + " has no grains");
        return 0;
    }
    const uint16_t fl = be16(s + 6);
    if (fl & 0x40) {
        Log("sound " + b->names[size_t(index)] + ": a continuous controller sound (none in this game)");
        return 0;
    }
    if (fl & 2)  // one at a time: the others stop
        for (int slot : std::vector<int>(E->order)) {
            Handler& o = E->handlers[size_t(slot)];
            if (o.used && o.type == 5 && o.bank == b && o.soundOrig == index) StopHandler(o, false);
        }
    if ((fl & 0x38) && s[5]) {  // instance limit (0x4dcb80): 0x10 steal the quietest, 0x20 the oldest, else refuse
        int n = 0;
        Handler* victim = nullptr;
        for (int slot : E->order) {
            Handler& o = E->handlers[size_t(slot)];
            if (!o.used || o.type != 5 || o.bank != b || (o.sound != index && o.soundOrig != index) || (o.flags & 0x20)) continue;
            ++n;
            if ((fl & 0x10) && (!victim || o.appVol * o.vol < victim->appVol * victim->vol)) victim = &o;
            else if ((fl & 0x20) && !(fl & 0x10) && (!victim || o.startTick < victim->startTick)) victim = &o;
        }
        if (n >= int(s[5])) {
            if (!victim) {
                if (LogSounds()) Log("sound " + b->names[size_t(index)] + ": instance limit");
                return 0;
            }
            StopHandler(*victim, false);
        }
    }
    Handler* h = NewHandler(5);
    if (!h) {
        Log("no free handler");
        return 0;
    }
    h->bank = b;
    h->sound = h->soundOrig = index;
    h->vol = vol;
    h->group = group & 31;
    h->soundPan = pan;
    if (params) ApplyParams(*h, *params);
    h->nextGrain = 0;
    h->countdown = int16_t(int16_t(be32(b->Grain(index, 0) + 4)) + 1);
    if (parent) h->parent = parent, parent->children.push_back(h);
    const SoundHandle hd = HandleOf(h);
    if (LogSounds()) {
        char t[200];
        std::snprintf(t, sizeof t, "start %s:%s (%d) handle %08x vol %.3f group %d pan %d%s", b->name.c_str(), b->names[size_t(index)].c_str(),
                      index, hd, double(vol), h->group, pan, parent ? " (child)" : "");
        Log(t);
    }
    return hd;
}

// ---------------------------------------------------------------- mixing
void DecodeFrame(Voice& v) {  // one VAG frame (28 samples); the SPU's integer filter
    static const int f0[5] = {0, 60, 115, 98, 122}, f1[5] = {0, 0, -52, -55, -60};
    if (v.frame >= v.adpcmFrames) {
        v.sourceEnd = true;
        return;
    }
    const uint8_t* fr = v.adpcm + v.frame * 16;
    const int shift = fr[0] & 15, filter = std::min(4, fr[0] >> 4);
    for (int i = 0; i < 28; ++i) {
        const int nib = (fr[2 + i / 2] >> ((i & 1) * 4)) & 15;
        const int16_t s16 = int16_t(uint16_t(nib << 12));
        const int base = shift > 12 ? (s16 >> 12) : (s16 >> shift);
        const int o = std::clamp(base + ((v.h1 * f0[filter] + v.h2 * f1[filter] + 32) >> 6), -32768, 32767);
        v.h2 = v.h1, v.h1 = o;
        v.dec[size_t(i)] = int16_t(o);
    }
    v.decPos = 0;
    const uint8_t flags = fr[1];
    if (flags & 1) {
        if (v.loopFrame >= 0) v.frame = size_t(v.loopFrame);
        else v.frame = v.adpcmFrames;  // ends after this frame
    } else
        ++v.frame;
}

// the next source frame into `out` (channels); false at the end
bool NextSourceFrame(Voice& v, std::array<float, 8>& out) {
    if (v.stream) {
        if (v.spos >= v.sframes) {
            if (v.sbuf.size() < size_t(1024 * v.channels)) v.sbuf.resize(size_t(1024 * std::max(1, v.stream->Channels())));
            int n = v.stream->Read(v.sbuf.data(), 1024);
            if (n <= 0 && v.loopsLeft != 0 && v.streamPlayed > 0) {
                if (v.loopsLeft > 0) --v.loopsLeft;
                v.stream->Rewind();
                n = v.stream->Read(v.sbuf.data(), 1024);
            }
            // (a queued stream still loading: this one ends, and it starts when its file is in)
            if (n <= 0 && v.chained && v.chained->used && v.chained->stream) {  // the queued stream follows without a gap
                Voice* c = v.chained;
                v.stream = std::move(c->stream);
                v.owner = c->owner, v.loopsLeft = c->loopsLeft, v.channels = c->channels, v.baseRate = c->baseRate;
                v.toneVol = c->toneVol, v.pan = c->pan, v.env = c->env, v.chained = c->chained, v.streamPlayed = 0;
                if (c->multitrack) v.multitrack = true, v.chanSrc = c->chanSrc, v.chanScale = c->chanScale;   // (else the layers carry on)
                c->chained = nullptr;
                FreeVoice(*c);
                if (v.sbuf.size() < size_t(1024 * std::max(1, v.stream->Channels()))) v.sbuf.resize(size_t(1024 * std::max(1, v.stream->Channels())));
                n = v.stream->Read(v.sbuf.data(), 1024);
            }
            if (n <= 0) return false;
            v.sframes = size_t(n), v.spos = 0;
        }
        const int ch = v.stream->Channels();
        for (int c = 0; c < v.channels; ++c) out[size_t(c)] = v.sbuf[v.spos * size_t(ch) + size_t(c)] / 32768.0f;
        ++v.spos, ++v.streamPlayed;
        return true;
    }
    if (v.decPos >= 28) {
        if (v.sourceEnd) return false;
        DecodeFrame(v);
        if (v.sourceEnd) return false;
    }
    out[0] = v.dec[size_t(v.decPos++)] / 32768.0f;
    if (v.decPos >= 28 && v.frame >= v.adpcmFrames && v.loopFrame < 0) v.sourceEnd = true;
    return true;
}

// the voice's gains and rate for this tick (0x4f3680 pitch; volumes)
void UpdateVoice(Voice& v) {
    Handler* h = v.owner;
    if (!h) return;
    Handler* top = h;  // a stream child takes its parent's parameters
    if (h->type == 4 && h->parent) top = h->parent;
    float g = v.toneVol * top->vol * top->appVol * top->effectGain * top->lfoVol * GroupGain(v.group) * E->master;
    if (h != top) g *= h->vol * h->appVol;
    int az = 0;
    bool speaker = false;
    float l = 0.70710678f, r = 0.70710678f;
    if (v.pan >= kPanSpeakerFirst && v.pan < kPanSpeakerFirst + 8) {
        speaker = true;
        switch (v.pan - kPanSpeakerFirst) {
        case 0: case 5: l = 1, r = 0; break;   // left / surround left
        case 1: case 6: l = 0, r = 1; break;   // right / surround right
        default: break;                        // centre, LFE, non-positional
        }
    } else if (top->appPan < 0 && top->appPan >= kPanSpeakerFirst) {
        speaker = true;
    } else
        az = mod360(v.pan + top->appPan + top->soundPan + top->lfoPan);
    if (!speaker) {
        // our stereo fold of the original's surround panner: equal power on the left-right axis
        const float x = std::sin(float(az) * 3.14159265f / 180.0f);
        l = std::sqrt((1 - x) * 0.5f), r = std::sqrt((1 + x) * 0.5f);
        if (v.stream && v.channels >= 2)  // a stereo (quad) stream keeps its channels at unity in the centre: a balance
            l = std::min(1.0f, l * 1.41421356f), r = std::min(1.0f, r * 1.41421356f);
        if (top->spreadSet && top->spread > 0) {
            const float s = std::min(1.0f, float(top->spread) / 360.0f);
            l = l * (1 - s) + 0.70710678f * s, r = r * (1 - s) + 0.70710678f * s;
        }
    }
    v.targetL = g * l, v.targetR = g * r;
    // pitch: bend (app + grain + LFO, -1..1) of the tone's range, plus the pitch modifiers, 1536 an octave
    const float bend = std::clamp(top->bend + top->grainBend + top->lfoBend, -1.0f, 1.0f);
    int pm = int(float(bend < 0 ? v.bendDown : v.bendUp) * bend) + top->pitchMod + top->lfoPitch;
    pm = std::clamp(pm, -0x1E00, 0x1E00);
    // the game's filter slots win over the record's (FUN_006f2cbc / FUN_006f0618: the handler's
    // +0x168 mask): slot 1 the distance / occlusion low-pass (FUN_00441d88 mask 2: an RBJ low-pass, type 1, at the
    // game's frequency with Audio.GlobalLPFResonance as Q, through the same SPU setup as the record's stages; Q 0 ->
    // 1.92e-8 as 0x6ed600), slots 2 and 3 the radio speaker's LPF / HPF (group 30, mask 0xc, its own chain below)
    if (top->lowpassSet && (top->lowpassHz != v.gameHz || top->lowpassQ != v.gameQ)) {
        v.gameHz = top->lowpassHz, v.gameQ = top->lowpassQ;
        if (FilterCoefs(1, 0.0f, v.gameHz, v.gameQ == 0.0f ? 1.92e-8f : v.gameQ, v.filt[1])) v.filtMask = uint8_t(v.filtMask | 0x2);
        else v.filtMask = uint8_t(v.filtMask & ~0x2);
    }
    v.filtOn = uint8_t(v.filtMask & ~(v.group == E->speaker.group ? 0xC : 0));
    v.send = top->reverbSend;
    v.paused = (top->flags & 2) != 0 || E->groupPaused[size_t(v.group & 31)];
    v.pitchMod = float(pm);
}

// one sample through one stage of the voice's filter cascade (transposed direct form II)
inline float FilterStage(const Voice::Biquad& q, float* z, float x) {
    const float y = q.b0 * x + z[0];
    z[0] = q.b1 * x - q.a1 * y + z[1];
    z[1] = q.b2 * x - q.a2 * y;
    return y;
}

// MixVoice's loop for one channel, which nearly every voice has: the same arithmetic in the same order.
// Both sides carry the same sample until the pan, so the filters run once.
bool MixesMono(const Voice& v) {
    if (v.channels != 1 || v.multitrack || v.group == E->speaker.group) return false;
    for (size_t st = 0; st < v.filt.size(); ++st)   // (a stream that followed a stereo one)
        if ((v.filtOn & (1u << st)) && (v.filtZ[st][0][0] != v.filtZ[st][1][0] || v.filtZ[st][0][1] != v.filtZ[st][1][1])) return false;
    return true;
}
void MixMono(Voice& v, float* out, int n, float* rev, double step, float dl, float dr, bool cubic) {
    float s0 = v.win[0][0], s1 = v.win[1][0], s2 = v.win[2][0], s3 = v.win[3][0];
    float gainL = v.gainL, gainR = v.gainR;
    const float send = v.send;
    const bool reverb = rev && send > 0;
    double frac = v.frac;
    bool ended = false, steady = v.env.Steady();
    float e = v.env.level;
    for (int i = 0; i < n; ++i) {
        if (!steady) {
            e = v.env.Step();
            if (v.env.phase == Envelope::Done) {
                ended = true;
                break;
            }
            steady = v.env.Steady();
        }
        const float t = float(frac);
        float w0 = 0, w1 = 1 - t, w2 = t, w3 = 0;   // (the weights: MixVoice)
        if (cubic) {
            const float t2 = t * t, t3 = t2 * t, u = 1 - t;
            w0 = u * u * u / 6.0f, w1 = (3 * t3 - 6 * t2 + 4) / 6.0f, w2 = (-3 * t3 + 3 * t2 + 3 * t + 1) / 6.0f, w3 = t3 / 6.0f;
        }
        float s = w0 * s0 + w1 * s1 + w2 * s2 + w3 * s3;
        if (v.filtOn)
            for (size_t st = 0; st < v.filt.size(); ++st)
                if (v.filtOn & (1u << st)) s = FilterStage(v.filt[st], v.filtZ[st][0], s);
        gainL += dl, gainR += dr;
        const float ol = s * gainL * e, orr = s * gainR * e;
        out[2 * i] += ol, out[2 * i + 1] += orr;
        if (reverb) rev[i] += (ol + orr) * 0.5f * send;
        frac += step;
        while (frac >= 1.0) {
            frac -= 1.0;
            s0 = s1, s1 = s2, s2 = s3;
            std::array<float, 8> a;
            if (v.tail > 0 || !NextSourceFrame(v, a)) ++v.tail, a[0] = 0;
            s3 = a[0];
            if (v.tail > 3) {   // the last real frame has passed the window's middle
                ended = true;
                break;
            }
        }
        if (ended) break;
    }
    v.win[0][0] = s0, v.win[1][0] = s1, v.win[2][0] = s2, v.win[3][0] = s3;
    for (size_t st = 0; st < v.filt.size(); ++st)
        if (v.filtOn & (1u << st)) std::copy(v.filtZ[st][0], v.filtZ[st][0] + 2, v.filtZ[st][1]);
    v.frac = frac;
    v.gainL = v.targetL, v.gainR = v.targetR;
    if (ended) FreeVoice(v);
}

void MixVoice(Voice& v, float* out, int n, float* rev) {
    if (v.paused || v.waiting || v.pending) return;
    const float pm = v.pitchMod;
    const double step = v.baseRate * std::pow(2.0, double(pm) / 1536.0) / kSampleRate;
    const float dl = (v.targetL - v.gainL) / float(n), dr = (v.targetR - v.gainR) / float(n);
    const int ch = v.stream ? v.channels : 1;
    auto pull = [&](std::array<float, 8>& dst) {  // the next source frame, zeros past the end
        std::array<float, 8> a{};
        if (v.tail > 0 || !NextSourceFrame(v, a)) ++v.tail, a = {};
        dst = a;
    };
    if (!v.primed) {
        v.win[0] = {};
        pull(v.win[1]);
        if (v.tail) {
            FreeVoice(v);
            return;
        }
        pull(v.win[2]), pull(v.win[3]);
        v.primed = true;
    }
    const bool cubic = E->cfg.interpolation == 1;
    if (MixesMono(v)) return MixMono(v, out, n, rev, step, dl, dr, cubic);
    bool ended = false;
    for (int i = 0; i < n; ++i) {
        const float e = v.env.Step();
        if (v.env.phase == Envelope::Done) {
            ended = true;
            break;
        }
        const float t = float(v.frac);
        // linear, or a cubic B-spline (smooth: little imaging of 22 kHz samples, as a console's sampler)
        float w0 = 0, w1 = 1 - t, w2 = t, w3 = 0;
        if (cubic) {
            const float t2 = t * t, t3 = t2 * t, u = 1 - t;
            w0 = u * u * u / 6.0f, w1 = (3 * t3 - 6 * t2 + 4) / 6.0f, w2 = (-3 * t3 + 3 * t2 + 3 * t + 1) / 6.0f, w3 = t3 / 6.0f;
        }
        auto at = [&](int c) { return w0 * v.win[0][size_t(c)] + w1 * v.win[1][size_t(c)] + w2 * v.win[2][size_t(c)] + w3 * v.win[3][size_t(c)]; };
        float sl, sr;
        if (ch == 1) sl = sr = at(0);
        else if (v.multitrack) {   // the layers: even channels left, odd right, each at its volume
            sl = sr = 0;
            const float f = float(i) / float(n);
            for (int c = 0; c < ch; ++c) {
                const float gc = v.chanGain[size_t(c)] + (v.chanTarget[size_t(c)] - v.chanGain[size_t(c)]) * f;
                (c & 1 ? sr : sl) += at(c) * gc;
            }
        } else {
            sl = at(0), sr = at(1);
            if (ch >= 4) sl += 0.70710678f * at(2), sr += 0.70710678f * at(3);  // quad (two stereo layers at 1.0, 0x4e7770): rears folded in
        }
        if (v.filtOn) {   // the voice's filter stages, in slot order (transposed direct form II)
            float io[2]{sl, sr};
            for (int st = 0; st < 5; ++st) {
                if (!(v.filtOn & (1 << st))) continue;
                const Voice::Biquad& q = v.filt[size_t(st)];
                for (int c = 0; c < 2; ++c) io[c] = FilterStage(q, v.filtZ[st][c], io[c]);
            }
            sl = io[0], sr = io[1];
        }
        if (v.group == E->speaker.group) {   // the radio speaker: LPF, HPF, compressor (+ the dry pass-through)
            float io[2]{sl, sr};
            for (int c = 0; c < 2; ++c) {
                float x = io[c];
                const Engine::Biquad* q[2]{&E->spkLp, &E->spkHp};
                for (int st = 0; st < 2; ++st) {   // transposed direct form II
                    float* z = v.spk[st][c];
                    const float y = q[st]->b0 * x + z[0];
                    z[0] = q[st]->b1 * x - q[st]->a1 * y + z[1];
                    z[1] = q[st]->b2 * x - q[st]->a2 * y;
                    x = y;
                }
                io[c] = x;
            }
            const float peak = std::max(std::fabs(io[0]), std::fabs(io[1]));
            v.spkEnv += (peak - v.spkEnv) * (peak > v.spkEnv ? E->spkAtt : E->spkRel);
            float gain = 1;
            const float envDb = v.spkEnv > 1e-6f ? 20.0f * std::log10(v.spkEnv) : -120.0f;
            if (envDb > E->speaker.thresholdDb && E->speaker.ratio > 0)
                gain = std::pow(10.0f, (E->speaker.thresholdDb + (envDb - E->speaker.thresholdDb) / E->speaker.ratio - envDb) / 20.0f);
            sl = io[0] * gain * E->spkMakeUp + sl * E->spkPass, sr = io[1] * gain * E->spkMakeUp + sr * E->spkPass;
        }
        v.gainL += dl, v.gainR += dr;
        const float ol = sl * v.gainL * e, orr = sr * v.gainR * e;
        out[2 * i] += ol, out[2 * i + 1] += orr;
        if (rev && v.send > 0) rev[i] += (ol + orr) * 0.5f * v.send;
        v.frac += step;
        while (v.frac >= 1.0) {
            v.frac -= 1.0;
            v.win[0] = v.win[1], v.win[1] = v.win[2], v.win[2] = v.win[3];
            pull(v.win[3]);
            if (v.tail > 3) {  // the last real frame has passed the window's middle
                ended = true;
                break;
            }
        }
        if (ended) break;
    }
    v.gainL = v.targetL, v.gainR = v.targetR;
    if (v.multitrack) v.chanGain = v.chanTarget;
    if (ended) FreeVoice(v);
}

float DbToGain(float db) { return db <= -99.0f ? 0.0f : std::pow(10.0f, db / 20.0f); }

void BrbSetup(const ReverbPreset& p) {
    Engine::Brb& b = E->brb;
    const float fs = float(kSampleRate);
    auto onePole = [fs](float hz) { return 1.0f - std::exp(-2.0f * 3.14159265f * std::clamp(hz, 10.0f, 23999.0f) / fs); };
    b.hpCoef = p.highPass > 1 ? onePole(p.highPass) : 0.0f;
    b.lpCoef = p.lowPass >= 19999 ? 1.0f : onePole(p.lowPass);
    b.erLpCoef = p.reflectionsAbsorption >= 19999 ? 1.0f : onePole(p.reflectionsAbsorption);
    b.dampCoef = p.reverbAbsorption >= 19999 ? 1.0f : onePole(p.reverbAbsorption);
    b.apCoef = 0.62f * std::clamp(p.diffusion, 0.0f, 1.0f);
    b.wet = DbToGain(p.wetLevel) * DbToGain(p.outputLevel);
    b.erGain = DbToGain(p.reflectionsLevel), b.lateGain = DbToGain(p.reverbLevel);
    // reflections: 8 taps from the delay over the spread (the later ones weaker), the late part after them
    const float d0 = std::max(0.0f, p.reflectionsDelay) / 1000.0f, spread = std::clamp(p.reflectionsSpread, 0.0f, 1.0f);
    static const float kTap[8] = {0.0f, 0.137f, 0.231f, 0.379f, 0.512f, 0.663f, 0.808f, 1.0f};
    int maxTap = 0;
    for (size_t k = 0; k < 8; ++k) {
        b.erTap[k] = int((d0 + spread * kTap[k]) * fs);
        b.erTapGain[k] = (k & 1 ? -1.0f : 1.0f) * std::pow(0.82f, float(k)) * 0.42f;
        maxTap = std::max(maxTap, b.erTap[k]);
    }
    b.lateTap = int((d0 + spread * 0.5f) * fs);
    const size_t preLen = size_t(std::max(maxTap, b.lateTap) + 64);
    if (b.pre.size() != preLen) b.pre.assign(preLen, 0.0f), b.prePos = 0;
    // the network: mutually prime lengths (29..62 ms); each line's gain for -60 dB after the reverb time
    static const int kLen[8] = {1399, 1601, 1867, 2053, 2251, 2399, 2687, 2971};
    const float t60 = std::max(0.0f, p.reverbTime) / 1000.0f;
    for (size_t k = 0; k < 8; ++k) {
        if (b.line[k].size() != size_t(kLen[k])) b.line[k].assign(size_t(kLen[k]), 0.0f), b.pos[k] = 0;
        b.gain[k] = t60 > 0.001f ? std::pow(10.0f, -3.0f * float(kLen[k]) / fs / t60) : 0.0f;
    }
    static const int kAp[4] = {142, 107, 379, 277};
    for (size_t k = 0; k < 4; ++k)
        if (b.ap[k].size() != size_t(kAp[k])) b.ap[k].assign(size_t(kAp[k]), 0.0f), b.apPos[k] = 0;
}

void BrbProcess(float* out, const float* in, int n) {
    Engine::Brb& b = E->brb;
    const size_t preLen = b.pre.size();
    for (int i = 0; i < n; ++i) {
        // the input band: high-pass, low-pass
        float x = in[i];
        if (b.hpCoef > 0) {
            b.hpState += (x - b.hpState) * b.hpCoef;
            x -= b.hpState;
        }
        if (b.lpCoef < 1) x = b.lpState += (x - b.lpState) * b.lpCoef;
        b.pre[b.prePos] = x;
        auto tap = [&](int d) { return b.pre[(b.prePos + preLen - size_t(d) % preLen) % preLen]; };
        // early reflections (stereo: the even taps left, the odd right), low-passed by their absorption
        float el = 0, er = 0;
        for (size_t k = 0; k < 8; ++k) (k & 1 ? er : el) += tap(b.erTap[k]) * b.erTapGain[k];
        if (b.erLpCoef < 1) el = b.erLp[0] += (el - b.erLp[0]) * b.erLpCoef, er = b.erLp[1] += (er - b.erLp[1]) * b.erLpCoef;
        // late: diffused input into the network (Householder feedback), loop low-pass = the absorption
        float d = tap(b.lateTap);
        for (size_t k = 0; k < 4; ++k) {
            float& s = b.ap[k][b.apPos[k]];
            const float y = s - b.apCoef * d;
            s = d + b.apCoef * y;
            if (++b.apPos[k] >= b.ap[k].size()) b.apPos[k] = 0;
            d = y;
        }
        std::array<float, 8> o;
        float sum = 0;
        for (size_t k = 0; k < 8; ++k) {
            float y = b.line[k][b.pos[k]];
            if (b.dampCoef < 1) y = b.damp[k] += (y - b.damp[k]) * b.dampCoef;
            o[k] = y * b.gain[k];
            sum += o[k];
        }
        sum *= 0.25f;
        float ll = 0, lr = 0;
        for (size_t k = 0; k < 8; ++k) {
            b.line[k][b.pos[k]] = o[k] - sum + d * 0.35f;
            if (++b.pos[k] >= b.line[k].size()) b.pos[k] = 0;
            (k & 1 ? lr : ll) += o[k];
        }
        out[2 * i] += b.wet * (el * b.erGain + ll * 0.5f * b.lateGain);
        out[2 * i + 1] += b.wet * (er * b.erGain + lr * 0.5f * b.lateGain);
        if (++b.prePos >= preLen) b.prePos = 0;
    }
}

void ReverbProcess(float* out, const float* in, int n) {
    if (E->presetOn) return BrbProcess(out, in, n);
    if (E->reverbWet <= 0) return;
    static const int combLen[4] = {1557, 1617, 1491, 1422}, apLen[2] = {556, 441};
    for (int c = 0; c < 2; ++c) {
        for (int k = 0; k < 4; ++k)
            if (E->combs[size_t(c)][size_t(k)].buf.empty()) E->combs[size_t(c)][size_t(k)].buf.assign(size_t(combLen[k] + 23 * c), 0.0f);
        for (int k = 0; k < 2; ++k)
            if (E->allpasses[size_t(c)][size_t(k)].buf.empty()) E->allpasses[size_t(c)][size_t(k)].buf.assign(size_t(apLen[k] + 23 * c), 0.0f);
    }
    const float fb = 0.7f + 0.28f * std::clamp(E->reverbRoom, 0.0f, 1.0f), damp = 0.2f;
    for (int i = 0; i < n; ++i)
        for (int c = 0; c < 2; ++c) {
            float acc = 0;
            for (auto& cb : E->combs[size_t(c)]) {
                float& s = cb.buf[cb.i];
                const float y = s;
                cb.store = y * (1 - damp) + cb.store * damp;
                s = in[i] * 0.015f + cb.store * fb;
                if (++cb.i >= cb.buf.size()) cb.i = 0;
                acc += y;
            }
            for (auto& ap : E->allpasses[size_t(c)]) {
                float& s = ap.buf[ap.i];
                const float y = s - acc;
                s = acc + s * 0.5f;
                if (++ap.i >= ap.buf.size()) ap.i = 0;
                acc = y;
            }
            out[2 * i + c] += acc * E->reverbWet;
        }
}

void TickDuckers() {
    std::array<float, kGroups> d{};
    d.fill(1.0f);
    // (0x4f3bc8: a ducker pulls its groups down only while its watching group plays (the group's counters,
    // 0x1006a4c / 0x1006acc: here its live sounds and voices), else they come back; several duckers: the lowest level, not their product. A ducker left
    // set by a sound killed before its own release (a level's end stops every sound) no longer silences the game)
    std::array<bool, kGroups> playing{};
    for (const Handler& h : E->handlers)
        if (h.used && !(h.flags & 2)) playing[size_t(h.group & 31)] = true;
    for (const Voice& v : E->voices)
        if (v.used && !v.paused) playing[size_t(v.group & 31)] = true;
    for (auto& s : E->duckers) {
        if (!s.used) continue;
        const bool active = !s.releasing && playing[size_t(s.d.group & 31)];
        const float target = active ? std::clamp(s.d.amount, 0.0f, 1.0f) : 1.0f;
        const float secs = !active ? s.d.release : s.d.attack;
        const float step = secs > 0 ? (1.0f - std::clamp(s.d.amount, 0.0f, 1.0f)) / (secs * kTickHz) : 1.0f;
        if (s.level > target) s.level = std::max(target, s.level - step);
        else if (s.level < target) s.level = std::min(target, s.level + std::max(step, 1e-6f));
        if (s.releasing && s.level >= 1.0f) s.used = false;
        for (int g = 0; g < kGroups; ++g)
            if ((s.d.mask >> g) & 1 && g != s.d.group) d[size_t(g)] = std::min(d[size_t(g)], s.level);
    }
    E->duck = d;
}

void Tick() {  // 0x4eee38
    ++E->tick;
    if (E->cfg.asyncStreams) AdoptStreams();
    std::vector<int> order = E->order;
    for (int slot : order) {
        Handler& h = E->handlers[size_t(slot)];
        if (!h.used) continue;
        TickLfos(h);
        int ret = 0;
        if (h.type == 5) {
            if (h.flags & 2 || E->groupPaused[size_t(h.group & 31)]) continue;
            const float scale = E->groupScale[size_t(h.group & 31)];
            int steps = 1;
            if (scale != 1.0f) {  // the group's time scale (0xd2b710): this handler ticks scale times per tick
                h.timeCarry += scale;
                steps = int(h.timeCarry);
                h.timeCarry -= float(steps);
            }
            for (int s = 0; s < steps && ret == 0 && h.used; ++s) ret = TickHandler(h);
        } else {  // a stream: done when its voice is
            ret = HasVoices(h) ? 0 : 1;
        }
        if (ret && h.used) {
            if (h.nextGrain == -1 && !HasVoices(h) && h.children.empty()) FreeHandler(h);
            else StopHandler(h, false);
        }
    }
    TickDuckers();
    for (Voice& v : E->voices)
        if (v.used) UpdateVoice(v);
    for (auto& v : E->streamVoices)
        if (v && v->used) UpdateVoice(*v);
    E->streamVoices.erase(std::remove_if(E->streamVoices.begin(), E->streamVoices.end(), [](const std::unique_ptr<Voice>& v) { return !v || !v->used; }),
                          E->streamVoices.end());
}

}  // namespace

// ---------------------------------------------------------------- API
bool Init(const Config& cfg) {
    if (E) return true;
    E = new Engine();
    E->cfg = cfg;
    s_rand = cfg.randomSeed ? cfg.randomSeed : 0x2545F491u;
    E->groupVol.fill(1.0f);
    E->groupScale.fill(1.0f);
    E->duck.fill(1.0f);
    if (!cfg.hevagTable.empty()) E->hevag = HevagTableFromBytes(cfg.hevagTable);
    if (cfg.asyncStreams) E->loader = std::thread(LoaderMain, E);
    E->init = true;
    return true;
}

void Shutdown() {
    if (!E) return;
    if (E->loader.joinable()) {
        {
            std::lock_guard<std::mutex> lk(E->loadMu);
            E->loadStop = true;
        }
        E->loadCv.notify_all();
        E->loader.join();
    }
    {
        std::lock_guard<std::recursive_mutex> lk(E->mu);
        for (Handler& h : E->handlers) h.used = false;
        for (Voice& v : E->voices) FreeVoice(v);
        E->streamVoices.clear();
        E->externals.clear();
    }
    delete E;
    E = nullptr;
}

bool Initialized() { return E != nullptr; }

Counts GetCounts() {
    Counts c;
    if (!E) return c;
    std::lock_guard<std::recursive_mutex> lk(E->mu);
    for (const Handler& h : E->handlers) c.handlers += h.used ? 1 : 0;
    for (const Voice& v : E->voices) c.voices += v.used ? 1 : 0;
    c.streams = int(E->streamVoices.size());
    c.banks = int(E->banks.size());
    c.files = int(E->fileCache.size());
    for (const auto& [k, v] : E->fileCache) c.fileBytes += v->size();
    c.order = int(E->order.size());
    return c;
}

#define LOCK                    \
    if (!E) return {};          \
    std::lock_guard<std::recursive_mutex> lk(E->mu)
#define LOCKV          \
    if (!E) return;    \
    std::lock_guard<std::recursive_mutex> lk(E->mu)

BankHandle BankLoad(Bytes sbxf, const std::string& name) {
    LOCK;
    auto b = std::make_unique<Bank>();
    b->data = std::move(sbxf);
    std::string err;
    if (!ParseBank(*b, err)) {
        Log("bank " + name + ": " + err);
        return 0;
    }
    b->name = name;
    b->handle = E->nextBank++;
    const BankHandle h = b->handle;
    Log("bank load " + name + ": " + std::to_string(b->nSounds) + " sounds, klBS v" + std::to_string(b->version));
    E->banks[h] = std::move(b);
    return h;
}

void BankUnload(BankHandle bh) {
    LOCKV;
    auto it = E->banks.find(bh);
    if (it == E->banks.end()) return;
    for (int slot : std::vector<int>(E->order)) {
        Handler& h = E->handlers[size_t(slot)];
        if (h.used && h.bank == it->second.get()) FreeHandler(h);
    }
    Log("bank unload " + it->second->name);
    E->banks.erase(it);
}

BankHandle FindBank(const std::string& name) {
    LOCK;
    const std::string l = lower(name);
    for (auto& [h, b] : E->banks)
        if (lower(b->name) == l) return h;
    return 0;
}
int BankSoundCount(BankHandle b) {
    LOCK;
    auto it = E->banks.find(b);
    return it == E->banks.end() ? 0 : it->second->nSounds;
}
std::string BankSoundName(BankHandle b, int index) {
    LOCK;
    auto it = E->banks.find(b);
    if (it == E->banks.end() || index < 0 || index >= it->second->nSounds) return {};
    return it->second->names[size_t(index)];
}
bool BankSoundLoops(BankHandle b, int index) {
    LOCK;
    auto it = E->banks.find(b);
    if (it == E->banks.end() || index < 0 || index >= it->second->nSounds) return false;
    return (be16(it->second->Sound(index) + 6) & 1) != 0;
}
int BankFindSound(BankHandle b, const std::string& name) {
    if (!E) return -1;
    std::lock_guard<std::recursive_mutex> lk(E->mu);
    auto it = E->banks.find(b);
    return it == E->banks.end() ? -1 : it->second->FindSound(name);
}
std::string BankName(BankHandle b) {
    LOCK;
    auto it = E->banks.find(b);
    return it == E->banks.end() ? std::string() : it->second->name;
}

SoundHandle PlaySound(BankHandle bh, int index, const PlayParams* params) {
    LOCK;
    auto it = E->banks.find(bh);
    if (it == E->banks.end()) return 0;
    Bank* b = it->second.get();
    if (index < 0 || index >= b->nSounds) return 0;
    const uint8_t* s = b->Sound(index);
    const float vol = std::clamp(float(int8_t(s[0])), 0.0f, 127.0f) / 127.0f;  // 0x4e32d8 (linear)
    return StartSound(b, index, vol, int8_t(s[1]), mod360(int16_t(be16(s + 2))), params, nullptr);
}
SoundHandle PlaySoundByName(BankHandle bh, const std::string& name, const PlayParams* params) {
    LOCK;
    auto it = E->banks.find(bh);
    if (it == E->banks.end()) return 0;
    const int i = it->second->FindSound(name);
    return i < 0 ? 0 : PlaySound(bh, i, params);
}
bool SetSoundParams(SoundHandle hd, const PlayParams& p) {
    LOCK;
    Handler* h = FromHandle(hd);
    if (!h) return false;
    ApplyParams(*h, p);
    return true;
}
void StopSound(SoundHandle hd, bool immediate) {
    LOCKV;
    if (Handler* h = FromHandle(hd)) {
        if (LogSounds()) Log(std::string("stop ") + (h->bank ? h->bank->names[size_t(h->sound)] : "?") + (immediate ? " now" : ""));
        StopHandler(*h, immediate);
    }
}
bool IsSoundAlive(SoundHandle hd) {
    LOCK;
    return FromHandle(hd) != nullptr;
}
void PauseSound(SoundHandle hd) {
    LOCKV;
    if (Handler* h = FromHandle(hd)) h->flags |= 2;
}
void ContinueSound(SoundHandle hd) {
    LOCKV;
    if (Handler* h = FromHandle(hd)) h->flags &= ~2u;
}
bool SetSoundReg(SoundHandle hd, int reg, int8_t value) {
    LOCK;
    Handler* h = FromHandle(hd);
    if (!h || reg < 1 || reg > 4) return false;
    h->regs[size_t(reg - 1)] = value;
    return true;
}
int8_t GetSoundReg(SoundHandle hd, int reg) {
    LOCK;
    Handler* h = FromHandle(hd);
    return (!h || reg < 1 || reg > 4) ? 0 : h->regs[size_t(reg - 1)];
}
void SetGlobalReg(int reg, int8_t value) {
    LOCKV;
    if (reg >= 1 && reg <= kGlobalRegs) E->globalRegs[size_t(reg - 1)] = value;
}
int8_t GetGlobalReg(int reg) {
    LOCK;
    return (reg >= 1 && reg <= kGlobalRegs) ? E->globalRegs[size_t(reg - 1)] : 0;
}
int ChildCount(SoundHandle hd) {
    LOCK;
    Handler* h = FromHandle(hd);
    return h ? int(h->children.size()) : 0;
}
SoundHandle Child(SoundHandle hd, int i) {
    LOCK;
    Handler* h = FromHandle(hd);
    if (!h || i < 0 || i >= int(h->children.size())) return 0;
    return HandleOf(h->children[size_t(i)]);
}
StreamInfo GetStreamInfo(SoundHandle hd) {
    LOCK;
    StreamInfo si;
    Handler* h = FromHandle(hd);
    if (!h || h->type != 4) return si;
    for (auto& v : E->streamVoices)
        if (v && v->used && v->owner == h && !v->pending) si.ready = true, si.channels = v->stream ? v->stream->Channels() : 0, si.rate = int(v->baseRate);
    return si;
}
float StreamPosition(SoundHandle hd) {
    LOCK;
    Handler* h = FromHandle(hd);
    if (!h || h->type != 4) return 0;
    for (auto& v : E->streamVoices)
        if (v && v->used && v->owner == h && v->stream) return float(double(v->streamPlayed) / v->stream->Rate());
    return 0;
}
float StreamLength(SoundHandle hd) {
    LOCK;
    Handler* h = FromHandle(hd);
    if (!h || h->type != 4) return 0;
    for (auto& v : E->streamVoices)
        if (v && v->used && v->owner == h && v->stream && v->stream->Rate() > 0)
            return float(double(v->stream->TotalFrames()) / v->stream->Rate());
    return 0;
}
void StopAll() {
    LOCKV;
    for (int slot : std::vector<int>(E->order))
        if (E->handlers[size_t(slot)].used) FreeHandler(E->handlers[size_t(slot)]);
}
void SetStreamRoot(int index, const std::string& path) {
    LOCKV;
    if (index >= 0 && index < int(E->roots.size())) E->roots[size_t(index)] = path;
}
void PauseGroups(uint32_t mask) {
    LOCKV;
    for (int g = 0; g < kGroups; ++g)
        if ((mask >> g) & 1) E->groupPaused[size_t(g)] = true;
}
void ContinueGroups(uint32_t mask) {
    LOCKV;
    for (int g = 0; g < kGroups; ++g)
        if ((mask >> g) & 1) E->groupPaused[size_t(g)] = false;
}
void StopGroups(uint32_t mask) {
    LOCKV;
    for (int slot : std::vector<int>(E->order)) {
        Handler& h = E->handlers[size_t(slot)];
        if (h.used && !h.parent && ((mask >> (h.group & 31)) & 1)) StopHandler(h, false);
    }
}
void SetGroupVolume(int g, float v) {
    LOCKV;
    if (g >= 0 && g < kGroups) E->groupVol[size_t(g)] = std::clamp(v, 0.0f, 4.0f);
}
float GroupVolume(int g) {
    LOCK;
    return (g >= 0 && g < kGroups) ? E->groupVol[size_t(g)] : 0.0f;
}
void SetGroupTimeScale(int g, float s) {
    LOCKV;
    if (g >= 0 && g < kGroups) E->groupScale[size_t(g)] = std::max(0.0f, s);
}
void SetMasterVolume(float v) {
    LOCKV;
    E->master = std::clamp(v, 0.0f, 4.0f);
}
void SetSpeakerEffect(const SpeakerEffect& e) {
    LOCKV;
    E->speaker = e;
    auto rbj = [](float hz, float q, bool high) {   // RBJ cookbook low / high-pass
        Engine::Biquad b;
        const float w = 2.0f * 3.14159265f * std::clamp(hz, 10.0f, 23000.0f) / float(kSampleRate), cw = std::cos(w);
        const float alpha = std::sin(w) / (2.0f * std::max(0.1f, q)), a0 = 1 + alpha;
        b.b0 = (high ? (1 + cw) : (1 - cw)) / 2 / a0, b.b1 = (high ? -(1 + cw) : (1 - cw)) / a0, b.b2 = b.b0;
        b.a1 = -2 * cw / a0, b.a2 = (1 - alpha) / a0;
        return b;
    };
    E->spkLp = rbj(e.lpfHz, e.lpfQ, false), E->spkHp = rbj(e.hpfHz, e.hpfQ, true);
    E->spkAtt = 1.0f - std::exp(-1.0f / (std::max(0.1f, e.attackMs) * 0.001f * float(kSampleRate)));
    E->spkRel = 1.0f - std::exp(-1.0f / (std::max(0.1f, e.releaseMs) * 0.001f * float(kSampleRate)));
    E->spkMakeUp = std::pow(10.0f, e.makeUpDb / 20.0f);
    E->spkPass = e.passThruDb <= -99.0f ? 0.0f : std::pow(10.0f, e.passThruDb / 20.0f);
}
void SetReverbPreset(const ReverbPreset* p) {
    LOCKV;
    E->presetOn = p && p->wetLevel > -99.0f;
    if (!E->presetOn) {
        for (auto& l : E->brb.line) std::fill(l.begin(), l.end(), 0.0f);
        std::fill(E->brb.pre.begin(), E->brb.pre.end(), 0.0f);
        return;
    }
    if (E->preset.name != p->name || !E->brb.pre.size()) E->preset = *p, BrbSetup(*p);
    E->reverbWet = 0;
}
void SetReverb(float wet, float room) {
    LOCKV;
    E->presetOn = false;
    E->reverbWet = std::clamp(wet, 0.0f, 1.0f);
    E->reverbRoom = std::clamp(room, 0.0f, 1.0f);
}
void SetDucker(int slot, const Ducker* d) {
    LOCKV;
    if (slot < 0 || slot >= 32) return;
    auto& s = E->duckers[size_t(slot)];
    if (!d) {
        if (s.used) s.releasing = true;
        return;
    }
    if (!s.used) s.level = 1;
    s.used = true, s.releasing = false, s.d = *d;
}
int DopplerPitch(float v) {
    double s = v;
    if (s >= 340.2) s = 339.2;
    return int(std::log2(340.2 / (340.2 - s)) * 1536.0);
}

// an outside source onto the output (PlayExternal): its frames at its own rate, linearly resampled to 48 kHz
static void MixExternal(Engine::External& x, float* o, int n) {
    PcmSource& s = *x.source;
    const int ch = std::clamp(s.Channels(), 1, 2), rate = s.Rate();
    if (rate <= 0) return;
    const double step = double(rate) / kSampleRate;
    auto pull = [&](float* frame) {
        int16_t in[2]{};
        const bool got = s.Read(in, 1) == 1;   // (short: an underrun, silence)
        frame[0] = got ? in[0] / 32768.0f : 0.0f;
        frame[1] = got ? (ch == 2 ? in[1] : in[0]) / 32768.0f : 0.0f;
    };
    if (!x.primed) pull(x.last), pull(x.next), x.primed = true;
    for (int i = 0; i < n; ++i) {
        const float t = float(x.phase);
        o[2 * i] += (x.last[0] + (x.next[0] - x.last[0]) * t) * x.volume;
        o[2 * i + 1] += (x.last[1] + (x.next[1] - x.last[1]) * t) * x.volume;
        x.phase += step;
        while (x.phase >= 1.0) {
            x.phase -= 1.0;
            x.last[0] = x.next[0], x.last[1] = x.next[1];
            pull(x.next);
        }
    }
}

uint32_t PlayExternal(std::shared_ptr<PcmSource> source, float volume) {
    if (!E || !source) return 0;
    std::lock_guard<std::recursive_mutex> lk(E->mu);
    Engine::External x;
    x.id = E->nextExternal++;
    if (!x.id) x.id = E->nextExternal++;
    x.source = std::move(source);
    x.volume = std::max(0.0f, volume);
    E->externals.push_back(std::move(x));
    return E->externals.back().id;
}
void SetExternalVolume(uint32_t id, float volume) {
    if (!E) return;
    std::lock_guard<std::recursive_mutex> lk(E->mu);
    for (Engine::External& x : E->externals)
        if (x.id == id) x.volume = std::max(0.0f, volume);
}
void StopExternal(uint32_t id) {
    if (!E) return;
    std::lock_guard<std::recursive_mutex> lk(E->mu);
    std::erase_if(E->externals, [id](const Engine::External& x) { return x.id == id; });
}

void Render(float* out, int frames) {
    std::fill(out, out + size_t(frames) * 2, 0.0f);
    if (!E) return;
    std::unique_lock<std::recursive_mutex> lk(E->mu);
    // the lock is given up after each voice, so that the game's calls do not wait for the whole mix
    auto breathe = [&lk] { lk.unlock(), lk.lock(); };
    std::vector<float> rev;
    int done = 0;
    while (done < frames) {
        if (E->tickPhase == 0) Tick();
        const int n = std::min(frames - done, kFramesPerTick - E->tickPhase);
        float* o = out + size_t(done) * 2;
        const bool wet = E->reverbWet > 0 || E->presetOn;
        if (wet) rev.assign(size_t(n), 0.0f);
        for (Voice& v : E->voices)
            if (v.used) MixVoice(v, o, n, wet ? rev.data() : nullptr), breathe();
        for (size_t k = 0; k < E->streamVoices.size(); ++k)   // (only Tick removes voices)
            if (Voice* v = E->streamVoices[k].get(); v && v->used) MixVoice(*v, o, n, wet ? rev.data() : nullptr), breathe();
        for (Engine::External& x : E->externals) MixExternal(x, o, n);
        if (wet) ReverbProcess(o, rev.data(), n);
        done += n;
        E->tickPhase = (E->tickPhase + n) % kFramesPerTick;
    }
}

Stats GetStats() {
    LOCK;
    Stats s;
    for (const Voice& v : E->voices) s.voices += v.used;
    for (const Handler& h : E->handlers) s.handlers += h.used && h.type == 5, s.streams += h.used && h.type == 4;
    s.ticks = E->tick;
    return s;
}

}  // namespace scream
