// The player actors' AI (0x144B28..0x1461C8), using the same stack and path follower as the guards.
#include "actorai.h"
#include "game/sly3.h"
#include "actor.h"
#include "crv.h"
#include "activate.h"
#include "aipursuit.h"
#include "asega.h"
#include "clock.h"
#include "combo3.h"
#include "damage.h"
#include "gang.h"
#include "jump.h"
#include "nav.h"
#include "po.h"
#include "so.h"
#include "step.h"
#include "target.h"
#include "xfmath.h"
#include "jt.h"
#include "stepphys.h"
#include "sw.h"
#include "sly.h"
#include "game/task3.h"
#include "game/scptgame3.h"
#include "guard.h"
#include "aijobs.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace
{
glm::vec3 Pos(LO* p) { return PosAi(p); }
float Dxy(const glm::vec3& a, const glm::vec3& b) { return glm::length(glm::vec2(a - b)); }
bool Debug() { static const bool f = std::getenv("SLY2N_COMPANIONDEBUG") != nullptr; return f; }
// orig: 0x0019F540 (the explicit safe-ground entry, then 0x19F590) (orig3: 0x1C04E8, the same C in the Sly 3 decomp)
void RecoverTo(ACTOR* pa, const glm::vec3& pos)
{
    SAFEGROUND::ENTRY e{};
    e.pos = pos;
    RecoverActorTo(pa, e);
}
// Native equivalent of SOST +0xDC's region, which native navigation queries from the same actual position.
NAVREGION* Region(LO* p) { return PregionAt(Pos(p), !FCidDerivedFrom(p->Cid(), S3CID(0x30))); }
}  // namespace

// orig: 0x001448F0 (D_002BD2D8 10, D_002BD2D0 1) (orig3: 0x1572A0: a target within 10 of the last one is kept unless
// the next check was reset (0x1573A0: FLT_MAX, the follower's Enter); the distance from the actor's position)
void SetActorWatchTarget(ACTOR* pa, const glm::vec3& pos)
{
    auto& w = pa->watch;
    if (w.fActive || (glm::length(w.pos - pos) < 10.0f && w.t != FLT_MAX)) return;
    w.pos = pos;
    w.s = glm::length(Pos(pa->palo) - pos);
    w.t = g_clock.t + 1.0f;
}

