#pragma once
// Sly 4's spoken lines on screen and the Binocucom talks (M7):
// - subtitles: a VO line's text (SeqPlaySound / PlaySound with SubtitleType and h_b3d53c18 "$JP_..."), shown while the
//   line plays (Options > Subtitles): in a cinematic the GUI's InGame.Cutscene.Letterbox.Subtitle (blue Bicom text in
//   the bottom bar), in a Binocucom talk InGame.Binoccucom01Subtitle.Subtitle720;
// - the Binocucom talk lines (every episode's "Binocucom" IGCs, registry FUN_0045cc38): h_780316bb a talk line
//   (SoundName, the left and right characters' clips h_9518f698 / h_4897260d, SubtitleType, the text h_b3d53c18;
//   h_8488565b: the sequence waits for the line). The character boxes (h_fd97e64d) and the clips are the binocucom's
//   (game/photo.h); h_5226d5b6 Enabled is not a talk action (FUN_00437c7c: the AI entities' enable, below).
// Job (game/job.cpp) hands its director actions here first; the SeqPlaySound wait itself is LevelSession's.
#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace ape { class Director; class DirectorRuntime; class XmbNode; class XmblDocument; }

namespace cane::sly4 {

class Tuning;

class Cinematics {
public:
    struct Host {
        std::function<bool()> subtitlesOn;                          // Options > Subtitles
        std::function<std::string(const std::string&)> text;        // "$KEY" -> the string table's text
        std::function<void(const std::string&)> trace;
        ape::DirectorRuntime* runtime = nullptr;                    // (the directors that are still alive)
        const Tuning* tuning = nullptr;
    };
    void SetHost(Host h) { m_host = std::move(h); }
    // the speakers' text colours: the level's Binocucom HUD entries (<hud><h_fa405f99 Name TextColor>: Sly #4288fe,
    // Bentley #57a95f, Rioichi #763621 ...)
    void LoadSpeakers(const std::vector<const ape::XmblDocument*>& entityDocs);
    // a director action: true when it was this module's (the sound actions are only looked at: false)
    bool Action(ape::Director& d, const ape::XmbNode& a);
    void SetLetterbox(bool visible);
    void Update(float dt);
    // after the cinematic bars: the subtitle over them
    void DrawOverlay(int width, int height);
    // the conversation's frame is open (the component's state 3): its text box keeps the last line's text until
    // the next line or the frame's close (FUN_002a9190 sets the label at a line's start; FUN_002a2998 hides it leaving 3)
    void SetTalkBox(bool open);
    void Clear();

private:
    struct Line {
        const ape::Director* director = nullptr;   // (a SeqPlaySound's handle is in its variables)
        std::string sound, text, speaker;
        uint32_t handle = 0;
        float time = 0, duration = 0, soundLength = 0;
        float typed = 0;        // the characters typed out so far
        bool talk = false;
    };
    void show(const Line* line);
    Host m_host;
    std::vector<Line> m_lines;   // the newest last: the one shown
    bool m_talkBox = false;
    std::vector<std::pair<uint32_t, std::array<uint8_t, 4>>> m_speakers;
    std::shared_ptr<double> m_clock = std::make_shared<double>(0.0);   // game time (the talk lines' waits)
};

}  // namespace cane::sly4
