// See editor.h. The map editor's 3D view: the world loaded by the game's loader with the editor's recorder on
// (editrec.h: where every object and its matrix / options were read), drawn by the game's renderer (scene.h /
// render.h, as --view-world), ImGui panels in the launcher's colours. Edits patch the world parts' bytes in the
// project (editor/core/project.h); the live objects are moved at once, option and structural edits show after a
// reload. Desktop only (SLY2_EDITOR / SLY3_EDITOR); every other build compiles the stub at the end. Shared by the games:
// each game's editor.cpp includes this file (its headers, its editor_game.h); class ids are Sly 2's numbers (EDCID).
#include "editor.h"
#include "editor_game.h"

#include <cstdio>
#include <stdexcept>

#if CANE_EDITOR_3D

#include "editor_impl.h"
#if EDGAME_SLY3
#define SLY3_ATMOSPHERE_EDITOR
#include "mod_atmosphere.h"
#include "mod_atmosphere_io.h"
#undef SLY3_ATMOSPHERE_EDITOR
#endif
#if EDGAME_SLY3
#include "physworld.h"
#include "lightsw.h"
#include "editor_break_rule.h"
#include "editor_value_gesture.h"
#endif
#if EDGAME_SLY2
#include "splicenames.h"   // (the Scripts tab's scriptedit verb: the readable text kept)
#include "editor_scriptdiag.h"   // (scriptdiag / scriptfix)
#include "editor_names2.h"   // (the classes in words)
#endif
#include "editor_font.h"
#include "texmod.h"
#if defined(_WIN32) && EDGAME_SLY3
#include "editor_sdk_host.h"
#include "editor_sdk_hierarchy.inc"
#if EDFEAT_MISSIONS
#include "editor_sdk_missions.inc"
#endif
#include "renderer.h"
#endif

