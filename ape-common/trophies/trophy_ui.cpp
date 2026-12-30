// The trophy UI (trophies.h): the unlock popup and the Trophies list, drawn in the GUI pass with the game's own font.
// The look is ours, after the PS3's notification: a dark rounded box at the top right with the trophy's icon, the grade
// cup and its name, sliding in from the screen's edge. The list: the set's icon and title, the progress, a row per
// trophy (icon, name, detail, grade, date or "Locked"; a hidden locked trophy shows neither name nor detail).
#include <algorithm>
#include <cmath>
#include <cstring>
#include <ctime>
#include <deque>
#include <fstream>
#include <map>
#include <memory>

#include "gui/gui_render.h"
#include "gui/gui_widget.h"
#include "mouse_input.h"
#include "pad_state.h"
#include "shadownet/shadownet.h"

#include "trophies.h"
#include "trophy_ui_internal.h"

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#endif
// (a private PNG-only decoder: the games have their own stb_image implementations, which this must not clash with)
#define STB_IMAGE_STATIC
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#define STB_IMAGE_IMPLEMENTATION
#include <stb/stb_image.h>
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif

namespace ape::trophies {
namespace detail {
namespace {
using gui::TexHandle;

// ---------------------------------------------------------------- textures
struct Tex {
    TexHandle h = 0;
    int w = 0, h_ = 0;
};
std::map<std::string, Tex> g_icons;   // by file
Tex g_round, g_cup;                     // generated: a rounded box's corner mask, the grade cup

Tex makeTexture(int w, int h, const uint8_t* rgba) {
    Tex t;
    t.h = gui::Renderer().CreateTexture(w, h, rgba);
    t.w = w, t.h_ = h;
    return t;
}
const Tex* icon(const std::string& file) {
    if (file.empty()) return nullptr;
    auto it = g_icons.find(file);
    if (it != g_icons.end()) return it->second.h ? &it->second : nullptr;
    Tex& t = g_icons[file];
    std::ifstream f(std::filesystem::path(file), std::ios::binary);
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)), {});
    int w = 0, h = 0, n = 0;
    if (bytes.empty() || bytes.size() > (8u << 20)) return nullptr;
    stbi_uc* px = stbi_load_from_memory(bytes.data(), int(bytes.size()), &w, &h, &n, 4);
    if (!px) return nullptr;
    if (w > 0 && h > 0 && w <= 1024 && h <= 1024) t = makeTexture(w, h, px);
    stbi_image_free(px);
    return t.h ? &t : nullptr;
}
// a 32 x 32 quarter: white, alpha = inside a circle of radius 32 around (32, 32) (anti-aliased)
const Tex& round() {
    if (!g_round.h) {
        std::vector<uint8_t> px(32 * 32 * 4, 255);
        for (int y = 0; y < 32; ++y)
            for (int x = 0; x < 32; ++x) {
                const float d = std::sqrt(float((32 - x - 0.5f) * (32 - x - 0.5f) + (32 - y - 0.5f) * (32 - y - 0.5f)));
                px[size_t(y * 32 + x) * 4 + 3] = uint8_t(std::clamp(32.0f - d, 0.0f, 1.0f) * 255);
            }
        g_round = makeTexture(32, 32, px.data());
    }
    return g_round;
}
// the grade cup: a white silhouette (bowl, handles, stem, base) on 64 x 64, tinted by the grade's colour
const Tex& cup() {
    if (!g_cup.h) {
        constexpr int N = 64;
        std::vector<uint8_t> px(N * N * 4, 255);
        auto inside = [](float x, float y) {
            // bowl: a half ellipse from y 8 to 36, x 16..48
            if (y >= 8 && y <= 36) {
                const float rx = 16, ry = 28, cx = 32, ny = (y - 8) / ry;
                if (std::fabs(x - cx) <= rx * std::sqrt(std::max(0.0f, 1 - ny * ny))) return true;
            }
            // handles: rings left and right
            for (float cx : {14.0f, 50.0f}) {
                const float d = std::sqrt((x - cx) * (x - cx) + (y - 18) * (y - 18));
                if (d >= 5 && d <= 9 && std::fabs(x - 32) > 14) return true;
            }
            if (y >= 34 && y <= 46 && std::fabs(x - 32) <= 4) return true;        // stem
            if (y >= 45 && y <= 50 && std::fabs(x - 32) <= 11) return true;       // collar
            if (y >= 50 && y <= 57 && std::fabs(x - 32) <= 16) return true;       // base
            return false;
        };
        for (int y = 0; y < N; ++y)
            for (int x = 0; x < N; ++x) {
                int hits = 0;   // 4x4 supersampling
                for (int sy = 0; sy < 4; ++sy)
                    for (int sx = 0; sx < 4; ++sx) hits += inside(float(x) + (float(sx) + 0.5f) / 4, float(y) + (float(sy) + 0.5f) / 4);
                px[size_t(y * N + x) * 4 + 3] = uint8_t(hits * 255 / 16);
            }
        g_cup = makeTexture(N, N, px.data());
    }
    return g_cup;
}
void releaseIcons() {
    for (auto& [file, t] : g_icons)
        if (t.h) gui::Renderer().DestroyTexture(t.h);
    g_icons.clear();
}

