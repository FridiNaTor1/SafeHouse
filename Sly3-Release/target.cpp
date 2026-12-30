// The actors' targets (orig 0x140558 each frame of the actor's update: the guards of the 0x3E1444 list ranked by
// 0x208E70; the nearest and the best kept by vt slot 95 0x140678 at +0x10DC / +0x10E4 and +0x10E8 / +0x10EC): target.h.

#include "clock.h"
#include "game/sly3.h"
#include "target.h"
#include "activate.h"

#include "actor.h"
#include "ai.h"
#include "aihit.h"
#include "aijobs.h"
#include "brx.h"
#include "cls.h"
#include "disc.h"
#include "guard.h"
#include "interact.h"
#include "jt.h"
#include "lo.h"
#include "po.h"
#include "so.h"
#include "stepphys.h"
#include "sw.h"
#include "vecmat.h"
#include "xf.h"
#include "xfphys.h"

#include <algorithm>
#include <bit>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <set>
#include <string>

bool FPointInsideShape(LO* plo, const glm::vec3& pos);  // detect.cpp (0x227C90)

void LookScore(ACTOR* pa, LO* po, LO* const* ppoCur, float* pdxy, float* pdz);
namespace
{
void WarnOnce(const std::string& what)
{
    static std::set<std::string> s_set;
    if (s_set.insert(what).second) std::fprintf(stderr, "target: %s not ported\n", what.c_str());
}

// (0x1A62E8, vt slot 31: an ALO's center; another object's world position, e.g. an interest point cid 0x15)
glm::vec3 PosOf(LO* plo) { return FIsLoDerivedFrom(plo, S3CID(0x30)) ? PosAloCenter(static_cast<ALO*>(plo)) : PosLoWorld(plo); }


// orig: 0x00208E70 (the guard's rank for the actor: 4 the actor is the object of its grab / carry, 3 inside its
// volume +0x3F4 (+0x3F8 for the current one of kind 3), 2 near, 1 far, 0 out of range. These are player
// target ranks. A guard's detector and alarm state are evaluated separately.)
int NRankGuard(GUARD* pg, ACTOR* pa, float* pgDist)
{
    float dxy = 0.0f, dz = 0.0f;
    LookScore(pa, pg->palo, &pa->plo10DC, &dxy, &dz);
    *pgDist = dxy;
    // (the guard's ranges, its options 301..307 at Sly 3's +0x384..+0x3A8, which the scripts change too; the defaults
    // are the constructor's, USA 0x2509E8..0x250A3C / PAL 0x251050..0x2510A4)
    const auto n3 = [&](uint32_t ib, uint32_t u) { return pg->palo->U32Field3(0, ib, u); };
    const auto g3 = [&](uint32_t ib, float g) { return cmm::F32(n3(ib, std::bit_cast<uint32_t>(g))); };
    const bool f364 = n3(0x384, 1) != 0, f37C = n3(0x39C, 1) != 0;
    const float g368[2] = {g3(0x388, 0.0f), g3(0x38C, 0.0f)}, g370[2] = {g3(0x390, -100.0f), g3(0x394, 350.0f)},
                g378 = g3(0x398, 1000.0f), g380[2] = {g3(0x3A0, -800.0f), g3(0x3A4, 800.0f)}, g388 = g3(0x3A8, 3000.0f);
    if (!FGuardState(pg, 1))
    {
        if (f364 && pa->f10F0)
        {
            LO* po = nullptr;
            // the object of its pursuit (state 0x1D), of its hit jobs 0xA1 / 0xA2 (the hit's source +0x50), of its
            // launch 0xB1 (the launcher +0x5C: when it is the actor, 500 nearer, D_002C3D90)
            if (FGuardState(pg, 0x1D)) po = pg->plo38C;
            else if (FGuardState(pg, 5))
            {
                if (auto* pj = dynamic_cast<JOBHIT*>(PjobFind(pg, 0xA1))) po = pj->hit.psource;
            }
            else if (FGuardState(pg, 6))
            {
                if (auto* pj = dynamic_cast<JOBHIT*>(PjobFind(pg, 0xA2))) po = pj->hit.psource;
            }
            else if (FGuardState(pg, 0x17))
            {
                if (auto* pj = dynamic_cast<JOBB1*>(PjobFind(pg, 0xB1)))
                {
                    po = pj->ploOwner;
                    if (po == pa->palo) *pgDist += -500.0f;
                }
            }
            if (po && (po == pa->palo || FIsLoDerivedFrom(po, S3CID(0x34)))) return 4;
        }
        LO* pl = (static_cast<LO*>(pg->palo) == pa->plo10DC && pa->n10E4 == 3) ? pg->plo3F8 : pg->plo3F4;
        if (pl && pl->fInWorld && FPointInsideShape(pl, PosOf(pa->palo))) return 3;
    }
    const float* lm = FGuardState(pg, 0x17) ? g368 : g370;
    if (dxy <= g378 * 0.7f && lm[0] <= dz && dz <= lm[1] && f364) return 2;  // (0x2C3D94; 0x11D910)
    if (dxy <= g388 && g380[0] <= dz && dz <= g380[1] && f37C) return 1;
    return 0;
}
}  // namespace

