#pragma once
#include "host.h"
#include <cstring>
#include <vector>

namespace slyforge::commands::storyApi {
struct Wave {
    uint32_t rate{}, channels{}, offset{}, frames{};
};

// Parse the same immutable package bytes at load and playback. No scanning
// inside arbitrary payloads, native struct casts or allocation during parsing.
inline Status parseWave(const std::vector<uint8_t>& bytes, Wave& out) {
    if (bytes.size() > 1024 * 1024) return Status::Limit;
    const auto* p = bytes.data();
    auto u16 = [p](size_t i) { return uint32_t(p[i]) | (uint32_t(p[i+1]) << 8); };
    auto u32 = [u16](size_t i) { return u16(i) | (u16(i+2) << 16); };
    if (bytes.size() < 44 || std::memcmp(p, "RIFF", 4) || u32(4) != bytes.size() - 8 ||
        std::memcmp(p + 8, "WAVE", 4)) return Status::Invalid;
    Wave wave{};
    unsigned chunks = 0;
    for (size_t i = 12; i < bytes.size();) {
        if (++chunks > 64) return Status::Limit;
        if (bytes.size() - i < 8) return Status::Invalid;
        const auto* tag = p + i;
        const auto len = u32(i + 4);
        i += 8;
        if (len > bytes.size() - i || len + (len & 1u) > bytes.size() - i) return Status::Invalid;
        if (!std::memcmp(tag, "fmt ", 4)) {
            if (wave.rate || (len != 16 && len != 18) || (len == 18 && u16(i + 16))) return Status::Invalid;
            wave.channels = u16(i + 2);
            wave.rate = u32(i + 4);
            if (u16(i) != 1 || (wave.channels != 1 && wave.channels != 2) ||
                wave.rate < 8000 || wave.rate > 48000 || u16(i + 14) != 16 ||
                u16(i + 12) != 2 * wave.channels || u32(i + 8) != wave.rate * 2 * wave.channels)
                return Status::Invalid;
        } else if (!std::memcmp(tag, "data", 4)) {
            if (!wave.channels || wave.frames || !len || len % (wave.channels * 2)) return Status::Invalid;
            wave.offset = static_cast<uint32_t>(i);
            wave.frames = len / (wave.channels * 2);
        }
        i += len + (len & 1u);
    }
    if (!wave.frames) return Status::Invalid;
    out = wave;
    return Status::Ok;
}

inline Status validateWave(const std::vector<uint8_t>& bytes) {
    Wave wave;
    return parseWave(bytes, wave);
}
} // namespace slyforge::commands::storyApi
