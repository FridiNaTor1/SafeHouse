// The Wii U's XAudio2 (audio_wiiu.h): platform/switch/audio_switch.cpp's mixer, with the
// output on AX (Cafe OS's sound). The voice and engine code above the output section is the Switch file's, unchanged but for the
// engine lock (std::recursive_mutex for libnx's RMutex).
#include "audio_wiiu.h"
#include "wiiu_runtime.h"

#include <coreinit/cache.h>
#include <coreinit/core.h>
#include <coreinit/time.h>
#include <malloc.h>
#include <coreinit/thread.h>
#include <sndcore2/core.h>
#include <sndcore2/device.h>
#include <sndcore2/voice.h>

#include <chrono>
#include <mutex>
#include <thread>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <random>
#include <type_traits>

namespace
{
constexpr unsigned kFrames = 1024;       // per output buffer (21.3 ms at 48 kHz)
constexpr unsigned kBuffers = 3;
constexpr unsigned kOutputRate = 48000;
constexpr double kFixed = 4294967296.0;  // 32.32 fixed point

// The output device behind an engine.
struct Device
{
    IXAudio2* engine = nullptr;
    std::recursive_mutex lock;
    std::thread thread;
    std::atomic<bool> stop{false};
    std::array<float, kFrames * 2> mix{};
    std::array<float, kFrames * 3> extra{};   // (rear left, rear right, centre)
    std::array<float, kFrames * 2> pad{};     // (the GamePad's own sounds)
};

struct EngineLock
{
    IXAudio2* engine;
    explicit EngineLock(IXAudio2* e) : engine(e) { engine->Lock(); }
    ~EngineLock() { engine->Unlock(); }
    EngineLock(const EngineLock&) = delete;
    EngineLock& operator=(const EngineLock&) = delete;
};

int16_t ToPcm16(float sample)
{
    if (!(sample > -1.0f)) return sample <= -1.0f ? INT16_MIN : 0;   // (NaN: silence)
    if (sample >= 1.0f) return INT16_MAX;
    return int16_t(std::lrint(sample * 32767.0f));
}

// A buffer's play region and loop region, in frames.
struct Region
{
    UINT32 end, loopBegin, loopEnd;
};
Region RegionOf(const XAUDIO2_BUFFER& b, UINT32 blockAlign)
{
    const UINT32 total = b.AudioBytes / blockAlign;
    const UINT32 end = b.PlayLength ? b.PlayBegin + b.PlayLength : total;
    return {end, b.LoopBegin, b.LoopLength ? b.LoopBegin + b.LoopLength : end};
}

// Sample readers: 16-bit PCM inline (989snd's voices, the dialog, the music), the other formats by a switch.
struct Pcm16
{
    static float Read(const WAVEFORMATEX& f, const BYTE* data, UINT32 frame, UINT32 channel)
    {
        int16_t v;
        std::memcpy(&v, data + size_t(frame) * f.nBlockAlign + channel * 2u, 2);
        return float(v) * (1.0f / 32768.0f);
    }
};
struct AnyPcm
{
    static float Read(const WAVEFORMATEX& f, const BYTE* data, UINT32 frame, UINT32 channel)
    {
        const BYTE* p = data + size_t(frame) * f.nBlockAlign + channel * (f.wBitsPerSample / 8u);
        if (f.wFormatTag == WAVE_FORMAT_IEEE_FLOAT)
        {
            float v;
            std::memcpy(&v, p, 4);
            return std::isfinite(v) ? v : 0.0f;
        }
        switch (f.wBitsPerSample)
        {
        case 8: return (int(*p) - 128) * (1.0f / 128.0f);
        case 16: { int16_t v; std::memcpy(&v, p, 2); return float(v) * (1.0f / 32768.0f); }
        case 24:
        {
            int32_t v = int32_t(p[0]) | (int32_t(p[1]) << 8) | (int32_t(p[2]) << 16);
            if (v & 0x800000) v |= int32_t(0xFF000000u);
            return float(v) * (1.0f / 8388608.0f);
        }
        case 32: { int32_t v; std::memcpy(&v, p, 4); return float(double(v) * (1.0 / 2147483648.0)); }
        default: return 0.0f;
        }
    }
};

std::vector<IXAudio2SourceVoice*> g_passVoices;   // (the mixer thread's snapshot of the voices)
std::vector<IXAudio2SubmixVoice*> g_passSubmixes;

bool KnownDestination(IXAudio2* engine, IXAudio2Voice* v)
{
    return v && !v->dead && (v == engine->master ||
                             std::find(engine->submixes.begin(), engine->submixes.end(), v) != engine->submixes.end());
}
std::array<float, 4> DefaultMatrix(UINT32 channels)
{
    // mono: both sides at full level; stereo: left to left, right to right
    return channels == 1 ? std::array<float, 4>{1.0f, 1.0f, 0.0f, 0.0f} : std::array<float, 4>{1.0f, 0.0f, 0.0f, 1.0f};
}
}  // namespace

