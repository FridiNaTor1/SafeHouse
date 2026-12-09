// The episode's hideout: the character select, the views, ThiefNet. See hideout.h.
#include "hideout.h"
#include "localcoop.h"
#include "input.h"
#include "flow.h"
#include "game.h"
#include "tuning.h"
#include "level.h"
#include "menus.h"
#include "pingpong.h"
#include "progress.h"

#include "gui/gui_widget.h"
#include "gui/string_table.h"
#include "name_hash.h"
#include "pad_state.h"
#include "world/hud.h"
#include "world/hud3d.h"
#include "world/world.h"
#include "xmbl.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <numbers>
#include <set>
#include <vector>

namespace cane::sly4 {
namespace {

std::string attr(const ape::XmbNode& n, uint32_t hash) {
    const char* v = n.GetString(hash);
    return v ? v : "";
}
std::string attr(const ape::XmbNode& n, const char* name) { return attr(n, ape::HashName(name)); }

// (the Mechanic's attribute names, from their use; not recovered by the dictionary)
constexpr uint32_t kLifetime = 0x49e23f80u,      // Hideout_Lifetime: the director the views' camera moves run in
                   kIntro = 0xc3905b44u,         // CharSelectIntro
                   kOutro = 0x907e07e3u,         // CharSelectOutro (the camera to the door: leaving)
                   kCharacter = 0xba3bd856u,     // a selectable character
                   kCharSpawn = 0x3295fd03u,     // its place at the table (Spawn_Sly)
                   kCostumeSpawn = 0x5745bcc6u, kVanSpawn = 0xc1168d61u,
                   kArcadeSpawn = 0xc12b4394u, kTreasureSpawn = 0xef8ab98au,
                   kPastEpisodeCast = 0x3b757a97u,
                   kCharName = 0xe9bdfd43u,      // its name ($STR_CHARACTER_SLY)
                   kJobIcon = 0x82bf101au,       // the job icon over it (STATIC_JobSly)
                   kIndicator = 0xec96e888u,     // the pick indicator (STATIC_IndicatorSly)
                   kHoIcon = 0x4319f4efu,        // the character's job icon over it (STATIC_SlyHO: the mask, arrow, glow)
                   kViewChar = 0xf7b9c945u, kViewCostume = 0x9a62c465u, kViewLevel = 0x204ab160u,
                   kViewArcade = 0x9af323b5u, kViewTreasure = 0x8ffec609u,
                   kLeftFrom = 0xd86fa37cu, kRightFrom = 0x6bdf55efu, kOnLeave = 0x815d083cu, kOnEnter = 0x9c990f5du,
                   kThiefNetIntro = 0x7bb427c9u, kThiefNetOutro = 0x48a1d468u,
                   kDestLevel = 0x1c2a8202u,     // DestLevel: the hub the hideout opens onto (Japan Village)
                   kHeadline = 0x9bbef6a2u,      // the header HUD (JapanHeader)
                   kPlayable = 0x54004dddu;      // a job's playable character (<h_54004ddd Name>)
// (Strings_English.str keys without recovered names)
constexpr uint32_t kHasJob = 0x22288834u,        // "has a job available:"
                   kPressToPlayAs = 0x9cd94defu, // "Press $BUTTON_FIRE4 to play as"
                   kNoJob = 0x39a5749fu,         // "doesn't have a job available.\nAre you sure you want to continue?"
                   kTickerCostume = 0xb21a30a1u, // "Wardrobe area is the perfect place to show off collected costumes."
                   kTickerLevel = 0xb4de7d01u,   // "Replay any completed jobs by accessing the van in the hideout."
                   kTickerArcade = 0xaee09700u,  // "Arcade is broken, collect treasure to unlock it. ..."
                   kTickerTreasure = 0x9f63ce25u,// "The treasure area is the perfect place to show off collected treasures."
                   kLeft = 0x9ad8b175u, kRight = 0xc093de4eu, kThiefNet = 0xb0ceabf3u, kBuy = 0xd4063a53u,
                   kSold = 0x0df5c7b9u,          // "Sold"
                   kPressPurchase = 0x066dc032u, // "Press $BUTTON_X_ANIM to purchase"
                   kMoreCoins = 0x3a0375d0u,     // "Collect more coins to purchase this"
                   kNoUpgrades = 0x91d3b947u;    // "There are no upgrades available for purchase right now"
// the views' menus: the Mechanic's attributes (their meaning from FUN_00480760 and the data)
constexpr uint32_t kCostume = 0x63c971c0u,       // a wardrobe entry ("Costume")
                   kCostumeTitle = 0x11c59c24u, kCostumeDesc = 0x95309725u, kCostumeInst = 0x4fbc8495u,
                   kCostumeCamIn = 0x5a07a589u, kCostumeCamOut = 0xe6ed234au, kCostumeToPrev = 0xbb8e19cau,
                   kCostumeToNext = 0xbb8d028au, kCostumeLocked = 0x38e6fc55u, kCostumeUnlocked = 0xe376e96eu,
                   kVanIntro = 0x0e942bdau, kVanOutro = 0xdb81d879u,        // LevelSelectIntro / Outro (the cockpit)
                   kEpisodeIntro = 0x03ec0451u, kEpisodeOutro = 0xd0d9b0f0u, // EpisodeSelectIntro / Outro (Time Travel)
                   kJobIntro = 0xc5a01613u, kJobOutro = 0x928dc2b2u,         // JobSelectIntro / Outro (Replay Jobs)
                   kVanInstance = 0x93248323u,                               // INST_TimeMachine1
                   kTreasureSlot = 0x811b12afu;                              // a shelf place (<h_811b12af Spawner>)
constexpr uint32_t kSelectCostume = 0xe3c766c1u,  // "Press $BUTTON_X to select Costume"
                   kSelectTreasure = 0x00dbbdceu, // "Press $BUTTON_X to select Treasure"
                   kTransform = 0x4ebb3edcu,      // "Press $BUTTON_X to transform and enter"
                   kOrbit = 0x2c926ea9u,          // "Orbit"
                   kSelect = 0x53669eeau,         // "Select"
                   kUnknown = 0x928b7ffcu,        // "?????"
                   kGameComplete = 0x8fdd0138u, kEpisodeComplete = 0xed6d538bu;
constexpr auto kThiefNetHud = "ThiefNetMenu";
constexpr auto kThiefNetFrame = "InGame.3DElements.ThiefNet";
constexpr auto kTreasureHud = "TreasureMenu";
constexpr auto kTreasureAnchor = "STATIC_TreasureMenuObject";
// (ThiefNetMenu NumSlots="6" FocusSlot="3": slot A is the one that scrolls in above the five visible rows B-F, the
// focus is the fourth, D; RPCS3: the first item sits on the third visible row)
constexpr int kSlots = 6, kFocusSlot = 3;
constexpr uint16_t kArcadeUnlockedFlag = 0x40;  // FUN_002da89c
constexpr float kCostumeRestoreSeconds = 0.5f;   // the wardrobe's exit pose blend in FUN_003c98f8
constexpr float kVanBlendSeconds = 0.25f;  // the hideout mechanic's van animation requests
constexpr float kVanIndicatorSeconds = 0.25f;  // selection travel in FUN_003c1820
constexpr float kCockpitHudNear = 1.0f;  // the original HUD camera's projection near plane
constexpr auto kVanIndicator = "VanSelectIndicator";
constexpr struct {
    const char* hud;
    const char* title;
    const char* banner;
    const char* indicator;
} kCockpitChoices[] = {
    {"ReplayMenuHeader", "$STR_REPLAY_JOBS", "STATIC_ReplayBanner", "STATIC_IndicatorReplay"},
    {"EpisodeMenuHeader", "$STR_TIME_TRAVEL", "STATIC_TravelBanner", "STATIC_IndicatorTravel"},
};

float ease(float x) {
    return (1.0f - std::cos(std::numbers::pi_v<float> * std::clamp(x, 0.0f, 1.0f))) * 0.5f;
}

enum class GangRole { Other, Bentley, Murray, Sly };

GangRole gangRole(uint32_t actor) {
    // The mechanic caches these SpawnDef roles in FUN_003b94c8.
    switch (actor) {
    case ape::HashName("Bentley"):
    case ape::HashName("BentleyBartender"): return GangRole::Bentley;
    case ape::HashName("Murray"): return GangRole::Murray;
    case ape::HashName("Sly"): return GangRole::Sly;
    default: return GangRole::Other;
    }
}

struct Character {
    std::string def, actor, spawn, name, jobIcon, indicator, hoIcon;
    std::string job;                // its available job (iD), "" none
    int entity = -1, icon = -1;
    int ho = -1;                    // its job icon (the HO prefab: mask, arrow, glow, sparkles) over its seat
    std::string costumeSpawn, vanSpawn, arcadeSpawn, treasureSpawn;
    GangRole role = GangRole::Other;
    bool selectable = true;
};
struct View {
    uint32_t key;
    std::string left, right, enter, leave;
    uint32_t ticker;
};

// PongIntro: the camera to the table (PingPongSelectIntro); PongAsk: "Would you like to play table tennis?";
// Pong: the minigame (game/pingpong.h); PongOutro: the camera back to the arcade view (PingPongSelectOutro)
enum class Mode { Intro, Select, Ask, Outro, ThiefNet, Costume, Van, Cockpit, Replay, Travel, Arcade, Treasure, PongIntro, PongAsk, Pong, PongOutro };

struct Costume {
    std::string title, desc, instance, camIn, camOut, toPrev, toNext, locked, unlocked, def;
    world::Mat4 placement;
    double yaw = 0;
    int entity = -1;
    bool open = false;
};
struct Treasure {
    std::string spawner, def, title, desc;
    int row = 0, col = 0, entity = -1;
    world::Vec3 pos{};   // where it stands (the entity's +0x90)
};

}  // namespace

struct Hideout::Impl {
    GameApp& app;
    LevelSession& level;
    ape::XmbNode params, mechanic;
    ape::Director* director = nullptr;
    std::vector<Character> chars;
    std::vector<View> views;
    int focus = -1, view = 0;
    bool changingView = false;
    Mode mode = Mode::Intro;
    float time = 0;
    std::string pendingLevel, pendingJob, pendingActor;
    // (the local split screen) the other players' markers over the gang: the character each points at, picked yet
    struct Picker {
        int focus = -1;
        bool picked = false;
        uint32_t prev = ~0u;   // (their menu buttons last frame: the first frame's held ones are no press)
    };
    Picker pickers[cane::coop::kMaxPlayers];
    bool readyP1 = false;   // player 1 chose, waiting for the others
    void updatePickers();
    bool everyonePicked() const;
    // ThiefNet
    std::vector<int> items;   // indices into progress::Data().upgrades
    int item = 0;
    bool bought = false;
    // the views' menus
    std::vector<Costume> costumes;
    int costume = -1;
    double costumeStick = 0;
    float costumeRestoreTime = 0;
    std::vector<Treasure> treasures;   // the collected ones on the shelves
    int treasure = -1;
    // the treasure view's close-up as the original's (FUN_003bc0b8 / 003beda0 / 003be768; tuning
    // Mechanic.Hideout.Treasure.*): the camera from the room to (CameraPos.x, the treasure's y + CameraOffset,
    // CameraPos.z) looking at the treasure over CameraTransTime, between treasures over CameraRotTime, back over
    // CameraTransTime, eased (1 - cos (pi t)) / 2; the TreasureSelectIndicator IconOffset above the selected one,
    // sliding to the next over 0.25 s; the ticker the treasure's Title; Back / Select
    enum class TPhase { Room, Moving, Close, Lift, Inspect, Lower } tPhase = TPhase::Room;
    TPhase tAfter = TPhase::Close;
    float tTime = 0, tDur = 1;
    world::Vec3 camPosFrom{}, camPosTo{};
    float camRotFrom[4]{0, 0, 0, 1}, camRotTo[4]{0, 0, 0, 1};
    world::Mat4 roomCam;
    float roomFov = 55;
    float arrowTime = 1;
    world::Vec3 arrowFrom{}, arrowTo{};
    int treasureCopy = -1, treasureNext = -1;
    ape::Director* treasureSparkles = nullptr;
    world::Mat4 treasureLiftStart, treasureLiftFrom;
    float treasureLiftTime = 0, treasureLiftScale = 1;
    std::array<float, 2> treasureTurn{};
    void treasureCamera(int t, float seconds);
    void treasureArrow(bool shown);
    int treasureStep(uint32_t pressed) const;
    void selectTreasure(int next);
    void inspectTreasure();
    void updateTreasureInspection(float dt, uint32_t pressed);
    ape::XmbNode van;                  // the Mechanic's level-select view (h_204ab160)
    int vanChoice = 0, vanItem = 0;    // the cockpit: 0 Replay Jobs, 1 Time Travel; the menu's focus
    std::array<int, 2> travelPanels{1, 0};   // episode indices at the A and B anchors
    int travelScroll = 0, queuedTravelScroll = 0;
    bool vanLeaving = false;
    world::Vec3 vanIndicatorScale{1, 1, 1}, vanIndicatorFrom{}, vanIndicatorTo{};
    float vanIndicatorTime = kVanIndicatorSeconds;
    bool vanIndicatorPlaced = false;
    bool travel = false;               // the Outro leads to another episode's hideout (Time Travel)
    std::vector<int> vanList;          // Replay: jobs (progress::Data().jobs); Travel: episodes
    float stickX = 0, stickY = 0;
    bool orbiting = false;
    float orbitYaw = 0, orbitPitch = 0;
    world::Mat4 orbitBase;
    float orbitFov = 55;
    world::Vec3 orbitPivot{};
    // the arcade view's two places (FUN_003c0ce8, the mechanic's +0x94: 0 the cabinet, 2 the table tennis
    // table) and its ArcadeSelectIndicator sliding between STATIC_IndicatorArcade and STATIC_IndicatorPong over 0.25 s
    // (+0x300 / +0x310, the time +0x320, eased (1 - cos (pi 4t)) / 2); the table tennis game (FUN_003c6ea8, +0x650)
    int arcadePlace = 0;
    world::Vec3 arcadeFrom{}, arcadeTo{};
    float arcadeTime = 1;
    bool arcadePlaced = false;
    std::unique_ptr<PingPong> pong;
    bool pongTwo = false;      // the prompt offered two players (a second pad)
    bool pongPromptTwo = false, pongPromptShown = false;
    const ape::PadState* pads[2]{};
    void placeArcadeIndicator(const char* point, bool instant);
    void updateArcadeIndicator(float dt);
    void updateArcadeView(uint32_t pressed);
    void showPongPrompt();
    void startPong(bool two);
    void quitPong();
    void pongBack();

