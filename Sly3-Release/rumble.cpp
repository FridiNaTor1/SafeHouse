// The pad's vibration: rumble.h.
#include <algorithm>
#if defined(__ANDROID__) || defined(CANE_IOS)
#include "mobile_app.h"
#endif
#include "rumble.h"
#include "vr.h"

#include "clock.h"
#include "game/sly3.h"
#include "hackmp3.h"
#include "joy.h"
#include "ref.h"
#include "savedata.h"

#include <GLFW/glfw3.h>
#include "pad_rumble.h"
#ifdef CANE_SDL_RUMBLE
#include "aipursuit.h"
#include "controller_bt.h"
#ifdef _WIN32
#include "controller_speaker.h"
#include <SDL_hidapi.h>
#include <string_view>
#endif
#include "controller_family.h"
#include "game/task3.h"
#include "po.h"
#include "sw.h"
#include <atomic>
#include <mutex>
#endif

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

extern int g_frameJoy;

namespace
{
// orig 0x2C2260: the 11 retail patterns {crumins, {small motor, big motor, dt} x 32} (from SCUS_973.16; the same in
// every region's ELF of this layout). Each step holds its motors for dt; a pattern loops until the rumble's time ends.
constexpr RUMPAT s_arumpat[RUMK_Max] = {
    {1, {{1, 0, 0.05f}}},
    {2, {{0, 150, 0.05f}, {0, 0, 0.05f}}},
    {2, {{0, 210, 0.05f}, {0, 0, 0.1f}}},
    {2, {{0, 255, 0.1f}, {0, 0, 0.1f}}},
    {7, {{0, 210, 0.1f}, {0, 190, 0.01f}, {0, 170, 0.01f}, {0, 150, 0.01f}, {0, 130, 0.01f}, {0, 110, 0.01f}, {0, 0, 0.25f}}},
    {2, {{1, 255, 0.1f}, {1, 0, 0.05f}}},
    {2, {{0, 170, 0.05f}, {0, 0, 0.1f}}},
    {2, {{0, 170, 0.05f}, {0, 0, 0.1f}}},
    {2, {{0, 170, 0.05f}, {0, 0, 0.1f}}},
    {3, {{0, 160, 0.15f}, {0, 0, 0.1f}, {0, 90, 0.05f}}},
    {5, {{0, 255, 0.2f}, {0, 0, 0.08f}, {0, 200, 0.13f}, {0, 0, 0.06f}, {0, 150, 0.11f}}},
};

bool FLog()
{
    static const bool s_f = [] { const char* psz = std::getenv("SLY2N_RUMBLELOG"); return psz && *psz && *psz != '0'; }();
    return s_f;
}

// (--rumble-selftest) the actuator writes, captured instead of sent
std::vector<std::pair<int, std::pair<int, int>>>* s_pawrite = nullptr;

// the platform side
int s_jid = -1;
bool s_fWindow = false;

struct LightColor
{
    uint8_t r = 0, g = 0, b = 0;
    bool operator==(const LightColor&) const = default;
};

// The Galleon Duel and Hackathon palettes give the Guru orange, Panda King red, Penelope pink and
// Carmelita yellow. Dimitri also has a separate playable diving object (game/diver3.cpp).
constexpr int kDimitri = S3CID(0x3B), kDiver = 0x57;
constexpr LightColor HeroColor(int cid)
{
    switch (cid)
    {
    case sly3::CID_JT: return {0, 0, 255};
    case sly3::CID_BENTLEY: return {0, 255, 0};
    case sly3::CID_MURRAY: return {160, 0, 255};
    case sly3::CID_GURU: return {255, 90, 0};
    case sly3::CID_PANDA_KING: return {255, 0, 0};
    case sly3::CID_PENELOPE: return {255, 30, 140};
    case sly3::CID_CARMELITA: return {255, 235, 0};
    case kDimitri:
    case kDiver: return {0, 230, 255};
    default: return {};
    }
}

constexpr int HackHero(int character)
{
    switch (character)
    {
    case hackmp3::CHAR_Bentley: return sly3::CID_BENTLEY;
    case hackmp3::CHAR_Sly: return sly3::CID_JT;
    case hackmp3::CHAR_Penelope: return sly3::CID_PENELOPE;
    case hackmp3::CHAR_Carmelita: return sly3::CID_CARMELITA;
    case hackmp3::CHAR_Murray: return sly3::CID_MURRAY;
    case hackmp3::CHAR_PandaKing: return sly3::CID_PANDA_KING;
    default: return sly3::CID_NONE;
    }
}

struct Lightbar
{
    bool red = false;
    double nextPhase = 0;

