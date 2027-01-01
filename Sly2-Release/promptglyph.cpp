#include "actioninput.h"
// See promptglyph.h. After ThiefRush-Dev's Sly1-Release prompt_glyphs.cpp (PromptGlyphFor, PromptLabel); the
// keyboard keycaps are new (ThiefRush keeps the PlayStation glyphs for keyboard players).

#include "promptglyph.h"
#ifdef __WIIU__
#include "../platform/wiiu/wiiu_runtime.h"
#endif

#include "region.h"

#include "pcinput.h"
#include "shop.h"

#include "vr.h"
#include "porttext.h"
#include "textmod.h"

#include "../platform/button_prompts.h"
#include "../platform/system_settings.h"
#include "../platform/vr_pad_map.h"

#include <GLFW/glfw3.h>

#include <cctype>
#include <cstdint>

namespace
{
using cane::input::Button;
using cane::input::Family;

// The icon font's glyphs that name a game action.
struct GLYPHACTION { char ch; PCACTION action; };
constexpr GLYPHACTION s_aglyphaction[] = {
    {'X', PCA_Cross}, {'O', PCA_Circle}, {'S', PCA_Square}, {'T', PCA_Triangle},
    {'L', PCA_L1}, {'R', PCA_R1}, {'l', PCA_L2}, {'r', PCA_R2}, {'!', PCA_Start}, {'_', PCA_Select},
    // (lang: the words L3 / R3 in the text, StrPromptButtonWords) the sticks pressed: pseudo glyphs the icon font
    // draws as its sticks '(' / ')' (screenobj.cpp FONTBRX), resolved to the button / key bound to L3 / R3
    {'{', PCA_L3}, {'}', PCA_R3},
};

int ActionFromGlyph(char ch)
{
    for (const GLYPHACTION& g : s_aglyphaction)
        if (g.ch == ch) return g.action;
    return -1;
}

// (VR, the controllers without real Start / Select buttons: vr_pad_map.h's grip + stick-click combos) pseudo glyphs of
// the icon font for a combo's parts: the grip (the VR pad layout's Circle / Triangle place) and the stick click. The font has no
// glyphs at these codes: screenobj.cpp sizes them as Triangle / the sticks.
constexpr char kChVrGripL = '\x01', kChVrGripR = '\x02', kChVrClickL = '\x03', kChVrClickR = '\x04';
// (the Wii U: the GameCube pad's Z held with a d-pad direction is one of the buttons that pad lacks, glfw_wiiu.cpp)
constexpr char kChGcZ = '\x05', kChGcUp = '\x06', kChGcDown = '\x07', kChGcLeft = '\x08', kChGcRight = '\x0E';

int s_textId = -1;
char s_chKeyOverride = '\0';
int s_keyOverride = 0, s_padOverride = -2;
std::optional<Family> s_familyOverride;
constexpr int s_idTurretBriefing = 1594;
constexpr int s_idTankBriefing = 2268;

int PromptBinding(char ch, int button, bool controller)
{
    if (!sly2actions::profile.enabled)
        return controller ? g_pcinput.gamepad[size_t(button)] : g_pcinput.keyboard[size_t(button)];

    // USA string IDs for prompts that describe a specific action even outside its live context.
    using sly2actions::Action;
    struct Cue { int textId; char glyph; Action action; };
    static constexpr Cue cues[] = {
        {211, 'R', Action::Paraglider}, {3237, 'R', Action::Paraglider},
        {647, 'R', Action::Photo},
        {754, 'O', Action::SlyPickpocket}, {1430, 'O', Action::SlyPickpocket},
        {753, 'R', Action::BentleyDart}, {807, 'R', Action::BentleyDart}, {1465, 'R', Action::BentleyDart},
        {340, 'S', Action::CarryThrow}, {344, 'S', Action::CarryThrow}, {804, 'S', Action::CarryThrow},
        {1398, 'S', Action::CarryThrow}, {1399, 'S', Action::CarryThrow},
        {3220, 'X', Action::VehicleDrive}, {3220, 'S', Action::VehiclePrimary},
        {s_idTurretBriefing, 'R', Action::TurretFire},
        {s_idTankBriefing, 'R', Action::VehiclePrimary},
        {900, 'X', Action::RcBomb}, {1091, 'X', Action::RcBomb}, {1091, 'S', Action::RcFire},
        {1676, 'X', Action::RcBomb}, {2563, 'X', Action::RcBomb}, {2563, 'S', Action::RcFire},
        {3248, 'X', Action::RcBomb}, {3249, 'X', Action::RcBomb}, {3249, 'S', Action::RcFire},
    };
    Action action = Action::Count;
    for (const Cue& cue : cues)
        if (cue.textId == s_textId && cue.glyph == ch) { action = cue.action; break; }
    const Action slot = cane::sly2input::legacyButtonAction(button);
    if (FGadgetMenuShown() && cane::sly2input::isGadgetSlot(slot)) action = slot;
    if (action == Action::Count) {
        if (FMouseMenuUp()) return controller ? g_pcinput.gamepad[size_t(button)] : g_pcinput.keyboard[size_t(button)];
        action = sly2actions::ForPromptButton(button);
    }
    return sly2actions::Binding(action, button, controller);
}

// The positional button an icon glyph means now (through the gamepad bindings), Button::Count when it is not a
// button glyph or the action is unbound. (The sticks and the d-pad are not remappable.)
Button ButtonForGlyph(char ch)
{
    if (ch == s_chKeyOverride && s_chKeyOverride && s_padOverride != -2) return cane::input::fromGlfwBinding(s_padOverride);
    switch (ch)
    {
    // (the VR combos' parts, StrPromptButtonWords: the controls themselves, whatever the bindings)
    case kChVrGripL: return Button::East;    // (the left grip: Circle's place in the VR pad layout)
    case kChVrGripR: return Button::North;   // (the right grip: Triangle's)
    case kChVrClickL: return Button::LSPress;
    case kChVrClickR: return Button::RSPress;
#ifdef __WIIU__
    case kChGcZ: return Button::RB;
    case kChGcUp: return Button::DpadUp;
    case kChGcDown: return Button::DpadDown;
    case kChGcLeft: return Button::DpadLeft;
    case kChGcRight: return Button::DpadRight;
#endif
    case '(': return Button::LS;
    case ')': return Button::RS;
    case '+': return Button::Dpad;
    default: break;
    }
    const int a = ActionFromGlyph(ch);
    if (a < 0) return Button::Count;
    return cane::input::fromGlfwBinding(PromptBinding(ch, a, true));
}


}  // namespace

