// Included in editor_create.inc. Never retain an LO across Reload.
// Every loaded root of one placement shares a matrix offset. Only the
// first root receives oidInstance and several placements may share that ID.
std::size_t CEditor::PaletteMatrix(const LO* root) const
{
    if (!root) return 0;
    while (root->paloParent) root=root->paloParent;
    if (const auto owner=m_sceneProxyOwners.find(root); owner!=m_sceneProxyOwners.end()) root=owner->second;
    if (const auto live=m_placementRecord.find(root); live!=m_placementRecord.end())
        return m_rec.aobj[live->second].ibMatrix;
    // A streaming prop has its own LOX. Its displayed ALO is editor-only.
    if (root->Cid()==EDCID(6))
        if (const auto object=m_mpobj.find(root); object!=m_mpobj.end() && object->second.imat>=0)
            return m_rec.afield[object->second.imat].ib;
    return 0;
}

void CEditor::BuildScenePalette()
{
    m_palette.clear();
    std::set<std::size_t> seen;
    std::set<std::pair<int,int>> actorSources;
    const int baseOid = m_index.maxOid();

    std::unordered_map<const LO*, int> live;
    int current = 0;
    for (auto& obj : m_psw->aploAll) live.emplace(obj.get(), current++);
    for (int i = 0; i < int(m_rec.aobj.size()); ++i)
    {
        const auto& r = m_rec.aobj[i];
        if (r.depth || r.oid <= 0) continue;
        const bool proxy = r.ibMatrix && FCidDerivedFrom(r.cid, EDCID(6));
        LO* object = r.plo;
        LO* visible = nullptr;
        if (proxy)
        {
            const auto roots=m_rootsByMatrix.find(r.ibMatrix);
            if (roots!=m_rootsByMatrix.end() && !roots->second.empty())
                object=roots->second.front();
            else
            {
                // A streaming body is only a thumbnail source, never the editable LO.
                const auto bodies=m_previewsAt.find(object);
                if (bodies==m_previewsAt.end() || bodies->second.empty() ||
                    bodies->second.front()>=m_apalo.size()) continue;
                visible=m_apalo[bodies->second.front()];
            }
            if (PaletteMatrix(object)!=r.ibMatrix) continue;
        }
        if (!object || object->paloParent || !FHasMatrix(object)) continue;
        if (!visible) visible=object;
        const OBJTYPE type = TypeOfLo(visible);
        if (type == OT_Player || type == OT_Sky || type == OT_Ui || type == OT_NavMesh || type == OT_Job ||
            type == OT_Task || type == OT_Scene || FIsLoDerivedFrom(object, EDCID(0x31))) continue;
        // The first actor placement can occupy its original template row.
        // Keep its source available for subsequent drops.
        if (!proxy && (object->oidInstance > 0 || m_placementRecord.count(object)) && !IsNonPlayerActor(type)) continue;
        const auto meta = m_mpobj.find(object);
        if (!proxy && (meta == m_mpobj.end() || meta->second.imat < 0)) continue;
        const auto mat = proxy ? r.ibMatrix : m_rec.afield[meta->second.imat].ib;
        if (mat <= r.ibRecord || mat + 48 > r.ibBody + r.cb) continue;
        if (!seen.insert(mat).second) continue;
        GAMEAREA area = AreaOfLo(visible);
        if (IsNonPlayerActor(type) || type == OT_Spawner || object->Cid() == 0x3A) area = GA_Guards;
        if (type == OT_Light) area = GA_Lights;
        if (type == OT_Other && area == GA_None) continue; // unclassified helper transforms
        const std::string group = GroupNameOf(visible);
        std::string name = visible==object ? NameOfObject(object) : PlacementName(object);
        if (type == OT_Proxy && !group.empty()) name = PrettyGroupName(group);
        if (name.empty() || type == OT_Other)
            name = (group.empty() ? std::string(T(SzArea(area))) : PrettyGroupName(group)) + " / " + SzClass(object->Cid());
        std::string search = Lower(name + " " + group + " " + SzClass(visible->Cid()) + " " + SzArea(area) + " " +
                                   std::to_string(r.oid) + (area == GA_Guards ? " guard ai spawn bewaker" : ""));
        if (IsNonPlayerActor(type)) search += " npc character personage";
        PATHDATA path;
        const int points = FPathLive(object,path) ? int(path.apos.size()) : 0;
        if (points) search += " path route curve pad punten points";
        // A shared definition can also have real placements. Show a placed occurrence
        // of the same root when available, never an unrelated object with the same OID.
        if (!proxy && !points && glm::length(PosWorld(object)) <= 1.f)
            if (const auto groupRoots = m_mpgroupRoots.find(object->igrp); groupRoots != m_mpgroupRoots.end())
                for (LO* candidate : groupRoots->second)
                    if (candidate->oid == object->oid && candidate->Cid() == object->Cid() &&
                        candidate->oidInstance > 0 && FHasMatrix(candidate) && !FHidden(candidate) &&
                        glm::length(PosWorld(candidate)) > 1.f)
                    { object = candidate; break; }
        const auto location = live.find(object);
        if (location == live.end()) continue;
        if (!proxy && IsNonPlayerActor(type)) actorSources.emplace(object->igrp, object->oid);
        m_palette.push_back({i, r.oid, area, name, std::move(search), location->second, points, type});
    }
    // A placed instance belongs in the hierarchy. Do not list it again as
    // a new asset when its template is present, regardless of record order.
    std::erase_if(m_palette, [&](const PaletteItem& item) {
        if (item.oid <= baseOid || !IsNonPlayerActor(item.type)) return false;
        const auto& r = m_rec.aobj[item.record];
        if (!r.ibMatrix || !FCidDerivedFrom(r.cid, EDCID(6))) return false;
        const auto* actor = m_psw->aploAll[item.live].get();
        return actorSources.count({actor->igrp, actor->oid}) != 0;
    });
    std::sort(m_palette.begin(), m_palette.end(), [](const PaletteItem& a, const PaletteItem& b) {
        if (a.area != b.area) return (a.area == GA_Guards ? -1 : a.area == GA_None ? GA_Max : int(a.area))
                                         < (b.area == GA_Guards ? -1 : b.area == GA_None ? GA_Max : int(b.area));
        if (a.name != b.name) return a.name < b.name;
        return a.oid != b.oid ? a.oid < b.oid : a.record < b.record;
    });
    // Preserve numeric order and put the occurrence first on small tiles.
    for (auto& item:m_palette)
    {
        if (!m_rec.aobj[item.record].ibMatrix) continue;
        const auto occurrence=m_repeatKey.find(m_psw->aploAll[item.live].get());
        if (occurrence==m_repeatKey.end()) continue;
        const auto number=std::to_string(occurrence->second);
        item.name="#"+number+" "+item.name;
        item.search+=" "+std::to_string(item.oid)+"x"+number;
    }
}

// Never select by object name or a shared template ID. Resolve the exact loaded root
// (also for proxy placements) and reject any stale index after a reload.
LO* CEditor::ScenePaletteSource(const PaletteItem& item) const
{
    if (!m_psw || item.live < 0 || item.live >= int(m_psw->aploAll.size()) ||
        item.record < 0 || item.record >= int(m_rec.aobj.size())) return nullptr;
    const auto& record = m_rec.aobj[item.record];
    LO* root = m_psw->aploAll[item.live].get();
    if (!root || root->paloParent || record.oid != item.oid) return nullptr;
    if (record.ibMatrix && FCidDerivedFrom(record.cid, EDCID(6)))
        return PaletteMatrix(root)==record.ibMatrix ? root : nullptr;
    if (record.plo == root) return root;
    return record.plo && root->oidInstance > 0 && record.plo->igrp == root->igrp &&
        record.plo->oid == root->oid && record.plo->Cid() == root->Cid() ? root : nullptr;
}

bool CEditor::AimPlacement(float x, float y, glm::vec3& point)
{
    if (!FViewContains({x,y})) return false;
    const auto ray = RayDir(x,y);
    const auto origin = RayOrigin(x,y);
    if (!std::isfinite(glm::dot(ray,ray))) return false;
    glm::vec3 hit;
    if (!m_fPhysReady) FSnapDown(origin, hit);
    LSG line{};
    const auto end = origin + ray * (m_top.active ? m_cam.sFar : 60000.f);
    if (!PsoeHitTestLineObjects(m_top.active ? 1 : 0, origin, end, m_apsoeLevel, &line) ||
        !(line.t0 > 0.00001f && line.t0 <= 1.0f)) return false;
    point = origin + (end - origin) * line.t0;
    if (ImGui::GetIO().KeyShift) return true;
    const glm::vec3 snapped(SnapMove(point.x), SnapMove(point.y), point.z);
    if (FSnapDown(snapped, hit) && std::abs(hit.z - point.z) <= 100.0f &&
        (!m_top.active || hit.z < origin.z)) point = hit;
    return true;
}

