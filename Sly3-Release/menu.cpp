// See menu.h. Sly 3's menu module (orig3 0x1D2C20..0x1D57B8: Sly 2's 0x1AE928..0x1B0B78 with Sly 3's tables, parts
// and text ids), ported over Sly 2's port of it (the PC pages, the slots QoL). The widget is orig3 0x46F550:
// +0x30 the default page's screen object (oid 1056, an external screen file), +0x34 the second (1057), +0x38 the
// depth, +0x20 + 0x1C k the pages, +0x1FC the state, +0x200 the pending depth. Functions: init 0x1D2C20, the HUD's
// reset 0x1D2D10, show / hide 0x1D2D90 / 0x1D2DF8, SetMenuState 0x1D2ED0, UpdateMenu 0x1D3288, ReplacePage 0x1D3818,
// BackReplaced 0x1D3918, PushPage 0x1D3960, PopPage 0x1D3A90, CloseMenu 0x1D3AE8, StartSlider 0x1D3B28, the slider
// 0x1D3B58, InitOptionText 0x1D3DF0, ApplyOption 0x1D3FC0, CycleOption 0x1D4510, KindDataAccess 0x1D45B0, the
// pause menu 0x1D48D0 (table 0x345DA0), the options 0x1D4C48 (0x345B40), the title's SELECT 0x1D4BF8; the slots
// 0x1D1470 / 0x1D1568 / 0x1D1708 (pages 0x345990 / 0x3459F0 / 0x345A50), their strings 0x1D1B98..0x1D1EF8. The card
// dialog is card3.h (orig3 0x3751D0, screen object 1466): this module's messages go through it.

#include "rumble.h"
#include "game/sly3.h"
#include "menu.h"
#include "gadget.h"
#include "gang.h"
#include "game/items3.h"
#include "challenge3.h"
#include "gauge3.h"
#include "game/cond3.h"
#include "game/task3.h"
#include "game/scptgame3.h"
#include "remappage.h"
#include "trophies.h"
#include "audio.h"
#include "../platform/sly3_settings.h"
#include "../platform/audio_devices.h"
#include "epmenu3.h"
#include "card3.h"
#include "cloudsave.h"
#include "pcinput.h"
#include "porttext.h"
#include "region.h"
#include "langstore.h"
#include "textmod.h"
#include "screen3.h"
#include "sound.h"

#include "clock.h"
#include "cls.h"
#include "disc.h"
#include "display.h"
#include "graphics_pause.h"
#include "graphics_pause_ui.h"
#include "graphics_quality.h"
#include "frontend.h"
#include "gl.h"
#include "fsr.h"
#include "hudwidget.h"
#include "po.h"
#include "ref.h"
#include "renderer.h"
#include "savedata.h"
#include "screenrt.h"
#include "shop.h"
#include "splayer.h"
#include "player3.h"
#include "sw.h"
#include "task.h"
#include "transition.h"
#include "../platform/controller_family.h"
#include "../platform/platform.h"
#include "../platform/system_settings.h"
#include "modsave.h"
#if defined(_WIN32) || defined(SLY3_ANDROID_SHADERC)
#include "mod_shader_options.h"
#ifdef SLY_RUNTIME_BEHAVIOR
#include "shader_menu.h"
#endif
#endif
#if defined(_WIN32) && defined(SLY_RUNTIME_BEHAVIOR)
#include "shader_pause_page.h"
#endif

#include <GLFW/glfw3.h>
#include "../platform/monitor_select_glfw.h"
#include "vr.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <vector>

bool FJollyCannon3(LO* plo);   // game/rowboat3.cpp (the jolly boat's +0x284)
int GrappleProgressWeapon3();   // game/grapplecam3.cpp (orig3 0x140738: the progress powerUps.fAcquiredWebcamWeapon)

