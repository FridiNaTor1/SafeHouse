#include "gadget_audio.h"

#include "audio.h"
#include "sound.h"
#include "wavfile.h"
#include "../platform/platform.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <limits>

extern int g_iframeMain;

namespace sly3
{
struct MODGADGETSOUND
{
    std::string filename;
    std::vector<int16_t> pcm;
    int channels = 0;
    int rate = 0;
};

namespace
{
constexpr std::streamoff kMaximumBytes = 4 * 1024 * 1024;
constexpr int kMaximumSeconds = 10;
constexpr int kMaximumVoices = 8;

class CModGadgetSound final : public CSnd
{
public:
    explicit CModGadgetSound(const std::shared_ptr<const MODGADGETSOUND>& clip) : m_clip(clip) {}

    void StartIop() override
    {
        const auto frames = m_clip->pcm.size() / static_cast<std::size_t>(m_clip->channels);
        if (!m_stream.FOpen(m_clip->channels, m_clip->rate) || !m_stream.FPush(m_clip->pcm.data(), frames, true))
        {
            Finish();
            return;
        }
        SendChanges();
        m_stream.Start();
        m_h = std::numeric_limits<uint32_t>::max();  // A local PCM voice has no 989snd handle.
        SetDirty(0x1F1, 0);
        if (static const bool s_trace = std::getenv("SLY2N_GADGETPRINT") != nullptr; s_trace)
            std::printf("jetpack-audio: %s %zu frames %d Hz %d ch frame %d\n", m_clip->filename.c_str(), frames,
                        m_clip->rate, m_clip->channels, g_iframeMain);
    }

    void StopIop() override { m_stream.Close(); }
    void PauseIop() override { m_stream.Stop(); }
    void ResumeIop() override { m_stream.Start(); }

    void SendChanges() override
    {
        // As with 989snd group 3, the effects slider is stored as the square root of the output gain.
        const float effectsGain = g_sound.agChannel[3];
        const float gain = m_gVolCur * effectsGain * effectsGain;
        const float balance = std::sin(float(m_pan) * 0.01745329252f);
        m_stream.SetLevels(gain * (1.0f - std::max(balance, 0.0f)), gain * (1.0f + std::min(balance, 0.0f)));
    }

    void Requests() override
    {
        if (m_stream.CBufferQueued() == 0) Finish();
        else SendChanges();
    }

private:
    void Finish()
    {
        StopIop();
        m_h = 0;
        SetDirty(0x1FFF, 0);
    }

    std::shared_ptr<const MODGADGETSOUND> m_clip;
    CPcmStream m_stream;
};
}

std::shared_ptr<const MODGADGETSOUND> ReadGadgetSound(const std::filesystem::path& path, std::string& error)
{
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    const std::streamoff size = input ? std::streamoff(input.tellg()) : -1;
    if (size <= 0 || size > kMaximumBytes)
    {
        error = "WAV missing, unreadable or larger than 4 MiB";
        return {};
    }
    const PFNWAVREAD read = [&](uint64_t offset, void* destination, std::size_t count) {
        if (offset > uint64_t(size) || count > uint64_t(size) - offset) return false;
        input.clear();
        return static_cast<bool>(input.seekg(std::streamoff(offset)).read(static_cast<char*>(destination), std::streamsize(count)));
    };
    WAVINFO info;
    if (!FParseWav(read, uint64_t(size), info, &error)) return {};
    if (info.format != 1 || info.bits != 16 || info.cch < 1 || info.cch > 2 || info.rate < 8000 || info.rate > 48000
        || info.cframe == 0 || info.cframe > uint64_t(info.rate) * kMaximumSeconds)
    {
        error = "use a 16-bit PCM WAV, mono or stereo, 8-48 kHz, up to 10 seconds";
        return {};
    }
    auto clip = std::make_shared<MODGADGETSOUND>();
    clip->filename = cane::utf8(path.filename());
    clip->channels = info.cch;
    clip->rate = info.rate;
    clip->pcm.resize(std::size_t(info.cframe) * info.cch);
    if (!FReadWavFrames(read, info, 0, std::size_t(info.cframe), clip->pcm.data()))
    {
        error = "could not read WAV samples";
        return {};
    }
    return clip;
}

static CSndRef StartGadgetClip(const std::shared_ptr<const MODGADGETSOUND>& clip, ALO* owner, const glm::vec3* position)
{
    if (!clip || (!owner && !position)) return {};
    std::lock_guard<std::recursive_mutex> lock(g_mtxSound);
    const auto voices = std::count_if(g_sound.apsndActive.begin(), g_sound.apsndActive.end(),
        [](CSnd* sound) { return dynamic_cast<CModGadgetSound*>(sound) != nullptr; });
    if (voices >= kMaximumVoices) return {};
    CSndRef sound(new CModGadgetSound(clip));
    if (owner) sound->SetSource(owner);
    else sound->SetPosition(*position);
    sound->Start();
    return sound;
}

// The SDK's positional one-shot stays independent of any equipped ability.
bool FPlayGadgetSound(const std::shared_ptr<const MODGADGETSOUND>& clip, const glm::vec3& position)
{
    return static_cast<bool>(StartGadgetClip(clip, nullptr, &position));
}

CSndRef PlayGadgetClip(const std::shared_ptr<const MODGADGETSOUND>& clip, ALO* owner)
{
    return StartGadgetClip(clip, owner, nullptr);
}
}