PROMPTTEXTGLYPHS::PROMPTTEXTGLYPHS(int textId) : previous(s_textId) { s_textId = textId; }
PROMPTTEXTGLYPHS::~PROMPTTEXTGLYPHS() { s_textId = previous; }

PROMPTKEYGLYPH::PROMPTKEYGLYPH(char ch, int glfwKey, int controllerBinding, std::optional<Family> family)
    : chPrev(s_chKeyOverride), keyPrev(s_keyOverride), padPrev(s_padOverride), familyPrev(s_familyOverride)
{
    s_chKeyOverride = ch;
    s_keyOverride = glfwKey;
    s_padOverride = controllerBinding;
    s_familyOverride = family;
}

PROMPTKEYGLYPH::~PROMPTKEYGLYPH()
{
    s_chKeyOverride = chPrev;
    s_keyOverride = keyPrev;
    s_padOverride = padPrev;
    s_familyOverride = familyPrev;
}

namespace
{
// (VR) the Start / Select icons of an icon run, for controllers without real Start / Select buttons (Meta Quest Touch,
// Pico, Valve Index: vr_pad_map.h's combos), as the combo's two icons with "+" between (the plus in the text's font:
// the icon font's '+' is the d-pad); Start on Touch / Pico also as its menu button first ("≡ / grip + click"). Only
// where Start / Select are bound to the pad's Start / Back (the combos make those); other bindings keep one icon.
std::string StrVrCombos(const std::string& text)
{
    const Family family = PromptFamily();
#ifdef __WIIU__
    if (family == Family::GameCube && text.find('&') != std::string::npos)
    {
        std::string out;
        char chRun = 0;
        for (size_t i = 0; i < text.size(); ++i)
        {
            const char ch = text[i];
            if (ch == '&' && i + 1 < text.size())
            {
                if (text[i + 1] != '&') chRun = text[i + 1] == '.' ? 0 : text[i + 1];
                out.append(text, i, 2);
                ++i;
                continue;
            }
            char chWith = 0;
            if (chRun && (ch == '_' || ch == '{' || ch == '}' || ch == 'L' || ch == 'R' || ch == 'l' || ch == 'r'))
                switch (ButtonForGlyph(ch))
                {
                case Button::RSPress: chWith = kChGcUp; break;
                case Button::LSPress: chWith = kChGcDown; break;
                case Button::Back: chWith = kChGcLeft; break;
                case Button::LB: chWith = kChGcRight; break;
                default: break;
                }
            if (chWith) out += std::string(1, kChGcZ) + "&.+&" + chRun + chWith;
            else out += ch;
        }
        return out;
    }
#endif
    const bool fMenu = family == Family::MetaQuest || family == Family::Pico;
    if ((!fMenu && family != Family::ValveIndex) || text.find('&') == std::string::npos) return text;
    // (controllers of these families with real Start / Select buttons: the HP Reverb G2's menu buttons)
    if (cane::vrpad::realStartSelectOf(cane::vrpad::Controllers(VrControllersFor(family)))) return text;
    const bool fSelect = ButtonForGlyph('_') == Button::Back, fStart = ButtonForGlyph('!') == Button::Start;
    if (!fSelect && !fStart) return text;
    std::string out;
    out.reserve(text.size() + 16);
    char chRun = 0;   // (inside an icon run: its font code, "&2" -> '2')
    for (size_t i = 0; i < text.size(); ++i)
    {
        const char ch = text[i];
        if (ch == '&' && i + 1 < text.size())
        {
            if (text[i + 1] != '&') chRun = text[i + 1] == '.' ? 0 : text[i + 1];
            out.append(text, i, 2);
            ++i;
            continue;
        }
        const std::string strRun = chRun ? std::string("&") + chRun : std::string();
        if (chRun && ch == '_' && fSelect)
            out += std::string(1, kChVrGripL) + "&.+" + strRun + kChVrClickL;
        else if (chRun && ch == '!' && fStart)
            out += (fMenu ? std::string("!&. / ") + strRun : std::string()) + kChVrGripR + "&.+" + strRun + kChVrClickR;
        else out += ch;
    }
    return out;
}
std::string StrPromptButtonWordsBase(const std::string& text, int textId);
}  // namespace

