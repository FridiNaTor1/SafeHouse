// The characters' attacks: the original's Combat component (combat.h).
#include "combat.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace cane::sly4 {
namespace {
using ape::HashName;
// the parser's enums (FUN_00273088): Type (0xad4e10, 10), the collider (0xad4e38, 3), MoveLimit (0xad4e44, 4)
constexpr uint32_t kTypes[10]{0x4f62972au /* ground_primary */, 0x3e2c4c9cu /* ground_secondary */, 0x00abcab3u,
                              0x998673cdu /* air_primary */, 0x8ecb8c7fu /* air_secondary */, 0xfb038270u, 0x766a16b4u,
                              0x002389ebu, 0x04b61ef4u /* sneak */, 0x03d66c07u /* crawl */};
constexpr uint32_t kShapes[3]{0x922b5bcdu /* sphere */, 0x4bbade0du /* capsule */, 0x000101abu /* box */};
constexpr uint32_t kMoveLimits[4]{0x04b8cbb6u /* stand */, 0x002889c9u /* walk */, 0x00013e6bu /* run */, 0x922ff61au /* sprint */};
// the button -> link index maps (FUN_00276978: 0xad4ecd on the ground, 0xad4ed5 in the air), by the pressed mask
constexpr int8_t kGroundLinks[8]{-1, 0, 1, 0, 2, 0, 1, 0};
constexpr int8_t kAirLinks[8]{-1, 3, 4, 3, 5, 3, 4, 3};

int enumIndex(const ape::XmbNode& n, uint32_t key, const uint32_t* table, int count, int def) {
    uint32_t v = 0;
    if (const char* s = n.GetString(key)) v = HashName(s);
    else if (!n.GetU32(key, &v, 0)) return def;
    for (int i = 0; i < count; ++i)
        if (table[i] == v) return i;
    return def;
}
std::string str(const ape::XmbNode& n, uint32_t key) {
    const char* s = n.GetString(key);
    return s ? s : "";
}
uint32_t nameHash(const ape::XmbNode& n, uint32_t key) {
    const char* s = n.GetString(key);
    return s && *s ? HashName(s) : 0;
}
}  // namespace

// FUN_000c3910 and FUN_00273088 use the same damage flag table at 0x00ac676c.
uint16_t ReadDamageTypes(const ape::XmbNode& damage, uint16_t flags) {
    if (!damage) return flags;
    constexpr uint32_t keys[]{HashName("SuperSpring"), 0xcb378dd0u, 0xb4ac34a8u, 0x786e8593u,
                              0xf66bc199u, 0xf91adf94u, 0x001f32a2u, 0x044dc6abu, 0x001fe77fu,
                              0xa3c4677au, 0xcbebc6c2u, 0x635fb09fu, 0x974d338cu};
    for (size_t i = 0; i < std::size(keys); ++i) {
        const uint16_t bit = uint16_t(1u << i);
        bool enabled;
        damage.GetBool(keys[i], &enabled, (flags & bit) != 0);
        flags = enabled ? flags | bit : flags & ~bit;
    }
    return flags;
}

