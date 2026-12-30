int IspliceBlockCur(struct SW* psw);
#include "../platform/switch/xf_links.h"
#include <execinfo.h>
#include "shd.h"
#include "game/sly3.h"
#include "wr.h"
#include "clock.h"
#include "breakable.h"
#include "laser.h"
#include "trail.h"
// The classes' LoadXxxFromBrx functions (vtable slot 14 of the original classes), bound by original address
// (cls.cpp), and the native struct of each class.
//
// Most classes' loaders are their base's plus non-reading setup (allocation, links, defaults): those parts are
// marked TODO(M3/M4) with the original function they call, for when the class's behaviour is ported.

#include "activate.h"
#include "editrec.h"
#include "task.h"
#include "scpt.h"
#include "alo.h"
#include "sm.h"
#include "bis.h"
#include "brx.h"
#include "cls.h"
#include "readtrace.h"
#include "sw.h"
#include "so.h"
#include "splicemap.h"

#include <algorithm>
#include <cfloat>
#include <cstring>
#include <functional>
#include <stdexcept>
#include <unordered_map>

// vt slot 37 (SetMatrix: ALO 0x1F4010, LOX 0x231598): the object placed by m (m * its own matrix)
void SetLoMatrix(LO* plo, const glm::mat4& m)
{
    if (FIsLoDerivedFrom(plo, S3CID(0x30)))
    {
        SetAloMatrix(static_cast<ALO*>(plo), m);
        UpdateAloHierarchyWorlds(static_cast<ALO*>(plo));  // (its world now: the activation measures it at once)
    }
    else if (FIsLoDerivedFrom(plo, S3CID(3))) static_cast<LOX*>(plo)->mat = m * static_cast<LOX*>(plo)->mat;  // (0x231598: 0x11C168(t, m, local))
}

// vt slot 10 (part): the object's placement relative to a record of its new parent (the proxy's channel)
void SetLoChannel(LO* plo, XF* pxf)
{
    if (static const char* s_szMove = std::getenv("SLY2N_MOVEPRINT"); s_szMove && std::atoi(s_szMove) == plo->oid)
    {
        void* apv[16];
        std::fprintf(stderr, "move %d by SetLoChannel t %.3f:\n", plo->oid, g_clock.t);
        backtrace_symbols_fd(apv, backtrace(apv, 16), 2);
    }
    if (!pxf) return;
    if (FIsLoDerivedFrom(plo, S3CID(0x30)))
    {
        ALO* palo = static_cast<ALO*>(plo);
        if (!palo->axf.empty() && !palo->axf[0]->pxfRef) CaneXf::SetRef(palo->axf[0]->pxfRef, pxf);
    }
    else if (FIsLoDerivedFrom(plo, S3CID(3)) && !static_cast<LOX*>(plo)->pxf) static_cast<LOX*>(plo)->pxf = pxf;
}

