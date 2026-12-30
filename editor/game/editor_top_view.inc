// Editing in plan view. All coordinates remain in the native level's centimetres.
// This file is included in namespace edimpl by the Sly 3 editor shell.
float CEditor::TopScale() const
{
    return -m_cam.fovY / std::max(m_forgeLayout.viewport.size().y,1.f);
}

void CEditor::FitTopView()
{
    const auto size = m_forgeLayout.viewport.size();
    if (size.x < 4 || size.y < 4) return;
    const float h = std::max(.45f,1.f - 90.f/size.y);
    const float w = std::max(.45f,1.f - 54.f/size.x);
    const float span = std::max(m_top.extent.y/h,m_top.extent.x/(std::max(g_display.rAspectPicture,.1f)*w));
    m_cam.fovY = -std::clamp(span,800.f,2000000.f);
    m_cam.pos = {m_top.center,m_top.ceiling};
    m_top.fit = true;
}

void CEditor::SetTopView(bool active, bool fit)
{
    if (!m_fLibraryRun) return;
    if (active && (m_forgeLayout.viewport.size().y < 4 || m_forgeLayout.viewport.size().x < 4))
    {
        m_top.pending=true;
        return;
    }
    m_top.pending=false;
    if (m_top.active==active)
    {
        if (active && fit) FitTopView();
        return;
    }
    if (m_axisDrag>=0 || m_paletteDrag>=0 || m_prefabDrag>=0 || m_fPilotMoved) return;
    m_scenePress=m_sceneOpen=m_fLibraryFlying=m_fClickPending=m_fBoxDrag=false;
    if (!active)
    {
        m_cam=m_top.previous;
        if (m_top.hidTree) m_sceneTree=true;
        if (m_top.hidInventory && !m_fDockOpen && (m_tab ? m_tab : m_tabCur)==6)
            m_fDockOpen=true;
        m_top={};
        Status(EnvText("3D-weergave hersteld","Restored 3D view"));
        return;
    }
    if (m_fLookThrough)
    {
        m_cam=m_camBeforeLook;
        m_fLookThrough=m_fPilot=false;
    }
    // Never use world origins or a fixed mesh count as the size of the map.
    // The collision mesh excludes distant scenery, the sky and dormant actors.
    glm::vec3 hit,lo(1e30f),hi(-1e30f);
    if (!m_fPhysReady) FSnapDown(m_cam.pos,hit);
    auto include = [&](const glm::vec3& p) {
        if (!std::isfinite(glm::dot(p,p))) return;
        lo=glm::min(lo,p); hi=glm::max(hi,p);
    };
    for (const auto* surface:m_apsoeLevel)
        for (const auto& p:surface->geomWorld.apos) include(p);
    if (lo.x>=hi.x || lo.y>=hi.y)
        for (const auto& set:m_scene.aglobset)
            if (set.fTransform && set.fBounds && set.sBoundsRadius>0.f && set.sBoundsRadius<100000.f)
            {
                include(set.posBounds-glm::vec3(set.sBoundsRadius));
                include(set.posBounds+glm::vec3(set.sBoundsRadius));
            }
    if (lo.x>=hi.x || lo.y>=hi.y)
    {
        Status(EnvText("Geen kaartgeometrie in deze scène.","This scene has no map geometry."));
        return;
    }
    m_top.previous=m_cam;
    m_top.active=true;
    // Let the map use the height previously taken by the inventory. Keep
    // active water, lighting and other tools visible. N reopens the shelf.
    m_top.hidInventory=m_fDockOpen && (m_tab ? m_tab : m_tabCur)==6;
    if (m_top.hidInventory) m_fDockOpen=false;
    m_top.hidTree=m_sceneTree && ImGui::GetIO().DisplaySize.x<1160.f;
    if (m_top.hidTree) m_sceneTree=false;
    m_top.center=glm::vec2((lo+hi)*.5f);
    m_top.extent=glm::vec2(hi-lo);
    m_top.ceiling=hi.z+2500.f;
    m_top.bottom=lo.z-2500.f;
    m_cam=CAMERA{};
    m_cam.fMat=true;
    m_cam.mat=glm::mat3(glm::vec3(0,0,-1),glm::vec3(-1,0,0),glm::vec3(0,1,0));
    m_cam.sNear=1.f;
    m_cam.sFar=m_top.ceiling-m_top.bottom;
    m_cam.rMRDAdjust=96.f;
    FitTopView();
    if (m_fScripted) std::printf("editor: top bounds %.1f %.1f %.1f / %.1f %.1f %.1f (%zu collision sets)\n",
        lo.x,lo.y,lo.z,hi.x,hi.y,hi.z,m_apsoeLevel.size());
    Status(EnvText("Wiel zoomt  ·  Rechts slepen verschuift  ·  Alt + wiel wisselt laag  ·  N inventaris",
                   "Wheel to zoom  ·  Right-drag to pan  ·  Alt + wheel for layers  ·  N inventory"));
}