// ---------------------------------------------------------------- the data
void AttackLib::Add(const ape::XmbNode& n) {
    const char* nm = n.GetString(HashName("Name"));
    if (!nm || !*nm) return;
    auto a = std::make_unique<AttackDef>();
    a->name = HashName(nm);
    a->nameStr = nm;
    // the clips (0x73588241 AnimCS, 0x7358823a AnimCL, 0x03b88866 AnimW, 0x03b88850 AnimA, 0x03b88855 AnimF)
    const uint32_t anims[AttackDef::kAnims]{0x73588241u, 0x7358823au, 0x03b88866u, 0x03b88850u, 0x03b88855u};
    for (int i = 0; i < AttackDef::kAnims; ++i) a->anim[i] = str(n, anims[i]);
    a->layer = str(n, HashName("Layer"));
    {
        int32_t v = 0;
        n.GetInt(HashName("ADDITIVE"), &v, 0);
        a->additive = v != 0;
    }
    a->layerCancel = str(n, 0x2dd296ebu);   // LayerCancel
    // the phases (defaults as FUN_00273088's)
    n.GetFloat(0xb2d9f1fcu, &a->timeAuto, FLT_MAX);   // TimeAuto
    n.GetFloat(0x7963d934u, &a->chargeMin, 0);
    n.GetFloat(0x7963d846u, &a->chargeMax, 0);
    n.GetFloat(0x89040db0u, &a->timeWindup, -1);      // TimeWindup
    n.GetFloat(0x6327b013u, &a->timeActive, -1);      // TimeActive
    n.GetFloat(0xccd66cabu, &a->finishMin, FLT_MAX);
    n.GetFloat(0xccd66bbdu, &a->finishMax, -1);
    n.GetFloat(0xa87da6c1u, &a->timeCombo, 0);        // TimeCombo
    a->script = str(n, 0x9178c4cbu);                  // script
    a->hitScript = str(n, HashName("HitScript"));
    a->links[AttackDef::Pri] = nameHash(n, 0xcd04676cu);      // AttackNextPri
    a->links[AttackDef::Sec] = nameHash(n, 0xcd047116u);      // AttackNextSec
    a->links[AttackDef::Alt] = nameHash(n, 0xcd042e6eu);      // AttackNextAlt
    a->links[AttackDef::Charge] = nameHash(n, 0xc26b22fcu);   // AttackCharge
    a->links[AttackDef::Land] = nameHash(n, 0xa80b0833u);     // AttackLand
    a->links[AttackDef::Sneak] = nameHash(n, 0x59be69acu);    // AttackSneak
    n.GetFloat(0x1e8dc063u, &a->damageMin, 0);
    n.GetFloat(0x1e8dbf75u, &a->damageMax, 0);
    n.GetFloat(0xceb8cd3du, &a->impulseMin, 0);
    n.GetFloat(0xceb8cc4fu, &a->impulseMax, 0);
    n.GetFloat(HashName("PowerCost"), &a->powerCost, 0);
    a->reactType = str(n, HashName("ReactType"));
    a->damageTypes = ReadDamageTypes(n.FirstChild("DamageTypes"));
    a->locator = str(n, 0x02fa48afu);
    a->shape = enumIndex(n, 0xc0503cdbu, kShapes, 3, 0);
    a->type = enumIndex(n, HashName("Type"), kTypes, 10, 0);
    a->moveLimit = enumIndex(n, 0xe679da6au, kMoveLimits, 4, 3);
    int autoNext = 0;
    n.GetInt(0x8472e922u, &autoNext, 0);   // AutoNext
    a->autoNext = autoNext & 3;
    const float zero[3]{0, 0, 0}, none[3]{-1, -1, -1}, big[3]{FLT_MAX, FLT_MAX, FLT_MAX};
    n.GetVec3(0x40acd381u, a->sizeStart, zero);    // ColsizeStart
    n.GetVec3(0x2f7bd7bau, a->sizeEnd, none);      // ColsizeEnd (x < 0: the start's)
    if (a->sizeEnd[0] < 0) std::copy(a->sizeStart, a->sizeStart + 3, a->sizeEnd);
    n.GetVec3(HashName("ColOffset"), a->offStart, zero);
    n.GetVec3(0xad198de8u, a->offEnd, big);        // ColOffsetEnd (unset: the start's)
    if (std::fabs(a->offEnd[0] - FLT_MAX) < 1e-5f && std::fabs(a->offEnd[1] - FLT_MAX) < 1e-5f &&
        std::fabs(a->offEnd[2] - FLT_MAX) < 1e-5f)
        std::copy(a->offStart, a->offStart + 3, a->offEnd);
    n.GetVec3(0x04171360u, a->angles, zero);       // ColAngles
    auto flag = [&](uint32_t key) {
        bool v = false;
        n.GetBool(key, &v, false);
        return v;
    };
    a->animVel = flag(0xf7b80bccu);
    a->animRot = flag(0xf7b7fe06u);
    a->invulnerable = flag(HashName("Invulnerable"));
    a->chargeCancel = flag(0xeff0622eu);
    a->loopActive = flag(0x501da6aau);
    a->chargeMoveStart = flag(0xd305ed47u);   // (the runtime's bit 18: movable during AnimCS)
    a->chargeMoveLoop = flag(0xd305ed40u);    // (bit 17: movable during AnimCL)
    a->hitStun = flag(0x621926adu);
    a->steerable = flag(0xe481268bu);
    a->movable = flag(0x74e91e4eu);
    a->finishLocked = flag(0xd679b744u);      // (bit 9: the finish is not cancelled by moving)
    a->multiHit = flag(0x559e77bau);
    a->noLand = flag(0x8996cb2cu);
    a->holdStart = flag(0x408701e0u);
    a->deflect = flag(0xfaaeb4a0u);         // (bit 6: a held button starts it)
    // <Upgrade flag="N" attack="..."/> (up to 4; flag 1..16: the ability CombatUp<N>)
    for (auto u = n.FirstChild(0x1d0425fcu); u && a->upgrades.size() < 4; u = u.NextSibling(0x1d0425fcu)) {
        int f = 0;
        const char* at = u.GetString(HashName("Attack"));
        if (at && *at && u.GetInt(HashName("flag"), &f, 0) && f > 0 && f < 0x11) a->upgrades.emplace_back(HashName(at), f);
    }
    m_attacks[a->name] = std::move(a);
}

