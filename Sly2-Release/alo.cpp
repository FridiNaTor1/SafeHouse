#include "fastpaths.h"
#include "editrec.h"
#include <mutex>
#include <execinfo.h>
#include "simdmat.h"
#include "clock.h"
// ALO loading: transforms (0x22D7A0 and the blocks it reads), collision entries, children (0x1F31E0).

#include "activate.h"
#include "alo.h"
#include "laser.h"
#include "trail.h"

#include "bis.h"
#include "brx.h"
#include "readtrace.h"
#include "glob.h"
#include "sw.h"
#include "so.h"
#include "xfphys.h"
#include "objmethod.h"
#include "vtnative.h"
#include "../platform/switch/xf_links.h"
#include "passhelpers.h"
#ifndef __WIIU__
#include "../platform/switch/root_groups.h"
#endif

#include <atomic>
#include <vector>
#include <unordered_map>
#include <cstring>
#include <algorithm>
#include <stdexcept>
#include <cstdio>
#include <cstdlib>
void PrintRef(const CRef& ref, std::string* ps);  // bif.cpp (debug)

namespace
{
std::vector<XF*> s_apxfBase;  // orig 0x4437A0/0x4437A8: the base stack of reference kind 0x2000
}

// orig 0x0022D670 / 0x0022D698: push / pop a base for references of kind 0x2000
void PushXfBase(XF* pxf) { s_apxfBase.push_back(pxf); }
void PopXfBase()
{
    if (!s_apxfBase.empty()) s_apxfBase.pop_back();
}

// orig 0x0022D6B0: a transform reference: bits 12-13 select the records: 0 = the object's own (if any),
// 0x1000 = the parent's (the index without bits 12-15), 0x2000 = the top of the base stack, 0x3000 = none.
XF* PxfFromRef(int ref, ALO* paloParent, ALO* paloSelf)
{
    const int sel = ref & 0x3000;
    auto at = [](ALO* palo, int i) -> XF* {
        if (!palo || i < 0 || i >= static_cast<int>(palo->axf.size())) return nullptr;
        return palo->axf[i].get();
    };
    if (sel == 0x1000) return at(paloParent, ref & static_cast<int>(0xFFFF0FFF));
    if (sel == 0) return at(paloSelf, ref);
    if (sel == 0x2000) return s_apxfBase.empty() ? nullptr : s_apxfBase.back();
    return nullptr;
}

// orig 0x0022D778 (ALO vt slot 51): own records or the parent's
XF* PxfFindAlo(ALO* palo, int ref) { return PxfFromRef(ref, palo->paloParent, palo); }
// orig 0x0022D750 (LOX vt slot 49): the parent's records only
XF* PxfFindLox(LO* plo, int ref) { return PxfFromRef(ref, plo->paloParent, nullptr); }

// orig 0x00186670
void LoadAloPairsFromBrx(ALO* palo, CBinaryInputStream* pbis)
{
    LOADFN(0x186670);
    const int c = pbis->U8Read();
    if (!c) return;
    palo->grf |= 1ull << 36;
    for (int i = 0; i < c; ++i)
    {
        ALOPAIR pair;
        pair.apxf[1] = PxfFindAlo(palo, pbis->S16Read());
        pair.apxf[2] = PxfFindAlo(palo, pbis->S16Read());
        pair.apxf[3] = PxfFindAlo(palo, pbis->S16Read());
        pair.vecB0 = pbis->ReadVector();
        pair.apxf[0] = PxfFindAlo(palo, pbis->S16Read());
        pair.vecA0 = pbis->ReadVector();
        // TODO(M3): 0x186930, 0x12DD28 (the pair's jobs)
        palo->apair.push_back(pair);
    }
}

// orig 0x001603B8
void LoadAloLinksFromBrx(ALO* palo, CBinaryInputStream* pbis)
{
    LOADFN(0x1603B8);
    const int c = pbis->S8Read();
    for (int i = 0; i < c; ++i)
    {
        ALOLINK link;
        link.pxfTarget = PxfFindAlo(palo, pbis->S16Read());  // (null: the original's placeholder record)
        link.pxf = PxfFindAlo(palo, pbis->S16Read());
        link.n8 = pbis->S8Read();
        link.nC = pbis->S8Read();
        palo->alink.push_back(link);
    }
}

// orig 0x0021C888
void LoadAloChainsFromBrx(ALO* palo, CBinaryInputStream* pbis)
{
    LOADFN(0x21C888);
    const int c = pbis->S8Read();
    for (int i = 0; i < c; ++i)
    {
        ALOCHAIN chain;
        chain.n8 = pbis->U8Read();
        for (float& g : chain.ag) g = pbis->F32Read();
        chain.vec20 = pbis->ReadVector();
        chain.vec30 = pbis->ReadVector();
        const int ce = pbis->S8Read();
        for (int j = 0; j < ce; ++j)
        {
            ALOCHAINE e;
            e.pxf = PxfFindAlo(palo, pbis->S16Read());
            chain.ae.push_back(e);
        }
        palo->achain.push_back(std::move(chain));
    }
}