    Impl(GameApp& a, LevelSession& l) : app(a), level(l) {}
    world::World& w() { return level.World(); }
    std::string str(uint32_t key, const char* fallback = "") const {
        const char* t = app.Strings().Find(key);
        return t && *t ? t : fallback;
    }
    std::string strKey(const std::string& key) const {   // "$STR_CHARACTER_SLY" -> its text
        if (key.empty() || key[0] != '$') return key;
        const char* t = app.Strings().Find(ape::HashName(key.substr(1)));
        return t ? t : key.substr(1);
    }
    void state(const std::string& s) {
        if (s.empty() || !director) return;
        director->ChangeState(s);
        app.Trace("hideout: %s", s.c_str());
    }
    uint8_t tickerColour[4]{};   // the ticker label's own colour (before the character's)
    bool tickerColourKept = false;
    void ticker(const std::string& text) {
        // the ticker's line: InGame.3DElements.TickerFrame's ClipRegion "Ticker" with its scrolling 3DText_Msg (the shared
        // GUI clips and scrolls it, ape-common/gui)
        // its text in the picked character's colour (LevelSession::CharacterColour: their marker's; RPCS3: Sly's blue
        // #4288fe, Murray's #8e5e87 while he is picked)
        // (only in the character view; RPCS3 tr1: the treasure view's ticker keeps the label's own yellow)
        if (gui::Widget* label = gui::Gui_Find("InGame.3DElements.TickerFrame.ClipRegionFrame.Ticker.3DText_Msg")) {
            if (!tickerColourKept) std::copy_n(label->color, 4, tickerColour), tickerColourKept = true;
            uint8_t colour[4];
            const bool charView = views.empty() || views[size_t(view)].key == kViewChar;
            if (charView && focus >= 0 && level.CharacterColour(chars[size_t(focus)].actor, colour)) std::copy_n(colour, 4, label->color);
            else std::copy_n(tickerColour, 4, label->color);
        }
        ape::Hud_Show("Ticker", text, 0);
    }
    void prompts() {
        // (RPCS3: "L1 Left" bottom left, "R1 Right" bottom right with "Triangle ThiefNet" over it in the character view)
        ape::Hud_Hide("RightButton");
        // (displayTime 0: up until hidden; their authored DisplayTime took them away after a few seconds, RPCS3 keeps them)
        ape::Hud_Show("LeftButton", "$BUTTON_LTRIG1 " + str(kLeft, "Left"), 0);
        ape::Hud_Show("RightButtonPrimary", "$BUTTON_RTRIG1 " + str(kRight, "Right"), 0);
        if (view == 0) ape::Hud_Show("RightButtonSecondary", "$BUTTON_TRIANGLE " + str(kThiefNet, "ThiefNet"), 0);
        else ape::Hud_Hide("RightButtonSecondary");
    }

