// Local split-screen play: the session's side. See localcoop.h and docs/COOP.md "Sly 4".
#include "localcoop.h"
#include "input.h"

#include "coop_glfw.h"
#include "gui/gui_render.h"
#include "gui/gui_widget.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <sstream>

namespace cane::sly4::coop {
namespace {
namespace cc = cane::coop;

struct State {
    cc::Settings settings;
    std::filesystem::path userDir;
    GameInput* input = nullptr;
    std::vector<Character> characters;          // [0] "Same as Player 1"
    std::array<std::string, kMaxPlayers> def;   // each player's character ("" the same as player 1's)
    int menuOwner = 0;
};
State& S() {
    static State s;
    return s;
}

// the remembered character indices into the choices, once they are known
void resolveRemembered() {
    State& s = S();
    if (s.characters.size() <= 1) return;
    for (int i = 1; i < kMaxPlayers; ++i) {
        const int k = s.settings.acharacter[size_t(i)];
        if (s.def[size_t(i)].empty() && k > 0 && k < int(s.characters.size())) s.def[size_t(i)] = s.characters[size_t(k)].def;
    }
}
}  // namespace

cc::Settings& Settings() { return S().settings; }

void Startup(const std::filesystem::path& userDir, GameInput& input) {
    State& s = S();
    s.userDir = userDir;
    s.input = &input;
    s.settings = cc::loadSettings(userDir);
    // (tests) SLY4_COOP=N[:c2,c3,c4]
    if (const char* e = std::getenv("SLY4_COOP")) {
        const std::string spec = e;
        s.settings.players = std::clamp(std::atoi(spec.c_str()), 1, kMaxPlayers);
        if (const size_t colon = spec.find(':'); colon != std::string::npos) {
            std::stringstream list(spec.substr(colon + 1));
            std::string def;
            for (int i = 1; i < kMaxPlayers && std::getline(list, def, ','); ++i) s.def[size_t(i)] = def == "-" ? std::string() : def;
        }
    }
    for (int i = 1; i < kMaxPlayers; ++i)
        if (const char* e = std::getenv(("SLY4_COOP_INPUT" + std::to_string(i + 1)).c_str())) input.SetSeatScript(i, e);
}

void SetPlayers(int n) {
    State& s = S();
    s.settings.players = std::clamp(n, 1, kMaxPlayers);
    if (s.menuOwner >= s.settings.players) s.menuOwner = 0;
    SaveSettings();
}

int Players() { return S().settings.players; }

void SaveSettings() {
    State& s = S();
    if (s.userDir.empty()) return;
    // (the characters by their index among the choices)
    for (int i = 1; i < kMaxPlayers; ++i) {
        int k = 0;
        for (size_t c = 1; c < s.characters.size(); ++c)
            if (s.characters[c].def == s.def[size_t(i)]) k = int(c);
        if (k || s.def[size_t(i)].empty()) s.settings.acharacter[size_t(i)] = k;
    }
    cc::saveSettings(s.userDir, s.settings);
}

void SetCharacters(std::vector<Character> list) {
    State& s = S();
    s.characters.clear();
    s.characters.push_back({"", "Same as Player 1"});
    for (Character& c : list)
        if (!c.def.empty() && std::none_of(s.characters.begin(), s.characters.end(), [&](const Character& x) { return x.def == c.def; }))
            s.characters.push_back(std::move(c));
    resolveRemembered();
}

const std::vector<Character>& Characters() {
    State& s = S();
    if (s.characters.empty()) s.characters.push_back({"", "Same as Player 1"});
    return s.characters;
}

std::string CharacterOf(int iplayer) { return iplayer >= 1 && iplayer < kMaxPlayers ? S().def[size_t(iplayer)] : std::string(); }

void SetCharacterOf(int iplayer, const std::string& def) {
    if (iplayer < 1 || iplayer >= kMaxPlayers) return;
    S().def[size_t(iplayer)] = def;
    SaveSettings();
}

std::string CharacterName(const std::string& def) {
    for (const Character& c : Characters())
        if (c.def == def) return c.name;
    // (before the debug menu read the names: the definition's words, "CarmelitaFox" -> "Carmelita Fox")
    std::string words;
    for (size_t i = 0; i < def.size(); ++i) {
        const char c = def[i];
        if (c == '_') { words += ' '; continue; }
        if (i > 0 && std::isupper(static_cast<unsigned char>(c)) && std::islower(static_cast<unsigned char>(def[i - 1]))) words += ' ';
        words += c;
    }
    return words;
}

std::vector<std::string> WantedActors() {
    std::vector<std::string> v;
    if (!On()) return v;
    for (int i = 1; i < Players(); ++i)
        if (const std::string d = CharacterOf(i); !d.empty() && std::find(v.begin(), v.end(), d) == v.end()) v.push_back(d);
    return v;
}

namespace {
Preload& preloadPolicy() {
    static Preload p = [] {
        if (const char* e = std::getenv("SLY4_COOP_PRELOAD")) {
            const std::string v = e;
            if (v == "all") return Preload::All;
            if (v == "episode") return Preload::Episode;
            if (v == "chosen") return Preload::Chosen;
        }
#if defined(__ANDROID__) || defined(__SWITCH__) || defined(CANE_IOS)
        return Preload::Episode;   // (the small memory budgets: the episode's cast only)
#else
        return Preload::All;
#endif
    }();
    return p;
}
}  // namespace

Preload PreloadPolicy() { return preloadPolicy(); }
void SetPreloadPolicy(Preload p) { preloadPolicy() = p; }

const char* PreloadName(Preload p) { return p == Preload::All ? "all" : p == Preload::Episode ? "episode" : "chosen"; }

namespace {
struct Pick {
    std::string def;
    std::chrono::steady_clock::time_point at;
    bool pending = false;
};
std::array<Pick, kMaxPlayers>& picks() {
    static std::array<Pick, kMaxPlayers> p;
    return p;
}
}  // namespace

void NotePick(int iplayer, const std::string& def) {
    if (iplayer < 1 || iplayer >= kMaxPlayers) return;
    picks()[size_t(iplayer)] = {def, std::chrono::steady_clock::now(), true};
}

double TakePickMs(int iplayer, const std::string& def) {
    if (iplayer < 1 || iplayer >= kMaxPlayers) return -1;
    Pick& p = picks()[size_t(iplayer)];
    if (!p.pending || p.def != def) return -1;
    p.pending = false;
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - p.at).count();
}

