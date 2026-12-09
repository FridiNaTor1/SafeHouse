// The game's Bink movies. See movie.h.
#include "movie.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <deque>
#include <mutex>
#include <stdexcept>
#include <string>
#include <vector>

#include "audio/scream.h"
#include "audio/xvag.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libswscale/swscale.h>
}

namespace cane::sly4 {
namespace {

template <typename T, void (*Free)(T**)>
using AvPtr = std::unique_ptr<T, decltype([](T* value) { Free(&value); })>;

void checkAv(int result, const char* operation) {
    if (result >= 0) return;
    char error[AV_ERROR_MAX_STRING_SIZE]{};
    av_strerror(result, error, sizeof(error));
    throw std::runtime_error(std::string(operation) + ": " + error);
}

std::atomic<int> g_language{0};
std::atomic<float> g_volume{1.0f};
std::mutex g_playingMutex;
std::vector<uint32_t> g_playing;   // (the mixer ids of the movies playing now: SetMovieVolume reaches them)

// the decoded movie sound for the mixer: interleaved stereo 16-bit frames, filled as the video is read, emptied on the
// audio thread (an empty buffer is an underrun: silence)
class MovieSound : public scream::PcmSource {
public:
    explicit MovieSound(int rate) : m_rate(rate) {}
    int Channels() const override { return 2; }
    int Rate() const override { return m_rate; }
    uint64_t TotalFrames() const override { return 0; }
    bool Rewind() override { return false; }
    int Read(int16_t* out, int frames) override {
        std::lock_guard<std::mutex> lk(m_mutex);
        const int n = std::min(frames, int(m_samples.size() / 2));
        for (int i = 0; i < n * 2; ++i) out[i] = m_samples[size_t(i)];
        m_samples.erase(m_samples.begin(), m_samples.begin() + n * 2);
        return n;
    }
    void Push(const std::vector<float>& stereo) {
        std::lock_guard<std::mutex> lk(m_mutex);
        for (float s : stereo) m_samples.push_back(int16_t(std::lround(std::clamp(s, -1.0f, 1.0f) * 32767.0f)));
    }

private:
    int m_rate;
    std::mutex m_mutex;
    std::deque<int16_t> m_samples;
};

}  // namespace

void SetMovieLanguage(int languageIndex) { g_language = std::max(0, languageIndex); }

void SetMovieVolume(float volume) {
    g_volume = std::max(0.0f, volume);
    std::lock_guard<std::mutex> lk(g_playingMutex);
    for (uint32_t id : g_playing) scream::SetExternalVolume(id, g_volume);
}

struct BinkMovie::Impl {
    AvPtr<AVFormatContext, avformat_close_input> format;
    AvPtr<AVCodecContext, avcodec_free_context> decoder;
    AvPtr<AVFrame, av_frame_free> frame;
    AvPtr<AVPacket, av_packet_free> packet;
    std::unique_ptr<SwsContext, decltype(&sws_freeContext)> scaler{nullptr, sws_freeContext};
    int streamIndex = -1;
    AVRational timeBase{};
    int64_t duration = 0;
    int width = 0, height = 0;
    int pixelFormat = AV_PIX_FMT_NONE;
    std::vector<uint8_t> pixels;
    int64_t decoded = 0;
    bool flushed = false, finished = false;
    // the sound tracks (FUN_004d24dc): each decoded to stereo (mono to both sides, as Bink plays a mono track on a
    // stereo output without speaker volumes), summed into `sound` as far as every track has decoded
    struct Track {
        int stream = -1;
        AvPtr<AVCodecContext, avcodec_free_context> decoder;
        std::deque<float> pending;   // interleaved stereo
        bool ended = false;
    };
    std::vector<Track> tracks;
    AvPtr<AVFrame, av_frame_free> audioFrame;
    std::shared_ptr<MovieSound> sound;
    uint32_t mixerId = 0;