int CEditor::PlaceFromScene(int record, glm::vec3 point)
{
    const auto it = std::find_if(m_palette.begin(), m_palette.end(), [&](const PaletteItem& p){return p.record == record;});
    if (it == m_palette.end() || !ScenePaletteSource(*it)) return 0;
    std::string error;
    // An actor's materials and behaviour belong to its shared group. An
    // inline copy in the level would resolve shader indices in another
    // group's table. Place an independent, non-streaming proxy instead.
    LO* source = m_rec.aobj[record].plo;
    if (source && !source->paloParent && !FCidDerivedFrom(m_rec.aobj[record].cid, EDCID(6)) &&
        IsNonPlayerActor(TypeOfLo(source)) &&
        source->igrp >= 0 && source->igrp < int(m_psw->awe.size()) &&
        source->igrp < int(m_index.groups.size()) && !m_index.groups[source->igrp].level)
    {
        const int group = source->igrp;
        const int actorOid = source->oid;
        const auto actorClass = source->Cid();
        const bool guard = TypeOfLo(source)==OT_Guard || TypeOfLo(source)==OT_Swarmer;
        const int level = LevelGroup();
        if (level < 0 || !m_psw->awe[group].cloLoaded) return 0;
        const int oid = OidNew();
        glm::mat4 placement(1.f);
        placement[3] = glm::vec4(point,1.f);
        float matrix[12];
        if (!FBytesFromMat(placement,matrix)) return 0;
        // Sly 3 LoadProxyFromBrx. No transform parent, overrides or extra
        // children. Its original group supplies the complete actor tree.
        std::vector<uint8_t> proxy;
        auto put = [&](const auto& value) {
            const auto* bytes = reinterpret_cast<const uint8_t*>(&value);
            proxy.insert(proxy.end(), bytes, bytes+sizeof(value));
        };
        put(uint8_t(0)); put(int16_t(EDCID(6))); put(int32_t(oid)); put(int16_t(-1)); put(int32_t(66));
        put(int32_t(m_psw->awe[group].x10)); put(int8_t(0)); put(int16_t(-1));
        put(matrix); put(uint32_t(0xff)); put(uint8_t(0)); put(int32_t(2)); put(int16_t(0));
        const auto label = (guard ? "Place guard " : "Place character ") + std::to_string(oid);
        if (m_proj.editing() || m_axisDrag>=0 || m_detailPreviewFrame>=0)
        { Status(T("Finish the current edit first.")); return 0; }
        LO* placed=nullptr;
        const auto verified=[&]() {
            for (const auto& actor:m_psw->aploAll)
                if (actor->oidInstance==oid && actor->igrp==group && !actor->paloParent &&
                    actor->oid==actorOid && actor->Cid()==actorClass)
                {
                    if (placed) return false;
                    placed=actor.get();
                }
            return placed!=nullptr;
        };
        m_proj.begin(label,true);
        try
        {
            if (!m_proj.appendRecord(m_index.groups[level].objectsPart,proxy,nullptr,error) ||
                !FBumpInstances(group,1))
            {
                m_proj.cancel();
                Status(error.empty() ? (EditorLanguage()=="nl" ? "Personage kon niet worden geplaatst." :
                    "Could not place character.") : error);
                return 0;
            }
            if (!Reload(0,true,verified)) return 0;
        }
        catch (...) { if (m_proj.editing()) m_proj.cancel(); throw; }
        SelectOnly(placed);
        m_fOutScroll=true;
        Status(guard ? (EditorLanguage()=="nl" ? "Bewaker geplaatst." : "Guard placed.") :
                       (EditorLanguage()=="nl" ? "Personage geplaatst." : "Character placed."));
        m_gizmo=0;
        m_tool=1;
        if (m_fScripted) std::printf("editor: placed %s %d group=%d proxy=%d\n",
            guard ? "guard" : "character", actorOid, group, oid);
        return oid;
    }
    const int oid = CopyRecord(record, m_igrpCreate, &point, true, error);
    if (!oid) { Status(error); return 0; }
    m_gizmo = 0;
    m_tool = 1;
    return oid;
}

static const char* InventoryText(const char* en, const char* nl)
{
    return EditorLanguage() == "nl" ? nl : T(en);
}

enum { InvTextures=GA_Max, InvMaterials, InvPrefabs, InvBuildings, InvAudio, InvAnimations, InvCount };

static const char* InventoryCategory(int area)
{
    if (area < 0) return InventoryText("All assets","Alle assets");
    if (area == InvTextures) return InventoryText("Textures","Texturen");
    if (area == InvMaterials) return InventoryText("Materials","Materialen");
    if (area == InvPrefabs) return InventoryText("Prefabs","Prefabgroepen");
    if (area == InvBuildings) return InventoryText("Buildings","Gebouwen");
    if (area == InvAudio) return "Audio";
    if (area == InvAnimations) return InventoryText("Animations","Animaties");
    if (area == GA_None) return "Props";
    if (area == GA_Guards) return InventoryText("Characters","Personages");
    if (area == GA_Traversal) return InventoryText("Paths & climbing","Paden en klimmen");
    if (area == GA_Warps) return "Checkpoints";
    if (area == GA_Triggers) return "Triggers";
    if (area == GA_Lights) return InventoryText("Lights","Lichten");
    if (area == GA_Rides) return InventoryText("Vehicles","Voertuigen");
    if (area == GA_Pickups) return InventoryText("Collectibles","Verzamelobjecten");
    return T(SzArea(GAMEAREA(area)));
}

// Shared with the scene marker layer. The same glyph denotes the same object in either view.
void InventoryIcon(ImDrawList*, ImVec2, float, ImU32, int);
static void InventoryBadge(ImVec2 pos, float size, int area, OBJTYPE type = OT_Other)
{
    int icon = 22;
    ImU32 color = IM_COL32(191,169,255,255);
    if (type == OT_Sound || area == InvAudio) { icon = 24; color = IM_COL32(251,156,214,255); }
    else if (type == OT_Water) { icon = 7; color = IM_COL32(122,198,255,255); }
    else switch (area)
    {
        case -1: icon = 13; break;
        case InvPrefabs: icon = 22; color = IM_COL32(255,201,97,255); break;
        case InvMaterials: icon = 10; color = IM_COL32(210,205,255,255); break;
        case InvTextures: icon = 8; color = IM_COL32(183,206,254,255); break;
        case GA_Traversal: icon = 26; color = IM_COL32(94,205,255,255); break;
        case GA_Guards: icon = 5; color = IM_COL32(255,172,90,255); break;
        case GA_Triggers: case GA_Lasers: icon = 23; color = IM_COL32(255,130,148,255); break;
        case GA_Cameras: icon = 25; color = IM_COL32(186,210,255,255); break;
        case GA_Lights: icon = 6; color = IM_COL32(255,220,102,255); break;
        case GA_Warps: case GA_Gang: icon = 9; color = IM_COL32(90,224,193,255); break;
        case GA_Buttons: case GA_Hacking: icon = 17; color = IM_COL32(105,220,150,255); break;
        case GA_Missions: icon = 16; break;
        default: break;
    }
    InventoryIcon(ImGui::GetWindowDrawList(),pos,size/20.f,color,icon);
}

static std::string InventoryFit(const std::string& label, float width)
{
    if (ImGui::CalcTextSize(label.c_str()).x <= width) return label;
    const float limit = width - ImGui::CalcTextSize("…").x;
    std::size_t n = 0;
    while (n < label.size())
    {
        std::size_t end = n+1;
        while (end < label.size() && (static_cast<unsigned char>(label[end]) & 0xC0) == 0x80) ++end;
        if (ImGui::CalcTextSize(label.data(),label.data()+end).x > limit) break;
        n = end;
    }
    return label.substr(0,n) + "…";
}

static void InventoryFolder(ImDrawList* dl, ImVec2 p, bool gold)
{
    const auto c = gold ? IM_COL32(255,201,101,255) : IM_COL32(177,192,226,255);
    dl->AddRectFilled({p.x,p.y+3},{p.x+7,p.y+9},c,1.5f);
    dl->AddRectFilled({p.x,p.y+5},{p.x+15,p.y+15},c,1.5f);
    dl->AddLine({p.x+2,p.y+7},{p.x+15,p.y+7},IM_COL32(30,39,66,255),1.5f);
    dl->AddQuadFilled({p.x+3,p.y+8},{p.x+17,p.y+8},{p.x+15,p.y+15},{p.x,p.y+15},c);
}

// Each category has its own silhouette in the same 18 px box. The remaining
// gameplay categories use the exact icons shown on their viewport markers.
static void InventoryCategoryIcon(ImDrawList* dl, ImVec2 at, int area, bool selected)
{
    const auto p=[&](float x,float y){return ImVec2(at.x+x,at.y+y);};
    const auto gold=IM_COL32(255,209,121,255);
    const ImU32 ink=selected ? gold : IM_COL32(191,205,238,255);
    auto line=[&](float x,float y,float a,float b){dl->AddLine(p(x,y),p(a,b),ink,1.45f);};
    auto rect=[&](float x,float y,float a,float b){dl->AddRect(p(x,y),p(a,b),ink,1.5f,0,1.4f);};
    auto ring=[&](float x,float y,float r){dl->AddCircle(p(x,y),r,ink,18,1.4f);};
    switch (area)
    {
        case -1:
            for (float x : {2.f,10.f}) for (float y : {2.f,10.f})
                dl->AddRectFilled(p(x,y),p(x+6,y+6),ink,1.5f);
            break;
        case GA_Guards: case GA_TwoPlayer:
            ring(7,5,3);
            dl->PathArcTo(p(7,15),5.5f,3.14159f,6.28318f,12);
            dl->PathStroke(ink,0,1.5f);
            line(1.5f,15,12.5f,15);
            dl->PathArcTo(p(12,5.5f),2.6f,-1.3f,1.3f,10);
            dl->PathStroke(ink,0,1.5f);
            dl->PathArcTo(p(12.5f,14),4,-1.4f,0,7);
            dl->PathStroke(ink,0,1.5f);
            break;
        case InvBuildings:
            rect(3,2,11,16); line(11,7,16,7); line(16,7,16,16); line(2,16,17,16);
            for (float y : {5.f,8.f,11.f}) for (float x : {5.f,8.f}) line(x,y,x+1,y);
            line(13,10,14,10); line(13,13,14,13); break;
        case InvTextures:
            rect(1.5f,2.5f,16.5f,15.5f); dl->AddCircleFilled(p(6,7),1.6f,ink);
            line(2,13,6,10); line(6,10,8,12); line(8,12,12,8); line(12,8,16,12); break;
        case InvMaterials:
            ring(9,9,7);
            dl->PathArcTo(p(9,9),4.4f,3.35f,4.55f,9); dl->PathStroke(ink,0,1.8f);
            dl->PathArcTo(p(9,9),4.4f,.12f,1.45f,9); dl->PathStroke(ink,0,2.6f); break;
        case InvAnimations:
            rect(1.5f,3,16.5f,15);
            dl->AddTriangleFilled(p(7,5.5f),p(7,12.5f),p(12,9),ink);
            for (float y : {5.f,8.f,11.f}) {line(4,y,4,y+1.5f);line(14,y,14,y+1.5f);}
            break;
        case GA_Rides:
            rect(2,8,16,14); line(3,8,5,4); line(5,4,13,4); line(13,4,15,8);
            line(4,14,4,16); line(14,14,14,16); line(4,11,6,11); line(12,11,14,11); break;
        case GA_Pickups:
            line(1,7,5,3); line(5,3,13,3); line(13,3,17,7); line(1,7,17,7);
            line(1,7,9,16); line(17,7,9,16); line(6,7,9,16); line(12,7,9,16);
            line(6,7,9,3); line(12,7,9,3); break;
        case InvPrefabs:
            rect(6,1,12,7); rect(1,11,7,17); rect(11,11,17,17);
            line(9,7,9,9); line(4,9,14,9); line(4,9,4,11); line(14,9,14,11); break;
        case GA_Lasers:
            rect(1,5,4,13); rect(14,5,17,13); line(4,9,14,9);
            line(8,5,9,7); line(9,11,10,13); break;
        case GA_Gang: case GA_Hacking:
            ring(4,9,2.5f); ring(14,4,2.5f); ring(14,14,2.5f); line(6,8,12,5); line(6,10,12,13); break;
        case GA_None: InventoryIcon(dl,at,.9f,ink,22); break;
        default: InventoryBadge(at,18,area); break;
    }
}