// ---------------------------------------------------------------- drawing helpers
void rect(float x0, float y0, float x1, float y1, const uint8_t c[4]) { gui::DrawRect(0, x0, y0, x1, y1, c); }
// a rounded box (radius r) from the generated quarter circle
void box(float x0, float y0, float x1, float y1, float r, const uint8_t c[4]) {
    r = std::min({r, (x1 - x0) / 2, (y1 - y0) / 2});
    const TexHandle t = round().h;
    rect(x0 + r, y0, x1 - r, y1, c);
    rect(x0, y0 + r, x0 + r, y1 - r, c);
    rect(x1 - r, y0 + r, x1, y1 - r, c);
    gui::DrawRect(t, x0, y0, x0 + r, y0 + r, c, 0, 0, 1, 1);
    gui::DrawRect(t, x1 - r, y0, x1, y0 + r, c, 1, 0, 0, 1);
    gui::DrawRect(t, x0, y1 - r, x0 + r, y1, c, 0, 1, 1, 0);
    gui::DrawRect(t, x1 - r, y1 - r, x1, y1, c, 1, 1, 0, 0);
}
void gradeColour(Grade g, uint8_t a, uint8_t out[4]) {
    static const uint8_t c[4][3] = {{205, 127, 50}, {200, 205, 214}, {240, 196, 48}, {150, 196, 236}};
    const int i = int(g);
    out[0] = c[i][0], out[1] = c[i][1], out[2] = c[i][2], out[3] = a;
}
void drawCup(Grade g, float x, float y, float size, uint8_t a) {
    uint8_t c[4];
    gradeColour(g, a, c);
    gui::DrawRect(cup().h, x, y, x + size, y + size, c);
}

