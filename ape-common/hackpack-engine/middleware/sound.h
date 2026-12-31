#pragma once
// The game's SoundMgr (0x3140xx-0x31c2xx) as the port's game code calls it, named after the game's use. Built with
// ape-audio (ape-common/audio, notes/AUDIO.md) it forwards to the shared sound library; without it (or with
// BENTLEY_AUDIO=0 in the environment) it is silent but still opens the files the original opens at boot, in the same
// order, so the boot trace compares with RPCS3 either way.
#include <cstdint>
#include <string>
#include <vector>

namespace snd {

// SoundMgr init (0x3169f0, run from GameApp::Init): the bus layout (Audio/Sly4.bus), the sound zones and mix states
// (Audio/Global/*.xmb) and the music bank (Audio/Load/MUS_HPack.sbnk)
void SoundMgr_Init(const char* languageFolder);
// as a guest in another game (hackpack_guest.h): the host's audio output and mixer are running already
void SoundMgr_InitGuest(const char* languageFolder);
void SoundMgr_Update(float dt);            // FUN_003193e8 (per frame)
void SoundMgr_Pause(bool paused);          // FUN_00319c30 (every group but the UI's, as during the original's loads)
void SoundMgr_Shutdown();
bool SoundMgr_Active();                    // a real output (false: silent build / no device)
// the PC options (Settings.ini [Audio], notes/QOL.md): the player's volumes (0..1: the effects, music and dialogue
// groups; the Options pages' sliders) and the output device ("" the system default; a missing one plays on the default
// and is taken again when it is back)
void SoundMgr_SetUserVolumes(float sfx, float music, float dialogue);
void SoundMgr_SetOutputDevice(const std::string& device);

using BankId = uint32_t;                   // the bank's name hash
bool SoundMgr_LoadBank(const char* path);  // SoundMgr::LoadMiddlewareBank 0x31c25c (an install file; BankID = its name)
// a level's bank (the cooked pack's SBKF: SBKH the bank's path, SBKD its data); already loaded banks are kept
bool SoundMgr_LoadBankData(const std::string& path, std::vector<uint8_t> data);
void SoundMgr_PlayEvent(uint32_t eventHash);
void SoundMgr_SetMixState(uint32_t mixStateHash, float crossfade);
bool SoundMgr_SetMixStateByName(const char* name, float crossfade);
bool SoundMgr_ActivateMixState(const char* name, bool on, float crossfade);   // (the directors' ActivateMixState)
bool SoundMgr_SetSoundZone(const char* name);
// PTR_DAT_00d059dc: 3D sounds past their cut-off stopped (looping ones kept virtual, ape::audio::SetCulling); on by
// default and in the minigames (the SoundMgr's level calls), off in the FrontEnd (its mechanic's start, C8e1b48::vf5c)
void SoundMgr_SetCulling(bool on);
// a level's end (the FrontEnd into a minigame, back): every live sound stopped but the music (the original stops the
// FrontEnd's ambient, cabinet and characters' sounds at the switch: RPCS3 sfx1's six stops before System Cracker loads)
void SoundMgr_StopLevelSounds();
const char* SoundMgr_SoundZone();          // the zone last set ("" none)

// sounds (0x311eb0 play, 0x310c60 stop): by the sound's name ("Cracker_Shoot"; a leading '.' or '~' of the scripts'
// names is the bank-local / looping marker and is ignored), 3D when pos is given. 0 = nothing started.
using Handle = uint32_t;
Handle SoundMgr_Play(const char* name, const float* pos = nullptr, float volume = 1.0f, uint32_t exclusivityGroup = 0,
                     int exclusivityPriority = 0);
void SoundMgr_Stop(Handle h, bool immediate = false);
bool SoundMgr_IsPlaying(Handle h);
void SoundMgr_SetPosition(Handle h, const float pos[3]);
void SoundMgr_SetVolume(Handle h, float volume);
// a sound's ambient volume settings (its bank's SPMD record): the fade distances outside the trigger's box (+x +y +z,
// -x -y -z) and the volume curve; false if there is no such sound
bool SoundMgr_AmbientSettings(const char* name, float extents[6], float* curve);
void SoundMgr_SetRegister(Handle h, int reg, int value);   // 0x318864
void SoundMgr_SetBend(Handle h, float bend);               // 0x31aa48: the pitch bend, -1..1 of the tone's bend range
void SoundMgr_SetGlobalRegister(int reg, int value);       // 0x31acf0 (Director SetSoundRegister Global="1")
void SoundMgr_SetListener(const float pos[3], const float forward[3], const float up[3]);
// the level's music (Director SetMusic Music="MUS_SystemCracker"): one music sound at a time
void SoundMgr_SetMusic(const char* name, bool force);
void SoundMgr_StopMusic();
// the sounds started (name, frame), for the comparisons with the original's snd_PlaySound calls (--boot-trace)
const std::vector<std::string>& SoundMgr_PlayLog();   // (the last 2048..4096)
// what the sound system holds (--leak-check): the game's live sounds, SCREAM's handlers / voices / streams, the sound
// definitions and banks, the cached stream files, the play log's lines
struct SoundCounts { int live = 0, handlers = 0, voices = 0, streams = 0, defs = 0, banks = 0, files = 0, order = 0; size_t log = 0, fileBytes = 0; };
SoundCounts SoundMgr_Counts();

} // namespace snd