void MemoryMB(double* rss, double* peak) {
    *rss = *peak = 0;
#if defined(__linux__)
    if (FILE* f = std::fopen("/proc/self/status", "r")) {
        char line[256];
        while (std::fgets(line, sizeof line, f)) {
            long kb = 0;
            if (std::sscanf(line, "VmRSS: %ld", &kb) == 1) *rss = kb / 1024.0;
            else if (std::sscanf(line, "VmHWM: %ld", &kb) == 1) *peak = kb / 1024.0;
        }
        std::fclose(f);
    }
#endif
}

const ape::PadState* Pad(int iplayer) { return On() && S().input && iplayer < Players() ? S().input->Pad(iplayer) : nullptr; }
bool Waiting(int iplayer) { return On() && S().input && iplayer < Players() && S().input->Waiting(iplayer); }
bool Seated(int iplayer) { return Pad(iplayer) != nullptr; }
int KeyboardSeat() { return On() && S().input ? S().input->KeyboardSeat() : -1; }

std::string SeatText(int iplayer) {
    if (!S().input) return "-";
    const cc::Seats& seats = S().input->Seats();
    if (iplayer >= seats.players()) return "(press any button)";
    const cc::Device& d = seats.device(iplayer);
    if (d.kind == cc::DeviceKind::Gamepad && d.jid >= 1000) return "Scripted";
    if (iplayer == 0 && d.kind == cc::DeviceKind::None) return "Keyboard / Controller";
    return cc::deviceName(d);
}

int MenuOwner() { return On() ? S().menuOwner : 0; }
void SetMenuOwner(int iplayer) { S().menuOwner = std::clamp(iplayer, 0, kMaxPlayers - 1); }

cc::Layout ViewLayout(int cviews, int width, int height) {
    cc::LayoutOptions o;
    o.fBar = S().settings.fSharedBar;
    return cc::layoutViews(cviews, width, height, o);
}

