// Local split-screen co-op (PC addition): coop.h, docs/COOP.md.
#include "coop.h"

#include "../platform/coop_glfw.h"
#include "../platform/switch/xf_links.h"
#include "actioninput.h"
#include "activate.h"
#include "brx.h"
#include "bone.h"
#include "actor.h"
#include "cm.h"
#include "cmworld.h"
#include "cplcy.h"
#include "damage.h"
#include "debugmenu.h"
#include "display.h"
#include "frontend.h"
#include "gl.h"
#include "guard.h"
#include "hud.h"
#include "hudwidget.h"
#include "joy.h"
#include "lo.h"
#include "menu.h"
#include "shop.h"
#include "pcinput.h"
#include "pcloader.h"
#include "physworld.h"
#include "po.h"
#include "render.h"
#include "rumble.h"
#include "scpt.h"
#include "screenrt.h"
#include "skipcut.h"
#include "sly.h"
#include "so.h"
#include "bsp.h"
#include "step.h"
#include "sw.h"
#include "transition.h"
#include "worldaccess.h"

#include <GLFW/glfw3.h>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <unordered_map>

extern SW* g_psw;
extern int g_frameJoy;
float DxTextUi(const FONTBRX& fontBase, const FONTBRX* pfontOther, const std::string& text, float k88);   // splayer.cpp

void InitCopiedSly(LO* plo);    // sly.cpp
std::vector<SOE*> AsoeSolidsInBox(const glm::vec3& a, const glm::vec3& b);   // pickup.cpp
void InitCopiedGang(LO* plo);   // gang.cpp