struct TextBox {
    std::unique_ptr<gui::Widget> root;
    gui::Widget* label = nullptr;
};
TextBox g_text;
gui::Font* g_font = nullptr;
std::vector<std::string> g_fontNames;
gui::Font* font() {
    if (!g_font)
        for (const std::string& n : g_fontNames)
            if ((g_font = gui::Font_Find(n))) break;
    return g_font;
}
// The text as a font can draw it: the game's first (list) font as it is; else that font with Latin letters' accents
// taken off (the games' clean fonts have no accents: a readable "Debloque" in
// the list's font beats the decorative menu font's "Débloque"); else any loaded font that has every character (Cyrillic
// in a font of the game's that has it): the other configured fonts first, then any loaded font.
struct Drawn {
    gui::Font* font;
    std::string text;
};
std::map<std::string, Drawn> g_drawn;
bool covers(gui::Font* f, const std::string& s) {
    for (char32_t c : gui::ResolveText(s)) {
        const gui::Glyph* g = nullptr;
        if (c > ' ' && c < 0x1000 && !f->PageFor(uint32_t(c), &g)) return false;
    }
    return true;
}
std::string plainLatin(const std::string& s) {
    static const std::pair<const char*, const char*> map[] = {
        {"à", "a"}, {"á", "a"}, {"â", "a"}, {"ã", "a"}, {"ä", "a"}, {"å", "a"}, {"ą", "a"}, {"æ", "ae"}, {"ç", "c"}, {"ć", "c"},
        {"è", "e"}, {"é", "e"}, {"ê", "e"}, {"ë", "e"}, {"ę", "e"}, {"ì", "i"}, {"í", "i"}, {"î", "i"}, {"ï", "i"}, {"ł", "l"},
        {"ñ", "n"}, {"ń", "n"}, {"ò", "o"}, {"ó", "o"}, {"ô", "o"}, {"õ", "o"}, {"ö", "o"}, {"ø", "o"}, {"œ", "oe"}, {"ś", "s"},
        {"ß", "ss"}, {"ù", "u"}, {"ú", "u"}, {"û", "u"}, {"ü", "u"}, {"ý", "y"}, {"ÿ", "y"}, {"ź", "z"}, {"ż", "z"},
        {"À", "A"}, {"Á", "A"}, {"Â", "A"}, {"Ä", "A"}, {"Å", "A"}, {"Æ", "AE"}, {"Ç", "C"}, {"È", "E"}, {"É", "E"}, {"Ê", "E"},
        {"Í", "I"}, {"Î", "I"}, {"Ł", "L"}, {"Ñ", "N"}, {"Ó", "O"}, {"Ô", "O"}, {"Ö", "O"}, {"Ø", "O"}, {"Ś", "S"}, {"Ú", "U"},
        {"Ü", "U"}, {"Ż", "Z"}, {"Ź", "Z"}, {"’", "'"}, {"‘", "'"}, {"“", "\""}, {"”", "\""}, {"–", "-"}, {"—", "-"}, {"…", "..."},
        {"™", ""}, {"®", ""}, {"«", "\""}, {"»", "\""}, {"\xc2\xa0", " "}};
    std::string out = s;
    for (const auto& [from, to] : map)
        for (size_t at = out.find(from); at != std::string::npos; at = out.find(from, at + std::strlen(to)))
            out.replace(at, std::strlen(from), to);
    return out;
}
const Drawn& drawn(const std::string& s) {
    auto it = g_drawn.find(s);
    if (it != g_drawn.end()) return it->second;
    if (g_drawn.size() > 512) g_drawn.clear();
    std::vector<gui::Font*> configured;
    for (const std::string& n : g_fontNames)
        if (gui::Font* f = gui::Font_Find(n)) configured.push_back(f);
    const std::string plain = plainLatin(s);
    if (!configured.empty() && covers(configured[0], s)) return g_drawn[s] = {configured[0], s};
    if (!configured.empty() && covers(configured[0], plain)) return g_drawn[s] = {configured[0], plain};
    for (gui::Font* f : configured)
        if (covers(f, s)) return g_drawn[s] = {f, s};
    for (gui::Font* f : gui::Font_All())
        if (covers(f, s)) return g_drawn[s] = {f, s};
    return g_drawn[s] = {font(), plain};
}
bool textReady() {
    if (!font()) return false;
    if (!g_text.root) {
        g_text.root = std::make_unique<gui::Widget>();
        g_text.root->name = "Trophies";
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
float scaleFor(float size) { return size / float(std::max(1, g_text.label->font->LineHeight())); }
float textWidth(const std::string& s, float size) {
    if (!textReady() || s.empty()) return 0;
    gui::Widget& w = *g_text.label;
    const Drawn& d = drawn(s);
    w.font = d.font;
    w.string = d.text;
    w.wrap = 0;
    float wd = 0, ht = 0;
    gui::Label_Measure(w, &wd, &ht);
    return wd * scaleFor(size);
}
// (cut at a UTF-8 boundary with "..." to fit `maxW`)
std::string fit(const std::string& s, float size, float maxW) {
    if (textWidth(s, size) <= maxW) return s;
    std::string t = s;
    while (!t.empty()) {
        do t.pop_back();
        while (!t.empty() && (uint8_t(t.back()) & 0xC0) == 0x80);
        if (!t.empty() && (uint8_t(t.back()) & 0xC0) == 0xC0) t.pop_back();
        if (textWidth(t + "...", size) <= maxW) return t + "...";
    }
    return "...";
}
void text(const std::string& s, float x, float y, float size, const uint8_t c[4], float wrap = 0) {
    if (!textReady() || s.empty()) return;
    gui::Widget& w = *g_text.label;
    const Drawn& d = drawn(s);
    w.font = d.font;
    w.SetString(d.text);
    w.position[0] = x, w.position[1] = y;
    w.scale[0] = w.scale[1] = scaleFor(size);
    w.wrap = wrap > 0 ? wrap / w.scale[0] : 0;
    std::memcpy(w.color, c, 4);
    gui::Gui_Draw(g_text.root.get());
}
void drawIcon(const Trophy* t, bool earned, float x, float y, float size, uint8_t a) {
    const Tex* tx = t ? icon(t->icon) : nullptr;
    const bool secret = t && t->hidden && !earned;
    const uint8_t frame[4] = {60, 64, 74, a};
    if (!tx || secret) {
        box(x, y, x + size, y + size, size * 0.12f, frame);
        const uint8_t q[4] = {170, 176, 190, a};
        const std::string mark = secret ? "?" : t ? std::to_string(t->id) : "";
        const float ts = size * (secret ? 0.6f : 0.36f);
        text(mark, x + (size - textWidth(mark, ts)) / 2, y + size * (secret ? 0.18f : 0.3f), ts, q);
        if (!secret && t) drawCup(t->grade, x + size * 0.62f, y + size * 0.62f, size * 0.32f, a);
        return;
    }
    const uint8_t on[4] = {255, 255, 255, a}, off[4] = {96, 96, 104, a};
    gui::DrawRect(tx->h, x, y, x + size, y + size, earned ? on : off);
}
std::string dateText(int64_t at) { return shadownet::formatTime(at); }
std::string L() { return Language(); }

// ---------------------------------------------------------------- the popup
struct Popup {
    int id;
    float t;
};
std::deque<Popup> g_popups;
constexpr float kIn = 0.35f, kHold = 4.0f, kOut = 0.35f;

// ---------------------------------------------------------------- the list
struct ListState {
    bool open = false;
    int focus = 0, top = 0;
    float repeat = 0;
    int held = 0;
    float dragY = -1, dragTop = 0;
    bool dragged = false;
    // the Back hint's box (GUI space)
    float bx0 = 0, by0 = 0, bx1 = 0, by1 = 0;
};
ListState g_list;
constexpr float kPanelX0 = 120, kPanelX1 = 1160, kPanelY0 = 46, kPanelY1 = 674, kRowsY0 = 196, kRowH = 68;
constexpr int kVisibleRows = 6;

std::vector<const Trophy*> order() {
    // the set's order (the PS3 list's: by id), the platinum first as on the PS3
    std::vector<const Trophy*> v;
    for (const auto& t : List()) v.push_back(&t);
    std::stable_sort(v.begin(), v.end(), [](const Trophy* a, const Trophy* b) {
        return (a->grade == Grade::Platinum) > (b->grade == Grade::Platinum);
    });
    return v;
}
void clampTop(int rows) {
    g_list.top = std::clamp(g_list.top, 0, std::max(0, rows - kVisibleRows));
    if (g_list.focus < g_list.top) g_list.top = g_list.focus;
    if (g_list.focus >= g_list.top + kVisibleRows) g_list.top = g_list.focus - kVisibleRows + 1;
}
} // namespace

void QueuePopup(int id) {
    if (g_popups.size() < 64) g_popups.push_back({id, 0});
}
void PopupFrame(float dt) {
    if (g_popups.empty()) return;
    g_popups.front().t += std::min(dt, 0.1f);
    if (g_popups.front().t >= kIn + kHold + kOut) {
        g_popups.pop_front();
        if (g_popups.empty() && !g_list.open) releaseIcons();
    }
}
void ClearPopups() { g_popups.clear(); }
void ReleaseUi() {
    g_popups.clear();
    g_list = {};
    releaseIcons();
    if (g_round.h) gui::Renderer().DestroyTexture(g_round.h);
    if (g_cup.h) gui::Renderer().DestroyTexture(g_cup.h);
    g_round = {}, g_cup = {};
    g_text = {};
    g_font = nullptr;
    g_drawn.clear();
}
void SetFonts(const std::vector<std::string>& names) {
    g_fontNames = names;
    g_font = nullptr;
    g_drawn.clear();
}
} // namespace detail