float ViewFov(float fovY, float aspect) {
    constexpr float k43 = 4.0f / 3.0f, kPi = 3.14159265f;
    if (aspect >= k43 || aspect <= 0) return fovY;
    // (the 4:3 picture's width of view kept: the height grows)
    const float t = std::tan(fovY * kPi / 360.0f) * k43 / aspect;
    return std::min(150.0f, 2.0f * std::atan(t) * 180.0f / kPi);
}

// ---------------------------------------------------------------- drawing
namespace {
uint8_t byteOf(float v) { return uint8_t(std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f)); }
void colourOf(int seat, uint8_t out[4], float a = 1.0f) {
    const cc::Colour c = cc::playerColour(seat);
    out[0] = byteOf(c.r), out[1] = byteOf(c.g), out[2] = byteOf(c.b), out[3] = byteOf(a);
}

// the GUI's own font (the debug menu's: FontDetail, else FontBicom / FontPage), one label widget reused
struct Text {
    std::unique_ptr<gui::Widget> root;
    gui::Widget* label = nullptr;
    gui::Font* font = nullptr;
};
Text& text() {
    static Text t;
    return t;
}
bool textReady() {
    Text& t = text();
    if (!t.font)
        for (const char* n : {"FontDetail", "FontBicom", "FontPage"})
            if ((t.font = gui::Font_Find(n))) break;
    if (!t.font) return false;
    if (!t.root) {
        t.root = std::make_unique<gui::Widget>();
        t.root->name = "SplitScreen";
        auto w = std::make_unique<gui::Widget>();
        w->kind = gui::WidgetKind::Label;
        w->align = gui::detail_ParseAlign("TL");
        w->anchor = gui::detail_ParseAlign("TL");
        w->parent = t.root.get();
        t.label = w.get();
        t.root->children.push_back(std::move(w));
    }
    t.label->font = t.font;
    return true;
}
float textWidth(const std::string& s, float size) {
    if (!textReady() || s.empty()) return 0;
    gui::Widget& w = *text().label;
    w.SetString(s);
    w.scale[0] = w.scale[1] = size / float(std::max(1, text().font->LineHeight()));
    float wd = 0, ht = 0;
    gui::Label_Measure(w, &wd, &ht);
    return wd * w.scale[0];
}
// align: 0 left, 1 centred, 2 right
void drawText(const std::string& s, float x, float y, float size, const uint8_t c[4], int align = 0) {
    if (!textReady() || s.empty()) return;
    if (align) x -= textWidth(s, size) * (align == 1 ? 0.5f : 1.0f);
    gui::Widget& w = *text().label;
    w.SetString(s);
    w.position[0] = x, w.position[1] = y;
    w.scale[0] = w.scale[1] = size / float(std::max(1, text().font->LineHeight()));
    std::memcpy(w.color, c, 4);
    gui::Gui_Draw(text().root.get());
}
void tri(float ax, float ay, float bx, float by, float cx, float cy, const uint8_t c[4]) {
    gui::GuiVertex v[3] = {{ax, ay, 0, 0, {c[0], c[1], c[2], c[3]}}, {bx, by, 0, 0, {c[0], c[1], c[2], c[3]}},
                           {cx, cy, 0, 0, {c[0], c[1], c[2], c[3]}}};
    gui::Renderer().DrawTriangles(0, v, 3, gui::GuiBlend::Alpha);
}
// a chevron pointing along rad (0 = down the screen, the marker over a head; clockwise), its tip at (x, y)
void chevron(float x, float y, float rad, float size, const uint8_t fill[4], const uint8_t edge[4]) {
    auto pt = [&](float px, float py, float* ox, float* oy) {   // (px, py) in the chevron's frame, y along its direction
        const float cs = std::cos(rad), sn = std::sin(rad);
        *ox = x + px * cs - py * sn, *oy = y + px * sn + py * cs;
    };
    for (int pass = 0; pass < 2; ++pass) {
        const float k = pass ? 1.0f : 1.35f;
        const uint8_t* c = pass ? fill : edge;
        float ax, ay, bx, by, cx, cy, dx, dy;
        pt(0, 0, &ax, &ay);
        pt(-0.6f * size * k, -1.0f * size * k, &bx, &by);
        pt(0, -0.55f * size * k, &cx, &cy);
        pt(0.6f * size * k, -1.0f * size * k, &dx, &dy);
        if (!pass) {   // (the outline a little bigger behind)
            const float sh = (k - 1.0f) * size * 0.5f;
            float ox, oy;
            pt(0, sh, &ox, &oy);
            ax = ox, ay = oy;
        }
        tri(ax, ay, bx, by, cx, cy, c);
        tri(ax, ay, cx, cy, dx, dy, c);
    }
}
}  // namespace