    void load();
    void markers();   // the job icons and the pick indicator for the view and the pick
    void pick(int c, bool instant);
    std::string characterTicker() const;
    int nextPick(int from, int step) const;
    void enterView(int v, int dir);
    void arriveAtView();
    void choose();
    void leave(const std::string& levelPath, const std::string& job, const std::string& actor);
    // ThiefNet
    void openThiefNet();
    void closeThiefNet();
    void refreshThiefNet();
    void updateThiefNet(float dt, uint32_t held, uint32_t pressed);
    // the views' menus
    void loadViews();
    enum class VanVehicle { Missing, Standard, West };
    VanVehicle vanVehicle();
    bool arcadeUnlocked() const;
    bool pingPongAvailable(VanVehicle vehicle) const;
    void playGangClip(const Character& ch, world::Entity& entity, const char* clip, bool checkSelectable);
    void placeGang(uint32_t from, uint32_t to, bool arriving);
    void animateVan(bool opening);
    std::string viewTicker(uint32_t key) const;
    void closeupPrompts();
    void orbitStart(const world::Vec3& pivot);
    void orbitArcade(float dt);
    void setCostumePose(const Costume& costume, double yaw);
    void restoreCostumePoses(float dt);
    void openCostume(int c, bool first);
    void updateCostume(float dt, uint32_t pressed);
    void openVan();
    void updateVan(float dt);
    void placeVanIndicator();
    void updateVanIndicator(float dt, bool shown);
    void showCockpit();
    void updateCockpitHeaders();
    void hideCockpit();
    void openVanMenu();
    void refreshVanMenu();
    void placeTravelScroll();
    void updateVanMenu(uint32_t pressed);
    void openTreasure(int t);
    void updateTreasure(float dt, uint32_t pressed);
    void openArcade();
    void updateArcade(uint32_t pressed);
    void backToView();
    void setText(const char* frame, const std::string& path, const std::string& text) {
        if (gui::Widget* f = gui::Gui_Find(frame))
            if (gui::Widget* t = f->Find(path)) t->SetString(text);
    }
};

bool Hideout::Find(const LevelSession& level, ape::XmbNode* params, ape::XmbNode* mechanic) {
    const ape::XmblDocument* doc = level.Params();
    if (!doc) return false;
    const ape::XmbNode p = doc->FindRoot("LevelParams");
    for (auto m = p ? p.FirstChild("Mechanic") : ape::XmbNode(); m; m = m.NextSibling("Mechanic"))
        if (ape::HashName(attr(m, "Type")) == ape::HashName("Hideout")) {
            *params = p, *mechanic = m;
            return true;
        }
    return false;
}

void Hideout::Impl::load() {
    const progress::Catalog& data = progress::Data();
    const auto& profile = progress::Current();
    const progress::EpisodeInfo* episode = flow::EpisodeOf({});
    const progress::EpisodeInfo* latest = nullptr;
    for (const progress::EpisodeInfo& candidate : data.episodes) {
        const auto saved = profile.episodes.find(candidate.id);
        if (candidate.gameFlow && saved != profile.episodes.end() && saved->second.state != progress::EpisodeState::Locked)
            latest = &candidate;
    }
    const bool visiting = episode && latest && episode != latest;
    std::map<uint32_t, bool> cast;
    std::map<uint32_t, std::string> jobOf;
    if (episode) {
        for (int ji : episode->jobs) {
            const progress::JobInfo& j = data.jobs[size_t(ji)];
            if (progress::Job(j.id) == progress::JobState::Available)
                jobOf.try_emplace(ape::HashName(j.character), j.id);
        }
        // FUN_002e2438 takes the cast list from the last unlocked job of the latest episode.
        const progress::EpisodeInfo& source = latest ? *latest : *episode;
        for (auto it = source.jobs.rbegin(); it != source.jobs.rend(); ++it) {
            const progress::JobInfo& j = data.jobs[size_t(*it)];
            const progress::JobState state = progress::Job(j.id);
            if (state == progress::JobState::Locked) continue;
            for (const progress::HideoutCastEntry& entry : j.hideoutCast) {
                if (entry.afterJob && state != progress::JobState::Complete) continue;
                const std::string& actor = visiting && !entry.originalActor.empty() ? entry.originalActor : entry.actor;
                cast.try_emplace(ape::HashName(actor), visiting || entry.selectable);
            }
            break;
        }
    }
    if (cast.empty())
        for (const char* n : {"Sly", "Bentley", "Murray"}) cast.emplace(ape::HashName(n), true);
    for (auto c = mechanic.FirstChild(kCharacter); c; c = c.NextSibling(kCharacter)) {
        Character ch;
        ch.def = attr(c, "Def"), ch.actor = attr(c, "SpawnDef"), ch.spawn = attr(c, kCharSpawn);
        ch.name = strKey(attr(c, kCharName)), ch.jobIcon = attr(c, kJobIcon), ch.indicator = attr(c, kIndicator);
        ch.hoIcon = attr(c, kHoIcon);
        ch.costumeSpawn = attr(c, kCostumeSpawn), ch.vanSpawn = attr(c, kVanSpawn);
        ch.arcadeSpawn = attr(c, kArcadeSpawn), ch.treasureSpawn = attr(c, kTreasureSpawn);
        const uint32_t actor = ape::HashName(ch.actor);
        const auto entry = cast.find(actor);
        bool pastEpisodeCast = false;
        c.GetBool(kPastEpisodeCast, &pastEpisodeCast, false);
        if (entry == cast.end() && !(visiting && pastEpisodeCast)) continue;
        ch.selectable = entry == cast.end() || entry->second;
        ch.role = gangRole(actor);
        if (ch.selectable)
            if (const auto it = jobOf.find(actor); it != jobOf.end()) ch.job = it->second;
        world::Mat4 at;
        if (!w().PointWorld(ch.spawn, &at)) {
            app.Trace("hideout: %s: no spawn point %s", ch.actor.c_str(), ch.spawn.c_str());
            continue;
        }
        if (world::Entity* e = w().Spawn(ch.def, at, ch.def + "_Select")) {
            ch.entity = e->id;
            playGangClip(ch, *e, "Hideout_Idle", true);
        } else {
            app.Trace("hideout: %s: no entity definition %s", ch.actor.c_str(), ch.def.c_str());
            continue;
        }
        // the job icon: the character's HO prefab (STATIC_SlyHO, parked at z -25) placed at its indicator node over the
        // seat (STATIC_IndicatorSly: an invisible Mat_HideoutUINodes marker), for a character with a job (RPCS3: the
        // blue mask over Sly's seat while any character is picked)
        world::Mat4 node;
        if (!ch.job.empty() && !ch.hoIcon.empty() && w().PointWorld(ch.indicator, &node))
            if (world::Entity* icon = w().SpawnGeom(ch.hoIcon, node, ch.hoIcon + "_Job")) {
                ch.ho = icon->id;
                w().EnablePrefabMotion(*icon);
            }
        app.Trace("hideout: character %s (%s)%s%s", ch.actor.c_str(), ch.name.c_str(), ch.job.empty() ? "" : " job ",
                  ch.job.c_str());
        chars.push_back(std::move(ch));
    }
    // the views around the room, in the R1 order
    for (uint32_t k : {kViewChar, kViewCostume, kViewLevel, kViewArcade, kViewTreasure}) {
        const ape::XmbNode v = mechanic.FirstChild(k);
        if (!v) continue;
        const uint32_t t = k == kViewCostume ? kTickerCostume : k == kViewLevel ? kTickerLevel :
                           k == kViewArcade ? kTickerArcade : k == kViewTreasure ? kTickerTreasure : 0;
        views.push_back({k, attr(v, kLeftFrom), attr(v, kRightFrom), attr(v, kOnEnter), attr(v, kOnLeave), t});
    }
    // the first character with a job (FUN_003b94c8's initial pick), else the first
    const auto jobActor = std::find_if(chars.begin(), chars.end(), [](const Character& ch) { return !ch.job.empty(); });
    pick(jobActor == chars.end() ? nextPick(-1, 1) : int(jobActor - chars.begin()), true);
    loadViews();
}

int Hideout::Impl::nextPick(int from, int step) const {
    const int count = int(chars.size());
    for (int i = 0; i < count; ++i) {
        from = (from + step + count) % count;
        if (chars[size_t(from)].selectable) return from;
    }
    return -1;
}

void Hideout::Impl::pick(int c, bool instant) {
    if (c < 0 || size_t(c) >= chars.size() || !chars[size_t(c)].selectable) return;
    if (focus >= 0 && focus != c)
        if (world::Entity* e = w().Get(chars[size_t(focus)].entity))
            w().PlayAnim(*e, "Hideout_Deselect", 1, 0.15f, world::EndState::Authored, false);
    focus = c;
    Character& ch = chars[size_t(c)];
    world::Entity* e = w().Get(ch.entity);
    // the picked one stands up (Hideout_Select: Idle_to_Select, then its Hideout_Select_A loop by the clip's event;
    // RPCS3: the first pick is standing by the end of the camera intro, a view change back keeps it standing)
    if (e) w().PlayAnim(*e, instant ? "Hideout_Select_A" : "Hideout_Select", 1, instant ? 0.0f : 0.15f,
                        instant ? world::EndState::Loop : world::EndState::Authored, false);
    markers();
    ticker(characterTicker());
    if (!instant) app.PlaySound("CharSelect");
    app.Trace("hideout: pick %s", ch.actor.c_str());
}

std::string Hideout::Impl::characterTicker() const {
    if (focus < 0) return {};
    const Character& ch = chars[size_t(focus)];
    std::string text;
    if (!ch.job.empty()) {
        const progress::JobInfo* j = progress::Data().Job(ch.job);
        text = ch.name + " " + str(kHasJob, "has a job available:") + " \"" + strKey(j ? j->title : ch.job) + ".\" ";
    }
    return text + str(kPressToPlayAs, "Press $BUTTON_X to play as") + " " + ch.name + ".";
}

void Hideout::Impl::markers() {
    const bool charView = mode != Mode::ThiefNet && (views.empty() || views[size_t(view)].key == kViewChar);
    for (const Character& o : chars)
        if (world::Entity* icon = w().Get(o.ho)) w().SetVisible(*icon, charView, true);
    // the pick indicator: the Hideout_Lifetime's PCSelectIndicator (STATIC_PCSelectIndicator, its arrow spinning by its
    // TAG2 motion) at the picked character's indicator node, unless the job icon is there (RPCS3: over Murray / Bentley,
    // none over Sly with Photo Op); the other views' indicators (costume, treasure, van, arcade) stay hidden here
    if (!director) return;
    for (const char* name : {"PCSelectIndicator", "CostumeSelectIndicator", "TreasureSelectIndicator", "VanSelectIndicator",
                             "ArcadeSelectIndicator"}) {
        world::Entity* e = w().Get(director->Object(name));
        if (!e) continue;
        world::Mat4 node;
        const bool pc = std::string_view(name) == "PCSelectIndicator";
        if (std::string_view(name) == "ArcadeSelectIndicator") {
            // (RPCS3 pp1 arcade / table: the arrow over the cabinet or the table in the arcade view; FUN_003c0ce8
            // places it every frame, updateArcadeIndicator)
            // (not over the table while the table tennis prompt / game runs: RPCS3 pp1 prompt, srv*)
            const bool pongMode = mode == Mode::PongIntro || mode == Mode::PongAsk || mode == Mode::Pong || mode == Mode::PongOutro;
            const bool arcade = mode != Mode::ThiefNet && !pongMode && !views.empty() && views[size_t(view)].key == kViewArcade;
            if (arcade && !e->prefabMotion) w().EnablePrefabMotion(*e);
            w().SetVisible(*e, arcade, true);
            continue;
        }
        const bool show = pc && charView && focus >= 0 && chars[size_t(focus)].ho < 0 &&
                          w().PointWorld(chars[size_t(focus)].indicator, &node);
        if (show) {
            w().SetTransform(*e, node);
            if (!e->prefabMotion) w().EnablePrefabMotion(*e);
        }
        w().SetVisible(*e, show, true);
    }
}

// FUN_000db290: the entity's attached child of that name, depth first (our copies carry an instance suffix, so the
// definition's name counts too: SlyCrook_01 is the SlyCrook)
static world::Entity* namedChild(world::World& w, int parent, uint32_t hash) {
    for (int id : w.EntityChildren(parent)) {
        world::Entity* c = w.Get(id);
        if (!c) continue;
        if (ape::HashName(c->name) == hash || (c->def && ape::HashName(c->def->name) == hash)) return c;
        if (world::Entity* deeper = namedChild(w, id, hash)) return deeper;
    }
    return nullptr;
}

void Hideout::Impl::enterView(int v, int dir) {
    if (views.empty()) return;
    const View& from = views[size_t(view)];
    view = (v + int(views.size())) % int(views.size());
    const View& to = views[size_t(view)];
    placeGang(from.key, to.key, false);
    // Sly's crook only out of the arcade view (RPCS3 pc4: SetVisible(SlyCrook, 0, 1, 1, 1) from FUN_003c5b54 at
    // the R1 van -> arcade): the view departures FUN_003c5b54 (van) / FUN_003c5588 (treasure) hide Sly's SlyCrook
    // 0xfe11127c (hideout +0x648, FUN_000db290) with its children when the next view is the arcade, and FUN_003c5878
    // (leaving the arcade) shows it again; so the table tennis, entered from the arcade, shows only the paddle
    const bool hideCrook = to.key == kViewArcade && (from.key == kViewLevel || from.key == kViewTreasure);
    if (hideCrook || from.key == kViewArcade)
        for (const Character& ch : chars)
            if (ch.role == GangRole::Sly)
                if (world::Entity* crook = namedChild(w(), ch.entity, 0xfe11127cu)) {
                    w().SetVisible(*crook, !hideCrook, true);
                    app.Trace("hideout: %s %s", crook->name.c_str(), hideCrook ? "hidden" : "shown");
                }
    if (from.key == kViewChar && focus >= 0) {
        const Character& ch = chars[size_t(focus)];
        if (world::Entity* e = w().Get(ch.entity)) playGangClip(ch, *e, "Hideout_Deselect", false);
    }
    state(from.leave);
    state(dir < 0 ? from.left : from.right);
    changingView = true;
    markers();
    app.Trace("hideout: view %d", view);
}

void Hideout::Impl::arriveAtView() {
    changingView = false;
    const View& to = views[size_t(view)];
    if (to.key == kViewArcade) {
        arcadePlace = 0;   // (FUN_003b9ed8: the arrow at the cabinet)
        placeArcadeIndicator("STATIC_IndicatorArcade", true);
    }
    placeGang(0, to.key, true);
    state(to.enter);
    ticker(to.key == kViewChar ? characterTicker() : viewTicker(to.key));
    markers();
    prompts();
}

void Hideout::Impl::choose() {
    if (focus < 0) return;
    const Character& ch = chars[size_t(focus)];
    if (!ch.job.empty()) {
        // the character with a job: the hideout's DestLevel (the episode hub) in free roam as that character,
        // where the job's marker (hub.cpp: its TriggerJob) starts the job. FUN_003c3810 sends the outro and
        // FUN_003bdd28 state 1 then queues the level request with DestLevel (hideout params +0x1588) and the
        // character's actor name only, never the job's level (the original: Village free roam, then walk to the
        // "Photo Op" marker). Without a DestLevel, the job's own level as before.
        const std::string hub = flow::LevelPath(attr(params, kDestLevel));
        if (!hub.empty()) {
            leave(hub, {}, ch.actor);
            return;
        }
        const progress::JobInfo* j = progress::Data().Job(ch.job);
        leave(j ? flow::LevelPath(j->level) : std::string(), ch.job, ch.actor);
        return;
    }
    mode = Mode::Ask;
    time = 0;
    for (const char* h : {"Ticker", "LeftButton", "RightButtonPrimary", "RightButtonSecondary"}) ape::Hud_Hide(h);
    ShowPrompt(app, ch.name + " " + str(kNoJob, "doesn't have a job available.\nAre you sure you want to continue?"), true);
}

void Hideout::Impl::leave(const std::string& levelPath, const std::string& job, const std::string& actor) {
    if (levelPath.empty()) {
        app.Trace("hideout: nowhere to go (job %s)", job.c_str());
        mode = Mode::Select;
        return;
    }
    pendingLevel = levelPath, pendingJob = job, pendingActor = actor;
    mode = Mode::Outro;
    time = 0;
    state(attr(mechanic, kOutro));
    for (const char* h : {"Ticker", "LeftButton", "RightButton", "RightButtonPrimary", "RightButtonSecondary", "Prompt"}) ape::Hud_Hide(h);
    app.PlaySound("CharSelect");
}

// ---------------------------------------------------------------- ThiefNet
void Hideout::Impl::openThiefNet() {
    items.clear();
    const auto& ups = progress::Data().upgrades;
    for (size_t i = 0; i < ups.size(); ++i) {
        const auto it = progress::Current().upgrades.find(ups[i].id);
        if (it != progress::Current().upgrades.end() && (it->second & (progress::UpgradeOnSale | progress::UpgradeBought)))
            items.push_back(int(i));
    }
    item = 0;
    bought = false;
    mode = Mode::ThiefNet;
    markers();
    if (!views.empty()) {
        const ape::XmbNode v = mechanic.FirstChild(kViewChar);
        state(attr(v, kThiefNetIntro));
    }
    for (const char* h : {"Ticker", "RightButtonPrimary", "RightButtonSecondary"}) ape::Hud_Hide(h);
    ape::Hud_Show(kThiefNetHud);
    ape::Hud_LifetimeSounds(kThiefNetHud, "intro");
    ape::Hud_Show("LeftButton", kBackPrompt, 0);
    ape::Hud_Show("RightButton", "$BUTTON_X " + str(kBuy, "Buy"), 0);
    refreshThiefNet();
    app.Trace("thiefnet: %zu items", items.size());
    if (std::getenv("SLY4_HIDEOUT_PARTS"))
        for (const hp::Instance& in : w().Scene().instances)
            if (in.name.find("ThiefNetMenu") != std::string::npos || in.name.find("JobSly") != std::string::npos ||
                in.name.find("IndicatorSly") != std::string::npos || in.name.find("SlyHO") != std::string::npos)
                app.Trace("thiefnet part %s", in.name.c_str());
}

void Hideout::Impl::closeThiefNet() {
    ape::Hud_LifetimeSounds(kThiefNetHud, "outro");
    ape::Hud_Hide(kThiefNetHud);
    ape::Hud_Hide("RightButton");
    const ape::XmbNode v = mechanic.FirstChild(kViewChar);
    state(attr(v, kThiefNetOutro));
    // (what was on the list has been seen: no longer New)
    for (int i : items) progress::Current().upgrades[progress::Data().upgrades[size_t(i)].id] &= uint8_t(~progress::UpgradeNew);
    progress::Changed();
    if (bought) app.RequestAutosave("thiefnet");
    mode = Mode::Select;
    prompts();
    if (focus >= 0) pick(focus, true);
}

void Hideout::Impl::refreshThiefNet() {
    gui::Widget* frame = gui::Gui_Find(kThiefNetFrame);
    if (!frame) return;
    auto set = [&](const std::string& path, const std::string& text) {
        if (gui::Widget* t = frame->Find(path + ".Text")) t->SetString(text);
    };
    set("Money", std::to_string(progress::Coins()));
    // (the coin beside it: the episode's, STATIC_ThiefNetMenuCoin<abbrev>, the standard one elsewhere)
    {
        const progress::EpisodeInfo* e = flow::EpisodeOf({});
        std::string abbrev = e ? e->abbrev : std::string();
        if (abbrev == "ENG") abbrev = "EN";
        world::Hud3D_SetFace(kThiefNetHud, "STATIC_ThiefNetMenuCoinIcon", "STATIC_ThiefNetMenuCoin" + (abbrev.empty() ? std::string("STD") : abbrev));
    }
    const auto& ups = progress::Data().upgrades;
    for (int s = 0; s < kSlots; ++s) {
        const char slot = char('A' + s);
        const int i = item + s - kFocusSlot;
        std::string name, price, fresh;
        if (s > 0 && i >= 0 && i < int(items.size())) {
            const progress::UpgradeInfo& u = ups[size_t(items[size_t(i)])];
            const uint8_t bits = progress::Current().upgrades[u.id];
            name = strKey(u.title);
            price = (bits & progress::UpgradeBought) ? str(kSold, "Sold") : std::to_string(u.cost);
            if (bits & progress::UpgradeNew) fresh = "$HIDEOUT_THIEFNET_NEW";
        }
        // the row's parts on the ThiefNetMenu geometry: the red New tag, the blue Sold tag, the character's icon on the
        // row, the check in its box once bought (RPCS3: empty rows keep only their box)
        const std::string part = std::string("STATIC_ThiefNetMenuBut") + slot;
        uint8_t bits = 0;
        std::string type;
        if (s > 0 && i >= 0 && i < int(items.size())) {
            const progress::UpgradeInfo& u = ups[size_t(items[size_t(i)])];
            bits = progress::Current().upgrades[u.id];
            type = u.type == "CarmelitaFox" ? "Carmelita" : u.type;
        }
        world::Hud3D_SetPartHidden(kThiefNetHud, part + "New", !(bits & progress::UpgradeNew));
        world::Hud3D_SetPartHidden(kThiefNetHud, part + "Sold", !(bits & progress::UpgradeBought));
        world::Hud3D_SetFace(kThiefNetHud, part + "Icon", type.empty() ? std::string() : "STATIC_ThiefNetMenu" + type);
        world::Hud3D_SetFace(kThiefNetHud, part + "Box", (bits & progress::UpgradeBought) ? "STATIC_ThiefNetMenuCheck" : std::string());
        set(std::string("Slot") + slot + "Name", name);
        set(std::string("Slot") + slot + "Price", price);
        set(std::string("Slot") + slot + "New", fresh);
        if (gui::Widget* w = frame->Child(std::string("Slot") + slot + "New")) w->SetVisible(!fresh.empty());
    }
    if (items.empty()) {
        set("Info", str(kNoUpgrades, "There are no upgrades available for purchase right now"));
        set("Purchase", "");
        return;
    }
    const progress::UpgradeInfo& u = ups[size_t(items[size_t(item)])];
    set("Info", u.desc);
    const bool owned = progress::Current().upgrades[u.id] & progress::UpgradeBought;
    set("Purchase", owned ? std::string() : progress::Coins() >= u.cost ? str(kPressPurchase) : str(kMoreCoins));
}

void Hideout::Impl::updateThiefNet(float, uint32_t, uint32_t pressed) {
    if (pressed & ape::Pad_Circle) {
        app.PlaySound("PauseMenu_Back");
        closeThiefNet();
        return;
    }
    if (items.empty()) return;
    const int before = item;
    if (pressed & ape::Pad_Up) item = std::max(0, item - 1);
    if (pressed & ape::Pad_Down) item = std::min(int(items.size()) - 1, item + 1);
    if (item != before) {
        ape::Hud_LifetimeSounds(kThiefNetHud, item < before ? "scrollUp" : "scrollDown");
        refreshThiefNet();
    }
    if (pressed & ape::Pad_Cross) {
        const progress::UpgradeInfo& u = progress::Data().upgrades[size_t(items[size_t(item)])];
        const bool ok = progress::Buy(u.id);
        ape::Hud_LifetimeSounds(kThiefNetHud, ok ? "purchase" : "purchaseFailed");
        app.Trace("thiefnet: buy %s (%d coins) %s, %d left", u.id.c_str(), u.cost, ok ? "ok" : "refused", progress::Coins());
        bought = bought || ok;
        refreshThiefNet();
    }
}

// ---------------------------------------------------------------- the views' menus
// (RPCS3 build/ref/views1-4: the Japan hideout from the episode poke, the profile poked to
// unlock the costumes; Cross in each view)
void Hideout::Impl::loadViews() {
    // the wardrobe: the Mechanic's <Costume> entries; a mannequin wears its costume once it is unlocked (the episode's
    // flag 0x20: FUN_002e2740 for the entry's EntityDef), its Costume*_Locked / _Unlocked director shows or hides the
    // clothes (RPCS3's bare mannequins on a fresh game)
    if (const ape::XmbNode v = mechanic.FirstChild(kViewCostume))
        for (auto c = v.FirstChild(kCostume); c; c = c.NextSibling(kCostume)) {
            Costume k;
            k.title = attr(c, kCostumeTitle), k.desc = attr(c, kCostumeDesc), k.instance = attr(c, kCostumeInst);
            k.camIn = attr(c, kCostumeCamIn), k.camOut = attr(c, kCostumeCamOut);
            k.toPrev = attr(c, kCostumeToPrev), k.toNext = attr(c, kCostumeToNext);
            k.locked = attr(c, kCostumeLocked), k.unlocked = attr(c, kCostumeUnlocked), k.def = attr(c, "EntityDef");
            k.open = !k.def.empty() && progress::CostumeUnlocked(k.def);
            // the mannequin as an entity (the placed prefab adopted: its static copy goes) and its director with "This"
            // bound to it: SetObject Part= / SetVisible show or hide the clothes (the shared director actions)
            const int statics = w().SetPrefabPartVisible(k.instance, {}, false);
            world::Entity* e = w().Adopt(k.instance, std::string());
            if (e) {
                k.entity = e->id;
                k.placement = e->base;
            }
            const std::string dir = k.open ? k.unlocked : k.locked;
            if (e && !dir.empty()) {
                const std::map<uint32_t, int> bindings{{ape::HashName("This"), e->id}};
                level.Directors().Start(dir, {}, nullptr, &bindings, nullptr, ape::Director_OneShotFlag);
            }
            app.Trace("hideout: costume %s (%s) %s: %s (%d static parts replaced)", k.instance.c_str(), k.def.c_str(),
                      k.open ? "unlocked" : "locked", e ? dir.c_str() : "not adopted", statics);
            costumes.push_back(std::move(k));
        }
    // the van's view
    van = mechanic.FirstChild(kViewLevel);
    if (van) {
        if (world::Entity* tm = level.AdoptProp(attr(van, kVanInstance)); tm && tm->animSet)
            w().PlayAnim(*tm, "Hideout_Idle_Shut", 1, kVanBlendSeconds, world::EndState::Authored, false);
        if (director) {
            auto start = director->def.FirstChild("state");
            while (start && attr(start, "Name") != "start")
                start = start.NextSibling("state");
            const float unitScale[] = {1, 1, 1};
            for (auto event = start.FirstChild("TimeEvent"); event; event = event.NextSibling("TimeEvent"))
                for (auto scale = event.FirstChild("SetScale"); scale; scale = scale.NextSibling("SetScale"))
                    if (attr(scale, "object") == kVanIndicator)
                        scale.GetVec3(ape::HashName("scale"), vanIndicatorScale.data(), unitScale);
        }
    }
    // the arcade: the table tennis rally plays in the view (RPCS3: Sly and Bentley at the table from the start); the
    // cabinet stays broken ("Out of Order") until the arcade is unlocked
    if (director) {
        director->vars.ints[ape::HashName("pingPongAvailable")] = pingPongAvailable(vanVehicle());
        director->vars.ints[ape::HashName("arcadeAvailable")] = 0;
    }
    // the treasures: every <TreasureRow>'s places, the collected ones (any episode's, by the episode data's SpawnerName;
    // a safe's when opened) spawned at their spawner as its gameplay tag's EntityDefName
    std::map<uint32_t, std::pair<std::string, std::string>> owned;   // spawner -> title, desc
    // developers only: SLY4_DEV_SAFE_OPEN=<episode> marks that episode's safe opened (the save in memory) to see
    // its treasure on the shelf without dialling it first
    if (const char* dev = std::getenv("SLY4_DEV_SAFE_OPEN")) progress::SetSafe(dev, 3);
    for (const progress::EpisodeInfo& e : progress::Data().episodes) {
        const auto it = progress::Current().episodes.find(e.id);
        if (it == progress::Current().episodes.end()) continue;
        for (size_t i = 0; i < e.treasures.size(); ++i)
            if (it->second.treasures.count(e.treasures[i]))
                owned[ape::HashName(e.treasures[i])] = {i < e.treasureTitles.size() ? e.treasureTitles[i] : "",
                                                        i < e.treasureDescs.size() ? e.treasureDescs[i] : ""};
        if (!e.safe.empty() && (it->second.safe & 7) == 3) owned[ape::HashName(e.safe)] = {e.safeTitle, e.safeDesc};
    }
    if (const ape::XmbNode v = mechanic.FirstChild(kViewTreasure)) {
        int row = 0;
        for (auto r = v.FirstChild("TreasureRow"); r; r = r.NextSibling("TreasureRow"), ++row) {
            int col = 0;
            for (auto t = r.FirstChild(kTreasureSlot); t; t = t.NextSibling(kTreasureSlot), ++col) {
                const std::string sp = attr(t, "Spawner");
                const auto o = sp.empty() ? owned.end() : owned.find(ape::HashName(sp));
                if (o == owned.end()) continue;
                Treasure k;
                k.spawner = sp, k.row = row, k.col = col, k.title = o->second.first, k.desc = o->second.second;
                k.def = level.SpawnerDef(sp);   // (the level's Sly_EntitySpawner tag: EntityDefName)
                world::Mat4 at;
                if (!k.def.empty() && w().PointWorld(sp, &at)) {
                    if (world::Entity* e = w().Spawn(k.def, at, sp)) {
                        k.entity = e->id;
                        k.pos = {e->world.at(0, 3), e->world.at(1, 3), e->world.at(2, 3)};
                    }
                }
                app.Trace("hideout: treasure %s (%s)%s", sp.c_str(), k.def.c_str(), k.entity < 0 ? " not spawned" : "");
                if (k.entity >= 0) treasures.push_back(std::move(k));
            }
        }
    }
}

Hideout::Impl::VanVehicle Hideout::Impl::vanVehicle() {
    const std::string instance = attr(van, kVanInstance);
    if (const world::Entity* entity = w().Find(instance))
        return entity->def && ape::HashName(entity->def->name) == ape::HashName("TimeMachineWest")
                   ? VanVehicle::West : VanVehicle::Standard;
    return w().Instance(instance) ? VanVehicle::Standard : VanVehicle::Missing;
}

bool Hideout::Impl::arcadeUnlocked() const {
    const auto* episode = flow::EpisodeOf({});
    if (!episode) return true;
    const auto found = progress::Current().episodes.find(episode->id);
    return found != progress::Current().episodes.end() && (found->second.flags & kArcadeUnlockedFlag) != 0;
}

bool Hideout::Impl::pingPongAvailable(VanVehicle vehicle) const {
    const auto present = [&](GangRole role) {
        return std::any_of(chars.begin(), chars.end(), [role](const Character& ch) { return ch.role == role; });
    };
    return vehicle == VanVehicle::Standard && present(GangRole::Sly) && present(GangRole::Bentley);
}

void Hideout::Impl::playGangClip(const Character& ch, world::Entity& entity, const char* clip, bool checkSelectable) {
    // FUN_003c98f8 consumes the queued clip, with the idle fallback for an absent unselectable clip.
    if (checkSelectable && !ch.selectable) {
        const auto* unselectable = entity.animSet ? entity.animSet->Find(ape::HashName("Hideout_Unselectable_Idle")) : nullptr;
        if (unselectable && w().PlayAnim(entity, unselectable->name, 1, 0, world::EndState::Authored, false)) return;
        clip = "Hideout_Idle";
    }
    if (entity.animSet && entity.animSet->Find(ape::HashName(clip)))
        w().PlayAnim(entity, clip, 1, 0, world::EndState::Authored, false);
}

void Hideout::Impl::placeGang(uint32_t from, uint32_t to, bool arriving) {
    const VanVehicle vehicle = vanVehicle();
    const bool unlocked = arcadeUnlocked();
    const bool rally = pingPongAvailable(vehicle);
    if (director) director->vars.ints[ape::HashName("pingPongAvailable")] = rally;
    // The original moves the cast out of the camera's way at departure for these pairs.
    const bool toArcade = to == kViewArcade && (from == kViewLevel || from == kViewTreasure);
    const bool toVan = to == kViewLevel && (from == kViewCostume || from == kViewArcade);
    if (arriving ? to == kViewArcade : !toArcade && !toVan) return;
    for (size_t i = 0; i < chars.size(); ++i) {
        const Character& ch = chars[i];
        world::Entity* e = w().Get(ch.entity);
        if (!e) continue;
        const bool bentley = ch.role == GangRole::Bentley;
        const bool murray = ch.role == GangRole::Murray;
        const bool sly = ch.role == GangRole::Sly;
        const std::string* spawn = &ch.spawn;
        const char* clip = nullptr;
        bool checkSelectable = true;
        // FUN_003bb8ac chooses the destination point independently of the queued clip.
        if (to == kViewLevel) {
            spawn = &ch.vanSpawn;
            if (murray && !unlocked) spawn = from == kViewArcade || arriving ? nullptr : &ch.spawn;
            if (from == kViewArcade && rally && (sly || bentley)) spawn = &ch.arcadeSpawn;
            if (arriving) {
                if (murray) spawn = nullptr;
                if (bentley && vehicle == VanVehicle::Standard) {
                    clip = "Hideout_TimeMachine_Idle";
                    checkSelectable = false;
                }
            } else if (bentley && vehicle == VanVehicle::West) {
                clip = "Hideout_TimeMachine_Open_NoVan";
                checkSelectable = false;
            } else if (!bentley && (from == kViewCostume || unlocked)) {
                clip = "Hideout_TimeMachine_Idle";
            }
        } else if (to == kViewArcade) {
            spawn = (murray && unlocked) || ((sly || bentley) && !rally) ? nullptr : &ch.arcadeSpawn;
            if (from == kViewTreasure || (vehicle == VanVehicle::Standard && !(murray && unlocked))) {
                clip = "Hideout_Arcade_Idle";
            } else if (vehicle != VanVehicle::Standard && (sly || (murray && !unlocked))) {
                clip = "Hideout_Arcade_Idle";
                checkSelectable = false;
            }
        } else {
            if (to == kViewCostume) spawn = &ch.costumeSpawn;
            if (to == kViewTreasure) spawn = &ch.treasureSpawn;
            clip = to == kViewChar && int(i) == focus ? "Hideout_Select" : "Hideout_Idle";
        }
        if (spawn) {
            world::Mat4 at;
            w().PointWorld(*spawn, &at);
            w().SetTransform(*e, at);
            app.Trace("hideout: gang %s view %08x %s at %.3f %.3f %.3f", ch.actor.c_str(), to,
                      arriving ? "arrive" : "depart", at.at(0, 3), at.at(1, 3), at.at(2, 3));
        }
        if (clip) playGangClip(ch, *e, clip, checkSelectable);
    }
}

void Hideout::Impl::animateVan(bool opening) {
    // FUN_003c1820 sends these clips on the cockpit state edges. The
    // TimeMachineWest body keeps its shut pose, along with Bentley.
    const VanVehicle vehicle = vanVehicle();
    if (vehicle == VanVehicle::Standard)
        if (world::Entity* tm = level.AdoptProp(attr(van, kVanInstance)); tm && tm->animSet)
            w().PlayAnim(*tm, opening ? "Hideout_Open" : "Hideout_Shut", 1, kVanBlendSeconds,
                         world::EndState::Authored, false);
    const char* clip = opening ? "Hideout_TimeMachine_Open" : "Hideout_TimeMachine_Shut";
    for (const Character& ch : chars) {
        if (ch.role == GangRole::Murray || (ch.role == GangRole::Bentley && vehicle == VanVehicle::Standard)) {
            if (world::Entity* e = w().Get(ch.entity); e && e->animSet)
                w().PlayAnim(*e, clip, 1, kVanBlendSeconds, world::EndState::Authored, false);
        }
    }
}

std::string Hideout::Impl::viewTicker(uint32_t key) const {
    // (RPCS3: the costume view asks for Cross once a costume is unlocked, the van always, the treasures once one is on
    // the shelves; the arcade's line says it is broken and Cross inspects it)
    if (key == kViewCostume)
        return str(std::any_of(costumes.begin(), costumes.end(), [](const Costume& c) { return c.open; }) ? kSelectCostume : kTickerCostume);
    if (key == kViewLevel) return str(kTransform, "Press $BUTTON_X to transform and enter");
    if (key == kViewArcade) return str(kTickerArcade);
    if (key == kViewTreasure) return str(treasures.empty() ? kTickerTreasure : kSelectTreasure);
    return {};
}

void Hideout::Impl::closeupPrompts() {
    // (RPCS3: "Circle Back" bottom left, "Right stick Orbit" bottom right; no ticker)
    for (const char* h : {"Ticker", "RightButtonPrimary", "RightButtonSecondary", "RightButton"}) ape::Hud_Hide(h);
    ape::Hud_Show("LeftButton", kBackPrompt, 0);
    ape::Hud_Show("RightButtonPrimary", "$BUTTON_RSTICK " + str(kOrbit, "Orbit"), 0);
}

void Hideout::Impl::orbitStart(const world::Vec3& pivot) {
    orbiting = false, orbitYaw = 0, orbitPitch = 0, orbitPivot = pivot;
}

void Hideout::Impl::orbitArcade(float dt) {
    if (!orbiting) {
        if (!w().Camera().animDone) return;
        orbiting = true, orbitYaw = 0, orbitPitch = 0;
        orbitBase = w().Camera().animWorld, orbitFov = w().Camera().animFov;
    }
    // the arcade cabinet's orbit as FUN_003c7950: yaw from the right stick's x, pitch from its -y, each
    // stick x |stick| x Mechanic.Hideout.Arcade.CameraRotSpeed (30 deg / s) a second, kept when let go, within
    // CameraMaxRotY (-25..25 deg) and CameraMaxRotX (-15..20 deg)
    const float speed = app.GameTuning().Float("Mechanic.Hideout.Arcade.CameraRotSpeed", 30.0f);
    orbitYaw = std::clamp(orbitYaw + stickX * std::fabs(stickX) * speed * dt, -25.0f, 25.0f);   // (RPCS3 ar1: right swings to its right)
    orbitPitch = std::clamp(orbitPitch - stickY * std::fabs(stickY) * speed * dt, -15.0f, 20.0f);   // (up: +, raises the camera)
    const world::Vec3 right{orbitBase.at(0, 0), orbitBase.at(1, 0), orbitBase.at(2, 0)};
    // (the pitch about the camera's own right axis through the pivot, then the yaw about +y)
    const float a = -orbitPitch * 3.14159265f / 180.0f, c = std::cos(a), sn = std::sin(a);
    world::Mat4 pitch;   // Rodrigues about `right`
    for (int r = 0; r < 3; ++r)
        for (int k = 0; k < 3; ++k)
            pitch.at(r, k) = (r == k ? c : 0.0f) + (1 - c) * right[size_t(r)] * right[size_t(k)] +
                             sn * (r == 0 ? (k == 1 ? -right[2] : k == 2 ? right[1] : 0.0f)
                                            : r == 1 ? (k == 0 ? right[2] : k == 2 ? -right[0] : 0.0f)
                                                     : (k == 0 ? -right[1] : k == 1 ? right[0] : 0.0f));
    const world::Mat4 about = world::Translate(orbitPivot) * world::RotateY(orbitYaw * 3.14159265f / 180.0f) * pitch *
                             world::Translate({-orbitPivot[0], -orbitPivot[1], -orbitPivot[2]});
    w().SetCamera(about * orbitBase, orbitFov);
}

void Hideout::Impl::backToView() {
    orbiting = false;
    mode = Mode::Select;
    time = 0;
    for (const char* h : {"CostumeMenu", "TreasureMenu", "ReplayMenu", "TravelMenu", "ReplayMenuHeader", "EpisodeMenuHeader"})
        if (ape::Hud_Find(h)) ape::Hud_Hide(h);
    ape::Hud_Hide("RightButton");
    markers();
    prompts();
    ticker(viewTicker(views[size_t(view)].key));
}

// ---- the wardrobe
void Hideout::Impl::setCostumePose(const Costume& entry, double yaw) {
    if (world::Entity* mannequin = w().Get(entry.entity)) {
        world::Mat4 pose = world::RotateY(float(yaw)) * entry.placement;
        for (int axis = 0; axis < 3; ++axis) pose.at(axis, 3) = entry.placement.at(axis, 3);
        w().SetTransform(*mannequin, pose);
    }
}

void Hideout::Impl::restoreCostumePoses(float dt) {
    // The wardrobe outro restores the mannequins over the half-second cosine ease in FUN_003c98f8.
    costumeRestoreTime = std::max(0.0f, costumeRestoreTime - dt);
    const double remaining = 0.5 * (1.0 - std::cos(std::numbers::pi * costumeRestoreTime / kCostumeRestoreSeconds));
    for (Costume& entry : costumes) {
        if (entry.yaw == 0) continue;
        setCostumePose(entry, entry.yaw * remaining);
        if (costumeRestoreTime == 0) entry.yaw = 0;
    }
}

void Hideout::Impl::openCostume(int c, bool first) {
    if (costumeRestoreTime > 0) restoreCostumePoses(costumeRestoreTime);
    const int from = costume;
    costume = c;
    const Costume& k = costumes[size_t(c)];
    // the camera: the view to the costume, or the clip between neighbours (CostumeAToCostumeB / ...BToCostumeA), else
    // back out and in
    std::string clip = k.camIn;
    if (!first && from >= 0) {
        const Costume& f = costumes[size_t(from)];
        if (c == from + 1 && !f.toNext.empty()) clip = f.toNext;
        else if (c == from - 1 && !f.toPrev.empty()) clip = f.toPrev;
    }
    w().PlayCamera(clip, 1, 0);
    setText("InGame.3DElements.CostumeMenu", "Header.Msg", strKey(k.title));
    setText("InGame.3DElements.CostumeMenu", "Info.Msg", strKey(k.desc));
    if (first) {
        ape::Hud_Show("CostumeMenu");
        closeupPrompts();
    }
    app.Trace("hideout: costume %s", k.def.c_str());
}

void Hideout::Impl::updateCostume(float dt, uint32_t pressed) {
    Costume& current = costumes[size_t(costume)];
    if (current.entity >= 0) {
        const double stick = std::clamp(stickX, -1.0f, 1.0f);
        const double input = stick * std::abs(stick);
        const double damp = std::clamp(app.TuneFloat("Mechanic.Hideout.Costume.RotDampening"), 0.0f, 1.0f);
        const double speed = app.TuneFloat("Mechanic.Hideout.Costume.RotSpeedController");
        constexpr double kReferenceHz = 30.0;
        // FUN_003c25c8 damps at the 60 Hz rate and applies a yaw increment at each 30 Hz update.
        // Sum that geometric series for a fractional update to keep the turn consistent at other frame rates.
        const double retention = (1.0 - damp) * (1.0 - damp);
        const double ticks = dt * kReferenceHz;
        const double retained = std::pow(retention, ticks);
        const double turn = retention < 1.0
                                ? input * ticks + (costumeStick - input) * retention * (1.0 - retained) / (1.0 - retention)
                                : costumeStick * ticks;
        costumeStick = input + (costumeStick - input) * retained;
        if (turn != 0) {
            current.yaw = std::remainder(current.yaw + std::numbers::pi * speed * turn, 2.0 * std::numbers::pi);
            setCostumePose(current, current.yaw);
        }
    }
    if (pressed & ape::Pad_Circle) {
        w().PlayCamera(current.camOut, 1, 0);
        costumeStick = 0;
        costumeRestoreTime = kCostumeRestoreSeconds;
        costume = -1;
        backToView();
        return;
    }
    // left / right: the previous / next unlocked one (FUN_00374af0's search; none further: no move)
    const int dir = (pressed & ape::Pad_Right) ? 1 : (pressed & ape::Pad_Left) ? -1 : 0;
    if (!dir) return;
    for (int c = costume + dir; c >= 0 && c < int(costumes.size()); c += dir)
        if (costumes[size_t(c)].open) {
            openCostume(c, false);
            return;
        }
}

// ---- the van: the time machine, the cockpit, Replay Jobs / Time Travel
void Hideout::Impl::openVan() {
    if (!van) return;
    mode = Mode::Van;
    time = 0;
    vanLeaving = false;
    placeVanIndicator();
    for (const char* h : {"Ticker", "RightButtonPrimary", "RightButtonSecondary"}) ape::Hud_Hide(h);
    animateVan(true);
    state(attr(van, kVanIntro));
    ape::Hud_Show("LeftButton", kBackPrompt, 0);
    ape::Hud_Show("RightButton", "$BUTTON_X " + str(kSelect, "Select"), 0);
}

void Hideout::Impl::placeVanIndicator() {
    const world::Entity* indicator = director ? w().Get(director->Object(kVanIndicator)) : nullptr;
    world::Mat4 anchor;
    vanIndicatorPlaced = indicator && w().PointWorld(kCockpitChoices[vanChoice].indicator, &anchor);
    if (!vanIndicatorPlaced) return;
    for (int c = 0; c < 3; ++c) {
        vanIndicatorFrom[size_t(c)] = indicator->base.at(c, 3);
        vanIndicatorTo[size_t(c)] = anchor.at(c, 3);
    }
    vanIndicatorTime = 0;
}

void Hideout::Impl::updateVanIndicator(float dt, bool shown) {
    world::Entity* indicator = director ? w().Get(director->Object(kVanIndicator)) : nullptr;
    if (!indicator) return;
    if (vanIndicatorPlaced && vanIndicatorTime < kVanIndicatorSeconds) {
        vanIndicatorTime = std::min(vanIndicatorTime + dt, kVanIndicatorSeconds);
        const float blend = ease(vanIndicatorTime / kVanIndicatorSeconds);
        world::Mat4 pose;
        for (int c = 0; c < 3; ++c) {
            pose.at(c, c) = vanIndicatorScale[size_t(c)];
            pose.at(c, 3) = std::lerp(vanIndicatorFrom[size_t(c)], vanIndicatorTo[size_t(c)], blend);
        }
        w().SetTransform(*indicator, pose);
    }
    shown = shown && vanIndicatorPlaced;
    if (shown && !indicator->prefabMotion) w().EnablePrefabMotion(*indicator);
    if (indicator->visible != shown) w().SetVisible(*indicator, shown, true);
}

void Hideout::Impl::updateCockpitHeaders() {
    const float aspect = world::Hud3D_Aspect();
    const agl::View scene = w().View(aspect);
    const agl::View hud = world::Hud3D_Camera(aspect);
    const world::Mat4 hudToWorld = hud.view.inverseAffine();
    const float sceneTangent = std::tan(scene.fovY * std::numbers::pi_v<float> / 360.0f);
    const float hudTangent = std::tan(hud.fovY * std::numbers::pi_v<float> / 360.0f);
    const float scale = hudTangent / sceneTangent;
    for (const auto& choice : kCockpitChoices) {
        world::Mat4 anchor;
        if (!w().PointWorld(choice.banner, &anchor)) continue;
        const world::Vec3 p = scene.view.point({anchor.at(0, 3), anchor.at(1, 3), anchor.at(2, 3)});
        const float sceneDepth = -p[2];
        if (sceneDepth <= 0) continue;
        // FUN_003c1450 projects with the scene camera and keeps the HUD inverse's homogeneous coordinates.
        // Both use the same viewport, so their aspect factors cancel in the horizontal projection.
        const float clipZ = (sceneDepth - scene.nearZ) * scene.farZ / (scene.farZ - scene.nearZ);
        const float hudW = (sceneDepth - clipZ * (1.0f - kCockpitHudNear / hud.farZ)) / kCockpitHudNear;
        const world::Vec3 q = hudToWorld.dir({p[0] * scale, p[1] * scale, p[2]});
        // Translate the HUD in its plane, preserving the prefab's authored depth and orientation.
        world::Hud3D_SetPosition(choice.hud, {q[0] + hudToWorld.at(0, 3) * hudW,
                                             q[1] + hudToWorld.at(1, 3) * hudW, 0.0f});
    }
}

void Hideout::Impl::showCockpit() {
    mode = Mode::Cockpit;
    for (const auto& choice : kCockpitChoices)
        ape::Hud_Show(choice.hud, choice.title, 0);
    updateCockpitHeaders();
    updateVanIndicator(0, true);
}

void Hideout::Impl::hideCockpit() {
    for (const auto& choice : kCockpitChoices)
        ape::Hud_Hide(choice.hud);
    updateVanIndicator(0, false);
}

void Hideout::Impl::updateVan(float dt) {
    if (vanLeaving) {
        // LevelSelectOutro starts the authored camera clip at time zero.
        if (w().Camera().animDone) backToView();
        return;
    }
    updateVanIndicator(dt, false);
    // TODO: the cockpit entrance still uses a timeout if the clip has not completed.
    if ((time > 0.3f && w().Camera().animDone) || time > 3.0f) showCockpit();
}

void Hideout::Impl::openVanMenu() {
    // Replay Jobs: the episode's jobs (done: its title, Cross replays it; not yet: "?????"); Time Travel: the story
    // episodes (open: its title and completion, Cross goes to its hideout)
    hideCockpit();
    vanList.clear();
    vanItem = 0;
    const progress::Catalog& data = progress::Data();
    if (vanChoice == 0) {
        if (const progress::EpisodeInfo* e = flow::EpisodeOf({})) vanList = e->jobs;
        state(attr(van, kJobIntro));
    } else {
        // FUN_00358b64 uses the six episode art pools, starting on the Paris prologue.
        static const char* const episodes[]{"Paris Prologue", "Japan", "West", "IceAge", "England", "Arabia"};
        for (const char* id : episodes) {
            const auto episode = std::find_if(data.episodes.begin(), data.episodes.end(),
                                              [id](const progress::EpisodeInfo& e) { return e.id == id; });
            if (episode != data.episodes.end()) vanList.push_back(int(episode - data.episodes.begin()));
        }
        travelPanels = {vanList.size() > 1 ? 1 : 0, 0};
        travelScroll = queuedTravelScroll = 0;
        state(attr(van, kEpisodeIntro));
    }
    mode = vanChoice == 0 ? Mode::Replay : Mode::Travel;
    time = 0;
    const char* hud = vanChoice == 0 ? "ReplayMenu" : "TravelMenu";
    ape::Hud_Show(hud);
    ape::Hud_LifetimeSounds(hud, "intro");
    refreshVanMenu();
}

void Hideout::Impl::refreshVanMenu() {
    const progress::Catalog& data = progress::Data();
    const int n = int(vanList.size());
    if (!n) return;
    const auto wrap = [n](int i) { return ((i % n) + n) % n; };
    if (mode == Mode::Replay) {
        // (ReplayMenu NumSlots 6, FocusSlot 3: A scrolls in, D the focus; RPCS3 shows the list going round)
        const char* frame = "InGame.3DElements.Replay";
        for (int sl = 0; sl < 6; ++sl) {
            // (slot A only shows while scrolling in: empty at rest, as ThiefNet's)
            const progress::JobInfo& j = data.jobs[size_t(vanList[size_t(wrap(vanItem + sl - 3))])];
            const bool done = progress::Job(j.id) == progress::JobState::Complete;
            setText(frame, std::string("Slot") + char('A' + sl) + "Name.Text",
                    sl == 0 ? std::string() : done ? strKey(j.title) : str(kUnknown, "?????"));
            world::Hud3D_SetFace("ReplayMenu", std::string("STATIC_ReplayMenuBut") + char('A' + sl) + "Box",
                                 done && sl > 0 ? "STATIC_ReplayMenuCheck" : std::string());
        }
        const progress::JobInfo& j = data.jobs[size_t(vanList[size_t(vanItem)])];
        const bool done = progress::Job(j.id) == progress::JobState::Complete;
        setText(frame, "Info.Text", done ? strKey(j.desc) : str(kUnknown, "?????"));
        return;
    }
    // TravelMenu NumSlots 4, FocusSlot 2
    const char* frame = "InGame.3DElements.EpisodeMenu";
    const progress::EpisodeInfo& e = data.episodes[size_t(vanList[size_t(vanItem)])];
    const bool open = progress::Episode(e.id) != progress::EpisodeState::Locked;
    const progress::Completion c = progress::Percentages(progress::Current());
    const auto it = progress::Current().episodes.find(e.id);
    const progress::EpisodeProgress* p = it == progress::Current().episodes.end() ? nullptr : &it->second;
    char line[96];
    // (two picture panels, A and B, turn over when the focus moves; B faces the camera at rest, A is its back: RPCS3
    // shows the title on the picture's lower edge. The picture is the episode's Period<abbr> (TravelMenu<abbr>_C), the
    // icon its Artifact<abbr>, the mask icon MaskIcon<abbr>; the rows' icons stay "?" (Boss NA) until the episode is done)
    // the episodes' parts are the EBOOT's own tables (data 0xf64e58 Period, 0xf64e70 Artifact, 0xf64e88 /
    // 0xf64ea0 Boss by episode, 0xf64ee8 / 0xf64f00 MaskIcon by episode): PA JP WW IA EN AR in the story's order, the
    // epilogue's boss and mask Paris'; NA (the "?" parts) for a locked one
    static const char* const kEpisodes[7] = {"Paris Prologue", "Japan", "West", "IceAge", "England", "Arabia", "Paris Epilogue"};
    static const char* const kAbbr[7] = {"PA", "JP", "WW", "IA", "EN", "AR", "PA"};
    const auto abbr = [](const std::string& id) -> std::string {
        for (int i = 0; i < 7; ++i)
            if (id == kEpisodes[i]) return kAbbr[i];
        return "NA";
    };
    const std::string ab = open ? abbr(e.id) : "NA";
    // FUN_0037e108 uses the animated Period and Artifact anchors for both episode panels.
    for (size_t i = 0; i < travelPanels.size(); ++i) {
        const char panel = char('A' + i);
        const auto& episode = data.episodes[size_t(vanList[size_t(travelPanels[i])])];
        const bool unlocked = progress::Episode(episode.id) != progress::EpisodeState::Locked;
        const std::string suffix = unlocked ? abbr(episode.id) : "NA";
        const std::string period = std::string("STATIC_TravelMenuPeriod") + panel;
        const std::string title = !unlocked ? str(kUnknown, "?????") :
            episode.id == "Paris Prologue" ? strKey("$ParisLevelName") : strKey(episode.title);
        setText(frame, std::string("Title") + panel + ".Text", title);
        world::Hud3D_SetTextFacingPart("TravelMenu", std::string("STATIC_TravelMenuTitle") + panel, period);
        world::Hud3D_SetFace("TravelMenu", period, "STATIC_TravelMenuPeriod" + suffix);
        world::Hud3D_SetFace("TravelMenu", std::string("STATIC_TravelMenuArtifact") + panel, "STATIC_TravelMenuArtifact" + suffix);
    }
    world::Hud3D_SetFace("TravelMenu", "STATIC_TravelMenuMaskIcon", "STATIC_TravelMenuMaskIcon" + (ab == "NA" ? std::string("JP") : ab));
    for (int sl = 0; sl < 4; ++sl) {
        const progress::EpisodeInfo& r = data.episodes[size_t(vanList[size_t(wrap(vanItem + sl - 2))])];
        const bool done = progress::Episode(r.id) == progress::EpisodeState::Complete;
        world::Hud3D_SetFace("TravelMenu", std::string("STATIC_TravelMenuButton") + char('A' + sl),
                             "STATIC_TravelMenuBoss" + (done ? abbr(r.id) : std::string("NA")));   // (every slot: RPCS3's top one too)
    }
    std::snprintf(line, sizeof line, "%s %d%%", str(kGameComplete, "Game Complete:").c_str(), int(c.game));
    setText(frame, "GameProgress.Text", line);
    const auto ec = c.episodes.find(e.id);
    std::snprintf(line, sizeof line, "%s %d%%", str(kEpisodeComplete, "Episode Complete:").c_str(), ec == c.episodes.end() ? 0 : int(ec->second));
    setText(frame, "EpisodeProgress.Text", line);
    auto pair = [&](const char* what, int have, int total) {
        setText(frame, std::string(what) + ".3DText_Msg_Numerator", total > 0 ? std::to_string(have) : std::string("N"));
        setText(frame, std::string(what) + ".3DText_Msg_Denominator", total > 0 ? std::to_string(total) : std::string("A"));
    };
    int bottles = 0, masks = 0, treas = 0;
    if (p) {
        for (uint32_t b = p->bottles; b; b &= b - 1) ++bottles;
        for (const std::string& m : e.masks) masks += p->masks.count(m) ? 1 : 0;
        for (const std::string& t : e.treasures) treas += p->treasures.count(t) ? 1 : 0;
    }
    pair("Bottles", bottles, e.bottles);
    pair("Masks", masks, int(e.masks.size()));
    pair("Treasures", treas, int(e.treasures.size()));
    pair("Safes", p && (p->safe & 7) == 3 ? 1 : 0, e.safe.empty() ? 0 : 1);
}

void Hideout::Impl::placeTravelScroll() {
    constexpr auto hudName = "TravelMenu";
    const ape::Hud* hud = ape::Hud_Find(hudName);
    if (!hud || !hud->node) return;
    const char* indicator = hud->node.GetString(0xfc493adbu);
    const char* top = hud->node.GetString(0x90b6cf40u);
    const char* bottom = hud->node.GetString(0x464245fau);
    world::Mat4 current, start, end;
    if (!indicator || !top || !bottom ||
        !world::Hud3D_PartWorld(hudName, indicator, &current, true) ||
        !world::Hud3D_PartWorld(hudName, top, &start, true) ||
        !world::Hud3D_PartWorld(hudName, bottom, &end, true)) return;

    // FUN_0037e108 preserves the indicator's basis and interpolates the authored endpoints.
    constexpr float kScrollStep = 1.0f / 5.0f;   // the executable's float at 0x37e104
    world::Vec3 shift;
    for (int axis = 0; axis < 3; ++axis)
        shift[size_t(axis)] = std::lerp(start.at(axis, 3), end.at(axis, 3), float(vanItem) * kScrollStep) - current.at(axis, 3);
    const world::Mat4 move = world::Translate(shift);
    world::Hud3D_SetPartTransform(hudName, indicator, &move, true, true);
}

void Hideout::Impl::updateVanMenu(uint32_t pressed) {
    const char* hud = mode == Mode::Replay ? "ReplayMenu" : "TravelMenu";
    if (pressed & ape::Pad_Circle) {
        ape::Hud_LifetimeSounds(hud, "outro");
        ape::Hud_Hide(hud);
        state(attr(van, mode == Mode::Replay ? kJobOutro : kEpisodeOutro));
        mode = Mode::Van;   // (back to the cockpit once the camera is there)
        placeVanIndicator();
        time = 0;
        return;
    }
    const int n = int(vanList.size());
    if (!n) return;
    const int direction = (pressed & ape::Pad_Up) ? -1 : (pressed & ape::Pad_Down) ? 1 : 0;
    if (mode == Mode::Travel) {
        placeTravelScroll();
        if (travelScroll != 0 && world::Hud3D_ClipPlaying(hud)) {
            if (direction != 0) queuedTravelScroll = direction;
            return;
        }
        travelScroll = 0;
        if (world::Hud3D_Phase(hud) != 3) return;
        const int scroll = direction != 0 ? direction : queuedTravelScroll;
        queuedTravelScroll = 0;
        if (scroll != 0) {
            // FUN_0037cca8 plays the scroll at 2x. Keep both episode bindings through its final pose.
            const char* clip = scroll < 0 ? "TravelMenu_ScrollUp" : "TravelMenu_ScrollDn";
            if (world::Hud3D_PlayClip(hud, clip, 2.0f)) {
                const int previous = vanItem;
                vanItem = (vanItem + scroll + n) % n;
                travelPanels = scroll < 0 ? std::array<int, 2>{vanItem, previous} : std::array<int, 2>{previous, vanItem};
                travelScroll = scroll;
                placeTravelScroll();
                ape::Hud_LifetimeSounds(hud, scroll < 0 ? "scrollUp" : "scrollDown");
                refreshVanMenu();
            }
            return;
        }
    } else if (direction != 0) {
        vanItem = (vanItem + direction + n) % n;
        ape::Hud_LifetimeSounds(hud, direction < 0 ? "scrollUp" : "scrollDown");
        refreshVanMenu();
    }
    if (!(pressed & ape::Pad_Cross)) return;
    const progress::Catalog& data = progress::Data();
    if (mode == Mode::Replay) {
        const progress::JobInfo& j = data.jobs[size_t(vanList[size_t(vanItem)])];
        if (progress::Job(j.id) != progress::JobState::Complete) {
            ape::Hud_LifetimeSounds(hud, "selectFailed");
            return;
        }
        ape::Hud_LifetimeSounds(hud, "select");
        ape::Hud_Hide(hud);
        app.Trace("hideout: replay %s", j.id.c_str());
        leave(flow::LevelPath(j.level), j.id, j.character);
        return;
    }
    const progress::EpisodeInfo& e = data.episodes[size_t(vanList[size_t(vanItem)])];
    const progress::EpisodeInfo* now = flow::EpisodeOf({});
    if (progress::Episode(e.id) == progress::EpisodeState::Locked || e.hideout.empty() || (now && now->id == e.id)) {
        ape::Hud_LifetimeSounds(hud, "selectFailed");
        return;
    }
    ape::Hud_LifetimeSounds(hud, "select");
    ape::Hud_Hide(hud);
    app.Trace("hideout: time travel to %s (%s)", e.id.c_str(), e.hideout.c_str());
    pendingLevel = flow::LevelPath(e.hideout), pendingJob.clear(), pendingActor.clear();
    mode = Mode::Outro;
    time = 0;
    travel = true;
}

// ---- the treasures
namespace {
// a rotation matrix's quaternion (x y z w) and back (the camera's interpolation: FUN_005554f8 / FUN_0074c0c8)
void matQuat(const world::Mat4& m, float q[4]) {
    const float tr = m.at(0, 0) + m.at(1, 1) + m.at(2, 2);
    if (tr > 0) {
        const float s = std::sqrt(tr + 1.0f) * 2;
        q[3] = 0.25f * s, q[0] = (m.at(2, 1) - m.at(1, 2)) / s, q[1] = (m.at(0, 2) - m.at(2, 0)) / s, q[2] = (m.at(1, 0) - m.at(0, 1)) / s;
    } else if (m.at(0, 0) > m.at(1, 1) && m.at(0, 0) > m.at(2, 2)) {
        const float s = std::sqrt(1.0f + m.at(0, 0) - m.at(1, 1) - m.at(2, 2)) * 2;
        q[3] = (m.at(2, 1) - m.at(1, 2)) / s, q[0] = 0.25f * s, q[1] = (m.at(0, 1) + m.at(1, 0)) / s, q[2] = (m.at(0, 2) + m.at(2, 0)) / s;
    } else if (m.at(1, 1) > m.at(2, 2)) {
        const float s = std::sqrt(1.0f + m.at(1, 1) - m.at(0, 0) - m.at(2, 2)) * 2;
        q[3] = (m.at(0, 2) - m.at(2, 0)) / s, q[0] = (m.at(0, 1) + m.at(1, 0)) / s, q[1] = 0.25f * s, q[2] = (m.at(1, 2) + m.at(2, 1)) / s;
    } else {
        const float s = std::sqrt(1.0f + m.at(2, 2) - m.at(0, 0) - m.at(1, 1)) * 2;
        q[3] = (m.at(1, 0) - m.at(0, 1)) / s, q[0] = (m.at(0, 2) + m.at(2, 0)) / s, q[1] = (m.at(1, 2) + m.at(2, 1)) / s, q[2] = 0.25f * s;
    }
}
world::Mat4 quatMat(const float q[4], const world::Vec3& t) {
    hp::hk::Qs qs;
    qs.r = {q[0], q[1], q[2], q[3]};
    qs.t = {t[0], t[1], t[2]};
    return world::FromQs(qs);
}

// FUN_0074c0c8 chooses the shorter quaternion arc and interpolates linearly for nearby rotations.
world::Mat4 treasureBlend(const world::Mat4& from, const world::Mat4& to, float k) {
    float a[4], b[4];
    matQuat(from, a);
    matQuat(to, b);
    float dot = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
    if (dot < 0) {
        for (float& component : b) component = -component;
        dot = -dot;
    }
    float wa = 1 - k, wb = k;
    if (dot <= 0.99f) {
        const float angle = std::acos(dot);
        const float sinAngle = std::sin(angle);
        wa = std::sin((1 - k) * angle) / sinAngle;
        wb = std::sin(k * angle) / sinAngle;
    }
    float q[4];
    for (int i = 0; i < 4; ++i) q[i] = a[i] * wa + b[i] * wb;
    const float length = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    for (float& component : q) component /= length;
    world::Vec3 pos;
    for (int i = 0; i < 3; ++i) pos[size_t(i)] = std::lerp(from.at(i, 3), to.at(i, 3), k);
    return quatMat(q, pos);
}
}  // namespace

// the camera from where it is now to the treasure's close-up (or, t < 0, back to the room's view)
void Hideout::Impl::treasureCamera(int t, float seconds) {
    const world::Mat4 now = w().Camera().world;
    camPosFrom = {now.at(0, 3), now.at(1, 3), now.at(2, 3)};
    matQuat(now, camRotFrom);
    world::Mat4 to = roomCam;
    if (t >= 0) {
        const world::Vec3 p = treasures[size_t(t)].pos;
        const std::array<float, 3> cp = app.GameTuning().Has("Mechanic.Hideout.Treasure.CameraPos")
                                            ? app.TuneVec3("Mechanic.Hideout.Treasure.CameraPos") : std::array<float, 3>{9.718f, 3.174f, -2.27f};
        const world::Vec3 eye{cp[0], p[1] + app.GameTuning().Float("Mechanic.Hideout.Treasure.CameraOffset", 1.0f), cp[2]};
        // (look at the treasure, up +y: FUN_00748b7c's cross products; the camera looks down its -z)
        world::Vec3 f{p[0] - eye[0], p[1] - eye[1], p[2] - eye[2]};
        const float n = std::sqrt(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
        for (float& c : f) c /= n > 0 ? n : 1;
        world::Vec3 r{-f[2], 0, f[0]};   // f x up
        const float rn = std::sqrt(r[0] * r[0] + r[2] * r[2]);
        r[0] /= rn > 0 ? rn : 1, r[2] /= rn > 0 ? rn : 1;
        const world::Vec3 u{r[1] * f[2] - r[2] * f[1], r[2] * f[0] - r[0] * f[2], r[0] * f[1] - r[1] * f[0]};
        for (int k = 0; k < 3; ++k) to.at(k, 0) = r[size_t(k)], to.at(k, 1) = u[size_t(k)], to.at(k, 2) = -f[size_t(k)], to.at(k, 3) = eye[size_t(k)];
    }
    camPosTo = {to.at(0, 3), to.at(1, 3), to.at(2, 3)};
    matQuat(to, camRotTo);
    if (camRotFrom[0] * camRotTo[0] + camRotFrom[1] * camRotTo[1] + camRotFrom[2] * camRotTo[2] + camRotFrom[3] * camRotTo[3] < 0)
        for (float& c : camRotTo) c = -c;
    tTime = 0, tDur = std::max(1e-3f, seconds);
    tPhase = TPhase::Moving;
}

// the arrow (the director's TreasureSelectIndicator) IconOffset above the selected treasure
void Hideout::Impl::treasureArrow(bool shown) {
    world::Entity* e = director ? w().Get(director->Object("TreasureSelectIndicator")) : nullptr;
    if (!e) return;
    if (shown && treasure >= 0) {
        const float k = ease(arrowTime);
        world::Mat4 at = e->world;
        for (int c = 0; c < 3; ++c) at.at(c, 3) = arrowFrom[size_t(c)] + (arrowTo[size_t(c)] - arrowFrom[size_t(c)]) * k;
        w().SetTransform(*e, at);
        if (!e->prefabMotion) w().EnablePrefabMotion(*e);
    }
    w().SetVisible(*e, shown && treasure >= 0, true);
}

// FUN_003be768: the d-pad over the shelves' grid (the <TreasureRow>s' slots): along the row (left / right) or to the
// next row with a treasure in the same slot (up / down), skipping the empty slots; none there: the nearest treasure
// (by distance) in the rows / slots that way
int Hideout::Impl::treasureStep(uint32_t pressed) const {
    if (treasure < 0) return -1;
    const Treasure& at = treasures[size_t(treasure)];
    auto find = [&](int row, int col) {
        for (size_t i = 0; i < treasures.size(); ++i)
            if (treasures[i].row == row && treasures[i].col == col) return int(i);
        return -1;
    };
    int maxRow = 0, maxCol = 0;
    for (const Treasure& t : treasures) maxRow = std::max(maxRow, t.row), maxCol = std::max(maxCol, t.col);
    const bool left = pressed & ape::Pad_Left, right = pressed & ape::Pad_Right, up = pressed & ape::Pad_Up, down = pressed & ape::Pad_Down;
    const int dc = left ? -1 : right ? 1 : 0, dr = left || right ? 0 : up ? -1 : down ? 1 : 0;
    if (!dc && !dr) return -1;
    for (int r = at.row + dr, c = at.col + dc; r >= 0 && c >= 0 && r <= maxRow && c <= maxCol; r += dr, c += dc)
        if (const int i = find(r, c); i >= 0) return i;
    // (the nearest one: in the rows above / below, or the slots left / right in the other rows)
    int best = -1;
    float bestD = 3.4e38f;
    for (size_t i = 0; i < treasures.size(); ++i) {
        const Treasure& t = treasures[i];
        const bool way = dr ? (dr < 0 ? t.row < at.row : t.row > at.row) : (t.row != at.row && (dc < 0 ? t.col < at.col : t.col > at.col));
        if (!way) continue;
        const float d = std::hypot(t.pos[0] - at.pos[0], t.pos[1] - at.pos[1], t.pos[2] - at.pos[2]);
        if (d < bestD) bestD = d, best = int(i);
    }
    return best;
}

void Hideout::Impl::openTreasure(int t) {
    // (FUN_003beda0 state 0 + Cross: the room's camera kept for the way back, the camera to the first treasure in the
    // grid's order over CameraTransTime; the ticker its Title, Back / Select)
    roomCam = w().Camera().world, roomFov = w().Camera().fov;
    treasure = t;
    arrowTime = 1, arrowFrom = arrowTo = {treasures[size_t(t)].pos[0], treasures[size_t(t)].pos[1] + app.GameTuning().Float("Mechanic.Hideout.Treasure.IconOffset", 1.5f),
                                          treasures[size_t(t)].pos[2]};
    treasureCamera(t, app.GameTuning().Float("Mechanic.Hideout.Treasure.CameraTransTime", 1.0f));
    tAfter = TPhase::Close;
    treasureArrow(false);
    for (const char* h : {"RightButtonPrimary", "RightButtonSecondary", "RightButton"}) ape::Hud_Hide(h);
    ape::Hud_Show("LeftButton", "$HIDEOUT_BUTTON_BACK", 0);
    ape::Hud_Show("RightButtonPrimary", "$HIDEOUT_BUTTON_SELECT", 0);
    ticker(strKey(treasures[size_t(t)].title));
    app.Trace("hideout: treasure %s", treasures[size_t(t)].spawner.c_str());
}

void Hideout::Impl::selectTreasure(int next) {
    const float off = app.GameTuning().Float("Mechanic.Hideout.Treasure.IconOffset", 1.5f);
    world::Entity* indicator = director ? w().Get(director->Object("TreasureSelectIndicator")) : nullptr;
    arrowFrom = indicator ? indicator->world.point({0, 0, 0}) : arrowTo;
    treasure = next;
    arrowTo = treasures[size_t(next)].pos;
    arrowTo[1] += off;
    arrowTime = 0;
    treasureCamera(next, app.GameTuning().Float("Mechanic.Hideout.Treasure.CameraRotTime", 0.3f));
    tAfter = TPhase::Close;
    ticker(strKey(treasures[size_t(next)].title));
    app.Trace("hideout: treasure %s", treasures[size_t(next)].spawner.c_str());
}

void Hideout::Impl::inspectTreasure() {
    const Treasure& selected = treasures[size_t(treasure)];
    const world::Entity* shelf = w().Get(selected.entity);
    if (!shelf || !shelf->def) return;

    setText("InGame.3DElements.TreasureMenu", "Header.Msg", strKey(selected.title));
    setText("InGame.3DElements.TreasureMenu", "Info.Msg", strKey(selected.desc));
    ape::Hud_Show(kTreasureHud);
    world::Mat4 anchor;
    if (!world::Hud3D_PartWorld(kTreasureHud, kTreasureAnchor, &anchor)) {
        ape::Hud_Hide(kTreasureHud);
        return;
    }

    // FUN_003beda0 clones the model into HUD space, then hides the shelf entity until the copy has returned.
    treasureLiftStart = world::Hud3D_FromScene(shelf->world);
    const float aspect = world::Hud3D_Aspect();
    treasureLiftScale = 1 + (world::Hud3D_Camera(aspect).fovY - w().View(aspect).fovY) / 100;
    const std::string& prefab = shelf->def->objInstName.empty() ? shelf->def->objDefName : shelf->def->objInstName;
    world::Entity* copy = w().SpawnGeom(prefab, treasureLiftStart);
    if (!copy) {
        ape::Hud_Hide(kTreasureHud);
        return;
    }
    copy->hudPass = copy->hudSpace = true;
    // FUN_003beda0 applies this mask to the inspection copy before registering it for HUD lighting.
    copy->lightGroupOverride = 0xd020u;
    copy->scaledHudLighting = true;
    w().SetTransform(*copy, treasureLiftStart);
    if (world::Entity* original = w().Get(selected.entity)) w().SetVisible(*original, false, true);
    treasureCopy = copy->id;
    treasureLiftFrom = treasureLiftStart;
    treasureLiftTime = 0;
    treasureTurn = {};
    tPhase = TPhase::Lift;
    treasureArrow(false);

    const std::map<uint32_t, int> bind{{ape::HashName("This"), treasureCopy}};
    level.Directors().Start("Treasure_Transition_In", {}, nullptr, &bind, nullptr, ape::Director_OneShotFlag);
    ape::Hud_Hide("Ticker");
    ape::Hud_Show("RightButtonPrimary", "$RSTICK_CIRCLE_ANIM $HIDEOUT_STR_ORBIT", 0);
    app.Trace("hideout: inspect treasure %s", selected.spawner.c_str());
}

void Hideout::Impl::updateTreasureInspection(float dt, uint32_t pressed) {
    world::Entity* copy = w().Get(treasureCopy);
    if (!copy) return;
    const float scale = app.GameTuning().Float("Mechanic.Hideout.Treasure.ScaleMult", 2.0f);
    if (tPhase == TPhase::Inspect) {
        treasureNext = treasureStep(pressed);
        if (treasureNext >= 0 || (pressed & ape::Pad_Circle)) {
            if (treasureSparkles) {
                treasureSparkles->ChangeState("end");
                treasureSparkles->oneShot = true;
                treasureSparkles = nullptr;
            }
            const std::map<uint32_t, int> bind{{ape::HashName("This"), treasureCopy}};
            level.Directors().Start("Treasure_Transition_Out", {}, nullptr, &bind, nullptr, ape::Director_OneShotFlag);
            treasureLiftFrom = copy->world;
            for (int i = 0; i < 3; ++i)
                for (int j = 0; j < 3; ++j) treasureLiftFrom.at(i, j) /= scale;
            treasureLiftTime = 0;
            tPhase = TPhase::Lower;
            ape::Hud_Hide(kTreasureHud);
            if (treasureNext < 0) ticker(strKey(treasures[size_t(treasure)].title));
            return;
        }

        world::Mat4 pose;
        if (!world::Hud3D_PartWorld(kTreasureHud, kTreasureAnchor, &pose)) return;
        const auto squaredAxis = [](float stick) {
            const float fromCenter = stick * 127;
            const float axis = (std::max(0.0f, fromCenter - 10) + std::min(0.0f, fromCenter + 11)) / 117;
            return axis * std::abs(axis);
        };
        const float yaw = squaredAxis(stickX);
        const float pitch = squaredAxis(stickY);
        const float automatic = app.GameTuning().Float("Mechanic.Hideout.Treasure.RotSpeedDefault", 0.05f);
        const float speed = app.GameTuning().Float("Mechanic.Hideout.Treasure.RotSpeedController", 0.0175f);
        const float damp = std::clamp(app.GameTuning().Float("Mechanic.Hideout.Treasure.RotDampening", 0.1f), 0.0f, 1.0f);
        // FUN_004a8458 damps at 60 Hz. Integrate the filtered stick over fractional 30 Hz updates.
        const float ticks = dt * 30;
        const float retention = (1 - damp) * (1 - damp);
        const float retained = std::pow(retention, ticks);
        const auto turn = [&](float input, float& filtered) {
            const float sum = retention < 1 ? input * ticks + (filtered - input) * retention * (1 - retained) / (1 - retention)
                                            : filtered * ticks;
            filtered = input + (filtered - input) * retained;
            return std::numbers::pi_v<float> * speed * sum;
        };
        const float yawStep = turn(yaw == 0 && pitch == 0 ? automatic : yaw, treasureTurn[0]);
        const float pitchStep = turn(pitch, treasureTurn[1]);
        const float q[4]{std::sin(pitchStep * 0.5f), 0, 0, std::cos(pitchStep * 0.5f)};
        const world::Vec3 position = pose.point({0, 0, 0});
        pose = quatMat(q, {}) * world::RotateY(yawStep) * copy->world;
        for (int i = 0; i < 3; ++i) pose.at(i, 3) = position[size_t(i)];
        w().SetTransform(*copy, pose);
        return;
    }

    const bool lifting = tPhase == TPhase::Lift;
    world::Mat4 target = treasureLiftStart;
    if (lifting && !world::Hud3D_PartWorld(kTreasureHud, kTreasureAnchor, &target)) return;
    const float duration = app.GameTuning().Float("Mechanic.Hideout.Treasure.TransTime", 0.7f);
    treasureLiftTime += dt;
    const float k = duration > 0 ? ease(treasureLiftTime / duration) : 1;
    world::Mat4 pose = treasureBlend(treasureLiftFrom, target, k);
    const float zoom = lifting ? std::lerp(treasureLiftScale, scale, k) : std::lerp(scale, treasureLiftScale, k);
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) pose.at(i, j) *= zoom;
    w().SetTransform(*copy, pose);
    if (k < 1) return;

    if (lifting) {
        tPhase = TPhase::Inspect;
        const std::map<uint32_t, int> bind{{ape::HashName("This"), treasureCopy}};
        treasureSparkles = level.Directors().Start("Treasure_Transition_Idle", {}, nullptr, &bind, nullptr, ape::Director_OwnEffectsFlag);
        return;
    }

    const Treasure& selected = treasures[size_t(treasure)];
    if (world::Entity* shelf = w().Get(selected.entity)) w().SetVisible(*shelf, true, true);
    w().Remove(treasureCopy);
    treasureCopy = -1;
    tPhase = TPhase::Close;
    ape::Hud_Show("RightButtonPrimary", "$HIDEOUT_BUTTON_SELECT", 0);
    if (treasureNext >= 0) selectTreasure(treasureNext);
    app.Trace("hideout: restore treasure %s", selected.spawner.c_str());
}

void Hideout::Impl::updateTreasure(float dt, uint32_t pressed) {
    if (tPhase == TPhase::Moving) {
        tTime += dt;
        const float k = ease(tTime / tDur);
        float q[4];
        for (int c = 0; c < 4; ++c) q[c] = camRotFrom[c] + (camRotTo[c] - camRotFrom[c]) * k;
        const float n = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
        for (float& c : q) c /= n > 0 ? n : 1;
        world::Vec3 p;
        for (int c = 0; c < 3; ++c) p[size_t(c)] = camPosFrom[size_t(c)] + (camPosTo[size_t(c)] - camPosFrom[size_t(c)]) * k;
        w().SetCamera(quatMat(q, p), roomFov);
        if (tTime >= tDur) {
            tPhase = tAfter;
            if (tPhase == TPhase::Room) {
                treasure = -1;
                backToView();
                return;
            }
        }
    } else if (tPhase != TPhase::Room) {
        w().SetCamera(quatMat(camRotTo, camPosTo), roomFov);   // (held there: the hideout's clips do not move it)
    }
    arrowTime = std::min(1.0f, arrowTime + 4.0f * dt);
    treasureArrow(tPhase == TPhase::Close || (tPhase == TPhase::Moving && tAfter == TPhase::Close && arrowTime < 1));
    if (tPhase == TPhase::Lift || tPhase == TPhase::Inspect || tPhase == TPhase::Lower) {
        updateTreasureInspection(dt, pressed);
        return;
    }
    if (tPhase != TPhase::Close) return;
    if (pressed & ape::Pad_Circle) {
        // back: the room's camera over CameraTransTime, the arrow hidden, the view's ticker and L1 / R1
        treasureCamera(-1, app.GameTuning().Float("Mechanic.Hideout.Treasure.CameraTransTime", 1.0f));
        tAfter = TPhase::Room;
        treasureArrow(false);
        ticker(viewTicker(views[size_t(view)].key));
        return;
    }
    if (pressed & ape::Pad_Cross) {
        inspectTreasure();
        return;
    }
    const int next = treasureStep(pressed);
    if (next >= 0 && next != treasure) selectTreasure(next);
}

// ---- the arcade
// FUN_003c0ce8 and FUN_003c7950 send ArcadeASelectIntro and ArcadeASelectOutro to the hideout director.
// FUN_003b9ed8 resolves STATIC_IndicatorArcade for its ArcadeSelectIndicator object.
void Hideout::Impl::openArcade() {
    // (RPCS3: Cross on the broken cabinet: the camera to it, the arcade arrow over it, Back / Orbit; Cross there does
    // nothing while it is broken)
    mode = Mode::Arcade;
    time = 0;
    state("ArcadeASelectIntro");
    world::Mat4 at;
    world::Vec3 pivot{0, 0, 0};
    if (w().PointWorld("STATIC_IndicatorArcade", &at)) pivot = {at.at(0, 3), at.at(1, 3), at.at(2, 3)};
    placeArcadeIndicator("STATIC_IndicatorArcade", true);
    orbitStart(pivot);
    closeupPrompts();
}

void Hideout::Impl::updateArcade(uint32_t pressed) {
    if (pressed & ape::Pad_Circle) {
        state("ArcadeASelectOutro");
        backToView();
    }
}

// ---- the arcade view's table tennis table
// FUN_003c0ce8 (the arcade view): right moves to the table when the mechanic's flag bit 24 (FUN_003b9ed8: Sly and
// Bentley here, the van not TimeMachineWest: pingPongAvailable) is set, left back to the cabinet, each with Arcade_Select
// and the ticker ("$HIDEOUT_PINGPONG" / the cabinet's line); Cross at the table: PingPongSelectIntro, then the prompt
// (FUN_003c6ea8). The arrow (ArcadeSelectIndicator) slides between the places over 0.25 s, the identity rotation.
void Hideout::Impl::placeArcadeIndicator(const char* point, bool instant) {
    world::Mat4 at;
    if (!w().PointWorld(point, &at)) return;
    world::Entity* e = director ? w().Get(director->Object("ArcadeSelectIndicator")) : nullptr;
    arcadeFrom = arcadePlaced && e ? world::Vec3{e->base.at(0, 3), e->base.at(1, 3), e->base.at(2, 3)} : world::Vec3{at.at(0, 3), at.at(1, 3), at.at(2, 3)};
    arcadeTo = {at.at(0, 3), at.at(1, 3), at.at(2, 3)};
    if (instant) arcadeFrom = arcadeTo;
    arcadeTime = 0;
    arcadePlaced = true;
}

void Hideout::Impl::updateArcadeIndicator(float dt) {
    if (!director || !arcadePlaced || views.empty() || views[size_t(view)].key != kViewArcade) return;
    world::Entity* e = w().Get(director->Object("ArcadeSelectIndicator"));
    if (!e) return;
    const float f = std::min(1.0f, arcadeTime * 4.0f);
    const float k = (std::cos(std::numbers::pi_v<float> - f * std::numbers::pi_v<float>) + 1.0f) * 0.5f;
    world::Mat4 m = e->base;
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) m.at(r, c) = r == c ? 1.0f : 0.0f;   // (FUN_003c0ce8: DAT_01164bd0's identity)
    for (int r = 0; r < 3; ++r) m.at(r, 3) = arcadeFrom[size_t(r)] + (arcadeTo[size_t(r)] - arcadeFrom[size_t(r)]) * k;
    w().SetTransform(*e, m);
    arcadeTime += dt;
}

