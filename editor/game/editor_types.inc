// The map editor's object types (notes/EDITOR_PLAN.md): every object gets a type from its class (and, for the guards'
// family, its shared group's name), a friendly name, an icon and a vis group; the visibility of types, vis groups and
// objects (hide / show / isolate); the outliner; the selection of several objects (click + Ctrl / Shift, box select,
// select by type), their duplicate / delete / copy / paste; snapping; the tool strip and the status bar.
// Included by editor_shell.inc (both games; the class numbers are Sly 2's through EDCID).

namespace edimpl
{

// (InfoOfType, SzVisGroup, Lower, PrettyGroupName: editor_objtypes.h)

std::string CEditor::GroupNameOf(const LO* plo) const
{
    return plo && plo->igrp >= 0 && plo->igrp < int(m_index.groups.size()) ? m_index.groups[std::size_t(plo->igrp)].name : std::string();
}

OBJTYPE CEditor::TypeOfLo(const LO* plo) const
{
    if (!plo) return OT_Other;
    if (const auto it = m_mptype.find(plo); it != m_mptype.end()) return it->second;
    const bool fLevel = plo->igrp >= 0 && plo->igrp < int(m_index.groups.size()) && m_index.groups[std::size_t(plo->igrp)].level;
    const OBJTYPE ot = OtOfLo(plo, Lower(GroupNameOf(plo)), fLevel);   // (editor_objtypes.h)
    m_mptype[plo] = ot;
    return ot;
}

std::string CEditor::NameOfObject(const LO* plo) const
{
    if (!plo) return std::string();
    const OBJTYPE ot = TypeOfLo(plo);
#if EDGAME_SLY3
    // A streaming proxy itself is a location. Its visible body is attached
    // by gameplay. Expose the target, not just the group containing the proxy.
    if (m_fLibraryRun && ot == OT_Proxy && m_psw)
    {
        if (plo->Cid() == sly3::CID_PROXY)
            if (const auto name = PlacementName(const_cast<LO*>(plo)); !name.empty()) return name;
        const auto it = m_psw->mpproxy.find(const_cast<LO*>(plo));
        if (it != m_psw->mpproxy.end() && it->second.iwe >= 0 && it->second.iwe < int(m_psw->awe.size()))
        {
            const auto group = m_psw->awe[it->second.iwe].StrName();
            if (!group.empty())
            {
                const bool onDemand = plo->U32Field(0, 0xE4) != 0;
                const bool nl = EditorLanguage() == "nl";
                return PrettyGroupName(group) + (onDemand ? (nl ? " · op aanvraag" : " · on demand") :
                                                           (nl ? " · bij nadering" : " · on approach"));
            }
        }
    }
#endif
    // a job: its name in the world's text
    if (ot == OT_Job)
    {
        int id = 0;
        if (FOptionInt(const_cast<LO*>(plo), EDEOPID(1245), id) && id > 0)
            if (const std::string s = StrText(id); !s.empty()) return s;
    }
    // a brush: its shape
    for (const BRUSH& b : m_abrush)
        if (b.oid == plo->oid)
        {
            static const char* const s_a[] = {"Block", "Ramp", "Stairs", "Cylinder", "Floor", "Crawl tunnel", "Mesh"};
            return std::string(T("Brush")) + ": " + T(s_a[std::clamp(b.shape, 0, 6)]) + " " + std::to_string(plo->oid);
        }
    // an instance's root (or a shared group's object): the group's name as words (the characters' own names)
    const LO* root = plo;
    while (root->paloParent) root = root->paloParent;
    const bool fLevel = plo->igrp >= 0 && plo->igrp < int(m_index.groups.size()) && m_index.groups[std::size_t(plo->igrp)].level;
    if (!fLevel && root == plo)
        if (const std::string g = GroupNameOf(plo); !g.empty())
        {
            // the group's model (a character, a prop) by the group's name; its other objects (sensors, paths, ...)
            // by their type and the group's name
            if (FIsLoDerivedFrom(const_cast<LO*>(plo), EDCID(0x30))) return PrettyGroupName(g);
            return std::string(T(InfoOfType(ot).name)) + " (" + PrettyGroupName(g) + ")";
        }
    // the class's own name when the port knows it (Ledge, Pipe, Rail, Use, ...), else the type's
    if (plo->Cid() == EDCID(0x1B)) return std::string(T("Crawl space")) + " " + std::to_string(plo->oid);
    if (ot == OT_Traversal || ot == OT_Path || ot == OT_Sensor || ot == OT_Door || ot == OT_Button || ot == OT_Volume || ot == OT_Trigger)
        if (const char* sz = SzClass(plo->Cid()); sz && std::strncmp(sz, "CID_", 4) != 0)
        {
            std::string n = sz;
            for (std::size_t i = 1; i < n.size(); ++i) n[i] = char(std::tolower(static_cast<unsigned char>(n[i])));
            return n + " " + std::to_string(plo->oid);
        }
    return std::string(T(InfoOfType(ot).name)) + " " + std::to_string(plo->oid);
}

// ---- visibility

bool CEditor::FHidden(const LO* plo) const
{
    if (!plo) return true;
#if EDGAME_SLY3
    if (const auto owner=m_sceneProxyOwners.find(plo); owner!=m_sceneProxyOwners.end())
        return FHidden(owner->second);
#endif
    if (m_visCached != m_visVersion) { m_mphidden.clear(); m_visCached = m_visVersion; }
    if (const auto it = m_mphidden.find(plo); it != m_mphidden.end()) return it->second;
#if EDGAME_SLY3
    const bool f = sceneview::HiddenInView(plo, !m_setIsolate.empty(), [&](const LO* p) {
        const auto type = TypeOfLo(p);
        return m_afTypeHidden[type] || m_afVgHidden[InfoOfType(type).vg] ||
            (!m_setHidden.empty() && m_setHidden.count(KeyOfLo(p))) || FStateHides(p);
    }, [&](const LO* p) { return m_setIsolate.count(KeyOfLo(p)) != 0; });
#else
    bool f = false;
    const OBJTYPE ot = TypeOfLo(plo);
    if (m_afTypeHidden[ot] || m_afVgHidden[InfoOfType(ot).vg] || m_setHidden.count(KeyOfLo(plo)) || FStateHides(plo)) f = true;
    else if (plo->paloParent) f = FHidden(plo->paloParent);
    // isolation: shown only when it or an ancestor is isolated
    if (!f && !m_setIsolate.empty())
    {
        bool fIn = false;
        for (const LO* p = plo; p && !fIn; p = p->paloParent) fIn = m_setIsolate.count(KeyOfLo(p)) != 0;
        f = !fIn;
    }
#endif
    m_mphidden[plo] = f;
    return f;
}

// An asset definition is not a placement. A child can have a local offset
// from the group's pivot, and a real instance can sit at the world origin.
bool CEditor::FUnplacedTemplate(const LO* p) const
{
#if EDGAME_SLY3
    if (!m_fLibraryRun || !p) return false;
    if (const auto it = m_mpobj.find(p); it != m_mpobj.end() && it->second.ipath >= 0) return false;
    // The loader assigns a row to the whole tree of each spare group.
    // Nested effects can have their own proxy IDs even in a spare row.
    for (const LO* owner = p; owner; owner = owner->paloParent)
    {
        if (owner->fSpareNs || (owner->ploNsRow && owner->ploNsRow->fSpareNs))
            return TypeOfLo(owner) != OT_Sky;
        if (owner->paloParent) continue;
        // The game defers the player matrix until spawning. Before that,
        // its body and accessories all share the identity pose.
        if (m_psw && m_psw->mpmatPlayerInstance.count(const_cast<LO*>(owner)) &&
            glm::length(PosWorld(owner)) < .01f) return true;
        // A map/menu symbol is parked only while its proxy has the
        // identity placement. The symbol itself may have a local offset.
        if (owner->oidInstance >= 0 && owner->igrp >= 0 && owner->igrp < int(m_index.groups.size()))
        {
            const auto& group = m_index.groups[owner->igrp].name;
            if (group == "treasure_map_dot_factory" || group == "treasure_map_x_factory" || group == "stock_swf")
            {
                PLACE pl;
                if (FPlace(const_cast<LO*>(owner), pl) && pl.fProxy && MatPlace(pl) == glm::mat4(1.f)) return true;
            }
        }
        // Mission anchors have no namespace. Check the original group and
        // rig role, since PAL and USA assign different IDs. Ordinary level
        // geometry and copies in the project level are not mission anchors.
        if (owner->oidInstance < 0 && !owner->ploNs && !m_mpLoadParent.count(owner) &&
            owner->Cid() == EDCID(0x30) && MatWorld(owner) == glm::mat4(1.f))
        {
            const auto it = m_mpobj.find(owner);
            if (it != m_mpobj.end())
            {
                const auto& file = it->second.relRecord;
                const auto& xf = static_cast<const ALO*>(owner)->axf;
                const bool heist = file.find(" v_ext_heist/") != std::string::npos;
                if (xf.size() == 2 && xf.front()->kind == 1 &&
                    (heist || file.find(" v_ext_canal_chase/") != std::string::npos)) return true;
                if (xf.size() == 1 && xf.front()->kind == 13 &&
                    (heist || file.find(" v_ext_follow/") != std::string::npos)) return true;
            }
        }
        // Only the first object in a placed group has oidInstance. Every
        // other member identifies that placement through its namespace.
        if (owner->ploNs || owner->oidInstance >= 0 || m_mpLoadParent.count(owner)) return false;
        return owner->igrp >= 0 && owner->igrp < int(m_index.groups.size()) &&
               !m_index.groups[owner->igrp].level && TypeOfLo(owner) != OT_Sky;
    }
    return false;
#else
    return false;
#endif
}

#if EDGAME_SLY3
bool CEditor::FActorTemplate(const LO* p) const
{
    if (!m_fLibraryRun || !p) return false;
    while (p->paloParent) p=p->paloParent;
    return IsNonPlayerActor(TypeOfLo(p)) && FUnplacedTemplate(p);
}

static bool FPreviewActorBody(SCENEGLOBSET& actor);
static int ActorPreviewBody(const LO* owner, const std::vector<int>& entries, const SCENE& scene,
                            const std::vector<ALO*>& objects, std::size_t& indices);
static bool MaskActorPreview(SCENEGLOBSET& actor);
#endif

void CEditor::ApplyVisibility()
{
    if (m_visApplied != m_visVersion)
    {
        // what was hidden placed again by the scene's own placement (its afVisible as the object's flags say), then
        // the hidden ones taken out
        if (!m_aiHiddenEntries.empty()) UpdateSceneFromSw(m_scene, m_apalo);
        m_aiHiddenEntries.clear();
        for (std::size_t k = 0; k < m_scene.aglobset.size() && k < m_apalo.size(); ++k)
            if (m_apalo[k] && FHidden(m_apalo[k])) m_aiHiddenEntries.push_back(int(k));
#if EDGAME_SLY3
        // Keep definitions available to the inventory and the classic object list.
        m_aiSceneHidden.clear();
        const bool trace = m_fScripted && std::getenv("SLYFORGE_TRACE_TEMPLATES");
        const int baseOid = m_fLibraryRun ? m_index.maxOid() : 0;
        std::unordered_map<const LO*,std::vector<int>> actors;
        for (std::size_t k = 0; m_fLibraryRun && k < m_scene.aglobset.size() && k < m_apalo.size(); ++k)
        {
            auto* p = m_apalo[k];
            auto& item = m_scene.aglobset[k];
            if (!p || item.irtgt >= 0) continue;
            // A newly dropped actor has no running script. Its saved
            // startup flags show temporary effects and hide the body. Apply
            // the same preview skin as the inventory, only to the draw list.
            const LO* root = p;
            while (root->paloParent) root = root->paloParent;
            if (root->ploNs && root->ploNs->oidInstance > baseOid) root = root->ploNs;
            const bool hidden = FUnplacedTemplate(p);
            if (!hidden && (root->oid > baseOid || root->oidInstance > baseOid) && item.pglobset &&
                IsNonPlayerActor(TypeOfLo(root)) && !FHidden(p) && !FHidden(root))
                actors[root].push_back(int(k));
            if (hidden) m_aiSceneHidden.push_back(int(k));
            if (trace && item.pglobset && item.fTransform)
            {
                const auto pos = PosWorld(p);
                std::size_t visible = 0;
                for (std::size_t j=0; j<item.pglobset->aglob.size(); ++j)
                    if (ScenePickableGlob(item,j)) ++visible;
                if (hidden) std::printf("editor: template k=%zu oid=%d id=%d x=%.1f y=%.1f z=%.1f meshes=%zu group=%s\n",
                    k, int(p->oid), int(p->oidInstance), pos.x, pos.y, pos.z, visible, GroupNameOf(p).c_str());
                else if (visible && glm::length(pos)<750.f)
                    std::printf("editor: nearby k=%zu oid=%d id=%d ns=%d row=%d parent=%d removed=%d inworld=%d xyz=%.1f,%.1f,%.1f meshes=%zu group=%s\n",
                        k, int(p->oid), int(p->oidInstance), p->ploNs ? int(p->ploNs->oid) : -1,
                        p->ploNsRow ? int(p->ploNsRow->oid) : -1, p->paloParent ? int(p->paloParent->oid) : -1,
                        int(p->fRemoved), int(p->fInWorld), pos.x, pos.y, pos.z, visible, GroupNameOf(p).c_str());
            }
        }
        // Gameplay starts the effects separately. Until then, draw the same
        // body as the inventory. An actor can own a separate controller, so
        // select by live root and direct child, never by the reusable OID.
        for (const auto& [root, entries] : actors)
        {
            std::size_t indices = 0;
            const int body = ActorPreviewBody(root, entries, m_scene, m_apalo, indices);
            if (body < 0) continue;
            auto& actor = m_scene.aglobset[body];
            auto original = actor.afVisible;
            FPreviewActorBody(actor);
            if (!MaskActorPreview(actor)) { actor.afVisible.swap(original); continue; }
            for (int k : entries)
                if (k != body)
                {
                    auto& effect = m_scene.aglobset[k];
                    effect.afVisible.assign(effect.pglobset->aglob.size(),0);
                }
            if (trace) std::printf("editor: placed preview oid=%d instance=%d body=%d indices=%zu suppressed=%zu\n",
                int(root->oid),int(root->oidInstance),int(m_apalo[body]->oid),indices,entries.size()-1);
        }
#endif
        m_visApplied = m_visVersion;
        // the selection keeps only what is shown
        std::vector<LO*> a;
        for (LO* p : m_asel)
            if (!FHidden(p)) a.push_back(p);
        if (a.size() != m_asel.size())
        {
            m_asel = a;
            if (m_plSel && !FSelected(m_plSel)) Select(m_asel.empty() ? nullptr : m_asel.back());
        }
    }
    const auto hide = [&](const std::vector<int>& entries) {
        for (int k : entries)
            if (std::size_t(k) < m_scene.aglobset.size()) std::fill(m_scene.aglobset[std::size_t(k)].afVisible.begin(), m_scene.aglobset[std::size_t(k)].afVisible.end(), 0);
    };
    hide(m_aiHiddenEntries);
#if EDGAME_SLY2
    hide(m_aiSceneHidden);
#endif
}

void CEditor::HideSelection(bool fHide)
{
    for (LO* p : m_asel)
    {
        if (fHide) m_setHidden.insert(KeyOfLo(p));
        else m_setHidden.erase(KeyOfLo(p));
        m_setIsolate.erase(KeyOfLo(p));
    }
    if (fHide) ClearSelection();
    InvalidateVis();
    SaveViewState();
}

void CEditor::IsolateSelection()
{
    m_setIsolate.clear();
    for (LO* p : m_asel) m_setIsolate.insert(KeyOfLo(p));
    InvalidateVis();
    Status(m_setIsolate.empty() ? std::string(T("Isolation off")) : std::string(T("Isolated: only the selection is shown (View > Show all ends it)")));
}

void CEditor::ShowAll()
{
    m_setHidden.clear();
    m_setIsolate.clear();
    std::fill(std::begin(m_afTypeHidden), std::end(m_afTypeHidden), false);
    std::fill(std::begin(m_afVgHidden), std::end(m_afVgHidden), false);
    InvalidateVis();
    SaveViewState();
}

// the project's editor/view.json (the game ignores the package's editor/ folder): what is hidden, the snapping
void CEditor::SaveViewState()
{
    nlohmann::json j;
    j["grid"] = m_gridSize;
    j["grid_snap"] = m_fGridSnap;
    j["angle"] = m_angleSnap;
    j["angle_snap"] = m_fAngleSnap;
    j["scale"] = m_scaleSnap;
    j["scale_snap"] = m_fScaleSnap;
    j["dock"] = m_fDockOpen;
    nlohmann::json at = nlohmann::json::array(), av = nlohmann::json::array(), ao = nlohmann::json::array();
    for (int i = 0; i < OT_Max; ++i)
        if (m_afTypeHidden[i]) at.push_back(InfoOfType(OBJTYPE(i)).name);
    for (int i = 0; i < VG_Max; ++i)
        if (m_afVgHidden[i]) av.push_back(SzVisGroup(VISGROUP(i)));
    for (uint64_t k : m_setHidden) ao.push_back(std::to_string(k));
    j["hidden_types"] = at;
    j["hidden_groups"] = av;
    j["hidden_objects"] = ao;
    const std::string s = j.dump(1);
    if (s == m_viewStateLoaded) return;
    m_viewStateLoaded = s;
    ce::writeFile(m_proj.dir / "editor" / "view.json", std::vector<uint8_t>(s.begin(), s.end()));
}

void CEditor::LoadViewState()
{
    std::vector<uint8_t> ab;
    if (!ce::readFile(m_proj.dir / "editor" / "view.json", ab)) return;
    m_viewStateLoaded.assign(ab.begin(), ab.end());
    const nlohmann::json j = nlohmann::json::parse(m_viewStateLoaded, nullptr, false);
    if (!j.is_object()) return;
    m_gridSize = j.value("grid", m_gridSize);
    m_fGridSnap = j.value("grid_snap", m_fGridSnap);
    m_angleSnap = j.value("angle", m_angleSnap);
    m_fAngleSnap = j.value("angle_snap", m_fAngleSnap);
    m_scaleSnap = j.value("scale", m_scaleSnap);
    m_fScaleSnap = j.value("scale_snap", m_fScaleSnap);
    m_fDockOpen = j.value("dock", m_fDockOpen);
    if (j.contains("hidden_types") && j["hidden_types"].is_array())
        for (const auto& v : j["hidden_types"])
            for (int i = 0; i < OT_Max; ++i)
                if (v.is_string() && v.get<std::string>() == InfoOfType(OBJTYPE(i)).name) m_afTypeHidden[i] = true;
    if (j.contains("hidden_groups") && j["hidden_groups"].is_array())
        for (const auto& v : j["hidden_groups"])
            for (int i = 0; i < VG_Max; ++i)
                if (v.is_string() && v.get<std::string>() == SzVisGroup(VISGROUP(i))) m_afVgHidden[i] = true;
    if (j.contains("hidden_objects") && j["hidden_objects"].is_array())
        for (const auto& v : j["hidden_objects"])
            if (v.is_string()) m_setHidden.insert(std::strtoull(v.get<std::string>().c_str(), nullptr, 10));
    InvalidateVis();
}

// ---- selection

void CEditor::SyncSelection()
{
    if (!m_plSel) { m_asel.clear(); return; }
    if (!FSelected(m_plSel)) { m_asel.clear(); m_asel.push_back(m_plSel); }
}

void CEditor::ToggleSelected(LO* plo)
{
    if (!plo) return;
    if (FSelected(plo))
    {
        m_asel.erase(std::find(m_asel.begin(), m_asel.end(), plo));
        if (m_plSel == plo) Select(m_asel.empty() ? nullptr : m_asel.back());
    }
    else AddSelected(plo);
}

void CEditor::AddSelected(LO* plo)
{
    if (!plo) return;
    if (!FSelected(plo)) m_asel.push_back(plo);
    Select(plo);
}

bool CEditor::FSelectable(LO* plo) const
{
    if (!plo || FHidden(plo)) return false;
#if EDGAME_SLY3
    if (FUnplacedTemplate(plo)) return false;
#endif
    PLACE pl;
    return FPlace(plo, pl) && pl.ploLive == plo;
}

void CEditor::SelectWhere(const std::function<bool(LO*)>& f, bool fAdd)
{
    if (!fAdd) m_asel.clear();
    LO* plast = nullptr;
    for (const auto& up : m_psw->aploAll)
        if (LO* plo = up.get(); !FHidden(plo) && f(plo) && !FSelected(plo)) { m_asel.push_back(plo); plast = plo; }
    if (plast) Select(plast);
    else if (m_asel.empty()) Select(nullptr);
    else Select(m_asel.back());
    Status(std::to_string(m_asel.size()) + " " + T("selected"));
}

std::vector<PLACE> CEditor::PlacesOfSelection() const
{
    std::vector<PLACE> a;
    std::set<std::size_t> setMat;
    for (LO* p : m_asel)
    {
        PLACE pl;
#if EDGAME_SLY3
        // Never silently redirect a selected part to its parent, or move only
        // the editable subset of a mixed selection.
        if (!FDirectPlace(p, pl)) return {};
        if (!setMat.insert(pl.ibMat).second) continue;
#else
        if (!FPlace(p, pl) || !setMat.insert(pl.ibMat).second) continue;
#endif
        a.push_back(pl);
    }
    // (an object whose ancestor is selected too moves with it: only the outermost)
    std::vector<PLACE> b;
    for (const PLACE& pl : a)
    {
        bool fInner = false;
        for (const LO* q = pl.ploLive->paloParent; q && !fInner; q = q->paloParent)
            for (const PLACE& o : a) fInner |= o.ploLive == q;
        // (attached at the load to a selected one: it follows that one)
        if (const auto it = m_mpLoadParent.find(pl.ploLive); it != m_mpLoadParent.end() && it->second.ploParent)
            for (const PLACE& o : a) fInner |= o.ploLive == it->second.ploParent;
        if (!fInner) b.push_back(pl);
    }
    return b;
}

void CEditor::BoxSelect(const ImVec2& a, const ImVec2& b, bool fAdd)
{
    const ImVec2 lo(std::min(a.x, b.x), std::min(a.y, b.y)), hi(std::max(a.x, b.x), std::max(a.y, b.y));
#if EDGAME_SLY3
    // Capture helpers before clearing selection. Only a drawn pin or a
    // pickable model may contribute a placement to the marquee.
    std::set<LO*> onCanvas;
    if (m_fLibraryRun)
    {
        for (const auto& mark : SceneMarkerList()) onCanvas.insert(mark.object);
        for (std::size_t k = 0; k < m_scene.aglobset.size() && k < m_apalo.size(); ++k)
        {
            const auto& set = m_scene.aglobset[k];
            if (!m_apalo[k] || !sceneview::WorldModel(set) || FHidden(m_apalo[k]) || FUnplacedTemplate(m_apalo[k])) continue;
            for (std::size_t i = 0; i < set.pglobset->aglob.size(); ++i)
                if (ScenePickableGlob(set,i)) { onCanvas.insert(SceneModelOwner(m_apalo[k])); break; }
        }
    }
#endif
    if (!fAdd) m_asel.clear();
    LO* plast = nullptr;
    for (const auto& up : m_psw->aploAll)
    {
        LO* plo = up.get();
#if EDGAME_SLY3
        if (m_fLibraryRun && !onCanvas.count(plo)) continue;
#endif
        if (!FSelectable(plo) || FSelected(plo)) continue;
        const glm::vec3 p = PosWorld(plo);
        if (!m_fLibraryRun && glm::length(p) < 0.01f) continue;   // Studio already excluded templates.
        ImVec2 s;
        if (!FProject(p, s) || s.x < lo.x || s.x > hi.x || s.y < lo.y || s.y > hi.y) continue;
        // (in front of the camera, not too far)
        if (glm::dot(p - m_cam.pos, m_cam.Dir()) <= 0 || glm::length(p - m_cam.pos) > 30000.0f) continue;
        m_asel.push_back(plo);
        plast = plo;
    }
    if (plast) Select(plast);
    else if (m_asel.empty()) Select(nullptr);
    Status(std::to_string(m_asel.size()) + " " + T("selected"));
}

std::vector<uint64_t> CEditor::KeysOfSelection() const
{
    std::vector<uint64_t> a;
    for (LO* p : m_asel) a.push_back(KeyOfLo(p));
    return a;
}

LO* CEditor::PloOfKey(uint64_t key) const
{
    LO* pbest = nullptr;
    for (const auto& up : m_psw->aploAll)
        if (KeyOfLo(up.get()) == key && (!pbest || (FHasMatrix(up.get()) && !FHasMatrix(pbest)))) pbest = up.get();
    return pbest;
}

void CEditor::SelectKeys(const std::vector<uint64_t>& akey)
{
    m_asel.clear();
    for (uint64_t k : akey)
        if (LO* p = PloOfKey(k); p && !FSelected(p)) m_asel.push_back(p);
    Select(m_asel.empty() ? nullptr : m_asel.back());
}

#if EDFEAT_STRUCT
// Caller owns one outer transaction for the entire selection. Keep the
// existing placement's basis intact, even under a transformed parent.
bool CEditor::StageDuplicate(int record, const PLACE* place, float dx, int& next, std::string& error)
{
    std::string rel;
    std::size_t offset=0, size=0;
    if (!FRecordRange(record,rel,offset,size))
    { error=T("its record is not in a binary part"); return false; }
    std::size_t position=0;
    if (place)
    {
        std::string source;
        if (!FLocate(place->ibMat,48,source,position) || source!=rel || position<=offset ||
            size<48 || position-offset>size-48)
        { error="matrix outside source record"; return false; }
    }
    const int oid=OidNew();
    std::size_t copy=0;
    if (!m_proj.duplicateRecord(rel,offset,oid,&copy,error)) return false;
    if (place)
    {
        const auto* changed=m_proj.partRef(rel);
        if (!changed || copy>changed->size() || size>changed->size()-copy)
        { error="matrix outside destination record"; return false; }
        const auto index=copy+(position-offset);
        glm::mat4 m=MatFromBytes(changed->data()+index);
        const auto parent=place->fProxy ? glm::mat4(1.f) :
            MatWorld(place->ploLive)*glm::inverse(MatLocal(place->ploLive));
        m[3]+=glm::inverse(parent)*glm::vec4(dx,0.f,0.f,0.f);
        float values[12];
        if (!FBytesFromMat(m,values) || !m_proj.patch(rel,index+36,values+9,12))
        { error="invalid placement transform"; return false; }
    }
    next=oid;
    return true;
}
#endif

void CEditor::DuplicateSelection()
{
    if (m_asel.size() <= 1) { Duplicate(); SyncSelection(); return; }
#if !EDFEAT_STRUCT
    Status("duplicate: not for " EDGAME_NAME " yet");
#else
    const auto places=PlacesOfSelection();
    std::set<int> records;
    for (const auto& pl:places)
    {
        const auto i=pl.iobjrec;
        if (i>=0 && std::size_t(i)<m_rec.aobj.size() && (pl.fProxy || m_rec.aobj[i].plo==pl.ploLive))
            records.insert(i);
    }
    if (records.size()!=m_asel.size() || m_proj.editing() || m_axisDrag>=0)
    {
#if EDGAME_SLY3
        Status(EnvText("Kies afzonderlijke plaatsingen en rond slepen af. Er is niets gekopieerd.",
                       "Select separate placements and finish dragging. Nothing was copied."));
#else
        Status(T("nothing in the selection can be duplicated (top-level objects and instances only)"));
#endif
        return;
    }
    const float dx=std::max(250.f,m_fGridSnap ? m_gridSize : 0.f);
    std::vector<int> aoidNew;
    m_proj.begin(std::string(T("Duplicate"))+" "+std::to_string(places.size())+" "+T("objects"),true);
    const EditorCleanup rollback{[this] { if (m_proj.editing()) m_proj.cancel(); }};
    std::string error;
    for (const auto& pl:places)
    {
        int next=0;
#if EDGAME_SLY3
        if (m_fLibraryRun && m_fScripted && m_gizmoProbe=="copyfull" && aoidNew.size()==1)
        {
            // Fill the second group inside this uncommitted transaction.
            // No loader, save or history operation may observe the fixture.
            std::string part;
            std::size_t offset=0,size=0;
            std::vector<uint8_t> bytes;
            std::vector<ce::ObjRecord> rows;
            if (!FRecordRange(pl.iobjrec,part,offset,size) || !m_proj.readPart(part,bytes) ||
                !ce::parseObjects(bytes.data(),bytes.size(),rows,error,true) || rows.empty() || rows.size()>=32767)
                return;
            const int16_t limit=32767;
            const auto end=rows.back().ib+rows.back().cb;
            bytes.insert(bytes.begin()+std::ptrdiff_t(end),(32767-rows.size())*13,uint8_t(0));
            std::memcpy(bytes.data(),&limit,sizeof(limit));
            if (!m_proj.setPart(part,std::move(bytes))) return;
        }
#endif
        if (!StageDuplicate(pl.iobjrec,&pl,dx,next,error))
        {
#if EDGAME_SLY3
            if (m_fScripted && m_gizmoProbe=="copyfull")
                std::printf("editor: copy refused full=%d staged=%zu\n",int(error=="the group is full"),aoidNew.size());
            if (error=="the group is full")
                Status(EnvText("De groep is vol. Er is niets gekopieerd. Kies een andere groep.",
                               "This group is full. Nothing was copied. Choose another group."));
            else
#endif
                Status(std::string(T("duplicate"))+": "+error);
            return;
        }
        aoidNew.push_back(next);
    }
#if EDGAME_SLY3
    if (m_fScripted && m_gizmoProbe=="copyfull") return;
#endif
    for (int record:records) BumpProxiesIn(record,1);
    if (!Reload(0,true)) return;
    Status(std::string(T("duplicated"))+" "+std::to_string(aoidNew.size())+" "+T("objects"));
    // the copies selected (an instance: the root its new proxy places)
    m_asel.clear();
    for (int oid : aoidNew)
        for (const auto& up : m_psw->aploAll)
            if (!up->paloParent && (up->oidInstance == oid || (up->oid == oid && up->oidInstance < 0)) && FHasMatrix(up.get())) { m_asel.push_back(up.get()); break; }
    Select(m_asel.empty() ? nullptr : m_asel.back());
#endif
}

void CEditor::DeleteSelection()
{
#if EDGAME_SLY3
    if (m_fLibraryRun && !TreeCanDelete())
    {
        Status(EditorLanguage()=="nl" ? "Selecteer alleen bewerkbare plaatsingen om te verwijderen." :
               "Select editable placements only before deleting.");
        return;
    }
#endif
    if (m_asel.size() <= 1) { Delete(); SyncSelection(); return; }
#if !EDFEAT_STRUCT
    Status("delete: not for " EDGAME_NAME " yet");
#else
    // the top-level records (proxies of instances), from the end of each part to its start (a removal moves only
    // what follows it); one undo step, one reload
    struct DEL { std::string rel; std::size_t ib; int record; };
    std::vector<DEL> adel;
    std::set<int> setIobj;
    for (LO* plo : m_asel)
    {
        PLACE pl;
        int iobj = FPlace(plo, pl) ? pl.iobjrec : -1;
        if (iobj < 0)
            if (LO* ptop = PloTopLevel(plo)) iobj = m_mpobj.at(ptop).iobjrec;
        if (iobj < 0 || !setIobj.insert(iobj).second) continue;
        const EDITOBJREC& r = m_rec.aobj[std::size_t(iobj)];
        if (r.depth != 0) continue;
        DEL d;
        d.record = iobj;
        if (FLocate(r.ibRecord, r.ibBody - r.ibRecord, d.rel, d.ib)) adel.push_back(d);
    }
    if (adel.empty()) { Status(T("nothing in the selection is stored in the world file")); return; }
    std::sort(adel.begin(), adel.end(), [](const DEL& a, const DEL& b) { return a.rel != b.rel ? a.rel < b.rel : a.ib > b.ib; });
    std::string error;
    int c = 0;
    m_proj.begin(std::string(T("Delete")) + " " + std::to_string(adel.size()) + " " + T("objects"), true);
    for (const DEL& d : adel)
    {
        if (!DeletePlacedRecord(d.record,d.rel,d.ib,error))
        { m_proj.cancel(); Status(std::string(T("delete")) + " " + error); return; }
        ++c;
    }
    m_proj.end();
    Status(error.empty() ? std::string(T("deleted")) + " " + std::to_string(c) + " " + T("objects") : std::string(T("delete")) + ": " + error);
    Reload(0);
    ClearSelection();
#endif
}

void CEditor::CopySelection()
{
#if EDGAME_SLY3
    if (PlacesOfSelection().size() != m_asel.size())
    {
        Status(EnvText("Kies afzonderlijke plaatsingen om te kopiëren.","Select individual placements to copy."));
        return;
    }
#endif
    std::vector<CLIP> prepared;
    for (const PLACE& pl : PlacesOfSelection())
    {
        CLIP entry{};
        entry.key=KeyOfLo(pl.ploLive);
        entry.pos=PosWorld(pl.ploLive);
#if EDGAME_SLY3
        if (m_repeatKey.count(pl.ploLive))
        {
            std::size_t size=0;
            if (!FRecordRange(pl.iobjrec,entry.part,entry.offset,size) || !size)
            { Status(T("its record is not in a binary part")); return; }
            const auto* part=m_proj.partRef(entry.part);
            if (!part || entry.offset>part->size() || size>part->size()-entry.offset)
            { Status(T("its record is not in a binary part")); return; }
            const auto first=part->begin()+entry.offset;
            entry.record.assign(first,first+size);
        }
#endif
        prepared.push_back(std::move(entry));
    }
    m_aclip=std::move(prepared);
    Status(std::to_string(m_aclip.size()) + " " + T("objects copied (Ctrl+V pastes them in front of the camera, Ctrl+Shift+V in place)"));
}

void CEditor::Paste(bool fInPlace, const glm::vec3* target)
{
#if !EDFEAT_STRUCT
    (void)fInPlace;
    Status("paste: not for " EDGAME_NAME " yet");
#else
    if (m_aclip.empty()) { Status(T("nothing copied")); return; }
    glm::vec3 mid(0.0f);
#if EDGAME_SLY3
    // Validate the entire source set before modifying any destination.
    for (const auto& entry:m_aclip)
    {
        auto* source=PloOfKey(entry.key);
        PLACE pl;
        bool valid=source && FDirectPlace(source,pl);
        if (valid && !entry.record.empty())
        {
            std::string part;
            std::size_t at=0,size=0;
            const auto* data=m_proj.partRef(entry.part);
            valid=FRecordRange(pl.iobjrec,part,at,size) && part==entry.part && at==entry.offset &&
                size==entry.record.size() && data && at<=data->size() && size<=data->size()-at &&
                std::equal(entry.record.begin(),entry.record.end(),data->begin()+at);
        }
        if (!valid)
        {
            if (m_fLibraryRun && m_fScripted) std::puts("editor: refused stale placement clipboard");
            Status(EnvText("De bron is gewijzigd. Kopieer de plaatsing opnieuw.",
                           "The source changed. Copy the placement again."));
            return;
        }
    }
#endif
    for (const CLIP& c : m_aclip) mid += c.pos;
    mid /= float(m_aclip.size());
    glm::vec3 at = m_cam.pos + m_cam.Dir() * 800.0f, hit;
    if (target) at = *target;
#if EDGAME_SLY3
    else if (m_top.active && !fInPlace)
    {
        const auto& view=m_forgeLayout.viewport;
        if (!AimPlacement((view.min.x+view.max.x)*.5f,(view.min.y+view.max.y)*.5f,at))
        {
            Status(EnvText("Kies een oppervlak met rechts en gebruik Plak hier.","Right-click a surface and choose Paste here."));
            return;
        }
    }
#endif
    else
    {
        if (FSnapDown(at, hit)) at = hit;
        at = glm::vec3(SnapMove(at.x), SnapMove(at.y), at.z);
    }
    std::vector<uint64_t> akeyNew;
    int c = 0;
    std::string error;
    for (const CLIP& cl : m_aclip)
    {
        LO* plo = PloOfKey(cl.key);
        if (!plo) continue;
        PLACE pl;
        int iobj = -1;
        if (FPlace(plo, pl) && pl.fProxy) iobj = pl.iobjrec;
        else if (LO* ptop = PloTopLevel(plo)) iobj = IobjOfLo(ptop);
        if (iobj < 0) continue;
        const glm::vec3 pos = fInPlace ? cl.pos : at + (cl.pos - mid);
        if (!CopyRecord(iobj, CopyGroup(), &pos, true, error)) break;
        ++c;
        if (m_plSel) akeyNew.push_back(KeyOfLo(m_plSel));
    }
    SelectKeys(akeyNew);
    Status(error.empty() ? std::string(T("pasted")) + " " + std::to_string(c) + " " + T("objects") : std::string(T("paste")) + ": " + error);
#endif
}

// ---- the outliner (vis groups, then the objects by type / group / list)

#if defined(_WIN32) && EDGAME_SLY3
void CEditor::RequestActorTest(LO* actor, int row)
{
    const bool nl=EditorLanguage()=="nl";
    const auto at=PosWorld(actor);
    const auto axis=glm::vec2(MatWorld(actor)[0]);
    const float length=glm::length(axis);
    if (!std::isfinite(glm::length(at)) || !std::isfinite(length) || length<.0001f)
    {
        Status(nl ? "Ongeldige positie of richting van het personage." : "Invalid character position or heading.");
        return;
    }
    // Positions are in centimetres. FSnapDown starts 150 cm above its
    // argument. Stay on this floor and reject starts behind a wall.
    // Free roam in v_ext opens at a fixed world heading of about +60
    // degrees. Put the player on the opposite side to keep the actor in
    // view. Other levels start with the camera facing the chosen actor.
    const auto* world=m_inst.world(m_eo.record);
    const bool fixedPan=world && world->name=="v_ext";
    const auto forward=fixedPan ? glm::vec2(1.f,0.f) : axis/length;
    const auto distances=fixedPan ? std::array{310.f,350.f,450.f,550.f} : std::array{450.f,350.f,550.f,310.f};
    const auto angles=fixedPan ?
        std::array{std::array{-120.f,-150.f,180.f,-90.f,-60.f,-135.f,-105.f},
                   std::array{150.f,-30.f,120.f,0.f,90.f,30.f,60.f}} :
        std::array{std::array{0.f,20.f,-20.f,40.f,-40.f,70.f,-70.f},
                   std::array{90.f,-90.f,120.f,-120.f,150.f,-150.f,180.f}};
    // A single ray can hit the lip of a roof. Require support around the
    // player as well, so the first frame does not start on a ledge.
    const auto supported=[&](glm::vec3 centre) {
        for (auto offset : {glm::vec2(45,0),glm::vec2(-45,0),glm::vec2(0,45),glm::vec2(0,-45)})
        {
            glm::vec3 sample;
            if (!FSnapDown(centre+glm::vec3(offset,0),sample) || std::abs(sample.z-centre.z)>45.f) return false;
        }
        return true;
    };
    for (const auto& directions : angles)
      for (float distance : distances)
        for (float angle : directions)
        {
            const float a=glm::radians(angle);
            const auto dir=forward*std::cos(a)+glm::vec2(-forward.y,forward.x)*std::sin(a);
            glm::vec3 floor;
            if (!FSnapDown(at+glm::vec3(dir*distance,30.f),floor) || std::abs(floor.z-at.z)>120.f || !supported(floor)) continue;
            const auto start=floor+glm::vec3(0,0,80.f);
            LSG wall{};
            if (PsoeHitTestLineObjects(0,at+glm::vec3(0,0,80.f),start,m_apsoeLevel,&wall) &&
                wall.t0>=0.f && wall.t0<.99f) continue;
            if (!WriteSceneIndicator(ce::pathOf(m_eo.sdkDirectory),"actor-request.json", {
                    {"epoch",m_sdkSceneEpoch},{"id",row},{"oid",actor->oid},{"instance",actor->oidInstance},
                    {"action","test"},{"at",{at.x,at.y,at.z}},{"start",{start.x,start.y,start.z}}}))
                Status(nl ? "Speltest aanvragen mislukt." : "Could not request the playtest.");
            else Status(nl ? "Speltest bij dit personage aangevraagd." : "Requested a playtest near this character.");
            return;
        }
    Status(nl ? "Geen vrije startplek gevonden. Plaats het personage op een open stuk grond." :
                "No clear starting point found. Place the character on open ground.");
}

void CEditor::DrawActorMenu(LO* plo)
{
    if (!m_fLibraryRun || m_eo.sdkDirectory.empty() || !plo || plo!=m_plSel || m_asel.size()!=1) return;
    const auto tr=[](const char* nl,const char* en) { return EditorLanguage()=="nl" ? nl : en; };
    const bool guard=FIsLoDerivedFrom(plo,sly3::CID_GUARD);
    auto point=[&](const char* key) {
        if (m_fScripted && ImGui::IsItemVisible()) m_sceneTestPoints[key]=details::center();
    };
    const auto type=TypeOfLo(plo);
    if (ImGui::MenuItem(type==OT_Npc || type==OT_Boss ? tr("Personage bewerken","Edit character") :
                        guard ? tr("Bewaker bewerken","Edit guard") : tr("Object bewerken","Edit object")))
    {
        m_overlayInspector=true;
        m_fDockOpen=false;
        m_detailPrevious=nullptr;
        m_detailSearch[0]=0;
    }
    point("edit");
    const auto found=m_sdkSceneIds.find(plo);
    const int row=found==m_sdkSceneIds.end() ? 0 : found->second;
    const bool ready=row>0 && m_sdkScenePublished==m_sdkSceneEpoch && liveScriptLink.epoch==m_sdkSceneEpoch &&
        liveScriptLink.row==row && liveScriptLink.oid==plo->oid && liveScriptLink.instance==plo->oidInstance;
    const auto request=[&](const char* action) {
        if (ready && !WriteSceneIndicator(ce::pathOf(m_eo.sdkDirectory),"actor-request.json", {
            {"epoch",m_sdkSceneEpoch},{"id",row},{"oid",plo->oid},{"instance",plo->oidInstance},{"action",action}}))
            Status(tr("Scriptverzoek mislukt.","Could not send script request."));
    };
    PLACE place;
    if (plo->oid>0 && !plo->paloParent && !FUnplacedTemplate(plo) && (guard || (FHasMatrix(plo) && FPlace(plo,place))))
    {
        if (guard && FPlace(plo,place) && place.ploLive==plo)
        {
            const bool available=row>0 && m_sdkScenePublished==m_sdkSceneEpoch;
            if (ImGui::MenuItem(tr("Test bij dit personage","Test near this character"),nullptr,false,available))
                RequestActorTest(plo,row);
            if (available) point("test");
        }
        const bool linked=ready && liveScriptLink.state>0;
        if (ImGui::MenuItem(linked ? tr("Naar C++-script","Go to C++ script") :
            tr("Eigen C++-script maken…","Create C++ script…"),nullptr,false,ready)) request(linked ? "open" : "attach");
        point("script");
        if (ImGui::BeginMenu(tr("Gedrag","Behavior"),ready))
        {
            ImGui::TextDisabled("%s  #%d",tr("Plaatsing","Placement"),plo->oidInstance>0 ? plo->oidInstance : plo->oid);
            ImGui::Separator();
            if (ImGui::MenuItem(guard ? tr("Spel-AI","Game AI") : tr("Standaard","Default"),nullptr,!linked) && linked)
                request("detach");
            if (ImGui::IsItemHovered() && linked)
                ImGui::SetTooltip("%s",tr("Koppeling verwijderen. Je code blijft bewaard.","Disconnect this instance. Keep the source code."));
            if (ImGui::MenuItem(guard ? tr("Spel-AI + C++","Game AI + C++") : tr("Eigen C++","Custom C++"),nullptr,linked))
                request(linked ? "open" : "attach");
            ImGui::EndMenu();
        }
    }
    if (ImGui::MenuItem(tr("Naar projectcode","Go to project code"),nullptr,false,ready)) request("project");
    point("project");
    ImGui::Separator();
}
#endif

#if EDGAME_SLY3
bool CEditor::TreeCanFrame(const LO* object) const
{
    if (!object || FUnplacedTemplate(object) || !FHasMatrix(object)) return false;
    const auto position = PosWorld(object);
    return std::isfinite(glm::dot(position,position));
}

bool CEditor::TreeCanDelete() const
{
    return !m_asel.empty() && std::all_of(m_asel.begin(),m_asel.end(),[&](LO* object) {
        return object && EditTarget(object)==object && CanRemove(object);
    }) && PlacesOfSelection().size()==m_asel.size();
}

// Local --editor-do replay. Click actual row or popup rectangles and post
// ImGui input events. No direct selection, camera, or project mutations.
void CEditor::TreeGesture(const std::string& action)
{
    auto& io=ImGui::GetIO();
    if (action=="print")
    {
        auto* p=m_plSel;
        const auto v=TreeCanFrame(p) ? PosWorld(p) : glm::vec3(0);
        std::printf("editor: tree rows=%d cursor=%d focus=%d selected=%zu oid=%d instance=%d world=%.1f,%.1f,%.1f eye=%.1f,%.1f,%.1f removable=%d top=%d query=[%s]\n",
            m_treeTestCount,m_treeTestRow,int(m_treeKeys),m_asel.size(),p ? int(p->oid) : -1,p ? int(p->oidInstance) : -1,
            v.x,v.y,v.z,m_cam.pos.x,m_cam.pos.y,m_cam.pos.z,int(TreeCanDelete()),int(m_top.active),m_outFilter);
        return;
    }
    if (action.rfind("text,",0)==0) { io.AddInputCharactersUTF8(action.c_str()+5); return; }
    const std::pair<const char*,ImGuiKey> keys[]={
        {"up",ImGuiKey_UpArrow},{"down",ImGuiKey_DownArrow},{"left",ImGuiKey_LeftArrow},{"right",ImGuiKey_RightArrow},
        {"first",ImGuiKey_Home},{"last",ImGuiKey_End},{"pageup",ImGuiKey_PageUp},{"pagedown",ImGuiKey_PageDown},
        {"enter",ImGuiKey_Enter},{"f",ImGuiKey_F},{"escape",ImGuiKey_Escape},{"space",ImGuiKey_Space},
        {"kp1",ImGuiKey_Keypad1},{"kp2",ImGuiKey_Keypad2},{"kp3",ImGuiKey_Keypad3},{"kp4",ImGuiKey_Keypad4},
        {"kp6",ImGuiKey_Keypad6},{"kp7",ImGuiKey_Keypad7},{"kp8",ImGuiKey_Keypad8},{"kp9",ImGuiKey_Keypad9},
        {"kpenter",ImGuiKey_KeypadEnter}
    };
    for (auto [name,key]:keys)
        if (action==name)
        {
            io.AddKeyEvent(key,true);
            io.AddKeyEvent(key,false);
            m_waitScript=4;
            return;
        }
    const bool context=action.rfind("context,",0)==0;
    const bool control=action.rfind("ctrlclick,",0)==0;
    const auto point=m_treeTestPoints.find(context ? "click,"+action.substr(8) : control ? action.substr(4) : action);
    if (point==m_treeTestPoints.end()) { Status("tree: no visible control "+action); return; }
    m_treeTestCtrl=control;
    m_gesture={1,false,point->second,point->second,context};
    m_waitScript=12;
}
#endif

void CEditor::OutlinerContextMenu(LO* plo)
{
    if (!ImGui::BeginPopupContextItem()) return;
    plo=SceneModelOwner(plo);
#if EDGAME_SLY3
    const bool studio=m_fLibraryRun;
    LO* edit=studio ? EditTarget(plo) : plo;
    if (studio)
    {
        // Resolve once when opening. A changed selection must never silently
        // retarget a menu that is already on screen.
        if (ImGui::IsWindowAppearing())
        {
            if (!FSelected(plo)) SelectOnly(plo);
            else Select(plo);
            m_fScrollTree=m_fOutScroll=false;
        }
        if (m_plSel!=plo || !FSelected(plo))
        {
            ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
            return;
        }
        const auto title=m_asel.size()>1 ? std::to_string(m_asel.size())+" "+T("objects selected") :
            NameOfObject(plo)+"  #"+std::to_string(plo->oidInstance>0 ? int(plo->oidInstance) : int(plo->oid));
        ImGui::PushTextWrapPos(270.f);
        ImGui::TextColored(st::vec(st::text),"%s",title.c_str());
        if (edit!=plo) ImGui::TextDisabled("%s",edit ?
            EnvText("Dit onderdeel deelt zijn plaatsing.","This part shares its placement.") :
            EnvText("Alleen bekijken","Read only"));
        ImGui::PopTextWrapPos();
        ImGui::Separator();
    }
    else
#endif
    if (!FSelected(plo)) SelectOnly(plo);
    bool canFrame=true, canCopy=true, canDelete=true;
#if EDGAME_SLY3
    if (studio)
    {
        canFrame=std::any_of(m_asel.begin(),m_asel.end(),[&](LO* p){return TreeCanFrame(p) && !FHidden(p);});
        canCopy=PlacesOfSelection().size()==m_asel.size() &&
            std::all_of(m_asel.begin(),m_asel.end(),[&](LO* p){return EditTarget(p)==p;});
        canDelete=TreeCanDelete();
        // Never silently redirect Delete on a linked part to its whole parent.
        if (edit && edit!=plo && m_asel.size()==1)
        {
            const auto select=std::string(EnvText("Plaatsing selecteren","Select placement"))+
                "  #"+std::to_string(edit->oidInstance>0 ? int(edit->oidInstance) : int(edit->oid));
            if (ImGui::MenuItem(select.c_str()))
            {
                m_outFilter[0]=0; m_outType=-1; m_treeScope=0;
                SelectOnly(edit); m_fOutScroll=true; FrameSelected();
            }
        }
    }
#endif
#if defined(_WIN32) && EDGAME_SLY3
    if (edit==plo) DrawActorMenu(plo);
    else if (ImGui::MenuItem(T("Properties"))) { m_overlayInspector=true; m_fDockOpen=false; }
#endif
    const OBJTYPE ot = TypeOfLo(plo);
    if (ImGui::MenuItem(T("Frame"), "F",false,canFrame)) FrameSelected();
#if EDGAME_SLY3
    if (m_fScripted && canFrame && ImGui::IsItemVisible()) m_treeTestPoints["menu-frame"]=details::center();
    if (!canFrame && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("%s",EnvText("Geen zichtbare plaatsing in deze weergave.","No visible placement in this view."));
#endif
#if defined(_WIN32) && EDGAME_SLY3
    if (m_fLibraryRun)
    {
        const bool editable = edit==plo && m_asel.size()==1 && FCanEditSdkModel(plo);
        if (ImGui::MenuItem(T("Edit static model in SlyForge"), nullptr, false, editable)) RequestSdkModelEdit(plo);
        if (!editable && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("%s", T("Requires stored static geometry with one native shader."));
    }
#endif
    if (ImGui::MenuItem((std::string(T("Select all")) + ": " + T(InfoOfType(ot).plural)).c_str())) SelectWhere([&](LO* p) { return TypeOfLo(p) == ot && FSelectable(p); }, false);
    ImGui::Separator();
    if (ImGui::MenuItem(T("Hide"), "H")) HideSelection(true);
    if (ImGui::MenuItem(T("Isolate"), "I")) IsolateSelection();
    if (ImGui::MenuItem(T("Show all"), "Alt+H")) ShowAll();
    ImGui::Separator();
    if (ImGui::MenuItem(T("Copy"), "Ctrl+C",false,canCopy)) CopySelection();
    const bool duplicate=EDFEAT_STRUCT && ImGui::MenuItem(T("Duplicate"), "Ctrl+D",false,canCopy);
    const bool remove=EDFEAT_STRUCT && ImGui::MenuItem(T("Delete"), "Del",false,canDelete);
#if EDGAME_SLY3
    if (m_fScripted && canDelete && ImGui::IsItemVisible()) m_treeTestPoints["menu-delete"]=details::center();
    if (!canDelete && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("%s",EnvText("Kies alleen afzonderlijk verwijderbare plaatsingen.",
                                      "Select only placements that can be removed individually."));
#endif
    ImGui::EndPopup();
    if (duplicate || remove)
        m_afterOutliner=[this,remove,selection=m_asel,primary=m_plSel] {
            if (m_plSel!=primary || m_asel!=selection) return;
            if (remove) DeleteSelection();
            else DuplicateSelection();
        };
}

#if EDGAME_SLY3
static std::string FitSceneLabel(std::string value,float available)
{
    if (ImGui::CalcTextSize(value.c_str()).x<=available) return value;
    float limit = available - ImGui::CalcTextSize("…").x;
    if (limit<=0) return {};
    // Keep differing numeric suffixes visible in narrow panels.
    std::string suffix;
    const auto space=value.find_last_of(' ');
    if (space!=std::string::npos && space+1<value.size() &&
        value.find_first_not_of("0123456789",space+1)==std::string::npos)
    {
        const auto width=ImGui::CalcTextSize(value.c_str()+space).x;
        if (width+ImGui::GetFontSize()<=limit)
        {
            suffix=value.substr(space);
            value.resize(space);
            limit-=width;
        }
    }
    const char* stop = nullptr;
    ImGui::GetFont()->CalcTextSizeA(ImGui::GetFontSize(),limit,0.f,value.c_str(),nullptr,&stop);
    value.resize(stop-value.c_str());
    return value+"…"+suffix;
}
#endif

void CEditor::DrawOutlinerRow(LO* plo, const char* idPrefix)
{
    const OBJTYPEINFO& ti = InfoOfType(TypeOfLo(plo));
    const bool fHidden = FHidden(plo);
    char label[200];
    std::snprintf(label, sizeof(label), "##%s%p", idPrefix, static_cast<const void*>(plo));
    const bool fSel = FSelected(plo);
    ImGui::PushStyleColor(ImGuiCol_Text, st::vec(fHidden ? st::muted : st::text));
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    if (ImGui::Selectable(label, fSel, ImGuiSelectableFlags_AllowDoubleClick))
    {
        SelectSceneRow(plo);
        if ((!EDGAME_SLY3 || !m_fLibraryRun) && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) FrameSelected();
    }
    if (plo == m_plSel && m_fOutScroll) { ImGui::SetScrollHereY(0.4f); m_fOutScroll = false; }
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float h = ImGui::GetTextLineHeight();
    dl->AddRectFilled(ImVec2(p0.x, p0.y + 1), ImVec2(p0.x + h, p0.y + h + 1), st::u32(ti.rgb, fHidden ? 0.25f : 0.85f), 3.0f);
    const char icon[2] = {ti.icon, 0};
    dl->AddText(ImVec2(p0.x + h * 0.5f - ImGui::CalcTextSize(icon).x * 0.5f, p0.y), st::u32(0x0A0F1C), icon);
    const std::string name = NameOfObject(plo);
    char right[64];
    std::snprintf(right, sizeof(right), "%s %d", SzClass(plo->Cid()), plo->oid);
    const float wr = ImGui::CalcTextSize(right).x;
    const float left = p0.x+h+6, edge = ImGui::GetWindowPos().x+ImGui::GetWindowContentRegionMax().x-4;
#if EDGAME_SLY3
    if (m_fLibraryRun)
    {
        const auto text=st::u32(fHidden && !fSel ? st::forge::muted : st::forge::text);
        const auto shown=FitSceneLabel(name,edge-left);
        dl->AddText({left,p0.y},text,shown.c_str());
        if (ImGui::CalcTextSize(name.c_str()).x+wr+10.f<=edge-left)
            dl->AddText({edge-wr,p0.y},st::u32(st::forge::muted),right);
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
            ImGui::SetTooltip("%s\n%s  ·  ID %d\n%s",name.c_str(),SzClass(plo->Cid()),plo->oid,GroupNameOf(plo).c_str());
    }
    else
#endif
    {
        dl->AddText({left,p0.y},st::u32(fHidden ? st::muted : st::text),name.c_str());
        dl->AddText({edge-wr,p0.y},st::u32(st::muted),right);
    }
    OutlinerContextMenu(plo);
    ImGui::PopStyleColor();
}

void CEditor::DrawOutliner()
{
    const ImVec2 size = ImGui::GetIO().DisplaySize;
    const float top = ImGui::GetFrameHeight();
    const bool sdk = m_eo.sdkParentWindow != 0;
    const st::forge::Pane& pane = m_forgeLayout.hierarchy;
    const float w = m_fLibraryRun ? pane.size().x : st::sidePanelWidth(size.x, sdk);
    const float h = m_fLibraryRun ? pane.size().y : (size.y - top - 36) * 0.5f;
    ImGui::SetNextWindowPos(m_fLibraryRun ? pane.min : ImVec2(size.x - w - 6, top + 6), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(w, h), ImGuiCond_Always);
    if (m_fLibraryRun) ImGui::SetNextWindowBgAlpha(1.0f);
    const bool filtersOnly = m_fSdkSceneHierarchy && m_fSdkSceneFilters;
    bool scene = false, viewFilters = false, searchChanged = false;
    ImGuiWindowFlags flags = ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse;
#if EDGAME_SLY3
    if (m_fLibraryRun) flags |= ImGuiWindowFlags_NoTitleBar;
#endif
    ImGui::Begin(TL(m_fLibraryRun ? "Scene hierarchy" : "Outliner", "outliner").c_str(), nullptr, flags);
#if EDGAME_SLY3
    const bool nl = EditorLanguage() == "nl";
    constexpr uint32_t gold = 0xFFD06A, blue = 0x203D81;
    const auto& input=ImGui::GetIO();
    const char* scopes[]={nl ? "Alles" : "All",nl ? "Vast" : "Fixed",
        nl ? "Laadpunten" : "Load points",nl ? "Verwijderbaar" : "Removable"};
    bool enterResults=false, focusResults=false;
    if (m_fScripted) m_treeTestPoints.clear();
    if (m_fLibraryRun)
    {
        auto* storage = ImGui::GetStateStorage();
        const auto classic = ImGui::GetID("classic-tree"), visible = ImGui::GetID("visibility-table");
        scene = !filtersOnly && m_outMode == 1 && !storage->GetBool(classic);
        viewFilters = storage->GetBool(visible);
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const float width = ImGui::GetContentRegionAvail().x, em = ImGui::GetFontSize();
        const float cy = p.y + em * .5f + 2, edge = p.x + width;
        const char* title = filtersOnly ? (nl ? "Zichtbaarheid" : T("Viewport filters")) :
            (nl ? "Scène (Hiërarchie)" : T("Scene hierarchy"));
        if (ImGui::CalcTextSize(title).x > width - 49) title = nl ? "Scène" : T("Scene");
        auto* draw = ImGui::GetWindowDrawList();
        const auto win = ImGui::GetWindowPos();
        const float bottom = p.y + em + 8;
        draw->AddRectFilled({win.x+1,win.y+1},{win.x+w-1,bottom},st::u32(st::forge::raised,.62f),5,ImDrawFlags_RoundCornersTop);
        draw->AddLine({win.x+1,bottom},{win.x+w-1,bottom},st::u32(st::forge::line));
        const float x = p.x+8;
        for (int i=2; i>0; --i)
        {
            const float y = cy - 3 + i * 4;
            draw->AddLine({x-7,y},{x,y+3.4f},st::u32(gold),1.75f);
            draw->AddLine({x,y+3.4f},{x+7,y},st::u32(gold),1.75f);
        }
        draw->AddQuadFilled({x,cy-7},{x+8,cy-3.5f},{x,cy},{x-8,cy-3.5f},st::u32(gold));
        draw->AddText({p.x+22,cy-em*.5f},st::u32(st::forge::text),title);
        if (!filtersOnly)
        {
            ImGui::SetCursorScreenPos({edge-21,p.y});
            if (ImGui::InvisibleButton("##scene-options",{21,em+4})) ImGui::OpenPopup("scene-options");
            const auto ink = st::u32(ImGui::IsItemHovered() || viewFilters || !scene ? gold : st::forge::muted);
            for (int i=0;i<3;++i)
            {
                const float y = cy-5+i*5;
                draw->AddLine({edge-17,y},{edge-3,y},ink,1.3f);
                draw->AddCircleFilled({edge-(i==1?7.f:13.f),y},2.1f,ink);
            }
            EdTip(nl ? "Weergave en filters" : "View and filters");
            if (ImGui::BeginPopup("scene-options"))
            {
                const char* modes[] = {T("By type"), T("By group"), T("List"), nl ? "Scène" : T("Scene hierarchy")};
                for (int mode : {3,0,1,2})
                    if (ImGui::MenuItem(modes[mode],nullptr,scene ? mode == 3 : mode == m_outMode))
                    {
                        scene = mode == 3;
                        m_outMode = scene ? 1 : mode;
                        storage->SetBool(classic,!scene);
                        m_fScrollTree = m_fOutScroll = m_plSel != nullptr;
                    }
                ImGui::Separator();
                if (scene && ImGui::BeginMenu(nl ? "Objectfilter" : "Object filter"))
                {
                    for (int j=0;j<4;++j)
                        if (ImGui::MenuItem(scopes[j],nullptr,j==m_treeScope))
                        { m_treeScope=j; searchChanged=focusResults=true; }
                    ImGui::EndMenu();
                }
                if (ImGui::MenuItem(nl ? "Zichtbaarheid" : T("Viewport filters"),nullptr,&viewFilters))
                    storage->SetBool(visible,viewFilters);
                ImGui::EndPopup();
            }
        }
        ImGui::SetCursorScreenPos({p.x,bottom+7});
        if (scene)
        {
            const auto pos = ImGui::GetCursorScreenPos();
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,{22,3});
            ImGui::SetNextItemWidth(-1);
            if (m_treeKeys && input.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_F,false) &&
                !input.WantTextInput && !ImGui::IsAnyItemActive() && !ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopup))
                ImGui::SetKeyboardFocusHere();
            enterResults = ImGui::InputTextWithHint("##outfilter",nl ? "Zoek in scène…" : "Search scene…",
                m_outFilter,sizeof(m_outFilter),ImGuiInputTextFlags_EscapeClearsAll|ImGuiInputTextFlags_EnterReturnsTrue);
            searchChanged=ImGui::IsItemEdited() || searchChanged;
            if (ImGui::IsItemActive() && !input.KeyCtrl && !input.KeyShift && !input.KeyAlt &&
                ImGui::IsKeyPressed(ImGuiKey_DownArrow,false))
            {
                // Release this text box alone. Other editors keep all cursor keys.
                ImGui::SetWindowFocus(nullptr);
                enterResults=true;
            }
            if (m_fScripted && ImGui::IsItemVisible()) m_treeTestPoints["search"]=details::center();
            ImGui::PopStyleVar();
            const auto ink = st::u32(st::forge::muted);
            const float y = pos.y + ImGui::GetItemRectSize().y * .5f;
            draw->AddCircle({pos.x+10,y-1},4.2f,ink,14,1.4f);
            draw->AddLine({pos.x+13,y+2},{pos.x+17,y+6},ink,1.5f);
            if (!m_treeKeys && !ImGui::IsItemActive()) EdTip(nl ? "Zoek op naam, klasse of #ID. Gebruik groep: voor een hele groep.\nEnter of pijl omlaag kiest de eerste treffer. Esc wist de zoekopdracht." :
                "Search by name, class or #ID. Use group: for a whole group.\nEnter or Down selects the first match. Esc clears the search.");
        }
    }
    if (!scene) m_treeKeys=false;
#endif
    const auto drawSearch = [&] {
        const bool splitSearch = !sdk || w >= 295.0f;
        ImGui::SetNextItemWidth(splitSearch ? -130.0f : -1.0f);
        ImGui::InputTextWithHint("##outfilter", T(splitSearch ? "Search: name, class or oid" : "Search"), m_outFilter, sizeof(m_outFilter));
        if (!splitSearch) EdTip(T("Search: name, class or oid"));
        if (splitSearch) ImGui::SameLine();
        ImGui::SetNextItemWidth(-1);
        const char* amode[] = {T("By type"), T("By group"), T("List")};
        ImGui::Combo("##outmode", &m_outMode, amode, 3);
    };
    if (m_fLibraryRun && !filtersOnly && !scene) drawSearch();
    // counts per type (shown or not) and per vis group
    int actype[OT_Max] = {}, acvg[VG_Max] = {};
    std::array<std::vector<LO*>,OT_Max> byType;
    for (const auto& up : m_psw->aploAll)
    {
#if EDGAME_SLY3
        if (scene && FUnplacedTemplate(up.get())) continue;
#endif
        const OBJTYPE ot = TypeOfLo(up.get());
        ++actype[ot];
        if (scene) byType[ot].push_back(up.get());
        ++acvg[InfoOfType(ot).vg];
    }
    // the vis groups: shown / hidden, their types inside
    const bool showVisibility = filtersOnly || !m_fLibraryRun || viewFilters || (!scene && ImGui::CollapsingHeader(T("Viewport filters")));
    const float visibilityHeight = filtersOnly ? 0.0f : m_fLibraryRun ? std::min(h * 0.30f, 210.0f) : std::min(h * 0.42f, 300.0f);
    if (showVisibility &&
        ImGui::BeginTable("visgroups", 3, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY,
                          ImVec2(0, visibilityHeight)))
    {
        ImGui::TableSetupColumn("##vis", ImGuiTableColumnFlags_WidthFixed, 24);
        ImGui::TableSetupColumn("##name", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("##n", ImGuiTableColumnFlags_WidthFixed, 48);
        for (int vg = 0; vg < VG_Max; ++vg)
        {
            if (!acvg[vg]) continue;
            ImGui::PushID(vg);
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            bool fShown = !m_afVgHidden[vg];
            if (ImGui::Checkbox("##v", &fShown)) { m_afVgHidden[vg] = !fShown; InvalidateVis(); SaveViewState(); }
            EdTip(T("Show or hide this group in the view"));
            ImGui::TableNextColumn();
            const bool fOpen = ImGui::TreeNodeEx(T(SzVisGroup(VISGROUP(vg))), ImGuiTreeNodeFlags_SpanAvailWidth);
            if (ImGui::BeginPopupContextItem())
            {
                if (ImGui::MenuItem(T("Select all"))) SelectWhere([&](LO* p) { return InfoOfType(TypeOfLo(p)).vg == vg && FSelectable(p); }, false);
                if (ImGui::MenuItem(T("Show only this group")))
                {
                    for (int i = 0; i < VG_Max; ++i) m_afVgHidden[i] = i != vg;
                    InvalidateVis();
                    SaveViewState();
                }
                ImGui::EndPopup();
            }
            ImGui::TableNextColumn();
            ImGui::TextColored(st::vec(st::muted), "%d", acvg[vg]);
            if (fOpen)
            {
                for (int ot = 0; ot < OT_Max; ++ot)
                {
                    const OBJTYPEINFO& ti = InfoOfType(OBJTYPE(ot));
                    if (ti.vg != vg || !actype[ot]) continue;
                    ImGui::PushID(100 + ot);
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    bool fTypeShown = !m_afTypeHidden[ot];
                    if (ImGui::Checkbox("##t", &fTypeShown)) { m_afTypeHidden[ot] = !fTypeShown; InvalidateVis(); SaveViewState(); }
                    ImGui::TableNextColumn();
                    ImGui::Indent(10);
                    ImGui::TextColored(st::vec(ti.rgb), "%c", ti.icon);
                    ImGui::SameLine();
                    if (ImGui::Selectable(T(ti.plural), m_outType == ot)) m_outType = m_outType == ot ? -1 : ot;
                    if (ImGui::BeginPopupContextItem())
                    {
                        if (ImGui::MenuItem(T("Select all"))) SelectWhere([&](LO* p) { return TypeOfLo(p) == ot && FSelectable(p); }, false);
                        if (ImGui::MenuItem(T("Show only these")))
                        {
                            for (int i = 0; i < OT_Max; ++i) m_afTypeHidden[i] = i != ot;
                            std::fill(std::begin(m_afVgHidden), std::end(m_afVgHidden), false);
                            InvalidateVis();
                            SaveViewState();
                        }
                        ImGui::EndPopup();
                    }
                    ImGui::Unindent(10);
                    ImGui::TableNextColumn();
                    ImGui::TextColored(st::vec(st::muted), "%d", actype[ot]);
                    ImGui::PopID();
                }
                ImGui::TreePop();
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    if (filtersOnly)
    {
        ImGui::End();
        return;
    }
    if (!m_fLibraryRun) drawSearch();
    if (m_outType >= 0)
    {
        const char* typeName = T(InfoOfType(OBJTYPE(m_outType)).plural);
        const bool sameLine = ImGui::CalcTextSize(typeName).x + ImGui::CalcTextSize(T("all types")).x + 24 <= ImGui::GetContentRegionAvail().x;
        ImGui::TextColored(st::vec(InfoOfType(OBJTYPE(m_outType)).rgb), "%s", typeName);
        if (sameLine) ImGui::SameLine();
        if (ImGui::SmallButton(T("all types"))) m_outType = -1;
    }
    bool resultsView=false;
    std::string filter = Lower(m_outFilter);
#if EDGAME_SLY3
    std::vector<LO*> results;
    const auto displayName = [&](LO* p)
    {
        if (TypeOfLo(p)==OT_Other) return Fmt("%s %d",SzClass(p->Cid()),p->oid);
        return NameOfObject(p);
    };
    if (scene)
    {
        // Keep category search explicit. A child named "Pipe" must not
        // become a second "Lamp post" simply because it shares a parent.
        const auto trim=[](std::string value) {
            const auto first=value.find_first_not_of(" \t");
            if (first==std::string::npos) return std::string();
            return value.substr(first,value.find_last_not_of(" \t")-first+1);
        };
        filter=trim(filter);
        const bool groups=filter.rfind("group:",0)==0 || filter.rfind("groep:",0)==0;
        const auto term=groups ? trim(filter.substr(6)) : filter;
        const auto id=!term.empty() && term.front()=='#' ? term.substr(1) : term;
        const bool numeric=!id.empty() && id.find_first_not_of("0123456789")==std::string::npos;
        const bool showScope=!filter.empty() || m_treeScope || m_outType>=0;
        if (showScope)
        {
            const float available=ImGui::GetContentRegionAvail().x;
            float longest=0.f;
            for (auto label:scopes) longest=std::max(longest,ImGui::CalcTextSize(label).x);
            ImGui::SetNextItemWidth(std::min(available-48.f,longest+ImGui::GetFrameHeight()+18.f));
            const bool scopeOpen=ImGui::BeginCombo("##scope",scopes[m_treeScope]);
            if (scopeOpen)
            {
                for (int j=0;j<4;++j)
                {
                    if (ImGui::Selectable(scopes[j],j==m_treeScope)) { m_treeScope=j; searchChanged=focusResults=true; }
                    if (m_fScripted && ImGui::IsItemVisible()) m_treeTestPoints["filter,"+std::to_string(j)]=details::center();
                }
                ImGui::EndCombo();
            }
            else if (m_fScripted && ImGui::IsItemVisible()) m_treeTestPoints["filter"]=details::center();
            EdTip(nl ? "Filter op vaste plaatsingen, laadpunten of verwijderbare objecten." :
                "Filter by fixed placements, load points or removable objects.");
        }
        resultsView=showScope;
        if (resultsView)
        {
            // Traverse actual scene entries, including streaming proxies.
            // Spare copies have no placement and remain available as assets.
            std::set<const LO*> seen;
            for (const auto& up:m_psw->aploAll)
            {
                LO* p=up.get();
                const auto type=TypeOfLo(p);
                if ((m_outType>=0 && type!=m_outType) || FUnplacedTemplate(p)) continue;
                if (groups)
                {
                    const auto group=GroupNameOf(p);
                    if (term.empty() || (Lower(group).find(term)==std::string::npos &&
                        Lower(PrettyGroupName(group)).find(term)==std::string::npos)) continue;
                }
                else if (numeric)
                {
                    if (std::to_string(p->oid)!=id && (p->oidInstance<0 || std::to_string(p->oidInstance)!=id)) continue;
                }
                else if (!term.empty() && Lower(displayName(p)).find(term)==std::string::npos &&
                    Lower(SzClass(p->Cid())).find(term)==std::string::npos &&
                    Lower(T(InfoOfType(type).name)).find(term)==std::string::npos &&
                    Lower(T(InfoOfType(type).plural)).find(term)==std::string::npos &&
                    !(nl && term=="vorm" && std::strncmp(SzClass(p->Cid()),"SHAPE",5)==0)) continue;
                const bool streaming=m_psw->mpproxy.count(p)!=0;
                if ((m_treeScope==1 && (streaming || !TreeCanFrame(p))) ||
                    (m_treeScope==2 && !streaming) || (m_treeScope==3 && (!CanRemove(p) || EditTarget(p)!=p))) continue;
                // Deduplicate only a live owner, never a reusable OID.
                if (!groups && !numeric && !term.empty())
                {
                    auto* owner=SceneModelOwner(p);
                    if (owner && owner!=p && displayName(owner)==displayName(p)) p=owner;
                    if (!seen.insert(p).second) continue;
                }
                results.push_back(p);
            }
            ImGui::SameLine();
            const auto count=std::to_string(results.size());
            const auto caption=count+(nl ? (results.size()==1 ? " treffer" : " treffers") :
                                           (results.size()==1 ? " match" : " matches"));
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(st::vec(gold),"%s",ImGui::CalcTextSize(caption.c_str()).x<=ImGui::GetContentRegionAvail().x
                ? caption.c_str() : count.c_str());
        }
    }
#endif
    // Fit a whole number of scene rows between the search field and the lower panel.
    const float listSpace = ImGui::GetContentRegionAvail().y;
    const float textHeight=ImGui::GetTextLineHeight()*(resultsView ? 2.f : 1.f);
    const float lines = std::max(1.f,std::floor(listSpace / (textHeight+(resultsView ? 8.f : 6.f))));
    const float stride = std::clamp(std::floor(listSpace / lines), textHeight+2.f,textHeight+(resultsView ? 14.f : 9.f));
    float listHeight = scene ? std::min(lines*stride,std::max(1.f,listSpace)) : 0.f;
#if EDGAME_SLY3
    if (m_fLibraryRun && !scene && listSpace>=ImGui::GetTextLineHeightWithSpacing())
        listHeight = std::floor(listSpace / ImGui::GetTextLineHeightWithSpacing())*ImGui::GetTextLineHeightWithSpacing();
#endif
    ImGui::BeginChild("outlist", ImVec2(0,listHeight), false,scene ? ImGuiWindowFlags_NoNavInputs : 0);
    auto match = [&](LO* plo) {
        if (m_outType >= 0 && TypeOfLo(plo) != m_outType) return false;
        if (filter.empty()) return true;
        return Lower(NameOfObject(plo)).find(filter) != std::string::npos || Lower(SzClass(plo->Cid())).find(filter) != std::string::npos ||
               std::to_string(plo->oid) == filter || Lower(T(InfoOfType(TypeOfLo(plo)).name)).find(filter) != std::string::npos;
    };
#if EDGAME_SLY3
    if (scene)
    {
        // Keep only IDs in ImGui storage. All LO pointers belong to this frame's scene.
        enum class Mark { Root, Folder, Object, Person, Path, Camera, Light, Diamond, Trigger, Note, Pin };
        struct Row
        {
            LO* object;
            int depth;
            Mark mark;
            ImGuiID key = 0;
            bool open = false;
            std::string label;
            int occurrence = 0, count = 0, detailId = 0;
            bool family = false;
            bool range = false;
        };
        std::vector<Row> rows;
        int focus = -1;
        auto* storage = ImGui::GetStateStorage();
        const bool reveal = (m_fOutScroll || m_fScrollTree) && m_plSel;
        const OBJTYPE target = reveal ? TypeOfLo(m_plSel) : OT_Max;
        const ImGuiID activeFamily = ImGui::GetID("open-family");
        const ImGuiID activeRange = ImGui::GetID("open-range");
        const auto queryKey = ImGui::GetID("last-query");
        const int query = int(ImGui::GetID(m_outFilter)) ^ m_outType;
        searchChanged = searchChanged || storage->GetInt(queryKey,query)!=query;
        storage->SetInt(queryKey,query);
        // An external selection outside the filter stays pending until the filter is cleared.
        // It must not close a family that the user is browsing in the search results.
        if (searchChanged || (reveal && filter.empty() && m_outType<0)) storage->SetInt(activeFamily,0);
        // Different assets may share a class and ID (e.g. lamp posts and table
        // lamps). Group by the displayed name within a section, never by ID alone.
        auto appendFamilies = [&](const char* section, const std::vector<LO*>& members, int depth, Mark mark)
        {
            const int n = int(members.size());
            if (!n) return;
            std::vector<int> parent(n);
            std::vector<std::string> names;
            names.reserve(n);
            std::unordered_map<std::string,int> labels;
            for (int i=0;i<n;++i)
            {
                auto* p = members[i];
                names.push_back(displayName(p));
                parent[i] = names.back().empty() ? i : labels.emplace(Lower(names.back()),i).first->second;
            }
            // Index chains preserve the source order without allocating a vector for each singleton.
            std::vector<int> next(n,-1), last(n,-1), sizes(n);
            for (int i=0;i<n;++i)
            {
                const int first = parent[i];
                if (last[first]>=0) next[last[first]]=i;
                last[first]=i;
                ++sizes[first];
            }
            ImGui::PushID(section);
            for (int i=0;i<n;++i)
            {
                if (!sizes[i]) continue;
                auto* p = members[i];
                const Mark glyph = mark!=Mark::Root ? mark :
                    InfoOfType(TypeOfLo(p)).vg==VG_Characters ? Mark::Person : Mark::Object;
                const bool repeated = sizes[i]>1;
                const bool shape = TypeOfLo(p)==OT_Volume && std::strncmp(SzClass(p->Cid()),"SHAPE",5)==0;
                constexpr int span = 8;
                const bool large = sizes[i]>12;
                if (repeated)
                {
                    const auto key = ImGui::GetID(static_cast<const void*>(p));
                    bool sameId = true;
                    for (int j=i,k=0;j>=0;j=next[j],++k)
                    {
                        if (reveal && m_plSel==members[j])
                        {
                            storage->SetInt(activeFamily,int(key));
                            storage->SetInt(activeRange,k/span);
                        }
                        if (members[j]->oid!=p->oid) sameId=false;
                    }
                    const bool open = ImGuiID(storage->GetInt(activeFamily))==key;
                    rows.push_back({nullptr,depth,Mark::Folder,key,open,shape ? (nl ? "Vorm" : "Shape") : names[i],
                                    0,sizes[i],shape && sameId ? int(p->oid) : 0,true});
                    if (!open) continue;
                }
                const int range = storage->GetInt(activeRange,-1);
                for (int j=i,ordinal=0;j>=0;j=next[j],++ordinal)
                {
                    if (large)
                    {
                        const bool show=range==ordinal/span;
                        if (ordinal%span==0)
                        {
                            const auto key=ImGui::GetID(static_cast<const void*>(members[j]))^ImGui::GetID("range");
                            rows.push_back({nullptr,depth+1,Mark::Folder,key,show,
                                ordinal+1==sizes[i] ? std::to_string(ordinal+1) : Fmt("%d – %d",ordinal+1,std::min(sizes[i],ordinal+span)),
                                ordinal/span,0,0,false,true});
                        }
                        if (!show) continue;
                    }
                    auto* member = members[j];
                    if (reveal && m_plSel==member) focus = int(rows.size());
                    std::string label = shape ? (nl ? "Vorm" : "Shape") : names[j];
                    rows.push_back({member,depth+int(repeated)+int(large),glyph,0,false,std::move(label),repeated ? ordinal+1 : 0,
                                    0,shape && !repeated ? int(member->oid) : 0});
                }
            }
            ImGui::PopID();
        };
        if (searchChanged) ImGui::SetScrollY(0);
        if (resultsView)
        {
            rows.reserve(results.size());
            for (auto* p:results)
            {
                if (reveal && m_plSel==p) focus=int(rows.size());
                const auto icon=InfoOfType(TypeOfLo(p)).vg==VG_Characters ? Mark::Person :
                    TypeOfLo(p)==OT_Light ? Mark::Light : m_psw->mpproxy.count(p) ? Mark::Pin : Mark::Object;
                rows.push_back({p,0,icon,0,false,displayName(p)});
            }
            if (rows.empty()) ImGui::TextWrapped("%s",nl ? "Geen treffers in deze scène. Controleer het filter of zoek een bronmodel in de inventaris." :
                "No matches in this scene. Check the filter or look for a source model in the inventory.");
        }
        else
        {
            auto branch = [&](const char* id,int depth,Mark mark,std::string label,bool initial,bool ancestor)
            {
                const auto key = ImGui::GetID(id);
                if (ancestor) storage->SetBool(key,true);
                const bool open = storage->GetBool(key,initial);
                rows.push_back({nullptr,depth,mark,key,open,std::move(label)});
                return open;
            };
            using Types = std::initializer_list<OBJTYPE>;
            auto count = [&](Types types) { int n=0; for (auto type : types) n+=actype[type]; return n; };
            auto hasTarget = [&](Types types) { return std::find(types.begin(),types.end(),target)!=types.end(); };
            auto append = [&](const char* id,Types types,int depth,Mark mark)
            {
                std::vector<LO*> members;
                members.reserve(count(types));
                for (auto type : types) members.insert(members.end(),byType[type].begin(),byType[type].end());
                appendFamilies(id,members,depth,mark);
            };
            auto group = [&](const char* id,const char* label,Types types,Mark mark,int depth=2)
            {
                const int n = count(types);
                if (!n) return;
                const bool open = branch(id,depth,mark,label,false,hasTarget(types));
                rows.back().count = n;
                if (open) append(id,types,depth+1,mark == Mark::Folder ? Mark::Object : mark);
            };
            // Use the Sly 3 world prefixes from core/world.cpp. Some private level indexes use
            // the record number for episode (e.g. record 4 is still v_canal, Venice).
            const auto& code = m_index.entry.name;
            std::string world = PrettyGroupName(code);
            if (code.size()>2 && code[1]=='_')
                switch (code[0])
                {
                    case 'v': world = nl ? "Venetië" : "Venice"; break;
                    case 'o': world = "Outback"; break;
                    case 'h': world = nl ? "Nederland" : "Holland"; break;
                    case 'c': world = "China"; break;
                    case 'p': world = nl ? "Piraten" : "Pirates"; break;
                    case 'm': world = nl ? "Kaine-eiland" : "Kaine Island"; break;
                }
            if (Lower(world)!=Lower(m_index.entry.name)) world += "  ·  " + m_index.entry.name;
            if (branch("root",0,Mark::Root,world,true,reveal))
            {
                const Types level{OT_Mesh,OT_Water,OT_Sky}, props{OT_Prop,OT_Breakable,OT_Proxy}, lights{OT_Light};
                if (count(level)+count(props)+count(lights) && branch("world",1,Mark::Folder,
                    nl ? "Omgeving" : "Environment",true,hasTarget(level)||hasTarget(props)||hasTarget(lights)))
                {
                    group("land",nl ? "Landschap" : "Scenery",level,Mark::Folder);
                    group("props",T("Props"),props,Mark::Folder);
                    group("lights",T("Lights"),lights,Mark::Light);
                }
                const Types paths{OT_Path,OT_Traversal,OT_NavMesh}, cameras{OT_Camera,OT_CameraZone};
                const Types triggers{OT_Trigger,OT_Sensor}, volumes{OT_Volume};
                const Types actions{OT_Button,OT_Checkpoint,OT_Door,OT_Warp,OT_HideSpot,OT_Spawner,OT_Carryable,OT_Turret};
                if (count(paths)+count(cameras)+count(triggers)+count(volumes)+count(actions) && branch("game",1,Mark::Folder,
                    T("Gameplay"),h>=405,hasTarget(paths)||hasTarget(cameras)||hasTarget(triggers)||hasTarget(volumes)||hasTarget(actions)))
                {
                    group("paths",T("Paths"),paths,Mark::Path);
                    group("cameras",T("Cameras"),cameras,Mark::Camera);
                    group("triggers",T("Triggers"),triggers,Mark::Trigger);
                    group("volumes",T("Volumes"),volumes,Mark::Trigger);
                    group("actions",nl ? "Interacties" : "Interactions",actions,Mark::Folder);
                }
                const Types cast{OT_Player,OT_Npc,OT_Boss}, guards{OT_Guard,OT_Swarmer};
                if (count(cast)+count(guards) && branch("cast",1,Mark::Folder,T("Characters"),true,hasTarget(cast)||hasTarget(guards)))
                {
                    if (count(cast)<=8) append("cast",cast,2,Mark::Person);
                    else group("actors",nl ? "Rollen" : "Actors",cast,Mark::Person);
                    group("guards",T("Guards"),guards,Mark::Person);
                }
                group("collect",nl ? "Verzamelobjecten" : "Collectibles",{OT_Pickup,OT_Loot,OT_Vault},Mark::Diamond,1);
                group("jobs",T("Missions"),{OT_Job,OT_Task,OT_JobMarker,OT_Scene},Mark::Folder,1);
                group("fx",nl ? "Geluid en effecten" : "Sound and effects",{OT_Sound,OT_Effect},Mark::Note,1);
                group("logic",T("Logic"),{OT_Logic,OT_Animation,OT_Interest,OT_Ui,OT_Grouper},Mark::Folder,1);
                group("other",T("Other"),{OT_Other},Mark::Folder,1);
            }
        }

        // Navigation follows exactly the rows in this child, including expanded
        // ranges. The keyboard cursor may sit on a folder or on an unselected
        // Ctrl-navigation target, so it is deliberately not the primary selection.
        const auto rowId=[](const Row& row) {
            return row.object ? ImGui::GetID(static_cast<const void*>(row.object)) : row.key;
        };
        const auto toggle=[&](const Row& row) {
            if (row.range) storage->SetInt(activeRange,row.open ? -1 : row.occurrence);
            else if (row.family)
            {
                storage->SetInt(activeFamily,row.open ? 0 : int(row.key));
                storage->SetInt(activeRange,-1);
            }
            else if (!row.object) storage->SetBool(row.key,!row.open);
        };
        if ((enterResults || focusResults) && !rows.empty()) ImGui::SetWindowFocus();
        m_treeKeys=ImGui::IsWindowFocused() && !input.AppFocusLost;
        if (searchChanged) m_treeCursor=0;
        int cursor=focus;
        const int rowCount=int(rows.size());
        if (cursor<0 && m_treeCursor)
            for (int i=0;i<rowCount;++i)
                if (rowId(rows[i])==m_treeCursor) { cursor=i; break; }
        if (cursor<0 && !searchChanged && m_plSel)
            for (int i=0;i<rowCount;++i)
                if (rows[i].object==m_plSel) { cursor=i; break; }
        const int page=std::max(1,int(lines)-(resultsView ? 1 : 2));
        bool removeRow=false;
        const bool keyboard=m_treeKeys && !input.WantTextInput && !input.KeyAlt && !input.KeySuper &&
            !ImGui::IsAnyItemActive() && !ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopup) &&
            !m_fClickPending && !m_fBoxDrag && !m_fLibraryFlying && m_axisDrag<0 && m_paletteDrag<0 && m_prefabDrag<0 &&
            !input.MouseDown[0] && !input.MouseDown[1] && !input.MouseDown[2];
        if (keyboard && input.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_A,false))
        {
            // In a filtered list Ctrl+A is scoped to the current results.
            const std::set<LO*> matches(results.begin(),results.end());
            SelectWhere([&](LO* object){ return (!resultsView || matches.count(object)) && FSelectable(object); },false);
        }
        else if (rowCount && (keyboard || enterResults))
        {
            const auto pressed=[](ImGuiKey a,ImGuiKey b) { return ImGui::IsKeyPressed(a) || ImGui::IsKeyPressed(b); };
            const bool accept=ImGui::IsKeyPressed(ImGuiKey_Enter,false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter,false) ||
                              ImGui::IsKeyPressed(ImGuiKey_Space,false);
            int next=cursor;
            bool choose=false;
            if (enterResults || pressed(ImGuiKey_Home,ImGuiKey_Keypad7)) next=0;
            else if (pressed(ImGuiKey_End,ImGuiKey_Keypad1)) next=rowCount-1;
            else if (pressed(ImGuiKey_UpArrow,ImGuiKey_Keypad8)) next=cursor<0 ? rowCount-1 : std::max(0,cursor-1);
            else if (pressed(ImGuiKey_DownArrow,ImGuiKey_Keypad2)) next=std::min(rowCount-1,cursor+1);
            else if (pressed(ImGuiKey_PageUp,ImGuiKey_Keypad9)) next=std::max(0,cursor-page);
            else if (pressed(ImGuiKey_PageDown,ImGuiKey_Keypad3)) next=std::min(rowCount-1,std::max(0,cursor)+page);
            else if (cursor>=0)
            {
                const auto& row=rows[cursor];
                if (pressed(ImGuiKey_LeftArrow,ImGuiKey_Keypad4))
                {
                    if (!row.object && row.open) toggle(row);
                    else for (int i=cursor-1;i>=0;--i)
                        if (rows[i].depth<row.depth) { next=i; break; }
                }
                else if (pressed(ImGuiKey_RightArrow,ImGuiKey_Keypad6))
                {
                    if (!row.object && !row.open) toggle(row);
                    else if (cursor+1<rowCount && rows[cursor+1].depth>row.depth) ++next;
                }
                else if (accept && !row.object) toggle(row);
                else if (row.object && (accept || (!input.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_F,false))))
                {
                    if (input.KeyCtrl || input.KeyShift) SelectSceneRow(row.object);
                    else if (FSelected(SceneModelOwner(row.object))) FrameSelected();
                    else choose=true;
                }
                else if (ImGui::IsKeyPressed(ImGuiKey_Delete,false))
                {
                    LO* target=row.object ? SceneModelOwner(row.object) : nullptr;
                    removeRow=target && FSelected(target) && TreeCanDelete();
                    if (!removeRow) Status(nl ? "Kies eerst een verwijderbare plaatsing." :
                        "Select a removable placement first.");
                }
            }
            else if (accept) next=0;
            if (next>=0 && (choose || enterResults || next!=cursor))
            {
                cursor=next;
                if (rows[cursor].object && !input.KeyCtrl) SelectSceneRow(rows[cursor].object);
                const int start=int(std::ceil(ImGui::GetScrollY()/stride));
                const int end=int(std::floor((ImGui::GetScrollY()+listHeight)/stride));
                const int head=!resultsView && start>0 && lines>=4 ? 1 : 0;
                if (cursor<start+head || cursor>=end || enterResults)
                {
                    const int topRow=cursor<start+head || enterResults ? cursor-head : cursor+1-int(lines);
                    ImGui::SetScrollY(float(std::max(0,topRow))*stride);
                }
            }
        }
        m_treeCursor=cursor>=0 ? rowId(rows[cursor]) : 0;
        if (m_fScripted) { m_treeTestCount=rowCount; m_treeTestRow=cursor+1; }

        // Keep the nearest section visible when its actual header scrolls out of view.
        const float em = ImGui::GetTextLineHeight(), rowH = stride - 1.f;
        const auto detail = [](const Row& row)
        {
            return row.detailId ? "  #"+std::to_string(row.detailId) : std::string();
        };
        float pinned = 0;
        const int first = int(std::ceil(ImGui::GetScrollY()/stride));
        if (!resultsView && first>0 && first+1<int(rows.size()) && lines>=4)
        {
            int depth = rows[first+1].depth;
            std::string path;
            for (int i=first, n=0;i>=0 && depth>0 && n<2;--i)
            {
                if (rows[i].depth>=depth || rows[i].object) continue;
                if (rows[i].depth==0 && !path.empty() && rows[i].mark==Mark::Root) break;
                depth=rows[i].depth;
                const std::string label = rows[i].label+detail(rows[i]);
                path = n++ ? label+"  ›  "+path : label;
            }
            if (path.empty() && (!filter.empty() || m_outType>=0)) path = nl ? "Resultaten" : "Results";
            if (!path.empty())
            {
                auto* draw = ImGui::GetWindowDrawList();
                const auto lo=draw->GetClipRectMin();
                const float end=draw->GetClipRectMax().x;
                pinned=stride;
                draw->AddRectFilled(lo,{end,lo.y+pinned},st::u32(st::forge::raised),3);
                draw->AddText({lo.x+5,lo.y+(pinned-em)*.5f},st::u32(gold),FitSceneLabel(path,end-lo.x-9).c_str());
                if (ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(lo,{end,lo.y+pinned}))
                    ImGui::SetTooltip("%s",path.c_str());
            }
        }
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,{4,1});
        ImGui::PushStyleColor(ImGuiCol_Header,st::vec(blue));
        ImGui::PushStyleColor(ImGuiCol_HeaderHovered,st::vec(0x263F73));
        ImGui::PushStyleColor(ImGuiCol_HeaderActive,st::vec(0x3458A0));
        ImGuiListClipper clip;
        clip.Begin(int(rows.size()),stride);
        if (focus>=0)
        {
            if (!enterResults) ImGui::SetScrollY(std::max(0.f,float(focus)-std::floor(lines*.4f))*stride);
            m_fScrollTree = m_fOutScroll = false;
        }
        const auto* original = m_psw.get();
        while (clip.Step() && original == m_psw.get())
            for (int i=clip.DisplayStart; i<clip.DisplayEnd && original == m_psw.get(); ++i)
            {
                const auto& row = rows[std::size_t(i)];
                auto* p = row.object;
                const auto at = ImGui::GetCursorScreenPos();
                auto* dl = ImGui::GetWindowDrawList();
                const float middle=at.y+rowH*.5f;
                const float y=middle-(resultsView ? em*.5f+1.f : 0.f);
                const float rowTextH=resultsView ? em*2.f+2.f : em;
                if (middle-rowTextH*.5f < dl->GetClipRectMin().y+pinned || middle+rowTextH*.5f > dl->GetClipRectMax().y)
                {
                    ImGui::Dummy({0,rowH});
                    continue;
                }
                const bool selected = p && FSelected(p);
                const auto key=rowId(row);
                if (p) ImGui::PushID(p); else ImGui::PushID(int(row.key));
                float end = at.x + ImGui::GetContentRegionAvail().x - 3;
                const bool click=ImGui::Selectable("##scene-row",selected,0,{0,rowH});
                if (m_fScripted && ImGui::IsItemVisible()) m_treeTestPoints["click,"+std::to_string(i+1)]=details::center();
                if (click || ImGui::IsItemClicked(ImGuiMouseButton_Right))
                {
                    cursor=i;
                    m_treeCursor=key;
                    if (click && p) SelectSceneRow(p);
                    else if (click) toggle(row);
                }
                if (m_treeKeys && cursor==i)
                    dl->AddRectFilled({at.x,at.y+1},{at.x+2,at.y+rowH-1},st::u32(gold),1.f);
                const float x = at.x + (resultsView ? 11 : 19) + row.depth * (w<240 ? 10.f : 15.f);
                const auto text = st::u32(p && FHidden(p) && !selected ? st::forge::muted : st::forge::text);
                const auto ink = row.mark==Mark::Root || (row.family && row.open) ? st::u32(gold) : text;
                const auto pt = [&](float dx,float dy) { return ImVec2(x+dx,y+dy); };
                const auto line = [&](float a,float b,float c,float d) { dl->AddLine(pt(a,b),pt(c,d),ink,1.35f); };
                if (!p)
                {
                    if (row.open) { line(-17,-2,-14,1); line(-14,1,-11,-2); }
                    else { line(-15,-3,-12,0); line(-12,0,-15,3); }
                }
                switch (row.mark)
                {
                case Mark::Pin:
                    DrawSceneIcon(dl,pt(-7,-7),.7f,st::u32(0x93D6EB),9);
                    break;
                case Mark::Root: case Mark::Folder:
                    dl->AddRectFilled(pt(-6,-5),pt(-1,0),ink,1.2f);
                    dl->AddRectFilled(pt(-6,-3.5f),pt(6,5),ink,1.3f);
                    if (row.open) dl->AddQuadFilled(pt(-4,-1),pt(7,-1),pt(6,5),pt(-6,5),st::u32(0x11182D,.22f));
                    break;
                case Mark::Person:
                    dl->AddCircleFilled(pt(0,-4),2.6f,ink);
                    dl->AddRectFilled(pt(-4.6f,0),pt(4.6f,5.5f),ink,2.4f);
                    break;
                case Mark::Camera:
                    dl->AddRect(pt(-6,-4),pt(2,4),ink,1.2f,0,1.3f);
                    dl->AddTriangleFilled(pt(2,0),pt(6,-4),pt(6,4),ink);
                    break;
                case Mark::Light:
                    dl->AddCircle(pt(0,-1),4.1f,ink,14,1.35f);
                    line(-2,5,2,5); line(0,0,0,3);
                    break;
                case Mark::Diamond:
                    line(-6,-2,-3,-5); line(-3,-5,3,-5); line(3,-5,6,-2);
                    line(-6,-2,6,-2); line(-6,-2,0,5); line(0,5,6,-2);
                    line(-2,-2,0,5); line(2,-2,0,5);
                    break;
                case Mark::Path:
                    line(-5,4,0,-4); line(0,-4,5,2);
                    dl->AddCircleFilled(pt(-5,4),1.9f,ink); dl->AddCircleFilled(pt(5,2),1.9f,ink);
                    break;
                case Mark::Trigger:
                    dl->AddCircle(pt(0,-1),4.8f,ink,14,1.3f); line(0,-2,0,6);
                    break;
                case Mark::Note:
                    line(-3,-4,-3,3); line(-3,-4,5,-6); line(5,-6,5,2);
                    dl->AddCircleFilled(pt(-5,4),2,ink); dl->AddCircleFilled(pt(3,3),2,ink);
                    break;
                case Mark::Object:
                    line(-6,-3,0,-6); line(0,-6,6,-3); line(-6,-3,0,0); line(6,-3,0,0);
                    line(-6,-3,-6,3); line(6,-3,6,3); line(0,0,0,6); line(-6,3,0,6); line(0,6,6,3);
                    break;
                }
                const auto ref = detail(row);
                const LO* owner = p;
                while (owner && owner->oidInstance<=0 && owner->paloParent) owner=owner->paloParent;
                if (owner && owner->oidInstance<=0 && owner->ploNs && owner->ploNs->oidInstance>0) owner=owner->ploNs;
                const int placement=owner && owner->oidInstance>0 ? int(owner->oidInstance) : 0;
                const LO* placedRoot = p;
                while (placedRoot && placedRoot->paloParent) placedRoot=placedRoot->paloParent;
                const auto repeated=m_repeatKey.find(placedRoot);
                const auto suffix = row.count ? std::to_string(row.count) :
                    p && repeated!=m_repeatKey.end() ? "#"+std::to_string(repeated->second) :
                    p && (resultsView || row.occurrence) ? "#"+std::to_string(placement ? placement : int(p->oid)) : std::string();
                if (resultsView && p)
                {
                    // A location can exist without a live model. Distinguish it
                    // from fixed geometry and show only a recorded position.
                    const bool writable=EditTarget(p)==p;
                    const bool spatial=TreeCanFrame(p);
                    const char* status=FHidden(p) ? (nl ? "Verborgen" : "Hidden") :
                        !spatial ? (nl ? "Geen positie" : "No position") :
                        row.mark==Mark::Pin ? (nl ? "Laadpunt" : "Load point") : (nl ? "Vast" : "Fixed");
                    const auto muted=st::u32(selected ? 0xD5E4FD : st::forge::muted);
                    const float infoY=y+em+2.f;
                    DrawSceneIcon(dl,{x-6,infoY-6},.6f,writable ? muted : st::u32(gold),writable ? 1 : 19);
                    const float available=end-x-12;
                    std::string info=status;
                    if (spatial)
                    {
                        const auto v=PosWorld(p)*.01f;
                        for (const char* format:{"%s   X %.1f   Y %.1f   Z %.1f m","%s   %.1f, %.1f, %.1f m","%s   %.0f, %.0f, %.0f m"})
                        {
                            const auto candidate=Fmt(format,status,v.x,v.y,v.z);
                            if (ImGui::CalcTextSize(candidate.c_str()).x<=available) { info=candidate; break; }
                        }
                        if (info==status)
                            info=Fmt("%.0f, %.0f, %.0f m",v.x,v.y,v.z);
                    }
                    dl->AddText({x+12,infoY-em*.5f},muted,FitSceneLabel(info,available).c_str());
                    dl->AddLine({at.x+4,at.y+rowH},{end,at.y+rowH},st::u32(st::forge::line,.65f));
                }
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
                {
                    if (p)
                    {
                        std::string tip = row.label + (!suffix.empty() ? "  "+suffix : "") + "\n" +
                            Fmt("%s  ·  ID %d",SzClass(p->Cid()),p->oid);
                        if (p->paloParent) tip += std::string(nl ? "\nOnder " : "\nParent  ")+NameOfObject(p->paloParent);
                        else if (!GroupNameOf(p).empty()) tip += "\n"+GroupNameOf(p);
                        if (placement) tip += Fmt(nl ? "\nPlaatsing %d" : "\nPlacement %d",placement);
                        if (m_psw->mpproxy.count(p)) tip+=nl ? "\nHet spel laadt dit model wanneer nodig." :
                            "\nThe game loads this model when needed.";
                        if (TreeCanFrame(p))
                        {
                            const auto pos=PosWorld(p)*.01f;
                            tip += Fmt("\nX %.2f   Y %.2f   Z %.2f m",pos.x,pos.y,pos.z);
                        }
                        const auto* editable=EditTarget(p);
                        tip+=!editable ? (nl ? "\nAlleen bekijken" : "\nRead only") :
                            editable!=p ? (nl ? "\nGedeelde plaatsing" : "\nShared placement") : CanRemove(p)
                            ? (nl ? "\nBewerkbaar en verwijderbaar" : "\nEditable and removable")
                            : (nl ? "\nBewerkbaar, verwijderen geblokkeerd" : "\nEditable, removal unavailable");
                        tip+=nl ? "\nEnter of F brengt de selectie in beeld. Ctrl+klik selecteert meerdere objecten." :
                            "\nEnter or F frames the selection. Ctrl+click selects multiple objects.";
                        if (ImGui::BeginTooltip())
                        {
                            ImGui::PushTextWrapPos(std::min(400.f,ImGui::GetIO().DisplaySize.x*.65f));
                            ImGui::TextUnformatted(tip.c_str());
                            ImGui::PopTextWrapPos();
                            ImGui::EndTooltip();
                        }
                    }
                    else if (ImGui::CalcTextSize(row.label.c_str()).x + ImGui::CalcTextSize(ref.c_str()).x +
                             ImGui::CalcTextSize(suffix.c_str()).x + 5.f > end-x-12)
                        ImGui::SetTooltip("%s%s",row.label.c_str(),ref.c_str());
                }
                if (!suffix.empty() && ImGui::CalcTextSize(suffix.c_str()).x+em+6.f<=end-x-12)
                {
                    end -= ImGui::CalcTextSize(suffix.c_str()).x;
                    const auto muted = selected || (row.family && row.open) ? gold : st::forge::muted;
                    dl->AddText({end,y-em*.5f},st::u32(muted),suffix.c_str());
                    end -= 5.f;
                }
                const bool showRef=!ref.empty() && ImGui::CalcTextSize(ref.c_str()).x+em<=end-x-12;
                const auto name = FitSceneLabel(row.label,end-x-12-(showRef ? ImGui::CalcTextSize(ref.c_str()).x : 0.f));
                dl->AddText({x+12,y-em*.5f},text,name.c_str());
                if (showRef) dl->AddText({x+12+ImGui::CalcTextSize(name.c_str()).x,y-em*.5f},st::u32(st::forge::muted),ref.c_str());
                if (p) OutlinerContextMenu(p);
                ImGui::PopID();
            }
        ImGui::PopStyleColor(3);
        ImGui::PopStyleVar();
        if (removeRow && m_psw.get()==original) DeleteSelection();
    }
    else
#endif
    if (m_outMode == 1 && filter.empty() && m_outType < 0) DrawTree();
    else if (m_outMode == 0 && filter.empty() && m_outType < 0)
    {
        // by type: one node per type (the selection's opened)
        for (int ot = 0; ot < OT_Max; ++ot)
        {
            if (!actype[ot]) continue;
            const OBJTYPEINFO& ti = InfoOfType(OBJTYPE(ot));
            char label[96];
            std::snprintf(label, sizeof(label), "%s  (%d)###ot%d", T(ti.plural), actype[ot], ot);
            if (m_fOutScroll && m_plSel && TypeOfLo(m_plSel) == ot) ImGui::SetNextItemOpen(true);
            ImGui::PushStyleColor(ImGuiCol_Text, st::vec(m_afTypeHidden[ot] || m_afVgHidden[ti.vg] ? st::muted : st::text2));
            const bool fOpen = ImGui::TreeNodeEx(label, ImGuiTreeNodeFlags_SpanAvailWidth);
            ImGui::PopStyleColor();
            if (!fOpen) continue;
            int n = 0;
            for (const auto& up : m_psw->aploAll)
                if (TypeOfLo(up.get()) == ot)
                {
                    DrawOutlinerRow(up.get(), "t");
                    if (++n >= 2000) { ImGui::TextDisabled("(%s 2000)", T("first")); break; }
                }
            ImGui::TreePop();
        }
    }
    else
    {
        ImGuiListClipper clip;
        std::vector<LO*> a;
        for (const auto& up : m_psw->aploAll)
            if (match(up.get())) a.push_back(up.get());
        if (m_fOutScroll && m_plSel)
            if (const auto it = std::find(a.begin(), a.end(), m_plSel); it != a.end())
            {
                ImGui::SetScrollY(float(it - a.begin()) * ImGui::GetTextLineHeightWithSpacing() - ImGui::GetWindowHeight() * 0.4f);
                m_fOutScroll = false;
            }
        clip.Begin(int(a.size()));
        while (clip.Step())
            for (int i = clip.DisplayStart; i < clip.DisplayEnd; ++i) DrawOutlinerRow(a[std::size_t(i)], "l");
        if (a.empty()) ImGui::TextDisabled("%s", T("(nothing matches)"));
    }
    ImGui::EndChild();
    ImGui::End();
    if (m_afterOutliner)
    {
        auto action=std::move(m_afterOutliner);
        m_afterOutliner={};
        action();
    }
}

// ---- the tool strip (left) and the status bar (bottom)

namespace
{
enum class ToolGlyph { Select, Move, Rotate, Scale, Frame, Hide, Isolate, Help };

bool SlyForgeToolButton(const char* id, ToolGlyph glyph, bool active = false)
{
    namespace sf = st::forge;
    ImGui::PushStyleColor(ImGuiCol_Button, st::vec(active ? sf::selected : sf::raised));
    const bool clicked = ImGui::Button(id, ImVec2(30, 28));
    ImGui::PopStyleColor();
    const ImVec2 lo = ImGui::GetItemRectMin(), hi = ImGui::GetItemRectMax();
    const ImVec2 center((lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f);
    const bool highlight = active || ImGui::IsItemHovered() || ImGui::IsItemFocused();
    const ImU32 ink = st::u32(highlight ? sf::accentHover : sf::text);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (highlight) dl->AddRect(lo, hi, st::u32(sf::accentHover, active ? 0.9f : 0.68f), 4.0f, 0, 1.0f);

    // In the same 24-unit coordinates as the SDK's Artwork.xaml geometry.
    constexpr float scale = 0.72f;
    const auto at = [&](float x, float y) { return ImVec2(center.x + (x - 12) * scale, center.y + (y - 12) * scale); };
    const auto line = [&](float x1, float y1, float x2, float y2) { dl->AddLine(at(x1, y1), at(x2, y2), ink, 1.45f); };
    const auto bend = [&](float x1, float y1, float x2, float y2, float x3, float y3) {
        const ImVec2 points[] = {at(x1, y1), at(x2, y2), at(x3, y3)};
        dl->AddPolyline(points, 3, ink, 0, 1.45f);
    };
    switch (glyph)
    {
    case ToolGlyph::Select:
        {
            const ImVec2 points[] = {at(5, 3), at(20, 14), at(13, 15), at(9, 21)};
            dl->AddPolyline(points, 4, ink, ImDrawFlags_Closed, 1.45f);
        }
        break;
    case ToolGlyph::Move:
        line(12, 2, 12, 22); line(2, 12, 22, 12);
        bend(8, 6, 12, 2, 16, 6); bend(8, 18, 12, 22, 16, 18);
        bend(6, 8, 2, 12, 6, 16); bend(18, 8, 22, 12, 18, 16);
        break;
    case ToolGlyph::Rotate:
        dl->PathArcTo(at(12, 12), 8 * scale, 0.65f, 6.15f, 20);
        dl->PathStroke(ink, 0, 1.45f);
        bend(20, 4, 20, 11, 13, 11);
        break;
    case ToolGlyph::Scale:
        bend(13, 3, 21, 3, 21, 11); line(21, 3, 11, 13);
        dl->AddRect(at(3, 13), at(11, 21), ink, 0, 0, 1.45f);
        break;
    case ToolGlyph::Frame:
        bend(4, 9, 4, 4, 9, 4); bend(15, 4, 20, 4, 20, 9);
        bend(4, 15, 4, 20, 9, 20); bend(15, 20, 20, 20, 20, 15);
        dl->AddCircleFilled(at(12, 12), 1.35f, ink);
        break;
    case ToolGlyph::Hide:
        dl->PathLineTo(at(2, 12)); dl->PathBezierQuadraticCurveTo(at(12, 0), at(22, 12), 14);
        dl->PathBezierQuadraticCurveTo(at(12, 24), at(2, 12), 14); dl->PathStroke(ink, 0, 1.35f);
        line(4, 20, 20, 4);
        break;
    case ToolGlyph::Isolate:
        bend(3, 8, 3, 3, 8, 3); bend(16, 3, 21, 3, 21, 8);
        bend(3, 16, 3, 21, 8, 21); bend(16, 21, 21, 21, 21, 16);
        dl->AddRect(at(9, 9), at(15, 15), ink, 0, 0, 1.45f);
        break;
    case ToolGlyph::Help:
        {
            dl->AddCircle(center, 8.0f, ink, 20, 1.35f);
            const ImVec2 size = ImGui::CalcTextSize("?");
            dl->AddText(ImVec2(center.x - size.x * 0.5f, center.y - size.y * 0.5f), ink, "?");
        }
        break;
    }
    return clicked;
}
} // namespace

void CEditor::DrawToolStrip()
{
    const bool sdk = m_eo.sdkParentWindow != 0;
    const float top = ImGui::GetFrameHeight();
    ImGui::SetNextWindowPos(ImVec2(6, top + 6), ImGuiCond_Always);
    ImGuiWindowFlags flags = ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings;
    if (sdk)
    {
        const float fullHeight = 8 * 28 + 9 * ImGui::GetStyle().ItemSpacing.y + 12;
        const float height = std::clamp(ImGui::GetIO().DisplaySize.y - top - 42.0f, 36.0f, fullHeight);
        const float scrollbar = height < fullHeight ? ImGui::GetStyle().ScrollbarSize : 0.0f;
        ImGui::SetNextWindowSize(ImVec2(40 + scrollbar, height), ImGuiCond_Always);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(5, 5));
        flags |= ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse;
    }
    else
    {
        ImGui::SetNextWindowSize(ImVec2(52, 0), ImGuiCond_Always);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(6, 8));
        flags |= ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize;
    }
    ImGui::Begin("##tools", nullptr, flags);
    struct TOOL { const char* label; const char* tip; int gizmo; const char* id; ToolGlyph glyph; };
    const TOOL s_atool[] = {
        {T("Sel"), T("Select (Q): click picks, Ctrl+click adds / removes, Shift+click adds, drag in empty space draws a box"), -1, "##select", ToolGlyph::Select},
        {T("Mov"), T("Move (W): drag an arrow; the grid snap is on the status bar"), 0, "##move", ToolGlyph::Move},
        {T("Rot"), T("Rotate (E): drag a ring; the angle snap is on the status bar"), 1, "##rotate", ToolGlyph::Rotate},
        {T("Scl"), T("Scale (R): drag a box handle (Shift: all axes)"), 2, "##scale", ToolGlyph::Scale},
    };
    for (int i = 0; i < 4; ++i)
    {
        const bool fOn = (i == 0 && m_tool == 0) || (i > 0 && m_tool != 0 && m_gizmo == s_atool[i].gizmo);
        bool clicked;
        if (sdk) clicked = SlyForgeToolButton(s_atool[i].id, s_atool[i].glyph, fOn);
        else
        {
            ImGui::PushStyleColor(ImGuiCol_Button, st::vec(fOn ? st::accent : st::raised));
            clicked = ImGui::Button(s_atool[i].label, ImVec2(40, 34));
            ImGui::PopStyleColor();
        }
        if (clicked)
        {
            m_tool = i == 0 ? 0 : 1;
            if (i > 0) m_gizmo = s_atool[i].gizmo;
        }
        EdTip(s_atool[i].tip);
    }
    ImGui::Separator();
    if (sdk ? SlyForgeToolButton("##frame", ToolGlyph::Frame) : ImGui::Button(TL("F", "toolframe").c_str(), ImVec2(40, 30))) FrameSelected();
    EdTip(T("Frame the selection (F)"));
    if (sdk ? SlyForgeToolButton("##hide", ToolGlyph::Hide) : ImGui::Button(TL("H", "toolhide").c_str(), ImVec2(40, 30))) HideSelection(true);
    EdTip(T("Hide the selection (H); Alt+H shows everything again"));
    if (sdk ? SlyForgeToolButton("##isolate", ToolGlyph::Isolate, !m_setIsolate.empty()) : ImGui::Button(TL("I", "toolisolate").c_str(), ImVec2(40, 30)))
    {
        if (m_setIsolate.empty()) IsolateSelection();
        else { m_setIsolate.clear(); InvalidateVis(); }
    }
    EdTip(T("Isolate the selection (I): only it is shown; again: everything"));
    if (sdk)
    {
        const bool showingHelp = m_fShowHelp || m_fShowKeys;
        if (SlyForgeToolButton("##help", ToolGlyph::Help, showingHelp))
        {
            m_fShowHelp = !showingHelp;
            m_fShowKeys = false;
        }
        EdTip((std::string(T("Getting started")) + " (F1)").c_str());
    }
    ImGui::End();
    ImGui::PopStyleVar();
}

