#pragma once
// The game's Bink movies (MOVIES/*.BIK in the installation) through FFmpeg's Bink demuxer and decoders, one frame at
// a time so the main loop paces and draws them like any other frame. Their audio (the original's Bink setup,
// FUN_004d24dc: BinkSetSoundTrack with the tracks 100, the language's, 101, 102 and 103, each at the movie volume)
// is decoded alongside the video packets and played through the shared mixer (scream::PlayExternal).

#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>

namespace cane::sly4 {

struct MovieFrame {
    int width = 0;
    int height = 0;
    double seconds = 0;              // presentation time from the start of the movie
    std::span<const uint8_t> rgba;   // top row first, valid until the next Next()
};

// The movies' audio settings. The dialogue track: the game's language index (FUN_0048e710 passes DAT_010c5a48, the
// row of the language table at 0xae6f1c that FUN_0046e8bc sets with the string table: 0 English, 1 French,
// 4 SpanishLtm (played as track 30), 17 PortugueseBr; pc::RetailLanguage). The volume: the Movie Volume option x
// Tuning's Audio.MovieVolume (FUN_0048e710 / FUN_0046efd8); a playing movie follows a volume change.
void SetMovieLanguage(int languageIndex);
void SetMovieVolume(float volume);

class BinkMovie {
public:
    explicit BinkMovie(const std::filesystem::path& file);   // throws when the file is not a playable Bink movie
    ~BinkMovie();
    BinkMovie(const BinkMovie&) = delete;
    BinkMovie& operator=(const BinkMovie&) = delete;

    // the next decoded frame; false at the end of the movie (throws on a damaged one)
    bool Next(MovieFrame* frame);
    int64_t FrameCount() const;      // the stream's declared length in frames
    int64_t FramesDecoded() const;
    double FrameSeconds() const;     // one frame's duration
    int AudioTracks() const;         // the sound tracks it plays (0: none of the original's track IDs, or no mixer)

private:
    struct Impl;
    std::unique_ptr<Impl> m;
};

}  // namespace cane::sly4
