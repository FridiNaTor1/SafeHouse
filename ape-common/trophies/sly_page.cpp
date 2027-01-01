// The Trophies page of Sly 1, 2 and 3 (sly_trophies.h, trophy_page.h): every text, icon and shape of the page is a piece
// of one picture, made on a worker when the page opens; a frame is then about a hundred rectangles out of it.
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>
#include <set>

#include "shadownet/tasks.h"
#include "sly_paint.h"
#include "sly_trophies.h"
#include "trophies.h"
#include "trophy_fonts.h"
#include "trophy_page.h"
#include "trophy_ui_internal.h"

namespace cane::trophies {
namespace {
namespace list = ape::trophies::page;
using ape::trophies::Grade;
using ape::trophies::Trophy;
using list::Colour;

constexpr float kEm = 0.78f, kBaseline = 0.80f, kTextHeight = 1.16f;   // of a line's size
constexpr float kTouchSide = 330, kTouchTop = 84;
constexpr float kSign = 30;                                           // the Back button's sign with its space

struct Piece {   // what a part of the picture shows
    enum Kind { White, Corner, Cup, Icon, Text } kind = White;
    int w = 0, h = 0;      // pixels on the screen
    int id = 0;            // Icon
    float size = 0;        // Text: pixels a line
    std::string text;
};
struct Cell {
    float u0, v0, u1, v1;
};
struct Atlas {
    int w = 0, h = 0;
    std::vector<uint8_t> rgba;
    std::map<std::string, Cell> cells;
};

paint::Picture make(const Piece& p, float quality, const paint::Picture& sheet) {
    using namespace paint;
    const int w = std::max(1, int(std::ceil(float(p.w) * quality))), h = std::max(1, int(std::ceil(float(p.h) * quality)));
    auto white = [&](int width, int height, auto alpha) {
        Picture out{width, height, std::vector<uint8_t>(size_t(width) * size_t(height) * 4, 255)};
        for (size_t i = 0; i < out.rgba.size() / 4; ++i) out.rgba[i * 4 + 3] = alpha(i);
        return out;
    };
    switch (p.kind) {
    case Piece::White: return white(2, 2, [](size_t) { return uint8_t(255); });
    case Piece::Corner: return white(w, w, [m = list::cornerMask(w)](size_t i) { return m[i]; });
    case Piece::Cup: return white(w, w, [m = list::cupMask(w)](size_t i) { return m[i]; });
    case Piece::Icon: {
        const int n = std::min(w, kSheetCell);
        Canvas c(n, n);
        icon(c, sheet, p.id, 0, 0, float(n));
        return c.finish();
    }
    case Piece::Text: {
        Canvas c(w, h);
        draw(c, codepoints(p.text), 1, p.size * quality * kBaseline, p.size * quality * kEm, {1, 1, 1, 1});
        return white(w, h, [&c](size_t i) { return uint8_t(std::lround(std::clamp(c.p[i * 4 + 3], 0.f, 1.f) * 255)); });
    }
    }
    return {};
}

// All the pieces in rows of one picture, each with its edge once more around it (for the filter). What does not fit in
// 4096 x 4096 is made a little smaller.
Atlas bake(const std::map<std::string, Piece>& pieces, const std::string& game) {
    if (!paint::fontsReady()) return {};
    const cane::trophies::Set data = SetOf(game);
    const paint::Picture sheet = paint::decode(data.sheet, data.sheetSize);
    constexpr int kMost = 4096, kEdge = 2;
    for (float quality = 1; quality > 0.2f; quality *= 0.85f) {
        std::vector<std::pair<std::string, paint::Picture>> made;
        int width = 2048;
        for (const auto& [key, piece] : pieces) {
            made.emplace_back(key, make(piece, quality, sheet));
            width = std::max(width, (made.back().second.w + kEdge + 63) / 64 * 64);
        }
        std::stable_sort(made.begin(), made.end(), [](const auto& a, const auto& b) { return a.second.h > b.second.h; });
        std::vector<std::pair<int, int>> at;
        int x = 0, y = 0, row = 0;
        for (const auto& [key, m] : made) {
            if (x + m.w + kEdge > width) x = 0, y += row, row = 0;
            at.emplace_back(x + 1, y + 1);
            x += m.w + kEdge, row = std::max(row, m.h + kEdge);
        }
        const int height = (y + row + 63) / 64 * 64;
        if (width > kMost || height > kMost) continue;
        Atlas a;
        a.w = width, a.h = height;
        a.rgba.resize(size_t(width) * size_t(height) * 4);
        for (size_t i = 0; i < made.size(); ++i) {
            const paint::Picture& m = made[i].second;
            const auto [mx, my] = at[i];
            if (m.w > 0 && m.h > 0)
                for (int j = -1; j <= m.h; ++j)
                    for (int k = -1; k <= m.w; ++k) {
                        const uint8_t* from = &m.rgba[(size_t(std::clamp(j, 0, m.h - 1)) * size_t(m.w) + size_t(std::clamp(k, 0, m.w - 1))) * 4];
                        std::copy(from, from + 4, &a.rgba[(size_t(my + j) * size_t(width) + size_t(mx + k)) * 4]);
                    }
            const float fw = float(width), fh = float(height);
            a.cells[made[i].first] = {float(mx) / fw, float(my) / fh, float(mx + m.w) / fw, float(my + m.h) / fh};
        }
        return a;
    }
    return {};
}

struct PageState {
    shadownet::Task<Atlas> task;
    Atlas atlas;
    std::map<std::string, Piece> pieces;                       // asked for
    std::map<std::pair<std::string, int>, float> widths;       // of texts, in pixels, by size in units * 4
    int width = 0, height = 0;                                 // the picture it was made for
    bool touch = false, failed = false;
    unsigned serial = 0;
    page::Drawing drawing;
};
PageState& P() {
    static PageState s;
    return s;
}

// Units to pixels, and what is drawn to pieces of the picture; without quads only the pieces are noted.
class PiecePainter final : public list::Painter {
public:
    PiecePainter(float unit, std::vector<page::Quad>* quads) : k(unit), quads(quads) {}
    bool missing = false;