namespace
{
int32_t NElf(uint32_t va) { return int32_t(g_disc.U32Elf(va)); }
float GRef(const CRef& r) { return r.m_tagk == TAGK_F32 ? r.m_g : r.m_tagk == TAGK_S32 ? float(r.m_n) : 0.0f; }
int NRef(const CRef& r) { return r.m_tagk == TAGK_S32 ? r.m_n : r.m_tagk == TAGK_F32 ? int(r.m_g) : r.m_tagk == TAGK_Bool ? int(r.m_bool) : 0; }

// the settings (Sly 3's progress layout: "flags" {lang, nMixerMode, fAutosaveWarned, uMusicVolume, uEffectsVolume,
// fUseHeadset, dxScreenCenter, dyScreenCenter, joyLeft / joyRight {fNoVibration, mpcamprefkfReverseHorizontal[k],
// mpcamprefkfReverseVertical[k]}}; the pad's own under joyLeft, the first player's)
CRef RefSetting(const char* name) { return RefGetProgress({"flags", name}); }
void SetSettingF(const char* name, float g) { CRef r; r.SetF32(g); FSetProgress({"flags", name}, r); }
void SetSettingN(const char* name, int n) { CRef r; r.SetS32(n); FSetProgress({"flags", name}, r); }
void SetSettingB(const char* name, bool f) { CRef r; r.SetBool(f); FSetProgress({"flags", name}, r); }

// ------------------------------------------------------------ Sly 3's numbers
namespace m3
{
// the executable's tables (0x20-byte entries, Sly 2's layout)
constexpr uint32_t VA_PAUSE = 0x345DA0;        // 11: the pause menu (0x1D48D0)
constexpr uint32_t VA_OPTIONS = 0x345B40;      // 11: the options (0x1D4C48)
constexpr uint32_t VA_ANIM = 0x345920;         // the default page's animations (9 words: +0x20 the episode's idle)
constexpr uint32_t VA_ANIM_CTRLHELP = 0x345F30;// Control Help's (0x1D5058)
constexpr uint32_t VA_ANIM_LANGUAGE = 0x3493E8; // the language page (PAL 0x349E68, used at 0x2225BC): no episode backdrop
constexpr uint32_t VA_NEW = 0x345990, VA_LOAD = 0x3459F0, VA_SAVE = 0x345A50;   // the slots' pages (3 each)
constexpr uint32_t VA_QUIT = 0x345CA0, VA_SAVEQUIT = 0x345AB0;   // Quit Game / Save and Quit's yes / no (0x1D5320)
constexpr uint32_t VA_CAMOPT = 0x345B00;       // 2: a camera's Left/Right, Up/Down (0x1D51D8)
constexpr uint32_t VA_CAMKINDS = 0x345F90;     // the camera kinds' "... Options…" texts (0x1D5178)
constexpr uint32_t VA_EPISODE_IDLE = 0x345F00; // the pause page's idle part per episode (0x1D2E70)
constexpr uint32_t VA_CTRLHELP_PARTS = 0x345F58;   // 13: Control Help's parts per job line (0x1D5058)
// the select / init / update functions (the entries' +0x04 / +0x14 / +0x10)
constexpr uint32_t FN_KEEP_PLAYING = 0x1D47E8, FN_PUSH = 0x1D4FA0, FN_YESNO = 0x1D4FF0, FN_NO = 0x1D4F80,
                   FN_YES_QUIT = 0x1D5398, FN_YES_EXIT = 0x1D5598, FN_YES_EXIT2P = 0x1D5658, FN_YES_ABANDON = 0x1D5540,
                   FN_RESET3D = 0x1D54A0, FN_OPTIONS = 0x1D4C48, FN_CTRLHELP = 0x1D5058, FN_JOBHELP = 0x1D5228,
                   FN_OTHERJOBS = 0x1D4E10, FN_CYCLE = 0x1D4510, FN_SLIDER = 0x1D5038, FN_CAMOPT = 0x1D51D8,
                   FN_TWOPLAYER = 0x1D5698, FN_SLOT_NEW = 0x1D1470, FN_SLOT_LOAD = 0x1D1568, FN_SLOT_SAVE = 0x1D1708;
constexpr uint32_t FN_INIT_OPTION = 0x1D3DF0, FN_INIT_SLOTS = 0x1D17F0, FN_INIT_CAMKIND = 0x1D5178;
constexpr uint32_t FN_UPD_SLOT = 0x1D19D0, FN_UPD_QUIT = 0x1D5320;
// the parts (Sly 2's 0x314 / 0x331..0x335 / 0x315)
constexpr int PART_BUSY = 0x37B;       // states 1 / 2 / 8 wait for it
constexpr int PART_SLIDER_IN = 0x3B7;  // state 11
constexpr int PART_SLIDER_OUT = 0x3B8; // state 9
constexpr int PART_MUSIC = 0x3B9, PART_EFFECTS = 0x3BA, PART_CENTER = 0x3BB, PART_FRACTION = 0x37C;
constexpr int PART_SLOT = 0x696, PART_SLOT_SEL = 0x699;   // + the row (0x1D19D0)
// the screen objects (0x1D2C20: PloFindSwNearest(sw, 0x405, oid))
constexpr int OID_PAGE = 1056, OID_PAGE2 = 1057;
constexpr int OID_LANGUAGE = 1703;
// the text ids (Sly 3's world text)
constexpr int TX_KEEP_PLAYING = 0x48, TX_OPTIONS = 0x4A, TX_NEW = 0x4B, TX_LOAD = 0x4C, TX_SAVE = 0x4D, TX_CENTER = 0x4E,
              TX_BACK = 0x4F, TX_EXIT_2P = 0x51, TX_EXIT_MENU = 0x52, TX_CTRLHELP = 0x53, TX_QUIT = 0x56, TX_SAVEQUIT = 0x57,
              TX_SPEAKERS = 0x5C, TX_HEADSET = 0x60, TX_VIBRATION = 0x58, TX_MUSIC = 0x77, TX_EFFECTS = 0x78,
              TX_JOBHELP = 0x7A, TX_ABANDON = 0x7B, TX_OTHERJOBS = 0x7E, TX_CAMERA = 0x88, TX_RESET3D = 0x95,
              TX_RESET2D = 0x96, TX_TWOPLAYER = 0xAA;
// the data access pages' kinds (0x1D45B0: their title's text)
constexpr int KIND_SAVE = 0x25, KIND_NEW = 0x2A, KIND_LOAD = 0x2B;
// the card dialog's messages (card3.h; Sly 2's 0x1A / 0x1C / 0x20 / 0x21 / 0x22 / 0x2E)
constexpr int MSG_SAVING = 0x26, MSG_OVERWRITE = 0x28, MSG_ERASE = 0x2D, MSG_ERASING = 0x2E, MSG_AUTOSAVE = 0x2F,
              MSG_NOSAVE_LOAD = 0x3B, MSG_CREATE = 0x20;
// the game events the menu sends (GAME 0x36C700 0x1854C8: Sly 2's BroadcastTaskEvent 0x28.. + 0x12)
constexpr int EV_SHOWN = 0x3A, EV_CTRLHELP = 0x3B, EV_ABANDON = 0x3C, EV_JOBHELP = 0x3D, EV_HIDDEN = 0x3E, EV_QUIT1 = 0x3F,
              EV_QUIT2 = 0x40;
}  // namespace m3

// ------------------------------------------------------------ the entries (0x20 bytes in the executable)
// The PC options: native entries (ids above the texts') cycling display.h's / pcinput.h's options.
enum NATIVEID : int
{
    NID_Base = 0x10000,
    NID_Aspect = NID_Base, NID_Resolution, NID_Msaa, NID_FrameRate, NID_Window, NID_Vsync, NID_DrawDistance,
    NID_ExitToDesktop, NID_DisplayPage,
    // the controls page: pcinput.h / promptglyph.h / skipcut.h options
    NID_ControlsPage, NID_PromptStyle, NID_AlwaysPs, NID_InstantSkip, NID_MouseCamera, NID_MouseSens, NID_AimSens,
    NID_InvertX, NID_InvertY, NID_WheelZoom, NID_MouseMenus, NID_HackMouse, NID_KeyboardPage, NID_ResetKeys,
    NID_KeyFirst,   // .. + PCA_Max + 4: the keyboard mapping's rows (the actions, then the camera keys)
    // the display options' Long Shadows; Invert Controls...: its page, the controller's camera, the mouse in the
    // binocucom / turrets (NID_InvertX / NID_InvertY: the mouse's camera)
    NID_Pc2 = NID_Base + 0x100,
    NID_LongShadows = NID_Pc2, NID_InvertPage, NID_PadInvertX, NID_PadInvertY, NID_BinocInvertX, NID_BinocInvertY,
    NID_TurretInvertX, NID_TurretInvertY, NID_AutoCameraRotation, NID_TunnelStick,
    NID_RemapPage,   // Remap Controls...: the Remap page (remappage.h)
    NID_AudioPage, NID_AudioOutput, NID_AudioInput, NID_AudioHeadsetOutput, NID_ControllerSpeaker,
    // (settings v22, display.h monitor; platform/monitor_select.h) Monitor: after the window mode (desktop only)
    NID_Monitor,
    // (upscaling, fsr.h; display.h fUpscale) Upscaling, then while it is on its method, preset and sharpness: on the display
    // options' page after the internal resolution (Sly 2's rows)
    NID_Upscale, NID_UpscaleMethod, NID_UpscalePreset, NID_UpscaleSharpness,
    // (display.h fFastShadows) Fast Shadows and (display.h outlineThickness) Outline Thickness: on the display options' page
    // after Long Shadows (Sly 2's rows)
    NID_FastShadows, NID_OutlineThickness,
    // (display.h hudPlacement) HUD Placement: after the aspect ratio (not in VR); 4:3, 16:9, 16:10, Match Screen. In place
    // of the original's Center Screen... (the options page)
    NID_HudPlacement,
    NID_ShaderPage, NID_ShaderFirst,
    NID_GraphicsPreset = NID_Base + 0x3000,
#if defined(_WIN32) && defined(SLY_RUNTIME_BEHAVIOR)
    NID_ShaderStudio = NID_Base + 0x3001,
#endif
    NID_GraphicsPage = NID_Base + 0x3010, NID_RenderScale, NID_Aniso, NID_MipFilter, NID_MipBias, NID_MaxMip,
    NID_Pom, NID_Pbr, NID_PomRange, NID_PomFade,
    NID_Packs, NID_PackChoice, NID_Bounces, NID_ReloadPack, NID_WatchPack,
    NID_Trophies = NID_Base + 0x0800,        // the Trophies page (trophies.h)
    NID_LanguageFirst = NID_Base + 0x4000,  // custom languages
};
constexpr uint32_t PFN_NativeDisplay = 0xFFFF0001;   // (a native select function)
constexpr uint32_t PFN_NativeExit = 0xFFFF0002;
constexpr uint32_t PFN_NativeDisplayPage = 0xFFFF0003;   // (the PC display options' own page)
constexpr uint32_t PFN_NativeControls = 0xFFFF0004;      // (a controls option: cycled)
constexpr uint32_t PFN_NativeControlsPage = 0xFFFF0005;
constexpr uint32_t PFN_NativeKeyboardPage = 0xFFFF0006;
constexpr uint32_t PFN_GraphicsPage = 0xFFFF0030;
#if defined(_WIN32) || defined(SLY3_ANDROID_SHADERC)
constexpr uint32_t PFN_ShaderPage = 0xFFFF0024, PFN_ShaderOption = 0xFFFF0025;
#endif
#if defined(_WIN32) && defined(SLY_RUNTIME_BEHAVIOR)
constexpr uint32_t PFN_ShaderStudio = 0xFFFF0026;
#endif
constexpr uint32_t PFN_NativeKey = 0xFFFF0007;           // (a key row: the next key pressed binds)
constexpr uint32_t PFN_NativeLanguage = 0xFFFF0008;
constexpr uint32_t PFN_NativeInvertPage = 0xFFFF0009;    // (Invert Controls...)
constexpr uint32_t VA_NativeInvertPage = 0xFFFF0109;
constexpr uint32_t PFN_Trophies = 0xFFFF0015;            // (the Trophies page over the menu)
constexpr uint32_t PFN_RemapPage = 0xFFFF0014;           // (the Remap page over the menu)
constexpr uint32_t PFN_NativeAudioPage = 0xFFFF0022, PFN_NativeAudio = 0xFFFF0023;   // (Audio Devices: its page, its rows)     // (the invert page's identity: its rows show the controller's icons)

struct MENUENT
{
    int id = 0;              // +0x00 the text (cycled options: the value's text)
    uint32_t pfnSelect = 0;  // +0x04 (Cross)
    int n = 0;               // +0x08
    uint32_t vaTab = 0;      // +0x0C the page it opens / the option's values
    uint32_t pfnUpdate = 0;  // +0x10 (every frame)
    uint32_t pfnInit = 0;    // +0x14 (when the page opens)
    uint32_t vaAnim = 0;     // +0x18 the page's animations
    uint32_t grf = 0;        // +0x1C (1 the page goes back after it, 2 handled)
};

// the executable's tables hold the disc's text ids; the menu's entries USA ids
int ReadMenuTextId(uint32_t va) { return IdTextUsa(NElf(va)); }

std::vector<MENUENT> AentFromElf(uint32_t va, int c)
{
    std::vector<MENUENT> a;
    for (int i = 0; i < c; ++i)
    {
        const uint32_t v = va + uint32_t(i) * 0x20;
        MENUENT e;
        e.id = ReadMenuTextId(v);
        e.pfnSelect = uint32_t(NElf(v + 4));
        e.n = NElf(v + 8);
        e.vaTab = uint32_t(NElf(v + 0xC));
        e.pfnUpdate = uint32_t(NElf(v + 0x10));
        e.pfnInit = uint32_t(NElf(v + 0x14));
        e.vaAnim = uint32_t(NElf(v + 0x18));
        e.grf = uint32_t(NElf(v + 0x1C));
        a.push_back(e);
    }
    return a;
}

// ------------------------------------------------------------ the menu (orig3 0x46F550)
struct PAGE
{
    std::vector<MENUENT> aent;   // +0x00 c / +0x04
    uint32_t vaTab = 0;          // the entries' table (the data access pages' identity, 0x1D45B0)
    LO* plo = nullptr;           // +0x08
    int fReplaced = 0;           // +0x0C (a yes / no page: Triangle goes back through state 3)
    int isel = 0;                // +0x14
    uint32_t vaAnim = 0;         // +0x18 the animations (9 words)
    sly3::pausehud::State graphics;
#if defined(_WIN32) && defined(SLY_RUNTIME_BEHAVIOR)
    slyforge::studio_page::Panel studio;
#endif
};
struct MENU
{
    std::array<PAGE, 17> apage;  // (1..16)
    int depth = 0;               // +0x38
    int state = 0;               // +0x1FC
    int pending = -1;            // +0x200
    LO* ploDefault = nullptr;    // +0x30 (1056)
    LO* ploPage2 = nullptr;      // +0x34 (1057)
    bool fShown = false;         // in the HUD's list (0x46F540)
};
MENU s_menu;
SW* s_psw = nullptr;
int s_ikeyCapture = -1;   // (the keyboard mapping's row waiting for a key)
int s_islotTarget = -1;   // orig3 the save +0x13958 (the slot a save / an erase goes to)
int s_nAfter = 0;         // the card widget +0x60: after the save 1 the boot again, 2 the menu closes, 3 an auto-save
int s_kindCamera = 0;     // orig3 0x3999E8: the camera kind of the Camera Options… page (0x1D5178)

PAGE* PpageCur() { return s_menu.depth > 0 ? &s_menu.apage[size_t(s_menu.depth)] : nullptr; }
int IdAnim(const PAGE& pg, uint32_t ib) { return pg.vaAnim ? NElf(pg.vaAnim + ib) : -1; }

// the current world (0x47989C)
int WidCur3() { return g_transition.iwrecCur; }

// ------------------------------------------------------------ the camera preferences (the Camera Options… page)
// flags joyLeft mpcamprefkfReverseHorizontal / Vertical [kind] (0x1D3DF0 cases 0x8F..0x92: the player +0x1148 / +0x1164)
CRef RefCamPref(int kind, bool fVertical)
{
    return RefGetProgress({"flags", "joyLeft", fVertical ? "mpcamprefkfReverseVertical" : "mpcamprefkfReverseHorizontal", std::to_string(kind)});
}
void SetCamPref(int kind, bool fVertical, bool f)
{
    CRef r;
    r.SetBool(f);
    FSetProgress({"flags", "joyLeft", fVertical ? "mpcamprefkfReverseVertical" : "mpcamprefkfReverseHorizontal", std::to_string(kind)}, r);
}

// ------------------------------------------------------------ the card dialog (card3.h)
void ShowCard(int msg, int nAfter = -1)
{
    if (nAfter >= 0) s_nAfter = nAfter;
    ShowCardMessage3(msg);
}

// ------------------------------------------------------------ the menu's states
void SetMenuState(int st);

// m3 already uses Sly 3 broadcast numbers. Translating again turns e.g.
// Job Help (0x3D) into an interaction event (0x4E).
void BroadcastMenuEvent(int code)
{
    if (!s_psw) return;
    if (FScripts3Active()) Broadcast3(code, nullptr);
    else BroadcastTaskEvent(s_psw, code, nullptr);
}

// orig3 0x001D2D90 / 0x001D2DF8: in the HUD's list with the game paused, out
void ShowMenuWidget()
{
    if (s_menu.fShown) return;
    s_menu.fShown = true;
    SetClockFactor(&g_clock, 0, 0.0f);   // (not in the two-player world)
    BroadcastMenuEvent(m3::EV_SHOWN);
}
void HideMenuWidget()
{
    if (!s_menu.fShown) return;
    s_menu.fShown = false;
    s_menu.depth = 0;
    SetClockFactor(&g_clock, 0, 1.0f);
    BroadcastMenuEvent(m3::EV_HIDDEN);
}

// orig3 0x001D2E70: the pause page's episode part (0x345F00[episode])
int IdEpisodePart()
{
    const int iep = IepisodeCur();
    return iep >= 0 && iep < 9 ? NElf(m3::VA_EPISODE_IDLE + 4 * uint32_t(iep)) : -1;
}

// orig3 0x001D2ED0
void SetMenuState(int st)
{
    const int old = s_menu.state;
    if (old == st) return;
    PAGE* pe = PpageCur();
    switch (old)
    {
    case 5:
        if (pe && !pe->aent.empty()) pe->isel = (pe->isel + 1) % int(pe->aent.size());
        break;
    case 6:
        if (pe && !pe->aent.empty()) pe->isel = pe->isel - 1 < 0 ? int(pe->aent.size()) - 1 : pe->isel - 1;
        break;
    default: break;
    }
    s_menu.state = st;
    if (st == 0) { HideMenuWidget(); return; }
    if (st >= 12 || !pe || !pe->plo) return;
    LO* plo = pe->plo;
    switch (st)
    {
    case 1:
        ShowScreenObj(plo, IdAnim(*pe, 0x0));
        SelectScreenObjPart(plo, IdAnim(*pe, 0xC));
        break;
    case 2:
    case 8:
        ShowScreenObj(plo, IdAnim(*pe, 0x8));
        SelectScreenObjPart(plo, IdAnim(*pe, 0x14));
        break;
    case 3: SelectScreenObjPart(plo, IdAnim(*pe, 0x14)); break;
    case 4: SelectScreenObjPart(plo, IdAnim(*pe, 0xC)); break;
    case 5: SelectScreenObjPart(plo, IdAnim(*pe, 0x18)); break;
    case 6: SelectScreenObjPart(plo, IdAnim(*pe, 0x1C)); break;
    case 7:
        ShowScreenObj(plo, IdAnim(*pe, 0x4));
        SelectScreenObjPart(plo, IdAnim(*pe, 0x10));
        // (+0x20) the episode's backdrop on the page, unless it plays already
        if (IdAnim(*pe, 0x20) != 0)
            if (const int id = IdEpisodePart(); id >= 0 && !FScreenObjBusy(plo, id)) SelectScreenObjPart(plo, id);
        break;
    case 9: SelectScreenObjPart(plo, m3::PART_SLIDER_OUT); break;
    case 10:
    {
        const MENUENT& e = pe->aent[size_t(pe->isel)];
        switch (e.id)
        {
        case m3::TX_MUSIC:
            SelectScreenObjPart(plo, m3::PART_MUSIC);
            SelectScreenObjPart(plo, m3::PART_FRACTION);
            SetScreenObjFraction(plo, m3::PART_FRACTION, g_saveopts.fStore ? g_saveopts.gMusic : 1.0f - GRef(RefSetting("uMusicVolume")));
            break;
        case m3::TX_EFFECTS:
            SelectScreenObjPart(plo, m3::PART_EFFECTS);
            SelectScreenObjPart(plo, m3::PART_FRACTION);
            SetScreenObjFraction(plo, m3::PART_FRACTION, g_saveopts.fStore ? g_saveopts.gEffects : 1.0f - GRef(RefSetting("uEffectsVolume")));
            break;
        case m3::TX_CENTER: SelectScreenObjPart(plo, m3::PART_CENTER); break;
        default: break;
        }
        break;
    }
    case 11: SelectScreenObjPart(plo, m3::PART_SLIDER_IN); break;
    default: break;
    }
}

// orig3 0x001D2C90 (menu.h DrainMenu3)
void DrainMenuStack()
{
    while (s_menu.depth > 0)
    {
        if (LO* plo = s_menu.apage[size_t(s_menu.depth)].plo)
        {
            SetScreenObjTimers(plo, 1);   // 0x261050
            SetScreenObjState(plo, 1);    // 0x261070
        }
        --s_menu.depth;
    }
    SetMenuState(0);                      // 0x1D2ED0(menu, 0)
}

// orig3 0x001D3AE8
void CloseMenu()
{
    if (s_menu.state != 7) return;
    if (s_menu.depth >= 2) s_menu.depth = 1;
    SetMenuState(8);
}

// orig3 0x001D45B0 / 0x001D4658: the slots' page (0x2A new game, 0x2B load, 0x25 save)
int KindDataAccess()
{
    if (!s_menu.fShown) return -1;
    const PAGE* pe = PpageCur();
    if (!pe) return -1;
    if (pe->vaTab == m3::VA_NEW) return m3::KIND_NEW;
    if (pe->vaTab == m3::VA_LOAD) return m3::KIND_LOAD;
    if (pe->vaTab == m3::VA_SAVE) return m3::KIND_SAVE;
    return -1;
}
bool FDataAccess() { return KindDataAccess() != -1; }

void InitEntries(PAGE& pg);
void MenuLog(const char* sz, const PAGE& pg)
{
    if (!std::getenv("SLY2N_MENULOG") && !std::getenv("SLY3_MENULOG")) return;
    std::printf("menu: page 0x%X%s (selected %d, depth %d):", pg.vaTab, sz, pg.isel, s_menu.depth);
    for (const MENUENT& e : pg.aent) std::printf(" 0x%X", e.id);
    std::printf("\n");
}

// orig3 0x001D3960 (push a page; a null object: the current page's)
void PushPage(std::vector<MENUENT> aent, uint32_t vaTab, LO* plo, uint32_t vaAnim)
{
    if (!plo && s_menu.depth > 0) plo = s_menu.apage[size_t(s_menu.depth)].plo;
    if (s_menu.depth >= 16) return;
    PAGE& pg = s_menu.apage[size_t(++s_menu.depth)];
    pg = PAGE{};
    pg.aent = std::move(aent);
    pg.vaTab = vaTab;
    pg.plo = plo;
    pg.vaAnim = vaAnim;
    SetMenuState(1);
    InitEntries(pg);
    MenuLog("", pg);
    if (FDataAccess())
    {
        s_menu.pending = s_menu.depth;
        --s_menu.depth;
    }
}

// orig3 0x001D3818 (a page in place of the current one's, with its object and animations)
void ReplacePage(std::vector<MENUENT> aent, uint32_t vaTab)
{
    SetMenuState(3);
    const int k = s_menu.depth;
    LO* plo = nullptr;
    uint32_t vaAnim = 0;
    if (k > 0)
    {
        plo = s_menu.apage[size_t(k)].plo;
        vaAnim = s_menu.apage[size_t(k)].vaAnim;
    }
    s_menu.pending = k + 1;
    PAGE& pg = s_menu.apage[size_t(k + 1)];
    pg = PAGE{};
    pg.aent = std::move(aent);
    pg.vaTab = vaTab;
    pg.plo = plo;
    pg.fReplaced = 1;
    pg.vaAnim = vaAnim;
    InitEntries(pg);
    MenuLog(" (replaced)", pg);
}

// orig3 0x001D3918 / 0x001D3A90 / 0x001D3B28
void BackReplaced()
{
    if (s_menu.state != 7) return;
    SetMenuState(3);
    s_menu.pending = s_menu.depth - 1;
}
void PopPage()
{
    if (s_menu.state != 7) return;
    SetMenuState(2);
    if (FDataAccess()) s_menu.pending = s_menu.depth = s_menu.depth - 1;
}
void StartSlider()
{
    if (s_menu.state == 7) SetMenuState(11);
}
// ------------------------------------------------------------ the PC options (Sly 2's port's, unchanged)
// (the port's own options: their text in the game's language, porttext.h; English on the USA disc)
std::string StrAudioDevice(const std::string& name, bool fInput, PTX ptxDefault, PTX ptxLabel)
{
    const std::string n = cane::audio::cleanName(name);
    if (n.empty()) return StrPort(ptxDefault);
    std::string shown = n;
    // (the row on one line: the label and the name within about 36 letters, the page's width at its font size)
    const size_t cmax = std::max<size_t>(14, 36 - std::min<size_t>(22, StrPort(ptxLabel).size() + 2));
    if (shown.size() > cmax)
    {
        size_t cut = cmax - 3;
        while (cut > 0 && (static_cast<unsigned char>(shown[cut]) & 0xC0) == 0x80) --cut;   // (not inside a UTF-8 letter)
        shown = shown.substr(0, cut) + "...";
    }
    const cane::audio::DeviceList list = ListAudioDevices();
    if (cane::audio::findDevice(fInput ? list.inputs : list.outputs, n) >= 0) return StrToGameText(shown);
    char ach[256];
    std::snprintf(ach, sizeof(ach), StrPort(PTX_NotConnected).c_str(), StrToGameText(shown).c_str());
    return ach;
}

// (display.h monitor) the Monitor row's value: Primary, the monitor (its name, a number for a second of the same name, its
// resolution), "(not connected)" for a chosen one that is unplugged; shortened to fit the page as the audio devices are
std::string StrMonitorChoice()
{
    namespace mo = cane::monitor;
    if (g_display.monitor.empty()) return StrPort(PTX_Primary);
    const mo::Connected c = mo::connected();
    const int i = mo::find(c.list, g_display.monitor);
    const std::string name = i >= 0 ? mo::shortLabel(c.list, i) : mo::storedName(g_display.monitor);
    // (the row on one line: about 25 letters with its label at the selected row's font size; the resolution only when
    // it fits; a missing monitor's name only when a few of its letters fit)
    const std::string fmtMissing = StrPort(PTX_NotConnected);
    const size_t cRoom = 25 - std::min<size_t>(14, StrPort(PTX_Monitor).size() + 2);
    const size_t cSuffix = i >= 0 ? 0 : fmtMissing.size() - 2;
    auto shorten = [](const std::string& s, size_t cmax) {
        if (s.size() <= cmax) return s;
        size_t cut = cmax > 3 ? cmax - 3 : 0;
        while (cut > 0 && (static_cast<unsigned char>(s[cut]) & 0xC0) == 0x80) --cut;   // (not inside a UTF-8 letter)
        while (cut > 0 && s[cut - 1] == ' ') --cut;
        return s.substr(0, cut) + "...";
    };
    const size_t cName = cRoom > cSuffix ? cRoom - cSuffix : 0;
    const std::string shown = shorten(name, std::max<size_t>(7, cName));
    if (i < 0)
    {
        char ach[256];
        std::snprintf(ach, sizeof(ach), fmtMissing.c_str(), cName >= 7 ? StrToGameText(shown).c_str() : "");
        std::string v = ach;
        while (!v.empty() && v.front() == ' ') v.erase(v.begin());
        return v;
    }
    const mo::Info& m = c.list[size_t(i)];
    char achMode[32] = "";
    if (m.width > 0 && m.height > 0) std::snprintf(achMode, sizeof(achMode), " (%dx%d)", m.width, m.height);
    return StrToGameText(shown.size() + std::strlen(achMode) <= cRoom ? shown + achMode : shown);
}

#if defined(_WIN32) || defined(SLY3_ANDROID_SHADERC)
// The final row resets just the shader preferences.
constexpr PTX s_shaderLabels[] = {
    PTX_ShaderEffects, PTX_ShaderSky, PTX_ShaderMoon, PTX_ShaderClouds, PTX_ShaderFog,
    PTX_ShaderGuardLights, PTX_ShaderWater, PTX_ShaderReflections, PTX_ShaderFoam,
    PTX_ShaderBloom, PTX_ShaderGrading, PTX_ShaderPathTracing,
};
static_assert(std::size(s_shaderLabels) == std::size(slyforge::shader_ini::fields));
constexpr int NID_ShaderReset = NID_ShaderFirst + int(std::size(s_shaderLabels));

// An atmosphere preference and the preset ceiling are independent. Editing
// a percentage in Graphics starts at its effective value, not a hidden value.
int* ShaderCeiling(int index)
{
    auto& p = sly3::quality::limits;
    const auto member = slyforge::shader_ini::fields[index].member;
    using Options = slyforge::ShaderOptions;
    if (member == &Options::clouds) return &p.clouds;
    if (member == &Options::fog) return &p.fog;
    if (member == &Options::reflections) return &p.reflections;
    if (member == &Options::foam) return &p.foam;
    return nullptr;
}

bool StepShaderOption(int id, int direction, bool wrap, bool fromGraphics = false)
{
    auto& options = slyforge::shaderOptions;
    const auto previous = options;
    bool ceilingChanged = false;
    if (id == NID_ShaderReset) options = {};
    else
    {
        const auto& field = slyforge::shader_ini::fields[id - NID_ShaderFirst];
        int& value = options.*field.member;
        using Kind = slyforge::shader_ini::Kind;
        if (field.kind == Kind::Toggle) value = wrap ? !value : direction > 0;
        else if (field.kind == Kind::Quality)
        {
            constexpr int maximum = slyforge::PathTracingMax;
            value = wrap ? (value + 1) % (maximum + 1) : std::clamp(value + direction, 0, maximum);
        }
        else
        {
            constexpr int step = slyforge::ShaderLevelStep;
            int* ceiling = fromGraphics ? ShaderCeiling(id - NID_ShaderFirst) : nullptr;
            const int start = ceiling ? std::min(value, *ceiling) : value;
            const int next = direction > 0 ? (start / step + 1) * step : start > 0 ? ((start - 1) / step) * step : 0;
            if (!wrap && std::min(next, slyforge::ShaderLevelMax) == start) return true;
            if (ceiling)
            {
                sly3::quality::beginCustomEdit();
                *ceiling = slyforge::ShaderLevelMax;
                ceilingChanged = true;
            }
            value = wrap && next > slyforge::ShaderLevelMax ? 0 : std::min(next, slyforge::ShaderLevelMax);
        }
    }
    if ((ceilingChanged || options != previous) && !FSaveDisplaySettings(cane::userDirectory()))
    {
        std::fprintf(stderr, "settings: could not save SlyForge shaders in Settings.ini\n");
        return false;
    }
    return true;
}
#endif

std::string StrNative(int id)
{
    if (id >= NID_LanguageFirst) return StrLangStoreDisplayName(id - NID_LanguageFirst);
#if defined(_WIN32) && defined(SLY_RUNTIME_BEHAVIOR)
    if (id == NID_ShaderStudio) return slyforge::studio_page::plain(slyforge::live::title(0));
#endif
#if defined(_WIN32) || defined(SLY3_ANDROID_SHADERC)
    if (id == NID_ShaderPage) return StrPort(PTX_ShaderPage);
    if (id == NID_ShaderReset) return StrPort(PTX_ShaderReset);
    if (id >= NID_ShaderFirst && id < NID_ShaderReset)
    {
        const int index = id - NID_ShaderFirst;
        const auto& field = slyforge::shader_ini::fields[index];
        const int value = slyforge::shaderOptions.*field.member;
        using Kind = slyforge::shader_ini::Kind;
        if (field.kind == Kind::Quality)
        {
            static constexpr PTX quality[] = {PTX_Off, PTX_ShaderBalance, PTX_VrHigh};
            static_assert(std::size(quality) == slyforge::PathTracingMax + 1);
            return StrPortValue(s_shaderLabels[index], StrPort(quality[std::clamp(value, 0, slyforge::PathTracingMax)]));
        }
        if (field.kind == Kind::Toggle || !value) return StrPortOnOff(s_shaderLabels[index], value != 0);
        return StrPortValue(s_shaderLabels[index], std::to_string(value) + "%");
    }
#endif
    char ach[96];
    auto onOff = [](PTX ptx, bool f) { return StrPortOnOff(ptx, f); };
    switch (id)
    {
    case NID_GraphicsPage: return StrPort(PTX_GraphicsPreset) + "...";
    case NID_GraphicsPreset:
    {
        static constexpr PTX modes[] = {PTX_PresetCustom, PTX_PresetLow, PTX_PresetMedium, PTX_PresetHigh,
                                       PTX_PresetUltra, PTX_PresetCinematic};
        namespace q = sly3::quality;
        return StrPortValue(PTX_GraphicsPreset, StrPort(q::requested != q::active ? PTX_CinematicFallback : modes[int(q::active)]));
    }
    case NID_Aspect:
    {
        static const char* const asz[] = {nullptr, "4:3", "16:9", "16:10", "4:3 (PS2)", "16:9 (PS2)"};
        const int i = std::clamp(int(g_display.aspect), 0, 5);
        return StrPortValue(PTX_AspectRatio, i == 0 ? StrPort(PTX_FitToScreen) : std::string(asz[i]));
    }
    case NID_Resolution:
        std::snprintf(ach, sizeof(ach), g_display.internalHeight == 0 ? " (%d x %d)" : "%d x %d", g_display.renderWidth, g_display.renderHeight);
        return StrPortValue(PTX_Resolution, g_display.internalHeight == 0 ? StrPort(PTX_Native) + ach : std::string(ach));
    case NID_Msaa:
        if (g_display.msaaSamples > 1) std::snprintf(ach, sizeof(ach), "%dx", g_display.msaaSamples);
        return StrToGameText("MSAA") + StrPort(PTX_Sep) + (g_display.msaaSamples > 1 ? std::string(ach) : StrPort(PTX_Off));
    case NID_FrameRate:
        if (g_display.frameRate >= DISP_FRAMERATE_UNCAPPED) return StrPortValue(PTX_FrameRate, StrPort(PTX_Uncapped));
        std::snprintf(ach, sizeof(ach), "%d FPS", g_display.frameRate);
        return StrPortValue(PTX_FrameRate, ach);
    case NID_Window:
    {
        static const PTX aptx[] = {PTX_Windowed, PTX_Borderless, PTX_Fullscreen};
        return StrPortValue(PTX_WindowMode, StrPort(aptx[std::clamp(int(g_display.window), 0, 2)]));
    }
    case NID_Monitor: return StrPortValue(PTX_Monitor, StrMonitorChoice());
    case NID_HudPlacement:
    {
        static const char* const asz[] = {"4:3", "16:9", "16:10"};
        const int i = std::clamp(g_display.hudPlacement, 0, 3);
        return StrPortValue(PTX_HudPlacement, i == 3 ? StrPort(PTX_MatchScreen) : std::string(asz[i]));
    }
    case NID_Vsync: return onOff(PTX_VSync, g_display.fVsync);
    case NID_DrawDistance: return StrPortValue(PTX_DrawDistance, StrPortDecimal(g_display.drawDistance, 2) + "x");
    case NID_LongShadows: return onOff(PTX_LongShadows, g_display.fLongShadows);
    case NID_FastShadows: return onOff(PTX_FastShadows, g_display.fFastShadows);
    case NID_OutlineThickness:
    {
        if (!g_display.outlineThickness) return StrPortValue(PTX_OutlineThickness, "0% (" + StrPort(PTX_Off) + ")");
        char achPct[16];
        std::snprintf(achPct, sizeof(achPct), "%d%%", g_display.outlineThickness);
        return StrPortValue(PTX_OutlineThickness, achPct);
    }
    case NID_Upscale: return onOff(PTX_Upscaling, g_display.fUpscale);
    case NID_UpscaleMethod: return StrPortValue(PTX_UpscaleMethod, "FSR 1");
    case NID_UpscalePreset:
    {
        static const PTX aptx[] = {PTX_UltraQuality, PTX_Quality, PTX_Balanced, PTX_Performance};
        const int i = std::clamp(g_display.upscalePreset, 0, 3);
        char achPct[16];
        std::snprintf(achPct, sizeof(achPct), " (%d%%)", int(std::lround(100.0 / fsr::RScalePreset(i))));
        return StrPortValue(PTX_UpscalePreset, StrPort(aptx[i]) + achPct);
    }
    case NID_UpscaleSharpness:
    {
        char achPct[16];
        std::snprintf(achPct, sizeof(achPct), "%d%%", g_display.upscaleSharpness);
        return StrPortValue(PTX_UpscaleSharpness, achPct);
    }
    case NID_ExitToDesktop: return StrPort(FQuitToLauncher() ? PTX_QuitToLauncher : PTX_ExitToDesktop);   // (the Collection launcher)
    case NID_DisplayPage: return StrPort(PTX_DisplayOptions);
    case NID_ControlsPage: return StrPort(PTX_ControlsAndPrompts);
    case NID_PromptStyle:
    {
        // (the controllers' names stay as they are)
        static const char* const asz[cane::input::kPromptStyleLast + 1] = {nullptr, "PlayStation", "Xbox", "Nintendo", "Steam Deck", "Steam Controller", "PlayStation 4", "PlayStation 5", "Steam Controller (2026)", "Nintendo GameCube", "Nintendo Switch 2", "Wii Classic Controller", "Wii U Pro Controller", "Meta Quest Touch", "Valve Index", "Steam Frame", "HTC Vive", "Pico"};
        const int i = std::clamp(g_pcinput.promptStyle, 0, cane::input::kPromptStyleLast);
        return StrPortValue(PTX_ButtonIcons, i == 0 ? StrPort(PTX_Auto) : std::string(asz[i]));
    }
    case NID_AlwaysPs: return onOff(PTX_OriginalPsIcons, g_pcinput.fAlwaysOriginalPs);
    case NID_InstantSkip: return onOff(PTX_InstantSkip, g_pcinput.fInstantSkipCutscenes);
    case NID_MouseCamera: return onOff(PTX_MouseCamera, g_pcinput.fMouseCamera);
    case NID_MouseSens: std::snprintf(ach, sizeof(ach), "%d%%", g_pcinput.mouseSensitivity); return StrPortValue(PTX_MouseSensitivity, ach);
    case NID_AimSens: std::snprintf(ach, sizeof(ach), "%d%%", g_pcinput.mouseAimSensitivity); return StrPortValue(PTX_MouseAimSensitivity, ach);
    case NID_InvertPage: return StrPort(PTX_InvertControlsPage);
    // (the controller's rows: the right stick's icon, the device's, promptglyph.h)
    case NID_PadInvertX: return "&2)&. " + onOff(PTX_PadInvertCameraX, g_pcinput.fPadInvertCameraX);
    case NID_PadInvertY: return "&2)&. " + onOff(PTX_PadInvertCameraY, g_pcinput.fPadInvertCameraY);
    case NID_InvertX: return onOff(PTX_MouseInvertCameraX, g_pcinput.fMouseInvertX);
    case NID_InvertY: return onOff(PTX_MouseInvertCameraY, g_pcinput.fMouseInvertY);
    case NID_BinocInvertX: return onOff(PTX_MouseInvertBinocX, g_pcinput.fMouseInvertBinocX);
    case NID_BinocInvertY: return onOff(PTX_MouseInvertBinocY, g_pcinput.fMouseInvertBinocY);
    case NID_TurretInvertX: return onOff(PTX_MouseInvertTurretX, g_pcinput.fMouseInvertTurretX);
    case NID_TurretInvertY: return onOff(PTX_MouseInvertTurretY, g_pcinput.fMouseInvertTurretY);
    case NID_WheelZoom: return onOff(PTX_MouseWheelZoom, g_pcinput.fMouseWheelZoom);
    case NID_MouseMenus: return onOff(PTX_MouseInMenus, g_pcinput.fMouseMenus);
    case NID_HackMouse: return onOff(PTX_MouseAimInHacking, g_pcinput.fHackMouseAim);
    case NID_KeyboardPage: return StrPort(PTX_KeyboardMapping);
    case NID_AutoCameraRotation: return onOff(PTX_AutoCameraRotation, g_pcinput.fAutoCameraRotation);
    case NID_TunnelStick: return onOff(PTX_TunnelStick, g_saveopts.fTunnelStick);
    case NID_RemapPage: return StrPort(PTX_RemapPage);
    case NID_Trophies: return StrPort(PTX_Trophies);
    case NID_AudioPage: return StrPort(PTX_AudioDevicesPage);
    case NID_AudioOutput: return StrPortValue(PTX_OutputDevice, StrAudioDevice(g_saveopts.outputDevice, false, PTX_SystemDefault, PTX_OutputDevice));
    case NID_AudioInput: return StrPortValue(PTX_InputDevice, StrAudioDevice(g_saveopts.inputDevice, true, PTX_SystemDefault, PTX_InputDevice));
    case NID_AudioHeadsetOutput:
        return StrPortValue(PTX_HeadsetOutputDevice, StrAudioDevice(g_saveopts.headsetOutputDevice, false, PTX_SameAsOutput, PTX_HeadsetOutputDevice));
    case NID_ControllerSpeaker: return onOff(PTX_ControllerSpeaker, g_saveopts.fControllerSpeaker);
    case NID_ResetKeys: return StrPort(PTX_ResetKeyboardMapping);
    default:
        if (id >= NID_KeyFirst && id < NID_KeyFirst + int(PCA_Max) + 4)
        {
            static const PTX aptx[] = {PTX_MoveForward, PTX_MoveBack, PTX_MoveLeft, PTX_MoveRight, PTX_Square, PTX_Circle,
                                       PTX_Cross, PTX_Triangle, PTX_Start, PTX_Select, PTX_Max, PTX_Max, PTX_Max, PTX_Max,
                                       PTX_Max, PTX_Max, PTX_CameraLeft, PTX_CameraRight, PTX_CameraUp, PTX_CameraDown};
            static const char* const aszButton[] = {"L1", "R1", "L2", "R2", "L3", "R3"};   // (PTX_Max: the button's own name)
            const int i = id - NID_KeyFirst;
            const int key = i < PCA_Max ? g_pcinput.keyboard[size_t(i)] : g_pcinput.cameraKeys[size_t(i - PCA_Max)];
            const std::string label = aptx[i] == PTX_Max ? std::string(aszButton[i - 10]) : StrPort(aptx[i]);
            return label + StrPort(PTX_Sep) + (s_ikeyCapture == i ? StrPort(PTX_PressAKey) : StrPortKeyName(key));
        }
        return "";
    }
}

bool ApplyDisplay()
{
    if (g_gl.window)
    {
        ApplyDisplaySettings(g_gl.window);
        int w = 0, h = 0;
        glfwGetFramebufferSize(g_gl.window, &w, &h);
        if (w > 0 && h > 0) LayoutDisplay(w, h);
    }
    return FSaveDisplaySettings(cane::userDirectory());
}

// a controls option's next value (pcinput.h), saved with the display options (system_settings.dat)
void CycleControls(MENUENT& e)
{
    PCINPUTOPT& o = g_pcinput;
    auto nextOf = [](int n, std::initializer_list<int> an) {
        auto it = std::find(an.begin(), an.end(), n);
        return (it == an.end() || it + 1 == an.end()) ? *an.begin() : it[1];
    };
    switch (e.id)
    {
    case NID_PromptStyle: o.promptStyle = (o.promptStyle + 1) % (cane::input::kPromptStyleLast + 1); break;
    case NID_AlwaysPs: o.fAlwaysOriginalPs = !o.fAlwaysOriginalPs; break;
    case NID_InstantSkip: o.fInstantSkipCutscenes = !o.fInstantSkipCutscenes; break;
    case NID_MouseCamera: o.fMouseCamera = !o.fMouseCamera; break;
    case NID_MouseSens: o.mouseSensitivity = nextOf(o.mouseSensitivity, {25, 50, 75, 100, 150, 200, 300, 400, 500}); break;
    case NID_AimSens: o.mouseAimSensitivity = nextOf(o.mouseAimSensitivity, {25, 50, 75, 100, 150, 200, 300, 400, 500}); break;
    case NID_InvertX: o.fMouseInvertX = !o.fMouseInvertX; break;
    case NID_InvertY: o.fMouseInvertY = !o.fMouseInvertY; break;
    case NID_PadInvertX: o.fPadInvertCameraX = !o.fPadInvertCameraX; break;
    case NID_PadInvertY: o.fPadInvertCameraY = !o.fPadInvertCameraY; break;
    case NID_BinocInvertX: o.fMouseInvertBinocX = !o.fMouseInvertBinocX; break;
    case NID_BinocInvertY: o.fMouseInvertBinocY = !o.fMouseInvertBinocY; break;
    case NID_TurretInvertX: o.fMouseInvertTurretX = !o.fMouseInvertTurretX; break;
    case NID_TurretInvertY: o.fMouseInvertTurretY = !o.fMouseInvertTurretY; break;
    case NID_WheelZoom: o.fMouseWheelZoom = !o.fMouseWheelZoom; break;
    case NID_MouseMenus: o.fMouseMenus = !o.fMouseMenus; break;
    case NID_HackMouse: o.fHackMouseAim = !o.fHackMouseAim; break;
    case NID_AutoCameraRotation: o.fAutoCameraRotation = !o.fAutoCameraRotation; break;
    case NID_TunnelStick: g_saveopts.fTunnelStick = !g_saveopts.fTunnelStick; break;
    case NID_ResetKeys:
    {
        const PCINPUTOPT d = PcInputDefaults();
        o.keyboard = d.keyboard;
        o.cameraKeys = d.cameraKeys;
        break;
    }
    default: return;
    }
    FSaveDisplaySettings(cane::userDirectory());
}

// (the keyboard mapping) the key just pressed into row i: an action's key, or a camera key; a key another row has
// moves there (the two swap)
void BindKey(int i, int key)
{
    PCINPUTOPT& o = g_pcinput;
    int* pkey = i < PCA_Max ? &o.keyboard[size_t(i)] : &o.cameraKeys[size_t(i - PCA_Max)];
    if (i >= PCA_Max && cane::settings::mouseBinding(key)) return;   // (the camera keys are keys)
    const int old = *pkey;
    for (int& k : o.keyboard) if (k == key) k = old;
    for (int& k : o.cameraKeys) if (k == key) k = cane::settings::mouseBinding(old) ? cane::settings::kKeyUnknown : old;
    *pkey = key;
    FSaveDisplaySettings(cane::userDirectory());
}

// (upscaling) the rows shown where FSR 1 can run (fsr.h FAvailable)
bool FUpscaleRowsShown() { return g_gl.window && fsr::FAvailable(); }
// Upscaling's rows (fSubOnly: only the method, preset and sharpness, those while it is on), with the page's select function
void AppendUpscaleRows(std::vector<MENUENT>& a, uint32_t pfnSelect, bool fSubOnly)
{
    if (!FUpscaleRowsShown()) return;
    for (int id = fSubOnly ? int(NID_UpscaleMethod) : int(NID_Upscale); id <= NID_UpscaleSharpness; ++id)
    {
        if (id != NID_Upscale && !g_display.fUpscale) break;
        MENUENT e;
        e.id = id;
        e.pfnSelect = pfnSelect;
        a.push_back(e);
    }
}
// Outline Thickness: Cross steps up and wraps round, left / right step down / up and stop at the ends
void StepOutlineThickness(int n, bool fWrap)
{
    namespace st = cane::settings;
    int v = (g_display.outlineThickness / st::kOutlineThicknessStep + n) * st::kOutlineThicknessStep;
    v = v > st::kOutlineThicknessMax ? (fWrap ? st::kSly3OutlineThicknessMin : st::kOutlineThicknessMax)
      : v < st::kSly3OutlineThicknessMin ? (fWrap ? st::kOutlineThicknessMax : st::kSly3OutlineThicknessMin) : v;
    g_display.outlineThickness = v;
}

// Confirm advances and wraps. Directional input on continuous values stops
// at the two ends even when the analog stick is held.
int AdjustNumber(int value, int lo, int hi, int step, int direction, bool wrap)
{
    const int next = value + step * direction;
    return wrap && next > hi ? lo : std::clamp(next, lo, hi);
}

// The display wheel and the pause overlay both edit the actual display.
// Only the wheel splices its FSR rows into the current MENUENT vector.
bool CycleNative(int id, int direction = 1, bool wrap = true, const sly3::pausehud::State* panel = nullptr)
{
    if (panel && (id == NID_Resolution || id == NID_Msaa || id == NID_DrawDistance ||
                  id == NID_LongShadows || id == NID_FastShadows || id == NID_Upscale || id == NID_UpscalePreset))
        sly3::quality::beginCustomEdit();
    const auto cycle = [direction](int n, int count) { return (n + direction + count) % count; };
    const auto choose = [direction](int value, auto first, auto last) {
        if (direction > 0)
        {
            const auto next = std::upper_bound(first, last, value);
            return next == last ? *first : *next;
        }
        const auto next = std::lower_bound(first, last, value);
        return next == first ? *(last - 1) : *(next - 1);
    };
    switch (id)
    {
    case NID_Aspect: g_display.aspect = DISPASPECT(cycle(int(g_display.aspect), 6)); break;
    case NID_Resolution:
    {
#if defined(__SWITCH2__)
        static const int an[] = {0, 360, 480, 720, 1080, 1440, 2160};   // (the Switch 2: up to 2160 lines)
#elif defined(__SWITCH__)
        static const int an[] = {0, 360, 480, 720, 1080};   // (the Switch: up to the docked screen's 1080 lines)
#else
        static const int an[] = {0, 360, 480, 720, 1080, 1440, 2160};
#endif
        // Step from the displayed scene height when leaving FSR, even if a
        // different manual height was stored before the preset was selected.
        const bool fromFsr = panel && g_display.fUpscale && FUpscaleRowsShown();
        const int height = fromFsr ? g_display.renderHeight : g_display.internalHeight;
        if (fromFsr) sly3::quality::limits.scale = 100;
        if (panel) g_display.fUpscale = false;
        g_display.internalHeight = choose(height, std::begin(an), std::end(an));
        break;
    }
    case NID_Msaa:
    {
        static const int an[] = {0, 2, 4, 8};
        const auto last = panel ? std::upper_bound(std::begin(an), std::end(an), panel->maxSamples) : std::end(an);
        const int samples = panel ? g_gl.msaa : g_display.msaaSamples;
        g_display.msaaSamples = choose(samples > 1 ? samples : 0, std::begin(an), last);
        break;
    }
    case NID_FrameRate:
    {
#if defined(__SWITCH2__)
        std::vector<int> an = {30, 60, 120};   // (the Switch 2: 120 where the display allows it)
#elif defined(__SWITCH__)
        std::vector<int> an = {30, 60};   // (the Switch: its display's 60 Hz and half of it)
#elif defined(CANE_IOS)
        std::vector<int> an = {30, 60};   // (iOS: and the display's own rate, 120 on ProMotion: the rates it paces, display.cpp)
#else
        // (the launcher's list: these, the monitor's refresh rate, Uncapped)
        std::vector<int> an = {30, 60, 90, 120, 144, 240, DISP_FRAMERATE_UNCAPPED};
#endif
        if (const int hz = DisplayRefreshRate(g_gl.window); hz >= 30 && hz < DISP_FRAMERATE_UNCAPPED) an.push_back(hz);
        std::sort(an.begin(), an.end());
        an.erase(std::unique(an.begin(), an.end()), an.end());
        g_display.frameRate = choose(g_display.frameRate, an.begin(), an.end());
        break;
    }
    case NID_Window: g_display.window = DISPWINDOW(cycle(int(g_display.window), 3)); break;
    case NID_Monitor:
        // (Primary, then each connected monitor; the display applied after the switch moves the window there: display.h)
        g_display.monitor = cane::monitor::step(cane::monitor::connected().list, g_display.monitor, direction);
        std::printf("display: monitor %s\n", g_display.monitor.empty() ? "Primary" : g_display.monitor.c_str());
        break;
    case NID_Vsync: g_display.fVsync = !g_display.fVsync; break;
    case NID_HudPlacement: g_display.hudPlacement = cycle(std::clamp(g_display.hudPlacement, 0, 3), 4); break;
    case NID_LongShadows: g_display.fLongShadows = !g_display.fLongShadows; break;
    case NID_FastShadows: g_display.fFastShadows = !g_display.fFastShadows; break;
    case NID_OutlineThickness: StepOutlineThickness(direction, wrap); break;
    case NID_Upscale:
        g_display.fUpscale = !g_display.fUpscale;
        // (the method, preset and sharpness rows exist only while it is on: right after it; the page keeps room for them)
        if (PAGE* pg = PpageCur(); !panel && pg)
        {
            auto& a = pg->aent;
            std::erase_if(a, [](const MENUENT& row) { return row.id >= NID_UpscaleMethod && row.id <= NID_UpscaleSharpness; });
            if (g_display.fUpscale)
                for (size_t i = 0; i < a.size(); ++i)
                    if (a[i].id == NID_Upscale)
                    {
                        std::vector<MENUENT> arow;
                        AppendUpscaleRows(arow, a[i].pfnSelect, true);
                        a.insert(a.begin() + std::ptrdiff_t(i) + 1, arow.begin(), arow.end());
                        break;
                    }
        }
        break;
    case NID_UpscaleMethod: break;   // (FSR 1 only, for now)
    case NID_UpscalePreset: g_display.upscalePreset = cycle(g_display.upscalePreset, 4); break;
    case NID_UpscaleSharpness:
        g_display.upscaleSharpness = AdjustNumber(g_display.upscaleSharpness, 0, 100, panel ? 5 : 10, direction, wrap);
        break;
    case NID_DrawDistance:
    {
        if (panel)
        {
            const int distance = int(std::lround(g_display.drawDistance * 100.f));
            g_display.drawDistance = AdjustNumber(distance, 75, 300, 25, direction, wrap) / 100.f;
            break;
        }
        static const float ag[] = {0.75f, 1.0f, 1.5f, 2.0f, 3.0f};
        int i = 0;
        while (i < 5 && std::fabs(ag[i] - g_display.drawDistance) > 0.01f) ++i;
        g_display.drawDistance = ag[(i + 1) % 5];
        break;
    }
    default: return false;
    }
    return ApplyDisplay();
}

bool FCameraOption(int kind, int axis)
{
    const bool invert = axis ? g_pcinput.fPadInvertCameraY : g_pcinput.fPadInvertCameraX;
    return cane::settings::sly3CameraReversed(g_saveopts.camPreference, kind, axis, invert);
}

// orig3 0x001D3DF0 (an option entry shows the setting's value)
// (PC, Settings.ini: display.h SAVEOPTS) the save's option flags mirror the options: every record the game keeps or
// writes carries them (the original, or an older build, that loads the save gets the same options). The values equal
// to the defaults are the record's zero bytes, so a default run leaves records as the original's. (Sly 3's camera
// options, 0x8F..0x92 per camera kind, stay in the save as in the original.)
void SyncRecordOptions()
{
    if (!g_saveopts.fStore) return;
    auto setB = [](const char* name, bool f) { if (const CRef r = RefSetting(name); r.m_tagk != TAGK_Nil && (NRef(r) != 0) != f) SetSettingB(name, f); };
    setB("fNoVibration", !g_fControllerVibration);
    if (const CRef r = RefSetting("nMixerMode"); r.m_tagk != TAGK_Nil && NRef(r) != g_saveopts.speakers) SetSettingN("nMixerMode", g_saveopts.speakers);
    auto setVolume = [](const char* name, float g) {
        const float u = cane::settings::saveComplement(g);
        if (const CRef r = RefSetting(name); r.m_tagk != TAGK_Nil && GRef(r) != u) SetSettingF(name, u);
    };
    setVolume("uMusicVolume", g_saveopts.gMusic);
    setVolume("uEffectsVolume", g_saveopts.gEffects);
    setB("fUseHeadset", g_saveopts.fHeadset);
    // the Camera Options of the seven camera kinds (0x345F90)
    for (int kind = 0; kind < 7; ++kind)
        for (int a = 0; a < 2; ++a)
            if (const CRef r = RefCamPref(kind, a != 0); r.m_tagk != TAGK_Nil && (NRef(r) != 0) != FCameraOption(kind, a))
                SetCamPref(kind, a != 0, FCameraOption(kind, a));
}

void InitOptionText(MENUENT& e)
{
    if (g_saveopts.fStore)
        switch (e.id)
        {
        case 0x5C: case 0x5D: case 0x5E: e.id = g_saveopts.speakers == 1 ? 0x5C : g_saveopts.speakers == 2 ? 0x5D : 0x5E; return;
        case 0x5F: case 0x60: e.id = g_saveopts.fHeadset ? 0x5F : 0x60; return;
        case 0x58: case 0x59: e.id = g_fControllerVibration ? 0x58 : 0x59; return;
        case 0x8F: case 0x90: e.id = FCameraOption(std::clamp(s_kindCamera, 0, 7), 0) ? 0x90 : 0x8F; return;
        case 0x91: case 0x92: e.id = FCameraOption(std::clamp(s_kindCamera, 0, 7), 1) ? 0x92 : 0x91; return;
        default: break;
        }
    switch (e.id)
    {
    case 0x5C: case 0x5D: case 0x5E:   // Speakers (nMixerMode 1 mono, 2 stereo, else surround)
        switch (NRef(RefSetting("nMixerMode")))
        {
        case 1: e.id = 0x5C; break;
        case 2: e.id = 0x5D; break;
        default: e.id = 0x5E; break;
        }
        break;
    case 0x5F: case 0x60: e.id = NRef(RefSetting("fUseHeadset")) ? 0x5F : 0x60; break;   // (orig3: 0x475000, a headset found)
    case 0x58: case 0x59: e.id = FVibrationEnabled() ? 0x58 : 0x59; break;                 // (0x210DE0 on the player's pad)
    case 0x8F: case 0x90: e.id = NRef(RefCamPref(s_kindCamera, false)) ? 0x90 : 0x8F; break;
    case 0x91: case 0x92: e.id = NRef(RefCamPref(s_kindCamera, true)) ? 0x92 : 0x91; break;
    default: break;
    }
}

// orig3 0x001D3FC0 (the option's value into the settings)
void ApplyOption(const MENUENT& e)
{
    switch (e.id)
    {
    case m3::TX_MUSIC: case m3::TX_EFFECTS: case m3::TX_CENTER: SetMenuState(9); break;   // (the slider accepted)
    case 0x5E: SetSettingN("nMixerMode", 0); break;
    case 0x5D: SetSettingN("nMixerMode", 2); break;
    case 0x5C: SetSettingN("nMixerMode", 1); break;
    case 0x5F: case 0x60: SetSettingB("fUseHeadset", e.id == 0x5F); break;
    case 0x58: case 0x59: SetVibrationOption(e.id == 0x59); break;
    case 0x8F: case 0x90: SetCamPref(s_kindCamera, false, e.id == 0x90); break;
    case 0x91: case 0x92: SetCamPref(s_kindCamera, true, e.id == 0x92); break;
    default: break;
    }
    if (g_saveopts.fStore)
    {
        // (PC) the option into Settings.ini (display.h SAVEOPTS), which the launcher shows too
        bool fSave = true;
        switch (e.id)
        {
        case 0x5E: g_saveopts.speakers = cane::settings::Speakers_Surround; break;
        case 0x5D: g_saveopts.speakers = cane::settings::Speakers_Stereo; break;
        case 0x5C: g_saveopts.speakers = cane::settings::Speakers_Mono; break;
        case 0x58: case 0x59: g_fControllerVibration = e.id == 0x58; break;
        case 0x5F: case 0x60: g_saveopts.fHeadset = e.id == 0x5F; break;
        case 0x8F: case 0x90: g_saveopts.camPreference[std::clamp(s_kindCamera, 0, 7)][0] = e.id == 0x90; break;
        case 0x91: case 0x92: g_saveopts.camPreference[std::clamp(s_kindCamera, 0, 7)][1] = e.id == 0x92; break;
        case m3::TX_MUSIC: case m3::TX_EFFECTS: break;
        default: fSave = false; break;
        }
        if (fSave) FSaveDisplaySettings(cane::userDirectory());
    }
    ApplyGameSettings(g_gamesave);   // orig3 0x21D360(the record): the settings take effect
}

// orig3 0x001D4510 (the next of the option's values)
void CycleOption(MENUENT& e)
{
    const int c = e.n;
    if (c <= 0) return;
    int i = 0;
    while (i < c && ReadMenuTextId(e.vaTab + 4 * uint32_t(i)) != e.id) ++i;
    e.id = ReadMenuTextId(e.vaTab + 4 * uint32_t((i + 1) % c));
    ApplyOption(e);
    e.grf |= 2;
}

// orig3 0x001D3B58 (state 10: the slider follows left / right)
void UpdateSlider(PAGE& pg, MENUENT& e)
{
    const int n = NStepLeftRight();
    if (n == 0) return;
    if (e.id != m3::TX_MUSIC && e.id != m3::TX_EFFECTS) return;
    if (g_saveopts.fStore)
    {
        // (PC) Settings.ini's music / effects volume (the launcher's sliders: the user's factor, sound.cpp), the record's
        // mirror kept (SyncRecordOptions); saved when the slider is let go (ApplyOption)
        float& gs = e.id == m3::TX_MUSIC ? g_saveopts.gMusic : g_saveopts.gEffects;
        gs = std::clamp(std::round((gs + float(n) * 0.1f) * 100.0f) / 100.0f, 0.0f, 1.0f);
        ApplySoundOptions();
        SyncRecordOptions();
        SetScreenObjFraction(pg.plo, m3::PART_FRACTION, gs);
        return;
    }
    // the channel's volume (music channel 1, effects 0 and 3); the record keeps its complement
    const char* name = e.id == m3::TX_MUSIC ? "uMusicVolume" : "uEffectsVolume";
    const float g = std::clamp(1.0f - GRef(RefSetting(name)) + float(n) * 0.1f, 0.0f, 1.0f);
    if (e.id == m3::TX_MUSIC) SetSoundChannelVolume(1, 1, g);
    else
    {
        SetSoundChannelVolume(0, 1, g);
        SetSoundChannelVolume(3, 1, g);
    }
    SetSettingF(name, 1.0f - g);
    SetScreenObjFraction(pg.plo, m3::PART_FRACTION, g);
}

// orig3 0x001D4498 (the slider left with Triangle / START: back to the value it had)
void CancelSlider(PAGE& pg, const MENUENT& e)
{
    (void)pg;
    (void)e;
    SetMenuState(9);
}

// ------------------------------------------------------------ the slots' pages (0x1D1470 / 0x1D1568 / 0x1D1708)
float DtSlot(int i) { return GRef(RefProgressOfSlot(i, {"dt"})); }

// QoL (Q4, as Sly 2's port): the data access pages show kSlotsPerPage slots of kSlotPages pages (frontend.h); L1 / R1
// cycle the pages. Page 1 is the original's three slots, and it opens there exactly as the original's.
int s_ipageSlot = 0;
int IslotOfRow(int irow) { return s_ipageSlot * kSlotsPerPage + irow; }

std::string StrSlotPage()
{
    char ach[64];
    std::snprintf(ach, sizeof(ach), StrPort(PTX_SlotPage).c_str(), s_ipageSlot + 1, kSlotPages);
    return std::string("&2L&. ") + ach + " &2R&.";
}

// the save into the target slot (0x1D1648: the warning first, else "Saving..." and the write)
void SaveToTarget()
{
    g_islotChosen = s_islotTarget;
    if (!NRef(RefSetting("fAutosaveWarned"))) ShowCard(m3::MSG_AUTOSAVE, 2);
    else
    {
        ShowCard(m3::MSG_SAVING, 2);
        FWriteSaveSlot(g_islotChosen);
    }
}

void SelectEntry(MENUENT& e);

// a slot's record cleared, keeping its settings (orig3 0x1D1470 / 0x1D1568 -> 0x21D010(block, 1): the 7 settings keys
// when the block is valid, the language set; savedata.cpp ResetGameSave3)
void ResetSlotKeepSettings(int islot)
{
    ApplyVibrationSetting();
    SAVESLOT& sl = g_aslot[islot];
    GAMESAVE gs = sl.fFile ? sl.save : GAMESAVE{};
    ResetGameSave3(gs, true);
    sl.save = gs;
}

// ------------------------------------------------------------ Control Help (0x1D5058)
// orig3: the players' vt slot 91 (Sly 0x1F5020, Bentley 0x1F5178, Murray 0x1F5268): the text of Control Help's line k
// (0 the title, 1..12 the buttons: the parts 0x345F58[k], script strings 917 + k), in the one-player game and on foot
// (in a vehicle, actor +0x1460, the steering lines; the two-player game's own lines: not natively)
int IdControlHelpText(LO* player, int k)
{
    static const int s_aidSly[13] = {0x257, 0x258, 0x200, 0x252, 0x253, 0x206, 0x206, 0x254, 0x205, 0x206, 0x202, 0x201, 0x204};
    static const int s_aidBentley[13] = {0x214, 0x215, 0x200, 0x20F, 0x210, 0x206, 0x206, 0x211, 0x213, 0x206, 0x212, 0x201, 0x204};
    static const int s_aidMurray[13] = {0x232, 0x233, 0x200, 0x231, 0x22F, 0x206, 0x206, 0x230, 0x205, 0x206, 0x202, 0x201, 0x204};
    if (!player || k < 0 || k > 12) return -1;
    const CID cid = player->Cid();
    if (FCidDerivedFrom(cid, sly3::CID_JT)) return s_aidSly[k];
    if (FCidDerivedFrom(cid, sly3::CID_BENTLEY)) return s_aidBentley[k];
    if (FCidDerivedFrom(cid, sly3::CID_MURRAY)) return s_aidMurray[k];
    // (AUDIT4 PLAYER-01 / 23: the Guru 0x1F5470, the Panda King 0x1F54E0, Penelope 0x1F5648; -1 an empty line)
    struct ROW { int k, id; };
    auto find = [k](std::initializer_list<ROW> a) { for (const ROW& r : a) if (r.k == k) return r.id; return -1; };
    if (FCidDerivedFrom(cid, sly3::CID_GURU)) return find({{12, 0x204}, {0, 0x251}, {1, 0x250}, {2, 0x200}, {5, 0x24D}, {7, 0x24E}, {8, 0x205}, {10, 0x24F}});
    if (FCidDerivedFrom(cid, sly3::CID_PANDA_KING)) return find({{12, 0x204}, {0, 0x237}, {1, 0x238}, {2, 0x200}, {4, 0x235}, {5, 0x234}, {7, 0x236}, {10, 0x202}});
    if (FCidDerivedFrom(cid, sly3::CID_PENELOPE)) return find({{12, 0x204}, {0, 0x23E}, {1, 0x23B}, {2, 0x23C}, {3, 0x239}, {4, 0x23A}, {7, 0x23D}});
    // (s3fix-ai3, AUDIT4 AI-14) Carmelita's slot 91 (orig3 0x1F52F0); in the two-player frame mode (D_0036DBE0 == 2) 5 and 7
    // are 0x206 / 0x21E, else 7 is 0x21D
    if (FCidDerivedFrom(cid, sly3::CID_CARMELITA))
    {
        if (const int id = find({{12, 0x204}, {0, 0x220}, {1, 0x21B}, {2, 0x200}, {4, 0x21C}, {3, 0x21F}, {8, 0x21A}, {10, 0x203}}); id != -1) return id;
        if (s_psw && s_psw->nScreenMode3 == 2) return find({{5, 0x206}, {7, 0x21E}});
        return k == 7 ? 0x21D : -1;
    }
    // the vehicles' slot 91 (AUDIT4 MODES-25): the planes 0x52 (orig3 0x1F53A8), the rowboat 0x53 (0x1F57E0), the jolly
    // boat 0x54 (0x1F5838), the diver 0x57 (0x1F5550), the ships 0x58 (0x1F56B0), the power-up SO 0x56 (0x1F5720)
    if (k == 12 && (FCidDerivedFrom(cid, 0x52) || FCidDerivedFrom(cid, 0x53) || FCidDerivedFrom(cid, 0x57) || FCidDerivedFrom(cid, 0x58) ||
                    FCidDerivedFrom(cid, 0x56)))
        return 0x204;
    if (FCidDerivedFrom(cid, 0x52))
    {
        static const int s_aid[13] = {0x20E, 0x20B, 0x20D, 0x20A, 0x207, -1, -1, 0x20C, 0x208, -1, -1, -1, 0x204};
        if (k == 5)   // (D_0036DBE0 == 2: the two-player game; world 0x23 (35): the dogfight's)
            return NChallengeMode3() == 2 ? 0x206 : WidCur3() == 0x23 ? 0x209 : -1;
        return s_aid[k];
    }
    if (FCidDerivedFrom(cid, 0x53))
    {
        if (FCidDerivedFrom(cid, 0x54))
        {
            if (k == 0) return 0x264;
            if (k == 8 && FJollyCannon3(player)) return 0x265;
        }
        switch (k) { case 0: return 0x260; case 2: return 0x261; case 4: return 0x262; case 7: return 0x263; default: return -1; }
    }
    if (FCidDerivedFrom(cid, 0x57))
    {
        static const int s_aid[13] = {0x22D, 0x22B, -1, -1, 0x229, 0x22A, -1, 0x22C, 0x227, -1, -1, -1, 0x204};
        if (k == 2 || k == 3)
        {
            const int wid = WidCur3();
            if (wid == 0x21) return k == 2 ? 0x225 : 0x228;
            if (wid == 0x24) return k == 2 ? 0x226 : 0x22E;
            return -1;
        }
        return s_aid[k];
    }
    if (FCidDerivedFrom(cid, 0x58))
    {
        static const int s_aid[13] = {0x24C, 0x246, 0x247, 0x247, 0x247, -1, 0x24A, 0x248, -1, 0x24B, 0x249, -1, 0x204};
        return s_aid[k];
    }
    if (FCidDerivedFrom(cid, 0x56))
    {
        // (orig3 0x1F5720) 8: the weapon's line 0x25E once the progress powerUps.fAcquiredWebcamWeapon is set (0x140738);
        // 5 / 6 / 9: 0x25F when the world's Bentley (D_0036B250) has the Grapple-Cam (13) on that selection's button
        // (0x154798 & D_00346F80: 5 L1, 6 L2, 9 R2)
        switch (k)
        {
        case 0: return 0x25A;
        case 2: return 0x25B;
        case 4: return 0x25C;
        case 1: return 0x25D;
        case 10: return 0x203;
        case 8: return GrappleProgressWeapon3() ? 0x25E : -1;
        case 5: case 6: case 9:
        {
            BENTLEY* pb = PbentleyGlobal();
            const uint32_t grf = k == 5 ? 0x4 : k == 6 ? 0x1 : 0x2;
            return pb && (GrfAbilityButton(pb, sly3::Item2FromItem3(13)) & grf) ? 0x25F : -1;
        }
        default: return -1;
        }
    }
    // the base SO's slot 91 (orig3 0x1F4F40): by the object's oid (0x1C8768, its oid or alias): 0x7D3 the RC car, 0x7D4
    // the dump truck (AUDIT5 MODES5-08)
    if (FCidDerivedFrom(cid, sly3::CID_SO))
    {
        auto foid = [player](int oid) { return player->oid == oid || player->oidInstance == oid; };
        if (foid(0x7D3)) return find({{0, 0x219}, {2, 0x217}, {7, 0x218}, {4, 0x216}, {8, 0x216}, {12, 0x204}});
        if (foid(0x7D4)) return find({{0, 0x221}, {2, 0x222}, {1, 0x223}, {7, 0x224}, {12, 0x204}});
    }
    return -1;
}
// orig3 0x001D5598: the game menu (world 0, dvd_menu)
void ExitToGameMenu()
{
    SetEpMenuReturn3(IepisodeCur());   // (back on this episode's page: epmenu3.h)
    // (0x187040, the current job's end: a game of the chooser's lists ends by 0x283F70 instead)
    if (FChallengeRunning3())
    {
        EndChallenge3(s_psw);
        return;
    }
    RequestTransition(s_psw, g_disc.PbElf(sly3::VA_WORLD_KEYS, 64), sly3::WORLD_BOOT_ARRIVAL, -1, 0, -1);
    if (FScripts3Active()) AbandonJob3(s_psw, g_tasks3.pjobCur);
    else if (s_psw && s_psw->tasks.pjobCur) EndJob(s_psw, s_psw->tasks.pjobCur);
}
LO* PloMenuPlayer() { return s_psw ? PloPoCurrent(s_psw) : nullptr; }   // (orig3 the menu +0x18: the pad's player)

// ------------------------------------------------------------ the pages' tables
// orig3 0x001D48D0: the pause menu's entries (0x345DA0, 11) for the current game (a0: the job, -1 none)
std::vector<MENUENT> AentPause()
{
    std::vector<MENUENT> a;
    const int iep = IepisodeCur();
    const int wid = WidCur3();
    const bool fJob = s_psw && (FScripts3Active() ? g_tasks3.pjobCur != nullptr : s_psw->tasks.pjobCur != nullptr);   // (0x4794C4)
    for (const MENUENT& e : AentFromElf(m3::VA_PAUSE, 11))
    {
        bool f = true;
        switch (e.id)
        {
        // (0x4BC244 +0x50: the mode of the game the chooser's lists started (challenge3.h): 2 two players; -1 none)
        case m3::TX_EXIT_2P: f = NChallengeMode3() == 2; break;                        // two player only
        case m3::TX_EXIT_MENU:                                                         // not in the prologue / 2P
            f = NChallengeMode3() == 2 ? false : NChallengeMode3() >= 0 ? true : iep != sly3::EP_Intro;
            break;
        case m3::TX_ABANDON:
            f = NChallengeMode3() == -1 && fJob && iep != sly3::EP_Intro && iep != sly3::EP_Isle && wid != 24 && wid != 25;
            break;
        case m3::TX_OTHERJOBS: f = false; break;                                       // (the original never offers it)
        // Job Help (0x7A): the job help widget 0x46FAA0's screen object 1389 (D_0046FAD4) outside dvd_menu (0x25E150)
        case m3::TX_JOBHELP: f = FJobHelpAvailable3(); break;
        case m3::TX_CTRLHELP: f = IdControlHelpText(PloMenuPlayer(), 12) != -1; break;   // (the player's slot 91(12))
        // The 3-D resets: with a checkpoint task (0x4794CC: SW +0x404C) and a game that can be 3-D (0x18AE00), Reset in
        // 3-D while the picture is 2-D (GAME +0xC bit 1 clear), Reset in 2-D while it is 3-D. Only with the 3D Mode
        // setting on (Settings.ini [Graphics] 3D Mode, the launcher's toggle; gauge3.h FAsk3d3): off, never offered
        case m3::TX_RESET3D: case m3::TX_RESET2D:
            f = FAsk3d3() && g_tasks3.ptaskCur && F3dChoosable3() && ((g_grfGame3 & 2) != 0) == (e.id == m3::TX_RESET2D);
            if (std::getenv("SLY3_MENULOG"))
                std::printf("menu: 0x%X ask %d checkpoint task %d job %d (mode %d) challenge 3-D %d picture 3-D %d: %d\n", e.id, FAsk3d3() ? 1 : 0,
                            g_tasks3.ptaskCur ? g_tasks3.ptaskCur->oid : -1, g_tasks3.pjobCur ? g_tasks3.pjobCur->oid : -1,
                            g_tasks3.pjobCur ? g_tasks3.pjobCur->n40 : -1, FChallenge3d3() ? 1 : 0, (g_grfGame3 & 2) ? 1 : 0, f ? 1 : 0);
            break;
        default: break;
        }
        if (f) a.push_back(e);
    }
    // (PC) Exit to Desktop, as Sly 2's port's pause menu. The wheel shows the selection with two entries above it and
    // two below (the second below half behind the logo, as in the original: reference v_ext / m_ext pauses): the PC's
    // entry goes fourth (after the original's first three, before its last two), so the wheel opens as the original's
    // (e.g. v_ext: Options... / Job Help above Keep Playing, Quit Game / Exit to Game Menu below) and the extra entry
    // scrolls in like the others
    MENUENT ex;
    ex.id = NID_ExitToDesktop;
    ex.pfnSelect = PFN_NativeExit;
    a.insert(a.begin() + std::min<std::ptrdiff_t>(3, std::ptrdiff_t(a.size())), ex);
#if defined(_WIN32) && defined(SLY_RUNTIME_BEHAVIOR)
    if (slyforge::live::available() && slyforge::live::count(0) > 0)
        a.push_back({NID_ShaderStudio, PFN_ShaderStudio});
#endif
    // Two steps up from Keep Playing: the Trophies page (trophies.h)
    if (FTrophiesOn()) a.push_back({NID_Trophies, PFN_Trophies});
    // One step up from Keep Playing. Preserve all original downward routes.
    a.push_back({NID_GraphicsPage, PFN_GraphicsPage});
    if (std::getenv("SLY3_MENULOG"))
    {
        std::printf("menu: pause entries");
        for (const MENUENT& e : a) std::printf(" 0x%X", e.id);
        std::printf("\n");
    }
    return a;
}

// (PC) the display options' page
std::vector<MENUENT> AentDisplayOptions()
{
    std::vector<MENUENT> a;
    a.push_back({NID_GraphicsPreset, PFN_NativeDisplay});
    const bool manual = sly3::quality::active == sly3::quality::Mode::Custom;
    for (int id = NID_Aspect; id <= NID_DrawDistance + 1; ++id)
    {
        if (!manual && (id == NID_Resolution || id == NID_Msaa || id >= NID_DrawDistance)) continue;
#if defined(__SWITCH__) || defined(__ANDROID__) || defined(CANE_IOS)
        if (id == NID_Window) continue;   // (the Switch / Android / iOS: the system places the window, DeX included)
#endif
#if defined(CANE_IOS)
        if (id == NID_Vsync) continue;   // (iOS: always in step with the display: display.cpp ApplyDisplaySettings)
#endif
        MENUENT e;
        e.id = id <= NID_DrawDistance ? id : NID_LongShadows;
        e.pfnSelect = PFN_NativeDisplay;
        a.push_back(e);
        if (id == NID_Aspect && !vr::FActive())   // (then HUD Placement: not in a headset, whose HUD panel keeps 4:3)
        {
            e.id = NID_HudPlacement;
            a.push_back(e);
        }
#if !defined(__SWITCH__) && !defined(__ANDROID__) && !defined(CANE_IOS)
        if (id == NID_Window && !vr::FActive())   // (then Monitor, settings v22: a desktop's monitors; not in a headset)
        {
            e.id = NID_Monitor;
            a.push_back(e);
        }
#endif
        if (id == NID_Resolution) AppendUpscaleRows(a, PFN_NativeDisplay, false);   // (upscaling: after the resolution)
    }
#ifndef __SWITCH__
    if (manual)
    {
        MENUENT e;   // (then Fast Shadows)
        e.id = NID_FastShadows;
        e.pfnSelect = PFN_NativeDisplay;
        a.push_back(e);
    }
#endif
    {
        MENUENT e;   // (then Outline Thickness)
        e.id = NID_OutlineThickness;
        e.pfnSelect = PFN_NativeDisplay;
        a.push_back(e);
    }
#if defined(_WIN32) || defined(SLY3_ANDROID_SHADERC)
    if (slyforge::shaderOptionsAvailable) a.push_back({NID_ShaderPage, PFN_ShaderPage});
#endif
    a.reserve(a.size() + 4);   // (NID_Upscale's rows inserted in place: the rows do not move)
    return a;
}

// Replace just the current rows, retaining this page's parent and selection.
// Call before SelectEntry takes a reference into the vector it would invalidate.
void StepGraphicsPreset(PAGE& page, int step)
{
    sly3::quality::change(step);
    ApplyDisplay();
    page.aent = AentDisplayOptions();
    page.isel = 0;
    MenuLog(" (quality)", page);
}

// Graphics is attached to the current wheel page. It never pushes the save
// or option stacks and never pauses, unpauses or replaces the world itself.
namespace pausegraphics
{
using namespace sly3::pausehud;
namespace quality = sly3::quality;
#if (defined(_WIN32) || defined(SLY3_ANDROID_SHADERC)) && defined(SLY_RUNTIME_BEHAVIOR)
namespace packs = slyforge::packs;
#endif

std::string Percent(int value) { return std::to_string(value) + "%"; }
std::string Samples(int value) { return value > 1 ? std::to_string(value) + "x" : StrPort(PTX_Off); }

int MaterialMax()
{
#if (defined(_WIN32) || defined(SLY3_ANDROID_SHADERC)) && defined(SLY_RUNTIME_BEHAVIOR)
    if (packs::browser.available()) return 200;
#endif
    return 100;
}

int MaterialValue(bool pom)
{
    const auto& limits = quality::limits;
    int strength = 100;
#if (defined(_WIN32) || defined(SLY3_ANDROID_SHADERC)) && defined(SLY_RUNTIME_BEHAVIOR)
    const auto& browser = packs::browser;
    if (browser.available())
    {
        const auto& selected = browser.refresh ? browser.requested : browser.applied;
        strength = pom ? selected.parallax : selected.pbr;
    }
#endif
    return std::min(strength, pom ? limits.parallax : limits.pbr);
}

std::string Preset()
{
    const auto value = StrNative(NID_GraphicsPreset);
    const auto sep = StrPort(PTX_Sep);
    const auto split = value.find(sep);
    return split == std::string::npos ? value : value.substr(split + sep.size());
}

std::vector<Row> Rows(const State& state)
{
    std::vector<Row> rows;
    auto add = [&](int id, PTX label, std::string value, float fraction = -1.f) {
        rows.push_back({id, StrPort(label), std::move(value), fraction});
    };
    const auto sep = StrPort(PTX_Sep);
    auto native = [&](int id, float fraction = -1.f) {
        const auto str = StrNative(id);
        const auto split = str.find(sep);
        rows.push_back({id, str.substr(0, split), split == std::string::npos ? "" : str.substr(split + sep.size()), fraction});
    };
    const auto& p = quality::limits;
    switch (state.group())
    {
    case Group::Quality:
    {
        add(NID_GraphicsPreset, PTX_UpscalePreset, Preset());
        const bool fsrOn = FUpscaleRowsShown() && g_display.fUpscale;
        const int scale = fsrOn ? int(std::lround(100.0 / fsr::RScalePreset(g_display.upscalePreset))) : p.scale;
        add(NID_Resolution, PTX_Resolution, fsrOn ? std::to_string(g_display.renderHeight) + "p" : g_display.internalHeight ?
            std::to_string(g_display.internalHeight) + "p" : StrPort(PTX_Native));
        add(NID_RenderScale, PTX_GfxScale, Percent(scale), (scale - 50) / 150.f);
        if (state.maxSamples >= 2)
            rows.push_back({NID_Msaa, "MSAA", Samples(g_gl.msaa)});
        if (FUpscaleRowsShown())
        {
            add(NID_Upscale, PTX_Upscaling, fsrOn ? "FSR 1" : StrPort(PTX_Off));
            if (fsrOn)
            {
                native(NID_UpscalePreset);
                rows.back().label = "FSR 1";
                native(NID_UpscaleSharpness, g_display.upscaleSharpness / 100.f);
            }
        }
        break;
    }
    case Group::Display:
        native(NID_Aspect);
        if (!vr::FActive()) native(NID_HudPlacement);
#if !defined(__SWITCH__) && !defined(__ANDROID__) && !defined(CANE_IOS)
        native(NID_Window);
        if (!vr::FActive()) native(NID_Monitor);
#endif
        native(NID_FrameRate);
#if !defined(CANE_IOS) && !defined(__SWITCH__)
        native(NID_Vsync);
#endif
        break;
    case Group::World:
        native(NID_DrawDistance, (g_display.drawDistance - .75f) / 2.25f);
        native(NID_LongShadows);
#ifndef __SWITCH__
        native(NID_FastShadows);
#endif
        native(NID_OutlineThickness, float(g_display.outlineThickness) / cane::settings::kOutlineThicknessMax);
        break;
    case Group::Textures:
        add(NID_Aniso, PTX_GfxAniso, std::to_string(p.anisotropy) + "x", (p.anisotropy - 1) / 15.f);
        add(NID_MipFilter, PTX_GfxMipFilter, StrPort(p.mipFilter ? PTX_GfxTrilinear : PTX_GfxBilinear));
#if !defined(__APPLE__) && !defined(__SWITCH__)
        // Android's Vulkan backend supports LOD bias. OpenGL ES does not.
#ifdef __ANDROID__
        if (FRendererVulkan() && PpacketsSampler())
#endif
            add(NID_MipBias, PTX_GfxBias, (p.mipBias > 0 ? "+" : "") + StrPortDecimal(.25f * p.mipBias, 2), (p.mipBias + 4) / 8.f);
#endif
        add(NID_MaxMip, PTX_GfxMaxMip, std::to_string(p.maxMip) + (p.maxMip == 12 ? " / " + StrPort(PTX_GfxFull)
                                     : !p.maxMip ? " / " + StrPort(PTX_GfxBaseOnly) : ""), p.maxMip / 12.f);
        break;
    case Group::Materials:
    {
        const int pom = MaterialValue(true), pbr = MaterialValue(false);
        add(NID_Pom, PTX_GfxPom, Percent(pom), float(pom) / MaterialMax());
        add(NID_Pbr, PTX_GfxPbr, Percent(pbr), float(pbr) / MaterialMax());
        add(NID_PomRange, PTX_GfxRange, p.pomRange ? StrPortDecimal(p.pomRange / 100.f, p.pomRange % 100 ? 1 : 0) + " m"
                                                  : StrPort(PTX_Auto), p.pomRange / 8000.f);
        if (p.pomRange) add(NID_PomFade, PTX_GfxFade, Percent(p.pomFade), p.pomFade / 100.f);
        break;
    }
    case Group::Shaders:
#if (defined(_WIN32) || defined(SLY3_ANDROID_SHADERC)) && defined(SLY_RUNTIME_BEHAVIOR)
    {
        const auto& browser = packs::browser;
        if (browser.available())
        {
            if (state.packs)
            {
                // A separate list requires an explicit confirmation. Scrolling
                // past a local program must never compile or execute it.
                rows.push_back({NID_PackChoice, StrPort(PTX_Off), browser.active.empty() ? StrPort(PTX_On) : "", -1.f, false});
                for (const auto& id : browser.library.ids)
                {
                    const auto status = browser.active == id ? StrPort(PTX_On) :
                        browser.library.stock.count(id) ? "" : StrPort(PTX_GfxLocal);
                    rows.push_back({NID_PackChoice, packs::title(id), status, -1.f, false});
                }
                break;
            }
            rows.push_back({NID_Packs, StrPort(PTX_GfxPack), browser.active.empty() ? StrPort(PTX_Off) :
                            packs::title(browser.active), -1.f, false});
            const auto& choice = browser.requested;
            add(NID_Bounces, PTX_GfxBounces, choice.paths ? std::to_string(choice.paths) : StrPort(PTX_Off));
            add(NID_WatchPack, PTX_GfxWatch, StrPort(choice.watch ? PTX_On : PTX_Off));
            rows.push_back({NID_ReloadPack, StrPort(PTX_GfxReload), "", -1.f, false});
        }
        if (slyforge::shaderOptionsAvailable || packs::surfaceMapActive)
        {
            for (int id = NID_ShaderFirst; id < NID_ShaderReset; ++id)
            {
                const int index = id - NID_ShaderFirst;
                const auto& field = slyforge::shader_ini::fields[index];
                if (!slyforge::shaderOptionsAvailable && field.member != &slyforge::ShaderOptions::water &&
                    field.member != &slyforge::ShaderOptions::reflections &&
                    field.member != &slyforge::ShaderOptions::enabled) continue;
                if (field.kind != slyforge::shader_ini::Kind::Percent) native(id);
                else
                {
                    int value = slyforge::shaderOptions.*field.member;
                    if (const auto* ceiling = ShaderCeiling(index)) value = std::min(value, *ceiling);
                    add(id, s_shaderLabels[index], value ? Percent(value) : StrPort(PTX_Off), float(value) / slyforge::ShaderLevelMax);
                }
            }
            rows.push_back({NID_ShaderReset, StrPort(PTX_ShaderReset), "", -1.f, false});
        }
        if (rows.empty()) rows.push_back({NID_Packs, "Shader Engine", StrPort(PTX_Off), -1.f, false, false});
        break;
    }
#else
        break;
#endif
    }
    return rows;
}

// The shader file stores the author's tuning separately from preset ceilings.
// Release just the channel the user touched; keep the other ceiling and the
// pack ID, paths and watch flag intact. No engine means no pack I/O.
bool SetMaterial(bool pom, int direction, bool wrap)
{
    const int value = MaterialValue(pom);
    const int next = AdjustNumber(value, 0, MaterialMax(), 5, direction, wrap);
    if (value == next) return true;
    quality::beginCustomEdit();
    int& limit = pom ? quality::limits.parallax : quality::limits.pbr;
#if (defined(_WIN32) || defined(SLY3_ANDROID_SHADERC)) && defined(SLY_RUNTIME_BEHAVIOR)
    auto& browser = packs::browser;
    if (browser.available())
    {
        const int old = limit;
        limit = 200;
        if (!FSaveDisplaySettings(cane::userDirectory()))
        {
            limit = old;
            return false;
        }
        auto& choice = browser.requested;
        (pom ? choice.parallax : choice.pbr) = next;
        browser.select(choice.id, choice.watch);
        return true;
    }
#endif
    limit = next;
    return FSaveDisplaySettings(cane::userDirectory());
}

bool Adjust(State& state, int id, int direction, bool wrap)
{
    if (id == NID_GraphicsPreset)
    {
        quality::change(direction);
        return ApplyDisplay();
    }
    if (id == NID_Pom || id == NID_Pbr) return SetMaterial(id == NID_Pom, direction, wrap);
#if (defined(_WIN32) || defined(SLY3_ANDROID_SHADERC)) && defined(SLY_RUNTIME_BEHAVIOR)
    if (id >= NID_ShaderFirst && id <= NID_ShaderReset) return StepShaderOption(id, direction, wrap, true);
    auto& browser = packs::browser;
    const auto& ids = browser.library.ids;
    auto& choice = browser.requested;
    switch (id)
    {
    case NID_Packs:
        browser.scan();
        if (!browser.message.empty()) return true;
        state.packs = true;
        state.first = state.selected = 0;
        if (const auto pos = std::find(ids.begin(), ids.end(), browser.active); pos != ids.end())
            state.selected = 1 + int(pos - ids.begin());
        return true;
    case NID_PackChoice:
        if (size_t(state.selected) <= ids.size())
            browser.select(state.selected ? ids[size_t(state.selected) - 1] : std::string{}, choice.watch);
        state.packs = false;
        state.first = state.selected = 0;
        return true;
    case NID_Bounces: choice.paths = (choice.paths + direction + 3) % 3; break;
    case NID_WatchPack: choice.watch = !choice.watch; break;
    case NID_ReloadPack:
        browser.scan();
        if (!browser.message.empty()) return true;
        break;
    default: break;
    }
    if (id == NID_Bounces || id == NID_WatchPack || id == NID_ReloadPack)
    {
        browser.select(choice.id, choice.watch);
        return true;
    }
#endif
    auto& p = quality::limits;
    auto set = [&](int& v, int lo, int hi, int step = 1) {
        const int next = AdjustNumber(v, lo, hi, step, direction, wrap);
        if (next != v)
        {
            quality::beginCustomEdit();
            v = next;
        }
    };
    switch (id)
    {
    case NID_RenderScale:
        if (g_display.fUpscale && FUpscaleRowsShown())
        {
            // Start the manual scale at the adjacent step, without bringing
            // the preset's dormant 720p/1080p fallback height into play.
            const int scale = int(std::lround(100.0 / fsr::RScalePreset(g_display.upscalePreset)));
            quality::beginCustomEdit();
            g_display.fUpscale = false;
            g_display.internalHeight = 0;
            p.scale = std::clamp(direction < 0 ? (scale - 1) / 5 * 5 : (scale / 5 + 1) * 5, 50, 200);
        }
        else set(p.scale, 50, 200, 5);
        return ApplyDisplay();
    case NID_Aniso: set(p.anisotropy, 1, 16); break;
    case NID_MipFilter: quality::beginCustomEdit(); p.mipFilter = !p.mipFilter; break;
    case NID_MipBias: set(p.mipBias, -4, 4); break;
    case NID_MaxMip: set(p.maxMip, 0, 12); break;
    case NID_PomFade: set(p.pomFade, 5, 100, 5); break;
    case NID_PomRange:
    {
        // Auto, then 2.0 to 80.0 m in half-metre steps.
        int index = p.pomRange ? p.pomRange / 50 - 3 : 0;
        set(index, 0, 157);
        p.pomRange = index ? (index + 3) * 50 : 0;
        break;
    }
    default: return CycleNative(id, direction, wrap, &state);
    }
    return FSaveDisplaySettings(cane::userDirectory());
}

void Trace(const State& state, const char* action, int id = -1)
{
    if (!std::getenv("SLY3_MENULOG") && !std::getenv("SLY3_QUALITY_TRACE")) return;
    std::printf("menu: graphics %s tab=%d rows=%d packs=%d index=%d top=%d id=0x%X active=%s saveError=%d\n",
                action, state.tab, int(state.inRows), int(state.packs), state.selected, state.first,
                unsigned(id), quality::names[int(quality::active)], int(state.saveFailed));
}

void Open(State& state)
{
    state = {};
    state.open = true;
#ifndef __SWITCH__
    if (g_gl.window)
    {
        GLint samples = 0;
        glGetIntegerv(GL_MAX_SAMPLES, &samples);
        state.maxSamples = std::clamp(int(samples), 0, 8);
    }
#endif
    ClearJoySteps();
    PsndStartSound(0x36);
    Trace(state, "open");
}

void Update(State& state)
{
    if (!state.open) return;
    const auto rows = Rows(state);
    const int count = int(rows.size());
    if (!count) { state.open = false; ClearJoySteps(); return; }
    state.clamp(count);
    auto back = [&] {
        if (state.packs) state.category(state.tab, true);
        else if (state.inRows) state.inRows = false;
        else state.open = false;
        ClearJoySteps();
        PsndStartSound(0x37);
        Trace(state, "back");
    };
    auto category = [&](int tab, bool enter) {
        state.category(tab, enter);
        PsndStartSound(0x35);
        Trace(state, "tab");
    };
    auto change = [&](int step, bool confirm) {
        const auto& row = rows[size_t(state.selected)];
        if (!row.enabled || (!confirm && !row.adjustable)) return;
        state.saveFailed = !Adjust(state, row.id, step, confirm);
        state.clamp(int(Rows(state).size()));
        PsndStartSound(0x36);
        Trace(state, "edit", row.id);
    };

    // The existing menu input path maps Enter, arrows, Escape, mouse wheel
    // and the left stick/D-pad. Consume edges before returning so an
    // event cannot also activate a wheel entry or move a character.
    const auto buttons = GrfbtnTakePressed(0x800 | BtnMenuBack() | BtnMenuConfirm() | 0xC);
    const int dy = NStepUpDown(), dx = NStepLeftRight();
    GrfbtnTakePressed(0xFFFF);
    if (buttons & (0x800 | BtnMenuBack())) { back(); return; }
    if (buttons & 0xC) { category(state.tab + ((buttons & 8) ? 1 : -1), state.inRows); return; }
    if (float x = 0, y = 0; FMenuCursor(&x, &y))
    {
        const Layout l;
        const bool click = FMenuClick();
        SetMenuMouseTarget();
        if (x >= l.left && x < l.right && y >= Layout::footer && y < 431.f && click)
        {
            if (x >= l.back) back();
            else if (x < l.divider) category(state.tab + (x < (l.left + l.divider) * .5f ? -1 : 1), state.inRows);
            else if (!state.inRows) category(state.tab, true);
            else change(1, true);
            return;
        }
        if (x >= l.left && x < l.divider && y >= Layout::y && y < Layout::y + groupCount * Layout::tabStep)
        {
            const int tab = int((y - Layout::y) / Layout::tabStep);
            if (click) { category(tab, true); return; }
            if (FMenuCursorMoved() && !state.packs && state.tab != tab) category(tab, false);
        }
        if (x >= l.start && x < l.end && y >= Layout::y && y < Layout::y + visible * Layout::step)
        {
            const int index = state.first + int((y - Layout::y) / Layout::step);
            if (index < count && (click || FMenuCursorMoved()))
            {
                if (state.selected != index) PsndStartSound(0x35);
                state.inRows = true;
                state.selected = index;
                if (click)
                {
                    if (rows[size_t(index)].adjustable && x >= l.value)
                        change(x < (l.value + l.end) * .5f ? -1 : 1, false);
                    else change(1, true);
                    return;
                }
            }
        }
    }
    const bool confirm = (buttons & BtnMenuConfirm()) != 0;
    if (!state.inRows)
    {
        if (dy) category(state.tab + dy, false);
        else if (confirm || dx > 0) { state.inRows = true; PsndStartSound(0x36); Trace(state, "enter"); }
        return;
    }
    if (dy)
    {
        state.selected = (state.selected + count + dy) % count;
        state.clamp(count);
        PsndStartSound(0x35);
        Trace(state, "row", rows[size_t(state.selected)].id);
    }
    else if (confirm || dx) change(confirm ? 1 : dx, confirm);
}

void Draw(State& state, int width, int height)
{
    const auto rows = Rows(state);
    if (rows.empty()) return;
    state.clamp(int(rows.size()));
    const auto& current = rows[size_t(state.selected)];
    const auto scene = std::string(
#ifdef __APPLE__
        "Metal"
#elif defined(__SWITCH__)
        "deko3d"
#elif defined(__ANDROID__)
        FRendererVulkan() ? "Vulkan" : "OpenGL ES"
#else
        SzRendererName()
#endif
    ) + "    " + std::to_string(g_display.renderWidth) + " x " + std::to_string(g_display.renderHeight) +
        "    MSAA " + Samples(g_gl.msaa);
    std::string hint;
    bool warning = state.saveFailed;
    if (state.saveFailed) hint = StrPort(PTX_GfxSaveError);
#if (defined(_WIN32) || defined(SLY3_ANDROID_SHADERC)) && defined(SLY_RUNTIME_BEHAVIOR)
    else if ((state.group() == Group::Shaders || state.group() == Group::Materials) && !packs::browser.message.empty())
    {
        hint = StrPort(PTX_GfxPackError);
        warning = true;
    }
    else if (state.group() == Group::Shaders)
    {
        if (!current.enabled) hint = StrPort(PTX_GfxInactive);
        else if (state.packs || current.id == NID_Packs || current.id == NID_ReloadPack) hint = StrPort(PTX_GfxTrust);
        else if (packs::browser.available())
            hint = StrPortValue(PTX_GfxPack, packs::browser.active.empty() ? StrPort(PTX_Off) : packs::title(packs::browser.active));
    }
#endif
    else if (state.group() == Group::Materials)
        hint = StrPort(current.id == NID_PomRange || current.id == NID_PomFade ? PTX_GfxRangeHint : PTX_GfxMaterialHint);
    else if (state.group() == Group::Textures) hint = StrPort(PTX_GfxRestart);
    else if (g_display.fUpscale && FUpscaleRowsShown() && (current.id == NID_Resolution || current.id == NID_RenderScale))
        hint = StrPort(PTX_GfxFsrHint);
    else if (quality::active != quality::Mode::Custom && state.group() != Group::Display)
        hint = StrPort(PTX_GfxCustomHint);
    if (hint.empty())
        hint = StrPortValue(PTX_GfxDisplay, std::to_string(g_display.presentWidth) + " x " + std::to_string(g_display.presentHeight))
             + "    " + StrNative(NID_FrameRate) + "    " + StrNative(NID_Vsync);
    draw(state, rows, Preset(), scene, hint, warning, width, height);
}
} // namespace pausegraphics

// orig3 0x001D4C48: the options page (0x345B40, 11), then the PC's Display Options... / Controls...
std::vector<MENUENT> AentOptions()
{
    std::vector<MENUENT> a;
    const bool fTitle = FTitleShown();
    for (const MENUENT& e : AentFromElf(m3::VA_OPTIONS, 11))
    {
        bool f = true;
        if (e.id == m3::TX_NEW) f = fTitle;          // New Game... only at the title
        else if (e.id == m3::TX_SAVE) f = !fTitle && !FChallengeRunning3();   // Save Game... only in the story (0x1CFDF8)
        else if (e.id == m3::TX_TWOPLAYER) f = false;   // (0xAA at the title: the two-player game is not ported)
        else if (e.id == m3::TX_CENTER) f = false;      // Center Screen... (the PS2's video position): HUD Placement instead (display options)
        if (f) a.push_back(e);
    }
    MENUENT e;
    e.id = NID_DisplayPage;
    e.pfnSelect = PFN_NativeDisplayPage;
    a.push_back(e);
    e.id = NID_ControlsPage;
    e.pfnSelect = PFN_NativeControlsPage;
    a.push_back(e);
    // Audio Devices... (desktop builds, with Settings.ini; not on the Switch)
    if (FAudioDeviceChoiceShown() && g_saveopts.fStore)
    {
        e.id = NID_AudioPage;
        e.pfnSelect = PFN_NativeAudioPage;
        a.push_back(e);
    }
    if (fTitle && FTrophiesOn())   // (in a game the pause menu has it)
    {
        e.id = NID_Trophies;
        e.pfnSelect = PFN_Trophies;
        a.push_back(e);
    }
    return a;
}
std::vector<MENUENT> AentAudio()
{
    std::vector<MENUENT> a;
    for (int id : {int(NID_AudioOutput), int(NID_AudioInput), int(NID_AudioHeadsetOutput)})
    {
        MENUENT e;
        e.id = id;
        e.pfnSelect = PFN_NativeAudio;
        a.push_back(e);
    }
#ifdef _WIN32
    MENUENT speaker;
    speaker.id = NID_ControllerSpeaker;
    speaker.pfnSelect = PFN_NativeAudio;
    a.push_back(speaker);
#endif
    return a;
}
void CycleAudio(const MENUENT& e)
{
    if (e.id == NID_ControllerSpeaker)
    {
        g_saveopts.fControllerSpeaker = !g_saveopts.fControllerSpeaker;
        ApplySoundOptions();
        FSaveDisplaySettings(cane::userDirectory());
        return;
    }
    std::string* pname = e.id == NID_AudioOutput ? &g_saveopts.outputDevice
                       : e.id == NID_AudioInput  ? &g_saveopts.inputDevice
                       : e.id == NID_AudioHeadsetOutput ? &g_saveopts.headsetOutputDevice : nullptr;
    if (!pname) return;
    const cane::audio::DeviceList list = ListAudioDevices();
    const std::vector<std::string>& devices = e.id == NID_AudioInput ? list.inputs : list.outputs;
    const std::vector<std::string> choices = cane::audio::deviceChoices(devices, *pname);
    size_t i = 0;
    for (size_t k = 0; k < choices.size(); ++k)
        if (choices[k] == cane::audio::cleanName(*pname)) i = k;
    *pname = choices[(i + 1) % choices.size()];
    ApplySoundOptions();   // (display.h: SetAudioDevices)
    FSaveDisplaySettings(cane::userDirectory());
}


// (PC) the controls page and its keyboard mapping
std::vector<MENUENT> AentControls()
{
    std::vector<MENUENT> a;
    MENUENT remap;   // (first: every binding on one roomy page, remappage.h)
    remap.id = NID_RemapPage;
    remap.pfnSelect = PFN_RemapPage;
    a.push_back(remap);
    for (int id = NID_PromptStyle; id <= NID_KeyboardPage; ++id)
    {
        if (id == NID_InvertY || id == NID_HackMouse) continue;   // (no hacking minigame mouse aim in Sly 3 yet)
        if (id == NID_KeyboardPage) continue;   // (the keys are bound on the Remap page)
        MENUENT e;
        e.id = id == NID_InvertX ? NID_InvertPage : id;
        e.pfnSelect = id == NID_KeyboardPage ? PFN_NativeKeyboardPage : id == NID_InvertX ? PFN_NativeInvertPage : PFN_NativeControls;
        a.push_back(e);
        if (id == NID_InstantSkip)
        {
            // (the follow camera's automatic rotation, pcinput.h; the dive tunnel's sticks, display.h fTunnelStick)
            for (int idMore : {int(NID_AutoCameraRotation), int(NID_TunnelStick)})
            {
                MENUENT more;
                more.id = idMore;
                more.pfnSelect = PFN_NativeControls;
                a.push_back(more);
            }
        }
    }
    return a;
}
// (PC) Invert Controls...: the controller's camera, then the mouse in each view
std::vector<MENUENT> AentInvert()
{
    std::vector<MENUENT> a;
    auto add = [&](int id) {
        MENUENT e;
        e.id = id;
        e.pfnSelect = PFN_NativeControls;
        a.push_back(e);
    };
    add(NID_PadInvertX);
    add(NID_PadInvertY);
    for (int id : {int(NID_InvertX), int(NID_InvertY), int(NID_BinocInvertX), int(NID_BinocInvertY), int(NID_TurretInvertX),
                   int(NID_TurretInvertY)})
        add(id);
    return a;
}
std::vector<MENUENT> AentKeyboard()
{
    std::vector<MENUENT> a;
    for (int i = 0; i < PCA_Max + 4; ++i)
    {
        MENUENT e;
        e.id = NID_KeyFirst + i;
        e.pfnSelect = PFN_NativeKey;
        a.push_back(e);
    }
    MENUENT e;
    e.id = NID_ResetKeys;
    e.pfnSelect = PFN_NativeControls;
    a.push_back(e);
    return a;
}

void InitEntries(PAGE& pg)
{
    for (MENUENT& e : pg.aent)
        switch (e.pfnInit)
        {
        case m3::FN_INIT_OPTION: InitOptionText(e); break;
        case m3::FN_INIT_CAMKIND:
            // orig3 0x001D5178: the current camera's kind (0x1A9260 on the player: 0 the camera, 1 the binocucom, 2 the
            // grapple-cam, 3 a turret, 4 strafing, 5 swimming, 6 the harpoon) names the entry (player3.cpp)
            s_kindCamera = sly3::NPlayerCamKind3(g_psw);
            e.id = ReadMenuTextId(m3::VA_CAMKINDS + 4 * uint32_t(s_kindCamera));
            break;
        case m3::FN_INIT_SLOTS:
        {
            // orig3 0x001D17F0: the selection on the first fitting slot (of page 1, the original's three slots)
            float ag[3];
            for (int i = 0; i < 3; ++i) ag[i] = DtSlot(i);
            const int kind = pg.vaTab == m3::VA_NEW ? m3::KIND_NEW : pg.vaTab == m3::VA_LOAD ? m3::KIND_LOAD : pg.vaTab == m3::VA_SAVE ? m3::KIND_SAVE : -1;
            s_ipageSlot = 0;
            if (kind == m3::KIND_NEW) { for (int j = 0; j < 3; ++j) if (ag[j] == 0.0f) { pg.isel = j; break; } }
            else if (kind == m3::KIND_LOAD)
            {
                int islot = -1;
                for (int j = 0; j < 3; ++j) if (ag[j] != 0.0f) { islot = j; break; }
                for (int j = 3; islot < 0 && j < kSlotMax; ++j) if (DtSlot(j) != 0.0f) islot = j;   // (QoL Q4)
                if (islot >= 0) { s_ipageSlot = islot / kSlotsPerPage; pg.isel = islot % kSlotsPerPage; }
            }
            else if (kind == m3::KIND_SAVE && g_islotChosen >= 0)
            {
                s_ipageSlot = g_islotChosen / kSlotsPerPage;
                pg.isel = g_islotChosen % kSlotsPerPage;
            }
            break;
        }
        default: break;
        }
}

// an entry's select function (+0x04) by its original address
void SelectEntry(MENUENT& e)
{
    if (std::getenv("SLY2N_MENULOG") || std::getenv("SLY3_MENULOG")) std::printf("menu: select 0x%X (fn 0x%X, n %d)\n", e.id, e.pfnSelect, e.n);
    switch (e.pfnSelect)
    {
    case m3::FN_KEEP_PLAYING: CloseMenu(); break;
    case m3::FN_PUSH:                                                    // a page of entries (0x1D4FA0)
        PushPage(AentFromElf(e.vaTab, e.n), e.vaTab, nullptr, e.vaAnim);
        e.grf |= 2;
        break;
    case m3::FN_YESNO:                                                   // a yes / no page (0x1D4FF0)
        ReplacePage(AentFromElf(e.vaTab, e.n), e.vaTab);
        e.grf |= 2;
        break;
    case m3::FN_NO: BackReplaced(); break;
    case m3::FN_OPTIONS:
        ReplacePage(AentOptions(), m3::VA_OPTIONS);
        e.grf |= 2;
        break;
    case m3::FN_CTRLHELP:                                                // Control Help (0x1D5058): the page of the player's buttons
        BroadcastMenuEvent(m3::EV_CTRLHELP);
        PushPage({}, 0, nullptr, m3::VA_ANIM_CTRLHELP);   // (no entries: any button goes back; the lines are 917..929)
        e.grf |= 2;
        break;
    case m3::FN_JOBHELP:                                                 // Job Help (0x1D5228): the job help widget 0x46FAA0
        BroadcastMenuEvent(m3::EV_JOBHELP);
        CloseMenu();
        OpenJobHelp3();
        break;
    case m3::FN_CAMOPT:                                                  // Camera Options… (0x1D51D8)
        ReplacePage(AentFromElf(m3::VA_CAMOPT, 2), m3::VA_CAMOPT);
        e.grf |= 2;
        break;
    case m3::FN_YES_QUIT:                                                // orig3 0x001D5398
        if (s_psw)
        {
            BroadcastMenuEvent(m3::EV_QUIT1);
            BroadcastMenuEvent(m3::EV_QUIT2);
        }
        if (g_islotChosen >= 0 && !FChallengeRunning3())
        {
            if (!NRef(RefSetting("fAutosaveWarned"))) ShowCard(m3::MSG_AUTOSAVE, 1);
            else
            {
                ShowCard(m3::MSG_SAVING, 1);
                FWriteSaveSlot(g_islotChosen);
            }
        }
        else StartBootSequence(false);   // orig3 0x0018AD90
        e.grf |= 2;
        break;
    case m3::FN_YES_ABANDON:                                             // orig3 0x001D5540
        if (s_psw)
        {
            BroadcastMenuEvent(m3::EV_ABANDON);
            if (FScripts3Active()) AbandonJob3(s_psw, g_tasks3.pjobCur);
            else if (s_psw->tasks.pjobCur) EndJob(s_psw, s_psw->tasks.pjobCur);
        }
        break;
    case m3::FN_RESET3D:                                                 // orig3 0x001D54A0 (n: 1 Reset in 3-D, 0 in 2-D)
    {
        // the 3-D answer (0x36DBA4): the choice, or -1 (the world's own mode) when it is the job's own and no 3-D game
        // runs; then the checkpoint task again with a reload (0x189F38(+0x404C, 0x102))
        int mode = e.n;
        if (!FChallenge3d3())
        {
            const bool fJob3d = FJob3d3();
            if ((mode == 1 && fJob3d) || (mode == 0 && !fJob3d)) mode = -1;
        }
        g_n3dChoice3 = mode;
        std::printf("3d: the pause menu's Reset in %s (the 3-D answer %d)\n", e.n == 1 ? "3-D" : "2-D", mode);
        if (TASK3* pt = g_tasks3.ptaskCur; pt && s_psw)
        {
            ChallengeRestart3();
            RequestTaskStart(s_psw, pt->iworld >= 0 ? pt->iworld : g_transition.iwrecCur, pt->oid,
                             pt->pjob && FIsJobCurrent(pt->pjob) ? 0x36B : -1, 0);
        }
        CloseMenu();
        e.grf |= 2;
        break;
    }
    case m3::FN_YES_EXIT2P:                                              // orig3 0x001D5658: the two-player game ended (0x283F70)
        EndChallenge3(s_psw);
        e.grf |= 2;
        break;
    case m3::FN_YES_EXIT:                                                // orig3 0x001D5598: the game menu (world 0, dvd_menu)
        ExitToGameMenu();
        e.grf |= 2;
        break;
    case m3::FN_CYCLE: CycleOption(e); break;
    case m3::FN_SLIDER: StartSlider(); break;
    case m3::FN_SLOT_NEW:                                                // New Game in slot n
    {
        const int islot = IslotOfRow(e.n);
        if (DtSlot(islot) == 0.0f)
        {
            g_islotChosen = islot;
            ResetSlotKeepSettings(islot);
            StartGameFromSave(s_psw, &g_aslot[islot].save);
        }
        else e.grf |= 2;   // (the error sound)
        break;
    }
    case m3::FN_SLOT_LOAD:                                               // Load Game from slot n
    {
        const int islot = IslotOfRow(e.n);
        g_islotChosen = islot;
        if (DtSlot(islot) == 0.0f)
        {
            ResetSlotKeepSettings(islot);
            StartGameFromSave(s_psw, &g_aslot[islot].save);
        }
        else
        {
            StartGameFromSave(s_psw, &g_aslot[islot].save);
            e.grf |= 2;
        }
        break;
    }
    case m3::FN_SLOT_SAVE:                                               // Save Game to slot n
        s_islotTarget = IslotOfRow(e.n);
        if (DtSlot(s_islotTarget) == 0.0f) SaveToTarget();
        else ShowCard(m3::MSG_OVERWRITE);
        e.grf |= 2;
        break;
    case PFN_NativeLanguage:
    {
        // PAL 0x222080 reloads the same world with flag 2. Its text and
        // dialogue keys are selected when the world is read.
        const bool changed = g_nLang != e.n;
        SetLanguage(e.n);
        g_nLangChosen = e.n;
        if (g_saveopts.fStore)
        {
            g_saveopts.language = SzLanguageModName(e.n);
            if (!FSaveDisplaySettings(cane::userDirectory()))
                std::fprintf(stderr, "language: could not save %s in Settings.ini\n", SzLanguage(e.n));
        }
        std::printf("language: %s chosen\n", SzLanguage(e.n));
        if (changed) RequestTransition(s_psw, nullptr, sly3::POINT_DEFAULT, -1, 2, -1);
        break;
    }
    case PFN_NativeDisplay: CycleNative(e.id); e.grf |= 2; break;
    case PFN_NativeControls: CycleControls(e); e.grf |= 2; break;
    case PFN_NativeAudio: CycleAudio(e); e.grf |= 2; break;
    case PFN_NativeAudioPage: ReplacePage(AentAudio(), 0); e.grf |= 2; break;
    case PFN_GraphicsPage:
        if (!PfontHud()) ReplacePage(AentDisplayOptions(), 0);
        else if (PAGE* pg = PpageCur()) pausegraphics::Open(pg->graphics);
        e.grf |= 2;
        break;
    case PFN_Trophies:
        OpenTrophyPage();
        e.grf |= 2;
        break;
    case PFN_RemapPage:
        OpenRemapPage();
        e.grf |= 2;
        break;
    // (PC menus) the native pages swap in place of the current one, as Options... does
    case PFN_NativeControlsPage: ReplacePage(AentControls(), 0); e.grf |= 2; break;
    case PFN_NativeKeyboardPage: ReplacePage(AentKeyboard(), 0); e.grf |= 2; break;
    case PFN_NativeInvertPage: ReplacePage(AentInvert(), VA_NativeInvertPage); e.grf |= 2; break;
    case PFN_NativeDisplayPage: ReplacePage(AentDisplayOptions(), 0); e.grf |= 2; break;
#if defined(_WIN32) && defined(SLY_RUNTIME_BEHAVIOR)
    case PFN_ShaderStudio:
        if (PAGE* pg = PpageCur(); pg && slyforge::live::available()) pg->studio.enter(0);
        e.grf |= 2;
        break;
#endif
#if defined(_WIN32) || defined(SLY3_ANDROID_SHADERC)
    case PFN_ShaderPage:
    {
        std::vector<MENUENT> rows;
        for (int id = NID_ShaderFirst; id <= NID_ShaderReset; ++id) rows.push_back({id, PFN_ShaderOption});
        ReplacePage(std::move(rows), 0);
        e.grf |= 2;
        break;
    }
    case PFN_ShaderOption: StepShaderOption(e.id, 1, true); e.grf |= 2; break;
#endif
    case PFN_NativeKey:
        if (g_gl.window)
        {
            s_ikeyCapture = e.id - NID_KeyFirst;
            KeyBindingPressed(g_gl.window);   // (primed: the key that chose the row is not taken)
        }
        e.grf |= 2;
        break;
    case PFN_NativeExit:
        if (g_gl.window) glfwSetWindowShouldClose(g_gl.window, 1);
        break;
    default:
        std::printf("menu: entry 0x%X select 0x%X not ported\n", e.id, e.pfnSelect);
        e.grf |= 2;
        break;
    }
}

// orig3 0x001D19D0 (a slot entry: its look selected or not)
void UpdateSlotEntry(PAGE& pg, const MENUENT& e)
{
    if (!FDataAccess()) return;
    SelectScreenObjPart(pg.plo, pg.isel == e.n ? e.n + m3::PART_SLOT_SEL : e.n + m3::PART_SLOT);
}

// the slot's file erased (orig3 0x1CEEC0 with the erase thread)
void EraseTarget()
{
    if (s_islotTarget >= kSlotsCard)
    {
        // (QoL Q4: an extra slot's file goes: the slot is empty again)
        SAVESLOT& sl = g_aslot[s_islotTarget];
        std::error_code ec;
        std::filesystem::remove(cane::path(sl.path), ec);
        RemoveModSave(sl.path);   // (mod packages' custom tasks, modsave.h)
        sl.save = GAMESAVE{};
        sl.fFile = false;
        sl.tWrite = 0;
        RechooseSaveSlots();
    }
    else if (s_islotTarget >= 0)
    {
        // (the slot rewritten as a fresh record: the folder stays, as on the card)
        SAVESLOT& sl = g_aslot[s_islotTarget];
        std::string err;
        sl.save = GAMESAVE{};
        ResetGameSave3(sl.save, false);   // (orig3 0x1D0478 -> 0x21D010(block, 0))
        RemoveModSave(sl.path);   // (mod packages' custom tasks, modsave.h)
        if (FWriteGameSaveBlock(sl.path, sl.save, err))
        {
            std::error_code ec;
            sl.fFile = true;
            sl.tWrite = std::filesystem::last_write_time(cane::path(sl.path), ec).time_since_epoch().count();
        }
    }
}
}  // namespace