// ------------------------------------------------------------------------------------------------ voices
HRESULT IXAudio2Voice::SetVolume(float value, UINT32)
{
    if (!std::isfinite(value) || value < 0.0f) return E_INVALIDARG;
    std::lock_guard<std::mutex> levels(levelsLock);
    volume = value;
    return S_OK;
}
void IXAudio2Voice::GetVolume(float* value)
{
    if (!value) return;
    std::lock_guard<std::mutex> levels(levelsLock);
    *value = volume;
}
HRESULT IXAudio2Voice::SetOutputVoices(const XAUDIO2_VOICE_SENDS* outputs)
{
    // (no sends given: the master)
    const unsigned count = outputs ? outputs->SendCount : 1;
    if (count > sends.size() || (outputs && count && !outputs->pSends)) return E_INVALIDARG;
    EngineLock lock(engine);   // (the destinations are the engine's voices)
    std::lock_guard<std::mutex> levels(levelsLock);
    std::array<Send, 4> replacement{};
    for (unsigned i = 0; i < count; ++i)
    {
        IXAudio2Voice* destination = outputs ? outputs->pSends[i].pOutputVoice : engine->master;
        if (destination == this || !KnownDestination(engine, destination)) return E_INVALIDARG;
        replacement[i].destination = destination;
        replacement[i].matrix = DefaultMatrix(channels);
        for (unsigned j = 0; j < sendCount; ++j)   // (a destination kept keeps its levels)
            if (sends[j].destination == destination) replacement[i].matrix = sends[j].matrix;
    }
    sends = replacement;
    sendCount = count;
    return S_OK;
}
HRESULT IXAudio2Voice::SetOutputMatrix(IXAudio2Voice* destination, UINT32 sourceChannels, UINT32 destinationChannels,
                                       const float* levels, UINT32)
{
    if (!levels || sourceChannels != channels || sourceChannels > 2 || destinationChannels != 2) return E_INVALIDARG;
    for (UINT32 i = 0; i < sourceChannels * destinationChannels; ++i)
        if (!std::isfinite(levels[i])) return E_INVALIDARG;
    std::lock_guard<std::mutex> lock(levelsLock);
    if (!destination) destination = sendCount == 1 ? sends[0].destination : engine->master;
    for (unsigned i = 0; i < sendCount; ++i)
        if (sends[i].destination == destination)
        {
            std::copy_n(levels, sourceChannels * destinationChannels, sends[i].matrix.begin());
            return S_OK;
        }
    return E_INVALIDARG;
}
void IXAudio2Voice::GetVoiceDetails(XAUDIO2_VOICE_DETAILS* details)
{
    if (!details) return;
    *details = {};
    details->InputChannels = channels;
    details->InputSampleRate = sampleRate;
}
IXAudio2Voice::Levels IXAudio2Voice::CurrentLevels() const
{
    std::lock_guard<std::mutex> lock(levelsLock);
    return {volume, sends, sendCount, rear, center, front, pad};
}
void IXAudio2Voice::Route(const Levels& levels, float left, float right, unsigned frame, float* master) const
{
    for (unsigned i = 0; i < levels.sendCount; ++i)
    {
        const Send& send = levels.sends[i];
        float* out = levels.pad && engine->pad ? engine->pad
                   : send.destination == engine->master ? master
                   : static_cast<IXAudio2SubmixVoice*>(send.destination)->input.data();
        float* o = out + size_t(frame) * 2;
        const std::array<float, 4>& m = send.matrix;
        float l, r;
        if (channels == 1) l = left * m[0], r = left * m[1];
        else l = left * m[0] + right * m[1], r = left * m[2] + right * m[3];
        if (engine->extra && out == master && (levels.rear > 0.0f || levels.center > 0.0f))
        {
            // (the same power, shared between the front pair and the rear pair or the centre)
            float* e = engine->extra + size_t(frame) * 3;
            e[0] += l * levels.rear;
            e[1] += r * levels.rear;
            e[2] += (l + r) * 0.70710678f * levels.center;
            l *= levels.front, r *= levels.front;
        }
        o[0] += l;
        o[1] += r;
    }
}

void IXAudio2MasteringVoice::DestroyVoice()
{
    EngineLock lock(engine);
    engine->master = nullptr;
    dead = true;
    if (engine->mixing) engine->graveyard.push_back(this);
    else delete this;
}

IXAudio2SubmixVoice::IXAudio2SubmixVoice(IXAudio2* owner, UINT32 count, UINT32 rate) : IXAudio2Voice(owner, count, rate)
{
    static constexpr size_t kLengths[] = {1557, 1617, 1491, 1422, 1580, 1640, 1514, 1445};
    for (size_t i = 0; i < delays.size(); ++i) delays[i].data.assign(kLengths[i], 0.0f);
    input.assign(size_t(kFrames) * 2, 0.0f);
}
HRESULT IXAudio2SubmixVoice::SetEffectParameters(UINT32, const void* parameters, UINT32 size, UINT32)
{
    if (!parameters || size != sizeof(XAUDIO2FX_REVERB_PARAMETERS)) return E_INVALIDARG;
    const auto& settings = *static_cast<const XAUDIO2FX_REVERB_PARAMETERS*>(parameters);
    EngineLock lock(engine);
    damping = std::clamp(1.0f - settings.DecayHFRatio, 0.05f, 0.95f);
    for (Delay& d : delays)
        d.feedback = std::pow(0.001f, float(d.data.size()) / (float(kOutputRate) * std::max(0.1f, settings.DecayTime)));
    return S_OK;
}
HRESULT IXAudio2SubmixVoice::EnableEffect(UINT32, UINT32) { EngineLock lock(engine); effect = true; return S_OK; }
HRESULT IXAudio2SubmixVoice::DisableEffect(UINT32, UINT32) { EngineLock lock(engine); effect = false; return S_OK; }
void IXAudio2SubmixVoice::Reverb(float left, float right, float& outLeft, float& outRight)
{
    const float in = (left + right) * 0.125f;
    float sums[2] = {};
    for (size_t i = 0; i < delays.size(); ++i)
    {
        Delay& d = delays[i];
        const float tail = d.data[d.position];
        d.filtered = tail * (1.0f - damping) + d.filtered * damping;
        d.data[d.position] = in + d.filtered * d.feedback;
        if (++d.position == d.data.size()) d.position = 0;
        sums[i / 4] += tail;
    }
    outLeft += sums[0];
    outRight += sums[1];
}
void IXAudio2SubmixVoice::DestroyVoice()
{
    EngineLock lock(engine);
    // (the voices sending here lose that send)
    auto unlink = [this](IXAudio2Voice* v) {
        std::lock_guard<std::mutex> levels(v->levelsLock);
        for (unsigned i = v->sendCount; i-- > 0;)
            if (v->sends[i].destination == this)
            {
                for (unsigned j = i; j + 1 < v->sendCount; ++j) v->sends[j] = v->sends[j + 1];
                --v->sendCount;
            }
    };
    for (IXAudio2SourceVoice* v : engine->voices) unlink(v);
    for (IXAudio2SubmixVoice* v : engine->submixes) unlink(v);
    std::erase(engine->submixes, this);
    dead = true;
    if (engine->mixing) engine->graveyard.push_back(this);
    else delete this;
}

