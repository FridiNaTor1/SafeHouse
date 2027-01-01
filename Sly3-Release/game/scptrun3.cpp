// Sly 3's script executor (scptrun3.h). Ported from the Sly 3 asm (orig3 addresses on every function); the handlers'
// argument positions are those of the reader 0x225220 (scpt3.cpp SzArgs, the RAM offsets in the comments).

#include "scptrun3.h"
#include "director3.h"

#include <algorithm>
#include <bit>
#include <cstdio>
#include <cmath>
#include <cstdlib>
#include <set>

namespace
{
SCPTHOST3 s_hostDefault;
SCPTHOST3* s_phost = &s_hostDefault;

constexpr float c_tNever = 3.4028235e38f;  // 0x326430 / 0x326434 / 0x326C3C / 0x326830: FLT_MAX

// The retired runners stay allocated until the outermost call returns (the original keeps them alive with a
// reference taken by vt slot 1 / released by slot 2 around RunRun / the executor).
std::vector<std::unique_ptr<RUN3>> s_arunRetired;
int s_cdepth = 0;
struct DEPTH
{
    DEPTH() { ++s_cdepth; }
    ~DEPTH()
    {
        if (--s_cdepth == 0) s_arunRetired.clear();
    }
};

float F(int32_t n) { return std::bit_cast<float>(n); }
int32_t A(const SCPTCMD3& c, std::size_t i) { return i < c.an.size() ? c.an[i] : 0; }

// orig3: 0x0022B398 (0x52's line list before each line: with two or more lines, at the cursor's end (the loader starts
// it there) the list is shuffled (each slot swapped with 0x11E8F0(0, count - 1)) and a first line equal to the last
// one played goes to the end, the cursor to 0; else the list turns by one (the played line to the end), the cursor
// +1). Returns the line to play (the list's first).
// (PC: the swaps draw from their own stream, not the game's 0x11E8F0: the lines are picked at every dialog command
// with a list, and the game's draws taken there would move every later random choice)
int32_t IdDialogCycle(const SCPTCMD3& c)
{
    if (c.aidCycle.empty())
    {
        const int n = std::max(A(c, 0), 0);
        for (int i = 0; i < n; ++i) c.aidCycle.push_back(A(c, 1 + std::size_t(i)));
        c.icycle = n;
        if (c.aidCycle.empty()) return -1;
    }
    std::vector<int32_t>& a = c.aidCycle;
    const int n = int(a.size());
    if (n >= 2 && !std::getenv("SLY3_DIALOGFIRST"))   // (SLY3_DIALOGFIRST=1: the first line always, as before)
    {
        const int32_t idPrev = a[0];
        if (c.icycle == n)
        {
            static uint32_t s_seed = 0x22B398u;
            for (int i = 0; i < n; ++i)
            {
                s_seed = s_seed * 1664525u + 1013904223u;
                std::swap(a[std::size_t(i)], a[std::size_t((s_seed >> 8) % uint32_t(n))]);
            }
            if (a[0] == idPrev) std::swap(a[0], a[std::size_t(n - 1)]);
            c.icycle = 0;
        }
        else
        {
            std::rotate(a.begin(), a.begin() + 1, a.end());
            ++c.icycle;
        }
    }
    return a[0];
}

const SCPTCMD3* Pcmd(const SCPT3* ps, int i)
{
    return i >= 0 && i < int(ps->acmd.size()) ? &ps->acmd[std::size_t(i)] : nullptr;
}
int IChild(const SCPT3* ps, int i)
{
    const SCPTCMD3* p = Pcmd(ps, i);
    return p && p->ichild ? p->ichild : -1;
}
int ISib(const SCPT3* ps, int i)
{
    const SCPTCMD3* p = Pcmd(ps, i);
    return p && p->isib ? p->isib : -1;
}

// orig3: 0x226458 (the script's clock: real time when its flags +0x3C carry 0x200)
float TScpt(const SCPT3* ps) { return s_phost->T((ps->grf & 0x200) != 0); }

// orig3: 0x226828: the label command (0x20) with the key under icmd and its siblings (spawned blocks 0x00 skipped),
// depth first; aicmd gets the open commands down to it (the run's stack +0x118 / +0x11C)
int ILabel(const SCPT3* ps, int icmdRoot, int icmd, int key, std::vector<int>& aicmd)
{
    if (icmd == icmdRoot)
    {
        aicmd.assign(1, icmd);
        icmd = IChild(ps, icmd);
    }
    for (; icmd >= 0; icmd = ISib(ps, icmd))
    {
        const SCPTCMD3* pc = Pcmd(ps, icmd);
        if (!pc || pc->id == 0) continue;
        if (pc->id == 0x20 && A(*pc, 0) == key) return icmd;
        const int ichild = IChild(ps, icmd);
        if (ichild < 0) continue;
        aicmd.push_back(icmd);
        const int i = ILabel(ps, icmdRoot, ichild, key, aicmd);
        if (i >= 0) return i;
        aicmd.pop_back();
    }
    return -1;
}

// orig3: 0x226770 PloFind (kind 4 from the run's context; a proxy (cid 8) gives its current instance: the host's job)
void* PloFind(RUN3* p, int oid)
{
    if (oid == -1) return nullptr;
    void* plo = s_phost->PloFind(4, oid, p->ploContext);
    // (the AI code: 0x13B500(plo, 8) then 0x1FBEC0: a proxy names its current instance, or nothing; e.g. 0x62 on v_ext's
    // guard proxies 139045..139049)
    return plo && s_phost->FDerivedFrom(plo, 0x08) ? s_phost->PloProxyInstance(plo) : plo;
}
// orig3: 0x2267E8 (oid 0x20: the nearest of kind 0 (the camera's own?) instead)
void* PloFindCam(RUN3* p, int oid) { return oid == 0x20 ? s_phost->PloFind(0, oid, nullptr) : PloFind(p, oid); }

// orig3: 0x22A670 (a command's duration term for a camera key's move: only commands with the flag (+0 bit 8): 0x16 an
// ASEG's length, 0x19 an SM's time to its goal, 0x2F the wait's first value (its minimum), 0x3F 0.5 s, 0x40 its float,
// 0x52 the first line's length, 0x38 / 0x39 / 0x60 their float (+0xC); others 0)
float DtScptCmd3(RUN3* p, const SCPTCMD3& c)
{
    if (!c.fFlag) return 0.0f;
    switch (c.id)
    {
    case 0x16:
        if (void* plo = PloFind(p, A(c, 0))) return s_phost->DtAsegScpt(plo);
        return 0.0f;
    case 0x19:
        if (A(c, 2) == -1) return 0.0f;
        if (void* plo = PloFind(p, A(c, 0))) return s_phost->DtSmGoal(plo, A(c, 1), A(c, 2));
        return 0.0f;
    case 0x2F: return F(A(c, 0));
    case 0x3F: return 0.5f;   // (D_00344838)
    case 0x40: return F(A(c, 0));
    case 0x52: return A(c, 0) > 0 ? s_phost->DtDialogLine(A(c, 1)) : 0.0f;
    case 0x38: case 0x39: case 0x60: return F(A(c, 1));
    default: return 0.0f;
    }
}

// orig3: 0x22A500's +0x28 for the key icmd: its +0x50 (an[8]), else the sum of the terms of its siblings up to the
// next key (a 0x18 on the way sets the run's context, 0x226AE8, as it does when it runs)
float DtCameraKey3(RUN3* p, const SCPT3* ps, int icmd)
{
    const SCPTCMD3* pk = Pcmd(ps, icmd);
    if (!pk) return 0.0f;
    const float dt50 = F(A(*pk, 8));
    float dt = dt50;
    for (int i = ISib(ps, icmd); i >= 0; i = ISib(ps, i))
    {
        const SCPTCMD3* pc = Pcmd(ps, i);
        if (!pc || pc->id == 0x45) break;
        if (pc->id == 0x18)
        {
            void* plo = PloFind(p, A(*pc, 0));
            p->ploContext = plo ? plo : ps->plo;
        }
        if (dt50 == 0.0f) dt += DtScptCmd3(p, *pc);
    }
    return dt;
}

// orig3: 0x226B78 (the actor whose binocucom this run or a parent opened)
void* PloBinoc(RUN3* p)
{
    for (; p; p = p->prunParent)
        if (p->ploBinoc) return p->ploBinoc;
    return nullptr;
}

// orig3: 0x226348 PrunFind (the runner whose root command's oid is n, other than pSkip)
RUN3* PrunFind(SCPT3* ps, int n, RUN3* pSkip)
{
    for (auto& up : ps->arun)
        if (up.get() != pSkip && !up->fRetired && Pcmd(ps, up->icmdRoot)->oid == n) return up.get();
    return nullptr;
}

bool FHasAlarm(const SCPT3* ps, int n)  // orig3: 0x226270
{
    return std::find(ps->aalarm.begin(), ps->aalarm.end(), n) != ps->aalarm.end();
}
void EnsureAlarm(SCPT3* ps, int n)  // orig3: 0x2261A0
{
    if (!FHasAlarm(ps, n)) ps->aalarm.push_back(n);
}
void RemoveAlarm(SCPT3* ps, int n)  // orig3: 0x2261F0
{
    ps->aalarm.erase(std::remove(ps->aalarm.begin(), ps->aalarm.end(), n), ps->aalarm.end());
}

void Exec(RUN3* p);
void RunRun(RUN3* p);
void RetireRun(RUN3* p);
bool FCmdDone(RUN3* p, int icmd);
void SelectRunZone(RUN3* p, void* ploZone);
void PinRunPlayer(RUN3* p, void* ploTarget);

// orig3: 0x22B028 SetRunPending (the command whose done test FinishRunPending runs, and the actor it drives: the
// actor is told which run drives it, 0x156468)
void SetRunPending(RUN3* p, int icmd, void* ploActor)
{
    p->icmdPending = icmd;
    if (p->ploPending == ploActor) return;
    if (p->ploPending) s_phost->SetActorRun(p->ploPending, nullptr);
    // An actor command can detach its own script before SetRunPending returns.
    // DEPTH only keeps this runner alive until the outer call unwinds.
    if (ploActor && p->fRetired && !p->fDescend) return;
    p->ploPending = ploActor;
    if (ploActor) s_phost->SetActorRun(ploActor, p);
}

// orig3: 0x22B238 (the run holds the player's control lock, run +0x174)
void LockPlayer(RUN3* p, bool f)
{
    if (p->fLockPlayer == f) return;
    p->fLockPlayer = f;
    s_phost->LockPlayerControl(f);
}

// orig3: 0x22B290 (0x1F: the game paused for the run, run +0x3C on / +0x40 kind / +0x44 player)
void PauseRun(RUN3* p, bool fOn, int kind)
{
    if (!fOn)
    {
        if (!p->fPaused) return;
        s_phost->ResumeGame(p->iplayerPause, p->kindPause);
    }
    else
    {
        if (p->fPaused)
        {
            if (kind == p->kindPause) return;
            s_phost->ResumeGame(p->iplayerPause, p->kindPause);
        }
        p->iplayerPause = p->plo28 && s_phost->FDerivedFrom(p->plo28, 0x31) ? s_phost->IPlayerOfJob(p->plo28) : -1;
        s_phost->PauseGame(p->iplayerPause, kind);
    }
    p->kindPause = kind;
    p->fPaused = fOn;
}

// orig3: 0x2263B0 (the clock factor 6; a script runs on real time while it is 0)
void SetScptClockFactor(SCPT3* ps, float g)
{
    s_phost->SetClockFactor(g);
    if (g == 0.0f) ps->grf |= 0x200;
    else ps->grf &= ~0x200u;
}

// orig3: 0x22AEC8 GetRunAim (where an object is, for the run's actor (+0x28, else the pending +0x4C), and its heading:
// a curve (cid 0x09): its point nearest the actor; another object: its translation and its first row's angle; none:
// the actor itself (plus its aim offset for cid 0x32 actors, then its heading +0x1BC))
void GetRunAim(RUN3* p, void* plo, float pos[3], float* pang)
{
    void* pa = p->plo28 ? p->plo28 : p->ploPending;
    float mat[9], t[3], ang = 0;
    if (plo)
    {
        if (s_phost->FDerivedFrom(plo, 0x09))
        {
            float dir[3];
            s_phost->GetLoXf(pa, mat, t);
            s_phost->NearestOnCurve(plo, t, pos, dir, nullptr);
            ang = std::atan2(dir[1], dir[0]);  // 0x1205C8
        }
        else
        {
            // (the original takes the target's vt slot 36 matrix for every run; natively only for a run that is not an
            // actor's (cid 0x33): the actors' placements keep s3-player's +0x48 record (their step heading's frame) until
            // they are checked against the reference)
            if (pa && s_phost->FDerivedFrom(pa, 0x33)) s_phost->GetLoXf(plo, mat, pos);
            else s_phost->GetLoAimXf(plo, mat, pos);
            ang = std::atan2(mat[1], mat[0]);
        }
    }
    else
    {
        s_phost->GetLoXf(pa, mat, pos);
        if (pa && s_phost->FDerivedFrom(pa, 0x32))
        {
            float d[3];
            s_phost->ActorAimOffset(pa, d);
            for (int i = 0; i < 3; ++i) pos[i] += d[i];
            ang = s_phost->ActorHeading(pa);
        }
        else
            ang = std::atan2(mat[1], mat[0]);
    }
    if (pang) *pang = ang;
}


// orig3: 0x22BF40 PrunNew
RUN3* PrunNew(SCPT3* ps, int icmdRoot, RUN3* pParent)
{
    auto up = std::make_unique<RUN3>();
    RUN3* p = up.get();
    p->pscpt = ps;
    p->prunParent = pParent;
    p->ploContext = pParent ? pParent->ploContext : ps->plo;
    const SCPTCMD3* pc = Pcmd(ps, icmdRoot);
    if (pc && pc->oid != -1) p->plo20 = s_phost->PloFind(5, pc->oid, nullptr);
    p->icmdRoot = icmdRoot;
    p->tWake = c_tNever;
    ps->arun.insert(ps->arun.begin(), std::move(up));  // PrependDlEntry
    return p;
}

// orig3: 0x22BB50
bool FRunRetired(const RUN3* p) { return p->fRetired; }

bool FWaitingOnScript(const RUN3* p)
{
    return p->pscptWait && p->pscptWait->fRunning && p->pscptWait->cStops == p->cStopsWait;
}

// orig3: 0x22B930 RetireRun: the root's finally block (its U16 argument: an 0x02 block executed at once, without
// waits), then the run's state released (0x22B678.. effects, binocucom 0x22B7F0, the pending command, sound +0x114,
// EndRunCamera 0x22BEE8) and the run freed.
void RetireRun(RUN3* p)
{
    if (!p || p->fRetired) return;
    DEPTH depth;
    SCPT3* ps = p->pscpt;
    const SCPTCMD3* pc = Pcmd(ps, p->icmdCur);
    void* ploJobActor = pc && (pc->id == 0x33 || pc->id == 0x34) ? p->ploJobActor : nullptr;
    auto it = std::find_if(ps->arun.begin(), ps->arun.end(), [p](const auto& up) { return up.get() == p; });
    if (it == ps->arun.end()) return;
    s_arunRetired.push_back(std::move(*it));
    ps->arun.erase(it);
    p->fRetired = true;
    const int icmdFinally = A(*Pcmd(ps, p->icmdRoot), 0) & 0x7FF;
    if (icmdFinally && Pcmd(ps, icmdFinally))
    {
        p->fDescend = true;
        p->aicmdStack.clear();
        p->icmdCur = icmdFinally;
        while (p->icmdCur >= 0) Exec(p);
        p->fDescend = false;
    }
    // A spawned block can outlive its parent. PloBinoc follows this link on later ticks.
    for (const auto& child : ps->arun)
        if (child->prunParent == p) child->prunParent = nullptr;
    p->prunParent = nullptr;  // 0x2BF050(run +0x18, 0)
    if (p->pasega)            // 0x22B678
    {
        s_phost->RetractAsega(p->pasega);
        s_phost->ReleaseAsega(p->pasega);
        p->pasega = nullptr;
    }
    if (p->ploAnim)
    {
        s_phost->EndActorScriptAnim(p->ploAnim);
        p->ploAnim = nullptr;
    }
    if (FWaitingOnScript(p)) StopScpt3(p->pscptWait);  // 0x22B6E0
    p->pscptWait = nullptr;
    // (0x22B718: run +0x60, set by no command m_ext's scripts use)
    if (p->ploScreen)  // 0x22B770
    {
        s_phost->HideScreenObj(p->ploScreen);
        p->ploScreen = nullptr;
    }
    if (p->fChoice)  // 0x22B7B8: the choice menu (+0x16C, 0x6C / 0x73) hidden
    {
        s_phost->HideChoices();
        p->fChoice = false;
    }
    // 0x22B828: the held run effects (0x55 / 0x56) released
    for (const RUN3::HOLD& h : p->ahold) s_phost->HoldActorEffects(h.plo, false, h.f != 0, h.grf);
    p->ahold.clear();
    if (p->ploBinoc)  // 0x22B7F0
    {
        s_phost->CloseBinoc(p->ploBinoc);
        p->ploBinoc = nullptr;
    }
    // Retail cancels an unfinished 0x33 or 0x34 actor job when its script run retires (0x22B890).
    if (ploJobActor) s_phost->ClearActorJobs(ploJobActor);
    SetRunPending(p, -1, nullptr);
    SelectRunZone(p, nullptr);  // 0x22B090 (0x24's zone)
    LockPlayer(p, false);
    PinRunPlayer(p, nullptr);   // 0x22B150 (0x25's pin)
    PauseRun(p, false, 0);
    if (p->psnd)
    {
        s_phost->StopSound(p->psnd);
        p->psnd = nullptr;
    }
    s_phost->ReleaseSmGoal(*p);
    s_phost->EndRunCamera(*p);  // 0x22BEE8
}

// orig3: 0x226578 (waiting for the run's wake time +0x88)
bool FRunWaiting(RUN3* p) { return p->tWake != c_tNever && TScpt(p->pscpt) < p->tWake; }

// orig3: 0x226950 (a condition: kind, param)
bool FConditionCore(RUN3* p, int kind, int param);
bool FCondition(RUN3* p, int kind, int param)
{
    const bool f = FConditionCore(p, kind, param);
    if (static const bool s_fPrint = std::getenv("SLY3_CONDPRINT") != nullptr; s_fPrint)
        std::printf("scpt3: condition 0x%X %d -> %d\n", kind, param, int(f));
    return f;
}
bool FConditionCore(RUN3* p, int kind, int param)
{
    switch (kind)
    {
    case 0x75E: return true;
    case 0x75F: return false;
    case 0x760: case 0x761: case 0x762:
        return s_phost->FObjectCondition(kind, s_phost->PloFind(5, param, nullptr));
    case 0x763: return FHasAlarm(p->pscpt, param);
    case 0x764: return !FHasAlarm(p->pscpt, param);
    case 0x765: return param == 0x768;  // 0x25E7A8() (returns 0) indexes {0x768, 0x769, 0x76A, 0x76B, 0x76C}
    case 0x766: return !s_phost->FDialogPlaying(-1);
    case 0x767: return s_phost->FDialogPlaying(-1);
    default: return s_phost->FScriptCondition(p->pscpt, kind, param);
    }
}

// orig3: 0x226BE0 (before a command: its target +0x28)
void PrepareCmd(RUN3* p, const SCPTCMD3& c)
{
    LockPlayer(p, false);
    p->plo28 = c.id == 0 ? nullptr
             : c.oid != -1 ? PloFind(p, c.oid) : p->plo24 ? p->plo24 : p->plo20 ? p->plo20 : p->pscpt->ploStarter;
    // the commands that drive Sly (cid 0x34; the table 0x326480): the script's mode SCPT +0xA8 says how
    if (p->fNoControl || !p->plo28 || !s_phost->FDerivedFrom(p->plo28, 0x34)) return;
    switch (c.id)
    {
    case 0x16: case 0x26: case 0x27: case 0x28: case 0x2A: case 0x2B: case 0x2C: case 0x2D: case 0x2E: case 0x30:
    case 0x33: case 0x34: case 0x35: case 0x36: case 0x37: case 0x5C: case 0x5D: case 0x5E: case 0x64: case 0x65:
    case 0x66: case 0x67: case 0x6B: case 0x6C: case 0x6D: case 0x6E: case 0x73: case 0x74:
        if (p->pscpt->mode == 0) s_phost->ResetActorControl(p->plo28);
        else if (p->pscpt->mode == 2) LockPlayer(p, true);
        break;
    default: break;
    }
}

// orig3 0x229438 case 23 (SCPT 0x17 with the wait flag): on unless SLY3_SCPT17WAIT=0 (see the done test)
bool FScpt17Wait3()
{
    static const bool s_f = [] { const char* sz = std::getenv("SLY3_SCPT17WAIT"); return !sz || sz[0] != '0'; }();
    return s_f;
}

// Advance to the next command (the executor's walk, 0x226D00 up to its dispatch): returns false when the run ends.
bool FAdvance(RUN3* p)
{
    SCPT3* ps = p->pscpt;
    const SCPTCMD3* pcur = Pcmd(ps, p->icmdCur);
    if (p->icmdCur == p->icmdRoot || (p->fDescend && pcur && pcur->id == 2))
    {
        const int ichild = IChild(ps, p->icmdCur);
        if (ichild < 0)
        {
            p->icmdCur = -1;
            return false;
        }
        p->aicmdStack.push_back(p->icmdCur);
        p->icmdCur = ichild;
        return true;
    }
    int inext = ISib(ps, p->icmdCur);
    while (inext < 0)
    {
        // pop (the kind table 0x326620)
        int ipop = -1;
        if (!p->aicmdStack.empty())
        {
            ipop = p->aicmdStack.back();
            p->aicmdStack.pop_back();
        }
        p->icmdCur = ipop;
        const SCPTCMD3* pp = Pcmd(ps, ipop);
        if (!pp) return false;
        switch (pp->id)
        {
        case 0x00: case 0x02: p->icmdCur = -1; return false;  // the run's block / the finally block ends
        case 0x04: return true;                               // a while: tested again
        case 0x07: case 0x08: case 0x09:                      // an if's branch: its if too
            if (!p->aicmdStack.empty())
            {
                p->icmdCur = p->aicmdStack.back();
                p->aicmdStack.pop_back();
            }
            else
                p->icmdCur = -1;
            break;
        default: break;
        }
        inext = ISib(ps, p->icmdCur);
    }
    p->icmdCur = inext;
    return true;
}

void Wait(RUN3* p) { p->tStart = TScpt(p->pscpt); }

// orig3: 0x22B090 (the run's zone +0x74: the old one's camera forcing off (0x273ED0(z, 0, 0, 1)) and, when the run added
// it (+0x78), removed again (vt slot 9); the new one added when it is not in the world (slot 8), forced on (0x273E48))
void SelectRunZone(RUN3* p, void* ploZone)
{
    if (p->ploZone)
    {
        s_phost->SetZoneForcedRun(p->ploZone, false);
        if (p->fZoneAdded) s_phost->AddRemoveLo(p->ploZone, false);
        p->ploZone = nullptr;
    }
    if (!ploZone) return;
    p->ploZone = ploZone;
    p->fZoneAdded = !s_phost->FLoInWorld(ploZone);
    if (p->fZoneAdded) s_phost->AddRemoveLo(ploZone, true);
    s_phost->SetZoneForcedRun(ploZone, true);
}

// orig3: 0x22B150 (the run's pin +0x7C: the run's actor (+0x28, a cid 0x33 player) released from the old one
// (0x153EA0(actor, 0)), its camera target records set to the new target's place (GetRunAim) plus its height, their
// motion cleared, 0x153EA0(actor, 1))
void PinRunPlayer(RUN3* p, void* ploTarget)
{
    void* pa = p->plo28 && s_phost->FDerivedFrom(p->plo28, 0x33) ? p->plo28 : nullptr;
    if (p->ploPin)
    {
        if (pa) s_phost->ReleaseActorCmTarget(pa);
        p->ploPin = nullptr;
    }
    if (!ploTarget) return;
    if (pa)
    {
        float pos[3] = {0, 0, 0};
        GetRunAim(p, ploTarget, pos, nullptr);
        s_phost->PinActorCmTarget(pa, pos);
    }
    p->ploPin = ploTarget;
}

// orig3: 0x22A430 (0x1D: the clock factor a + u (b + u c), u = t / duration clamped to [0, 1] (1 with no duration),
// clamped to [min, max]; arguments a b c (+0x00..), min max (+0x10 / +0x14), duration (+0x18))
void TimeRamp(RUN3* p, const SCPTCMD3& c, float t)
{
    const float dur = F(A(c, 5));
    float u = 1.0f;
    if (dur != 0.0f) u = std::clamp(t / dur, 0.0f, 1.0f);
    float g = F(A(c, 0)) + u * (F(A(c, 1)) + u * F(A(c, 2)));
    if (g < F(A(c, 3))) g = F(A(c, 3));
    else if (F(A(c, 4)) < g) g = F(A(c, 4));
    if (static const bool s_f = std::getenv("SLY3_CLOCKPRINT") != nullptr; s_f) std::printf("scpt3: clock ramp %d: %.3f (t %.3f)\n", p->pscpt->oid, g, t);
    SetScptClockFactor(p->pscpt, g);
}  // orig3: 0x2293DC (the waits; the done test does the work)

// orig3: 0x226D00 the executor: the next command, executed; the run's time stamp (+0x38) is taken after every
// command (0x226D00's end), which the done tests measure from (0x1D's clock curve, 0x2F, 0x3F)
void ExecCmd(RUN3* p);
void Exec(RUN3* p)
{
    ExecCmd(p);
    Wait(p);
}
void ExecCmd(RUN3* p)
{
    DEPTH depth;
    SCPT3* ps = p->pscpt;
    if (!FAdvance(p)) return;
    for (int guard = 0; guard < 100000; ++guard)
    {
        const int icmd = p->icmdCur;
        const SCPTCMD3& c = *Pcmd(ps, icmd);
        PrepareCmd(p, c);
        s_phost->Executed(*p, icmd);
        if (c.id > 0x03) p->f17Last = c.id == 0x17 && c.fFlag;   // (0x00..0x03: blocks and their ends)
        if (p->f17Last) p->icmd17 = icmd;
        if (static const bool s_f = std::getenv("SLY3_SCPTTRACE") != nullptr; s_f)
            std::printf("scpt3: t %.3f exec oid %d [%d] %02X %s\n", TScpt(ps), ps->oid, icmd, c.id, SzScptCmd3(c.id));
        switch (c.id)
        {
        case 0x00:  // spawn: a runner on this block (its oid names it for 0x0B / 0x0C / 0x0D)
            RunRun(PrunNew(ps, icmd, p));
            return;
        case 0x04:  // while (kind, param): the body while the condition holds
            if (FCondition(p, A(c, 0), A(c, 1)))
                if (const int ichild = IChild(ps, icmd); ichild >= 0)
                {
                    p->aicmdStack.push_back(icmd);
                    p->icmdCur = ichild;
                    continue;
                }
            Wait(p);
            return;
        case 0x06:  // if: the first case 0x07 / 0x08 whose condition holds, or an else 0x09
        {
            int ibranch = IChild(ps, icmd);
            while (ibranch >= 0)
            {
                const SCPTCMD3& b = *Pcmd(ps, ibranch);
                if ((b.id != 7 && b.id != 8) || FCondition(p, A(b, 0), A(b, 1))) break;
                ibranch = ISib(ps, ibranch);
            }
            const int ichild = IChild(ps, ibranch);
            if (ibranch < 0 || ichild < 0)
            {
                Wait(p);
                return;
            }
            p->aicmdStack.push_back(icmd);
            p->aicmdStack.push_back(ibranch);
            p->icmdCur = ichild;
            continue;
        }
        case 0x0B:  // retire: n 0x3B the runs with a parent, -1 this run, else the runner named n
        {
            const int n = A(c, 0);
            if (n == 0x3B)
            {
                std::vector<RUN3*> a;
                for (auto& up : ps->arun)
                    if (up->icmdRoot != 0) a.push_back(up.get());  // spawned, even after its parent ended
                for (RUN3* q : a) RetireRun(q);
            }
            else
                RetireRun(n == -1 ? p : PrunFind(ps, n, nullptr));
            return;
        }
        case 0x0F: case 0x10:  // alarm n of this script (oid -1) or of the script oid: 0x0F set, 0x10 clear
        {
            SCPT3* pt = A(c, 1) == -1 ? ps : nullptr;
            if (!pt)
                if (void* plo = PloFind(p, A(c, 1)); plo && s_phost->FDerivedFrom(plo, 0x87)) pt = s_phost->PscptFromLo(plo);
            if (pt) (c.id == 0x0F ? EnsureAlarm : RemoveAlarm)(pt, A(c, 0));
            return;
        }
        case 0x11: case 0x17:  // stop / start the script oid
        {
            const int oidScpt = A(c, 0);
            // Stop's -1 names the current script (USA 0x227170, PAL 0x2277D8).
            SCPT3* pt = c.id == 0x11 && oidScpt == -1 ? ps : s_phost->PscptFromLo(PloFind(p, oidScpt));
            if (pt)
            {
                if (c.id == 0x11) StopScpt3(pt);
                else
                {
                    const auto stops = pt->cStops;  // start/stop listeners can run synchronously
                    StartScpt3(pt, p->plo28);
                    if (c.fFlag)
                    {
                        p->pscptWait = pt;
                        p->cStopsWait = stops;
                    }
                }
            }
            return;
        }
        case 0x14: p->plo24 = PloFind(p, c.oid); return;  // "with": the default target
        case 0x15: s_phost->ScriptEvent(ps, A(c, 0)); return;
        case 0x1E: s_phost->ApplyCheckpointTasks(A(c, 0), A(c, 1), p->ploContext); return;
        case 0x23: s_phost->CutCm(); return;
        case 0x2F:  // wait a random time in [min, max]; with an object, the run's actor turns to it meanwhile
            p->gWait = s_phost->GRandInRange(F(A(c, 0)), F(A(c, 1)));
            Wait(p);
            // (orig3 0x226D00 case 47: with an object (oid) and a cid 0x33 actor, the command is pending on the actor
            // (0x22B028), whose drive 0x22A7F8 case 47 turns it to the object's heading every frame (FRunFaceHeading3).
            // m_ext's beast intro SCPT 4318 [30] / [34]: Bentley turns to 15463 / 15464 after his walks and faces the
            // camera in the bomb shot; natively he kept his walk's heading (87 degrees off). SLY3_SCPT2FFACE=0: as before)
            if (static const bool s_fOff = [] { const char* sz = std::getenv("SLY3_SCPT2FFACE"); return sz && sz[0] == '0'; }(); !s_fOff)
                if (PloFind(p, A(c, 2)) && p->plo28 && s_phost->FDerivedFrom(p->plo28, 0x33)) SetRunPending(p, icmd, p->plo28);
            return;
        case 0x46:  // OpenBinoc
        {
            BINOCOPEN3 b;
            b.oidActor = A(c, 0);
            b.oidSpeaker = A(c, 1);
            for (int i = 0; i < 3; ++i) b.posEye[i] = F(A(c, 2 + std::size_t(i)));
            for (int i = 0; i < 3; ++i) b.posLook[i] = F(A(c, 5 + std::size_t(i)));
            b.g30 = F(A(c, 8));
            b.oid60 = A(c, 9);
            b.oid64 = A(c, 10);
            b.oid68 = A(c, 11);
            void* ploSpeaker = PloFind(p, b.oidSpeaker);  // (its class 0x32 is tested, the result unused)
            void* plo68 = s_phost->PloFind(0x405, b.oid68, nullptr);
            void* plo60 = PloFind(p, b.oid60);
            void* plo64 = PloFind(p, b.oid64);
            void* ploActor = PloFind(p, b.oidActor);
            if (ploActor && s_phost->FDerivedFrom(ploActor, 0x33) && s_phost->FBinocCanOpen(ploActor) && !p->ploBinoc)
            {
                p->ploBinoc = ploActor;
                s_phost->OpenBinoc(ploActor, b, ploSpeaker, plo60, plo64, plo68);
            }
            return;
        }
        case 0x47:  // close the binocucom this run opened (0x22B7F0)
            if (p->ploBinoc)
            {
                s_phost->CloseBinoc(p->ploBinoc);
                p->ploBinoc = nullptr;
            }
            return;
        case 0x48: case 0x49:  // the binocucom camera's focus (0x16ADC0 / 0x16AE00)
            if (void* pa = PloBinoc(p)) s_phost->CmFocus(pa, c.id, PloFind(p, A(c, 0)));
            return;
        case 0x4A:  // its targets (pos, dir, g)
            if (void* pa = PloBinoc(p))
            {
                const float pos[3] = {F(A(c, 0)), F(A(c, 1)), F(A(c, 2))};
                const float dir[3] = {F(A(c, 3)), F(A(c, 4)), F(A(c, 5))};
                s_phost->CmTargets(pa, pos, dir, F(A(c, 6)));
            }
            return;
        case 0x4B:
            if (void* pa = PloBinoc(p)) s_phost->CmZoom(pa, F(A(c, 0)));
            return;
        case 0x4C:
            if (void* pa = PloBinoc(p)) s_phost->CmSnap(pa);
            return;
        case 0x4D:  // who is on the binocucom's screen (0x1BE370)
        {
            void* plo = PloFind(p, A(c, 0));
            void* pa = PloBinoc(p);
            if (plo && s_phost->FDerivedFrom(plo, 0x32) && pa) s_phost->SetBinocSpeaker(pa, plo);
            return;
        }
        case 0x50: s_phost->ShowTitle(); Wait(p); return;
        case 0x52:  // a dialog line: PsndStartDialog + the sound's source, falloff, volume (0x22873C)
        {
            DIALOGSTART3 d;
            const int n = std::max(A(c, 0), 0);
            for (int i = 0; i < n; ++i) d.aid.push_back(A(c, 1 + std::size_t(i)));
            d.fQuiet = A(c, 1 + std::size_t(n));
            d.oidSource = A(c, 2 + std::size_t(n));
            d.sFalloffStart = float(A(c, 3 + std::size_t(n)));
            d.sFalloffEnd = float(A(c, 4 + std::size_t(n)));
            d.gVolume = F(A(c, 5 + std::size_t(n)));
            d.ploSpeaker = c.oid != -1 ? p->plo28 : nullptr;
            // 0x22B398(run, the blob): the list turned / reshuffled, then its first line plays
            if (!d.aid.empty()) d.aid.assign(1, IdDialogCycle(c));
            if (!d.aid.empty()) s_phost->StartDialog(d, PloFind(p, d.oidSource));
            p->icmdDialog = icmd;
            return;
        }
        case 0x53:  // stop the dialog if one of the lines plays (or any, with no list)
        {
            const int n = std::max(A(c, 0), 0);
            bool fStop = n == 0;
            for (int i = 0; i < n && !fStop; ++i) fStop = s_phost->FDialogPlaying(A(c, 1 + std::size_t(i)));
            if (fStop) s_phost->StopDialog();
            return;
        }
        case 0x54: s_phost->ResetDialogSubtitle(); return;
        case 0x59: s_phost->PushMusic(A(c, 0)); return;
        case 0x5A: s_phost->PopMusic(A(c, 0)); return;
        case 0x6E:  // close the target actor's binocucom (cid 0x33)
            if (p->plo28 && s_phost->FDerivedFrom(p->plo28, 0x33)) s_phost->CloseBinoc(p->plo28);
            return;
        case 0x12:  // activate an object by its class (0x2271C8)
        {
            void* plo = PloFind(p, A(c, 0));
            if (!plo) return;
            static const int s_acid[] = {0x5D, 0x15, 0x27, 0x28, 0x18, 0x8A, 0x4D, 0x71, 0x21, 0x47, 0x50};
            int cid = 0;
            for (int k : s_acid)
                if (s_phost->FDerivedFrom(plo, k))
                {
                    cid = k;
                    break;
                }
            if (std::getenv("SLY3_SCPTTRACE")) std::printf("scpt3: 0x12 oid %d cid 0x%X actor %p\n", A(c, 0), cid, p->plo28);
            // (0x21 / 0x47 / 0x50 act on the run's actor: nothing without one of cid 0x33)
            if ((cid == 0x21 || cid == 0x47 || cid == 0x50) && !(p->plo28 && s_phost->FDerivedFrom(p->plo28, 0x33))) return;
            s_phost->ActivateLo(cid, plo, p->plo28);
            return;
        }
        case 0x13:  // a job command (0x1F4B00(GAME, n, job))
            if (void* plo = PloFind(p, A(c, 0)); plo && s_phost->FDerivedFrom(plo, 0x31)) s_phost->JobCommand(plo, A(c, 1));
            return;
        case 0x16:  // an animation: on an actor (PlayActorScriptAnim, n 5) or an ASEG applied to an object
        {
            void* pa = PloFind(p, A(c, 1));
            if (pa && s_phost->FDerivedFrom(pa, 0x33))
            {
                s_phost->PlayActorScriptAnim(pa, A(c, 0), A(c, 2) | 1, 5);
                if (c.fFlag) p->ploAnim = pa;
                return;
            }
            void* plo = pa && s_phost->FDerivedFrom(pa, 0x2F) ? pa : nullptr;
            void* paseg = PloFind(p, A(c, 0));
            if (!paseg || !s_phost->FDerivedFrom(paseg, 0x82)) return;
            void* pasega = s_phost->ApplyAseg(paseg, plo, A(c, 2));
            if (c.fFlag && pasega)
            {
                s_phost->AddRefAsega(pasega);  // (retained: vt slot 1)
                p->pasega = pasega;
            }
            return;
        }
        case 0x1A: case 0x1B:  // a screen object (cid 0x9E): shown with n / hidden
        {
            void* plo = s_phost->PloFind(0x405, A(c, 0), nullptr);
            if (!plo || !s_phost->FDerivedFrom(plo, 0x9E)) return;
            if (c.id == 0x1A)
            {
                s_phost->ShowScreenObj(plo, A(c, 1));
                if (c.fFlag) p->ploScreen = plo;
            }
            else
                s_phost->HideScreenObj(plo);
            return;
        }
        case 0x1D: TimeRamp(p, c, 0.0f); return;  // the clock factor's curve, at t 0 (0x22A430)
        case 0x1F: PauseRun(p, A(c, 0) != 0, A(c, 1)); return;
        case 0x22:  // place the target on an object (its position and heading), or start an interact (cid 0x19)
        {
            // (PC: a copy's part: Ep5's boarding SCPT 56582 [14] puts Sly on 45073, a part of each copy of the pirate ship
            // 44989; the oid's first object is the template's, out of the world at the origin: the in-world copy's)
            void* plo = s_phost->PloInWorldCopy(PloFind(p, A(c, 0)), p->plo28);
            void* pa = nullptr;
            if (p->plo28 && s_phost->FDerivedFrom(p->plo28, 0x33))
            {
                pa = p->plo28;
                if (s_phost->FStoredFlagIsClear(pa)) s_phost->CloseBinocNow(pa);
            }
            if (plo && s_phost->FDerivedFrom(plo, 0x27))
            {
                s_phost->Activate27(plo);
                return;
            }
            if (!p->plo28) return;
            if (plo && s_phost->FDerivedFrom(plo, 0x19))
            {
                if (!pa) return;
                s_phost->StartInteract(pa, plo);
                SetRunPending(p, -1, nullptr);
                return;
            }
            float pos[3], ang = 0;
            GetRunAim(p, plo, pos, &ang);
            if (A(c, 2)) s_phost->DropOnGround(pos);
            // MatRotateAxis(Z (0x317550), ang): the rows of a rotation about z
            const float cs = std::cos(ang), sn = std::sin(ang);
            const float mat[9] = {cs, sn, 0, -sn, cs, 0, 0, 0, 1};
            s_phost->PlaceLo(p->plo28, mat, pos);
            if (!pa) return;
            if (A(c, 1) == 0) s_phost->ResetActorAfterPlace(pa);
            SetRunPending(p, -1, nullptr);
            return;
        }
        case 0x26:  // along the actor's path, to the point nearest an object
        {
            void* pa = p->plo28;
            if (!pa || !s_phost->FDerivedFrom(pa, 0x33) || !s_phost->FActorOnPath(pa)) return;
            float pos[3], posN[3], dir[3];
            GetRunAim(p, PloFind(p, A(c, 0)), pos, nullptr);
            s_phost->NearestOnCurve(s_phost->PcrvActorPath(pa), pos, posN, dir, &p->uCrv84);
            SetRunPending(p, icmd, pa);
            return;
        }
        case 0x28:
        {
            void* pa = p->plo28;
            if (!pa || !s_phost->FDerivedFrom(pa, 0x33) || A(c, 1) == -1) return;
            void* plo1 = s_phost->PloFind(1, A(c, 1), pa);
            if (!plo1) return;
            void* plo = PloFind(p, A(c, 0));
            if (!plo && A(c, 0) != -1) return;
            s_phost->Start28(pa, plo1, plo);
            return;
        }
        case 0x30:  // walk toward an object with an animation, until within a radius (the done test)
        {
            void* pa = p->plo28;
            if (!pa || !s_phost->FDerivedFrom(pa, 0x33)) return;
            if (A(c, 3) != -1) s_phost->PlayActorScriptAnim(pa, A(c, 3), 9, 6);
            if (c.fFlag) p->ploAnim = pa;
            if (void* plo = PloFind(p, A(c, 0)))
            {
                for (int cid : {0x20, 0x0B, 0x24, 0x64, 0x0A, 0x26})
                    if (s_phost->FDerivedFrom(plo, cid))
                    {
                        s_phost->ResetActorInteract(pa);
                        break;
                    }
                if (void* pcrv = s_phost->PcrvActorInteract(pa))
                {
                    float pos[3], posN[3], dir[3];
                    GetRunAim(p, plo, pos, nullptr);
                    s_phost->NearestOnCurve(pcrv, pos, posN, dir, &p->uCrv80);
                }
            }
            s_phost->ResetActorWatch(pa);   // 0x1573A0(actor +0x10A0)
            SetRunPending(p, icmd, pa);
            return;
        }
        case 0x36:  // the actor moves to an object (its nav helper's goal, or its aim) or, with none, where it is
        {
            void* pa = p->plo28;
            if (!pa || !s_phost->FDerivedFrom(pa, 0x33)) return;
            void* plo = PloFind(p, A(c, 0));
            float pos[3] = {0, 0, 0};
            void* pnav = nullptr;
            if (!plo)
            {
                float mat[9], d[3];
                s_phost->GetLoXf(pa, mat, pos);
                s_phost->ActorAimOffset(pa, d);
                for (int i = 0; i < 3; ++i) pos[i] += d[i];
            }
            else if ((pnav = s_phost->PnavOf(plo)))
            {
                if (s_phost->FActorMovingTo(pa, plo)) return;
                s_phost->NavGoal(pnav, pa, pos);
            }
            else
            {
                GetRunAim(p, plo, pos, nullptr);
                if (A(c, 3)) s_phost->DropOnGround(pos);
            }
            s_phost->ActorMoveTo(pa, plo, pnav, pos, A(c, 1), A(c, 2));
            SetRunPending(p, icmd, pa);
            return;
        }
        case 0x38: case 0x39:  // an object added / removed (faded in / out: the done test)
        {
            void* plo = s_phost->AddRemoveByOid(c.id == 0x38, A(c, 0), F(A(c, 1)), p->ploContext, ps);
            if (plo && c.fFlag && s_phost->FDerivedFrom(plo, 0x2F)) p->ploAddRemove = plo;
            return;
        }
        case 0x3F: s_phost->JoltCm(A(c, 0)); Wait(p); return;
        case 0x68:  // orig3 0x228C80: an exit (class 0x18) fired, its point first when given (the police HQ's door)
        {
            void* plo = PloFind(p, A(c, 0));
            if (plo && s_phost->FDerivedFrom(plo, 0x18)) s_phost->TriggerExit(plo, A(c, 1));
            return;
        }
        case 0x41: s_phost->Cmd41(A(c, 0), A(c, 1), F(A(c, 2)), p->ploContext, ps); return;
        case 0x43:
            p->psnd = s_phost->PlayAsegaSound(A(c, 0), A(c, 1), A(c, 2), A(c, 3), F(A(c, 4)), F(A(c, 5)), F(A(c, 6)),
                                              p->ploContext, ps);
            p->idSnd = A(c, 0);
            return;
        case 0x44:  // orig3 0x25DCA8: the run's sound stopped (0x244CA8(snd, 0)) and released, when it is the id's (-1 any)
            if (p->psnd && (A(c, 0) == -1 || A(c, 0) == p->idSnd))
            {
                s_phost->StopSound(p->psnd);
                p->psnd = nullptr;
                p->idSnd = -1;
            }
            return;
        case 0x21:  // orig3 0x22BF08: a goto: the label (0x20) with the key, searched from the run's root (0x226828)
        {
            std::vector<int> aicmd;
            const int ilabel = ILabel(ps, p->icmdRoot, p->icmdRoot, A(c, 0), aicmd);
            if (ilabel >= 0)
            {
                p->aicmdStack = aicmd;
                p->icmdCur = ilabel;
            }
            return;
        }
        case 0x3A: case 0x3B: case 0x3C: case 0x3D:
        {
            // orig3 0x25D810 / 0x25D8A8: the object (oid, -1: the run's context when it is an ALO), an ALO: 0x3A / 0x3B
            // its mesh groups with the tag shown / hidden, 0x3C / 0x3D its collision entries on / off
            void* plo = A(c, 0) == -1 ? (p->ploContext && s_phost->FDerivedFrom(p->ploContext, 0x2F) ? p->ploContext : nullptr)
                                      : PloFind(p, A(c, 0));
            if (!plo || !s_phost->FDerivedFrom(plo, 0x2F)) return;
            if (c.id < 0x3C) s_phost->ShowAloGlobs3(plo, A(c, 1), c.id == 0x3A);
            else s_phost->SetAloSoes3(plo, A(c, 1), c.id == 0x3C);
            return;
        }
        case 0x40: s_phost->Rumble(0, A(c, 1), F(A(c, 0))); return;  // orig3 0x1A9058(players, kind (S8), duration (F32))
        case 0x76:  // orig3: an ALO's constraints (lin / ang, -1: unchanged); +0x1B8 of a cid 0x32 from the 4th byte, the
                    // flags 1 / 2 SO +0x180 and 4 / 8 cid 0x32 +0x2C4, stored as the field options do (LO::SetField)); 0x10 velocities 0
        {
            void* plo = PloFind(p, A(c, 0));
            if (!plo || !s_phost->FDerivedFrom(plo, 0x2F)) return;
            s_phost->SetAloCnstr3(plo, A(c, 1), A(c, 2), (A(c, 4) & 0x10) != 0);
            // the fields, stored where the options keep them (EOPIDs 260 PO +0x1B8 an object (kind 0x106C), 262 PO
            // +0x2C4 a bool (Sly 2's EOPID 231 PO +0x298), 950 SO +0x180 a bool (new))
            const bool fSo = s_phost->FDerivedFrom(plo, 0x31), fPo = s_phost->FDerivedFrom(plo, 0x32);
            if (A(c, 3) != -1 && fPo) s_phost->SetLoField3(plo, 0x1B8, A(c, 3));
            if ((A(c, 4) & 3) && fSo) s_phost->SetLoField3(plo, 0x180, (A(c, 4) & 1) ? 1 : 0);
            if ((A(c, 4) & 0xC) && fPo) s_phost->SetLoField3(plo, 0x2C4, (A(c, 4) & 4) ? 1 : 0);
            return;
        }
        case 0x1C:  // orig3: a notice on the HUD widget D_0046FD00 (0x222FF0(widget, n, 0, the screen object 0x9E)); n 1 not
                    // while D_0036DBEC bit 1; the done test waits while the widget is busy (0x21DD30)
        {
            void* plo = s_phost->PloFind(0x405, A(c, 0), nullptr);
            if (!plo || !s_phost->FDerivedFrom(plo, 0x9E)) return;
            s_phost->ShowNotice(A(c, 1), plo);
            return;
        }
        case 0x6B:  // orig3 0x241100: a contact message to the object (oid) from the 5th word's object (-1: the script):
                    // A1 the kind (+0x20), A2 the amount (+0x24, through 0x172268 by 0x240C78), A3 the instant kill (+0x28)
        {
            void* pfrom = A(c, 4) == -1 ? ps->plo : PloFind(p, A(c, 4));
            void* pto = PloFind(p, A(c, 0));
            if (!pfrom || !pto) return;
            s_phost->SendContact3(pto, pfrom, A(c, 1), A(c, 2), A(c, 3));
            return;
        }
        case 0x57:  // orig3: the DIRECTOR (director3.cpp): its timeline from the 0x58 records after it (up to the next
                    // 0x57, 10 at most) and its mode
        {
            std::vector<std::pair<float, int>> a;
            for (int i = ISib(ps, icmd); i >= 0; i = ISib(ps, i))
            {
                const SCPTCMD3* pc = Pcmd(ps, i);
                if (!pc || pc->id == 0x57) break;
                if (pc->id == 0x58 && a.size() < 10) a.push_back({F(A(*pc, 0)), A(*pc, 1)});
            }
            DirectorCmd57_3(A(c, 0), a);
            return;
        }
        case 0x58: DirectorCmd58_3(F(A(c, 0)), A(c, 1)); return;  // a cue queued; its done test waits for its time
        case 0x69:  // orig3: the run's actor caught (0x1528E0 for cid 0x33, else 0x168670 on its job for cid 0x31)
            if (p->plo28 && (s_phost->FDerivedFrom(p->plo28, 0x33) || s_phost->FDerivedFrom(p->plo28, 0x31))) s_phost->Caught(p->plo28);
            return;
        case 0x5D: case 0x5E:  // orig3: an actor (cid 0x36) pending: its state 8 entered / left (the done test)
            if (p->plo28 && s_phost->FDerivedFrom(p->plo28, 0x36))
            {
                SetRunPending(p, icmd, p->plo28);
                s_phost->SetActorHold5D(p->plo28, c.id == 0x5D);
            }
            return;
        // orig3 0x226D00 cases 92 / 100..103: Murray (cid 0x35) / Bentley (cid 0x36), the run's actor (+0x28); Sly 2's
        // SCPT 0x4F / 0x57 / 0x58 / 0x59 / 0x5A (scpt.cpp)
        case 0x5C:  // Murray holds the object's SM (any, 0x23FB68(o, -1)) toward oid w2: kind w1, snapped w3 (0x1E2848)
            if (p->plo28 && s_phost->FDerivedFrom(p->plo28, 0x35))
                if (void* plo = PloFind(p, A(c, 0))) s_phost->MurrayHold(p->plo28, plo, A(c, 2), A(c, 1), A(c, 3));
            return;
        case 0x64:  // Murray's Bentley toss (0x1E2358)
            if (p->plo28 && s_phost->FDerivedFrom(p->plo28, 0x35)) s_phost->MurrayToss(p->plo28);
            return;
        case 0x65:  // Bentley jumps into the hands of Murray (the object), pending on Bentley
            if (p->plo28 && s_phost->FDerivedFrom(p->plo28, 0x36))
                if (void* plo = PloFind(p, A(c, 0)); plo && s_phost->FDerivedFrom(plo, 0x35))
                {
                    s_phost->BentleyJumpToMurray(p->plo28);
                    SetRunPending(p, icmd, p->plo28);
                }
            return;
        case 0x66: case 0x67:  // Murray's toss (in its states 4..6) aimed at the object (0x273030); 0x67 waits on it
            if (p->plo28 && s_phost->FDerivedFrom(p->plo28, 0x35))
            {
                const int st = s_phost->MurrayThrowState(p->plo28);
                if (st >= 7 || st < 4) return;
                if (c.id == 0x67) p->plo94 = s_phost->MurrayThrowOwner(p->plo28);
                void* plo = PloFind(p, A(c, 0));
                if (!plo) return;
                s_phost->MurrayAim(p->plo28, plo);
                if (c.id == 0x67) SetRunPending(p, icmd, p->plo28);
            }
            return;
        // orig3 0x226D00 case 36 (0x22B090): the zone (cid 0x0E) selected; case 37 (0x22B150): the player pinned
        case 0x24:
            if (void* plo = PloFind(p, A(c, 0)); plo && s_phost->FDerivedFrom(plo, 0x0E)) SelectRunZone(p, plo);
            return;
        case 0x25: PinRunPlayer(p, PloFind(p, A(c, 0))); return;
        case 0x6C:  // orig3: the choice menu D_0036BB80 (none: nothing): up to 3 of the listed lines not chosen before at
                    // this command (the run's list +0x15C), with the buttons 0x80 / 0x10 / 0x20 (0x1634F0)
        {
            if (!s_phost->FChoiceMenu()) return;
            static const int s_agrf[3] = {0x80, 0x10, 0x20};
            std::vector<int> aid, agrf;
            for (int i = 0; i < A(c, 1) && aid.size() < 3; ++i)
            {
                const int id = A(c, std::size_t(2 + 2 * i));
                if (std::find(p->achosen.begin(), p->achosen.end(), std::pair<int, int>{id, icmd}) != p->achosen.end()) continue;
                agrf.push_back(s_agrf[aid.size()]);
                aid.push_back(id);
            }
            p->fChoice = true;
            s_phost->ShowChoices(A(c, 0), aid, agrf);
            return;
        }
        case 0x75:  // orig3 0x1C7A00: the object's parent (an ALO, else none), vt slot 10 with the flags
        {
            void* plo = PloFind(p, A(c, 0));
            if (!plo) return;
            void* ploParent = PloFind(p, A(c, 1));
            if (ploParent && !s_phost->FDerivedFrom(ploParent, 0x2F)) ploParent = nullptr;
            s_phost->SetLoParent3(plo, ploParent, A(c, 2));
            return;
        }
        case 0x4E: s_phost->SetButtonPrompt(A(c, 0) & 0xF0); return;  // then the done test waits for the buttons
        case 0x60: s_phost->ShowHint(A(c, 0), F(A(c, 1))); return;
        case 0x61: s_phost->ClearHint(A(c, 0)); return;
        case 0x33: case 0x34:  // an actor's AI job: a path step (0xF3) or a step to an object's aim (0xF4)
        {
            void* pa = p->plo28;
            if (!pa || !s_phost->FDerivedFrom(pa, 0x33)) return;
            void* plo = PloFind(p, A(c, 0));
            if (c.id == 0x33)
            {
                if (!plo || !s_phost->FDerivedFrom(plo, 0x09)) return;
                if (A(c, 4) != -1) { s_phost->PlayActorScriptAnim(pa, A(c, 4), 9, 6); p->ploAnim = pa; }
                s_phost->ActorPathStep(pa, plo, A(c, 1), A(c, 2), F(A(c, 3)), p->f104);
            }
            else
            {
                float pos[3] = {0, 0, 0};
                GetRunAim(p, plo, pos, nullptr);
                if (A(c, 4) != -1) { s_phost->PlayActorScriptAnim(pa, A(c, 4), 9, 6); p->ploAnim = pa; }
                s_phost->ActorStepTo(pa, pos, F(A(c, 1)), A(c, 2), F(A(c, 3)), p->f104);
            }
            p->ploJobActor = pa;
            return;
        }
        case 0x31: p->f104 = 1; return;
        case 0x32: p->f104 = 0; return;  // orig3 case 50
        case 0x18:  // the run's context: the object (0x226AE8), else the script
        {
            void* plo = PloFind(p, A(c, 0));
            p->ploContext = plo ? plo : ps->plo;
            return;
        }
        case 0x19:  // an object's SM to a goal (RunDockRsmgs 0x25D478: flags 3 (snap) when the byte is set, else 1)
            if (p->psma) s_phost->ReleaseSmGoal(*p);
            p->psma = s_phost->RunSmGoal(A(c, 0), A(c, 1), A(c, 2), A(c, 3) != 0, p->ploContext);
            if (c.fFlag && p->psma) s_phost->WatchSmGoal(*p, A(c, 2));
            else p->psma = nullptr;  // orig3 0x22B718: without the wait flag the SMA is released at once
            return;
        case 0x42: s_phost->SetEyesClosed(A(c, 0), A(c, 1), F(A(c, 2)), p->ploContext); return;
        case 0x55:  // the target PO's effects held (once per object, at most 4)
        {
            void* pa = p->plo28;
            // HoldRunEffects checks PO (USA 0x22B4A8, PAL 0x22BB10), which includes guards such as Dr. M.
            if (!pa || !s_phost->FDerivedFrom(pa, 0x32)) return;
            for (const RUN3::HOLD& h : p->ahold)
                if (h.plo == pa) return;
            if (p->ahold.size() >= 4) return;
            p->ahold.push_back({pa, A(c, 0), A(c, 1)});
            s_phost->HoldActorEffects(pa, true, A(c, 1) != 0, A(c, 0));
            return;
        }
        case 0x56:  // released
        {
            void* pa = p->plo28;
            for (std::size_t i = 0; i < p->ahold.size(); ++i)
                if (p->ahold[i].plo == pa)
                {
                    p->ahold.erase(p->ahold.begin() + std::ptrdiff_t(i));
                    s_phost->HoldActorEffects(pa, false, A(c, 1) != 0, A(c, 0));
                    return;
                }
            return;
        }
        case 0x29:  // the target actor's interact object (0x154B48), then the run drives it (0x22B028: its release resets a
                    // kind-5 interaction, 0x156468)
            if (void* pa = p->plo28; pa && s_phost->FDerivedFrom(pa, 0x33))
            {
                s_phost->SetActorInteractObject(pa, PloFind(p, A(c, 0)));
                SetRunPending(p, icmd, pa);
            }
            return;
        case 0x63:  // a guard's second command kind (0x1985A8)
            s_phost->GuardCommand63(PloFind(p, A(c, 0)), A(c, 1) == -1 ? nullptr : PloFind(p, A(c, 1)));
            return;
        case 0x62:  // a guard's commands
        {
            void* pg = PloFind(p, A(c, 0));
            void* pcmds = PloFind(p, A(c, 1));
            s_phost->TellGuardCommands(pg, pcmds);
            if (c.fFlag)
            {
                p->ploGuard = pg;
                p->ploGuardCmds = pcmds;
            }
            return;
        }
        case 0x6F:  // a proxy's instance: the current one (flag 1) or a new one; flag 2 locks its row
        {
            void* pproxy = s_phost->PloFindProxy(A(c, 0), p->ploContext);
            if (!pproxy) return;
            void* plo = A(c, 1) & 1 ? s_phost->PloProxyCurrent(pproxy) : s_phost->PloProxyAcquire(pproxy);
            if (plo && (A(c, 1) & 2)) s_phost->LockProxyRow(pproxy, plo);
            return;
        }
        case 0x70:  // a proxy's instance released (flag 1: its row unlocked first)
        {
            void* pproxy = s_phost->PloFindProxy(A(c, 0), p->ploContext);
            if (!pproxy) return;
            void* plo = s_phost->PloProxyInstance(pproxy);
            if (!plo) return;
            if (A(c, 1) & 1) s_phost->UnlockProxyRow(pproxy, plo);
            s_phost->ReleaseProxyInstance(pproxy, plo);
            return;
        }
        case 0x3E: s_phost->RemoveByClass(A(c, 0)); return;  // orig3 case 62
        case 0x2A: case 0x2B: case 0x2C: case 0x2D: case 0x2E: case 0x35: case 0x37:
        {
            // orig3 0x226D00 cases 42..46, 53, 55: the run's actor (cid 0x33) only; the bodies are the actor's functions
            // (the game's hook); 0x2A / 0x2B / 0x2D / 0x2E / 0x35 leave the run pending on the actor (their done tests)
            void* pa = p->plo28;
            if (!pa || !s_phost->FDerivedFrom(pa, 0x33)) return;
            void* ploA = nullptr;
            void* ploB = nullptr;
            float pos[3] = {0, 0, 0};
            int n = 0, n2 = 0;
            switch (c.id)
            {
            case 0x2A:
                ploA = PloFind(p, A(c, 0));
                ploB = PloFind(p, A(c, 1));
                GetRunAim(p, ploB, pos, nullptr);
                break;
            case 0x2B: case 0x2C: case 0x2D: ploA = PloFind(p, A(c, 0)); break;
            case 0x2E:
                ploA = s_phost->PloFind(1, A(c, 0), pa);
                ploB = A(c, 1) == 3 ? p->ploContext : PloFind(p, A(c, 1));   // (3: 0x226B20, the run's context object)
                n = A(c, 2);
                break;
            case 0x37:
                ploA = PloFind(p, A(c, 0));
                GetRunAim(p, ploA, pos, nullptr);
                n = A(c, 1);
                n2 = A(c, 2);
                break;
            default: break;
            }
            // PAL 0x2286D0: only a live crawl can take this command.
            if (c.id == 0x35 && s_phost->FActorCmdDone(c.id, pa)) return;
            if (c.id != 0x35) s_phost->ActorCmd(c.id, pa, ploA, ploB, n, n2, pos);
            if (c.id != 0x2C && c.id != 0x37) SetRunPending(p, icmd, pa);
            return;
        }
        case 0x6A:  // orig3 case 106: the run's actor (cid 0x33): its +0x1108 object's entry n chosen (0x172C30 / 0x172AE8: the
                    // actor's side, the game's hook); the done test: that object's +0x48 == -1
            if (!p->plo28 || !s_phost->FDerivedFrom(p->plo28, 0x33)) return;
            LockPlayer(p, false);   // (0x22B238(run, 0))
            {
                const float pos0[3] = {0, 0, 0};
                s_phost->ActorCmd(0x6A, p->plo28, nullptr, nullptr, A(c, 0), 0, pos0);
            }
            return;
        case 0x6D:  // orig3 case 109: the run's actor (cid 0x37, the Guru): off the object he rides (0x22D318; not waited on)
            if (!p->plo28 || !s_phost->FDerivedFrom(p->plo28, 0x37)) return;
            {
                const float pos0[3] = {0, 0, 0};
                s_phost->ActorCmd(0x6D, p->plo28, nullptr, nullptr, 0, 0, pos0);
            }
            return;
        case 0x74:  // orig3 case 116: the run's actor (cid 0x36, Bentley): his held item (0xD) dropped, the object (oid) aimed
                    // at (0x273030 on +0x1290) or thrown immediately without a target
            if (!p->plo28 || !s_phost->FDerivedFrom(p->plo28, 0x36)) return;
            {
                const float pos0[3] = {0, 0, 0};
                s_phost->ActorCmd(0x74, p->plo28, PloFind(p, A(c, 0)), nullptr, 0, 0, pos0);
            }
            return;
        case 0x73:  // orig3 case 115: the choice menu (D_0036BB80) with its three buttons and no lines (0x1634F0(menu, -1, 3,
                    // {-1, button})): a "press a button" prompt; the done test below
            if (!s_phost->FChoiceMenu()) return;
            p->fChoice = true;
            s_phost->ShowChoices(-1, {-1, -1, -1}, {0x80, 0x10, 0x20});
            return;
        case 0x71: case 0x72:  // orig3: a proxy's current instance (0x1FBEC0): its row locked (0x1FC060) / unlocked (0x1FC090)
        {
            void* pproxy = s_phost->PloFindProxy(A(c, 0), p->ploContext);
            if (!pproxy) return;
            void* plo = s_phost->PloProxyInstance(pproxy);
            if (!plo) return;
            if (c.id == 0x71) s_phost->LockProxyRow(pproxy, plo);
            else s_phost->UnlockProxyRow(pproxy, plo);
            return;
        }
        case 0x77:  // the actor (cid 0x32) faces an object
            if (p->plo28 && s_phost->FDerivedFrom(p->plo28, 0x32))
                if (void* plo = PloFind(p, A(c, 0))) s_phost->FaceObject(p->plo28, plo);
            return;
        // the waits (0x2293DC): their done tests decide
        case 0x01: case 0x02: case 0x03: case 0x05: case 0x07: case 0x08: case 0x09: case 0x0A: case 0x0C: case 0x0D:
        case 0x0E: case 0x20: case 0x27: case 0x45: case 0x4F: case 0x51: case 0x5B: case 0x5F:
            Wait(p);
            return;
        default:
            s_phost->Unported(*p, c);
            return;
        }
    }
}

// orig3: 0x229438 FCmdDone (ids below 0x0C and those without a test: done)
bool FCmdDone(RUN3* p, int icmd)
{
    SCPT3* ps = p->pscpt;
    const SCPTCMD3& c = *Pcmd(ps, icmd);
    switch (c.id)
    {
    // PAL 0x229EF0: the cellar scripts (2291, 50527) record each press after the reach settles.
    case 0x29: case 0x2A: case 0x2B: case 0x2D: case 0x2E:
        return !p->ploPending || s_phost->FActorCmdDone(c.id, p->ploPending);
    case 0x35:  // PAL 0x22A114: leave cover or reach the target's horizontal radius.
    {
        if (!p->ploPending || s_phost->FActorCmdDone(c.id, p->ploPending)) return true;
        void* target = PloFind(p, A(c, 0));
        if (!target) return true;
        float pos[3], mat[9], origin[3];
        GetRunAim(p, target, pos, nullptr);
        if (!s_phost->GetLoXf(p->ploPending, mat, origin)) return true;
        const float dx = pos[0] - origin[0], dy = pos[1] - origin[1];
        return std::sqrt(dx * dx + dy * dy) < F(A(c, 2));
    }
    case 0x74:  // PAL 0x22A938: wait for aim, throw and deployment. The second operand requests camera control.
        if (!p->plo28 || !s_phost->FDerivedFrom(p->plo28, 0x36) || TScpt(ps) - p->tStart > 10.0f) return true;
        return s_phost->FActorCmdDone(c.id, p->plo28, A(c, 1));
    case 0x4F:  // PAL 0x22A478: wait for the actor's requested kind before dispatching its next job.
        return !p->plo28 || !s_phost->FDerivedFrom(p->plo28, 0x33) ||
               s_phost->FActorCmdDone(c.id, p->plo28, A(c, 0));
    case 0x6A: return !p->plo28 || s_phost->FActorCmdDone(0x6A, p->plo28);   // orig3 FCmdDone 106
    case 0x37:  // orig3 FCmdDone 55: the run's actor (cid 0x33) has landed: its jump's state (+0x320 +0x1C) is -1
    {
        static const bool s_fOld = std::getenv("SLY3_LAUNCHNOWAIT") != nullptr;   // (debug: the old port, not waited on)
        if (s_fOld || !p->plo28 || !s_phost->FDerivedFrom(p->plo28, 0x33)) return true;
        return s_phost->FActorCmdDone(0x37, p->plo28);
    }
    case 0x73:  // orig3 FCmdDone 115: while the menu shows: not done; then (flag 1: the menu hidden first) done
    {
        if (!p->fChoice) return true;
        int id = -1;
        if (s_phost->ChoiceState(&id) == 1) return false;
        if (A(c, 0) & 1)
        {
            s_phost->HideChoices();
            p->fChoice = false;
        }
        return true;
    }
    case 0x1C: return !s_phost->FNoticeBusy();  // orig3 FCmdDone 28
    case 0x58: case 0x5B: return F(A(c, 0)) <= TDirectorStream3();  // orig3 FCmdDone 88 / 91: the song's time reached
    case 0x5C:  // orig3 FCmdDone 92: the run's actor a Murray out of his hold (state 6), or his SM at the goal w2
        if (!p->plo28 || !s_phost->FDerivedFrom(p->plo28, 0x35)) return false;
        return s_phost->FMurrayHoldDone(p->plo28, A(c, 2));
    case 0x65:  // orig3 FCmdDone 101: no pending actor, 7 s, or Murray's toss (the object) in its states 4..6
    {
        if (!p->ploPending) return true;
        void* plo = PloFind(p, A(c, 0));
        if (7.0f < TScpt(ps) - p->tStart) return true;
        const int st = plo ? s_phost->MurrayThrowState(plo) : -2;
        return st < 7 && st >= 4;
    }
    case 0x66:  // orig3 FCmdDone 102: no pending actor, 10 s, or its toss's aim arrived (0.1 on each axis)
        if (!p->ploPending) return true;
        if (10.0f < TScpt(ps) - p->tStart) return true;
        return s_phost->FMurrayAimArrived(p->ploPending);
    case 0x67:  // orig3 FCmdDone 103: no pending actor, 10 s, or the toss over (-1, or 0: vt slot 99 (0)) and the kept +0 landed
    {
        if (!p->ploPending) return true;
        if (10.0f < TScpt(ps) - p->tStart) return true;
        const int st = s_phost->MurrayThrowState(p->ploPending);
        if (st != -1 && st != 0) return false;
        if (st == 0) s_phost->ActorJumpKind0(p->ploPending);
        return p->plo94 && s_phost->ActorJumpState(p->plo94) == -1;
    }
    case 0x5D: case 0x5E:  // orig3 FCmdDone 93 / 94: no actor, or its +0x1520 == 8 (0x5D) / != 8 (0x5E)
    {
        if (!p->ploPending) return true;
        const int st = s_phost->ActorState36(p->ploPending);
        if (st < 0) return true;
        return c.id == 0x5D ? st == 8 : st != 8;
    }
    case 0x6C:  // the menu closed: a listed line chosen: remembered, the goto to its label (0x22BF08); none: done
    {
        if (!p->fChoice) return true;
        int id = -1;
        if (s_phost->ChoiceState(&id) == 1) return false;
        if (id != -1)
        {
            int i = 0;
            while (i < A(c, 1) && A(c, std::size_t(2 + 2 * i)) != id) ++i;
            if (i == A(c, 1)) return false;
            p->fChoice = false;
            s_phost->HideChoices();
            p->achosen.push_back({id, icmd});
            std::vector<int> aicmd;
            const int ilabel = ILabel(ps, p->icmdRoot, p->icmdRoot, A(c, std::size_t(3 + 2 * i)), aicmd);
            if (ilabel >= 0)
            {
                p->aicmdStack = aicmd;
                p->icmdCur = ilabel;
            }
            return true;
        }
        p->fChoice = false;
        s_phost->HideChoices();
        return true;
    }
    case 0x0C:  // until none of the named runners is left
        for (int i = 0; i < A(c, 0); ++i)
            if (PrunFind(ps, A(c, 1 + std::size_t(i)), p)) return false;
        return true;
    case 0x0D:  // a rendezvous: every named runner waits at an 0x0D with the same value (+0x108 marks them)
    {
        if (p->fSynced)
        {
            p->fSynced = 0;
            return true;
        }
        // the others (the list names this run too) must all wait at an 0x0D with the same value, not yet released
        const int n = A(c, 0);
        const int32_t v = A(c, 1 + std::size_t(n));
        std::vector<RUN3*> a;
        for (int i = 0; i < n; ++i)
        {
            const int oid = A(c, 1 + std::size_t(i));
            if (Pcmd(ps, p->icmdRoot)->oid == oid) continue;
            RUN3* q = PrunFind(ps, oid, p);
            const SCPTCMD3* pq = q ? Pcmd(ps, q->icmdCur) : nullptr;
            if (pq && pq->id == 0x0D && A(*pq, 1 + std::size_t(std::max(A(*pq, 0), 0))) == v && !q->fSynced) a.push_back(q);
        }
        if (int(a.size()) != n - 1) return false;
        for (RUN3* q : a) q->fSynced = 1;
        return true;
    }
    case 0x0E:  // until the alarm is set (cleared when the flag says so)
        if (!FHasAlarm(ps, A(c, 0))) return false;
        if (A(c, 1)) RemoveAlarm(ps, A(c, 0));
        return true;
    case 0x2F: return p->gWait < TScpt(ps) - p->tStart;
    case 0x40: return F(A(c, 0)) < TScpt(ps) - p->tStart;  // orig3 0x229C28: wait for the rumble duration
    case 0x16:  // the actor's script animation ended (a step after: the field cleared first), or the ASEG retracted
        if (p->ploAnim)
        {
            if (!s_phost->FActorInScriptAnim(p->ploAnim)) p->ploAnim = nullptr;
            return false;
        }
        if (p->pasega && s_phost->FAsegaRetracted(p->pasega))
        {
            s_phost->ReleaseAsega(p->pasega);
            p->pasega = nullptr;
        }
        return !p->pasega;
    case 0x1A:
        if (p->ploScreen && s_phost->FScreenObjDone(p->ploScreen))
        {
            s_phost->HideScreenObj(p->ploScreen);  // 0x22B770
            p->ploScreen = nullptr;
        }
        return !p->ploScreen;
    case 0x1D:
    {
        const float t = TScpt(ps) - p->tStart;
        TimeRamp(p, c, t);
        return F(A(c, 5)) <= TScpt(ps) - p->tStart;
    }
    case 0x26:  // the actor's place on its path within the tolerance of the (limited) parameter to reach
    {
        void* pa = p->ploPending;
        if (!pa) return true;
        return std::fabs(s_phost->UActorPath(pa) - s_phost->GLimitActorPath(pa, p->uCrv84)) < F(A(c, 1));
    }
    case 0x28:
        if (!p->plo28 || !s_phost->FDerivedFrom(p->plo28, 0x33)) return true;
        return s_phost->FDone28(p->plo28);
    case 0x30:  // within the radius (in xy) of the object it walks to; then its animation ends
    {
        void* pa = p->ploPending;
        if (!pa) return true;
        bool fDone = true;
        if (void* plo = PloFind(p, A(c, 0)))
        {
            float pos[3], mat[9], t[3];
            GetRunAim(p, plo, pos, nullptr);
            s_phost->GetLoXf(pa, mat, t);
            const float dx = t[0] - pos[0], dy = t[1] - pos[1];
            fDone = std::sqrt(dx * dx + dy * dy) < F(A(c, 2));
            // The done test can run twice in one tick. Once inside the arrival
            // radius, do not issue another walk (or fallback placement) over
            // the next command's interaction pose.
            if (!fDone)
            {
                s_phost->SetActorWatchTarget(pa, pos, std::fabs(F(A(c, 1))), A(c, 4) != 0);
                s_phost->WatchActorTarget(pa, pos);
            }
        }
        if (fDone)
        {
            s_phost->EndActorScriptAnim(pa);
            p->ploAnim = nullptr;
        }
        return fDone;
    }
    case 0x36: return !p->ploPending || s_phost->ActorMoveState(p->ploPending) == -1;
    case 0x17:  // (orig3 0x229438 case 23: the started script with the wait flag, until it has stopped; natively the run
                // went on at once and its retirement stopped the script: v_ext's title card SCPT 2081 never showed)
        // (on by default since s3-hack round 11b: the wait shifts Ep3's hack rounds (3190 [18] waits for the title script
        // 3167, the generators' chasers then meet the ship in hack 3's bar room: the route clears them at the door first).
        // SLY3_SCPT17WAIT=0 (debug): the old run-on, v_ext's title card 2081 stopped at once; a run that ends right after
        // the 0x17 still waits for the script there: see the run's end below.)
        if (!FScpt17Wait3() && !p->f17WaitNow) return true;
        if (!FWaitingOnScript(p)) p->pscptWait = nullptr;
        return !p->pscptWait;
    case 0x38: case 0x39:
        if (p->ploAddRemove && s_phost->FAddRemoveDone(p->ploAddRemove, c.id == 0x38)) p->ploAddRemove = nullptr;
        return !p->ploAddRemove;
    case 0x3F: return 0.5f < TScpt(ps) - p->tStart;  // (0x344838)
    case 0x4E:  // the buttons pressed (on the job's pad, else the default one)
    {
        void* ppad = nullptr;
        if (A(c, 1) != -1)
            if (void* plo = s_phost->PloFind(5, A(c, 1), nullptr); plo && s_phost->FDerivedFrom(plo, 0x31))
                ppad = s_phost->PpadOfJob(plo);
        const bool f = s_phost->FButtonPressed(ppad, A(c, 0));
        if (f) s_phost->SetButtonPrompt(0);
        return f;
    }
    case 0x19:  // the SMA reached its goal (or retracted)
        if (!p->psma) return true;
        if (!s_phost->FSmGoalReached(*p, A(c, 2))) return false;
        s_phost->ReleaseSmGoal(*p);
        p->psma = nullptr;
        return true;
    case 0x33: case 0x34:
        if (!p->ploJobActor || !s_phost->FActorJobDone(p->ploJobActor, c.id == 0x33 ? 0xF3 : 0xF4)) return !p->ploJobActor;
        p->ploJobActor = nullptr;
        p->ploAnim = nullptr;
        return true;
    case 0x62:
        if (p->ploGuardCmds && !s_phost->FGuardRunsCommands(p->ploGuard, p->ploGuardCmds))
            p->ploGuard = p->ploGuardCmds = nullptr;
        return !p->ploGuardCmds;
    case 0x45:  // a camera key: when the previous move ends, the move to the next keys starts (0x22A500, 0x22BB78)
    {
        if (FRunWaiting(p)) return false;
        p->tWake = c_tNever;
        if (A(c, 9) & 0x60)
        {
            s_phost->EndRunCamera(*p);
            return true;
        }
        int inext = -1, inext2 = -1;
        for (int i = ISib(ps, icmd); i >= 0; i = ISib(ps, i))
            if (Pcmd(ps, i)->id == 0x45)
            {
                if (inext < 0) inext = i;
                else
                {
                    inext2 = i;
                    break;
                }
            }
        // 0x22A500 for the key and the next one: the move's duration +0x28 is +0x50 (an[8]), or when it is 0 the sum of
        // the following commands' 0x22A670 up to the next key (the run's context moved by the 0x18s on the way,
        // restored after); 0x22BB78's wake: T + delay +0x24 + +0x50, never when +0x50 is 0 (the following commands'
        // own waits run the script on). Audit 5 CORE5-03; SLY3_CAMKEY2=1: the file's +0x50 for both, as before.
        static const bool s_fOld = std::getenv("SLY3_CAMKEY2") != nullptr;
        if (s_fOld)
        {
            s_phost->StartRunCamera(*p, c, Pcmd(ps, inext), Pcmd(ps, inext2));
            p->tWake = TScpt(ps) + F(A(c, 7)) + F(A(c, 8));
            return true;
        }
        void* const ploContextSave = p->ploContext;
        const float dtKey = DtCameraKey3(p, ps, icmd);
        const float dtNext = inext >= 0 ? DtCameraKey3(p, ps, inext) : dtKey;
        p->ploContext = ploContextSave;
        s_phost->StartRunCamera(*p, c, Pcmd(ps, inext), Pcmd(ps, inext2), dtKey, inext >= 0 ? dtNext : -1.0f);
        p->tWake = F(A(c, 8)) == 0.0f ? c_tNever : TScpt(ps) + F(A(c, 7)) + F(A(c, 8));  // 0x22BB78
        return true;
    }
    case 0x46: case 0x4D:  // the binocucom is open (state 1)
        if (void* pa = PloBinoc(p)) return s_phost->BinocState(pa) == 1;
        return true;
    case 0x47:  // closed (state -1)
        if (void* pa = PloBinoc(p)) return s_phost->BinocState(pa) == -1;
        return true;
    case 0x48: case 0x49: case 0x4B:
        if (void* pa = PloBinoc(p)) return s_phost->FCmDone(pa, c.id);
        return true;
    case 0x50: return !s_phost->FTitleShowing();
    case 0x52: return !s_phost->FDialogPlaying(c.aidCycle.empty() ? A(c, 1) : c.aidCycle[0]);  // the list's current line (blob +0x1C)
    case 0x5F: return !s_phost->FDialogPlaying(-1);
    case 0x51:  // (s3-player, orig3 case 81) waits while the object (cid 0x31) is a player's character
    {
        if (A(c, 0) == -1) return true;
        void* plo = PloFind(p, A(c, 0));
        if (!plo || !s_phost->FDerivedFrom(plo, 0x31)) return true;
        return !s_phost->FPlayerCharacter(plo);
    }
    default: return true;
    }
}

// orig3: 0x226700 FinishRunPending (the pending command's done test; passed: released, except 0x29 with an oid)
void FinishRunPending(RUN3* p)
{
    if (p->icmdPending < 0) return;
    const int icmd = p->icmdPending;
    s_phost->Testing(*p, icmd);
    const bool fDone = FCmdDone(p, icmd);
    s_phost->DoneTested(*p, icmd, fDone);
    if (!fDone) return;
    const SCPTCMD3& c = *Pcmd(p->pscpt, icmd);
    if (c.id == 0x29 && A(c, 0) != -1) return;
    SetRunPending(p, -1, nullptr);
}

// orig3: 0x2265E0 RunRun
void RunRun(RUN3* p)
{
    DEPTH depth;
    int cstep = 0;
    int consumedButtons = 0;
    if (p->icmdCur < 0 && p->tWake == c_tNever)
    {
        p->icmdCur = p->icmdRoot;
        goto exec;
    }
    // (PC safety net, not in the original: a loop whose waits all end at once, e.g. an unported command's, spins
    // inside one frame and froze the game (m_ext's SCPT 4321 before the ASEGs were ported); after this many commands
    // in one update the run yields to the next frame, noted once per script)
    for (;; ++cstep)
    {
        if (p->icmdCur < 0) break;
        if (cstep >= 20000)
        {
            static std::set<int> s_setoid;
            if (s_setoid.insert(p->pscpt->oid).second)
                std::fprintf(stderr, "sly3: SCPT %d spins in one frame at command [%d] %02X (yielded)\n", p->pscpt->oid,
                             p->icmdCur, Pcmd(p->pscpt, p->icmdCur)->id);
            return;
        }
        if (const auto* cmd = Pcmd(p->pscpt, p->icmdCur); cmd->fFlag)
        {
            // A held face-button edge lasts the whole update. The lemonade loop
            // (2753:21) immediately re-arms its prompt after each tap. Don't let
            // it count the same tap again or consume input from another runner.
            const int buttons = cmd->id == 0x4E ? A(*cmd, 0) : 0;
            if (buttons & consumedButtons) break;
            s_phost->Testing(*p, p->icmdCur);
            const bool fDone = FCmdDone(p, p->icmdCur);
            if (FRunRetired(p)) return;
            s_phost->DoneTested(*p, p->icmdCur, fDone);
            if (!fDone) break;
            consumedButtons |= buttons;
        }
        FinishRunPending(p);
        if (FRunRetired(p)) return;
    exec:
        Exec(p);
        if (FRunRetired(p)) return;
    }
    FinishRunPending(p);
    // (with 0x17's wait off (SLY3_SCPT17WAIT=0, FScpt17Wait3): a run whose last command was that 0x17 goes back to it at its end and
    // waits there for the script, as the original's run does before it ends with nothing more to do; retired meanwhile
    // by another command, it stops the script (0x22B6E0). v_ext's safe house exit 44600 [1] starts the walk out 2061 and
    // ended: 2061 was stopped at once and Sly stayed at the table. A run that went on past the 0x17 keeps the old way
    // (the script stopped at the run's end, as the survey's recorded routes expect).)
    if (p->icmdCur < 0 && !FRunWaiting(p))
    {
        if (!FScpt17Wait3() && p->f17Last && !p->f17WaitNow && p->icmd17 >= 0 && FWaitingOnScript(p) &&
            !std::getenv("SLY3_RUNENDSTOPS17"))
        {
            p->f17WaitNow = true;
            p->icmdCur = p->icmd17;
            return;
        }
        RetireRun(p);
    }
}
}  // namespace

