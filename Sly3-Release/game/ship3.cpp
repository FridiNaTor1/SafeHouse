// ship3.cpp: Sly 3's sailing ships (class 0x58, orig3 0x2139D0..0x21A570), from the Sly 3 decomp.
//
// Ep5's ships: the gang's ship (the player's: sailed on the pad in mode 2, or in a battle (mode 4) by its helmsman
// while the player runs the deck and fires the cannons) and the computer's (phase 2: patrol curve, chase, broadside).
// The record keeps the class's fields (+0x190..+0x564). Ported:
//  - the init 0x2139D0 (defaults), the options (EOPIDs 1954..2016: the loaded ones replayed in the load's order at the
//    record's init, as the original's setters / methods ran then; the scripts' setters / getters / methods later);
//  - the modes 0x2159D8 (0 / 1 idle, 2 sailing, 3 the map, 4 battle, 5 nearly sunk, 6 out, 7 sunk; the records'
//    modes and constraints, the cannons' states), the phases 0x215F10 (0: the ship takes its character's pad, 1: the
//    character takes the ship's, 2 none: the computer's);
//  - the update 0x215FD8: the motion 0x216020 (the speed from the wind's angle 0x219000 / 0x219058, the turn rate
//    from the rudder), the pad's steering 0x216350 (L2 / R2, a battle started near another ship 0x21A068), the
//    computer's sailing 0x216680 (patrol 0x217470, chase / broadside, avoidance, the route 0x217328), the cannons'
//    timers 0x217D90 / the shot 0x2185B0, the computer's broadsides 0x217650 / 0x2183F8 / 0x218C00;
//  - the forces 0x214028 (vt slot 74: the yaw rate, the speed along the turned bow, the height spring);
//  - the hits 0x214370 (vt slot 78: by side, the cannons lost 0x217F68, mode 5 / 7), the reset 0x213F08 / 0x215640;
//  - the battle manager (class 0x9B, the object 1943: 0x219768 / 0x219A18 / 0x21A068 / 0x21A1C8 / 0x21A300 / 0x21A450):
//    the participants, the end, the tally screen 1945 (strings 1952..1966).
//  - the hull's wind-driven heel (0x2179A0) through the rotation controller on the authored hull transform.
// Not ported: the engine sound 0x217040.
// Debug: SLY3_SHIPPRINT=1 (options, modes, hits, shots), =2 (each ship every second).

#include "ship3.h"
#ifdef SLY_RUNTIME_BEHAVIOR
#include "../runtime/sea_navigation.h"
#include "../sidebag.h"
#endif
#include "../aicarm3.h"

#include "../activate.h"
#include "../actor.h"
#include "../asega.h"
#include "../alo.h"
#include "../brx.h"
#include "../bsp.h"
#include "../card3.h"
#include "../clock.h"
#include "../cm.h"
#include "../cmworld.h"
#include "../crv.h"
#include "../disc.h"
#include "../frontend.h"
#include "../animfind.h"
#include "../jump.h"
#include "../joy.h"
#include "../lo.h"
#include "../nav.h"
#include "../bif.h"
#include "../objmethod.h"
#include "../pair.h"
#include "../savedata.h"
#include "../screen3.h"
#include "../screenrt.h"
#include "../mod_test_world.h"
#include "../player3.h"
#include "../po.h"
#include "../projectile.h"
#include "../ref.h"
#include "../rumble.h"
#include "../runtime/crew.h"
#include "../sly.h"
#include "../sm.h"
#include "../smrun.h"
#include "../so.h"
#include "../step.h"
#include "../stepphys.h"
#include "../splitscreen3.h"
#include "../spliceglue.h"
#include "../sw.h"
#include "../update.h"
#include "../vecmat.h"
#include "../vtnative.h"
#include "../xf.h"
#include "../xfphys.h"
#include "sly3.h"
#include "scptgame3.h"
#include "scptrun3.h"
#include "task3.h"

#include <algorithm>
#include <bit>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <stdexcept>
#include <string>
#include <cstring>
#include <unordered_map>
#include <vector>

void VehicleAccelRotation(ALO* palo, const glm::vec3& v);   // vehicle.cpp (orig3 0x244890)
void ApplyAloDisplacement(ALO* palo);   // solve.cpp, slot 67
int NRandInRange(int nLow, int nHigh);   // 0x11D3F8
void UseObjectBy(LO* puse, struct ACTOR* pa);   // interact.cpp (the use's vt slot 55: its Sly 3 script)
float GRandInRange(float gLow, float gHigh);   // 0x11D448
void FadeAloOut(ALO* palo, float dt);   // asegevent.cpp (orig3 0x2412C8)
void UpdateShipBattle3();
void UpdateGalleonAuto3();
bool FShipBroadside3(LO* plo, glm::vec3* ppos, float* pheading, glm::vec3* pvel, unsigned* pgrf, bool* pfUse);
bool FShipInBattle3(const LO* plo);   // (the battle manager, below)
void OnShipOut3(LO* plo);
void ParkBeside3(LO* plo);

