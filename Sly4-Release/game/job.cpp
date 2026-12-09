// A level's game. See job.h.
//
// Data, all from the installed copy: the job (Scripts/Levels/<Episode>/Jobs/Episode*.xmb <Job iD jobScript ...> with
// its <DirScript path>s; the archive holds the .xmb of each .xml), its Goals (world/goals.h), the level's streamed
// clips (/Streaming/<group>.ftd) and its Havok files (the player's collision and triggers).
// The scripts run on the level's shared director with Sly 4's own actions (Job::Action below: the action registry is
// FUN_0045cc38, 269 actions by name hash; their parsers name the attributes) before the shared HUD and world actions.
#include "job.h"
#include "perfprobe.h"
#include "awards.h"
#include "cinematics.h"
#include "collectibles.h"
#include "treasureheist.h"
#include "photo.h"
#include "data.h"
#include "options.h"
#include "debug.h"
#include "game.h"
#include "level.h"
#include "player.h"
#include "climb.h"
#include "compass.h"
#include "radar.h"
#include "critters.h"
#include "damageswitch.h"
#include "spawners.h"
#include "teleporters.h"
#include "flow.h"
#include "safe.h"
#include "springboards.h"
#include "fishing.h"
#include "qtegame.h"
#include "motion.h"
#include "actors.h"
#include "projectiles.h"
#include "roller.h"
#include "eljefe.h"
#include "rumble.h"
#include "camerashake.h"
#include "skelmap.h"
#include "searchlight.h"
#include "sentrylight.h"
#include "lasers.h"
#include "progress.h"
#include "pilot.h"
#include "streaming.h"
#include "movie.h"
#include "localcoop.h"
#include "loading.h"

#include "agl/agl.h"
#include "audio/soundmgr.h"
#include "director.h"
#include "psarc.h"
#include "gui/gui_widget.h"
#include "gui/string_table.h"
#include "world/actions.h"
#include "world/death_sequence.h"
#include "world/hud.h"
#include "world/hud3d.h"
#include "world/goals.h"
#include "world/world.h"
#include "scene.h"
#include "xmb.h"

#include <GLFW/glfw3.h>

#include <algorithm>
#include <chrono>
#include <deque>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <optional>
#include <set>
#include <utility>
#include <vector>

namespace cane::sly4 {

namespace {

namespace audio = ape::audio;


std::string attr(const ape::XmbNode& n, const char* name) {
    const char* v = n.GetString(name);
    return v ? v : "";
}

// the controlled character's Game.Contextual.<character> icon (FUN_0047bff4): the player definition's vf 0x14 (+0xe4:
// h_db88854e), else its vf 0x10 (+0xe0: h_c9796122, "Sly", "Bentley", "CarmelitaFox" ...: FUN_000c7104 / FUN_000c6648),
// through FUN_0047beb0's table to the tuning's Game.Contextual.* names; any other: Sly's
std::string contextualName(const world::Entity& e) {
    uint32_t h = 0;
    if (e.def && e.def->node) {
        const char* v = e.def->node.GetString(0xdb88854eu);
        if (!v || !*v) v = e.def->node.GetString(0xc9796122u);
        if (v && *v) h = ape::HashName(v);
    }
    static const std::pair<uint32_t, const char*> kTable[] = {
        {0xdf0611f9u /* CarmelitaFox */, "Carmelita"}, {0xcac02187u /* CavemanCooper */, "CavemanCooper"},
        {0x933d1ee0u /* KidCooper */, "KidCooper"},    {0x88397820u /* Murray */, "Murray"},
        {0x72cc3493u /* Rioichi */, "Rioichi"},        {0x1d8c2817u /* Bentley */, "Bentley"},
        {0x04b05162u /* Salim */, "Salim"},            {0x00014120u /* Sly */, "Sly"},
        {0xe08bb723u /* SirGalleth */, "SirGalleth"}};
    for (const auto& [hash, name] : kTable)
        if (hash == h) return name;
    return "Sly";
}
std::string attr(const ape::XmbNode& n, uint32_t hash) {
    const char* v = n.GetString(hash);
    return v ? v : "";
}
// the job documents name .xml sources; the archive holds the cooked .xmb
std::string xmbPath(std::string path) {
    if (path.size() > 4 && path.compare(path.size() - 4, 4, ".xml") == 0) path.back() = 'b';
    return path;
}
// the level's name in the registry (Scripts/Sly4Levels.xmb <Level Name path>)
std::string levelName(const Assets& archive, const std::string& registryPath) {
    const auto registry = readXmb(archive, "Scripts/Sly4Levels.xmb");
    for (auto table = registry.FindRoot("AssetBuilderConfig").FirstChild(); table; table = table.NextSibling())
        for (auto l = table.FirstChild("Level"); l; l = l.NextSibling("Level"))
            if (ape::HashName(attr(l, "path")) == ape::HashName(registryPath)) return attr(l, "Name");
    return {};
}
// the episodes (Scripts/Levels/<Episode>/Jobs/Episode*.xmb), each loaded in turn
template <class F>
void forEpisodes(const Assets& archive, F&& f) {
    std::vector<std::string> names;   // (in the archive's order)
    archive.pack().ForEachFile([&](const std::string& name, const ape::InstallPack::File&) {
        if (name.find("/Jobs/Episode") != std::string::npos && name.ends_with(".xmb")) names.push_back(name);
    });
    for (const std::string& name : names) {
        auto doc = std::make_unique<ape::XmblDocument>(readXmb(archive, name));
        if (f(name, std::move(doc))) return;
    }
}

// Sly 4's director actions (names from their parsers' attribute names where the action's own is not recovered)
namespace act {
const uint32_t kSetEntity = ape::HashName("SetEntity"),
               kSpawnNamed = 0x1bc5155fu,      // EntityDef entityName: the IGC's actors, made once and bound
               kSetPosition = ape::HashName("SetPosition"),
               kPlayAnimation = 0xa6401484u,   // entity Animation Speed blend layer (+ h_8488565b: the sequence waits)
               kRunScript = 0xe37f3ce5u,       // DirScript (+ <Entity Name Value> parameters, h_8488565b: waits)
               kLetterbox = 0x2cb7712fu,       // visible (h_8488565b)
               kScreenFade = 0x1fe37f1cu,      // h_95b5e768 from, h_bf5bc441 to, Duration (h_8488565b)
               kPlayerControl = 0xb164c699u,   // enable reset
               kEnablePhysics = 0x76502f44u,   // entity enable
               kEntityVisible = 0x1ddc65f3u,   // entity child visible
               kObjectVisible = 0x90f19cf0u,   // Object / entity visible
               kEnableComponent = 0xcb5c709bu, // entity component enable
               kMusic = 0x8b642042u,           // Music
               kStopMusic = 0xf3813de4u,       // StopMusic (KeyOff)
               kMixState = 0x8b76abe7u,        // activate MixState CrossfadeDuration
               kDarkScreen = 0x7de1df64u,      // Enable DISTANCE (h_3fd77bf5) Ramp MinValue FadeTime: Game.DarkScreen.*
               kCameraRelease = 0x99f875feu,   // EaseOutTime: how the IGC's camera eases back to the game's
               kCameraLook = 0xb34002b5u,      // Player, minimum elevation, facing cone, continuous look time
               kGiveInventory = 0x44873509u,   // h_5ed8d24b (an Inventory component) Entity: a pocket's loot
               kScoreEvent = ape::HashName("ScoreEvent"),   // Data Type: a goal score (custom "KilledKeyRat" ...)
               kQte = 0x91949de3u,             // Button / WaitTime: the cinematic input task
               kChase = 0x6dbc265fu,           // FUN_000a3518 / FUN_000a3608: the Paris chase's steering task
               kTaskEvent = 0xfc622478u,       // Event group: an event to a task listener group (FUN_004378fc's)
               kEntityState = 0x53017fa7u,     // RefObject entity child state PropagateChildren h_f0ca0a04: a lifetime's state
               kStopSoundGroup = 0xe7024843u,  // ExclusivityGroup (h_08f06ad0, h_06fa4b5f): sounds stopped
               kAiState = 0xb39d2c46u,         // entity state Clip target Value h_80116c17: an AI's state
               kMash = 0x58a0f34cu,            // Button Player h_bd79437d ... <h_286a440c entity IdleAnim h_3ee71c7a>: button mash
               kFreezeScreen = 0x661993c7u,    // message FreezeScreenType (CarmelitaTitle, TitleMenu) <FreezeEntity>
               kPlayMovie = 0x226c3afdu,       // Name (Movies/...bik) scale OFFSET (h_8488565b: the sequence waits)
               // a list of movies (FUN_000a1d34: Name and <h_04624710 Name> children, played in order by
               // the app's movie state 12, FUN_004890c0); h_42e874aa names the script's int that gates it (0: nothing
               // plays, FUN_00433dbc); h_8488565b: the sequence waits. The Prologue's Intro Movies (the full story)
               kPlayMovieList = 0x9f8d96a1u,
               kEnableCollision = ape::HashName("EnableCollision"),   // worldRB Enable: a level body on / off
               kAbility = 0x694c0bd6u,         // h_75751b32 (the ability: Jump, Bomb, Sprint, Glide ...) Enable
               kRopeEnable = 0xd1bb9067u,      // Entity h_903b1e30: a rope (Rope_<kind><Name>_01) on / off
               kKill = ape::HashName("Kill"), kKillEntity = ape::HashName("KillEntity"),
               kDebugPrint = ape::HashName("DebugPrint");
const uint32_t kWaitFlag = 0x8488565bu;
// the job's variables (the job's <Uint Name Value>: newGame, frontEndResponse, loadFromSave)
const uint32_t kSetJobVars = 0xbf6b7fbbu,     // <Uint Name Value> children: store into the job
               kGetJobVars = 0xf77517afu,     // <Uint Name> children: the job's values into the script's variables
               kNewGameVar = 0x9c86e926u,     // StateVar: 1 in a new game
               kFullStoryVar = 0xe5b13789u,   // StateVar: New Game's "Want the full story?" answer
               kLoadedVar = 0x98474d43u;      // StateVar: 1 when the game was loaded from a save
}  // namespace act

// (the local split screen) the HUDs the shared bar shows instead of each view (game/localcoop.h)
constexpr const char* kBarHuds[] = {"CoinCounter", "BottleCounter", "MaskCounter"};


}  // namespace

std::string DefaultJob(const Assets& archive, const std::string& registryPath) {
    const std::string level = levelName(archive, registryPath);
    std::string job;
    if (level.empty()) return job;
    // (the first job of the episode whose first <Level> is this level: Paris Prologue -> Paris_Prologue)
    forEpisodes(archive, [&](const std::string&, std::unique_ptr<ape::XmblDocument> doc) {
        for (auto ep = doc->FindRoot("Episode"); ep; ep = ep.NextSibling("Episode")) {
            const auto l = ep.FirstChild("Level");
            const auto j = ep.FirstChild("Job");
            if (l && j && ape::HashName(attr(l, "Name")) == ape::HashName(level)) {
                job = attr(j, "iD");
                return true;
            }
        }
        return false;
    });
    return job;
}

struct Job::Impl {
    GameApp& app;
    Job* owner = nullptr;
    std::string job, goal;
    LevelSession* level = nullptr;
    world::Goals goals;
    Player sly;
    Cinematics cine;   // subtitles, the Binocucom talks
    Collectibles collectibles;   // the episode's masks and clue bottles in this level
    TreasureHeist heist;         // Microgame_ReturnTreasure: a treasure carried home
    void askTreasure(int treasure, int seat);   // FUN_00201ea4: the Yes / No box, Yes -> FUN_002025b0
    TreasureHeist::Carry treasureCarry(const world::Entity& collector) const;
    LootLibrary loot;            // (P1) the level's Inventory data (the guards' pockets)
    void startCollectibles();
    ClimbSet climbs;   // what Sly climbs on (game/climb.h)
    Binocucom bicom{app};   // (the binocucom and the photo goals, game/photo.h)
    // the HUDs up when the binocucom opened (RPCS3 photo1: the frame alone, the game's HUD gone) and their
    // first text, shown again as it closes
    std::vector<std::pair<std::string, std::string>> bicomHuds;
    // the HUDs a conversation's frame hid (FUN_002a8ae0's FUN_00365a54(0, 0): every HUD off while it opens;
    // state 5's end FUN_00365a54(1, 0) gives them back)
    std::vector<std::pair<std::string, std::string>> talkHuds;
    bool talkHudsHeld = false, talkHudsQueued = false;
    bool bicomHidden = false;   // (the character hidden once the binocucom camera reached the eye)
    float bicomOpenLen = 0;
    // the definition bicom's frame / component were last read from: the component is the definition's (FUN_0029fe68
    // reads it once, as the component starts), so the search of the level's entity documents runs again only for
    // another definition (an actor swap, a conversation's other entity), not every frame (2.8 ms in the Japan
    // hideout, ~4 ms in the village)
    const void* bicomFrameDef = nullptr;
    void bicomFrame(const world::Entity& player);
    // a player's binocucom: its frame and clips from its character's component, its shots
    struct BicomShot;
    void bicomFrame(const world::Entity& player, Binocucom& b, std::vector<BicomShot>& shots);
    bool talkBoxes(ape::Director& d, const ape::XmbNode& a);
    void updateCompass(float dt, bool active, bool l3);
    // the combat moves from the data for the player's character (Player::SetCombat)
    AttackLib attackLib;
    uint32_t jefeHitBy = 0;   // (the attack id that reached El Jefe last)
    void combatFor(const world::Entity& player, Player* who = nullptr);   // (who: another player's Player, the split screen)
    bool bHeld = false, clickHeld = false;
    std::string playerDef = "Sly";
    std::string levelName;   // the level's registry name ("Paris Streets": its goals' AssociatedLevel)
    std::string goalsPath;   // the job's goals (its jobScript: the hacking missions play their goals from it)
    // the spawners (the level's gameplay tags, GMTF: Sly_AISpawner / Sly_EntitySpawner on the spawner instances; the
    // AI settings, SETF: EnemySetting -> EntityDefName); a spawner group is the parent instance of its spawners
    std::vector<std::unique_ptr<ape::XmblDocument>> gameplayDocs;
    // the spawners and spawner groups as the original's spawn manager runs them (game/spawners.h)
    Spawners spawners;
    Teleporters teleporters;   // the Sly_Teleporter tags' entities, their contextual icons (game/teleporters.h)
    // the hub's safe (the entity class "Safe": the dial behind the episode's clue bottles, game/safe.h); its
    // Interact component is kept with the teleporters'
    Safes safes;
    Springboards springboards;   // the trampolines, awnings, catapults ...
    bool safeHold = false;     // FUN_0048a088(app, 0): the AI manager's entities held while a safe is dialled
    bool safeCamera = false;   // player 1's view was the safe's (the follow camera takes over from it after)
    void loadSafes();
    void loadSpringboards();
    // the Interact list (FUN_001978f0's ground state, FUN_0048fce0's prompt): the entity this player would use
    // now ("": none); the teleporters in its list marked (their "inRange")
    struct InteractPick {
        std::string name;    // a teleporter / an "active" goal entity
        int treasure = -1;   // or a treasure (game/collectibles.h)
        std::string text;    // its prompt (h_6e2ee341; empty: UI.Interact.UIInteractMsg)
        float minTime = 0;   // (its Interact definition's h_3a20269e: the use state's least time)
        bool any() const { return !name.empty() || treasure >= 0; }
    };
    // the player's Interact use state (FUN_001978f0 -> state (1, 6), FUN_0013f828): entered on the press with
    // the entity (the ground state returns: no move that frame); its first frame (substate 0) uses it (FUN_002b72dc;
    // refused: straight back to the ground state); then (substate 1) the player stands, held in place (no ground state:
    // no move, jump, attack, prompt), until the component is no longer active and the state's time has reached the
    // definition's least time (+0x74), the leaving frame still in it. No clip of its own: FUN_0013f828 plays none (the
    // entity's lifetime reacts to "active"). Not ported: the cancel inputs of +0x7c bits 27 / 28 (only while the
    // component stays active, which no use in the port does: the teleporters' NoTeleport use and the instant ones end
    // at once) and the body / IK switches (FUN_0035327c "both", vf 0x2c with bit 29).
    struct InteractHold {
        bool on = false, used = false;
        InteractPick pick;
        float time = 0;
    };
    InteractHold interactHold;   // player 1's
    // one frame of the hold (before the player's input is used): true while the player is in the use state (its input
    // then cleared but the look)
    bool holdInteract(InteractHold& h, PlayerInput& in, int seat, float dt);
    // the press: into the use state with the pick (the use itself on the state's first frame, the next)
    static void enterInteract(InteractHold& h, const InteractPick& pick, PlayerInput& in);
    static void clearInput(PlayerInput& in);
    InteractPick interactFor(const Player& p, int playerEntity);
    // a player's use of its pick with Circle: true when it took the press
    bool interactUse(const InteractPick& pick, int seat);
    // FUN_001eb8cc + GameApp state 7: a used teleporter with a destination
    void teleport(const std::string& name, int seat);
    bool abandonWarn = false;   // DAT_010bb750: the Ticker shows "$STR_HIDEOUT_ABANDONJOB_WARN" (FUN_0048fce0)
    std::map<const world::EntityDef*, InteractDef> interactDefs;
    std::set<std::string> interactMissing;   // (traced once: a wanted Interact entity absent / without the component)
    const InteractDef& interactDef(const world::EntityDef* def);
    // FUN_0048fce0: the HUD RightButtonAction with the candidate's text, hidden when there is none
    void interactPrompt(const InteractPick& pick);
    // the split screen: each view the prompt of its own player (FUN_0048fce0 runs the prompt for every player,
    // DAT_00f65ca0 +0x1d; the one RightButtonAction HUD then shows per view what its player's pass found)
    std::string interactPromptText(const InteractPick& pick) const;
    void viewPrompt(const InteractPick& pick);
    std::string promptShownText;      // the text the prompt was shown with
    bool viewPromptSet = false;
    InteractPick interactCandidate;   // player 1's this frame
    InteractPick mateCandidate;       // (the split screen: another player's; the one prompt shows for any player)
    // one spawn of a spawner (its entity at the frame, named): a guard gets its EnemySetting and path, El Jefe is the
    // boss, a critter its CritterSetting
    int spawnEntity(const std::string& def, const world::Mat4& at, const std::string& name, const std::string& setting,
                    const SpawnField* field, uint32_t spawner);
    std::string settingDef(const std::string& setting) const;   // EnemySetting -> EntityDefName (inherit)
    std::map<uint32_t, std::string> spawnerProxy;   // AI spawner instance -> its PartrolProxyPointName
    // the setting (h_3a034393) of the definition's AI component of that Type (FUN_000179c0: "Enemy", "ScriptedPath")
    std::string aiSettingOf(const std::string& def, const char* type = "Enemy");
    std::map<uint32_t, ape::XmbNode> enemySettings;   // EnemySetting Name ->
    EnemySetting enemySetting(const std::string& name) const;
    std::map<uint32_t, ape::XmbNode> scriptedPathSettings;   // ScriptedPathSetting Name ->
    ScriptedPathSetting scriptedPathSetting(const std::string& name) const;
    NavGraph nav;    // the level's NavGraph.bfx_res (game/navgraph.h)
    std::map<uint32_t, int> pathNodes;   // a proxy point's name hash -> its PathNode
    void loadPaths();
    Actors actors;   // the guards, breakables, bombs (game/actors.h)
    Projectiles shots;   // the projectiles: darts, shots, FireProjectile (game/projectiles.h)
    // the binocucom component's projectiles (Bentley's darts: <projectile Def h_d2ae4be6 interval
    // h_e33d410a ability>, FUN_002a11d8 takes the last one whose ability the character has) and the shoot state's
    // reload (FUN_0013fe78's group-3 state 1 until its time reaches the shot's interval)
    struct BicomShot {
        std::string def, ability;
        float interval = 0;
    };
    std::vector<BicomShot> bicomShots;
    float bicomReload = 0;
    bool bicomShoot(const float eye[3], const float fwd[3], float fovDeg, bool fire);
    bool bicomShoot(Player& who, const std::vector<BicomShot>& shots, float& reload, const float eye[3], const float fwd[3], bool fire);
    void fireProjectile(ape::Director& d, const ape::XmbNode& a);
    void blast(ape::Director& d, const ape::XmbNode& a);
    DamageSwitches damageSwitches;
    Rollers rollers;     // the Roller entities (CrankA: the Dragon Gate's, the sword gate's; game/roller.h)
    Critters critters;   // the Critter AI entities (game/critters.h)
    Fishing fishing;     // the fishing minigame, the goal element h_bf16dc69 (game/fishing.h)
    void* fishingGoal = nullptr;   // (its goal node: Goals::ElementDone)
    QteGame qteGame;     // the QTE minigame, the goal h_7a6e6b01 (Pretty in Pinker's dance, game/qtegame.h)
    std::string shakePrompt;   // the shake step's hint shown for the stick / the mouse
    void* qteGameGoal = nullptr;
    bool goalElsewhere = false;   // (the goal activated is in another level of the job: loading it)
    void startFishing(void* handle, const ape::XmbNode& element);
    void startQte(void* handle, const ape::XmbNode& element);
    // a HUD's LifetimeScript state run for its clips (GamePlayAnim object="This" at its TimeEvents' times:
    // the reticle's onTargetStart / onTargetEnd) and the character's AnimTree layers (its <Anim tree> -> <tree> nodes
    // h_19a18bc2 with their <ChannelMap> masks)
    struct HudClip {
        std::string hud, clip;
        float at = 0;
    };
    std::vector<HudClip> hudClips;
    std::map<std::string, int> reticleUsers;
    void hudLifetimeState(const std::string& hud, const char* state);
    void setupAnimTree(const world::Entity& player);
    void setupLayerIk(world::Entity& e, const std::set<uint32_t>& comps);
    ElJefe eljefe;   // Japan's boss (game/eljefe.h): set up at the first goal after his spawner
    int bossEntity = -1;
    bool devGoalSkip = false;   // (the debug menu completed a goal: the dev catch-ups may run)
    std::vector<world::SkeletonMapper> mappers;   // (the level's HKMF skeleton maps, game/skelmap.h)
    bool switchCostume(const std::string& def);   // the player entity as another costume of the same character
    bool l2Held = false;
    Searchlights lights;   // the entities' light projectors: the police helicopters' searchlights (game/searchlight.h)
    SentryLights sentries;   // the Sly_SentryLight tags' swinging gun lamps (game/sentrylight.h)
    void loadSentries();
    void updateSentries(float dt, bool control);
    Lasers lasers;           // the Sly_Laser* tags' beams and floor fields (game/lasers.h)
    void loadLasers();
    // the entity's lifetime state if its lifetime script has one (FUN_000daec8 / FUN_004cfa08), by name or "#hash"
    void lifetimeState(int entity, const char* state);
    // the level's TriggerFX definitions (Entities.xmb <TriggerFX Name objPrefix h_86fcd30d ScriptLifetime>): a trigger
    // whose name starts with objPrefix runs the lifetime director's onFirstEnter / OnEnter when the player goes in and
    // its onExit when he leaves (the tutorial's button prompts: TriggerAttach_ -> AttachReminder_On shows "X Jump" /
    // "O Interact"); h_86fcd30d: once. A trigger starts enabled (the trigger definition's StartEnabled, default 1:
    // FUN_0020d0c8 / FUN_0020c868 +0x19c bit 31); a goal's <Trigger> turns it on or off (FUN_003218b0 -> vf130,
    // world/goals.cpp enableChildren), as triggersOff keeps.
    struct TriggerFx {
        std::string prefix, script;
        bool once = false;
    };
    std::vector<TriggerFx> triggerFx;
    // TriggerDeath definitions bind the trigger's shape name to a React request.
    struct TriggerDeath {
        std::string shape;
        uint32_t type = 0;
        float damage = 0;
        bool prefix = false, forceRewind = false, forceDeath = false;
    };
    std::vector<TriggerDeath> triggerDeath;
    void loadDeathTriggers();
    void loadCamTriggers();
    void applyDeathTrigger(Player& p, const std::string& name);
    // the entity class h_bc6fa23b (FUN_001c5408, vtable 0xb16eb8: RatTrooper_Gas, the rats' gas cloud):
    // DamageAmount (def +0x150) and its <Trigger HalfSize OffsetPos ReactType IsAabb> (FUN_001c49e8) hurt a player in
    // the box as a hazard (vf 158, Player::EnvironmentDamage)
    void updateDamageTriggers();
    // the characters' fX component (CompFX_<x>, type 0x17, FUN_00290928): a typed reaction runs its
    // <Electricity / fire / Poison / ice DefName script timeout> script ("start" while the reaction plays, "end" after:
    // FUN_00275110); MurrayPoisonDamage: the gas puff and impact at Spine_2
    struct ReactFx {
        const Player* p = nullptr;
        Player::DamageType type = Player::DamageType::Impact;
        ape::Director* d = nullptr;
    };
    std::vector<ReactFx> reactFx;
    void updateReactFx(Player& p);
    // the level's TriggerWeather definitions (Entities.xmb <TriggerWeather Name objPrefix GridSize
    // h_f988a90e=VFx director>: Rooftops' TriggerWeather_LightRain01, its body in Effects/WeatherSystems/Rain.hkx). The
    // original's trigger (vtable 0xb1afc0): entering it (FUN_00223890) ends the other weather triggers' cells and
    // spawns (FUN_002228c8) a 3 x 3 x 3 grid of the VFx director, This = the entering character; each frame
    // (FUN_00222b18) the grid follows the render camera's eye ([[0xf65ca0] + 0x128168] + 0x360, RenderTarget_Primary):
    // more than 3 cells from the grid's centre -> every cell re-placed about the eye, more than half a cell on an axis
    // -> the centre moves one cell on that axis and the cells left behind are re-placed ahead; a re-placed cell gets its
    // localMatrix (identity rotation, the cell's centre) and "move". Leaving it (FUN_00223a7c): "end", the cells go, the
    // newest other weather trigger the character is in starts again.
    struct TriggerWeather {
        std::string prefix, director;
        float grid = 15;
    };
    std::vector<TriggerWeather> triggerWeather;
    // the level's camera behaviour triggers (Entities.xmb <h_fdc69c0f Name objPrefix BehaviorType="default"><DefaultParams
    // .../>: FUN_00217470, game/camera.h FollowCamera::Override): a player entering one (FUN_00218dd8) has its parameters
    // pushed on his camera's override stack, leaving it (FUN_002194dc) takes them off
    struct TriggerCamBehavior {
        std::string prefix;
        FollowCamera::Override params;
    };
    std::vector<TriggerCamBehavior> triggerCam;
    const TriggerCamBehavior* camTrigger(const std::string& name) const {
        const TriggerCamBehavior* best = nullptr;
        for (const TriggerCamBehavior& t : triggerCam)
            if (name.starts_with(t.prefix) && (!best || t.prefix.size() > best->prefix.size())) best = &t;
        return best;
    }
    void camTriggerEnter(Player& p, const std::string& name) {
        if (const TriggerCamBehavior* t = camTrigger(name)) {
            p.PushCameraOverride(ape::HashName(name), t->params);
            app.Trace("camera behaviour %s on (mask %#x)", name.c_str(), t->params.mask);
        }
    }
    void camTriggerExit(Player& p, const std::string& name) {
        if (camTrigger(name)) p.RemoveCameraOverride(ape::HashName(name)), app.Trace("camera behaviour %s off", name.c_str());
    }
    struct WeatherGrid {
        const TriggerWeather* def = nullptr;
        std::string trigger;
        float centre[3]{};
        ape::Director* cells[3][3][3]{};
    };
    std::vector<WeatherGrid> weather;   // the weather triggers the player is in, oldest first; the last one's cells run
    const TriggerWeather* weatherTrigger(const std::string& name) const {
        const TriggerWeather* best = nullptr;
        for (const TriggerWeather& t : triggerWeather)
            if (name.starts_with(t.prefix) && (!best || t.prefix.size() > best->prefix.size())) best = &t;
        return best;
    }
    void weatherCellsStart(WeatherGrid& g);
    void weatherCellsEnd(WeatherGrid& g);
    void weatherCellPlace(ape::Director* d, const WeatherGrid& g, int i, int j, int k);
    void weatherUpdate();
    // SpawnDebris (FUN_00093d50 reads it, FUN_00094378 runs it): each <Chunk Def OffsetPos OffsetRot> spawned at
    // RefObject's transform x its offset, given a linear impulse of `impulse` (+- h_863027a, the game's generator) along
    // the direction from RefObject x ImpulseOffset to the chunk (a random one when they coincide) and a random spin
    // within +- h_425e8628 degrees a second; the chunk definitions (Item Mass 1, NoCollide 1, GravityScalar 4.8,
    // LifetimeMax 3, fadeOutTime 2) fly under Havok.Default.Gravity x GravityScalar and fade over their last fadeOutTime
    struct Debris {
        int entity = -1;
        bphys::BodyId body = bphys::kNoBody;
        float vel[3]{}, spin[3]{};
        float life = 3, fade = 2, gravity = 1, age = 0;
    };
    std::vector<Debris> debris;
    void spawnDebris(ape::Director& d, const ape::XmbNode& a);
    void debrisUpdate(float dt);
    bool directorAlive(const ape::Director* d) const {
        if (!d) return false;
        for (const ape::Director* x : level->Directors().All())
            if (x == d) return !d->ended;
        return false;
    }
    const TriggerDeath* deathTrigger(const std::string& name) const {
        const TriggerDeath* best = nullptr;
        for (const TriggerDeath& t : triggerDeath) {
            if (!t.prefix && name == t.shape) return &t;
            if (t.prefix && name.starts_with(t.shape) && (!best || t.shape.size() > best->shape.size())) best = &t;
        }
        return best;
    }
    std::set<uint32_t> goalTriggers;                 // the triggers some goal enables
    std::map<uint32_t, int> triggerEnters;           // how often each was entered
    std::map<uint32_t, ape::Director*> triggerRun;   // the running lifetime per trigger
    std::map<uint32_t, std::string> triggerScript;   // and its script's name
    void triggerEnter(const std::string& name);
    void triggerExit(const std::string& name);
    void bindActors();
    void loadBreakables();
    struct PropDamage {
        std::string name, instance;
        int state = 0;
        bool final = false, destroy = false;
    };
    std::vector<PropDamage> propDamage;
    void updatePropDamage();
    void registerBreakable(world::Entity& entity);
    int spawnedItems = 0;   // the dispensers' items' names
    // every BREAKABLE item definition's geometry -> its NoDestroy (El Jefe's destroy boxes: NoTarget ones too)
    std::map<uint32_t, bool> breakableGeoms;
    // the level's <instances> Item entries' activation scripts (h_7973efa5: INST_PlatformAD2 -> DestroyPlanksB), started
    // by h_f7e87759 on the item (its lifetime's destroy / damage1 state)
    std::map<uint32_t, std::string> activationScripts;
    // the safes' <instances> entries' open script (h_675c8395: Japan Village's INST_Safe1 -> Japan_OpenSafe,
    // whose "open" state gives the JapanSafe award); openSafe runs it when the safe opens and records the state
    std::map<uint32_t, std::string> safeOpenScripts;
    bool openSafe(const std::string& instance);
    void entityEvent(const std::string& name, const std::string& event);
    void loadSpawners();
    ape::Director* failCutscene = nullptr;   // a failed goal's capture IGC: the job-fail screen after it
    // the IGC queue (GameApp +0x12820c, count +0x128214; FUN_0046c3d8 queues a goal's IsCutscene script, FUN_0048b830
    // runs and drops them): the first one in hides every HUD at once (FUN_0048b694(1) -> FUN_0035b984: each HUD's
    // vf0c, the meter reset to hidden without its outro), the queue's end shows them (FUN_0048b694(0) ->
    // FUN_00365a54(1): vf18, the meter's FUN_0036d900 -> FUN_00364d28 = its intro); while the queue holds an IGC the
    // meter is not shown (FUN_00364d28 / FUN_003655d0 skip while the count is not 0). RPCS3: no meter in the intro.
    std::vector<ape::Director*> igcQueue;
    bool meterPending = false;   // the meter is to show once the IGC queue is empty
    void queueIgc(ape::Director* d);
    void updateIgcQueue();
    // the goals' counter HUD (FUN_002e4040's pass over the active goals, game progress +0x64 bit 27 on): the
    // active goal's counter (Goals::ActiveCounter) shown on the HUD of its CounterType's name; taken away when that
    // goal completes (FUN_0036742c(type, 1, 1, 0))
    std::string counterHud;
    int counterGoal = -1, counterDone = -1, counterTotal = -1;
    void updateGoalCounter();
    // the job-fail screen (the JobFailScreen HUD, h_50ef70f0: "Job Failed!", the NOR set's msgFail, "X Try Again";
    // the world held under Game.JobFailScreen's blur and desaturation): Cross goes back to the goal's checkpoint
    struct JobFail {
        bool active = false;
        float time = 0, fx = 0, fxTarget = 0;
        std::string msg;
    } jobFail;
    void showJobFail();
    ape::XmbNode critterSetting(const std::string& def);
    void startFreeze(const ape::XmbNode& a, const ape::Director* d = nullptr);
    void updateFreeze(float dt);
    void retryJobFail();
    // The React wait leads into GameApp's death transition. Reload at the wipe's
    // covered state and reveal the checkpoint under its outro.
    struct Death {
        enum class Phase { Idle, React, Desaturate, Cover, Reveal };
        Phase phase = Phase::Idle;
        float time = 0, reactWait = 0, fadeDuration = 0;
        bool wipe = false, restart = false;
        std::vector<std::pair<std::string, std::string>> huds;

        bool BeforeRespawn() const { return phase != Phase::Idle && phase != Phase::Reveal; }
    } death;
    void updateDeath(float dt);
    // the rewind's static: the data's FX_RewindStatic HUD (Levels/UI/Effects/RewindStatic: STATIC_RewindStatic,
    // its lifetime RewindStatic_Effect's intro / outro) over the flight back to safe ground
    bool rewindStatic = false;
    // a cinematic had the view: the player camera starts from its last shot when control comes back
    bool cineCamera = false;
    bool cineFishing = false;   // (the view above is the fishing game's, not an IGC's)
    // (h_99f875fe) the cinematic's camera popped with a blend: the game's camera eases from this view over `time`
    struct CameraEase { world::Mat4 view; float fov = 55, time = 0; };
    std::optional<CameraEase> cameraEase;
    void deathWipeStats(bool hide);
    void updateJobFailFx(float dt);
    void toCheckpoint() {
        world::Mat4 where;
        if (world::Entity* e = w().Get(player); e && w().PointWorld(checkpoint, &where)) {
            w().SetTransform(*e, where);
            sly.Placed();
            if (checkpointAttach) sly.QueueCheckpointAttach();
        }
    }
    void enableSpawner(const std::string& name, bool on, int depth = 0);
    std::string checkpoint;
    bool checkpointAttach = false;
    bool jobDone = false;   // (reported to the save once)
    int player = -1;
    Compass compass;       // the radar component's objective compass (L3)
    int compassFor = -1;   // (the player entity it was set up for)
    bool compassCarrying = false;   // (the last frame's radar +0x922 bit 1)
    RadarHud radar;        // the radar HUD at the bottom right
    std::set<int> offRadar;   // the entities h_90f19cf0 visible="0" took off the radar (+0xb8 bit 37)
    bool radarLoaded = false;
    bool playerControl = false;
    bool cinematic = false;   // a director's camera clip owns the view (until h_99f875fe hands it back)
    bool cinematicSkippable = true;
    struct CameraLook {
        world::Mat4 shot;
        float fov = 0;
        float minUp = 0, minFacing = 0, duration = 0, held = 0;
    };
    std::optional<CameraLook> cameraLook;
    // the dark screen (h_7de1df64, run 0x9c1cc -> message Cb20ef0, vf08 0x42e0e0 / vf0c 0x42e140 ->
    // FUN_0048c70c: Game.DarkScreen.Enabled / Distance / Ramp / MinValue): the min value fades from the current one over
    // FadeTime (on: 1 - t / T x |min - current|; off: towards 1, then disabled); the IGCs' night silhouettes
    struct DarkScreen {
        bool enabled = false, fading = false, enable = false;
        float distance = 0, ramp = 1, minValue = 1, from = 1, to = 1, time = 0, length = 0;
        void apply() const { agl::SetDarkScreen(enabled, distance, ramp, minValue); }
        void update(float dt) {
            if (!fading) return;
            time += dt;
            if (time >= length) {
                fading = false, enabled = enable, minValue = to;
            } else {
                const float f = time / length, span = std::fabs(to - from);
                enabled = true, minValue = enable ? 1.0f - f * span : from + f * span;
            }
            apply();
        }
    } dark;
    bool letterbox = false;
    bool messageBox = false;   // a message box is open (h_4151629e): the game waits for Cross
    // (FUN_00489a80 with a Yes / No row: the first mask's question) Cross answers yes (this), Circle no; both close it
    std::function<void()> boxYes;
    std::function<void()> boxNo;   // (FUN_00489a80's No callback)
    bool boxAsk = false;
    std::vector<std::string> boxHeld;   // the HUDs whose clips the box holds
    std::vector<std::string> menuHidden;   // the HUDs HudsUnderMenu hid
    bool underMenu(const std::string& hud) const { return std::find(menuHidden.begin(), menuHidden.end(), hud) != menuHidden.end(); }
    float boxFx = 0;   // the box's pause screen (FUN_00470770: Game.PauseScreen's blur and tint), 0..1
    void updateBoxFx(float dt);
    void holdUnderBox() {
        for (const auto& [name, hud] : ape::Hud_All())
            if (hud->shown && !hud->paused && name != "Prompt") boxHeld.push_back(name), ape::Hud_Pause(name, true);
    }
    // the Paris chase's steering task (FUN_004360ec, update FUN_00436eb8): the van and its riders steered
    // sideways off their authored path (see updateChase)
    struct Chase {
        struct Pair {
            const char* name;
            int actor = -1, reference = -1;
        };
        std::array<Pair, 3> pairs{{{"TimeMachine"}, {"Sly"}, {"Murray"}}};
        std::string honk;                       // h_14929f25: the honk director
        bool active = false, input = false, ended = false, turn = false, bump = false;   // +0x90 / +0x91 / +0x92 / +0x93
        float deviation = 0, step = 0, roll = 0, cooldown = 0;                         // +0x80 / +0x84 / +0x8c / +0x88
        bool havePosition = false;
        float position[3]{}, previous[3]{};     // +0x70 / +0x60: the van's position (the phantom's sweep)
        uint32_t held = 0;
    } chase;
    void startChase(const ape::XmbNode& a);
    void updateChase(float dt, const ape::PadState& pad);
    // FUN_00434b18 waits for the action's mapped button or a positive WaitTime.
    struct Qte {
        uint32_t button = 0;
        bool active = false;
        float time = 0, limit = 0;
    } qte;
    // the button-mash cinematic task (h_58a0f34c: parser FUN_000a3108, run FUN_000a3434 -> task FUN_0043556c,
    // start FUN_004358f0, update FUN_00435b50): the Paris dogpile's "Mash". Each press of the Button (the ability's pad
    // button) raises the progress by h_3ee9a5e8 over h_3ee9a5e8 seconds (a linear interpolator, FUN_004a0e30 /
    // FUN_004a0a10), up to h_bd79437d; with no press it falls back to 0 at h_3eec218c units a second. The listed
    // entities hold their IdleAnim (looped) at 0, else their clip's frame at progress / max (FUN_000dc550: the camera
    // too). The task ends when a press aims at the max, or after h_32261aeb seconds whatever the input (< 0: never).
    struct Mash {
        bool active = false;
        uint32_t button = 0;
        float max = 1, step = 0, decay = 0, timeout = -1;
        float progress = 0, elapsed = 0;
        float from = 0, to = 0, t = 0, length = 0;   // the interpolator (its time / length; done when t >= length)
        struct Entry {
            int id = -1;
            std::string idle, anim;
        };
        std::vector<Entry> entries;
    } mash;
    void mashPlay(bool idle);
    void mashSet(float fraction);
    void updateMash(float dt, bool pressed);
    // a freeze screen (h_661993c7: the title cards SlyTitle / BentleyTitle / MurrayTitle / CarmelitaTitle, JobComplete):
    // GameApp's level state 8 (FUN_00489348 / FUN_0048a6d0); see startFreeze
    struct Freeze {
        bool active = false;
        float time = 0, duration = 0;
        std::string hud, mixState;
        std::vector<int> entities;   // <FreezeEntity Name> (at most 6): they keep running
    } freeze;
    // a movie (h_226c3afd: Prologue_Flash_Carmelita.bik) over everything, the sequence waiting for it
    std::unique_ptr<BinkMovie> movie;
    std::deque<std::string> movieQueue;   // (h_9f8d96a1: the list's movies after the one playing)
    MovieFrame movieNext;
    bool movieHaveNext = false;
    float movieTime = 0;
    agl::Texture2D movieTexture = 0;
    struct Fade {
        uint8_t from[4]{0, 0, 0, 0}, to[4]{0, 0, 0, 0};
        float duration = 0, time = 0;
        bool active = false;
    } fade;
    std::map<uint32_t, int32_t> jobVars;
    std::string freeRoamSpawn;   // between the jobs: the player's spawn point
    bool freeRoam = false;
    std::function<void(const std::string&, int)> onTrigger;
    int lastUser = 0;   // (the local split screen: the player who used an "active" goal last: a console's mission is its)
    float autoplayTime = 0;
    double mouseX = 0, mouseY = 0;
    bool mouseKnown = false, spaceHeld = false, qHeld = false, eHeld = false, fHeld = false;

    Impl(GameApp& a, std::string j, std::string g) : app(a), job(std::move(j)), goal(std::move(g)) {}
    world::World& w() { return level->World(); }
    int entityOf(ape::Director& d, const std::string& name);
    // the job's version of a character: its <h_54004ddd Name OriginalName> list (Murray -> MadameMurray,
    // Bentley -> BentleyBartender), else the name itself. The episode parser FUN_002db968 keeps 0xc-byte records (Name,
    // OriginalName, h_ba3bd856 / h_abb46be6 / h_b15553d6 bytes): only OriginalName renames. (a name-prefix
    // match made Sushi Startup's goals (associatedDef "Rioichi") play Rioichi_NoHood_PC, the list's hideout-only
    // h_ba3bd856="0" entry; RPCS3 plays the hooded Rioichi.)
    std::vector<std::pair<std::string, std::string>> jobActors;   // (Name, OriginalName)
    std::string jobActor(const std::string& who) const {
        if (who.empty()) return who;
        for (const auto& [name, original] : jobActors)
            if (!original.empty() && ape::HashName(original) == ape::HashName(who)) return name;
        return who;
    }
    void spawnPlayer(const ape::XmbNode& goal);
    void placeCompanions(const ape::XmbNode& goal);
    std::vector<int> companions;   // the goal's other characters: Player02_Controllable ... in slot order
    // the in-game HUD: the character's (its icon and health: the HUD named after the player's definition), the coin
    // counter, and the objective ticker with a new goal's Text (Goal.Ticker.DisplayTime)
    void showHud(const std::string& goalText);
    void updateTicker();
    void updateGoalTimer();
    int goalTimerShown = -1;   // (the whole seconds the timer HUD shows, -1: hidden)
    void showTicker(const std::string& text);
    // the actor's own meter HUD is in the level but its prefab's clips are not
    bool meterNeedsData(const std::string& actor) {
        const ape::Hud* h = nullptr;
        for (const auto& [name, hud] : ape::Hud_All())
            if (ape::HashName(name) == ape::HashName(actor)) h = hud.get();
        if (!h || !h->node || h->node.NameHash() != 0xd22f2156u) return false;
        return !w().Anims().Find(h->prefix + "_Intro");   // (world/hud.cpp: the meter's clips)
    }
    // the streamed groups this level was loaded with (Job::Prepare), and an actor's own: its definition's
    // AsyncFileGroup / h_f17775ac <AsyncFileGroup Name> list through its FROM chain (the groups the original streams
    // in with the actor: CarmelitaFox -> Carmelita_Sound, CarmelitaFox_Animation), else <Actor>_Animation / the name
    // before its first '_'. An actor defined in the level whose groups were not streamed in (Carmelita picked for a
    // seat in Paris, whose data defines her for the title card but streams only the gang's clips) has no clips: it stood
    // in its bind pose. Such an actor reloads the level with it, as one the level does not define.
    std::set<std::string> streamedGroups;
    std::vector<std::string> actorGroups(const std::string& actor) {
        std::vector<std::string> out;
        const Assets& archive = app.Archive();
        const world::EntityDef* d = w().Def(actor);
        for (int depth = 0; d && d->node && depth < 8; ++depth) {
            if (const char* g = d->node.GetString("AsyncFileGroup"); g && *g) out.push_back(g);
            for (auto list = d->node.FirstChild(0xf17775acu); list; list = list.NextSibling(0xf17775acu))
                for (auto g = list.FirstChild("AsyncFileGroup"); g; g = g.NextSibling("AsyncFileGroup"))
                    if (const char* n = g.GetString("Name"); n && *n) out.push_back(n);
            if (!out.empty()) break;
            const char* from = d->node.GetString("FROM");
            d = from && *from ? w().Def(from) : nullptr;
        }
        if (out.empty())
            for (const std::string& n : {actor, actor.substr(0, actor.find('_'))})
                if (!n.empty() && archive.contains("Streaming/" + n + "_Animation.ftd")) {
                    out.push_back(n + "_Animation");
                    break;
                }
        std::erase_if(out, [&](const std::string& g) { return !archive.contains("Streaming/" + g + ".ftd"); });
        return out;
    }
    bool animsNeedData(const std::string& actor) {
        for (const std::string& g : actorGroups(actor))
            if (!streamedGroups.count(g)) return true;
        return false;
    }
    void showMeterHud();   // the player's character meter HUD (its costume's own when it has one)
    std::string meterOf(const std::string& def);
    int hudCoins = -1;
    float bossHealth = -1;   // (the boss meter's shown value)
    std::string hudPlayer, hudShown;   // (the definition the HUD is for, the meter HUD shown for it)
    int hudPower = -1;   // the power bar shown on the meter (-1: not set yet for this meter)
    bool hudAlert = false;   // the meter's alert indicator up
    std::string alertPart;   // the meter part it hangs on (the lifetime's AttachObject Part=)
    // (the local split screen) who is in each trigger (0 player 1, the seats): a TriggerFX script's enter runs as the
    // first player goes in, its exit as the last one leaves (the original's "the player" being any of them); with one
    // player this is triggerEnter / triggerExit as they were
    struct Occupants {
        std::string name;
        std::set<int> in;
    };
    std::map<uint32_t, Occupants> occupants;
    void enterBy(int who, const std::string& name) {
        Occupants& o = occupants[ape::HashName(name)];
        const bool first = o.in.empty();
        o.name = name, o.in.insert(who);
        if (first) triggerEnter(name);
    }
    void exitBy(int who, const std::string& name) {
        const auto it = occupants.find(ape::HashName(name));
        if (it == occupants.end()) {
            if (who == 0) triggerExit(name);
            return;
        }
        it->second.in.erase(who);
        if (it->second.in.empty()) occupants.erase(it), triggerExit(name);
    }
    void leaveTriggers(int who) {   // (a player out of the world: the triggers it was in, left)
        std::vector<std::string> gone;
        for (auto& [h, o] : occupants)
            if (o.in.erase(who) && o.in.empty()) gone.push_back(o.name);
        for (const std::string& n : gone) occupants.erase(ape::HashName(n)), triggerExit(n);
    }
    void showAlert(const std::string& hud, bool on);   // (the meter HUD whose alert lights)
    bool mateShown() const {   // (the local split screen: another player is in the world)
        for (const auto& m : mates)
            if (m && !m->hidden) return true;
        return false;
    }
    // the character HUD's health meter (h_d22f2156 MeterHealth: the bar's u offset, Hud3D_SetMeter): the shown value
    // eases to health / HealthMax over the meter's InterpDuration; set every frame (unset, the bar's own UV scroll ran
    // and the meter cycled through red wedges)
    float hudHealth = -1;
    std::string goalText;   // the active goal's Text (the ticker)
    void updateHealthMeter(float dt);
    void registerDebug();   // the debug menu's hooks (game/debug.h; Debug mode only)
    // the player entity replaced by the actor's where the player stands (its definition in the level)
    bool swapTo(const std::string& actor, std::string* why);
    bool action(ape::Director& d, const ape::XmbNode& a);
    // more of Sly 4's director actions (the Japan jobs' scripts; see moreActions), the scene's iProps
    // (INST_*) as entities for the scripts that name them, the triggers the scripts turned off
    bool moreActions(ape::Director& d, const ape::XmbNode& a);
    // a movie from the installation over everything (false: it is not installed / not playable); the list's next one
    bool startMovie(std::string path) {
        std::transform(path.begin(), path.end(), path.begin(), [](unsigned char c) { return char(std::toupper(c)); });
        try {
            movie = std::make_unique<BinkMovie>(installedFile(app.Root(), app.Manifest(), path));
            movieHaveNext = movie->Next(&movieNext);
            movieTime = 0;
            app.Trace("movie %s", path.c_str());
            return true;
        } catch (const std::exception& e) {
            app.Trace("movie %s: %s", path.c_str(), e.what());
            return false;
        }
    }
    void nextMovie() {
        while (!movie && !movieQueue.empty()) {
            const std::string path = movieQueue.front();
            movieQueue.pop_front();
            startMovie(path);
        }
    }
    int adoptIProp(const std::string& name);
    // the level's <instances> records by Name hash (the entity documents' per-instance entries)
    std::map<uint32_t, ape::XmbNode> instanceRecords;
    bool instanceRecordsRead = false;
    ape::XmbNode instanceRecord(const std::string& name);
    void readIPropDefs();
    void startIPropLifetimes();
    std::map<uint32_t, std::string> iPropDefs;   // geometry (objDefName / objInstName) hash -> entity definition
    bool iPropDefsRead = false;
    std::set<uint32_t> triggersOff;

    // ---- the local split screen (game/localcoop.h, docs/COOP.md "Sly 4"): the other players (seats 2..4), each its own
    // character entity (Player02_Controllable ..., the original's player slot names), Player (player 1's collision,
    // its own camera, moves and health) and pad; out of the world in the full-screen moments (cinematics, movies, the
    // freeze screens, the job-fail screen, the binocucom), back next to player 1 after them. With one player none of
    // this runs.
    struct Mate {
        int seat = 0;
        std::string def;        // the definition it plays now
        int entity = -1;
        Player p;
        bool hidden = true;     // not in the world: waiting to join, or a full-screen moment
        float wait = 0;         // player 1 free to play this long (it joins after 0.5 s)
        float inWorld = 0;      // since it joined / was put back
        bool spaceHeld = false, qHeld = false, eHeld = false, fHeld = false, l2Held = false;   // (the keyboard's edges)
        double mouseX = 0, mouseY = 0;
        bool mouseKnown = false;
        float hudHealth = -1;   // (its meter's shown value in its view)
        uint32_t jefeHitBy = 0; // (the attack id that reached El Jefe last)
        std::string meter;      // its character's meter HUD when it is not player 1's (shown, drawn in its view only)
        std::string meterOut;   // the meter it gave up on a switch, playing its outro: drawn in its view only
        std::string costume, costumeOf;   // (L2: the costume it wears over its chosen character)
        std::string missing;    // (the definition this level lacks: reported once)
        // its own binocucom (R3), as player 1's: its frame (its character's), view, zoom, photos and GUI, in its
        // own view only (Job::BeginView)
        std::unique_ptr<Binocucom> bicom;
        std::vector<BicomShot> bicomShots;
        float bicomReload = 0, bicomOpenLen = 0;
        InteractPick interactCandidate;   // its Interact list's pick this frame: its own prompt in its view
        InteractHold interactHold;        // its Interact use state
    };
    void mateBicom(Mate& m, uint32_t pressed, uint32_t held, PlayerInput& in, bool control, float dt);
    void closeMateBicom(Mate& m);
    // the split views' per-view state: the characters hidden in their own first-person binocucom view, the
    // HUDs a binocucom view hides (put back by the next view and EndViews)
    std::vector<int> viewHiddenEntities;
    std::vector<std::string> viewHiddenHuds;
    void restoreView();
    std::array<std::unique_ptr<Mate>, 3> mates;
    PlayerInput mateInput(Mate& m, const ape::PadState& pad, float dt, uint32_t* pressed, uint32_t* held);
    bool mateCostume(Mate& m, const std::string& def);
    bool mateViewOverride = false;   // (El Jefe's tower camera is on: each other player takes its own, ElJefe::Camera)
    bool earsSet = false;   // (the other players' ears are with the sound manager)
    float mateView[16]{}, mateViewFov = 55;
    Mate* viewMate(int view) const {
        int k = 0;
        for (const auto& m : mates)
            if (m && !m->hidden && ++k == view) return m.get();
        return nullptr;
    }
    bool viewSaved = false, viewHudSaved = false;
    world::Mat4 savedCam;
    float savedFov = 55;
    // a view's meter HUD at its player's shown value: the meter the view draws (another player's own meter
    // when its character's differs from player 1's), not player 1's; unset, that meter's bar ran its own UV scroll and
    // player 2's ring spun red wedges round for ever
    void setMeter(const std::string& meter, float value) {
        const ape::Hud* h = meter.empty() ? nullptr : ape::Hud_Find(meter);
        if (h && h->node && h->node.NameHash() == 0xd22f2156u && value >= 0) world::Hud3D_SetMeter(meter, value);
    }
    std::vector<std::array<float, 3>> trail;   // player 1's recent footing (where the others join)
    float trailClock = 0;
    // the moments player 1's view fills the screen: the cinematics, movies, freeze and job-fail screens (the others
    // leave the world and join again next to him after them), and his binocucom, a message box, the quick-time steal
    // (the others wait where they are)
    bool fullScreenMoment() const { return cinematic || letterbox || movie || freeze.active || jobFail.active || failCutscene; }
    // (player 1's binocucom no longer: every player has its own, in its own view; a conversation's frame does)
    bool soloMoment() const { return fullScreenMoment() || messageBox || bicom.TalkOpen() || qte.active || mash.active; }
    std::string mateDef(int seat) const {
        std::string d = coop::CharacterOf(seat);
        return d.empty() ? playerDef : d;
    }
    void updateMates(float dt, bool control);
    bool placeMate(Mate& m, bool refill = true);
    void hideMate(Mate& m);
    void hideMateMeter(Mate& m);
    void viewHuds(const std::string& meter, bool bar, int seat);   // (the HUDs one view draws: its player's meter, the counters)
    void endViewHuds();
    void setPower(const std::string& meter, const Player& p);
    std::vector<std::pair<std::string, bool>> viewShown;
    bool viewAlert = false;   // (a view set the alert lights of its player)
    void removeMates();
    template <class F>
    void forMates(F&& f) {
        for (const auto& m : mates)
            if (m && !m->hidden && w().Get(m->entity)) f(*m);
    }
};

Job::Job(GameApp& app, std::string job, std::string goal) : m(std::make_unique<Impl>(app, std::move(job), std::move(goal))) {
    m->owner = this;
    camshake::Clear();   // (the effects manager is the level's, FUN_002ee304)
}
Job::~Job() {
    camshake::Clear();
    if (m->earsSet) audio::SetExtraListeners({});
    agl::SetDarkScreen(false);
    if (m->level && m->level->Loaded()) m->level->World().sneaking = nullptr, m->level->World().surfaceType = nullptr, m->level->SetListenerTarget(nullptr);
    if (m->movieTexture) agl::DestroyTexture2D(m->movieTexture);
    dbg::ClearHooks();
    if (m->level && m->level->Loaded()) m->fishing.Stop(), m->qteGame.Stop();
    m->goals.Clear();
    m->cine.Clear();
    m->bicom.ClearTalk(nullptr);
}

// the fishing goal element's start (FUN_003b39a8): the meter taken away (FUN_0036d288), the minigame on
void Job::Impl::startFishing(void* handle, const ape::XmbNode& element) {
    fishingGoal = handle;
    if (!hudShown.empty() && ape::Hud_Find(hudShown) && ape::Hud_Find(hudShown)->shown) {
        ape::Hud_Hide(hudShown);
        world::Hud3D_HideNow(hudShown);
        meterPending = true;
    }
    Fishing::Host h;
    h.world = &w();
    h.player = &sly;
    h.critters = &critters;
    h.startScript = [this](const std::string& script) { return level->Directors().Start(script); };
    h.enableSpawner = [this](const std::string& group, bool on) { enableSpawner(group, on); };
    h.complete = [this] { goals.ElementDone(fishingGoal); };
    h.blocked = [this] { return !igcQueue.empty() || messageBox; };
    h.tuning = [this](const char* name, float fallback) { return app.GameTuning().Float(name, fallback); };
    h.trace = [this](const std::string& l) { app.Trace("%s", l.c_str()); };
    fishing.Start(element, std::move(h));
}

// the QTE goal's minigame (vf 0x6c 0x33b91c: FUN_003d3704 creates it, FUN_0047c550 installs it, vf 8 starts it)
void Job::Impl::startQte(void* handle, const ape::XmbNode& element) {
    qteGameGoal = handle;
    QteGame::Host h;
    h.world = &w();
    h.player = &sly;
    h.playerEntity = [this] { return w().Get(player); };
    h.startScript = [this](const std::string& script) { return level->Directors().Start(script); };
    // the button copies' lifetimes: "This" = the copy, their spawned effects released at their end
    h.startBound = [this](const std::string& script, int entity) -> ape::Director* {
        const std::map<uint32_t, int> params{{ape::HashName("This"), entity}};
        return level->Directors().Start(script, {}, nullptr, &params, nullptr,
                                        ape::Director_OwnEffectsFlag | ape::Director_ReleaseEffectsOnEndFlag);
    };
    h.running = [this](ape::Director* d) {
        for (ape::Director* x : level->Directors().All())
            if (x == d && !x->ended) return true;
        return false;
    };
    h.startIgc = [this](const std::string& script) -> ape::Director* {
        ape::Director* d = level->Directors().Start(script);
        if (d) d->oneShot = true, queueIgc(d);
        else app.Trace("qte: IGC %s not found", script.c_str());
        return d;
    };
    h.igcBusy = [this](ape::Director* d) {
        for (ape::Director* x : level->Directors().All())
            if (x == d && !x->ended && !x->Finished()) return true;
        return std::find(igcQueue.begin(), igcQueue.end(), d) != igcQueue.end();
    };
    h.blocked = [this] { return !igcQueue.empty(); };
    h.pauseSequence = [this](const std::string& seq, bool paused) {
        for (ape::Director* d : level->Directors().All()) d->PauseSequence(seq, paused);
    };
    h.endSequence = [this](const std::string& seq) {
        for (ape::Director* d : level->Directors().All()) d->EndSequence(seq);
    };
    h.fade = [this](float seconds, bool toBlack) {
        const uint8_t clear[4]{0, 0, 0, 0}, black[4]{0, 0, 0, 255};
        std::copy_n(toBlack ? clear : black, 4, fade.from);
        std::copy_n(toBlack ? black : clear, 4, fade.to);
        fade.duration = seconds, fade.time = 0, fade.active = true;
    };
    h.fading = [this] { return fade.active && fade.time < fade.duration; };
    h.complete = [this] { goals.ElementDone(qteGameGoal); };
    h.failed = [this] { goals.ElementFailed(qteGameGoal); };
    h.meter = [this] { hudHealth = -1; };
    // the shake step's cameras (the camera manager's animated camera) and the player's anim speed
    h.playCamera = [this](const std::string& clip, bool loop) {
        return w().PlayCamera(clip, 1.0f, 0.25f, loop ? world::EndState::Loop : world::EndState::Hold);
    };
    h.cameraDone = [this] { return w().Camera().animDone; };
    h.animSpeed = [this](float speed) {
        if (world::Entity* e = w().Get(player)) e->player.speed = speed;
    };
    h.tuning = [this](const char* name, float fallback) { return app.GameTuning().Float(name, fallback); };
    h.trace = [this](const std::string& l) { app.Trace("%s", l.c_str()); };
    qteGame.Start(element, std::move(h));
}

void Job::Prepare(hp::Cooked& cooked, const std::vector<std::string>& streamed) {
    const Assets& archive = m->app.Archive();
    GameApp& app = m->app;
    // the level's directory (the cooked member's: Levels/Paris/Streets/All_Combined.san.cooked)
    std::string path;
    for (const auto& r : cooked.resources)
        if (r.group == "LVLF") {
            path = r.path;
            std::replace(path.begin(), path.end(), '\\', '/');
            path = path.substr(0, path.rfind('/'));
            if (path.starts_with("Scripts/Levels/")) path = path.substr(15);
        }
    // the level's navigation graph (FUN_000106ec: "Levels/%s/NavGraph.bfx_res")
    m->nav.Clear();
    if (!path.empty() && archive.contains("Levels/" + path + "/NavGraph.bfx_res")) {
        const bool ok = m->nav.Load(readMember(archive, "Levels/" + path + "/NavGraph.bfx_res", 16u << 20));
        app.Trace("navgraph %s: %s, %zu polygons", path.c_str(), ok ? "ok" : "unreadable", m->nav.Size());
    }
    // the streamed animations: the playable characters' (/Streaming/<Character>_Animation.ftd) and the level's
    // async file groups (Levels.xmb <AsyncFileGroup iD>: /Streaming/<iD>.ftd, the IGCs' clips)
    {
        std::vector<std::string> groups{"Sly_Animation", "Bentley_Animation", "Murray_Animation"};
        // the job's own characters too (its associatedDef and <h_54004ddd Name> list: Rioichi, Carmelita, the
        // ancestors) and the free-roaming player: <Actor>_Animation.ftd, else the name before its first '_'
        // (Rioichi_NoHood_PC -> Rioichi), Madame Murray's are Murray's, Carmelita's CarmelitaFox's
        {
            std::vector<std::string> actors{m->playerDef};
            for (const std::string& a : app.CoopActors()) actors.push_back(a);   // (the local split screen's, and its preload)
            if (const progress::JobInfo* j = progress::Ready() ? progress::Data().Job(m->job) : nullptr) {
                actors.push_back(j->character);
                actors.insert(actors.end(), j->playable.begin(), j->playable.end());
                // and every character its goals play as (associatedDef / associatedPlayer: Sushi Startup is
                // Rioichi's though its job names Sly; without his group his own clips, the blade spin's, are missing)
                if (!j->script.empty() && archive.contains(j->script)) {
                    const auto goals = readXmb(archive, j->script);
                    std::function<void(const ape::XmbNode&)> walk = [&](const ape::XmbNode& n) {
                        for (const char* k : {"associatedDef", "associatedPlayer"})
                            if (const char* v = n.GetString(k); v && *v) actors.push_back(v);
                        for (auto c = n.FirstChild(); c; c = c.NextSibling()) walk(c);
                    };
                    for (auto r = goals.Root(0); r; r = r.NextSibling()) walk(r);
                }
            }
            // (AN1) an actor definition names its own streamed groups: its AsyncFileGroup attribute
            // (MadameMurray: Murray_Animation) and its h_f17775ac list of <AsyncFileGroup Name> (MurrayMarine:
            // Murray_Animation, Murray_Sound), through its FROM chain -- the groups the original loads with the actor
            std::deque<ape::XmblDocument> entityDocs;
            std::map<uint32_t, ape::XmbNode> defs;
            for (const auto& r : cooked.resources)
                if (r.group == "ENTF") {
                    entityDocs.push_back(readXmb(r.data, r.path));
                    for (auto root = entityDocs.back().Root(0); root; root = root.NextSibling())
                        for (auto ds = root.FirstChild("Defs"); ds; ds = ds.NextSibling("Defs"))
                            for (auto d = ds.FirstChild(); d; d = d.NextSibling())
                                if (const char* n = d.GetString("Name"); n && *n) defs.emplace(ape::HashName(n), d);
                }
            auto defGroups = [&defs](const std::string& actor) {
                std::vector<std::string> out;
                auto it = defs.find(ape::HashName(actor));
                for (int depth = 0; it != defs.end() && depth < 8 && out.empty(); ++depth) {
                    const ape::XmbNode d = it->second;
                    if (const char* g = d.GetString("AsyncFileGroup"); g && *g) out.push_back(g);
                    for (auto list = d.FirstChild(0xf17775acu); list; list = list.NextSibling(0xf17775acu))
                        for (auto g = list.FirstChild("AsyncFileGroup"); g; g = g.NextSibling("AsyncFileGroup"))
                            if (const char* n = g.GetString("Name"); n && *n) out.push_back(n);
                    const char* from = d.GetString("FROM");
                    it = from && *from ? defs.find(ape::HashName(from)) : defs.end();
                }
                return out;
            };
            for (std::string a : actors) {
                if (const std::vector<std::string> own = defGroups(a); !own.empty()) {
                    for (const std::string& g : own)
                        if (std::find(groups.begin(), groups.end(), g) == groups.end() && archive.contains("Streaming/" + g + ".ftd")) groups.push_back(g);
                    continue;
                }
                // (an actor without a definition in the level's data, or one naming none: <Actor>_Animation, else the
                // name before its first '_')
                for (const std::string& n : {a, a.substr(0, a.find('_'))}) {
                    const std::string g = n + "_Animation";
                    if (n.empty() || std::find(groups.begin(), groups.end(), g) != groups.end()) continue;
                    if (archive.contains("Streaming/" + g + ".ftd")) {
                        groups.push_back(g);
                        break;
                    }
                }
            }
        }
        // the costumes Sly can put on (every episode's DisguiseDef): their clips are streamed under the
        // definition's own name (/Streaming/Sly_SamuraiArmor.ftd: Shield_Charge_*, the armor's Idle / Walk ...)
        if (progress::Ready())
            for (const progress::EpisodeInfo& ep : progress::Data().episodes)
                if (!ep.costume.empty() && std::find(groups.begin(), groups.end(), ep.costume) == groups.end() &&
                    archive.contains("Streaming/" + ep.costume + ".ftd"))
                    groups.push_back(ep.costume);
        const auto definition = readXmb(archive, "Scripts/Levels/" + path + "/Levels.xmb");
        for (auto l = definition.Root(0).FirstChild("Level"); l; l = l.NextSibling("Level"))
            for (auto g = l.FirstChild("AsyncFileGroup"); g; g = g.NextSibling("AsyncFileGroup")) groups.push_back(attr(g, "iD"));
        StreamedAnims total;
        const auto streamStart = std::chrono::steady_clock::now();
        m->streamedGroups.clear();
        for (const std::string& g : groups) {
            const std::string member = "Streaming/" + g + ".ftd";
            if (!archive.contains(member)) continue;
            m->streamedGroups.insert(g);
            // one AddActors streamed in already: its clips are all in the level (the read would add none)
            if (std::find(streamed.begin(), streamed.end(), g) != streamed.end()) continue;
            const auto bytes = readMember(archive, member, 64u << 20);
            const StreamedAnims s = addStreamedAnimations(cooked, bytes);
            total.added += s.added, total.present += s.present, total.failed += s.failed;
        }
        std::string names;
        for (const std::string& g : groups) names += (names.empty() ? "" : ",") + g;
        app.Trace("streamed animations: %zu groups (%s), %zu added, %zu already in the level, %zu failed", groups.size(), names.c_str(),
              total.added, total.present, total.failed);
        if (std::getenv("SLY4_MEM_TRACE"))   // (developers: the streamed groups' time)
            app.Trace("streamed animations read in %.0f ms",
                      std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - streamStart).count());
    }
    if (const char* f = std::getenv("SLY4_LIST_RESOURCES"))   // developers: the cooked level's resources whose path has f
        for (const auto& r : cooked.resources)
            if (r.path.find(f) != std::string::npos) app.Trace("resource %s %s %zu", r.group.c_str(), r.path.c_str(), r.data.size());
    // the skeleton maps (HKMF: SKELMAP_SlyToRioichi ...): Sly's clips on the ancestors' skeletons
    m->mappers.clear();
    for (const auto& r : cooked.resources)
        if (r.group == "HKMF") {
            std::string err;
            for (world::SkeletonMapper& sm : ReadSkeletonMappers(r.data, &err)) {
                sm.name = r.path;
                app.Trace("skeleton map %s: %s -> %s, %zu simple, %zu chains, %zu unmapped, type %d", r.path.c_str(), sm.skeletonA.c_str(),
                          sm.skeletonB.c_str(), sm.simple.size(), sm.chains.size(), sm.unmapped.size(), sm.type);
                m->mappers.push_back(std::move(sm));
            }
            if (!err.empty()) app.Trace("skeleton map %s: %s", r.path.c_str(), err.c_str());
        }
    for (const auto& r : cooked.resources)
        if (r.group == "GMTF" || r.group == "SETF") m->gameplayDocs.push_back(std::make_unique<ape::XmblDocument>(readXmb(r.data, r.path)));
    m->sly.SetTuning(&app.GameTuning());
    m->sly.LoadCollision(cooked, [&app](const std::string& line) { app.Trace("%s", line.c_str()); });
}

bool Job::Action(ape::Director& d, const ape::XmbNode& a) { return m->level && m->action(d, a); }

int Job::AdoptPlacedProp(const std::string& instance) {
    if (!m->level) return -1;
    const hp::Level& scene = m->w().Scene();
    const auto it = scene.instanceByName.find(ape::HashName(instance));
    if (it == scene.instanceByName.end()) return -1;
    const hp::Instance& in = scene.instances[size_t(it->second)];
    // A named placement can run an entity's script even when it starts as
    // visible level geometry. The parked template is a separate instance.
    if (in.kind != "GINS" || !(in.flags & 1)) return -1;
    return m->adoptIProp(instance);
}
void Job::AnimEvent(int entity, const ape::XmbNode& event) {
    if (!m->level) return;
    m->eljefe.AnimEvent(entity, event);
    m->actors.AnimEvent(entity, event);
    // RControllerRumble (the anim event FUN_0077904c registers: ControllerIdx, Strength, Duration): the pad
    // rumble (game/rumble.h). A player character's clip rumbles that player's pad (the gameplay rumbles' rule,
    // FUN_00279414: the entity's own player slot); another entity's by ControllerIdx
    static const uint32_t kRumbleEvent = ape::HashName("RControllerRumble"), kShakeEvent = ape::HashName("RCameraShake");
    // RCameraShake (FUN_003958c8): FUN_0006f094's defaults, the entity's position (+0x90) as its point
    for (ape::XmbNode a = event.FirstChild(kShakeEvent); a; a = a.NextSibling(kShakeEvent)) {
        camshake::Shake s = camshake::Parse(a);
        if (const world::Entity* e = m->w().Get(entity))
            for (int k = 0; k < 3; ++k) s.position[k] = e->world.at(k, 3);
        camshake::Add(s);
        m->app.Trace("camera shake: anim event (%.2f s, magnitude %.2f, radius %.1f)", s.duration, s.magnitude, s.radius);
    }
    for (ape::XmbNode a = event.FirstChild(kRumbleEvent); a; a = a.NextSibling(kRumbleEvent)) {
        int port = 0;
        float strength = 0, duration = 0;
        a.GetInt(ape::HashName("ControllerIdx"), &port, 0);
        a.GetFloat(ape::HashName("Strength"), &strength, 0);
        a.GetFloat(ape::HashName("Duration"), &duration, 0);
        if (entity == m->player) port = 0;
        for (const auto& mt : m->mates)
            if (mt && mt->entity == entity) port = mt->seat;
        rumble::Request(port, strength, duration);
        if (std::getenv("SLY4_RUMBLE_TRACE")) m->app.Trace("rumble: pad %d %.2f for %.2f s (anim event)", port, strength, duration);
    }
}

bool Job::Impl::switchCostume(const std::string& def) {
    world::Entity* old = w().Get(player);
    if (!old || !w().Def(def) || (old->def && old->def->name == def)) return false;
    const world::Mat4 where = old->base;
    const int oldId = old->id;
    w().Remove(oldId);
    world::Entity* e = w().Spawn(def, where, "Player01_Controllable", "Player01_Controllable");
    if (!e) return false;
    player = e->id;
    // (the original's costume switch keeps the player's entity: the running scripts' objects bound to it follow the new
    // one; AltitudeOp_IGC_PairedAction2 switches Sly out of the armor, then SetPosition and the grabbed clip
    // on Player01_Controllable)
    int rebound = 0;
    if (level)
        for (ape::Director* d : level->Directors().All())
            for (auto& [h, id] : d->objects)
                if (id == oldId) id = e->id, ++rebound;
    app.Trace("costume: %d script objects follow the player (%d -> %d)", rebound, oldId, e->id);
    sly.Reattach(w(), e->id);
    combatFor(*e);   // (the costume's own Combat component: SlySam's shield)
    app.Trace("costume %s -> %s", playerDef.c_str(), def.c_str());
    playerDef = def;
    // (its meter: the samurai armor's own, Sly's again when it comes off)
    if (!hudShown.empty()) showMeterHud();
    return true;
}

void Job::Attach(LevelSession& level) {
    m->level = &level;
    m->sly.SetEntityDocs(level.EntityDocs());
    m->compass.Reset(), m->compassFor = -1;
    m->radar.Clear(), m->radarLoaded = false, m->offRadar.clear();
    level.World().skeletonMappers = m->mappers;
    {
        // each item definition's colObjName (through FROM) for its geometry: the props' collision bodies
        std::map<uint32_t, ape::XmbNode> defs;
        for (const ape::XmblDocument* doc : level.EntityDocs())
            for (auto root = doc->Root(0); root; root = root.NextSibling())
                for (auto ds = root.FirstChild("Defs"); ds; ds = ds.NextSibling("Defs"))
                    for (auto d = ds.FirstChild(); d; d = d.NextSibling())
                        if (const char* n = d.GetString("Name"); n && *n) defs.emplace(ape::HashName(n), d);
        auto lookup = [&defs](ape::XmbNode d, const char* key) -> const char* {
            for (int depth = 0; d && depth < 8; ++depth) {
                if (const char* v = d.GetString(key); v && *v) return v;
                const char* from = d.GetString("FROM");
                const auto it = from && *from ? defs.find(ape::HashName(from)) : defs.end();
                d = it == defs.end() ? ape::XmbNode() : it->second;
            }
            return nullptr;
        };
        std::map<uint32_t, Player::PropCollision> geomToCol;
        for (const auto& [h, d] : defs)
            if (const char* col = lookup(d, "colObjName")) {
                if (const char* g = lookup(d, "objDefName")) geomToCol.emplace(ape::HashName(g), Player::PropCollision{ape::HashName(col), false});
                if (const char* g = lookup(d, "objInstName")) geomToCol.emplace(ape::HashName(g), Player::PropCollision{ape::HashName(col), true});
            }
        m->sly.SetPropCollision(std::move(geomToCol));
        // (G1) the iProp definitions by their geometry (as readIPropDefs): their ColParts at PlaceProps
        std::map<uint32_t, std::string> geomToDef;
        for (const auto& [h, d] : defs)
            for (const char* key : {"objDefName", "objInstName"})
                if (const char* g = d.GetString(key); g && *g) geomToDef.emplace(ape::HashName(g), attr(d, "Name"));
        m->sly.SetPropDefs(std::move(geomToDef));
    }
    Impl* self = m.get();
    Cinematics::Host ch;
    ch.subtitlesOn = [self] { return self->app.Options().Value("Subtitles") != 0; };
    ch.text = [self](const std::string& key) {
        if (key.size() < 2 || key[0] != '$') return key;
        const char* t = self->app.Strings().Find(ape::HashName(key.substr(1)));
        return std::string(t ? t : "");
    };
    ch.trace = [self](const std::string& line) { self->app.Trace("%s", line.c_str()); };
    ch.runtime = &level.Directors();
    ch.tuning = &m->app.GameTuning();
    m->cine.SetHost(std::move(ch));
    m->cine.LoadSpeakers(level.EntityDocs());
    m->bicom.LoadSpeakers(level.EntityDocs());
    LevelSession* l = &level;
    m->bicom.SetScriptRunner([l](const char* script, int entity) {
        const std::map<uint32_t, int> bindings{{ape::HashName("This"), entity}};
        l->Directors().Start(script, {}, nullptr, &bindings, nullptr, ape::Director_OneShotFlag);
    });
}

void Job::Start(LevelSession& level, const CinematicResume* resume) {
    m->level = &level;
    GameApp& app = m->app;
    m->loadDeathTriggers();
    m->loadCamTriggers();
    {
        // the level's trigger bodies for its ambient / sound zone volumes
        size_t n = 0;
        m->sly.ForEachTrigger([&](const std::string& name, const float* rot, const float* pos, const float* lo, const float* hi) {
            world::SoundVolumes::Box b;
            b.name = name;
            std::copy(rot, rot + 4, b.rot.begin()), std::copy(pos, pos + 3, b.pos.begin());
            std::copy(lo, lo + 3, b.lo.begin()), std::copy(hi, hi + 3, b.hi.begin());
            const bool used = level.SoundVolumes().AddBox(b);
            n += used;
            if (used && std::getenv("SLY4_TRIGGER_LIST"))   // (developers: where the sound volumes are)
                app.Trace("sound volume %s at (%.1f %.1f %.1f) lo (%.1f %.1f %.1f) hi (%.1f %.1f %.1f)", name.c_str(), pos[0], pos[1],
                          pos[2], lo[0], lo[1], lo[2], hi[0], hi[1], hi[2]);
        });
        app.Trace("sound volumes: %zu trigger volumes for %zu ambient / sound zone definitions", n, level.SoundVolumes().Defs().size());
    }
    m->bindActors();
    const Assets& archive = app.Archive();
    if (m->job.empty()) {
        // between the jobs: the player alone, as the chosen character, at the spawn point
        if (!m->freeRoam) return;
        m->checkpoint = m->freeRoamSpawn;
        m->sly.PlaceProps(level.World());
        world::Mat4 where;
        if (!m->w().PointWorld(m->freeRoamSpawn, &where)) app.Trace("free roam: no spawn point %s", m->freeRoamSpawn.c_str());
        if (world::Entity* e = m->w().Spawn(m->playerDef, where, "Player01_Controllable", "Player01_Controllable")) {
            m->player = e->id;
            m->sly.Attach(m->w(), m->player);
            if (const world::Entity* pe = m->w().Get(m->player)) m->combatFor(*pe);
            app.Trace("free roam: player %s at %s", m->playerDef.c_str(), m->freeRoamSpawn.c_str());
        } else {
            app.Trace("free roam: %s has no entity definition here", m->playerDef.c_str());
        }
        m->playerControl = true;
        m->showHud({});   // the character's own meter and the coins, as in a job
        // the hub's spawners (its guards, critters) and the episode's collectibles, as in a job
        m->levelName = levelName(archive, level.RegistryPath());
        m->loadSpawners();
        m->startCollectibles();
        m->loadBreakables();
        m->startIPropLifetimes();
        // the level's TriggerFX run between the jobs too (the original loads them with the level's entities:
        // Village's TriggerTreasure_001 delivers the treasure heist, TriggerGateThief_ opens the gate thief); the ones
        // that start off (StartEnabled 0: the jobs' tutorial prompts, a goal turns them on) stay out
        for (const ape::XmblDocument* doc : level.EntityDocs()) {
            const ape::XmbNode ents = doc->FindRoot("ENTITIES");
            for (ape::XmbNode defs = ents ? ents.FirstChild("Defs") : ape::XmbNode(); defs; defs = defs.NextSibling("Defs"))
                for (ape::XmbNode t = defs.FirstChild("TriggerFX"); t; t = t.NextSibling("TriggerFX")) {
                    Impl::TriggerFx fx{attr(t, "objPrefix"), attr(t, "ScriptLifetime")};
                    bool enabled = true;
                    t.GetBool(ape::HashName("StartEnabled"), &enabled, true);
                    t.GetBool(0x86fcd30du, &fx.once, false);
                    if (enabled && !fx.prefix.empty() && !fx.script.empty()) m->triggerFx.push_back(fx);
                }
        }
        app.Trace("free roam: %zu TriggerFX", m->triggerFx.size());
        m->registerDebug();
        return;
    }
    // the episode that holds the job
    ape::XmbNode job;
    forEpisodes(archive, [&](const std::string& name, std::unique_ptr<ape::XmblDocument> doc) {
        for (auto ep = doc->FindRoot("Episode"); ep && !job; ep = ep.NextSibling("Episode"))
            for (auto j = ep.FirstChild("Job"); j; j = j.NextSibling("Job"))
                if (ape::HashName(attr(j, "iD")) == ape::HashName(m->job)) job = j;
        if (!job) return false;
        const ape::XmblDocument& kept = level.Keep(std::move(doc));
        (void)kept;
        app.Trace("job %s from %s", m->job.c_str(), name.c_str());
        return true;
    });
    if (!job) throw std::runtime_error("No job " + m->job + " in the installed episodes.");
    m->levelName = levelName(archive, level.RegistryPath());
    // developers: SLY4_DUMP_SCENE=FILE lists the level's instances (kind, name, definition, world position; a spline's
    // points in world space)
    if (const char* dump = std::getenv("SLY4_DUMP_SCENE")) {
        if (FILE* f = std::fopen(dump, "w")) {
            const hp::Level& scene = level.World().Scene();
            for (const hp::Instance& in : scene.instances) {
                const world::Mat4 mw = level.World().InstanceWorld(in);
                std::string def;
                if (auto s = scene.splines.find(in.defHash); s != scene.splines.end()) def = s->second.str("name");
                else if (auto g = scene.geoms.find(in.defHash); g != scene.geoms.end()) def = g->second.name;
                std::fprintf(f, "%s %s def=%s(%08x) parent=%d flags=%x at %.2f %.2f %.2f\n", in.kind.c_str(), in.name.c_str(), def.c_str(),
                             in.defHash, in.parent, in.flags, mw.at(0, 3), mw.at(1, 3), mw.at(2, 3));
                if (auto p = scene.splinePoints.find(in.defHash); in.kind == "SPIS" && p != scene.splinePoints.end())
                    for (const auto& v : p->second) {
                        const float x = mw.at(0, 0) * v[0] + mw.at(0, 1) * v[1] + mw.at(0, 2) * v[2] + mw.at(0, 3);
                        const float y = mw.at(1, 0) * v[0] + mw.at(1, 1) * v[1] + mw.at(1, 2) * v[2] + mw.at(1, 3);
                        const float z = mw.at(2, 0) * v[0] + mw.at(2, 1) * v[1] + mw.at(2, 2) * v[2] + mw.at(2, 3);
                        std::fprintf(f, "  pt %.2f %.2f %.2f\n", x, y, z);
                    }
            }
            m->sly.DumpTriggers(f);
            for (const std::string& n : level.World().Anims().Names()) std::fprintf(f, "ANIM %s\n", n.c_str());
            for (const auto& [h, r] : scene.splines) {
                std::fprintf(f, "SPLINEDEF %08x %s", h, r.str("name").c_str());
                for (const auto& [k, v] : r.fields) std::fprintf(f, " %s=%u", k.c_str(), v.u);
                std::fprintf(f, "\n");
            }
            std::fclose(f);
        }
    }
    {
        Projectiles::Host h;
        Impl* self = m.get();
        h.world = &level.World();
        h.tuning = &app.GameTuning();
        h.ray = [self](const float a[3], const float b[3], float* frac, float n[3]) { return self->sly.RayHit(a, b, frac, n); };
        h.hitActors = [self](const Player::HitVolume& v) {
            return self->actors.Hit(v, nullptr, 0, Actors::PropDamage::Projectile) +
                   int(self->damageSwitches.Hit(self->w(), self->sly, v, DamageSwitches::Damage::Projectile, 0));
        };
        h.hitPlayer = [self](const float a[3], const float b[3], float damage, const std::string& react) {
            // (the player's body: a capsule from the feet to the head)
            Player::HitVolume v;
            v.shape = AttackDef::Capsule;
            const float* p = self->sly.Position();
            for (int k = 0; k < 3; ++k) v.a[k] = a[k], v.b[k] = b[k];
            const float feet[3]{p[0], p[1] + Player::kRadius, p[2]}, head[3]{p[0], p[1] + Player::kHeight - Player::kRadius, p[2]};
            if (!v.Touches(feet, Player::kRadius) && !v.Touches(head, Player::kRadius)) return false;
            // the ReactType's damage kind (the SentryLights' SpotLightGunA_Projectile: "electric")
            using DT = Player::DamageType;
            const uint32_t r = ape::HashName(react);
            self->sly.Damage(damage, a, r == ape::HashName("electric") ? DT::Electric : DT::Impact);
            return true;
        };
        // a reflectEnable shot (DragonGateButtonA_Projectile, the GateSamurai's) met by a player's attack:
        // FUN_000f0e48 asks the character (vtable 0xb14288: vf 0x168 / 0x16c / 0x170 / 0x174 = +0x214 / +0x215 bytes,
        // +0x218 / +0x21c floats), which its definition fills (FUN_00120a58 / the costume switch FUN_00124d58 copy def
        // +0x2f8..+0x300: the <Damage> block, FUN_0011bd90 at def +0x2d0: h_2be4d623 +0x28 reflects, h_1f8fd8a6 +0x29,
        // h_bf21b013 +0x2c the cone in degrees, h_8efb8d09 +0x30 the speed scale). RPCS3 ur4: Sly 0 / 360 / 1.25 (the
        // defaults), Sly_SamuraiArmor 1 / 260 / 2.65. Within half the cone of the character's facing (entity +0x80, its z
        // row) the shot turns (FUN_000e9ba0 state 3, FUN_000ec5b8: velocity -v x scale, the character's collision
        // group, its lifetime "reflect", +0x270 bit 23: its hits then carry ReflectProj, 0xf1130); outside it the shot
        // goes on unharmed.
        // The contact is the character's attack (the armor's one attack, SlySam_AttackPrimary: the shield swing, a
        // sphere of 1.75 m within 235 degrees and 1.1 m up at (0, 1.25, 0.5), FUN_002d41f0) touching the shot's body:
        // RPCS3 ur8 / ur10 (FUN_000f0e48 traced): standing in the armor, the fireballs pass through the character
        // without a contact; ur11: the swing sends one straight back at about twice its speed and it breaks
        // DragonGateButtonA01 (whose DamageTypes need ReflectProj, set only by the turn). The send-back branch (vf 0x16c,
        // h_1f8fd8a6: "reflect" + a Havok bounce re-sped to SpawnSpeed, no ReflectProj) is not reached by the swing
        // (inferred from that result: no RPCS3 trace caught the swing's contact).
        h.reflect = [self](const float a[3], const float b[3], const bphys::ConvexShape* body, const bphys::Quat& turn, float vel[3]) {
            std::vector<Player*> who{&self->sly};
            for (auto& mt : self->mates)
                if (mt && !mt->hidden) who.push_back(&mt->p);
            for (Player* pl : who) {
                const world::Entity* e = self->w().Get(pl->EntityId());
                const ape::XmbNode damage = e && e->def ? e->def->node.FirstChild("Damage") : ape::XmbNode{};
                bool reflects = false;
                float cone = 360, scale = 1.25f;
                damage.GetBool(0x2be4d623u, &reflects, false);
                damage.GetFloat(0xbf21b013u, &cone, 360);
                damage.GetFloat(0x8efb8d09u, &scale, 1.25f);
                const Player::HitVolume* hv = pl->HitVol();
                if (!reflects || !hv) continue;
                bool touch = false;
                for (const float* at : {a, b}) {
                    if (body) {
                        bphys::Body shot;
                        shot.shape = bphys::ShapeRef(bphys::ShapeRef(), body);
                        shot.xf = bphys::Transform{turn, bphys::Vec3{at[0], at[1], at[2]}};
                        shot.aabb = body->aabb(shot.xf, 0);
                        touch = hv->Touches(shot);
                    } else
                        touch = hv->Touches(at, 0);
                    if (touch) break;
                }
                if (!touch) continue;
                const world::Mat4& m = e->world;
                const float f[3]{m.at(0, 2), m.at(1, 2), m.at(2, 2)};
                const float sp = std::sqrt(vel[0] * vel[0] + vel[1] * vel[1] + vel[2] * vel[2]);
                if (sp < 1e-6f) return false;
                const float c = std::clamp(-(vel[0] * f[0] + vel[1] * f[1] + vel[2] * f[2]) / sp, -1.0f, 1.0f);
                if (std::acos(c) > cone * 0.01745329252f * 0.5f) return false;   // (outside the cone: on, unharmed)
                for (int k = 0; k < 3; ++k) vel[k] = -vel[k] * scale;
                return true;
            }
            return false;
        };
        h.trace = [&app](const std::string& l) { app.Trace("%s", l.c_str()); };
        // a shot's target: its targeting point (as the shooter aimed at it: VisualTarget's) while it is there
        h.targetCentre = [self](int id, float out[3]) {
            const world::Entity* e = self->w().Get(id);
            if (!e || !e->visible || !e->def) return false;
            const auto p = e->world.point(e->def->characterTargetOffset);
            for (int k = 0; k < 3; ++k) out[k] = p[k];
            return true;
        };
        h.shape = [self](const std::string& col) { return self->sly.ItemShape(col); };
        m->shots.SetHost(std::move(h));
        m->bicom.SetShooter([self](const float eye[3], const float fwd[3], float fov, bool fire) { return self->bicomShoot(eye, fwd, fov, fire); });
    }
    {
        // the rollers (game/roller.h): their instance records, the scripts' enable, the goals' score
        Rollers::Host h;
        Impl* self = m.get();
        h.world = &level.World();
        h.instanceRecord = [self](const std::string& entity) {
            const uint32_t name = ape::HashName(entity);
            for (const ape::XmblDocument* doc : self->level->EntityDocs())
                for (auto root = doc->Root(0); root; root = root.NextSibling())
                    for (auto ins = root.FirstChild("instances"); ins; ins = ins.NextSibling("instances"))
                        for (auto it = ins.FirstChild(); it; it = it.NextSibling())
                            if (ape::HashName(attr(it, "Name")) == name) return it;
            return ape::XmbNode();
        };
        h.enabled = [self](const std::string& entity) { return !self->triggersOff.count(ape::HashName(entity)); };
        h.score = [self](const std::string& type, const std::string& entity, const std::string& def) { self->goals.Event(type, entity, def); };
        h.trace = [&app](const std::string& l) { app.Trace("%s", l.c_str()); };
        m->rollers.SetHost(std::move(h));
    }
    {
        Critters::Host h;
        h.world = &level.World();
        h.player = &m->sly;
        h.trace = [&app](const std::string& l) { app.Trace("%s", l.c_str()); };
        h.unit = [lv = &level] { return lv->Random().Unit(); };
        h.igcQueued = [self = m.get()] { return !self->igcQueue.empty(); };
        h.canReachPlayer = [self = m.get()](const float* pos) { return self->actors.CanReachPlayer(pos); };
        h.nav = &m->nav;
        m->critters.SetHost(std::move(h));
    }
    {
        ElJefe::Host h;
        Impl* self = m.get();
        h.world = &level.World();
        h.player = &m->sly;
        h.tuning = &app.GameTuning();
        h.event = [self](const std::string& t, const std::string& e) { self->goals.Event(t, e, ""); };
        // (the local split screen: any player in it, as the triggers react to every player)
        h.inside = [self](const std::string& t) {
            if (self->triggersOff.count(ape::HashName(t))) return false;
            if (self->sly.Inside(t)) return true;
            bool in = false;
            self->forMates([&](Impl::Mate& mt) { in = in || mt.p.Inside(t); });
            return in;
        };
        h.cutscene = [self](const std::string& s) {
            if (ape::Director* d = self->level->Directors().Start(s)) d->oneShot = true;
        };
        h.cinematic = [self] { return self->cinematic || self->letterbox; };
        h.trace = [&app](const std::string& l) { app.Trace("%s", l.c_str()); };
        h.sound = [&app](const char* n) { app.PlaySound(n); };
        h.visible = [self](const std::string& name, bool on) {
            world::Entity* e = self->w().Find(name);
            if (!e && name.starts_with("INST_")) e = self->w().Get(self->adoptIProp(name));
            if (e && e->id > 0) self->w().SetVisible(*e, on, true);
        };
        h.breakablesIn = [self](const float lo[3], const float hi[3]) {
            std::vector<std::pair<std::string, bool>> out;
            const auto keys = self->sly.PropsInBox(lo, hi);
            for (const hp::Instance& in : self->w().Scene().instances) {
                if (in.kind != "GINS" || std::find(keys.begin(), keys.end(), in.nameHash) == keys.end()) continue;
                if (const auto b = self->breakableGeoms.find(in.defHash); b != self->breakableGeoms.end()) out.emplace_back(in.name, b->second);
            }
            return out;
        };
        h.entityEvent = [self](const std::string& name, const std::string& ev) { self->entityEvent(name, ev); };
        h.instancePos = [self](const std::string& name, float out[3]) {
            const hp::Instance* in = self->w().Instance(name);
            if (!in) return false;
            const world::Mat4 m = self->w().InstanceWorld(*in);
            out[0] = m.at(0, 3), out[1] = m.at(1, 3), out[2] = m.at(2, 3);
            return true;
        };
        h.kill = [self](const std::string& name) {
            if (world::Entity* e = self->w().Find(name); e && e->id > 0) self->w().SetVisible(*e, false, true);
            else self->w().SetInstanceTreeVisible(name, false);
            self->sly.RemoveProp(name);
            self->app.Trace("eljefe: %s let go", name.c_str());
        };
        m->eljefe.SetHost(std::move(h));
    }
    {
        Searchlights::Host h;
        Impl* self = m.get();
        h.alert = [self](const std::string& entity, const std::string& type) { self->goals.Event("alert", entity, type); };
        h.ground = [self](float x, float z, float top, float* y) { return self->sly.GroundAt(x, z, top, y); };
        h.trace = [&app](const std::string& l) { app.Trace("%s", l.c_str()); };
        h.unit = [self] { return self->level->Random().Unit(); };
        m->lights.SetHost(std::move(h));
        m->lights.Load(level.EntityDocs());
    }
    m->loadSpawners();
    m->startCollectibles();
    m->loadBreakables();
    m->startIPropLifetimes();
    if (std::getenv("SLY4_TRIGGER_LIST"))   // (developers: the collision's trigger volumes by name)
        for (const std::string& t : m->sly.TriggerNames("")) app.Trace("trigger %s", t.c_str());
    if (std::getenv("SLY4_INSTANCE_LIST"))   // (developers: the scene's instances, kind and name: the EBOOT's hashes by name)
        for (const hp::Instance& in : m->w().Scene().instances)
            app.Trace("instance %s %s def %08x (%.1f %.1f %.1f) parent %d", in.kind.c_str(), in.name.c_str(), in.defHash, in.local.p[0], in.local.p[1], in.local.p[2], in.parent);
    if (std::getenv("SLY4_HUD_LIST"))
        for (const auto& [name, hud] : ape::Hud_All()) app.Trace("hud %s", name.c_str());
    // developers: SLY4_HEIGHTMAP=FILE,x0,z0,x1,z1,step,top: the solid ground's heights (a PGM-like text grid: one row per z)
    if (const char* hm = std::getenv("SLY4_HEIGHTMAP")) {
        char file[512]{};
        float x0, z0, x1, z1, step, top;
        if (std::sscanf(hm, "%511[^,],%f,%f,%f,%f,%f,%f", file, &x0, &z0, &x1, &z1, &step, &top) == 7)
            if (FILE* f = std::fopen(file, "w")) {
                m->sly.PlaceProps(level.World());
                for (float z = z0; z <= z1; z += step) {
                    for (float x = x0; x <= x1; x += step) {
                        float y = -999;
                        if (!m->sly.GroundAt(x, z, top, &y)) y = -999;
                        std::fprintf(f, "%.2f ", y);
                    }
                    std::fprintf(f, "\n");
                }
                std::fclose(f);
            }
    }
    m->sly.PlaceProps(level.World());
    if (const char* ray = std::getenv("SLY4_RAY")) {
        float a[3], b[3];
        if (std::sscanf(ray, "%f,%f,%f,%f,%f,%f", &a[0], &a[1], &a[2], &b[0], &b[1], &b[2]) == 6)
            app.Trace("ray: %s", m->sly.RayBody(a, b).c_str());
    }
    m->climbs.Build(level.World(), level.Directors(), app.GameTuning());
    m->climbs.BuildRopes(level.World(), level.EntityDocs(), m->app.GameTuning());
    app.Trace("ropes: %zu segments", m->climbs.RopeSegments());
    m->sly.SetClimbs(&m->climbs, &m->triggersOff);
    {
        size_t n[size_t(ClimbType::Count)]{};
        for (const ClimbPath& c : m->climbs.Paths()) ++n[int(c.type)];
        app.Trace("climb paths: %zu points, %zu poles, %zu rails, %zu ziplines, %zu sidle ledges, %zu swings, %zu springs, %zu grind paths, %zu tracks",
                  n[0], n[1], n[2], n[3], n[4], n[5], n[6], n[7], n[8]);
        if (std::getenv("SLY4_CLIMB_DEBUG"))
            for (const ClimbPath& c : m->climbs.Paths())
                app.Trace("climb %s %s (%.2f %.2f %.2f) %.1f m", ClimbTypeName(c.type), c.name.c_str(), c.pts[0][0], c.pts[0][1], c.pts[0][2], c.Length());
    }
    m->sly.PlaceProps(level.World());
    app.Trace("collision: %zu prop instances placed", m->sly.PropsPlaced());
    for (auto c = job.FirstChild(0x54004dddu); c; c = c.NextSibling(0x54004dddu)) m->jobActors.emplace_back(attr(c, "Name"), attr(c, "OriginalName"));
    if (const char* def = job.GetString("associatedDef"); def && *def) m->playerDef = m->jobActor(def);
    for (auto u = job.FirstChild("Uint"); u; u = u.NextSibling("Uint")) {
        int32_t v = 0;
        u.GetInt(ape::HashName("Value"), &v, 0);
        m->jobVars[ape::HashName(attr(u, "Name"))] = v;
    }
    // the front end's values in the job's variables (EpisodePrologue.xmb's newGame / frontEndResponse /
    // loadFromSave; the original fills them before the level runs: RPCS3 no2 / yes2): a new game, the "Want the full
    // story?" answer (Paris_Prologue's Intro Movies play the flashbacks only on Yes), loaded from a save
    for (const auto& [name, value] : {std::pair{"newGame", app.LoadedFromSave() ? 0 : 1}, std::pair{"frontEndResponse", app.FullStory() ? 1 : 0},
                                      std::pair{"loadFromSave", app.LoadedFromSave() ? 1 : 0}})
        if (const auto it = m->jobVars.find(ape::HashName(name)); it != m->jobVars.end()) it->second = value;
    for (auto s = job.FirstChild("DirScript"); s; s = s.NextSibling("DirScript")) {
        const std::string p = xmbPath(attr(s, "path"));
        if (!archive.contains(p)) {
            app.Trace("job script %s: not in the archive", p.c_str());
            continue;
        }
        const ape::XmblDocument& doc = level.Keep(std::make_unique<ape::XmblDocument>(readXmb(archive, p)));
        level.Directors().Load(doc.FindRoot("Scripts"));
    }
    m->goalsPath = attr(job, "jobScript");
    const ape::XmblDocument& goals = level.Keep(std::make_unique<ape::XmblDocument>(readXmb(archive, xmbPath(m->goalsPath))));
    m->goals.ClaimElement(Fishing::kElement);   // (the fishing minigame)
    m->goals.ClaimElement(QteGame::kElement);   // (the QTE minigame, a top-level goal kind)
    m->goals.Load(goals.Root(0));
    {
        std::function<void(const ape::XmbNode&)> walk = [&](const ape::XmbNode& n) {
            for (ape::XmbNode c = n.FirstChild(); c; c = c.NextSibling()) {
                if (c.NameHash() == ape::HashName("Trigger")) m->goalTriggers.insert(ape::HashName(attr(c, "Name")));
                walk(c);
            }
        };
        walk(goals.Root(0));
        for (const ape::XmblDocument* doc : level.EntityDocs()) {
            const ape::XmbNode ents = doc->FindRoot("ENTITIES");
            for (ape::XmbNode defs = ents ? ents.FirstChild("Defs") : ape::XmbNode(); defs; defs = defs.NextSibling("Defs"))
                for (ape::XmbNode t = defs.FirstChild("TriggerFX"); t; t = t.NextSibling("TriggerFX")) {
                    Impl::TriggerFx fx{attr(t, "objPrefix"), attr(t, "ScriptLifetime")};
                    t.GetBool(0x86fcd30du, &fx.once, false);
                    if (!fx.prefix.empty() && !fx.script.empty()) m->triggerFx.push_back(fx);
                }
            for (ape::XmbNode defs = ents ? ents.FirstChild("Defs") : ape::XmbNode(); defs; defs = defs.NextSibling("Defs"))
                for (ape::XmbNode t = defs.FirstChild("TriggerWeather"); t; t = t.NextSibling("TriggerWeather")) {
                    Impl::TriggerWeather w{attr(t, "objPrefix"), attr(t, 0xf988a90eu)};
                    t.GetFloat(ape::HashName("GridSize"), &w.grid, 15.0f);   // (FUN_002220c8: default 15)
                    if (!w.prefix.empty() && !w.director.empty()) m->triggerWeather.push_back(w);
                }
        }
        app.Trace("trigger scripts: %zu TriggerFX, %zu TriggerDeath, %zu TriggerWeather, %zu goal triggers", m->triggerFx.size(),
                  m->triggerDeath.size(), m->triggerWeather.size(), m->goalTriggers.size());
    }
    app.Trace("goals: %zu", m->goals.Count());
    world::GoalHost host;
    Impl* self = m.get();
    host.startScript = [self](const std::string& script, bool cutscene) -> void* {
        ape::Director* d = self->level->Directors().Start(script);
        if (!d) self->app.Trace("goal script %s: not found", script.c_str());
        if (d && cutscene) self->queueIgc(d);
        return d;
    };
    host.running = [self](void* script) {
        for (ape::Director* d : self->level->Directors().All())
            if (d == script) return !d->ended && !d->Finished();
        return false;
    };
    host.stopScript = [self](void* script) {
        for (ape::Director* d : self->level->Directors().All())
            if (d == script) d->ended = true;
    };
    host.enable = [self](uint32_t kind, const std::string& name, bool on, const ape::XmbNode&) {
        self->app.Trace("goal %s %s", on ? "enable" : "disable", name.c_str());
        if (kind == ape::HashName("Spawner") || kind == ape::HashName("SpawnerGroup")) self->enableSpawner(name, on);
        if (kind == ape::HashName("teleporter")) self->teleporters.Enable(self->w(), name, on);   // (FUN_001eb814)
        if (kind == ape::HashName("Trigger")) {
            // (a trigger disabled while the player is in it: its onExit, the prompts go)
            if (!on && !self->triggersOff.count(ape::HashName(name))) self->triggerExit(name);
            if (on) self->triggersOff.erase(ape::HashName(name));
            else self->triggersOff.insert(ape::HashName(name));
        }
    };
    host.activated = [self](const ape::XmbNode& goal) {
        const std::string other = attr(goal, "AssociatedLevel");
        if (!other.empty() && !self->levelName.empty() && ape::HashName(other) != ape::HashName(self->levelName)) {
            const auto& paths = progress::Data().levelPaths;
            auto pathOf = [&](const std::string& name) {
                const auto it = paths.find(name);
                return it == paths.end() ? std::string() : it->second;
            };
            // a level whose mechanic (LevelParams <Mechanic Type>) is one of the hacking minigames the shared engine plays
            auto minigame = [&](const std::string& name) {
                const std::string path = pathOf(name);
                if (path.empty()) return false;
                const std::string type = LevelMechanic(self->app.Archive(), path);
                return type == "SystemCracker" || type == "Marble" || type == "AlterEgo";
            };
            if (minigame(other)) {
                // the hacking mission (the job's run of goals in minigame levels: "Minigame: ..." on "System
                // Cracker01"): the minigames on the Hackpack's engine with these goals; the job goes on at the goal after
                // the run, in that goal's level (ShoppingSpree's hack starts in England Village and ends in the Bakery)
                std::string resume, back = self->level->RegistryPath();
                for (size_t i = size_t(std::max(0, self->goals.Current())) + 1; i < self->goals.Count(); ++i) {
                    const std::string at = attr(self->goals.Top(i), "AssociatedLevel");
                    if (at.empty() || !minigame(at)) {
                        resume = attr(self->goals.Top(i), "Name");
                        if (!at.empty() && !pathOf(at).empty()) back = pathOf(at);
                        break;
                    }
                }
                self->app.Trace("goal %s is in %s: the mission, then %s in %s", attr(goal, "Name").c_str(), other.c_str(), resume.c_str(), back.c_str());
                self->app.RequestMission({other, self->goalsPath, attr(goal, "Name"), back, self->job, resume, coop::On() ? self->lastUser : 0});
                return;
            }
            // a goal in another level of the job (Fishy's "Enter The Cave" in Japan Fishing Caves): that level, the job
            // at this goal
            if (const std::string path = pathOf(other); !path.empty() && ape::HashName(path) != ape::HashName(self->level->RegistryPath())) {
                self->app.Trace("goal %s is in %s: loading %s", attr(goal, "Name").c_str(), other.c_str(), path.c_str());
                self->app.RequestLevel(path, self->job, attr(goal, "Name"));
                self->goalElsewhere = true;   // (its minigame starts there, with the goal)
                return;
            }
        }
        self->spawnPlayer(goal);
        if (self->bossEntity >= 0 && !self->eljefe.Active() && self->w().Get(self->bossEntity))
            self->eljefe.Start(self->bossEntity, attr(goal, "Name"));
        // the original's El Jefe follows his own triggers; a goal change never restarts his setup
        // (FUN_0004a5a8 runs once, at his spawn). Our catch-up is for the developers' goal skipping only (the goal
        // autoplay's teleports past his Trigger_ProxyPt_ElJefe triggers, the debug menu's Complete Objective / Job): in
        // a played-through run it re-ran the setup's destroy boxes over the IGCs' real results
        else if (self->eljefe.Active() && (self->devGoalSkip || std::getenv("SLY4_GOAL_AUTOPLAY")))
            self->eljefe.GoalActivated(attr(goal, "Name"));
        if (self->eljefe.Active() && ape::Hud_Find("ElJefe") && !ape::Hud_Find("ElJefe")->shown) ape::Hud_Show("ElJefe");
        self->app.GoalActivated(attr(goal, "Name"), !attr(goal, "checkPoint").empty());   // (the save's resume point)
        // (a failed goal is activated again at once: its HUD comes back with Try Again, retryJobFail)
        // (the goal record's h_cbba30ad, read with default 1 (FUN_00322d88): 0 = no objective in the ticker; El Jefe's
        // fight goals carry 0 and RPCS3 shows no ticker there)
        int32_t ticker = 1;
        goal.GetInt(0xcbba30adu, &ticker, 1);
        self->goalText = ticker ? attr(goal, "Text") : std::string();
        if (!self->jobFail.active && !self->failCutscene) self->showHud(self->goalText);
    };
    host.failed = [self](const ape::XmbNode& set) {
        self->app.Trace("goal failed: %s", attr(set, "msgFail").c_str());
        // the set's CutsceneFail (the capture IGCs: ParisPrologue_IGC_CaptureStreet / CaptureMuseum), then the job-fail
        // screen when it ends (Update); without one (the helicopters' "spotted": $STR_JOBFAILED29) at once
        self->jobFail.msg = attr(set, "msgFail");
        const std::string cutscene = attr(set, "CutsceneFail");
        if (!cutscene.empty()) {
            if (ape::Director* d = self->level->Directors().Start(cutscene)) {
                d->oneShot = true;
                self->failCutscene = d;
                self->app.Trace("fail cutscene %s", cutscene.c_str());
                return;
            }
        }
        self->showJobFail();
    };
    host.trace = [self](const std::string& line) { self->app.Trace("%s", line.c_str()); };
    host.element = [self](void* handle, const ape::XmbNode& element, bool start) {
        if (element.NameHash() == QteGame::kElement) {
            if (start && !self->goalElsewhere) self->startQte(handle, element);
            else if (handle == self->qteGameGoal) self->qteGame.Stop(), self->qteGameGoal = nullptr;
            return;
        }
        if (element.NameHash() != Fishing::kElement) return;
        if (start) self->startFishing(handle, element);
        else if (handle == self->fishingGoal) self->fishing.Stop(), self->fishingGoal = nullptr, self->meterPending = true;
    };
    m->goals.SetHost(std::move(host));
    // the level's script before a job starts (Paris/Streets: the new game's and the story prompt's answers into the
    // job's variables, which the intro reads)
    if (ape::Director* pre = level.Directors().Start("PreJobStart")) pre->oneShot = true;
    // (a later goal: the IGC that hands control over has been skipped)
    // (and a job with no opening IGC, Spiked Sushi: the player has control from the start; the IGCs take it
    // away with their first actions)
    m->playerControl = true;
    // the starting goal's other characters before its and the skipped goals' scripts (FUN_00486874 at the
    // level's start): Prologue_DisablePlayer2, an earlier goal's onActivateAndResetComplete, hides Bentley
    m->companions.clear();
    {
        int at = resume ? resume->goals.current : -1;
        for (size_t i = 0; !resume && i < m->goals.Count(); ++i)
            if (attr(m->goals.Top(i), "Name") == m->goal || (m->goal.empty() && i == 0)) at = int(i);
        if (at >= 0 && size_t(at) < m->goals.Count()) m->placeCompanions(m->goals.Top(size_t(at)));
    }
    if (resume) {
        m->checkpoint = resume->checkpoint;
        m->goals.ResumeAfterCutsceneSkip(resume->goals);
        app.Trace("cinematic reload: goal %s, %zu queued", m->goals.CurrentName().c_str(), m->igcQueue.size());
    } else if (!m->goals.Start(m->goal)) {
        throw std::runtime_error("No goal " + m->goal + " in the job.");
    }
    m->registerDebug();
}

bool Job::Impl::swapTo(const std::string& actor, std::string* why) {
    world::Entity* old = w().Get(player);
    if (!old) return *why = "no player in this level yet", false;
    if (!w().Def(actor)) return *why = "not in this level's data", false;
    const world::Mat4 where = old->base;
    const std::string previous = playerDef;
    w().Remove(old->id);
    world::Entity* e = w().Spawn(actor, where, "Player01_Controllable", "Player01_Controllable");
    if (!e) e = w().Spawn(previous, where, "Player01_Controllable", "Player01_Controllable");
    if (!e) return *why = "the spawn failed", false;
    player = e->id;
    if (e->def && e->def->name == actor) playerDef = actor;
    sly.Attach(w(), e->id);
    combatFor(*e);
    showHud({});   // (the new character's own meter)
    app.Trace("debug: player %s -> %s (%zu parts, skeleton %s)", previous.c_str(), playerDef.c_str(), e->parts.size(),
              e->skeleton ? "yes" : "no");
    return playerDef == actor ? true : (*why = "the spawn failed", false);
}

// the debug menu's actions on this job (game/debugmenu.cpp; nothing here runs unless the menu asks)
void Job::Impl::registerDebug() {
    if (!dbg::On()) return;
    Impl* self = this;
    dbg::Hooks h;
    h.currentCharacter = [self] { return self->w().Get(self->player) ? self->playerDef : std::string(); };
    h.playerPosition = [self](float pos[3]) {
        if (!self->w().Get(self->player)) return false;
        std::copy(self->sly.Position(), self->sly.Position() + 3, pos);
        return true;
    };
    h.teleport = [self](const float pos[3]) {
        if (!self->w().Get(self->player)) return false;
        self->sly.Teleport(pos);
        self->app.Trace("debug: teleport %.2f %.2f %.2f", pos[0], pos[1], pos[2]);
        return true;
    };
    h.objective = [self] { return self->goals.CurrentName(); };
    h.completeObjective = [self] {
        const std::string name = self->goals.CurrentName();
        self->devGoalSkip = true;
        if (!self->goals.CompleteCurrent()) return false;
        self->app.Trace("debug: goal %s completed", name.c_str());
        return true;
    };
    // (every goal in turn, until the last or until a goal's cutscene holds the next: Skip Cutscene, then again)
    h.completeJob = [self] {
        self->devGoalSkip = true;
        int n = 0;
        while (self->goals.CompleteCurrent()) ++n;
        self->app.Trace("debug: %d goals completed", n);
        return n > 0;
    };
    h.skipCutscene = [self] { return self->app.RequestCinematicSkip(); };
    // the player entity replaced by the actor's, where the player stands (the actor's definition must be in the
    // level: the gang's are in most levels; an ancestor's only in their own episode's)
    // an actor whose definition is not in the level: the level again with the actor copied in from another
    // level (game/actors.h), then the swap where the player stood (Job::Update takes it)
    h.switchCharacter = [self](const std::string& actor, std::string* why) {
        if (!self->w().Get(self->player)) return *why = "no player in this level yet", false;
        if (!self->w().Def(actor) || self->meterNeedsData(actor) || self->animsNeedData(actor)) {
            if (!self->app.ReloadWithActor(actor, self->sly.Position(), 0, self->goals.CurrentName()))
                return *why = "not in this level's data and the level cannot reload", false;
            *why = "loading " + actor + " into this level (the level reloads at the last checkpoint)";
            return true;
        }
        return self->swapTo(actor, why);
    };
    // (the local split screen)
    h.coopInWorld = [self](int seat) {
        if (seat <= 0) return self->w().Get(self->player) != nullptr;
        const auto& mt = self->mates[size_t(std::clamp(seat - 1, 0, 2))];
        return mt && !mt->hidden && self->w().Get(mt->entity) != nullptr;
    };
    h.coopTeleport = [self](int from, int to) {
        if (from == to || !self->w().Get(self->player)) return false;
        auto mateOf = [self](int seat) -> Mate* {
            Mate* mt = seat >= 1 && seat <= 3 ? self->mates[size_t(seat - 1)].get() : nullptr;
            return mt && !mt->hidden && self->w().Get(mt->entity) ? mt : nullptr;
        };
        Player* target = to == 0 ? &self->sly : mateOf(to) ? &mateOf(to)->p : nullptr;
        if (!target) return false;
        const float* q = target->Position();
        // (beside it, on its side; the camera behind)
        const float yaw = target->Yaw(), side = from < to ? 1.5708f : -1.5708f;
        float at[3]{q[0] + std::sin(yaw + side) * 1.2f, q[1], q[2] + std::cos(yaw + side) * 1.2f};
        float ground = 0;
        const float a[3]{q[0], q[1] + 1.0f, q[2]}, b[3]{at[0], at[1] + 1.0f, at[2]};
        if (self->sly.Blocked(a, b) || !self->sly.GroundAt(at[0], at[2], q[1] + 1.0f, &ground) || std::fabs(ground - q[1]) > 1.0f)
            std::copy(q, q + 3, at);
        else at[1] = ground;
        if (from == 0) self->sly.Place(at, yaw);
        else if (Mate* m = mateOf(from)) m->p.Place(at, yaw);
        else return false;
        self->app.Trace("debug: player %d to player %d (%.2f %.2f %.2f)", from + 1, to + 1, at[0], at[1], at[2]);
        return true;
    };
    h.coopReload = [self] {
        for (const std::string& def : coop::WantedActors())
            if (!self->w().Def(def) || self->meterNeedsData(def) || self->animsNeedData(def))
                return self->w().Get(self->player) &&
                       self->app.ReloadWithActor(self->playerDef, self->sly.Position(), self->sly.Yaw(), self->goals.CurrentName());
        return false;
    };
    dbg::SetHooks(std::move(h));
}

// an EnemySetting through its inherit chain (RatTrooperIdle_Tutorial -> RatTrooperIdle -> RatTrooperSetting ->
// DefaultLightSetting): every property of the original's schema (EnemySetting::Read), the nearest setting's value
EnemySetting Job::Impl::enemySetting(const std::string& name) const {
    EnemySetting s;
    s.name = name;
    s.Read([&](uint32_t key) -> ape::XmbNode {
        uint32_t h = ape::HashName(name);
        for (int guard = 0; guard < 12; ++guard) {
            const auto it = enemySettings.find(h);
            if (it == enemySettings.end()) return {};
            ape::XmbType type;
            const uint8_t* value = nullptr;
            if (it->second.Find(key, &type, &value)) return it->second;
            const char* in = it->second.GetString("inherit");
            if (!in) return {};
            h = ape::HashName(in);
        }
        return {};
    });
    return s;
}

// a ScriptedPathSetting through its inherit chain (the schema FUN_00067738: ScriptedPathSetting::Read)
ScriptedPathSetting Job::Impl::scriptedPathSetting(const std::string& name) const {
    ScriptedPathSetting s;
    s.name = name;
    s.Read([&](uint32_t key) -> ape::XmbNode {
        uint32_t h = ape::HashName(name);
        for (int guard = 0; guard < 12; ++guard) {
            const auto it = scriptedPathSettings.find(h);
            if (it == scriptedPathSettings.end()) return {};
            ape::XmbType type;
            const uint8_t* value = nullptr;
            if (it->second.Find(key, &type, &value)) return it->second;
            const char* in = it->second.GetString("inherit");
            if (!in) return {};
            h = ape::HashName(in);
        }
        return {};
    });
    return s;
}

// the proxy points' paths (the AI manager's graph, FUN_000190b4): the points the level's Sly_AIProxyPoint
// tags name (their PathType, Reversible, Script, Anim), a point with child points is a path's root, linked in a ring
// root -> its children in order -> back to the root
void Job::Impl::loadPaths() {
    pathNodes.clear();
    struct Tag {
        int mode = 0;
        bool reversible = false;
        std::string script, anim;
    };
    std::map<uint32_t, Tag> tags;
    for (const auto& doc : gameplayDocs) {
        const auto root = doc->FindRoot("GAMEPLAY");
        for (auto n = root ? root.FirstChild("node") : ape::XmbNode(); n; n = n.NextSibling("node")) {
            if (attr(n, "Type") != "Sly_AIProxyPoint") continue;
            Tag t;
            const std::string type = attr(n, "PathType");
            t.mode = ape::HashName(type) == ape::HashName("PingPong") ? 1 : ape::HashName(type) == ape::HashName("Random") ? 2 : 0;
            t.reversible = attr(n, "Reversible") == "1";
            t.script = attr(n, "script"), t.anim = attr(n, "Anim");
            for (auto a = n.FirstChild("association"); a; a = a.NextSibling("association")) tags[ape::HashName(attr(a, "Value"))] = t;
        }
    }
    const hp::Level& scene = w().Scene();
    std::vector<PathNode> nodes;
    std::map<int, int> byInstance;   // scene instance -> node
    for (size_t i = 0; i < scene.instances.size(); ++i) {
        const hp::Instance& in = scene.instances[i];
        const auto t = tags.find(in.nameHash);
        if (t == tags.end()) continue;
        PathNode n;
        const world::Mat4 m = w().InstanceWorld(in);
        n.pos = {m.at(0, 3), m.at(1, 3), m.at(2, 3)};
        n.yaw = std::atan2(m.at(0, 2), m.at(2, 2));
        n.name = in.name, n.mode = t->second.mode, n.reversible = t->second.reversible;
        n.script = t->second.script, n.anim = t->second.anim;
        byInstance[int(i)] = int(nodes.size());
        pathNodes[in.nameHash] = int(nodes.size());
        nodes.push_back(std::move(n));
    }
    for (auto& [inst, idx] : byInstance) {
        const int parent = scene.instances[size_t(inst)].parent;
        const auto pi = byInstance.find(parent);
        nodes[size_t(idx)].root = pi == byInstance.end() ? idx : pi->second;
    }
    for (size_t r = 0; r < nodes.size(); ++r) {
        if (nodes[r].root != int(r)) continue;
        int last = int(r);
        for (auto& [inst, idx] : byInstance)
            if (idx != int(r) && nodes[size_t(idx)].root == int(r)) nodes[size_t(last)].next = idx, nodes[size_t(idx)].prev = last, last = idx;
        nodes[size_t(last)].next = int(r), nodes[r].prev = last;
        // (the root's PathType / Reversible / Script: the path's)
    }
    app.Trace("ai paths: %zu proxy points", nodes.size());
    actors.SetPaths(std::move(nodes));
    // the AINavJumpLinkSetting tags' splines (Spline_jumplinkNN: take-off -> landing) as the graph's jump links; their
    // other associations (Paris: the crate spawners; elsewhere LinkType StripLink / PlatformLink with Object1) are not
    // ported
    std::set<uint32_t> jumpSplines;
    for (const auto& doc : gameplayDocs) {
        const auto root = doc->FindRoot("GAMEPLAY");
        for (auto n = root ? root.FirstChild("node") : ape::XmbNode(); n; n = n.NextSibling("node"))
            if (attr(n, "Type") == "AINavJumpLinkSetting")
                for (auto a = n.FirstChild("association"); a; a = a.NextSibling("association")) jumpSplines.insert(ape::HashName(attr(a, "Value")));
    }
    size_t links = 0, tried = 0;
    for (const hp::Instance& in : scene.instances) {
        if (in.kind != "SPIS" || !jumpSplines.count(in.nameHash)) continue;
        const auto pts = scene.splinePoints.find(in.defHash);
        if (pts == scene.splinePoints.end() || pts->second.size() < 2) continue;
        const world::Mat4 m = w().InstanceWorld(in);
        auto at = [&](const auto& v, float out[3]) {
            for (int r = 0; r < 3; ++r) out[r] = m.at(r, 0) * v[0] + m.at(r, 1) * v[1] + m.at(r, 2) * v[2] + m.at(r, 3);
        };
        float a[3], b[3];
        at(pts->second.front(), a), at(pts->second.back(), b);
        ++tried;
        links += nav.AddJumpLink(a, b) ? 1 : 0;
    }
    if (tried) app.Trace("navgraph jump links: %zu of %zu", links, tried);
}

// the breakable props: the level's iProp instances (GINS 0x400 INST_*) whose geometry is a BREAKABLE entity definition's
// (h_161eabc1="BREAKABLE": PARWallGrateA, PARPumpStationBreakable, PARFuseBoxBBreakable), or whose definition has a
// BREAKABLE child (PARFloorGrateAFrame -> PARFloorGrateA, the goal's name)
// an event to an entity or a level iProp (El Jefe's destroy boxes): its lifetime's state of that name (taken
// over as an entity first, as a script naming it does); "destroy" also takes its collision and counts for the goals
void Job::Impl::entityEvent(const std::string& name, const std::string& event) {
    world::Entity* e = w().Find(name);
    if (!e && name.starts_with("INST_")) e = w().Get(adoptIProp(name));
    if (!e) return;
    if (e->lifetime) e->lifetime->ChangeState(event);
    else if (e->lifetimePending) e->pendingLifetimeState = event;
    if (event == "destroy") {
        sly.RemoveProp(name);
        goals.Event("destroy", name, "");
    }
}

void Job::Impl::bindActors() {
    Actors::Host h;
    h.world = &w();
    h.player = &sly;
    h.tuning = &app.GameTuning();
    h.event = [this](const std::string& t, const std::string& e, const std::string& ty) { goals.Event(t, e, ty); };
    h.propDamage = [this](const std::string& name, const std::string& instance, int state, bool final, bool destroy) {
        propDamage.push_back({name, instance, state, final, destroy});
    };
    h.destroyTargets = [this] {
        std::vector<std::string> out;
        for (const auto& [type, entity] : goals.Wanted())
            if (type == "destroy" && !entity.empty() && !entity.starts_with("type:")) out.push_back(entity);
        return out;
    };
    h.trace = [this](const std::string& l) { app.Trace("%s", l.c_str()); };
    h.sound = [this](const char* n) { app.PlaySound(n); };
    h.characterColour = [this](const std::string& def, uint8_t* rgba) { return level->CharacterColour(def, rgba); };
    h.loot = &loot;
    h.rng = &level->Random();
    h.drop = [this](const std::string& def, int count, const world::Mat4& at, const Player* who, int source, float clipRest) {
        collectibles.SpawnDrops(def, count, at, who, source, clipRest);
    };
    h.deathLoot = [this](int entity, int minimum, int maximum, const std::string& part) {
        const world::Entity* source = w().Get(entity);
        if (!source) return;
        // (the collector: the nearest living player, as the props' throw picks him)
        const Player* collector = &sly;
        const auto distance = [&](const Player& p) {
            const float* pos = p.Position();
            return std::hypot(pos[0] - source->world.at(0, 3), pos[1] - source->world.at(1, 3), pos[2] - source->world.at(2, 3));
        };
        for (const auto& mate : mates)
            if (mate && !mate->hidden && !mate->p.Dead() && (collector->Dead() || distance(mate->p) < distance(*collector)))
                collector = &mate->p;
        collectibles.ThrowDeathLoot(*source, w().ObjectPose(*source, part, ""), minimum, maximum, *collector, level->Random());
    };
    // the navigation graph, the game's generator, a proxy point's Script ("This" the guard), the
    // camera's view for the attack token (FUN_00033568: the attacker inside the view's frustum)
    h.nav = &nav;
    h.unit = [lv = level] { return lv->Random().Unit(); };
    h.script = [lv = level](const std::string& script, int entity) {
        const std::map<uint32_t, int> bindings{{ape::HashName("This"), entity}};
        lv->Directors().Start(script, {}, nullptr, &bindings, nullptr, ape::Director_OneShotFlag);
    };
    h.projector = [this](int entity, float at[3], float* width) { return lights.Projector(entity, at, width); };
    // the guards' effect directors (FUN_00014004 / FUN_000143c8: "This" the guard, "localMatrix" his matrix),
    // their lifetime states (FUN_000daec8: only a state the script has, FUN_004cfa08) and the lamp (the projector's vf 0x30)
    h.effect = [this](const std::string& name, int entity, bool keep) -> void* {
        const world::Entity* e = w().Get(entity);
        if (!e || !level->Directors().Def(name)) return nullptr;
        const std::map<uint32_t, int> bindings{{ape::HashName("This"), entity}};
        ape::Director* d = level->Directors().Start(name, {}, nullptr, &bindings, nullptr,
                                                    keep ? ape::Director_OwnEffectsFlag : ape::Director_OneShotFlag);
        if (d) d->vars.matrices[ape::HashName("localMatrix")] = e->world.m;
        return d;
    };
    h.endEffect = [lv = level](void* effect, bool stop) {
        for (ape::Director* d : lv->Directors().All()) {
            if (d != effect || d->ended) continue;
            // (flag 0x200: it ends once finished, its spawns released with it; FUN_004d0300: now)
            d->oneShot = true;
            d->ownSpawns = 2;
            if (stop) d->ended = true;
        }
    };
    h.lifetime = [this](int entity, const char* state) { lifetimeState(entity, state); };
    h.lamp = [this](int entity, bool on) { lights.Enable(entity, on); };
    // the custom takedown's director (FUN_0013d618 substate 5: FUN_000dce6c, This the player, Enemy the guard)
    h.takedownScript = [this](const std::string& script, int player, int guard) {
        if (!level || !level->Directors().Def(script)) return false;
        const std::map<uint32_t, int> params{{ape::HashName("This"), player}, {ape::HashName("Enemy"), guard}};
        ape::Director* d = level->Directors().Start(script, {}, nullptr, &params, nullptr, ape::Director_OwnEffectsFlag);
        if (!d) return false;
        d->oneShot = true;
        app.Trace("takedown: %s", script.c_str());
        return true;
    };
    h.takedownInput = [this](const std::string& script, int input) {
        if (ape::Director* d = level ? level->Directors().Find(script) : nullptr) d->vars.ints[ape::HashName("input")] = input;
    };
    h.takedownState = [this](const std::string& script) {
        const ape::Director* d = level ? level->Directors().Find(script) : nullptr;
        return d && !d->ended && !(d->oneShot && d->Finished()) ? d->state : std::string{};
    };
    // a running IGC's entity list (its SetEntity objects): a ScriptedPath AI's frame skips while held
    h.inSequence = [this](int entity) {
        for (const ape::Director* q : igcQueue)
            for (const auto& [var, id] : q->objects)
                if (id == entity) return true;
        return false;
    };
    h.deathTrigger = [this](bphys::BodyId body) {
        for (const std::string& name : sly.TriggersTouching(body)) {
            if (triggersOff.count(ape::HashName(name))) continue;
            if (const TriggerDeath* t = deathTrigger(name)) return t->type == ape::HashName("Water") ? 1 : 2;
        }
        return 0;
    };
    h.onScreen = [lv = level](const float p[3]) {
        const agl::View v = lv->World().View(16.0f / 9.0f);
        const auto q = v.view.point({p[0], p[1] + 1.0f, p[2]});
        if (q[2] > -0.1f) return false;   // (behind the camera: it looks down -z)
        const float t = std::tan(v.fovY * 0.5f * 3.14159265f / 180.0f), d = -q[2];
        return std::fabs(q[1]) <= t * d && std::fabs(q[0]) <= t * v.aspect * d;
    };
    // (game/carry.cpp) the carry's collision owner, a placed breakable as an entity, a dispenser's item
    h.collision = &sly;
    h.adopt = [this](const std::string& instance) {
        if (instance.find('@') != std::string::npos) return -1;   // (a frame's breakable child stays on its frame)
        const world::Entity* e = w().Find(instance);
        return e ? e->id : adoptIProp(instance);
    };
    h.spawnItem = [this](const std::string& def, const world::Mat4& at) {
        const std::string name = def + "_" + std::to_string(++spawnedItems);
        world::Entity* e = w().Spawn(def, at, name, name);
        if (!e) return -1;
        registerBreakable(*e);
        return e->id;
    };
    actors.SetHost(std::move(h));
}

void Job::Impl::loadBreakables() {
    struct Def {
        std::string name;
        ape::XmbNode node;
        bool breakable = false;
        std::string geom;   // its objDefName / objInstName
        std::vector<std::string> children;
    };
    std::map<uint32_t, Def> byGeom;   // objDefName / objInstName hash ->
    std::map<uint32_t, Def> byName;
    for (const ape::XmblDocument* doc : level->EntityDocs())
        for (auto root = doc->Root(0); root; root = root.NextSibling())
            for (auto defs = root.FirstChild("Defs"); defs; defs = defs.NextSibling("Defs"))
                for (auto d = defs.FirstChild(); d; d = d.NextSibling()) {
                    Def def;
                    def.name = attr(d, "Name");
                    if (def.name.empty()) continue;
                    def.node = d;
                    const char* cat = d.GetString(0x161eabc1u);
                    def.breakable = cat && ape::HashName(cat) == ape::HashName("BREAKABLE") &&
                                    d.NameHash() != ape::HashName("ItemCollect");
                    if (cat && ape::HashName(cat) == ape::HashName("BREAKABLE"))
                        for (const char* key : {"objDefName", "objInstName"})
                            if (const char* g = d.GetString(key); g && *g) {
                                bool noDestroy = false;
                                d.GetBool(ape::HashName("NoDestroy"), &noDestroy, false);
                                breakableGeoms[ape::HashName(g)] = noDestroy;
                            }
                    if (auto ch = d.FirstChild("EntityChildren"))
                        for (auto c = ch.FirstChild("EntityChild"); c; c = c.NextSibling("EntityChild")) def.children.push_back(attr(c, "Name"));
                    for (const char* key : {"objDefName", "objInstName"})
                        if (const char* g = d.GetString(key); g && *g) def.geom = g;
                    if (!def.geom.empty()) byGeom.try_emplace(ape::HashName(def.geom), def);
                    byName[ape::HashName(def.name)] = def;
                }
    for (const ape::XmblDocument* doc : level->EntityDocs())
        for (auto root = doc->Root(0); root; root = root.NextSibling())
            for (auto ins = root.FirstChild("instances"); ins; ins = ins.NextSibling("instances"))
                for (auto it = ins.FirstChild(); it; it = it.NextSibling())
                {
                    if (const char* script = it.GetString(0x7973efa5u); script && *script) activationScripts[ape::HashName(attr(it, "Name"))] = script;
                    if (const char* script = it.GetString(0x675c8395u); script && *script) safeOpenScripts[ape::HashName(attr(it, "Name"))] = script;
                }
    size_t n = 0;
    for (const hp::Instance& in : w().Scene().instances) {
        if (in.kind != "GINS" || !(in.flags & 1)) continue;
        const auto it = byGeom.find(in.defHash);
        if (it == byGeom.end()) continue;
        const world::Mat4 m = w().InstanceWorld(in);
        const float pos[3]{m.at(0, 3), m.at(1, 3), m.at(2, 3)};
        if (it->second.breakable) {
            actors.AddBreakable(in.name, in.name, pos, it->second.node), ++n;
            continue;
        }
        for (const std::string& child : it->second.children)
            if (const auto c = byName.find(ape::HashName(child)); c != byName.end() && c->second.breakable) {
                // Adopt the placed frame so the world instantiates its authored EntityChildren.
                world::Entity* frame = w().Find(in.name);
                if (!frame) frame = w().Get(adoptIProp(in.name));
                int entity = -1;
                for (const auto& e : w().Entities())
                    if (frame && e->entityChild && e->attachTo == frame->id && e->def == w().Def(child)) {
                        entity = e->id;
                        break;
                    }
                const std::string key = child + "@" + in.name;
                const world::Entity* placed = w().Get(entity);
                const auto& transform = placed ? placed->world : m;
                const float at[]{transform.at(0, 3), transform.at(1, 3), transform.at(2, 3)};
                actors.AddBreakable(child, key, at, c->second.node);
                if (!c->second.geom.empty()) sly.PlacePropAt(c->second.geom, transform, key);
                ++n;
            }
    }
    app.Trace("breakable props: %zu", n);
}

void Job::Impl::registerBreakable(world::Entity& e) {
    if (!e.def || !e.def->node) return;
    const ape::XmbNode def = e.def->node;
    const char* category = def.GetString(0x161eabc1u);
    if (!category || ape::HashName(category) != ape::HashName("BREAKABLE")) return;
    // FUN_001fa238 clones the item body independently of whether it can be targeted.
    // ItemCollect entities use the pickup collision path.
    if (def.NameHash() == ape::HashName("ItemCollect")) return;
    sly.AddFixedItemBody(e);
    const float at[3]{e.world.at(0, 3), e.world.at(1, 3), e.world.at(2, 3)};
    actors.AddBreakable(e.name, e.name, at, def);
}

void Job::Impl::updatePropDamage() {
    // FUN_000e0734 sends the damage events from the item's own update.
    // A lifetime can schedule more hits, so traverse the records already queued.
    for (auto& hit : std::exchange(propDamage, {})) {
        world::Entity* e = w().Find(hit.instance);
        if (!e) {
            if (const size_t split = hit.instance.find('@'); split != std::string::npos) {
                const std::string parentName = hit.instance.substr(split + 1);
                world::Entity* parent = w().Find(parentName);
                if (!parent) parent = w().Get(adoptIProp(parentName));
                if (parent)
                    for (int id : w().EntityChildren(parent->id)) {
                        world::Entity* child = w().Get(id);
                        if (child && child->def && ape::HashName(child->def->name) == ape::HashName(hit.name)) {
                            e = child;
                            break;
                        }
                    }
            } else {
                e = w().Get(adoptIProp(hit.instance));
            }
        }
        if (!e) continue;
        if (e->lifetimePending && !e->lifetime) {
            propDamage.push_back(std::move(hit));
            continue;
        }
        const int entity = e->id;
        auto send = [&](const std::string& state) {
            const world::Entity* target = w().Get(entity);
            if (!target || !directorAlive(target->lifetime)) return false;
            const uint32_t hash = ape::HashName(state);
            for (auto n = target->lifetime->def.FirstChild("state"); n; n = n.NextSibling("state"))
                if (const char* name = n.GetString("Name"); name && ape::HashName(name) == hash) {
                    target->lifetime->ChangeState(state);
                    return true;
                }
            return false;
        };
        send("damage");
        if (hit.state > 0) send("damage" + std::to_string(hit.state));
        if (!hit.final) continue;
        if (hit.destroy) {
            sly.RemoveProp(hit.instance);
            // the destroyed Item is deactivated (FUN_000e1738 -> vf 0x60 FUN_00737858 -> FUN_000cfec4 -> vf 0xf4
            // FUN_000e158c: its components switched off), so the sounds it carries end with it: Bottle_Lifetime's Spawn
            // starts the looping ~BottleBounce AttachToEntity, which otherwise played on after the bottle broke. The
            // destroy state's own sounds start after this.
            // TODO: the exact retail call that stops the entity's AttachToEntity slots (+0x100) is not pinned down
            if (world::Entity* target = w().Get(entity)) w().StopEntitySounds(*target);
            if (!collectibles.BreakBottle(entity) && !send("destroy"))
                if (world::Entity* target = w().Get(entity)) w().SetVisible(*target, false, true);
        } else {
            send("damageFinal");
        }
        goals.Event("destroy", hit.name, "");
        app.Trace("broke %s", hit.name.c_str());
    }
}

void Job::Impl::lifetimeState(int entity, const char* state) {
    world::Entity* e = w().Get(entity);
    if (!e) return;
    const ape::Director* life = e->lifetime;
    ape::XmbNode def = life ? life->def : (e->def && !e->def->lifetime.empty() ? level->Directors().Def(e->def->lifetime) : ape::XmbNode());
    // (a state by name, or by its hash "#xxxxxxxx" when only the hash is known: the perception's 0x68b70100)
    const uint32_t want = state[0] == '#' ? uint32_t(std::strtoul(state + 1, nullptr, 16)) : ape::HashName(state);
    std::string found;
    for (ape::XmbNode st = def ? def.FirstChild(ape::HashName("state")) : ape::XmbNode(); st && found.empty(); st = st.NextSibling(ape::HashName("state")))
        if (const char* n = st.GetString("Name"); n && ape::HashName(n) == want) found = n;
    if (found.empty()) return;
    if (e->lifetime) e->lifetime->ChangeState(found);
    else if (e->lifetimePending) e->pendingLifetimeState = found;
}

// the level's SentryLights (FUN_001d2ea8 for each Sly_SentryLight tag at level setup)
void Job::Impl::loadSentries() {
    sentries.Clear();
    SentryLights::Host h;
    h.world = &w();
    h.lights = &lights;
    h.spawn = [this](const std::string& def, const world::Mat4& at, const std::string& name) {
        world::Entity* e = w().Spawn(def, at, name, name);
        return e ? e->id : -1;
    };
    h.lifetime = [this](int entity, const char* state) { lifetimeState(entity, state); };
    h.occupied = [this](const std::string& trigger) { return occupants.count(ape::HashName(trigger)) != 0; };
    h.script = [lv = level](const std::string& script, int entity) {
        if (!lv->Directors().Def(script)) return;
        const std::map<uint32_t, int> bindings{{ape::HashName("This"), entity}};
        lv->Directors().Start(script, {}, nullptr, &bindings, nullptr, ape::Director_OneShotFlag);
    };
    h.unit = [lv = level] { return lv->Random().Unit(); };
    h.fire = [this](const std::string& def, const float from[3], const float dir[3], float speed) { shots.Fire(def, from, dir, speed, false); };
    h.trace = [this](const std::string& l) { app.Trace("%s", l.c_str()); };
    const Tuning& t = app.GameTuning();
    h.followDistMax = t.Float("Entity.SentryLight.AlertFollowDistMax", 10.0f);
    h.onTargetSpeed = t.Float("Entity.SentryLight.AlertOnTgtSpeed", 5.0f);
    h.cooldownSpeed = t.Float("Entity.SentryLight.AlertCooldownTgtSpeed", 5.0f);
    sentries.SetHost(std::move(h));
    std::vector<const ape::XmblDocument*> docs;
    for (const auto& d : gameplayDocs) docs.push_back(d.get());
    if (const size_t n = sentries.Load(docs, level->EntityDocs(), w().Scene())) app.Trace("sentry lights: %zu", n);
}

// the lights' sweep every frame, their spotting of the first player while he is in control
void Job::Impl::updateSentries(float dt, bool control) {
    if (!sentries.Count()) return;
    SentryLights::Target t;
    if (const world::Entity* pe = w().Get(player)) {
        t.entity = player;
        t.active = !sly.Dead();
        const float* p = sly.Position();
        std::copy(p, p + 3, t.feet);
        t.radius = Player::kRadius, t.height = Player::kHeight;
        const world::Vec3 c = pe->def ? pe->world.point(pe->def->characterTargetOffset) : world::Vec3{p[0], p[1] + 1, p[2]};
        std::copy(c.begin(), c.end(), t.aim);
    }
    sentries.Update(dt, t, control && t.active && !dbg::Noclip() && !failCutscene && !jobFail.active);
}

// the level's lasers: the Sly_LaserGroup / LaserFixed / LaserSpline / LaserAnchor / LaserField tags
// (FUN_003a1d34 at level setup), their tuning from Entity.Laser.* / Entity.LaserField.* (FUN_003a2948)
void Job::Impl::loadLasers() {
    lasers.Clear();
    Lasers::Host h;
    h.world = &w();
    h.start = [lv = level](const std::string& script) -> ape::Director* {
        if (!lv->Directors().Def(script)) return nullptr;
        return lv->Directors().Start(script, {}, nullptr, nullptr, nullptr, ape::Director_OwnEffectsFlag);
    };
    h.stop = [](ape::Director* d) { d->ended = true; };
    h.lifetime = [this](int entity, const char* state) { lifetimeState(entity, state); };
    h.occupied = [this](const std::string& trigger) { return occupants.count(ape::HashName(trigger)) != 0; };
    h.unit = [lv = level] { return lv->Random().Unit(); };
    h.players = [this] {
        std::vector<Lasers::Host::Body> out;
        using DT = Player::DamageType;
        auto add = [&](Player& p, int entity) {
            if (!w().Get(entity) || p.Dead()) return;
            Lasers::Host::Body b;
            std::copy_n(p.Position(), 3, b.feet);
            b.radius = Player::kRadius, b.height = Player::kHeight;
            b.hurt = [&p](float dmg, bool electric, const float from[3]) { p.Damage(dmg, from, electric ? DT::Electric : DT::Fire); };
            out.push_back(std::move(b));
        };
        // RPCS3 (ref/bentfb3) keeps Bentley on SLaserField_laser02's floor through
        // ParisPrologue_IGC_BentlyFlashbackAll after SewerLaser_On turned it on, unhurt: the field still hits him, but
        // the IGC's SetEntity holds him (+0xac bit 1) and FUN_00125a80 refuses the damage (Player::Damage, ScriptHeld)
        if (!dbg::Noclip() && !failCutscene && !jobFail.active) {
            add(sly, player);
            forMates([&](Mate& m) { add(m.p, m.entity); });
        }
        return out;
    };
    h.trace = [this](const std::string& l) { app.Trace("%s", l.c_str()); };
    const Tuning& t = app.GameTuning();
    auto str = [&](const char* key, std::string& v) { if (t.Has(key)) v = t.String(key, v); };
    str("Entity.Laser.DefaultGeom", h.defaultGeom);
    str("Entity.Laser.DefaultDirScriptPt1", h.defaultPoint1);
    str("Entity.Laser.DefaultDirScriptPt2", h.defaultPoint2);
    str("Entity.LaserField.DefaultOutlineGeom", h.fieldOutline);
    str("Entity.LaserField.DefaultJointEntityDef", h.fieldJoint);
    h.fieldJointY = t.Float("Entity.LaserField.DefaultJointYOffset", h.fieldJointY);
    const char* base[3] = {"Mat_LaserAField", "Mat_LaserAGrid", "Mat_LaserAPulse"};
    for (int l = 0; l < 3; ++l) {
        const std::string key = "Entity.LaserField.DefaultMaterial" + std::to_string(l + 1);
        h.fieldMaterials[size_t(l)][0] = t.String(key.c_str(), base[l]);
        for (int c = 1; c < 16; ++c) h.fieldMaterials[size_t(l)][size_t(c)] = t.String((key + "Child" + std::to_string(c)).c_str(), "");
    }
    if (const std::string c = t.String("Entity.LaserField.DefaultVertColor", "#ffffffff"); c.size() == 9 && c[0] == '#') {
        const uint32_t v = uint32_t(std::stoul(c.substr(1), nullptr, 16));
        for (int k = 0; k < 4; ++k) h.fieldColour[k] = uint8_t(v >> (24 - 8 * k));
    }
    h.flickerDelay = t.Float("Entity.Laser.FlickerDelayTimeMax", h.flickerDelay);
    h.flickerTime = t.Float("Entity.Laser.FlickerTimeMax", h.flickerTime);
    h.flickerMinToggle = t.Float("Entity.Laser.FlickerMinToggleTime", h.flickerMinToggle);
    h.flickerMaxToggle = t.Float("Entity.Laser.FlickerMaxToggleTime", h.flickerMaxToggle);
    if (t.Has("Entity.Laser.PlayerCylinderScale")) {
        const auto v = t.Vec3("Entity.Laser.PlayerCylinderScale");
        h.cylinderRadius = v[0], h.cylinderHeight = v[1];
    }
    h.forceElectric = t.Bool("Entity.Gadget.Laser.ForceElectricDamage", true);
    lasers.SetHost(std::move(h));
    std::vector<const ape::XmblDocument*> docs;
    for (const auto& d : gameplayDocs) docs.push_back(d.get());
    if (const size_t n = lasers.Load(docs, w().Scene())) app.Trace("lasers: %zu (%s)", n, lasers.Describe().c_str());
}

void Job::Impl::loadSpawners() {
    loot.Build(level->EntityDocs());
    for (const auto& doc : gameplayDocs)
        for (auto root = doc->Root(0); root; root = root.NextSibling())
            for (auto e = root.FirstChild("EnemySetting"); e; e = e.NextSibling("EnemySetting")) enemySettings[ape::HashName(attr(e, "Name"))] = e;
    // the ScriptedPath AIs' settings (Scripts\Actors\Eljefe\EljefeVillageSettings.xmb: ElJefeVillageSettings)
    for (const auto& doc : gameplayDocs)
        for (auto root = doc->Root(0); root; root = root.NextSibling())
            for (auto e = root.FirstChild("ScriptedPathSetting"); e; e = e.NextSibling("ScriptedPathSetting"))
                scriptedPathSettings[ape::HashName(attr(e, "Name"))] = e;
    loadPaths();
    // the AI spawners' PartrolProxyPointName (h_ba894549) by spawner instance
    for (const auto& doc : gameplayDocs) {
        const auto root = doc->FindRoot("GAMEPLAY");
        for (auto n = root ? root.FirstChild("node") : ape::XmbNode(); n; n = n.NextSibling("node"))
            if (const char* proxy = n.GetString(0xba894549u); proxy && *proxy && attr(n, "Type") == "Sly_AISpawner")
                for (auto a = n.FirstChild("association"); a; a = a.NextSibling("association")) spawnerProxy[ape::HashName(attr(a, "Value"))] = proxy;
    }
    Spawners::Host h;
    h.scene = &w().Scene();
    h.instanceWorld = [this](const hp::Instance& in) { return w().InstanceWorld(in); };
    h.unit = [this] { return level->Random().Unit(); };
    h.player = [this]() -> const float* { return w().Get(player) ? sly.Position() : nullptr; };
    h.camera = [this]() -> const float* {
        static float eye[3];
        const agl::View v = w().View(16.0f / 9.0f);
        const world::Mat4 inv = v.view.inverseAffine();
        eye[0] = inv.at(0, 3), eye[1] = inv.at(1, 3), eye[2] = inv.at(2, 3);
        return eye;
    };
    h.inView = [this](const float p[3], float margin) {
        // the camera's frustum planes, grown by the margin (the original's eight plane tests of FUN_004536e0)
        const agl::View v = w().View(16.0f / 9.0f);
        const auto q = v.view.point({p[0], p[1], p[2]});
        const float d = -q[2];
        if (d < v.nearZ - margin || d > v.farZ + margin) return false;
        const float ty = std::tan(v.fovY * 0.5f * 3.14159265f / 180.0f), tx = ty * v.aspect;
        const float ny = 1.0f / std::sqrt(1 + ty * ty), nx = 1.0f / std::sqrt(1 + tx * tx);
        return (std::fabs(q[1]) - ty * d) * ny <= margin && (std::fabs(q[0]) - tx * d) * nx <= margin;
    };
    h.spawn = [this](const std::string& def, const world::Mat4& at, const std::string& name, const std::string& setting,
                     const SpawnField* field, uint32_t spawner) {
        return spawnEntity(def, at, name, setting, field, spawner);
    };
    h.gone = [this](int id) { return !w().Get(id) || !actors.Alive(id); };
    h.remove = [this](int id) {
        if (const world::Entity* entity = w().Get(id)) {
            actors.RemoveBreakable(entity->name);
            std::erase_if(propDamage, [&](const PropDamage& hit) { return hit.instance == entity->name; });
            sly.RemoveProp(entity->name);
            w().Remove(id);
        }
    };
    h.settingDef = [this](const std::string& setting) { return settingDef(setting); };
    h.heavy = [this](const std::string& setting) { return enemySetting(setting).heavy; };
    h.spawnClip = [this](const std::string& setting) { return !enemySetting(setting).spawnAnim.empty(); };
    h.trace = [this](const std::string& l) { app.Trace("%s", l.c_str()); };
    h.defaultNoSpawnDist = app.GameTuning().Float("AI.DefaultNoSpawnDist", 20.0f);
    spawners.SetHost(std::move(h));
    const size_t count = spawners.Load(gameplayDocs);
    const size_t started = spawners.Start();
    app.Trace("spawners: %zu (%zu from the start)", count, started);
    // (the level's Sly_Teleporter tags, FUN_001eba20)
    if (const size_t n = teleporters.Load(w(), gameplayDocs)) {
        app.Trace("teleporters: %zu", n);
        for (const std::string& line : teleporters.Describe(w())) app.Trace("%s", line.c_str());
    }
    // FUN_002df198: a job running -> the hideout teleporter's lifetime "IsInJob" (the warning icon)
    if (!job.empty()) teleporters.JobRunning(w());
    loadSentries();
    loadLasers();
}

// EnemySetting -> its EntityDefName through the inherit chain
std::string Job::Impl::settingDef(const std::string& setting) const {
    uint32_t h = ape::HashName(setting);
    for (int guard = 0; guard < 8; ++guard) {
        const auto it = enemySettings.find(h);
        if (it == enemySettings.end()) break;
        if (const char* d = it->second.GetString("EntityDefName"); d && *d) return d;
        const char* in = it->second.GetString("inherit");
        if (!in) break;
        h = ape::HashName(in);
    }
    return {};
}

// a spawner (Spawners::Enable) or, for a name no spawner / group tag has, the instances parented to it
void Job::Impl::enableSpawner(const std::string& name, bool on, int depth) {
    if (spawners.Enable(name, on)) return;
    const uint32_t h = ape::HashName(name);
    const hp::Level& scene = w().Scene();
    int index = -1;
    for (size_t i = 0; i < scene.instances.size(); ++i)
        if (scene.instances[i].nameHash == h) {
            index = int(i);
            break;
        }
    if (index < 0 || depth > 4) return;
    int children = 0;
    for (const hp::Instance& in : scene.instances)
        if (in.parent == index) enableSpawner(in.name, on, depth + 1), ++children;
    if (std::getenv("SLY4_SPAWN_DEBUG")) app.Trace("spawner parent %s: %d children", name.c_str(), children);
}

// the setting an AI entity's own Enemy component names (its CompAI_<x> Type="Enemy" h_3a034393: the
// tutorial's key rat, spawned by an entity spawner)
std::string Job::Impl::aiSettingOf(const std::string& def, const char* wantType) {
    const world::EntityDef* ed = w().Def(def);
    if (!ed || !ed->node) return {};
    std::vector<std::string> comps;
    if (const auto list = ed->node.FirstChild("components"))
        for (auto c = list.FirstChild("component"); c; c = c.NextSibling("component"))
            if (const char* n = c.GetString("Name")) comps.push_back(n);
    std::function<std::string(ape::XmbNode)> search = [&](ape::XmbNode n) -> std::string {
        for (auto c = n.FirstChild(); c; c = c.NextSibling()) {
            const char* name = c.GetString("Name");
            const char* type = c.GetString("Type");
            if (name && type && ape::HashName(type) == ape::HashName(wantType))
                for (const std::string& want : comps)
                    if (ape::HashName(want) == ape::HashName(name)) return c.GetString(0x3a034393u) ? c.GetString(0x3a034393u) : "";
            if (std::string r = search(c); !r.empty()) return r;
        }
        return {};
    };
    for (const ape::XmblDocument* doc : level->EntityDocs())
        for (auto root = doc->Root(0); root; root = root.NextSibling())
            if (std::string r = search(root); !r.empty()) return r;
    return {};
}

// one spawn (Spawners' host): the entity at the frame; a guard gets its EnemySetting and path, El Jefe is the boss, a
// critter its CritterSetting (a spawn field's critter faces k x 90 degrees about the world's up, FUN_0001d670)
int Job::Impl::spawnEntity(const std::string& def, const world::Mat4& at, const std::string& name, const std::string& setting,
                           const SpawnField* field, uint32_t spawner) {
    if (!w().Def(def)) {
        app.Trace("spawn %s: no definition %s", name.c_str(), def.c_str());
        return -1;
    }
    world::Mat4 where = at;
    const ape::XmbNode cs = critterSetting(def);
    if (field && cs) {
        const float yaw = float(int(level->Random().Unit() * 4.0f) & 3) * 3.14159265f * 0.5f;
        const float c = std::cos(yaw), s = std::sin(yaw);
        where.at(0, 0) = c, where.at(1, 0) = 0, where.at(2, 0) = -s;
        where.at(0, 1) = 0, where.at(1, 1) = 1, where.at(2, 1) = 0;
        where.at(0, 2) = s, where.at(1, 2) = 0, where.at(2, 2) = c;
    }
    world::Entity* e = w().Spawn(def, where, name, name);
    if (!e) return -1;
    const world::EntityDef* ed = w().Def(def);
    // (G1) a spawned entity's ColParts (EntitySpawner_TimeMachine01's time machine: keyframed, layer 3)
    if (ed) sly.AddColParts(w(), *ed, e->world, name);
    registerBreakable(*e);
    std::string ai = setting;
    if (ai.empty() && ed && ed->node && ed->node.NameHash() == ape::HashName("AIEntity")) ai = aiSettingOf(def);
    // El Jefe (CompAI_Eljefe, Boss_ElJefe) is the boss, not a guard
    if (ape::HashName(def) == ape::HashName("Eljefe")) {
        bossEntity = e->id;
        eljefe.Clear();
    } else if (!ai.empty()) {
        int node = -1;   // (the spawner's PartrolProxyPointName, else the nearest point: FUN_00011d08)
        if (const auto px = spawnerProxy.find(spawner); px != spawnerProxy.end())
            if (const auto pn = pathNodes.find(ape::HashName(px->second)); pn != pathNodes.end()) node = pn->second;
        setupAnimTree(*e);   // (the AnimTree's layers: the upper body's hit reaction)
        actors.AddGuard(e->id, name, def, enemySetting(ai), node);
    }
    if (cs) critters.Add(e->id, CritterSetting::From(cs), field);
    // an entity spawner's SentryLight (FUN_001d1b18): one without a spline
    if (ed && sentries.IsSentryDef(*ed)) sentries.AddSpawned(e->id);
    // the fishing minigame's spawn callback on its group (FUN_004566bc -> FUN_003b77d8): the spawner
    // point's parent
    if (fishing.Active()) {
        const hp::Level& scene = w().Scene();
        if (const auto it = scene.instanceByName.find(spawner); it != scene.instanceByName.end())
            if (const int parent = scene.instances[size_t(it->second)].parent; parent >= 0) fishing.Spawned(scene.instances[size_t(parent)].name, e->id);
    }
    app.Trace("spawned %s (%s) at %.2f %.2f %.2f", name.c_str(), def.c_str(), e->world.at(0, 3), e->world.at(1, 3), e->world.at(2, 3));
    return e->id;
}

// the player at the goal's checkpoint (the original keeps one player entity, "Player01_Controllable"; a failed goal
// restarts it at the goal's checkPoint)
void Job::Impl::spawnPlayer(const ape::XmbNode& goal) {
    std::string at = attr(goal, "checkPoint");
    // a goal without one: the last checkpoint, else the level's default spawn point (every level has
    // Spawn_Player_Default; Spiked Sushi's first goal in the Fishing Caves names none)
    if (at.empty()) at = checkpoint.empty() ? std::string("Spawn_Player_Default") : checkpoint;
    world::Mat4 where;
    if (!at.empty() && !w().PointWorld(at, &where)) app.Trace("no checkpoint %s", at.c_str());
    checkpoint = at;
    // FUN_00322d88 records attachToSplineAtCheckPoint for the story player.
    goal.GetBool(ape::HashName("attachToSplineAtCheckPoint"), &checkpointAttach, false);
    // the goal's character (associatedPlayer: Sly, Bentley, Murray): another one takes over at the checkpoint, as the
    // original's character change (its IGC places them; the job's Bentley and Murray goals)
    std::string who = attr(goal, "associatedPlayer");
    if (who.empty()) who = attr(goal, "associatedDef");   // (the parser reads both; Sushi House: "Rioichi")
    who = jobActor(who);
    if (!who.empty() && w().Def(who) && ape::HashName(who) != ape::HashName(playerDef)) {
        if (w().Get(player)) w().Remove(player), player = -1;
        app.Trace("player %s -> %s", playerDef.c_str(), who.c_str());
        playerDef = who;
    }
    placeCompanions(goal);
    if (w().Get(player)) {
        if (checkpointAttach) sly.QueueCheckpointAttach();
        return;
    }
    if (world::Entity* e = w().Spawn(playerDef, where, "Player01_Controllable", "Player01_Controllable")) {
        player = e->id;
        sly.Attach(w(), player);
        if (checkpointAttach) sly.QueueCheckpointAttach();
        if (const world::Entity* pe = w().Get(player)) combatFor(*pe);
        // developers: SLY4_PLAYER_AT="x,y,z[,yaw degrees]" puts Sly there (the RPCS3 parity runs' start)
        if (const char* at = std::getenv("SLY4_PLAYER_AT")) {
            float p[4]{0, 0, 0, 0};
            if (std::sscanf(at, "%f,%f,%f,%f", &p[0], &p[1], &p[2], &p[3]) >= 3) sly.Place(p, p[3] * 3.14159265f / 180.0f);
        }
        // developers: SLY4_PLAYER_TRIGGER=<trigger> puts Sly inside that trigger (an alert zone: a goal's failure)
        if (const char* trig = std::getenv("SLY4_PLAYER_TRIGGER")) {
            float c[3];
            if (sly.TriggerCentre(trig, c)) sly.Teleport(c);
        }
        app.Trace("player %s at %s (%.2f %.2f %.2f)", playerDef.c_str(), at.c_str(), where.at(0, 3), where.at(1, 3), where.at(2, 3));
    } else {
        app.Trace("player %s: no entity definition", playerDef.c_str());
    }
}

// the goal's other characters: associatedPlayer2..9 with checkPoint2..9 (FUN_00322d88 reads them into the goal's
// slot arrays, +0x970 the characters). At the goal's start FUN_00487690 gives each one an entity of that definition,
// numbered after player 1 in slot order and named "Player%02d_Controllable" (FUN_000d9de0): one of the same definition
// is kept, a new one spawns at its slot's checkpoint (FUN_00486480), the ones the goal no longer names are removed
// (vtable +0x28). The level's start does the same for the goal it starts at (FUN_00486874), before the goals' scripts.
// Only player 1 is played (the story's slot count is 1, GameApp +0x1d); the others are the scenes' actors (the
// Prologue's Sly goals: Bentley as Player02_Controllable, hidden by Prologue_DisablePlayer2 until the skylight IGC
// shows him and his title card). A co-op mate in that seat plays the part instead (the same name).
void Job::Impl::placeCompanions(const ape::XmbNode& goal) {
    std::vector<std::pair<std::string, std::string>> want;   // definition, checkpoint
    for (int i = 2; i <= 9; ++i) {
        const std::string n = std::to_string(i);
        const std::string who = jobActor(attr(goal, ("associatedPlayer" + n).c_str()));
        if (!who.empty() && w().Def(who)) want.emplace_back(who, attr(goal, ("checkPoint" + n).c_str()));
    }
    std::vector<int> next(want.size(), -1);
    for (size_t j = 0; j < want.size(); ++j)   // (the same definition in the same seat: kept where it is)
        if (j < companions.size())
            if (const world::Entity* e = w().Get(companions[j]); e && e->def && ape::HashName(e->def->name) == ape::HashName(want[j].first))
                next[j] = companions[j];
    for (int id : companions)
        if (std::find(next.begin(), next.end(), id) == next.end() && w().Get(id)) w().Remove(id);
    for (size_t j = 0; j < want.size(); ++j) {
        if (next[j] >= 0) continue;
        const int seat = int(j) + 1;   // (0-based: player 1 is seat 0)
        bool mate = false;
        for (const auto& m : mates) mate |= m && m->seat == seat;
        if (mate) continue;
        char name[32];
        std::snprintf(name, sizeof name, "Player%02d_Controllable", seat + 1);
        world::Mat4 where;
        if (!want[j].second.empty() && !w().PointWorld(want[j].second, &where)) app.Trace("no checkpoint %s", want[j].second.c_str());
        if (world::Entity* e = w().Spawn(want[j].first, where, name, name)) {
            next[j] = e->id;
            app.Trace("companion %s %s at %s (%.2f %.2f %.2f)", name, want[j].first.c_str(), want[j].second.c_str(), where.at(0, 3),
                      where.at(1, 3), where.at(2, 3));
        }
    }
    companions = std::move(next);   // (by seat: -1 where a mate plays the part)
}

void Job::Impl::queueIgc(ape::Director* d) {
    if (igcQueue.empty()) {
        // (FUN_0035b984: the meter taken away at once; its state reset, so the queue's end brings its intro back)
        if (!hudShown.empty() && ape::Hud_Find(hudShown) && ape::Hud_Find(hudShown)->shown) {
            ape::Hud_Hide(hudShown);
            world::Hud3D_HideNow(hudShown);
            meterPending = true;
        }
        // FUN_0035b984 runs every HUD's vf0c, the objective ticker's and the coins' too: a goal that starts and queues its
        // IGC at once (the Prologue's Intro Cinematic) has its ticker taken away with the IGC's start (RPCS3: no ticker
        // in the intro; ours kept it for its 8 s)
        for (const char* hud : {"Ticker", "CoinCounter"})   // (and the coins: RPCS3 shows none in the intro)
            if (ape::Hud_Find(hud) && ape::Hud_Find(hud)->shown) {
                ape::Hud_Hide(hud);
                world::Hud3D_HideNow(hud);
            }
    }
    igcQueue.push_back(d);
}

// (after the goals' update, as FUN_0048b830 in the level's state 2: the finished IGCs dropped; the queue's end shows
// the meter with its intro)
void Job::Impl::updateIgcQueue() {
    if (!igcQueue.empty()) {
        const auto& all = level->Directors().All();
        std::erase_if(igcQueue, [&](ape::Director* q) {
            for (ape::Director* d : all)
                if (d == q) return d->ended || d->Finished();
            return true;
        });
        if (igcQueue.empty()) app.Trace("igc queue: empty");
    }
    // (the requested meter: created and shown with its intro once no IGC is queued; FUN_003655d0 -> FUN_003651f0 ->
    // FUN_00364d28)
    if (igcQueue.empty() && meterPending && !fishing.Active()) {
        meterPending = false;
        if (!hudShown.empty() && ape::Hud_Find(hudShown) && !ape::Hud_Find(hudShown)->shown && !jobFail.active) {
            ape::Hud_Show(hudShown);
            hudHealth = -1;
        }
    }
}

// FUN_002e4040 (each frame from FUN_00491730, game progress DAT_00f64c20): for every goal in state 4 (active)
// while the counters are on (+0x64 bit 27: FUN_002e6e54) and the player's HUD allows it (FUN_0029a40c), the goal's vf 0x34
// {CounterType, done, total}; the HUD of that name (the HUD map 0x106c228 by name hash): with a total and more than one
// 3DTextObject "%d" done in the first text and "%d" total in the second (PhotoCounter's Numerator / Denominator), with a
// total and one text "%d/%d", without "%d"; shown with it (FUN_00363a3c, display time -1) or its first text set when it is
// up (FUN_00367530). A goal that completes (its word's bit 26 with state 5) with a counter: FUN_0036742c(type, 1, 1, 0),
// the HUD's outro (FUN_00362f1c). PhotoOp's "Photograph El Jefe" shows 0/1 (RPCS3 build/ref/jefe); its first five
// photos' 0/5 .. 4/5 are the goals' own scripts (SetPhotoCounterDisplayTo*, TurnOffPhotoCounter: h_742543cf / Since_Where)
void Job::Impl::updateGoalCounter() {
    world::Goals::Counter c;
    const bool has = goals.ActiveCounter(&c);
    if (!counterHud.empty() && (goals.Current() != counterGoal || !has)) {
        // (the goal is over: its counter goes; a goal restarted at its checkpoint keeps it)
        if (goals.Current() != counterGoal) {
            if (const ape::Hud* h = ape::Hud_Find(counterHud); h && h->shown) ape::Hud_Hide(counterHud);
            app.Trace("counter %s: hidden (goal over)", counterHud.c_str());
        }
        counterHud.clear();
        counterGoal = counterDone = counterTotal = -1;
    }
    if (!has || !igcQueue.empty() || jobFail.active) return;
    const ape::Hud* h = nullptr;
    for (const auto& [name, hud] : ape::Hud_All())
        if (ape::HashName(name) == ape::HashName(c.type)) h = hud.get();
    if (!h) return;
    std::string first, second;
    if (c.total != 0 && h->texts.size() > 1) first = std::to_string(c.done), second = std::to_string(c.total);
    else if (c.total != 0) first = std::to_string(c.done) + "/" + std::to_string(c.total);
    else first = std::to_string(c.done);
    if (counterHud != h->name || counterGoal != goals.Current() || counterDone != c.done || counterTotal != c.total)
        app.Trace("counter %s: %d / %d", h->name.c_str(), c.done, c.total);
    counterDone = c.done, counterTotal = c.total;
    counterHud = h->name;
    counterGoal = goals.Current();
    if (!h->shown) ape::Hud_Show(h->name, first, -1.0f);
    else ape::Hud_SetText(h->name, 0, first);
    if (!second.empty()) ape::Hud_SetText(h->name, 1, second);
}

// a character's meter HUD: the one named after its definition, else its definition's Type's (by name hash)
std::string Job::Impl::meterOf(const std::string& def) {
    const auto hudNamed = [](const std::string& n) -> std::string {
        for (const auto& [name, h] : ape::Hud_All())
            if (ape::HashName(name) == ape::HashName(n)) return name;
        return {};
    };
    std::string hud = hudNamed(def);
    if (hud.empty()) {
        const world::EntityDef* d = w().Def(def);
        const char* type = d && d->node ? d->node.GetString(ape::HashName("Type")) : nullptr;
        hud = type ? hudNamed(type) : std::string();
        if (hud.empty()) hud = type ? type : def;
    }
    return hud;
}

void Job::Impl::showMeterHud() {
    if (hudPlayer != playerDef) {
        // the character's meter HUD: the one named after the player's definition (Sly_SamuraiArmor, MadameMurray, an
        // ancestor's own: the debug swap copies it in with the actor, game/actorload.h), else its definition's Type's
        // (Rioichi_NoHood_PC -> Rioichi); the meter shown before goes
        // (by name hash, as the original's lookups: the data spells SlySabertooth's meter SlySaberTooth)
        const auto hudNamed = [](const std::string& n) -> std::string {
            for (const auto& [name, h] : ape::Hud_All())
                if (ape::HashName(name) == ape::HashName(n)) return name;
            return {};
        };
        std::string hud = hudNamed(playerDef);
        // the player definition's playerName (FUN_00226fa8, def +0x2a0: the RC car's "RCCar", the chicken
        // car's "ChickenTruck": UI/Meters/RCCar's and RCCarChicken's meter Names)
        if (hud.empty())
            if (const world::EntityDef* d = w().Def(playerDef); d && d->node)
                if (const char* pn = d->node.GetString(ape::HashName("playerName"))) hud = hudNamed(pn);
        if (hud.empty()) {
            const world::EntityDef* d = w().Def(playerDef);
            const char* type = d && d->node ? d->node.GetString(ape::HashName("Type")) : nullptr;
            hud = type ? hudNamed(type) : std::string();
            if (hud.empty()) hud = type ? type : playerDef;
        }
        if (!hudShown.empty() && hudShown != hud && ape::Hud_Find(hudShown)) ape::Hud_Hide(hudShown);
        // (shown by the HUD manager's pass after the goals' update, not while an IGC is queued: FUN_003655d0 creates
        // the requested meter only with the queue empty; updateIgcQueue)
        meterPending = true;
        app.Trace("hud: player %s -> meter %s%s", playerDef.c_str(), hud.c_str(), ape::Hud_Find(hud) ? "" : " (none)");
        hudPlayer = playerDef;
        hudShown = hud, hudPower = -1, hudAlert = false, alertPart.clear();
        // (the ticker's text in the new character's colour too: see showHud)
        uint8_t colour[4];
        if (level && level->CharacterColour(playerDef, colour))
            if (gui::Widget* label = gui::Gui_Find("InGame.3DElements.TickerFrame.ClipRegionFrame.Ticker.3DText_Msg"))
                std::copy_n(colour, 4, label->color);
        hudHealth = -1;
    }
}

void Job::Impl::showHud(const std::string& goalText) {
    showMeterHud();
    if (ape::Hud_Find("CoinCounter") && hudCoins < 0 && igcQueue.empty()) {
        hudCoins = progress::Loaded() ? progress::Coins() : 0;
        ape::Hud_Show("CoinCounter", std::to_string(hudCoins));
        collectibles.ShowCounters();
    }
    // the objective ticker is not shown here any more: the goals mark it pending at activation and the HUD
    // pass shows it once no IGC is queued (updateTicker)
    (void)goalText;
}

// FUN_002e4aac, the HUD pass after the goals' counter (FUN_00491730: not while an IGC is queued, GameApp
// +0x128214 != 0, nor in the freeze / fail states): a goal's pending ticker (Goals::TakeTicker, set by FUN_00326a58 when
// the goal or a child with the ticker flag and a text became active) is shown with the goal's ticker text (GoalSet vf
// 0x30, FUN_003280f8) for Goal.Ticker.DisplayTime (FUN_00363a3c), or dropped when the goal is no longer active. A
// goal that starts and queues its IGC at once (Photo Op's Photograph El Jefe) shows it when the IGC is over (RPCS3
// ref/jefe); the intro's goals complete under their IGC and show none (tick1).
void Job::Impl::updateTicker() {
    if (!igcQueue.empty() || jobFail.active || failCutscene) return;
    std::string text;
    if (!goals.TakeTicker(&text)) return;
    app.Trace("ticker: %s", text.empty() ? "(goal no longer active)" : text.c_str());
    if (text.empty()) return;
    showTicker(text);
}

// the GoalTimer element's HUD (FUN_003405a8, its show flag +0xa16): the time left as "%d:%02d" (whole
// minutes and seconds) on the Timer HUD: shown when it is not, shown again (its onUpdate) when the whole second changes,
// else its text set (FUN_00367530); hidden while an IGC is queued (the element's pause +0xa15 -> FUN_0036325c) and when
// no timer runs
void Job::Impl::updateGoalTimer() {
    float left = 0;
    const bool run = goals.ActiveTimer(&left) && igcQueue.empty() && !jobFail.active && !failCutscene;
    if (!run) {
        if (goalTimerShown >= 0 && ape::Hud_Find("Timer")) ape::Hud_Hide("Timer");
        goalTimerShown = -1;
        return;
    }
    const ape::Hud* hud = ape::Hud_Find("Timer");
    if (!hud) return;
    const unsigned minutes = unsigned(left / 60.0f);
    const int seconds = int(left - float(minutes) * 60.0f);
    const int whole = int(std::floor(left));
    char text[32];
    std::snprintf(text, sizeof text, "%d:%02d", minutes, seconds);
    if (goalTimerShown < 0 || !hud->shown) {
        ape::Hud_Show("Timer", text, -1);
    } else if (whole != goalTimerShown) {
        ape::Hud_Show("Timer", text, -1);
        ape::Hud_Retrigger("Timer");
    } else {
        ape::Hud_SetText("Timer", 0, text);
    }
    goalTimerShown = whole;
}

void Job::Impl::showTicker(const std::string& goalText) {
    if (!goalText.empty() && ape::Hud_Find("Ticker")) {
        std::string text = goalText;
        if (text[0] == '$')
            if (const char* t = app.Strings().Find(ape::HashName(text.substr(1)))) text = t;
        ape::Hud_Show("Ticker", text, app.GameTuning().Float("Goal.Ticker.DisplayTime", 8.0f));
        // in the player character's colour (their marker's, LevelSession::CharacterColour; RPCS3: Kid's
        // ticker #a77a0d, Galleth's #8a8ad1, Salim's #277476), not the authored #ebc113
        uint8_t colour[4];
        if (level && level->CharacterColour(playerDef, colour))
            if (gui::Widget* label = gui::Gui_Find("InGame.3DElements.TickerFrame.ClipRegionFrame.Ticker.3DText_Msg"))
                std::copy_n(colour, 4, label->color);
    }
}

void Job::Impl::weatherCellPlace(ape::Director* d, const WeatherGrid& g, int i, int j, int k) {
    // (FUN_00222b18: the cell's director's localMatrix = identity rotation at centre + (i, j, k) x GridSize; "move")
    std::array<float, 16> m{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    m[12] = g.centre[0] + float(i) * g.def->grid;
    m[13] = g.centre[1] + float(j) * g.def->grid;
    m[14] = g.centre[2] + float(k) * g.def->grid;
    d->vars.matrices[ape::HashName("localMatrix")] = m;
}

void Job::Impl::weatherCellsStart(WeatherGrid& g) {
    // (FUN_002228c8: the grid about the camera's eye, the VFx director spawned in each cell with This = the character)
    const world::Mat4& cam = w().Camera().world;
    for (int a = 0; a < 3; ++a) g.centre[a] = cam.m[12 + a];
    const std::map<uint32_t, int> bindings{{ape::HashName("This"), player}};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            for (int k = 0; k < 3; ++k) {
                ape::Director* d = level->Directors().Start(g.def->director, "start", nullptr, &bindings, nullptr, ape::Director_OwnEffectsFlag);
                if (d) weatherCellPlace(d, g, i - 1, j - 1, k - 1);
                g.cells[i][j][k] = d;
            }
    app.Trace("weather %s: %s grid at %.1f %.1f %.1f", g.trigger.c_str(), g.def->director.c_str(), g.centre[0], g.centre[1], g.centre[2]);
}

void Job::Impl::weatherCellsEnd(WeatherGrid& g) {
    // (FUN_00223a7c / FUN_00223890: each cell "end" (its emitters' rate 0), hidden (flag 0x200) and let go)
    for (auto& plane : g.cells)
        for (auto& row : plane)
            for (ape::Director*& d : row) {
                if (directorAlive(d)) {
                    d->ChangeState("end");
                    d->ended = true;
                }
                d = nullptr;
            }
}

void Job::Impl::weatherUpdate() {
    if (weather.empty()) return;
    WeatherGrid& g = weather.back();
    if (!g.cells[1][1][1]) return;   // (no director of that name)
    const world::Mat4& cam = w().Camera().world;
    const float eye[3] = {cam.m[12], cam.m[13], cam.m[14]};
    const float G = g.def->grid;
    // (0x222b0c: 0.5 and 3.0 cells: the half-cell shift box and the re-centre box about the grid's centre)
    bool far = false;
    int step[3]{};
    for (int a = 0; a < 3; ++a) {
        const float d = eye[a] - g.centre[a];
        if (std::fabs(d) > 3.0f * G) far = true;
        if (std::fabs(d) > 0.5f * G) step[a] = d > 0 ? 1 : -1;
    }
    if (far) {
        for (int a = 0; a < 3; ++a) g.centre[a] = eye[a];
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j)
                for (int k = 0; k < 3; ++k)
                    if (ape::Director* d = g.cells[i][j][k]; directorAlive(d)) {
                        weatherCellPlace(d, g, i - 1, j - 1, k - 1);
                        d->ChangeState("move");
                    }
        return;
    }
    if (!step[0] && !step[1] && !step[2]) return;
    // the centre moves a cell; the cells that stay keep their place in the new grid, the others are re-placed ahead
    for (int a = 0; a < 3; ++a) g.centre[a] += float(step[a]) * G;
    ape::Director* next[3][3][3]{};
    std::vector<ape::Director*> spare;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            for (int k = 0; k < 3; ++k) {
                const int ni = i - step[0], nj = j - step[1], nk = k - step[2];
                if (ni >= 0 && ni < 3 && nj >= 0 && nj < 3 && nk >= 0 && nk < 3) next[ni][nj][nk] = g.cells[i][j][k];
                else spare.push_back(g.cells[i][j][k]);
            }
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            for (int k = 0; k < 3; ++k)
                if (!next[i][j][k] && !spare.empty()) {
                    ape::Director* d = spare.back();
                    spare.pop_back();
                    next[i][j][k] = d;
                    if (directorAlive(d)) {
                        weatherCellPlace(d, g, i - 1, j - 1, k - 1);
                        d->ChangeState("move");
                    }
                }
    std::memcpy(g.cells, next, sizeof next);
}

void Job::Impl::triggerEnter(const std::string& name) {
    const uint32_t h = ape::HashName(name);
    if (const TriggerWeather* tw = weatherTrigger(name)) {
        for (const WeatherGrid& g : weather)
            if (g.trigger == name) return;
        if (!weather.empty()) weatherCellsEnd(weather.back());
        weather.push_back({tw, name});
        weatherCellsStart(weather.back());
        return;
    }
    for (const TriggerFx& fx : triggerFx) {
        if (name.compare(0, fx.prefix.size(), fx.prefix) != 0) continue;
        const int n = ++triggerEnters[h];
        if (fx.once && n > 1) return;
        const ape::XmbNode def = level->Directors().Def(fx.script);
        if (!def) return;
        auto has = [&](const char* state) {
            for (ape::XmbNode st = def.FirstChild("state"); st; st = st.NextSibling("state"))
                if (ape::HashName(attr(st, "Name")) == ape::HashName(state)) return true;
            return false;
        };
        const char* state = n == 1 && has("onFirstEnter") ? "onFirstEnter" : has("OnEnter") ? "OnEnter" : nullptr;
        if (!state && has("start")) state = "start";
        if (!state) return;
        if (ape::Director* d = level->Directors().Start(fx.script, state)) {
            d->oneShot = !has("onExit");
            // (only a script with an onExit waits for the exit; a one-shot one is retired when it finishes)
            if (!d->oneShot) triggerRun[h] = d, triggerScript[h] = fx.script;
            app.Trace("trigger script %s %s (%s)", fx.script.c_str(), state, name.c_str());
        }
        return;
    }
}

void Job::Impl::triggerExit(const std::string& name) {
    const uint32_t h = ape::HashName(name);
    for (size_t i = 0; i < weather.size(); ++i)
        if (weather[i].trigger == name) {
            const bool running = i + 1 == weather.size();
            weatherCellsEnd(weather[i]);
            weather.erase(weather.begin() + long(i));
            if (running && !weather.empty()) weatherCellsStart(weather.back());
            app.Trace("weather %s: left", name.c_str());
            return;
        }
    const auto it = triggerRun.find(h);
    if (it == triggerRun.end()) return;
    ape::Director* d = it->second;
    triggerRun.erase(it);
    // (a one-shot trigger script is retired when it finishes: its address may belong to another director by now --
    // El Jefe's lifetime got this "onExit" and ended; only the trigger's own script, still running)
    const std::string script = triggerScript[ape::HashName(name)];
    triggerScript.erase(ape::HashName(name));
    for (ape::Director* x : level->Directors().All())
        if (x == d && !d->ended && d->name == script) {
            d->ChangeState("onExit");
            d->oneShot = true;
            app.Trace("trigger script %s onExit (%s)", d->name.c_str(), name.c_str());
            return;
        }
}

// a definition's Critter AI component (<components><component Name> naming a top-level component with Type="Critter",
// its h_3a034393 the setting: FUN_000179c0 for 0x685b0be7) -> its CritterSetting (the level's SettingFiles)
ape::XmbNode Job::Impl::critterSetting(const std::string& def) {
    const world::EntityDef* d = w().Def(def);
    if (!d || !d->node) return {};
    static const uint32_t kComponents = ape::HashName("components"), kComponent = ape::HashName("component");
    for (ape::XmbNode cs = d->node.FirstChild(kComponents); cs; cs = cs.NextSibling(kComponents))
        for (ape::XmbNode c = cs.FirstChild(kComponent); c; c = c.NextSibling(kComponent)) {
            const uint32_t name = ape::HashName(attr(c, "Name"));
            for (const ape::XmblDocument* doc : level->EntityDocs()) {
                const ape::XmbNode ents = doc->FindRoot("ENTITIES");
                for (ape::XmbNode top = ents ? ents.FirstChild(kComponents) : ape::XmbNode(); top; top = top.NextSibling(kComponents))
                    for (ape::XmbNode a = top.FirstChild(); a; a = a.NextSibling()) {
                        if (ape::HashName(attr(a, "Name")) != name || attr(a, "Type") != "Critter") continue;
                        const char* sn = a.GetString(0x3a034393u);
                        const uint32_t setting = ape::HashName(sn ? sn : "");
                        for (const auto& g : gameplayDocs)
                            for (auto root = g->Root(0); root; root = root.NextSibling())
                                for (auto e = root.FirstChild("CritterSetting"); e; e = e.NextSibling("CritterSetting"))
                                    if (ape::HashName(attr(e, "Name")) == setting) return e;
                        return {};
                    }
            }
        }
    return {};
}

// the Paris chase (the end IGC's ChaseQTE: <h_6dbc265f h_14929f25="Van_Honk" h_2ec28132="1" h_bcdd3c19="0"/>).
// FUN_000a3518 parses the honk director, the turn flag and the bump flag; FUN_000a3608 starts the task; FUN_004360ec
// makes its van phantom (Goal.ParisChase.VanColsize) and joins the listener group QTEParisChase; FUN_00436604 pairs each
// driven entity with its hidden authored copy (TimeMachine1 / 2, SlyIGC1 / 2, MurrayIGC1 / 2 by their hashes).
void Job::Impl::startChase(const ape::XmbNode& a) {
    static constexpr uint32_t ids[3][2] = {{0x8fa762b7u, 0x8fa762b8u}, {0xad5df30cu, 0xad5df30du}, {0x60a2aa0cu, 0x60a2aa0du}};
    chase = {};
    for (size_t i = 0; i < chase.pairs.size(); ++i)
        for (const auto& e : w().Entities())
            if (ape::HashName(e->name) == ids[i][0]) chase.pairs[i].actor = e->id;
            else if (ape::HashName(e->name) == ids[i][1]) chase.pairs[i].reference = e->id;
    chase.honk = attr(a, 0x14929f25u);
    a.GetBool(0x2ec28132u, &chase.turn, false);
    a.GetBool(0xbcdd3c19u, &chase.bump, false);
    chase.active = true;
    app.Trace("chase: start (honk %s, turn %d, bump %d)", chase.honk.c_str(), int(chase.turn), int(chase.bump));
}

// FUN_00436eb8, each frame after the directors:
//  - the steering: both sticks' x summed (clamped to 1) while the input is on: the deviation moves at
//    Goal.ParisChase.DeviationSpeed against the stick, clamped to MaxVanDeviation; held at neutral; with the input off it
//    goes back to 0 at twice the speed
//  - the camera's roll (+0x38): DeviationScale * deviation / max + DeviationRateScale * step / (speed * dt) -
//    InputScale * stick (while the input is on), reached at MaxRollRate a second
//  - each driven entity at its authored copy's transform moved by (copy's z axis x world up) * deviation
//  - Sly's TurnL / TurnR clip when the steering starts or changes its side (the turn flag)
//  - a face button's press starts the honk director in its state (triangle, square, circle, cross), one at a time
//  - FUN_00436ab0: the van's phantom swept from its last position; its hits play the shake and the rumble
//    (CamShakeDuration's cooldown) without the bump flag, else every rider's Bump clip
//  - done once the input is off and the van is back on its path
void Job::Impl::updateChase(float dt, const ape::PadState& pad) {
    if (!chase.active || dt <= 0) return;
    for (auto& p : chase.pairs)
        if (!w().Get(p.actor) || !w().Get(p.reference)) p.actor = p.reference = -1;
    const Tuning& t = app.GameTuning();
    auto axis = [](uint8_t v) {
        const float f = (float(v) - 128.0f) / 127.0f;
        return std::fabs(f) < 0.15f ? 0.0f : std::clamp(f, -1.0f, 1.0f);
    };
    const float stick = std::clamp(axis(pad.lx) + axis(pad.rx), -1.0f, 1.0f);
    if (chase.input && !chase.honk.empty() && level->Directors().Def(chase.honk)) {
        const auto all = level->Directors().All();
        const bool honking = std::any_of(all.begin(), all.end(), [&](const ape::Director* d) { return d->name == chase.honk && !d->ended; });
        const char* state = (pad.pressed & ape::Pad_Triangle) ? "triangle" : (pad.pressed & ape::Pad_Square) ? "square"
                          : (pad.pressed & ape::Pad_Circle) ? "circle" : (pad.pressed & ape::Pad_Cross) ? "cross" : nullptr;
        if (state && !honking) level->Directors().Start(chase.honk, state, nullptr, nullptr, nullptr, ape::Director_OneShotFlag);
    }
    // (FUN_004360ec's registered defaults: the tuning file has no MaxVanDeviation / DeviationSpeed / VanColsize)
    const float limit = t.Float("Goal.ParisChase.MaxVanDeviation", 2.0f);
    const float rate = t.Float("Goal.ParisChase.DeviationSpeed", 8.0f) * dt;
    float delta = -rate * stick;
    if (!chase.input) {
        delta = 0;
        if (chase.deviation != 0) {
            delta = chase.deviation > 0 ? -2 * rate : 2 * rate;
            if (std::fabs(chase.deviation) < std::fabs(delta)) delta = -chase.deviation;
        }
    }
    const float next = std::clamp(chase.deviation + delta, -limit, limit);
    const float step = next - chase.deviation;
    chase.deviation = next;
    const float target = t.Float("Goal.ParisChase.CameraRoll.DeviationScale", 1.5f) * next / limit +
                         t.Float("Goal.ParisChase.CameraRoll.DeviationRateScale", 15.0f) * step / rate -
                         t.Float("Goal.ParisChase.CameraRoll.InputScale", 1.5f) * stick * (chase.input ? 1.0f : 0.0f);
    const float maxRoll = t.Float("Goal.ParisChase.CameraRoll.MaxRollRate", 20.0f) * dt;
    chase.roll += std::clamp(target - chase.roll, -maxRoll, maxRoll);
    for (size_t i = 0; i < chase.pairs.size(); ++i) {
        world::Entity* actor = w().Get(chase.pairs[i].actor);
        const world::Entity* reference = w().Get(chase.pairs[i].reference);
        if (!actor || !reference) continue;
        world::Mat4 m = reference->world;
        // the copy's side axis (FUN_00436eb8: its z row crossed with the world's up vector DAT_01164b90, a runtime
        // value): a positive deviation (the stick to the left, the TurnL clip) moves the van to its left, as checked
        // in run/ch2 (with the opposite cross product the van went right on a left stick)
        const float side[3]{m.at(2, 2), 0.0f, -m.at(0, 2)};
        for (int k = 0; k < 3; ++k) m.at(k, 3) += side[k] * next;
        w().SetTransform(*actor, m);
        if (i == 0) {
            std::copy(chase.position, chase.position + 3, chase.previous);
            for (int k = 0; k < 3; ++k) chase.position[k] = m.at(k, 3);
            if (!chase.havePosition) std::copy(chase.position, chase.position + 3, chase.previous), chase.havePosition = true;
        }
        if (i == 1 && step != 0 && chase.turn &&
            (chase.step == 0 || (chase.step > 0) != (step > 0))) {
            const std::string clip = std::string("IGC_Prologue_") + chase.pairs[i].name + (step > 0 ? "_TurnL" : "_TurnR");
            w().PlayAnim(*actor, clip, 1, 0, world::EndState::Authored, false);
            app.Trace("chase: %s", clip.c_str());
        }
    }
    chase.step = step;
    if (app.Frame() % 30 == 0)
        app.Trace("chase: deviation %.3f roll %.3f van %.2f %.2f %.2f", next, chase.roll, chase.position[0], chase.position[1], chase.position[2]);
    if (step == 0 && next == 0 && chase.ended && !chase.input) {
        app.Trace("chase: done");
        chase = {};
        return;
    }
    // the camera's roll about its view axis
    const float r = chase.roll * 3.14159265f / 180.0f;
    world::Mat4 roll;
    roll.at(0, 0) = roll.at(1, 1) = std::cos(r);
    roll.at(1, 0) = std::sin(r), roll.at(0, 1) = -std::sin(r);
    w().Camera().world = w().Camera().world * roll;
    // FUN_00436ab0: the phantom swept from the van's last position (its all-hits collector)
    chase.cooldown -= dt;
    Player::HitVolume v;
    v.shape = AttackDef::Capsule;
    v.radius = t.Float("Goal.ParisChase.VanColsize", 3.5f);
    for (int k = 0; k < 3; ++k) v.a[k] = chase.previous[k], v.b[k] = chase.position[k], v.centre[k] = (v.a[k] + v.b[k]) * 0.5f;
    if (actors.VanHit(v) == 0) return;
    if (!chase.bump) {
        if (chase.cooldown <= 0) {
            const float duration = t.Float("Goal.ParisChase.CameraShake.CamShakeDuration", 1.1f);
            chase.cooldown = duration;
            // FUN_002f2140 with the record FUN_00436eb8 fills from Goal.ParisChase.CameraShake.* (CamShake
            // Duration / Magnitude / RampUpStartMagnitude / FOModeHash / FOStartTime / Pitch / Yaw / Roll / the
            // frequencies; no radius): the tuning file's 1.1 s, 4.0, linear, pitch + roll at 4 / 2.5 Hz
            camshake::Shake s;
            s.duration = duration;
            s.magnitude = t.Float("Goal.ParisChase.CameraShake.CamShakeMagnitude", 1.0f);
            s.startMagnitude = t.Float("Goal.ParisChase.CameraShake.CamShakeRampUpStartMagnitude", 0.0f);
            const std::string mode = t.String("Goal.ParisChase.CameraShake.CamShakeFOModeHash", "linear");
            s.falloff = ape::HashName(mode);
            s.falloffStart = t.Float("Goal.ParisChase.CameraShake.CamShakeFOStartTime", 0.0f);
            s.axes[0] = t.Float("Goal.ParisChase.CameraShake.CamShakePitch", 1.0f);
            s.axes[1] = t.Float("Goal.ParisChase.CameraShake.CamShakeYaw", 0.0f);
            s.axes[2] = t.Float("Goal.ParisChase.CameraShake.CamShakeRoll", 1.0f);
            s.frequency[0] = t.Float("Goal.ParisChase.CameraShake.CamShakePitchFrequency", 4.0f);
            s.frequency[1] = t.Float("Goal.ParisChase.CameraShake.CamShakeYawFrequency", 6.5f);
            s.frequency[2] = t.Float("Goal.ParisChase.CameraShake.CamShakeRollFrequency", 2.5f);
            camshake::Add(s);
            app.Trace("camera shake: chase van hit (%.2f s, magnitude %.2f)", s.duration, s.magnitude);
            rumble::Request(0, 1.0f, duration);   // FUN_004644a8(1.0, CamShakeDuration)
        }
    } else {
        for (const auto& p : chase.pairs)
            if (world::Entity* e = w().Get(p.actor))
                w().PlayAnim(*e, std::string("IGC_Prologue_") + p.name + "_Bump", 1, 0, world::EndState::Authored, false);
    }
}

// The freeze screen (the director's h_661993c7: its vf0c posts the message 0xb211c0 -> FUN_00489348, GameApp's level
// state 8; its frame FUN_0048a6d0). Measured in RPCS3 (build/ref/fz1, fz2 of the intro's SlyTitle):
//  - the HUD named by FreezeScreenType comes in with its intro clip, "message" in its texts 0 and 1 (3DText_MsgPre /
//    _MsgPost: FUN_003690f0 slots 0 / 1, the two copies that slide past each other), message2 in 2 and 3;
//  - the state lasts while that HUD is in its intro (FUN_0048a6d0: hud +0xa0 >> 1 == 1; SlyTitle 4.07 s, the clip's
//    length), then GameApp is back in state 2 (FUN_00466698) and the director's wait ends;
//  - the level update's world / entity passes run only in state 2 (FUN_00491730: FUN_0048fce0, FUN_002e4040), so the
//    world holds; the action's <FreezeEntity> entities (at most 6, GameApp +0x128444) go to the HUD (FUN_00370ae4 ->
//    FUN_004a6d78), which keeps them running and draws them in its pass, over the title's wipes (Sly turns to the
//    camera through the card); the camera and the directors keep running (the camera's clip and FOV continue
//    through the state change, fz2);
//  - Audio.FreezeScreenMixState ("JobComplete") at Audio.FreezeScreenCrossfadeDuration (0.25) while it lasts (the
//    tuning pair before Game.MonetaryCollect.*, FUN_0044c45c / FUN_0044d5dc, FUN_0044d634 at the end).
void Job::Impl::startFreeze(const ape::XmbNode& a, const ape::Director* d) {
    if (freeze.active) return;   // (FUN_00489348: not while one is up, GameApp +0x128474 bit 30)
    std::string type = attr(a, "FreezeScreenType"), msg = attr(a, "message"), msg2 = attr(a, "message2");
    // (P1) Common_Collect_Item names its variables instead: h_ab5bfa6a the type's, MessageVar the message's
    if (d) {
        auto var = [&](const char* name) -> std::string {
            if (!name || !*name) return {};
            const auto it = d->vars.strings.find(ape::HashName(name));
            return it == d->vars.strings.end() ? std::string() : it->second;
        };
        if (type.empty()) type = var(a.GetString(0xab5bfa6au));
        if (msg.empty()) msg = var(a.GetString("MessageVar"));
    }
    ape::Hud* h = type.empty() ? nullptr : ape::Hud_Find(type);
    app.Trace("freeze screen %s %s%s", type.c_str(), msg.c_str(), h ? "" : " (no HUD)");
    if (!h) return;
    freeze = {};
    for (ape::XmbNode c = a.FirstChild("FreezeEntity"); c && freeze.entities.size() < 6; c = c.NextSibling("FreezeEntity")) {
        // The freeze action resolves sequence bindings the same way as its
        // animation and attachment actions (FUN_00370ae4).
        const std::string name = attr(c, "Name");
        const int bound = d ? d->Object(name) : -1;
        world::Entity* entity = bound >= 0 ? w().Get(bound) : w().Find(name);
        if (!entity) continue;
        freeze.entities.push_back(entity->id);
        entity->hudPass = entity->hudSceneLit = true;
    }
    for (size_t i = 0; i < h->texts.size() && i < 4; ++i) {
        ape::HudText& t = h->texts[i];
        const std::string& m = i < 2 ? msg : msg2;
        if (m.empty() || !t.frame || t.text2D.empty()) continue;
        if (gui::Widget* label = t.frame->Find(t.text2D)) label->SetString(m);
    }
    ape::Hud_Show(type);
    // (FUN_003690f0's last argument, hud +0xd0 bit 31: the action's h_1d373feb, default 0 -- the JobComplete cards
    // stay on their last frame after the freeze until the level's fade; the title cards and the ending's TitleMenu
    // end themselves, hud3d.cpp idleOnce)
    bool persist = false;
    a.GetBool(0x1d373febu, &persist, false);
    world::Hud3D_SetPersist(type, persist);
    world::Hud3D_ClipTime(type, &freeze.duration);
    freeze.active = true;
    freeze.hud = type;
    w().SetFreeze(freeze.entities);
    freeze.mixState = app.GameTuning().String("Audio.FreezeScreenMixState");
    if (!freeze.mixState.empty())
        audio::ActivateMixState(freeze.mixState, true, app.GameTuning().Float("Audio.FreezeScreenCrossfadeDuration", 0.25f));
    app.Trace("freeze screen %s: %zu entities, intro %.2f s", type.c_str(), freeze.entities.size(), freeze.duration);
}

void Job::Impl::updateFreeze(float dt) {
    freeze.time += dt;
    // (wider than 16:9: a title card's wipes stretched across so the held scene does not show at the sides -- the
    // original has 16:9 only; as the Hackpack's freeze screen, game/freezescreen.cpp. Not a HUD that stays up after
    // the freeze with its idle clip -- the ending's TitleMenu logo over the running scene, it keeps its 16:9
    // shape, centred, as the rest of the HUD)
    const bool stays = world::Hud3D_HasIdle(freeze.hud);
    world::Hud3D_SetWidthScale(freeze.hud, stays ? 1.0f : std::max(1.0f, world::Hud3D_Aspect() / (16.0f / 9.0f)));
    if (world::Hud3D_Phase(freeze.hud) == 1) return;   // (its intro still plays)
    // FUN_0048a6d0 ends the state when the HUD leaves its intro (hud +0xa0 >> 1 != 1) and does not hide it: the HUD
    // goes on by its own clips (its kind's update FUN_003704e8, hud3d.cpp idleOnce): the title cards (SlyTitle ...: an
    // intro clip only) are gone the frame after (fz2: hud +0xa0 0); the ending's TitleMenu plays TitleMenu_Idle once
    // (6.67 s) and then TitleMenu_Outro (1.33 s: the logo comes towards the camera) before the movie (RPCS3
    // title1); a JobComplete card with h_1d373feb stays on its last frame.
    freeze.active = false;
    w().ClearFreeze();
    for (const int id : freeze.entities)
        if (world::Entity* e = w().Get(id)) e->hudPass = e->hudSceneLit = false;
    if (!freeze.mixState.empty())
        audio::ActivateMixState(freeze.mixState, false, app.GameTuning().Float("Audio.FreezeScreenCrossfadeDuration", 0.25f));
    app.Trace("freeze screen %s over (%.2f s)", freeze.hud.c_str(), freeze.time);
}

void Job::Impl::showJobFail() {
    std::string text = jobFail.msg;
    if (text.size() > 1 && text[0] == '$')
        if (const char* t = app.Strings().Find(ape::HashName(text.substr(1)))) text = t;
    jobFail.active = true;
    jobFail.time = 0;
    jobFail.fxTarget = 1;
    // (the message's label is the text frame itself: InGame.3DElements.JobFail.3DText_Msg)
    if (gui::Widget* label = gui::Gui_Find("InGame.3DElements.JobFail.3DText_Msg")) label->SetString(text);
    // (the game's HUD goes while the screen is up: RPCS3 street / ja6 show only the fail menu)
    // (every HUD up: the character's, coins, ticker, the trigger prompts)
    std::vector<std::string> up;
    for (const auto& [name, hud] : ape::Hud_All())
        if (hud->shown && name != "JobFailScreen") up.push_back(name);
    for (const std::string& hud : up) ape::Hud_Hide(hud);
    if (ape::Hud_Find("JobFailScreen")) ape::Hud_Show("JobFailScreen", text);
    app.Trace("job failed screen: %s", text.c_str());
}

void Job::Impl::retryJobFail() {
    // the original's Try Again (FUN_0036f438): Cross -> the DeathWipe's intro over the held screen, covered ->
    // FUN_0048972c: GameApp state 6, the level reset at the failed goal (the guards, spawners, props, the player's
    // health, the goals) -> the wipe's outro. In place (below) only when the level cannot be reloaded.
    app.PlaySound(".Confirm");
    if (app.RequestCheckpointRetry()) return;
    jobFail.active = false;
    jobFail.fxTarget = 0;
    if (ape::Hud_Find("JobFailScreen")) ape::Hud_Hide("JobFailScreen");
    toCheckpoint();
    sly.Refill();
    lights.Reset();
    sentries.Reset();
    loadLasers();   // (the original reloads the level, its lasers from their start)
    // (the HUD back: the character's, the coins)
    hudPlayer.clear();
    hudCoins = -1;
    showHud(goalText);
    goals.RequestTicker();   // (the reloaded goal's ticker, updateTicker)
    app.Trace("job failed: try again from %s", checkpoint.c_str());
}

// Game.JobFailScreen's blur and desaturation (DesatColor #7eadfcff, BlurIntensity, BlurDepth), in and out over
// BlurOutroDuration
void Job::Impl::updateJobFailFx(float dt) {
    if (jobFail.fx == jobFail.fxTarget && jobFail.fx == 0) return;
    const float duration = std::max(0.01f, app.GameTuning().Float("Game.JobFailScreen.BlurOutroDuration", 0.2f));
    jobFail.fx = jobFail.fxTarget > jobFail.fx ? std::min(jobFail.fxTarget, jobFail.fx + dt / duration)
                                               : std::max(jobFail.fxTarget, jobFail.fx - dt / duration);
    agl::ScreenFx fx;
    if (jobFail.fx > 0) {
        fx.blur = std::clamp(jobFail.fx * app.GameTuning().Float("Game.JobFailScreen.BlurIntensity", 0.9f), 0.0f, 1.0f);
        fx.blurPasses = std::clamp(int(app.GameTuning().Float("Game.JobFailScreen.BlurDepth", 1)), 1, 5);
        const float tint[3] = {0x7e / 255.0f, 0xad / 255.0f, 0xfc / 255.0f};
        fx.desatOn = true;
        fx.desat = jobFail.fx;
        for (int c = 0; c < 3; ++c) fx.tint[c] = 1 + (tint[c] - 1) * jobFail.fx;
    }
    agl::SetScreenFx(fx);
}

// the message box's pause (FUN_00470770 type 3): Game.PauseScreen's blur and desaturation (DesatColor #7eadfcff), in
// and out over its BlurOutroDuration (RPCS3 fz2 / hud1: the autosave warning over the blurred, blue-grey street)
void Job::Impl::updateBoxFx(float dt) {
    const float target = messageBox ? 1.0f : 0.0f;
    if (boxFx == target && boxFx == 0) return;
    const float duration = std::max(0.01f, app.TuneFloat("Game.PauseScreen.BlurOutroDuration"));
    boxFx = target > boxFx ? std::min(target, boxFx + dt / duration) : std::max(target, boxFx - dt / duration);
    agl::ScreenFx fx;
    if (boxFx > 0) {
        fx.blur = std::clamp(boxFx * app.TuneFloat("Game.PauseScreen.BlurIntensity"), 0.0f, 1.0f);
        fx.blurPasses = std::clamp(int(app.TuneFloat("Game.PauseScreen.BlurDepth")), 1, 5);
        const float tint[3] = {0x7e / 255.0f, 0xad / 255.0f, 0xfc / 255.0f};
        fx.desatOn = true;
        fx.desat = boxFx;
        for (int c = 0; c < 3; ++c) fx.tint[c] = 1 + (tint[c] - 1) * boxFx;
    }
    agl::SetScreenFx(fx);
}

void Job::Impl::loadCamTriggers() {
    triggerCam.clear();
    for (const ape::XmblDocument* doc : level->EntityDocs()) {
        const ape::XmbNode ents = doc->FindRoot("ENTITIES");
        // (FUN_00217470: BehaviorType h_86df6221 "default" -> its DefaultParams h_243972e7; each attribute found sets
        // its bit in the block's mask +0xdc; TargetYMinSoft, in the data, is not among the ones it reads)
        for (ape::XmbNode defs = ents ? ents.FirstChild("Defs") : ape::XmbNode(); defs; defs = defs.NextSibling("Defs"))
            for (ape::XmbNode t = defs.FirstChild(0xfdc69c0fu); t; t = t.NextSibling(0xfdc69c0fu)) {
                const ape::XmbNode dp = t.FirstChild(0x243972e7u);
                if (attr(t, "BehaviorType") != "default" || !dp) continue;
                Impl::TriggerCamBehavior c{attr(t, "objPrefix"), {}};
                using O = FollowCamera::Override;
                FollowCamera::Override& o = c.params;
                // (XmbNode::Get* return 0 when the attribute is there: FUN_004f9ba0's)
                auto f = [&](const char* name, uint32_t bit, float& v) { if (dp.GetFloat(ape::HashName(name), &v, v) == 0) o.mask |= bit; };
                f("Interp", O::Interp, o.interp);
                f("FOV", O::Fov, o.fov);
                if (dp.GetVec3(ape::HashName("PosAdjust"), o.posAdjust, o.posAdjust) == 0) o.mask |= O::PosAdjust;
                f("GimbalRadius", O::GimbalRadius, o.gimbalRadius);
                f("AngleHome", O::AngleHome, o.angleHome);
                f("AngleMin", O::AngleMin, o.angleMin);
                f("AngleMax", O::AngleMax, o.angleMax);
                f("HorzInputRotScalar", O::HorzRot, o.horzRot);
                f("LookAtXZInterp", O::LookXZ, o.lookXZ);
                f("LookAtYUpInterp", O::LookYUp, o.lookYUp);
                f("LookAtYDownInterp", O::LookYDown, o.lookYDown);
                f("VertInputRotScalar", O::VertRot, o.vertRot);
                f("ColRadius", O::ColRadius, o.colRadius);
                if (!c.prefix.empty() && o.mask) triggerCam.push_back(c);
            }
    }
    app.Trace("camera behaviour triggers: %zu", triggerCam.size());
}

void Job::Impl::loadDeathTriggers() {
    triggerDeath.clear();
    for (const ape::XmblDocument* doc : level->EntityDocs()) {
        const auto entities = doc->FindRoot("ENTITIES");
        for (auto defs = entities.FirstChild("Defs"); defs; defs = defs.NextSibling("Defs")) {
            for (auto node = defs.FirstChild("TriggerDeath"); node; node = node.NextSibling("TriggerDeath")) {
                TriggerDeath trigger;
                trigger.shape = attr(node, "objPrefix");
                trigger.prefix = !trigger.shape.empty();
                if (!trigger.prefix) trigger.shape = attr(node, "Name");
                if (trigger.shape.empty()) continue;
                trigger.type = ape::HashName(attr(node, "DeathType"));
                node.GetFloat(ape::HashName("DamageAmount"), &trigger.damage, 0.0f);
                node.GetBool(ape::HashName("ForceRewind"), &trigger.forceRewind, false);
                node.GetBool(ape::HashName("ForceDeath"), &trigger.forceDeath, false);
                bool enabled = true;
                node.GetBool(ape::HashName("StartEnabled"), &enabled, true);
                if (!enabled) {
                    if (trigger.prefix) {
                        for (const std::string& name : sly.TriggerNames(trigger.shape))
                            triggersOff.insert(ape::HashName(name));
                    } else {
                        triggersOff.insert(ape::HashName(trigger.shape));
                    }
                }
                triggerDeath.push_back(std::move(trigger));
            }
        }
    }
}

void Job::Impl::updateDamageTriggers() {
    using DamageType = Player::DamageType;
    for (const auto& e : w().Entities()) {
        if (!e || !e->def || !e->def->node || e->def->node.NameHash() != 0xbc6fa23bu) continue;
        const ape::XmbNode def = e->def->node;
        const ape::XmbNode trig = def.FirstChild(ape::HashName("Trigger"));
        if (!trig) continue;
        float amount = 0;
        def.GetFloat(ape::HashName("DamageAmount"), &amount, 0.0f);
        const float zero[3]{}, unit[3]{1, 1, 1};
        float half[3], off[3];
        trig.GetVec3(ape::HashName("HalfSize"), half, unit);
        trig.GetVec3(ape::HashName("OffsetPos"), off, zero);
        bool aabb = false;
        trig.GetBool(ape::HashName("IsAabb"), &aabb, false);
        DamageType type = DamageType::Impact;
        if (const char* r = trig.GetString("ReactType")) switch (ape::HashName(r)) {
            case ape::HashName("poison"): type = DamageType::Poison; break;
            case ape::HashName("fire"): type = DamageType::Fire; break;
            case ape::HashName("electric"): type = DamageType::Electric; break;
            case ape::HashName("ice"): type = DamageType::Ice; break;
            default: break;
        }
        if (amount <= 0) continue;
        // the box: OffsetPos in the entity's frame (IsAabb: world axes); a player's physics box (feet up to 2 x
        // Size.y, Size.x across) meeting it
        const world::Mat4& m = e->world;
        float centre[3];
        for (int r = 0; r < 3; ++r)
            centre[r] = m.at(r, 3) + (aabb ? off[r] : m.at(r, 0) * off[0] + m.at(r, 1) * off[1] + m.at(r, 2) * off[2]);
        auto test = [&](Player& p) {
            if (p.Dead() || p.Rewinding() || death.BeforeRespawn() || dbg::Invincible()) return;
            const float* pp = p.Position();
            const bphys::Vec3 size = p.HitSize();
            const float body[3]{pp[0] - centre[0], pp[1] + size.y - centre[1], pp[2] - centre[2]};
            float local[3];
            for (int k = 0; k < 3; ++k)
                local[k] = aabb ? body[k] : m.at(0, k) * body[0] + m.at(1, k) * body[1] + m.at(2, k) * body[2];
            const float reach[3]{half[0] + size.x, half[1] + size.y, half[2] + size.x};
            for (int k = 0; k < 3; ++k)
                if (std::fabs(local[k]) > reach[k]) return;
            if (p.EnvironmentDamage(amount, centre, type))
                app.Trace("damage trigger %s: %.1f type %d (health %.1f)", e->name.c_str(), amount, int(type), p.Health());
        };
        test(sly);
        for (const auto& mt : mates)
            if (mt && !mt->hidden) test(mt->p);
    }
}

void Job::Impl::updateReactFx(Player& p) {
    using DamageType = Player::DamageType;
    auto it = std::find_if(reactFx.begin(), reactFx.end(), [&](const ReactFx& r) { return r.p == &p; });
    if (it == reactFx.end()) it = reactFx.insert(reactFx.end(), ReactFx{&p});
    const DamageType now = p.ReactionFx();
    if (now == it->type) return;
    if (it->d) {
        // (FUN_00275110's exit: the script's "end" state; flag 0x200: it ends once finished, its spawns with it)
        for (ape::Director* d : level->Directors().All())
            if (d == it->d && !d->ended) d->ChangeState("end"), d->oneShot = true, d->ownSpawns = 2;
        it->d = nullptr;
    }
    it->type = now;
    if (now == DamageType::Impact) return;
    const world::Entity* e = w().Get(p.EntityId());
    if (!e || !e->def || !e->def->node) return;
    const uint32_t key = now == DamageType::Electric ? ape::HashName("Electricity") : now == DamageType::Fire ? ape::HashName("fire")
                       : now == DamageType::Poison ? ape::HashName("Poison") : ape::HashName("ice");
    // (the definition's <components><component Name="CompFX_Murray"/> names the fX node in the entity documents)
    static const uint32_t kFx = ape::HashName("fX"), kName = ape::HashName("Name");
    std::function<ape::XmbNode(ape::XmbNode, uint32_t)> find = [&](ape::XmbNode n, uint32_t name) -> ape::XmbNode {
        for (auto c = n.FirstChild(); c; c = c.NextSibling()) {
            if (c.NameHash() == kFx && c.GetString(kName) && ape::HashName(c.GetString(kName)) == name) return c;
            if (auto r = find(c, name)) return r;
        }
        return {};
    };
    ape::XmbNode comp;
    for (auto list = e->def->node.FirstChild(ape::HashName("components")); list && !comp; list = list.NextSibling(ape::HashName("components")))
        for (auto c = list.FirstChild(ape::HashName("component")); c && !comp; c = c.NextSibling(ape::HashName("component"))) {
            const char* name = c.GetString(kName);
            if (!name || !*name) continue;
            for (const ape::XmblDocument* doc : level->EntityDocs()) {
                for (auto root = doc->Root(0); root && !comp; root = root.NextSibling()) comp = find(root, ape::HashName(name));
                if (comp) break;
            }
        }
    if (comp)
        for (auto c = comp.FirstChild(key); c; c = c.NextSibling(key)) {
            const char* script = c.GetString("script");
            if (!script || !*script || !level->Directors().Def(script)) continue;
            // (DefName: FUN_00275110's entry of a typed state (2-5) swaps the render component (+0xa0, type 8) to that
            // definition (vf 0x2c) with its own bone map (FUN_0034b0f8), sets the entity flag 0x200000000
            // (FUN_00734958, DAT_00275100) and hides the type-0xf components; the exit restores +0x28. NOT ported
            //: RPCS3 ref/fx1 (the tutorial's gas rat) keeps that flag clear and the render component
            // unchanged through the poisoning, so retail does not swap there; swapping here drew Murray as the green
            // x-ray mesh. Why retail's state 4 does not swap (state not entered from the gas, or its +0x70 definition
            // unresolved) is open; see PROGRESS)
            const std::map<uint32_t, int> bindings{{ape::HashName("This"), e->id}};
            it->d = level->Directors().Start(script, "start", nullptr, &bindings, nullptr, ape::Director_OwnEffectsFlag);
            app.Trace("react fx %s: %s", e->name.c_str(), script);
            return;
        }
}

void Job::Impl::applyDeathTrigger(Player& p, const std::string& name) {
    const TriggerDeath* trigger = deathTrigger(name);
    if (!trigger || p.Dead() || p.Rewinding() || death.BeforeRespawn()) return;

    using DamageType = Player::DamageType;
    // FUN_0021c8b8 dispatches the non-water/cliff types through the damage virtual
    // with an amount of HealthMax. Water and cliff enter their own React substates.
    DamageType type = DamageType::Impact;
    switch (trigger->type) {
        case ape::HashName("Electric"): type = DamageType::Electric; break;
        case ape::HashName("Fire"): type = DamageType::Fire; break;
        case ape::HashName("Poison"): type = DamageType::Poison; break;
        case ape::HashName("Ice"): type = DamageType::Ice; break;
    }
    if (type != DamageType::Impact) {
        if (!dbg::Invincible() && p.Damage(p.HealthMax(), p.Position(), type))
            app.Trace("hazard %s: typed damage (health %.0f)", name.c_str(), p.Health());
        return;
    }

    const bool water = trigger->type == ape::HashName("Water");
    const char* tuning = water ? "Entity.Character.React.WaterDamage" : "Entity.Character.React.CliffDamage";
    const float amount = trigger->damage > 0 ? trigger->damage : app.GameTuning().Float(tuning, 20.0f);
    if (!dbg::Invincible()) p.Damage(trigger->forceDeath ? p.HealthMax() : amount, p.Position());
    if (!p.Dead())
        p.Rewind(app.GameTuning().Float("Entity.Character.React.CliffTime", 0.15f), trigger->forceRewind);
    app.Trace("fall: %s (health %.0f, force rewind %d)", name.c_str(), p.Health(), int(trigger->forceRewind));
}

void Job::Impl::updateDeath(float dt) {
    using Phase = Death::Phase;
    Death& d = death;
    if (d.phase == Phase::Idle) {
        const Player* fallen = sly.Dead() ? &sly : nullptr;
        bool restart = sly.TakeRejectedRewind();
        int entityId = player;
        forMates([&](Mate& mate) {
            restart |= mate.p.TakeRejectedRewind();
            if (!fallen && mate.p.Dead()) {
                fallen = &mate.p;
                entityId = mate.entity;
            }
        });
        if (fallen) {
            const float duration = fallen->DeathReactionDuration();
            const world::Entity* entity = w().Get(entityId);
            const world::AnimClip* clip = duration > 0 && entity ? entity->player.clip : nullptr;
            const float lead = app.GameTuning().Float("Entity.Character.React.DeathFadeTime", 4.0f);
            d.reactWait = std::max(0.0f, duration - lead);
            d.phase = Phase::React;
            app.Trace("player died (%s, %.2f s)", clip ? clip->name.c_str() : "no clip", duration);
        } else if (restart) {
            // GameApp level state 3 starts RestartWipe and restores the checkpoint at its covered state.
            d.restart = true;
            d.phase = Phase::Cover;
            ape::Hud_Show("RestartWipe", {}, 0);
            d.wipe = world::Hud3D_Phase("RestartWipe") > 0;
            app.Trace("rewind rejected: restart wipe in");
            return;
        } else {
            return;
        }
    }

    const char* wipe = d.restart ? "RestartWipe" : "DeathWipe";
    switch (d.phase) {
    case Phase::Idle:
        return;
    case Phase::React:
        if (d.time < d.reactWait) {
            d.time += dt;
            return;
        }
        for (const auto& [name, hud] : ape::Hud_All()) {
            if (!hud->shown) continue;
            const bool hasText = !hud->texts.empty() && hud->texts[0].frame;
            d.huds.emplace_back(name, hasText ? hud->texts[0].frame->string : std::string());
        }
        for (const auto& [name, msg] : d.huds) ape::Hud_Hide(name);
        d.phase = Phase::Desaturate;
        d.time = 0;
        app.Trace("death: desaturate");
        return;
    case Phase::Desaturate: {
        d.time += dt;
        agl::ScreenFx fx;
        fx.desatOn = true;
        fx.desat = std::min(1.0f, d.time / world::kDeathDesaturationTime);
        agl::SetScreenFx(fx);
        if (d.time < world::kDeathDesaturationTime) return;
        ape::Hud_Show("DeathWipe", {}, 0);
        d.wipe = world::Hud3D_Phase("DeathWipe") > 0;
        if (d.wipe) deathWipeStats(true);
        d.fadeDuration = app.GameTuning().Float("Game.LevelFadeTime", 2.0f);
        d.phase = Phase::Cover;
        d.time = 0;
        app.Trace("death: %s in", d.wipe ? "wipe" : "fade");
        return;
    }
    case Phase::Cover:
        if (d.wipe ? world::Hud3D_Phase(wipe) != 3 : d.time < d.fadeDuration) {
            d.time += dt;
            return;
        }
        agl::SetScreenFx({});
        app.Trace(d.restart ? "restart: back to %s" : "player died: back to %s", checkpoint.c_str());
        toCheckpoint();
        if (!d.restart) sly.Refill();
        sentries.Reset();   // (the original reloads the level, its SentryLights from their start: RPCS3 spot1)
        loadLasers();
        trail.clear();
        forMates([&](Mate& m) { placeMate(m, !d.restart); });
        if (!d.restart && eljefe.Active()) eljefe.Start(eljefe.Entity(), goals.CurrentName());
        if (d.wipe) ape::Hud_Hide(wipe);
        for (const auto& [name, msg] : d.huds) ape::Hud_Show(name, msg);
        d.phase = Phase::Reveal;
        d.time = 0;
        if (d.restart) app.Trace("restart wipe out");
        else app.Trace("death: %s out", d.wipe ? "wipe" : "fade");
        return;
    case Phase::Reveal:
        d.time += dt;
        if (d.wipe ? world::Hud3D_Phase(wipe) > 0 : d.time < d.fadeDuration) return;
        if (d.wipe && !d.restart) deathWipeStats(false);
        d = {};
        return;
    }
}

// the death's wipe is the data's own DeathWipe HUD (STATIC_DeathWipe as the LevelWipe, without its text
// objects; RPCS3 death10: its bars and Sly mask, no stats). That HUD sets h_2ec1584c, with which the engine hides the
// wipe's stat handles as it shows (the Hackpack's C8e0e08::vf1c -> FUN_0027dc48: game/levelwipe.cpp restartHandles).
// The handles are the ones Sly 4's wipe class looks up by name hash in its constructor (vtable 0xb1f840,
// FUN_0035a5b0: STATIC_DWHintHandle, Bottle, Treasure, Safe, Mask, Trophy)
void Job::Impl::deathWipeStats(bool hide) { WipeStatsHidden("DeathWipe", hide); }

// the radar component's compass (game/compass.h): set up for the player's definition, the active goal's
// waypoints (Goals::Waypoints: the ShowMarker entities; a trigger by its centre), L3
void Job::Impl::updateCompass(float dt, bool active, bool l3) {
    world::Entity* pe = w().Get(player);
    if (!pe) return;
    if (compassFor != player) {
        const Tuning& t = app.GameTuning();
        const std::array<float, 3> mo = t.Has("Entity.Marker.Offset") ? t.Vec3("Entity.Marker.Offset") : std::array<float, 3>{0, 0.5f, 0};
        compass.Setup(*level, *pe, pe->def ? pe->def->name : std::string(), t.Float("EntityComp.Radar.DefaultActiveDuration", 8.0f),
                      t.Float("EntityComp.Radar.DefaultRefreshDuration", 8.0f), t.Float("EntityComp.Radar.MaxCompassArrowRotSpeed", 360.0f),
                      {mo[0], mo[1], mo[2]});
        compassFor = player;
    }
    if (!compass.Ready()) return;
    std::vector<Compass::Target> targets;
    if (active)
        for (const world::Goals::WaypointEntry& we : goals.WaypointEntries()) {
            Compass::Target t;
            t.name = we.name;
            // the place: a trigger's centre, an entity's (a teleporter's) or a point's matrix
            world::Mat4 m = world::Translate({0, 0, 0});
            float at[3];
            bool placed = false;
            if (sly.TriggerCentre(we.name, at)) m = world::Translate({at[0], at[1], at[2]}), placed = true;
            else if (const world::Entity* e = w().Find(we.name)) m = e->world, placed = true;
            else placed = w().PointWorld(we.name, &m);
            if (!placed) continue;
            t.pos = {m.at(0, 3), m.at(1, 3), m.at(2, 3)};
            // (FUN_0029dfc0 -> FUN_0029d8b0: the marker at the matrix x the entry's offset; the record's kind picks the
            // radar's MarkerType entry, its MarkerDef replaces it: world::Goals::WaypointEntry)
            const float* off = we.offset;
            for (int r = 0; r < 3; ++r)
                t.markerPos[size_t(r)] = m.at(r, 0) * off[0] + m.at(r, 1) * off[1] + m.at(r, 2) * off[2] + m.at(r, 3);
            t.markerKind = we.kind;
            t.markerDef = we.markerDef;
            t.hideMarker = we.hideMarker;
            targets.push_back(t);
        }
    // FUN_0029e958: in a hub (its registry entry's +0x15c4 bit 27; the port: free roam, where the hub's
    // Spawn_SafeHouse is, the instance the radar's constructor FUN_0025aae0 keeps at +0x914) with no job running, or while
    // the player carries a treasure home (+0x922 bit 1, the heist), the Safehouse record: Game.Color.Safehouse, the
    // marker Entity.Marker.SafehouseDef at Spawn_SafeHouse with its "Hideout" label (flag bit 29: InGame.HideoutMarker's
    // HideoutName copy, $STR_INTERACT_SAFEHOUSE_ENTER), the compass pieces only while carrying (bit 31)
    world::Mat4 safehouse;
    const bool haveSafehouse = w().PointWorld("Spawn_SafeHouse", &safehouse);
    const bool carrying = heist.Active() && heist.Collector() == &sly;
    if (active && haveSafehouse && (job.empty() || carrying)) {
        const Tuning& tu = app.GameTuning();
        Compass::Target t;
        t.name = "Safehouse";
        t.pos = t.markerPos = {safehouse.at(0, 3), safehouse.at(1, 3), safehouse.at(2, 3)};
        t.markerDef = tu.String("Entity.Marker.SafehouseDef");
        t.pieces = carrying;
        t.ownColour = tu.Colour("Game.Color.Safehouse", t.colour);
        t.labelGui = "InGame.HideoutMarker.HideoutName";
        t.label = "$STR_INTERACT_SAFEHOUSE_ENTER";
        targets.push_back(t);
    }
    // FUN_0029d838(1) at the heist's start: the compass shown
    if (carrying && !compassCarrying) compass.RequestShow();
    compassCarrying = carrying;
    compass.SetLabelsShown(!coop::On() || owner->Views() < 2);
    const float* p = sly.Position();
    compass.Update(dt, active, l3, targets, {p[0], p[1], p[2]});
    // the radar HUD: the same waypoints, the guards (the profile's Radar option; hidden under the boxes, the cinematics,
    // the binocucom, the map)
    if (!std::exchange(radarLoaded, true)) radar.Load();
    RadarHud::Frame f;
    // (FUN_0029a978: hidden while a shown HUD sits in slot 3, FUN_00367134(3): the corner's SLOT="BR" -- the button
    // prompts RightButton* --, back RadarDeactivateTime after; the player entity inactive -- cinematics -- skips it)
    bool brTaken = false;
    for (const auto& [name, h] : ape::Hud_All())
        if (h && h->shown && h->slot == "BR" && name != "Radar") brTaken = true;
    f.allowed = active && app.Options().Value("Radar") != 0 && !brTaken && !messageBox && !jobFail.active && !freeze.active;
    f.player = {p[0], p[1], p[2]};
    const world::Mat4& cam = w().Camera().world;
    f.camForward = {-cam.at(0, 2), -cam.at(1, 2), -cam.at(2, 2)};
    for (const Compass::Target& t : targets)
        if (t.name != "Safehouse") f.waypoints.push_back(t.pos);   // (FUN_00382308 skips records with no entity, +8)
    // (FUN_00382308: the Safehouse blip at the instance 0x4c3087af, Spawn_SafeHouse, whenever the level has one, in the
    // Safehouse colour, FUN_004883e0 0x632ac793)
    if (haveSafehouse) {
        f.hideout = true;
        f.hideoutPos = {safehouse.at(0, 3), safehouse.at(1, 3), safehouse.at(2, 3)};
        if (!app.GameTuning().Colour("Game.Color.Safehouse", f.hideoutColour)) f.hideout = false;
    }
    if (pe->def) level->CharacterColour(pe->def->name, f.waypointColour), level->CharacterColour(pe->def->name, f.playerColour);
    f.playerForward = {pe->world.at(0, 2), pe->world.at(1, 2), pe->world.at(2, 2)};
    f.foes = actors.Foes(&offRadar);
    radar.Update(dt, f);
}

// the binocucom's frame from the player definition's Binocucom component (h_1914c72b: the frame geometry, PrefixName: its
// clips' prefix)
void Job::Impl::bicomFrame(const world::Entity& player) {
    if (player.def && player.def == bicomFrameDef) return;
    bicomFrame(player, bicom, bicomShots);
    bicomFrameDef = player.def;
}

void Job::Impl::bicomFrame(const world::Entity& player, Binocucom& bc, std::vector<BicomShot>& shots) {
    if (!player.def || !player.def->node) return;
    static const uint32_t kComponents = ape::HashName("components"), kComponent = ape::HashName("component"),
                          kBinocucom = ape::HashName("Binocucom"), kName = ape::HashName("Name");
    std::function<ape::XmbNode(ape::XmbNode, uint32_t)> find = [&](ape::XmbNode n, uint32_t name) -> ape::XmbNode {
        for (auto c = n.FirstChild(); c; c = c.NextSibling()) {
            if (c.NameHash() == kBinocucom && c.GetString(kName) && ape::HashName(c.GetString(kName)) == name) return c;
            if (auto r = find(c, name)) return r;
        }
        return {};
    };
    for (auto list = player.def->node.FirstChild(); list; list = list.NextSibling()) {
        if (list.NameHash() != kComponents) continue;
        for (auto c = list.FirstChild(); c; c = c.NextSibling()) {
            const char* name = c.NameHash() == kComponent ? c.GetString(kName) : nullptr;
            if (!name) continue;
            for (const ape::XmblDocument* doc : level->EntityDocs())
                for (auto root = doc->Root(0); root; root = root.NextSibling())
                    if (ape::XmbNode b = find(root, ape::HashName(name))) {
                        const char* geom = b.GetString(0x1914c72bu);
                        const char* prefix = b.GetString(ape::HashName("PrefixName"));
                        // FUN_0029fe68 reads the frame and clip prefix independently. Its absent prefix is "Sly".
                        bc.SetFrame(geom ? geom : "", prefix ? prefix : "Sly");
                        bc.SetComponent(b);
                        shots.clear();
                        for (auto pr = b.FirstChild("projectile"); pr && shots.size() < 8; pr = pr.NextSibling("projectile")) {
                            BicomShot shot;
                            shot.def = attr(pr, "Def");
                            shot.ability = attr(pr, 0xe33d410au);
                            pr.GetFloat(0xd2ae4be6u, &shot.interval, 0);
                            if (!shot.def.empty()) shots.push_back(shot);
                        }
                        return;
                    }
        }
    }
}

// h_fd97e64d, the binocucom conversation's character boxes (FUN_000a3e04 parse, FUN_00437f44 task,
// FUN_0043809c start, FUN_004382f8 done): Type "tutorial" / "cinematic" / "ingame" (anything else: cinematic), visible,
// h_03ff92cb force, h_8488565b wait (default 1), left / right speakers, h_822aa3ab the static screen, animated (default
// 1), Entity (else player 1); the component is that entity's Binocucom; its two actors join the sequence's scope under
// the speakers' names; waiting: until the frame is open (state 3) / closed (state 0)
bool Job::Impl::talkBoxes(ape::Director& d, const ape::XmbNode& a) {
    Binocucom::Boxes x;
    const uint32_t type = a.GetString("Type") ? ape::HashName(attr(a, "Type")) : 0;
    x.type = type == 0x3a2b1b5eu ? Binocucom::TalkType::Tutorial : type == 0x80fe3297u ? Binocucom::TalkType::InGame
                                                                                          : Binocucom::TalkType::Cinematic;
    a.GetBool(ape::HashName("visible"), &x.visible, false);
    a.GetBool(0x03ff92cbu, &x.force, false);
    a.GetBool(0x822aa3abu, &x.staticScreen, false);
    a.GetBool(ape::HashName("animated"), &x.animated, true);
    bool wait = true;
    a.GetBool(act::kWaitFlag, &wait, true);
    x.left = attr(a, 0x00239807u), x.right = attr(a, 0x04a5c9fcu);
    world::Entity* owner = nullptr;
    if (const std::string name = attr(a, "Entity"); !name.empty()) owner = w().Find(name);
    if (!owner && player >= 0) owner = w().Get(player);
    if (!owner) return true;
    bicomFrame(*owner);
    int actors[2];
    bicom.SetBoxes(x, owner->id, w(), actors);
    const std::string names[2] = {x.left, x.right};
    for (int i = 0; i < 2; ++i)
        if (actors[i] >= 0) {
            d.objects[ape::HashName(names[i])] = actors[i];
            d.ScopeAdd(actors[i], false, false);
        }
    if (wait) {
        const bool visible = x.visible;
        d.WaitUntil([this, visible] { return bicom.BoxesSettled(visible); });
    }
    return true;
}

// the level's <attack> definitions by name, and the player definition's Combat component (<components><component
// Name="CompCombat_Murray"/> -> <Combat Name="CompCombat_Murray" h_fb92e002 ...>)
void Job::Impl::hudLifetimeState(const std::string& hud, const char* state) {
    const ape::Hud* h = ape::Hud_Find(hud);
    if (!h || h->lifetime.empty()) return;
    const ape::XmbNode def = level->Directors().Def(h->lifetime);
    if (!def) return;
    for (auto& c : hudClips)
        if (c.hud == hud) c.at = -1;   // (a new state replaces the last one's pending clips)
    std::erase_if(hudClips, [&](const HudClip& c) { return c.hud == hud; });
    for (auto st = def.FirstChild("state"); st; st = st.NextSibling("state")) {
        if (ape::HashName(attr(st, "Name")) != ape::HashName(state)) continue;
        for (auto ev = st.FirstChild("TimeEvent"); ev; ev = ev.NextSibling("TimeEvent")) {
            float t = 0;
            ev.GetFloat(ape::HashName("time"), &t, 0);
            for (auto a = ev.FirstChild("GamePlayAnim"); a; a = a.NextSibling("GamePlayAnim"))
                if (const char* anim = a.GetString(ape::HashName("animation"))) hudClips.push_back({hud, anim, t});
        }
    }
}

void Job::Impl::setupAnimTree(const world::Entity& player) {
    world::Entity* e = level->World().Get(player.id);
    if (!e || !e->skeleton || !player.def || !player.def->node) return;
    static const uint32_t kName = ape::HashName("Name"), kComponents = ape::HashName("components"), kComponent = ape::HashName("component"),
                          kAnim = ape::HashName("Anim"), kTree = ape::HashName("tree"), kMap = ape::HashName("ChannelMap"),
                          kLayer = 0x19a18bc2u;
    std::set<uint32_t> comps;
    for (auto list = player.def->node.FirstChild(); list; list = list.NextSibling())
        if (list.NameHash() == kComponents)
            for (auto c = list.FirstChild(); c; c = c.NextSibling())
                if (c.NameHash() == kComponent && c.GetString(kName)) comps.insert(ape::HashName(c.GetString(kName)));
    std::map<uint32_t, ape::XmbNode> trees, maps;
    std::string treeName;
    std::function<void(ape::XmbNode)> walk = [&](ape::XmbNode n) {
        for (auto c = n.FirstChild(); c; c = c.NextSibling()) {
            const char* nm = c.GetString(kName);
            if (nm && c.NameHash() == kTree) trees.emplace(ape::HashName(nm), c);
            else if (nm && c.NameHash() == kMap) maps.emplace(ape::HashName(nm), c);
            else if (nm && c.NameHash() == kAnim && comps.count(ape::HashName(nm)) && c.GetString(kTree) && treeName.empty()) treeName = c.GetString(kTree);
            walk(c);
        }
    };
    for (const ape::XmblDocument* doc : level->EntityDocs())
        for (auto root = doc->Root(0); root; root = root.NextSibling()) walk(root);
    const auto& sk = *e->skeleton;
    setupLayerIk(*e, comps);
    const auto t = trees.find(ape::HashName(treeName));
    if (t == trees.end()) return;
    for (auto l = t->second.FirstChild(); l; l = l.NextSibling()) {
        if (l.NameHash() != kLayer || !l.GetString(kName)) continue;
        float alpha = 1;
        l.GetFloat(ape::HashName("Alpha"), &alpha, 1.0f);
        std::vector<float> rot, trans;
        if (const char* mapName = l.GetString(kMap)) {
            rot.assign(sk.bones.size(), 0.0f), trans.assign(sk.bones.size(), 0.0f);
            if (const auto m = maps.find(ape::HashName(mapName)); m != maps.end())
                for (auto ch = m->second.FirstChild("channel"); ch; ch = ch.NextSibling("channel")) {
                    const char* bone = ch.GetString(ape::HashName("bone"));
                    if (!bone) continue;
                    float ra = 1, ta = 1;
                    int32_t prop = 0;
                    ch.GetFloat(ape::HashName("ROTAlpha"), &ra, 1.0f), ch.GetFloat(ape::HashName("TransAlpha"), &ta, 1.0f);
                    ch.GetInt(ape::HashName("PropagateChildren"), &prop, 0);
                    std::vector<char> in(sk.bones.size(), 0);
                    for (size_t b = 0; b < sk.bones.size(); ++b) {
                        const int p = sk.parents[b];
                        const bool self = ape::HashName(std::string(world::UnqualifiedBoneName(sk.bones[b]))) == ape::HashName(bone);
                        in[b] = self || (prop && p >= 0 && in[size_t(p)] && p < int(b));
                        if (in[b]) rot[b] = ra, trans[b] = ta;
                    }
                }
        }
        const std::string ln = l.GetString(kName);
        level->World().SetLayer(*e, ape::HashName(ln), rot, trans, ape::HashName(ln) == ape::HashName("Additive"), alpha);
    }
    app.Trace("animtree: %s %s, %zu layers", player.name.c_str(), treeName.c_str(), e->layers.size());
}

// the character's IK component (<IK Name="CompIK_Sly"> among its components: up to 8 two-joint solvers
// h_75215015 by Name, FUN_00291ad0 / FUN_0025e960) with their definitions (the <IK> block's h_75215015 nodes,
// FUN_00292618: type "target" / "layer", Layer, firstJoint / secondJoint / endJoint / effectorJoint, HingeAxis, gain).
// The "layer" ones keep the legs on the reference layer's feet under an upper-body clip (world::Entity::LayerIk);
// the "target" ones (Sly_Crook, the *_Tgt legs: gain 0, aimed by gameplay at a point) are not ported.
void Job::Impl::setupLayerIk(world::Entity& e, const std::set<uint32_t>& comps) {
    static const uint32_t kName = ape::HashName("Name"), kIk = ape::HashName("IK"), kSolver = 0x75215015u,
                          kFirst = ape::HashName("firstJoint"), kType = ape::HashName("type");
    std::vector<uint32_t> names;       // the component's solvers, in order (at most 8)
    std::map<uint32_t, ape::XmbNode> defs;
    std::function<void(ape::XmbNode)> walk = [&](ape::XmbNode n) {
        for (auto c = n.FirstChild(); c; c = c.NextSibling()) {
            const char* nm = c.GetString(kName);
            if (nm && c.NameHash() == kIk && comps.count(ape::HashName(nm)) && names.empty())
                for (auto r = c.FirstChild(kSolver); r && names.size() < 8; r = r.NextSibling(kSolver))
                    if (const char* rn = r.GetString(kName)) names.push_back(ape::HashName(rn));
            if (nm && c.NameHash() == kSolver && c.GetString(kFirst)) defs.emplace(ape::HashName(nm), c);
            walk(c);
        }
    };
    for (const ape::XmblDocument* doc : level->EntityDocs())
        for (auto root = doc->Root(0); root; root = root.NextSibling()) walk(root);
    const auto& sk = *e.skeleton;
    auto bone = [&](const ape::XmbNode& n, const char* key) {
        const char* b = n.GetString(ape::HashName(key));
        if (!b || !*b) return -1;
        for (size_t i = 0; i < sk.bones.size(); ++i)
            if (ape::HashName(std::string(world::UnqualifiedBoneName(sk.bones[i]))) == ape::HashName(b)) return int(i);
        return -1;
    };
    const float interp = app.GameTuning().Float("Animation.IK.TwoJointSolver.Interp", 0.2f);
    std::vector<world::Entity::LayerIk> solvers;
    for (uint32_t name : names) {
        const auto d = defs.find(name);
        if (d == defs.end()) continue;
        const ape::XmbNode& n = d->second;
        const char* type = n.GetString(kType);
        if (!type || ape::HashName(type) != ape::HashName("layer")) continue;
        world::Entity::LayerIk ik;
        const char* layer = n.GetString(ape::HashName("Layer"));
        ik.layer = layer && *layer ? ape::HashName(layer) : 0;
        ik.first = bone(n, "firstJoint"), ik.second = bone(n, "secondJoint"), ik.end = bone(n, "endJoint");
        ik.effector = bone(n, "effectorJoint");
        n.GetVec3(ape::HashName("HingeAxis"), ik.hinge.data(), ik.hinge.data());
        n.GetFloat(ape::HashName("gain"), &ik.gain, 1.0f);
        ik.interp = interp;
        if (ik.first >= 0 && ik.second >= 0 && ik.end >= 0) solvers.push_back(ik);
    }
    level->World().SetLayerIk(e, std::move(solvers));
    if (!e.layerIk.empty()) app.Trace("layerik: %s %zu solvers", e.name.c_str(), e.layerIk.size());
}

const InteractDef& Job::Impl::interactDef(const world::EntityDef* def) {
    auto it = interactDefs.find(def);
    if (it == interactDefs.end()) it = interactDefs.emplace(def, def ? ParseInteract(InteractOf(*def)) : InteractDef{}).first;
    return it->second;
}

Job::Impl::InteractPick Job::Impl::interactFor(const Player& p, int playerEntity) {
    const world::Entity* pe = w().Get(playerEntity);
    if (!pe || !pe->def) return {};
    // (FUN_001978f0: the Interact ability (0x2c) lists every Interact entity; InteractTreasure (0x2d) alone, the
    // treasures)
    const bool all = p.HasAbility("Interact");
    if (!all && !p.HasAbility("InteractTreasure")) return {};
    const world::VisualTargeting* channel = p.TargetChannel(ape::HashName("Interact"));
    if (!channel) return {};
    // the Interact entities: the teleporters, the entities the goals want used ("active"), the treasures
    struct Candidate {
        InteractPick pick;
        world::Mat4 at;
        InteractDef def;
    };
    std::vector<Candidate> cands;
    std::vector<world::VisualTarget> targets;
    auto add = [&](const std::string& name) {
        for (const Candidate& c : cands)
            if (c.pick.name == name) return;
        if (!teleporters.Usable(name)) return;   // (FUN_0026fd90 / FUN_002b79f8: the state under 2, enabled)
        Candidate c;
        c.pick.name = name;
        // (FUN_0026fd90: the channel lists the entities that exist and have an Interact component; a goal's entity not
        // spawned yet -- a spawner's before its spawn -- is not in it)
        const world::Entity* e = w().Find(name);
        if (!e || !e->def || !InteractOf(*e->def)) {
            if (interactMissing.insert(name).second)
                app.Trace("interact: %s %s", name.c_str(), e ? "has no Interact component" : "not spawned");
            return;
        }
        c.at = e->world;
        c.def = interactDef(e->def);
        c.pick.text = c.def.text;
        c.pick.minTime = c.def.minTime;
        targets.push_back({int(cands.size()), InteractPoint(c.def, c.at)});
        cands.push_back(std::move(c));
    };
    if (all) {
        for (const std::string& t : teleporters.Names()) add(t);
        for (const auto& [type, entity] : goals.Wanted())
            if (type == "active") add(entity);
    }
    for (int id : collectibles.TreasureEntities())
        if (const world::Entity* e = w().Get(id); e && e->def) {
            Candidate c;
            c.pick.treasure = id;
            c.at = e->world;
            c.def = interactDef(e->def);
            c.pick.text = c.def.text;
            c.pick.minTime = c.def.minTime;
            targets.push_back({int(cands.size()), InteractPoint(c.def, c.at)});
            cands.push_back(std::move(c));
        }
    // the Targeting frame (FUN_002704c0): the feet and the rotated OffsetPos, the facing
    const float* feet = p.Position();
    const float yaw = p.Yaw();
    const float* o = p.TargetOffset();
    const float c = std::cos(yaw), s = std::sin(yaw);
    const world::TargetFrame frame{{feet[0] + c * o[0] + s * o[2], feet[1] + o[1], feet[2] - s * o[0] + c * o[2]},
                                   {s, 0, c}};
    const std::vector<world::VisualTarget> listed = world::RankVisualTargets(*channel, frame, targets);
    for (const world::VisualTarget& v : listed)
        if (!cands[size_t(v.entityId)].pick.name.empty()) teleporters.Listed(cands[size_t(v.entityId)].pick.name);
    // its first entity that passes FUN_002b79f8 from the character's centre (vf 0x11c) and its facing
    const world::Vec3 centre = pe->world.point(pe->def->characterTargetOffset);
    const float forward[3]{s, 0, c};
    for (const world::VisualTarget& v : listed) {
        const Candidate& cand = cands[size_t(v.entityId)];
        if (InteractTest(cand.def, cand.at, centre.data(), forward, p.MoveKind())) return cand.pick;
    }
    return {};
}

bool Job::Impl::holdInteract(InteractHold& h, PlayerInput& in, int seat, float dt) {
    if (!h.on) return false;
    if (!h.used) {
        h.used = true;
        if (!interactUse(h.pick, seat)) return h.on = false;   // (FUN_002b72dc refused: (0, 0), (1, 0) at once)
    } else {
        const bool active = !h.pick.name.empty() && teleporters.State(h.pick.name) == 2;
        if (!active && h.time >= h.pick.minTime) h.on = false;   // (FUN_002b77e0 / FUN_00490310: this frame still in it)
    }
    h.time += dt;
    // the safe's dial reads the pad itself (FUN_001e7588: the sticks' x, the SIXAXIS for the tilt gear:
    // player 1's SIXAXIS is game/motion.h's -- a gyro pad's accelerometer, else the stick's / the mouse's tilt as the
    // Hackpack's shared motion input; a mate's tilt gear turns with his left stick)
    if (safes.Active() && safes.Seat() == seat) {
        Safes::Input si;
        si.leftX = std::clamp(in.moveX, -1.0f, 1.0f), si.rightX = std::clamp(in.lookX, -1.0f, 1.0f);
        if (seat == 0) {
            si.sixaxis = true;
            motion::TiltReading(si.accel);
            si.gyro = motion::TiltSource() == motion::Source::Gyro || motion::TiltSource() == motion::Source::Script;
            si.tiltPrompt = motion::TiltPrompt();
        }
        safes.Feed(si);
    }
    clearInput(in);
    if (safes.Active() && safes.Seat() == seat) in.lookX = in.lookY = 0;   // (the camera is the safe's)
    return true;
}

void Job::Impl::clearInput(PlayerInput& in) {
    const float lookX = in.lookX, lookY = in.lookY;
    in = PlayerInput{};
    in.lookX = lookX, in.lookY = lookY;
}

void Job::Impl::enterInteract(InteractHold& h, const InteractPick& pick, PlayerInput& in) {
    h = InteractHold{true, false, pick, 0};
    clearInput(in);
}

bool Job::Impl::interactUse(const InteractPick& pick, int seat) {
    if (pick.treasure >= 0) {
        askTreasure(pick.treasure, seat);
        return true;   // (FUN_00201ea4 returns 1; FUN_0012d290 has already left the use state)
    }
    if (!pick.name.empty() && safes.Has(pick.name)) {
        // a safe: FUN_002b72dc's use test, then the dial (vf 0xf8) from player 1's view or the mate's
        float m16[16], fov = 55;
        if (!owner->ViewCamera(0, m16, &fov)) return false;
        for (const auto& mt : mates)
            if (seat && mt && mt->seat == seat) mt->p.Camera(m16, &fov);
        world::Mat4 cam;
        std::copy(m16, m16 + 16, cam.m.begin());
        if (!safes.Use(pick.name, seat, cam, fov)) return false;
        lastUser = seat;
        return true;
    }
    if (pick.name.empty()) return false;
    // (FUN_002b72dc: a teleporter's Interact takes it; one with a destination stays "active" while GameApp
    // state 7 runs -- the level changes, or FUN_0048a28c lets it go -- instead of FUN_002b719c's at once)
    const bool travels = teleporters.Destination(pick.name) != nullptr;
    if (!(travels ? teleporters.Begin(w(), pick.name) : teleporters.Use(w(), pick.name))) return false;
    if (seat) app.Trace("used %s (player %d)", pick.name.c_str(), seat + 1);
    else app.Trace("used %s", pick.name.c_str());
    lastUser = seat;
    goals.Event("active", pick.name, "");
    if (travels) teleport(pick.name, seat);
    return true;
}

// the teleporter entity's use (FUN_001eb8cc): unless NoTeleport, FUN_004665e0(app, 1, 7) -- GameApp state 7
// -- with the request: +0x44 the user's player index, +0x48 DestLevel, +0x4c DestLevelSpawnPoint, +0x50 / +0x54
// DestControllable and its object, +0x58 DestControllableCurrentPlayer, the name DestControllable's, +0x5c the
// Interact component. State 7's first step (FUN_00491730):
// - DestLevel set and not the level loaded: the name to GameApp +0x12811c (the next level's player actor); when
//   DestLevel is the episode's hideout (FUN_007875b4: the episode's +0x2e8) and a job runs (the episode manager's
//   +0x28), the box "$HUD_PROMPT_HIDEOUT" Yes / No (FUN_00489a80): Yes FUN_0048a164 (the job abandoned, FUN_002e5060,
//   then the level loaded), No FUN_0048a28c (the Interact let go, FUN_002b7704; back to state 2); else the level is
//   loaded at once (FUN_004674e4) with the spawn point (+0x128160) and, with DestControllableCurrentPlayer and no
//   name, the current player's actor;
// - otherwise the teleport inside the level (a fade, FUN_004882b8 / FUN_00488138 to DestObj): no teleporter in the
//   game's data asks for it (every one without a DestLevel has NoTeleport), not ported.
void Job::Impl::teleport(const std::string& name, int seat) {
    const Teleporters::Dest* d = teleporters.Destination(name);
    if (!d) return;
    const std::string path = flow::LevelPath(d->level);
    if (d->level.empty() || path.empty() || ape::HashName(path) == ape::HashName(level->RegistryPath())) {
        app.Trace("teleport %s: inside the level (not ported)", name.c_str());
        teleporters.Release(w(), name);
        return;
    }
    if (!job.empty() && ape::HashName(path) == ape::HashName(flow::HideoutPath(job))) {
        app.Trace("teleport %s: abandon the job for %s?", name.c_str(), path.c_str());
        owner->AskBox("$HUD_PROMPT_HIDEOUT", "$BUTTON_X $STR_YES $BUTTON_CIRCLE $STR_NO",
                      [this] { flow::GoToHideout(app, job); },           // (FUN_0048a164)
                      [this, name] { teleporters.Release(w(), name); });  // (FUN_0048a28c)
        return;
    }
    std::string actor = d->controllable;
    if (actor.empty() && d->currentPlayer) actor = seat > 0 ? owner->SeatCharacter(seat) : playerDef;
    app.Trace("teleport %s: to %s (spawn %s, actor %s)", name.c_str(), path.c_str(), d->spawnPoint.c_str(), actor.c_str());
    if (job.empty()) {
        // (between the jobs: a hideout through flow, which also keeps the resume point; another level in free roam)
        if (!flow::EnterHideout(app, d->level))
            app.RequestLoadingScreen(), app.RequestFreeRoam(path, actor.empty() ? playerDef : actor, d->spawnPoint);
        return;
    }
    // (a job's own level change: the job goes on at its goal in the new level)
    app.RequestLoadingScreen();
    app.RequestLevel(path, job, goals.CurrentName());
}

// FUN_00201ea4 (the treasure ItemCollect's vf 0xf8, its Interact's use): with no job running (DAT_00f64c20 +0x4c; the
// treasures are only listed in free roam), the item a treasure (+0x1c4 bit 27) and the user a player, the use state is
// left at once (FUN_0012d290) and the Yes / No box asks "$STR_TREASURE_OBJECTIVE" (FUN_00489a80, refused while another
// box is up); Yes calls FUN_002025b0 with the item and that player: the heist (game/treasureheist.h)
void Job::Impl::askTreasure(int treasure, int seat) {
    if (!collectibles.IsTreasure(treasure) || heist.Active()) return;
    owner->AskBox("$STR_TREASURE_OBJECTIVE", "$BUTTON_X $STR_YES $BUTTON_CIRCLE $STR_NO", [this, treasure, seat] {
        Player* who = &sly;
        int entity = player;
        if (seat >= 1 && seat <= 3) {
            Mate* mt = mates[size_t(seat - 1)].get();
            if (!mt || mt->hidden) return;
            who = &mt->p, entity = mt->entity;
        }
        const world::Entity* pe = w().Get(entity);
        const world::Entity* item = w().Get(treasure);
        if (!pe || !item || who->Dead() || !collectibles.IsTreasure(treasure)) return;
        const std::string itemName = item->name;
        if (!heist.Begin(*who, entity, treasure, collectibles.TreasureTime(treasure), treasureCarry(*pe))) return;
        collectibles.TreasureCarried(treasure);
        sly.RemoveProp(itemName);   // (vf 0x5c(1): its body out of the world)
    });
}

// FUN_002025b0's carry place: with the collector's flag (+0xc0 bit 3) its def's +0x5f0 bone, +0x600 offset (h_6edc36aa)
// and +0x610 rotation (h_9666ef00, read in degrees and kept in radians: RPCS3 build/ref/h1); without it the root at the
// static 0x1164b40 for both. +0x5f0 is h_3675d3ca (FUN_0011bd90 parses the Character block at def +0x4c0: h_a29cde95 at
// +0x100 is +0x5c0, h_3675d3ca at +0x130 is +0x5f0): Bentley SeatC, Carmelita Spine_1, Murray Spine_2. (RPCS3
// read 0x04b1fade = HashName("SeatC") at Bentley's def +0x5f0, the skeleton record it picks on his back / t38 had
// h_a29cde95's GearA, a gear 1 m to his side)
TreasureHeist::Carry Job::Impl::treasureCarry(const world::Entity& collector) const {
    TreasureHeist::Carry c;
    if (!collector.def || !collector.def->node) return c;
    const ape::XmbNode& d = collector.def->node;
    if (const char* bone = d.GetString(0x3675d3cau)) c.bone = bone;
    const float zero[3]{0, 0, 0};
    float deg[3];
    d.GetVec3(0x6edc36aau, c.offset, zero);
    d.GetVec3(0x9666ef00u, deg, zero);
    for (int i = 0; i < 3; ++i) c.rot[i] = deg[i] * 3.14159265358979f / 180.0f;
    return c;
}

void Job::Impl::interactPrompt(const InteractPick& pick) {
    // FUN_0048fce0's second HUD: while a job runs (the episode manager's +0x28) and the pick is the hideout
    // teleporter (+0x44), the Ticker (DAT_00f64ccc) shows "$STR_HIDEOUT_ABANDONJOB_WARN" (display time 0.0 at
    // 0x48fcdc: until hidden); when that ends it is hidden if still shown (and the radar's +0x921 bit 4 set)
    const bool warn = !job.empty() && ape::HashName(pick.name) == 0xe07dd018u && teleporters.Destination(pick.name);
    if (warn != abandonWarn) {
        abandonWarn = warn;
        if (warn) {
            const char* t = app.Strings().Find(ape::HashName("STR_HIDEOUT_ABANDONJOB_WARN"));
            ape::Hud_Show("Ticker", t && *t ? t : "$STR_HIDEOUT_ABANDONJOB_WARN", -1);
            app.Trace("ticker: $STR_HIDEOUT_ABANDONJOB_WARN");
        } else if (const ape::Hud* tk = ape::Hud_Find("Ticker"); tk && tk->shown) {
            ape::Hud_Hide("Ticker");
        }
    }
    static const std::string kHud = "RightButtonAction";
    const ape::Hud* hud = ape::Hud_Find(kHud);
    // (the safe's dial has the HUD for its rotate prompt, FUN_001e77c8; the shake step's hint)
    if (!hud || safes.Active() || !shakePrompt.empty()) return;
    if (!pick.any()) {
        if (hud->shown) ape::Hud_Hide(kHud), app.Trace("interact prompt off");
        return;
    }
    if (hud->shown) return;   // (the text as it was shown)
    const std::string text = interactPromptText(pick);
    ape::Hud_Show(kHud, text, -1);
    promptShownText = text;
    app.Trace("interact prompt %s: %s", pick.treasure >= 0 ? "treasure" : pick.name.c_str(), text.c_str());
}

std::string Job::Impl::interactPromptText(const InteractPick& pick) const {
    // FUN_0048fce0: the episode manager's hideout teleporter (DAT_00f64c20 +0x44, FUN_002df198 sets it on a level's
    // start to the entity named Steleporter_Hideout, h_e07dd018) gets UI.Interact.UIInteractSafehouseMsg instead
    // (its default "$BUTTON_FIRE3 $STR_INTERACT_SAFEHOUSE_ENTER", FUN_0038a254: Japan Village's door, "Hideout")
    if (pick.text.empty() && ape::HashName(pick.name) == 0xe07dd018u)
        return app.GameTuning().String("UI.Interact.UIInteractSafehouseMsg", "$BUTTON_FIRE3 $STR_INTERACT_SAFEHOUSE_ENTER");
    return !pick.text.empty() ? pick.text
                              : app.GameTuning().String("UI.Interact.UIInteractMsg", "$BUTTON_FIRE3 $STR_INTERACT_ENTER");
}

void Job::Impl::viewPrompt(const InteractPick& pick) {
    static const std::string kHud = "RightButtonAction";
    const ape::Hud* hud = ape::Hud_Find(kHud);
    if (!hud || !hud->shown || safes.Active() || !shakePrompt.empty()) return;
    viewPromptSet = true;
    world::Hud3D_SetVisible(kHud, pick.any());
    if (pick.any()) ape::Hud_Show(kHud, interactPromptText(pick), -1);   // (shown: its text alone)
}

void Job::Impl::combatFor(const world::Entity& player, Player* who) {
    Player& sly = who ? *who : this->sly;
    static const uint32_t kAttack = ape::HashName("attack"), kCombat = ape::HashName("Combat"), kName = ape::HashName("Name"),
                          kComponents = ape::HashName("components"), kComponent = ape::HashName("component");
    std::map<uint32_t, ape::XmbNode> combats;
    std::map<uint32_t, ape::XmbNode> reactions;
    if (!attackLib.Size()) {
        std::function<void(ape::XmbNode)> walk = [&](ape::XmbNode n) {
            for (auto c = n.FirstChild(); c; c = c.NextSibling()) {
                if (c.NameHash() == kAttack && c.GetString(kName)) attackLib.Add(c);
                else walk(c);
            }
        };
        for (const ape::XmblDocument* doc : level->EntityDocs())
            for (auto root = doc->Root(0); root; root = root.NextSibling()) walk(root);
    }
    std::function<void(ape::XmbNode)> walkCombat = [&](ape::XmbNode n) {
        for (auto c = n.FirstChild(); c; c = c.NextSibling()) {
            if (c.NameHash() == kCombat && c.GetString(kName)) combats.emplace(ape::HashName(c.GetString(kName)), c);
            walkCombat(c);
        }
    };
    for (const ape::XmblDocument* doc : level->EntityDocs())
        for (auto root = doc->Root(0); root; root = root.NextSibling()) {
            walkCombat(root);
            for (auto block = root.FirstChild(kCombat); block; block = block.NextSibling(kCombat))
                for (auto reaction = block.FirstChild("Reaction"); reaction; reaction = reaction.NextSibling("Reaction"))
                    if (const char* name = reaction.GetString(kName)) reactions.emplace(ape::HashName(name), reaction);
        }
    ape::XmbNode combat;
    if (player.def && player.def->node)
        for (auto list = player.def->node.FirstChild(); list && !combat; list = list.NextSibling())
            if (list.NameHash() == kComponents)
                for (auto c = list.FirstChild(); c && !combat; c = c.NextSibling())
                    if (c.NameHash() == kComponent && c.GetString(kName))
                        if (auto it = combats.find(ape::HashName(c.GetString(kName))); it != combats.end()) combat = it->second;
    sly.SetCombat(&attackLib, combat, reactions);
    // the Targeting component (CompTargeting_Murray: the Carry and throw channels, game/carry.cpp)
    {
        static const uint32_t kTargeting = ape::HashName("Targeting");
        ape::XmbNode targeting;
        std::map<uint32_t, ape::XmbNode> targetings;
        std::function<void(ape::XmbNode)> walkTargeting = [&](ape::XmbNode n) {
            for (auto c = n.FirstChild(); c; c = c.NextSibling()) {
                if (c.NameHash() == kTargeting && c.GetString(kName)) targetings.emplace(ape::HashName(c.GetString(kName)), c);
                walkTargeting(c);
            }
        };
        for (const ape::XmblDocument* doc : level->EntityDocs())
            for (auto root = doc->Root(0); root; root = root.NextSibling()) walkTargeting(root);
        if (player.def && player.def->node)
            for (auto list = player.def->node.FirstChild(); list && !targeting; list = list.NextSibling())
                if (list.NameHash() == kComponents)
                    for (auto c = list.FirstChild(); c && !targeting; c = c.NextSibling())
                        if (c.NameHash() == kComponent && c.GetString(kName))
                            if (auto it = targetings.find(ape::HashName(c.GetString(kName))); it != targetings.end()) targeting = it->second;
        sly.SetTargeting(targeting);
        // the wheelchair (h_7f75e84a "Wheelchair_Bentley": the robot arms, FUN_00254ca0)
        static const uint32_t kWheelchair = 0x7f75e84au;
        std::map<uint32_t, ape::XmbNode> wheelchairs;
        std::function<void(ape::XmbNode)> walkWheelchair = [&](ape::XmbNode n) {
            for (auto c = n.FirstChild(); c; c = c.NextSibling()) {
                if (c.NameHash() == kWheelchair && c.GetString(kName)) wheelchairs.emplace(ape::HashName(c.GetString(kName)), c);
                walkWheelchair(c);
            }
        };
        for (const ape::XmblDocument* doc : level->EntityDocs())
            for (auto root = doc->Root(0); root; root = root.NextSibling()) walkWheelchair(root);
        ape::XmbNode wheelchair;
        if (player.def && player.def->node)
            for (auto list = player.def->node.FirstChild(); list && !wheelchair; list = list.NextSibling())
                if (list.NameHash() == kComponents)
                    for (auto c = list.FirstChild(); c && !wheelchair; c = c.NextSibling())
                        if (c.NameHash() == kComponent && c.GetString(kName))
                            if (auto it = wheelchairs.find(ape::HashName(c.GetString(kName))); it != wheelchairs.end()) wheelchair = it->second;
        sly.SetWheelchair(wheelchair);
    }
    // the shooting component (h_1a119b63 "shooting": Carmelita's pistol, the Kid's revolver; game/shooting.h)
    {
        static const uint32_t kShooting = 0x1a119b63u;
        std::map<uint32_t, ape::XmbNode> shootings;
        std::function<void(ape::XmbNode)> walkShoot = [&](ape::XmbNode n) {
            for (auto c = n.FirstChild(); c; c = c.NextSibling()) {
                if (c.NameHash() == kShooting && c.GetString(kName)) shootings.emplace(ape::HashName(c.GetString(kName)), c);
                walkShoot(c);
            }
        };
        for (const ape::XmblDocument* doc : level->EntityDocs())
            for (auto root = doc->Root(0); root; root = root.NextSibling()) walkShoot(root);
        ape::XmbNode shooting;
        if (player.def && player.def->node)
            for (auto list = player.def->node.FirstChild(); list && !shooting; list = list.NextSibling())
                if (list.NameHash() == kComponents)
                    for (auto c = list.FirstChild(); c && !shooting; c = c.NextSibling())
                        if (c.NameHash() == kComponent && c.GetString(kName))
                            if (auto it = shootings.find(ape::HashName(c.GetString(kName))); it != shootings.end()) shooting = it->second;
        sly.SetShooting(shooting);
        Player::ShotHost host;
        host.fire = [this](const std::string& def, const float pos[3], const float dir[3], int target) { shots.Fire(def, pos, dir, 0, true, target); };
        host.script = [this, pid = player.id](const std::string& name) {
            if (!level->Directors().Def(name)) return;
            // the weapon's effect script binds its owner too (OffTruckGunA_MuzzleFlash: GamePlayAnim
            // OffroadTruck_Fire on "Owner"; the player is the weapon's owner)
            const std::map<uint32_t, int> params{{ape::HashName("This"), pid}, {ape::HashName("Owner"), pid}};
            if (ape::Director* d = level->Directors().Start(name, {}, nullptr, &params, nullptr, ape::Director_OwnEffectsFlag)) d->oneShot = true;
        };
        host.visualTargets = [this, ownerId = player.id] {
            std::vector<world::VisualTarget> candidates;
            const world::Entity* owner = w().Get(ownerId);
            if (!owner || !owner->def) return candidates;

            const uint32_t ownerTeam = ape::HashName(attr(owner->def->node, "Team"));
            const uint32_t character = ape::HashName("Character"), ai = ape::HashName("AIEntity");
            const uint32_t noTarget = ape::HashName("NoTarget");
            for (const auto& target : w().Entities()) {
                if (target->id == ownerId || !target->visible || !target->def || !target->def->node) continue;
                const auto def = target->def->node;
                if (def.NameHash() != character && def.NameHash() != ai) continue;
                if (ape::HashName(attr(def, "Team")) == ownerTeam || !actors.Alive(target->id)) continue;
                bool disabled = false;
                def.GetBool(noTarget, &disabled, false);
                if (disabled) continue;
                candidates.push_back({target->id, target->world.point(target->def->characterTargetOffset)});
            }
            return candidates;
        };
        // the reticle HUD (FUN_002c96a8): shown / hidden, its lifetime's onTargetStart / onTargetEnd (their clips)
        host.reticle = [this](const std::string& hud, int ev) {
            if (hud.empty() || !ape::Hud_Find(hud)) return;
            // (one reticle HUD for every player who aims: shown by the first, hidden after the last; BeginView keeps
            // it to the aiming players' views)
            int& users = reticleUsers[hud];
            if (ev == 1) {
                if (users++ == 0) ape::Hud_Show(hud);
            } else if (ev == 0) {
                if (users > 0 && --users == 0) ape::Hud_Hide(hud);
            }
            else hudLifetimeState(hud, ev == 2 ? "onTargetStart" : "onTargetEnd");
        };
        sly.SetShotHost(std::move(host));
        // the shoulder camera (the Character's h_6605ae0f: fov, OFFSET over Camera.Shoulder.*) and the
        // centre bone (h_3675d3ca)
        {
            const auto& tun = app.GameTuning();
            auto off = tun.Vec3("Camera.Shoulder.Offset");
            float fov = tun.Float("Camera.Shoulder.FOV", 50.0f);
            if (!tun.Has("Camera.Shoulder.Offset")) off = {1.2f, 0.8f, -3.4f};
            std::string centre;
            if (player.def && player.def->node) {
                if (const char* c = player.def->node.GetString(0x3675d3cau)) centre = c;
                for (auto c = player.def->node.FirstChild(0x6605ae0fu); c; c = ape::XmbNode{}) {
                    c.GetFloat(ape::HashName("fov"), &fov, fov);
                    c.GetVec3(ape::HashName("OFFSET"), off.data(), off.data());
                }
            }
            sly.SetShoulderCamera(off.data(), fov, centre);
        }
        setupAnimTree(player);
    }
    Player::ScriptHost sh;
    sh.start = [this, pid = player.id](const std::string& name, const std::map<uint32_t, int>* ints) -> void* {
        if (!level->Directors().Def(name)) return nullptr;
        const std::map<uint32_t, int> params{{ape::HashName("This"), pid}};
        // FUN_004cf444 queues state events for the director update. When the combat
        // director finishes its end state, FUN_004cfd9c releases its effect objects.
        return level->Directors().Start(name, {}, nullptr, &params, nullptr,
                                        ape::Director_OwnEffectsFlag | ape::Director_DeferStateUpdateFlag |
                                        ape::Director_ReleaseEffectsOnEndFlag, ints);
    };
    auto alive = [this](void* h) {
        for (ape::Director* d : level->Directors().All())
            if (d == h && !d->ended) return true;
        return false;
    };
    sh.state = [this, alive](void* h, const char* st) {
        if (!alive(h)) return;
        auto* d = static_cast<ape::Director*>(h);
        // (a state by name, or "#xxxxxxxx" by its hash: the RC car's FUN_004cfa08 states)
        const uint32_t want = st[0] == '#' ? uint32_t(std::strtoul(st + 1, nullptr, 16)) : ape::HashName(st);
        for (auto s = d->def.FirstChild("state"); s; s = s.NextSibling("state"))
            if (ape::HashName(attr(s, "Name")) == want) return d->ChangeState(attr(s, "Name"));
    };
    // ("end": the script's end state when it has one, then it retires once its events have run, FUN_00274eb0)
    sh.end = [this, alive, st = sh.state](void* h) {
        if (!alive(h)) return;
        st(h, "end");
        static_cast<ape::Director*>(h)->oneShot = true;
    };
    // the RC car's lifetime drive states (FUN_00248bb0 -> FUN_000e0b64) and the horn's "on" test
    sh.lifetime = [this, pid = player.id](const char* st) { lifetimeState(pid, st); };
    sh.inState = [alive](void* h, const char* st) {
        return alive(h) && ape::HashName(static_cast<ape::Director*>(h)->state) == ape::HashName(st);
    };
    sly.SetScriptHost(std::move(sh));
    app.Trace("combat: %zu attack definitions, %s", attackLib.Size(), combat ? combat.GetString(kName) : "no combat component");
}

// a meter HUD (h_d22f2156) shown at value / max, eased over its InterpDuration
static void easeMeter(const std::string& hud, float value, float max, float dt, float& shown) {
    ape::Hud* h = ape::Hud_Find(hud);
    if (!h || !h->node || h->node.NameHash() != 0xd22f2156u) return;
    const float target = max > 0 ? std::clamp(value / max, 0.0f, 1.0f) : 1.0f;
    float interp = 0.5f;
    h->node.GetFloat(ape::HashName("InterpDuration"), &interp, 0.5f);
    if (shown < 0 || interp <= 0) shown = target;
    else if (shown < target) shown = std::min(target, shown + dt / interp);
    else shown = std::max(target, shown - dt / interp);
    world::Hud3D_SetMeter(hud, shown);
}

void Job::Impl::updateHealthMeter(float dt) {
    // the HUD lifetime states' clips (hudLifetimeState)
    for (HudClip& c : hudClips)
        if (c.at >= 0 && (c.at -= dt) < 0) world::Hud3D_PlayClip(c.hud, c.clip), c.at = -1;
    std::erase_if(hudClips, [](const HudClip& c) { return c.at < 0; });
    if (!hudShown.empty()) {
        easeMeter(hudShown, sly.Health(), sly.HealthMax(), dt, hudHealth);
        // the power bar: power / max every frame (FUN_0047bc0c -> FUN_00369680), shown while the player has
        // an ability that uses power (FUN_001229c8 -> FUN_0036dc6c; RPCS3: Kid's SuperShot, Galleth's SprintAttack2,
        // Bob's Roar are on in their jobs, Rioichi has none). The debug menu's Infinite Items keeps it full.
        if (dbg::InfiniteItems()) sly.SetPower(sly.PowerMax());
        if (const char* tp = std::getenv("SLY4_TEST_POWER")) sly.SetPower(float(std::atof(tp)));   // (developers: the power held)
        world::Hud3D_SetMeter(hudShown, -1, sly.PowerMax() > 0 ? sly.Power() / sly.PowerMax() : 1.0f);
        // the alert indicator: the player's alert flag (FUN_001305c0 -> FUN_0047bd14: the player entity's
        // +0xb8 bit 4, set while a guard is after the player) -> the meter's flag 0x20 (FUN_00369874) and every frame its
        // lifetime's onAlert / offAlert. The meter's LifetimeScript (<X>HM_Lifetime) spawns STATIC_HMAlert on the meter's
        // handle at its start (SpawnObject / AttachObject Part=) and shows it in onAlert, hides it in offAlert: the
        // blue / red lights on both sides. The state is entered again each frame while alerted, so it stays up.
        // (the local split screen: each player's own flag, the guards after that player; Job::BeginView shows the other
        // players' on their meters)
        bool alert = mateShown() ? actors.AlertedOn(&sly) : actors.AnyAlerted();
        if (std::getenv("SLY4_TEST_ALERT")) alert = true;   // (developers: the alert held)
        if (alert != hudAlert) {
            showAlert(hudShown, alert);
            hudAlert = alert;
            app.Trace("hud: alert %s", alert ? "on" : "off");
        }
        const bool power = sly.PowerBarShown();
        if (power != hudPower) {
            world::Hud3D_SetMeterPowerShown(hudShown, power);
            hudPower = power;
            app.Trace("hud: power bar %s (power %.0f / %.0f)", power ? "shown" : "hidden", sly.Power(), sly.PowerMax());
        }
    }
    // the boss's meter (the ElJefe HUD, the tiger: FUN_00369d14(entity, "ElJefe") binds it to his health;
    // its bar ran its own UV scroll, a red wedge at full health)
    if (eljefe.Active()) easeMeter("ElJefe", eljefe.Health(), eljefe.HealthMax(), dt, bossHealth);
    else bossHealth = -1;
}

// the meter's alert object (its LifetimeScript: start's SpawnObject Def= object=HMAlert, AttachObject Part= for it; the
// onAlert / offAlert states' SetVisible on that object) on the meter's part, or taken off
void Job::Impl::showAlert(const std::string& hud, bool on) {
    const ape::Hud* h = ape::Hud_Find(hud);
    if (!h || h->lifetime.empty()) return;
    const ape::XmbNode d = level ? level->Directors().Def(h->lifetime) : ape::XmbNode{};
    if (!d) return;
    // the object onAlert / offAlert set visible at their start (HMAlert), then what the start state spawns as it and
    // where it attaches it
    std::string object, geom, part;
    bool visible = false;
    auto forActions = [&](auto&& f) {
        for (ape::XmbNode st = d.FirstChild("state"); st; st = st.NextSibling("state"))
            for (ape::XmbNode te = st.FirstChild("TimeEvent"); te; te = te.NextSibling("TimeEvent")) {
                float time = 0;
                te.GetFloat(ape::HashName("time"), &time, 0);
                for (ape::XmbNode a = te.FirstChild(); a; a = a.NextSibling()) f(attr(st, "Name"), time, a);
            }
    };
    forActions([&](const std::string& state, float time, const ape::XmbNode& a) {
        if (state == (on ? "onAlert" : "offAlert") && time == 0 && a.NameHash() == ape::HashName("SetVisible") && object.empty()) {
            object = attr(a, "object");
            int v = 0;
            a.GetInt(ape::HashName("visible"), &v, 0);
            visible = v != 0;
        }
    });
    forActions([&](const std::string& state, float, const ape::XmbNode& a) {
        if (state != "start" || object.empty() || attr(a, "object") != object) return;
        if (a.NameHash() == ape::HashName("SpawnObject")) geom = attr(a, "Def");
        if (a.NameHash() == ape::HashName("AttachObject")) part = attr(a, "Part");
    });
    if (part.empty() || geom.empty()) return;
    if (hud == hudShown) {
        if (!alertPart.empty() && alertPart != part) world::Hud3D_SetFace(hudShown, alertPart, "");
        alertPart = part;
    }
    world::Hud3D_SetFace(hud, part, visible ? geom : std::string());
}

int Job::Impl::entityOf(ape::Director& d, const std::string& name) {
    if (name.empty()) return -1;
    const int bound = d.Object(name);
    if (bound >= 0) return bound;
    if (ape::HashName(name) == ape::HashName("Camera_Default")) return 0;
    if (world::Entity* e = w().Find(name)) return e->id;
    if (name.starts_with("INST_")) return adoptIProp(name);
    // a definition's EntityChild without nameOverride carries its Name as its own (FUN_000c9ab8 copies Name /
    // nameOverride into the child record): BentleyBombGround_DestroyGrate's MapEntityToVar Entity="PARFloorGrateA" is
    // the grate frame's child (ours names it PARFloorGrateA_NN)
    const uint32_t h = ape::HashName(name);
    for (const auto& e : w().Entities())
        if (e->entityChild && e->def && ape::HashName(e->def->name) == h) return e->id;
    return -1;
}

// FUN_00435728 (idle: the task's start and the progress back at 0): each entity's IdleAnim looped, else its clip held
// at its first frame (speed 0); FUN_00435998 (the progress leaving 0): the clips at speed 0. Both blend over 0.25 s.
void Job::Impl::mashPlay(bool idle) {
    for (const Mash::Entry& e : mash.entries) {
        const bool useIdle = idle && !e.idle.empty();
        const std::string& clip = useIdle ? e.idle : e.anim;
        if (clip.empty()) continue;
        const float speed = useIdle ? 1.0f : 0.0f;
        if (e.id == 0) {
            cinematic = true;
            cameraEase.reset();
            if (!w().PlayCamera(clip, speed, 0.25f)) app.Trace("mash: camera animation %s not found", clip.c_str());
        } else if (world::Entity* ent = w().Get(e.id); ent && e.id > 0) {
            if (!w().PlayAnim(*ent, clip, speed, 0.25f, useIdle ? world::EndState::Loop : world::EndState::Hold, true))
                app.Trace("mash: animation %s on %s not found", clip.c_str(), ent->name.c_str());
        }
    }
}

// FUN_000dc550 / FUN_00276a20: the clips' normalized time (their root motion follows: the IGC actors extract it)
void Job::Impl::mashSet(float fraction) {
    for (const Mash::Entry& e : mash.entries) {
        if (e.anim.empty()) continue;
        world::AnimPlayer* p = nullptr;
        if (e.id == 0) p = &w().Camera().anim;
        else if (world::Entity* ent = w().Get(e.id); ent && e.id > 0) p = &ent->player;
        if (!p || !p->clip || p->speed != 0) continue;
        p->time = fraction * p->clip->duration;
        p->done = false;
    }
}

// FUN_00435b50 (the task's update)
void Job::Impl::updateMash(float dt, bool pressed) {
    Mash& m = mash;
    if (m.timeout >= 0) {
        m.elapsed += dt;
        if (m.timeout <= m.elapsed) {
            m.active = false;
            app.Trace("mash: time limit (progress %.2f)", m.progress);
            return;
        }
    }
    const bool settled = m.length < 0 || m.t >= m.length;   // FUN_004a0c30
    if (pressed) {
        m.from = m.progress;
        m.to = std::min(m.progress + m.step, m.max);
        m.t = 0, m.length = m.step;
    } else if (settled && m.progress > 0) {
        // (falls back over `progress` seconds of the interpolator's time, which runs h_3eec218c times as fast)
        m.from = m.progress;
        m.to = 0;
        m.t = 0, m.length = m.progress;
    }
    const float before = m.progress;
    float value = before;
    if (!(m.length < 0 || m.t >= m.length)) {
        const float scale = m.to < m.progress ? m.decay : 1.0f;
        m.t = m.length <= 0 ? 0 : std::min(m.t + dt * scale, m.length);
        const float f = m.length <= 0 ? 0 : m.t / m.length;
        value = (1 - f) * m.from + f * m.to;
    }
    value = std::clamp(value, 0.0f, m.max);
    const float delta = value - before;
    m.progress = value;
    if (before == 0 && delta != 0) mashPlay(false);
    if (delta != 0 && m.max > 0) mashSet(value / m.max);
    if (delta != 0 && value == 0) mashPlay(true);
    if (m.max <= m.to) {
        m.active = false;
        app.Trace("mash: done (progress %.2f)", m.progress);
    }
}

// the episode's masks and bottles in this level (game/collectibles.h), through the level's spawners
void Job::Impl::startCollectibles() {
    std::vector<std::string> names;
    for (const hp::Instance& in : w().Scene().instances)
        if (spawners.Has(in.nameHash)) names.push_back(in.name);
    Collectibles::Host h;
    h.world = &w();
    h.collision = &sly;
    h.tuning = &app.GameTuning();
    h.loot = &loot;
    h.nav = &nav;
    Impl* self = this;
    h.spawn = [self](const std::string& spawner) {
        self->enableSpawner(spawner, true);
        return self->spawners.Entity(ape::HashName(spawner));
    };
    h.trace = [self](const std::string& line) { self->app.Trace("%s", line.c_str()); };
    h.treasures = job.empty();   // (free roam: the hub between the jobs)
    // the treasure heist's spawner reads, its stop and the lost item's removal
    h.spawned = [self](const std::string& spawner) { return self->spawners.Entity(ape::HashName(spawner)); };
    h.spawnerOff = [self](const std::string& spawner) { self->spawners.Deactivate(spawner); };
    h.busy = [self] { return self->fullScreenMoment() || self->messageBox; };
    h.messageBox = [self](const std::string& msg, const std::string& buttons) {
        // (FUN_00489a80 refuses while its box HUD is busy; RPCS3 build/ref/h2 set the flag and showed none)
        if (self->messageBox || self->fullScreenMoment()) {
            self->app.Trace("message box %s: not shown (busy)", msg.c_str());
            return;
        }
        self->owner->MessageBox(msg, buttons);
    };
    h.remove = [self](int id) {
        if (const world::Entity* entity = self->w().Get(id)) {
            self->sly.RemoveProp(entity->name);
            self->w().Remove(id);
        }
    };
    // (P1) the dynamic items' award and approach anchor
    h.coins = [](int n) { progress::AddCoins(n); };
    h.heal = [self](const Player* who, int health) {
        if (who == &self->sly) self->sly.SetHealth(self->sly.Health() + float(health));
        else for (const auto& mate : self->mates)
            if (mate && who == &mate->p) mate->p.SetHealth(mate->p.Health() + float(health));
    };
    h.collected = [self](const std::string& def) { self->goals.Event("collect", "", def); };
    h.playerBone = [](const Player* who, const std::string& bone, float out[3]) {
        if (!who || who->Dead()) return false;
        if (who->BoneWorld(bone, out)) return true;
        const float* p = who->Position();   // (no such bone: the character's root)
        out[0] = p[0], out[1] = p[1], out[2] = p[2];
        return true;
    };
    h.unit = [self] { return self->level->Random().Unit(); };
    // FUN_002e58c8: the profile's first mask (notify bit 8, "MaskExtras") asks whether to see the Extras; Yes
    // (FUN_002e7694) closes the box and opens the pause menu's Extras page (GameApp state 0xd)
    h.firstMask = [self] {
        GameApp* app = &self->app;
        self->owner->AskBox("$STR_NOTIFY_FIRST_MASK", "$BUTTON_X $STR_YES $BUTTON_CIRCLE $STR_NO", [app] { app->RequestPauseExtras(); });
    };
    h.collectScript = [self](const std::string& script, const Player* who, int item, int source, int value) {
        std::map<uint32_t, int> bind{{ape::HashName("Player"), who && who->EntityId() >= 0 ? who->EntityId() : self->player},
                                     {ape::HashName("Pickpocketee"), source}, {ape::HashName("Item"), item}};
        std::map<uint32_t, int> ints;
        if (value > 0) ints[ape::HashName("MonetaryValue")] = value;
        self->level->Directors().Start(script, {}, nullptr, &bind, nullptr, ape::Director_OneShotFlag, &ints);
        self->app.Trace("collect script %s", script.c_str());
    };
    collectibles.Start(std::move(h), levelName, names);
    // FUN_00491730 makes the heist object for a hub level (its registry entry's +0x15c4 bit 27): here, a level
    // whose scripts have MGReturnTreasure_Lifetime, in free roam (the only time a treasure can be taken)
    TreasureHeist::Host th;
    th.world = &w();
    th.directors = &level->Directors();
    th.tuning = &app.GameTuning();
    th.trace = [self](const std::string& line) { self->app.Trace("%s", line.c_str()); };
    th.destroy = [self](int id) { self->collectibles.TreasureLost(id); };
    th.deliver = [self](int id, const Player* who) { self->collectibles.DeliverTreasure(id, who); };
    if (job.empty()) heist.Start(std::move(th));
}

// a level iProp (GINS INST_PrisonCageA1, INST_BridgeCollapseA1 ...) taken over by its entity definition (the one whose
// objDefName / objInstName is the instance's geometry) the first time a script names it: its clips and visibility
// the iProps whose definition's lifetime acts on its "spawn" (ScorchMarkA_Lifetime's scorch mark ...): the
// original's iProps are entities from the level's start and their lifetimes get "spawn"; one without that state only
// waits for events (PlankAA_Lifetime's damage1), and those are adopted when a script first names them
void Job::Impl::startIPropLifetimes() {
    readIPropDefs();
    std::vector<std::string> names;
    for (const hp::Instance& in : w().Scene().instances) {
        if (in.kind != "GINS") continue;
        const bool breakable = (in.flags & 1) && breakableGeoms.contains(in.defHash);
        // a placed prefab instance (GINS without the 0x400 iProp bit) whose instance record carries EntityChildren
        // is adopted too: FUN_000cc920 spawns those children from the parent entity's record, onto its bones (England
        // Village's INST_ENShipA1 / A3: the episode safe INST_Safe1, a catapult, a dart target, an arrow bucket). No other
        // hub or hideout has one.
        const bool iProp = (in.flags & 0x400) || ((in.flags & 0x10) && instanceRecord(in.name).FirstChild("EntityChildren"));
        if (!breakable && (!iProp || !in.name.starts_with("INST_"))) continue;
        const auto def = iPropDefs.find(in.defHash);
        const world::EntityDef* ed = def == iPropDefs.end() ? nullptr : w().Def(def->second);
        if (!ed || ed->lifetime.empty() || w().Find(in.name)) continue;
        const ape::XmbNode life = level->Directors().Def(ed->lifetime);
        bool spawn = false;
        for (auto st = life ? life.FirstChild("state") : ape::XmbNode(); st && !spawn; st = st.NextSibling("state"))
            spawn = ape::HashName(attr(st, "Name")) == ape::HashName("spawn");
        if (spawn) names.push_back(in.name);
    }
    for (const std::string& n : names) adoptIProp(n);
    app.Trace("iProps with a spawn lifetime: %zu", names.size());
    loadSafes();
    loadSpringboards();
    // the barrel dispensers (the entity class h_b47d3a95: PARBarrelDispenserA; game/carry.cpp)
    for (const auto& e : w().Entities())
        if (e && e->def && e->def->node && e->def->node.NameHash() == 0xb47d3a95u) actors.AddDispenser(e->id);
}

void Job::Impl::readIPropDefs() {
    if (!iPropDefsRead) {
        iPropDefsRead = true;
        for (const ape::XmblDocument* doc : level->EntityDocs())
            for (auto root = doc->Root(0); root; root = root.NextSibling())
                for (auto defs = root.FirstChild("Defs"); defs; defs = defs.NextSibling("Defs"))
                    for (auto d = defs.FirstChild(); d; d = d.NextSibling())
                        for (const char* key : {"objDefName", "objInstName"})
                            if (const char* g = d.GetString(key); g && *g && !attr(d, "Name").empty())
                                iPropDefs.emplace(ape::HashName(g), attr(d, "Name"));
    }
}

int Job::Impl::adoptIProp(const std::string& name) {
    readIPropDefs();
    const hp::Level& scene = w().Scene();
    const auto it = scene.instanceByName.find(ape::HashName(name));
    if (it == scene.instanceByName.end()) return -1;
    const hp::Instance& in = scene.instances[size_t(it->second)];
    const auto def = iPropDefs.find(in.defHash);
    // a placed prefab (CraneA's objInstName STATIC_CraneA) was expanded as static copies at the level's start
    // (World::ExpandPrefabs): adopted, the entity draws it and the static copy goes (as the hideout's mannequins); before,
    // both drew: the crane's IGC collapse / its CraneA_Idle_Down never showed over the standing copy
    const int statics = w().SetPrefabPartVisible(name, {}, false);
    world::Entity* e = w().Adopt(name, def == iPropDefs.end() ? std::string() : def->second);
    if (!e) return -1;
    if (!e->def->animSet.empty()) e->animSet = w().FindAnimSet(e->def->animSet);
    // its instance record's own EntityChildren (FUN_000cc920 -> FUN_000c9ab8): England Village's airship
    // INST_ENShipA1 carries the episode's safe INST_Safe1 (found no placed safe), INST_ENCatapultA12 and
    // INST_TargetDartA04 on its Static_Part* bones
    if (const ape::XmbNode rec = instanceRecord(name); rec && rec.FirstChild("EntityChildren")) {
        const int id = e->id;
        w().SpawnChildren(*e, rec);
        for (int c : w().EntityChildren(id))
            if (const world::Entity* ch = w().Get(c)) app.Trace("iProp %s child %s (%s)", name.c_str(), ch->name.c_str(), ch->def->name.c_str());
        e = w().Get(id);
        if (!e) return -1;
    }
    app.Trace("iProp %s adopted (%s)%s", name.c_str(), def == iPropDefs.end() ? "no definition" : def->second.c_str(),
              statics > 0 ? (", " + std::to_string(statics) + " static parts replaced").c_str() : "");
    return e->id;
}

ape::XmbNode Job::Impl::instanceRecord(const std::string& name) {
    if (!instanceRecordsRead) {
        instanceRecordsRead = true;
        for (const ape::XmblDocument* doc : level->EntityDocs())
            for (auto root = doc->Root(0); root; root = root.NextSibling())
                for (auto ins = root.FirstChild("instances"); ins; ins = ins.NextSibling("instances"))
                    for (auto it = ins.FirstChild(); it; it = it.NextSibling())
                        if (const std::string n = attr(it, "Name"); !n.empty()) instanceRecords.try_emplace(ape::HashName(n), it);
    }
    const auto it = instanceRecords.find(ape::HashName(name));
    return it == instanceRecords.end() ? ape::XmbNode() : it->second;
}

// the level's springboards (game/springboards.h): the original's iProps are entities from the level's start, so
// each placed Springboard (no "spawn" state in their lifetimes: only "activate") is adopted here, its <name>_Bounce clip
// and keyframed ColPart then follow it; the spawners' ones (Japan Village's DrumTrampolineA) are entities already
void Job::Impl::loadSpringboards() {
    size_t n = 0;
    for (const hp::Instance& in : w().Scene().instances) {
        if (in.kind != "GINS" || !(in.flags & 0x400) || !in.name.starts_with("INST_") || w().Find(in.name)) continue;
        const auto def = iPropDefs.find(in.defHash);
        const world::EntityDef* ed = def == iPropDefs.end() ? nullptr : w().Def(def->second);
        if (ed && ed->node && ed->node.NameHash() == Springboards::kClass && adoptIProp(in.name) >= 0) ++n;
    }
    // each one's collision is its own <ColPart>s (the entity's +0x184 list, FUN_001be078 tests the first): PlaceProps gives
    // them only to the level's own instances (flags bit 0), so IceAge Village's MushroomBounceA / IAClothTrampolineA /
    // IACatapultA / IADinoBelly placements had none (the player fell through onto the ground)
    size_t bodies = 0;
    for (const auto& e : w().Entities())
        if (e && e->def && e->def->node && e->def->node.NameHash() == Springboards::kClass) {
            if (sly.EntityBody(e->name) == bphys::kNoBody && sly.AddColParts(w(), *e->def, e->world, e->name)) ++bodies;
            app.Trace("springboard %s (%s) at %.2f %.2f %.2f", e->name.c_str(), e->def->name.c_str(), e->world.at(0, 3),
                      e->world.at(1, 3), e->world.at(2, 3));
        }
    Springboards::Host h;
    h.world = &w();
    h.trace = [this](const std::string& line) { app.Trace("%s", line.c_str()); };
    h.instanceRecord = [this](const std::string& entity) {
        const uint32_t name = ape::HashName(entity);
        for (const ape::XmblDocument* doc : level->EntityDocs())
            for (auto root = doc->Root(0); root; root = root.NextSibling())
                for (auto ins = root.FirstChild("instances"); ins; ins = ins.NextSibling("instances"))
                    for (auto it = ins.FirstChild(); it; it = it.NextSibling())
                        if (ape::HashName(attr(it, "Name")) == name) return it;
        return ape::XmbNode();
    };
    springboards.Load(std::move(h));
    app.Trace("springboards adopted: %zu, collision added: %zu", n, bodies);
}

// the level's safes (game/safe.h) with the episode manager's binding (FUN_002df198): the use test FUN_002e74c8
// (the episode's bottles found >= its total DAT_00f64c24, which is not 0; else the box $SAFE_MESSAGE01), the state into
// the save's safe bits (FUN_002e7588), the start state from them (3: opened)
void Job::Impl::loadSafes() {
    // (the original's iProps are entities from the level's start: a safe whose lifetime has no "spawn" state -- England's
    // -- is adopted here too, as startIPropLifetimes adopts the ones that have)
    for (const hp::Instance& in : w().Scene().instances) {
        if (in.kind != "GINS" || !(in.flags & 0x400) || !in.name.starts_with("INST_") || w().Find(in.name)) continue;
        const auto def = iPropDefs.find(in.defHash);
        const world::EntityDef* ed = def == iPropDefs.end() ? nullptr : w().Def(def->second);
        if (ed && ed->node && ed->node.NameHash() == 0x0026b78du) adoptIProp(in.name);
    }
    const std::string episode = collectibles.Episode();
    auto bottles = [episode](int* total) {
        const progress::EpisodeInfo* ep = progress::Ready() && !episode.empty() ? progress::Data().Episode(episode) : nullptr;
        *total = ep ? ep->bottles : 0;
        int n = 0;
        if (ep)
            if (auto it = progress::Current().episodes.find(ep->id); it != progress::Current().episodes.end())
                for (uint32_t b = it->second.bottles; b; b &= b - 1) ++n;
        return n;
    };
    // developers only: SLY4_DEV_BOTTLES=1 gives this episode all its clue bottles at the level's start (the save in
    // memory: a test of the safe; never set in play)
    if (std::getenv("SLY4_DEV_BOTTLES") && !episode.empty())
        if (const progress::EpisodeInfo* ep = progress::Ready() ? progress::Data().Episode(episode) : nullptr) {
            for (int i = 0; i < ep->bottles; ++i) progress::CollectBottle(episode, i);
            app.Trace("dev: %d clue bottles given (%s)", ep->bottles, episode.c_str());
        }
    int opened = 0;
    if (!episode.empty() && progress::Ready())
        if (const progress::EpisodeInfo* ep = progress::Data().Episode(episode))
            if (auto it = progress::Current().episodes.find(ep->id); it != progress::Current().episodes.end()) opened = it->second.safe;
    Safes::Host h;
    Impl* self = this;
    h.world = &w();
    h.trace = [self](const std::string& l) { self->app.Trace("%s", l.c_str()); };
    h.unit = [self] { return self->level->Random().Unit(); };
    h.sound = [self](const std::string& sound) { self->app.PlaySound(sound.c_str()); };
    h.canOpen = [bottles] {
        int total = 0;
        const int n = bottles(&total);
        return total != 0 && n >= total;
    };
    h.refused = [self] { self->owner->MessageBox("$SAFE_MESSAGE01", "$BUTTON_X $STR_CONTINUE"); };
    h.spawn = [self](const std::string& def, const world::Mat4& at, int seat) {
        const Player* who = &self->sly;
        for (const auto& mt : self->mates)
            if (mt && mt->seat == seat) who = &mt->p;
        self->collectibles.SpawnDrops(def, 1, at, who);
    };
    h.openScript = [self](const std::string& script) {
        const ape::Director* d = self->level->Directors().Start(script, "open", nullptr, nullptr, nullptr, ape::Director_OneShotFlag);
        self->app.Trace("safe open script %s open%s", script.c_str(), d ? "" : " (no script)");
    };
    h.saveState = [episode](int state) {
        if (!episode.empty()) progress::SetSafe(episode, state);
    };
    // FUN_0048a088 (the AI held) and FUN_0048a03c / FUN_00489fa8: a treasure heist's carry paused (the Pause, its Timer
    // hidden: the dial's Timer is shown after this)
    h.holdWorld = [self](bool held) {
        self->safeHold = held;
        self->heist.Pause(held);
    };
    h.showUser = [self](int seat, bool visible) {
        int entity = self->player;
        for (const auto& mt : self->mates)
            if (mt && mt->seat == seat) entity = mt->entity;
        if (world::Entity* e = self->w().Get(entity)) self->w().SetVisible(*e, visible, true);
    };
    h.instanceRecord = [self](const std::string& entity) {
        const uint32_t name = ape::HashName(entity);
        for (const ape::XmblDocument* doc : self->level->EntityDocs())
            for (auto root = doc->Root(0); root; root = root.NextSibling())
                for (auto ins = root.FirstChild("instances"); ins; ins = ins.NextSibling("instances"))
                    for (auto it = ins.FirstChild(); it; it = it.NextSibling())
                        if (ape::HashName(attr(it, "Name")) == name) return it;
        return ape::XmbNode();
    };
    h.tiltRecentre = [] { motion::TiltRecentre(); };
    safes.Load(std::move(h), teleporters, opened == 3);
}

// a safe opened: the episode's safe state 3 ("disabled": opened, the save's), then the safe instance's open
// script (h_675c8395) in its "open" state, as the original's safe does (its GiveAward is the <Episode>Safe trophy's real
// award site). (play opens a safe through its dial, game/safe.h; this is the debug hook's shortcut)
bool Job::Impl::openSafe(const std::string& instance) {
    const auto it = safeOpenScripts.find(ape::HashName(instance));
    if (!collectibles.Episode().empty()) progress::SetSafe(collectibles.Episode(), 3);
    if (it == safeOpenScripts.end()) return false;
    const ape::Director* d = level->Directors().Start(it->second, "open", nullptr, nullptr, nullptr, ape::Director_OneShotFlag);
    app.Trace("safe %s opened: %s open%s", instance.c_str(), it->second.c_str(), d ? "" : " (no script)");
    return d != nullptr;
}

// an Item definition's attribute, through its FROM chain (SidingADebrisB FROM SidingADebrisA)
static float defFloat(world::World& w, const world::EntityDef* def, const char* name, float fallback) {
    for (int depth = 0; def && depth < 8; ++depth) {
        float v = 0;
        if (def->node.GetFloat(ape::HashName(name), &v, 0) == 0) return v;   // (0: found)
        const char* from = def->node.GetString("FROM");
        def = from ? w.Def(from) : nullptr;
    }
    return fallback;
}

void Job::Impl::spawnDebris(ape::Director& d, const ape::XmbNode& a) {
    world::Entity* ref = w().Get(d.Object(attr(a, "RefObject")));
    if (!ref) return;
    float impulse = 0, spread = 0;
    a.GetFloat(ape::HashName("impulse"), &impulse, 0);
    a.GetFloat(0x0863027au, &spread, 0);
    const float zero[3]{0, 0, 0};
    float offset[3], spin[3];
    a.GetVec3(ape::HashName("ImpulseOffset"), offset, zero);
    a.GetVec3(0x425e8628u, spin, zero);
    const float k = 3.14159265f / 180;
    const world::Mat4& R = ref->world;
    auto apply = [&R](const float p[3], float out[3]) {
        for (int i = 0; i < 3; ++i) out[i] = R.m[i] * p[0] + R.m[4 + i] * p[1] + R.m[8 + i] * p[2] + R.m[12 + i];
    };
    float origin[3];
    apply(offset, origin);
    ape::Rng& rng = level->Random();
    const float g = app.GameTuning().Float("Havok.Default.Gravity", -9.8f);
    for (ape::XmbNode c = a.FirstChild("Chunk"); c; c = c.NextSibling("Chunk")) {
        const std::string def = attr(c, "Def");
        float pos[3], rot[3];
        c.GetVec3(ape::HashName("OffsetPos"), pos, zero);
        c.GetVec3(ape::HashName("OffsetRot"), rot, zero);
        world::Mat4 where = R * world::Translate({pos[0], pos[1], pos[2]});
        if (rot[0] != 0 || rot[1] != 0 || rot[2] != 0) {
            auto axis = [](int ax, float r) {
                world::Mat4 q;
                const int i = (ax + 1) % 3, j = (ax + 2) % 3;
                q.at(i, i) = std::cos(r), q.at(i, j) = -std::sin(r), q.at(j, i) = std::sin(r), q.at(j, j) = std::cos(r);
                return q;
            };
            where = where * (axis(0, rot[0] * k) * axis(1, rot[1] * k) * axis(2, rot[2] * k));
        }
        world::Entity* e = w().Spawn(def, where);
        if (!e) continue;
        Debris b;
        b.entity = e->id;
        // (the impulse's size: impulse + (2 x spread) x u - spread, u the generator's [0, 1]; Mass turns it to speed)
        const float size = impulse + 2.0f * spread * rng.Unit() - spread;
        float dir[3]{where.m[12] - origin[0], where.m[13] - origin[1], where.m[14] - origin[2]};
        float len = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
        if (len < 1e-5f && std::fabs(size) >= 1e-5f) {
            for (float& v : dir) v = rng.Unit() * 2.0f - 1.0f;
            len = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
        }
        const float mass = std::max(0.001f, defFloat(w(), e->def, "Mass", 1.0f));
        if (len > 1e-5f)
            for (int i = 0; i < 3; ++i) b.vel[i] = dir[i] / len * size / mass;
        for (int i = 0; i < 3; ++i) b.spin[i] = (rng.Unit() * 2.0f - 1.0f) * spin[i] * k;
        b.life = defFloat(w(), e->def, "LifetimeMax", 3.0f);
        b.fade = defFloat(w(), e->def, "fadeOutTime", 0.0f);
        b.gravity = g * defFloat(w(), e->def, "GravityScalar", 1.0f);
        if (defFloat(w(), e->def, "NoCollide", 0.0f) == 0.0f)
            b.body = sly.LaunchItem(*e, {b.vel[0], b.vel[1], b.vel[2]}, {b.spin[0], b.spin[1], b.spin[2]});
        e->lifeRemaining = -1;   // (this list removes it)
        debris.push_back(b);
        if (std::getenv("SLY4_DEBRIS_DEBUG"))   // (developers: each chunk's start)
            app.Trace("debris %s at %.2f %.2f %.2f speed %.2f %.2f %.2f (%s)", def.c_str(), where.m[12], where.m[13],
                      where.m[14], b.vel[0], b.vel[1], b.vel[2], b.body != bphys::kNoBody ? "rigid body" : "free flight");
    }
}

void Job::Impl::debrisUpdate(float dt) {
    for (size_t i = 0; i < debris.size();) {
        Debris& b = debris[i];
        world::Entity* e = w().Get(b.entity);
        b.age += dt;
        if (!e || b.age >= b.life) {
            sly.RemoveItemBody(b.body);
            if (e) w().Remove(b.entity);
            debris.erase(debris.begin() + long(i));
            continue;
        }
        if (b.fade > 0 && b.life - b.age < b.fade) w().SetAlpha(*e, std::max(0.0f, (b.life - b.age) / b.fade));
        if (sly.UpdateItemTransform(w(), *e, b.body)) {
            ++i;
            continue;
        }
        // (NoCollide chunks: a free flight; the speed changes by gravity after the move, as the player's)
        world::Mat4 m = e->world;
        for (int a = 0; a < 3; ++a) m.m[12 + a] += b.vel[a] * dt;
        b.vel[1] += b.gravity * dt;
        auto axis = [](int ax, float r) {
            world::Mat4 q;
            const int x = (ax + 1) % 3, y = (ax + 2) % 3;
            q.at(x, x) = std::cos(r), q.at(x, y) = -std::sin(r), q.at(y, x) = std::sin(r), q.at(y, y) = std::cos(r);
            return q;
        };
        const world::Mat4 turn = axis(0, b.spin[0] * dt) * axis(1, b.spin[1] * dt) * axis(2, b.spin[2] * dt);
        world::Mat4 r = m;
        r.m[12] = r.m[13] = r.m[14] = 0;
        r = turn * r;
        r.m[12] = m.m[12], r.m[13] = m.m[13], r.m[14] = m.m[14];
        w().SetTransform(*e, r);
        ++i;
    }
}

// EntityComp.Binocucom.Shoot.* are not in Tuning.xmb: the EBOOT's defaults (FUN_0019fed0) read in RPCS3's
// memory (build/ref/dart1: the vars + 0x48: Offset (0, -0.25, 0.05), DistDefault 50, Mode 0, TrackAngleMax 15,
// TrackDistMax 150)
static constexpr float kShootOffset[3]{0.0f, -0.25f, 0.05f}, kShootDist = 50.0f;

// the binocucom's shot (FUN_0013fe78, group-3 state 0 -> 1): R1 held with BinocShoot and a projectile of the
// component the character may use (FUN_002a11d8: the last whose ability it has) fires it from the view, offset by
// EntityComp.Binocucom.Shoot.Offset in the view's frame, at the view's centre (the first solid surface within
// Shoot.DistDefault, else the point that far); then the shot's interval before the next
bool Job::Impl::bicomShoot(const float eye[3], const float fwd[3], float fovDeg, bool fire) {
    (void)fovDeg;
    return bicomShoot(sly, bicomShots, bicomReload, eye, fwd, fire);
}

bool Job::Impl::bicomShoot(Player& who, const std::vector<BicomShot>& shots, float& reload, const float eye[3], const float fwd[3], bool fire) {
    if (!who.HasAbility("BinocShoot")) return false;
    const BicomShot* shot = nullptr;
    for (const BicomShot& b : shots)
        if (b.ability.empty() || who.HasAbility(b.ability)) shot = &b;
    if (!shot) return false;
    if (reload > 0 || !fire) return true;
    const Tuning& t = app.GameTuning();
    const auto off = t.Has("EntityComp.Binocucom.Shoot.Offset") ? t.Vec3("EntityComp.Binocucom.Shoot.Offset")
                                                                    : std::array<float, 3>{kShootOffset[0], kShootOffset[1], kShootOffset[2]};
    const float dist = t.Float("EntityComp.Binocucom.Shoot.DistDefault", kShootDist);
    // the view's frame: x right, y up, z back (the view looks down -z)
    float x[3]{-fwd[2], 0, fwd[0]};
    const float xl = std::hypot(x[0], x[2]);
    if (xl < 1e-5f) return true;
    x[0] /= xl, x[2] /= xl;
    const float y[3]{x[1] * fwd[2] - x[2] * fwd[1], x[2] * fwd[0] - x[0] * fwd[2], x[0] * fwd[1] - x[1] * fwd[0]};
    float from[3], aim[3], far[3];
    for (int k = 0; k < 3; ++k) {
        from[k] = eye[k] + x[k] * off[0] + y[k] * off[1] - fwd[k] * off[2];
        far[k] = eye[k] + fwd[k] * dist;
    }
    float frac = 1, n[3];
    if (!who.RayHit(eye, far, &frac, n)) frac = 1;
    for (int k = 0; k < 3; ++k) aim[k] = eye[k] + fwd[k] * dist * frac;
    const float dir[3]{aim[0] - from[0], aim[1] - from[1], aim[2] - from[2]};
    if (this->shots.Fire(shot->def, from, dir, 0, true) < 0) return true;
    app.PlaySound(".Bentley_ADP_Shoot");
    reload = shot->interval;
    return true;
}

// <FireProjectile ProjectileDef speed LaunchAngle RefObject OFFSET/> fires from OFFSET in the reference object's frame.
// FUN_00078540 builds Qy * Qz * Qx from LaunchAngle. Apply those rotations to the local forward vector.
void Job::Impl::fireProjectile(ape::Director& d, const ape::XmbNode& a) {
    const int ref = d.Object(attr(a, "RefObject"));
    world::Entity* e = w().Get(ref);
    if (!e) return;
    const float zero[3]{0, 0, 0};
    float off[3], ang[3], speed = 0;
    a.GetVec3(ape::HashName("OFFSET"), off, zero);
    a.GetVec3(ape::HashName("LaunchAngle"), ang, zero);
    a.GetFloat(ape::HashName("speed"), &speed, 0);
    const world::Mat4& R = e->world;
    float from[3];
    for (int i = 0; i < 3; ++i) from[i] = R.m[i] * off[0] + R.m[4 + i] * off[1] + R.m[8 + i] * off[2] + R.m[12 + i];
    constexpr float radiansPerDegree = 3.14159265f / 180;
    const float pitch = ang[0] * radiansPerDegree;
    const float yaw = ang[1] * radiansPerDegree;
    const float roll = ang[2] * radiansPerDegree;
    const float sinPitch = std::sin(pitch);
    const float x = sinPitch * std::sin(roll);
    const float y = -sinPitch * std::cos(roll);
    const float z = std::cos(pitch);
    const float cosYaw = std::cos(yaw);
    const float sinYaw = std::sin(yaw);
    const float local[3]{cosYaw * x + sinYaw * z, y, cosYaw * z - sinYaw * x};
    float dir[3];
    for (int i = 0; i < 3; ++i) dir[i] = R.m[i] * local[0] + R.m[4 + i] * local[1] + R.m[8 + i] * local[2];
    shots.Fire(attr(a, "ProjectileDef"), from, dir, speed, ref == player || mates.end() != std::find_if(mates.begin(), mates.end(), [&](const std::unique_ptr<Mate>& m) { return m && m->entity == ref; }));
}

// <Blast RadiusMax Damage impulse RefObject/> (the explosive dart's "destroy"): the actors within RadiusMax
// of the object take Damage
void Job::Impl::blast(ape::Director& d, const ape::XmbNode& a) {
    world::Entity* e = w().Get(d.Object(attr(a, "RefObject")));
    if (!e) return;
    float r = 0, damage = 0;
    a.GetFloat(ape::HashName("RadiusMax"), &r, 0);
    a.GetFloat(ape::HashName("Damage"), &damage, 0);
    Player::HitVolume v;
    v.shape = AttackDef::Sphere;
    for (int i = 0; i < 3; ++i) v.centre[i] = e->world.m[12 + i];
    v.radius = r;
    v.damage = damage;
    v.id = 0;
    v.multiHit = true;
    const int n = actors.Hit(v, nullptr, 0, Actors::PropDamage::Blast);
    app.Trace("blast at %.2f %.2f %.2f radius %.1f damage %.0f: %d hit", v.centre[0], v.centre[1], v.centre[2], r, damage, n);
    // FUN_000e1c28 sends the blast (vf 0x154) to every gameplay entity whose body is within RadiusMax of the
    // centre -- the player characters too: the gas crates' and drums' poison (their lifetimes' Blast ReactType="poison"
    // Damage 5). The distance is to the body's centre (rigid body +0x120), flat when h_b38e5179 is set; the ReactType
    // picks the reaction. (The action's owner, FUN_0006e1bc's This +0x118 when +0x114 is 0x02235c33, spares its own
    // team; a lifetime's Blast has none.)
    bool flat = false;
    a.GetBool(0xb38e5179u, &flat, false);
    using DT = Player::DamageType;
    const uint32_t react = ape::HashName(attr(a, "ReactType"));
    const DT type = react == ape::HashName("poison") ? DT::Poison : react == ape::HashName("fire") ? DT::Fire :
                    react == ape::HashName("electric") ? DT::Electric : react == ape::HashName("ice") ? DT::Ice : DT::Impact;
    // the owner: FUN_000e1c28 skips the bodies whose collision group (filter info >> 16) is the info's +0x64,
    // the director's This character's own group (a character's attack script: Murray's ThunderFlop_FX Blast no longer
    // hurts Murray; RPCS3 tf2: 150 HP before and after the landing, ours lost 50 and was knocked out of TFlop_Land,
    // which also lost Attack_Smash_Finish's RCameraShake). The local split screen's players are one team: a player's
    // own blast spares all of them (retail has one player)
    const int owner = d.Object("This");
    const bool playerOwned = owner >= 0 && (owner == player || std::any_of(mates.begin(), mates.end(), [&](const std::unique_ptr<Mate>& m) {
        return m && m->entity == owner;
    }));
    auto hurt = [&](Player& p) {
        if (playerOwned) return;
        if (p.Dead() || dbg::Invincible() || damage <= 0) return;
        const float* f = p.Position();
        const float c[3]{f[0], f[1] + Player::kHeight * 0.5f, f[2]};
        const float dx = c[0] - v.centre[0], dy = flat ? 0.0f : c[1] - v.centre[1], dz = c[2] - v.centre[2];
        if (dx * dx + dy * dy + dz * dz > r * r) return;
        if (p.Damage(damage, v.centre, type)) app.Trace("blast hurt a player: health %.0f", p.Health());
    };
    hurt(sly);
    for (const auto& m : mates)
        if (m && !m->hidden) hurt(m->p);
}

static bool propPartFrame(world::World& w, const world::Entity& e, const std::string& part, world::Mat4& out, int* renderPart = nullptr) {
    const uint32_t hash = ape::HashName(part);
    if (e.skeleton)
        for (size_t i = 0; i < std::min(e.skeleton->bones.size(), e.model.size()); ++i)
            if (ape::HashName(world::UnqualifiedBoneName(e.skeleton->bones[i])) == hash) {
                out = e.world * e.model[i];
                return true;
            }
    const auto& scene = w.Scene();
    const auto* render = w.Render();
    if (!render) return false;
    for (size_t i = 0; i < e.parts.size(); ++i) {
        const world::Part& p = e.parts[i];
        if (p.instance < 0 || size_t(p.instance) >= render->instances.size()) continue;
        const auto& inst = render->instances[size_t(p.instance)];
        if (inst.nameHash == hash || (inst.sceneIndex >= 0 && scene.instances[size_t(inst.sceneIndex)].defHash == hash)) {
            out = inst.world;
            if (renderPart) *renderPart = int(i);
            return true;
        }
    }
    // A prefab can use empty geometries as attachment points. They still
    // have a scene frame when there is no corresponding render instance.
    const hp::Instance* placement = w.Instance(e.name);
    if (!placement) return false;
    const auto root = scene.instanceByName.find(placement->defHash);
    if (root == scene.instanceByName.end()) return false;
    for (const hp::Instance& point : scene.instances) {
        if (point.nameHash != hash && point.defHash != hash) continue;
        for (int parent = point.parent; parent >= 0; parent = scene.instances[size_t(parent)].parent) {
            if (parent != root->second) continue;
            out = e.world * w.InstanceWorld(scene.instances[size_t(parent)]).inverse() * w.InstanceWorld(point);
            return true;
        }
    }
    return false;
}

bool Job::Impl::action(ape::Director& d, const ape::XmbNode& a) {
    using namespace act;
    const uint32_t k = a.NameHash();
    if (k == 0xfd97e64du) return talkBoxes(d, a);
    if (k == 0x780316bbu) {   // (a talk line: its clips on the screens' actors; the sound and text are Cinematics')
        bicom.TalkLine(attr(a, "SubtitleType"), attr(a, 0x9518f698u), attr(a, 0x4897260du));
    }
    if (cine.Action(d, a)) return true;
    if (const char* part = a.GetString("Part"); part && *part && k == ape::HashName("SpawnEntity")) {
        const world::Entity* source = w().Get(d.Object(attr(a, "RefObject")));
        world::Mat4 frame;
        if (source && propPartFrame(w(), *source, part, frame)) {
            float offset[3]{};
            const float zero[3]{};
            a.GetVec3(ape::HashName("OffsetPos"), offset, zero);
            frame = frame * world::Translate({offset[0], offset[1], offset[2]});
            const std::string object = attr(a, "object"), def = attr(a, "EntityDefName");
            if (world::Entity* e = w().Spawn(def, frame, attr(a, "entityName"), object)) {
                if (d.ownSpawns >= 2) d.spawned.push_back(e->id);
                if (!object.empty()) {
                    const uint32_t slot = ape::HashName(object);
                    d.objects[slot] = e->id;
                    for (ape::Director* other : level->Directors().All())
                        if (auto i = other->objects.find(slot); i != other->objects.end() && i->second < 0) i->second = e->id;
                }
                if (std::getenv("SLY4_DEBRIS_DEBUG"))
                    app.Trace("piece %s from %s at %.2f %.2f %.2f", def.c_str(), part, frame.m[12], frame.m[13], frame.m[14]);
            }
            return true;
        }
    }
    if (const char* part = a.GetString("Part"); part && *part && k == ape::HashName("AttachObject")) {
        world::Actions_Run(d, a);
        world::Entity* object = w().Get(d.Object(attr(a, "object")));
        const world::Entity* target = w().Get(d.Object(attr(a, "target")));
        // The shared action resolves bones and instance names. A prefab part
        // can also be named by its geometry definition.
        if (object && target && object->attachBone < 0 && object->attachPart < 0 && !a.GetString("LOCATOR")) {
            world::Mat4 frame;
            int renderPart = -1;
            if (propPartFrame(w(), *target, part, frame, &renderPart)) {
                object->attachPart = renderPart;
                if (renderPart < 0) object->attachLocal = target->world.inverse() * frame * object->attachLocal;
            }
        }
        return true;
    }
    if (k == ape::HashName("SpawnObject")) {
        // The authored HideDef spawn makes a distinct queryable spline. The
        // placed iProp splines already have their own collision-part bindings.
        bool hideSource = false;
        a.GetBool(ape::HashName("HideDef"), &hideSource, false);
        const char* definition = a.GetString("Def");
        const auto* source = definition && hideSource ? w().Instance(definition) : nullptr;
        if (source && source->kind == "SPIS") {
            const std::string slot = attr(a, "object");
            const int previous = d.Object(slot);
            world::Actions_Run(d, a);
            const int entity = d.Object(slot);
            if (entity != previous && climbs.AddScriptSpline(w(), *source, entity) && std::getenv("SLY4_CLIMB_DEBUG"))
                app.Trace("script climb %s from %s", slot.c_str(), definition);
            return true;
        }
    }
    if (k == 0x261ae896u) {   // SpawnDebris
        spawnDebris(d, a);
        return true;
    }
    if (k == 0x986c30aau) {   // FUN_00098ea4: throw coins / health from an authored spawn group
        const auto* source = w().Get(entityOf(d, attr(a, "AncestorHm")));
        if (source && w().Get(player)) {
            const Player* collector = &sly;
            for (const auto& mate : mates) {
                if (!mate || mate->hidden || mate->p.Dead()) continue;
                const auto distance = [&](const Player& p) {
                    const float* pos = p.Position();
                    return std::hypot(pos[0] - source->world.at(0, 3), pos[1] - source->world.at(1, 3),
                                      pos[2] - source->world.at(2, 3));
                };
                if (collector->Dead() || distance(mate->p) < distance(*collector)) collector = &mate->p;
            }
            collectibles.ThrowLoot(*source, a, *collector, level->Random());
        }
        return true;
    }
    if (k == ape::HashName("FireProjectile")) {
        fireProjectile(d, a);
        return true;
    }
    if (k == ape::HashName("Blast")) {
        blast(d, a);
        return true;
    }
    if (k == 0x5da7e559u) {
        // FUN_000774d8 evaluates the authored intensity ramp on the lifetime's clock.
        const world::Entity* light = w().Get(d.Object(attr(a, "object")));
        if (!light) return true;
        float from = -1, to = -1, duration = 0;
        a.GetFloat(ape::HashName("FROM"), &from, -1);
        a.GetFloat(ape::HashName("To"), &to, -1);
        a.GetFloat(ape::HashName("duration"), &duration, 0);
        if (to < 0) return true;
        const float value = duration >= 1e-5f && d.time < duration ? std::lerp(from, to, d.time / duration) : to;
        const float intensity = std::sqrt(std::max(0.0f, value));
        auto& lights = w().Render()->lights;
        for (const world::Part& part : light->parts)
            if (part.light >= 0) lights[size_t(part.light)].intensity = intensity;
        return true;
    }
    bool wait = true;
    a.GetBool(kWaitFlag, &wait, true);
    auto entityName = [&] {
        std::string n = attr(a, "Entity");
        if (n.empty()) n = attr(a, "entity");
        if (n.empty()) n = attr(a, "object");
        // (the entity actions' parsers read RefObject 0x7f247172 first: h_1ddc65f3 FUN_00075a7c, h_53017fa7 FUN_00075144)
        if (n.empty()) n = attr(a, 0x7f247172u);
        return n;
    };
    if (k == ape::HashName("impulse")) {   // <impulse object impulse="(x, y, z)"/> on the player
        float v[3]{0, 0, 0};
        const float zero[3]{0, 0, 0};
        a.GetVec3(ape::HashName("impulse"), v, zero);
        if (d.Object(attr(a, "object")) == player && player >= 0) sly.Impulse(v);
        return true;
    }
    if (k == kSetJobVars || k == kGetJobVars) {
        for (auto u = a.FirstChild("Uint"); u; u = u.NextSibling("Uint")) {
            const uint32_t name = ape::HashName(attr(u, "Name"));
            if (k == kSetJobVars) {
                int32_t v = 0;
                u.GetInt(ape::HashName("Value"), &v, 0);
                jobVars[name] = v;
            } else {
                d.vars.ints[name] = jobVars[name];
            }
        }
        return true;
    }
    if (k == 0xcfc9ee8eu) {
        // StateVar: the current episode's safe state as a hash (FUN_0007c40c: the episode's 3-bit state
        // through the table 0xac4e50: available, 0x9f632718, active, disabled, inactive; "unknown" without an episode).
        // Japan Village's StartLevel gives JapanSafe again when it reads "disabled" (the safe opened)
        static const uint32_t states[5] = {ape::HashName("available"), 0x9f632718u, ape::HashName("active"), ape::HashName("disabled"),
                                           ape::HashName("inactive")};
        uint32_t var = 0;
        a.GetU32(ape::HashName("StateVar"), &var, 0);
        uint32_t v = ape::HashName("unknown");
        const std::string& ep = collectibles.Episode();
        if (progress::Loaded() && !ep.empty())
            if (const auto it = progress::Current().episodes.find(ep); it != progress::Current().episodes.end()) v = states[(it->second.safe & 7) % 5];
        d.vars.ints[var] = int32_t(v);
        return true;
    }
    if (k == kNewGameVar || k == kFullStoryVar || k == kLoadedVar) {
        uint32_t var = 0;
        a.GetU32(ape::HashName("StateVar"), &var, 0);
        const int32_t v = k == kNewGameVar ? (app.LoadedFromSave() ? 0 : 1) : k == kFullStoryVar ? (app.FullStory() ? 1 : 0)
                        : (app.LoadedFromSave() ? 1 : 0);
        d.vars.ints[var] = v;
        return true;
    }
    if (k == kSetEntity) {
        // SetEntity Name (var: the script's object to bind, default the name)
        const std::string name = attr(a, "Name");
        std::string var = attr(a, "var");
        // (a var with no Name takes the entity the variable already holds into the sequence: Common_Collect_Item's
        // SetEntity var="Player" nameOverride="Player")
        if (name.empty() && !var.empty()) return true;
        if (var.empty()) var = name;
        const int id = ape::HashName(name) == ape::HashName("Camera_Default") ? 0 : [&] {
            world::Entity* e = w().Find(name);
            return e ? e->id : -1;
        }();
        d.objects[ape::HashName(var)] = id;
        // nameOverride: the sequence's entity list keeps the entity under that name (FUN_000a4bb8 hands it to
        // the list entry FUN_004386e4 -> FUN_0042c328, whose key is nameOverride, else the entity's own name); the
        // later commands use it (BentlyOutMurrayIn: Player01_Controllable as "MurrayIGC" -- his SetPosition, his clip,
        // the title card's FreezeEntity)
        if (const char* alias = a.GetString("nameOverride"); alias && *alias) d.objects[ape::HashName(alias)] = id;
        // FUN_000a4bb8 -> FUN_004386e4 -> FUN_0042c328: the entity joins the running sequence's scope, held
        // (vf 0xb0(1): +0xac bit 1, no damage through FUN_00125a80) until the scope lets it go (FUN_0042aee8). RPCS3
        // (ref/fb3): ParisPrologue_IGC_BentlyFlashbackAll's SetEntity Player01_Controllable sets Bentley's bit 1
        // at its frame 910 (0x42c7b8) and the scope's release clears it at 1495 (0x42b0c0). (Camera_Default is no entity.)
        if (id > 0) {
            bool hold = false;
            a.GetBool(0x5d4879b3u, &hold, false);
            d.ScopeAdd(id, false, false, hold);
        }
        return true;
    }
    if (k == kSpawnNamed) {
        const std::string def = attr(a, "EntityDef"), name = attr(a, "entityName");
        world::Entity* e = w().Find(name);
        if (!e) e = w().Spawn(def, world::Mat4(), name, name);
        if (!e) app.Trace("spawn %s (%s): no definition", name.c_str(), def.c_str());
        if (e) d.objects[ape::HashName(name)] = e->id;
        // (FUN_000a6478 / FUN_00439ff0 -> FUN_0042c328) the actor belongs to the running sequence's scope: with
        // h_639a3fe5 it leaves the level when the IGC's sequence ends (SlyFlipBus' MurrayIGC and RatTrooperTruckIGC1:
        // Bus_IGC_anim spawns the gameplay pair after it); h_5d4879b3 takes it over from another scope
        if (e) {
            bool kill = false, takeOver = false;
            a.GetBool(0x639a3fe5u, &kill, false);
            a.GetBool(0x5d4879b3u, &takeOver, false);
            d.ScopeAdd(e->id, kill, takeOver);
        }
        return true;
    }
    // a cut to a level camera (h_91b5c0dd, parse FUN_0009acec: h_91b5c2a0 the camera, h_8d47da8f, FOV; run
    // FUN_0009ade0 -> task FUN_0042d20c, vtable 0xb20e48, whose 0x42d288 cuts the game camera to it, FUN_000fb31c):
    // DanceMiniGameLifetime's MadameMurrayInGameSeq between its CineCam clips
    if (k == 0x91b5c0ddu) {
        const std::string name = attr(a, 0x91b5c2a0u);
        float fov = 0;
        a.GetFloat(ape::HashName("FOV"), &fov, 0);
        const agl::Level* L = w().Render();
        const agl::CameraState* cs = L && !name.empty() ? L->camera(name) : nullptr;
        if (!cs) {
            if (!name.empty()) app.Trace("camera cut %s: no such camera", name.c_str());
            return true;
        }
        cinematic = true;
        cameraEase.reset();
        w().SetStaticCamera(cs->world, fov > 0 ? fov : cs->fovY);
        app.Trace("camera cut %s", name.c_str());
        return true;
    }
    // a player to a spawn point (h_80e15258, parse FUN_0008d490: playerIndex h_a212c671, SpawnPt h_b2e59a9f;
    // run FUN_0008d564 -> FUN_004882b8(GameApp, index, the point's transform)): DanceMiniGameLifetime's start
    if (k == 0x80e15258u) {
        int index = -1;
        a.GetInt(ape::HashName("playerIndex"), &index, -1);
        const std::string point = attr(a, "SpawnPt");
        world::Mat4 where;
        if (index < 0 || point.empty() || !w().PointWorld(point, &where)) {
            app.Trace("player to point %s: none", point.c_str());
            return true;
        }
        const int id = index == 0 ? player : size_t(index - 1) < companions.size() ? companions[size_t(index - 1)] : -1;
        if (world::Entity* e = w().Get(id)) {
            w().SetTransform(*e, where);
            if (id == player) sly.Placed();
            app.Trace("player %d to %s (%.2f %.2f %.2f)", index, point.c_str(), where.at(0, 3), where.at(1, 3), where.at(2, 3));
        }
        return true;
    }
    if (k == kSetPosition) {
        const int id = entityOf(d, entityName());
        world::Mat4 where;
        std::string point = attr(a, "PTName");
        // h_a4304b8e: the point from a Hash variable (AltitudeOp_IGC_DragonGateOpen_Common's PlySpawnPt,
        // Spawn_Player_DragonALeft from DragonGateButton01_Destroyed's QueueCutscene)
        if (point.empty())
            if (const char* v = a.GetString(0xa4304b8eu))
                if (const auto it = d.vars.strings.find(ape::HashName(v)); it != d.vars.strings.end()) point = it->second;
        if (!w().PointWorld(point, &where)) {
            app.Trace("SetPosition %s: no point %s", entityName().c_str(), point.c_str());
            return true;
        }
        if (world::Entity* e = w().Get(id); e && id > 0) {
            w().SetTransform(*e, where);
            // (the player put somewhere by a cutscene: SlyFlipBus ends with Player01_Controllable on its spire)
            if (id == player) sly.Placed();
            actors.Placed(id, where);   // (a ScriptedPath AI reads its entity's place)
        }
        return true;
    }
    // SetPos on a player (MGReturnTreasure_Lifetime's OnTreasureSuccess puts the TreasureCollector at
    // Spawn_TreasureEnd): the generic action only moves the entity's base, a player's controller has to follow it
    if (k == ape::HashName("SetPos")) {
        const int id = entityOf(d, entityName());
        Player* who = id > 0 && id == player ? &sly : nullptr;
        for (const auto& mt : mates)
            if (mt && id > 0 && mt->entity == id) who = &mt->p;
        world::Mat4 where;
        world::Entity* e = who ? w().Get(id) : nullptr;
        if (!e) return false;   // (any other object: ape-common's SetPos)
        if (w().PointWorld(attr(a, "PTName"), &where)) {
            w().SetTransform(*e, where);
            who->Placed();
        }
        return true;
    }
    if (k == kPlayAnimation) {
        std::string anim = attr(a, "Animation");
        if (anim.empty())   // (P1: Common_Collect_Item's AnimationVar names a variable holding the clip)
            if (const char* v = a.GetString("AnimationVar"))
                if (const auto it = d.vars.strings.find(ape::HashName(v)); it != d.vars.strings.end()) anim = it->second;
        const int id = entityOf(d, entityName());
        float speed = 1, blend = 0, duration = 0;
        a.GetFloat(ape::HashName("Speed"), &speed, 1);
        a.GetFloat(ape::HashName("blend"), &blend, 0);
        const bool loop = ape::HashName(attr(a, "EndState")) == ape::HashName("loop");
        if (id == 0) {
            cinematic = true;
            cameraEase.reset();
            if (!w().PlayCamera(anim, speed, blend)) app.Trace("camera animation %s: not found", anim.c_str());
            if (const world::AnimClip* c = w().Anims().Find(anim)) duration = c->duration;
        } else if (world::Entity* e = w().Get(id)) {
            // (ExtractMotion, true unless the action says otherwise: FUN_0009ff90 +0x30; the IGCs' actors and the
            // police helicopters' loops move by their clips' root motion, RPCS3 heli1: the museum sweep)
            // The player's too (El Jefe's grab throws Sly 4.9 m back by Sly_Cbt_Paired_Grabbed_ElJefe_No_Armor's
            // motion, RPCS3 build/ref/j5; the player follows its entity while it has no control).
            bool motion = true;
            a.GetBool(ape::HashName("ExtractMotion"), &motion, motion);
            if (!w().PlayAnim(*e, anim, speed, blend, loop ? world::EndState::Loop : world::EndState::Authored, motion,
                                   &duration))
                app.Trace("animation %s on %s: not found", anim.c_str(), entityName().c_str());
        } else {
            app.Trace("animation %s: no entity %s", anim.c_str(), entityName().c_str());
        }
        if (wait && !loop && duration > 0 && speed != 0) d.WaitFor(duration / std::fabs(speed));
        return true;
    }
    if (k == kRunScript) {
        const std::string script = attr(a, "DirScript");
        std::map<uint32_t, int> params;
        for (auto p = a.FirstChild("Entity"); p; p = p.NextSibling("Entity"))
            params[ape::HashName(attr(p, "Name"))] = entityOf(d, attr(p, "Value"));
        ape::Director* callee = level->Directors().Start(script, {}, nullptr, &params);
        if (!callee) return true;
        callee->oneShot = true;
        if (wait) {
            ape::DirectorRuntime* runtime = &level->Directors();
            d.WaitUntil([runtime, callee] {
                for (ape::Director* x : runtime->All())
                    if (x == callee) return x->ended || x->Finished();
                return true;
            });
        }
        return true;
    }
    if (k == kLetterbox) {
        a.GetBool(ape::HashName("visible"), &letterbox, false);
        cine.SetLetterbox(letterbox);
        return true;
    }
    if (k == kScreenFade) {
        const uint8_t clear[4]{0, 0, 0, 0};
        // (the parser reads h_bf5bc441 first: the start colour; the intro fades in from #000000ff to #00000000)
        a.GetColour(0xbf5bc441u, fade.from, clear);
        a.GetColour(0x95b5e768u, fade.to, clear);
        a.GetFloat(ape::HashName("Duration"), &fade.duration, 0);
        fade.time = 0;
        fade.active = true;
        if (wait && fade.duration > 0) d.WaitFor(fade.duration);
        return true;
    }
    if (k == kPlayerControl) {
        a.GetBool(ape::HashName("enable"), &playerControl, true);
        // (the IGCs end by giving the controls back: the game's camera takes over from the cinematic one)
        if (playerControl) cinematic = false;
        // (P1: Common_Collect_Item ends with Reset="1": the follow camera starts behind the player, not from the
        // collect clip's last shot; RPCS3 p1-key: behind Sly 0.4 s after the card)
        if (bool reset = false; playerControl && a.GetBool(ape::HashName("Reset"), &reset, false) && reset) {
            cineCamera = false;
            sly.ResetCamera();
        }
        app.Trace("player control %d (%.2f %.2f %.2f)", playerControl ? 1 : 0, sly.Position()[0], sly.Position()[1], sly.Position()[2]);
        return true;
    }
    // (an entity child's visibility / binding, child=: the shared world's, ape-common/world/actions.cpp)
    if (k == kEntityVisible && a.GetString("child")) return false;
    if (k == kEntityVisible) {
        bool visible = true;
        a.GetBool(ape::HashName("visible"), &visible, true);
        if (world::Entity* e = w().Get(entityOf(d, entityName())); e && e->id > 0) w().SetVisible(*e, visible, true);
        return true;
    }
    if (k == kObjectVisible) {
        // h_90f19cf0 Object / Entity visible is the entity's radar visibility, not its picture: its run
        // FUN_0008b070 sets (visible="0") or clears bit 37 of the entity's flags +0xb8, which only the radar HUD's frame
        // FUN_00382308 (and its twin FUN_002a6498) reads -- the player slots' and the enemies' blips skip such an
        // entity. (It hid WindowSetup's future bosses in their window: "visible" 0 there only keeps them off the radar.)
        bool visible = true;
        a.GetBool(ape::HashName("visible"), &visible, true);
        if (const int id = entityOf(d, entityName()); id > 0 && w().Get(id)) {
            if (visible) offRadar.erase(id);
            else offRadar.insert(id);
        }
        return true;
    }
    if (k == kMusic) {   // SeqSetMusic (parse FUN_000a55c4: Music, Bank, KeyOff default 1, ForcePlay default 0; run
                         // FUN_00438cec -> FUN_00449e68) - the request waits for the music update
        bool keyOff = true, force = false;
        a.GetBool(ape::HashName("KeyOff"), &keyOff, true);
        a.GetBool(ape::HashName("ForcePlay"), &force, false);
        audio::RequestMusic(attr(a, "Music").c_str(), force, keyOff);
        app.Trace("audio music request %s (sequence)%s", attr(a, "Music").c_str(), keyOff ? "" : " (kill)");
        return true;
    }
    if (k == kStopMusic) {   // FUN_00449e30(KeyOff) -> FUN_00443444: released (KeyOff) or killed
        bool keyOff = false;
        a.GetBool(ape::HashName("KeyOff"), &keyOff, false);
        audio::StopMusic(keyOff);
        return true;
    }
    if (k == kDarkScreen) {
        bool on = false;
        a.GetBool(ape::HashName("Enable"), &on, false);
        DarkScreen& ds = dark;
        a.GetFloat(0x3fd77bf5u, &ds.distance, 0);
        a.GetFloat(ape::HashName("Ramp"), &ds.ramp, 0);
        float target = 0, length = 0;
        a.GetFloat(ape::HashName("MinValue"), &target, 0);
        a.GetFloat(ape::HashName("FadeTime"), &length, 0);
        ds.enable = on, ds.from = ds.enabled ? ds.minValue : 1.0f, ds.to = on ? target : 1.0f;
        ds.time = 0, ds.length = length, ds.fading = true;
        ds.update(0);
        app.Trace("dark screen %s distance %.2f ramp %.2f min %.2f fade %.2f", on ? "on" : "off", ds.distance, ds.ramp, target, length);
        return true;
    }
    if (k == kMixState) {
        bool on = true;
        float fade = 0.5f;
        a.GetBool(ape::HashName("activate"), &on, true);
        a.GetFloat(ape::HashName("CrossfadeDuration"), &fade, 0.5f);
        audio::ActivateMixState(attr(a, "MixState"), on, fade);
        return true;
    }
    if (k == kKill || k == kKillEntity) {
        // KillEntity resolves the cinematic entity by Name (FUN_0009ea54 / FUN_0042fe28).
        const char* name = k == kKillEntity ? a.GetString("Name") : nullptr;
        const int id = entityOf(d, name && *name ? name : entityName());
        if (world::Entity* e = id > 0 && id != player ? w().Get(id) : nullptr) {
            // the killed entity's own body and breakable record go with it (FUN_000e02f8); ours keeps a placed
            // frame's child under "<child def>@<frame>" (loadBreakables): BentleyBombGround_DestroyGrate's grate
            std::vector<std::string> keys{e->name};
            if (const world::Entity* parent = e->entityChild ? w().Get(e->attachTo) : nullptr; parent && e->def)
                keys.push_back(e->def->name + "@" + parent->name);
            for (const std::string& key : keys) sly.RemoveProp(key), actors.RemoveBreakable(key);
            w().Remove(id);
        }
        return true;
    }
    if (k == kGiveInventory) {
        const char* comp = a.GetString(0x5ed8d24bu);
        actors.SetInventory(attr(a, "Entity"), comp ? comp : "");
        app.Trace("inventory %s on %s", comp ? comp : "", attr(a, "Entity").c_str());
        return true;
    }
    if (k == kScoreEvent) {
        goals.Event(attr(a, "Type"), "", attr(a, "Data"));
        app.Trace("score event %s %s", attr(a, "Type").c_str(), attr(a, "Data").c_str());
        return true;
    }
    if (k == kChase) {
        startChase(a);
        return true;
    }
    if (k == kTaskEvent) {
        // FUN_004378fc: the chase task listens on the group 0x08f26945 (QTEParisChase)
        if (ape::HashName(attr(a, "group")) != 0x08f26945u || !chase.active) return true;
        const uint32_t event = ape::HashName(attr(a, "Event"));
        if (event == 0x2bb3c007u) chase.input = true;                              // enableInput
        else if (event == 0x4fe5ade2u) chase.input = false, chase.ended = true;    // disableInput
        app.Trace("chase: input %s", chase.input ? "on" : "off");
        return true;
    }
    if (k == kQte) {
        qte = {};
        qte.active = true;
        const std::string action = attr(a, "Button");
        if (ape::HashName(action) == ape::HashName("Pickpocket")) qte.button = ape::Pad_Circle;
        a.GetFloat(ape::HashName("WaitTime"), &qte.limit, 0);
        app.Trace("qte %s: %.1f s", action.c_str(), qte.limit);
        Qte* q = &qte;
        d.WaitUntil([q] { return !q->active; });
        return true;
    }
    if (k == kEntityState) {
        // FUN_00075144 / FUN_000752a8: RefObject (the director's object) or entity (by name), its child, then vf80
        // (FUN_000da684: the entity's lifetime scripts take the state; PropagateChildren: its children's too) unless
        // h_f0ca0a04 is 0 and the state is already the current one. Murray_DogPileVO_lifetime's LoopVOStart / LoopVOstop
        // (Enable- / DisableMurray_DogPileVO), Death_Poof_A's despawn.
        const std::string state = attr(a, "state");
        int id = entityOf(d, entityName());
        if (const std::string child = attr(a, "child"); !child.empty() && id > 0)
            for (int c : w().EntityChildren(id))
                if (const world::Entity* ce = w().Get(c); ce && ape::HashName(ce->name) == ape::HashName(child)) {
                    id = c;
                    break;
                }
        bool propagate = false, always = true;
        a.GetBool(0xf5897c08u, &propagate, false);
        a.GetBool(0xf0ca0a04u, &always, true);
        std::function<void(int)> change = [&](int target) {
            world::Entity* e = w().Get(target);
            if (!e || target <= 0) return;
            if (propagate)
                for (int c : w().EntityChildren(target)) change(c);
            if (e->lifetime && (always || ape::HashName(e->lifetime->state) != ape::HashName(state))) e->lifetime->ChangeState(state);
        };
        change(id);
        app.Trace("entity state %s -> %s", entityName().c_str(), state.c_str());
        return true;
    }
    if (k == kStopSoundGroup) {
        // FUN_00096248 / FUN_00096334: ExclusivityGroup -> FUN_0044d208 (the group's current sound killed, FUN_00443444
        // mode 1); else SoundGroup (h_08f06ad0: Dialog / Music / SFX, FUN_0044d188 -> FUN_0044cf08), else every sound
        // (FUN_00449970).
        // Murray_DogPileVO_lifetime's LoopVOstop ends ~RatStruggle (the dogpile's SeqPlaySound ExclusivityGroup DogPileRats)
        if (const std::string group = attr(a, "ExclusivityGroup"); !group.empty()) {
            const bool stopped = audio::StopExclusivityGroup(ape::HashName(group));
            app.Trace("stop sound group %s%s", group.c_str(), stopped ? "" : " (none playing)");
        } else if (const std::string category = attr(a, 0x08f06ad0u); !category.empty()) {
            const uint32_t c = ape::HashName(category);
            const int index = c == ape::HashName("Dialog") ? 2 : c == ape::HashName("Music") ? 1 : c == ape::HashName("SFX") ? 0 : -1;
            audio::StopGroup(index);
            app.Trace("stop sound category %s (%d)", category.c_str(), index);
        } else {
            // (FUN_00449970 releases every sound; no Sly 4 script uses the bare action: every one names a group)
            app.Trace("stop sound group: no group named");
        }
        return true;
    }
    if (k == kAiState) {
        // FUN_000a3700 -> task FUN_00437a3c: the entity's AI component (+0xf4) vf a4 (state, Clip, target, Value);
        // h_8488565b waits for its vf a0. An IGC's actor (h_1bc5155f's RatTrooperNoGun, an AIEntity) has its AI
        // component from the spawn: here it becomes a guard of its own setting when a director first drives it
        // (MurrayFlashback's RatTrooperIGC04: DeathHitReact, then Death, knocked out like any guard)
        const int id = entityOf(d, entityName());
        world::Entity* e = id > 0 ? w().Get(id) : nullptr;
        const std::string state = attr(a, "state");
        if (e && !actors.IsGuard(id) && e->def) {
            if (const std::string ai = aiSettingOf(e->def->name); !ai.empty()) {
                setupAnimTree(*e);
                actors.AddGuard(id, e->name, e->def->name, enemySetting(ai));
            } else if (const std::string sp = aiSettingOf(e->def->name, "ScriptedPath"); !sp.empty()) {
                // a ScriptedPath AI component (Photo Op's EljefeVillage: CompAI_Eljefe_Village,
                // ElJefeVillageSettings): FUN_0003c090's setup, then the director's state
                setupAnimTree(*e);
                actors.AddScriptedPath(id, e->name, e->def->name, scriptedPathSetting(sp));
            }
        }
        // (the action's Clip, target entity (its point for GotoPos) and Value)
        const std::string clip = attr(a, "Clip"), targetName = attr(a, "target");
        const int target = targetName.empty() ? -1 : entityOf(d, targetName);
        float targetPos[3]{}, value = 0;
        bool hasPos = false;
        if (const world::Entity* t = target > 0 ? w().Get(target) : nullptr)
            targetPos[0] = t->world.at(0, 3), targetPos[1] = t->world.at(1, 3), targetPos[2] = t->world.at(2, 3), hasPos = true;
        else if (world::Mat4 at; !targetName.empty() && w().PointWorld(targetName, &at))
            targetPos[0] = at.at(0, 3), targetPos[1] = at.at(1, 3), targetPos[2] = at.at(2, 3), hasPos = true;
        a.GetFloat(ape::HashName("Value"), &value, 0);
        if (!e || !actors.ScriptState(id, state, clip, target > 0 ? target : -1, hasPos ? targetPos : nullptr, value)) {
            app.Trace("ai state %s on %s: no guard or state", state.c_str(), entityName().c_str());
            return true;
        }
        app.Trace("ai state %s -> %s", entityName().c_str(), state.c_str());
        bool wait = false;
        a.GetBool(0x8488565bu, &wait, false);
        if (wait) d.WaitUntil([this, id] { return actors.ScriptStateDone(id); });
        return true;
    }
    if (k == kMash) {
        // FUN_000a3108's defaults: h_bd79437d 1, h_3ee9a5e8 0, h_3eec218c 0, h_32261aeb -1 (no time limit)
        mash = {};
        mash.active = true;
        const std::string button = attr(a, 0x75751b32u);
        if (ape::HashName(button) == ape::HashName("Pickpocket")) mash.button = ape::Pad_Circle;
        a.GetFloat(0xbd79437du, &mash.max, 1);
        a.GetFloat(0x3ee9a5e8u, &mash.step, 0);
        a.GetFloat(0x3eec218cu, &mash.decay, 0);
        a.GetFloat(0x32261aebu, &mash.timeout, -1);
        for (auto c = a.FirstChild(0x286a440cu); c; c = c.NextSibling(0x286a440cu)) {
            Mash::Entry e;
            e.id = entityOf(d, attr(c, 0x7a30d7e3u));   // (FUN_004358f0: the entity by name when the task starts)
            e.idle = attr(c, 0x31f8e7e5u);
            e.anim = attr(c, 0x3ee71c7au);
            mash.entries.push_back(std::move(e));
        }
        app.Trace("mash %s: max %.2f step %.2f decay %.2f time limit %.1f, %zu entities", button.c_str(), mash.max,
                  mash.step, mash.decay, mash.timeout, mash.entries.size());
        mashPlay(true);
        Mash* m = &mash;
        d.WaitUntil([m] { return !m->active; });
        return true;
    }
    if (k == kFreezeScreen) {
        startFreeze(a, &d);
        if (wait && freeze.active) {
            Freeze* f = &freeze;
            d.WaitUntil([f] { return !f->active; });
        }
        return true;
    }
    if (k == kPlayMovie) {
        if (startMovie(attr(a, "Name")) && wait) {
            Impl* self = this;
            d.WaitUntil([self] { return !self->movie; });
        }
        return true;
    }
    if (k == kPlayMovieList) {
        const char* gateName = a.GetString(0x42e874aau);   // (the attribute's name is not recovered)
        const std::string gate = gateName ? gateName : "";
        if (!gate.empty()) {
            const auto it = d.vars.ints.find(ape::HashName(gate));
            if (it == d.vars.ints.end() || it->second == 0) {
                app.Trace("movie list: %s 0, none played", gate.c_str());
                return true;
            }
        }
        movieQueue.clear();
        if (const std::string first = attr(a, "Name"); !first.empty()) movieQueue.push_back(first);
        for (auto c = a.FirstChild(0x04624710u); c; c = c.NextSibling(0x04624710u))
            if (const std::string n = attr(c, "Name"); !n.empty()) movieQueue.push_back(n);
        app.Trace("movie list: %zu movies", movieQueue.size());
        nextMovie();
        if (wait && (movie || !movieQueue.empty())) {
            Impl* self = this;
            d.WaitUntil([self] { return !self->movie && self->movieQueue.empty(); });
        }
        return true;
    }
    if (k == kEnableCollision) {
        bool on = true;
        a.GetBool(ape::HashName("Enable"), &on, true);
        if (const std::string entity = attr(a, "Entity"); !entity.empty()) {
            // Entity=: an entity (or a director's object variable: PadLock_A_Invisible's "padlock") by name
            const world::Entity* e = w().Get(entityOf(d, entity));
            const std::string name = e ? e->name : entity;
            const bool ok = sly.EnableEntityCollision(name, on);
            app.Trace("collision %s %s%s", name.c_str(), on ? "on" : "off", ok ? "" : " (no body)");
            return true;
        }
        const bool ok = sly.EnableBody(attr(a, "worldRB"), on);
        app.Trace("collision %s %s%s", attr(a, "worldRB").c_str(), on ? "on" : "off", ok ? "" : " (no body)");
        return true;
    }
    if (k == kAbility) {
        bool on = true;
        a.GetBool(ape::HashName("Enable"), &on, true);
        const char* ability = a.GetString(0x75751b32u);
        if (ability) sly.Abilities(ability, on), app.Trace("ability %s %s", ability, on ? "on" : "off");
        return true;
    }
    if (k == kRopeEnable) {
        bool on = true;
        a.GetBool(0x903b1e30u, &on, true);
        climbs.Enable(attr(a, "Entity"), on);
        app.Trace("rope %s %s", attr(a, "Entity").c_str(), on ? "on" : "off");
        return true;
    }
    if (k == kCameraLook) {
        // FUN_000a2ed8 / FUN_00434f1c: the parser selects player 0 and the task lends the view to the follow camera.
        if (!w().Get(player)) return true;
        const world::CameraRig& camera = w().Camera();
        CameraLook& look = cameraLook.emplace();
        look.shot = camera.world;
        look.fov = camera.fov;
        float elevation = 0, cone = 0;
        a.GetFloat(0x6d8f483au, &elevation, 0);
        a.GetFloat(0xc7f891c1u, &cone, 0);
        a.GetFloat(0xb4fca1ecu, &look.duration, 0);
        constexpr float radians = 0.01745329252f;
        look.minUp = std::sin(elevation * radians);
        look.minFacing = std::cos(cone * radians);
        const float eye[]{look.shot.at(0, 3), look.shot.at(1, 3), look.shot.at(2, 3)};
        sly.HandoffCamera(eye);
        d.WaitUntil([this] { return !cameraLook; });
        app.Trace("camera look: start (elevation %.1f, facing %.1f, hold %.2f s)", elevation, cone, look.duration);
        return true;
    }
    if (k == kCameraRelease) {
        // (FUN_0009b1d0 parses EaseOutTime 0x230a334d; its task FUN_0042d4c8 pops the camera manager's top cinematic
        // camera (type 0xb) with the manager's blend time +0x250 = EaseOutTime: the game's camera springs from the
        // cinematic's last view over it, FUN_000fb8fc; 0: popped at once)
        float ease = 0;
        a.GetFloat(0x230a334du, &ease, 0);
        if (ease > 0 && cinematic) {
            cameraEase.emplace();
            cameraEase->view = w().Camera().world;
            cameraEase->fov = w().Camera().fov;
            cameraEase->time = ease;
        }
        return true;
    }
    if (k == kEnableComponent) {
        bool enabled = true;
        a.GetBool(ape::HashName("Enable"), &enabled, true);
        uint32_t component = 0;
        a.GetU32(ape::HashName("Component"), &component, 0);
        const int target = entityOf(d, entityName());
        if (target >= 0 && target == sly.EntityId() && sly.EnableWheelchair(component, enabled)) return true;
        w().EnableHudMarker(target, component, enabled);
        return true;
    }
    if (k == kEnablePhysics || k == kDebugPrint) return true;
    return moreActions(d, a);
}

// the Japan jobs' other director actions (registry FUN_0045cc38; names from the parsers' attributes)
bool Job::Impl::moreActions(ape::Director& d, const ape::XmbNode& a) {
    static const uint32_t kEnableSpawner = ape::HashName("EnableSpawner"),   // Spawner Enable
        kEnableSpawnerGroup = 0x3f74df1au,     // SpawnerGroup Enable
        kAllSpawners = 0xf2f4b486u,            // Spawner="all" Enable: the IGCs hold the AI (not ported: AI)
        kTriggerEnable = 0xa21a00c2u,          // Entity enabled: a trigger on / off
        kEntityVisible2 = 0xa6fc4a0du,         // Entity visible
        kObjectVisible2 = 0x2c1e0cc1u,         // object visible PropagateChildren
        kMapEntityToVar = ape::HashName("MapEntityToVar"),   // Entity ObjectVar: bind the entity to the script's object
        kQueueCutscene = ape::HashName("QueueCutscene"),     // script: run after the cutscene playing now
        kCollectDefaults = 0x3ced7265u,   // var: the player's collect presentation into variables (FUN_000749c0)
        kMoveToPoint = 0x87e68e0cu,            // Entity Anim PTName speed: walk the entity to a point (IGCs)
        kAbilityEnable = 0x4023b405u,          // Entity h_e33d410a (ability) Enable
        kPreloadSound = 0x011da807u,           // SoundBank SoundName: stream preload
        kRumble = 0x6f88d96fu, kCameraShake = ape::HashName("CameraShake"), kGiveAward = ape::HashName("GiveAward"),
        kSetScale = ape::HashName("SetScale"), kSkippable = 0xe61291feu, kAttachCamera = 0xa1df0c27u,
        kDetachCamera = 0xff8d82f5u, kGoalTargetFlag = 0x06f47b91u, kMusicRegister = 0x851bfaa6u, kMultistateEnable = 0xc0f6b7a8u,
        kSwitchCostume = ape::HashName("SwitchCostume"),   // Def NoTransition
        kEntityState = 0x53017fa7u;            // state Entity / RefObject PropagateChildren: an entity's lifetime state
    const uint32_t k = a.NameHash();
    auto on = [&](const char* name, bool def) {
        bool v = def;
        a.GetBool(ape::HashName(name), &v, def);
        return v;
    };
    if (k == kSkippable) {
        cinematicSkippable = on("Skippable", true);
        return true;
    }
    if (k == 0x27d06d5bu) {   // TriggerTreasure_Lifetime's onEnter: FUN_000817d4 -> FUN_00489ecc -> FUN_00425e54
        if (heist.Deliver()) app.Trace("treasure heist: delivered (%s)", d.name.c_str());
        return true;
    }
    if (k == kEnableSpawner || k == kEnableSpawnerGroup) {
        const std::string name = attr(a, k == kEnableSpawner ? "Spawner" : "SpawnerGroup");
        enableSpawner(name, on("Enable", true));
        return true;
    }
    if (k == ape::HashName("EnableLaser")) {
        // FUN_00073078: a LaserGroup, a Laser or a LaserField by name; Enable (0 when absent), Reset (forced),
        // the field's at-once flag (h_9c564761)
        bool en = false, reset = false, instant = false;
        a.GetBool(ape::HashName("Enable"), &en, false);
        a.GetBool(ape::HashName("Reset"), &reset, false);
        a.GetBool(0x9c564761u, &instant, false);
        const std::string group = attr(a, "LaserGroup");
        const char* laser = a.GetString(0xabb2a7f3u);
        const char* field = a.GetString(0x6e6a93d5u);
        bool found = false;
        if (!group.empty()) found = lasers.EnableGroup(group, en, reset) || found;
        if (laser && *laser) found = lasers.EnableLaser(laser, en, reset) || found;
        if (field && *field) found = lasers.EnableField(field, en, instant) || found;
        if (!found) app.Trace("EnableLaser: no laser %s%s%s", group.c_str(), laser ? laser : "", field ? field : "");
        return true;
    }
    if (k == ape::HashName("EnableSentryLight")) {
        // FUN_00073600 / FUN_00073748: the SentryLight by entity (the point's name) or director Object; enable /
        // locked only when given
        std::string name = attr(a, "entity");
        int id = name.empty() ? entityOf(d, attr(a, "Object")) : sentries.Find(name);
        if (id < 0 && !name.empty()) id = entityOf(d, name);
        bool en = true, lock = false;
        const bool hasEn = a.GetBool(ape::HashName("enable"), &en, true) == 0, hasLock = a.GetBool(ape::HashName("locked"), &lock, false) == 0;
        if (!sentries.Enable(id, hasEn ? &en : nullptr, hasLock ? &lock : nullptr)) app.Trace("EnableSentryLight: no sentry light %s", name.c_str());
        return true;
    }
    if (k == kTriggerEnable) {
        // var="X": the entity the script's object X holds (DragonRollerGate_FinishedSetup's CrankA2005Var)
        std::string name = attr(a, "Entity");
        if (const char* var = a.GetString("var"); name.empty() && var && *var)
            if (const world::Entity* e = w().Get(entityOf(d, var))) name = e->name;
        const uint32_t h = ape::HashName(name);
        if (on("enabled", true)) triggersOff.erase(h);
        else triggersOff.insert(h);
        return true;
    }
    if (k == kEntityVisible2 || k == kObjectVisible2) {
        const std::string name = k == kEntityVisible2 ? attr(a, "Entity") : attr(a, "object");
        if (world::Entity* e = w().Get(entityOf(d, name)); e && e->id > 0) w().SetVisible(*e, on("visible", true), true);
        return true;
    }
    if (k == ape::HashName("SendEvent")) {
        // SendEvent Event Recipient: the entity's event (El Jefe's FUN_0004dc28: DestroyPlanksB / D); another entity's
        // lifetime takes it as the state of that name
        const std::string ev = attr(a, "Event"), to = attr(a, "Recipient");
        const int id = entityOf(d, to);
        if (id >= 0 && id == bossEntity) eljefe.Event(ev);
        else if (actors.Message(id, ev)) {}   // (a guard's message handler, FUN_00031008)
        else if (rollers.Message(id, ev)) {}  // (a Roller's LockRoller, FUN_001b17f4)
        else if (world::Entity* e = w().Get(id); e && e->lifetime) e->lifetime->ChangeState(ev);
        app.Trace("send event %s -> %s", ev.c_str(), to.c_str());
        return true;
    }
    if (k == 0x794fcbacu) {
        // h_794fcbac (C: parser FUN_0006c698, run FUN_0006c800): the object's clip held at a time a float variable
        // gives (h_9f2af1e9; else h_ff48945e), with h_2fcb2115 (default on) as the part of the clip's length --
        // CrankA_Lifetime's rollerUpdate: the statue / chain clips follow rollerInputPercent. (FUN_000dc550: the clip
        // h_e955c5c0 names, else the one playing; also the entity's children: not ported)
        float v = 0;
        a.GetFloat(0xff48945eu, &v, 0);
        if (const char* var = a.GetString(0x9f2af1e9u); var && *var)
            if (const auto it = d.vars.floats.find(ape::HashName(var)); it != d.vars.floats.end()) v = it->second;
        bool normalised = true;
        a.GetBool(0x2fcb2115u, &normalised, true);
        if (world::Entity* e = w().Get(entityOf(d, attr(a, "object"))); e && e->id > 0 && e->player.clip) {
            const float len = e->player.clip->duration;
            e->player.time = normalised ? (len > 1e-5f ? len * v : 1.0f) : v;
        }
        return true;
    }
    if (k == 0xf7e87759u) {
        // h_f7e87759 object: the entity's activation script (its <instances> entry's h_7973efa5: INST_PlatformAD2's
        // DestroyPlanksB when its lifetime breaks it; the Hackpack's FUN_000570d4)
        if (const world::Entity* e = w().Get(entityOf(d, attr(a, "object")))) {
            const auto it = activationScripts.find(ape::HashName(e->name));
            const std::string script = it != activationScripts.end() ? it->second :
                                       e->def ? attr(e->def->node, 0x7973efa5u) : std::string{};
            if (!script.empty()) {
                const std::map<uint32_t, int> bindings{{ape::HashName("This"), e->id}};
                level->Directors().Start(script, {}, nullptr, &bindings, nullptr, ape::Director_OneShotFlag);
                app.Trace("activation script %s (%s)", script.c_str(), e->name.c_str());
            }
        }
        return true;
    }
    if (k == kEntityState) {
        // h_53017fa7 state (Entity | RefObject) PropagateChildren: the entity's lifetime script to that state
        // (DestroyPlanksTraverse1: INST_PlankAA22 ... damage1, their fires; Breakable01, the bridge platforms ...); with
        // PropagateChildren the entities attached under it too. An entity whose lifetime has not started yet enters
        // it after its spawn (the world's pendingLifetimeState).
        std::string name = attr(a, "Entity");
        if (name.empty()) name = attr(a, "RefObject");
        const std::string state = attr(a, "state");
        world::Entity* e = w().Get(entityOf(d, name));
        if (!e || state.empty()) return true;
        std::vector<int> ids{e->id};
        if (on("PropagateChildren", false))
            for (size_t i = 0; i < ids.size(); ++i)
                for (const auto& c : w().Entities())
                    if (c->attachTo == ids[i] && std::find(ids.begin(), ids.end(), c->id) == ids.end()) ids.push_back(c->id);
        for (int id : ids)
            if (world::Entity* x = w().Get(id)) {
                if (x->lifetime) x->lifetime->ChangeState(state);
                else if (x->lifetimePending) x->pendingLifetimeState = state;
            }
        return true;
    }
    if (k == kMapEntityToVar && a.GetString("child")) return false;   // (a child of an entity: the shared world's)
    if (k == kMapEntityToVar) {
        d.objects[ape::HashName(attr(a, "ObjectVar"))] = entityOf(d, attr(a, "Entity"));
        return true;
    }
    if (k == kQueueCutscene) {
        // (P1) its parameters: <var Name Value> the caller's objects, <Hash Name Value> / <string Name Value> / <int Name
        // Value> the callee's variables (Collect_GrabSkylightKey -> Common_Collect_Item: Player, Pickpocketee, Item,
        // PlyAnim, CamAnim, EffectsScript, Msg, SoundToPlay)
        std::map<uint32_t, int> objects, ints;
        std::map<uint32_t, std::string> strings;
        for (auto c = a.FirstChild(); c; c = c.NextSibling()) {
            const char* n = c.GetString("Name");
            if (!n) continue;
            const uint32_t t = c.NameHash(), h = ape::HashName(n);
            const std::string v = attr(c, "Value");
            if (t == ape::HashName("var")) objects[h] = d.Object(v);
            else if (t == ape::HashName("Hash")) ints[h] = int(ape::HashName(v)), strings[h] = v;
            else if (t == ape::HashName("string")) strings[h] = v;
            else if (t == ape::HashName("int")) ints[h] = std::atoi(v.c_str());
        }
        if (ape::Director* q = level->Directors().Start(attr(a, "script"), {}, nullptr, &objects, nullptr, 0, &ints, &strings)) {
            q->oneShot = true;
            queueIgc(q);
        }
        if (std::getenv("SLY4_EVENT_TRACE"))
            for (const auto& [h, id] : objects) app.Trace("queue cutscene %s: object %08x = %d", attr(a, "script").c_str(), h, id);
        return true;
    }
    if (k == kCollectDefaults) {
        // (P1) FUN_000749c0: the player character's collect presentation into the named variables -- the definition's
        // h_f14803cd (freeze screen) / h_3b3c81f6 (camera clip) / h_a29cde95 (the item's part) / h_6d6bbab5 (offset) /
        // h_811dded5 (rotation), else the class defaults (Sly's, read in RPCS3 build/ref/p1-defs from the character
        // definition +0x5b8..: SlyCollect, Camera_Collect_Gem_A = the tunings Entity.Character.Collect.FreezeScreen /
        // CameraAnim, AttachRoot, (0, 0, 0), (-30, 0, 0) degrees)
        const world::Entity* e = w().Get(d.Object(attr(a, "var")));
        const ape::XmbNode def = e && e->def ? e->def->node : ape::XmbNode();
        auto from = [&](uint32_t field) -> std::string { const char* v = def ? def.GetString(field) : nullptr; return v ? v : ""; };
        auto set = [&](uint32_t key, const std::string& value) {
            const char* var = a.GetString(key);
            if (!var || value.empty()) return;
            d.vars.strings[ape::HashName(var)] = value;
            d.vars.ints[ape::HashName(var)] = int(ape::HashName(value));
        };
        std::string fs = from(0xf14803cdu), cam = from(0x3b3c81f6u), part = from(0xa29cde95u);
        if (fs.empty()) fs = app.GameTuning().String("Entity.Character.Collect.FreezeScreen", "SlyCollect");
        if (cam.empty()) cam = app.GameTuning().String("Entity.Character.Collect.CameraAnim", "Camera_Collect_Gem_A");
        if (part.empty()) part = "AttachRoot";
        set(0x9752205bu, fs), set(0x94db5f0eu, cam), set(0x385f3fa3u, part);
        auto vec = [&](uint32_t key, uint32_t field, const float dflt[3]) {
            const char* var = a.GetString(key);
            if (!var) return;
            float v[3];
            if (!def || !def.GetVec3(field, v, dflt)) std::copy(dflt, dflt + 3, v);
            auto& m = d.vars.matrices[ape::HashName(var)];
            m.fill(0);
            std::copy(v, v + 3, m.begin());
        };
        static const float zero[3]{0, 0, 0}, rot[3]{-30, 0, 0};
        vec(0xc830a35du, 0x6d6bbab5u, zero), vec(0x6ec19ee9u, 0x811dded5u, rot);
        return true;
    }
    if (k == kMoveToPoint) {
        // (the walk itself is not simulated: the clip plays and the entity ends at the point)
        world::Entity* e = w().Get(entityOf(d, attr(a, "Entity")));
        world::Mat4 where;
        if (e && e->id > 0) {
            if (const std::string anim = attr(a, "Anim"); !anim.empty()) w().PlayAnim(*e, anim, 1, 0.15f, world::EndState::Loop, false);
            if (w().PointWorld(attr(a, "PTName"), &where)) {
                w().SetTransform(*e, where);
                if (e->id == player) sly.Placed();
            }
        }
        return true;
    }
    if (k == kAbilityEnable) {
        if (const char* ability = a.GetString(0xe33d410au)) sly.Abilities(ability, on("Enable", true));
        return true;
    }
    if (k == kSwitchCostume) {
        // Def (Sly_SamuraiArmor, Sly): the player's costume: the player entity becomes that definition where it stands
        // (health kept)
        switchCostume(attr(a, "Def"));
        return true;
    }
    if (k == kGiveAward) {   // FUN_0007c8c8: by AwardName (Scripts/Awards.xmb), else by AwardNum (game/awards.h)
        if (const std::string name = attr(a, "AwardName"); !name.empty()) awards::Give(name);
        else if (int num = -1; a.GetInt(ape::HashName("AwardNum"), &num, -1), num >= 0) awards::GiveNumber(num);
        return true;
    }
    if (k == kMusicRegister) {   // h_851bfaa6 (parse FUN_0008c72c: Register h_05821ea3 (1..3), Value (-128..127),
                                 // CrossfadeDuration; run FUN_0008c8a4 -> FUN_0044a8c8): a multistate music register
                                 // to the value over the crossfade (at once when 0)
        int reg = 0, value = 0;
        float fade = 0;
        a.GetInt(0x05821ea3u, &reg, 0);
        a.GetInt(ape::HashName("Value"), &value, 0);
        a.GetFloat(ape::HashName("CrossfadeDuration"), &fade, 0.0f);
        audio::SetMusicRegister(reg - 1, float(std::clamp(value, -128, 127)), fade);
        app.Trace("audio music register %d -> %d over %.2f s", reg, value, fade);
        return true;
    }
    if (k == kMultistateEnable) {   // h_c0f6b7a8 (enable): FUN_00073588 turns the multistate music's state changes on / off
        audio::SetMultistateActive(on("enable", true));
        return true;
    }
    if (k == kRumble) {
        // the pad rumble (FUN_00088d94: ControllerIdx, strength, duration; FUN_00088e98 -> FUN_004644a8 on
        // that controller's pad, game/rumble.h). The local split screen: a script bound to a player's character (its
        // lifetime: Rioichi's super spire, the moves) rumbles that player's pad, as the gameplay code's rumbles go to
        // the entity's own slot (FUN_00279414); the others by ControllerIdx (the player slots)
        int port = 0;
        float strength = 0, duration = 0;
        a.GetInt(ape::HashName("ControllerIdx"), &port, 0);
        a.GetFloat(ape::HashName("strength"), &strength, 0);
        a.GetFloat(ape::HashName("duration"), &duration, 0);
        if (const int self = d.Object("This"); self >= 0)
            for (const auto& mt : mates)
                if (mt && mt->entity == self) port = mt->seat;
        rumble::Request(port, strength, duration);
        if (std::getenv("SLY4_RUMBLE_TRACE")) app.Trace("rumble: pad %d %.2f for %.2f s (%s)", port, strength, duration, d.name.c_str());
        return true;
    }
    if (k == ape::HashName("InterpScale")) {
        // InterpScale FROM / FromVar, To / ToVar (a <h_0028233f Name Value> vector of the script), duration,
        // object, over the event's time (the compass's Player_Compass: (0.01, 1, 0.01) -> scale in 0.2 s)
        auto vec = [&](const char* lit, const char* var, float out[3]) {
            const float one[3]{1, 1, 1};
            out[0] = out[1] = out[2] = 1;
            if (a.GetVec3(ape::HashName(lit), out, one) == 0) return;
            const std::string name = attr(a, var);
            if (name.empty()) return;
            for (ape::XmbNode c = d.def.FirstChild(); c; c = c.NextSibling())
                if (attr(c, "Name") == name && c.GetVec3(ape::HashName("Value"), out, one) == 0) return;
        };
        float from[3], to[3], duration = 0;
        vec("FROM", "FromVar", from);
        vec("To", "ToVar", to);
        a.GetFloat(ape::HashName("duration"), &duration, 0);
        const float t = duration > 1e-5f ? std::min(1.0f, d.time / duration) : 1.0f;
        const world::Vec3 sc{from[0] + (to[0] - from[0]) * t, from[1] + (to[1] - from[1]) * t, from[2] + (to[2] - from[2]) * t};
        const int id = d.Object(attr(a, "object"));
        if (id >= 0 && id == compass.Anchor()) compass.SetAnchorScale(sc);
        else if (world::Entity* e = w().Get(id)) {
            world::Mat4 m = e->world;
            for (int c = 0; c < 3; ++c) {
                const float n = std::sqrt(m.at(0, c) * m.at(0, c) + m.at(1, c) * m.at(1, c) + m.at(2, c) * m.at(2, c));
                for (int r = 0; r < 3; ++r) m.at(r, c) = n > 1e-6f ? m.at(r, c) / n * sc[size_t(c)] : m.at(r, c);
            }
            w().SetTransform(*e, m);
        }
        return true;
    }
    if ((k == kAttachCamera || k == kDetachCamera) && ape::HashName(attr(a, "ChildEntity")) == ape::HashName("Camera_Default")) {
        // (P1) the camera's clips in the parent's frame while attached (Common_Collect_Item: Camera_Collect_Key_A on the
        // Player)
        w().SetCameraParent(k == kAttachCamera ? entityOf(d, attr(a, "ParentEntity")) : -1);
        return true;
    }
    if (k == kDetachCamera) {
        if (world::Entity* child = w().Get(entityOf(d, attr(a, "ChildEntity")))) child->attachTo = -1;
        return true;
    }
    if (k == kAttachCamera) {
        // (P1) an entity on another's part (Common_Collect_Item: the Item on the Player's ItemAttachPart, its offset
        // and rotation (degrees, x then y then z) from the named variables h_277591b4 / h_1612f114 / h_f4f1a270)
        world::Entity* child = w().Get(entityOf(d, attr(a, "ChildEntity")));
        world::Entity* parent = w().Get(entityOf(d, attr(a, "ParentEntity")));
        if (!child || !parent) return true;
        auto str = [&](uint32_t key) -> std::string {
            const char* v = a.GetString(key);
            if (!v) return {};
            const auto it = d.vars.strings.find(ape::HashName(v));
            return it == d.vars.strings.end() ? std::string(v) : it->second;
        };
        auto vec = [&](uint32_t key, float out[3]) {
            out[0] = out[1] = out[2] = 0;
            if (const char* v = a.GetString(key))
                if (const auto it = d.vars.matrices.find(ape::HashName(v)); it != d.vars.matrices.end())
                    std::copy(it->second.begin(), it->second.begin() + 3, out);
        };
        float off[3], rot[3];
        vec(0x1612f114u, off), vec(0xf4f1a270u, rot);
        const float r[3]{rot[0] * 3.14159265f / 180.0f, rot[1] * 3.14159265f / 180.0f, rot[2] * 3.14159265f / 180.0f};
        world::Mat4 rx = world::Translate({0, 0, 0}), rz = rx;
        rx.at(1, 1) = std::cos(r[0]), rx.at(1, 2) = -std::sin(r[0]), rx.at(2, 1) = std::sin(r[0]), rx.at(2, 2) = std::cos(r[0]);
        rz.at(0, 0) = std::cos(r[2]), rz.at(0, 1) = -std::sin(r[2]), rz.at(1, 0) = std::sin(r[2]), rz.at(1, 1) = std::cos(r[2]);
        const world::Mat4 offset = world::Translate({off[0], off[1], off[2]}) * rz * world::RotateY(r[1]) * rx;
        const std::string part = str(0x277591b4u);
        if (!w().Attach(*child, *parent, part, part, offset)) app.Trace("attach %s to %s at %s: no part", child->name.c_str(), parent->name.c_str(), part.c_str());
        return true;
    }
    if (k == ape::HashName("CameraShakeStop")) {   // h_a1d6f663, FUN_0006f600: every shake gone
        camshake::Clear();
        app.Trace("camera shake: stopped (%s)", d.name.c_str());
        return true;
    }
    if (k == kCameraShake) {
        // FUN_0006f094 / FUN_0006f3f8: the shake at RefObject's position (an entity object), else the origin
        camshake::Shake s = camshake::Parse(a);
        if (const std::string ref = attr(a, "RefObject"); !ref.empty())
            if (const world::Entity* e = w().Get(entityOf(d, ref)))
                for (int k3 = 0; k3 < 3; ++k3) s.position[k3] = e->world.at(k3, 3);
        camshake::Add(s);
        app.Trace("camera shake: %s (%.2f s, magnitude %.2f, radius %.1f)", d.name.c_str(), s.duration, s.magnitude, s.radius);
        return true;
    }
    if (k == kAllSpawners || k == kPreloadSound || k == kSetScale ||
        k == kAttachCamera || k == kDetachCamera || k == kGoalTargetFlag)
        return true;   // (no effect in the port yet: AI hold, preloads, rumble, shakes, effect scales ...)
    return false;
}

bool Job::SaveBlocked() const { return m->cinematic || m->letterbox || !m->playerControl; }
bool Job::Cinematic() const { return m->cinematic || m->letterbox || !m->igcQueue.empty(); }
bool Job::CanSkipCinematic() const { return Cinematic() && m->cinematicSkippable; }
bool Job::MoviePlaying() const { return m->movie || !m->movieQueue.empty(); }
void Job::MusicInputs(bool* sneaking, bool* alerted) const {
    *sneaking = m->player > 0 && m->actors.SneakTarget(&m->sly);
    *alerted = m->actors.AnyAlerted();
}
void Job::SetFreeRoam(const std::string& actor, const std::string& spawn) {
    m->freeRoam = true;
    if (!actor.empty()) m->playerDef = actor;
    m->freeRoamSpawn = spawn;
}
void Job::SetTriggerHandler(std::function<void(const std::string&, int)> onTrigger) { m->onTrigger = std::move(onTrigger); }
std::string Job::SeatCharacter(int seat) const {
    if (seat <= 0) return m->playerDef;
    for (const auto& mt : m->mates)
        if (mt && mt->seat == seat && !mt->hidden) return mt->def;
    return {};
}
bool Job::TriggerCentre(const std::string& trigger, float out[3]) const { return m->sly.TriggerCentre(trigger, out); }
std::string Job::GoalText() const {
    std::string t = m->goalText;
    if (!t.empty() && t[0] == '$')
        if (const char* x = m->app.Strings().Find(ape::HashName(t.substr(1)))) t = x;
    return t;
}

const float* Job::PlayerPosition() const { return m->player >= 0 ? m->sly.Position() : nullptr; }
float Job::PlayerYaw() const { return m->sly.Yaw(); }
std::vector<std::array<float, 3>> Job::Foes() const { return m->actors.Foes(); }
const std::string& Job::PlayerActor() const { return m->playerDef; }
Job::CinematicResume Job::CaptureCinematicSkip() const {
    return {m->goals.CaptureForReload(), m->checkpoint};
}

int Job::Views() const {
    const Impl& j = *m;
    if (!coop::On() || !j.level || j.soloMoment() || j.player < 0) return 1;
    int n = 1;
    for (const auto& mt : j.mates) n += mt && !mt->hidden ? 1 : 0;
    return n;
}

int Job::ViewSeat(int view) const {
    const Impl::Mate* mt = view > 0 ? m->viewMate(view) : nullptr;
    return mt ? mt->seat : 0;
}

const float* Job::ViewPosition(int view) const {
    if (view <= 0) return PlayerPosition();
    const Impl::Mate* mt = m->viewMate(view);
    return mt ? mt->p.Position() : nullptr;
}

float Job::ViewHealth(int view) const {
    const Player& p = view <= 0 || !m->viewMate(view) ? m->sly : m->viewMate(view)->p;
    return p.HealthMax() > 0 ? std::clamp(p.Health() / p.HealthMax(), 0.0f, 1.0f) : 1.0f;
}

bool Job::BarCounts(int* bottles, int* bottlesTotal, int* masks, int* masksTotal) const {
    return m->collectibles.Counts(bottles, bottlesTotal, masks, masksTotal);
}

std::string Job::ViewCharacter(int view) const {
    const Impl::Mate* mt = view > 0 ? m->viewMate(view) : nullptr;
    return mt ? mt->def : m->playerDef;
}

bool Job::ViewCamera(int view, float m16[16], float* fovY) const {
    Impl& j = *m;
    if (!j.level) return false;
    if (view <= 0) {
        const world::Mat4& cw = j.viewSaved ? j.savedCam : j.w().Camera().world;
        std::copy(cw.m.begin(), cw.m.end(), m16);
        *fovY = j.viewSaved ? j.savedFov : j.w().Camera().fov;
        return true;
    }
    const Impl::Mate* mt = j.viewMate(view);
    if (!mt) return false;
    world::Mat4 safeCam;
    if (j.safes.Active() && j.safes.Seat() == mt->seat && j.safes.Camera(&safeCam, fovY)) {
        std::copy(safeCam.m.begin(), safeCam.m.end(), m16);   // (the safe's dial in this player's view)
        return true;
    }
    if (mt->bicom && mt->bicom->Active()) mt->bicom->Camera(m16, fovY);   // (its own binocucom's view)
    else mt->p.Camera(m16, fovY);
    // the camera shakes on this view too, scaled by its own player's distance (retail has one view)
    world::Mat4 cam;
    std::copy(m16, m16 + 16, cam.m.begin());
    camshake::Apply(cam, mt->p.Position());
    std::copy(cam.m.begin(), cam.m.end(), m16);
    return true;
}

void Job::BeginView(int view, float aspect, bool bar, bool showHud) {
    Impl& j = *m;
    if (!j.level) return;
    world::CameraRig& c = j.w().Camera();
    if (!j.viewSaved) j.savedCam = c.world, j.savedFov = c.fov, j.viewSaved = true;
    float m16[16], fov = j.savedFov;
    if (view > 0 && ViewCamera(view, m16, &fov)) std::copy(m16, m16 + 16, c.world.m.begin());
    else c.world = j.savedCam;
    c.fov = coop::ViewFov(fov, aspect);
    const Impl::Mate* mt = view > 0 ? j.viewMate(view) : nullptr;
    j.actors.ViewBombPreview(mt ? mt->p.EntityId() : j.sly.EntityId());
    // every player's binocucom: its frame and GUI in its own view only; the character looking through one hidden
    // in its own view (the camera is at its eye), seen by the others
    j.restoreView();
    const int seat = mt ? mt->seat : 0;
    j.bicom.BeginView(j.w(), aspect, seat == 0);
    for (const auto& o : j.mates)
        if (o && o->bicom) o->bicom->BeginView(j.w(), aspect, o->seat == seat);
    const Binocucom* own = mt ? mt->bicom.get() : &j.bicom;
    const bool looking = own && own->Active() && !own->Equipping();
    if (looking)
        if (world::Entity* e = j.w().Get(mt ? mt->entity : j.player); e && e->visible)
            j.w().SetVisible(*e, false, true), j.viewHiddenEntities.push_back(e->id);
    if (!showHud) return;
    j.viewHudSaved = true;
    const std::string meter = mt && !mt->meter.empty() ? mt->meter : j.hudShown;
    j.viewHuds(meter, bar, seat);
    j.setMeter(meter, mt ? mt->hudHealth : j.hudHealth);
    // its player's own Interact prompt
    if (std::any_of(j.mates.begin(), j.mates.end(), [](const auto& o) { return o && !o->hidden; }))
        j.viewPrompt(mt ? mt->interactCandidate : j.interactCandidate);
    // the reticle in the views of the players who aim
    {
        const Player& vp = mt ? mt->p : j.sly;
        for (const auto& [hud, users] : j.reticleUsers)
            if (users > 0) world::Hud3D_SetVisible(hud, vp.Aiming() && vp.ReticleHud() == hud);
    }
    // (its alert lights: the guards after this player)
    if (mt) {
        const bool alert = std::getenv("SLY4_TEST_ALERT") || j.actors.AlertedOn(&mt->p);
        if (meter != j.hudShown || alert != j.hudAlert) j.showAlert(meter, alert), j.viewAlert = true;
    }
    // (its power bar: its power, shown while it has an ability that uses power, as player 1's: updateHealthMeter)
    if (mt) j.setPower(meter, mt->p);
    // looking through its binocucom: the frame alone, the game's HUDs gone in this view (as player 1's alone:
    // the hide), the other views keep theirs
    if (looking)
        for (const auto& [name, hud] : ape::Hud_All())
            if (hud->shown) world::Hud3D_SetVisible(name, false), j.viewHiddenHuds.push_back(name);
}

void Job::Impl::restoreView() {
    for (const int id : viewHiddenEntities)
        if (world::Entity* e = w().Get(id)) w().SetVisible(*e, true, true);
    viewHiddenEntities.clear();
    for (const std::string& name : viewHiddenHuds) world::Hud3D_SetVisible(name, true);
    viewHiddenHuds.clear();
}

void Job::Impl::setPower(const std::string& meter, const Player& p) {
    const ape::Hud* h = meter.empty() ? nullptr : ape::Hud_Find(meter);
    if (!h || !h->node || h->node.NameHash() != 0xd22f2156u) return;
    world::Hud3D_SetMeter(meter, -1, p.PowerMax() > 0 ? p.Power() / p.PowerMax() : 1.0f);
    world::Hud3D_SetMeterPowerShown(meter, p.PowerBarShown());
}

// the HUDs of one view: its player's meter alone (the others' hidden and out of the slot, so it sits where player 1's
// does), and, with the shared bar, not the counters the bar shows
void Job::Impl::viewHuds(const std::string& meter, bool bar, int seat) {
    std::vector<std::string> meters{hudShown};
    for (const auto& m : mates)
        if (m && !m->meter.empty() && std::find(meters.begin(), meters.end(), m->meter) == meters.end()) meters.push_back(m->meter);
    // a meter a player gave up on a switch in the level plays its outro in that player's view only (it was drawn
    // in every view: a meter nobody owns is not in the list)
    std::string out;   // (this view's)
    for (const auto& m : mates)
        if (m && !m->meterOut.empty() && std::find(meters.begin(), meters.end(), m->meterOut) == meters.end()) {
            meters.push_back(m->meterOut);
            if (m->seat == seat) out = m->meterOut;
        }
    // (the HUD states as the game set them, put back by EndViews)
    if (viewShown.empty())
        for (const std::string& n : meters)
            if (ape::Hud* h = n.empty() ? nullptr : ape::Hud_Find(n)) viewShown.emplace_back(n, h->shown);
    for (const auto& [n, was] : viewShown) {
        ape::Hud* h = ape::Hud_Find(n);
        if (!h) continue;
        h->shown = was && n == meter;
        world::Hud3D_SetVisible(n, (n == meter || n == out) && !underMenu(n));
    }
    for (const char* counter : kBarHuds)
        if (ape::Hud* h = ape::Hud_Find(counter); h && h->shown) world::Hud3D_SetVisible(counter, !bar && !underMenu(counter));
}

void Job::Impl::endViewHuds() {
    for (const auto& [hud, users] : reticleUsers)
        if (users > 0) world::Hud3D_SetVisible(hud, true);
    for (const auto& [n, was] : viewShown)
        if (ape::Hud* h = ape::Hud_Find(n)) h->shown = was, world::Hud3D_SetVisible(n, !underMenu(n));
    viewShown.clear();
    for (const char* counter : kBarHuds)
        if (ape::Hud* h = ape::Hud_Find(counter); h && h->shown) world::Hud3D_SetVisible(counter, !underMenu(counter));
}

void Job::EndViews() {
    Impl& j = *m;
    if (!j.viewSaved || !j.level) return;
    world::CameraRig& c = j.w().Camera();
    c.world = j.savedCam, c.fov = j.savedFov;
    j.viewSaved = false;
    j.actors.ViewBombPreview(-1);
    j.restoreView();
    j.bicom.EndView(j.w());
    for (const auto& o : j.mates)
        if (o && o->bicom) o->bicom->EndView(j.w());
    if (!std::exchange(j.viewHudSaved, false)) return;
    j.endViewHuds();
    if (std::exchange(j.viewPromptSet, false))
        if (const ape::Hud* h = ape::Hud_Find("RightButtonAction"); h && h->shown) {
            world::Hud3D_SetVisible("RightButtonAction", true);
            ape::Hud_Show("RightButtonAction", j.promptShownText, -1);
        }
    j.setMeter(j.hudShown, j.hudHealth);
    if (std::exchange(j.viewAlert, false)) j.showAlert(j.hudShown, j.hudAlert);   // (player 1's lights back)
    if (std::any_of(j.mates.begin(), j.mates.end(), [](const auto& mt) { return mt && !mt->hidden; })) j.setPower(j.hudShown, j.sly);
}

// developers: the route pilot (game/pilot.h: SLY4_PILOT=route, SLY4_PILOT_RECORD=input script); one for the run (it
// outlives the job across a mission)
Pilot& RoutePilot(GameApp& app) {
    static Pilot pilot;
    static bool tried = false;
    if (!std::exchange(tried, true))
        if (const char* route = std::getenv("SLY4_PILOT")) {
            const char* rec = std::getenv("SLY4_PILOT_RECORD");
            if (!pilot.Load(route, rec ? rec : "", [&app](const std::string& l) { app.Trace("%s", l.c_str()); }))
                app.Trace("pilot: no route %s", route);
        }
    return pilot;
}

// ---------------------------------------------------------------- the local split screen (game/localcoop.h)
// player 1's input code (Job::Update) for another player: its pad, and the keyboard + mouse when that player has them
PlayerInput Job::Impl::mateInput(Mate& m, const ape::PadState& pad, float dt, uint32_t* pressedOut, uint32_t* heldOut) {
    PlayerInput in;
    auto axis = [](uint8_t v) {
        const float f = (float(v) - 128.0f) / 127.0f;
        return std::fabs(f) < 0.15f ? 0.0f : std::clamp(f, -1.0f, 1.0f);
    };
    in.moveX = axis(pad.lx), in.moveY = -axis(pad.ly);
    in.lookX = axis(pad.rx), in.lookY = -axis(pad.ry);
    uint32_t keyPressed = 0, keyHeld = 0;
    GLFWwindow* window = app.Window();
    if (window && !app.Cfg().headless && coop::KeyboardSeat() == m.seat) {
        auto key = [&](int k) { return glfwGetKey(window, k) == GLFW_PRESS; };
        if (in.moveX == 0) in.moveX = float(key(GLFW_KEY_D) - key(GLFW_KEY_A));
        if (in.moveY == 0) in.moveY = float(key(GLFW_KEY_W) - key(GLFW_KEY_S));
        double x = 0, y = 0;
        glfwGetCursorPos(window, &x, &y);
        if (m.mouseKnown && glfwGetWindowAttrib(window, GLFW_FOCUSED) && dt > 0) {
            in.lookX += float(x - m.mouseX) * 0.004f / dt;
            in.lookY -= float(y - m.mouseY) * 0.004f / dt;
        }
        m.mouseX = x, m.mouseY = y, m.mouseKnown = true;
        const bool space = key(GLFW_KEY_SPACE);
        in.jump = space && !m.spaceHeld;
        in.jumpHeld = space;
        m.spaceHeld = space;
        auto edge = [&](int k, bool& held, uint32_t bit) {
            const bool now = key(k);
            if (now && !held) keyPressed |= bit;
            if (now) keyHeld |= bit;
            held = now;
        };
        edge(GLFW_KEY_Q, m.qHeld, ape::Pad_Triangle);
        edge(GLFW_KEY_E, m.eHeld, ape::Pad_Circle);
        edge(GLFW_KEY_F, m.fHeld, ape::Pad_Square);
        if (key(GLFW_KEY_LEFT_SHIFT)) keyHeld |= ape::Pad_R1;
        if (key(GLFW_KEY_R)) keyHeld |= ape::Pad_L2;
    }
    const uint32_t pressed = pad.pressed | keyPressed, held = pad.buttons | keyHeld;
    in.jump = in.jump || (pad.pressed & ape::Pad_Cross) != 0;
    in.jumpHeld = in.jumpHeld || (pad.buttons & ape::Pad_Cross) != 0;
    in.circle = (pressed & ape::Pad_Circle) != 0, in.circleHeld = (held & ape::Pad_Circle) != 0;
    in.square = (pressed & ape::Pad_Square) != 0;
    in.squareHeld = (held & ape::Pad_Square) != 0;
    in.triangle = (pressed & ape::Pad_Triangle) != 0, in.triangleHeld = (held & ape::Pad_Triangle) != 0;
    in.l1 = (pressed & ape::Pad_L1) != 0, in.l1Held = (held & ape::Pad_L1) != 0;
    in.sprint = (held & ape::Pad_R1) != 0;
    in.sprintPressed = (pressed & ape::Pad_R1) != 0;   // (the other players' double tap, shots)
    in.r2 = (pressed & ape::Pad_R2) != 0;
    in.r2Held = (held & ape::Pad_R2) != 0;
    if (pressedOut) *pressedOut = pressed;
    if (heldOut) *heldOut = held;
    return in;
}

// a place next to player 1 for another player: the newest of player 1's recent footings 1.2 .. 6 m away, in sight of
// him and clear of the other players; else beside him on the ground; else where he stands
bool Job::Impl::placeMate(Mate& m, bool refill) {
    if (!w().Get(player) || !w().Get(m.entity)) return false;
    const float* p = sly.Position();
    const float eye[3]{p[0], p[1] + 1.0f, p[2]};
    auto clear = [&](const float q[3]) {
        for (const auto& o : mates)
            if (o && o.get() != &m && !o->hidden && std::hypot(o->p.Position()[0] - q[0], o->p.Position()[2] - q[2]) < 0.9f) return false;
        const float b[3]{q[0], q[1] + 1.0f, q[2]};
        return !sly.Blocked(eye, b);
    };
    float at[3]{p[0], p[1], p[2]};
    bool found = false;
    for (auto it = trail.rbegin(); it != trail.rend() && !found; ++it) {
        const float d = std::hypot((*it)[0] - p[0], (*it)[2] - p[2]);
        if (d < 1.2f || d > 6.0f || std::fabs((*it)[1] - p[1]) > 2.5f || !clear(it->data())) continue;
        std::copy(it->begin(), it->end(), at), found = true;
    }
    for (int k = 0; k < 8 && !found; ++k) {
        // (the seat's side first: player 2 on his left, player 3 on his right, player 4 behind)
        const float base = sly.Yaw() + (m.seat == 1 ? 1.5708f : m.seat == 2 ? -1.5708f : 3.1416f);
        const float a = base + float((k + 1) / 2) * (k % 2 ? 0.785f : -0.785f);
        float q[3]{p[0] + std::sin(a) * 1.3f, p[1], p[2] + std::cos(a) * 1.3f};
        float ground = 0;
        if (!sly.GroundAt(q[0], q[2], p[1] + 1.0f, &ground) || std::fabs(ground - p[1]) > 1.0f) continue;
        q[1] = ground;
        if (clear(q)) std::copy(q, q + 3, at), found = true;
    }
    m.p.Place(at, sly.Yaw());
    if (refill) m.p.Refill();
    else m.p.Placed();
    return found;
}

// a player's character in another costume where it stands (L2: Sly <-> Sly_SamuraiArmor), health kept, as player 1's
bool Job::Impl::mateCostume(Mate& m, const std::string& def) {
    world::Entity* old = w().Get(m.entity);
    if (!old || !w().Def(def)) return false;
    const world::Mat4 where = old->base;
    char name[32];
    std::snprintf(name, sizeof name, "Player%02d_Controllable", m.seat + 1);
    w().Remove(m.entity);
    world::Entity* e = w().Spawn(def, where, name, name);
    if (!e) return false;
    m.entity = e->id;
    const std::string chosen = mateDef(m.seat);
    m.costume = def == chosen ? std::string() : def;
    m.costumeOf = chosen;
    m.def = def;
    m.p.Reattach(w(), e->id);
    combatFor(*e, &m.p);
    const std::string meter = meterOf(def);
    if (meter != m.meter) {
        hideMateMeter(m);
        if (meter != hudShown && ape::Hud_Find(meter)) {
            if (!ape::Hud_Find(meter)->shown) ape::Hud_Show(meter);
            m.meter = meter;
        }
    }
    app.Trace("split screen: player %d costume %s", m.seat + 1, def.c_str());
    return true;
}

void Job::Impl::hideMateMeter(Mate& m) {
    if (m.meter.empty()) return;
    bool used = m.meter == hudShown;
    for (const auto& o : mates)
        if (o && o.get() != &m && o->meter == m.meter) used = true;
    if (!used && ape::Hud_Find(m.meter)) ape::Hud_Hide(m.meter), m.meterOut = m.meter;
    m.meter.clear();
}

// another player's own binocucom: R3 as player 1's (Job::Update): its character's frame and clips, the
// opening's equip clip, its sticks turn and zoom it, R1 its photo (or Bentley's dart), R3 / Circle put it away; the
// character waits meanwhile. Its view, frame and GUI are its own (Job::BeginView), the photo goals are everyone's.
void Job::Impl::mateBicom(Mate& m, uint32_t pressed, uint32_t held, PlayerInput& in, bool control, float dt) {
    world::Entity* e = w().Get(m.entity);
    if (!e) return;
    if (!m.bicom) {
        m.bicom = std::make_unique<Binocucom>(app);
        m.bicom->SetSeat(m.seat);
        m.bicom->ShareFrames(bicom);
        LevelSession* l = level;
        m.bicom->SetScriptRunner([l](const char* script, int entity) {
            const std::map<uint32_t, int> bindings{{ape::HashName("This"), entity}};
            l->Directors().Start(script, {}, nullptr, &bindings, nullptr, ape::Director_OneShotFlag);
        });
        Mate* mp = &m;
        m.bicom->SetShooter([this, mp](const float eye[3], const float fwd[3], float, bool fire) {
            return bicomShoot(mp->p, mp->bicomShots, mp->bicomReload, eye, fwd, fire);
        });
    }
    Binocucom& b = *m.bicom;
    if (m.bicomReload > 0) m.bicomReload = std::max(0.0f, m.bicomReload - dt);
    const bool wasUp = b.Active();
    float cam[16], fov = 55;
    m.p.Camera(cam, &fov);
    const float* p = m.p.Position();
    const float head[3] = {p[0], p[1] + 1.5f, p[2]};
    if (!wasUp) {
        if (!(pressed & ape::Pad_R3)) return;
        bicomFrame(*e, b, m.bicomShots);
        float len = 0;
        if (e->animSet)
            if (const world::AnimSetClip* c = e->animSet->Find(ape::HashName("Equip_Binocucom_Pull_Out")); c && !c->anims.empty())
                if (const world::AnimClip* a = w().Anims().Find(c->anims.front().first)) len = a->duration / (c->speed > 0 ? c->speed : 1.0f);
        b.SetOpeningCamera(cam, fov, len);
        m.bicomOpenLen = len;
    }
    b.Update(dt, pressed, held, in.lookX, in.lookY, in.moveY, head, std::atan2(cam[8], cam[10]), control && !m.p.Dead(), w(), goals);
    if (!wasUp && b.Active()) {
        app.Trace("split screen: player %d binocucom", m.seat + 1);
        if (m.bicomOpenLen > 0 && !m.p.Attached()) m.p.Act("Equip_Binocucom_Pull_Out", m.bicomOpenLen, m.p.Yaw());
    }
    if (b.Active()) in = PlayerInput{};
}

void Job::Impl::closeMateBicom(Mate& m) {
    if (m.bicom && m.bicom->Active()) m.bicom->Close();
}

void Job::Impl::hideMate(Mate& m) {
    closeMateBicom(m);
    leaveTriggers(m.seat);
    actors.Forget(&m.p);
    m.p.SuspendCollision();
    m.hidden = true;
    m.wait = 0;
    if (world::Entity* e = w().Get(m.entity)) w().SetVisible(*e, false, true);
}

void Job::Impl::removeMates() {
    for (auto& m : mates)
        if (m) {
            if (level && w().Get(m->entity)) w().Remove(m->entity);
            hideMateMeter(*m);
            leaveTriggers(m->seat);
            actors.Forget(&m->p, &sly);
            collectibles.MoveCollector(m->p, sly);
            m.reset();
        }
    trail.clear();
    actors.SetOthers({});
    eljefe.SetOthers({});
    if (earsSet) audio::SetExtraListeners({}), earsSet = false;
}

// the other players' frame (after player 1's): joining, the full-screen moments, their input, moves, actions, triggers,
// hits and pickups; the guards may target any of them
void Job::Impl::updateMates(float dt, bool control) {
    if (!coop::On()) {
        if (std::any_of(mates.begin(), mates.end(), [](const auto& m) { return m != nullptr; })) removeMates();
        return;
    }
    world::Entity* pe = w().Get(player);
    // player 1's footing, every 0.2 s on the ground (where the others join)
    if (pe && control && sly.Grounded() && (trailClock += dt) >= 0.2f) {
        trailClock = 0;
        trail.push_back({sly.Position()[0], sly.Position()[1], sly.Position()[2]});
        if (trail.size() > 30) trail.erase(trail.begin());
    }
    const bool full = fullScreenMoment() || !pe;
    // (tests, SLY4_COOP_HURT's player 1, to compare the meters' damage side by side)
    static const char* hurt1 = std::getenv("SLY4_COOP_HURT");
    if (hurt1 && pe)
        for (const char* q = hurt1; q && *q;) {
            int who = 0, f = 0;
            float n = 0;
            if (std::sscanf(q, "%d@%d:%f", &who, &f, &n) == 3 && who == 1 && f == app.Frame()) {
                const float from[3]{sly.Position()[0] + 1.0f, sly.Position()[1], sly.Position()[2]};
                sly.Damage(n, from);
                app.Trace("split screen: player 1 hurt %.0f (health %.0f)", n, sly.Health());
            }
            q = std::strchr(q, ',');
            if (q) ++q;
        }
    std::vector<Player*> others;
    std::vector<ElJefe::Host::Other> bossOthers;
    std::vector<audio::Listener> ears;
    for (int k = 0; k < 3; ++k) {
        const int seat = k + 1;
        auto& slot = mates[size_t(k)];
        if (!(seat < coop::Players() && coop::Seated(seat) && pe)) {
            if (slot) {
                if (w().Get(slot->entity)) w().Remove(slot->entity);
                hideMateMeter(*slot);
                leaveTriggers(seat);
                actors.Forget(&slot->p, &sly);
                collectibles.MoveCollector(slot->p, sly);
                app.Trace("split screen: player %d left", seat + 1);
                slot.reset();
            }
            continue;
        }
        std::string def = mateDef(seat);
        if (!slot) {
            slot = std::make_unique<Mate>();
            slot->seat = seat;
        }
        Mate& m = *slot;
        // (its costume while worn: the character it chose stays its choice)
        if (!m.costume.empty() && m.costumeOf == def) def = m.costume;
        else m.costume.clear();
        if (!w().Def(def) || animsNeedData(def)) {
            // (a character this level lacks, or whose clips it did not stream in: GameApp loads it with the
            // next level, game/actorload.h; the debug menu's Co-Op page reloads the level for it)
            if (m.missing != def)
                app.Trace("split screen: player %d's %s is not in this level%s", seat + 1, def.c_str(), w().Def(def) ? " (its clips are not)" : ""),
                    m.missing = def;
            continue;
        }
        m.missing.clear();
        m.p.ShareCollision(sly);
        if (m.entity >= 0 && (m.def != def || !w().Get(m.entity))) {
            closeMateBicom(m);
            if (w().Get(m.entity)) w().Remove(m.entity);
            m.entity = -1;
        }
        if (m.entity < 0) {
            // the seat's companion (a goal's associatedPlayerN, placeCompanions) gives way to the mate
            if (seat >= 1 && size_t(seat - 1) < companions.size()) {
                if (w().Get(companions[size_t(seat - 1)])) w().Remove(companions[size_t(seat - 1)]);
                companions[size_t(seat - 1)] = -1;
            }
            char name[32];
            std::snprintf(name, sizeof name, "Player%02d_Controllable", seat + 1);
            world::Entity* e = w().Spawn(def, pe->base, name, name);
            if (!e) continue;
            const bool wasShown = !m.hidden;
            m.entity = e->id, m.def = def;
            m.p.Attach(w(), m.entity);
            // (its own meter, when it is not player 1's: shown, drawn in its view only: Job::BeginView)
            const std::string meter = meterOf(def);
            if (meter != m.meter) {
                hideMateMeter(m);
                if (meter != hudShown && ape::Hud_Find(meter) && !hudShown.empty()) {
                    if (!ape::Hud_Find(meter)->shown) ape::Hud_Show(meter);
                    world::Hud3D_SetVisible(meter, false);
                    m.meter = meter;
                }
            }
            combatFor(*e, &m.p);
            app.Trace("split screen: player %d is %s", seat + 1, def.c_str());
            if (const double ms = coop::TakePickMs(seat, def); ms >= 0) {   // (the switch's time, the memory)
                double rss = 0, peak = 0;
                coop::MemoryMB(&rss, &peak);
                app.Trace("split screen: player %d's switch to %s took %.0f ms (resident %.0f MB, peak %.0f MB)", seat + 1, def.c_str(), ms, rss, peak);
            }
            hideMate(m);
            if (wasShown && !full) m.hidden = false, w().SetVisible(*e, true, true), placeMate(m);
        }
        m.p.CopyAbilities(sly);
        if (full) {
            if (!m.hidden) hideMate(m);
            continue;
        }
        if (soloMoment()) {
            closeMateBicom(m);   // (a conversation's frame is player 1's, full screen)
            if (!m.hidden) {   // (waits where it is)
                char name[32];
                std::snprintf(name, sizeof name, "Player%02d_Controllable", seat + 1);
                others.push_back(&m.p), bossOthers.push_back({&m.p, name});
            }
            continue;
        }
        if (m.hidden) {
            // (joins once player 1 is free to play, on his feet, for half a second)
            m.wait = control && sly.Grounded() ? m.wait + dt : 0.0f;
            if (m.wait < 0.5f) continue;
            m.hidden = false;
            if (world::Entity* e = w().Get(m.entity)) w().SetVisible(*e, true, true);
            placeMate(m);
            m.inWorld = 0;
            app.Trace("split screen: player %d joins at %.2f %.2f %.2f", seat + 1, m.p.Position()[0], m.p.Position()[1], m.p.Position()[2]);
        }
        // (player 1 moved far by the game: a checkpoint, a door, a teleport: brought along)
        {
            const float* a = m.p.Position();
            const float* b = sly.Position();
            if (std::hypot(a[0] - b[0], a[2] - b[2]) > 40.0f || std::fabs(a[1] - b[1]) > 25.0f) placeMate(m);
        }
        m.inWorld += dt;
        const ape::PadState* pad = coop::Pad(seat);
        uint32_t pressed = 0, held = 0;
        PlayerInput in = mateInput(m, pad ? *pad : ape::PadState{}, dt, &pressed, &held);
        // its own binocucom (R3): the character waits while it looks
        mateBicom(m, pressed, held, in, control, dt);
        const bool looking = m.bicom && m.bicom->Active();
        // L2: the episode's costume on / off, as player 1's (Sly only; the samurai armor)
        {
            const bool l2 = (held & ape::Pad_L2) != 0;
            if (l2 && !m.l2Held && control && !looking && m.p.Grounded()) {
                if (m.p.Samurai()) mateCostume(m, "Sly");
                else if (m.p.Character() == Player::Kind::Sly && w().Def("Sly_SamuraiArmor") &&
                         (!progress::Loaded() || progress::CostumeUnlocked("Sly_SamuraiArmor")))
                    mateCostume(m, "Sly_SamuraiArmor");
            }
            m.l2Held = l2;
        }
        const bool mcontrol = control && !looking;
        // the actions (pickpocket, takedown, Murray's barrels, Bentley's bombs) as player 1's, with this player
        Player* first = actors.SetPlayer(&m.p);
        actors.Sneak(in);
        m.interactCandidate = {};
        const bool inUse = holdInteract(m.interactHold, in, seat, dt);
        if (mcontrol && !inUse) {
            // the Interact list's entity (a teleporter, a console, a treasure): Circle uses it (FUN_001978f0's button
            // 8, the prompt's $BUTTON_FIRE3), before the pickpocket -- the use state (1, 6) takes it (holdInteract)
            if (const InteractPick pick = interactFor(m.p, m.entity); pick.any()) {
                m.interactCandidate = pick;
                if (!mateCandidate.any()) mateCandidate = pick;
                if (in.circle) enterInteract(m.interactHold, pick, in);
            }
            actors.PickpocketReady();
            if (in.circle && actors.Pickpocket()) in.circle = false;
            if (bool square = false; actors.Takedown(in, &square) && square) goals.Button("AttackPri");
            actors.Carry(in);
        }
        actors.BombInput(in, dt, mcontrol);
        actors.SetPlayer(first);
        // (El Jefe's tower camera: each player's own, behind that player on the line from him)
        {
            float mv[16], mf = 55;
            const bool over = mateViewOverride && eljefe.Camera(mv, &mf, &m.p);
            m.p.SetViewOverride(over ? mv : nullptr, mf);
        }
        m.p.SetScriptHeld(level && level->Directors().Held(m.entity));
        for (const std::string& trigger : m.p.Update(dt, in, mcontrol)) {
            if (triggersOff.count(ape::HashName(trigger))) continue;
            app.Trace("trigger %s (player %d)", trigger.c_str(), seat + 1);
            goals.Event("triggerEnter", trigger, "");
            // (the trigger scripts: the prompts, the dialogue; the weather follows player 1's camera, his alone)
            if (!weatherTrigger(trigger)) enterBy(seat, trigger);
            camTriggerEnter(m.p, trigger);
            // (the hub: as for player 1 there, Hub's half second, the triggers a player arrives in do not count)
            if (onTrigger && m.inWorld >= 0.5f) onTrigger(trigger, seat);
            applyDeathTrigger(m.p, trigger);
        }
        for (const std::string& trigger : m.p.Exited()) exitBy(seat, trigger), camTriggerExit(m.p, trigger);
        actors.HitSpringImpacts(m.p);
        actors.HitCharacterImpacts(m.p);
        // (the searchlights see every player: the helicopters' alert)
        lights.Update(w(), m.p.Position(), Player::kRadius, Player::kHeight, mcontrol && !m.p.Dead() && !failCutscene && !jobFail.active);
        float c[3]{0, 0, 0}, r = 0, dmg = 0;
        if (m.p.Hit(c, &r, &dmg)) {
            // (the attack's collider, each target once per attack)
            if (const Player::HitVolume* v = m.p.HitVol()) {
                actors.Hit(*v, m.p.Position(), size_t(seat));
                damageSwitches.Hit(w(), sly, *v, DamageSwitches::Damage::Melee, seat);
            }
            if (const Player::HitVolume* v = m.p.HitVol(); v && (v->multiHit || v->id != m.jefeHitBy)) m.jefeHitBy = v->id, eljefe.Hit(c, r, dmg);
            critters.Hit(c, r);   // (the critters in its reach die, OneHitKill)
        }
        if (!m.p.Dead()) collectibles.Update(m.p.Position());
        if (!m.p.Used().empty()) goals.Button(m.p.Used());
        if (dbg::Invincible()) m.p.SetHealth(m.p.HealthMax());
        if (dbg::InfiniteItems()) m.p.SetPower(m.p.PowerMax());
        // (tests: SLY4_COOP_HURT=i@frame:n,... player i (2..4) takes n damage at that frame)
        static const char* hurt = std::getenv("SLY4_COOP_HURT");
        if (hurt)
            for (const char* q = hurt; q && *q;) {
                int who = 0, f = 0;
                float n = 0;
                if (std::sscanf(q, "%d@%d:%f", &who, &f, &n) == 3 && who == seat + 1 && f == app.Frame()) {
                    const float from[3]{m.p.Position()[0] + 1.0f, m.p.Position()[1], m.p.Position()[2]};
                    m.p.Damage(n, from);
                    app.Trace("split screen: player %d hurt %.0f (health %.0f)", seat + 1, n, m.p.Health());
                }
                q = std::strchr(q, ',');
                if (q) ++q;
            }
        // (tests: SLY4_COOP_TP=i@frame:x,y,z;... player i (2..4) put there at that frame)
        static const char* tp = std::getenv("SLY4_COOP_TP");
        if (tp)
            for (const char* q = tp; q && *q;) {
                int who = 0, f = 0;
                float at[3];
                if (std::sscanf(q, "%d@%d:%f,%f,%f", &who, &f, &at[0], &at[1], &at[2]) == 5 && who == seat + 1 && f == app.Frame()) {
                    m.p.Teleport(at, true);
                    app.Trace("split screen: player %d put at %.2f %.2f %.2f", seat + 1, at[0], at[1], at[2]);
                }
                q = std::strchr(q, ';');
                if (q) ++q;
            }
        // its meter's shown value (eased as player 1's, over the meter's InterpDuration)
        {
            const float target = m.p.HealthMax() > 0 ? std::clamp(m.p.Health() / m.p.HealthMax(), 0.0f, 1.0f) : 1.0f;
            float interp = 0.5f;
            // (its own meter's InterpDuration: the one its view draws)
            const std::string& own = m.meter.empty() ? hudShown : m.meter;
            if (const ape::Hud* h = ape::Hud_Find(own); h && h->node) h->node.GetFloat(ape::HashName("InterpDuration"), &interp, 0.5f);
            if (m.hudHealth < 0 || interp <= 0) m.hudHealth = target;
            else if (m.hudHealth < target) m.hudHealth = std::min(target, m.hudHealth + dt / interp);
            else m.hudHealth = std::max(target, m.hudHealth - dt / interp);
        }
        others.push_back(&m.p);
        {
            char name[32];
            std::snprintf(name, sizeof name, "Player%02d_Controllable", seat + 1);
            bossOthers.push_back({&m.p, name});
        }
        // its ear (the sounds are heard from the nearest player): as player 1's (LevelSession::Update), its view's
        // orientation and the place blended from its character toward its camera
        float cm[16], fov = 55;
        m.p.Camera(cm, &fov);
        const float wgt = app.TuneFloat("Audio.DefaultListenerPosCameraWeight");
        const float* q = m.p.Position();
        audio::Listener ear;
        ear.pos = {std::lerp(q[0], cm[12], wgt), std::lerp(q[1], cm[13], wgt), std::lerp(q[2], cm[14], wgt)};
        auto n3 = [](float x, float y, float z) {
            const float l = std::sqrt(x * x + y * y + z * z);
            return l > 0 ? audio::Vec3{x / l, y / l, z / l} : audio::Vec3{0, 0, -1};
        };
        ear.forward = n3(-cm[8], -cm[9], -cm[10]);
        ear.up = n3(cm[4], cm[5], cm[6]);
        ears.push_back(ear);
    }
    actors.SetOthers(std::move(others));
    eljefe.SetOthers(std::move(bossOthers));
    if (!ears.empty() || earsSet) audio::SetExtraListeners(ears), earsSet = !ears.empty();
}


void Job::Update(float dt, const ape::PadState& padIn) {
    Impl& j = *m;
    if (!j.level) return;
    perf::Lap lap;   // (developers, SLY4_PERF, game/perfprobe.h)
    camshake::Frame(dt);   // (the shakes' time before this frame's directors add new ones)
    j.collectibles.Tick(dt);
    // the actor the level was reloaded for (GameApp::ReloadWithActor), once the player is there
    if (j.w().Get(j.player)) {
        std::string actor, why;
        float at[3]{}, yaw = 0;
        at[1] = -1e30f;
        if (j.app.TakeActorSwap(&actor, at, &yaw)) {
            if (actor != j.playerDef && !j.swapTo(actor, &why)) j.app.Trace("actors: swap to %s: %s", actor.c_str(), why.c_str());
            if (at[1] > -1e29f) j.sly.Teleport(at);
            j.app.Trace("actors: playing %s", j.playerDef.c_str());
        }
    }
    // the player's sounds take their AttachTypePlayer; the audio listener leans toward the player
    j.dark.update(dt);
    j.w().soundPlayer = j.player;
    if (!j.w().sneaking) j.w().sneaking = [&j](int id) { return id == j.player && j.actors.SneakMove(&j.sly); };
    // the playable characters' surface types for their footsteps / climb sounds (register 1); the others' are
    // not tracked (their sounds keep the program's default child)
    if (!j.w().surfaceType)
        j.w().surfaceType = [&j](int id) {
            if (id == j.player && j.player >= 0) return int(j.sly.SurfaceType());
            for (const auto& mt : j.mates)
                if (mt && !mt->hidden && mt->entity == id) return int(mt->p.SurfaceType());
            return -1;
        };
    j.level->SetListenerTarget(j.w().Get(j.player) ? j.sly.Position() : nullptr);
    SLY4_PERF_MARK(lap, "job.start");
    ape::PadState pad = padIn;
    Pilot& pilot = RoutePilot(j.app);
    if (pilot.Active()) {
        PilotState s;
        s.frame = j.app.Frame();
        std::copy(j.sly.Position(), j.sly.Position() + 3, s.pos);
        s.camYaw = j.sly.CameraYaw();
        s.goal = j.goals.CurrentName();
        s.control = j.playerControl && !j.cinematic && j.w().Get(j.player);
        s.cameraLook = j.cameraLook.has_value();
        s.grounded = j.sly.Grounded();
        s.climbing = j.sly.State() == Player::Mode::Climb;
        s.messageBox = j.messageBox;
        s.foes = j.actors.Foes();
        s.qte = j.qte.active || j.mash.active;
        s.sentry = [&j](const std::string& name, float* u, float* speed) { return j.sentries.Sweep(name, u, speed); };
        s.fishing = j.fishing.Active();
        if (s.fishing) s.fishHasTarget = j.fishing.PilotView(s.fishMagnet, s.fishTarget, s.fishAx, s.fishAz, &s.fishCapture);
        pilot.Step(s, pad);
    }
    // (developers, SLY4_BOSS_AUTOPLAY=1: El Jefe's fight played by pad input: the samurai armor on, the shield swung at
    // his reflectable fireballs, his stun used for shield swings, away from his grab, jumps over the beams)
    static const bool bossAuto = std::getenv("SLY4_BOSS_AUTOPLAY") != nullptr;
    if (bossAuto && j.eljefe.Active() && j.w().Get(j.player) && j.playerControl && !j.cinematic) {
        static bool holding = false;
        static float holdTime = 0;
        const float* p = j.sly.Position();
        const float* e = j.eljefe.Position();
        float dx = e[0] - p[0], dz = e[2] - p[2];
        const float d = std::hypot(dx, dz);
        if (d > 1e-3f) dx /= d, dz /= d;
        auto stick = [&](float x, float z) {
            const float cy = std::cos(j.sly.CameraYaw()), sn = std::sin(j.sly.CameraYaw());
            const float mx = -x * cy + z * sn, my = x * sn + z * cy;
            pad.lx = uint8_t(std::clamp(128.0f + mx * 127.0f, 0.0f, 255.0f));
            pad.ly = uint8_t(std::clamp(128.0f - my * 127.0f, 0.0f, 255.0f));
        };
        if (!j.sly.Samurai()) {
            if (j.sly.Grounded() && (j.app.Frame() % 20) == 0) pad.buttons |= ape::Pad_L2;
        } else if (j.eljefe.State() == ElJefe::Stunned) {
            if (d > 2.0f) stick(dx, dz);
            else {
                stick(dx * 0.3f, dz * 0.3f);
                holdTime += dt;
                // (the shield's swing needs Square held for its ChargeMin, 0.25 s, then released: SlySam_AttackPrimary)
                if (holdTime < 0.35f) pad.buttons |= ape::Pad_Square, pad.pressed |= holdTime <= dt ? ape::Pad_Square : 0u;
                else if (!j.sly.MoveActive()) holdTime = 0;   // (the swing over: the next charge)
            }
        } else if (j.eljefe.Fighting()) {
            holdTime = 0;
            const float in = j.eljefe.Incoming();
            if (d < 6.5f) stick(-dx, -dz);
            else if (d > 10.0f) stick(dx, dz);
            // (the shield's swing holds the armor in place for its clip, no jumps: no charge while the swords'
            // beams are out)
            if (in > 0 && in < 9.0f && j.eljefe.State() != ElJefe::Stunned && (holding || !j.eljefe.Swords())) {
                // (the charge, released as it arrives)
                if (!holding) pad.pressed |= ape::Pad_Square, holding = true;
                if (in > 2.4f) pad.buttons |= ape::Pad_Square;
                else holding = false;
                stick(dx * 0.6f, dz * 0.6f);
            } else if (holding) holding = false;
            const float ring = j.eljefe.RingEdge();
            if ((j.eljefe.Swords() || (ring >= 0 && ring < 1.2f)) && j.sly.Grounded()) pad.pressed |= ape::Pad_Cross, pad.buttons |= ape::Pad_Cross;
        }
    }
    // a recorded route: the boss autoplay's buttons as the replay sees them (edges of the held buttons), then
    // the frame's pad recorded (tools/japan-boss-route.sh)
    if (bossAuto && pilot.Recording()) {
        static uint32_t held = 0;
        pad.pressed = padIn.pressed | (pad.buttons & ~held);
        held = pad.buttons;
    }
    pilot.Commit(j.app.Frame(), pad);
    j.updateJobFailFx(dt);
    j.updateBoxFx(dt);
    if (j.jobFail.active) {
        // (the world held under the screen; Cross: Try Again)
        j.jobFail.time += dt;
        static const bool autoplayRetry = std::getenv("SLY4_GOAL_AUTOPLAY") != nullptr;
        if (j.jobFail.time > 0.5f && ((pad.pressed & ape::Pad_Cross) || autoplayRetry)) j.retryJobFail();
        ape::Hud_Update(dt);
        return;
    }
    if (j.messageBox) {
        // (the game holds under the message box; Cross closes it, as the original's autosave warning)
        j.holdUnderBox();
        static const bool autoplayClose = std::getenv("SLY4_GOAL_AUTOPLAY") != nullptr;
        const bool no = j.boxAsk && (pad.pressed & ape::Pad_Circle) && !autoplayClose;
        if ((pad.pressed & ape::Pad_Cross) || autoplayClose || no) {
            // (the Prompt HUD's lifetime: Prompt_Lifetime "Accept" plays .Thiefnet_Yes, "Cancel" .Thiefnet_No, its
            // "Intro" .PopUpBox; RPCS3 intro2t)
            ape::Hud_LifetimeSounds("Prompt", no ? "Cancel" : "Accept");
            ape::Hud_Hide("Prompt");
            j.messageBox = false;
            for (const std::string& name : j.boxHeld) ape::Hud_Pause(name, false);
            j.boxHeld.clear();
            j.app.Trace("message box closed%s", j.boxAsk ? (no ? " (no)" : " (yes)") : "");
            std::function<void()> yes = std::exchange(j.boxYes, {});
            std::function<void()> noFn = std::exchange(j.boxNo, {});
            j.boxAsk = false;
            if (!no && yes && !autoplayClose) yes();
            else if (no && noFn) noFn();
        }
        ape::Hud_Update(dt);
        return;
    }
    // the movie: decoded at its pace. The app's movie state (12, FUN_004890c0) skips the movie playing on a Circle press
    // (the next of a list then starts); Cross, Square, Triangle and START (pressed or held 2 s) do not (RPCS3 yes2,
    // notes/PROGRESS.md)
    if (j.movie) {
        j.movieTime += dt;
        while (j.movieHaveNext && j.movieNext.seconds <= j.movieTime + 1e-4) {
            if (j.movieTexture) agl::DestroyTexture2D(j.movieTexture);
            j.movieTexture = agl::CreateTexture2D(j.movieNext.width, j.movieNext.height, j.movieNext.rgba.data());
            j.movieHaveNext = j.movie->Next(&j.movieNext);
        }
        const bool over = !j.movieHaveNext && j.movieTime >= float(double(j.movie->FramesDecoded()) * j.movie->FrameSeconds());
        if (over || (pad.pressed & ape::Pad_Circle)) {
            j.app.Trace("movie %s at %.2f s", over ? "over" : "skipped", j.movieTime);
            j.movie.reset();
            if (j.movieTexture) agl::DestroyTexture2D(j.movieTexture), j.movieTexture = 0;
            j.nextMovie();   // (a list's next movie)
        }
        j.level->Update(dt);
        return;
    }
    if (j.qte.active) {
        if (j.qte.limit > 0 && j.qte.time >= j.qte.limit) {
            j.qte.active = false;
            j.app.Trace("qte: time out");
        } else if (pad.pressed & j.qte.button) {
            j.qte.active = false;
            j.app.Trace("qte: input accepted at %.2f s", j.qte.time + dt);
        }
        j.qte.time += dt;
    }
    if (j.mash.active) j.updateMash(dt, (pad.pressed & j.mash.button) != 0);
    // a freeze screen: the world holds but for its FreezeEntity entities and the camera; the directors and the HUDs run
    if (j.freeze.active) {
        j.updateFreeze(dt);
        j.level->Update(dt);
        // FUN_00491730 still updates the subtitle timer in freeze-screen state 8.
        j.cine.Update(dt);
        // The director waiting for the card resumes before the goals do.
        // Reap its queue entry so the next goal can show its ticker.
        if (!j.freeze.active) j.updateIgcQueue();
        return;
    }
    SLY4_PERF_MARK(lap, "job.pre");
    j.critters.Update(dt);
    SLY4_PERF_MARK(lap, "critters");
    if (j.failCutscene) {
        bool running = false;
        for (ape::Director* d : j.level->Directors().All())
            if (d == j.failCutscene) running = !d->ended && !d->Finished();
        if (!running) {
            j.failCutscene = nullptr;
            j.app.Trace("fail cutscene over");
            j.showJobFail();
        }
    }
    j.goals.Update(dt);
    SLY4_PERF_MARK(lap, "goals");
    j.updateIgcQueue();
    j.updateGoalCounter();
    j.updateTicker();
    j.updateGoalTimer();
    if (!j.job.empty() && j.goals.Done() && !std::exchange(j.jobDone, true)) j.app.JobDone(j.job);   // (the save: game/progress.h)
    PlayerInput in;
    auto axis = [](uint8_t v) {
        const float f = (float(v) - 128.0f) / 127.0f;
        return std::fabs(f) < 0.15f ? 0.0f : std::clamp(f, -1.0f, 1.0f);
    };
    in.moveX = axis(pad.lx), in.moveY = -axis(pad.ly);
    in.lookX = axis(pad.rx), in.lookY = -axis(pad.ry);
    uint32_t keyPressed = 0, keyHeld = 0;
    // the keyboard: WASD moves (the menus' d-pad), the mouse turns the camera (like Sly 2 / 3 on the PC); not while
    // another player of the split screen has the keyboard + mouse (game/localcoop.h)
    if (GLFWwindow* window = j.app.Window(); window && !j.app.Cfg().headless && coop::KeyboardSeat() < 0) {
        auto key = [&](int k) { return glfwGetKey(window, k) == GLFW_PRESS; };
        if (in.moveX == 0) in.moveX = float(key(GLFW_KEY_D) - key(GLFW_KEY_A));
        if (in.moveY == 0) in.moveY = float(key(GLFW_KEY_W) - key(GLFW_KEY_S));
        double x = 0, y = 0;
        glfwGetCursorPos(window, &x, &y);
        if (j.mouseKnown && glfwGetWindowAttrib(window, GLFW_FOCUSED) && dt > 0) {
            in.lookX += float(x - j.mouseX) * 0.004f / dt;
            in.lookY -= float(y - j.mouseY) * 0.004f / dt;
        }
        j.mouseX = x, j.mouseY = y, j.mouseKnown = true;
        // (Space is the menus' START; in the level it is Cross, the jump)
        const bool space = key(GLFW_KEY_SPACE);
        in.jump = space && !j.spaceHeld;
        in.jumpHeld = space;
        j.spaceHeld = space;
        // (Q is Triangle, as the Hackpack's default keys; E Circle: attach, pickpocket, use; F Square: attack)
        auto edge = [&](int k, bool& held, uint32_t bit) {
            const bool now = key(k);
            if (now && !held) keyPressed |= bit;
            if (now) keyHeld |= bit;
            held = now;
        };
        edge(GLFW_KEY_Q, j.qHeld, ape::Pad_Triangle);
        edge(GLFW_KEY_E, j.eHeld, ape::Pad_Circle);
        edge(GLFW_KEY_F, j.fHeld, ape::Pad_Square);
        if (key(GLFW_KEY_LEFT_SHIFT)) keyHeld |= ape::Pad_R1;
        // (B is R3, the binocucom; the left mouse button R1 while it is up: the photo)
        const bool click = glfwGetMouseButton(window, GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS;
        edge(GLFW_KEY_B, j.bHeld, ape::Pad_R3);
        if (click && !j.clickHeld && j.bicom.Active()) keyPressed |= ape::Pad_R1;
        j.clickHeld = click;
    }
    const uint32_t pressed = pad.pressed | keyPressed, held = pad.buttons | keyHeld;
    in.jump = in.jump || (pad.pressed & ape::Pad_Cross) != 0;
    in.jumpHeld = in.jumpHeld || (pad.buttons & ape::Pad_Cross) != 0;
    in.circle = (pressed & ape::Pad_Circle) != 0, in.circleHeld = (held & ape::Pad_Circle) != 0;
    in.square = (pressed & ape::Pad_Square) != 0;
    in.squareHeld = (held & ape::Pad_Square) != 0;
    in.triangle = (pressed & ape::Pad_Triangle) != 0, in.triangleHeld = (held & ape::Pad_Triangle) != 0;
    in.l1 = (pressed & ape::Pad_L1) != 0, in.l1Held = (held & ape::Pad_L1) != 0;
    in.sprint = (held & ape::Pad_R1) != 0;
    in.sprintPressed = (pressed & ape::Pad_R1) != 0;
    in.r2 = (pressed & ape::Pad_R2) != 0;
    in.r2Held = (held & ape::Pad_R2) != 0;
    bool control = j.playerControl && !j.cinematic;
    // the fishing minigame: the stick moves the magnet, Cross catches; the character waits
    if (j.fishing.Active()) {
        // (the original's pad bits: 0x80 Cross, 0x40 Circle, 0x20 Square, 0x10 Triangle; the rest one bit each)
        uint32_t bits = 0;
        const std::pair<uint32_t, uint32_t> map[] = {{ape::Pad_Cross, 0x80u}, {ape::Pad_Circle, 0x40u}, {ape::Pad_Square, 0x20u},
                                                     {ape::Pad_Triangle, 0x10u}, {ape::Pad_L1, 0x400u}, {ape::Pad_R1, 0x800u},
                                                     {ape::Pad_L2, 0x100u}, {ape::Pad_R2, 0x200u}};
        for (const auto& [ours, theirs] : map)
            if (pressed & ours) bits |= theirs;
        j.fishing.Update(dt, pad, bits);
        control = false;
        // (FUN_003b6c30's other phase, every frame: the meter's outro, FUN_0036d288)
        if (!j.hudShown.empty())
            if (ape::Hud* mh = ape::Hud_Find(j.hudShown); mh && mh->shown) ape::Hud_Hide(j.hudShown);
    }
    // the QTE minigame: the face buttons are its input; the character is its (+0xb8 0x40000000, vf 0xb0)
    if (j.qteGame.Active()) {
        uint32_t bits = 0, heldBits = 0;
        const std::pair<uint32_t, uint32_t> map[] = {{ape::Pad_Cross, 0x80u}, {ape::Pad_Circle, 0x40u}, {ape::Pad_Square, 0x20u},
                                                     {ape::Pad_Triangle, 0x10u}};
        for (const auto& [ours, theirs] : map) {
            if (pressed & ours) bits |= theirs;
            if (held & ours) heldBits |= theirs;
        }
        j.qteGame.Update(dt, heldBits, bits, motion::ShakeChannels());
        control = false;
    }
    // the shake step's prompt for a shake without the SIXAXIS: the original shows FX_Shake (the shaken pad);
    // the stick's waggle / the mouse's swipe add their hint in RightButtonAction
    {
        const std::string want = j.qteGame.Shaking() ? motion::ShakePrompt() : std::string();
        if (want != j.shakePrompt) {
            if (!want.empty()) ape::Hud_Show("RightButtonAction", want, -1);
            else if (const ape::Hud* h = ape::Hud_Find("RightButtonAction"); h && h->shown) ape::Hud_Hide("RightButtonAction");
            j.shakePrompt = want;
        }
    }
    // (the local split screen: while another player's death plays, nobody moves)
    if ((coop::On() || j.death.restart) && j.death.BeforeRespawn() && !j.sly.Dead()) control = false;
    if (j.cinematic) j.cineCamera = true;
    // (the other players play on while player 1 looks through his binocucom: their control is the game's)
    const bool matesControl = control;
    // the binocucom is the character's own state group 2 (FUN_0013fe78): his movement state goes on under it with
    // the stick held still -- standing, on a rope, on a pole. Player::Update without control is the cutscenes' (it lets go
    // of any climb path and falls), so the character keeps his control while only the input is zeroed
    bool bicomHold = false;
    // the binocucom (R3): a first-person view, the photo goals' R1; the character waits meanwhile
    if (world::Entity* pe = j.w().Get(j.player)) {
        const bool wasUp = j.bicom.Active();
        float cam[16], fov = 55;
        j.sly.Camera(cam, &fov);
        const float* p = j.sly.Position();
        const float head[3] = {p[0], p[1] + 1.5f, p[2]};
        if (!wasUp) {
            j.bicomFrame(*pe);
            // (the opening: the AnimSet's Equip_Binocucom_Pull_Out, its length at the clip's speed)
            float len = 0;
            if (pe->animSet)
                if (const world::AnimSetClip* c = pe->animSet->Find(ape::HashName("Equip_Binocucom_Pull_Out")); c && !c->anims.empty())
                    if (const world::AnimClip* a = j.w().Anims().Find(c->anims.front().first))
                        len = a->duration / (c->speed > 0 ? c->speed : 1.0f);
            j.bicom.SetOpeningCamera(cam, fov, len);
            j.bicomOpenLen = len;
        }
        j.bicom.Update(dt, pressed, held, in.lookX, in.lookY, in.moveY, head, std::atan2(cam[8], cam[10]), control, j.w(), j.goals);
        // (on a rope / climb path / ledge he stays there, the input held still: FUN_0013fe78 plays the clip only
        // when nothing holds him; Act's Action mode let go of the rope and he fell)
        if (!wasUp && j.bicom.Active() && j.bicomOpenLen > 0 && !j.sly.Attached())
            j.sly.Act("Equip_Binocucom_Pull_Out", j.bicomOpenLen, j.sly.Yaw());
        // (the character stays in view until the camera cuts to the eye; with the split screen on, hidden in
        // its own view only, Job::BeginView, and the HUDs too: the other players still see it and theirs)
        const bool firstPerson = j.bicom.Active() && !j.bicom.Equipping() && !coop::On();
        if (firstPerson != j.bicomHidden) j.w().SetVisible(*pe, !firstPerson, true), j.bicomHidden = firstPerson;
        if (j.bicom.Active() != wasUp) {
            if (j.bicom.Active() && !coop::On()) {   // (with the split screen on: the HUDs per view)
                j.bicomHuds.clear();
                for (const auto& [name, hud] : ape::Hud_All())
                    if (hud->shown)
                        j.bicomHuds.emplace_back(name, !hud->texts.empty() && hud->texts[0].frame ? hud->texts[0].frame->string : std::string());
                for (const auto& [name, msg] : j.bicomHuds) ape::Hud_Hide(name);
            } else if (!j.bicom.Active()) {
                for (const auto& [name, msg] : j.bicomHuds) ape::Hud_Show(name, msg);
                j.bicomHuds.clear();
            }
        }
        if (j.bicom.Active()) {
            in = PlayerInput{};
            bicomHold = control;
            control = false;
        }
    } else if (j.bicom.Active()) {
        j.bicom.Close();
    }
    // L2: the episode's costume on / off ("Press $BUTTON_L2_ANIM to toggle the previously selected costume
    // on and off"; Japan's: the samurai armor, Sly only; keyboard R)
    {
        bool l2 = (held & ape::Pad_L2) != 0;
        if (GLFWwindow* window = j.app.Window(); window && !j.app.Cfg().headless && coop::KeyboardSeat() < 0)
            l2 = l2 || glfwGetKey(window, GLFW_KEY_R) == GLFW_PRESS;
        if (l2 && !j.l2Held && control && j.w().Get(j.player) && j.sly.Grounded()) {
            if (j.sly.Samurai()) j.switchCostume("Sly");
            else if (j.sly.Character() == Player::Kind::Sly && j.w().Def("Sly_SamuraiArmor") &&
                     (!progress::Loaded() || progress::CostumeUnlocked("Sly_SamuraiArmor")) &&
                     !(j.job == "Japan_Breakout" && j.goals.CurrentName() == "Collect the Armor Pieces"))
                j.switchCostume("Sly_SamuraiArmor");   // (Breakout collects its pieces first)
        }
        j.l2Held = l2;
    }
    // the Interact list's entity (a teleporter: the hacking console, the skylight; FUN_001978f0, FUN_0048fce0's
    // "$BUTTON_FIRE3 $STR_INTERACT_ENTER"): Circle uses it (the ground state's button 8)
    {
        j.teleporters.ClearListed();
        const bool held = j.holdInteract(j.interactHold, in, 0, dt);
        j.interactCandidate = control && !held && j.w().Get(j.player) ? j.interactFor(j.sly, j.player) : Job::Impl::InteractPick{};
        j.mateCandidate = {};
        // (the use state (1, 6) takes the press: holdInteract uses it on its first frame, the next)
        if (in.circle && j.interactCandidate.any())
            j.enterInteract(j.interactHold, j.interactCandidate, in);
    }
    // the guards: Sly tiptoes near an unaware one; Circle behind one picks his pocket, Square behind one takes him down
    // ("$BUTTON_CIRCLE $STR_PICKPOCKET", the stealth slam); Bentley's Triangle drops a bomb, L1 throws one
    SLY4_PERF_MARK(lap, "job.input");
    j.actors.Sneak(in);
    if (control && j.w().Get(j.player)) {
        j.actors.PickpocketReady();
        if (in.circle && j.actors.Pickpocket()) in.circle = false;
        if (bool square = false; j.actors.Takedown(in, &square) && square) j.goals.Button("AttackPri");
        j.actors.Carry(in);
    }
    j.actors.BombInput(in, dt, control);
    // El Jefe's tower camera while he fights: the view, the stick along it
    {
        float m16[16], fov = 55;
        const bool over = j.eljefe.Active() && control && j.eljefe.Camera(m16, &fov);
        if (over) j.sly.SetViewOverride(m16, fov);
        else j.sly.SetViewOverride(nullptr);
        // (the other players of the split screen take the same view)
        j.mateViewOverride = over;
        if (over) std::copy(m16, m16 + 16, j.mateView), j.mateViewFov = fov;
    }
    // the rollers: the drums the players run on (FUN_001b0ac0 / FUN_001b0700, entity updates)
    {
        std::vector<Player*> riders{&j.sly};
        for (auto& mt : j.mates)
            if (mt && !mt->hidden) riders.push_back(&mt->p);
        j.rollers.Update(j.sly, riders, dt);
    }
    // (G1) the keyframed ColParts with their entities' nodes (the security gates' doors, the lift, the cars)
    SLY4_PERF_MARK(lap, "job.cam");
    j.sly.FollowColParts(j.w(), dt);
    SLY4_PERF_MARK(lap, "colparts");
    // FUN_0048f820 delivers the queued director broadcasts to live listeners once per frame.
    j.w().DeliverEvents([&j](const world::World::ListenerEvent& e) {
        j.critters.OnEvent(e.listener, e.event, e.sender);
        static const bool trace = std::getenv("SLY4_EVENT_TRACE") != nullptr;
        if (trace) j.app.Trace("event %#x to %d from %d (group %#x, data %#x)", e.event, e.listener, e.sender, e.group, e.data);
    });
    // a running sequence's scope holds the player (SetEntity: FUN_0042c328 -> vf 0xb0(1), Player::Damage)
    j.sly.SetScriptHeld(j.level && j.level->Directors().Held(j.player));
    SLY4_PERF_MARK(lap, "events");
    if (dbg::Noclip() && control && j.w().Get(j.player)) {
        // (the debug menu's noclip: through walls, no triggers)
        const dbg::NoclipInput n = dbg::NoclipPad();
        j.sly.Fly(dt, in, n.up, n.speed);
    } else {
        j.climbs.UpdateSplineParents(j.w(), j.sly);
        for (const std::string& trigger : j.sly.Update(dt, in, control || bicomHold)) {
            if (j.triggersOff.count(ape::HashName(trigger))) continue;   // (a script turned it off)
            j.app.Trace("trigger %s", trigger.c_str());
            j.goals.Event("triggerEnter", trigger, "");
            j.enterBy(0, trigger);
            j.camTriggerEnter(j.sly, trigger);
            if (j.onTrigger) j.onTrigger(trigger, 0);
            j.applyDeathTrigger(j.sly, trigger);
        }
        j.actors.HitSpringImpacts(j.sly);
        j.actors.HitCharacterImpacts(j.sly);
    }
    for (const std::string& trigger : j.sly.Exited()) j.exitBy(0, trigger), j.camTriggerExit(j.sly, trigger);
    if (j.sly.RewindFlying() != j.rewindStatic) {
        j.rewindStatic = !j.rewindStatic;
        if (j.rewindStatic) ape::Hud_Show("FX_RewindStatic", {}, 0);
        else ape::Hud_Hide("FX_RewindStatic");
        j.app.Trace("rewind static %s", j.rewindStatic ? "on" : "off");
    }
    // the other players of the local split screen (game/localcoop.h; nothing with one player)
    SLY4_PERF_MARK(lap, "player");
    j.updateMates(dt, matesControl);
    SLY4_PERF_MARK(lap, "mates");
    // the springboards' frame (FUN_001be078): every player standing on one is launched
    {
        std::vector<Springboards::User> users;
        if (j.w().Get(j.player)) users.push_back({&j.sly, j.player});
        j.forMates([&](auto& m) { users.push_back({&m.p, m.entity}); });
        j.springboards.Update(j.sly, users);
    }
    j.interactPrompt(j.interactCandidate.any() ? j.interactCandidate : j.mateCandidate);
    // SLY4_TELEPORT_AT=frame:x,y,z[,yaw];... reproduces the RPCS3 position
    // pokes. An optional yaw in degrees starts the follow camera at the new pose.
    if (static const char* tp = std::getenv("SLY4_TELEPORT_AT"); tp && j.w().Get(j.player))
        for (const char* q = tp; q && *q;) {
            int f = 0;
            float p[3], yaw = 0;
            const int fields = std::sscanf(q, "%d:%f,%f,%f,%f", &f, &p[0], &p[1], &p[2], &yaw);
            if (fields >= 4 && f == j.app.Frame()) {
                if (fields == 5) j.sly.Place(p, yaw * 0.01745329252f);
                else j.sly.Teleport(p, true);
                j.app.Trace("teleport %.2f %.2f %.2f", p[0], p[1], p[2]);
            }
            q = std::strchr(q, ';');
            if (q) ++q;
        }
    // developers: SLY4_TELEPORT2_AT=frame:x,y,z (player 2 of the split screen there: the guards' nearest-player checks)
    if (static const char* tp = std::getenv("SLY4_TELEPORT2_AT"); tp && j.mates[0] && !j.mates[0]->hidden) {
        int f = 0;
        float p[3];
        if (std::sscanf(tp, "%d:%f,%f,%f", &f, &p[0], &p[1], &p[2]) == 4 && f == j.app.Frame()) {
            j.mates[0]->p.Teleport(p, true);
            j.app.Trace("teleport player 2 %.2f %.2f %.2f", p[0], p[1], p[2]);
        }
    }
    // developers: SLY4_HEALTH_AT=frame:health (the RPCS3 death runs' health poke)
    if (static const char* hp = std::getenv("SLY4_HEALTH_AT"); hp && j.w().Get(j.player)) {
        int f = 0;
        float v = 0;
        if (std::sscanf(hp, "%d:%f", &f, &v) == 2 && f == j.app.Frame()) j.sly.SetHealth(v), j.app.Trace("health %.0f", v);
    }
    {
        float c[3], r = 0, dmg = 0;
        if (const Player::HitVolume* v = j.sly.HitVol()) {
            j.actors.Hit(*v, j.sly.Position());
            j.damageSwitches.Hit(j.w(), j.sly, *v, DamageSwitches::Damage::Melee, 0);
            // (El Jefe: once per attack)
            if (v->multiHit || v->id != j.jefeHitBy) j.jefeHitBy = v->id, j.sly.Hit(c, &r, &dmg), j.eljefe.Hit(c, r, dmg);
            // (the critters in its reach die, OneHitKill)
            if (j.sly.Hit(c, &r, &dmg)) j.critters.Hit(c, r);
        }
    }
    // the safe's frame (FUN_001e79a8), and FUN_0048a088: the AI manager's entities held while one is dialled
    j.safes.Update(dt);
    SLY4_PERF_MARK(lap, "job.mid");
    if (!j.safeHold) j.actors.Update(dt, control);
    SLY4_PERF_MARK(lap, "actors");
    j.updateDamageTriggers();
    j.updateReactFx(j.sly);
    for (const auto& mt : j.mates)
        if (mt) j.updateReactFx(mt->p);
    SLY4_PERF_MARK(lap, "damage/fx");
    if (control && !j.safeHold) j.spawners.Update(dt);
    SLY4_PERF_MARK(lap, "spawners");
    j.shots.Update(dt);
    j.damageSwitches.Update(j.w(), dt);
    if (j.bicomReload > 0) j.bicomReload = std::max(0.0f, j.bicomReload - dt);
    if (j.eljefe.Active()) j.eljefe.Update(dt, control);
    if (j.w().Get(j.player) && !j.sly.Dead()) j.collectibles.Update(j.sly.Position());
    // FUN_00426380 in the game's frame; FUN_004269e4 holds it while the collector's binocucom is up
    if (j.heist.Active()) {
        const Player* who = j.heist.Collector();
        bool looking = who == &j.sly && j.bicom.Active();
        for (const auto& mt : j.mates)
            if (mt && who == &mt->p && mt->bicom && mt->bicom->Active()) looking = true;
        j.heist.Pause(looking);
        j.heist.Update(dt);
    }
    SLY4_PERF_MARK(lap, "shots/collect");
    j.updateHealthMeter(dt);
    j.updateCompass(dt, control && !j.sly.Dead() && !j.bicom.Active(), (pressed & ape::Pad_L3) != 0);
    // (FUN_0047bff4 -> FUN_002b7ea0) the teleporters' contextual icons for the controlled character, their components
    if (const world::Entity* pe = j.w().Get(j.player); pe && pe->def) j.teleporters.Update(j.w(), j.app.GameTuning(), contextualName(*pe));
    SLY4_PERF_MARK(lap, "hud/compass");
    std::array<RopeRider, 4> ropeRiders{};
    std::array<const Player*, 4> highlightPlayers{};
    ropeRiders[0] = j.sly.RopeAttachment();
    if (control && j.w().Get(j.player)) highlightPlayers[0] = &j.sly;
    for (size_t i = 0; i < j.mates.size(); ++i) {
        if (const auto& mate = j.mates[i]; mate && !mate->hidden) {
            ropeRiders[i + 1] = mate->p.RopeAttachment();
            if (control) highlightPlayers[i + 1] = &mate->p;
        }
    }
    j.actors.StepPhysics(dt);
    SLY4_PERF_MARK(lap, "physics");
    j.updatePropDamage();
    SLY4_PERF_MARK(lap, "propdamage");
    j.climbs.UpdateRopes(j.w(), j.app.GameTuning(), dt, ropeRiders);
    j.climbs.UpdateHighlights(j.w(), j.level->Directors(), j.app.GameTuning(), highlightPlayers);
    SLY4_PERF_MARK(lap, "climbs");
    j.updateSentries(dt, control);
    j.lasers.Update(dt);
    SLY4_PERF_MARK(lap, "sentries");
    j.lights.Tick(dt);
    if (j.w().Get(j.player))
        j.lights.Update(j.w(), j.sly.Position(), Player::kRadius, Player::kHeight,
                        control && !j.sly.Dead() && !dbg::Noclip() && !j.failCutscene && !j.jobFail.active);
    SLY4_PERF_MARK(lap, "lights");
    if (j.hudCoins >= 0 && progress::Loaded() && progress::Coins() != j.hudCoins) {
        j.hudCoins = progress::Coins();
        ape::Hud_Show("CoinCounter", std::to_string(j.hudCoins));
    }
    j.updateDeath(dt);
    if (!j.sly.Used().empty()) j.goals.Button(j.sly.Used());
    // developers (SLY4_GOAL_AUTOPLAY=1, like the Hackpack's minigame autoplays): every 2 s the player is put into the
    // trigger the active goal waits for, and a Button goal is pressed, so the job's goals and scripts run end to end
    static const bool autoplay = std::getenv("SLY4_GOAL_AUTOPLAY") != nullptr;
    if (autoplay && control && (j.autoplayTime += dt) >= 2.0f) {
        j.autoplayTime = 0;
        // a trigger: the player put into it; an ability: pressed; the rest (destroy, collect, alert, active, custom:
        // the moves and the AI that would cause them are not ported yet) reported as the game would
        for (const auto& [type, entity] : j.goals.Wanted()) {
            float at[3];
            if (type == "triggerEnter") {
                if (!j.sly.TriggerCentre(entity, at)) {
                    j.app.Trace("autoplay: no trigger %s here", entity.c_str());
                    continue;
                }
                j.sly.Teleport(at);
                j.app.Trace("autoplay: into %s", entity.c_str());
            } else if (type == "button") {
                j.goals.Button(entity);
                j.app.Trace("autoplay: ability %s", entity.c_str());
            } else if (bossAuto && type == "destroy" && entity.starts_with("Tower")) {
                continue;   // (the boss autoplay fights for it)
            } else if (entity.starts_with("type:")) {
                j.goals.Event(type, "", entity.substr(5));
                j.app.Trace("autoplay: %s of a %s", type.c_str(), entity.c_str() + 5);
            } else {
                j.goals.Event(type, entity, "");
                j.app.Trace("autoplay: %s %s", type.c_str(), entity.c_str());
            }
            break;
        }
    }
    // (SLY4_PLAYER_TRACE=1: every frame, as the RPCS3 parity traces sample the original's player)
    static const int traceEvery = std::getenv("SLY4_PLAYER_TRACE") ? 1 : 30;
    if (j.app.Frame() % traceEvery == 0 && j.player >= 0 && !j.app.Cfg().trace.empty()) {
        const float* p = j.sly.Position();
        j.app.Trace("player %.4f %.4f %.4f %s%s%s", p[0], p[1], p[2], j.sly.Grounded() ? "ground" : "air", control ? "" : " (no control)",
                    j.sly.MoveActive() ? (" attack " + std::to_string(int(j.sly.Fight().state())) + " " + j.sly.Fight().Current()->nameStr).c_str() : "");
        j.forMates([&](Impl::Mate& m) {   // (the local split screen's other players)
            const float* q = m.p.Position();
            j.app.Trace("player%d %.4f %.4f %.4f %s health %.0f", m.seat + 1, q[0], q[1], q[2], m.p.Grounded() ? "ground" : "air", m.p.Health());
        });
        if (traceEvery == 1 && j.sly.HasWheelchair()) {   // (the RPCS3 pocket job's wheelchair peeks)
            float hand[3]{};
            j.sly.ArmHand(hand);
            const float* pt = j.sly.ArmPoint(1);
            j.app.Trace("arm req=%d st=%d w=%.3f/%.3f hand %.3f %.3f %.3f pt %.3f %.3f %.3f", j.sly.ArmRequests(1),
                        j.sly.ArmState(1), j.sly.ArmWeight(1), j.sly.ArmTargetWeight(1), hand[0], hand[1], hand[2],
                        pt ? pt[0] : 0.0f, pt ? pt[1] : 0.0f, pt ? pt[2] : 0.0f);
        }
        if (traceEvery == 1 && j.sly.Cam().Valid()) {
            const auto* entity = j.w().Get(j.player);
            if (entity && entity->player.clip)
                j.app.Trace("move state=%d clip=%s time=%.4f", int(j.sly.State()), entity->player.clip->name.c_str(), entity->player.time);
            if (const int ci = j.sly.ClimbIndex(); ci >= 0 && entity) {
                const ClimbPath& c = j.climbs.Path(ci);
                const V3 a = c.pts.front(), b = c.pts.back(), at = c.Pos(j.sly.ClimbAlong());
                j.app.Trace("climb %s s=%.4f/%.4f at %.4f %.4f %.4f ends %.4f %.4f %.4f / %.4f %.4f %.4f right %.4f %.4f %.4f yaw %.4f", c.name.c_str(),
                            j.sly.ClimbAlong(), c.Length(), at[0], at[1], at[2], a[0], a[1], a[2], b[0], b[1], b[2],
                            c.right[0], c.right[1], c.right[2], j.sly.Yaw());
                const auto& x = entity->world;
                j.app.Trace("pose up %.4f %.4f %.4f fwd %.4f %.4f %.4f path fwd %.4f %.4f %.4f", x.at(0, 1), x.at(1, 1), x.at(2, 1),
                            x.at(0, 2), x.at(1, 2), x.at(2, 2), c.forward[0], c.forward[1], c.forward[2]);
            }
            float m[16], fov;
            j.sly.Camera(m, &fov);
            j.app.Trace("camera eye %.3f %.3f %.3f fwd %.4f %.4f %.4f dist %.3f fov %.2f",
                        m[12], m[13], m[14], -m[8], -m[9], -m[10], j.sly.Cam().Distance(), fov);
        }
    }
    world::Mat4 fishCam;
    float fishFov = 40;
    if (j.safes.Active() && j.safes.Seat() == 0 && j.safes.Camera(&fishCam, &fishFov)) {
        // the safe's camera (FUN_001e8ab0 pushes it; FUN_001e9050 pops it: the follow camera from its view)
        j.w().SetCamera(fishCam, fishFov);
        j.cineCamera = true;
        j.cineFishing = true;
    } else if (j.fishing.Camera(&fishCam, &fishFov)) {
        j.w().SetCamera(fishCam, fishFov);
        j.cineCamera = true;   // (the follow camera takes over from this view afterwards)
        j.cineFishing = true;
    } else if (j.cameraLook) {
        Impl::CameraLook& look = *j.cameraLook;
        world::Mat4 cam;
        float fov = 55;
        j.sly.Camera(cam.m.data(), &fov);
        const world::Entity* actor = j.w().Get(j.player);
        const float up = -cam.at(1, 2);
        float facing = 0;
        if (actor) {
            for (int i = 0; i < 3; ++i) facing -= cam.at(i, 2) * actor->world.at(i, 2);
        }
        // FUN_00435188 uses both angles in the same frame and clears the timer whenever either test fails.
        look.held = up > 0 && facing > 0 && up >= look.minUp && facing >= look.minFacing ? look.held + dt : 0;
        if (look.held >= look.duration) {
            j.app.Trace("camera look: complete (up %.3f, facing %.3f, held %.3f s)", up, facing, look.held);
            j.w().SetCamera(look.shot, look.fov);
            j.cameraLook.reset();
        } else {
            j.w().SetCamera(cam, fov);
        }
    } else if (j.bicom.Active()) {
        world::Mat4 cam;
        float fov = 55;
        j.bicom.Camera(cam.m.data(), &fov);
        j.w().SetCamera(cam, fov);
    } else if (control) {
        if (j.cineCamera) {
            j.cineCamera = false;
            const world::Mat4& last = j.w().Camera().world;
            const float eye[3]{last.at(0, 3), last.at(1, 3), last.at(2, 3)};
            // the camera manager's pop (FUN_000fbb88): with a blend time (> 0: the IGC's h_99f875fe EaseOutTime,
            // FUN_0042d4c8 -> manager +0x250) the new top camera starts from the popped one's view (vtable +0x20,
            // FUN_00105f90: New Game's intro, EaseOutTime 1); without one it is reset (vtable +0x1c, FUN_00104f80: behind
            // the player at the live AngleHome / GimbalRadius). RPCS3 ref/jefe: PhotoOp_IGC_ElJefeExitsGeisha (no
            // EaseOutTime) hands back with the camera behind Sly at 35 deg / 8.25 m (TriggerCamBehavior_005), not from
            // the IGC's last eye 37 m away. (The fishing game's view keeps the start from its place.)
            if (j.cameraEase || j.cineFishing) j.sly.HandoffCamera(eye);
            else j.sly.ResetCameraNow();
            j.cineFishing = false;
        }
        if (j.cameraEase) {
            j.sly.EaseCamera(j.cameraEase->view.m.data(), j.cameraEase->fov, j.cameraEase->time);
            j.app.Trace("camera ease: %.2f s from the cinematic's view", j.cameraEase->time);
            j.cameraEase.reset();
        }
        world::Mat4 cam;
        float fov = 55;
        j.sly.Camera(cam.m.data(), &fov);
        j.w().SetCamera(cam, fov);
    }
    SLY4_PERF_MARK(lap, "job.late");
    j.weatherUpdate();
    SLY4_PERF_MARK(lap, "weather");
    // developers: SLY4_OPEN_SAFE=FRAME:INSTANCE opens that safe at that frame (its open script: the <Episode>Safe award)
    if (static const char* os = std::getenv("SLY4_OPEN_SAFE"); os && std::atoi(os) == j.app.Frame())
        if (const char* c = std::strchr(os, ':')) j.openSafe(c + 1);
    j.debrisUpdate(dt);
    SLY4_PERF_MARK(lap, "debris");
    j.level->Update(dt);
    SLY4_PERF_MARK(lap, "level.total");
    // FUN_002eed60 -> FUN_002ee7d0 after the frame's camera: the strongest shake's rotation on the camera
    // (follow, cinematic, fishing, binocucom alike), before the chase's roll (+0x38, applied after it there too)
    camshake::Apply(j.w().Camera().world, j.w().Get(j.player) ? j.sly.Position() : nullptr);
    if (camshake::Active()) {   // (the camera's x axis: its world y is the roll the shake adds; the follow camera has none)
        const world::Mat4& c = j.w().Camera().world;
        j.app.Trace("camera shake: x axis %.5f %.5f %.5f z axis %.5f %.5f %.5f", c.at(0, 0), c.at(1, 0), c.at(2, 0), c.at(0, 2), c.at(1, 2), c.at(2, 2));
    }
    j.updateChase(dt, pad);
    // (the climb paths on animated parts follow this frame's animation; the attached players ride along)
    j.climbs.UpdateSplineParents(j.w(), j.sly);
    j.sly.CarryClimb();
    j.forMates([](Impl::Mate& m) { m.p.CarryClimb(); });
    // (developers: SLY4_CAMERA_TRACE=1, the follow camera every frame as the RPCS3 camera peeks: eye, look-at, distance,
    // override stack depth)
    static const bool camTrace = std::getenv("SLY4_CAMERA_TRACE") != nullptr;
    if (camTrace && !j.app.Cfg().trace.empty()) {
        const FollowCamera& c = j.sly.Cam();
        const float *e = c.Eye(), *l = c.LookAt(), *p = j.sly.Position();
        j.app.Trace("cam eye %.3f %.3f %.3f look %.3f %.3f %.3f dist %.3f stack %zu player %.3f %.3f %.3f", e[0], e[1], e[2], l[0], l[1],
                    l[2], c.Distance(), c.Overrides(), p[0], p[1], p[2]);
    }
    // (SLY4_PLAYER_TRACE: the attached player at the frame's end, with the frame of the path he is on)
    static const bool postTrace = std::getenv("SLY4_PLAYER_TRACE") != nullptr;
    if (postTrace && !j.app.Cfg().trace.empty() && j.sly.ClimbIndex() >= 0)
        if (const auto* e = j.w().Get(j.player)) {
            const ClimbPath& c = j.climbs.Path(j.sly.ClimbIndex());
            const float* p = j.sly.Position();
            const auto& x = e->world;
            j.app.Trace("post player %.4f %.4f %.4f up %.4f %.4f %.4f fwd %.4f %.4f %.4f path %.4f %.4f %.4f x %.4f %.4f %.4f z %.4f %.4f %.4f",
                        p[0], p[1], p[2], x.at(0, 1), x.at(1, 1), x.at(2, 1), x.at(0, 2), x.at(1, 2), x.at(2, 2),
                        c.pts.front()[0], c.pts.front()[1], c.pts.front()[2], c.right[0], c.right[1], c.right[2],
                        c.forward[0], c.forward[1], c.forward[2]);
        }
    j.bicom.TalkUpdate(dt, j.w());
    j.cine.SetTalkBox(j.bicom.TalkState() == 3);
    // (FUN_00365a54(0) as the frame opens: the HUDs shown then go; the IGC queue's end gives the HUDs back by itself
    // (FUN_0048b694(0) -> FUN_00365a54(1)), else the frame's close does (state 5's end))
    if (j.bicom.TalkOpen() && !j.talkHudsHeld) j.talkHudsHeld = true, j.talkHudsQueued = !j.igcQueue.empty();
    // (while off -- until the queue's end, or the close -- a HUD shown meanwhile goes too: FUN_00365a54's flag)
    if (j.talkHudsHeld && j.bicom.TalkOpen() && (!j.talkHudsQueued || !j.igcQueue.empty())) {
        for (const auto& [name, hud] : ape::Hud_All())
            if (hud->shown) {
                j.talkHuds.emplace_back(name, !hud->texts.empty() && hud->texts[0].frame ? hud->texts[0].frame->string : std::string());
                ape::Hud_Hide(name);
            }
    } else if (j.talkHudsHeld && j.talkHudsQueued && !j.talkHuds.empty()) {   // (the queue's end: back now)
        for (const auto& [name, msg] : j.talkHuds)
            if (ape::Hud* h = ape::Hud_Find(name); h && !h->shown) ape::Hud_Show(name, msg);
        j.talkHuds.clear();
    }
    if (!j.bicom.TalkOpen() && j.talkHudsHeld) {
        j.talkHudsHeld = false;
        for (const auto& [name, msg] : j.talkHuds)
            if (ape::Hud* h = ape::Hud_Find(name); h && !h->shown) ape::Hud_Show(name, msg);
        j.talkHuds.clear();
    }
    j.cine.Update(dt);
    if (j.fade.active) j.fade.time += dt;
    SLY4_PERF_MARK(lap, "job.end");
    if (perf::On()) {   // (developers, the level's counts for the perf trace)
        perf::Counts& c = perf::Current();
        c.entities = long(j.w().Entities().size());
        c.directors = long(j.level->Directors().All().size());
        c.bodies = c.dynamic = c.awake = 0;
        if (bphys::World* pw = j.sly.CollisionWorld())
            pw->forEachBody([&c](const bphys::Body& b) {
                ++c.bodies;
                if (b.isDynamic()) ++c.dynamic, c.awake += b.active ? 1 : 0;
            });
        if (const agl::Level* r = j.w().Render()) {
            const agl::ParticleCount pc = agl::CountParticles(*r);
            c.emitters = long(pc.stepped), c.particles = long(pc.particles);
        }
    }
}

void Job::MessageBox(const std::string& msg, const std::string& continueMsg) {
    Impl& j = *m;
    // (the Prompt HUD, as the front end's story prompt: the text and the button row; the game waits for Cross)
    auto text = [&](const std::string& key) {
        if (key.size() < 2 || key[0] != '$') return key;
        const char* t = j.app.Strings().Find(ape::HashName(key.substr(1)));
        return std::string(t ? t : key);
    };
    const std::string cont = continueMsg.empty() ? "$STR_CONTINUE" : continueMsg;
    // (a whole button row: "$BUTTON_X $STR_YES $BUTTON_CIRCLE $STR_NO", each $STR_ key in the game's language)
    std::string row;
    if (continueMsg.find("$BUTTON_") != std::string::npos) {
        for (size_t at = 0; at < continueMsg.size();) {
            size_t end = continueMsg.find(' ', at);
            if (end == std::string::npos) end = continueMsg.size();
            const std::string word = continueMsg.substr(at, end - at);
            row += (row.empty() ? "" : " ") + (word.rfind("$STR_", 0) == 0 ? text(word) : word);
            at = end + 1;
        }
    } else {
        row = "$BUTTON_X " + text(cont);
    }
    if (gui::Widget* button = gui::Gui_Find("Common.3DElements.Prompt.Button.Text.Msg")) button->SetString(row);
    // (FUN_00489a80 pauses the game under the box, FUN_00470770 type 3: the other HUDs' clips hold where they are; RPCS3
    // hud1: the meter's intro, begun 10 flips before the autosave warning, plays on only after Cross)
    // (the ones the rest of this frame shows too: the next goal's ticker and prompts; Job::Update's box branch)
    j.holdUnderBox();
    ape::Hud_Show("Prompt", text(msg));
    j.messageBox = true;
    j.boxAsk = false;
    j.boxYes = {};
    j.boxNo = {};
    j.app.Trace("message box %s", msg.c_str());
}

void Job::AskBox(const std::string& msg, const std::string& buttons, std::function<void()> yes, std::function<void()> no) {
    // FUN_00489a80 refuses while another box, the pause or a full-screen moment is up; the caller's flag stays set
    if (m->messageBox || m->fullScreenMoment()) {
        m->app.Trace("message box %s: not shown (busy)", msg.c_str());
        if (no) no();   // (refused, as if answered No: the teleporter is let go)
        return;
    }
    MessageBox(msg, buttons);
    m->boxAsk = true;
    m->boxYes = std::move(yes);
    m->boxNo = std::move(no);
}

void Job::HudsUnderMenu(bool menu) {
    Impl& j = *m;
    const bool under = menu || j.messageBox;
    if (!under) {
        for (const std::string& name : j.menuHidden) world::Hud3D_SetVisible(name, true);
        j.menuHidden.clear();
        return;
    }
    for (const auto& [name, hud] : ape::Hud_All()) {
        if (!hud->shown || name == "PauseMenu" || name == "Prompt" || name == "LeftButton" || name == "RightButton") continue;
        if (std::find(j.menuHidden.begin(), j.menuHidden.end(), name) != j.menuHidden.end()) continue;
        world::Hud3D_SetVisible(name, false);
        j.menuHidden.push_back(name);
    }
}

void Job::DrawSearchlights() {
    m->lights.Draw(m->w());
    m->lasers.Draw(m->w().Scene());   // (the laser fields' floor surfaces)
    m->bicom.DrawTalkViews(m->w());   // (the conversation's two screens, before the frame's HUD pass)
    m->compass.DrawMarkers();
}

void Job::DrawOverlay(int width, int height) {
    Impl& j = *m;
    // the 2D space: 720 GUI pixels high, as wide as the window (a 32:9 window: 2560 x 720)
    const float sx = std::max(1.0f, (float(width) / float(height)) / (16.0f / 9.0f));
    agl::Set2DScale(sx, 1);
    agl::Begin2D(j.app.Window(), width, height);
    const float x0 = 640 - 640 * sx, x1 = 640 + 640 * sx;
    auto rect = [](float ax, float ay, float bx, float by, const uint8_t c[4]) {
        const agl::Vertex2D v[6] = {
            {ax, ay, 0, 0, c[0], c[1], c[2], c[3]}, {bx, ay, 1, 0, c[0], c[1], c[2], c[3]}, {bx, by, 1, 1, c[0], c[1], c[2], c[3]},
            {ax, ay, 0, 0, c[0], c[1], c[2], c[3]}, {bx, by, 1, 1, c[0], c[1], c[2], c[3]}, {ax, by, 0, 1, c[0], c[1], c[2], c[3]},
        };
        agl::Draw2D(0, v, 6, 0);
    };
    if (const gui::Widget* box = gui::Gui_Find("InGame.Cutscene.Letterbox"); box && box->visible) {
        // the original's cinematic bars (RPCS3, 1280x720: 108 px top and bottom, a 2 px #4286fb edge inside each):
        // the Letterbox frame's Top / Bottom tiles (1 px high) and their borders, which Letterbox_Init /
        // Letterbox_Shutdown open and close over 0.5 s (Interp scale_Y 0 <-> 108, the borders' position_Y with them);
        // drawn across the whole window (the tiles are 1600 wide)
        auto height = [&](const char* name) {
            const gui::Widget* t = box->Child(name);
            return t && t->visible ? std::max(0.0f, t->scale[1] * t->size[1]) : 0.0f;
        };
        auto offset = [&](const char* name) {
            const gui::Widget* t = box->Child(name);
            return t ? std::fabs(t->position[1]) : 0.0f;
        };
        const uint8_t black[4]{1, 1, 3, 255}, edge[4]{0x42, 0x86, 0xfb, 255};
        const float top = height("Top"), bottom = height("Bottom");
        const float topEdge = offset("TopBorder"), bottomEdge = offset("BottomBorder");
        if (top > 0) rect(x0, 0, x1, top, black);
        if (const float h = height("TopBorder"); h > 0) rect(x0, topEdge, x1, topEdge + h, edge);
        if (const float h = height("BottomBorder"); h > 0) rect(x0, 720 - bottomEdge - h, x1, 720 - bottomEdge, edge);
        if (bottom > 0) rect(x0, 720 - bottom, x1, 720, black);
    }
    if (j.movie && j.movieTexture) {
        // (the movie over everything, letterboxed into the 16:9 picture)
        const uint8_t black[4]{0, 0, 0, 255};
        rect(x0, 0, x1, 720, black);
        const uint8_t c = 255;
        const agl::Vertex2D v[6] = {{0, 0, 0, 0, c, c, c, 255}, {1280, 0, 1, 0, c, c, c, 255}, {1280, 720, 1, 1, c, c, c, 255},
                                    {0, 0, 0, 0, c, c, c, 255}, {1280, 720, 1, 1, c, c, c, 255}, {0, 720, 0, 1, c, c, c, 255}};
        agl::Draw2D(j.movieTexture, v, 6, 0);
        return;
    }
    if (j.letterbox) j.cine.DrawOverlay(width, height);
    if (j.fade.active) {
        const float t = j.fade.duration > 0 ? std::clamp(j.fade.time / j.fade.duration, 0.0f, 1.0f) : 1.0f;
        uint8_t c[4];
        for (int i = 0; i < 4; ++i) c[i] = uint8_t(std::lround(j.fade.from[i] + (j.fade.to[i] - j.fade.from[i]) * t));
        if (c[3]) rect(x0, 0, x1, 720, c);
    }
    using DeathPhase = Impl::Death::Phase;
    const Impl::Death& death = j.death;
    if (!death.wipe && (death.phase == DeathPhase::Cover || death.phase == DeathPhase::Reveal)) {
        const float t = death.fadeDuration > 0 ? std::min(1.0f, death.time / death.fadeDuration) : 1.0f;
        const float alpha = death.phase == DeathPhase::Cover ? t : 1.0f - t;
        const uint8_t black[4]{0, 0, 0, uint8_t(std::lround(255.0f * alpha))};
        if (black[3]) rect(x0, 0, x1, 720, black);
    }
}

}  // namespace cane::sly4