IXAudio2SourceVoice::IXAudio2SourceVoice(IXAudio2* owner, const WAVEFORMATEX& wave, float maxFrequencyRatio)
    : IXAudio2Voice(owner, wave.nChannels, wave.nSamplesPerSec), format(wave), maxRatio(maxFrequencyRatio)
{
}
HRESULT IXAudio2SourceVoice::Start(UINT32, UINT32) { EngineLock lock(engine); playing = true; return S_OK; }
HRESULT IXAudio2SourceVoice::Stop(UINT32, UINT32) { EngineLock lock(engine); playing = false; return S_OK; }
HRESULT IXAudio2SourceVoice::FlushSourceBuffers()
{
    EngineLock lock(engine);
    queue.clear();
    position = played = 0;
    loopsLeft = 0;
    bufferStarted = false;
    return S_OK;
}
HRESULT IXAudio2SourceVoice::SubmitSourceBuffer(const XAUDIO2_BUFFER* buffer, const void*)
{
    if (!buffer || !buffer->pAudioData || !buffer->AudioBytes || buffer->AudioBytes % format.nBlockAlign) return E_INVALIDARG;
    const UINT32 total = buffer->AudioBytes / format.nBlockAlign;
    const UINT32 end = buffer->PlayLength ? buffer->PlayBegin + buffer->PlayLength : total;
    if (buffer->PlayBegin >= total || end > total || end <= buffer->PlayBegin) return E_INVALIDARG;
    if (buffer->LoopCount)
    {
        const UINT32 loopEnd = buffer->LoopLength ? buffer->LoopBegin + buffer->LoopLength : end;
        if (buffer->LoopBegin >= end || loopEnd > end || loopEnd <= buffer->LoopBegin) return E_INVALIDARG;
    }
    EngineLock lock(engine);
    if (queue.empty())
    {
        position = uint64_t(buffer->PlayBegin) << 32;
        loopsLeft = buffer->LoopCount;
        bufferStarted = false;
    }
    if (stream && dry) CaneWiiU::Log("audio: a stream had nothing to play for %u ms%s", dry * 1000 / kOutputRate, pad ? " (the GamePad's)" : "");
    dry = 0;
    ended = (buffer->Flags & XAUDIO2_END_OF_STREAM) != 0;
    queue.push_back(*buffer);
    return S_OK;
}
HRESULT IXAudio2SourceVoice::SetFrequencyRatio(float value, UINT32)
{
    if (!std::isfinite(value)) return E_INVALIDARG;
    std::lock_guard<std::mutex> levels(levelsLock);
    ratio = std::clamp(value, XAUDIO2_MIN_FREQ_RATIO, maxRatio);
    return S_OK;
}
void IXAudio2SourceVoice::GetState(XAUDIO2_VOICE_STATE* state, UINT32)
{
    if (!state) return;
    EngineLock lock(engine);
    state->BuffersQueued = UINT32(queue.size());
    state->SamplesPlayed = played >> 32;
    state->pCurrentBufferContext = queue.empty() ? nullptr : queue.front().pContext;
}
void IXAudio2SourceVoice::DestroyVoice()
{
    EngineLock lock(engine);
    std::erase(engine->voices, this);
    dead = true;
    if (engine->mixing) engine->graveyard.push_back(this);
    else delete this;
}

namespace
{
// The front buffer's loops and end: false when the queue ran dry (or a callback destroyed the voice).
bool Advance(IXAudio2SourceVoice& v)
{
    while (!v.queue.empty())
    {
        const XAUDIO2_BUFFER& b = v.queue.front();
        const Region r = RegionOf(b, v.format.nBlockAlign);
        uint64_t frame = v.position >> 32;
        if (v.loopsLeft && frame >= r.loopEnd)
        {
            const uint64_t length = r.loopEnd - r.loopBegin;
            uint64_t wraps = (frame - r.loopBegin) / length;
            if (v.loopsLeft != XAUDIO2_LOOP_INFINITE) wraps = std::min<uint64_t>(wraps, v.loopsLeft);
            v.position -= (wraps * length) << 32;
            if (v.loopsLeft != XAUDIO2_LOOP_INFINITE) v.loopsLeft -= UINT32(wraps);
            if (v.callback) v.callback->OnLoopEnd(b.pContext);
            if (v.dead) return false;
            frame = v.position >> 32;
        }
        if (frame < r.end) return true;
        // done: the next buffer starts where this one's overshoot leaves off
        const uint64_t overshoot = v.position - (uint64_t(r.end) << 32);
        const XAUDIO2_BUFFER done = b;
        v.queue.pop_front();
        v.bufferStarted = false;
        if (v.callback)
        {
            v.callback->OnBufferEnd(done.pContext);
            if (v.dead) return false;
            if (done.Flags & XAUDIO2_END_OF_STREAM) v.callback->OnStreamEnd();
            if (v.dead) return false;
        }
        if (v.queue.empty())
        {
            v.position = 0;
            return false;
        }
        v.position = (uint64_t(v.queue.front().PlayBegin) << 32) + overshoot;
        v.loopsLeft = v.queue.front().LoopCount;
    }
    return false;
}

bool g_fOneByOne = std::getenv("SLY2N_OLDMIX") != nullptr;   // (every sample by itself, as before)

// A stretch of a 16-bit voice inside its buffer, none of whose samples meets a loop's or the buffer's end: how many of the
// frames were done (0: the next frame needs MixVoice's own look). Sample by sample, with the buffer's and the sends' facts
// looked up for each, the mixer took a fifth of core 2, which the game's step and the drawing's second helper share (run 176).
unsigned MixStretch(IXAudio2SourceVoice& v, const IXAudio2Voice::Levels& levels, uint64_t step, UINT32 channels, const Region& r,
                    const BYTE* data, float* master, unsigned f, unsigned frames)
{
    constexpr UINT32 kDecoded = 512;
    static float s_in[2][kDecoded + 4], s_out[2][kFrames];
    const UINT32 limit = v.loopsLeft ? std::min(r.loopEnd, r.end) : r.end;
    const UINT32 i0 = UINT32(v.position >> 32);
    if (!step || limit < 2 || i0 >= limit - 1) return 0;
    uint64_t n = ((uint64_t(limit - 1) << 32) - v.position + step - 1) / step;   // (the frames that begin before the last sample)
    n = std::min<uint64_t>({n, uint64_t(frames - f), uint64_t(kFrames), (uint64_t(kDecoded - 2) << 32) / step});
    if (n < 4) return 0;
    const unsigned c = unsigned(n);
    // which sends are heard at all
    bool fHeard = false;
    if (levels.volume > 0.0f)
        for (unsigned i = 0; i < levels.sendCount; ++i)
            for (UINT32 k = 0; k < channels * 2; ++k) fHeard |= levels.sends[i].matrix[k] != 0.0f;
    if (fHeard)
    {
        const UINT32 cin = std::min<UINT32>(UINT32(((v.position & 0xFFFFFFFFu) + step * (n - 1)) >> 32) + 3, limit - i0);
        const float scale = levels.volume * (1.0f / 32768.0f), dt = float(double(step) / kFixed);
        const float t0 = float(uint32_t(v.position)) * float(1.0 / kFixed);
        const size_t stride = v.format.nBlockAlign / 2;
        for (UINT32 ch = 0; ch < channels; ++ch)
        {
            const int16_t* ps = reinterpret_cast<const int16_t*>(data) + size_t(i0) * stride + ch;
            float* in = s_in[ch];
            for (UINT32 i = 0; i < cin; ++i, ps += stride) in[i] = float(*ps) * scale;
            in[cin] = in[cin + 1] = in[cin - 1];
            float* out = s_out[ch];
            const float* p = in;
            float t = t0;
            for (unsigned i = 0; i < c; ++i)
            {
                out[i] = p[0] + (p[1] - p[0]) * t;
                t += dt;
                while (t >= 1.0f) t -= 1.0f, ++p;
            }
        }
        for (unsigned i = 0; i < levels.sendCount; ++i)
        {
            const auto& send = levels.sends[i];
            const std::array<float, 4>& m = send.matrix;
            const bool fPad = levels.pad && v.engine->pad;
            float* const base = fPad ? v.engine->pad
                              : send.destination == v.engine->master ? master
                              : static_cast<IXAudio2SubmixVoice*>(send.destination)->input.data();
            float* o = base + size_t(f) * 2;
            // (left and right as Route: each output's share of the voice's channels)
            const float al = m[0], ar = channels == 1 ? m[1] : m[2], bl = channels == 1 ? 0.0f : m[1], br = channels == 1 ? 0.0f : m[3];
            const float* a = s_out[0];
            const float* b = s_out[channels - 1];
            if (v.engine->extra && base == master && (levels.rear > 0.0f || levels.center > 0.0f))
            {
                float* e = v.engine->extra + size_t(f) * 3;
                const float rear = levels.rear, center = 0.70710678f * levels.center, front = levels.front;
                for (unsigned k = 0; k < c; ++k, o += 2, e += 3)
                {
                    const float l = a[k] * al + b[k] * bl, rr = a[k] * ar + b[k] * br;
                    e[0] += l * rear, e[1] += rr * rear, e[2] += (l + rr) * center;
                    o[0] += l * front, o[1] += rr * front;
                }
            }
            else if (channels == 1)
                for (unsigned k = 0; k < c; ++k, o += 2) { const float s = a[k]; o[0] += s * al, o[1] += s * ar; }
            else
                for (unsigned k = 0; k < c; ++k, o += 2) o[0] += a[k] * al + b[k] * bl, o[1] += a[k] * ar + b[k] * br;
        }
    }
    v.position += step * n;
    v.played += step * n;
    return c;
}

template <typename Reader>
void MixVoice(IXAudio2SourceVoice& v, const IXAudio2Voice::Levels& levels, float ratio, float* master, unsigned frames)
{
    const uint64_t step = uint64_t(double(v.sampleRate) * double(ratio) / double(kOutputRate) * kFixed + 0.5);
    const UINT32 channels = std::min<UINT32>(v.channels, 2);
    for (unsigned f = 0; f < frames; ++f)
    {
        if (!Advance(v)) return;
        const XAUDIO2_BUFFER& b = v.queue.front();
        if (!v.bufferStarted)
        {
            v.bufferStarted = true;
            if (v.callback) v.callback->OnBufferStart(b.pContext);
            if (v.dead || v.queue.empty()) return;
        }
        const XAUDIO2_BUFFER& cur = v.queue.front();
        const Region r = RegionOf(cur, v.format.nBlockAlign);
        if constexpr (std::is_same_v<Reader, Pcm16>)
            if (!g_fOneByOne)
                if (const unsigned c = MixStretch(v, levels, step, channels, r, cur.pAudioData, master, f, frames))
                {
                    f += c - 1;
                    continue;
                }
        const UINT32 i0 = UINT32(v.position >> 32);
        UINT32 i1 = i0 + 1;
        if (v.loopsLeft && i1 >= r.loopEnd) i1 = r.loopBegin;
        else if (i1 >= r.end) i1 = r.end - 1;
        const float t = float(uint32_t(v.position)) * float(1.0 / kFixed);
        float s[2] = {0.0f, 0.0f};
        for (UINT32 c = 0; c < channels; ++c)
        {
            const float a = Reader::Read(v.format, cur.pAudioData, i0, c);
            const float n = Reader::Read(v.format, cur.pAudioData, i1, c);
            s[c] = (a + (n - a) * t) * levels.volume;
        }
        v.Route(levels, s[0], s[1], f, master);
        v.position += step;
        v.played += step;
    }
    Advance(v);
}

// The bytes the voice lacks for a pass of `frames` (OnVoiceProcessingPassStart's argument).
UINT32 BytesRequired(const IXAudio2SourceVoice& v, unsigned frames)
{
    if (!v.playing) return 0;
    float ratio;
    {
        std::lock_guard<std::mutex> levels(v.levelsLock);
        ratio = v.ratio;
    }
    const double need = double(frames) * double(v.sampleRate) * double(ratio) / double(kOutputRate);
    double have = 0.0;
    bool first = true;
    for (const XAUDIO2_BUFFER& b : v.queue)
    {
        const Region r = RegionOf(b, v.format.nBlockAlign);
        const double start = first ? double(v.position) / kFixed : double(b.PlayBegin);
        if (b.LoopCount == XAUDIO2_LOOP_INFINITE) return 0;
        have += std::max(0.0, double(r.end) - start) + double(b.LoopCount) * double(r.loopEnd - r.loopBegin);
        first = false;
        if (have >= need) return 0;
    }
    return UINT32(std::ceil(need - have)) * v.format.nBlockAlign;
}
}  // namespace