const AttackDef* AttackLib::Find(uint32_t name) const {
    if (!name) return nullptr;
    auto it = m_attacks.find(name);
    return it == m_attacks.end() ? nullptr : it->second.get();
}
const AttackDef* AttackLib::Find(const char* name) const { return name && *name ? Find(HashName(name)) : nullptr; }

void CombatDef::Read(const ape::XmbNode& n) {
    name = str(n, HashName("Name"));
    const uint32_t keys[kEntries]{0xfb92d658u, 0xfb92e002u, 0xfb929d5au, 0xbf173d65u, 0xbf17470fu, 0xbf170467u};
    for (int i = 0; i < kEntries; ++i) entries[i] = nameHash(n, keys[i]);
}

// ---------------------------------------------------------------- the component
void Combat::script(const AttackDef* a) {
    if (m_scriptOn && m_host && m_host->scriptEnd) m_host->scriptEnd();
    m_scriptOn = false;
    if (a && !a->script.empty() && m_host && m_host->scriptStart) m_host->scriptStart(a->script), m_scriptOn = true;
}

void Combat::scriptState(const char* state) {
    if (m_scriptOn && m_host && m_host->scriptState) m_host->scriptState(state);
}

void Combat::reset() {
    // (outside an update the host is gone: the script ends at the next one)
    if (m_scriptOn) m_scriptEndPending = true;
    m_scriptOn = false;
    m_cur = nullptr;
    m_state = Idle;
    m_t = m_tMin = 0, m_tMax = FLT_MAX;
    m_queued = 0;
    m_noPressAtStart = m_loopPlaying = false;
    m_movable = m_chargeMovable = m_moveCancel = m_invulnerable = m_started = m_hitOn = false;
}

const AttackDef* Combat::link(const AttackDef* a, int index) const {
    if (!a || index < 0 || index >= AttackDef::kLinks) return nullptr;
    return m_lib->Find(a->links[index]);
}

int Combat::linkIndex(uint8_t buttons, bool air) const { return (air ? kAirLinks : kGroundLinks)[buttons & 7]; }

const AttackDef* Combat::entryFor(uint8_t buttons, bool air) const {
    const int i = linkIndex(buttons, air);   // (FUN_00760c48: the component's entries by the same index)
    return i < 0 || !m_def ? nullptr : m_lib->Find(m_def->entries[i]);
}

const AttackDef* Combat::Entry(int entry) const {
    return m_def && entry >= 0 && entry < CombatDef::kEntries ? m_lib->Find(m_def->entries[entry]) : nullptr;
}

