#pragma once
// Bentley's Hackpack audio: SCREAM sound banks (SBXF / klBS) and XVAG streams (our own code; layouts in
// Bentley-Release/notes/FORMATS.md). Bank samples are PS-ADPCM (VAG); streams are MPEG-1 layer III (1,727 of
// 1,732; decoded with FFmpeg when cane-extractor is built with CANE_HACKPACK_FFMPEG) or HEVAG (3; our decoder, with
// the predictor table read from the user's own EBOOT: it is not derivable and never committed).
#include <array>
#include <map>
#include <sstream>

#include "hp_source.h"

#if defined(CANE_HACKPACK_FFMPEG)
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/channel_layout.h>
}
#endif

namespace hp::audio {

// ---------------------------------------------------------------- WAV
inline Bytes wav(const std::vector<int16_t>& pcm, int channels, int rate) {
    Bytes b;
    auto p32 = [&](uint32_t v) { for (int i = 0; i < 4; ++i) b.push_back(uint8_t(v >> (8 * i))); };
    auto p16 = [&](uint16_t v) { b.push_back(uint8_t(v)), b.push_back(uint8_t(v >> 8)); };
    const uint32_t data = uint32_t(pcm.size() * 2);
    b.insert(b.end(), {'R', 'I', 'F', 'F'});
    p32(36 + data);
    b.insert(b.end(), {'W', 'A', 'V', 'E', 'f', 'm', 't', ' '});
    p32(16), p16(1), p16(uint16_t(channels)), p32(uint32_t(rate)), p32(uint32_t(rate * channels * 2)), p16(uint16_t(channels * 2)), p16(16);
    b.insert(b.end(), {'d', 'a', 't', 'a'});
    p32(data);
    for (int16_t s : pcm) p16(uint16_t(s));
    return b;
}

// ---------------------------------------------------------------- PS-ADPCM (VAG) and HEVAG
// 16-byte frames, 28 samples. VAG: byte 0 = filter << 4 | shift, byte 1 = flags (1 end, 2 loop, 4 loop start);
// HEVAG: predictor index = (byte 0 >> 4) | (byte 1 & 0xF0) (128 predictors of 4 coefficients), shift = byte 0 & 15,
// flags = byte 1 & 15. sample = (nibble << 12 >> shift) + sum(coef[k] * history[k]).
using HevagTable = std::vector<std::array<float, 4>>;
struct AdpcmState {
    double h[4]{};
};
inline int16_t clamp16(double v) { return int16_t(std::clamp(std::lround(v), -32768L, 32767L)); }
inline bool adpcmFrame(const uint8_t* f, AdpcmState& st, std::vector<int16_t>& out, size_t stride, size_t at, const HevagTable* hevag) {
    static const double vag[5][2] = {{0, 0}, {60 / 64.0, 0}, {115 / 64.0, -52 / 64.0}, {98 / 64.0, -55 / 64.0}, {122 / 64.0, -60 / 64.0}};
    const int shift = f[0] & 15;
    double c[4]{};
    if (hevag) {
        const size_t idx = size_t((f[0] >> 4) | (f[1] & 0xF0));
        if (idx >= hevag->size()) return false;
        for (int k = 0; k < 4; ++k) c[k] = (*hevag)[idx][size_t(k)];
    } else {
        const int filter = f[0] >> 4;
        if (filter > 4) return false;
        c[0] = vag[filter][0], c[1] = vag[filter][1];
    }
    static const int vagI[5][2] = {{0, 0}, {60, 0}, {115, -52}, {98, -55}, {122, -60}};
    for (int i = 0; i < 28; ++i) {
        const int nib = (f[2 + i / 2] >> ((i & 1) * 4)) & 15;
        const int16_t s16 = int16_t(uint16_t(nib << 12));
        const int base = shift > 12 ? (s16 >> 12) : (s16 >> shift);
        int16_t o;
        if (hevag) o = clamp16(double(base) + c[0] * st.h[0] + c[1] * st.h[1] + c[2] * st.h[2] + c[3] * st.h[3]);
        else {  // the SPU's integer filter: (h1 * f0 + h2 * f1 + 32) >> 6
            const int filter = f[0] >> 4;
            o = clamp16(double(base + ((int(st.h[0]) * vagI[filter][0] + int(st.h[1]) * vagI[filter][1] + 32) >> 6)));
        }
        st.h[3] = st.h[2], st.h[2] = st.h[1], st.h[1] = st.h[0], st.h[0] = o;
        out[at + size_t(i) * stride] = o;
    }
    return true;
}
// mono VAG data (a bank sample): stops at the end flag
inline std::vector<int16_t> decodeVag(const uint8_t* d, size_t n, int* loopStart = nullptr) {
    std::vector<int16_t> out;
    AdpcmState st;
    if (loopStart) *loopStart = -1;
    for (size_t o = 0; o + 16 <= n; o += 16) {
        const size_t at = out.size();
        out.resize(at + 28);
        if (!adpcmFrame(d + o, st, out, 1, at, nullptr)) {
            out.resize(at);
            break;
        }
        if (loopStart && (d[o + 1] & 4) && *loopStart < 0) *loopStart = int(at);
        if (d[o + 1] & 1) break;
    }
    return out;
}
// the HEVAG predictor table of the user's EBOOT: 128 rows of 4 big-endian floats, found by its first rows
// (0; 60/64; 115/64, -52/64: the VAG filters)
inline std::optional<HevagTable> hevagTableFromElf(const Bytes& elf) {
    auto bef = [&](size_t o) {
        const uint32_t v = be32(&elf[o]);
        float f;
        std::memcpy(&f, &v, 4);
        return f;
    };
    for (size_t o = 0; o + 128 * 16 <= elf.size(); o += 16) {
        if (be32(&elf[o + 16]) != 0x3F700000 || be32(&elf[o + 32]) != 0x3FE60000 || be32(&elf[o + 36]) != 0xBF500000) continue;
        bool zero = true;
        for (int k = 0; k < 16; ++k) zero = zero && elf[o + size_t(k)] == 0;
        if (!zero) continue;
        HevagTable t(128);
        for (size_t r = 0; r < 128; ++r)
            for (size_t k = 0; k < 4; ++k) t[r][k] = bef(o + r * 16 + k * 4);
        return t;
    }
    return std::nullopt;
}
inline Bytes hevagTableBytes(const HevagTable& t) {  // install form: 128 x 4 little-endian floats
    Bytes b;
    for (const auto& r : t)
        for (float f : r) {
            uint32_t v;
            std::memcpy(&v, &f, 4);
            for (int i = 0; i < 4; ++i) b.push_back(uint8_t(v >> (8 * i)));
        }
    return b;
}
inline std::optional<HevagTable> hevagTableFromBytes(const Bytes& b) {
    if (b.size() != 128 * 16) return std::nullopt;
    HevagTable t(128);
    for (size_t r = 0; r < 128; ++r)
        for (size_t k = 0; k < 4; ++k) {
            const uint32_t v = le32(&b[r * 16 + k * 4]);
            std::memcpy(&t[r][k], &v, 4);
        }
    return t;
}

// ---------------------------------------------------------------- SCREAM pitch (as the game's debug print, 0x4e3d50)
// note = |tone[2]| (signed byte), fine = tone[3] - 127 (borrowed from a base note of 60 in steps of 127); pitch
// 0x1000 = the base; semitone and fine tables floor(32768 * 2^(i/12)), floor(32768 * 2^(i/1536)).
inline double screamRate(int8_t noteByte, int8_t fineByte) {
    static const auto semi = [] {
        std::array<int, 12> t{};
        for (int i = 0; i < 12; ++i) t[size_t(i)] = int(std::floor(32768.0 * std::pow(2.0, i / 12.0)));
        return t;
    }();
    static const auto fine = [] {
        std::array<int, 128> t{};
        for (int i = 0; i < 128; ++i) t[size_t(i)] = int(std::floor(32768.0 * std::pow(2.0, i / 1536.0)));
        return t;
    }();
    int note = noteByte < 0 ? -int(noteByte) : int(noteByte);
    int f = int(fineByte) - 0x7F, base = 0x3C;
    while (f < 0) f += 0x7F, --base;
    int n = base - note, mul, p;
    if (n < 0) {
        int oct = -(n / 12), rem = n % 12;
        if (rem) ++oct, rem += 12;
        mul = semi[size_t(rem)], p = 0x1000 >> oct;
    } else
        mul = semi[size_t(n % 12)], p = 0x1000 << (n / 12);
    const int pitch = ((p * mul >> 15) * fine[size_t(f & 0x7F)]) >> 15;
    return double(pitch) * 69450.0 / 65536.0 / 4096.0 * 48000.0;
}

// ---------------------------------------------------------------- SCREAM banks
// SBXF (tag + u32 LE size, like the cooked chunks): SBXH (8 bytes), SBXD: big-endian u32 3, u32 block count (2),
// then (offset, size) per block from the SBXD payload: block 0 = klBS (the definitions), block 1 = sample data
// (VAG) or, for streamed banks, the stream paths. klBS: 'klBS', u32 version (5 / 8), u32 flags (0x100: names,
// 0x200: a 0x30-byte record per sound), u16 @0x16 sound count, u16 @0x18 grain count, u32 @0x1C sound table,
// @0x20 grain table, @0x34 grain data, @0x38 the name block, @0x3C the per-sound records. Sound: 12 bytes (u8
// volume, u8 ?, u16 ?, u8 grain count, u8 ?, u16 flags (0x40: streamed player), u32 first grain (bytes into the
// grain table)). Grain: 8 bytes (u8 type, u24 offset into the grain data, u32 ?). Grain types seen: 1 sample (a
// tone), 0x2D stream (a tone naming an .xvag), 5 / 0x1A / 0x1B / 0x22 / 0x30 ... control grains (kept raw).
// Tone (types 1 and 0x2D): u8 ?, u8 volume, s8 note, s8 fine, u32 ?, u32 ?, u16 ?, u16 flags (bits 1-2, 0x4000:
// +0x18 is used, 0x8000: +0x1C / +0x20 are used), u32 sample offset (block 1), u32 sample size, f32 x3, ...
// Names (flags 0x100): name block = u8[8] bank name, u32 table offset, u32 strings offset; 16-byte entries
// (u32 string, u32 hash, s16 ?, s16 next in the hash chain, s16 sound index, u16 0).
struct Grain {
    uint8_t type = 0;
    uint32_t offset = 0;  // into the grain data
    uint32_t extra = 0;
    Bytes record;         // the grain data record (up to the next record)
    // tone fields (types 1 and 0x2D)
    bool tone() const { return (type == 1 || type == 0x2D) && record.size() >= 0x18; }
    int volume() const { return record.size() > 1 ? record[1] : 0; }
    int8_t note() const { return record.size() > 2 ? int8_t(record[2]) : 0; }
    int8_t fine() const { return record.size() > 3 ? int8_t(record[3]) : 0; }
    uint16_t flags() const { return record.size() >= 0x10 ? be16(&record[0xE]) : 0; }
    uint32_t sampleOffset() const { return record.size() >= 0x14 ? be32(&record[0x10]) : 0; }
    uint32_t sampleSize() const { return record.size() >= 0x18 ? be32(&record[0x14]) : 0; }
    double rate() const { return screamRate(note(), fine()); }
};
struct Sound {
    std::string name;
    uint8_t volume = 0, b1 = 0, grainCount = 0, b5 = 0;
    uint16_t w2 = 0, flags = 0;
    std::vector<Grain> grains;
};
struct ScreamBank {
    uint32_t version = 0, flags = 0;
    std::string bankName;
    std::vector<Sound> sounds;
    Bytes block1;  // samples (VAG) or stream paths
    std::map<int, size_t> grainTypes;