using namespace detail;

bool PopupVisible() { return !g_popups.empty(); }

void DrawPopup() {
    if (g_popups.empty() || !textReady()) return;
    const Popup& p = g_popups.front();
    const Trophy* t = Find(p.id);
    const float in = std::clamp(p.t / kIn, 0.0f, 1.0f), out = std::clamp((p.t - kIn - kHold) / kOut, 0.0f, 1.0f);
    const float ease = 1 - (1 - in) * (1 - in) * (1 - in);
    const float slide = (1 - ease) + out * out;
    const uint8_t a = uint8_t(255 * std::clamp(1.0f - out, 0.0f, 1.0f) * std::min(1.0f, in * 2));
    float sx0, sy0, sx1, sy1;
    gui::ScreenRect(&sx0, &sy0, &sx1, &sy1);
    // (the top right of the 16:9 picture, as the PS3 put it; on a wider window it stays near the picture, not the edge)
    const float right = std::min(sx1, 1280.0f + (sx1 - 1280.0f) * 0.5f) - 36;
    const float w = 470, h = 96, x1 = right + slide * (w + 60), x0 = x1 - w, y0 = std::max(sy0, 0.0f) + 34, y1 = y0 + h;
    gui::GuiRenderer& r = gui::Renderer();
    r.Begin();
    const uint8_t shadow[4] = {0, 0, 0, uint8_t(a * 0.35f)}, panel[4] = {22, 24, 30, uint8_t(a * 0.92f)}, edge[4] = {78, 84, 98, uint8_t(a * 0.9f)};
    box(x0 + 3, y0 + 5, x1 + 3, y1 + 5, 18, shadow);
    box(x0 - 1.5f, y0 - 1.5f, x1 + 1.5f, y1 + 1.5f, 19, edge);
    box(x0, y0, x1, y1, 18, panel);
    drawIcon(t, true, x0 + 12, y0 + 12, 72, a);
    const float tx = x0 + 98;
    const uint8_t grey[4] = {176, 182, 194, a}, white[4] = {255, 255, 255, a};
    if (t) drawCup(t->grade, tx, y0 + 15, 24, a);
    text(Text(Txt::Unlocked, L()), tx + 30, y0 + 16, 21, grey);
    std::string name = t ? Name(*t) : std::string();
    if (name.empty()) name = std::string(Text(Txt::Trophies, L())) + " #" + std::to_string(p.id);
    text(fit(name, 27, x1 - tx - 16), tx, y0 + 50, 27, white);
    r.End();
}

