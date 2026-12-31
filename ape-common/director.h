#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "xmbl.h"

namespace ape {

struct Rng;
class DirectorRuntime;

struct DirectorVars {
    std::map<uint32_t, int32_t> ints;
    std::map<uint32_t, float> floats;
    std::map<uint32_t, std::array<float, 16>> matrices; // Column-major, as in agl::Mat4.
    // <string> variables and the names behind <Hash> ones a caller passed (QueueCutscene's <string Name Value> /
    // <Hash Name Value>: Common_Collect_Item's Msg, PlyAnim, CamAnim); the int keeps the hash
    std::map<uint32_t, std::string> strings;
};

// A named instance of an XMB script with timed, frame and named event blocks.
class Director {
public:
    Director(const Director&) = delete;
    Director& operator=(const Director&) = delete;

    std::string name;
    XmbNode def;
    std::string state;
    float time = 0;
    float endTime = 0; // The final timed event, extended by actions that wait.
    DirectorVars vars;
    std::map<uint32_t, int> objects; // Object name hash to world entity ID, or -1 if unbound.
    // SetObject Part="STATIC_SlyBicomDBBttm" object="This" target="bottom": the object is that part of the entity (the
    // part's name by the object's hash; SetVisible on it shows / hides that part)
    std::map<uint32_t, std::string> objectParts;
    Director* caller = nullptr;    // Receives OnCallScriptEnd when the callee finishes.
    bool ended = false;            // Retired after the update.
    bool oneShot = false;           // Ends once Finished().
    uint8_t ownSpawns = 0;          // 0 none, 1 SpawnObject, 2 SpawnObject and SpawnEntity.
    // Owned spawns are queued for release when their script ends.
    std::vector<int> spawned;
    // Tracks the previous effect in a slot so the host can release it on replacement.
    std::map<uint32_t, int> slotSpawns;
    void ChangeState(const std::string& s);
    void Update(float dt);
    bool Event(const std::string& eventName);   // runs the state's <Event Name>; false if the state has none
    void RunActions(const XmbNode& block);     // runs the children of a conditional action
    int Object(const std::string& objectName) const;   // the bound entity id, -1 if none
    void ExtendTo(float t) { endTime = std::max(endTime, t); }
    // an action's own length: the running sequence waits that long (an animation with "wait"), else the TimeEvent's
    void WaitFor(float t);
    // the running sequence waits until done() is true (an action that blocks for something of unknown length: a
    // called script, a fade); outside a sequence the call has no effect
    void WaitUntil(std::function<bool()> done);
    bool SequencesRunning() const { return !m_sequences.empty(); }
    // (Sly 4's FUN_0042be98(name, on, 1) / FUN_0042c00c: a named sequence's scope paused / resumed, or ended and let go;
    // the QTE minigame holds its in-game sequence (MadameMurrayInGameSeq) while its IGCs play). False: none of that name
    bool PauseSequence(const std::string& sequence, bool paused);
    bool EndSequence(const std::string& sequence);
    // (Sly 4's IGC scopes, FUN_0042c328) the running sequence's scope takes the entity: a StartSequence pushes a scope
    // (FUN_0042bae0), the actions up to its EndSequence queue their tasks in it, and when its last task (EndSequence
    // AutoDelete, default 1: FUN_0042ea30) has run, the scope lets its entities go (FUN_0042b720 -> FUN_0042aee8):
    // kill (h_1bc5155f's h_639a3fe5, entry bit 31) -> vf28(1), the entity leaves the level. takeOver (h_5d4879b3):
    // an entity another scope holds moves to this one. Outside a sequence (the root scope) it is never let go.
    // hold: FUN_0042c328 calls the entity's vf 0xb0(1) (its +0xac bit 1, DirectorRuntime::Held) when param_5 or the
    // entity's +200 bit 0x100 is set; the release (FUN_0042aee8) puts the bit saved in entry bit 30 back. RPCS3 traced
    // it from <SetEntity Name="Player01_Controllable" h_5d4879b3="1"/>; that h_5d4879b3 (FUN_000a48f0 +0x22) is
    // param_5 rather than the entity bit is not verified
    void ScopeAdd(int entity, bool kill, bool takeOver, bool hold = false);
    bool Finished() const;                 // every TimeEvent ran and the state's time is over

private:
    friend class DirectorRuntime;
    explicit Director(DirectorRuntime& runtime) : m_runtime(runtime) {}

