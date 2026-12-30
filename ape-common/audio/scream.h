#pragma once
// Bentley's Hackpack: our own SCREAM (the PS3 sound engine the game links: EBOOT 0x4d8000-0x51b000), the part the
// game uses. Banks (SBXF / klBS), the sound programs (grains), voices (VAG samples and XVAG streams), LFOs,
// registers, groups, duckers, and a software mixer (48 kHz). Semantics from the decompiled engine (hp-decomp's
// Ghidra project; addresses in the comments, notes/AUDIO.md). No Sony code: the data layouts and behaviour are
// re-implemented from what the executable does.
//
// Threading: every function locks the engine; Render() (the audio thread) too. Render() runs the 240 Hz sound tick
// every 200 output frames, as the original's mixer does (0x4eee38), so offline renders are deterministic.
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace scream {

class PcmSource;   // (xvag.h)

using Bytes = std::vector<uint8_t>;
using BankHandle = uint32_t;   // 0 = none
using SoundHandle = uint32_t;  // 0 = none; type << 24 | slot << 16 | serial (type 5 = block sound, 4 = stream)

constexpr int kSampleRate = 48000;
constexpr int kTickHz = 240;
constexpr int kFramesPerTick = kSampleRate / kTickHz;  // 200
constexpr int kGroups = 32;                           // 0..30 used (MixStates.xmb: SFX, Music, Dialog, ...)
constexpr int kVoices = 128;
constexpr int kHandlers = 256;                        // 0x4ecb60 is called with 0x100 handler slots
constexpr int kGlobalRegs = 64;

// SndPlayParams (the 0xE0-byte struct the game fills, 0x30f548 / 0x311eb0; applied by 0x4ec630). Only the
// fields named in `mask` are applied.
struct PlayParams {
    enum : uint32_t {
        kPitch = 0x1,        // pitchMod: 1536 = one octave, clamped +-0x1e00
        kBend = 0x2,         // bend: -1..1 of the tone's bend range
        kVolume = 0x4,       // volume 0..1
        kPan = 0x8,          // pan: degrees 0..359 (0 front, 90 right) or a kPanSpeaker* value
        kSpread = 0x10,      // spread: 0..360 (the game's "focus": 3D sounds near the listener)
        kEffect = 0x20,      // reverb send / effect gain (the Boomrang effect chain, simplified)
        kUser = 0x40,        // user value (handler +8)
        // the game's voice filter slot 1 (SndPlayParams +0x28 bit 2, +0x3c..+0x48: type 1, lowpassHz,
        // lowpassQ): an RBJ low-pass through the voice's biquad (FUN_006f0618 -> FUN_006ed608), replacing the
        // record's own slot 1. Sly 4 FUN_00441d88 / Hackpack 0x30f548 set it on every SoundMgr sound: the distance /
        // occlusion frequency for a 3D one, 23999 Hz for a 2D one, Q = Tuning's Audio.GlobalLPFResonance
        kLowpass = 0x80,
        kReg0 = 0x10000,     // kReg0 << n: local register n (0..3) = regs[n]
        kFlags = 0x100000,
    };
    uint32_t mask = 0;
    float volume = 1.0f;
    int pan = 0;
    int spread = 0;
    int pitchMod = 0;
    float bend = 0.0f;
    int8_t regs[4]{};
    uint32_t user = 0;
    float lowpassHz = 23999.0f;  // kLowpass: the slot-1 low-pass frequency (23999 the game's widest)
    float lowpassQ = 0.1f;       // kLowpass: its Q (Audio.GlobalLPFResonance, 0.1 in both games' Tuning)
    float reverbSend = 0.0f;     // kEffect: 0..1
    float effectGain = 1.0f;     // kEffect: the chain's gain stage (the game's distance attenuation, +0x90)
};
constexpr int kPanSpeakerFirst = int(0x80000001u);  // tone pan -20000..-20007 / flag 0x400: a speaker, not an angle

struct StreamInfo {
    bool ready = false;
    int channels = 0;
    int rate = 0;
};

struct Config {
    // reads an install file (stream paths as the banks name them, e.g. "Stream/Music/Global/994_HP_FrontEnd_In.xvag")
    std::function<bool(const std::string& path, Bytes& out)> readFile;
    Bytes hevagTable;  // data/hevag.bin (128 x 4 LE floats; from the user's EBOOT), for the 4 HEVAG streams
    uint32_t randomSeed = 0x2545F491u;
    int interpolation = 1;  // the voices' resampler: 0 linear, 1 cubic B-spline (default)
    // a stream's file read and opened on a loader thread, not under the engine's lock in the mixer: the
    // output device's callback (Render) never waits for a 5-40 MB read; the voice starts once its file is in (the
    // original streams from disc in the background too). Off: read at the grain, as before (the headless / game-clock
    // renders, which must not depend on a thread's timing). readFile must then be safe to call from another thread.
    bool asyncStreams = false;
    // every API call and grain event, one line each (comparisons with the RPCS3 traces); nullptr = off
    std::function<void(const std::string&)> log;
    // off: only the banks' and streams' own messages (loads, what is missing or fails), no line per sound
    bool logSounds = true;
};

bool Init(const Config& cfg);
void Shutdown();
bool Initialized();
// what the engine holds now (--leak-check): handlers (sounds) in use, block voices in use, stream voices, banks, cached files
struct Counts { int handlers = 0, voices = 0, streams = 0, banks = 0, files = 0, order = 0; size_t fileBytes = 0; };
Counts GetCounts();

// banks (snd_BankLoadFromMemEx 0x4d9fd0, unload 0x4da214); `name` is only for logs and lookups by name
BankHandle BankLoad(Bytes sbxf, const std::string& name);
void BankUnload(BankHandle b);
BankHandle FindBank(const std::string& name);
int BankSoundCount(BankHandle b);                                   // 0x4da3b0
std::string BankSoundName(BankHandle b, int index);                 // 0x4da44c
bool BankSoundLoops(BankHandle b, int index);                       // 0x4dad70 -> 0x4dcadc: the sound record's flag bit 0 (+6)
int BankFindSound(BankHandle b, const std::string& name);           // by name (case-insensitive), -1 if none
std::string BankName(BankHandle b);

// sounds
SoundHandle PlaySound(BankHandle b, int index, const PlayParams* params = nullptr);   // 0x4da788
SoundHandle PlaySoundByName(BankHandle b, const std::string& name, const PlayParams* params = nullptr);
bool SetSoundParams(SoundHandle h, const PlayParams& p);                             // 0x4daa6c
void StopSound(SoundHandle h, bool immediate = false);                                // 0x4da998 (mode 1 / 0)
bool IsSoundAlive(SoundHandle h);                                                     // 0x4da6b8
void PauseSound(SoundHandle h);                                                       // 0x4da718
void ContinueSound(SoundHandle h);                                                    // 0x4da648
bool SetSoundReg(SoundHandle h, int reg, int8_t value);                               // 0x4d9940: reg 1..4
int8_t GetSoundReg(SoundHandle h, int reg);
void SetGlobalReg(int reg, int8_t value);                                             // grain regs -1..-64
int8_t GetGlobalReg(int reg);
int ChildCount(SoundHandle h);                                                        // 0x4dae68
SoundHandle Child(SoundHandle h, int i);                                              // 0x4daed0
StreamInfo GetStreamInfo(SoundHandle stream);                                         // 0x502024
float StreamPosition(SoundHandle stream);                                             // 0x501ca0: seconds
float StreamLength(SoundHandle stream);   // the stream's whole length in seconds (0: not open yet)
void StopAll();
// An outside PCM source mixed straight onto the output beside the sound programs (Sly 4's Bink movie audio: the
// original's Bink plays its tracks on its own output at the volume the game gives it, not through SCREAM's groups or
// master). Read on the audio thread, so the source must be thread-safe; a Read() short of `frames` is an underrun
// (silence), the source ends when Stop is called. Mono goes to both sides, stereo to left / right; other rates than
// 48 kHz are resampled linearly. 0: the engine is not up.
uint32_t PlayExternal(std::shared_ptr<PcmSource> source, float volume);
void SetExternalVolume(uint32_t id, float volume);
void StopExternal(uint32_t id);
// stream roots (snd 0x4d9b4c; a stream record's +0x20 picks one): 0 "Audio", 1 "Audio/Stream/Music",
// 2 "Audio/Stream/VO/<language>" (SoundMgr init 0x3164e0 / 0x3169f0)
void SetStreamRoot(int index, const std::string& path);

// groups (pause / continue by mask 0x4d9bf8 / 0x4d9cdc), volumes, time scale (0xd2b710)
void PauseGroups(uint32_t mask);
void ContinueGroups(uint32_t mask);
void StopGroups(uint32_t mask);
void SetGroupVolume(int group, float v);
float GroupVolume(int group);
void SetGroupTimeScale(int group, float scale);
void SetMasterVolume(float v);
void SetReverb(float wet, float roomSize);  // the aux bus (SoundZones' REVERB column); 0 = off
// A Boomrang reverb buss preset (Audio/Sly4.bus, BXL2: BussPresets > Preset > BRB > ReverbBuss > Preset / Output; CRC-32
// names): levels in dB, times in ms, frequencies in Hz. snd_bfgApplyBussPresetByName puts it on the reverb buss.
struct ReverbPreset {
    std::string name;
    float wetLevel = -100;          // WetLevel
    float reflectionsLevel = -100;  // ReflectionsLevel
    float reflectionsDelay = 0;     // ReflectionsDelayTime (ms)
    float reflectionsSpread = 0;    // ReflectionsDelaySpread (s)
    float reflectionsAbsorption = 20000;  // ReflectionsAbsorption (Hz)
    float reverbTime = 0;           // ReverbTime (ms, to -60 dB)
    float reverbLevel = -100;       // ReverbLevel
    float reverbAbsorption = 20000; // ReverbAbsorption (Hz)
    float diffusion = 1;            // ReverbDiffusion (0..1)
    float lowPass = 20000, highPass = 0;  // ReverbLowPass / ReverbHighPass (Hz)
    float outputLevel = 0;          // Output > Level
};
void SetReverbPreset(const ReverbPreset* p);   // nullptr: the buss off
// The radio speaker effect (Sly 4 FUN_00441d88 / FUN_00448750: the sounds of one group, the radio VO group 30): a
// low-pass then a high-pass stage (resonance = the filter's Q) and a compressor; Tuning's Audio.SpeakerEffect.*.
struct SpeakerEffect {
    int group = -1;                       // -1: off
    float lpfHz = 2400, lpfQ = 1.5f, hpfHz = 750, hpfQ = 1.5f;
    float thresholdDb = -4, ratio = 4, attackMs = 5, releaseMs = 250, makeUpDb = -7.5f, passThruDb = -100;
};
void SetSpeakerEffect(const SpeakerEffect& e);

// master volume duckers (snd_SetMasterVolumeDucker 0x4d9e78 / 0x4f2a58; grain 10)
struct Ducker {
    int group = 0;            // the group whose sounds duck the others (not ducked by it)
    uint32_t mask = 0;        // the groups ducked
    float amount = 1.0f;      // the gain they are ducked to
    float attack = 0.1f, release = 0.1f;  // seconds
};
void SetDucker(int slot, const Ducker* d);  // nullptr removes (released)

// helpers the game calls
int DopplerPitch(float speedTowardListener);  // 0x4dbec8: 1536 * log2(340.2 / (340.2 - v))

// mixing: interleaved stereo float, 48 kHz
void Render(float* out, int frames);

// debug / tools
struct Stats {
    int voices = 0, handlers = 0, streams = 0;
    uint64_t ticks = 0;
};
Stats GetStats();

}  // namespace scream