// orig 0x0022D7A0 LoadXfsFromBrx (the ALO's transform records and their jobs)
void LoadAloXfsFromBrx(ALO* palo, CBinaryInputStream* pbis)
{
    LOADFN(0x22D7A0);
    const int c = pbis->S16Read();
    CaneXf::Invalidate();
    palo->axf.clear();
    ++g_cLoParentChanges;
    for (int i = 0; i < c; ++i)
    {
        palo->axf.push_back(std::make_unique<XF>());
        palo->axf.back()->palo = palo;
    }
    for (int i = 0; i < c; ++i)
    {
        XF& xf = *palo->axf[i];
        xf.pxfRef = PxfFindAlo(palo, pbis->S16Read());
        xf.kind = pbis->S16Read();
        xf.tag = pbis->S32Read();
        int grf = pbis->U8Read();
        if (grf & 1)
        {
            xf.lo = static_cast<int>(pbis->F32Read() * 1000.0f);
            xf.hi = 1000;
        }
        else if (grf & 2)
        {
            xf.lo = static_cast<int>(pbis->F32Read() * 1000.0f);
            xf.hi = static_cast<int>(pbis->F32Read() * 1000.0f);
        }
        if (grf & 4)
        {
            XFJOB j;
            j.kind = 1;
            j.id = pbis->S8Read();
            xf.ajob.push_back(j);
        }
        if (grf & 8)
        {
            XFJOB j;
            j.kind = 2;
            j.id = pbis->S8Read();
            j.g = pbis->F32Read();
            pbis->ReadCb12(j.agBegin);
            pbis->ReadCb8(j.agTimingBegin);
            pbis->ReadCb12(j.agEnd);
            pbis->ReadCb8(j.agTimingEnd);
            j.a = pbis->S8Read();
            j.b = pbis->S8Read();
            j.c = pbis->S32Read();
            xf.ajob.push_back(j);
        }
        if (grf & 16)
        {
            XFJOB j;
            j.kind = 4;
            j.id = pbis->S8Read();
            j.gLo = pbis->F32Read();
            j.gHi = pbis->F32Read();
            xf.ajob.push_back(j);
        }
        if (grf & 32)
        {
            XFJOB j;
            j.kind = 9;
            j.id = 20;
            j.vec = pbis->ReadVector();
            xf.ajob.push_back(j);
        }
        switch (xf.kind)
        {
        case 8: case 14:
        {
            xf.mat = glm::mat4(1.0f);
            xf.pxfOrigin = PxfFindAlo(palo, pbis->S16Read());
            if (xf.pxfOrigin)
            {
                // orig: the translation is minus the origin record's position (+0x30)
                xf.mat[3] = glm::vec4(-glm::vec3(xf.pxfOrigin->mat[3]), 1.0f);
            }
            break;
        }
        default:
            if (g_peditrec) g_peditrec->afield.push_back({palo, EDITFK_XfMatrix, i, -1, -1, pbis->m_ib});   // (PC: the map editor)
            xf.mat = pbis->ReadMatrix4();
            break;
        }
        xf.matLoad = xf.mat;
        static uint32_t s_nXfLoad = 0;
        xf.nLoad = ++s_nXfLoad;
    }
    LoadAloPairsFromBrx(palo, pbis);
    LoadAloLinksFromBrx(palo, pbis);
    LoadAloChainsFromBrx(palo, pbis);
    for (XF*& pxf : palo->apxfRef) pxf = PxfFindAlo(palo, pbis->S16Read());
}

// orig 0x001F31E0 LoadAloFromBrx
void LoadAloFromBrx(LO* plo, CBinaryInputStream* pbis)
{
    LOADFN(0x1F31E0);
    ALO* palo = static_cast<ALO*>(plo);
    InitAloPhys(palo);  // (the physics port) the physics part of InitLo 0x1F2108
    LoadAloXfsFromBrx(palo, pbis);
    palo->uMeta = pbis->U32Read();
    palo->pglobset = std::make_shared<GLOBSET>();
    const std::size_t ibGlobset = pbis->m_ib;   // (PC: the map editor)
    LoadGlobsetFromBrx(palo->pglobset.get(), palo, pbis);  // the renderer's (glob.cpp), orig LoadGlob(alo+0x80)
    if (g_peditrec) g_peditrec->afield.push_back({palo, EDITFK_Globset, 0, -1, -1, ibGlobset, pbis->m_ib});
    const std::size_t ibSoes = pbis->m_ib;
    // (vt slot 63: extra entries the class adds after the loaded ones; no reads)
    const int c = pbis->S16Read();
    palo->asoe.resize(c);
    for (int i = 0; i < c; ++i)
    {
        SOE& e = palo->asoe[i];
        e.pxf = PxfFindAlo(palo, pbis->S16Read());
        e.tag = pbis->S32Read();
        e.f48 = pbis->S8Read() & 1;
        e.f49 = pbis->S8Read() & 1;
        e.sRadius = pbis->F32Read();
        pbis->ReadGeom(&e.geomLocal);
        // orig: a null record gets the identity (0x2C44F0) and the world GEOM is the local one; else 0x166270
        // transforms it into place (TODO(M3): with the record's matrix)
        e.geomWorld = e.geomLocal;
        pbis->ReadBsp(&e.geomWorld, &e.bsp);
        e.id = pbis->U32Read();
        e.state = pbis->S16Read();
        e.pinned = pbis->S16Read();
        e.f50 = pbis->S8Read() & 1;
    }
    LoadAloPhysEntries(palo);  // (the physics port) 0x1F2B20
    if (c > 0)
    {
        palo->fHasState = true;
        palo->gMass = pbis->F32Read();
        palo->matInertia = pbis->ReadMatrix();
        LoadAloPhysState(palo);  // (the physics port) 0x1F35F8, vt slot 64
    }
    if (g_peditrec) g_peditrec->afield.push_back({palo, EDITFK_Soes, 0, -1, -1, ibSoes, pbis->m_ib});
    LoadOptionsFromBrx(palo->aopt, palo, pbis);
    // a glob set with globs (+0xB8) makes the object drawable (+0x40 bit 8; vt slot 21 changes it at run time)
    if (palo->pglobset && !palo->pglobset->aglob.empty()) palo->grfUpd |= 8;
    // TODO(M3): 0x1F2500
    LoadSwObjsFromBrx(g_psw, palo, pbis, nullptr);
    palo->grfLoad = palo->uMeta;
    SetLoMask(g_psw, palo, palo->uMeta);  // orig 0x1A6D28(p, uMeta)
}