    DirectorRuntime& m_runtime;
    bool m_releaseEffectsOnEnd = false;
    // false: stop the block (a state change, the end)
    bool runAction(const XmbNode& a);
    // StartSequence Name .. EndSequence: the actions in between run one after another (SeqPlaySound waits for its
    // sound, Wait time for its time); SyncSequence <Seq Name>: the rest of the block waits for those sequences
    struct Sequence {
        std::string name;
        std::vector<XmbNode> actions;
        size_t next = 0;
        float wait = 0;
        uint32_t sound = 0;
        float soundTime = 0;
        std::vector<std::string> waitFor;
        std::function<bool()> until;
        uint64_t scope = 0;       // its scope (FUN_0042bae0); 0: none
        bool autoDelete = true;   // its EndSequence's AutoDelete (FUN_0009ca98, default 1)
        bool paused = false;      // (PauseSequence: its actions and waits hold)
    };
    void endSequence(Sequence& q);   // the scope's entities let go (an AutoDelete sequence that ended or was dropped)
    void dropSequences();
    std::vector<Sequence> m_sequences;
    void runSequences(float dt);
    bool sequenceRunning(const std::string& name) const;
    std::vector<std::pair<float, XmbNode>> m_timeEvents;
    std::vector<XmbNode> m_always;   // the state's AlwaysEvent blocks (run every frame)
    size_t m_nextTimeEvent = 0;
    bool m_loop = false;
    // the state's hold="1" (FUN_004b6a38 reads it at state +0x31; FUN_004bc848: the clock stops at the state's length
    // and the state never completes, so a called script in it runs until StopChildScript or its caller ends)
    bool m_hold = false;
    bool m_changed = false;
    bool m_deferStateUpdate = false;
    int m_runningSeq = -1;                 // (the sequence whose action runs now)
    bool m_inSequences = false;            // (runSequences is running)
};
enum : unsigned {
    Director_OneShotFlag = 1,
    Director_OwnEffectsFlag = 2,
    Director_DeferStateUpdateFlag = 4,
    Director_ReleaseEffectsOnEndFlag = 8,
};

using BroadcastFn = std::function<void(const std::string& group, const std::string& event, const XmbNode& action, int sender)>;
using MessageBoxFn = std::function<void(const std::string& msg, const std::string& continueMsg)>;
using NotifyFlagFn = std::function<bool(const std::string& flag, int set)>; // -1 queries, 0 or 1 stores
using ActionFn = std::function<bool(Director&, const XmbNode&)>;

struct DirectorHooks {
    BroadcastFn broadcast;
    // (Sly 4) the whole BroadcastEvent action with its director (the original's FUN_0006eb50 resolves Sender with THIS
    // as the default, the data by dataType): when set, called instead of broadcast
    std::function<void(Director&, const XmbNode&)> broadcastAction;
    MessageBoxFn messageBox;
    NotifyFlagFn notify;
    ActionFn action;
    // Return a handle after dispatching SeqPlaySound. Zero skips the wait.
    // Sound callbacks observe playback and leave script state unchanged.
    std::function<uint32_t(const Director&, const XmbNode&)> sequenceSound;
    std::function<bool(uint32_t)> soundPlaying;
    std::function<void(int)> release;
    // (Sly 4) a StartSequence is an IGC scope of the task manager (FUN_0042bae0), not a part of its director's state: a
    // state change leaves the running sequences alone (DanceMiniGameLifetime's MadameMurrayInGameSeq runs on through
    // the minigame's OnStartMusic / buttonSuccess / mood states; PoisonPlantUpdateLogic's PlayCollectSeed1 through
    // childComplete2). Off: a state change drops them (the Hackpack)
    bool sequencesOutliveStates = false;
    // (optional) an owned spawn queued for release when its script ends, before the release delay runs out (Sly 4: its
    // emission stops)
    std::function<void(int)> releasing;
    // a scope's kill-flagged entity at its end (ScopeAdd); unset: release
    std::function<void(int)> scopeKill;
};

class DirectorRuntime {
public:
    // The random stream is shared with other systems and outlives the runtime.
    explicit DirectorRuntime(Rng& rng, DirectorHooks hooks = {}) : m_rng(rng), m_hooks(std::move(hooks)) {}
    DirectorRuntime(const DirectorRuntime&) = delete;
    DirectorRuntime& operator=(const DirectorRuntime&) = delete;

