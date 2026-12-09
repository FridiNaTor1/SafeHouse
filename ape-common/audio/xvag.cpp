// XVAG stream decoding (see xvag.h). Our own code; MP3 through FFmpeg's decoder (LGPL, linked when available).
#include "xvag.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <deque>

#if defined(BENTLEY_AUDIO_FFMPEG)
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/channel_layout.h>
#include <libavutil/log.h>
}
#endif

namespace scream {

namespace {
inline uint32_t be32(const uint8_t* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }
inline uint32_t le32(const uint8_t* p) { return uint32_t(p[3]) << 24 | uint32_t(p[2]) << 16 | uint32_t(p[1]) << 8 | p[0]; }
inline int16_t clamp16(float v) { return int16_t(std::clamp(std::lround(v), -32768L, 32767L)); }
}  // namespace

HevagTable HevagTableFromBytes(const std::vector<uint8_t>& b) {
    HevagTable t;
    if (b.size() != 128 * 16) return t;
    t.resize(128);
    for (size_t r = 0; r < 128; ++r)
        for (size_t k = 0; k < 4; ++k) {
            const uint32_t v = le32(&b[r * 16 + k * 4]);
            std::memcpy(&t[r][k], &v, 4);
        }
    return t;
}

bool XvagHeader::Parse(const uint8_t* b, size_t n, XvagHeader& x) {
    if (n < 0x30 || std::memcmp(b, "XVAG", 4) != 0) return false;
    x = XvagHeader{};
    x.bigEndian = be32(b + 4) <= n;  // one file of the game is little-endian: the header size tells
    auto u32 = [&](size_t o) { return o + 4 <= n ? (x.bigEndian ? be32(b + o) : le32(b + o)) : 0u; };
    x.headerSize = u32(4);
    if (x.headerSize > n || x.headerSize < 0x20) return false;
    for (size_t o = 0x20; o + 8 <= x.headerSize;) {
        const uint32_t z = u32(o + 4);
        if (std::memcmp(b + o, "fmat", 4) == 0) {
            x.channels = u32(o + 8), x.codec = u32(o + 12), x.samples = u32(o + 16), x.interleave = std::max(1u, u32(o + 24));
            x.rate = u32(o + 28), x.dataSize = u32(o + 32);
            if (z >= 0x24) x.layers = std::max(1u, u32(o + 8 + 0x20));
        }
        if (std::memcmp(b + o, "0000", 4) == 0 || z > x.headerSize) break;
        o += 8 + z;
    }
    return x.channels > 0 && x.rate > 0;
}

// ---------------------------------------------------------------- HEVAG
namespace {
class HevagSource final : public PcmSource {
public:
    HevagSource(std::shared_ptr<const std::vector<uint8_t>> f, const XvagHeader& x, const HevagTable& t) : file_(std::move(f)), x_(x), table_(t) {
        const size_t data = x_.headerSize;
        const size_t avail = file_->size() > data ? file_->size() - data : 0;
        const size_t n = std::min<size_t>(avail, x_.dataSize ? x_.dataSize : avail);
        blocks_ = n / (16 * size_t(x_.interleave) * x_.channels);
        hist_.assign(x_.channels, {});
    }
    int Channels() const override { return int(x_.channels); }
    int Rate() const override { return int(x_.rate); }
    uint64_t TotalFrames() const override { return x_.samples ? x_.samples : uint64_t(blocks_) * x_.interleave * 28; }
    int Read(int16_t* out, int frames) override {
        int done = 0;
        const size_t ch = x_.channels;
        while (done < frames) {
            if (pos_ >= buf_.size() / ch) {
                if (!DecodeBlock()) break;
            }
            const size_t take = std::min<size_t>(size_t(frames - done), buf_.size() / ch - pos_);
            const uint64_t left = TotalFrames() - played_;
            const size_t t = size_t(std::min<uint64_t>(take, left));
            if (!t) break;
            std::memcpy(out + size_t(done) * ch, &buf_[pos_ * ch], t * ch * 2);
            pos_ += t, done += int(t), played_ += t;
        }
        return done;
    }
    bool Rewind() override {
        block_ = 0, pos_ = 0, played_ = 0;
        buf_.clear();
        hist_.assign(x_.channels, {});
        return true;
    }

private:
    bool DecodeBlock() {
        if (block_ >= blocks_) return false;
        const size_t ch = x_.channels, il = x_.interleave, step = 16 * il;
        buf_.assign(il * 28 * ch, 0);
        pos_ = 0;
        for (size_t c = 0; c < ch; ++c)
            for (size_t f = 0; f < il; ++f) {
                const uint8_t* fr = file_->data() + x_.headerSize + block_ * step * ch + c * step + f * 16;
                const size_t idx = size_t((fr[0] >> 4) | (fr[1] & 0xF0));
                const int shift = fr[0] & 15;
                const auto& co = idx < table_.size() ? table_[idx] : table_[0];
                auto& h = hist_[c];
                for (int i = 0; i < 28; ++i) {
                    const int nib = (fr[2 + i / 2] >> ((i & 1) * 4)) & 15;
                    const int16_t s16 = int16_t(uint16_t(nib << 12));
                    const int base = shift > 12 ? (s16 >> 12) : (s16 >> shift);
                    const int16_t o = clamp16(float(base) + co[0] * h[0] + co[1] * h[1] + co[2] * h[2] + co[3] * h[3]);
                    h[3] = h[2], h[2] = h[1], h[1] = h[0], h[0] = o;
                    buf_[(f * 28 + size_t(i)) * ch + c] = o;
                }
            }
        ++block_;
        return true;
    }
    std::shared_ptr<const std::vector<uint8_t>> file_;
    XvagHeader x_;
    const HevagTable& table_;
    size_t blocks_ = 0, block_ = 0, pos_ = 0;
    uint64_t played_ = 0;
    std::vector<int16_t> buf_;
    std::vector<std::array<float, 4>> hist_;
};

// ---------------------------------------------------------------- MPEG (layer III frames, layers interleaved)
#if defined(BENTLEY_AUDIO_FFMPEG)
struct MpegFrame {
    size_t offset, size;
    int rate, channels, samples;
};

MpegFrame ReadMpegFrameHeader(const std::vector<uint8_t>& bytes, size_t offset) {
    static const int br1[16] = {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0};
    static const int br2[16] = {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0};
    static const int sr[4] = {44100, 48000, 32000, 0};
    const uint32_t h = be32(bytes.data() + offset);
    const unsigned version = (h >> 19) & 3;
    if ((h & 0xFFE60000u) != 0xFFE20000u || (version != 3 && version != 2)) return {};
    const bool mpeg1 = version == 3;
    const int samples = mpeg1 ? 1152 : 576;
    const int rate = sr[(h >> 10) & 3] / (mpeg1 ? 1 : 2);
    const int kbps = (mpeg1 ? br1 : br2)[(h >> 12) & 15];
    if (!rate || !kbps) return {};
    const size_t size = size_t(125 * samples * kbps / rate + ((h >> 9) & 1));
    return {offset, size, rate, ((h >> 6) & 3) == 3 ? 1 : 2, samples};
}

size_t FindMpegStart(const std::vector<uint8_t>& bytes, size_t offset, size_t end) {
    size_t firstComplete = end;
    for (; end - offset >= 4; ++offset) {
        const auto frame = ReadMpegFrameHeader(bytes, offset);
        if (!frame.size || frame.size > end - offset) continue;
        if (firstComplete == end) firstComplete = offset;
        const size_t nextOffset = offset + frame.size;
        if (end - nextOffset < 4) continue;
        const auto next = ReadMpegFrameHeader(bytes, nextOffset);
        if (next.rate == frame.rate && next.size <= end - nextOffset) return offset;
    }
    // A short sample can contain just one complete frame, followed by padding.
    return firstComplete;
}

std::vector<MpegFrame> ReadMpegFrames(const std::vector<uint8_t>& bytes, const XvagHeader& x) {
    std::vector<MpegFrame> frames;
    const size_t available = bytes.size() - x.headerSize;
    const size_t end = x.headerSize + (x.dataSize ? std::min<size_t>(available, x.dataSize) : available);
    size_t offset = FindMpegStart(bytes, x.headerSize, end);
    while (end - offset >= 4) {
        const auto frame = ReadMpegFrameHeader(bytes, offset);
        if (!frame.size) {
            ++offset;
            continue;
        }
        if (frame.size > end - offset) break;
        frames.push_back(frame);
        offset += frame.size;
    }
    return frames;
}

// Infer the number of interleaved layers from the frame count, since the container can overstate it.
std::vector<std::vector<MpegFrame>> MpegLayers(const std::vector<MpegFrame>& frames, const XvagHeader& x, bool interleaved,
                                               std::vector<int>& layerChannels) {
    size_t nl = 1;
    if (interleaved && x.samples)
        nl = std::clamp<size_t>(size_t(std::lround(double(frames.size()) * frames.front().samples / double(x.samples))), 1, 8);
    std::vector<std::vector<MpegFrame>> out(nl);
    layerChannels.assign(nl, 0);
    for (size_t f = 0; f < frames.size(); ++f) {
        const size_t l = (f / x.interleave) % nl;
        out[l].push_back(frames[f]);
        if (!layerChannels[l]) layerChannels[l] = frames[f].channels;
    }
    for (int& c : layerChannels)
        if (!c) c = 1;
    return out;
}

class Mp3Layer {
public:
    explicit Mp3Layer(int channels) : channels_(channels) { Open(); }
    ~Mp3Layer() { Close(); }
    bool ok() const { return ctx_ != nullptr; }
    void Reset() {
        Close();
        Open();
        fifo_.clear();
    }
    // decodes one frame into the FIFO
    void Feed(const uint8_t* d, size_t n) {
        if (!ctx_) return;
        if (av_new_packet(pkt_, int(n)) < 0) return;
        std::memcpy(pkt_->data, d, n);
        if (avcodec_send_packet(ctx_, pkt_) == 0) Drain();
        av_packet_unref(pkt_);
    }
    void Flush() {
        if (!ctx_) return;
        avcodec_send_packet(ctx_, nullptr);
        Drain();
    }
    std::deque<int16_t> fifo_;
    int channels_;

private:
    void Open() {
        static const bool quiet = (av_log_set_level(AV_LOG_FATAL), true);  // (a looped sample's first frame lacks its reservoir: FFmpeg says so)
        (void)quiet;
        const AVCodec* codec = avcodec_find_decoder(AV_CODEC_ID_MP3);
        if (!codec) return;
        ctx_ = avcodec_alloc_context3(codec);
        pkt_ = av_packet_alloc();
        fr_ = av_frame_alloc();
        if (!ctx_ || !pkt_ || !fr_ || avcodec_open2(ctx_, codec, nullptr) < 0) Close();
    }
    void Close() {
        if (fr_) av_frame_free(&fr_);
        if (pkt_) av_packet_free(&pkt_);
        if (ctx_) avcodec_free_context(&ctx_);
    }
    void Drain() {
        while (avcodec_receive_frame(ctx_, fr_) == 0) {
            const int ch = fr_->ch_layout.nb_channels;
            for (int i = 0; i < fr_->nb_samples; ++i)
                for (int c = 0; c < channels_; ++c) {
                    const int sc = std::min(c, ch - 1);
                    float v = 0;
                    switch (fr_->format) {
                    case AV_SAMPLE_FMT_FLTP: v = reinterpret_cast<const float*>(fr_->extended_data[sc])[i]; break;
                    case AV_SAMPLE_FMT_FLT: v = reinterpret_cast<const float*>(fr_->extended_data[0])[i * ch + sc]; break;
                    case AV_SAMPLE_FMT_S16P: v = reinterpret_cast<const int16_t*>(fr_->extended_data[sc])[i] / 32768.0f; break;
                    case AV_SAMPLE_FMT_S16: v = reinterpret_cast<const int16_t*>(fr_->extended_data[0])[i * ch + sc] / 32768.0f; break;
                    default: break;
                    }
                    fifo_.push_back(clamp16(v * 32767.0f));
                }
            av_frame_unref(fr_);
        }
    }
    AVCodecContext* ctx_ = nullptr;
    AVPacket* pkt_ = nullptr;
    AVFrame* fr_ = nullptr;
};

class MpegSource final : public PcmSource {
public:
    MpegSource(std::shared_ptr<const std::vector<uint8_t>> f, const XvagHeader& x, const std::vector<MpegFrame>& frames, bool interleaved)
        : file_(std::move(f)), x_(x) {
        std::vector<int> lc;
        layers_ = MpegLayers(frames, x_, interleaved, lc);
        for (int c : lc) dec_.push_back(std::make_unique<Mp3Layer>(c)), channels_ += c;
        next_.assign(layers_.size(), 0);
        flushed_.assign(layers_.size(), false);
        rate_ = int(x_.rate);
    }
    bool ok() const {
        for (auto& d : dec_)
            if (!d->ok()) return false;
        return !layers_.empty() && channels_ > 0;
    }
    int Channels() const override { return channels_; }
    int Rate() const override { return rate_; }
    uint64_t TotalFrames() const override { return x_.samples; }
    int Read(int16_t* out, int frames) override {
        int done = 0;
        while (done < frames) {
            if (x_.samples && played_ >= x_.samples) break;
            // every layer needs a frame of output
            bool ended = false;
            for (size_t l = 0; l < dec_.size(); ++l)
                while (dec_[l]->fifo_.size() < size_t(dec_[l]->channels_)) {
                    if (next_[l] >= layers_[l].size()) {
                        if (!flushed_[l]) dec_[l]->Flush(), flushed_[l] = true;
                        if (dec_[l]->fifo_.size() < size_t(dec_[l]->channels_)) ended = true;
                        break;
                    }
                    const MpegFrame& fr = layers_[l][next_[l]++];
                    dec_[l]->Feed(file_->data() + fr.offset, fr.size);
                }
            if (ended) break;
            // as many frames as every layer has
            size_t n = size_t(frames - done);
            for (auto& d : dec_) n = std::min(n, d->fifo_.size() / size_t(d->channels_));
            if (x_.samples) n = size_t(std::min<uint64_t>(n, x_.samples - played_));
            for (size_t i = 0; i < n; ++i) {
                int16_t* o = out + (size_t(done) + i) * size_t(channels_);
                for (auto& d : dec_)
                    for (int c = 0; c < d->channels_; ++c) *o++ = d->fifo_.front(), d->fifo_.pop_front();
            }
            done += int(n), played_ += n;
        }
        return done;
    }
    bool Rewind() override {
        for (auto& d : dec_) d->Reset();
        next_.assign(layers_.size(), 0);
        flushed_.assign(layers_.size(), false);
        played_ = 0;
        return true;
    }

private:
    std::shared_ptr<const std::vector<uint8_t>> file_;
    XvagHeader x_;
    std::vector<std::vector<MpegFrame>> layers_;
    std::vector<std::unique_ptr<Mp3Layer>> dec_;
    std::vector<size_t> next_;
    std::vector<bool> flushed_;
    int channels_ = 0, rate_ = 0;
    uint64_t played_ = 0;
};

std::unique_ptr<PcmSource> OpenMpegSource(std::shared_ptr<const std::vector<uint8_t>> data, XvagHeader x, bool interleaved, std::string* err) {
    const auto frames = data ? ReadMpegFrames(*data, x) : std::vector<MpegFrame>{};
    if (frames.empty()) {
        if (err) *err = "no complete MPEG Layer III frame";
        return nullptr;
    }
    if (!x.rate) x.rate = uint32_t(frames.front().rate);
    auto source = std::make_unique<MpegSource>(std::move(data), x, frames, interleaved);
    if (!source->ok()) {
        if (err) *err = "could not initialize the MP3 decoder";
        return nullptr;
    }
    return source;
}
#endif
}  // namespace

bool HaveMp3Decoder() {
#if defined(BENTLEY_AUDIO_FFMPEG)
    return avcodec_find_decoder(AV_CODEC_ID_MP3) != nullptr;
#else
    return false;
#endif
}

std::unique_ptr<PcmSource> OpenMpegFrames(std::shared_ptr<const std::vector<uint8_t>> data, uint32_t samples, std::string* err) {
#if defined(BENTLEY_AUDIO_FFMPEG)
    XvagHeader x;
    x.samples = samples;
    // A bank tone carries one stream. Encoder padding can add several frames.
    return OpenMpegSource(std::move(data), x, false, err);
#else
    if (err) *err = "MPEG samples need FFmpeg (built without BENTLEY_AUDIO_FFMPEG)";
    return nullptr;
#endif
}

std::unique_ptr<PcmSource> OpenXvag(std::shared_ptr<const std::vector<uint8_t>> file, const HevagTable* hevag, std::string* err) {
    XvagHeader x;
    if (!file || !XvagHeader::Parse(file->data(), file->size(), x)) {
        if (err) *err = "not an XVAG";
        return nullptr;
    }
    if (x.codec == 6) {
        if (!hevag || hevag->size() != 128) {
            if (err) *err = "HEVAG needs the predictor table (data/hevag.bin)";
            return nullptr;
        }
        return std::make_unique<HevagSource>(std::move(file), x, *hevag);
    }
    if (x.codec == 8) {
#if defined(BENTLEY_AUDIO_FFMPEG)
        return OpenMpegSource(std::move(file), x, true, err);
#else
        if (err) *err = "MPEG streams need FFmpeg (built without BENTLEY_AUDIO_FFMPEG)";
        return nullptr;
#endif
    }
    if (err) *err = std::string("codec ") + x.CodecName() + " not supported";
    return nullptr;
}

}  // namespace scream