std::string MenuLabel() { return Text(Txt::Trophies, L()); }

void List_Open() {
    g_list = {};
    g_list.open = true;
}
void List_Close() {
    g_list.open = false;
    if (g_popups.empty()) releaseIcons();
}
bool List_IsOpen() { return g_list.open; }
void List_Focus(int row) {
    const int rows = int(List().size());
    g_list.focus = std::clamp(row, 0, std::max(0, rows - 1));
    clampTop(rows);
}

bool List_Update(float dt, uint32_t pressed, uint32_t held, const ape::MouseState* mouse) {
    if (!g_list.open) return false;
    const int rows = int(List().size());
    if (pressed & (ape::Pad_Circle | ape::Pad_Triangle | ape::Pad_Start)) {
        List_Close();
        return false;
    }
    // up / down with the menus' repeat (0.4 s, then every 0.08 s)
    const int dir = (held & ape::Pad_Up) ? -1 : (held & ape::Pad_Down) ? 1 : 0;
    int move = 0;
    if (pressed & ape::Pad_Up) move = -1, g_list.repeat = 0.4f;
    else if (pressed & ape::Pad_Down) move = 1, g_list.repeat = 0.4f;
    else if (dir && dir == g_list.held && (g_list.repeat -= dt) <= 0) move = dir, g_list.repeat = 0.08f;
    g_list.held = dir;
    if (pressed & ape::Pad_L1) move = -kVisibleRows;
    if (pressed & ape::Pad_R1) move = kVisibleRows;
    if (move) {
        g_list.focus = std::clamp(g_list.focus + move, 0, std::max(0, rows - 1));
        clampTop(rows);
    }
    if (mouse && mouse->x >= 0) {
        const ape::MouseState& m = *mouse;
        if (m.rightClicked) {
            List_Close();
            return false;
        }
        if (m.scroll) {
            g_list.top = std::clamp(g_list.top - m.scroll, 0, std::max(0, rows - kVisibleRows));
            g_list.focus = std::clamp(g_list.focus, g_list.top, g_list.top + kVisibleRows - 1);
        }
        const bool overRows = m.x >= kPanelX0 && m.x < kPanelX1 && m.y >= kRowsY0 && m.y < kRowsY0 + kRowH * kVisibleRows;
        // a drag (touch or mouse) scrolls the rows; a tap / click on the Back hint closes
        if (m.leftHeld) {
            if (g_list.dragY < 0 && overRows) g_list.dragY = m.y, g_list.dragTop = float(g_list.top), g_list.dragged = false;
            if (g_list.dragY >= 0) {
                const float d = (g_list.dragY - m.y) / kRowH;
                if (std::fabs(d) > 0.25f) g_list.dragged = true;
                if (g_list.dragged) {
                    g_list.top = std::clamp(int(std::lround(g_list.dragTop + d)), 0, std::max(0, rows - kVisibleRows));
                    g_list.focus = std::clamp(g_list.focus, g_list.top, g_list.top + kVisibleRows - 1);
                }
            }
        } else {
            g_list.dragY = -1;
        }
        if (overRows && m.moved && !m.leftHeld) g_list.focus = std::min(rows - 1, g_list.top + int((m.y - kRowsY0) / kRowH));
        if (m.clicked && !g_list.dragged) {
            if (m.x >= g_list.bx0 && m.x < g_list.bx1 && m.y >= g_list.by0 && m.y < g_list.by1) {
                List_Close();
                return false;
            }
            if (overRows) g_list.focus = std::min(rows - 1, g_list.top + int((m.y - kRowsY0) / kRowH));
        }
    }
    return true;
}