void DrainMenu3() { DrainMenuStack(); }   // orig3 0x1D2C90 (menu.h)

#if defined(_WIN32) && defined(SLY_RUNTIME_BEHAVIOR)
void DrawShaderStudioOverlay(int width, int height)
{
    if (!s_menu.fShown || FCardMessageShown3() || FRemapPageOpen() || FTrophyPageOpen() || s_menu.state == 8) return;
    if (PAGE* pg = PpageCur(); pg && pg->studio.open()) pg->studio.draw(width, height);
}
#endif

void DrawGraphicsPause(int width, int height)
{
    if (!s_menu.fShown || s_menu.state != 7 || FCardMessageShown3() || FRemapPageOpen() || FTrophyPageOpen()) return;
    if (PAGE* pg = PpageCur(); pg && pg->graphics.open) pausegraphics::Draw(pg->graphics, width, height);
}

// ------------------------------------------------------------ the card dialog's menu messages (card3.h)
// orig3 0x001D1370 / 0x001D1190 for the menu's messages: true when handled
bool FMenuCardAnswer3(int msg, bool fYes)
{
    switch (msg)
    {
    case m3::MSG_OVERWRITE:
        if (fYes) SaveToTarget();
        else CloseCardMessage3();
        return true;
    case m3::MSG_ERASE:
        if (fYes)
        {
            EraseTarget();
            ShowCardMessage3(m3::MSG_ERASING);
        }
        else CloseCardMessage3();
        return true;
    case m3::MSG_AUTOSAVE:   // (OK) warned once; then the save it was shown for
        SetSettingB("fAutosaveWarned", true);
        if (s_nAfter > 0 && s_nAfter < 4)
        {
            ShowCardMessage3(m3::MSG_SAVING);
            if (g_islotChosen >= 0) FWriteSaveSlot(g_islotChosen);
        }
        else CloseCardMessage3();
        return true;
    case m3::MSG_NOSAVE_LOAD:
        CloseCardMessage3();
        if (FDataAccess()) PopPage();
        return true;
    default: return false;
    }
}

