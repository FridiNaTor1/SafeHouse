// See debugmenu.h. PC debug tools, not the original game: the actions call the game's own
// functions (the world transition 0x210990, the task start 0x1651D8, the players' enable vt slot 79, the actors'
// teleport slot 38, F9's job end, F6 / F7) and never write the save themselves except where marked "[save]".
#include "debugmenu.h"
#include "game/sly3.h"
#include "game/task3.h"
#include "game/scptgame3.h"
#include "challenge3.h"
#include "debugjobs3.h"
#include "porttext.h"
#include "cheat.h"
#include "debugphys.h"
#include "actioninput.h"
#include "region.h"

#include "activate.h"
#include "actor.h"
#include "brx.h"
#include "clock.h"
#include "cls.h"
#include "cm.h"
#include "cplcy.h"
#include "cmworld.h"
#include "display.h"
#include "frontend.h"
#include "gl.h"
#include "hud.h"
#include "joy.h"
#include "lo.h"
#include "menu.h"
#include "pcinput.h"
#include "pccharacter.h"
#include "pcrc.h"
#include "pcloader.h"
#include "promptglyph.h"
#include "render.h"
#include "po.h"
#include "savedata.h"
#include "screenrt.h"
#include "skipcut.h"
#include "sly.h"
#include "so.h"
#include "step.h"
#include "sw.h"
#include "task.h"
#include "transition.h"
#include "vtnative.h"
#include "worldaccess.h"

#include "sly2_version.h"
#if (defined(_WIN32) || defined(SLY3_ANDROID_SHADERC)) && defined(SLY_RUNTIME_BEHAVIOR)
#include "shader_menu.h"
#endif

#ifndef GLFW_INCLUDE_NONE
#define GLFW_INCLUDE_NONE
#endif
#include <GLFW/glfw3.h>

#include "../platform/controller_family.h"
#include "../platform/debug_freeze.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <iterator>
#include <string>
#include <unordered_map>
#include <vector>

#include "debug_strings.h"
#include "debug_preview.h"
#include "debug_encounters.h"
#include "debug_cast.inc"
#include "debug_guardplay.inc"
#include "debug_swap.h"
#include "debug_props.h"
#include "../platform/touch_panel.h"

extern int g_frameJoy;   // joy.cpp (the step's frame)
bool g_fDebugFreeCam = false;
bool g_fDebugInfinite = false;

const char* PchzPortVersion() { return SLY2_PORT_VERSION; }

std::string StrLocalized(const SW* psw, int id);   // splayer.cpp
float DxTextUi(const FONTBRX& fontBase, const FONTBRX* pfontOther, const std::string& text, float k88);   // splayer.cpp
void DebugUnlockAll(SW* psw);                      // game.cpp (F6)
extern std::unordered_map<int, int> g_mpoidiwrecTask;   // autoplay.cpp / brx.cpp: a filtered-out task's first world

