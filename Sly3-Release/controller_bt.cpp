#ifdef _WIN32
#include "controller_bt.h"
#include "controller_speaker.h"
#include "controller_bt_sense.h"

#include <SDL.h>
#include <SDL_hidapi.h>
extern "C"
{
#include <libavcodec/avcodec.h>
#include <libavutil/opt.h>
}

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <memory>
#include <system_error>
#include <thread>

namespace
{
// Windows exposes the Bluetooth HID service in the interface path. Product IDs alone
// would also match the USB interfaces, which have different report formats.
constexpr const char* kBluetoothHid = R"(\\?\hid#{00001124-0000-1000-8000-00805f9b34fb})";
constexpr unsigned short kSony = 0x054c;
constexpr unsigned short kDS4V1 = 0x05c4;
constexpr unsigned short kSenseEdge = 0x0df2;

bool IsSense(unsigned short product) { return product == kDualSense || product == kSenseEdge; }

// Protocol notes: https://padforge.org/docs/reference/controller-audio-internals/
// https://github.com/hbashton/DS4Windows/blob/main/DS4Windows/DS4Control/DualShock4BluetoothAudioProtocol.cs
// Keep the 4 ms input interval used by SDL2's PS4 effects driver, even during dialogue.
constexpr uint8_t kPollInterval = 4;
constexpr int kSbcBytes = 109;
constexpr int kOpusBytes = 200;
constexpr int kSbcFrames = 4;
constexpr int kDS4Samples = 768;    // 16 ms at 48 kHz -> four 128-sample SBC frames at 32 kHz
constexpr int kSenseSamples = 512;  // 10 2/3 ms on the device -> one 480-sample Opus frame

template<size_t N>
void SignDS4(std::array<uint8_t, N>& report)
{
    const uint8_t prefix = 0xa2;
    const uint32_t crc = SDL_crc32(SDL_crc32(0, &prefix, 1), report.data(), N - 4);
    for (int i = 0; i < 4; ++i) report[N - 4 + i] = uint8_t(crc >> (8 * i));
}

std::array<uint8_t, 78> DS4Control(bool enabled)
{
    std::array<uint8_t, 78> packet{};
    packet[0] = 0x11;
    packet[1] = 0xc0 | kPollInterval;
    packet[2] = enabled ? 0xa0 : 0;
    packet[3] = 0x80;  // Speaker volume only. SDL retains ownership of motors and lights.
    packet[24] = enabled ? 0x4f : 0;
    SignDS4(packet);
    return packet;
}

using AudioBytes = std::array<uint8_t, kSbcFrames * kSbcBytes>;

std::array<uint8_t, 462> DS4Audio(const AudioBytes& audio, uint16_t frame)
{
    std::array<uint8_t, 462> packet{};
    packet[0] = 0x17;
    packet[1] = 0x40 | kPollInterval;
    packet[2] = 0xa0;  // Normal gamepad input, microphone off
    packet[3] = uint8_t(frame);
    packet[4] = uint8_t(frame >> 8);
    packet[5] = 0x02;  // Built-in speaker
    std::copy(audio.begin(), audio.end(), packet.begin() + 6);
    SignDS4(packet);
    return packet;
}

// Windows ships SBC and libopus. Custom FFmpeg builds may lack either encoder.
// Check actual frame sizes and headers before opening a controller.
struct Encoder
{
    AVCodecContext* context = nullptr;
    AVFrame* frame = nullptr;
    AVPacket* packet = nullptr;
    bool sense = false;

    ~Encoder()
    {
        // The worker has already sent the silence following the last line. Drain
        // libopus' delayed padding locally so closing does not emit a false warning.
        if (context && packet && avcodec_is_open(context) && avcodec_send_frame(context, nullptr) >= 0)
            while (avcodec_receive_packet(context, packet) >= 0) av_packet_unref(packet);
        av_packet_free(&packet);
        av_frame_free(&frame);
        avcodec_free_context(&context);
    }

    int Samples() const { return sense ? kSenseSamples : kDS4Samples; }

    static const AVCodec* Codec(bool dualSense)
    {
        // The loaded FFmpeg build cannot gain a codec on a controller reconnect.
        static const AVCodec* const codecs[] = {avcodec_find_encoder_by_name("sbc"),
                                                avcodec_find_encoder_by_name("libopus")};
        return codecs[dualSense];
    }

