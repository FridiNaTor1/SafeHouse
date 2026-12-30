// SlyForge viewport overlays. Rendering and picking share the same projection,
// visibility, category and decluttering rules. Never cache LO pointers across a reload.
static bool ScenePickableGlob(const SCENEGLOBSET& set, std::size_t i)
{
    const auto& g = set.pglobset->aglob[i];
    return g.fDraw && g.sRadius > 0 && (i >= set.afVisible.size() || set.afVisible[i]);
}

static void SceneMarkerIcon(ImDrawList* dl, ImVec2 origin, float scale, ImU32 colour, int icon)
{
    if (icon < 23) { DrawSceneIcon(dl, origin, scale, colour, icon); return; }
    const auto p = [&](float x, float y) { return ImVec2(origin.x + x*scale, origin.y + y*scale); };
    const auto line = [&](float x, float y, float a, float b) { dl->AddLine(p(x,y),p(a,b),colour,1.5f); };
    switch (icon)
    {
    case 23: // Trigger volume
        for (float x : {2.f,18.f}) for (float y : {2.f,18.f})
        { line(x,y,x+(10-x)*.5f,y); line(x,y,x,y+(10-y)*.5f); }
        line(11,5,7,10); line(7,10,13,10); line(13,10,9,15); break;
    case 24: // Sound source
        line(2,7,2,13); line(2,7,5,7); line(2,13,5,13); line(5,7,10,3); line(5,13,10,17); line(10,3,10,17);
        for (float r : {4.f,8.f}) { dl->PathArcTo(p(10,10),r*scale,-.8f,.8f,8); dl->PathStroke(colour,0,1.5f); }
        break;
    case 25: // Camera
        dl->AddRect(p(1,5),p(12,15),colour,1,0,1.5f);
        line(12,9,18,5); line(18,5,18,15); line(18,15,12,11); break;
    case 27: // Hide markers
        line(2,2,18,18); line(2,10,5,7); line(2,10,8,15); line(8,15,12,15);
        line(8,5,12,5); line(12,5,18,10); line(18,10,15,13); break;
    case 26: // Patrol path
        line(3,14,9,6); line(9,6,17,14);
        for (auto v : {p(3,14),p(9,6),p(17,14)}) dl->AddCircleFilled(v,2.4f*scale,colour);
        break;
    }
}