#ifdef __WIIU__
uint8_t g_afXfWritten[CXFSLOT];
uint32_t g_averXf[CXFSLOT];
uint32_t g_cXfRefChanges = 0;
#endif
// The records' world matrices (orig: the transform pass, 0x22CA18 / 0x22C9xx: world = local x the reference's
// world in the original's row-vector convention): records whose reference is none are placed by their local.
// (Each record's state in this pass is its stamp genWorld: 2g started, 2g + 1 done; no per-call allocation or
// index search. A reference inside the object is done first; records of other objects are taken as they are.)
namespace
{
// (atomic: UpdateAloRootsWorlds takes stamps on several threads at once)
std::atomic<uint64_t> s_genXfWorld{0};
uint64_t NextGenXfWorld()
{
#ifdef __SWITCH__
    // Only equality is tested. Reserve disjoint ranges so the helpers do not
    // exchange ownership of one atomic cache line for every object.
    constexpr uint64_t block = 4096;
    static thread_local uint64_t next = 0;
    if (!(next % block)) next = s_genXfWorld.fetch_add(block, std::memory_order_relaxed);
    return ++next;
#else
    return s_genXfWorld.fetch_add(1, std::memory_order_relaxed) + 1;
#endif
}
void UpdateXfWorld(ALO* palo, XF* pxf, uint64_t gen)
{
    if (pxf->genWorld == 2 * gen + 1) return;
    pxf->NoteWorldWritten();
    if (pxf->genWorld == 2 * gen) { pxf->matWorld = pxf->mat; return; }  // (a cycle: not expected)
    pxf->genWorld = 2 * gen;
    XF* pxfRef = pxf->pxfRef;
    if (pxfRef && pxfRef->palo == palo) UpdateXfWorld(palo, pxfRef, gen);
#ifdef __WIIU__
    // (written in place: GCC built each world on the stack and copied it, 1.5 % of a level's frame)
    if (pxfRef && pxfRef != pxf) glm::MulInto(pxf->matWorld, pxfRef->matWorld, pxf->mat);
    else
#endif
    pxf->matWorld = pxfRef ? MulMat4(pxfRef->matWorld, pxf->mat) : pxf->mat;   // (simdmat.h: glm's product exactly)
    pxf->genWorld = 2 * gen + 1;
}
}  // namespace

void UpdateXfWorlds(ALO* palo)
{
    if (palo->axf.empty()) return;
    const uint64_t gen = NextGenXfWorld();
    for (size_t i = 0; i < palo->axf.size(); ++i)
    {
#ifdef __SWITCH__
        if (i + 5 < palo->axf.size())
        {
            XF* ahead = palo->axf[i + 5].get();
            __builtin_prefetch(&ahead->pxfRef);
            __builtin_prefetch(&ahead->mat);
        }
#endif
        UpdateXfWorld(palo, palo->axf[i].get(), gen);
    }
}

// The ALO and its children's worlds, parents first.
void UpdateAloHierarchyWorlds(ALO* palo)
{
    UpdateXfWorlds(palo);
    for (LO* pc : palo->aploChild)
        if (FCidDerivedFrom(pc->Cid(), 0x30)) UpdateAloHierarchyWorlds(static_cast<ALO*>(pc));
}