namespace
{
// ------------------------------------------------------------ state
enum PAGEK { PK_Root, PK_Cheats, PK_Episodes, PK_Worlds, PK_Character, PK_Teleport, PK_Jobs, PK_JobList, PK_JobChapters, PK_JobOther, PK_Inspector, PK_Player, PK_Speed, PK_Display,
             PK_FreeCam, PK_Rides, PK_Props, PK_Placed, PK_Threats, PK_SpawnGuard,
             PK_Nearby, PK_PropWorld, PK_PropKind, PK_PropList, PK_Appearance, PK_PlayGuard,
#if (defined(_WIN32) || defined(SLY3_ANDROID_SHADERC)) && defined(SLY_RUNTIME_BEHAVIOR)
             PK_Shaders,
#endif
};
struct PAGE
{
    PAGEK pagek = PK_Root;
    int arg = 0;
    int isel = 0, itop = 0;
};
struct ITEM
{
    LO* preview = nullptr;
    int castKey = -1, propKey = -1, guardKey = -1, swapKey = -1;
    int catalogKey = -1;
    std::string hint;
    std::string label;
    std::string value;          // shown after the label (a toggle's state, "(current)")
    bool fSave = false;         // changes the save (marked "[save]")
    bool fDim = false;          // informational / not available
    std::function<void()> pfn;  // null: nothing to do
    std::function<void(int)> pfnAdjust;   // a slider: left / right step it (-1 / +1) instead of paging
    float fraction = -1.0f;     // the slider's place on its bar, 0..1 (below 0: a choice without a bar)
};

bool s_fOpen = false;
std::vector<PAGE> s_apage;
std::vector<std::function<void(SW*)>> s_apfnDeferred;   // run by the next world step (UpdateDebugTools)
SW* s_psw = nullptr;

// input (the step's buttons before the filter, the window's left stick)
uint16_t s_grfRaw = 0, s_grfRawPrev = 0, s_grfMenuPrev = 0, s_grfMaskRelease = 0;
float s_xStick = 0, s_yStick = 0;
bool s_fF10Prev = false, s_fF11Prev = false;
int s_dirHeld = 0, s_cframeHeld = 0;
double s_xMousePrev = -1, s_yMousePrev = -1;
std::string s_strStatus;   // the last action's result, under the list
int s_cframeStatus = 0;

// tools
bool s_fHudHidden = false;
bool s_fPerf = false;
bool s_fNoclipWant = false;
float s_rSpeed = 1.0f;
// the Free Camera page's freeze camera and the time keys (platform/debug_freeze.h)
using cane::debugmenu::Freeze;
Freeze s_freeze = Freeze::Off;
bool s_fFreezeHave = false;    // (the frozen view taken: at the first frame drawn after it was chosen)
CAMERA s_camFrozen;
cane::debugmenu::FollowAim s_aimFollow;
uint32_t s_serialFreeze = 0;   // (the world it was chosen in: a new world turns it off)
bool s_fTimeFrozen = false;
cane::debugmenu::Note s_note;  // (the short note after a key)
bool s_fF1Prev = false, s_fF8Prev = false;
LO* s_ploNoclip = nullptr;
uint32_t s_serialNoclip = 0;
glm::vec3 s_posNoclip(0.0f);   // the noclip's point: the actor's teleport point (its record less its base offset)
float s_radNoclip = 0.0f;
int s_f1044Saved = 0;          // (the actor's "camera target fixed" flag before the noclip)

constexpr int CROW_SHOWN = 12;
int s_radius = 20;
debugmodel::Preview s_preview;
float s_spin = 0.32f;
int s_heldRow = -1, s_previewTicks = 0;
PAGEK s_heldPage = PK_Root;
std::string TrKit(const std::string& raw) { return debugstrings::translate(raw); }

void Status(const std::string& s)
{
    s_strStatus = s;
    // (an action closes the menu: its answer has to stay long enough to be read)
    if (!s_fOpen && !s.empty()) s_note.show(TrKit(s), "debug menu", 3.0f);
    s_cframeStatus = 240;
    std::printf("debug menu: %s\n", s.c_str());
}

bool FCanOpen()
{
    return s_psw && !g_transition.fPending && g_transition.wipes == WIPES_Idle && !FSkipCutFastForward();
}

void Open()
{
    if (std::getenv("SLY2N_DEBUGMENUPRINT"))
    {
        std::printf("debug3: current %d active %d key %d, dispatch %d\n",
            g_tasks3.pjobCur ? g_tasks3.pjobCur->oid : -1,
            g_tasks3.ptaskActive ? g_tasks3.ptaskActive->oid : -1,
            g_gametasks3.oidJob, g_tasks3.nDispatch);
    }
    s_dirHeld = s_cframeHeld = 0;
    s_preview.reset();
    s_heldRow = -1;
    s_fOpen = true;
    s_apage.assign(1, PAGE{});
    g_fDebugFreeCam = false;   // (the free camera takes the window's input: the menu needs it)
    s_grfMenuPrev = s_grfRaw;  // (the keys that opened it are no presses for the menu)
    s_xMousePrev = s_yMousePrev = -1;
}

// Placement owns the normal debug pause and filtered input. Never dereference
// the previous world's object after a reload, even when its address is reused.
struct Placement {
    ALO* prop = nullptr;
    uint32_t serial = 0;
    bool fresh = false;
    glm::vec3 origin{}, pos{};
    glm::mat3 basis{1.f};
    float yaw = 0, orbit = 0, range = 300;
};
Placement s_edit;
float s_orbitStick = 0, s_zoomStick = 0;

bool Editing(SW* world)
{
    return s_edit.prop && world && world->serial == s_edit.serial &&
           sly3::debugprops::editable(world,s_edit.prop);
}

void EndPlacement(bool commit)
{
    if (!s_edit.prop) return;
    const bool scenery = sly3::debugprops::endEdit(g_psw,s_edit.prop,commit);
    if (!scenery && !commit && Editing(g_psw)) {
        auto* p = s_edit.prop;
        if (s_edit.fresh) RemoveLo(g_psw,p);
        else {
            SetAloRotation(p,s_edit.basis);
            SetAloPos(p,s_edit.origin);
            CheckLoRootNow(g_psw,PloRoot(p));
        }
    }
    s_edit = {};
}

void BeginPlacement(SW* world, ALO* p, bool fresh)
{
    if (!sly3::debugprops::beginEdit(world,p)) return;
    if (!s_fOpen) Open();
    s_edit = {};
    s_edit.prop = p;
    s_edit.serial = world->serial;
    s_edit.fresh = fresh;
    // A donor can start with an identity parent. Follow the actual object
    // transform that SetAloPos updates, not the first record in the rig.
    s_edit.origin = s_edit.pos = sly3::debugprops::editOrigin(p);
    if (auto* xf = PxfRot(p)) s_edit.basis = glm::mat3(xf->matWorld);
    if (auto* player = PloPoCurrent(world)) {
        auto d = s_edit.pos - PosLoWorld(player);
        s_edit.orbit = std::atan2(d.y,d.x) + .65f;
    }
    using namespace sly3::debugprops::detail;
    for (int i = FirstProp; i < total; ++i)
        for (auto* q : state.copies[i])
            if (q == p) s_edit.range = std::max(185.f,models[i].clearance * 4.f);
    if (p->pglobset && std::isfinite(p->pglobset->sRadius))
        s_edit.range = std::max(s_edit.range, std::min(1200.f, p->pglobset->sRadius * 3.f));
    s_grfMenuPrev = s_grfRaw;
    s_preview.reset();
}

void Close()
{
    EndPlacement(false);
    s_fOpen = false;
    s_apage.clear();
    s_preview.reset();
    s_grfMaskRelease = s_grfRaw;   // (whatever is held now reaches the game only once released and pressed again)
}

void Push(PAGEK pagek, int arg = 0)
{
    PAGE p;
    p.pagek = pagek;
    p.arg = arg;
    s_apage.push_back(p);
}

void Defer(std::function<void(SW*)> pfn, bool fClose = true)
{
    const uint32_t serial = s_psw ? s_psw->serial : 0;
    s_apfnDeferred.push_back([serial, fn = std::move(pfn)](SW* psw) {
        if (psw && psw->serial == serial) fn(psw);
    });
    if (fClose) Close();
}

std::string StrOnOff(bool f) { return f ? "On" : "Off"; }

// ------------------------------------------------------------ the free camera, the freeze camera, the time
std::string StrOnOffFc(bool f) { return f ? "On" : "Off"; }

void SetFreeCam(bool fOn)
{
    if (fOn == g_fDebugFreeCam) return;
    g_fDebugFreeCam = fOn;
    // (the free camera starts from the picture: a frozen view too, which it replaces)
    if (fOn && s_freeze != Freeze::Off) s_freeze = Freeze::Off;
    s_note.show(std::string("Free Camera: ") + StrOnOffFc(fOn));
}

void SetFreeze(Freeze freeze)
{
    // (from Off: the view now drawn is the one kept, game.cpp's next frame (ApplyDebugFreezeCam); Fixed <-> Follow
    // keep the place taken)
    if (s_freeze == Freeze::Off || freeze == Freeze::Off) s_fFreezeHave = false;
    if (s_freeze == Freeze::Off) s_serialFreeze = g_psw ? g_psw->serial : 0;
    s_freeze = freeze;
    s_note.show(std::string("Freeze Camera: ") + cane::debugmenu::freezeName(freeze));
}

bool FCanFreezeTime() { return !g_transition.fPending && g_transition.wipes == WIPES_Idle; }

void SetTimeFrozen(bool fFrozen)
{
    if (fFrozen && !FCanFreezeTime()) return;
    s_fTimeFrozen = fFrozen;
    s_note.show(fFrozen ? "Time frozen" : "Time: " + cane::debugmenu::strSpeed(s_rSpeed));
}

void SetSpeed(float r)
{
    s_rSpeed = r;
    s_fTimeFrozen = false;
    s_note.show("Speed " + cane::debugmenu::strSpeed(r));
}

// The game's camera is its own (a cutscene, a conversation's or a scripted camera, the binocucom, the rides and the
// hacking games): the frozen view waits (cplcy.h: the follow policy of the zones and the default one are the gameplay's)
bool FFreezeWaits()
{
    if (FCutsceneActive()) return true;
    const CPLCY* pcplcy = g_cm.ccpr > 0 ? g_cm.acpr[0].pcplcy : nullptr;
    return pcplcy && pcplcy != &g_cmpolicies.cpfollow && pcplcy != &g_cmpolicies.cpdefault;
}

// ------------------------------------------------------------ names
const char* PchzCharacter(const LO* plo)
{
    if (FIsLoDerivedFrom(plo, sly3::CID_JT)) return "Sly";
    if (FIsLoDerivedFrom(plo, sly3::CID_GURU)) return "Guru";
    if (FIsLoDerivedFrom(plo, sly3::CID_PANDA_KING)) return "Panda King";
    if (FIsLoDerivedFrom(plo, sly3::CID_PENELOPE)) return "Penelope";
    if (FIsLoDerivedFrom(plo, sly3::CID_CARMELITA)) return "Carmelita";
    if (FIsLoDerivedFrom(plo, 0x57)) return "Dimitri";
    if (FIsLoDerivedFrom(plo, S3CID(0x37))) return "Bentley";
    if (FIsLoDerivedFrom(plo, S3CID(0x36))) return "Murray";
    if (FIsLoDerivedFrom(plo, S3CID(0x46))) return "Safe house";
    return nullptr;
}

std::string StrPlayer(LO* plo)
{
    if (!plo) return "None";
    if (FPcRcObject(plo)) return "RC helicopter";
    if (const char* name = PchzCharacter(plo)) return name;
    switch (plo->Cid()) {
    case 0x44: return "Turret";
    case 0x48: case 0x4f: return "Vault";
    case 0x49: case 0x4a: return "Hacking";
    case 0x51: return "Truck";
    case 0x52: return "Biplane";
    case 0x53: return "Boat";
    case 0x55: return "RC car";
    case 0x56: return "Grapple-Cam";
    case 0x58: return "Pirate ship";
    }
    return FIsLoDerivedFrom(plo,sly3::CID_GUARD) ? "Patrol guard" : "Player";
}

std::string StrWorldName(int iwrec)
{
    if (iwrec < 0 || iwrec >= sly3::CWORLD) return "World";
    const std::string id = g_disc.SzWorldElf(iwrec);
    static constexpr struct { const char *key, *name; } places[] = {
        {"dvd_menu","Main menu"}, {"i_trainer","Hazard Room"},
        {"v_ext","Venice"}, {"v_canal","Grand Canal"}, {"v_interpol","Police station"},
        {"v_apt","Venice apartment"}, {"v_gauntlet","Venice gauntlet"},
        {"o_ext","Outback"}, {"o_arena","Arena"}, {"o_bar","Lemonade bar"},
        {"o_cave_a","Mine A"}, {"o_cave_b","Mine B"}, {"o_cave_murray","Murray's cave"},
        {"o_quarry","Quarry"}, {"h_ext","Holland"}, {"h_hotel","Hotel"},
        {"h_hangar_a","Hangar A"}, {"h_hangar_b","Hangar B"}, {"h_hangar_c","Hangar C"},
        {"h_dogfight","Air battle"}, {"h_sewer","Sewers"}, {"h_hack","Hacking"},
        {"c_ext","China"}, {"c_apt","China apartment"}, {"c_intro","China intro"},
        {"c_flashback","Flashback"}, {"c_forest","Bamboo forest"},
        {"c_hall_a","Hall A"}, {"c_hall_b","Hall B"}, {"c_tilt_hall","Tilting hall"},
        {"p_ext","Blood Bath Bay"}, {"p_at_sea","Open sea"}, {"p_dive","Diving"},
        {"p_island_map","Island map"}, {"m_ext","Kaine Island"}, {"m_vault","Cooper Vault"},
        {"m_underwater","Underwater"}, {"m_gauntlet","Cooper gauntlet"}, {"m_boss","Dr. M"}
    };
    for (const auto& place : places) if (place.key == id) return place.name;
    return id.empty() ? "World" : id;
}

std::string StrEpisodeName(int iep)
{
    if (iep == sly3::EP_Isle) return "Kaine Island";
    if (iep == sly3::EP_Trainer) return "Hazard Room";
    return sly3::SzEpisode(iep);
}

// ------------------------------------------------------------ actions
void TeleportPlayer(SW* psw, LO* plodest)
{
    LO* pcur = PloPoCurrent(psw);
    if (!pcur || !plodest || !FIsLoDerivedFrom(pcur, S3CID(0x30))) return;
    TeleportActor(pcur, plodest);
    if (s_ploNoclip == pcur)
    {
        // (the noclip continues from there)
        if (FIsLoDerivedFrom(plodest, S3CID(0x30))) s_posNoclip = PosAloCenter(static_cast<ALO*>(plodest));
        else s_posNoclip = PosLoWorld(plodest);
    }
    CutCm(&g_cm);
    Status(TrKit("Teleport") + "   " + StrPlayer(pcur));
}

// ------------------------------------------------------------ noclip
glm::mat3 MatHeading(float rad)
{
    const float c = std::cos(rad), s = std::sin(rad);
    return glm::mat3(glm::vec3(c, s, 0.0f), glm::vec3(-s, c, 0.0f), glm::vec3(0.0f, 0.0f, 1.0f));
}

void PlaceNoclip(LO* plo)
{
    ALO* palo = static_cast<ALO*>(plo);
    const glm::mat3 mat = MatHeading(s_radNoclip);
    if (STEP* pstep = PstepFromLo(plo))
    {
        // as the actors' teleport (TeleportActor, slot 38): slot 29 at the point less the base offset, slot 30
        const glm::vec3 vecBase(pstep->vecBase);
        SetStepPos(pstep, s_posNoclip - mat * vecBase);
        SetStepRotation(pstep, mat);
        pstep->pxpFloor = nullptr;
        if (ACTOR* pa = PactorFromLo(plo))
        {
            pa->safe.c = 0;
            pa->posCmTarget = glm::vec4(s_posNoclip + glm::vec3(0, 0, 1) * pa->sHeight, 2.0f);
        }
    }
    else
    {
        SetAloPos(palo, s_posNoclip);
        SetAloRotation(palo, mat);
    }
    SetAloVelocityTo(palo, glm::vec3(0.0f));
    SetAloAngVelocityTo(palo, glm::vec3(0.0f));
}

void BeginNoclip(SW* psw)
{
    LO* plo = PloPoCurrent(psw);
    if (!plo || !FIsLoDerivedFrom(plo, S3CID(0x30)) || FIsLoDerivedFrom(plo, S3CID(0x46)))
    {
        Status("noclip: no player to fly");
        s_fNoclipWant = false;
        return;
    }
    ALO* palo = static_cast<ALO*>(plo);
    s_ploNoclip = plo;
    s_serialNoclip = psw->serial;
    const XF* pxf = PxfPos(palo);
    const glm::mat4 m = pxf ? pxf->matWorld : MatWorldOfAlo(palo);
    STEP* pstep = PstepFromLo(plo);
    s_posNoclip = glm::vec3(m * glm::vec4(pstep ? glm::vec3(pstep->vecBase) : glm::vec3(0.0f), 1.0f));
    s_radNoclip = pstep ? RadStepHeading(pstep) : std::atan2(m[0].y, m[0].x);
    // the camera follows the flight: the actor's camera target fixed at the point (+0x1044, as the scripted events
    // 0x161 do), else its focus stays near the floor it left
    if (ACTOR* pa = PactorFromLo(plo))
    {
        s_f1044Saved = pa->f1044;
        pa->f1044 = 1;
    }
    Status("noclip on: " + StrPlayer(plo));
}

void EndNoclip(SW* psw, bool fWorldGone)
{
    LO* plo = s_ploNoclip;
    s_ploNoclip = nullptr;
    if (!fWorldGone && plo && psw)
    {
        ALO* palo = static_cast<ALO*>(plo);
        SetAloVelocityTo(palo, glm::vec3(0.0f));
        SetAloAngVelocityTo(palo, glm::vec3(0.0f));
        if (STEP* pstep = PstepFromLo(plo)) pstep->pxpFloor = nullptr;
        if (ACTOR* pa = PactorFromLo(plo)) pa->f1044 = s_f1044Saved;
        Status("noclip off: " + StrPlayer(plo) + " back to normal physics");
    }
}

void StepNoclip(SW* psw)
{
    LO* plo = s_ploNoclip;
    const JOYPS2& j = JoyFor(2);
    const float dt = g_clock.dt40 > 0.0f ? g_clock.dt40 : 1.0f / 60.0f;
    // (JOYPS2's buttons are in the game's layout: the libpad bits byte-swapped)
    using sly2actions::Action;
    const bool advanced = sly2actions::Active();
    auto held = [&](Action action, uint32_t grfLibpad) {
        return advanced ? sly2actions::Held(action) : (j.grfbtn & GrfbtnPs2FromLibpad(grfLibpad)) != 0;
    };
    float speed = 1100.0f;
    if (held(Action::NoclipFast, BTN_R1)) speed *= 4.0f;
    if (held(Action::NoclipSlow, BTN_L1)) speed *= 0.25f;
    // the stick moves level, relative to the camera's heading; the buttons up and down
    glm::vec3 fwd(g_cm.mat[0].x, g_cm.mat[0].y, 0.0f);
    if (glm::length(fwd) < 1e-3f) fwd = glm::vec3(g_cm.mat[2].x, g_cm.mat[2].y, 0.0f);   // (looking straight down)
    fwd = glm::length(fwd) > 1e-6f ? glm::normalize(fwd) : glm::vec3(1, 0, 0);
    const glm::vec3 left(-fwd.y, fwd.x, 0.0f);
    glm::vec3 v = fwd * j.y - left * j.x;
    float dz = 0.0f;
    if (held(Action::NoclipAscend, BTN_Cross | BTN_R2)) dz += 1.0f;
    if (held(Action::NoclipDescend, BTN_Circle | BTN_L2)) dz -= 1.0f;
    v.z += dz;
    if (glm::length(v) > 1.0f) v = glm::normalize(v);
    s_posNoclip += v * speed * dt;
    if (std::fabs(v.x) + std::fabs(v.y) > 0.05f) s_radNoclip = std::atan2(v.y, v.x);
    PlaceNoclip(plo);
    CheatRefillPlayers(psw);   // (the hazards flown through do not end the flight)
    if (static const bool s_fPrint = std::getenv("SLY2N_DEBUGMENUPRINT") != nullptr; s_fPrint)
    {
        const glm::vec3 c = PosAloCenter(static_cast<ALO*>(plo));
        std::printf("noclip t %.2f point %.0f %.0f %.0f center %.0f %.0f %.0f stick %.2f %.2f btn 0x%X cam %.2f %.2f %.2f\n", g_clock.t,
                    s_posNoclip.x, s_posNoclip.y, s_posNoclip.z, c.x, c.y, c.z, j.x, j.y, j.grfbtn, fwd.x, fwd.y, fwd.z);
    }
}

// ------------------------------------------------------------ the pages
// the sliders' stops (the original's values marked 1x)
const float s_agGravity[] = {0.1f, 0.17f, 0.25f, 0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 2.0f, 3.0f, 5.0f};
const float s_asScale[] = {0.05f, 0.1f, 0.2f, 0.33f, 0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 2.0f, 3.0f, 5.0f, 10.0f, 25.0f};

template <size_t N>
int IStop(const float (&ag)[N], float g)
{
    int ibest = 0;
    for (int i = 0; i < int(N); ++i)
        if (std::fabs(std::log(ag[i] / g)) < std::fabs(std::log(ag[ibest] / g))) ibest = i;
    return ibest;
}

std::string StrTimes(float g)
{
    char ach[24];
    std::snprintf(ach, sizeof ach, "%gx", g);
    return ach;
}

// the value's stop as a place on the bar
template <size_t N>
float FractionStop(const float (&ag)[N], float g) { return float(IStop(ag, g)) / float(N - 1); }

template <size_t N>
float GStep(const float (&ag)[N], float g, int dir) { return ag[std::clamp(IStop(ag, g) + dir, 0, int(N) - 1)]; }

std::string StrButtons(const uint32_t* an, int c)
{
    std::string s;
    for (int i = 0; i < c; ++i)
    {
        if (i) s += " ";
        switch (an[i])
        {
        case 0x8000: s += "Left"; break;
        case 0x4000: s += "Down"; break;
        case 0x2000: s += "Right"; break;
        case 0x1000: s += "Up"; break;
        case 0x0008: s += "R1"; break;
        case 0x0004: s += "L1"; break;
        case 0x0002: s += "R2"; break;
        case 0x0001: s += "L2"; break;
        default: s += "?"; break;
        }
    }
    return s;
}

// Map challenges and two-player games by BOTH references. Many challenges
// share a campaign job, so a job ID alone would borrow an unrelated title.
LO* PloDebugChallenge(SW* psw, const JOB3* job)
{
    if (!psw || !job || !job->ptaskFirst) return nullptr;
    for (LO* node : psw->mpcidaplo[0xAA])
        if (node && int(node->U32Field3(0, 0x48, -1)) == job->oid &&
            int(node->U32Field3(0, 0x5C, -1)) == job->ptaskFirst->oid)
            return node;
    return nullptr;
}

int IdDebugOption(const LO* object, int id)
{
    if (object)
        for (const OPT& opt : object->aopt)
            if (opt.eopid == id && !opt.aval.empty()) return opt.aval.front().n;
    return -1;
}

// Sly 3's MISSION name (the same EOPID 1370 as the job help screen).
// Read it from this world, including the selected language and optional text mods.
int IdDebugJobName(const JOB3* job)
{
    return job ? IdDebugOption(job->plo, 1370) : -1;
}

std::string StrDebugJobName(SW* psw, const JOB3* job)
{
    if (!job) return "No active job";
    int id = IdDebugJobName(job);
    if (id < 0) id = IdDebugOption(PloDebugChallenge(psw, job), 1430);
    std::string name = id >= 0 ? StrLocalized(psw, id) : "";
    for (char& ch : name) if (ch == '\r' || ch == '\n' || ch == '\t') ch = ' ';
    if (!name.empty()) return name;
    // The Hazard Room lessons have no mission title. Use their own progress key.
    name = StrProgressKey(job->akeyDoneBool);
    if (const auto end = name.rfind('.'); end != std::string::npos) name.resize(end);
    if (name.size() > 3 && name.front() == 'm' && name[2] == '_') name.erase(0, 3);
    for (char& ch : name) if (ch == '_') ch = ' ';
    if (!name.empty()) name.front() = char(std::toupper(static_cast<unsigned char>(name.front())));
    return name.empty() ? "Internal mission " + std::to_string(job->oid) : name;
}

int IwDebugStart(const TASK3* task)
{
    if (task->iworld >= 0) return task->iworld;
    const auto it = g_mpoidiwrecTask.find(task->oid);
    return it != g_mpoidiwrecTask.end() ? it->second : g_transition.iwrecCur;
}

// The replay codes do not all refer to jobs. 1825..1840 point to the
// briefing exits (three per episode, four in China). They have no mission
// title. Use their real episode title and the briefing's ordinal. The last
// eight codes are the starting tasks of the Isle jobs and do have names.
std::string StrReplayLabel(SW* psw, int task)
{
    if (task >= 1825 && task <= 1840)
    {
        static constexpr int first[] = {1825, 1828, 1831, 1834, 1838};
        static const char* const briefing[] = {
            "Briefing", "Briefing", "Briefing", "Besprechung", "Informe", "Briefing",
            "Instruções", "Briefing", "Ohjeistus", "Orientering", "Genomgång"
        };
        int ep = 0;
        while (ep + 1 < int(std::size(first)) && task >= first[ep + 1]) ++ep;
        const int lang = LangText();
        const int id = IdText(164 + ep);
        std::string title = StrLocalized(psw, id);
        if (title.empty()) title = StrEpisodeName(sly3::EP_Venice + ep);
        return title + "  /  " + StrToGameText(briefing[lang >= 0 && lang < int(std::size(briefing)) ? lang : 0])
               + " " + std::to_string(task - first[ep] + 1);
    }
    for (const auto& job : debugjobs3::jobs)
    {
        if (job.first != task) continue;
        if (const JOB3* live = PjobFind3(job.oid)) return StrDebugJobName(psw, live);
        const auto& labels = debugjobs3::labels();
        if (const auto it = labels.find(job.id()); it != labels.end()) return it->second;
    }
    return "Kaine Island  /  Replay " + std::to_string(task - 1840);
}

#if (defined(_WIN32) || defined(SLY3_ANDROID_SHADERC)) && defined(SLY_RUNTIME_BEHAVIOR)
std::string ShaderTitle(const std::string& id)
{
    // Match the pause menu's literal text. A name such as "Moon & Mist"
    // must not switch the debug font to the controller icon atlas.
    std::string result;
    for (char c : StrToGameText(slyforge::packs::browser.library.displayTitle(id))) {
        if (c=='&') result+='&';
        result+=c;
    }
    return result;
}
#endif

std::vector<ITEM> AitemPage(const PAGE& page, std::string* pstrTitle)
{
    std::vector<ITEM> a;
    SW* psw = s_psw;
    auto item = [&](const std::string& label, std::function<void()> pfn, const std::string& value = "", bool fSave = false) {
        ITEM it;
        it.label = label;
        it.value = value;
        it.fSave = fSave;
        it.pfn = std::move(pfn);
        a.push_back(std::move(it));
        return &a.back();
    };
    switch (page.pagek)
    {
    case PK_Root:
        *pstrTitle = "Field kit";
        // Keep the controller paths to Character, Jobs and Cheats stable for replays.
        item("Maps", [] { Push(PK_Episodes); }, StrWorldName(g_transition.iwrecCur));
        item("Characters", [] { Push(PK_Character); }, StrPlayer(PloPoCurrent(psw)))->preview = PloPoCurrent(psw);
        item("Vehicles", [] { Push(PK_Rides); });
        item("Guards", [] { Push(PK_Threats); }, debug_encounters::paused() ? "Paused" : "");
        item("Props", [] { Push(PK_Props); }, std::to_string(sly3::debugprops::count(psw)));
        item("Jobs", [] { Push(PK_Jobs); }, StrDebugJobName(psw, PjobDebugCurrent3()));
        item("Player", [] { Push(PK_Player); })->preview = PloPoCurrent(psw);
        item("Time and light", [] { Push(PK_Speed); }, s_fTimeFrozen ? std::string("Paused") : cane::debugmenu::strSpeed(s_rSpeed));
        item("Free Camera", [] { Push(PK_FreeCam); }, StrOnOff(g_fDebugFreeCam));
        item("Display", [] { Push(PK_Display); });
        item("Cheat Codes", [] { Push(PK_Cheats); });
        item("Teleport", [] { Push(PK_Teleport); });
        item("Noclip", [] {
            s_fNoclipWant = !s_fNoclipWant;
            if (s_fNoclipWant) Close();
        }, StrOnOff(s_fNoclipWant));
        item("World info", [] { Push(PK_Inspector); }, StrWorldName(g_transition.iwrecCur));
#if (defined(_WIN32) || defined(SLY3_ANDROID_SHADERC)) && defined(SLY_RUNTIME_BEHAVIOR)
        if (slyforge::packs::browser.available()) {
            const auto& text=slyforge::packs::uiText();
            item(std::string(text.shaders)+"...", [] {
                slyforge::packs::browser.scan();
                Push(PK_Shaders);
            }, slyforge::packs::browser.active.empty()?text.off:ShaderTitle(slyforge::packs::browser.active));
        }
#endif
        item("Reset World", [psw] {
            const int iwrec = g_transition.iwrecCur;
            if (iwrec < 0) return;
            RequestWorldWarp(psw, iwrec, sly3::POINT_DEFAULT, -1);
            Status("reset: world " + std::to_string(iwrec) + " reloaded at its entrance");
            Close();
        }, StrWorldName(g_transition.iwrecCur));
        item("Close", [] { Close(); });
        break;
    case PK_Inspector:
    {
        *pstrTitle = "World info";
        auto info = [&](const std::string& key, const std::string& value) { item(key, nullptr, value)->fDim = true; };
        info("World", StrWorldName(g_transition.iwrecCur));
        info("Episode", StrEpisodeName(g_disc.IepisodeOfWorld(g_transition.iwrecCur)));
        if (LO* player = PloPoCurrent(psw))
        {
            info("Player", StrPlayer(player));
            const glm::vec3 pos = PosLoWorld(player);
            char xyz[80];
            std::snprintf(xyz, sizeof xyz, "%.1f   %.1f   %.1f", pos.x, pos.y, pos.z);
            info("Position", xyz);
        }
        info("Job", StrDebugJobName(psw, PjobDebugCurrent3()));
        if (const TASK3* task = g_tasks3.ptaskActive) info("Active task", std::to_string(task->oid));
        if (const TASK3* checkpoint = g_tasks3.ptaskCur) info("Checkpoint", std::to_string(checkpoint->oid));
        info("Language", SzLanguage(LangText()));
        info("Build", PchzPortVersion());
        break;
    }
    case PK_Cheats:
        *pstrTitle = "Cheat Codes (pause or episode menu)";
        for (int i = 0; i < CCheatCodes(); ++i)
        {
            const CHEATDESC d = CheatCodeDesc(i);
            const std::string name = d.oidReplayTask < 0 ? d.pchzName : StrReplayLabel(psw, d.oidReplayTask);
            item(name, [i, name] { Defer([i, name](SW* p) {
                if (const char* error = RunCheatCode(p, i)) Status(error);
                else Status("Cheat: " + name);
                s_note.show(s_strStatus);
            }); },
                 StrButtons(d.an, 6) + (i == IcheatLast() ? "  (last)" : ""), d.fSave);
        }
        break;
    case PK_Episodes:
        *pstrTitle = "Maps";
        for (int iep = sly3::EP_Intro; iep < sly3::EP_Max; ++iep)
            item(StrEpisodeName(iep) + "...", [iep] { Push(PK_Worlds, iep); },
                 iep == g_disc.IepisodeOfWorld(g_transition.iwrecCur) ? "(current)" : "");
        break;
    case PK_Worlds:
    {
        *pstrTitle = StrEpisodeName(page.arg);
        // (Sly 3's 40 worlds by their episode, 0x2EDF10; the Intro's page also lists the game menu and the
        // MultiPlayer worlds)
        for (int i = 0; i < sly3::CWORLD; ++i)
        {
            const int iep = g_disc.IepisodeOfWorld(i);
            if (iep != page.arg && !(page.arg == sly3::EP_Intro && iep == sly3::EP_MultiPlayer)) continue;
            const bool fFile = g_disc.FkWorld(i).cb != 0;
            ITEM* pit = item(StrWorldName(i), fFile ? std::function<void()>([psw, i] {
                RequestWorldWarp(psw, i, sly3::POINT_DEFAULT, -1);
                Status("warp: world " + std::to_string(i) + " " + StrWorldName(i));
                Close();
            }) : std::function<void()>(), i == g_transition.iwrecCur ? "Current" : "");
            pit->fDim = !fFile;
        }
        break;
    }
    case PK_Character:
    {
        *pstrTitle = "Characters";
        if (debug_guardplay::active(psw)) {
            item("Return to player", [] {
                Defer([](SW* p) { Status(debug_guardplay::select(p,-1)); });
            });
            break;
        }
        const bool busy = sly3::debugprops::driving(psw) || sly3::debugprops::pending(psw);
        if (busy) item("Return to your character first", [] { Push(PK_Rides); });
        for (const auto& entry : debugcast::list(psw)) {
            const int key = entry.index;
            auto* row = item(entry.name, [key] {
                Defer([key](SW* p) {
                    if (sly3::debugprops::driving(p) || sly3::debugprops::pending(p)) {
                        Status("Return to your character first");
                        return;
                    }
                    Status(debugcast::select(p,key));
                });
            }, entry.value);
            row->preview = entry.preview;
            row->hint = entry.description;
            row->castKey = key;
            if (!entry.enabled || busy) { row->pfn = nullptr; row->fDim = true; }
        }
        if (!busy) {
            item("Appearance", [] { Push(PK_Appearance); })->hint = "Keep your current abilities";
            item("Play as guard", [] { Push(PK_PlayGuard); });
        }
        break;
    }
    case PK_Appearance:
    {
        *pstrTitle = "Appearance";
        for (const auto& entry : debugswap::list(psw)) {
            auto* row = item(entry.name, [key=entry.index] {
                Defer([key](SW* p) { Status(debugswap::select(p,key)); });
            }, entry.value);
            row->preview = entry.preview;
            row->hint = entry.description;
            row->swapKey = entry.index;
            if (!entry.enabled) { row->pfn = nullptr; row->fDim = true; }
        }
        if (a.empty()) item("Not available",nullptr)->fDim = true;
        break;
    }
    case PK_Nearby:
    {
        using namespace sly3::debugprops;
        *pstrTitle = "Nearby props";
        if (int n = changedCount(psw))
            item("Restore moved props", [] {
                Defer([](SW* p) { restoreWorld(p); });
            }, std::to_string(n));
        for (const auto& entry : nearby(psw)) {
            auto* row = item(entry.name, [psw,p=entry.prop] { BeginPlacement(psw,p,false); },
                             std::to_string((entry.distance + 50)/100) + " m");
            row->preview = entry.prop;
            row->hint = entry.changed ? "Active" : "Move";
        }
        if (a.empty()) item("Not available", nullptr)->fDim = true;
        break;
    }
    case PK_Placed:
    {
        *pstrTitle = "Placed props";
        using namespace sly3::debugprops::detail;
        if (sync(psw)) for (int i = FirstProp; i < total; ++i) {
            int slot = 0;
            for (auto* p : state.copies[i]) {
                ++slot;
                if (!sly3::debugprops::editable(psw,p)) continue;
                auto* row = item(models[i].name,[psw,p] { BeginPlacement(psw,p,false); },std::to_string(slot));
                row->preview = p;
                row->hint = "Move";
            }
        }
        if (a.empty()) item("Not available", nullptr)->fDim = true;
        break;
    }
    case PK_Props:
    {
        *pstrTitle = "Props";
        const int count = sly3::debugprops::count(psw);
        item("New prop", [] { Push(PK_PropWorld); }, std::to_string(count) + " / 12")->hint = "Locations";
        item("Nearby props", [] { Push(PK_Nearby); })->hint = "Move nearby props";
        auto* placed = item("Placed props", [] { Push(PK_Placed); }, std::to_string(count));
        placed->hint = "Move";
        if (!count) { placed->fDim = true; placed->pfn = nullptr; }
        auto* clear = item("Clear placed props", [] {
            Defer([](SW* p) { if (const char* msg = sly3::debugprops::clear(p)) Status(msg); });
        }, std::to_string(count));
        if (!count) { clear->fDim = true; clear->pfn = nullptr; }
        break;
    }
    case PK_PropWorld:
    {
        using namespace sly3::debugprops::detail;
        *pstrTitle = "Locations";
        // Browsing locations must not start loading every world on a phone.
        std::array<int, sly3::CWORLD> counts{};
        for (int i = FirstProp; i < total; ++i) ++counts[models[i].world];
        auto add = [&](int w) {
            if (w < 0 || w >= sly3::CWORLD || !counts[w] || !g_disc.FkWorld(w).cb) return;
            auto* row = item(StrWorldName(w), [w] { Push(PK_PropKind,w); }, std::to_string(counts[w]));
            row->catalogKey = w;
        };
        add(g_transition.iwrecCur);
        for (int w = 0; w < sly3::CWORLD; ++w) if (w != g_transition.iwrecCur) add(w);
        if (a.empty()) item("Not available",nullptr)->fDim = true;
        break;
    }
    case PK_PropKind:
    {
        using namespace sly3::debugprops::detail;
        *pstrTitle = StrWorldName(page.arg);
        for (int k = 0; k < kindCount; ++k) {
            int n = 0;
            for (int i = FirstProp; i < total; ++i)
                if (models[i].world == page.arg && int(models[i].kind) == k) ++n;
            if (!n) continue;
            auto* row = item(kindNames[k], [key = page.arg * kindCount + k] {
                Push(PK_PropList,key);
            }, std::to_string(n));
            row->catalogKey = k;
        }
        break;
    }
    case PK_Rides:
    case PK_PropList:
    {
        using namespace sly3::debugprops::detail;
        const bool vehicles = page.pagek == PK_Rides;
        *pstrTitle = vehicles ? "Vehicles" : kindNames[page.arg % kindCount];
        if (vehicles && debug_guardplay::active(psw)) {
            item("Return to player", [] { Defer([](SW* p) { Status(debug_guardplay::select(p,-1)); }); });
            break;
        }
        for (const auto& entry : sly3::debugprops::list(psw,vehicles,page.arg)) {
            const int id = entry.id;
            auto* row = item(entry.name, [id] {
                Defer([id](SW* p) {
                    if (const char* msg = sly3::debugprops::spawn(p,id)) Status(msg);
                });
            }, entry.active ? "Active" : "");
            row->preview = entry.preview;
            row->propKey = id;
            row->hint = vehicles ? (entry.active ? "Return to player" : "Spawn and control") : "Place in front";
            if (vehicles && !entry.active) {
                if (id == sly3::debugprops::detail::Helicopter) row->hint = "Cross bomb / Circle hook";
                if (id == sly3::debugprops::detail::Plane || id == sly3::debugprops::detail::Car) row->hint = "R1 fire";
            }
        }
        break;
    }
    case PK_Threats:
    {
        *pstrTitle = "Guards";
        const int n = debug_encounters::nearby(psw,s_radius);
        auto* defeat = item("Defeat nearby enemies", [] {
            Defer([radius=s_radius](SW* p) {
                const int done = debug_encounters::defeat(p, radius);
                Status(TrKit("Defeated") + "   " + std::to_string(done));
            });
        }, std::to_string(n));
        defeat->hint = "Nearby patrols";
        if (!n) { defeat->fDim = true; defeat->pfn = nullptr; }
        auto* reach = item("Radius", [] { s_radius = 20; }, std::to_string(s_radius) + " m");
        reach->fraction = float(s_radius - 5) / 95.0f;
        reach->pfnAdjust = [](int dir) {
            s_radius = std::clamp(s_radius + 5*dir, 5, 100);
        };
        item(debug_encounters::paused() ? "Resume spawning" : "Pause spawning", [] {
            debug_encounters::pause(!debug_encounters::paused());
        }, debug_encounters::paused() ? "Paused" : "Active")->hint = "Ambient patrols";
        item("Spawn guard", [] { Push(PK_SpawnGuard); });
        item("Bosses", [] { Push(PK_SpawnGuard, 1); });
        if (debug_guardplay::active(psw))
            item("Return to player", [] { Defer([](SW* p) { Status(debug_guardplay::select(p,-1)); }); });
        else if (!sly3::debugprops::driving(psw) && !sly3::debugprops::pending(psw))
            item("Play as guard", [] { Push(PK_PlayGuard); });
        break;
    }
    case PK_PlayGuard:
    case PK_SpawnGuard:
    {
        const bool play = page.pagek == PK_PlayGuard;
        *pstrTitle = play ? "Play as guard" : page.arg ? "Bosses" : "Spawn guard";
        for (const auto& entry : debug_encounters::guards(psw)) {
            if (entry.boss != (page.arg != 0)) continue;
            if (play && !debug_guardplay::eligible(entry)) continue;
            auto* row = item(entry.name, [key=entry.key,play] {
                Defer([key,play](SW* p) {
                    if (play) Status(debug_guardplay::select(p,key));
                    else Status(debug_encounters::request(p,key));
                });
            }, StrWorldName(entry.world));
            row->guardKey = entry.key;
            row->preview = entry.preview;
            row->hint = play ? "Play as guard" : "Place in front";
        }
        if (a.empty()) item("Not available", nullptr)->fDim = true;
        break;
    }
    case PK_Teleport:
    {
        *pstrTitle = "Teleport";
        for (CID cid : {S3CID(0x2A), S3CID(0x29)})
            for (LO* plo : AploOfClass(psw, cid))
            {
                const glm::vec3 pos = PosLoWorld(plo);
                char ach[64];
                std::snprintf(ach, sizeof ach, "%.0f %.0f %.0f", pos.x, pos.y, pos.z);
                item(TrKit(cid == S3CID(0x2A) ? "Checkpoint" : "Teleport") + " " + std::to_string(a.size()+1),
                     [plo] { Defer([plo](SW* p) { TeleportPlayer(p, plo); }); }, ach);
            }
        if (a.empty())
        {
            ITEM* pit = item("No checkpoints", nullptr);
            pit->fDim = true;
        }
        break;
    }
    case PK_Jobs:
    {
        const JOB3* current = PjobDebugCurrent3();
        *pstrTitle = current ? "Jobs  /  " + StrDebugJobName(psw, current) : "Jobs";
        if (const char* reason = SzDebugSkipBlocked3())
            item("Skip Current Job", nullptr, reason)->fDim = true;
        else
            item("Skip Current Job", [oid = current->oid] {
                Defer([oid](SW*) {
                    const JOB3* now = PjobDebugCurrent3();
                    const bool skipped = now && now->oid == oid && FDebugCompleteJob();
                    Status(skipped ? "Job skipped" : "Job changed or already ending");
                    s_note.show(s_strStatus);
                });
            }, "F9", true);
        if (FChallengeRunning3())
        {
            item("Start a Job...", nullptr, "Replay or challenge")->fDim = true;
            break;
        }
        bool local = false, extra = false;
        for (const auto& job : g_tasks3.ajob)
        {
            if (!job->ptaskFirst || !job->ptaskLast || job->ptaskFirst->pjob != job.get()) continue;
            if (IdDebugJobName(job.get()) >= 0) local = true;
            else extra = true;
        }
        if (local) item("Start a Job...", [] { Push(PK_JobList); }, StrWorldName(g_transition.iwrecCur));
        if (!debugjobs3::labels().empty()) item("All Episodes...", [] { Push(PK_JobChapters); });
        if (current && current->ptaskFirst && current->nEnd == 0)
        {
            const TASK3* first = current->ptaskFirst;
            item("Restart Current Job", [psw, world = IwDebugStart(first), task = first->oid] {
                RequestTaskStart(psw, world, task);
                Close();
            }, "", true);
        }
        if (extra) item("Other Missions...", [] { Push(PK_JobOther); }, StrWorldName(g_transition.iwrecCur));
        break;
    }
    case PK_JobChapters:
    {
        *pstrTitle = "Jobs  /  All Episodes";
        for (int hub : debugjobs3::hubs)
        {
            int count = 0;
            for (const auto& job : debugjobs3::jobs)
                if (job.hub == hub && debugjobs3::labels().count(job.id())) ++count;
            if (!count) continue;
            const int ep = g_disc.IepisodeOfWorld(hub);
            const int id = IdText(164 + ep - sly3::EP_Venice);
            const std::string title = StrLocalized(psw, id);
            const std::string place = StrEpisodeName(ep);
            item((title.empty() ? place : title) + "...", [hub] { Push(PK_JobList, hub); },
                 place + "  /  " + std::to_string(count));
        }
        break;
    }
    case PK_JobOther:
    case PK_JobList:
    {
        const bool extra = page.pagek == PK_JobOther;
        *pstrTitle = extra ? "Other Missions  /  " + StrWorldName(g_transition.iwrecCur) :
            "Start a Job  /  " + (page.arg ? StrEpisodeName(g_disc.IepisodeOfWorld(page.arg)) : StrWorldName(g_transition.iwrecCur));
        const JOB3* current = PjobDebugCurrent3();
        auto add = [&](const std::string& name, const JOB3* job, int iwrec, OID oidTask) {
            if (iwrec < 0 || iwrec >= sly3::CWORLD || !g_disc.FkWorld(iwrec).cb) return;
            std::string state;
            if (job && job == current) state = "Current";
            else if (job && FJobDone3(job)) state = "Done";
            else if (extra) state = "Task " + std::to_string(oidTask);
            item(name, [psw, iwrec, oidTask, name] {
                RequestTaskStart(psw, iwrec, oidTask);
                Status("Start " + name + " (task " + std::to_string(oidTask) + ", world " + std::to_string(iwrec) + ")");
                Close();
            }, state, true);
        };
        if (page.arg)
        {
            const auto& labels = debugjobs3::labels();
            for (const auto& row : debugjobs3::jobs)
            {
                if (row.hub != page.arg) continue;
                const auto it = labels.find(row.id());
                if (it == labels.end()) continue;
                const JOB3* job = PjobFind3(row.oid);
                add(job ? StrDebugJobName(psw, job) : it->second, job, row.world, row.first);
            }
        }
        else for (const auto& job : g_tasks3.ajob)
        {
            const TASK3* first = job->ptaskFirst;
            if (!first || !job->ptaskLast || first->pjob != job.get()) continue;
            if ((IdDebugJobName(job.get()) < 0) != extra) continue;
            const std::string name = StrDebugJobName(psw, job.get());
            if (extra)
            {
                if (LO* node = PloDebugChallenge(psw, job.get()))
                {
                    // Start through the existing temporary replay path. Starting
                    // the raw task would discard the timer, score and player mode.
                    const bool twoPlayers = node->U32Field3(0, 0x50, 0) == 2;
                    item(name, [psw, node, twoPlayers] {
                        StartChallengeIn3(psw, node, 0, twoPlayers ? -1 : 0, -1, true);
                        Close();
                    }, twoPlayers ? "Two players" : "Challenge");
                    continue;
                }
                // Shop requirements are single tasks without a playable world.
                // Show their localized objective, never launch them as a mission.
                if (first->iworld < 0 && first == job->ptaskLast)
                {
                    const int id = IdDebugOption(first->plo, 1392);
                    std::string hint = id > 0 ? StrLocalized(psw, id) : "";
                    for (char& ch : hint) if (ch == '\n' || ch == '\r') ch = ' ';
                    item(hint.empty() ? name : hint, nullptr, FJobDone3(job.get()) ? "Done" : "Required")->fDim = true;
                    continue;
                }
            }
            add(name, job.get(), IwDebugStart(first), first->oid);
        }
        if (a.empty()) item("No jobs here. Warp to a hub.", nullptr)->fDim = true;
        break;
    }
    case PK_Player:
    {
        *pstrTitle = "Player";
        item("Infinite Health and Power", [] { g_fDebugInfinite = !g_fDebugInfinite; }, StrOnOff(g_fDebugInfinite));
        // (debugphys.h) sliders: left / right; Cross back to 1x
        auto* gravity = item("Gravity", [] { SetDebugGravity(s_psw, 1.0f); Status("gravity 1x"); }, StrTimes(GDebugGravity()));
        gravity->fraction = FractionStop(s_agGravity, GDebugGravity());
        gravity->pfnAdjust = [](int dir) {
            const float g = GStep(s_agGravity, GDebugGravity(), dir);
            SetDebugGravity(s_psw, g);
            char ach[64];
            std::snprintf(ach, sizeof ach, "gravity %gx (Sly, Bentley, Murray)", g);
            Status(ach);
        };
        auto* scale = item("Character Scale", [] { SetDebugCharScale(1.0f); Status("character scale 1x"); }, StrTimes(SDebugCharScale()));
        scale->fraction = FractionStop(s_asScale, SDebugCharScale());
        scale->pfnAdjust = [](int dir) {
            const float s = GStep(s_asScale, SDebugCharScale(), dir);
            SetDebugCharScale(s);
            char ach[64];
            std::snprintf(ach, sizeof ach, "character scale %gx", s);
            Status(ach);
        };
        item("Refill Health and Power", [] {
            if (s_psw) CheatRefillPlayers(s_psw);
            Status("health and power refilled");
        });
        item("Unlock everything", [] { Defer([](SW* p) { DebugUnlockAll(p); Status("gadgets, coins and characters unlocked"); }); },
             "", true);
        item("Save Game Now", [] {
            Defer([](SW*) {
                const int islot = g_islotChosen >= 0 ? g_islotChosen : 0;
                Status("save: slot " + std::to_string(islot + 1) + (FWriteSaveSlot(islot) ? " written" : " not written"));
            });
        }, "slot " + std::to_string((g_islotChosen >= 0 ? g_islotChosen : 0) + 1), true);
        break;
    }
    case PK_Speed:
    {
        *pstrTitle = "Time and light";
        auto* light = item("Brightness", [] { g_debugWorldBrightness = 1.f; },
            std::to_string(int(std::lround(100.f * g_debugWorldBrightness))) + "%");
        light->hint = "Reset";
        light->fraction = (g_debugWorldBrightness - 0.25f) / 1.75f;
        light->pfnAdjust = [](int dir) {
            const int percent = int(std::lround(100.f * g_debugWorldBrightness));
            g_debugWorldBrightness = float(std::clamp(percent + 5 * dir, 25, 200)) / 100.f;
        };
        item("Freeze time", [] {
            SetTimeFrozen(!s_fTimeFrozen);
            if (s_fTimeFrozen) Close();
        }, StrOnOff(s_fTimeFrozen));
        for (float r : cane::debugmenu::kSpeedStops)
        {
            const std::string str = cane::debugmenu::strSpeed(r);
            item(str, [r, str] { SetSpeed(r); Status("speed " + str); s_apage.pop_back(); },
                 r == s_rSpeed ? "(current)" : r == 1.0f ? "1x" : "");
        }

        break;
    }
#if (defined(_WIN32) || defined(SLY3_ANDROID_SHADERC)) && defined(SLY_RUNTIME_BEHAVIOR)
    case PK_Shaders: {
        using namespace slyforge::packs;
        const auto& text=uiText();
        *pstrTitle = text.shaders;
        item(text.reload, [] {
            browser.scan();
            browser.select(browser.requested.id,browser.requested.watch);
        });
        if (browser.canWatch()) {
            item(text.watch, [] {
                browser.select(browser.requested.id,!browser.requested.watch);
            }, browser.watching()?text.on:text.off);
        } else item(text.watch, nullptr, text.off)->fDim=true;
        item(text.paths, [] {
            browser.requested.paths=(browser.requested.paths+1)%3;
            browser.select(browser.requested.id,browser.requested.watch);
        }, browser.requested.paths==2?text.two:browser.requested.paths==1?text.one:text.off);
        const auto& tuning=materialLabels(text.code);
        auto strength=[&](const char* label, int Choice::*field) {
            const auto value=std::to_string(browser.requested.*field)+"%";
            item(label, [field]{browser.adjust(field,0);},value)->pfnAdjust =
                [field](int dir){browser.adjust(field,dir);};
        };
        strength(tuning.depth,&Choice::parallax);
        strength(tuning.light,&Choice::pbr);
        item(tuning.reset, [] {
            browser.adjust(&Choice::parallax,0);
            browser.adjust(&Choice::pbr,0);
        });
        if (!browser.message.empty()) item(browser.message, nullptr)->fDim=true;
        item(text.off, [] { browser.select("", browser.requested.watch); }, browser.active.empty()?text.on:"");
        for (const auto& id:browser.library.ids)
            item(ShaderTitle(id), [id] {browser.select(id,browser.requested.watch);},
                 browser.active==id ? text.on : (browser.library.stock.count(id)?"":text.local));
        break;
    }
#endif
    case PK_Display:
        *pstrTitle = "Display";
        item("Hide HUD", [] { s_fHudHidden = !s_fHudHidden; }, StrOnOff(s_fHudHidden));
        item("FPS", [] { s_fPerf = !s_fPerf; }, StrOnOff(s_fPerf));
        break;
    case PK_FreeCam:
        *pstrTitle = "Free Camera";
        item("Free Camera", [] {
            SetFreeCam(!g_fDebugFreeCam);
            if (g_fDebugFreeCam) Close();
        }, StrOnOff(g_fDebugFreeCam))->hint = PromptKeyboardActive() ? "W A S D    Q / E    F1" : "L / R     L2 / R2     Select";
        {
            // (Select steps through the modes, Left / Right too; choosing one closes the menu: the player plays on)
            ITEM* pit = item("Freeze camera", [] {
                SetFreeze(cane::debugmenu::freezeNext(s_freeze));
                if (s_freeze != Freeze::Off) Close();
            }, cane::debugmenu::freezeName(s_freeze));
            pit->pfnAdjust = [](int dir) {
                SetFreeze(dir > 0 ? cane::debugmenu::freezeNext(s_freeze) : cane::debugmenu::freezeNext(cane::debugmenu::freezeNext(s_freeze)));
            };
        }
        break;
    }
    return a;
}

// ------------------------------------------------------------ drawing
// canvas pixels (640 x 448) of the picture's left edge (on wide pictures the 4:3 canvas is centred: negative)
float XCanvasPictureLeft() { return ((-1.0f - g_display.uiOffset.x) / g_display.uiScale.x + 1.0f) * 320.0f; }
float XCanvasPictureRight() { return ((1.0f - g_display.uiOffset.x) / g_display.uiScale.x + 1.0f) * 320.0f; }

constexpr float SIZE_ITEM = 18.0f, DY_ROW = 24.0f, Y_TOP = 14.0f;
constexpr float DEPTH = 16760000.0f;   // (over the HUD: the screen objects reach about 16.1M)

struct LAYOUT
{
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;   // the panel
    float yFirst = 0;                        // the first row's top
    int crow = 0;
    std::array<float, CROW_SHOWN> axAdjust{};   // each row's adjustable value: its left edge (its right one is the rail's)
};
LAYOUT s_layout;

void DrawLine(const FONTBRX& font, const FONTBRX* picons, const std::string& text, float x, float y, float size, glm::vec4 off)
{
    g_hud.DrawTextBox(font, picons, text, x - 320.0f, (y - 224.0f) * 1.1f, size, 1.0f, 1.0f, 0.0f, 0.0f, 0, 0, off,
                      glm::vec4(1.0f), glm::vec4(0.0f), DEPTH + 100.0f, false);
}

float DxLine(const FONTBRX& font, const FONTBRX* picons, const std::string& text, float size)
{
    return DxTextUi(font, picons, text, size / 51.2f);
}

void DrawPerf(const FONTBRX& font, const FONTBRX* picons)
{
    static double s_tPrev = 0.0, s_fps = 0.0;
    const double t = glfwGetTime();
    if (s_tPrev > 0.0 && t > s_tPrev) s_fps = s_fps * 0.9 + 0.1 / (t - s_tPrev);
    s_tPrev = t;
    char ach[256];
    std::string strPos = "-";
    if (LO* plo = s_psw ? PloPoCurrent(s_psw) : nullptr; plo && FIsLoDerivedFrom(plo, S3CID(0x30)))
    {
        const glm::vec3 p = PosAloCenter(static_cast<ALO*>(plo));
        char achPos[96];
        std::snprintf(achPos, sizeof achPos, "%s  %.0f %.0f %.0f", StrPlayer(plo).c_str(), p.x, p.y, p.z);
        strPos = achPos;
    }
    char achFps[16];
    if (s_fps > 0.5) std::snprintf(achFps, sizeof achFps, "%.0f", s_fps);
    else std::snprintf(achFps, sizeof achFps, "--");
    std::snprintf(ach, sizeof ach, "%s FPS   world %d %s   %s%s", achFps, g_transition.iwrecCur,
                  StrWorldName(g_transition.iwrecCur).c_str(),
                  strPos.c_str(), s_ploNoclip ? "   noclip" : "");
    const float size = 15.0f;
    const float w = DxLine(font, picons, ach, size);
    const float xRight = XCanvasPictureRight() - 10.0f, y = 430.0f;
    g_hud.FillScreenRect(xRight - w - 8.0f, y - 3.0f, xRight + 6.0f, y + size * 0.909f + 4.0f, glm::vec4(0, 0, 0, 72), DEPTH / 16777216.0f - 1e-4f);
    DrawLine(font, picons, ach, xRight - w, y, size, glm::vec4(110, 110, 110, 0));
}
}  // namespace