    void rect(float x0, float y0, float x1, float y1, Colour c) override { plain(px(x0), px(y0), px(x1), px(y1), c); }
    void box(float x0, float y0, float x1, float y1, float radius, Colour c) override {
        x0 = px(x0), y0 = px(y0), x1 = px(x1), y1 = px(y1);
        const float r = std::floor(std::min({radius * k, (x1 - x0) / 2, (y1 - y0) / 2}));
        if (r < 1) return plain(x0, y0, x1, y1, c);
        plain(x0 + r, y0, x1 - r, y1, c);
        plain(x0, y0 + r, x0 + r, y1 - r, c);
        plain(x1 - r, y0 + r, x1, y1 - r, c);
        const Cell* q = piece("corner" + std::to_string(int(r)), {Piece::Corner, int(r), int(r)});
        if (!q) return;
        add(x0, y0, x0 + r, y0 + r, *q, c);
        add(x1 - r, y0, x1, y0 + r, {q->u1, q->v0, q->u0, q->v1}, c);
        add(x0, y1 - r, x0 + r, y1, {q->u0, q->v1, q->u1, q->v0}, c);
        add(x1 - r, y1 - r, x1, y1, {q->u1, q->v1, q->u0, q->v0}, c);
    }
    void text(const std::string& s, float x, float y, float size, Colour c) override {
        if (s.empty()) return;
        const int w = int(std::ceil(width(s, size) * k)) + 3, h = int(std::ceil(size * k * kTextHeight));
        if (const Cell* q = piece("t" + std::to_string(int(size * 4)) + " " + s, {Piece::Text, w, h, 0, size * k, s}))
            add(px(x) - 1, px(y), px(x) - 1 + float(w), px(y) + float(h), *q, c);
    }
    float width(const std::string& s, float size) override {
        float& w = P().widths.try_emplace({s, int(size * 4)}, -1.f).first->second;
        if (w < 0) w = paint::widthOf(paint::codepoints(s), size * k * kEm);
        return w / k;
    }
    void cup(Grade g, float x, float y, float size, uint8_t alpha) override { square("cup", {Piece::Cup}, x, y, size, list::gradeColour(g, alpha)); }
    void icon(const Trophy& t, bool earned, float x, float y, float size) override {
        if (t.hidden && !earned) {
            box(x, y, x + size, y + size, size * 0.12f, {60, 64, 74, 255});
            const float mark = size * 0.7f;
            text("?", x + (size - width("?", mark)) / 2, y + size * 0.12f, mark, {170, 176, 190, 255});
            return;
        }
        square("i" + std::to_string(t.id), {Piece::Icon, 0, 0, t.id}, x, y, size, earned ? Colour{255, 255, 255, 255} : Colour{96, 96, 104, 255});
    }
    // the picture of the platinum trophy, which stands for the whole set
    float setPicture(float x, float y, float, float h) override {
        for (const auto& t : ape::trophies::List())
            if (t.grade == Grade::Platinum) {
                square("set", {Piece::Icon, 0, 0, t.id}, x, y, h, {255, 255, 255, 255});
                return h;
            }
        return 0;
    }
    float back(float x, float y, float size, bool draw) override {
        if (draw && quads) quads->push_back({px(x), px(y), px(x + size), px(y + size), 0, 0, 1, 1, {255, 255, 255, 255}, true});
        return kSign;
    }

private:
    const float k;
    std::vector<page::Quad>* const quads;

