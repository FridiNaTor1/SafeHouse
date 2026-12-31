// The game's options. See options.h.
#include "options.h"
#include "movie.h"

#include "agl/agl.h"
#include "audio/soundmgr.h"
#include "platform.h"
#include "settings_ini.h"

#include <algorithm>
#include <charconv>
#include <iostream>
#include <string>

namespace cane::sly4 {

namespace {
fs::path optionsFile() { return userDirectory() / "sly4-options.ini"; }
}  // namespace

void GameOptions::Load() {
    std::string text;
    ini::readFile(optionsFile(), text);
    const auto document = ini::parse(text);
    for (size_t i = 0; i < m_values.size(); ++i) {
        const OptionDef& option = kOptionDefs[i];
        m_values[i] = option.initial;
        if (const auto* value = document.find(option.section, option.key)) {
            int percent = 0;
            const auto [end, error] = std::from_chars(value->data(), value->data() + value->size(), percent);
            if (error == std::errc{} && end == value->data() + value->size())
                m_values[i] = option.kind == OptionDef::Slider ? std::clamp(percent, 0, 100) : (percent >= 50 ? 100 : 0);
        }
    }
    m_dirty = false;
    Apply();
}

int GameOptions::Value(std::string_view row) const {
    for (size_t i = 0; i < m_values.size(); ++i)
        if (row == kOptionDefs[i].row) return m_values[i];
    return 0;
}

void GameOptions::Apply() const {
    agl::SetBrightness(Value("Brightness") / 100.0f);
    ape::audio::SetUserVolumes(Value("VolumeSFX") / 100.0f * m_tuneSfx, Value("VolumeMusic") / 100.0f * m_tuneMusic,
                               Value("VolumeVO") / 100.0f * m_tuneVoice);
    SetMovieVolume(Value("VolumeMovie") / 100.0f * m_tuneMovie);
}

void GameOptions::Save() {
    if (!m_dirty) return;
    ini::Writer out;
    std::string_view section;
    for (size_t i = 0; i < m_values.size(); ++i) {
        const OptionDef& option = kOptionDefs[i];
        if (section != option.section) {
            section = option.section;
            out.section(section);
        }
        out.value(option.key, std::to_string(m_values[i]));
    }
    if (ini::writeFileAtomic(optionsFile(), out.str())) m_dirty = false;
    else std::cerr << "Could not save Sly 4 options.\n";
}

}  // namespace cane::sly4