void IXAudio2SourceVoice::Mix(float* master, unsigned frames)
{
    if (stream && playing && queue.empty() && !ended) dry += frames;
    if (!playing || queue.empty() || dead) return;
    Levels levels;
    float r;
    {
        std::lock_guard<std::mutex> lock(levelsLock);
        levels = {volume, sends, sendCount, rear, center, front, pad};
        r = ratio;
    }
    if (format.wFormatTag == WAVE_FORMAT_PCM && format.wBitsPerSample == 16) MixVoice<Pcm16>(*this, levels, r, master, frames);
    else MixVoice<AnyPcm>(*this, levels, r, master, frames);
}

// ------------------------------------------------------------------------------------------------ the engine
HRESULT IXAudio2::CreateMasteringVoice(IXAudio2MasteringVoice** out, UINT32 channels, UINT32 rate, UINT32, UINT32, const void*, int)
{
    if (!out) return E_POINTER;
    if ((channels && channels != 2) || (rate && rate != kOutputRate)) return E_INVALIDARG;
    EngineLock lock(this);
    if (master) return E_INVALIDARG;
    *out = master = new IXAudio2MasteringVoice(this, 2, kOutputRate);
    return S_OK;
}
HRESULT IXAudio2::CreateSubmixVoice(IXAudio2SubmixVoice** out, UINT32 channels, UINT32 rate, UINT32, UINT32 stage,
                                    const XAUDIO2_VOICE_SENDS* outputs, const XAUDIO2_EFFECT_CHAIN* chain)
{
    if (!out) return E_POINTER;
    if (channels != 2 || (rate && rate != kOutputRate) ||
        (chain && (chain->EffectCount > 1 || (chain->EffectCount && !chain->pEffectDescriptors))) ||
        (outputs && (outputs->SendCount > 4 || (outputs->SendCount && !outputs->pSends))))
        return E_INVALIDARG;
    EngineLock lock(this);
    // (a submix only sends to the master or to a later stage)
    if (outputs)
        for (unsigned i = 0; i < outputs->SendCount; ++i)
        {
            IXAudio2Voice* d = outputs->pSends[i].pOutputVoice;
            if (d != master && (!KnownDestination(this, d) || static_cast<IXAudio2SubmixVoice*>(d)->stage <= stage))
                return E_INVALIDARG;
        }
    auto* voice = new IXAudio2SubmixVoice(this, channels, kOutputRate);
    voice->stage = stage;
    voice->effect = chain && chain->EffectCount && chain->pEffectDescriptors[0].InitialState;
    const HRESULT r = voice->SetOutputVoices(outputs);
    if (FAILED(r)) { delete voice; return r; }
    submixes.push_back(voice);
    std::stable_sort(submixes.begin(), submixes.end(), [](const IXAudio2SubmixVoice* a, const IXAudio2SubmixVoice* b) { return a->stage < b->stage; });
    *out = voice;
    return S_OK;
}
HRESULT IXAudio2::CreateSourceVoice(IXAudio2SourceVoice** out, const WAVEFORMATEX* wave, UINT32, float maxRatio,
                                    IXAudio2VoiceCallback* callback, const XAUDIO2_VOICE_SENDS* outputs, const XAUDIO2_EFFECT_CHAIN*)
{
    if (!out || !wave) return E_POINTER;
    const bool isFloat = wave->wFormatTag == WAVE_FORMAT_IEEE_FLOAT;
    if (wave->nChannels < 1 || wave->nChannels > 2 || wave->nSamplesPerSec < XAUDIO2_MIN_SAMPLE_RATE ||
        wave->nSamplesPerSec > XAUDIO2_MAX_SAMPLE_RATE || !std::isfinite(maxRatio) || maxRatio < 1.0f ||
        maxRatio > XAUDIO2_MAX_FREQ_RATIO || (wave->wFormatTag != WAVE_FORMAT_PCM && !isFloat) ||
        (wave->wBitsPerSample != 8 && wave->wBitsPerSample != 16 && wave->wBitsPerSample != 24 && wave->wBitsPerSample != 32) ||
        (isFloat && wave->wBitsPerSample != 32) || wave->nBlockAlign != wave->nChannels * (wave->wBitsPerSample / 8))
        return E_INVALIDARG;
    EngineLock lock(this);
    auto* voice = new IXAudio2SourceVoice(this, *wave, maxRatio);
    voice->callback = callback;
    const HRESULT r = voice->SetOutputVoices(outputs);
    if (FAILED(r)) { delete voice; return r; }
    voices.push_back(voice);
    *out = voice;
    return S_OK;
}
HRESULT IXAudio2::RegisterForCallbacks(IXAudio2EngineCallback* callback)
{
    if (!callback) return E_POINTER;
    EngineLock lock(this);
    if (std::find(callbacks.begin(), callbacks.end(), callback) == callbacks.end()) callbacks.push_back(callback);
    return S_OK;
}
void IXAudio2::UnregisterForCallbacks(IXAudio2EngineCallback* callback)
{
    EngineLock lock(this);
    std::erase(callbacks, callback);
}
void IXAudio2::NotifyCriticalError(HRESULT error)
{
    EngineLock lock(this);
    for (IXAudio2EngineCallback* c : callbacks) c->OnCriticalError(error);
}
void IXAudio2::Lock() { if (native) static_cast<Device*>(native)->lock.lock(); }
void IXAudio2::Unlock() { if (native) static_cast<Device*>(native)->lock.unlock(); }

