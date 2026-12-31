// Touch play: the game's own on-screen controls (touch.h; notes/ANDROID.md "Touch controls").
#include "touch.h"

#include <GLFW/glfw3.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "../ape/ape.h"
#include "../ape/core.h"
#include "../ui/gui_render.h"
#include "../ui/gui_widget.h"
#include "alterego.h"
#include "debug.h"
#include "display.h"
#include "game.h"
#include "gui.h"
#include "sparkrunner.h"
#include "systemcracker.h"
#include "trophies/trophies.h"
#if BENTLEY_AGL
#include "agl/agl.h"
#include "../world/world.h"
#endif
#if defined(BENTLEY_SDL2)
#include <SDL.h>
#endif
#if defined(__ANDROID__)
#include "android_app.h"
#endif

namespace game::touch {

namespace {

// ---------------------------------------------------------------- what the screen is
enum class Ctx { Menu, SC, AE, SR };
struct Situation {
    Ctx ctx = Ctx::Menu;
    dbg::MinigameInfo info;
    bool hub = false;   // the FrontEnd's arcade (no minigame): a horizontal swipe turns the views (L1 / R1)
    bool hubCanPause = false;
    bool page = false;  // the Trophies page: every finger is its own (no Back capsule, no swipe, no prompt)
};
Situation situation() {
    Situation s;
    s.page = ape::trophies::List_IsOpen();   // (from the main menu or a pause menu)
    dbg::MinigameInfo i;
    const bool pause = PauseMenu_IsOpen() || CabinetGrid_IsOpen();
    if (sc::Debug_Info(i)) {
        s.info = i;
        if (i.playing && !pause) s.ctx = Ctx::SC;
    } else if (ae::Debug_Info(i)) {
        s.info = i;
        if (i.playing && !pause) s.ctx = Ctx::AE;
    } else if (sr::Debug_Info(i)) {
        s.info = i;
        if ((i.playing || i.countdown) && !pause) s.ctx = Ctx::SR;
    } else {
        s.hub = !pause && !s.page && !sc::Active() && !sr::Active() && !ae::Active();
        if (GameApp* app = TheGame().app)
            s.hubCanPause = !s.page && !PauseMenu_IsOpen() && FrontEnd_CanPause(*app);
    }
    return s;
}

// ---------------------------------------------------------------- fingers (GUI space)
struct Finger {
    long long id = 0;
    float x = 0, y = 0;
};
struct Track {           // a finger since it went down
    long long id = -1;
    float x0 = 0, y0 = 0, x = 0, y = 0;
    int frames = 0;
    int target = 0;      // what it holds (Target)
    bool live = false, seen = false, moved = false;
};
enum Target { T_None, T_LStick, T_RStick, T_Start, T_Special, T_Select, T_Back, T_Free };

// the window's normalised point -> GUI space (1280x720 centred, the window's extra width / height around it)
void windowAspect(float* ax, float* ay, float* pictureScaleX = nullptr, float* pictureScaleY = nullptr) {
    *ax = *ay = 1;
    GLFWwindow* w = ape::ApeCore_Window();
    if (!w) return;
    int fw = 0, fh = 0;
    glfwGetFramebufferSize(w, &fw, &fh);
    if (fw <= 0 || fh <= 0) return;
    const auto picture = display::PictureSize(fw, fh);
    if (pictureScaleX) *pictureScaleX = float(fw) / picture.width;
    if (pictureScaleY) *pictureScaleY = float(fh) / picture.height;
    const float aspect = float(picture.width) / picture.height, wide = 16.0f / 9.0f;
    *ax = std::max(1.0f, aspect / wide), *ay = std::max(1.0f, wide / aspect);
}
void toGui(float nx, float ny, float* x, float* y) {
    float ax, ay, scaleX = 1, scaleY = 1;
    windowAspect(&ax, &ay, &scaleX, &scaleY);
    *x = 640.0f + (nx - 0.5f) * 1280.0f * ax * scaleX, *y = 360.0f + (ny - 0.5f) * 720.0f * ay * scaleY;
}
void screenRect(float* x0, float* y0, float* x1, float* y1) {
    float ax, ay;
    windowAspect(&ax, &ay);
    *x0 = 640.0f - 640.0f * ax, *x1 = 640.0f + 640.0f * ax, *y0 = 360.0f - 360.0f * ay, *y1 = 360.0f + 360.0f * ay;
}

struct ScriptFinger { int frame, hold; float x0, y0, x1, y1; };
std::vector<ScriptFinger> g_script;
bool g_sim = false;   // BENTLEY_TOUCH=1 (desktop): the mouse is a finger, the controls always shown

void parseScript(const char* spec) {
    if (!spec) return;
    std::string s(spec);
    size_t i = 0;
    while (i < s.size()) {
        size_t e = s.find(';', i);
        if (e == std::string::npos) e = s.size();
        const std::string item = s.substr(i, e - i);
        ScriptFinger f{0, 4, 0, 0, 0, 0};
        if (std::sscanf(item.c_str(), "%d:%f,%f", &f.frame, &f.x0, &f.y0) == 3) {
            f.x1 = f.x0, f.y1 = f.y0;
            if (const size_t gt = item.find('>'); gt != std::string::npos) std::sscanf(item.c_str() + gt + 1, "%f,%f", &f.x1, &f.y1);
            if (const size_t plus = item.find('+'); plus != std::string::npos) f.hold = std::max(1, std::atoi(item.c_str() + plus + 1));
            g_script.push_back(f);
        }
        i = e + 1;
    }
}

#if defined(BENTLEY_SDL2) && (defined(__ANDROID__) || defined(CANE_IOS))
// SDL's finger events as they arrive (an event watch: Android pushes them from its UI thread), so a tap shorter than a
// frame (down and up between two polls) is still seen: a lifted finger stays one frame
struct LiveFinger {
    long long id;
    float nx, ny;
    bool up;
};
std::mutex g_fingerMutex;
std::vector<LiveFinger> g_live;
int SDLCALL fingerWatch(void*, SDL_Event* e) {
    if (e->type != SDL_FINGERDOWN && e->type != SDL_FINGERMOTION && e->type != SDL_FINGERUP) return 1;
    const long long id = (long long)e->tfinger.fingerId + (long long)(e->tfinger.touchId & 0xff) * 100000;
    std::lock_guard<std::mutex> lock(g_fingerMutex);
    LiveFinger* f = nullptr;
    for (LiveFinger& k : g_live)
        if (k.id == id && !k.up) f = &k;
    if (!f) {
        if (e->type == SDL_FINGERUP) return 1;   // (an up without its down: nothing to lift)
        g_live.push_back({id, e->tfinger.x, e->tfinger.y, false});
        f = &g_live.back();
    }
    f->nx = e->tfinger.x, f->ny = e->tfinger.y;
    if (e->type == SDL_FINGERUP) f->up = true;
    return 1;
}
#endif

std::vector<Finger> readFingers() {
    std::vector<Finger> out;
#if defined(BENTLEY_SDL2) && (defined(__ANDROID__) || defined(CANE_IOS))
    {
        std::lock_guard<std::mutex> lock(g_fingerMutex);
        for (const LiveFinger& f : g_live) {
            Finger g;
            g.id = f.id;
            toGui(f.nx, f.ny, &g.x, &g.y);
            out.push_back(g);
        }
        // (a lifted finger was reported once: gone from the next frame)
        g_live.erase(std::remove_if(g_live.begin(), g_live.end(), [](const LiveFinger& f) { return f.up; }), g_live.end());
    }
#endif
    const int frame = ape::Frame();
    for (size_t k = 0; k < g_script.size(); ++k) {
        const ScriptFinger& s = g_script[k];
        if (frame < s.frame || frame >= s.frame + s.hold) continue;
        const float t = s.hold > 1 ? float(frame - s.frame) / float(s.hold - 1) : 1.0f;
        out.push_back({1000000 + (long long)k, s.x0 + (s.x1 - s.x0) * t, s.y0 + (s.y1 - s.y0) * t});
    }
    if (g_sim)
        if (GLFWwindow* w = ape::ApeCore_Window(); w && glfwGetMouseButton(w, GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS) {
            double cx, cy;
            int ww, wh;
            glfwGetCursorPos(w, &cx, &cy);
            glfwGetWindowSize(w, &ww, &wh);
            if (ww > 0 && wh > 0) {
                Finger g;
                g.id = 999;
                toGui(float(cx / ww), float(cy / wh), &g.x, &g.y);
                out.push_back(g);
            }
        }
    return out;
}

// ---------------------------------------------------------------- the controls' places (GUI space, from the screen's edges)
constexpr float kStickR = 112, kKnobR = 46, kButtonR = 60, kSmallR = 40;
struct Layout {
    float x0, y0, x1, y1;
    float lx, ly, rx, ry;          // the sticks' resting centres
    float startX, startY, selX, selY, backX, backY, spX, spY;
};
Layout layout() {
    Layout L{};
    screenRect(&L.x0, &L.y0, &L.x1, &L.y1);
    const float m = 40;   // (a margin from the edges: rounded corners and the camera cut-out)
    L.lx = L.x0 + m + 185, L.ly = L.y1 - 215;
    L.rx = L.x1 - m - 185, L.ry = L.y1 - 215;
    L.startX = L.x1 - m - 70, L.startY = L.y0 + 62;
    L.selX = L.x0 + m + 70, L.selY = L.y0 + 62;
    L.backX = L.x0 + m + 70, L.backY = L.y0 + 62;
    L.spX = L.x1 - m - 400, L.spY = L.y1 - 110;
    return L;
}

// ---------------------------------------------------------------- state
struct Stick {
    bool held = false;
    float cx = 0, cy = 0;          // where the finger went down (the floating base)
    float vx = 0, vy = 0;          // -1..1
};
struct State {
    bool active = false;
    bool initialised = false;
    Track tracks[10];
    Stick left, right;
    uint32_t pulse = 0;            // buttons held for a few frames (taps, swipes)
    int pulseFrames = 0;
    bool startHeld = false, specialHeld = false;
    Situation sit;
    bool focusedBefore = true, pauseOnFocus = false;
    float hintTime = 0;
    int lastCtx = -1;
    bool lastPage = false;
    // the mouse made from a tap (menus)
    bool mouseDown = false;
    float mx = -1, my = -1;
    bool clickNow = false, moveNow = false, tapped = false;
    // labels (the game's font: the PS3 glyphs, U+100C R2)
    std::unique_ptr<gui::Widget> root;
    gui::Widget *specialLabel = nullptr, *hint = nullptr;
} g;

void press(uint32_t bits, int frames = 4) {
    g.pulse |= bits;
    g.pulseFrames = std::max(g.pulseFrames, frames);
}

bool inCircle(float x, float y, float cx, float cy, float r) { return (x - cx) * (x - cx) + (y - cy) * (y - cy) <= r * r; }

// a new finger: what it takes, by the situation
int targetFor(const Situation& s, const Layout& L, float x, float y) {
    if (s.page) return T_Free;
    if (s.hubCanPause && inCircle(x, y, L.startX, L.startY, kSmallR * 1.7f)) return T_Start;
    if (s.ctx == Ctx::Menu) return inCircle(x, y, L.backX, L.backY, kSmallR * 1.6f) ? T_Back : T_Free;
    if (inCircle(x, y, L.startX, L.startY, kSmallR * 1.7f)) return T_Start;
    if (s.ctx == Ctx::SR) return inCircle(x, y, L.selX, L.selY, kSmallR * 1.7f) ? T_Select : T_Free;
    if (s.info.special && inCircle(x, y, L.spX, L.spY, kButtonR * 1.35f)) return T_Special;
    const float mid = (L.x0 + L.x1) * 0.5f;
    if (y < L.y0 + 130) return T_None;   // (the top band: the HUD, not a stick)
    return x < mid ? T_LStick : T_RStick;
}

void stickFrom(Stick& st, const Track& t) {
    if (!st.held) {
        st.held = true;
        st.cx = t.x0, st.cy = t.y0;
    }
    float dx = (t.x - st.cx) / kStickR, dy = (t.y - st.cy) / kStickR;
    const float l = std::hypot(dx, dy);
    if (l > 1) {
        // (past the rim the base follows the finger: a long push keeps full deflection without a dead return)
        st.cx += (dx - dx / l) * kStickR, st.cy += (dy - dy / l) * kStickR;
        dx /= l, dy /= l;
    }
    st.vx = dx, st.vy = dy;
}

uint8_t axis(float v) { return uint8_t(std::clamp(128.0f + v * 127.0f, 0.0f, 255.0f)); }

// a finger lifted: a tap or a swipe, by the situation
void released(const Track& t, const Situation& s) {
    const float dx = t.x - t.x0, dy = t.y - t.y0, d = std::hypot(dx, dy);
    if (t.target == T_Special && s.info.special == 2) return;   // (the bomb fired at the press)
    if (t.target == T_Back) {
        press(ape::Pad_Circle);
        return;
    }
    if (t.target == T_Select) {
        press(ape::Pad_Select);
        return;
    }
    if (t.target != T_Free || s.page) return;
    const bool swipe = d > 70 && t.frames < 40;
    if (s.ctx == Ctx::SR) {
        // the wires' jump: a swipe that way (FUN_002d3f58 reads the d-pad's press)
        if (swipe) press(std::fabs(dx) > std::fabs(dy) ? (dx > 0 ? ape::Pad_Right : ape::Pad_Left) : (dy > 0 ? ape::Pad_Down : ape::Pad_Up), 3);
        return;
    }
    if (s.ctx != Ctx::Menu) return;
    if (s.hub && t.frames >= 15) return;   // (a slow drag in the hub orbits the camera: the left stick, filter())
    if (swipe && d > 110) {
        if (std::fabs(dx) > std::fabs(dy) * 1.3f) press(s.hub ? (dx < 0 ? ape::Pad_R1 : ape::Pad_L1) : (dx < 0 ? ape::Pad_Right : ape::Pad_Left));
        else if (std::fabs(dy) > std::fabs(dx) * 1.3f) press(dy < 0 ? ape::Pad_Down : ape::Pad_Up);
        return;
    }
    if (d > 40) return;
    // a tap: a prompt that names a button (the smallest box holding the point), else the mouse's click on the row
    const gui::PromptHit* best = nullptr;
    float bestArea = 1e18f;
    for (const gui::PromptHit& h : gui::Prompt_Hits()) {
        const float pad = 28;   // (a fingertip)
        if (t.x0 >= h.x0 - pad && t.x0 <= h.x1 + pad && t.y0 >= h.y0 - pad && t.y0 <= h.y1 + pad) {
            const float area = (h.x1 - h.x0) * (h.y1 - h.y0);
            if (area < bestArea) bestArea = area, best = &h;
        }
    }
    if (best) {
        std::printf("touch: tap %.0f,%.0f -> prompt buttons 0x%x\n", t.x0, t.y0, best->buttons);
        press(best->buttons);
        return;
    }
    std::printf("touch: tap %.0f,%.0f -> click (%zu prompts on screen; %s)\n", t.x0, t.y0, gui::Prompt_Hits().size(), gui::Prompt_Debug().c_str());
    g.clickNow = true;
}

void filter(ape::PadState& pad, ape::MouseState& mouse) {
    g.tapped = false;
    const std::vector<Finger> fingers = readFingers();
    // touch is the input from the first touch until a controller is used
    if (!fingers.empty()) g.active = true;
    if (ape::PadPhysicalActive() && !g_sim) g.active = false;
    gui::Prompt_SetTouch(g.active);
#if defined(__ANDROID__)
    // (the app's generic on-screen pad stays hidden and lets the touches through: the game draws its own)
    cane::android::setTouchContext(cane::android::TouchContext::Native);
#endif
    const Situation s = situation();
    g.sit = s;
    if (int(s.ctx) != g.lastCtx || s.page != g.lastPage) {
        g.lastCtx = int(s.ctx);
        g.lastPage = s.page;
        g.hintTime = 0;
        // a new screen: no finger carries over into it
        for (Track& t : g.tracks)
            if (t.live) t.target = T_None;
        g.left = {}, g.right = {};
        g.mouseDown = false;
    }
    GLFWwindow* win = ape::ApeCore_Window();
    // the app went to the background during a stage: paused when it comes back (a phone call, the home button)
    const bool focused = !win || glfwGetWindowAttrib(win, GLFW_FOCUSED);
    if (!focused && g.focusedBefore && s.ctx != Ctx::Menu && g.active) g.pauseOnFocus = true;
    if (focused && !g.focusedBefore && g.pauseOnFocus) {
        g.pauseOnFocus = false;
        if (s.ctx != Ctx::Menu) press(ape::Pad_Start, 3);
    }
    g.focusedBefore = focused;
    if (!g.active) return;

    const Layout L = layout();
    // the fingers' tracks
    for (Track& t : g.tracks) t.seen = false;
    for (const Finger& f : fingers) {
        Track* t = nullptr;
        for (Track& k : g.tracks)
            if (k.live && k.id == f.id) t = &k;
        if (!t)
            for (Track& k : g.tracks)
                if (!k.live) {
                    t = &k;
                    *t = Track{};
                    t->live = true, t->id = f.id, t->x0 = f.x, t->y0 = f.y;
                    t->target = targetFor(s, L, f.x, f.y);
                    if (t->target == T_Special && s.info.special == 2) press(ape::Pad_R1, 3);   // (the bomb: at the press)
                    if (t->target == T_Free && s.ctx == Ctx::Menu) {
                        // (the mouse's point at the press: the row under the finger takes the focus)
                        g.mouseDown = true, g.mx = f.x, g.my = f.y, g.moveNow = true;
                    }
                    break;
                }
        if (!t) continue;
        t->moved = t->x != f.x || t->y != f.y;
        t->x = f.x, t->y = f.y, t->seen = true;
        ++t->frames;
    }
    bool leftHeld = false, rightHeld = false;
    float orbitX = 0, orbitY = 0;
    g.startHeld = g.specialHeld = false;
    for (Track& t : g.tracks) {
        if (!t.live) continue;
        if (!t.seen) {
            released(t, s);
            if (t.target == T_LStick) g.left.held = false;
            if (t.target == T_RStick) g.right.held = false;
            t.live = false;
            continue;
        }
        switch (t.target) {
        case T_LStick: stickFrom(g.left, t), leftHeld = true; break;
        case T_RStick: stickFrom(g.right, t), rightHeld = true; break;
        case T_Start: g.startHeld = true; break;
        case T_Special: g.specialHeld = true; break;
        case T_Free:
            // (the hub: a finger held and dragged orbits the camera, the prompt's "Orbit" left stick; a quick flick turns
            // the view, released())
            if (s.hub && t.frames >= 6) {
                orbitX = std::clamp((t.x - t.x0) / kStickR, -1.0f, 1.0f), orbitY = std::clamp((t.y - t.y0) / kStickR, -1.0f, 1.0f);
                if (std::hypot(orbitX, orbitY) > 0.15f) g.mouseDown = false;   // (a drag, not a tap: no click)
            }
            break;
        default: break;
        }
    }
    if (!leftHeld) g.left = {};
    if (!rightHeld) g.right = {};

    // into the pad
    uint32_t add = 0;
    if (g.startHeld) add |= ape::Pad_Start;
    if (g.specialHeld && s.info.special == 1) add |= ape::Pad_R2;   // (the Laser Loop: held)
    if (g.pulseFrames > 0) {
        add |= g.pulse;
        if (--g.pulseFrames == 0) g.pulse = 0;
    }
    if (s.hub && (orbitX != 0 || orbitY != 0)) pad.lx = axis(orbitX), pad.ly = axis(orbitY);
    if (s.ctx == Ctx::SC || s.ctx == Ctx::AE) {
        if (g.left.held) pad.lx = axis(g.left.vx), pad.ly = axis(g.left.vy);
        if (g.right.held) pad.rx = axis(g.right.vx), pad.ry = axis(g.right.vy);
    }
    // Android's Back (Escape, Circle in the menus' keys): the pause in a stage
    static bool escBefore = false;
    const bool esc = win && glfwGetKey(win, GLFW_KEY_ESCAPE) == GLFW_PRESS;
    if (esc && !escBefore) std::printf("touch: Back (%s)\n", s.ctx == Ctx::Menu ? "Circle" : "Start");
    escBefore = esc;
    if (s.ctx != Ctx::Menu && esc) {
        pad.buttons &= ~ape::Pad_Circle;
        add |= ape::Pad_Start;
    }
    pad.buttons |= add;
    pad.connected = true;

    // the mouse: only from taps in the menus (in a stage no aim follows a finger)
    if (!fingers.empty() || g_sim || g.clickNow || g.mouseDown) {
        mouse.moved = mouse.clicked = mouse.rightClicked = false;
        mouse.inside = false;
    }
    if (s.ctx == Ctx::Menu && (g.moveNow || g.clickNow || g.mouseDown)) {
        mouse.x = g.mx, mouse.y = g.my;
        mouse.inside = g.mx >= 0 && g.my >= 0 && g.mx < 1280 && g.my < 720;
        mouse.moved = g.moveNow && mouse.inside;
        mouse.clicked = g.clickNow && mouse.inside;
    }
    if (s.page) {   // (the page's finger: held, so that a drag scrolls; it clicks where it comes down)
        const Track* finger = nullptr;
        for (const Track& t : g.tracks)
            if (t.live && t.target == T_Free && !finger) finger = &t;
        mouse.leftHeld = finger != nullptr;
        mouse.clicked = finger && finger->frames == 1;
        mouse.moved = finger && (finger->moved || mouse.clicked);
        if (finger) mouse.x = finger->x, mouse.y = finger->y;
        g.clickNow = false;
    }
    g.tapped = g.clickNow && s.ctx == Ctx::Menu;
    if (g.clickNow || fingers.empty()) g.mouseDown = false;
    g.moveNow = g.clickNow = false;
    g.hintTime += ape::Clock_FrameDt();
}

// ---------------------------------------------------------------- drawing
gui::TexHandle g_ring = 0, g_disc = 0, g_white = 0;
void makeTextures() {
    if (g_ring) return;
    const int n = 128;
    std::vector<uint8_t> ring(size_t(n * n * 4)), disc(size_t(n * n * 4)), white(16, 255);
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            const float dx = (float(x) + 0.5f) / n * 2 - 1, dy = (float(y) + 0.5f) / n * 2 - 1, r = std::hypot(dx, dy);
            // (a soft ring: the glow of the HUD's dishes; a disc with a soft edge)
            const float ringA = std::clamp(1.0f - std::fabs(r - 0.9f) / 0.08f, 0.0f, 1.0f) + std::clamp(1.0f - r, 0.0f, 1.0f) * 0.18f;
            const float discA = std::clamp((1.0f - r) / 0.06f, 0.0f, 1.0f);
            uint8_t* p = &ring[size_t((y * n + x) * 4)];
            p[0] = p[1] = p[2] = 255, p[3] = uint8_t(std::min(1.0f, ringA) * 255);
            uint8_t* q = &disc[size_t((y * n + x) * 4)];
            q[0] = q[1] = q[2] = 255, q[3] = uint8_t(discA * 255);
        }
    gui::GuiRenderer& r = gui::Renderer();
    g_ring = r.CreateTexture(n, n, ring.data());
    g_disc = r.CreateTexture(n, n, disc.data());
    g_white = r.CreateTexture(2, 2, white.data());
}

// the stage's own HUD art (the minigames' packs; notes/HACKPACK_TOUCH_LEFTOVERS.md), 0 when the level has none
gui::TexHandle levelArt(const char* name) {
#if BENTLEY_AGL
    world::World& w = world::Current();
    if (const agl::Level* L = w.Render()) {
        const unsigned id = agl::LevelTexture(*L, name);
        static std::string logged;
        if (logged.find(std::string(name) + (id ? "+" : "-")) == std::string::npos) {
            logged += std::string(name) + (id ? "+" : "-");
            std::printf("touch: art %s in %s: %s\n", name, w.Name().c_str(), id ? "found" : "missing");
        }
        if (id) return gui::Renderer().WrapGlTexture(id);
    }
#endif
    (void)name;
    return 0;
}

void quad(gui::TexHandle t, float cx, float cy, float r, const uint8_t c[4], gui::GuiBlend b = gui::GuiBlend::Alpha) {
    gui::DrawRect(t, cx - r, cy - r, cx + r, cy + r, c, 0, 0, 1, 1, b);
}

gui::Widget* label(float scale, const uint8_t c[4]) {
    auto w = std::make_unique<gui::Widget>();
    w->kind = gui::WidgetKind::Label;
    w->font = gui::Font_Find("FontMinigames");
    w->scale[0] = w->scale[1] = scale;
    std::memcpy(w->color, c, 4);
    w->align = gui::detail_ParseAlign("MC");
    w->anchor = gui::detail_ParseAlign("TL");
    w->leading = 0.5f;
    w->parent = g.root.get();
    gui::Widget* out = w.get();
    g.root->children.push_back(std::move(w));
    return out;
}

// the stage's palette: System Cracker's green, Alter Ego's cyan, Spark Runner's electric blue, the menus' white
void palette(Ctx c, uint8_t out[4]) {
    static const uint8_t sc[4] = {0x8c, 0xff, 0x32, 255}, ae[4] = {0x46, 0xe6, 0xff, 255}, sr[4] = {0x6c, 0xb4, 0xff, 255},
                         menu[4] = {255, 255, 255, 255};
    std::memcpy(out, c == Ctx::SC ? sc : c == Ctx::AE ? ae : c == Ctx::SR ? sr : menu, 4);
}

void drawStick(const Stick& st, float restX, float restY, const uint8_t col[4], gui::TexHandle ringArt) {
    const float cx = st.held ? st.cx : restX, cy = st.held ? st.cy : restY;
    const uint8_t base[4] = {col[0], col[1], col[2], uint8_t(st.held ? 150 : 90)};
    const uint8_t fillc[4] = {0, 0, 0, uint8_t(st.held ? 70 : 45)};
    quad(g_disc, cx, cy, kStickR * 0.95f, fillc);
    quad(ringArt ? ringArt : g_ring, cx, cy, kStickR, base, ringArt ? gui::GuiBlend::Additive : gui::GuiBlend::Alpha);
    const float kx = cx + st.vx * kStickR, ky = cy + st.vy * kStickR;
    const uint8_t knob[4] = {col[0], col[1], col[2], uint8_t(st.held ? 230 : 150)};
    const uint8_t knobFill[4] = {255, 255, 255, uint8_t(st.held ? 90 : 50)};
    quad(g_disc, kx, ky, kKnobR, knobFill);
    quad(g_ring, kx, ky, kKnobR, knob);
}

// a round button: the dark disc, the stage's ring, its art or label inside
void drawButton(float cx, float cy, float r, bool held, const uint8_t col[4], gui::TexHandle art, float alpha = 1.0f) {
    const uint8_t fillc[4] = {0, 0, 0, uint8_t((held ? 120 : 80) * alpha)};
    quad(g_disc, cx, cy, r, fillc);
    const uint8_t ringc[4] = {col[0], col[1], col[2], uint8_t((held ? 255 : 170) * alpha)};
    quad(g_ring, cx, cy, r, ringc);
    if (art) {
        const uint8_t artc[4] = {255, 255, 255, uint8_t((held ? 255 : 220) * alpha)};
        quad(art, cx, cy, r * 0.72f, artc);
    }
}

// a pad button's own picture (the font's PS3 glyph) in the middle of a round button, as large as the ring's inside
void drawGlyph(float cx, float cy, float r, uint32_t ch) {
    if (const gui::Font* f = gui::Font_Find("FontMinigames")) gui::Glyph_Draw(*f, ch, cx, cy, r * 1.5f, 255);
}

}  // namespace

void Init() {
    const char* t = std::getenv("BENTLEY_TOUCH");
    g_sim = t && *t && std::strcmp(t, "0") != 0;
    parseScript(std::getenv("BENTLEY_TOUCH_SCRIPT"));
    g.active = g_sim || !g_script.empty();
#if defined(__ANDROID__) || defined(CANE_IOS)
    // (a phone without a controller starts on touch: the controls show before the first touch)
    g.active = true;
#endif
    ape::SetTouchFilter(&filter);
#if defined(BENTLEY_SDL2) && (defined(__ANDROID__) || defined(CANE_IOS))
    SDL_AddEventWatch(&fingerWatch, nullptr);
#endif
}

bool Active() { return g.active; }
bool Tapped() { return g.tapped; }

void Draw() {
    if (!g.active) {
        gui::Prompt_EndFrame();
        return;
    }
    makeTextures();
    if (!g.root) {
        g.root = std::make_unique<gui::Widget>();
        g.root->name = "TouchControls";
        static const uint8_t white[4] = {255, 255, 255, 255};
        g.specialLabel = label(0.5f, white);
        g.hint = label(0.55f, white);
    }
    const Situation& s = g.sit;
    const Layout L = layout();
    uint8_t col[4];
    palette(s.ctx, col);
    for (gui::Widget* w : {g.specialLabel, g.hint}) w->visible = false;
    auto put = [](gui::Widget* w, float x, float y, const std::string& text) {
        w->visible = true;
        w->position[0] = x, w->position[1] = y;
        w->SetString(text);
    };
    if (s.ctx != Ctx::Menu || s.hubCanPause) {
        drawButton(L.startX, L.startY, kSmallR, g.startHeld, col, 0);
        drawGlyph(L.startX, L.startY, kSmallR, 0x100F);
    }
    if (s.page) {
        // (the page has its own Back)
    } else if (s.ctx == Ctx::Menu) {
        // the Back capsule (Circle)
        drawButton(L.backX, L.backY, kSmallR, false, col, 0, 0.8f);
        drawGlyph(L.backX, L.backY, kSmallR, 0x1007);
    } else {
        if (s.ctx == Ctx::SR) {
            // Select: the tilt's level := now
            drawButton(L.selX, L.selY, kSmallR, false, col, 0);
            drawGlyph(L.selX, L.selY, kSmallR, 0x1010);
            // the tilt hint during the countdown and the first seconds: the Vita build's own lines (all 16 languages)
            if (g.hintTime < 6.0f) {
                const char* a = gui::Strings_Get(0x5fe12320u);   // motion sensors: move by tilting
                const char* b = gui::Strings_Get(0x5fe12323u);   // swipe / tap the next wire to jump
                std::string text = a ? a : "Tilt to roll";
                if (b && s.info.playing) text = b;
                put(g.hint, (L.x0 + L.x1) * 0.5f, L.y0 + 170, text);
                g.hint->color[3] = uint8_t(255 * std::clamp((6.0f - g.hintTime) / 1.0f, 0.0f, 1.0f));
            }
        } else {
            gui::TexHandle ringArt = levelArt("SSHip_Ring01_C");
            drawStick(g.left, L.lx, L.ly, col, ringArt);
            drawStick(g.right, L.rx, L.ry, col, ringArt);
            if (s.info.special == 1) {
                // the Speeder's Laser Loop: its icon, the power as the ring's brightness
                const float p = std::clamp(s.info.specialPower, 0.0f, 1.0f);
                drawButton(L.spX, L.spY, kButtonR, g.specialHeld, col, levelArt("BikeHealthIcon_C"), 0.45f + 0.55f * p);
                put(g.specialLabel, L.spX, L.spY + kButtonR + 22, "\xE1\x80\x8C");
            } else if (s.info.special == 2) {
                // the Logic Bomb: the meter's grenade, the charges; greyed at none
                const bool none = s.info.specialCount <= 0;
                const uint8_t grey[4] = {150, 150, 150, 255};
                drawButton(L.spX, L.spY, kButtonR, g.specialHeld, none ? grey : col, levelArt("BenRamboGrenadeIcon_C"), none ? 0.45f : 1.0f);
                put(g.specialLabel, L.spX + kButtonR * 0.75f, L.spY + kButtonR * 0.7f, std::to_string(std::max(0, s.info.specialCount)));
            }
        }
    }
    gui::Prompt_EndFrame();   // (this frame's prompts are the next taps' targets; our own labels are not)
    gui::Prompt_SetRecording(false);
    gui::Gui_Draw(g.root.get());
    gui::Prompt_SetRecording(true);
}

}  // namespace game::touch