// the messages that end by themselves (the writes are synchronous here): "Saving..." and "Erasing..."
void UpdateMenuCard3(int msg, float dtShown)
{
    if (dtShown < 0.5f) return;
    if (msg == m3::MSG_SAVING)
    {
        CloseCardMessage3();
        if (s_nAfter == 1) StartBootSequence(false);
        else if (s_nAfter == 2) CloseMenu();
        s_nAfter = 0;
    }
    else if (msg == m3::MSG_ERASING)
    {
        s_islotTarget = -1;
        CloseCardMessage3();
    }
}

// ------------------------------------------------------------ public
void ShowCardMessage(int idMsg, int nAfter) { ShowCard(idMsg, nAfter); }

// orig3 0x001D2C20 (after a world load) and 0x001D2D10 (the old world's menu closed)
void InitMenu(SW* psw)
{
    if (s_menu.fShown) SetClockFactor(&g_clock, 0, 1.0f);
    s_psw = psw;
    s_menu = MENU{};
    s_menu.ploDefault = psw ? PloScreen3(psw, m3::OID_PAGE) : nullptr;
    s_menu.ploPage2 = psw ? PloScreen3(psw, m3::OID_PAGE2) : nullptr;
}

int g_ncardMode = 0;

bool FMenuShown() { return s_menu.fShown || FCardMessageShown3(); }
int NMenuState() { return s_menu.state; }
void SyncOptionsToRecord() { SyncRecordOptions(); }
// (advanced input mapping's prompts in the menu's wheel: Sly 3's menu has no action rows; the Remap page shows them)
bool FMenuActionPrompt(int, int&, bool&) { return false; }
bool FMenuActive() { return s_menu.fShown; }
bool FCardMessageActive() { return FCardMessageShown3(); }

