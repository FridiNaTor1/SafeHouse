// The shared co-op pieces (platform/coop.h): the split-screen layouts on the common screen shapes, the seats'
// "press a button to join", the settings' round trip, the off-screen arrows.
#include "coop.h"

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>

using namespace cane::coop;

namespace {
int failures = 0;
void check(bool ok, const std::string& what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what.c_str());
        ++failures;
    }
}
bool overlaps(const Rect& a, const Rect& b) {
    return !a.empty() && !b.empty() && a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
}
bool inside(const Rect& r, int w, int h) { return r.x >= 0 && r.y >= 0 && r.x + r.w <= w && r.y + r.h <= h; }

void checkLayout(int n, int w, int h, int colsWant, int rowsWant, const char* name) {
    const Layout l = layoutViews(n, w, h);
    const std::string tag = std::string(name) + " " + std::to_string(n) + "p";
    check(l.cviews == n, tag + ": view count");
    check(l.cols == colsWant && l.rows == rowsWant, tag + ": grid " + std::to_string(l.cols) + "x" + std::to_string(l.rows));
    for (int i = 0; i < n; ++i) {
        const Rect& v = l.aview[size_t(i)];
        check(inside(v, w, h), tag + ": view inside the picture");
        check(v.w == l.aview[0].w && v.h == l.aview[0].h, tag + ": every view the same size");
        for (int j = i + 1; j < n; ++j) check(!overlaps(v, l.aview[size_t(j)]), tag + ": views apart");
        check(!overlaps(v, l.bar), tag + ": the bar outside the views");
        for (const Rect& d : l.adivider) check(!overlaps(v, d), tag + ": the dividers outside the views");
    }
    if (n > 1) check(!l.bar.empty() && inside(l.bar, w, h), tag + ": a shared bar");
    if (n == 3 && l.cols * l.rows == 4) check(!l.spare.empty() && !overlaps(l.spare, l.aview[0]), tag + ": the spare cell");
    // (the views use the picture: at least 85 % of it)
    long area = 0;
    for (int i = 0; i < n; ++i) area += long(l.aview[size_t(i)].w) * l.aview[size_t(i)].h;
    if (!(n == 3 && l.cols * l.rows == 4)) check(area >= long(w) * h * 85 / 100, tag + ": the views fill the picture");
}
}  // namespace