void CEditor::DrawStatusBar()
{
    const ImVec2 size = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos(ImVec2(0, size.y - 30), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(size.x, 30), ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10, 3));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(6, 2));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, ImVec2(1, 30));
    ImGui::Begin("##status", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
    ImGui::PopStyleVar();
    // the right part: selection, snapping, camera
    const bool sdk = m_eo.sdkParentWindow != 0;
#if EDGAME_SLY3
    const bool forge = m_fLibraryRun;
#else
    const bool forge = false;
#endif
    const bool compact = forge || (sdk && size.x < 850.0f);
    const uint32_t quiet = sdk ? st::forge::muted : st::muted;
    const char* snapLabel = forge ? (EditorLanguage() == "nl" ? "Hoek en schaal" : "Angle and scale") : T("Grid snap");
    const float snapWidth = ImGui::CalcTextSize(snapLabel).x + 2.0f * ImGui::GetStyle().FramePadding.x;
    const float wRight = compact ? snapWidth + 10.0f : std::min(size.x * 0.62f, 760.0f);
    ImGui::AlignTextToFramePadding();
    if (forge)
    {
        const auto start = ImGui::GetWindowPos();
        const auto left = start.x + 10.f, mid = start.y + 15.f, y = mid - ImGui::GetTextLineHeight() * .5f;
        auto* draw = ImGui::GetWindowDrawList();
        float right = start.x + size.x - wRight - 14.f;
        std::string message = m_status.substr(0, m_status.find_first_of("\r\n"));
        const auto selection = Fmt("%zu %s", m_asel.size(), T("selected"));
        const float selWidth = ImGui::CalcTextSize(selection.c_str()).x;
        const float msgWidth = ImGui::CalcTextSize(message.c_str()).x;
        // A zero selection is less useful than a complete instruction.
        if (selection != message && right - left > selWidth + 110.f &&
            (!m_asel.empty() || msgWidth + selWidth + 24.f <= right - left))
        {
            right -= selWidth;
            draw->AddText({right,y}, st::u32(m_asel.empty() ? st::forge::muted : st::forge::accent), selection.c_str());
            right -= 24.f;
        }
        const auto camera = Fmt("X %.0f   Y %.0f   Z %.0f", m_cam.pos.x, m_cam.pos.y, m_cam.pos.z);
        const float camWidth = ImGui::CalcTextSize(camera.c_str()).x;
        if (right - left >= msgWidth + camWidth + 28.f)
        {
            right -= camWidth;
            draw->AddText({right,y}, st::u32(st::forge::muted), camera.c_str());
            if (ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect({right,mid-11},{right+camWidth,mid+11}))
                ImGui::SetTooltip(EditorLanguage()=="nl" ? "Camerapositie  ·  Snelheid %.0f" : "Camera position  ·  Speed %.0f",m_speed);
            right -= 24.f;
        }
        const float available = right-left;
        // Keep complete shortcuts on narrow viewports. Hover still shows the
        // full line. A single long diagnostic keeps the usual UTF-8 ellipsis.
        if (msgWidth > available && message.find("  ·  ") != std::string::npos)
        {
            const auto nl = EditorLanguage() == "nl";
            if (message.find(nl ? "Wiel zoomt  ·  " : "Wheel to zoom  ·  ") == 0)
                message = nl ? "Wiel zoomt  ·  Rechts slepen  ·  Alt + wiel voor lagen  ·  N inventaris"
                             : "Wheel zoom  ·  Right-drag to pan  ·  Alt + wheel for layers  ·  N inventory";
            while (ImGui::CalcTextSize(message.c_str()).x > available)
            {
                const auto end = message.rfind("  ·  ");
                if (end == std::string::npos) break;
                message.resize(end);
            }
        }
        if (ImGui::CalcTextSize(message.c_str()).x > available)
        {
            const char* stop = nullptr;
            ImGui::GetFont()->CalcTextSizeA(ImGui::GetFontSize(),std::max(0.f,available-ImGui::CalcTextSize("…").x),
                                            0.f,message.c_str(),nullptr,&stop);
            message.resize(stop-message.c_str());
            message += "…";
        }
        if (available >= ImGui::CalcTextSize("…").x)
            draw->AddText({left,y},st::u32(st::forge::text),message.c_str());
        if (message != m_status && ImGui::IsWindowHovered() &&
            ImGui::IsMouseHoveringRect({left,mid-11},{right,mid+11}) && ImGui::BeginTooltip())
        {
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX()+std::min(530.f,size.x*.8f));
            ImGui::TextUnformatted(m_status.c_str());
            ImGui::PopTextWrapPos();
            ImGui::EndTooltip();
        }
        ImGui::SetCursorScreenPos({start.x+size.x-wRight,mid-ImGui::GetFrameHeight()*.5f});
    }
    else
    {
        // (clipped before the right part; the whole line in the tooltip)
        const ImVec2 p0 = ImGui::GetCursorScreenPos();
        const float wText = std::max(40.0f, size.x - wRight - 24.0f);
        ImGui::PushClipRect(p0, ImVec2(p0.x + wText, p0.y + 30.0f), true);
        ImGui::TextColored(st::vec(sdk ? st::forge::text : st::text2), "%s", m_status.c_str());
        ImGui::PopClipRect();
        if (ImGui::IsItemHovered() && ImGui::CalcTextSize(m_status.c_str()).x > wText) ImGui::SetTooltip("%s", m_status.c_str());
        ImGui::SameLine(size.x - wRight);
    }
    if (compact)
    {
        if (ImGui::Button(snapLabel)) ImGui::OpenPopup("snapsettings");
        if (!ImGui::BeginPopup("snapsettings"))
        {
            ImGui::End();
            ImGui::PopStyleVar(2);
            return;
        }
    }
    else
    {
        ImGui::TextColored(st::vec(quiet), "%zu %s", m_asel.size(), T("selected"));
        ImGui::SameLine();
    }
    bool fChanged = false;
    char sz[32];
    if (!forge)
    {
        fChanged |= ImGui::Checkbox(T("Grid"), &m_fGridSnap);
        EdTip(T("Snap moves to the grid (Ctrl while dragging: the other way)"));
        ImGui::SameLine();
        ImGui::SetNextItemWidth(70);
        static const float s_agrid[] = {1, 2, 4, 8, 16, 32, 64, 128, 256, 512, 1024};
        std::snprintf(sz, sizeof(sz), "%g", m_gridSize);
        if (ImGui::BeginCombo("##grid", sz))
        {
            for (float g : s_agrid)
            {
                std::snprintf(sz, sizeof(sz), "%g", g);
                if (ImGui::Selectable(sz, g == m_gridSize)) { m_gridSize = g; fChanged = true; }
            }
            ImGui::EndCombo();
        }
        EdTip(T("Grid size ([ and ] change it)"));
        if (!compact) ImGui::SameLine();
    }
    fChanged |= ImGui::Checkbox(T("Angle"), &m_fAngleSnap);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(60);
    static const float s_aang[] = {1, 5, 10, 15, 30, 45, 90};
    std::snprintf(sz, sizeof(sz), "%g°", m_angleSnap);
    if (ImGui::BeginCombo("##angle", sz))
    {
        for (float g : s_aang)
        {
            std::snprintf(sz, sizeof(sz), "%g°", g);
            if (ImGui::Selectable(sz, g == m_angleSnap)) { m_angleSnap = g; fChanged = true; }
        }
        ImGui::EndCombo();
    }
    if (!compact) ImGui::SameLine();
    fChanged |= ImGui::Checkbox(T("Scale"), &m_fScaleSnap);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(60);
    static const float s_asc[] = {0.05f, 0.1f, 0.25f, 0.5f};
    std::snprintf(sz, sizeof(sz), "%g", m_scaleSnap);
    if (ImGui::BeginCombo("##scalesnap", sz))
    {
        for (float g : s_asc)
        {
            std::snprintf(sz, sizeof(sz), "%g", g);
            if (ImGui::Selectable(sz, g == m_scaleSnap)) { m_scaleSnap = g; fChanged = true; }
        }
        ImGui::EndCombo();
    }
    if (compact) ImGui::EndPopup();
    else
    {
        ImGui::SameLine();
        ImGui::TextColored(st::vec(quiet), "  %.0f, %.0f, %.0f  x%.0f", m_cam.pos.x, m_cam.pos.y, m_cam.pos.z, m_speed);
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
    if (fChanged) SaveViewState();
}

}  // namespace edimpl
