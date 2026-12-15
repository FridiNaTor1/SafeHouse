#pragma once

#include <SDL_stdinc.h>
#include <algorithm>
#include <array>
#include <cstdint>

// Sony Bluetooth HID output uses a virtual 0xA2 prefix and a little-endian CRC32.
template <std::size_t Size>
inline void FinishDualSenseBtReport(std::array<uint8_t, Size>& report)
{
    constexpr uint8_t output = 0xa2;
    const uint32_t crc = SDL_crc32(SDL_crc32(0, &output, 1), report.data(), Size - 4);
    for (std::size_t i = 0; i < 4; ++i)
        report[Size - 4 + i] = static_cast<uint8_t>(crc >> (8 * i));
}

inline std::array<uint8_t, 78> DualSenseBtControl(bool enable, uint8_t sequence)
{
    // Linux hid-playstation.c uses tag 0x10 before the common DualSense output fields.
    // Mirror the USB speaker route. Leave rumble, triggers, lights and mic mute untouched.
    std::array<uint8_t, 78> report{};
    report[0] = 0x31;
    report[1] = static_cast<uint8_t>((sequence & 0x0f) << 4);
    report[2] = 0x10;
    report[3] = enable ? 0xa0 : 0x80; // Write speaker volume only when enabling.
    report[8] = enable ? 0x64 : 0;
    report[10] = enable ? 0x30 : 0; // Route the right channel to the speaker.
    FinishDualSenseBtReport(report);
    return report;
}

// https://padforge.org/docs/reference/controller-audio-internals/
// One 480-sample stereo Opus frame at 48 kHz, 160 kb/s CBR (exactly 200 bytes).
inline std::array<uint8_t, 334> DualSenseBtAudio(const uint8_t* opus, uint8_t sequence, uint8_t frame)
{
    std::array<uint8_t, 334> report{};
    report[0] = 0x35;
    report[1] = static_cast<uint8_t>((sequence & 0x0f) << 4);
    report[2] = 0x91; // Sized audio session packet.
    report[3] = 7;
    report[4] = 0xfe; // Playback only. Closes Bluetooth microphone streaming.
    report[9] = 48; // Controller buffer in milliseconds.
    report[10] = frame;
    report[11] = 0x93; // Sized internal speaker packet.
    report[12] = 200;
    std::copy_n(opus, report[12], report.data() + 13);
    FinishDualSenseBtReport(report);
    return report;
}

inline bool DualSenseBtSelfTest()
{
    // Independent zlib.crc32 vectors over 0xA2, the header, payload and zero padding.
    std::array<uint8_t, 200> opus{};
    for (std::size_t i = 0; i < opus.size(); ++i) opus[i] = static_cast<uint8_t>(i);
    const auto on = DualSenseBtControl(true, 15);
    const auto off = DualSenseBtControl(false, 16);
    const auto audio = DualSenseBtAudio(opus.data(), 17, 255);
    constexpr uint8_t onCrc[] = {0x0f, 0x6f, 0xaf, 0x9f};
    constexpr uint8_t offCrc[] = {0xa0, 0x9e, 0x1e, 0xe2};
    constexpr uint8_t audioCrc[] = {0x22, 0x9a, 0x8d, 0xce};
    return on[1] == 0xf0 && on[3] == 0xa0 && off[1] == 0 && off[3] == 0x80 &&
           audio[1] == 0x10 && audio[10] == 255 && audio[11] == 0x93 && audio[12] == opus.size() &&
           std::equal(opus.begin(), opus.end(), audio.begin() + 13) &&
           std::equal(on.begin() + 74, on.end(), onCrc) &&
           std::equal(off.begin() + 74, off.end(), offCrc) &&
           std::equal(audio.begin() + 330, audio.end(), audioCrc);
}