void DrawViewOverlay(int viewSeat, const float cam[16], float fovY, float aspect, float sx, float sy, const std::vector<ViewPlayer>& players) {
    const cc::Settings& st = S().settings;
    if (!st.fMarkers && !st.fOffscreenArrows) return;
    const float t = std::tan(fovY * 3.14159265f / 360.0f);
    for (const ViewPlayer& vp : players) {
        if (vp.seat == viewSeat) continue;
        // (over the head: 1.9 m above the feet)
        const float d[3]{vp.pos[0] - cam[12], vp.pos[1] + 1.9f - cam[13], vp.pos[2] - cam[14]};
        const float vx = d[0] * cam[0] + d[1] * cam[1] + d[2] * cam[2];
        const float vy = d[0] * cam[4] + d[1] * cam[5] + d[2] * cam[6];
        const float vz = d[0] * cam[8] + d[1] * cam[9] + d[2] * cam[10];
        const float depth = -vz;
        const bool behind = depth < 0.1f;
        const float nx = behind ? vx : vx / (depth * t * aspect), ny = behind ? vy : vy / (depth * t);
        uint8_t fill[4], edge[4]{0, 0, 0, 200}, white[4]{255, 255, 255, 255};
        colourOf(vp.seat, fill);
        const std::string tag = "P" + std::to_string(vp.seat + 1);
        if (!behind && std::fabs(nx) <= 1.0f && std::fabs(ny) <= 1.0f) {
            if (!st.fMarkers) continue;
            const float x = 640.0f + nx * 640.0f * sx, y = 360.0f - ny * 360.0f * sy;
            // (smaller further away, within limits)
            const float size = std::clamp(110.0f / std::max(1.0f, depth), 14.0f, 26.0f);
            chevron(x, y, 0.0f, size, fill, edge);
            drawText(tag, x + 1.5f, y - size * 1.4f - size * 1.1f + 1.5f, size * 1.1f, edge, 1);
            drawText(tag, x, y - size * 1.4f - size * 1.1f, size * 1.1f, fill, 1);
            (void)white;
            continue;
        }
        if (!st.fOffscreenArrows) continue;
        cc::EdgeArrow a;
        if (!cc::edgeArrow(nx, ny, behind, 0.08f, &a)) continue;
        const float x = 640.0f + a.x * 640.0f * sx, y = 360.0f - a.y * 360.0f * sy;
        // (a.rad: 0 = up the screen, clockwise; the chevron's 0 points down)
        chevron(x, y, a.rad + 3.14159265f, 22.0f, fill, edge);
        const float bx = x - std::sin(a.rad) * 40.0f, by = y + std::cos(a.rad) * 40.0f;
        drawText(tag, bx + 1.5f, by - 12.0f + 1.5f, 24.0f, edge, 1);
        drawText(tag, bx, by - 12.0f, 24.0f, fill, 1);
    }
}

namespace {
// window pixels -> the canvas of a 2D pass over the whole window (grown by sx, sy)
struct Canvas {
    float sx = 1, sy = 1, w = 1, h = 1;
    float x(float px) const { return 640.0f - 640.0f * sx + px / w * 1280.0f * sx; }
    float y(float py) const { return 360.0f - 360.0f * sy + py / h * 720.0f * sy; }
    float len(float py) const { return py / h * 720.0f * sy; }
};
}  // namespace

