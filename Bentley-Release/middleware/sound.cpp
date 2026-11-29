// The game's SoundMgr on our SCREAM (Bentley-Release/audio, notes/AUDIO.md "Wiring"). The boot reads what the
// original's SoundMgr reads (same files, same order: the boot trace); with bentley_audio linked those files then go
// to hpaudio (mix states, sound zones, the music bank) and the game's calls play. Without it, or with BENTLEY_AUDIO=0,
// everything here is silent.
#include "sound.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>

#include "../ape/ape.h"
#include "../ape/apefs.h"
#include "../ape/core.h"
#include "../ape/xmb.h"
#include "../ape/headless.h"
#if BENTLEY_AUDIO
#include <vector>

#include "audio_out.h"
#include "scream.h"
#include "soundmgr.h"
#endif

namespace snd {

namespace {
std::vector<std::string> g_log;
#if BENTLEY_AUDIO
bool g_on = false;
hpaudio::Handle g_music = 0;
std::string g_musicName;

// a Workbook XMB (Excel's XML spreadsheet: Worksheet > Table > Row > Cell [ss:Index] > Data) as rows of text cells
std::vector<std::vector<std::string>> workbookRows(const ape::XmbDoc& doc) {
    std::vector<std::vector<std::string>> rows;
    const uint32_t kIndex = ape::HashName("ss:Index");
    for (uint32_t r = 0; r < doc.RootCount(); ++r) {
        const ape::XmbNode wb = doc.Root(r);
        for (ape::XmbNode ws = wb ? wb.FirstChild("Worksheet") : ape::XmbNode(); ws; ws = ws.NextSibling("Worksheet"))
            for (ape::XmbNode t = ws.FirstChild("Table"); t; t = t.NextSibling("Table"))
                for (ape::XmbNode row = t.FirstChild("Row"); row; row = row.NextSibling("Row")) {
                    std::vector<std::string> cells;
                    for (ape::XmbNode c = row.FirstChild("Cell"); c; c = c.NextSibling("Cell")) {
                        int32_t idx = 0;
                        if (c.GetInt(kIndex, &idx, 0) == 0 && idx > 0)
                            while (int32_t(cells.size()) < idx - 1) cells.emplace_back();
                        const ape::XmbNode d = c.FirstChild("Data");
                        const char* text = d ? d.Text() : nullptr;
                        cells.emplace_back(text ? text : "");
                    }
                    rows.push_back(std::move(cells));
                }
    }
    return rows;
}
std::string bankIdOf(const std::string& path) {
    size_t s = path.find_last_of("/\\");
    std::string n = s == std::string::npos ? path : path.substr(s + 1);
    if (const size_t d = n.find('.'); d != std::string::npos) n.resize(d);
    return n;
}
const char* stripMarker(const char* name) {
    while (name && (*name == '.' || *name == '~')) ++name;
    return name;
}
// BENTLEY_AUDIO_CLOCK=game (the default in the headless mode; =device the default elsewhere): no output device, the
// mixer rendered on the game's clock (dt x 48 kHz per frame, from SoundMgr_Update) and discarded. With an output
// device the mixer runs on SDL's audio thread in real time, so a voice line ends after N wall-clock seconds: the game
// events that wait for it (the stages' "Since_Where" prompts after the computer's voice) then come at a frame that
// depends on how fast the frames are made. On the game's clock a --fixed-step run is the same frame for frame on
// any machine and renderer.
bool gameClockAudio() {
    static const bool on = [] {
        const char* e = std::getenv("BENTLEY_AUDIO_CLOCK");
        if (e && *e) return std::strcmp(e, "game") == 0;
        return ape::Headless();
    }();
    return on;
}
// BENTLEY_AUDIO_WAV=FILE (with the game's clock): the mixed output written to a 16-bit stereo 48 kHz WAV, for the
// comparisons with RPCS3's audio dump (tools/hackpack/hp_audio_compare.py); never a device
FILE* g_wav = nullptr;
uint32_t g_wavFrames = 0;
void wavHeader() {
    const uint32_t data = g_wavFrames * 4, riff = 36 + data, fmt = 16, rate = scream::kSampleRate, bps = rate * 4;
    const uint16_t pcm = 1, ch = 2, align = 4, bits = 16;
    std::fseek(g_wav, 0, SEEK_SET);
    std::fwrite("RIFF", 1, 4, g_wav), std::fwrite(&riff, 4, 1, g_wav), std::fwrite("WAVEfmt ", 1, 8, g_wav);
    std::fwrite(&fmt, 4, 1, g_wav), std::fwrite(&pcm, 2, 1, g_wav), std::fwrite(&ch, 2, 1, g_wav), std::fwrite(&rate, 4, 1, g_wav);
    std::fwrite(&bps, 4, 1, g_wav), std::fwrite(&align, 2, 1, g_wav), std::fwrite(&bits, 2, 1, g_wav);
    std::fwrite("data", 1, 4, g_wav), std::fwrite(&data, 4, 1, g_wav);
    std::fseek(g_wav, 0, SEEK_END);
}
void captureWav(const float* s, int frames) {
    static bool tried = false;
    if (!tried) {
        tried = true;
        if (const char* e = std::getenv("BENTLEY_AUDIO_WAV"); e && *e)
            if ((g_wav = std::fopen(e, "wb"))) wavHeader();
    }
    if (!g_wav) return;
    int16_t pcm[1024];
    for (int i = 0; i < frames * 2 && i < 1024; ++i) {
        const float v = s[i] < -1 ? -1 : s[i] > 1 ? 1 : s[i];
        pcm[i] = int16_t(v * 32767);
    }
    std::fwrite(pcm, 2, size_t(frames) * 2, g_wav);
    g_wavFrames += uint32_t(frames);
    if (g_wavFrames % (512 * 94) == 0) wavHeader();   // (about once a second: a killed run keeps a valid file)
}
#endif
} // namespace

void SoundMgr_Init(const char* languageFolder) {
    // the order of the original's boot (RPCS3 trace): the bus file, the zones, the mix states, the music bank
    ape::ApeFile_LoadWhole("Audio/Sly4.bus");
    ape::XmbDoc zones("Audio\\Global\\SoundZones.xml");
    zones.Load();
    ape::XmbDoc mix("Audio\\Global\\MixStates.xml");
    mix.Load();
#if BENTLEY_AUDIO
    const char* env = std::getenv("BENTLEY_AUDIO");
    if (!(env && std::strcmp(env, "0") == 0)) {
        hpaudio::InitParams p;
        p.readFile = [](const std::string& path, hpaudio::Bytes& out) {
            auto f = ape::Fs().Open(path, "rb");
            if (!f) return false;
            out = f->Data();
            return true;
        };
        // the HEVAG predictor table the installer copies from the user's executable (data/hevag.bin)
        std::error_code ec;
        const std::filesystem::path table = ape::Fs().Root() / "data" / "hevag.bin";
        if (std::filesystem::exists(table, ec))
            if (FILE* f = std::fopen(table.string().c_str(), "rb")) {
                p.hevagTable.resize(size_t(std::filesystem::file_size(table, ec)));
                p.hevagTable.resize(std::fread(p.hevagTable.data(), 1, p.hevagTable.size(), f));
                std::fclose(f);
            }
        p.language = languageFolder ? languageFolder : "English";
        p.log = [](const std::string& s) { ape::Log("%s", s.c_str()); };
        p.openOutput = !gameClockAudio();
        p.outputDevice = ape::Config().audioOutput;   // ([Audio] Output Device)
        g_on = hpaudio::Init(p);
        if (g_on) {
            auto rows = workbookRows(mix);
            if (!rows.empty() && !rows[0].empty()) rows[0].erase(rows[0].begin());   // the header row's label cell
            hpaudio::LoadMixStates(rows);
            hpaudio::LoadSoundZones(workbookRows(zones));
            const float* v = ape::Config().volumes;
            hpaudio::SetUserVolumes(v[0], v[1], v[2]);
        }
    }
#else
    (void)languageFolder;
#endif
    SoundMgr_LoadBank("Audio\\Load\\MUS_HPack.sbnk");
}

void SoundMgr_SetUserVolumes(float sfx, float music, float dialogue) {
    float* v = ape::Config().volumes;
    v[0] = sfx, v[1] = music, v[2] = dialogue;
#if BENTLEY_AUDIO
    if (g_on) hpaudio::SetUserVolumes(sfx, music, dialogue);
#endif
}

void SoundMgr_SetOutputDevice(const std::string& device) {
    ape::Config().audioOutput = device;
#if BENTLEY_AUDIO
    if (g_on && !gameClockAudio()) bentley::audio::SetOutputDevice(device);
#endif
}

void SoundMgr_Update(float dt) {
#if BENTLEY_AUDIO
    if (g_on) hpaudio::Update(dt);
    if (g_on && !gameClockAudio()) {
        // (the chosen output device unplugged / plugged in again: checked about once a second)
        static float poll = 0;
        if ((poll += dt) >= 1.0f) poll = 0, bentley::audio::PollOutputDevice();
    }
    if (g_on && gameClockAudio() && dt > 0) {
        // (the mixer on the game's clock: the SDL callback's 512-frame blocks, the remainder carried to the next frame)
        static double pending = 0;
        static std::vector<float> block(512 * 2);
        pending += double(dt) * scream::kSampleRate;
        while (pending >= 512) {
            scream::Render(block.data(), 512);
            captureWav(block.data(), 512);
            pending -= 512;
        }
    }
#else
    (void)dt;
#endif
}

void SoundMgr_Pause(bool paused) {
#if BENTLEY_AUDIO
    if (!g_on) return;
    uint32_t mask = 0xffffffffu;
    const int ui = hpaudio::GroupIndex("UI");
    if (ui >= 0) mask &= ~(1u << ui);
    if (paused) hpaudio::PauseGroups(mask);
    else hpaudio::ContinueGroups(mask);
#else
    (void)paused;
#endif
}

void SoundMgr_Shutdown() {
#if BENTLEY_AUDIO
    if (g_wav) wavHeader(), std::fclose(g_wav), g_wav = nullptr;
    if (g_on) hpaudio::Shutdown();
    g_on = false;
#endif
}

bool SoundMgr_Active() {
#if BENTLEY_AUDIO
    return g_on;
#else
    return false;
#endif
}

bool SoundMgr_LoadBank(const char* path) {
    auto f = ape::ApeFile_LoadWhole(path);
    if (!f) return false;
#if BENTLEY_AUDIO
    if (g_on) return hpaudio::LoadBankFromMemory(f->Data(), bankIdOf(path));
#endif
    return true;
}

bool SoundMgr_LoadBankData(const std::string& path, std::vector<uint8_t> data) {
#if BENTLEY_AUDIO
    if (!g_on) return false;
    return hpaudio::LoadBankFromMemory(std::move(data), bankIdOf(path));
#else
    (void)path, (void)data;
    return false;
#endif
}

void SoundMgr_PlayEvent(uint32_t eventHash) {
#if BENTLEY_AUDIO
    if (g_on)
        if (const hpaudio::SoundDef* d = hpaudio::FindSoundByHash(eventHash)) hpaudio::Play(d);
#else
    (void)eventHash;
#endif
}

void SoundMgr_SetMixState(uint32_t h, float fade) {
#if BENTLEY_AUDIO
    if (g_on) hpaudio::SetMixStateByHash(h, fade);
#else
    (void)h, (void)fade;
#endif
}
bool SoundMgr_SetMixStateByName(const char* name, float fade) {
#if BENTLEY_AUDIO
    return g_on && name && hpaudio::SetMixState(name, fade);
#else
    (void)name, (void)fade;
    return false;
#endif
}
bool SoundMgr_ActivateMixState(const char* name, bool on, float fade) {
#if BENTLEY_AUDIO
    return g_on && name && hpaudio::ActivateMixState(name, on, fade);
#else
    (void)name, (void)on, (void)fade;
    return false;
#endif
}
namespace {
std::string g_zone;
}
const char* SoundMgr_SoundZone() { return g_zone.c_str(); }
void SoundMgr_StopLevelSounds() {
#if BENTLEY_AUDIO
    if (g_on) {
        hpaudio::StopAllBut(g_music);
        // (FUN_00317718, GameApp's level switch: the sound zone none, the mix states reset: the FrontEnd's grid left
        // every group but the dialogue / UI at 0, so System Cracker's music was silent all stage long)
        hpaudio::ResetMixStates();
        hpaudio::SetSoundZone("");
    }
#endif
}
void SoundMgr_SetCulling(bool on) {
#if BENTLEY_AUDIO
    if (g_on) hpaudio::SetCulling(on);
#else
    (void)on;
#endif
}
bool SoundMgr_SetSoundZone(const char* name) {
    if (name) g_zone = name;
#if BENTLEY_AUDIO
    return g_on && name && hpaudio::SetSoundZone(name);
#else
    (void)name;
    return false;
#endif
}

Handle SoundMgr_Play(const char* name, const float* pos, float volume, uint32_t exclusivityGroup, int exclusivityPriority) {
    if (!name || !*name) return 0;
    char line[160];
    std::snprintf(line, sizeof line, "%s @%d", name, ape::Frame());
    // (the last 4096 at most: every sound of a session was kept before, a few MB an hour of play)
    if (g_log.size() >= 4096) g_log.erase(g_log.begin(), g_log.begin() + 2048);
    g_log.emplace_back(line);
    ape::TraceCall("Snd_Play", "%s", line);
#if BENTLEY_AUDIO
    if (!g_on) return 0;
    // (the banks name most sounds with their marker: ".FrontEnd_Intro", "~AMB_Arcade"; the definitions are found
    // by the hash of the whole name, 0x30f2ac; a few callers name them without it)
    const hpaudio::SoundDef* d = hpaudio::FindSound(name);
    if (!d) d = hpaudio::FindSound(stripMarker(name));
    if (!d && name[0] != '.' && name[0] != '~') d = hpaudio::FindSound(std::string(".") + name);
    if (!d && name[0] != '.' && name[0] != '~') d = hpaudio::FindSound(std::string("~") + name);
    if (!d) {
        // (once per name: a sound no loaded bank has; the original logs "fails to find sound" the same way)
        static std::vector<std::string> missing;
        if (missing.size() < 512 && std::find(missing.begin(), missing.end(), name) == missing.end())
            missing.emplace_back(name), ape::Log("SoundMgr: no sound %s in the loaded banks", name);
        return 0;
    }
    hpaudio::PlayRequest r;
    if (pos) r.flags |= hpaudio::PlayRequest::k3D, r.pos = {pos[0], pos[1], pos[2]};
    if (volume != 1.0f) r.flags |= hpaudio::PlayRequest::kVolume, r.volume = volume;
    r.exclusivityGroup = exclusivityGroup;
    r.exclusivityPriority = exclusivityPriority;
    const Handle handle = hpaudio::Play(d, r);
    if (exclusivityGroup)
        ape::TraceCall("Snd_Group", "%s %08x %d %s @%d", name, exclusivityGroup, exclusivityPriority,
                       handle ? "played" : "skipped", ape::Frame());
    return handle;
#else
    (void)pos, (void)volume, (void)exclusivityGroup, (void)exclusivityPriority;
    return 0;
#endif
}
void SoundMgr_Stop(Handle h, bool immediate) {
#if BENTLEY_AUDIO
    if (g_on && h) hpaudio::Stop(h, immediate);
#else
    (void)h, (void)immediate;
#endif
}
bool SoundMgr_IsPlaying(Handle h) {
#if BENTLEY_AUDIO
    return g_on && h && hpaudio::IsPlaying(h);
#else
    (void)h;
    return false;
#endif
}
void SoundMgr_SetPosition(Handle h, const float p[3]) {
#if BENTLEY_AUDIO
    if (g_on && h) hpaudio::SetPosition(h, {p[0], p[1], p[2]});
#else
    (void)h, (void)p;
#endif
}
void SoundMgr_SetVolume(Handle h, float v) {
#if BENTLEY_AUDIO
    if (g_on && h) hpaudio::SetVolume(h, v);
#else
    (void)h, (void)v;
#endif
}
bool SoundMgr_AmbientSettings(const char* name, float ext[6], float* curve) {
#if BENTLEY_AUDIO
    if (!g_on || !name) return false;
    const hpaudio::SoundDef* d = hpaudio::FindSound(name);
    if (!d) d = hpaudio::FindSound(stripMarker(name));
    if (!d) return false;
    for (int k = 0; k < 6; ++k) ext[k] = d->extents[k];
    *curve = d->volCurve;
    return true;
#else
    (void)name, (void)ext, (void)curve;
    return false;
#endif
}
void SoundMgr_SetRegister(Handle h, int reg, int value) {
#if BENTLEY_AUDIO
    if (g_on && h) hpaudio::SetRegister(h, reg, int8_t(value));
#else
    (void)h, (void)reg, (void)value;
#endif
}
void SoundMgr_SetBend(Handle h, float bend) {
#if BENTLEY_AUDIO
    if (g_on && h) hpaudio::SetBend(h, bend);
#else
    (void)h, (void)bend;
#endif
}
void SoundMgr_SetGlobalRegister(int reg, int value) {
#if BENTLEY_AUDIO
    // the scripts number the global registers from 0; SCREAM's grains address them as -1..-64
    if (g_on && reg >= 0 && reg < 64) scream::SetGlobalReg(-(reg + 1), int8_t(value));
#else
    (void)reg, (void)value;
#endif
}
void SoundMgr_SetListener(const float pos[3], const float fwd[3], const float up[3]) {
#if BENTLEY_AUDIO
    if (!g_on) return;
    hpaudio::Listener l;
    l.pos = {pos[0], pos[1], pos[2]}, l.forward = {fwd[0], fwd[1], fwd[2]}, l.up = {up[0], up[1], up[2]};
    hpaudio::SetListener(l);
#else
    (void)pos, (void)fwd, (void)up;
#endif
}
void SoundMgr_SetMusic(const char* name, bool force) {
#if BENTLEY_AUDIO
    if (!name || !*name) return SoundMgr_StopMusic();
    if (!force && g_musicName == name && SoundMgr_IsPlaying(g_music)) return;
    SoundMgr_StopMusic();
    g_musicName = name;
    g_music = SoundMgr_Play(name);
#else
    if (name && *name) SoundMgr_Play(name);
    (void)force;
#endif
}
void SoundMgr_StopMusic() {
#if BENTLEY_AUDIO
    if (g_music) SoundMgr_Stop(g_music);
    g_music = 0;
    g_musicName.clear();
#endif
}
const std::vector<std::string>& SoundMgr_PlayLog() { return g_log; }

SoundCounts SoundMgr_Counts() {
    SoundCounts c;
    c.log = g_log.size();
#if BENTLEY_AUDIO
    if (g_on) {
        hpaudio::Counts(&c.live, &c.defs, &c.banks);
        const scream::Counts s = scream::GetCounts();
        c.handlers = s.handlers, c.voices = s.voices, c.streams = s.streams, c.files = s.files, c.order = s.order, c.fileBytes = s.fileBytes;
    }
#endif
    return c;
}

} // namespace snd
