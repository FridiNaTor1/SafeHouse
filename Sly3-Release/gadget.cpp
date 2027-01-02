// See gadget.h. Reference: func_00141A50.c, func_00141EF8.c, func_0018DA48.c, func_0018DD78.c, func_00136A90.c,
// func_001B9A08.c (sly2-decomp), the code of 0x141C08 / 0x141CD0 / 0x141DD0 / 0x1441A0 / 0x1441C0 / 0x1441E8 and
// Sly2-Reference's m_13FF70.cpp (ActorUpdateAbilities), m_188488.cpp (0x18D760).

#include "outfit3.h"
#include "sm.h"
#include "smrun.h"
#include "combo3.h"
#include "game/items3.h"
#include "game/task3.h"
#include "gadget.h"
#include "modgadget.h"
#if SLY_LEGACY_GADGETS
#include "legacy_gadget.h"
#endif
#ifdef SLY_RUNTIME_BEHAVIOR
#include "runtime/held_ability.h"
#include "runtime/panel_draw.h"
#include "modloader.h"
#include "runtime/host.h"
#endif
#include "shop.h"
#include "gang.h"
#include "gadget_audio.h"
#include "gadget_attachment.h"
#include "modsave.h"
#include "game/treasuremap3.h"
#include "game/sly3.h"
#include "worldglobals.h"
#include "pccharacter.h"   // (PC addition, debug menu only: Carmelita's moveset)
#include "damage.h"
#include "objmethod.h"

#include <algorithm>
#include <cstring>

#include "actor.h"
#include "activate.h"
#include "ainoise.h"
#include "asega.h"
#include "alo.h"
#include "brx.h"
#include "clock.h"
#include "carry.h"
#include "cls.h"
#include "disc.h"
#include "lo.h"
#include "po.h"
#include "ref.h"
#include "savedata.h"
#include "sly.h"
#include "jump.h"
#include "emitter.h"
#include "sound.h"
#include "sw.h"
#include "task.h"
#include "guard.h"
#include "update.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unordered_map>

int32_t* PnProgressSlot(const std::vector<std::string>& apath);
bool FBentleyAbilityOk(ACTOR* pa, int k);    // gang.cpp (0x136870)
bool StartBentleyAbility(ACTOR* pa, int k);  // gang.cpp (0x136A90)
bool FMurrayAbilityOk(ACTOR* pa, int k);     // gang.cpp (0x1B98A0)
bool StartMurrayAbility(ACTOR* pa, int k);   // gang.cpp (0x1B9A08)
extern SW* g_psw;

namespace
{
void WarnOnce(const std::string& what)
{
    static std::unordered_map<std::string, int> s_mp;
    if (s_mp[what]++ == 0) std::fprintf(stderr, "gadget: %s\n", what.c_str());
}
PADCTL* PpadctlOfActor(ACTOR* p)
{
    PODATA* ppd = PpodataFromLo(p->palo);
    return ppd ? ppd->ppadctl : nullptr;
}
int32_t NElf(uint32_t va) { return int32_t(g_disc.U32Elf(va)); }  // (an address comes back as the USA one: disc.h)
float GElf(uint32_t va) { int32_t n = NElf(va); float g; std::memcpy(&g, &n, 4); return g; }
// (Sly 3's table 0x343098, 0x3C bytes: game/items3.h; the code here keeps Sly 2's ids)
int ItemUse(int id) { return sly3::FindGadgetDefinition(id) ? 1 : sly3::Item3(sly3::Item3FromItem2(id)).use; }
int ItemPower(int id) { return sly3::Item3(sly3::Item3FromItem2(id)).cost; }

constexpr uint32_t s_agrfSlot[3] = {4, 1, 2};   // D_002C3258: L1, L2, R2 (the pad's layout)

struct ABSLOT
{
    int id = -1;      // +0
    int state = 0;    // +4 (0 idle, 1 held)
    float t = 0.0f;   // +8
    int stockId = -1; // underneath a temporary mod binding, including debug slots
};
struct GadgetState
{
    float fuel, heat = 0.0f;
    bool overheated = false;
};

struct ABILITIES
{
    SW* psw = nullptr;
    ABSLOT a[3];      // +0x1180
    std::string character;
    float g1308 = 0;  // +0x1308 the drained power's fraction
    int activeGadget = -1;
#ifdef SLY_RUNTIME_BEHAVIOR
    slyforge::HeldAbility heldAbility;
#endif
    int lastGadget = -1;
    bool followAirborne = false;
    std::unordered_map<int, GadgetState> gadgetStates;
    CSndRef gadgetSound;
    void StopGadgetAudio()
    {
        // A loop beyond its falloff can still be active without a mixer voice.
        if (gadgetSound) gadgetSound->Stop();
        gadgetSound = CSndRef();
    }
    CSndRef snd2044;  // Sly's +0x2044 (the time gadgets' loop)
    bool fShadow2 = false;   // (Sly 3) Shadow Power Level 2 held: Sly's +0x1F1C
    SMA* psmaShield = nullptr;   // (Sly 3) the shield's SMA (+0x1F2C)
    float tShieldFlash = -10.0f; // (Sly 3) +0x1F34
};
std::unordered_map<ACTOR*, ABILITIES> s_mpab;
WORLD_TABLE(s_mpab);   // (PC: moved aside while a kept world loads, worldglobals.h)
}  // namespace
// (at a world's load: the old world's objects are freed, and a new object at a freed one's address must not
// inherit its record; the SW check below misses a new SW at the old one's address)
void ResetAbilities()
{
    for (auto& [actor, ab] : s_mpab) ab.StopGadgetAudio();
    s_mpab.clear();
}

// PLAYER option 882 (PAL) / 880 (USA), EOPID 818. Read the script's field,
// independent of the current level or outfit. The menu and the action gate
// both use this flag (PAL 0x21F2C8 / 0x154510, USA 0x21EE68 / 0x154518).
bool FActorGadgetsLocked3(const LO* player)
{
    return player && player->U32Field3(0, 0x1274) != 0;
}

