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
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "../../director.h"
#include "../../world/hud.h"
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

// ---------------------------------------------------------------- HUD (the shared runtime: ape-common/world/hud.h)
using ape::Hud;
using ape::HudLayer;
using ape::HudText;
using ape::Director_ScriptSounds;
using ape::Hud_All;
using ape::Hud_Anchor;
using ape::Hud_Clear;
using ape::Hud_Find;
using ape::Hud_Hide;
using ape::Hud_LifetimeEvent;
using ape::Hud_LifetimeSounds;
using ape::Hud_RemoveClone;
using ape::Hud_Retrigger;
using ape::Hud_SetLayer;
using ape::Hud_SetMenuState;
using ape::Hud_Show;
using ape::Hud_ShowClone;
using ape::Hud_Update;
// the level's HUDs from its entity documents (the ENTF resources)
void Hud_Load(const std::vector<LevelXmb>& xmbs, const std::string& only = {});
// the shared HUD runtime's services from this engine (at start; again after a host game had its own: hackpack_guest.h)
void Hud_InstallHost();

// ---------------------------------------------------------------- directors
using ape::ActionFn;
using ape::BroadcastFn;
using ape::Director;
using ape::Director_OneShotFlag;
using ape::Director_OwnEffectsFlag;
using ape::MessageBoxFn;
using ape::NotifyFlagFn;

void Director_Load(const std::vector<LevelXmb>& xmbs);
void Director_Clear();
Director* Director_Find(const std::string& name);   // the def's main instance (the level's control scripts)
ape::XmbNode Director_Def(const std::string& name);
// FUN_00372828: a new instance of a script, in `state` (its first state when empty); objects copied from `bind`
// (a Call: `params` = its <PARAM>s, `caller` gets OnCallScriptEnd when the instance's time is over)
// flags: Director_OneShotFlag (fire-and-forget from the start: its time-0 spawns count as its own),
// Director_OwnEffectsFlag (an entity's lifetime: its SpawnObject effects go with it)
// ints: <int> variables set before its first state runs (a trigger's lifetime: playerIndex)
Director* Director_Start(const std::string& name, const std::string& state = std::string(), const Director* bind = nullptr,
                         const std::map<uint32_t, int>* params = nullptr, Director* caller = nullptr, unsigned flags = 0,
                         const std::map<uint32_t, int>* ints = nullptr);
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
void Director_SetBroadcast(BroadcastFn fn);
// message boxes (h_4151629e: msg + ContinueMsg) -> the game code
void Director_SetMessageBox(MessageBoxFn fn);
// game notify flags (h_bfb3bf12 IsSet / h_19ea0bf7 SET: "AutosaveWarning"): kept by the caller (the save)
void Director_SetNotifyFlags(NotifyFlagFn fn);
// the world's actions (GamePlayAnim, SpawnEntity, SetVisible, PushCamera ...: world/actions.cpp): true when handled
void Director_SetActionHandler(ActionFn fn);
// actions not run (sound, mix states ...): counted by name
const std::map<std::string, int>& Director_Unhandled();

} // namespace game
