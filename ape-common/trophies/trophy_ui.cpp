// The trophy UI (trophies.h): the unlock popup and the Trophies list, drawn in the GUI pass with the game's own font.
// The popup's look is ours, after the PS3's notification: a dark rounded box at the top right with the trophy's icon, the
// grade cup and its name, sliding in from the screen's edge. The list is trophy_page.cpp's.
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
#include "trophy_page.h"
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
// a white picture whose alpha is the mask (trophy_page.h): a box's round corner, the grade cup, tinted when drawn
const Tex& maskTexture(Tex& t, const std::vector<uint8_t>& mask, int n) {
    if (!t.h) {
        std::vector<uint8_t> px(mask.size() * 4, 255);
        for (size_t i = 0; i < mask.size(); ++i) px[i * 4 + 3] = mask[i];
        t = makeTexture(n, n, px.data());
    }
    return t;
}
const Tex& round() { return g_round.h ? g_round : maskTexture(g_round, page::cornerMask(32), 32); }
const Tex& cup() { return g_cup.h ? g_cup : maskTexture(g_cup, page::cupMask(64), 64); }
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
void drawCup(Grade g, float x, float y, float size, uint8_t a) {
    const page::Colour c = page::gradeColour(g, a);
    gui::DrawRect(cup().h, x, y, x + size, y + size, &c.r);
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
std::string L() { return Language(); }

// ---------------------------------------------------------------- the popup
struct Popup {
    int id;
    float t;
};
std::deque<Popup> g_popups;
constexpr float kIn = 0.35f, kHold = 4.0f, kOut = 0.35f;

// ---------------------------------------------------------------- the list (trophy_page.h), drawn with ape gui
float g_repeat = 0;   // (the direction keys')
int g_held = 0;

class GuiPainter final : public page::Painter {
public:
    void rect(float x0, float y0, float x1, float y1, page::Colour c) override { detail::rect(x0, y0, x1, y1, &c.r); }
    void box(float x0, float y0, float x1, float y1, float radius, page::Colour c) override { detail::box(x0, y0, x1, y1, radius, &c.r); }
    void text(const std::string& s, float x, float y, float size, page::Colour c) override { detail::text(s, x, y, size, &c.r); }
    float width(const std::string& s, float size) override { return textWidth(s, size); }
    void cup(Grade g, float x, float y, float size, uint8_t alpha) override { drawCup(g, x, y, size, alpha); }
    void icon(const Trophy& t, bool earned, float x, float y, float size) override { drawIcon(&t, earned, x, y, size, 255); }
    float setPicture(float x, float y, float w, float h) override {
        const Tex* t = detail::icon(SetIconFile());
        const uint8_t white[4] = {255, 255, 255, 255};
        if (t) gui::DrawRect(t->h, x, y, x + w, y + h, white);
        return t ? w : 0;
    }
    float back(float x, float y, float size, bool draw) override {
        const std::string sign = "\xe1\x80\x87 ";   // (U+1007: the Circle glyph of the GUI fonts)
        const uint8_t white[4] = {255, 255, 255, 255};
        if (draw) detail::text(sign, x, y, size, white);
        return textWidth(sign, size);
    }
};
} // namespace

void QueuePopup(int id) {
    if (g_popups.size() < 64) g_popups.push_back({id, 0});
}
void PopupFrame(float dt) {
    if (g_popups.empty()) return;
    g_popups.front().t += std::min(dt, 0.1f);
    if (g_popups.front().t >= kIn + kHold + kOut) {
        g_popups.pop_front();
        if (g_popups.empty() && !page::isOpen()) releaseIcons();
    }
}
void ClearPopups() { g_popups.clear(); }
void ReleaseUi() {
    g_popups.clear();
    page::close();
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
    page::open();
    g_repeat = 0, g_held = 0;
}
void List_Close() {
    page::close();
    if (g_popups.empty()) releaseIcons();
}
bool List_IsOpen() { return page::isOpen(); }
void List_Focus(int row) { page::focus(row); }

bool List_Update(float dt, uint32_t pressed, uint32_t held, const ape::MouseState* mouse) {
    if (!page::isOpen()) return false;
    if (pressed & (ape::Pad_Circle | ape::Pad_Triangle | ape::Pad_Start)) {
        List_Close();
        return false;
    }
    // up / down with the menus' repeat (0.4 s, then every 0.08 s)
    const int dir = (held & ape::Pad_Up) ? -1 : (held & ape::Pad_Down) ? 1 : 0;
    int move = 0;
    if (pressed & ape::Pad_Up) move = -1, g_repeat = 0.4f;
    else if (pressed & ape::Pad_Down) move = 1, g_repeat = 0.4f;
    else if (dir && dir == g_held && (g_repeat -= dt) <= 0) move = dir, g_repeat = 0.08f;
    g_held = dir;
    if (pressed & ape::Pad_L1) move = -page::kVisibleRows;
    if (pressed & ape::Pad_R1) move = page::kVisibleRows;
    if (move) page::move(move);
    if (mouse && mouse->x >= 0) {
        const ape::MouseState& m = *mouse;
        if (!page::pointer({float(m.x), float(m.y), m.moved, m.leftHeld, m.clicked, m.rightClicked, int(m.scroll)})) {
            List_Close();
            return false;
        }
    }
    return true;
}

void List_Draw() {
    if (!page::isOpen() || !textReady()) return;
    page::Room room;
    gui::ScreenRect(&room.left, &room.top, &room.right, &room.bottom);
    gui::GuiRenderer& r = gui::Renderer();
    r.Begin();
    GuiPainter painter;
    page::draw(painter, room);
    r.End();
}

} // namespace ape::trophies
