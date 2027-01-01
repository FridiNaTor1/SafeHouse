// Sly2-Release/flacfile.h without FFmpeg (the Wii U build): the decoder is dr_flac, which libchdr already compiles
// (Libraries/libchdr/src/libchdr_flac.c). Decoding only: the encoder (AbFlac) is the PC converter's.
#include "flacfile.h"

#include <dr_libs/dr_flac.h>

#include <cstdio>
#include <cstring>

bool FIsFlac(const uint8_t* pb, std::size_t cb) { return cb >= 4 && !std::memcmp(pb, "fLaC", 4); }

bool FDecodeFlac(const std::vector<uint8_t>& ab, int& rate, int& cch, std::vector<int16_t>& asample, std::string* perror)
{
    unsigned channels = 0, sampleRate = 0;
    drflac_uint64 frames = 0;
    drflac_int16* p = drflac_open_memory_and_read_pcm_frames_s16(ab.data(), ab.size(), &channels, &sampleRate, &frames, nullptr);
    if (!p)
    {
        if (perror) *perror = "not a FLAC stream dr_flac can decode";
        return false;
    }
    rate = int(sampleRate);
    cch = int(channels);
    asample.assign(p, p + size_t(frames) * channels);
    drflac_free(p, nullptr);
    return true;
}

bool FLoadFlac(const std::string& path, int& rate, int& cch, std::vector<int16_t>& asample, std::string* perror)
{
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f)
    {
        if (perror) *perror = "cannot read";
        return false;
    }
    std::vector<uint8_t> ab;
    if (std::fseek(f, 0, SEEK_END) == 0)
    {
        const long cb = std::ftell(f);
        if (cb > 0)
        {
            ab.resize(size_t(cb));
            std::fseek(f, 0, SEEK_SET);
            if (std::fread(ab.data(), 1, ab.size(), f) != ab.size()) ab.clear();
        }
    }
    std::fclose(f);
    if (ab.empty())
    {
        if (perror) *perror = "cannot read";
        return false;
    }
    return FDecodeFlac(ab, rate, cch, asample, perror);
}

std::vector<uint8_t> AbFlac(int, int, const int16_t*, std::size_t, std::string* perror)
{
    if (perror) *perror = "FLAC encoding is not in the Wii U build";
    return {};
}