    Track* trackFor(int stream) {
        for (Track& t : tracks)
            if (t.stream == stream) return &t;
        return nullptr;
    }
    void receive(Track& t) {
        for (;;) {
            const int r = avcodec_receive_frame(t.decoder.get(), audioFrame.get());
            if (r == AVERROR(EAGAIN)) return;
            if (r == AVERROR_EOF) {
                t.ended = true;
                return;
            }
            checkAv(r, "Decoding Bink audio");
            const AVFrame& f = *audioFrame;
            const int ch = f.ch_layout.nb_channels, n = f.nb_samples;
            const bool planar = av_sample_fmt_is_planar(AVSampleFormat(f.format)) != 0;
            const AVSampleFormat packed = av_get_packed_sample_fmt(AVSampleFormat(f.format));
            auto sample = [&](int c, int i) -> float {
                const int cc = std::min(c, ch - 1);
                if (packed == AV_SAMPLE_FMT_FLT)
                    return planar ? reinterpret_cast<const float*>(f.extended_data[cc])[i]
                                  : reinterpret_cast<const float*>(f.extended_data[0])[i * ch + cc];
                if (packed == AV_SAMPLE_FMT_S16)
                    return (planar ? reinterpret_cast<const int16_t*>(f.extended_data[cc])[i]
                                   : reinterpret_cast<const int16_t*>(f.extended_data[0])[i * ch + cc]) / 32768.0f;
                return 0.0f;
            };
            for (int i = 0; i < n; ++i) t.pending.push_back(sample(0, i)), t.pending.push_back(sample(1, i));
            av_frame_unref(audioFrame.get());
        }
    }
    // every track's frames that all of them have (an ended track counts as silence)
    void mix() {
        if (!sound) return;
        size_t frames = SIZE_MAX;
        bool any = false;
        for (const Track& t : tracks)
            if (!t.ended || !t.pending.empty()) {
                any = true;
                if (!t.ended) frames = std::min(frames, t.pending.size() / 2);
            }
        if (!any) return;
        if (frames == SIZE_MAX) {   // (all ended: what is left)
            frames = 0;
            for (const Track& t : tracks) frames = std::max(frames, t.pending.size() / 2);
        }
        if (!frames) return;
        std::vector<float> out(frames * 2, 0.0f);
        for (Track& t : tracks) {
            const size_t n = std::min(frames * 2, t.pending.size());
            for (size_t i = 0; i < n; ++i) out[i] += t.pending[i];
            t.pending.erase(t.pending.begin(), t.pending.begin() + long(n));
        }
        sound->Push(out);
    }
};

BinkMovie::BinkMovie(const std::filesystem::path& file) : m(std::make_unique<Impl>()) {
    const AVInputFormat* bink = av_find_input_format("bink");
    const AVCodec* codec = avcodec_find_decoder(AV_CODEC_ID_BINKVIDEO);
    if (!bink || !codec) throw std::runtime_error("The FFmpeg build needs the Bink demuxer and video decoder.");

    AVFormatContext* input = nullptr;
    const std::string url = "file:" + file.string();
    checkAv(avformat_open_input(&input, url.c_str(), bink, nullptr), "Opening the Bink movie");
    m->format.reset(input);

    m->streamIndex = av_find_best_stream(input, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    checkAv(m->streamIndex, "Finding the Bink video stream");
    const AVStream& stream = *input->streams[m->streamIndex];
    if (stream.codecpar->codec_id != codec->id || stream.duration <= 0 || stream.time_base.num <= 0 ||
        stream.time_base.den <= 0)
        throw std::runtime_error("Invalid Bink video stream.");
    m->timeBase = stream.time_base;
    m->duration = stream.duration;

    m->decoder.reset(avcodec_alloc_context3(codec));
    m->frame.reset(av_frame_alloc());
    m->packet.reset(av_packet_alloc());
    if (!m->decoder || !m->frame || !m->packet) throw std::bad_alloc();
    checkAv(avcodec_parameters_to_context(m->decoder.get(), stream.codecpar), "Reading Bink video parameters");
    constexpr int maxDimension = 4096;
    m->width = m->decoder->width, m->height = m->decoder->height;
    if (m->width <= 0 || m->height <= 0 || m->width > maxDimension || m->height > maxDimension)
        throw std::runtime_error("Unsupported Bink video dimensions.");
    m->decoder->max_pixels = int64_t(maxDimension) * maxDimension;
    m->decoder->err_recognition = AV_EF_EXPLODE;
    checkAv(avcodec_open2(m->decoder.get(), codec, nullptr), "Starting the Bink decoder");
    m->pixels.resize(size_t(m->width) * size_t(m->height) * 4);

    // the sound (FUN_004d24dc: BinkSetSoundTrack(5, {100, language, 101, 102, 103}); the demuxer gives each audio
    // stream its Bink track ID). A movie without a usable track, or no mixer, plays silent.
    const AVCodec* audioCodec = avcodec_find_decoder(AV_CODEC_ID_BINKAUDIO_DCT);
    if (!audioCodec || !scream::Initialized()) return;
    const int language = g_language;
    const int wanted[5]{100, language == 4 ? 30 : language, 101, 102, 103};
    int rate = 0;
    for (int id : wanted)
        for (unsigned i = 0; i < input->nb_streams; ++i) {
            const AVStream& s = *input->streams[i];
            if (s.codecpar->codec_type != AVMEDIA_TYPE_AUDIO || s.codecpar->codec_id != AV_CODEC_ID_BINKAUDIO_DCT || s.id != id) continue;
            if (rate && s.codecpar->sample_rate != rate) continue;   // (one rate for the mix; the game's are all 48 kHz)
            Impl::Track t;
            t.stream = int(i);
            t.decoder.reset(avcodec_alloc_context3(audioCodec));
            if (!t.decoder || avcodec_parameters_to_context(t.decoder.get(), s.codecpar) < 0 ||
                avcodec_open2(t.decoder.get(), audioCodec, nullptr) < 0)
                continue;
            rate = s.codecpar->sample_rate;
            m->tracks.push_back(std::move(t));
            break;
        }
    if (m->tracks.empty() || rate <= 0) return;
    m->audioFrame.reset(av_frame_alloc());
    if (!m->audioFrame) throw std::bad_alloc();
    m->sound = std::make_shared<MovieSound>(rate);
    m->mixerId = scream::PlayExternal(m->sound, g_volume);
    std::lock_guard<std::mutex> lk(g_playingMutex);
    if (m->mixerId) g_playing.push_back(m->mixerId);
}

BinkMovie::~BinkMovie() {
    if (m->mixerId) {
        scream::StopExternal(m->mixerId);
        std::lock_guard<std::mutex> lk(g_playingMutex);
        std::erase(g_playing, m->mixerId);
    }
}

int64_t BinkMovie::FrameCount() const { return m->duration; }
int64_t BinkMovie::FramesDecoded() const { return m->decoded; }
double BinkMovie::FrameSeconds() const { return av_q2d(m->timeBase); }
int BinkMovie::AudioTracks() const { return m->mixerId ? int(m->tracks.size()) : 0; }

bool BinkMovie::Next(MovieFrame* out) {
    for (;;) {
        if (m->finished) return false;
        const int result = avcodec_receive_frame(m->decoder.get(), m->frame.get());
        if (result >= 0) {
            AVFrame& f = *m->frame;
            if (f.width != m->width || f.height != m->height) throw std::runtime_error("Bink frame dimensions changed.");
            if (f.format != m->pixelFormat) {
                m->pixelFormat = f.format;
                m->scaler.reset(sws_getContext(m->width, m->height, static_cast<AVPixelFormat>(m->pixelFormat), m->width,
                                               m->height, AV_PIX_FMT_RGBA, SWS_BILINEAR, nullptr, nullptr, nullptr));
                if (!m->scaler) throw std::runtime_error("Cannot convert Bink video to RGBA.");
            }
            uint8_t* destination[] = {m->pixels.data(), nullptr, nullptr, nullptr};
            const int stride[] = {m->width * 4, 0, 0, 0};
            if (sws_scale(m->scaler.get(), f.data, f.linesize, 0, m->height, destination, stride) != m->height)
                throw std::runtime_error("Incomplete Bink frame conversion.");
            // (the Bink demuxer sets the video stream's time base to one frame)
            *out = {m->width, m->height, double(m->decoded++) * av_q2d(m->timeBase), m->pixels};
            return true;
        }
        if (result == AVERROR_EOF) {
            m->finished = true;
            if (m->decoded != m->duration) throw std::runtime_error("Bink movie did not match its expected frame count.");
            return false;
        }
        if (result != AVERROR(EAGAIN)) checkAv(result, "Decoding a Bink frame");
        // the decoder wants input: the next video packet, or the flush at the end of the file; the sound tracks'
        // packets on the way (Bink stores a frame's audio before its video) go to their decoders
        if (m->flushed) {
            m->finished = true;
            return false;
        }
        for (;;) {
            const int read = av_read_frame(m->format.get(), m->packet.get());
            if (read == AVERROR_EOF) {
                checkAv(avcodec_send_packet(m->decoder.get(), nullptr), "Flushing the Bink decoder");
                m->flushed = true;
                for (Impl::Track& t : m->tracks)
                    if (avcodec_send_packet(t.decoder.get(), nullptr) >= 0) m->receive(t);
                    else t.ended = true;
                for (Impl::Track& t : m->tracks) t.ended = true;
                m->mix();
                break;
            }
            checkAv(read, "Reading the Bink movie");
            const bool video = m->packet->stream_index == m->streamIndex;
            if (video) checkAv(avcodec_send_packet(m->decoder.get(), m->packet.get()), "Submitting a Bink packet");
            else if (Impl::Track* t = m->sound ? m->trackFor(m->packet->stream_index) : nullptr) {
                if (avcodec_send_packet(t->decoder.get(), m->packet.get()) >= 0) m->receive(*t);
                m->mix();
            }
            av_packet_unref(m->packet.get());
            if (video) break;
        }
    }
}

}  // namespace cane::sly4