    bool Init(bool dualSense)
    {
        sense = dualSense;
        const AVCodec* codec = Codec(sense);
        if (!codec) return false;
        context = avcodec_alloc_context3(codec);
        frame = av_frame_alloc();
        packet = av_packet_alloc();
        if (!context || !frame || !packet) return false;
        context->sample_rate = sense ? 48000 : 32000;
        context->sample_fmt = AV_SAMPLE_FMT_S16;
        context->time_base = AVRational{1, context->sample_rate};
        av_channel_layout_default(&context->ch_layout, 2);
        context->bit_rate = 160000;
        if (sense)
        {
            if (av_opt_set(context->priv_data, "application", "audio", 0) < 0 ||
                av_opt_set(context->priv_data, "frame_duration", "10", 0) < 0 ||
                av_opt_set(context->priv_data, "vbr", "off", 0) < 0) return false;
        }
        else
        {
            // FFmpeg selects joint stereo below 180 kbit/s. Force bitpool 48
            // independently to get the controller's 109-byte frames.
            context->global_quality = 48 * FF_QP2LAMBDA;
        }
        if (avcodec_open2(context, codec, nullptr) < 0 || context->frame_size != (sense ? 480 : 128))
            return false;
        frame->nb_samples = context->frame_size;
        frame->sample_rate = context->sample_rate;
        frame->format = context->sample_fmt;
        frame->pts = 0;
        if (av_channel_layout_copy(&frame->ch_layout, &context->ch_layout) < 0 ||
            av_frame_get_buffer(frame, 0) < 0) return false;
        std::array<float, kDS4Samples> silent{};
        AudioBytes bytes{};
        return Encode(silent.data(), bytes);
    }

    bool Encode(const float* mono, AudioBytes& bytes)
    {
        const int count = sense ? 1 : kSbcFrames;
        const int size = sense ? kOpusBytes : kSbcBytes;
        const int samples = frame->nb_samples;
        // Both rates have integral packet boundaries. Weight each source interval
        // by its overlap with the output sample, then duplicate the mono dialogue.
        const int src = sense ? 16 : 3;
        const int dst = sense ? 15 : 2;
        for (int n = 0; n < count; ++n)
        {
            if (av_frame_make_writable(frame) < 0) return false;
            auto* out = reinterpret_cast<int16_t*>(frame->data[0]);
            for (int i = 0; i < samples; ++i)
            {
                const int start = (n * samples + i) * src;
                const int j = start / dst;
                const int weight = dst - start % dst;
                const float value = (mono[j] * weight + mono[j + 1] * (src - weight)) / src;
                out[i * 2] = out[i * 2 + 1] = int16_t(std::clamp(value, -1.0f, 1.0f) * 32767);
            }
            if (avcodec_send_frame(context, frame) < 0 || avcodec_receive_packet(context, packet) < 0)
                return false;
            frame->pts += samples;
            const uint8_t* p = packet->data;
            const bool valid = packet->size == size &&
                (sense ? (p[0] & 3) == 0 : p[0] == 0x9c && p[1] == 0x7d && p[2] == 48);
            if (valid) std::memcpy(bytes.data() + n * size, p, size);
            av_packet_unref(packet);
            if (!valid) return false;
        }
        return true;
    }
};

struct Speaker
{
    Encoder encoder;
    SDL_hid_device* hid = nullptr;
    std::thread thread;
    SDL_sem* wake = nullptr;
    std::atomic<bool> ready{false};
    std::array<float, 6144> ring{};  // 128 ms ceiling, with no allocation or wait in the mixer
    std::atomic<uint64_t> written{0}, read{0};
    size_t tail = 0;
    uint8_t sequence = 0;
    uint16_t frame = 0;

    ~Speaker()
    {
        ready.store(false);
        if (thread.joinable())
        {
            SDL_SemPost(wake);
            thread.join();
        }
        if (wake) SDL_DestroySemaphore(wake);
        if (hid) SDL_hid_close(hid);
    }