// The step's walk over the roots' hierarchies (game.cpp) on the pass helpers, with the serial walk's results. In the
// serial walk (UpdateAloHierarchyWorlds of each root in turn) a record referring into another root's hierarchy reads
// that root's world of this step when the root comes earlier, of the last step when it comes later. So:
//  1. each hierarchy is looked over (on the helpers, nothing written): the roots its records refer into and the
//     roots of children walked here that are another root's (a child list and parent links that disagree);
//  2. Switch and dialogue skips join linked roots into ordered groups (root_groups.h) and runs independent groups in parallel.
//     Otherwise a hierarchy that refers outside itself is walked after the others, in the roots' order, on this thread; so is
//     a self-contained hierarchy that such a walk earlier in the order reads (it must still hold the last step's);
//  3. the other self-contained hierarchies first, on the helpers: they read and write only their own records.
// A record referring to one of no hierarchy walked here, or to one without an owner, makes its hierarchy go in
// order too (nothing writes those meanwhile; this keeps the rule simple). SLY2N_HIERSERIAL=1: the serial walk;
// SLY2N_HIERCHECK=1: each step also walks serially from the same start and compares every record (debug).
namespace
{
const ALO* PaloTopOf(const ALO* p)
{
    while (p->paloParent) p = p->paloParent;
    return p;
}
struct HIERDEP
{
    bool fOut = false;              // refers outside its hierarchy (or walks another root's child)
    std::vector<uint32_t> airoot;   // the walked roots it refers into
};
void NoteHierarchyRef(const ALO* paloTop, const ALO* paloRoot, const std::unordered_map<const ALO*, uint32_t>& mpiroot, HIERDEP& dep)
{
    if (paloTop == paloRoot) return;
    dep.fOut = true;
    if (!paloTop) return;
    const auto it = mpiroot.find(paloTop);
    if (it != mpiroot.end() && std::find(dep.airoot.begin(), dep.airoot.end(), it->second) == dep.airoot.end()) dep.airoot.push_back(it->second);
}
// (the walk of UpdateAloHierarchyWorlds: the same objects, the same records)
void ClassifyHierarchy(const ALO* palo, const ALO* paloRoot, const std::unordered_map<const ALO*, uint32_t>& mpiroot, HIERDEP& dep)
{
    for (const auto& pxf : palo->axf)
    {
        const XF* pxfRef = pxf->pxfRef;
        if (!pxfRef || pxfRef->palo == palo) continue;
        NoteHierarchyRef(pxfRef->palo ? PaloTopOf(pxfRef->palo) : nullptr, paloRoot, mpiroot, dep);
    }
    for (const LO* pc : palo->aploChild)
    {
        if (!FCidDerivedFrom(pc->Cid(), 0x30)) continue;
        const ALO* pac = static_cast<const ALO*>(pc);
        if (pac->paloParent != palo) NoteHierarchyRef(PaloTopOf(pac), paloRoot, mpiroot, dep);
        ClassifyHierarchy(pac, paloRoot, mpiroot, dep);
    }
}
void CollectHierarchyXfs(ALO* palo, std::vector<XF*>& apxf)
{
    for (auto& pxf : palo->axf) apxf.push_back(pxf.get());
    for (LO* pc : palo->aploChild)
        if (FCidDerivedFrom(pc->Cid(), 0x30)) CollectHierarchyXfs(static_cast<ALO*>(pc), apxf);
}
#ifdef __WIIU__
uint32_t s_verWorld = 0;   // (the step thread's walk only)
unsigned s_cxfWalked = 0, s_cxfMade = 0;
inline uint32_t Rotl(uint32_t u, int n) { return u << n | u >> (32 - n); }
// the walk's own table, in its order (a reference inside the object before what refers to it)
struct XFWALK
{
    uint32_t slot, slotRef;   // (lo.h)
    uint32_t verRef;          // the reference's version the record's world was made with
};
// UpdateXfWorld, the product left out when nothing it takes changed
void UpdateXfWorldIfChanged(XF* pxf, XFWALK& w)
{
    const XF* const pxfRef = pxf->pxfRef;
    g_afXfWritten[w.slot] = w.slot == 0;
    const uint32_t verRef = pxfRef ? pxfRef->VerWorld() : 0;
    w.verRef = verRef;
    const uint32_t* const pn = reinterpret_cast<const uint32_t*>(pxf);   // (mat, the first member)
    uint32_t h0 = uint32_t(uintptr_t(pxfRef)) | 1u, h1 = 0x9E3779B9u;
    for (int i = 0; i < 16; i += 2)
    {
        const uint32_t a = pn[i], b = pn[i + 1];
        h0 = Rotl(h0, 5) + a;
        h1 = Rotl(h1, 11) ^ a;
        h0 = Rotl(h0, 5) + b;
        h1 = Rotl(h1, 11) ^ b;
    }
    ++s_cxfWalked;
    if (g_averXf[w.slot] != 0 && pxf->anHashMat[0] == h0 && pxf->anHashMat[1] == h1 && (!pxfRef || (verRef != 0 && verRef == pxf->verRef))) return;
    ++s_cxfMade;
    if (pxfRef) glm::MulInto(pxf->matWorld, pxfRef->matWorld, pxf->mat);
    else pxf->matWorld = pxf->mat;
    pxf->anHashMat[0] = h0, pxf->anHashMat[1] = h1;
    pxf->verRef = verRef;
    if (++s_verWorld == 0) ++s_verWorld;
    if (w.slot) g_averXf[w.slot] = s_verWorld;
}
std::mutex s_mutexSlot;
std::vector<uint32_t> s_aislotFree;
uint32_t s_islotMac = 2;
void GiveXfSlot(XF* pxf)
{
    if (pxf->slot.i) return;
    std::lock_guard<std::mutex> lock(s_mutexSlot);
    uint32_t i = 0;
    if (!s_aislotFree.empty()) i = s_aislotFree.back(), s_aislotFree.pop_back();
    else if (s_islotMac < CXFSLOT) i = s_islotMac++;
    if (!i) return;   // (all taken: looked at every step)
    g_averXf[i] = 0, g_afXfWritten[i] = 1;
    pxf->slot.i = i;
}
// (an object's records, each after the one it refers to when that is the object's own; false: they refer in a ring)
bool FListXf(XF* pxf, uint64_t gen, std::vector<XF*>& apxf)
{
    if (pxf->genWorld == 2 * gen + 1) return true;
    if (pxf->genWorld == 2 * gen) return false;
    pxf->genWorld = 2 * gen;
    XF* const pxfRef = pxf->pxfRef;
    if (pxfRef && pxfRef->palo == pxf->palo && !FListXf(pxfRef, gen, apxf)) return false;
    apxf.push_back(pxf);
    pxf->genWorld = 2 * gen + 1;
    return true;
}
// (the records of the walk in its order, false: one whose owner is not the object holding it)
bool FListHierarchyXfs(ALO* palo, uint64_t& gen, std::vector<XF*>& apxf)
{
    ++gen;
    for (auto& pxf : palo->axf)
        if (pxf->palo != palo || !FListXf(pxf.get(), gen, apxf)) return false;
    for (LO* pc : palo->aploChild)
        if (FCidDerivedFrom(pc->Cid(), 0x30) && !FListHierarchyXfs(static_cast<ALO*>(pc), gen, apxf)) return false;
    return true;
}
// (UpdateAloHierarchyWorlds with the passes' numbers from a block taken at once: NextGenXfWorld's 64-bit atomic takes a
// lock shared by all cores on the Wii U, for each object)
void WalkHierarchyWorlds(ALO* palo, uint64_t& gen)
{
    if (!palo->axf.empty())
    {
        ++gen;
        for (auto& pxf : palo->axf) UpdateXfWorld(palo, pxf.get(), gen);
    }
    for (LO* pc : palo->aploChild)
        if (FCidDerivedFrom(pc->Cid(), 0x30)) WalkHierarchyWorlds(static_cast<ALO*>(pc), gen);
}
#endif
void UpdateAloRootsWorldsParallel(const std::vector<ALO*>& apaloRoot, [[maybe_unused]] bool skipping)
{
#ifdef __WIIU__
    static const bool s_fShared = std::getenv("SLY2N_HIERSHARED") != nullptr;   // (debug: off the step's thread, the helpers' walk below)
    if (CaneWiiU::OnStepThread() || !s_fShared)
    {
        // (the serial walk itself, without the look for what may go at once: most records stand still and cost nothing)
        // (the records listed once in the walk's order, until an object, a parent or a record list changes)
        uint64_t gen = s_genXfWorld.fetch_add(uint64_t(1) << 24, std::memory_order_relaxed) + 1;
        static std::vector<XF*> s_apxf;
        static bool s_fList = false;
        static uint32_t s_serial = 0, s_cParent = 0, s_cRef = 0;
        static size_t s_cplo = size_t(-1);
        static std::vector<XFWALK> s_awalk;
        static unsigned s_cList = 0;
        g_afXfWritten[0] = 1, g_averXf[0] = 0;
        g_afXfWritten[1] = 0, g_averXf[1] = 0;
        bool fListNew = false;
        if (s_serial != g_psw->serial || s_cplo != g_psw->aploAll.size() || s_cParent != g_cLoParentChanges || s_cRef != g_cXfRefChanges)
        {
            s_cRef = g_cXfRefChanges;
            fListNew = true;
            ++s_cList;
            s_serial = g_psw->serial, s_cplo = g_psw->aploAll.size(), s_cParent = g_cLoParentChanges;
            s_apxf.clear();
            s_fList = true;
            for (ALO* palo : apaloRoot) s_fList = s_fList && FListHierarchyXfs(palo, gen, s_apxf);
            if (!s_fList) std::printf("object records: not in one list\n");
            for (XF* pxf : s_apxf) GiveXfSlot(pxf);
            s_awalk.resize(s_apxf.size());
            for (size_t i = 0; i < s_apxf.size(); ++i)
            {
                const XF* const p = s_apxf[i];
                const XF* const pRef = p->pxfRef;
                s_awalk[i] = {p->slot.i, pRef ? pRef->slot.i : 1u, pRef ? p->verRef : 0u};
            }
        }
        if (!s_fList)
        {
            for (ALO* palo : apaloRoot) WalkHierarchyWorlds(palo, gen);
            return;
        }
        const size_t cpxf = s_apxf.size();
        XFWALK* const awalk = s_awalk.data();
        // (which records to look at: those written since the last walk, found in the flags eight at a time, and those that
        // refer to a record placed anew. A bit a record: dependents later in the order are taken in this walk, earlier
        // ones in the next, as the look through every record had it; that look was 7 % of the step)
        static std::vector<uint32_t> s_agrf, s_agrfNext;       // (this walk's bits, the next one's)
        static std::vector<uint32_t> s_aiOfSlot;                // (a slot's place in the list, + 1)
        static std::vector<uint32_t> s_aiDepFirst, s_aiDep;     // (each record's dependents: s_aiDep from its first to the next's)
        static bool s_fSparse = false;
        static const bool s_fNoSparse = std::getenv("SLY2N_XFALL") != nullptr;   // (debug: the look through every record)
        if (fListNew)
        {
            s_fSparse = !s_fNoSparse;
            s_aiOfSlot.assign((size_t(s_islotMac) + 7) & ~size_t(7), 0);
            for (size_t i = 0; i < cpxf; ++i)
            {
                if (awalk[i].slot < 2) s_fSparse = false;   // (a record without a slot of its own)
                else s_aiOfSlot[awalk[i].slot] = uint32_t(i) + 1;
            }
            s_agrf.assign((cpxf + 31) / 32, 0);
            s_agrfNext.assign((cpxf + 31) / 32, 0xFFFFFFFFu);   // (all of them once)
            s_aiDepFirst.assign(cpxf + 1, 0);
            for (size_t i = 0; i < cpxf; ++i)
                if (awalk[i].slotRef >= 2)
                {
                    if (const uint32_t k = awalk[i].slotRef < s_aiOfSlot.size() ? s_aiOfSlot[awalk[i].slotRef] : 0) ++s_aiDepFirst[k];
                    else s_fSparse = false;   // (refers to a record outside the list)
                }
                else if (awalk[i].slotRef == 0) s_fSparse = false;
            for (size_t i = 0; i < cpxf; ++i) s_aiDepFirst[i + 1] += s_aiDepFirst[i];
            s_aiDep.resize(s_aiDepFirst[cpxf]);
            std::vector<uint32_t> aiAt(s_aiDepFirst.begin(), s_aiDepFirst.end());
            for (size_t i = 0; i < cpxf; ++i)
                if (awalk[i].slotRef >= 2 && awalk[i].slotRef < s_aiOfSlot.size())
                    if (const uint32_t k = s_aiOfSlot[awalk[i].slotRef]) s_aiDep[aiAt[k - 1]++] = uint32_t(i);
            if (!s_fSparse) std::printf("object records: every one looked at\n");
        }
        if (s_fSparse)
        {
            s_agrf.swap(s_agrfNext);
            std::fill(s_agrfNext.begin(), s_agrfNext.end(), 0);
            uint32_t* const agrf = s_agrf.data();
            uint32_t* const agrfNext = s_agrfNext.data();
            const auto markDeps = [&](size_t i, size_t iDone) {
                for (uint32_t k = s_aiDepFirst[i]; k < s_aiDepFirst[i + 1]; ++k)
                {
                    const uint32_t j = s_aiDep[k];
                    (j > iDone ? agrf : agrfNext)[j / 32] |= 1u << (j & 31);
                }
            };
            const size_t cslot = s_aiOfSlot.size();
            for (size_t k = 0; k < cslot; k += 8)
            {
                uint32_t a[2];
                std::memcpy(a, &g_afXfWritten[k], 8);
                if (!(a[0] | a[1])) continue;
                for (size_t is = k; is < k + 8; ++is)
                    if (g_afXfWritten[is])
                        if (const uint32_t i1 = s_aiOfSlot[is])
                        {
                            const size_t i = i1 - 1;
                            agrf[i / 32] |= 1u << (i & 31);
                            if (!g_averXf[is])   // (its world itself written: those before it take it now, as it is)
                                for (uint32_t q = s_aiDepFirst[i]; q < s_aiDepFirst[i + 1]; ++q) agrf[s_aiDep[q] / 32] |= 1u << (s_aiDep[q] & 31);
                        }
            }
            for (size_t iw = 0; iw < s_agrf.size(); ++iw)
                while (agrf[iw])
                {
                    const uint32_t ibit = uint32_t(__builtin_ctz(agrf[iw]));
                    agrf[iw] &= agrf[iw] - 1;
                    const size_t i = iw * 32 + ibit;
                    if (i >= cpxf) break;
                    XFWALK& w = awalk[i];
                    const uint32_t ver = g_averXf[w.slot];
                    UpdateXfWorldIfChanged(s_apxf[i], w);
                    if (g_averXf[w.slot] != ver) markDeps(i, i);
                }
        }
        else
        for (size_t i = 0; i < cpxf; ++i)
        {
            XFWALK& w = awalk[i];
            if (!(g_afXfWritten[w.slot] | g_afXfWritten[w.slotRef]) && g_averXf[w.slotRef] == w.verRef) continue;
            UpdateXfWorldIfChanged(s_apxf[i], w);
        }
        if (static int s_cstep = 0; ++s_cstep % 600 == 0)
        {
            CaneWiiU::LogXfWorlds(unsigned(cpxf), s_cxfWalked / 600, s_cxfMade / 600, s_cList);
            s_cList = 0;
            s_cxfWalked = s_cxfMade = 0;
        }
        // (debug: SLY2N_XFCHECK=1: every kept world made again and compared)
        if (static const bool s_fXfCheck = std::getenv("SLY2N_XFCHECK") != nullptr; s_fXfCheck)
        {
            static int s_cbad = 0;
            size_t cseen = 0;
            std::vector<XF*> apxf;
            for (ALO* palo : apaloRoot) CollectHierarchyXfs(palo, apxf);
            if (apxf.size() != s_apxf.size() && ++s_cbad <= 20) std::printf("xfcheck: the list differs (%zu, %zu)\n", apxf.size(), s_apxf.size());
            std::vector<glm::mat4> amat(apxf.size());
            for (size_t i = 0; i < apxf.size(); ++i) amat[i] = apxf[i]->matWorld;
            for (size_t i = 0; i < apxf.size(); ++i)
            {
                const XF* p = apxf[i];
                // (a reference to another hierarchy is one step old when that comes later: left out)
                if (p->pxfRef && p->pxfRef->palo != p->palo && (!p->palo->paloParent || p->pxfRef->palo != p->palo->paloParent)) continue;
                glm::mat4 m = p->mat;
                if (p->pxfRef) glm::MulInto(m, p->pxfRef->matWorld, p->mat);
                ++cseen;
                if (std::memcmp(&m, &amat[i], sizeof(m)) != 0 && ++s_cbad <= 20) std::printf("xfcheck: ERROR object %d record %d stale\n", p->palo->oid, int(i));
            }
            static int s_cs = 0;
            if (++s_cs % 100 == 0) std::printf("xfcheck: %d steps, %zu records checked, %d bad\n", s_cs, cseen, s_cbad);
        }
        return;
    }
#endif
    static std::unordered_map<const ALO*, uint32_t> s_mpiroot;
    static std::vector<ALO*> s_apaloKey;
    const bool rootsChanged = s_apaloKey != apaloRoot;
    if (rootsChanged)
    {
        s_apaloKey = apaloRoot;
        s_mpiroot.clear();
        for (size_t i = 0; i < apaloRoot.size(); ++i) s_mpiroot.emplace(apaloRoot[i], uint32_t(i));
    }
    const size_t c = apaloRoot.size();
    static std::vector<HIERDEP> s_adep;
#ifndef __WIIU__
#ifdef __SWITCH__
    constexpr bool usePlan = true;
#else
    // Keep normal gameplay on the default scheduler. A burst can reuse the
    // evaluation order, never the pose or the results of a simulation step.
    static const bool allowPlan = std::getenv("SLY2N_SKIP_NO_PLAN") == nullptr;
    const bool usePlan = skipping && allowPlan;
#endif
    static CaneXf::RootGroups groups;
    auto isAlo = [](LO* child) { return FCidDerivedFrom(child->Cid(), 0x30); };
    static uint32_t serial, parentChanges;
    static size_t objects;
    // The plan holds XF pointers. Discard it on world, topology or storage changes.
    static bool valid = false;
    if (!usePlan || !g_psw) valid = false;
    if (usePlan && !CaneXf::linksChanged.exchange(false, std::memory_order_relaxed) && valid &&
        serial == g_psw->serial && objects == g_psw->aploAll.size() && parentChanges == g_cLoParentChanges && !rootsChanged)
    {
        groups.Update(PassHelpers(), apaloRoot, false, NextGenXfWorld, isAlo);
        return;
    }
#endif
    if (s_adep.size() < c) s_adep.resize(c);
    PassHelpers().ForBlocks(c, 16, [&](size_t iFirst, size_t iLim) {
        for (size_t i = iFirst; i < iLim; ++i)
        {
            HIERDEP& dep = s_adep[i];
            dep.fOut = false;
            dep.airoot.clear();
            ClassifyHierarchy(apaloRoot[i], apaloRoot[i], s_mpiroot, dep);
        }
    });
#ifndef __WIIU__
    if (usePlan)
    {
        groups.Build(s_adep, uint32_t(c));
        if (g_psw)
        {
            serial = g_psw->serial;
            parentChanges = g_cLoParentChanges;
            objects = g_psw->aploAll.size();
            valid = true;
        }
        groups.Update(PassHelpers(), apaloRoot, true, NextGenXfWorld, isAlo);
        return;
    }
#endif
#ifndef __SWITCH__
    static std::vector<uint8_t> s_afSerial;
    s_afSerial.assign(c, 0);
    for (size_t i = 0; i < c; ++i)
    {
        if (!s_adep[i].fOut) continue;
        s_afSerial[i] = 1;
        for (uint32_t j : s_adep[i].airoot)
            if (j > i) s_afSerial[j] = 1;
    }
    PassHelpers().ForBlocks(c, 8, [&](size_t iFirst, size_t iLim) {
        for (size_t i = iFirst; i < iLim; ++i)
            if (!s_afSerial[i]) UpdateAloHierarchyWorlds(apaloRoot[i]);
    });
    for (size_t i = 0; i < c; ++i)
        if (s_afSerial[i]) UpdateAloHierarchyWorlds(apaloRoot[i]);
    if (static const bool s_fStats = std::getenv("SLY2N_HIERSTATS") != nullptr; s_fStats)
    {
        static int s_cstep = 0;
        if (++s_cstep % 300 == 0)
        {
            size_t cOut = 0, cSerial = 0;
            for (size_t i = 0; i < c; ++i) cOut += s_adep[i].fOut, cSerial += s_afSerial[i];
            std::printf("hierstats: %zu roots, %zu refer outside, %zu walked in order\n", c, cOut, cSerial);
        }
    }
#endif
}
}  // namespace