namespace edimpl
{
#if EDGAME_SLY3
namespace {
const char* EnvText(const char* nl, const char* en);
glm::vec3 WaterFlow(const ALO* water);
bool LoadEditorAtmosphere(const std::filesystem::path& dir, int record,
    slyforge::Atmosphere& active, slyforge::Atmosphere& saved, slyforge::Atmosphere& staged,
    bool& failed, bool startup);
bool CollectWaterAnchor(ALO* water, bool all, const std::vector<ALO*>& surfaces,
    const std::vector<ALO*>& placements, const SCENE& scene, glm::vec2 flow,
    slyforge::Atmosphere& env, std::string* message);
}
#endif

namespace
{
template<class Callback>
struct EditorCleanup
{
    Callback callback;
    ~EditorCleanup() { callback(); }
};
}

bool CEditor::FLocate(std::size_t ibWorld, std::size_t cb, std::string& rel, std::size_t& ibFile) const
{
    auto it = std::upper_bound(m_aseg.begin(), m_aseg.end(), ibWorld, [](std::size_t ib, const RAVELSEG& s) { return ib < s.ibWorld; });
    if (it == m_aseg.begin()) return false;
    --it;
    if (ibWorld + cb > it->ibWorld + it->cb) return false;
    rel = it->rel;
    ibFile = it->ibFile + (ibWorld - it->ibWorld);
    return true;
}

bool CEditor::FLoad(std::string& error)
{
    FK fk;
    int filter = 0;
    if (!FResolveWorld(std::to_string(m_eo.record), fk, filter, error)) return false;
    if (m_psw) m_apswOld.push_back(std::move(m_psw));
    m_psw = std::make_unique<SW>();
    m_psw->filter = filter;
    g_nFilterCur = m_eo.record;
    m_rec = EDITRECORDER();
    m_aseg.clear();
    std::size_t cbRead = 0, cbFile = 0;
    bool fOk;
    {
        const EditorCleanup restore{[prevRecorder = g_peditrec, prevSegments = g_paravelseg] {
            g_peditrec = prevRecorder;
            g_paravelseg = prevSegments;
        }};
        g_peditrec = &m_rec;
        g_paravelseg = &m_aseg;
        fOk = FLoadWorldFile(m_psw.get(), fk, "", &cbRead, &cbFile);
    }
    if (!fOk) { error = "the world did not load"; return false; }
    std::sort(m_aseg.begin(), m_aseg.end(), [](const RAVELSEG& a, const RAVELSEG& b) { return a.ibWorld < b.ibWorld; });
    m_scene = SCENE();
    m_apalo.clear();
    ForgetThumbnails();
    CBuildSceneFromSw(m_psw.get(), m_scene, &m_apalo);
    ResetWorldLights();
    UpdateWorldLightsFromSw(m_psw.get());
    if (FHaveWorldLights()) ApplyLighting(m_scene, WorldLights());
    else ApproximateBakeLighting(m_scene);
    IndexObjects();
    m_fWorldOptsRead = false;   // (the Lighting tab's fog read again from the new load's fields)
    m_fPhysReady = false;
#if EDGAME_SLY3
    m_waterSurfaces.clear();
    m_ownedWater.clear();
    for (const auto& up : m_psw->aploAll)
        if (up->Cid() == EDCID(0x59) && up->oid > 0 && !FUnplacedTemplate(up.get()))
        {
            ALO* water = static_cast<ALO*>(up.get());
            m_waterSurfaces.push_back(water);
            if (FOwnWater(water))
            {
                m_ownedWater.push_back(water);
                // Cache installed bytes while loading, not while dragging the first current.
                m_proj.partRef(m_mpobj.at(water).relRecord);
            }
        }
    m_palette.clear();
    m_detailPrevious = nullptr;
    m_loadedTransform.clear();
    m_outlineCache.reset();
    if (m_fLibraryRun)
        for (const auto& up : m_psw->aploAll)
        {
            PLACE pl;
            if (FPlace(up.get(), pl)) m_loadedTransform.try_emplace(pl.ibMat, MatPlace(pl));
        }
    m_prefabDrag = m_paletteDrag = m_iobjPalette = -1;
#endif
    m_apsoeLevel.clear();
#if defined(_WIN32) && EDGAME_SLY3
    ++m_sdkSceneEpoch;
#endif
    return true;
}

void CEditor::IndexObjects()
{
    m_mptype.clear();
    if (g_gl.window) ForgetAssets();   // (their scene entries are the old scene's)
    m_aiHiddenEntries.clear();   // (a new scene: nothing hidden in it yet)
    m_aiSceneHidden.clear();
    InvalidateVis();
    m_mpobj.clear();
    m_mpgroupRoots.clear();
    m_mpchildren.clear();
    for (std::size_t i = 0; i < m_rec.aobj.size(); ++i)
    {
        const EDITOBJREC& r = m_rec.aobj[i];
        if (!r.plo) continue;
        EDOBJ& o = m_mpobj[r.plo];
        if (o.iobjrec >= 0) continue;   // (the first record that made it)
        o.plo = r.plo;
        o.iobjrec = int(i);
        if (r.depth == 0) FLocate(r.ibRecord, r.cb + (r.ibBody - r.ibRecord), o.relRecord, o.ibRecordFile);
    }
    for (std::size_t i = 0; i < m_rec.afield.size(); ++i)
    {
        const EDITFIELD& f = m_rec.afield[i];
        EDOBJ& o = m_mpobj[f.plo];
        o.plo = f.plo;
        if (f.fk == EDITFK_Option) o.aiopt.push_back(int(i));
        else if (f.fk == EDITFK_Path) { if (o.ipath < 0) o.ipath = int(i); }
        else if (f.fk == EDITFK_TaskLinks) { if (o.ilinks < 0) o.ilinks = int(i); }
        else if (f.fk == EDITFK_OptionArray) o.aiarr.push_back(int(i));
        else if (f.fk == EDITFK_Globset) { if (o.iglobset < 0) o.iglobset = int(i); }
        else if (f.fk == EDITFK_Soes) { if (o.isoes < 0) o.isoes = int(i); }
        else if ((f.fk == EDITFK_XfMatrix && f.i == 0) || f.fk == EDITFK_LoxMatrix)
            if (o.imat < 0) o.imat = int(i);
    }
    m_mpoidProxy.clear();
    m_mpProxyApplied.clear();
    for (std::size_t i = 0; i < m_rec.aobj.size(); ++i)
    {
        const EDITOBJREC& r = m_rec.aobj[i];
        if (r.depth != 0 || !r.ibMatrix || !FCidDerivedFrom(r.cid, EDCID(6)) || m_mpoidProxy.count(r.oid)) continue;
        std::string rel;
        std::size_t ib = 0;
        std::vector<uint8_t> ab;
        if (!FLocate(r.ibMatrix, 48, rel, ib) || !m_proj.readPart(rel, ab) || ib + 48 > ab.size()) continue;
        m_mpoidProxy[r.oid] = int(i);
        m_mpProxyApplied[r.ibMatrix] = MatFromBytes(ab.data() + ib);
    }
    for (const auto& up : m_psw->aploAll)
    {
        LO* plo = up.get();
        if (plo->paloParent) m_mpchildren[plo->paloParent].push_back(plo);
        else m_mpgroupRoots[plo->igrp].push_back(plo);
    }
    FindLoadParents();
}

// A LOX without a transform parent whose live matrix is not its stored one was put under another object at the load
// (e.g. a GROUPER's effects: stored relative to the group, live in world space). Its parent: the placed object whose
// world matrix is live x stored^-1. The editor keeps the relation: edits store P^-1 x live, and the parent's moves
// carry it (as the game will at the next load).
void CEditor::FindLoadParents()
{
    m_mpLoadParent.clear();
    m_mpLoadKids.clear();
    std::vector<std::pair<LO*, glm::mat4>> akid;
    for (const auto& [plo, o] : m_mpobj)
    {
        if (o.imat < 0 || FIsLoDerivedFrom(const_cast<LO*>(plo), EDCID(0x30)) || !FIsLoDerivedFrom(const_cast<LO*>(plo), EDCID(3))) continue;
        if (static_cast<const LOX*>(plo)->pxf) continue;
        const LO* root = plo;
        while (root->paloParent) root = root->paloParent;
        if (root->oidInstance >= 0 && m_mpoidProxy.count(root->oidInstance)) continue;
        std::string rel;
        std::size_t ib = 0;
        const std::vector<uint8_t>* pab = nullptr;
        if (!FLocate(m_rec.afield[std::size_t(o.imat)].ib, 48, rel, ib) || !(pab = m_proj.partRef(rel)) || ib + 48 > pab->size()) continue;
        const glm::mat4 stored = MatFromBytes(pab->data() + ib), live = MatLocal(plo);
        float d = 0;
        for (int i = 0; i < 4; ++i) d = std::max(d, glm::length(live[i] - stored[i]));
        if (d < 0.01f || std::abs(glm::determinant(glm::mat3(stored))) < 1e-8f) continue;
        akid.emplace_back(const_cast<LO*>(plo), live * glm::inverse(stored));
    }
    if (akid.empty()) return;
    // the parent: an object stored in the world file whose world matrix is P (the nearest of the same group first)
    for (const auto& [pkid, P] : akid)
    {
        LO* pbest = nullptr;
        for (const auto& up : m_psw->aploAll)
        {
            LO* q = up.get();
            if (q == pkid || !FHasMatrix(q) || m_mpLoadParent.count(q)) continue;
            const glm::mat4 W = MatWorld(q);
            float d = 0;
            for (int i = 0; i < 4; ++i) d = std::max(d, glm::length(W[i] - P[i]));
            if (d < 0.05f && (!pbest || (q->igrp == pkid->igrp && pbest->igrp != pkid->igrp))) pbest = q;
        }
        LOADPARENT lp;
        lp.ploParent = pbest;
        lp.P = P;
        m_mpLoadParent[pkid] = lp;
        if (pbest) m_mpLoadKids[pbest].push_back(pkid);
    }
}

bool CEditor::FHasMatrix(const LO* plo) const
{
    if (!plo) return false;
    if (FIsLoDerivedFrom(plo, EDCID(0x30))) return !static_cast<const ALO*>(plo)->axf.empty();
    return FIsLoDerivedFrom(plo, EDCID(3));
}

glm::mat4 CEditor::MatLocal(const LO* plo) const
{
    if (FIsLoDerivedFrom(plo, EDCID(0x30)))
    {
        const ALO* palo = static_cast<const ALO*>(plo);
        return palo->axf.empty() ? glm::mat4(1.0f) : palo->axf[0]->mat;
    }
    if (FIsLoDerivedFrom(plo, EDCID(3))) return static_cast<const LOX*>(plo)->mat;
    return glm::mat4(1.0f);
}

glm::mat4 CEditor::MatWorld(const LO* plo) const
{
    if (FIsLoDerivedFrom(plo, EDCID(0x30))) return MatWorldOfAlo(static_cast<const ALO*>(plo));
    if (FIsLoDerivedFrom(plo, EDCID(3)))
    {
        const LOX* plox = static_cast<const LOX*>(plo);
        return (plox->pxf ? plox->pxf->matWorld : glm::mat4(1.0f)) * plox->mat;
    }
    return glm::mat4(1.0f);
}

void CEditor::SetLocal(LO* plo, const glm::mat4& m)
{
#if EDGAME_SLY3
    // Updating scene matrices also resets the render flags of preview actors.
    if (m_fLibraryRun) InvalidateVis();
#endif
    if (FIsLoDerivedFrom(plo, EDCID(0x30)))
    {
        ALO* palo = static_cast<ALO*>(plo);
        if (palo->axf.empty()) return;
        palo->axf[0]->mat = m;
        palo->axf[0]->matLoad = m;
        UpdateAloHierarchyWorlds(palo);
        UpdateSceneFromSw(m_scene, m_apalo);
    }
    else if (FIsLoDerivedFrom(plo, EDCID(3))) static_cast<LOX*>(plo)->mat = m;
    // the objects attached to it at the load follow (their stored matrices under its new world)
    if (const auto it = m_mpLoadKids.find(plo); it != m_mpLoadKids.end())
    {
        const glm::mat4 W = MatWorld(plo);
        for (LO* pk : it->second)
        {
            LOADPARENT& lp = m_mpLoadParent[pk];
            const glm::mat4 stored = glm::inverse(lp.P) * MatLocal(pk);
            lp.P = W;
            SetLocal(pk, W * stored);
        }
    }
}

void CEditor::SetWorld(LO* plo, const glm::mat4& w)
{
    const glm::mat4 parent = MatWorld(plo) * glm::inverse(MatLocal(plo));
    SetLocal(plo, glm::inverse(parent) * w);
}

// The object's local matrix into its part (12 floats: the 3 x 3, then the translation)
bool CEditor::FPlace(LO* plo, PLACE& pl) const
{
    pl = PLACE();
    if (!plo) return false;
    LO* root = plo;
    while (root->paloParent) root = root->paloParent;
    if (root->oidInstance >= 0)
        if (const auto it = m_mpoidProxy.find(root->oidInstance); it != m_mpoidProxy.end() && FHasMatrix(root))
        {
            pl.ploLive = root;
            pl.fProxy = true;
            pl.oidProxy = root->oidInstance;
            pl.iobjrec = it->second;
            pl.ibMat = m_rec.aobj[it->second].ibMatrix;
            return true;
        }
    const auto it = m_mpobj.find(plo);
    if (it == m_mpobj.end() || it->second.imat < 0) return false;
    pl.ploLive = plo;
    pl.ibMat = m_rec.afield[it->second.imat].ib;
    if (LO* ptop = PloTopLevel(plo)) pl.iobjrec = m_mpobj.at(ptop).iobjrec;
    return true;
}

glm::mat4 CEditor::MatPlace(const PLACE& pl) const
{
    if (!pl.fProxy) return MatLocal(pl.ploLive);
    const auto it = m_mpProxyApplied.find(pl.ibMat);
    return it == m_mpProxyApplied.end() ? glm::mat4(1.0f) : it->second;
}

void CEditor::SetPlace(const PLACE& pl, const glm::mat4& m)
{
    if (!pl.fProxy) { SetLocal(pl.ploLive, m); return; }
    // every root the proxy placed (an instance: its group's objects) by the change in the proxy's matrix
    const glm::mat4 d = m * glm::inverse(MatPlace(pl));
    for (const auto& up : m_psw->aploAll)
        if (!up->paloParent && up->oidInstance == pl.oidProxy && FHasMatrix(up.get())) SetWorld(up.get(), d * MatWorld(up.get()));
    m_mpProxyApplied[pl.ibMat] = m;
}

void CEditor::SetPlaceWorld(const PLACE& pl, const glm::mat4& w)
{
    if (!pl.fProxy) SetWorld(pl.ploLive, w);
    else SetPlace(pl, w * glm::inverse(MatWorld(pl.ploLive)) * MatPlace(pl));
}

bool CEditor::FRecordPlace(const PLACE& pl, const std::string& label)
{
    std::string rel;
    std::size_t ib = 0;
    if (!FLocate(pl.ibMat, 48, rel, ib)) { Status(T("this object's part is not a binary part")); return false; }
    float a[12];
    glm::mat4 mStore = MatPlace(pl);
    if (!pl.fProxy)
        if (const auto it = m_mpLoadParent.find(pl.ploLive); it != m_mpLoadParent.end()) mStore = glm::inverse(it->second.P) * mStore;
    if (!FBytesFromMat(mStore, a)) { Status(T("rejected: the transform has invalid numbers")); return false; }
    m_proj.begin(label);
    const bool fOk = m_proj.patch(rel, ib, a, sizeof(a));
    m_proj.end();
#if EDGAME_SLY3
    if (fOk && !label.empty() && g_gl.window && !pl.fProxy && pl.ploLive->Cid() == EDCID(0x04))
        RelightView();
#endif
    return fOk;
}

bool CEditor::FRecordLocal(LO* plo, const std::string& label)
{
    PLACE pl;
    if (FPlace(plo, pl)) return FRecordPlace(pl, label);
    Status(T("this object's transform is not stored in the world file (made at run time)"));
    return false;
}

#if EDGAME_SLY3
#include "editor_scene_arrange.inc"
#endif

void CEditor::ReapplyFromParts()
{
#if EDGAME_SLY3
    bool lightsChanged = false;
#endif
    std::map<std::string, std::vector<uint8_t>> mpPart;
    for (auto& [plo, o] : m_mpobj)
    {
        if (o.imat < 0) continue;
        // (an instance placed by a proxy: moved by the proxy's matrix below, not by its own record)
        const LO* root = plo;
        while (root->paloParent) root = root->paloParent;
        if (root->oidInstance >= 0 && m_mpoidProxy.count(root->oidInstance)) continue;
        std::string rel;
        std::size_t ib = 0;
        if (!FLocate(m_rec.afield[o.imat].ib, 48, rel, ib)) continue;
        auto itp = mpPart.find(rel);
        if (itp == mpPart.end()) { itp = mpPart.emplace(rel, std::vector<uint8_t>()).first; m_proj.readPart(rel, itp->second); }
        if (ib + 48 > itp->second.size()) continue;
        float a[12];
        std::memcpy(a, itp->second.data() + ib, 48);
        glm::mat4 m(1.0f);
        for (int i = 0; i < 3; ++i) m[i] = glm::vec4(a[3 * i], a[3 * i + 1], a[3 * i + 2], 0.0f);
        m[3] = glm::vec4(a[9], a[10], a[11], 1.0f);
        if (m_mpLoadParent.count(plo)) continue;   // (below, after their parents)
        if (m != MatLocal(plo))
        {
#if EDGAME_SLY3
            lightsChanged |= plo->Cid() == EDCID(0x04);
#endif
            SetLocal(const_cast<LO*>(plo), m);
        }
    }
    for (auto& [plo, lp] : m_mpLoadParent)
    {
        const auto ito = m_mpobj.find(plo);
        std::string rel;
        std::size_t ib = 0;
        const std::vector<uint8_t>* pab = nullptr;
        if (ito == m_mpobj.end() || !FLocate(m_rec.afield[std::size_t(ito->second.imat)].ib, 48, rel, ib) || !(pab = m_proj.partRef(rel)) || ib + 48 > pab->size()) continue;
        if (lp.ploParent) lp.P = MatWorld(lp.ploParent);
        const glm::mat4 m = lp.P * MatFromBytes(pab->data() + ib);
        if (m != MatLocal(plo)) SetLocal(const_cast<LO*>(plo), m);
    }
    for (const auto& [oid, iobj] : m_mpoidProxy)
    {
        PLACE pl;
        pl.fProxy = true;
        pl.oidProxy = oid;
        pl.ibMat = m_rec.aobj[iobj].ibMatrix;
        std::string rel;
        std::size_t ib = 0;
        std::vector<uint8_t> ab;
        if (!FLocate(pl.ibMat, 48, rel, ib) || !m_proj.readPart(rel, ab) || ib + 48 > ab.size()) continue;
        const glm::mat4 m = MatFromBytes(ab.data() + ib);
        if (m != MatPlace(pl)) SetPlace(pl, m);
    }
#if EDGAME_SLY3
    if (lightsChanged && g_gl.window) RelightView();
#endif
}

LO* CEditor::PloTopLevel(LO* plo) const
{
    for (LO* p = plo; p; p = p->paloParent)
        if (const auto it = m_mpobj.find(p); it != m_mpobj.end() && !it->second.relRecord.empty()) return p;
    return nullptr;
}

void CEditor::Reload(int oidSelect)
{
    std::string error;
    const CAMERA cam = m_cam;
    const std::vector<uint64_t> akeySel = KeysOfSelection();
#if EDGAME_SLY3
    const bool allWater=AllWaterSelected();
    const ALO* anchor=m_atmosphere.water ? PwaterOwned(m_atmosphere.waterOid,m_atmosphere.waterGroup) : nullptr;
    const auto previousFlow=anchor ? WaterFlow(anchor) : glm::vec3(0.f);
    // A placed model's child (e.g. a view volume) has a reusable object ID.
    // Only its root carries the placement ID. Remember both across reloads
    // and clear selection when the placement was deleted or undone.
    const auto placementRoot=[](const LO* p) {
        while (p && p->paloParent) p=p->paloParent;
        return p;
    };
    const LO* root=placementRoot(m_plSel);
    if (!oidSelect && m_asel.size()==1 && root && root->oidInstance>=0)
        oidSelect=m_plSel->oid;
    // An OID may identify both a guard and its proxy. Preserve the exact
    // recorded occurrence when a property edit reloads the same object.
    const auto previous=m_mpobj.find(m_plSel);
    const int record=oidSelect && m_plSel && oidSelect==m_plSel->oid && previous!=m_mpobj.end()
        ? previous->second.iobjrec : -1;
    const int previousClass=m_plSel ? int(m_plSel->Cid()) : -1;
    // A second instance is a loader clone without its own source record.
    // The placement ID survives a reload even when its pool row changes.
    const int previousInstance=root && oidSelect==m_plSel->oid ? int(root->oidInstance) : -1;
    const int previousRoot=previousInstance>=0 ? int(root->oid) : -1;
    const int previousGroup=previousInstance>=0 ? m_plSel->igrp : -1;
    const int previousChannel=record>=0 ? m_plSel->ichannel : -1;
#endif
    m_asel.clear();
    if (!FLoad(error))
    {
        // (a structural edit the loader refuses: undone, and the world as before; a half-loaded world is not drawn)
        const ce::Step* ps = m_proj.undo();
        std::string error2;
        if (!FLoad(error2))
        {
            const std::string message = "the world cannot be reopened after rolling back the edit: " + error2;
            if (m_fLibraryRun) throw std::runtime_error(message);
            std::fprintf(stderr, "editor: %s\n", message.c_str());
            std::exit(1);
        }
        BuildSceneGpu(m_scene);
        m_cam = cam;
        m_plSel = nullptr;
        Status(std::string(T("the game's loader refused the edit")) + std::string(ps ? " (" + ps->label + ")" : "") + ", undone: " + error);
        return;
    }
    BuildSceneGpu(m_scene);
    m_cam = cam;
    m_plSel = nullptr;
    if (oidSelect)
    {
        for (const auto& up : m_psw->aploAll)
            if (up->oid == oidSelect && (!m_plSel || FHasMatrix(up.get()))) m_plSel = up.get();
#if EDGAME_SLY3
        if (previousInstance>=0)
        {
            m_plSel=nullptr;
            for (const auto& up : m_psw->aploAll)
                if (up->oid==oidSelect && up->igrp==previousGroup && int(up->Cid())==previousClass)
                {
                    const LO* owner=placementRoot(up.get());
                    if (owner->oidInstance!=previousInstance || owner->oid!=previousRoot) continue;
                    if (m_plSel) { m_plSel=nullptr; break; } // ambiguous child
                    m_plSel=up.get();
                }
        }
        else if (record>=0 && std::size_t(record)<m_rec.aobj.size())
            if (LO* same=m_rec.aobj[record].plo; same && same->oid==oidSelect &&
                int(same->Cid())==previousClass && same->oidInstance==previousInstance &&
                same->ichannel==previousChannel && m_mpobj.count(same))
                m_plSel=same;
#endif
        if (m_plSel) m_asel.push_back(m_plSel);
    }
    else
    {
        // (the selection as it was, by oid and instance, when its objects are still there)
        SelectKeys(akeySel);
    }
#if EDGAME_SLY3
    if (allWater && !m_waterSurfaces.empty() && (!m_plSel || m_plSel->Cid()==EDCID(0x59)))
        SelectAllWater(m_waterSurfaces.front());
    if (anchor) if (auto* restored=PwaterOwned(m_atmosphere.waterOid,m_atmosphere.waterGroup))
        if (previousFlow!=WaterFlow(restored)) SyncWaterCurrent();
#endif
}

void CEditor::Duplicate()
{
#if !EDFEAT_STRUCT
    Status("duplicate: not for " EDGAME_NAME " yet");
#else
    PLACE pl;
    const bool fPlace = FPlace(m_plSel, pl);
    int iobj = fPlace ? pl.iobjrec : -1;
    if (iobj < 0)
        if (LO* ptop = PloTopLevel(m_plSel)) iobj = m_mpobj.at(ptop).iobjrec;
    // a nested object (inside another's record): copied next to itself in its parent's list
    if (m_plSel && !(fPlace && pl.fProxy))
        if (const auto it = m_mpobj.find(m_plSel); it != m_mpobj.end() && it->second.iobjrec >= 0 && m_rec.aobj[it->second.iobjrec].depth > 0 && PloTopLevel(m_plSel) != m_plSel)
        {
            std::string error;
            const int oidNew = DuplicateNested(it->second.iobjrec, error);
            if (!oidNew) { Status("duplicate: " + error); return; }
            Status("duplicated nested " + std::string(SzClass(m_plSel->Cid())) + " " + std::to_string(m_plSel->oid) + " as oid " + std::to_string(oidNew));
            Reload(oidNew);
            return;
        }
    if (iobj < 0) { Status(T("only a group's top-level objects and placed instances can be duplicated")); return; }
    const EDITOBJREC& r = m_rec.aobj[iobj];
    std::string rel;
    std::size_t ibRec = 0;
    if (!FLocate(r.ibRecord, r.ibBody - r.ibRecord, rel, ibRec)) { Status(T("its record is not in a binary part")); return; }
    const int oidNew = OidNew();
    std::string error;
    std::size_t ibNew = 0;
    m_proj.begin("Duplicate " + std::string(SzClass(r.cid)) + " " + std::to_string(r.oid), true);
    bool fOk = m_proj.duplicateRecord(rel, ibRec, oidNew, &ibNew, error);
    // a proxy places one more instance of its group: the group's instance count (World/Groups.bin: S16 count, then
    // per group 64 bytes of name and the S32s x5C x60 x10 x14 cinst) one higher, so the loader has an instance for it
    // one more instance of each shared group the record's proxies place (World/Groups.bin), or the loader has none for it
    if (fOk) BumpProxiesIn(iobj, 1);
    // the copy a little to the side, so it can be seen (its matrix at the same place in the record)
    std::string relMat;
    std::size_t ibMat = 0;
    if (fOk && fPlace && pl.iobjrec == iobj && FLocate(pl.ibMat, 48, relMat, ibMat) && relMat == rel && ibMat > ibRec && ibMat < ibRec + r.cb + (r.ibBody - r.ibRecord))
    {
        std::vector<uint8_t> ab;
        m_proj.readPart(rel, ab);
        const std::size_t ibMatNew = ibNew + (ibMat - ibRec);
        glm::mat4 m = MatFromBytes(ab.data() + ibMatNew);
        const glm::mat4 parent = pl.fProxy ? glm::mat4(1.0f) : MatWorld(pl.ploLive) * glm::inverse(MatLocal(pl.ploLive));
        m[3] += glm::inverse(parent) * glm::vec4(250.0f, 0.0f, 0.0f, 0.0f);
        float a[12];
        if (FBytesFromMat(m, a)) m_proj.patch(rel, ibMatNew, a, 48);
    }
    m_proj.end();
    if (!fOk) { Status("duplicate: " + error); return; }
    Status(Fmt(T("duplicated %s %d as oid %d"), SzClass(r.cid), r.oid, oidNew));
    Reload(oidNew);
    // (a duplicated proxy: select the instance it now places)
    if (!m_plSel)
        for (const auto& up : m_psw->aploAll)
            if (!up->paloParent && up->oidInstance == oidNew) { m_plSel = up.get(); break; }
#endif
}

// Release one added slot only for a complete Studio actor placement.
// Stock objects, overrides from other tools, and the original spawn pool
// must survive a deletion. Both changes use the caller's undo transaction.
bool CEditor::DeletePlacedRecord(int record, const std::string& rel, std::size_t offset, std::string& error)
{
#if EDGAME_SLY3
    const auto& r = m_rec.aobj[record];
    if (m_fLibraryRun && r.depth == 0 && r.cid == EDCID(6) && r.oid > m_index.maxOid() &&
        r.ibBody == r.ibRecord + 13 && r.cb == 66 && r.ibMatrix == r.ibBody + 7)
    {
        const auto* part = m_proj.partRef(rel);
        const auto* rec = part && offset + 79 <= part->size() ? part->data() + offset : nullptr;
        // The exact empty, non-streaming proxy written in PlaceFromScene.
        static constexpr uint8_t tail[] = {255,0,0,0, 0, 2,0,0,0, 0,0};
        if (rec && rec[0] == 0 && rec[7] == 255 && rec[8] == 255 &&
            rec[17] == 0 && rec[18] == 255 && rec[19] == 255 &&
            std::memcmp(rec + 68, tail, sizeof(tail)) == 0)
        {
            const std::string groups = m_index.relDir + "/World/Groups.bin";
            const std::size_t count = m_index.groups.size();
            int32_t id;
            std::memcpy(&id, rec + 13, sizeof(id));
            for (const auto& actor : m_psw->aploAll)
            {
                if (actor->oidInstance != r.oid || actor->paloParent ||
                    !IsNonPlayerActor(TypeOfLo(actor.get()))) continue;
                const int group = actor->igrp;
                if (group < 0 || std::size_t(group) >= count || std::size_t(group) >= m_psw->awe.size() ||
                    m_index.groups[group].level || m_psw->awe[group].x10 != id || !m_proj.partChanged(groups)) break;
                std::vector<uint8_t> original;
                const auto* current = m_proj.partRef(groups);
                if (!current || !ce::readFile(m_inst.dir / ce::pathOf(groups), original) ||
                    original.size() != current->size() || original.size() < 2 + count*88)
                { error = T("cannot read") + std::string(" ") + groups; return false; }
                const auto slot = original.size() - (count - std::size_t(group))*88 + 80;
                int32_t installed, capacity;
                std::memcpy(&installed, original.data()+slot, 4);
                std::memcpy(&capacity, current->data()+slot, 4);
                if (capacity > installed && !FBumpInstances(group,-1))
                { error = T("cannot update") + std::string(" ") + groups; return false; }
                break;
            }
        }
    }
#endif
    return m_proj.deleteRecord(rel, offset, error);
}

void CEditor::Delete()
{
#if !EDFEAT_STRUCT
    Status("delete: not for " EDGAME_NAME " yet");
#else
    PLACE pl;
    const bool fPlace = FPlace(m_plSel, pl);
    int iobj = fPlace ? pl.iobjrec : -1;
    if (m_plSel && !(fPlace && pl.fProxy))
        if (const auto it = m_mpobj.find(m_plSel); it != m_mpobj.end() && it->second.iobjrec >= 0 && m_rec.aobj[it->second.iobjrec].depth > 0 && PloTopLevel(m_plSel) != m_plSel)
        {
            std::string error;
            const std::string what = std::string(SzClass(m_plSel->Cid())) + " " + std::to_string(m_plSel->oid);
            if (!FDeleteNested(it->second.iobjrec, error)) { Status("delete: " + error); return; }
            Status(std::string(T("deleted nested")) + " " + what);
            Reload(0);
            return;
        }
    if (iobj < 0)
        if (LO* ptop = PloTopLevel(m_plSel)) iobj = m_mpobj.at(ptop).iobjrec;
    if (iobj < 0) { Status(T("only objects stored in the world file can be deleted")); return; }
    const EDITOBJREC& r = m_rec.aobj[iobj];
    std::string rel;
    std::size_t ibRec = 0;
    if (!FLocate(r.ibRecord, r.ibBody - r.ibRecord, rel, ibRec)) { Status(T("its record is not in a binary part")); return; }
    std::string error;
    const int oid = r.oid, cid = r.cid;
    m_proj.begin("Delete " + std::string(SzClass(cid)) + " " + std::to_string(oid), true);
    if (!DeletePlacedRecord(iobj,rel,ibRec,error))
    { m_proj.cancel(); Status("delete: " + error); return; }
    m_proj.end();
    Status(Fmt(T("deleted %s %d (scripts or objects that name it may now miss it)"), SzClass(cid), oid));
    Reload(0);
#endif
}

void CEditor::Undo()
{
    const ce::Step* ps = m_proj.undo();
    if (!ps) return;
    Status("undid: " + ps->label);
    if (ps->structural) { Reload(m_plSel ? m_plSel->oid : 0); ReloadText(); }
    else { ReapplyFromParts(); ReapplyPathsFromParts(); }
    if (m_igroupScript >= 0 && !m_fScriptDirty) LoadScriptText(m_igroupScript);
}

void CEditor::Redo()
{
    const ce::Step* ps = m_proj.redo();
    if (!ps) return;
    Status("redid: " + ps->label);
    if (ps->structural) { Reload(m_plSel ? m_plSel->oid : 0); ReloadText(); }
    else { ReapplyFromParts(); ReapplyPathsFromParts(); }
    if (m_igroupScript >= 0 && !m_fScriptDirty) LoadScriptText(m_igroupScript);
}

#if EDFEAT_CUSTOMTASKS
void CEditor::PopulateCustomTasks(cane::mods::Manifest& manifest, bool log)
{
    // the world's custom tasks (new jobs' tasks: not in the installed world, no save key of their own) listed in
    // mod.json: the game keeps their states next to the save slot (modsave.h)
    {
        std::set<int> setInstalled;
        for (const ce::GroupInfo& g : m_index.groups)
            for (const ce::ObjRecord& r : g.objects) setInstalled.insert(r.oid);
        std::vector<int> aoid;
        for (const EDITOBJREC& r : m_rec.aobj)
            if (r.cid == EDCID(0x85) && r.plo && !setInstalled.count(r.oid) && IfieldOption(r.plo, EDEOPID(1298)) < 0 &&
                std::find(aoid.begin(), aoid.end(), r.oid) == aoid.end())
                aoid.push_back(r.oid);
        std::sort(aoid.begin(), aoid.end());
        cane::mods::setCustomTasks(manifest, m_index.entry.name, aoid);
        if (log && !aoid.empty())
        {
            std::string str;
            for (int oid : aoid) str += " " + std::to_string(oid);
            std::printf("editor: custom tasks saved with progress:%s\n", str.c_str());
        }
    }
}
#endif

bool CEditor::FSave()
{
    // the checks before a save (missing references): asked about in the window, printed in automated runs
    // A template-only save exports no game records. Existing stock references
    // are still available in Validate and are checked when writing a level patch.
    if (m_fLibraryRun && !m_proj.hasWorldParts()) m_aproblem.clear();
    else m_aproblem = Validate();
    for (const PROBLEM& p : m_aproblem) std::printf("editor: problem: %s\n", p.text.c_str());
    if (!m_aproblem.empty() && !m_fSaveAnyway && m_ascript.empty() && !m_eo.fHidden)
    {
        m_fProblemsOpen = true;
        return false;
    }
    m_fSaveAnyway = false;
#if EDFEAT_CUSTOMTASKS
    PopulateCustomTasks(m_proj.manifest, true);
#endif
    std::string error;
#if EDGAME_SLY3
    // The host can request Save/F5 while a slider is still active.
    if (m_atmosphere != m_stagedAtmosphere && !SaveAtmosphere(false)) return false;
    m_atmosphereWriteFailed = false;
#endif
    if (!m_proj.save(error)) { Status(std::string(T("save failed")) + ": " + error); return false; }
#if EDGAME_SLY3
    m_savedAtmosphere = m_stagedAtmosphere;
#endif
    const std::string saved = Fmt(T("saved %d changed parts to %s"), int(m_proj.changedParts().size()), ce::utf8(m_proj.dir).c_str());
    if (m_aproblem.empty()) Status(saved);
    else
    {
        std::printf("editor: %s\n", saved.c_str());
        Status(std::string(EditorLanguage() == "nl" ? "Opgeslagen. " : "Saved. ") + ProblemSummary());
    }
    return true;
}

// a class in words (the user's language), else its code name
const char* CEditor::ClassFriendlyName(int cid) const
{
#if EDGAME_SLY2
    if (const char* sz = SzClassFriendly(cid)) return T(sz);
    // (a class without a name of its own: its nearest named base class's, e.g. the guards' kinds)
    int best = -1;
    for (int b = 0; b < 0x90; ++b)
        if (b != cid && SzClassFriendly(b) && FCidDerivedFrom(cid, b) && (best < 0 || FCidDerivedFrom(b, best))) best = b;
    if (best >= 0) return T(SzClassFriendly(best));
#endif
    return SzClass(cid);
}

// a world on another process's command line: a disc world's record, a project's new world's name (its record depends on
// the packages that process loads: the mods folder's first, the project last)
std::string CEditor::WorldArg(int record) const
{
    const ce::WorldEntry* pe = m_inst.world(record);
    return pe && !pe->indexBase.empty() ? pe->name : std::to_string(record);
}

void CEditor::PlayTestAt(int oidTask, const glm::vec3* ppos, float heading)
{
    if (m_fLibraryRun && !m_fPlayDry) { Status(T("Use Playtest in the SlyForge toolbar to start the game.")); return; }
    if (!FSave()) return;
#ifdef _WIN32
    const auto exe = cane::executableDirectory() / EDGAME_EXE ".exe";
#else
    const auto exe = cane::executableDirectory() / EDGAME_EXE;
#endif
    std::vector<std::string> args{"--data-dir", ce::utf8(m_inst.dir), "--user-dir", cane::utf8(cane::userDirectory()), "--mod-package",
                                  ce::utf8(m_proj.dir), "--world", WorldArg(m_eo.record) + (oidTask > 0 ? ":" + std::to_string(oidTask) : std::string())};
    if (!m_playMapState.empty()) args.insert(args.end(), {"--map-state", m_playMapState});   // (the States tab's Play)
    if (ppos)
    {
        char sz[96];
        std::snprintf(sz, sizeof(sz), "%.1f,%.1f,%.1f,%.4f", ppos->x, ppos->y, ppos->z, heading);
        args.insert(args.end(), {"--start-pos", sz});
    }
    if (m_fPlayDry)
    {
        std::string line;
        for (std::size_t i = 4; i < args.size(); ++i) line += (i > 4 ? " " : "") + args[i];
        std::printf("editor: play: %s\n", line.c_str());
        return;
    }
    if (!ce::spawnDetached(exe, args)) Status(std::string(T("could not start")) + " " + ce::utf8(exe));
    else if (oidTask > 0) Status(std::string(T("play test started at task")) + " " + std::to_string(oidTask));
    else Status(Fmt(T("play test started (%s with this project loaded)"), m_index.entry.name.c_str()));
}

int CEditor::TaskToPlay(LO* plo) const
{
    if (!plo) return 0;
    int n = 0;
    if (TypeOfLo(plo) == OT_Job && FOptionInt(plo, EDEOPID(1243), n) && n > 0) return n;
    if (TypeOfLo(plo) == OT_Task) return plo->oid;
    return 0;
}

void CEditor::PlayFromView()
{
    // the ground below the point 600 ahead of the view (else that point), Sly facing the view's way
    glm::vec3 p = m_cam.pos + DirPlace() * 600.0f, hit;
    if (FSnapDown(p, hit)) p = hit + glm::vec3(0, 0, 5);
    const glm::vec3 d = m_cam.Dir();
    PlayTestAt(-1, &p, std::atan2(d.y, d.x));
}

void CEditor::DrawPlayMenu()
{
    if (!ImGui::BeginPopup("playmenu")) return;
    if (ImGui::MenuItem(T("Play the world"))) PlayTest();
    if (ImGui::MenuItem(T("Play from here (Sly in front of the view)"))) PlayFromView();
    const int oidSel = TaskToPlay(m_plSel);
    if (ImGui::MenuItem(T("Play the selected job / task"), nullptr, false, oidSel > 0)) PlayTestAt(oidSel, nullptr, 0.0f);
    if (ImGui::BeginMenu(T("Play a job")))
    {
        for (const auto& up : m_psw->aploAll)
            if (TypeOfLo(up.get()) == OT_Job)
                if (const int t = TaskToPlay(up.get()); t > 0)
                {
                    char label[160];
                    std::snprintf(label, sizeof(label), "%s  (%d)", NameOfObject(up.get()).c_str(), up->oid);
                    if (ImGui::BeginMenu(label))
                    {
                        if (ImGui::MenuItem(T("From its start"))) PlayTestAt(t, nullptr, 0.0f);
                        // its tasks in the chain order (next-task links from the first)
                        std::set<int> setSeen;
                        int oid = t;
                        for (int k = 0; k < 64 && oid > 0 && setSeen.insert(oid).second; ++k)
                        {
                            LO* pt = PloOid(oid, EDCID(0x85));
                            if (!pt) break;
                            int idPrompt = 0;
                            std::string s = std::string(T("From task")) + " " + std::to_string(oid);
                            if (FOptionInt(pt, EDEOPID(1265), idPrompt) && idPrompt > 0)
                                if (const std::string tx = StrText(idPrompt); !tx.empty()) s += ": " + tx.substr(0, 60);
                            if (ImGui::MenuItem((s + "##t" + std::to_string(oid)).c_str())) PlayTestAt(oid, nullptr, 0.0f);
                            TASKLINKS tl;
                            oid = EDFEAT_MISSIONS && FTaskLinks(pt, tl) && !tl.aoidPost.empty() ? tl.aoidPost[0] : 0;
                        }
                        ImGui::EndMenu();
                    }
                }
        ImGui::EndMenu();
    }
    ImGui::EndPopup();
}

// ---- view

void CEditor::LayoutForgeView(int framebufferWidth, int framebufferHeight)
{
    const ImGuiIO& io = ImGui::GetIO();
    m_forgeLayout = st::forge::worldLayout(io.DisplaySize, m_fLibraryViewOnly, m_fDockOpen,
        m_tabCur == 3 || m_tabCur == 5 || m_tabCur == 10, !m_fSdkSceneHierarchy || m_fSdkSceneFilters);
#if EDGAME_SLY3
    {
    // Reserve each pane before computing the projection and mouse ray. Never
    // obscure world geometry behind the inventory, even in a short host window.
    const int panel = m_fDockOpen ? (m_tab ? m_tab : m_tabCur) : -1;
    const bool environment = panel == 12 || panel == 14 || panel == 16 || panel == 17;
    const bool library = panel == 6;
    const float w = io.DisplaySize.x, h = io.DisplaySize.y;
    constexpr float gap = 6.f, top = 45.f;
    const float bottom = std::max(top+1.f, h-36.f);
    const float height = bottom-top;
    const float right = std::max(gap+1.f, w-gap);
    const float side = std::min(std::clamp(std::floor(w*.218f),environment ? 322.f : 297.f,382.f),
                                std::max(0.f,w-240.f));
    const bool details = environment || (m_overlayInspector && w >= 675.f);
    const float end = details ? right-side-gap : right;
    const bool browser = m_sceneTree && end >= 580.f;
    const float tree = std::clamp(std::floor(w*.174f),209.f,305.f);
    const float left = browser ? tree+gap*2 : gap;
    const bool below = m_fDockOpen && !environment;
    const float dock = !below ? 0.f : std::min(height*.61f, library
        ? std::clamp(std::round(height*m_inventoryShare),std::min(168.f,height*.40f),std::max(168.f,height-196.f))
        : st::bottomPanelHeight(height, panel == 3 || panel == 5 || panel == 10, true));
    const float split = std::max(top+1.f,bottom-dock-(below ? gap : 0.f));
    const st::forge::Pane rail{{right-side,top},{right,bottom}};
    m_forgeLayout.viewport = {{left,top},{std::max(left+1.f,end),split}};
    m_forgeLayout.hierarchy = browser ? st::forge::Pane{{gap,top},{gap+tree,split}} : st::forge::Pane{};
    m_forgeLayout.inspector = details && !environment ? rail : st::forge::Pane{};
    m_forgeLayout.tools = environment ? rail : st::forge::Pane{{gap,split+gap},{end,bottom}};
    }
#endif
    if (framebufferWidth < 1 || framebufferHeight < 1 || io.DisplaySize.x < 1.0f || io.DisplaySize.y < 1.0f) return;

    // The existing scene pass renders at the picture's size. Present it in the center while ImGui still uses the full
    // client area. Translate from ImGui's top-left origin to the backbuffer's lower-left origin.
    const st::forge::Pane& view = m_forgeLayout.viewport;
    const float scaleX = float(framebufferWidth) / io.DisplaySize.x, scaleY = float(framebufferHeight) / io.DisplaySize.y;
    const int left = std::clamp(int(std::lround(view.min.x * scaleX)), 0, framebufferWidth - 1);
    const int right = std::clamp(int(std::lround(view.max.x * scaleX)), left + 1, framebufferWidth);
    const int top = std::clamp(int(std::lround(view.min.y * scaleY)), 0, framebufferHeight - 1);
    const int bottom = std::clamp(int(std::lround(view.max.y * scaleY)), top + 1, framebufferHeight);
    const int width = right - left, height = bottom - top;
    const int y = framebufferHeight - bottom;
    if (g_display.presentX != left || g_display.presentY != y || g_display.presentWidth != width || g_display.presentHeight != height)
        LayoutDisplay(width, height);
    g_display.outputWidth = framebufferWidth;
    g_display.outputHeight = framebufferHeight;
    g_display.presentX = left;
    g_display.presentY = y;
}

bool CEditor::FProject(const glm::vec3& p, ImVec2& s) const
{
    const ImVec2 size = m_fLibraryRun ? m_forgeLayout.viewport.size() : ImGui::GetIO().DisplaySize;
    const ImVec2 origin = m_fLibraryRun ? m_forgeLayout.viewport.min : ImVec2();
    const float aspect = m_fLibraryRun ? g_display.rAspectPicture : size.x / std::max(1.0f, size.y);
    const glm::vec4 c = m_cam.MatWorldToClip(aspect) * glm::vec4(p, 1.0f);
    if (c.w <= 1e-3f) return false;
#if EDGAME_SLY3
    if (m_top.active && !(c.z >= 0.f && c.z <= c.w)) return false;
#endif
    s = ImVec2(origin.x + (c.x / c.w * 0.5f + 0.5f) * size.x, origin.y + (0.5f - c.y / c.w * 0.5f) * size.y);
    return true;
}

// where new things go: the ray through the middle of the part of the view the panels leave visible (the bottom dock
// covers the lower third: the camera's own middle would put them under it). Automated runs (--editor-do) keep the
// camera's middle while their steps run, so the gates' coordinates stay as they were.
glm::vec3 CEditor::DirPlace() const
{
    if (m_fScripted) return m_cam.Dir();   // (a script running)
    if (m_fLibraryRun)
    {
        const st::forge::Pane& view = m_forgeLayout.viewport;
        if (view.size().x < 100.0f || view.size().y < 100.0f) return m_cam.Dir();
        return RayDir((view.min.x + view.max.x) * 0.5f, (view.min.y + view.max.y) * 0.5f);
    }
    const ImVec2 size = ImGui::GetIO().DisplaySize;
    if (size.x < 100 || size.y < 100) return m_cam.Dir();
    const bool sdk = m_eo.sdkParentWindow != 0;
    const float top = ImGui::GetFrameHeight();
    const float wRight = st::sidePanelWidth(size.x, sdk);
    float yBottom = size.y - 36;
    if (m_fDockOpen) yBottom -= st::bottomPanelHeight(size.y - top, m_tabCur == 3 || m_tabCur == 5 || m_tabCur == 10, sdk);
    const float rail = sdk ? 58.0f : 64.0f;
    const float x = (rail + (size.x - wRight - 12.0f)) * 0.5f;
    const float y = (top + std::max(top + 50.0f, yBottom)) * 0.5f;
    return RayDir(x, y);
}

glm::vec3 CEditor::RayOrigin(float x, float y) const
{
#if EDGAME_SLY3
    if (m_top.active)
    {
        const auto& view = m_forgeLayout.viewport;
        const float u = (x-view.min.x) / std::max(view.size().x,1.f) - .5f;
        const float v = (y-view.min.y) / std::max(view.size().y,1.f) - .5f;
        return m_cam.pos + glm::vec3(-u*m_cam.fovY*g_display.rAspectPicture, v*m_cam.fovY, -m_cam.sNear);
    }
#endif
    return m_cam.pos;
}

glm::vec3 CEditor::RayDir(float x, float y) const
{
#if EDGAME_SLY3
    if (m_top.active) return {0.f,0.f,-1.f};
#endif
    const ImVec2 size = m_fLibraryRun ? m_forgeLayout.viewport.size() : ImGui::GetIO().DisplaySize;
    const ImVec2 origin = m_fLibraryRun ? m_forgeLayout.viewport.min : ImVec2();
    const float aspect = m_fLibraryRun ? g_display.rAspectPicture : size.x / std::max(1.0f, size.y);
    const glm::mat4 inv = glm::inverse(m_cam.MatWorldToClip(aspect));
    const float nx = (x - origin.x) / size.x * 2.0f - 1.0f, ny = 1.0f - (y - origin.y) / size.y * 2.0f;
    glm::vec4 a = inv * glm::vec4(nx, ny, 1.0f, 1.0f), b = inv * glm::vec4(nx, ny, 0.5f, 1.0f);
    return glm::normalize(glm::vec3(b) / b.w - glm::vec3(a) / a.w);
}

#if EDGAME_SLY3
#include "editor_sdk_play.inc"
#include "editor_scene_tools.inc"
#include "editor_top_view.inc"
#include "editor_selection_outline.inc"
#include "editor_details.inc"
#endif

// Geometry can be a child of a live actor. A pick on its equipment must
// retain the same placement as a pick on its body. Resolve only the live
// ancestry of this instance. Never search by a reusable template ID.
LO* CEditor::SceneModelOwner(LO* part) const
{
#if EDGAME_SLY3
    if (!m_fLibraryRun || !part) return part;
    const auto type=TypeOfLo(part);
    if (type!=OT_Prop && type!=OT_Mesh) return part;
    LO* root=part;
    while (root->paloParent) root=root->paloParent;
    const auto actor=[&](LO* p) {
        const auto t=TypeOfLo(p);
        return t==OT_Guard || t==OT_Swarmer || t==OT_Npc || t==OT_Boss || t==OT_Player;
    };
    if (root->ploNs && root->ploNs->oidInstance>0 && root->ploNs->igrp==root->igrp &&
        actor(root->ploNs)) root=root->ploNs;
    if (root==part || FHidden(root) || FUnplacedTemplate(root)) return part;
    // Volumes, paths, lights and other functional children remain directly
    // selectable. Independent static meshes keep their own transform too.
    PLACE place;
    const bool sameProxy=FPlace(part,place) && place.fProxy && place.ploLive==root;
    if (!actor(root) && !(sameProxy && (TypeOfLo(root)==OT_Prop || TypeOfLo(root)==OT_Mesh))) return part;
    if (m_fScripted) std::printf("editor: selected model owner part=%d root=%d instance=%d\n",
        int(part->oid),int(root->oid),int(root->oidInstance));
    return root;
#else
    return part;
#endif
}

void CEditor::SelectSceneRow(LO* part)
{
    LO* target=SceneModelOwner(part);
    if (ImGui::GetIO().KeyCtrl) ToggleSelected(target);
    else if (ImGui::GetIO().KeyShift) AddSelected(target);
    else SelectOnly(target);
    m_fScrollTree=m_fOutScroll=part!=target;
}

LO* CEditor::ObjectAt(float x, float y) const
{
    const glm::vec3 o = RayOrigin(x,y), d = RayDir(x, y);
    LO* pbest = nullptr;
    float rBest = 1e30f, tBest = 1e30f;
    auto consider = [&](LO* plo, const glm::vec3& c, float r) {
        const glm::vec3 oc = c - o;
        const float t = glm::dot(oc, d);
        if (t < 0 && glm::length(oc) > r) return;
        const glm::vec3 lateral = oc - d*t;
        const float dist2 = glm::dot(lateral,lateral);
        if (dist2 > r * r) return;
        // the smallest sphere the ray goes through (props over the level around them), then the nearest
        if (r < rBest * 0.8f || (r < rBest * 1.25f && t < tBest)) { pbest = plo; rBest = r; tBest = t; }
    };
    for (std::size_t k = 0; k < m_scene.aglobset.size() && k < m_apalo.size(); ++k)
    {
        const SCENEGLOBSET& sgs = m_scene.aglobset[k];
        ALO* palo = m_apalo[k];
        if (!palo || !sgs.pglobset || FHidden(palo) || FUnplacedTemplate(palo)) continue;
        for (std::size_t i = 0; i < sgs.pglobset->aglob.size(); ++i)
        {
            const GLOB& g = sgs.pglobset->aglob[i];
            if (g.sRadius <= 0) continue;
#if EDGAME_SLY3
            if (m_fLibraryRun && !ScenePickableGlob(sgs,i)) continue;
#endif
            const glm::mat4 m = i < sgs.amatGlob.size() ? sgs.amatGlob[i] : MatWorldOfAlo(palo);
            consider(palo, glm::vec3(m * glm::vec4(g.posCenter, 1.0f)), g.sRadius);
        }
    }
#if EDGAME_SLY3
    if (m_fLibraryRun)
    {
        for (const auto& mark : SceneMarkerList())
            if (std::hypot(mark.screen.x-x,mark.screen.y-y) <= 12.f) return SceneModelOwner(mark.object);
        return SceneModelOwner(pbest);
    }
#endif
    // Match the closest visible marker, including selected model origins.
    float nearest = 12.f;
    if (m_fShowMarkers)
        for (const auto& up : m_psw->aploAll)
        {
            LO* plo = up.get();
            const bool selected = FSelected(plo);
            if ((!selected && FIsLoDerivedFrom(plo, EDCID(0x30))) || !FIsLoDerivedFrom(plo, EDCID(3)) || FHidden(plo)) continue;
            ImVec2 s;
            const glm::vec3 p = PosWorld(plo);
            if (glm::length(p) < 0.01f || glm::length(p - m_cam.pos) > (selected ? 60000.f : 8000.f) || !FProject(p, s)) continue;
            const float distance = std::hypot(s.x - x, s.y - y);
            if (distance < nearest || (distance == nearest && plo == m_plSel)) { pbest = plo; nearest = distance; }
        }
    return pbest;
}

void CEditor::Pick(float x, float y)
{
#if EDGAME_SLY3
    if (m_top.active && m_fDockOpen && m_tabCur==14 && !m_waterSurfaces.empty())
    {
        // Use the real water collision solids. A dry roof or bridge above
        // them blocks selection until the map is cut below that surface.
        const auto start=RayOrigin(x,y), end=start+RayDir(x,y)*m_cam.sFar;
        glm::vec3 ignore{};
        if (!m_fPhysReady) FSnapDown(start,ignore);
        std::vector<SOE*> water;
        for (auto* object:m_waterSurfaces)
            if (object && !FHidden(object)) for (auto& part:object->asoe) water.push_back(&part);
        LSG surface{},blocking{};
        if (SOE* part=PsoeHitTestLineObjects(1,start,end,water,&surface);
            part && (!PsoeHitTestLineObjects(1,start,end,m_apsoeLevel,&blocking) ||
                     (surface.t0-blocking.t0)*m_cam.sFar <= 8.f))
        {
            for (auto* object:m_waterSurfaces)
                if (object && std::any_of(object->asoe.begin(),object->asoe.end(),
                    [part](const SOE& entry){return &entry==part;}))
                {
                    if (ImGui::GetIO().KeyCtrl) ToggleSelected(object);
                    else if (ImGui::GetIO().KeyShift) AddSelected(object);
                    else SelectOnly(object);
                    return;
                }
        }
    }
    if (m_top.active && TopNpcLayer(m_forgeLayout.viewport.min, m_forgeLayout.viewport.max, true, {x,y})) return;
#endif
    if (FBrushPick(x, y)) return;
    LO* pbest = ObjectAt(x, y);
    // Ctrl: toggled in / out of the selection; Shift: added; else the selection is the picked object
    const ImGuiIO& io = ImGui::GetIO();
    if (io.KeyCtrl) { if (pbest) ToggleSelected(pbest); }
    else if (io.KeyShift) { if (pbest) AddSelected(pbest); }
    else SelectOnly(pbest);
    m_fOutScroll = true;
}

void CEditor::FrameSelected()
{
#if EDGAME_SLY3
    if (m_top.active) { FrameTopSelection(); return; }
#endif
    // Several objects share a frame based only on their placements.
    if (m_asel.size() > 1 && !m_fCurveMode)
    {
        glm::vec3 lo(1e30f), hi(-1e30f);
        int c = 0;
        for (LO* p : m_asel)
            if (FHasMatrix(p) && !FUnplacedTemplate(p))
                if (const glm::vec3 q = PosWorld(p); m_fLibraryRun || glm::length(q) > 0.01f) { lo = glm::min(lo, q); hi = glm::max(hi, q); ++c; }
        if (c > 1 || (c == 1 && FUnplacedTemplate(m_plSel)))
        {
            m_cam.pitch = -35.0f;
            m_cam.pos = (lo + hi) * 0.5f - m_cam.Dir() * std::clamp(glm::length(hi - lo) * 1.2f + 600.0f, 600.0f, 30000.0f);
            return;
        }
    }
    if (!m_plSel || !FHasMatrix(m_plSel)) return;
    if (FUnplacedTemplate(m_plSel))
    {
        Status(EditorLanguage() == "nl" ? "Sjabloon. Kies een geplaatst object of sleep een kopie in het level."
                                       : "Template. Select a placed object or drag a copy into the level.");
        return;
    }
#if EDGAME_SLY3 && EDFEAT_CURVES
    if (m_fLibraryRun && FrameSelectedPath()) return;
#endif
    if (PATHDATA pd; FPathRead(m_plSel, pd) && !pd.apos.empty())
    {
        const glm::mat4 m = MatPathSpace(m_plSel);
        glm::vec3 lo(1e30f), hi(-1e30f);
        for (const glm::vec3& q : pd.apos) { const glm::vec3 w = glm::vec3(m * glm::vec4(q, 1.0f)); lo = glm::min(lo, w); hi = glm::max(hi, w); }
        m_cam.pitch = -30.0f;
        m_cam.pos = (lo + hi) * 0.5f - m_cam.Dir() * std::clamp(glm::length(hi - lo) * 1.1f, 500.0f, 6000.0f);
        return;
    }
    const float dist = m_plSel->sRadius < 1e5f ? std::clamp(m_plSel->sRadius * 3.0f, 500.0f, 2500.0f) : 900.0f;
#if EDGAME_SLY3
    if (m_fLibraryRun && !m_cam.fMat && !m_fCurveMode)
    {
        // Aim at the visible part of this placement. Props often have
        // their local origin at ground level or outside the mesh.
        glm::vec3 target = PosWorld(m_plSel);
        float distance = dist;
        glm::vec3 lo(1e30f), hi(-1e30f);
        const auto count = std::min(m_apalo.size(),m_scene.aglobset.size());
        for (std::size_t k=0; k<count; ++k)
        {
            if (m_apalo[k]!=m_plSel) continue;
            const auto& placed = m_scene.aglobset[k];
            if (!placed.pglobset || !(placed.gAlpha>0.f) || placed.irtgt>=0) continue;
            const auto& globs = placed.pglobset->aglob;
            for (std::size_t i=0; i<globs.size() && i<placed.amatGlob.size(); ++i)
            {
                if (!ScenePickableGlob(placed,i)) continue;
                const auto& mesh = globs[i];
                const auto& model = placed.amatGlob[i];
                const auto centre = glm::vec3(model * glm::vec4(mesh.posCenter,1.f));
                const float radius = mesh.sRadius * std::max({glm::length(glm::vec3(model[0])),
                    glm::length(glm::vec3(model[1])),glm::length(glm::vec3(model[2]))});
                if (!(radius>0 && radius<100000.f) || !std::isfinite(glm::dot(centre,centre))) continue;
                lo = glm::min(lo,centre-radius);
                hi = glm::max(hi,centre+radius);
            }
        }
        if (hi.x>=lo.x)
        {
            target = (lo+hi)*.5f;
            const float size = std::max({hi.x-lo.x,hi.y-lo.y,hi.z-lo.z});
            const float framing = std::tan(glm::radians(std::clamp(m_cam.fovY,15.f,100.f))*.5f);
            distance = std::clamp(.85f*size/framing,200.f,16000.f);
        }
        const bool lamp=m_plSel->Cid()==EDCID(0x04);
        if (lamp)
        {
            // Light origins can sit below a platform or in empty space.
            // Include the area reached by the light in the framing.
            const float range=LightParamsOfLo(m_plSel).sFar;
            distance=std::isfinite(range) ? std::clamp(range*.8f,650.f,2000.f) : 900.f;
        }

        // Only probe on a focus request. Prefer a nearby angle with a
        // clear path, then shorten the distance in confined spaces.
        glm::vec3 floor;
        if (!m_fPhysReady) FSnapDown(target,floor);
        const float initial = m_cam.yaw;
        const auto clear = [&](glm::vec3 start,glm::vec3 end) {
            LSG hit{};
            return !PsoeHitTestLineObjects(0,start,end,m_apsoeLevel,&hit) ||
                !(hit.t0>=0.f && hit.t0<.99f);
        };
        if (lamp)
        {
            // Lamps can sit below a platform. Frame the marker together
            // with nearby geometry that it could illuminate. A collision
            // query alone cannot distinguish an empty cave from a floor.
            std::vector<glm::vec3> neighbours;
            for (std::size_t k=0;k<count && neighbours.size()<512;++k)
            {
                const auto& placed=m_scene.aglobset[k];
                if (!m_apalo[k] || !placed.pglobset || !(placed.gAlpha>0.f) || placed.irtgt>=0) continue;
                const auto& globs=placed.pglobset->aglob;
                for (std::size_t i=0;i<globs.size() && i<placed.amatGlob.size();++i)
                {
                    if (!ScenePickableGlob(placed,i) || globs[i].sRadius>distance) continue;
                    const auto centre=glm::vec3(placed.amatGlob[i]*glm::vec4(globs[i].posCenter,1.f));
                    const float d=glm::length(centre-target);
                    if (d>20.f && d<distance*1.6f)
                    {
                        neighbours.push_back(centre);
                        break; // one vote per placement
                    }
                }
            }
            float best=0.f;
            CAMERA view=m_cam;
            for (float pitch : {5.f,-22.f,25.f,-50.f})
                for (int i=0;i<12;++i)
                {
                    m_cam.pitch=pitch;
                    m_cam.yaw=initial+30.f*i;
                    const auto dir=m_cam.Dir();
                    const auto eye=target-dir*distance;
                    float score=0.f;
                    for (const auto& p : neighbours)
                    {
                        const auto v=p-eye;
                        const float depth=glm::dot(v,dir);
                        if (depth>distance*.45f)
                            score+=std::max(0.f,1.f-glm::length(v-dir*depth)/(depth*.55f));
                    }
                    if (score<=best || !clear(eye,target-dir*30.f)) continue;
                    best=score;
                    view=m_cam;
                    view.pos=eye;
                }
            if (best>0.f) { m_cam=view; return; }
        }
        for (float scale : {1.f,.72f,.45f})
            for (float pitch : {-25.f,-8.f,-48.f})
                for (float turn : {0.f,45.f,-45.f,90.f,-90.f,135.f,-135.f,180.f})
                {
                    m_cam.pitch=pitch;
                    m_cam.yaw=initial+turn;
                    const auto dir = m_cam.Dir();
                    const auto eye = target-dir*(distance*scale);
                    const auto from = target-dir*std::min(24.f,distance*scale*.12f);
                    if (clear(from,eye-dir*30.f) && clear(eye,from))
                    {
                        m_cam.pos=eye;
                        return;
                    }
                }
        m_cam.yaw=initial;
        m_cam.pitch=-25.f;
        m_cam.pos=target-m_cam.Dir()*distance;
        return;
    }
#endif
    m_cam.pitch = -35.0f;
    m_cam.pos = PosWorld(m_plSel) - m_cam.Dir() * dist;
}

void CEditor::CameraInput(float dt)
{
    ImGuiIO& io = ImGui::GetIO();
    GLFWwindow* w = g_gl.window;
#if EDGAME_SLY3
    // Captured drags own Escape and the right button until the left button is up.
    if (m_fLibraryRun && (m_prefabDrag != -1 || m_paletteDrag != -1 || m_axisDrag >= 0))
    {
        m_scenePress = m_fLibraryFlying = false;
        return;
    }
#endif
    const bool rightDown = ImGui::IsMouseDown(ImGuiMouseButton_Right);
    const bool overView = FViewContains(io.MousePos) && !io.WantCaptureMouse;
    if (m_fLibraryRun)
    {
#if EDGAME_SLY3
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Right))
        {
            m_scenePress = overView && !m_fClickPending && !io.MouseDown[0] && !io.MouseDown[2];
            m_scenePressPoint = io.MousePos;
            m_fLibraryFlying = false;
        }
        if (m_scenePress && (io.AppFocusLost || ImGui::IsKeyPressed(ImGuiKey_Escape) ||
                             io.MouseDown[0] || io.MouseDown[2])) m_scenePress = false;
        if (m_scenePress && rightDown)
        {
            // Keep the view completely still during a click. A movement key can
            // start flying without requiring any pointer motion first.
            const bool moving = glfwGetKey(w, GLFW_KEY_W) || glfwGetKey(w, GLFW_KEY_A) ||
                glfwGetKey(w, GLFW_KEY_S) || glfwGetKey(w, GLFW_KEY_D) ||
                glfwGetKey(w, GLFW_KEY_Q) || glfwGetKey(w, GLFW_KEY_E);
            if (moving || io.MouseWheel || ImGui::IsMouseDragging(ImGuiMouseButton_Right, 5.f))
            {
                m_scenePress = false;
                m_fLibraryFlying = true;
            }
        }
        if (!rightDown)
        {
            if (m_scenePress && overView && ImGui::IsMouseReleased(ImGuiMouseButton_Right)
                && std::hypot(io.MousePos.x - m_scenePressPoint.x, io.MousePos.y - m_scenePressPoint.y) < 5.f)
                m_sceneOpen = true;
            m_scenePress = m_fLibraryFlying = false;
        }
#else
        if (!rightDown) m_fLibraryFlying = false;
        else if (ImGui::IsMouseClicked(ImGuiMouseButton_Right)) m_fLibraryFlying = overView;
#endif
    }
    const bool fFly = m_fLibraryRun ? m_fLibraryFlying : rightDown;