namespace
{

const char* SzPlayer(ACTOR* pa)
{
    if (!pa || !pa->palo) return nullptr;
    return FIsLoDerivedFrom(pa->palo, S3CID(0x35)) ? "sly" : FIsLoDerivedFrom(pa->palo, S3CID(0x37)) ? "bentley"
         : FIsLoDerivedFrom(pa->palo, S3CID(0x36)) ? "murray" : nullptr;
}

ACTOR* GadgetPlayer()
{
    LO* player = g_psw && g_psw->nScreenMode3 != 2 ? PloPoCurrent(g_psw) : nullptr;
    return player && player->fInWorld && !FPcCarm(player) ? PactorFromLo(player) : nullptr;
}

void SetAbilityState(ACTOR* pa, ABSLOT& e, int s);

void ReplaceSlot(ACTOR* live, ABILITIES& ab, ABSLOT& slot, int id)
{
    if (slot.id == id) return;
    if (live) SetAbilityState(live, slot, 0);
    if (slot.id >= 0 && (slot.id == ab.activeGadget || slot.id == ab.lastGadget)) ab.StopGadgetAudio();
    if (slot.id == ab.activeGadget) ab.activeGadget = -1;
    if (slot.id == ab.lastGadget)
    {
        ab.lastGadget = -1;
        ab.followAirborne = false;
    }
    slot.id = id;
    slot.state = 0;
    slot.t = g_clock.t;
}

void ApplySavedGadgetSlots(ACTOR* live, ABILITIES& ab)
{
    if (ab.character.empty() || !g_psw || g_psw->nScreenMode3 == 2) return;
    for (int i = 0; i < 3; ++i)
    {
        auto& slot = ab.a[i];
        const int id = sly3::GadgetDefinitionId(ModGadgetSlot(ab.character, i));
        const auto* def = sly3::FindGadgetDefinition(id);
        ReplaceSlot(live, ab, slot, def && def->allowsCharacter(ab.character) ? id : slot.stockId);
    }
}

// orig 0x00141EF8 (from the post-load 0x1400B8): the slots' ids from the progress "<player> apukCur <i>" (slot 103's
// root); natively on the first update in a world
void UpdateAbilityDisplay(ACTOR* pa);
ABILITIES& AbOf(ACTOR* pa)
{
    ABILITIES& ab = s_mpab[pa];
    if (ab.psw != g_psw)
    {
        ab.StopGadgetAudio();
        ab = ABILITIES{};
        ab.psw = g_psw;
        static const bool s_fGrant = std::getenv("SLY3_GADGETS") != nullptr;   // debug: every power-up owned
        if (s_fGrant) GrantPowerups3(-1);
        // debug (the reference's pokes): SLY3_PROGOFS=1 prints where the save (0x6808 bytes, the original's 0x468D30)
        // keeps each power-up's owned bit and the players' slots
        static bool s_fOfs = std::getenv("SLY3_PROGOFS") != nullptr;
        if (s_fOfs)
        {
            s_fOfs = false;
            for (int id3 = 0; id3 < sly3::C_ITEM; ++id3)
            {
                GAMESAVE before = g_gamesave;
                CRef r;
                r.SetBool(true);
                if (!FSetProgress({"powerUps", "mppukfAcquired", std::to_string(id3)}, r)) continue;
                for (int i = 0; i < CB_GAMESAVE; ++i)
                    if (before.ab[i] != g_gamesave.ab[i])
                        std::printf("progofs: powerUps mppukfAcquired %d: byte 0x%X bits 0x%02X\n", id3, i,
                                    unsigned(before.ab[i] ^ g_gamesave.ab[i]));
                g_gamesave = before;
            }
            for (const char* szp : {"sly", "bentley", "murray"})
                for (int i = 0; i < 3; ++i)
                    if (int32_t* pn = PnProgressSlot({szp, "apukCur", std::to_string(i)}))
                        std::printf("progofs: %s apukCur %d: byte 0x%X\n", szp, i,
                                    unsigned(reinterpret_cast<uint8_t*>(pn) - g_gamesave.ab));
        }
        if (const char* sz = SzPlayer(pa))
            for (int i = 0; i < 3; ++i)
            {
                const CRef r = RefGetProgress({sz, "apukCur", std::to_string(i)});
                ab.a[i].id = r.m_tagk == TAGK_S32 && r.m_n >= 0 ? sly3::Item2FromItem3(r.m_n) : -1;  // (Sly 3's ids)
            }
        // debug: SLY3_GADGETSLOTS=a,b,c puts Sly 3 items a / b / c on L1 / L2 / R2 (of the character they belong to)
        if (const char* sz = std::getenv("SLY3_GADGETSLOTS"))
            for (int i = 0; i < 3 && *sz; ++i)
            {
                const int id3 = std::atoi(sz);
                const int chr = sly3::Item3(id3).chr;
                const char* szp = SzPlayer(pa);
                const bool fMine = szp && ((chr == sly3::CHR3_SLY && !std::strcmp(szp, "sly")) ||
                                           (chr == sly3::CHR3_BENTLEY && !std::strcmp(szp, "bentley")) ||
                                           (chr == sly3::CHR3_MURRAY && !std::strcmp(szp, "murray")));
                if (fMine) ab.a[i].id = sly3::Item2FromItem3(id3);
                while (*sz && *sz != ',') ++sz;
                if (*sz == ',') ++sz;
            }
        if (const char* player = SzPlayer(pa)) ab.character = player;
        for (auto& slot : ab.a) slot.stockId = slot.id;
        if (!sly3::GadgetDefinitions().empty()) ApplySavedGadgetSlots(pa, ab);
        UpdateAbilityDisplay(pa);  // 0x141EF8's end: vt slot 105
    }
    return ab;
}


// orig: vt slot 105 (0x141E70 nothing; Bentley 0x00136C50): Bentley shows his Hover Pack (glob group 0x24D on his
// back) while he is the current player (0x1C40C0) and Hover Pack 12 is on one of his buttons (0x141EA8), else hides
// it. Called when a slot changes (0x141FC8), after the slots' load (0x141EF8) and when he becomes or stops being the
// current player (slot 78 0x144480)
void UpdateAbilityDisplay(ACTOR* pa)
{
    if (!pa || !pa->palo || !FIsLoDerivedFrom(pa->palo, S3CID(0x37))) return;
    const bool fShow = g_psw && PloPoCurrent(g_psw) == pa->palo && GrfAbilityButton(pa, 12) != 0;
    ShowAloGlobs(pa->palo, 0x24D, fShow);  // 0x1F6978 / 0x1F69F8
}

LO* PloSlyPart(ACTOR* pa, uint32_t ib)
{
    for (const auto& [ibPart, plo] : pa->palo->apart)
        if (ibPart == ib) return plo;
    return nullptr;
}

bool FPrint() { static const bool s_f = std::getenv("SLY2N_GADGETPRINT") != nullptr; return s_f; }

// Translate each native movement controller into the existing guest frame vocabulary.
// Murray's numbers are the cases in UpdateMurray and UpdateMurrayMotion (gang.cpp).
int GadgetMovement(const ACTOR* actor)
{
    if (const auto* sly = dynamic_cast<const SLY*>(actor))
    {
        switch (sly->jts)
        {
        case jts::Stand: case jts::Walk: case jts::Run: case jts::Sneak: case jts::Jump: return sly->jts;
        default: return -1;
        }
    }
    if (const auto* bentley = dynamic_cast<const BENTLEY*>(actor))
    {
        switch (bentley->state)
        {
        case BS3_Idle: return jts::Stand;
        case BS3_Walk: return jts::Walk;
        case BS3_Run: return jts::Run;
        case BS3_Jump: return jts::Jump;
        }
    }
    if (const auto* murray = dynamic_cast<const MURRAY*>(actor))
    {
        switch (murray->state)
        {
        case 0: return jts::Stand;
        case 1: return jts::Walk;
        case 10: return jts::Run;
        case 2: return jts::Jump;
        }
    }
    return -1;
}

#ifdef SLY_RUNTIME_BEHAVIOR
// Only the granted module sees this snapshot. No game pointers cross the ABI.
slyforge::behavior::AbilityFrame BuildGadgetFrame(ACTOR* actor, const sly3::MODGADGET& def,
    const GadgetState& state, bool active, slyforge::behavior::Phase phase)
{
    using namespace slyforge::behavior;
    AbilityFrame input{};
    input.header = {Ability, phase};
    input.active = active;
    input.grounded = !!actor->pxpFloor;
    input.overheated = state.overheated;
    input.fuel = state.fuel;
    input.heat = state.heat;
    input.capacity = def.fuelCapacity;
    input.context = def.overheatSound >= 0 || def.overheatClip ? GadgetHasOverheatSound : 0u;
    input.jumpState = -1;
    switch (GadgetMovement(actor))
    {
    case jts::Jump: input.context |= GadgetJumping; input.jumpState = actor->jump.state; break;
    case jts::Stand: input.context |= GadgetStanding; break;
    case jts::Run: input.context |= GadgetRunning; break;
    case jts::Walk: input.context |= GadgetWalking; break;
    case jts::Sneak: input.context |= GadgetSneaking; break;
    }
    return input;
}
#endif

bool FCanGadget(ACTOR* actor, int id)
{
    if (!actor || GadgetPlayer() != actor || FActorGadgetsLocked3(actor->palo) || actor->nSubDF4 != -1 || actor->prunScript ||
        !actor->stack.ajob.empty() || unsigned(actor->nF04) < 3 || GadgetMovement(actor) < 0) return false;
    if (GadgetMovement(actor) == jts::Jump && unsigned(actor->jump.state) > 4) return false;
    if (const auto* bentley = dynamic_cast<const BENTLEY*>(actor);
        bentley && (bentley->f1818 || IdOutfitWorn3(actor->palo) != -1)) return false;
    ABILITIES& ab = AbOf(actor);
    if ((ab.activeGadget >= 0 && ab.activeGadget != id) || !GrfAbilityButton(actor, id)) return false;
    const auto* def = sly3::FindGadgetDefinition(id);
    if (!def || !def->allowsCharacter(ab.character)) return false;
#ifdef SLY_RUNTIME_BEHAVIOR
    namespace behavior = slyforge::behavior;
    if (def->isGuest() && !behavior::Scope::owns(behavior::Ability, def->key)) return false;
    if (def->usesGuestActions())
    {
        const auto it = ab.gadgetStates.find(id);
        const auto state = it == ab.gadgetStates.end() ? GadgetState{def->fuelCapacity} : it->second;
        const auto input = BuildGadgetFrame(actor, *def, state, ab.activeGadget == id, behavior::Eligibility);
        behavior::AbilityResult reply{};
        return behavior::run(def->key, 0.f, input, reply) && (reply.actions & behavior::GadgetAllow);
    }
#endif
#if SLY_LEGACY_GADGETS
    if (const auto it = ab.gadgetStates.find(id); it != ab.gadgetStates.end() && (it->second.overheated || it->second.fuel <= 0))
        return false;
    const int movement = GadgetMovement(actor);
    if (movement == jts::Jump) return true;
    if (ab.activeGadget == id || !actor->pxpFloor) return false;
    return movement == jts::Stand || movement == jts::Run || movement == jts::Walk || movement == jts::Sneak;
#else
    return false;
#endif
}

void PlayGadgetSound(ACTOR* actor, int id, const std::shared_ptr<const sly3::MODGADGETSOUND>& clip)
{
    ABILITIES& ab = AbOf(actor);
    ab.gadgetSound = sly3::PlayGadgetClip(clip, actor->palo);
    if (ab.gadgetSound || id < 0) return;
    auto* cue = PsndNewPlain(id);
    ab.gadgetSound = CSndRef(cue);
    cue->SetSource(actor->palo);
    cue->m_trackOneShot = true;
    // A looping bank effect needs a held owner to stop it. A release or
    // overheat notification can only be a finite cue.
    if (ab.activeGadget < 0 && cue->Kind() == 2)
    {
        WarnOnce("ignoring looping gadget release sound " + std::to_string(id));
        ab.StopGadgetAudio();
    }
}

template<class Style>
void EmitPairedTrail(ACTOR* actor, float back, float span, const Style& style)
{
    const float life = style.lifeSeconds;
    if (!life) return;
    // A single bounded system per trail type. A replacement changes settings
    // without allocating a new particle system for every code swap.
    static uint64_t generation = 0;
    static PEPSYS* particles = nullptr;
    static Style previous{};
    if (generation != GenPeParticles()) { generation = GenPeParticles(); particles = nullptr; }
    if (!particles || std::memcmp(&previous, &style, sizeof style) != 0)
    {
        PEPSYSDESC effects;
        effects.shd = -1;
        effects.life = life;
        effects.kDraw = 1;
        effects.gFlying = style.stretch;
        for (auto color : style.colors)
            effects.argba.push_back(((color >> 24) & 255) | ((color >> 8) & 0xff00)
                                  | ((color << 8) & 0xff0000) | (color << 24));
        effects.clqScale[0] = style.startSize;
        effects.clqScale[1] = style.growth;
        effects.accel = glm::vec3(0, 0, style.verticalAcceleration);
        if (!particles) particles = PpepsysNew(effects);
        else SetPepsys(particles, effects);
        if (!particles) return;
        previous = style;
    }
    const float heading = actor->radHeading;
    const glm::vec3 forward(std::cos(heading), std::sin(heading), 0.0f);
    const glm::vec3 side(-forward.y, forward.x, 0.0f);
    const glm::vec3 center = PosAloCenter(actor->palo) - forward * back;
    const glm::vec3 positions[] = {center - side * span, center + side * span};
    const glm::vec3 motion = VelAloPos(actor->palo) * style.inheritVelocity
        + forward * style.forwardSpeed + glm::vec3(0, 0, style.verticalSpeed);
    const glm::vec3 velocities[] = {motion - side * style.spreadSpeed, motion + side * style.spreadSpeed};
    const float born[] = {g_clock.t, g_clock.t};
    const float expires[] = {g_clock.t + life, g_clock.t + life};
    EmitPepsys(particles, 2, positions, velocities, born, expires);
}

void StartGadget(ACTOR* actor, int id, const sly3::MODGADGET& def)
{
    ABILITIES& ab = AbOf(actor);
    ab.gadgetStates.try_emplace(id, GadgetState{def.fuelCapacity});
    bool jump = false, follow = false, playStart = false;
#if SLY_LEGACY_GADGETS
    if (!def.usesGuestActions()) {
        jump = GadgetMovement(actor) != jts::Jump;
        follow = playStart = true;
    }
#endif
#ifdef SLY_RUNTIME_BEHAVIOR
    namespace behavior = slyforge::behavior;
    if (def.isGuest())
    {
        // SetJumpKind applies a stock impulse immediately. Ask all callbacks
        // to accept activation before committing any motion, camera or audio.
        // Zero elapsed time avoids charging an extra tick on every button press.
        const auto& state = ab.gadgetStates.at(id);
        const auto* physics = Psost(actor->palo);
        behavior::AbilityFrame input{{behavior::Ability, behavior::Reservoir},
            1, !!actor->pxpFloor, state.overheated, state.fuel, state.heat,
            def.fuelCapacity, def.fuelPerSecond, def.fuelRecoveryPerSecond,
            def.heatPerSecond, def.heatRecoveryPerSecond, VelAloPos(actor->palo).z,
            physics ? std::min(0.f, physics->dvGravity.z) : 0.f, def.liftAcceleration, def.maxRiseSpeed};
        behavior::AbilityResult reply{};
        if (!behavior::run(def.key, 0.f, input, reply)) return;
        if (def.usesGuestActions())
        {
            auto decision = BuildGadgetFrame(actor, def, state, false, behavior::Activate);
            if (!behavior::run(def.key, 0.f, decision, reply) || !(reply.actions & behavior::GadgetAllow)) return;
            jump = (reply.actions & behavior::GadgetBeginJump) != 0;
            follow = (reply.actions & behavior::GadgetFollowCamera) != 0;
            playStart = (reply.actions & behavior::GadgetStartSound) != 0;
            input.header.phase = behavior::Propulsion;
            input.context = decision.context;
            input.jumpState = decision.jumpState;
        }
        else
        {
            if (reply.overheated || reply.fuel <= 0.f) return;
            input.header.phase = behavior::Thrust;
        }
        if (!behavior::run(def.key, 0.f, input, reply)) return;
    }
#endif
    ab.StopGadgetAudio(); // rapid retrigger ends the previous release or overheat clip
    ab.activeGadget = id;
#ifdef SLY_RUNTIME_BEHAVIOR
    ab.heldAbility = {};
#endif
    ab.lastGadget = id;
    ab.followAirborne = follow;
    if (jump) SetJumpKind(&actor->jump, 1, 0, nullptr);
    if (playStart) PlayGadgetSound(actor, def.startSound, def.startClip);
    if (FPrint()) std::printf("jetpack: start %s fuel=%.2f heat=%.2f z=%.2f\n", def.key.c_str(),
        ab.gadgetStates.at(id).fuel, ab.gadgetStates.at(id).heat, PosAloCenter(actor->palo).z);
}

void StopGadget(ACTOR* actor, int id, const sly3::MODGADGET& def)
{
    ABILITIES& ab = AbOf(actor);
    if (ab.activeGadget != id) return;
    ab.StopGadgetAudio();
    ab.activeGadget = -1;
    const GadgetState& state = ab.gadgetStates.at(id);
#ifdef SLY_RUNTIME_BEHAVIOR
    namespace behavior = slyforge::behavior;
    if (def.usesGuestActions())
    {
        // Release ownership even if the guest traps. Never substitute native audio.
        const auto input = BuildGadgetFrame(actor, def, state, false, behavior::Deactivate);
        behavior::AbilityResult reply{};
        if (behavior::run(def.key, 0.f, input, reply))
        {
            if (reply.actions & behavior::GadgetOverheatSound)
                PlayGadgetSound(actor, def.overheatSound, def.overheatClip);
            else if (reply.actions & behavior::GadgetStopSound)
                PlayGadgetSound(actor, def.stopSound, def.stopClip);
        }
    }
#endif
#if SLY_LEGACY_GADGETS
    if (!def.usesGuestActions()) {
        if (state.overheated && (def.overheatSound >= 0 || def.overheatClip))
            PlayGadgetSound(actor, def.overheatSound, def.overheatClip);
        else
            PlayGadgetSound(actor, def.stopSound, def.stopClip);
    }
#endif
    if (FPrint()) std::printf("jetpack: stop %s fuel=%.2f heat=%.2f z=%.2f reason=%s\n", def.key.c_str(),
        state.fuel, state.heat, PosAloCenter(actor->palo).z,
        state.overheated ? "overheat" : state.fuel <= 0.0f ? "fuel" : "released-or-contact");
}

// orig: 0x0018D6F8 (the four loaded pocket rows)
SLY::POCKET* PpocketSly(SLY* p, int id)
{
    for (auto& pocket : p->pockets)
        if (pocket.id == id) return &pocket;
    return nullptr;
}

// vt slot 99 (may the action n start): Sly 0x18D760, Bentley 0x136870, Murray 0x1B98A0
bool FSlyCanDo(SLY* p, int n)
{
    // Check before the disguise toggle so it cannot remove a scripted outfit.
    if (n != 2 && n != 3 && FActorGadgetsLocked3(p->palo)) return false;
    if (static_cast<unsigned>(p->nF04) < 3) return false;  // 0x1443D8 (the binocucom)
    const int st = p->jts;
    // orig3 0x1AF308 case 0x22 (Shadow Power Level 2): not in Sly 3's state 5 (the native's 4, as Thief Reflexes)
    // orig3 0x1AF308: a worn disguise (+0x1108 busy) allows only the disguises (and the action 3)
    const bool fDisguise = n >= sly3::ITEM2_SLY3 + 38 && n <= sly3::ITEM2_SLY3 + 40;
    // (0x173428: any outfit worn, not only the three disguises. The development start's gadget tests (SLY3_GADGETS, in
    // the attract's world block where a script wears 0x75D) keep to the disguises.)
    static const bool s_fTest = std::getenv("SLY3_GADGETS") != nullptr;
    if (const int idWorn = IdOutfitWorn3(p->palo); !fDisguise && n != 3 && idWorn != -1 && (!s_fTest || (idWorn >= 0x759 && idWorn <= 0x75B)))
        return false;
    // Only the player's request needs ground support. A scripted change and
    // the swap event halfway through the outfit's own jump still use Wear.
    const bool onFoot = st == jts::Stand || st == jts::Walk || st == jts::Target ||
                        st == jts::Sneak || st == jts::Run;
    if (fDisguise) return onFoot && p->pxpFloor && !FOutfitChanging3(p->palo);
    if (sly3::FindGadgetDefinition(n)) return FCanGadget(p, n);
    // orig3 0x1AF308 case 0x24 (Treasure Map): 0x279C28 finds the world's class-0x99 treasure object (game/treasuremap3.cpp)
    if (n == sly3::ITEM2_SLY3 + 36 && (!PloTreasureMap3() || PloMapHolder3())) return false;
    // orig3 0x1AF308 case 0x23 (Rocket Boots): held in Sly 3's state 19 (the native 24), else not airborne (0x2503C8)
    if (n == sly3::ITEM2_SLY3 + 35)
        return st == jts::Boots || (p->pxpFloor && (st == jts::Stand || st == jts::Walk || st == jts::Target || st == jts::Sneak || st == jts::Run));
    if (n == sly3::ITEM2_SLY3 + 34 || n == sly3::ITEM2_SLY3 + 37) return st != jts::Damage;   // (0x22 / 0x25)
    // orig3 0x1AF308: Smoke Bomb / Knockout Dive are combos in Sly 3 (their definition there and none playing)
    // A free combo window is also possible on a rope, spire or cane hook.
    // The smoke release needs a planted stance. Knockout Dive stays aerial.
    if (n == 23 && (!onFoot || !p->pxpFloor)) return false;
    if (n == 23 || n == 33) return st < 0x18 && sly3::FAbilityCombo3Ready(p, sly3::Item3FromItem2(n));
    if (n == 0x1D)
    {
        if (st == jts::Damage) return false;
        const float g = g_clock.af[1];   // (the clock's factor 1, +0x1C)
        if (g == 1.0f) return true;
        // (orig3 0x1AF308 case 0x21 / 0x1AF6C0: Thief Reflexes' factor is the literal 0.25; the mapped Sly 2 constant
        // was another value, which ended the gadget in the frame it started; s3-decomp)
        return g == 0.25f;
    }
    if (static_cast<unsigned>(st) >= 0x18) return false;
    switch (st)
    {
    case jts::Stand: case jts::Walk: case jts::Target: case jts::Sneak: case jts::Run: break;
    case jts::Jump: WarnOnce("0x19C8D0 (the jump's slot 99, a gadget in the air)"); return false;
    case jts::Interact:
        // orig: 0x194558: interaction permissions precede the item's own state gates.
        // Binocucom (3) is not an assignable gadget; its camera permission remains with that subsystem.
        if (n == 3) return false;
        switch (p->n4C8)
        {
        case 1: case 8: case 11: case 12: return false;
        case 3: case 4: if (n != 1 && n != 2 && n != 31) return false; break;
        default: break;
        }
        break;
    case jts::Climb: WarnOnce("0x19EEF0 (+0xF50's slot 99, a gadget)"); return false;
    case jts::Hang: if (n != 3) return false; break;
    case jts::Throw:
        // orig: 0x18D760: aiming permits only the currently selected item.
        if ((n == 26 || n == 37 || n == 38 || n == 41) && static_cast<unsigned>(p->jtthrow.state - 4) < 3)
            if (const CARRY* carry = PcarryFromLo(p->jtthrow.selected)) return carry->kind == n;
        return false;
    default: return false;
    }
    switch (n)
    {
    case 1: case 2: case 25: case 30: case 31: case 33: case 34: case 35: case 39: return true;
    case sly3::ITEM2_SLY3 + 36: return true;   // the treasure map passed its availability and player-state checks above
    case 23:  // orig: 0x18D760 / 0x1CB2C0, retained/free proxy row at threshold 2
        if (LO* proxy = PloSlyPart(p, 0x2010)) return PloProxyFreeRow(g_psw, proxy, 2) != nullptr;
        return false;
    case 24: return st == jts::Target;
    case 27: return st == jts::Jump;
    case 26: case 37: case 38: case 41:  // orig: 0x18D760 (0x1A / 0x25 / 0x26 / 0x29: the pockets)
    {
        SLY::POCKET* pocket = PpocketSly(p, n);
        if (pocket->retained)
        {
            // orig: 0x224610; a retained object never falls back to the pool.
            const CARRY* carry = PcarryFromLo(pocket->retained);
            return carry && (carry->kind == 7 || carry->kind == 11);
        }
        return pocket->proxy && PloProxyFreeRow(g_psw, pocket->proxy, 2);
    }
    case 40:
        if (p->f1D30 || p->n10EC == 4 || p->mode != -1) return false;
        return st == jts::Stand || st == jts::Walk || st == jts::Sneak || st == jts::Run;
    default: return false;
    }
}

bool FCanDo(ACTOR* pa, int n)
{
    if (SLY* p = dynamic_cast<SLY*>(pa)) return FSlyCanDo(p, n);
    if (sly3::FindGadgetDefinition(n)) return FCanGadget(pa, n);
    if (FIsLoDerivedFrom(pa->palo, S3CID(0x37))) return FBentleyAbilityOk(pa, n);
    return FMurrayAbilityOk(pa, n);  // 0x1B98A0
}

// The Sly 3 event names the player. Scripts read that player's original item
// number while handling the event, before a disguise is taken off.
void StartAbility(ACTOR* pa, int n)
{
    if (const auto* def = sly3::FindGadgetDefinition(n))
    {
        if (pa && pa == GadgetPlayer() && def->allowsCharacter(AbOf(pa).character))
            StartGadget(pa, n, *def);
        return;
    }
    if (g_psw)
    {
        // PAL 0x1AF978, 0x140150 and 0x1E2C00: +0x1400 is valid only during
        // broadcast 0x4D (translated from 0x3C). Never expose a port item ID.
        pa->palo->SetField3(0, 0x1400, uint32_t(sly3::Item3FromItem2(n)));
        BroadcastTaskEvent(g_psw, 0x3C, pa->palo);
        pa->palo->SetField3(0, 0x1400, 0xFFFFFFFFu);
    }
    if (FPrint()) std::printf("gadget: %s starts %d (power %d, t %.3f)\n", SzPlayer(pa), n, NActorPower(pa), g_clock.t);
    if (n == sly3::ITEM2_SLY3 + 34 && dynamic_cast<SLY*>(pa))
    {
        // orig3 0x1AF6C0 case 0x22, Shadow Power Level 2: the power spent, +0x1F1C set: Sly unseen (vt slot 120
        // 0x1B0620 answers 1 before 0x156B98) and drawn faded (0x154FD8) until the end (0x1AF990 clears it)
        SpendActorPower(pa, n);
        AbOf(pa).fShadow2 = true;
        return;
    }
    if (n == sly3::ITEM2_SLY3 + 37 && dynamic_cast<SLY*>(pa))
    {
        // orig3 0x1AF6C0 case 0x25, the shield: the power spent, Sly's shield state machine (+0x1F2C: the SM part +0x1F28,
        // oid 415, applied to Sly by his init 0x1AA118 through 0x2399C8 = PsmaApplySm) sent to its state 0x1A1 (0x239CE8 =
        // SetSmaGoal). Natively the SMA is applied at the first use.
        SpendActorPower(pa, n);
        ABILITIES& ab = AbOf(pa);
        if (!ab.psmaShield)
            for (const auto& [ib, plo] : pa->palo->apart)
                if (ib == (FN3_TAG | 0x1F28u))
                    if (SM* psm = dynamic_cast<SM*>(plo)) ab.psmaShield = PsmaApplySm(psm, pa->palo, -1, 1);
        if (ab.psmaShield) SetSmaGoal(ab.psmaShield, 0x1A1);
        else WarnOnce("Sly 3's shield: no SM part +0x1F28 on Sly");
        return;
    }
    if (n == sly3::ITEM2_SLY3 + 36 && dynamic_cast<SLY*>(pa))
    {
        // orig3 0x1AF890 case 0x24, the Treasure Map: JT +0x1F20 = 0x279C28(), Sly's state 0x18 substate 8 (0x1ADDD0),
        // whose entry holds the map up (0x279120; game/treasuremap3.cpp: natively the map mode holds Sly's pad)
        if (!PloTreasureMap3()) { WarnOnce("Sly 3's treasure map: no usable class-0x99 object here"); return; }
        // (s3fix-modes3: Sly's own state 0x18 substate 8, entered as 0x1ADDD0 does: its entry 0x279120 holds the map up)
        SetSlyState(static_cast<SLY*>(dynamic_cast<SLY*>(pa)), jts::Map, jts::SubMapUp);
        return;
    }
    if (n == sly3::ITEM2_SLY3 + 35)
        if (SLY* p = dynamic_cast<SLY*>(pa))
        {
            // orig3 0x1AF6C0 case 0x23, Rocket Boots: the power spent, Sly's state 19 substate 6 (0x1ADDD0): natively
            // Sly 2's Stealth Slide state 24 / 12, its Sly 3 changes marked in sly.cpp
            SpendActorPower(pa, n);
            SetSlyState(p, jts::Boots, jts::SubBootsCharge);
            return;
        }
    if (n >= sly3::ITEM2_SLY3 + 38 && n <= sly3::ITEM2_SLY3 + 40 && dynamic_cast<SLY*>(pa))
    {
        // orig3 0x1AF6C0 cases 0x26..0x28, the disguises: worn (the outfit object +0x1108 busy, 0x173428) -> taken off
        // (0x172AE8 with -1), else the power spent and the outfit 0x759 / 0x75A / 0x75B (0x173560) worn (outfit3.cpp)
        const int idWorn = IdOutfitWorn3(pa->palo);
        if (idWorn != -1 && (!std::getenv("SLY3_GADGETS") || (idWorn >= 0x759 && idWorn <= 0x75B))) FWearOutfit3(pa->palo, -1);   // (0x173428: an outfit worn; +0x64, the suspend count, not natively)
        else
        {
            SpendActorPower(pa, n);
            if (!FWearOutfit3(pa->palo, 0x759 + (n - sly3::ITEM2_SLY3 - 38)))
                WarnOnce("Sly 3's disguise " + std::to_string(n - sly3::ITEM2_SLY3) + ": no outfit object for Sly here");
        }
        return;
    }
    // orig3 0x140128 cases 7 / 13: Bentley's Fishing Pole (gang.cpp, game/fishing3.cpp) and Grapple-Cam (gang.cpp)
    if ((n == sly3::ITEM2_SLY3 + 7 || n == sly3::ITEM2_SLY3 + 13) && FIsLoDerivedFrom(pa->palo, S3CID(0x37))) { StartBentleyAbility(pa, n); return; }
    // orig3 0x1E25B0 case 17: Murray's Be The Ball (gang.cpp, game/ball3.cpp)
    if (n == sly3::ITEM2_SLY3 + 17 && FIsLoDerivedFrom(pa->palo, S3CID(0x36))) { StartMurrayAbility(pa, n); return; }
    if (n >= sly3::ITEM2_SLY3)
    {
        // a Sly 3 item with no Sly 2 twin (game/items3.h): Sly 3's start functions are Sly 0x1AF6C0, Bentley
        // 0x140128, Murray 0x1E25B0 (vt slot 114); not ported yet (notes/DECOMP3_2026-11-10.md "Gadgets")
        const int id3 = n - sly3::ITEM2_SLY3;
        WarnOnce("Sly 3 gadget " + std::to_string(id3) + " (vt slot 114) not ported");
        return;
    }
    if (SLY* p = dynamic_cast<SLY*>(pa))
    {
        // orig3 0x1AF6C0 (Sly's vt slot 114): Smoke Bomb (Sly 3 25, Sly 2 23) and Knockout Dive (31, Sly 2 33) spend
        // their power (0x154460) and start their combo definition (0x13A678 on +0x1F48 / +0x1F44: combo3.cpp)
        if (n == 23 || n == 33)
        {
            SpendActorPower(p, n);
            sly3::StartAbilityCombo3(p, sly3::Item3FromItem2(n));
            return;
        }
        switch (n)
        {
        case 26: case 37: case 38: case 41:  // orig: 0x18DA48, pocket/throw branch (0x1A / 0x25 / 0x26 / 0x29)
        {
            if (static_cast<unsigned>(p->jtthrow.state - 4) < 3)
            {
                SetJtThrowState(p, 7);
                return;
            }
            SLY::POCKET* pocket = PpocketSly(p, n);
            if (pocket->retained)
            {
                StartInteract(p, 11, pocket->retained, JTL_Max);
                return;
            }
            LO* selected = PloAcquireProxyObject(g_psw, pocket->proxy, false);
            if (!selected) return;
            CARRY* carry = PcarryFromLo(selected);
            if (!carry) return;  // authored pocket proxies contain CID64 objects
            carry->kind = pocket->id;
            // 0x224610's persistent carrier/listener path is for kinds7/11 only.
            p->jtthrow.selected = selected;
            (void)GrfAbilityButton(p, n);  // 0x141EA8 is a pure mask lookup
            SetSlyState(p, jts::Throw, -1);
            SetJtThrowState(p, 4);
            return;
        }
        case 34: case 35:  // orig: 0x18DA48; activation waits for event 0x27C
            p->n9BC = n;
            p->pasegAbility = dynamic_cast<ASEG*>(PloSlyPart(p, n == 35 ? 0x1FE0 : 0x1FE4));
            StartInteract(p, 11, nullptr, JTL_Max);
            return;
        case 24:  // Combat Dodge, original 0x18DA48
            SpendActorPower(p, n);
            SetSlyState(p, jts::Dodge, -1);
            return;
        case 39:  // Lightning Spin, original 0x18DA48 (case 0x27): the charged strike's substate 9 (clip +0x1FE8)
            SpendActorPower(p, n);
            SetSlyState(p, jts::Target, jts::SubN2StrikeUp);
            return;
        case 25:  // Stealth Slide, original 0x18DA48 (case 0x18DC88)
            SpendActorPower(p, n);
            SetSlyState(p, jts::Boots, jts::SubBootsCharge);
            return;
        case 40:  // Shadow Power, original 0x18DA48
            SpendActorPower(p, n);
            StartInteract(p, 2, nullptr, JTL_Max);
            return;
        case 0x1D:   // Thief Reflexes: the clock's factor 1 at 0.25, sound 0x67 kept (+0x2044)
        {
            SpendActorPower(p, n);
            SetClockFactor(&g_clock, 1, 0.25f);   // (orig3 0x1AF6C0 case 0x21)
            // TODO: D_003E1BEC = -1 / 0.7 (read elsewhere: the screen's effect, not found yet)
            AbOf(p).snd2044 = CSndRef(PsndStartSound(0x67));
            return;
        }
        case 0x1F:   // Mega Jump: the burst +0x204C, the jump kind 9
            if (LO* plo = PloSlyPart(p, 0x204C)) ExplodeLo(plo, nullptr);  // 0x15C150
            SpendActorPower(p, n);
            SetJumpKind(&p->jump, 9, 0, 0);   // 0x195A00
            return;
        case 0x1E:   // Feral Pounce: the jump kind 0xE
            SpendActorPower(p, n);
            SetJumpKind(&p->jump, 0xE, 0, 0);
            return;
        case 0x1B:   // the paraglider: the jump's state 19
            SpendActorPower(p, n);
            SetJumpAnimState(&p->jump, 0x13, nullptr);  // 0x195FB8(+0x2C0, 0x13, 0)
            return;
        default:
            WarnOnce("Sly's gadget " + std::to_string(n) + " (0x18DA48) not ported");
            return;
        }
    }
    if (FIsLoDerivedFrom(pa->palo, S3CID(0x37))) { StartBentleyAbility(pa, n); return; }
    if (!StartMurrayAbility(pa, n) && FPrint()) std::printf("gadget: Murray's %d does nothing (0x141D38)\n", n);
}

// vt slot 102 (a held action ends): Sly 0x18DD78 (the time gadgets: the clock's factor 1 back to 1, the loop faded
// out), the others 0x141E28 (nothing)
void EndAbility(ACTOR* pa, int n)
{
    if (const auto* def = sly3::FindGadgetDefinition(n)) { StopGadget(pa, n, *def); return; }
    if (FPrint()) std::printf("gadget: %s ends %d (power %d, t %.3f)\n", SzPlayer(pa), n, NActorPower(pa), g_clock.t);
    if (n == sly3::ITEM2_SLY3 + 34) { AbOf(pa).fShadow2 = false; return; }   // orig3 0x1AF990 case 0x22
    if (n == sly3::ITEM2_SLY3 + 35)   // orig3 0x1AF990 case 0x23: still in state 19 (the native 24): the jump kind 11
    {
        if (SLY* p = dynamic_cast<SLY*>(pa); p && p->jts == 19) SetJumpKind(&p->jump, 11, 0, 0);
        return;
    }
    if (!dynamic_cast<SLY*>(pa) || n != 0x1D) return;
    SetClockFactor(&g_clock, 1, 1.0f);
    ABILITIES& ab = AbOf(pa);
    if (ab.snd2044) ab.snd2044->Stop(0.0f);   // 0x1FB098(+0x2044, 0)
    ab.snd2044 = CSndRef();                    // 0x258040(+0x2044, 0)
}

// orig 0x00141C08: the slot's state (2: started and done at once)
void SetAbilityState(ACTOR* pa, ABSLOT& e, int s)
{
    if (e.state == s) return;
    if (e.state == 1) EndAbility(pa, e.id);   // slot 102
    e.state = s;
    e.t = g_clock.t;
    if (s == 1)
    {
        StartAbility(pa, e.id);       // slot 100
#ifdef SLY_RUNTIME_BEHAVIOR
        if (const auto* def = sly3::FindGadgetDefinition(e.id);
            def && def->isGuest() && AbOf(pa).activeGadget != e.id)
            e.state = 0; // A veto or failed preflight never latches a held slot.
#endif
    }
    else if (s == 2)
    {
        StartAbility(pa, e.id);
        e.state = 0;
    }
}
}  // namespace