#include "editor_inventory_browser.inc"

void CEditor::DrawScenePalette()
{
    if (m_palette.empty()) BuildScenePalette();
    if (m_paletteImages.empty()) IndexPalettePreviews();
    if (!m_fPrefabsListed) ListPrefabs();
    if (m_igrpCreate < 0) m_igrpCreate = LevelGroup();
    const auto text = InventoryText;
    const auto gold = IM_COL32(255,203,104,255), light = IM_COL32(229,234,250,255);
    const auto muted = IM_COL32(159,174,208,255), edge = IM_COL32(49,62,92,255);
    const auto accent = IM_COL32(27,52,111,255);
    const float font=ImGui::GetTextLineHeight();
    const float row=std::max(28.f, ImGui::GetFrameHeight());
    if (m_paletteAdvanced)
    {
        if (ImGui::SmallButton(T("Back to inventory"))) m_paletteAdvanced = false;
        DrawBuildPalette(); DrawCreate(); return;
    }
    m_paletteControls.clear();
    m_paletteWanted.clear();
    m_paletteTestRow = {};
    m_paletteShown=0;
    m_paletteHasImage=false;
    const auto capture = [&](const char* key) {
        if (!m_fScripted || !ImGui::IsItemVisible()) return;
        const auto min = ImGui::GetItemRectMin(), max = ImGui::GetItemRectMax();
        m_paletteControls[key] = {(min.x+max.x)*.5f,(min.y+max.y)*.5f};
    };
    const auto tip = [](const char* title) {
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("%s",title);
    };
    const int active=m_index.entry.record;
    auto& library=Inventory();
    library.scope=m_inventoryScope;
    const auto selectedLevel=[&]() { return library.scope<0 || library.scope==active; };
    const auto currentLevel=inventory::WorldSearch(m_index.entry.code,m_index.entry.name);
    auto words=inventory::Terms(m_filterCreate);
    std::array<std::string,InvCount> labels;
    for (int i=0;i<InvCount;++i) labels[i]=inventory::Words(InventoryCategory(i));
    library.Filter(active,Lower(m_filterCreate),m_paletteArea,m_paletteSource);
    const int objects=int(m_palette.size()), surfaces=int(m_paletteSurfaces.size());
    const int firstPrefab=objects+surfaces, records=int(m_rec.aobj.size());
    const int firstRemote=firstPrefab+int(m_aprefab.size());
    const auto category = [&](int key)->int {
        if (key>=firstRemote)
        {
            const auto [level,item]=library.visible[key-firstRemote];
            return library.index.levels[level].items[item].area;
        }
        if (key>=firstPrefab) return InvPrefabs;
        if (key>=objects) return m_paletteSurfaces[key-objects].material ? InvMaterials : InvTextures;
        return InventoryArea(m_palette[key]);
    };
    const auto custom = [&](int key) {
        return (key>=firstPrefab && key<firstRemote) || (key<objects && m_palette[key].oid>m_paletteMaxOid);
    };
    const auto visible = [&](int key) {return !m_paletteSource || m_paletteSource==(custom(key)?2:1);};
    const auto matches=[&](int key) {
        if (words.empty()) return true;
        const auto& search=key<objects?m_palette[key].search:key<firstPrefab?
            m_paletteSurfaces[key-objects].search:m_aprefab[key-firstPrefab].name;
        return inventory::Contains(words,inventory::Words(search),currentLevel,labels[category(key)]);
    };
    auto counts=library.categoryCounts;
    int count=0,currentMatches=0;
    for (int i=0;i<firstRemote;++i) if (visible(i) && matches(i))
    {
        const int area=category(i);
        if (m_paletteArea<0 || m_paletteArea==area) ++currentMatches;
        if (selectedLevel()) ++counts[area];
    }
    for (const int n:counts) count+=n;
    bool changed=false;
    const auto size = ImGui::GetContentRegionAvail();
    const bool sidebar=size.x>=556;
    const float side=std::clamp(std::floor(size.x*.207f),156.f,212.f);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,{7,6});
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding,5);
    const auto categories = [&]() {
        const int order[]={-1,GA_Guards,InvBuildings,GA_None,GA_Traversal,InvTextures,InvMaterials,
            InvPrefabs,GA_Rides,GA_Lights,GA_Triggers,GA_Warps,GA_Pickups,GA_Cameras,InvAudio,InvAnimations,
            GA_Lasers,GA_Missions,GA_Hacking,GA_TwoPlayer,GA_Buttons,GA_Gang};
        const auto show=[&](int area) {return area<0 || counts[area] || area==m_paletteArea;};
        int lines=0;
        for (int area : order) if (show(area)) ++lines;
        const float listHeight=ImGui::GetContentRegionAvail().y;
        const float minRow=std::max(21.f,font+6);
        const int shown=std::clamp(int((listHeight-4)/minRow),1,lines);
        const float line=std::clamp((listHeight-4)/shown,minRow,font+13);
        int ordinal=0;
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,{0,1});
        ImGui::PushStyleColor(ImGuiCol_HeaderHovered,IM_COL32(0,0,0,0));
        ImGui::PushStyleColor(ImGuiCol_HeaderActive,IM_COL32(0,0,0,0));
        for (int area : order)
        {
            if (!show(area)) continue;
            const float h=std::floor((ordinal+1)*line)-std::floor(ordinal*line)-1;
            ++ordinal;
            const auto at=ImGui::GetCursorScreenPos();
            const auto width=ImGui::GetContentRegionAvail().x;
            const auto label=InventoryCategory(area);
            ImGui::PushID(area);
            if (ImGui::Selectable("##category",false,0,{width,h})) {m_paletteArea=area;changed=true;}
            if (area==InvTextures) capture("textures");
            if (area==InvMaterials) capture("materials");
            if (area==GA_Traversal) capture("paths");
            if (area==GA_Guards) capture("characters");
            if (area==InvBuildings) capture("buildings");
            if (area==GA_None) capture("props");
            if (area==InvPrefabs) capture("prefabs");
            if (area==-1) capture("allassets");
            const bool active=area==m_paletteArea, hover=ImGui::IsItemHovered();
            auto* dl=ImGui::GetWindowDrawList();
            if (active || hover)
                dl->AddRectFilled(at,{at.x+width,at.y+h},active ? accent : IM_COL32(31,43,72,255),4);
            if (active) dl->AddRectFilled({at.x+1,at.y+3},{at.x+3,at.y+h-3},gold,1.5f);
            const float iconX=width<170 ? 7.f : 10.f;
            const float textX=at.x+iconX+24;
            const float y=at.y+std::floor((h-font)*.5f);
            InventoryCategoryIcon(dl,{at.x+iconX,at.y+std::floor((h-18)*.5f)},area,active);
            const std::string number=std::to_string(area<0 ? count : counts[area]);
            const float right=at.x+width-(width<170 ? 7.f : 10.f);
            const float numberX=right-ImGui::CalcTextSize(number.c_str()).x;
            const float titleWidth=numberX-textX-9;
            const char* shortLabel=label;
            if (ImGui::CalcTextSize(label).x>titleWidth)
            {
                if (area==GA_Traversal) shortLabel=text("Paths","Paden");
                else if (area==GA_Pickups) shortLabel="Pickups";
                else if (area==InvPrefabs) shortLabel="Prefabs";
            }
            const auto title=InventoryFit(shortLabel,titleWidth);
            dl->AddText({textX,y},active ? IM_COL32_WHITE : light,title.c_str());
            dl->AddText({numberX,y},active ? gold : hover ? light : muted,number.c_str());
            if (!active && area==GA_Warps) tip(text("Checkpoints and exits","Checkpoints en uitgangen"));
            else if (!active && title!=label) tip(label);
            ImGui::PopID();
            if (area==-1)
            {
                const auto p=ImGui::GetCursorScreenPos();
                dl->AddLine({p.x+5,p.y+1},{p.x+width-5,p.y+1},edge);
                ImGui::Dummy({1,3});
            }
        }
        ImGui::PopStyleColor(2);
        ImGui::PopStyleVar();
    };
    if (sidebar)
    {
        auto* dl=ImGui::GetWindowDrawList();
        const auto top=ImGui::GetCursorScreenPos();
        dl->AddLine({top.x+side+3,top.y-7},{top.x+side+3,top.y+size.y+7},edge);
        ImGui::BeginChild("##inventoryTree",{side,0},false,ImGuiWindowFlags_NoScrollbar);
        InventoryFolder(dl,{top.x+3,top.y+(row-18)*.5f},true);
        const char* heading = side>=199 ? text("Inventory (Assets)","Inventaris (Assets)") : text("Inventory","Inventaris");
        dl->AddText({top.x+28,top.y+(row-font)*.5f},light,InventoryFit(heading,side-63).c_str());
        dl->AddLine({top.x,top.y+row+1},{top.x+side+2,top.y+row+1},edge);
        ImGui::SetCursorPosX(side-29);
        if (ImGui::InvisibleButton("##close",{26,row})) {m_fDockOpen=false; m_paletteDrag=-1;}
        capture("close");
        const auto close=ImGui::IsItemHovered()?gold:muted;
        dl->AddLine({top.x+side-21,top.y+row*.5f-5},{top.x+side-11,top.y+row*.5f+5},close,1.6f);
        dl->AddLine({top.x+side-21,top.y+row*.5f+5},{top.x+side-11,top.y+row*.5f-5},close,1.6f);
        tip(text("Close inventory (N)","Inventaris sluiten (N)"));
        ImGui::BeginChild("##folders");
        categories();
        ImGui::EndChild();
        ImGui::EndChild();
        ImGui::SameLine();
    }
    ImGui::BeginChild("##inventoryBrowser",{0,0},false,ImGuiWindowFlags_NoScrollbar);
    const float available=ImGui::GetContentRegionAvail().x;
    const float scopeWidth=available<375?row:available<590?108.f:147.f;
    const float rest=available-scopeWidth-7;
    const bool wide=rest>=735;
    const bool compact=rest<(sidebar?459.f:491.f);
    const bool tiny=rest<385;
    const float tileButton=wide?36.f:row;
    // Size preference belongs to this editor session and works in compact mode too.
    auto* layout=ImGui::GetStateStorage();
    const auto zoomId=ImGui::GetID("##assetZoom");
    int zoom=layout->GetInt(zoomId,1);
    auto setZoom=[&](int size) {
        zoom=std::clamp(size,0,2);
        layout->SetInt(zoomId,zoom);
        m_paletteList=false;
        changed=true;
    };
    const char* sizes[]={text("Small","Klein"),text("Medium","Normaal"),text("Large","Groot")};
    const bool zoomBar=rest>=846;
    const bool zoomIcon=!zoomBar && !tiny;
    const auto button = [&](const char* key,const char* label,float width,bool active,int icon=0) {
        const auto a=ImGui::GetCursorScreenPos();
        auto* dl=ImGui::GetWindowDrawList();
        const bool pressed=ImGui::InvisibleButton(key,{width,row});
        capture(key);
        const bool hover=ImGui::IsItemHovered();
        const ImVec2 b(a.x+width,a.y+row);
        dl->AddRectFilled(a,b,active ? IM_COL32(53,45,33,255) : hover?accent:IM_COL32(23,30,51,255),5);
        dl->AddRect(a,b,active ? gold : hover?muted:edge,5);
        const auto ink=active?gold:light;
        const float tw=ImGui::CalcTextSize(label).x;
        const float x=a.x+(width-tw-(icon&&tw>0?23:0))*.5f;
        const float cx=a.x+width*.5f, cy=a.y+row*.5f;
        if (icon==-1)
            for (float i : {-8.f,1.f}) for (float j : {-8.f,1.f})
                dl->AddRect({cx+i,cy+j},{cx+i+6,cy+j+6},ink,1,0,1.6f);
        else if (icon==-2)
            for (float y : {cy-6,cy,cy+6}) {
                dl->AddCircleFilled({cx-7,y},1.3f,ink);
                dl->AddLine({cx-3,y},{cx+8,y},ink,1.5f);
            }
        else if (icon==-3)
        {
            dl->AddCircle({cx-2,cy-2},6,ink,20,1.5f);
            dl->AddLine({cx+2,cy+2},{cx+8,cy+8},ink,1.8f);
            dl->AddLine({cx-5,cy-2},{cx+1,cy-2},ink,1.4f);
            dl->AddLine({cx-2,cy-5},{cx-2,cy+1},ink,1.4f);
        }
        else if (icon) InventoryIcon(dl,{tw>0?x:cx-9,cy-9},.9f,ink,icon);
        if (tw>0) dl->AddText({x+(icon?23:0),cy-font*.5f},ink,label);
        return pressed;
    };
    if (!sidebar)
    {
        if (button("folders","",row,m_paletteArea!=-1,13)) ImGui::OpenPopup("##assetKinds");
        tip(InventoryCategory(m_paletteArea));
        if (ImGui::BeginPopup("##assetKinds"))
        {
            ImGui::BeginChild("##popupTree",{210,220}); categories(); ImGui::EndChild();
            if (changed) ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
        ImGui::SameLine();
    }
    const char* filters[]={text("All","Alles"),wide ? text("Original (Sly 3)","Origineel (Sly 3)") : text("Original","Origineel"),
        wide ? "Custom (Mod)" : "Custom"};
    float widths[3]{}, filtersWidth=0;
    for (int i=0;i<3;++i)
    {
        widths[i]=ImGui::CalcTextSize(filters[i]).x+(wide?(i?44:32):16);
        filtersWidth+=widths[i]+7;
    }
    const auto begin=ImGui::GetCursorScreenPos();
    const float right=scopeWidth+7+(compact?row+7:filtersWidth)+(tiny?1:3)*(tileButton+7)+(zoomBar?110.f:zoomIcon?tileButton+7:0.f);
    const float searchWidth=std::max(62.f,std::min(wide?318.f:245.f,ImGui::GetContentRegionAvail().x-right));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,{8,(row-font)*.5f});
    ImGui::SetNextItemWidth(searchWidth);
    const auto hint=searchWidth>137?text("Search assets…","Zoek assets…"):text("Search…","Zoek…");
    if (ImGui::InputTextWithHint("##findAsset",hint,m_filterCreate,sizeof(m_filterCreate))) changed=true;
    if (m_fScripted) m_paletteTestFind={begin.x+10,begin.y+row*.5f};
    if (!m_filterCreate[0] && !ImGui::IsItemActive() && searchWidth>145)
        InventoryIcon(ImGui::GetWindowDrawList(),{begin.x+searchWidth-23,begin.y+(row-16)*.5f},.8f,muted,21);
    ImGui::PopStyleVar();
    const char* allLevels=text("All levels","Alle levels");
    const char* thisLevel=text("Current level","Huidig level");
    const auto* chosen=m_inst.world(library.scope);
    std::string scope=library.scope==active?thisLevel:chosen?chosen->code:allLevels;
    const bool busy=library.scanning.valid() || library.graphics.valid() || library.requested>=0;
    if (busy) scope+=" …";
    ImGui::SameLine();
    const auto scopeLabel=scopeWidth==row ? std::string() : InventoryFit(scope,scopeWidth-32);
    if (button("levels",scopeLabel.c_str(),scopeWidth,library.scope!=inventory::All,scopeWidth==row?13:0))
        ImGui::OpenPopup("##inventoryLevels");
    if (scopeWidth>row)
    {
        const auto p=ImGui::GetItemRectMax();
        ImGui::GetWindowDrawList()->AddTriangleFilled({p.x-15,p.y-row*.5f-2},{p.x-7,p.y-row*.5f-2},
            {p.x-11,p.y-row*.5f+3},muted);
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
    {
        ImGui::BeginTooltip();
        ImGui::TextUnformatted(text("Filter by source level","Filter op bronlevel"));
        if (busy) ImGui::TextDisabled("%s",text("Reading level inventory…","Inventaris van levels wordt gelezen…"));
        if (library.graphics.valid() && library.indexing>=0)
            ImGui::Text("%s · %s",text("Texture index","Textuurindex"),
                library.index.levels[library.indexing].code.c_str());
        if (library.requested>=0)
            ImGui::Text("%s · %d",text("Loading previews","Voorbeelden laden"),library.requested);
        ImGui::EndTooltip();
    }
    if (ImGui::BeginPopup("##inventoryLevels"))
    {
        auto choose=[&](int id,const std::string& label,int matches,const char* control) {
            ImGui::PushID(id);
            if (ImGui::Selectable((label+"   ("+std::to_string(matches)+")").c_str(),library.scope==id))
            {
                m_inventoryScope=library.scope=id;
                m_paletteSelection=-1;
                changed=true;
            }
            capture(control);
            ImGui::PopID();
        };
        int allMatches=currentMatches;
        for (const auto& pair:library.counts) allMatches+=pair.second;
        choose(inventory::All,allLevels,allMatches,"alllevels");
        choose(active,std::string(thisLevel)+" · "+m_index.entry.code,currentMatches,"currentlevel");
        ImGui::Separator();
        if (library.scanning.valid())
            ImGui::TextDisabled("%s",text("Reading level indexes…","Levelindexen lezen…"));
        else if (library.scanFailed)
        {
            ImGui::TextDisabled("%s",text("Some indexes are unavailable.","Sommige indexen ontbreken."));
            if (ImGui::MenuItem(text("Retry indexing","Opnieuw indexeren"),nullptr,false,!library.opened))
                library.restart=true;
        }
        else
        {
            const float h=std::min(ImGui::GetIO().DisplaySize.y*.38f,row*10);
            const float w=std::min(330.f,ImGui::GetIO().DisplaySize.x*.72f);
            ImGui::BeginChild("##levelRows",{w,h});
            for (const auto& level:library.index.levels)
            {
                const auto chapter=inventory::BrowseOnly(level.record,level.code) ?
                    std::string(text("Read only","Alleen lezen")) : inventory::Episode(level.code,EditorLanguage()=="nl");
                const auto full=std::to_string(level.record)+" · "+(chapter.empty()?"":chapter+" · ")+level.code+
                    (level.name!=level.code && !level.name.empty() ? " · "+level.name : "");
                const auto label=InventoryFit(full,w-113);
                choose(level.record,label,library.counts[level.record],("level"+std::to_string(level.record)).c_str());
                if (full!=label) tip(full.c_str());
            }
            ImGui::EndChild();
            if (changed) ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    const auto source = [&](int i) {
        m_paletteSource=i;
        changed=true;
    };
    ImGui::SameLine();
    if (compact)
    {
        if (button("filter","",row,m_paletteSource!=0,17)) ImGui::OpenPopup("##sources");
        tip(filters[m_paletteSource]);
        if (ImGui::BeginPopup("##sources"))
        {
            for (int i=0;i<3;++i) if (ImGui::Selectable(filters[i],i==m_paletteSource)) source(i);
            ImGui::EndPopup();
        }
    }
    else for (int i=0;i<3;++i)
    {
        if (i) ImGui::SameLine();
        if (button(i==0?"all":i==1?"original":"custom",filters[i],widths[i],m_paletteSource==i,wide?(i==1?10:i==2?22:0):0)) source(i);
    }
    const float displayX=available-(tiny?tileButton:tileButton*3+14);
    const auto zoomChoices=[&]() {
        for (int i=0;i<3;++i)
        {
            if (ImGui::Selectable(sizes[i],i==zoom && !m_paletteList)) setZoom(i);
            capture(i==0?"small":i==1?"medium":"large");
        }
    };
    if (zoomBar)
    {
        ImGui::SameLine(displayX-109.f);
        ImGui::SetNextItemWidth(102);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,{5,(row-font)*.5f});
        if (ImGui::BeginCombo("##thumbScale",m_paletteList?text("Tiles","Tegels"):sizes[zoom]))
        {
            zoomChoices();
            ImGui::EndCombo();
        }
        else capture("zoom");
        ImGui::PopStyleVar();
        tip(text("Thumbnail size","Grootte van de miniaturen"));
    }
    else if (zoomIcon)
    {
        ImGui::SameLine(displayX-tileButton-7);
        if (button("zoom","",tileButton,false,-3)) ImGui::OpenPopup("##tileSizes");
        tip(text("Thumbnail size","Tegelgrootte"));
        if (ImGui::BeginPopup("##tileSizes"))
        {
            ImGui::TextDisabled("%s",text("Thumbnail size","Tegelgrootte"));
            ImGui::Separator();
            zoomChoices();
            ImGui::EndPopup();
        }
    }
    ImGui::SameLine(std::max(1.f,displayX));
    if (!tiny)
    {
        if (button("grid","",tileButton,!m_paletteList,-1)) {m_paletteList=false; changed=true;}
        tip(text("Grid view","Rasterweergave"));
        ImGui::SameLine();
        if (button("list","",tileButton,m_paletteList,-2)) {m_paletteList=true; changed=true;}
        tip(text("List view","Lijstweergave"));
        ImGui::SameLine();
    }
    if (button("tools","?",tileButton,false)) ImGui::OpenPopup("##inventoryHelp");
    tip(text("Controls and tools","Bediening en gereedschap"));
    if (ImGui::BeginPopup("##inventoryHelp"))
    {
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX()+248);
        ImGui::TextUnformatted(text("Click an item to find it in the level. Drag onto a surface to place a copy.",
            "Klik om het object in het level te vinden. Sleep naar de grond om een kopie te plaatsen."));
        ImGui::TextUnformatted(text("Shift skips grid snapping. Green means a valid drop. Red means no surface. Esc cancels.",
            "Shift negeert het raster. Groen is plaatsbaar. Rood betekent geen ondergrond. Esc annuleert."));
        ImGui::TextUnformatted(text("Search by name, ID, collection or level code. Select another level to load previews. Right-click for source actions.",
            "Zoek op naam, nummer, verzameling of levelcode. Kies een bronlevel voor voorbeelden. Rechtsklik voor acties."));
        ImGui::TextUnformatted(text("Materials show the first texture pass. For solid colours the model may be shown with a colour sample.",
            "Materialen tonen de eerste textuurlaag. Bij een effen kleur kan het model met een kleurstaal verschijnen."));
        ImGui::PopTextWrapPos();
        ImGui::Separator();
        if (!zoomBar && !zoomIcon)
        {
            ImGui::TextDisabled("%s",text("Thumbnail size","Tegelgrootte"));
            zoomChoices();
        }
        if (tiny && ImGui::MenuItem(text("List view","Lijstweergave"),nullptr,m_paletteList)) {m_paletteList=!m_paletteList; changed=true;}
        if (ImGui::MenuItem(T("Presets and advanced tools"))) m_paletteAdvanced=true;
        if (ImGui::MenuItem(text("Close inventory","Inventaris sluiten"),"N")) {m_fDockOpen=false;m_paletteDrag=-1;}
        ImGui::EndPopup();
    }
    std::vector<int> items, others, repeated;
    const auto query=Lower(m_filterCreate);
    words=inventory::Terms(query);
    library.Filter(active,query,m_paletteArea,m_paletteSource);
    std::set<std::string> distinct;
    if (selectedLevel()) for (int row=0;row<objects+int(m_aprefab.size());++row)
    {
        const int key=row<objects ? row : row+surfaces;
        if (!visible(key) || (m_paletteArea>=0 && category(key)!=m_paletteArea)) continue;
        if (!matches(key)) continue;
        if (key<objects)
        {
            if (m_paletteImages[key].entries.empty()) others.push_back(key);
            else if (!distinct.insert(m_palette[key].name).second) repeated.push_back(key);
            else items.push_back(key);
        }
        else if (key>=firstPrefab) items.push_back(key);
    }
    if (m_paletteArea<0 && query.empty())
    {
        const auto rank=[&](int key) {
            const int area=category(key);
            if (area==GA_Guards) return 0;
            if (area==InvBuildings) return 1;
            if (area==GA_Pickups) return 2;
            if (area==GA_None && (m_palette[key].type==OT_Breakable || m_palette[key].type==OT_Proxy)) return 3;
            return 4;
        };
        std::stable_sort(items.begin(),items.end(),[&](int a,int b){return rank(a)<rank(b);});
    }
    items.insert(items.end(),others.begin(),others.end());
    items.insert(items.end(),repeated.begin(),repeated.end());
    if (selectedLevel() && m_paletteSource!=2)
        for (int i=0;i<surfaces;++i)
        {
            const auto& s=m_paletteSurfaces[i];
            const auto area=s.material ? InvMaterials : InvTextures;
            if (m_paletteArea>=0 && m_paletteArea!=area) continue;
            if (matches(objects+i)) items.push_back(objects+i);
        }
    const int currentItems=int(items.size());
    // Virtual rows avoid copying and sorting every foreign asset each frame.
    m_paletteMatches=currentItems+int(library.visible.size());
    inventory::Level* failure=nullptr;
    if (library.scope>=0 && library.scope!=active && m_paletteSource!=2)
        for (int i=0;i<int(library.index.levels.size());++i)
        {
            auto& level=library.index.levels[i];
            if (level.record!=library.scope) continue;
            if (level.failed) failure=&level;
            else if (!level.exact) library.Queue(i,-1,true);
            break;
        }
    const auto retry=[&](inventory::Level& level) {
        library.focus=-1;
        library.wanted.clear();
        if (inventory::BrowseOnly(level.record,level.code) || !inventory::ValidHash(level.fnv64)) library.restart=true;
        else if (!library.Submit(level,m_inst.region,{},true))
            Status(text("Could not request the source preview.","Het bronvoorbeeld kon niet worden aangevraagd."));
    };
    if (changed) ImGui::SetNextWindowScroll({-1,0});
    ImGui::BeginChild("##sceneInventory");
    if (failure)
    {
        ImGui::BeginDisabled(library.opened);
        if (ImGui::Button(text("Retry","Opnieuw proberen"))) retry(*failure);
        capture("retry");
        ImGui::EndDisabled();
        if (ImGui::GetContentRegionAvail().x>360.f) ImGui::SameLine();
        ImGui::TextWrapped("%s",text("Source unavailable. Your current level is unchanged.",
                                     "Bron niet beschikbaar. Het huidige level blijft behouden."));
    }
    if (m_paletteMatches==0 && !failure)
    {
        ImGui::TextWrapped("%s",busy ? text("Reading the level inventory…","De inventaris wordt gelezen…") :
            m_paletteSource==2 && !selectedLevel() ?
            text("Custom assets are in the current level. Choose Current level or All levels.",
                 "Eigen assets staan in het huidige level. Kies Huidig level of Alle levels.") :
            m_paletteSource==2 && !counts[InvPrefabs] && query.empty() ?
            text("No custom assets here yet. Save a selection as a prefab or drag an original into your level.",
                 "Nog geen eigen assets. Bewaar een selectie als prefab of sleep een origineel naar je level.") :
            text("No matches. Change the search, category or level.","Geen resultaat. Wijzig de zoekterm, categorie of het level."));
        if (ImGui::Button(text("Show all","Alles tonen"))) {m_filterCreate[0]=0;m_paletteSource=0;m_paletteArea=-1;m_inventoryScope=inventory::All;}
    }
    const auto avail=ImGui::GetContentRegionAvail();
    // Keep an exact number of rows inside the dock. A little extra space
    // around each silhouette helps distinguish adjacent assets at a glance.
    const float hGap=zoom==0?6:9, vGap=6;
    const float desired=zoom==0?97.f:zoom==2?181.f:avail.x>=860?129.f:116.f;
    const int columns=m_paletteList?1:std::max(1,int((avail.x+hGap)/desired));
    const float width=std::max(1.f,std::floor((avail.x+hGap)/columns)-hGap);
    const int pageRows=std::max(1,int(std::round((avail.y+vGap)/(m_paletteList?font*2+22:desired+7.f))));
    // Fit full rows even when the dock is just taller than a single tile.
    // Cap the image, never the row: otherwise a strip of the next row leaks in.
    const float height=std::max(std::floor((avail.y+vGap)/pageRows)-vGap,m_paletteList?font*2+13:78.f);
    const float caption=font+(height>=122?12.f:8.f);
    if (selectedLevel() && m_paletteArea<0 && m_paletteSource!=2 && query.empty() && !m_paletteList && columns*pageRows>=10)
    {
        // Make image and material discovery possible on the first page, while
        // keeping all items individually searchable by name or original ID.
        int pos=std::max(0,std::min(currentItems,columns*pageRows)-4);
        std::set<int> swatches;
        for (bool material : {false,true})
        {
            int n=0;
            for (int i=0;i<surfaces && n<2;++i)
            {
                const auto& surface=m_paletteSurfaces[i];
                if (surface.material!=material) continue;
                const auto* bmp=m_paletteImages[surface.image].texture.pbmp;
                if (bmp->dx!=bmp->dy || bmp->dx<64 || !swatches.insert(surface.image).second) continue;
                auto it=std::find(items.begin()+pos,items.end(),objects+i);
                if (it==items.end()) continue;
                std::rotate(items.begin()+pos,it,it+1);
                ++n; ++pos;
            }
        }
    }
    const int rows=(m_paletteMatches+columns-1)/columns;
    int add=-1;
    glm::vec3 point{};
    ImGuiListClipper clip;
    clip.Begin(rows,height+vGap);
    while (clip.Step()) for (int r=clip.DisplayStart;r<clip.DisplayEnd;++r)
    for (int col=0;col<columns && r*columns+col<m_paletteMatches;++col)
    {
        const int index=r*columns+col;
        const int key=index<currentItems ? items[index] : firstRemote+index-currentItems;
        const int area=category(key);
        const auto* p=key<objects ? &m_palette[key] : nullptr;
        const auto* s=key>=objects && key<firstPrefab ? &m_paletteSurfaces[key-objects] : nullptr;
        const auto* group=key>=firstPrefab && key<firstRemote ? &m_aprefab[key-firstPrefab] : nullptr;
        const auto remote=key>=firstRemote ? library.visible[key-firstRemote] : InventoryBrowser::Row{-1,-1};
        auto* level=remote.first>=0 ? &library.index.levels[remote.first] : nullptr;
        const auto* asset=level ? &level->items[remote.second] : nullptr;
        const bool readOnly=level && inventory::BrowseOnly(level->record,level->code);
        const int local=asset && !readOnly ? InventoryLocal(*asset) : -1;
        bool transfer=false;
#if __has_include("editor_inventory_transfer.inc")
        if (asset && asset->at.row>=0 && local<0 && inventory::ValidHash(level->fnv64))
            transfer=CanTransferInventoryObject(level->record,asset->at.group,asset->at.row,asset->at.oid,asset->at.cid);
#endif
        const int place=p?p->record:group?records+key-firstPrefab:local>=0?m_palette[local].record:
            transfer?records+key-firstPrefab:-1;
        const int image=p?key:s?s->image:local;
        auto* preview=image>=0?&m_paletteImages[image]:nullptr;
        LO* owner=p?ScenePaletteSource(*p):s && s->sceneIndex<int(m_apalo.size())?m_apalo[s->sceneIndex]:nullptr;
        if (local>=0) owner=ScenePaletteSource(m_palette[local]);
        if (s)
            if (const auto actual=m_sceneProxyOwners.find(owner); actual!=m_sceneProxyOwners.end()) owner=actual->second;
        ImGui::PushID(key);
        if (col) ImGui::SameLine(0,hGap);
        const auto a=ImGui::GetCursorScreenPos();
        const ImVec2 b(a.x+width,a.y+height);
        if (index==0) m_paletteTestRow={a.x+width*.5f,a.y+height*.5f};
        const bool click=ImGui::Selectable("##asset",false,0,{width,height});
        const bool hovered=ImGui::IsItemHovered();
        if (place>=0 && ImGui::IsItemActive() && ImGui::IsMouseDragging(0) && m_paletteDrag!=-2) m_paletteDrag=place;
        if (click && m_paletteDrag==-1 && !ImGui::IsMouseDragging(0))
        {
            m_paletteSelection=key;
            library.selected=remote;
            m_iobjPalette=p?p->record:local>=0?m_palette[local].record:-1;
            if (readOnly)
                Status(text("DVD menu index only. No placement or live preview.",
                            "Alleen de dvd-menu-index. Geen plaatsing of livevoorbeeld."));
            else if (level && local<0)
                Status(level->code+" · "+(transfer?text("Drag to try a static decoration.","Sleep om een statisch decorstuk te proberen.") :
                    library.sdk.empty()?text("View the source in its own level.","Bekijk de bron in het eigen level.") :
                    text("Right-click to open the source level.","Rechtsklik om het bronlevel te openen.")));
            if (group) m_prefabSelection=group->path;
            if (owner)
            {
                SelectOnly(owner);
                if (p && p->points) {m_tool=0;m_fCurveMode=false;m_ipoint=-1;}
                if (!FHidden(owner)) FrameSelected();
                m_fOutScroll=true;
            }
        }
        // The visible order can change as another source finishes loading.
        // Keep the actual source row selected without narrowing All levels.
        const bool selected=asset ? library.selected==remote :
            m_paletteSelection==key && (group?m_prefabSelection==group->path:owner && owner==m_plSel);
        const bool material=area==InvMaterials, surface=material || area==InvTextures;
        const std::string title = asset ? (surface ? std::string(material ? "Mat. " : "Tex. ")+std::to_string(asset->at.oid) :
            asset->name==asset->collection ? PrettyGroupName(asset->name) : asset->name) : p ? (p->points ? std::string(text("Path #","Pad #")) + std::to_string(p->oid) : p->name) :
            group ? group->name : std::string(s->material?(width<114?"Mat. ":text("Material ","Materiaal ")) :
                width<105?"Tex. ":text("Texture ","Textuur "))+std::to_string(s->id);
        const std::string info = asset ? level->code+" · #"+std::to_string(asset->at.oid)+" · "+
            (surface?asset->name:asset->collection) : p ? (p->points ? std::to_string(p->points)+text(" control points"," controlepunten") :
            "#"+std::to_string(p->oid)+"   "+InventoryCategory(area)) :
            group ? std::to_string(group->c)+text(" objects"," objecten") :
            std::to_string(preview->texture.pbmp->dx)+" × "+std::to_string(preview->texture.pbmp->dy)+"   "+s->name;
        auto* dl=ImGui::GetWindowDrawList();
        const auto tile=selected?IM_COL32(30,51,88,255):hovered?IM_COL32(30,44,74,255):IM_COL32(14,21,37,255);
        dl->AddRectFilled(a,b,tile,6);
        // Preserve full word boundaries where possible. Technical IDs carry
        // less weight than the object name, but remain searchable.
        const auto right=title.rfind(' ');
        const bool number=right!=std::string::npos && right+1<title.size() &&
            title.find_first_not_of("0123456789",right+1)==std::string::npos;
        const float maxText=width-10;
        const bool split=ImGui::CalcTextSize(title.c_str()).x>maxText && height>99 && right!=std::string::npos;
        const float bar=split ? 2*font+6 : caption;
        const float space=m_paletteList?height:height-bar;
        const float imageLimit=zoom==0 ? 78.f : zoom==1 ? 126.f : 214.f;
        const float side=std::max(1.f,std::min({width-9,space-7,imageLimit}));
        const ImVec2 top(a.x+(m_paletteList?6:(width-side)*.5f),a.y+(space-side)*.5f);
        const ImVec2 bottom(top.x+side,top.y+side);
        if (!m_paletteList && space>32)
        {
            const auto upper=IM_COL32(64,82,117,6), lower=IM_COL32(65,84,118,48);
            dl->AddRectFilledMultiColor({a.x+1,a.y+5},{b.x-1,b.y-bar},upper,upper,lower,lower);
        }
        if (preview)
        {
            preview->frame=ImGui::GetFrameCount();
            if (!preview->tried && (!preview->entries.empty() || preview->texture.pbmp))
            {
                if (selected) m_paletteWanted.insert(m_paletteWanted.begin(),image);
                else m_paletteWanted.push_back(image);
            }
        }
        const unsigned tex=preview ? preview->tex :
            asset && !readOnly && (library.scope==level->record || selected) ? InventoryImage(remote.first,*asset,selected) : 0;
        const int pixelWidth=asset?asset->width:s?preview->texture.pbmp->dx:0;
        const int pixelHeight=asset?asset->height:s?preview->texture.pbmp->dy:0;
        if (tex)
        {
            ++m_paletteShown;
            if (selected) m_paletteHasImage=true;
            float dx=0,dy=0;
            if (pixelWidth>0 && pixelHeight>0)
            {
                const float scale=side/std::max(pixelWidth,pixelHeight);
                dx=(side-pixelWidth*scale)*.5f;dy=(side-pixelHeight*scale)*.5f;
            }
            const auto tid=ImTextureID(intptr_t(tex));
            if (surface)
            {
                const ImVec2 min(top.x+dx,top.y+dy),max(bottom.x-dx,bottom.y-dy);
                // Square, uncropped first pass. A subtle background distinguishes
                // transparency from missing texture data.
                for (int y=0;y<6;++y) for (int x=0;x<6;++x)
                    dl->AddRectFilled({min.x+(max.x-min.x)*x/6,min.y+(max.y-min.y)*y/6},
                        {min.x+(max.x-min.x)*(x+1)/6,min.y+(max.y-min.y)*(y+1)/6},
                        (x+y)%2 ? IM_COL32(40,52,73,255) : IM_COL32(29,37,55,255));
                dl->AddImage(tid,min,max);
                dl->AddRect(min,max,IM_COL32(178,199,232,96));
            }
            else dl->AddImage(tid,top,bottom);
        }
        else if (p && p->points && owner)
        {
            PATHDATA path;
            if (FPathLive(owner,path))
            {
                const auto transform=MatPathSpace(owner);
                glm::vec2 lo(1e30f),hi(-1e30f);
                std::vector<glm::vec2> xy;
                for (const auto& v : path.apos)
                {
                    const auto pos=glm::vec2(transform*glm::vec4(v,1.f));
                    if (!std::isfinite(pos.x) || !std::isfinite(pos.y)) continue;
                    lo=glm::min(lo,pos); hi=glm::max(hi,pos); xy.push_back(pos);
                }
                const auto scale=(side-14)/std::max({hi.x-lo.x,hi.y-lo.y,.01f});
                ImVec2 start{},last{};
                for (std::size_t i=0; i<xy.size(); ++i)
                {
                    const auto offset=(xy[i]-(lo+hi)*.5f)*scale;
                    const ImVec2 at(top.x+side*.5f+offset.x,top.y+side*.5f-offset.y);
                    if (i) dl->AddLine(last,at,IM_COL32(94,205,255,255),2);
                    else start=at;
                    if (xy.size()<18) dl->AddCircleFilled(at,2.f,IM_COL32_WHITE);
                    last=at;
                }
                if (path.fClosed && xy.size()>2) dl->AddLine(last,start,IM_COL32(94,205,255,255),2);
                if (!xy.empty()) dl->AddCircleFilled(start,3.5f,IM_COL32(101,235,174,255));
            }
        }
        else if (group && !group->thumb.empty() && TexOfFile(group->thumb))
        {
            const auto tid=ImTextureID(intptr_t(TexOfFile(group->thumb)));
            dl->AddImageRounded(tid,top,bottom,{0,0},{1,1},IM_COL32_WHITE,4);
        }
        else InventoryBadge({top.x+side*.26f,top.y+side*.26f},side*.48f,area,p?p->type:OT_Other);
        if (!m_paletteList && level && space>font+9)
        {
            const auto code=InventoryFit(level->code,width-17);
            const auto w=ImGui::CalcTextSize(code.c_str()).x;
            dl->AddRectFilled({a.x+3,a.y+3},{a.x+w+12,a.y+font+7},IM_COL32(10,17,34,223),4);
            dl->AddText({a.x+7,a.y+5},IM_COL32(156,211,247,255),code.c_str());
        }
        if (!m_paletteList && custom(key))
        {
            auto x=b.x-16;
            dl->AddCircleFilled({x,a.y+14},8,IM_COL32(10,17,34,214),16);
            dl->AddCircleFilled({x,a.y+14},3.5f,gold,12);
        }
        if (m_paletteList)
        {
            const float availableText=width-side-29;
            dl->AddText({bottom.x+12,a.y+6},selected?gold:light,InventoryFit(title,availableText).c_str());
            dl->AddText({bottom.x+12,a.y+font+9},muted,InventoryFit(info,availableText).c_str());
        }
        else
        {
            dl->AddRectFilled({a.x,b.y-bar},b,selected?accent:hovered?IM_COL32(33,49,82,255):IM_COL32(21,29,48,255),6,ImDrawFlags_RoundCornersBottom);
            dl->AddLine({a.x+1,b.y-bar},{b.x-1,b.y-bar},IM_COL32(73,93,131,84));
            auto label=[&](std::string part,float y,ImU32 color){
                const auto line=InventoryFit(part,maxText);
                dl->AddText({a.x+std::floor((width-ImGui::CalcTextSize(line.c_str()).x)*.5f),y},color,line.c_str());
            };
            if (split)
            {
                auto splitAt=right;
                for (auto k=title.find(' ');k!=std::string::npos;k=title.find(' ',k+1))
                    if (ImGui::CalcTextSize(title.c_str()+k+1).x<=maxText) {splitAt=k;break;}
                label(title.substr(0,splitAt),b.y-bar+3,selected?gold:light);
                label(title.substr(splitAt+1),b.y-bar+font+3,number?muted:light);
            }
            else if (number && ImGui::CalcTextSize(title.c_str()).x<=maxText)
            {
                const auto x=a.x+(width-ImGui::CalcTextSize(title.c_str()).x)*.5f;
                const auto y=b.y-(bar+font)*.5f;
                dl->AddText({x,y},selected?gold:light,title.data(),title.data()+right);
                dl->AddText({x+ImGui::CalcTextSize(title.data(),title.data()+right+1).x,y},selected?light:muted,title.data()+right+1);
            }
            else label(title,b.y-(bar+font)*.5f,selected?gold:light);
        }
        dl->AddRect(a,b,selected?gold:hovered?IM_COL32(126,161,225,255):edge,6,0,selected?1.7f:1.f);
        if (hovered && m_paletteDrag==-1 && !ImGui::IsMouseDown(0) && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
        {
            ImGui::BeginTooltip();
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX()+250);
            ImGui::TextColored(st::vec(st::forge::accentHover),"%s",title.c_str());
            ImGui::TextWrapped("%s",info.c_str());
            if (!group)
            {
                const auto& src=level?level->code:m_index.entry.code;
                ImGui::TextWrapped("%s · %s · %s",text("Source","Bron"),src.c_str(),m_inst.region.c_str());
                if (p && owner && m_rec.aobj[p->record].ibMatrix && m_repeatKey.count(owner))
                {
                    const auto pos=PosWorld(owner);
                    ImGui::TextWrapped("X %.1f   Y %.1f   Z %.1f",pos.x,pos.y,pos.z);
                }
                if (asset)
                {
                    if (asset->at.row>=0) ImGui::TextWrapped("%s %d · %s %d · %s",
                        text("Group","Groep"),asset->at.group,text("row","rij"),asset->at.row,asset->collection.c_str());
                    if (readOnly)
                        ImGui::TextWrapped("%s",text("DVD menu index. No live preview.",
                            "Dvd-menu-index. Geen livevoorbeeld."));
                    else if (level->failed)
                        ImGui::TextWrapped("%s",text("Preview unavailable. Right-click to retry.",
                            "Voorbeeld niet beschikbaar. Rechtsklik om opnieuw te proberen."));
                    else if (!level->exact && !library.sdk.empty())
                        ImGui::TextWrapped("%s",text("Source index. Select the level for live previews.",
                            "Bronindex. Kies het level voor live voorbeelden."));
                    else if (level->exact && !asset->loaded)
                        ImGui::TextWrapped("%s",text("Listed in the index, absent from the loaded scene.",
                            "In de index, niet zichtbaar in de geladen scène."));
                    else if (level->exact && asset->image<0)
                        ImGui::TextWrapped("%s",text("No visible model in this source.","Geen zichtbaar model in deze bron."));
                }
                if (material)
                    ImGui::TextWrapped("%s",text("Base pass or model with a solid colour sample.",
                        "Basislaag of model met een effen kleurstaal."));
            }
            if (tex && (m_paletteList || side<144))
            {
                const float extent=std::min(172.f,ImGui::GetIO().DisplaySize.y*.24f);
                const auto scale=extent/std::max({1,pixelWidth,pixelHeight});
                ImGui::Image(ImTextureID(intptr_t(tex)),surface ? ImVec2(pixelWidth*scale,pixelHeight*scale):ImVec2(extent,extent));
            }
            if (preview && !preview->tex && !(p && p->points))
            {
                if (s && preview->tried)
                    ImGui::TextWrapped("%s",text("The level texture could not be decoded.","De leveltextuur kon niet worden gelezen."));
                else if (p && preview->entries.empty())
                    ImGui::TextWrapped("%s",text("This object has no visible model in the loaded level.",
                        "Dit object heeft geen zichtbaar model in het geladen level."));
                else if (preview->tried)
                    ImGui::TextWrapped("%s",text("No clear image could be rendered. The icon shows the category.",
                        "Er is geen bruikbaar modelbeeld. Het pictogram toont de categorie."));
            }
            const bool sourceOnly=owner && FUnplacedTemplate(owner);
            const char* action = readOnly ? text("Read only. Cannot be placed.","Alleen lezen. Niet plaatsbaar.") :
                local>=0 ? text("Drag to place the matching local character.",
                    "Sleep om het overeenkomstige lokale personage te plaatsen.") :
                transfer ? text("Drag to try a static decoration. No collision, AI or scripts.",
                    "Sleep voor een statisch decorstuk. Geen botsingen, AI of scripts.") :
                level && !level->exact && library.scope==inventory::All && !library.sdk.empty() ?
                    text("Click for a preview. Right-click for actions.","Klik voor een voorbeeld. Rechtsklik voor acties.") :
                level ? (library.sdk.empty()?text("Open this level in Studio to inspect the source.",
                    "Open dit level in Studio om de bron te bekijken.") :
                    text("Right-click to open the source level.","Rechtsklik om het bronlevel te openen.")) :
                s ? (sourceOnly ? text("Click to inspect the source template.","Klik voor het bronsjabloon.") :
                                                  text("Click to inspect the model.","Klik voor het model.")) :
                group ? text("Drag to place.","Sleep om te plaatsen.") :
                p && IsNonPlayerActor(p->type) ? text("Drag into the level to place this character.",
                    "Sleep dit personage naar het level om het te plaatsen.") :
                sourceOnly ? text("Template. Drag into the level to place a copy.","Sjabloon. Sleep naar het level om een kopie te plaatsen.") :
                text("Click to locate. Drag to copy.","Klik om te vinden. Sleep voor een kopie.");
            ImGui::TextDisabled("%s",action);
            ImGui::PopTextWrapPos();
            ImGui::EndTooltip();
        }
        if ((place>=0 || asset) && ImGui::BeginPopupContextItem("##place"))
        {
            ImGui::TextDisabled("%s",InventoryFit(info,270).c_str());
            if (level)
            {
                if (!readOnly && level->failed && !library.sdk.empty() &&
                    ImGui::MenuItem(text("Retry preview","Voorbeeld opnieuw laden"),nullptr,false,!library.opened))
                {
                    library.selected=remote;
                    retry(*level);
                }
                if (ImGui::MenuItem(text("Browse this level","Dit level bekijken")))
                {
                    m_inventoryScope=level->record;
                    m_paletteSelection=-1;
                }
                if (!readOnly && !library.sdk.empty() && ImGui::MenuItem(text("Open source level","Bronlevel openen"),nullptr,false,!library.opened))
                {
                    if (!library.Open(*level,m_inst.region))
                        Status(text("Source level could not be opened.","Het bronlevel kon niet worden geopend."));
                }
                if (place>=0) ImGui::Separator();
            }
            if (place>=0 && ImGui::MenuItem(transfer ? text("Try static decoration","Statisch decorstuk proberen") :
                               local>=0 ? text("Place local character","Lokaal personage plaatsen") :
                               p && IsNonPlayerActor(p->type) ? text("Place character","Personage plaatsen") :
                               text("Place copy","Plaats kopie")))
            {
                if (m_top.active)
                {
                    const auto& view=m_forgeLayout.viewport;
                    if (AimPlacement((view.min.x+view.max.x)*.5f,(view.min.y+view.max.y)*.5f,point)) add=place;
                    else Status(text("No surface at the centre. Drag onto the map.","Geen oppervlak in het midden. Sleep naar de kaart."));
                }
                else
                {
                    point=m_cam.pos+DirPlace()*600.f;
                    glm::vec3 ground;
                    if (FSnapDown(point,ground)) point=ground;
                    add=place;
                }
            }
            ImGui::EndPopup();
        }
        ImGui::PopID();
    }
    ImGui::EndChild();
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
    FinishInventoryRequests();
    if (const int dropped=FinishPaletteDrag(m_paletteDrag,point);dropped>=0) add=dropped;
#if __has_include("editor_inventory_transfer.inc")
    const int remoteKey=add-records-int(m_aprefab.size());
    if (remoteKey>=0 && remoteKey<int(library.visible.size()))
    {
        const auto [i,j]=library.visible[remoteKey];
        const auto& level=library.index.levels[i];
        const auto id=level.items[j].at;
        if (id.row>=0 && inventory::ValidHash(level.fnv64) &&
            CanTransferInventoryObject(level.record,id.group,id.row,id.oid,id.cid))
            TransferInventoryObject(level.record,id.group,id.row,id.oid,id.cid,point);
        return;
    }
#endif
    if (add>=records && add-records<int(m_aprefab.size()))
    {
        const auto path=m_aprefab[add-records].path;
        std::string error;
        if (!PlacePrefab(path,point,error)) Status(error);
    }
    else if (add>=0 && add<records) PlaceFromScene(add,point);
}