#if EDGAME_SLY3
    if (m_top.active)
    {
        TopInput(dt,overView,fFly);
        if (fFly || rightDown || io.WantCaptureKeyboard) return;
    }
    else
#endif
    {
    if (fFly && (m_fLibraryRun || overView))
    {
        m_cam.yaw -= io.MouseDelta.x * 0.2f;
        m_cam.pitch = std::clamp(m_cam.pitch - io.MouseDelta.y * 0.2f, -89.0f, 89.0f);
    }
    if (m_fLibraryRun && overView && !fFly && io.MouseWheel != 0)
        m_cam.pos += RayDir(io.MousePos.x,io.MousePos.y) * std::clamp(m_speed * .12f,15.f,750.f) * io.MouseWheel;
    else if (io.MouseWheel != 0 && overView)
        m_speed = std::clamp(m_speed * (io.MouseWheel > 0 ? 1.25f : 0.8f), 50.0f, 20000.0f);
    if (io.WantCaptureKeyboard && !(m_fLibraryRun && fFly)) return;
    if (m_fLibraryRun && rightDown && !fFly) return;
    const float speed = m_speed * (glfwGetKey(w, GLFW_KEY_LEFT_SHIFT) ? 4.0f : 1.0f) * dt;
    const glm::vec3 fwd = m_cam.Dir(), right = glm::normalize(glm::cross(fwd, glm::vec3(0, 0, 1)));
    if (m_fLibraryRun && overView && !fFly && ImGui::IsMouseDragging(ImGuiMouseButton_Middle))
        m_cam.pos += (glm::cross(right,fwd) * io.MouseDelta.y - right * io.MouseDelta.x) * std::clamp(m_speed * .001f,.1f,10.f);
    if (fFly)
    {
        if (glfwGetKey(w, GLFW_KEY_W)) m_cam.pos += fwd * speed;
        if (glfwGetKey(w, GLFW_KEY_S)) m_cam.pos -= fwd * speed;
        if (glfwGetKey(w, GLFW_KEY_D)) m_cam.pos += right * speed;
        if (glfwGetKey(w, GLFW_KEY_A)) m_cam.pos -= right * speed;
        if (glfwGetKey(w, GLFW_KEY_E)) m_cam.pos.z += speed;
        if (glfwGetKey(w, GLFW_KEY_Q)) m_cam.pos.z -= speed;
    }
    }
    if (!fFly)
    {
        // Q / W / E / R: select / move / rotate / scale (as other editors), F: frame, H / Alt+H / I: hide / show all /
        // isolate, Delete, Ctrl+A / C / V / D / Z / Y / S, [ / ]: the grid size
        const bool ctrl = io.KeyCtrl;
#if EDGAME_SLY3
        if (m_fLibraryRun && !ctrl && !io.KeyAlt && !io.KeyShift && !io.KeySuper &&
            !io.WantTextInput && !m_fClickPending && !m_fBoxDrag && !io.MouseDown[0] && !io.MouseDown[2] &&
            !ImGui::IsAnyItemActive() && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup) &&
            ImGui::IsKeyPressed(ImGuiKey_N,false))
        {
            const bool open = m_fDockOpen && (m_tab ? m_tab : m_tabCur) == 6;
            m_fDockOpen = !open;
            if (!open) { m_tab = 6; m_paletteAdvanced = false; }
            SaveViewState();
            return;
        }
#endif
        if (!ctrl && ImGui::IsKeyPressed(ImGuiKey_Q)) m_tool = 0;
        if (!ctrl && ImGui::IsKeyPressed(ImGuiKey_W)) { m_tool = 1; m_gizmo = 0; }
        if (!ctrl && ImGui::IsKeyPressed(ImGuiKey_E)) { m_tool = 1; m_gizmo = 1; }
        if (!ctrl && ImGui::IsKeyPressed(ImGuiKey_R)) { m_tool = 1; m_gizmo = 2; }
        if (!ctrl && ImGui::IsKeyPressed(ImGuiKey_F)) FrameSelected();
        if (!ctrl && ImGui::IsKeyPressed(ImGuiKey_H)) { if (io.KeyAlt) ShowAll(); else HideSelection(true); }
        if (!ctrl && !io.KeyAlt && ImGui::IsKeyPressed(ImGuiKey_I)) { if (m_setIsolate.empty()) IsolateSelection(); else { m_setIsolate.clear(); InvalidateVis(); } }
        if (!ctrl && ImGui::IsKeyPressed(ImGuiKey_LeftBracket)) { m_gridSize = std::max(1.0f, m_gridSize * 0.5f); SaveViewState(); }
        if (!ctrl && ImGui::IsKeyPressed(ImGuiKey_RightBracket)) { m_gridSize = std::min(1024.0f, m_gridSize * 2.0f); SaveViewState(); }
        if (!ctrl && ImGui::IsKeyPressed(ImGuiKey_Escape)) ClearSelection();
        if (ImGui::IsKeyPressed(ImGuiKey_Delete)) DeleteSelection();
        if (ctrl && ImGui::IsKeyPressed(ImGuiKey_A)) SelectWhere([this](LO* p) { return FSelectable(p) && glm::length(PosWorld(p)) > 0.01f; }, false);
        if (ctrl && ImGui::IsKeyPressed(ImGuiKey_C)) CopySelection();
        if (ctrl && ImGui::IsKeyPressed(ImGuiKey_V)) Paste(io.KeyShift);
        if (ctrl && ImGui::IsKeyPressed(ImGuiKey_D)) DuplicateSelection();
        if (ctrl && ImGui::IsKeyPressed(ImGuiKey_Z)) io.KeyShift ? Redo() : Undo();
        if (ctrl && ImGui::IsKeyPressed(ImGuiKey_Y)) Redo();
        if (!m_fLibraryRun && ctrl && ImGui::IsKeyPressed(ImGuiKey_S)) FSave();
        if (ImGui::IsKeyPressed(ImGuiKey_F1)) m_fShowHelp = !m_fShowHelp;
    }
}

void CEditor::DrawMarkers()
{
#if EDGAME_SLY3
    if (m_fLibraryRun) { DrawSceneMarkers(); return; }
#endif
    if (!m_fShowMarkers) return;
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    const auto mouse = ImGui::GetIO().MousePos;
    const auto lo = dl->GetClipRectMin();
    const auto hi = dl->GetClipRectMax();
    LO* labelObject = nullptr;
    ImVec2 anchor{};
    float nearest = 13.f;
    for (const auto& up : m_psw->aploAll)
    {
        LO* plo = up.get();
        const bool fSelAny = FSelected(plo);
        if ((FIsLoDerivedFrom(plo, EDCID(0x30)) && !fSelAny) || !FIsLoDerivedFrom(plo, EDCID(3)) || FHidden(plo)) continue;
        const glm::vec3 p = PosWorld(plo);
        // (the shared groups' unplaced templates sit at the origin: not shown)
        if (glm::length(p) < 0.01f || glm::length(p - m_cam.pos) > (fSelAny ? 60000.0f : 8000.0f)) continue;
        ImVec2 s;
        if (!FProject(p, s)) continue;
        const bool fSel = plo == m_plSel;
        if (s.x < lo.x || s.x > hi.x || s.y < lo.y || s.y > hi.y) continue;
        const float distance = std::hypot(mouse.x - s.x, mouse.y - s.y);
        const bool fHover = distance < 12.0f;
        const OBJTYPEINFO& ti = InfoOfType(TypeOfLo(plo));
        // its type's letter in its colour (the selected ones ringed)
        const float r = fSel ? 8.0f : fSelAny ? 7.0f : 5.5f;
        dl->AddCircleFilled(s, r, st::u32(ti.rgb, fSelAny || fHover ? 0.95f : 0.6f));
        if (r >= 7.0f || fHover)
        {
            const char icon[2] = {ti.icon, 0};
            const ImVec2 ts = ImGui::CalcTextSize(icon);
            dl->AddText(ImVec2(s.x - ts.x * 0.5f, s.y - ts.y * 0.5f), st::u32(0x0A0F1C), icon);
        }
        if (fSelAny) dl->AddCircle(s, r + 3.0f, st::u32(fSel ? st::cta : st::text), 0, 2.0f);
        // Dense clusters get a single readable label above every marker.
        // Prefer the nearest hovered centre, then the active selection.
        if ((fSel && !labelObject) || (fHover && (distance < nearest || (distance == nearest && fSel))))
        {
            labelObject = plo;
            anchor = s;
            if (fHover) nearest = distance;
        }
    }
    if (!labelObject || hi.x - lo.x < 54 || hi.y - lo.y < 36) return;
    const std::string label = NameOfObject(labelObject);
    const float wrap = std::min(290.f, hi.x - lo.x - 24);
    const ImVec2 ts = ImGui::CalcTextSize(label.c_str(), nullptr, false, wrap);
    const float x = anchor.x + ts.x + 23 <= hi.x ? anchor.x + 15 : std::max(lo.x + 8, anchor.x - 15 - ts.x);
    const float y = std::clamp(anchor.y - ts.y * .5f, lo.y + 6, std::max(lo.y + 6, hi.y - ts.y - 6));
    dl->AddRectFilled({x-5,y-3}, {x+ts.x+5,y+ts.y+3}, st::u32(0x0A0F1C,.92f), 3);
    dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), {x,y}, st::u32(st::text),
                label.c_str(), nullptr, wrap);
}

void CEditor::DrawGizmo()
{
    // the target: a path's points (curve mode: the selected point, or the whole curve about its pivot), else the
    // object's placement
    PLACE pl;
    PATHDATA pd;
    if (m_tool == 0 && m_axisDrag < 0) return;   // (the select tool: no gizmo)
    const bool fCurve = m_fCurveMode && m_plSel && FPathLive(m_plSel, pd) && !pd.apos.empty();
    // several selected: one gizmo at their middle (each moved through its own placement)
    std::vector<PLACE> aplSel;
    if (!fCurve && m_asel.size() > 1) aplSel = PlacesOfSelection();
    const bool fMulti = aplSel.size() > 1;
    if (!fCurve && !fMulti && !FPlace(m_plSel, pl)) return;
    if (fCurve && m_ipoint >= int(pd.apos.size())) m_ipoint = -1;
    const glm::mat4 toWorld = fCurve ? MatPathSpace(m_plSel) : glm::mat4(1.0f);
    glm::mat4 w;
    if (fCurve)
    {
        const glm::vec3 pivot = m_ipoint >= 0 ? pd.apos[std::size_t(m_ipoint)] : PathPivot(m_plSel, pd);
        w = toWorld;
        for (int i = 0; i < 3; ++i) w[i] = glm::vec4(glm::normalize(glm::vec3(toWorld[i]) + glm::vec3(1e-9f)), 0.0f);
        w[3] = toWorld * glm::vec4(pivot, 1.0f);
    }
    else if (fMulti)
    {
        glm::vec3 mid(0.0f);
        for (const PLACE& q : aplSel) mid += PosWorld(q.ploLive);
        mid /= float(aplSel.size());
        PLACE plPrimary;
        w = m_fLocalAxes && FPlace(m_plSel, plPrimary) ? MatWorld(plPrimary.ploLive) : glm::mat4(1.0f);
        for (int i = 0; i < 3; ++i) w[i] = glm::vec4(glm::normalize(glm::vec3(w[i]) + glm::vec3(1e-9f)), 0.0f);
        w[3] = glm::vec4(mid, 1.0f);
    }
    else w = MatWorld(pl.ploLive);
    if (m_axisDrag >= 0) w = m_matDragCur;
    ImDrawList* dl = ImGui::GetBackgroundDrawList();   // (under the panels)
    const glm::vec3 p = glm::vec3(w[3]);
    ImVec2 s0;
    if (!FProject(p, s0)) return;
    // the handles' length: about 110 pixels on screen
    const float dist = glm::length(p - m_cam.pos);
    float len = std::max(1.0f, dist * 0.18f);
#if EDGAME_SLY3
    if (m_top.active) len = 76.f * TopScale();
#endif
    glm::vec3 axes[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    if (m_fLocalAxes || m_gizmo == 2)
        for (int i = 0; i < 3; ++i) axes[i] = glm::normalize(glm::vec3(w[i]) + glm::vec3(1e-9f));
    const uint32_t acol[3] = {0xF0506E, 0x3CC66B, 0x3AA3F0};
    ImGuiIO& io = ImGui::GetIO();
    ImVec2 as[3];
    bool af[3];
    for (int i = 0; i < 3; ++i) af[i] = FProject(p + axes[i] * len, as[i]);
    int hover = -1;
    if (m_axisDrag < 0 && !io.WantCaptureMouse && FViewContains(io.MousePos))
        for (int i = 0; i < 3; ++i)
        {
            if (!af[i]) continue;
            // distance from the mouse to the handle's line
            const ImVec2 a = s0, b = as[i], m = io.MousePos;
            const float lx = b.x - a.x, ly = b.y - a.y, l2 = lx * lx + ly * ly;
            if (l2 < 1) continue;
            const float t = std::clamp(((m.x - a.x) * lx + (m.y - a.y) * ly) / l2, 0.0f, 1.0f);
            if (std::hypot(a.x + t * lx - m.x, a.y + t * ly - m.y) < 7.0f && t > 0.15f) hover = i;
        }
    // (a single point only moves)
    const int gizmo = fCurve && m_ipoint >= 0 ? 0 : m_gizmo;
    for (int i = 0; i < 3; ++i)
    {
        if (!af[i]) continue;
        const bool fHot = hover == i || m_axisDrag == i;
        const ImU32 c = st::u32(fHot ? st::cta : acol[i]);
        dl->AddLine(s0, as[i], c, fHot ? 4.0f : 2.5f);
        if (gizmo == 0) dl->AddCircleFilled(as[i], 6.0f, c);
        else if (gizmo == 2) dl->AddRectFilled(ImVec2(as[i].x - 5, as[i].y - 5), ImVec2(as[i].x + 5, as[i].y + 5), c);
        else dl->AddCircle(as[i], 8.0f, c, 0, 2.5f);
    }
    dl->AddCircleFilled(s0, 4.0f, st::u32(fCurve ? st::cta : st::text));
    if (hover >= 0 && (!fCurve || m_fClickPending) && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
    {
        m_axisDrag = hover;
        m_matDragStart = w;
        m_matDragCur = w;
        m_mouseDragStart = io.MousePos;
        if (fCurve) m_pdDrag = pd;
        m_adragSel.clear();
        if (fMulti)
            for (const PLACE& q : aplSel) m_adragSel.emplace_back(q, MatWorld(q.ploLive));
    }
    if (m_axisDrag >= 0)
    {
        const int i = m_axisDrag;
        // the mouse's travel along the handle's screen direction, in world units
        const ImVec2 dir(as[i].x - s0.x, as[i].y - s0.y);
        const float pxLen = std::max(1.0f, std::hypot(dir.x, dir.y));
        const float along = ((io.MousePos.x - m_mouseDragStart.x) * dir.x + (io.MousePos.y - m_mouseDragStart.y) * dir.y) / pxLen;
        glm::mat4 wNew = m_matDragStart;
        const glm::vec3 p0 = glm::vec3(m_matDragStart[3]);
        // snapping (the status bar's; Ctrl held turns the grid snap the other way while dragging)
        const bool fGrid = m_fGridSnap != io.KeyCtrl;
        auto snapGrid = [&](float v) { return fGrid && m_gridSize > 0 ? std::round(v / m_gridSize) * m_gridSize : v; };
        if (gizmo == 0)
        {
            float d = along / pxLen * len;
            // world axes: the coordinate itself on the grid; local axes: the distance moved
            const bool fWorldAxis = std::abs(std::abs(axes[i][i]) - 1.0f) < 1e-4f;
            if (fWorldAxis) d = snapGrid(p0[i] + d * axes[i][i]) * axes[i][i] - p0[i] * axes[i][i];
            else d = snapGrid(d);
            wNew[3] += glm::vec4(axes[i] * d, 0.0f);
        }
        else if (gizmo == 1)
        {
            const float ang = glm::radians(SnapAngle(along * 0.5f));
            wNew = glm::translate(glm::mat4(1.0f), p0) * glm::rotate(glm::mat4(1.0f), ang, axes[i]) * glm::translate(glm::mat4(1.0f), -p0) * m_matDragStart;
        }
        else
        {
            glm::vec3 sc(1.0f);
            sc[i] = SnapScale(std::max(0.01f, 1.0f + along / pxLen));
            if (io.KeyShift) sc = glm::vec3(sc[i]);
            if (fMulti || !m_adragSel.empty())
            {
                // several: scaled about the middle along the gizmo's axes (their places spread, each one scaled too)
                const glm::mat4 R(glm::vec4(glm::vec3(m_matDragStart[0]), 0), glm::vec4(glm::vec3(m_matDragStart[1]), 0), glm::vec4(glm::vec3(m_matDragStart[2]), 0), glm::vec4(0, 0, 0, 1));
                wNew = glm::translate(glm::mat4(1.0f), p0) * R * glm::scale(glm::mat4(1.0f), sc) * glm::transpose(R) * glm::translate(glm::mat4(1.0f), -p0) * m_matDragStart;
            }
            else wNew = m_matDragStart * glm::scale(glm::mat4(1.0f), sc);
        }
        m_matDragCur = wNew;
        const bool fRelease = !ImGui::IsMouseDown(ImGuiMouseButton_Left);
        static const char* s_aname[] = {"Move", "Rotate", "Scale"};
        if (fCurve)
        {
            // the change in world space, applied to the points as they were when the drag began
            const glm::mat4 D = wNew * glm::inverse(m_matDragStart);
            const glm::mat4 toPath = glm::inverse(toWorld), M = toPath * D * toWorld;
            PATHDATA pn = m_pdDrag;
            if (m_ipoint >= 0) pn.apos[std::size_t(m_ipoint)] = glm::vec3(M * glm::vec4(pn.apos[std::size_t(m_ipoint)], 1.0f));
            else
            {
                for (glm::vec3& q : pn.apos) q = glm::vec3(M * glm::vec4(q, 1.0f));
                for (glm::vec3& v : pn.avIn) v = glm::mat3(M) * v;
                for (glm::vec3& v : pn.avOut) v = glm::mat3(M) * v;
            }
            PathLive(m_plSel, pn);
            if (fRelease)
            {
                const std::string what = m_ipoint >= 0 ? "point " + std::to_string(m_ipoint) + " of path " : std::string("path ");
                FPathWrite(m_plSel, pn, std::string(s_aname[gizmo]) + " " + what + std::to_string(m_plSel->oid));
                if (m_fSnapCollision) FPathSnap(m_plSel, m_ipoint, "Snap " + what + std::to_string(m_plSel->oid));
            }
        }
        else if (!m_adragSel.empty())
        {
            const glm::mat4 D = wNew * glm::inverse(m_matDragStart);
            for (const auto& [q, mStart] : m_adragSel) SetPlaceWorld(q, D * mStart);
            if (fRelease)
            {
                // one undo step for all of them
                m_proj.begin(std::string(s_aname[gizmo]) + " " + std::to_string(m_adragSel.size()) + " " + T("objects"));
                for (const auto& [q, mStart] : m_adragSel) FRecordPlace(q, "");
                m_proj.end();
                m_adragSel.clear();
            }
        }
        else
        {
            SetPlaceWorld(pl, wNew);
            if (fRelease) FRecordPlace(pl, std::string(s_aname[gizmo]) + " " + SzClass(pl.ploLive->Cid()) + " " + std::to_string(pl.fProxy ? pl.oidProxy : pl.ploLive->oid));
        }
        if (fRelease) m_axisDrag = -1;
    }
}

// ---- panels

void CEditor::DrawMenu()
{
    if (!ImGui::BeginMainMenuBar()) return;
    const bool sdk = m_eo.sdkParentWindow != 0;
    if (ImGui::BeginMenu(T("Project")))
    {
        if (ImGui::MenuItem(T("Save"), "Ctrl+S")) FSave();
        if (sdk)
        {
            if (ImGui::MenuItem(T("Play test"))) PlayTest();
            if (ImGui::MenuItem(T("Play a job"))) m_fOpenPlayMenu = true;
        }
        if (ImGui::MenuItem(T("Check level..."))) { m_fCheckOpen = true; CheckLevel(); }
        if (ImGui::MenuItem(T("Install into the game's mods folder")))
        {
            std::string error;
            if (FSave() && m_proj.install(cane::userDirectory() / "Mods", error)) Status(std::string(T("installed as")) + " Mods/Packages/" + m_proj.manifest.id);
            else if (!error.empty()) Status(std::string(T("install failed")) + ": " + error);
        }
        if (ImGui::MenuItem(T("Export as .zip")))
        {
            std::string error;
            const auto zip = m_proj.dir.parent_path() / (m_proj.manifest.id + ".zip");
            if (FSave() && m_proj.exportZip(zip, error)) Status(std::string(T("exported")) + " " + ce::utf8(zip));
            else if (!error.empty()) Status(std::string(T("export failed")) + ": " + error);
        }
        ImGui::Separator();
        if (ImGui::MenuItem(T("Import model as a new object...")))
            OpenFileDialog("Import a model as a new object", "Models{.glb,.gltf,.fbx}", m_importPath, [this](const std::string& path) {
                std::string e;
                std::snprintf(m_importPath, sizeof(m_importPath), "%s", path.c_str());
                if (!FImportModel(path, m_plSel, true, e)) Status("import: " + e);
            });
        if (ImGui::MenuItem(T("Export the selection as GLB..."), nullptr, false, m_plSel != nullptr))
            OpenFileDialog("Export as GLB", ".glb", m_exportPath, [this](const std::string& path) {
                std::string e;
                std::snprintf(m_exportPath, sizeof(m_exportPath), "%s", path.c_str());
                if (!FExportGlb(m_plSel, m_exportKind, path, e)) Status("export: " + e);
            });
        ImGui::Separator();
        if (ImGui::MenuItem(T("Reload world"))) Reload(m_plSel ? m_plSel->oid : 0);
        if (ImGui::MenuItem(T("Close"))) m_fQuit = true;
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu(T("Edit")))
    {
        if (ImGui::MenuItem(T("Undo"), "Ctrl+Z", false, m_proj.canUndo())) Undo();
        if (ImGui::MenuItem(T("Redo"), "Ctrl+Y", false, m_proj.canRedo())) Redo();
        ImGui::Separator();
        if (ImGui::MenuItem(T("Copy"), "Ctrl+C", false, !m_asel.empty())) CopySelection();
        if (ImGui::MenuItem(T("Paste in front of the camera"), "Ctrl+V", false, !m_aclip.empty())) Paste(false);
        if (ImGui::MenuItem(T("Paste in place"), "Ctrl+Shift+V", false, !m_aclip.empty())) Paste(true);
        if (ImGui::MenuItem(T("Duplicate"), "Ctrl+D", false, m_plSel != nullptr)) DuplicateSelection();
        if (ImGui::MenuItem(T("Delete"), "Del", false, m_plSel != nullptr)) DeleteSelection();
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu(TL("Select", "selectmenu").c_str()))
    {
        if (ImGui::MenuItem(T("All shown"), "Ctrl+A")) SelectWhere([this](LO* p) { return FSelectable(p) && glm::length(PosWorld(p)) > 0.01f; }, false);
        if (ImGui::MenuItem(T("None"), "Esc")) ClearSelection();
        if (ImGui::MenuItem(T("Same type as the selection"), nullptr, false, m_plSel != nullptr))
        {
            const OBJTYPE ot = TypeOfLo(m_plSel);
            SelectWhere([this, ot](LO* p) { return TypeOfLo(p) == ot && FSelectable(p); }, false);
        }
        if (ImGui::MenuItem(T("Same class as the selection"), nullptr, false, m_plSel != nullptr))
        {
            const int cid = m_plSel->Cid();
            SelectWhere([this, cid](LO* p) { return p->Cid() == cid && FSelectable(p); }, false);
        }
        if (ImGui::MenuItem(T("Same group as the selection"), nullptr, false, m_plSel != nullptr))
        {
            const int igrp = m_plSel->igrp;
            SelectWhere([this, igrp](LO* p) { return p->igrp == igrp && FSelectable(p); }, false);
        }
        if (ImGui::BeginMenu(T("By type")))
        {
            for (int ot = 0; ot < OT_Max; ++ot)
                if (ImGui::MenuItem(T(InfoOfType(OBJTYPE(ot)).plural)))
                    SelectWhere([this, ot](LO* p) { return TypeOfLo(p) == ot && FSelectable(p); }, false);
            ImGui::EndMenu();
        }
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu(T("View")))
    {
        if (ImGui::MenuItem(T("Hide the selection"), "H", false, !m_asel.empty())) HideSelection(true);
        if (ImGui::MenuItem(T("Isolate the selection"), "I", false, !m_asel.empty())) IsolateSelection();
        if (ImGui::MenuItem(T("Show all"), "Alt+H")) ShowAll();
        ImGui::Separator();
        if (ImGui::MenuItem(T("Bottom panel (missions, create, scripts...)"), nullptr, &m_fDockOpen)) SaveViewState();
#if EDGAME_SLY2
        TimelineMenuItem();
#endif
        ImGui::MenuItem(T("Grid snap"), nullptr, &m_fGridSnap);
        ImGui::MenuItem(T("Angle snap"), nullptr, &m_fAngleSnap);
        ImGui::MenuItem(T("Scale snap"), nullptr, &m_fScaleSnap);
        ImGui::Separator();
        ImGui::MenuItem(T("Markers (objects without a model)"), nullptr, &m_fShowMarkers);
        ImGui::MenuItem(T("Curves: the selected one"), nullptr, &m_fShowPaths);
        ImGui::MenuItem(T("Curves: all near the camera"), nullptr, &m_fShowAllPaths);
        ImGui::MenuItem(T("Cel borders"), nullptr, &m_opts.fCelBorders);
        ImGui::MenuItem(T("Shadows"), nullptr, &m_opts.fShadows);
        ImGui::MenuItem(T("Local axes"), nullptr, &m_fLocalAxes);
        if (ImGui::MenuItem(T("Frame selected"), "F")) FrameSelected();
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu(T("Help")))
    {
        ImGui::MenuItem(T("Getting started"), "F1", &m_fShowHelp);
        ImGui::MenuItem(T("Keyboard shortcuts"), nullptr, &m_fShowKeys);
        ImGui::EndMenu();
    }
    if (!sdk)
    {
        ImGui::Separator();
        const char* amode[] = {T("Move (W)"), T("Rotate (E)"), T("Scale (R)")};
        const char* const s_atip[] = {T("Move the selection along the gizmo's arrows"), T("Turn it about the gizmo's rings"), T("Scale it along an axis (or all at once from the middle)")};
        for (int i = 0; i < 3; ++i)
        {
            if (ImGui::RadioButton(amode[i], m_tool != 0 && m_gizmo == i)) { m_gizmo = i; m_tool = 1; }
            EdTip(s_atip[i]);
        }
    }
    if (!sdk || ImGui::GetContentRegionAvail().x > ImGui::CalcTextSize(T("Play test")).x + 68.0f)
    {
        ImGui::Separator();
        ImGui::PushStyleColor(ImGuiCol_Button, st::vec(sdk ? st::forge::play : st::cta));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, st::vec(sdk ? st::forge::playHover : st::ctaHover));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, st::vec(sdk ? st::forge::playActive : st::ctaActive));
        ImGui::PushStyleColor(ImGuiCol_Text, st::vec(sdk ? st::forge::text : st::ctaText));
        if (ImGui::SmallButton((std::string("  ") + T("Play test") + "  ###playtest").c_str())) PlayTest();
        EdTip(T("Starts the game in this world with the project loaded (saved first); the editor stays open."));
        ImGui::SameLine(0, 2);
        if (ImGui::SmallButton(" v ")) m_fOpenPlayMenu = true;
        ImGui::PopStyleColor(4);
        EdTip(T("Play a job or one of its tasks, the selected job / task, or from the view's point"));
    }
    if (m_fOpenPlayMenu) { ImGui::OpenPopup("playmenu"); m_fOpenPlayMenu = false; }
    DrawPlayMenu();
    const std::string context = "  " + m_index.entry.name + "  |  " + m_proj.manifest.name +
        (m_proj.dirty() ? std::string(" (") + T("unsaved") + ")" : "");
    if (!sdk || ImGui::CalcTextSize(context.c_str()).x < ImGui::GetContentRegionAvail().x)
        ImGui::TextColored(st::vec(sdk ? st::forge::muted : st::muted), "%s", context.c_str());
    ImGui::EndMainMenuBar();
}