#ifdef __WIIU__
void FreeXfSlot(uint32_t i)
{
    std::lock_guard<std::mutex> lock(s_mutexSlot);
    g_averXf[i] = 0, g_afXfWritten[i] = 1;
    s_aislotFree.push_back(i);
}
#endif

void UpdateAloRootsWorlds(const std::vector<ALO*>& apaloRoot, [[maybe_unused]] bool skipping)
{
    static const bool s_fSerial = std::getenv("SLY2N_HIERSERIAL") && std::atoi(std::getenv("SLY2N_HIERSERIAL")) != 0;
    static const bool s_fCheck = std::getenv("SLY2N_HIERCHECK") && std::atoi(std::getenv("SLY2N_HIERCHECK")) != 0;
    if (s_fSerial)
    {
        for (ALO* palo : apaloRoot) UpdateAloHierarchyWorlds(palo);
        return;
    }
    if (!s_fCheck)
    {
        UpdateAloRootsWorldsParallel(apaloRoot, skipping);
        return;
    }
    // (debug) the serial walk's results from the same start, compared bit for bit with the parallel walk's
    std::vector<XF*> apxf;
    for (ALO* palo : apaloRoot) CollectHierarchyXfs(palo, apxf);
    std::vector<glm::mat4> amatStart(apxf.size()), amatSerial(apxf.size());
    for (size_t i = 0; i < apxf.size(); ++i) amatStart[i] = apxf[i]->matWorld;
    for (ALO* palo : apaloRoot) UpdateAloHierarchyWorlds(palo);
    for (size_t i = 0; i < apxf.size(); ++i) amatSerial[i] = apxf[i]->matWorld, apxf[i]->matWorld = amatStart[i];
    UpdateAloRootsWorldsParallel(apaloRoot, skipping);
    static int s_cstep = 0, s_cbad = 0;
    ++s_cstep;
    for (size_t i = 0; i < apxf.size(); ++i)
        if (std::memcmp(&amatSerial[i], &apxf[i]->matWorld, sizeof(glm::mat4)) != 0 && ++s_cbad <= 20)
            std::printf("hiercheck: step %d: a record of object %d differs from the serial walk\n", s_cstep, apxf[i]->palo ? apxf[i]->palo->oid : -1);
    if (s_cstep % 600 == 0) std::printf("hiercheck: %d steps, %d records differed, %zu records\n", s_cstep, s_cbad, apxf.size());
}