void CEditor::FrameTopSelection()
{
    glm::vec3 lo(1e30f),hi(-1e30f);
    for (auto* object:m_asel)
        if (TreeCanFrame(object) && !FHidden(object))
        {
            const auto p=PosWorld(object);
            lo=glm::min(lo,p);
            hi=glm::max(hi,p);
        }
    if (lo.x>hi.x && TreeCanFrame(m_plSel) && !FHidden(m_plSel))
        lo=hi=PosWorld(m_plSel);
    if (lo.x>hi.x)
    {
        if (!m_plSel) { FitTopView(); return; }
        Status(EnvText("De selectie bevat geen zichtbare plaatsing.","The selection has no visible placement."));
        return;
    }
    m_top.fit=false;
    const auto delta=hi-lo;
    m_cam.pos={glm::vec2((lo+hi)*.5f),std::max(m_cam.pos.z,hi.z+300.f)};
    m_cam.fovY=-std::max(2200.f,1.35f*std::max(delta.y,delta.x/std::max(.1f,g_display.rAspectPicture)));
}

void CEditor::TopZoom(float wheel, ImVec2 at)
{
    const glm::vec3 before=RayOrigin(at.x,at.y);
    m_top.fit=false;
    const float widest=std::max(m_top.extent.x,m_top.extent.y)*5.f;
    m_cam.fovY=-std::clamp(-m_cam.fovY*std::pow(.8f,wheel),180.f,std::max(5000.f,widest));
    m_cam.pos+=before-RayOrigin(at.x,at.y);
}

// A new segment begins just inside each hit. Native flag 1 ignores the
// segment already containing its origin, including a bridge's solid deck.
std::vector<float> CEditor::TopSurfaces(ImVec2 at)
{
    glm::vec3 from=RayOrigin(at.x,at.y),to=from,hit;
    from.z=m_top.ceiling-m_cam.sNear;
    to.z=m_top.bottom;
    if (!m_fPhysReady) FSnapDown(from,hit);
    std::vector<float> heights;
    for (int i=0;i<32 && from.z>to.z+1.f;++i)
    {
        LSG seg{};
        if (!PsoeHitTestLineObjects(1,from,to,m_apsoeLevel,&seg) || !(seg.t0>0.f && seg.t0<=1.f)) break;
        const float z=from.z+(to.z-from.z)*seg.t0;
        if (heights.empty() || heights.back()-z>25.f) heights.push_back(z);
        from.z=z-1.f;
    }
    return heights;
}

bool CEditor::TopLayer(ImVec2 at,int direction)
{
    if (direction==0)
    {
        m_cam.pos.z=m_top.ceiling;
        return true;
    }
    auto levels=TopSurfaces(at);
    const auto it=std::find_if(levels.begin(),levels.end(),[&](float z){return z<m_cam.pos.z-m_cam.sNear;});
    const int next=int(it-levels.begin())+direction;
    if (next<=0) return TopLayer(at,0);
    if (next>=int(levels.size()))
    {
        Status(EnvText("Geen lagere laag onder deze plek.","No lower surface at this point."));
        return false;
    }
    m_top.fit=false;
    m_cam.pos.z=(levels[next-1]+levels[next])*.5f;
    Status(Fmt(EnvText("Onder %.1f m  ·  Gekozen oppervlak %.1f m  ·  Home toont alles",
                       "Below %.1f m  ·  Selected surface %.1f m  ·  Home shows all"),
               m_cam.pos.z*.01f,levels[next]*.01f));
    return true;
}