int main() {
    // one player: the whole picture, no bar
    {
        const Layout l = layoutViews(1, 1920, 1080);
        check(l.aview[0] == (Rect{0, 0, 1920, 1080}) && l.bar.empty() && l.adivider.empty(), "single player: the whole picture");
    }
    // 16:9: two side by side, three and four on 2 x 2
    checkLayout(2, 1920, 1080, 2, 1, "16:9");
    checkLayout(3, 1920, 1080, 2, 2, "16:9");
    checkLayout(4, 1920, 1080, 2, 2, "16:9");
    // 32:9 (the user's monitor): two full 16:9 views, three and four in a row
    checkLayout(2, 5120, 1440, 2, 1, "32:9");
    checkLayout(3, 5120, 1440, 3, 1, "32:9");
    checkLayout(4, 5120, 1440, 4, 1, "32:9");
    {
        const Layout l = layoutViews(2, 5120, 1440);
        const float a = l.aview[0].aspect();
        check(std::fabs(a - 16.0f / 9.0f) < 0.12f, "32:9 two players: each view about 16:9 (" + std::to_string(a) + ")");
        check(l.barPlace == BarPlace::Bottom, "32:9 two players: the bar along the bottom");
    }
    // 21:9, 16:10, 4:3, portrait
    checkLayout(2, 3440, 1440, 2, 1, "21:9");
    checkLayout(4, 1920, 1200, 2, 2, "16:10");
    checkLayout(2, 1024, 768, 1, 2, "4:3");
    checkLayout(2, 1080, 1920, 1, 2, "portrait");
    {
        const Layout l = layoutViews(4, 1920, 1080);
        check(l.barPlace == BarPlace::Middle, "2 x 2: the bar between the rows");
        check(l.bar.y > l.aview[0].y + l.aview[0].h - 1 && l.bar.y + l.bar.h <= l.aview[2].y, "2 x 2: the bar between rows 1 and 2");
        // reading order: P1 top left, P2 top right, P3 bottom left
        check(l.aview[1].x > l.aview[0].x && l.aview[1].y == l.aview[0].y && l.aview[2].y > l.aview[0].y, "2 x 2: reading order");
    }
    {
        LayoutOptions o;
        o.fBar = false;
        const Layout l = layoutViews(4, 1920, 1080, o);
        check(l.bar.empty() && l.adivider.size() == 3, "no bar: the dividers between rows too");
    }
    // tiny pictures do not break
    for (int n = 1; n <= 4; ++n) {
        const Layout l = layoutViews(n, 8, 6);
        for (int i = 0; i < n; ++i) check(l.aview[size_t(i)].w >= 1 && l.aview[size_t(i)].h >= 1, "tiny picture: views exist");
    }
    // seats
    {
        Seats s;
        s.setPlayers(3);
        s.assign(0, gamepadDevice(0, "pad0"));
        check(s.waiting() == 1, "seats: player 2 waits");
        check(s.offer(gamepadDevice(0, "pad0")) == -1, "seats: a seated device takes no second seat");
        check(s.offer(keyboardDevice()) == 1, "seats: the keyboard joins as player 2");
        check(s.offer(gamepadDevice(3, "pad3")) == 2, "seats: a pad joins as player 3");
        check(s.waiting() == -1 && s.offer(gamepadDevice(4, "pad4")) == -1, "seats: no seat left");
        s.disconnected(3);
        check(s.waiting() == 2, "seats: an unplugged pad's seat waits");
        check(s.offer(gamepadDevice(5, "pad3")) == 2, "seats: the same pad (by GUID) takes its seat back");
        s.setPlayers(2);
        check(!s.seated(2) && s.seated(1) && s.players() == 2, "seats: fewer players free the last seats");
        s.setPlayers(4);
        check(s.waiting() == 2, "seats: more players wait for devices");
        check(s.seatOf(keyboardDevice()) == 1 && s.seatOf(gamepadDevice(0)) == 0, "seats: seatOf");
    }
    // settings round trip (in a temporary folder)
    {
        const auto dir = std::filesystem::temp_directory_path() / ("cane-coop-test-" + std::to_string(std::rand()));
        Settings s;
        s.fRemember = true;
        s.players = 3;
        s.acharacter = {1, 2, 0, 3};
        s.viewScalePercent = 75;
        s.fMarkers = false;
        check(saveSettings(dir, s), "settings: saved");
        const Settings r = loadSettings(dir);
        check(r.fRemember && r.players == 3 && r.acharacter[1] == 2 && r.acharacter[3] == 3 && r.viewScalePercent == 75 &&
                  !r.fMarkers && r.fSharedBar,
              "settings: round trip");
        s.fRemember = false;
        saveSettings(dir, s);
        check(loadSettings(dir).players == 1, "settings: not remembered: single player at the next start");
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
        check(loadSettings(dir).players == 1, "settings: no file: single player");
    }
    // off-screen arrows
    {
        EdgeArrow a;
        check(!edgeArrow(0.2f, 0.3f, false, 0.1f, &a), "arrow: on screen, none");
        check(edgeArrow(3.0f, 0.0f, false, 0.1f, &a) && std::fabs(a.x - 0.9f) < 1e-4f && std::fabs(a.rad - 1.5708f) < 1e-3f, "arrow: right edge");
        check(edgeArrow(0.0f, 0.0f, true, 0.1f, &a) && std::fabs(a.y + 0.9f) < 1e-4f, "arrow: behind at the centre: the bottom edge");
    }
    // colours differ
    for (int i = 0; i < kMaxPlayers; ++i)
        for (int j = i + 1; j < kMaxPlayers; ++j) {
            const Colour a = playerColour(i), b = playerColour(j);
            check(std::fabs(a.r - b.r) + std::fabs(a.g - b.g) + std::fabs(a.b - b.b) > 0.5f, "colours: players told apart");
        }
    if (failures) std::printf("%d failure(s)\n", failures);
    else std::printf("coop: all passed\n");
    return failures ? 1 : 0;
}
