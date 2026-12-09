#pragma once
#include <array>
// A level's HUD entities, shared by the Sanzaru games (Bentley's Hackpack, Sly Cooper: Thieves in Time).
//  - HUD entities (Entities.xmb <hud>: HUDSimple / HUDMenu, each binding GUI frames to 3D text locators through
//    3DTextObject parentFrame2D / textFrame2D / text2D / text3D): shown and hidden by the directors, faded by their
//    LifetimeScript / IntroScript / OutroScript; their frames are the GUI's "3DElements" and are drawn at the HUD's
//    anchors (Hud_Anchor: the text locators of the HUD geometries the 3D layer draws, hud3d.h).
// The host supplies the director definitions and the sound playback (Hud_SetHost).
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "../gui/gui_widget.h"
#include "../xmbl.h"

namespace ape {

class Director;

struct HudText {
    std::string parentFrame, textFrame, text2D, text3D, introScript, outroScript;
    gui::Widget* frame = nullptr;          // parentFrame.textFrame
};
// A HUD entity (C8e0d88 and its kinds; the defs' reader FUN_0027f74c / FUN_0027fa6c): its geometry (h_2911aa63: a
// STATIC_* prefab of the level drawn by the HUD camera, hud3d.h), the animations <prefix>_Intro / _Idle /
// _Outro, its corner slot, and the GUI frames drawn at the geometry's text locators.
struct Hud {
    std::string name, geom, slot, lifetime;
    std::string prefix;                    // the animations' prefix (its Name when it has none)
    float offset43[3]{0, 0, 0};            // 43Offset (+0x80): added to its place on a 4:3 screen (vf08 0x28b990)
    float slotSize[3]{0, 0, 0};            // SlotSize (+0x60): the step between the slot's priorities
    int slotPriority = 0;                  // SlotPriority (+0x70, at most 4)
    // the order it was shown in: among a slot's HUDs of one priority, the earlier ones lie nearer the corner (Sly 4's
    // RightButtonInfoPrimary "O Interact" under RightButtonInfoSecondary "X Jump", RPCS3 heli1 ja1)
    uint64_t showSeq = 0;
    float displayTime = -1;
    std::vector<HudText> texts;
    std::map<std::string, std::vector<HudText>> states;   // HUDMenu states ("Main", "Options" ...)
    std::string menuState;
    std::string lifeState;                 // its LifetimeScript's state as the HUD code sets it (intro / onUpdate / outro ...)
    bool shown = false;
    bool paused = false;                   // held where it is: no fade, display time or 3D clip advances (Hud_Pause)
    float alpha = 0, fadeFrom = 0, fadeTo = 0, fadeTime = 0, fadeDuration = 0, shownTime = 0;
    bool has3D = false;                    // its geometry is drawn (the HUD's 3D layer has it)
    bool busy3D = false;                   // its geometry's outro still plays (the frames stay until it ends)
    bool cloned = false;                   // this HUD owns copies of its GUI frames
    XmbNode node;                          // its definition (HUDMenu's points, rotation ...)
    // a state's board size (SizeX / SizeY: 0 Default, 1 A, 2 B) instead of its definition's: Hud_FitMenuState, for a
    // page the port lengthened (the Hackpack main menu's Trophies / Exit Game rows)
    std::map<std::string, std::array<int, 2>> sizeFor;
    std::vector<HudText>& Active() { return states.empty() ? texts : states[menuState]; }
};

// The host's services: the level's director definitions (the LifetimeScripts) and its sound manager.
struct HudHost {
    std::function<XmbNode(const std::string& name)> directorDef;
    std::function<uint32_t(const char* sound)> playSound;          // a handle, 0 when nothing plays
    std::function<void(uint32_t handle, bool immediate)> stopSound;
};
void Hud_SetHost(HudHost host);

// The entity documents (Entities.xmb roots) of the level; `only`: just that HUD.
void Hud_Load(const std::vector<const XmblDocument*>& entityDocs, const std::string& only = {});
// the prefix of a HUD element's clips ("<prefix>_Intro" / _OnUpdate / _Idle / _Outro, FUN_0027df78), as Hud_Load sets it
std::string Hud_ClipPrefix(const XmbNode& hudElement);
void Hud_Clear();   // (before a new level's Hud_Load: the HUDs point into their level's XMBs)
Hud* Hud_Find(const std::string& name);
// Since_Where: shows the HUD (msg: the first text's string; displayTime < 0: until hidden)
void Hud_Show(const std::string& name, const std::string& msg = {}, float displayTime = -1, const char* frameScript = nullptr);
bool Hud_ShowClone(const std::string& prefab, const std::string& name, const std::string& msg);
void Hud_RemoveClone(const std::string& name);
void Hud_Hide(const std::string& name, const char* frameScript = nullptr);
// held where it is, or let go (Sly 4's message box: the game paused under it, FUN_00470770 type 3; the box's own HUD
// runs). Off by default.
void Hud_Pause(const std::string& name, bool paused);
// a shown HUD shown again "with a trigger" (FUN_00285b3c(..., 1) -> FUN_00285990: in its onUpdate / idle states the
// lifetime goes to "onUpdate", FUN_00284ea8(hud, 2)): the lifetime's onUpdate sounds. Not shown: nothing.
void Hud_Retrigger(const std::string& name);
// a HUD's LifetimeScript state's sounds, by the HUD's name, shown or not
void Hud_LifetimeSounds(const std::string& name, const char* state);
// an <Event Name> of the HUD's lifetime in its current state (idle as well while in intro / onUpdate): its PlaySound
void Hud_LifetimeEvent(const std::string& name, const char* event);
// a director script's state's PlaySound actions only (the HUD scripts the code runs for their sounds)
void Director_ScriptSounds(const std::string& script, const char* state);
void Hud_SetMenuState(const std::string& name, const std::string& state, const char* frameScript = nullptr);
// A HUDMenu page the port gave more rows than its GUI data has: its board takes the size (SizeX / SizeY) that the HUD's
// definition gives the state whose list spans at least as much (the original's mechanism for longer pages: Options_Game,
// five rows 70 apart, is "B" "B" where the main menu's three are "Default"). The span of a state's list: its text
// frames' focusable rows, first to last, in the frame's scale (the world size on the board). Call after the rows are
// placed; the other states' spans are taken once, as their GUI data has them. Returns the size chosen.
std::array<int, 2> Hud_FitMenuState(const std::string& name, const std::string& state);
void Hud_Update(float dt);
// every HUD (the 3D layer's draw order: by name)
const std::map<std::string, std::unique_ptr<Hud>>& Hud_All();
// the GUI's 3D anchor (gui::Gui_SetAnchor3D)
bool Hud_Anchor(const gui::Widget& frame, gui::Affine* toScreen, float* alpha);
// one text of a HUD (its index-th 3DTextObject's text2D label; FUN_003632c8), shown or not; false: no such text
bool Hud_SetText(const std::string& name, int index, const std::string& msg);
// The directors' HUD actions: Since_Where (show), h_f05e4b22 (hide), h_742543cf (set a shown HUD's text).
// true when the action was one of them.
bool Hud_RunAction(const XmbNode& action);
// The HUD's 3D layer (hud3d.cpp): the geometries, their animations and the text locators' projections. Without it the
// HUD's texts are not drawn.
struct HudLayer {
    std::function<bool(Hud&)> show;                 // the intro (true: the HUD has a geometry)
    std::function<void(Hud&)> hide;                 // the outro
    std::function<bool(const Hud&)> introPlaying;
    std::function<void(Hud&)> release;              // drop a transient HUD and its geometry
    std::function<void(Hud&, const std::string&)> menuState;
    std::function<void(float)> update;              // after the HUDs' fades
    // a text locator's place on the screen: GUI pixels per world unit of the frame, y down
    std::function<bool(Hud&, const HudText&, gui::Affine*)> anchor;
    std::function<void()> clear;                    // Hud_Clear: every HUD's copies dropped
};
void Hud_SetLayer(HudLayer layer);

} // namespace ape