void CEditor::TopInput(float dt,bool overView,bool pan)
{
    auto& io=ImGui::GetIO();
    const auto& view=m_forgeLayout.viewport;
    if (io.AppFocusLost) return;
    if (overView && !pan && io.MouseWheel!=0.f)
    {
        if (io.KeyAlt) TopLayer(io.MousePos,io.MouseWheel>0.f ? -1 : 1);
        else TopZoom(io.MouseWheel,io.MousePos);
    }
    const auto size=view.size();
    if (pan || (overView && ImGui::IsMouseDragging(ImGuiMouseButton_Middle)))
    {
        m_top.fit=false;
        m_cam.pos.x+=io.MouseDelta.x*m_cam.fovY*g_display.rAspectPicture/std::max(1.f,size.x);
        m_cam.pos.y+=io.MouseDelta.y*TopScale();
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
    }
    if (m_treeKeys || io.WantCaptureKeyboard || io.WantTextInput || io.KeyCtrl || io.KeySuper ||
        ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup)) return;
    auto down=[&](ImGuiKey a,ImGuiKey b){return ImGui::IsKeyDown(a) || (pan && ImGui::IsKeyDown(b));};
    const float dx=float(down(ImGuiKey_RightArrow,ImGuiKey_D))-float(down(ImGuiKey_LeftArrow,ImGuiKey_A));
    const float dy=float(down(ImGuiKey_UpArrow,ImGuiKey_W))-float(down(ImGuiKey_DownArrow,ImGuiKey_S));
    if (dx||dy)
    {
        m_top.fit=false;
        m_cam.pos+=glm::vec3(dx,dy,0.f)*(-m_cam.fovY*dt*(io.KeyShift ? 1.65f : .52f));
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Home,false)) FitTopView();
    const ImVec2 at=overView ? io.MousePos : ImVec2((view.min.x+view.max.x)*.5f,(view.min.y+view.max.y)*.5f);
    if (ImGui::IsKeyPressed(ImGuiKey_PageUp,false)) TopLayer(at,-1);
    if (ImGui::IsKeyPressed(ImGuiKey_PageDown,false)) TopLayer(at,1);
}

