#pragma once
// The characters' attacks: the original's Combat component, ported. Every character's Square / Triangle
// moves are data: the level's <attack> definitions (Entities.xmb; parsed by FUN_00273088 into the runtime attack
// FUN_00271da8) linked into a graph by button, and the character's <Combat> component naming the graph's entries
// (FUN_002745b8: ground primary / secondary / alt, air primary / secondary / alt). The component's update
// (FUN_002794f0, the attack half; its vtable 0xb1c170) walks the graph:
//   0 idle    a press (or a held button on an attack that starts on hold) picks the attack: the current one (a link
//             picked in 4 / 5), an attack the character's code asked for, else the component's entry for the button;
//             its AttackSneak while sneaking; its CombatUp upgrade (FUN_00272660); its PowerCost
//   1 charge  AnimCS then AnimCL while the button is held; after ChargeMax (h_7963d846) it becomes AttackCharge; the
//             release (or ChargeMax reached without a deeper charge) after ChargeMin (h_7963d934) goes to the windup;
//             ChargeCancel drops it when released before ChargeMin
//   2 windup  AnimW for TimeWindup (-1: the clip's length); presses are queued
//   3 active  AnimA for TimeActive (-1: the clip's length; LoopActive: until something ends it, the landing for an
//             air attack); the collider (sphere / capsule / box from ColsizeStart -> ColsizeEnd and ColOffset ->
//             ColOffsetEnd over the active time, ColAngles, at the locator bone) hits each target once (MultiHit:
//             every frame)
//   4 finish  AnimF for FinishMax (h_ccd66bbd; -1: the clip's length); after FinishMin (h_ccd66cab) a queued button (or
//             AutoNext's) goes to the attack's link for it (AttackNextPri / Sec / Alt), else the entry for it
//   5 combo   for TimeCombo a press continues from the attack's links; then idle
// A landing during an air attack ends it into its AttackLand (TimeAuto 0: at once).
#include "xmbl.h"

#include <cfloat>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace cane::sly4 {

constexpr uint16_t kSuperSpringDamage = 1u;
uint16_t ReadDamageTypes(const ape::XmbNode& damage, uint16_t inherited = 0);

// one <attack> (the runtime attack's fields, FUN_00271da8)
struct AttackDef {
    enum Anim { CS, CL, W, A, F, kAnims };   // AnimCS AnimCL AnimW AnimA AnimF (the runtime's +0x28.. indices)
    enum Link { Pri = 0, Sec = 1, Alt = 2, Charge = 6, Land = 7, Sneak = 8, kLinks = 9 };
    enum Shape { Sphere = 0, Capsule = 1, Box = 2 };
    uint32_t name = 0;
    std::string nameStr;
    std::string anim[kAnims];
    std::string layer, layerCancel, script, hitScript, reactType, locator;
    // the phases' times (FUN_00760b60: phase x 2 + which): 0 TimeAuto, 1 ChargeMax / ChargeMin, 2 TimeWindup,
    // 3 TimeActive, 4 FinishMax / FinishMin, 5 TimeCombo
    float timeAuto = FLT_MAX, chargeMax = 0, chargeMin = 0, timeWindup = -1, timeActive = -1, finishMax = -1,
          finishMin = FLT_MAX, timeCombo = 0;
    uint32_t links[kLinks]{};   // the attacks' name hashes
    float damageMin = 0, damageMax = 0, impulseMin = 0, impulseMax = 0, powerCost = 0;
    uint16_t damageTypes = 0;
    int shape = Sphere;
    float sizeStart[3]{}, sizeEnd[3]{}, offStart[3]{}, offEnd[3]{}, angles[3]{};
    int type = 0;        // the Type enum's index (0xad4e10)
    int autoNext = 0;    // a button queued by itself when none was pressed (1 primary, 2 secondary)
    int moveLimit = 3;   // the charge's movement (the MoveLimit enum: 0 none?, 1 walk, 2 run, 3 sprint = no limit)
    bool animVel = false, animRot = false, invulnerable = false, chargeCancel = false, loopActive = false,
         hitStun = false, steerable = false, movable = false, multiHit = false, noLand = false, holdStart = false,
         chargeMoveStart = false, chargeMoveLoop = false, finishLocked = false,
         additive = false,  // ADDITIVE: its clips play on the AnimTree's Additive layer
         deflect = false;   // (h_faaeb4a0: the samurai shield's release; El Jefe's fireballs go back)
    // the CombatUp upgrades (the character's ability 0x5a + flag): the first owned one replaces this attack
    std::vector<std::pair<uint32_t, int>> upgrades;
};

// every <attack> of a level's entity documents, by name hash
class AttackLib {
public:
    void Add(const ape::XmbNode& attack);
    const AttackDef* Find(uint32_t name) const;
    const AttackDef* Find(const char* name) const;
    size_t Size() const { return m_attacks.size(); }
private:
    std::map<uint32_t, std::unique_ptr<AttackDef>> m_attacks;
};

// a <Combat> component (FUN_002745b8): the graph's entries
struct CombatDef {
    enum Entry { GroundPri, GroundSec, GroundAlt, AirPri, AirSec, AirAlt, kEntries };
    uint32_t entries[kEntries]{};   // fb92d658 fb92e002 fb929d5a bf173d65 bf17470f bf170467
    std::string name;
    void Read(const ape::XmbNode& combat);
};