void List_Draw() {
    if (!g_list.open || !textReady()) return;
    const std::string lang = L();
    float sx0, sy0, sx1, sy1;
    gui::ScreenRect(&sx0, &sy0, &sx1, &sy1);
    gui::GuiRenderer& r = gui::Renderer();
    r.Begin();
    const uint8_t dim[4] = {0, 0, 0, 200}, panel[4] = {20, 22, 28, 244}, edge[4] = {70, 76, 90, 255};
    rect(sx0, sy0, sx1, sy1, dim);
    box(kPanelX0 - 2, kPanelY0 - 2, kPanelX1 + 2, kPanelY1 + 2, 22, edge);
    box(kPanelX0, kPanelY0, kPanelX1, kPanelY1, 20, panel);
    const uint8_t white[4] = {255, 255, 255, 255}, grey[4] = {170, 176, 188, 255}, dark[4] = {120, 126, 138, 255}, gold[4] = {240, 210, 120, 255};
    // the header: the set's icon (ICON0, 320 x 176), "Trophies", the set's title, the progress and the grade counts
    float hx = kPanelX0 + 28;
    const Tex* setIcon = icon(SetIconFile());
    if (setIcon) {
        gui::DrawRect(setIcon->h, hx, kPanelY0 + 24, hx + 200, kPanelY0 + 24 + 110, white);
        hx += 220;
    }
    text(Text(Txt::Trophies, lang), hx, kPanelY0 + 26, 40, white);
    const std::string title = Title();
    if (!title.empty()) text(fit(title, 22, kPanelX1 - hx - 320), hx, kPanelY0 + 76, 22, grey);
    const int earned = EarnedCount(), total = std::max(1, Count());
    const std::string count = std::to_string(earned) + " / " + std::to_string(Count());
    const std::string pct = std::to_string(earned * 100 / total) + "%";
    const float px1 = kPanelX1 - 32, px0 = px1 - 270;
    text(pct, px1 - textWidth(pct, 40), kPanelY0 + 22, 40, white);
    text(count, px0, kPanelY0 + 36, 22, grey);
    const uint8_t barBack[4] = {48, 52, 62, 255}, barFill[4] = {72, 150, 230, 255};
    box(px0, kPanelY0 + 74, px1, kPanelY0 + 84, 5, barBack);
    if (earned) box(px0, kPanelY0 + 74, px0 + (px1 - px0) * float(earned) / float(total), kPanelY0 + 84, 5, barFill);
    {
        int byGrade[4] = {}, gotGrade[4] = {};
        for (const auto& t : List()) ++byGrade[int(t.grade)], gotGrade[int(t.grade)] += Unlocked(t.id) ? 1 : 0;
        float gx = hx;
        for (int g = 3; g >= 0; --g) {
            if (!byGrade[g]) continue;
            drawCup(Grade(g), gx, kPanelY0 + 106, 26, 255);
            const std::string s = std::to_string(gotGrade[g]) + "/" + std::to_string(byGrade[g]);
            text(s, gx + 30, kPanelY0 + 108, 21, grey);
            gx += 30 + textWidth(s, 21) + 26;
        }
    }
    const uint8_t sep[4] = {56, 60, 72, 255};
    rect(kPanelX0 + 20, kRowsY0 - 12, kPanelX1 - 20, kRowsY0 - 10, sep);
    // the rows
    const auto rows = order();
    clampTop(int(rows.size()));
    for (int i = 0; i < kVisibleRows; ++i) {
        const int row = g_list.top + i;
        if (row >= int(rows.size())) break;
        const Trophy* t = rows[size_t(row)];
        const bool got = Unlocked(t->id), secret = t->hidden && !got;
        const float y = kRowsY0 + kRowH * float(i);
        if (row == g_list.focus) {
            const uint8_t sel[4] = {44, 60, 86, 255};
            box(kPanelX0 + 16, y + 1, kPanelX1 - 34, y + kRowH - 3, 10, sel);
        }
        drawIcon(t, got, kPanelX0 + 28, y + 6, kRowH - 14, 255);
        const float nx = kPanelX0 + 28 + kRowH + 4, dateW = 250, nameW = kPanelX1 - 60 - dateW - nx;
        std::string name = secret ? std::string(Text(Txt::Hidden, lang)) : Name(*t);
        if (name.empty()) name = std::string(Text(Txt::Trophies, lang)) + " #" + std::to_string(t->id);
        text(fit(name, 24, nameW), nx, y + 8, 24, got ? white : grey);
        if (!secret) text(fit(Detail(*t), 18, nameW + dateW - 40), nx, y + 38, 18, got ? grey : dark);
        const float rx = kPanelX1 - 56;
        drawCup(t->grade, rx - 26, y + 8, 26, got ? 255 : 110);
        const std::string when = got ? dateText(UnlockedAt(t->id)) : std::string(Text(Txt::Locked, lang));
        text(when, rx - 34 - textWidth(when, 18), y + 12, 18, got ? gold : dark);
    }
    // the scroll bar
    if (int(rows.size()) > kVisibleRows) {
        const float h = kRowH * kVisibleRows, th = std::max(40.0f, h * kVisibleRows / float(rows.size()));
        const float ty = kRowsY0 + (h - th) * float(g_list.top) / float(rows.size() - kVisibleRows);
        const uint8_t track[4] = {40, 44, 54, 255}, thumb[4] = {110, 118, 136, 255};
        box(kPanelX1 - 26, kRowsY0, kPanelX1 - 18, kRowsY0 + h, 4, track);
        box(kPanelX1 - 26, ty, kPanelX1 - 18, ty + th, 4, thumb);
    }
    // the footer: the sync state (or the missing data note) and Back
    rect(kPanelX0 + 20, kPanelY1 - 58, kPanelX1 - 20, kPanelY1 - 56, sep);
    std::string note;
    if (!HaveData()) note = Text(Txt::NoData, lang);
    else switch (Sync()) {
        case SyncState::Synced: note = Text(Txt::Synced, lang); break;
        case SyncState::Syncing: note = Text(Txt::Syncing, lang); break;
        case SyncState::Pending: note = Text(Txt::Pending, lang); break;
        case SyncState::Failed: note = Text(Txt::Failed, lang); break;
        case SyncState::SignedOut: note = Text(Txt::SignedOut, lang); break;
        default: note = Text(Txt::Local, lang); break;
        }
    const std::string back = std::string("\xe1\x80\x87 ") + Text(Txt::Back, lang);   // (U+1007: the Circle glyph of the GUI fonts)
    const float bw = textWidth(back, 22), bx = kPanelX1 - 32 - bw, by = kPanelY1 - 44;
    g_list.bx0 = bx - 12, g_list.by0 = by - 8, g_list.bx1 = bx + bw + 12, g_list.by1 = by + 34;
    text(fit(note, 18, bx - kPanelX0 - 70), kPanelX0 + 30, by + 3, 18, dark);
    text(back, bx, by, 22, white);
    r.End();
}

} // namespace ape::trophies