namespace
{
using cmm::SMP;
using cmm::GSmooth;
using cmm::RadNormalize;
using cmm::GLimitAbs;
inline bool FFloatsNear(float a, float b, float e) { return std::fabs(a - b) < e; }
constexpr int CID_SHIP = 0x58;
constexpr float kPi = 3.1415927f;
constexpr float kHalfPi = 1.5707964f;
int NPrint()
{
    static const int s_n = std::getenv("SLY3_SHIPPRINT") ? std::atoi(std::getenv("SLY3_SHIPPRINT")) : 0;
    return s_n;
}

// a goal record (0x2C bytes at +0x1D4, the current one +0x1DC: the mode it is for, the speed, the rudder)
struct GOAL3
{
    int mode = -1;               // +0x00 (EOPID 1954: the record added for a mode)
    float speed = 0.0f;          // +0x04 (1955)
    float accel = 0.0f;          // +0x08 (1956): the drive's limit (0x1205F0)
    SMP smp{0.0f, 0.0f, 0.0f};   // +0x0C (1960): the rudder's smoothing
    float rudderMax = 0.0f;      // +0x18 (1959)
    SMP smpSway{0.0f, 0.0f, 0.0f};   // +0x1C (1958): the heel's smoothing
    float sway = 0.0f;           // +0x28 (1957)
};

// a cannon (0x1C bytes, +0x270 + (side * 6 + i) * 0x1C)
struct CANNON3
{
    LO* cannon = nullptr;        // +0x00 (EOPID 1989's oids, resolved at the post-load 0x2181D0: an ALO)
    LO* muzzle = nullptr;        // +0x04 its child (class 3)
    LO* anim = nullptr;          // its state machine (class 0x84)
    SMA* psma = nullptr;         // +0x08 the machine applied to the cannon (0x23AAE8): its goal by the state (D_00325CA0)
    int idCannon = -1, idMuzzle = -1, idAnim = -1;
    int active = 0;              // +0x0C
    int state = 0;               // +0x10: 0 off, 1 ready, 2 armed, 3 fired, 4 broken
    float timer = 0.0f;          // +0x14
    float delay = 0.0f;          // +0x18
};

struct SHIP3
{
    ALO* palo = nullptr;
    SW* psw = nullptr;
    uint32_t serial = 0;                      // (native: a reloaded world can reuse the SW's and the objects' addresses)
    std::array<int, 2> hp{100, 100};          // +0x190 / +0x194: the port / starboard hit points
    std::array<int, 2> hpMax{100, 100};       // +0x198 / +0x19C
    std::array<int, 2> hpSave{100, 100};      // +0x1A0 / +0x1A4 (the cannons' share)
    LO* child = nullptr;                      // +0x1A8 (EOPID 1962)
    int side = -1;                            // +0x1AC the side last hit (0 port, 1 starboard, 2 both)
    int mode = -1;                            // +0x1B0
    float tMode = 0.0f;                       // +0x1B4
    int phase = 0;                            // +0x1B8
    int submode = -1;                         // +0x1C0
    float tSubmode = 0.0f;                    // +0x1C4
    int group = 0;                            // +0x1C8 (EOPID 1975)
    int groupOwner = 0;                       // +0x1CC (1976)
    LO* owner = nullptr;                      // +0x1D0 (1978): the ship's character (its pad's, phases 0 / 1)
    std::vector<GOAL3> agoal;                 // +0x1D4 / +0x1D8 (at most 4)
    int igoal = -1;                           // +0x1DC
    std::array<float, 13> aspeed{0.3f, 0.5f, 0.743f, 0.9f, 1.1f, 1.2f, 1.55f, 1.5f, 1.45f, 1.4f, 1.35f, 1.3f, 1.3f};   // +0x1E0
    int cspeed = 13;                          // +0x214
    float speedScale = 0.0f;                  // +0x218
    float windAngle = 0.0f;                   // +0x21C
    float length = 4000.0f;                   // +0x220 (1979)
    float speed = 0.0f;                       // +0x224
    float yawRate = 0.0f;                     // +0x228
    float rudder = 0.0f;                      // +0x22C
    float heel = 0.0f;                        // +0x230
    CTRLPOS* heelController = nullptr;        // +0x238
    float nextGust = 0.0f;                    // +0x23C
    float gustTarget = 0.0f;                  // +0x240
    float gust = 0.0f;                        // +0x244
    float height = 0.0f;                      // +0x248 (the reset's z)
    float sink = 0.0f;                        // +0x24C (2012)
    LO* nav = nullptr;                        // +0x250 (1977)
    SHIP3* ptarget = nullptr;                 // +0x254
    std::vector<glm::vec3> route;             // +0x258
    float routeS = 0.0f;                      // +0x25C
    glm::vec3 routeTarget{0.0f};              // requested destination before projection onto the water
    int sideFire = -1;                        // +0x260
    float tSideFire = 0.0f;                   // +0x264
    LO* patrol = nullptr;                     // +0x268 (2007)
    int patrolDir = 1;                        // +0x26C
    std::array<std::array<CANNON3, 6>, 2> acannon{};   // +0x270
    std::array<int, 2> ccannon{0, 0};         // +0x3C0
    LO* balls = nullptr;                      // +0x3C8 (1980): the cannonballs' proxy
    float step = 0.1f;                        // +0x3CC (1981): between a broadside's shots
    float range = 30000.0f;                   // +0x3D0 (1982)
    glm::vec3 flight{0.35f, 0.00005f, 0.0f};  // +0x3E0 (1986): the flight time by the distance
    float yawA = 0.03490659f, yawB = 0.13962635f;   // +0x3F0 (1987)
    LM tilt{-0.26179942f, 0.26179942f};       // +0x3F8 (1988): a hit within it hits both sides
    LM delayFire{10.0f, 20.0f};               // +0x400 (1998): a broadside's stagger
    int limit = 4;                            // +0x408 (1983)
    float fraction = 0.5f;                    // +0x40C (1984)
    LO* anim = nullptr;                       // +0x410 (1985): the ship's state machine (its sails)
    SMA* psmaShip = nullptr;                  // +0x414 (the post-load's 0x23AAE8): sought per mode (D_00325BC0)
    int targetGroup = 0;                      // +0x418 (1990)
    std::array<LO*, 2> aimTarget{nullptr, nullptr};   // +0x41C
    LO* current = nullptr;                    // +0x424 (1991)
    float outer = 20000.0f;                   // +0x428 (1992): the engage radius
    float inner = 7500.0f;                    // +0x42C (1993)
    LO* fx = nullptr;                         // +0x430 (1994)
    LO* focus = nullptr;                      // +0x444 (2001)
    LO* mapScreen = nullptr;                  // +0x448 (2002)
    LO* partner = nullptr;                    // +0x44C (2003)
    float threshold = 0.0f;                   // +0x454 (2004)
    int type = -1;                            // +0x4F4 the power-up (0x3E..0x42)
    float tType = 0.0f, durType = -1.0f;      // +0x4F8 / +0x4FC
    LM delayType{6.0f, 12.0f};                // +0x500 (1999)
    LM reward2{100.0f, 200.0f};               // +0x508 (2008)
    LM reward3{200.0f, 400.0f};               // +0x510 (2009)
    int busy = 0;                             // +0x518 (2010)
    int windOwn = 0;                          // +0x550: an entry of a class 0x62 object touched the hull (+0x544) this frame
                                              // (set by the own-contacts slot 63 0x215008, cleared by slot 19 0x214928)
    int n54C = -1;                            // +0x54C (2011)
    int resourceId = -1;                      // +0x55C (2015)
    LO* shape = nullptr;                      // +0x564 (2016): the outline for the ship-ship contacts (0x214DA8)
    SOE* psoeResource = nullptr;              // +0x560: the collision entry with that tag (0x23F3B8)
    std::vector<int> acidCollide;             // +0x51C (2013, at most 4): the classes it collides with
    std::vector<int> aoidCollide;             // +0x530 (2014): the objects (or aliases)
    float tLastSeen = -1.0f;                  // +0x458: the last time a camera saw it (the draw slot 21 0x214858)
    bool fFaded = false;                      // (mode 7: the fade-out started)
    glm::mat4 matPrev{0.0f};                  // (the last frame's matrix: the deck's carry of a copy's character)
    unsigned grfAuto = 0;                     // (the harness: SLY3_GALLEONAUTO's steering for this ship's seat)
    bool fAuto = false;
    bool fSeaTrial = false;                   // No active mission owns a deck character in free sailing.
#ifdef SLY_RUNTIME_BEHAVIOR
    bool fAtlasPatrol{};
    float patrolReady{}, patrolSight{-1.f}, patrolAlertUntil{-1.f};
    slyforge::commands::atlasApi::Lookout lookout{};
#endif
    bool fTrialHelmPrepared = false;           // Only the initial hidden owner can enter from outside the deck.
    unsigned trialGunsHeld = 0xCu;            // L1 / R1 must be released before the first broadside.
    float nextTrialRepair = 0.f;
    float trialDeckRoll = 0.0f;
    float trialJumpStart = -1.0f;
    bool trialGrounded = false;
 bool fCannonsRow = false;                 // (UpdateShip: a copy's cannons resolved to its own row)
    LO* ploHitBy = nullptr;                   // (galleon3.cpp's free-for-all: the ship whose ball hit it last, and when)
    float tHitBy = -100.0f;
    float tAutoUse = -100.0f;
    LO* ploLastHit = nullptr;                 // (natively a ball's contacts with several of the hull's entries in one
    float tLastHitSender = -1.0f;             //  frame are one hit: the original's ball dies at its first)
    bool fInit = false;
};
std::unordered_map<const LO*, SHIP3> s_mpship;
std::vector<std::pair<ALO*, float>> g_aballTrace3;   // (debug: SLY3_SHIPPRINT=3, the cannonballs' flights)

// ---- small helpers ----
// a loaded option's value set (screen3.cpp reads class 0xA0's counts 1244 / 1245 from the options: +0x120 / +0x124)
void SetOptionN(LO* plo, int eopid, int n)
{
    if (!plo) return;
    for (OPT& o : plo->aopt)
        if (o.eopid == eopid)
        {
            if (o.aval.empty()) o.aval.emplace_back();
            o.aval[0].n = n;
            return;
        }
    OPT o;
    o.eopid = eopid;
    o.aval.emplace_back();
    o.aval[0].n = n;
    plo->aopt.push_back(o);
}
glm::mat4 MatWorld(ALO* palo)
{
    XF* pxf = palo ? PxfObj(palo) : nullptr;
    return pxf ? pxf->matWorld : glm::mat4(1.0f);
}
glm::vec3 PosOf(LO* plo)
{
    if (!plo) return glm::vec3(0.0f);
    if (FIsLoDerivedFrom(plo, S3CID(0x30)))
        if (XF* pxf = PxfObj(static_cast<ALO*>(plo))) return glm::vec3(pxf->matWorld[3]);
    return PosLoWorld(plo);
}
glm::mat4 MatOf(LO* plo)
{
    if (plo && FIsLoDerivedFrom(plo, S3CID(0x30))) return MatWorld(static_cast<ALO*>(plo));
    if (plo && FIsLoDerivedFrom(plo, 3)) return MatWorldLox(plo);   // (a LOX: the muzzles, class 3)
    if (plo) { glm::mat4 m(1.0f); m[3] = glm::vec4(PosLoWorld(plo), 1.0f); return m; }
    return glm::mat4(1.0f);
}
// world -> the ship's space (0x1C9428(0, ship, pos)) and back
glm::vec3 ToLocal(ALO* palo, const glm::vec3& pos)
{
    const glm::mat4 m = MatWorld(palo);
    return glm::transpose(glm::mat3(m)) * (pos - glm::vec3(m[3]));
}
glm::vec3 VecToLocal(ALO* palo, const glm::vec3& v) { return glm::transpose(glm::mat3(MatWorld(palo))) * v; }
float LenXY(const glm::vec3& v) { return std::sqrt(v.x * v.x + v.y * v.y); }
float Atan2Of(const glm::vec3& v) { return std::atan2(v.y, v.x); }
float Heading(ALO* palo)
{
    const glm::mat4 m = MatWorld(palo);
    return std::atan2(m[0][1], m[0][0]);
}

LO* PloOpt(LO* plo, const OPTVAL& v)
{
    if (v.pbasic) return dynamic_cast<LO*>(v.pbasic);
    return v.n == -1 || v.n == 0 ? nullptr : PloFindRelative(plo, v.n);
}
LO* PloRef(LO* plo, const CRef& r)
{
    if (r.m_tagk == TAGK_S32) return r.m_n == -1 || r.m_n == 0 ? nullptr : PloFindRelative(plo, r.m_n);
    LO* pref = dynamic_cast<LO*>(r.m_pbasic);
    if (pref && plo->ploCloneOf && pref->oid > 0)
        if (LO* pown = PloFindRelative(plo, pref->oid)) return pown;
    return pref;
}
int NOf(const CRef& r) { return r.m_tagk == TAGK_F32 ? static_cast<int>(r.m_g) : r.m_tagk == TAGK_Bool ? r.m_bool : r.m_n; }
float GOf(const CRef& r) { return r.m_tagk == TAGK_S32 ? static_cast<float>(r.m_n) : r.GAsFloat(); }
int IdOf(const CRef& r)
{
    if (r.m_tagk == TAGK_S32) return r.m_n;
    if (LO* plo = dynamic_cast<LO*>(r.m_pbasic)) return plo->oid;
    return -1;
}

SHIP3* PshipFind(const LO* plo)
{
    if (!plo || !g_psw) return nullptr;
    auto it = s_mpship.find(plo);
    return it != s_mpship.end() && it->second.psw == g_psw && it->second.serial == g_psw->serial && it->second.fInit ? &it->second : nullptr;
}
SHIP3* Pship(LO* plo);
PADCTL* PpadOf(LO* plo);
void SetMode(SHIP3& s, int mode, bool trialSwap = false);
SHIP3* PshipOf(LO* plo) { return plo && FShip3(plo) ? Pship(plo) : nullptr; }

GOAL3* Pgoal(SHIP3& s) { return s.igoal >= 0 && s.igoal < int(s.agoal.size()) ? &s.agoal[size_t(s.igoal)] : nullptr; }
// orig3 0x2151A0: the last record of the mode
int IgoalForMode(const SHIP3& s, int mode)
{
    int i = -1;
    for (int j = 0; j < int(s.agoal.size()); ++j)
        if (s.agoal[size_t(j)].mode == mode) i = j;
    return i;
}

// the ships in the world (orig3: the list D_00479BEC, linked at +0x554 by the add / remove slots 25 / 24)
std::vector<SHIP3*> AshipWorld()
{
    std::vector<SHIP3*> a;
    if (!g_psw) return a;
    for (LO* plo : g_psw->mpcidaplo[CID_SHIP])
        if (plo && plo->fInWorld)
            if (SHIP3* ps = Pship(plo)) a.push_back(ps);
    return a;
}

void SetPhase(SHIP3& s, int phase);
void SetSubmode(SHIP3& s, int sub);
void SetCannonState(CANNON3& c, int state, float g)   // orig3 0x217D50
{
    c.timer = g;
    c.state = state;
    // its machine's goal (0x239CE8 SetSmaGoal): 146 off, 132 ready / armed (the use point in the world), 134 fired, 149 broken
    static const int s_agoal[5] = {146, 132, 132, 134, 149};
    if (c.psma && state >= 0 && state < 5) SetSmaGoal(c.psma, s_agoal[state]);
}

// ---- the hit points (0x2157D0 / 0x215808 / 0x215870) and the cannons the hits break (0x217F68) ----
void UpdateBrokenCannons(SHIP3& s, int side)   // orig3 0x217F68
{
    CANNON3* aother[8];
    CANNON3* abroken[8];
    int cOther = 0, cBroken = 0;
    const int c = s.ccannon[size_t(side)];
    for (int i = 0; i < c; ++i)
    {
        CANNON3& k = s.acannon[size_t(side)][size_t(i)];
        if (!k.active) continue;
        if (k.state == 4) abroken[cBroken++] = &k;
        else aother[cOther++] = &k;
    }
    if (cBroken + cOther != c || s.hpMax[size_t(side)] <= 0) return;
    const float ratio = float(s.hpMax[size_t(side)] - s.hpSave[size_t(side)]) / float(s.hpMax[size_t(side)]) / ((1.0f - s.fraction) / float(s.limit));
    int want = std::min(int(std::floor(ratio)), s.limit);
    int a = want - cBroken;
    int b = (c - want) - cOther;
    while (a > 0 && cOther > 0)
    {
        const int pick = NRandInRange(0, cOther - 1);
        --a;
        SetCannonState(*aother[pick], 4, 3.4028235e38f);
        for (int j = pick; j < cOther - 1; ++j) aother[j] = aother[j + 1];
        --cOther;
    }
    const int st = s.mode == 1 || s.mode == 4 ? 1 : 0;
    while (b > 0 && cBroken > 0)
    {
        const int pick = NRandInRange(0, cBroken - 1);
        --b;
        SetCannonState(*abroken[pick], st, 3.4028235e38f);
        for (int j = pick; j < cBroken - 1; ++j) abroken[j] = abroken[j + 1];
        --cBroken;
    }
}
void SetHp(SHIP3& s, int a, int b)   // 0x2157D0
{
    s.hp[0] = std::min(a, s.hpMax[0]);
    s.hp[1] = std::min(b, s.hpMax[1]);
}
void SetHpSave(SHIP3& s, int a, int b)   // 0x215808
{
    s.hpSave[0] = std::min(a, s.hpMax[0]);
    s.hpSave[1] = std::min(b, s.hpMax[1]);
    UpdateBrokenCannons(s, 0);
    UpdateBrokenCannons(s, 1);
}
void SetHpMax(SHIP3& s, int a, int b)   // 0x215870
{
    s.hpMax = {a, b};
    for (int i = 0; i < 2; ++i)
    {
        s.hp[size_t(i)] = std::min(s.hp[size_t(i)], s.hpMax[size_t(i)]);
        s.hpSave[size_t(i)] = std::min(s.hpSave[size_t(i)], s.hpMax[size_t(i)]);
    }
    UpdateBrokenCannons(s, 0);
    UpdateBrokenCannons(s, 1);
}

// ---- the power-ups (0x215388 / 0x2155F0): 0x3E / 0x3F / 0x42 timed, 0x40 repairs the weaker side, 0x41 restaggers ----
void SetType(SHIP3& s, int type)
{
    if (type == s.type) return;
    s.type = type;
    s.tType = g_clock.t;
    switch (type)
    {
    case 0x3E: case 0x3F: case 0x42: s.durType = 60.0f; break;
    case 0x40:
    {
        s.durType = -1.0f;
        int best = 0, lowest = s.hpMax[0];
        for (int k = 0; k < 2; ++k)
            if (s.hp[size_t(k)] < lowest) lowest = s.hp[size_t(k)], best = k;
        s.hp[size_t(best)] = std::min(s.hpMax[size_t(best)], s.hp[size_t(best)] + int(float(s.hpMax[size_t(best)]) * 0.2f));
        break;
    }
    case 0x41: s.durType = 60.0f; break;   // (the armed cannons' times re-interpolated: not needed, they fire by +0x500 next)
    default: s.durType = -1.0f; break;
    }
}

// ---- the options ----
void ApplyOption(SHIP3& s, int eopid, const std::vector<CRef>& a);

void AddGoal(SHIP3& s, int mode)   // 0x215160
{
    if (s.agoal.size() >= 4) return;
    GOAL3 g;
    g.mode = mode;
    s.agoal.push_back(g);
    s.igoal = int(s.agoal.size()) - 1;
}
void AddCannon(SHIP3& s, int side, int idCannon, int idMuzzle, int idAnim)   // 0x217F10 (resolved at 0x2181D0)
{
    if (side < 0 || side > 1 || s.ccannon[size_t(side)] >= 6) return;
    CANNON3& c = s.acannon[size_t(side)][size_t(s.ccannon[size_t(side)]++)];
    c = CANNON3{};
    c.idCannon = idCannon;
    c.idMuzzle = idMuzzle;
    c.idAnim = idAnim;
}
bool FLoInTree(const LO* plo, const LO* root)
{
    for (const LO* p = plo; p; p = p->paloParent)
        if (p == root) return true;
    return false;
}
LO* PloInTree(LO* root, int oid)
{
    ALO* pa = dynamic_cast<ALO*>(root);
    if (!pa) return nullptr;
    for (LO* ch : pa->aploChild)
    {
        if (!ch) continue;
        if (ch->oid == oid || ch->oidInstance == oid) return ch;
        if (LO* q = PloInTree(ch, oid)) return q;
    }
    return nullptr;
}
// orig3 0x2181D0: a cannon's ids to objects (the cannon an ALO, the muzzle its child of class 3, the animation its
// class 0x84 child): none: the slot cleared
void ResolveCannons(SHIP3& s)
{
    for (int side = 0; side < 2; ++side)
        for (int i = 0; i < s.ccannon[size_t(side)]; ++i)
        {
            CANNON3& c = s.acannon[size_t(side)][size_t(i)];
            if (c.cannon) continue;
            LO* pcannon = c.idCannon != -1 ? PloFindRelative(s.palo, c.idCannon) : nullptr;
            // (a copied ship (the duel's 51380 / 51381: copies of 44092): the lookup can give the template's cannon or another
            // copy's; the ship's own one of that id (in its tree) is its cannon, else the Galleon Duel's characters walked to
            // and used the other ship's cannons)
            if (pcannon && !FLoInTree(pcannon, s.palo))
            {
                if (LO* pown = PloInTree(s.palo, c.idCannon)) pcannon = pown;
            }
            LO* pmuzzle = pcannon ? PloFindRelative(pcannon, c.idMuzzle) : nullptr;
            LO* panim = pcannon && c.idAnim != -1 ? PloFindRelative(pcannon, c.idAnim) : nullptr;
            if (pcannon && pmuzzle)
            {
                c.cannon = pcannon;
                c.muzzle = pmuzzle;
                c.anim = panim;
                c.active = 1;
                if (SM* psm = dynamic_cast<SM*>(panim); psm && FIsLoDerivedFrom(pcannon, S3CID(0x30)))
                    c.psma = PsmaApplySm(psm, static_cast<ALO*>(pcannon), -1, 0);   // 0x23AAE8
            }
            else if (NPrint()) std::printf("ship3: %d cannon %d/%d (%d %d %d) not resolved\n", s.palo->oid, side, i, c.idCannon, c.idMuzzle, c.idAnim);
        }
}

std::vector<CRef> ArefFromOpt(const OPT& o)
{
    std::vector<CRef> a;
    auto one = [&](const OPTVAL& v) {
        CRef r;
        if (v.pbasic) r.SetBasic(v.pbasic);
        else if (v.tagk == TAGK_F32 || v.k == 1) r.SetF32(v.ag[0]);
        else r.SetS32(v.n);
        a.push_back(r);
    };
    for (const OPTVAL& v : o.aval)
    {
        if (!v.alist.empty())
            for (const OPTVAL& w : v.alist) one(w);
        else one(v);
    }
    return a;
}

// a loaded option replayed at the record's init (the original applied them at the load, in this order)
void ApplyLoaded(SHIP3& s, const OPT& o)
{
    if (o.aval.empty() && o.eopid != 1961 && o.eopid != 1995 && o.eopid != 1996) return;
    const OPTVAL v = o.aval.empty() ? OPTVAL{} : o.aval[0];
    auto pv = [&]() { return PloOpt(s.palo, v); };
    GOAL3* pg = Pgoal(s);
    switch (o.eopid)
    {
    case 1954: AddGoal(s, v.n); break;
    case 1955: if (pg) pg->speed = v.ag[0]; break;
    case 1956: if (pg) pg->accel = v.ag[0]; break;
    case 1957: if (pg) pg->sway = v.ag[0]; break;
    case 1958: if (pg) pg->smpSway = {v.ag[0], v.ag[1], v.ag[2]}; break;
    case 1959: if (pg) pg->rudderMax = v.ag[0]; break;
    case 1960: if (pg) pg->smp = {v.ag[0], v.ag[1], v.ag[2]}; break;
    case 1961: s.igoal = -1; break;
    case 1962: s.child = pv(); break;
    case 1972: s.side = v.n; break;
    case 1973: s.mode = v.n; break;   // (the load's value: the mode is entered at the reset 0x215640 through the phase)
    case 1974: s.phase = v.n; break;
    case 1975: s.group = v.n; break;
    case 1976: s.groupOwner = v.n; break;
    case 1977: s.nav = pv(); break;
    case 1978: s.owner = pv(); break;
    case 1979: s.length = v.ag[0]; break;
    case 1980: s.balls = pv(); break;
    case 1981: s.step = v.ag[0]; break;
    case 1982: s.range = v.ag[0]; break;
    case 1983: s.limit = v.n; break;
    case 1984: s.fraction = v.ag[0]; break;
    case 1985: s.anim = pv(); break;
    case 1986: s.flight = {v.ag[0], v.ag[1], v.ag[2]}; break;
    case 1987: s.yawA = v.ag[0]; s.yawB = v.ag[1]; break;
    case 1988: s.tilt = {v.ag[0], v.ag[1]}; break;
    case 1990: s.targetGroup = v.n; break;
    case 1991: s.current = pv(); break;
    case 1992: s.outer = v.ag[0]; break;
    case 1993: s.inner = v.ag[0]; break;
    case 1994: s.fx = pv(); break;
    case 1998: s.delayFire = {v.ag[0], v.ag[1]}; break;
    case 1999: s.delayType = {v.ag[0], v.ag[1]}; break;
    case 2001: s.focus = pv(); break;
    case 2002: s.mapScreen = pv(); break;
    case 2003: s.partner = pv(); break;
    case 2004: s.threshold = v.ag[0]; break;
    case 2007: s.patrol = pv(); break;
    case 2008: s.reward2 = {v.ag[0], v.ag[1]}; break;
    case 2009: s.reward3 = {v.ag[0], v.ag[1]}; break;
    case 2010: s.busy = v.n; break;
    case 2011: s.n54C = v.n; break;
    case 2012: s.sink = v.ag[0]; break;
    case 2015: s.resourceId = v.n; break;
    case 2016: s.shape = pv(); break;
    case 2013: if (s.acidCollide.size() < 4) s.acidCollide.push_back(v.n); break;
    case 2014: if (s.aoidCollide.size() < 4) s.aoidCollide.push_back(v.n); break;
    default:
        // the methods with several arguments (1963..1971 the hit points, 1989 a cannon, 2000 the speed table)
        ApplyOption(s, o.eopid, ArefFromOpt(o));
        break;
    }
}

// a script's setter / method (and the loaded methods)
void ApplyOption(SHIP3& s, int eopid, const std::vector<CRef>& a)
{
    auto n = [&](size_t i) { return i < a.size() ? NOf(a[i]) : 0; };
    auto g = [&](size_t i) { return i < a.size() ? GOf(a[i]) : 0.0f; };
    auto obj = [&](size_t i) { return i < a.size() ? PloRef(s.palo, a[i]) : nullptr; };
    GOAL3* pg = Pgoal(s);
    switch (eopid)
    {
    case 1954: AddGoal(s, n(0)); break;
    case 1955: if (pg) pg->speed = g(0); break;
    case 1956: if (pg) pg->accel = g(0); break;
    case 1957: if (pg) pg->sway = g(0); break;
    case 1959: if (pg) pg->rudderMax = g(0); break;
    case 1961: s.igoal = -1; break;
    case 1962: s.child = obj(0); break;
    case 1964: case 1965: SetHp(s, n(0), n(1)); break;
    case 1967: case 1968: SetHpMax(s, n(0), n(1)); break;
    case 1970: case 1971: SetHpSave(s, n(0), n(1)); break;
    case 1973: SetMode(s, n(0)); break;
    case 1974: SetPhase(s, n(0)); break;
    case 1975: s.group = n(0); break;
    case 1976: s.groupOwner = n(0); break;
    case 1977: s.nav = obj(0); break;
    case 1978: s.owner = obj(0); break;
    case 1979: s.length = g(0); break;
    case 1980: s.balls = obj(0); break;
    case 1981: s.step = g(0); break;
    case 1982: s.range = g(0); break;
    case 1983: s.limit = n(0); break;
    case 1984: s.fraction = g(0); break;
    case 1989:
        if (a.size() >= 4) AddCannon(s, n(0), IdOf(a[1]), IdOf(a[2]), IdOf(a[3]));
        if (s.fInit) ResolveCannons(s);
        break;
    case 1990: s.targetGroup = n(0); break;
    case 1991: s.current = obj(0); break;
    case 1992: s.outer = g(0); break;
    case 1993: s.inner = g(0); break;
    case 1994: s.fx = obj(0); break;
    case 2000:
        // 0x218FC8: the speed by the wind's angle (up to 13)
    {
        // (the argument is a list of floats, or the floats themselves: 0x24B330 gathers up to 13)
        std::vector<float> ag;
        for (const CRef& r : a)
        {
            if (r.m_ppair)
                for (const CPair* pp = r.m_ppair.get(); pp; pp = pp->m_ppairNext.get()) ag.push_back(GOf(pp->m_ref));
            else ag.push_back(GOf(r));
        }
        if (ag.empty()) break;
        s.cspeed = 0;
        for (size_t i = 0; i < ag.size() && i < 13; ++i) s.aspeed[i] = ag[i], ++s.cspeed;
        if (NPrint()) std::printf("ship3: %d speed table set (%d entries, first %.2f)\n", s.palo->oid, s.cspeed, s.aspeed[0]);
    }
        break;
    case 2001: s.focus = obj(0); break;
    case 2002: s.mapScreen = obj(0); break;
    case 2003: s.partner = obj(0); break;
    case 2004: s.threshold = g(0); break;
    case 2007: s.patrol = obj(0); break;
    case 2010: s.busy = n(0); break;
    case 2011: s.n54C = n(0); break;
    case 2012: s.sink = g(0); break;
    default: break;
    }
}

// orig3 0x2139D0 (the defaults) and the post-load 0x213C90 (the cannons resolved) with the loaded options
void InitShip(SHIP3& s)
{
    for (const OPT& o : s.palo->aopt)
        if (o.eopid >= 1954 && o.eopid <= 2016) ApplyLoaded(s, o);
    // the SO's hit points as loaded (EOPIDs 1967 / 1968 set the maximum; the current from it)
    ResolveCannons(s);
    // (0x213C90's end: the resource entry, the first collision entry with the tag of EOPID 2015 (0x23F3B8), +0x560, is
    // flagged 0x10000 (the entry's bit 48): it is left out of the pairwise contacts and collides only through the own
    // contacts, slot 63 0x215008 below; SLY3_SHIPRESOURCE0=1: as before)
    s.psoeResource = nullptr;
    if (s.resourceId != -1 && !std::getenv("SLY3_SHIPRESOURCE0"))
        for (SOE& e : s.palo->asoe)
            if (e.tag == s.resourceId)
            {
                s.psoeResource = &e;
                e.f48 = true;
                break;
            }
    if (SM* psm = dynamic_cast<SM*>(s.anim)) s.psmaShip = PsmaApplySm(psm, s.palo, -1, 0);
    for (const auto& transform : s.palo->axf)
    {
        // PAL 0x214164 / USA 0x213D04: tag 0x78F is the joint that lets the hull heel independently.
        if (transform->kind != 6 || transform->tag != 0x78F) continue;
        // A cloned transform can already own a copy of the position controller.
        for (CTRL* ctrl = transform->pctrlFirst; ctrl; ctrl = ctrl->pnext)
            if (auto* position = dynamic_cast<CTRLPOS*>(ctrl); position && position->prio == 1 && position->mode == XFM_Seek && position->state == 2)
            {
                s.heelController = position;
                break;
            }
        if (!s.heelController) s.heelController = PctrlNewPos(s.palo, transform.get(), 1, XFM_Seek, 2, glm::vec4(0.0f));
        break;
    }
    s.hp = s.hpMax;
    s.hpSave = s.hpMax;
    s.fInit = true;
    if (NPrint())
    {
        std::printf("ship3: %d (%p) parent %d (%p) root %p\n", s.palo->oid, (void*)s.palo, s.palo->paloParent ? s.palo->paloParent->oid : -1, (void*)s.palo->paloParent, (void*)PloRoot(s.palo));
        std::printf("ship3: %d init: mode %d phase %d group %d/%d owner %d goals %zu length %.0f range %.0f outer %.0f inner %.0f hp %d/%d balls %d nav %d patrol %d "
                    "cannons %d + %d target group %d\n", s.palo->oid, s.mode, s.phase, s.group, s.groupOwner, s.owner ? s.owner->oid : -1, s.agoal.size(), s.length, s.range,
                    s.outer, s.inner, s.hpMax[0], s.hpMax[1], s.balls ? s.balls->oid : -1, s.nav ? s.nav->oid : -1, s.patrol ? s.patrol->oid : -1, s.ccannon[0], s.ccannon[1],
                    s.targetGroup);
        if (s.shape) std::printf("ship3: %d   outline %d (cid 0x%X)\n", s.palo->oid, s.shape->oid, unsigned(s.shape->Cid()));
        if (s.heelController) std::printf("ship3: %d   hull heel joint %d\n", s.palo->oid, s.heelController->pxf->tag);
        std::printf("ship3: %d   collides with cids", s.palo->oid);
        for (int c : s.acidCollide) std::printf(" 0x%X", c);
        std::printf(", oids");
        for (int o : s.aoidCollide) std::printf(" %d", o);
        std::printf("\n");
        std::printf("ship3: %d   speed table (%d):", s.palo->oid, s.cspeed);
        for (int i = 0; i < s.cspeed; ++i) std::printf(" %.2f", s.aspeed[size_t(i)]);
        std::printf("\n");
        for (const GOAL3& g : s.agoal)
            std::printf("ship3: %d   goal mode %d speed %.0f accel %.0f rudder %.3f smp %.2f %.2f %.2f sway %.2f\n", s.palo->oid, g.mode, g.speed, g.accel, g.rudderMax, g.smp.svFast,
                        g.smp.svSlow, g.smp.dtFast, g.sway);
        if (NPrint() >= 4)
        {
            std::function<void(LO*, int)> dump = [&](LO* p, int depth) {
                if (depth > 3) return;
                if (ALO* pa = dynamic_cast<ALO*>(p))
                    for (LO* c : pa->aploChild)
                    {
                        std::printf("ship3: %d %*schild %d cid 0x%X opts %zu:", s.palo->oid, depth * 2, "", c->oid, unsigned(c->Cid()), c->aopt.size());
                        if (c->Cid() == 0x61) for (const OPT& o : c->aopt) for (const OPTVAL& v : o.aval) std::printf(" %d=%d", o.eopid, v.n);
                        std::printf("\n");
                        dump(c, depth + 1);
                    }
            };
            dump(s.palo, 0);
        }
        if (NPrint() >= 3)
            for (const OPT& o : s.palo->aopt)
                if (o.eopid >= 1954 && o.eopid <= 2016)
                {
                    std::printf("ship3: %d   opt %d:", s.palo->oid, o.eopid);
                    for (const OPTVAL& v : o.aval) std::printf(" [k %d n %d g %.3f %.3f %.3f list %zu]", v.k, v.n, v.ag[0], v.ag[1], v.ag[2], v.alist.size());
                    std::printf("\n");
                }
    }
}

SHIP3* Pship(LO* plo)
{
    if (!plo || !g_psw || !FShip3(plo)) return nullptr;
    auto it = s_mpship.find(plo);
    if (it != s_mpship.end() && it->second.psw == g_psw && it->second.serial == g_psw->serial && it->second.fInit) return &it->second;
    if (!g_psw->fNavReady) return nullptr;   // (not during the load: the loaded options are replayed at the init)
    // orig3 0x213988 (the init's): the battle manager, the global object 1943 of class 0x9B (0x150690 = PloNew)
    if (!PloFindSwObjectByOid(g_psw, 1943))
    {
        try { PloNew(0x9B, g_psw, nullptr, 1943, -1); }
        catch (const std::exception& e) { if (NPrint()) std::printf("ship3: no battle manager: %s\n", e.what()); }
    }
    SHIP3& s = s_mpship[plo];
    s = SHIP3{};
    s.palo = static_cast<ALO*>(plo);
    s.psw = g_psw;
    s.serial = g_psw->serial;
    InitShip(s);
    // (natively made after the load: the reset (vt slot 31) and the pad's enable (slot 83) the original ran then)
    void ResetShipRecord(SHIP3&);
    ResetShipRecord(s);
    if (PpadOf(s.palo)) SetMode(s, 2);
    return &s;
}

// ---- the input (orig3: the input interface +0x134 of the ship, or of its character in phase 1) ----
PADCTL* PpadOf(LO* plo)
{
    PADCTL* ppad = plo ? PpadctlOfSo3(plo) : nullptr;
    return ppad && ppad->nControl == 1 ? ppad : nullptr;
}
PADCTL* PpadSteer(SHIP3& s)
{
    switch (s.mode)
    {
    case 2: return PpadOf(s.palo);
    case 4: return s.phase == 1 ? PpadOf(s.owner) : PpadOf(s.palo);
    default: return nullptr;
    }
}

// ---- the modes (orig3 0x2159D8) and phases (0x215F10) ----
void SetPhase(SHIP3& s, int phase)
{
    if (s.phase == phase) return;
    s.phase = phase;
    if (NPrint()) std::printf("ship3: %d phase %d (t %.2f)\n", s.palo->oid, phase, g_clock.t);
    // 0: the ship takes its character's pad; 1: the character the ship's (0x1F4B00: SW's player rows)
    // (PC, split screen: the ship of seat i >= 1 (split3's player i) gives that seat to its character, view i follows it)
    int iseat = -1;
    if (g_psw && split3::FActive())
        for (int i = 1; i < 4; ++i)
            if (split3::PloPlayer(g_psw, i) == (phase == 0 ? s.owner : s.palo)) iseat = i;
    switch (phase)
    {
    case 0:
        if (iseat >= 1) split3::SetPlayerCharacter(g_psw, iseat, s.palo), split3::GivePlayerObject(g_psw, iseat, s.palo);
        else if (s.owner && g_psw && PloPoCurrent(g_psw) == s.owner) EnablePo(g_psw, s.palo, 1);
        break;
    case 1:
        if (iseat >= 1 && s.owner) split3::SetPlayerCharacter(g_psw, iseat, s.owner), split3::GivePlayerObject(g_psw, iseat, s.owner);
        else if (s.owner && g_psw && PloPoCurrent(g_psw) == s.palo) EnablePo(g_psw, s.owner, 1);
        break;
    default: break;
    }
}

// Retail 0x219210: the ship and the first three job markers use the world's chart bounds (EOPIDs 995 and 996).
void ShowShipMap(SHIP3& s)
{
    ShowScreenObj(s.mapScreen, -1);
    if (!g_psw) return;

    std::array<LM, 2> bounds{};
    for (const OPT& option : g_psw->aoptSw)
        if ((option.eopid == 995 || option.eopid == 996) && !option.aval.empty())
            bounds[option.eopid - 995] = {option.aval[0].ag[0], option.aval[0].ag[1]};

    const auto project = [](float position, const LM& range, float low, float high, float extent) {
        const float width = range.gMax - range.gMin;
        const float fraction = width != 0.0f ? (position - range.gMin) / width : 0.0f;
        return extent * std::clamp(fraction, low, high);
    };
    const auto pointOnMap = [&](LO* object) {
        const glm::vec3 position = PosOf(object);
        return glm::vec2(project(position.x, bounds[0], 0.0390625f, 0.9609375f, 640.0f),
                         project(-position.y, bounds[1], 0.075f, 0.92500007f, 480.0f));
    };

    constexpr int playerPart = 0x3EB;
    const glm::vec2 ship = pointOnMap(s.palo);
    const float heading = Heading(s.palo);
    const float c = std::cos(heading), sn = std::sin(heading);
    SetScreenObjPartMatrix(s.mapScreen, playerPart, {c, -sn, sn, c, ship.x, ship.y});

    constexpr std::array<int, 3> markerParts{0x3EC, 0x3ED, 0x3EE};
    size_t index = 0;
    // PAL 0x219768 requests Sly 3 MARKER (0x78). 0x78 in Sly 2 is a guard action.
    for (LO* marker : g_psw->mpcidaplo[S3CID(0x6B)])
    {
        if (!marker || !marker->fInWorld || marker->fRemoved) continue;
        const int part = markerParts[index++];
        const glm::vec2 point = pointOnMap(marker);
        SelectScreenObjPart(s.mapScreen, part);
        SetScreenObjPartMatrix(s.mapScreen, part, {1.0f, 0.0f, 0.0f, 1.0f, point.x, point.y});
        if (index == markerParts.size()) break;
    }
    if (NPrint()) std::printf("ship3: %d map %d at %.1f %.1f with %zu markers (visible %d)\n",
                              s.palo->oid, s.mapScreen->oid, ship.x, ship.y, index, FScreenObjVisible(s.mapScreen));
    for (; index < markerParts.size(); ++index)
        SetScreenObjPartMatrix(s.mapScreen, markerParts[index], {});
}

void SetMode(SHIP3& s, int mode, bool trialSwap)
{
    if (s.mode == mode) return;
    ALO* palo = s.palo;
    if (NPrint()) std::printf("ship3: %d mode %d -> %d (phase %d, t %.2f)\n", palo->oid, s.mode, mode, s.phase, g_clock.t);
    // (0x1F47C8 / 0x273E48: the sailing camera's zone +0x444 forced on while sailing or on the map (modes 2 / 3), off
    // otherwise: the post-load's entry 0x213C90 for the player's ships)
    if (s.focus && s.phase != 2)
    {
        const bool fWas = s.mode == 2 || s.mode == 3, fIs = mode == 2 || mode == 3;
        if (fWas != fIs || s.mode == -1) SetZoneForced(s.focus, fIs ? 1 : 0);
    }
    if (s.mode == 3 && s.mapScreen) HideScreenObj(s.mapScreen);
    s.mode = mode;
    s.tMode = g_clock.t;
    s.igoal = IgoalForMode(s, mode);
    if (s.phase != 2)
    {
        if (mode == 2) SetPhase(s, 0);
        else if (mode == 4) SetPhase(s, 1);
        else SetPhase(s, -1);
    }
    if (mode == 3 && s.mapScreen) ShowShipMap(s);
    s.rudder = 0.0f;
    switch (mode)
    {
    case 0: case 1: case 6:
        SetAloVelocityTo(palo, glm::vec3(0.0f));
        SetAloAngVelocityTo(palo, glm::vec3(0.0f));
        break;
    case 5:
        for (int i = 0; i < 2; ++i)
            for (int j = 0; j < s.ccannon[size_t(i)]; ++j) SetCannonState(s.acannon[size_t(i)][size_t(j)], 4, 3.4028235e38f);
        break;
    case 7:
        s.fFaded = false;
        Broadcast3(s.phase == 2 ? 0x10 : 0xC, palo);   // (0x1854C8: a computer's ship sunk 0x10, the player's 0xC)
        break;
    default: break;
    }
    switch (mode)
    {
    case 2: case 3: case 4: case 5:
        if (std::getenv("SLY3_SHIPNOXF")) break;
        if (XF* pxf = PxfPos(palo); pxf && !FXfModeVelocity(pxf->mode)) SetXfMode(palo, pxf, 2);
        if (XF* pxf = PxfRot(palo); pxf && !FXfModeVelocity(pxf->mode)) SetXfMode(palo, pxf, 2);
        SetAloCnstrAng(palo, 4);
        SetAloCnstrLin(palo, 5);
        WakeAlo(palo);
        break;
    default:
        SetAloCnstrAng(palo, 1);
        SetAloCnstrLin(palo, 1);
        break;
    }
    // Keep the normal sail rig and manual pad hand-off in a free trial. The
    // narrative transition to 1949 would stage a crew and move the hero to
    // 44236 instead of releasing the wheel at the actor's current position.
    if (trialSwap) return;
    for (int i = 0; i < 2; ++i)
        for (int j = 0; j < s.ccannon[size_t(i)]; ++j)
        {
            // Opening or closing the chart must not reset a trial's reload timers.
            if (s.fSeaTrial && s.fTrialHelmPrepared && (mode == 2 || mode == 3)) continue;
            CANNON3& c = s.acannon[size_t(i)][size_t(j)];
            if (mode == 1 || mode == 4) { if (c.state == 0) SetCannonState(c, 1, 3.4028235e38f); }
            else if (c.state != 4) SetCannonState(c, 0, 3.4028235e38f);
        }
    // the ship's machine (its sails / the sinking): 0x239DB8 SeekSma(+0x414, D_00325BC0[mode])
    static const int s_agoalShip[8] = {146, 1946, 1947, 1948, 1949, 1950, 1951, 149};
    // (natively the machine's transitions take frames: a player's ship told to sail and to fight in the same frame (the
    // Galleon Duel's round start: option 983 then method 2019) would seek the battle state 1949 without arriving at the
    // sailing one 1947, whose arrival puts the character at the helm (SCPT 44238) and makes 1949's put him on the deck
    // (SCPT 44240's 2162 = "came from 1947"): the sailing state is reached first)
    if (s.psmaShip && mode == 4 && s.phase != 2 && OidSmaCur(s.psmaShip) != 1947 && OidSmaGoal(s.psmaShip) == 1947) SnapSmaGoal(s.psmaShip, 1947);
    if (s.psmaShip && mode >= 0 && mode < 8) SeekSma(s.psmaShip, s_agoalShip[mode]);
}

void UpdateShipMapInput(SHIP3& s)
{
    // The chart's screen object pauses the simulation. Its buttons still close it on the real-time pass.
    PADCTL* pad = PpadOf(s.palo);
    if (!pad || GrfPadctlTakePressed(pad, 0x6F0, 0.1f)) SetMode(s, 2);
}

// orig3 0x2171E8: the computer's sailing submode (0 the patrol curve, 1 back to it, 2 chase, 3 broadside, 4 back on the mesh)
void PlanRoute(SHIP3& s, const glm::vec3& from, const glm::vec3& to);
void SetSubmode(SHIP3& s, int sub)
{
    if (s.submode == sub) return;
    s.submode = sub;
    s.tSubmode = g_clock.t;
    if (sub == 2 || sub == 4) s.route.clear();
    if (sub == 0)
    {
        if (const CRV* pcrv = s.patrol ? PcrvFromLo(s.patrol) : nullptr)
        {
            glm::vec3 pos, dir;
            float gN, sN;
            NearestCrvAll(pcrv, PosOf(s.palo), &pos, &dir, &gN, &sN, nullptr);
            s.routeS = sN;
        }
    }
    else if (sub == 1)
    {
        glm::vec3 to = PosOf(s.palo);
        if (const CRV* pcrv = s.patrol ? PcrvFromLo(s.patrol) : nullptr)
        {
            glm::vec3 dir;
            float gN, sN;
            NearestCrvAll(pcrv, PosOf(s.palo), &to, &dir, &gN, &sN, nullptr);
        }
        PlanRoute(s, PosOf(s.palo), to);
    }
}

const NAVREGION* PregNav(SHIP3& s);

// PAL 0x217788 checks the full segment against the ship's water mesh first.
// Only a crossing of its boundary needs the 16-point search (0x1ECB00).
void PlanRoute(SHIP3& s, const glm::vec3& from, const glm::vec3& to)
{
    const NAVREGION* preg = PregNav(s);
    s.routeTarget = to;
    s.route.clear();
    if (preg && FNavBlocked(preg, from, to, 0))
    {
        glm::vec4 points[16];
        const int count = CposNavPath(preg, from, to, 16, points);
        if (count >= 2)
            for (int i = 0; i < count; ++i) s.route.emplace_back(points[i]);
        if (NPrint() >= 2)
            std::printf("ship3: %d water route %d points from %.0f %.0f to %.0f %.0f\n",
                        s.palo->oid, count, from.x, from.y, to.x, to.y);
    }
    if (s.route.empty()) s.route = {from, to};
    const float z = PosOf(s.palo).z;
    for (glm::vec3& p : s.route) p.z = z;
    s.routeS = 0.0f;
}

// ---- the motion (orig3 0x216020) ----
float WindHeading()
{
    // SW +0x4E48 (EOPID 997): the wind's heading
    static SW* s_psw = nullptr;
    static uint32_t s_serial = 0;
    static float s_rad = 0.0f;
    if (s_psw != g_psw || (g_psw && s_serial != g_psw->serial))
    {
        s_psw = g_psw;
        s_serial = g_psw ? g_psw->serial : 0;
        s_rad = 0.0f;
        if (g_psw)
            for (const OPT& o : g_psw->aoptSw)
                if (o.eopid == 997 && !o.aval.empty()) s_rad = o.aval[0].ag[0];
    }
    return s_rad;
}
// 0x219000: the heading against the wind (0: running before it)
float WindAngle(SHIP3& s) { return RadNormalize(Heading(s.palo) - (WindHeading() + kPi)); }
// 0x219058: the speed factor at |angle| / pi
float SpeedFactor(const SHIP3& s, float angle)
{
    const int last = std::max(1, s.cspeed - 1);
    const float u = std::clamp(std::fabs(angle) * 0.31830987f, 0.0f, 1.0f);
    const float step = 1.0f / float(last);
    const int i = std::min(int(u * float(last)), last);
    const int j = std::min(i + 1, last);
    const float f = (u - float(i) * step) / step;
    return (1.0f - f) * s.aspeed[size_t(i)] + f * s.aspeed[size_t(j)];
}

void StartBattleNear(SHIP3& s);   // 0x21A068 (the manager)
bool FBattleOn();

// Only the free-sailing player owns this helm. Keep native mission controls and AI independent.
bool FManualHelm(const SHIP3& s)
{
    return s.fSeaTrial && !s.fAuto && s.mode == 2 && s.phase == 0 &&
           sly3::FModTestWorld(g_psw) && PloPoCurrent(g_psw) == s.palo;
}

float HelmAxis(float axis)
{
    // Match the camera-independent stick and keyboard axes, allowing for stick drift.
    return std::copysign(std::clamp((std::abs(axis) - 0.13f) / 0.87f, 0.0f, 1.0f), axis);
}

// The original shoulders remain authoritative. At the helm the left stick
// is free, unlike on deck where it moves the player between the cannons.
constexpr float RudderInput(unsigned shoulders, float stick)
{
    if (shoulders & 3u) return float(int(shoulders & 1u) - int((shoulders >> 1) & 1u));
    return -stick;
}

static_assert(RudderInput(0, -1) == 1 && RudderInput(0, 1) == -1);
static_assert(RudderInput(1, 1) == 1 && RudderInput(2, -1) == -1);
static_assert(RudderInput(3, 1) == 0 && RudderInput(0, 0) == 0);

// orig3 0x216350: the pad's steering (mode 2: the ship's input; mode 4: its character's)
void SteerByPad(SHIP3& s)
{
    PADCTL* ppad = PpadSteer(s);
    if (FManualHelm(s))
    {
        // The native map consumes several face buttons and both clicks. The mod owns its chart.
        float dir = 0.0f;
        if (ppad)
        {
            dir = RudderInput(ppad->grfbtn, HelmAxis(g_joy.xLeft));
        }
        const float response = !dir || dir * s.rudder < 0.0f ? 9.0f : 5.5f;
        s.rudder += (dir - s.rudder) * (1.0f - std::exp(-response * g_clock.dt));
        if (s.type != -1 && s.durType >= 0.0f && g_clock.t - s.tType > s.durType) SetType(s, -1);
        return;
    }
    if (s.mode == 2)
    {
        if (ppad && GrfPadctlTakePressed(ppad, 0x6D0, 0.1f) && s.mapScreen)
        {
            SetMode(s, 3);
            return;
        }
        bool fFound = false;
        const float outerSq = s.outer * s.outer, innerSq = s.inner * s.inner;
        for (SHIP3* po : AshipWorld())
        {
            if (po == &s || po->mode == 7) continue;
            const glm::vec3 d = PosOf(s.palo) - PosOf(po->palo);
            const float dd = d.x * d.x + d.y * d.y;
            if (outerSq < dd) continue;
            if (dd < innerSq || (ppad && GrfPadctlTakePressed(ppad, 0x20, 0.1f)))
            {
                fFound = true;
                break;
            }
        }
        if (fFound && !s.fSeaTrial && !FBattleOn()) StartBattleNear(s);
    }
    // A close encounter above may have transferred the pad to the deck.
    // PADCTL.x belongs to this seat and already respects pause and input locks.
    ppad = PpadSteer(s);
    const bool atHelm = ppad && s.mode == 2 && s.phase == 0 && !s.fAuto;
    const float dir = RudderInput(GrfShipSteer3(s.palo), atHelm ? HelmAxis(ppad->x) : 0.f);
    if (dir != 0.f) WakeAlo(s.palo);
    GOAL3* pg = Pgoal(s);
    if (!pg) return;
    SMP smp = pg->smp;
    const float gain = pg->rudderMax;
    if (dir != 0.0f)
    {
        const glm::vec3 w = VecToLocal(s.palo, AngVelAlo(s.palo));
        if (w.z * dir < 0.0f) smp.svFast *= 2.5f;
    }
    else smp.svFast *= 2.5f;
    s.rudder = GSmooth(s.rudder, dir * gain, g_clock.dt, &smp, nullptr);
    if (s.type != -1 && g_clock.t - s.tType > s.durType && s.durType >= 0.0f) SetType(s, -1);   // 0x2155F0
}

// orig3 0x217470: the heading error toward a look-ahead point on a curve (dir 0: backwards); the route's
// parameter updated
float SteerAlongPoints(SHIP3& s, const std::vector<glm::vec3>& apos, int dir)
{
    const glm::vec3 pos = PosOf(s.palo);
    if (apos.size() < 2) return 0.0f;
    // the nearest point on the polyline and its tangent
    float best = 3.4e38f, sBest = 0.0f, sAcc = 0.0f;
    glm::vec3 ptBest = apos[0], tanBest(1.0f, 0.0f, 0.0f);
    for (size_t i = 0; i + 1 < apos.size(); ++i)
    {
        const glm::vec3 a = apos[i], b = apos[i + 1];
        const glm::vec3 ab = b - a;
        const float l = glm::length(ab);
        if (l < 1e-4f) continue;
        const float t = std::clamp(glm::dot(pos - a, ab) / (l * l), 0.0f, 1.0f);
        const glm::vec3 p = a + ab * t;
        const float d = glm::length(pos - p);
        if (d < best) best = d, ptBest = p, tanBest = ab / l, sBest = sAcc + t * l;
        sAcc += l;
    }
    s.routeS = sBest;
    glm::vec3 tan = dir ? tanBest : -tanBest;
    const float look = s.length * 1.5f;
    const float ahead = std::clamp(look - LenXY(pos - ptBest), 0.0f, look);
    glm::vec3 to = ptBest + tan * ahead - pos;
    const float l = glm::length(to);
    const glm::vec3 d = l < 1e-4f ? tan : to / l;
    return RadNormalize(Atan2Of(d) - Heading(s.palo));
}
float SteerAlongCurve(SHIP3& s, LO* pcurve, int dir)
{
    const CRV* pcrv = pcurve ? PcrvFromLo(pcurve) : nullptr;
    if (!pcrv) return 0.0f;
    const glm::vec3 pos = PosOf(s.palo);
    glm::vec3 pt, tan;
    float gN, sN;
    NearestCrvS(pcrv, pos, s.routeS, &pt, &tan, &gN, &sN, nullptr);
    s.routeS = sN;
    if (!dir) tan = -tan;
    if (glm::length(tan) > 1e-4f) tan = glm::normalize(tan);
    const float look = s.length * 1.5f;
    const float ahead = std::clamp(look - LenXY(pos - pt), 0.0f, look);
    const glm::vec3 to = pt + tan * ahead - pos;
    const float l = glm::length(to);
    const glm::vec3 d = l < 1e-4f ? tan : to / l;
    return RadNormalize(Atan2Of(d) - Heading(s.palo));
}

const NAVREGION* PregNav(SHIP3& s)
{
    LOXMESH* pmesh = s.nav ? dynamic_cast<LOXMESH*>(s.nav) : nullptr;
    return pmesh ? PregionOfMesh(pmesh) : nullptr;
}
bool FOnNav(SHIP3& s, const glm::vec3& pos)
{
    const NAVREGION* preg = PregNav(s);
    return !preg || ItriNav(preg, pos, 0) >= 0;
}

// orig3 0x218E98: the nearest other ship that is not of this group (and, sailing, not owned by another group)
SHIP3* PshipNearest(SHIP3& s)
{
    SHIP3* pbest = nullptr;
    float best = 3.4e38f;
    for (SHIP3* po : AshipWorld())
    {
        if (po == &s) continue;
        if (s.group == po->group && s.group != 0) continue;
        if (po->groupOwner != 0 && po->groupOwner != s.group && s.mode == 2) continue;
        if (po->phase == 2 && s.phase == 2) continue;   // (+0x1B8 == 2: the computer's ships do not chase each other)
        const glm::vec3 d = PosOf(s.palo) - PosOf(po->palo);
        const float dd = glm::dot(d, d);
        if (dd < best) best = dd, pbest = po;
    }
    return pbest;
}

void ArmBroadsides(SHIP3& s);   // 0x217650
#ifdef SLY_RUNTIME_BEHAVIOR
void UpdatePatrolGuns(SHIP3& s, float dist, float& angle);
#endif

// orig3 0x216680: the computer's sailing (phase 2)
void SailByComputer(SHIP3& s)
{
    const glm::vec3 pos = PosOf(s.palo);
    s.ptarget = PshipNearest(s);
    glm::vec3 tpos = pos;
    float dist = 0.0f;
    if (s.ptarget)
    {
        tpos = PosOf(s.ptarget->palo);
        dist = LenXY(tpos - pos);
    }
#ifdef SLY_RUNTIME_BEHAVIOR
    glm::vec2 along{};
    bool onLane=false;
    if (s.fAtlasPatrol && s.mode==2) {
        namespace sea=slyforge::commands::atlasApi;
        if (s.ptarget && !sea::patrolChase(glm::vec2(pos),glm::vec2(tpos))) s.ptarget=nullptr;
        if (!s.ptarget || dist>=s.ptarget->outer) {
            onLane=sea::patrolCourse(s.lookout,glm::vec2(pos),along);
            if (onLane) SetSubmode(s,0);
        }
    }
#endif
    for (int guard = 0; guard < 8; ++guard)
    {
        const int sub = s.submode;
        switch (sub)
        {
        case 0:
            if (s.ptarget && s.ptarget->phase != 2 && dist < s.ptarget->outer) SetSubmode(s, 2);
            break;
        case 1:
        {
            float total = 0.0f;
            for (size_t i = 0; i + 1 < s.route.size(); ++i) total += glm::length(s.route[i + 1] - s.route[i]);
            if (s.ptarget && s.ptarget->phase != 2 && dist < s.ptarget->outer) SetSubmode(s, 2);
            else if (total - s.routeS < s.length) SetSubmode(s, 0);
            break;
        }
        case 2:
            if (!s.ptarget && s.patrol) { SetSubmode(s, 1); break; }
            if (!FOnNav(s, pos)) { SetSubmode(s, 4); break; }
            if (s.mode == 4 && dist < s.range * 0.75f) SetSubmode(s, 3);
            break;
        case 4:
            if (FOnNav(s, pos)) SetSubmode(s, 2);
            break;
        case 3:
            if (!s.ptarget && s.patrol) { SetSubmode(s, 1); break; }
            if (!FOnNav(s, pos)) { SetSubmode(s, 4); break; }
            if (s.range < dist) { SetSubmode(s, 2); break; }
            if (s.sideFire >= 0 && s.sideFire < 2)
            {
                if (g_clock.t - s.tSideFire > 45.0f) s.sideFire = s.sideFire ? 0 : 1, s.tSideFire = g_clock.t;   // 0x217938
            }
            else s.sideFire = NRandInRange(0, 1), s.tSideFire = g_clock.t;
            if (s.sideFire >= 2 || s.sideFire < 0) SetSubmode(s, 0);
            break;
        default:
            SetSubmode(s, s.patrol ? 0 : 2);
            break;
        }
        if (s.submode == sub) break;
    }
    float angle = 0.0f;
    switch (s.submode)
    {
    case 0:
#ifdef SLY_RUNTIME_BEHAVIOR
        if (onLane) { angle=RadNormalize(std::atan2(along.y,along.x)-Heading(s.palo)); break; }
#endif
        angle = SteerAlongCurve(s, s.patrol, s.patrolDir); break;
    case 1: angle = SteerAlongPoints(s, s.route, 1); break;
    case 2: case 4:
    {
        // A target beyond the mesh can stay several hull lengths from its
        // projected endpoint. Compare to the last request to avoid a search every frame.
        const bool fReplan = s.route.size() < 2 || s.length < LenXY(s.routeTarget - tpos);
        if (fReplan) PlanRoute(s, pos, tpos);
        angle = SteerAlongPoints(s, s.route, 1);
        break;
    }
    case 3:
        if (s.ptarget)
        {
            const float side = s.sideFire == 0 ? -kHalfPi : s.sideFire == 1 ? kHalfPi : 0.0f;
            angle = RadNormalize(side + Atan2Of(ToLocal(s.palo, tpos)));
        }
        break;
    default: break;
    }
#ifdef SLY_RUNTIME_BEHAVIOR
    if (s.fAtlasPatrol && s.mode==2) UpdatePatrolGuns(s,dist,angle);
#endif
    // the avoidance of the other computer's ships 0.5 s ahead
    glm::vec3 avoid(0.0f);
    const glm::vec3 ahead = pos + VelAloPos(s.palo) * 0.5f;
    for (SHIP3* po : AshipWorld())
    {
        if (po == &s || po->phase != 2) continue;
        const glm::vec3 opos = PosOf(po->palo);
        glm::vec3 rel = pos - opos;
        glm::vec3 d2 = ahead - (opos + VelAloPos(po->palo) * 0.5f);
        rel.z = 0.0f;
        d2.z = 0.0f;
        // the closest point to the origin on [rel, d2]
        const glm::vec3 seg = d2 - rel;
        const float ll = glm::dot(seg, seg);
        const float t = ll < 1e-8f ? 0.0f : std::clamp(-glm::dot(rel, seg) / ll, 0.0f, 1.0f);
        glm::vec3 closest = rel + seg * t;
        const float L = glm::length(closest);
        closest = L < 1e-4f ? glm::vec3(1.0f, 0.0f, 0.0f) : closest / L;
        const float gap = std::max(0.0f, L - po->length - s.length);
        if (gap < s.length) avoid += closest * ((1.0f - gap / s.length) * 0.5f * 6000.0f);
    }
    avoid.z = 0.0f;
    const bool fAvoid = !(FFloatsNear(0.0f, avoid.x, 1e-4f) && FFloatsNear(0.0f, avoid.y, 1e-4f));
    if (fAvoid)
    {
        glm::vec3 want = pos + avoid, clamped;
        if (const NAVREGION* preg = PregNav(s); preg && FNavPoint(preg, want, &clamped, 1)) avoid = clamped - pos;
        angle = Atan2Of(VecToLocal(s.palo, avoid));
    }
    GOAL3* pg = Pgoal(s);
    if (!pg) return;
    SMP smp = pg->smp;
    float gain = pg->rudderMax;
    if (fAvoid)
    {
        const float L = glm::length(avoid);
        const float k = 1.5f + L * 0.00025f;
        smp.svFast *= k;
        gain *= k;
    }
    else if (s.submode == 0) gain *= 10.0f, smp.svFast *= 10.0f;
    else if (s.submode == 4)
    {
        gain *= 5.0f;
        smp.svFast *= 5.0f;
        if (kHalfPi <= std::fabs(angle)) s.speedScale = 0.5f;
    }
    else
    {
        const glm::vec3 w = VecToLocal(s.palo, AngVelAlo(s.palo));
        if (w.z * angle < 0.0f) smp.svFast *= 2.5f;
    }
#ifdef SLY_RUNTIME_BEHAVIOR
    // The turn rate is proportional to sin(rudder), so commanding pi
    // after a chase would leave a ship sailing away from its route.
    if (s.fAtlasPatrol && s.mode==2) angle=std::clamp(angle,-1.34f,1.34f);
#endif
    s.rudder = GSmooth(s.rudder, GLimitAbs(angle, gain), g_clock.dt, &smp, nullptr);
    if (s.mode == 4 && g_clock.t - s.tMode > 5.0f) ArmBroadsides(s);
}

void UpdateMotion(SHIP3& s)   // orig3 0x216020
{
    s.speedScale = 0.0f;
    for (int guard = 0; guard < 4; ++guard)
    {
        const int mode = s.mode;
        switch (mode)
        {
        case 2: case 4:
            s.windAngle = WindAngle(s);
            if (s.phase == 2) SailByComputer(s);
            else SteerByPad(s);
            break;
        case 3:
            UpdateShipMapInput(s);
            break;
        default: break;
        }
        if (s.mode == mode || s.mode == -1) break;
    }
    float scale = s.speedScale != 0.0f ? s.speedScale : SpeedFactor(s, s.windAngle);
    GOAL3* pg = Pgoal(s);
    const float speedGoal = pg ? pg->speed : 0.0f;
    auto turnRate = [&](float v) { return s.length > 0.0f ? v * std::sin(s.rudder) / s.length : 0.0f; };
    switch (s.mode)
    {
    case 2:
        if (FManualHelm(s))
        {
            // Use actual forward motion after a collision. Releasing the stick coasts to rest.
            const float throttle = PpadSteer(s) ? HelmAxis(g_joy.yLeft) : 0.0f;
            const float current = VecToLocal(s.palo, VelAloPos(s.palo)).x;
#ifdef SLY_RUNTIME_BEHAVIOR
            const auto& tune = slyforge::commands::atlasApi::handling();
            const float speedScale = tune.speed / 20.f, reverse = 100.f*tune.reverse;
            const float drag = tune.drag, brake = tune.brake, accel = tune.acceleration, helm = tune.helm;
#else
            constexpr float speedScale = 1.f, reverse = 620.f, drag = 1.f, brake = 1.f, accel = 1.f, helm = 1.f;
#endif
            const float cruise = std::clamp(speedGoal * scale * 0.21f, 1550.0f, 2000.0f) * speedScale;
            const float target = throttle * (throttle >= 0.0f ? cruise : reverse);
            // The sails fill progressively over the first 8 m/s. Opposing input brakes first.
            const float underway = std::min(std::abs(current) / 800.0f, 1.0f);
            const float rate = throttle == 0.0f ? drag * (175.0f + 0.85f * std::abs(current))
                             : throttle * current < 0.0f ? brake * 3900.0f
                             : accel * (throttle > 0.0f ? 410.0f + 370.0f * underway : 390.0f);
            const float step = rate * g_clock.dt;
            s.speed = current + std::clamp(target - current, -step, step);
            s.yawRate = helm * s.rudder * (0.23f + 0.36f * std::min(std::abs(s.speed) / 1760.0f, 1.0f));
            break;
        }
        if (s.windOwn) s.speed = GSmooth(s.speed, 2000.0f, g_clock.dt, nullptr, nullptr);
        else s.speed = speedGoal * scale;
        s.yawRate = turnRate((s.phase == 2 && s.submode == 4) || s.windOwn ? speedGoal : speedGoal * std::min(1.0f, scale));
        break;
    case 4:
        s.speed = speedGoal * scale;
        if (NPrint() >= 4) std::printf("ship3: %d motion goal %.0f scale %.3f (override %.3f wind %.3f) igoal %d\n", s.palo->oid, speedGoal, scale, s.speedScale, s.windAngle, s.igoal);
        s.yawRate = turnRate(speedGoal);
        if (s.type == 0x3E) s.yawRate *= 1.75f;
        break;
    case 5:
    {
        static const SMP s_smp{2000.0f, 500.0f, 1.5f};   // D_00325C10 (an approach to 0)
        s.speed = GSmooth(s.speed, 0.0f, g_clock.dt, &s_smp, nullptr);
        s.yawRate = 0.0f;
        break;
    }
    case 7:
        // sunk: the hull settles (natively by the height spring: the sinking clip 149 of the listener +0x414 is not
        // played), then fades out (0x2412C8, 1 s) and leaves the battle (slot 12 0x213FD0 -> 0x21A450)
        s.speed = 0.0f;
        s.yawRate = 0.0f;
        if (!s.fFaded && g_clock.t - s.tMode > 2.5f && s.palo->fInWorld)
        {
            s.fFaded = true;
            FadeAloOut(s.palo, 1.0f);
            if (s.busy == 2) OnShipOut3(s.palo);
        }
        break;
    default:
        s.speed = 0.0f;
        s.yawRate = 0.0f;
        break;
    }
}

// ---- the cannons: the broadsides (0x2183F8 / 0x217650 / 0x218C00), the timers (0x217D90), the shot (0x2185B0) ----
// an INTEREST's group (EOPID 252, its +0xE4: the loaded option; natively stored at the Sly 2 twin's +0xF4)
int NInterestGroup(LO* plo)
{
    for (const OPT& o : plo->aopt)
        if (o.eopid == 252 && !o.aval.empty()) return o.aval[0].n;
    return int(plo->U32Field3(0, 0xF4, plo->U32Field3(0, 0xE4, 0)));
}
// 0x218C00: the aim point of a side: the target objects (class 0x11, the list D_00479AD8) of the ship's target group
// on that side within 55 degrees of the beam, the ships' first, the nearer first
LO* PloAimTarget(SHIP3& s, int side)
{
    if (s.current) return s.current;
    if (!g_psw) return nullptr;
    LO* pbest = nullptr;
    float best = 3.4e38f;
    for (LO* plo : g_psw->mpcidaplo[0x11])
    {
        if (!plo || !plo->fInWorld) continue;
        if (NInterestGroup(plo) != s.targetGroup) continue;
        if (plo->paloParent == s.palo) continue;
        const glm::vec3 local = ToLocal(s.palo, PosOf(plo));
        const bool fOk = side == 0 ? local.y > 0.0f : local.y < 0.0f;
        if (!fOk) continue;
        float score = std::fabs(RadNormalize((side == 0 ? -kHalfPi : kHalfPi) + Atan2Of(local)));
        if (score >= 0.9599312f) continue;
        if (!(plo->paloParent && FShip3(plo->paloParent))) score += 0.3490659f;
        score += LenXY(local) * 1.7453294e-05f;
        if (score < best) best = score, pbest = plo;
    }
    return pbest;
}
void RestartSide(SHIP3& s, CANNON3* pfirst, int side)   // 0x2183F8
{
    // A deck interaction and a shoulder press may arrive on the same frame.
    if (s.fSeaTrial && s.fTrialHelmPrepared && pfirst->state != 1) return;
    std::vector<CANNON3*> a{pfirst};
    for (int j = 0; j < s.ccannon[size_t(side)]; ++j)
    {
        CANNON3& c = s.acannon[size_t(side)][size_t(j)];
        if (&c != pfirst && c.state == 1) a.push_back(&c);
    }
    for (size_t k = 1; k < a.size(); ++k) std::swap(a[k], a[size_t(NRandInRange(1, int(a.size()) - 1))]);
    const LM& range = s.type == 0x41 ? s.delayType : s.delayFire;
    float target = range.gMax;
    const float d = a.size() > 1 ? (target - range.gMin) / float(a.size() - 1) : 0.0f;
    float t = g_clock.t;
    for (CANNON3* pc : a)
    {
        SetCannonState(*pc, 2, t);
        pc->delay = target;
        target -= d;
        t += s.step;
    }
    s.aimTarget[size_t(side)] = PloAimTarget(s, side);
}

// The trial skips the story battle that enables the cannons. Use the same
// stagger, aim, projectile pool, animations and per-gun reload as a deck use.
void UpdateTrialGuns(SHIP3& s)
{
    constexpr unsigned port = 0x4u, starboard = 0x8u;
    PADCTL* pad = PpadSteer(s);
    if (!pad || !sly3::FModTestWorld(g_psw) || !s.palo->fInWorld || s.palo->fRemoved || !s.owner ||
        !((s.mode == 2 && s.phase == 0 && PloPoCurrent(g_psw) == s.palo) ||
          (s.mode == 4 && s.phase == 1 && PloPoCurrent(g_psw) == s.owner && s.owner->fInWorld)))
    {
        s.trialGunsHeld = port | starboard;
        return;
    }

    // The deck actor can already have consumed its button presses. Track
    // held edges on the vessel so a hand-off cannot cause a second volley.
    const unsigned held = pad->grfbtn & (port | starboard);
    const unsigned pressed = held & ~s.trialGunsHeld;
    s.trialGunsHeld = held;
    for (int side = 0; side < 2; ++side)
    {
        CANNON3* first = nullptr;
        int ready = 0;
        for (int i = 0; i < s.ccannon[size_t(side)]; ++i)
        {
            CANNON3& gun = s.acannon[size_t(side)][size_t(i)];
            if (!gun.active || !gun.cannon || !gun.muzzle) continue;
            if (gun.state == 0) SetCannonState(gun, 1, 3.4028235e38f);
            if (gun.state != 1) continue;
            if (!first) first = &gun;
            ++ready;
        }
        if (!(pressed & (side == 0 ? port : starboard))) continue;
        if (first && s.balls) RestartSide(s, first, side);
        std::printf("mod sea: broadside ship=%d mode=%d side=%d ready=%d t=%.2f\n",
                    s.palo->oid, s.mode, side, s.balls ? ready : 0, g_clock.t);
    }
}
#ifdef SLY_RUNTIME_BEHAVIOR
// Free sailing never enters a story battle. SailByComputer has already
// checked the water corridor, departure, docking and cabin for this frame.
void UpdatePatrolGuns(SHIP3& s, float dist, float& angle)
{
    SHIP3* target=s.ptarget;
    const bool alert=g_clock.t < s.patrolAlertUntil ||
        (target && s.ploHitBy==target->palo && g_clock.t-s.tHitBy<12.f);
    const bool visible=target && target->fSeaTrial && target->fTrialHelmPrepared &&
        target->palo->fInWorld && !target->palo->fRemoved && !target->busy &&
        ((target->mode==2 && target->phase==0 && PloPoCurrent(g_psw)==target->palo) ||
         (target->mode==4 && target->phase==1 && target->owner && PloPoCurrent(g_psw)==target->owner)) &&
        dist <= (alert ? s.range : std::min(s.outer,s.range)) && sly3::FModTestWorld(g_psw);
    int beam=-1;
    if (!visible) s.patrolSight=-1.f;
    else {
        if (s.patrolSight<0.f) s.patrolSight=g_clock.t;
        const float flight=s.flight.x+dist*(s.flight.y+dist*s.flight.z);
        const auto lead=PosOf(target->palo)+VelAloPos(target->palo)*flight;
        const auto local=ToLocal(s.palo,lead);
        const int side=local.y>0.f ? 0 : 1;
        angle=RadNormalize(Atan2Of(local)+(side==0 ? -kHalfPi : kHalfPi));
        // Present the nearest broadside. Require clear water to the lead
        // point too, then leave the individual firing arcs to FFireCannon.
        const float reaction = slyforge::commands::atlasApi::handling().reaction;
        if (g_clock.t>=s.patrolReady && g_clock.t-s.patrolSight >= reaction * (alert ? .15f : .45f) &&
            LenXY(local)<=s.range && std::fabs(local.y)>.5f*s.length &&
            std::fabs(local.x)<=.5f*target->length+std::tan(s.yawB)*std::fabs(local.y) &&
            slyforge::commands::atlasApi::patrolChase(glm::vec2(PosOf(s.palo)),glm::vec2(lead))) beam=side;
    }
    for (int side=0;side<2;++side) {
        CANNON3* first=nullptr;
        bool reloading=false;
        for (int i=0;i<s.ccannon[size_t(side)];++i) {
            CANNON3& gun=s.acannon[size_t(side)][size_t(i)];
            if (side!=beam) {
                // Cancel only the unlaunched shots, never repairs or reloads.
                if (gun.state==2) SetCannonState(gun,1,3.4028235e38f);
                continue;
            }
            if (!gun.active || !gun.cannon || !gun.muzzle) continue;
            if (gun.state==0) SetCannonState(gun,1,3.4028235e38f);
            if (gun.state==2 || gun.state==3) reloading=true;
            if (!first && gun.state==1) first=&gun;
        }
        if (side!=beam) { s.aimTarget[size_t(side)]=nullptr; continue; }
        if (!first || reloading || !s.balls) continue;
        RestartSide(s,first,side);
        LO*& aim=s.aimTarget[size_t(side)];
        if (!aim || aim->paloParent!=target->palo) aim=target->palo;
        if (NPrint()) std::printf("mod sea: patrol broadside ship=%d/%d side=%d target=%d range=%.0f alert=%d t=%.2f\n",
                                  s.palo->oid,s.palo->iclone,side,target->palo->oid,dist,int(alert),g_clock.t);
    }
}
#endif

// orig3 0x217650: a broadside at the nearest ship on each side within the range and the guns' cone
void ArmBroadsides(SHIP3& s)
{
    struct CAND { SHIP3* ps = nullptr; CANNON3* pc = nullptr; float d = 3.4e38f; } ac[2];
    bool fAny = false;
    for (int h = 0; h < 2; ++h)
    {
        for (int j = 0; j < s.ccannon[size_t(h)]; ++j)
            if (s.acannon[size_t(h)][size_t(j)].state == 1) { ac[h].pc = &s.acannon[size_t(h)][size_t(j)]; break; }
        if (ac[h].pc) fAny = true;
    }
    if (!fAny) return;
    for (SHIP3* po : AshipWorld())
    {
        if (po == &s) continue;
        if (s.group == po->group && s.group != 0) continue;
        if (po->busy || po->mode == 7) continue;
        const glm::vec3 local = ToLocal(s.palo, PosOf(po->palo));
        const int side = local.y <= 0.0f ? 1 : 0;
        CAND& c = ac[side];
        if (!c.pc) continue;
        const float d = LenXY(local);
        if (s.range < d || c.d < d) continue;
        const float root = std::tan(s.yawA);
        const float bias = s.length / (root + root);
        const float a = std::atan(std::fabs(local.x) / (std::fabs(local.y) + bias));
        const float b = std::atan((s.range * root + po->length) / (s.range + bias));
        if (a < b) c.ps = po, c.d = d;
    }
    for (int g = 0; g < 2; ++g)
        if (ac[g].ps && ac[g].pc) RestartSide(s, ac[g].pc, g);
}

LO* PloTakeBall(SHIP3& s)
{
    if (!s.balls || !g_psw) return nullptr;
    LO* po = PloAcquireProxyObject(g_psw, s.balls, false);
    return po && FIsLoDerivedFrom(po, sly3::CID_ALO) ? po : nullptr;
}
// a launch velocity reaching `to` from `from` in dt under gravity (0x212628)
glm::vec3 VelLaunch(const glm::vec3& from, const glm::vec3& to, const glm::vec3& grav, float dt)
{
    if (dt <= 1e-4f) return to - from;
    return (to - from) / dt - grav * (0.5f * dt);
}
// orig3 0x2185B0: a shot from an armed cannon at its side's aim point (led by the target's motion), within the guns' arc
bool FFireCannon(SHIP3& s, CANNON3& c, int side)
{
    if (side == s.sideFire) s.sideFire = -1;
    if (!s.balls || !c.cannon || !c.muzzle || c.state != 2) return false;
    LO* pball = PloTakeBall(s);
    if (!pball) return false;
    ALO* pb = static_cast<ALO*>(pball);
    const glm::mat4 mMuzzle = MatOf(c.muzzle);
    SetAloRotation(pb, glm::mat3(mMuzzle));
    SetAloPos(pb, glm::vec3(mMuzzle[3]));
    if (FIsLoDerivedFrom(pball, 0x59)) SetProjectileLauncher(pb, s.palo);
    float range = s.range * (s.type == 0x42 ? 1.5f : 1.0f);
    LO* ptgt = s.aimTarget[size_t(side)];
    float d = range;
    if (ptgt) d = std::min(range, glm::length(PosOf(pball) - PosOf(ptgt)));
    const float dt = s.flight.x + d * (s.flight.y + d * s.flight.z);
    const glm::vec3 muzzleLocal = ToLocal(s.palo, glm::vec3(mMuzzle[3]));
    glm::vec3 world;
    if (ptgt)
    {
        glm::vec3 offset(0.0f);
        if (ptgt->paloParent && FShip3(ptgt->paloParent))
            if (SHIP3* pt = PshipOf(ptgt->paloParent))
            {
                const float half = pt->length * 0.5f;
                float u = std::clamp(muzzleLocal.x / s.length + 0.5f, 0.0f, 1.0f);
                if (glm::dot(glm::vec3(MatWorld(s.palo)[0]), glm::vec3(MatWorld(pt->palo)[0])) < 0.0f) u = 1.0f - u;
                offset.x = (1.0f - u) * -half + u * half;
            }
        // (0x28F680: the target's motion over the flight: its root's, the ship it is part of; natively the point's own
        // prediction has no velocity of its own, the ship sailed ~1500 away during a flight and every ball missed)
        LO* proot = ptgt->paloParent && FShip3(ptgt->paloParent) ? ptgt->paloParent : ptgt;
        if (FIsLoDerivedFrom(proot, S3CID(0x30)))
        {
            ALO* pr = static_cast<ALO*>(proot);
            const glm::mat3 r = glm::mat3(MatWorld(pr));
            const glm::vec3 w = AngVelAlo(pr);
            const glm::vec3 posT = PosOf(ptgt) + r * offset;
            const glm::vec3 posR = PosOf(pr);
            // the point turned with the ship's yaw over the flight, moved by its velocity
            const glm::mat3 turn = cmm::BuildRotateMatrixAxis(w.z * dt, glm::vec3(0.0f, 0.0f, 1.0f));
            world = posR + VelAloPos(pr) * dt + turn * (posT - posR);
        }
        else world = PredictProjectileAim(ptgt, offset, dt);
    }
    else world = glm::vec3(mMuzzle * glm::vec4(d, 0.0f, 0.0f, 1.0f));
    // the arc of the guns about the muzzle's up axis
    glm::vec3 local = glm::transpose(glm::mat3(mMuzzle)) * (world - glm::vec3(mMuzzle[3]));
    LM yaw{0.0f, 0.0f};
    if (ptgt)
    {
        const bool fFlip = side == 0 ? muzzleLocal.x < 0.0f : 0.0f < muzzleLocal.x;
        yaw = fFlip ? LM{-s.yawB, s.yawA} : LM{-s.yawA, s.yawB};
    }
    const float a = std::clamp(RadNormalize(Atan2Of(local)), yaw.gMin, yaw.gMax);
    local.y = local.x * std::tan(a);
    world = glm::vec3(mMuzzle * glm::vec4(local, 1.0f));
    const glm::vec3 mpos = glm::vec3(mMuzzle[3]);
    const glm::vec3 v = world - mpos;
    const float L = glm::length(v);
    const glm::vec3 dir = L < 1e-4f ? glm::vec3(1.0f, 0.0f, 0.0f) : v / L;
    world = mpos + dir * std::min(range, L);
    glm::vec3 grav(0.0f, 0.0f, -2275.0f);
    if (SOST* pst = Psost(pb)) grav = pst->dvGravity;
    SetAloVelocityTo(pb, VelLaunch(PosOf(pball), world, grav, dt));
    if (s.fSeaTrial && s.fTrialHelmPrepared && sly3::FModTestWorld(g_psw))
    {
#ifdef SLY_RUNTIME_BEHAVIOR
        // Free aim can have no target object. Alert only patrols near the
        // actual shot segment, still requiring a clear channel and range.
        const glm::vec2 origin(mpos), path(world-mpos);
        const float span=glm::dot(path,path);
        if (span>1.f) for (SHIP3* patrol : AshipWorld()) {
            if (!patrol->fAtlasPatrol || patrol->phase!=2 || patrol->mode!=2) continue;
            const glm::vec2 p(PosOf(patrol->palo));
            const float u=glm::dot(p-origin,path)/span;
            if (u<=0.f || u>1.f || glm::length(p-origin-path*u)>.75f*patrol->length ||
                !slyforge::commands::atlasApi::patrolChase(p,origin)) continue;
            patrol->patrolAlertUntil=g_clock.t+12.f;
        }
#endif
        TriggerJoyRumbleRumk(3, 0.075f, "trial cannon");
        std::printf("mod sea: shot ship=%d side=%d cannon=%d ball=%d reload=%.2f t=%.2f\n",
                    s.palo->oid, side, c.cannon->oidInstance, pball->oid, c.delay, g_clock.t);
    }
    if (NPrint() >= 3) g_aballTrace3.emplace_back(pb, g_clock.t);
    if (NPrint())
        std::printf("ship3: %d/%d fires side %d from %d at %d (parent clone %d) (%.0f %.0f %.0f) d %.0f dt %.2f t %.2f\n", s.palo->oid, s.palo->iclone, side, c.cannon->oid,
                    ptgt ? ptgt->oid : -1, ptgt && ptgt->paloParent ? ptgt->paloParent->iclone : -1, world.x, world.y, world.z, d, dt, g_clock.t);
    return true;
}
void UpdateCannons(SHIP3& s)   // orig3 0x217D90
{
    for (int i = 0; i < 2; ++i)
        for (int j = 0; j < s.ccannon[size_t(i)]; ++j)
        {
            CANNON3& c = s.acannon[size_t(i)][size_t(j)];
            for (int guard = 0; guard < 4; ++guard)
            {
                const int st = c.state;
                if (st == 2 && c.timer < g_clock.t)
                {
                    if (FFireCannon(s, c, i)) SetCannonState(c, 3, g_clock.t + c.delay);
                    else SetCannonState(c, 1, 3.4028235e38f);
                }
                else if (st == 3 && c.timer < g_clock.t) SetCannonState(c, 1, 3.4028235e38f);
                if (c.state == st) break;
            }
        }
}

// ---- the ship's gauge (class 0xA6, its +0x1A8 child: EOPID 1962; orig3 0x21B4B8..0x21BC58) ----
// Shown while the ship sails / fights (modes 2..5: 0x215958 slot 56, else slot 54); its two bars (parts 0x792 / 0x793)
// are the sides' hit points (0x21B6C0: +0x190 / +0x198), a loss plays the bar's fall part (0x795 / 0x796) and the bar
// then eases down (0x21B7E8 state 3: D_00325EA8-style {100, 0, 0.5}); none left: hidden. In the two-player battle
// (D_0047A424) the gauge moves to its player's corner (0x21BC58: (470, 136) / (-6, 373)). The power-up's timer part
// 0x794 (0x21BA40) is not shown natively.
struct SHIPGAUGE3
{
    int mode = -1;               // +0x138
    int idFace = -1;             // +0x144 (the face part, 0x7AF: the default +0x148)
    int iseat = -2;              // (the corner it was put in: 0x21BC58)
    float cur[2]{0.0f, 0.0f};    // +0x120
    float tgt[2]{0.0f, 0.0f};    // +0x128
};
std::unordered_map<const LO*, SHIPGAUGE3> s_mpgaugeShip;
bool Battle2P();
std::unordered_map<const LO*, int> s_mpidFaceShip3;   // (SetShipGaugeFace3)
std::vector<const LO*> s_aploGaugeKept3;   // (SetShipGaugeKept3)
void UpdateShipGauge(SHIP3& s)
{
    LO* pg = s.child;
    if (!pg) return;
    SHIPGAUGE3& g = s_mpgaugeShip[pg];
    const bool fKept = std::find(s_aploGaugeKept3.begin(), s_aploGaugeKept3.end(), s.palo) != s_aploGaugeKept3.end();
    const bool fShown = (s.mode >= 2 && s.mode <= 5) || fKept;
    for (int i = 0; i < 2; ++i) g.tgt[i] = s.hpMax[size_t(i)] > 0 ? float(s.hp[size_t(i)]) / float(s.hpMax[size_t(i)]) : 0.0f;
    if (!fShown)
    {
        if (g.mode != -1) { HideScreenObj(pg); g.mode = -1; }
        return;
    }
    // the player's index (0x21B720: the 2P flag D_0047A424 and the ship's pad row, or its character's): the corner
    int iseat = -1;
    if (g_psw && split3::FActive() && Battle2P())
        for (int i = 0; i < split3::CView(); ++i)
            if (split3::PloPlayer(g_psw, i) == s.palo || (s.owner && split3::PloPlayer(g_psw, i) == s.owner)) iseat = i;
    if (fKept && iseat < 0) iseat = g.iseat;   // (a sunk ship's kept gauge: its seat is no longer the ship's)
    if (iseat != g.iseat)
    {
        g.iseat = iseat;
        // D_00325E.. (PC, galleon3.h: players 3 / 4 in their bands' corners as players 1 / 2, mirrored: every gauge at the
        // edge of its view toward the screen's middle (player 3 (band 0, the left column) at the right, 4 at the left))
        static const float s_aofs[4][2] = {{470.0f, 136.0f}, {-6.0f, 373.0f}, {470.0f, 136.0f}, {-6.0f, 373.0f}};
        if (iseat >= 0) SetScreenObjRootXY(pg, true, 1.0f, s_aofs[iseat][0], s_aofs[iseat][1]);
        else SetScreenObjRootXY(pg, false, 1.0f, 0.0f, 0.0f);
    }
    if (g.mode == -1)
    {
        ShowScreenObj(pg, -1);
        g.mode = 1;
        g.idFace = -1;
        if (NPrint())
        {
            std::printf("ship3: %d gauge %d shown (seat %d), options:", s.palo->oid, pg->oid, iseat);
            for (const OPT& o : pg->aopt) std::printf(" %d=%d", o.eopid, o.aval.empty() ? -1 : o.aval[0].n);
            std::printf("\n");
        }
        // (0x21BA40: the default face +0x148, EOPID 2023 (optid 1795; 0x21B4B8: 0x7AF): the Galleon Duel's gauges 57297 /
        // 57295 load Sly's 57888 / Bentley's 57889, the story's none)
        int idFace = 0x7AF;
        for (const OPT& o : pg->aopt)
            if (o.eopid == 2023 && !o.aval.empty()) idFace = o.aval[0].n;
        if (auto it = s_mpidFaceShip3.find(s.palo); it != s_mpidFaceShip3.end()) idFace = it->second;   // (galleon3.cpp: players 3 / 4)
        SelectScreenObjPartHandle(pg, idFace, &g.idFace);
        for (int i = 0; i < 2; ++i)
        {
            g.cur[i] = g.tgt[i];
            SelectScreenObjPart(pg, 0x792 + i);   // (0x262450)
            SetScreenObjFraction(pg, 0x792 + i, g.cur[i]);
        }
        return;
    }
    static const SMP s_smp{100.0f, 0.0f, 0.5f};
    for (int i = 0; i < 2; ++i)
    {
        if (g.tgt[i] < g.cur[i] - 1e-4f && g.mode == 1)
        {
            SelectScreenObjPart(pg, 0x795 + i);   // (state 2: the fall)
            g.mode = 2;
        }
        if (g.cur[i] < g.tgt[i]) g.cur[i] = g.tgt[i];
        else g.cur[i] = GSmooth(g.cur[i], g.tgt[i], g_clock.dt, &s_smp, nullptr);
        SetScreenObjFraction(pg, 0x792 + i, g.cur[i]);
    }
    if (g.mode == 2 && std::fabs(g.cur[0] - g.tgt[0]) < 1e-3f && std::fabs(g.cur[1] - g.tgt[1]) < 1e-3f) g.mode = 1;
}

// The trial changes sail trim while its owner is already standing on the
// deck. STEP carries the hull's velocity and resolves floor height, but
// the animated heel joint adds lateral travel of its own.
float TrialDeckRoll(const SHIP3& s, const glm::mat4& ship)
{
    if (!s.heelController || !s.heelController->pxf) return 0.0f;
    const glm::vec3 side(s.heelController->pxf->matWorld[1]);
    return std::atan2(glm::dot(side, glm::vec3(ship[2])), glm::dot(side, glm::vec3(ship[1])));
}

void DisplaceTrialOwner(STEP* actor, const glm::vec3& offset)
{
    if (!Psost(actor->palo) || !PxfPos(actor->palo)) return;
    // Keep floor contact and pending solver impulses intact.
    SORT& motion = Sort(actor->palo);
    const glm::vec3 dpos = motion.dpos, drot = motion.drot;
    motion.dpos = offset;
    motion.drot = glm::vec3(0.0f);
    ApplyAloDisplacement(actor->palo);
    motion.dpos = dpos;
    motion.drot = drot;
    actor->posFloor += glm::vec4(offset, 0.0f);
}

void CarryTrialRoll(SHIP3& s, const glm::mat4& ship)
{
    const float roll = TrialDeckRoll(s, ship);
    const float delta = roll - s.trialDeckRoll;
    s.trialDeckRoll = roll;
    if (!s.owner || s.owner->paloParent || !s.owner->fInWorld || PloPoCurrent(g_psw) != s.owner) return;
    if (s.owner != slyforge::crew::resolve(g_psw, s.owner->oid)) return;
    auto* actor = dynamic_cast<ACTOR*>(PstepFromLo(s.owner));
    if (!actor) return;
    // A native jump starts with deck-relative horizontal velocity. During
    // flight the floor solver no longer adds the ship's translation. Only
    // compensate a jump which actually started on this trial ship.
    const bool lifted = s.trialGrounded;
    s.trialGrounded = actor->pxpFloor && FLoInTree(actor->pxpFloor->axpd[1].palo, s.palo);
    if (!actor->pxpFloor && ActorJumpKind(actor) == 1)
    {
        if (lifted) s.trialJumpStart = g_clock.t;
        if (s.trialJumpStart >= 0.0f && g_clock.t - s.trialJumpStart <= 2.0f && s.matPrev[3][3] != 0.0f)
        {
            const glm::vec3 shift(ship[3] - s.matPrev[3]);
            if (shift.x*shift.x + shift.y*shift.y < 500.0f*500.0f)
                DisplaceTrialOwner(actor, {shift.x, shift.y, 0.0f});
        }
        return;
    }
    s.trialJumpStart = -1.0f;
    if (!s.trialGrounded || !s.heelController || !s.heelController->pxf || std::fabs(delta) < 1e-6f) return;

    // Rotate the support point by the change in roll. Preserve all motion
    // along the deck including the player's own movement away from the helm.
    const glm::vec3 side(ship[1]), up(ship[2]);
    const glm::vec3 r = actor->pxpFloor->axpd[1].pos - glm::vec3(s.heelController->pxf->matWorld[3]);
    const float dy = (std::cos(delta) - 1.0f) * glm::dot(r, side) - std::sin(delta) * glm::dot(r, up);
    if (std::isfinite(dy)) DisplaceTrialOwner(actor, side * dy);
}

// The characters a ship's scripts parent to its spots (method 35 = 0x1A58D0 with the flags 0): the battle script 44240 puts
// the character on the deck spot 44236 (for 1.4 s, then 51658 lets him go with the flags 15) and the helmsman at the helm
// 44234 (for the whole battle). Natively a character parented to an object that moves does not follow it (its STEP
// physics keeps its world place): while a character of the ship's (its owner, the helmsmen) has a parent in the ship's
// tree, it is kept at that parent's place (method 39 put it there), turned with the ship and given the ship's velocity.
// Once let go, the deck carries him by the original's support: the hull barrier 26725 is his floor and its velocity his
// (STEPPHYS's floor), as in the story's battles. (Before round 6 a box-heuristic carry moved anyone on a copy's deck.)
bool Battle2P();
void CarryDeck(SHIP3& s)
{
    if (NPrint() >= 2 && s.owner && FIsLoDerivedFrom(s.owner, S3CID(0x30)))
    {
        static std::unordered_map<const LO*, float> s_mpt;
        float& t = s_mpt[s.palo];
        static const bool s_fEvery = std::getenv("SLY3_SHIPFLOORDBG") != nullptr;
        if (g_clock.t - t >= 1.0f || s_fEvery)
        {
            t = g_clock.t;
            STEPPHYS& sp = StepPhysOf(static_cast<ALO*>(s.owner));
            if (XP* x = sp.pxpFloor)
                std::printf("ship3: %d's owner %d floor %d (root %d) vel0 %.0f %.0f vel1 %.0f %.0f\n", s.palo->oid, s.owner->oid, x->axpd[1].palo ? x->axpd[1].palo->oid : -1,
                            x->axpd[1].paloRoot ? x->axpd[1].paloRoot->oid : -1, x->axpd[0].vel.x, x->axpd[0].vel.y, x->axpd[1].vel.x, x->axpd[1].vel.y);
            else
            {
                const glm::vec3 l = glm::vec3(glm::inverse(MatWorld(s.palo)) * glm::vec4(PosOf(s.owner), 1.0f));
                std::printf("ship3: %d's owner %d no floor (local %.0f %.0f %.0f, clone %d)\n", s.palo->oid, s.owner->oid, l.x, l.y, l.z, s.palo->ploCloneOf ? 1 : 0);
            }
            for (LO* ch : s.palo->aploChild)
                if (ch && (ch->oid == 26725 || ch->oid == 44249))
                    if (OXA* px = Poxa(static_cast<ALO*>(ch)))
                    {
                        const glm::vec3 l = glm::vec3(glm::inverse(MatWorld(s.palo)) * glm::vec4(px->posCenter, 1.0f));
                        std::printf("ship3: %d's %d box centre local %.0f %.0f %.0f radius %.0f inworld %d\n", s.palo->oid, ch->oid, l.x, l.y, l.z, px->sRadius, int(ch->fInWorld));
                    }
        }
    }
    if (std::getenv("SLY3_SHIPNOCARRY")) return;
#ifdef SLY_RUNTIME_BEHAVIOR
    if (s.fSeaTrial && slyforge::commands::atlasApi::disembarking(s.palo)) return;
#endif
    const glm::mat4 m = MatWorld(s.palo);
    if (s.fSeaTrial && s.fTrialHelmPrepared && s.mode == 4 && s.phase == 1 && sly3::FModTestWorld(g_psw))
        CarryTrialRoll(s, m);
    if ((s.mode == 2 || s.mode == 4 || s.mode == 5) && s.matPrev[3][3] != 0.0f && g_psw)
    {
        const glm::mat4 d = m * glm::inverse(s.matPrev);
        const glm::vec3 vel = VelAloPos(s.palo);
        auto carry = [&](LO* plo) {
            if (!plo || !plo->fInWorld || !FIsLoDerivedFrom(plo, S3CID(0x30))) return;
            LO* pparent = plo->paloParent;
            if (!pparent || pparent == s.palo || !FLoInParentChain(pparent, s.palo)) return;
            ALO* pa = static_cast<ALO*>(plo);
            SetAloPos(pa, PosLoWorld(pparent));
            SetAloRotation(pa, glm::mat3(d) * glm::mat3(MatWorld(pa)));   // (the heading turned with the ship)
            SetAloVelocityTo(pa, vel);
        };
        carry(s.owner);
        for (int oid : {26, 31, 27899})   // (the helmsmen: Murray, Penelope; PC, galleon3.h: Dimitri)
            for (LO* p : AploOfOid(g_psw, oid))
                if (p->oid == oid) carry(p);
    }
    s.matPrev = m;
}

// ---- the update (orig3 0x215FD8, vt slot 18) ----
void TraceBalls()
{
    for (auto it = g_aballTrace3.begin(); it != g_aballTrace3.end();)
    {
        const float age = g_clock.t - it->second;
        const int k = int(age * 10.0f);
        if (age > 3.0f) { it = g_aballTrace3.erase(it); continue; }
        if (k != int((age - g_clock.dt) * 10.0f) && k % 3 == 0)
        {
            const glm::vec3 p = PosOf(it->first), v = VelAloPos(it->first);
            std::printf("ship3: ball %p age %.1f at %.0f %.0f %.0f vel %.0f %.0f %.0f in world %d\n", (void*)it->first, age, p.x, p.y, p.z, v.x, v.y, v.z, int(it->first->fInWorld));
        }
        ++it;
    }
}
// PAL 0x217E00 / USA 0x2179A0: the hull leans away from the wind, with gusts on a broad reach.
void UpdateShipHeel(SHIP3& s)
{
    if (!s.heelController) return;
    if (s.fSeaTrial && sly3::FModTestWorld(g_psw)) {
        // The battle controller banks up to 0.5 radians even at zero
        // speed. Trim from the hull's actual motion in the sailing trial.
        // A gust can roll a moving boat but a moored deck settles level.
        const float u=std::clamp(LenXY(VelAloPos(s.palo))/7200.f,0.f,1.f);
        float load=u*u*(3.f-2.f*u);
#ifdef SLY_RUNTIME_BEHAVIOR
        load *= slyforge::commands::atlasApi::handling().roll;
#endif
        const float sea=.008f*std::sin(1.34f*g_clock.t)+.003f*std::sin(2.13f*g_clock.t);
        const float heel=load*(-.044f*std::sin(s.windAngle) + sea -
                             .023f*std::clamp(s.yawRate,-1.f,1.f));
        s.heel+=(heel-s.heel)*(1.f-std::exp(-std::clamp(g_clock.dt,0.f,.1f)*(u+.05f<.25f?6.f:2.8f)));
        SetCtrlPos(s.heelController,glm::vec4(s.heel,0,0,0));
        if (std::getenv("SLY3_PORT_TRACE") && !load && std::abs(s.heel)<.001f && s.fTrialHelmPrepared) {
            static float last=-1.f;
            if (g_clock.t<last || g_clock.t-last>.5f) {
                last=g_clock.t;
                std::printf("atlas: moored roll=%.3f degrees t=%.2f\n",TrialDeckRoll(s,MatWorld(s.palo))*(180.f/kPi),g_clock.t);
            }
        }
        return;
    }
    if (const GOAL3* goal = Pgoal(s))
    {
        const float wind = std::fabs(s.windAngle);
        const float phase = wind / kPi;
        float target = goal->sway * (phase < 0.5f ? std::lerp(0.75f, 1.0f, phase * 2.0f)
                                                 : std::lerp(1.0f, 0.1f, (phase - 0.5f) * 2.0f));
        if (wind >= 0.785f && wind <= 2.356f)
        {
            constexpr SMP gustSmoothing{1.0f, 0.0f, 0.5f};
            if (g_clock.t > s.nextGust)
            {
                s.gustTarget = GRandInRange(0.25f, 1.25f);
                s.nextGust = g_clock.t + GRandInRange(1.0f, 2.5f);
            }
            s.gust = GSmooth(s.gust, s.gustTarget, g_clock.dt, &gustSmoothing, nullptr);
            target *= s.gust;
        }
#ifdef SLY_RUNTIME_BEHAVIOR
        if (s.fAtlasPatrol && s.phase == 2 && (s.mode == 2 || s.mode == 4) && sly3::FModTestWorld(g_psw))
        {
            // Keep the authored gust timing and the original hull joint. Bank
            // with actual headway and yaw, including turns near an island.
            const float u = std::clamp(LenXY(VelAloPos(s.palo)) / std::max(goal->speed, 1.0f), 0.0f, 1.0f);
            const float load = u * u * (3.0f - 2.0f * u);
            const float yaw = std::clamp(VecToLocal(s.palo, AngVelAlo(s.palo)).z, -0.6f, 0.6f);
            const float windRoll = -0.072f * std::clamp(target, -0.625f, 0.625f) * std::sin(s.windAngle);
            const glm::vec3 p = PosOf(s.palo);
            const float swell = 0.008f * std::sin(1.34f * g_clock.t + p.x * 0.00015f)
                              + 0.003f * std::sin(2.13f * g_clock.t + p.y * 0.00025f);
            const float trim = swell + load * (windRoll - 0.032f * yaw);
            s.heel += (trim - s.heel) * (1.0f - std::exp(-2.8f * std::clamp(g_clock.dt, 0.0f, 0.1f)));
        }
        else
#endif
            s.heel = GSmooth(s.heel, s.windAngle > 0.0f ? -target : target, g_clock.dt, &goal->smpSway, nullptr);
    }
    else if (s.mode != 7)
        s.heel = 0.0f;
    SetCtrlPos(s.heelController, glm::vec4(s.heel, 0.0f, 0.0f, 0.0f));
}

void UpdateShip(LO* plo)
{
    if (PFNUPDATE base = PfnUpdateOrig(0x1F36E0)) base(plo);   // 0x23C660
    SHIP3* ps = Pship(plo);
    if (!ps) return;
    SHIP3& s = *ps;
    // (a copied ship's gauge option can name the first instance's gauge (another ship's): its own of that id in its tree)
    if (s.child && !FLoInTree(s.child, plo))
        if (LO* pown = PloInTree(plo, s.child->oid))
        {
            if (NPrint()) std::printf("ship3: %d/%d gauge %d: its own\n", plo->oid, plo->iclone, pown->oid);
            s.child = pown;
        }
    if (!s.fCannonsRow && NPrint())
    {
        s.fCannonsRow = true;
        std::printf("ship3: %d/%d collide lists:", plo->oid, plo->iclone);
        for (int c : s.acidCollide) std::printf(" cid 0x%X", c);
        for (int o : s.aoidCollide) std::printf(" oid %d", o);
        std::printf("\n");
        std::printf("ship3: %d/%d (%p) gauge %p (%d, parent %d, in tree %d)\n", plo->oid, plo->iclone, (void*)plo, (void*)s.child, s.child ? s.child->oid : -1,
                    s.child && s.child->paloParent ? s.child->paloParent->oid : -1, s.child ? int(FLoInTree(s.child, plo)) : -1);
        for (int side = 0; side < 2; ++side)
            for (int k = 0; k < s.ccannon[size_t(side)]; ++k)
                if (const CANNON3& c = s.acannon[size_t(side)][size_t(k)]; c.cannon)
                    std::printf("ship3: %d/%d cannon %d/%d: %d (instance %d) in its tree %d\n", plo->oid, plo->iclone, side, k, c.cannon->oid, c.cannon->oidInstance,
                                int(FLoInTree(c.cannon, plo)));
    }
    static float s_tBattle = -1.0f;
    if (g_clock.t != s_tBattle) { s_tBattle = g_clock.t; UpdateShipBattle3(); UpdateGalleonAuto3(); if (NPrint() >= 3) TraceBalls(); }
    UpdateMotion(s);
#ifdef SLY_RUNTIME_BEHAVIOR
    if (s.fAtlasPatrol && s.phase==2 && (s.mode==2 || s.mode==4)) WakeAlo(s.palo);
#endif
    if (s.fSeaTrial && s.fTrialHelmPrepared) {
        // A hull held against a quay can fall asleep after several frames.
        // Keep the steering solver available to turn away or reverse.
        if (s.mode == 2 || s.mode == 4) WakeAlo(s.palo);
        UpdateTrialGuns(s);
    }
    UpdateCannons(s);
    UpdateShipHeel(s);
    UpdateShipGauge(s);
    CarryDeck(s);
    if (NPrint() >= 2)
    {
        static std::unordered_map<const LO*, float> s_mpt;
        float& t = s_mpt[plo];
        if (g_clock.t - t >= (NPrint() >= 3 ? 0.0f : 1.0f) || g_clock.t < t)
        {
            t = g_clock.t;
            const glm::vec3 p = PosOf(plo);
            const glm::vec3 v = VelAloPos(s.palo);
            if (s.psmaShip) std::printf("ship3: %d machine state %d goal %d\n", plo->oid, int(OidSmaCur(s.psmaShip)), int(OidSmaGoal(s.psmaShip)));
            if (s.owner) { const glm::vec3 q = PosOf(s.owner), l = ToLocal(s.palo, q); std::printf("ship3: %d owner %d at %.0f %.0f %.0f (local %.0f %.0f %.0f) in world %d\n", plo->oid, s.owner->oid, q.x, q.y, q.z, l.x, l.y, l.z, int(s.owner->fInWorld)); }
            std::printf("ship3: %d t %.2f mode %d phase %d sub %d pos %.0f %.0f %.0f vel %.0f %.0f %.0f yaw %.2f wind %.2f speed %.0f rate %.3f rudder %.3f hp %d/%d target %d\n",
                        plo->oid, g_clock.t, s.mode, s.phase, s.submode, p.x, p.y, p.z, v.x, v.y, v.z, Heading(s.palo), s.windAngle, s.speed, s.yawRate, s.rudder, s.hp[0],
                        s.hp[1], s.ptarget ? s.ptarget->palo->oid : -1);
        }
    }
}

// orig3 0x214028 (vt slot 74): the yaw rate, the speed along the turned bow, the height (the frames as the vehicle's
// forces 0x1D2E18 natively: the position record's velocity with this frame's acceleration, in the rotation's frame)
void ShipForces(ALO* palo)
{
    ApplyAloGravity(palo);   // 0x243738
    SHIP3* ps = PshipFind(palo);
    if (!ps) return;
    SHIP3& s = *ps;
    if (s.mode != 2 && s.mode != 4 && s.mode != 5 && s.mode != 7) return;
    if (static const bool s_fOff = std::getenv("SLY3_SHIPNOFORCE") != nullptr; s_fOff) return;
    XF* position = PxfPos(palo);
    XF* rotation = PxfRot(palo);
    if (!position || !rotation) return;
    const float dt = std::max(g_clock.dt, 1e-4f);
    // (the records moving: a record at rest (3) is not integrated natively; the original's sailing keeps them moving)
    if (position->mode == XFM_Rest) SetXfMode(palo, position, XFM_MovingHold);
    if (rotation->mode == XFM_Rest) SetXfMode(palo, rotation, XFM_MovingHold);
    const glm::vec3 wLocal = glm::transpose(glm::mat3(rotation->mat)) * glm::vec3(rotation->vel);
    float yaw = s.yawRate;
    bool controlled = false;
    glm::vec2 helmVelocity{};
#ifdef SLY_RUNTIME_BEHAVIOR
    if (((s.fSeaTrial && s.fTrialHelmPrepared) || (s.fAtlasPatrol && s.phase==2)) &&
        (s.mode==2 || s.mode==4)) {
        const auto m=MatWorld(palo);
        const glm::vec2 bow(m[0]);
        if (glm::length(bow)>.001f) {
            const auto forward=glm::normalize(bow);
            helmVelocity=forward*s.speed;
            if (s.fAtlasPatrol)
                controlled=slyforge::commands::atlasApi::avoidShore(s.lookout,glm::vec2(m[3]),forward,
                                                                     s.length,dt,helmVelocity,yaw);
            else
                controlled=slyforge::commands::atlasApi::pilot(palo,glm::vec2(m[3]),forward,dt,helmVelocity,yaw);
            if (controlled) s.speed=glm::dot(helmVelocity,forward);
        }
    }
#endif
    const float lift = (yaw - wLocal.z) / dt;
    VehicleAccelRotation(palo, glm::mat3(rotation->matWorld) * glm::vec3(0.0f, 0.0f, lift));   // 0x244890
    const glm::mat3 phase = cmm::BuildRotateMatrixAxis((wLocal.z + lift * (dt * 0.5f)) * dt, glm::vec3(0.0f, 0.0f, 1.0f));
    const glm::vec3 want = controlled ? VecConvertXfs(nullptr, rotation, glm::vec3(helmVelocity,0.f))
                                      : phase * glm::vec3(s.speed, 0.0f, 0.0f);
    const glm::vec3 velocity = VecConvertXfs(position->pxfRef, rotation, glm::vec3(position->vel) + glm::vec3(position->aseg[3]) * dt);
    glm::vec3 drive = (want - velocity) / dt;
    if (GOAL3* pg = Pgoal(s); !controlled && pg && pg->accel > 0.0f) drive = cmm::LimitVectorLength(drive, pg->accel);   // 0x1205F0
    drive.z = 0.0f;
    AccelAloPos(palo, VecConvertXfs(rotation, nullptr, drive));   // 0x244828
    // the height spring (D_00325BA8 {50, 0, 0.5}) toward +0x248 (+ +0x24C while sinking)
    const glm::vec3 pos = glm::vec3(MatWorld(palo)[3]);
    float zWant = s.height + (s.mode >= 5 ? s.sink : 0.0f);
    if (s.mode == 7) zWant = s.height - 600.0f * std::min(3.0f, g_clock.t - s.tMode);
    static const SMP s_smp{50.0f, 0.0f, 0.5f};
    float dz = 0.0f;
    GSmooth(pos.z, zWant, dt, &s_smp, &dz);
    const glm::vec3 vWorld = VecConvertXfs(position->pxfRef, nullptr, glm::vec3(position->vel) + glm::vec3(position->aseg[3]) * dt);
    AccelAloPos(palo, glm::vec3(0.0f, 0.0f, (dz - vWorld.z) / dt));
}

// orig3 0x214370 (vt slot 78): a hit while sailing / in battle / nearly sunk, from a cannonball of another ship (or
// a ship's ram): the side hit by the impact's angle (both within the tilt range), the hit points less the damage
// (halved by the 0x3F power-up, quartered between the computer's ships), the cannons broken; none left: nearly sunk
// (5, the computer's ship in a battle the manager still holds) or sunk (7)
bool FAcceptShipContact(ALO* palo, CTMSG* pctm)
{
    SHIP3* ps = PshipFind(palo);
    if (!ps) return false;
    if (NPrint() >= 2)
        std::printf("ship3: %d/%d contact from %d (cid 0x%X) accepted 0x%X state %d mode %d\n", palo->oid, palo->iclone, pctm->ploSender ? pctm->ploSender->oid : -1,
                    pctm->ploSender ? unsigned(pctm->ploSender->Cid()) : 0u, unsigned(pctm->grfAccepted), pctm->nState, ps->mode);
    SHIP3& s = *ps;
    if (s.mode != 2 && s.mode != 4 && s.mode != 5) return false;
    if (!(pctm->grfAccepted & 2)) return false;
    if (s.mode == 5 && g_clock.t - s.tMode <= 3.0f) return false;   // 0x214320 (vt slot 80)
    LO* pfrom = pctm->ploSender;
    const bool fBall = pfrom && FIsLoDerivedFrom(pfrom, 0x59);
    LO* powner = fBall ? PloProjectileLauncher(pfrom) : pfrom;
    if (fBall && powner == palo) return false;
    if (!powner || !FShip3(powner)) return false;
    if (pfrom == s.ploLastHit && g_clock.t - s.tLastHitSender < 0.05f) return true;
    s.ploLastHit = pfrom;
    s.tLastHitSender = g_clock.t;
    if (powner != palo) s.ploHitBy = powner, s.tHitBy = g_clock.t;
    SHIP3* pown = PshipOf(powner);
    palo->SetField3(0, 0x184, static_cast<uint32_t>(reinterpret_cast<uintptr_t>(pfrom) & 0xFFFFFFFFu));   // 0x1F4DD8
    int damage = std::abs(pctm->nState);
    if (s.type == 0x3F) damage /= 2;
    if (s.phase == 2 && pown && pown->phase == s.phase) damage /= 4;
    // (test, tools/galleon3.sh: SLY3_GALLEONDMG=k, every hit k times as strong: short rounds)
    if (static const int s_k = std::getenv("SLY3_GALLEONDMG") ? std::atoi(std::getenv("SLY3_GALLEONDMG")) : 0; s_k > 1) damage *= s_k;
    if (pctm->nKill3) s.hp = {0, 0};
    else
    {
        s.side = -1;
        if (fBall)
        {
            const glm::vec3 r = VecToLocal(palo, VelAloPos(static_cast<ALO*>(pfrom)));
            const float angle = RadNormalize(std::atan2(r.y, std::fabs(r.x)));
            if (angle >= s.tilt.gMin && angle <= s.tilt.gMax) s.side = 2;
            else s.side = r.y < 0.0f ? 0 : 1;
        }
        else s.side = ToLocal(palo, PosOf(pfrom)).y > 0.0f ? 0 : 1;
        if (s.side == 0 || s.side == 1)
        {
            s.hp[size_t(s.side)] = std::max(0, s.hp[size_t(s.side)] - damage);
            if (fBall)
            {
                s.hpSave[size_t(s.side)] = std::max(0, s.hpSave[size_t(s.side)] - damage);
                UpdateBrokenCannons(s, s.side);
            }
        }
        else if (s.side == 2)
        {
            const int d = int(float(damage) * (s.phase == 2 ? 3.0f : 2.0f));
            for (int i = 0; i < 2; ++i)
            {
                s.hp[size_t(i)] = std::max(0, s.hp[size_t(i)] - d);
                if (fBall) s.hpSave[size_t(i)] = std::max(0, s.hpSave[size_t(i)] - d);
            }
            if (fBall) UpdateBrokenCannons(s, 0), UpdateBrokenCannons(s, 1);
        }
    }
    if (NPrint())
        std::printf("ship3: %d/%d hit by %d (%d/%d) side %d damage %d: %d / %d (t %.2f)\n", palo->oid, palo->iclone, pfrom ? pfrom->oid : -1, powner->oid, powner->iclone, s.side, damage, s.hp[0], s.hp[1], g_clock.t);
    if (s.hp[0] <= 0 || s.hp[1] <= 0)
    {
        if (s.phase == 2 && s.mode == 4 && FShipInBattle3(palo))
        {
            SetMode(s, 5);
            s.hp = {1, 1};
            Broadcast3(0xF, palo);
        }
        else
        {
            s.busy = 2;   // 0x215FD0(2): sunk
            SetMode(s, 7);
        }
    }
    else Broadcast3(s.phase == 2 ? 0xF : 0xA, palo);
    return true;
}

// orig3 0x213F08 -> 0x215640 (vt slot 31): the hit points, the cannons, the mode / submode, the height
void ResetShipRecord(SHIP3& s);
void ResetShip(LO* plo, LO*)
{
    if (SHIP3* ps = Pship(plo)) ResetShipRecord(*ps);
}
void ResetShipRecord(SHIP3& s)
{
    LO* plo = s.palo;
    s.hp = s.hpMax;
    s.hpSave = s.hpMax;
    for (int i = 0; i < 2; ++i)
        for (int j = 0; j < s.ccannon[size_t(i)]; ++j) SetCannonState(s.acannon[size_t(i)][size_t(j)], 0, 3.4028235e38f);
    if (s.mode == 3 && s.mapScreen) HideScreenObj(s.mapScreen);
    s.mode = -1;
    s.submode = -1;
    s.route.clear();
    SetMode(s, 0);
    if (s.phase == 2) SetSubmode(s, s.patrol ? 1 : 2);
    else SetSubmode(s, -1);
    s.busy = 0;
    s.sideFire = -1;
    SetType(s, -1);
    s.height = PosOf(plo).z;
}

LO* s_ploLastUser = nullptr;   // (NoteShipUse3: the last character to use a deck cannon, and when)
LO* s_puseLast = nullptr;
// (the cannons all have the oid 44908: the one the use belongs to, else the one of the script's cannon's instance id)
bool FCannonOfUse(LO* pc, LO* pkey)
{
    if (ALO* pa = dynamic_cast<ALO*>(pc); pa && s_puseLast)
        for (LO* ch : pa->aploChild)
            if (ch == s_puseLast) return true;
    if (s_puseLast) return false;
    return pc->oid == pkey->oid && pc->oidInstance == pkey->oidInstance;
}
float s_tLastUse = -100.0f;
struct INITSHIP3
{
    INITSHIP3()
    {
        RegisterLoUpdate(FN3_TAG | 0x215FD8, UpdateShip);
        RegisterSwPass(0x2267C0, [](SW* psw) {
            if (psw != g_psw || g_clock.dtReal <= 0.0f) return;
            const auto update = [](LO* player) {
                if (SHIP3* ship = PshipFind(player); ship && ship->mode == 3)
                {
                    // The ordinary pad-control pass is skipped while the chart is pausing the world.
                    if (PADCTL* pad = PpadOf(player)) UpdatePadctl(pad);
                    UpdateShipMapInput(*ship);
                }
            };
            update(PloPoCurrent(psw));
            if (split3::FActive())
                for (int seat = 1; seat < split3::kMaxSeats; ++seat) update(split3::PloPlayer(psw, seat));
        });
        // the scripts' setters (the field options) and methods
        static constexpr int s_aeset[] = {1955, 1956, 1957, 1959, 1962, 1973, 1974, 1975, 1976, 1977, 1978, 1979, 1980, 1981, 1982, 1983, 1984, 1990,
                                          1991, 1992, 1993, 1994, 2001, 2002, 2003, 2004, 2007, 2010, 2011, 2012};
        static std::unordered_map<int, int> s_mp;
        (void)s_mp;
#define SHIPSET(E) RegisterObjectSetter3(E, [](LO* plo, const CRef& r) { if (SHIP3* s = PshipOf(plo)) ApplyOption(*s, E, {r}); })
        SHIPSET(1955); SHIPSET(1956); SHIPSET(1957); SHIPSET(1959); SHIPSET(1962); SHIPSET(1973); SHIPSET(1974); SHIPSET(1975); SHIPSET(1976);
        SHIPSET(1977); SHIPSET(1978); SHIPSET(1979); SHIPSET(1980); SHIPSET(1981); SHIPSET(1982); SHIPSET(1983); SHIPSET(1984); SHIPSET(1990);
        SHIPSET(1991); SHIPSET(1992); SHIPSET(1993); SHIPSET(1994); SHIPSET(2001); SHIPSET(2002); SHIPSET(2003); SHIPSET(2004); SHIPSET(2007);
        SHIPSET(2010); SHIPSET(2011); SHIPSET(2012);
#undef SHIPSET
        RegisterObjectGetter3(1973, [](LO* plo) { CRef r; SHIP3* s = PshipOf(plo); r.SetS32(s ? s->mode : -1); return r; });
        RegisterObjectGetter3(1974, [](LO* plo) { CRef r; SHIP3* s = PshipOf(plo); r.SetS32(s ? s->phase : -1); return r; });
        RegisterObjectGetter3(1972, [](LO* plo) { CRef r; SHIP3* s = PshipOf(plo); r.SetS32(s ? s->side : -1); return r; });
        RegisterObjectGetter3(1975, [](LO* plo) { CRef r; SHIP3* s = PshipOf(plo); r.SetS32(s ? s->group : 0); return r; });
        RegisterObjectGetter3(1979, [](LO* plo) { CRef r; SHIP3* s = PshipOf(plo); r.SetF32(s ? s->length : 0.0f); return r; });
        RegisterObjectGetter3(1982, [](LO* plo) { CRef r; SHIP3* s = PshipOf(plo); r.SetF32(s ? s->range : 0.0f); return r; });
        RegisterObjectGetter3(2010, [](LO* plo) { CRef r; SHIP3* s = PshipOf(plo); r.SetS32(s ? s->busy : 0); return r; });
        RegisterObjectGetter3(1978, [](LO* plo) {
            CRef r;
            LO* owner = PloShipOwner3(plo);
            if (owner) r.SetBasic(owner);
            if (NPrint() >= 2) std::printf("ship3: %d's owner (1978): %d\n", plo ? plo->oid : -1, owner ? owner->oid : -1);
            return r;
        });
        // the methods (orig3 thunks 0x110AA8..0x1116A0)
        auto meth = [](uint32_t thunk, int eopid) {
            static std::unordered_map<uint32_t, int> s_mpe;
            s_mpe[thunk] = eopid;
            (void)s_mpe;
        };
        (void)meth;
        RegisterObjectMethod3(0x110AA8, [](LO* plo, const std::vector<CRef>& a) { if (SHIP3* s = PshipFind(plo)) ApplyOption(*s, 1954, a); return CRef(TAGK_Void); });
        RegisterObjectMethod3(0x110B30, [](LO* plo, const std::vector<CRef>& a) { if (SHIP3* s = PshipFind(plo)) ApplyOption(*s, 1961, a); return CRef(TAGK_Void); });
        RegisterObjectMethod3(0x110BA8, [](LO* plo, const std::vector<CRef>& a) {
            CRef r; SHIP3* s = PshipOf(plo); const int i = a.empty() ? 0 : NOf(a[0]) & 1; r.SetS32(s ? s->hp[size_t(i)] : 0); return r; });
        RegisterObjectMethod3(0x110D78, [](LO* plo, const std::vector<CRef>& a) {
            CRef r; SHIP3* s = PshipOf(plo); const int i = a.empty() ? 0 : NOf(a[0]) & 1; r.SetS32(s ? s->hpMax[size_t(i)] : 0); return r; });
        RegisterObjectMethod3(0x110F48, [](LO* plo, const std::vector<CRef>& a) {
            CRef r; SHIP3* s = PshipOf(plo); const int i = a.empty() ? 0 : NOf(a[0]) & 1; r.SetS32(s ? s->hpSave[size_t(i)] : 0); return r; });
        RegisterObjectMethod3(0x110C28, [](LO* plo, const std::vector<CRef>& a) { if (SHIP3* s = PshipFind(plo)) ApplyOption(*s, 1964, a); return CRef(TAGK_Void); });
        RegisterObjectMethod3(0x110CD0, [](LO* plo, const std::vector<CRef>& a) { if (SHIP3* s = PshipFind(plo)) ApplyOption(*s, 1965, a); return CRef(TAGK_Void); });
        RegisterObjectMethod3(0x110DF8, [](LO* plo, const std::vector<CRef>& a) { if (SHIP3* s = PshipFind(plo)) ApplyOption(*s, 1967, a); return CRef(TAGK_Void); });
        RegisterObjectMethod3(0x110EA0, [](LO* plo, const std::vector<CRef>& a) { if (SHIP3* s = PshipFind(plo)) ApplyOption(*s, 1968, a); return CRef(TAGK_Void); });
        RegisterObjectMethod3(0x110FC8, [](LO* plo, const std::vector<CRef>& a) { if (SHIP3* s = PshipFind(plo)) ApplyOption(*s, 1970, a); return CRef(TAGK_Void); });
        RegisterObjectMethod3(0x111070, [](LO* plo, const std::vector<CRef>& a) { if (SHIP3* s = PshipFind(plo)) ApplyOption(*s, 1971, a); return CRef(TAGK_Void); });
        RegisterObjectMethod3(0x111118, [](LO* plo, const std::vector<CRef>& a) { if (SHIP3* s = PshipFind(plo)) ApplyOption(*s, 1989, a); return CRef(TAGK_Void); });
        // 1995 0x218B68: out (mode 6, the manager told); 1996 0x218BA0: sunk by the script (phase 3, mode 7)
        // (0x218B68 = SetMode(6) then 0x21A570: the player's ship parked beside it, not the battle's item gone 0x21A450:
        // the boarding (Ep5's 58082) takes the crippled ship out of the fight; its capture (1996) ends the battle)
        RegisterObjectMethod3(0x1111E0, [](LO* plo, const std::vector<CRef>&) {
            if (SHIP3* s = PshipOf(plo)) { SetMode(*s, 6); ParkBeside3(plo); }
            return CRef(TAGK_Void);
        });
        RegisterObjectMethod3(0x111258, [](LO* plo, const std::vector<CRef>&) {
            if (SHIP3* s = PshipOf(plo)) { s->busy = 3; s->fFaded = true; SetMode(*s, 7); OnShipOut3(plo); }   // (captured: 0x215FD0(3))
            return CRef(TAGK_Void);
        });
        // 1997 0x2112D0 -> 0x218358: the cannon given fires its side's broadside (the deck's cannons, used by the player)
        RegisterObjectMethod3(0x1112D0, [](LO* plo, const std::vector<CRef>& a) {
            LO* pkey = !a.empty() ? dynamic_cast<LO*>(a[0].m_pbasic) : nullptr;
            if (!pkey && plo && !a.empty()) pkey = PloRef(plo, a[0]);
            if (!pkey || !g_psw) return CRef(TAGK_Void);
            // (PC: a copied ship's deck cannon script names the template's cannon (the scripts' oids find the first instance):
            // the cannon of that id on the ship its user (the use just made) sails, so each player fires its own ship's
            // guns; in the free-for-all's extra copies the template's slot otherwise fired player 1's ship)
            if (s_ploLastUser && g_clock.t - s_tLastUse < 2.0f)
                for (LO* p : g_psw->mpcidaplo[CID_SHIP])
                    if (SHIP3* s = PshipOf(p); s && s->owner == s_ploLastUser)
                        for (int g = 0; g < 2; ++g)
                            for (int i = 0; i < s->ccannon[size_t(g)]; ++i)
                                if (LO* pc = s->acannon[size_t(g)][size_t(i)].cannon; pc && FCannonOfUse(pc, pkey))
                                {
                                    if (NPrint()) std::printf("ship3: %d/%d broadside %d by its user %d's cannon %d/%d (t %.2f)\n", p->oid, p->iclone, g, s_ploLastUser->oid, pc->oid, pc->iclone, g_clock.t);
                                    s_ploLastUser = nullptr;
                                    RestartSide(*s, &s->acannon[size_t(g)][size_t(i)], g);
                                    return CRef(TAGK_Void);
                                }
            // (the cannon's ship: the one whose slot holds this cannon; a copy's cannon names its template's ship in its
            // option 2149 natively, the template being out of the world: the Galleon Duel's two copies of 44092)
            for (LO* p : g_psw->mpcidaplo[CID_SHIP])
                if (SHIP3* s = PshipOf(p))
                    for (int g = 0; g < 2; ++g)
                        for (int i = 0; i < s->ccannon[size_t(g)]; ++i)
                            if (s->acannon[size_t(g)][size_t(i)].cannon == pkey)
                            {
                                if (NPrint()) std::printf("ship3: %d/%d broadside %d by cannon %d/%d (t %.2f)\n", p->oid, p->iclone, g, pkey->oid, pkey->iclone, g_clock.t);
                                RestartSide(*s, &s->acannon[size_t(g)][size_t(i)], g);
                                return CRef(TAGK_Void);
                            }
            return CRef(TAGK_Void);
        });
        RegisterObjectMethod3(0x111618, [](LO* plo, const std::vector<CRef>& a) { if (SHIP3* s = PshipFind(plo); s && !a.empty() && s->acidCollide.size() < 4) s->acidCollide.push_back(NOf(a[0])); return CRef(TAGK_Void); });
        RegisterObjectMethod3(0x1116A0, [](LO* plo, const std::vector<CRef>& a) { if (SHIP3* s = PshipFind(plo); s && !a.empty() && s->aoidCollide.size() < 4) s->aoidCollide.push_back(IdOf(a[0])); return CRef(TAGK_Void); });
        RegisterObjectMethod3(0x111358, [](LO* plo, const std::vector<CRef>& a) { if (SHIP3* s = PshipFind(plo)) ApplyOption(*s, 2000, a); return CRef(TAGK_Void); });
    }
} s_initship3;
// orig3 0x2149A0 (vt slot 65, the overlap kind): with lists, 2 (collides) with a listed class or object, else 1
// (passes); without, the ALO's
int OverlapKindShip(ALO* palo, ALO* pother)
{
    SHIP3* ps = PshipFind(palo);
    if (NPrint() >= 3 && pother && FIsLoDerivedFrom(pother, 0x59))
    {
        static int s_c = 0;
        if (++s_c % 20 == 1) std::printf("ship3: %d (%p) overlap with ball %d (t %.2f)\n", palo->oid, (void*)palo, pother->oid, g_clock.t);
    }
    if (ps && (!ps->acidCollide.empty() || !ps->aoidCollide.empty()))
    {
        for (int cid : ps->acidCollide)
            if (cid >= 0 && FIsLoDerivedFrom(pother, CID(cid))) return 2;
        for (int oid : ps->aoidCollide)
            if (pother->oid == oid || pother->oidInstance == oid) return 2;
        return 1;
    }
    using PFN = int (*)(ALO*, ALO*);
    if (PFN pfn = reinterpret_cast<PFN>(PvNativeFn(0x1F4FC8))) return pfn(palo, pother);
    return 0;
}
// orig3 0x214928 (vt slot 19, Sly 2's 17: the physics update): the ALO's (0x23C970), then +0x550 cleared
void UpdateShipPhys(ALO* palo)
{
    UpdateAloPhys(palo);
    if (SHIP3* ps = PshipFind(palo)) ps->windOwn = 0;
}
// orig3 0x213F68 (vt slot 32, Sly 2's 27: the pooled object's detach): SO's (0x1F3C80), the screen object +0x430
// (EOPID 1994) hidden (its vt slot 54: SCREENOBJ 0x260FE8 = HideScreenObj), and the engine sound +0x548 stopped
// (0x244CA8(snd, 0) / the reference cleared: natively the engine sound 0x217040 is not ported, so none is held)
void DetachShip32(LO* plo, LO* pproxy)
{
    DetachSoBase32(plo, pproxy);
    if (SHIP3* ps = PshipFind(plo))
    {
        if (ps->fx) HideScreenObj(ps->fx);
        if (ps->mode == 3 && ps->mapScreen) HideScreenObj(ps->mapScreen);
    }
}
// orig3 0x215008 (vt slot 63, Sly 2's 60: the own contacts of the ship with another object's entry k): the ALO's
// (0x23EDD0: none); an entry of a class 0x62 object (the wind barriers) is tested against +0x544, which nothing in the
// executable writes (its one reference is this read), so it never touches the hull; any other entry against the
// resource entry +0x560 (InitShip): k a sphere (its bit 49, the 0x20000 flag) by MarkSphereBsp (0x1CD858(SW, k, res)),
// else MarkBspBsp (0x1CC790(SW, res, k, the tree arguments)), into the caller's list
void ShipOwnContacts3(ALO* palo, SOE* k, int, const BSPREF&, int iroot, XP** ppxp)
{
    if (!k || !k->palo || !ppxp) return;
    if (FCidDerivedFrom(k->palo->Cid(), S3CID(0x62))) return;
    SHIP3* ps = PshipFind(palo);
    SOE* pres = ps ? ps->psoeResource : nullptr;
    if (!pres || pres == k) return;
    if (k->f49) MarkSphereBspContacts(k, pres, nullptr, ppxp);
    else MarkBspBspContacts(pres, k, k->bsp.abspn, k->bsp.abspn.empty() ? IBSP_NONE : iroot, ppxp);
}
// orig3 0x214A70: the outline's points in the world (the path's points by its matrix) and one edge plane per
// consecutive pair (the normal: the edge x z, through the edge's first point)
void OutlineWorld(LO* shape, std::vector<glm::vec3>* papos, std::vector<glm::vec4>* paplane)
{
    papos->clear();
    paplane->clear();
    const CRV* pcrv = PcrvFromLo(shape);
    if (!pcrv) return;
    const glm::mat4 m = MatWorldLox(shape);
    for (const glm::vec3& p : pcrv->apos) papos->push_back(glm::vec3(m * glm::vec4(p, 1.0f)));
    for (size_t j = 0; j + 1 < papos->size(); ++j)
    {
        const glm::vec3 e = (*papos)[j + 1] - (*papos)[j];
        glm::vec3 n = glm::cross(e, glm::vec3(0.0f, 0.0f, 1.0f));
        const float l = glm::length(n);
        n = l > 0.0f ? n / l : glm::vec3(0.0f);
        paplane->push_back(glm::vec4(n, glm::dot(n, (*papos)[j])));   // 0x119EA8
    }
}
// orig3 0x214C40: the point deepest inside the planes (each point's largest plane distance, stopping at the first one
// in front of it; the smallest of those below 0)
void DeepestPoint(int cpos, const std::vector<glm::vec3>& apos, const std::vector<glm::vec4>& aplane, float* pdepth, glm::vec3* ppos,
                  glm::vec4* pplane)
{
    float best = 0.0f;
    for (int i = 0; i < cpos && i < int(apos.size()); ++i)
    {
        float dist = -FLT_MAX;   // (D_00325BB8)
        glm::vec4 hit(0.0f);
        for (const glm::vec4& pl : aplane)
        {
            const float d = glm::dot(glm::vec3(pl), apos[size_t(i)]) - pl.w;
            if (dist < d)
            {
                dist = d;
                hit = pl;
                if (dist >= 0.0f) break;
            }
        }
        if (dist < best)
        {
            best = dist;
            *pplane = hit;
            *ppos = apos[size_t(i)];
        }
    }
    *pdepth = best;
}
// orig3 0x214F88 (the ships' vt slot 64, the pair test after the entries' contacts): once per pair of ships that both
// have an outline (+0x564, EOPID 2016) and a resource entry (+0x560): 0x214DA8 - both outlines upright (the matrix's
// z.z at least 0.5), each one's points against the other's planes; overlapping, the deeper point a contact of kind 10
// between the resource entries (0x1CB8B0)
void ShipPairContacts3(ALO* palo, ALO* paloOther, XP** ppxp)
{
    if (!palo || !paloOther || palo >= paloOther || !ppxp) return;
    if (!FShip3(palo) || !FShip3(paloOther)) return;
    SHIP3* pa = PshipFind(palo);
    SHIP3* pb = PshipFind(paloOther);
    if (!pa || !pb || !pa->shape || !pb->shape || !pa->psoeResource || !pb->psoeResource) return;
    if (MatWorldLox(pa->shape)[2][2] < 0.5f || MatWorldLox(pb->shape)[2][2] < 0.5f) return;
    std::vector<glm::vec3> aposA, aposB;
    std::vector<glm::vec4> aplaneA, aplaneB;
    OutlineWorld(pa->shape, &aposA, &aplaneA);
    OutlineWorld(pb->shape, &aposB, &aplaneB);
    if (aposA.size() < 2 || aposB.size() < 2) return;
    float depthA = 0.0f, depthB = 0.0f;
    glm::vec3 posA(0.0f), posB(0.0f);
    glm::vec4 planeA(0.0f), planeB(0.0f);
    DeepestPoint(int(aposA.size()) - 1, aposA, aplaneB, &depthA, &posA, &planeA);
    DeepestPoint(int(aposB.size()) - 1, aposB, aplaneA, &depthB, &posB, &planeB);
    if (depthA >= 0.0f && depthB >= 0.0f) return;
    if (depthA < depthB) PxpAddSw(pa->psoeResource, pb->psoeResource, posA, glm::vec3(planeA), 10, nullptr, nullptr, ppxp, depthA);
    else PxpAddSw(pb->psoeResource, pa->psoeResource, posB, glm::vec3(planeB), 10, nullptr, nullptr, ppxp, depthB);
    if (NPrint() >= 2) std::printf("ship3: %d / %d outlines touch (depth %.1f / %.1f, t %.2f)\n", palo->oid, paloOther->oid, depthA, depthB, g_clock.t);
}
NATIVEFN3(0x215008, ShipOwnContacts3);
struct INITSHIPPAIR3 { INITSHIPPAIR3() { g_pfnPairContacts3 = ShipPairContacts3; } } s_initshippair3;
NATIVEFN3(0x214928, UpdateShipPhys);
NATIVEFN3(0x213F68, DetachShip32);
NATIVEFN3(0x2149A0, OverlapKindShip);
NATIVEFN3(0x214028, ShipForces);
NATIVEFN3(0x214370, FAcceptShipContact);
NATIVEFN3(0x213F08, ResetShip);
}  // namespace