// orig 0x001F4010 (ALO vt slot 37 SetMatrix): the first record's local = m * local (the original's 0x11C168(m,
// local) transforms each of the local matrix's rows by m)
void SetAloMatrix(ALO* palo, const glm::mat4& mat)
{
    if (static const char* s_szMove = std::getenv("SLY2N_MOVEPRINT"); s_szMove && std::atoi(s_szMove) == palo->oid)
    {
        void* apv[16];
        std::fprintf(stderr, "move %d by SetAloMatrix t %.3f:\n", palo->oid, g_clock.t);
        backtrace_symbols_fd(apv, backtrace(apv, 16), 2);
    }
    if (palo->axf.empty()) return;
    XF& xf = *palo->axf[0];
    // (0x11C168(m, local): each of the local matrix's columns transformed by m, i.e. m * local: the placement is
    // applied after the object's own matrix; local * m rotated the placement's position by the object's own
    // rotation about the world origin, U18: Prague's 24046 instances 45 degrees around the city)
    xf.mat = mat * xf.mat;
}

// orig: 0x001F21B8 (the physics implementation's base move is the native world's parent lists)
void SetAloParent(ALO* palo, ALO* paloNew, XF* pxfNew, int grf)
{
    ReparentAlo(palo, paloNew, pxfNew, grf, [](ALO* p, ALO* q, XF*, int) {
        SetLoParentActivation(g_psw, p, q, true);
    });
}
NATIVEFN(0x1F21B8, SetAloParent);