void IXAudio2::Mix(float* output, unsigned frames)
{
    std::fill_n(output, size_t(frames) * 2, 0.0f);
    if (extra) std::fill_n(extra, size_t(frames) * 3, 0.0f);
    if (pad) std::fill_n(pad, size_t(frames) * 2, 0.0f);
    mixing = true;
    for (IXAudio2SubmixVoice* s : submixes) std::fill_n(s->input.data(), std::min<size_t>(s->input.size(), size_t(frames) * 2), 0.0f);
    for (IXAudio2EngineCallback* c : callbacks) c->OnProcessingPassStart();
    g_passVoices.assign(voices.begin(), voices.end());
    for (IXAudio2SourceVoice* v : g_passVoices)
    {
        if (v->dead) continue;
        if (v->callback) v->callback->OnVoiceProcessingPassStart(BytesRequired(*v, frames));
        if (!v->dead) v->Mix(output, frames);
        if (!v->dead && v->callback) v->callback->OnVoiceProcessingPassEnd();
    }
    g_passSubmixes.assign(submixes.begin(), submixes.end());
    for (IXAudio2SubmixVoice* s : g_passSubmixes)
    {
        if (s->dead) continue;
        const IXAudio2Voice::Levels levels = s->CurrentLevels();
        for (unsigned f = 0; f < frames; ++f)
        {
            float l = 0.0f, r = 0.0f;
            const float inL = s->input[size_t(f) * 2], inR = s->input[size_t(f) * 2 + 1];
            if (s->effect) s->Reverb(inL, inR, l, r);
            else { l = inL; r = inR; }
            s->Route(levels, l * levels.volume, r * levels.volume, f, output);
        }
    }
    const float gain = master ? master->CurrentLevels().volume : 0.0f;
    for (size_t i = 0; i < size_t(frames) * 2; ++i) output[i] = std::clamp(output[i] * gain, -1.0f, 1.0f);
    if (extra)
        for (size_t i = 0; i < size_t(frames) * 3; ++i) extra[i] = std::clamp(extra[i] * gain, -1.0f, 1.0f);
    if (pad)
        for (size_t i = 0; i < size_t(frames) * 2; ++i) pad[i] = std::clamp(pad[i] * gain, -1.0f, 1.0f);
    for (IXAudio2EngineCallback* c : callbacks) c->OnProcessingPassEnd();
    mixing = false;
    for (IXAudio2Voice* v : graveyard) delete v;
    graveyard.clear();
}