uint16_t GrfDebugMenuFilter(uint16_t grf, float* pxl, float* pyl, float* pxr, float* pyr, uint8_t abAxis[4])
{
    if (!g_pcinput.fDebugKeys)
    {
        if (s_fOpen) Close();
        s_fTimeFrozen = false;
        s_freeze = Freeze::Off;
        return grf;
    }
    s_psw = g_psw;
    GLFWwindow* w = g_gl.window;
    const bool fF10 = FDebugKeyHeld(w, GLFW_KEY_F10), fF11 = FDebugKeyHeld(w, GLFW_KEY_F11);
    const bool fF10Pressed = fF10 && !s_fF10Prev, fF11Pressed = fF11 && !s_fF11Prev;
    s_fF10Prev = fF10;
    s_fF11Prev = fF11;
    if (fF11Pressed)
    {
        s_fHudHidden = !s_fHudHidden;
        std::printf("F11: HUD %s\n", s_fHudHidden ? "hidden" : "shown");
    }
    const uint16_t grfNew = uint16_t(grf & ~s_grfRawPrev);
    s_grfRawPrev = grf;
    s_grfRaw = grf;
    s_xStick = *pxl;
    s_yStick = *pyl;
    s_orbitStick = *pxr;
    s_zoomStick = *pyr;
    const bool fCombo = (grf & BTN_R1) && (grfNew & BTN_Select);   // R1 + Select (the prototype's keys)
    bool fTake = s_fOpen;
    if (fF10Pressed || fCombo)
    {
        if (s_fOpen) Close();
        else if (FCanOpen()) Open();
        fTake = true;   // (the keys that toggled it are the menu's)
        if (!s_fOpen) s_grfMaskRelease = grf;
    }
    // F1 / Shift+F1 / F8 / Shift+F8 / Ctrl+F8 (platform/debug_freeze.h; the menu closed)
    {
        const bool fF1 = FDebugKeyHeld(w, GLFW_KEY_F1), fF8 = FDebugKeyHeld(w, GLFW_KEY_F8);
        const bool fShift = FDebugKeyHeld(w, GLFW_KEY_LEFT_SHIFT) || FDebugKeyHeld(w, GLFW_KEY_RIGHT_SHIFT);
        const bool fCtrl = FDebugKeyHeld(w, GLFW_KEY_LEFT_CONTROL) || FDebugKeyHeld(w, GLFW_KEY_RIGHT_CONTROL);
        using cane::debugmenu::TimeCamKey;
        const TimeCamKey key = s_fOpen ? TimeCamKey::None : cane::debugmenu::timeCamKey(fF1 && !s_fF1Prev, fF8 && !s_fF8Prev, fShift, fCtrl);
        s_fF1Prev = fF1;
        s_fF8Prev = fF8;
        switch (key)
        {
        case TimeCamKey::FreeCam: SetFreeCam(!g_fDebugFreeCam); break;
        case TimeCamKey::FreezeCam: SetFreeze(cane::debugmenu::freezeNext(s_freeze)); break;
        case TimeCamKey::FreezeTime: SetTimeFrozen(!s_fTimeFrozen); break;
        case TimeCamKey::Faster: SetSpeed(cane::debugmenu::speedFaster(s_rSpeed)); break;
        case TimeCamKey::Slower: SetSpeed(cane::debugmenu::speedSlower(s_rSpeed)); break;
        case TimeCamKey::None: break;
        }
    }
    // the time frozen: the world takes no input (as under the pause menu; the free camera's own input is not the game's:
    // the window's is not read meanwhile, game.cpp, and its pad is read raw)
    if (s_fTimeFrozen && !g_fDebugFreeCam) fTake = true;
    if (fTake)
    {
        *pxl = *pyl = *pxr = *pyr = 0.0f;
        for (int i = 0; i < 4; ++i) abAxis[i] = 0x80;
        return 0;
    }
    s_grfMaskRelease &= grf;
    return uint16_t(grf & ~s_grfMaskRelease);
}

