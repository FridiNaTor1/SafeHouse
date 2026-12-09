// See debugmenu_core.h. The Hackpack's debug menu (ape-common/hackpack-engine/game/debugmenu.cpp, hp-qoldebug) with its
// game-independent half moved here for Sly 4: the look, the keys and the behaviour are unchanged.
#include "debugmenu_core.h"

#include "gui/gui_render.h"
#include "gui/gui_widget.h"

#include "controller_family.h"
#include "debug_freeze.h"
#include "platform.h"

#include <GLFW/glfw3.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>

namespace ape::debugmenu {

Item* Rows::item(const std::string& label, std::function<void()> pfn, const std::string& value, bool fSave) {
    Item it;
    it.label = label, it.value = value, it.fSave = fSave, it.pfn = std::move(pfn);
    items.push_back(std::move(it));
    return &items.back();
}

Item* Rows::dim(const std::string& label, const std::string& value) {
    Item* it = item(label, nullptr, value);
    it->fDim = true;
    return it;
}

bool Game::LastWasGamepad() { return cane::input::tracker().lastWasGamepad(); }

namespace {

using cane::debugmenu::strOnOff;

struct State {
    bool on = false;
    bool everOn = false;   // (ShadowNet: sticky for the process)
    Setup setup;
    cane::debugmenu::Menu menu;
    std::vector<std::function<void()>> deferred;
    // input (pad 1 as read: the keyboard's bindings and the menu keys are in it), before the filter
    PadState raw;
    uint32_t rawPrev = 0, rawPressed = 0, menuPrev = 0;
    MouseState mouse;
    bool f10Prev = false, f11Prev = false, f1Prev = false, f8Prev = false;
    double mxPrev = -1, myPrev = -1;
    // tools
    bool hudHidden = false, perf = false, readout = false;
    DebugCamera camera;
    DebugTime time;
    cane::debugmenu::Note note;
    // the readout
    double fps = 0, frameMs = 0, tPrev = 0;
    // (the layout of the panel drawn last: the mouse's rows)
    float x0 = 0, x1 = 0, yFirst = 0, rowH = 0;
    int crow = 0;
    // test aids: <PREFIX>_DEBUG_OPEN / _WARP / _CHEATS
    int openFrame = -1;
    std::vector<int> openRows;
    std::vector<std::pair<int, std::string>> warps;
    std::string cheats;
    int cheatsFrame = -1;
    bool paused = false;
};
State S;

Game* game() { return S.setup.game; }
int frameNow() { return S.setup.frame ? S.setup.frame() : 0; }
double clockNow() { return S.setup.clock ? S.setup.clock() : 0.0; }
std::string worldName() { return game() ? game()->WorldName() : std::string(); }

std::string env(const char* suffix) {
    const std::string name = S.setup.envPrefix + suffix;
    const char* v = std::getenv(name.c_str());
    return v ? v : "";
}

void applyCheats(const std::string& s) {
    auto has = [&](const char* n) { return s.find(n) != std::string::npos; };
    if (game()) game()->ApplyCheats(s);
    S.perf = has("perf"), S.readout = has("readout"), S.hudHidden = has("hud");
    if (has("freecam")) SetFreeCam(true);
    if (has("frozen")) SetTimeFrozen(true);
    if (has("follow")) SetFreeze(Freeze::Follow);
    else if (has("fixed")) SetFreeze(Freeze::Fixed);
    if (const size_t at = s.find("speed="); at != std::string::npos) SetSpeed(float(std::atof(s.c_str() + at + 6)));
}

// ---------------------------------------------------------------- the pages
void pageRows(const Page& page, Rows& rows, std::string* title) {
    switch (page.kind) {
    case PK_Speed: {
        *title = "Speed (game time scale)";
        rows.item(std::string("Freeze Time (") + cane::debugmenu::kKeyFreezeTime + ")", [] {
            SetTimeFrozen(!S.time.Frozen());
            if (S.time.Frozen()) Close();
        }, strOnOff(S.time.Frozen()));
        for (float r : cane::debugmenu::kSpeedStops) {
            const std::string str = cane::debugmenu::strSpeed(r);
            rows.item(str, [r, str] { SetSpeed(r); Status("speed " + str); S.menu.apage.pop_back(); },
                      r == S.time.Speed() ? "(current)" : r == 1.0f ? "(normal)" : "");
        }
        rows.dim("Keys", std::string(cane::debugmenu::kKeyFaster) + " faster, " + cane::debugmenu::kKeySlower + " slower");
        return;
    }
    case PK_FreeCam: {
        *title = "Free Camera";
        rows.item(std::string("Free Camera (") + cane::debugmenu::kKeyFreeCam + ")", [] {
            SetFreeCam(!S.camera.IsFree());
            if (S.camera.IsFree()) Close();
        }, strOnOff(S.camera.IsFree()) + "  (W A S D, Q E, right mouse; pad: sticks, R2 / L2, Select)");
        Item* pit = rows.item(std::string("Freeze Camera (") + cane::debugmenu::kKeyFreezeCam + ")", [] {
            SetFreeze(cane::debugmenu::freezeNext(S.camera.FreezeMode()));
            if (S.camera.FreezeMode() != Freeze::Off) Close();
        }, std::string("<  ") + cane::debugmenu::freezeName(S.camera.FreezeMode()) + "  >");
        pit->pfnAdjust = [](int dir) {
            const Freeze next = cane::debugmenu::freezeNext(S.camera.FreezeMode());
            SetFreeze(dir > 0 ? next : cane::debugmenu::freezeNext(next));
        };
        rows.dim("  Fixed: the view stays. Follow: it turns to the player");
        rows.dim("  You keep the controls; a new level turns it off");
        return;
    }
    case PK_Display:
        *title = "Display";
        rows.item("Hide HUD (F11)", [] { S.hudHidden = !S.hudHidden; }, strOnOff(S.hudHidden));
        rows.item("Perf Display (FPS, Frame Time)", [] { S.perf = !S.perf; }, strOnOff(S.perf));
        rows.item("Position / Level Readout", [] { S.readout = !S.readout; }, strOnOff(S.readout));
        return;
    case PK_Render: {
        *title = "Render (developers)";
        agl::DebugFlags& d = agl::Debug();
        rows.item("LOD 0 Only", [] { agl::Debug().lod0 = !agl::Debug().lod0; }, strOnOff(d.lod0));
        rows.item("PVS Culling Off", [] { agl::Debug().pvsOff = !agl::Debug().pvsOff; }, strOnOff(d.pvsOff));
        rows.item("Back-Face Culling Off", [] { agl::Debug().faceCullOff = !agl::Debug().faceCullOff; }, strOnOff(d.faceCullOff));
        rows.item("Additive Mask Off", [] { agl::Debug().maskOff = !agl::Debug().maskOff; }, strOnOff(d.maskOff));
        if (game()) game()->RenderRows(rows);
        rows.item("Draw Dump (next frame)", [] {
            const std::string dir = (S.setup.userDir.empty() ? std::string(".") : S.setup.userDir) + "/debug";
            std::error_code ec;
            std::filesystem::create_directories(cane::path(dir), ec);
            const std::string file = dir + "/draws_" + std::to_string(frameNow()) + ".json";
            agl::RequestDrawDump(file);
            Status("draw dump: " + file);
        }, "<user-dir>/debug/");
        if (!S.setup.renderEnvHint.empty()) rows.dim("  " + S.setup.renderEnvHint);
        return;
    }
    default:
        if (game()) game()->PageRows(page, rows, title);
        return;
    }
}

std::vector<Item> items(const Page& page, std::string* title) {
    Rows rows;
    pageRows(page, rows, title);
    return std::move(rows.items);
}

// ---------------------------------------------------------------- the free camera
void stepFreeCam(float dt) {
    if (!S.camera.FreePose()) return;
    // Select leaves (R1 + Select opens the menu instead)
    if ((S.rawPressed & Pad_Select) && !(S.raw.buttons & Pad_R1)) {
        SetFreeCam(false);
        S.menu.grfMaskRelease |= S.raw.buttons;
        return;
    }
    DebugCameraInput input;
    input.pad = S.raw;
    input.rise = Key(GLFW_KEY_E);
    input.descend = Key(GLFW_KEY_Q);
    input.faster = Key(GLFW_KEY_LEFT_SHIFT);
    input.slower = Key(GLFW_KEY_LEFT_CONTROL);
    if (GLFWwindow* w = S.setup.window ? S.setup.window() : nullptr) {
        auto& mouse = input.mouse.emplace();
        glfwGetCursorPos(w, &mouse.x, &mouse.y);
        mouse.look = glfwGetMouseButton(w, GLFW_MOUSE_BUTTON_RIGHT) == GLFW_PRESS;
    }
    S.camera.Move(input, dt);
}

// ---------------------------------------------------------------- the menu's frame
void updateMenu(float dt) {
    if (!S.menu.fOpen || S.menu.apage.empty()) return;
    const uint32_t pressed = S.raw.buttons & ~S.menuPrev;
    S.menuPrev = S.raw.buttons;
    Page& page = S.menu.apage.back();
    std::string title;
    std::vector<Item> rows = items(page, &title);
    if (rows.empty()) {
        if (pressed & (Pad_Circle | Pad_Triangle | Pad_Start)) {
            S.menu.apage.pop_back();
            if (S.menu.apage.empty()) Close();
        }
        return;
    }
    auto ax = [](uint8_t v) { return (float(v) - 128.0f) / 127.0f; };
    const float sy = ax(S.raw.ly), sx = ax(S.raw.lx);
    cane::debugmenu::NavInput in;
    in.dirUpDown = (S.raw.buttons & Pad_Up) || sy < -0.5f ? -1 : (S.raw.buttons & Pad_Down) || sy > 0.5f ? 1 : 0;
    in.dirLeftRight = (S.raw.buttons & Pad_Right) || sx > 0.5f ? 1 : (S.raw.buttons & Pad_Left) || sx < -0.5f ? -1 : 0;
    in.fRightPressed = (pressed & Pad_Right) != 0;
    in.fLeftPressed = (pressed & Pad_Left) != 0;
    in.fSelect = (pressed & Pad_Cross) != 0;
    in.fBack = (pressed & (Pad_Circle | Pad_Triangle | Pad_Start)) != 0;
    // the mouse: the row under it once it moves; a left click selects that row, a right click goes back
    const MouseState& m = S.mouse;
    if (m.x >= 0 && S.crow > 0) {
        const bool over = m.x >= S.x0 && m.x < S.x1 && m.y >= S.yFirst && m.y < S.yFirst + S.rowH * float(S.crow);
        if (over && (m.x != S.mxPrev || m.y != S.myPrev) && S.mxPrev >= 0) in.irowMouse = page.itop + int((m.y - S.yFirst) / S.rowH);
        if (over && m.clicked) in.irowMouse = page.itop + int((m.y - S.yFirst) / S.rowH), in.fSelect = true;
        S.mxPrev = m.x, S.myPrev = m.y;
    }
    if (m.rightClicked) in.fBack = true;
    // (the Square binding is the left mouse button by default: a click is not also Cross)
    S.menu.navigate(rows, in, dt, S.raw.buttons);
}

// ---------------------------------------------------------------- drawing (the GUI space, 1280 x 720 + the window's sides)
struct Text {
    std::unique_ptr<gui::Widget> root;
    gui::Widget* label = nullptr;
};
Text g_text;
gui::Font* g_font = nullptr;
gui::Font* font() {
    if (!g_font)
        for (const std::string& n : S.setup.fonts)
            if ((g_font = gui::Font_Find(n))) break;
    return g_font;
}
bool textReady() {
    if (!font()) return false;
    if (!g_text.root) {
        g_text.root = std::make_unique<gui::Widget>();
        g_text.root->name = "DebugMenu";
        auto w = std::make_unique<gui::Widget>();
        w->kind = gui::WidgetKind::Label;
        w->align = gui::detail_ParseAlign("TL");
        w->anchor = gui::detail_ParseAlign("TL");
        w->leading = 0.5f;
        w->parent = g_text.root.get();
        g_text.label = w.get();
        g_text.root->children.push_back(std::move(w));
    }
    g_text.label->font = font();
    return true;
}
float textScale(float size) { return size / float(std::max(1, font()->LineHeight())); }
float textWidth(const std::string& s, float size) {
    if (!textReady() || s.empty()) return 0;
    gui::Widget& w = *g_text.label;
    w.string = s;
    w.scale[0] = w.scale[1] = textScale(size);
    float wd = 0, ht = 0;
    gui::Label_Measure(w, &wd, &ht);
    return wd * w.scale[0];
}
void drawText(const std::string& s, float x, float y, float size, const uint8_t c[4]) {
    if (!textReady() || s.empty()) return;
    gui::Widget& w = *g_text.label;
    w.SetString(s);
    w.position[0] = x, w.position[1] = y;
    w.scale[0] = w.scale[1] = textScale(size);
    std::memcpy(w.color, c, 4);
    gui::Gui_Draw(g_text.root.get());
}
void rect(float x0, float y0, float x1, float y1, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    const uint8_t c[4] = {r, g, b, a};
    gui::DrawRect(0, x0, y0, x1, y1, c);
}

// the colours (Sly 2's, from the prototype: a grey title, green rows, the selected one light green; "[save]" orange)
const uint8_t kTitle[4] = {200, 200, 200, 255}, kItem[4] = {40, 150, 40, 255}, kSel[4] = {170, 255, 170, 255},
              kDim[4] = {84, 100, 84, 255}, kValue[4] = {130, 150, 130, 255}, kSave[4] = {255, 150, 40, 255},
              kHint[4] = {170, 170, 170, 255}, kNote[4] = {255, 255, 255, 255}, kTime[4] = {240, 220, 120, 255};

void drawPerf(float sx1, float sy1) {
    std::vector<std::string> lines;
    char b[256];
    if (S.perf) {
        std::snprintf(b, sizeof b, "%.0f FPS  %.2f ms", S.fps, S.frameMs);
        lines.push_back(b);
    }
    if (S.readout && game()) {
        game()->ReadoutLines(lines);
        agl::Mat4 c;
        if (game()->CameraWorld(&c)) {
            const auto* pose = S.camera.FreePose();
            std::snprintf(b, sizeof b, "camera %.2f %.2f %.2f%s%s", pose ? pose->pos[0] : c.at(0, 3), pose ? pose->pos[1] : c.at(1, 3),
                          pose ? pose->pos[2] : c.at(2, 3), pose ? "   (free camera)" :
                          S.camera.FreezeMode() != Freeze::Off ? "   (game camera; frozen view)" : "", game()->CameraSuffix().c_str());
            lines.push_back(b);
        }
    }
    if (lines.empty()) return;
    const float size = 20.0f, dy = 24.0f;
    float w = 0;
    for (const std::string& l : lines) w = std::max(w, textWidth(l, size));
    const float x = sx1 - 16.0f - w, y = sy1 - 16.0f - dy * float(lines.size());
    rect(x - 10, y - 6, sx1 - 8, sy1 - 10, 0, 0, 0, 150);
    for (size_t i = 0; i < lines.size(); ++i) drawText(lines[i], x, y + dy * float(i), size, kValue);
}

void drawNotes(float sx0, float sx1, float sy1) {
    if (S.note.shown() && !S.menu.fOpen) {
        const float size = 26.0f, w = textWidth(S.note.text, size), a = S.note.alpha();
        const float x = (sx0 + sx1) * 0.5f - w * 0.5f, y = 150.0f;
        rect(x - 14, y - 6, x + w + 14, y + size + 8, 0, 0, 0, uint8_t(150 * a));
        const uint8_t c[4] = {kNote[0], kNote[1], kNote[2], uint8_t(255 * a)};
        drawText(S.note.text, x, y, size, c);
    }
    const std::string ti = S.hudHidden ? std::string() : cane::debugmenu::strTimeIndicator(S.time.Speed(), S.time.Frozen());
    if (!ti.empty()) {
        const float size = 20.0f, w = textWidth(ti, size), x = sx0 + 20.0f, y = sy1 - 52.0f;
        rect(x - 8, y - 4, x + w + 8, y + size + 6, 0, 0, 0, 150);
        drawText(ti, x, y, size, kTime);
    }
}

void drawMenu(float sx0) {
    if (!S.menu.fOpen || S.menu.apage.empty()) return;
    const Page& page = S.menu.apage.back();
    std::string title;
    const std::vector<Item> rows = items(page, &title);
    constexpr float kTitleSize = 30.0f, kItemSize = 30.0f, kRow = 37.0f, kTop = 22.0f, kValueSize = 24.0f, kHintSize = 22.0f;
    const float x0 = sx0 + 22.0f, xText = x0 + 16.0f;
    const int crow = std::min<int>(cane::debugmenu::kRowsShown, int(rows.size()) - page.itop);
    const std::string strSave = "  [save]";
    float w = textWidth(title, kTitleSize);
    for (int r = 0; r < crow; ++r) {
        const Item& it = rows[size_t(page.itop + r)];
        float dx = textWidth(it.label, kItemSize);
        if (!it.value.empty()) dx += textWidth("   " + it.value, kValueSize);
        if (it.fSave) dx += textWidth(strSave, kValueSize);
        w = std::max(w, dx);
    }
    // the close keys as the active controller's icons ($BUTTON_*: the GUI's prompt glyphs)
    const bool keyboard = !(game() && game()->LastWasGamepad());
    const std::string hint = keyboard ? "$BUTTON_X Select    $BUTTON_CIRCLE Back    F10 Close"
                                      : "$BUTTON_X Select    $BUTTON_CIRCLE Back    $BUTTON_RTRIG1+$BUTTON_SELECT Close";
    w = std::max({w, textWidth(hint, kHintSize), 480.0f});
    const float yFirst = kTop + 12.0f + kRow + 6.0f;
    const float yHint = yFirst + kRow * float(crow) + 10.0f;
    const bool status = S.menu.fStatusShown();
    const float yStatus = yHint + 32.0f;
    const float y1 = (status ? yStatus : yHint) + 34.0f;
    S.x0 = x0, S.x1 = x0 + w + 32.0f, S.yFirst = yFirst, S.rowH = kRow, S.crow = crow;
    rect(x0, kTop, x0 + w + 32.0f, y1, 0, 0, 0, 190);
    drawText(title, xText, kTop + 10.0f, kTitleSize, kTitle);
    for (int r = 0; r < crow; ++r) {
        const int i = page.itop + r;
        const Item& it = rows[size_t(i)];
        const float y = yFirst + kRow * float(r);
        const bool sel = i == page.isel;
        if (sel) rect(x0 + 6, y - 3, x0 + w + 26, y + kRow - 5, 60, 140, 60, 70);
        drawText(it.label, xText, y, kItemSize, it.fDim ? kDim : sel ? kSel : kItem);
        float x = xText + textWidth(it.label, kItemSize);
        if (!it.value.empty()) {
            const std::string s = "   " + it.value;
            drawText(s, x, y + 4.0f, kValueSize, sel ? kSel : kValue);
            x += textWidth(s, kValueSize);
        }
        if (it.fSave) drawText(strSave, x, y + 4.0f, kValueSize, kSave);
    }
    std::string h = hint;
    if (int(rows.size()) > cane::debugmenu::kRowsShown) h += "    " + std::to_string(page.isel + 1) + " / " + std::to_string(rows.size());
    if (page.isel >= 0 && page.isel < int(rows.size()) && rows[size_t(page.isel)].pfnAdjust) h += "    Left / Right: adjust";
    drawText(h, xText, yHint, kHintSize, kHint);
    if (status) drawText(S.menu.strStatus, xText, yStatus, kHintSize, kValue);
}

}  // namespace

// ---------------------------------------------------------------- setup
void Init(const Setup& setup) {
    S.setup = setup;
    S.on = setup.on;
    if (!S.on) return;
    S.everOn = true;
    // test aid: <PREFIX>_DEBUG_OPEN="FRAME:ROW,ROW,..."
    if (const std::string o = env("_DEBUG_OPEN"); !o.empty()) {
        S.openFrame = std::atoi(o.c_str());
        for (const char* p = std::strchr(o.c_str(), ':'); p && *p; p = std::strchr(p + 1, ',')) S.openRows.push_back(std::atoi(p + 1));
    }
    // test aid: <PREFIX>_DEBUG_WARP="FRAME:TARGET,..." (the game's targets: Game::TestWarp)
    if (const std::string s = env("_DEBUG_WARP"); !s.empty()) {
        for (size_t i = 0; i < s.size();) {
            size_t e = s.find(',', i);
            if (e == std::string::npos) e = s.size();
            const std::string item = s.substr(i, e - i);
            if (const size_t c = item.find(':'); c != std::string::npos) S.warps.emplace_back(std::atoi(item.c_str()), item.substr(c + 1));
            i = e + 1;
        }
    }
    // test aid: <PREFIX>_DEBUG_CHEATS="...,perf,readout,hud,freecam,follow,fixed,frozen,speed=2[@FRAME]": the switches set at
    // the start, or at main-loop frame FRAME (the game's own names: Game::ApplyCheats)
    const std::string cheatsVar = S.setup.envPrefix + "_DEBUG_CHEATS";
    if (const char* c = std::getenv(cheatsVar.c_str())) {
        S.cheats = c;
        const size_t at = S.cheats.find('@');
        S.cheatsFrame = at == std::string::npos ? -1 : std::atoi(S.cheats.c_str() + at + 1);
        if (S.cheatsFrame < 0) applyCheats(S.cheats);
    }
}

void Shutdown() {
    if (S.paused && game()) game()->PauseSounds(false);
    const bool everOn = S.everOn;
    g_text = Text{};
    g_font = nullptr;
    S = State{};
    S.everOn = everOn;
}

bool On() { return S.on; }
bool DebugActive() { return S.everOn; }

// ---------------------------------------------------------------- input
bool Key(int k) {
    GLFWwindow* w = S.setup.window ? S.setup.window() : nullptr;
    return w && glfwGetKey(w, k) == GLFW_PRESS;
}

void FilterInput(PadState& p, MouseState& m) {
    if (!S.on) return;
    S.raw = p;
    S.rawPressed = p.buttons & ~S.rawPrev;
    S.rawPrev = p.buttons;
    S.mouse = m;
    const bool f10 = Key(GLFW_KEY_F10), f11 = Key(GLFW_KEY_F11), f1 = Key(GLFW_KEY_F1), f8 = Key(GLFW_KEY_F8);
    const bool shift = Key(GLFW_KEY_LEFT_SHIFT) || Key(GLFW_KEY_RIGHT_SHIFT);
    const bool ctrl = Key(GLFW_KEY_LEFT_CONTROL) || Key(GLFW_KEY_RIGHT_CONTROL);
    const bool f10Pressed = f10 && !S.f10Prev, f11Pressed = f11 && !S.f11Prev;
    S.f10Prev = f10, S.f11Prev = f11;
    if (f11Pressed) S.hudHidden = !S.hudHidden, S.note.show(std::string("HUD: ") + (S.hudHidden ? "hidden" : "shown"));
    const bool combo = (p.buttons & Pad_R1) && (S.rawPressed & Pad_Select);   // R1 + Select (Sly 2's)
    bool take = S.menu.fOpen;
    if (f10Pressed || combo) {
        if (S.menu.fOpen) Close();
        else if (!game() || game()->CanOpen()) {
            S.menu.open();
            S.camera.SetFree(false);   // (the free camera takes the window's input: the menu needs it)
            S.menuPrev = p.buttons;
            S.mxPrev = S.myPrev = -1;
            if (game()) game()->MenuOpened();
        }
        take = true;
        if (!S.menu.fOpen) S.menu.grfMaskRelease = p.buttons;
    }
    // F1 / Shift+F1 / F8 / Shift+F8 / Ctrl+F8 (platform/debug_freeze.h; the menu closed)
    {
        using cane::debugmenu::TimeCamKey;
        const TimeCamKey k = S.menu.fOpen ? TimeCamKey::None : cane::debugmenu::timeCamKey(f1 && !S.f1Prev, f8 && !S.f8Prev, shift, ctrl);
        S.f1Prev = f1, S.f8Prev = f8;
        switch (k) {
        case TimeCamKey::FreeCam: SetFreeCam(!S.camera.IsFree()); break;
        case TimeCamKey::FreezeCam: SetFreeze(cane::debugmenu::freezeNext(S.camera.FreezeMode())); break;
        case TimeCamKey::FreezeTime: SetTimeFrozen(!S.time.Frozen()); break;
        case TimeCamKey::Faster: SetSpeed(cane::debugmenu::speedFaster(S.time.Speed())); break;
        case TimeCamKey::Slower: SetSpeed(cane::debugmenu::speedSlower(S.time.Speed())); break;
        case TimeCamKey::None: break;
        }
    }
    if (S.camera.IsFree() || S.time.Frozen()) take = true;
    if (take) {
        if (game()) {
            PadState none = p;   // (the game's noclip input is read from the raw pad even while the menu has it)
            game()->FilterGameInput(S.raw, none, shift, ctrl);
        }
        p.buttons = p.pressed = 0;
        p.lx = p.ly = p.rx = p.ry = 128;
        m.clicked = m.rightClicked = m.moved = false;
        return;
    }
    if (game()) game()->FilterGameInput(S.raw, p, shift, ctrl);
    // (a button held when the menu closed reaches the game only once released)
    const uint32_t g = S.menu.gate(p.buttons);
    p.pressed &= g;
    p.buttons = g;
}

// ---------------------------------------------------------------- the frame
void Frame(float dt) {
    if (!S.on) return;
    // the readout's numbers (real time)
    const double t = clockNow();
    if (S.tPrev > 0 && t > S.tPrev) {
        const double ft = t - S.tPrev;
        S.frameMs = S.frameMs > 0 ? S.frameMs * 0.9 + ft * 100.0 : ft * 1000.0;
        S.fps = S.frameMs > 0 ? 1000.0 / S.frameMs : 0;
    }
    S.tPrev = t;
    // (the test aid: open and walk the rows)
    const int frame = frameNow();
    if (S.openFrame >= 0 && frame >= S.openFrame) {
        const int k = frame - S.openFrame;
        if (k == 0 && !S.menu.fOpen) S.menu.open();
        else if (k >= 1 && k <= int(S.openRows.size()) && S.menu.fOpen) {
            Page& page = S.menu.apage.back();
            std::string title;
            std::vector<Item> rows = items(page, &title);
            const int r = S.openRows[size_t(k - 1)];
            if (r >= 0 && r < int(rows.size())) {
                page.isel = r;
                page.itop = std::max(0, r - cane::debugmenu::kRowsShown + 1);
                if (k < int(S.openRows.size()) && rows[size_t(r)].pfn) rows[size_t(r)].pfn();   // (the last row: selected only)
            }
        }
        if (k > int(S.openRows.size())) S.openFrame = -1;
    }
    if (S.cheatsFrame >= 0 && frame == S.cheatsFrame) applyCheats(S.cheats);
    for (const auto& [f, target] : S.warps) {
        if (f != frame) continue;
        std::printf("debug menu (test): %s @%d\n", target.c_str(), f);
        if (game()) game()->TestWarp(target);
    }
    std::vector<std::function<void()>> d;
    d.swap(S.deferred);
    for (auto& f : d) f();
    if (game()) game()->FrameBegin(dt);
    updateMenu(dt);
    stepFreeCam(dt);
    if (S.time.ResumeOnLevelChange(worldName()))
        S.note.show("Time: " + cane::debugmenu::strSpeed(S.time.Speed()) + " (new level)");
    S.note.tick(dt);
    S.menu.tick(dt);
    // (the sounds wait while the world does: the menu open or the time frozen)
    const bool want = WorldPaused();
    if (want != S.paused) {
        S.paused = want;
        if (game()) game()->PauseSounds(want);
    }
}

bool WorldPaused() { return S.on && (S.menu.fOpen || S.time.Frozen()); }
float TimeScale() { return S.on ? S.time.Speed() : 1.0f; }
bool HudHidden() { return S.on && S.hudHidden; }

void ViewHook(agl::View& v) {
    if (!S.on) return;
    if (S.camera.FreezeMode() != Freeze::Off && S.camera.CancelFreezeOnLevelChange(worldName()))
        S.note.show("Freeze Camera: Off (new level)");
    if (S.camera.FreezeMode() == Freeze::Off && !S.camera.IsFree()) return;
    const bool follow = S.camera.FreezeMode() == Freeze::Follow;
    const double now = follow ? clockNow() : 0;
    float pos[3];
    const float* target = follow && game() && game()->FollowTarget(pos) ? pos : nullptr;
    if (const auto camera = S.camera.OverrideView(v.view.inverse(), v.fovY, now, target)) {
        v.view = camera->world.inverse();
        v.fovY = camera->fov;
    }
}

void Draw() {
    if (!S.on) return;
    const bool any = S.menu.fOpen || S.perf || S.readout || S.note.shown() || S.time.Frozen() || S.time.Speed() != 1.0f;
    if (!any || !textReady()) return;
    float sx0, sy0, sx1, sy1;
    gui::ScreenRect(&sx0, &sy0, &sx1, &sy1);
    gui::GuiRenderer& r = gui::Renderer();
    r.Begin();
    drawPerf(sx1, sy1);
    drawNotes(sx0, sx1, sy1);
    drawMenu(sx0);
    r.End();
    (void)sy0;
}

// ---------------------------------------------------------------- for the game's pages
cane::debugmenu::Menu& Menu() { return S.menu; }
void Push(int kind, int arg) { S.menu.push(kind, arg); }
void Close() { S.menu.close(S.raw.buttons); }
void Status(const std::string& s) { S.menu.status(s); }
void Defer(std::function<void()> fn) { S.deferred.push_back(std::move(fn)); }
void ShowNote(const std::string& text) { S.note.show(text); }
const PadState& RawPad() { return S.raw; }
uint32_t RawPressed() { return S.rawPressed; }
bool Perf() { return S.perf; }
bool Readout() { return S.readout; }
DebugCamera& Camera() { return S.camera; }
DebugTime& Time() { return S.time; }

void SetFreeCam(bool on) {
    if (S.camera.SetFree(on)) S.note.show(std::string("Free Camera: ") + strOnOff(on));
}
void SetFreeze(Freeze f) {
    S.camera.SetFreeze(f, S.camera.FreezeMode() == Freeze::Off ? worldName() : std::string());
    S.note.show(std::string("Freeze Camera: ") + cane::debugmenu::freezeName(f));
}
void SetTimeFrozen(bool f) {
    S.time.SetFrozen(f);
    S.note.show(f ? "Time frozen" : "Time: " + cane::debugmenu::strSpeed(S.time.Speed()));
}
void SetSpeed(float r) {
    S.time.SetSpeed(r);
    S.note.show("Speed " + cane::debugmenu::strSpeed(r));
}
void CameraOff() {
    S.camera.SetFree(false);
    S.camera.SetFreeze(Freeze::Off, {});
}

// ---------------------------------------------------------------- the shared root rows
void RowSpeed(Rows& rows) {
    rows.item("Speed...", [] { Push(PK_Speed); }, S.time.Frozen() ? std::string("Frozen") : cane::debugmenu::strSpeed(S.time.Speed()));
}
void RowFreeCam(Rows& rows) {
    rows.item("Free Camera...", [] { Push(PK_FreeCam); },
              S.camera.IsFree() ? std::string("Free Camera") : S.camera.FreezeMode() != Freeze::Off ?
              std::string("Freeze: ") + cane::debugmenu::freezeName(S.camera.FreezeMode()) : std::string("Off"));
}
void RowDisplay(Rows& rows) { rows.item("Display...", [] { Push(PK_Display); }); }
void RowRender(Rows& rows) {
    const agl::DebugFlags& d = agl::Debug();
    const int c = int(d.lod0) + int(d.pvsOff) + int(d.faceCullOff) + int(d.maskOff) + (game() ? game()->RenderOn() : 0);
    rows.item("Render...", [] { Push(PK_Render); }, c ? std::to_string(c) + " on" : std::string("Normal"));
}
void RowClose(Rows& rows) { rows.item("Close", [] { Close(); }); }

}  // namespace ape::debugmenu