// orig: 0x00144640 (orig3: 0x156FD0): the progress / recovery check, once a second, of an actor with AI jobs (+0x2A0) or
// driven by a script run (+0x115C, 0x156700): driven by a run, only while the run's pending command is the walk 0x30
// (whose done test sets the target, 0x229438 case 48); else while its follower 0xEF is in its state 0 (moving). One that
// came less than 30 nearer its target (in xy) since the last check is put on the ground at the target (0x198D78(100,
// -350), else the surface above it 0x1DA038) after the broadcast 0x5A.
// While the actor's players are paused by the scripts (0x1A9478 with its +0x130), the check instead takes out every step
// guard (class 0x3A) its attachment touches that is not in a reaction's script job (0xD3 +0x48): one not already fading
// out gets the actor as its last hitter (0x1F4DD8(guard, actor, -1, now)) and the knock-out broadcast 0x10; each is
// faded out over 0.5 s (0x2412C8); touching any, the check ends there. The recovery's veto: +0x2C is cleared before the
// broadcast 0x5A and tested after it (its one writer in the original is the shot job's clip events 0x4E / 0x4F on its
// owner's +0x10CC, 0x1A5750; natively that job runs on guards only, GUARD::fF60, so nothing sets it here).
void FadeAloOut(ALO* palo, float dt);   // 0x1F7BF8 / orig3 0x2412C8 (asegevent.cpp)
void UpdateActorWatch(ACTOR* pa)
{
    auto& w = pa->watch;
    if (w.fActive)
    {
        if (pa->jump.state == -1) w.fActive = 0;
        return;
    }
    static const bool s_fOld = std::getenv("SLY3_WATCH2") != nullptr;   // (debug: Sly 2's check, 0x144640)
    const int idRun = s_fOld ? -1 : IdActorRunCmd3(pa);
    if (s_fOld ? (!pa->n270 && !pa->prunScript) : (pa->n270 <= 0 && idRun < 0)) return;
    if (g_clock.t < w.t) return;
    w.t = g_clock.t + 1.0f;
    static const bool s_fNoContact = std::getenv("SLY3_WATCHCONTACT0") != nullptr;   // (debug: without the paused branch)
    if (!s_fOld && !s_fNoContact && FScripts3Active() && FPlayersPausedSel3(int(pa->palo->U32Field(0, 0x130, 0xFFFFFFFFu))))
    {
        bool fAny = false;
        OXA* poxa = pa->palo->psort ? pa->palo->psort->poxa : nullptr;
        std::vector<ALO*> aguard;
        for (OX* pox = poxa ? poxa->pox : nullptr; pox; pox = pox->poxNext)
            for (XP* pxp = pox->pxp; pxp; pxp = pxp->pxpNext)
            {
                ALO* po = pxp->axpd[pxp->axpd[0].paloRoot == pa->palo ? 1 : 0].paloRoot;
                if (!po || !FCidDerivedFrom(po->Cid(), S3CID(0x38))) continue;
                GUARD* pg = PguardFromLo(po);
                if (auto* job = pg ? dynamic_cast<JOBSCRIPT*>(PjobFind(pg, 0xA9)) : nullptr; job && job->fFromReact) continue;
                aguard.push_back(po);
            }
        for (ALO* po : aguard)   // (after the walk: the broadcast's handlers may change the contacts)
        {
            if (std::getenv("SLY3_WATCHPRINT"))
                std::printf("watch: actor %d paused, touching guard %d (fade rate %.2f): taken out t %.3f\n", pa->palo->oid, po->oid, po->dgFade, g_clock.t);
            if (0.0f <= po->dgFade)
            {
                po->SetField(0, 0x184, static_cast<uint32_t>(reinterpret_cast<uintptr_t>(pa->palo) & 0xFFFFFFFFu));   // 0x1F4DD8
                po->SetField(0, 0x188, 0xFFFFFFFFu);
                { uint32_t u; std::memcpy(&u, &g_clock.t, 4); po->SetField(0, 0x18C, u); }
                Broadcast3(0x10, po);
            }
            FadeAloOut(po, 0.5f);
            fAny = true;
        }
        if (fAny) return;
    }
    auto* p = dynamic_cast<JOBACTORFOLLOW*>(PjobFind(pa, 0xA8));
    if (static const bool s_f = std::getenv("SLY3_WATCHPRINT") != nullptr; s_f && (idRun >= 0 || !p || p->st != 0))
        std::printf("watch: actor %d t %.3f run op 0x%X follower %p state %d\n", pa->palo->oid, g_clock.t, idRun, (void*)p, p ? p->st : -9);
    if (s_fOld)
    {
        if (pa->prunScript || !p || p->st < 0 || p->st >= 2) return;
    }
    else if (idRun >= 0)
    {
        if (idRun != 0x30) return;
    }
    else if (!p || p->st != 0) return;
    const float d = s_fOld ? glm::length(Pos(pa->palo) - w.pos) : Dxy(Pos(pa->palo), w.pos);
    if (static const bool s_f = std::getenv("SLY3_WATCHPRINT") != nullptr; s_f)
        std::printf("watch: actor %d t %.3f d %.1f last %.1f target %.0f %.0f %.0f%s\n", pa->palo->oid, g_clock.t, d, w.s, w.pos.x, w.pos.y, w.pos.z,
                    w.s - d < 30.0f ? " -> recover" : "");
    if (w.s - d < 30.0f)  // D_002BD2D4 * D_002BD2D0
    {
        w.fVeto = 0;
        if (!s_fOld) Broadcast3(0x5A, pa->palo);
        glm::vec3 q = w.pos;
        if (w.fVeto) {}
        else if (s_fOld ? FDropOnGround(&q, 100.0f, -150.0f, false) : (FDropOnGround(&q, 100.0f, -350.0f, true) || FSnapPosToSurfaceAbove(&q)))
        {
            RecoverTo(pa, q);
            w.fActive = 1;
        }
    }
    w.s = d;
}

// orig: 0x00144B28 (orig3: 0x1D9010)
void JOBACTORFOLLOW::Init() { JOBFOLLOW::Init(); uSpeedActor = 1.0f; }
// orig: 0x00144B58 (orig3: 0x1D9040: 0x1D8070, the watch's next check reset 0x1573A0, its target 0x1572A0)
void JOBACTORFOLLOW::Enter()
{
    JOBFOLLOW::Enter();
    pactor->watch.t = FLT_MAX;
    SetActorWatchTarget(pactor, glm::vec3(pos));
}
// orig: 0x00144B90 (orig3: 0x1D9080 = 0x1D89B0 (the base update, the step 0x1D8140, the state by the radius: the near one
// in state 0, the far one else; outside: 0, inside: 1 (here 2)) and 0x1572A0). Sly 3 has no nav-way states (Sly 2's
// 0x1789F8 states 1 / 3 / 4); SLY3_FOLLOWA8=1: the copied Sly 2 update.
void JOBACTORFOLLOW::Update()
{
    static const bool s_fOld = std::getenv("SLY3_FOLLOWA8") != nullptr;
    if (s_fOld) Update1789F8();
    else Update89B0();
    SetActorWatchTarget(pactor, glm::vec3(pos));
}
// orig3: 0x1D8B40: the path taken (its end the goal), the follower at its start
void JOBACTORFOLLOW::Follow(const CRV* p, int fRev)
{
    JOBFOLLOW::Follow(p, fRev);
    static const bool s_fOld = std::getenv("SLY3_FOLLOWA8") != nullptr;
    if (!s_fOld && !p->apos.empty() && !p->fClosed) s = fRev ? SLengthCrv(p) : (p->as.empty() ? 0.0f : p->as.front());
    // (the arrival point +0x90: the path's last point, open or not; 0x1D8AC0 tests it with no open-curve test)
    if (!s_fOld && !p->apos.empty()) posEnd = glm::vec4(p->apos.back(), 0.0f);
}
// orig: 0x00178CD8 (A8 uses the common state change, without A7's guard animation jobs) (orig3: 0x1D8AA0)
void JOBACTORFOLLOW::SetState(int n)
{
    if (st == n) return;
    st = n;
    tSt = g_clock.t;
}
// orig: 0x00144BC8 (D_002BD2E0 {0,.01,0}, D_002BD2F0 500)
void JOBACTORFOLLOW::Drive(PADCTL* pc)
{
    AIJOB::Drive(pc);
    if (st != 0) return;   // (orig3 0x1D90B8: +0x3C, the state, 0 only)
    glm::vec3 d = glm::vec3(pos) - Pos(pactor->palo);
    d.z = 0.0f;
    const float u = std::clamp(glm::length(glm::vec2(d)) * 0.01f, 0.0f, 1.0f);
    if (u > 0.0f)
    {
        pc->uJoy = u * uSpeedActor;
        pc->radJoy = std::atan2(d.y, d.x);
    }
    if (fWalk) pc->grfbtn |= 8;
    if (!pcCopy || !(dtCopy < g_clock.t - tSt)) return;
    bool fOk = true;
    LO* source = pcCopy->plo;
    if (Dxy(Pos(pactor->palo), Pos(source)) > 500.0f) pc->grfbtn |= 8;
    if (ACTOR* pa = PactorFromLo(source)) fOk = ActorJumpKind(pa) != 0;
    if (!fOk) return;
    pc->grfbtn |= pcCopy->grfbtn & grfCopy;
    StampPadctl(pc);
}