    LightColor color(int cid, bool pursued, double now)
    {
        if (pursued)
        {
            if (now >= nextPhase)
            {
                red = !red;
                nextPhase = now + 0.4;  // real seconds, no catch-up flashes after a stall
            }
            return red ? LightColor{255, 0, 0} : LightColor{0, 0, 255};
        }
        red = false;
        nextPhase = 0;
        return HeroColor(cid);
    }
};

#ifdef _WIN32
// GLFW expects signed sticks and triggers resting at -1. Keep dead zones and bindings in pcinput.cpp.
constexpr float GamepadAxis(int axis, int16_t value)
{
    const float scaled = axis < GLFW_GAMEPAD_AXIS_LEFT_TRIGGER ? value / 32767.f : value / 16383.5f - 1.f;
    return std::clamp(scaled, -1.f, 1.f);
}
#endif

#ifdef CANE_SDL_RUMBLE
cane::rumble::SdlRumble s_sdl;
bool s_fSdlTried = false;
std::mutex s_pathMutex;
std::string s_sonyPath;
std::atomic<unsigned> s_sonyGeneration{0};
SDL_JoystickID s_sonyId = -1;
Lightbar s_light;
LightColor s_sent;
double s_nextPoll = 0;
double s_refreshColor = 0;

#ifdef _WIN32
// SDL 2.30 normally merges these transports itself. Its USB serial is lower
// case, but Windows can give the same Bluetooth address in upper case.
template<typename Char> uint64_t Ds4Address(const Char* serial)
{
    if (!serial) return 0;
    const std::basic_string_view<Char> s(serial);
    if (s.size() != 12 && s.size() != 17) return 0;
    const bool grouped = s.size() == 17;
    if (grouped && s[2] != '-' && s[2] != ':') return 0;
    uint64_t address = 0;
    for (size_t i = 0; i < s.size(); ++i)
    {
        const auto ch = s[i];
        if (grouped && i % 3 == 2)
        {
            if (ch != s[2]) return 0;
            continue;
        }
        address <<= 4;
        if (ch >= '0' && ch <= '9') address |= ch - '0';
        else if (ch >= 'A' && ch <= 'F') address |= ch - 'A' + 10;
        else if (ch >= 'a' && ch <= 'f') address |= ch - 'a' + 10;
        else return 0;
    }
    return address == 0xffffffffffffULL ? 0 : address;
}

uint64_t Ds4UsbAddress(const unsigned char* report, int size)
{
    if (size < 7 || report[0] != 0x12) return 0;
    uint64_t address = 0;
    for (int i = 6; i > 0; --i) address = (address << 8) | report[i];
    return address == 0xffffffffffffULL ? 0 : address;
}

bool Ds4UsbPath(const char* path)
{
    constexpr char prefix[] = R"(\\?\hid#vid_054c&pid_09cc)";
    constexpr size_t length = sizeof(prefix) - 1;
    return path && SDL_strncasecmp(path, prefix, length) == 0 &&
           (path[length] == '&' || path[length] == '#');
}

uint64_t Ds4DeviceAddress(SDL_GameController* pad, const char* path, bool usb)
{
    const char* serial = SDL_GameControllerGetSerial(pad);
    if (serial && *serial) return Ds4Address(serial);
    // Only for a missing SDL serial on an exact USB/Bluetooth candidate pair.
    // Read identity only. Never enable extended mode or send effects here.
    SDL_hid_device* hid = SDL_hid_open_path(path, 0);
    if (!hid) return 0;
    uint64_t address = 0;
    if (usb)
    {
        unsigned char report[16] = {0x12};
        const int size = SDL_hid_get_feature_report(hid, report, sizeof(report));
        address = Ds4UsbAddress(report, size);
    }
    else
    {
        wchar_t value[32]{};
        if (SDL_hid_get_serial_number_string(hid, value, 31) == 0) address = Ds4Address(value);
    }
    SDL_hid_close(hid);
    return address;
}

int Ds4PairUsbIndex(const char* a, const char* b)
{
    if (Ds4UsbPath(a) && IsBluetoothPad(b, kDualShock4V2)) return 0;
    if (Ds4UsbPath(b) && IsBluetoothPad(a, kDualShock4V2)) return 1;
    return -1;
}

bool SameDs4Address(uint64_t a, uint64_t b) { return a != 0 && a == b; }

SDL_GameController* SameDs4OnUsb(SDL_GameController* a, SDL_GameController* b)
{
    const char* paths[] = {SDL_GameControllerPath(a), SDL_GameControllerPath(b)};
    const int usb = Ds4PairUsbIndex(paths[0], paths[1]);
    if (usb < 0) return nullptr;
    SDL_GameController* pads[] = {a, b};
    const auto wired = SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(pads[usb]));
    const auto radio = SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(pads[1 - usb]));
    if (wired < 0 || radio < 0 || wired == radio) return nullptr;
    // The game can ask several times per frame. Never retain device pointers.
    // SDL assigns a fresh instance ID upon reconnection.
    static SDL_JoystickID lastUsb = -1, lastBt = -1;
    static bool same = false;
    static Uint64 retry = 0;
    const auto now = SDL_GetTicks64();
    if (wired != lastUsb || radio != lastBt || (!same && now >= retry))
    {
        const auto x = Ds4DeviceAddress(pads[usb], paths[usb], true);
        const auto y = Ds4DeviceAddress(pads[1 - usb], paths[1 - usb], false);
        same = SameDs4Address(x, y);
        lastUsb = wired;
        lastBt = radio;
        retry = now + 2000;
        if (FLog()) std::fprintf(stderr, "rumble: DS4 USB + Bluetooth: %s\n",
                                 same ? "same controller, using USB" : "ambiguous, no shared effects");
    }
    return same ? pads[usb] : nullptr;
}
#endif