void Hideout::Impl::updateArcadeView(uint32_t pressed) {
    if (arcadePlace == 0 && (pressed & ape::Pad_Right) && pingPongAvailable(vanVehicle())) {
        arcadePlace = 2;
        placeArcadeIndicator("STATIC_IndicatorPong", false);
        level.Directors().Start("Arcade_Select", {}, nullptr, nullptr, nullptr, ape::Director_OneShotFlag);
        ticker(strKey("$HIDEOUT_PINGPONG"));
    } else if (arcadePlace == 2 && (pressed & ape::Pad_Left)) {
        arcadePlace = 0;
        placeArcadeIndicator("STATIC_IndicatorArcade", false);
        level.Directors().Start("Arcade_Select", {}, nullptr, nullptr, nullptr, ape::Director_OneShotFlag);
        ticker(viewTicker(kViewArcade));
    } else if (pressed & ape::Pad_Cross) {
        if (arcadePlace == 0) {
            openArcade();
            return;
        }
        // the table: the camera over Sly's shoulder (Camera_ArcadeToPingPong), the corner prompts away
        mode = Mode::PongIntro;
        time = 0;
        state("PingPongSelectIntro");
        markers();
        for (const char* h : {"Ticker", "LeftButton", "RightButtonPrimary", "RightButtonSecondary", "RightButton"}) ape::Hud_Hide(h);
    }
}

