#pragma once
// The level's teleporters (gameplay tag Sly_Teleporter) and their Interact component's contextual icon: the character's
// logo with its glow over the hacking console, the skylight ...
//
// The original:
// - FUN_001eba20 (the tag, fields set up by FUN_0043eb68: TeleporterDef, DestControllable, DestObj, DestLevel,
//   DestLevelSpawnPoint, SpawnOnCreate (default 1), NoTeleport, DestControllableCurrentPlayer, AlwaysHideContextual)
//   makes an entity of TeleporterDef at each associated instance, named after it (Paris: Tag_Teleporter_Hacking ->
//   "Teleporter" at Steleporter_Hacking / Steleporter_SkyLight, SpawnOnCreate 0). AlwaysHideContextual is the Interact
//   component's +0x7c bit 19; without SpawnOnCreate the teleporter starts as FUN_001eb814(0) leaves it.
// - FUN_001eb814(teleporter, on) (the goals' <teleporter Name> entries): its object shown / hidden, the Interact
//   component enabled / disabled (vf 0x2c) and FUN_002b81fc: the lifetime script's "Contextual" object shown when on
//   and not AlwaysHideContextual, else hidden.
// - The Interact component (type 0x1b: definition FUN_002b6740 <Interact NoReuse StartAvailable InteractDist ...>,
//   runtime vtable 0xb1cf40) has the state +0x44: 0 available, 1 (0x9f632718), 2 active, 3 disabled; FUN_00266e6c sends
//   the state's name to the entity's lifetime script. Its update FUN_002b70bc sends the current state once at its
//   first update, then goes "available" -> "inRange" while some player's Targeting Interact list holds it (+0x58, set
//   and cleared by the list's enter / leave calls, vf 0x134 / 0x138, from FUN_0026fad4) and back when none does;
//   FUN_002b72dc (used) goes to "active", FUN_002b719c (done) back to "available" or, with NoReuse, "disabled".
// - The use (FUN_001978f0's ground state, FUN_0048fce0's prompt): the player's Targeting Interact channel (FUN_002704c0
//   -> FUN_0026fd90: an Interact entity's point is its OFFSET in the entity's frame, the state under 2), its first
//   entity that passes FUN_002b79f8 (see InteractDef).
// - FUN_002b7ea0 (FUN_0047bff4: on each change of player, for every Interact component) replaces the component's
//   contextual (+0x70) with the new character's (Game.Contextual.<character>, "Contextual_<entity>") at the entity's
//   place, shown when the state is under 2, the component is enabled and not AlwaysHideContextual; binds it as the
//   lifetime's "Contextual" object and sends the lifetime "onContextualCreated" (Teleporter_Lifetime attaches it 1 m
//   above the teleporter).
#include <cstdint>
#include <string>
#include <vector>

#include "../../ape-common/world/world.h"

namespace ape { class XmblDocument; }

