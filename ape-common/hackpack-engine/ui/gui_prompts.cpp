// The button glyphs as the active controller's icons. The game writes its prompts with the FontButtons pages' glyphs
// (U+1000..: $BUTTON_X = U+1008 ...; GUI/Strings_*.str); on a PS3 pad (or with "Original PlayStation Icons") those
// glyphs are drawn as they are; otherwise the glyph's box shows the icon of the last used device from the shared prompt
// atlases (platform/button_prompts.h: Xbox, Switch, Steam Deck / Controller, PS4 / PS5 ..., and the keyboard's key or
// mouse button bound to that PS3 button in Settings.ini), as in Sly 1 / 2 / 3.
#include <cstdio>
#include <cstdlib>

#include "../ape/core.h"
#include "button_prompts.h"
#include "controller_family.h"
#include "gui_widget.h"

namespace gui {
namespace {
// (BENTLEY_TOUCH_DEBUG=1: the touch controls' prompt targets and menu hits in the log)
bool touchDebug() {
    static const bool on = std::getenv("BENTLEY_TOUCH_DEBUG") != nullptr;
    return on;
}
}  // namespace

namespace {
using cane::input::Button;

// the glyph -> the pad button (positional, like our pads: Cross = south)
bool buttonFor(uint32_t ch, Button* b, int* binding) {
    struct M { uint32_t ch; Button b; int binding; };   // binding: system_settings.h order
    static const M map[] = {
        {0x1000, Button::Dpad, 0},     {0x1001, Button::DpadUp, 0},    {0x1002, Button::DpadDown, 1},
        {0x1003, Button::DpadLeft, 2}, {0x1004, Button::DpadRight, 3}, {0x1005, Button::North, 7},
        {0x1006, Button::West, 4},     {0x1007, Button::East, 5},      {0x1008, Button::South, 6},
        {0x1009, Button::LB, 10},      {0x100A, Button::LT, 12},       {0x100B, Button::RB, 11},
        {0x100C, Button::RT, 13},      {0x100D, Button::LS, -1},        {0x100E, Button::RS, -1},
        {0x100F, Button::Start, 8},    {0x1010, Button::Back, 9},      {0x1011, Button::Guide, -1},
        // the animated face buttons ($BUTTON_*_ANIM: a pressed-looking pair of frames on the PS3)
        {0x1200, Button::East, 5},     {0x1201, Button::West, 4},      {0x1202, Button::South, 6},
        {0x1203, Button::North, 7},
        {0x1204, Button::LB, 10}, {0x1205, Button::RB, 11}, {0x1304, Button::LS, -1},
    };
    for (const M& m : map)
        if (m.ch == ch) {
            *b = m.b, *binding = m.binding;
            return true;
        }
    return false;
}
} // namespace

void Prompt_Update() {}   // (the tracker is polled by ApeCore_Update with the pads)

namespace {
bool g_touch = false, g_recording = true;
int g_recorded = 0, g_droppedOff = 0;
std::vector<PromptHit> g_hits, g_lastHits;
}
void Prompt_SetTouch(bool on) { g_touch = on; }
bool Prompt_Touch() { return g_touch; }
void Prompt_SetRecording(bool on) { g_recording = on; }
const std::vector<PromptHit>& Prompt_Hits() { return g_lastHits; }

uint32_t Prompt_MouseButtons(uint32_t allowed) {
    const auto& m = ape::Mouse();
    if (!m.inside) return 0;
    if (m.rightClicked) return allowed & ape::Pad_Circle;
    if (!m.clicked) return 0;
    for (const auto& target : g_lastHits)
        if ((target.buttons & allowed) && m.x >= target.x0 && m.x <= target.x1 && m.y >= target.y0 && m.y <= target.y1)
            return target.buttons & allowed;
    return 0;
}
void Prompt_EndFrame() {
    if (touchDebug() && !g_hits.empty()) {
        static size_t last = 0;
        if (g_hits.size() != last) {
            last = g_hits.size();
            for (const PromptHit& h : g_hits) std::printf("prompt 0x%x %.0f,%.0f-%.0f,%.0f\n", h.buttons, h.x0, h.y0, h.x1, h.y1);
        }
    }
    g_lastHits.swap(g_hits);
    g_hits.clear();
}
void Prompt_RecordHit(const PromptHit& h) {   // (gui_widget.cpp drawLabel)
    if (!g_recording) ++g_droppedOff;
    if (g_recording && h.buttons) g_hits.push_back(h), ++g_recorded;
}
std::string Prompt_Debug() {
    char b[96];
    std::snprintf(b, sizeof b, "recorded %d dropped %d now %zu last %zu touch %d", g_recorded, g_droppedOff, g_hits.size(), g_lastHits.size(), int(g_touch));
    return b;
}
uint32_t Prompt_GlyphButtons(uint32_t ch) {
    using namespace ape;
    switch (ch) {
    case 0x1001: case 0x1404: return Pad_Up;
    case 0x1002: case 0x1405: return Pad_Down;
    case 0x1003: case 0x1407: return Pad_Left;
    case 0x1004: case 0x1406: return Pad_Right;
    case 0x1005: case 0x1203: return Pad_Triangle;
    case 0x1006: case 0x1201: return Pad_Square;
    case 0x1007: case 0x1200: return Pad_Circle;
    case 0x1008: case 0x1202: return Pad_Cross;
    case 0x1009: case 0x1204: return Pad_L1;
    case 0x100A: return Pad_L2;
    case 0x100B: case 0x1205: return Pad_R1;
    case 0x100C: return Pad_R2;
    case 0x100F: return Pad_Start;
    case 0x1010: return Pad_Select;
    default: return 0;
    }
}

bool Prompt_Icon(uint32_t ch, PromptIcon* out, bool mouseOrbit) {
    if (g_touch) return false;   // (touch play: the PS3's glyphs, as the on-screen controls are drawn)
    const ape::ApeCoreConfig& c = ape::Config();
    const cane::input::Family family = cane::input::promptFamily(c.promptStyle, c.alwaysOriginalPsPrompts);
    Button b;
    int binding;
    if (!buttonFor(ch, &b, &binding)) return false;
    if (family != cane::input::Family::Keyboard) {
        const bool remapped = b != Button::Dpad && binding >= 0 &&
            c.gamepadBindings[binding] != cane::settings::kDefaultGamepadBindings[binding];
        if (family == cane::input::Family::PlayStation && !remapped) return false;
        if (remapped) b = cane::input::fromGlfwBinding(c.gamepadBindings[binding]);
        if (b == Button::Count) return false;
    }
    cane::input::PromptAtlas& atlas = cane::input::promptAtlas();
    if (!atlas.upload()) return false;
    cane::input::IconUV uv;
    unsigned tex = 0;
    if (family == cane::input::Family::Keyboard) {
        if (b == Button::RS) uv = atlas.keyUV(cane::input::kMouseMoveKey);
        else if (b == Button::LS && mouseOrbit) uv = atlas.keyUV(cane::input::kMouseLeftKey);
        else if (binding >= 0) uv = atlas.keyUV(cane::input::promptKeyForBinding(c.keyboardBindings[binding]));
        tex = atlas.keyboardTexture();
    } else {
        uv = atlas.uv(family, b);
        tex = atlas.texture(family);
    }
    if (!uv.valid || !tex) return false;
    out->texture = Renderer().WrapGlTexture(tex);
    if (!out->texture) return false;
    // (the atlas UVs are for an unflipped upload with v0 at the cell's bottom: our quads put v0 at the top)
    out->u0 = uv.u0, out->u1 = uv.u1, out->v0 = uv.v1, out->v1 = uv.v0;
    out->aspect = 1.0f;
    return true;
}

} // namespace gui