SDL_GameController* SonyPadForJid(int jid, double now)
{
    const char* guid = glfwGetJoystickGUID(jid);
    const auto ids = cane::input::parseGuid(guid ? guid : "");
    const auto family = cane::input::familyFromIds(ids.vendor, ids.product);
    if (family != cane::input::Family::PS4 && family != cane::input::Family::PS5) return nullptr;
#ifdef _WIN32
    if (ids.vendor == 0x054c && ids.product == kDualShock4V2)
        return s_sdl.uniqueController(ids.vendor, ids.product, now, SameDs4OnUsb);
#endif
    return s_sdl.uniqueController(ids.vendor, ids.product, now);
}

#ifdef _WIN32
// SDL 2's extended Bluetooth reports stop DirectInput from receiving normal data. Read that pad through
// the same SDL handle, including on launch with extended reports already enabled. Leave USB on GLFW.
int ReadGamepadState(int jid, GLFWgamepadstate* state)
{
    auto* pad = SonyPadForJid(jid, glfwGetTime());
    if (!pad || !IsBluetoothPad(SDL_GameControllerPath(pad), SDL_GameControllerGetProduct(pad)))
        return glfwGetGamepadState(jid, state);
    SDL_GameControllerUpdate();
    if (!SDL_GameControllerGetAttached(pad)) return GLFW_FALSE;
    if (!SDL_GameControllerHasLED(pad)) return glfwGetGamepadState(jid, state);
    constexpr SDL_GameControllerButton buttons[] = {
        SDL_CONTROLLER_BUTTON_A, SDL_CONTROLLER_BUTTON_B, SDL_CONTROLLER_BUTTON_X, SDL_CONTROLLER_BUTTON_Y,
        SDL_CONTROLLER_BUTTON_LEFTSHOULDER, SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, SDL_CONTROLLER_BUTTON_BACK,
        SDL_CONTROLLER_BUTTON_START, SDL_CONTROLLER_BUTTON_GUIDE, SDL_CONTROLLER_BUTTON_LEFTSTICK,
        SDL_CONTROLLER_BUTTON_RIGHTSTICK, SDL_CONTROLLER_BUTTON_DPAD_UP, SDL_CONTROLLER_BUTTON_DPAD_RIGHT,
        SDL_CONTROLLER_BUTTON_DPAD_DOWN, SDL_CONTROLLER_BUTTON_DPAD_LEFT};
    static_assert(std::size(buttons) == GLFW_GAMEPAD_BUTTON_LAST + 1);
    for (int i = 0; i <= GLFW_GAMEPAD_BUTTON_LAST; ++i)
        state->buttons[i] = SDL_GameControllerGetButton(pad, buttons[i]);
    for (int i = 0; i <= GLFW_GAMEPAD_AXIS_LAST; ++i)
        state->axes[i] = GamepadAxis(i, SDL_GameControllerGetAxis(pad, SDL_GameControllerAxis(i)));
    return GLFW_TRUE;
}
#endif

void SelectSonyPad(SDL_GameController* pad)
{
    const SDL_JoystickID id = pad ? SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(pad)) : -1;
    if (s_sonyId == id) return;
    if (s_sonyId >= 0 && s_sent != LightColor{})
        if (auto* old = SDL_GameControllerFromInstanceID(s_sonyId); old && SDL_GameControllerGetAttached(old))
            SDL_GameControllerSetLED(old, 0, 0, 0);
    s_sonyId = id;
    s_light = {};
    s_sent = {};
    s_refreshColor = 0;
    const char* path = pad ? SDL_GameControllerPath(pad) : nullptr;
#ifdef _WIN32
    // Enable extended mode only after we can also read this Bluetooth pad. SDL honours explicit overrides.
    if (pad && IsBluetoothPad(path, SDL_GameControllerGetProduct(pad)) && !SDL_GameControllerHasLED(pad))
    {
        const bool ps5 = SDL_GameControllerGetType(pad) == SDL_CONTROLLER_TYPE_PS5;
        const char* hint = ps5 ? SDL_HINT_JOYSTICK_HIDAPI_PS5_RUMBLE : SDL_HINT_JOYSTICK_HIDAPI_PS4_RUMBLE;
        if (!ps5 || SDL_GetHintBoolean(SDL_HINT_JOYSTICK_HIDAPI_PS4_RUMBLE, SDL_TRUE))
            SDL_SetHintWithPriority(hint, "1", SDL_HINT_DEFAULT);
    }
#endif
    std::lock_guard lock(s_pathMutex);
    s_sonyPath = path ? path : "";
    ++s_sonyGeneration;
}