void SCPTHOST3::Unported(RUN3&, const SCPTCMD3& cmd)
{
    static std::set<int> s_setid;
    if (s_setid.insert(cmd.id).second)
        std::fprintf(stderr, "scpt3: command 0x%02X (%s) not ported\n", cmd.id, SzScptCmd3(cmd.id));
}

void SetScptHost3(SCPTHOST3* phost) { s_phost = phost ? phost : &s_hostDefault; }

bool (*g_pfnScptAlarmHold3)(SCPT3* ps, int n) = nullptr;
void SetScptAlarm3(SCPT3* ps, int n, bool fSet)
{
    if (fSet && g_pfnScptAlarmHold3 && g_pfnScptAlarmHold3(ps, n)) return;
    if (static const bool s_f = std::getenv("SLY3_ALARMPRINT") != nullptr; s_f)   // (debug: the scripts' alarms)
        std::printf("scpt3: alarm %d %s\n", n, fSet ? "set" : "cleared");
    (fSet ? EnsureAlarm : RemoveAlarm)(ps, n);
}
bool FScptAlarm3(const SCPT3* ps, int n) { return FHasAlarm(ps, n); }
SCPTHOST3& ScptHost3() { return *s_phost; }

bool FScptRunning3(const SCPT3* ps) { return ps->fRunning; }