// The loaded data of an ALO copied for a clone (orig vt slot 40 CloneLo): the records (references into the
// original's records go to the copy's, into the original's parent's to the copy's parent's), the mesh (shared),
// the collision entries.
void CloneAloData(const ALO* paloSrc, ALO* paloDst)
{
    auto remap = [&](XF* pxf) -> XF* {
        if (!pxf) return nullptr;
        auto find = [&](const ALO* pa, ALO* pb) -> XF* {
            if (!pa || !pb) return nullptr;
            for (size_t i = 0; i < pa->axf.size() && i < pb->axf.size(); ++i)
                if (pa->axf[i].get() == pxf) return pb->axf[i].get();
            return nullptr;
        };
        if (XF* p = find(paloSrc, paloDst)) return p;
        if (XF* p = find(paloSrc->paloParent, paloDst->paloParent)) return p;
        return pxf;  // a base record (0x2000) or the parent's own
    };
    CaneXf::Invalidate();
    paloDst->axf.clear();
    ++g_cLoParentChanges;   // (the walk's list of records, UpdateAloRootsWorldsParallel)
    for (const auto& pxf : paloSrc->axf)
    {
        paloDst->axf.push_back(std::make_unique<XF>(*pxf));
        paloDst->axf.back()->palo = paloDst;
    }
    for (auto& pxf : paloDst->axf)
    {
        pxf->pxfRef = remap(pxf->pxfRef);
        pxf->pxfOrigin = remap(pxf->pxfOrigin);
    }
    for (int i = 0; i < 3; ++i) paloDst->apxfRef[i] = remap(paloSrc->apxfRef[i]);
    paloDst->apartxf = paloSrc->apartxf;
    for (auto& part : paloDst->apartxf) part.second = remap(part.second);
    // (the physics port) the links follow the copy's records (orig 0x1F6068: kind 15's payload)
    paloDst->alink = paloSrc->alink;
    for (auto& pxf : paloDst->axf)
        if (pxf->mode == 15) pxf->pvA8 = nullptr;
    for (ALOLINK& l : paloDst->alink)
    {
        l.pxfTarget = remap(l.pxfTarget);
        l.pxf = remap(l.pxf);
        if (l.pxf) l.pxf->pvA8 = &l;
    }
    // (the physics port) the chains follow the copy's records (orig 0x1F6068: kind 16's group)
    paloDst->achain = paloSrc->achain;
    for (ALOCHAIN& c : paloDst->achain)
        for (ALOCHAINE& e : c.ae)
        {
            e.pchain = &c;
            e.pxf = remap(e.pxf);
            if (e.pxf) e.pxf->pvA8 = &e;
        }
    paloDst->uMeta = paloSrc->uMeta;
    // (orig 0x16EA80: the meshes are shared; an animation marked as the object's own is copied, e.g. the ballroom's guests)
    paloDst->pglobset = FGlobsetOwnSaas(paloSrc->pglobset.get()) ? PglobsetCloneOwnSaas(paloSrc->pglobset.get(), paloDst) : paloSrc->pglobset;
    // (drawable as the loaded one: +0x40 bit 8 with its glob set, LoadAloFromBrx's; a copy's flags start from InitLo)
    if (paloDst->pglobset && !paloDst->pglobset->aglob.empty()) paloDst->grfUpd |= 8;
    paloDst->asoe = paloSrc->asoe;
    for (SOE& e : paloDst->asoe) e.pxf = remap(e.pxf);
    // the groups' run-time flags (+0xC0's +0xC 0x800, set by the loader's options before the copy: 0x1F6978 /
    // 0x1F69F8) go with the copy (CloneLo copies the object's memory and reallocates the group array with its contents)
    paloDst->aglobShown = paloSrc->aglobShown;
    paloDst->fHasState = paloSrc->fHasState;
    paloDst->gMass = paloSrc->gMass;
    paloDst->matInertia = paloSrc->matInertia;
    CloneAloPhys(paloSrc, paloDst);  // (the physics port)
    CloneLaser(paloSrc, paloDst);    // orig 0x1DE518: the laser's independent endpoint storage
    CloneTrail(paloSrc, paloDst);    // authored vertices for the copy's independent history
}

