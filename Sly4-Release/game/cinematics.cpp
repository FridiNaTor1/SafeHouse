// Spoken lines on screen and the Binocucom talks. See cinematics.h.
#include "cinematics.h"

#include "agl/agl.h"
#include "audio/soundmgr.h"
#include "director.h"
#include "gui/gui_render.h"
#include "gui/gui_widget.h"
#include "gui/hud_projection.h"
#include "tuning.h"
#include "xmb.h"

#include <algorithm>
#include <cstdlib>

namespace cane::sly4 {

namespace {

namespace audio = ape::audio;

const uint32_t kPlaySound = ape::HashName("PlaySound"), kSeqPlaySound = ape::HashName("SeqPlaySound"),
               // Enabled (task FUN_00437c2c, start FUN_00437c7c): each entity with flag 0x10 whose AI component's
               // vf78 holds is enabled / disabled (FUN_000dd02c -> vf dc) -- the IGC's AI hold, as AllSpawners: not a
               // talk view; no effect in the port yet (the AI holds are not ported)
               kAiEnable = 0x5226d5b6u,
               kTalkLine = 0x780316bbu,    // SoundName SubtitleType h_b3d53c18 (text) h_9518f698 / h_4897260d (clips)
               kText = 0xb3d53c18u, kWaitFlag = 0x8488565bu;
constexpr auto kLetterbox = "InGame.Cutscene.Letterbox";
constexpr auto kLetterboxInit = "Letterbox_Init";
constexpr auto kLetterboxShutdown = "Letterbox_Shutdown";
constexpr auto kTalkFrame = "InGame.Binoccucom01Subtitle";
// FUN_004a8e70 and FUN_002a9190 initialize the text at 0.08 seconds per glyph.
constexpr float kSecondsPerGlyph = 0.08f;
constexpr float kTalkSilentExtra = 0.01f;
constexpr float kTalkSubtitleY = -5.0f;   // FUN_00258e38, Binocucom component +0xb4

// a line's sound still playing: to the end of its stream (the mixer keeps a stream "playing" ~0.5 s past its last
// sample: its release; the original's next line follows the sound's own length)
bool linePlaying(uint32_t h) {
    if (!h || !audio::IsPlaying(h)) return false;
    const float length = audio::StreamLength(h);
    return length <= 0 || audio::StreamPosition(h) < length - 0.02f;
}

size_t utf8Count(const std::string& s) {
    size_t n = 0;
    for (unsigned char c : s) n += (c & 0xC0) != 0x80;
    return n;
}
std::string utf8Prefix(const std::string& s, size_t chars) {
    size_t n = 0, i = 0;
    for (; i < s.size(); ++i) {
        if ((static_cast<unsigned char>(s[i]) & 0xC0) != 0x80) {
            if (n == chars) break;
            ++n;
        }
    }
    return s.substr(0, i);
}

std::string attr(const ape::XmbNode& n, const char* name) {
    const char* v = n.GetString(name);
    return v ? v : "";
}

}  // namespace

void Cinematics::LoadSpeakers(const std::vector<const ape::XmblDocument*>& entityDocs) {
    m_speakers.clear();
    static const uint32_t kSpeaker = 0xfa405f99u;
    for (const ape::XmblDocument* doc : entityDocs)
        for (auto root = doc->FindRoot("ENTITIES"); root; root = root.NextSibling())
            for (auto hud = root.FirstChild("hud"); hud; hud = hud.NextSibling("hud"))
                for (auto s = hud.FirstChild(kSpeaker); s; s = s.NextSibling(kSpeaker)) {
                    std::array<uint8_t, 4> c{0x42, 0x88, 0xfe, 0xff};
                    const uint8_t def[4]{0x42, 0x88, 0xfe, 0xff};
                    s.GetColour(ape::HashName("TextColor"), c.data(), def);
                    m_speakers.emplace_back(ape::HashName(attr(s, "Name")), c);
                }
}

void Cinematics::Clear() {
    m_lines.clear();
    m_talkBox = false;
    if (gui::Widget* letterbox = gui::Gui_Find(kLetterbox)) {
        letterbox->StopScript(kLetterboxInit);
        letterbox->StopScript(kLetterboxShutdown);
        letterbox->SetVisible(false);
    }
    show(nullptr);
}

bool Cinematics::Action(ape::Director& d, const ape::XmbNode& a) {
    const uint32_t k = a.NameHash();
    if (k == kPlaySound || k == kSeqPlaySound) {
        // (the world plays it; the line's text is shown while it plays)
        const char* t = a.GetString(kText);
        if (t && *t) m_lines.push_back({&d, attr(a, "SoundName"), m_host.text ? m_host.text(t) : t, attr(a, "SubtitleType")});
        return false;
    }
    if (k == kAiEnable) return true;
    if (k == kTalkLine) {
        Line line{&d, attr(a, "SoundName"), {}, attr(a, "SubtitleType")};
        line.talk = true;
        if (const char* t = a.GetString(kText); t && *t) line.text = m_host.text ? m_host.text(t) : t;
        line.handle = audio::PlayByName(line.sound);
        bool wait = true;
        a.GetBool(kWaitFlag, &wait, true);
        if (m_host.trace) m_host.trace("binocucom line " + line.sound + (line.handle ? "" : " (no sound)"));
        if (wait) {
            // The timed sound action also waits while its Binocucom subtitle is active.
            const uint32_t h = line.handle;
            const std::shared_ptr<double> clock = m_clock;
            const double start = *clock;
            const float silentDuration = float(utf8Count(line.text)) * kSecondsPerGlyph + kTalkSilentExtra;
            d.WaitUntil([h, clock, start, silentDuration] {
                const double t = *clock - start;
                return h ? !linePlaying(h) || t > 30.0 : t >= silentDuration;
            });
        }
        m_lines.push_back(std::move(line));
        return true;
    }
    return false;
}

void Cinematics::SetTalkBox(bool open) {
    if (m_talkBox && !open) std::erase_if(m_lines, [](const Line& l) { return l.talk; });
    m_talkBox = open;
}

void Cinematics::SetLetterbox(bool visible) {
    // FUN_00438a5c gives the letterbox scripts ownership of the parent frame.
    if (gui::Widget* letterbox = gui::Gui_Find(kLetterbox)) {
        letterbox->StopScript(visible ? kLetterboxShutdown : kLetterboxInit);
        letterbox->RunScript(visible ? kLetterboxInit : kLetterboxShutdown);
    }
}

void Cinematics::Update(float dt) {
    *m_clock += dt;
    // FUN_004a8b88 and FUN_002a9190 time text from the loaded stream length.
    // The two subtitle renderers use different offsets and hold times.
    const float subtitleFudge = m_host.tuning ? m_host.tuning->Float("UI.Subtitle.DisplayRateFudgeFactor", 0.5f) : 0.5f;
    const float talkFudge = m_host.tuning ? m_host.tuning->Float("UI.Binocucom.DisplayRateFudgeFactor", 0.5f) : 0.5f;
    const float subtitleExtra = m_host.tuning ? m_host.tuning->Float("UI.Subtitle.ExtraTime", 1.0f) : 1.0f;
    for (Line& l : m_lines) {
        l.time += dt;
        static const bool dbgPos = std::getenv("SLY4_SUBTITLE_DEBUG") != nullptr;
        if (dbgPos && l.handle && m_host.trace && int(l.time * 60) % 30 == 0)
            m_host.trace("line " + l.sound + " t=" + std::to_string(l.time) + " pos=" + std::to_string(audio::StreamPosition(l.handle)) +
                         " playing=" + std::to_string(audio::IsPlaying(l.handle)) + " len=" + std::to_string(audio::StreamLength(l.handle)));
        if (!l.handle && !l.talk && l.director && m_host.runtime) {
            bool alive = false;
            for (const ape::Director* x : m_host.runtime->All()) alive |= x == l.director;
            if (!alive) l.director = nullptr;
            else if (auto it = l.director->vars.ints.find(ape::HashName("__sound_" + l.sound)); it != l.director->vars.ints.end())
                l.handle = uint32_t(it->second);
        }
        if (l.handle && l.soundLength <= 0.0f) l.soundLength = audio::StreamLength(l.handle);
        const float glyphs = float(utf8Count(l.text));
        const bool voiced = l.soundLength > 0.0f;
        const float typeTime = voiced ? std::max(0.5f, l.soundLength - (l.talk ? talkFudge : subtitleFudge))
                                      : glyphs * kSecondsPerGlyph;
        const float extra = l.talk ? (voiced ? 0.0f : kTalkSilentExtra) : subtitleExtra;
        l.duration = typeTime + extra;
        if (typeTime > 0.0f) l.typed += glyphs / typeTime * dt;
    }
    std::erase_if(m_lines, [this](const Line& l) { return l.time >= l.duration && !(l.talk && m_talkBox); });
    if (m_lines.size() > 1) m_lines.erase(m_lines.begin(), m_lines.end() - 1);
    show(m_lines.empty() ? nullptr : &m_lines.back());
}

void Cinematics::show(const Line* line) {
    const bool on = line && !line->text.empty() && (!m_host.subtitlesOn || m_host.subtitlesOn());
    const bool cutsceneOn = on && !line->talk;
    const bool talkOn = on && line->talk;
    // (typed out, the label's Cursor glyph after the typed part until the line is complete)
    std::string text;
    if (on) {
        const size_t n = size_t(std::max(0.0f, line->typed));
        text = n >= utf8Count(line->text) ? line->text : utf8Prefix(line->text, n) + "$ICON_CURSOR";
    }
    // (the speaker's colour: SubtitleType; none / unknown: Sly's blue, the GUI's own)
    std::array<uint8_t, 4> colour{0x42, 0x88, 0xfe, 0xff};
    if (on) {
        const uint32_t speaker = ape::HashName(line->speaker);
        for (const auto& [h, c] : m_speakers)
            if (h == speaker) colour = c;
    }
    bool changed = false;
    const std::string empty;
    auto setLabel = [&](gui::Widget& label, bool enabled, float y, const char* maxLinesKey, float maxLines) {
        const std::string& display = enabled ? text : empty;
        std::copy(colour.begin(), colour.end(), label.color);
        if (label.string == display) return;
        label.SetString(display);
        changed |= enabled;
        // FUN_004a8b88 / FUN_002a9190 lift the label by one scaled line
        // height for every displayed line beyond the configured limit.
        label.position[1] = y;
        if (enabled && label.font) {
            float width, height;
            gui::Label_Measure(label, &width, &height);
            const float spacing = float(label.font->LineHeight()) * label.font->scale[1] * label.leading;
            if (m_host.tuning) maxLines = m_host.tuning->Float(maxLinesKey, maxLines);
            label.position[1] -= std::max(0.0f, height - maxLines * spacing) * label.scale[1];
        }
    };
    if (gui::Widget* letterbox = gui::Gui_Find(kLetterbox)) {
        if (gui::Widget* subtitle = letterbox->Child("Subtitle")) {
            subtitle->SetVisible(cutsceneOn);
            if (gui::Widget* label = subtitle->Find("Clip.text"))
                setLabel(*label, cutsceneOn, 0.0f, "UI.Subtitle.MaxLines", 2.0f);
        }
    }
    if (gui::Widget* talk = gui::Gui_Find(kTalkFrame)) {
        talk->SetVisible(talkOn);
        if (gui::Widget* subtitle = talk->Child("Subtitle720")) {
            subtitle->SetVisible(talkOn);
            if (gui::Widget* label = subtitle->Find("Clip.Spacing.text"))
                setLabel(*label, talkOn, kTalkSubtitleY, "UI.Binocucom.MaxLines", 3.0f);
        }
    }
    if (m_host.trace && changed && text == line->text) m_host.trace("subtitle " + text);
}

void Cinematics::DrawOverlay(int width, int height) {
    // (drawn again over the cinematic bars, in the GUI pass's layout and scale)
    gui::Widget* w = gui::Gui_Find(kLetterbox);
    if (!w || !w->visible) return;
    gui::Widget* sub = w->Find("Subtitle");
    if (!sub) return;
    float sx, sy;
    gui::HudGuiScale(float(width) / float(height), &sx, &sy);
    gui::SetScreenScale(sx, sy);
    agl::Set2DScale(sx, sy);
    gui::Renderer().Begin();
    gui::Gui_Draw(sub);
    gui::Renderer().End();
}

}  // namespace cane::sly4