    static bool is(const Bytes& b) { return b.size() >= 0x40 && std::memcmp(b.data(), "SBXF", 4) == 0; }
    std::string streamPath(const Grain& g) const {
        const uint32_t o = g.sampleOffset();
        if (o >= block1.size()) return {};
        return std::string(reinterpret_cast<const char*>(&block1[o]), strnlen(reinterpret_cast<const char*>(&block1[o]), block1.size() - o));
    }
    static ScreamBank parse(const Bytes& b) {
        if (!is(b)) throw std::runtime_error("SBNK: no SBXF");
        // find SBXD inside SBXF
        size_t o = 8, sbxd = 0, sbxdSize = 0;
        const size_t end = std::min(b.size(), size_t(4) + le32(&b[4]));
        while (o + 8 <= end) {
            const uint32_t z = le32(&b[o + 4]);
            if (std::memcmp(&b[o], "SBXD", 4) == 0) sbxd = o + 8, sbxdSize = z - 4;
            if (z < 4) break;
            o += 4 + z;
        }
        if (!sbxd || sbxd + sbxdSize > b.size() || sbxdSize < 0x20) throw std::runtime_error("SBNK: no SBXD");
        auto u32 = [&](size_t a) {
            if (a + 4 > sbxd + sbxdSize) throw std::runtime_error("SBNK: truncated");
            return be32(&b[a]);
        };
        const uint32_t blocks = u32(sbxd + 4);
        if (blocks < 1 || blocks > 8) throw std::runtime_error("SBNK: bad block count");
        const size_t k = sbxd + u32(sbxd + 8), kEnd = k + u32(sbxd + 12);
        if (kEnd > sbxd + sbxdSize || std::memcmp(&b[k], "klBS", 4) != 0) throw std::runtime_error("SBNK: no klBS");
        ScreamBank bank;
        if (blocks >= 2) {
            const size_t s = sbxd + u32(sbxd + 16), sz = u32(sbxd + 20);
            if (s + sz <= b.size()) bank.block1.assign(b.begin() + long(s), b.begin() + long(s + sz));
        }
        auto ku32 = [&](size_t a) {
            if (k + a + 4 > kEnd) throw std::runtime_error("SBNK: klBS truncated");
            return be32(&b[k + a]);
        };
        auto ku16 = [&](size_t a) { return uint16_t(ku32(a & ~size_t(3)) >> ((a & 2) ? 0 : 16)); };
        bank.version = ku32(4), bank.flags = ku32(8);
        const size_t nSounds = ku16(0x16);
        const size_t sounds = ku32(0x1C), grains = ku32(0x20), gdata = ku32(0x34);
        // grain record boundaries: every grain's data offset
        std::vector<uint32_t> starts;
        for (size_t i = 0; i < nSounds; ++i) {
            const size_t e = sounds + 12 * i;
            const size_t ng = (ku32(e + 4) >> 24) & 0xFF;
            const uint32_t first = ku32(e + 8);
            for (size_t g = 0; g < ng; ++g) starts.push_back(ku32(grains + first + 8 * g) & 0xFFFFFF);
        }
        const uint32_t names = bank.flags & 0x100 ? ku32(0x38) : 0;
        starts.push_back(uint32_t(std::min<size_t>(names && names > gdata ? names : kEnd - k, kEnd - k) - gdata));
        std::sort(starts.begin(), starts.end());
        for (size_t i = 0; i < nSounds; ++i) {
            const size_t e = sounds + 12 * i;
            Sound s;
            const uint32_t w0 = ku32(e), w1 = ku32(e + 4);
            s.volume = uint8_t(w0 >> 24), s.b1 = uint8_t(w0 >> 16), s.w2 = uint16_t(w0);
            s.grainCount = uint8_t(w1 >> 24), s.b5 = uint8_t(w1 >> 16), s.flags = uint16_t(w1);
            const uint32_t first = ku32(e + 8);
            for (size_t g = 0; g < s.grainCount; ++g) {
                Grain gr;
                const uint32_t gw = ku32(grains + first + 8 * g);
                gr.type = uint8_t(gw >> 24), gr.offset = gw & 0xFFFFFF, gr.extra = ku32(grains + first + 8 * g + 4);
                auto nx = std::upper_bound(starts.begin(), starts.end(), gr.offset);
                const uint32_t stop = nx == starts.end() ? gr.offset : *nx;
                const size_t a = k + gdata + gr.offset, z = k + gdata + stop;
                if (z <= kEnd && a <= z) gr.record.assign(b.begin() + long(a), b.begin() + long(z));
                ++bank.grainTypes[gr.type];
                s.grains.push_back(std::move(gr));
            }
            bank.sounds.push_back(std::move(s));
        }
        if (names && k + names + 16 <= kEnd) {
            const size_t nb = k + names;
            bank.bankName = std::string(reinterpret_cast<const char*>(&b[nb]), strnlen(reinterpret_cast<const char*>(&b[nb]), 8));
            const size_t table = nb + be32(&b[nb + 8]), strings = nb + be32(&b[nb + 12]);
            for (size_t i = 0; i < nSounds && table + 16 * i + 16 <= kEnd; ++i) {
                const uint8_t* r = &b[table + 16 * i];
                const size_t so = strings + be32(r);
                const int16_t idx = int16_t(be16(r + 12));
                if (so < kEnd && idx >= 0 && size_t(idx) < bank.sounds.size())
                    bank.sounds[size_t(idx)].name = std::string(reinterpret_cast<const char*>(&b[so]), strnlen(reinterpret_cast<const char*>(&b[so]), kEnd - so));
            }
        }
        return bank;
    }
    std::string text() const {
        std::ostringstream o;
        o << "SCREAM bank " << bankName << ": klBS v" << version << ", flags 0x" << std::hex << flags << std::dec << ", " << sounds.size()
          << " sounds, block 1: " << block1.size() << " bytes\n";
        for (auto& [t, n] : grainTypes) o << "  grain type 0x" << std::hex << t << std::dec << ": " << n << "\n";
        for (size_t i = 0; i < sounds.size(); ++i) {
            const Sound& s = sounds[i];
            o << i << " " << (s.name.empty() ? "(unnamed)" : s.name) << ": volume " << int(s.volume) << ", flags 0x" << std::hex << s.flags << std::dec
              << ", " << s.grains.size() << " grains\n";
            for (const auto& g : s.grains) {
                o << "    type 0x" << std::hex << int(g.type) << std::dec;
                if (g.tone()) {
                    char buf[160];
                    std::snprintf(buf, sizeof buf, " volume %d note %d fine %d (%.0f Hz) flags 0x%04x %s 0x%x size 0x%x", g.volume(), int(g.note()),
                                  int(g.fine()), g.rate(), g.flags(), g.type == 1 ? "sample" : "stream", g.sampleOffset(), g.sampleSize());
                    o << buf;
                    if (g.type == 0x2D) o << " " << streamPath(g);
                } else {
                    o << " data";
                    for (size_t k = 0; k < std::min<size_t>(g.record.size(), 24); ++k) {
                        char buf[4];
                        std::snprintf(buf, sizeof buf, " %02x", g.record[k]);
                        o << buf;
                    }
                }
                o << "\n";
            }
        }
        return o.str();
    }
};

// ---------------------------------------------------------------- XVAG
// 'XVAG', u32 header size (the data follows), u8 version (1 / 3), ...; byte order: big-endian (1 file is little-
// endian: told by the header size). Chunks from 0x20 (tag, u32 size): fmat (u32 channels, codec 6 HEVAG / 8 MPEG /
// 9 ATRAC9, samples, samples, interleave factor, sample rate, data size, (v3) u32 ?, u32 layers), mpin (MPEG:
// version, layer, kbit/s, rate, ..., frame size), cpan, cues, '0000'. HEVAG: 0x10-byte frames interleaved per
// channel. MPEG: MPEG-1 layer III stereo / mono frames; with several layers (channels > 2: stereo pairs) the layers
// take turns every `interleave factor` frames.
struct Xvag {
    bool be = true;
    uint32_t headerSize = 0, channels = 0, codec = 0, samples = 0, interleave = 1, rate = 0, dataSize = 0, layers = 1;
    uint32_t frameSize = 0;  // mpin
    static std::optional<Xvag> parse(const Bytes& b) {
        if (b.size() < 0x30 || std::memcmp(b.data(), "XVAG", 4) != 0) return std::nullopt;
        Xvag x;
        x.be = be32(&b[4]) <= b.size();
        auto u32 = [&](size_t o) { return o + 4 <= b.size() ? (x.be ? be32(&b[o]) : le32(&b[o])) : 0u; };
        x.headerSize = u32(4);
        if (x.headerSize > b.size()) return std::nullopt;
        for (size_t o = 0x20; o + 8 <= x.headerSize;) {
            const uint32_t z = u32(o + 4);
            if (std::memcmp(&b[o], "fmat", 4) == 0) {
                x.channels = u32(o + 8), x.codec = u32(o + 12), x.samples = u32(o + 16), x.interleave = std::max(1u, u32(o + 24));
                x.rate = u32(o + 28), x.dataSize = u32(o + 32);
                if (z >= 0x24) x.layers = std::max(1u, u32(o + 8 + 0x20));
            } else if (std::memcmp(&b[o], "mpin", 4) == 0 && z >= 0x20)
                x.frameSize = u32(o + 8 + 0x1C);
            if (std::memcmp(&b[o], "0000", 4) == 0 || z > x.headerSize) break;
            o += 8 + z;
        }
        return x;
    }
    const char* codecName() const { return codec == 6 ? "HEVAG" : codec == 8 ? "MPEG" : codec == 9 ? "ATRAC9" : "unknown"; }
};

struct Pcm {
    std::vector<int16_t> samples;  // interleaved
    int channels = 0, rate = 0;
    std::string error;
};

inline Pcm decodeHevag(const Bytes& b, const Xvag& x, const HevagTable& table) {
    Pcm p;
    p.channels = int(x.channels), p.rate = int(x.rate);
    if (!x.channels) return p.error = "no channels", p;
    const size_t ch = x.channels, step = 0x10 * size_t(x.interleave);
    const size_t data = x.headerSize, n = std::min<size_t>(b.size() - data, x.dataSize ? x.dataSize : b.size() - data);
    const size_t blocks = n / (step * ch);
    std::vector<AdpcmState> st(ch);
    p.samples.assign(blocks * x.interleave * 28 * ch, 0);
    for (size_t blk = 0; blk < blocks; ++blk)
        for (size_t c = 0; c < ch; ++c)
            for (size_t f = 0; f < x.interleave; ++f) {
                const uint8_t* fr = &b[data + blk * step * ch + c * step + f * 16];
                const size_t sample0 = (blk * x.interleave + f) * 28;
                adpcmFrame(fr, st[c], p.samples, ch, sample0 * ch + c, &table);
            }
    if (x.samples && size_t(x.samples) * ch < p.samples.size()) p.samples.resize(size_t(x.samples) * ch);
    return p;
}

// MPEG frames per layer (frame sizes from the frame headers). The layer count is what the frame count says
// (frames x 1152 / samples): ParisStreetQuadAmbTemp.xvag says 6 channels but is one stereo stream.
inline std::vector<Bytes> mpegLayers(const Bytes& b, const Xvag& x) {
    static const int br[16] = {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0};
    static const int sr[4] = {44100, 48000, 32000, 0};
    std::vector<std::pair<size_t, size_t>> frames;
    size_t o = x.headerSize;
    const size_t end = std::min(b.size(), size_t(x.headerSize) + (x.dataSize ? x.dataSize : b.size()));
    while (o + 4 <= end) {
        const uint32_t h = be32(&b[o]);
        const int rate = sr[(h >> 10) & 3], kbps = br[(h >> 12) & 15];
        if ((h >> 21) != 0x7FF || ((h >> 17) & 3) != 1 || !rate || !kbps) {  // not a layer III frame: resync
            ++o;
            continue;
        }
        const size_t size = size_t(144000 * kbps / rate + ((h >> 9) & 1));
        if (o + size > end) break;
        frames.push_back({o, size});
        o += size;
    }
    size_t nl = 1;
    if (x.samples) nl = std::max<size_t>(1, size_t(std::lround(double(frames.size()) * 1152.0 / double(x.samples))));
    std::vector<Bytes> out(nl);
    for (size_t f = 0; f < frames.size(); ++f) {
        Bytes& L = out[(f / x.interleave) % nl];
        L.insert(L.end(), b.begin() + long(frames[f].first), b.begin() + long(frames[f].first + frames[f].second));
    }
    return out;
}

#if defined(CANE_HACKPACK_FFMPEG)
inline Pcm decodeMp3(const Bytes& mp3, int wantChannels) {
    Pcm p;
    const AVCodec* codec = avcodec_find_decoder(AV_CODEC_ID_MP3);
    if (!codec) return p.error = "FFmpeg has no MP3 decoder", p;
    AVCodecContext* ctx = avcodec_alloc_context3(codec);
    AVCodecParserContext* parser = av_parser_init(AV_CODEC_ID_MP3);
    AVPacket* pkt = av_packet_alloc();
    AVFrame* fr = av_frame_alloc();
    if (!ctx || !parser || !pkt || !fr || avcodec_open2(ctx, codec, nullptr) < 0) p.error = "FFmpeg MP3 decoder failed to open";
    auto drain = [&] {
        while (avcodec_receive_frame(ctx, fr) == 0) {
            const int ch = fr->ch_layout.nb_channels;
            p.rate = fr->sample_rate, p.channels = wantChannels ? wantChannels : ch;
            for (int i = 0; i < fr->nb_samples; ++i)
                for (int c = 0; c < p.channels; ++c) {
                    const int sc = std::min(c, ch - 1);
                    float v = 0;
                    if (fr->format == AV_SAMPLE_FMT_FLTP) v = reinterpret_cast<const float*>(fr->extended_data[sc])[i];
                    else if (fr->format == AV_SAMPLE_FMT_FLT) v = reinterpret_cast<const float*>(fr->extended_data[0])[i * ch + sc];
                    else if (fr->format == AV_SAMPLE_FMT_S16P) v = reinterpret_cast<const int16_t*>(fr->extended_data[sc])[i] / 32768.0f;
                    else if (fr->format == AV_SAMPLE_FMT_S16) v = reinterpret_cast<const int16_t*>(fr->extended_data[0])[i * ch + sc] / 32768.0f;
                    p.samples.push_back(clamp16(double(v) * 32767.0));
                }
        }
    };
    if (p.error.empty()) {
        const uint8_t* d = mp3.data();
        size_t left = mp3.size();
        while (left > 0) {
            const int used = av_parser_parse2(parser, ctx, &pkt->data, &pkt->size, d, int(left), AV_NOPTS_VALUE, AV_NOPTS_VALUE, 0);
            if (used < 0) break;
            d += used, left -= size_t(used);
            if (pkt->size && avcodec_send_packet(ctx, pkt) == 0) drain();
        }
        av_parser_parse2(parser, ctx, &pkt->data, &pkt->size, nullptr, 0, AV_NOPTS_VALUE, AV_NOPTS_VALUE, 0);
        if (pkt->size && avcodec_send_packet(ctx, pkt) == 0) drain();
        avcodec_send_packet(ctx, nullptr);
        drain();
    }
    av_frame_free(&fr);
    av_packet_free(&pkt);
    av_parser_close(parser);
    avcodec_free_context(&ctx);
    return p;
}
#endif

inline Pcm decodeXvag(const Bytes& b, const HevagTable* hevag) {
    const auto x = Xvag::parse(b);
    Pcm p;
    if (!x) return p.error = "not an XVAG", p;
    if (x->codec == 6) {
        if (!hevag) return p.error = "HEVAG needs the predictor table (the EBOOT, or the install's data/hevag.bin)", p;
        return decodeHevag(b, *x, *hevag);
    }
    if (x->codec == 8) {
#if defined(CANE_HACKPACK_FFMPEG)
        const auto layers = mpegLayers(b, *x);
        std::vector<Pcm> dec;
        for (const auto& l : layers) dec.push_back(decodeMp3(l, 0));  // each layer: its frames' own channel count
        for (auto& d : dec)
            if (!d.error.empty()) return d;
        // interleave the layers' channels
        p.rate = dec[0].rate;
        p.channels = 0;
        size_t frames = SIZE_MAX;
        for (auto& d : dec) p.channels += d.channels, frames = std::min(frames, d.samples.size() / size_t(std::max(1, d.channels)));
        if (x->samples) frames = std::min<size_t>(frames, x->samples);
        p.samples.reserve(frames * size_t(p.channels));
        for (size_t i = 0; i < frames; ++i)
            for (auto& d : dec)
                for (int c = 0; c < d.channels; ++c) p.samples.push_back(d.samples[i * size_t(d.channels) + size_t(c)]);
        return p;
#else
        return p.error = "MPEG streams need cane-extractor built with CANE_HACKPACK_FFMPEG=ON", p;
#endif
    }
    return p.error = std::string("codec ") + x->codecName() + " not supported", p;
}

}  // namespace hp::audio
