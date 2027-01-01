// See skipcut.h.

#include "skipcut.h"
#ifdef __WIIU__
#include "talkwiiu.h"
#include "promptglyph.h"
#include "worldaccess.h"
#ifdef __WIIU__
namespace CaneWiiU { extern volatile int g_idDialogNow; extern volatile float g_tDialogNow; }   // (sound.cpp, once a step)
#endif
#endif
#include "cutscene.h"

#include "audio.h"
#include "actor.h"
#include "activate.h"
#include "ai.h"
#include "alo.h"
#include "clock.h"
#include "cm.h"
#include "cls.h"
#include "display.h"
#include "hud.h"
#include "joy.h"
#include "menu.h"
#include "overlay.h"
#include "photo.h"
#include "pcinput.h"
#include "porttext.h"
#include "region.h"
#include "screenobj.h"
#include "screenrt.h"
#include "scpt.h"
#include "sound.h"
#include "sw.h"
#include "task.h"
#include "transition.h"
#include "po.h"

#include <algorithm>
#include <map>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

bool g_fSkipCutFast = false;
extern int g_frameJoy;   // (joy.cpp: the step's frame)

namespace
{
constexpr float T_HOLD = 2.0f;          // seconds of Circle to skip
constexpr float T_HINT = 4.0f;          // the hint stays this long after the last button
constexpr int CSTEP_MAX = 60 * 600;     // a skip's fast-forward stops after 10 minutes of game time (a stuck scene; Ep 8's Arpeggio / Clockwerk scene 3299 is 4 min)
constexpr int CSTEP_CHAIN = 60;         // after the scene's end, the pad still locked: steps a following scene may take to start

struct SKIPCUT
{
    bool fHint = false;         // the hint shown
    float tHint = 0.0f;         // since the last button
    float tHold = 0.0f;         // Circle held this long
    bool fFast = false;         // fast-forwarding
    int cstep = 0;              // its steps
    bool fMaskCircle = false;   // Circle held from the skip: hidden from the game until released
    int frameWait = -100;       // the last step a script waited for a button
    uint64_t idScene = 0;       // the scene whose hold / fast-forward this belongs to
    bool fAwaitRelease = false; // a Circle held across a scene boundary cannot start another skip
    int frameStop = -1;         // the step the last fast-forward's last scene ended at (the check's scene end)
    int cChain = 0;             // (fast-forward) the scenes it went on into
    int frameArm = -1;          // a skip ended with the pad still locked at this step: a scene starting soon is skipped too
    uint16_t grfCarried = 0;    // buttons held into the scene (or that turn on in its first moments, e.g. a held movement
                                // key becoming the d-pad once the scene takes the pad): no hint until released
    float tScene = 0.0f;        // since the scene started
    bool fAck = false;          // the skip decided: this frame shows it taken (the ring full), the next one skips
    uint64_t idAck = 0;         // (the scene it was decided in)
};
SKIPCUT s_skip;
SKIPCUT s_skipMovie;

bool FScptWaitsNow() { return g_frameJoy - s_skip.frameWait <= 2; }

// The pad is still taken from the player (a script's pause: lock 2, a talk: 4), and no world loads (8): a scene that
// starts now follows the one that ended with no moment of play between them, the same cutscene to the player.
bool FPadStillLocked() { return (g_grfjoyLock & 6) != 0 && !(g_grfjoyLock & 8) && !g_transition.fPending && !FMenuShown(); }

// A skip goes on into the scene that follows the skipped one while the pad is still locked (a scene in several scripts,
// a talk straight after a cinematic: the same cutscene to the player): straight on in the fast-forward when it takes
// over in the same step, else (the scene ended, the pad still locked) the next scene that starts within CSTEP_CHAIN
// steps, the pad locked all along, is skipped as soon as it starts (UpdateSkipCut, frameArm). The steps between them
// are played as usual (the fast-forward does not run them: a script's pause can still let scripted moves and the
// route's input through). FChainScene: the check's (SLY2N_SKIPCHECK) way to follow the same chain in a watched or a
// skipped run, called once a frame: *pid the scene followed, *pframeEnd the step it ended at (-1: on). 0: on, 1: on
// into a following scene, -1: over (its end: *pframeEnd).
int FChainScene(uint64_t* pid, int* pframeEnd, uint64_t id)
{
    if (id == *pid)
    {
        *pframeEnd = -1;
        return 0;
    }
    if (*pframeEnd < 0) *pframeEnd = g_frameJoy;   // (the scene ended this step: itself, or another took over)
    if (!FPadStillLocked() || g_frameJoy - *pframeEnd > CSTEP_CHAIN) return -1;
    if (id == 0) return 0;   // (the pad still locked: waiting for a following scene)
    *pid = id;
    *pframeEnd = -1;
    return 1;
}

uint64_t IdCutscene()
{
    if (FMenuShown() || !g_psw) return 0;
    if (FScptNeverSkipRunning()) return 0;   // (PC: a mod's cutscene rule, cutscene.h)
    uint64_t id = IdScptCutscene();
    for (int cid : {0x35, 0x36, 0x37})
        for (LO* plo : g_psw->mpcidaplo[cid])
            if (ACTOR* pa = PactorFromLo(plo); pa && pa->nF04 != -1 && pa->nF20 == 1 &&
                pa->binoc.idSkipScene && (!id || pa->binoc.idSkipScene < id))
                id = pa->binoc.idSkipScene;
    return id;
}

void StopFast()
{
    if (!s_skip.fFast) return;
    s_skip.fFast = false;
    s_skip.frameStop = g_frameJoy;
    g_fSkipCutFast = false;
    SetOutputMute(false);
    if (std::getenv("SLY2N_SKIPPRINT"))
        std::printf("skipcut: fast-forward over after %d steps (%d following scenes; pad lock 0x%X, pauses %d %d)\n", s_skip.cstep,
                    s_skip.cChain, g_grfjoyLock, g_gamepause.c78, g_gamepause.c7C);
}

void StartFast()
{
    s_skip.fFast = true;
    s_skip.cstep = 0;
    s_skip.frameArm = -1;
    s_skip.cChain = 0;
    s_skip.fHint = false;
    s_skip.tHold = 0.0f;
    s_skip.fMaskCircle = true;
    s_skip.fAwaitRelease = true;
    g_fSkipCutFast = true;
    SetOutputMute(true);
    if (std::getenv("SLY2N_SKIPPRINT")) std::printf("skipcut: skipping (fast-forward)\n");
}

// the state machine shared by the game and the movies: true when the skip starts now
bool FUpdateHold(SKIPCUT& s, float dtReal, uint16_t grfHeld, uint16_t grfPressed, bool fSkippable)
{
    const bool fCircle = (grfHeld & BTN_Circle) != 0;
    if (!fCircle) s.fAwaitRelease = false;
    if (!fSkippable)
    {
        s.fHint = false;
        s.tHold = 0.0f;
        return false;
    }
    if (grfPressed) { s.fHint = true; s.tHint = 0.0f; }
    else s.tHint += dtReal;
    if (s.fAwaitRelease)
    {
        s.tHold = 0.0f;
        return false;
    }
    if (fCircle && s.fHint)
    {
        s.tHint = 0.0f;
        if (g_pcinput.fInstantSkipCutscenes && (grfPressed & BTN_Circle)) return true;
        s.tHold += dtReal;
        if (s.tHold >= T_HOLD) return true;
    }
    else s.tHold = 0.0f;
    if (s.tHint > T_HINT) s.fHint = false;
    return false;
}

float DxText(const FONTBRX& font, const FONTBRX* picons, const std::string& text, float size)
{
    float w = 0.0f;
    const FONTBRX* pf = &font;
    for (size_t i = 0; i < text.size();)
    {
        if (text[i] == '&' && i + 1 < text.size() && text[i + 1] != '&')
        {
            pf = text[i + 1] == '.' || !picons ? &font : picons;
            i += 2;
            continue;
        }
        size_t cb = 1;   // (a character: a byte, or the Japanese text's UTF-8 form: region.h)
        w += pf->DxFromCh(ChDecode(text, i, &cb));
        i += cb;
    }
    return w * size / 51.2f;
}

// the hint (and the indicator while Circle is held), small in the picture's bottom right corner: on a wide picture
// past the 4:3 canvas, clear of the subtitle box
void DrawHint(const SKIPCUT& s)
{
    if (!s.fHint) return;
    // (the on-screen pad is hidden in a scene: holding the screen skips, and the pad's own view draws the hold)
    if (FTouchPadActive()) return;
    const FONTBRX* pfont = PfontHud();
    const FONTBRX* picons = PfontHudIcons();
    if (!pfont) return;
    const std::string text = StrPort(picons ? PTX_HoldToSkip : PTX_HoldToSkipNoIcons);   // (the game's language: porttext.h)
    const float k = 0.75f;   // (of the size it was tuned with)
    const float size = 24.0f * k;
    // (canvas pixels: the picture's right and bottom edges, the 4:3 canvas's or past them on a wider / taller picture)
    const glm::vec2 ui = g_display.uiScale;
    const float xEdge = ui.x < 1.0f ? 320.0f + 320.0f / ui.x : 640.0f, yEdge = ui.y < 1.0f ? 224.0f + 224.0f / ui.y : 448.0f;
    const float xRight = xEdge - 14.0f, yTop = yEdge - 10.0f - size * 0.909f;
    const float w = DxText(*pfont, picons, text, size);
    const float depth = 16000000.0f;   // (over every screen object)
    // (the colour offset leaves the glyphs' own alpha alone, as the game's HUD texts do (marker.cpp, dance.cpp): an
    // alpha offset made the whole glyph cells opaque, the letters' counters filled)
    const glm::vec4 white(200.0f, 200.0f, 200.0f, 0.0f);
    auto drawText = [&](const std::string& t, float px, float py, float sz, glm::vec4 off, float dz) {
        g_hud.DrawTextBox(*pfont, picons, t, px - 320.0f, (py - 224.0f) * 1.1f, sz, 1.0f, 1.0f, 0.0f, 0.0f, 0, 0, off,
                          glm::vec4(1.0f), glm::vec4(0.0f), depth + dz, false);
    };
    // a dark plate under the text
    const float hText = size * 0.909f;
    g_hud.FillScreenRect(xRight - w - 10.0f * k, yTop - 5.0f * k, xRight + 6.0f * k, yTop + hText + 7.0f * k, glm::vec4(0, 0, 0, 72),
                         depth / 16777216.0f - 1e-4f);
    drawText(text, xRight - w, yTop, size, white, 100.0f);
    if ((s.tHold > 0.0f || s.fAck) && picons && (s.fAck || !g_pcinput.fInstantSkipCutscenes))
    {
        // the indicator: the Circle icon, a line circling it as the hold fills
        const float hIcon = 26.0f * k;
        const float cx = xRight - w - 26.0f * k, cy = yTop + hText * 0.5f + k;
        g_hud.DrawIconGlyph(*picons, 'O', cx, cy, hIcon, depth + 200.0f);
        const float r = hIcon * 0.62f;
        g_hud.DrawRing(cx, cy, r + 3.5f * k, r, 1.0f, glm::vec4(0, 0, 0, 80), 0.99f);
        g_hud.DrawRing(cx, cy, r + 3.0f * k, r + 0.5f * k, s.fAck ? 1.0f : s.tHold / T_HOLD, glm::vec4(250, 250, 250, 128), 0.995f);
    }
}

// (test: SLY2N_SKIPCHECK, skipcut.h) true: skip now
void WriteSkipCheckState(const std::string& file)
{
    SW* psw = g_psw;
    std::FILE* pf = psw ? std::fopen(file.c_str(), "w") : nullptr;
    if (!pf) return;
    for (LO* plo : psw->mpcidaplo[0x85])
        std::fprintf(pf, "task %d %d\n", plo->oid, static_cast<TASK*>(plo)->nState);
    if (LO* ppo = PloPoCurrent(psw))
    {
        const glm::vec3 p = PosLoWorld(ppo);
        std::fprintf(pf, "player %d %.1f %.1f %.1f\n", ppo->oid, p.x, p.y, p.z);
    }
    std::fprintf(pf, "cm %d object %d\n", g_cm.nCur, g_cm.ploCur ? g_cm.ploCur->oid : -1);
    std::fprintf(pf, "pause %d %d %d %d scene %d\n", g_gamepause.c78, g_gamepause.c7C, g_gamepause.c80, g_gamepause.c84,
                 IdCutscene() ? 1 : 0);
    int cStack = 0;
    const int idMusic = IdMusicTop(&cStack);
    std::fprintf(pf, "music %d stack %d\n", idMusic, cStack);
    std::map<int, int> mpc;
    for (const auto& up : psw->aploAll)
    {
        LO* plo = up.get();
        if (!FCidDerivedFrom(plo->Cid(), 0x30) || static_cast<ALO*>(plo)->paloParent) continue;
        const glm::vec3 p = PosLoWorld(plo);
        std::fprintf(pf, "obj %d#%d cid 0x%X in %d %.1f %.1f %.1f %s\n", plo->oid, mpc[plo->oid]++, plo->Cid(), plo->fInWorld ? 1 : 0,
                     p.x, p.y, p.z, FCidDerivedFrom(plo->Cid(), 0x39) ? "guard" : "-");
    }
    std::fclose(pf);
}

bool FUpdateSkipCheck(uint64_t id)
{
    static const char* s_sz = std::getenv("SLY2N_SKIPCHECK");
    if (!s_sz) return false;
    static int s_nScene = 0, s_off = 0, s_cAfter = 0, s_cSeen = 0, s_frameStart = -1, s_frameEnd = -1, s_cDump = 0;
    static uint64_t s_idPrev = 0, s_idWatch = 0;
    static bool s_fSkip = false, s_fInit = false;
    static std::string s_file;
    if (!s_fInit)
    {
        s_fInit = true;
        char sz[512] = {}, szMode[16] = {};
        std::sscanf(s_sz, "%d:%d:%d:%511[^:]:%15s", &s_nScene, &s_off, &s_cAfter, sz, szMode);
        s_file = sz;
        s_fSkip = !std::strcmp(szMode, "skip");
    }
    const int frame = g_frameJoy;
    if (id != s_idPrev)
    {
        s_idPrev = id;
        if (id && ++s_cSeen == s_nScene && !s_idWatch) s_frameStart = frame;
    }
    if (!s_idWatch)
    {
        if (s_frameStart < 0 || frame < s_frameStart + s_off) return false;
        if (id == 0)
        {
            std::printf("skipcheck: scene %d over before frame %d\n", s_nScene, s_frameStart + s_off);
            s_frameStart = -1;
            return false;
        }
        s_idWatch = id;
        std::printf("skipcheck: frame %d scene %llu (scene %d of the run, begun at frame %d)\n", frame,
                    static_cast<unsigned long long>(id), s_nScene, s_frameStart);
        return s_fSkip;
    }
    if (s_frameEnd < 0)
    {
        // (the same cutscene in both runs: the scenes that follow with the pad still locked included. A skip's
        // fast-forward ended its scene at its last step, before this frame's: that step is its end)
        static int s_frameEndChain = -1;
        if (s_fSkip && id != s_idWatch && s_frameEndChain < 0 && s_skip.frameStop > s_frameStart && !s_skip.fFast)
            s_frameEndChain = s_skip.frameStop;
        if (FChainScene(&s_idWatch, &s_frameEndChain, id) >= 0) return false;
        s_frameEnd = s_frameEndChain;
        std::printf("skipcheck: scene over at frame %d t %.3f\n", s_frameEnd, g_clock.t);
    }
    if (s_cDump < 2 && frame >= s_frameEnd + s_cAfter + 30 * s_cDump)
    {
        WriteSkipCheckState(s_file + "." + std::to_string(++s_cDump));
        std::printf("skipcheck: state %d written at frame %d\n", s_cDump, frame);
    }
    return false;
}
}  // namespace