void UpdateLightbar(int jid, double now)
{
    if (jid == s_jid && now < s_nextPoll) return;
    auto* pad = SonyPadForJid(jid, now);
    SelectSonyPad(pad);
    s_nextPoll = now + (pad ? 0.05 : 0.5);
    if (!pad || !SDL_GameControllerHasLED(pad)) return;
#ifndef _WIN32
    SDL_GameControllerUpdate();  // finish the DualSense's delayed Bluetooth LED initialisation
#endif

    LO* player = g_psw ? PloPoCurrent(g_psw) : nullptr;
    // Carmelita and Dimitri are playable outside the PLAYER class. Honour direct control before
    // falling back to GAME's character while a dial or a vehicle temporarily owns the pad.
    int hero = player ? player->Cid() : sly3::CID_NONE;
    if (hero == 0x4A && hackmp3::FGame(g_psw))
        hero = HackHero(hackmp3::IcharPlayer(0));
    else if (player && HeroColor(hero) == LightColor{})
        if (LO* owner = PloFindSwPlayerByOid3(g_psw, g_gametasks3.aoidPlayer[0])) hero = owner->Cid();
    // Same active-pursuit test as UpdateSpawner. A record can outlive its final guard.
    const TARGETREC* target = player ? PtargetrecFind(player) : nullptr;
    const auto color = s_light.color(hero, target && !target->apguard.empty(), now);
    // A brief wireless dropout can reset the light without changing the device id.
    if (color == s_sent && (color == LightColor{} || now < s_refreshColor)) return;
    if (SDL_GameControllerSetLED(pad, color.r, color.g, color.b) == 0)
    {
        if (FLog() && !(color == s_sent))
            std::fprintf(stderr, "rumble: lightbar command accepted (%d %d %d)\n", int(color.r), int(color.g), int(color.b));
        s_sent = color;
        s_refreshColor = now + 2.0;
    }
    else s_nextPoll = now + 0.5;
}
#endif

#ifdef __SWITCH__
}  // namespace
void CaneSwitchRumble(float low, float high);   // platform/switch/glfw_switch.cpp (HD rumble)
namespace
{
#endif
void SendMotors(uint8_t bSmall, uint8_t bBig)
{
    // (VR, vr.h: the headset's controllers are the pad (pcinput: no joystick chosen): both hands vibrate, the big motor as
    // the strength, the small one (on / off) as a light one; Controller Vibration Off: none)
    if (vr::FActive() && s_fWindow && s_jid < 0)
    {
        if (!g_fControllerVibration) bSmall = bBig = 0;
        const float g = std::max(float(bBig) / 255.0f, bSmall ? 0.3f : 0.0f);
        vr::Rumble(g, g);
        return;
    }
#if defined(__SWITCH__)
    // the DualShock's motors on the Joy-Cons / Pro Controller: the big one (0..255) as the low band's amplitude, the
    // small one (on / off) as the high band at full
    if (!s_fWindow || s_jid < 0) return;
    if (!g_fControllerVibration) bSmall = bBig = 0;
    CaneSwitchRumble(float(bBig) / 255.0f, bSmall ? 1.0f : 0.0f);
#elif defined(CANE_SDL_RUMBLE)
    if (!s_fWindow || s_jid < 0) return;   // (headless, the keyboard and mouse: nothing to drive)
#if defined(__ANDROID__) || defined(CANE_IOS)
    if (s_jid == GLFW_JOYSTICK_LAST)
    {
        // the on-screen pad: the device's own vibrator, the big motor as its strength (the small one: a light buzz)
        if (!g_fControllerVibration) bSmall = bBig = 0;
        cane::mobile::vibrate(std::max<int>(bBig, bSmall ? 96 : 0));
        return;
    }
#endif
    if (!s_sdl.ready()) return;   // (started by SetRumblePad at the first windowed frame)
    if (!g_fControllerVibration) bSmall = bBig = 0;
    s_sdl.set(glfwGetJoystickGUID(s_jid), cane::rumble::MotorsFromDualShock(bSmall, bBig), glfwGetTime());
#else
    (void)bSmall;
    (void)bBig;
#endif
}

// orig 0x243870 scePadSetActDirect(port, slot, ab): ab[0] the small motor, ab[1] the big one (the align {0, 1} set by
// UpdateJoy's 0x243930 when the DualShock 2 came up)
void SetActDirect(RUMBLE* prumble, uint8_t bSmall, uint8_t bBig)
{
    (void)prumble;
    if (s_pawrite)
    {
        s_pawrite->push_back({g_frameJoy, {bSmall, bBig}});
        return;
    }
    if (FLog())
        std::fprintf(stderr, "rumble: frame %d tReal %.4f act small %d big %d\n", g_frameJoy, g_clock.tReal, bSmall, bBig);
    SendMotors(bSmall, bBig);
}
}  // namespace

// orig 0x2E0CCC (the JOY's RUMBLE): the port's pad is a ready DualShock 2 from the start, so InitRumble's Dead -> Idle
// (SetJoyJoys 0x1875B8 on joyk reaching 3) is its initial state
RUMBLE g_rumble{0, 0, RUMS_Idle};
// (debug: SLY2N_VIBRATION=n starts the option at n, e.g. 2 (on) for the runs that start in a world without the title)
int g_vibrationSetting = [] { const char* psz = std::getenv("SLY2N_VIBRATION"); return psz ? std::atoi(psz) : 0; }();
bool g_fControllerVibration = true;

