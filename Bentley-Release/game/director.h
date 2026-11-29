#pragma once
// A level's scripts and HUD (the front end's subset; notes/FRONTEND.md):
//  - the level's XMB resources (the cooked pack's DIRF / ENTF groups: XXXH = the asset path, XXXD = the XMB);
//  - HUD entities (Entities.xmb <hud>: HUDSimple / HUDMenu, each binding GUI frames to 3D text locators through
//    3DTextObject parentFrame2D / textFrame2D / text2D / text3D): shown and hidden by the directors, faded by their
//    LifetimeScript / IntroScript / OutroScript; their frames are the GUI's "3DElements" and are drawn at the HUD's
//    anchors (Hud_Anchor: the text locators of the HUD geometries the 3D layer draws, world/hud3d.cpp);
//  - Directors (Director.xmb: named state machines of TimeEvent / Event blocks of actions). The front end's
//    "FrontEndManager" runs the intro (the Sony / Sanzaru headers), the title, and the street up to the arcade.
//    Actions on 3D objects (animations, cameras, spawns, visibility) go to the world's handler (world/actions.cpp,
//    Director_SetActionHandler); sounds and mix states are counted (Director_Unhandled) until the audio lands.
#include <algorithm>
#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "../ape/leveldef.h"
#include "../ape/xmb.h"
#include "../ui/gui_widget.h"

