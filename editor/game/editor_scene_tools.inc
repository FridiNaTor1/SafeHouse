// Scene tools. The icon strokes are in 20-unit view boxes, independent of the installed font.
#if EDGAME_SLY3
static void DrawSceneIcon(ImDrawList* dl, ImVec2 origin, float size, ImU32 c, int id)
{
    auto p = [&](float x,float y){ return ImVec2(origin.x+size*x,origin.y+size*y); };
    auto line = [&](float x,float y,float a,float b){dl->AddLine(p(x,y),p(a,b),c,1.65f);};
    auto box = [&](float x,float y,float a,float b){dl->AddRect(p(x,y),p(a,b),c,1.5f,0,1.5f);};
    auto ring = [&](float x,float y,float r){dl->AddCircle(p(x,y),r*size,c,18,1.6f);};
    switch(id)
    {
    case 0: line(3,2,17,10);line(17,10,11,11);line(11,11,7,17);line(7,17,3,2);line(11,11,16,18);break;
    case 1: line(10,1,10,19);line(1,10,19,10);
        for (float sign : {-1.f,1.f}) for (float side : {-1.f,1.f})
        {line(10+9*sign,10,10+6*sign,10+3*side);line(10,10+9*sign,10+3*side,10+6*sign);}break;
    case 2: dl->PathArcTo(p(10,10),7*size,0,5.55f); dl->PathStroke(c,0,1.8f);line(15,1,15,6);line(15,6,10,6);break;
    case 3: box(2,11,9,18);line(9,11,18,2);line(11,2,18,2);line(18,2,18,9);break;
    case 4: line(2,6,10,2);line(10,2,18,6);line(18,6,10,10);line(10,10,2,6);line(2,6,2,14);
        line(2,14,10,18);line(10,18,10,10);line(14,15,20,15);line(17,12,17,18);break;
    case 5: ring(10,6,4);line(2,18,3,14);line(3,14,7,12);line(7,12,13,12);line(13,12,17,14);line(17,14,18,18);line(5,5,15,5);break;
    case 6: ring(10,8,5);line(7,12,8,15);line(13,12,12,15);line(8,15,12,15);line(9,18,11,18);
        line(1,8,2,8);line(18,8,19,8);line(3,1,4,2);line(17,1,16,2);break;
    case 7: for(float y : {5.f,10.f,15.f}){line(1,y,5,y-2);line(5,y-2,14,y+2);line(14,y+2,19,y);}break;
    case 8: box(2,3,18,17);line(12,3,12,17);break;
    case 9: ring(10,8,6);ring(10,8,2);line(5,11,10,18);line(15,11,10,18);break;
    case 10: for(float x : {2.f,18.f}) for(float y : {2.f,18.f}){line(x,y,x+(10-x)*.6f,y);line(x,y,x,y+(10-y)*.6f);} ring(10,10,2);break;
    case 11: box(7,7,18,18);line(3,13,3,3);line(3,3,13,3);line(13,3,13,5);line(3,13,5,13);break;
    case 13: box(1,1,8,8);box(12,1,19,8);box(1,12,8,19);line(12,15,19,15);line(15.5f,12,15.5f,19);break;
    case 14: line(9,1,9,19);line(6,5,1,15);line(1,15,6,15);line(6,15,6,5);line(12,5,17,15);line(17,15,12,15);line(12,15,12,5);break;
    case 15: box(5,5,15,17);line(2,7,5,7);line(2,2,2,7);line(2,2,10,2);line(10,2,10,5);break;
    case 16: box(3,4,17,18);box(7,2,13,6);line(6,10,14,10);line(6,14,12,14);break;
    case 17: line(2,5,6,5);line(10,5,18,5);ring(8,5,2);line(2,14,10,14);line(14,14,18,14);ring(12,14,2);break;
    case 18: dl->PathArcTo(p(10,10),7*size,-2.5f,2.7f);dl->PathStroke(c,0,1.8f);line(4,1,4,7);line(4,7,10,7);break;
    case 19: case 20: box(3,9,17,18);line(6,9,6,6);dl->PathArcTo(p(10,6),4*size,3.14159f,6.28318f);
        dl->PathStroke(c,0,1.6f);if (id==19) line(14,6,14,9);line(10,12,10,15);break;
    case 21: ring(8,8,6);line(13,13,18,18);break;
    case 22: line(2,6,10,2);line(10,2,18,6);line(18,6,10,10);line(10,10,2,6);
        line(2,6,2,14);line(18,6,18,14);line(2,14,10,18);line(18,14,10,18);line(10,10,10,18);break;
    case 23: ring(7,7,4);line(7,0,7,1);line(1,7,0,7);line(11,3,13,1);line(2,2,3,3);
        dl->PathArcTo(p(8,13),4*size,1.57f,4.71f);dl->PathArcTo(p(13,12),5*size,3.8f,7.85f);
        dl->PathStroke(c,0,1.65f);line(8,17,13,17);break;
    case 24: line(4,4,16,4);line(1,8,13,8);line(6,12,19,12);line(2,16,15,16);break;
    case 25:
        for (int x=3; x<=17; x+=7) for (int y=3; y<=17; y+=7)
            dl->AddRectFilled(p(x-1.6f,y-1.6f),p(x+1.6f,y+1.6f),c,.6f);
        break;
    case 26: box(2,3,18,17);line(8,3,8,17);break;
    case 27: line(2,6,7,3);line(7,3,13,6);line(13,6,18,3);line(2,6,2,17);line(7,3,7,14);line(13,6,13,17);line(18,3,18,14);line(2,17,7,14);line(7,14,13,17);line(13,17,18,14);break;
    case 12: line(3,5,17,5);line(7,2,13,2);line(5,6,6,18);line(15,6,14,18);line(6,18,14,18);line(10,8,10,15);break;
    }
}

