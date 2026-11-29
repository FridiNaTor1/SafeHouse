#pragma once
// The HUD's 3D layer (Bentley-Release/notes/GUI.md "The HUD's 3D layer"): the HUD entities' geometries (Entities.xmb
// <hud> HUDSimple / HUDMenu h_2911aa63: a STATIC_* prefab of the level, its instances in renderPass 0x20) drawn by the
// HUD camera (GameApp's "HUD_3D" render target: UI.3D.FOV 65, UI.3D.CameraPos (0, 0, 7.7) looking at
// UI.3D.CameraTarget), animated by <prefix>_Intro / _Idle / _Outro (C8e0d88: FUN_0027df78 hashes the names, FUN_00284ea8
// plays them), placed by their slot (SLOT + SlotSize x SlotPriority) and, off 16:9, by their 43Offset; the GUI's 3D
// frames are drawn at the projections of their text locators (3DTextObject text3D).
#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "../agl/agl.h"
#include "../ape/rng.h"

namespace world {

// installs the layer into the game's HUD (game::Hud_SetLayer) and the GUI's 3D anchor
void Hud3D_Install();
// the HUD camera's pass of the frame (between World::Draw and agl::EndFrame); the window's size
void Hud3D_Draw(int width, int height);
// a meter HUD's fill (h_d22f2156: MeterHealth / MeterPower, 0..1; FUN_00286d90: the bar's material u offset
// 0.5 + 0.5 x the value); power < 0: unchanged. Shown with game::Hud_Show(its Name) like the others.
void Hud3D_SetMeter(const std::string& hudName, float health, float power = -1);
void Hud3D_SetPosition(const std::string& hudName, const std::array<float, 3>& position);

struct PointPickupMotion {
    std::array<float, 3> target{};
    float startSpeed = 15, spring = 20, damping = 5;
};

class PointPickups {
public:
    PointPickups() = default;
    explicit PointPickups(const char* targetHud) : targetHud_(targetHud) {}

    void Spawn(const std::array<float, 3>& source, int points, const PointPickupMotion& motion, const char* trace);
    void Update(float dt);
    void Clear();

private:
    std::array<float, 3> TargetPosition(const std::array<float, 3>& authored) const;

    struct Popup {
        std::string name;
        std::array<float, 3> position, velocity;
        PointPickupMotion motion;
    };
    std::vector<Popup> popups_;
    const char* targetHud_ = nullptr;
    uint32_t nextId_ = 0;
    ape::Rng rng_{0x12345678u};
};

// the HUD geometries copied and their instance copies (--leak-check)
void Hud3D_Count(size_t* geoms, size_t* clones);
// The game code's changes to a HUD's geometry once shown (game::Hud_Show; gone with the level): the arcade grid's
// locks, "?" blocks and prize icons on its tokens, the cursor's token, the parts an arcade does not use.
// its phase: 0 hidden, 1 intro, 3 idle, 4 outro; -1: no geometry (not shown in this level yet)
int Hud3D_Phase(const std::string& hudName);
void Hud3D_SetVisible(const std::string& hudName, bool visible);
void Hud3D_ResizeMenu(const std::string& hudName, const std::string& state);
bool Hud3D_MenuResizing(const std::string& hudName);
// straight to the idle loop (a wipe that covers the screen from its first frame: the new level's LevelWipe)
void Hud3D_SkipIntro(const std::string& hudName);
void Hud3D_HideNow(const std::string& hudName);   // (without its outro)
// held on its page between intro and outro (the intro's last frame), or let go; Hide then plays the outro (the new
// level's LevelWipe: GameApp vf24 goes straight to its outro, FUN_0028d390; the loading screen is that page)
void Hud3D_HoldAtOutroStart(const std::string& hudName, bool hold);
// pause or resume the current outro without changing its phase or pose
void Hud3D_PauseOutro(const std::string& hudName, bool paused);
// the playing clip's time (and its duration)
float Hud3D_ClipTime(const std::string& hudName, float* duration = nullptr);
// a part (or a locator under one) on the screen: GUI pixels (y down) and GUI pixels per world unit there
bool Hud3D_PartScreen(const std::string& hudName, const std::string& part, float* x, float* y, float* k = nullptr);
// hide a part (tree: and everything under it in the prefab)
void Hud3D_SetPartHidden(const std::string& hudName, const std::string& part, bool hidden, bool tree = false);
// Draw a HUD overlay after the regular HUD geometry, with its depth test intact.
void Hud3D_SetPartDrawLast(const std::string& hudName, const std::string& part, bool last, bool tree = false);
// a transform after the part's placement, in its own frame, or (hudSpace) before it, in the HUD's space; tree: and
// everything under it (nullptr: none)
void Hud3D_SetPartTransform(const std::string& hudName, const std::string& part, const agl::Mat4* xf, bool hudSpace = false, bool tree = false);
// every part of the HUD stretched across by k in the HUD's space (about the HUD camera's axis): a full-screen backdrop
// made for 16:9 (the freeze screen's swirl) filling a wider screen; 1: as authored
void Hud3D_SetWidthScale(const std::string& hudName, float k);
// a part's place this frame (the HUD's space, as drawn; placed: before the code's own transform of it)
bool Hud3D_PartWorld(const std::string& hudName, const std::string& part, agl::Mat4* out, bool placed = false);
// a part's fade (the instance's vf34, 0..1; its face's too; tree: and everything under it)
void Hud3D_SetPartAlpha(const std::string& hudName, const std::string& part, float alpha, bool tree = false);
// the colour of a face, including any replacement geometry (the instance's colour bytes +0x13c / 256: the grid's tokens' faces, 80 80 80
// off the cursor and ff ff 00 on it, FUN_002c9058); 1 1 1 until set (ClearParts resets it)
void Hud3D_SetFaceColour(const std::string& hudName, const std::string& part, const float rgb[3]);
// another prefab's copy on the part (its root at the part; "" removes it)
void Hud3D_SetFace(const std::string& hudName, const std::string& part, const std::string& geom);
// every change above undone
void Hud3D_ClearParts(const std::string& hudName);
// a scene transform moved into the HUD's space the way the prize counter's code does it (FUN_002f0d58 / FUN_002ed470):
// the same place in the scene camera's view under the HUD camera, its distance from the eye scaled by
// (HUD FOV - scene FOV) / 100 + 1 (degrees)
agl::Mat4 Hud3D_FromScene(const agl::Mat4& scene);
// the HUD camera for a window aspect (width / height)
agl::View Hud3D_Camera(float aspect);
// the GUI space's scale for a window aspect: 1280x720 is the centred 16:9 area, (sx, sy) the visible part around it
void Hud3D_GuiScale(float aspect, float* sx, float* sy);
float Hud3D_Aspect();   // the screen's aspect at the last HUD draw
// a HUD's 43Offset at this aspect (0 at 16:9 and wider, all of it at 4:3: aspectOffset), by the HUD's name
void Hud3D_AspectOffset(const std::string& hudName, float out[3]);

}  // namespace world
