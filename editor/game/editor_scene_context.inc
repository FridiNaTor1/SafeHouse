// Called from the SDK viewport after camera arbitration and before the gizmo.
// Resolve the pick on release. No game object address survives a reload here.
void CEditor::DrawSceneContext()
{
    constexpr auto popup = "##sceneObjectMenu";
    if (m_sceneOpen)
    {
        m_sceneOpen = false;
        if (m_top.active && TopNpcLayer(m_forgeLayout.viewport.min, m_forgeLayout.viewport.max, true, m_scenePressPoint))
            m_fOutScroll = true;
        else if (LO* hit = ObjectAt(m_scenePressPoint.x, m_scenePressPoint.y))
        {
            if (!FSelected(hit)) SelectOnly(hit);
            m_fOutScroll = true;
        }
        m_sceneHasTarget = !m_aclip.empty() && AimPlacement(m_scenePressPoint.x, m_scenePressPoint.y, m_sceneTarget);
        ImGui::OpenPopup(popup);
    }
    m_sceneTestPoints.clear();
    if (!ImGui::IsPopupOpen(popup)) return;
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {9, 8});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {10, 9});
    ImGui::SetNextWindowSizeConstraints({200.f,0.f}, {450.f, std::max(100.f,ImGui::GetIO().DisplaySize.y-18.f)});
    if (ImGui::BeginPopup(popup))
    {
        auto action = [&](int id, const char* text, const char* key = nullptr, bool enabled = true, bool active = false) {
            const std::string label = std::string("       ") + text;
            const bool clicked = ImGui::MenuItem(label.c_str(),key,active,enabled);
            const auto lo = ImGui::GetItemRectMin();
            const auto hi = ImGui::GetItemRectMax();
            const auto colour = !enabled ? ImGui::GetColorU32(ImGuiCol_TextDisabled) :
                id == 12 ? st::u32(0xff8293) : st::u32(active ? 0xf6d26e : 0xb9a1ff);
            DrawSceneIcon(ImGui::GetWindowDrawList(), {lo.x+9, (lo.y+hi.y)*.5f-7.5f}, .75f, colour, id);
            if (m_fScripted && key && enabled) m_sceneTestPoints[key] = {(lo.x+hi.x)*.5f,(lo.y+hi.y)*.5f};
            return clicked;
        };
        if (m_plSel)
        {
            const bool multiple = m_asel.size() > 1;
            const auto name = multiple ? std::to_string(m_asel.size()) + " " + T("objects") : NameOfObject(m_plSel);
            ImGui::PushTextWrapPos(254);
            ImGui::TextColored(st::vec(st::text), "%s", name.c_str());
            ImGui::PopTextWrapPos();
            ImGui::Separator();
#if defined(_WIN32) && EDGAME_SLY3
            if (!multiple) DrawActorMenu(m_plSel);
#endif
            const auto places = PlacesOfSelection();
            const bool movable = !places.empty();
            if (!movable)
            {
                ImGui::PushTextWrapPos(250);
                ImGui::TextDisabled("%s", T("The level has no saved transform for this selection."));
                ImGui::PopTextWrapPos();
            }
            const char* tools[] = {T("Move"),T("Rotate"),T("Scale")};
            const char* keys[] = {"W","E","R"};
            for (int i=0; i<3; ++i)
                if (action(i+1,tools[i],keys[i],movable,m_tool && m_gizmo==i && !m_fCurveMode))
                {
                    m_tool = 1;
                    m_gizmo = i;
                    m_fCurveMode = false;
                    m_ipoint = -1;
                    Status(i==2 ? T("Drag a square to scale. Hold Shift for uniform scale.") :
                        i==1 ? T("Drag a ring along its axis to rotate.") : T("Drag a coloured axis to move the selection."));
                }
            if (ImGui::BeginMenu(T("Mirror"), movable && places.size()==m_asel.size()))
            {
                const char* axis[] = {"X", "Y", "Z"};
                for (int i=0; i<3; ++i)
                    if (action(14,axis[i])) ArrangeSelection(Arrangement::Mirror,i);
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu(T("Selection")))
            {
                if (action(10,T("Frame"),"F")) FrameSelected();
                if (action(8,T("Properties"))) { m_overlayInspector=true; m_fDockOpen=false; }
                if (ImGui::MenuItem(T("Local axes"),nullptr,&m_fLocalAxes)) SaveViewState();
                if (multiple) DrawArrangement();
                ImGui::Separator();
                if (ImGui::MenuItem(T("Hide"),"H")) HideSelection(true);
                if (ImGui::MenuItem(T("Isolate"),"I")) IsolateSelection();
                if (ImGui::MenuItem(T("Show all"),"Alt+H")) ShowAll();
                ImGui::EndMenu();
            }
            ImGui::Separator();
            if (action(11,T("Duplicate"),"Ctrl+D",movable)) DuplicateSelection();
            if (action(15,T("Copy"),"Ctrl+C",movable)) CopySelection();
            if (action(12,T("Delete"),"Del")) DeleteSelection();
            ImGui::Separator();
        }
        else if (ImGui::MenuItem(T("Show all"),"Alt+H")) ShowAll();
        if (!m_aclip.empty())
        {
            if (action(16,T("Paste here"),nullptr,m_sceneHasTarget)) Paste(false, &m_sceneTarget);
            if (action(16,T("Paste in place"),"Ctrl+Shift+V")) Paste(true);
            ImGui::Separator();
        }
        if (action(4,T("Place objects")))
        {
            m_fDockOpen=true;
            m_tab=6;
            m_paletteArea=-1;
            m_paletteAdvanced=false;
            m_filterCreate[0]=0;
        }
        if (action(13,T("Prefabs"))) { m_fDockOpen=true; m_tab=15; }
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar(2);
}

// Private --editor-do replay. Feed ImGui pointer events, without warping the
// user's pointer or invoking an action behind the controls.
void CEditor::SceneGesture(const std::string& action)
{
    if (action=="open" || action=="fly" || action=="pick")
    {
        ImVec2 point;
        if (!m_plSel || !FProject(PosWorld(m_plSel),point) || !FViewContains(point)) return;
        ImVec2 end = point;
        if (action=="fly") end.x += 32;
        m_gesture = {1,false,point,end,action!="pick"};
    }
    else
    {
        auto spot = m_sceneTestPoints.find(action);
        if (spot==m_sceneTestPoints.end()) return;
        m_gesture = {1,false,spot->second,spot->second,false};
    }
    m_waitScript=12;
}