void CEditor::DrawTreeNode(LO* plo, int depth)
{
    const auto itc = m_mpchildren.find(plo);
    const bool fLeaf = itc == m_mpchildren.end() || depth > 12;
    char label[200];
    const OBJTYPEINFO& ti = InfoOfType(TypeOfLo(plo));
    std::snprintf(label, sizeof(label), "%c  %s  (%s %d)##%p", ti.icon, NameOfObject(plo).c_str(), SzClass(plo->Cid()), plo->oid, static_cast<void*>(plo));
    ImGuiTreeNodeFlags fl = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth;
    if (fLeaf) fl |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
    if (FSelected(plo)) fl |= ImGuiTreeNodeFlags_Selected;
    ImGui::PushStyleColor(ImGuiCol_Text, st::vec(FHidden(plo) ? st::muted : st::text));
    // the selection's ancestors opened (a pick in the view)
    if (m_fScrollTree && m_plSel)
        for (LO* p = m_plSel->paloParent; p; p = p->paloParent)
            if (p == plo) ImGui::SetNextItemOpen(true);
    const bool fOpen = ImGui::TreeNodeEx(label, fl);
    ImGui::PopStyleColor();
    if (plo == m_plSel && m_fScrollTree) { ImGui::SetScrollHereY(0.4f); m_fScrollTree = false; }
    if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen())
    {
        SelectSceneRow(plo);
    }
    OutlinerContextMenu(plo);
    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) { SelectOnly(SceneModelOwner(plo)); FrameSelected(); }
    if (fOpen && !fLeaf)
    {
        for (LO* pc : itc->second) DrawTreeNode(pc, depth + 1);
        ImGui::TreePop();
    }
}

// the outliner's "By group" view: the world's groups, each object's hierarchy
void CEditor::DrawTree()
{
    const std::string filter = m_filter;
    if (!filter.empty())
    {
        std::string lower = filter;
        for (char& c : lower) c = char(std::tolower(static_cast<unsigned char>(c)));
        int n = 0;
        for (const auto& up : m_psw->aploAll)
        {
            LO* plo = up.get();
            std::string name = SzClass(plo->Cid());
            for (char& c : name) c = char(std::tolower(static_cast<unsigned char>(c)));
            if (name.find(lower) == std::string::npos && std::to_string(plo->oid) != filter) continue;
            char label[128];
            std::snprintf(label, sizeof(label), "%s  %d##f%p", SzClass(plo->Cid()), plo->oid, static_cast<void*>(plo));
            if (ImGui::Selectable(label, plo == m_plSel)) m_plSel = plo;
            if (++n >= 500) { ImGui::TextDisabled("%s", T("(first 500)")); break; }
        }
    }
    else
        for (const auto& [igrp, aplo] : m_mpgroupRoots)
        {
            const std::string name = igrp >= 0 && igrp < int(m_index.groups.size()) ? m_index.groups[igrp].name : std::string("(world)");
            char label[160];
            std::snprintf(label, sizeof(label), "%s%s  (%zu)##g%d", name.c_str(), igrp >= 0 && igrp < int(m_index.groups.size()) && m_index.groups[igrp].level ? "  [level]" : "", aplo.size(), igrp);
            bool fOpenSel = false;
            if (m_fScrollTree && m_plSel)
            {
                LO* r = m_plSel;
                while (r->paloParent) r = r->paloParent;
                fOpenSel = r->igrp == igrp;
            }
            if (fOpenSel) ImGui::SetNextItemOpen(true);
            ImGui::PushStyleColor(ImGuiCol_Text, st::vec(st::text2));
            const bool fOpen = ImGui::TreeNodeEx(label, ImGuiTreeNodeFlags_SpanAvailWidth);
            ImGui::PopStyleColor();
            if (fOpen)
            {
                for (LO* plo : aplo) DrawTreeNode(plo, 0);
                ImGui::TreePop();
            }
        }
}

void CEditor::DrawInspector()
{
    const ImVec2 size = ImGui::GetIO().DisplaySize;
    const bool sdk = m_eo.sdkParentWindow != 0;
    const float top = ImGui::GetFrameHeight();
    const st::forge::Pane& pane = m_forgeLayout.inspector;
    const float w = m_fLibraryRun ? pane.size().x : st::sidePanelWidth(size.x, sdk);
    const uint32_t accentText = sdk ? st::forge::accentHover : st::cta;
    const uint32_t quietText = sdk ? st::forge::muted : st::muted;
    const float y = top + 6 + (size.y - top - 36) * 0.5f + 6;
    ImGui::SetNextWindowPos(m_fLibraryRun ? pane.min : ImVec2(size.x - w - 6, y), ImGuiCond_Always);
    ImGui::SetNextWindowSize(m_fLibraryRun ? pane.size() : ImVec2(w, size.y - y - 36), ImGuiCond_Always);
    if (m_fLibraryRun) ImGui::SetNextWindowBgAlpha(1.0f);
    ImGui::Begin(TL(m_fLibraryRun ? "Inspector" : "Properties", "inspector").c_str(), nullptr,
                 ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse
#if EDGAME_SLY3
                 | (m_fLibraryRun ? ImGuiWindowFlags_NoTitleBar : 0)
#endif
    );
    LO* plo = m_plSel;
    if (!plo)
    {
#if EDGAME_SLY3
        if (m_fLibraryRun)
        {
            ImGui::TextColored(st::vec(st::forge::accent), "%s", "Inspector");
            ImGui::Separator();
            ImGui::Spacing();
            ImGui::TextUnformatted(m_index.entry.name.c_str());
            ImGui::TextDisabled("%d %s",int(m_psw->aploAll.size()),EnvText("objecten","objects"));
            ImGui::Spacing();
            ImGui::TextWrapped("%s", EnvText("Kies een object in de wereld of de scèneboom om het hier te bewerken.",
                "Select an object in the world or the scene tree to edit its properties."));
            ImGui::Spacing();
            ImGui::Separator();
            ImGui::Spacing();
            auto hint = [](const char* key,const char* text) {
                ImGui::TextColored(st::vec(st::forge::accentHover),"%s",key);
                ImGui::SameLine(120);
                ImGui::TextWrapped("%s",text);
            };
            hint("Q  W  E  R",EnvText("Gereedschap","Edit tools"));
            hint("F",EnvText("Selectie in beeld","Frame selection"));
            hint("N",EnvText("Inventaris","Inventory"));
            hint("Ctrl + D",EnvText("Dupliceren","Duplicate"));
            if (m_top.active)
            {
                hint(EnvText("Wiel","Wheel"),EnvText("Zoomen","Zoom"));
                hint(EnvText("Rechts slepen","Right-drag"),EnvText("Verschuiven","Pan"));
                hint(EnvText("Alt + wiel","Alt + wheel"),EnvText("Laag onder cursor","Layer at cursor"));
                hint("Home",EnvText("Hele kaart","Fit map"));
                hint("Num 7",EnvText("Terug naar 3D","Back to 3D"));
            }
            else
            {
                hint("WASD + RMB",EnvText("Rondvliegen","Fly camera"));
                hint("Num 7",EnvText("Bovenaanzicht","Top view"));
            }
            hint("F5",EnvText("Spelen","Play"));
            ImGui::End();
            return;
        }
#endif
        ImGui::TextWrapped("%s", T("Click an object in the view or the outliner (Ctrl+click: several, drag in empty space with the select tool (Q): a box). Right mouse + WASD / Q / E flies; the wheel sets the speed; F frames the selection."));
        ImGui::End();
        return;
    }
#if EDGAME_SLY3
    if (m_fLibraryRun)
    {
        DrawSceneDetails(plo);
        ImGui::End();
        return;
    }
#endif
    // several selected: what they are, and what can be done to all of them
    if (m_asel.size() > 1)
    {
        std::map<int, int> mpType;
        for (LO* p : m_asel) ++mpType[TypeOfLo(p)];
        ImGui::PushStyleColor(ImGuiCol_Text, st::vec(accentText));
        ImGui::Text("%zu %s", m_asel.size(), T("objects selected"));
        ImGui::PopStyleColor();
        std::string types;
        for (const auto& [ot, n] : mpType) types += (types.empty() ? "" : ", ") + std::to_string(n) + " " + T(InfoOfType(OBJTYPE(ot)).plural);
        ImGui::TextWrapped("%s", types.c_str());
        static float s_off[3] = {0, 0, 0};
        // (the button keeps its words whole in every language: the field takes what is left)
        const float wButton = ImGui::CalcTextSize(T("Move all")).x + ImGui::GetStyle().FramePadding.x * 2.0f;
        const bool stackMove = sdk && w < 260.0f;
        ImGui::SetNextItemWidth(-((stackMove ? 0.0f : wButton) + ImGui::CalcTextSize(T("Offset")).x + 24.0f));
        ImGui::InputFloat3(T("Offset"), s_off, "%.1f");
        if (!stackMove) ImGui::SameLine();
        if (ImGui::Button(T("Move all")))
        {
#if EDGAME_SLY3
            ArrangeSelection(Arrangement::Move, 0, {s_off[0],s_off[1],s_off[2]});
#else
            const std::vector<PLACE> apl = PlacesOfSelection();
            m_proj.begin(std::string(T("Move")) + " " + std::to_string(apl.size()) + " " + T("objects"));
            for (const PLACE& q : apl)
            {
                glm::mat4 wq = MatWorld(q.ploLive);
                wq[3] += glm::vec4(s_off[0], s_off[1], s_off[2], 0.0f);
                SetPlaceWorld(q, wq);
                FRecordPlace(q, "");
            }
            m_proj.end();
#endif
        }
        const auto nextAction = [sdk](const char* label) {
            const ImGuiStyle& style = ImGui::GetStyle();
            const float edge = ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x;
            const float expected = ImGui::GetItemRectMax().x + style.ItemSpacing.x + ImGui::CalcTextSize(label).x + 2.0f * style.FramePadding.x;
            if (!sdk || expected <= edge) ImGui::SameLine();
        };
        if (ImGui::Button(T("Duplicate"))) DuplicateSelection();
        nextAction(T("Hide"));
        if (ImGui::Button(T("Hide"))) HideSelection(true);
        nextAction(T("Isolate"));
        if (ImGui::Button(T("Isolate"))) IsolateSelection();
        nextAction(T("Delete"));
        ImGui::PushStyleColor(ImGuiCol_Button, st::vec(st::danger, 0.75f));
        if (ImGui::Button(T("Delete"))) DeleteSelection();
        ImGui::PopStyleColor();
#if EDGAME_SLY3
        DrawArrangement();
#endif
        ImGui::SeparatorText(T("Primary (the last clicked)"));
    }
    const auto ito = m_mpobj.find(plo);
    const EDOBJ* po = ito == m_mpobj.end() ? nullptr : &ito->second;
    {
        // the header: its type's icon, its name, its type, class and oid
        const OBJTYPEINFO& ti = InfoOfType(TypeOfLo(plo));
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 p0 = ImGui::GetCursorScreenPos();
        const float hIcon = ImGui::GetTextLineHeight() * 2.0f + 4;
        dl->AddRectFilled(p0, ImVec2(p0.x + hIcon, p0.y + hIcon), st::u32(ti.rgb, 0.9f), 6.0f);
        const char icon[2] = {ti.icon, 0};
        const ImVec2 ts = ImGui::CalcTextSize(icon);
        dl->AddText(ImGui::GetFont(), ImGui::GetFontSize() * 1.6f, ImVec2(p0.x + hIcon * 0.5f - ts.x * 0.8f, p0.y + hIcon * 0.5f - ts.y * 0.8f), st::u32(0x0A0F1C), icon);
        ImGui::SetCursorScreenPos(ImVec2(p0.x + hIcon + 10, p0.y));
        ImGui::BeginGroup();
        ImGui::PushStyleColor(ImGuiCol_Text, st::vec(accentText));
        if (sdk) ImGui::TextWrapped("%s", NameOfObject(plo).c_str());
        else ImGui::TextUnformatted(NameOfObject(plo).c_str());
        ImGui::PopStyleColor();
        if (sdk)
        {
            ImGui::PushStyleColor(ImGuiCol_Text, st::vec(quietText));
            ImGui::TextWrapped("%s · %s (0x%X) · OID %d", T(ti.name), ClassFriendlyName(plo->Cid()), plo->Cid(), plo->oid);
            ImGui::PopStyleColor();
        }
        else ImGui::TextColored(st::vec(quietText), "%s  -  %s (%s 0x%X)  -  oid %d", T(ti.name), ClassFriendlyName(plo->Cid()), SzClass(plo->Cid()), plo->Cid(), plo->oid);
        ImGui::EndGroup();
        const float headerBottom = sdk ? std::max(p0.y + hIcon, ImGui::GetItemRectMax().y) : p0.y + hIcon;
        ImGui::SetCursorScreenPos(ImVec2(p0.x, headerBottom + 6));
    }
    // a job / task: played from there; a camera: what it shows (the preview panel)
    if (const int oidTask = TaskToPlay(plo); oidTask > 0)
    {
        ImGui::PushStyleColor(ImGuiCol_Button, st::vec(sdk ? st::forge::play : st::cta));
        ImGui::PushStyleColor(ImGuiCol_Text, st::vec(sdk ? st::forge::text : st::ctaText));
        if (ImGui::Button(TypeOfLo(plo) == OT_Job ? T("Play this job") : T("Play from this task"))) PlayTestAt(oidTask, nullptr, 0.0f);
        ImGui::PopStyleColor(2);
        EdTip(T("Starts the game with the project loaded, this job started at this task (saved first)"));
    }
    if (ImGui::BeginTable("info", 2, ImGuiTableFlags_SizingStretchProp))
    {
        auto row = [quietText](const char* k, const std::string& v) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextColored(st::vec(quietText), "%s", k);
            ImGui::TableNextColumn();
            ImGui::TextWrapped("%s", v.c_str());
        };
        std::string group = plo->igrp >= 0 && plo->igrp < int(m_index.groups.size()) ? m_index.groups[plo->igrp].name : std::string("-");
        row(T("Group"), group);
        if (const GAMEAREA ga = AreaOfLo(plo); ga != GA_None) row(T("Area"), T(SzArea(ga)));
        row(T("Parent"), plo->paloParent ? NameOfObject(plo->paloParent) : std::string(T("(none)")));
        LO* ptop = PloTopLevel(plo);
        row(T("Record"), ptop ? (ptop == plo ? std::string(T("top-level in")) + " " : std::string(T("inside")) + " " + std::to_string(ptop->oid) + ", ") +
                                 m_mpobj[ptop].relRecord.substr(m_mpobj[ptop].relRecord.find("/World/") + 1)
                           : std::string(T("made at run time (not stored)")));
        ImGui::EndTable();
    }
    PLACE pl;
    if (FPlace(plo, pl))
    {
        if (pl.fProxy)
        {
            const std::string grp = pl.ploLive->igrp >= 0 && pl.ploLive->igrp < int(m_index.groups.size()) ? m_index.groups[pl.ploLive->igrp].name : std::string("?");
            ImGui::SeparatorText(T("Placement (instance)"));
            ImGui::TextColored(st::vec(st::muted), T("An instance of %s, placed by proxy %d"), grp.c_str(), pl.oidProxy);
        }
        else ImGui::SeparatorText(pl.ploLive == plo ? T("Transform (local)") : T("Transform"));
        const glm::mat4 m = MatPlace(pl);
        glm::vec3 pos(m[3]);
        glm::vec3 sc(glm::length(glm::vec3(m[0])), glm::length(glm::vec3(m[1])), glm::length(glm::vec3(m[2])));
        glm::mat3 r(glm::vec3(m[0]) / std::max(sc.x, 1e-6f), glm::vec3(m[1]) / std::max(sc.y, 1e-6f), glm::vec3(m[2]) / std::max(sc.z, 1e-6f));
        float ex, ey, ez;
        glm::extractEulerAngleZYX(glm::mat4(r), ez, ey, ex);
        glm::vec3 eul(glm::degrees(ex), glm::degrees(ey), glm::degrees(ez));
        bool fChanged = false, fDone = false;
        const auto transformLabel = [sdk, w](const char* text, const char* id) {
            if (sdk && w < 260.0f)
            {
                ImGui::TextUnformatted(T(text));
                ImGui::SetNextItemWidth(-1.0f);
                return std::string("###") + id;
            }
            ImGui::SetNextItemWidth(-70);
            return TL(text, id);
        };
        fChanged |= ImGui::DragFloat3(transformLabel("Position", "pos").c_str(), glm::value_ptr(pos), 5.0f, 0, 0, "%.1f");
        fDone |= ImGui::IsItemDeactivatedAfterEdit();
        fChanged |= ImGui::DragFloat3(transformLabel("Rotation", "rot").c_str(), glm::value_ptr(eul), 0.5f, 0, 0, "%.1f");
        fDone |= ImGui::IsItemDeactivatedAfterEdit();
        fChanged |= ImGui::DragFloat3(transformLabel("Scale", "scale").c_str(), glm::value_ptr(sc), 0.01f, 0.01f, 100.0f, "%.3f");
        fDone |= ImGui::IsItemDeactivatedAfterEdit();
        if (fChanged)
        {
            glm::mat4 mNew = glm::eulerAngleZYX(glm::radians(eul.z), glm::radians(eul.y), glm::radians(eul.x));
            mNew = glm::translate(glm::mat4(1.0f), pos) * mNew * glm::scale(glm::mat4(1.0f), glm::max(sc, glm::vec3(0.001f)));
            SetPlace(pl, mNew);
        }
        if (fDone) FRecordPlace(pl, "Edit transform of " + std::string(SzClass(pl.ploLive->Cid())) + " " + std::to_string(pl.fProxy ? pl.oidProxy : pl.ploLive->oid));
        const glm::vec3 pw = PosWorld(plo);
        ImGui::TextColored(st::vec(st::muted), T("World position  %.1f, %.1f, %.1f"), pw.x, pw.y, pw.z);
    }
    else if (FHasMatrix(plo))
    {
        ImGui::SeparatorText(T("Transform"));
        const glm::vec3 pw = PosWorld(plo);
        ImGui::TextColored(st::vec(st::muted), T("World position  %.1f, %.1f, %.1f"), pw.x, pw.y, pw.z);
        ImGui::TextColored(st::vec(st::danger), "%s", T("Placed at run time: not stored in the world file."));
    }
    DrawBrushProperties(plo);
    DrawGuardSection(plo);
    DrawBuildSection(plo);
#if EDFEAT_CURVES
    if (po && po->ipath >= 0) DrawPathInspector(plo);
#endif
#if EDFEAT_MISSIONS
    if (plo->Cid() == EDCID(0x85))
    {
        TASKLINKS tl;
        if (FTaskLinks(plo, tl))
        {
            ImGui::SeparatorText(T("Task links"));
            std::string pre, post;
            for (int o : tl.aoidPre) pre += (pre.empty() ? "" : ", ") + std::to_string(o);
            for (int o : tl.aoidPost) post += (post.empty() ? "" : ", ") + std::to_string(o);
            ImGui::TextColored(st::vec(st::muted), T("after: %s   next: %s  (edit in Missions)"), pre.empty() ? "-" : pre.c_str(), post.empty() ? "-" : post.c_str());
        }
    }
#endif
#if EDFEAT_MODELS
    DrawModelSection(plo);
#endif
    if (ImGui::CollapsingHeader(TL("When it exists", "exists").c_str(), ImGuiTreeNodeFlags_DefaultOpen)) DrawExistence(plo, po);
#if EDFEAT_OPTIONS
    DrawLinks(plo, po);
    ImGui::SeparatorText(T("Options"));
    DrawOptions(plo, po);
#endif
    // (what this game's editor does not edit yet: the counts, read only)
    if (!EDFEAT_CURVES || !EDFEAT_MODELS || !EDFEAT_OPTIONS)
        if (po && ((!EDFEAT_CURVES && po->ipath >= 0) || (!EDFEAT_MODELS && po->iglobset >= 0) || !EDFEAT_OPTIONS))
        {
            ImGui::SeparatorText(T("Recorded"));
            if (!EDFEAT_OPTIONS) ImGui::TextColored(st::vec(st::muted), "%zu options, %zu option lists", po->aiopt.size(), po->aiarr.size());
            ImGui::PushStyleColor(ImGuiCol_Text, st::vec(st::muted));
            if (!EDFEAT_CURVES && po->ipath >= 0) ImGui::TextWrapped("A curve (%s: its editing comes later).", EDGAME_NAME);
            if (!EDFEAT_MODELS && po->iglobset >= 0) ImGui::TextWrapped("A model%s (%s: model and texture editing come later).", po->isoes >= 0 ? " with collision" : "", EDGAME_NAME);
            ImGui::PopStyleColor();
        }
    ImGui::Spacing();
#if EDFEAT_STRUCT
    if (ImGui::Button(T("Duplicate"))) Duplicate();
    ImGui::SameLine();
    ImGui::PushStyleColor(ImGuiCol_Button, st::vec(st::danger, 0.75f));
    if (ImGui::Button(T("Delete"))) Delete();
    ImGui::PopStyleColor();
    ImGui::SameLine();
#endif
    if (ImGui::Button(T("Frame"))) FrameSelected();
    if (EDFEAT_STRUCT && (pl.fProxy || FPlace(plo, pl)))
        if (pl.fProxy)
        {
            ImGui::SameLine();
            if (ImGui::Button(T("Make unique")))
            {
                std::string error;
                if (!FMakeUnique(plo, error)) Status(std::string(T("make unique")) + ": " + error);
            }
        }
    ImGui::End();
}

#if EDGAME_SLY3
#include "editor_scene_context.inc"
#endif