bool FCutsceneActive()
{
    return IdCutscene() != 0;
}

uint64_t IdCutsceneNow() { return IdCutscene(); }

uint64_t NewSkipCutScene()
{
    static uint64_t s_id = 0;
    return ++s_id;
}

void NoteScptWaitsForButton() { s_skip.frameWait = g_frameJoy; }
bool FSkipCutWaitsForButton() { return FScptWaitsNow(); }

void UpdateSkipCut(float dtReal, uint16_t grfHeld, uint16_t grfPressed)
{
    if (s_skip.fMaskCircle && !(grfHeld & BTN_Circle) && !s_skip.fFast) s_skip.fMaskCircle = false;
    if (s_skip.fFast) return;
    const uint64_t id = IdCutscene();
    // (the scene after a skipped one, the pad locked all along since: skipped too, FChainScene)
    if (s_skip.frameArm >= 0 && (!FPadStillLocked() || g_frameJoy - s_skip.frameArm > CSTEP_CHAIN)) s_skip.frameArm = -1;
    bool fChainStart = false;
    if (s_skip.idScene != id)
    {
        fChainStart = id && s_skip.frameArm >= 0;
        if (id) s_skip.frameArm = -1;
        if (std::getenv("SLY2N_SKIPPRINT")) std::printf("skipcut: scene %llu at frame %d\n", static_cast<unsigned long long>(id), g_frameJoy);
        s_skip.idScene = id;
        s_skip.fHint = false;
        s_skip.tHint = s_skip.tHold = 0.0f;
        s_skip.fAwaitRelease = (grfHeld & BTN_Circle) && !(grfPressed & BTN_Circle);
        s_skip.grfCarried = grfHeld;
        s_skip.tScene = 0.0f;
    }
    // (PC QoL) a button already held when the scene started shows no hint: only a fresh press does
    s_skip.tScene += dtReal;
    if (s_skip.tScene < 0.25f) s_skip.grfCarried |= grfHeld;
    s_skip.grfCarried &= grfHeld;
    grfPressed &= uint16_t(~s_skip.grfCarried);
    const bool fSkippable = id && !FScptWaitsNow();
    const bool fCheckSkip = FUpdateSkipCheck(id) && fSkippable;   // (test: SLY2N_SKIPCHECK)
    // (tests: SLY2N_SKIPAT=frame: the skip starts at that step, as after the hold)
    static const int s_frameSkipAt = std::getenv("SLY2N_SKIPAT") ? std::atoi(std::getenv("SLY2N_SKIPAT")) : -1;
    bool fStart = FUpdateHold(s_skip, dtReal, grfHeld, grfPressed, fSkippable);
    if (s_frameSkipAt >= 0 && g_frameJoy >= s_frameSkipAt && g_frameJoy < s_frameSkipAt + 1 && fSkippable) fStart = true;
    // (tests: SLY2N_SKIPALL=s: every skippable scene skipped s seconds of real time after it began, through the same
    // acknowledged start as the player's hold: a play-through that skips the cutscenes)
    static const float s_tSkipAll = std::getenv("SLY2N_SKIPALL") ? float(std::atof(std::getenv("SLY2N_SKIPALL"))) : -1.0f;
    if (s_tSkipAll >= 0.0f && fSkippable && s_skip.tScene >= s_tSkipAll) fStart = true;
    // (tests: SLY2N_SKIPHINT=1 shows the hint while a cutscene can be skipped, as after a press: its screenshots)
    static const bool s_fHintAlways = std::getenv("SLY2N_SKIPHINT") != nullptr;
    if (s_fHintAlways && fSkippable) { s_skip.fHint = true; s_skip.tHint = 0.0f; }
    if (std::getenv("SLY2N_SKIPPRINT") && fSkippable && s_skip.fHint)
    {
        static int s_c = 0;
        if (s_c++ % 30 == 0) std::printf("skipcut: hint (hold %.2f)\n", s_skip.tHold);
    }
    // (a skip decided by the player: one frame shows the hint's ring full, so the press is seen taken before the
    // fast-forward's frame (a long scene's takes a moment); it starts at the next frame's update)
    if (s_skip.fAck)
    {
        s_skip.fAck = false;
        fStart = fSkippable && id == s_skip.idAck;
    }
    else if (fStart && !fCheckSkip && s_frameSkipAt < 0)
    {
        s_skip.fAck = true;
        s_skip.idAck = id;
        s_skip.fHint = true;
        return;
    }
    if (fChainStart && fSkippable && !fStart && !fCheckSkip)
    {
        if (std::getenv("SLY2N_SKIPPRINT")) std::printf("skipcut: the following scene skipped too\n");
        fStart = true;
    }
    if (fStart || fCheckSkip) StartFast();
}