// orig: 0x00144E20 (orig3: 0x157880, the same C in the Sly 3 decomp)
void JOBACTORWALK::Init()
{
    AIJOB::Init();
    sArrive = 40.0f;
    fWalk = 1;
    uSpeed = 1.0f;
}

// orig: 0x00144E68
void JOBACTORWALK::Enter()
{
    AIJOB::Enter();
    auto* follow = static_cast<JOBACTORFOLLOW*>(PjobPush(pactor, 0xA8));
    follow->fNoAvoid = fRun;
    follow->sArrive = sArrive;
    follow->fWalk = fWalk;
    follow->uSpeedActor = uSpeed;
    follow->fFree = fFree;   // (orig3 0x1578C8: walk +0x50 -> follower +0xA0)
    SetGoal(posGoal);
    follow->Enter();
}

// orig: 0x00144EE8 (orig3: 0x157950: the follower's arrival 0x1D8AC0 only, not its state, now that the steps' paths are
// Sly 3's routed ones (NavPathCrv3); until s3fix5-ai also its near state)
bool JOBACTORWALK::FAtGoal() const
{
    const auto* follow = static_cast<const JOBACTORFOLLOW*>(pchild);
    return !follow || follow->FArrived();
}

// orig: 0x00144F48 (Sly 3: 0x157970, with fSly3)
void JOBACTORWALK::SetGoal(const glm::vec3& pos)
{
    posGoal = pos;
    if (!pchild) return;
    // orig3 0x157970: a goal in another nav region than the actor's (the leaf entry at the goal, 0x1ED678(pos, 1), against
    // his region entry's region, +0xD8 -> +0xDC -> +0x10), unless the walk ignores the regions (+0x30, the run's +0x104):
    // the actor put there, the goal dropped onto what is under it (0x198D78(pos, 0, 0, 100, -350)), through his
    // position slot 34 less his base +0x260; then his route from there
    if (fSly3 && !fRun)
    {
        const REGENT* entry = Pregent(pactor->palo);
        const NAVREGION* regionSelf = entry ? entry->preg : nullptr;
        if (PregionAt(pos, true) != regionSelf)
        {
            glm::vec3 v = pos;
            FDropOnGround(&v, 100.0f, -350.0f, true);
            if (static const bool s_f = std::getenv("SLY3_PATHPRINT") != nullptr; s_f)
                std::printf("pathstep: actor %d put at its goal %.1f %.1f %.1f (another region) t %.3f\n", pactor->palo->oid, v.x, v.y, v.z, g_clock.t);
            SetStepPos(pactor, v - glm::vec3(pactor->vecBase));
            pactor->safe.c = 0;
        }
    }
    // orig3 0x157970 -> 0x1EF038: the path from the actor's position, routed in his region (none when the walk ignores
    // the regions: straight; a failed search: Sly 3's 5-unit stub, arrived at once)
    CRV* curve = &pactor->crv294;
    const REGENT* entry = Pregent(pactor->palo);
    const NAVREGION* region = entry && entry->nGenNav == NGenNav() ? entry->preg : nullptr;
    const glm::vec3 self = Pos(pactor->palo);
    NavPathCrv3(fRun ? nullptr : region, self, posGoal, curve);
    if (static const bool s_f = std::getenv("SLY3_PATHPRINT") != nullptr; s_f && fSly3)
    {
        std::printf("walk3: actor %d goal %.0f %.0f %.0f run %d region %p curve:", pactor->palo->oid, posGoal.x, posGoal.y, posGoal.z, fRun, (const void*)region);
        for (const glm::vec3& q : curve->apos) std::printf(" (%.0f %.0f %.0f)", q.x, q.y, q.z);
        std::printf("\n");
    }
    static_cast<JOBACTORFOLLOW*>(pchild)->Follow(curve, 0);
}