namespace coop {
namespace {
namespace cc = cane::coop;

// One extra player's state (player 1's is the game's own: g_joyps2, g_cm, ...; its slot 0 here holds only its seat
// and the scripted presses).
struct PLAYER
{
    // the world copy
    LO* plo = nullptr;              // its object (a copy of the world's Sly / Bentley / Murray)
    SLY* psly = nullptr;            // (its Sly part: the global Sly in its context)
    uint32_t serial = 0;            // the world it was made in
    int icharMade = -1;             // the character it was made as
    bool fHidden = false;           // out of the world for a full-screen moment
    int cPlace = 0;                 // steps it is still put next to player 1 (a copy's first steps: its activation)
    glm::vec3 spot{0.0f};           // its spot by player 1 (SpotFor: from player 1's place)
    int nHealth = 0;                // its own health counter (DAMAGE::pcount)
    // its context, kept here while another one is in
    RUMBLE rumble;                  // its pad's vibration (g_rumble in its context)
    JOYPS2 joy;
    JOY joyLib;
    CM cm;
    std::unique_ptr<CMPOLICIES> ppol;
    bool fCm = false;
    // its input this step
    uint16_t grf = 0;
    float xl = 0, yl = 0, xr = 0, yr = 0;
    uint16_t grfPrev = 0;
    std::vector<JOYPRESS> apress;   // (tests: SLY2N_COOPPRESS) scripted presses
    bool fScripted = false;
    sly2actions::State actions;     // its advanced profile's actions (sampled from its own device)
    int jidRumble = -1, instanceRumble = -1;   // its pad's unit for the vibration (rumble.h: same-model pads)
    bool fGadgetHeld = false;       // (its gadget menu action held last step)
};

cc::Settings s_settings;
cc::Seats s_seats;
cc::DevicePoller s_poller;
std::filesystem::path s_userDir;
std::array<PLAYER, kMaxPlayers> s_ap;
int s_icur = 0;                     // the context in
bool s_fTestSeats = false;          // (SLY2N_COOP) the seats are scripted
cc::Layout s_layout;                // this frame's
bool s_fSplitFrame = false;
bool s_fViewHud = false;
int s_iviewHud = -1;
bool s_fWasFullScreen = false;
bool s_fBarHud = false;                 // the shared bar's HUD pass
float s_xBarLeft = -1e9f, s_xBarRight = -1e9f;   // (its slots' places this pass)
int s_iplayerMenuOwner = 0;
bool s_fGadgetMenuReq = false;          // an extra player asked for its gadget menu (the HUD's update opens it)
int s_cstepFree = 0;                    // steps player 1 has been free to play (joining waits for it)
LO* s_p1Last = nullptr;
glm::vec3 s_pos1Last{0.0f};
std::array<float, kMaxPlayers> s_afStickPrev{};             // whose pad drives the game's menus (pause): the player who opened them

bool FExtraInWorld(int i)
{
    const PLAYER& p = s_ap[size_t(i)];
    return i > 0 && p.plo && g_psw && p.serial == g_psw->serial && !p.fHidden && p.plo->fInWorld;
}

// The world's own character object of the class (not a co-op copy): Sly 0x35, Murray 0x36, Bentley 0x37.
LO* PloTemplate(SW* psw, CID cid)
{
    for (LO* plo : psw->mpcidaplo[cid])
    {
        bool fCopy = false;
        for (const PLAYER& p : s_ap)
            if (p.plo == plo) fCopy = true;
        if (!fCopy && !plo->ploCloneOf) return plo;
    }
    return nullptr;
}

CID CidOfCharacter(int ichar, SW* psw)
{
    switch (ichar)
    {
    case 1: return 0x35;
    case 2: return 0x37;
    case 3: return 0x36;
    default: break;
    }
    LO* p1 = psw ? PloPoCurrent(psw) : nullptr;
    if (p1 && (p1->Cid() == 0x35 || p1->Cid() == 0x36 || p1->Cid() == 0x37)) return p1->Cid();
    return 0x35;
}

// A record outside the copy's own tree (its original's surroundings: a seat, a table)
bool FCopyRecordForeign(ALO* palo, const XF* pxf)
{
    std::function<bool(const ALO*)> has = [&](const ALO* p) {
        for (const auto& up : p->axf)
            if (up.get() == pxf) return true;
        for (const LO* pc : p->aploChild)
            if (FIsLoDerivedFrom(pc, 0x30) && has(static_cast<const ALO*>(pc))) return true;
        return false;
    };
    return !has(palo);
}

// An actor put next to the anchor (its feet at the anchor's object record, moved sideways by dx and back by dy in
// the anchor's frame), facing the same way, still (TeleportActor's actor branch).
void PlaceBeside(LO* plo, LO* panchor, glm::vec3 dpos)
{
    if (!plo || !panchor || !FIsLoDerivedFrom(plo, 0x30) || !FIsLoDerivedFrom(panchor, 0x30)) return;
    ALO* paloTo = static_cast<ALO*>(panchor);
    glm::mat4 m = PxfObj(paloTo) ? PxfObj(paloTo)->matWorld : MatWorldOfAlo(paloTo);
    m[3] = glm::vec4(glm::vec3(m[3]) + dpos + glm::vec3(0, 0, 10.0f), 1.0f);
    ALO* palo = static_cast<ALO*>(plo);
    ACTOR* pa = PactorFromLo(plo);
    if (!pa || !PxfPos(palo))
    {
        TeleportActor(plo, panchor);
        return;
    }
    const glm::vec3 vecBase(pa->vecBase);
    if (std::getenv("SLY2N_COOPDBG"))
        std::printf("coopdbg place %d: to %.0f %.0f %.0f from %.0f %.0f %.0f parent %d posxf %p objxf %p\n", plo->oid, m[3].x, m[3].y, m[3].z,
                    PosLoWorld(plo).x, PosLoWorld(plo).y, PosLoWorld(plo).z, palo->paloParent ? palo->paloParent->oid : -1, (void*)PxfPos(palo), (void*)PxfObj(palo));
    // (a copy's records as its world has them: their world matrices made again from their own (a copy of a seated
    // character keeps its seat's reference record))
    if (PxfPos(palo) && PxfPos(palo)->pxfRef && FCopyRecordForeign(palo, PxfPos(palo)->pxfRef))
    {
        XF* pxf = PxfPos(palo);
        pxf->mat = pxf->matWorld;
        CaneXf::SetRef(pxf->pxfRef, nullptr);
    }
    UpdateAloHierarchyWorlds(palo);
    SetStepPos(pa, glm::vec3(m * glm::vec4(-vecBase, 1.0f)));
    if (std::getenv("SLY2N_COOPDBG"))
        std::printf("coopdbg placed %d: world %.0f %.0f %.0f pos rec %.0f %.0f %.0f obj rec %.0f %.0f %.0f ref %p axf %zu vecBase %.0f %.0f %.0f\n", plo->oid,
                    PosLoWorld(plo).x, PosLoWorld(plo).y, PosLoWorld(plo).z, PxfPos(palo)->matWorld[3].x, PxfPos(palo)->matWorld[3].y,
                    PxfPos(palo)->matWorld[3].z, PxfObj(palo)->matWorld[3].x, PxfObj(palo)->matWorld[3].y, PxfObj(palo)->matWorld[3].z,
                    (void*)PxfPos(palo)->pxfRef, palo->axf.size(), vecBase.x, vecBase.y, vecBase.z);
    pa->safe.c = 0;
    SetStepRotation(pa, glm::mat3(m));
    SetAloVelocityTo(palo, glm::vec3(0.0f));
    SetAloAngVelocityTo(palo, glm::vec3(0.0f));
    pa->posCmTarget = glm::vec4(glm::vec3(m[3]) + glm::vec3(0, 0, 1) * pa->sHeight, 1.0f + m[3].w);
    pa->pxpFloor = nullptr;
}

// The copy's objects by the original's (PloCloneLo's walk: the owned objects in order, those posted at load and a
// grouper's / zone's skipped ones left out), so the copy's part table (LO::apart: the loader's BindLoParts, which a
// copy does not run) names its own objects where it has them and shares the rest (the animations, the state machines).
void MapCopy(LO* porig, LO* pcopy, std::unordered_map<LO*, LO*>& mp)
{
    mp[porig] = pcopy;
    size_t j = 0;
    for (size_t i = 0; i < porig->aploOwned.size(); ++i)
    {
        LO* pc = porig->aploOwned[i];
        if (FIsLoDerivedFrom(porig, 0x1F) && !FIsLoDerivedFrom(pc, 0x1E)) continue;
        if (FIsLoDerivedFrom(porig, 0x0F) && i > 0) continue;
        if (pc->fRemoved && !FIsLoDerivedFrom(pc, 0x30)) continue;   // (g_fCloneRemovedModels: the models are copied)
        if (j >= pcopy->aploOwned.size()) return;
        MapCopy(pc, pcopy->aploOwned[j++], mp);
    }
}

void DumpTree(LO* plo, int depth)
{
    std::printf("tree %*s%d cid 0x%X removed %d inworld %d owned %zu alo %d\n", depth * 2, "", plo->oid, plo->Cid(), int(plo->fRemoved), int(plo->fInWorld),
                plo->aploOwned.size(), int(FIsLoDerivedFrom(plo, 0x30)));
    for (LO* pc : plo->aploOwned) DumpTree(pc, depth + 1);
}

void CopyParts(LO* porig, LO* pcopy)
{
    if (std::getenv("SLY2N_COOPTREE")) { DumpTree(porig, 0); DumpTree(pcopy, 0); }
    if (!FIsLoDerivedFrom(porig, 0x30) || !FIsLoDerivedFrom(pcopy, 0x30)) return;
    std::unordered_map<LO*, LO*> mp;
    MapCopy(porig, pcopy, mp);
    ALO* po = static_cast<ALO*>(porig);
    ALO* pc = static_cast<ALO*>(pcopy);
    pc->apart = po->apart;
    for (auto& part : pc->apart)
        if (auto it = mp.find(part.second); it != mp.end()) part.second = it->second;
    // the skinning: the original's bindings (made at its load, in the rest pose) on the copy's own bone records (a
    // binding is the bone's rest pose inverse: the copy's bones move the copy's mesh wherever it is)
    std::unordered_map<const XF*, const XF*> mpxf;
    for (const auto& [plo, pcp] : mp)
    {
        if (!FIsLoDerivedFrom(plo, 0x30) || !FIsLoDerivedFrom(pcp, 0x30)) continue;
        const ALO* pa = static_cast<const ALO*>(plo);
        const ALO* pb = static_cast<const ALO*>(pcp);
        for (size_t i = 0; i < pa->axf.size() && i < pb->axf.size(); ++i) mpxf[pa->axf[i].get()] = pb->axf[i].get();
    }
    for (const auto& [plo, pcp] : mp)
    {
        if (!FIsLoDerivedFrom(plo, 0x30) || !FIsLoDerivedFrom(pcp, 0x30)) continue;
        const auto* paabind = PaabindOfAlo(static_cast<const ALO*>(plo));
        if (!paabind) continue;
        std::vector<std::vector<GLOBBONEBIND>> aabind = *paabind;
        for (auto& abind : aabind)
            for (GLOBBONEBIND& b : abind)
                if (auto it = mpxf.find(b.pxfBone); it != mpxf.end()) b.pxfBone = it->second;
        SetAloBoneBindings(static_cast<const ALO*>(pcp), aabind);
    }
}

// Player i's spot near player 1: a place player 1 stood on lately (its trail: the object's place while on a floor),
// about 90 units per player away from it (each its own), so it is on a floor and on the walkable side of the walls;
// player 1's own place when the trail has none. The offset from player 1's object record.
std::vector<glm::vec3> s_aposTrail;   // (newest last)
uint32_t s_serialTrail = 0;

glm::vec3 PosAnchor(LO* p1)
{
    ALO* palo = static_cast<ALO*>(p1);
    return glm::vec3(PxfObj(palo) ? PxfObj(palo)->matWorld[3] : MatWorldOfAlo(palo)[3]);
}

void NoteTrail(SW* psw, LO* p1)
{
    if (s_serialTrail != psw->serial) s_aposTrail.clear(), s_serialTrail = psw->serial;
    if (!p1 || !FIsLoDerivedFrom(p1, 0x34)) return;
    const STEP* ps = PstepFromLo(p1);
    if (!ps || !ps->pxpFloor) return;
    const glm::vec3 pos = PosAnchor(p1);
    if (!s_aposTrail.empty() && glm::distance(s_aposTrail.back(), pos) < 25.0f) return;
    s_aposTrail.push_back(pos);
    if (s_aposTrail.size() > 64) s_aposTrail.erase(s_aposTrail.begin());
}

glm::vec3 SpotFor(int i, LO* p1)
{
    if (!p1 || !FIsLoDerivedFrom(p1, 0x30)) return glm::vec3(0.0f);
    const glm::vec3 c = PosAnchor(p1);
    const float sWant = 90.0f * float(i);
    glm::vec3 best = c;
    float gBest = 1e9f;
    for (const glm::vec3& q : s_aposTrail)
    {
        const float d = glm::distance(glm::vec2(q), glm::vec2(c));
        if (std::fabs(q.z - c.z) > 120.0f || d < 40.0f) continue;
        const float g = std::fabs(d - sWant);
        if (g < gBest) gBest = g, best = q;
    }
    return best - c;
}

// Player i's camera made from player 1's, following its own object.
void StartCamera(int i)
{
    PLAYER& p = s_ap[size_t(i)];
    p.cm = g_cm;
    if (!p.ppol) p.ppol = std::make_unique<CMPOLICIES>(g_cmpolicies);
    else *p.ppol = g_cmpolicies;
    BuildCmZonesFor(i, g_psw);
    p.fCm = true;
    Scope scope(i);
    LO* pself = PloPoCurrent(g_psw);   // (in the scope: player i's object; the slot holds player 1's)
    LO* pfirst = p.plo;
    // player 1's entries on the copied stack (its follow camera, its zones' cameras) go: this camera follows its own
    // player and its own zones push their entries
    if (pfirst) RevokeCmPolicy(&g_cm, 4, 0, nullptr, pfirst, nullptr);
    for (int k = g_cm.ccpr - 1; k >= 0; --k)
        if (g_cm.acpr[size_t(k)].pcplcy == &g_cmpolicies.cpfollow && g_cm.acpr[size_t(k)].psoFocus != pself)
            RevokeCmPolicy(&g_cm, 15, g_cm.acpr[size_t(k)].cpp, &g_cmpolicies.cpfollow, g_cm.acpr[size_t(k)].psoFocus, nullptr);
    SetCmPolicy(&g_cm, 1, &g_cmpolicies.cpfollow, pself, nullptr);
    CutCm(&g_cm);
}

void Spawn(SW* psw, int i)
{
    PLAYER& p = s_ap[size_t(i)];
    LO* p1 = PloPoCurrent(psw);
    if (!p1) return;
    const int ichar = s_settings.acharacter[size_t(i)];
    LO* ptmpl = PloTemplate(psw, CidOfCharacter(ichar, psw));
    if (!ptmpl) ptmpl = PloTemplate(psw, 0x35);
    if (!ptmpl) return;
    SLY* pslyKeep = PslyGlobal();
    g_fCloneRemovedModels = true;
    LO* plo = PloPcCloneIntoWorld(psw, ptmpl, true, [ptmpl](const std::vector<LO*>& anew) {
        if (!anew.empty()) CopyParts(ptmpl, anew[0]);
        // the world start's part for them (StartSw's: PostLoadSwPhys, InitWorldActors / InitWorldGang)
        for (LO* p : anew) PostLoadLoPhys(p);
        for (LO* p : anew)
        {
            if (FIsLoDerivedFrom(p, 0x35)) InitCopiedSly(p);
            else if (FIsLoDerivedFrom(p, 0x36) || FIsLoDerivedFrom(p, 0x37)) InitCopiedGang(p);
        }
    });
    g_fCloneRemovedModels = false;
    SwapPslyGlobal(pslyKeep);   // (a Sly's construction takes the global Sly: player 1's stays it)
    if (!plo) return;
    // (its own name: the world's scripts find the gang by name (the safe house's, the hub's), and must keep finding the
    // world's own characters, not a player's copy)
    RenameLoOid(psw, plo, OID(0x7C00000 + i));
    // (its feet's offset is its original's: the load's base offset, which a copy's physics start measures from records
    // that may still be its original's seat (the safe house's table))
    if (STEP* ps = PstepFromLo(plo))
        if (const STEP* pt = PstepFromLo(ptmpl)) ps->vecBase = pt->vecBase;
    if (!plo->fInWorld) AddLo(psw, plo);
    p.plo = plo;
    p.psly = PslyFromLo(plo);
    p.serial = psw->serial;
    p.icharMade = ichar;
    p.fHidden = false;
    // its own health, full
    if (ACTOR* pa = PactorFromLo(plo))
    {
        p.nHealth = DmgCapacityOf(pa);
        if (ACTOR* pa1 = PactorFromLo(p1); pa1 && DmgCounterOf(pa1)) p.nHealth = std::max(1, *DmgCounterOf(pa1));
        SetDmgCounter(pa, &p.nHealth);
    }
    p.spot = SpotFor(i, p1);
    PlaceBeside(plo, p1, p.spot);
    p.cPlace = 3;
    EnablePoCoop(psw, plo, true);
    StartCamera(i);
    std::printf("coop: player %d joined as %s (object %d)\n", i + 1, PchzCharacterName(ichar), plo->oid);
}

void Despawn(SW* psw, int i)
{
    PLAYER& p = s_ap[size_t(i)];
    if (p.plo && psw && p.serial == psw->serial)
    {
        EnablePoCoop(psw, p.plo, false);
        if (p.plo->fInWorld) RemoveLo(psw, p.plo);
    }
    p.plo = nullptr;
    p.psly = nullptr;
    p.fHidden = false;
    p.fCm = false;
}

// The raw pad read (UpdateJoy's) from buttons (libpad layout) and sticks
void ReadPadFrom(JOYPS2* pjoy, uint16_t grf, float xl, float yl, float xr, float yr)
{
    auto byteOf = [](float g, bool fInvert) {
        const float u = fInvert ? (1.0f - g) * 0.5f : (g + 1.0f) * 0.5f;
        return static_cast<uint8_t>(std::lround(std::fmin(std::fmax(u, 0.0f), 1.0f) * 255.0f));
    };
    uint8_t ab[0x20]{};
    ab[1] = 0x73;
    ab[2] = static_cast<uint8_t>(~(grf & 0xFF));
    ab[3] = static_cast<uint8_t>(~(grf >> 8));
    ab[4] = byteOf(xr, false);
    ab[5] = byteOf(yr, true);
    ab[6] = byteOf(xl, false);
    ab[7] = byteOf(yl, true);
    ReadJoyPs2(pjoy, ab);
}

// The context's parts swapped between the game's globals and player i's slot
void SwapContext(int i)
{
    PLAYER& p = s_ap[size_t(i)];
    std::swap(g_joyps2, p.joy);
    std::swap(g_rumble, p.rumble);
    std::swap(g_joy, p.joyLib);
    std::swap(g_cm, p.cm);
    if (p.ppol) std::swap(g_cmpolicies, *p.ppol);
    SwapCmZones(i);
    SwapHudForPlayer(i);
    sly2actions::SwapState(p.actions);
    p.plo = SwapPoCurrentRaw(p.plo);
    if (p.psly || PslyGlobal()) p.psly = SwapPslyGlobal(p.psly);
}

std::string StrDeviceShort(const cc::Device& d) { return cc::deviceName(d); }

// The canvas (640 x 448, centred in the current picture) of a pixel of the scene target (y down)
glm::vec2 CanvasOfPixel(int px, int py)
{
    const float xL = ((-1.0f - g_display.uiOffset.x) / g_display.uiScale.x + 1.0f) * 320.0f;
    const float xR = ((1.0f - g_display.uiOffset.x) / g_display.uiScale.x + 1.0f) * 320.0f;
    const float yT = ((1.0f + g_display.uiOffset.y) / g_display.uiScale.y - 1.0f) * -224.0f;
    const float yB = ((-1.0f + g_display.uiOffset.y) / g_display.uiScale.y - 1.0f) * -224.0f;
    return glm::vec2(xL + (xR - xL) * float(px) / float(std::max(1, g_gl.renderWidth)), yT + (yB - yT) * float(py) / float(std::max(1, g_gl.renderHeight)));
}
}  // namespace

// ------------------------------------------------------------------------------------------------ the choice
cane::coop::Settings& Settings() { return s_settings; }
cane::coop::Seats& Seats() { return s_seats; }
int CPlayers() { return s_settings.players; }

const char* PchzCharacterName(int ichar)
{
    static const char* s_apchz[kCharacters] = {"Same as Player 1", "Sly", "Bentley", "Murray"};
    return s_apchz[std::clamp(ichar, 0, kCharacters - 1)];
}

void SaveSettings()
{
    if (!s_userDir.empty()) cc::saveSettings(s_userDir, s_settings);
}

void Startup(const std::filesystem::path& userDir)
{
    s_userDir = userDir;
    s_settings = cc::loadSettings(userDir);
    s_seats.setPlayers(s_settings.players);
    // (tests) SLY2N_COOP=N[:c2,c3,c4]: N players, seated without devices (their input: SLY2N_COOPPRESS), the extra
    // players' characters
    if (const char* sz = std::getenv("SLY2N_COOP"))
    {
        int n = 1, ac[3] = {0, 0, 0};
        const int c = std::sscanf(sz, "%d:%d,%d,%d", &n, &ac[0], &ac[1], &ac[2]);
        s_settings.players = std::clamp(n, 1, kMaxPlayers);
        for (int k = 0; k < 3 && k + 1 < c; ++k) s_settings.acharacter[size_t(k + 1)] = std::clamp(ac[k], 0, kCharacters - 1);
        s_seats.setPlayers(s_settings.players);
        s_fTestSeats = true;
    }
    // SLY2N_COOPPRESS="2:CROSS@100+8,LY=0@60+40;3:..." the extra players' presses (joy.h's syntax)
    if (const char* sz = std::getenv("SLY2N_COOPPRESS"))
    {
        std::string s = sz;
        size_t pos = 0;
        while (pos < s.size())
        {
            size_t end = s.find(';', pos);
            if (end == std::string::npos) end = s.size();
            const std::string part = s.substr(pos, end - pos);
            if (part.size() > 2 && part[1] == ':')
            {
                const int i = part[0] - '1';
                if (i >= 1 && i < kMaxPlayers) FParseJoyPresses(part.substr(2), s_ap[size_t(i)].apress);
            }
            pos = end + 1;
        }
    }
}

void SetPlayers(int n)
{
    n = std::clamp(n, 1, kMaxPlayers);
    const int nOld = s_settings.players;
    s_settings.players = n;
    s_seats.setPlayers(n);
    // player 1: the device used last (the one that chose this row)
    if (n > 1 && !s_seats.seated(0))
    {
        const int jid = cane::input::tracker().jid();
        s_seats.assign(0, jid >= 0 ? cc::gamepadDevice(jid, glfwGetJoystickGUID(jid) ? glfwGetJoystickGUID(jid) : "") : cc::keyboardDevice());
    }
    if (n == 1) s_seats.release(0);
    for (int i = n; i < nOld; ++i) Despawn(g_psw, i);
    SaveSettings();
}

void SetCharacter(int iplayer, int ichar)
{
    if (iplayer < 0 || iplayer >= kMaxPlayers) return;
    s_settings.acharacter[size_t(iplayer)] = std::clamp(ichar, 0, kCharacters - 1);
    SaveSettings();
}
int ICharacter(int iplayer) { return s_settings.acharacter[size_t(std::clamp(iplayer, 0, kMaxPlayers - 1))]; }

// ------------------------------------------------------------------------------------------------ the players
int CPlayersInWorld()
{
    if (!FOn() || !g_psw) return 1;
    int c = 1;
    for (int i = 1; i < kMaxPlayers; ++i)
        if (FExtraInWorld(i)) ++c;
    return c;
}

LO* PloPlayer(int i)
{
    if (i == 0) return g_psw ? (s_icur == 0 ? PloPoCurrent(g_psw) : s_ap[size_t(s_icur)].plo) : nullptr;
    if (i < 0 || i >= kMaxPlayers || !FExtraInWorld(i)) return nullptr;
    return i == s_icur ? PloPoCurrent(g_psw) : s_ap[size_t(i)].plo;
}

int IPlayerOfLo(const LO* plo)
{
    if (!plo) return -1;
    for (int i = 1; i < kMaxPlayers; ++i)
    {
        // (in player i's context its object is the current player, the slot holds player 1's)
        const LO* pi = i == s_icur ? (g_psw ? PloPoCurrent(g_psw) : nullptr) : s_ap[size_t(i)].plo;
        if (pi && pi == plo && s_ap[size_t(i)].serial == (g_psw ? g_psw->serial : 0)) return i;
    }
    return g_psw && plo == PloPlayer(0) ? 0 : -1;
}

int ICur() { return s_icur; }

namespace {
// the players' ears as of the last step (the sound may ask from its own thread)
struct EAR { glm::vec3 pos{0.0f}; glm::mat3 mat{1.0f}; };
std::array<EAR, kMaxPlayers> s_aear;
std::atomic<int> s_cear{0};
}  // namespace

void NearestEar(const glm::vec3& posSound, glm::vec3* ppos, glm::mat3* pmat)
{
    const int c = s_cear.load();
    if (c < 2) return;
    float dBest = glm::distance(posSound, *ppos);
    for (int k = 1; k < c; ++k)
    {
        const float d = glm::distance(posSound, s_aear[size_t(k)].pos);
        if (d < dBest) dBest = d, *ppos = s_aear[size_t(k)].pos, *pmat = s_aear[size_t(k)].mat;
    }
}

int IPlayerOfUpdate(LO* plo)
{
    const int i = IPlayerOfLo(plo);
    if (i > 0) return i;
    if (CPlayersInWorld() < 2) return 0;
    // (a script an extra player's interaction started - a door, a safe, a talk -: its commands' "player", camera and
    // pad are that player's, so the scene plays in its view and moves its character)
    if (FCidDerivedFrom(plo->Cid(), 0x72))
    {
        LO* pstarter = PloScptStarter(plo);
        const int is = pstarter ? IPlayerOfLo(PloRoot(pstarter)) : -1;
        return is > 0 ? is : 0;
    }
    if (!FCidDerivedFrom(plo->Cid(), 0x38)) return 0;
    GUARD* pg = PguardFromLo(plo);
    if (!pg) return 0;
    LO* ptarget = PloGuardTarget(pg);
    const int it = ptarget ? IPlayerOfLo(ptarget) : -1;
    return it > 0 ? it : 0;
}

void ForEachPlayer(const std::function<void(int, LO*)>& fn)
{
    if (LO* p1 = PloPlayer(0)) fn(0, p1);
    if (!FOn()) return;
    for (int i = 1; i < kMaxPlayers; ++i)
        if (FExtraInWorld(i))
        {
            Scope scope(i);
            fn(i, PloPoCurrent(g_psw));
        }
}

Scope::Scope(int iplayer)
{
    m_i = 0;
    if (iplayer <= 0 || iplayer >= kMaxPlayers || s_icur != 0 || !s_ap[size_t(iplayer)].fCm) return;
    m_i = iplayer;
    if (std::getenv("SLY2N_COOPDBG")) std::printf("coopdbg enter %d g %.0f slot %.0f\n", m_i, g_cm.pos.x, s_ap[size_t(m_i)].cm.pos.x);
    SwapContext(m_i);
    s_icur = m_i;
}

Scope::~Scope()
{
    if (!m_i) return;
    SwapContext(m_i);
    s_icur = 0;
    if (std::getenv("SLY2N_COOPDBG")) std::printf("coopdbg leave %d g %.0f slot %.0f\n", m_i, g_cm.pos.x, s_ap[size_t(m_i)].cm.pos.x);
}

// ------------------------------------------------------------------------------------------------ input
int JidPlayer1()
{
    if (!FOn() || s_fTestSeats || !s_seats.seated(0)) return -2;
    const cc::Device& d = s_seats.device(0);
    return d.kind == cc::DeviceKind::Gamepad ? d.jid : -1;
}

bool FContextUsesMouse()
{
    if (!FOn() || s_fTestSeats) return s_icur == 0;
    return s_seats.device(s_icur).kind == cc::DeviceKind::KeyboardMouse || (s_icur == 0 && !s_seats.seated(0));
}

bool FMenusUp() { return FMenuShown() || FShopShown() || FGadgetMenuShown() || FJobHelpShown(); }

void UpdateInput(GLFWwindow* pwindow, int frame)
{
    if (!FOn())
    {
        SetRumblePadInstance(-1);
        return;
    }
    for (int i = 1; i < kMaxPlayers; ++i) s_ap[size_t(i)].grfPrev = s_ap[size_t(i)].grf;
    // joining: a press on a device not seated takes the first waiting seat
    if (!s_fTestSeats)
    {
        for (int jid : s_poller.takeGone()) s_seats.disconnected(jid);
        for (const cc::Device& d : s_poller.poll(pwindow))
            if (const int seat = s_seats.offer(d); seat >= 0)
                std::printf("coop: %s is player %d\n", cc::deviceName(d).c_str(), seat + 1);
    }
    for (int i = 1; i < kMaxPlayers; ++i)
    {
        PLAYER& p = s_ap[size_t(i)];
        p.grf = 0;
        p.xl = p.yl = p.xr = p.yr = 0.0f;
        uint8_t abAxis[4] = {0x80, 0x80, 0x80, 0x80};
        p.fScripted = false;
        for (const JOYPRESS& jp : p.apress)
            if (frame >= jp.frame && frame < jp.frame + jp.c)
            {
                p.fScripted = true;
                if (jp.axis < 0) p.grf |= jp.grfbtn;
                else abAxis[jp.axis] = jp.bAxis;
            }
        if (p.fScripted)
        {
            auto gOf = [](uint8_t b, bool fInvert) { const float g = (b * 2) / 255.0f - 1.0f; return fInvert ? -g : g; };
            p.xl = gOf(abAxis[0], false);
            p.yl = gOf(abAxis[1], true);
            p.xr = gOf(abAxis[2], false);
            p.yr = gOf(abAxis[3], true);
        }
        else if (i < s_settings.players && s_seats.seated(i) && pwindow)
        {
            const cc::Device& d = s_seats.device(i);
            const int jid = d.kind == cc::DeviceKind::Gamepad ? d.jid : -1;
            ReadPcInputDevice(pwindow, jid, &p.grf, &p.xl, &p.yl, &p.xr, &p.yr);
            // (the advanced action profile, when on: this player's own actions from its own device, in its context)
            if (sly2actions::profile.enabled && FExtraInWorld(i) && p.fCm && s_icur == 0)
            {
                Scope scope(i);
                SampleActionsFromDevice(pwindow, jid);
            }
        }
        // the pad the player's context reads (while out of the context: in the slot)
        JOYPS2* pjoy = i == s_icur ? &g_joyps2 : &p.joy;
        JOY* pjl = i == s_icur ? &g_joy : &p.joyLib;
        ReadPadFrom(pjoy, p.grf, p.xl, p.yl, p.xr, p.yr);
        pjl->grfbtnPressed = p.grf & ~pjl->grfbtn;
        pjl->grfbtnReleased = pjl->grfbtn & ~p.grf;
        pjl->grfbtn = p.grf;
        pjl->xLeft = p.xl, pjl->yLeft = p.yl, pjl->xRight = p.xr, pjl->yRight = p.yr;
        pjl->fConnected = true;
        // (the debug menu: R1 + Select opens it as this player's; while it is, this player's pad drives it)
        if (i < s_settings.players) DebugMenuPlayerInput(i, p.grf, p.xl, p.yl);
    }
    // at the safe house's table (player 1 chooses there): the others choose theirs with left / right
    if (g_psw && !FMenusUp())
        if (LO* p1 = PloPoCurrent(g_psw); p1 && p1->Cid() == 0x46)
            for (int i = 1; i < s_settings.players; ++i)
            {
                const PLAYER& p = s_ap[size_t(i)];
                if (!s_fTestSeats && !s_seats.seated(i)) continue;
                const uint16_t grfNew = uint16_t(p.grf & ~p.grfPrev);
                const bool fRight = (grfNew & BTN_Right) || (p.xl > 0.6f && !(s_afStickPrev[size_t(i)] > 0.6f));
                const bool fLeft = (grfNew & BTN_Left) || (p.xl < -0.6f && !(s_afStickPrev[size_t(i)] < -0.6f));
                if (fRight || fLeft) SetCharacter(i, (s_settings.acharacter[size_t(i)] + (fRight ? 1 : kCharacters - 1)) % kCharacters);
            }
    for (int i = 1; i < kMaxPlayers; ++i) s_afStickPrev[size_t(i)] = s_ap[size_t(i)].xl;
    // the very pad of each seated player for its vibration: two pads of the same model share the GUID, so the unit is
    // told by a press on it (rumble.h RumblePadInstanceIfShared), learnt at the first press after the seat is taken
    for (int i = 0; i < s_settings.players && !s_fTestSeats; ++i)
    {
        PLAYER& p = s_ap[size_t(i)];
        const bool fPad = s_seats.seated(i) && s_seats.device(i).kind == cc::DeviceKind::Gamepad;
        const int jid = fPad ? s_seats.device(i).jid : -1;
        if (jid != p.jidRumble) p.jidRumble = jid, p.instanceRumble = -1;
        if (jid < 0 || p.instanceRumble >= 0) continue;
        GLFWgamepadstate gp{};
        bool fHeld = false;
        if (cane::input::readGamepadState(jid, &gp))
            for (int b = 0; b <= GLFW_GAMEPAD_BUTTON_LAST && !fHeld; ++b) fHeld = gp.buttons[b] == GLFW_PRESS;
        if (fHeld) p.instanceRumble = RumblePadInstanceIfShared(jid);
    }
    SetRumblePadInstance(s_ap[0].instanceRumble);
    // each player's vibration on its own pad
    for (int i = 1; i < s_settings.players; ++i)
        if (!s_fTestSeats && s_seats.seated(i) && s_seats.device(i).kind == cc::DeviceKind::Gamepad && FExtraInWorld(i))
        {
            PLAYER& p = s_ap[size_t(i)];
            if (p.rumble.rums == RUMS_Dead) p.rumble = g_rumble, p.rumble.prumpat = nullptr, p.rumble.rums = g_rumble.rums == RUMS_Dead ? RUMS_Dead : RUMS_Idle;
            if (g_joyps2.joys == 3 && g_joyps2.joyk >= 3) UpdateRumbleOnPad(&p.rumble, s_seats.device(i).jid, p.instanceRumble);
        }
    // any player can pause: its Start opens the pause menu (everyone's game stops) and its pad drives the menus
    // until they close
    if (!FMenusUp()) s_iplayerMenuOwner = 0, s_fGadgetMenuReq = false;
    // (an extra player's Select, R1 released as the original's shortcut wants, or its advanced profile's gadget menu
    // action: its own gadget menu, of its own character)
    auto fGadgetPressed = [](int i) {
        PLAYER& p = s_ap[size_t(i)];
        bool fHeld = (p.grf & BTN_Select) && !(p.grf & BTN_R1);
        bool fWas = (p.grfPrev & BTN_Select) && !(p.grfPrev & BTN_R1);
        if (sly2actions::profile.enabled && p.fCm && s_icur == 0)
        {
            Scope scope(i);
            if (sly2actions::Active()) fHeld = sly2actions::Held(sly2actions::Action::GadgetMenu), fWas = p.fGadgetHeld;
        }
        p.fGadgetHeld = fHeld;
        return fHeld && !fWas;
    };
    if (!FMenusUp() && g_psw && !FTitleShown() && (g_grfjoyt & 2) && !FFullScreenMoment())
        for (int i = 1; i < s_settings.players; ++i)
        {
            if (!FExtraInWorld(i)) continue;
            const bool fGadget = fGadgetPressed(i);
            if ((s_ap[size_t(i)].grf & BTN_Start) && !(s_ap[size_t(i)].grfPrev & BTN_Start))
            {
                s_iplayerMenuOwner = i;
                break;
            }
            if (fGadget && !FDebugMenuOpen())
            {
                s_iplayerMenuOwner = i;
                s_fGadgetMenuReq = true;
                break;
            }
        }
    if (s_iplayerMenuOwner > 0)
    {
        const PLAYER& p = s_ap[size_t(s_iplayerMenuOwner)];
        ReadPadFrom(&g_joyps2, p.grf, p.xl, p.yl, p.xr, p.yr);
        g_joy.grfbtnPressed = p.grf & ~g_joy.grfbtn;
        g_joy.grfbtnReleased = g_joy.grfbtn & ~p.grf;
        g_joy.grfbtn = p.grf;
        g_joy.xLeft = p.xl, g_joy.yLeft = p.yl, g_joy.xRight = p.xr, g_joy.yRight = p.yr;
    }
}

int IMenuOwner() { return FOn() ? s_iplayerMenuOwner : 0; }

LO* PloMenuPlayer(LO* ploP1)
{
    const int i = IMenuOwner();
    return i > 0 && FExtraInWorld(i) ? s_ap[size_t(i)].plo : ploP1;
}

bool FTakeGadgetMenuRequest()
{
    const bool f = s_fGadgetMenuReq;
    s_fGadgetMenuReq = false;
    return f;
}

void UpdatePadctlFor(LO* plo, const std::function<void()>& fn)
{
    Scope scope(IPlayerOfLo(plo));
    fn();
}

void ForEachExtraInContext(const std::function<void()>& fn) { UpdateExtraCameras(fn); }

void UpdateExtraCameras(const std::function<void()>& fn)
{
    if (!FOn()) return;
    for (int i = 1; i < kMaxPlayers; ++i)
        if (FExtraInWorld(i) && s_ap[size_t(i)].fCm)
        {
            Scope scope(i);
            if (std::getenv("SLY2N_COOPDBG")) std::printf("coopdbg cam %d icur %d cm %.0f %.0f top focus %d\n", i, s_icur, g_cm.pos.x, g_cm.pos.y, g_cm.ccpr ? (g_cm.acpr[0].psoFocus ? g_cm.acpr[0].psoFocus->oid : -1) : -2);
            fn();
        }
}

int CActivationViewpoints()
{
    if (!FOn() || !g_psw || s_icur != 0) return 0;
    return CPlayersInWorld() - 1;
}

void ActivationViewpoint(int k, float pos[3], float posPlayer[3], uint32_t* pgrf)
{
    int c = 0;
    for (int i = 1; i < kMaxPlayers; ++i)
    {
        if (!FExtraInWorld(i)) continue;
        if (c++ != k) continue;
        const PLAYER& p = s_ap[size_t(i)];
        const glm::vec3 pc = p.cm.pos, pp = PosLoWorld(p.plo);
        pos[0] = pc.x, pos[1] = pc.y, pos[2] = pc.z;
        posPlayer[0] = pp.x, posPlayer[1] = pp.y, posPlayer[2] = pp.z;
        *pgrf = static_cast<uint32_t>(p.cm.nCur);
        return;
    }
}

uint32_t GrfCmExtra()
{
    uint32_t grf = 0;
    for (int i = 1; i < kMaxPlayers; ++i)
        if (FExtraInWorld(i)) grf |= static_cast<uint32_t>(s_ap[size_t(i)].cm.nCur);
    return grf;
}

// ------------------------------------------------------------------------------------------------ the step
bool FFullScreenMoment()
{
    if (!g_psw) return true;
    if (FTitleShown() || FCutsceneActive()) return true;
    if (g_transition.fPending || g_transition.wipes != WIPES_Idle) return true;
    return false;
}

int ISceneOwner()
{
    if (!FOn() || !g_psw || FTitleShown() || g_transition.fPending || g_transition.wipes != WIPES_Idle) return 0;
    LO* pstarter = PloScptSceneStarter(IdCutsceneNow());
    const int i = pstarter ? IPlayerOfLo(PloRoot(pstarter)) : -1;
    return i > 0 && s_ap[size_t(i)].plo && s_ap[size_t(i)].serial == g_psw->serial && s_ap[size_t(i)].plo->fInWorld ? i : 0;
}

void UpdateAfterStep(SW* psw)
{
    if (!psw) return;
    // gone players (fewer chosen, or their world unloaded): forgotten
    for (int i = 1; i < kMaxPlayers; ++i)
    {
        PLAYER& p = s_ap[size_t(i)];
        if (p.plo && p.serial != psw->serial)
        {
            p.plo = nullptr;
            p.psly = nullptr;
            p.fHidden = false;
            p.fCm = false;
        }
        if (p.plo && (i >= s_settings.players || (!s_fTestSeats && !s_seats.seated(i)))) Despawn(psw, i);
    }
    if (!FOn())
    {
        s_cear.store(1);
        return;
    }
    LO* p1 = PloPoCurrent(psw);
    NoteTrail(psw, p1);
    const bool fFull = FFullScreenMoment();
    // (a scene an extra player started: that player stays in it, its view full screen; the others leave the picture)
    const int iScene = ISceneOwner();
    // player 1 free to play (the pad not locked, on a floor) for half a second: the others may join it; player 1 moved
    // far in one step (the game put it somewhere: a door's exit, a checkpoint): the others are brought along
    // (player 1 driving something that is not a character - the hacking minigame's ship, a vehicle -: the others stay
    // where they are, nobody joins or is brought along)
    const bool fP1Char = p1 && (FIsLoDerivedFrom(p1, 0x35) || FIsLoDerivedFrom(p1, 0x36) || FIsLoDerivedFrom(p1, 0x37));
    const STEP* pstep1 = fP1Char ? PstepFromLo(p1) : nullptr;
    s_cstepFree = (pstep1 && pstep1->pxpFloor && g_grfjoyLock == 0 && !fFull) ? s_cstepFree + 1 : 0;
    const glm::vec3 pos1 = p1 && FIsLoDerivedFrom(p1, 0x30) ? PosAnchor(p1) : glm::vec3(0.0f);
    const bool fJump = fP1Char && p1 == s_p1Last && glm::distance(pos1, s_pos1Last) > 800.0f;
    s_p1Last = p1;
    s_pos1Last = pos1;
    for (int i = 1; i < s_settings.players; ++i)
    {
        PLAYER& p = s_ap[size_t(i)];
        // (a changed character: made again)
        if (p.plo && p.icharMade != s_settings.acharacter[size_t(i)] && !fFull) Despawn(psw, i);
        if (!p.plo)
        {
            if (s_cstepFree >= 30 && p1->fInWorld && (s_fTestSeats || s_seats.seated(i))) Spawn(psw, i);
            continue;
        }
        if (fJump && !p.fHidden)
        {
            p.spot = SpotFor(i, p1);
            PlaceBeside(p.plo, p1, p.spot);
            p.cPlace = 3;
            Scope scope(i);
            CutCm(&g_cm);
        }
        // (a copy's first steps: kept at its spot while its activation and start settle)
        if (p.cPlace > 0 && !p.fHidden && fP1Char && p1->fInWorld)
        {
            --p.cPlace;
            PlaceBeside(p.plo, p1, p.spot);
            Scope scope(i);
            CutCm(&g_cm);
        }
        // a cutscene: the other players leave the picture; back next to player 1 after it
        if (fFull && !p.fHidden && i != iScene)
        {
            p.fHidden = true;
            if (p.plo->fInWorld) RemoveLo(psw, p.plo);
        }
        else if (!fFull && p.fHidden && p1 && p1->fInWorld && s_cstepFree >= 10)
        {
            p.fHidden = false;
            if (!p.plo->fInWorld) AddLo(psw, p.plo);
            p.spot = SpotFor(i, p1);
            PlaceBeside(p.plo, p1, p.spot);
            p.cPlace = 3;
            EnablePoCoop(psw, p.plo, true);
            Scope scope(i);
            CutCm(&g_cm);
        }
    }
    s_fWasFullScreen = fFull;
    // the ears (NearestEar): the extra players in the world, after player 1's own listener
    {
        int c = 1;
        for (int i = 1; i < kMaxPlayers && FOn() && !fFull; ++i)
            if (FExtraInWorld(i))
            {
                s_aear[size_t(c)].pos = PosAloCenter(static_cast<ALO*>(s_ap[size_t(i)].plo));
                s_aear[size_t(c)].mat = glm::transpose(s_ap[size_t(i)].cm.mat);
                ++c;
            }
        s_cear.store(c);
    }
    // (tests: SLY2N_COOPHURT="i@frame,n": player i (2..4) hit for n at that frame, a plain knock-back hit)
    if (static const char* s_sz = std::getenv("SLY2N_COOPHURT"); s_sz && g_psw)
    {
        int ip = 0, f = 0, n = 0;
        if (std::sscanf(s_sz, "%d@%d,%d", &ip, &f, &n) == 3 && f == g_frameJoy && ip >= 2 && ip <= kMaxPlayers && FExtraInWorld(ip - 1))
        {
            Scope scope(ip - 1);
            if (ACTOR* pa = PactorFromLo(PloPoCurrent(g_psw)))
            {
                CTMSG m{};
                m.grfFilter = 0x100;
                m.nState = -n;
                m.vec = glm::vec3(0, 0, 300);
                const bool f = FAcceptDamage(pa, &m);
                std::printf("coop: player %d hit for %d: %s, health %d\n", ip, n, f ? "taken" : "refused", DmgCounterOf(pa) ? *DmgCounterOf(pa) : -1);
            }
        }
    }
    // (tests: SLY2N_COOPSCPT="i@frame:oid": the script oid started at that frame as if player i's interaction had: an
    // interaction scene started by an extra player)
    if (static const char* s_sz = std::getenv("SLY2N_COOPSCPT"); s_sz && g_psw)
    {
        int ip = 0, f = 0, oid = 0;
        if (std::sscanf(s_sz, "%d@%d:%d", &ip, &f, &oid) == 3 && f == g_frameJoy && ip >= 1 && ip <= kMaxPlayers)
            if (LO* pscpt = PloFindSwObjectByOid(psw, OID(oid)); pscpt && (ip == 1 || FExtraInWorld(ip - 1)))
            {
                LO* pstarter = ip == 1 ? p1 : s_ap[size_t(ip - 1)].plo;
                Scope scope(ip - 1);   // (an interaction starts its script from its player's update: in its context)
                StartScpt(pscpt, pstarter);
                std::printf("coop: script %d started by player %d\n", oid, ip);
            }
    }
    // (debug: SLY2N_COOPPRINT=N: every N steps each player's object, place and camera)
    if (static const int s_c = std::getenv("SLY2N_COOPPRINT") ? std::atoi(std::getenv("SLY2N_COOPPRINT")) : 0; s_c > 0)
    {
        static int s_i = 0;
        if (++s_i % s_c == 0)
            for (int i = 0; i < kMaxPlayers; ++i)
            {
                LO* plo = PloPlayer(i);
                if (!plo) continue;
                const glm::vec3 p = PosLoWorld(plo);
                const CM& cm = i == 0 ? g_cm : s_ap[size_t(i)].cm;
                std::printf("coop p%d obj %d %p at %.0f %.0f %.0f cam %.0f %.0f %.0f in %d hidden %d iupd %d active %d st %d r %.0f pc %d\n", i + 1, plo->oid, (void*)plo, p.x, p.y, p.z,
                            cm.pos.x, cm.pos.y, cm.pos.z, int(plo->fInWorld), int(i > 0 && s_ap[size_t(i)].fHidden), plo->iupd,
                            int(PloRoot(plo)->fNodeActive), plo->st, plo->sRadius, NPoEnabled(plo));
                if (SLY* ps = PslyFromLo(plo)) std::printf("   sly state %d jump %d asegs %zu parts %zu kids %zu\n", ps->state, ps->jump.state, static_cast<ALO*>(plo)->apart.size(),
                                                           static_cast<ALO*>(plo)->apart.size(), static_cast<ALO*>(plo)->aploChild.size());
                if (PODATA* ppd = PpodataFromLo(plo); ppd && ppd->ppadctl)
                    std::printf("   padctl x %.2f y %.2f u %.2f grf 0x%X joy %.2f %.2f\n", ppd->ppadctl->x, ppd->ppadctl->y, ppd->ppadctl->uJoy, ppd->ppadctl->grfbtn,
                                i == 0 ? g_joyps2.x : s_ap[size_t(i)].joy.x, i == 0 ? g_joyps2.y : s_ap[size_t(i)].joy.y);
            }
    }
}

// ------------------------------------------------------------------------------------------------ the frame
bool FSplitFrame() { return FOn() && CPlayersInWorld() > 1 && (!FFullScreenMoment() || ISceneOwner() > 0); }

cane::coop::Rect RectView(int iplayer) { return s_layout.aview[size_t(std::clamp(iplayer, 0, kMaxPlayers - 1))]; }
bool FViewHud() { return s_fViewHud; }
bool FBarHud() { return s_fBarHud; }

bool FSharedHudObj(const LO* plo)
{
    if (!plo) return false;
    // the coins 0x36D, the clue bottles 0x36E, the job timer 0x36F, the objective 0x371; the task counters (class 0x81)
    return plo->oid == 0x36D || plo->oid == 0x36E || plo->oid == 0x36F || plo->oid == 0x371 || plo->Cid() == 0x81;
}

void BeginHudBarSlots()
{
    s_xBarLeft = s_xBarRight = -1e9f;
}

bool FPlaceInHudBar(const LO* plo, glm::vec2 lo, glm::vec2 hi, float* ps, glm::vec2* pd)
{
    if (!s_fBarHud || s_layout.bar.empty()) return false;
    // the bar in canvas pixels
    const glm::vec2 a = CanvasOfPixel(s_layout.bar.x, s_layout.bar.y), b = CanvasOfPixel(s_layout.bar.x + s_layout.bar.w, s_layout.bar.y + s_layout.bar.h);
    const float h = b.y - a.y, w = b.x - a.x;
    if (h <= 1.0f || hi.y - lo.y <= 0.0f || hi.x - lo.x <= 0.0f) return false;
    if (s_xBarLeft < -1e8f) s_xBarLeft = a.x + h * 0.6f, s_xBarRight = b.x - h * 0.6f;
    const int slot = plo->oid == 0x371 ? 1 : (plo->oid == 0x36D || plo->oid == 0x36E) ? 0 : 2;
    const float wSlot = slot == 1 ? w * 0.5f : w * 0.22f;
    const float s = std::min({1.0f, 0.86f * h / (hi.y - lo.y), wSlot / (hi.x - lo.x)});
    const float dx = (hi.x - lo.x) * s, dy = (hi.y - lo.y) * s;
    const float y = a.y + (h - dy) * 0.5f;
    float x = 0.0f;
    if (slot == 1) x = a.x + (w - dx) * 0.5f;
    else if (slot == 0) { x = s_xBarLeft; s_xBarLeft += dx + h * 0.4f; }
    else { x = s_xBarRight - dx; s_xBarRight -= dx + h * 0.4f; }
    *ps = s;
    *pd = glm::vec2(x, y) - lo;
    return true;
}
bool FScenePresentationInView()
{
    if (!s_fViewHud || !FSplitFrame()) return true;
    LO* pstarter = PloScptPauseStarter();
    const int i = pstarter ? IPlayerOfLo(PloRoot(pstarter)) : -1;
    return i < 0 || i == s_iviewHud;
}

bool FSharedCountersInBar() { return s_fSplitFrame && s_settings.fSharedBar && !s_layout.bar.empty(); }

uint32_t RgbPlayer(int iplayer)
{
    const cc::Colour c = cc::playerColour(iplayer);
    return (uint32_t(c.r * 255.0f) << 16) | (uint32_t(c.g * 255.0f) << 8) | uint32_t(c.b * 255.0f);
}

namespace {
// The display's layout for a view of dx x dy (LayoutDisplay's canvas part, the view's own aspect)
DISPLAY DisplayForView(const DISPLAY& d0, int dx, int dy)
{
    DISPLAY d = d0;
    d.aspect = DISPASPECT_Fit;
    d.outputWidth = d.presentWidth = d.renderWidth = dx;
    d.outputHeight = d.presentHeight = d.renderHeight = dy;
    d.presentX = d.presentY = 0;
    const float rAspect = float(dx) / float(std::max(1, dy));
    d.rAspectPicture = rAspect;
    const float rCanvas = 4.0f / 3.0f;
    d.uiScale = rAspect > rCanvas ? glm::vec2(rCanvas / rAspect, 1.0f) : glm::vec2(1.0f, rAspect / rCanvas);
    d.uiOffset = glm::vec2(0.0f);
    return d;
}
}  // namespace

void DrawViews(const std::function<void(int iplayer)>& drawView)
{
    s_fSplitFrame = true;
    const DISPLAY dMain = g_display;
    const int dx = g_gl.renderWidth, dy = g_gl.renderHeight;
    cc::LayoutOptions lo;
    lo.fBar = s_settings.fSharedBar;
    // (a menu up: the whole picture, the view of the player whose pad has the menus; a scene an extra player started:
    // that player's view)
    const bool fMenus = FMenusUp();
    const int iScene = fMenus ? 0 : ISceneOwner();
    const bool fSolo = fMenus || iScene > 0;
    const int iSolo = fMenus ? s_iplayerMenuOwner : iScene;
    s_layout = cc::layoutViews(fSolo ? 1 : CPlayersInWorld(), dx, dy, lo);
    // the players in the world, in seat order, get the views in order
    int iview = 0;
    for (int i = 0; i < kMaxPlayers && iview < s_layout.cviews; ++i)
    {
        if (i > 0 && !FExtraInWorld(i)) continue;
        if (fSolo && i != iSolo) continue;
        const cc::Rect rc = s_layout.aview[size_t(iview)];
        const float rScale = float(std::clamp(s_settings.viewScalePercent, 50, 100)) / 100.0f;
        const int dxView = std::max(16, int(float(rc.w) * rScale)), dyView = std::max(16, int(float(rc.h) * rScale));
        Scope scope(i);
        g_display = DisplayForView(dMain, dxView, dyView);
        // (the prompts' icons: this player's device)
        const bool fForceFamily = !s_fTestSeats && s_seats.seated(i) && !cane::input::tracker().forced();
        if (fForceFamily) cane::input::tracker().force(cc::familyOf(s_seats.device(i)));
        g_gl.BeginView(iview, dxView, dyView);
        s_fViewHud = true;
        s_iviewHud = i;
        drawView(i);
        DrawDebugMenuInView(i, g_gl.renderWidth, g_gl.renderHeight);
        s_fViewHud = false;
        s_iviewHud = -1;
        if (fForceFamily) cane::input::tracker().force(std::nullopt);
        g_gl.EndView(iview, rc.x, rc.y, rc.w, rc.h);
        // (the layout's rectangles by player)
        s_layout.aview[size_t(iview)] = rc;
        ++iview;
    }
    g_display = dMain;
    g_gl.EndViews();
}

namespace {
// The canvas (640 x 448 centred in the current picture) of a point in NDC (y up)
glm::vec2 CanvasOfNdc(float x, float y)
{
    const float xL = ((-1.0f - g_display.uiOffset.x) / g_display.uiScale.x + 1.0f) * 320.0f;
    const float xR = ((1.0f - g_display.uiOffset.x) / g_display.uiScale.x + 1.0f) * 320.0f;
    const float yT = ((1.0f + g_display.uiOffset.y) / g_display.uiScale.y - 1.0f) * -224.0f;
    const float yB = ((-1.0f + g_display.uiOffset.y) / g_display.uiScale.y - 1.0f) * -224.0f;
    return glm::vec2(xL + (xR - xL) * (x + 1.0f) * 0.5f, yT + (yB - yT) * (1.0f - y) * 0.5f);
}

void DrawLabel(const std::string& text, float x, float y, float size, int iplayer, float z)
{
    const FONTBRX* pfont = PfontHud();
    if (!pfont) return;
    const cc::Colour c = cc::playerColour(iplayer);
    // (the HUD font is white on its own: the colour scaled, a dark copy under it as a shadow)
    const float w = DxTextUi(*pfont, nullptr, text, size / 51.2f);
    // (the font's glyphs are black: the colour is the offset, in GS units)
    g_hud.DrawTextBox(*pfont, nullptr, text, x - w * 0.5f - 320.0f + 1.5f, (y - 224.0f + 1.5f) * 1.1f, size, 1.0f, 1.0f, 0.0f, 0.0f, 0, 0,
                      glm::vec4(0, 0, 0, 0), glm::vec4(1.0f), glm::vec4(0.0f), z * 16777216.0f - 2.0f, false);
    g_hud.DrawTextBox(*pfont, nullptr, text, x - w * 0.5f - 320.0f, (y - 224.0f) * 1.1f, size, 1.0f, 1.0f, 0.0f, 0.0f, 0, 0,
                      glm::vec4(c.r * 128.0f, c.g * 128.0f, c.b * 128.0f, 0), glm::vec4(1.0f), glm::vec4(0.0f), z * 16777216.0f, false);
}
}  // namespace

void DrawViewOverlay(const CAMERA& cam)
{
    if ((!s_settings.fMarkers && !s_settings.fOffscreenArrows) || FMenusUp() || ISceneOwner() > 0) return;
    const int iself = s_iviewHud;
    if (iself < 0) return;
    const DISPPROJ proj = ProjectionForDisplay(glm::radians(cam.fovY));
    CAMERA camDisplay = cam;
    camDisplay.fovY = glm::degrees(proj.radFovY);
    const glm::mat4 m = camDisplay.MatWorldToClip(proj.rAspect);
    g_hud.Begin();
    const float z = 0.998f;
    for (int j = 0; j < kMaxPlayers; ++j)
    {
        if (j == iself) continue;
        LO* plo = PloPlayer(j);
        if (!plo || !plo->fInWorld) continue;
        const ACTOR* pa = PactorFromLo(plo);
        // (over the head: the object's origin is about the middle of the body)
        const glm::vec3 posHead = PosLoWorld(plo) + glm::vec3(0, 0, (pa && pa->sHeight > 1.0f ? pa->sHeight * 0.55f : 85.0f) + 30.0f);
        const glm::vec4 clip = m * glm::vec4(posHead, 1.0f);
        const bool fBehind = clip.w <= 1e-3f;
        const float xn = fBehind ? clip.x : clip.x / clip.w, yn = fBehind ? clip.y : clip.y / clip.w;
        const cc::Colour c = cc::playerColour(j);
        const glm::vec4 rgba(c.r * 128.0f, c.g * 128.0f, c.b * 128.0f, 128.0f);
        const glm::vec4 rgbaDark(0, 0, 0, 90);
        cc::EdgeArrow arrow;
        if (!cc::edgeArrow(xn, yn, fBehind, 0.08f, &arrow))
        {
            if (!s_settings.fMarkers) continue;
            // a chevron over the head with the player's number above it
            const glm::vec2 p = CanvasOfNdc(xn, yn);
            const float r = 9.0f;
            const glm::vec2 aShadow[3] = {p + glm::vec2(-r - 2, -r * 1.3f - 2), p + glm::vec2(r + 2, -r * 1.3f - 2), p + glm::vec2(0, 2.5f)};
            const glm::vec2 atri[3] = {p + glm::vec2(-r, -r * 1.3f), p + glm::vec2(r, -r * 1.3f), p};
            g_hud.FillScreenTris(aShadow, 3, rgbaDark, z - 0.0005f);
            g_hud.FillScreenTris(atri, 3, rgba, z);
            DrawLabel("P" + std::to_string(j + 1), p.x, p.y - r * 1.3f - 22.0f, 17.0f, j, z);
        }
        else if (s_settings.fOffscreenArrows)
        {
            // an arrow at the view's edge, pointing at the teammate
            const glm::vec2 p = CanvasOfNdc(arrow.x, arrow.y);
            const float s = std::sin(arrow.rad), co = std::cos(arrow.rad);
            // (canvas y down: the direction's y flips)
            const glm::vec2 dir(s, -co), side(co, s);
            const float r = 12.0f;
            const glm::vec2 tip = p + dir * r * 1.2f, b0 = p - dir * r * 0.6f + side * r, b1 = p - dir * r * 0.6f - side * r;
            const glm::vec2 aShadow[3] = {tip + dir * 2.5f, b0 + (side - dir) * 2.0f, b1 + (-side - dir) * 2.0f};
            const glm::vec2 atri[3] = {tip, b0, b1};
            g_hud.FillScreenTris(aShadow, 3, rgbaDark, z - 0.0005f);
            g_hud.FillScreenTris(atri, 3, rgba, z);
            DrawLabel("P" + std::to_string(j + 1), p.x - dir.x * 26.0f, p.y - dir.y * 26.0f - 8.0f, 15.0f, j, z);
        }
    }
    g_hud.Flush(g_gl.renderWidth, g_gl.renderHeight);
}

void DrawSharedOverlay(SW* psw)
{
    if (!s_fSplitFrame) return;
    s_fSplitFrame = false;
    const int W = g_gl.renderWidth, H = g_gl.renderHeight;
    // pixels -> the canvas (640 x 448 centred in the picture; x by the picture's width)
    const float xL = ((-1.0f - g_display.uiOffset.x) / g_display.uiScale.x + 1.0f) * 320.0f;
    const float xR = ((1.0f - g_display.uiOffset.x) / g_display.uiScale.x + 1.0f) * 320.0f;
    const float yT = ((1.0f + g_display.uiOffset.y) / g_display.uiScale.y - 1.0f) * -224.0f;
    const float yB = ((-1.0f + g_display.uiOffset.y) / g_display.uiScale.y - 1.0f) * -224.0f;
    auto xc = [&](int px) { return xL + (xR - xL) * float(px) / float(W); };
    auto yc = [&](int py) { return yT + (yB - yT) * float(py) / float(H); };
    g_hud.Begin();
    const float z = 0.999f;
    const glm::vec4 rgbaBar(6, 6, 10, 128);
    for (const cc::Rect& r : s_layout.adivider) g_hud.FillScreenRect(xc(r.x), yc(r.y), xc(r.x + r.w), yc(r.y + r.h), rgbaBar, z);
    if (!s_layout.spare.empty())
    {
        // the grid's spare cell (three players): the team card, each player's name, character and health
        const cc::Rect& r = s_layout.spare;
        const float x0 = xc(r.x), y0 = yc(r.y), x1 = xc(r.x + r.w), y1 = yc(r.y + r.h);
        g_hud.FillScreenRect(x0, y0, x1, y1, glm::vec4(10, 10, 18, 128), z);
        const float h = y1 - y0, cx = (x0 + x1) * 0.5f;
        DrawLabel("THE GANG", cx, y0 + h * 0.12f, std::max(14.0f, h * 0.085f), 0, z + 0.0005f);
        int irow = 0;
        for (int i = 0; i < kMaxPlayers; ++i)
        {
            LO* plo = PloPlayer(i);
            if (!plo) continue;
            ACTOR* pa = PactorFromLo(plo);
            const int* pn = pa ? DmgCounterOf(pa) : nullptr;
            const int cap = pa ? std::max(1, DmgCapacityOf(pa)) : 1;
            const char* pchz = FIsLoDerivedFrom(plo, 0x37) ? "Bentley" : FIsLoDerivedFrom(plo, 0x36) ? "Murray" : "Sly";
            const float y = y0 + h * (0.3f + 0.17f * float(irow++));
            DrawLabel(cc::playerName(i) + "  " + pchz, cx, y, std::max(12.0f, h * 0.07f), i, z + 0.0005f);
            // the health bar
            const cc::Colour c = cc::playerColour(i);
            const float w = (x1 - x0) * 0.4f, yb = y + h * 0.085f;
            const float u = pn ? std::clamp(float(*pn) / float(cap), 0.0f, 1.0f) : 0.0f;
            g_hud.FillScreenRect(cx - w * 0.5f, yb, cx + w * 0.5f, yb + h * 0.025f, glm::vec4(30, 30, 40, 128), z + 0.0003f);
            g_hud.FillScreenRect(cx - w * 0.5f, yb, cx - w * 0.5f + w * u, yb + h * 0.025f, glm::vec4(c.r * 128, c.g * 128, c.b * 128, 128), z + 0.0004f);
        }
    }
    if (!s_layout.bar.empty())
    {
        const cc::Rect& b = s_layout.bar;
        g_hud.FillScreenRect(xc(b.x), yc(b.y), xc(b.x + b.w), yc(b.y + b.h), rgbaBar, z);
        // the players' colour ticks along the bar's edges, under each view
        int iview = 0;
        for (int i = 0; i < kMaxPlayers && iview < s_layout.cviews; ++i)
        {
            if (i > 0 && !FExtraInWorld(i)) continue;
            const cc::Rect& v = s_layout.aview[size_t(iview++)];
            const cc::Colour c = cc::playerColour(i);
            const glm::vec4 rgba(c.r * 128.0f, c.g * 128.0f, c.b * 128.0f, 128.0f);
            const bool fAbove = v.y < b.y;
            const int yEdge = fAbove ? b.y : b.y + b.h - 2;
            g_hud.FillScreenRect(xc(v.x), yc(yEdge), xc(v.x + v.w), yc(yEdge + 2), rgba, z);
        }
    }
    g_hud.Flush(W, H);
    // the shared counters and the objective, in the game's own art, scaled into the bar
    if (s_settings.fSharedBar && !s_layout.bar.empty())
    {
        s_fBarHud = true;
        DrawHudBar(psw, W, H);
        s_fBarHud = false;
    }
}

void DrawFrameOverlay(SW* psw)
{
    if (!FOn() || !psw || FTitleShown() || FMenusUp() || FCutsceneActive()) return;
    const int W = g_gl.renderWidth, H = g_gl.renderHeight;
    std::vector<std::pair<std::string, int>> alines;
    // the safe house's table: everyone's choice
    LO* p1 = PloPoCurrent(psw);
    const bool fTable = p1 && p1->Cid() == 0x46;
    if (fTable)
        for (int i = 1; i < s_settings.players; ++i)
            if (s_fTestSeats || s_seats.seated(i))
                alines.emplace_back(cc::playerName(i) + ":  <  " + PchzCharacterName(s_settings.acharacter[size_t(i)]) + "  >", i);
    // the seats waiting for a device
    if (!s_fTestSeats)
        for (int i = 1; i < s_settings.players; ++i)
            if (!s_seats.seated(i) && std::fmod(glfwGetTime(), 1.6) < 1.2)
                alines.emplace_back(cc::playerName(i) + ": press any button on your controller to join", i);
    if (alines.empty()) return;
    g_hud.Begin();
    const float size = 17.0f, dy = 22.0f;
    const glm::vec2 b = CanvasOfPixel(W / 2, H);
    float y = b.y - 14.0f - dy * float(alines.size()) - (fTable ? 18.0f : 0.0f);
    const float wPanel = 300.0f;
    g_hud.FillScreenRect(b.x - wPanel * 0.5f, y - 6.0f, b.x + wPanel * 0.5f, b.y - 8.0f, glm::vec4(0, 0, 0, 80), 0.997f);
    if (fTable)
    {
        DrawLabel("Co-op: choose with left / right on your pad", b.x, y, 13.0f, 0, 0.998f);
        y += 18.0f;
    }
    for (const auto& [str, i] : alines)
    {
        DrawLabel(str, b.x, y, size, i, 0.998f);
        y += dy;
    }
    g_hud.Flush(W, H);
}

// ------------------------------------------------------------------------------------------------ the menu's helpers
void TeleportToPlayer(SW* psw, int iFrom, int iTo)
{
    LO* pfrom = PloPlayer(iFrom);
    LO* pto = PloPlayer(iTo);
    if (!psw || !pfrom || !pto || pfrom == pto) return;
    PlaceBeside(pfrom, pto, SpotFor(1, pto));
    Scope scope(iFrom);
    CutCm(&g_cm);
}

std::string StrSeat(int iplayer)
{
    if (s_fTestSeats) return iplayer == 0 ? "the game's input" : "test presses";
    if (iplayer == 0 && !s_seats.seated(0)) return "any device";
    if (!s_seats.seated(iplayer)) return "press any button to join";
    return StrDeviceShort(s_seats.device(iplayer));
}

int FamilyPlayer(int iplayer)
{
    if (!s_seats.seated(iplayer)) return int(cane::input::tracker().family());
    return int(cc::familyOf(s_seats.device(iplayer)));
}

}  // namespace coop