// the wind's heading (D_0047A2C8, SW +0x4E48): also the warp items' wave direction (wr.cpp, orig3 0x28A920)
float RadWind3() { return WindHeading(); }

bool FShip3(const LO* plo) { return plo && plo->pcls && FIsLoDerivedFrom(plo, CID_SHIP); }

LO* PloShipOwner3(LO* ship)
{
    const SHIP3* s = PshipOf(ship);
    return s ? s->owner : nullptr;
}

void SetShipOwner3(LO* ship, LO* owner)
{
    if (SHIP3* s = PshipOf(ship)) s->owner = owner;
}

// orig3 0x002151E8 (vt slot 90, a power-up given (the SO option 947, 0x10A4A0)): a ship whose character has its pad
// (phase +0x1B8 1) takes the next of its shuffled power-ups (+0x4F0: 0x213C90's {0x3E..0x42} unless the computer's,
// phase 2) through 0x215388. Returns the power-up (-1: none)
int GiveShipPowerup3(LO* plo)
{
    SHIP3* ps = FShip3(plo) ? PshipFind(plo) : nullptr;
    if (!ps || ps->phase != 1) return -1;
    static std::unordered_map<const LO*, std::pair<std::vector<int>, int>> s_mpbag;
    auto& bag = s_mpbag[plo];
    if (bag.first.empty()) bag = {{0x3E, 0x3F, 0x40, 0x41, 0x42}, -1};
    const int type = NNextShuffled3(bag.first, bag.second);
    SetType(*ps, type);
    if (NPrint()) std::printf("ship3: %d power-up 0x%X\n", plo->oid, type);
    return type;
}