void CEditor::DrawWorldPanel()
{
#if EDGAME_SLY3
    if (m_fLibraryRun)
    {
        const int panel = m_tab ? m_tab : m_tabCur;
        if (!m_fDockOpen) { m_paletteDrag = m_prefabDrag = -1; return; }
        if (panel == 6 || panel == 12 || panel == 14 || panel == 15 || panel == 16 || panel == 17)
        {
            if (m_tab==14 && !m_plSel && m_atmosphere.water && m_atmosphere.waterOid)
            {
                if (!m_atmosphere.waterAreas.empty() && !m_waterSurfaces.empty()) SelectAllWater(m_waterSurfaces.front());
                else if (auto* saved=PwaterOwned(m_atmosphere.waterOid,m_atmosphere.waterGroup)) SelectOnly(saved);
            }
            m_tabCur = panel; m_tab = 0;
            const auto& pane = m_forgeLayout.tools;
            ImGui::SetNextWindowPos(pane.min);
            ImGui::SetNextWindowSize(pane.size());
            ImGui::SetNextWindowBgAlpha(.97f);
            const char* heading = panel == 16 ? EnvText("Lucht en maan","Sky and moon") :
                panel == 17 ? EnvText("Mist","Fog") : panel == 15 ? T("Level prefabs") : panel == 6 ? T("Place objects") : panel == 12 ? T("Lighting") : T("Water");
            bool open = true;
            const auto flags = ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse
                | (panel == 6 ? ImGuiWindowFlags_NoTitleBar : 0);
            if (ImGui::Begin(TL(heading,"scenePalette").c_str(), &open, flags))
            {
                if (panel == 6) DrawScenePalette();
                else if (panel == 15) DrawPrefabPalette();
                else if (panel == 12) DrawLightingTab();
                else if (panel==16 || panel==17) DrawEnvironment(panel);
                else DrawWaterTab();
            }
            ImGui::End();
            if (!open && panel != 6) { m_tab = 6; m_fDockOpen = true; }
            else if (!open) m_fDockOpen = false;
            if (!open || panel != 6) m_paletteDrag = -1;
            if (!open || panel != 15) m_prefabDrag = -1;
            return;
        }
    }
#else
    if (m_fLibraryRun && m_fLibraryViewOnly) return;
#endif
    const ImVec2 size = ImGui::GetIO().DisplaySize;
    const bool sdk = m_eo.sdkParentWindow != 0;
    const float top = ImGui::GetFrameHeight();
    const float wRight = st::sidePanelWidth(size.x, sdk);
    const float x = sdk ? 58.0f : 64.0f;
    const float w = std::min(1600.0f, std::max(sdk ? 80.0f : 300.0f, size.x - wRight - 12 - x - 6));
    if (!m_fDockOpen)
    {
        if (m_fLibraryRun) return;    // The WPF world toolbar is the SDK's single entry point for these tools.
        ImGui::SetNextWindowPos(ImVec2(x, size.y - 36 - 34), ImGuiCond_Always);
        ImGui::Begin("##dockclosed", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground);
        if (ImGui::SmallButton(T(sdk ? "World" : "Show the bottom panel"))) { m_fDockOpen = true; SaveViewState(); }
        if (sdk) EdTip(T("Show the bottom panel"));
        ImGui::End();
        return;
    }
    const float h = st::bottomPanelHeight(size.y - top, m_tabCur == 3 || m_tabCur == 5 || m_tabCur == 10, sdk);
    const float y = size.y - 36 - h;
    const st::forge::Pane& pane = m_forgeLayout.tools;
    ImGui::SetNextWindowPos(m_fLibraryRun ? pane.min : ImVec2(x, y), ImGuiCond_Always);
    ImGui::SetNextWindowSize(m_fLibraryRun ? pane.size() : ImVec2(w, h), ImGuiCond_Always);
    if (m_fLibraryRun) ImGui::SetNextWindowBgAlpha(1.0f);
    bool fOpen = true;
    ImGui::Begin(TL(m_fLibraryRun ? "World tools" : "World", "world").c_str(), &fOpen, ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse);
    if (!fOpen) { m_fDockOpen = false; SaveViewState(); }
    if (ImGui::BeginTabBar("worldtabs", ImGuiTabBarFlags_FittingPolicyScroll))
    {
        auto tab = [&](const char* name, int i) {
            const std::string stableName = m_fLibraryRun ? std::string(name) + "###world-tab-" + std::to_string(i) : std::string{};
            if (m_fLibraryRun) name = stableName.c_str();
            const bool f = ImGui::BeginTabItem(name, nullptr, m_tab == i ? ImGuiTabItemFlags_SetSelected : 0);
            if (f) m_tabCur = i;
            return f;
        };
#if EDFEAT_MISSIONS
        if (!m_fLibraryRun && tab(T("Missions"), 1)) { DrawMissions(); ImGui::EndTabItem(); }
        if (tab(T("States"), 10)) { DrawStates(); ImGui::EndTabItem(); }
        if (tab(T("Level"), 11)) { DrawLevelTab(); ImGui::EndTabItem(); }
#endif
        if (tab(T("Assets"), 9)) { DrawAssets(); ImGui::EndTabItem(); }
        if (tab(T("Lighting"), 12)) { DrawLightingTab(); ImGui::EndTabItem(); }
#if EDGAME_SLY3
        if (tab(T("Water"), 14)) { DrawWaterTab(); ImGui::EndTabItem(); }
#endif
        if (tab(T("Sound"), 13)) { DrawSoundTab(); ImGui::EndTabItem(); }
#if EDFEAT_STRUCT
        if (tab(T("Create"), 6)) { if (!m_fLibraryRun) DrawBrushTools(); DrawBuildPalette(); ImGui::SeparatorText(T("Copies of the world's objects")); DrawCreate(); if (m_dockScroll >= 0) { ImGui::SetScrollY(m_dockScroll); m_dockScroll = -1; } ImGui::EndTabItem(); }
#endif
#if EDFEAT_OPTIONS
        if (tab(T("Areas"), 7))
        {
            // the gameplay areas: the objects of each, by class
            for (int ga = 1; ga < GA_Max; ++ga)
            {
                std::vector<LO*> a;
                for (const auto& up : m_psw->aploAll)
                    if (AreaOfLo(up.get()) == ga) a.push_back(up.get());
                char label[96];
                std::snprintf(label, sizeof(label), "%s  (%zu)##ga%d", SzArea(GAMEAREA(ga)), a.size(), ga);
                if (m_plSel && AreaOfLo(m_plSel) == ga) ImGui::SetNextItemOpen(true, ImGuiCond_Appearing);   // (the selection's area)
                if (!ImGui::TreeNode(label)) continue;
                int n = 0;
                for (LO* plo : a)
                {
                    char l2[96];
                    std::snprintf(l2, sizeof(l2), "%s##a%p", StrLo(plo).c_str(), static_cast<void*>(plo));
                    if (ImGui::Selectable(l2, plo == m_plSel)) { Select(plo); FrameSelected(); }
                    if (++n >= 300) { ImGui::TextDisabled("%s", T("(first 300)")); break; }
                }
                ImGui::TreePop();
            }
            ImGui::EndTabItem();
        }
#endif
#if EDFEAT_MODELS
        if (tab(T("Models"), 8)) { DrawModels(); ImGui::EndTabItem(); }
#endif
#if EDFEAT_SCRIPTS
        if (!m_fLibraryRun && tab(T("Scripts"), 3)) { DrawScripts(); ImGui::EndTabItem(); }
#endif
#if EDFEAT_DIALOGUE
        if (tab(T("Dialogue"), 5)) { DrawDialogue(); ImGui::EndTabItem(); }
#endif
        if (tab(T("Text"), 2))
        {
            ImGui::TextColored(st::vec(st::muted), T("%zu strings (%s)"), m_atext.size(), m_textLanguage.c_str());
            ImGui::BeginChild("text");
            for (const ce::TextString& t : m_atext) ImGui::TextWrapped("%5d  %s", t.id, t.text.c_str());
            ImGui::EndChild();
            ImGui::EndTabItem();
        }
        if (tab(T("History"), 4))
        {
            const auto& ah = m_proj.history();
            for (std::size_t i = 0; i < ah.size(); ++i) ImGui::BulletText("%s%s", ah[i].label.c_str(), ah[i].structural ? "  *" : "");
            const auto& ar = m_proj.redoHistory();
            for (auto it = ar.rbegin(); it != ar.rend(); ++it) ImGui::TextDisabled("   (%s) %s", T("undone"), it->label.c_str());
            if (ah.empty() && ar.empty()) ImGui::TextDisabled("%s", T("(no edits yet)"));
            ImGui::TextColored(st::vec(st::muted), "%s", T("Kept with the project when it is saved."));
            ImGui::Separator();
            if (ImGui::SmallButton(T("Check references now")))
            {
                m_aproblem = Validate();
                Status(ProblemSummary());
            }
            for (const PROBLEM& p : m_aproblem) ImGui::TextColored(st::vec(st::danger), "%s", p.text.c_str());
            ImGui::TextColored(st::vec(st::muted), "%s", T("Changed parts:"));
            for (const std::string& rel : m_proj.changedParts()) ImGui::TextWrapped("%s", rel.substr(rel.find("/World/") + 1).c_str());
            ImGui::EndTabItem();
        }
        m_tab = 0;
        ImGui::EndTabBar();
    }
    ImGui::End();
}

void CEditor::Screenshot(const std::string& path)
{
    int w = 0, h = 0;
    glfwGetFramebufferSize(g_gl.window, &w, &h);
    std::vector<uint8_t> ab(std::size_t(w) * std::size_t(h) * 4), flip(ab.size());
    glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, ab.data());
    const std::size_t row = std::size_t(w) * 4;
    for (int y = 0; y < h; ++y) std::memcpy(flip.data() + std::size_t(y) * row, ab.data() + std::size_t(h - 1 - y) * row, row);
    for (std::size_t i = 3; i < flip.size(); i += 4) flip[i] = 255;
    if (stbi_write_png(path.c_str(), w, h, 4, flip.data(), int(row)))
    {
        if (m_fScripted) std::printf("editor wrote %s\n", path.c_str());
        else Status(std::string(T("wrote")) + " " + path);
    }
    else Status(std::string(T("could not write")) + " " + path);
}

