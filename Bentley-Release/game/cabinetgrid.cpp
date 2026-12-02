// The arcade cabinets' game menu in the FrontEnd level (notes/GUI.md "The cabinet's grid"): the cabinet's zoom shows the
// GameMenu HUD (the director's <ArcadeName>Zoom state: Since_Where GameMenu + h_89a3e693 arcade="NAME"), dressed by
// C8e1988::vf5c / FUN_002ca26c / FUN_002c8e3c with the arcade's grid: each cell's token face (its number when the stage
// is open, STATIC_GameMenuLock when locked, a "?" block's STATIC_GameMenuQM or, opened, its PrizeIcon), the cursor's
// token, the cursor stage's title and the challenge tokens it has won (STATIC_GameMenu<tag>Token in the five slots of
// "The Key"), the arcade's own slots (<tag>Slots) and its coin counter HUD (<tag>CoinCounter, top right). × plays an open
// stage: the minigame takes it from there (its LevelWipe, the stage's challenges).
#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <string>

#include "../ape/ape.h"
#include "../ape/core.h"
#include "../middleware/sound.h"
#include "../ui/gui_widget.h"
#include "arcade.h"
#include "director.h"
#include "game.h"
#include "gui.h"
#if BENTLEY_AGL
#include "../world/hud3d.h"
#include "../world/world.h"
#endif

