// See audio_audren.h.
#include "audio_audren.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace CaneSwitch
{
namespace
{
constexpr unsigned kMask = AudioRenderer::kRing - 1;
constexpr unsigned kGuard = 64;             // ring frames never queued (the next write stays off the oldest played ones)
constexpr double kMaxPitch = 2.0;           // the renderer's own limit; faster voices keep a decimated ring
constexpr double kMinPitch = 0.01;
constexpr unsigned kMaxShift = 6;
constexpr unsigned kIdlePasses = 100;       // a voice with nothing left to play keeps its slot about a second
constexpr uint64_t kRest = 2;               // passes the DSP may still read what it was last given
constexpr unsigned kReverbAhead = 1200;     // the reverb's voice: 25 ms ahead, a renderer frame at a time
constexpr unsigned kReverbQuiet = 200;      // ... stopped after a second of silence
constexpr float kReverbScale = 0.5f;        // ... at half level in 16 bits (its four lines can add up past full scale)

std::atomic<bool> g_open{false};            // (libnx's audren session is one for the process)

int16_t ToPcm16(float sample)
{
    if (!(sample > -1.0f)) return sample <= -1.0f ? INT16_MIN : 0;   // (NaN: silence)
    if (sample >= 1.0f) return INT16_MAX;
    return int16_t(std::lrint(sample * 32767.0f));
}

// Up to `frames` of the voice's next source frames as 16-bit samples; fewer when its queue runs dry. The buffers'
// callbacks run on the way: the voice may be dead, flushed or refilled after.
unsigned Pull(IXAudio2SourceVoice& v, int16_t* out, unsigned frames)
{
    const unsigned channels = v.channels;
    unsigned got = 0;
    while (got < frames && AdvanceVoice(v))
    {
        if (!v.bufferStarted)
        {
            v.bufferStarted = true;
            if (v.callback) v.callback->OnBufferStart(v.queue.front().pContext);
            if (v.dead || v.queue.empty()) break;
        }
        const XAUDIO2_BUFFER& b = v.queue.front();
        const UINT32 at = UINT32(v.position >> 32);
        const unsigned n = std::min<unsigned>(RunEnd(v) - at, frames - got);
        int16_t* o = out + size_t(got) * channels;
        if (v.format.wFormatTag == WAVE_FORMAT_PCM && v.format.wBitsPerSample == 16)
            std::memcpy(o, b.pAudioData + size_t(at) * v.format.nBlockAlign, size_t(n) * v.format.nBlockAlign);
        else
            for (unsigned i = 0; i < n; ++i)
                for (unsigned c = 0; c < channels; ++c) o[size_t(i) * channels + c] = ToPcm16(SampleOf(v.format, b.pAudioData, at + i, c));
        v.position += uint64_t(n) << 32;
        got += n;
    }
    return got;
}

// 2^shift source frames averaged into each ring frame
void Decimate(const int16_t* in, unsigned frames, int16_t* out, unsigned channels, unsigned shift)
{
    const unsigned step = 1u << shift, n = (frames + step - 1) >> shift;
    for (unsigned i = 0; i < n; ++i)
        for (unsigned c = 0; c < channels; ++c)
        {
            int sum = 0;
            for (unsigned k = i * step; k < std::min((i + 1) * step, frames); ++k) sum += in[size_t(k) * channels + c];
            out[size_t(i) * channels + c] = int16_t(sum / int(step));
        }
}

// The source frames of a slot's ring the DSP has played, its silent lead aside.
uint64_t SourcePlayed(const AudioRenderer::Slot& s) { return s.base + ((std::max(s.played, s.lead) - s.lead) << s.shift); }
AudioRenderer::Slot* SlotOf(const IXAudio2SourceVoice& v) { return static_cast<AudioRenderer::Slot*>(v.slot); }
}  // namespace

// ------------------------------------------------------------------------------------------------ the service
std::unique_ptr<AudioRenderer> AudioRenderer::Open(Result* rc)
{
    *rc = MAKERESULT(Module_Libnx, LibnxError_AlreadyInitialized);
    if (g_open.exchange(true)) return nullptr;
    std::unique_ptr<AudioRenderer> r(new AudioRenderer);   // (from here its destructor closes what was opened)
    AudioRendererConfig config{};
    config.output_rate = AudioRendererOutputRate_48kHz;
    config.num_voices = kVoices;
    config.num_sinks = 1;
    config.num_mix_objs = 1;
    config.num_mix_buffers = 2;
    if (R_FAILED(*rc = audrenInitialize(&config))) return nullptr;
    r->m_service = true;
    if (R_FAILED(*rc = audrvCreate(&r->m_driver, &config, 2))) return nullptr;
    r->m_created = true;

    constexpr size_t ringBytes = size_t(kRing) * 2 * sizeof(int16_t);
    r->m_memorySize = (ringBytes * kVoices + AUDREN_MEMPOOL_ALIGNMENT - 1) & ~size_t(AUDREN_MEMPOOL_ALIGNMENT - 1);
    r->m_memory = std::aligned_alloc(AUDREN_MEMPOOL_ALIGNMENT, r->m_memorySize);
    *rc = MAKERESULT(Module_Libnx, LibnxError_OutOfMemory);
    if (!r->m_memory) return nullptr;
    std::memset(r->m_memory, 0, r->m_memorySize);
    armDCacheFlush(r->m_memory, r->m_memorySize);
    for (int i = 0; i < kVoices; ++i)
    {
        r->m_slots[size_t(i)].id = i;
        r->m_slots[size_t(i)].ring = reinterpret_cast<int16_t*>(static_cast<uint8_t*>(r->m_memory) + ringBytes * size_t(i));
    }
    r->m_pool = audrvMemPoolAdd(&r->m_driver, r->m_memory, r->m_memorySize);
    const u8 outputs[2] = {0, 1};
    *rc = MAKERESULT(Module_Libnx, LibnxError_BadInput);
    if (r->m_pool < 0 || !audrvMemPoolAttach(&r->m_driver, r->m_pool) ||
        audrvDeviceSinkAdd(&r->m_driver, AUDREN_DEFAULT_DEVICE_NAME, 2, outputs) < 0)
        return nullptr;
    if (R_FAILED(*rc = audrvUpdate(&r->m_driver)) || R_FAILED(*rc = r->Start())) return nullptr;
    r->m_started = true;
    // (frames that come and memory the DSP sees)
    *rc = KERNELRESULT(TimedOut);
    if (!r->Wait(500'000'000ull)) return nullptr;
    if (R_FAILED(*rc = audrvUpdate(&r->m_driver))) return nullptr;
    *rc = MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
    if (r->m_driver.in_mempools[r->m_pool].state != AudioRendererMemPoolState_Attached) return nullptr;
    *rc = 0;
    r->m_voices.reserve(kVoices * 2);
    return r;
}

AudioRenderer::~AudioRenderer()
{
    if (m_started)
    {
        for (Slot& s : m_slots)
            if (s.state != Slot::State::Free) audrvVoiceDrop(&m_driver, s.id);
        // (the memory taken back before it is freed)
        audrvMemPoolDetach(&m_driver, m_pool);
        for (int i = 0; i < 10; ++i)
        {
            if (R_FAILED(audrvUpdate(&m_driver)) || m_driver.in_mempools[m_pool].state == AudioRendererMemPoolState_Detached) break;
            Wait(20'000'000ull);
        }
        audrenStopAudioRenderer();
    }
    if (m_created) audrvClose(&m_driver);
    if (m_service) audrenExit();
    std::free(m_memory);
    g_open = false;
}

bool AudioRenderer::Wait(uint64_t ns)
{
    const Result rc = eventWait(audrenGetFrameEvent(), ns);
    if (R_FAILED(rc) && rc != KERNELRESULT(TimedOut)) svcSleepThread(int64_t(ns));   // (no wait happened: never a busy loop)
    return R_SUCCEEDED(rc);
}
Result AudioRenderer::Commit() { return audrvUpdate(&m_driver); }

// ------------------------------------------------------------------------------------------------ the slots
bool AudioRenderer::Pending(const IXAudio2SourceVoice& voice)
{
    const Slot* s = SlotOf(voice);
    return s && s->played < s->fed;
}

void AudioRenderer::Release(IXAudio2SourceVoice& voice)
{
    Slot* s = SlotOf(voice);
    if (!s) return;
    voice.slot = nullptr;
    s->owner = nullptr;
    s->state = Slot::State::Leaving;
}

AudioRenderer::Slot* AudioRenderer::Take(unsigned channels)
{
    for (unsigned k = 0; k < kVoices; ++k)
    {
        Slot& s = m_slots[(m_next + k) % kVoices];
        if (s.state != Slot::State::Free) continue;
        if (!audrvVoiceInit(&m_driver, s.id, int(channels), PcmFormat_Int16, kRate)) return nullptr;   // (out of channels)
        m_next = (m_next + k + 1) % kVoices;
        Slot fresh;
        fresh.id = s.id;
        fresh.ring = s.ring;
        fresh.channels = channels;
        fresh.state = Slot::State::Playing;
        s = fresh;
        audrvVoiceSetDestinationMix(&m_driver, s.id, AUDREN_FINAL_MIX_ID);
        audrvVoiceSetVolume(&m_driver, s.id, 1.0f);   // (the levels are the mix factors')
        SetLevels(s, {});
        audrvVoiceStart(&m_driver, s.id);
        return &s;
    }
    return nullptr;
}

void AudioRenderer::SetPitch(Slot& s, double pitch)
{
    s.pitch = std::clamp(pitch, kMinPitch, kMaxPitch);
    audrvVoiceSetPitch(&m_driver, s.id, float(s.pitch));
}

void AudioRenderer::SetLevels(Slot& s, const std::array<float, 4>& gains)
{
    for (unsigned c = 0; c < s.channels; ++c)
        for (unsigned out = 0; out < 2; ++out) audrvVoiceSetMixFactor(&m_driver, s.id, gains[c + s.channels * out], int(c), int(out));
}

// The frames that can be written at once, `wanted` at most (a little more up to the ring's end: no crumbs there).
unsigned AudioRenderer::Room(const Slot& s, unsigned wanted) const
{
    if (s.count == kSlices) return 0;
    const unsigned held = unsigned(s.fed - s.freed);   // (a slice is the DSP's until all of it was played)
    if (held >= kRing - kGuard) return 0;
    const unsigned free = kRing - kGuard - held;
    const unsigned straight = kRing - unsigned(s.fed & kMask);
    if (straight <= wanted + wanted / 2) wanted = straight;
    return std::min(wanted, free);
}

// The `frames` just written after the ring's last ones go to the renderer.
bool AudioRenderer::Queue(Slot& s, unsigned frames)
{
    const unsigned at = unsigned(s.fed & kMask);
    armDCacheFlush(s.ring + size_t(at) * s.channels, size_t(frames) * s.channels * sizeof(int16_t));
    const unsigned i = (s.first + s.count) % kSlices;
    AudioDriverWaveBuf& w = s.slices[i];
    w = {};
    w.data_pcm16 = s.ring;
    w.size = size_t(kRing) * s.channels * sizeof(int16_t);
    w.start_sample_offset = int(at);
    w.end_sample_offset = int(at + frames);
    if (!audrvVoiceAddWaveBuf(&m_driver, s.id, &w)) return false;
    s.fed += frames;
    s.ends[i] = s.fed;
    ++s.count;
    return true;
}

// The renderer brings a new voice up from silence over its first frame: a frame of silence goes first, so the sound's
// own attack is whole.
void AudioRenderer::Lead(Slot& s)
{
    const unsigned frames = unsigned(std::ceil(kFrame * s.pitch));
    std::memset(s.ring, 0, size_t(frames) * s.channels * sizeof(int16_t));
    if (Queue(s, frames)) s.lead = frames;
}

// ------------------------------------------------------------------------------------------------ a voice
void AudioRenderer::Feed(IXAudio2SourceVoice& v, Slot& s)
{
    const unsigned wanted = std::max(512u, unsigned(std::ceil(kAhead * s.pitch)));
    const unsigned slice = std::max(256u, unsigned(std::ceil(kSlice * s.pitch)));
    while (s.fed - s.played < wanted)
    {
        const unsigned room = Room(s, slice);
        if (!room) return;
        int16_t* out = s.ring + size_t(s.fed & kMask) * s.channels;
        unsigned got;
        if (!s.shift) got = Pull(v, out, room);
        else
        {
            m_scratch.resize((size_t(room) << s.shift) * s.channels);
            const unsigned source = Pull(v, m_scratch.data(), room << s.shift);
            Decimate(m_scratch.data(), source, out, s.channels, s.shift);
            got = (source + (1u << s.shift) - 1) >> s.shift;
        }
        // (a buffer's callback may have stopped, flushed or destroyed the voice)
        if (!got || v.dead || SlotOf(v) != &s || !Queue(s, got)) return;
    }
}

// The voice moved to a slot whose ring holds one frame for 2^shift: what the old slot has yet to play, resampled; the
// old one fades out under the new one's start.
bool AudioRenderer::Resample(IXAudio2SourceVoice& v, unsigned shift, double pitch)
{
    Slot& old = *SlotOf(v);
    const unsigned left = unsigned(old.fed - old.played);
    const unsigned frames = shift > old.shift ? left >> (shift - old.shift) : left << (old.shift - shift);
    if (frames > kRing - kGuard) return false;   // (once it has played some more)
    Slot* s = Take(old.channels);
    if (!s) return false;
    s->shift = shift;
    s->base = SourcePlayed(old);
    s->owner = &v;
    SetPitch(*s, pitch);
    const unsigned channels = old.channels;
    auto at = [&](uint64_t frame, unsigned c) { return int(old.ring[size_t(frame & kMask) * channels + c]); };
    for (unsigned i = 0; i < frames; ++i)
        for (unsigned c = 0; c < channels; ++c)
        {
            int16_t& o = s->ring[size_t(i) * channels + c];
            if (shift > old.shift)
            {
                const unsigned step = 1u << (shift - old.shift);
                int sum = 0;
                for (unsigned k = 0; k < step; ++k) sum += at(old.played + uint64_t(i) * step + k, c);
                o = int16_t(sum / int(step));
            }
            else
            {
                const unsigned up = 1u << (old.shift - shift), part = i % up;
                const uint64_t from = old.played + i / up;
                const int a = at(from, c), b = from + 1 < old.fed ? at(from + 1, c) : a;
                o = int16_t(a + (b - a) * int(part) / int(up));
            }
        }
    // (in pieces, as a slice's place in the ring comes back all at once)
    const unsigned piece = std::max(256u, (frames + 5) / 6);
    for (unsigned done = 0; done < frames; done += piece) Queue(*s, std::min(piece, frames - done));
    Release(v);
    v.slot = s;
    return true;
}

void AudioRenderer::ServiceVoice(IXAudio2SourceVoice& v, unsigned frames)
{
    if (v.dead) return;
    if (v.callback)
    {
        v.callback->OnVoiceProcessingPassStart(BytesRequired(v, frames));
        if (v.dead) return;
    }
    IXAudio2Voice::Levels levels;
    float ratio;
    {
        std::lock_guard<std::mutex> lock(v.levelsLock);
        levels = {v.volume, v.sends, v.sendCount};
        ratio = v.ratio;
    }
    const double rate = double(v.sampleRate) * double(ratio) / double(kRate);   // source frames per output frame
    unsigned shift = 0;
    while (rate / double(1u << shift) > kMaxPitch && shift < kMaxShift) ++shift;

    Slot* s = SlotOf(v);
    if (!s && v.playing && !v.queue.empty())
    {
        s = Take(v.channels);
        if (s)
        {
            s->owner = &v;
            s->shift = shift;
            s->base = v.played >> 32;
            v.slot = s;
            SetPitch(*s, rate / double(1u << shift));
            Lead(*s);
        }
        else
        {
            // (none left: the voice plays on unheard, so whoever waits for its end sees it end)
            const unsigned skip = unsigned(std::min(frames * rate, 65536.0));
            m_scratch.resize(size_t(skip) * v.channels);
            v.played += uint64_t(Pull(v, m_scratch.data(), skip)) << 32;
            if (v.dead) return;
        }
    }
    if (s)
    {
        // (back to the full rate only well under the limit: a pitch around it does not move the voice every pass)
        if (shift > s->shift || (shift < s->shift && rate / double(1u << (s->shift - 1)) < kMaxPitch * 0.75))
        {
            if (Resample(v, shift, rate / double(1u << shift))) s = SlotOf(v);
        }
        SetPitch(*s, rate / double(1u << s->shift));

        std::array<float, 4> direct{};
        std::array<float, 2> reverb{};
        for (unsigned i = 0; i < levels.sendCount; ++i)
            for (const Submix& to : m_submixes)
            {
                if (to.voice != levels.sends[i].destination) continue;
                const std::array<float, 4>& m = levels.sends[i].matrix;
                for (unsigned c = 0; c < v.channels; ++c)
                {
                    const float l = m[c] * levels.volume, r = m[c + v.channels] * levels.volume;
                    direct[c] += to.direct[0] * l + to.direct[1] * r;
                    direct[c + v.channels] += to.direct[2] * l + to.direct[3] * r;
                    reverb[c] += to.reverb[0] * l + to.reverb[1] * r;
                }
            }
        SetLevels(*s, direct);
        s->reverbGain = reverb;

        if (s->paused != !v.playing)
        {
            s->paused = !v.playing;
            audrvVoiceSetPaused(&m_driver, s->id, s->paused);
        }
        if (v.playing)
        {
            Feed(v, *s);
            if (v.dead) return;
            if (SlotOf(v) == s)
            {
                // (played out: the slot is the next sound's, soon)
                s->idle = v.queue.empty() && s->played >= s->fed ? s->idle + 1 : 0;
                if (s->idle > kIdlePasses) Release(v);
            }
        }
    }
    if (v.callback) v.callback->OnVoiceProcessingPassEnd();
}

// ------------------------------------------------------------------------------------------------ the submixes
// What one unit into each submix voice becomes at the output and at the reverb's input. The later stages first: a
// submix voice only sends to a later one, or to the output.
void AudioRenderer::FlattenSubmixes(const IXAudio2& engine)
{
    m_submixes.clear();
    const float output = engine.master ? engine.master->CurrentLevels().volume : 0.0f;
    m_submixes.push_back({engine.master, {output, 0.0f, 0.0f, output}, {}});
    m_reverbVoice = nullptr;
    for (auto it = engine.submixes.rbegin(); it != engine.submixes.rend(); ++it)
    {
        const IXAudio2Voice::Levels levels = (*it)->CurrentLevels();
        Submix own{*it, {}, {}};
        for (unsigned i = 0; i < levels.sendCount; ++i)
            for (const Submix& to : m_submixes)
            {
                if (to.voice != levels.sends[i].destination) continue;
                const std::array<float, 4>& m = levels.sends[i].matrix;
                for (unsigned c = 0; c < 2; ++c)
                {
                    const float l = m[c] * levels.volume, r = m[c + 2] * levels.volume;
                    own.direct[c] += to.direct[0] * l + to.direct[1] * r;
                    own.direct[c + 2] += to.direct[2] * l + to.direct[3] * r;
                    own.reverb[c] += to.reverb[0] * l + to.reverb[1] * r;
                }
            }
        if ((*it)->effect)
        {
            // (its output is the reverb voice's level; its input adds the two sides up. One reverb: the games have one)
            m_reverbVoice = *it;
            m_reverbLevels = own.direct;
            own.direct = {};
            own.reverb = {1.0f, 1.0f};
        }
        m_submixes.push_back(own);
    }
}

void AudioRenderer::Reverb(const IXAudio2&)
{
    bool fed = false;
    if (m_reverbVoice)
        for (const Slot& s : m_slots)
            fed |= s.state == Slot::State::Playing && s.owner && !s.paused && (s.reverbGain[0] != 0.0f || s.reverbGain[1] != 0.0f);
    if (fed) m_reverbQuiet = 0;
    if (!m_reverbVoice || m_reverbQuiet > kReverbQuiet)
    {
        if (m_reverbSlot) m_reverbSlot->state = Slot::State::Leaving;
        m_reverbSlot = nullptr;
        for (Slot& s : m_slots) s.reverbAt = double(s.played);
        return;
    }
    if (!m_reverbSlot)
    {
        m_reverbQuiet = ~0u;   // (idle until a slot is there)
        if (!(m_reverbSlot = Take(2))) return;
        m_reverbQuiet = 0;
        Lead(*m_reverbSlot);
    }
    Slot& out = *m_reverbSlot;
    std::array<float, 4> levels = m_reverbLevels;
    for (float& l : levels) l *= 1.0f / kReverbScale;
    SetLevels(out, levels);
    while (out.fed - out.played < kReverbAhead)
    {
        const unsigned n = std::min(Room(out, kFrame), kFrame);
        if (!n) return;
        m_send.assign(n, 0.0f);
        for (Slot& s : m_slots)
        {
            if (s.state != Slot::State::Playing || !s.owner || s.paused) continue;
            // (behind what the ring still holds: from the DSP's own place on)
            if (s.reverbAt + kRing < double(s.fed) + kGuard) s.reverbAt = double(s.played);
            const float l = s.reverbGain[0] * (1.0f / 32768.0f), r = s.reverbGain[1] * (1.0f / 32768.0f);
            if (l == 0.0f && r == 0.0f)
            {
                s.reverbAt = std::min(s.reverbAt + s.pitch * n, double(s.fed));
                continue;
            }
            for (unsigned f = 0; f < n; ++f, s.reverbAt += s.pitch)
            {
                const uint64_t at = uint64_t(s.reverbAt);
                if (at + 1 >= s.fed) break;
                const float t = float(s.reverbAt - double(at));
                const int16_t* a = s.ring + (at & kMask) * s.channels;
                const int16_t* b = s.ring + ((at + 1) & kMask) * s.channels;
                m_send[f] += (float(a[0]) + float(b[0] - a[0]) * t) * l;
                if (s.channels == 2) m_send[f] += (float(a[1]) + float(b[1] - a[1]) * t) * r;
            }
        }
        int16_t* o = out.ring + (out.fed & kMask) * 2;
        float peak = 0.0f;
        for (unsigned f = 0; f < n; ++f)
        {
            float l = 0.0f, r = 0.0f;
            m_reverbVoice->Reverb(m_send[f], 0.0f, l, r);
            peak = std::max(peak, std::max(std::fabs(l), std::fabs(r)));
            o[f * 2] = ToPcm16(l * kReverbScale);
            o[f * 2 + 1] = ToPcm16(r * kReverbScale);
        }
        m_reverbQuiet = fed || peak > 1.0f / 32768.0f ? 0 : m_reverbQuiet + 1;
        if (!Queue(out, n)) return;
    }
}

// ------------------------------------------------------------------------------------------------ a pass
void AudioRenderer::Service(IXAudio2& engine, unsigned frames)
{
    ++m_pass;
    engine.mixing = true;
    for (IXAudio2EngineCallback* c : engine.callbacks) c->OnProcessingPassStart();
    FlattenSubmixes(engine);
    m_voices.assign(engine.voices.begin(), engine.voices.end());   // (a callback may create or destroy some)
    for (IXAudio2SourceVoice* v : m_voices) ServiceVoice(*v, frames);
    Reverb(engine);
    Retire();
    for (IXAudio2EngineCallback* c : engine.callbacks) c->OnProcessingPassEnd();
    engine.mixing = false;
    for (IXAudio2Voice* v : engine.graveyard) delete v;
    engine.graveyard.clear();
}

// The slots let go of: their levels to nothing over a renderer frame, then the renderer's voice dropped, then the
// slot free once the DSP is past it.
void AudioRenderer::Retire()
{
    for (Slot& s : m_slots)
        switch (s.state)
        {
        case Slot::State::Playing: break;
        case Slot::State::Leaving:
            SetLevels(s, {});
            s.state = Slot::State::Fading;
            s.since = m_pass;
            break;
        case Slot::State::Fading:
            if (m_pass - s.since < kRest) break;
            audrvVoiceDrop(&m_driver, s.id);
            s.state = Slot::State::Resting;
            s.since = m_pass;
            break;
        case Slot::State::Resting:
            if (m_pass - s.since >= kRest) s.state = Slot::State::Free;
            break;
        case Slot::State::Free: break;
        }
}

// What the renderer played up to the last update.
void AudioRenderer::Collect(IXAudio2&)
{
    for (Slot& s : m_slots)
    {
        if (s.state != Slot::State::Playing) continue;
        uint64_t done = s.played;
        while (s.count && s.slices[s.first].state == AudioDriverWaveBufState_Done)
        {
            done = std::max(done, s.ends[s.first]);
            s.freed = s.ends[s.first];
            s.first = (s.first + 1) % kSlices;
            --s.count;
        }
        // (within a slice by the renderer's count of frames, whenever that started over)
        const uint32_t counter = audrvVoiceGetPlayedSampleCount(&m_driver, s.id);
        const uint32_t step = counter >= s.counter ? counter - s.counter : counter;
        s.counter = counter;
        s.played = std::min(std::max(s.played + step, done), s.count ? s.ends[s.first] : s.fed);
        if (s.owner) s.owner->played = SourcePlayed(s) << 32;
    }
}
}  // namespace CaneSwitch
