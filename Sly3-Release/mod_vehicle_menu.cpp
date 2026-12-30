#include "mod_vehicle_menu.h"

#if SLY3_EDITOR || defined(SLY_RUNTIME_BEHAVIOR)
#include "actioninput.h"
#include "clock.h"
#include "frontend.h"
#include "hud.h"
#include "joy.h"
#include "pcinput.h"
#include "po.h"
#include "porttext.h"
#include "promptglyph.h"
#include "screenrt.h"

#include "region.h"
#ifdef SLY_RUNTIME_BEHAVIOR
#include "runtime/behavior_bridge.h"
#endif
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <string>

namespace sly3
{
namespace
{
struct VehicleMenu
{
    std::string name;
#ifdef SLY_RUNTIME_BEHAVIOR
    std::vector<GarageOption> gallery;
    size_t focus{};
    bool stickLatched = false;
    std::vector<slyforge::ArenaCard> arenas;
    bool arenaTab{}, arenaOnly{};
    size_t arenaIndex{};
    unsigned arenaRow{};
#endif
    bool open = false;
    bool parked = false;
    unsigned selected = 0;
    bool chordLatched = false;
    int deferredTicks = 0;
    bool confirmPending = false;
    unsigned confirmedRow = 0;
    const LO* pendingPlayer = nullptr;
    uint16_t pendingStickButton = 0;
    float pendingUntil = 0;
};

VehicleMenu s_menu;
struct Layout {
    bool custom{};
    unsigned count{};
    ModVehicleMenuChoice actions[2]{ModVehicleMenuChoice::Spawn, ModVehicleMenuChoice::Despawn};
    std::string labels[2], title, prompt, notice;
    BTN button = BTN_Triangle;
    PCACTION action = PCA_Triangle;
    char glyph = 'T';
};
Layout layout;

unsigned RowCount() { return layout.custom ? layout.count : (s_menu.parked ? 2 : 1); }
bool Trace() { return layout.custom && std::getenv("SLY3_VEHICLE_SPAWN_TRACE"); }

void CloseMenu()
{
    if (s_menu.open && Trace()) std::printf("guest menu: closed\n");
    s_menu.open = false;
#ifdef SLY_RUNTIME_BEHAVIOR
    s_menu.arenaTab = s_menu.arenaOnly = false;
    s_menu.arenas.clear();
#endif
    s_menu.selected = 0;
    s_menu.deferredTicks = 0;
    s_menu.confirmPending = false;
}
constexpr uint16_t kOpenMenu = BTN_L3 | BTN_R3;
constexpr float kChordWindow = .09f;
constexpr float kDepth = 16750000.0f;

void Consume(uint32_t buttons, const LO* player)
{
    SetJoyPs2BtnHandled(&g_joyps2, buttons);
    if (auto* pad = PpadctlOfSo3(player)) ForgetPadctlPresses(pad, buttons);
}

bool Take(uint16_t button, const LO* player)
{
    const uint32_t buttons = GrfbtnTakePressed(GrfbtnPs2FromLibpad(button));
    if (!buttons) return false;
    Consume(buttons, player);
    g_joy.grfbtnPressed &= ~button;
    return true;
}

void HoldStickPress(uint16_t button, const LO* player)
{
    const auto legacy = GrfbtnPs2FromLibpad(button);
    GrfbtnTakePressed(legacy);
    Consume(legacy, player);
}

void ReplayStickPress(uint16_t button, const LO* player)
{
    const auto legacy = GrfbtnPs2FromLibpad(button);
    // Replay a solo tap even if it was released during the chord window.
    g_joyps2.grfbtnHandled &= ~legacy;
    g_joyps2.grfbtn |= legacy;
    g_joyps2.grfbtnPressed |= legacy;
    g_joy.grfbtnPressed |= button;
    sly2actions::ReplayButtonPress(button == BTN_L3 ? PCA_L3 : PCA_R3, player);
}

bool TakeMenuChord(const LO* player)
{
    const uint16_t held = g_joy.grfbtn & kOpenMenu;
    const uint16_t pressed = g_joy.grfbtnPressed & kOpenMenu;
    if (s_menu.pendingPlayer != player) s_menu.pendingStickButton = 0;
    if (s_menu.chordLatched)
    {
        s_menu.chordLatched = (held & BTN_R3) != 0;
        if (held) HoldStickPress(held, player);
        return false;
    }

    const auto pending = s_menu.pendingStickButton;
    const bool waiting = pending && g_clock.t <= s_menu.pendingUntil;
    // L3 is a held modifier. The grace window only gates pressing R3 first,
    // so a user can hold Tab as long as needed before right-clicking.
    const bool trigger = (pressed & BTN_R3) || (waiting && pending == BTN_R3 && (pressed & BTN_L3));
    if (held == kOpenMenu && trigger)
    {
        HoldStickPress(kOpenMenu, player);
        s_menu.pendingStickButton = 0;
        s_menu.chordLatched = true;
        return true;
    }
    if (pending)
    {
        if (waiting && (held & pending)) return false;
        s_menu.pendingStickButton = 0;
        if (!s_menu.open) ReplayStickPress(pending, player);
    }
    if (pressed)
    {
        HoldStickPress(pressed, player);
        s_menu.pendingPlayer = player;
        s_menu.pendingStickButton = pressed;
        s_menu.pendingUntil = g_clock.t + kChordWindow;
    }
    return false;
}

// Modal ownership lasts one simulation tick. Keep raw held bits intact
// for edge detection on the next tick, and never lock the global pad.
void CaptureInput(const LO* player, bool keepCamera = false)
{
    g_joy.xLeft = g_joy.yLeft = 0;
    auto& pad = g_joyps2;
    pad.x = pad.y = pad.uDeflect = 0;
    pad.dx = pad.dy = 0;
    pad.fStickMoved = 0;
    if (!keepCamera)
    {
        g_joy.xRight = g_joy.yRight = 0;
        pad.x2 = pad.y2 = pad.uDeflect2 = 0;
        pad.dx2 = pad.dy2 = 0;
        pad.fStickMoved2 = 0;
    }
    const auto held = g_joy.grfbtn & ~(BTN_Start | BTN_Select);
    if (held) Consume(GrfbtnPs2FromLibpad(held), player);
    g_joy.grfbtnPressed &= ~held;
}

float Fit(const FONTBRX& font, const std::string& text, float size, float available)
{
    float width = 0;
    for (size_t i = 0, bytes = 1; i < text.size(); i += bytes)
        width += font.DxFromCh(ChDecode(text, i, &bytes)) * size / 51.2f;
    return width > available ? available / width : 1.f;
}

void Row(const FONTBRX& font, const std::string& text, float y, float size, glm::vec4 color, const FONTBRX* icons = nullptr)
{
    g_hud.DrawTextBox(font, icons, text, -129.0f, (y - 224.0f) * 1.1f, size,
        icons ? 1.f : Fit(font, text, size, 251), 1, 0, 0, 0, 0, color, glm::vec4(1), glm::vec4(0), kDepth + 100, false);
}

void Rect(float x0, float y0, float x1, float y1, glm::vec4 rgba, float depthOffset = 0)
{
    g_hud.FillScreenRect(x0, y0, x1, y1, rgba, (kDepth + depthOffset) / 16777216.0f);
}
}

#ifdef SLY_RUNTIME_BEHAVIOR
void CaptureRecoveringDriverInput(const LO* player) { CaptureInput(player, true); }

// Keep the modal input owner across a short scheduling gap. Never
// execute a pending choice until a fresh, matching policy is available.
void DeferGuestMenu(const LO* player)
{
    const bool chord = TakeMenuChord(player);
    const bool back = Take(BTN_Circle, player);
    const bool confirm = Take(BTN_Cross, player);
    CaptureInput(player);
    if (!s_menu.open || !layout.custom || back || chord || ++s_menu.deferredTicks > 3)
    {
        ResetModVehicleMenu();
        return;
    }
    if (confirm && !s_menu.arenaTab && !s_menu.confirmPending) {
        s_menu.confirmPending = true;
        s_menu.confirmedRow = s_menu.selected;
    }
    if (Trace()) std::printf("guest menu: waiting for policy tick=%d confirm=%d\n",
                             s_menu.deferredTicks, int(s_menu.confirmPending));
}

void ApplyGuestMenu(const slyforge::behavior::MenuResult& menu)
{
    using namespace slyforge::behavior;
    layout = {};
    layout.custom = true;
    layout.count = menu.count;
    layout.title = StrToGameText(menu.title);
    layout.prompt = StrToGameText(menu.prompt);
    layout.notice = StrToGameText(menu.notice);
    for (unsigned i = 0; i < menu.count; ++i) {
        layout.labels[i] = StrToGameText(menu.rows[i].label);
        if (menu.rows[i].action == Remove) layout.actions[i] = ModVehicleMenuChoice::Despawn;
        else layout.actions[i] = ModVehicleMenuChoice::Spawn;
    }
    if (menu.doorButton == InteractSquare) {
        layout.button = BTN_Square; layout.action = PCA_Square; layout.glyph = 'S';
    } else if (menu.doorButton == InteractCircle) {
        layout.button = BTN_Circle; layout.action = PCA_Circle; layout.glyph = 'O';
    }
}

std::string_view FocusedGuestVehicle()
{
    if (s_menu.focus >= s_menu.gallery.size()) return {};
    return s_menu.gallery[s_menu.focus].card.key;
}

namespace {
std::string_view Category(size_t i) { return s_menu.gallery[i].card.profile.category; }
std::string CardTitle(const GarageOption& item)
{
    if (item.card.profile.count) return item.card.profile.name;
    return item.displayName.empty() ? item.card.key : item.displayName;
}

void FocusVehicle(size_t index, bool moved)
{
    const auto& choice = s_menu.gallery[index];
    s_menu.focus = index;
    s_menu.name = CardTitle(choice);
    if (choice.custom) ApplyGuestMenu(choice.policy);
    else layout = {};
    if (!moved) return;
    s_menu.selected = 0;
    s_menu.confirmPending = false;
    if (std::getenv("SLY3_VEHICLE_SPAWN_TRACE"))
        std::printf("guest garage: focus id=%s index=%zu total=%zu\n",
                    choice.card.key.c_str(), index + 1, s_menu.gallery.size());
}

size_t FirstInCategory(size_t i)
{
    while (i && Category(i-1) == Category(i)) --i;
    return i;
}

size_t EndOfCategory(size_t i)
{
    while (++i < s_menu.gallery.size() && Category(i-1) == Category(i)) {}
    return i;
}

bool NavigateGarage(const LO* player, bool& up, bool& down)
{
    if (s_menu.gallery.empty() && s_menu.arenas.empty()) return false;
    int tab = int(Take(BTN_R1, player)) - int(Take(BTN_L1, player));
    int move = int(Take(BTN_Right, player)) - int(Take(BTN_Left, player));
    const auto x = g_joy.xLeft, y = g_joy.yLeft;
    const auto tilt = std::max(std::abs(x), std::abs(y));
    if (tilt < .35f) s_menu.stickLatched = false;
    if (!s_menu.stickLatched && tilt > .65f) {
        s_menu.stickLatched = true;
        if (std::abs(x) > std::abs(y)) move = x > 0 ? 1 : -1;
        else { up = y > 0; down = !up; }
    }
    const size_t count = s_menu.gallery.size(), i = s_menu.focus;
    // The Arena is a category, never a fake vehicle. Keep the parked owner,
    // removal state and vehicle selection independent of the two arena rows.
    if (s_menu.arenaTab) {
        if (tab && !s_menu.arenaOnly) {
            s_menu.arenaTab = false;
            if (count) FocusVehicle(tab < 0 ? FirstInCategory(count-1) : 0, true);
            return true;
        }
        const auto n = s_menu.arenas.size();
        if (move && n > 1) {
            s_menu.arenaIndex = (s_menu.arenaIndex + (move < 0 ? n-1 : 1)) % n;
            s_menu.arenaRow = 0;
            return true;
        }
        if (up != down) { s_menu.arenaRow ^= 1; return true; }
        return false;
    }
    if (tab && !s_menu.arenas.empty() &&
        (!count || (tab < 0 ? FirstInCategory(i) == 0 : EndOfCategory(i) == count))) {
        s_menu.arenaTab = true;
        s_menu.arenaRow = 0;
        s_menu.confirmPending = false;
        if (std::getenv("SLY3_UI_TRACE")) std::printf("guest arena: tab\n");
        return true;
    }
    if (!count) return false;
    const size_t first = FirstInCategory(i), end = EndOfCategory(i);
    size_t next = i;
    if (tab && end - first < count)
        next = tab < 0 ? FirstInCategory(first ? first-1 : count-1) : end % count;
    else if (move)
        next = move < 0 ? (i == first ? end-1 : i-1) : (i+1 == end ? first : i+1);
    if (next == i) return false;
    FocusVehicle(next, true);
    return true;
}

bool AnotherIsParked()
{
    return s_menu.parked && !s_menu.gallery.empty() && !s_menu.gallery[s_menu.focus].parked;
}
}

bool ApplyGuestGarage(std::vector<GarageOption> options, std::string_view owner, bool parked, const LO* player)
{
    const auto target = s_menu.open ? FocusedGuestVehicle() : owner;
    size_t focus = 0;
    bool found = false, hasOwner = false;
    for (size_t i = 0; i < options.size(); ++i) {
        if (options[i].card.key == target) { focus = i; found = true; }
        if (options[i].card.key == owner) hasOwner = true;
    }
    // Never redirect a pending click into another vehicle or an action
    // introduced by a reload. Only the parked owner can authorize Remove.
    const bool changed = s_menu.open && found && (options[focus].custom != layout.custom ||
        (layout.custom && (options[focus].policy.count != layout.count ||
        (options[focus].policy.rows[s_menu.selected].action == slyforge::behavior::Remove) !=
        (layout.actions[s_menu.selected] == ModVehicleMenuChoice::Despawn))));
    if (options.empty() || (parked && !hasOwner) || (s_menu.open && (!found || changed || parked != s_menu.parked))) {
        CaptureInput(player);
        ResetModVehicleMenu();
        return false;
    }
    s_menu.gallery = std::move(options);
    FocusVehicle(focus, false);
    return true;
}
#endif

static ModVehicleMenuChoice UpdateGarage(std::string_view displayName, bool parked, const LO* player, bool standalone)
{
    // The guest can withdraw all rows while retaining its chord. Do not
    // release that same press into the stock binocular action.
    const bool chord = TakeMenuChord(player);
    if (!standalone && layout.custom && !layout.count) return ModVehicleMenuChoice::None;
    if (chord)
    {
        if (s_menu.open) CloseMenu();
        else
        {
            s_menu.name = displayName;
            s_menu.open = true;
            s_menu.parked = parked;
            s_menu.selected = 0;
#ifdef SLY_RUNTIME_BEHAVIOR
            s_menu.arenas = slyforge::ModLoader::arenaGallery();
            s_menu.arenaOnly = s_menu.arenaTab = standalone;
            s_menu.arenaIndex = s_menu.arenaRow = 0;
            if (standalone && s_menu.arenas.empty()) { CloseMenu(); return ModVehicleMenuChoice::None; }
            s_menu.stickLatched = std::max(std::abs(g_joy.xLeft), std::abs(g_joy.yLeft)) > .35f;
            if (!s_menu.gallery.empty()) FocusVehicle(s_menu.focus, true);
#endif
            if (Trace()) std::printf("guest menu: opened rows=%u\n", RowCount());
        }
        CaptureInput(player);
        return ModVehicleMenuChoice::None;
    }
    if (!s_menu.open) return ModVehicleMenuChoice::None;
    const bool queued = s_menu.confirmPending && s_menu.selected == s_menu.confirmedRow && s_menu.parked == parked;
    s_menu.confirmPending = false;
    s_menu.deferredTicks = 0;
    s_menu.parked = parked;
    if (s_menu.selected >= RowCount()) s_menu.selected = 0;
    bool up = Take(BTN_Up, player);
    bool down = Take(BTN_Down, player);
    bool moved = false;
#ifdef SLY_RUNTIME_BEHAVIOR
    if (!queued) moved = NavigateGarage(player, up, down);
#endif
    if (!queued && !moved && RowCount() == 2 && (up != down)) s_menu.selected ^= 1;
    const bool back = Take(BTN_Circle, player);
    const bool confirm = Take(BTN_Cross, player) || queued;
    CaptureInput(player);
    if (!back && (!confirm || moved)) return ModVehicleMenuChoice::None;
#ifdef SLY_RUNTIME_BEHAVIOR
    if (s_menu.arenaTab) {
        if (!back && s_menu.arenaIndex < s_menu.arenas.size())
            slyforge::ModLoader::openArena(s_menu.arenas[s_menu.arenaIndex].id, s_menu.arenaRow == 1);
        CloseMenu();
        return ModVehicleMenuChoice::None;
    }
    if (!back && AnotherIsParked()) {
        // Bring the owner back into view. A separate confirmation is
        // required to remove it, using that owner's fresh row order.
        for (size_t i = 0; i < s_menu.gallery.size(); ++i) if (s_menu.gallery[i].parked) {
            FocusVehicle(i, true);
            for (unsigned j = 0; j < RowCount(); ++j)
                if (layout.actions[j] == ModVehicleMenuChoice::Despawn) s_menu.selected = j;
            break;
        }
        return ModVehicleMenuChoice::None;
    }
#endif
    const auto choice = back ? ModVehicleMenuChoice::None : layout.actions[s_menu.selected];
    if (!back && Trace()) std::printf("guest menu: selected %s\n",
        choice == ModVehicleMenuChoice::Despawn ? "remove" : "place");
    CloseMenu();
    return choice;
}

ModVehicleMenuChoice UpdateModVehicleMenu(std::string_view displayName, bool parked, const LO* player)
{
    return UpdateGarage(displayName, parked, player, false);
}

#ifdef SLY_RUNTIME_BEHAVIOR
void UpdateStandaloneArenaMenu(const LO* player)
{
    if (!s_menu.open && !s_menu.pendingStickButton && !s_menu.chordLatched &&
        !(g_joy.grfbtnPressed & kOpenMenu)) return;
    if (!s_menu.open && slyforge::ModLoader::arenaGallery().empty()) return;
    UpdateGarage({}, false, player, true);
}
#endif

bool FModVehicleMenuOpen() { return s_menu.open; }

#ifdef SLY_RUNTIME_BEHAVIOR
#include "vehicle_garage_view.inc"
#endif

void DrawModVehicleMenu()
{
    if (!s_menu.open) return;
    const auto* font = PfontHud();
    if (!font) return;
#ifdef SLY_RUNTIME_BEHAVIOR
    if (s_menu.arenaTab || !s_menu.gallery.empty()) { DrawGarage(*font); return; }
#endif
    const float lower = RowCount() == 2 ? 278.0f : 252.0f;
    Rect(180, 122, 460, lower, glm::vec4(18, 19, 32, 235));
    Rect(180, 122, 460, 151, glm::vec4(56, 38, 89, 245), 32);
    const auto text = glm::vec4(231, 217, 255, 0);
    const auto accent = glm::vec4(246, 209, 113, 0);
    Row(*font, layout.title.empty() ? StrPort(PTX_Vehicles) : layout.title, 128, 19, accent);
    Row(*font, StrToGameText(s_menu.name), 162, 20, text);
#ifdef SLY_RUNTIME_BEHAVIOR
    if (!s_menu.arenas.empty()) {
        GarageButton(*font, PfontHudIcons(), 'R', 413, 97, 45);
        GarageLabel(*font, "Arena", 366, 98, 16, 54, accent);
    }
#endif
    for (unsigned i = 0; i < RowCount(); ++i)
    {
        const auto fallback = layout.actions[i] == ModVehicleMenuChoice::Despawn ?
            PTX_VehicleRemove : s_menu.parked ? PTX_VehicleMove : PTX_VehicleSpawn;
        const float y = 190.f + 26 * i;
        if (s_menu.selected == i) Rect(187, y, 453, y + 25, glm::vec4(84, 55, 137, 240), 32);
        Row(*font, layout.labels[i].empty() ? StrPort(fallback) : layout.labels[i], y + 4, 16, text);
    }
    if (const auto* icons = PfontHudIcons())
        Row(*font, "&2X&. " + StrPort(PTX_VehicleChoose) + "     &2O&. " + StrPort(PTX_VehicleBack),
            lower - 22, 13, glm::vec4(187, 173, 211, 0), icons);
}

bool FModVehicleDoorPressed() { return (g_joy.grfbtnPressed & layout.button) != 0; }

bool FTakeModVehicleDoorPress(const LO* player)
{
    if (!Take(layout.button, player)) return false;
    CloseMenu();
    return true;
}

void DrawModVehicleDoorPrompt(const LO* player, bool driving)
{
    const auto* font = PfontHud();
    const auto* icons = PfontHudIcons();
    if (!font || !icons) return;

    const auto key = sly2actions::Binding(layout.action, false, player);
    const auto pad = sly2actions::Binding(layout.action, true, player);
    const PROMPTKEYGLYPH binding(layout.glyph, key, pad);
    const auto activeBinding = PromptFamily() == cane::input::Family::Keyboard ? key : pad;
    const auto icon = activeBinding < 0 ? "[" + StrPort(PTX_KeyUnbound) + "]" : std::string("&2") + layout.glyph + "&.";
    const auto label = layout.prompt.empty() ? StrPort(driving ? PTX_VehicleExit : PTX_VehicleEnter) : layout.prompt;
    const auto hint = icon + " " + label;
    Rect(228, 351, 412, 379, glm::vec4(18, 19, 32, 185));
    g_hud.DrawTextBox(*font, icons, hint, 0, (357.0f - 224.0f) * 1.1f, 16,
        Fit(*font, label, 16, activeBinding < 0 ? 80 : 135), 1, 0, 0, 1, 0, glm::vec4(231, 217, 255, 0), glm::vec4(1), glm::vec4(0), kDepth + 100, false);
}

void DrawModVehicleParkingFailure()
{
    const auto* font = PfontHud();
    if (!font) return;
    Rect(144, 351, 496, 379, glm::vec4(18, 19, 32, 215));
    const auto label = layout.notice.empty() ? StrPort(PTX_VehicleNoParking) : layout.notice;
    g_hud.DrawTextBox(*font, nullptr, label, 0, (357.0f - 224.0f) * 1.1f, 16,
        Fit(*font, label, 16, 334), 1, 0, 0, 1, 0, glm::vec4(231, 217, 255, 0), glm::vec4(1), glm::vec4(0), kDepth + 100, false);
}

void ResetModVehicleMenu() { CloseMenu(); s_menu = {}; layout = {}; }
}
#else
namespace sly3
{
ModVehicleMenuChoice UpdateModVehicleMenu(std::string_view, bool, const LO*) { return ModVehicleMenuChoice::None; }
bool FModVehicleMenuOpen() { return false; }
void DrawModVehicleMenu() {}
void ResetModVehicleMenu() {}
bool FModVehicleDoorPressed() { return false; }
bool FTakeModVehicleDoorPress(const LO*) { return false; }
void DrawModVehicleDoorPrompt(const LO*, bool) {}
void DrawModVehicleParkingFailure() {}
}
#endif