// (s3-decomp) debug / the debug menu's Extras: every named power-up of the character (Sly 3's chr 24 / 25 / 26, -1
// all) marked owned in the progress "powerUps mppukfAcquired <Sly 3 id>"
void GrantPowerups3(int chr3)
{
    for (int id3 = 0; id3 < sly3::C_ITEM; ++id3)
    {
        const sly3::ITEM3 it = sly3::Item3(id3);
        if (it.name <= 0 || it.chr < 0 || (chr3 >= 0 && it.chr != chr3)) continue;
        CRef r;
        r.SetBool(true);
        FSetProgress({"powerUps", "mppukfAcquired", std::to_string(id3)}, r);
    }
}

// (Sly 3) Shadow Power Level 2 held (orig3 +0x1F1C): the detectors' hiding test and the draw's fade use it
bool FShadowPower2(ACTOR* pa)
{
    auto it = pa ? s_mpab.find(pa) : s_mpab.end();
    return it != s_mpab.end() && it->second.psw == g_psw && it->second.fShadow2;
}

// (Sly 3) the shield up (orig3 0x1C3DB8, Sly's vt slot 80: the SMA +0x1F2C not in its state 0x1A0): immune to every
// damage but kinds 0x2000 / 0x4000; a hit flashes the part +0x1F30 (oid 418: 0x1FE728 with 1) at most every 0.5 s
bool FShieldBlocks3(ACTOR* pa, int kind)
{
    auto it = pa ? s_mpab.find(pa) : s_mpab.end();
    if (it == s_mpab.end() || it->second.psw != g_psw || !it->second.psmaShield) return false;
    if (OidSmaCur(it->second.psmaShield) == 0x1A0 || kind == 0x2000 || kind == 0x4000) return false;
    if (g_clock.t - it->second.tShieldFlash > 0.5f)
    {
        it->second.tShieldFlash = g_clock.t;
        for (const auto& [ib, plo] : pa->palo->apart)
            if (ib == (FN3_TAG | 0x1F30u)) ExplodeLo(plo, nullptr);
    }
    return true;
}