std::string StrPromptComboIcons(char ch)
{
    return StrVrCombos(std::string("&2") + ch + "&.");
}

std::string StrPromptButtonWords(const std::string& text, int textId)
{
    if (g_pcinput.fAlwaysOriginalPs || FTouchPadActive()) return text;
    return StrVrCombos(StrPromptButtonWordsBase(text, textId));
}

namespace
{
std::string StrPromptButtonWordsBase(const std::string& text, int textId)
{
    if (g_pcinput.fAlwaysOriginalPs) return text;
    // (the on-screen pad: its buttons carry these words themselves, so the text keeps them)
    if (FTouchPadActive()) return text;
    const bool fireBriefing = sly2actions::profile.enabled &&
        (textId == s_idTurretBriefing || textId == s_idTankBriefing);
    // (lang) Japanese text from the languages folder on a USA / European disc: its "スタートボタン" / "セレクトボタン"
    // as the icon and "ボタン" (the way that text writes the other buttons: "(O)ボタン"), and L3 / R3 next to kana.
    // (The Japanese disc's own text is left as it is.)
    const bool fStoreJapanese = FWideChars() && !FWideText();
    static constexpr char s_szStartJp[] = "スタートボタン", s_szSelectJp[] = "セレクトボタン";
    if (text.find("START") == std::string::npos && text.find("SELECT") == std::string::npos &&
        text.find("L3") == std::string::npos && text.find("R3") == std::string::npos &&
        !(fireBriefing && text.find("R1") != std::string::npos) &&
        !(fStoreJapanese && (text.find(s_szStartJp) != std::string::npos || text.find(s_szSelectJp) != std::string::npos))) return text;
    struct WORD { const char* sz; size_t cch; const char* szIcon; bool briefingOnly = false; bool storeJapanese = false; };
    // (lang 2026-11-10: L3 / R3 too, the stick buttons every language names by their code: "the L3 button", "Touche
    // L3 :", "L3-Taste", "R3 tasten", ...)
    static constexpr WORD s_aword[] = {{"START", 5, "&2!&."}, {"SELECT", 6, "&2_&."}, {"L3", 2, "&2{&."}, {"R3", 2, "&2}&."},
                                       {"R1", 2, "&2R&.", true},
                                       {s_szStartJp, sizeof(s_szStartJp) - 1, "&2!&.ボタン", false, true},
                                       {s_szSelectJp, sizeof(s_szSelectJp) - 1, "&2_&.ボタン", false, true}};
    // (a byte >= 0x80: an accented letter of Latin text; of that Japanese text: kana or kanji, no part of the word)
    auto fLetter = [fStoreJapanese](unsigned char ch) { return std::isalnum(ch) || (ch >= 0x80 && !fStoreJapanese); };
    std::string out;
    out.reserve(text.size());
    bool fIconFont = false;   // (inside an "&2 ... &." run the words are glyph letters, not text)
    for (size_t i = 0; i < text.size();)
    {
        if (text[i] == '&' && i + 1 < text.size())
        {
            if (text[i + 1] != '&') fIconFont = text[i + 1] != '.';
            out.append(text, i, 2);
            i += 2;
            continue;
        }
        bool fDone = false;
        if (!fIconFont && (i == 0 || !fLetter(uint8_t(text[i - 1]))))
            for (const WORD& w : s_aword)
                // (after the word: not another capital or digit; a lower-case letter is a compound's next part, as the
                // Swedish "STARTknappen")
                if ((!w.briefingOnly || fireBriefing) && (!w.storeJapanese || fStoreJapanese) && text.compare(i, w.cch, w.sz) == 0 &&
                    (i + w.cch == text.size() || !(std::isupper(uint8_t(text[i + w.cch])) || std::isdigit(uint8_t(text[i + w.cch])))))
                {
                    out += w.szIcon;
                    i += w.cch;
                    fDone = true;
                    break;
                }
        if (!fDone) out += text[i++];
    }
    return out;
}
}  // namespace