// (cmfocus3.cpp, orig3 0x214820: the ships' vt slot 85) the ship's length (+0x220, EOPID 1979)
float GShipLength3(LO* plo)
{
    SHIP3* ps = FShip3(plo) ? Pship(plo) : nullptr;
    return ps ? ps->length : 0.0f;
}

// orig3 0x00215248 (vt slot 88, a pickup collected, pickup.cpp GivePickupToCollector3): from a class 0x6C pickup with
// its split flag (+0x1B0) a random amount in +0x1A0..+0x1A4 shared between the sides' hit points (the lower side topped
// up first, the rest halved, an odd point to the port side: 0x2157D0, then the cannons' share 0x215808 from the new
// values); without, a random amount in +0x1A8..+0x1AC more coins (0x185328) (MODES-13)
void AddCoins3(int n);   // pickup.cpp
void TakePickupShip3(LO* pso, LO* ppickup)
{
    if (!pso || !ppickup || !FShip3(pso) || !FIsLoDerivedFrom(ppickup, 0x6C)) return;
    SHIP3* ps = Pship(pso);
    if (!ps) return;
    SHIP3& s = *ps;
    // PAL 0x1F96F0 / USA 0x1F9278 initialize the reward ranges before
    // the crate's optional overrides. A missing range used to pay zero.
    auto g = [&](uint32_t ib, float fallback) {
        return std::bit_cast<float>(ppickup->U32Field3(0, ib, std::bit_cast<uint32_t>(fallback)));
    };
    if (ppickup->U32Field3(0, 0x1B0, 0))
    {
        int amount = static_cast<int>(GRandInRange(g(0x1A0, 25.0f), g(0x1A4, 50.0f)));
        const int first = s.hp[0], second = s.hp[1], diff = first - second;
        int addFirst = 0, addSecond = 0;
        if (diff < 0) addFirst = std::min(amount, -diff);
        else if (diff > 0) addSecond = std::min(amount, diff);
        amount -= addSecond + addFirst;
        const bool odd = amount & 1;
        amount /= 2;
        if (odd) { addSecond += amount; addFirst = addFirst + 1 + amount; }
        else { addFirst += amount; addSecond += amount; }
        SetHp(s, first + addFirst, second + addSecond);
        SetHpSave(s, s.hp[0] + addFirst, s.hp[1] + addSecond);
        if (NPrint() >= 1) std::printf("ship3: %d took pickup %d: hp %d / %d\n", pso->oid, ppickup->oid, s.hp[0], s.hp[1]);
    }
    else
    {
        const int coins = static_cast<int>(GRandInRange(g(0x1A8, 5.0f), g(0x1AC, 15.0f)));
        AddCoins3(coins);
        if (NPrint() >= 1) std::printf("ship3: %d took pickup %d: %d coins\n", pso->oid, ppickup->oid, coins);
    }
}