// --editor-do: one step per frame once the world shows (tools/editorshots.sh)
bool CEditor::FRunScript()
{
    if (m_iscript >= m_ascript.size()) { m_fScripted = false; return false; }
    m_fScripted = true;
    if (m_waitScript > 0) { --m_waitScript; return true; }
    const SCRIPTCMD c = m_ascript[m_iscript++];
    m_waitScript = 1;
#if EDGAME_SLY3
    if (m_fLibraryRun && TopScript(c)) return true;
    if (m_fLibraryRun && m_fScripted && c.verb=="sdkf5" && (c.arg=="down" || c.arg=="up"))
    {
        ImGui::GetIO().AddKeyEvent(ImGuiKey_F5,c.arg=="down");
        return true;
    }
#endif
    auto floats = [](const std::string& s, float* a, int n) {
        std::stringstream ss(s);
        std::string t;
        int i = 0;
        while (i < n && std::getline(ss, t, ',')) a[i++] = float(std::atof(t.c_str()));
        return i;
    };
    if (c.verb == "select")
    {
        const int oid = std::atoi(c.arg.c_str());
        LO* p = nullptr;
        for (const auto& up : m_psw->aploAll)
            if (up->oid == oid && (!p || (FHasMatrix(up.get()) && !FHasMatrix(p)))) p = up.get();
        // (a proxy's oid: the instance it places)
        if (!p)
            for (const auto& up : m_psw->aploAll)
                if (!up->paloParent && up->oidInstance == oid) { p = up.get(); break; }
        Select(p);
        if (!p) Status("select: no object " + c.arg);
        else std::printf("editor: select %s oid %d (instance of %d)\n", SzClass(p->Cid()), p->oid, p->oidInstance);
    }
    else if (c.verb == "selectgroup")
    {
        LO* p = nullptr;
        for (const auto& [igrp, aplo] : m_mpgroupRoots)
            if (igrp >= 0 && igrp < int(m_index.groups.size()) && m_index.groups[igrp].name == c.arg)
                for (LO* plo : aplo)
                {
                    PLACE pl;
                    if (!p && FPlace(plo, pl) && glm::length(PosWorld(plo)) > 1.0f) p = plo;
                }
        Select(p);
        if (!p) Status("selectgroup: no placed object in " + c.arg);
    }
    else if (c.verb == "dumpgroup")
    {
        for (const auto& [igrp, aplo] : m_mpgroupRoots)
            if (igrp >= 0 && igrp < int(m_index.groups.size()) && m_index.groups[igrp].name == c.arg)
                for (LO* plo : aplo)
                {
                    const auto it = m_mpobj.find(plo);
                    const glm::vec3 p = FHasMatrix(plo) ? PosWorld(plo) : glm::vec3(0.0f);
                    std::printf("editor: group %s: %s oid %d inst %d rec %d imat %d top %d at %.0f %.0f %.0f\n", c.arg.c_str(), SzClass(plo->Cid()), plo->oid, plo->oidInstance,
                                it == m_mpobj.end() ? -1 : it->second.iobjrec, it == m_mpobj.end() ? -1 : it->second.imat, PloTopLevel(plo) != nullptr, p.x, p.y, p.z);
                }
        int nrec[3] = {};
        for (const EDITOBJREC& r : m_rec.aobj) ++nrec[r.depth == 0 ? 0 : r.plo ? 1 : 2];
        std::printf("editor: records: %d top-level, %d inside, %d without object; %zu fields\n", nrec[0], nrec[1], nrec[2], m_rec.afield.size());
    }
    else if (c.verb == "classes")   // classes: every class in the world (count, base chain, model / matrix counts, a few oids, options)
    {
        std::map<int, std::vector<LO*>> mp;
        for (const auto& up : m_psw->aploAll) mp[up->Cid()].push_back(up.get());
        for (const auto& [cid, a] : mp)
        {
            std::string chain;
            for (int b = g_acls[cid].cidBase; b > 0 && b < CID_Max; b = g_acls[b].cidBase) chain += std::string(" < ") + SzClass(b);
            int cModel = 0, cMat = 0;
            std::map<int, int> mpopt;
            for (LO* plo : a)
            {
                cModel += FIsLoDerivedFrom(plo, EDCID(0x30)) && static_cast<ALO*>(plo)->pglobset != nullptr;
                cMat += FHasMatrix(plo);
                if (const auto it = m_mpobj.find(plo); it != m_mpobj.end())
                    for (int i : it->second.aiopt) ++mpopt[m_rec.afield[std::size_t(i)].eopid];
            }
            std::string ex, opts;
            for (std::size_t i = 0; i < a.size() && i < 4; ++i) ex += " " + std::to_string(a[i]->oid);
            for (const auto& [e, n] : mpopt) opts += " " + std::to_string(e) + "x" + std::to_string(n);
            std::printf("editor: class 0x%02X %s%s: %zu (model %d, matrix %d) oids%s opts%s\n", cid, SzClass(cid), chain.c_str(), a.size(), cModel, cMat, ex.c_str(), opts.c_str());
        }
    }
    // ---- editor 2: types, visibility, the selection of several, snapping, copy / paste
    else if (c.verb == "types")   // types: the objects per type (shown / all) and a few names
    {
        std::map<int, std::vector<LO*>> mp;
        for (const auto& up : m_psw->aploAll) mp[TypeOfLo(up.get())].push_back(up.get());
        for (const auto& [ot, a] : mp)
        {
            int cShown = 0;
            std::string ex;
            std::set<std::string> setNames;
            for (LO* p : a)
            {
                cShown += !FHidden(p);
                if (setNames.size() < 4 && setNames.insert(NameOfObject(p)).second) ex += (ex.empty() ? "" : ", ") + NameOfObject(p);
            }
            std::printf("editor: type %s (%s): %zu, %d shown: %s\n", InfoOfType(OBJTYPE(ot)).name, SzVisGroup(InfoOfType(OBJTYPE(ot)).vg), a.size(), cShown, ex.c_str());
        }
    }
    else if (c.verb == "selecttype" || c.verb == "addtype")   // selecttype:TYPE (its English name or plural)
    {
        int ot = -1;
        for (int i = 0; i < OT_Max; ++i)
            if (c.arg == InfoOfType(OBJTYPE(i)).name || c.arg == InfoOfType(OBJTYPE(i)).plural) ot = i;
        if (ot < 0) Status("selecttype: no type " + c.arg);
        else SelectWhere([this, ot](LO* p) { return TypeOfLo(p) == ot && FSelectable(p); }, c.verb == "addtype");
    }
    else if (c.verb == "selectadd" || c.verb == "selecttoggle")   // selectadd:OID / selecttoggle:OID (an instance's proxy oid too)
    {
        const int oid = std::atoi(c.arg.c_str());
        LO* p = nullptr;
        for (const auto& up : m_psw->aploAll)
            if (up->oid == oid && (!p || (FHasMatrix(up.get()) && !FHasMatrix(p)))) p = up.get();
        if (!p)
            for (const auto& up : m_psw->aploAll)
                if (!up->paloParent && up->oidInstance == oid) { p = up.get(); break; }
        if (c.verb == "selectadd") AddSelected(p);
        else ToggleSelected(p);
    }
    else if (c.verb == "boxselect")   // boxselect:x0,y0,x1,y1 (window pixels)
    {
        float a[4] = {};
        if (floats(c.arg, a, 4) == 4) BoxSelect(ImVec2(a[0], a[1]), ImVec2(a[2], a[3]), false);
    }
    else if (c.verb == "selprint")   // the selection: name, type, class, oid, position
    {
        std::printf("editor: selection %zu\n", m_asel.size());
        for (LO* p : m_asel)
        {
            const glm::vec3 q = FHasMatrix(p) ? PosWorld(p) : glm::vec3(0.0f);
            std::printf("editor: sel %s | %s | %s %d | %.2f %.2f %.2f\n", NameOfObject(p).c_str(), InfoOfType(TypeOfLo(p)).name, SzClass(p->Cid()), p->oid, q.x, q.y, q.z);
        }
    }
    else if (c.verb == "hide") HideSelection(true);
    else if (c.verb == "isolate") IsolateSelection();
    else if (c.verb == "showall") ShowAll();
    else if (c.verb == "hidetype" || c.verb == "hidegroup")   // hidetype:TYPE / hidegroup:VISGROUP (English names)
    {
        for (int i = 0; i < OT_Max && c.verb == "hidetype"; ++i)
            if (c.arg == InfoOfType(OBJTYPE(i)).name || c.arg == InfoOfType(OBJTYPE(i)).plural) m_afTypeHidden[i] = true;
        for (int i = 0; i < VG_Max && c.verb == "hidegroup"; ++i)
            if (c.arg == SzVisGroup(VISGROUP(i))) m_afVgHidden[i] = true;
        InvalidateVis();
        SaveViewState();
    }
    else if (c.verb == "copy") CopySelection();
    else if (c.verb == "paste") Paste(false);
    else if (c.verb == "pasteinplace") Paste(true);
    else if (c.verb == "dupsel") DuplicateSelection();
    else if (c.verb == "delsel") DeleteSelection();
    else if (c.verb == "grid") { m_gridSize = float(std::atof(c.arg.c_str())); m_fGridSnap = m_gridSize > 0; }
    else if (c.verb == "snap")   // snap:GRID,ANGLE,SCALE (1 on, 0 off)
    {
        float a[3] = {};
        floats(c.arg, a, 3);
        m_fGridSnap = a[0] != 0;
        m_fAngleSnap = a[1] != 0;
        m_fScaleSnap = a[2] != 0;
    }
    else if (c.verb == "movesel" || c.verb == "rotatesel" || c.verb == "scalesel")   // the selection as the gizmo moves it (with the snapping)
    {
        const std::vector<PLACE> apl = PlacesOfSelection();
        if (apl.empty()) { Status(c.verb + ": nothing to move"); return true; }
        float a[3] = {};
        floats(c.arg, a, 3);
        glm::vec3 mid(0.0f);
        for (const PLACE& q : apl) mid += PosWorld(q.ploLive);
        mid /= float(apl.size());
        glm::mat4 D(1.0f);
        if (c.verb == "movesel")
        {
            // as a drag along each world axis in turn: the middle's coordinates onto the grid
            glm::vec3 d(a[0], a[1], a[2]);
            for (int i = 0; i < 3; ++i)
                if (d[i] != 0) d[i] = SnapMove(mid[i] + d[i]) - mid[i];
            D = glm::translate(glm::mat4(1.0f), d);
        }
        else if (c.verb == "rotatesel") D = glm::translate(glm::mat4(1.0f), mid) * glm::rotate(glm::mat4(1.0f), glm::radians(SnapAngle(a[0])), glm::vec3(0, 0, 1)) * glm::translate(glm::mat4(1.0f), -mid);
        else D = glm::translate(glm::mat4(1.0f), mid) * glm::scale(glm::mat4(1.0f), glm::vec3(SnapScale(a[0] > 0 ? a[0] : 1.0f))) * glm::translate(glm::mat4(1.0f), -mid);
        m_proj.begin(c.verb + " " + std::to_string(apl.size()) + " objects");
        for (const PLACE& q : apl)
        {
            SetPlaceWorld(q, D * MatWorld(q.ploLive));
            FRecordPlace(q, "");
        }
        m_proj.end();
    }
    else if (c.verb == "tool") m_tool = std::atoi(c.arg.c_str());
    else if (c.verb == "patrol")   // the selection's patrols in words, and the paths they walk
    {
        for (LO* pg : m_asel)
            if (LO* pl = PatrolOf(pg))
            {
                std::printf("editor: patrol of %s %d at %.0f,%.0f,%.0f: list %d\n", NameOfObject(pg).c_str(), pg->oid, PosWorld(pg).x, PosWorld(pg).y, PosWorld(pg).z, pl->oid);
                for (const std::string& sc : PatrolWords(pg)) std::printf("editor: patrol  %s\n", sc.c_str());
                for (LO* pp : PatrolPaths(pg)) std::printf("editor: patrol path %d\n", pp->oid);
            }
    }
#if EDGAME_SLY3
    else if (c.verb == "environment")
    {
        if (c.arg=="save") SaveAtmosphere();
        else if (c.arg=="reset") m_atmosphere={};
        else if (c.arg=="load") LoadAtmosphere();
        else
        {
            const bool allWater = c.arg=="waterall";
            m_tab = c.arg=="fog" ? 17 : c.arg=="water" || allWater ? 14 : 16;
            m_fDockOpen = true;
            if (c.arg=="water" || allWater) {
                ALO* water=FOwnWater(m_plSel) ? static_cast<ALO*>(m_plSel) : nullptr;
                if (!water && !m_ownedWater.empty()) water=m_ownedWater.front();
                if (!water && !m_waterSurfaces.empty()) water=m_waterSurfaces.front();
                if (SetWaterAnchor(water, allWater) && allWater) SelectAllWater(water);
            }
            if (c.arg=="sky") {
                m_atmosphere.sky=m_atmosphere.clouds=m_atmosphere.moon=true;
                m_atmosphere.moonYaw=std::remainder(m_cam.yaw,360.f);
            }
            if (c.arg=="fog") m_atmosphere.fog=true;
        }
    }
    else if (c.verb == "waterpick" || c.verb == "waterflow") FRunWaterOptionCommand(c);
#endif
    else if (FBuildVerb(c.verb, c.arg)) {}   // (editor_build.inc: the palette's presets, who uses what, pockets, exits)
    else if (c.verb == "build")   // build:CID (Sly 2's class, hex): a copy of a working one in front of the camera (curves laid out)
    {
        const int cid = int(std::strtol(c.arg.c_str(), nullptr, 16));
        const bool fCurve = cid == 0x0A || cid == 0x0B || cid == 0x0C || cid == 0x0D;
        std::string error;
        const int oid = BuildFromPalette(cid, fCurve, error);
        if (!oid) Status("build: " + error);
        else std::printf("editor: built %s oid %d\n", m_plSel ? NameOfObject(m_plSel).c_str() : "?", oid);
    }
    else if (c.verb == "whouses") { for (LO* p : m_asel) std::printf("editor: %s used by: %s\n", NameOfObject(p).c_str(), StrWhoUses(p).c_str()); }
    else if (c.verb == "usedby")   // usedby:CLASS (hex 34 everyone, 35 Sly, 37 Bentley, 36 Murray): the selected use's option 1074
    {
        const int32_t v = int32_t(std::strtol(c.arg.c_str(), nullptr, 16));
        if (m_plSel)
        {
            if (const int ifield = IfieldOption(m_plSel, EDEOPID(1074)); ifield >= 0) FSetOption(ifield, &v, 4, "Who uses");
            else { std::vector<uint8_t> ab(4); std::memcpy(ab.data(), &v, 4); FAddOption(m_plSel, EDEOPID(1074), ab, "Who uses"); }
        }
    }
    else if (c.verb == "allpatrols") m_fAllPatrols = c.arg != "0";
    else if (c.verb == "selectgrouproot")   // selectgrouproot:NAME: the group's first root (placed or not)
    {
        LO* p = nullptr;
        for (const auto& [igrp, aplo] : m_mpgroupRoots)
            if (igrp >= 0 && igrp < int(m_index.groups.size()) && m_index.groups[std::size_t(igrp)].name == c.arg)
                for (LO* plo : aplo)
                    if (!p || (FIsLoDerivedFrom(plo, EDCID(0x30)) && !FIsLoDerivedFrom(p, EDCID(0x30)))) p = plo;
        SelectOnly(p);
        if (!p) Status("selectgrouproot: no group " + c.arg);
    }
    else if (c.verb == "donefile") ce::writeFile(ce::pathOf(c.arg), std::vector<uint8_t>{'1'});
    else if (c.verb == "thumbs") WriteThumbs(c.arg);   // thumbs:DIR: every asset's thumbnail (+ assets.json, done)
    else if (c.verb == "assets")   // the asset browser's list (name, types, instances)
    {
        BuildAssets();
        for (const ASSET& a : m_aasset)
        {
            std::string t;
            for (OBJTYPE ot : a.atype) t += std::string(" ") + InfoOfType(ot).name;
            std::printf("editor: asset %s (%s) used %zu types%s\n", a.name.c_str(), a.group.c_str(), a.aoidProxy.size(), t.c_str());
        }
    }
    else if (c.verb == "placeasset")   // placeasset:GROUP
    {
        if (!m_fAssetsBuilt) BuildAssets();
        for (const ASSET& a : m_aasset)
            if (a.group == c.arg) { PlaceAsset(a); break; }
    }
    else if (c.verb == "otherlevel") LoadOtherLevel(std::atoi(c.arg.c_str()));   // otherlevel:RECORD
    else if (c.verb == "othermake")
    {
        std::error_code ec;
        cane::fs::create_directories(ce::pathOf(AssetsDirOf(m_otherRecord)), ec);
        cane::fs::remove(ce::pathOf(AssetsDirOf(m_otherRecord)) / "done", ec);
        StartOtherLevelEditor(m_otherRecord, "thumbs:" + AssetsDirOf(m_otherRecord) + ";quit");
        m_fOtherPending = true;
    }
    else if (c.verb == "waitother") { if (m_fOtherPending) { m_iscript--; m_waitScript = 10; m_pollFrame = 29; } else std::printf("editor: other level: %zu assets\n", m_aother.size()); }
#if EDFEAT_MODELS
    else if (c.verb == "importother") ImportFromOtherLevel(c.arg);   // importother:GROUP (of otherlevel's level)
    else if (c.verb == "waitimport") { if (!m_importPending.empty()) { m_iscript--; m_waitScript = 10; m_pollFrame = 29; } }   // (until the pending import is done)
#endif
    else if (c.verb == "assettab") { m_tab = 9; m_assetSrc = std::atoi(c.arg.c_str()); }
#if EDFEAT_MODELS
    else if (c.verb == "brush")   // brush:SHAPE:W,D,H[:N[:TEXOID]]: a brush made in front of the camera (SHAPE: block ramp stairs cylinder floor)
    {
        std::stringstream ss(c.arg);
        std::string shape, size, n, tex;
        std::getline(ss, shape, ':');
        std::getline(ss, size, ':');
        std::getline(ss, n, ':');
        std::getline(ss, tex, ':');
        BRUSH b;
        static const char* const s_a[] = {"block", "ramp", "stairs", "cylinder", "floor", "tunnel"};
        for (int i = 0; i < 6; ++i)
            if (shape == s_a[i]) b.shape = i;
        float a[3] = {b.size.x, b.size.y, b.size.z};
        floats(size, a, 3);
        b.size = glm::vec3(a[0], a[1], a[2]);
        if (!n.empty()) b.steps = b.segments = std::atoi(n.c_str());
        if (!tex.empty()) b.texFrom = std::atoi(tex.c_str());
        std::string error;
        const int oid = CreateBrush(b, nullptr, error);
        if (!oid) Status("brush: " + error);
        else std::printf("editor: brush %s oid %d\n", shape.c_str(), oid);
    }
    else if (c.verb == "brushset")   // brushset:W,D,H: the selected brush's size, made again
    {
        BRUSH* pb = PbrushOf(m_plSel);
        float a[3] = {};
        std::string error;
        if (!pb || floats(c.arg, a, 3) != 3) Status("brushset: not a brush");
        else { pb->size = glm::vec3(a[0], a[1], a[2]); if (!FRebuildBrush(*pb, error)) Status("brushset: " + error); }
    }
#endif
    else if (c.verb == "brushes") { for (const BRUSH& b : m_abrush) std::printf("editor: brush oid %d shape %d size %.0f %.0f %.0f\n", b.oid, b.shape, b.size.x, b.size.y, b.size.z); }
    else if (c.verb == "playdry") m_fPlayDry = c.arg != "0";
    else if (c.verb == "playtask") PlayTestAt(std::atoi(c.arg.c_str()), nullptr, 0.0f);   // playtask:OID (a job's oid: its first task)
    else if (c.verb == "playjob") { if (LO* pj = PloOid(std::atoi(c.arg.c_str()), EDCID(0x84))) PlayTestAt(TaskToPlay(pj), nullptr, 0.0f); }
    else if (c.verb == "playhere") PlayFromView();
    else if (c.verb == "playmenu") m_fOpenPlayMenu = true;
    else if (c.verb == "lookthrough") { m_fLookThrough = c.arg != "0"; if (m_fLookThrough) m_camBeforeLook = m_cam; else m_cam = m_camBeforeLook; }
    else if (c.verb == "camview")   // the selected camera's view printed
    {
        CAMERA cv;
        if (FCameraView(m_plSel, cv)) std::printf("editor: camera %d at %.1f %.1f %.1f dir %.3f %.3f %.3f fov %.1f\n", m_plSel->oid, cv.pos.x, cv.pos.y, cv.pos.z, cv.mat[0].x, cv.mat[0].y, cv.mat[0].z, cv.fovY);
        else Status("camview: not a camera");
    }
    else if (c.verb == "camfromview")   // the selected camera object put at the editor's view
    {
        const glm::vec3 d = m_cam.Dir();
        glm::vec3 r = glm::cross(d, glm::vec3(0, 0, 1));
        r = glm::length(r) < 1e-4f ? glm::vec3(1, 0, 0) : glm::normalize(r);
        const glm::mat4 W(glm::vec4(r, 0), glm::vec4(glm::cross(r, d), 0), glm::vec4(-d, 0), glm::vec4(m_cam.pos, 1));
        PLACE pl;
        if (m_plSel && FPlace(m_plSel, pl)) { SetPlaceWorld(pl, W); FRecordPlace(pl, "Camera from the view"); }
    }
    else if (c.verb == "camfov")   // camfov:DEGREES (option 1054, added when the camera has none)
    {
        const float r = glm::radians(float(std::atof(c.arg.c_str())));
        float g = 0;
        if (!m_plSel) return true;
        if (FOptionFloat(m_plSel, EDEOPID(1054), g)) FSetOption(IfieldOption(m_plSel, EDEOPID(1054)), &r, 4, "Field of view");
        else { std::vector<uint8_t> ab(4); std::memcpy(ab.data(), &r, 4); FAddOption(m_plSel, EDEOPID(1054), ab, "Field of view"); }
    }
    else if (c.verb == "outmode") m_outMode = std::atoi(c.arg.c_str());
    else if (c.verb == "outtype")
    {
        m_outType = -1;
        for (int i = 0; i < OT_Max; ++i)
            if (c.arg == InfoOfType(OBJTYPE(i)).name || c.arg == InfoOfType(OBJTYPE(i)).plural) m_outType = i;
    }
    else if (c.verb == "outfilter") std::snprintf(m_outFilter, sizeof(m_outFilter), "%s", c.arg.c_str());
#if EDGAME_SLY3
    else if (c.verb=="outrow" && m_fLibraryRun && m_fScripted)
    {
        // Panel-local x,y and optional hover frames. A negative frame counts up to
        // idle (zero), so a hover never reaches the press/release frames 2 and 8.
        float args[3]{};
        if (floats(c.arg,args,3)>=2)
        {
            const auto& pane=m_forgeLayout.hierarchy;
            const ImVec2 point(pane.min.x+args[0],pane.min.y+args[1]);
            if (pane.contains(point))
            {
                const int hover=int(std::clamp(args[2],0.f,120.f));
                m_gesture={hover ? -hover : 1,false,point,point,false};
                m_waitScript=hover ? std::max(0,hover-6) : 11;
            }
        }
    }
#endif
    else if (c.verb == "dock") m_fDockOpen = c.arg != "0";
#if EDGAME_SLY2
    else if (c.verb == "eopids")   // eopids:A-B: the option descriptors (kind word, flags, field offset, setter, getter)
    {
        int a = 0, b = 0;
        if (std::sscanf(c.arg.c_str(), "%d-%d", &a, &b) == 2)
            for (int e = a; e <= b; ++e)
            {
                const uint32_t va = 0x2AC880u + uint32_t(e) * 0x28u;
                std::printf("editor: eopid %d: w0 %08X grf %08X w2 %08X w3 %08X w4 %08X w5 %08X ib %X set %X w8 %08X get %X\n", e, g_disc.U32Elf(va), g_disc.U32Elf(va + 4),
                            g_disc.U32Elf(va + 8), g_disc.U32Elf(va + 12), g_disc.U32Elf(va + 16), g_disc.U32Elf(va + 20), g_disc.U32Elf(va + 0x18), g_disc.U32Elf(va + 0x1C),
                            g_disc.U32Elf(va + 0x20), g_disc.U32Elf(va + 0x24));
            }
    }
#endif
    else if (c.verb == "find")   // find:CLASS: the placed objects of a class (their oid and position)
    {
        for (const auto& up : m_psw->aploAll)
            if (c.arg == SzClass(up->Cid()) && FHasMatrix(up.get()))
            {
                const glm::vec3 p = PosWorld(up.get());
                const std::string grp = up->igrp >= 0 && up->igrp < int(m_index.groups.size()) ? m_index.groups[up->igrp].name : "-";
                std::printf("editor: find %s oid %d at %.0f %.0f %.0f group %s inst %d\n", c.arg.c_str(), up->oid, p.x, p.y, p.z, grp.c_str(), up->oidInstance);
            }
    }
    else if (c.verb == "selectnear")   // selectnear:x,y,z: the movable root object nearest that point
    {
        float a[3] = {};
        floats(c.arg, a, 3);
        const glm::vec3 p0(a[0], a[1], a[2]);
        LO* p = nullptr;
        float dBest = 1e30f;
        for (const auto& up : m_psw->aploAll)
        {
            PLACE pl;
            if (up->paloParent || !FPlace(up.get(), pl)) continue;
            const float d = glm::length(PosWorld(up.get()) - p0);
            if (d < dBest) { dBest = d; p = up.get(); }
        }
        Select(p);
    }
    else if (c.verb == "near")   // near:R: the movable objects within R of the selection, nearest first
    {
        if (!m_plSel) return true;
        const glm::vec3 p0 = PosWorld(m_plSel);
        std::vector<std::pair<float, LO*>> a;
        for (const auto& up : m_psw->aploAll)
        {
            PLACE pl;
            if (up->paloParent || !FPlace(up.get(), pl)) continue;
            const float d = glm::length(PosWorld(up.get()) - p0);
            if (d < float(std::atof(c.arg.c_str()))) a.emplace_back(d, up.get());
        }
        std::sort(a.begin(), a.end(), [](const auto& x, const auto& y) { return x.first < y.first; });
        for (std::size_t i = 0; i < a.size() && i < 40; ++i)
        {
            LO* plo = a[i].second;
            const std::string grp = plo->igrp >= 0 && plo->igrp < int(m_index.groups.size()) ? m_index.groups[plo->igrp].name : "-";
            const glm::vec3 p = PosWorld(plo);
            std::printf("editor: near %.0f: %s oid %d group %s at %.0f %.0f %.0f\n", a[i].first, SzClass(plo->Cid()), plo->oid, grp.c_str(), p.x, p.y, p.z);
        }
    }
    else if (c.verb == "cam") { float a[5] = {}; if (floats(c.arg, a, 5) == 5) { m_cam.pos = {a[0], a[1], a[2]}; m_cam.yaw = a[3]; m_cam.pitch = a[4]; } }
    else if (c.verb == "frame") FrameSelected();
    else if (c.verb == "move" || c.verb == "rotate" || c.verb == "scale")
    {
        PLACE pl;
        if (!FPlace(m_plSel, pl)) { Status(c.verb + ": nothing to move"); return true; }
        float a[3] = {};
        floats(c.arg, a, 3);
        glm::mat4 w = MatWorld(pl.ploLive);
        const glm::vec3 p = glm::vec3(w[3]);
        if (c.verb == "move") w[3] += glm::vec4(a[0], a[1], a[2], 0.0f);
        else if (c.verb == "rotate") w = glm::translate(glm::mat4(1.0f), p) * glm::rotate(glm::mat4(1.0f), glm::radians(a[0]), glm::vec3(0, 0, 1)) * glm::translate(glm::mat4(1.0f), -p) * w;
        else w = w * glm::scale(glm::mat4(1.0f), glm::vec3(a[0] > 0 ? a[0] : 1.0f));
        SetPlaceWorld(pl, w);
        FRecordPlace(pl, c.verb + " " + std::to_string(pl.fProxy ? pl.oidProxy : pl.ploLive->oid));
    }
    else if (c.verb == "dup") Duplicate();
    else if (c.verb == "delete") Delete();
    else if (c.verb == "undo") Undo();
    else if (c.verb == "redo") Redo();
    else if (c.verb == "save") FSave();
    else if (c.verb == "reload") Reload(m_plSel ? m_plSel->oid : 0);
    else if (c.verb == "install")
    {
        std::string error;
        if (!m_proj.install(c.arg.empty() ? cane::userDirectory() / "Mods" : ce::pathOf(c.arg), error)) Status(std::string(T("install failed")) + ": " + error);
        else Status("installed " + m_proj.manifest.id);
    }
    else if (c.verb == "zip") { std::string e; if (!m_proj.exportZip(ce::pathOf(c.arg), e)) Status("zip: " + e); }
#if EDGAME_SLY3
    else if ((c.verb == "align" || c.verb == "distribute") && c.arg.size() == 1 && c.arg[0] >= 'x' && c.arg[0] <= 'z')
        ArrangeSelection(c.verb == "align" ? Arrangement::Align : Arrangement::Distribute, c.arg[0]-'x');
    else if (c.verb == "mirror" && c.arg.size() == 1 && c.arg[0] >= 'x' && c.arg[0] <= 'z')
        ArrangeSelection(Arrangement::Mirror, c.arg[0]-'x');
    else if (c.verb == "inspectgesture" && m_fLibraryRun && m_fScripted) InspectorGesture(c.arg);
    else if (c.verb == "scenemarkers" && m_fLibraryRun && m_fScripted)
    {
        if (c.arg == "selection") m_sceneMarkers = SceneMarkers::Selection;
        else if (c.arg == "all") m_sceneMarkers = SceneMarkers::All;
        else if (c.arg == "lights") m_sceneMarkers = SceneMarkers::Lights;
        else if (c.arg == "guards") m_sceneMarkers = SceneMarkers::Guards;
        else if (c.arg == "triggers") m_sceneMarkers = SceneMarkers::Triggers;
        else if (c.arg == "sound") m_sceneMarkers = SceneMarkers::Sound;
        else if (c.arg == "water") m_sceneMarkers = SceneMarkers::Water;
        else if (c.arg == "none") m_sceneMarkers = SceneMarkers::None;
        else if (c.arg == "auto") m_sceneMarkers = SceneMarkers::Auto;
        Status("scene markers " + c.arg + " visible " + std::to_string(SceneMarkerList().size()));
    }
    else if (c.verb == "scenegesture" && m_fLibraryRun && m_fScripted) SceneGesture(c.arg);
    else if (c.verb == "prefabscatter") ScatterCommand(c.arg);
    else if (c.verb == "scatterbrush" && m_fLibraryRun && m_fScripted)
    {
        m_scatterOpen = c.arg != "off";
        if (c.arg == "small")
        {
            m_scatterBrush.count = 3;
            m_scatterBrush.radius = 65;
            m_scatterBrush.spacing = 20;
        }
    }
    else if (c.verb == "prefabgesture" && m_fLibraryRun && (c.arg == "cancel" || c.arg == "drop"))
    {
        // Trusted --editor-do playback. Use the actual row and a ray into this level.
        // Never set the selection, change project bytes or move the system cursor here.
        const auto& view = m_forgeLayout.viewport;
        glm::vec3 hit;
        if (m_prefabRow.x > 0 && m_fDockOpen && m_tabCur == 15)
            for (float y : {.55f,.45f,.65f,.35f,.75f,.25f,.85f})
            {
                ImVec2 dest{view.min.x + .5f * view.size().x, view.min.y + y * view.size().y};
                if (!AimPlacement(dest.x, dest.y, hit)) continue;
                m_gesture = {1, c.arg == "cancel", m_prefabRow, dest};
                m_waitScript = 10;
                break;
            }
    }
    else if (m_fLibraryRun && m_fScripted && c.verb == "inventorykey")
    {
        auto& io = ImGui::GetIO();
        io.AddKeyEvent(ImGuiKey_N,true);
        if (c.arg=="type") io.AddInputCharacter('n');
        io.AddKeyEvent(ImGuiKey_N,false);
        m_waitScript=4;
    }
    else if (m_fLibraryRun && m_fScripted && c.verb == "inventoryfind")
    {
        if (c.arg=="focus") m_gesture={1,false,m_paletteTestFind,m_paletteTestFind,false};
        else std::snprintf(m_filterCreate,sizeof(m_filterCreate),"%s",c.arg.c_str());
        m_waitScript=10;
    }
    else if (m_fLibraryRun && m_fScripted && c.verb == "inventoryview")
    {
        if (auto it=m_paletteControls.find(c.arg); m_fDockOpen && m_tabCur==6 && it!=m_paletteControls.end())
            m_gesture={1,false,it->second,it->second,false};
        m_waitScript=13;
    }
    else if (m_fLibraryRun && m_fScripted && (c.verb == "inventoryrow" || c.verb == "inventorydrop"))
    {
        const bool hover=c.verb=="inventoryrow" && c.arg=="hover";
        if (m_paletteTestRow.x > 0 && m_fDockOpen && m_tabCur == 6)
        {
            std::printf("editor: inventory gesture %s\n",c.verb.c_str());
            if (c.verb=="inventoryrow") m_gesture={hover ? -60 : 1,false,m_paletteTestRow,m_paletteTestRow,false};
            else
            {
                const auto& view=m_forgeLayout.viewport;
                for (int i=0; i<72; ++i)
                {
                    const ImVec2 dest(view.min.x+view.size().x*(.46f+.033f*(i%9)),view.min.y+view.size().y*(.35f+.08f*(i/9)));
                    glm::vec3 hit;
                    if (!AimPlacement(dest.x,dest.y,hit)) continue;
                    m_gesture={1,c.arg=="cancel",m_paletteTestRow,dest,false};
                    break;
                }
            }
        }
        m_waitScript=hover ? 54 : 13;
    }
    else if (m_fLibraryRun && m_fScripted && c.verb == "inventoryaudit")
    {
        if (m_palette.empty()) BuildScenePalette();
        if (m_paletteImages.empty()) IndexPalettePreviews();
        int linked=0, models=0, paths=0, icons=0, templates=0, textures=0, materials=0;
        int tried=0, drawn=0, empty=0;
        for (std::size_t n=0; n<m_palette.size(); ++n)
        {
            const auto& item=m_palette[n];
            const LO* source=ScenePaletteSource(item);
            if (source) ++linked;
            if (source && FUnplacedTemplate(source)) ++templates;
            const auto& preview=m_paletteImages[n];
            if (item.points) ++paths;
            else if (!preview.entries.empty()) ++models;
            else ++icons;
            if (preview.tried && !preview.entries.empty())
            {
                ++tried;
                if (preview.tex) ++drawn;
                else ++empty;
            }
        }
        for (const auto& surface : m_paletteSurfaces) (surface.material ? materials : textures)++;
        std::printf("editor: audit scene=%zu objects=%zu linked=%d models=%d paths=%d icons=%d templates=%d textures=%d materials=%d tried=%d drawn=%d empty=%d dirty=%d\n",
            m_psw->aploAll.size(),m_palette.size(),linked,models,paths,icons,templates,textures,materials,tried,drawn,empty,int(m_proj.dirty()));
    }
    else if (m_fLibraryRun && m_fScripted && c.verb == "inventorystate")
    {
        int selected=0,points=0;
        for (const auto& p : m_palette)
            if (p.record==m_iobjPalette && ScenePaletteSource(p)==m_plSel) { selected=p.oid; points=p.points; }
        std::printf("editor: inventory %s open=%d query=[%s] selected=%d points=%d image=%d objects=%zu dirty=%d\n",
            c.arg.c_str(),int(m_fDockOpen && m_tabCur==6),m_filterCreate,selected,points,int(m_paletteHasImage),
            m_psw->aploAll.size(),int(m_proj.dirty()));
        std::printf("editor: inventory view %s source=%d category=%d list=%d matches=%d images=%d\n",
            c.arg.c_str(),m_paletteSource,m_paletteArea,int(m_paletteList),m_paletteMatches,m_paletteShown);
    }
    else if (c.verb == "palette" || c.verb == "placedrop")
    {
        if (m_palette.empty()) BuildScenePalette();
        if (m_igrpCreate < 0) m_igrpCreate = LevelGroup();
        if (c.verb == "palette")
        {
            m_paletteArea = c.arg == "guards" ? GA_Guards : -1;
            m_tab = 6;
            m_fDockOpen = true;
            for (const auto& item : m_palette)
                if (m_paletteArea < 0 || item.area == m_paletteArea)
                    std::printf("editor: palette %d %s %s\n",item.oid,SzArea(item.area),item.name.c_str());
        }
        else
        {
            float a[3] = {};
            if (floats(c.arg,a,3) == 3 && a[0] > 0 && a[0] <= 16777215 && a[1] >= 0 && a[1] <= 1 && a[2] >= 0 && a[2] <= 1)
            {
                const auto it = std::find_if(m_palette.begin(),m_palette.end(),[&](const auto& item){return item.oid == int(a[0]);});
                const auto& view = m_forgeLayout.viewport;
                const auto origin = m_fLibraryRun ? view.min : ImVec2();
                const auto extent = m_fLibraryRun ? view.size() : ImGui::GetIO().DisplaySize;
                glm::vec3 hit;
                if (it != m_palette.end() && AimPlacement(origin.x+extent.x*a[1],origin.y+extent.y*a[2],hit))
                {
                    const int oid = PlaceFromScene(it->record,hit);
                    std::printf("editor: palette drop %d -> %d at %.1f %.1f %.1f\n",int(a[0]),oid,hit.x,hit.y,hit.z);
                }
                else Status("No compatible template or surface");
            }
        }
    }
#endif
    else if (c.verb == "tab") m_tab = c.arg == "missions" ? 1 : c.arg == "text" ? 2 : c.arg == "scripts" ? 3 : c.arg == "history" ? 4 : c.arg == "dialogue" ? 5 : c.arg == "create" ? 6 : c.arg == "areas" ? 7 : c.arg == "models" ? 8 : c.arg == "water" ? 14 : c.arg == "lighting" ? 12 : c.arg == "prefabs" ? 15 : c.arg == "sound" ? 13 : c.arg == "level" ? 11 : 0;
#if EDGAME_SLY2
    else if (c.verb == "scriptnames") { m_fScriptReadable = c.arg != "0"; if (m_igroupScript >= 0) LoadScriptText(m_igroupScript); }   // scriptnames:0|1
    else if (c.verb == "scriptroundtrip")   // every group's scripts with names, back to the converter's text: the same text
    {
        int cgrp = 0, cdiff = 0;
        for (const ce::GroupInfo& g : m_index.groups)
        {
            if (g.scriptsPart.empty()) continue;
            std::vector<uint8_t> ab;
            if (!m_proj.readPart(g.scriptsPart, ab)) continue;
            ++cgrp;
            const std::string raw = ScriptTextRaw(std::string(ab.begin(), ab.end()));
            std::string err, back;
            const std::string rd = ScriptReadable(g.index, raw, &err);
            if (!err.empty() || !FScriptToRaw(rd, back, err) || back != raw)
            {
                if (++cdiff <= 5) std::printf("editor: scripts of %s do not round-trip: %s\n", g.name.c_str(), err.c_str());
            }
        }
        std::printf("editor: scripts round trip: %d groups, %d differ\n", cgrp, cdiff);
    }
    else if (c.verb == "scripttype")   // scripttype:FROM|TO: the shown text edited (the first FROM) as typing does (not applied); diagnosed
    {
        const std::size_t bar = c.arg.find('|');
        const std::string from = c.arg.substr(0, bar), to = bar == std::string::npos ? std::string() : c.arg.substr(bar + 1);
        const std::size_t at = m_scriptEdit.find(from);
        if (m_igroupScript < 0 || from.empty() || at == std::string::npos) Status("scripttype: not found");
        else
        {
            m_scriptEdit.replace(at, from.size(), to);
            m_fScriptDirty = m_scriptEdit != m_scriptText;
            RunScriptDiagnostics();
        }
    }
    else if (c.verb == "scriptsave")   // scriptsave:PATH: the shown text written to a file (tests)
    {
        if (FILE* pf = std::fopen(c.arg.c_str(), "wb")) { std::fwrite(m_scriptEdit.data(), 1, m_scriptEdit.size(), pf); std::fclose(pf); }
    }
    else if (c.verb == "scriptdiag")   // the shown text's diagnostics printed ("editor: diag line L:C: ...")
    {
        RunScriptDiagnostics();
        if (m_pscriptdiag)
            for (const SPLICEISSUE& d : m_pscriptdiag->a) std::printf("editor: diag %s\n", StrSpliceDiag(d).c_str());
        std::printf("editor: diagnostics: %s\n", ScriptDiagSummary().empty() ? "none" : ScriptDiagSummary().c_str());
    }
    else if (c.verb == "scriptfix")   // scriptfix:CODE: the first problem of that code with a quick fix, fixed (as its Fix button)
    {
        bool fDone = false;
        if (m_pscriptdiag)
            for (const SPLICEISSUE& d : m_pscriptdiag->a)
                if (d.code == c.arg && !d.fixLabel.empty())
                {
                    std::string text = m_scriptEdit;
                    if (FApplySpliceFix(d, text)) { m_scriptEdit = text; m_fScriptDirty = true; Status("scriptfix: " + d.fixLabel); fDone = true; }
                    break;
                }
        if (!fDone) Status("scriptfix: none");
        RunScriptDiagnostics();
    }
    else if (c.verb == "scriptselect")   // scriptselect:N: the problems list's row N selected (the text scrolled to it)
    {
        if (m_pscriptdiag && std::atoi(c.arg.c_str()) < int(m_pscriptdiag->a.size()))
        {
            m_pscriptdiag->iselected = std::atoi(c.arg.c_str());
            m_pscriptdiag->lineJump = m_pscriptdiag->a[std::size_t(m_pscriptdiag->iselected)].line;
        }
    }
    else if (c.verb == "scriptedit")   // scriptedit:FROM|TO: the Scripts tab's shown text edited (the last FROM), applied as Apply does
    {
        const std::size_t bar = c.arg.find('|');
        const std::string from = c.arg.substr(0, bar), to = bar == std::string::npos ? std::string() : c.arg.substr(bar + 1);
        const std::size_t at = m_scriptEdit.rfind(from);
        std::string raw, err;
        if (m_igroupScript < 0 || from.empty() || at == std::string::npos) Status("scriptedit: not found");
        else
        {
            m_scriptEdit.replace(at, from.size(), to);
            std::vector<std::string> anew;
            // (as Apply: with Names the readable text kept, its table made again)
            const bool fKeep = m_fScriptReadable && FSpliceTextReadable(m_scriptEdit);
            if (!(fKeep ? FSpliceNormalize(m_scriptEdit, raw, err, &anew) : FScriptToRaw(m_scriptEdit, raw, err, &anew)) || !FApplyScript(m_igroupScript, raw, err))
                Status("scriptedit failed: " + err);
            else
            {
                for (const std::string& n : anew) Status("scriptedit: new symbol " + n);
                Status(Fmt(T("scripts of %s applied"), m_index.groups[std::size_t(m_igroupScript)].name.c_str()));
                const int ig = m_igroupScript;
                Reload(m_plSel ? m_plSel->oid : 0);
                LoadScriptText(ig);
            }
        }
    }
    else if (c.verb == "exist")   // exist:OID: "when it exists" of the object (its root of that oid first) printed
    {
        LO* p = nullptr;
        for (const auto& up : m_psw->aploAll)
            if (up->oid == std::atoi(c.arg.c_str()) && (!p || (p->paloParent && !up->paloParent))) p = up.get();
        std::vector<std::string> a;
        if (p) ExistenceFacts(p, a);
        std::printf("editor: exist %s: %s\n", c.arg.c_str(), p ? NameOfObject(p).c_str() : "not found");
        for (const std::string& l : a) std::printf("editor:   %s\n", l.c_str());
    }
#endif
    else if (c.verb == "script") { for (const ce::GroupInfo& g : m_index.groups) if (g.name == c.arg && !g.scriptsPart.empty()) LoadScriptText(g.index); m_tab = 3; }
    else if (c.verb == "scriptreplace")   // scriptreplace:GROUP|FROM|TO: the group's scripts edited (the last FROM), checked, applied
    {
        std::stringstream ss(c.arg);
        std::string grp, from, to;
        std::getline(ss, grp, '|');
        std::getline(ss, from, '|');
        std::getline(ss, to, '|');
        int ig = -1;
        for (const ce::GroupInfo& g : m_index.groups)
            if (g.name == grp && !g.scriptsPart.empty()) ig = g.index;
        LoadScriptText(ig);
        // (the converter's text as stored: the Scripts tab may show it with names)
        std::string text, error;
        if (ig >= 0)
        {
            std::vector<uint8_t> abPart;
            m_proj.readPart(m_index.groups[std::size_t(ig)].scriptsPart, abPart);
            text = ScriptTextRaw(std::string(abPart.begin(), abPart.end()));
        }
        const auto i = text.rfind(from);
        if (ig < 0 || from.empty() || i == std::string::npos) Status("scriptreplace: not found");
        else
        {
            text.replace(i, from.size(), to);
            int line = 0;
            std::vector<PROBLEM> apb;
            if (!FCheckScript(text, error, line, &apb, ig)) Status(std::string(T("script check failed")) + ": " + error);
            else if (!FApplyScript(ig, text, error)) Status(std::string(T("script apply failed")) + ": " + error);
            else { for (const PROBLEM& p : apb) Status("script: " + p.text); Status("scripts of " + grp + " applied"); LoadScriptText(ig); Reload(m_plSel ? m_plSel->oid : 0); }
        }
    }
    else if (c.verb == "scriptcheck")   // scriptcheck:TEXT-FILE: a whole scripts text checked (prints ok / the error)
    {
        std::vector<uint8_t> ab;
        ce::readFile(ce::pathOf(c.arg), ab);
        std::string error;
        int line = 0;
        std::vector<PROBLEM> apb;
        if (FCheckScript(std::string(ab.begin(), ab.end()), error, line, &apb)) std::printf("editor: script check ok (%zu oid problems)\n", apb.size());
        else std::printf("editor: script check failed at line %d: %s\n", line, error.c_str());
        for (const PROBLEM& p : apb) std::printf("editor: script problem: %s\n", p.text.c_str());
    }
    else if (c.verb == "opt")   // opt:EOPID=v[,v...]: the selection's option set (as typed in the inspector)
    {
        const auto eq = c.arg.find('=');
        const int eopid = std::atoi(c.arg.c_str());
        const int ifield = m_plSel && eq != std::string::npos ? IfieldOption(m_plSel, eopid) : -1;
        if (ifield < 0) { Status("opt: the selection has no option " + std::to_string(eopid)); return true; }
        const OPTTYPE t = OptType(m_rec.afield[ifield].k);
        const std::string label = "Set option " + std::to_string(eopid) + " of " + SzClass(m_plSel->Cid()) + " " + std::to_string(m_plSel->oid);
        if (t.cf)
        {
            float a[4] = {};
            if (floats(c.arg.substr(eq + 1), a, t.cf) != t.cf) { Status("opt: needs " + std::to_string(t.cf) + " numbers"); return true; }
            FSetOption(ifield, a, t.cb, label);
        }
        else if (t.cb)
        {
            const long v = std::strtol(c.arg.c_str() + eq + 1, nullptr, 0);
            if (t.cb == 1) { const uint8_t b = uint8_t(v); FSetOption(ifield, &b, 1, label); }
            else if (t.cb == 2) { const int16_t x = int16_t(v); FSetOption(ifield, &x, 2, label); }
            else { const int32_t x = int32_t(v); FSetOption(ifield, &x, 4, label); }
        }
        Status(Fmt(T("option %s set: %s"), StrOption(eopid).c_str(), m_note.c_str()));
    }
    else if (c.verb == "opts")   // opts: the selection's options (and list options) printed
    {
        if (!m_plSel) return true;
        for (const EDITFIELD& f : m_rec.afield)
        {
            if (f.plo != m_plSel || (f.fk != EDITFK_Option && f.fk != EDITFK_OptionArray)) continue;
            std::string rel;
            std::size_t ib = 0;
            std::vector<uint8_t> ab;
            std::string hex;
            if (f.ibEnd > f.ib && FLocate(f.ib, f.ibEnd - f.ib, rel, ib) && m_proj.readPart(rel, ab))
                for (std::size_t k = ib; k < ib + (f.ibEnd - f.ib) && k < ib + 24; ++k) { char h[4]; std::snprintf(h, sizeof(h), "%02X", ab[k]); hex += h; }
            std::printf("editor: option %s%s kind %d bytes %s\n", StrOption(f.eopid).c_str(), f.fk == EDITFK_OptionArray ? " (list)" : "", f.k, hex.c_str());
        }
    }
#if EDFEAT_OPTIONS
    else if (c.verb == "link")   // link:task:T:S | link:script:OID | link:sm:OBJECT:MACHINE:STATE: a link added to the selected use
    {
        std::stringstream ss(c.arg);
        std::string kind, v;
        std::getline(ss, kind, ':');
        int an[3] = {0, 0, -1}, n = 0;
        while (n < 3 && std::getline(ss, v, ':')) an[n++] = std::atoi(v.c_str());
        std::string error;
        const int k = kind == "task" ? 0 : kind == "script" ? 1 : kind == "sm" ? 2 : -1;
        if (k < 0 || !FAddLink(m_plSel, k, an, error)) Status("link: " + (error.empty() ? std::string("task / script / sm") : error));
    }
    else if (c.verb == "unlink")   // unlink:EOPID[:N]: the selection's N-th option of that number removed
    {
        const int eopid = std::atoi(c.arg.c_str());
        const auto colon = c.arg.find(':');
        int n = colon == std::string::npos ? 0 : std::atoi(c.arg.c_str() + colon + 1), ifield = -1;
        if (const auto it = m_mpobj.find(m_plSel); m_plSel && it != m_mpobj.end())
            for (const auto* pa : {&it->second.aiopt, &it->second.aiarr})
                for (int i : *pa)
                    if (m_rec.afield[std::size_t(i)].eopid == eopid && n-- == 0) ifield = i;
        if (ifield < 0 || !FRemoveOption(ifield, "Remove option " + std::to_string(eopid) + " of " + StrLo(m_plSel))) Status("unlink: no such option");
    }
    else if (c.verb == "areas")   // areas: the placed objects per gameplay area (counts; the first few)
    {
        for (int ga = 1; ga < GA_Max; ++ga)
        {
            std::vector<LO*> a;
            for (const auto& up : m_psw->aploAll)
                if (AreaOfLo(up.get()) == ga) a.push_back(up.get());
            std::string ex;
            for (std::size_t i = 0; i < a.size() && i < 4; ++i) ex += (i ? ", " : "") + StrLo(a[i]);
            std::printf("editor: area %s: %zu%s%s\n", SzArea(GAMEAREA(ga)), a.size(), a.empty() ? "" : ": ", ex.c_str());
        }
    }
#endif
    else if (c.verb == "newjob")   // newjob:OID: a new job made from job OID (its marker selected)
    {
        std::string error;
        if (!CreateJob(std::atoi(c.arg.c_str()), error)) Status("new job: " + error);
        else std::printf("editor: new job %d\n", m_ojobActive);
    }
    else if (c.verb == "copyjob")   // copyjob:OID: the object (or the proxy OID's instance) copied into the new job
    {
        std::string error;
        const int oid = CopyIntoJob(std::atoi(c.arg.c_str()), m_ojobActive, error);
        if (!oid) Status("copy into job: " + error);
        else std::printf("editor: copied into job %d as %d\n", m_ojobActive, oid);
    }
#if defined(_WIN32) && EDGAME_SLY3 && EDFEAT_MISSIONS
    else if (c.verb == "sdkmission") PumpSdkMissions(ce::pathOf(c.arg));
#endif
    else if (c.verb == "jobinfo")   // jobinfo:OID: a job's tasks, markers and links printed
    {
        LO* pjob = PloOid(std::atoi(c.arg.c_str()), EDCID(0x84));
        int a = 0, b = 0;
        if (pjob && FOptionInt(pjob, EDEOPID(1243), a) && FOptionInt(pjob, EDEOPID(1244), b)) std::printf("editor: job %d tasks %d..%d\n", pjob->oid, a, b);
        for (int oid : {a, b})
            if (LO* pt = PloOid(oid, EDCID(0x85)))
            {
                TASKLINKS tl;
                int j = 0, m = 0;
                FOptionInt(pt, EDEOPID(1264), j);
                FOptionInt(pt, EDEOPID(1279), m);
                FTaskLinks(pt, tl);
                std::printf("editor: task %d job %d marker %d pre %zu post %zu\n", oid, j, m, tl.aoidPre.size(), tl.aoidPost.size());
            }
    }
    else if (c.verb == "links")   // links:TASK:PRE,..:POST,..
    {
        std::stringstream ss(c.arg);
        std::string t, pre, post;
        std::getline(ss, t, ':');
        std::getline(ss, pre, ':');
        std::getline(ss, post, ':');
        auto list = [](const std::string& x) { std::vector<int> a; std::stringstream s2(x); std::string v; while (std::getline(s2, v, ',')) if (!v.empty()) a.push_back(std::atoi(v.c_str())); return a; };
        if (LO* pt = PloOid(std::atoi(t.c_str()), EDCID(0x85))) FSetTaskLinks(pt, list(pre), list(post), "Links of task " + t);
    }
    else if (c.verb == "text")   // text:ID=string
    {
        const auto eq = c.arg.find('=');
        std::string error;
        if (eq == std::string::npos || !FSetText(std::atoi(c.arg.c_str()), c.arg.substr(eq + 1), error)) Status("text: " + error);
    }
    else if (c.verb == "selectpath")   // selectpath:x,y,z: the PATH-family object nearest that point
    {
        float a[3] = {};
        floats(c.arg, a, 3);
        LO* p = nullptr;
        float dBest = 1e30f;
        for (const auto& [plo, o] : m_mpobj)
        {
            if (o.ipath < 0) continue;
            PATHDATA pd;
            if (!FPathRead(plo, pd) || pd.apos.empty()) continue;
            const glm::mat4 m = MatPathSpace(plo);
            for (const glm::vec3& q : pd.apos)
                if (const float d = glm::length(glm::vec3(m * glm::vec4(q, 1.0f)) - glm::vec3(a[0], a[1], a[2])); d < dBest) { dBest = d; p = const_cast<LO*>(plo); }
        }
        Select(p);
        m_fCurveMode = p != nullptr;
        m_ipoint = -1;
    }
    else if (c.verb == "pathprint")   // the selected path's points (world)
    {
        PATHDATA pd;
        if (m_plSel && FPathRead(m_plSel, pd))
        {
            const glm::mat4 m = MatPathSpace(m_plSel);
            std::printf("editor: path %s %d: %zu points%s\n", SzClass(m_plSel->Cid()), m_plSel->oid, pd.apos.size(), pd.crvk ? " cubic" : "");
            for (std::size_t i = 0; i < pd.apos.size(); ++i)
            {
                const glm::vec3 w = glm::vec3(m * glm::vec4(pd.apos[i], 1.0f));
                std::printf("editor: path point %zu at %.2f %.2f %.2f\n", i, w.x, w.y, w.z);
            }
        }
    }
    else if (c.verb == "point") m_ipoint = std::atoi(c.arg.c_str());   // point:I (-1: the whole curve)
    else if (c.verb == "pivot") m_pivot = std::atoi(c.arg.c_str());
    else if (c.verb == "pathmove" || c.verb == "pathrotate" || c.verb == "pathscale")   // the selected point / whole curve
    {
        PATHDATA pd;
        if (!m_plSel || !FPathRead(m_plSel, pd)) { Status(c.verb + ": no path selected"); return true; }
        float a[3] = {};
        floats(c.arg, a, 3);
        const glm::mat4 toWorld = MatPathSpace(m_plSel);
        const glm::vec3 pivot = glm::vec3(toWorld * glm::vec4(m_ipoint >= 0 && m_ipoint < int(pd.apos.size()) ? pd.apos[std::size_t(m_ipoint)] : PathPivot(m_plSel, pd), 1.0f));
        glm::mat4 D(1.0f);
        if (c.verb == "pathmove") D = glm::translate(glm::mat4(1.0f), glm::vec3(a[0], a[1], a[2]));
        else if (c.verb == "pathrotate") D = glm::translate(glm::mat4(1.0f), pivot) * glm::rotate(glm::mat4(1.0f), glm::radians(a[0]), glm::vec3(0, 0, 1)) * glm::translate(glm::mat4(1.0f), -pivot);
        else D = glm::translate(glm::mat4(1.0f), pivot) * glm::scale(glm::mat4(1.0f), glm::vec3(a[0])) * glm::translate(glm::mat4(1.0f), -pivot);
        if (m_ipoint >= 0 && m_ipoint < int(pd.apos.size()))
        {
            const glm::mat4 M = glm::inverse(toWorld) * D * toWorld;
            pd.apos[std::size_t(m_ipoint)] = glm::vec3(M * glm::vec4(pd.apos[std::size_t(m_ipoint)], 1.0f));
            FPathWrite(m_plSel, pd, c.verb + " point " + std::to_string(m_ipoint) + " of " + std::to_string(m_plSel->oid));
        }
        else FPathTransform(m_plSel, D, c.verb + " path " + std::to_string(m_plSel->oid));
    }
    else if (c.verb == "pathset")   // pathset:I:x,y,z (path space; invalid numbers are refused)
    {
        PATHDATA pd;
        const auto colon = c.arg.find(':');
        if (!m_plSel || !FPathRead(m_plSel, pd) || colon == std::string::npos) return true;
        const int i = std::atoi(c.arg.c_str());
        std::stringstream ss(c.arg.substr(colon + 1));
        std::string t;
        float a[3] = {};
        for (int k = 0; k < 3 && std::getline(ss, t, ','); ++k) a[k] = t == "nan" ? NAN : t == "inf" ? INFINITY : float(std::atof(t.c_str()));
        if (i >= 0 && i < int(pd.apos.size())) { pd.apos[std::size_t(i)] = glm::vec3(a[0], a[1], a[2]); FPathWrite(m_plSel, pd, "Set point " + std::to_string(i)); }
    }
    else if (c.verb == "pathsnap") FPathSnap(m_plSel, c.arg == "all" ? -1 : std::atoi(c.arg.c_str()), "Snap path");
    else if (c.verb == "create")   // create:OID: a copy of object / proxy OID placed 600 in front of the camera, in the level group
    {
        const int oid = std::atoi(c.arg.c_str());
        int iobj = -1;
        if (const auto it = m_mpoidProxy.find(oid); it != m_mpoidProxy.end()) iobj = it->second;
        else if (LO* plo = PloOid(oid)) iobj = IobjOfLo(PloTopLevel(plo));
        glm::vec3 p = m_cam.pos + DirPlace() * 600.0f, hit;
        if (FSnapDown(p, hit)) p = hit;
        std::string error;
        const int igrp = CopyGroup();   // (Sly 2: the level group with scripts, so a copy's script modules come with it)
        if (iobj < 0 || !CopyRecord(iobj, igrp, &p, true, error)) Status("create: " + (error.empty() ? std::string("no record") : error));
    }
    else if (c.verb == "unique") { std::string error; if (!FMakeUnique(m_plSel, error)) Status(std::string(T("make unique")) + ": " + error); }
    else if (c.verb == "subtree")   // the selection's descendants: class, oid, position, option numbers
    {
        auto walk = [&](auto&& self, LO* plo, int depth) -> void {
            const glm::vec3 p = FHasMatrix(plo) ? PosWorld(plo) : glm::vec3(0.0f);
            std::string opts;
            for (const EDITFIELD& f : m_rec.afield)
                if (f.plo == plo && (f.fk == EDITFK_Option || f.fk == EDITFK_OptionArray)) opts += " " + std::to_string(f.eopid);
            std::printf("editor: subtree %*s%s %d at %.0f %.0f %.0f inst %d opts%s\n", depth * 2, "", SzClass(plo->Cid()), plo->oid, p.x, p.y, p.z, plo->oidInstance, opts.c_str());
            if (const auto it = m_mpchildren.find(plo); it != m_mpchildren.end())
                for (LO* pc : it->second) self(self, pc, depth + 1);
        };
        if (m_plSel) walk(walk, m_plSel, 0);
    }
    else if (c.verb == "validate")
    {
        m_aproblem = Validate();
        std::printf("editor: validate: %zu problems\n", m_aproblem.size());
        if (c.arg == "review" && !m_aproblem.empty()) m_fProblemsOpen = true;
        for (const PROBLEM& p : m_aproblem) std::printf("editor: problem: %s\n", p.text.c_str());
    }
    else if (c.verb == "gizmo") m_gizmo = std::atoi(c.arg.c_str());
    else if (c.verb == "wait") m_waitScript = std::atoi(c.arg.c_str());
    else if (c.verb == "shot") m_shotPending = c.arg;
    else if (c.verb == "print")
    {
        if (m_plSel)
        {
            const glm::vec3 p = PosWorld(m_plSel);
            std::printf("editor: selected %s oid %d at %.2f %.2f %.2f\n", SzClass(m_plSel->Cid()), m_plSel->oid, p.x, p.y, p.z);
        }
    }
    else if (c.verb == "modelinfo") PrintModelInfo(m_plSel);
    else if (c.verb == "dlglist")   // dlglist: the dialogue lines with events (id, speaker, events)
    {
        std::vector<DLGLINE> a;
        std::vector<std::string> alang;
        std::string error;
        int n = 0;
        if (FParseDialogue(a, alang, error))
            for (const DLGLINE& l : a)
                if (l.cevent > 0 && n++ < 8) std::printf("editor: line %d speaker %d events %d\n", l.id, l.oidSpeaker, l.cevent);
    }
    else if (c.verb == "dlgevent")   // dlgevent:LINE:K:delay,target,value: an event of a dialogue line
    {
        int id = 0, k = 0, dt = 0, tg = 0, v = 0;
        std::vector<DLGLINE> a;
        std::vector<std::string> alang;
        std::string error;
        bool fDone = false;
        if (std::sscanf(c.arg.c_str(), "%d:%d:%d,%d,%d", &id, &k, &dt, &tg, &v) == 5 && FParseDialogue(a, alang, error))
            for (const DLGLINE& l : a) if (l.id == id) { fDone = FSetDialogueEvent(l, k, dt, tg, v, error); break; }
        if (!fDone) Status("dlgevent: " + (error.empty() ? std::string("no such line") : error));
    }
    else if (c.verb == "listset")   // listset:EOPID:INDEX=value: a value of the selection's list option
    {
        int eopid = 0, iel = 0;
        double v = 0;
        std::string error;
        int ifield = -1;
        if (std::sscanf(c.arg.c_str(), "%d:%d=%lf", &eopid, &iel, &v) == 3 && m_plSel)
            if (const auto it = m_mpobj.find(m_plSel); it != m_mpobj.end())
                for (int i : it->second.aiarr) if (m_rec.afield[size_t(i)].eopid == eopid) ifield = i;
        if (ifield < 0 || !FSetListElement(ifield, iel, v, error)) Status("listset: " + (error.empty() ? std::string("no such list option") : error));
    }
    else if (c.verb == "help") m_fShowHelp = c.arg != "0";      // help[:0]: the getting-started panel
    else if (c.verb == "keys") m_fShowKeys = c.arg != "0";      // keys[:0]: the shortcuts list
    else if (c.verb == "import" || c.verb == "importnew")   // import:FILE (.glb / .gltf / .fbx) into the selection / as a new object
    {
        std::string error;
        if (!FImportModel(c.arg, m_plSel, c.verb == "importnew", error)) Status("import: " + error);
    }
#if SLY3_EDITOR
    else if (c.verb == "sdkvehicle")   // sdkvehicle:GROUP,OID,CLASS:FILE.glb
    {
        int group = -1, oid = -1, cid = -1, pathStart = 0;
        LO* vehicle = nullptr;
        std::sscanf(c.arg.c_str(), "%d,%d,%d:%n", &group, &oid, &cid, &pathStart);
        if (m_eo.fHidden && pathStart > 0 && std::size_t(pathStart) < c.arg.size() && oid > 0
            && group >= 0 && std::size_t(group) < m_index.groups.size())
        {
            const auto& name = m_index.groups[std::size_t(group)].name;
            const bool supported =
                (cid == 0x31 && name == "rc_chopper") || (cid == 0x51 && name == "o_truck_player") ||
                (cid == 0x52 && (name == "h_biplane_hero_multi" || name == "h_biplane_enemy" || name == "m_biplane_enemy")) ||
                (cid == 0x53 && name == "h_raft") || (cid == 0x55 && name == "c_rccar") ||
                (cid == 0x58 && (name == "p_boat_hero" || name == "p_boat_galleon_medium" ||
                                 name == "p_boat_galleon_medium_standin" || name == "p_boat_galleon_small_battle"));
            const auto roots = m_mpgroupRoots.find(group);
            if (supported && roots != m_mpgroupRoots.end())
                for (LO* candidate : roots->second)
                    if (candidate->oid == oid && int(candidate->Cid()) == cid && FHasMatrix(candidate))
                    {
                        vehicle = candidate;
                        if (glm::length(PosWorld(candidate)) > 1.0f) break;
                    }
        }
        std::string error;
        if (!vehicle) error = "the requested vehicle was not loaded from the original group";
        else if (FExportGlb(vehicle, 4, c.arg.substr(std::size_t(pathStart)), error)) return true;
        Status("vehicle preview: " + error);
    }
    else if (c.verb == "sdkcharacter")   // sdkcharacter:GROUP,OID,CLASS[,OUTFIT]:FILE.glb
    {
        int group = -1, oid = -1, cid = -1, outfit = 0, pathStart = 0;
        LO* actor = nullptr;
        std::sscanf(c.arg.c_str(), "%d,%d,%d:%n", &group, &oid, &cid, &pathStart);
        if (!pathStart)
        {
            std::sscanf(c.arg.c_str(), "%d,%d,%d,%d:%n", &group, &oid, &cid, &outfit, &pathStart);
            if (outfit <= 0) pathStart = 0;
        }
        if (pathStart > 0 && std::size_t(pathStart) < c.arg.size() && oid > 0 && cid >= 0x33 && cid <= 0x43)
        {
            const auto groupRoots = m_mpgroupRoots.find(group);
            if (groupRoots != m_mpgroupRoots.end())
                for (LO* candidate : groupRoots->second)
                    if (candidate->oid == oid && int(candidate->Cid()) == cid && FHasMatrix(candidate))
                    {
                        actor = candidate;
                        if (glm::length(PosWorld(candidate)) > 1.0f) break;
                    }
        }
        std::string error;
        if (!actor) error = "the original actor was not loaded from the requested group";
        else if (outfit ? FExportOutfit(actor, outfit, c.arg.substr(std::size_t(pathStart)), error)
                        : FExportGlb(actor, 3, c.arg.substr(std::size_t(pathStart)), error)) return true;
        Status("character preview: " + error);
    }
#endif
    else if (c.verb == "export" || c.verb == "exportgroup" || c.verb == "exportchar")   // export:FILE.glb (the selection / its group / with skeleton + animations)
    {
        std::string error;
        if (!FExportGlb(m_plSel, c.verb == "export" ? 0 : c.verb == "exportgroup" ? 1 : 2, c.arg, error)) Status("export: " + error);
    }
    else if (c.verb == "exportanim")   // exportanim:MODE,FPS,REDUCE: a character's animations (0 as in the game, 1 the clips' channels only), keys a second, key reduction (the export kind: a character)
    {
        int a[3] = {m_exportAnim, m_exportFps, m_exportReduce ? 1 : 0};
        std::sscanf(c.arg.c_str(), "%d,%d,%d", &a[0], &a[1], &a[2]);
        m_exportAnim = a[0] == 1 ? 1 : 0; m_exportFps = a[1] >= 60 ? 60 : 30; m_exportReduce = a[2] != 0;
        m_exportKind = 2;   // (the panels' export kind: a character)
    }
    else if (c.verb == "posedump")   // posedump:[c]ASEG:T:FILE: the selected character's skinned vertices at the clip's time as the game poses it (c: a cycle, played twice first; export check)
    {
        int oid = -1;
        float t = 0.0f;
        char sz[1024] = "";
        std::string error;
        const bool fCycle = !c.arg.empty() && c.arg[0] == 'c';
        if (std::sscanf(c.arg.c_str() + (fCycle ? 1 : 0), "%d:%f:%1023[^\n]", &oid, &t, sz) != 3 || !FPoseDump(m_plSel, oid, t, fCycle, sz, error))
            Status("posedump: " + (error.empty() ? std::string("posedump:[c]ASEG:T:FILE") : error));
    }
    else if (c.verb == "texture" || c.verb == "texturegame")   // texture:MAT:FILE.png (texture-pack path, full size) / texturegame (into the game data)
    {
        const auto colon = c.arg.find(':');
        std::string error;
        if (colon == std::string::npos || !FImportTexture(c.arg.substr(colon + 1), m_plSel, std::atoi(c.arg.c_str()), c.verb == "texture" ? 0 : 1, error))
            Status("texture: " + (error.empty() ? std::string("texture:MAT:FILE.png") : error));
    }
    else if (c.verb == "material")   // material:MAT:KIND:FLAGS:RGBA(hex):CLAMP
    {
        int imat = 0, shdk = 1, grf = 2, grftex = 0;
        unsigned rgba = 0xFFFFFFFFu;
        std::string error;
        if (std::sscanf(c.arg.c_str(), "%d:%d:%d:%x:%d", &imat, &shdk, &grf, &rgba, &grftex) != 5) Status("material: MAT:KIND:FLAGS:RGBA:CLAMP");
        else
        {
            const uint32_t argba[3] = {rgba, rgba, 0};
            if (!FSetMaterial(m_plSel, imat, shdk, grf, argba, grftex, error)) Status("material: " + error);
        }
    }
    else if (c.verb == "importopt")   // importopt:SCALE,MAXTEX,LIT,COLLISION,OUTLINE (collision 0 kept, 1 none, 2 box)
    {
        float a[5] = {m_importScale, float(m_importMaxTex), m_importLit ? 1.0f : 0.0f, float(m_importCollision), m_importOutline ? 1.0f : 0.0f};
        floats(c.arg, a, 5);
        m_importScale = a[0]; m_importMaxTex = std::clamp(int(a[1]), 8, 1024); m_importLit = a[2] != 0; m_importCollision = int(a[3]); m_importOutline = a[4] != 0;
    }   // the selection's model (glob set) and textures printed
#if EDGAME_SLY2
    else if (c.verb.rfind("cut", 0) == 0 && FCutsceneVerb(c)) {}   // (editor_cutscene.inc)
#endif
    else if (c.verb == "quit") m_fQuit = true;
    else Status("unknown step " + c.verb);
    return true;
}