const RUMPAT& RumpatRetail(int rumk) { return s_arumpat[rumk]; }

// orig 0x001D5150
void InitRumble(RUMBLE* prumble, int nPort, int nSlot)
{
    SetRumbleRums(prumble, prumble->rums == RUMS_Dead ? RUMS_Idle : RUMS_Stop);
    prumble->nPort = nPort;
    prumble->nSlot = nSlot;
}

// orig 0x001D51B8 (once per frame from UpdateJoy, by the clock's raw frame step +0x40). One step per frame at most,
// as the original: a long frame does not skip steps.
void UpdateRumble(RUMBLE* prumble)
{
    const float dtReal = g_clock.dt40;
    switch (prumble->rums)
    {
    case RUMS_Rumble:
        if (prumble->dtRumble > 0.0f)
        {
            prumble->dtRumins -= dtReal;
            if (prumble->dtRumins <= 0.0f)
            {
                if (++prumble->irumins >= prumble->pattern.crumins) prumble->irumins = 0;
                const RUMINS& ins = prumble->pattern.arumins[prumble->irumins];
                SetActDirect(prumble, ins.fHighSpeedMotor, ins.bLowSpeedMotor);
                prumble->dtRumins = ins.dt;
            }
            prumble->dtRumble -= dtReal;
        }
        else
            SetRumbleRums(prumble, RUMS_Stop);
        break;
    case RUMS_Stop:
    case RUMS_Kill:
        // the motors written off every frame for four frames (SetRumbleRums' dtRumins), then idle / dead
        if (prumble->dtRumins > 0.0f)
        {
            StopRumbleActuators(prumble);
            prumble->dtRumins -= dtReal;
        }
        else
            SetRumbleRums(prumble, prumble->rums == RUMS_Stop ? RUMS_Idle : RUMS_Dead);
        break;
    default: break;
    }
}

// orig 0x001D5310 (orig3: 0x210BD8, the same C in the Sly 3 decomp)
void TriggerRumbleRumk(RUMBLE* prumble, int rumk, float dt)
{
    // (the original indexes the table unchecked; a bad kind from data is dropped here)
    if (rumk < 0 || rumk >= RUMK_Max) return;
    TriggerRumbleRumpat(prumble, &s_arumpat[rumk], dt);
}

// orig 0x001D5340 (rums -1 first, so a rumble already running starts over at its first step)
void TriggerRumbleRumpat(RUMBLE* prumble, const RUMPAT* prumpat, float dt)
{
    if (prumble->rums == RUMS_Dead || prumpat->crumins <= 0 || prumpat->crumins > 32 || !FVibrationEnabled()) return;
    prumble->dtRumble = dt;
    prumble->pattern = *prumpat;
    prumble->irumins = 0;
    prumble->dtRumins = prumpat->arumins[0].dt;
    prumble->rums = RUMS_Nil;
    SetRumbleRums(prumble, RUMS_Rumble);
}

// orig 0x001D53C0
void SetRumbleRums(RUMBLE* prumble, RUMS rums)
{
    if (rums == prumble->rums) return;
    switch (rums)
    {
    case RUMS_Rumble:
        SetActDirect(prumble, prumble->pattern.arumins[0].fHighSpeedMotor, prumble->pattern.arumins[0].bLowSpeedMotor);
        prumble->rums = rums;
        break;
    case RUMS_Stop:
    case RUMS_Kill:
        StopRumbleActuators(prumble);
        prumble->dtRumins = g_clock.dt40 * 4.0f;   // (D_002DDF10: the clock +0x40)
        prumble->rums = rums;
        break;
    default:
        prumble->rums = rums;
        break;
    }
}

// orig 0x001D5468
void StopRumbleActuators(RUMBLE* prumble) { SetActDirect(prumble, 0, 0); }

// orig 0x001D5498 (RumbleUnknown1: from the title's show 0x1DD820)
void EnableVibration()
{
    if (g_vibrationSetting == 0) g_vibrationSetting = 1;
}

// orig 0x001D54B8: the menu's choice (2 on / 3 off) written into the game record's "fNoVibration"
void ApplyVibrationSetting()
{
    CRef r;
    switch (g_vibrationSetting)
    {
    case 2: r.SetBool(0); FSetProgress({"flags", "joyLeft", "fNoVibration"}, r); break;
    case 3: r.SetBool(1); FSetProgress({"flags", "joyLeft", "fNoVibration"}, r); break;
    default: break;
    }
}

// orig 0x001D55B8
bool FVibrationEnabled()
{
    switch (g_vibrationSetting)
    {
    case 2: return true;
    case 0:
    case 3: return false;
    default:
    {
        const CRef r = RefGetProgress({"flags", "joyLeft", "fNoVibration"});
        return (r.m_n ^ 1) != 0;   // (the tag's word: an unset flag reads 0, on)
    }
    }
}