void CEditor::DrawTopToolbar()
{
    const auto& view=m_forgeLayout.viewport;
    const auto size=view.size();
    if (size.x<56.f || size.y<44.f) return;
    const bool cut=m_cam.pos.z<m_top.ceiling-.5f;
    const auto height=Fmt("%.1f m",m_cam.pos.z*.01f);
    const auto layer=cut ? height.c_str() : EnvText("Alle lagen","All layers");
    const auto fit=EnvText("Hele kaart","Fit map");
    const auto back=EnvText("Terug naar 3D","Back to 3D");
    const auto title=EnvText("Bovenaanzicht","Top view");
    auto width=[](const char* label){return ImGui::CalcTextSize(label).x+18.f;};
    const float room=size.x-14.f;
    const float full=width(title)+width(fit)+width(layer)+width(back)+24.f;
    const bool wide=room>=full;
    const char* restore=wide ? back : "3D";
    const char* overview=room>=width(restore)+width(layer)+width(fit)+22.f ? fit : EnvText("Pas","Fit");
    const bool levels=room>=width(restore)+width(overview)+width(layer)+22.f;
    const bool canFit=room>=width(restore)+width(overview)+14.f;
    const float total=wide ? full : width(restore)+(canFit ? width(overview)+4.f : 0)+(levels ? width(layer)+4.f : 0)+8.f;
    ImGui::SetNextWindowPos({view.min.x+7.f,view.min.y+5.f});
    ImGui::SetNextWindowSize({std::min(room,total),32.f});
    ImGui::SetNextWindowBgAlpha(.97f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg,IM_COL32(13,23,43,255));
    ImGui::PushStyleColor(ImGuiCol_Button,IM_COL32(40,57,90,255));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered,IM_COL32(66,86,138,255));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive,IM_COL32(91,104,181,255));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,{4,4});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize,{1,1});
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,{4,0});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding,7.f);
    ImGui::Begin("##TopMapControls",nullptr,ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav);
    auto button=[&](const char* label,const char* key,const char* tip) {
        ImGui::PushID(key);
        const bool pressed=ImGui::Button(label,{width(label),24.f});
        if (m_fScripted)
        {
            const auto a=ImGui::GetItemRectMin(), b=ImGui::GetItemRectMax();
            m_sceneTestPoints[key]={(a.x+b.x)*.5f,(a.y+b.y)*.5f};
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s",tip);
        ImGui::PopID();
        return pressed;
    };
    if (wide)
    {
        ImGui::Dummy({width(title),24});
        const auto start=ImGui::GetItemRectMin();
        ImGui::GetWindowDrawList()->AddText({start.x+7.f,start.y+4.f},IM_COL32(255,209,108,255),title);
        ImGui::SameLine();
    }
    const bool quit=button(restore,"top-back",EnvText("Vorige 3D-camera herstellen  ·  Num 7","Restore the previous 3D camera  ·  Num 7"));
    if (canFit)
    {
        ImGui::SameLine();
        if (button(overview,"top-fit",EnvText("Alle lagen tonen en de kaart passend maken  ·  Home",
                                               "Show every layer and fit the map  ·  Home"))) FitTopView();
    }
    if (levels)
    {
        ImGui::SameLine();
        if (button(layer,"top-layers",EnvText("Kies een oppervlak in het midden. Gebruik Alt + wiel op de kaart.",
                                               "Choose a surface at the centre. Use Alt + wheel over the map.")))
            ImGui::OpenPopup("##TopLayers");
        if (ImGui::BeginPopup("##TopLayers"))
        {
            const ImVec2 center((view.min.x+view.max.x)*.5f,(view.min.y+view.max.y)*.5f);
            auto surfaces=TopSurfaces(center);
            if (ImGui::MenuItem(EnvText("Alle lagen","All layers"),nullptr,!cut)) TopLayer(center,0);
            ImGui::Separator();
            ImGui::TextDisabled("%s",EnvText("Oppervlak in het midden","Surface at centre"));
            if (surfaces.empty()) ImGui::TextDisabled("%s",EnvText("Geen raakpunt","No hit"));
            for (int i=0;i<int(surfaces.size());++i)
            {
                const auto text=Fmt(EnvText("Laag %d   %.2f m","Layer %d   %.2f m"),i+1,surfaces[i]*.01f);
                const bool shown=surfaces[i]<m_cam.pos.z && (!i || surfaces[i-1]>=m_cam.pos.z);
                if (ImGui::MenuItem(text.c_str(),nullptr,shown))
                {
                    if (!i) TopLayer(center,0);
                    else {m_top.fit=false; m_cam.pos.z=(surfaces[i-1]+surfaces[i])*.5f;}
                }
            }
            ImGui::Separator();
            ImGui::TextDisabled("%s",EnvText("Alt + wiel op de kaart","Alt + wheel on map"));
            ImGui::EndPopup();
        }
    }
    ImGui::End();
    ImGui::PopStyleVar(4);
    ImGui::PopStyleColor(4);
    if (quit) SetTopView(false);
}

void CEditor::DrawTopScale()
{
    const auto& view=m_forgeLayout.viewport;
    const auto size=view.size();
    if (m_fDockOpen && m_tabCur==14 && m_atmosphere.water)
    {
        // Project lightweight, editable water footprints. The in-game
        // atmosphere shader reconstructs perspective rays and is off here.
        auto* dl=ImGui::GetBackgroundDrawList();
        const auto drawArea=[&](glm::vec3 center,glm::vec2 half) {
            ImVec2 a,b;
            if (!FProject(center+glm::vec3(-half.x,half.y,0.f),a) ||
                !FProject(center+glm::vec3(half.x,-half.y,0.f),b)) return;
            dl->AddRectFilled(a,b,IM_COL32(56,188,234,32));
            dl->AddRect(a,b,IM_COL32(95,213,250,214),2.f,0,1.5f);
        };
        if (m_atmosphere.waterAreas.empty()) drawArea(m_atmosphere.waterCenter,m_atmosphere.waterHalfSize);
        else for (const auto& area:m_atmosphere.waterAreas) drawArea(area.center,area.halfSize);
    }
    if (size.x<220.f || size.y<100.f) return;
    const float units=-m_cam.fovY*g_display.rAspectPicture/size.x;
    const float standard=std::pow(10.f,std::floor(std::log10(units*102.f)));
    const float ratio=units*102.f/standard;
    const float unitsBar=standard*(ratio>=5 ? 5 : ratio>=2 ? 2 : 1);
    const auto label=unitsBar<100.f ? Fmt("%.0f cm",unitsBar) : Fmt("%.0f m",unitsBar*.01f);
    const float span=unitsBar/units, text=ImGui::CalcTextSize(label.c_str()).x;
    const ImVec2 b(view.max.x-8,view.max.y-7),a(b.x-std::max(span,text)-20,b.y-30);
    auto* dl=ImGui::GetBackgroundDrawList();
    const auto color=IM_COL32(233,240,255,255);
    dl->AddRectFilled(a,b,IM_COL32(13,23,43,229),5.f);
    dl->AddText({(a.x+b.x-text)*.5f,a.y+2.f},color,label.c_str());
    const float x=(a.x+b.x-span)*.5f,y=b.y-6;
    dl->AddLine({x,y},{x+span,y},color,1.5f);
    for (float end : {x,x+span}) dl->AddLine({end,y-4},{end,y+1},color,1.5f);
}