int NShipMode3(const LO* plo)
{
    SHIP3* ps = PshipFind(plo);
    return ps ? ps->mode : -1;
}
bool FShipHp3(const LO* plo, int* pport, int* pstarboard, int* pmaxPort, int* pmaxStarboard)
{
    SHIP3* ps = PshipFind(plo);
    if (!ps) return false;
    if (pport) *pport = ps->hp[0];
    if (pstarboard) *pstarboard = ps->hp[1];
    if (pmaxPort) *pmaxPort = ps->hpMax[0];
    if (pmaxStarboard) *pmaxStarboard = ps->hpMax[1];
    return true;
}

// orig3 0x2147B0 (vt slot 83): a pad taken sails the ship (mode 2); released: idle (0) unless in battle / the map
void OnShipEnable3(LO* plo, int n)
{
    SHIP3* ps = PshipOf(plo);
    if (!ps) return;
    if (n == -1)
    {
        if (ps->phase != 1 && ps->mode != 1) SetMode(*ps, 0);
        return;
    }
    SetMode(*ps, 2);
}

bool FSeaTrialControls3()
{
    if (!g_psw || !sly3::FModTestWorld(g_psw)) return false;
    LO* player = PloPoCurrent(g_psw);
    if (!player) return false;
    if (SHIP3* ship = PshipFind(player); ship && FManualHelm(*ship)) return true;
    for (const auto& entry : s_mpship)
    {
        const auto& ship = entry.second;
        if (ship.psw == g_psw && ship.serial == g_psw->serial && ship.fInit && ship.fSeaTrial &&
            ship.fTrialHelmPrepared && ship.mode == 4 && ship.phase == 1 && ship.owner == player) return true;
    }
    return false;
}

