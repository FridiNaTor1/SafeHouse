// See cheat.h. Sly 3's cheat codes: the table (0x3440E0: 34 entries {buttons, count, effect, argument, index, removed,
// the list link}), the matching (0x163F58), the run (0x164028) and the effects (0x164170 an episode, 0x1641A0 a flag,
// 0x1641B0 the dogfight's plane, 0x164228 a previously completed task).
#include "cheat.h"
#include "audio.h"
#include "brx.h"
#include "challenge3.h"
#include "clock.h"
#include "epmenu3.h"
#include "frontend.h"
#include "menu.h"
#include "po.h"
#include "sound.h"
#include "sw.h"
#include "transition.h"
#include "update.h"
#include "game/cond3.h"
#include "game/sly3.h"
#include "game/task3.h"
#ifdef SLY_RUNTIME_BEHAVIOR
#include "runtime/port_arrival.h"
#endif
#include <cstdio>
#include <cstdlib>
#include <mutex>

namespace
{
// the PS2 pad's bits (the game's layout: libpad's two bytes swapped)
constexpr uint32_t L = 0x8000, D = 0x4000, R = 0x2000, U = 0x1000, R1 = 0x0008, L1 = 0x0004, R2 = 0x0002, L2 = 0x0001;

enum CHEATK { CK_Episode, CK_Headset, CK_AllEpisodes, CK_Dogfight, CK_Job };

struct CHEAT
{
    const char* pchzName;
    uint32_t an[6];
    CHEATK ck;
    int arg;
    int i = 0;   // +0x10: the next button
};

// orig3 0x3440E0.. (in the list's order, 0x164518)
CHEAT s_acheat[] = {
    {"Prologue", {R1, D, R, U, U, D}, CK_Episode, 1},                 // 0x164170 -> 0x289198(episode)
    {"Episode 1 (Venice)", {R1, R, D, R, R1, R}, CK_Episode, 3},
    {"Episode 2 (Outback)", {U, D, L, R1, R, L}, CK_Episode, 4},
    {"Episode 3 (Holland)", {R1, R, R1, R, R, R1}, CK_Episode, 5},
    {"Episode 4 (China)", {U, D, D, D, R1, L}, CK_Episode, 6},
    {"Episode 5 (Pirate)", {R1, R1, U, R, R1, R}, CK_Episode, 7},
    {"Episode 6 (Kaine Island)", {L, D, R1, L, R1, U}, CK_Episode, 8},
    {"USB headset dialog", {R, U, R1, R, U, D}, CK_Headset, 0},       // 0x1641A0 on 0x475000
    {"Every episode open", {R1, U, U, R1, R1, D}, CK_AllEpisodes, 0}, // 0x1641A0 on 0x3448E0
    {"Dogfight plane", {R1, R1, R, D, D, R}, CK_Dogfight, 0},   // 0x1641B0
    // PAL 0x164220: 1825..1840 are briefing movies, 1841..1848 are Isle checkpoints.
    {"Job 1825", {L, R2, R, L1, R2, L1}, CK_Job, 0x721},
    {"Job 1826", {D, L2, U, L, R2, L2}, CK_Job, 0x722},
    {"Job 1827", {D, L2, R1, L2, R1, R}, CK_Job, 0x723},
    {"Job 1828", {R, L2, L, U, R, D}, CK_Job, 0x724},
    {"Job 1829", {D, U, R1, U, R2, L2}, CK_Job, 0x725},
    {"Job 1830", {L2, U, L, L1, L2, L1}, CK_Job, 0x726},
    {"Job 1831", {R2, R1, L1, L, L1, D}, CK_Job, 0x727},
    {"Job 1832", {L2, R1, R2, L2, L1, U}, CK_Job, 0x728},
    {"Job 1833", {D, R, L, L2, R1, R}, CK_Job, 0x729},
    {"Job 1834", {L, R, L1, R2, R, R2}, CK_Job, 0x72A},
    {"Job 1835", {L2, L, R1, L2, L1, D}, CK_Job, 0x72B},
    {"Job 1836", {L1, L, L2, L, U, L1}, CK_Job, 0x72C},
    {"Job 1837", {L2, R2, R, D, L1, R2}, CK_Job, 0x72D},
    {"Job 1838", {L, R2, R, U, L1, R2}, CK_Job, 0x72E},
    {"Job 1839", {R2, R1, L1, R1, R2, R1}, CK_Job, 0x72F},
    {"Job 1840", {R, L, U, L, R2, L}, CK_Job, 0x730},
    {"Job 1841", {L, L2, L1, L2, R2, R}, CK_Job, 0x731},
    {"Job 1842", {L2, D, R1, U, L, D}, CK_Job, 0x732},
    {"Job 1843", {L1, R, R2, U, R, L}, CK_Job, 0x733},
    {"Job 1844", {R1, L2, D, R2, R, U}, CK_Job, 0x734},
    {"Job 1845", {R, D, L2, R, R2, D}, CK_Job, 0x735},
    {"Job 1846", {R, R2, U, R, U, D}, CK_Job, 0x736},
    {"Job 1847", {L, U, L, U, L1, L2}, CK_Job, 0x737},
    {"Job 1848", {L1, R2, L1, D, L1, D}, CK_Job, 0x738},
};
constexpr int CCHEAT = int(sizeof s_acheat / sizeof s_acheat[0]);
constexpr int CBTN = 6;

float s_tRun = 0.0f;           // orig3 the list's +0xC: the last press's time + 1 (0: nothing pending)
bool s_fAllEpisodes = false;   // orig3 0x3448E0
int s_icheatLast = -1;

bool FLog() { static const bool f = std::getenv("SLY2N_CHEATLOG") != nullptr; return f; }

// orig3 0x244F08(0x2459F8(sfx), 0): a plain sound without a source
void StartPlainSound(int sfxid)
{
    if (CSndPlain* ps = PsndNewPlain(sfxid)) ps->SetSource(nullptr);
}

struct RESULT
{
    const char* error = nullptr;
    int sound = 0x34;
};

RESULT ReplayTask(SW* psw, int oid)
{
    // PAL 0x164220: lookup in the loaded episode, with separate refusal sounds.
    if (FChallengeRunning3()) return {"Finish the current replay or challenge first", 0x69};
    const TASK3* task = PtaskFind3(oid);
    if (!task) return {"Pause in the matching episode first", 0x6A};
    if (task->nState < 2) return {"Complete this part of the episode first", 0x7E};

    // The retail code rewinds the campaign. Replay the authored content without
    // resetting the completed tasks or writing the checkpoint into the save.
    if (task->iworld == -1)
    {
        const auto* exit = dynamic_cast<const LOXSHAPE*>(task->ploExit);
        if (!exit || exit->aabKey.size() < 2) return {"Briefing unavailable here", 0x6A};
        // As in UpdateExit, the first key is the destination. The remaining keys
        // are the episode's original movies (China's first briefing has two).
        for (size_t i = 1; i < exit->aabKey.size(); ++i) QueueMovie(exit->aabKey[i].data());
        if (!FMoviesQueued()) return {"Briefing movie unavailable", 0x6A};
        SetEpMenuReturn3(IepisodeCur());
        RequestWorldWarp(psw, 0, sly3::POINT_DEFAULT, -1);
        return {};
    }

    // Several challenge nodes can use the same job. Only the matching mode-1
    // replay starts this checkpoint without a challenge timer or score.
    for (LO* node : psw->mpcidaplo[0xAA])
    {
        if (node->U32Field3(0, 0x50, 0) != 1 || int(node->U32Field3(0, 0x5C, -1)) != oid ||
            int(node->U32Field3(0, 0x58, -1)) != task->iworld || !task->pjob ||
            int(node->U32Field3(0, 0x48, -1)) != task->pjob->oid) continue;
        StartChallengeIn3(psw, node, 0, 0, -1, true);
        return {};
    }
    return {"No replay for this checkpoint here", 0x6A};
}

RESULT RunCheat(SW* psw, const CHEAT& c)
{
    if (!psw || g_transition.fPending || g_transition.fWipeReq || FMoviesQueued())
        return {"Wait until the world has loaded", 0x6A};
    switch (c.ck)
    {
    case CK_Episode:
        // orig3 0x00164170: the episode menu's start of the episode (0x289198)
        if (FCheatReplay3()) AbortChallenge3();
#ifdef SLY_RUNTIME_BEHAVIOR
        if (const auto jump=slyforge::port::episodeCheat(psw,c.arg)) {
            if (!*jump) return {"Episode unavailable", 0x6A};
            return {};
        }
#endif
        StartEpisode3(psw, c.arg);
        if (!g_transition.fPending) return {"Episode unavailable", 0x6A};
        return {};
    case CK_Headset:
    {
        // orig3 0x001641A0 on 0x475000: the dialog streams flagged for the USB headset (sound.cpp)
        std::lock_guard<std::recursive_mutex> lock(g_mtxSound);
        g_sound.fEffect = 1;
        return {};
    }
    case CK_AllEpisodes:
        s_fAllEpisodes = true;
        RefreshEpMenuChoices3(psw);
        return {};
    case CK_Dogfight:
    {
        // PAL 0x1641A8: send event 5 to the first pad's biplane in h_dogfight.
        LO* plane = g_nFilterCur3 == 21 ? PloPoCurrent(psw) : nullptr;
        if (!plane || !FIsLoDerivedFrom(plane, 0x52)) return {"Pause while flying in Dogfight", 0x6A};
        HandleLoSpliceEvent(plane, 5, false, 0, nullptr);
        return {};
    }
    case CK_Job: return ReplayTask(psw, c.arg);
    }
    return {"Unknown code", 0x6A};
}
}  // namespace