// the character's side (what the original's component asks its entity)
struct CombatHost {
    bool air = false;        // the movement mode is the air (+0x1a0 >> 28 == 2): the air button map
    bool sneaking = false;   // FUN_001293c0(character, 1)
    std::function<bool(int ability)> hasAbility;     // the entity's ability byte (CombatUp<N> = 0x5a + N)
    std::function<float()> power;                    // null: the character has no player power
    std::function<void(float)> spendPower;
    // Plays an AnimSet clip and returns its duration at the playback speed. fit > 0: the phase's time from the data
    // (FUN_002775a8 -> FUN_00276ec0: the clip control's speed set to (duration - start) / fit, so the clip spans the
    // phase exactly; the AnimSet's own speed is replaced); <= 0: the clip at its own speed.
    std::function<bool(const std::string& clip, bool loop, float fit, float* duration)> play;
    std::function<void(const std::string& layer)> stopLayer;
    std::function<bool()> clipDone;                  // the clip played last has ended
    // the attack's script (its `script`: a director bound to the character as "This", FUN_00274eb0): started with the
    // attack, its states named by the combat (chargeStart, chargeLoop, windup, active, followthrough), ended ("end")
    std::function<void(const std::string& script)> scriptStart;
    std::function<void(const char* state)> scriptState;
    std::function<void()> scriptEnd;
};

class Combat {
public:
    enum State { Idle = 0, Charge = 1, Windup = 2, Active = 3, Finish = 4, Combo = 5 };
    enum Button { Primary = 1, Secondary = 2, Alternate = 4 };   // the request masks (+0x18 bits 29-31 / 26-28)
    struct Request {
        uint8_t pressed = 0, held = 0;   // Button masks: pressed this frame, held now
        const AttackDef* attack = nullptr;   // an attack the character's code asks for (WallClimb, Crawl ...)
        bool land = false;               // the character landed (an air attack's AttackLand)
    };
    // The attack's collider for an Active phase processed this frame.
    struct Collider {
        int shape = 0;
        float size[3]{}, offset[3]{}, angles[3]{};   // ColAngles in degrees
        std::string locator;
        float damage = 0;
        uint16_t damageTypes = 0;
        bool multiHit = false;
        uint32_t attackId = 0;                       // a new id for each attack (each target is hit once per id)
        std::string reactType;
        bool hitStun = false;
        int type = 0;                                // the attack's Type (kTypes: 8 sneak)
    };

    void SetData(const AttackLib* lib, const CombatDef* def) { m_lib = lib, m_def = def, reset(); }
    bool HasData() const { return m_lib && m_def; }
    void Update(float dt, const Request& req, const CombatHost& host);
    void Cancel() { reset(); }   // (the script ends at the next update)

    State state() const { return m_state; }
    const AttackDef* Current() const { return m_cur; }
    bool Attacking() const { return m_state >= Charge && m_state <= Finish; }
    float Time() const { return m_t; }
    float PhaseLength() const { return m_tMax; }
    // the movement the attack allows (the component's +0x28 bits): the windup / active parts Movable (bit 14), the
    // charge (bit 13: the charge start's / loop's flag), the finish / combo cancelled by moving (bit 15)
    bool Movable() const { return m_movable; }
    bool ChargeMovable() const { return m_chargeMovable; }
    bool MoveCancel() const { return m_moveCancel && (m_state != Finish || m_t >= m_tMin); }
    bool Invulnerable() const { return m_invulnerable; }
    bool StartedThisFrame() const { return m_started; }
    const Collider* Hit() const { return m_hitOn ? &m_hit : nullptr; }
    const AttackDef* Find(uint32_t name) const { return m_lib ? m_lib->Find(name) : nullptr; }
    // the attack the original would start for a button now (the entry, its sneak / upgrade): the goals' names
    const AttackDef* Entry(int entry) const;

private:
    const AttackLib* m_lib = nullptr;
    const CombatDef* m_def = nullptr;
    const AttackDef* m_cur = nullptr;
    State m_state = Idle;
    float m_t = 0, m_tMin = 0, m_tMax = FLT_MAX;   // +0x2c, +0x30, +0x34
    uint8_t m_queued = 0;                          // +0x28 bits 25-27
    bool m_noPressAtStart = false;                 // +0x28 bit 28 (no press at the start, then sticky: a frame without one)
    bool m_loopPlaying = false;                    // +0x28 bit 11 (the charge loop)
    bool m_movable = false, m_chargeMovable = false, m_moveCancel = false, m_invulnerable = false, m_started = false;
    bool m_hitOn = false;
    Collider m_hit;
    uint32_t m_attackSerial = 0;
    void reset();
    const CombatHost* m_host = nullptr;   // (this update's)
    bool m_scriptOn = false, m_scriptEndPending = false;
    void script(const AttackDef* a);   // the attack's script (null: none)
    void scriptState(const char* state);
    const AttackDef* link(const AttackDef* a, int index) const;
    int linkIndex(uint8_t buttons, bool air) const;
    const AttackDef* entryFor(uint8_t buttons, bool air) const;
    const AttackDef* upgrade(const AttackDef* a, const CombatHost& host) const;
    float playPhase(const CombatHost& host, int anim, float len, bool loop);
};

}  // namespace cane::sly4