void Hideout::Impl::showPongPrompt() {
    // FUN_003c6ea8 state 0: "$HIDEOUT_PROMPT_PINGPONG", Triangle for two players only with a second pad (FUN_0045b840;
    // here: a second player's seat taken, the co-op's or one opened for the table)
    const bool two = pads[1] != nullptr;
    if (pongPromptShown && two == pongPromptTwo) return;
    pongPromptShown = true, pongPromptTwo = two;
    const std::string text = strKey("$HIDEOUT_PROMPT_PINGPONG");
    std::string buttons = "$BUTTON_X " + strKey("$HIDEOUT_PROMPT_PINGPONG_1P");
    if (two) buttons += " $BUTTON_TRIANGLE " + strKey("$HIDEOUT_PROMPT_PINGPONG_2P");
    buttons += " $BUTTON_CIRCLE " + strKey("$STR_NO");
    if (gui::Widget* b = gui::Gui_Find("Common.3DElements.Prompt.Button.Text.Msg")) b->SetString(buttons);
    ape::Hud_Show("Prompt", text, 0);
    if (gui::Widget* d = gui::Gui_Find("Common.3DElements.Prompt.Desc.Text.Msg")) d->SetString(text);
}

static const Character* gangMember(const std::vector<Character>& chars, GangRole role) {
    for (const Character& ch : chars)
        if (ch.role == role) return &ch;
    return nullptr;
}