Family PromptFamily()
{
    return cane::input::promptFamily(g_pcinput.promptStyle, g_pcinput.fAlwaysOriginalPs ? 1 : 0);
}

bool PromptKeyboardActive() { return cane::input::tracker().family() == Family::Keyboard; }

Family VrPromptFamily(int controllers)
{
    using C = cane::vrpad::Controllers;
    switch (C(controllers))
    {
    case C::Index: return Family::ValveIndex;
    case C::Vive: case C::Wmr: return Family::ViveWand;
    case C::Frame: return Family::SteamFrame;
    case C::Pico: return Family::Pico;
    default: return Family::MetaQuest;
    }
}

int VrControllersFor(Family family)
{
    using C = cane::vrpad::Controllers;
    if (!cane::input::isVrFamily(family)) return int(C::None);
    const int ctl = vr::ControllersInUse();
    if (ctl != int(C::None) && VrPromptFamily(ctl) == family) return ctl == int(C::Simple) ? int(C::Touch) : ctl;
    switch (family)
    {
    case Family::ValveIndex: return int(C::Index);
    case Family::SteamFrame: return int(C::Frame);
    case Family::ViveWand: return int(C::Vive);
    case Family::Pico: return int(C::Pico);
    default: return int(C::Touch);
    }
}

void VrButtonIcon(Button& button, Family& family)
{
    using C = cane::vrpad::Controllers;
    const C ctl = C(VrControllersFor(family));
    if (ctl == C::Wmr && (button == Button::LS || button == Button::RS || button == Button::LSPress || button == Button::RSPress))
        family = Family::MetaQuest;   // (real sticks: Touch's art)
    else if (ctl == C::HpReverb && button == Button::Back)
        button = Button::Start;       // (its left menu button: the menu art)
}

std::string PromptButtonName(Button button, Family family)
{
    using C = cane::vrpad::Controllers;
    const C ctl = C(VrControllersFor(family));
    if (ctl == C::HpReverb && (button == Button::Back || button == Button::Start))
        return Utf8OfGameText(StrPort(button == Button::Back ? PTX_VrMenuLeft : PTX_VrMenuRight));
    VrButtonIcon(button, family);
    return cane::input::buttonLabel(button, family);
}

#ifdef __WIIU__
extern bool g_fHudAheadNeedsGl;   // (hud.cpp DrawQuad)
void LoadWantedPrompts() { cane::input::promptAtlas().loadWanted(); }   // (game.cpp, once a frame)
#endif

static PROMPTGLYPH PromptGlyphForButton(Button button, Family family)
{
    if (cane::input::isVrFamily(family)) VrButtonIcon(button, family);
    PROMPTGLYPH glyph;
    auto& atlas = cane::input::promptAtlas();
#ifdef __WIIU__
    // (once more at the first icon drawn: a world started from the command line reads the input settings before the
    // window has a GL context, so the upload at StartupPcInput fails there)
    static bool s_fRetried = false;
#ifdef __WIIU__
    if (!atlas.uploaded() && CaneWiiU::OnStepThread()) { g_fHudAheadNeedsGl = true; return glyph; }   // (hudwidget.cpp HudAhead)
#endif
    if (!atlas.uploaded() && !s_fRetried) { s_fRetried = true; std::printf("prompts: icon atlas %s on retry\n", atlas.upload() ? "loaded" : "not loaded"); }
#endif
#ifdef __WIIU__
    // (icons not loaded yet: the Wii U's own for the picture or two until they are)
    if (family != Family::PlayStation && !atlas.texture(family)) family = Family::WiiU;
#endif
    const auto uv = atlas.uv(family, button);
    const auto texture = atlas.texture(family);
    if (family != Family::PlayStation && texture && uv.valid) {
        glyph.kind = PROMPTGLYPH::Icon;
        glyph.tex = texture;
        glyph.u0 = uv.u0; glyph.v0 = uv.v0; glyph.u1 = uv.u1; glyph.v1 = uv.v1;
    } else {
        glyph.ch = cane::input::psGlyphFor(button);
        if (glyph.ch) glyph.kind = PROMPTGLYPH::Glyph;
    }
    return glyph;
}