// orig3 0x001D48D0 (from the HUD's update 0x21D9E0: START)
bool FOpenPauseMenu(SW* psw)
{
    s_psw = psw;
    if (!s_menu.ploDefault || g_transition.fPending || FCardMessageShown3() || s_menu.fShown) return false;
    ShowMenuWidget();
    PushPage(AentPause(), m3::VA_PAUSE, s_menu.ploDefault, m3::VA_ANIM);
    return true;
}

// orig3 0x001D4BF8 (the title's SELECT: the options page)
void OpenDataAccessMenu(SW* psw)
{
    s_psw = psw;
    if (!s_menu.ploDefault || s_menu.fShown) return;
    ShowMenuWidget();
    PushPage(AentOptions(), m3::VA_OPTIONS, s_menu.ploDefault, m3::VA_ANIM);
    if (s_menu.depth <= 0) HideMenuWidget();
}

void HudAutoSaveFrontEnd() { HudAutoSave(true); }

// PAL 0x222468: rotate the disc list to start with the current language. The list has the shared languages folder's too
// (langstore.h), so the USA and the Korean disc offer the menu as soon as there are two languages. Their executables have
// its names and animations, unreachable with one, but their page 1703 is still Sly 2's ("Sly 2: Band of Thieves"): there
// the rows are on the menu's own page, as the title's options.
void OpenLanguageMenu(SW* psw)
{
    if (!psw || s_menu.fShown) return;
    const int count = CLanguages();
    if (count < 2) return;
    const bool fOwnPage = CLanguagesDisc() >= 2;
    LO* screen = fOwnPage ? PloScreen3(psw, m3::OID_LANGUAGE) : s_menu.ploDefault;
    if (!screen) { std::printf("language: the title's language menu object %d is missing\n", fOwnPage ? m3::OID_LANGUAGE : m3::OID_PAGE); return; }
    int current = 0;
    for (int i = 0; i < count; ++i)
        if (LanguageOfIndex(i) == g_nLang) current = i;
    std::vector<MENUENT> rows;
    for (int i = 0; i < count; ++i)
    {
        const int lang = LanguageOfIndex((current + i) % count);
        if (lang < 0) continue;
        // The languages' own names, as the European disc's texts of its table 0x349E28 are in every language. (The other
        // discs' same texts are not: the Korean ones are Korean words, the USA ones have "Korean" and "Svensk".)
        MENUENT entry;
        entry.id = NID_LanguageFirst + lang;
        entry.pfnSelect = PFN_NativeLanguage;
        entry.n = lang;
        rows.push_back(entry);
    }
    if (rows.size() < 2) return;
    s_psw = psw;
    ShowMenuWidget();
    PushPage(std::move(rows), 0, screen, fOwnPage ? m3::VA_ANIM_LANGUAGE : m3::VA_ANIM);
    std::printf("language: title menu opened (%d languages, %s selected)\n", count, SzLanguage(g_nLang));
}