    float px(float units) const { return std::round(units * k); }
    void square(const std::string& name, Piece p, float x, float y, float size, Colour c) {
        const float x0 = px(x), y0 = px(y), n = std::max(1.f, px(size));
        p.w = p.h = int(n);
        if (const Cell* q = piece(name + "/" + std::to_string(p.w), p)) add(x0, y0, x0 + n, y0 + n, *q, c);
    }
    void plain(float x0, float y0, float x1, float y1, Colour c) {
        const Cell* q = piece("white", {});
        if (!q || x1 <= x0 || y1 <= y0) return;
        const float u = (q->u0 + q->u1) / 2, v = (q->v0 + q->v1) / 2;
        add(x0, y0, x1, y1, {u, v, u, v}, c);
    }
    void add(float x0, float y0, float x1, float y1, const Cell& q, Colour c) {
        quads->push_back({x0, y0, x1, y1, q.u0, q.v0, q.u1, q.v1, {c.r, c.g, c.b, c.a}, false});
    }
    const Cell* piece(const std::string& key, const Piece& p) {
        PageState& s = P();
        if (!quads) {
            s.pieces.try_emplace(key, p);
            return nullptr;
        }
        const auto it = s.atlas.cells.find(key);
        if (it != s.atlas.cells.end()) return &it->second;
        missing = true;
        return nullptr;
    }
};
}  // namespace

namespace page {
std::string Label() { return ape::trophies::detail::Text(ape::trophies::detail::Txt::Trophies, ape::trophies::Language()); }
bool IsOpen() { return list::isOpen(); }
void Open() {
    if (Started()) list::open();
}
void Close() {
    list::close();
    const unsigned serial = P().serial;
    P() = {};
    P().serial = serial;   // (goes on: a game may still have the last picture's texture)
}

Did Update(float dt, const Input& in) {
    if (!IsOpen()) return Did::Closed;
    detail::Tick(dt);
    const PageState& s = P();
    bool open = !in.close;
    if (open && in.pointer && s.height > 0) {
        const float k = 720.f / float(s.height);
        open = list::pointer({in.x * k, in.y * k, in.moved, in.held, in.clicked, false, in.wheel});
    }
    if (!open) {
        Close();
        return Did::Closed;
    }
    return in.move && list::move(in.move) ? Did::Moved : Did::Nothing;
}

const Drawing* Draw(int width, int height, bool touch) {
    PageState& s = P();
    if (!IsOpen() || width <= 0 || height <= 0) return nullptr;
    const float k = float(height) / 720.f;
    list::Room room;
    room.right = room.freeRight = float(width) / k;
    // (the on-screen buttons, platform/touch_layout.h: they reach .44 of the height from the sides, Select and Start .11
    // from the top; SLY2N_TOUCHPANEL=1, platform/touch_panel.h: the same page on the desktop, for pictures)
    static const bool test = std::getenv("SLY2N_TOUCHPANEL") != nullptr;
    touch = touch || test;
    if (touch) room.freeLeft = kTouchSide, room.freeRight = room.right - kTouchSide, room.freeTop = kTouchTop;
    auto ask = [&] {
        s.pieces.clear();
        PiecePainter all(k, nullptr);
        list::drawEvery(all, room);
        s.task.start([pieces = s.pieces, game = detail::Game()] { return bake(pieces, game); });
    };
    if (s.width != width || s.height != height || s.touch != touch) {
        s.width = width, s.height = height, s.touch = touch;
        s.widths.clear();
        s.atlas = {};
        s.failed = false;
        ask();
    }
    if (s.task.ready()) {
        s.atlas = s.task.take();
        s.failed = s.atlas.rgba.empty();
        ++s.serial;
    }
    if (s.atlas.rgba.empty()) return nullptr;
    s.drawing.quads.clear();
    PiecePainter painter(k, &s.drawing.quads);
    list::draw(painter, room);
    if (painter.missing && s.task.idle() && !s.failed) ask();   // (another line at the foot, a trophy just got from the account)
    s.drawing.rgba = s.atlas.rgba.data();
    s.drawing.width = s.atlas.w, s.drawing.height = s.atlas.h;
    s.drawing.serial = s.serial;
    return &s.drawing;
}
}  // namespace page
}  // namespace cane::trophies
