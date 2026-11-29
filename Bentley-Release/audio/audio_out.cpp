// SDL2 output of the SCREAM mixer (audio_out.h).
#include "audio_out.h"

#include "scream.h"

#if defined(BENTLEY_AUDIO_SDL2)
#include <SDL2/SDL.h>

#include <vector>

#include "audio_devices.h"
#elif defined(__SWITCH__)
#include "switch/audio_switch.h"
#endif

namespace bentley::audio {

#if defined(BENTLEY_AUDIO_SDL2)
namespace {
SDL_AudioDeviceID s_dev = 0;
cane::audio::DeviceFollower s_follow;
bool s_paused = false;

void Callback(void*, Uint8* stream, int len) {
    scream::Render(reinterpret_cast<float*>(stream), len / int(2 * sizeof(float)));
}

std::vector<std::string> Devices() {
    std::vector<std::string> v;
    const int n = SDL_GetNumAudioDevices(0);
    for (int i = 0; i < n; ++i)
        if (const char* s = SDL_GetAudioDeviceName(i, 0)) v.push_back(cane::audio::cleanName(s));
    return v;
}

bool OpenNamed(const std::string& name) {
    if (s_dev) SDL_CloseAudioDevice(s_dev), s_dev = 0;
    SDL_AudioSpec want{}, have{};
    want.freq = scream::kSampleRate;
    want.format = AUDIO_F32SYS;
    want.channels = 2;
    want.samples = 512;
    want.callback = Callback;
    s_dev = SDL_OpenAudioDevice(name.empty() ? nullptr : name.c_str(), 0, &want, &have, 0);
    if (!s_dev && !name.empty()) s_dev = SDL_OpenAudioDevice(nullptr, 0, &want, &have, 0);
    if (!s_dev) return false;
    SDL_PauseAudioDevice(s_dev, s_paused ? 1 : 0);
    return true;
}
}  // namespace

bool OpenOutput(const std::string& setting) {
    if (!(SDL_WasInit(SDL_INIT_AUDIO) & SDL_INIT_AUDIO) && SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) return false;
    s_follow = {};
    s_follow.wanted = cane::audio::nameFromIni(setting);
    s_follow.step(Devices());
    return OpenNamed(s_follow.open);
}
void CloseOutput() {
    if (s_dev) SDL_CloseAudioDevice(s_dev), s_dev = 0;
}
bool OutputOpen() { return s_dev != 0; }
std::string OutputDevice() { return s_follow.open; }
void PollOutputDevice() {
    if (!s_dev) return;
    if (s_follow.step(Devices())) OpenNamed(s_follow.open);
}
void SetOutputDevice(const std::string& setting) {
    s_follow.wanted = cane::audio::nameFromIni(setting);
    if (s_dev && s_follow.step(Devices())) OpenNamed(s_follow.open);
}
void SetOutputPaused(bool p) {
    s_paused = p;
    if (s_dev) SDL_PauseAudioDevice(s_dev, p ? 1 : 0);
}
#elif defined(__SWITCH__)
namespace {
IXAudio2* engine = nullptr;
IXAudio2SourceVoice* voice = nullptr;
bool paused = false;

struct Buffer {
    std::array<float, 1024> samples{};
};
std::array<Buffer, 3> buffers;

struct MixerCallback final : IXAudio2VoiceCallback {
    void OnBufferEnd(void* context) override { Queue(*static_cast<Buffer*>(context)); }
    void OnVoiceProcessingPassStart(UINT32) override {}
    void OnVoiceProcessingPassEnd() override {}
    void OnStreamEnd() override {}
    void OnBufferStart(void*) override {}
    void OnLoopEnd(void*) override {}
    void OnVoiceError(void*, HRESULT) override {}

    void Queue(Buffer& buffer) {
        scream::Render(buffer.samples.data(), int(buffer.samples.size() / 2));
        XAUDIO2_BUFFER source{};
        source.pAudioData = reinterpret_cast<const BYTE*>(buffer.samples.data());
        source.AudioBytes = sizeof(buffer.samples);
        source.pContext = &buffer;
        voice->SubmitSourceBuffer(&source);
    }
} mixer;
}

bool OpenOutput(const std::string&) {
    if (engine) return true;
    if (FAILED(XAudio2Create(&engine))) return false;
    IXAudio2MasteringVoice* master = nullptr;
    WAVEFORMATEX format{};
    format.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
    format.nChannels = 2;
    format.nSamplesPerSec = scream::kSampleRate;
    format.nBlockAlign = 2 * sizeof(float);
    format.nAvgBytesPerSec = format.nSamplesPerSec * format.nBlockAlign;
    format.wBitsPerSample = 32;
    if (FAILED(engine->CreateMasteringVoice(&master)) ||
        FAILED(engine->CreateSourceVoice(&voice, &format, 0, XAUDIO2_DEFAULT_FREQ_RATIO, &mixer))) {
        CloseOutput();
        return false;
    }
    for (auto& buffer : buffers) mixer.Queue(buffer);
    if (!paused) voice->Start();
    return true;
}
void CloseOutput() {
    if (engine) engine->Release();
    engine = nullptr;
    voice = nullptr;
}
bool OutputOpen() { return engine != nullptr; }
std::string OutputDevice() { return {}; }
void PollOutputDevice() {}
void SetOutputDevice(const std::string&) {}
void SetOutputPaused(bool p) {
    paused = p;
    if (voice) {
        if (paused) voice->Stop();
        else voice->Start();
    }
}
#else
bool OpenOutput(const std::string&) { return false; }
void CloseOutput() {}
bool OutputOpen() { return false; }
std::string OutputDevice() { return {}; }
void PollOutputDevice() {}
void SetOutputDevice(const std::string&) {}
void SetOutputPaused(bool) {}
#endif

}  // namespace bentley::audio