    // The caller keeps the XMBL document alive until Clear() or destruction.
    void Load(const XmbNode& scripts);
    void Clear();
    Director* Find(const std::string& name) const;
    XmbNode Def(const std::string& name) const;
    // ints: <int> variables set before its first state runs (a trigger's lifetime: playerIndex, FUN_0021fb38)
    Director* Start(const std::string& name, const std::string& state = {}, const Director* bind = nullptr,
                    const std::map<uint32_t, int>* params = nullptr, Director* caller = nullptr, unsigned flags = 0,
                    const std::map<uint32_t, int>* ints = nullptr,
                    const std::map<uint32_t, std::string>* strings = nullptr);
    void Update(float dt);
    std::vector<Director*> All() const;
    void Counts(size_t* main, size_t* started, size_t* releasing = nullptr) const;
    void SetReleaseDelay(float seconds);
    void ReleaseLater(int entity, float delay = -1.0f);
    // (Sly 4) a sequence's scope holds the entity (ScopeAdd hold): retail's entity +0xac bit 1 (FUN_0074b620), set by
    // vf 0xb0(1) from FUN_0042c328 and put back by the scope's release FUN_0042aee8. FUN_00125a80 refuses damage then
    bool Held(int entity) const;
    DirectorHooks& Hooks() { return m_hooks; }
    const std::map<std::string, int>& Unhandled() const { return m_unhandled; }

private:
    friend class Director;
    std::unique_ptr<Director> makeInstance(const std::string& name, const XmbNode& def);

    Rng& m_rng;
    DirectorHooks m_hooks;
    std::map<std::string, std::unique_ptr<Director>> m_directors;
    std::map<uint32_t, Director*> m_directorsByHash;
    std::vector<std::unique_ptr<Director>> m_started;
    std::map<std::string, int> m_unhandled;
    // TimeEvents authored with TimeMin / TimeMax instead of time: the time drawn when the definition was built
    // (key: director name hash, event node offset)
    std::map<std::pair<uint32_t, uint32_t>, float> m_randomTimes;
    float m_releaseDelay = 3.0f;
    std::vector<std::pair<int, float>> m_releasing;
    // the scopes' entities (DAT_00f65858: owner scope, entity, flags)
    struct ScopeEntry {
        uint64_t scope = 0;
        int entity = -1;
        bool kill = false;
        bool hold = false;   // vf 0xb0(1) when added (FUN_0042c328 param_5)
    };
    std::vector<ScopeEntry> m_scoped;
    uint64_t m_nextScope = 1;
    void releaseScope(uint64_t scope);
    // StopChildScript (FUN_004c9548): the caller's called scripts named child (all of them with StopAllChildren) are
    // destroyed now (FUN_004c8f00: their own children first, their objects let go), without OnCallScriptEnd
    void stopChildren(const Director& caller, uint32_t childHash, bool all);
    void destroy(Director& d);
};

} // namespace ape