int CEditor::Run(std::string* sdkError)
{
    m_fLibraryRun = sdkError != nullptr;
    std::string error;
    const auto fail = [&](const std::string& message) {
        if (sdkError) *sdkError = message;
        std::fprintf(stderr, "editor: %s\n", message.c_str());
        return 1;
    };
#if defined(_WIN32) && EDGAME_SLY3
    SdkEditorHost host;
    if (!host.Configure(m_eo, error)) return fail(error);
    if (host.TakeCloseRequest()) return 0;
#endif
    if (!m_inst.open(cane::path(g_disc.Path()), error)) return fail(error);
#if EDGAME_SLY2
    RegisterProjectWorlds(m_inst, m_eo.project);   // (the project's new worlds: records 44.. (Sly2-Release/editor_newworld.h))
#endif
    if (!m_eo.world.empty())   // (--editor NAME: a world's name, a project's new world's name or "@id")
    {
        const std::string id = m_eo.world[0] == '@' ? m_eo.world.substr(1) : m_eo.world;
        for (const ce::WorldEntry& we : m_inst.worlds)
            if (we.name == m_eo.world || (!we.indexBase.empty() && we.code == id)) m_eo.record = we.record;
        if (m_eo.record < 0) return fail("no world named " + m_eo.world);
    }
    if (m_eo.record < 0) m_eo.record = EDGAME_DEFAULT_WORLD;
    const ce::WorldEntry* pe = m_inst.world(m_eo.record);
    if (!pe) return fail("no world record " + std::to_string(m_eo.record) + " in this installation");
    if (!m_index.load(m_inst, *pe, error)) return fail(error);
    // the project: opened, else made (a mod package folder)
    const cane::fs::path dirProj = m_eo.project.empty() ? cane::userDirectory() / "Editor" / EDGAME_NAME / ce::pathOf(pe->name) : ce::pathOf(m_eo.project);
    std::error_code ec;
    if (cane::fs::exists(dirProj / cane::mods::kManifestName, ec))
    {
        if (!m_proj.open(dirProj, m_inst, error)) return fail(error);
    }
    else if (!m_proj.create(dirProj, ce::utf8(dirProj.filename()), m_inst, error)) return fail(error);
    // the world's parts: the project's over the installation's (no other mods while editing)
    g_disc.SetPartReader([this](const std::string& rel, std::vector<uint8_t>& ab) { return m_proj.readPart(rel, ab); });
    const EditorCleanup partReader{[] { g_disc.SetPartReader(nullptr); }};
    ReloadText();
    if (!m_proj.historyError.empty()) std::printf("editor: %s\n", m_proj.historyError.c_str());
    else if (m_proj.canUndo() || m_proj.canRedo()) std::printf("editor: history: %zu steps kept with the project\n", m_proj.history().size());
    {
        std::stringstream ss(m_eo.script);
        std::string t;
        while (std::getline(ss, t, ';'))
        {
            if (t.empty()) continue;
            const auto colon = t.find(':');
            m_ascript.push_back({t.substr(0, colon), colon == std::string::npos ? std::string() : t.substr(colon + 1)});
        }
    }
    InitClasses();
    if (!FLoad(error)) return fail(error);
    // Compare with this project as opened, never with a structural reload after
    // an edit, undo or redo. Keep duplicate references separate.
    m_problemsOnOpen.clear();
    for (const PROBLEM& p : Validate()) m_problemsOnOpen.emplace(p.oid, p.text);
#if defined(_WIN32) && EDGAME_SLY3
    if (host.TakeCloseRequest() || !host.ParentAlive()) return 0;
#endif
    if (m_fLibraryRun)
    {
        m_fDockOpen = false;
        m_outMode = 1;
        g_display.aspect = DISPASPECT_Fit;
    }
    LoadViewState();
#if EDGAME_SLY3
    LoadAtmosphere();
    if (m_fLibraryRun) { m_fDockOpen = true; m_tabCur = 6; m_tab = 0; }
#endif
    LoadBrushes();
    std::printf("editor: %s (record %d): %zu objects, %zu groups, project %s\n", pe->name.c_str(), m_eo.record, m_psw->aploAll.size(),
                m_index.groups.size(), ce::utf8(m_proj.dir).c_str());

    g_gl.msaa = 4;
    g_display.msaaSamples = 4;
    bool graphicsReady = false;
    bool uiGlfw = false;
    bool uiOpenGL = false;
    ImGuiContext* uiContext = nullptr;
    const EditorCleanup graphics{[&] {
        StopPreview();
#if EDGAME_SLY3
        if (graphicsReady) slyforge::editor_atmosphere::ReleaseAtmosphere();
#endif
        if (uiOpenGL) ImGui_ImplOpenGL3_Shutdown();
        if (uiGlfw) ImGui_ImplGlfw_Shutdown();
        if (uiContext) ImGui::DestroyContext(uiContext);
        if (graphicsReady) g_gl.Terminate();
        else if (g_gl.window)
        {
            // FInit can fail after GLFW creates the window but before all GL entry points are available.
            cane::gl::DestroyContext(g_gl.window);
            glfwDestroyWindow(g_gl.window);
            g_gl.window = nullptr;
            glfwTerminate();
        }
    }};
    bool showOnCreate = !m_eo.fHidden;
#if defined(_WIN32) && EDGAME_SLY3
    if (host.Active())
    {
        showOnCreate = false;
        g_rendererWanted = RENDERER::OpenGL;
        g_display.fNativeOpenGLPresentation = true;
    }
#endif
#if EDGAME_SLY3
    graphicsReady = g_gl.FInit(m_eo.width, m_eo.height, showOnCreate, "SafeHouse Map Editor - " EDGAME_NAME, error, m_fLibraryRun);
#else
    graphicsReady = g_gl.FInit(m_eo.width, m_eo.height, showOnCreate, "SafeHouse Map Editor - " EDGAME_NAME, error);
#endif
    if (!graphicsReady) return fail(error);
#if defined(_WIN32) && EDGAME_SLY3
    if (host.Active() && !host.Attach(g_gl.window))
        return fail("the SDK viewport could not attach the native editor window");
    if (m_fLibraryRun && host.Active()) host.EnableChildInputFocus(g_gl.window);
#endif
    // (a hidden window is never shown: a Wayland compositor sends it no frame callbacks, so a vsync'd swap would wait
    // forever, e.g. while the screen is off; hidden runs swap without waiting)
    if (m_eo.fHidden) cane::gl::SwapInterval(0);
#if EDFEAT_MODELS
    AllowTextureModStreaming(false);   // (the project's textures are read again after each texture edit: nothing in flight)
#endif
    BuildSceneGpu(m_scene);
    ApplyProjectTextures();
    // Start above the level, looking towards the placed models.
    {
        glm::vec3 sum(0.0f);
        int c = 0;
        for (ALO* palo : m_apalo)
            if (palo)
                if (const glm::vec3 p = PosWorld(palo); glm::length(p) > 1.0f) { sum += p; ++c; }
        const glm::vec3 mid = c ? sum / float(c) : glm::vec3(0.0f);
        m_cam.pos = mid + glm::vec3(-3000, 0, 1800);
        m_cam.pitch = -25;
#if EDGAME_SLY3
        // Some worlds have solid scenery right around the centroid. Prefer a long, clear
        // sightline towards walkable ground over a view through the nearest wall.
        if (m_fLibraryRun && c)
        {
            glm::vec3 ground;
            FSnapDown(mid, ground);
            float bestYaw = 0;
            float best = -1;
            for (int i=0; i<12; ++i)
            {
                m_cam.yaw = float(i*30);
                const auto dir = m_cam.Dir();
                const auto candidate = mid - dir * 5200.f;
                const auto end = candidate + dir * 15500.f;
                LSG hit{};
                if (!PsoeHitTestLineObjects(0,candidate,end,m_apsoeLevel,&hit) || !(hit.t0 > .13f && hit.t0 < 1.f)) continue;
                const float score = 1.f - std::abs(hit.t0 - .48f);
                if (score > best) { best = score; bestYaw = m_cam.yaw; m_cam.pos = candidate; }
            }
            m_cam.yaw = bestYaw;

            // A clear ray can point through a gap between rooms, across a
            // canal or below the playable area. Count occupied view sectors
            // using actual model centres. A single busy prop gets one vote.
            // Keep the default pose if the centre is already useful.
            std::vector<glm::vec3> landmarks;
            for (std::size_t k=0;k<m_apalo.size() && k<m_scene.aglobset.size();++k)
            {
                const auto& set=m_scene.aglobset[k];
                if (!m_apalo[k] || !set.pglobset || set.irtgt>=0 || !(set.gAlpha>0.f) ||
                    FUnplacedTemplate(m_apalo[k]) || FHidden(m_apalo[k])) continue;
                for (std::size_t n=0;n<set.pglobset->aglob.size() && n<set.amatGlob.size();++n)
                {
                    const auto& g=set.pglobset->aglob[n];
                    if (!(g.sRadius>=12.f && g.sRadius<1500.f) || !ScenePickableGlob(set,n)) continue;
                    const auto p=glm::vec3(set.amatGlob[n]*glm::vec4(g.posCenter,1.f));
                    if (glm::length(p-mid)<30000.f) landmarks.push_back(p);
                    break;
                }
            }
            if (landmarks.size()>=5)
            {
                const auto coverage=[&](const CAMERA& view) {
                    const auto forward=view.Dir();
                    const auto side=glm::normalize(glm::cross(forward,glm::vec3(0,0,1)));
                    const auto up=glm::cross(side,forward);
                    bool occupied[5][7]{};
                    int score=0;
                    for (const auto& p:landmarks)
                    {
                        const auto v=p-view.pos;
                        const float z=glm::dot(v,forward);
                        if (!(z>300.f && z<15500.f)) continue;
                        const float x=glm::dot(v,side)/z, y=glm::dot(v,up)/z;
                        if (!(std::abs(x)<.75f && std::abs(y)<.42f)) continue;
                        const int col=std::min(6,int((x+.75f)*7/1.5f));
                        const int row=std::min(4,int((y+.42f)*5/.84f));
                        if (occupied[row][col]) continue;
                        occupied[row][col]=true;
                        score+=1+(std::abs(row-2)<2 && std::abs(col-3)<2 ? 2 : 0);
                    }
                    return score;
                };
                const auto original=coverage(m_cam);
                int filled=original;
                if (filled<23)
                {
                    const auto initial=m_cam;
                    for (float turn : {0.f,25.f,-25.f,55.f,-55.f,90.f,-90.f,135.f,-135.f,180.f})
                        for (float tilt : {-16.f,-5.f,-32.f,-48.f})
                        {
                            CAMERA candidate=initial;
                            candidate.yaw+=turn;
                            candidate.pitch=tilt;
                            const int score=coverage(candidate);
                            if (score<=filled || score<original+4) continue;
                            LSG hit{};
                            if (PsoeHitTestLineObjects(0,candidate.pos,candidate.pos+candidate.Dir()*3600.f,m_apsoeLevel,&hit)
                                && hit.t0>=0.f && hit.t0<.32f) continue;
                            m_cam=candidate;
                            filled=score;
                        }
                }
                // On perimeter levels the centroid may be in open water.
                // Approach the scenery only over an unobstructed stretch.
                if (original<23 && filled<27 && !m_apsoeLevel.empty())
                {
                    const auto from=m_cam;
                    const auto travel=glm::normalize(glm::vec3(from.Dir().x,from.Dir().y,0.f));
                    for (float distance : {2200.f,4200.f,6400.f,8600.f})
                    {
                        CAMERA nearView=from;
                        nearView.pos+=travel*distance;
                        LSG barrier{};
                        if (PsoeHitTestLineObjects(0,from.pos,nearView.pos+travel*350.f,m_apsoeLevel,&barrier)) break;
                        for (float tilt : {-16.f,-25.f,-36.f})
                        {
                            nearView.pitch=tilt;
                            const auto score=coverage(nearView);
                            if (score<filled+3) continue;
                            LSG hit{};
                            if (PsoeHitTestLineObjects(0,nearView.pos,nearView.pos+nearView.Dir()*1250.f,m_apsoeLevel,&hit)) continue;
                            filled=score;
                            m_cam=nearView;
                        }
                    }
                }
                if (m_fScripted || !m_ascript.empty()) std::printf("editor: opening view sectors %d -> %d, yaw %.1f pitch %.1f\n",
                    original,filled,m_cam.yaw,m_cam.pitch);
            }
        }
#endif
    }
    m_cam.sFar = 1e6f;

    // the getting-started panel at the first starts (until turned off in it; <user dir>/Editor/editor.ini)
    const bool sdk = m_eo.sdkParentWindow != 0;
    const cane::fs::path pathIni = cane::userDirectory() / "Editor" / "editor.ini";
    {
        std::vector<uint8_t> ab;
        if (ce::readFile(pathIni, ab)) m_fHelpAtStart = std::string(ab.begin(), ab.end()).find("help_at_start=0") == std::string::npos;
        m_fShowHelp = m_fHelpAtStart && !m_eo.fHidden && !sdk && m_ascript.empty();
    }
#if defined(_WIN32) && EDGAME_SLY3
    const std::string sdkLanguage = host.Language();
    FSetEditorLanguage(sdkLanguage.empty() ? "en" : sdkLanguage);
#elif EDGAME_SLY3
    FSetEditorLanguage("en");
#else
    FSetEditorLanguage(m_eo.language);   // (editor_lang.inc: the launcher's language)
#endif
    IMGUI_CHECKVERSION();
    uiContext = ImGui::CreateContext();
    if (!uiContext) return fail("could not create the editor UI context");
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    ImFontConfig fc;
    fc.FontDataOwnedByAtlas = false;
    // (Latin-1 and the Windows-1252 marks the games' text has: ’ “ ” … – — € œ ...; ImGui's default stops at U+00FF)
    static const ImWchar s_aranges[] = {0x0020, 0x00FF, 0x0152, 0x0153, 0x0160, 0x0161, 0x0178, 0x0178, 0x017D, 0x017E, 0x0192, 0x0192, 0x02C6, 0x02C6,
                                        0x02DC, 0x02DC, 0x2013, 0x2014, 0x2018, 0x201E, 0x2020, 0x2022, 0x2026, 0x2026, 0x2030, 0x2030, 0x2039, 0x203A,
                                        0x20AC, 0x20AC, 0x2122, 0x2122, 0};
    const float fontSize = sdk ? 16.0f : 17.0f;
    io.Fonts->AddFontFromMemoryTTF(const_cast<unsigned char*>(cane_font), int(sizeof(cane_font)), fontSize, &fc, s_aranges);
    AddEditorLanguageFonts(io, fontSize);
    st::apply(1.0f, sdk);
    uiGlfw = ImGui_ImplGlfw_InitForOpenGL(g_gl.window, true);
    if (!uiGlfw) return fail("could not initialize editor input");
    uiOpenGL = ImGui_ImplOpenGL3_Init("#version 330");
    if (!uiOpenGL) return fail("could not initialize the editor's OpenGL UI");
    const auto showReadyStatus = [&] {
#if EDGAME_SLY3
        if (m_fLibraryRun && (EditorLanguage() == "nl" || EditorLanguage() == "en"))
        {
            Status(Fmt(EditorLanguage() == "nl" ? "Klaar  ·  %d objecten  ·  Bewegen met rechtermuisknop + WASD" :
                                                   "Ready  ·  %d objects  ·  Move with right mouse + WASD", int(m_psw->aploAll.size())));
            return;
        }
#endif
        Status(Fmt(T("ready: %d objects. Right mouse + WASD flies, click picks, W / E / R move / rotate / scale."), int(m_psw->aploAll.size())));
    };
    showReadyStatus();

#if defined(_WIN32) && EDGAME_SLY3
    const auto signalActiveTool = [&] {
        static constexpr const char* gizmos[] = {"move", "rotate", "scale"};
        if (m_fLibraryRun) host.SignalTool(m_tool == 0 ? "select" : gizmos[std::clamp(m_gizmo, 0, 2)]);
    };
    double nextLanguageCheck = 0.0;
#endif

#if EDGAME_SLY3
    // Keep a preview clock separate from game time, which is paused in the editor.
    // Hidden windows and long world loads must not make animated fog jump.
    double environmentSeconds=0;
    const SW* lightWorld=nullptr;
    std::vector<LO*> fogLights;
    int lastFogCones=-1;
#endif
    double tLast = glfwGetTime();
    while (!m_fQuit && !glfwWindowShouldClose(g_gl.window))
    {
        glfwPollEvents();
#if defined(_WIN32) && EDGAME_SLY3
        if (!host.ParentAlive()) break;
        if (host.Active())
        {
            host.Resize();
            const double now = glfwGetTime();
            if (now >= nextLanguageCheck)
            {
                nextLanguageCheck = now + 0.2;
                const std::string language = host.Language();
                if (!language.empty() && language != EditorLanguage() && FSetEditorLanguage(language)) showReadyStatus();
            }
            if (m_fLibraryRun)
            {
                ApplySdkModelEdit();
                const auto request = host.TakeAction();
                switch (request.action)
                {
                case SdkEditorAction::Select: m_tool = 0; break;
                case SdkEditorAction::Move: m_tool = 1; m_gizmo = 0; break;
                case SdkEditorAction::Rotate: m_tool = 1; m_gizmo = 1; break;
                case SdkEditorAction::Scale: m_tool = 1; m_gizmo = 2; break;
                case SdkEditorAction::Frame: FrameSelected(); break;
                case SdkEditorAction::Top: SetTopView(true); break;
                case SdkEditorAction::TopFit: SetTopView(true,true); break;
                case SdkEditorAction::Perspective: SetTopView(false); break;
                case SdkEditorAction::WaterBounds:
                {
                    std::string payload="{}";
                    try
                    {
                        ALO* anchor=!m_ownedWater.empty() ? m_ownedWater.front() :
                            !m_waterSurfaces.empty() ? m_waterSurfaces.front() : nullptr;
                        slyforge::Atmosphere snapshot,check;
                        if (anchor && CollectWaterAnchor(anchor,true,m_waterSurfaces,m_apalo,m_scene,
                            glm::vec2(glm::mat3(MatWorld(anchor))*WaterFlow(anchor)),snapshot,nullptr))
                        {
                            const auto profile=slyforge::atmosphere_file::encode(snapshot,m_eo.record);
                            if (slyforge::atmosphere_file::decode(profile,m_eo.record,check) && check==snapshot)
                                payload=profile.dump();
                        }
                    }
                    catch (const std::exception&) { payload="{}"; }
                    host.SignalWaterBounds(payload);
                    break;
                }
                case SdkEditorAction::ReloadAtmosphere:
                {
                    bool ok=false;
                    try
                    {
                        ok=LoadEditorAtmosphere(m_proj.dir,m_eo.record,m_atmosphere,m_savedAtmosphere,
                                                m_stagedAtmosphere,m_atmosphereWriteFailed,false);
                    }
                    catch (const std::exception&) { ok=false; }
                    host.SignalEnvironmentReloaded(ok);
                    break;
                }
                case SdkEditorAction::WorldTools:
                    if (m_tabCur == 6 || m_tabCur == 12 || m_tabCur == 14 || m_tabCur == 15 || m_tabCur == 16 || m_tabCur == 17) { m_fDockOpen = true; m_tab = 11; }
                    else m_fDockOpen = !m_fDockOpen;
                    SaveViewState(); break;
                case SdkEditorAction::WorldPanel:
                    m_fDockOpen = !m_fDockOpen || m_tabCur != request.tab;
                    if (m_fDockOpen)
                    {
                        m_tab = request.tab;
                        if (m_tab == 6) { m_paletteArea = -1; m_paletteAdvanced = false; }
                    }
                    SaveViewState();
                    break;
                case SdkEditorAction::CanvasOnly: m_fLibraryViewOnly = true; break;
                case SdkEditorAction::CanvasWithPanels: m_fLibraryViewOnly = false; break;
                case SdkEditorAction::Help: m_fShowHelp = !m_fShowHelp; m_fShowKeys = false; break;
                case SdkEditorAction::Duplicate: DuplicateSelection(); break;
                case SdkEditorAction::Copy: CopySelection(); break;
                case SdkEditorAction::Paste: Paste(false); break;
                case SdkEditorAction::Undo: Undo(); break;
                case SdkEditorAction::Redo: Redo(); break;
                case SdkEditorAction::Focus:
                    if (LO* object = PloOid(request.oid))
                    {
                        Select(object);
                        FrameSelected();
                        m_fOutScroll = true;
                        Status(Fmt(T("Object %d selected"), request.oid));
                    }
                    else Status(Fmt(T("Object %d is not in this world"), request.oid));
                    break;
                case SdkEditorAction::None: break;
                }
                signalActiveTool();
            }
#if EDFEAT_MISSIONS
            if (host.Ready() && m_fLibraryRun) PumpSdkMissions(ce::pathOf(m_eo.sdkDirectory));
#endif
            if (host.Ready() && m_fLibraryRun) PumpSdkSceneHierarchy(ce::pathOf(m_eo.sdkDirectory));
            const bool saveRequested = host.TakeSaveRequest();
            const bool saved = saveRequested && !m_fScriptDirty && FSave();
            host.SignalDirty(m_proj.dirty() || m_fScriptDirty, m_proj.hasWorldParts() || m_fScriptDirty);
            if (host.Ready() && m_fLibraryRun)
                host.PumpRecovery(m_proj, m_inst, m_fScriptDirty, [&](cane::mods::Manifest& metadata) {
#if EDFEAT_CUSTOMTASKS
                    PopulateCustomTasks(metadata, false);
#endif
                });
            if (saveRequested)
            {
                const std::string message = saved ? ce::utf8(m_proj.dir) : m_fScriptDirty
                    ? T("Apply the pending script changes in the native editor before saving.")
                    : m_fProblemsOpen ? ProblemSummary() + ". " + T("Review the native editor's Problems panel before saving.") : m_status;
                if (!host.FinishSave(saved, message)) Status("the SDK save result could not be written");
            }
            if (host.TakeCloseRequest()) break;
            if (host.Ready() && !host.ParentVisible())
            {
                glfwWaitEventsTimeout(0.06);
                tLast = glfwGetTime();
                continue;
            }
        }
#endif
        const double t = glfwGetTime();
        const float dt = float(std::min(0.1, t - tLast));
        tLast = t;
        int fbw = 0, fbh = 0;
        glfwGetFramebufferSize(g_gl.window, &fbw, &fbh);
        if (!m_fLibraryRun && fbw > 0 && fbh > 0 && (fbw != g_display.outputWidth || fbh != g_display.outputHeight)) LayoutDisplay(fbw, fbh);
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
#if EDGAME_SLY3
        if (m_gesture.frame)
        {
            const int frame = m_gesture.frame++;
            const auto p = frame < 4 ? m_gesture.start : m_gesture.end;
            io.AddMousePosEvent(p.x, p.y);
            if (frame == 2 || frame == 8) io.AddMouseButtonEvent(m_gesture.right ? ImGuiMouseButton_Right : ImGuiMouseButton_Left, frame == 2);
            if (m_gesture.cancel && (frame == 6 || frame == 7)) io.AddKeyEvent(ImGuiKey_Escape, frame == 6);
            if (frame == 9) m_gesture.frame = 0;
        }
        m_prefabRow = {};
#endif
        ImGui::NewFrame();
        if (m_fLibraryRun) LayoutForgeView(fbw, fbh);
#if EDGAME_SLY3
        if (m_fLibraryRun)
        {
            if (m_top.pending) SetTopView(true,true);
            if (m_top.active && m_top.fit) FitTopView();
            if (!io.WantCaptureKeyboard && !io.WantTextInput && !io.KeyCtrl && !io.KeyAlt &&
                !ImGui::IsAnyItemActive() && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup) &&
                ImGui::IsKeyPressed(ImGuiKey_Keypad7,false)) SetTopView(!m_top.active);
        }
#endif
        SyncSelection();
        CameraInput(dt);
#if defined(_WIN32) && EDGAME_SLY3
        signalActiveTool();
        if (m_fLibraryRun && host.Active())
        {
            if (ImGui::IsKeyPressed(ImGuiKey_F11, false)) host.RequestFocusToggle();
            if (io.KeyCtrl && !io.WantCaptureKeyboard && ImGui::IsKeyPressed(ImGuiKey_S, false)) host.RequestProjectSave();
        }
#endif
        UpdateLookThrough();
        if (!m_fLibraryRun)
        {
            DrawMenu();
            DrawToolStrip();
        }
#if EDGAME_SLY3
        if (!m_fLibraryRun || m_forgeLayout.hierarchy.size().x > 0) DrawOutliner();
        if (!m_fLibraryRun) DrawInspector();
#else
        if (!m_fLibraryRun || !m_fLibraryViewOnly)
        {
            if (!m_fSdkSceneHierarchy || m_fSdkSceneFilters) DrawOutliner();
            DrawInspector();
        }
#endif
#if EDGAME_SLY2
        if (!FTimelineOpen()) DrawWorldPanel();   // (the Timeline dock takes the bottom dock's place while open)
        DrawTimeline();
#else
        if (m_fLibraryRun)
        {
            DrawSceneContext();
            const bool requestPlay=DrawSceneTools();
#if defined(_WIN32) && EDGAME_SLY3
            if (requestPlay && host.Active() && !host.RequestPlay())
                Status(EnvText("Kan het speelverzoek niet aan Studio doorgeven.","Unable to send the play request to Studio."));
#else
            (void)requestPlay;
#endif
            if (m_top.active) DrawTopToolbar();
            if (m_forgeLayout.inspector.size().x > 0) DrawInspector();
        }
        DrawWorldPanel();
#endif
#if EDGAME_SLY3
        // Keep preview frames free of disk work. Stage a completed gesture once, even
        // when the user leaves this panel without clicking the explicit Apply button.
        if (!ImGui::IsAnyItemActive() && !m_atmosphereWriteFailed && m_atmosphere != m_stagedAtmosphere)
            SaveAtmosphere(false);
#endif
#if defined(_WIN32) && EDGAME_SLY3
        if (m_fLibraryRun && host.Active())
        {
            host.SignalPanel(m_fDockOpen, m_tabCur);
            host.SignalCanvas(m_fLibraryViewOnly);
            host.SignalProjection(m_top.active);
        }
#endif
        DrawStatusBar();
        DrawProblems();
#if defined(_WIN32) && EDGAME_SLY3
        if (m_requestSaveAfterReview)
        {
            m_requestSaveAfterReview = false;
            host.RequestProjectSave();
        }
#endif
        DrawCheckPanel();
        DrawFileDialogs();
        DrawHelp();
        ImDrawList* sceneOverlay = m_fLibraryRun ? ImGui::GetBackgroundDrawList() : nullptr;
        if (sceneOverlay)
            sceneOverlay->PushClipRect(m_forgeLayout.viewport.min, m_forgeLayout.viewport.max, true);
#if EDGAME_SLY2
        // (the cutscene timeline looking through the scene's camera: its picture as the game shows it, no markers)
        if (!FCutsceneLooking())
#endif
        {
#if EDGAME_SLY3
            if (m_fLibraryRun && m_plSel) DrawSelectionOutline();
#endif
            DrawMarkers();
            DrawCameraFrusta();
            DrawPatrols();
#if EDGAME_SLY2
            DrawEntries();
            DrawGuests();
#endif
        }
        DrawBrushEdit();
#if EDGAME_SLY3
        if (!m_top.active)
#endif
        if (!m_fLibraryRun || !m_fLibraryViewOnly) DrawCameraPanel();
        // A path knot consumes the press, including a second press on the active knot.
        if (m_axisDrag < 0 && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !io.WantCaptureMouse
            && FViewContains(io.MousePos))
        {
            m_fClickPending = true;
            m_mouseDown = io.MousePos;
        }
        DrawPaths();
        DrawGizmo();
#if EDGAME_SLY3
        if (m_top.active)
        {
            TopNpcLayer(m_forgeLayout.viewport.min, m_forgeLayout.viewport.max, false);
            DrawTopScale();
        }
#endif
        if (sceneOverlay)
        {
            sceneOverlay->PopClipRect();
            sceneOverlay->AddRect(m_forgeLayout.viewport.min, m_forgeLayout.viewport.max, st::u32(st::forge::line));
        }
        // a click picks (Ctrl / Shift: several); a drag from empty space draws a box (the select tool, or Alt+drag)
        if (m_fClickPending && m_axisDrag >= 0) m_fClickPending = false;
        if (m_fClickPending)
        {
            const float d = std::hypot(io.MousePos.x - m_mouseDown.x, io.MousePos.y - m_mouseDown.y);
            if (d > 6.0f && (m_tool == 0 || io.KeyAlt)) m_fBoxDrag = true;
            ImVec2 endpoint = io.MousePos;
            if (m_fLibraryRun && m_fBoxDrag)
            {
                const st::forge::Pane& view = m_forgeLayout.viewport;
                endpoint.x = std::clamp(endpoint.x, view.min.x, view.max.x);
                endpoint.y = std::clamp(endpoint.y, view.min.y, view.max.y);
            }
            if (m_fBoxDrag)
            {
                ImDrawList* dlb = ImGui::GetForegroundDrawList();
                dlb->AddRectFilled(m_mouseDown, endpoint, st::u32(st::accent, 0.12f));
                dlb->AddRect(m_mouseDown, endpoint, st::u32(st::accent, 0.9f), 0, 0, 1.5f);
            }
            if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
            {
                if (m_fBoxDrag) BoxSelect(m_mouseDown, endpoint, io.KeyShift || io.KeyCtrl);
                else if (d <= 6.0f) Pick(m_mouseDown.x, m_mouseDown.y);
                m_fClickPending = m_fBoxDrag = false;
            }
        }
        ApplyVisibility();
        ImGui::Render();
        UpdateShaderAnimations(float(t), dt);
        RenderPendingThumbs();
        PollOtherLevel();
        PollState();
        ApplyStatePoses();
#if EDGAME_SLY3
        // Preview tiles use these same scene entries. Suppress unplaced
        // definitions only in the world passes, then restore their exact state.
        std::vector<int> suppressed;
        suppressed.reserve(m_aiSceneHidden.size());
        for (int k : m_aiSceneHidden)
            if (std::size_t(k) < m_scene.aglobset.size() && m_scene.aglobset[k].fTransform)
            {
                suppressed.push_back(k);
                m_scene.aglobset[k].fTransform = false;
            }
#endif
        RenderCameraPreview();
        CAMERA viewCamera = m_cam;
#if EDGAME_SLY3 && EDFEAT_CURVES
        // Framing a level-wide path takes the editor camera beyond the normal
        // draw distance. Keep the world under that route visible in this pass.
        if (m_fLibraryRun && m_fShowPaths && m_plSel && !m_cam.fMat)
        {
            const auto selected = m_mpobj.find(m_plSel);
            if (selected != m_mpobj.end() && selected->second.ipath >= 0 && FHasMatrix(m_plSel))
            {
                const float range = glm::distance(m_cam.pos, PosWorld(m_plSel));
                viewCamera.rMRDAdjust = std::max(viewCamera.rMRDAdjust, std::clamp(range / 5000.f, 1.f, 96.f));
            }
        }
#endif
#if EDGAME_SLY3
        if (m_top.active)
        {
            auto mapOpts = m_opts;
            mapOpts.fFog = mapOpts.fShadows = mapOpts.fCelBorders = false;
            RenderScene(m_scene, viewCamera, mapOpts);
        }
        else
#endif
        RenderScene(m_scene, viewCamera, m_opts);
#if EDGAME_SLY3
        for (int k : suppressed) m_scene.aglobset[k].fTransform = true;
        if (!m_top.active && m_atmosphere.enabled())
        {
            environmentSeconds+=std::max(dt,0.f);
            std::array<slyforge::FogCone,4> cones{};
            int count=0;
            if (m_atmosphere.fog && m_atmosphere.fogOpacity>0 && m_atmosphere.fogDensity>0)
            {
                if (lightWorld!=m_psw.get())
                {
                    lightWorld=m_psw.get();
                    fogLights=AploLights(lightWorld);
                }
                // Use the same axis and angle as lightsw.cpp. A guard detector,
                // an omnidirectional bulb or a sun light is not a flashlight.
                std::array<float,4> distances{};
                for (const LO* light : fogLights)
                {
                    if (!light->fInWorld || light->fLightOwned || FHidden(light) || FUnplacedTemplate(light)) continue;
                    const auto p=LightParamsOfLo(light);
                    if (p.kind!=0 || !(p.angle>0 && p.angle<180) || !(p.sFar>0) ||
                        !(std::max(p.hsv[2],p.strength)>0) || (p.fNoBake && p.fNoContext)) continue;
                    const auto transform=MatWorld(light);
                    const glm::vec3 origin(transform[3]), direction(transform[0]);
                    const auto delta=origin-viewCamera.pos;
                    const float distance=glm::dot(delta,delta);
                    const float reach=m_atmosphere.fogFar+p.sFar;
                    if (!std::isfinite(distance) || distance>reach*reach ||
                        !(glm::dot(direction,direction)>1e-8f)) continue;
                    int slot=0;
                    while (slot<count && distances[slot]<=distance) ++slot;
                    if (slot>=4) continue;
                    for (int j=std::min(count,3);j>slot;--j) { distances[j]=distances[j-1]; cones[j]=cones[j-1]; }
                    distances[slot]=distance;
                    cones[slot]={origin,p.sFar,direction,std::cos(glm::radians(std::max(30.f,p.angle)*.5f))};
                    count=std::min(4,count+1);
                }
                if (m_fScripted && count!=lastFogCones)
                {
                    std::printf("editor: fog lights=%zu cones=%d preview=%.3fs\n",fogLights.size(),count,environmentSeconds);
                    lastFogCones=count;
                }
            }
            slyforge::editor_atmosphere::DrawAtmosphere(m_atmosphere,viewCamera,float(environmentSeconds),cones.data(),count);
        }
#endif
        g_gl.Present();
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glViewport(0, 0, fbw, fbh);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        if (!m_shotPending.empty()) { glFinish(); Screenshot(m_shotPending); m_shotPending.clear(); }
        // (a hidden window is never shown: no swap, which a Wayland compositor may hold back forever for an unmapped
        // surface (seen with the screen off); screenshots read the drawn frame before this point)
        if (!m_eo.fHidden) cane::gl::SwapBuffers(g_gl.window);
        else glFinish();
#if defined(_WIN32) && EDGAME_SLY3
        if (host.Active() && fbw > 0 && fbh > 0)
        {
            host.SignalLanguage(EditorLanguage());
            host.SignalReady();
        }
#endif
        FRunScript();
        if (static const bool s_fFrames = std::getenv("SLY2N_EDFRAMES") != nullptr; s_fFrames)   // (debug: each frame's time)
            std::fprintf(stderr, "editor frame %.3f s, step %zu\n", glfwGetTime() - t, m_iscript);
    }
    if (m_proj.dirty()) std::printf("editor: closed with unsaved edits (not saved)\n");
    {
        const std::string ini = std::string("help_at_start=") + (m_fHelpAtStart ? "1" : "0") + "\n";
        std::vector<uint8_t> abOld;
        if (!ce::readFile(pathIni, abOld) || std::string(abOld.begin(), abOld.end()) != ini) ce::writeFile(pathIni, std::vector<uint8_t>(ini.begin(), ini.end()));
    }
    return 0;
}
}  // namespace edimpl