bool FDebugMenuOpen() { return s_fOpen; }
bool FDebugPlacementActive() { return s_fOpen && Editing(g_psw); }

bool FDebugSkipUpdate(const SW* psw, const LO* plo)
{
    return s_ploNoclip && plo == s_ploNoclip && psw && psw->serial == s_serialNoclip;
}

bool FDebugNoclipCamera()
{
    return g_pcinput.fDebugKeys && s_ploNoclip && g_psw && g_psw->serial == s_serialNoclip;
}

bool FUpdateDebugFreeCamPad(CAMERA& cam, int frame)
{
    // (test aid: SLY2N_FREECAMAT=frame turns it on at that frame, from the game's camera there)
    static const int s_frameAt = std::getenv("SLY2N_FREECAMAT") ? std::atoi(std::getenv("SLY2N_FREECAMAT")) : -1;
    if (frame == s_frameAt && g_pcinput.fDebugKeys && !g_fDebugFreeCam)
    {
        g_fDebugFreeCam = true;
        cam = CameraFromCm(g_cm);   // (a headless run has not drawn every frame: the camera from the game's)
        cam.fMat = false;
        std::printf("debug menu: free camera on (test, frame %d)\n", frame);
    }
    if (!g_fDebugFreeCam) return false;
    // the active gamepad (raw buttons: the free camera's own fixed layout, not the game's bindings); the game gets no
    // window input meanwhile (game.cpp), so only a test's scripted presses reach g_joy: they count too
    static int s_jid = -1;
    static uint16_t s_grfPrev = 0;
    GLFWgamepadstate gp{};
    float xl = g_joy.xLeft, yl = g_joy.yLeft, xr = g_joy.xRight, yr = g_joy.yRight;
    uint16_t grf = g_joy.grfbtn;
    float gUp = (grf & BTN_R2) ? 1.0f : 0.0f, gDown = (grf & BTN_L2) ? 1.0f : 0.0f;
    if (g_gl.window && (s_jid = cane::input::selectActivePad(s_jid, &gp)) >= 0)
    {
        auto dz = [](float g) { return std::fabs(g) < 0.15f ? 0.0f : g; };
        auto big = [](float a, float b) { return std::fabs(b) > std::fabs(a) ? b : a; };
        xl = big(xl, dz(gp.axes[GLFW_GAMEPAD_AXIS_LEFT_X]));
        yl = big(yl, -dz(gp.axes[GLFW_GAMEPAD_AXIS_LEFT_Y]));
        xr = big(xr, dz(gp.axes[GLFW_GAMEPAD_AXIS_RIGHT_X]));
        yr = big(yr, -dz(gp.axes[GLFW_GAMEPAD_AXIS_RIGHT_Y]));
        gUp = std::max(gUp, std::clamp((gp.axes[GLFW_GAMEPAD_AXIS_RIGHT_TRIGGER] + 1.0f) * 0.5f, 0.0f, 1.0f));
        gDown = std::max(gDown, std::clamp((gp.axes[GLFW_GAMEPAD_AXIS_LEFT_TRIGGER] + 1.0f) * 0.5f, 0.0f, 1.0f));
        if (gp.buttons[GLFW_GAMEPAD_BUTTON_RIGHT_BUMPER]) grf |= BTN_R1;
        if (gp.buttons[GLFW_GAMEPAD_BUTTON_LEFT_BUMPER]) grf |= BTN_L1;
        if (gp.buttons[GLFW_GAMEPAD_BUTTON_BACK]) grf |= BTN_Select;
    }
    const uint16_t grfNew = uint16_t(grf & ~s_grfPrev);
    s_grfPrev = grf;
    if (grfNew & BTN_Select)
    {
        // Select: back to the game (R1 + Select: the menu opens at the next step, GrfDebugMenuFilter); the buttons held
        // reach the game only once released
        g_fDebugFreeCam = false;
        s_grfMaskRelease |= grf;
        s_grfRawPrev &= uint16_t(~BTN_Select);
        std::printf("debug menu: free camera off (pad)\n");
        return false;
    }
    constexpr float dt = 1.0f / 60.0f;   // (per drawn frame, as the keyboard's)
    float speed = 800.0f;
    if (grf & BTN_R1) speed *= 5.0f;
    if (grf & BTN_L1) speed *= 0.25f;
    // the look first (degrees per second at a full push), then the move along the new view
    cam.yaw -= xr * 120.0f * dt;
    cam.pitch = std::clamp(cam.pitch + yr * 90.0f * dt, -89.0f, 89.0f);
    const glm::vec3 fwd = cam.Dir();
    const glm::vec3 right = glm::normalize(glm::cross(fwd, glm::vec3(0, 0, 1)));
    cam.pos += (fwd * yl + right * xl + glm::vec3(0, 0, 1) * (gUp - gDown)) * speed * dt;
    return true;
}