unsigned GrfShipSteer3(LO* plo)
{
    SHIP3* ps = PshipFind(plo);
    if (!ps) return 0;
    PADCTL* ppad = PpadSteer(*ps);
    if (NPrint() >= 3)
    {
        static float s_t = -1.0f;
        if (g_clock.t - s_t > 1.0f)
        {
            s_t = g_clock.t;
            PADCTL* pown = ps->owner ? PpadctlOfSo3(ps->owner) : nullptr;
            std::printf("ship3: %d steer pad %p grf 0x%X (owner pad %p control %d grf 0x%X)\n", plo->oid, (void*)ppad, ppad ? ppad->grfbtn : 0u, (void*)pown,
                        pown ? pown->nControl : -9, pown ? pown->grfbtn : 0u);
        }
    }
    if (ps->fAuto) return ps->grfAuto;
    if (!ppad) return 0;
    unsigned grf = ppad->grfbtn & 3u;
    return grf;
}

void ResetShips3() { s_mpship.clear(); }

// (the harness, tools/galleon3.sh: SLY3_GALLEONAUTO=mask of seats) a seat's character on its ship in a battle plays by
// itself: the steering that keeps the nearest enemy abeam (or closes to the guns' range), and every 6 s the character put
// at a ready cannon's use point of the side facing the enemy, the use started (UseObjectBy: the cannon's Sly 3 script fires
// the side), as the route step "broadside" does for the first player
void UpdateGalleonAuto3()
{
    static const unsigned s_mask = std::getenv("SLY3_GALLEONAUTO") ? unsigned(std::strtoul(std::getenv("SLY3_GALLEONAUTO"), nullptr, 0)) : 0u;
    if (!s_mask || !g_psw) return;
    for (int i = 0; i < 4; ++i)
    {
        LO* pchar = split3::FActive() ? split3::PloPlayer(g_psw, i) : (i == 0 ? PloPoCurrent(g_psw) : nullptr);
        if (!pchar) continue;
        SHIP3* ps = nullptr;
        for (LO* p : g_psw->mpcidaplo[CID_SHIP])
            if (SHIP3* q = PshipFind(p); q && q->owner == pchar && q->mode == 4) ps = q;
        if (!ps) continue;
        ps->fAuto = (s_mask >> i) & 1;
        if (!ps->fAuto) continue;
        glm::vec3 pos(0.0f), vel(0.0f);
        float heading = 0.0f;
        unsigned grf = 0;
        bool fUse = false;
        if (!FShipBroadside3(pchar, &pos, &heading, &vel, &grf, &fUse)) continue;
        ps->grfAuto = grf;
        if (fUse && g_clock.t - ps->tAutoUse > 6.0f && FIsLoDerivedFrom(pchar, S3CID(0x30)))
        {
            ps->tAutoUse = g_clock.t;
            ALO* pa = static_cast<ALO*>(pchar);
            SetAloPos(pa, pos);
            SetAloVelocityTo(pa, vel);
            // the use point's object: the cannon's use the step found (its position)
            LO* puse = nullptr;
            float best = 1e9f;
            for (int side = 0; side < 2; ++side)
                for (int k = 0; k < ps->ccannon[size_t(side)]; ++k)
                    if (ALO* pc = dynamic_cast<ALO*>(ps->acannon[size_t(side)][size_t(k)].cannon))
                        for (LO* ch : pc->aploChild)
                            if (ch && ch->Cid() == 0x21 && glm::length(PosLoWorld(ch) - pos) < best) best = glm::length(PosLoWorld(ch) - pos), puse = ch;
            if (puse && PactorFromLo(pchar)) UseObjectBy(puse, PactorFromLo(pchar));
            if (NPrint()) std::printf("ship3: auto seat %d (%d) uses %d on %d (t %.2f)\n", i, pchar->oid, puse ? puse->oid : -1, ps->palo->oid, g_clock.t);
        }
    }
}

void FadeAloIn(ALO* palo, float dt);   // asegevent.cpp (orig3 0x2412F8)
void RestoreShip3(LO* plo)
{
    SHIP3* ps = PshipOf(plo);
    if (!ps || !g_psw) return;
    if (!plo->fInWorld || plo->fRemoved) AddLo(g_psw, plo);
    FadeAloIn(ps->palo, 0.0f);
    SetAloVelocityTo(ps->palo, glm::vec3(0.0f));
    SetAloAngVelocityTo(ps->palo, glm::vec3(0.0f));
    ResetShipRecord(*ps);
    if (NPrint()) std::printf("ship3: %d restored (option 948, t %.2f)\n", plo->oid, g_clock.t);
}


// (the harness, route.cpp's "sail" step) the steering buttons for the ship the player sails (or steers from its deck):
// L2 (0x1) turns it to port (the heading up), R2 (0x2) to starboard, toward pos; *pdist its horizontal distance
bool FSailToward3(LO* plo, const glm::vec3& pos, unsigned* pgrf, float* pdist)
{
    SHIP3* ps = PshipFind(plo);
    if (!ps && g_psw)
        for (LO* p : g_psw->mpcidaplo[CID_SHIP])
            if (SHIP3* q = PshipFind(p); q && q->phase == 1 && q->owner == plo) ps = q;
    if (!ps) return false;
    const glm::vec3 d = pos - PosOf(ps->palo);
    *pdist = LenXY(d);
    const float err = RadNormalize(Atan2Of(d) - Heading(ps->palo));
    *pgrf = err > 0.08f ? 1u : err < -0.08f ? 2u : 0u;
    return true;
}

// (the harness, route.cpp's "broadside" step) the player on the deck of a ship in battle (phase 1): the use point of a
// ready cannon (state 1) on the side that faces the nearest enemy ship (side 0: port, the enemy at local y > 0), the
// heading toward the cannon, the ship's velocity; *pgrf the steering that keeps the enemy abeam (L2 0x1 / R2 0x2)
bool FShipBroadside3(LO* plo, glm::vec3* ppos, float* pheading, glm::vec3* pvel, unsigned* pgrf, bool* pfUse)
{
    *pfUse = false;
    if (!g_psw || !plo) return false;
    SHIP3* ps = nullptr;
    for (LO* p : g_psw->mpcidaplo[CID_SHIP])
        if (SHIP3* q = PshipFind(p); q && q->phase == 1 && q->owner == plo && q->mode == 4) ps = q;
    if (!ps) return false;
    // (the nearest ship still afloat: PshipNearest also gave a sunk one (mode 7), which the free-for-all's rounds keep in
    // the world: the bots of three / four players steered at wrecks)
    SHIP3* pt = nullptr;
    {
        float best = 3.4e38f;
        for (SHIP3* po : AshipWorld())
        {
            if (po == ps || po->mode < 2 || po->mode > 5 || !po->palo->fInWorld) continue;
            const glm::vec3 d = PosOf(ps->palo) - PosOf(po->palo);
            if (const float dd = glm::dot(d, d); dd < best) best = dd, pt = po;
        }
    }
    if (!pt) return false;
    // (the enemy nearly sunk (mode 5): its boarding point, a use (class 0x21) of the ship in the world)
    if (pt->mode == 5)
    {
        std::function<LO*(LO*)> findUse = [&](LO* p) -> LO* {
            ALO* pa = dynamic_cast<ALO*>(p);
            if (!pa) return nullptr;
            for (LO* ch : pa->aploChild)
            {
                if (ch && ch->Cid() == 0x21 && ch->fInWorld && !ch->fRemoved) return ch;
                if (LO* q = findUse(ch)) return q;
            }
            return nullptr;
        };
        *pgrf = 0;
        if (LO* puse = findUse(pt->palo))
        {
            *ppos = PosLoWorld(puse);
            *pheading = Heading(pt->palo);
            *pvel = VelAloPos(pt->palo);
            *pfUse = true;
            if (NPrint() >= 2) std::printf("ship3: boarding use %d of %d at %.0f %.0f %.0f\n", puse->oid, pt->palo->oid, ppos->x, ppos->y, ppos->z);
        }
        return true;
    }
    const glm::vec3 local = ToLocal(ps->palo, PosOf(pt->palo));
    const int side = local.y > 0.0f ? 0 : 1;
    // keep the enemy abeam: its bearing toward +-90 degrees
    const float bearing = Atan2Of(local);
    // (beyond 3/4 of the guns' range: bow on toward it; nearer: abeam)
    const float want = LenXY(local) > ps->range * 0.75f ? 0.0f : (side == 0 ? kHalfPi : -kHalfPi);
    const float err = RadNormalize(bearing - want);
    *pgrf = err > 0.15f ? 1u : err < -0.15f ? 2u : 0u;   // (a left turn (L2) brings the bearing down)
    if (static const bool s_f = std::getenv("SLY3_BROADSIDEDBG") != nullptr; s_f)
    {
        static std::unordered_map<const LO*, float> s_mpt;
        if (g_clock.t - s_mpt[plo] > 2.0f)
            s_mpt[plo] = g_clock.t, std::printf("ship3: broadside %d: target clone %d mode %d dist %.0f bearing %.2f want %.2f err %.2f grf %u rudder %.2f heading %.2f\n", plo->oid,
                                                pt->palo->iclone, pt->mode, LenXY(local), bearing, want, err, *pgrf, ps->rudder, Heading(ps->palo));
    }
    // (the guns reach only a few degrees around the beam (+0x3F0 / +0x3F4): the use only with the enemy abeam, in range)
    int sideFire = want == 0.0f || std::fabs(err) > ps->yawB + 0.05f ? -1 : side;
    // (three / four ships: another afloat ship abeam in range on either side is fired at too, while the steering keeps on
    // the nearest)
    if (sideFire < 0)
        for (SHIP3* po : AshipWorld())
        {
            if (po == ps || po == pt || po->mode < 2 || po->mode > 5 || !po->palo->fInWorld) continue;
            const glm::vec3 l = ToLocal(ps->palo, PosOf(po->palo));
            if (LenXY(l) > ps->range) continue;
            const int sd = l.y > 0.0f ? 0 : 1;
            if (std::fabs(RadNormalize(Atan2Of(l) - (sd == 0 ? kHalfPi : -kHalfPi))) <= ps->yawB) { sideFire = sd; break; }
        }
    if (sideFire < 0) return true;
    const int sideWant = sideFire;
    for (int i = 0; i < ps->ccannon[size_t(sideWant)]; ++i)
    {
        CANNON3& c = ps->acannon[size_t(sideWant)][size_t(i)];
        if (c.state != 1 || !c.cannon) continue;
        ALO* pcannon = dynamic_cast<ALO*>(c.cannon);
        LO* puse = nullptr;
        if (pcannon)
            for (LO* ch : pcannon->aploChild)
                if (ch && ch->Cid() == 0x21) puse = ch;
        const glm::vec3 posCannon = PosOf(c.cannon);
        const glm::vec3 posUse = puse ? PosLoWorld(puse) : posCannon;
        if (NPrint() >= 3 && puse)
            std::printf("ship3: broadside use %d (cid 0x%X) in world %d removed %d at %.0f %.0f %.0f, cannon %d at %.0f %.0f %.0f\n", puse->oid, unsigned(puse->Cid()),
                        int(puse->fInWorld), int(puse->fRemoved), posUse.x, posUse.y, posUse.z, c.cannon->oid, posCannon.x, posCannon.y, posCannon.z);
        glm::vec3 d = posCannon - posUse;
        d.z = 0.0f;
        *ppos = posUse;
        *pheading = glm::length(d) > 1.0f ? Atan2Of(d) : Heading(ps->palo) + (sideWant == 0 ? kHalfPi : -kHalfPi);
        *pvel = VelAloPos(ps->palo);
        *pfUse = true;
        return true;
    }
    return true;   // (no ready cannon: the steering only, no use point)
}

