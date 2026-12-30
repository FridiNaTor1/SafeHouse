// interactsplice.cpp: the splice methods of the actors that start / end their interactions (interact.h): the thunks'
// bodies (RefSetArgsFromSplice, then the game's function on the object). (Apart from interact.cpp: ref.h's SMP.)
#include "actor.h"
#include "asega.h"
#include "clock.h"
#include "gang.h"
#include "interact.h"
#include "reach.h"
#include "sly.h"
#include "jump.h"
#include "jt.h"
#include "objmethod.h"
#include "sw.h"
#include "task.h"
#include "update.h"

void UseObjectBy(LO* puse, ACTOR* pa);  // interact.cpp: the use's vt slot 51 (0x184130)
#include <cstdio>
#include <map>
#include <string>

void SetMurrayRage(ACTOR* pa, bool f);  // actorai.cpp (0x1B9CA0)

namespace
{
void WarnOnce(const std::string& what)
{
    static std::map<std::string, bool> s_mp;
    if (!s_mp[what])
    {
        std::fprintf(stderr, "interact: %s not ported (stubbed)\n", what.c_str());
        s_mp[what] = true;
    }
}
}  // namespace

// The splice methods on the actors (the thunks' bodies: RefSetArgsFromSplice, then the game's function on the object)
namespace
{
struct INITINTERACTMETHODS
{
    INITINTERACTMETHODS()
    {
        // EOPID 1105's setter (USA 0x1A35A8) writes the RESPONSE kind at +0x148.
        // The retail +0x124 belongs to the hook's authored vector, which can load after this setter.
        RegisterObjectSetter3(1105, [](LO* plo, const CRef& value) {
            plo->SetField(0, 0x148, static_cast<uint32_t>(value.RefCoerceS32().m_n));
        });
        // EOPID 910 (PAL option 556, a spire's +0x120, set by orig3 0x249610 around its events 5 / 6): who is on it.
        // The poles that bend and throw Sly (world 3's 155563) ask for it before the throw.
        RegisterObjectGetter3(910, [](LO* plo) {
            CRef ref;
            if (SLY* psly = PslyGlobal(); psly && psly->inter.ploTarget == plo) ref.SetBasic(psly->palo);
            return ref;
        });
        // USA option 525 / PAL 526, EOPID 787: the player's generic state from
        // vt slot 100 (Sly 0x1AF200). Sly 2's 751 has no automatic alias.
        // o_quarry's marksmen check for kind 3 while Sly reacts to a hit.
        RegisterObjectGetter3(787, [](LO* plo) {
            CRef ref;
            if (ACTOR* pa = PactorFromLo(plo)) ref.SetS32(ActorJumpKind(pa));
            return ref;
        });
        // 0x10C2E8 (the world's, one object: 0x195608, the world's aura on that tracked target: jt.cpp)
        RegisterObjectMethod(0x10C2E8, [](LO*, const std::vector<CRef>& a) {
            ShowJtAura(g_psw, PloArg(a, 0));
            return CRef(TAGK_Void);
        });
        // 0x10B028 (one int: the actor's vt slot 88, the state of a jump kind: e.g. 4 the safe house's)
        RegisterObjectMethod(0x10B028, [](LO* plo, const std::vector<CRef>& a) {
            if (ACTOR* pa = PactorFromLo(plo)) NotifyActorJumpKind(pa, NArg(a, 0));
            return CRef();
        });
        // 0x1007E8 (no arguments: 0x133340, the object's vt slot 3 (5): e.g. the safe house's checkpoint 393 from the
        // door's script's event 6, whose splice event 5 lets the safe house take the player (Sly's state 18))
        RegisterObjectMethod(0x1007E8, [](LO* plo, const std::vector<CRef>&) {
            HandleLoSpliceEvent(plo, 5, false, 0, nullptr);  // 0x1A61E0 (the base's slot 3)
            BroadcastTaskEvent(g_psw, 0x1A, plo);            // 0x1619A0
            return CRef(TAGK_Void);
        });
        // option 940 of Murray (EOPID 1052, thunk 0x10D3E8 -> 0x1B9CA0, one bool): the rage on / off (world 15's
        // hypno-boxes, block 77135's modules 139 / 141 / 143; R26). Unbound, he never stormed at Sly
        RegisterObjectMethod(0x10D3E8, [](LO* plo, const std::vector<CRef>& a) {
            const bool f = !a.empty() && (a[0].m_tagk == TAGK_Bool ? a[0].m_bool != 0 : a[0].RefCoerceS32().m_n != 0);
            SetMurrayRage(PactorFromLo(plo), f);
            return CRef(TAGK_Void);
        });
        // EOPID 1150 (USA option 1115, PAL 1117): Murray tosses Sly to a scripted point.
        RegisterObjectMethod3(0x10C118, [](LO* plo, const std::vector<CRef>& a) {
            if (MURRAY* murray = PmurrayFromLo(plo); murray && a.size() == 4 && a[3].m_tagk == TAGK_Vector)
            {
                ASEG* pickup = dynamic_cast<ASEG*>(PloArg(a, 0));
                ASEG* release = dynamic_cast<ASEG*>(PloArg(a, 1));
                if (pickup && release) StartScriptedSlyToss(murray, pickup, release, GArg(a, 2), a[3].GetVector());
            }
            return CRef(TAGK_Void);
        });
        // 0x100860 (option 13, EOPID 12, no arguments: 0x133380, the object's vt slot 3 (6)): e.g. Ep4's prison
        // elevator, whose ride script 80619 ends with it: the proxy 77357's event 6 sets t4_heist3_elevator (2546)
        // (R02; unbound, the task never came and "Get down to the ground floor" stayed)
        RegisterObjectMethod(0x100860, [](LO* plo, const std::vector<CRef>&) {
            HandleLoSpliceEvent(plo, 6, false, 0, nullptr);  // 0x1A61E0 (the base's slot 3)
            BroadcastTaskEvent(g_psw, 0x1B, plo);            // 0x1619A0
            return CRef(TAGK_Void);
        });
        // 0x10D5D0 (an object: the use's vt slot 51 with it as the user, 0x184130 / cid 0x24's 0x184330): e.g. the
        // intro's SCPT 1674 has Sly use 80398 through its event 4
        RegisterObjectMethod(0x10D5D0, [](LO* plo, const std::vector<CRef>& a) {
            if (ACTOR* pa = PactorFromLo(PloArg(a, 0))) UseObjectBy(plo, pa);
            return CRef(TAGK_Void);
        });
        // 0x10D660 (EOPID 1072, an object: 0x1841F0, may that player take the use: its players +0xFC AND the
        // actor's +0x1000)
        RegisterObjectMethod(0x10D660, [](LO* plo, const std::vector<CRef>& a) {
            CRef ref;
            ref.SetBool(FUseAllows(plo, PactorFromLo(PloArg(a, 0))));
            return ref;
        });
        // 0x10D6E0 (three oids: 0x1840B8, FAddRsmg (trigger) on the use's list +0x118 / +0x11C: the root, its state
        // machine, the state; 4 entries less one at most)
        RegisterObjectMethod(0x10D6E0, [](LO* plo, const std::vector<CRef>& a) {
            AddUseRsmg(plo, NArg(a, 0, -1), NArg(a, 1, -1), NArg(a, 2, -1));
            return CRef(TAGK_Void);
        });
        // 0x10D798 (a task's oid and a state: 0x1840F8, 0x161F10 on the use's list +0x15C / +0x160, 4 at most)
        RegisterObjectMethod(0x10D798, [](LO* plo, const std::vector<CRef>& a) {
            AddUseTask(plo, NArg(a, 0, -1), NArg(a, 1, -1));
            if (std::getenv("SLY2N_TASKREFS"))
                std::fprintf(stderr, "taskref use %d (cid 0x%X): task %d state %d\n", plo->oid, plo->Cid(), NArg(a, 0, -1), NArg(a, 1, -1));
            return CRef(TAGK_Void);
        });
        // 0x10A848 (an object: 0x142140, the interaction of kind 5 on it, null ends it)
        RegisterObjectMethod(0x10A848, [](LO* plo, const std::vector<CRef>& a) {
            if (ACTOR* pa = PactorFromLo(plo)) SetActorInteractObject(pa, 5, PloArg(a, 0));
            return CRef();
        });
        // 0x10AC80 (an object: 0x1421F8, kind 5 with the +0x900 reach)
        RegisterObjectMethod(0x10AC80, [](LO* plo, const std::vector<CRef>& a) {
            if (ACTOR* pa = PactorFromLo(plo))
            {
                LO* pt = PloArg(a, 0);
                SetActorInteractObject(pa, 5, pt);
                if (pt) PlaceReachObject(&pa->inter.reach, pt);  // 0x1CD308 (reach.cpp)
            }
            return CRef();
        });
    }
} s_initInteractMethods;
}  // namespace