// orig 0x001AFB88 cases 72 / 73
void SetVibrationOption(bool fOff)
{
    g_vibrationSetting = fOff ? 3 : 2;
    CRef r;
    r.SetBool(fOff ? 1 : 0);
    FSetProgress({"flags", "joyLeft", "fNoVibration"}, r);
}

// orig 0x00187E28 (JOY +0x10E8 fRumbleEnabled: always 1, set by InitJoy 0x187150; +0x1010 joyk >= 3 a DualShock;
// +0x100C joys 3 ready)
void TriggerJoyRumbleRumk(int rumk, float dt, const char* psz)
{
    if (FLog())
        std::fprintf(stderr, "rumble: frame %d tReal %.4f trigger rumk %d dt %.3f (%s)%s\n", g_frameJoy, g_clock.tReal, rumk, dt,
                     psz ? psz : "?", FVibrationEnabled() ? "" : " [vibration option off]");
    if (g_joyps2.joyk >= 3 && g_joyps2.joys == 3) TriggerRumbleRumk(&g_rumble, rumk, dt);
}

void TriggerJoyRumblePattern3(const RUMPAT& pattern, float dt)
{
    if (g_joyps2.joyk >= 3 && g_joyps2.joys == 3) TriggerRumbleRumpat(&g_rumble, &pattern, dt);
}

void StopJoyRumble() { SetRumbleRums(&g_rumble, RUMS_Stop); }

// orig3 0x210D78 (the pad's motors set directly while a Sly 3 object holds the rumble in its state 5, e.g. the safe
// dial's near / level hint): only when vibration is on and no pattern runs
void SetJoyMotorsDirect3(bool fSmall, uint8_t bBig)
{
    if (!FVibrationEnabled() || g_rumble.rums == RUMS_Rumble) return;
    SetActDirect(&g_rumble, fSmall ? 1 : 0, bBig);
}

unsigned SonyControllerGeneration()
{
#ifdef CANE_SDL_RUMBLE
    return s_sonyGeneration.load();
#else
    return 0;
#endif
}

std::string ActiveSonyControllerPath()
{
#ifdef CANE_SDL_RUMBLE
    std::lock_guard lock(s_pathMutex);
    return s_sonyPath;
#else
    return {};
#endif
}

void StartPadRumble()
{
#ifdef CANE_SDL_RUMBLE
    // SDL's controller subsystem at the first windowed frame (the boot), not at the first vibration: its start takes
    // about half a second (R21: the stutter the first time a vibration happened)
    if (!s_fSdlTried)
    {
        s_fSdlTried = true;
#ifdef _WIN32
        if (s_sdl.startup())
        {
            // GLFW handles hotplug events. Poll state directly without accumulating a second event queue.
            SDL_JoystickEventState(SDL_IGNORE);
            SDL_GameControllerEventState(SDL_IGNORE);
            cane::input::readRawGamepadState = ReadGamepadState;
        }
#else
        // Bluetooth lightbars require extended reports. Honour SDL overrides supplied by the user.
        SDL_SetHintWithPriority(SDL_HINT_JOYSTICK_HIDAPI_PS4_RUMBLE, "1", SDL_HINT_DEFAULT);
        SDL_SetHintWithPriority(SDL_HINT_JOYSTICK_HIDAPI_PS5_RUMBLE, "1", SDL_HINT_DEFAULT);
        s_sdl.startup();
#endif
    }
#endif
}

void SetRumblePad(int jid, bool fWindow)
{
#ifdef CANE_SDL_RUMBLE
    // another pad (or none) in use: the old one's motors off; the new one opened (and warmed) now
    if (jid != s_jid && s_sdl.ready())
    {
        s_sdl.stopAll();
        // Drop stale SDL handles even if GLFW reuses its slot and GUID on reconnect.
        if (fWindow) s_sdl.prepare(nullptr, glfwGetTime());
    }
    if (s_sdl.ready() && fWindow && jid >= 0) UpdateLightbar(jid, glfwGetTime());
    else SelectSonyPad(nullptr);
#endif
    s_jid = jid;
    s_fWindow = fWindow;
}

void ShutdownPadRumble()
{
#ifdef CANE_SDL_RUMBLE
    SelectSonyPad(nullptr);
#ifdef _WIN32
    cane::input::readRawGamepadState = glfwGetGamepadState;
#endif
    s_sdl.shutdown();
    s_fSdlTried = false;
#endif
}