    bool Queue(const float* stereo, size_t frames)
    {
        if (!ready.load()) return false;
        const uint64_t pos = written.load();
        if (frames > ring.size() - size_t(pos - read.load()))
        {
            ready.store(false); // Stalled link. Pass this and subsequent blocks through to the game.
            SDL_SemPost(wake);
            return false;
        }
        bool audible = false;
        for (size_t i = 0; i < frames; ++i)
        {
            const float sample = (stereo[2 * i] + stereo[2 * i + 1]) * 0.5f;
            ring[(pos + i) % ring.size()] = sample;
            audible |= sample != 0.0f;
        }
        if (audible) tail = 3840;
        else if (!tail) return true; // No audio traffic at idle, including immediately after opening.
        else tail -= std::min(frames, tail);
        written.store(pos + frames);
        SDL_SemPost(wake);
        return true;
    }

    template<size_t N>
    bool Write(const std::array<uint8_t, N>& packet)
    {
        // Windows HIDCLASS can pad writes to the largest report length.
        return SDL_hid_write(hid, packet.data(), N) >= int(N);
    }

    bool Control(bool enable)
    {
        return encoder.sense ? Write(DualSenseBtControl(enable, sequence++)) : Write(DS4Control(enable));
    }

    bool Send(const float* mono)
    {
        AudioBytes bytes{};
        if (!encoder.Encode(mono, bytes)) return false;
        if (encoder.sense) return Write(DualSenseBtAudio(bytes.data(), sequence++, uint8_t(frame++)));
        const auto packet = DS4Audio(bytes, frame);
        frame += kSbcFrames;
        return Write(packet);
    }

    void Run()
    {
        using Clock = std::chrono::steady_clock;
        const int samples = encoder.Samples();
        const auto interval = std::chrono::nanoseconds(1000000000LL * samples / 48000);
        auto next = Clock::now();
        bool armed = false;
        std::array<float, kDS4Samples> mono{};
        while (ready.load())
        {
            const uint64_t pos = read.load();
            if (written.load() - pos < uint64_t(samples))
            {
                const int status = SDL_SemWaitTimeout(wake, armed ? 180 : SDL_MUTEX_MAXWAIT);
                if (status == SDL_MUTEX_TIMEDOUT && armed)
                {
                    if (!Control(false)) break;
                    armed = false;
                }
                else if (status < 0) break;
                continue;
            }
            for (int i = 0; i < samples; ++i) mono[i] = ring[(pos + i) % ring.size()];
            read.store(pos + samples);
            if (!armed)
            {
                if (!Control(true)) break;
                armed = true;
                next = Clock::now();
            }
            std::this_thread::sleep_until(next);
            if (!ready.load() || !Send(mono.data())) break;
            // Preserve the long-term cadence across the OS scheduler's timer rounding.
            next += interval;
            if (next + interval < Clock::now()) next = Clock::now();
        }
        if (ready.exchange(false))
            std::fprintf(stderr, "audio: Bluetooth dialogue write failed, using game audio\n");
        if (armed) Control(false);
    }
};

std::unique_ptr<Speaker> s_speaker;
} // namespace

bool IsBluetoothPad(const char* path, unsigned short product)
{
    return path && SDL_strncasecmp(path, kBluetoothHid, std::strlen(kBluetoothHid)) == 0 &&
           (product == kDualShock4V2 || product == kDS4V1 || IsSense(product));
}

BluetoothSpeakerDevice FindBluetoothDialogueDevice(const std::string& activePath, unsigned short product)
{
    using Devices = std::unique_ptr<SDL_hid_device_info, decltype(&SDL_hid_free_enumeration)>;
    const Devices devices(SDL_hid_enumerate(kSony, product), SDL_hid_free_enumeration);
    BluetoothSpeakerDevice found;
    for (const auto* pad = devices.get(); pad; pad = pad->next)
    {
        if (pad->vendor_id != kSony || pad->usage_page != 1 || pad->usage != 5 ||
            !IsBluetoothPad(pad->path, pad->product_id)) continue;
        if (!activePath.empty() && SDL_strcasecmp(activePath.c_str(), pad->path)) continue;
        if (!found.path.empty()) return {};
        found = {pad->path, pad->product_id};
    }
    return found;
}