PROMPTGLYPH PromptGlyphForBinding(int binding, Family family)
{
    if (family != Family::Keyboard) return PromptGlyphForButton(cane::input::fromGlfwBinding(binding), family);
    PROMPTGLYPH glyph;
    const auto& atlas = cane::input::promptAtlas();
    const auto uv = atlas.keyUV(cane::input::promptKeyForBinding(binding));
    if (atlas.keyboardTexture() && uv.valid) {
        glyph.kind = PROMPTGLYPH::Icon;
        glyph.tex = atlas.keyboardTexture();
        glyph.u0 = uv.u0; glyph.v0 = uv.v0; glyph.u1 = uv.u1; glyph.v1 = uv.v1;
    }
    return glyph;
}

PROMPTGLYPH PromptGlyphFor(char ch)
{
    PROMPTGLYPH original;
    original.ch = ch;
    const bool override = ch == s_chKeyOverride && s_chKeyOverride;
    if (override && s_familyOverride)
        return PromptGlyphForBinding(*s_familyOverride == Family::Keyboard ? s_keyOverride : s_padOverride, *s_familyOverride);
    if (g_pcinput.fAlwaysOriginalPs) return original;

    const Family family = PromptFamily();
    PROMPTGLYPH glyph;
    if (family == Family::Keyboard) {
        const int action = ActionFromGlyph(ch);
        if (action < 0) return original;
        int key = override ? s_keyOverride : PromptBinding(ch, action, false);
        if (action == PCA_Start && key == cane::settings::kKeyUnknown) key = GLFW_KEY_ESCAPE;
        glyph = PromptGlyphForBinding(key, family);
    } else {
        glyph = PromptGlyphForButton(ButtonForGlyph(ch), family);
    }
    return glyph.kind == PROMPTGLYPH::Original ? original : glyph;
}

std::string PromptLabelFor(char ch)
{
    const int a = ActionFromGlyph(ch);
    if (a < 0) return "";
    if (PromptFamily() == Family::Keyboard && !g_pcinput.fAlwaysOriginalPs) {
        int key = ch == s_chKeyOverride && s_chKeyOverride ? s_keyOverride : PromptBinding(ch, a, false);
        if (a == PCA_Start && key == cane::settings::kKeyUnknown) key = GLFW_KEY_ESCAPE;
        return PchzKeyName(key);
    }
    if (g_pcinput.fAlwaysOriginalPs)
    {
        static const char* const s_apsz[PCA_Max] = {"Up", "Down", "Left", "Right", "Square", "Circle", "Cross", "Triangle",
                                                    "Start", "Select", "L1", "R1", "L2", "R2", "L3", "R3"};
        return s_apsz[a];
    }
    return PromptButtonName(ButtonForGlyph(ch), PromptFamily());
}

std::string StrPromptFallbackText(const std::string& text)
{
    const bool keyboard = PromptFamily() == Family::Keyboard;
    if ((!keyboard && !sly2actions::profile.enabled) || g_pcinput.fAlwaysOriginalPs || text.find('&') == std::string::npos)
        return text;
    std::string result;
    result.reserve(text.size());
    char iconFont = 0;
    for (size_t i = 0; i < text.size(); ++i) {
        const char ch = text[i];
        if (ch == '&' && i + 1 < text.size()) {
            const char code = text[++i];
            if (code != '&') iconFont = code == '.' ? 0 : code;
            result += '&';
            result += code;
        } else if (iconFont && ActionFromGlyph(ch) >= 0 && PromptGlyphFor(ch).kind == PROMPTGLYPH::Original) {
            result += "&.[";
            const std::string label = PromptLabelFor(ch);
            for (char c : keyboard ? StrToGameText(label) : label) {
                if (c == '&') result += '&';
                result += c;
            }
            result += "]&";
            result += iconFont;
        } else {
            result += ch;
        }
    }
    return result;
}