// ------------------------------------------------------------------------------------------------ the output
// The mixer runs at the output's pace on a thread of its own, so the games' streams and voice callbacks advance as
// with a device. The output is two AX voices (left, right) looping over a ring of 16-bit samples each, mixed to the
// TV's and the GamePad's first two channels. The thread keeps the ring kLead frames ahead of where AX reads.
namespace
{
constexpr unsigned kRing = kFrames * 4;   // samples a channel (85 ms)
constexpr unsigned kLead = kFrames * 2;   // the mixed samples kept ahead of the read position (43 ms)

// (the TV's channels as AX numbers them: left, right, rear left, rear right, centre; the last three only where the
// console's own sound setting is surround)
constexpr int kMaxVoices = 5;
constexpr int kPad = kMaxVoices;   // (one more: the sounds only the GamePad plays, whatever screen has the picture)
struct AxOutput
{
    int cvoice = 2;
    AXVoice* voice[kMaxVoices + 1] = {};
    int16_t* ring[kMaxVoices + 1] = {};
    bool ok = false;
    bool Has(int c) const { return c < cvoice || (c == kPad && voice[kPad]); }
};

// (set up as the Simpsons port's working AX output: AX and the voices on the thread that creates the engine, the game's
// main thread; the voices configured and started inside one AXVoiceBegin/End; linear SRC; rings from memalign. The
// mixer thread only reads the voices' offsets and fills the rings)
// (the voice of channel c to the screen that has the picture only)
void MixVoice(AXVoice* v, int c)
{
    AXVoiceDeviceMixData tv[6] = {}, drc[6] = {};
    if (c == kPad) drc[0].bus[0].volume = drc[1].bus[0].volume = 0x8000;
    else if (!CaneWiiU::g_fOnGamePad || c < 2) (CaneWiiU::g_fOnGamePad ? drc : tv)[c].bus[0].volume = 0x8000;
    AXSetVoiceDeviceMix(v, AX_DEVICE_TYPE_TV, 0, tv);
    AXSetVoiceDeviceMix(v, AX_DEVICE_TYPE_DRC, 0, drc);
}
bool StartAx(AxOutput& o)
{
    if (!AXIsInit())
    {
        AXInitParams params = {};
        params.renderer = AX_INIT_RENDERER_48KHZ;
        params.pipeline = AX_INIT_PIPELINE_SINGLE;
        AXInitWithParams(&params);
    }
    AXDeviceMode mode = 0;
    AXGetDeviceMode(AX_DEVICE_TYPE_TV, &mode);   // (0 stereo, 3 six channels, 5 mono: the console's setting)
    if (mode == 3 || CaneWiiU::SwitchOn("surround.txt")) o.cvoice = kMaxVoices;
    CaneWiiU::g_nSpeakers = o.cvoice > 2 ? 0 : mode == 5 ? 1 : 2;
    CaneWiiU::Log("audio: TV sound mode %u, %d channels", unsigned(mode), o.cvoice);
    for (int c = 0; c < o.cvoice; ++c)
    {
        o.ring[c] = static_cast<int16_t*>(memalign(64, kRing * sizeof(int16_t)));
        o.voice[c] = o.ring[c] ? AXAcquireVoice(31, nullptr, nullptr) : nullptr;
        if (!o.ring[c] || !o.voice[c])
        {
            CaneWiiU::Log("audio: no AX voice or ring; silent");
            return false;
        }
        std::memset(o.ring[c], 0, kRing * sizeof(int16_t));
        DCFlushRange(o.ring[c], kRing * sizeof(int16_t));
    }
    o.ring[kPad] = static_cast<int16_t*>(memalign(64, kRing * sizeof(int16_t)));
    o.voice[kPad] = o.ring[kPad] ? AXAcquireVoice(31, nullptr, nullptr) : nullptr;   // (none: those sounds on the TV)
    if (o.voice[kPad])
    {
        std::memset(o.ring[kPad], 0, kRing * sizeof(int16_t));
        DCFlushRange(o.ring[kPad], kRing * sizeof(int16_t));
    }
    const float ratio = float(kOutputRate) / float(AXGetInputSamplesPerSec());
    for (int c = 0; c <= kPad; ++c) if (o.Has(c)) AXVoiceBegin(o.voice[c]);
    for (int c = 0; c <= kPad; ++c)
    {
        if (!o.Has(c)) continue;
        AXVoice* v = o.voice[c];
        AXSetVoiceType(v, 0);
        AXVoiceVeData ve = {};
        ve.volume = 0x8000;
        AXSetVoiceVe(v, &ve);
        // (per output channel: this voice to channel c at full volume)
        MixVoice(v, c);
        AXSetVoiceSrcType(v, AX_VOICE_SRC_TYPE_LINEAR);
        AXSetVoiceSrcRatio(v, ratio);
        AXVoiceOffsets offsets = {};
        offsets.dataType = AX_VOICE_FORMAT_LPCM16;
        offsets.loopingEnabled = AX_VOICE_LOOP_ENABLED;
        offsets.loopOffset = 0;
        offsets.endOffset = kRing - 1;
        offsets.currentOffset = 0;
        offsets.data = o.ring[c];
        AXSetVoiceOffsets(v, &offsets);
    }
    for (int c = 0; c <= kPad; ++c) if (o.Has(c)) AXSetVoiceState(o.voice[c], AX_VOICE_STATE_PLAYING);
    for (int c = 0; c <= kPad; ++c) if (o.Has(c)) AXVoiceEnd(o.voice[c]);
    CaneWiiU::Log("audio: AX output, %u Hz, %u-sample ring (core %u)", AXGetInputSamplesPerSec(), kRing, OSGetCoreId());
    return o.ok = true;
}

void StopAx(AxOutput& o)
{
    for (int c = 0; c <= kPad; ++c)
    {
        if (o.voice[c])
        {
            AXVoiceBegin(o.voice[c]);
            AXSetVoiceState(o.voice[c], AX_VOICE_STATE_STOPPED);
            AXVoiceEnd(o.voice[c]);
            AXFreeVoice(o.voice[c]);
            o.voice[c] = nullptr;
        }
        std::free(o.ring[c]);
        o.ring[c] = nullptr;
    }
    if (o.ok) AXQuit();
    o.ok = false;
}

// (where AX reads in the ring. AX reports the offset against its own base, offsets.data, which on the console is not
// the ring's address: the Simpsons port crackled until it counted from there)
uint32_t ReadOffset(const AxOutput& o)
{
    AXVoiceOffsets offsets = {};
    AXGetVoiceOffsets(o.voice[0], &offsets);
    const uintptr_t base = (reinterpret_cast<uintptr_t>(o.ring[0]) - reinterpret_cast<uintptr_t>(offsets.data)) / sizeof(int16_t);
    return uint32_t(offsets.currentOffset - base) % kRing;
}

AxOutput g_ax;

void OutputThread(Device* d)
{
    // (core 2 at priority 13, as the Simpsons port's mixer: above the game thread's 16, as Cafe OS does not share a core
    // by time between threads of one priority; the mixer sleeps between its buffers)
    OSSetThreadAffinity(OSGetCurrentThread(), OS_THREAD_ATTRIB_AFFINITY_CPU2);
    OSSetThreadPriority(OSGetCurrentThread(), 13);
    OSSetThreadName(OSGetCurrentThread(), "Sly 2 audio");
    CaneWiiU::Log("thread: Sly 2 audio on core %u", OSGetCoreId());
    const bool fAx = g_ax.ok;
    // (counted in samples since the start, so behind and ahead cannot be confused as with ring positions; the ring
    // index is the count modulo kRing)
    uint64_t played = 0, written = 0;
    uint32_t lastRead = 0;
    unsigned underruns = 0, checks = 0;
    bool fBackground = true;   // (as on a return from the HOME menu: start a little ahead of where AX reads)
    const OSTime start = OSGetTime();
    while (!d->stop.load(std::memory_order_acquire))
    {
        if (fAx)
        {
            // (the HOME menu: no mixing, no SD writes, the rings silent; the game thread waits in ProcUI meanwhile)
            if (!CaneWiiU::Foreground())
            {
                if (!fBackground)
                {
                    fBackground = true;
                    for (int c = 0; c <= kPad; ++c)
                    {
                        if (!g_ax.Has(c)) continue;
                        std::memset(g_ax.ring[c], 0, kRing * sizeof(int16_t));
                        DCFlushRange(g_ax.ring[c], kRing * sizeof(int16_t));
                    }
                }
                CaneWiiU::g_fMixerRests = true;
                OSSleepTicks(OSMillisecondsToTicks(10));
                continue;
            }
            const uint32_t read = ReadOffset(g_ax);
            if (fBackground)
            {
                fBackground = false;
                played = read;
                written = played + kFrames / 4;
            }
            else played += (read + kRing - lastRead) % kRing;
            lastRead = read;
            // (two diagnostic lines: whether the voices run and where AX reads)
            if (checks < 2 && OSGetTime() - start > OSSecondsToTicks(checks ? 5 : 1))
            {
                AXVoiceOffsets offsets = {};
                AXGetVoiceOffsets(g_ax.voice[0], &offsets);
                CaneWiiU::Log("audio: voice %s, offset %u (base %p, ring %p), played %llu, ahead %d",
                              AXIsVoiceRunning(g_ax.voice[0]) ? "running" : "stopped", unsigned(offsets.currentOffset),
                              offsets.data, static_cast<void*>(g_ax.ring[0]), (unsigned long long)played,
                              int(int64_t(written) - int64_t(played)));
                ++checks;
            }
            if (written < played)
            {
                // (AX passed the writer: start again a little ahead of it)
                if (underruns++ < 8) CaneWiiU::Log("audio: underrun (%u samples)", unsigned(played - written));
                written = played + kFrames / 4;
            }
            if (written - played >= kLead)
            {
                OSSleepTicks(OSMillisecondsToTicks(2));
                continue;
            }
        }
        {
            std::lock_guard<std::recursive_mutex> lock(d->lock);
            d->engine->extra = g_ax.cvoice > 2 && !CaneWiiU::g_fOnGamePad ? d->extra.data() : nullptr;
            d->engine->pad = g_ax.voice[kPad] ? d->pad.data() : nullptr;
            d->engine->Mix(d->mix.data(), kFrames);
            if (!d->engine->extra && g_ax.cvoice > 2) d->extra.fill(0.0f);
        }
        if (!fAx)
        {
            std::this_thread::sleep_for(std::chrono::microseconds(1'000'000ull * kFrames / kOutputRate));
            continue;
        }
        for (unsigned f = 0; f < kFrames; ++f)
        {
            const uint32_t at = uint32_t((written + f) % kRing);
            g_ax.ring[0][at] = ToPcm16(d->mix[size_t(f) * 2]);
            g_ax.ring[1][at] = ToPcm16(d->mix[size_t(f) * 2 + 1]);
            for (int c = 2; c < g_ax.cvoice; ++c) g_ax.ring[c][at] = ToPcm16(d->extra[size_t(f) * 3 + size_t(c - 2)]);
        }
        if (g_ax.voice[kPad])
        {
            // (the GamePad's small speakers: up to kPadGain times as loud, less while a sound is loud already, what still
            // goes over rounded off)
            constexpr float kPadGain = 3.2f;
            static float s_env = 0.0f, s_gain = kPadGain, s_mostIn = 0.0f, s_mostOut = 0.0f;
            float peak = 0.0f;
            for (unsigned f = 0; f < kFrames; ++f)
                peak = std::max(peak, std::fabs(0.5f * (d->pad[size_t(f) * 2] + d->pad[size_t(f) * 2 + 1])));
            s_env = std::max(peak, s_env * std::exp(-float(kFrames) / (0.4f * float(kOutputRate))));
            const float gain0 = s_gain, gain1 = std::min(kPadGain, 1.15f / std::max(s_env, 0.01f));
            s_gain = gain1;
            s_mostIn = std::max(s_mostIn, peak);
            for (unsigned f = 0; f < kFrames; ++f)
            {
                float s = 0.5f * (d->pad[size_t(f) * 2] + d->pad[size_t(f) * 2 + 1]) * (gain0 + (gain1 - gain0) * float(f + 1) / float(kFrames));
                if (const float a = std::fabs(s); a > 0.7f) s = std::copysign(0.7f + 0.29f * std::tanh((a - 0.7f) / 0.29f), s);
                s_mostOut = std::max(s_mostOut, std::fabs(s));
                g_ax.ring[kPad][(written + f) % kRing] = ToPcm16(s);
            }
            if (static unsigned s_cb = 0, s_cl = 0; ++s_cb >= 20 * kOutputRate / kFrames)
            {
                if (s_mostIn > 0.001f && s_cl < 15) CaneWiiU::Log("audio: the GamePad's own sounds: loudest %.2f, made %.2f", s_mostIn, s_mostOut), ++s_cl;
                s_cb = 0, s_mostIn = s_mostOut = 0.0f;
            }
            static unsigned s_cPadSound = 0;   // (logged as each of the first few begins)
            static bool s_fSilent = true;
            if (peak > 0.001f && s_fSilent && s_cPadSound < 10) CaneWiiU::Log("audio: a sound on the GamePad only (%u, level %.3f)", ++s_cPadSound, peak);
            s_fSilent = peak <= 0.001f;
        }
        if (g_ax.cvoice > 2)
        {
            // (each channel's loudest sample, a line every 20 s for the first minutes)
            static float s_peak[kMaxVoices] = {};
            static unsigned s_c = 0, s_line = 0;
            for (unsigned f = 0; f < kFrames; f += 4)
                for (int c = 0; c < kMaxVoices; ++c)
                    s_peak[c] = std::max(s_peak[c], std::fabs(c < 2 ? d->mix[size_t(f) * 2 + size_t(c)] : d->extra[size_t(f) * 3 + size_t(c - 2)]));
            if (s_line < 15 && ++s_c >= 20 * kOutputRate / kFrames)
            {
                CaneWiiU::Log("audio: loudest left %.2f right %.2f rear left %.2f rear right %.2f centre %.2f (%s); effects ahead %u, to a side %u, behind %u", s_peak[0], s_peak[1], s_peak[2],
                              s_peak[3], s_peak[4], d->engine->extra ? "surround" : "stereo", CaneWiiU::g_acSoundDir[0], CaneWiiU::g_acSoundDir[1], CaneWiiU::g_acSoundDir[2]);
                for (unsigned& n : CaneWiiU::g_acSoundDir) n = 0;
                std::fill_n(s_peak, kMaxVoices, 0.0f);
                s_c = 0, ++s_line;
            }
        }
        // (flush what was written: one range, or two where it wraps)
        const uint32_t from = uint32_t(written % kRing);
        const uint32_t first = std::min(kFrames, kRing - from);
        for (int c = 0; c <= kPad; ++c)
        {
            if (!g_ax.Has(c)) continue;
            DCFlushRange(g_ax.ring[c] + from, first * sizeof(int16_t));
            if (first < kFrames) DCFlushRange(g_ax.ring[c], (kFrames - first) * sizeof(int16_t));
        }
        written += kFrames;
    }
}

Device* g_output = nullptr;

void StopOutput(Device& d)
{
    d.stop.store(true, std::memory_order_release);
    if (d.thread.joinable()) d.thread.join();
    StopAx(g_ax);
}
}  // namespace