#include "editor_lang.inc"
#include "editor_types.inc"
#include "editor_exist.inc"
#include "editor_camera.inc"
#include "editor_brush.inc"
#include "editor_assets.inc"
#include "editor_guard.inc"
#if EDGAME_SLY3
#include "editor_top_npcs.inc"
#endif
#include "editor_build.inc"
#include "editor_states.inc"
#include "editor_newlevel.inc"
#include "editor_guests.inc"
#include "editor_prefab.inc"
#include "editor_lighting.inc"
#if EDGAME_SLY3 && EDFEAT_OPTIONS
#include "editor_light_details.inc"
#endif
#if EDGAME_SLY3
#include "editor_water.inc"
#include "editor_atmosphere.inc"
#endif
#include "editor_sound.inc"
#include "editor_check.inc"
#include "editor_everything.inc"
#include "editor_brushedit.inc"

using namespace edimpl;

int EditorMain(const EDITOROPTS& eo)
{
    // (ImGui draws with OpenGL: the editor always runs on the OpenGL renderer)
    setenv(EDGAME_RENDERER_ENV, "opengl", 1);
    CEditor editor(eo);
    return editor.Run();
}

#if defined(_WIN32) && EDGAME_SLY3
int EditorMain(const EDITOROPTS& eo, std::string* sdkError)
{
    // The DLL starts with a fresh renderer and the SDK host chooses OpenGL without changing process environment.
    CEditor editor(eo);
    return editor.Run(sdkError);
}
#endif

#else

int EditorMain(const EDITOROPTS&)
{
    std::fprintf(stderr, "this build has no map editor (it is part of the desktop builds started from the SafeHouse launcher)\n");
    return 2;
}

#endif