void DrawFrameOverlay(const cc::Layout& L, const std::vector<int>& seats, const std::vector<std::string>& characters, int width, int height,
                      float sx, float sy, const BarInfo& bar, float time) {
    const Canvas cv{sx, sy, float(std::max(1, width)), float(std::max(1, height))};
    const uint8_t dark[4]{6, 8, 14, 255};
    // the dividers and the spare cell (the views do not draw there)
    for (const cc::Rect& d : L.adivider) gui::DrawRect(0, cv.x(float(d.x)), cv.y(float(d.y)), cv.x(float(d.x + d.w)), cv.y(float(d.y + d.h)), dark);
    if (!L.spare.empty()) {
        const cc::Rect& r = L.spare;
        gui::DrawRect(0, cv.x(float(r.x)), cv.y(float(r.y)), cv.x(float(r.x + r.w)), cv.y(float(r.y + r.h)), dark);
        // (the team panel: who plays what)
        const float lh = std::max(14.0f, cv.len(float(r.h)) / 9.0f);
        float y = cv.y(float(r.y)) + lh;
        for (size_t i = 0; i < seats.size(); ++i, y += lh * 1.25f) {
            uint8_t c[4];
            colourOf(seats[i], c);
            drawText(cc::playerName(seats[i]), cv.x(float(r.x)) + lh, y, lh, c);
            if (i < characters.size()) {
                const uint8_t soft[4]{200, 210, 230, 255};
                drawText(characters[i], cv.x(float(r.x)) + lh * 6.5f, y, lh, soft);
            }
        }
    }
    // each view's edge in its player's colour (a thin frame inside the view)
    for (size_t i = 0; i < seats.size() && i < size_t(kMaxPlayers); ++i) {
        const cc::Rect& r = L.aview[i];
        if (r.empty()) continue;
        uint8_t c[4];
        colourOf(seats[i], c, 0.9f);
        const float x0 = cv.x(float(r.x)), y0 = cv.y(float(r.y)), x1 = cv.x(float(r.x + r.w)), y1 = cv.y(float(r.y + r.h));
        const float e = std::max(1.5f, cv.len(2.0f) * 1.2f);
        gui::DrawRect(0, x0, y0, x1, y0 + e, c);
        gui::DrawRect(0, x0, y1 - e, x1, y1, c);
        gui::DrawRect(0, x0, y0, x0 + e, y1, c);
        gui::DrawRect(0, x1 - e, y0, x1, y1, c);
        // (the player's tag in the view's top corner)
        const float th = std::max(12.0f, cv.len(float(height)) * 0.028f);
        const uint8_t shadow[4]{0, 0, 0, 200};
        const std::string tag = cc::playerName(seats[i]).replace(0, 7, "P");
        drawText(tag, x0 + e * 3.0f + 1.5f, y0 + e * 2.0f + 1.5f, th, shadow);
        drawText(tag, x0 + e * 3.0f, y0 + e * 2.0f, th, c);
    }
    // the shared bar
    if (!L.bar.empty()) {
        const cc::Rect& b = L.bar;
        const float x0 = cv.x(float(b.x)), y0 = cv.y(float(b.y)), x1 = cv.x(float(b.x + b.w)), y1 = cv.y(float(b.y + b.h));
        gui::DrawRect(0, x0, y0, x1, y1, dark);
        const uint8_t line[4]{0x42, 0x86, 0xfb, 255};   // (the game's own blue edge, as its cinematic bars')
        gui::DrawRect(0, x0, y0, x1, y0 + 1.5f, line);
        gui::DrawRect(0, x0, y1 - 1.5f, x1, y1, line);
        const float th = std::clamp((y1 - y0) * 0.62f, 10.0f, 30.0f), ty = (y0 + y1) * 0.5f - th * 0.55f;
        const uint8_t gold[4]{255, 214, 90, 255}, white[4]{235, 240, 250, 255}, soft[4]{170, 190, 220, 255};
        std::vector<std::pair<std::string, const uint8_t*>> items;
        if (bar.coins >= 0) items.emplace_back("Coins " + std::to_string(bar.coins), gold);
        if (bar.bottles >= 0) items.emplace_back("Bottles " + std::to_string(bar.bottles) + " / " + std::to_string(bar.bottlesTotal), white);
        if (bar.masks >= 0) items.emplace_back("Masks " + std::to_string(bar.masks) + " / " + std::to_string(bar.masksTotal), white);
        float x = x0 + th;
        for (const auto& [label, c] : items) {
            drawText(label, x, ty, th, c);
            x += textWidth(label, th) + th * 1.6f;
        }
        if (!bar.objective.empty()) drawText(bar.objective, x1 - th, ty, th, soft, 2);
    }
    DrawWaitingNotes(width, height, sx, sy, time, int(seats.size()));
}