volatile int CaneWiiU::g_nSpeakers = -1;
namespace CaneWiiU { void LogSoundBank(unsigned csound, unsigned cb); }
void CaneWiiU::LogSoundBank(unsigned csound, unsigned cb) { Log("audio: a sound bank: %u sounds, %u KB", csound, cb / 1024); }
unsigned CaneWiiU::g_acSoundDir[3] = {};
void CaneWiiU::StopAudio()
{
    if (g_output) StopOutput(*g_output);
}

void IXAudio2::Release()
{
    if (auto* d = static_cast<Device*>(native))
    {
        StopOutput(*d);
        if (g_output == d) g_output = nullptr;
        delete d;
        native = nullptr;
    }
    for (IXAudio2SourceVoice* v : voices) delete v;
    for (IXAudio2SubmixVoice* s : submixes) delete s;
    for (IXAudio2Voice* v : graveyard) delete v;
    delete master;
    delete this;
}

// (SLY2N_MIXTEST: the same voices mixed sample by sample and in stretches: the largest difference, the positions, the times)
static void MixTest()
{
    std::mt19937 rng(7);
    auto u = [&](float a, float b) { return a + (b - a) * float(rng() % 10001) / 10000.0f; };
    static std::vector<int16_t> pcm(60000);
    float level = 0.0f;
    for (int16_t& s : pcm) level = level * 0.7f + u(-9000.0f, 9000.0f), s = int16_t(level);
    IXAudio2* e[2];
    std::vector<IXAudio2SourceVoice*> av[2];
    std::vector<float> out[2], extra[2], pad[2];
    for (int k = 0; k < 2; ++k)
    {
        e[k] = new IXAudio2;
        IXAudio2MasteringVoice* m;
        e[k]->CreateMasteringVoice(&m);
        IXAudio2SubmixVoice* s;
        e[k]->CreateSubmixVoice(&s, 2, 48000);
        out[k].resize(kFrames * 2), extra[k].resize(kFrames * 3), pad[k].resize(kFrames * 2);
        e[k]->extra = extra[k].data(), e[k]->pad = pad[k].data();
    }
    for (int i = 0; i < 40; ++i)
    {
        WAVEFORMATEX w{};
        w.wFormatTag = WAVE_FORMAT_PCM, w.nChannels = i % 5 == 4 ? 2 : 1, w.nSamplesPerSec = i % 3 ? 48000 : 22050, w.wBitsPerSample = 16;
        w.nBlockAlign = uint16_t(w.nChannels * 2), w.nAvgBytesPerSec = w.nSamplesPerSec * w.nBlockAlign;
        XAUDIO2_BUFFER b{};
        const UINT32 c = 2 + rng() % (i % 4 ? 9000 : 60);
        b.pAudioData = reinterpret_cast<const BYTE*>(pcm.data() + (rng() % 20000) * 2), b.AudioBytes = c * w.nBlockAlign;
        if (i % 2) b.LoopCount = i % 4 == 1 ? XAUDIO2_LOOP_INFINITE : 3, b.LoopBegin = rng() % (c - 1);
        const float ratio = u(0.3f, 2.0f), vol = i % 7 ? u(0.0f, 1.0f) : 0.0f, rear = i % 3 == 1 ? u(0.0f, 1.0f) : 0.0f, center = i % 3 == 2 ? u(0.0f, 1.0f) : 0.0f, front = u(0.0f, 1.0f);
        const float mx[4] = {u(0.0f, 1.0f), u(0.0f, 1.0f), u(0.0f, 1.0f), u(0.0f, 1.0f)};
        for (int k = 0; k < 2; ++k)
        {
            XAUDIO2_SEND_DESCRIPTOR as[2] = {{0, e[k]->master}, {0, e[k]->submixes[0]}};
            XAUDIO2_VOICE_SENDS sends{i % 6 == 0 ? 2u : 1u, as};
            IXAudio2SourceVoice* v;
            if (e[k]->CreateSourceVoice(&v, &w, 0, 2.0f, nullptr, &sends) != S_OK) { CaneWiiU::Log("mix test: ERROR: no voice"); return; }
            v->SetVolume(vol), v->SetOutputMatrix(e[k]->master, w.nChannels, 2, mx), v->SetFrequencyRatio(ratio);
            v->SetSurround(rear, center, front), v->SetPad(i % 11 == 10);
            for (int q = 0; q < 1 + i % 3; ++q) v->SubmitSourceBuffer(&b);
            v->Start();
            av[k].push_back(v);
        }
    }
    float most = 0.0f, loudest = 0.0f;
    OSTime t[2] = {};
    unsigned cpos = 0;
    const bool f = g_fOneByOne;
    for (int pass = 0; pass < 40; ++pass)
    {
        for (int k = 0; k < 2; ++k)
        {
            g_fOneByOne = k == 0;
            const OSTime t0 = OSGetTime();
            e[k]->Mix(out[k].data(), kFrames);
            t[k] += OSGetTime() - t0;
        }
        for (size_t i = 0; i < kFrames * 3; ++i)
        {
            most = std::max(most, std::fabs(extra[0][i] - extra[1][i]));
            if (i < kFrames * 2) most = std::max({most, std::fabs(out[0][i] - out[1][i]), std::fabs(pad[0][i] - pad[1][i])}), loudest = std::max(loudest, std::fabs(out[0][i]));
        }
        for (size_t i = 0; i < av[0].size(); ++i) cpos += av[0][i]->position != av[1][i]->position || av[0][i]->played != av[1][i]->played || av[0][i]->queue.size() != av[1][i]->queue.size();
    }
    g_fOneByOne = f;
    CaneWiiU::Log("mix test: largest difference %.7f of %.3f, %u positions differ, %u us one by one, %u us in stretches", double(most), double(loudest), cpos,
                  unsigned(OSTicksToMicroseconds(t[0])), unsigned(OSTicksToMicroseconds(t[1])));
    e[0]->Release(), e[1]->Release();
}

HRESULT XAudio2Create(IXAudio2** out, UINT32, UINT32)
{
    if (!out) return E_POINTER;
    if (std::getenv("SLY2N_MIXTEST")) MixTest();
    *out = nullptr;
    auto* engine = new IXAudio2;
    auto* d = new Device;
    d->engine = engine;
    engine->native = d;
    StartAx(g_ax);   // (here, on the game's main thread: see StartAx)
    CaneWiiU::NextThreadOnCore(2);
    d->thread = std::thread(OutputThread, d);
    g_output = d;
    *out = engine;
    return S_OK;
}

void CaneWiiU::SoundToScreen()
{
    if (!g_ax.ok) return;
    for (int c = 0; c < g_ax.cvoice; ++c)
    {
        AXVoiceBegin(g_ax.voice[c]);
        MixVoice(g_ax.voice[c], c);
        AXVoiceEnd(g_ax.voice[c]);
    }
}