bool FSkipCutFastForward() { return s_skip.fFast; }
bool FSkipCutHidesWorld()
{
#ifdef __WIIU__
    return s_skip.fFast && !FAnimatedOverlayNeedsFrame() && !FPhotoCapturePending();
#else
    return false;
#endif
}

bool FSkipCutStep()
{
    if (!s_skip.fFast) return false;
    ++s_skip.cstep;
    const uint64_t id = IdCutscene();
    if (id != s_skip.idScene && id && FPadStillLocked())
    {
        // (another scene took over in this step, the pad still locked: the same cutscene)
        s_skip.idScene = id;
        ++s_skip.cChain;
    }
    if (id != s_skip.idScene || FScptWaitsNow() || cut::FCutsceneSkipStops() || s_skip.cstep >= CSTEP_MAX)
    {
        if (cut::FCutsceneSkipStops() && std::getenv("SLY2N_SKIPPRINT")) std::printf("skipcut: stopped at the cutscene rule's label\n");
        const bool fArm = id != s_skip.idScene && FPadStillLocked();
        StopFast();
        s_skip.frameArm = fArm ? g_frameJoy : -1;   // (the scene over, the pad still locked: a following one is skipped too)
        return false;
    }
    return true;
}

uint16_t GrfSkipCutMask() { return s_skip.fMaskCircle ? uint16_t(BTN_Circle) : uint16_t(0); }