// FUN_00272660: the first upgrade the character owns (its CombatUp ability) whose PowerCost the power covers, and that
// one's upgrades in turn
const AttackDef* Combat::upgrade(const AttackDef* a, const CombatHost& host) const {
    for (int depth = 0; a && depth < 8; ++depth) {
        const float power = host.power ? host.power() : 0.0f;
        const AttackDef* next = nullptr;
        for (const auto& [atk, flag] : a->upgrades) {
            if (!host.hasAbility || !host.hasAbility(0x5a + flag)) continue;
            const AttackDef* u = m_lib->Find(atk);
            if (u && !(power < u->powerCost)) {
                next = u;
                break;
            }
        }
        if (!next) break;
        a = next;
    }
    return a;
}

// a phase's clip (FUN_002775a8): the length the data gives, or the clip's own (< 0). FUN_002794f0 passes the phase's
// time as the play's fit length (the charge start: the attack's +0x5c, h_7963d934 (chargeMin), also when it chains
// through AttackCharge; the windup: TimeWindup; the active part: TimeActive, -1 when LoopActive; the finish:
// h_ccd66bbd (finishMax)), and FUN_00276ec0 sets the clip's speed so that a positive time spans the clip: Sly's
// CrookCharge_Charge_Start runs in ChargeMin's 0.25 s, not its own length 
float Combat::playPhase(const CombatHost& host, int anim, float len, bool loop) {
    const std::string& clip = m_cur->anim[anim];
    float dur = 0;
    const bool ok = !clip.empty() && host.play && host.play(clip, loop, loop ? -1.0f : len, &dur);
    if (len < 0) return ok && !loop ? dur : (loop ? FLT_MAX : 0.0f);
    return len;
}