// ---- the battle manager (class 0x9B, the global object 1943; orig3 0x219768..0x21A720) ----
// The scripts start a battle with method 2019 (0x111728 -> 0x219F70: the player's ship and the list of the
// computer's ships; the others leave the world), end it with 2020 (0x21A418); 2021 (+0xAC) marks the two-player battle
// (both ships count). While it runs the HUD 1944 counts the computer's ships (its +0x124 left, +0x120 sunk); when none is
// left the tally 1945 lists each ship sunk (2) / captured (3) with its reward in coins (states 2..8), then the player's
// ship sails again (mode 2).
namespace
{
struct BATTLE3
{
    SW* psw = nullptr;
    uint32_t serial = 0;                  // (native: a reloaded world can reuse the SW's address)
    LO* plo = nullptr;                    // the object 1943
    int state = 0;                        // +0x5C
    float tState = 0.0f, tStateReal = 0.0f;
    LO* target = nullptr;                 // +0x40: the player's ship (the one that started it)
    std::vector<LO*> aitem;               // +0x44 (at most 5)
    struct SLOT { LO* item = nullptr; int value = 0; };
    std::vector<SLOT> aslot;              // +0x6C (the tally's rows)
    int index = 0, counter = 0;           // +0x98 / +0x9C
    LO* hud = nullptr;                    // +0xA0 (1944)
    LO* panel = nullptr;                  // +0xA4 (1945)
    int fNoSave = 0;                      // +0xA8 (the start's flag)
    int fTwoPlayer = 0;                   // +0xAC (EOPID 2021)
    bool fPaused = false;                 // +0x68
    int cSunkHud = 0;                     // (the HUD's +0x120)
};
BATTLE3 s_battle;
BATTLE3& Battle()
{
    if (s_battle.psw != g_psw || (g_psw && s_battle.serial != g_psw->serial))
    {
        s_battle = BATTLE3{};
        s_battle.psw = g_psw;
        s_battle.serial = g_psw ? g_psw->serial : 0;
        if (g_psw)
        {
            s_battle.plo = PloFindSwObjectByOid(g_psw, 1943);
            s_battle.hud = PloFindSwObjectByOid(g_psw, 1944);     // 0x2196D0 (kind 0x405)
            s_battle.panel = PloFindSwObjectByOid(g_psw, 1945);
            if (NPrint())
                std::printf("ship3: battle manager %p hud %d (cid 0x%X) panel %d (cid 0x%X)\n", (void*)s_battle.plo, s_battle.hud ? s_battle.hud->oid : -1,
                            s_battle.hud ? unsigned(s_battle.hud->Cid()) : 0u, s_battle.panel ? s_battle.panel->oid : -1, s_battle.panel ? unsigned(s_battle.panel->Cid()) : 0u);
        }
    }
    return s_battle;
}
int CItemsLeft(BATTLE3& b)   // 0x21A720
{
    int c = 0;
    for (LO* p : b.aitem)
    {
        if (p == b.target && !b.fTwoPlayer) continue;
        SHIP3* ps = PshipFind(p);
        if (ps && !ps->busy) ++c;
    }
    return c;
}
void SetBattleState(BATTLE3& b, int st);
void TallyBattle(BATTLE3& b)   // 0x21A300
{
    b.aslot.clear();
    b.index = 0;
    b.counter = 0;
    for (LO* p : b.aitem)
    {
        SHIP3* ps = PshipFind(p);
        if (!ps || !ps->busy) continue;
        BATTLE3::SLOT sl;
        sl.item = p;
        if (ps->busy == 3) sl.value = int(GRandInRange(ps->reward3.gMin, ps->reward3.gMax));
        else if (ps->busy == 2) sl.value = int(GRandInRange(ps->reward2.gMin, ps->reward2.gMax));
        b.aslot.push_back(sl);
    }
    SetBattleState(b, b.panel && !b.aslot.empty() && !b.fNoSave ? 2 : 8);
}
void OnBattleItemGone(BATTLE3& b, LO* plo)   // 0x21A450
{
    if (b.state <= 0) return;
    if (b.hud && !b.fTwoPlayer && plo != b.target) SetOptionN(b.hud, 1244, ++b.cSunkHud);
    const int c = CItemsLeft(b);
    if (NPrint()) std::printf("ship3: battle: %d gone, %d left (t %.2f)\n", plo ? plo->oid : -1, c, g_clock.t);
    if (c == 0 || (b.fTwoPlayer && c == 1)) TallyBattle(b);
}
std::string StrBattleValue(int i)   // 0x21A7B8
{
    BATTLE3& b = Battle();
    if (i < 0 || i >= int(b.aslot.size())) return std::string();
    return std::to_string(b.aslot[size_t(i)].value);
}
int CCoinsNow()
{
    CRef r = RefGetProgress({"loot", "ccoin"});
    return r.m_tagk == TAGK_S32 ? r.m_n : r.m_tagk == TAGK_F32 ? int(r.m_g) : 0;
}
void AddProgressCount(const char* sz)
{
    CRef r = RefGetProgress({"battle", sz});
    CRef w;
    w.SetS32((r.m_tagk == TAGK_S32 ? r.m_n : 0) + 1);
    FSetProgress({"battle", sz}, w);
}
// orig3 0x219A18
void SetBattleState(BATTLE3& b, int st)
{
    const int old = b.state;
    if (st == old) return;
    if (old == 1)
    {
        if (b.hud && !b.fTwoPlayer) HideScreenObj(b.hud);
        Broadcast3(0x5C, nullptr);   // (orig3 0x219A18 passes no object: MODES-16)
    }
    b.state = st;
    b.tState = g_clock.t;
    b.tStateReal = g_clock.tReal;
    if (NPrint()) std::printf("ship3: battle state %d -> %d (t %.2f)\n", old, st, g_clock.t);
    static const int s_alabel[4] = {-1, 0x7A0, 0x7A1, 0x7A2};
    static const int s_atitle[4] = {0x7A8, 0x7A9, 0x7AA, 0x7AB};
    static const int s_areward[4] = {0x7A4, 0x7A5, 0x7A6, 0x7A7};
    switch (st)
    {
    case 0:
        b.aitem.clear();
        break;
    case 1:
        if (b.hud && !b.fTwoPlayer)
        {
            b.cSunkHud = 0;
            SetOptionN(b.hud, 1245, CItemsLeft(b));   // (+0x124: 0x21A720)
            SetOptionN(b.hud, 1244, 0);               // (+0x120)
            ShowScreenObj(b.hud, -1);
        }
        Broadcast3(0x5B, nullptr);   // (orig3 0x219A18: no object)
        break;
    case 3:
        if (b.index < int(b.aslot.size()))
        {
            SHIP3* ps = PshipFind(b.aslot[size_t(b.index)].item);
            const int kind = ps ? std::clamp(ps->busy, 0, 3) : 0;
            if (b.panel && s_alabel[kind] != -1) SelectScreenObjPartAt(b.panel, s_alabel[kind], 0x356 + b.index);   // (the ship's row: D_00349DF0)
            if (kind == 2) { AddProgressCount("cSunk"); if (b.panel) SelectScreenObjPart(b.panel, 0x7AD); }
            if (kind == 3) { AddProgressCount("cCaptured"); if (b.panel) SelectScreenObjPart(b.panel, 0x7AE); }
        }
        break;
    case 4:
        if (b.index < int(b.aslot.size()))
        {
            if (b.panel) SelectScreenObjPart(b.panel, s_atitle[std::min(b.index, 3)]);
            const int gain = b.aslot[size_t(b.index)].value;
            if (gain > 0)
            {
                CRef r;
                r.SetS32(std::clamp(CCoinsNow() + gain, 0, 999999));
                FSetProgress({"loot", "ccoin"}, r);
                if (b.panel) SelectScreenObjPart(b.panel, s_areward[std::min(b.counter, 3)]);
                ++b.counter;
            }
        }
        break;
    case 7:
        if (!b.fTwoPlayer)
            if (SHIP3* ps = PshipFind(b.target)) SetMode(*ps, 2);
        break;
    case 8:
        if (!b.fTwoPlayer)
            if (SHIP3* ps = PshipFind(b.target)) SetMode(*ps, 2);
        Broadcast3(0x5D, b.plo);
        b.aitem.clear();
        b.target = nullptr;
        break;
    default: break;
    }
    if (b.panel)
    {
        switch (b.state)
        {
        case -1: case 0: case 1: case 7: case 8: HideScreenObj(b.panel); break;
        default:
            if (old < 2 || old > 6) { ShowScreenObj(b.panel, -1); SelectScreenObjPart(b.panel, 0x7A3); }
            break;
        }
    }
    b.fPaused = b.state >= 2 && b.state < 8;
}
// orig3 0x21A1C8: the listed ships fight (mode 4; the computer's chase), the others leave the world
void BeginBattle(BATTLE3& b, LO* item)
{
    if (b.aitem.size() < 2) { b.aitem.clear(); return; }
    for (SHIP3* ps : AshipWorld())
    {
        const bool fIn = std::find(b.aitem.begin(), b.aitem.end(), ps->palo) != b.aitem.end();
        if (fIn)
        {
            ps->busy = 0;
            if (ps->phase == 2) SetSubmode(*ps, 2);
            SetMode(*ps, 4);
        }
        else if (g_psw) RemoveLo(g_psw, ps->palo);
    }
    b.target = item;
    SetBattleState(b, 1);
}
// orig3 0x21A068: a battle started by the player's ship near others (the ships its camera sees)
void StartBattleNearImpl(SHIP3& s)
{
    BATTLE3& b = Battle();
    if (b.state > 0) return;
    b.aitem = {s.palo};
    for (SHIP3* po : AshipWorld())
    {
        if (po == &s || po->mode == 7) continue;
        // (0x167F60 subtracts the camera's position itself; the native FInsideCmPlanes takes a camera-relative one)
        if (!FInsideCmPlanes(&g_cm, PosOf(po->palo) - g_cm.pos, 0.0f)) continue;
        if (b.aitem.size() >= 5) break;
        b.aitem.push_back(po->palo);
    }
    if (b.aitem.size() >= 2)
    {
        b.fNoSave = 0;
        BeginBattle(b, s.palo);
    }
    else b.aitem.clear();
}
// orig3 0x219768 (vt slot 18): the tally's steps; while it runs, the ships that sailed 60000 away leave the battle
void UpdateBattle()
{
    BATTLE3& b = Battle();
    for (int guard = 0; guard < 8; ++guard)
    {
        const int st = b.state;
        const float dt = g_clock.tReal - b.tStateReal;
        switch (st)
        {
        case 2: if (!b.panel || !FScreenObjBusy(b.panel, -1) || dt > 1.0f) SetBattleState(b, 3); break;
        case 3: if (dt > 1.0f) SetBattleState(b, 4); break;
        case 4: if (dt > 1.0f) SetBattleState(b, 5); break;
        case 5:
            ++b.index;
            SetBattleState(b, b.index >= int(b.aslot.size()) ? 6 : 3);
            break;
        case 6:
            // The tally reads UI input while ship and actor controls are paused.
            if ((!FCardMessageShown3() && !FTitleShown() && GrfbtnTakePressed(0xF0)) || std::getenv("SLY3_SHIPTALLYSKIP"))
                SetBattleState(b, 7);
            break;
        case 7: SetBattleState(b, 8); break;
        case 8: SetBattleState(b, 0); break;
        default: break;
        }
        if (b.state == st) break;
    }
    if (b.state == 1 && b.target)
        for (LO* p : b.aitem)
        {
            SHIP3* ps = PshipFind(p);
            if (!ps || ps->mode != 2 || ps->group == 5 || ps->busy) continue;
            const glm::vec3 d = PosOf(b.target) - PosOf(p);
            if (d.x * d.x + d.y * d.y > 3.6e9f)
            {
                ps->busy = 1;
                OnBattleItemGone(b, p);
            }
        }
}
bool FBattleOn() { return Battle().state > 0; }
bool Battle2P() { return Battle().fTwoPlayer != 0; }
void StartBattleNear(SHIP3& s) { StartBattleNearImpl(s); }

struct INITBATTLE3
{
    INITBATTLE3()
    {
        // The tally pauses ship simulation while its screen and confirmation use the real clock.
        RegisterSwPass(0x2267C0, [](SW* psw) {
            if (psw == g_psw && g_clock.dtReal > 0.0f && Battle().fPaused) UpdateBattle();
        });
        // 2019: (ship, ships, flag) starts a battle (0x219F70)
        RegisterObjectMethod3(0x111728, [](LO* plo, const std::vector<CRef>& a) {
            BATTLE3& b = Battle();
            if (NPrint())
            {
                std::printf("ship3: battle method 2019 on %d: %zu args (state %d):", plo ? plo->oid : -1, a.size(), b.state);
                for (const CRef& r : a)
                {
                    LO* p = dynamic_cast<LO*>(r.m_pbasic);
                    std::printf(" [tag %d obj %d cid 0x%X pair %d]", int(r.m_tagk), p ? p->oid : -1, p ? unsigned(p->Cid()) : 0u, r.m_ppair ? 1 : 0);
                    if (r.m_ppair)
                        for (const CPair* pp = r.m_ppair.get(); pp; pp = pp->m_ppairNext.get())
                        {
                            LO* q = dynamic_cast<LO*>(pp->m_ref.m_pbasic);
                            std::printf(" (%d 0x%X)", q ? q->oid : -1, q ? unsigned(q->Cid()) : 0u);
                        }
                }
                std::printf("\n");
            }
            if (b.state > 0) return CRef(TAGK_Void);
            LO* item = a.size() >= 1 ? dynamic_cast<LO*>(a[0].m_pbasic) : nullptr;
            if (!item) return CRef(TAGK_Void);
            b.aitem.clear();
            if (a.size() >= 2)
            {
                std::function<void(const CRef&)> add = [&](const CRef& r) {
                    if (LO* p = dynamic_cast<LO*>(r.m_pbasic); p && FShip3(p)) { if (b.aitem.size() < 5) b.aitem.push_back(p); }
                    else if (r.m_ppair)
                        for (const CPair* pp = r.m_ppair.get(); pp; pp = pp->m_ppairNext.get()) add(pp->m_ref);
                };
                add(a[1]);
            }
            if (b.aitem.size() >= 5) { b.aitem.clear(); return CRef(TAGK_Void); }
            b.aitem.push_back(item);
            b.fNoSave = a.size() >= 3 ? NOf(a[2]) : 0;
            if (NPrint()) std::printf("ship3: battle starts: %d ships, the player's %d (t %.2f)\n", int(b.aitem.size()), item->oid, g_clock.t);
            BeginBattle(b, item);
            return CRef(TAGK_Void);
        });
        // 2020: the battle ended by the script (0x21A418)
        RegisterObjectMethod3(0x111800, [](LO*, const std::vector<CRef>&) {
            BATTLE3& b = Battle();
            if (b.state > 0) SetBattleState(b, 0);
            return CRef(TAGK_Void);
        });
        RegisterObjectGetter3(2017, [](LO*) { CRef r; r.SetBool(Battle().state > 0); return r; });
        RegisterObjectSetter3(2021, [](LO*, const CRef& r) { Battle().fTwoPlayer = NOf(r); });
        RegisterObjectGetter3(2021, [](LO*) { CRef r; r.SetS32(Battle().fTwoPlayer); return r; });
        for (int i = 0; i < 4; ++i) SetScriptString3(1960 + i, [i] { return StrBattleValue(i); });
        // (for s3-script) SCPT EOPID 756 (optid 740, kind 0x2002, the field +0x58): the object that started the script
        // (StartScpt 0x225EE8's: the battle intro 4122's is the gang's ship 44092, the reference's RAM, which its handler
        // passes to 2019); natively it had no getter (nil)
        RegisterObjectGetter3(756, [](LO* plo) {
            CRef r;
            if (static const bool s_fOff = std::getenv("SLY3_NO756") != nullptr; s_fOff) return r;
            SCPT3* ps = plo ? PscptOfLo3(plo) : nullptr;
            if (ps && ps->ploStarter) r.SetBasic(static_cast<LO*>(ps->ploStarter));
            if (NPrint() >= 2) std::printf("ship3: SCPT %d's starter (756): %d\n", plo ? plo->oid : -1, ps && ps->ploStarter ? static_cast<LO*>(ps->ploStarter)->oid : -1);
            return r;
        });
        // built-in 126 (orig3 0x1266B8): the battle manager D_00468D24
        SetBifGameHook(BIFK(126), [](int, CRef*, CFrame*) {
            CRef r;
            BATTLE3& b = Battle();
            if (!b.plo && g_psw) b.plo = PloFindSwObjectByOid(g_psw, 1943);
            if (b.plo) r.SetBasic(b.plo);
            return r;
        });
    }
} s_initbattle3;
}  // namespace

// (galleon3.cpp, the Galleon Duel's free-for-all) the battle methods 2019 / 2020 / the flag 2021, natively
void StartShipBattle3(LO* target, const std::vector<LO*>& aother, int fNoSave)
{
    BATTLE3& b = Battle();
    if (b.state > 0 || !target) return;
    b.aitem.clear();
    for (LO* p : aother)
        if (p && FShip3(p) && p != target && b.aitem.size() < 4) b.aitem.push_back(p);
    b.aitem.push_back(target);
    b.fNoSave = fNoSave;
    if (NPrint()) std::printf("ship3: battle starts (PC): %d ships, the player's %d (t %.2f)\n", int(b.aitem.size()), target->oid, g_clock.t);
    BeginBattle(b, target);
}
void EndShipBattle3()
{
    BATTLE3& b = Battle();
    if (b.state > 0) SetBattleState(b, 0);
}
void SetShipBattleTwoPlayer3(int f) { Battle().fTwoPlayer = f; }
int NShipBattleState3() { return Battle().state; }
LO* PloShipHitBy3(LO* plo, float* pt)
{
    SHIP3* ps = PshipFind(plo);
    if (!ps) return nullptr;
    if (pt) *pt = ps->tHitBy;
    return ps->ploHitBy;
}
void SinkShip3(LO* plo)
{
    if (SHIP3* ps = PshipFind(plo); ps && ps->mode != 7) SetMode(*ps, 7);
}
bool FShipInBattle3(const LO* plo)   // 0x21A4E8
{
    BATTLE3& b = Battle();
    if (b.state <= 0 || CItemsLeft(b) != 1) return false;
    return std::find(b.aitem.begin(), b.aitem.end(), plo) != b.aitem.end();
}
void OnShipOut3(LO* plo) { OnBattleItemGone(Battle(), plo); }
// orig3 0x21A570 (the boarded ship's out, 0x218B68): the battle's player ship (+0x40) put beside the given ship: the first
// of 8 directions (D_00325D70) x 2, 4, 8 of the player ship's length (+0x220) from it that is on the player ship's nav
// mesh (+0x250, 0x1ED170), nearest the player ship (in XY); then that ship's mode 6 (still)
void ParkBeside3(LO* plo)
{
    BATTLE3& b = Battle();
    SHIP3* pt = b.target ? PshipFind(b.target) : nullptr;
    if (!pt || !plo) return;
    static const glm::vec2 s_adir[8] = {{-1.0f, 0.0f}, {-0.707f, -0.707f}, {0.0f, -1.0f}, {0.707f, -0.707f},
                                        {1.0f, 0.0f}, {-0.707f, 0.707f}, {0.0f, 1.0f}, {0.707f, 0.707f}};
    const glm::vec3 posT = PosOf(pt->palo), posS = PosOf(plo);
    glm::vec3 best = posT;
    float dBest = 3.4028235e38f;
    bool fFound = false;
    float k = 2.0f;
    for (int ring = 0; ring < 3 && !fFound; ++ring, k += k)
        for (const glm::vec2& d : s_adir)
        {
            const glm::vec3 c = posS + glm::vec3(d * (k * pt->length), 0.0f);
            if (pt->nav && !FOnNav(*pt, c)) continue;
            const float dd = (c.x - posT.x) * (c.x - posT.x) + (c.y - posT.y) * (c.y - posT.y);
            if (!(dd < dBest)) continue;
            dBest = dd, best = c, fFound = true;
        }
    if (fFound) SetAloPos(pt->palo, best);   // (vt slot 34)
    if (NPrint()) std::printf("ship3: %d parked beside %d at %.0f %.0f %.0f (found %d)\n", pt->palo->oid, plo->oid, best.x, best.y, best.z, int(fFound));
    SetMode(*pt, 6);
}
void UpdateShipBattle3() { UpdateBattle(); }
int CShipsSunkHud3() { return Battle().cSunkHud; }
int CShipsLeftHud3() { BATTLE3& b = Battle(); return b.state > 0 ? CItemsLeft(b) + b.cSunkHud : 0; }

// ---- the ship spawner (class 0x9A, p_at_sea's 50640; orig3 0x21A8F0..0x21B320, AUDIT5 MODES5-01) ----
// While the first player's character is a ship sailing (mode 2), once a second (and after each spawn its interval +0x5C,
// EOPID 1515) a record of its pool (+0x50, +0x4C records: 1513) that is free, else the one whose ship was seen longest
// ago (more than a second), gets a ship: the nearest sample (every 2000 along each of its paths (+0x44, 1512) in the
// world and within 40000 of the player's ship, not claimed by another record) out of the camera's view (4000) and
// in front of the player's ship (within 45 degrees); one of its templates (+0x58, 1514, shuffled) attached there along
// the path's tangent, sailing (mode 2) back to the path (submode 1) in the path's direction toward the player's
// progress, faded in over 0.5 s. A record whose ship (or path) leaves the world lets it go (slot 9) and frees the path;
// a record's time is when its ship was last seen (+0x458).
// Off by default until checked against the reference (SLY3_SHIPSPAWNER=1 on): in the survey's m5_battle (ep5_job4120)
// the spawned ships met the scripted battle (its participant 44989, an instance of the same proxy, was the record
// recycled while the map screen was up: "battle: 44989 gone, 0 left", the tally then paused the run). The reference's
// RAM at 32:4121 / 32:4146 (vblank 4600) has the spawner loaded with the same options (230 paths, 2 templates, 3
// records, interval 1) but no ship out yet; which of the two (the original or this port's "seen" test, 0x18E500 as
// FInsideCmPlanes on the drawn ship) differs there is open.
namespace
{
struct SPAWNREC3 { LO* plo = nullptr; float t = 0.0f; int ientry = -1; int lane = -1; };
struct SHIPSPAWNER3
{
    SW* psw = nullptr;
    uint32_t serial = 0;
    std::vector<int> akey;              // (1512: the paths' oids)
    std::vector<LO*> apath;             // +0x44 records' +4 (0x21AA68: found by oid)
    std::vector<int> afClaimed;         // +0x44 records' +8
    std::vector<LO*> atemplate;         // +0x58 (1514, at most 8)
    std::vector<SPAWNREC3> arec;        // +0x50 (+0x4C: 1513)
    int cActive = 0;                    // +0x48
    float interval = 1.0f;              // +0x5C (1515; the init 0x21A8F0: 1)
    float tNext = 0.0f;                 // +0x60
};
std::unordered_map<const LO*, SHIPSPAWNER3> s_mpspawner3;
bool FSpawnerPrint() { static const bool s_f = std::getenv("SLY3_SHIPSPAWNPRINT") != nullptr; return s_f; }
bool FLoActive3(const LO* plo) { return plo && plo->fInWorld && !plo->fRemoved; }   // (Sly 3's LO bit 56)

SHIPSPAWNER3* Pspawner3(LO* plo)
{
    if (!plo || !g_psw) return nullptr;
    auto it = s_mpspawner3.find(plo);
    if (it != s_mpspawner3.end() && it->second.psw == g_psw && it->second.serial == g_psw->serial) return &it->second;
    SHIPSPAWNER3& sp = s_mpspawner3[plo];
    sp = SHIPSPAWNER3{};
    sp.psw = g_psw;
    sp.serial = g_psw->serial;
    int crec = 0;
    for (const OPT& o : plo->aopt)
        for (const OPTVAL& v : o.aval)
            switch (o.eopid)
            {
            case 1512: if (sp.akey.size() < 256) sp.akey.push_back(v.n); break;   // 0x21AA00
            case 1513: crec = v.n; break;
            case 1514: if (LO* p = PloOpt(plo, v); p && sp.atemplate.size() < 8) sp.atemplate.push_back(p); break;   // 0x21AA38
            case 1515: sp.interval = v.ag[0]; break;
            default: break;
            }
    // the start 0x21AA68: each path found by its oid (0x17E1B8 kind 5), the pool
    for (int key : sp.akey) sp.apath.push_back(PloFindSwNearest(plo, key));
    sp.afClaimed.assign(sp.apath.size(), 0);
    sp.arec.assign(size_t(std::max(crec, 0)), SPAWNREC3{});
    if (FSpawnerPrint())
        std::printf("shipspawn3: %d paths %zu templates %zu records %zu interval %.2f\n", plo->oid, sp.apath.size(), sp.atemplate.size(), sp.arec.size(),
                    sp.interval);
    return &sp;
}

// orig3 0x21AB48: the record's ship let go (vt slot 9), its path free again
void ReleaseSpawnRec3(SHIPSPAWNER3& sp, SPAWNREC3& r)
{
    if (r.plo) RemoveLo(g_psw, r.plo);
    if (r.ientry >= 0 && r.ientry < static_cast<int>(sp.afClaimed.size())) sp.afClaimed[size_t(r.ientry)] = 0;
    r = SPAWNREC3{};
    --sp.cActive;
}

// orig3 0x21AF38: the nearest usable sample of the paths (see above); -1 none
int IentrySpawnPoint3(SHIPSPAWNER3& sp, LO* ploShip, glm::vec3* ppos, glm::mat3* pmat, int* pfDir,
                      const SHIP3* trial = nullptr, bool ambient = false)
{
    const glm::mat4 matShip = MatOf(ploShip);
    const glm::mat4 matInv = glm::inverse(matShip);
    const glm::vec3 posShip(matShip[3]);
    const uint32_t uBest = g_disc.U32Elf(0x325E28);
    float best;
    std::memcpy(&best, &uBest, 4);
    if (trial) best = 40000.0f;
    if (ambient) best = 80000.0f;
    int ibest = -1;
    for (size_t i = 0; i < sp.apath.size(); ++i)
    {
        LO* path = sp.apath[i];
        if (sp.afClaimed[i] || !path || !FLoActive3(path)) continue;
        const CRV* pcrv = PcrvFromLo(path);
        if (!pcrv) continue;
        glm::vec3 posNear(0.0f), dirNear(0.0f);
        float gNear = 0.0f, sNear = 0.0f;
        NearestCrvAll(pcrv, posShip, &posNear, &dirNear, &gNear, &sNear, nullptr);   // (0x22EA88)
        if ((ambient ? best : 40000.0f) < glm::length(glm::vec2(posShip - posNear))) continue;
        const float sLen = SLengthCrv(pcrv);
        const int c = std::max(1, static_cast<int>(sLen * 0.0005f));
#ifdef SLY_RUNTIME_BEHAVIOR
        if (ambient) {
            bool usable=true;
            for (float sample=0;sample<sLen;sample+=2000.f) {
                glm::vec3 at{}, tangent{};
                EvalCrvS(pcrv,sample,&at,&tangent);
                if (!slyforge::commands::atlasApi::patrolRouteClear(glm::vec2(at))) {
                    usable=false;
                    break;
                }
            }
            if (!usable) continue;
        }
#endif
        for (int k = 0; k < c; ++k)
        {
            const float s = (float(k) + 0.5f) * 2000.0f;
            glm::vec3 pos(0.0f), dir(1.0f, 0.0f, 0.0f);
            EvalCrvS(pcrv, s, &pos, &dir);   // (0x22E330)
            const float d = glm::length(glm::vec2(posShip - pos));
            if (ambient)
            {
#ifdef SLY_RUNTIME_BEHAVIOR
                if (d>best || d<19000.f || (d<32000.f && FInsideCmPlanes(&g_cm,pos,4000.f))) continue;
                if (!slyforge::commands::atlasApi::clearPatrolStart(glm::vec2(pos),glm::vec2(dir))) continue;
                bool crowded=false;
                for (const auto& rec : sp.arec)
                    if (rec.plo && glm::length(glm::vec2(pos-PosOf(rec.plo)))<13000.f) { crowded=true; break; }
                if (crowded) continue;
#else
                continue;
#endif
            }
            else if (trial)
            {
                // The camera is not live during startup. Leave room for both hulls to turn.
                if (d < trial->inner + trial->length) continue;
            }
            else
            {
                if (FInsideCmPlanes(&g_cm, pos, 4000.0f)) continue;   // (0x167F60 on the player's camera)
                const glm::vec3 v(matInv * glm::vec4(pos, 1.0f));     // (0x1C9428: in the ship's frame)
                if (v.x < 0.0f || v.x < std::fabs(v.y)) continue;
            }
            if (best < d) continue;
            best = d;
            ibest = static_cast<int>(i);
            *ppos = pos;
            const float rad = std::atan2(dir.y, dir.x);   // 0x1205C8, then 0x11C8C0 (about z)
            *pmat = glm::mat3(glm::vec3(std::cos(rad), std::sin(rad), 0.0f), glm::vec3(-std::sin(rad), std::cos(rad), 0.0f), glm::vec3(0.0f, 0.0f, 1.0f));
            *pfDir = s < sNear ? (sNear - s) < sLen * 0.5f : sLen * 0.5f < (s - sNear);
        }
    }
    return ibest;
}

// orig3 0x21B320: a template (shuffled) attached at the point; the ship along the path
LO* PloSpawnShip3(SHIPSPAWNER3& sp, LO* path, const glm::vec3& pos, const glm::mat3& mat, int fDir, int patrolOid = 0)
{
    std::vector<int> aorder(sp.atemplate.size());
    for (size_t i = 0; i < aorder.size(); ++i) aorder[i] = static_cast<int>(i);
    for (size_t j = 0; j < aorder.size(); ++j) std::swap(aorder[j], aorder[size_t(NRandInRange(0, static_cast<int>(aorder.size()) - 1))]);
    for (int i : aorder)
    {
        LO* p = sp.atemplate[size_t(i)];
        if (patrolOid)
        {
            // Match the root of a ship template supplied by this world's spawner.
            // A proxy alias or an OID from another region cannot select a different hull.
            auto it = g_psw->mpproxy.find(p);
            if (it == g_psw->mpproxy.end() || it->second.iwe < 0 || size_t(it->second.iwe) >= g_psw->awe.size()) continue;
            const WE& group = g_psw->awe[size_t(it->second.iwe)];
            if (group.cloLoaded != 1 || group.aplo.empty() || !FShip3(group.aplo.front())
                || group.aplo.front()->oid != patrolOid) continue;
        }
        if (ALO* pa = dynamic_cast<ALO*>(p))
        {
            SetAloPos(pa, pos);        // (vt slot 34)
            SetAloRotation(pa, mat);   // (vt slot 35)
        }
        else if (LOX* px = dynamic_cast<LOX*>(p))
        {
            px->mat = glm::mat4(mat);
            px->mat[3] = glm::vec4(pos, 1.0f);
        }
        LO* plo = PloAttachProxy(g_psw, p, 2);   // 0x1FBE30(p, 0): a free row (as activate.cpp maps the option 1282)
        if (!plo) continue;
        if (SHIP3* ps = PshipOf(plo))
        {
            ps->patrolDir = fDir;                 // +0x26C
            if (ps->patrol != path)               // 0x2172C8
            {
                ps->patrol = path;
                if (ps->submode >= 0 && ps->submode < 2 && path)
                {
                    SetSubmode(*ps, -1);
                    SetSubmode(*ps, 1);
                }
            }
            SetMode(*ps, 2);                      // 0x2159D8
            SetSubmode(*ps, 1);                   // 0x2171E8
        }
        return plo;
    }
    return nullptr;
}

// orig3 0x21ABA8 (vt slot 18)
void TickShipSpawner3(LO* plo,bool ambient)
{
    SHIPSPAWNER3* psp = Pspawner3(plo);
    if (!psp) return;
    SHIPSPAWNER3& sp = *psp;
    // 0x21ADF8: the records' ships still out (else let go), their times their last hits
    for (SPAWNREC3& r : sp.arec)
    {
        if (!r.plo) continue;
        LO* path = r.ientry >= 0 ? sp.apath[size_t(r.ientry)] : nullptr;
        if (!FLoActive3(r.plo) || (r.lane<0 && !FLoActive3(path)) ||
            (ambient && PloPoCurrent(g_psw) && glm::length(glm::vec2(PosOf(r.plo)-PosOf(PloPoCurrent(g_psw))))>110000.f))
            ReleaseSpawnRec3(sp, r);
        else if (SHIP3* ps = PshipOf(r.plo))
        {
            // (orig3 0x214858, the ship's draw: seen by a camera (0x18E500, its sphere of the length +0x220) -> +0x458 now)
            if (FAloDrawn(g_psw, ps->palo) && FInsideCmPlanes(&g_cm, PosOf(r.plo), ps->length)) ps->tLastSeen = g_clock.t;
            r.t = ps->tLastSeen;
        }
    }
    LO* ploPlayer = PloPoCurrent(g_psw);   // (0x1F4AD0(G, 0))
    SHIP3* pship = ploPlayer ? PshipOf(ploPlayer) : nullptr;
    static int s_cUpd = 0;
    if (FSpawnerPrint() && ++s_cUpd % 600 == 1)
        std::printf("shipspawn3: %d update: player %d (cid 0x%X) ship mode %d active %d t %.2f\n", plo->oid, ploPlayer ? ploPlayer->oid : -1,
                    ploPlayer ? ploPlayer->Cid() : -1, pship ? pship->mode : -9, sp.cActive, g_clock.t);
    if (!pship || pship->mode != 2 || (ambient && (!pship->fSeaTrial || !pship->fTrialHelmPrepared)))
    {
        sp.tNext = g_clock.t + 5.0f;
        return;
    }
    if (g_clock.t < sp.tNext) return;
    sp.tNext = g_clock.t + 1.0f;
    // 0x21AEB0: a free record, else the oldest (its time a second ago or more)
    SPAWNREC3* prec = nullptr;
    float tOldest = g_clock.t - 1.0f;
    for (SPAWNREC3& r : sp.arec)
    {
        if (!r.plo) { prec = &r; break; }
        if (ambient) continue; // An on-screen turn must not recycle a nearby ship.
        if (prec && !prec->plo) continue;
        if (tOldest <= r.t) continue;
        tOldest = r.t;
        prec = &r;
    }
    if (!prec) return;
    glm::vec3 pos(0.0f);
    glm::mat3 mat(1.0f);
    int fDir = 0;
    int lane=-1;
#ifdef SLY_RUNTIME_BEHAVIOR
    slyforge::commands::atlasApi::Lookout lookout{};
    if (ambient) {
        unsigned taken=0;
        for (const auto& r:sp.arec) if (r.plo && r.lane>=0) taken|=1u<<r.lane;
        glm::vec2 start{},heading{};
        if (slyforge::commands::atlasApi::patrolSpawn(glm::vec2(PosOf(ploPlayer)),taken,start,heading,lookout)) {
            lane=lookout.route;
            pos=glm::vec3(start,0.f);
            mat=glm::mat3(glm::vec3(heading,0.f),glm::vec3(-heading.y,heading.x,0.f),glm::vec3(0,0,1));
            fDir=1;
        }
    }
#endif
    const int ientry=lane>=0 ? -1 : IentrySpawnPoint3(sp, ploPlayer, &pos, &mat, &fDir,nullptr,ambient);
    if (ientry<0 && lane<0) return;
    // The chosen tangent is increasing arc length. A reverse patrol
    // otherwise starts with the rudder hard over at pi and sails backwards.
    if (ambient && !fDir) { mat[0]=-mat[0]; mat[1]=-mat[1]; }
    if (prec->plo) ReleaseSpawnRec3(sp, *prec);
    LO* path=ientry>=0 ? sp.apath[size_t(ientry)] : nullptr;
    LO* plo2 = PloSpawnShip3(sp,path,pos,mat,fDir);
    if (!plo2) return;
#ifdef SLY_RUNTIME_BEHAVIOR
    if (ambient) {
        auto* ai=PshipOf(plo2);
        if (!ai || ai->phase!=2 || ai->mode!=2 || (lane<0 && !ai->patrol)) { RemoveLo(g_psw,plo2); return; }
        ai->fAtlasPatrol=true;
        ai->patrolReady=g_clock.t+3.f;
        ai->patrolSight=ai->patrolAlertUntil=-1.f;
        ai->lookout=lookout;
        if (lane>=0) SetSubmode(*ai,0);
    }
#endif
    if (FIsLoDerivedFrom(plo2, S3CID(0x30)))
    {
        ALO* palo = static_cast<ALO*>(plo2);
        palo->gFade = 0.01f;   // 0x2413E0 (the fade's value; above 0: in the world)
        AddLo(g_psw, palo);
        FadeAloIn(palo, 0.5f);                      // 0x241338
    }
    prec->plo = plo2;
    prec->ientry = ientry;
    prec->lane = lane;
    ++sp.cActive;
    if (ientry>=0) sp.afClaimed[size_t(ientry)] = 1;
    sp.tNext = g_clock.t + sp.interval;
    if (FSpawnerPrint())
        std::printf("shipspawn3: %d spawned %d on %s %d at %.0f %.0f %.0f (dir %d, active %d, t %.2f)\n", plo->oid, plo2->oid,
                    path?"path":"lane",path?int(path->oid):lane, pos.x, pos.y, pos.z, fDir, sp.cActive, g_clock.t);
}

void UpdateShipSpawner3(LO* plo) { TickShipSpawner3(plo,false); }
struct INITSHIPSPAWNER3
{
    INITSHIPSPAWNER3() { RegisterLoUpdate(FN3_TAG | 0x21ABA8, UpdateShipSpawner3); }
} s_initshipspawner3;
}  // namespace