namespace game {

// ---------------------------------------------------------------- level resources
struct LevelXmb {
    std::string path;                      // "Scripts\Levels\UI\Frontend\Director.xmb"
    char kind[4];                          // "DIRF", "ENTF", "LVLF", "GMTF"
    std::unique_ptr<ape::XmbDoc> doc;
};
std::vector<LevelXmb> Level_LoadXmbs(const ape::ApeLevel& level);
// a level's cooked resources of one kind (XXXH the asset path + XXXD the data; a container XXXD's first chunk
// rebuilt): "SBK" the sound banks, "HVK" the Havok files (the install's native tables)
struct LevelResource {
    std::string path;
    ape::Bytes data;
};
std::vector<LevelResource> Level_Resources(const ape::ApeLevel& level, const char* group);
// the level's sound banks (the cooked packs' SBKF: SBKH the bank's path, SBKD the bank) into the SoundMgr (the
// original's level load: SoundMgr::LoadMiddlewareBank per <SoundFile>); returns how many
int Level_LoadSoundBanks(const ape::ApeLevel& level);

// ---------------------------------------------------------------- HUD
struct HudText {
    std::string parentFrame, textFrame, text2D, text3D, introScript, outroScript;
    gui::Widget* frame = nullptr;          // parentFrame.textFrame
};
// A HUD entity (C8e0d88 and its kinds; the defs' reader FUN_0027f74c / FUN_0027fa6c): its geometry (h_2911aa63: a
// STATIC_* prefab of the level drawn by the HUD camera, world/hud3d.cpp), the animations <prefix>_Intro / _Idle /
// _Outro, its corner slot, and the GUI frames drawn at the geometry's text locators.
struct Hud {
    std::string name, geom, slot, lifetime;
    std::string prefix;                    // the animations' prefix (its Name when it has none)
    float offset43[3]{0, 0, 0};            // 43Offset (+0x80): added to its place on a 4:3 screen (vf08 0x28b990)
    float slotSize[3]{0, 0, 0};            // SlotSize (+0x60): the step between the slot's priorities
    int slotPriority = 0;                  // SlotPriority (+0x70, at most 4)
    float displayTime = -1;
    std::vector<HudText> texts;
    std::map<std::string, std::vector<HudText>> states;   // HUDMenu states ("Main", "Options" ...)
    std::string menuState;
    std::string lifeState;                 // its LifetimeScript's state as the HUD code sets it (intro / onUpdate / outro ...)
    bool shown = false;
    float alpha = 0, fadeFrom = 0, fadeTo = 0, fadeTime = 0, fadeDuration = 0, shownTime = 0;
    bool has3D = false;                    // its geometry is drawn (the HUD's 3D layer has it)
    bool busy3D = false;                   // its geometry's outro still plays (the frames stay until it ends)
    bool cloned = false;                   // this HUD owns copies of its GUI frames
    ape::XmbNode node;                     // its definition (HUDMenu's points, rotation ...)
    std::vector<HudText>& Active() { return states.empty() ? texts : states[menuState]; }
};
void Hud_Load(const std::vector<LevelXmb>& xmbs, const std::string& only = {});
void Hud_Clear();   // (before a new level's Hud_Load: the HUDs point into their level's XMBs)
Hud* Hud_Find(const std::string& name);
// Since_Where: shows the HUD (msg: the first text's string; displayTime < 0: until hidden)
void Hud_Show(const std::string& name, const std::string& msg = {}, float displayTime = -1, const char* frameScript = nullptr);
bool Hud_ShowClone(const std::string& prefab, const std::string& name, const std::string& msg);
void Hud_RemoveClone(const std::string& name);
void Hud_Hide(const std::string& name, const char* frameScript = nullptr);
// a shown HUD shown again "with a trigger" (FUN_00285b3c(..., 1) -> FUN_00285990: in its onUpdate / idle states the
// lifetime goes to "onUpdate", FUN_00284ea8(hud, 2)): the lifetime's onUpdate sounds (the Timer's .Scroll each second of
// its last ten). Not shown: nothing.
void Hud_Retrigger(const std::string& name);
// a HUD's LifetimeScript state's sounds, by the HUD's name, shown or not (PrizeMenu_Lifetime's OnMoveCursor .Prize_Shake /
// OnMoveCursorBorder .PauseMenu_Negative: states the prize counter's code enters, FUN_002ef970)
void Hud_LifetimeSounds(const std::string& name, const char* state);
// an <Event Name> of the HUD's lifetime in its current state (idle as well while in intro / onUpdate): its PlaySound
// (ChallengeMenu_Lifetime's OnButtonX .Confirm / OnButtonCircle .PauseMenu_Back, sent by the challenge screen's code
// C8e1a08::vf24 and the pause menu's Challenges page, FUN_00359ed0)
void Hud_LifetimeEvent(const std::string& name, const char* event);
// a director script's state's PlaySound actions only (the HUD scripts the code runs for their sounds: Alter Ego's
// BenRamboPM_AddBitN .Bit_PU_N+1, FUN_0028ed4c)
void Director_ScriptSounds(const std::string& script, const char* state);
void Hud_SetMenuState(const std::string& name, const std::string& state, const char* frameScript = nullptr);
void Hud_Update(float dt);
// every HUD (the 3D layer's draw order: by name)
const std::map<std::string, std::unique_ptr<Hud>>& Hud_All();
// the GUI's 3D anchor (gui::Gui_SetAnchor3D)
bool Hud_Anchor(const gui::Widget& frame, gui::Affine* toScreen, float* alpha);
// The HUD's 3D layer (world/hud3d.cpp, with the render layer): the geometries, their animations and the text locators'
// projections. Without it the HUD's texts are not drawn.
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

// ---------------------------------------------------------------- directors
// A Director (Director.xmb <Director Name>): named states of TimeEvent / Event blocks of actions, its variables
// (<int> / <Hash> / <Uint>) and its objects (<object Name>: entities bound by SpawnEntity or by the code, e.g. the
// FrontEnd mechanic binds "Camera" to the app's camera; "This" for an entity's lifetime script). The original keeps
// every running script as an instance (FUN_00372828 starts one by name, FUN_0039be48 changes its state, FUN_0039b908
// sends it an event, +0x88 bit 0x200 ends it); the level's control scripts are instances like the others.
struct DirectorVars {
    std::map<uint32_t, int32_t> ints;
    std::map<uint32_t, float> floats;   // (<FLOAT Name>: set by the code, e.g. a moving board's TimeInState)
    // (<Matrix Name>: set by the code, column-major as agl::Mat4; MoveObject Matrix= reads them: the CPU boss's
    // localEyeMatrix, the beam's end in the eye's frame, FUN_00025c58)
    std::map<uint32_t, std::array<float, 16>> matrices;
};
class Director {
public:
    std::string name;
    ape::XmbNode def;                      // <Director>
    std::string state;
    float time = 0;                        // in the state
    float endTime = 0;                     // the state's last TimeEvent, or longer (an action's own length: an animation)
    DirectorVars vars;
    std::map<uint32_t, int> objects;       // object name hash -> an entity id of the world (-1: none)
    Director* caller = nullptr;            // a Call's caller: gets OnCallScriptEnd when this ends
    bool ended = false;                    // (+0x88 bit 0x200) removed after the update
    // a fire-and-forget instance (Director_OneShot: a shot's effect, a bump's flash, a goal's sound): it ends once
    // Finished(), and the entities its own SpawnObject / SpawnEntity actions made go with it (the original's instances
    // end after their last TimeEvent and take their objects along; ours ran on until the level changed, and a stage's
    // thousands kept their objects: hp-alterego / hp-leaks 2026-11-25)
    bool oneShot = false;
    // the entities this instance's actions spawned and that go when it ends (world ids): a one-shot's SpawnObject and
    // SpawnEntity objects; an entity's lifetime (Director_OwnEffects): its SpawnObject effects (the destroy state's
    // explosion, the muzzle flashes), which outlived their entity for good before. They go a moment after the
    // instance ends (Director_ReleaseDelay), so an effect started just before plays out.
    uint8_t ownSpawns = 0;                 // 0 none, 1 SpawnObject's, 2 SpawnObject's and SpawnEntity's
    std::vector<int> spawned;
    // the entity its own SpawnObject last put in each object slot: a SpawnObject into a slot that still holds its previous
    // effect lets that one go (Director_ReleaseLater); the slot's old entity stayed for good before (EgoPointBox_Lifetime's
    // damage state: 99 sparks per type for 19 boxes in Alter Ego N, hp-alterego2)
    std::map<uint32_t, int> slotSpawns;
    void ChangeState(const std::string& s);
    void Update(float dt);
    bool Event(const std::string& eventName);   // runs the state's <Event Name>; false if the state has none
    int Object(const std::string& objectName) const;   // the bound entity id, -1 if none
    void ExtendTo(float t) { endTime = std::max(endTime, t); }
    // an action's own length: the running sequence waits that long (an animation with "wait"), else the TimeEvent's
    void WaitFor(float t);
    bool SequencesRunning() const { return !m_sequences.empty(); }
    bool Finished() const;                 // every TimeEvent ran and the state's time is over

private:
    void runActions(const ape::XmbNode& block);
    // false: stop the block (a state change, the end)
    bool runAction(const ape::XmbNode& a);
    // StartSequence Name .. EndSequence: the actions in between run one after another (SeqPlaySound waits for its
    // sound, Wait time for its time); SyncSequence <Seq Name>: the rest of the block waits for those sequences
    struct Sequence {
        std::string name;
        std::vector<ape::XmbNode> actions;
        size_t next = 0;
        float wait = 0;
        uint32_t sound = 0;
        float soundTime = 0;
        std::vector<std::string> waitFor;
    };
    std::vector<Sequence> m_sequences;
    void runSequences(float dt);
    bool sequenceRunning(const std::string& name) const;
    std::vector<std::pair<float, ape::XmbNode>> m_timeEvents;
    std::vector<ape::XmbNode> m_always;   // the state's AlwaysEvent blocks (run every frame)
    size_t m_nextTimeEvent = 0;
    bool m_loop = false;
    bool m_changed = false;
    int m_runningSeq = -1;                 // (the sequence whose action runs now)
};
void Director_Load(const std::vector<LevelXmb>& xmbs);
void Director_Clear();
Director* Director_Find(const std::string& name);   // the def's main instance (the level's control scripts)
ape::XmbNode Director_Def(const std::string& name);
// FUN_00372828: a new instance of a script, in `state` (its first state when empty); objects copied from `bind`
// (a Call: `params` = its <PARAM>s, `caller` gets OnCallScriptEnd when the instance's time is over)
// flags: Director_OneShotFlag (fire-and-forget from the start: its time-0 spawns count as its own),
// Director_OwnEffectsFlag (an entity's lifetime: its SpawnObject effects go with it)
enum : unsigned { Director_OneShotFlag = 1, Director_OwnEffectsFlag = 2 };
Director* Director_Start(const std::string& name, const std::string& state = std::string(), const Director* bind = nullptr,
                         const std::map<uint32_t, int>* params = nullptr, Director* caller = nullptr, unsigned flags = 0);
void Director_Stop(Director* d);                    // (+0x88 |= 0x200)
// marks a started instance fire-and-forget (Director::oneShot); returns it (nullptr stays nullptr)
Director* Director_OneShot(Director* d);
// how a one-shot's spawned entities are removed (the world installs it: world::World::Remove)
void Director_SetRelease(std::function<void(int entity)> fn);
// how long after its instance ended a spawned object goes (seconds of game time; 3 by default)
void Director_ReleaseDelay(float seconds);
// an entity removed after that delay (an effect replaced in its object slot)
void Director_ReleaseLater(int entity, float delay = -1.0f);
// the running instances: the level's main ones, the started ones (--leak-check)
void Director_Counts(size_t* main, size_t* started, size_t* releasing = nullptr);
void Director_UpdateAll(float dt);
// every running instance (main and started), for the world's lookups and the traces
std::vector<Director*> Director_All();
// BroadcastEvent (group, event) -> the game code's listeners
using BroadcastFn = std::function<void(const std::string& group, const std::string& event, const ape::XmbNode& action, int sender)>;
void Director_SetBroadcast(BroadcastFn fn);
// message boxes (h_4151629e: msg + ContinueMsg) -> the game code
using MessageBoxFn = std::function<void(const std::string& msg, const std::string& continueMsg)>;
void Director_SetMessageBox(MessageBoxFn fn);
// game notify flags (h_bfb3bf12 IsSet / h_19ea0bf7 SET: "AutosaveWarning"): kept by the caller (the save)
using NotifyFlagFn = std::function<bool(const std::string& flag, int set)>;   // set: -1 query, 0 / 1 store
void Director_SetNotifyFlags(NotifyFlagFn fn);
// the world's actions (GamePlayAnim, SpawnEntity, SetVisible, PushCamera ...: world/actions.cpp): true when handled
using ActionFn = std::function<bool(Director& d, const ape::XmbNode& action)>;
void Director_SetActionHandler(ActionFn fn);
// actions not run (sound, mix states ...): counted by name
const std::map<std::string, int>& Director_Unhandled();

} // namespace game