namespace
{
const glm::vec3 AXIS_Z3(0.0f, 0.0f, 1.0f);
float SStart3(const CRV* p) { return p->as.empty() ? 0.0f : p->as.front(); }  // 0x22DFB0 (Sly 2's 0x1E6620)
}

// orig3: 0x157508 (Init: no step yet)
void JOBPATHSTEP3::Init()
{
    AIJOB::Init();
    s = -1.0f;
}

// orig3: 0x157538 (Enter): the step's place from the actor's (nearest from the last one, else on the whole curve), the
// walk 0xF4 pushed with the run's flags, the first step forced (its goal kept: the walk has no follower yet), the walk
// entered (its follower made, the goal's region rule applied)
void JOBPATHSTEP3::Enter()
{
    AIJOB::Enter();
    if (!pcrv) return;
    const glm::vec3 self = Pos(pactor->palo);
    glm::vec3 q;
    float sN = 0.0f;
    if (0.0f <= s) NearestCrvS(pcrv, self, s, &q, nullptr, nullptr, &sN, &AXIS_Z3);   // 0x22EEA0
    else NearestCrvAll(pcrv, self, &q, nullptr, nullptr, &sN, &AXIS_Z3);              // 0x22EA88
    s = sN;
    auto* pwalk = static_cast<JOBACTORWALK*>(PjobPush(pactor, 0xC1));
    pwalk->fSly3 = 1;
    // (the step's +0x58 copied into the walk's +0x30: 0 routes in the actor's region with the follower's avoidance and
    // the cross-region warp; until s3fix5-ai always straight, s3-player round 24's workaround for h_ext's boat)
    pwalk->fRun = fNoAvoid;
    pwalk->fWalk = fWalk;
    pwalk->uSpeed = uSpeed;
    Step(true);
    pwalk->Enter();
}

// orig3: 0x157648 (Update): the next step once the walk's follower arrived (0x157950 -> 0x1D8AC0)
void JOBPATHSTEP3::Update()
{
    AIJOB::Update();
    auto* pwalk = static_cast<JOBACTORWALK*>(pchild);
    if (pwalk && pwalk->FAtGoal()) Step(false);
}

// orig3: 0x157688: 200 further along the curve (back when not forward), held at its ends (an open curve) or wrapped;
// unless forced, nothing for less than 5; the walk's goal at the curve's point there
void JOBPATHSTEP3::Step(bool fForce)
{
    if (!pcrv) return;
    float d = fForward ? 200.0f : -200.0f;
    float t = s + d;
    bool fClamped = false;
    if (!pcrv->fClosed)
    {
        const float c = std::clamp(t, SStart3(pcrv), SLengthCrv(pcrv));
        fClamped = c != t;
        t = c;
    }
    else t = SWrapCrv(pcrv, t);
    if (!fForce && std::fabs(s - t) < 5.0f) return;
    s = t;
    EvalCrvS(pcrv, t, &pos, nullptr);
    auto* pwalk = static_cast<JOBACTORWALK*>(pchild);
    if (!pwalk) return;
    // orig3 0x157A80: an unclamped step is a free run (walk +0x50, its follower's +0xA0)
    pwalk->fFree = !fClamped;
    if (auto* pfollow = static_cast<JOBACTORFOLLOW*>(pwalk->pchild)) pfollow->fFree = pwalk->fFree;
    if (pwalk->pchild || fForce) pwalk->SetGoal(pos);
    else
    {
        // (natively a follower that ended with its goal: the walk entered again on the new one)
        pwalk->posGoal = pos;
        pwalk->Enter();
    }
}

// orig3: 0x1577C0: at the curve's end (0x157800: within 10 of it, an open curve) and the walk arrived
bool JOBPATHSTEP3::FDone() const
{
    if (!pcrv || pcrv->fClosed) return false;
    const float g = fForward ? SLengthCrv(pcrv) : SStart3(pcrv);
    if (10.0f < std::fabs(s - g)) return false;
    const auto* pwalk = static_cast<const JOBACTORWALK*>(pchild);
    return !pwalk || pwalk->FAtGoal();
}

// orig: 0x00145010 (D_002BD330/338 ranges are 0..600 and 0..1200)
void JOBCOMPANION::Init()
{
    AIJOB::Init();
    st = -1;
    dtPredict = 0.25f;
    sNear = 250.0f; sFar = 350.0f; svNear = 1.0f; svFar = 1.2f;
}
// orig: 0x00145080 (orig3: 0x15D728, the same code in Sly 3)
void JOBCOMPANION::Enter() { AIJOB::Enter(); SetState(0); }
// orig: 0x001450B0 (orig3: 0x171188, the same code in Sly 3)
void JOBCOMPANION::Exit() { AIJOB::Exit(); SetState(-1); }