// ---- --rumble-selftest
int RumbleSelfTestCommand()
{
    int failed = 0, checks = 0;
    auto check = [&](bool f, const std::string& what) {
        ++checks;
        if (!f)
        {
            ++failed;
            std::printf("FAIL %s\n", what.c_str());
        }
    };
    // No SDL initialisation or physical output. Include switching characters during a pursuit.
    Lightbar light;
    constexpr LightColor blue{0, 0, 255}, green{0, 255, 0}, purple{160, 0, 255}, red{255, 0, 0};
    check(light.color(sly3::CID_JT, false, 0) == blue, "Sly blue");
    check(light.color(sly3::CID_BENTLEY, false, 1) == green, "Bentley green");
    check(light.color(sly3::CID_MURRAY, false, 2) == purple, "Murray purple");
    check(light.color(sly3::CID_JT, true, 3) == red, "pursuit starts red");
    check(light.color(sly3::CID_JT, true, 3.39) == red, "pursuit holds red");
    check(light.color(sly3::CID_JT, true, 3.41) == blue, "pursuit alternates blue");
    check(light.color(sly3::CID_JT, true, 3.82) == red, "pursuit repeats red");
    check(light.color(sly3::CID_MURRAY, false, 4) == purple, "pursuit ends on current character");
    check(light.color(sly3::CID_BENTLEY, true, 5) == red, "fresh pursuit starts red");
    check(light.color(sly3::CID_BENTLEY, false, 6) == green, "restore Bentley");
    check(light.color(sly3::CID_NONE, false, 7) == LightColor{}, "clear light without a player");
    const auto checkHero = [&](int cid, LightColor expected, const char* name) {
        check(light.color(cid, false, 8) == expected, name);
        check(light.color(cid, true, 9) == red && light.color(cid, true, 9.41) == blue &&
              light.color(cid, false, 10) == expected, std::string(name) + " restored after pursuit");
    };
    checkHero(sly3::CID_GURU, {255, 90, 0}, "Guru orange");
    checkHero(sly3::CID_PANDA_KING, red, "Panda King red");
    checkHero(sly3::CID_PENELOPE, {255, 30, 140}, "Penelope pink");
    checkHero(sly3::CID_CARMELITA, {255, 235, 0}, "Carmelita yellow");
    checkHero(kDimitri, {0, 230, 255}, "Dimitri cyan");
    checkHero(kDiver, {0, 230, 255}, "Dimitri diving");
    check(HackHero(hackmp3::CHAR_Penelope) == sly3::CID_PENELOPE, "Hackathon player choice");
#ifdef _WIN32
#ifdef CANE_SDL_RUMBLE
    // Synthetic identity data only. Do not initialize SDL or open devices.
    constexpr auto wire = R"(\\?\HID#VID_054C&PID_09CC&MI_03#test)";
    constexpr auto radio = R"(\\?\hid#{00001124-0000-1000-8000-00805f9b34fb}#test)";
    constexpr unsigned char report[] = {0x12, 0xef, 0xcd, 0xab, 0x03, 0x02, 0x01};
    constexpr unsigned char other[] = {0x11, 0xef, 0xcd, 0xab, 0x03, 0x02, 0x01};
    const auto id = Ds4UsbAddress(report, 7);
    check(id == 0x010203abcdefULL && SameDs4Address(id, Ds4Address("010203ABCDEF")), "DS4 USB feature and BT serial");
    check(SameDs4Address(Ds4Address("01-02-03-ab-cd-ef"), Ds4Address(L"01:02:03:AB:CD:EF")), "DS4 serial formatting");
    check(!SameDs4Address(id, Ds4Address("010203ABCDE0")), "different controllers stay ambiguous");
    check(!SameDs4Address(0, 0) && !Ds4Address("000000000000") && !Ds4Address("FFFFFFFFFFFF"), "reject empty identities");
    check(!Ds4Address("01-02:03-AB-CD-EF") && !Ds4Address("010203ABCDEG") &&
          !Ds4Address("010203ABCDE") && !Ds4Address("010203ABCDEF0"), "reject malformed identities");
    check(!Ds4UsbAddress(report, 6) && !Ds4UsbAddress(other, 7), "reject incomplete or unrelated features");
    check(Ds4PairUsbIndex(wire, radio) == 0 && Ds4PairUsbIndex(radio, wire) == 1, "prefer USB in either order");
    check(Ds4PairUsbIndex(wire, wire) < 0 && Ds4PairUsbIndex(radio, radio) < 0 &&
          Ds4PairUsbIndex(nullptr, radio) < 0 && Ds4PairUsbIndex("unknown", radio) < 0, "reject unproven transports");
#endif
    check(GamepadAxis(GLFW_GAMEPAD_AXIS_LEFT_X, -32768) == -1, "negative stick limit");
    check(GamepadAxis(GLFW_GAMEPAD_AXIS_RIGHT_Y, 32767) == 1, "positive stick limit");
    check(GamepadAxis(GLFW_GAMEPAD_AXIS_LEFT_Y, 0) == 0, "centred stick");
    check(GamepadAxis(GLFW_GAMEPAD_AXIS_LEFT_TRIGGER, 0) == -1, "trigger rest");
    check(GamepadAxis(GLFW_GAMEPAD_AXIS_RIGHT_TRIGGER, 32767) == 1, "trigger full travel");
#endif
    // the mapping (platform/pad_rumble.h): big motor -> SDL low frequency, small motor on -> high frequency full
    using cane::rumble::MotorsFromDualShock;
    check(MotorsFromDualShock(0, 0).low == 0 && MotorsFromDualShock(0, 0).high == 0, "motors off");
    check(MotorsFromDualShock(1, 0).high == 0xFFFF && MotorsFromDualShock(1, 0).low == 0, "small motor -> high frequency");
    check(MotorsFromDualShock(0, 255).low == 0xFFFF && MotorsFromDualShock(0, 255).high == 0, "big motor 255 -> low frequency full");
    for (int b = 0; b < 256; ++b)
        check(MotorsFromDualShock(0, uint8_t(b)).low == b * 257, "big motor " + std::to_string(b) + " linear");
    check(MotorsFromDualShock(7, 150).high == 0xFFFF && MotorsFromDualShock(7, 150).low == 150 * 257, "any non-zero small byte is on");
    // the table (0x2C2260)
    int cins = 0;
    for (const RUMPAT& p : s_arumpat)
    {
        check(p.crumins > 0 && p.crumins <= 32, "pattern size");
        cins += p.crumins;
    }
    check(cins == 30, "the retail table's 30 steps");
    check(s_arumpat[3].arumins[0].bLowSpeedMotor == 255 && s_arumpat[3].arumins[0].dt == 0.1f, "rumk 3's first step");
    check(s_arumpat[5].arumins[0].fHighSpeedMotor == 1 && s_arumpat[5].arumins[1].fHighSpeedMotor == 1, "rumk 5 keeps the small motor on");

    // the scheduler at the NTSC frame step: rumk 3 for 0.15 s (a guard struck by Murray)
    std::vector<std::pair<int, std::pair<int, int>>> aw;
    s_pawrite = &aw;
    const int vibrationSaved = g_vibrationSetting;
    const RUMBLE rumbleSaved = g_rumble;
    const CLOCK clockSaved = g_clock;
    const int frameSaved = g_frameJoy;
    g_clock.dt40 = DT_FRAME_NTSC;
    auto run = [&](int rumk, float dt, int cframe) {
        aw.clear();
        g_rumble = RUMBLE{0, 0, RUMS_Idle};
        g_frameJoy = 0;
        TriggerJoyRumbleRumk(rumk, dt, "selftest");
        for (g_frameJoy = 1; g_frameJoy <= cframe; ++g_frameJoy) UpdateRumble(&g_rumble);
    };
    auto str = [&]() {
        std::string s;
        for (auto& w : aw) s += std::to_string(w.first) + ":" + std::to_string(w.second.first) + "/" + std::to_string(w.second.second) + " ";
        return s;
    };
    g_vibrationSetting = 0;
    run(3, 0.15f, 30);
    check(aw.empty(), "no rumble before the title enables vibration (setting 0)");
    g_vibrationSetting = 3;
    run(3, 0.15f, 30);
    check(aw.empty(), "no rumble with the in-game option off");
    g_vibrationSetting = 2;
    run(3, 0.15f, 30);
    // frame 0: 255 (the trigger); 0.1 s later (frame 6) the off step; dtRumble 0.15 is spent after frame 9, so frame 10
    // stops (one write) and the four frames of dtRumins = dtReal * 4 write the motors off again (11..14), then idle
    const std::string s3 = str();
    std::printf("rumk 3 0.15 s: %s\n", s3.c_str());
    check(s3 == "0:0/255 6:0/0 10:0/0 11:0/0 12:0/0 13:0/0 14:0/0 ", "rumk 3 timing");
    check(g_rumble.rums == RUMS_Idle, "idle after the stop");
    // rumk 4 for 0.5 s: the ramp steps (0.01 s) advance one per frame, as the original's one step per UpdateRumble
    run(4, 0.5f, 40);
    const std::string s4 = str();
    std::printf("rumk 4 0.5 s: %s\n", s4.c_str());
    check(s4 == "0:0/210 6:0/190 7:0/170 8:0/150 9:0/130 10:0/110 11:0/0 26:0/210 31:0/0 32:0/0 33:0/0 34:0/0 35:0/0 ", "rumk 4 ramp timing");
    // a new trigger while one runs starts the new pattern over at its first step
    run(10, 2.0f, 5);
    TriggerJoyRumbleRumk(0, 0.05f, "selftest");
    check(aw.size() >= 2 && aw.back().second == std::make_pair(1, 0), "retrigger restarts at the first step");

    aw.clear();
    g_rumble = RUMBLE{0, 0, RUMS_Idle};
    g_frameJoy = 0;
    {
        RUMPAT pattern{2, {{0, 75, 0.05f}, {0, 0, 0.05f}}};
        TriggerJoyRumblePattern3(pattern, 0.25f);
        pattern.arumins[1].bLowSpeedMotor = 255;
    }
    for (g_frameJoy = 1; g_frameJoy <= 8; ++g_frameJoy) UpdateRumble(&g_rumble);
    check(str() == "0:0/75 3:0/0 6:0/75 ", "a vehicle pattern keeps its steps after the caller returns");

    s_pawrite = nullptr;
    g_vibrationSetting = vibrationSaved;
    g_rumble = rumbleSaved;
    g_clock = clockSaved;
    g_frameJoy = frameSaved;
    std::printf("rumble selftest: %d checks, %d failed\n", checks, failed);
    return failed ? 1 : 0;
}
