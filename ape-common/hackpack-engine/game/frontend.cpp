// The front end: GameApp vf24's (0x35fda8) states for the front end, the legal screens, the title and the main menu,
// new game / load (our saves), the language, and the start of the game in the FrontEnd level (its director: the
// street and the arcade). notes/FRONTEND.md has the states, their timings on the original and what is left.
#include <algorithm>
#include <chrono>
#include <ctime>
#include <functional>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <set>

#include <GLFW/glfw3.h>

#include "../ape/apefs.h"
#include "../ape/core.h"
#include "../ape/leveldef.h"
#include "../ape/tune.h"
#include "../middleware/sound.h"
#include "../ui/gui_render.h"
#include "../ui/gui_widget.h"
#include "hackpack_language.h"
#include "hackpack_settings.h"
#include "system_locale.h"
#include "director.h"
#include "freezescreen.h"
#include "game.h"
#include "touch.h"
#include "save.h"
#include "gui.h"
#include "minigame_mission.h"
#include "alterego.h"
#include "sparkrunner.h"
#include "systemcracker.h"
#include "qol.h"
#include "trophies/trophies.h"
#include "cloud.h"
#include "speedrun.h"
#if BENTLEY_AGL
#include "agl/agl.h"
#include "../world/hud3d.h"
#endif