void ApplyDebugFreezeCam(CAMERA& cam)
{
    if (s_fOpen && Editing(g_psw)) {
        const auto& e = s_edit;
        const glm::vec3 forward(std::cos(e.orbit),std::sin(e.orbit),0.f);
        cam.fMat = false;
        cam.yaw = glm::degrees(e.orbit);
        cam.pitch = -33.f;
        cam.pos = e.pos - e.range*forward + glm::vec3(0,0,e.range*.73f);
        cam.fovY = 54.f;
        return;
    }
    static double s_tPrev = 0.0;
    const double t = glfwGetTime();
    const float dt = s_tPrev > 0.0 ? float(std::clamp(t - s_tPrev, 0.0, 0.25)) : 1.0f / 60.0f;
    s_tPrev = t;
    if (s_freeze != Freeze::Off && (!g_pcinput.fDebugKeys || !g_psw || g_psw->serial != s_serialFreeze))
    {
        s_freeze = Freeze::Off;   // (a new world: its own camera)
        if (g_pcinput.fDebugKeys) s_note.show("Freeze Camera: Off (new world)");
    }
    if (s_freeze == Freeze::Off)
    {
        s_fFreezeHave = false;
        return;
    }
    if (!s_fFreezeHave)
    {
        // the view drawn now (the free camera's, or the game's): kept; the free camera hands the controls back
        s_camFrozen = cam;
        s_fFreezeHave = true;
        s_aimFollow.reset(cam.yaw, cam.pitch);
        g_fDebugFreeCam = false;
        std::printf("debug menu: freeze camera %s at %.0f %.0f %.0f yaw %.1f pitch %.1f\n", cane::debugmenu::freezeName(s_freeze),
                    cam.pos.x, cam.pos.y, cam.pos.z, cam.yaw, cam.pitch);
    }
    if (g_fDebugFreeCam || FFreezeWaits()) return;   // (the game's own camera meanwhile)
    if (s_freeze == Freeze::Follow)
    {
        if (LO* plo = PloPoCurrent(g_psw); plo && FIsLoDerivedFrom(plo, S3CID(0x30)))
        {
            const glm::vec3 p = PosAloCenter(static_cast<ALO*>(plo));
            s_aimFollow.step(s_camFrozen.pos.x, s_camFrozen.pos.y, s_camFrozen.pos.z, p.x, p.y, p.z, dt);
        }
        s_camFrozen.fMat = false;
        s_camFrozen.yaw = s_aimFollow.yaw;
        s_camFrozen.pitch = s_aimFollow.pitch;
    }
    cam = s_camFrozen;
}