// orig: 0x001428D8 (how far po is from the actor for its look and its targets: the horizontal distance (the current
// target's (never: the original compares the actor with its own +0x10DC) less 200 + 0.2 d) less, with the stick
// pushed toward po, up to 500 + d / 2; the height difference)
void LookScore(ACTOR* pa, LO* po, LO* const* ppoCur, float* pdxy, float* pdz)
{
    const glm::vec3 d = PosOf(pa->palo) - PosOf(po);
    float dxy = std::sqrt(d.x * d.x + d.y * d.y);
    float g22 = 0.0f, g23 = 0.0f;
    if (static_cast<LO*>(pa->palo) == *ppoCur)
    {
        g22 = -200.0f + dxy * (-0.2f + dxy * 0.0f);  // (0x2BD280)
        g23 = 0.0f + d.z * (-0.2f + d.z * 0.0f);     // (0x2BD290)
    }
    PODATA* ppd = PpodataFromLo(pa->palo);
    if (ppd && ppd->ppadctl && 1e-4f < dxy)
    {
        const PADCTL& pc = *ppd->ppadctl;
        const glm::vec3 v(std::cos(pc.radJoy) * pc.uJoy, std::sin(pc.radJoy) * pc.uJoy, 0.0f);  // 0x11E1A0
        const float u = (v.x * d.x + v.y * d.y + v.z * d.z) / dxy;
        const float c = std::clamp(0.5f + u * (-0.5f + u * 0.0f), 0.0f, 1.0f);  // (0x2BD2A0, 0x2BBB60)
        const float h = -500.0f + dxy * (-0.5f + dxy * 0.0f);                // (0x2BD2B0)
        g22 += c * h;
    }
    *pdxy = dxy + g22;
    *pdz = d.z + g23;
}

// orig: 0x001431D0: the nearest's (+0x10DC) launch job 0xB1 by this actor stops tracking it (+0x60)
void StopNearestLaunchTracking(ACTOR* pa)
{
    if (!pa->plo10DC) return;
    if (GUARD* pg = PguardFromLo(pa->plo10DC))
        if (auto* pj = dynamic_cast<JOBB1*>(PjobFind(pg, 0xB1)); pj && pj->ploOwner == pa->palo) pj->fTrack = 0;
}

// orig: 0x00140678 (vt slot 95: the nearest (+0x10DC, its rank +0x10E4) and the best (+0x10E8, +0x10EC)) (orig3: 0x152D50, the same C in the Sly 3 decomp)
void SetActorTargets(ACTOR* pa, int nNear, LO* ploNear, int nBest, LO* ploBest)
{
    if (ploNear != pa->plo10DC) StopNearestLaunchTracking(pa);  // 0x1431D0
    if (std::getenv("SLY2N_TARGETPRINT") && (nBest != pa->n10EC || ploBest != pa->plo10E8 || nNear != pa->n10E4 || ploNear != pa->plo10DC))
        std::printf("targets %d t %.3f: near %d (%d) best %d (%d)\n", pa->palo ? pa->palo->oid : -1, g_clock.t, ploNear ? ploNear->oid : -1, nNear,
                    ploBest ? ploBest->oid : -1, nBest);  // (debug: the actor's target changes)
    pa->n10EC = nBest;
    pa->plo10DC = ploNear;
    pa->n10E4 = nNear;
    pa->plo10E8 = ploBest;
}

// orig: 0x00140558
void PickActorTargets(ACTOR* pa)
{
    if (pa->grf10E0) return;
    float g0 = FLT_MAX, g1 = FLT_MAX;
    LO* p0 = nullptr, * p1 = nullptr;
    int n0 = -1, n1 = -1;
    for (GUARD* pg : ApguardActive())
    {
        LO* plo = pg->palo;
        float g = 0.0f;
        const int n = NRankGuard(pg, pa, &g);
        static const bool s_fDbg = std::getenv("SLY2N_TARGETDEBUG") != nullptr;
        if (s_fDbg)
            std::printf("target: t %.4f guard %d %p rank %d dist %.1f pos %.1f %.1f %.1f state 0x%llX 38C %d 3F4 %d %p at %.0f %.0f %.0f in %d\n", g_clock.t, plo->oid, (void*)plo, n, g,
                        PosOf(plo).x, PosOf(plo).y, PosOf(plo).z, static_cast<unsigned long long>(pg->grfState),
                        pg->plo38C ? pg->plo38C->oid : -1, pg->plo3F4 ? pg->plo3F4->oid : -1, (void*)pg->plo3F4,
                        pg->plo3F4 ? PosOf(pg->plo3F4).x : 0.0f, pg->plo3F4 ? PosOf(pg->plo3F4).y : 0.0f, pg->plo3F4 ? PosOf(pg->plo3F4).z : 0.0f,
                        pg->plo3F4 ? pg->plo3F4->fInWorld : -1);
        if (g < g0)
        {
            g0 = g;
            n0 = n;
            p0 = plo;
        }
        if (n1 < n || (n == n1 && g < g1))
        {
            g1 = g;
            n1 = n;
            p1 = plo;
        }
    }
    SetActorTargets(pa, n0, p0, n1, p1);
}