namespace
{

// orig 0x001A5C28 LoadLoFromBrx
void LoadLoFromBrx(LO* plo, CBinaryInputStream* pbis)
{
    LOADFN(0x1A5C28);
    LoadOptionsFromBrx(plo->aopt, plo, pbis);
}

// orig 0x00231768 LoadLoxBaseFromBrx: the transform reference (vt slot 49), the matrix, the load flags
void LoadLoxBaseFromBrx(LO* plo, CBinaryInputStream* pbis)
{
    LOADFN(0x231768);
    LOX* plox = static_cast<LOX*>(plo);
    plox->ixfRef = pbis->S16Read();
    plox->pxf = PxfFindLox(plox, plox->ixfRef);
    if (g_peditrec) g_peditrec->afield.push_back({plo, EDITFK_LoxMatrix, 0, -1, -1, pbis->m_ib});   // (PC: the map editor)
    plox->mat = pbis->ReadMatrix4();
    // TODO(M3): 0x2313F0
    plox->grfLoad = pbis->U32Read();
    SetLoMask(g_psw, plox, plox->grfLoad);  // orig 0x1A6D28(p, U32)
}

// orig 0x00231170 LoadLoxFromBrx
void LoadLoxFromBrx(LO* plo, CBinaryInputStream* pbis)
{
    LOADFN(0x231170);
    LoadLoxBaseFromBrx(plo, pbis);
    LoadOptionsFromBrx(plo->aopt, plo, pbis);
}

// orig 0x002317E0: objects loaded by a LOX: children of the LOX's parent, placed by the LOX's matrix
void LoadLoxChildrenFromBrx(LOX* plox, CBinaryInputStream* pbis, std::vector<LO*>* papo)
{
    LOADFN(0x2317E0);
    PushXfBase(plox->pxf);
    LOSINK sink;
    sink.papo = papo;
    LoadSwObjsFromBrx(g_psw, plox->paloParent, pbis, &sink);
    PopXfBase();
    if (papo)
        for (LO* plo : *papo) SetLoMatrix(plo, plox->mat);  // vt slot 37
}

// orig 0x00227380 (cid 5) (orig3: 0x27E918, the same C in the Sly 3 decomp)
void LoadVolumeFromBrx(LO* plo, CBinaryInputStream* pbis)
{
    LOADFN(0x227380);
    LOXGEOM* p = static_cast<LOXGEOM*>(plo);
    LoadLoxBaseFromBrx(p, pbis);
    p->u = pbis->U32Read();
    pbis->ReadGeom(&p->geom);
    pbis->ReadBsp(&p->geom, &p->bsp);
    LoadOptionsFromBrx(p->aopt, p, pbis);
}

// orig 0x00227BB8 (cid 0x16 family)
void LoadShapeFromBrx(LO* plo, CBinaryInputStream* pbis)
{
    LOADFN(0x227BB8);
    LOXSHAPE* p = static_cast<LOXSHAPE*>(plo);
    LoadLoxFromBrx(p, pbis);
    pbis->ReadGeom(&p->geom);
    pbis->ReadBsp(&p->geom, &p->bsp);
    // orig: 0x00227BB8, component minima/maxima 0x11F288 / 0x11F2B8.
    if (!p->geom.apos.empty())
    {
        glm::vec3 lo(FLT_MAX), hi(-FLT_MAX);
        for (const glm::vec3& pos : p->geom.apos) lo = glm::min(lo, pos);
        for (const glm::vec3& pos : p->geom.apos) hi = glm::max(hi, pos);
        p->posBound = lo * 0.5f + hi * 0.5f;
        const glm::vec3 d = p->posBound - lo;
        p->radiusBoundSquared = (d.x * d.x + d.y * d.y) + d.z * d.z;
    }
    else p->radiusBoundSquared = -FLT_MAX;
}

// orig 0x00149358
void LoadShape149358FromBrx(LO* plo, CBinaryInputStream* pbis)
{
    LOADFN(0x149358);
    LoadShapeFromBrx(plo, pbis);
    // TODO(M3): 0x148738
}

// orig 0x00228250: a 64-byte key record, kept when its words 1 and 15 differ (the original's "is set")
uint32_t LoadKeyRecordFromBrx(CBinaryInputStream* pbis, uint8_t* pbOut = nullptr)
{
    LOADFN(0x228250);
    uint32_t aw[16];
    pbis->Read(64, aw);
    if (g_pfnNoteKeyRecord) g_pfnNoteKeyRecord(aw, KEYK_Exit, -1, -1);
    if (pbOut) std::memcpy(pbOut, aw, 64);
    return aw[1] != aw[15] ? 1u : 0u;
}

// orig 0x002282B0 (cid 0x1A)
void LoadShapeKeysFromBrx(LO* plo, CBinaryInputStream* pbis)
{
    LOADFN(0x2282B0);
    LOXSHAPE* p = static_cast<LOXSHAPE*>(plo);
    LoadShapeFromBrx(p, pbis);
    std::array<uint8_t, 64> ab{};
    p->uX = LoadKeyRecordFromBrx(pbis, ab.data());
    p->aabKey.push_back(ab);
    const int c = pbis->U8Read();
    for (int i = 0; i < c; ++i)
    {
        p->au.push_back(LoadKeyRecordFromBrx(pbis, ab.data()));
        p->aabKey.push_back(ab);
    }
}

// orig 0x00228140 / 0x00228720: LOX + a skipped string
void LoadLoxName228140FromBrx(LO* plo, CBinaryInputStream* pbis)
{
    LOADFN(0x228140);
    LoadLoxFromBrx(plo, pbis);
    pbis->SkipStringSw();
}
void LoadLoxName228720FromBrx(LO* plo, CBinaryInputStream* pbis)
{
    LOADFN(0x228720);
    LoadLoxFromBrx(plo, pbis);
    pbis->SkipStringSw();
}

// orig 0x0012EB78, 0x001BEA88, 0x002035A8: the LOX loader with class setup around it
void LoadLox12EB78FromBrx(LO* plo, CBinaryInputStream* pbis)
{
    LOADFN(0x12EB78);
    LoadLoxFromBrx(plo, pbis);
}
void LoadLox1BEA88FromBrx(LO* plo, CBinaryInputStream* pbis)
{
    LOADFN(0x1BEA88);
    LoadLoxFromBrx(plo, pbis);
}
void LoadLox2035A8FromBrx(LO* plo, CBinaryInputStream* pbis)
{
    LOADFN(0x2035A8);
    LoadLoxFromBrx(plo, pbis);  // (defaults set before: +0xE0 75, +0xE8 0.25, +0x104 5000)
}

// orig 0x001E5DF8 (cid 0x0A family) (orig3: 0x22D780, the same C in the Sly 3 decomp)
void LoadPathFromBrx(LO* plo, CBinaryInputStream* pbis)
{
    LOADFN(0x1E5DF8);
    LOXPATH* p = static_cast<LOXPATH*>(plo);
    LoadLoxBaseFromBrx(p, pbis);
    const std::size_t ibCrvEdit = pbis->m_ib;   // (PC: the map editor, editrec.h)
    p->fE0 = pbis->S8Read();
    p->nE4 = pbis->S8Read();
    const int c = pbis->U16Read();
    if (g_peditrec) g_peditrec->afield.push_back({plo, EDITFK_Path, c, p->nE4, p->fE0, ibCrvEdit});
    p->an.resize(c);
    pbis->Read(static_cast<std::size_t>(c) * 4, p->an.data());
    for (int i = 0; i < c; ++i) p->avecF4.push_back(pbis->ReadVector());
    if (p->fE0)
    {
        for (int i = 0; i < c; ++i) p->avec140.push_back(pbis->ReadVector());
        for (int i = 0; i < c; ++i) p->avec144.push_back(pbis->ReadVector());
    }
    LoadOptionsFromBrx(p->aopt, p, pbis);
    // TODO(M3): 0x1E6180
}
void LoadPath1BC088FromBrx(LO* plo, CBinaryInputStream* pbis)
{
    LOADFN(0x1BC088);
    LoadPathFromBrx(plo, pbis);
}

// orig 0x001C03C0 (cid 0x11)
void LoadMeshZoneFromBrx(LO* plo, CBinaryInputStream* pbis)
{
    LOADFN(0x1C03C0);
    LOXMESH* p = static_cast<LOXMESH*>(plo);
    LoadLoxFromBrx(p, pbis);
    const int cvtx = pbis->U16Read();
    const int ctri = pbis->U16Read();
    p->avtx.resize(cvtx);
    for (int i = 0; i < cvtx; ++i)
    {
        p->avtx[i].pos = pbis->ReadVector();
        const int c = pbis->U8Read();
        for (int j = 0; j < c; ++j) p->avtx[i].aivtx.push_back(pbis->U16Read());
    }
    p->atri.resize(ctri);
    for (int k = 0; k < ctri; ++k)
        for (int i = 0; i < 3; ++i) p->atri[k][i] = pbis->U16Read();
    const int cpt = pbis->U16Read();
    p->apt.resize(cpt);
    for (int i = 0; i < cpt; ++i)
    {
        p->apt[i].x = pbis->F32Read();
        p->apt[i].y = pbis->F32Read();
        p->apt[i].z = pbis->F32Read();
        p->apt[i].c = pbis->U16Read();
        p->apt[i].d = pbis->U16Read();
    }
    // TODO(M3): 0x1C0880
    if (p->oid == 0x2CA) g_psw->ploMesh2CA = p;
    ++g_psw->cmeshes;
}

// orig 0x00185150 (cid 8/9)
void LoadPntsFromBrx(LO* plo, CBinaryInputStream* pbis)
{
    LOADFN(0x185150);
    LOXPTS* p = static_cast<LOXPTS*>(plo);
    LoadLoxBaseFromBrx(p, pbis);
    const int cv = pbis->S16Read();
    for (int i = 0; i < cv; ++i) p->avec.push_back(pbis->ReadVector());
    const int cx = pbis->S16Read();
    p->ax1.resize(cx > 0 ? cx : 0);
    for (int j = 0; j < cx; ++j)
        for (int k = 0; k < 3; ++k) p->ax1[j][k] = pbis->S16Read();
    p->ax2.resize(cx > 0 ? cx : 0);
    for (int j = 0; j < cx; ++j)
        for (int k = 0; k < 3; ++k) p->ax2[j][k] = pbis->S16Read();
    LoadOptionsFromBrx(p->aopt, p, pbis);
}

// orig 0x00220FD0 (cid 0x0F)
void LoadZoneFromBrx(LO* plo, CBinaryInputStream* pbis)
{
    LOADFN(0x220FD0);
    LOXGEOM* p = static_cast<LOXGEOM*>(plo);
    LoadLoxBaseFromBrx(p, pbis);
    pbis->ReadGeom(&p->geom);
    pbis->ReadBsp(&p->geom, &p->bsp);
    // TODO(M3): 0x221818
    LoadOptionsFromBrx(p->aopt, p, pbis);
    // TODO(M3): 0x221940
    LoadLoxChildrenFromBrx(p, pbis, &p->aploChild);
}

// orig 0x0015C1E8 (cid 0x1F)
void LoadGrouperFromBrx(LO* plo, CBinaryInputStream* pbis)
{
    LOADFN(0x15C1E8);
    LOXCHILD* p = static_cast<LOXCHILD*>(plo);
    LoadLoxFromBrx(p, pbis);
    LoadLoxChildrenFromBrx(p, pbis, &p->aploChild);
    if (std::getenv("SLY2N_GROUPERDEBUG"))
        std::printf("grouper %d parent %d: %zu children, the first's parent %d\n", p->oid, p->paloParent ? p->paloParent->oid : -1,
                    p->aploChild.size(), !p->aploChild.empty() && p->aploChild[0]->paloParent ? p->aploChild[0]->paloParent->oid : -1);
    // flag bit 57 on each; PostLoad (slot 9) of those not derived from 0x1E (TODO(M3): its body)
    for (LO* pc : p->aploChild)
        if (!FIsLoDerivedFrom(pc, S3CID(0x1E))) RemoveLo(g_psw, pc);
}

// orig 0x00159240 LoadEmitmeshFromBrx (orig3: 0x1775B8, the same C in the Sly 3 decomp)
void LoadEmitmeshFromBrx(LOXEMIT::EMITMESH* pem, CBinaryInputStream* pbis)
{
    LOADFN(0x159240);
    const int cpos = pbis->U16Read();
    for (int i = 0; i < cpos; ++i) pem->apos.push_back(pbis->ReadVector());
    const int ctri = pbis->U16Read();
    pem->atri.resize(ctri);
    for (int t = 0; t < ctri; ++t)
    {
        for (int i = 0; i < 3; ++i) pem->atri[t].aipos[i] = pbis->U16Read();
        pem->atri[t].sArea = pbis->F32Read();
    }
    pem->v20 = pbis->ReadVector();
    // orig3 0x1775B8: the vertex normals (each face's (P1 - P0) x (P2 - P0) added to its corners, then normalized; below
    // 1e-4 the default D_00317550 (0, 0, 1)), read by the vertex-normal direction (kind 5) of the emitters / effects
    pem->anormal.assign(pem->apos.size(), glm::vec3(0.0f));
    for (const auto& t : pem->atri)
    {
        auto P = [&](int k) { return size_t(t.aipos[k]) < pem->apos.size() ? pem->apos[size_t(t.aipos[k])] : glm::vec3(0.0f); };
        const glm::vec3 n = glm::cross(P(1) - P(0), P(2) - P(0));
        for (int k = 0; k < 3; ++k)
            if (size_t(t.aipos[k]) < pem->anormal.size()) pem->anormal[size_t(t.aipos[k])] += n;
    }
    for (glm::vec3& n : pem->anormal)
    {
        const float g = glm::length(n);
        n = g < 1e-4f ? glm::vec3(0.0f, 0.0f, 1.0f) : n / g;
    }
}

// The emitter's kind (its emitter record +0x10): set by the setter option 483 (emitters, 0x258A00) / 536
// (explosions, 0x259498) when still 0, or by a field option through the record's getter (0x258658 / 0x2595xx).
int EmitterKind(const LO* plo, int eopidSetter, uint32_t pfnGetter)
{
    int kind = static_cast<int>(plo->U32Field(pfnGetter, 0x10, 0));
    for (const OPT& opt : plo->aopt)
        if (opt.eopid == eopidSetter && !opt.aval.empty() && kind == 0) kind = opt.aval[0].n;
    return kind;
}

// orig 0x002584A8 / 0x00258F40: the emitter's colours (orig3: 0x2BC928, the same C in the Sly 3 decomp)
void LoadEmitColorsFromBrx(uint32_t fn, LOXEMIT* p, CBinaryInputStream* pbis)
{
    LoadScope scope(fn);
    const int n = pbis->U16Read();
    if (!n) return;
    p->nColors = pbis->U8Read();
    for (int i = 0; i < n; ++i)
    {
        uint32_t u = pbis->U32Read();
        if (fn == 0x2BC928 || fn == 0x2BD398) AdjustRgba(&u);   // (Sly 3's: each colour through 0x236908, the 3-D mode's)
        if (i < 32) p->argba.push_back(u);
    }
}

// orig 0x00258598 (cid 0x1D) / 0x00259030 (cid 0x20)
void LoadEmitterFromBrx(LO* plo, CBinaryInputStream* pbis)
{
    LOADFN(0x258598);
    LOXEMIT* p = static_cast<LOXEMIT*>(plo);
    LoadLoxFromBrx(p, pbis);
    if (EmitterKind(p, 483, 0x258658) == 3)
    {
        p->pemitmesh = std::make_unique<LOXEMIT::EMITMESH>();
        LoadEmitmeshFromBrx(p->pemitmesh.get(), pbis);
    }
    LoadEmitColorsFromBrx(0x2584A8, p, pbis);
}
void LoadExplFromBrx(LO* plo, CBinaryInputStream* pbis)
{
    LOADFN(0x259030);
    LOXEMIT* p = static_cast<LOXEMIT*>(plo);
    LoadLoxFromBrx(p, pbis);
    if (EmitterKind(p, 536, 1) == 3)
    {
        p->pemitmesh = std::make_unique<LOXEMIT::EMITMESH>();
        LoadEmitmeshFromBrx(p->pemitmesh.get(), pbis);
    }
    LoadEmitColorsFromBrx(0x258F40, p, pbis);
}

// orig3 0x2BCA18 (EMITTER 0x1B; Sly 2 0x258598) / 0x2BD488 (EXPLO 0x1F; Sly 2 0x259030): the LOX, the emission mesh
// when the position kind (the EMITB's +0x10: getter 0x2BCAD8, setter option 617; explosions 670) is 3 (0x1775B8, Sly 2's
// format), the colours (0x2BC928 / 0x2BD398). (the effects code; the old port's loaders3.cpp read all 39 worlds exactly)
void LoadEmitter3FromBrx(LO* plo, CBinaryInputStream* pbis)
{
    LOADFN(0x2BCA18);
    LOXEMIT* p = static_cast<LOXEMIT*>(plo);
    LoadLoxFromBrx(p, pbis);
    if (EmitterKind(p, 617, 0x2BCAD8) == 3)
    {
        p->pemitmesh = std::make_unique<LOXEMIT::EMITMESH>();
        LoadEmitmeshFromBrx(p->pemitmesh.get(), pbis);
    }
    LoadEmitColorsFromBrx(0x2BC928, p, pbis);
}
void LoadExpl3FromBrx(LO* plo, CBinaryInputStream* pbis)
{
    LOADFN(0x2BD488);
    LOXEMIT* p = static_cast<LOXEMIT*>(plo);
    LoadLoxFromBrx(p, pbis);
    if (EmitterKind(p, 670, 1) == 3)
    {
        p->pemitmesh = std::make_unique<LOXEMIT::EMITMESH>();
        LoadEmitmeshFromBrx(p->pemitmesh.get(), pbis);
    }
    LoadEmitColorsFromBrx(0x2BD398, p, pbis);
}

// orig 0x001624A8 (cid 0x84)
void LoadMissionFromBrx(LO* plo, CBinaryInputStream* pbis)
{
    LOADFN(0x1624A8);
    LoadLoFromBrx(plo, pbis);
    pbis->SkipStringSw();
}

// orig 0x001635F8 (cid 0x85)
void LoadTaskFromBrx(LO* plo, CBinaryInputStream* pbis)
{
    LOADFN(0x1635F8);
    LOLIST* p = static_cast<LOLIST*>(plo);
    LoadLoFromBrx(p, pbis);
    if (g_peditrec) g_peditrec->afield.push_back({plo, EDITFK_TaskLinks, 0, -1, -1, pbis->m_ib});   // (PC: the map editor)
    const int c94 = pbis->U8Read();
    for (int i = 0; i < c94; ++i) p->an90.push_back(pbis->S32Read());
    const int cA0 = pbis->U8Read();
    for (int i = 0; i < cA0; ++i) p->an9C.push_back(pbis->S32Read());
    pbis->SkipStringSw();
}

// orig 0x001731B8, 0x001DFB10, 0x0014A008: LO loaders with class setup around them
void LoadLo1731B8FromBrx(LO* plo, CBinaryInputStream* pbis) { LOADFN(0x1731B8); LoadLoFromBrx(plo, pbis); }
void LoadLo1DFB10FromBrx(LO* plo, CBinaryInputStream* pbis) { LOADFN(0x1DFB10); BeginScptLoad(plo); LoadLoFromBrx(plo, pbis); EndScptLoad(plo); }  // (scpt.cpp)
void LoadLo14A008FromBrx(LO* plo, CBinaryInputStream* pbis) { LOADFN(0x14A008); LoadLoFromBrx(plo, pbis); }
// orig3 0x21A928 (the ship spawner 0x9A: its two arrays around the LO's load; the options kept, game/ship3.cpp)
void LoadLo21A928FromBrx(LO* plo, CBinaryInputStream* pbis) { LOADFN(0x21A928); LoadLoFromBrx(plo, pbis); }

// orig 0x00153B08 (cid 0x7A)
void LoadLo153B08FromBrx(LO* plo, CBinaryInputStream* pbis)
{
    LOADFN(0x153B08);
    LOLIST* p = static_cast<LOLIST*>(plo);
    LoadLoFromBrx(p, pbis);
    const int c = pbis->U8Read();
    for (int i = 0; i < c; ++i)
    {
        LOLIST::E e;
        e.str = pbis->ReadStringSw();
        e.n4 = pbis->S8Read();
        e.n8 = pbis->S32Read();
        e.nC = pbis->S32Read();
        pbis->ReadRecord64(e.ab);
        p->ae.push_back(e);
    }
}

// orig 0x001C3DC8 LoadSoFromBrx: ALO + a skipped string (orig3: 0x1F3BC8, the same C in the Sly 3 decomp)
void LoadSoFromBrx(LO* plo, CBinaryInputStream* pbis)
{
    LOADFN(0x1C3DC8);
    LoadAloFromBrx(plo, pbis);
    pbis->SkipStringSw();
}

// orig 0x002039C0 (cid 0x33 family)
void LoadPoFromBrx(LO* plo, CBinaryInputStream* pbis)
{
    LOADFN(0x2039C0);
    LoadSoFromBrx(plo, pbis);
    // TODO(M3): 0x1A6F00, 0x1F8300
}

// orig 0x001A64E8: the class's named parts (a table {grf, id, ib} in the executable): records by tag (0x10),
// parts by id (0x20 / 0x40, TODO(anim)), else an object found by oid (grf 2: kind 4, 1: global, else among the
// object's own); 0x200 posts it (PostLoad, vt slot 9: it leaves the clonable children). Kept by offset.
// (Sly 3) the actors' part tables paired with Sly 2's (game/gen/parts.inc, tools/s3maps/gen_parts.py): the copied Sly 2
// code reads a part at its Sly 2 offset; an entry is stored there, and under FN3_TAG | its Sly 3 offset for code ported
// from the Sly 3 asm (PloPart3). A table not listed stores at its own (Sly 3) offsets.
namespace
{
struct PARTROW { uint32_t va3; int i; uint32_t ib3; int ib2; };
constexpr PARTROW c_apartrow[] = {
#define PARTMAP(va, i, ib3, ib2) {va, i, ib3, ib2},
#include "game/gen/parts.inc"
#undef PARTMAP
    // (s3-player) the Guru's table 0x349460 (his loader 0x22C260; not in parts.inc): the base sub-objects' parts at the
    // Sly 2 offsets Murray's / Bentley's rows give the same oid at the same Sly 3 offset (the jump +0x320, the
    // interaction +0x500, the safe ground, the binocucom); his own (the gaits +0x1494.., +0x15EC) at FN3_TAG | ib3 only
    {0x349460, 0, 0x1494, -1},
    {0x349460, 1, 0x14D4, -1},
    {0x349460, 2, 0x1544, -1},
    {0x349460, 3, 0x1584, -1},
    {0x349460, 4, 0x1134, 0x1028},
    {0x349460, 5, 0x15EC, -1},
    {0x349460, 6, 0x0390, 0x0380},
    {0x349460, 7, 0x0394, 0x0384},
    {0x349460, 8, 0x03E0, 0x03E0},
    {0x349460, 9, 0x03EC, 0x03EC},
    {0x349460, 10, 0x03F0, 0x03F0},
    {0x349460, 11, 0x03E8, 0x03E8},
    {0x349460, 12, 0x03E4, 0x03E4},
    {0x349460, 13, 0x03F4, 0x03F4},
    {0x349460, 14, 0x0400, 0x0400},
    {0x349460, 15, 0x0404, 0x0404},
    {0x349460, 16, 0x03FC, 0x03FC},
    {0x349460, 17, 0x03F8, 0x03F8},
    {0x349460, 18, 0x041C, 0x0414},
    {0x349460, 19, 0x0420, 0x0418},
    {0x349460, 20, 0x0424, 0x041C},
    {0x349460, 21, 0x042C, -1},
    {0x349460, 22, 0x0554, 0x0514},
    {0x349460, 23, 0x0558, 0x0518},
    {0x349460, 24, 0x055C, 0x051C},
    {0x349460, 25, 0x0560, 0x0520},
    {0x349460, 26, 0x0574, 0x0534},
    {0x349460, 27, 0x0594, 0x0554},
    {0x349460, 28, 0x05B4, 0x0574},
    {0x349460, 29, 0x05D4, 0x0594},
    {0x349460, 30, 0x05F4, 0x05B4},
    {0x349460, 31, 0x0614, 0x05D4},
    {0x349460, 32, 0x0634, 0x05F4},
    {0x349460, 33, 0x0654, 0x0614},
    {0x349460, 34, 0x0674, 0x0634},
    {0x349460, 35, 0x0678, 0x0638},
    {0x349460, 36, 0x067C, 0x063C},
    {0x349460, 37, 0x0A10, 0x09D0},
    {0x349460, 38, 0x09F0, 0x09B0},
    {0x349460, 39, 0x09F4, 0x09B4},
    {0x349460, 40, 0x0A04, 0x09C4},
    {0x349460, 41, 0x0F6C, 0x0F0C},
    {0x349460, 42, 0x0F70, 0x0F10},
    // (s3-player round 21) Penelope's table 0x3468A0 (her loader 0x1EFF30): the Guru's entries at the same Sly 3 offsets
    // (the same oids) with his Sly 2 offsets; her own (+0x15E0, the state 3/4 records +0x15F4.., +0x16F4 / +0x16F8) at FN3_TAG | ib3
    {0x3468A0, 0, 0x1494, -1},
    {0x3468A0, 1, 0x14D4, -1},
    {0x3468A0, 2, 0x1544, -1},
    {0x3468A0, 3, 0x1584, -1},
    {0x3468A0, 4, 0x1134, 0x1028},
    {0x3468A0, 5, 0x0390, 0x0380},
    {0x3468A0, 6, 0x0394, 0x0384},
    {0x3468A0, 7, 0x03E0, 0x03E0},
    {0x3468A0, 8, 0x03EC, 0x03EC},
    {0x3468A0, 9, 0x03F0, 0x03F0},
    {0x3468A0, 10, 0x03E8, 0x03E8},
    {0x3468A0, 11, 0x03E4, 0x03E4},
    {0x3468A0, 12, 0x03F4, 0x03F4},
    {0x3468A0, 13, 0x0400, 0x0400},
    {0x3468A0, 14, 0x0404, 0x0404},
    {0x3468A0, 15, 0x03FC, 0x03FC},
    {0x3468A0, 16, 0x03F8, 0x03F8},
    {0x3468A0, 17, 0x041C, 0x0414},
    {0x3468A0, 18, 0x0420, 0x0418},
    {0x3468A0, 19, 0x0424, 0x041C},
    {0x3468A0, 20, 0x042C, -1},
    {0x3468A0, 21, 0x0554, 0x0514},
    {0x3468A0, 22, 0x0558, 0x0518},
    {0x3468A0, 23, 0x055C, 0x051C},
    {0x3468A0, 24, 0x0560, 0x0520},
    {0x3468A0, 25, 0x0574, 0x0534},
    {0x3468A0, 26, 0x0594, 0x0554},
    {0x3468A0, 27, 0x05B4, 0x0574},
    {0x3468A0, 28, 0x05D4, 0x0594},
    {0x3468A0, 29, 0x05F4, 0x05B4},
    {0x3468A0, 30, 0x0614, 0x05D4},
    {0x3468A0, 31, 0x0634, 0x05F4},
    {0x3468A0, 32, 0x0654, 0x0614},
    {0x3468A0, 33, 0x0674, 0x0634},
    {0x3468A0, 34, 0x0678, 0x0638},
    {0x3468A0, 35, 0x067C, 0x063C},
    {0x3468A0, 36, 0x0A10, 0x09D0},
    {0x3468A0, 37, 0x09F0, 0x09B0},
    {0x3468A0, 38, 0x09F4, 0x09B4},
    {0x3468A0, 39, 0x0A04, 0x09C4},
    {0x3468A0, 40, 0x15E0, -1},
    {0x3468A0, 41, 0x15F4, -1},
    {0x3468A0, 42, 0x1614, -1},
    {0x3468A0, 43, 0x1634, -1},
    {0x3468A0, 44, 0x1654, -1},
    {0x3468A0, 45, 0x1674, -1},
    {0x3468A0, 46, 0x1694, -1},
    {0x3468A0, 47, 0x16B4, -1},
    {0x3468A0, 48, 0x16D4, -1},
    {0x3468A0, 49, 0x0F6C, 0x0F0C},
    {0x3468A0, 50, 0x0F70, 0x0F10},
    {0x3468A0, 51, 0x16F4, -1},
    {0x3468A0, 52, 0x16F8, -1},
    // (AUDIT4 PLAYER-01) the Panda King's table 0x346650 (his loader 0x1E9438, 49 entries): the Guru's entries at the same
    // Sly 3 offsets (the same oids) with his Sly 2 offsets; his own (the third gait +0x15F4 / +0x1634, the fireworks' clips
    // +0x1690.., the marker +0x16F4) at FN3_TAG | ib3
    {0x346650, 0, 0x1494, -1},
    {0x346650, 1, 0x14D4, -1},
    {0x346650, 2, 0x1544, -1},
    {0x346650, 3, 0x1584, -1},
    {0x346650, 4, 0x15F4, -1},
    {0x346650, 5, 0x1634, -1},
    {0x346650, 6, 0x1134, 0x1028},
    {0x346650, 7, 0x0390, 0x0380},
    {0x346650, 8, 0x0394, 0x0384},
    {0x346650, 9, 0x03E0, 0x03E0},
    {0x346650, 10, 0x03EC, 0x03EC},
    {0x346650, 11, 0x03F0, 0x03F0},
    {0x346650, 12, 0x03E8, 0x03E8},
    {0x346650, 13, 0x03E4, 0x03E4},
    {0x346650, 14, 0x03F4, 0x03F4},
    {0x346650, 15, 0x0400, 0x0400},
    {0x346650, 16, 0x0404, 0x0404},
    {0x346650, 17, 0x03FC, 0x03FC},
    {0x346650, 18, 0x03F8, 0x03F8},
    {0x346650, 19, 0x041C, 0x0414},
    {0x346650, 20, 0x0420, 0x0418},
    {0x346650, 21, 0x0424, 0x041C},
    {0x346650, 22, 0x042C, -1},
    {0x346650, 23, 0x0554, 0x0514},
    {0x346650, 24, 0x0558, 0x0518},
    {0x346650, 25, 0x055C, 0x051C},
    {0x346650, 26, 0x0560, 0x0520},
    {0x346650, 27, 0x0574, 0x0534},
    {0x346650, 28, 0x0594, 0x0554},
    {0x346650, 29, 0x05B4, 0x0574},
    {0x346650, 30, 0x05D4, 0x0594},
    {0x346650, 31, 0x05F4, 0x05B4},
    {0x346650, 32, 0x0614, 0x05D4},
    {0x346650, 33, 0x0634, 0x05F4},
    {0x346650, 34, 0x0654, 0x0614},
    {0x346650, 35, 0x0674, 0x0634},
    {0x346650, 36, 0x0678, 0x0638},
    {0x346650, 37, 0x067C, 0x063C},
    {0x346650, 38, 0x0A10, 0x09D0},
    {0x346650, 39, 0x09F0, 0x09B0},
    {0x346650, 40, 0x09F4, 0x09B4},
    {0x346650, 41, 0x0A04, 0x09C4},
    {0x346650, 42, 0x0F6C, 0x0F0C},
    {0x346650, 43, 0x0F70, 0x0F10},
    {0x346650, 44, 0x1690, -1},
    {0x346650, 45, 0x1694, -1},
    {0x346650, 46, 0x1698, -1},
    {0x346650, 47, 0x169C, -1},
    {0x346650, 48, 0x16F4, -1},
};
// the Sly 2 offset of entry i of a listed table (-1: none; -2: the table is not listed)
int Ib2OfPart(uint32_t vaTable, int i)
{
    bool fListed = false;
    for (const PARTROW& r : c_apartrow)
        if (r.va3 == vaTable)
        {
            fListed = true;
            if (r.i == i) return r.ib2;
        }
    return fListed ? -1 : -2;
}
}  // namespace

static bool s_fTag3Unlisted = false;   // (s3-gadgets: BindLoPartsTable3)
static bool s_fPartsFromTemplate = false;   // (SetBindPartsFromTemplate3)
void BindLoParts(ALO* palo, int c, uint32_t vaTable)
{
    for (int i = 0; i < c; ++i)
    {
        const uint32_t grf = g_disc.U32Elf(vaTable + 12u * i);
        const OID id = static_cast<OID>(g_disc.U32Elf(vaTable + 12u * i + 4));
        const uint32_t ib3 = g_disc.U32Elf(vaTable + 12u * i + 8);
        const int ib2 = Ib2OfPart(vaTable, i);
        // the offsets this entry is stored at
        uint32_t aib[2] = {ib3, 0};
        int cib = 1;
        if (ib2 != -2)
        {
            aib[0] = FN3_TAG | ib3;
            if (ib2 >= 0) aib[cib++] = uint32_t(ib2);
        }
        else if (s_fTag3Unlisted) aib[0] = FN3_TAG | ib3;
        for (int k = 0; k < cib; ++k)
        {
        const uint32_t ib = aib[k];
        const bool fFirst = k == 0;
        // orig: 0x1A6540..0x1A657C: transform tags are searched from the last record backward.
        if (grf & 0x10)
        {
            for (auto it = palo->axf.rbegin(); it != palo->axf.rend(); ++it)
                if ((*it)->tag == id)
                {
                    auto part = std::find_if(palo->apartxf.begin(), palo->apartxf.end(),
                                             [ib](const auto& p) { return p.first == ib; });
                    if (part != palo->apartxf.end()) part->second = it->get();
                    else palo->apartxf.emplace_back(ib, it->get());
                    break;
                }
            continue;
        }
        // 0x20: a geometry entry by its tag (0x1F6030); with 0x200 it is turned off (0x1F2AD0: e.g. the players' body
        // entries, so that only their custom (probe) entry collides); 0x40 (the local entries):
        // TODO(world)
        if (fFirst && (grf & 0x20) && (grf & 0x200))
        {
            for (SOE& e : palo->asoe)
                if (e.tag == static_cast<int>(id))
                {
                    SetSoeOff(palo, &e);
                    break;
                }
        }
        if (grf & 0x70) continue;
        LO* plo = nullptr;
        if (grf & 1) plo = PloFindSwObjectByOid(g_psw, id);
        else
        {
            std::function<LO*(LO*)> find = [&](LO* p) -> LO* {
                for (LO* pc : p->aploOwned)
                {
                    if (pc->oid == id) return pc;
                    if (LO* q = find(pc)) return q;
                }
                return nullptr;
            };
            plo = find(palo);
            // (PC, SetBindPartsFromTemplate3: a copy made while the world runs lacks the template's children that had left the
            // world (its ASEGs / SMs, PloCloneLo skips removed ones): those parts are the template's, shared (an ASEG / SM
            // plays on the object it is applied to))
            if (!plo && s_fPartsFromTemplate && palo->ploCloneOf)
            {
                plo = find(palo->ploCloneOf);
                if (plo && !plo->fRemoved) plo = nullptr;   // (the template's own live objects stay its own)
            }
        }
        if (s_fPartsFromTemplate && std::getenv("SLY3_COPYPARTDEBUG"))
            std::printf("copypart: grf 0x%X id %d ib 0x%X -> %p (owned %zu, template %p)\n", grf, int(id), ib, static_cast<void*>(plo), palo->aploOwned.size(), static_cast<void*>(palo->ploCloneOf));
        if (!plo) continue;
        if (fFirst && (grf & 0x200) && !(s_fPartsFromTemplate && plo->fRemoved)) RemoveLo(g_psw, plo);  // vt slot 9 (TODO: the classes' overrides)
        // (the entry stores the object at the actor's offset ib: a later entry for the same offset overwrites it, e.g.
        // Murray's damage reaction 0 +0xE90: 422 then 649, the original keeps 649)
        auto itPart = std::find_if(palo->apart.begin(), palo->apart.end(), [ib](const auto& e) { return e.first == ib; });
        if (itPart != palo->apart.end() && std::getenv("SLY2N_PARTFIRST")) palo->apart.emplace_back(ib, plo); else if (itPart != palo->apart.end()) itPart->second = plo;
        else palo->apart.emplace_back(ib, plo);
        if (static const char* s_sz = std::getenv("SLY2N_PARTPRINT"); s_sz && std::atoi(s_sz) == palo->oid)  // (debug: an object's parts)
            std::printf("part: %d +0x%X -> %d (cid 0x%X) grf 0x%X\n", palo->oid, ib, plo->oid, plo->Cid(), grf);
        }
    }
}

// Loaders that are their base's plus non-reading setup.
#define LOADER_WRAP(addr, base)                                     \
    void Load_##addr(LO* plo, CBinaryInputStream* pbis)             \
    {                                                               \
        LOADFN(0x##addr);                                           \
        base(plo, pbis);                                            \
    }
// Bentley (0x134770), Sly (0x1885B8), Murray (0x1B4888): the PO, then their parts (0x1A64E8)
void Load_134770(LO* plo, CBinaryInputStream* pbis) { LOADFN(0x134770); LoadPoFromBrx(plo, pbis); BindLoParts(static_cast<ALO*>(plo), 0x76, S3VA(0x2BC390)); }
void Load_1885B8(LO* plo, CBinaryInputStream* pbis) { LOADFN(0x1885B8); LoadPoFromBrx(plo, pbis); BindLoParts(static_cast<ALO*>(plo), 0xAD, S3VA(0x2BE990)); }
void Load_1B4888(LO* plo, CBinaryInputStream* pbis) { LOADFN(0x1B4888); LoadPoFromBrx(plo, pbis); BindLoParts(static_cast<ALO*>(plo), 0x89, S3VA(0x2C0270)); }
LOADER_WRAP(1553F0, LoadPoFromBrx)
LOADER_WRAP(13BE58, LoadAloFromBrx)
LOADER_WRAP(148C08, LoadAloFromBrx)
LOADER_WRAP(1B0CA8, LoadAloFromBrx)
void Load_1B1E00(LO* plo, CBinaryInputStream* pbis) { LOADFN(0x1B1E00); LoadAloFromBrx(plo, pbis); BindLoParts(static_cast<ALO*>(plo), 1, S3VA(0x2C0258)); }
// Breakables (cid 0x62, 0x1BABA0): the init's contact bytes, the ALO, the first event current (breakable.cpp)
void Load_1BABA0(LO* plo, CBinaryInputStream* pbis)
{
    LOADFN(0x1BABA0);
    InitBreakableBytes(static_cast<ALO*>(plo));
    LoadAloFromBrx(plo, pbis);
    PostLoadBreakable(plo);
}
LOADER_WRAP(223FE0, LoadAloFromBrx)
#undef LOADER_WRAP

// orig 0x001C4EF8 (cid 0x5A family): the ALO, then its 0x12 child (0x1F7B98, +0xF0 = 1), TODO(M3): 0x2303A0 on
// +0x58 / +0x5C, 0x1A64E8
void Load_1C4EF8(LO* plo, CBinaryInputStream* pbis)
{
    LOADFN(0x1C4EF8);
    LoadAloFromBrx(plo, pbis);
    PloEnsureChild391(static_cast<ALO*>(plo));
    BindLoParts(static_cast<ALO*>(plo), 1, S3VA(0x2C0D40));
}
void Load_1C76D0(LO* plo, CBinaryInputStream* pbis)
{
    LOADFN(0x1C76D0);
    Load_1C4EF8(plo, pbis);
}

template <class T> LO* PloNewT() { return new T(); }
}

// (pe.cpp) the LOX's loader and the emitters' mesh loader for the particle-effect loader
void LoadLoxFromBrxPub(LO* plo, CBinaryInputStream* pbis) { LoadLoxFromBrx(plo, pbis); }
void LoadEmitmeshFromBrxPub(LOXEMIT::EMITMESH* pem, CBinaryInputStream* pbis) { LoadEmitmeshFromBrx(pem, pbis); }

// orig 0x001F7B98: the object's child of class 0x12 with oid 391 (0x187), made when it has none
// (orig3 0x241268, sbs.py: Sly 3's class 0x11 with oid 422 (0x1A6); Sly 2's class 0x12 PNT has no Sly 3 twin, so
// S3CID(0x12) was -1 and PloNew threw: every guard / Carmelita with a sub-object option failed to load (v_interpol's
// police 36093, v_ext's 19900, Carmelita 28))
LO* PloEnsureChild391(ALO* palo)
{
    constexpr CID cid3Point = 0x11;
    constexpr OID oidPoint = 0x1A6;
    for (LO* pc : palo->aploChild)
        if (pc->oid == oidPoint) return pc;
    auto* point = static_cast<LOX*>(PloNew(cid3Point, g_psw, palo, oidPoint, -1));
    // orig: 0x231100 (LOX InitLo) inherits its parent's object transform;
    // 0x21D278 supplies the point defaults before the caller's field options.
    point->pxf = PxfObj(palo);
    point->SetField(0, 0xE8, 0x17E);
    float radius = 25.0f;
    uint32_t bits;
    std::memcpy(&bits, &radius, sizeof(bits));
    point->SetField(0, 0xEC, bits);
    point->SetField(0, 0xF4, 0xFFFFFFFFu);
    return point;
}

// orig 0x001C9B08: an instance of a shared group (classes derived from PROXY, cid 6): either a new object of
// the class (the instance's own) or the group's objects cloned for it, with the instance's options and objects.
// orig3 0x1FA778 (Sly 2 0x1C9B08): Sly 2's reads; the binds' kinds for the proxy itself / the instance's first object
// are 7 / 8 (Sly 2: 5 / 6)
void LoadProxyFromBrx(SW* psw, ALO* paloParent, CID cid, OID oid, int iframe, CBinaryInputStream* pbis, LOSINK* psink)
{
    LOADFN(0x1FA778);
    (void)iframe;
    const int32_t idGroup = pbis->S32Read();
    const int mode = pbis->S8Read();
    XF* pxf = PxfFromRef(pbis->S16Read(), paloParent, nullptr);
    const std::size_t ibMatEdit = pbis->m_ib;   // (PC: the map editor, editrec.h)
    if (g_peditrec) g_peditrec->ibProxyMatrix = ibMatEdit;
    const glm::mat4 mat = pbis->ReadMatrix4();
    const uint32_t grfLoad = pbis->U32Read();
    int iwe = -1;
    for (int i = 0; i < static_cast<int>(psw->awe.size()); ++i)
        if (psw->awe[i].x10 == idGroup) { iwe = i; break; }
    // orig 0x1CB770 searches the groups' +0x10 id
    // (orig3 0x1FA778: any mode > 0 makes the proxy object (Sly 2: mode 1 only; Sly 3's mode 2, e.g. the spawners'
    // guard proxies of v_ext, keeps the mode at the new proxy's +0xD4); -1 follows the group's streaming flag)
    const bool fNew = mode > 0 || (mode == -1 && iwe >= 0 && psw->awe[iwe].x60 != 0);
    if (std::getenv("SLY3_PROXYMODE"))
    {
        const glm::vec3 q((pxf ? pxf->matWorld * mat : mat)[3]);
        std::fprintf(stderr, "proxy %d: group id %d (we %d x60 %d) mode %d -> %s at %.0f %.0f %.0f\n", oid, idGroup, iwe, iwe >= 0 ? int(psw->awe[iwe].x60) : -1, mode,
                     fNew ? "streaming" : "placed", q.x, q.y, q.z);
    }
    if (fNew)
    {
        LO* plo = PloNew(cid, psw, paloParent, oid, -1);
        LOX* plox = static_cast<LOX*>(plo);
        if (g_peditrec) g_peditrec->afield.push_back({plo, EDITFK_LoxMatrix, 0, -1, -1, ibMatEdit});
        plox->pxf = pxf;
        plox->mat = mat;
        plox->grfLoad = grfLoad;
        // (orig3: +0xD4 = the mode (1 for a -1 of a streaming group): 1 streams (0x1FB528 / 0x1FB580 attach /
        // cancel at the register), 2 is attached by others (the spawners). Sly 2's +0xE4 (option 1178, the copied
        // code's field) is the opposite flag: 0 streams)
        plo->SetField(0, 0xE4, (mode > 0 ? mode : 1) == 1 ? 0u : 1u);
        SetLoMask(psw, plox, grfLoad);  // orig 0x1A6D28
        // a streaming proxy (activate.cpp AttachProxy): its group's instances are attached while it is active;
        // its radius is the group's last object's
        PROXYSTREAM& ps = psw->mpproxy[plo];
        ps.iwe = iwe;
        if (iwe >= 0)
        {
            const WE& we = psw->awe[iwe];
            const std::size_t c = static_cast<std::size_t>(we.cloLoaded) * static_cast<std::size_t>(we.cinst);
            if (we.cloLoaded > 0 && c > 0 && c <= we.aplo.size()) plo->sRadius = we.aplo[c - 1]->sRadius;
        }
        const int cbind = pbis->U8Read();
        for (int i = 0; i < cbind; ++i)
        {
            const int32_t kind = pbis->S32Read();
            const int type = pbis->S16Read();
            const int iframeBind = pbis->S16Read();
            const auto pframe = iframeBind != -1 ? PframeFromIsplice(iframeBind, psw) : nullptr;  // orig: 0x001FFA40 (bind +0x08)
            if (std::getenv("SLY2N_BINDPRINT"))
                std::printf("bind %d kind %d type 0x%X frame %d (block %d)\n", plo->oid, kind, type, iframeBind, IspliceBlockCur(psw));
            if (kind == sly3::PROXYBIND_OWN)   // (Sly 2: 5)
            {
                plo->pframe = pframe;  // orig: 0x001C9B08 / 0x00256EE0: assign even a null frame before options
                const int cb = pbis->U16Read();
                if (FIsLoDerivedFrom(plo, type)) LoadOptionsFromBrx(plo->aopt, plo, pbis);
                else pbis->Skip(cb);
            }
            else
            {
                // the options for the instance's object of oid kind (6: the instance's first), applied at the attach
                const int cb = pbis->U16Read();
                PROXYBIND bind;
                bind.kind = kind;
                bind.type = type;
                bind.pframe = pframe;
                bind.ab.resize(static_cast<std::size_t>(cb));
                pbis->Read(static_cast<std::size_t>(cb), bind.ab.data());
                ps.abind.push_back(std::move(bind));
            }
        }
        const int32_t cbRest = pbis->S32Read();
        pbis->S16Read();
        pbis->Skip(static_cast<std::size_t>(cbRest - 2));
        if (psink) psink->Append(plo);
        return;
    }
    // orig 0x1CA370: the group's next unused instance (its objects were loaded, or cloned, by the world loader):
    // its objects get the instance's key (slot 25), the parent (slot 10) and the matrix (slot 37)
    std::vector<LO*> aploFirst;
    if (iwe >= 0)
    {
        WE& we = psw->awe[iwe];
        const std::size_t ib = static_cast<std::size_t>(we.cUsed) * we.cloLoaded;
        if (ib + we.cloLoaded > we.aplo.size())
            throw std::runtime_error("proxy: group " + we.StrName() + " has no instance left");
        for (int j = 0; j < we.cloLoaded; ++j)
        {
            LO* plo = we.aplo[ib + j];
            AddLo(psw, plo);  // vt slot 8 (TODO(M3): slot 25, the key)
            if (plo->paloParent != paloParent) SetLoParentActivation(psw, plo, paloParent);  // vt slot 10
            SetLoChannel(plo, pxf);  // slot 10 (a, b): parent and channel
            // orig: 0x001CA370 calls slot 37 for each instance. Placed guards retain that matrix in record 0
            // (Recon's rats123856..123859); skipping every STEP left them at the world origin.
            // The existing player load-order approximation remains: their later body load replaces the records
            // in the original, leaving the root identity before checkpoint placement. Their matrix
            // is kept: with no checkpoint for the point (worlds 20 / 26 by `--world`) the reference leaves them at
            // their instances' places ((-15342, 470) / (-25208, -5526)): the transition applies it then.
            if (!FIsLoDerivedFrom(plo, S3CID(0x34))) SetLoMatrix(plo, mat);
            else psw->mpmatPlayerInstance[plo] = mat;
            if (g_peditrec && ibMatEdit)
                g_peditrec->placementRoots.push_back({plo, ibMatEdit});
            aploFirst.push_back(plo);
            if (LO* ploOwner = PloLoading()) ploOwner->aploOwned.push_back(plo);  // in the loading object's namespace
        }
        ++we.cUsed;
        if (!aploFirst.empty())
        {
            const OID oidOld = aploFirst[0]->oidInstance;
            aploFirst[0]->oidInstance = oid;
            NoteOidInstanceChanged(psw, aploFirst[0], oidOld);
        }
        if (std::getenv("SLY2N_PROXYLOAD"))
            for (LO* p : aploFirst)
                std::printf("proxy %d: instance object %d (cid 0x%X) mask 0x%X, the record's 0x%X; mat t (%.1f %.1f %.1f) x (%.3f %.3f %.3f) pxf %p parent %d\n",
                            oid, p->oid, p->Cid(), p->bMask, grfLoad, mat[3][0], mat[3][1], mat[3][2], mat[0][0], mat[0][1], mat[0][2], (void*)pxf,
                            paloParent ? paloParent->oid : -1);
        // (the gang's (cid 0x34..0x37) mask comes from its body read after: its own uMeta, as the reference's gang's
        // 0xFF; the guards' (0x38..) is the record's, as the reference's: the intro's 8438 0x10, 12712 0xFF, the
        // seven 11539s 0x60 / 0x30 / 0x30 / 0x60 / 0xE0 / 0xC0 / 0xC0)
        // PAL 0x1FAF1C and 0x1FB110 skip the proxy mask for objects with their own channels
        // (option 32, bit 54 at +0x28). The Kaine elevator crosses from the shaft to the exterior.
        for (LO* p : aploFirst)
            if (!p->fMaskOwn && !FIsLoDerivedFrom(p, S3CID(0x34))) SetLoMask(psw, p, grfLoad);
    }
    const int c = pbis->U8Read();
    for (int i = 0; i < c; ++i)
    {
        const int32_t kind = pbis->S32Read();
        const int type = pbis->S16Read();
        LO* ploFound = nullptr;
        if (kind == sly3::PROXYBIND_OWN || kind == sly3::PROXYBIND_FIRST)   // (Sly 2: 5 / 6)
        {
            if (!aploFirst.empty()) ploFound = aploFirst[0];
        }
        else
        {
            // (orig: 0x15E678 kind 5 in the instance's namespace: the instance's objects and their descendants)
            auto find = [&](auto&& self, LO* p) -> LO* {
                if (p->oid == kind || p->oidInstance == kind) return p;
                for (LO* pc : p->aploOwned)
                    if (LO* q = self(self, pc)) return q;
                return nullptr;
            };
            for (LO* p : aploFirst)
                if ((ploFound = find(find, p))) break;
        }
        if (ploFound && !FIsLoDerivedFrom(ploFound, type)) ploFound = nullptr;
        const int iframeBind = pbis->S16Read();
        if (std::getenv("SLY2N_BINDPRINT"))
            std::printf("proxy %d bind kind %d type 0x%X frame %d -> %d (cid 0x%X)\n", oid, kind, type, iframeBind,
                        ploFound ? ploFound->oid : -1, ploFound ? ploFound->Cid() : 0);
        if (ploFound && iframeBind != -1)
        {
            // orig: 0x001C9B08 / 0x001FFA40, 0x00127B40, 0x00256EE0: the bind frame inherits the old
            // object's frame, then replaces it before LoadOptionsFromBrx.
            auto pframe = PframeFromIsplice(iframeBind, psw);
            if (pframe && ploFound->pframe) pframe->AddParent(ploFound->pframe.get());
            ploFound->pframe = std::move(pframe);
        }
        const int cb = pbis->U16Read();
        if (ploFound) LoadOptionsFromBrx(ploFound->aopt, ploFound, pbis);
        else pbis->Skip(cb);
    }
    std::vector<LO*> aploSecond;
    pbis->S32Read();
    PushXfBase(pxf);
    LOSINK sink;
    sink.papo = &aploSecond;
    LoadSwObjsFromBrx(psw, paloParent, pbis, &sink);
    PopXfBase();
    // Nested records may have reported their own proxy matrix to the editor.
    // Return this placement's offset to the caller, even after nested loads.
    if (g_peditrec) g_peditrec->ibProxyMatrix = ibMatEdit;
    // the instance's objects and the record's own objects loaded after it (e.g. a bounce pad's landing locator 16758)
    // share the instance's namespace node (orig +0x3C), which 0x15E3E8 checks for kind 4 lookups
    if (!aploFirst.empty())
    {
        for (LO* p : aploFirst) p->ploNs = aploFirst[0];
        for (LO* p : aploSecond) p->ploNs = aploFirst[0];
    }
    for (LO* p : aploSecond)
    {
        SetLoMatrix(p, mat);  // slot 37 (TODO(M3): slot 25 key)
        if (!p->fMaskOwn) SetLoMask(psw, p, grfLoad);
    }
    if (psink)
    {
        for (LO* p : aploFirst) psink->Append(p);
        for (LO* p : aploSecond) psink->Append(p);
    }
}

// The native loaders, by the Sly 3 class's vtable slot-14 function (orig3). Only loaders checked against the Sly 3
// asm are here (the old port's census: every object of the 39 worlds reads exactly its record's size with these reads);
// a class without one is made and its body skipped by its size (an ALO-derived one gets its ALO part read first:
// brx.cpp). The Sly 2 twin each one was ported from is in its comment.
void LoadPlayer3FromBrx(LO* plo, CBinaryInputStream* pbis);
void LoadJt3FromBrx(LO* plo, CBinaryInputStream* pbis);
void LoadBentley3FromBrx(LO* plo, CBinaryInputStream* pbis);
void LoadMurray3FromBrx(LO* plo, CBinaryInputStream* pbis);
void LoadGuru3FromBrx(LO* plo, CBinaryInputStream* pbis);
void LoadPenelope3FromBrx(LO* plo, CBinaryInputStream* pbis);
void LoadPandaKing3FromBrx(LO* plo, CBinaryInputStream* pbis);
void Load1D6C003FromBrx(LO* plo, CBinaryInputStream* pbis);
void RegisterPeLoaders(std::unordered_map<uint32_t, PFNLOAD>& m);   // pe.cpp
#include "game/loaders3.h"
void LoadScreenObj3FromBrx(LO* plo, CBinaryInputStream* pbis);   // sm.cpp
void RegisterLoaders(std::unordered_map<uint32_t, PFNLOAD>& m)
{
    m[0x1C7D98] = LoadLoFromBrx;              // LO (Sly 2 0x1A5C28)
    m[0x28FDE0] = LoadLoxFromBrx;             // LOX (0x231170)
    m[0x1C5300] = LoadLoxFromBrx;             // 0x04: LoadLoxFromBrx, ComputeLight
    m[0x131050] = LoadLoxFromBrx;             // 0x29 (0x12EB78)
    m[0x24D4F8] = LoadLox2035A8FromBrx;       // RECONTARGET 0x2B (0x2035A8; its defaults: photo.cpp Target). Before, its
                                              // body was skipped: the photo targets had no place, task or titles
    m[0x27E918] = LoadVolumeFromBrx;          // VOLUME 0x07 (0x227380)
    m[0x27F158] = LoadShapeFromBrx;           // SHAPE 0x13 (0x227BB8)
    m[0x15CCB0] = LoadShapeFromBrx;           // 0x15, 0x17
    m[0x27FB30] = LoadShapeKeysFromBrx;       // 0x18 (0x2282B0)
    m[0x27FA00] = LoadLoxName228140FromBrx;   // 0x27 (0x228140): the LOX + a skipped string
    m[0x27FFE0] = LoadLoxName228720FromBrx;   // 0x28 (0x228720)
    m[0x22D780] = LoadPathFromBrx;            // PATH 0x09..0x0C (0x1E5DF8)
    m[0x1E6238] = LoadPath1BC088FromBrx;      // 0x0D (0x1BC088)
    m[0x1ECC58] = LoadMeshZoneFromBrx;        // MESHZONE 0x10 (0x1C03C0)
    m[0x23C0B8] = LoadAloFromBrx;             // ALO (0x1F31E0; Sly 3's collision entries)
    m[0x1F3BC8] = LoadSoFromBrx;              // SO 0x31, 0x50, 0x56 (0x1C3DC8)
    m[0x213BE8] = LoadSoFromBrx;              // the ships 0x58 (orig3 0x213BE8: the SO's 0x1F3BC8 between the two record
                                              // allocations, then +0x1DC = 0 (0x215198), the ship3.cpp record's). Before, a
                                              // ship read its ALO part only and skipped the rest by size (MODES-15)
    m[0x24D920] = LoadPoFromBrx;              // PO 0x32, guards 0x3A / 0x3B / 0x43 (0x2039C0)
    m[0x152448] = LoadPlayer3FromBrx;         // the players' common part
    m[0x1AA250] = LoadJt3FromBrx;             // Sly 0x34 (0x1885B8)
    m[0x13D400] = LoadBentley3FromBrx;        // Bentley 0x36
    m[0x1DCB90] = LoadMurray3FromBrx;         // Murray 0x35 (0x1B4888)
    m[0x22C260] = LoadGuru3FromBrx;           // the Guru 0x37 (no Sly 2 twin)
    m[0x1EFF30] = LoadPenelope3FromBrx;       // Penelope 0x39 (no Sly 2 twin; s3-player round 21)
    m[0x1E9438] = LoadPandaKing3FromBrx;      // the Panda King 0x38 (no Sly 2 twin; AUDIT4 PLAYER-01)
    // BREAKABLE 0x6F (orig3 0x1E4CB8, Sly 2's 0x1BABA0: the ALO, then the first event current; its InitLo 0x1E4C68 sets
    // the contact bytes). With the plain ALO loader no breakable had a current event or accepted a hit.
    m[0x1E4CB8] = Load_1BABA0;
    // the pickups 0x67..0x6C (orig3 0x1F6668: the ALO, then BindLoParts(1, 0x346FC0): the SM 0x1A5 at +0x13C, their bob /
    // turn / landing animation; before, read as a plain ALO, no coin had its SM)
    // (the loot 0x6A's 0x1F8D58 runs 0x1F6668 between its definition table's allocations)
    m[0x1F6668] = m[0x1F8D58] = [](LO* plo, CBinaryInputStream* pbis) { LoadAloFromBrx(plo, pbis); BindLoParts(static_cast<ALO*>(plo), 1, 0x346FC0); };
    m[0x223918] = LoadLaserFromBrx;          // LASER 0x60 owns its physics attachment (0x2236E8)
    for (uint32_t a : {0x14D3F0u, 0x1DC6F8u, 0x276E80u, 0x281888u, 0x1D5AB8u})
        m[a] = LoadAloFromBrx;                // ALO loaders whose own setup does not read (TODO(sly3): their setup)
    m[0x1D6C00] = Load1D6C003FromBrx;         // 0x5A..0x5C (0x1B1E00)
    // orig3: 0x15E1D0 (CHASEGRAPH 0x90, Sly 2's 0x14A008): a 0x100-entry scratch (+0x58), the LO's options (0x1C7D98: the
    // entries by EOPID 1551's builder 0x10F090), then the array trimmed to its count (+0x54). Without it the graph was a
    // shell (no entries): Carmelita's chase job in v_ext (graph 2127) had nowhere to go after the scene
    m[0x15E1D0] = LoadLo14A008FromBrx;
    m[0x21A928] = LoadLo21A928FromBrx;        // the ship spawner 0x9A (AUDIT5 MODES5-01)
    m[0x198810] = LoadLo1731B8FromBrx;        // SPAWNER 0x8D (0x1731B8: its source records grew 0x1C -> 0x24; reads the LO only)
    // (the effects code) the world effects: ZONE 0x0E (0x220FD0), GROUPER 0x1D (0x15C1E8), EMITTER 0x1B, EXPLO 0x1F, PE 0x2D (pe.cpp)
    m[0x273CF8] = LoadZoneFromBrx;
    m[0x179EA8] = LoadGrouperFromBrx;
    m[0x2BCA18] = LoadEmitter3FromBrx;
    m[0x2BD488] = LoadExpl3FromBrx;
    RegisterPeLoaders(m);
    m[0x185EB8] = LoadMissionFromBrx;         // MISSION 0xA8 (0x1624A8: the same reads)
    m[0x187F08] = LoadTaskFromBrx;            // TASK 0xA9 (0x1635F8: the same reads)
    RegisterScriptLoaders3(m);                // SCPT, SM, ASEG, 0x8F, 0x96, 0x97, 0xAA (game/loaders3.cpp; after LO's)
    m[0x260810] = LoadScreenObj3FromBrx;      // the screen objects 0x9E..0xA7 (0x212298; screenobj.cpp)
}

// The native struct of each class: that of its nearest ancestor with one.
LO* PloNewCmdlist();  // ai.cpp (the command lists, cid 0x71)
PFNNEW PfnNewPe();    // pe.cpp (the effects code: class 0x2D)
LO* PloNewChasegraph();  // aichase.cpp (Carmelita's chase graphs, cid 0x7B)
PFNNEW PfnNewNativeForCid(CID cid)
{
    static const std::unordered_map<int, PFNNEW> s_map = {
        {S3CID(0x02), PloNewT<LO>},       {S3CID(0x03), PloNewT<LOX>},      {S3CID(0x05), PloNewT<LOXGEOM>}, {S3CID(0x0F), PloNewT<LOXGEOM>},
        {S3CID(0x0A), PloNewT<LOXPATH>},  {S3CID(0x16), PloNewT<LOXSHAPE>}, {S3CID(0x11), PloNewT<LOXMESH>}, {S3CID(0x08), PloNewT<LOXPTS>},
        {S3CID(0x1D), PloNewT<LOXEMIT>},  {S3CID(0x20), PloNewT<LOXEMIT>},  {S3CID(0x1F), PloNewT<LOXCHILD>}, {S3CID(0x30), PloNewT<ALO>},
        {S3CID(0x85), PloNewT<TASK>},     {S3CID(0x7A), PloNewT<LOLIST>},   {S3CID(0x84), PloNewT<JOB>},     {S3CID(0x2A), PloNewT<CHKPNT>},
        {0x2D, PfnNewPe()},               /* (the effects code: Sly 3's PE, pe.cpp) */
        {S3CID(0x71), PloNewCmdlist},     {S3CID(0x69), PloNewT<TRAIL>},    {S3CID(0x7B), PloNewChasegraph}, {S3CID(0x73), PloNewT<WR>},
        {0x89, PloNewT<WR89>},            /* (Sly 3's scripted-warp WR, wr.h) */
    };
    if (PFNNEW pfn = PfnNewScript3(cid)) return pfn;   // (game/loaders3.cpp)
    for (CID c = cid; c >= 0; c = g_acls[c].cidBase)
    {
        auto it = s_map.find(c);
        if (it != s_map.end()) return it->second;
        if (auto f = PfnNewAseg(c)) return f;
    }
    return nullptr;
}

// orig3 0x152448 (the players' common part): the PO, BindLoParts(1, 0x342DC0)
void LoadPlayer3FromBrx(LO* plo, CBinaryInputStream* pbis) { LOADFN(0x152448); LoadPoFromBrx(plo, pbis); BindLoParts(static_cast<ALO*>(plo), 1, 0x342DC0); }
// orig3 0x1AA250 (Sly; Sly 2 0x1885B8): 0x152448, then BindLoParts(0x6A, 0x345140)
void LoadJt3FromBrx(LO* plo, CBinaryInputStream* pbis) { LOADFN(0x1AA250); LoadPlayer3FromBrx(plo, pbis); BindLoParts(static_cast<ALO*>(plo), 0x6A, 0x345140); }
// orig3 0x13D400 (Bentley): 0x152448, BindLoParts(0x54, 0x342890)
void LoadBentley3FromBrx(LO* plo, CBinaryInputStream* pbis) { LOADFN(0x13D400); LoadPlayer3FromBrx(plo, pbis); BindLoParts(static_cast<ALO*>(plo), 0x54, 0x342890); }
// orig3 0x1DCB90 (Murray; Sly 2 0x1B4888): 0x152448, BindLoParts(0x7F, 0x345FD8) (then his two carry frames of
// records 0x24C..0x251: the copied post-load finds them)
void LoadMurray3FromBrx(LO* plo, CBinaryInputStream* pbis) { LOADFN(0x1DCB90); LoadPlayer3FromBrx(plo, pbis); BindLoParts(static_cast<ALO*>(plo), 0x7F, 0x345FD8); }
// orig3 0x22C260 (the Guru 0x37, Episode 2's o_ext / o_quarry; from the decomp): 0x152448, BindLoParts(43, 0x349460)
// (then +0x15EC = +0x1134 when unset: his fields, the player code's). Before: "ALO part only", the rest skipped by size.
void LoadGuru3FromBrx(LO* plo, CBinaryInputStream* pbis) { LOADFN(0x22C260); LoadPlayer3FromBrx(plo, pbis); BindLoParts(static_cast<ALO*>(plo), 43, 0x349460); }
// orig3 0x1EFF30 (Penelope 0x39, from the decomp): 0x152448, BindLoParts(0x35, 0x3468A0). Before: no loader (a shell), so no
// player fields, parts or states: her scripted walks (SCPT 0x30, c_intro) never moved her
void LoadPenelope3FromBrx(LO* plo, CBinaryInputStream* pbis) { LOADFN(0x1EFF30); LoadPlayer3FromBrx(plo, pbis); BindLoParts(static_cast<ALO*>(plo), 0x35, 0x3468A0); }
// orig3 0x1E9438 (the Panda King 0x38, from the decomp): 0x152448, BindLoParts(0x31, 0x346650). Before: no loader
void LoadPandaKing3FromBrx(LO* plo, CBinaryInputStream* pbis) { LOADFN(0x1E9438); LoadPlayer3FromBrx(plo, pbis); BindLoParts(static_cast<ALO*>(plo), 0x31, 0x346650); }
// orig3 0x1D6C00 (Sly 2 0x1B1E00): the ALO, BindLoParts(1, 0x345FB0)
void Load1D6C003FromBrx(LO* plo, CBinaryInputStream* pbis) { LOADFN(0x1D6C00); LoadAloFromBrx(plo, pbis); BindLoParts(static_cast<ALO*>(plo), 1, 0x345FB0); }

// orig 0x001A64E8 for the classes' post-loads (the actors' 0x1400B8 / 0x188608: sly.cpp)
void BindLoPartsTable(ALO* palo, int c, uint32_t vaTable) { BindLoParts(palo, c, vaTable); }
void SetBindPartsFromTemplate3(bool f) { s_fPartsFromTemplate = f; }
// (s3-gadgets) a Sly 3 table outside parts.inc bound under FN3_TAG | its Sly 3 offsets: on an actor whose native fields
// are Sly 2's, a bare Sly 3 offset can be another part's Sly 2 offset (Bentley's fishing parts +0x184C.. are his Sly 2
// ability entries)
void BindLoPartsTable3(ALO* palo, int c, uint32_t vaTable)
{
    s_fTag3Unlisted = true;
    BindLoParts(palo, c, vaTable);
    s_fTag3Unlisted = false;
}