// PAL 0x22B328: resolve the goal in the active run's namespace on every step.
bool FRunCrawlAim3(RUN3* p, float pos[3], float* speed)
{
    if (!p || !p->pscpt || !p->ploPending || !pos || !speed) return false;
    const SCPTCMD3* pc = Pcmd(p->pscpt, p->icmdPending);
    if (!pc || pc->id != 0x35) return false;
    void* target = PloFind(p, A(*pc, 0));
    if (!target) return false;
    GetRunAim(p, target, pos, nullptr);
    *speed = std::fabs(F(A(*pc, 1)));
    return true;
}

// orig3: 0x22A7F8 case 47 (the drive of an actor whose run's pending command is 0x2F with an object): the object's
// heading (GetRunAim, 0x22AEC8), which the drive gives the actor (0x24E878) with the stick released
bool FRunFaceHeading3(RUN3* p, float* pang)
{
    if (!p || !p->pscpt || p->icmdPending < 0) return false;
    const SCPTCMD3* pc = Pcmd(p->pscpt, p->icmdPending);
    if (!pc || pc->id != 0x2F) return false;
    void* plo = PloFind(p, A(*pc, 2));
    if (!plo) return false;
    float pos[3];
    GetRunAim(p, plo, pos, pang);
    return true;
}