#include "editor_scene_markers.inc"

void InventoryIcon(ImDrawList* dl, ImVec2 start, float size, ImU32 color, int icon)
{
    SceneMarkerIcon(dl,start,size,color,icon);
}

bool CEditor::DrawSceneTools()
{
    if (!m_fDockOpen || (m_tab ? m_tab : m_tabCur)!=6 || m_paletteAdvanced) CancelInventory();
    const auto& view = m_forgeLayout.viewport;
    // The title menu supplies UI resources, not playable terrain. Explain
    // why the camera has no scene instead of leaving a black loading screen.
    if (!m_plSel && !m_proj.dirty() && m_index.entry.name=="dvd_menu" &&
        view.size().x>=200 && view.size().y>=118)
    {
        const float span=std::min(400.f,view.size().x-20.f);
        const auto font=ImGui::GetFont();
        const float size=ImGui::GetFontSize();
        const auto title=EnvText("Hoofdmenu","Title menu");
        const auto note=EnvText("Deze scène bevat menuonderdelen. Bekijk ze met N in de inventaris.",
                                "This scene contains menu assets. Press N to browse the inventory.");
        const float wrap=span-36.f;
        const float h=font->CalcTextSizeA(size,9999,wrap,note).y+size+46.f;
        if (h<=view.size().y-12.f)
        {
            auto* dl=ImGui::GetBackgroundDrawList();
            const ImVec2 a(view.min.x+(view.size().x-span)*.5f,view.min.y+(view.size().y-h)*.5f);
            const ImVec2 b(a.x+span,a.y+h);
            dl->AddRectFilled(a,b,st::u32(0x10192E),7);
            dl->AddRect(a,b,st::u32(st::forge::line),7);
            DrawSceneIcon(dl,{a.x+16,a.y+12},1,st::u32(st::forge::accent),27);
            dl->AddText({a.x+44,a.y+15},st::u32(st::forge::text),title);
            dl->AddText(font,size,{a.x+18,a.y+size+30},st::u32(0xC0CDE2),note,nullptr,wrap);
        }
    }
    const float w = ImGui::GetIO().DisplaySize.x;
    const auto& io=ImGui::GetIO();
    const auto playLabel=EnvText("Spelen","Play");
    const auto playTip=EnvText("Speel dit level in Studio  (F5)","Play this level in Studio  (F5)");
    const bool playKey=w>=520.f;
    const float playWidth=34.f+ImGui::CalcTextSize(playLabel).x+(playKey ? 33.f : 0.f);
    const bool f5=!io.WantTextInput && !io.KeyAlt && !io.KeyShift && !io.KeyCtrl && !io.KeySuper &&
        !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup) && ImGui::IsKeyPressed(ImGuiKey_F5,false);
    const auto& tree = m_forgeLayout.hierarchy;
    const float tab = w < 630.f ? 0.f : w < 950.f ? 115.f :
        tree.size().x > 0 ? tree.size().x : 197.f;
    const float width = w-tab-36.f-playWidth;
    const bool tiny = width < 625.f;
    const float btn = width < 498.f ? 26.f : 32.f;
    const bool condensed=width < 421.f;
    const bool narrow=width < 290.f;
    ImGui::SetNextWindowPos({6,2});
    ImGui::SetNextWindowSize({std::max(1.f,w-12.f),39.f});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {4,3});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 6);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {3,3});
    ImGui::Begin("##forgeSceneTools",nullptr,ImGuiWindowFlags_NoDecoration |
        ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNavFocus);
    auto* ink = ImGui::GetWindowDrawList();
    const auto dlGold = st::u32(st::forge::accent);
    if (tab > 0)
    {
        const auto start = ImGui::GetCursorScreenPos();
        const auto title = std::string(w < 950 ? "" : "Level   ")+m_index.entry.name;
        if (ImGui::InvisibleButton("##levelTab",{tab-8,32})) ImGui::OpenPopup("##levelOptions");
        const auto end = ImGui::GetItemRectMax();
        ink->AddRectFilled(start,end,st::u32(ImGui::IsItemHovered() ? 0x203561 : 0x122244),5.f);
        DrawSceneIcon(ink,{start.x+7,start.y+6},1,st::u32(0xB7C9FF),27);
        ink->PushClipRect(start,{end.x-15,end.y},true);
        ink->AddText({start.x+33,start.y+(32-ImGui::GetTextLineHeight())*.5f},st::u32(st::forge::text),title.c_str());
        ink->PopClipRect();
        ink->AddTriangleFilled({end.x-14,start.y+14},{end.x-6,start.y+14},{end.x-10,start.y+18},st::u32(st::forge::muted));
        if (ImGui::BeginPopup("##levelOptions"))
        {
            ImGui::Text("%s   #%d",m_index.entry.name.c_str(),m_eo.record);
            ImGui::TextDisabled("%d %s",int(m_psw->aploAll.size()),EnvText("objecten","objects"));
            ImGui::Separator();
            ImGui::MenuItem(EnvText("Scèneboom","Scene tree"),nullptr,&m_sceneTree);
            ImGui::MenuItem("Inspector", nullptr, &m_overlayInspector);
            if (ImGui::MenuItem(EnvText("Inventaris","Inventory"),"N",m_fDockOpen && m_tabCur==6))
            { m_fDockOpen = !m_fDockOpen || m_tabCur!=6; if(m_fDockOpen) m_tab=6; }
            if (ImGui::MenuItem(EnvText("Indeling herstellen","Reset layout")))
            { m_overlayInspector=m_sceneTree=m_fDockOpen=true; m_tab=6; m_inventoryShare=.409f; }
            ImGui::EndPopup();
        }
    }
    ImGui::PushStyleColor(ImGuiCol_Button,st::vec(st::forge::panel));
    ImGui::PushStyleColor(ImGuiCol_Border,st::vec(st::forge::line,0));
    const auto icon = [&](int id, bool active, const std::string& tip, const char* label = "") {
        if (id || tab > 0) ImGui::SameLine();
        if (active) ImGui::PushStyleColor(ImGuiCol_Button,st::vec(0x31291F));
        const auto origin = ImGui::GetCursorScreenPos();
        ImGui::PushID(id);
        const bool pressed = ImGui::Button("##action", {btn + (*label ? ImGui::CalcTextSize(label).x+7 : 0),32});
        ImGui::PopID();
        if (active) ImGui::PopStyleColor();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s",tip.c_str());
        if (active) ink->AddRect(origin,ImGui::GetItemRectMax(),dlGold,5.f,0,1.1f);
        const auto c = active ? dlGold : ImGui::GetColorU32(ImGuiCol_Text);
        DrawSceneIcon(ink,{origin.x+(btn-20)*.5f,origin.y+6},1.f,c,id);
        if (*label) ink->AddText({origin.x+btn-1,origin.y+(32-ImGui::GetTextLineHeight())*.5f},c,label);
        return pressed;
    };
    const auto divider = [&](){
        if (tiny) return;
        ImGui::SameLine();
        const auto a=ImGui::GetCursorScreenPos();
        ink->AddLine({a.x+4,a.y+4},{a.x+4,a.y+28},st::u32(st::forge::line));
        ImGui::Dummy({8,32});
    };
    const char* labels[] = {T("Select"),T("Move"),T("Rotate"),T("Scale")};
    const char* keys[] = {"Q","W","E","R"};
    for (int i=0;i<4;i++)
        if (icon(i, i ? m_tool == 1 && m_gizmo == i-1 : m_tool == 0, std::string(labels[i])+"  ("+keys[i]+")"))
        { m_tool = i ? 1 : 0; if (i) m_gizmo = i-1; }
    divider();
    if (icon(25,m_fGridSnap,T("Grid snap"))) { m_fGridSnap = !m_fGridSnap; SaveViewState(); }
    if (!tiny)
    {
        ImGui::SameLine();
        ImGui::SetNextItemWidth(86);
        ImGui::SetCursorPosY(ImGui::GetCursorPosY()+4.f);
        const auto meters = [](float cm){ return Fmt("%g m",cm*.01f); };
        ImGui::PopStyleColor(2);
        if (ImGui::BeginCombo("##gridSpacing",meters(m_gridSize).c_str()))
        {
            for (float cm : {1.f,2.f,4.f,5.f,8.f,10.f,16.f,25.f,32.f,50.f,64.f,100.f,128.f,200.f,256.f,512.f,1024.f})
                if (ImGui::Selectable(meters(cm).c_str(),cm==m_gridSize))
                { m_gridSize=cm; m_fGridSnap=true; SaveViewState(); }
            ImGui::EndCombo();
        }
        ImGui::PushStyleColor(ImGuiCol_Button,st::vec(st::forge::panel));
        ImGui::PushStyleColor(ImGuiCol_Border,st::vec(st::forge::line,0));
    }
    divider();
    const char* skyLabel=EnvText("Lucht","Sky");
    const char* fogLabel=EnvText("Mist","Fog");
    float labelled = 18 * 35.f + 175.f + ImGui::CalcTextSize(skyLabel).x + ImGui::CalcTextSize(fogLabel).x;
    for (const char* text : {EnvText("Inventaris","Inventory"),T("Prefabs"),T("Guards"),T("Lights"),T("Water")})
        labelled += 6 + ImGui::CalcTextSize(text).x;
    auto panel = [&](int id,const char* name,int tab,int area=-1) {
        const bool active = m_fDockOpen && m_tabCur == tab && (tab != 6 || (area < 0 ? m_paletteArea != GA_Guards : m_paletteArea == area));
        if (icon(id,active,id == 4 ? std::string(name)+"  (N)" : std::string(name),width >= labelled ? name : ""))
        {
            m_fDockOpen = !active || tab!=6;
            if(active && tab!=6) m_tab=6;
            if (!active)
            {
                m_tab = tab;
                if (tab == 6) { m_paletteArea = area; m_paletteAdvanced = false; m_filterCreate[0] = 0; }
            }
        }
    };
    panel(4,EnvText("Inventaris","Inventory"),6);
    if (!condensed)
    {
        panel(13,T("Prefabs"),15);
        panel(5,T("Guards"),6,GA_Guards);
        panel(6,T("Lights"),12);
        panel(7,T("Water"),14);
        panel(23,skyLabel,16);
        panel(24,fogLabel,17);
    }
    else
    {
        if (!narrow) panel(7,T("Water"),14);
        if (icon(17,false,EnvText("Meer gereedschap","More tools"))) ImGui::OpenPopup("##extraTools");
        if (ImGui::BeginPopup("##extraTools"))
        {
            const auto open=[&](const char* text,int number,int area=-1) {
                if (!ImGui::MenuItem(text)) return;
                m_fDockOpen=true;
                m_tab=number;
                if (number==6) { m_paletteArea=area; m_paletteAdvanced=false; m_filterCreate[0]=0; }
            };
            open(T("Prefabs"),15); open(T("Guards"),6,GA_Guards); open(T("Lights"),12);
            if (narrow) open(T("Water"),14);
            open(skyLabel,16); open(fogLabel,17);
            ImGui::EndPopup();
        }
    }
    divider();
    if (width >= 790.f && icon(26,tree.size().x>0,EnvText("Scèneboom","Scene tree"))) m_sceneTree=!m_sceneTree;
    if (w >= 675.f && icon(8,m_forgeLayout.inspector.size().x>0,T("Toggle properties"))) {
        if (m_fDockOpen && (m_tabCur==12 || m_tabCur==14 || m_tabCur==16 || m_tabCur==17))
        { m_tab=6; m_overlayInspector=true; }
        else m_overlayInspector = !m_overlayInspector;
    }
    if ((width>=235.f || !narrow) && icon(9,m_sceneMarkers != SceneMarkers::None && m_sceneMarkers != SceneMarkers::Selection,T("Markers")))
        ImGui::OpenPopup("##sceneMarkers");
    ImGui::PopStyleColor(2);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,{8,8});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,{10,9});
    ImGui::SetNextWindowSizeConstraints({192.f,0.f},{420.f,std::max(80.f,ImGui::GetIO().DisplaySize.y-18.f)});
    if (ImGui::BeginPopup("##sceneMarkers"))
    {
        const auto choice = [&](SceneMarkers mode, const char* text, int glyph) {
            const std::string label = std::string("       ") + text;
            const bool active = m_sceneMarkers == mode;
            if (ImGui::MenuItem(label.c_str(),nullptr,active)) m_sceneMarkers = mode;
            const auto lo = ImGui::GetItemRectMin();
            const auto hi = ImGui::GetItemRectMax();
            SceneMarkerIcon(ImGui::GetWindowDrawList(),{lo.x+9,(lo.y+hi.y)*.5f-7.5f},.75f,
                            st::u32(active ? st::forge::accent : 0xAFB9D2),glyph);
        };
        ImGui::TextDisabled("%s",T("Markers"));
        choice(SceneMarkers::None,T("Hide markers"),27);
        choice(SceneMarkers::Selection,T("Selected only"),0);
        choice(SceneMarkers::Auto,T("Follow active tool"),17);
        ImGui::Separator();
        choice(SceneMarkers::Lights,T("Lights"),6);
        choice(SceneMarkers::Guards,T("Guards and AI"),5);
        choice(SceneMarkers::Triggers,T("Triggers / volumes"),23);
        choice(SceneMarkers::Sound,T("Sound"),24);
        choice(SceneMarkers::Water,T("Water"),7);
        choice(SceneMarkers::Runtime,EnvText("Laadpunten","Load points"),9);
        EdTip(EnvText("Het spel kan hier objecten laden.\nWijs een markering aan voor de naam.",
                      "The game can load objects here.\nHover over a marker to see its name."));
        ImGui::Separator();
        choice(SceneMarkers::All,T("All nearby"),9);
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar(2);
    if (width >= 790.f)
    {
        ImGui::BeginDisabled(!m_plSel);
        if (icon(10,false,T("Focus selection (F)"))) FrameSelected();
        ImGui::EndDisabled();
        const auto places=PlacesOfSelection();
        const bool duplicate=EDFEAT_STRUCT && !StudioPreviewActive() && !places.empty() &&
            places.size()==m_asel.size() && std::all_of(places.begin(),places.end(),[](const PLACE& p) {
                return p.iobjrec>=0;
            });
        const bool remove=!StudioPreviewActive() && TreeCanDelete();
        ImGui::BeginDisabled(!duplicate);
        if (icon(11,false,duplicate ? T("Duplicate selection (Ctrl+D)") :
            EnvText("Selecteer afzonderlijke plaatsingen om te dupliceren.",
                    "Select independent placements to duplicate."))) DuplicateSelection();
        ImGui::EndDisabled();
        ImGui::BeginDisabled(!remove);
        if (icon(12,false,remove ? std::string(T("Delete"))+"  (Del)" :
            EnvText("Selecteer een verwijderbare plaatsing in de Inspector.",
                    "Select a removable placement in the Inspector."))) DeleteSelection();
        ImGui::EndDisabled();
    }
    const float endOfTools=ImGui::GetItemRectMax().x;
    ImGui::SameLine();
    ImGui::SetCursorScreenPos({w-11.f-playWidth,5.f});
    // Inspector changes land on deactivation, after this toolbar is drawn.
    // The Play button itself may capture the pointer, hence the separate
    // keyboard gate instead of disabling an already-pressed button.
    const bool canPlay=!StudioPreviewActive();
    const bool keyReady=canPlay && !ImGui::IsAnyItemActive() && !io.MouseDown[ImGuiMouseButton_Left];
    if (f5 && !keyReady)
    {
        Status(EnvText("Rond de wijziging af en druk opnieuw op F5.",
                       "Finish the edit, then press F5 again."));
        if (m_fScripted)
            std::printf("editor: F5 blocked inspector=%d preview=%d active=%d\n",
                        int(m_detailPreviewFrame>=0),int(!canPlay),int(ImGui::IsAnyItemActive()));
    }
    const bool play=DrawSdkPlayButton(playLabel,playTip,playWidth,playKey,canPlay);
    if (m_fScripted)
    {
        const auto a=ImGui::GetItemRectMin(), b=ImGui::GetItemRectMax();
        m_sceneTestPoints["play"]={(a.x+b.x)*.5f,(a.y+b.y)*.5f};
        if (endOfTools>a.x || b.x>w-6.f)
            std::printf("editor: play overlap window %.0f end %.0f button %.0f..%.0f\n",w,endOfTools,a.x,b.x);
    }
    ImGui::End();
    ImGui::PopStyleVar(3);

    // Dock handle stays out of the picture and never intercepts world clicks.
    if (m_fDockOpen && m_tabCur==6 && view.size().x>0 && m_forgeLayout.tools.min.y>view.max.y)
    {
        const auto& dock = m_forgeLayout.tools;
        ImGui::SetNextWindowPos({dock.min.x,view.max.y});
        ImGui::SetNextWindowSize({dock.size().x,6});
        ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize,{1,1});
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,{0,0});
        ImGui::Begin("##resizeInventory",nullptr,ImGuiWindowFlags_NoDecoration|ImGuiWindowFlags_NoBackground|
            ImGuiWindowFlags_NoMove|ImGuiWindowFlags_NoSavedSettings|ImGuiWindowFlags_NoNavFocus);
        ImGui::InvisibleButton("##split",{dock.size().x,6});
        const bool over=ImGui::IsItemHovered()||ImGui::IsItemActive();
        if (over) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
        if (ImGui::IsItemActive())
            m_inventoryShare=std::clamp((dock.max.y-ImGui::GetIO().MousePos.y)/std::max(1.f,dock.max.y-view.min.y),.2f,.6f);
        if (ImGui::IsItemHovered()&&ImGui::IsMouseDoubleClicked(0)) m_inventoryShare=.409f;
        const float x=(dock.min.x+dock.max.x)*.5f;
        ImGui::GetWindowDrawList()->AddLine({x-27,view.max.y+3},{x+27,view.max.y+3},
            st::u32(over?st::forge::accent:0x394765),2);
        ImGui::End();
        ImGui::PopStyleVar(2);
    }
    // Project the real Z-up basis. The axis labels follow orbit, pitch and roll.
    if (!m_top.active && view.size().x>280.f && view.size().y>170.f)
    {
        const auto origin=ImVec2(view.max.x-52,view.min.y+45);
        const auto transform=m_cam.MatWorldToClip(g_display.rAspectPicture);
        auto* dl=ImGui::GetBackgroundDrawList();
        const ImU32 colors[]={st::u32(0xFF665A),st::u32(0x62E384),st::u32(0x5FA8FF)};
        const char* names[]={"X","Y","Z"};
        dl->AddCircleFilled(origin,41,IM_COL32(6,11,26,80),40);
        for (int i=0;i<3;i++)
        {
            const float dx=transform[i].x*view.size().x, dy=-transform[i].y*view.size().y;
            const float len=std::hypot(dx,dy);
            if(len<.08f*view.size().y) continue;
            const float u=dx/len,v=dy/len;
            bool overlaps = false;
            for (int j=0; j<3; ++j)
            {
                if (i==j) continue;
                const float x=transform[j].x*view.size().x, y=-transform[j].y*view.size().y;
                const float other=std::hypot(x,y);
                if ((other>len || (other==len && j<i)) && x*u+y*v>other*.88f)
                    overlaps=true;
            }
            if (overlaps) continue;
            const auto pt=[&](float a,float b=0.f){return ImVec2(origin.x+u*a-v*b,origin.y+v*a+u*b);};
            dl->AddLine(origin,pt(20),colors[i],2.f);
            dl->AddTriangleFilled(pt(26),pt(17,-4),pt(17,4),colors[i]);
            const auto label=pt(33);
            dl->AddText({label.x-4,label.y-ImGui::GetTextLineHeight()*.5f},colors[i],names[i]);
        }
    }
    const bool requested=(canPlay && play) || (keyReady && f5);
    if (m_fScripted && requested)
        std::printf("editor: play dispatched key=%d preview=%d revision=%llu\n",int(f5),int(!canPlay),
                    static_cast<unsigned long long>(m_proj.revision()));
    return requested;
}
#endif