void Hideout::Impl::startPong(bool two) {
    // FUN_003c6ea8: the prompt's Accept; the game with Sly's and Bentley's entities; one player: the director's Sly and
    // Bentley objects bound to them; PingPongInGame
    ape::Hud_LifetimeEvent("Prompt", "Accept");
    ape::Hud_Hide("Prompt");
    pongPromptShown = false;
    const Character* sly = gangMember(chars, GangRole::Sly);
    const Character* bentley = gangMember(chars, GangRole::Bentley);
    if (!pong) pong = std::make_unique<PingPong>(app, level);
    if (!sly || !bentley || !pong->Start(sly->entity, bentley->entity, two, director)) {
        app.Trace("hideout: table tennis not started");
        pongBack();
        return;
    }
    if (director && !two) {
        director->objects[ape::HashName("Sly")] = sly->entity;
        director->objects[ape::HashName("Bentley")] = bentley->entity;
    }
    state("PingPongInGame");
    pongTwo = two;
    mode = Mode::Pong;
    time = 0;
}

void Hideout::Impl::quitPong() {
    // FUN_003c6ea8 state 1, Circle: vf54, PingPongOutGame, back to the arcade view at the table; the cabinet's ticker;
    // the gang's Hideout_Arcade_Idle at their arcade places (FUN_003bb8ac)
    if (pong) pong->Stop();
    state("PingPongOutGame");
    pongTwo = false;
    pongBack();
    ticker(viewTicker(kViewArcade));
    placeGang(0, kViewArcade, true);
}