namespace
{
// orig: 0x0010B598 -> 0x0018DF50 (EOPID 770, option 753 of class 0x35: +0x1D30, the hypnosis request; e.g. world 17's
// Contessa eye cone 65523: its s5 does (Sly 753 #t) for the player entering it; the ground / air / slide states then
// enter state 17)
struct INITHYPNOSIS
{
    INITHYPNOSIS()
    {
        // orig: 0x0010B510 -> 0x0018DE18 (EOPID 769, option 752 of class 0x35): Sly's cane reach toward an object
        // (interaction kind 6, held (+0x9C0 = +0x500 of the interaction: no return to the ground)), or nil: the reach
        // ended when it is the current one (vt slot 88 (0)). E.g. the Ep1 heist's harpoon trigger 124158 (block
        // 138372 module 26): Sly reaches for the harpoon's point 42839 while it flies by
        RegisterObjectMethod(0x10B510, [](LO* plo, const std::vector<CRef>& a) {
            if (SLY* p = PslyFromLo(plo))
            {
                LO* pt = PloArg(a, 0);
                if (pt)
                {
                    p->inter.f500 = 1;  // +0x9C0
                    StartInteract(p, 6, pt, JTL_Max);  // 0x1928F8
                }
                else if (p->n4C8 == 6)
                    NotifyActorJumpKind(p, 0);  // vt slot 88 (0)
            }
            return CRef(TAGK_Void);
        });
        RegisterObjectMethod(0x10B598, [](LO* plo, const std::vector<CRef>& a) {
            if (SLY* p = PslyFromLo(plo))
            {
                p->f1D30 = NArg(a, 0);
                if (std::getenv("SLY2N_HYPNOPRINT")) std::printf("hypno: 753 = %d t %.3f\n", p->f1D30, g_clock.t);
            }
            return CRef(TAGK_Void);
        });
    }
} s_inithypnosis;
}

void SetZoneLook(LO* pzone, LO* plo);  // cmworld.cpp
void SetZoneReturn1(LO* pzone, int ib, float g);  // cmworld.cpp
namespace
{
// EOPID 210 (option 339 of the camera zones, class 0xF): the look-at object set at run time
struct INITZONELOOK
{
    INITZONELOOK()
    {
        RegisterObjectSetter(210, [](LO* plo, const CRef& r) { SetZoneLook(plo, PloArg({r}, 0)); });
        RegisterObjectSetter(203, [](LO* plo, const CRef& r) { SetZoneReturn1(plo, 0x170, r.GAsFloat()); });
        RegisterObjectSetter(204, [](LO* plo, const CRef& r) { SetZoneReturn1(plo, 0x174, r.GAsFloat()); });
    }
} s_initzonelook;
}  // namespace