#ifdef __WIIU__
// (talkwiiu.h) a line spoken during play: its text at the bottom, two rows at a time, each pair for its share of the
// line's time; not while the game shows the line itself (the scenes' box 0x373, the binocucom's windows 0x368..0x36A)
void DrawPlaySubtitle(SW* psw)
{
    static int s_id = -1;
    static std::vector<std::string> s_apage;
    static std::vector<float> s_auEnd;   // (where each pair's share of the line ends, 0..1)
    static glm::vec4 s_off;
    static uint32_t s_serial = 0;
    static std::vector<LO*> s_aplo;
    if (!psw || !FPlaySubtitles()) { s_id = -1; return; }
    const int id = CaneWiiU::g_idDialogNow;
    if (id == -1 || FMenuShown() || !g_sndhooks.pfnText) { s_id = -1; return; }
    if (s_serial != psw->serial)
    {
        s_serial = psw->serial;
        s_aplo.clear();
        for (LO* p : AploOfClass(psw, 0x7E))
            if (p->oid == 0x373 || (p->oid >= 0x368 && p->oid <= 0x36A)) s_aplo.push_back(p);
    }
    for (LO* p : s_aplo) if (FScreenObjVisible(p)) return;
    const FONTBRX* pfont = PfontHud();
    const FONTBRX* picons = PfontHudIcons();
    if (!pfont) return;
    const SNDSTREAM* pstream = PstreamFindDialog(id);
    const float size = 21.0f, dy = size * 0.909f;
    if (id != s_id)
    {
        s_id = id;
        s_apage.clear();
        s_auEnd.clear();
        std::string text = g_sndhooks.pfnText(id);
        if (picons) text = StrPromptButtonWords(text, IdTextUsa(id));
        if (text.find_first_not_of(" \n") == std::string::npos) return;
        text = StrWrapped(*pfont, picons, text, size / 51.2f, 520.0f);
        size_t cch = 0;
        for (size_t i = 0; i < text.size();)
        {
            size_t j = text.find('\n', i);
            if (j != std::string::npos) j = text.find('\n', j + 1);
            if (j == std::string::npos) j = text.size();
            s_apage.push_back(text.substr(i, j - i));
            cch += j - i;
            s_auEnd.push_back(float(cch));
            i = j + 1;
        }
        for (float& u : s_auEnd) u /= float(cch);
        const uint32_t rgba = RgbaDialogSpeaker(pstream ? pstream->oidSpeaker : -1);
        for (int i = 0; i < 3; ++i) s_off[i] = std::min(float((rgba >> (8 * i)) & 0xFF) * 0.8f + 110.0f, 240.0f);
        s_off.a = 0.0f;
        static int s_cLog = 0;
        if (s_cLog < 40)
            ++s_cLog, std::printf("talk: line %d, %zu page(s), %.1f s, speaker %d, %s\n", id, s_apage.size(), pstream ? pstream->tLength : 0.0f,
                                  pstream ? pstream->oidSpeaker : -1, pstream && pstream->fNoHeadset == 0 ? "radio" : "not radio");
    }
    if (s_apage.empty()) return;
    const float tLength = pstream && pstream->tLength > 0.0f ? pstream->tLength : 1.0f;
    const float u = CaneWiiU::g_tDialogNow / tLength;
    size_t ipage = 0;
    while (ipage + 1 < s_apage.size() && u >= s_auEnd[ipage]) ++ipage;
    const std::string& page = s_apage[ipage];
    const size_t ich = page.find('\n');
    const std::string arow[2] = {page.substr(0, ich), ich == std::string::npos ? std::string() : page.substr(ich + 1)};
    const int crow = ich == std::string::npos ? 1 : 2;
    const glm::vec2 ui = g_display.uiScale;
    const float yEdge = ui.y < 1.0f ? 224.0f + 224.0f / ui.y : 448.0f;
    const float yTop = yEdge - 22.0f - dy * float(crow);
    const float depth = 16000000.0f;
    float aw[2] = {}, w = 0.0f;
    for (int i = 0; i < crow; ++i) aw[i] = DxText(*pfont, picons, arow[i], size), w = std::max(w, aw[i]);
    g_hud.FillScreenRect(320.0f - w * 0.5f - 9.0f, yTop - 5.0f, 320.0f + w * 0.5f + 9.0f, yTop + dy * float(crow) + 6.0f, glm::vec4(0, 0, 0, 84),
                         depth / 16777216.0f - 1e-4f);
    for (int i = 0; i < crow; ++i)
        g_hud.DrawTextBox(*pfont, picons, arow[i], -aw[i] * 0.5f, (yTop + dy * float(i) - 224.0f) * 1.1f, size, 1.0f, 1.0f, 0.0f, 0.0f, 0, 0, s_off,
                          glm::vec4(1.0f), glm::vec4(0.0f), depth + 100.0f, false);
}
#endif