#include "editor_scatter.inc"

int CEditor::FinishPaletteDrag(int& drag, glm::vec3& point, std::vector<glm::vec3>* stroke)
{
    const auto& view = m_forgeLayout.viewport;
    const auto mouse = ImGui::GetIO().MousePos;
    int add = -1;
    if (drag == -2 && !ImGui::IsMouseDown(0)) drag = -1;
    if (drag >= 0)
    {
        const bool valid = !ImGui::IsWindowHovered(ImGuiHoveredFlags_AnyWindow | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) &&
                           view.contains(mouse) && AimPlacement(mouse.x,mouse.y,point);
        ImVec2 mark = mouse;
        if (valid) FProject(point,mark);
        const auto colour = valid ? IM_COL32(76,240,172,255) : IM_COL32(255,130,114,255);
        auto* draw = ImGui::GetForegroundDrawList();
        draw->AddCircle(mark,12,colour,24,2.0f);
        draw->AddLine({mark.x-18,mark.y},{mark.x+18,mark.y},colour,2);
        draw->AddLine({mark.x,mark.y-18},{mark.x,mark.y+18},colour,2);
        bool fits = true;
        if (valid && stroke)
        {
            fits = ScatterPoints(m_scatterBrush,point,*stroke);
            DrawScatterPreview(point,*stroke,fits);
        }
        else if (valid) ImGui::SetTooltip("%.0f   %.0f   %.0f cm",point.x,point.y,point.z);
        else ImGui::SetTooltip("%s",T("Aim at level geometry"));
        if (ImGui::IsKeyPressed(ImGuiKey_Escape) || ImGui::IsMouseClicked(1)) drag = -2;
        else if (!ImGui::IsMouseDown(0))
        {
            if (valid && ImGui::IsMouseReleased(0))
            {
                if (fits) add = drag;
                else Status(T("Reduce spacing or enlarge the brush."));
            }
            drag = -1;
        }
    }
    return add;
}

