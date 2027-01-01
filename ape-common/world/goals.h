#pragma once
// A job's goals (the Sanzaru games' Goals.xmb: a list of <GoalSet>s, each a tree of goal sets, scores, waits and
// scripts; the original parses them in FUN_00322d88 of Sly 4). The top-level sets run one after another; a set
// completes when its children do (Op ALL / OR / SEQUENTIAL), a NOR child fails it. The host runs the scripts, turns
// spawners and triggers on and off and reports the game's events (a trigger entered, an entity destroyed, an alert,
// a button); see notes/PROGRESS.md for the rules recovered so far.
#include <cstdint>
#include <functional>
#include <list>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "../xmbl.h"

namespace world {

struct GoalHost {
    // a script of the goal (Type: when it runs); a cutscene keeps the next goal waiting until running() is false
    std::function<void*(const std::string& script, bool cutscene)> startScript;
    std::function<bool(void* script)> running;
    // a goal's LifetimeScript ends with the goal (completed, failed or replaced)
    std::function<void(void* script)> stopScript;
    // <Spawner> / <SpawnerGroup> / <Trigger> / <teleporter> children of an activated goal (enable = !Disable)
    std::function<void(uint32_t kind, const std::string& name, bool enable, const ape::XmbNode& node)> enable;
    // a top-level goal became active: its checkpoint (the spawn point), the associated player and level
    std::function<void(const ape::XmbNode& goal)> activated;
    // a NOR condition happened: msgFail, CutsceneFail of that set
    std::function<void(const ape::XmbNode& failSet)> failed;
    std::function<void(const std::string& line)> trace;
    // a goal element the host plays itself (Goals::ClaimElement: Sly 4's fishing minigame, h_bf16dc69): start = true
    // once its goal is active and the activation cutscene is over, false when the goal ends (completed, failed,
    // replaced); the host reports the end of play with ElementDone(handle)
    std::function<void(void* handle, const ape::XmbNode& element, bool start)> element;
};

class Goals {
public:
    Goals();
    ~Goals();
    Goals(const Goals&) = delete;
    Goals& operator=(const Goals&) = delete;
    void SetHost(GoalHost host) { m_host = std::move(host); }
    // the document's root (its children are the <GoalSet>s). The document outlives the goals.
    void Load(const ape::XmbNode& root);
    // (before Load) a goal element kind the host plays (GoalHost::element); its node is met once ElementDone. A claimed
    // kind may also stand at the top level as a goal of its own (Sly 4's QTE goal): its set runs the node's scripts and
    // entries and holds the element.
    void ClaimElement(uint32_t nameHash) { m_claimed.push_back(nameHash); }
    void ElementDone(void* handle);
    // the element failed: its goal fails (GoalHost::failed with the element's set: its msgFail) and starts again
    void ElementFailed(void* handle);
    void Clear();
    // activate the first goal, or the named top-level goal; the goals before it are treated as done (their
    // "reset complete" scripts run so the level is in the state that goal expects)
    bool Start(const std::string& goal = {});
    struct ReloadState {
        struct NodeState {
            bool active = false, done = false;
            int count = 0;
            float elapsed = 0;
            size_t step = 0;
            std::vector<bool> photographed;
            std::vector<std::pair<uint32_t, size_t>> playedScripts;
            std::vector<NodeState> children;
        };
        bool started = false;
        int current = -1;
        std::vector<NodeState> top;
        bool tickerPending = false;
    };
    // Preserve goal and script state when the scene and its director handles are torn down.
    ReloadState CaptureForReload() const;
    void ResumeAfterCutsceneSkip(const ReloadState& state);
    void Update(float dt);
    // a game event: scoreType ("triggerEnter", "destroy", "alert", "collect", "custom" ...), the entity's name and
    // its definition (a <Type Name> matches the definition)
    void Event(const std::string& scoreType, const std::string& entity, const std::string& type, int amount = 1);
    // a <h_21c65c77 Button="Jump"> goal: the player used that ability
    void Button(const std::string& name);
    // the debug menu's Complete Objective (Sly 4: game/debug.h): the active top-level goal completes as if played (its
    // completion scripts run, the next goal activates); false when none is active or a cutscene still holds the next
    bool CompleteCurrent();

