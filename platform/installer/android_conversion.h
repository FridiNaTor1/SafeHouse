#pragma once

// Sly 2 and Sly 3 share the Android installer process and the same disc movie layout.
#include <algorithm>
#include <charconv>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace cane::installer
{
struct AndroidConversionLimits
{
    unsigned threads;
    uint64_t budget;

    static AndroidConversionLimits read()
    {
        auto limit = [](const char* name, unsigned fallback, unsigned low, unsigned high) {
            const char* text = std::getenv(name);
            if (!text || !*text) return fallback;
            const char* end = text + std::char_traits<char>::length(text);
            unsigned value = 0;
            const auto result = std::from_chars(text, end, value);
            if (result.ec != std::errc{} || result.ptr != end) return fallback;
            return std::clamp(value, low, high);
        };
        return {limit("SLY_ANDROID_CONVERT_THREADS", 1, 1, 2),
                uint64_t(limit("SLY_ANDROID_CONVERT_BUDGET_MB", 128, 64, 256)) << 20};
    }

    // Admission weights, not a process RSS limit. The pool always admits a single job.
    // A movie or a compressed world runs alone, even against a zero-weight task.
    uint64_t weight(std::string_view kind, uint32_t bytes) const
    {
        if (kind == "movie" || kind == "world" || kind == "screen") return budget + 1;
        // A VPK temporarily holds separate channels, interleaved samples and a complete WAV.
        return uint64_t(bytes) * (kind == "music" || kind == "ambience" ? 12 : 8);
    }
};

// Read the PSS once through the game's packet reader. Stream video into the staged
// installation and keep only compressed audio packets. A PAL movie can have eleven
// tracks. Decode and encode one at a time, retaining packet order and track IDs.
template<class Decoder, class Track, class Reader, class WriteTrack>
bool convertMovie(Reader& reader, const std::filesystem::path& path, uint64_t& videoSize,
                  const WriteTrack& writeTrack, std::string& error)
{
    videoSize = 0;
    if (reader.FElementary()) { error = "not a PSS"; return false; }
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    if (ec) { error = "cannot create the movie folder: " + ec.message(); return false; }
    std::ofstream video(path, std::ios::binary | std::ios::trunc);
    if (!video) { error = "cannot create the video file"; return false; }
    std::map<int, std::deque<std::vector<uint8_t>>> packets;
    uint32_t id = 0;
    const uint8_t* pb = nullptr;
    std::size_t cb = 0;
    while (reader.FNextPacket(&id, &pb, &cb))
    {
        if (id == 0xE0)
        {
            video.write(reinterpret_cast<const char*>(pb), std::streamsize(cb));
            if (!video) { error = "cannot write the video file"; return false; }
            videoSize += cb;
        }
        else if (cb > 4) packets[pb[3]].emplace_back(pb, pb + cb);
    }
    if (reader.FReadFailed()) { error = "cannot read the movie from the disc"; return false; }
    if (!videoSize) { error = "not a PSS"; return false; }
    video.close();
    if (!video) { error = "cannot finish writing the video file"; return false; }
    for (auto& [number, queue] : packets)
    {
        Track track;
        {
            Decoder decoder;
            while (!queue.empty())
            {
                decoder.AddPacket(queue.front().data(), queue.front().size());
                queue.pop_front();
            }
            if (!decoder.m_fHeader) continue;
            track.rate = int(decoder.m_rate);
            track.asample.assign(decoder.m_pcm.begin(), decoder.m_pcm.end());
        } // Release the decoder's PCM before creating the WAV or FLAC.
        if (!writeTrack(number, track)) return false;
    }
    return true;
}
}  // namespace cane::installer