namespace game {

// ---------------------------------------------------------------- the language
namespace {
// the game's table at 0x8adc0c: {code, name (the strings file), native name}; the strings files that exist in the
// archive (16) are the ones offered
using LangDef = cane::settings::HackpackLanguage;
using cane::settings::kHackpackLanguages;
Language g_language;

std::string lowerAlnum(const std::string& s) {
    std::string o;
    for (char c : s)
        if (std::isalnum(static_cast<unsigned char>(c))) o += char(std::tolower(static_cast<unsigned char>(c)));
    return o;
}

const LangDef* fromSetting(const std::string& setting) {
    const std::string want = lowerAlnum(setting);
    if (want.empty() || want == "auto") return nullptr;
    // aliases of the launcher's names
    static const struct { const char* alias; const char* strings; } aliases[] = {
        {"englishuk", "EnglishUk"}, {"spanishlatinamerica", "SpanishLtm"}, {"latamspanish", "SpanishLtm"},
        {"portuguesebrazil", "PortugueseBr"}, {"brazilianportuguese", "PortugueseBr"}};
    for (const auto& a : aliases)
        if (want == a.alias)
            for (const LangDef& l : kHackpackLanguages)
                if (!std::strcmp(l.strings, a.strings)) return &l;
    for (const LangDef& l : kHackpackLanguages)
        if (want == lowerAlnum(l.strings)) return &l;
    return nullptr;
}

const LangDef* fromLocale(const std::string& locale) {
    std::string lang = locale.substr(0, 2);
    if (lang == "nb" || lang == "nn") lang = "no";   // (Norwegian Bokmål / Nynorsk)
    const size_t us = locale.find_first_of("_-");
    const std::string region = us == std::string::npos ? "" : locale.substr(us + 1, 2);
    const LangDef* best = nullptr;
    for (const LangDef& l : kHackpackLanguages) {
        if (lang != l.code) continue;
        if (l.region && region == l.region) return &l;
        if (!l.region && !best) best = &l;
    }
    return best;
}
} // namespace

void Language_Init() {
    const LangDef* l = fromSetting(ape::Config().language);
    auto mounted = [](const LangDef* candidate) {
        return candidate && ape::Fs().Exists(std::string("GUI/Strings_") + candidate->strings + ".str");
    };
    if (!mounted(l)) {
        l = nullptr;
        for (const auto& locale : cane::systemLocales()) {
            const LangDef* candidate = fromLocale(locale);
            if (mounted(candidate)) {
                l = candidate;
                break;
            }
        }
    }
    if (!l) l = &kHackpackLanguages[0];
    g_language.index = l->index, g_language.strings = l->strings;
}
const Language& Language_Get() { return g_language; }

namespace {
// the languages the archive has strings for (the language menu's items)
std::vector<const LangDef*> availableLanguages() {
    std::vector<const LangDef*> v;
    for (const LangDef& l : kHackpackLanguages)
        if (ape::Fs().Exists(std::string("GUI/Strings_") + l.strings + ".str")) v.push_back(&l);
    return v;
}
// FUN_0033d3ec: the language picked (its strings loaded) and kept in Settings.ini [Language] Language
void setLanguage(const LangDef& l) {
    g_language.index = l.index, g_language.strings = l.strings;
    gui::Strings_Load(l.strings);
    cane::settings::HackpackSettings s;
    const std::filesystem::path dir = cane::path(ape::Config().userDir);
    cane::settings::loadHackpack(dir, s);
    s.game.language = l.strings;
    cane::settings::saveHackpack(dir, s);
    ape::TraceCall("Language_Set", "%s", l.strings);
}
} // namespace

std::vector<std::pair<std::string, std::string>> Language_Options() {
    std::vector<std::pair<std::string, std::string>> result;
    result.emplace_back("", qol::Text(qol::Txt::SystemDefault));
    for (const LangDef* language : availableLanguages())
        result.emplace_back(language->strings, language->label);
    return result;
}

void Language_Apply(const std::string& setting) {
    ape::Config().language = setting;
    Language_Init();
    gui::Strings_Load(Language_Get().strings);
    ape::TraceCall("Language_Set", "%s", Language_Get().strings);
}

// ---------------------------------------------------------------- the front end
namespace {
ape::TuneRef s_startScreens("Game.StartScreensEnabled");
ape::TuneRef s_languageSelect("Game.LanguageSelectEnabled");

// the legal screens (0x8ad650: per screen {delay, fade, duration, skippable after}; the paths 0xd05c40 with the
// language's suffix from 0xd05ba0 (Sony) / 0xd05bf0 (Epilepsy))
struct LegalTiming { float delay, fade, duration, skipAfter; };
const LegalTiming kLegal[4] = {{0.15f, 1.0f, 5.0f, 5.0f}, {0.15f, 1.0f, 5.0f, 2.35f}, {0.15f, 1.0f, 5.0f, 2.35f}, {0.15f, 1.0f, 5.0f, 2.35f}};
const char* sonySuffix(int lang) {
    static const char* t[] = {"EN", "FR", "IT", "DE", "ES", "NL", "PT", "FI", "SV", "DA", "NO", "PL", "RU", "EN",
                              "EN", "EN", "EN", "PT", "EN", "EN"};
    return lang >= 0 && lang < 20 ? t[lang] : "EN";
}
const char* epilepsySuffix(int lang) { return lang == 1 ? "FR" : lang == 4 ? "ES" : lang == 17 ? "PT" : "EN"; }

// ---------------------------------------------------------------- Options (state 13)
// The root (Game / Controls / Audio / Help: Common.3DElements.Options.Menu) and its pages (the HUD menu's states
// Options_Game / Options_Controls / Options_Audio / Options_MoveList; FUN_00332df0 switches them, FUN_0033e728 /
// FUN_0033db08 take left / right, FUN_0033b6f8 / FUN_0033c1bc show the values). The values are Settings.ini's (the
// PC options the launcher's Settings page writes too): the volumes, vibration, the camera's inversion; Brightness and
// Movie Volume (the game's own, no shared key) as extra keys. A slider moves by 1 / UI.Slider.NumSteps (20); its Tick
// at x = 220 x the value.
ape::TuneRef s_sliderSteps("UI.Slider.NumSteps");
struct OptionRow {
    const char* name;
    bool slider;
};
struct OptionsPage {
    const char* state;   // the HUD menu state and the 3DElements frame
    std::vector<OptionRow> rows;
};
const OptionsPage kOptionPages[] = {
    {"Options", {}},
    {"Options_Game", {{"Brightness", true}, {"Vibration", false}, {"VolumeSFX", true}, {"VolumeMusic", true}, {"ResetDefaults", false}}},
    {"Options_Controls", {{"CameraX", false}, {"CameraY", false}, {"Vibration", false}, {"ResetDefaults", false}}},
    {"Options_Audio", {{"VolumeSFX", true}, {"VolumeMusic", true}, {"VolumeVO", true}, {"VolumeMovie", true}, {"ResetDefaults", false}}},
    {"Options_MoveList", {}},
};
struct OptionsState {
    int page = 0;
    cane::settings::HackpackSettings settings;
    bool loaded = false, dirty = false;
};
OptionsState g_opt;

float extraFloat(const char* section, const char* key, float def) {
    if (const std::string* v = g_opt.settings.unknown.find(section, key)) return std::clamp(float(std::atof(v->c_str())) / 100.0f, 0.0f, 1.0f);
    return def;
}
void setExtraFloat(const char* section, const char* key, float v) {
    g_opt.settings.unknown.set(section, key, std::to_string(int(std::lround(std::clamp(v, 0.0f, 1.0f) * 100))));
}
// a row's value (sliders 0..1, switches 0 / 1)
float optionGet(const std::string& row) {
    const auto& sy = g_opt.settings.system;
    if (row == "Brightness") return extraFloat("Graphics", "Brightness", 0.5f);
    if (row == "VolumeSFX") return sy.soundEffectsVolume;
    if (row == "VolumeMusic") return sy.musicVolume;
    if (row == "VolumeVO") return sy.dialogueVolume;
    if (row == "VolumeMovie") return extraFloat("Audio", "Movie Volume", 1.0f);
    if (row == "Vibration") return sy.controllerVibration ? 1.0f : 0.0f;
    if (row == "CameraX") return sy.padInvertCameraX ? 1.0f : 0.0f;
    if (row == "CameraY") return sy.padInvertCameraY ? 1.0f : 0.0f;
    return 0;
}
void optionSet(const std::string& row, float v) {
    auto& sy = g_opt.settings.system;
    v = std::clamp(v, 0.0f, 1.0f);
    if (row == "Brightness") setExtraFloat("Graphics", "Brightness", v);
    else if (row == "VolumeSFX") sy.soundEffectsVolume = v;
    else if (row == "VolumeMusic") sy.musicVolume = v;
    else if (row == "VolumeVO") sy.dialogueVolume = v;
    else if (row == "VolumeMovie") setExtraFloat("Audio", "Movie Volume", v);
    else if (row == "Vibration") {
        sy.controllerVibration = v > 0.5f;
        ape::SetControllerVibration(sy.controllerVibration != 0);
    }
    else if (row == "CameraX") sy.padInvertCameraX = v > 0.5f;
    else if (row == "CameraY") sy.padInvertCameraY = v > 0.5f;
    else return;
    // (QoL: the volumes heard at once, as the PC options are)
    if (row == "VolumeSFX" || row == "VolumeMusic" || row == "VolumeVO") snd::SoundMgr_SetUserVolumes(sy.soundEffectsVolume, sy.musicVolume, sy.dialogueVolume);
#if BENTLEY_AGL
    // (the original's cellVideoOutSetGamma((1 - b) x 0.4 + 0.8) at once: agl.h SetBrightness)
    if (row == "Brightness") agl::SetBrightness(v);
#endif
    g_opt.dirty = true;
    ape::TraceCall("Options_Set", "%s %.2f", row.c_str(), v);
}
// the page's values into its widgets (the sliders' ticks, the switches' texts)
void optionsRefresh(const std::string& focused = std::string()) {
    const OptionsPage& pg = kOptionPages[g_opt.page];
    const std::string base = std::string("Common.3DElements.") + pg.state + ".Menu.";
    for (const OptionRow& r : pg.rows) {
        // the focused row's value marks: a slider's arrows, a switch's brackets / arrows (its SelectL / SelectR:
        // MenuOptionText's brackets on the Game page's Vibration, MenuOption's arrows on the Controls page; RPCS3
        // gui3_b "opt_d1": "<> On <>" on the focused Vibration)
        for (const char* arrow : {".SelectL", ".SelectR"})
            if (gui::Widget* a = gui::Gui_Find(base + r.name + arrow)) a->SetVisible(focused == r.name);
        if (r.slider) {
            if (gui::Widget* t = gui::Gui_Find(base + r.name + ".Tick")) t->position[0] = 220.0f * optionGet(r.name);
        } else if (gui::Widget* w = gui::Gui_Find(base + r.name)) {
            const bool on = optionGet(r.name) > 0.5f;
            if (!std::strcmp(r.name, "CameraX") || !std::strcmp(r.name, "CameraY")) w->SetString(on ? "Inverted" : "$STR_NORMAL");
            else w->SetString(on ? "$STR_ON" : "$STR_OFF");
        }
    }
}
void optionsReset() {
    const cane::settings::HackpackSettings def;
    for (const OptionRow& r : kOptionPages[g_opt.page].rows) {
        if (!std::strcmp(r.name, "ResetDefaults")) continue;
        float v = 1;
        if (!std::strcmp(r.name, "Brightness")) v = 0.5f;
        else if (!std::strcmp(r.name, "VolumeSFX")) v = def.system.soundEffectsVolume;
        else if (!std::strcmp(r.name, "VolumeMusic")) v = def.system.musicVolume;
        else if (!std::strcmp(r.name, "VolumeVO")) v = def.system.dialogueVolume;
        else if (!std::strcmp(r.name, "Vibration")) v = def.system.controllerVibration ? 1.0f : 0.0f;
        else if (!std::strcmp(r.name, "CameraX")) v = def.system.padInvertCameraX ? 1.0f : 0.0f;
        else if (!std::strcmp(r.name, "CameraY")) v = def.system.padInvertCameraY ? 1.0f : 0.0f;
        optionSet(r.name, v);
    }
}
void optionsSave() {
    if (!g_opt.dirty) return;
    const auto dir = cane::path(ape::Config().userDir);
    cane::settings::HackpackSettings current;
    cane::settings::loadHackpack(dir, current);
    const auto& edited = g_opt.settings.system;
    current.system.controllerVibration = edited.controllerVibration;
    current.system.soundEffectsVolume = edited.soundEffectsVolume;
    current.system.musicVolume = edited.musicVolume;
    current.system.dialogueVolume = edited.dialogueVolume;
    current.system.padInvertCameraX = edited.padInvertCameraX;
    current.system.padInvertCameraY = edited.padInvertCameraY;
    if (const auto* brightness = g_opt.settings.unknown.find("Graphics", "Brightness"))
        current.unknown.set("Graphics", "Brightness", *brightness);
    if (const auto* movie = g_opt.settings.unknown.find("Audio", "Movie Volume"))
        current.unknown.set("Audio", "Movie Volume", *movie);
    const bool ok = cane::settings::saveHackpack(dir, current);
    g_opt.dirty = !ok;
    ape::TraceCall("Options_Save", "%d", ok ? 1 : 0);
}

} // namespace

// the Options pages (the main menu's Options, the minigames' pause menu: game/pausemenu.cpp): the Game page at once
// (RPCS3, routes/options.json and gui3_b "pause_x1": the header "Options", Brightness / Vibration / SFX Volume / Music
// Volume / Reset Defaults; the root Game / Controls / Audio / Help is not shown from either)
// the menus' page change (GameApp::vf24 with a HUD menu state change pending: its sound slots +0x128bc8 / +0x128bd8,
// .TurnPage and .PauseMenu_Select; the main menu's Options and back from it, the pause menu's pages)
void menuPageSounds() {
    snd::SoundMgr_Play(".TurnPage");
    snd::SoundMgr_Play(".PauseMenu_Select");
}
// the Prompt HUD's buttons (FUN_002a2500 / FUN_002a2590: the HUD's accept / back sounds, +0x248 .Confirm / +0x24c
// .PauseMenu_Back): the notices, the overwrite and quit questions, the pause menu's Restart / Exit questions
void promptSound(bool accept) { snd::SoundMgr_Play(accept ? ".Confirm" : ".PauseMenu_Back"); }

void Options_Open(int page) {
    g_opt = OptionsState{};
    cane::settings::loadHackpack(cane::path(ape::Config().userDir), g_opt.settings);
    g_opt.loaded = true;
    g_opt.page = std::clamp(page, 0, int(sizeof kOptionPages / sizeof kOptionPages[0]) - 1);
}

bool Options_Update(const char* hud, gui::MenuNav& nav, std::string& navFrame, float dt, uint32_t pressed, uint32_t held) {
    if (!g_opt.loaded) Options_Open();
    const OptionsPage& pg = kOptionPages[g_opt.page];
    if (navFrame != pg.state) {
        navFrame = pg.state;
        if (const Hud* menu = Hud_Find(hud); menu && menu->menuState != pg.state) Hud_SetMenuState(hud, pg.state);
        const std::string base = std::string("Common.3DElements.") + pg.state;
        nav.focus = 0;
        if (g_opt.page == 1 && mission::Current()) {
            for (const char* frame : {".Data", ".Menu"})
                if (gui::Widget* group = gui::Gui_Find(base + frame))
                    for (const char* row : {"State", "Strength", "ARServer"})
                        if (gui::Widget* option = group->Child(row)) option->SetVisible(false);
        }
        if (g_opt.page == 1) qol::EnsureMoreRow(base);   // (QoL: the More Settings row under the Game page's rows)
        nav.Build(gui::Gui_Find(base + (g_opt.page == 0 ? ".Menu" : ".Data")));
        optionsRefresh();
    }
    // (QoL, game/qol.h) the More Settings page in this frame; back: the Game page with More Settings focused
    if (qol::MorePage_IsOpen()) {
        if (qol::MorePage_Update(nav, dt, pressed, held)) {
            const std::string base = std::string("Common.3DElements.") + pg.state;
            qol::EnsureMoreRow(base);
            nav.Build(gui::Gui_Find(base + ".Data"));
            for (size_t i = 0; i < nav.items.size(); ++i)
                if (nav.items[i]->name == "MoreSettings") nav.SetFocus(int(i), true);
            optionsRefresh();
        }
        return false;
    }
    const int r = nav.Update(dt, held, pressed);
    const std::string row = nav.items.empty() ? std::string() : nav.items[size_t(nav.focus)]->name;
    // (back from the Options page: .PauseMenu_Back, FUN_00340458 for the main menu's / FUN_003438a0 for the pause menu's)
    if (r == 2) snd::SoundMgr_Play(".PauseMenu_Back");
    if (g_opt.page == 0) {
        if (r == 2) {
            navFrame.clear();
            g_opt.loaded = false;
            return true;
        }
        if (r == 1) g_opt.page = row == "Game" ? 1 : row == "Controls" ? 2 : row == "Audio" ? 3 : row == "MoveList" ? 4 : 0;
        return false;
    }
    if (r == 2) {   // back (the settings saved)
        optionsSave();
        navFrame.clear();
        g_opt.loaded = false;
        return true;
    }
    bool slider = false;
    for (const OptionRow& o : pg.rows)
        if (row == o.name) slider = o.slider;
    static std::string shownFocus;
    if (row != shownFocus) shownFocus = row, optionsRefresh(row);
    const int dir = (pressed & ape::Pad_Right) ? 1 : (pressed & ape::Pad_Left) ? -1 : (r == 1 && ape::Mouse().clicked) ? 1 : 0;
    if (row == "MoreSettings") {
        if (r == 1) qol::MorePage_Open(std::string("Common.3DElements.") + pg.state, nav);
        return false;
    }
    // (the sounds, FUN_0033e728 / FUN_0033db08: a switch .PauseMenu_Toggle, a slider step .PauseMenu_Slider, a slider
    // already at its end .PauseMenu_Negative: GameApp's slots +0x128be0 / +0x128be4 / +0x128be8)
    if (row == "ResetDefaults" && r == 1) snd::SoundMgr_Play(".PauseMenu_Select"), optionsReset(), optionsRefresh(row);
    else if (dir && slider) {
        const int steps = std::max(1, s_sliderSteps->i ? s_sliderSteps->i : 20);
        const float was = optionGet(row);
        optionSet(row, was + float(dir) / float(steps));
        snd::SoundMgr_Play(optionGet(row) == was ? ".PauseMenu_Negative" : ".PauseMenu_Slider");
        optionsRefresh(row);
    } else if (dir && !row.empty() && row != "ResetDefaults") {   // (switches by left / right; × does nothing)
        optionSet(row, optionGet(row) > 0.5f ? 0.0f : 1.0f);
        snd::SoundMgr_Play(".PauseMenu_Toggle");
        optionsRefresh(row);
    }
    return false;
}

namespace {
constexpr int kSavesPerPage = 4;
struct SaveList {
    std::vector<save::SlotInfo> slots;
    std::vector<std::pair<gui::Widget*, bool>> hidden;
    gui::Widget* rows = nullptr;
    gui::Widget* details = nullptr;
    gui::Widget* footer = nullptr;
    gui::Widget* accept = nullptr;
    std::string header;
    bool fromPause = false;
    int page = 0;
    int deleteSlot = -1;
    int loadSlot = -1;
    // (ShadowNet, game/cloud.h) Triangle: upload the selected save; Select: the Cross-Saves entry (the cloud save,
    // downloaded into a free slot)
    enum class Cloud { None, Wait, AskUpload, AskDownload, Message } cloud = Cloud::None;
    int cloudSlot = -1;          // the upload's slot (-1: a download)
    int cloudRevision = 0;       // the cloud save's revision the player saw (0: none)
    gui::Widget* cloudHint = nullptr;
};

struct FrontEndState {
    bool started = false;
    // the legal screens (this+0x593.. textures, +0x597 the screen, +0x598 the alpha)
    gui::GuiTexture* legal[4] = {};
    int screen = 0;
    uint8_t legalAlpha = 0;
    // the screen fade (FUN_00337590: colour from -> to over a time)
    uint8_t fadeFrom[4] = {0, 0, 0, 0}, fadeTo[4] = {0, 0, 0, 0};
    float fadeTime = 0, fadeDuration = 0;
    // menus
    gui::MenuNav nav;
    std::string navFrame;
    SaveList saves;
    // the FrontEnd level's scripts
    bool levelReady = false;
    std::vector<LevelXmb> levelXmbs;
    // a message box (h_4151629e): open until cross
    bool messageBox = false;
    bool exitPrompt = false;   // (QoL) the main menu's Exit Game question
    bool trophyList = false;   // (QoL) the main menu's Trophies page (ape-common/trophies)
    bool credentialsPending = false;
    float cameraTimer = -1;   // TransitionInsideCamera -> OnCameraDone (the camera animation's time)
    std::set<std::string> notifyFlags;
};
FrontEndState g_fe;

// a message box open / closed: the HUD state 3's pause-screen blur and tint (FUN_00332df0 -> FUN_00332c14; closing:
// FUN_0033287c)
void setMessageBox(bool on) {
    if (g_fe.messageBox == on) return;
    g_fe.messageBox = on;
    if (on) ScreenFx_PauseOn();
    else ScreenFx_PauseOff();
#if BENTLEY_AGL
    // ShowSaveNotification requests the street prompt's outro before opening the notice.
    // The queued outro can draw its first pose while the modal suspends its animation.
    if (const Hud* icon = Hud_Find("FX_AutoSave"); icon && icon->shown) {
        world::Hud3D_PauseOutro("RightButtonInfoPrimary", on);
        if (on)
            if (gui::Widget* label = gui::Gui_Find("Common.3DElements.RightButtonInfoPrimary.Text.3DText_Msg"))
                label->SetString({});
    }
#endif
}


void startFade(const uint8_t from[4], const uint8_t to[4], float seconds) {
    std::memcpy(g_fe.fadeFrom, from, 4), std::memcpy(g_fe.fadeTo, to, 4);
    g_fe.fadeTime = 0, g_fe.fadeDuration = seconds;
}

// the notify flags ("AutosaveWarning": once per profile) beside the slots; the progression save: game/save.h
std::filesystem::path saveDir() { return SaveData_Root(); }
void loadNotifyFlags() {
    std::ifstream f(saveDir() / "notify.txt");
    for (std::string line; std::getline(f, line);)
        if (!line.empty()) g_fe.notifyFlags.insert(line);
}
void storeNotifyFlags() {
    std::error_code ec;
    std::filesystem::create_directories(saveDir(), ec);
    std::ofstream f(saveDir() / "notify.txt", std::ios::trunc);
    for (const std::string& s : g_fe.notifyFlags) f << s << "\n";
}

Director* manager() { return Director_Find("FrontEndManager"); }

// the FrontEnd level's directors and HUD (once its GUI scenes are built)
void levelSetup() {
    if (g_fe.levelReady) return;
    g_fe.levelReady = true;
    g_fe.levelXmbs = Level_LoadXmbs(FrontEnd_Level());
    Hud_Load(g_fe.levelXmbs);
    Director_Load(g_fe.levelXmbs);
    gui::Gui_SetAnchor3D(Hud_Anchor);
#if BENTLEY_AGL
    // the HUD's geometries and the text locators' projections (world/hud3d.cpp); BENTLEY_HUD3D_PREFAB_FX=1 (a dev
    // comparison switch, docs/HACKPACK_AUDIT.md B5): the HUD prefabs' own lights and emitters, as Sly 4's
    world::Hud3D_Install(std::getenv("BENTLEY_HUD3D_PREFAB_FX") != nullptr);
#endif
    Director_SetBroadcast([](const std::string& group, const std::string& ev, const ape::XmbNode& action, int sender) {
        ape::TraceCall("Director_Broadcast", "%s %s", group.c_str(), ev.c_str());
        if (sc::Broadcast(group, ev, action, sender)) return;   // the minigame's (System Cracker: warps, the win)
        if (ae::Broadcast(group, ev, action)) return;   // (Alter Ego's)
        if (sr::Broadcast(group, ev, action)) return;   // (Spark Runner's: the magnetic fences)
        if (ev == "CheckCredentials") g_fe.credentialsPending = true;   // (the PSN check: the ShadowNet notice, game/cloud.h)
#if BENTLEY_AGL
        FrontEndMechanic_Broadcast(ev, action);   // the cameras, the locations, the entities' visibility
#else
        if (ev == "TransitionInsideCamera") g_fe.cameraTimer = 2.0f;    // (no world: the camera move's time)
#endif
    });
    Director_SetMessageBox([](const std::string& msg, const std::string& cont) {
        setMessageBox(true);
        Hud_Show("Prompt");
        if (gui::Widget* d = gui::Gui_Find("Common.3DElements.Prompt.Desc.Text.Msg")) d->SetString(msg);
        if (gui::Widget* b = gui::Gui_Find("Common.3DElements.Prompt.Button.Text.Msg")) b->SetString("$BUTTON_X " + cont);
    });
    Director_SetNotifyFlags([](const std::string& flag, int set) {
        if (set < 0) return g_fe.notifyFlags.count(flag) != 0;
        if (set) g_fe.notifyFlags.insert(flag);
        else g_fe.notifyFlags.erase(flag);
        storeNotifyFlags();
        return set != 0;
    });
    loadNotifyFlags();
#if BENTLEY_AGL
    snd::SoundMgr_SetCulling(false);   // (C8e1b48::vf5c: no 3D cut-off in the FrontEnd)
    FrontEndMechanic_Start(FrontEnd_Level(), g_fe.levelXmbs);   // the world: Bentley's Arcade and its street
#endif
    // the control script (C8e1b48 vf5c: started, then FrontEndIntro at once: RPCS3 traces its SpawnEntity actions in the
    // level's first frame, with IndoorEntities')
    if (Director* d = manager()) d->ChangeState("start"), d->ChangeState("FrontEndIntro");
}

// the director's button events (the HUD / director input: OnButtonX / Circle / Triangle / Square / Start)
void directorButtons(uint32_t pressed) {
    Director* d = manager();
    if (!d || g_fe.messageBox) return;
    static const struct { uint32_t bit; const char* ev; } map[] = {
        {ape::Pad_Cross, "OnButtonX"}, {ape::Pad_Circle, "OnButtonCircle"}, {ape::Pad_Triangle, "OnButtonTriangle"},
        {ape::Pad_Square, "OnButtonSquare"}, {ape::Pad_Start, "OnButtonStart"}, {ape::Pad_L1, "OnButtonL1"}, {ape::Pad_R1, "OnButtonR1"}};
    for (const auto& m : map)
        if (pressed & m.bit) d->Event(m.ev);
}

// the main menu (state 8: the HUD menu "MainPauseMenu", state "Main")
void showMainMenu(bool on) {
    if (on) {
        Hud_SetMenuState("MainPauseMenu", "Main");
        Hud_Show("MainPauseMenu");
        Hud_Show("LeftButton", "$STR_BACK $BUTTON_CIRCLE");
        Hud_Show("RightButton", "$BUTTON_X $STR_ENTER");
        // (QoL, game/qol.h) Exit Game under the menu's rows, 70 apart as they are
        if (gui::Widget* m = gui::Gui_Find("FrontEnd.3DElements.MainPauseMenu.Menu.Menu")) {
            float y = 0;
            for (auto& c : m->children)
                if (c->takeFocus && c->visible && c->name != "ExitGame" && c->name != "Trophies") y = std::max(y, c->position[1]);
            // (QoL) Trophies (ape-common/trophies) under Options, then Exit Game
            if (ape::trophies::Initialized()) {
                gui::Widget* t = m->Child("Trophies");
                if (!t)
                    if (gui::Widget* tmpl = m->Child("Options")) {
                        t = gui::Gui_CloneChild(*tmpl, m, "Trophies");
                        t->wrap = std::max(t->wrap, 1000.0f);
                        t->focused = false;
                    }
                if (t) {
                    t->position[1] = y + 70.0f;
                    t->SetString(ape::trophies::MenuLabel());
                    y += 70.0f;
                }
            }
            qol::EnsureExitRow(m, "Options", y + 70.0f);
            // the longer page on the board the original's way: the HUD's size for a list that long (ape::Hud_FitMenuState;
            // the same rows 70 apart as Options_Game's five, which the definition gives the "B" board)
            ape::Hud_FitMenuState("MainPauseMenu", "Main");
        }
        g_fe.nav.Build(gui::Gui_Find("FrontEnd.3DElements.MainPauseMenu.Menu"));
    } else {
        Hud_Hide("MainPauseMenu");
        Hud_Hide("LeftButton");
        Hud_Hide("RightButton");
    }
}

constexpr const char* kSavePage = "Common.3DElements.Options_Game";

std::string saveDate(std::filesystem::file_time_type modified) {
    if (modified == std::filesystem::file_time_type::min()) return {};
    using namespace std::chrono;
    const auto stamp = time_point_cast<system_clock::duration>(modified - decltype(modified)::clock::now() + system_clock::now());
    const std::time_t seconds = system_clock::to_time_t(round<std::chrono::seconds>(stamp));
    const auto* time = std::localtime(&seconds);
    if (!time) return {};
    char date[32];
    return std::strftime(date, sizeof date, "%Y-%m-%d %H:%M", time) ? date : std::string();
}

std::string saveSlotTitle(int slot) {
    const char* format = gui::Strings_Get(ape::HashName("STR_SAVE_SUBTITLE"));
    std::string title = format ? format : "Save File #%d";
    if (const size_t number = title.find("%d"); number != std::string::npos)
        title.replace(number, 2, std::to_string(slot + 1));
    return title;
}

void saveListDetails() {
    auto& list = g_fe.saves;
    if (list.slots.empty()) {
        list.details->SetString({});
        list.accept->SetVisible(false);
        Hud_Hide("RightButton");
        return;
    }
    const auto& slot = list.slots[size_t(list.page * kSavesPerPage + g_fe.nav.focus)];
    list.accept->SetVisible(slot.readable);
    if (!slot.readable) {
        list.details->SetString(qol::Text(qol::Txt::UnreadableSave));
    } else {
        std::string detail = slot.details;
        size_t end = detail.rfind('\n');
        for (int arcade : {1, 0, 2}) {
            if (end == std::string::npos || end == 0) break;
            detail.insert(end, std::string("\n") + qol::Text(qol::Txt::Stages) + " " + std::to_string(slot.stages[arcade]) +
                               "    " + qol::Text(qol::Txt::Challenges) + " " + std::to_string(slot.challenges[arcade]));
            end = detail.rfind('\n', end - 1);
        }
        list.details->SetString(detail);
    }
    // Keep long translations inside the panel above the Load prompt.
    constexpr float width = 405, height = 300, preferredScale = 0.68f;
    float textWidth = 0, textHeight = 0;
    gui::Label_Measure(*list.details, &textWidth, &textHeight);
    const float fitWidth = width / std::max(textWidth, 1.0f);
    const float fitHeight = height / std::max(textHeight, 1.0f);
    list.details->scale[0] = list.details->scale[1] = std::min({preferredScale, fitWidth, fitHeight});
    if (!list.fromPause)
        Hud_Show("RightButton", std::string("$BUTTON_SQUARE ") + qol::Text(qol::Txt::DeleteSave));
}

void saveListPage(int page, int focus) {
    auto& list = g_fe.saves;
    const int last = list.slots.empty() ? 0 : (int(list.slots.size()) - 1) / kSavesPerPage;
    list.page = std::clamp(page, 0, last);
    for (int i = 0; i < kSavesPerPage; ++i) {
        auto& row = *list.rows->children[size_t(i)];
        const size_t index = size_t(list.page * kSavesPerPage + i);
        row.SetVisible(index < list.slots.size());
        if (!row.visible) continue;
        const auto& slot = list.slots[index];
        const std::string progress = slot.readable ? "  " + std::to_string(slot.percent) + "%" : "  !";
        row.SetString(saveSlotTitle(slot.slot) + progress + "\n" + saveDate(slot.modified));
        float width = 0, height = 0;
        gui::Label_Measure(row, &width, &height);
        row.scale[0] = row.scale[1] = width > 0 ? std::min(0.72f, 345.0f / width) : 0.72f;
    }
    g_fe.nav.focus = focus;
    g_fe.nav.Build(list.rows);
    list.footer->position[1] = list.slots.empty() ? 0.0f : 340.0f;
    if (list.slots.empty()) list.footer->SetString(qol::Text(qol::Txt::NoSaves));
    else if (last == 0) list.footer->SetString({});
    else list.footer->SetString((list.page ? std::string("$BUTTON_LTRIG1 ") : std::string()) +
                                std::to_string(list.page + 1) + " - " + std::to_string(last + 1) +
                                (list.page < last ? " $BUTTON_RTRIG1" : ""));
    saveListDetails();
    ape::TraceCall("Save_List", "%zu saves page %d/%d @%d", list.slots.size(), list.page + 1, last + 1, ape::Frame());
}

bool saveListOpen(bool fromPause = false) {
    auto& list = g_fe.saves;
    auto* page = gui::Gui_Find(kSavePage);
    auto* data = page ? page->Child("Data") : nullptr;
    auto* menu = page ? page->Child("Menu") : nullptr;
    auto* header = page ? page->Find("Header.Msg") : nullptr;
    auto* label = data ? data->Child("Vibration") : nullptr;
    if (!label || !menu || !header) return false;
    list.fromPause = fromPause;
    if (fromPause) {
        Hud_Hide("RightButton");
    } else {
        Hud_SetMenuState("MainPauseMenu", "Options_Game");
        Hud_Show("MainPauseMenu");
        Hud_Show("LeftButton", "$STR_BACK $BUTTON_CIRCLE");
    }
    list.header = header->string;
    header->SetString("$STR_LOAD_GAME");
    list.rows = data->Child("SaveSlots");
    if (!list.rows) {
        gui::Widget frame;
        list.rows = gui::Gui_CloneChild(frame, data, "SaveSlots");
        auto makeLabel = [&](const std::string& name, float x, float y, float scale, bool focus) {
            auto* w = gui::Gui_CloneChild(*label, list.rows, name);
            w->position[0] = x;
            w->position[1] = y;
            w->scale[0] = w->scale[1] = scale;
            w->wrap = 0;
            w->leading = 0.8f;
            w->takeFocus = focus;
            if (!focus) {
                w->align &= 0x0f;
                gui::Gui_ClearChildren(w);
            }
            return w;
        };
        for (int i = 0; i < kSavesPerPage; ++i)
            makeLabel("Save" + std::to_string(i), -385, 82.0f * i, 0.72f, true);
        makeLabel("SaveDetails", 24, -20, 0.68f, false);
        makeLabel("SaveFooter", -385, 340, 0.72f, false);
        makeLabel("SaveLoad", 24, 340, 0.72f, false)->SetString("$BUTTON_X $STR_LOAD_GAME");
        makeLabel("SaveCloud", -385, 392, 0.6f, false);
    }
    list.cloudHint = list.rows->Child("SaveCloud");
    if (list.cloudHint)
        list.cloudHint->SetString(std::string("$BUTTON_TRIANGLE ") + qol::Text(qol::Txt::UploadToCloud) + "      $BUTTON_SELECT " +
                                  qol::Text(qol::Txt::CrossSaves));
    list.details = list.rows->Child("SaveDetails");
    list.footer = list.rows->Child("SaveFooter");
    list.accept = list.rows->Child("SaveLoad");
    for (auto* f : {data, menu})
        for (auto& w : f->children)
            if (w.get() != list.rows) list.hidden.emplace_back(w.get(), w->visible), w->SetVisible(false);
    list.rows->SetVisible(true);
    list.slots = save::Slots();
    saveListPage(0, 0);
    return true;
}

void saveListClose() {
    auto& list = g_fe.saves;
    list.rows->SetVisible(false);
    for (auto& row : list.rows->children)
        if (row->takeFocus) row->SetVisible(false);
    for (auto [w, visible] : list.hidden) w->SetVisible(visible);
    if (auto* header = gui::Gui_Find(std::string(kSavePage) + ".Header.Msg")) header->SetString(list.header);
    list = SaveList{};
}

void savePrompt(qol::Txt text, int slot = -1) {
    setMessageBox(true);
    Hud_Show("Prompt");
    if (auto* desc = gui::Gui_Find("Common.3DElements.Prompt.Desc.Text.Msg")) {
        std::string message = qol::Text(text);
        if (slot >= 0) message += "\n" + saveSlotTitle(slot);
        desc->SetString(message);
    }
    if (auto* buttons = gui::Gui_Find("Common.3DElements.Prompt.Button.Text.Msg"))
        buttons->SetString(slot >= 0 ? "$BUTTON_X $STR_YES $BUTTON_CIRCLE $STR_NO" : "$BUTTON_X $STR_CONTINUE");
}

uint32_t saveMenuPressed(uint32_t pressed, uint32_t allowed) {
    const auto& m = ape::Mouse();
    if (!m.inside || (!m.clicked && !m.rightClicked)) return pressed;
    if (m.rightClicked) return allowed & ape::Pad_Circle;
    // A mouse button can also be bound to a pad action. The clicked menu target takes precedence.
    for (const auto& target : gui::Prompt_Hits())
        if ((target.buttons & allowed) && m.x >= target.x0 && m.x <= target.x1 && m.y >= target.y0 && m.y <= target.y1)
            return target.buttons & allowed;
    return 0;
}

void saveListPrompt(qol::Txt message, int slot = -1) {
    g_fe.saves.rows->SetVisible(false);
#if BENTLEY_AGL
    if (g_fe.saves.fromPause) world::Hud3D_SetVisible("PauseMenu", false);
#endif
    Hud_Hide("LeftButton");
    Hud_Hide("RightButton");
    savePrompt(message, slot);
}

// ---- Cross-Saves on the Load screen (game/cloud.h)
void cloudPrompt(const std::string& message, const char* buttons) {
    auto& list = g_fe.saves;
    if (list.rows) list.rows->SetVisible(false);
#if BENTLEY_AGL
    if (list.fromPause) world::Hud3D_SetVisible("PauseMenu", false);
#endif
    Hud_Hide("LeftButton");
    Hud_Hide("RightButton");
    setMessageBox(true);
    Hud_Show("Prompt");
    if (auto* desc = gui::Gui_Find("Common.3DElements.Prompt.Desc.Text.Msg")) desc->SetString(message);
    if (auto* b = gui::Gui_Find("Common.3DElements.Prompt.Button.Text.Msg")) b->SetString(buttons);
}
std::string cloudFill(qol::Txt t, const std::string& value) {
    std::string text = qol::Text(t);
    if (const size_t at = text.find("%s"); at != std::string::npos) text.replace(at, 2, value);
    return text;
}
std::string cloudMetaText(const cloud::Meta& m) {
    return m.summary + "  (" + m.date + ")";
}
void cloudMessage(const std::string& text) {
    g_fe.saves.cloud = SaveList::Cloud::Message;
    cloudPrompt(text, "$BUTTON_X $STR_CONTINUE");
}
void cloudStart(int slot) {
    auto& list = g_fe.saves;
    if (const std::string why = cloud::Unavailable(); !why.empty()) {
        snd::SoundMgr_Play(".PauseMenu_Negative");
        cloudMessage(why);
        return;
    }
    list.cloudSlot = slot;
    list.cloud = SaveList::Cloud::Wait;
    cloudPrompt(qol::Text(qol::Txt::CloudWait), "$BUTTON_CIRCLE $STR_BACK");
    cloud::FetchMeta();
}
void saveListRestore();
PauseLoadAction cloudUpdate(uint32_t pressed) {
    auto& list = g_fe.saves;
    using C = SaveList::Cloud;
    if (list.cloud == C::Wait) {
        cloud::Result r;
        if (!cloud::Poll(r)) {
            // (Back while waiting: the request is dropped, its answer ignored; a download is let finish, it writes a slot)
            if (cloud::Running() != cloud::Op::Download && (saveMenuPressed(pressed, ape::Pad_Circle) & ape::Pad_Circle)) {
                promptSound(false);
                cloud::Cancel();
                list.cloud = C::None;
                setMessageBox(false);
                Hud_Hide("Prompt");
                saveListRestore();
            }
            return PauseLoadAction::Stay;
        }
        if (r.op == cloud::Op::Meta) {
            if (!r.ok) return cloudMessage(r.message), PauseLoadAction::Stay;
            if (list.cloudSlot >= 0) {
                list.cloudRevision = r.meta.exists ? r.meta.revision : 0;
                list.cloud = C::AskUpload;
                std::string text = r.meta.exists ? std::string(qol::Text(qol::Txt::CloudReplace)) + "\n" + cloudMetaText(r.meta) + "\n" : std::string();
                cloudPrompt(text + cloudFill(qol::Txt::CloudUploadAsk, saveSlotTitle(list.cloudSlot)), "$BUTTON_X $STR_YES $BUTTON_CIRCLE $STR_NO");
            } else if (!r.meta.exists) {
                cloudMessage(qol::Text(qol::Txt::CloudNoSave));
            } else {
                list.cloud = C::AskDownload;
                const int slot = cloud::DownloadSlot();
                const std::string ask = slot >= 0 ? cloudFill(qol::Txt::CloudDownloadAsk, saveSlotTitle(slot))
                                                  : cloudFill(qol::Txt::CloudSlotsFull, saveSlotTitle(0));
                cloudPrompt(std::string(qol::Text(qol::Txt::CrossSaves)) + ": " + cloudMetaText(r.meta) + "\n" + ask,
                            "$BUTTON_X $STR_YES $BUTTON_CIRCLE $STR_NO");
            }
        } else if (r.op == cloud::Op::Upload) {
            if (r.conflict) {   // (the cloud save changed meanwhile: shown again)
                list.cloudRevision = r.meta.revision;
                list.cloud = C::AskUpload;
                cloudPrompt(std::string(qol::Text(qol::Txt::CloudReplace)) + "\n" + cloudMetaText(r.meta) + "\n" +
                                cloudFill(qol::Txt::CloudUploadAsk, saveSlotTitle(list.cloudSlot)),
                            "$BUTTON_X $STR_YES $BUTTON_CIRCLE $STR_NO");
            } else {
                cloudMessage(r.message);
            }
        } else if (r.op == cloud::Op::Download) {
            list.slots = save::Slots();
            cloudMessage(r.ok ? cloudFill(qol::Txt::CloudDownloaded, saveSlotTitle(r.slot)) : r.message);
        }
        return PauseLoadAction::Stay;
    }
    pressed = saveMenuPressed(pressed, ape::Pad_Cross | ape::Pad_Circle);
    if (!(pressed & (ape::Pad_Cross | ape::Pad_Circle))) return PauseLoadAction::Stay;
    const bool yes = (pressed & ape::Pad_Cross) != 0;
    promptSound(yes);
    if (yes && list.cloud == C::AskUpload) {
        list.cloud = C::Wait;
        cloudPrompt(qol::Text(qol::Txt::CloudWait), "$BUTTON_CIRCLE $STR_BACK");
        cloud::Upload(list.cloudSlot, list.cloudRevision);
        return PauseLoadAction::Stay;
    }
    if (yes && list.cloud == C::AskDownload) {
        list.cloud = C::Wait;
        cloudPrompt(qol::Text(qol::Txt::CloudWait), "");
        cloud::Download();
        return PauseLoadAction::Stay;
    }
    list.cloud = C::None;
    setMessageBox(false);
    Hud_Hide("Prompt");
    saveListRestore();
    return PauseLoadAction::Stay;
}

void saveListRestore() {
    auto& list = g_fe.saves;
    list.slots = save::Slots();
    if (!list.fromPause) Hud_Show("MainPauseMenu");
#if BENTLEY_AGL
    if (list.fromPause) world::Hud3D_SetVisible("PauseMenu", true);
#endif
    list.rows->SetVisible(true);
    Hud_Show("LeftButton", "$STR_BACK $BUTTON_CIRCLE");
    saveListPage(list.page, std::min(g_fe.nav.focus, std::max(0, int(list.slots.size()) - 1 - list.page * kSavesPerPage)));
}

PauseLoadAction saveListUpdate(float dt, uint32_t pressed, uint32_t held) {
    auto& list = g_fe.saves;
    if (list.cloud != SaveList::Cloud::None) return cloudUpdate(pressed);
    if (g_fe.messageBox) {
        pressed = saveMenuPressed(pressed, ape::Pad_Cross | ape::Pad_Circle);
        if (!(pressed & (ape::Pad_Cross | ape::Pad_Circle))) return PauseLoadAction::Stay;
        const bool yes = (pressed & ape::Pad_Cross) != 0;
        promptSound(yes);
        setMessageBox(false);
        Hud_Hide("Prompt");
        const int loadSlot = list.loadSlot;
        const int deleteSlot = list.deleteSlot;
        list.loadSlot = list.deleteSlot = -1;
        if (yes && loadSlot >= 0) {
            if (save::Load(loadSlot)) return PauseLoadAction::Loaded;
            saveListPrompt(qol::Txt::UnreadableSave);
            return PauseLoadAction::Stay;
        }
        if (yes && deleteSlot >= 0 && !save::DeleteSlot(deleteSlot)) {
            saveListPrompt(qol::Txt::SaveFailed);
            return PauseLoadAction::Stay;
        }
        list.slots = save::Slots();
        if (!list.fromPause) Hud_Show("MainPauseMenu");
#if BENTLEY_AGL
        if (list.fromPause) world::Hud3D_SetVisible("PauseMenu", true);
#endif
        list.rows->SetVisible(true);
        Hud_Show("LeftButton", "$STR_BACK $BUTTON_CIRCLE");
        saveListPage(list.page, g_fe.nav.focus);
        return PauseLoadAction::Stay;
    }

    pressed = saveMenuPressed(pressed, ape::Pad_L1 | ape::Pad_R1 | ape::Pad_Square | ape::Pad_Circle | ape::Pad_Cross | ape::Pad_Triangle |
                                           ape::Pad_Select);
    if (pressed & ape::Pad_Circle) {
        snd::SoundMgr_Play(".PauseMenu_Back");
        menuPageSounds();
        return PauseLoadAction::Back;
    }
    if ((pressed & ape::Pad_L1) && list.page > 0) {
        saveListPage(list.page - 1, 0);
        return PauseLoadAction::Stay;
    }
    if ((pressed & ape::Pad_R1) && size_t((list.page + 1) * kSavesPerPage) < list.slots.size()) {
        saveListPage(list.page + 1, 0);
        return PauseLoadAction::Stay;
    }
    if (pressed & ape::Pad_Select) {   // (Cross-Saves: the cloud save into a free slot; works with no local saves too)
        cloudStart(-1);
        return PauseLoadAction::Stay;
    }
    if (list.slots.empty()) return PauseLoadAction::Stay;
    const int focus = g_fe.nav.focus;
    const int action = g_fe.nav.Update(dt, held, pressed);
    const auto& selected = list.slots[size_t(list.page * kSavesPerPage + g_fe.nav.focus)];
    if (pressed & ape::Pad_Triangle) {
        if (selected.readable) cloudStart(selected.slot);
        else snd::SoundMgr_Play(".PauseMenu_Negative");
    } else if (!list.fromPause && (pressed & ape::Pad_Square)) {
        list.deleteSlot = selected.slot;
        saveListPrompt(qol::Txt::DeleteSaveConfirm, selected.slot);
    } else if (action == 1) {
        if (selected.readable && list.fromPause) {
            list.loadSlot = selected.slot;
            saveListPrompt(qol::Txt::LoadSaveConfirm, selected.slot);
        } else if (selected.readable && save::Load(selected.slot)) {
            promptSound(true);
            return PauseLoadAction::Loaded;
        } else {
            snd::SoundMgr_Play(".PauseMenu_Negative");
            saveListPrompt(qol::Txt::UnreadableSave);
        }
    } else if (focus != g_fe.nav.focus) {
        saveListDetails();
    }
    return PauseLoadAction::Stay;
}

void startFromMenu(GameApp& app, bool loaded, bool fromPause = false) {
    showMainMenu(false);
    if (Director* d = manager()) {
        d->vars.ints[ape::HashName("loadFromSave")] = loaded ? 1 : 0;
        d->vars.ints[ape::HashName("unlocked")] = License_IsFull() ? 1 : 0;
    }
    app.SetState(0, 1);
    app.SetState(1, 2);
    app.SetState(2, 0);
    if (Director* d = manager()) {
        if (fromPause) {
            d->vars.ints[ape::HashName("Location")] = ape::HashName("outsideStart");
            d->ChangeState("RestartLoad");
            d->ChangeState("Outside");
        } else {
            d->Event("OnGameStart");
            if (!loaded) speedrun::NewGameStarted();   // (speedrunner mode: the timer starts with New Game)
        }
    }
}

// one pass of the state machine; true: done for this frame (the original's "return 1"), false: run again
bool step(GameApp& app, float dt, uint32_t pressed, uint32_t held) {
    const int l1 = app.State(1), l2 = app.State(2), l3 = app.State(3);
    const float t3 = app.stateTime[3];
    if (app.State(0) == 1) return true;   // in the game: the FrontEnd level's director runs the street / arcade
    switch (l1) {
    case 0:
        app.SetState(1, 1);
        return false;
    case 1:   // the game's settings (a PS3 save: "Sly4HackPack" system data; ours are Settings.ini, read at start)
        if (l2 == 0) {
            app.SetState(2, 1);
            return true;
        }
        if (l2 == 1) {   // FUN_0007b470: none (3) -> 3
            app.SetState(2, 3);
            return true;
        }
        if (l2 == 3) {   // FUN_0033d3ec(language), then the language menu or the legal screens
            app.SetState(1, s_languageSelect->b || ape::Config().languageMenu ? 3 : 5);
            return true;
        }
        return true;
    case 2:
        app.SetState(1, 5);
        return true;
    case 3: {   // the language menu (FUN_00340458: FrontEnd.Menus.Language, Menu.Item cloned into Menu.Items as Item00..;
                // Game.LanguageSelectEnabled, off in the shipped tuning: --language-menu): × picks, then the legal screens
        gui::Widget* frame = gui::Gui_Find("FrontEnd.Menus.Language");
        gui::Widget* items = frame ? frame->Find("Menu.Items") : nullptr;
        gui::Widget* item = frame ? frame->Find("Menu.Item") : nullptr;
        if (!frame || !items || !item) {
            app.SetState(1, 5);
            return true;
        }
        const std::vector<const LangDef*> langs = availableLanguages();
        if (g_fe.navFrame != "Language") {
            g_fe.navFrame = "Language";
            gui::Gui_ClearChildren(items);
            // the USA executable's four in a column (64 apart); more in two columns
            const int n = int(langs.size()), cols = n > 4 ? 2 : 1, rows = (n + cols - 1) / cols;
            int focus = 0;
            for (int i = 0; i < n; ++i) {
                char name[16];
                std::snprintf(name, sizeof name, "Item%02d", i);
                gui::Widget* w = gui::Gui_CloneChild(*item, items, name);
                if (!w) continue;
                w->visible = true;
                w->position[0] = cols == 1 ? 0.0f : (i / rows == 0 ? -150.0f : 150.0f);
                w->position[1] = cols == 1 ? -105.0f + float(i) * 70.0f : -200.0f + float(i % rows) * 52.0f;   // (from the centre of Items)
                if (gui::Widget* label = w->Find("Name")) {
                    label->SetString(langs[size_t(i)]->label);
                    if (cols > 1) label->scale[0] *= 0.7f, label->scale[1] *= 0.7f;
                }
                if (langs[size_t(i)]->strings == std::string(Language_Get().strings)) focus = i;
            }
            frame->SetVisible(true);
            g_fe.nav.focus = focus;
            g_fe.nav.Build(items);
        }
        const int r = g_fe.nav.Update(dt, held, pressed);
        if (r == 1 && !g_fe.nav.items.empty()) {
            const std::string pick = g_fe.nav.items[size_t(g_fe.nav.focus)]->name;
            const int i = std::atoi(pick.c_str() + 4);
            if (i >= 0 && i < int(langs.size())) setLanguage(*langs[size_t(i)]);
            frame->SetVisible(false);
            g_fe.navFrame.clear();
            app.SetState(1, 5);
        }
        return true;
    }
    case 5:   // the legal screens
        if (l2 == 0) {
            if (!s_startScreens->b) {
                snd::SoundMgr_Pause(false);
                app.SetState(1, 7);
                return false;
            }
            snd::SoundMgr_Pause(true);
            const int lang = Language_Get().index;
            const std::string paths[4] = {"GUI/Screens/ESRB.tga", std::string("GUI/Screens/Epilepsy_") + epilepsySuffix(lang) + ".tga",
                                          std::string("GUI/Screens/Sony_") + sonySuffix(lang) + ".tga", "GUI/Screens/Sanzaru.tga"};
            for (int i = 0; i < 4; ++i) {
                ape::TraceCall("Texture_Load", "%s @%d", paths[i].c_str(), ape::Frame());
                g_fe.legal[i] = gui::Texture_Get(paths[i]);
            }
            g_fe.screen = 0;
            app.SetState(2, 1);
            return false;
        }
        if (l2 == 1) {
            const LegalTiming& tm = kLegal[g_fe.screen];
            switch (l3) {
            case 0:
                // the full game (the license) skips the ESRB screen (FUN_002c224c)
                if (License_IsFull() && g_fe.screen == 0) g_fe.screen = 1;
                ape::TraceCall("Gui_SetClearColour", "00000000");
                app.SetState(3, 1);
                return false;
            case 1:
                g_fe.legalAlpha = 0;
                if (t3 >= tm.delay) {
                    app.SetState(3, 2);
                    return false;
                }
                return true;
            case 2:
                g_fe.legalAlpha = uint8_t(std::min(255.0f, t3 * 255.0f / tm.fade));
                if (tm.fade <= t3) app.SetState(3, 3);
                return true;
            case 3: {
                g_fe.legalAlpha = 255;
                const bool skip = (pressed & (ape::Pad_Cross | ape::Pad_Circle | ape::Pad_Square | ape::Pad_Triangle | ape::Pad_Start)) != 0 ||
                                  touch::Tapped();   // (touch play: a tap skips as a button does)
                if (tm.duration - tm.fade < t3 || (tm.skipAfter < t3 && skip)) {
                    ape::TraceCall("Gui_SetClearColour", "00000000");
                    app.SetState(3, 4);
                }
                return true;
            }
            case 4:
                if (t3 < tm.fade) {
                    g_fe.legalAlpha = uint8_t((tm.fade - t3) * 255.0f / tm.fade);
                } else {
                    g_fe.legalAlpha = 0;
                    app.SetState(3, 5);
                }
                return true;
            case 5:
                if (g_fe.screen + 1 < 4) {
                    app.SetState(3, 0);
                    ++g_fe.screen;
                    return false;
                }
                app.SetState(2, 2);
                return false;
            }
            return true;
        }
        // 2: done
        for (auto& t : g_fe.legal) t = nullptr;
        app.SetState(1, 6);
        return false;
    case 6: {   // the title's start: the sound back, a fade from black (1 s)
        app.SetState(1, 7);
        // (vf24's enter of state 7: the USA build's copyright line; a European build keeps the scene's)
        if (gui::Widget* c = gui::Gui_Find("FrontEnd.3DElements.MainMenu.Copyright.Msg")) c->SetString("$STR_MAINMENU_COPYRIGHT_US");
        snd::SoundMgr_Pause(false);
        const uint8_t black[4] = {0, 0, 0, 255}, clear[4] = {0, 0, 0, 0};
        startFade(black, clear, 1.0f);
        // the FrontEnd level's intro (its director, in FrontEndIntro since the level start, activated)
        if (Director* d = manager()) d->Event("OnActivate");
        return true;
    }
    case 7: {   // the title: START at the title (the director's "Title") opens the main menu
        if (gui::Widget* prompt = gui::Gui_Find("FrontEnd.3DElements.MainMenu.Start.Msg"))
            prompt->SetString(qol::Text(touch::Active() ? qol::Txt::TapToStart : qol::Txt::PressStart));

        if (((pressed | gui::Prompt_MouseButtons(ape::Pad_Start)) & ape::Pad_Start) || touch::Tapped()) {   // (touch play: "Press START button" = a tap)
            Director* d = manager();
            if (!d || d->state == "Title") {
                // (the original's sounds at this press, RPCS3 audio5 / sfx1: .PauseMenu_Enter, .TurnPage, .PauseMenu_Select)
                for (const char* n : {".PauseMenu_Enter", ".TurnPage", ".PauseMenu_Select"}) snd::SoundMgr_Play(n);
                Hud_Hide("MainMenu");
                app.SetState(1, 8);
                showMainMenu(true);
                return false;
            }
        }
        directorButtons(pressed);
        return true;
    }
    case 8: {   // the main menu: New Game / Load / Options (+ QoL: Exit Game)
        if (g_fe.exitPrompt) {   // (the quit question: × quits, ○ back to the menu on its row)
            if (pressed & ape::Pad_Cross) promptSound(true), qol::ExitGame();
            else if (pressed & ape::Pad_Circle) {
                promptSound(false);
                const int focus = g_fe.nav.focus;
                setMessageBox(false), Hud_Hide("Prompt"), g_fe.exitPrompt = false;
                showMainMenu(true);
                g_fe.nav.SetFocus(focus, true);
            }
            return true;
        }
        if (g_fe.trophyList) {   // (the Trophies page: back to the menu on its row)
            if (!ape::trophies::List_Update(dt, pressed, held, &ape::Mouse())) {
                snd::SoundMgr_Play(".PauseMenu_Back");
                const int focus = g_fe.nav.focus;
                g_fe.trophyList = false;
                setMessageBox(false);
                showMainMenu(true);
                g_fe.nav.SetFocus(focus, true);
            }
            return true;
        }
        const int r = g_fe.nav.Update(dt, held, pressed);
        if (r == 2) {   // back to the title
            // (GameApp::vf24 entering 7 with the menu up: its sound slot +0x128bd0, .PauseMenu_Exit)
            snd::SoundMgr_Play(".PauseMenu_Exit");
            showMainMenu(false);
            Hud_Show("MainMenu");
            app.SetState(1, 7);
            return true;
        }
        if (r == 1 && !g_fe.nav.items.empty()) {
            const std::string item = g_fe.nav.items[size_t(g_fe.nav.focus)]->name;
            if (item == "NewGame") app.SetState(1, 10), app.SetState(2, 0);   // (vf24's enter of 10 sets its 0)
            else if (item == "LoadGame") app.SetState(1, 9);
            else if (item == "Options") menuPageSounds(), app.SetState(1, 13);
            else if (item == "Trophies") {
                snd::SoundMgr_Play(".PauseMenu_Select");
                const int focus = g_fe.nav.focus;
                showMainMenu(false);
                g_fe.nav.focus = focus;
                setMessageBox(true);   // (the menus' pause-screen blur behind the page)
                ape::trophies::List_Open();
                g_fe.trophyList = true;
            } else if (item == "ExitGame") {   // (the menu away under the question, as the pause menu's Exit)
                snd::SoundMgr_Play(".PauseMenu_Select");
                const int focus = g_fe.nav.focus;
                showMainMenu(false);
                g_fe.nav.focus = focus;
                setMessageBox(true);
                qol::ShowExitPrompt();
                g_fe.exitPrompt = true;
            }
            return true;
        }
        return true;
    }
    case 9: {   // the game's own page for the PS3's save list (FUN_0007b0e8)
        auto& list = g_fe.saves;
        if (!list.rows) {
            menuPageSounds();
            if (!saveListOpen()) app.SetState(1, 8);
            return true;
        }
        switch (saveListUpdate(dt, pressed, held)) {
        case PauseLoadAction::Back:
            saveListClose();
            app.SetState(1, 8);
            showMainMenu(true);
            g_fe.nav.SetFocus(1, true);
            break;
        case PauseLoadAction::Loaded:
            saveListClose();
            startFromMenu(app, true);
            break;
        case PauseLoadAction::Stay:
            break;
        }
        return true;
    }
    case 10:   // New Game: create a free slot and start in the FrontEnd level.
        if (l2 == 0) {
            app.SetState(2, 3);
        } else if (l2 == 4) {
            startFromMenu(app, false);
        } else if (!g_fe.messageBox) {
            if (save::CreateSlot()) app.SetState(2, 4);
            else savePrompt(qol::Txt::SaveFailed);
        } else if (saveMenuPressed(pressed, ape::Pad_Cross | ape::Pad_Circle) & (ape::Pad_Cross | ape::Pad_Circle)) {
            setMessageBox(false);
            Hud_Hide("Prompt");
            app.SetState(1, 8);
        }
        return true;
    case 13: {   // Options: the root's items open their pages; left / right change a page's values; Back saves
        if (!g_opt.loaded) Options_Open();
        if (Options_Update("MainPauseMenu", g_fe.nav, g_fe.navFrame, dt, pressed, held)) {
            // back to the main menu (the settings saved), its focus on the first row (RPCS3 hub2a mm_back: New Game, not
            // Options); the menu's page change sounds as at the open (Options_Update played .PauseMenu_Back)
            menuPageSounds();
            app.SetState(1, 8);
            showMainMenu(true);
            g_fe.nav.SetFocus(0, true);
        }
        return true;
    }
    default:
        return true;
    }
}
} // namespace

// back from a minigame to the arcade (the cabinet's view): the FrontEnd level's world, directors and HUD again
void FrontEnd_Resume(GameApp& app, const std::string& arcade, bool grid) {
    snd::SoundMgr_StopLevelSounds();   // (the minigame's sounds end with its level)
    Director_Clear();
    Director_Load(g_fe.levelXmbs);
    Hud_Clear();
    Hud_Load(g_fe.levelXmbs);
#if BENTLEY_AGL
    snd::SoundMgr_SetCulling(false);   // (C8e1b48::vf5c: no 3D cut-off in the FrontEnd)
    FrontEndMechanic_Start(FrontEnd_Level(), g_fe.levelXmbs);
    FrontEndMechanic_ResumeAtCabinet(arcade, grid);
#endif
    // (the grid: the director's <arcade>Zoom state shows the GameMenu, its prompts and the arcade's menu again)
    if (Director* d = manager()) {
        // (the control script's variables are new: the full game, a running game)
        d->vars.ints[ape::HashName("unlocked")] = License_IsFull() ? 1 : 0;
        d->vars.ints[ape::HashName("loadFromSave")] = 1;
        d->ChangeState(arcade + (grid ? "Zoom" : "ViewLoop"));
    }
    if (app.State(0) != 1) app.SetState(0, 1);
}

namespace {
void reloadFrontEnd() {
    setMessageBox(false);
    if (g_fe.saves.rows) saveListClose();
    showMainMenu(false);
#if BENTLEY_AGL
    // The world's entities still hold pointers to their lifetime directors.
    World_Unload();
#endif
    Director_Clear();
    Director_Load(g_fe.levelXmbs);
    Hud_Clear();
    Hud_Load(g_fe.levelXmbs);
#if BENTLEY_AGL
    snd::SoundMgr_SetCulling(false);   // (C8e1b48::vf5c: no 3D cut-off in the FrontEnd)
    FrontEndMechanic_Start(FrontEnd_Level(), g_fe.levelXmbs);
#endif
    g_fe.navFrame.clear();
    g_fe.cameraTimer = -1;
}

void loadFromPause(GameApp& app) {
    LevelWipe_Start([&app] {
        PauseMenu_Close(false);
        CabinetGrid_Close();
        snd::SoundMgr_StopLevelSounds();
        reloadFrontEnd();
        g_fe.credentialsPending = false;
        startFromMenu(app, true, true);
        return true;
    });
}
} // namespace

bool PauseLoad_Open() { return saveListOpen(true); }
void PauseLoad_Close() { saveListClose(); }
PauseLoadAction PauseLoad_Update(float dt, uint32_t pressed, uint32_t held) {
    return saveListUpdate(dt, pressed, held);
}

void FrontEnd_DebugWarp(GameApp& app, const std::string& state, const std::string& clip, float speed, const std::string& location) {
    levelSetup();
    reloadFrontEnd();
#if BENTLEY_AGL
    FrontEndMechanic_DebugWarp(location, clip, speed);
#endif
    if (Director* d = manager()) {
        d->vars.ints[ape::HashName("unlocked")] = License_IsFull() ? 1 : 0;
        d->vars.ints[ape::HashName("loadFromSave")] = 1;
        d->ChangeState(state);
    }
    if (!save::Loaded()) save::Load();   // (from the title: the last slot's progress, as Load would)
    app.SetState(0, 1);
    app.SetState(1, 2);
    app.SetState(2, 0);
}

void FrontEnd_DebugTitle(GameApp& app) {
    levelSetup();
    reloadFrontEnd();
    if (Director* d = manager()) d->ChangeState("start"), d->ChangeState("FrontEndIntro");
    app.SetState(0, 0);
    app.SetState(1, 6);
}

bool FrontEnd_CanPause(GameApp& app) {
    return app.State(0) == 1 && manager() && !g_fe.messageBox && !LevelWipe_Active() && !CabinetGrid_ScoresOpen();
}

void FrontEnd_Update(GameApp& app, float dt) {
    levelSetup();
    ScreenFx_Update(dt);
    LevelWipe_Update(dt);
    const ape::PadState& pad = ape::Pad(0);
    uint32_t pressed = pad.pressed;
    GLFWwindow* window = ape::ApeCore_Window();
    const bool escape = window && glfwGetKey(window, GLFW_KEY_ESCAPE) == GLFW_PRESS;
    static bool escapeHeld = false;
    const bool escapePressed = escape && !escapeHeld;
    escapeHeld = escape;
    // (a level change's wipe covers the screen: the game waits for it, without the buttons; the minigames' menus
    // take none until its outro is over: C8e1a08 / C8e1ac8 vf24 wait for every wipe's FUN_005790fc)
    if (LevelWipe_Active()) pressed = 0;
    // (tests: BENTLEY_SAVE_POKE="FRAME:OFF=V[xCOUNT/STRIDE],..." writes bytes of the save block at main-loop frame FRAME,
    // as the reference rig's "poke" into GameApp+0x50 (OFF = the GameApp offset - 0x50, V and STRIDE hex), e.g. prog1's
    // "3064:320=1fx24/c,321=1x24/c,800=1,805=1,..."; the hub's shelf follows)
    if (static const char* poke = std::getenv("BENTLEY_SAVE_POKE"); poke && ape::Frame() == std::atoi(poke)) {
        for (const char* p = std::strchr(poke, ':'); p && *p; p = std::strchr(p, ',')) {
            char* e = nullptr;
            const unsigned long off = std::strtoul(p + 1, &e, 16);
            if (!e || *e != '=') break;
            const unsigned long v = std::strtoul(e + 1, &e, 16);
            unsigned long count = 1, stride = 1;
            if (*e == 'x') count = std::strtoul(e + 1, &e, 10);
            if (*e == '/') stride = std::strtoul(e + 1, &e, 16);
            for (unsigned long i = 0; i < count; ++i) save::SetU8(off + i * stride, uint8_t(v));
            p = e;
        }
        save::MarkChanged();
    }
    // --level NAME (the PS3's command-line level): straight into a minigame's stage
    if (static bool once = false; !once && !ape::Config().startLevel.empty()) {
        once = true;
        app.SetState(0, 1);
        if (!ae::StartLevel(app, ape::Config().startLevel) && !sr::StartLevel(app, ape::Config().startLevel)) sc::StartLevel(app, ape::Config().startLevel);
    }
    if (ae::Active()) {
        Director_UpdateAll(dt);
        ae::Update(app, dt, pressed, pad.buttons);
        Hud_Update(dt);
        FreezeScreen_Update(dt);   // (after the HUDs: the freeze ends with its HUD's intro)
        gui::Gui_Update(dt);
        return;
    }
    if (sr::Active()) {
        Director_UpdateAll(dt);
        sr::Update(app, dt, pressed, pad.buttons);
        Hud_Update(dt);
        FreezeScreen_Update(dt);   // (after the HUDs: the freeze ends with its HUD's intro)
        gui::Gui_Update(dt);
        return;
    }
    if (sc::Active()) {
        Director_UpdateAll(dt);
        sc::Update(app, dt, pressed, pad.buttons);
        Hud_Update(dt);
        FreezeScreen_Update(dt);   // (after the HUDs: the freeze ends with its HUD's intro)
        gui::Gui_Update(dt);
        return;
    }
    // The hub pauses its director and camera while the pause HUD and its menus continue to update.
    const bool paused = PauseMenu_IsOpen();
    if (paused || (FrontEnd_CanPause(app) && ((pressed & ape::Pad_Start) || escapePressed))) {
        if (!paused) {
            PauseMenu_Open({}, PauseScope::Hub);
        } else if (!LevelWipe_Active()) {
            const auto action = PauseMenu_Update(dt, pressed, pad.buttons);
            if (action == PauseAction::Resume) PauseMenu_Close();
            else if (action == PauseAction::Load) loadFromPause(app);
        }
        Hud_Update(dt);
        gui::Gui_Update(dt);
        return;
    }
    // the street and the arcade (the game in the FrontEnd level): the director's buttons, the message boxes
    if (g_fe.messageBox && app.State(0) == 1) {
        if (pressed & ape::Pad_Cross) {
            promptSound(true);
            setMessageBox(false);
            Hud_Hide("Prompt");
            Hud_Hide("FX_AutoSave");
        }
        pressed = 0;
    }
    if (CabinetGrid_IsOpen())
        pressed |= gui::Prompt_MouseButtons(ape::Pad_Triangle | ape::Pad_Circle | ape::Pad_Cross | ape::Pad_L1 | ape::Pad_R1);
    for (int guard = 0; guard < 16; ++guard)
        if (step(app, dt, guard ? 0 : pressed, pad.buttons)) break;
    if (app.State(0) == 1) {
        directorButtons(pressed);
        if (g_fe.credentialsPending && !g_fe.messageBox) {
            // (the original's PSN sign-in check and its notice: this is an offline game, nothing is asked or said here;
            // why a leaderboard or the cloud save is not there is told where the player opens it)
            g_fe.credentialsPending = false;
            if (Director* d = manager()) d->Event("CredentialsOK");
        }
        if (g_fe.cameraTimer >= 0 && (g_fe.cameraTimer -= dt) < 0)
            if (Director* d = manager()) d->Event("OnCameraDone");
    }
    if (g_fe.fadeDuration > 0) g_fe.fadeTime = std::min(g_fe.fadeDuration, g_fe.fadeTime + dt);
    Director_UpdateAll(dt);
#if BENTLEY_AGL
    FrontEndMechanic_Update(app, dt, app.State(0) == 1 ? pressed : 0);
#endif
    Hud_Update(dt);
    gui::Gui_Update(dt);
}

bool FrontEnd_DrawsWorld(GameApp& app) { return !(app.State(0) == 0 && app.State(1) <= 5); }

void FrontEnd_Draw(GameApp& app) {
    gui::GuiRenderer& r = gui::Renderer();
    r.Begin();
    // the legal screens: one full-screen texture with its alpha (the original's quad at this+0x599)
    if (app.State(0) == 0 && app.State(1) == 5 && app.State(2) == 1) {
        if (gui::GuiTexture* t = g_fe.legal[std::clamp(g_fe.screen, 0, 3)]) {
            const uint8_t c[4] = {255, 255, 255, g_fe.legalAlpha};
            if (const gui::TexHandle h = gui::Texture_Handle(t)) gui::DrawRect(h, 0, 0, 1280, 720, c);
        }
    } else {
        // the GUI: the front end's scene and GUI_Common's (their 3D elements at the HUD's anchors)
        if (!sc::Active() && !ae::Active() && !sr::Active()) gui::Gui_Draw(gui::Gui_Find("FrontEnd"));
        gui::Gui_Draw(gui::Gui_Find("Common"));
        gui::Gui_Draw(gui::Gui_Find("InGame"));   // (only its 3DElements are visible: the HUD texts at their anchors)
        CabinetGrid_DrawScores();
        sc::Draw();   // the minigame's HUD and menus
        ae::Draw();
        sr::Draw();
    }
    // the screen fade
    if (g_fe.fadeDuration > 0) {
        const float k = g_fe.fadeTime / g_fe.fadeDuration;
        uint8_t c[4];
        for (int i = 0; i < 4; ++i) c[i] = uint8_t(float(g_fe.fadeFrom[i]) + (float(g_fe.fadeTo[i]) - float(g_fe.fadeFrom[i])) * k);
        float x0, y0, x1, y1;
        gui::ScreenRect(&x0, &y0, &x1, &y1);
        if (c[3]) gui::DrawRect(0, x0, y0, x1, y1, c);
    }
    r.End();
}

} // namespace game