// orig3: 0x225EE8
void StartScpt3(SCPT3* ps, void* ploStarter)
{
    if (ps->fRunning || ps->fStopping) return;
    DEPTH depth;
    const auto stops = ps->cStops;
    ps->ploStarter = ploStarter;
    ps->fRunning = true;
    ps->fF2 = false;
    s_phost->ScriptStarted(ps);
    if (!ps->fRunning || ps->cStops != stops || ps->acmd.empty()) return;
    RunRun(PrunNew(ps, 0, nullptr));
    if (!ps->fRunning || ps->cStops != stops) return;
    if (ps->arun.empty())
    {
        StopScpt3(ps);
        return;
    }
    if (!(ps->grf & 2))
    {
        // 0x1C9118(scpt, 1): (the script joins the update list)
        ps->grf |= 2;
        ps->fF2 = true;
    }
}

// orig3: 0x226050
void StopScpt3(SCPT3* ps)
{
    if (!ps->fRunning) return;
    DEPTH depth;
    ps->ploStarter = nullptr;
    ps->tElapsed = 0;
    ps->fRunning = false;
    ps->fStopping = true;  // finally blocks and child stop callbacks still belong to this invocation
    while (!ps->arun.empty()) RetireRun(ps->arun.front().get());
    // 0x2263B0(scpt, 1.0): the clock factor 6 back to 1 (and the real-clock flag off): a script that stopped the game
    // gives it back when it ends, e.g. the hold-up's card script 7333 whose last ramp of Sly's copy leaves 0 (s3-ui
    // round 4: natively the game stayed stopped after the card)
    SetScptClockFactor(ps, 1.0f);
    // 0x2262B0 (PAL 0x22675C -> 0x226918): clear this run's alarms before notifying listeners.
    // Otherwise an in-place retry of the Venice chase starts 2217's dialogue at the previous attempt's cues.
    ps->aalarm.clear();
    if (ps->fF2)
    {
        // 0x1C9118(scpt, 2)
        ps->grf &= ~2u;
    }
    ++ps->cStops;
    ps->fStopping = false;  // the stopped listener can now start a fresh invocation
    s_phost->ScriptStopped(ps);
}

// orig3: 0x225130
void UpdateScpt3(SCPT3* ps, float dt)
{
    if (!ps->fRunning) return;
    DEPTH depth;
    const auto stops = ps->cStops;
    ps->tElapsed += dt;
    std::vector<RUN3*> a;
    for (auto& up : ps->arun) a.push_back(up.get());
    for (RUN3* p : a)
        if (!p->fRetired) RunRun(p);
    if (ps->cStops == stops && ps->arun.empty()) StopScpt3(ps);
}