// orig: 0x001450E0: the companion's and followed actor's target records, preserving their list order.
LO* JOBCOMPANION::FindEnemy()
{
    LO* best = nullptr;
    float scoreBest = FLT_MAX;  // D_002A4E30
    const glm::vec3 pos = Pos(ploFollow);
    const uint64_t mask = GrfStateBit(7) | GrfStateBit(0x10) | GrfStateBit(0x16) | GrfStateBit(0x17) |
                          GrfStateBit(0x2A) | GrfStateBit(0x2B);
    auto candidates = [&](TARGETREC* pt, bool fFollow) {
        if (!pt) return;
        for (GUARD* pg : pt->apguard)
        {
            if (pg->grfState & mask) continue;
            float score = glm::length(pos - Pos(pg->palo));
            if (fFollow) score = 200.0f + score;         // D_002BD310
            if (pg->palo == ploEnemy) score = -200.0f + score * 0.8f;  // D_002BD300
            if (FGuardState(pg, 3)) score = -400.0f + score;           // D_002BD320
            if (score < scoreBest) { scoreBest = score; best = pg->palo; }
        }
    };
    candidates(PtargetrecOf(pactor->palo), false);  // actor +0x1088 (0x1400B8)
    candidates(PtargetrecFind(ploFollow), true);
    return best;
}

// orig: 0x001457A8
void JOBCOMPANION::PlanFollow()
{
    posFollow = Pos(ploFollow);
    glm::mat3 basis(1.0f);
    glm::vec3 pos = posFollow;
    if (STEP* ps = PstepFromLo(ploFollow))
    {
        const float c = std::cos(ps->radHeading), s = std::sin(ps->radHeading);
        basis[0] = glm::vec3(c, s, 0); basis[1] = glm::vec3(-s, c, 0); basis[2] = glm::vec3(0, 0, 1);
        pos -= basis * ps->vecVel * dtPredict;
    }
    else if (FCidDerivedFrom(ploFollow->Cid(), S3CID(0x30)))
    {
        ALO* palo = static_cast<ALO*>(ploFollow);
        basis = palo->apxfRef[2] ? glm::mat3(palo->apxfRef[2]->matWorld) : glm::mat3(1.0f);
        pos += VelAloPos(palo) * dtPredict;
    }
    pos += basis * offset;
    const glm::vec3 self = Pos(pactor->palo);
    NAVREGION* preg = Region(pactor->palo);
    CRV* crv = &pactor->crv294;
    // (orig3 0x158368: the path record 0x1EF038 in the actor's region, to himself when the followed one is in another;
    // no region: straight; a failed search: the 5-unit stub)
    NavPathCrv3(preg, self, preg && Region(ploFollow) != preg ? self : pos, crv);
    static_cast<JOBACTORFOLLOW*>(pchild)->Follow(crv, 0);
}

// orig: 0x001459C0 (0x145AA8: target's region, SOST +0xDC -> +0x10)
bool JOBCOMPANION::FNeedRecover()
{
    NAVREGION* preg = Region(ploFollow);
    if (!preg || preg == Region(pactor->palo) || (preg->pmesh && preg->pmesh->oid == 0x2CA)) return false;
    if (ACTOR* pa = PactorFromLo(ploFollow); pa && pa->jump.state != -1) return false;
    glm::vec3 pos = Pos(ploFollow);
    if (ItriNav(preg, pos, 0) < 0) return false;
    NAVPOLY* apoly[0x81];
    const int cpoly = CpolyNear(preg, pos, pos, 0x80, apoly);
    for (int i = 0; i < cpoly; ++i)
        if (FPolyContains(apoly[i], pos)) return false;  // 0x1C09A0
    if (!FDropOnGround(&pos, 100.0f, -150.0f, false)) return false;
    posRecover = pos;
    return true;
}

// orig: 0x00145B18
void JOBCOMPANION::SetState(int n)
{
    if (st == n) return;
    EndChildJob(&pchild);
    st = n;
    tSt = g_clock.t;
    if (Debug()) std::printf("companion: t %.3f actor %d state %d enemy %d\n", g_clock.t, pactor->palo->oid, n,
                             ploEnemy ? ploEnemy->oidInstance : -1);
    if (n == 0)
    {
        auto* p = static_cast<JOBACTORFOLLOW*>(PjobPush(pactor, 0xA8));
        if (PODATA* pd = PpodataFromLo(ploFollow))
        {
            p->pcCopy = pd->ppadctl;
            p->grfCopy = 8;
            p->dtCopy = GRandInRange(0.1f, 0.3f);
        }
        PlanFollow();
        p->Enter();
    }
    else if (n == 1) RecoverTo(pactor, posRecover);
    else if (n == 2)
    {
        const CID cid = pactor->palo->Cid();
        const CID kind = cid == S3CID(0x36) ? 0xC3 : cid == S3CID(0x37) ? 0xC4 : cid == S3CID(0x35) ? 0xC5 : 0;
        if (kind)
        {
            auto* p = PjobPush(pactor, kind);
            if (auto* pm = dynamic_cast<JOBCOMPANIONATTACK*>(p)) pm->ploEnemy = ploEnemy;
            if (p) p->Enter();
        }
    }
}

