#pragma once
// The game's options (the Options page: Common.3DElements.Options_Game / _Controls / _Audio), kept in
// <user-dir>/sly4-options.ini and applied through the shared renderer (Brightness) and SoundMgr (the volumes).
#include <array>
#include <cstddef>
#include <string_view>

namespace cane::sly4 {

struct OptionDef {
    const char* row;           // the page's row widget
    const char* section;       // sly4-options.ini
    const char* key;
    int initial;
    enum Kind { Slider, Toggle, Inversion } kind;
    const char* description;   // the page's Desc text
};

inline constexpr OptionDef kOptionDefs[] = {
    {"Subtitles", "Game", "Subtitles", 100, OptionDef::Toggle, "$h_0ab95d03"},
    {"Radar", "Game", "Radar", 100, OptionDef::Toggle, "$h_b21f4338"},
    {"Brightness", "Game", "Brightness", 50, OptionDef::Slider, "$h_517c7791"},
    {"CameraX", "Controls", "Horizontal Camera Inversion", 0, OptionDef::Inversion, "$h_64c179fa"},
    {"CameraY", "Controls", "Vertical Camera Inversion", 0, OptionDef::Inversion, "$h_933ab65c"},
    {"Vibration", "Controls", "Vibration", 100, OptionDef::Toggle, "$h_86ec0c2c"},
    {"VolumeSFX", "Audio", "Sound Effects Volume", 100, OptionDef::Slider, "$h_f49d9ea6"},
    {"VolumeMusic", "Audio", "Music Volume", 100, OptionDef::Slider, "$h_317352ae"},
    {"VolumeVO", "Audio", "Speech Volume", 100, OptionDef::Slider, "$h_9330cda7"},
    {"VolumeMovie", "Audio", "Movie Volume", 100, OptionDef::Slider, "$h_d2a06b39"},
};

class GameOptions {
    float m_tuneSfx = 1, m_tuneMusic = 1, m_tuneVoice = 1, m_tuneMovie = 0.5f;
public:
    void Load();            // the file (defaults for what is missing), then Apply
    void Apply() const;
    // the game's own volume tunings under the user's sliders: Audio.SFXVolume / MusicVolume / VoiceVolume
    // (Tuning.xmb: 1.0 / 1.0 / 0.75; RPCS3's dialogue sits 2.5 dB under ours without the 0.75)
    void SetTuningVolumes(float sfx, float music, float voice) { m_tuneSfx = sfx, m_tuneMusic = music, m_tuneVoice = voice; }
    // the movies' Audio.MovieVolume (Tuning.xmb 0.575; FUN_0048e710 multiplies the Movie Volume slider by it)
    void SetTuningMovieVolume(float v) { m_tuneMovie = v; }
    void Save();            // when changed
    int& Value(size_t i) { return m_values[i]; }
    int Value(std::string_view row) const;
    void MarkChanged() { m_dirty = true; }

private:
    std::array<int, std::size(kOptionDefs)> m_values{};
    bool m_dirty = false;
};

}  // namespace cane::sly4