// orig3: 0x21F410 (ids >= 0x43 never; a power-up the current job lends: its task's state, task3.h NJobLentPowerup3)
bool FPowerupOwned(int id)
{
    if (const auto* def = sly3::FindGadgetDefinition(id))
        return def->allowsCharacter(ActorGadgetCharacter(GadgetPlayer()));
    const int id3 = sly3::Item3FromItem2(id);   // (the progress keeps Sly 3's ids)
    if (id3 < 0 || id3 >= 0x43) return false;
    if (const int n = NJobLentPowerup3(id3); n != -1) return n != 0;   // (the job's lent power-up: its task done)
    const CRef r = RefGetProgress({"powerUps", "mppukfAcquired", std::to_string(id3)});
    return r.m_tagk == TAGK_S32 ? r.m_n != 0 : r.m_tagk == TAGK_Bool ? r.m_bool != 0 : false;
}

#ifdef SLY_RUNTIME_BEHAVIOR
// Read the existing slot records only. AbOf initializes a player's inventory
// and is therefore deliberately not used by this read-only host import.
bool ReadStockGadget(uint32_t item, slyforge::StockGadget& out)
{
    static_assert(slyforge::Host::GadgetCount == sly3::C_ITEM);
    if (!g_psw || item >= sly3::C_ITEM) return false;
    const auto row = sly3::Item3(static_cast<int>(item));
    if (row.name <= 0 || row.chr < sly3::CHR3_SLY || row.chr > sly3::CHR3_MURRAY) return false;
    const int id = sly3::Item2FromItem3(static_cast<int>(item));
    out = {};
    out.owned = FPowerupOwned(id);
    if (row.use != 1 && row.use != 2) return true;
    auto* player = PloPoCurrent(g_psw);
    if (!player || !player->fInWorld) return true;
    auto it = s_mpab.find(PactorFromLo(player));
    if (it == s_mpab.end() || it->second.psw != g_psw) return true;
    for (unsigned i = 0; i < 3; ++i) {
        const auto& slot = it->second.a[i];
        if (slot.id != id) continue;
        out.assignedMask |= 1u << i;
        if (slot.state == 1) out.heldMask |= 1u << i;
    }
    return true;
}
#endif