void DrawSkipCut()
{
    if (s_skip.fFast)
    {
        // (a fast-forward longer than game.cpp's 5 s frame: not shown; but a frame the game captures (an animated
        // overlay's, game.cpp) is the game's own)
        if (!FAnimatedOverlayNeedsFrame() && !FPhotoCapturePending())
        {
            g_hud.Fade(glm::vec4(0, 0, 0, 128));
#ifdef __WIIU__
            // (a ring that fills and starts over while the skipped scene is worked through)
            static int s_c = 0;
            const float g = float(++s_c % 12 + 1) / 12.0f;
            const glm::vec2 ui = g_display.uiScale;
            const float xEdge = ui.x < 1.0f ? 320.0f + 320.0f / ui.x : 640.0f, yEdge = ui.y < 1.0f ? 224.0f + 224.0f / ui.y : 448.0f;
            const float cx = xEdge - 40.0f, cy = yEdge - 36.0f;
            g_hud.DrawRing(cx, cy, 13.0f, 9.0f, 1.0f, glm::vec4(70, 70, 80, 128), 1.0f);   // (the fade is at 1: the top)
            g_hud.DrawRing(cx, cy, 13.0f, 9.0f, g, glm::vec4(230, 230, 230, 128), 1.0f);
#endif
        }
        return;
    }
    DrawHint(s_skip);
}

void ResetMovieSkip()
{
    StopFast();
    s_skipMovie = SKIPCUT{};
    s_skipMovie.fAwaitRelease = true;
}

bool FMovieSkip(GLFWwindow* window, float dtReal)
{
    uint16_t grf = 0;
    float xl, yl, xr, yr;
    bool fPad = false;
    if (window) ReadPcInput(window, &grf, &xl, &yl, &xr, &yr, &fPad);
    static uint16_t s_grfPrev = 0;
    const uint16_t grfPressed = grf & ~s_grfPrev;
    s_grfPrev = grf;
    if (FUpdateHold(s_skipMovie, dtReal, grf, grfPressed, true))
    {
        s_skip.fMaskCircle = true;   // (the game after the movie does not see this Circle)
        return true;
    }
    return false;
}

void DrawMovieSkip() { DrawHint(s_skipMovie); }

void FMovieSkipTest() { s_skip.fMaskCircle = true; }   // (SLY2N_MOVIESKIPAT: what a hold's skip leaves behind)