// Keep placement on the same live geometry and grid as the object inventory.
void CEditor::DrawPrefabPalette()
{
    if (!m_fPrefabsListed) ListPrefabs();
    if (m_asel.empty())
        ImGui::TextWrapped("%s", T("Select one or more objects in the level. Ctrl-click adds to your selection."));
    else
    {
        ImGui::Text("%s  (%d)", T("Save selection"), int(m_asel.size()));
        ImGui::SetNextItemWidth(-1);
        const bool submit = ImGui::InputTextWithHint("##title", T("Name this group"), m_prefabTitle, sizeof(m_prefabTitle),
                                                     ImGuiInputTextFlags_EnterReturnsTrue);
        const bool valid = std::string(m_prefabTitle).find_first_not_of(" \t") != std::string::npos;
        ImGui::BeginDisabled(!valid);
        if ((ImGui::Button(T("Save group"), {-1,0}) || submit) && valid)
        {
            std::string path, error;
            if (FSavePrefab(m_prefabTitle, path, error))
            {
                m_prefabSelection = path;
                m_findPrefab[0] = m_prefabTitle[0] = 0;
                ListPrefabs();
            }
            else Status(error);
        }
        ImGui::EndDisabled();
    }
    ImGui::Separator();
    if (ImGui::SmallButton(T("Refresh"))) ListPrefabs();
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##filter", T("Search prefabs"), m_findPrefab, sizeof(m_findPrefab));
    const std::string query = Lower(m_findPrefab);
    std::vector<int> rows;
    int selected = -1;
    for (int i = 0; i < int(m_aprefab.size()); ++i)
    {
        const auto& group = m_aprefab[i];
        if (!query.empty() && Lower(group.name).find(query) == std::string::npos) continue;
        if (group.path == m_prefabSelection) selected = i;
        rows.push_back(i);
    }
    if (rows.empty())
    {
        ImGui::TextWrapped("%s", m_aprefab.empty() ? T("No prefabs in this level yet.") : T("No matching prefabs."));
        m_prefabDrag = -1;
        return;
    }
    if (selected < 0)
    {
        selected = rows.front();
        m_prefabSelection = m_aprefab[selected].path;
    }
    const float half = (ImGui::GetContentRegionAvail().x-ImGui::GetStyle().ItemSpacing.x)*.5f;
    const auto mode = [&](bool scatter, const char* label) {
        const bool active = m_scatterOpen == scatter;
        if (active) ImGui::PushStyleColor(ImGuiCol_Button,ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
        if (ImGui::Button(label,{half,0})) m_scatterOpen = scatter;
        if (active) ImGui::PopStyleColor();
    };
    mode(false,T("One group"));
    ImGui::SameLine();
    mode(true,T("Scatter"));
    ImGui::TextWrapped("%s", m_scatterOpen ? T("Drag a group into the level to preview the pattern.") :
                                            T("Drag into the level or double-click to place in view."));
    const float line = ImGui::GetTextLineHeightWithSpacing();
    const float height = line*2 + 8;
    const float footer = ImGui::GetFrameHeightWithSpacing() * ((m_prefabCoordinates ? 5 : 2) + (m_scatterOpen ? 6 : 0)) + ImGui::GetStyle().ItemSpacing.y;
    bool place = false;
    ImGui::BeginChild("##prefabList", {0, std::max(height+18, ImGui::GetContentRegionAvail().y-footer)}, true);
    ImGuiListClipper clip;
    clip.Begin(int(rows.size()));
    while (clip.Step()) for (int row = clip.DisplayStart; row < clip.DisplayEnd; ++row)
    {
        const int index = rows[row];
        const auto& group = m_aprefab[index];
        ImGui::PushID(index);
        const ImVec2 start = ImGui::GetCursorScreenPos();
        const float width = ImGui::GetContentRegionAvail().x;
        if (m_fScripted && selected == index && ImGui::IsRectVisible({width,height}))
            m_prefabRow = {start.x + width*.5f, start.y + height*.5f};
        const bool clicked = ImGui::Selectable("##prefab", selected == index, ImGuiSelectableFlags_AllowDoubleClick, {0,height});
        const bool hover = ImGui::IsItemHovered();
        if (clicked || (hover && ImGui::IsMouseClicked(0)))
        {
            m_prefabSelection = group.path;
            selected = index;
        }
        if (hover && ImGui::IsMouseDoubleClicked(0)) place = true;
        if (ImGui::IsItemActive() && ImGui::IsMouseDragging(0) && m_prefabDrag != -2) m_prefabDrag = index;
        const std::string info = std::to_string(group.c) + " " + T("objects") + "   " + group.from;
        auto* draw = ImGui::GetWindowDrawList();
        const unsigned tex = group.thumb.empty() ? 0 : TexOfFile(group.thumb);
        const ImVec2 a(start.x+2,start.y+2), b(start.x+height-2,start.y+height-2);
        if (tex) draw->AddImage(ImTextureID(intptr_t(tex)), a, b);
        else
        {
            draw->AddRectFilled(a,b,st::u32(st::raised),4);
            for (int j = 0; j < 4; ++j)
            {
                const ImVec2 tile(start.x+height*(.22f+.30f*(j%2)), start.y+height*(.22f+.30f*(j/2)));
                draw->AddRect(tile,{tile.x+height*.24f,tile.y+height*.24f},IM_COL32(178,157,255,255),2,0,1.5f);
            }
        }
        draw->PushClipRect(start,{start.x+width,start.y+height},true);
        draw->AddText({start.x+height+6,start.y+4},IM_COL32_WHITE,group.name.c_str());
        draw->AddText({start.x+height+6,start.y+4+line},IM_COL32(171,185,213,255),info.c_str());
        draw->PopClipRect();
        if (hover && m_prefabDrag == -1) ImGui::SetTooltip("%s\n%s",group.name.c_str(),info.c_str());
        ImGui::PopID();
    }
    ImGui::EndChild();
    glm::vec3 point{};
    if (m_scatterOpen) DrawScatterSettings();
    std::vector<glm::vec3> stroke;
    int add = FinishPaletteDrag(m_prefabDrag, point, m_scatterOpen ? &stroke : nullptr);
    if (ImGui::Button(m_scatterOpen ? T("Scatter in view") : T("Place in view"), {-1,0}) || place)
    {
        add = selected;
        point = PosViewGround();
    }
    const bool coordinatesOpen = ImGui::TreeNode(T("Position in cm"));
    if (coordinatesOpen && !m_prefabCoordinates) m_prefabTarget = PosViewGround();
    m_prefabCoordinates = coordinatesOpen;
    if (coordinatesOpen)
    {
        if (ImGui::SmallButton(T("Use view centre"))) m_prefabTarget = PosViewGround();
        ImGui::SetNextItemWidth(-1);
        ImGui::InputFloat3("##position", &m_prefabTarget.x, "%.1f");
        if (ImGui::Button(m_scatterOpen ? T("Scatter at coordinates") : T("Place at coordinates"), {-1,0}))
        {
            add = selected;
            point = m_prefabTarget;
        }
        ImGui::TreePop();
    }
    if (add < 0 || add >= int(m_aprefab.size())) return;
    const auto path = m_aprefab[add].path;
    m_prefabTarget = point;
    std::string error;
    if (m_scatterOpen)
    {
        if (stroke.empty() && !ScatterPoints(m_scatterBrush,point,stroke))
        {
            Status(T("Reduce spacing or enlarge the brush."));
            return;
        }
        if (!PlacePrefabBatch(path,stroke,error)) Status(error);
    }
    else if (!PlacePrefab(path, point, error)) Status(error);
}