void StartActorAbility(ACTOR* pa, int id)
{
    // This entry point is for authored stock actions. Guest activation needs a held slot.
    if (pa && id < sly3::MODGADGET_FIRST) StartAbility(pa, id);
}

// orig: part of 0x140F90 (event 0x27C), cane ability branch. The caller checks the ASEGA owner.
bool ReleaseCaneAbility(ACTOR* pa)
{
    if (pa->n4C8 != 11) return false;
    if (!pa->pasegAbility)
    {
        // The original still spends the pending ability when no clip was bound.
        if (pa->n9BC != 34 && pa->n9BC != 35 && pa->n9BC != 15) return false;
        SpendActorPower(pa, pa->n9BC);
    }
    else if (pa->idAbility == pa->n9BC)
    {
        RetractAsegaPp(&pa->pasegaAbility);
        pa->idAbility = -1;
    }
    else
    {
        SpendActorPower(pa, pa->n9BC);
        ApplyAsegCur(pa->pasegAbility, pa->palo, 0.0f, 1.0f, 8, &pa->pasegaAbility);
        pa->idAbility = pa->n9BC;
    }
    pa->pasegAbility = nullptr;
    pa->n9BC = -1;
    return true;
}

// orig: 0x0019F170: the guards' freeze (Temporal Lock 14) on / off: every guard (class 0x38, 0x15E9C8 kind 0x105) put in
// mode 14, or taken out of it when it is in it. (Its time is Murray's in Sly 3: gang.cpp SetMurrayTimeLock)
void SetGuardsFrozen(bool f)
{
    if (!g_psw) return;
    for (const auto& up : g_psw->aploAll)
    {
        LO* plo = up.get();
        if (!plo->fInWorld || !FCidDerivedFrom(plo->Cid(), S3CID(0x38))) continue;
        GUARD* pg = PguardFromLo(plo);
        if (!pg) continue;
        if (f) SetGuardMode(pg, 0xE);  // 0x207030
        else if (pg->nMode == 0xE) SetGuardMode(pg, -1);
        if (FPrint()) std::printf("gadget: guard %d mode %d (t %.3f)\n", plo->oid, pg->nMode, g_clock.t);
    }
}

// Sly 3 event 0x2E9. The caller checks the ASEGA owner. Only Murray can activate Temporal Lock.
bool ReleaseTimeLock(ACTOR* pa)
{
    if (pa->n4C8 != 11 || pa->pasegAbility || pa->n9BC != 14) return false;
    MURRAY* p = PmurrayFromLo(pa->palo);
    if (!p || p->fTimeLock) return false;
    SpendActorPower(pa, pa->n9BC);
    SetMurrayTimeLock(p, true);
    pa->pasegAbility = nullptr;
    pa->n9BC = -1;
    if (FPrint()) std::printf("gadget: %s Temporal Lock released t %.3f\n", SzPlayer(pa), g_clock.t);
    return true;
}