// Private editor-do probes use the same camera, collision and input paths.
bool CEditor::TopScript(const SCRIPTCMD& c)
{
    if (c.verb=="top" || c.verb=="top-fit" || c.verb=="perspective")
    {
        SetTopView(c.verb!="perspective",c.verb=="top-fit");
        return true;
    }
    if (c.verb=="projection")
    {
        std::printf("editor: projection %s eye %.2f %.2f %.2f yaw %.2f pitch %.2f field %.2f selection %d\n",
            m_top.active?"top":"perspective",m_cam.pos.x,m_cam.pos.y,m_cam.pos.z,m_cam.yaw,m_cam.pitch,m_cam.fovY,
            m_plSel ? int(m_plSel->oid) : -1);
        return true;
    }
    if (!m_top.active || c.verb.rfind("top-",0)!=0) return false;
    float x=.5f,y=.5f,n=1.f;
    if (!c.arg.empty()) std::sscanf(c.arg.c_str(),"%f,%f,%f",&x,&y,&n);
    if (!(x>=0 && x<=1 && y>=0 && y<=1 && std::isfinite(n))) return false;
    const auto& view=m_forgeLayout.viewport;
    const auto toPixel=[&](float u,float v){return ImVec2(view.min.x+view.size().x*u,view.min.y+view.size().y*v);};
    const auto p=toPixel(x,y);
    const auto probe=[&](ImVec2 at) {
        const auto heights=TopSurfaces(at);
        glm::vec3 hit{};
        const bool ok=AimPlacement(at.x,at.y,hit);
        auto world=RayOrigin(at.x,at.y);
        world.z=ok?hit.z:m_top.bottom;
        ImVec2 check{};
        const bool visible=FProject(world,check);
        std::printf("editor: top-probe %.3f %.3f hit %d at %.2f %.2f %.2f ray %.2f %.2f error %.4f layers",
            (at.x-view.min.x)/view.size().x,(at.y-view.min.y)/view.size().y,int(ok),hit.x,hit.y,hit.z,world.x,world.y,
            visible?std::hypot(check.x-at.x,check.y-at.y):-1.f);
        for (auto z:heights) std::printf(" %.2f",z);
        std::printf("\n");
    };
    if (c.verb=="top-probe") probe(p);
    else if (c.verb=="top-layer") { TopLayer(p,n>0?1:n<0?-1:0); probe(p); }
    else if (c.verb=="top-zoom") { TopZoom(std::clamp(n,-25.f,25.f),p); probe(p); }
    else if (c.verb=="top-pan" || c.verb=="top-click")
    {
        const bool drag=c.verb=="top-pan";
        m_gesture={1,false,drag?toPixel(.5f,.5f):p,p,drag};
        m_waitScript=12;
    }
    else if (c.verb=="top-survey")
    {
        int hits=0,multiple=0;
        for (int j=2;j<19;++j) for (int i=1;i<20;++i)
        {
            const auto at=toPixel(i*.05f,j*.05f);
            const auto heights=TopSurfaces(at);
            if (!heights.empty()) ++hits;
            if (heights.size()>1 && heights[0]-heights[1]>160.f && ++multiple<=8) probe(at);
        }
        std::printf("editor: top-survey valid %d multi %d\n",hits,multiple);
    }
    else return false;
    return true;
}
