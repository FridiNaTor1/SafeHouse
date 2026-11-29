#pragma once
// XVAG streams (the game's music, ambience, dialog: Audio/Stream/...; layouts in notes/FORMATS.md "Audio") decoded
// incrementally for the mixer: MPEG-1 layer III frames through FFmpeg's MP3 decoder (when built with it), several
// stereo/mono layers taking turns every `interleave` frames; HEVAG (the 128-predictor PS3 ADPCM) with the user's
// predictor table. Our own code.
#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace scream {

using HevagTable = std::vector<std::array<float, 4>>;
HevagTable HevagTableFromBytes(const std::vector<uint8_t>& b);  // data/hevag.bin: 128 x 4 LE floats; empty if bad

struct XvagHeader {
    bool bigEndian = true;
    uint32_t headerSize = 0, channels = 0, codec = 0, samples = 0, interleave = 1, rate = 0, dataSize = 0, layers = 1;
    static bool Parse(const uint8_t* b, size_t n, XvagHeader& out);
    const char* CodecName() const { return codec == 6 ? "HEVAG" : codec == 8 ? "MPEG" : codec == 9 ? "ATRAC9" : "?"; }
};

class PcmSource {
public:
    virtual ~PcmSource() = default;
    virtual int Channels() const = 0;
    virtual int Rate() const = 0;
    virtual uint64_t TotalFrames() const = 0;  // 0 = unknown
    // up to `frames` interleaved frames; fewer only at the end
    virtual int Read(int16_t* out, int frames) = 0;
    virtual bool Rewind() = 0;
};

// `file` stays referenced by the source. err gets a reason when nullptr is returned.
std::unique_ptr<PcmSource> OpenXvag(std::shared_ptr<const std::vector<uint8_t>> file, const HevagTable* hevag, std::string* err);
// a bank sample of type 2 (0x4e391c): MPEG-1 layer III frames (from `data`'s start), `samples` long (0 = all)
std::unique_ptr<PcmSource> OpenMpegFrames(std::shared_ptr<const std::vector<uint8_t>> data, uint32_t samples, std::string* err);
bool HaveMp3Decoder();

}  // namespace scream