// orig: part of 0x140F90 (event 0x27C), Guttural Roar branch (case 0x15: 0x141CD0 spend, then 0x19F220(G, 0x15): every guard
// (0x15E9C8 kind 0x105, class 0x38) put in mode 0x15 by 0x207030). The caller checks the ASEGA owner.
bool ReleaseRoar(ACTOR* pa)
{
    if (pa->n4C8 != 11 || pa->pasegAbility || pa->n9BC != 0x15) return false;
    SpendActorPower(pa, pa->n9BC);
    if (g_psw)
        for (const auto& up : g_psw->aploAll)
            if (LO* plo = up.get(); plo->fInWorld && FCidDerivedFrom(plo->Cid(), S3CID(0x38)))
                if (GUARD* pg = PguardFromLo(plo)) SetGuardMode(pg, 0x15);
    pa->pasegAbility = nullptr;
    pa->n9BC = -1;
    if (FPrint()) std::printf("gadget: %s Guttural Roar released t %.3f\n", SzPlayer(pa), g_clock.t);
    return true;
}

// orig: part of 0x140F90 (event 0x27C), Smoke Bomb branch. The caller checks the ASEGA owner.
bool ReleaseSmokeBomb(ACTOR* pa)
{
    if (pa->n4C8 != 11 || pa->pasegAbility || pa->n9BC != 23) return false;
    const int powerBefore = NActorPower(pa);
    SpendActorPower(pa, pa->n9BC);
    LO* effect = nullptr;
    // (PC, split screen's teams: a second Sly's own bomb, at him)
    SLY* const pslyOwn = dynamic_cast<SLY*>(pa);
    if (SLY* sly = pslyOwn ? pslyOwn : PslyGlobal())
        if (LO* proxy = PloSlyPart(sly, 0x2010))
            effect = PloAcquireProxyObject(g_psw, proxy, false);
    if (effect) SetAloParent(static_cast<ALO*>(effect), nullptr, nullptr, 3);
    const int removed = RemoveActorAlarms(pa->palo);
    SetGuardAlarmResume(g_clock.t + GElf(0x2BCC94));
    pa->pasegAbility = nullptr;
    pa->n9BC = -1;
    if (FPrint())
        std::printf("SMOKE_EVENT {\"time\":%.9g,\"power_before\":%d,\"power_after\":%d,\"effect\":%d,\"removed\":%d,\"alarm_resume\":%.9g}\n",
                    g_clock.t, powerBefore, NActorPower(pa), effect ? effect->oid : -1, removed, TGuardAlarmResume());
    return true;
}

int NActorPower(ACTOR* pa)
{
    const char* sz = SzPlayer(pa);
    if (int32_t* pn = sz ? PnProgressSlot({sz, "mpCur"}) : nullptr) return *pn;   // (+0x12FC)
    // (Sly 3 has no "mpCur" in its progress: the actor keeps it, orig3 0x1F4430 +0x174)
    return pa->nPower3;
}

void SetActorPower(ACTOR* pa, int n)
{
    const char* sz = SzPlayer(pa);
    if (int32_t* pn = sz ? PnProgressSlot({sz, "mpCur"}) : nullptr) *pn = n < pa->n1300 ? n : pa->n1300;
    else pa->nPower3 = n < pa->n1300 ? (n > 0 ? n : 0) : pa->n1300;   // orig3 0x1F4438: clamped to [0, the max]
}

// orig3: 0x154460: the item's cost (D_00343098 +0xC); in the two-player games (GAME 0x36DBE0 == 2) Smoke Bomb (Sly 3 0x19)
// costs 0x1A, and the power spent the first slot is set to item 0 (0x1548E8(0, 0): the power-up gone)
void SpendActorPower(ACTOR* pa, int id)
{
    if (id == -1) return;
    const bool f2p = g_psw && g_psw->nScreenMode3 == 2;
    const int cost = f2p && sly3::Item3FromItem2(id) == 0x19 ? 0x1A : ItemPower(id);
    SetActorPower(pa, NActorPower(pa) - cost);
    pa->g1304 = g_clock.t;
    if (f2p && NActorPower(pa) <= 0) SetActorAbilitySlot(pa, 0, sly3::Item2FromItem3(0));
}

void DrainActorPower(ACTOR* pa, float g)
{
    ABILITIES& ab = AbOf(pa);
    ab.g1308 += g * g_clock.dt;
    const int n = static_cast<int>(ab.g1308);   // (cvt.w.s: toward zero)
    if (n == 0) return;
    ab.g1308 -= static_cast<float>(n);
    const int m = NActorPower(pa) - n;
    SetActorPower(pa, m > -1 ? m : 0);
}

uint32_t GrfAbilityButton(ACTOR* pa, int id)
{
    if (id == -1) return 0;
    ABILITIES& ab = AbOf(pa);
    uint32_t mask = 0;
    for (int i = 0; i < 3; ++i)
        if (ab.a[i].id == id) mask |= s_agrfSlot[i];  // orig: 0x141EA8 includes every matching loaded slot
    return mask;
}

void UpdateActorAbilities(ACTOR* pa)
{
    PADCTL* pc = PpadctlOfActor(pa);
    if (!pc) return;   // (+0x150)
    if (FPcCarm(pa->palo)) return;   // (PC addition, debug menu only: Carmelita's moveset has no gadgets)
    UpdateOutfit3(pa->palo);   // (Sly 3: a disguise's change, outfit3.h)
    // (debug, tests) SLY3_HURTAT=frame[,frame..]: the player offered a damage message (kind 0x100, from behind) at those
    // frames through the game's own acceptance (FAcceptDamage: the immunities, the shield), the result printed
    extern int g_iframeMain;
    if (static const char* s_sz = std::getenv("SLY3_HURTAT"); s_sz)
        for (const char* pch = s_sz; pch && *pch; pch = std::strchr(pch, ',') ? std::strchr(pch, ',') + 1 : nullptr)
            if (std::atoi(pch) == g_iframeMain)
            {
                CTMSG ctm;
                ctm.ploReceiver = pa->palo;
                ctm.grfFilter = 0x100;
                ctm.pos = PosAloCenter(pa->palo);
                ctm.vec = glm::vec3(1.0f, 0.0f, 0.0f);
                const int cBefore = DmgCounterOf(pa) ? *DmgCounterOf(pa) : -1;
                const bool f = FAcceptDamage(pa, &ctm);
                std::printf("hurt: frame %d %s: accepted %d, health %d -> %d\n", g_iframeMain, SzPlayer(pa), f, cBefore, DmgCounterOf(pa) ? *DmgCounterOf(pa) : -1);
            }
    ABILITIES& ab = AbOf(pa);
    const float dt = g_clock.dt;
    if (ab.followAirborne && ab.activeGadget < 0 && GadgetMovement(pa) != jts::Jump)
        ab.followAirborne = false;
    for (auto& [id, state] : ab.gadgetStates)
    {
        const auto* def = sly3::FindGadgetDefinition(id);
        if (!def || !def->allowsCharacter(ab.character) || pa != GadgetPlayer()) continue;
#ifdef SLY_RUNTIME_BEHAVIOR
        namespace behavior = slyforge::behavior;
        if (def->isGuest())
        {
            const behavior::AbilityFrame input{{behavior::Ability, behavior::Reservoir},
                ab.activeGadget == id, !!pa->pxpFloor, state.overheated, state.fuel, state.heat,
                def->fuelCapacity, def->fuelPerSecond, def->fuelRecoveryPerSecond,
                def->heatPerSecond, def->heatRecoveryPerSecond, 0, 0, 0, 0};
            behavior::AbilityResult result{};
            if (behavior::run(def->key, dt, input, result))
                state = {result.fuel, result.heat, result.overheated != 0};
            continue;
        }
#endif
#if SLY_LEGACY_GADGETS
        sly3::legacy::updateResource(state, ab, id, pa, def, dt);
#endif
    }
    if (ab.psmaShield && FPrint())
    {
        static OID s_oidLast = -2;
        if (OidSmaCur(ab.psmaShield) != s_oidLast)
            std::printf("gadget: shield state %d (blocks damage kind 1: %d)\n", s_oidLast = OidSmaCur(ab.psmaShield),
                        FShieldBlocks3(pa, 1) ? 1 : 0);
    }
    for (int i = 0; i < 3; ++i)
    {
        const uint32_t grf = s_agrfSlot[i];
        ABSLOT& e = ab.a[i];
        if (e.state == 0)
        {
            if (!GrfPadctlTakePressed(pc, grf, 0.15f)) continue;   // 0x1C46C0 (D_3E19999A)
            if (!FCanDo(pa, e.id))
            {
                if (FPrint()) std::printf("gadget: %s can't use %d now\n", SzPlayer(pa), e.id);
                PsndStartSound(0x2E);
            }
            // orig3 0x1540E8: Sly 3 refuses only an empty meter (power <= 0 for an item that costs; the spend clamps at 0:
            // Sly 2's 0x141A50 wanted the whole cost); Shadow Power 1 / 2 are refused and Combat Dodge only allowed
            // with a guard in reach (+0x11C4 == 4 = the native's n10EC, the target's kind from 0x194A40's pick: 4 a
            // guard in reach, as FActorTargetInReach)
            else if ((NActorPower(pa) <= 0 && ItemPower(e.id) > 0) ||
                     ((sly3::Item3FromItem2(e.id) == 0x20 || sly3::Item3FromItem2(e.id) == 0x22) && pa->n10EC == 4) ||
                     (sly3::Item3FromItem2(e.id) == 0x1A && pa->n10EC != 4))
            {
                // too little power: the refusal's sound and the meter's flash (+0x1304)
                if (FPrint()) std::printf("gadget: %s too little power for %d (%d < %d)\n", SzPlayer(pa), e.id, NActorPower(pa), ItemPower(e.id));
                PsndStartSound(0x2E);
                pa->g1304 = g_clock.t;
            }
            else
            {
                const int use = ItemUse(e.id);
#ifdef SLY_RUNTIME_BEHAVIOR
                // The slot passed its native checks. Some effects resolve
                // later or may fail, so this counts actions, never hits.
                if ((use == 1 || use == 2) && g_psw && pa->palo == PloPoCurrent(g_psw)
                    && !sly3::FindGadgetDefinition(e.id))
                    slyforge::ModLoader::acceptedGadget(sly3::Item3FromItem2(e.id));
#endif
                SetAbilityState(pa, e, use);
            }
        }
        else if (e.state == 1)
        {
#ifdef SLY_RUNTIME_BEHAVIOR
            if (ab.activeGadget >= 0 && e.id == ab.activeGadget)
            {
                if (!ab.heldAbility.keep((pc->grfbtn & grf) != 0, [&] { return FCanDo(pa, e.id); }))
                    SetAbilityState(pa, e, 0);
                continue;
            }
#endif
            if (!(pc->grfbtn & grf) || !FCanDo(pa, e.id)) SetAbilityState(pa, e, 0);
            else if (!sly3::FindGadgetDefinition(e.id))
            {
                // orig3 0x154608 (vt slot 115): the held item drains its table's +0x10 power a second (Thief Reflexes 2,
                // Shadow Power 3 / 3, Rocket Boots 5); an empty meter ends it (0x154350 with 0). (Sly 2's 0x141DD0 had
                // D_002BD260 / D_002BD264 for its two time gadgets.) In the two-player games (0x36DBE0 == 2) the empty
                // meter also takes the power-up away (0x1548E8(0, 0): Cops and Robbers' Rocket Boots)
                DrainActorPower(pa, float(sly3::Item3(sly3::Item3FromItem2(e.id)).drain));
                if (NActorPower(pa) <= 0)
                {
                    SetAbilityState(pa, e, 0);
                    if (g_psw && g_psw->nScreenMode3 == 2) SetActorAbilitySlot(pa, 0, sly3::Item2FromItem3(0));
                }
            }
        }
    }
}