void Hideout::Impl::pongBack() {
    // PingPongSelectOutro: the camera back; L1 / R1 again; the arrow stays over the table
    state("PingPongSelectOutro");
    ape::Hud_Hide("Prompt");
    pongPromptShown = false;
    arcadePlace = 2;
    mode = Mode::PongOutro;
    time = 0;
    prompts();
}

// ---------------------------------------------------------------- the hideout
Hideout::Hideout(GameApp& app, LevelSession& level, const ape::XmbNode& params, const ape::XmbNode& mechanic)
    : m(std::make_unique<Impl>(app, level)) {
    m->params = params, m->mechanic = mechanic;
    ape::DirectorRuntime& d = level.Directors();
    const std::string lifetime = attr(mechanic, kLifetime);
    m->director = d.Find(lifetime);
    if (!m->director) m->director = d.Start(lifetime);
    if (m->director) {
        m->director->objects[ape::HashName("Camera")] = 0;   // (the app camera, as StartLevel's)
        m->director->ChangeState("start");
    } else {
        app.Trace("hideout: no director %s", lifetime.c_str());
    }
    m->load();
    m->state(attr(mechanic, kIntro));
    if (!m->views.empty()) m->state(m->views[0].enter);
    if (const std::string header = attr(params, kHeadline); !header.empty())
        ape::Hud_Show(header, attr(params, "headlineString"));
    m->prompts();
    app.Trace("hideout: %zu characters, %zu views, hub %s", m->chars.size(), m->views.size(), attr(params, kDestLevel).c_str());
}