bool FDebugTimeFrozen() { return g_pcinput.fDebugKeys && s_fTimeFrozen; }
bool FDebugFreezeCamera() { return g_pcinput.fDebugKeys && s_freeze != Freeze::Off; }

bool FDebugHudHidden() {
    // Match F11 for an explicitly requested capture sequence. No settings
    // are persisted, and ordinary launches retain the player's HUD state.
    static const bool cleanSequence = [] {
        const char* clean = std::getenv("SLYFORGE_CLEAN_FRAME");
        const char* frames = std::getenv("SLY2N_SHOTAT");
        return clean && clean[0]=='1' && !clean[1] && frames && frames[0];
    }();
    return cleanSequence || (g_pcinput.fDebugKeys && s_fHudHidden);
}


void UpdateDebugMenu(SW* psw)
{
    s_psw = psw;
    if (!s_fOpen || s_apage.empty()) return;
    const uint16_t grfPressed = uint16_t(s_grfRaw & ~s_grfMenuPrev);
    s_grfMenuPrev = s_grfRaw;
    if (s_edit.prop) {
        if (!Editing(psw) || !FCanOpen() || (grfPressed & (BTN_Circle|BTN_Triangle|BTN_Start))) {
            Close();
            return;
        }
        if (grfPressed & BTN_Cross) {
            EndPlacement(true);
            Close();
            Status("Placed props");
            return;
        }
        auto axis = [](int positive, int negative, float analog = 0.f) {
            if (s_grfRaw & (positive|negative))
                return float(bool(s_grfRaw & positive)) - float(bool(s_grfRaw & negative));
            return std::abs(analog) > .20f ? analog : 0.f;
        };
        auto& e = s_edit;
        e.orbit += axis(0,0,-s_orbitStick)*.034f;
        if (std::abs(s_zoomStick) > .20f)
            e.range = std::clamp(e.range*(1.f-s_zoomStick*.025f),75.f,1800.f);
        const glm::vec3 forward(std::cos(e.orbit),std::sin(e.orbit),0.f);
        const glm::vec3 right(forward.y,-forward.x,0.f);
        const glm::vec3 move = forward*axis(BTN_Up,BTN_Down,s_yStick)
                             + right*axis(BTN_Right,BTN_Left,s_xStick)
                             + glm::vec3(0,0,axis(BTN_R1,BTN_L1));
        const float turn = axis(BTN_L2,BTN_R2);
        if (turn || glm::dot(move,move) > 0.f) {
            const float speed = s_grfRaw & BTN_Square ? .25f : 1.f;
            const auto next = e.pos + move*(4.f*speed);
            if (glm::distance(next,e.origin) <= 3000.f) e.pos = next;
            e.yaw += turn*speed*.035f;
            const float c = std::cos(e.yaw), s = std::sin(e.yaw);
            if (!sly3::debugprops::moveEdit(e.prop,e.pos,e.yaw)) {
                if (turn) SetAloRotation(e.prop,glm::mat3(c,s,0,-s,c,0,0,0,1)*e.basis);
                SetAloPos(e.prop,e.pos);
                CheckLoRootNow(psw,PloRoot(e.prop));
            }
        }
        return;
    }
    PAGE& page = s_apage.back();
    std::string strTitle;
    const std::vector<ITEM> aitem = AitemPage(page, &strTitle);
    if (std::getenv("SLY2N_DEBUGMENUPRINT"))
    {
        static std::string previous;
        if (previous != strTitle)
        {
            previous = strTitle;
            std::printf("debug3: page %s (%zu)\n", Utf8OfGameText(strTitle).c_str(), aitem.size());
            for (const auto& it : aitem)
                std::printf("debug3: row %s | %s\n", Utf8OfGameText(it.label).c_str(), Utf8OfGameText(it.value).c_str());
        }
    }
    const int c = int(aitem.size());
    if (c == 0)
    {
        if (grfPressed & (BTN_Circle | BTN_Triangle | BTN_Start)) s_apage.pop_back();
        if (s_apage.empty()) Close();
        return;
    }
    page.isel = std::clamp(page.isel, 0, c - 1);
    // up / down: the d-pad or the stick, repeating while held
    int dir = 0;
    // A diagonal stick movement must not both change rows and adjust a
    // slider or turn a page. Give the d-pad priority over stick drift.
    const bool vertical = (s_grfRaw & (BTN_Up | BTN_Down)) ||
        (!(s_grfRaw & (BTN_Left | BTN_Right)) && std::abs(s_yStick) >= std::abs(s_xStick));
    if ((s_grfRaw & BTN_Up) || (vertical && s_yStick > 0.5f)) dir = -1;
    else if ((s_grfRaw & BTN_Down) || (vertical && s_yStick < -0.5f)) dir = 1;
    if (dir != s_dirHeld)
    {
        s_dirHeld = dir;
        s_cframeHeld = 0;
    }
    else if (dir) ++s_cframeHeld;
    const bool fStep = dir && (s_cframeHeld == 0 || (s_cframeHeld >= 18 && (s_cframeHeld - 18) % 4 == 0));
    if (fStep) page.isel = (page.isel + dir + c) % c;
    // left / right: a slider's step (repeating while held), else a page down / up
    {
        static int s_dirLR = 0, s_cframeLR = 0;
        const int dirLR = vertical ? 0 : (s_grfRaw & BTN_Right) || s_xStick > 0.5f ? 1 :
                          (s_grfRaw & BTN_Left) || s_xStick < -0.5f ? -1 : 0;
        if (dirLR != s_dirLR) s_dirLR = dirLR, s_cframeLR = 0;
        else if (dirLR) ++s_cframeLR;
        const bool fStepLR = dirLR && (s_cframeLR == 0 || (s_cframeLR >= 18 && (s_cframeLR - 18) % 6 == 0));
        const ITEM& itSel = aitem[size_t(page.isel)];
        if (itSel.pfnAdjust) { if (fStepLR) itSel.pfnAdjust(dirLR); }
        else
        {
            if (fStepLR && dirLR > 0) page.isel = std::min(c - 1, page.isel + CROW_SHOWN);
            if (fStepLR && dirLR < 0) page.isel = std::max(0, page.isel - CROW_SHOWN);
        }
    }
    // Respect the actual rail hit area. A click on a preview must not spawn
    // an item or trigger a save action selected on a different row.
    bool mouseClick = false, onRow = false;
    int mouseAdjust = 0;
    // the mouse: the row under the cursor once it moves
    if (GLFWwindow* w = g_gl.window)
    {
        double x = 0, y = 0;
        glfwGetCursorPos(w, &x, &y);
        int wx = 0, wy = 0, fbw = 0, fbh = 0;
        glfwGetWindowSize(w, &wx, &wy);
        glfwGetFramebufferSize(w, &fbw, &fbh);
        mouseClick = (grfPressed & BTN_Cross) && glfwGetMouseButton(w, GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS;
        if ((mouseClick || ((x != s_xMousePrev || y != s_yMousePrev) && s_xMousePrev >= 0)) && wx > 0 && wy > 0)
        {
            const DISPLAY& d = g_display;
            const float xn = float((x * fbw / wx - d.presentX) / std::max(1, d.presentWidth)) * 2.0f - 1.0f;
            const float yn = 1.0f - float((y * fbh / wy - d.presentY) / std::max(1, d.presentHeight)) * 2.0f;
            const float xc = ((xn - d.uiOffset.x) / d.uiScale.x + 1.0f) * 320.0f;
            const float yc = (1.0f - (yn - d.uiOffset.y) / d.uiScale.y) * 224.0f;
            const LAYOUT& l = s_layout;
            if (xc >= l.x0 && xc < l.x1 && yc >= l.yFirst && yc < l.yFirst + DY_ROW * float(l.crow))
            {
                const int i = page.itop + int((yc - l.yFirst) / DY_ROW);
                if (i >= 0 && i < c) {
                    page.isel = i;
                    onRow = true;
                    if (const float xAdjust = l.axAdjust[size_t(i - page.itop)];
                        mouseClick && aitem[size_t(i)].pfnAdjust && xc > xAdjust)
                        mouseAdjust = xc < (xAdjust + l.x1) * 0.5f ? -1 : 1;
                }
            }
        }
        s_xMousePrev = x;
        s_yMousePrev = y;
    }
    if (page.isel < page.itop) page.itop = page.isel;
    if (page.isel >= page.itop + CROW_SHOWN) page.itop = page.isel - CROW_SHOWN + 1;
    page.itop = std::clamp(page.itop, 0, std::max(0, c - CROW_SHOWN));
    // The game is paused here. Only the selected row may request a donor.
    const ITEM& focus = aitem[size_t(page.isel)];
    if (s_heldPage != page.pagek || s_heldRow != page.isel) {
        s_heldRow = page.isel;
        s_heldPage = page.pagek;
        s_previewTicks = 0;
        s_preview.reset();
        s_spin = .32f;
    }
    if (s_previewTicks < 12) ++s_previewTicks;
    if (s_previewTicks == 12 && !focus.preview) {
        if (focus.guardKey >= 0) debug_encounters::preview(psw,focus.guardKey);
        if (focus.castKey >= 0) debugcast::requestPreview(psw, focus.castKey);
        if (focus.swapKey >= 0) debugswap::requestPreview(psw, focus.swapKey);
        if (focus.propKey >= 0) {
            if (!FPcKeptWorldsLoading()) sly3::debugprops::requestPreview(psw, focus.propKey);
            if (FPcKeptWorldsLoading()) PumpPcKeptWorlds(psw);
        }
    }
    if (s_grfRaw & BTN_L2) s_spin -= .055f;
    if (s_grfRaw & BTN_R2) s_spin += .055f;
    if (mouseClick && !onRow) return;
    if (mouseAdjust && focus.pfnAdjust) { focus.pfnAdjust(mouseAdjust); return; }
    if (grfPressed & BTN_Cross)
    {
        const ITEM& it = aitem[size_t(page.isel)];
        if (it.pfn)
        {
            if (std::getenv("SLY2N_DEBUGMENUPRINT"))
                std::printf("debug3: select %s | %s\n", Utf8OfGameText(it.label).c_str(), Utf8OfGameText(it.value).c_str());
            it.pfn();
        }
        return;
    }
    if (grfPressed & (BTN_Circle | BTN_Triangle | BTN_Start))
    {
        s_apage.pop_back();
        if (s_apage.empty()) Close();
    }
}

void UpdateDebugTools(SW* psw)
{
    s_psw = psw;
    // the noclip's player gone with its world (the objects are freed): nothing of it is touched
    if (s_ploNoclip && s_serialNoclip != psw->serial)
    {
        EndNoclip(psw, true);
        s_fNoclipWant = false;
    }
    if (!g_pcinput.fDebugKeys)
    {
        if (g_clock.af[4] != 1.0f) SetClockFactor(&g_clock, 4, 1.0f);
        if (s_ploNoclip) EndNoclip(psw, false);
        // (the gravity and the character scale back to the original's)
        if (GDebugGravity() != 1.0f) SetDebugGravity(psw, 1.0f);
        if (SDebugCharScale() != 1.0f) SetDebugCharScale(1.0f);
        UpdateDebugCharScale(psw);
        g_debugWorldBrightness = 1.f;
        if (debug_encounters::paused()) debug_encounters::pause(false);
        s_apfnDeferred.clear();
        sly3::debugprops::step(psw,false);
        debug_guardplay::step(psw,false);
        debugcast::step(psw,false);
        debugswap::step(psw,false);
        debug_encounters::step(psw,false);
        OnPcWorldStep(psw, false);   // (the guest characters / outfits / guards turned off: pcloader.h)
        return;
    }
    // (test aid: SLY2N_NOCLIPAT=frame: the menu's Noclip turned on at that frame)
    if (static const int s_frameNoclip = std::getenv("SLY2N_NOCLIPAT") ? std::atoi(std::getenv("SLY2N_NOCLIPAT")) : -1;
        s_frameNoclip >= 0 && g_frameJoy == s_frameNoclip)
        s_fNoclipWant = true;
    // (test aids: SLY2N_CHARSCALE=s, SLY2N_GRAVITY=g: the sliders set from the start)
    if (static bool s_fEnvPhys = false; !s_fEnvPhys)
    {
        s_fEnvPhys = true;
        if (const char* psz = std::getenv("SLY2N_CHARSCALE")) SetDebugCharScale(float(std::atof(psz)));
        if (const char* psz = std::getenv("SLY2N_GRAVITY")) SetDebugGravity(psw, float(std::atof(psz)));
    }
    std::vector<std::function<void(SW*)>> apfn;
    apfn.swap(s_apfnDeferred);
    for (auto& pfn : apfn) pfn(psw);
    // the time scale (clock factor 4: none of the game's code sets it; a world load resets it to 1)
    // (Freeze Time: the factor 0, the game's own pause as under the pause menu: the effects' sounds faded; not across a
    // world change)
    static uint32_t s_serialTime = 0;
    if (s_fTimeFrozen && (psw->serial != s_serialTime || !FCanFreezeTime()))
    {
        s_fTimeFrozen = false;
        s_note.show("Time: " + cane::debugmenu::strSpeed(s_rSpeed) + " (new world)");
    }
    s_serialTime = psw->serial;
    if (const float r = s_fTimeFrozen ? 0.0f : s_rSpeed; g_clock.af[4] != r) SetClockFactor(&g_clock, 4, r);
    s_note.tick(1.0f / 60.0f);
    // (test aid: SLY2N_DEBUGTIMEPRINT=N prints the game clock every N steps, with the speed and the freeze)
    if (static const int s_cTimePrint = std::getenv("SLY2N_DEBUGTIMEPRINT") ? std::atoi(std::getenv("SLY2N_DEBUGTIMEPRINT")) : 0;
        s_cTimePrint > 0 && g_frameJoy % s_cTimePrint == 0)
        std::printf("debug clock: step %d t %.4f speed %g frozen %d\n", g_frameJoy, g_clock.t, s_rSpeed, int(s_fTimeFrozen));
    if (g_fDebugInfinite) CheatRefillPlayers(psw);
    UpdateDebugCharScale(psw);   // (debugphys.h: the current player's hulls)
    // noclip: follows the current player (a character switch moves it to the new one)
    if (s_ploNoclip && (!s_fNoclipWant || PloPoCurrent(psw) != s_ploNoclip || s_ploNoclip->fRemoved)) EndNoclip(psw, false);
    if (s_fNoclipWant && !s_ploNoclip && !g_transition.fPending) BeginNoclip(psw);
    if (s_ploNoclip) StepNoclip(psw);
    OnPcWorldStep(psw, true);   // (PC addition: kept worlds loaded, the guests placed on the player: pcloader.h)
    if (const char* msg = debug_encounters::step(psw,!g_transition.fPending)) Status(msg);
    if (const char* msg = sly3::debugprops::step(psw,true)) Status(msg);
    auto& placed = sly3::debugprops::detail::state.justPlaced;
    if (placed) {
        if (FCanOpen()) BeginPlacement(psw,placed,true);
        placed = nullptr;
    }
    // A temporary vehicle owns the controller until the pilot steps out.
    if (!sly3::debugprops::driving(psw) && !debug_guardplay::active(psw))
        if (auto msg = debugcast::step(psw,true); !msg.empty()) Status(msg);
    if (auto msg = debug_guardplay::step(psw,true); !msg.empty()) Status(msg);
    if (auto msg = debugswap::step(psw,true); !msg.empty()) Status(msg);
    if (s_cframeStatus > 0) --s_cframeStatus;
}

namespace
{
// the key's short note (top centre, about a second) and, while the time is not normal, a small corner note (not with
// the HUD hidden: clean shots)
std::string StrTimeIndicator() { return s_fHudHidden ? std::string() : cane::debugmenu::strTimeIndicator(s_rSpeed, s_fTimeFrozen); }

void DrawTimeCamNotes(const FONTBRX& font, const FONTBRX* picons)
{
    if (s_note.shown() && !s_fOpen)
    {
        const float maxWidth = XCanvasPictureRight() - XCanvasPictureLeft() - 48.0f;
        const float measured = DxLine(font, picons, s_note.text, 17.0f);
        const float size = measured > maxWidth ? 17.0f * maxWidth / measured : 17.0f;
        const float w = DxLine(font, picons, s_note.text, size);
        const float x = (XCanvasPictureLeft() + XCanvasPictureRight()) * 0.5f - w * 0.5f, y = 96.0f;   // (under the hint bar)
        const float a = s_note.alpha();
        g_hud.FillScreenRect(x - 10.0f, y - 4.0f, x + w + 10.0f, y + size * 0.909f + 5.0f, glm::vec4(0, 0, 0, 96 * a), DEPTH / 16777216.0f - 1e-4f);
        DrawLine(font, picons, s_note.text, x, y, size, glm::vec4(230, 245, 255, 0) * a);
    }
    if (const std::string str = StrTimeIndicator(); !str.empty())
    {
        const float size = 14.0f;
        const float w = DxLine(font, picons, str, size);
        const float x = XCanvasPictureLeft() + 12.0f, y = 410.0f;
        g_hud.FillScreenRect(x - 6.0f, y - 3.0f, x + w + 6.0f, y + size * 0.909f + 4.0f, glm::vec4(0, 0, 0, 72), DEPTH / 16777216.0f - 1e-4f);
        DrawLine(font, picons, str, x, y, size, glm::vec4(120, 110, 60, 0));
    }
}

void DrawDebugMenu(int widthPicture, int heightPicture)
{
    const FONTBRX* pfont = PfontHud();
    const FONTBRX* picons = PfontHudIcons();
    if (!pfont) return;
    if (s_fPerf) DrawPerf(*pfont, picons);
    DrawTimeCamNotes(*pfont, picons);
    if (!s_fOpen || s_apage.empty()) return;
    const PAGE& page = s_apage.back();
    std::string strTitle;
    const std::vector<ITEM> aitem = AitemPage(page, &strTitle);
    const glm::vec4 ink(239,245,255,0), muted(157,188,216,0), ice(106,226,250,0),
        gold(255,208,99,0), disabled(141,162,183,0);
    const float left = XCanvasPictureLeft(), right = XCanvasPictureRight();
    const bool fTouch = cane::touchpanel::Active(FTouchPadActive());
    const float frame = fTouch ? 592.f : std::min(right-left-28.f,876.f);
    if (frame < 240.f) return;
    // (touch: a pass of its own between the on-screen buttons)
    if (fTouch) g_hud.Flush(widthPicture, heightPicture);
    const cane::touchpanel::Scope between(g_display.uiScale, g_display.uiOffset, fTouch, frame*.5f, Y_TOP, 428.f);
    if (fTouch) g_hud.Begin();
    const float x0 = (left+right-frame)*.5f, x1 = x0+frame;
    const float split = std::round(x0+frame*.49f), pad = 13.f;
    const float x = x0 + pad, w = split - x - pad;
    const float rx = split+20.f, rw = x1-rx-pad, mid = rx + rw*.5f;
    const int count = int(aitem.size());
    const int index = std::clamp(page.isel,0,std::max(0,count-1));
    const int top = std::clamp(page.itop,0,std::max(0,count-CROW_SHOWN));
    const int crow = std::min(CROW_SHOWN,count-top);
    const ITEM empty{};
    const ITEM& sel = count ? aitem[size_t(index)] : empty;
    constexpr float first = 62.f, footer = 363.f;
    s_layout = LAYOUT{x0,Y_TOP,split,footer,first,crow,{}};
    float z = .910f;
    auto box = [&](float xa,float ya,float xb,float yb,glm::vec4 fill) {
        if (xa < xb && ya < yb) g_hud.FillScreenRect(xa,ya,xb,yb,fill,z+=.00007f);
    };
    auto width = [&](const std::string& str,float size) { return DxLine(*pfont,picons,str,size); };
    // Size complete glyph strings, including game font switches. Avoid cutting
    // a two-byte character or icon in half on small and 4:3 viewports.
    auto line = [&](const std::string& str,float px,float py,float avail,float size,glm::vec4 color,int align=0) {
        if (str.empty() || avail <= 0.f) return;
        const float actual = width(str,size);
        const float fit = actual > avail ? size * avail / actual : size;
        if (align) px += (avail-width(str,fit)) * (align == 1 ? .5f : 1.f);
        DrawLine(*pfont,picons,str,px,py+(size-fit)*.45f,fit,color);
    };
    if (Editing(s_psw)) {
        s_layout = {};
        box(x0,365,x1,424,{7,19,32,115});
        line("L   " + TrKit("Move") + "    R   " + TrKit("Camera") + " / " + TrKit("Zoom") +
             "    L1 / R1   " + TrKit("Height") + "    L2 / R2   " + TrKit("Rotate"),
             x,373,frame-2*pad,16,ice,1);
        line((picons ? "&2X&.  " : "X  ") + TrKit("Place") + (picons ? "       &2O&.  " : "       O  ") + TrKit("Cancel") +
             (picons ? "       &2S&.  " : "       Square  ") + TrKit("Fine"),
             x,397,frame-2*pad,16,ink,1);
        if (fTouch) { g_hud.Flush(widthPicture,heightPicture); g_hud.Begin(); }
        return;
    }
    // (the game's fonts have no "<" and ">")
    auto arrow = [&](float px, float cy, float dir, glm::vec4 color, float size = 4.f) {
        const float dx = dir * size * .55f;
        const glm::vec2 mark[3] = {{px-dx,cy-size},{px-dx,cy+size},{px+dx,cy}};
        g_hud.FillScreenTris(mark,3,glm::vec4(glm::vec3(color),128.f),z+=.00007f);
    };
    auto localized = [](const std::string& src) {
        const auto sep = src.find("  /  ");
        if (sep != std::string::npos) return TrKit(src.substr(0,sep)) + "  /  " + TrKit(src.substr(sep+5));
        if (src == "Cheat Codes (pause or episode menu)") return TrKit("Cheat Codes");
        return TrKit(src);
    };
    // A compact rail at the left keeps row hitboxes stable as previews change.
    box(x0,Y_TOP,x1,428,{6,15,28,121});
    box(x0,Y_TOP,x1,55,{13,32,55,127});
    box(x0,Y_TOP,split,Y_TOP+2,{68,210,239,128});
    box(split+5,Y_TOP,x1,Y_TOP+2,{253,194,81,128});
    box(split-1,55,split,footer,{58,91,122,126});
    const auto position = std::to_string(count ? index+1:0) + " / " + std::to_string(count);
    line(localized(strTitle),x,24,w-56,20,ice);
    line(position,split-pad-54,27,54,14,muted,2);
    const int showingWorld = page.pagek == PK_PropList
        ? page.arg / sly3::debugprops::detail::kindCount : g_transition.iwrecCur;
    line(TrKit(StrWorldName(showingWorld)),rx,26,rw*.58f,17,ink);
    line(TrKit(StrPlayer(PloPoCurrent(s_psw))),rx+rw*.6f,27,rw*.4f,15,gold,2);
    for (int r = 0; r < crow; ++r) {
        const int row = r + top;
        const auto& it = aitem[size_t(row)];
        const float y = first + DY_ROW * float(r);
        const bool active = row == index;
        if (active) {
            box(x0+5,y,split-7,y+DY_ROW-1,{23,70,105,127});
            box(x0+5,y,x0+8,y+DY_ROW-1,{255,199,80,128});
        }
        const auto value = TrKit(it.value);
        if (it.pfnAdjust) {
            // the arrows at both ends of the value, its place on the bar underneath
            const float room = std::clamp(width(value,14)+22.f,68.f,w*.45f), vx = x+w-room;
            s_layout.axAdjust[size_t(r)] = vx-4.f;
            line(TrKit(it.label),x,y+3,w-room-9.f,SIZE_ITEM,it.fDim ? disabled : active ? gold : ink);
            line(value,vx+9.f,y+4,room-18.f,14,active ? ink : muted,1);
            for (float dir : {-1.f,1.f})
                arrow(dir < 0 ? vx+3.f : vx+room-3.f,y+DY_ROW*.5f-1.f,dir,active ? gold : muted);
            if (it.fraction >= 0.f) {
                const float bx = vx+9.f, bw = room-18.f, by = y+DY_ROW-5.f;
                box(bx,by,bx+bw,by+1.5f,{58,91,122,128});
                box(bx,by,bx+bw*std::min(it.fraction,1.f),by+1.5f,active ? glm::vec4{255,199,80,128} : glm::vec4{68,193,233,128});
            }
            continue;
        }
        const float available = w - (it.fSave ? 13.f : 0.f);
        const float valWidth = std::min(width(value,14),available*.37f);
        const float labelWidth = available - (value.empty() ? 0.f : valWidth+7.f);
        line(TrKit(it.label),x,y+3,labelWidth,SIZE_ITEM,it.fDim ? disabled : active ? gold : ink);
        if (width(value,14) < valWidth*1.6f || value.empty())
            line(value,x+available-valWidth,y+5,valWidth,14,active ? ink : muted,2);
        else line("...",x+available-valWidth,y+3,valWidth,16,ice,2);
        if (it.fSave) box(split-pad-6,y+8,split-pad,y+14,{255,200,90,128});
    }
    if (count > crow) {
        const float h = DY_ROW * float(crow);
        const float thumb = std::max(10.f,h*float(crow)/float(count));
        const float start = first + (h-thumb)*float(top)/float(count-crow);
        box(split-5,first,split-3,first+h,{36,67,97,128});
        box(split-5,start,split-3,start+thumb,{100,210,243,128});
    }
    // The preview has its own bounds and Z range within the normal HUD pass.
    const std::string selected = count ? TrKit(sel.label) : TrKit("Not available");
    line(selected,rx,65,rw,22,sel.fDim ? disabled : ink);
    const bool catalogue = sel.castKey >= 0 || sel.propKey >= 0 || sel.guardKey >= 0 || sel.swapKey >= 0;
    const bool wantPreview = catalogue || sel.preview;
    bool model = false;
    if (wantPreview) {
        box(rx,99,rx+rw,283,{10,29,48,127});
        for (int t = -3; t<=3; ++t) {
            const float dx = rw * float(t) / 8;
            box(mid+dx,100,mid+dx+.5f,282,{28,56,78,94});
        }
        for (float y = 116; y < 282; y+=25)
            box(rx+1,y,rx+rw-1,y+.5f,{28,56,78,94});
        for (float edge : {rx,rx+rw-13}) {
            box(edge,99,edge+13,101,{76,167,196,128});
            box(edge,281,edge+13,283,{76,167,196,128});
        }
        model = s_preview.draw(sel.preview,mid,191,rw-12,173,s_spin);
        if (!model) {
            const bool loading = sel.value == "Loading" || sel.value == "Load" || FPcKeptWorldsLoading() ||
                                 s_previewTicks < 12;   // (not asked for yet)
            if (loading) {
                g_hud.DrawRing(mid,177,20,18,1,{53,93,119,128},.935f);
                g_hud.DrawRing(mid,177,20,18,.68f,{107,223,248,128},.94f);
            }
            line(TrKit(loading ? "Loading" : "Not available"),rx+5,210,rw-10,17,muted,1);
        }
        if (page.pagek == PK_PlayGuard) {
            const auto help = "L  " + TrKit("Run") + (picons ? "    &2S&.  " : "    Square  ") +
                              TrKit("Attack") + (picons ? "    &2T&.  " : "    Triangle  ") + TrKit("Return to player");
            line(help,rx,296,rw,17,ice);
        } else line(TrKit(sel.hint),rx,296,rw,17,ice);
        line(TrKit(sel.value),rx,322,rw,16,muted);
    } else {
        const bool slider = bool(sel.pfnAdjust);
        const bool guards = page.pagek == PK_Threats;
        const bool propFolder = page.pagek == PK_PropWorld || page.pagek == PK_PropKind;
        if (propFolder) {
            line(TrKit("Props"),rx,99,rw-46,17,ice);
            line(sel.value,rx+rw-44,99,44,17,gold,2);
            box(rx,122,rx+rw,123,{58,91,122,126});
        } else line(TrKit(sel.value),rx,102,rw,22,gold);
        if (slider) {
            const float t = sel.fraction;
            if (t >= 0.f) {
                float tx = rx + 4 + (rw-8)*std::min(t,1.f);
                box(rx,146,rx+rw,150,{42,74,108,128});
                box(rx,146,tx,150,{68,193,233,128});
                box(tx-3,141,tx+3,155,{255,205,90,128});
            }
            line(TrKit("Adjust"),rx,170,rw,16,muted);
        } else if (propFolder) {
            using namespace sly3::debugprops::detail;
            // Same order as the next page, without loading any geometry.
            int shown = 0;
            if (page.pagek == PK_PropWorld) {
                std::array<int,kindCount> inventory{};
                for (int i = FirstProp; i < total; ++i)
                    if (models[i].world == sel.catalogKey) ++inventory[int(models[i].kind)];
                for (int k = 0; k < kindCount && shown < 12; ++k) if (inventory[k]) {
                    float y = 130 + shown++ * 18;
                    line(TrKit(kindNames[k]),rx,y,rw-34,15,ink);
                    line(std::to_string(inventory[k]),rx+rw-32,y,32,15,muted,2);
                }
            } else {
                for (int i = FirstProp; i < total && shown < 9; ++i) {
                    const auto& m = models[i];
                    if (m.world == page.arg && int(m.kind) == sel.catalogKey)
                        line(TrKit(m.name),rx,134+shown++*23,rw,17,ink);
                }
            }
        } else if (guards) {
            line(TrKit(sel.hint),rx,143,rw,17,muted);
            if (index < 2) {
                const float radius = std::min(57.f,rw*.3f);
                for (int r=1;r<=3;++r) {
                    const float outer = radius*r/3.f;
                    g_hud.DrawRing(mid,233,outer,outer-1.f,1.f,{68,142,171,128},.94f);
                }
                line(std::to_string(s_radius) + " m",rx,224,rw,17,gold,1);
            }
        } else {
            auto stat = [&](const char* title,const std::string& value,float y) {
                line(TrKit(title),rx,y,rw,14,muted);
                line(TrKit(value),rx,y+19,rw,17,ink);
            };
            stat("Episode",StrEpisodeName(g_disc.IepisodeOfWorld(g_transition.iwrecCur)),150);
            stat("Job",StrDebugJobName(s_psw,PjobDebugCurrent3()),205);
            if (auto* p = PloPoCurrent(s_psw)) {
                const auto pos = PosLoWorld(p);
                char xyz[84];
                std::snprintf(xyz,sizeof xyz,"X %.0f   Y %.0f   Z %.0f",pos.x,pos.y,pos.z);
                stat("Position",xyz,260);
            }
        }
        if (sel.fSave) line(TrKit("Save"),rx,325,rw,16,gold);
        else if (!guards && !propFolder)
            line(TrKit(sel.hint),rx,325,rw,16,ice);
    }
    const bool keyboard = picons && PromptKeyboardActive() && !g_pcinput.fAlwaysOriginalPs;
    const PROMPTKEYGLYPH shortcut('!',GLFW_KEY_F10);
    std::string help = picons ? "&2X&. " : "X ", rotate;
    help += TrKit("Select") + (picons ? "    &2O&. " : "    O ") + TrKit("Back");
    // (left / right are drawn as arrows, after the text in front of them)
    float helpEnd = x + std::min(width(help,15),frame*.70f);
    if (sel.pfnAdjust || count > crow) {
        const auto what = TrKit(sel.pfnAdjust ? "Adjust" : "Page");
        const float ax = helpEnd + 18.f, tx = ax + 17.f, room = x + frame*.70f - tx;
        arrow(ax,383.f,-1.f,ink);
        arrow(ax+8.f,383.f,1.f,ink);
        line(what,tx,371,room,15,ink);
        helpEnd = tx + std::min(width(what,15),room);
    }
    if (model) rotate = (picons ? "    &2l&. / &2r&. " : "    L2 / R2 ") + TrKit("Rotate");
    std::string exit = !picons ? "F10 / R1 + Select  " : keyboard ? "&2!&. " : "&2R&.+&2_&. ";
    exit += TrKit("Close");
    box(x0+9,footer,x1-9,footer+1,{49,85,118,128});
    line(help,x,371,frame*.70f,15,ink);
    if (!rotate.empty()) line(rotate,helpEnd,371,x+frame*.70f-helpEnd,15,ink);
    line(exit,x1-pad-frame*.25f,371,frame*.25f,15,muted,2);
    if (s_cframeStatus > 0 && !s_strStatus.empty())
        line(TrKit(s_strStatus),x,399,frame-2*pad,15,ice);
    else {
        line("SAFEHOUSE   /   SLY 3",x,400,w,13,muted);
        line(PchzPortVersion(),rx,400,rw,13,muted,2);
    }
    if (fTouch) {
        g_hud.Flush(widthPicture, heightPicture);
        g_hud.Begin();
    }
}
}  // namespace

void DrawDebugOverlay(int width, int height)
{
    // (Extras: Carmelita's aim mode crosshair, pccharacter.h)
    const bool fCross = g_pcinput.fDebugKeys && FPcCarmCrosshair();
    const bool fNotes = s_note.shown() || !StrTimeIndicator().empty();
    if (!g_pcinput.fDebugKeys || !(s_fOpen || s_fPerf || fCross || fNotes)) return;
    g_hud.Begin();
    if (fCross) DrawPcCarmCrosshair();
    DrawDebugMenu(width, height);
    g_hud.Flush(width, height);
}