std::vector<CEditor::SceneMarker> CEditor::SceneMarkerList() const
{
    auto mode = m_sceneMarkers;
    if (mode == SceneMarkers::None || !m_psw) return {};
    if (mode == SceneMarkers::Auto)
    {
        const int panel = m_fDockOpen ? (m_tab ? m_tab : m_tabCur) : -1;
        mode = panel == 12 ? SceneMarkers::Lights : panel == 13 ? SceneMarkers::Sound :
               panel == 14 ? SceneMarkers::Water : panel == 6 && m_paletteArea == GA_Guards ? SceneMarkers::Guards :
               panel == 6 && m_paletteArea == GA_Triggers ? SceneMarkers::Triggers :
               panel == 6 && m_paletteArea == GA_Lights ? SceneMarkers::Lights : SceneMarkers::Selection;
    }
    const auto& view = m_forgeLayout.viewport;
    struct Candidate { SceneMarker mark; float depth; };
    std::vector<Candidate> candidates;
    auto collect = [&](LO* object, bool selected) {
        if (!object || !FIsLoDerivedFrom(object, EDCID(3))) return;
        const OBJTYPE type = TypeOfLo(object);
        const auto group = InfoOfType(type).vg;
        const bool guard = type == OT_Guard || type == OT_Swarmer || type == OT_Boss ||
                           type == OT_Npc || type == OT_Spawner || object->Cid() == 0x3A;
        if (m_top.active && (IsNonPlayerActor(type) || type == OT_Spawner)) return;
        if (!selected)
        {
            switch (mode)
            {
            case SceneMarkers::Lights: if (type != OT_Light) return; break;
            case SceneMarkers::Guards: if (!guard) return; break;
            case SceneMarkers::Triggers: if (group != VG_Triggers) return; break;
            case SceneMarkers::Sound: if (type != OT_Sound) return; break;
            case SceneMarkers::Water: if (type != OT_Water) return; break;
            case SceneMarkers::All:
                // The normal mesh picker handles scenery without covering props in pins.
                if (group == VG_World && FIsLoDerivedFrom(object, EDCID(0x30))) return;
                break;
            default: return;
            }
        }
        if (FHidden(object)) return;
        const glm::vec3 world = PosWorld(object);
        const float distance = glm::length(world - m_cam.pos);
        ImVec2 point;
        if (glm::length(world) < .01f || !std::isfinite(distance) || (!m_top.active && distance > (selected ? 60000.f : 8000.f)) ||
            !FProject(world,point) || !std::isfinite(point.x) || !std::isfinite(point.y) ||
            point.x < view.min.x+12 || point.x > view.max.x-12 || point.y < view.min.y+12 || point.y > view.max.y-12) return;
        const int icon = type == OT_Light ? 6 : guard || group == VG_Characters ? 5 : type == OT_Water ? 7 :
                         group == VG_Triggers ? 23 : type == OT_Sound ? 24 : group == VG_Cameras ? 25 :
                         group == VG_Paths ? 26 : group == VG_World ? 22 : 9;
        candidates.push_back({{object,point,icon,selected},object == m_plSel ? -1.f : distance});
    };

    // The usual case only visits the selection, even in a level with thousands of helpers.
    for (LO* object : m_asel) collect(object,true);
    if (m_plSel && !FSelected(m_plSel)) collect(m_plSel,true);
    if (mode != SceneMarkers::Selection)
    {
        const std::set<LO*> selected(m_asel.begin(),m_asel.end());
        for (const auto& entry : m_psw->aploAll)
            if (entry.get() != m_plSel && !selected.count(entry.get())) collect(entry.get(),false);
    }

    // Prioritise the primary selection, then other selected objects, then the
    // closest helpers. A hidden marker must never intercept a click on scenery.
    std::stable_sort(candidates.begin(),candidates.end(),[](const Candidate& a, const Candidate& b) {
        return a.mark.selected != b.mark.selected ? a.mark.selected : a.depth < b.depth;
    });
    std::vector<SceneMarker> visible;
    const float spacing = mode == SceneMarkers::All ? 28.f : 34.f;
    for (const auto& candidate : candidates)
    {
        const auto& mark = candidate.mark;
        if (std::none_of(visible.begin(),visible.end(),[&](const SceneMarker& other) {
            return std::abs(mark.screen.x-other.screen.x) < spacing && std::abs(mark.screen.y-other.screen.y) < spacing;
        })) visible.push_back(mark);
    }
    return visible;
}

void CEditor::DrawSceneMarkers()
{
    auto* dl = ImGui::GetBackgroundDrawList();
    const auto& io = ImGui::GetIO();
    for (const auto& mark : SceneMarkerList())
    {
        const auto p = mark.screen;
        const bool hover = !io.WantCaptureMouse && m_axisDrag < 0 && std::hypot(p.x-io.MousePos.x,p.y-io.MousePos.y) <= 12.f;
        const auto tint = InfoOfType(TypeOfLo(mark.object)).rgb;
        const ImVec2 lo(p.x-11,p.y-11), hi(p.x+11,p.y+11);
        dl->AddRectFilled(lo,hi,st::u32(0x101523,hover || mark.selected ? .96f : .76f),5.f);
        if (mark.selected || hover)
            dl->AddRect(lo,hi,st::u32(hover ? st::text : mark.object == m_plSel ? 0xCBB1FF : tint),5.f,0,1.5f);
        SceneMarkerIcon(dl,{p.x-8,p.y-8},.8f,st::u32(hover ? st::text : tint),mark.icon);
        if (hover) ImGui::SetTooltip("%s",NameOfObject(mark.object).c_str());
    }
}