Hideout::~Hideout() = default;

bool Hideout::InMenu() const { return m->mode != Mode::Select && m->mode != Mode::Intro; }

void Hideout::SetStick(float rx, float ry) { m->stickX = rx, m->stickY = ry; }

// ---------------------------------------------------------------- the local split screen's character select
void Hideout::Impl::updatePickers() {
    const int n = int(chars.size());
    for (int i = 1; i < cane::coop::kMaxPlayers; ++i) {
        Picker& p = pickers[i];
        const ape::PadState* pad = i < coop::Players() ? coop::Pad(i) : nullptr;
        if (!pad || n == 0 || focus < 0) {
            p.prev = ~0u;
            if (i >= coop::Players()) p = Picker{};
            continue;
        }
        if (p.focus < 0 || p.focus >= n) {
            // (their character from before, else where player 1 is)
            p.focus = std::max(0, focus);
            for (int c = 0; c < n; ++c)
                if (chars[size_t(c)].selectable && chars[size_t(c)].actor == coop::CharacterOf(i)) p.focus = c;
        }
        const uint32_t held = MenuButtons(*pad);
        const uint32_t pressed = p.prev == ~0u ? 0u : held & ~p.prev;
        p.prev = held;
        if (!p.picked && (pressed & (ape::Pad_Left | ape::Pad_Right))) {
            p.focus = nextPick(p.focus, (pressed & ape::Pad_Right) ? 1 : -1);
            app.PlaySound("CharSelect");
        } else if (!p.picked && (pressed & ape::Pad_Cross)) {
            p.picked = true;
            coop::SetCharacterOf(i, chars[size_t(p.focus)].actor);
            app.PlaySound("CharSelect");
            app.Trace("hideout: player %d picks %s", i + 1, chars[size_t(p.focus)].actor.c_str());
        } else if (p.picked && (pressed & ape::Pad_Circle)) {
            p.picked = false;
            app.Trace("hideout: player %d unpicks", i + 1);
        }
    }
}

bool Hideout::Impl::everyonePicked() const {
    for (int i = 1; i < coop::Players(); ++i)
        if (coop::Seated(i) && !pickers[i].picked) return false;
    return true;
}

void Hideout::DrawPlayers(int width, int height, float sx, float sy) {
    Impl& h = *m;
    if (!coop::On() || h.chars.empty() || h.mode != Mode::Select || h.views.empty() || h.views[size_t(h.view)].key != kViewChar) return;
    const world::CameraRig& cam = h.w().Camera();
    const float aspect = float(width) / float(std::max(1, height));
    // (the markers per character: side by side over its indicator node)
    std::vector<std::vector<int>> at(h.chars.size());
    if (h.focus >= 0) at[size_t(h.focus)].push_back(0);
    for (int i = 1; i < coop::Players(); ++i)
        if (coop::Seated(i) && h.pickers[i].focus >= 0 && h.pickers[i].focus < int(h.chars.size())) at[size_t(h.pickers[i].focus)].push_back(i);
    for (size_t c = 0; c < h.chars.size(); ++c) {
        if (at[c].empty()) continue;
        world::Mat4 node;
        if (!h.w().PointWorld(h.chars[c].indicator, &node)) continue;
        // (a little above the node: the job icon / the pick arrow sit on it)
        const float p[3]{node.at(0, 3), node.at(1, 3) + 0.3f, node.at(2, 3)};
        float x = 0, y = 0;
        if (!coop::ProjectToCanvas(cam.world.m.data(), cam.fov, aspect, sx, sy, p, &x, &y)) continue;
        y = std::max(y, 360.0f - 360.0f * sy + 190.0f);   // (below the ticker)
        const float size = 30.0f, gap = size * 1.25f;
        float x0 = x - gap * float(at[c].size() - 1) * 0.5f;
        for (int seat : at[c]) {
            const bool picked = seat == 0 ? h.readyP1 : h.pickers[seat].picked;
            coop::DrawCursor(seat, x0, y, size, picked, h.time);
            x0 += gap;
        }
    }
    // (who still picks)
    std::string waiting;
    for (int i = 1; i < coop::Players(); ++i)
        if (coop::Seated(i) && !h.pickers[i].picked) waiting += (waiting.empty() ? "" : ", ") + std::to_string(i + 1);
    if (h.readyP1 && !waiting.empty()) coop::DrawBanner("Waiting for player" + std::string(waiting.size() > 1 ? "s " : " ") + waiting + " to pick", height, sy);
    else if (!waiting.empty()) coop::DrawBanner("Each player: left / right and X to pick a character", height, sy);
}

void Hideout::SetPads(const ape::PadState* player1, const ape::PadState* player2) {
    m->pads[0] = player1, m->pads[1] = player2;
}

bool Hideout::WantsSecondPlayer() const {
    // the table tennis prompt and a two-player game: a second pad (seat 2: docs/COOP.md)
    const Impl& h = *m;
    return h.mode == Mode::PongIntro || h.mode == Mode::PongAsk || (h.mode == Mode::Pong && h.pongTwo);
}

void Hideout::Update(float dt, uint32_t held, uint32_t pressed) {
    Impl& h = *m;
    h.time += dt;
    if (h.costumeRestoreTime > 0) h.restoreCostumePoses(dt);
    switch (h.mode) {
    case Mode::Intro:
        if (h.time > 0.25f) h.mode = Mode::Select;   // (Mechanic h_52265a94="0.25": the input delay)
        h.markers();   // (the director's indicators are spawned by its first frame)
        break;
    case Mode::Select: {
        if (h.changingView) {
            if (h.w().Camera().animDone) h.arriveAtView();
            break;
        }
        const bool charView = !h.views.empty() && h.views[size_t(h.view)].key == kViewChar;
        if (coop::On() && charView) {
            h.updatePickers();
            if (h.readyP1 && h.everyonePicked()) {
                h.readyP1 = false;
                h.choose();
                break;
            }
            if (h.readyP1) pressed &= ~(ape::Pad_Left | ape::Pad_Right | ape::Pad_L1 | ape::Pad_R1 | ape::Pad_Triangle);
        }
        if (pressed & ape::Pad_L1) h.enterView(h.view - 1, -1);
        else if (pressed & ape::Pad_R1) h.enterView(h.view + 1, 1);
        else if (charView && (pressed & (ape::Pad_Left | ape::Pad_Right)) && !h.chars.empty()) {
            h.pick(h.nextPick(h.focus, (pressed & ape::Pad_Right) ? 1 : -1), false);
        } else if (charView && coop::On() && h.readyP1 && (pressed & ape::Pad_Circle)) {
            h.readyP1 = false;   // (player 1 changes their mind while the others pick)
            h.app.Trace("hideout: player 1 not ready");
        } else if (charView && (pressed & ape::Pad_Cross)) {
            // (the local split screen: the job waits until every seated player has picked)
            if (coop::On() && !h.everyonePicked()) {
                h.readyP1 = true;
                h.app.Trace("hideout: player 1 ready, waiting for the others");
            } else {
                h.choose();
            }
        } else if (charView && (pressed & ape::Pad_Triangle)) {
            h.openThiefNet();
        } else if (!h.views.empty() && h.views[size_t(h.view)].key == kViewArcade) {
            h.updateArcadeView(pressed);   // (the cabinet or the table tennis table)
        } else if (!charView && !h.views.empty() && (pressed & ape::Pad_Cross)) {
            const uint32_t key = h.views[size_t(h.view)].key;
            if (key == kViewCostume) {
                for (size_t c = 0; c < h.costumes.size(); ++c)
                    if (h.costumes[c].open) {
                        h.mode = Mode::Costume;
                        h.openCostume(int(c), true);
                        break;
                    }
            } else if (key == kViewLevel) {
                h.openVan();
            } else if (key == kViewTreasure && !h.treasures.empty()) {
                // (the first treasure in the grid's order: FUN_003bc0b8's row-major scan)
                int first = 0;
                for (size_t i = 1; i < h.treasures.size(); ++i)
                    if (std::make_pair(h.treasures[i].row, h.treasures[i].col) < std::make_pair(h.treasures[size_t(first)].row, h.treasures[size_t(first)].col))
                        first = int(i);
                h.mode = Mode::Treasure;
                h.openTreasure(first);
            }
        }
        break;
    }
    case Mode::Costume:
        h.updateCostume(dt, pressed);
        break;
    case Mode::Arcade:
        h.orbitArcade(dt);
        h.updateArcade(pressed);
        break;
    case Mode::Treasure:
        h.updateTreasure(dt, pressed);
        break;
    case Mode::Van:
        h.updateVan(dt);
        break;
    case Mode::Cockpit:
        h.updateVanIndicator(dt, true);
        if (pressed & ape::Pad_Circle) {
            // out of the cockpit: the camera back, the time machine closes into the van
            h.hideCockpit();
            h.animateVan(false);
            h.state(attr(h.van, kVanOutro));
            h.mode = Mode::Van;
            h.vanLeaving = true;
            h.time = 0;
        } else if (pressed & (ape::Pad_Up | ape::Pad_Down | ape::Pad_Left | ape::Pad_Right)) {
            h.vanChoice ^= 1;
            h.state("SwitchVanSelection");
            h.placeVanIndicator();
        } else if (pressed & ape::Pad_Cross) {
            h.state(h.vanChoice == 0 ? "SelectJobSelect" : "SelectEpisodeSelect");
            h.openVanMenu();
        }
        if (h.mode == Mode::Cockpit) h.updateCockpitHeaders();
        break;
    case Mode::Replay:
    case Mode::Travel:
        h.updateVanMenu(pressed);
        break;
    case Mode::Ask:
        if (h.time < 0.25f) break;
        if (pressed & ape::Pad_Cross) {
            ape::Hud_Hide("Prompt");
            const Character& ch = h.chars[size_t(h.focus)];
            h.leave(flow::LevelPath(attr(h.params, kDestLevel)), {}, ch.actor);
        } else if (pressed & ape::Pad_Circle) {
            ape::Hud_Hide("Prompt");
            h.mode = Mode::Select;
            h.prompts();
            h.pick(h.focus, true);
        }
        break;
    case Mode::Outro:
        // CharSelectOutro starts the authored door camera before the level wipe.
        if (h.w().Camera().animDone) {
            h.mode = Mode::Intro;   // (once)
            h.time = -1e9f;
            h.app.RequestLoadingScreen();
            if (!h.pendingJob.empty()) h.app.RequestLevel(h.pendingLevel, h.pendingJob);
            else if (h.travel) h.app.RequestLevel(h.pendingLevel, {});   // (another episode's hideout)
            else h.app.RequestFreeRoam(h.pendingLevel, h.pendingActor);
        }
        break;
    case Mode::ThiefNet:
        h.updateThiefNet(dt, held, pressed);
        break;
    case Mode::PongIntro:
        if (h.w().Camera().animDone) {
            h.mode = Mode::PongAsk;
            h.time = 0;
        }
        break;
    case Mode::PongAsk:
        h.showPongPrompt();
        if (pressed & ape::Pad_Cross) {
            h.startPong(false);
        } else if ((pressed & ape::Pad_Triangle) && h.pads[1]) {
            h.startPong(true);
        } else if (pressed & ape::Pad_Circle) {
            ape::Hud_LifetimeEvent("Prompt", "Cancel");
            h.pongBack();
            h.ticker(h.strKey("$HIDEOUT_PINGPONG"));
        }
        break;
    case Mode::Pong: {
        const ape::PadState* pads[2] = {h.pads[0], h.pads[1]};
        if (h.pong) h.pong->Update(dt, pads);
        if (pressed & ape::Pad_Circle) h.quitPong();
        break;
    }
    case Mode::PongOutro:
        if (h.w().Camera().animDone) {
            h.mode = Mode::Select;
            h.markers();
        }
        break;
    }
    h.updateArcadeIndicator(dt);
    h.level.Update(dt);
}

}  // namespace cane::sly4