namespace cane::sly4 {

class Tuning;

// The Interact component's definition (FUN_002b6740, copied to the runtime component by FUN_002587c0) and its use test
// FUN_002b79f8.
struct InteractDef {
    float offset[3]{0, 0, 0};   // OFFSET (h_3b6c1f30): the interact point in the entity's frame (+0x20)
    float euler[3]{0, 0, 0};    // h_98db3873, radians (+0x30): the interact frame's turn
    float distSq = -1;          // InteractDist (h_d98b80dc) squared (+0x60); <= 0: any distance
    float angle = -1;           // h_7d2b8cf8 x deg2rad x 0.5 (+0x64): the half angle around the frame's z; < 0: any
    float facing = -1;          // h_17a28676 x deg2rad x 0.5 (+0x68): the player's half angle toward it; <= 0: any
    uint32_t moveMask = 2;      // the movement kinds it is used from (+0x78; the character list 0x51609aaa; bit 1:
                                // ground, the table 0xad4084: None, ground, air, climb, crawl ...)
    uint32_t flags = 0;         // the runtime +0x7c: the definition's +0x58 bits 23..30 one up (bit 25: h_efdcc30c)
    std::string text;           // h_6e2ee341 (+0x80): the prompt's text; empty: UI.Interact.UIInteractMsg
    float minTime = 0;          // h_3a20269e (+0x50 -> the runtime +0x74): the use state's least time (FUN_0013f828)
};
InteractDef ParseInteract(const ape::XmbNode& interact);
// the definition's Interact component (<components><component Name> -> its document's <components><Interact Name>)
ape::XmbNode InteractOf(const world::EntityDef& def);
// FUN_0026fd90 (channel 3): the interact point, the entity's matrix applied to OFFSET
world::Vec3 InteractPoint(const InteractDef& def, const world::Mat4& entity);
// FUN_002b79f8 without its state test: the player's centre (vf 0x11c), its forward (the frame's z) and movement kind
bool InteractTest(const InteractDef& def, const world::Mat4& entity, const float centre[3], const float forward[3],
                  int moveKind);

class Teleporters {
public:
    // the Sly_Teleporter tags of the level's gameplay docs (GMTF): their entities spawned
    size_t Load(world::World& w, const std::vector<std::unique_ptr<ape::XmblDocument>>& gameplayDocs);
    void Clear(world::World& w);
    bool Has(const std::string& name) const { return find(name) != nullptr; }
    // FUN_001eb814 (a goal's <teleporter Name> entry)
    void Enable(world::World& w, const std::string& name, bool on);
    // FUN_002b72dc then FUN_002b719c: the player used it (the goal's "active" event); false if it cannot be used
    bool Use(world::World& w, const std::string& name);
    // another entity's Interact component kept here (the safes, game/safe.h): the entity exists already (it is
    // not removed by Clear); its state from the start (FUN_002df198: the episode's safe, 0 available / 3 disabled)
    void AddInteract(world::World& w, const std::string& name, int entity, int state);
    // FUN_002b72dc without the owner's own end: "active" (2) while its owner plays (the safe's dial); false if it cannot
    // be used now (the state 2 or more, disabled)
    bool Begin(world::World& w, const std::string& name);
    // FUN_002b719c: the owner is done -- "disabled" with NoReuse, else "available"; FUN_002b7704: let go -- "available"
    void Done(world::World& w, const std::string& name);
    void Release(world::World& w, const std::string& name);
    // whether the Interact component takes a use now (FUN_002b79f8: state under 2; the component enabled)
    bool Usable(const std::string& name) const;
    // the tag's destination (FUN_001eb478 copies it into the teleporter entity): its use (FUN_001eb8cc, the
    // entity's use call) queues GameApp state 7 with it unless NoTeleport is set; null: NoTeleport, or not a teleporter
    struct Dest {
        std::string level;          // DestLevel (+0x1ec, a level name: "Japan Hideout")
        std::string spawnPoint;     // DestLevelSpawnPoint (+0x1f0): the new level's player spawn point ("" its default)
        std::string controllable;   // DestControllable (+0x1a5): the actor the player becomes ("" as the level has it)
        bool currentPlayer = false; // DestControllableCurrentPlayer (+0x1f9): the current player's actor instead
    };
    const Dest* Destination(const std::string& name) const {
        const Teleporter* t = find(name);
        return t && !t->noTeleport ? &t->dest : nullptr;
    }
    // FUN_002df198: at a level's start with a job running (the episode manager's +0x28) the entity named
    // Steleporter_Hideout (the episode manager's hideout teleporter, +0x44) gets the lifetime event "IsInJob"
    // (0xa772696e): Teleporter_Lifetime hides its contextual and shows the warning icon (STATIC_Warning) over it
    void JobRunning(world::World& w);
    // (the trace) each teleporter: its name, place and destination
    std::vector<std::string> Describe(world::World& w) const;
    // the Interact component's state (+0x44: 0 available, 1 inRange, 2 active, 3 disabled); -1: not a teleporter
    int State(const std::string& name) const {
        const Teleporter* t = find(name);
        return t ? t->state : -1;
    }
    // (FUN_0026fad4's enter / leave calls) the teleporters some player's Interact list holds this frame: before Update
    void ClearListed();
    std::vector<std::string> Names() const {
        std::vector<std::string> n;
        for (const Teleporter& t : m_teleporters) n.push_back(t.name);
        return n;
    }
    void Listed(const std::string& name);
    // FUN_0047bff4 -> FUN_002b7ea0: the controlled character (its Game.Contextual.<character> icon); each frame, acts
    // on a change. Then the components' updates (FUN_002b70bc).
    void Update(world::World& w, const Tuning& tuning, const std::string& character);

private:
    struct Teleporter {
        std::string name;
        int entity = -1;
        int contextual = -1;
        bool enabled = true;       // the Interact component's enable (+0x10)
        bool alwaysHide = false;   // AlwaysHideContextual (+0x7c bit 19)
        bool noReuse = false;      // NoReuse
        bool started = false;      // FUN_002b70bc's first update (+0x7c bit 23)
        bool listed = false;       // in a player's Interact list (+0x58)
        bool noContextual = false; // +0x7c bit 26 (h_10823996): FUN_002b7ea0 makes none
        int state = 0;             // +0x44
        bool owned = true;         // spawned here (Clear removes it); false: AddInteract's
        bool contextualPending = false;   // its lifetime not started yet: the contextual made once it is
        bool noTeleport = false;   // NoTeleport (+0x1f8): FUN_001eb8cc queues nothing
        Dest dest;
    };
    const Teleporter* find(const std::string& name) const;
    Teleporter* find(const std::string& name) { return const_cast<Teleporter*>(std::as_const(*this).find(name)); }
    void setState(world::World& w, Teleporter& t, int state);
    void createContextual(world::World& w, Teleporter& t, const std::string& def);
    std::vector<Teleporter> m_teleporters;
    std::string m_character;
    std::string m_contextualDef;   // the current character's (Game.Contextual.<character>)
};

}  // namespace cane::sly4
