#pragma once
// Spatial sound playback on the shared SCREAM mixer. Sound definitions are indexed by XMB name hash and
// describe distance, volume curves, low-pass filtering and the distance register for each bank sound.
// Reference addresses in the implementation refer to the Hackpack observations in Bentley-Release/notes/AUDIO.md.
#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "scream.h"

namespace ape::audio {

using Bytes = std::vector<uint8_t>;
struct Vec3 {
    float x = 0, y = 0, z = 0;
};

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
    std::string voiceStreamRoot;                                       // empty keeps the mixer default
    bool openOutput = true;                                            // SDL2 output
    std::string outputDevice;                                          // the Audio Output setting ("" default)
    std::function<void(const std::string&)> log;
    bool logBankSounds = false;
    bool logSounds = true;                                             // a line for every sound, mix state and zone
};

// Initialize the mixer and optional output. The caller loads banks, mix states and zones.
bool Init(const InitParams& p);
void Shutdown();
void Update(float dt);                       // per frame (0x3193e8): 3D of the live sounds, mix-state fades

// banks (Levels_Audio.xmb <SoundFile Name= BankID=>; SoundMgr::LoadMiddlewareBank 0x31c25c)
bool LoadBank(const std::string& path, const std::string& bankId);
bool LoadBankFromMemory(Bytes sbxf, const std::string& bankId);  // a cooked level's SBKD bank
void UnloadBank(const std::string& bankId);
const SoundDef* FindSound(const std::string& name);
const SoundDef* FindSoundByHash(uint32_t hash);
// Playback also accepts the bank's optional '.' and '~' name markers.
const SoundDef* FindSoundForPlayback(const std::string& name);
SoundDef* EditSound(const std::string& name);  // (the game's XMB overrides: falloff, distances)