bool FCardSettled() { return FCardSettled3(); }

// (PC) the pause menu's own way out of a two-player game, for the split screen's controller page (splitscreen3.cpp)
void LeaveTwoPlayerGame3(SW* psw)
{
    s_psw = psw;
    if (NChallengeMode3() == 2) EndChallenge3(psw);
    else ExitToGameMenu();
}

// orig3 0x001D3288
void UpdateMenu(SW* psw)
{
    s_psw = psw;
    if (FCardMessageShown3()) UpdateMenuCard3(IdCardMessage3(), DtCardMessageShown3());
    if (!s_menu.fShown || FCardMessageShown3()) { s_ikeyCapture = -1; CloseRemapPage(); CloseTrophyPage(); return; }
    PAGE* pe = PpageCur();
    if (!pe) return;
    // (tests) SLY2N_REMAPPAGE=1: the Remap page opens with the menu
    if (static bool s_fTestRemap = std::getenv("SLY2N_REMAPPAGE") != nullptr; s_fTestRemap && s_menu.state == 7)
    {
        s_fTestRemap = false;
        OpenRemapPage();
    }
    // (tests) SLY2N_TROPHYPAGE=1: the Trophies page
    if (static bool s_fTestTrophies = std::getenv("SLY2N_TROPHYPAGE") != nullptr; s_fTestTrophies && s_menu.state == 7)
    {
        s_fTestTrophies = false;
        OpenTrophyPage();
    }
    if (FTrophyPageOpen()) { UpdateTrophyPage(); return; }
    // the Remap page over the menu takes the input while it is open
    if (FRemapPageOpen()) { UpdateRemapPage(); return; }
    if (pe->graphics.open && s_menu.state == 7) { pausegraphics::Update(pe->graphics); return; }
    // (the keyboard mapping) a row waits for a key: the menu takes no input meanwhile
    if (s_ikeyCapture >= 0)
    {
        GrfbtnTakePressed(0xFFFF);
        const int key = g_gl.window ? KeyBindingPressed(g_gl.window) : GLFW_KEY_ESCAPE;
        if (key == GLFW_KEY_ESCAPE) s_ikeyCapture = -1;
        else if (key >= 0)
        {
            BindKey(s_ikeyCapture, key);
            s_ikeyCapture = -1;
        }
        return;
    }
    for (MENUENT& e : pe->aent)
    {
        if (e.pfnUpdate == m3::FN_UPD_SLOT) UpdateSlotEntry(*pe, e);
        else if (e.pfnUpdate == m3::FN_UPD_QUIT)
        {
            // orig3 0x001D5320: Save and Quit with a slot and no game of the chooser's lists running, else Quit Game
            const bool fSlot = g_islotChosen >= 0 && !FChallengeRunning3();
            e.id = fSlot ? m3::TX_SAVEQUIT : m3::TX_QUIT;
            e.vaTab = fSlot ? m3::VA_SAVEQUIT : m3::VA_QUIT;
            e.n = 2;
        }
    }
    LO* plo = pe->plo;
    auto playing = [&](int id) { return plo && id >= 0 && FScreenObjBusy(plo, id); };
    auto confirm = [&]() {
        if (pe->fReplaced) BackReplaced();
        else PopPage();
    };
    auto step = [&](int n) {
        if (n < 0) SetMenuState(6);
        else if (n > 0) SetMenuState(5);
    };
    switch (s_menu.state)
    {
    case 1:
        if (playing(m3::PART_BUSY)) return;
        if (s_menu.pending != -1)
        {
            s_menu.depth = s_menu.pending;
            s_menu.pending = -1;
        }
        SetMenuState(7);
        return;
    case 2:
        if (playing(m3::PART_BUSY)) return;
        if (s_menu.pending == -1) --s_menu.depth;
        else s_menu.pending = -1;
        if (s_menu.depth == 0)
        {
            if (plo) HideScreenObj(plo);
            SetMenuState(0);
        }
        else SetMenuState(7);
        return;
    case 3:
    {
        if (playing(IdAnim(*pe, 0x14))) return;
        const int iNext = s_menu.pending;
        s_menu.pending = -1;
        s_menu.depth = iNext;
        // (PC) a page shown again shows its options' current values
        if (PAGE* pgNext = PpageCur())
            for (MENUENT& e : pgNext->aent)
                if (e.pfnInit == m3::FN_INIT_OPTION) InitOptionText(e);
        SetMenuState(4);
        return;
    }
    case 4:
        if (playing(IdAnim(*pe, 0xC))) return;
        SetMenuState(7);
        return;
    case 5:
    case 6:
        if (playing(IdAnim(*pe, s_menu.state == 5 ? 0x18 : 0x1C))) return;
        SetMenuState(7);
        step(NStepUpDown());
        return;
    case 7:
    {
#if defined(_WIN32) && defined(SLY_RUNTIME_BEHAVIOR)
        if (pe->studio.open())
        {
            namespace ui = slyforge::studio_page;
            const auto request = pe->studio.update();
            if (request.child == ui::ModShaders)
            {
                MENUENT shaders{NID_ShaderPage, PFN_ShaderPage};
                SelectEntry(shaders);
            }
            else if (request.child == ui::Display) ReplacePage(AentDisplayOptions(), 0);
            else if (request.child == ui::Msaa)
            {
                GLint samples = 0;
                if (g_gl.window) glGetIntegerv(GL_MAX_SAMPLES, &samples);
                pe->graphics.maxSamples = std::clamp(int(samples), 0, 8);
                if (pe->graphics.maxSamples >= 2)
                    CycleNative(NID_Msaa, request.direction < 0 ? -1 : 1, true, &pe->graphics);
            }
            return;
        }
        // Escape and Start also step back through native pages opened from Studio.
        if (s_menu.depth > 1 && s_menu.apage[1].studio.open() && GrfbtnTakePressed(0x800))
        {
            ClearJoySteps();
            confirm();
            return;
        }
#endif
        const uint32_t grf = GrfbtnTakePressed(0x800 | BtnMenuBack() | BtnMenuConfirm() | BtnMenuErase() |
                                               (FDataAccess() ? 0xC | 0x100 | cloudsave::BtnUpload() : 0));
        if (grf & 0x800) { CloseMenu(); return; }
        if (grf & BtnMenuBack()) { confirm(); return; }
        if (pe->aent.empty() && grf != 0) { confirm(); return; }
        if (s_menu.depth > 0 && (grf & BtnMenuConfirm()) && !pe->aent.empty())
        {
            if (pe->aent[size_t(pe->isel)].id == NID_GraphicsPreset)
            {
                StepGraphicsPreset(*pe, 1);
                return;
            }
            MENUENT& e = pe->aent[size_t(pe->isel)];
            SelectEntry(e);
            if (e.grf & 2) { e.grf &= ~2u; return; }
            if (!(e.grf & 1)) { CloseMenu(); return; }
            confirm();
            return;
        }
        if (grf & BtnMenuErase())
        {
            // Circle: the erase of a slot (on the save / new game pages)
            const int r = KindDataAccess();
            if (r != m3::KIND_SAVE && r != m3::KIND_NEW) return;
            if (DtSlot(IslotOfRow(pe->isel)) == 0.0f) return;
            s_islotTarget = IslotOfRow(pe->isel);
            ShowCard(m3::MSG_ERASE);
            return;
        }
        if (FDataAccess() && (grf & (cloudsave::BtnUpload() | 0x100)))
        {
            // (ShadowNet, cloudsave.h) Select: Cross-Saves (the cloud save into an empty slot, or the selected slot's game
            // to the cloud); Square: straight to Upload to Cloud
            const int islotSel = IslotOfRow(pe->isel);
            if (grf & 0x100) cloudsave::Start(-1, DtSlot(islotSel) != 0.0f ? islotSel : -1);
            else if (DtSlot(IslotOfRow(pe->isel)) == 0.0f) return;
            else cloudsave::Start(IslotOfRow(pe->isel));
            ShowCard(kMsgCloud);
            return;
        }
        if (FDataAccess() && (grf & (0x4 | 0x8)))
        {
            // (QoL Q4) L1 / R1: the previous / next page of slots (cycling), the selection kept on its row
            s_ipageSlot = (s_ipageSlot + ((grf & 0x8) ? 1 : kSlotPages - 1)) % kSlotPages;
            return;
        }
        if (!pe->aent.empty())
        {
            // (Outline Thickness: left / right step the value, as a slider)
            MENUENT& e = pe->aent[size_t(pe->isel)];
#if defined(_WIN32) || defined(SLY3_ANDROID_SHADERC)
            if (e.pfnSelect == PFN_ShaderOption && e.id != NID_ShaderReset)
                if (const int n = NStepLeftRight())
                {
                    StepShaderOption(e.id, n, false);
                    return;
                }
#endif
            if (e.id == NID_GraphicsPreset)
                if (const int n = NStepLeftRight())
                {
                    StepGraphicsPreset(*pe, n);
                    return;
                }
            if (e.id == NID_OutlineThickness)
                if (const int n = NStepLeftRight())
                {
                    StepOutlineThickness(n, false);
                    FSaveDisplaySettings(cane::userDirectory());
                    return;
                }
            step(NStepUpDown());
        }
        return;
    }
    case 8:
        if (playing(m3::PART_BUSY)) return;
        if (plo) HideScreenObj(plo);
        SetMenuState(0);
        return;
    case 9:
        if (playing(m3::PART_SLIDER_OUT)) return;
        if (plo) ResetScreenObjPart(plo, m3::PART_SLIDER_OUT);   // (0x262280)
        SetMenuState(7);
        return;
    case 10:
    {
        MENUENT& e = pe->aent[size_t(pe->isel)];
        const uint32_t grf = GrfbtnTakePressed(0x800 | BtnMenuBack() | BtnMenuConfirm());
        if (grf & 0x800) { CancelSlider(*pe, e); CloseMenu(); }
        else if (grf & BtnMenuBack()) CancelSlider(*pe, e);
        else if (grf & BtnMenuConfirm()) ApplyOption(e);
        else UpdateSlider(*pe, e);
        return;
    }
    case 11:
        if (playing(m3::PART_SLIDER_IN)) return;
        SetMenuState(10);
        return;
    default: return;
    }
}