// orig: 0x001453F0
void JOBCOMPANION::Update()
{
    AIJOB::Update();
    const glm::vec3 a = Pos(pactor->palo), b = Pos(ploFollow);
    const float dxy = Dxy(a, b);
    LO* enemy = FindEnemy();
    const float d = enemy ? std::min(glm::length(Pos(enemy) - a), glm::length(Pos(enemy) - b)) : FLT_MAX;
    while (!FJobDone(this))
    {
        const int old = st;
        switch (st)
        {
        case 0:
            if (FNeedRecover()) SetState(1);
            else if (0.0f <= d && d <= 600.0f) { ploEnemy = enemy; SetState(2); }
            break;
        case 1: if (pactor->jump.state == -1) SetState(0); break;
        case 2:
            if (FNeedRecover()) SetState(1);
            else if (!(0.0f <= d && d <= 1200.0f)) SetState(0);
            else if (auto* p = dynamic_cast<JOBCOMPANIONATTACK*>(pchild); p && p->st == -1) SetState(0);
            break;
        }
        if (st == old) break;
    }
    if (st == 0)
    {
        auto* p = static_cast<JOBACTORFOLLOW*>(pchild);
        if (!Region(pactor->palo)) p->fNoAvoid = 1;
        if (Dxy(posFollow, b) > 200.0f) PlanFollow();  // D_002BD340
        if (pactor->pasega)
        {
            const float u = std::clamp((dxy - sNear) / (sFar - sNear), 0.0f, 1.0f);
            SetAsegaSpeed(pactor->pasega, (1.0f - u) * svNear + u * svFar);
        }
    }
}

// orig: 0x00145CD0 / 0x001461C8 / 0x001466C0 (orig3: 0x158878, the same C in the Sly 3 decomp)
void JOBCOMPANIONATTACK::Init() { AIJOB::Init(); st = -1; }
// orig: 0x00145D00 / 0x001461F8 / 0x001466F0
void JOBCOMPANIONATTACK::Enter()
{
    AIJOB::Enter();
    SetState(0);
    SetActorTargets(pactor, 4, ploEnemy, 4, ploEnemy);
    pactor->grf10E0 |= 1;
}
// orig: 0x00145D68 / 0x00146260 / 0x00146758
void JOBCOMPANIONATTACK::Exit() { AIJOB::Exit(); pactor->grf10E0 &= ~1u; }
// orig: 0x00146158
void JOBMURRAYATTACK::SetState(int n)
{
    if (st == n) return;
    if (st == 2) UnlockJob(this);
    st = n;
    tSt = g_clock.t;
    if (st == 2) LockJob(this);
    if (Debug()) std::printf("companion attack: t %.3f actor %d state %d enemy %d\n", g_clock.t, pactor->palo->oid, n,
                             ploEnemy ? ploEnemy->oidInstance : -1);
}
// orig: 0x00145DB0
void JOBMURRAYATTACK::Update()
{
    AIJOB::Update();
    if (st == -1) return;
    GUARD* pg = PguardFromLo(ploEnemy);
    if (pactor->nSubDF4 != -1 || !ploEnemy || !FLoActive(ploEnemy) || (pg && pg->f330)) { SetState(-1); return; }
    glm::vec3 d = Pos(ploEnemy) - Pos(pactor->palo);
    d.z = 0.0f;
    const float len = glm::length(d);
    const glm::vec3 dir = len < 1e-4f ? glm::vec3(1, 0, 0) : d * (1.0f / len);  // D_002A2DA0
    int old;
    do
    {
        old = st;
        switch (st)
        {
        case 0:
            if (len < 300.0f)
            {
                const ALO* palo = pactor->palo;
                const glm::vec3 facing = palo->apxfRef[2] ? glm::vec3(palo->apxfRef[2]->matWorld[0]) : glm::vec3(1, 0, 0);
                if (0.8f < glm::dot(facing, dir)) SetState(2);
            }
            else if (350.0f < len) SetState(1);
            break;
        case 1: if (len < 250.0f) SetState(0); break;
        case 2:
            if (auto* pm = dynamic_cast<MURRAY*>(pactor); pm && pm->n1810 == -1 && 0.1f < g_clock.t - tSt) SetState(-1);
            break;
        }
    } while (old != st);
}
// orig: 0x00146068: synthesize ordinary Square input for 0.1 s; contact/damage remains the punch sensor's work.
void JOBMURRAYATTACK::Drive(PADCTL* pc)
{
    AIJOB::Drive(pc);
    if (st < 0 || st >= 3) return;
    const glm::vec3 d = Pos(ploEnemy) - Pos(pactor->palo);
    pc->uJoy = st == 0 ? 0.1f : 1.0f;
    pc->radJoy = std::atan2(d.y, d.x);
    if (st == 2 && g_clock.t - tSt < 0.1f) { pc->grfbtn |= 0x80; StampPadctl(pc); }
    if (Debug()) std::printf("companion pad: t %.3f actor %d state %d u %.3f heading %.3f buttons %X enemy %d\n",
                             g_clock.t, pactor->palo->oid, st, pc->uJoy, pc->radJoy, pc->grfbtn, ploEnemy->oidInstance);
}