// sounds
Handle Play(const SoundDef* def, const PlayRequest& req = {});   // 0x311eb0
Handle PlayByName(const std::string& name, const PlayRequest& req = {});
void Stop(Handle h, bool immediate = false);                     // 0x310c60
bool IsPlaying(Handle h);                                        // 0x310ba4 / 0x3109d0
void SetCulling(bool on);   // PTR_DAT_00d059dc: 3D sounds past their cut-off stop (looping ones go virtual); on by default
// Tuning's Audio.GlobalLPFMaxFrequency (a 3D sound's low-pass at the near end of its curve, Sly 4 DAT_010b0358 /
// Hackpack DAT_00e95018) and Audio.GlobalLPFResonance (the Q of every sound's filter slot 1, DAT_010b03a8 /
// DAT_00e94df8); both games' defaults and Tuning files: 23999 Hz, 0.1
void SetGlobalLowpass(float maxHz, float resonance);
// A repeated cue preserves active playback unless force is set. The optional
// playback callback lets hosts keep their existing sound lookup and tracing.
Handle SetMusic(const char* name, bool force, Handle (*play)(const char*) = nullptr);
// Sly 4's music requests (FUN_00449e68, run by FUN_0044a990 every frame; off by default: the Hackpack starts its music
// at once). A request waits for UpdateMusic: the same cue again is dropped unless forced; else the cue playing stops,
// killed (the action's h_83f172b0 = 0) or released (1), and the new one starts in the same update, unless the old one
// still has more than 4 started streams: then the new one waits until the old one has gone, plus 0.1 s.
void EnableMusicRequests(bool on);
void RequestMusic(const char* name, bool force, bool release);
void UpdateMusic(float dt);
// The multistate music (Sly 4; off by default, the Hackpack does not use it): a music bank's SNED chunk gives each
// cue a table of its three layer registers per state change; the game feeds the player's sneak / alert inputs.
struct MultistateTable {   // [from][to][register 1..3]: the value and the seconds to reach it
    std::array<float, 27> value, time;
    MultistateTable() { value.fill(127.0f), time.fill(0.0f); for (int k = 2; k < 27; k += 3) time[size_t(k)] = 1.0f; }  // (the EBOOT's default, 0xae4478)
};
struct MultistateTuning {  // Tuning's Audio.MultistateMusic.*
    float sneakIncrement = 100, sneakDecay = 20, sneakTurnOn = 65, sneakTurnOff = 35;
    float exciteIncrement = 100, exciteDecay = 20, exciteTurnOn = 65, exciteTurnOff = 35;
};
void EnableMultistateMusic(bool on, const MultistateTuning& t);
void SetMultistateActive(bool on);
// FUN_0044a8c8 (the directors' h_851bfaa6): multistate register `index` (0..2 = registers 1..3) to `value`, reached
// over `seconds` (at once when <= 0)
void SetMusicRegister(int index, float value, float seconds);
void UpdateMultistateMusic(float dt, bool sneaking, bool excited);
int MultistateState();
void StopMusic();
void StopMusic(bool release);   // FUN_00449e30 -> FUN_00443444: release (mode 0) or kill (mode 1); the request dropped
void StopNonMusic();
// FUN_0044d208 (the directors' h_e7024843 ExclusivityGroup): the group's current sound killed (FUN_00443444 mode 1);
// false when none of that group is live
bool StopExclusivityGroup(uint32_t group);
// FUN_0044cf08 (h_e7024843 SoundGroup): every live sound of that group ("SFX" 0, "Music" 1, "Dialog" 2) killed. (The
// original keeps a queued stream whose start is still pending unless the action's h_06fa4b5f is set; not ported.)
void StopGroup(int group);
void ResetMixStates();   // no mix state active, every group at full (FUN_00317718 at a level switch, via 0x314a50)
void SetPosition(Handle h, const Vec3& pos, const Vec3& vel = {});
void SetVolume(Handle h, float v);
void SetPitch(Handle h, float pitchMod);
void SetBend(Handle h, float bend);                              // 0x31aa48 (Spark Runner's rolling sound)
void SetRegister(Handle h, int reg, int8_t value);               // 0x318864 (reg 1..4)
float StreamPosition(Handle h);                                  // 0x311930 (music sync)
float StreamLength(Handle h);   // a streamed sound's whole length in seconds (0: not open yet / not a stream)
scream::SoundHandle ScreamHandle(Handle h);
// the game's live sounds (slots in use), the sound definitions, the banks (--leak-check)
void Counts(int* live, int* defs, int* banks);

void SetListener(const Listener& l);
// more ears (several views of one world, each with its own camera): a 3D sound is heard from the ear nearest to it
// (its distance, that ear's pan); empty (the default): the listener alone
void SetExtraListeners(std::vector<Listener> ears);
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
// the reverb buss presets (Audio/Sly4.bus, BXL2); a zone's REVERB names one. Without them a zone's reverb is a generic room.
int LoadBusPresets(const Bytes& bxl2);
// the zone's trigger volume (Sly 4 FUN_00442c30: the current zone's trigger, zone +0x70): a 3D sound whose source is
// outside it is occluded (the zone's Occlude Volume Scale / Occlude LP Freq); sounds inside it, and every sound of a
// zone without a volume, are not. A box: rotation (x y z w) and position, lo / hi in its space.
struct ZoneVolume {
    float rot[4]{0, 0, 0, 1};
    Vec3 pos, lo, hi;
};
bool SetSoundZone(const std::string& name, const ZoneVolume* volume = nullptr);
int GroupIndex(const std::string& name);  // "SFX" 0, "Music" 1, "Dialog" 2, ...

// 3D (0x30fcb0), exposed for tests: the request's position relative to the listener -> volume, pan, ...
struct Spatial {
    float distance = 0, volume = 1, send = 1, lowpassHz = 23999;
    int pan = 0, elevation = 0, pitchMod = 0;
};
Spatial Compute3D(const SoundDef& def, const Listener& l, const Vec3& pos, const Vec3& vel, bool doppler);

}  // namespace ape::audio
