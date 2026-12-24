#pragma once
// The console's audio renderer (audren) behind audio_switch.h's XAudio2 subset: the audio DSP resamples, scales and
// mixes every source voice; the CPU only copies each voice's next samples and sends the levels.
//
// A source voice plays through a "slot": one renderer voice and a ring of 16-bit samples in memory the renderer sees.
// Every pass copies the voice's next frames into the ring (its loops, play regions, formats and buffer ends resolved
// on the way), so the games' own buffers are never shared with the DSP: a voice destroyed or flushed lets go of them
// at once. The submix voices have no counterpart: their levels are folded into each voice's own (they only scale), and
// the one with the reverb runs on the CPU, over the voices that send to it, into a stereo voice of its own.
//
// The audio thread calls Service with the engine locked, Commit without it (a service call), then Collect locked.
#include "audio_switch.h"

#include <switch.h>

#include <array>
#include <memory>
#include <vector>

namespace CaneSwitch
{
class AudioRenderer
{
public:
    static constexpr unsigned kRate = 48000;
    static constexpr unsigned kFrame = 240;       // the renderer's frame: 5 ms
    static constexpr int kVoices = 96;            // (the games hold 48 SPU2 voices, their streams and the fading ones)
    static constexpr unsigned kRing = 8192;       // frames a slot's ring holds (a power of two)
    static constexpr unsigned kAhead = 2400;      // output frames kept queued: 50 ms
    static constexpr unsigned kSlice = 600;       // ... in pieces of 12.5 ms (the renderer takes four at a time)
    static constexpr unsigned kSlices = 12;

    // nullptr: the renderer is not available (*rc says why)
    static std::unique_ptr<AudioRenderer> Open(Result* rc);
    ~AudioRenderer();

    // The renderer's next frame, `ns` at most; false: no frame came.
    bool Wait(uint64_t ns);
    Result Start() { return audrenStartAudioRenderer(); }
    // `frames` renderer frames passed since the last pass: the voices' next samples and levels.
    void Service(IXAudio2& engine, unsigned frames);
    Result Commit();
    void Collect(IXAudio2& engine);

    // (any thread, the engine locked) the voice lets go of its slot, which fades out; its samples not yet played.
    void Release(IXAudio2SourceVoice& voice);
    static bool Pending(const IXAudio2SourceVoice& voice);
    // The reverb runs: it needs a pass every renderer frame.
    bool EveryFrame() const { return m_reverbSlot != nullptr; }

    struct Slot
    {
        enum class State : uint8_t { Free, Playing, Leaving, Fading, Resting };
        State state = State::Free;
        IXAudio2SourceVoice* owner = nullptr;
        int id = 0;
        unsigned channels = 1;
        unsigned shift = 0;             // the ring holds one frame for 2^shift of the source's
        bool paused = false;
        int16_t* ring = nullptr;
        uint64_t fed = 0, played = 0;   // ring frames written and played since the slot was taken
        uint64_t freed = 0;             // ... the end of the last slice played whole
        uint64_t lead = 0;              // the silent ones before the first
        uint64_t base = 0;              // the source frames the voice had played before this slot
        uint32_t counter = 0;           // the renderer's count of played frames at the last pass
        std::array<AudioDriverWaveBuf, kSlices> slices{};
        std::array<uint64_t, kSlices> ends{};
        unsigned first = 0, count = 0;
        uint64_t since = 0;             // the pass the state was entered at
        unsigned idle = 0;
        double pitch = 1.0;             // ring frames per output frame
        double reverbAt = 0.0;          // the reverb's own place in the ring
        std::array<float, 2> reverbGain{};
    };

private:
    AudioRenderer() = default;
    struct Submix;

    Slot* Take(unsigned channels);
    void SetPitch(Slot& s, double pitch);
    void SetLevels(Slot& s, const std::array<float, 4>& gains);
    bool Queue(Slot& s, unsigned frames);
    unsigned Room(const Slot& s, unsigned wanted) const;
    void Lead(Slot& s);
    void Feed(IXAudio2SourceVoice& v, Slot& s);
    bool Resample(IXAudio2SourceVoice& v, unsigned shift, double pitch);
    void ServiceVoice(IXAudio2SourceVoice& v, unsigned frames);
    void FlattenSubmixes(const IXAudio2& engine);
    void Reverb(const IXAudio2& engine);
    void Retire();

    AudioDriver m_driver{};
    bool m_service = false, m_created = false, m_started = false;
    void* m_memory = nullptr;
    size_t m_memorySize = 0;
    int m_pool = -1;
    std::array<Slot, kVoices> m_slots{};
    unsigned m_next = 0;                // where the search for a free slot starts (the longest unused first)
    uint64_t m_pass = 0;
    std::vector<IXAudio2SourceVoice*> m_voices;

    // A submix voice's levels to the output, through the submixes after it: [output][input], and to the reverb's input.
    struct Submix
    {
        const IXAudio2Voice* voice = nullptr;
        std::array<float, 4> direct{};
        std::array<float, 2> reverb{};
    };
    std::vector<Submix> m_submixes;
    IXAudio2SubmixVoice* m_reverbVoice = nullptr;
    std::array<float, 4> m_reverbLevels{};
    Slot* m_reverbSlot = nullptr;
    unsigned m_reverbQuiet = ~0u;       // blocks the reverb put out nothing audible for (none yet: it has not run)
    std::vector<int16_t> m_scratch;
    std::vector<float> m_send;
};

// (audio_switch.cpp) The front buffer's loops and end, with their callbacks: false when the
// queue ran dry (or a callback destroyed the voice).
bool AdvanceVoice(IXAudio2SourceVoice& v);
// One source frame's channel as a float.
float SampleOf(const WAVEFORMATEX& format, const BYTE* data, UINT32 frame, UINT32 channel);
// The frame after the last the voice plays straight on from its place, in its front buffer.
UINT32 RunEnd(const IXAudio2SourceVoice& v);
// The bytes the voice lacks for `frames` output frames (OnVoiceProcessingPassStart's argument).
UINT32 BytesRequired(const IXAudio2SourceVoice& v, unsigned frames);
}  // namespace CaneSwitch