// orig: 0x001F6978 / 0x001F69F8
void ShowAloGlobs(ALO* palo, int32_t k, bool fShow)
{
    if (!palo) return;
    static const char* s_szOid = std::getenv("SLY2N_SCENEOID");  // (debug, scenesw.cpp)
    if (s_szOid && palo->oid == std::atoi(s_szOid)) std::printf("sceneoid %d %p: groups %d %s\n", palo->oid, (void*)palo, k, fShow ? "shown" : "hidden");
    bool f = false;
    for (auto& [n, fShown] : palo->aglobShown)
        if (n == k) { fShown = fShow; f = true; }
    if (!f) palo->aglobShown.emplace_back(k, fShow);
    // (the group's collision entry: TODO(physics): the +0xB8 entry's +0x24 SOE is not linked natively; by tag)
}
bool FAloGlobShown(const ALO* palo, int32_t n0, bool fDefault)
{
    for (const auto& [n, fShown] : palo->aglobShown)
        if (n == n0) return fShown;
    return fDefault;
}
// orig: 0x001F6AC8 / 0x001F6B48
void SetAloSoesByTag(ALO* palo, int32_t k, bool fOn)
{
    if (!palo) return;
    for (SOE& e : palo->asoe)
        if (e.tag == k)
        {
            if (fOn) SetSoeOn(palo, &e);
            else SetSoeOff(palo, &e);
        }
}

// EOPIDs 29 / 30: the loader's velocity and angular velocity (the setters' PMFs: vt slots 35 / 36, SetAloVelocityTo
// 0x1F4488 / SetAloAngVelocityTo 0x1F46D8), e.g. the rooftop vents' turbines 139218 spinning (option 30)
namespace
{
struct INITALOSETTERS
{
    INITALOSETTERS()
    {
        // orig: 0x00100958 -> 0x001A58D0 (option 33: parent, preservation flags; original slot 10)
        RegisterObjectMethod(0x100958, [](LO* plo, const std::vector<CRef>& a) {
            LO* ploNew = PloArg(a, 0);
            ALO* paloNew = ploNew && FCidDerivedFrom(ploNew->Cid(), 0x30) ? static_cast<ALO*>(ploNew) : nullptr;
            using PFN = void (*)(LO*, ALO*, XF*, int);
            if (std::getenv("SLY2N_PARENTPRINT"))
            {
                std::string str;
                if (a.size() > 1) PrintRef(a[1], &str);
                std::fprintf(stderr, "parent %d -> %d grf %d (%s)\n", plo->oid, ploNew ? ploNew->oid : -1, NArg(a, 1), str.c_str());
            }
            if (PFN pfn = PfnVt<PFN>(plo, 10)) pfn(plo, paloNew, nullptr, NArg(a, 1));
            return CRef(TAGK_Void);
        });
        RegisterObjectSetter(29, [](LO* plo, const CRef& r) {
            if (FCidDerivedFrom(plo->Cid(), 0x30)) SetAloVelocityTo(static_cast<ALO*>(plo), r.GetVector());
        });
        // EOPID 29's getter (option 63): vt slot 33, the position record's world velocity (0x1F4440); e.g. the RC
        // chopper's bombs inherit 0.6 x its velocity (its script's option 1535)
        RegisterObjectGetter(29, [](LO* plo) {
            CRef r;
            using PFN = glm::vec3 (*)(ALO*);
            if (FCidDerivedFrom(plo->Cid(), 0x30))
            {
                ALO* palo = static_cast<ALO*>(plo);
                PFN pfn = reinterpret_cast<PFN>(PvNativeVt(palo, 33));
                r.SetVector(pfn ? pfn(palo) : VelAloPos(palo));
            }
            else r.SetVector(glm::vec3(0.0f));
            return r;
        });
        RegisterObjectSetter(30, [](LO* plo, const CRef& r) {
            if (std::getenv("SLY2N_SETTERPRINT"))
                std::printf("setter 30 %d: %.3f %.3f %.3f rot %p\n", plo->oid, r.GetVector().x, r.GetVector().y, r.GetVector().z,
                            FCidDerivedFrom(plo->Cid(), 0x30) ? (void*)PxfRot(static_cast<ALO*>(plo)) : nullptr);
            if (FCidDerivedFrom(plo->Cid(), 0x30)) SetAloAngVelocityTo(static_cast<ALO*>(plo), r.GetVector());
            if (std::getenv("SLY2N_SETTERPRINT") && FCidDerivedFrom(plo->Cid(), 0x30) && PxfRot(static_cast<ALO*>(plo)))
                std::printf("  after: kind %d mode %d\n", PxfRot(static_cast<ALO*>(plo))->kind, PxfRot(static_cast<ALO*>(plo))->mode);
        });
    }
} s_initalosetters;
}  // namespace

// orig 0x001A6AF8
bool FLoInParentChain(const LO* plo, const LO* ploAncestor)
{
    while (plo && plo != ploAncestor) plo = plo->paloParent;
    return plo != nullptr;
}
