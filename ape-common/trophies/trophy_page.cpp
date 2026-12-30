// See trophy_page.h. The look is ours, after the PS3's list: the set's picture and title, the progress and the cups
// got, a row per trophy (picture, name, text, cup, date or "Locked"; a hidden locked trophy shows neither name nor
// text), and at the foot where the trophies are kept.
#include "trophy_page.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "shadownet/shadownet.h"
#include "trophy_ui_internal.h"

namespace ape::trophies::page {
namespace {
using detail::Text;
using detail::Txt;

constexpr float kRowH = 68, kHeader = 150, kRowsH = kRowH * kVisibleRows, kFooter = 58, kGap = 12;
constexpr float kMostWide = 1040, kLeastWide = 620, kTop = 46, kSide = 16;

struct State {
    bool open = false;
    int focus = 0, top = 0;
    float dragY = -1, dragTop = 0;
    bool dragged = false;
    float x0 = 120, x1 = 1160, y0 = kTop, y1 = 674;       // the panel, as last drawn
    float bx0 = 0, by0 = 0, bx1 = 0, by1 = 0;             // the Back hint's box
    float rowsY() const { return y0 + kHeader; }
};
State g;

std::vector<const Trophy*> order() {
    // the set's order (the PS3 list's: by id), the platinum first as on the PS3
    std::vector<const Trophy*> v;
    for (const auto& t : List()) v.push_back(&t);
    std::stable_sort(v.begin(), v.end(), [](const Trophy* a, const Trophy* b) {
        return (a->grade == Grade::Platinum) > (b->grade == Grade::Platinum);
    });
    return v;
}
int lastTop() { return std::max(0, rowCount() - kVisibleRows); }
void clampTop() {
    g.top = std::clamp(g.top, 0, lastTop());
    if (g.focus < g.top) g.top = g.focus;
    if (g.focus >= g.top + kVisibleRows) g.top = g.focus - kVisibleRows + 1;
}
void scrollTo(int top) {
    g.top = std::clamp(top, 0, lastTop());
    g.focus = std::clamp(g.focus, g.top, std::max(g.top, std::min(g.top + kVisibleRows, rowCount()) - 1));
}
void place(const Room& r) {
    const float width = std::clamp(r.freeRight - r.freeLeft - 2 * kSide, kLeastWide, kMostWide), middle = (r.freeLeft + r.freeRight) / 2;
    g.x0 = std::round(middle - width / 2), g.x1 = g.x0 + width;
    g.y0 = std::max(kTop, r.freeTop);
    g.y1 = std::min(g.y0 + kHeader + kRowsH + kGap + kFooter, std::max(r.bottom - 14, g.y0 + kHeader + kRowsH + kFooter));
}

void popLetter(std::string& s) {   // (UTF-8)
    while (!s.empty() && (uint8_t(s.back()) & 0xC0) == 0x80) s.pop_back();
    if (!s.empty()) s.pop_back();
}
// cut at a letter with "..." to fit
std::string fit(Painter& p, const std::string& s, float size, float room) {
    if (p.width(s, size) <= room) return s;
    std::string t = s;
    while (!t.empty()) {
        popLetter(t);
        if (p.width(t + "...", size) <= room) return t + "...";
    }
    return "...";
}
// a line that is too long gets smaller first, down to `least`
void line(Painter& p, const std::string& s, float x, float y, float size, float least, float room, Colour c) {
    const float whole = size;
    while (size > least && p.width(s, size) > room) size -= 1;
    p.text(fit(p, s, size, room), x, y + (whole - size) * 0.6f, size, c);
}
// a trophy's text: a line, or two smaller ones
void lines(Painter& p, const std::string& s, float x, float y, float room, Colour c) {
    if (p.width(s, 18) <= room) return p.text(s, x, y, 18, c);
    constexpr float kSmall = 15;
    size_t cut = 0;   // (at the last space that fits; a language without spaces: at the last letter)
    std::string first;
    for (size_t i = 0; i < s.size();) {
        size_t n = 1;
        while (i + n < s.size() && (uint8_t(s[i + n]) & 0xC0) == 0x80) ++n;
        first.append(s, i, n);
        i += n;
        if (p.width(first, kSmall) > room) break;
        if (i == s.size() || s[i] == ' ' || (n > 1 && uint8_t(s[i - n]) >= 0xE3)) cut = i;
    }
    if (!cut || cut == s.size()) return p.text(fit(p, s, kSmall, room), x, y + 1, kSmall, c);
    p.text(s.substr(0, cut), x, y - 4, kSmall, c);
    p.text(fit(p, s.substr(s[cut] == ' ' ? cut + 1 : cut), kSmall, room), x, y + 13, kSmall, c);
}
std::string note(const std::string& lang) {
    if (!HaveData()) return Text(Txt::NoData, lang);
    switch (Sync()) {
    case SyncState::Synced: return Text(Txt::Synced, lang);
    case SyncState::Syncing: return Text(Txt::Syncing, lang);
    case SyncState::Pending: return Text(Txt::Pending, lang);
    case SyncState::Failed: return Text(Txt::Failed, lang);
    case SyncState::SignedOut: return Text(Txt::SignedOut, lang);
    default: return Text(Txt::Local, lang);
    }
}
}  // namespace

void open() {
    const State old = g;
    g = {};
    g.x0 = old.x0, g.x1 = old.x1, g.y0 = old.y0, g.y1 = old.y1;
    g.open = true;
}
void close() { g.open = false; }
bool isOpen() { return g.open; }
int rowCount() { return int(List().size()); }
int top() { return g.top; }
void focus(int row) {
    g.focus = std::clamp(row, 0, std::max(0, rowCount() - 1));
    clampTop();
}
bool move(int rows) {
    const int old = g.focus;
    focus(g.focus + rows);
    return g.focus != old;
}

bool pointer(const Pointer& p) {
    if (p.back) {
        close();
        return false;
    }
    if (p.wheel) scrollTo(g.top - p.wheel);
    const bool overRows = p.x >= g.x0 && p.x < g.x1 && p.y >= g.rowsY() && p.y < g.rowsY() + kRowsH;
    const int row = std::min(rowCount() - 1, g.top + int((p.y - g.rowsY()) / kRowH));
    // a drag (touch or mouse) scrolls the rows; a tap or click on the Back hint closes
    if (p.held) {
        if (g.dragY < 0 && overRows) g.dragY = p.y, g.dragTop = float(g.top), g.dragged = false;
        if (g.dragY >= 0) {
            const float d = (g.dragY - p.y) / kRowH;
            if (std::fabs(d) > 0.25f) g.dragged = true;
            if (g.dragged) scrollTo(int(std::lround(g.dragTop + d)));
        }
    } else {
        g.dragY = -1;
    }
    if (overRows && p.moved && !p.held) g.focus = row;
    if (p.clicked && !g.dragged) {
        if (p.x >= g.bx0 && p.x < g.bx1 && p.y >= g.by0 && p.y < g.by1) {
            close();
            return false;
        }
        if (overRows) g.focus = row;
    }
    if (!p.held) g.dragged = false;
    return true;
}

void draw(Painter& p, const Room& room) {
    if (!g.open) return;
    const std::string lang = Language();
    place(room);
    const float x0 = g.x0, x1 = g.x1, y0 = g.y0, y1 = g.y1;
    constexpr Colour dim{0, 0, 0, 200}, panel{20, 22, 28, 244}, edge{70, 76, 90, 255}, white{255, 255, 255, 255}, grey{170, 176, 188, 255},
        dark{120, 126, 138, 255}, gold{240, 210, 120, 255}, separator{56, 60, 72, 255}, selected{44, 60, 86, 255};
    p.rect(room.left, room.top, room.right, room.bottom, dim);
    p.box(x0 - 2, y0 - 2, x1 + 2, y1 + 2, 22, edge);
    p.box(x0, y0, x1, y1, 20, panel);
    // the header: the set's picture (an install's ICON0, 320 x 176, or the platinum's), "Trophies", the set's title, the progress and the cups
    float hx = x0 + 28;
    const float px1 = x1 - 32, px0 = px1 - std::min(270.f, (x1 - x0) * 0.27f);
    if (const float w = p.setPicture(hx, y0 + 24, 200, 110)) hx += w + 20;
    line(p, Text(Txt::Trophies, lang), hx, y0 + 26, 40, 24, px0 - hx - 12, white);
    line(p, Title(), hx, y0 + 76, 22, 16, px0 - hx - 12, grey);
    const int earned = EarnedCount(), total = std::max(1, Count());
    const std::string count = std::to_string(earned) + " / " + std::to_string(Count()), percent = std::to_string(earned * 100 / total) + "%";
    p.text(percent, px1 - p.width(percent, 40), y0 + 22, 40, white);
    p.text(count, px0, y0 + 36, 22, grey);
    p.box(px0, y0 + 74, px1, y0 + 84, 5, {48, 52, 62, 255});
    if (earned) p.box(px0, y0 + 74, px0 + std::max(10.f, (px1 - px0) * float(earned) / float(total)), y0 + 84, 5, {72, 150, 230, 255});
    int all[4] = {}, got[4] = {};
    for (const auto& t : List()) ++all[int(t.grade)], got[int(t.grade)] += Unlocked(t.id) ? 1 : 0;
    for (int i = 3; i >= 0; --i) {
        if (!all[i]) continue;
        p.cup(Grade(i), hx, y0 + 106, 26, 255);
        const std::string s = std::to_string(got[i]) + "/" + std::to_string(all[i]);
        p.text(s, hx + 30, y0 + 108, 21, grey);
        hx += 30 + p.width(s, 21) + 26;
    }
    p.rect(x0 + 20, g.rowsY() - 12, x1 - 20, g.rowsY() - 10, separator);
    // the rows
    const auto rows = order();
    clampTop();
    for (int i = 0; i < kVisibleRows && g.top + i < int(rows.size()); ++i) {
        const Trophy& t = *rows[size_t(g.top + i)];
        const bool have = Unlocked(t.id), secret = t.hidden && !have;
        const float y = g.rowsY() + kRowH * float(i);
        if (g.top + i == g.focus) p.box(x0 + 16, y + 1, x1 - 34, y + kRowH - 3, 10, selected);
        p.icon(t, have, x0 + 28, y + 6, kRowH - 14);
        const float cx = x1 - 82, nx = x0 + 32 + kRowH;
        const std::string when = have ? shadownet::formatTime(UnlockedAt(t.id)) : std::string(Text(Txt::Locked, lang));
        const float wx = cx - 8 - p.width(when, 18);
        std::string name = secret ? std::string(Text(Txt::Hidden, lang)) : Name(t);
        if (name.empty()) name = std::string(Text(Txt::Trophies, lang)) + " #" + std::to_string(t.id);
        line(p, name, nx, y + 8, 24, 17, wx - 16 - nx, have ? white : grey);
        if (!secret) lines(p, Detail(t), nx, y + 38, x1 - 50 - nx, have ? grey : dark);
        p.cup(t.grade, cx, y + 8, 26, have ? 255 : 110);
        p.text(when, wx, y + 12, 18, have ? gold : dark);
    }
    if (int(rows.size()) > kVisibleRows) {   // the scroll bar
        const float h = std::max(40.f, kRowsH * kVisibleRows / float(rows.size())), y = g.rowsY() + (kRowsH - h) * float(g.top) / float(lastTop());
        p.box(x1 - 26, g.rowsY(), x1 - 18, g.rowsY() + kRowsH, 4, {40, 44, 54, 255});
        p.box(x1 - 26, y, x1 - 18, y + h, 4, {110, 118, 136, 255});
    }
    // the foot: where the trophies are kept, and Back
    p.rect(x0 + 20, y1 - kFooter, x1 - 20, y1 - kFooter + 2, separator);
    const std::string word = Text(Txt::Back, lang);
    const float sign = p.back(0, 0, 22, false), bx = x1 - 32 - sign - p.width(word, 22), by = y1 - 44;
    g.bx0 = bx - 24, g.by0 = by - 16, g.bx1 = x1, g.by1 = y1;   // (a fingertip's size: the corner)
    p.back(bx, by, 22, true);
    p.text(word, bx + sign, by, 22, white);
    // (a long note: two lines)
    const float wide = bx - x0 - 60;
    lines(p, note(lang), x0 + 30, by + 3, wide, dark);
}

void drawEvery(Painter& p, const Room& room) {
    const State old = g;
    for (g.top = 0;; g.top += kVisibleRows) {
        g.focus = g.top;
        draw(p, room);
        if (g.top >= lastTop()) break;
    }
    g.focus = old.focus, g.top = old.top;
}

std::vector<uint8_t> cornerMask(int n) {
    std::vector<uint8_t> mask;
    const float r = float(n);
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x)
            mask.push_back(uint8_t(std::clamp(r - std::hypot(r - float(x) - 0.5f, r - float(y) - 0.5f), 0.f, 1.f) * 255));
    return mask;
}
std::vector<uint8_t> cupMask(int n) {
    auto inside = [](float x, float y) {   // on 64 x 64
        // bowl: a half ellipse from y 8 to 36, x 16..48
        if (y >= 8 && y <= 36) {
            const float ny = (y - 8) / 28;
            if (std::fabs(x - 32) <= 16 * std::sqrt(std::max(0.f, 1 - ny * ny))) return true;
        }
        // handles: rings left and right
        for (float cx : {14.f, 50.f}) {
            const float d = std::hypot(x - cx, y - 18);
            if (d >= 5 && d <= 9 && std::fabs(x - 32) > 14) return true;
        }
        return (y >= 34 && y <= 46 && std::fabs(x - 32) <= 4) ||    // stem
               (y >= 45 && y <= 50 && std::fabs(x - 32) <= 11) ||   // collar
               (y >= 50 && y <= 57 && std::fabs(x - 32) <= 16);     // base
    };
    std::vector<uint8_t> mask;
    constexpr int kSub = 4;   // (samples a side in a pixel)
    const float step = 64.f / float(n);
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            int hits = 0;
            for (int k = 0; k < kSub * kSub; ++k)
                hits += inside((float(x) + (float(k % kSub) + 0.5f) / kSub) * step, (float(y) + (float(k / kSub) + 0.5f) / kSub) * step);
            mask.push_back(uint8_t(hits * 255 / (kSub * kSub)));
        }
    return mask;
}
Colour gradeColour(Grade grade, uint8_t alpha) {
    static constexpr uint8_t c[4][3] = {{205, 127, 50}, {200, 205, 214}, {240, 196, 48}, {150, 196, 236}};
    const int i = int(grade);
    return {c[i][0], c[i][1], c[i][2], alpha};
}

}  // namespace ape::trophies::page
