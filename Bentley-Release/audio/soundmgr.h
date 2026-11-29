#pragma once
// The game's SoundMgr (EBOOT 0x30f000-0x31e000) on our SCREAM: what the Hackpack's game code calls to play, move
// and stop sounds, set the listener, registers (music states), mix states, sound zones and volumes. hp-engine's
// middleware/sound.h forwards to this (notes/AUDIO.md "Wiring"). Addresses are the original's.
//
// Sound definitions (0x319e68): one per bank sound, found by the XMB name hash of the sound's name (0x30f2ac), with
// the 3D parameters the game keeps per sound (min / max distance, curves, low-pass, distance register).
#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "scream.h"

namespace hpaudio {

using Bytes = std::vector<uint8_t>;
struct Vec3 {
    float x = 0, y = 0, z = 0;
};

uint32_t XmbHash(const char* s);  // 0x434a58 (Xmb_HashName): h = h * 31 + toupper(c)

struct SoundDef {          // the game's 0x70-byte sound definition
    uint32_t nameHash = 0;
    std::string name, bankId;
    scream::BankHandle bank = 0;
    int index = -1;        // +0x54
    // the defaults are the SoundMgr's "Default" definition (0xe94920, set in SoundMgr init 0x3169f0; peeked in
    // RPCS3); a bank's SPMD chunk (the per-sound parameters, LoadBankFromMemory) overrides them per sound
    float minDist = 40, maxDist = 60;        // +0x08 / +0x0c (equal: not attenuated)
    float volCurve = 1;                      // +0x10: 1 - t^curve
    float sendRange = 1, sendCurve = 1;      // +0x14 / +0x18: the reverb send's fall-off
    float lowpassFar = 23999, lowpassCurve = 1;  // +0x1c / +0x20: the far low-pass (23999 = none)
    float distPerReg = 1;                    // +0x24: distance -> local register 2 (0..127), 0 = off
    float maxAudible = 60;                   // +0x28: farther, a 3D sound does not start
    float extents[6]{};                      // SPMD: an ambient volume's fade distances (+x +y +z, -x -y -z)
    bool listenerZone = false;               // +0x50
    int maxInstances = 0;                    // +0x5c
    bool looping = false;                    // +0x64: started even when inaudible
    int group = 0;                           // +0x68
};

struct Listener {
    Vec3 pos, forward{0, 0, -1}, up{0, 1, 0}, vel;
};

struct PlayRequest {         // the float[0x11] request of 0x311eb0
    enum : uint32_t { kNoDuplicate = 1, k3D = 2, kVolume = 4, kDoppler = 8 };
    uint32_t flags = 0;
    Vec3 pos, vel;
    float volume = 1;        // [8]
    float pitchMod = 0;      // [10]: 1536 = an octave
    float bend = 0;          // SndPlayParams bend (mask 2, +0x20): -1..1 of the tone's bend range (0x31aa48)
    bool hasBend = false;
    int8_t regs[4]{};        // [11], with regMask bits 0..3
    uint32_t regMask = 0;
    uint32_t exclusivityGroup = 0;   // [12]
    int exclusivityPriority = 0;     // [13]
};

using Handle = uint32_t;     // the game's sound handle: slot << 16 | serial (0 = none)

struct InitParams {
    std::function<bool(const std::string& path, Bytes& out)> readFile;  // install files ("Audio/Global/...")
    Bytes hevagTable;                                                  // data/hevag.bin
    std::string language = "English";
    bool openOutput = true;                                            // SDL2 output
    std::string outputDevice;                                          // the Audio Output setting ("" default)
    std::function<void(const std::string&)> log;
};

// SoundMgr init (0x3169f0): the engine, the output, Audio/Global/MixStates + SoundZones (rows from the XMB
// spreadsheets: hp-engine reads the XMB), the music bank Audio/Load/MUS_HPack.sbnk
bool Init(const InitParams& p);
void Shutdown();
void Update(float dt);                       // per frame (0x3193e8): 3D of the live sounds, mix-state fades

// banks (Levels_Audio.xmb <SoundFile Name= BankID=>; SoundMgr::LoadMiddlewareBank 0x31c25c)
bool LoadBank(const std::string& path, const std::string& bankId);
bool LoadBankFromMemory(Bytes sbxf, const std::string& bankId);  // a cooked level's SBKD bank
void UnloadBank(const std::string& bankId);
const SoundDef* FindSound(const std::string& name);
const SoundDef* FindSoundByHash(uint32_t hash);
SoundDef* EditSound(const std::string& name);  // (the game's XMB overrides: falloff, distances)

// sounds
Handle Play(const SoundDef* def, const PlayRequest& req = {});   // 0x311eb0
Handle PlayByName(const std::string& name, const PlayRequest& req = {});
void Stop(Handle h, bool immediate = false);                     // 0x310c60
bool IsPlaying(Handle h);                                        // 0x310ba4 / 0x3109d0
void SetCulling(bool on);   // PTR_DAT_00d059dc: 3D sounds past their cut-off stop (looping ones go virtual); on by default
void StopAllBut(Handle keep);
void ResetMixStates();   // no mix state active, every group at full (FUN_00317718 at a level switch, via 0x314a50)   // every live sound but one stopped (mode 1: a level's sounds when it goes)
void SetPosition(Handle h, const Vec3& pos, const Vec3& vel = {});
void SetVolume(Handle h, float v);
void SetPitch(Handle h, float pitchMod);
void SetBend(Handle h, float bend);                              // 0x31aa48 (Spark Runner's rolling sound)
void SetRegister(Handle h, int reg, int8_t value);               // 0x318864 (reg 1..4)
float StreamPosition(Handle h);                                  // 0x311930 (music sync)
scream::SoundHandle ScreamHandle(Handle h);
// the game's live sounds (slots in use), the sound definitions, the banks (--leak-check)
void Counts(int* live, int* defs, int* banks);

void SetListener(const Listener& l);
void PauseGroups(uint32_t mask);                                 // 0x319c30
void ContinueGroups(uint32_t mask);
void SetUserVolumes(float sfx, float music, float dialog);       // the options menu

// mix states (Audio/Global/MixStates.xmb) and sound zones (SoundZones.xmb): spreadsheet rows, cells as text
void LoadMixStates(const std::vector<std::vector<std::string>>& rows);
bool SetMixState(const std::string& name, float fadeSeconds = 0.5f);
// the directors' ActivateMixState (MixState, activate, CrossfadeDuration): the active states stack; a group takes
// the latest active state's value that sets it, full volume when none does
bool ActivateMixState(const std::string& name, bool on, float fadeSeconds);
bool SetMixStateByHash(uint32_t nameHash, float fadeSeconds = 0.5f);
void LoadSoundZones(const std::vector<std::vector<std::string>>& rows);
bool SetSoundZone(const std::string& name);
int GroupIndex(const std::string& name);  // "SFX" 0, "Music" 1, "Dialog" 2, ...

// 3D (0x30fcb0), exposed for tests: the request's position relative to the listener -> volume, pan, ...
struct Spatial {
    float distance = 0, volume = 1, send = 1, lowpassHz = 23999;
    int pan = 0, elevation = 0, pitchMod = 0;
};
Spatial Compute3D(const SoundDef& def, const Listener& l, const Vec3& pos, const Vec3& vel, bool doppler);

}  // namespace hpaudio