// orig3 0x152828's loop over the three slots (0x154350(p, slot, 0)), on an in-place reset (the actors' vt slot 32):
// each slot's held item ended (e.g. a power drained while held), the slots kept
void EndActorAbilitySlots(ACTOR* pa)
{
    if (!pa) return;
    ABILITIES& ab = AbOf(pa);
    for (ABSLOT& e : ab.a) SetAbilityState(pa, e, 0);
}

std::string_view ActorGadgetCharacter(ACTOR* actor)
{
    if (!actor || !g_psw || g_psw->nScreenMode3 == 2 || FPcCarm(actor->palo)) return {};
    return AbOf(actor).character;
}

void SetActorGadgetVariant(ACTOR* actor, const std::string& variant)
{
    if (!dynamic_cast<SLY*>(actor) || variant.empty()) return;
    auto& ab = AbOf(actor);
    const auto character = "custom:" + variant;
    if (ab.character == character) return;
    for (auto& slot : ab.a)
        if (slot.id != slot.stockId) ReplaceSlot(actor, ab, slot, slot.stockId);
    ab.character = character;
    ab.gadgetStates.clear();
    ApplySavedGadgetSlots(actor, ab);
    if (actor == GadgetPlayer()) RefreshGadgetMenu();
}

#ifdef SLY_RUNTIME_BEHAVIOR
bool GuestGadgetAllowed(int id)
{
    const auto* def = sly3::FindGadgetDefinition(id);
    return def && def->isGuest() && def->allowsCharacter(ActorGadgetCharacter(GadgetPlayer()));
}

int GuestGadgetSlot(int id)
{
    if (!GuestGadgetAllowed(id)) return -1;
    const auto& ab = AbOf(GadgetPlayer());
    for (int i = 0; i < 3; ++i)
        if (ab.a[i].id == id) return i;
    return -1;
}

bool SetGuestGadgetEquipped(int id, int slot)
{
    auto* player = GadgetPlayer();
    const auto* def = sly3::FindGadgetDefinition(id);
    if (!player || !def || !def->isGuest() || !def->registered || slot < -1 || slot >= 3) return false;
    auto& ab = AbOf(player);
    if (!def->matchesCharacter(ab.character)) return false;
    if (slot >= 0)
    {
        if (!def->allowsCharacter(ab.character)) return false;
        SetActorAbilitySlot(player, slot, id);
        return ab.a[slot].id == id;
    }
    // A disabled item can have a saved binding while its live slot shows the original item.
    for (int i = 0; i < 3; ++i)
        if (ModGadgetSlot(ab.character, i) == def->key) SetModGadgetSlot(ab.character, i, {});
    ApplySavedGadgetSlots(player, ab);
    UpdateAbilityDisplay(player);
    return true;
}

void RefreshGuestGadgets()
{
    auto* player = GadgetPlayer();
    if (player) (void)AbOf(player);
    for (auto& [actor, ab] : s_mpab)
    {
        if (ab.psw != g_psw) continue;
        // Only the controlled actor is guaranteed live. The other records can be
        // reconciled from their cached stock IDs without following stale pointers.
        ApplySavedGadgetSlots(actor == player ? player : nullptr, ab);
    }
    if (player) UpdateAbilityDisplay(player);
    RefreshGadgetMenu();
}

void ForgetGuestGadget(int id)
{
    const auto* def = sly3::FindGadgetDefinition(id);
    if (!def || !def->isGuest()) return;
    ForgetModGadget(def->key);
    RefreshGuestGadgets();
    for (auto& [actor, ab] : s_mpab) ab.gadgetStates.erase(id);
}

void DetachGuestGadget(int id)
{
    if (!sly3::FindGadgetDefinition(id)) return;
    if (FGadgetMenuShown()) SetGadgetMenu(-1);
    // World teardown must preserve the saved choice and never dereference old actors.
    for (auto& [actor, ab] : s_mpab)
    {
        for (auto& slot : ab.a)
            if (slot.id == id) ReplaceSlot(nullptr, ab, slot, slot.stockId);
        ab.gadgetStates.erase(id);
    }
}
#endif

// Only menu input toggles a binding. Programmatic assignment remains idempotent.
bool UnbindCustomAbility(ACTOR* actor, int slot, int selected)
{
    if (!actor || actor != GadgetPlayer() || unsigned(slot) >= 3) return false;
    const auto* definition = sly3::FindGadgetDefinition(selected);
    if (!definition || IdActorAbilitySlot(actor, slot) != selected) return false;
    auto& ab = AbOf(actor);
    auto& entry = ab.a[slot];
    SetModGadgetSlot(ab.character, slot, {});
    ReplaceSlot(actor, ab, entry, entry.stockId);
    UpdateAbilityDisplay(actor);
    if (FPrint()) std::printf("gadget: unbound %s slot=%d restored=%d\n", definition->key.c_str(), slot + 1, entry.id);
    return true;
}

namespace
{
// Mission ownership changes affect the underlying stock slot, even while a guest
// is equipped or temporarily disabled. Only an explicit assignment replaces that choice.
void SetStockSlot(ACTOR* pa, ABILITIES& ab, int i, int id, bool assign)
{
    // orig3 0x1548E8: two-player games never write slots to the save.
    const char* sz = g_psw && g_psw->nScreenMode3 == 2 ? nullptr : SzPlayer(pa);
    if (assign && sz && g_psw) SetModGadgetSlot(ab.character, i, {});
    if (assign || ab.a[i].id == ab.a[i].stockId)
    {
        SetAbilityState(pa, ab.a[i], 0);
        ReplaceSlot(pa, ab, ab.a[i], id);
        ab.a[i].t = g_clock.t;
    }
    ab.a[i].stockId = id;
    for (int j = 0; j < 3; ++j)
    {
        auto& slot = ab.a[j];
        if (j != i && slot.stockId == id)
        {
            // Moving a stock item must also remove a duplicate underneath a guest.
            if (slot.id == id) ReplaceSlot(pa, ab, slot, -1);
            slot.stockId = -1;
        }
        if (sz)
        {
            CRef r;
            r.SetS32(slot.stockId < 0 ? slot.stockId : sly3::Item3FromItem2(slot.stockId));
            FSetProgress({sz, "apukCur", std::to_string(j)}, r);
        }
    }
    UpdateAbilityDisplay(pa);  // vt slot 105
}
}  // namespace

// orig 0x00141FC8: slot i takes id, ending its held action and emptying another slot holding id.
void SetActorAbilitySlot(ACTOR* pa, int i, int id)
{
    if (!pa || static_cast<unsigned>(i) >= 3) return;
    ABILITIES& ab = AbOf(pa);
    if (id < sly3::MODGADGET_FIRST) return SetStockSlot(pa, ab, i, id, true);
    const auto* custom = sly3::FindGadgetDefinition(id);
    if (!custom || pa != GadgetPlayer() || !custom->allowsCharacter(ab.character)) return;
    if (ab.a[i].id == id) return;
    SetModGadgetSlot(ab.character, i, custom->key);
    ApplySavedGadgetSlots(pa, ab);
    UpdateAbilityDisplay(pa);
    if (FPrint()) std::printf("jetpack: assigned %s slot=%d\n", custom->key.c_str(), i + 1);
}

void RevalidateActorAbilitySlots(ACTOR* actor)
{
    if (!actor) return;
    auto& ab = AbOf(actor);
    for (int i = 0; i < 3; ++i)
        if (!FPowerupOwned(ab.a[i].stockId))
            SetStockSlot(actor, ab, i, sly3::Item2FromItem3(0), false);
}

// orig 0x0014C258 (from the transition 0x20E890 on a reload of the same world with the request's flag 0x40)
void RemoveMegaJump(SW* psw)
{
    LO* plo = psw ? PloPoCurrent(psw) : nullptr;
    ACTOR* pa = plo ? PactorFromLo(plo) : nullptr;
    if (!pa) return;
    ABILITIES& ab = AbOf(pa);
    for (int i = 0; i < 3; ++i)   // 0x141E78 (the slot of 0x1F)
        if (ab.a[i].stockId == 0x1F)
        {
            SetStockSlot(pa, ab, i, -1, false);
            break;
        }
    CRef r;   // 0x1DAF38(0x1F, 0)
    r.SetBool(false);
    FSetProgress({"powerUps", "mppukfAcquired", std::to_string(sly3::Item3FromItem2(0x1F))}, r);  // (Sly 3's 30)
}