// (Sly 2's ids: none in Sly 3; its strings are StrMenuScript3's)
std::string StrMenuScript(int id)
{
    (void)id;
    return "";
}

bool FMenuLogoSmall3()
{
    const PAGE* pe = PpageCur();
    if (!pe) return false;
    if (pe->aent.size() > 3) return true;   // an entry behind the logo is seen nowhere else
    // the PC's own pages (Audio Devices...): no picture of the disc to match
    for (const MENUENT& e : pe->aent)
        if (e.id >= NID_Base) return true;
    return false;
}

// The menu's script strings (screen3.cpp): 815..824 the wheel (0x25F440), 917..929 Control Help (0x1F58E8),
// 1692..1698 the data access pages (0x1D1B98 / 0x1D1BF0 / 0x1D1CC8 / 0x1D1E60 / 0x1D1EF8)
bool FStrMenuScript3(int id, std::string* pstr)
{
    char ach[128];
    auto text = [&](int idText) { return StrText3(s_psw, IdText(idText)); };
    auto strEntry = [&](int idText) -> std::string {
        if (idText >= NID_Base) return StrNative(idText);
        return text(idText);
    };
    // the episode's name (0x222410) and the game's percent (0x25E6D0) of a record
    auto strStatus = [&](const GAMESAVE& gs, int iep) {
        static const int s_aid[9] = {0xAA, 0xA3, 0xAB, 0xA4, 0xA5, 0xA6, 0xA7, 0xA8, 0xA9};
        std::snprintf(ach, sizeof(ach), "%d%%", NGamePercent3(gs));
        return (iep >= 0 && iep < 9 ? text(s_aid[iep]) : std::string()) + " : " + ach;
    };
    if (id >= 815 && id <= 824)
    {
        // orig3 0x0025F440: the wheel's entry k around the selection (3: the selected one)
        const PAGE* pe = PpageCur();
        if (!pe || pe->aent.empty()) { *pstr = ""; return true; }
        const int c = int(pe->aent.size());
        int j = (id - 815) + pe->isel - 3;
        while (j < 0) j += c;
        *pstr = strEntry(pe->aent[size_t(j % c)].id);
        return true;
    }
    if (id >= 917 && id <= 929)
    {
        // orig3 0x001F58E8: Control Help's line k of the pad's player (its vt slot 91)
        const int idText = IdControlHelpText(PloMenuPlayer(), id - 917);
        *pstr = idText != -1 ? StrText3(s_psw, idText) : "";
        return true;
    }
    switch (id)
    {
    case 1692: { const int k = KindDataAccess(); *pstr = k < 0 ? "" : text(k); return true; }   // orig3 0x001D1B98
    case 1693:
    {
        // orig3 0x001D1BF0: the current game's status (not at the title)
        if (FTitleShown()) { *pstr = ""; return true; }
        CRef r = RefGetProgress({"episodeCurrent"});
        *pstr = strStatus(g_gamesave, NRef(r));
        return true;
    }
    case 1694:
    {
        // orig3 0x001D1CC8: the selected slot's help
        const PAGE* pe = PpageCur();
        if (!pe || !FDataAccess()) { *pstr = ""; return true; }
        const float g = DtSlot(IslotOfRow(pe->isel));
        // (ShadowNet, cloudsave.h) Cross-Saves on the help's second line, as the save page's Erase (which keeps the
        // line when the slot has a game: the button works there too)
        const std::string strHint = "\n" + cloudsave::StrHint();
        switch (KindDataAccess())
        {
        case m3::KIND_NEW: *pstr = text(g == 0.0f ? 0x33 : 0x32) + strHint; break;
        case m3::KIND_LOAD: *pstr = text(g == 0.0f ? 0x33 : 0x34) + strHint; break;
        case m3::KIND_SAVE: *pstr = text(0x36) + (g != 0.0f ? "\n" + text(0x32) : strHint); break;
        default: *pstr = ""; break;
        }
        return true;
    }
    case 1695:
        // orig3 0x001D1E60 "Back : &2T&."; (QoL Q4) the page indicator and its L1 / R1 prompts on a second line
        *pstr = FDataAccess() ? text(m3::TX_BACK) + " : " + SzMenuBackGlyph() + "\n" + StrSlotPage() : "";
        return true;
    case 1696: case 1697: case 1698:
    {
        // orig3 0x001D1EF8: slot i (its episode and percent, else New Game / Empty)
        const int i = IslotOfRow(id - 1696);
        if (DtSlot(i) != 0.0f)
        {
            CRef r = RefProgressOfSlot(i, {"episodeCurrent"});
            *pstr = strStatus(g_aslot[i].save, NRef(r));
            return true;
        }
        const int k = KindDataAccess();
        *pstr = k == m3::KIND_SAVE ? text(0x55) : (k == m3::KIND_NEW || k == m3::KIND_LOAD) ? text(0x54) : "";
        return true;
    }
    default: return false;
    }
}

