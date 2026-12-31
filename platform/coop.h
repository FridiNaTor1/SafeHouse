#pragma once
// Local split-screen co-op: the parts every SafeHouse game shares (Sly 2 first; Sly 1 and Sly 4 follow the same
// design, docs/COOP.md). Header-only and without GLFW or any game type, so the launcher, the tests and every game can
// use it; the GLFW device polling is coop_glfw.h, the debug menu's Co-Op page coop_menu.h.
//
//  - Layout: where each player's view, the shared HUD bar and the dividers go on a picture of any size (16:9, 21:9,
//    32:9, 4:3, portrait): every view the same size (a renderer can keep one set of targets for all of them), the grid
//    chosen per aspect so each view stays near a normal TV shape.
//  - Seats: which device (the keyboard + mouse, or one gamepad) each player plays with, and the "press any button to
//    join" assignment.
//  - Settings: the session's co-op choice, optionally remembered across restarts (<user dir>/Co-Op.ini).
//  - The players' colours (the markers over the characters, the HUD frames, the menu rows).
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "settings_ini.h"

namespace cane::coop {

inline constexpr int kMaxPlayers = 4;

// ------------------------------------------------------------------------------------------------ the layout
// Pixels, origin at the picture's top left (y down). w == 0: none.
struct Rect {
    int x = 0, y = 0, w = 0, h = 0;
    bool empty() const { return w <= 0 || h <= 0; }
    float aspect() const { return h > 0 ? float(w) / float(h) : 1.0f; }
    bool contains(int px, int py) const { return px >= x && py >= y && px < x + w && py < y + h; }
    // The same rectangle with y up from the bottom of a picture dyPicture high (GL viewports)
    Rect flippedY(int dyPicture) const { return Rect{x, dyPicture - y - h, w, h}; }
    bool operator==(const Rect& o) const { return x == o.x && y == o.y && w == o.w && h == o.h; }
};

enum class BarPlace : uint8_t { None, Bottom, Middle };

struct Layout {
    int cviews = 1;                       // the player views (1 .. 4)
    int cols = 1, rows = 1;               // their grid
    std::array<Rect, kMaxPlayers> aview{};   // player i's view
    Rect bar;                             // the shared HUD bar (coins, bottles, the objective); empty with one view
    BarPlace barPlace = BarPlace::None;
    Rect spare;                           // the grid's unused cell (3 players on a 2 x 2 grid): the team panel
    std::vector<Rect> adivider;           // the thin lines between views (drawn in the bar's colour)
};

struct LayoutOptions {
    // the shared bar's height as a share of the picture's height (at least minBarPx)
    float barShare = 0.06f;
    int minBarPx = 18;
    // the dividers between columns (and between rows without the bar), a share of the height (at least 2 px)
    float dividerShare = 0.004f;
    // the view shape the grid aims at: between 4:3 (the game's own) and 16:9 (today's TVs); each candidate grid is
    // scored by how far (in log) its views are from it, ties to more columns
    float targetAspect = 1.54f;
    // false: no bar (each view then has the shared counters in its own HUD); the dividers stay
    bool fBar = true;
};

// The grids tried for n players: {cols, rows}.
inline std::vector<std::array<int, 2>> gridCandidates(int n) {
    switch (n) {
    case 1: return {{1, 1}};
    case 2: return {{2, 1}, {1, 2}};
    case 3: return {{3, 1}, {1, 3}, {2, 2}};
    default: return {{4, 1}, {1, 4}, {2, 2}};
    }
}

namespace detail {
// Splits `total` pixels into `c` equal parts with `gap` pixels between them: the part's size (the rest, a few pixels,
// goes to the outer edges so every part is the same size).
inline int partSize(int total, int c, int gap) { return c > 0 ? std::max(1, (total - gap * (c - 1)) / c) : total; }
}  // namespace detail

// The views of `cplayers` (clamped to 1..4) on a picture width x height.
inline Layout layoutViews(int cplayers, int width, int height, const LayoutOptions& o = {}) {
    Layout l;
    width = std::max(1, width);
    height = std::max(1, height);
    const int n = std::clamp(cplayers, 1, kMaxPlayers);
    l.cviews = n;
    if (n == 1) {
        l.aview[0] = Rect{0, 0, width, height};
        return l;
    }
    const int divider = std::max(2, int(std::lround(float(height) * o.dividerShare)));
    const int barH = o.fBar ? std::max(o.minBarPx, int(std::lround(float(height) * o.barShare))) : 0;
    // the best grid: each candidate's view shape against the target (the bar's and the dividers' room left out)
    float best = 1e9f;
    for (const auto& g : gridCandidates(n)) {
        const int cols = g[0], rows = g[1];
        const int gapY = rows > 1 ? (o.fBar ? barH : divider) : 0;
        const int dyRoom = rows > 1 ? height : height - barH;   // (one row: the bar along the bottom)
        const int dx = detail::partSize(width, cols, divider), dy = detail::partSize(dyRoom, rows, gapY);
        const float score = std::fabs(std::log((float(dx) / float(std::max(1, dy))) / o.targetAspect)) - 0.001f * float(cols);
        if (score < best) {
            best = score;
            l.cols = cols;
            l.rows = rows;
        }
    }
    const int gapY = l.rows > 1 ? (o.fBar ? barH : divider) : 0;
    const int dyRoom = l.rows > 1 ? height : height - barH;
    const int dx = detail::partSize(width, l.cols, divider), dy = detail::partSize(dyRoom, l.rows, gapY);
    // centred: the few pixels the equal split leaves go to the outer edges
    const int x0 = (width - (dx * l.cols + divider * (l.cols - 1))) / 2;
    const int y0 = (dyRoom - (dy * l.rows + gapY * (l.rows - 1))) / 2;
    auto cell = [&](int col, int row) {
        return Rect{x0 + col * (dx + divider), y0 + row * (dy + gapY), dx, dy};
    };
    for (int i = 0; i < n; ++i) l.aview[size_t(i)] = cell(i % l.cols, i / l.cols);
    if (n < l.cols * l.rows) l.spare = cell(n % l.cols, n / l.cols);
    // the bar: between the first two rows on a grid, else along the bottom
    if (o.fBar && barH > 0) {
        if (l.rows > 1) {
            l.barPlace = BarPlace::Middle;
            l.bar = Rect{0, y0 + dy, width, gapY};
        } else {
            l.barPlace = BarPlace::Bottom;
            l.bar = Rect{0, height - barH, width, barH};
        }
    }
    // the dividers: between columns (full height of each row), and between rows when there is no bar there
    for (int row = 0; row < l.rows; ++row)
        for (int col = 1; col < l.cols; ++col) {
            const Rect c = cell(col, row);
            l.adivider.push_back(Rect{c.x - divider, c.y, divider, c.h});
        }
    if (l.rows > 1 && !(o.fBar && barH > 0))
        for (int row = 1; row < l.rows; ++row) l.adivider.push_back(Rect{0, cell(0, row).y - gapY, width, gapY});
    return l;
}

// ------------------------------------------------------------------------------------------------ the seats
enum class DeviceKind : uint8_t { None, KeyboardMouse, Gamepad };

struct Device {
    DeviceKind kind = DeviceKind::None;
    int jid = -1;          // the gamepad's GLFW joystick id
    std::string guid;      // the gamepad's GUID (a pad plugged in again finds its seat)
    bool operator==(const Device& o) const {
        if (kind != o.kind) return false;
        if (kind == DeviceKind::Gamepad) return jid == o.jid;
        return true;
    }
    bool operator!=(const Device& o) const { return !(*this == o); }
};
inline Device keyboardDevice() { return Device{DeviceKind::KeyboardMouse, -1, {}}; }
inline Device gamepadDevice(int jid, std::string guid = {}) { return Device{DeviceKind::Gamepad, jid, std::move(guid)}; }

// Who plays with what. Seat 0 is player 1. A seat without a device waits for one: the next device that presses a
// button and is not seated yet takes the first waiting seat (offer()).
class Seats {
public:
    int players() const { return m_cplayers; }
    const Device& device(int seat) const { return m_adev[size_t(std::clamp(seat, 0, kMaxPlayers - 1))]; }
    bool seated(int seat) const { return seat >= 0 && seat < m_cplayers && m_adev[size_t(seat)].kind != DeviceKind::None; }
    // The first seat (of the players) still waiting for a device; -1 when everyone has one.
    int waiting() const {
        for (int i = 0; i < m_cplayers; ++i)
            if (m_adev[size_t(i)].kind == DeviceKind::None) return i;
        return -1;
    }
    // The seat a device plays at; -1 none.
    int seatOf(const Device& d) const {
        if (d.kind == DeviceKind::None) return -1;
        for (int i = 0; i < m_cplayers; ++i)
            if (m_adev[size_t(i)] == d) return i;
        return -1;
    }
    // n players (1 = co-op off). Seats beyond n are freed; new seats wait. Player 1 keeps its device.
    void setPlayers(int n) {
        m_cplayers = std::clamp(n, 1, kMaxPlayers);
        for (int i = m_cplayers; i < kMaxPlayers; ++i) m_adev[size_t(i)] = Device{};
    }
    void assign(int seat, const Device& d) {
        if (seat < 0 || seat >= kMaxPlayers) return;
        // (a device sits at one seat only)
        for (auto& dev : m_adev)
            if (dev == d) dev = Device{};
        m_adev[size_t(seat)] = d;
    }
    void release(int seat) {
        if (seat >= 0 && seat < kMaxPlayers) m_adev[size_t(seat)] = Device{};
    }
    // A button pressed on d this step: seats it at the first waiting seat when it has none. Returns the seat it took,
    // or -1 (already seated, or no seat waits).
    int offer(const Device& d) {
        if (d.kind == DeviceKind::None || seatOf(d) >= 0) return -1;
        // (a pad plugged in again: the seat it had, by its GUID, when that seat waits)
        if (d.kind == DeviceKind::Gamepad && !d.guid.empty())
            for (int i = 0; i < m_cplayers; ++i)
                if (m_adev[size_t(i)].kind == DeviceKind::None && m_aguidLost[size_t(i)] == d.guid) {
                    assign(i, d);
                    m_aguidLost[size_t(i)].clear();
                    return i;
                }
        const int seat = waiting();
        if (seat < 0) return -1;
        assign(seat, d);
        return seat;
    }
    // A gamepad went away: its seat waits again (and takes it back when the same pad returns).
    void disconnected(int jid) {
        for (int i = 0; i < kMaxPlayers; ++i)
            if (m_adev[size_t(i)].kind == DeviceKind::Gamepad && m_adev[size_t(i)].jid == jid) {
                m_aguidLost[size_t(i)] = m_adev[size_t(i)].guid;
                m_adev[size_t(i)] = Device{};
            }
    }

private:
    int m_cplayers = 1;
    std::array<Device, kMaxPlayers> m_adev{};
    std::array<std::string, kMaxPlayers> m_aguidLost{};
};

// ------------------------------------------------------------------------------------------------ the settings
// The co-op choice. It holds for the session (the game keeps it in memory across worlds and the menus); with
// fRemember it is also written to <user dir>/Co-Op.ini and read at the next start (the devices are asked for again:
// pads change between runs).
struct Settings {
    int players = 1;                                  // 1: off
    bool fRemember = false;
    std::array<int, kMaxPlayers> acharacter{{0, 0, 0, 0}};   // each player's character (the game's own index; 0 the default)
    int viewScalePercent = 100;                       // each view's render scale (50 .. 100): the GPU's work per view
    bool fSharedBar = true;                           // the shared HUD bar between the views
    bool fMarkers = true;                             // the players' colour markers over their characters
    bool fOffscreenArrows = true;                     // the arrows to teammates out of view
};

inline constexpr const char* kSettingsFile = "Co-Op.ini";

inline Settings loadSettings(const std::filesystem::path& userDir) {
    Settings s;
    std::string text;
    if (!ini::readFile(userDir / kSettingsFile, text)) return s;
    const ini::Document doc = ini::parse(text);
    auto get = [&](const std::string& key, int def) {
        const std::string* v = doc.find("Co-Op", key);
        if (!v) return def;
        try { return std::stoi(*v); } catch (...) { return def; }
    };
    s.fRemember = get("Remember", 0) != 0;
    if (!s.fRemember) return Settings{};
    s.players = std::clamp(get("Players", 1), 1, kMaxPlayers);
    for (int i = 0; i < kMaxPlayers; ++i) s.acharacter[size_t(i)] = std::max(0, get("Player " + std::to_string(i + 1) + " Character", 0));
    s.viewScalePercent = std::clamp(get("View Scale", 100), 50, 100);
    s.fSharedBar = get("Shared Bar", 1) != 0;
    s.fMarkers = get("Markers", 1) != 0;
    s.fOffscreenArrows = get("Teammate Arrows", 1) != 0;
    return s;
}

inline bool saveSettings(const std::filesystem::path& userDir, const Settings& s) {
    ini::Writer w;
    w.comment("Local split-screen co-op (the debug menu's Co-Op page). Read at start only when Remember = 1.");
    w.section("Co-Op");
    w.value("Remember", s.fRemember ? "1" : "0");
    w.value("Players", std::to_string(s.fRemember ? s.players : 1));
    for (int i = 0; i < kMaxPlayers; ++i) w.value("Player " + std::to_string(i + 1) + " Character", std::to_string(s.acharacter[size_t(i)]));
    w.value("View Scale", std::to_string(std::clamp(s.viewScalePercent, 50, 100)));
    w.value("Shared Bar", s.fSharedBar ? "1" : "0");
    w.value("Markers", s.fMarkers ? "1" : "0");
    w.value("Teammate Arrows", s.fOffscreenArrows ? "1" : "0");
    return ini::writeFileAtomic(userDir / kSettingsFile, w.str());
}

// ------------------------------------------------------------------------------------------------ the colours
// The players' colours (RGB 0..1): blue, red, green, gold, clear on the games' night palettes and told apart with the
// common colour-vision deficiencies by their brightness as well (blue darkest .. gold brightest).
struct Colour { float r, g, b; };
inline Colour playerColour(int player) {
    static constexpr Colour s_acol[kMaxPlayers] = {
        {0.25f, 0.58f, 1.00f},   // P1 blue
        {1.00f, 0.33f, 0.24f},   // P2 red
        {0.38f, 0.90f, 0.33f},   // P3 green
        {1.00f, 0.84f, 0.22f},   // P4 gold
    };
    return s_acol[size_t(std::clamp(player, 0, kMaxPlayers - 1))];
}
inline std::string playerName(int player) { return "Player " + std::to_string(std::clamp(player, 0, kMaxPlayers - 1) + 1); }

// ------------------------------------------------------------------------------------------------ helpers
// The direction (radians, 0 = up on the screen, clockwise) and the edge point of an off-screen arrow for a point at
// (xNdc, yNdc) (y up; behind the camera: fBehind, the point mirrored) inside a view: kept `margin` (NDC) inside the
// edges. Returns false when the point is on screen (no arrow).
struct EdgeArrow { float x = 0, y = 0, rad = 0; };
inline bool edgeArrow(float xNdc, float yNdc, bool fBehind, float margin, EdgeArrow* pout) {
    if (fBehind) {
        xNdc = -xNdc;
        yNdc = -yNdc;
        // (behind: always at an edge, pushed out from the centre)
        const float m = std::max(std::fabs(xNdc), std::fabs(yNdc));
        if (m < 1e-4f) yNdc = -1.0f;
        else {
            xNdc /= m;
            yNdc /= m;
        }
        xNdc *= 2.0f;
        yNdc *= 2.0f;
    } else if (std::fabs(xNdc) <= 1.0f && std::fabs(yNdc) <= 1.0f) {
        return false;
    }
    const float lim = 1.0f - margin;
    const float s = std::max(std::fabs(xNdc) / lim, std::fabs(yNdc) / lim);
    pout->x = xNdc / s;
    pout->y = yNdc / s;
    pout->rad = std::atan2(xNdc, yNdc);
    return true;
}

}  // namespace cane::coop