void Combat::Update(float dt, const Request& req, const CombatHost& host) {
    m_started = false;
    m_hitOn = false;
    m_host = &host;
    if (m_scriptEndPending && host.scriptEnd) host.scriptEnd();
    m_scriptEndPending = false;
    if (!HasData()) return m_host = nullptr, void();
    m_t += dt;
    // the collider over the active part (FUN_0074d054: the fraction of the active part's length, +0x34)
    const auto activeCollider = [this]() {
        const float f = m_tMax > 1e-5f && m_tMax < FLT_MAX ? std::min(m_t / m_tMax, 1.0f) : 0.0f;
        for (int k = 0; k < 3; ++k) {
            m_hit.size[k] = m_cur->sizeStart[k] + (m_cur->sizeEnd[k] - m_cur->sizeStart[k]) * f;
            m_hit.offset[k] = m_cur->offStart[k] + (m_cur->offEnd[k] - m_cur->offStart[k]) * f;
            m_hit.angles[k] = m_cur->angles[k];
        }
        if (m_cur->damageMax > 0 || m_cur->damageMin > 0) m_hitOn = true;
    };
    uint8_t pressed = req.pressed & 7;
    const uint8_t held = req.held & 7;
    const AttackDef* requested = req.attack;
    // the landing (the request's bit 23): an attack in progress ends into its AttackLand (else the queued buttons
    // become presses)
    if (req.land && m_state >= Charge && m_state <= Finish && m_cur && !m_cur->noLand) {
        m_t = 0;
        m_state = Idle;
        m_hitOn = false;
        script(nullptr);
        const AttackDef* land = link(m_cur, AttackDef::Land);
        m_cur = land;
        if (!land) {
            m_tMax = FLT_MAX;
            pressed = m_queued;
        } else {
            pressed |= Primary;
        }
    }
    for (int guard = 0; guard < 16; ++guard) {   // (the original's loop: a state that finishes at once goes on)
        bool stay = true;
        switch (m_state) {
        case Idle: {
            m_tMax = m_cur ? m_cur->timeAuto : 0.0f;
            const AttackDef* a = m_cur;
            if (!pressed) {
                if (held) {
                    const AttackDef* c = a ? a : requested ? requested : entryFor(held, host.air);
                    if (c && c->holdStart) a = c, pressed = held;
                }
            } else if (!a) {
                a = requested ? requested : entryFor(pressed, host.air);
            }
            m_cur = a;
            if (!a || (!pressed && !m_queued && m_t < m_tMax)) break;
            // its sneak form while sneaking, its upgrade, the power it costs
            if (const AttackDef* s = link(a, AttackDef::Sneak); s && host.sneaking) a = s;
            a = upgrade(a, host);
            if (host.power && a->powerCost > 0 && host.power() - a->powerCost < 0) break;
            if (host.spendPower && a->powerCost > 0) host.spendPower(a->powerCost);
            m_cur = a;
            requested = nullptr;
            m_noPressAtStart = !pressed;
            pressed = 0;
            m_queued = 0;
            m_loopPlaying = false;
            m_state = Charge;
            m_started = true;
            m_hitOn = false;
            m_hit = Collider{};
            m_hit.attackId = ++m_attackSerial;
            m_t = 0;
            m_tMax = a->chargeMax;
            m_tMin = a->chargeMin;
            script(a);
            scriptState("chargeStart");
            if (m_tMin == 0) m_loopPlaying = false;
            else {
                const float len = playPhase(host, AttackDef::CS, m_tMin, false);
                if (m_tMin < 0) m_tMin = len;
            }
            stay = false;
            break;
        }
        case Charge: {
            if (m_tMax >= 0 && m_tMax <= m_t) {
                if (const AttackDef* next = link(m_cur, AttackDef::Charge)) {
                    m_cur = upgrade(next, host);
                    script(m_cur);
                    scriptState("chargeStart");
                    m_t = 0;
                    m_tMax = m_cur->chargeMax;
                    m_loopPlaying = false;
                    m_tMin = m_cur->chargeMin;
                    if (m_tMin == 0) m_loopPlaying = true;
                    else {
                        const float len = m_cur->anim[AttackDef::CS].empty() ? 0.0f : playPhase(host, AttackDef::CS, m_tMin, false);
                        if (m_tMin < 0) m_tMin = len;
                    }
                    stay = false;
                    break;
                }
            }
            const bool released = held == 0;
            if ((m_tMax >= 0 && m_tMax <= m_t) || (released && m_tMin <= m_t)) {
                // the windup
                m_t = 0;
                m_state = Windup;
                scriptState("windup");
                if (host.stopLayer && !m_cur->layerCancel.empty()) host.stopLayer(m_cur->layerCancel);
                m_tMax = m_cur->timeWindup;
                if (m_tMax != 0) {
                    if (!m_cur->anim[AttackDef::W].empty()) {
                        const float len = playPhase(host, AttackDef::W, m_tMax, false);
                        if (m_tMax < 0) m_tMax = len;
                    } else
                        m_tMax = 0;
                }
                stay = false;
                break;
            }
            if (m_cur->chargeCancel && released && m_t < m_tMin) {
                reset();
                break;
            }
            // the charge loop after its start clip
            if (!m_loopPlaying && (!host.clipDone || host.clipDone())) {
                m_loopPlaying = true;
                scriptState("chargeLoop");
                if (!m_cur->anim[AttackDef::CL].empty()) playPhase(host, AttackDef::CL, -1, true);
            }
            m_chargeMovable = m_loopPlaying ? m_cur->chargeMoveLoop : m_cur->chargeMoveStart;
            break;
        }
        case Windup:
        case Active: {
            // presses during the windup / active parts are queued (the first one kept; bit 28 is sticky: a frame without
            // a press has been seen since the attack started)
            if (!m_queued && !(!m_noPressAtStart && !pressed)) m_queued = pressed;
            m_noPressAtStart = m_noPressAtStart || !pressed;
            if (m_state == Windup) {
                if (m_tMax <= m_t) {
                    m_state = Active;
                    m_t -= m_tMax;
                    scriptState("active");
                    m_tMax = m_cur->timeActive;
                    bool goOn = true;
                    if (m_tMax != 0) {
                        const bool loop = m_cur->loopActive;
                        if (!m_cur->anim[AttackDef::A].empty()) {
                            const float len = playPhase(host, AttackDef::A, loop ? -1.0f : m_tMax, loop);
                            if (loop) m_tMax = FLT_MAX;
                            else if (m_tMax < 0) m_tMax = len > 0 ? len : FLT_MAX;
                        } else if (m_tMax < 0)
                            m_tMax = FLT_MAX;
                        goOn = !(m_tMax > 0);
                    }
                    // (the phase lengths run on whole 1/60 s steps)
                    if (m_tMax < FLT_MAX) m_tMax = std::floor(m_tMax / (1.0f / 60.0f)) * (1.0f / 60.0f);
                    m_hit.damage = m_cur->damageMax;
                    m_hit.damageTypes = m_cur->damageTypes;
                    m_hit.multiHit = m_cur->multiHit;
                    m_hit.reactType = m_cur->reactType;
                    m_hit.hitStun = m_cur->hitStun;
                    m_hit.type = m_cur->type;
                    m_hit.locator = m_cur->locator;
                    m_hit.shape = m_cur->shape;
                    if (goOn) {
                        stay = false;
                        break;
                    }
                    // the windup's last frame starts the collider at once (FUN_002794f0 state 2 -> 3:
                    // FUN_00278830 / FUN_002727e0 place the phantom at the current pose before the frame ends), so
                    // the pose the windup ends on is tested (the sneak attack's upswing meets the guard there)
                    activeCollider();
                }
                m_movable = m_cur->movable;
                break;
            }
            activeCollider();
            if (m_t < m_tMax) {
                m_invulnerable = m_cur->invulnerable;
                m_movable = m_cur->movable;
                break;
            }
            // FUN_002794f0 checks the collider before entering Finish, including for a zero-time landing attack.
            m_state = Finish;
            m_t -= m_tMax;
            scriptState("followthrough");
            m_tMax = m_cur->finishMax;
            if (m_tMax == 0) m_tMin = 0;
            else {
                m_tMin = m_cur->finishMin;
                const float len = m_cur->anim[AttackDef::F].empty() ? 0.0f : playPhase(host, AttackDef::F, m_tMax, false);
                if (m_tMin < 0) m_tMin = len;
                if (m_tMax < 0) m_tMax = len;
            }
            if (m_tMax < FLT_MAX) m_tMax = std::floor(m_tMax / (1.0f / 60.0f)) * (1.0f / 60.0f);
            m_movable = false;
            stay = false;
            break;
        }
        case Finish: {
            m_noPressAtStart = m_noPressAtStart || !pressed;
            // a press (once the button was let go since the start) and AutoNext's button are queued
            if (m_noPressAtStart && !m_queued) m_queued = static_cast<uint8_t>(pressed | m_cur->autoNext);
            if (!m_queued || m_t < m_tMin) {
                if (m_tMax <= m_t) {
                    m_state = Combo;
                    m_t = 0;
                    m_tMax = m_cur->timeCombo;
                    script(nullptr);   // (FUN_00274eb0(c, 0, 1): the script ends with the finish)
                    stay = false;
                }
            } else {
                const AttackDef* next = link(m_cur, linkIndex(m_queued, host.air));
                if (!next) next = entryFor(m_queued, host.air);
                if (!next) m_queued = 0;
                else {
                    m_cur = next;
                    m_t = 0;
                    m_state = Idle;
                    m_tMax = next->timeAuto;
                    stay = false;
                }
            }
            if (m_state == Finish) {
                m_moveCancel = !m_cur->finishLocked;
                m_invulnerable = m_cur->invulnerable && m_t < m_tMin;
            }
            break;
        }
        case Combo: {
            m_queued = 0;
            if (!pressed) {
                if (m_tMax <= m_t) {
                    m_cur = nullptr;
                    m_state = Idle;
                    m_t = 0;
                    m_tMax = FLT_MAX;
                    stay = false;
                }
            } else {
                const AttackDef* next = link(m_cur, linkIndex(pressed, host.air));
                if (!next) next = entryFor(pressed, host.air);
                if (next) {
                    m_cur = next;
                    m_t = 0;
                    m_state = Idle;
                    m_tMax = next->timeAuto;
                    stay = false;
                }
            }
            m_moveCancel = true;
            break;
        }
        }
        if (stay) break;
        // (each new state starts with its flags cleared, as the original's masks)
        m_movable = m_chargeMovable = m_moveCancel = m_invulnerable = false;
    }
    m_host = nullptr;
}

}  // namespace cane::sly4