bool ProjectToCanvas(const float cam[16], float fovY, float aspect, float sx, float sy, const float p[3], float* x, float* y) {
    const float d[3]{p[0] - cam[12], p[1] - cam[13], p[2] - cam[14]};
    const float vx = d[0] * cam[0] + d[1] * cam[1] + d[2] * cam[2];
    const float vy = d[0] * cam[4] + d[1] * cam[5] + d[2] * cam[6];
    const float depth = -(d[0] * cam[8] + d[1] * cam[9] + d[2] * cam[10]);
    if (depth < 0.1f) return false;
    const float t = std::tan(fovY * 3.14159265f / 360.0f);
    *x = 640.0f + vx / (depth * t * aspect) * 640.0f * sx;
    *y = 360.0f - vy / (depth * t) * 360.0f * sy;
    return true;
}

void DrawCursor(int seat, float x, float y, float size, bool picked, float time) {
    uint8_t fill[4], edge[4]{0, 0, 0, 220}, white[4]{255, 255, 255, 255};
    colourOf(seat, fill);
    // (unpicked: it bobs, 1.5 times a second)
    const float bob = picked ? 0.0f : std::sin(time * 9.4f) * size * 0.12f;
    const float cy = y - size * 1.25f + bob, r = size * 0.62f;
    // the pointer under the badge
    tri(x - r * 0.55f, cy + r * 0.6f, x + r * 0.55f, cy + r * 0.6f, x, y + bob, edge);
    tri(x - r * 0.4f, cy + r * 0.6f, x + r * 0.4f, cy + r * 0.6f, x, y + bob - size * 0.1f, fill);
    // the badge: an octagon (an outline, a white ring when picked, the fill)
    auto octagon = [&](float rad, const uint8_t c[4]) {
        for (int k = 0; k < 8; ++k) {
            const float a0 = (float(k) + 0.5f) * 0.785398f, a1 = (float(k) + 1.5f) * 0.785398f;
            tri(x, cy, x + std::cos(a0) * rad, cy + std::sin(a0) * rad, x + std::cos(a1) * rad, cy + std::sin(a1) * rad, c);
        }
    };
    octagon(r * 1.18f, edge);
    if (picked) octagon(r * 1.08f, white);
    octagon(r * (picked ? 0.9f : 1.0f), fill);
    const std::string n = std::to_string(seat + 1);
    const float th = size * 0.95f;
    drawText(n, x + 1.5f, cy - th * 0.55f + 1.5f, th, edge, 1);
    drawText(n, x, cy - th * 0.55f, th, white, 1);
}

void DrawBanner(const std::string& s, int height, float sy) {
    (void)height;
    const float th = 24.0f, y = 360.0f + 360.0f * sy - th * 3.2f;
    const float w = textWidth(s, th);
    const uint8_t back[4]{0, 0, 0, 170}, c[4]{235, 240, 250, 255};
    gui::DrawRect(0, 640.0f - w * 0.5f - th * 0.7f, y - th * 0.35f, 640.0f + w * 0.5f + th * 0.7f, y + th * 1.3f, back);
    drawText(s, 640.0f, y, th, c, 1);
}

void DrawWaitingNotes(int width, int height, float sx, float sy, float time, int inWorld) {
    if (!On()) return;
    (void)inWorld;
    const Canvas cv{sx, sy, float(std::max(1, width)), float(std::max(1, height))};
    std::vector<int> waiting;
    for (int i = 1; i < Players(); ++i)
        if (Waiting(i)) waiting.push_back(i);
    if (waiting.empty()) return;
    // (blinking: on 0.8 s, off 0.3 s)
    if (std::fmod(time, 1.1f) > 0.8f) return;
    const float th = std::max(14.0f, cv.len(float(height)) * 0.032f);
    float y = cv.y(float(height)) - th * 2.4f * float(waiting.size());
    for (int i : waiting) {
        uint8_t c[4], back[4]{0, 0, 0, 170};
        colourOf(i, c);
        const std::string s = cc::playerName(i) + ": press any button to join";
        const float w = textWidth(s, th);
        gui::DrawRect(0, 640.0f - w * 0.5f - th * 0.6f, y - th * 0.3f, 640.0f + w * 0.5f + th * 0.6f, y + th * 1.25f, back);
        drawText(s, 640.0f, y, th, c, 1);
        y += th * 2.0f;
    }
}

}  // namespace cane::sly4::coop