// PAL 0x163F50: 0x470DCC is MENU +0x1FC (USA 0x46F74C). A menu accepts
// button edges in any world. In dvd_menu the episode wheel also accepts them.
void MatchCheatCodes(uint32_t grfbtnOld, uint32_t grfbtn)
{
    if (g_nFilterCur3 != 0 && NMenuState() == 0) return;
    const uint32_t btn = grfbtn & ~grfbtnOld & 0xFFFF;
    if (!btn) return;
    for (CHEAT& c : s_acheat)
    {
        if (c.i >= CBTN) continue;   // (complete: kept until the run)
        if (c.an[c.i] == btn) ++c.i;
        else c.i = 0;
    }
    s_tRun = g_clock.t3C + 1.0f;
    if (FLog())
    {
        std::printf("cheat: press 0x%04X at %.3f:", btn, g_clock.t3C);
        for (const CHEAT& c : s_acheat) std::printf(" %d", c.i);
        std::printf("\n");
    }
}

// orig3 0x00164028
void UpdateCheatCodes(SW* psw)
{
    if (s_tRun == 0.0f || g_clock.t3C < s_tRun) return;
    CHEAT* pbest = nullptr;
    for (CHEAT& c : s_acheat)
        if (c.i >= CBTN && !pbest)   // (the longest, the first of equals: all are six long)
            pbest = &c;
    if (pbest) RunCheatCode(psw, int(pbest - s_acheat));
    for (CHEAT& c : s_acheat) c.i = 0;   // (0x163F28)
    s_tRun = 0.0f;
}

bool FCheatAllEpisodes() { return s_fAllEpisodes; }
int CCheatCodes() { return CCHEAT; }
CHEATDESC CheatCodeDesc(int i)
{
    const CHEAT& c = s_acheat[i];
    return {c.pchzName, c.an, false, c.ck == CK_Job ? c.arg : -1};
}
const char* RunCheatCode(SW* psw, int i)
{
    if (i < 0 || i >= CCHEAT) return "Unknown code";
    const CHEAT& c = s_acheat[i];
    const RESULT result = RunCheat(psw, c);
    if (!result.error) s_icheatLast = i;
    if (FLog()) std::printf("cheat: \"%s\" at %.3f: %s (sound 0x%02X)\n", c.pchzName, g_clock.t3C,
                            result.error ? result.error : "applied", result.sound);
    StartPlainSound(result.sound);
    return result.error;
}
int IcheatLast() { return s_icheatLast; }