// orig3: 0x0021D360: a record's settings take effect: the mixer mode, the music volume (factor 1 of channel 1) and the
// effects' (channels 0 and 3) as 1 - the stored values, the headset (none natively), the screen centre (none on PC)
void ApplyGameSettings(const GAMESAVE& gs)
{
    GAMESAVE saved = g_gamesave;
    g_gamesave = gs;
    const CRef rMix = RefSetting("nMixerMode");
    const CRef rMusic = RefSetting("uMusicVolume");
    const CRef rEffects = RefSetting("uEffectsVolume");
    g_gamesave = saved;
    if (g_saveopts.fStore)
    {
        // (PC) the options are Settings.ini's (display.h SAVEOPTS), not a record's: the current record mirrors them
        SyncOptionsToRecord();
        SetSoundPlaybackMode(g_saveopts.speakers);
        ApplySoundOptions();
        g_sound.fEffect = g_saveopts.fHeadset ? 1 : 0;   // (orig3 0x475000: the headset option)
        return;
    }
    // the headset (flags "fUseHeadset": sound.cpp UpdateMicNoise, spiop's headset tracks)
    if (const CRef r = [&] { GAMESAVE s0 = g_gamesave; g_gamesave = gs; CRef rr = RefSetting("fUseHeadset"); g_gamesave = s0; return rr; }();
        r.m_tagk != TAGK_Nil)
        g_sound.fEffect = NRef(r);
    if (rMix.m_tagk != TAGK_Nil) SetSoundPlaybackMode(NRef(rMix));
    if (rMusic.m_tagk != TAGK_Nil) SetSoundChannelVolume(1, 1, 1.0f - GRef(rMusic));
    if (rEffects.m_tagk != TAGK_Nil)
    {
        SetSoundChannelVolume(0, 1, 1.0f - GRef(rEffects));
        SetSoundChannelVolume(3, 1, 1.0f - GRef(rEffects));
    }
}

// (the camera code) the Camera Options… page's setting of a camera kind: Left/Right (fVertical false) or Up/Down reversed
bool FCamReverse3(int kind, bool fVertical)
{
    if (g_saveopts.fStore && kind >= 0 && kind < 8) return FCameraOption(kind, fVertical ? 1 : 0);
    return NRef(RefCamPref(kind, fVertical)) != 0;
}

// The pause menu uses the active episode (orig3 0x4798A0), including on shared maps.
int IepisodeMenuCur3() { return IepisodeCur(); }