namespace game {
namespace {
struct Grid {
    std::string name, tag;
    arcade::Arcade* data = nullptr;
    bool scorePrompts = false;
};
Grid g;
std::map<std::string, int> g_cursor;   // each arcade's cursor (kept while the game runs)

arcade::Arcade* arcadeFor(const std::string& name, std::string* tag) {
    static std::map<std::string, std::unique_ptr<arcade::Arcade>> all;
    static const struct {
        const char *name, *tag;
    } kArcades[] = {{"SystemCracker", "SC"}, {"SparkRunner", "SR"}, {"AlterEgo", "AE"}};
    for (const auto& a : kArcades) {
        if (name != a.name) continue;
        *tag = a.tag;
        auto& p = all[name];
        if (!p) p = std::make_unique<arcade::Arcade>(a.name, a.tag, a.tag);
        return p.get();
    }
    return nullptr;
}

std::string str(const std::string& key0, long number = -1) {
    const std::string key = !key0.empty() && key0[0] == '$' ? key0.substr(1) : key0;
    const char* t = gui::Strings_Get(ape::HashName(key));
    std::string out = t ? t : key;
    if (number >= 0)
        for (const char* ph : {"%d", "%i", "%u", "%s", "%ld"})
            if (const size_t at = out.find(ph); at != std::string::npos) {
                out.replace(at, std::char_traits<char>::length(ph), std::to_string(number));
                break;
            }
    return out;
}

// a HUD's 3DTextObject text by its text frame's name (GameMenu: Title, Body, Counter, Required)
void setText(const std::string& hud, const std::string& textFrame, const std::string& text) {
    Hud* h = Hud_Find(hud);
    if (!h) return;
    for (HudText& t : h->Active())
        if (t.textFrame == textFrame && t.frame)
            if (gui::Widget* label = t.frame->Find(t.text2D))
                if (label->string != text) label->SetString(text);
}

#if BENTLEY_AGL
// A token's motion (the cell record at 0xcdf720 + arcade x 0xcaa0 + column x 0x21c0 + row x 0x870; FUN_002cf8a0 sets
// the targets, FUN_002c9058 steps the springs and places the token's A instance, every frame while the GameMenu idles):
// the cursor's token pulses (scale 1.2 + 0.1 cos(2 pi t), t the cursor's 1 s phase), the cursor's row is squashed
// (x 0.7, y 1.2) and spread out sideways, its column the other way (x 1.2, y 0.7, spread up / down), every other token at
// rest; all through springs (k 80, damping 10: DAT_00d05728 / _2c). The tokens off the cursor are faded to 0x80
// (vf34) and the cursor's at 0xff: RPCS3's dimmer, less saturated grid with the bright cursor.
struct Cell {
    float s = 1, sv = 0, sT = 1;        // +0x448 / +0x44c / +0x450: the uniform scale
    float sx = 1, sxv = 0, sxT = 1;     // +0x458 / +0x45c / +0x454
    float sy = 1, syv = 0, syT = 1;     // +0x464 / +0x468 / +0x460
    float pos[3]{}, vel[3]{}, target[3]{};   // +0x480 / +0x490 / +0x4a0 (the grid's plane: u, v, w)
    float phase = 0;                    // +0x4e0
    bool sel = false;                   // +0x428
};
constexpr int kCols = 6, kRows = 4;
Cell g_cells[kCols][kRows];
float g_idle = 0;   // the time in the GameMenu's idle (the first 0.5 s: everything at rest)

// one step of the cell's springs (FUN_002c9058; the scale axes' velocities take the uniform scale's acceleration, as
// the original's code does)
void stepCell(Cell& c, float dt) {
    if (c.sel) {
        c.phase += dt;
        if (c.phase > 1.0f) c.phase -= 1.0f;
        c.sT = std::cos(c.phase * 3.1415f * 2.0f) * 0.1f + 1.2f;
    }
    const float k = 80.0f, d = 10.0f;
    const float acc = (c.sT - c.s) * k - c.sv * d;
    c.s += c.sv * dt + acc * 0.5f * dt * dt;
    c.sv += acc * dt;
    const float ax = (c.sxT - c.sx) * k - c.sxv * d;
    c.sx += c.sxv * dt + ax * 0.5f * dt * dt;
    c.sxv += acc * dt;
    const float ay = (c.syT - c.sy) * k - c.syv * d;
    c.sy += c.syv * dt + ay * 0.5f * dt * dt;
    c.syv += acc * dt;
    for (int i = 0; i < 3; ++i) {
        const float a = (c.target[i] - c.pos[i]) * 80.0f - c.vel[i] * 10.0f;
        c.pos[i] += c.vel[i] * dt + a * 0.5f * dt * dt;
        c.vel[i] += a * dt;
    }
}

// the faces (FUN_002ca26c / FUN_002c8e3c), the tokens' motion, the slots
void dress(const arcade::Arcade& A, const std::string& tag, int cursor, float dt) {
    const char* kHud = "GameMenu";
    const int phase = world::Hud3D_Phase(kHud);
    if (phase <= 0) return;
    // Hide the slot art from the other arcades.
    for (const char* other : {"SC", "AE", "SR"})
        if (tag != other) world::Hud3D_SetPartHidden(kHud, std::string("STATIC_GameMenu") + other + "Slots", true, true);
    // the "required" bubble (BubbleObject = STATIC_GameMenuRequired, FUN_005793b4): over a locked cursor stage, the
    // tokens it needs with the arcade's token (RPCS3 gui4_a g_right: "1" and the SC coin above the cell)
    const bool locked = size_t(cursor) < A.games.size() && !A.games[size_t(cursor)].secret && !A.Unlocked(size_t(cursor));
    world::Hud3D_SetPartHidden(kHud, "STATIC_GameMenuRequired", !locked, true);
    for (const char* other : {"SC", "AE", "SR"})
        if (tag != other) world::Hud3D_SetPartHidden(kHud, std::string("STATIC_GameMenuReq") + other + "Token", true);
    if (tag != "SR") world::Hud3D_SetPartHidden(kHud, "STATIC_GameMenuReqSRShine", true);
    for (size_t i = 0; i < A.games.size() && i < 24; ++i) {
        const std::string cell = "STATIC_GameMenuToken" + std::to_string(i + 1);
        const arcade::Game& G = A.games[i];
        const bool open = A.Unlocked(i);
        std::string face;
        if (G.secret) face = open && i < A.records.size() && A.records[i].opened && !G.prizeIcon.empty() ? G.prizeIcon : "STATIC_GameMenuQM";
        else if (!open) face = "STATIC_GameMenuLock";
        world::Hud3D_SetPartHidden(kHud, cell + "A", !face.empty());
        world::Hud3D_SetFace(kHud, cell + "A", face);
    }
    // FUN_002c7db0 keeps the empty slot art on locked stages and hides it on question blocks.
    // A saved challenge on an open stage shows the coin and its authored strobe and shine.
    const bool secret = A.games[size_t(cursor)].secret;
    const bool hideSlots = locked || secret;
    world::Hud3D_SetPartHidden(kHud, "STATIC_GameMenu" + tag + "Slots", secret, true);
    const uint8_t bits = size_t(cursor) < A.records.size() ? A.records[size_t(cursor)].bits : 0;
    for (int k = 0; k < 5; ++k) {
        const std::string suffix = std::to_string(k + 1);
        const std::string slot = "STATIC_GameMenuTokenSlot" + suffix;
        const bool earned = !hideSlots && (bits & (1 << k));
        world::Hud3D_SetPartHidden(kHud, slot, hideSlots, true);
        world::Hud3D_SetPartHidden(kHud, "STATIC_GameMenuSlotStrobe" + suffix, !earned);
        world::Hud3D_SetPartHidden(kHud, "STATIC_GameMenuTokenShine" + suffix, !earned);
        world::Hud3D_SetFace(kHud, slot, earned ? "STATIC_GameMenu" + tag + "Token" : "");
    }
    if (phase != 3) {
        g_idle = 0;
        return;
    }

    // FUN_002cf8a0 stores every spring in HandleB's frame. Keeping that frame
    // fixed across selection changes lets each cell continue from its last position.
    world::Mat4 handle;
    if (!world::Hud3D_PartWorld(kHud, "STATIC_GameMenuHandleB", &handle, true)) return;
    const world::Mat4 toGrid = handle.inverse();
    world::Mat4 rest[kCols][kRows];
    world::Vec3 uv[kCols][kRows]{};
    bool have[kCols][kRows]{};
    for (int c = 0; c < kCols; ++c)
        for (int r = 0; r < kRows; ++r) {
            world::Mat4& at = rest[c][r];
            have[c][r] = world::Hud3D_PartWorld(kHud, "STATIC_GameMenuToken" + std::to_string(r * kCols + c + 1) + "A", &at, true);
            if (have[c][r]) uv[c][r] = toGrid.point({at.at(0, 3), at.at(1, 3), at.at(2, 3)});
        }
    const int C = std::clamp(cursor % kCols, 0, kCols - 1), R = std::clamp(cursor / kCols, 0, kRows - 1);
    if (!have[C][R]) return;
    g_idle += dt;
    const bool settle = g_idle < 0.5f;
    const world::Vec3& cur = uv[C][R];
    world::Vec3 selectedAt{};
    for (int c = 0; c < kCols; ++c)
        for (int r = 0; r < kRows; ++r) {
            Cell& cl = g_cells[c][r];
            // the selection (FUN_002c7db0: on, the pulse from its start; off, back to 1)
            const bool sel = c == C && r == R;
            if (sel != cl.sel) {
                cl.sel = sel;
                cl.phase = 0;
                cl.sT = sel ? 1.5f : 1.0f;
            }
            const world::Vec3& p = uv[c][r];
            float t[3] = {p[0], p[1], cur[2]};
            cl.sxT = cl.syT = 1;
            if (r == R && c != C) {
                // the cursor's row: squashed, spread from the cursor towards the row's ends
                cl.sxT = 0.7f, cl.syT = 1.2f;
                if (C < c && C < kCols - 2) {
                    const float k = float(c - C) / float(kCols - 1 - C);
                    t[0] = k * uv[kCols - 1][r][0] + (1 - k) * (uv[C + 1][r][0] * 0.4f + cur[0] * 0.6f);
                } else if (c < C && C > 1) {
                    const float k = float(C - c) / float(C);
                    t[0] = k * uv[0][r][0] + (1 - k) * (uv[C - 1][r][0] * 0.4f + cur[0] * 0.6f);
                }
                t[1] = cur[1];
            } else if (c == C && r != R) {
                // the cursor's column: the other way
                cl.sxT = 1.2f, cl.syT = 0.7f;
                if (R < r && R < kRows - 2) {
                    const float k = float(r - R) / float(kRows - 1 - R);
                    t[1] = k * uv[c][kRows - 1][1] + (1 - k) * (uv[c][R + 1][1] * 0.4f + cur[1] * 0.6f);
                } else if (r < R && R > 1) {
                    const float k = float(R - r) / float(R);
                    t[1] = k * uv[c][0][1] + (1 - k) * (uv[c][R - 1][1] * 0.4f + cur[1] * 0.6f);
                }
                t[0] = cur[0];
            }
            for (int a = 0; a < 3; ++a) cl.target[a] = t[a];
            if (settle)
                for (int a = 0; a < 3; ++a) cl.pos[a] = p[a], cl.vel[a] = 0;
            stepCell(cl, dt);
            if (!have[c][r]) continue;
            // the token: its scale (s x sx, s x sy, 1) in its own frame about A, moved by (pos - rest) in the plane;
            // its fade (vf34 0x80 / 0xff)
            const world::Vec3 d = {cl.pos[0] - p[0], cl.pos[1] - p[1], cl.pos[2] - p[2]};
            world::Mat4 xf;
            xf.at(0, 0) = cl.s * cl.sx, xf.at(1, 1) = cl.s * cl.sy;
            const world::Mat4 move = world::Translate(handle.dir(d));
            const world::Mat4& at = rest[c][r];
            const world::Mat4 hud = move * at * xf * at.inverse();
            if (sel) selectedAt = (hud * at).point({0, 0, 0});
            // (the whole token, A..E: RPCS3 squashes and fades the rings with the faces; the original's node is the
            // token's, under its handle)
            const std::string tokenPart = "STATIC_GameMenuToken" + std::to_string(r * kCols + c + 1);
            for (const char* part : {"A", "B", "C", "D", "E"}) {
                world::Hud3D_SetPartTransform(kHud, tokenPart + part, &hud, true);
                world::Hud3D_SetPartAlpha(kHud, tokenPart + part, sel ? 1.0f : 128.0f / 255.0f);
            }
            // the face's colour bytes (+0x13c of the cell's face instance +0x4e4, FUN_002c9058): 80 80 80 off the
            // cursor (the dim orange locks / "?" of RPCS3's grid), ff ff 00 on it; gvs_Color = bytes / 256
            static const float kOff[3]{128.0f / 256, 128.0f / 256, 128.0f / 256}, kOn[3]{255.0f / 256, 255.0f / 256, 0};
            world::Hud3D_SetFaceColour(kHud, tokenPart + "A", sel ? kOn : kOff);
        }
    // FUN_002c9058 places the required-coins bubble at the selected face's origin plus the
    // offset at 0xe2a1c0. The top-right cell shifts it left to keep it clear of the counter.
    world::Mat4 req;
    if (locked && world::Hud3D_PartWorld(kHud, "STATIC_GameMenuRequired", &req, true)) {
        const float x = C == kCols - 1 && R == 0 ? -0.5f : 0.0f;
        const world::Mat4 move = world::Translate({selectedAt[0] - req.at(0, 3) + x,
                                                  selectedAt[1] - req.at(1, 3) + 0.1f,
                                                  selectedAt[2] - req.at(2, 3) + 0.1f});
        world::Hud3D_SetPartTransform(kHud, "STATIC_GameMenuRequired", &move, true, true);
        // The original HUD draws the lozenge over the lock face.
        world::Hud3D_SetPartDrawLast(kHud, "STATIC_GameMenuRequired", true, true);
    }
}
#endif

void texts(const arcade::Arcade& A, const std::string& tag, int cursor) {
    const arcade::Game& G = A.games[size_t(cursor)];
    // (RPCS3: the title only; the locked stage's tokens are the bubble's, Required)
    const bool locked = !G.secret && !A.Unlocked(size_t(cursor));
    setText("GameMenu", "Title", G.secret ? str("STR_SECRETBLOCK") : str(G.title));
    setText("GameMenu", "Body", "");
    setText("GameMenu", "Counter", "");
    setText("GameMenu", "Required", locked ? std::to_string(G.coins) : "");
    if (gui::Widget* multiplier = gui::Gui_Find("Common.3DElements.GameMenu.Required.X"))
        multiplier->SetVisible(locked);
    setText(tag + "CoinCounter", "Text", std::to_string(A.Tokens()));
}
} // namespace

int ArcadeGrid_Mouse(int cursor, int count, uint32_t& pressed) {
    if (count <= 0) return cursor;
    const auto& mouse = ape::Mouse();
    if (!mouse.inside) return cursor;
    if (mouse.scroll) return std::clamp(cursor - mouse.scroll, 0, count - 1);
#if BENTLEY_AGL
    if (mouse.moved || mouse.clicked) {
        int best = -1;
        float distance = 60;
        for (int i = 0; i < std::min(count, 24); ++i) {
            float x, y;
            if (!world::Hud3D_PartScreen("GameMenu", "STATIC_GameMenuToken" + std::to_string(i + 1) + "A", &x, &y))
                continue;
            const float d = std::hypot(x - mouse.x, y - mouse.y);
            if (d < distance) best = i, distance = d;
        }
        if (best >= 0) {
            if (mouse.clicked && (best == cursor || !gui::Prompt_Touch())) pressed |= ape::Pad_Cross;
            return best;
        }
    }
#endif
    return cursor;
}

void ArcadeGridHud_Begin(const std::string& tag, int tokens) {
#if BENTLEY_AGL
    for (auto& col : g_cells)
        for (Cell& c : col) c = Cell{};
    g_idle = 0;
#endif
    if (gui::Widget* multiplier = gui::Gui_Find("Common.3DElements.GameMenu.Required.X"))
        multiplier->SetVisible(false);
    Hud_Show(tag + "CoinCounter", std::to_string(tokens));
}

void ArcadeGridHud_Update(const arcade::Arcade& data, const std::string& tag, int cursor, float dt) {
    if (data.games.empty()) return;
    cursor = std::clamp(cursor, 0, int(data.games.size()) - 1);
#if BENTLEY_AGL
    dress(data, tag, cursor, dt);
#endif
    texts(data, tag, cursor);
}

bool CabinetGrid_Open(const std::string& arcade) {
    std::string tag;
    arcade::Arcade* a = arcadeFor(arcade, &tag);
    if (!a) return false;
    g = {arcade, tag, a};
    a->Load();
    a->RefreshUnlocks();
    ArcadeGridHud_Begin(tag, a->Tokens());
    ape::TraceCall("CabinetGrid", "%s cursor %d tokens %d", arcade.c_str(), g_cursor[arcade], a->Tokens());
    ArcadeGridHud_Update(*a, tag, g_cursor[arcade], 0);
    return true;
}

void CabinetGrid_Close(bool keepFaces) {
    if (!g.data) return;
    if (CabinetGrid_ScoresOpen()) g.data->SetMenu(arcade::Menu::None);
#if BENTLEY_AGL
    if (!keepFaces) world::Hud3D_ClearParts("GameMenu");
    // FUN_002cc244 hides the required-coins bubble and its children as the grid closes.
    world::Hud3D_SetPartHidden("GameMenu", "STATIC_GameMenuRequired", true, true);
#endif
    if (Hud* h = Hud_Find("GameMenu"))
        for (HudText& text : h->Active())
            if (text.textFrame == "Required" && text.frame)
                text.frame->SetVisible(false);
    Hud_Hide(g.tag + "CoinCounter");
    g = Grid{};
}

bool CabinetGrid_IsOpen() { return g.data != nullptr; }
bool CabinetGrid_ScoresOpen() { return g.data && g.data->menu == arcade::Menu::Leaderboard; }
int CabinetGrid_Cursor(const std::string& arcade) { return g_cursor[arcade]; }

bool CabinetGrid_ShowScores() {
    if (!g.data || CabinetGrid_ScoresOpen() || !g.data->ShowScores(g_cursor[g.name])) return false;
    Hud_Hide("GameMenu");
    Hud_Hide(g.tag + "CoinCounter");
    g.scorePrompts = false;
    return true;
}

void CabinetGrid_HideScores() {
    if (!CabinetGrid_ScoresOpen()) return;
    g.data->SetMenu(arcade::Menu::None);
    ArcadeGridHud_Begin(g.tag, g.data->Tokens());
}

void CabinetGrid_DrawScores() {
    if (CabinetGrid_ScoresOpen()) g.data->Draw(true);
}

int CabinetGrid_Update(float dt, uint32_t pressed) {
    if (!g.data) return -1;
    arcade::Arcade& A = *g.data;
    if (CabinetGrid_ScoresOpen()) {
        if (!g.scorePrompts && A.ScoresReady()) {
            g.scorePrompts = true;
            if (Director* d = Director_Find("FrontEndManager")) d->Event("OnCameraDone");
        }
        // The FrontEnd director handles Circle through its authored HideScores action.
        A.Update(dt, pressed & ~ape::Pad_Circle);
        return -1;
    }
    const int n = int(std::min<size_t>(A.games.size(), 24)), cols = 6;
    int& cursor = g_cursor[g.name];
    int played = -1;
    if (n > 0) {
        int c = ArcadeGrid_Mouse(cursor, n, pressed);
        if (c != cursor) snd::SoundMgr_Play(".GridMove");
        if (pressed & ape::Pad_Left) c = c % cols ? c - 1 : c;
        if (pressed & ape::Pad_Right) c = c % cols < cols - 1 && c + 1 < n ? c + 1 : c;
        if (pressed & ape::Pad_Up) c = c - cols >= 0 ? c - cols : c;
        if (pressed & ape::Pad_Down) c = c + cols < n ? c + cols : c;
        // (GameMenu_Lifetime: OnMoveCursor .GridMove, OnMoveCursorBorder .GridMove_Negative)
        if (pressed & (ape::Pad_Left | ape::Pad_Right | ape::Pad_Up | ape::Pad_Down)) snd::SoundMgr_Play(c != cursor ? ".GridMove" : ".GridMove_Negative");
        cursor = c;
        if (pressed & ape::Pad_Cross) {
            const arcade::Game& G = A.games[size_t(cursor)];
            // OnEnterGame .PauseMenu_Enter; OnEnterLocked / OnEnterQuestion .Invalid
            if (!G.secret && A.Unlocked(size_t(cursor))) {
                snd::SoundMgr_Play(".PauseMenu_Enter");
                played = cursor;
            } else {
                snd::SoundMgr_Play(".Invalid");
            }
        }
    }
    ArcadeGridHud_Update(A, g.tag, cursor, dt);
    return played;
}

} // namespace game