bool OpenBluetoothSpeaker(const std::string& path, unsigned short product)
{
    if (s_speaker || !IsBluetoothPad(path.c_str(), product)) return false;
    const bool sense = IsSense(product);
    // Audio device polling runs every two seconds. Avoid allocating the queue
    // for a missing codec. Retry transient init, transport and reconnect failures.
    static bool reported[2]{};
    const bool available = Encoder::Codec(sense) != nullptr;
    if (!available && reported[sense]) return false;
    auto speaker = std::make_unique<Speaker>();
    if (!speaker->encoder.Init(sense))
    {
        if (!reported[sense])
            std::fprintf(stderr, "audio: Bluetooth speaker encoder %s (%s), using game audio\n",
                         available ? "initialization failed" : "unavailable", sense ? "libopus" : "sbc");
        reported[sense] = true;
        return false;
    }
    reported[sense] = false;
    speaker->hid = SDL_hid_open_path(path.c_str(), 0);
    speaker->wake = SDL_CreateSemaphore(0);
    if (!speaker->hid || !speaker->wake) return false;
    speaker->ready.store(true);
    try { speaker->thread = std::thread(&Speaker::Run, speaker.get()); }
    catch (const std::system_error&) { return false; }
    s_speaker = std::move(speaker);
    return true;
}

bool BluetoothSpeakerReady() { return s_speaker && s_speaker->ready.load(); }
bool SubmitBluetoothDialogue(const float* stereo, size_t frames)
{
    return s_speaker && s_speaker->Queue(stereo, frames);
}
void CloseBluetoothSpeaker() { s_speaker.reset(); }

bool BluetoothSpeakerSelfTest()
{
    // No physical device opened or written. Validate the shipped codecs and framing.
    Speaker queue;
    queue.wake = SDL_CreateSemaphore(0);
    if (!queue.wake) return false;
    queue.ready.store(true);
    std::array<float, 480 * 2> stereo{};
    if (!queue.Queue(stereo.data(), 480) || queue.written.load() != 0) return false;
    stereo[1] = 0.25f;
    if (!queue.Queue(stereo.data(), 480) || queue.written.load() != 480 || queue.ring[0] != 0.125f)
        return false;
    // Simulate a stalled transport. The block that would overflow must go to the game.
    for (int i = 0; i < 11; ++i)
        if (!queue.Queue(stereo.data(), 480)) return false;
    if (queue.Queue(stereo.data(), 480) || queue.ready.load()) return false;
    Encoder ds4, sense;
    AudioBytes bytes{};
    std::array<float, kDS4Samples> test{};
    for (size_t i = 0; i < test.size(); ++i) test[i] = i % 64 < 32 ? 0.05f : -0.05f;
    const bool opus = DualSenseBtSelfTest() && sense.Init(true) && sense.Encode(test.data(), bytes);
    const bool sbc = ds4.Init(false) && ds4.Encode(test.data(), bytes);
    const auto packet = DS4Audio(bytes, 0xfffc);
    const auto control = DS4Control(true);
    // Independent zlib.crc32 vectors, including the 0xA2 prefix and all padding.
    constexpr uint8_t controlCrc[] = {0x4c, 0x4e, 0xfe, 0x8c};
    constexpr uint8_t reportCrc[] = {0xb8, 0xf4, 0x4e, 0x2f};
    const auto emptyPacket = DS4Audio({}, 0xfffc);
    const bool ds4Ready = sbc && packet[0] == 0x17 && packet[1] == 0x44 && packet[2] == 0xa0 &&
           packet[3] == 0xfc && packet[4] == 0xff && packet[5] == 2 &&
           std::equal(bytes.begin(), bytes.end(), packet.begin() + 6) &&
           std::equal(emptyPacket.begin() + 458, emptyPacket.end(), reportCrc) &&
           std::equal(control.begin() + 74, control.end(), controlCrc) &&
           control[0] == 0x11 && control[3] == 0x80 && control[24] == 0x4f &&
           IsBluetoothPad(kBluetoothHid, kDualShock4V2) && !IsBluetoothPad(kBluetoothHid, 0) &&
           DS4Control(false)[24] == 0 && !IsBluetoothPad(R"(\\?\hid#vid_054c&pid_09cc)", kDualShock4V2);
    std::printf("audio: offline Bluetooth framing, DS4 SBC %s, DualSense libopus %s\n",
                ds4Ready ? "PASS" : "FAIL", opus ? "PASS" : "FAIL");
    return ds4Ready && opus;
}
#endif