#ifdef SLY_RUNTIME_BEHAVIOR
void UpdateTrialPatrols3(SW* world,bool release)
{
    if (!world || world!=g_psw || !sly3::FModTestWorld(world)) return;
    for (LO* object : world->mpcidaplo[0x9A]) {
        if (!FLoActive3(object)) continue;
        if (!release) TickShipSpawner3(object,true);
        else if (auto* sp=Pspawner3(object)) {
            for (auto& r : sp->arec) if (r.plo) ReleaseSpawnRec3(*sp,r);
        }
    }
}
#endif

namespace
{
struct TrialHelm
{
    SHIP3* ship;
    ACTOR* owner;
    ALO* wheel;
    glm::vec3 position, forward;
};

// Resolve against the live ship tree, never the first copy of a marker in
// the world. The original owner is outside the active world on trial entry.
bool ResolveTrialHelm(LO* ship, TrialHelm& out)
{
    SHIP3* s = PshipFind(ship);
    if (!s || !s->fSeaTrial || !sly3::FModTestWorld(g_psw) || !ship->fInWorld || ship->fRemoved ||
        !s->owner || s->owner != slyforge::crew::resolve(g_psw, s->owner->oid) || !PpadSteer(*s)) return false;
    LO* active = PloPoCurrent(g_psw);
    if (!((s->mode == 2 && s->phase == 0 && active == ship) ||
          (s->mode == 4 && s->phase == 1 && active == s->owner && s->owner->fInWorld && !s->owner->fRemoved))) return false;
    auto* owner = dynamic_cast<ACTOR*>(PstepFromLo(s->owner));
    auto* wheel = dynamic_cast<ALO*>(PloInTree(ship, 44234));
    if (!owner || owner->palo != s->owner || !PxfObj(owner->palo) || !PxfPos(owner->palo) ||
        !wheel || !wheel->fInWorld || wheel->fRemoved || !PxfObj(wheel) ||
        !PxfObj(s->palo) || !FLoInTree(wheel, ship)) return false;
    const glm::vec3 position = PosOf(wheel);
    glm::vec3 forward(MatWorld(s->palo)[0]);
    forward.z = 0.0f;
    float length = LenXY(forward);
    if (!(length > 0.001f) || !std::isfinite(length) || !std::isfinite(position.x) ||
        !std::isfinite(position.y) || !std::isfinite(position.z)) return false;
    out = {s, owner, wheel, position, forward / length};
    return true;
}

bool AtTrialHelm(const TrialHelm& helm)
{
    const glm::vec3 d = PosOf(helm.owner->palo) - helm.position;
    // Deck collision can settle a released skipper just over 2 m behind the wheel.
    constexpr float reach = 235.0f;
    return d.x*d.x + d.y*d.y <= reach*reach && std::fabs(d.z) <= 125.0f;
}

void HoldTrialHelm(const TrialHelm& helm)
{
    ALO* actor = helm.owner->palo;
    // SCPT 44238 (Sly and Bentley) and 44240 (Murray), command 0x16.
    // The trial bypasses the story sequence that starts this looping clip.
    const int clip = actor->oid == slyforge::crew::sly ? 217 :
                     actor->oid == slyforge::crew::bentley ? 485 : 6428;
    LO* animation = PloFindSwChild(actor, clip);
    if (animation && animation->Cid() == sly3::CID_ASEG && FLoInParentChain(animation, actor) &&
        g_scpthooks3.pfnPlayActorScriptAnim)
    {
        // The script usually seeks in while the player approaches. In a
        // trial the wheel takes control immediately, including after a jump.
        g_scpthooks3.pfnPlayActorScriptAnim(actor, clip, 12, 5);
        if (helm.owner->pasega && helm.owner->pasega->paseg == animation)
            SnapAsegaXfs(helm.owner->pasega, true);
    }
    else if (ActorJumpKind(helm.owner) != 4)
        NotifyActorJumpKind(helm.owner, 4);
    if (actor->paloParent != helm.wheel) SetAloParent(actor, helm.wheel, nullptr, 0);
    SetStepPos(helm.owner, helm.position);
    SetStepRotation(helm.owner, glm::mat3(MatWorld(helm.wheel)));
    SetAloVelocityTo(actor, VelAloPos(helm.ship->palo));
    WakeAlo(actor);
    helm.ship->fTrialHelmPrepared = true;
}

void RetireTrialSkipper(ACTOR* owner)
{
    ALO* actor = owner->palo;
    if (actor->paloParent) SetAloParent(actor, nullptr, nullptr, 15);
    ReleaseActorForTeleport3(owner);
    DetachAloContactsAll(actor);
    const int stance = ActorJumpKind(owner);
    if (stance == 4 || stance == 5) NotifyActorJumpKind(owner, 0);
    RemoveLo(g_psw, actor);
}
}

bool GetShipHelm3(LO* ship, float position[3], float forward[3])
{
    TrialHelm helm{};
    if (!position || !forward || !ResolveTrialHelm(ship, helm)) return false;
    for (int i = 0; i < 3; ++i)
    {
        position[i] = helm.position[i];
        forward[i] = helm.forward[i];
    }
    return true;
}

bool NearShipHelm3(LO* ship)
{
    TrialHelm helm{};
    return ResolveTrialHelm(ship, helm) && AtTrialHelm(helm);
}

bool FireTrialBroadside3(LO* ship, unsigned side, bool apply)
{
    TrialHelm helm{};
    if (side > 1 || !ResolveTrialHelm(ship, helm)) return false;
    auto& s = *helm.ship;
    if (!s.fTrialHelmPrepared || !FManualHelm(s) || !s.balls || s.hp[side] <= 0) return false;
    // A native shoulder press may already have consumed every ready cannon.
    for (int i = 0; i < s.ccannon[side]; ++i)
    {
        auto& gun = s.acannon[side][size_t(i)];
        if (!gun.active || !gun.cannon || !gun.muzzle || gun.state != 1) continue;
        if (apply) RestartSide(s, &gun, int(side));
        return true;
    }
    return false;
}

bool RepairTrialShip3(LO* ship, bool apply)
{
    TrialHelm helm{};
    if (!ResolveTrialHelm(ship, helm)) return false;
    auto& s = *helm.ship;
    if (s.mode != 4 || s.phase != 1 || g_clock.t < s.nextTrialRepair ||
        s.hpMax[0] <= 0 || s.hpMax[1] <= 0 || (s.hp[0] <= 0 && s.hp[1] <= 0)) return false;
    const size_t side = int64_t(s.hp[0])*s.hpMax[1] <= int64_t(s.hp[1])*s.hpMax[0] ? 0u : 1u;
    if (s.hp[side] >= s.hpMax[side]) return false;
    if (!apply) return true;
    const int amount = std::min(s.hpMax[side] - s.hp[side], std::max(1, s.hpMax[side]/5));
    s.hp[side] += amount;
    s.hpSave[side] = std::min(s.hpMax[side], s.hpSave[side] + amount);
    UpdateBrokenCannons(s, int(side));
    s.nextTrialRepair = g_clock.t + 1.f;
    if (NPrint()) std::printf("ship3: deck repair side=%u hp=%d/%d\n", unsigned(side), s.hp[0], s.hp[1]);
    return true;
}

bool PrepareShipHelm3(LO* ship)
{
    TrialHelm helm{};
    if (!ResolveTrialHelm(ship, helm) || helm.ship->mode != 2) return false;
    ALO* actor = helm.owner->palo;
    if (actor->paloParent && actor->paloParent != helm.wheel) return false;
    if (actor->fInWorld && !actor->fRemoved && actor->paloParent == helm.wheel && helm.ship->fTrialHelmPrepared) return true;
    if ((actor->fInWorld || helm.ship->fTrialHelmPrepared) && !AtTrialHelm(helm)) return false;
    if (actor->fRemoved) AddLo(g_psw, actor);
    if (!actor->fInWorld || actor->fRemoved) return false;
    HoldTrialHelm(helm);
    return actor->paloParent == helm.wheel && actor->fInWorld;
}

bool SwitchTrialHelm3(LO* ship, int oid)
{
#ifdef SLY_RUNTIME_BEHAVIOR
    if (!slyforge::crew::available(oid)) return false;
#endif
    TrialHelm helm{};
    if (!ResolveTrialHelm(ship, helm) || helm.ship->mode != 2 || NPoEnabled(ship) != 1) return false;
    auto* next = slyforge::crew::resolve(g_psw, oid);
    if (!next) return false;
    if (next == helm.ship->owner) return PrepareShipHelm3(ship);

    // The ship keeps the controller throughout the exchange. Only a dormant
    // native crew member may replace the actor attached to this wheel.
    ALO* previous = helm.owner->palo;
    if ((previous->fInWorld && previous->paloParent != helm.wheel) ||
        (!previous->fInWorld && (!previous->fRemoved || helm.ship->fTrialHelmPrepared)) ||
        !next->fRemoved || next->fInWorld || next->paloParent || NPoEnabled(next) == 1) return false;
    auto* replacement = dynamic_cast<ACTOR*>(PstepFromLo(next));
    if (!replacement || replacement->palo != next || !PxfObj(replacement->palo) ||
        !PxfPos(replacement->palo)) return false;

    // Validate the new attachment before retiring the old one. This also
    // covers the initial selection, before the default owner entered play.
    AddLo(g_psw, next);
    if (!next->fInWorld || next->fRemoved) {
        RemoveLo(g_psw, next);
        return false;
    }
    TrialHelm pending = helm;
    pending.owner = replacement;
    const bool prepared = helm.ship->fTrialHelmPrepared;
    HoldTrialHelm(pending);
    if (!next->fInWorld || next->fRemoved || next->paloParent != helm.wheel ||
        PloPoCurrent(g_psw) != ship || !PpadSteer(*helm.ship)) {
        RetireTrialSkipper(replacement);
        helm.ship->fTrialHelmPrepared = prepared;
        return false;
    }
    helm.ship->owner = next;
    if (previous->fInWorld) RetireTrialSkipper(helm.owner);
    helm.ship->trialGrounded = false;
    helm.ship->trialJumpStart = -1.f;
    if (NPrint() || std::getenv("SLY3_PORT_TRACE"))
        std::printf("mod sea: helm ship=%d previous=%d skipper=%d\n", ship->oid, previous->oid, oid);
    return true;
}

bool SetShipDeckControl3(LO* ship, bool enabled)
{
    TrialHelm helm{};
    if (!ResolveTrialHelm(ship, helm)) return false;
    SHIP3& s = *helm.ship;
    ALO* actor = helm.owner->palo;
    if (enabled == (s.mode == 4)) return enabled || PrepareShipHelm3(ship);
    const int next = enabled ? 4 : 2;
    if (IgoalForMode(s, next) < 0) return false;
    if (enabled)
    {
        if (!PrepareShipHelm3(ship)) return false;
    }
    else if (!s.fTrialHelmPrepared || actor->paloParent || !AtTrialHelm(helm)) return false;

    // SetPhase transfers the actual PO. The native mode 4 steering still reads
    // the owner's L2/R2 while normal movement on the ship uses the same pad.
    const int previous = s.mode;
    SetMode(s, next, true);
    if (PloPoCurrent(g_psw) != (enabled ? s.owner : ship) || !PpadSteer(s))
    {
        SetMode(s, previous, true);
        return false;
    }
    if (enabled)
    {
        // Use the native deck release flags before yielding the helm.
        s.trialDeckRoll = TrialDeckRoll(s, MatWorld(s.palo));
        s.trialJumpStart = -1.0f;
        s.trialGrounded = false;
        SetAloParent(actor, nullptr, nullptr, 15);
        // Release both the native helm clip and the scripted fallback so
        // the normal deck gait and jump can start on the very next input.
        const int stance = ActorJumpKind(helm.owner);
        if (s.fTrialHelmPrepared && (stance == 4 || stance == 5))
            NotifyActorJumpKind(helm.owner, 0);
        // The pedestal pushes an actor released at the pivot off the upper
        // deck. Let STEP acquire the clear planking a stride aft instead.
        DetachAloContactsAll(actor);
        SetStepPos(helm.owner, helm.position - helm.forward * 98.f + glm::vec3(0, 0, 86));
        SetAloVelocityTo(actor, VelAloPos(s.palo));
        WakeAlo(actor);
    }
    else
    {
        HoldTrialHelm(helm);
    }
    return true;
}

LO* TrialCabin3(LO* ship)
{
    if (!ship || !sly3::FModTestWorld(g_psw)) return nullptr;
    // The hub also has a shore copy with the same OID. Only use the
    // SAFEHOUSE and its native camera below this vessel's own stern.
    auto* room = PloInTree(ship, 15065);
    if (!room || !room->fInWorld || room->fRemoved || !FIsLoDerivedFrom(room,S3CID(0x46))
        || !PloInTree(ship,44677)) return nullptr;
    return room;
}

bool EnterTrialCabin3(LO* ship, LO* room)
{
    TrialHelm helm{};
    if (!room || TrialCabin3(ship)!=room || !ResolveTrialHelm(ship,helm) ||
        !AtTrialHelm(helm) || g_psw->tasks.pjobCur) return false;
    // The room script positions all three actors before adding its seated
    // list. Don't borrow active NPCs from elsewhere.
    ALO* crew[3]{};
    for (int i=0;i<3;++i) {
        auto* p=dynamic_cast<ALO*>(slyforge::crew::resolve(g_psw,slyforge::crew::sly+i));
        if (!p || !PactorFromLo(p) || (p!=helm.owner->palo && (p->fInWorld || !p->fRemoved))) return false;
        crew[i]=p;
    }
    if (!SetShipDeckControl3(ship,false)) return false;
    for (auto* p:crew) if (p->fRemoved) AddLo(g_psw,p);
#ifdef SLY_RUNTIME_BEHAVIOR
    // The safe house's own setter controls who appears after its scheduled
    // callback. As in Venice, Bentley can be seated before he is playable.
    if (slyforge::voyage::active() && room->psidebag) {
        CRef setSeats;
        const int binding = g_disc.Region() == DISCREGION::Europe ? 2154 : 2152;
        if (room->psidebag->FFindBinding(binding, &setSeats) && setSeats.m_tagk == TAGK_Proc && setSeats.m_pproc) {
            CRef seats[4], list;
            seats[0].SetS32(27);  // ThiefNet
            int count = 1;
            for (auto* p : crew)
                if (slyforge::crew::seated(p->oid)) seats[count++].SetS32(p->oid);
            list.SetBifk(BIFK_List);
            CRef visible = RefApply(list, count, seats, nullptr);
            RefApply(setSeats, 1, &visible, room->pframe.get());
        }
    }
#endif
    EnablePo(g_psw,room,1);
    if (PloPoCurrent(g_psw)==room) return true;
    for (auto* p:crew) if (p!=helm.owner->palo && p->fInWorld) RetireTrialSkipper(PactorFromLo(p));
    return false;
}

bool LeaveTrialCabin3(LO* ship, LO* room, int skipper)
{
#ifdef SLY_RUNTIME_BEHAVIOR
    if (!slyforge::crew::available(skipper)) return false;
#endif
    auto* next=slyforge::crew::resolve(g_psw,skipper);
    if (!room || !next || !PactorFromLo(next) || TrialCabin3(ship)!=room ||
        PloPoCurrent(g_psw)!=room) return false;
    // Run the room's normal exit event (cameras, attachments, timers)
    // before rebinding the chosen captain. No campaign warp or save.
    SetShipOwner3(ship,next);
    EnablePo(g_psw,ship,1);
    TrialHelm helm{};
    if (!ResolveTrialHelm(ship,helm)) return false;
    for (int id : {slyforge::crew::sly,slyforge::crew::bentley,slyforge::crew::murray}) {
        auto* p=slyforge::crew::resolve(g_psw,id);
        if (p && p->fInWorld && p!=next && PactorFromLo(p)) RetireTrialSkipper(PactorFromLo(p));
    }
    if (next->fRemoved) AddLo(g_psw,next);
    if (!next->fInWorld) return false;
    ReleaseActorForTeleport3(helm.owner);
    DetachAloContactsAll(helm.owner->palo);
    HoldTrialHelm(helm);
    return SetShipDeckControl3(ship,true);
}

bool SetSeaTrialTraffic3(LO* player, bool enabled, int patrolOid)
{
    SHIP3* ship = PshipFind(player);
    if (!ship || !g_psw || PloPoCurrent(g_psw) != player || ship->phase != 0 || !PpadSteer(*ship)) return false;
    ship->fSeaTrial = true;
    LO* spawner = nullptr;
    for (LO* object : g_psw->mpcidaplo[0x9A])
    {
        // A trial owns a single patrol. Prevent debug respawns from replacing it.
        auto& flags = object->iupd >= 0 ? g_psw->aupd[size_t(object->iupd)].grf : object->grfUpd;
        flags &= ~GRFUPD_Update;
        if (FLoActive3(object)) spawner = object;
    }
    if (!enabled) return true;
    SHIPSPAWNER3* sp = Pspawner3(spawner);
    if (!sp || sp->atemplate.empty()) return false;
    glm::vec3 pos(0.0f);
    glm::mat3 mat(1.0f);
    int direction = 0;
    const int entry = IentrySpawnPoint3(*sp, player, &pos, &mat, &direction, ship);
    if (entry < 0) return false;
    LO* path = sp->apath[size_t(entry)];
    LO* patrol = PloSpawnShip3(*sp, path, pos, mat, direction, patrolOid);
    SHIP3* ai = PshipOf(patrol);
    if (!ai || (patrolOid && patrol->oid != patrolOid) || ai->phase != 2 || ai->mode != 2 || ai->patrol != path) return false;
    AddLo(g_psw, patrol);
    if (!FLoActive3(patrol)) return false;
    std::printf("mod sea: ai ship=%d path=%d phase=%d mode=%d\n", patrol->oid, path->oid, ai->phase, ai->mode);
    return true;
}

// (update.cpp's start pass) the spawner's record and its activation (0x21AA68: 0x1C9118(p, 1), always active) with
// its update on
void PostLoadShipSpawner3(LO* plo)
{
    if (!plo || plo->Cid() != 0x9A || !g_psw) return;
    if (static const bool s_fOn = [] { const char* sz = std::getenv("SLY3_SHIPSPAWNER"); return sz && *sz == '1'; }(); !s_fOn) return;
    Pspawner3(plo);
    SetLoSt(g_psw, plo, 1);
    if (plo->iupd >= 0) g_psw->aupd[static_cast<size_t>(plo->iupd)].grf |= GRFUPD_Update;
    else plo->grfUpd |= GRFUPD_Update;
}

// (interact.cpp UseObjectBase) a use (class 0x21) of a ship's deck cannon: its user, for the cannon script's broadside (1997)
void NoteShipUse3(LO* puse, LO* puser)
{
    if (!puse || puse->Cid() != 0x21 || !puse->paloParent) return;
    s_ploLastUser = puser;
    s_puseLast = puse;
    s_tLastUse = g_clock.t;
}

// (galleon3.cpp) the face part a ship's gauge selects when it is shown (instead of its option 2023); -1 the option's again
void SetShipGaugeFace3(LO* ship, int idPart)
{
    if (idPart < 0) s_mpidFaceShip3.erase(ship);
    else s_mpidFaceShip3[ship] = idPart;
}
// (galleon3.cpp: a sunk player's gauge stays up, its bars run out, until its ship's next round)
void SetShipGaugeKept3(LO* ship, bool f)
{
    auto it = std::find(s_aploGaugeKept3.begin(), s_aploGaugeKept3.end(), ship);
    if (f && it == s_aploGaugeKept3.end()) s_aploGaugeKept3.push_back(ship);
    else if (!f && it != s_aploGaugeKept3.end()) s_aploGaugeKept3.erase(it);
}
LO* PloShipGauge3(LO* ship)
{
    SHIP3* ps = PshipFind(ship);
    return ps ? ps->child : nullptr;
}
bool FShipGaugeReplacesPlayerGauge3(const LO* player)
{
    if (!player || !g_psw) return false;
    // Phase 1 gives the owning character control on the deck. The ship gauge is
    // hidden when the battle changes to boarding the enemy ship.
    for (LO* ship : g_psw->mpcidaplo[CID_SHIP])
        if (const SHIP3* ps = PshipFind(ship); ship->fInWorld && ps && ps->phase == 1 && ps->owner == player &&
            FScreenObjVisible(ps->child)) return true;
    return false;
}
void SetShipGauge3(LO* ship, LO* pgauge)
{
    if (SHIP3* ps = PshipFind(ship)) ps->child = pgauge;
}

// (galleon3.cpp: the Galleon Duel's players other than Sly) Circle near a deck cannon's use of the character's own battling
// ship uses it, as Sly's tracked prompt does (Bentley's / the Guru's / the Panda King's tracking of use targets is not
// ported: their Circle took Sly's track, i.e. fired Sly's cannon)
bool FUseDeckCannon3(LO* pchar)
{
    if (!pchar || !g_psw) return false;
    SHIP3* ps = nullptr;
    for (LO* p : g_psw->mpcidaplo[CID_SHIP])
        if (SHIP3* q = PshipFind(p); q && q->phase == 1 && q->owner == pchar && q->mode == 4) ps = q;
    PADCTL* ppad = PpadctlOfSo3(pchar);
    if (static const bool s_f = std::getenv("SLY3_DECKUSEDBG") != nullptr; s_f)
    {
        static std::unordered_map<const LO*, float> s_mpt;
        if (g_clock.t - s_mpt[pchar] > 2.0f)
            s_mpt[pchar] = g_clock.t, std::printf("ship3: deck use %d: ship %p pad %p btn 0x%X\n", pchar->oid, (void*)ps, (void*)ppad, ppad ? unsigned(ppad->grfbtn) : 0u);
    }
    // (the press's edge on the held buttons: the character's own update has taken the press by then)
    static std::unordered_map<const LO*, bool> s_mpfHeld;
    const bool fHeld = ppad && (ppad->grfbtn & 0x20) != 0;
    const bool fEdge = fHeld && !s_mpfHeld[pchar];
    s_mpfHeld[pchar] = fHeld;
    if (!ps || !fEdge) return false;
    const glm::vec3 pos = PosLoWorld(pchar);
    LO* puse = nullptr;
    float best = 160.0f;
    for (int side = 0; side < 2; ++side)
        for (int k = 0; k < ps->ccannon[size_t(side)]; ++k)
            if (ALO* pc = dynamic_cast<ALO*>(ps->acannon[size_t(side)][size_t(k)].cannon))
                for (LO* ch : pc->aploChild)
                    if (ch && ch->Cid() == 0x21)
                        if (const float d = glm::length(PosLoWorld(ch) - pos); d < best) best = d, puse = ch;
    ACTOR* pa = PactorFromLo(pchar);
    if (!puse || !pa) return false;
    if (NPrint()) std::printf("ship3: %d uses its deck cannon's %d (%.0f away, t %.2f)\n", pchar->oid, puse->oid, best, g_clock.t);
    UseObjectBy(puse, pa);
    return true;
}