namespace
{
struct INITRESOURCEPROPERTIES
{
    INITRESOURCEPROPERTIES()
    {
        // The photographer job tests 39 and the current outfit together. Let
        // the job itself enforce its restricted areas and choose the retry.
        RegisterObjectGetter3(806, [](LO* plo) {
            CRef r;
            r.SetS32(int32_t(plo->U32Field3(0, 0x1400, 0xFFFFFFFFu)));
            return r;
        });
        RegisterObjectGetter3(815, [](LO* plo) {  // PAL 0x2BCC40 -> 0x173418
            CRef r;
            r.SetBool(FOutfitWorn3(plo));
            return r;
        });
        // orig: 0x001FFD98 / 0x00200598, EOPIDs 726..729: the actor's live counters and capacities.
        RegisterObjectGetter(726, [](LO* plo) {
            CRef r;
            if (ACTOR* pa = PactorFromLo(plo))
                r.SetS32(DmgCounterOf(pa) ? DmgCapacityOf(pa) :
                    int32_t(plo->U32Field(0, 0xDFC, uint32_t(DmgCapacityOf(pa)))));  // field +0xDFC
            return r;
        });
        RegisterObjectSetter(726, [](LO* plo, const CRef& ref) {
            if (ACTOR* pa = PactorFromLo(plo))
            {
                const int n = NArg({ref}, 0);
                SetDmgCapacity(pa, n);  // field write only: changing capacity does not refill/clamp the counter
                plo->SetField(0, 0xDFC, uint32_t(n));  // preserve it through the native late actor init
            }
        });
        RegisterObjectGetter(727, [](LO* plo) {
            CRef r;
            if (ACTOR* pa = PactorFromLo(plo))
                if (int* count = DmgCounterOf(pa)) r.SetS32(*count);  // orig: 0x00258280
            return r;
        });
        RegisterObjectSetter(727, [](LO* plo, const CRef& ref) {
            if (ACTOR* pa = PactorFromLo(plo))
                if (int* count = DmgCounterOf(pa))
                    *count = std::min(NArg({ref}, 0), DmgCapacityOf(pa));  // orig: 0x00144188, upper clamp only
        });
        RegisterObjectGetter(728, [](LO* plo) {
            CRef r;
            if (ACTOR* pa = PactorFromLo(plo))
                r.SetS32(DmgCounterOf(pa) ? pa->n1300 :
                    int32_t(plo->U32Field(0, 0x1300, uint32_t(pa->n1300))));  // field +0x1300
            return r;
        });
        RegisterObjectSetter(728, [](LO* plo, const CRef& ref) {
            if (ACTOR* pa = PactorFromLo(plo))
            {
                const int n = NArg({ref}, 0);
                pa->n1300 = n;  // field write only, with no current-power change
                plo->SetField(0, 0x1300, uint32_t(n));
            }
        });
        RegisterObjectGetter(729, [](LO* plo) {
            CRef r;
            if (ACTOR* pa = PactorFromLo(plo)) r.SetS32(NActorPower(pa));  // orig: 0x001441A0
            return r;
        });
        RegisterObjectSetter(729, [](LO* plo, const CRef& ref) {
            if (ACTOR* pa = PactorFromLo(plo)) SetActorPower(pa, NArg({ref}, 0));  // orig: 0x001441C0
        });
    }
} s_initResourceProperties;
}

// (cmworld.cpp's SetCmFocusObject: the players' slot 78 0x144480 ends with vt slot 105)
void UpdateAbilityDisplayLo(LO* plo)
{
    if (ACTOR* pa = plo ? PactorFromLo(plo) : nullptr) UpdateAbilityDisplay(pa);
}

// Script bindings of the abilities' slots that authored scripts reach (SLY2N_UNBOUND sweep; audit 2026-11 P10):
// 0x10B490 (EOPID 768 -> 0x141E78: the slot holding the ability id, -1 none) and 0x10B3E8 (EOPID 767 -> 0x141FC8: a
// slot set to an ability). Natively stubs: the scripts asking which slot holds a gadget got void.
#include "objmethod.h"
namespace
{
struct INITGADGETMETHODS
{
    INITGADGETMETHODS()
    {
        RegisterObjectMethod(0x10B490, [](LO* plo, const std::vector<CRef>& a) {
            CRef r;
            int i = -1;
            if (ACTOR* pa = PactorFromLo(plo))
            {
                const int id = sly3::Item2FromItem3(NArg(a, 0, -1));
                const ABILITIES& ab = AbOf(pa);
                for (int k = 0; k < 3; ++k)
                    if (ab.a[k].id == id)
                    {
                        i = k;
                        break;
                    }
            }
            r.SetS32(i);
            return r;
        });
        RegisterObjectMethod(0x10B3E8, [](LO* plo, const std::vector<CRef>& a) {
            // Authored Sly 3 calls use disc item IDs, as do the slots in the save.
            if (ACTOR* pa = PactorFromLo(plo))
                SetActorAbilitySlot(pa, NArg(a, 0, 0), sly3::Item2FromItem3(NArg(a, 1, -1)));
            return CRef(TAGK_Void);
        });
    }
} s_initgadgetmethods;
}  // namespace

int IdActorAbilitySlot(ACTOR* pa, int i) { return pa && i >= 0 && i < 3 ? AbOf(pa).a[i].id : -1; }

namespace
{
int EquippedGadgetSlot(ACTOR* actor)
{
    if (!actor || sly3::GadgetDefinitions().empty() || actor != GadgetPlayer()) return -1;
    ABILITIES& ab = AbOf(actor);
    int firstSlot = -1;
    for (int i = 0; i < 3; ++i)
    {
        const int id = ab.a[i].id;
        const auto* def = sly3::FindGadgetDefinition(id);
        if (!def || !def->allowsCharacter(ab.character)) continue;
        if (firstSlot < 0) firstSlot = i;
        if (ab.lastGadget == id) return i;
    }
    return firstSlot;
}
}

const sly3::MODGADGET* sly3::PEquippedGadget(ACTOR* actor)
{
    const int slot = EquippedGadgetSlot(actor);
    return slot < 0 ? nullptr : FindGadgetDefinition(AbOf(actor).a[slot].id);
}

#ifdef SLY_RUNTIME_BEHAVIOR
bool slyforge::equippedPanelInput(int id, behavior::AbilityFrame& frame)
{
    auto* player = g_psw ? PloPoCurrent(g_psw) : nullptr;
    auto* actor = player ? PactorFromLo(player) : nullptr;
    const int slot = EquippedGadgetSlot(actor);
    if (slot < 0 || IdActorAbilitySlot(actor, slot) != id) return false;
    const auto* def = sly3::FindGadgetDefinition(id);
    if (!def) return false;
    const auto& ab = AbOf(actor);
    const auto it = ab.gadgetStates.find(id);
    const auto state = it == ab.gadgetStates.end() ? GadgetState{def->fuelCapacity} : it->second;
    frame = BuildGadgetFrame(actor, *def, state, id == ab.activeGadget, behavior::Presentation);
    frame.slotIndex = slot;
    if (def->showFuelPercent) frame.context |= behavior::ShowPrimaryPercent;
    if (def->showHeatMeter) frame.context |= behavior::ShowSecondaryMeter;
    return true;
}
#endif

bool sly3::FGadgetHud(ACTOR* actor, GadgetMeter& hud)
{
    const int slot = EquippedGadgetSlot(actor);
    if (slot < 0) return false;
    ABILITIES& ab = AbOf(actor);
    const int id = ab.a[slot].id;
    const MODGADGET& def = *FindGadgetDefinition(id);
    const auto it = ab.gadgetStates.find(id);
    const GadgetState state = it == ab.gadgetStates.end() ? GadgetState{def.fuelCapacity} : it->second;
    const int fuel = std::clamp(int(std::lround(100.0f * state.fuel / def.fuelCapacity)), 0, 100);
    const int heat = std::clamp(int(std::lround(state.heat)), 0, 100);
    hud = {slot, fuel, heat, id == ab.activeGadget, state.overheated, def.showFuelPercent, def.showHeatMeter};
    return true;
}

void sly3::ApplyGadgetMotion(ACTOR* actor)
{
    if (GadgetDefinitions().empty() || !actor || actor != GadgetPlayer()) return;
    const auto it = s_mpab.find(actor);
    if (it == s_mpab.end()) return;
#ifdef SLY_RUNTIME_BEHAVIOR
    if (it->second.heldAbility.deferred()) return;
#endif
    const int id = it->second.activeGadget;
    const auto* def = FindGadgetDefinition(id);
    if (!def || g_clock.dt <= 0.0f || !FCanGadget(actor, id)) return;
    // Collision contacts remain native. A guest returns the new vertical speed
    // and may submit an emitter request using the style it registered.
    const SOST* state = Psost(actor->palo);
    const float gravity = state ? std::max(0.0f, -state->dvGravity.z) : 0.0f;
    glm::vec3 velocity = VelAloPos(actor->palo);
#ifdef SLY_RUNTIME_BEHAVIOR
    namespace behavior = slyforge::behavior;
    if (def->isGuest())
    {
        behavior::AbilityFrame input{};
        if (def->usesGuestActions())
            input = BuildGadgetFrame(actor, *def, it->second.gadgetStates.at(id), true, behavior::Propulsion);
        else input.header = {behavior::Ability, behavior::Thrust};
        input.velocityZ = velocity.z;
        input.gravityZ = -gravity;
        input.liftAcceleration = def->liftAcceleration;
        input.maxRiseSpeed = def->maxRiseSpeed;
        behavior::AbilityResult result{};
        if (!behavior::run(def->key, g_clock.dt, input, result)) return;
        velocity.z = result.velocityZ;
        SetAloVelocityTo(actor->palo, velocity);
        if (def->usesGuestActions()) {
            if (result.actions & behavior::GadgetExhaust)
                if (const auto* style = slyforge::currentStyle(def->key))
                    EmitPairedTrail(actor, result.emitterBackCm, result.emitterHalfSpanCm, style->trail);
            return;
        }
    }
#endif
#if SLY_LEGACY_GADGETS
    if (!def->isGuest()) {
        sly3::legacy::applyMotion(velocity, def, gravity, g_clock.dt);
        SetAloVelocityTo(actor->palo, velocity);
    }
    EmitPairedTrail(actor, 29.f, 11.f, legacy::DefaultTrail{});
#endif
}


bool sly3::FGadgetCamera(ACTOR& actor, GadgetFollow& follow)
{
    if (GadgetDefinitions().empty() || GadgetMovement(&actor) != jts::Jump || &actor != GadgetPlayer()) return false;
    const auto it = s_mpab.find(&actor);
    if (it == s_mpab.end() || !it->second.followAirborne) return false;
    follow = {};
#ifdef SLY_RUNTIME_BEHAVIOR
    if (const auto* def = FindGadgetDefinition(it->second.lastGadget))
        if (const auto* m = slyforge::currentMotion(slyforge::behavior::Ability, def->key))
            follow = {m->lowerCm, m->upperCm, m->followSeconds};
#endif
    return true;
}