    // the entities the active goal's open scores wait for (scoreType -> entity names; "type:<Def>" for a score on
    // definitions, "" on anything; ("button", ability) for an ability goal): developers' autoplay, markers
    std::vector<std::pair<std::string, std::string>> Wanted() const;
    // the active goal's photo targets not photographed yet (Sly 4's <h_1a2767de><Entity .../>: name, angle, DistMin,
    // DistMax, the target offset h_4a4d4d4d, TargetPart ...): the binocucom's (game/photo.h); a photo is Event("photo", name)
    std::vector<ape::XmbNode> PhotoTargets() const;
    // (Sly 4's radar component, FUN_0029ecd4 -> the goal's vf3c, e.g. FUN_0032c700) the active goal's waypoints: the
    // entities of its open scores (not the NOR / fail conditions) authored with ShowMarker="1", not reached yet
    std::vector<std::string> Waypoints() const;
    // the same waypoints with their <Entity> element (its marker offset h_4a4d4d4d, ShowMarker ...) and the score's
    // type ("photo": the radar's binoPhoto marker), for the goal markers (FUN_0029dfc0 -> FUN_0029d8b0)
    struct WaypointEntry {
        std::string name, scoreType;
        ape::XmbNode entity;
        // (Sly 4 FUN_0029dfc0's record) the radar's MarkerType entry (+0x24: "entity" for a GoalScore, an active goal
        // and the set's own marker element h_5f3bc8f0; "binoPhoto" a photo goal, "binoRecord" h_2dff7805, "follow"
        // h_11f2cc84), a MarkerDef that replaces it (+0x28) and the marker's offset in the entity's frame (a score
        // entity's h_4a4d4d4d, the marker element's OFFSET)
        std::string kind = "entity", markerDef;
        float offset[3]{0, 0, 0};
        // HideMarker (h_5d28e3fc; FUN_000892d4 / FUN_00332e28 / FUN_00331a78: the element's flags +0xa30 bit 30 ->
        // FUN_0033361c's record +0x78 bit 28 -> FUN_0029dfc0 the waypoint's +0x48 bit 31 -> FUN_0029c240: the marker
        // entity's vf 0x58 (hidden) each frame): the waypoint stays (compass, radar), its marker is not shown
        bool hideMarker = false;
    };
    std::vector<WaypointEntry> WaypointEntries() const;
    // (Sly 4) the active goal's counter (the goal's vf 0x34, read every frame by the HUD pass FUN_002e4040): a set or
    // score with CounterType (FUN_00322d88's record +0x24 -> goal +0x8a4; the HUD of that name) counts done / total;
    // a GoalSet (FUN_00327928) its children with Counted (default 1) complete / all of them, plus CounterOffset (+0x8a8);
    // a GoalScore (FUN_0033f8d0) its score + CounterOffset (completed: its target), total target + CounterOffset (0
    // with h_28d7a4a5="0"); a set without one: its first child that has one. false: none (the photo goal and the other
    // kinds have none: the base's FUN_00769afc)
    struct Counter {
        std::string type;
        int done = 0, total = 0;
    };
    bool ActiveCounter(Counter* out) const;
    // the active goal's running <GoalTimer>: the time left (Sly 4's GoalTimer element FUN_003405a8 shows it)
    bool ActiveTimer(float* left) const;
    // (Sly 4) the objective ticker. A goal node that becomes active with its ticker flag (h_cbba30ad, default 1) and a
    // Text marks its top-level goal's ticker as pending (FUN_00326a58: bit 0x8000000 of the goal's state word,
    // GameApp +0x210e4); the HUD pass (FUN_002e4aac, from FUN_00491730 only while no IGC is queued: +0x128214 == 0)
    // takes it: the goal still active shows its text for Goal.Ticker.DisplayTime, one completed meanwhile shows
    // nothing. TakeTicker is that pass: false when nothing is pending; true with the text to show ("" when the goal is
    // no longer active: the pending mark only goes).
    bool TakeTicker(std::string* text);
    // the text the ticker shows for the active goal (GoalSet vf 0x30, FUN_003280f8: the first active child with the
    // ticker flag and a text, depth first, else the set's own Text)
    std::string TickerText() const;
    // the active goal's ticker pending again (the job-fail retry: the original reloads the level at that goal)
    void RequestTicker() { m_tickerPending = m_current >= 0; }
    int Current() const { return m_current; }   // the active top-level goal, -1 before Start / after the last
    ape::XmbNode Top(size_t i) const;            // a top-level <GoalSet> (its attributes: Name, AssociatedLevel ...)
    std::string CurrentName() const;
    size_t Count() const { return m_top.size(); }
    bool Done() const { return m_started && m_current < 0 && !m_waiting; }
    // the active goal's activation cutscene still runs (its scores wait)
    bool Held() const { return !m_holds.empty(); }

    struct Node;

private:
    void activate(int index, bool fromReset);
    void complete(int index);
    void runScripts(Node& set, uint32_t when, bool cutsceneWaits);
    // (FUN_003250a0) a node's script list in progress: its scripts start in order, a cutscene (or a script that is not
    // over yet) holds the ones after it
    struct ListItem {
        Node* node = nullptr;
        std::string name;
        uint32_t event = 0;
        size_t slot = 0;
        bool cutscene = false, playOnce = false;
        bool goalWaits = false;   // a completed goal's cutscene: the next goal waits for it
        bool hold = false;        // an activation cutscene: the goal's scores wait for it
    };
    struct ScriptList {
        std::vector<ListItem> items;
        size_t next = 0;
        void* running = nullptr;
        bool runningCutscene = false;
    };
    std::list<ScriptList> m_lists;   // (a list: starting a script may add another list)
    void pumpLists();
    bool completeCutscenesPending() const;
    bool pump(ScriptList& list);   // true: the list is over
    void endLifetime();
    void trace(const std::string& line);
    void endElements();

    GoalHost m_host;
    std::vector<std::unique_ptr<Node>> m_top;
    int m_current = -1;
    bool m_started = false;
    bool m_waiting = false;            // a completed goal's cutscene is still running
    std::vector<void*> m_cutscenes;    // (those scripts)
    std::vector<void*> m_holds;        // an activated goal's CutsceneActivate: its scores wait for it
    void* m_lifetime = nullptr;        // the active goal's LifetimeScript
    std::vector<uint32_t> m_claimed;   // the host's goal elements (ClaimElement)
    bool m_tickerPending = false;      // (TakeTicker) for m_current
    void markTicker(const Node& n);
};

}  // namespace world