namespace
{
// The enemy's direction in xy (D_002A2DA0 when degenerate) and its length.
float DirToEnemy(ACTOR* pa, LO* ploEnemy, glm::vec3* pdir)
{
    glm::vec3 d = Pos(ploEnemy) - Pos(pa->palo);
    d.z = 0.0f;
    const float len = glm::length(d);
    *pdir = len < 1e-4f ? glm::vec3(1, 0, 0) : d * (1.0f / len);
    return len;
}
bool FFacing(ACTOR* pa, const glm::vec3& dir)
{
    const ALO* palo = pa->palo;
    const glm::vec3 facing = palo->apxfRef[2] ? glm::vec3(palo->apxfRef[2]->matWorld[0]) : glm::vec3(1, 0, 0);
    return 0.8f < glm::dot(facing, dir);
}
bool FAttackEnds(ACTOR* pa, LO* ploEnemy)
{
    GUARD* pg = PguardFromLo(ploEnemy);
    return pa->nSubDF4 != -1 || !ploEnemy || !FLoActive(ploEnemy) || (pg && pg->f330);
}
}  // namespace

// orig: 0x00146650
void JOBBENTLEYATTACK::SetState(int n)
{
    if (st == n) return;
    if (st == 2) UnlockJob(this);
    st = n;
    tSt = g_clock.t;
    if (st == 2) LockJob(this);
}
// orig: 0x001462A8 (D_002BD350 350, D_002BD358 {250, 350})
void JOBBENTLEYATTACK::Update()
{
    AIJOB::Update();
    if (st == -1) return;
    if (FAttackEnds(pactor, ploEnemy)) { SetState(-1); return; }
    glm::vec3 dir;
    const float len = DirToEnemy(pactor, ploEnemy, &dir);
    int old;
    do
    {
        old = st;
        switch (st)
        {
        case 0:
            if (len < 350.0f) { if (FFacing(pactor, dir)) SetState(2); }
            else if (350.0f < len) SetState(1);
            break;
        case 1: if (len < 250.0f) SetState(0); break;
        case 2:
            if (BENTLEY* pb = PbentleyFromLo(pactor->palo); pb && sly3::NCombo3State(pb) == -1 && 0.1f < g_clock.t - tSt)
                SetState(-1);
            break;
        }
    } while (old != st);
}
// orig: 0x00146560
void JOBBENTLEYATTACK::Drive(PADCTL* pc)
{
    AIJOB::Drive(pc);
    if (st < 0 || st >= 3) return;
    const glm::vec3 d = Pos(ploEnemy) - Pos(pactor->palo);
    pc->uJoy = st == 0 ? 0.1f : 1.0f;
    pc->radJoy = std::atan2(d.y, d.x);
    if (st == 2 && g_clock.t - tSt < 0.1f) { pc->grfbtn |= 0x80; StampPadctl(pc); }
}

// orig: 0x00146E18 (the strikes 2..4 hold the actor)
void JOBSLYATTACK::SetState(int n)
{
    if (st == n) return;
    if (st >= 2 && st <= 4) UnlockJob(this);
    st = n;
    tSt = g_clock.t;
    if (st >= 2 && st <= 4) LockJob(this);
    if (Debug()) std::printf("companion sly attack: t %.3f actor %d state %d enemy %d\n", g_clock.t, pactor->palo->oid, n,
                             ploEnemy ? ploEnemy->oidInstance : -1);
}
// orig: 0x001467A0 (D_002BD360 450, D_002BD368 400, D_002BD36C 550, D_002BD370 0.2)
void JOBSLYATTACK::Update()
{
    AIJOB::Update();
    if (st == -1) return;
    if (FAttackEnds(pactor, ploEnemy)) { SetState(-1); return; }
    glm::vec3 dir;
    const float len = DirToEnemy(pactor, ploEnemy, &dir);
    SLY* ps = PslyFromLo(pactor->palo);
    int old;
    do
    {
        old = st;
        switch (st)
        {
        case 0:
            if (len < 450.0f)
            {
                if (FFacing(pactor, dir)) SetState(GRandInRange(0.0f, 1.0f) < 0.3f ? 3 : 2);
            }
            else if (550.0f < len) SetState(1);
            break;
        case 1: if (len < 400.0f) SetState(0); break;
        case 2: if (ps && ps->mode == -1 && 0.1f < g_clock.t - tSt) SetState(-1); break;
        case 3:
            if (0.1f < g_clock.t - tSt)
            {
                if (pactor->jump.state == -1) SetState(-1);
                else if (pactor->jump.state == 1 && 0.2f < g_clock.t - pactor->jump.t20) SetState(4);
            }
            break;
        case 4: if (0.1f < g_clock.t - tSt && ps && ps->jts != jts::N2AirSwing) SetState(-1); break;
        }
    } while (old != st);
}
// orig: 0x00146B18: 0 leaves the stick; 3 jumps toward him (speed 0.1..1 by the distance: -0.25 + d / 640)
void JOBSLYATTACK::Drive(PADCTL* pc)
{
    AIJOB::Drive(pc);
    if (st < 1 || st > 4) return;
    const glm::vec3 d = Pos(ploEnemy) - Pos(pactor->palo);
    pc->radJoy = std::atan2(d.y, d.x);
    pc->uJoy = 1.0f;
    const bool fNew = g_clock.t - tSt < 0.1f;
    if (st == 3)
    {
        pc->uJoy = std::clamp(-0.25f + glm::length(glm::vec2(d)) * 0.0015625f, 0.1f, 1.0f);
        if (fNew && pactor->jump.state == -1) { pc->grfbtn |= 0x40; StampPadctl(pc); }
    }
    else if ((st == 2 || st == 4) && fNew) { pc->grfbtn |= 0x80; StampPadctl(pc); }
    if (Debug()) std::printf("companion sly pad: t %.3f actor %d state %d u %.3f heading %.3f buttons %X enemy %d\n",
                             g_clock.t, pactor->palo->oid, st, pc->uJoy, pc->radJoy, pc->grfbtn, ploEnemy->oidInstance);
}

// orig: 0x00146E98: Murray's +0x1AC0 on (the charge goes on: 0x1B8EC0), his state 12 (0x1B6078), its wind-up (0x1B8D30)
void JOBMURRAYRAGE::Enter()
{
    AIJOB::Enter();
    MURRAY* pm = PmurrayFromLo(pactor->palo);
    if (!pm) return;
    pm->palo->SetField(0, 0x1AC0, 1);
    SetMurrayState(pm, 12);
    SetMurrayBerserk(pm, 0);
}
// orig: 0x00146EE0
void JOBMURRAYRAGE::Exit()
{
    AIJOB::Exit();
    MURRAY* pm = PmurrayFromLo(pactor->palo);
    if (!pm) return;
    pm->palo->SetField(0, 0x1AC0, 0);
    SetMurrayState(pm, 0);
}
// orig: 0x00146F18: the wind-up faces Sly (0x2046B0) and keeps the heading; the charge turns toward him at 15 rad/s
// at most (0x11CFE0) while he is within 0.5 rad of that heading (D_002BD374 / D_002BD378)
void JOBMURRAYRAGE::Update()
{
    AIJOB::Update();
    MURRAY* pm = PmurrayFromLo(pactor->palo);
    LO* ploSly = nullptr;
    if (g_psw)
        for (LO* p : g_psw->mpcidaplo[S3CID(0x35)])
            if (!p->ploCloneOf) { ploSly = p; break; }  // 0x2E1E40
    if (!pm) return;
    switch (pm->n1840)
    {
    case 0:
        if (ploSly) SetStepPhysHeadingToward(pm->palo, PosLoWorld(ploSly) - PosLoWorld(pm->palo));
        radCharge = pm->radHeading;
        break;
    case 1:
        if (ploSly)
        {
            const glm::vec3 d = PosLoWorld(ploSly) - PosLoWorld(pm->palo);
            const float rad = std::atan2(d.y, d.x);
            if (std::fabs(RadNormalize(rad - radCharge)) < 0.5f)
            {
                const glm::vec3 x(MatJtLo(pm->palo)[0]);
                const float radCur = std::atan2(x.y, x.x);  // 0x204740
                SetStepPhysHeading(pm->palo, radCur + GLimitAbs(RadNormalize(rad - radCur), 15.0f * g_clock.dt));
            }
        }
        break;
    default: break;
    }
}

void SetMurrayRage(ACTOR* pa, bool f)
{
    if (!pa) return;
    ClearJobs(pa);  // 0x1EECD0 (+0x26C)
    if (!f) return;
    AIJOB* pj = PjobPush(pa, 0xC6);  // 0x205438
    pj->Enter();                     // vt slot 8
}

// orig: 0x001EF138 (the actor-job cases)
std::unique_ptr<AIJOB> PjobNewActor(CID cid)
{
    switch (cid)
    {
    case 0xA8: return std::make_unique<JOBACTORFOLLOW>();
    case 0xC1: return std::make_unique<JOBACTORWALK>();
    case CID_JOBPATHSTEP3: return std::make_unique<JOBPATHSTEP3>();
    case 0xC2: return std::make_unique<JOBCOMPANION>();
    case 0xC3: return std::make_unique<JOBMURRAYATTACK>();
    case 0xC4: return std::make_unique<JOBBENTLEYATTACK>();
    case 0xC5: return std::make_unique<JOBSLYATTACK>();
    case 0xC6: return std::make_unique<JOBMURRAYRAGE>();
    default: return nullptr;
    }
}
// orig: 0x00142540
void SetActorFollow(ACTOR* pa, LO* target, const glm::vec3& offset)
{
    ClearJobs(pa);
    if (!target) return;
    auto* p = static_cast<JOBCOMPANION*>(PjobPush(pa, 0xC2));
    p->ploFollow = target;
    p->offset = offset;
    p->Enter();
}


