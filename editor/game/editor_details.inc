// Inline details for SlyForge. All edits go through the level recorder.
namespace details
{
bool icon(int id, const char* tooltip, bool active = false)
{
    const float h = std::max(21.f, ImGui::GetFrameHeight());
    if (active) ImGui::PushStyleColor(ImGuiCol_Button, st::vec(st::forge::accentHover,.42f));
    ImGui::PushID(id);
    const bool clicked = ImGui::Button("##action", {h,h});
    ImGui::PopID();
    if (active) ImGui::PopStyleColor();
    const auto min = ImGui::GetItemRectMin();
    DrawSceneIcon(ImGui::GetWindowDrawList(), {min.x+3,min.y+3}, (h-6)/20, ImGui::GetColorU32(ImGuiCol_Text), id);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s",tooltip);
    return clicked;
}

// A stable section ID keeps the expanded state independent of the selected language.
// The title, icon and disclosure arrow share one keyboard-accessible hit area.
bool section(const char* id,const char* text,int symbol,bool expanded=true)
{
    const float h=std::max(ImGui::GetFrameHeight()+5.f,ImGui::GetFontSize()*1.9f);
    const float w=ImGui::GetContentRegionAvail().x;
    const auto key=ImGui::GetID(id);
    auto* storage=ImGui::GetStateStorage();
    bool open=storage->GetBool(key,expanded);
    const auto a=ImGui::GetCursorScreenPos();
    ImGui::PushStyleColor(ImGuiCol_Button,st::vec(0x121B31));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered,st::vec(0x1B2C4E));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive,st::vec(0x182C63));
    if (ImGui::Button(id,{-1,h})) storage->SetBool(key,open=!open);
    ImGui::PopStyleColor(3);
    auto* dl=ImGui::GetWindowDrawList();
    const float x=a.x+15.f, y=a.y+h*.5f;
    const auto gold=st::u32(0xFFCA5C);
    if (symbol==100)
    {
        dl->AddCircle({x,y},7,gold,20,1.5f);
        dl->AddCircleFilled({x,y-3},1.1f,gold);
        dl->AddLine({x,y-1},{x,y+4},gold,1.8f);
    }
    else if (symbol==101)
    {
        for (const ImVec2 end:{ImVec2(x,y-6),ImVec2(x-6,y+4),ImVec2(x+6,y+4)})
        {
            dl->AddLine({x,y},end,gold,1.5f);
            dl->AddCircleFilled(end,1.9f,gold);
        }
    }
    else if (symbol==102)
    {
        dl->AddRect({x-8,y-5},{x+8,y+5},gold,4,0,1.6f);
        dl->AddLine({x-6,y},{x-2,y},gold,1.3f);
        dl->AddLine({x-4,y-2},{x-4,y+2},gold,1.3f);
        dl->AddCircleFilled({x+3,y+1},1,gold);
        dl->AddCircleFilled({x+5,y-1},1,gold);
    }
    else DrawSceneIcon(dl,{x-8,y-8},.8f,gold,symbol);
    const float size=ImGui::GetFontSize()*1.06f;
    dl->AddText(ImGui::GetFont(),size,{a.x+30,y-size*.5f},st::u32(0xF1F4FD),text);
    const float right=a.x+w-13, d=open ? 2.f : -2.f;
    dl->AddLine({right-4,y+d},{right,y-d},st::u32(0x97AACD),1.4f);
    dl->AddLine({right,y-d},{right+4,y+d},st::u32(0x97AACD),1.4f);
    return open;
}

// Read-only metadata uses a wrapped field rather than an editable-looking combo.
void property(const char* label,const std::string& value,float left=72.f)
{
    const auto pos=ImGui::GetCursorScreenPos();
    const auto width=ImGui::GetContentRegionAvail().x;
    const float x=pos.x+left;
    const float wrap=std::max(32.f,width-left-12.f);
    const float h=std::max(ImGui::GetFrameHeight(),ImGui::CalcTextSize(value.c_str(),nullptr,false,wrap).y+8.f);
    auto* dl=ImGui::GetWindowDrawList();
    dl->AddText({pos.x+2,pos.y+4},st::u32(0xB9C5E1),label);
    dl->AddRectFilled({x,pos.y},{pos.x+width,pos.y+h},st::u32(0x0B0F1C),4.f);
    dl->AddRect({x,pos.y},{pos.x+width,pos.y+h},st::u32(0x29354E),4.f);
    dl->AddText(ImGui::GetFont(),ImGui::GetFontSize(),{x+6,pos.y+4},st::u32(0xE2E9F9),value.c_str(),nullptr,wrap);
    ImGui::Dummy({width,h});
}

ImVec2 center()
{
    const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    return {(a.x+b.x)*.5f,(a.y+b.y)*.5f};
}

// Separate the proper rotation from a reflection. Translation never rebuilds
// the basis. Scaling preserves its directions, rotation preserves its shear.
struct Basis
{
    glm::vec3 length, angles;
    glm::mat3 rotation;
    bool regular;
    explicit Basis(const glm::mat4& m)
    {
        for (int i=0; i<3; ++i) length[i]=glm::length(glm::vec3(m[i]));
        regular = std::isfinite(glm::determinant(glm::mat3(m))) && std::abs(glm::determinant(glm::mat3(m))) > 1.e-10f
            && std::min({length.x,length.y,length.z}) > 1.e-6f;
        rotation = glm::mat3(1);
        angles = {};
        if (!regular) return;
        auto z = glm::normalize(glm::vec3(m[2]));
        auto y = glm::normalize(glm::cross(z,glm::vec3(m[0])));
        if (glm::dot(y,glm::vec3(m[1])) < 0.f) { length.x = -length.x; y = -y; }
        rotation = glm::mat3(glm::cross(y,z),y,z);
        glm::extractEulerAngleZYX(glm::mat4(rotation), angles.z, angles.y, angles.x);
        angles = glm::degrees(angles);
    }
};
}

#include "editor_breakable.inc"

bool CEditor::DetailMatch(const char* localized, const char* english) const
{
    if (!m_detailSearch[0]) return true;
    const auto key = Lower(m_detailSearch);
    return (localized && Lower(localized).find(key)!=std::string::npos) ||
           (english && Lower(english).find(key)!=std::string::npos);
}

void CEditor::InspectorGesture(const std::string& action)
{
    const auto it=m_detailTestPoints.find(action);
    if (it==m_detailTestPoints.end()) return;
    auto end=it->second;
    if (action=="dragx" || action=="power" || action.find("option.")==0) end.x+=24;
    m_gesture={1,false,it->second,end,false};
    m_waitScript=12;
}

void CEditor::DrawTransformDetails(const PLACE& pl)
{
    const bool find = m_detailSearch[0];
    const bool all = DetailMatch(T("Transform"),"Transform");
    const char* labels[] = {"Position","Rotation","Scale"};
    bool shown[3];
    for (int i = 0; i<3; ++i) shown[i] = all || DetailMatch(T(labels[i]),labels[i]);
    if (!shown[0] && !shown[1] && !shown[2]) return;
    const auto selected=m_mpobj.find(pl.ploLive);
    const bool path=selected!=m_mpobj.end() && selected->second.ipath>=0;
    if (!find && !details::section(path ? "##pathTransform" : "##transform",T("Transform"),101,!path)) return;

    const auto local=MatPlace(pl);
    const auto world=MatWorld(pl.ploLive);
    const auto base=m_loadedTransform.find(pl.ibMat);
    const bool hasBase=base!=m_loadedTransform.end();
    const bool invertible=std::abs(glm::determinant(glm::mat3(local))) > 1.e-10f &&
                          std::abs(glm::determinant(glm::mat3(world))) > 1.e-10f;
    const bool canSwitch=invertible && !pl.fProxy;
    const auto space = [&](const char* title, bool selected) {
        if (selected) ImGui::PushStyleColor(ImGuiCol_Button,st::vec(st::forge::accentHover,.32f));
        const bool pressed=ImGui::Button(title);
        if (selected) ImGui::PopStyleColor();
        return pressed;
    };
    if (canSwitch)
    {
        if (space(T("Local"), !m_detailWorld)) m_detailWorld=false;
        ImGui::SameLine();
        if (space(T("World"), m_detailWorld)) m_detailWorld=true;
    }
    else ImGui::TextDisabled("%s",pl.fProxy ? T("Placement (instance)") : T("Local"));
    ImGui::SameLine();
    if (details::icon(m_detailUniform ? 19 : 20,T("Link scale axes"),m_detailUniform)) m_detailUniform=!m_detailUniform;
    if (pl.fProxy) ImGui::TextWrapped("%s %d",T("Proxy"),pl.oidProxy);
    const bool global=canSwitch && m_detailWorld;
    const auto m=global ? world : local;
    const auto initial=hasBase ? (global ? world*glm::inverse(local)*base->second : base->second) : m;
    const details::Basis b(m), original(initial);
    const float width=ImGui::GetContentRegionAvail().x;
    const float button=std::max(21.f,ImGui::GetFrameHeight());
    float left=0.f;
    for (const char* name:labels) left=std::max(left,ImGui::CalcTextSize(T(name)).x);
    left+=6.f;
    const float gap=3.f, cell=std::floor((width-left-button-3*gap)/3.f);
    const ImU32 axisColour[]={IM_COL32(242,112,124,255),IM_COL32(106,202,143,255),IM_COL32(105,166,245,255)};
    const char* axes[]={"X","Y","Z"};
    const char* units[]={"m","°",""};
    glm::vec3 fields[]={glm::vec3(m[3])*.01f,b.angles,b.length};
    for (int i=0;i<3;++i) if (fields[1][i]==0.f) fields[1][i]=0.f; // avoid displaying -0.0°
    glm::mat4 edited=m;
    bool dirty=false,commit=false;
    for (int row=0; row<3; ++row)
    {
        if (!shown[row]) continue;
        ImGui::PushID(row);
        const float rowX=ImGui::GetCursorPosX();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(T(labels[row]));
        ImGui::SameLine(rowX+left);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,{1.f,4.f});
        const bool editable=(row==0 && !pl.fProxy) || b.regular;
        ImGui::BeginDisabled(!editable);
        for (int axis=0;axis<3;++axis)
        {
            if (axis) ImGui::SameLine(0,gap);
            ImGui::PushID(axis);
            const auto corner=ImGui::GetCursorScreenPos();
            auto* dl=ImGui::GetWindowDrawList();
            const float inset=ImGui::CalcTextSize(axes[axis]).x+3.f;
            dl->AddText({corner.x,corner.y+4.f},axisColour[axis],axes[axis]);
            ImGui::SetCursorPosX(ImGui::GetCursorPosX()+inset);
            const float field=std::max(12.f,cell-inset);
            ImGui::SetNextItemWidth(field);
            const float speed=row==1 ? .5f : .01f;
            const float before=fields[row][axis];
            const char* format=row==0 ? "%.2f m" : row==1 ? "%.1f°" : "%.2f";
            if (ImGui::CalcTextSize(Fmt(format,before).c_str()).x>field-4)
                format=row==1 ? "%.1f" : "%.2f";
            if (ImGui::CalcTextSize(Fmt(format,before).c_str()).x>field-4) format="%.1f";
            if (ImGui::CalcTextSize(Fmt(format,before).c_str()).x>field-4) format="%.3g";
            const bool changed=ImGui::DragFloat("##axis",&fields[row][axis],speed,0,0,format,ImGuiSliderFlags_NoRoundToFormat);
            commit |= ImGui::IsItemDeactivatedAfterEdit();
            if (m_fScripted && row==0 && axis==0 && ImGui::IsItemVisible()) m_detailTestPoints["dragx"]=details::center();
            const auto a=ImGui::GetItemRectMin(), z=ImGui::GetItemRectMax();
            dl->AddLine({a.x+2,z.y-1},{z.x-2,z.y-1},axisColour[axis],1.6f);
            if (ImGui::IsItemHovered() || ImGui::IsItemActive())
                ImGui::SetTooltip("%s %s   %.5g %s\n%s", T(labels[row]),axes[axis],fields[row][axis],units[row],T("Drag or Ctrl-click to type"));
            if (changed && std::isfinite(fields[row][axis]))
            {
                if (row==0) edited[3][axis]=fields[row][axis]*100.f;
                if (row==1)
                {
                    const auto e=glm::radians(fields[row]);
                    const auto delta=glm::mat3(glm::eulerAngleZYX(e.z,e.y,e.x))*glm::transpose(b.rotation);
                    for (int i=0;i<3;++i) edited[i]=glm::vec4(delta*glm::vec3(m[i]),0);
                }
                if (row==2)
                {
                    const auto scale=std::clamp(std::abs(fields[row][axis]),.001f,100.f);
                    const auto ratio=scale/std::abs(before);
                    for (int i=0;i<3;++i) if (axis==i || m_detailUniform) edited[i]=m[i]*ratio;
                }
                dirty=true;
            }
            ImGui::PopID();
        }
        ImGui::PopStyleVar();
        ImGui::SameLine(0,gap);
        ImGui::BeginDisabled(!hasBase || (row!=0 && !original.regular));
        if (details::icon(18,T("Restore this row to its value when the level loaded")))
        {
            if (row==0) edited[3]=initial[3];
            if (row==1) for (int i=0;i<3;++i)
                edited[i]=glm::vec4(original.rotation*glm::transpose(b.rotation)*glm::vec3(m[i]),0);
            if (row==2) for (int i=0;i<3;++i) edited[i]=m[i]*(original.length[i]/b.length[i]);
            dirty=commit=true;
        }
        if (m_fScripted && row==0 && ImGui::IsItemVisible()) m_detailTestPoints["reset"]=details::center();
        ImGui::EndDisabled();
        ImGui::EndDisabled();
        ImGui::PopID();
    }
    if (dirty)
    {
        float values[12];
        if (FBytesFromMat(edited,values))
        {
            if (global) SetPlaceWorld(pl,edited);
            else SetPlace(pl,edited);
        }
    }
    if (commit && !FRecordPlace(pl,std::string(T("Transform"))+"  "+NameOfObject(pl.ploLive))) ReapplyFromParts();
}

void CEditor::DrawSceneDetails(LO* plo)
{
    m_detailTestPoints.clear();
    const bool changedObject = plo!=m_detailPrevious;
    if (changedObject) { m_detailPrevious=plo; m_detailSearch[0]=0; }
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,{5,4});
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,{5,4});
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding,4.f);
    ImGui::PushStyleColor(ImGuiCol_Header,st::vec(0x121B31));
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered,st::vec(0x1B2C4E));
    ImGui::PushStyleColor(ImGuiCol_FrameBg,st::vec(0x0B0F1C));
    ImGui::PushStyleColor(ImGuiCol_Border,st::vec(0x252F47));
    ImGui::PushStyleColor(ImGuiCol_CheckMark,st::vec(0xFFCA5C));
    ImGui::PushStyleColor(ImGuiCol_SliderGrab,st::vec(0xFFCA5C));
    ImGui::PushStyleColor(ImGuiCol_SliderGrabActive,st::vec(0xFFE19A));
    const EditorCleanup style{[] { ImGui::PopStyleColor(7); ImGui::PopStyleVar(3); }};
    if (!details::section("##inspectorTitle","Inspector",100))
    {
        ImGui::GetStateStorage()->SetBool(ImGui::GetID("##inspectorTitle"),true);
        m_overlayInspector=false;
        return;
    }
    const bool multi=m_asel.size()>1;
    const bool guard=FIsLoDerivedFrom(plo,sly3::CID_GUARD);
    const auto tr=[](const char* nl,const char* en) { return EditorLanguage()=="nl" ? nl : T(en); };
    const auto type=TypeOfLo(plo);
    const auto& info=InfoOfType(type);
    const auto title=multi ? std::to_string(m_asel.size())+" "+T("objects selected") : NameOfObject(plo);
    const auto groupName=multi ? std::string() : GroupNameOf(plo);
    const auto caption=multi ? NameOfObject(plo) : groupName.empty() ? std::string(T(info.name)) : groupName;
    const int icon=multi ? 13 : type==OT_Light ? 6 : type==OT_Water ? 7 : info.vg==VG_Characters ? 5 :
        info.vg==VG_Triggers ? 23 : info.vg==VG_Cameras ? 25 : info.vg==VG_Sound ? 24 : info.vg==VG_Paths ? 26 : 22;
    const auto at=ImGui::GetCursorScreenPos();
    SceneMarkerIcon(ImGui::GetWindowDrawList(),{at.x+3,at.y+2},.95f,st::u32(0xADC0E2),icon);
    details::property("",title,31.f);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s\n%s  #%d",title.c_str(),T(info.name),plo->oid);
    details::property(multi ? T("Primary") : groupName.empty() ? T("Type") : T("Group"),caption,64.f);
    auto anchor=[&](const char* key) { if (m_fScripted && ImGui::IsItemVisible()) m_detailTestPoints[key]=details::center(); };
    PLACE pl;
    const bool saved=FPlace(plo,pl);
    const float side=std::max(21.f, ImGui::GetFrameHeight());
    if (!multi && FHasMatrix(plo))
    {
        bool shown=!FHidden(plo);
        const bool disabled=!shown && !m_setHidden.count(KeyOfLo(plo));
        ImGui::BeginDisabled(disabled);
        if (ImGui::Checkbox(tr("Zichtbaar","Visible"),&shown))
        {
            HideSelection(!shown);
            ImGui::EndDisabled();
            return;
        }
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("%s",tr("Alleen in de editor. Alt+H toont alles.","Editor only. Alt+H shows everything."));
        const int count=(type==OT_Water || type==OT_Light || type==OT_Sound) ? 6 : 5;
        if (ImGui::GetContentRegionAvail().x>=ImGui::GetItemRectSize().x+count*(side+5))
            ImGui::SameLine(ImGui::GetCursorPosX()+ImGui::GetContentRegionAvail().x-count*(side+5)+5);
    }
    if (details::icon(10,T("Focus selection (F)"))) FrameSelected();
    anchor("frame");
    ImGui::SameLine();
    ImGui::BeginDisabled(!saved);
    const bool duplicate=details::icon(11,T("Duplicate selection (Ctrl+D)"));
    ImGui::SameLine();
    const bool copy=details::icon(15,T("Copy"));
    ImGui::EndDisabled();
    ImGui::SameLine();
    const bool remove=details::icon(12,T("Delete"));
    if (duplicate) { DuplicateSelection(); return; }
    if (copy) CopySelection();
    if (remove) { DeleteSelection(); return; }
    if (type==OT_Water || type==OT_Light || type==OT_Sound)
    {
        ImGui::SameLine();
        if (details::icon(icon,T("Open related tools")))
        {
            m_tab=type==OT_Light ? 12 : type==OT_Water ? 14 : 13;
            m_fDockOpen=true;
        }
    }
    ImGui::SameLine();
    auto* state=ImGui::GetStateStorage();
    const auto searchId=ImGui::GetID("inspectorFilter");
    bool filter=state->GetBool(searchId);
    bool filterEdited=false;
    if (details::icon(21,T("Filter properties"),filter))
    {
        state->SetBool(searchId,filter=!filter);
        if (!filter) { m_detailSearch[0]=0; filterEdited=true; }
        else ImGui::SetKeyboardFocusHere();
    }
    if (filter)
    {
        ImGui::SetNextItemWidth(m_detailSearch[0] ? -(side+6) : -1);
        filterEdited=ImGui::InputTextWithHint("##detailSearch",T("Filter properties"),m_detailSearch,sizeof(m_detailSearch));
        if (m_detailSearch[0])
        {
            ImGui::SameLine();
            if (details::icon(18,T("Clear filter"))) { m_detailSearch[0]=0; filterEdited=true; }
        }
    }
    const bool search=m_detailSearch[0]!=0;
    const bool resetScroll = changedObject || filterEdited;
    const bool visible=ImGui::BeginChild("##detailScroll",{0,0});
    const EditorCleanup scroll{[] { ImGui::EndChild(); }};
    if (!visible) return;
    if (resetScroll) ImGui::SetScrollY(0);
    if (multi)
    {
        if (!search && ImGui::CollapsingHeader(TL("Selection","sel").c_str(),ImGuiTreeNodeFlags_DefaultOpen))
        {
            ImGui::TextWrapped("%s",T("Offset"));
            auto* store=ImGui::GetStateStorage();
            const auto key=ImGui::GetID("offset");
            float off[3]={store->GetFloat(key),store->GetFloat(key+1),store->GetFloat(key+2)};
            ImGui::SetNextItemWidth(-1);
            if (ImGui::DragFloat3("##offset",off,1.f,0,0,"%.1f"))
                for(int i=0;i<3;++i) store->SetFloat(key+i,off[i]);
            if (ImGui::Button(T("Move all"),{-1,0})) ArrangeSelection(Arrangement::Move,0,{off[0],off[1],off[2]});
            DrawArrangement();
            const auto half=std::floor((ImGui::GetContentRegionAvail().x-6)/2);
            if (ImGui::Button(T("Hide"),{half,0})) { HideSelection(true); return; }
            ImGui::SameLine();
            if (ImGui::Button(T("Isolate"),{half,0})) IsolateSelection();
        }
        ImGui::TextWrapped("%s",T("Primary (the last clicked)"));
        ImGui::TextWrapped("%s",NameOfObject(plo).c_str());
    }
    const auto it=m_mpobj.find(plo);
    const EDOBJ* po=it==m_mpobj.end() ? nullptr : &it->second;
    // The loader records a shared group once. Subsequent placements carry
    // the same options through their clone link. Keep this read-only source
    // separate from the instance used for transforms, scripts and links.
    const EDOBJ* guardData=po;
    const bool guardProxy=guard && !multi && saved && pl.fProxy && !plo->paloParent;
    if (guardProxy && !guardData)
    {
        const auto record=[&](LO* src)->const EDOBJ* {
            if (!src || src->paloParent || src->igrp!=plo->igrp || src->oid!=plo->oid ||
                src->Cid()!=plo->Cid()) return nullptr;
            const auto candidate=m_mpobj.find(src);
            return candidate!=m_mpobj.end() && candidate->second.plo==src &&
                candidate->second.iobjrec>=0 ? &candidate->second : nullptr;
        };
        guardData=record(plo->ploCloneOf);
        if (!guardData)
            if (const auto group=m_mpgroupRoots.find(plo->igrp);group!=m_mpgroupRoots.end())
                for (LO* root:group->second)
                    if (const auto* source=record(root))
                    {
                        if (guardData && source!=guardData) { guardData=nullptr; break; }
                        guardData=source;
                    }
    }
    const bool isPath=po && po->ipath>=0;
#if EDFEAT_CURVES
    if (isPath && (DetailMatch("Pad punten bewerken curve draaipunt vastklikken","Path edit points curve pivot snap")))
        DrawPathInspector(plo);
#endif
#if defined(_WIN32) && EDGAME_SLY3
    // Script callbacks are bound to a placed instance, even when its mesh and
    // options are shared. Do not rely on an EDOBJ record for a proxy clone.
    if (!multi && m_fLibraryRun && !m_eo.sdkDirectory.empty() && plo->oid>0 &&
        (guard || (saved && FHasMatrix(plo))) && !plo->paloParent && !FUnplacedTemplate(plo) &&
        (!search || DetailMatch("Gedrag bewaker script C++ AI","Behavior script C++ AI")))
    {
        const auto found=m_sdkSceneIds.find(plo);
        const int row=found==m_sdkSceneIds.end() ? 0 : found->second;
        const bool synced=row>0 && m_sdkScenePublished==m_sdkSceneEpoch && liveScriptLink.epoch==m_sdkSceneEpoch &&
            liveScriptLink.row==row && liveScriptLink.oid==plo->oid && liveScriptLink.instance==plo->oidInstance;
        const bool linked=synced && liveScriptLink.state>0;
        const bool manual=linked && liveScriptLink.state==2;
        const auto request=[&](const char* action) {
            if (synced && !WriteSceneIndicator(ce::pathOf(m_eo.sdkDirectory),"actor-request.json", {
                    {"epoch",m_sdkSceneEpoch},{"id",row},{"oid",plo->oid},{"instance",plo->oidInstance},{"action",action}}))
                Status(tr("Scriptverzoek mislukt.","Could not send script request."));
        };
        const auto stock=guard ? tr("Spel-AI","Game AI") : tr("Standaard","Default");
        const auto custom=guard ? tr("Spel-AI + C++","Game AI + C++") : tr("C++-script","C++ script");
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(tr("Gedrag","Behavior"));
        ImGui::SameLine();
        const int objectId=plo->oidInstance>0 ? plo->oidInstance : plo->oid;
        ImGui::BeginDisabled(!synced);
        const float gap=ImGui::GetStyle().ItemSpacing.x;
        const float editWidth=ImGui::CalcTextSize("C++").x+14;
        ImGui::SetNextItemWidth(std::max(64.f,ImGui::GetContentRegionAvail().x-(linked ? gap+editWidth : 0.f)));
        const auto pending=guard ? tr("Spel-AI · C++ koppelen","Game AI · link C++") : tr("C++ · koppel","C++ · link");
        if (ImGui::BeginCombo("##script-mode",manual ? pending : linked ? custom : stock))
        {
            ImGui::TextDisabled("%s  #%d",tr("Plaatsing","Placement"),objectId);
            ImGui::Separator();
            if (ImGui::Selectable(stock,!linked) && linked) request("detach");
            if (ImGui::IsItemHovered() && linked)
                ImGui::SetTooltip("%s",tr("Koppeling verwijderen. Je broncode blijft bewaard.","Disconnect this instance. Keep the source code."));
            const auto attach=guard ? tr("Spel-AI + C++…","Game AI + C++…") : tr("Eigen C++-script…","Custom C++ script…");
            if (ImGui::Selectable(linked ? tr("Script openen…","Open script…") : attach,linked))
                request(linked ? "open" : "attach");
            ImGui::EndCombo();
        }
        anchor("behavior");
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("%s  #%d\n%s",tr("Plaatsing","Placement"),objectId,
                guard ? tr("De bewaker gebruikt zijn eigen AI. C++ voegt gedrag toe voor dit exemplaar.",
                           "This guard uses its own AI. C++ adds behavior to this instance.")
                      : tr("Een script voor dit object in dit level.","A script for just this object in this level."));
        if (linked)
        {
            ImGui::SameLine();
            if (ImGui::Button("C++##actor-edit",{editWidth,0})) request("open");
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s  #%d",tr("Script openen","Open script"),objectId);
        }
        ImGui::EndDisabled();
    }
#endif
    if (saved)
    {
        DrawTransformDetails(pl);
        if (!search && pl.fProxy && type!=OT_Breakable && ImGui::Button(T("Make unique")))
        {
            std::string why;
            if (!FMakeUnique(plo,why)) Status(why);
            return;
        }
    }
    else if (FHasMatrix(plo) && (DetailMatch(T("Transform"),"Transform") || DetailMatch(T("Position"),"Position")))
    {
        const auto p=PosWorld(plo);
        ImGui::TextWrapped(T("World position  %.1f, %.1f, %.1f"),p.x,p.y,p.z);
        ImGui::TextWrapped("%s",T("Placed at run time: not stored in the world file."));
    }
    if (!search)
    {
        if (const int task=TaskToPlay(plo);task>0)
            if (ImGui::Button(type==OT_Job ? T("Play this job") : T("Play from this task"))) PlayTestAt(task,nullptr,0);
    }
#if EDFEAT_OPTIONS
    if (type==OT_Breakable && DrawBreakDetails(plo,pl,po)) return;
    DrawLightDetails(plo,po);
    if (type==OT_Water && plo->Cid()==EDCID(0x59) && (DetailMatch(T("Water current"),"Water current") ||
        DetailMatch(T("Speed"),"Speed") || DetailMatch(T("Heading"),"Heading") || DetailMatch("flow","928")) &&
        (search || ImGui::CollapsingHeader(TL("Water current","flowDetails").c_str(),ImGuiTreeNodeFlags_DefaultOpen)))
    {
        if (multi) ImGui::TextWrapped("%s",T("Select one surface to change its current."));
        else if (DrawWaterTab(static_cast<ALO*>(plo))) return;
    }
#endif
    if (DetailMatch(T("Brush"),"Brush")) DrawBrushProperties(plo);
#if defined(_WIN32) && EDGAME_SLY3
    if (!multi && !isPath)
    {
        const auto* model=dynamic_cast<const ALO*>(plo);
        if (model && model->pglobset && !model->pglobset->aglob.empty() &&
            DetailMatch("Model bewerken materiaal mesh shader","Edit model material mesh shader") &&
            (search || details::section(guard ? "##guardMesh" : "##meshDetails","Mesh",22,!guard)))
        {
            const auto& parts=model->pglobset->aglob;
            std::vector<unsigned> shaders;
            std::size_t triangles=0;
            for (const auto& part:parts)
            {
                triangles+=part.aindex.size()/3;
                for (const auto& surface:part.asubglob)
                {
                    if (!surface.indexCount) continue;
                    if (surface.pshd && std::find(shaders.begin(),shaders.end(),surface.ishdFile)==shaders.end())
                        shaders.push_back(surface.ishdFile);
                }
            }
            details::property("Mesh",Fmt("%zu %s",triangles,tr("driehoeken","triangles")));
            if (!shaders.empty())
            {
                auto material=Fmt("Shader %u",shaders.front());
                if (shaders.size()>1) material+=Fmt("   +%zu",shaders.size()-1);
                details::property(tr("Materiaal","Material"),material);
                if (ImGui::IsItemHovered())
                {
                    std::string list;
                    for (unsigned shader:shaders) list+=(list.empty() ? "" : ", ")+std::to_string(shader);
                    ImGui::BeginTooltip();
                    ImGui::PushTextWrapPos(340);
                    ImGui::Text("%s  %s",tr("Bronshaders","Source shaders"),list.c_str());
                    ImGui::PopTextWrapPos();
                    ImGui::EndTooltip();
                }
            }
            if (m_fLibraryRun && !m_eo.sdkDirectory.empty() && FCanEditSdkModel(plo))
            {
                if (ImGui::Button(tr("Model bewerken","Edit model"),{-1,0})) RequestSdkModelEdit(plo);
                anchor("model.edit");
            }
        }
        const auto* physics=guardProxy ? guardData : po;
        if (model && physics && physics->isoes>=0 && !model->asoe.empty() &&
            DetailMatch("Fysica botsing vormen","Physics collision shapes") &&
            (search || details::section(guard ? "##guardPhysics" : "##physics",tr("Fysica","Physics"),14,!guard)))
        {
            // Match the native scene bridge. Bit 0 disables collision on a single shape.
            std::string part;
            std::size_t offset=0;
            const std::vector<uint8_t>* data=nullptr;
            const auto& f=m_rec.afield[physics->isoes];
            const bool canToggle=!guardProxy && (type==OT_Prop || type==OT_Mesh) && !FIsLoDerivedFrom(plo,EDCID(0x31)) &&
                model->asoe.size()==1 && plo->oid>0 && plo->oidInstance<0 && PloTopLevel(plo) && !(saved && pl.fProxy) &&
                AploOfOid(m_psw.get(),plo->oid).size()==1 && f.plo==plo && f.fk==EDITFK_Soes &&
                f.ibEnd>=f.ib+9 && FFieldBytes(physics->isoes,9,part,offset,data) && (*data)[offset]==1 && (*data)[offset+1]==0;
            if (canToggle)
            {
                const auto flags=(*data)[offset+8];
                bool solid=(flags&1)==0;
                if (ImGui::Checkbox(tr("Botsing","Collision"),&solid))
                {
                    const uint8_t value=uint8_t(flags^1);
                    m_proj.begin("Collision "+std::to_string(plo->oid),true);
                    if (!m_proj.patch(part,offset+8,&value,1))
                    {
                        m_proj.cancel();
                        Status(tr("Botsing kon niet worden aangepast.","Unable to change collision."));
                    }
                    else { m_proj.end(); Reload(plo->oid); }
                    return;
                }
                anchor("physics.collision");
            }
            else details::property(tr("Botsing","Collision"),Fmt("%zu %s",model->asoe.size(),
                model->asoe.size()==1 ? tr("vorm","shape") : tr("vormen","shapes")));
        }
    }
#endif
#if EDFEAT_OPTIONS
    if (guard && !multi && guardData)
    {
        // The recorder owns field layout. Only expose single, complete scalar records
        // backed by this guard. A shared placement must not edit its source by accident.
        LO* source=guardData->plo;
        const bool shared=guardProxy || plo->oidInstance>=0 || plo->ploCloneOf || source!=plo;
        const bool editable=!shared && plo->oid>0 && source==plo;
        auto muted=[](const char* text) {
            ImGui::PushStyleColor(ImGuiCol_Text,st::vec(st::forge::muted));
            ImGui::TextWrapped("%s",text);
            ImGui::PopStyleColor();
        };
        auto match=[&](int id, const char* nl, const char* en) {
            return DetailMatch(nl,en) || DetailMatch(std::to_string(id).c_str());
        };
        auto field=[&](int i, const uint8_t*& src) {
            const auto& f=m_rec.afield[i];
            const auto t=OptType(f.k);
            const std::vector<uint8_t>* data=nullptr;
            std::string part;
            std::size_t offset=0;
            if (f.plo!=source || t.cb<=0 || f.ibEnd!=f.ib+std::size_t(t.cb) ||
                !FFieldBytes(i,t.cb,part,offset,data)) return false;
            src=data->data()+offset;
            return true;
        };
        auto commit=[&](int i,const void* bytes,const char* label) {
            if (!editable || m_rec.afield[i].plo!=plo) return;
            const auto& f=m_rec.afield[i];
            const std::string history=std::string(label)+"  #"+std::to_string(plo->oid);
            m_proj.begin(history,true);
            const bool ok=FSetOption(i,bytes,OptType(f.k).cb,history);
            m_proj.end();
            if (ok) Status(history+"  ·  "+tr("Ctrl+Z om te herstellen","Ctrl+Z to undo"));
        };
        const bool all=DetailMatch("Bewaker","Guard") || DetailMatch("Gameplay","Behaviour and health");
        const auto section=[&](const char* nl,const char* en,const char* id,bool open) {
            const int glyph=std::strcmp(id,"guardGameplay")==0 ? 102 : std::strcmp(id,"guardSense")==0 ? 9 : 19;
            return search || details::section((std::string("##")+id).c_str(),tr(nl,en),glyph,open);
        };
        ImGui::PushID(plo);
        const EditorCleanup guardId{[] { ImGui::PopID(); }};
        const int flags=EDEOPID(312), volume=EDEOPID(315), second=EDEOPID(316), patrol=EDEOPID(273);
        if (all || DetailMatch("Gameplay maximale levenspunten huidige levenspunten gedrag en gezondheid herstel na val of water grootte bewaker altijd vijandig","Maximum health current health behaviour and health recover after falling or water always hostile guard scale") ||
            DetailMatch("937 938 370 354 382","HP"))
        {
            if (section("Gameplay","Gameplay","guardGameplay",true))
            {
                if (shared) muted(tr("Gedeelde spelinstellingen · alleen lezen","Shared game settings · read only"));
                for (int id:{937,938,370,354,382})
                {
                    const char* nl=id==937 ? "Maximale levenspunten" : id==938 ? "Huidige levenspunten" :
                        id==370 ? "Grootte bewaker" : id==354 ? "Herstel na val of water" : "Altijd vijandig";
                    const char* en=id==937 ? "Maximum health" : id==938 ? "Current health" :
                        id==370 ? "Guard scale" : id==354 ? "Recover after falling or water" : "Always hostile";
                    if (!all && !match(id,nl,en) && !(id>=937 && DetailMatch("gezondheid","HP"))) continue;
                    const int index=IfieldOption(source,id);
                    const auto* label=tr(nl,en);
                    if (index<0) continue;
                    const auto& f=m_rec.afield[index];
                    const uint8_t* src=nullptr;
                    if (!field(index,src)) continue;
                    const bool health=id==937 || id==938;
                    const bool binary=id==354 || id==382;
                    if (health && f.k!=5 && f.k!=6 && f.k!=1) continue;
                    if (id==370 && f.k!=1) continue;
                    if (binary && f.k!=0 && f.k!=5 && f.k!=6) continue;
                    int n=0;
                    float g=0;
                    if (f.k==1) std::memcpy(&g,src,4);
                    else if (f.k==0) n=*src;
                    else std::memcpy(&n,src,4);
                    if (f.k==1 && !std::isfinite(g)) continue;
                    if (health && f.k==1)
                    {
                        if (g<0 || g>9999 || std::floor(g)!=g) continue;
                        n=int(g);
                    }
                    if ((binary && n!=0 && n!=1) || (health && (n<0 || n>9999))) continue;
                    ImGui::PushID(index);
                    ImGui::BeginDisabled(!editable);
                    if (binary)
                    {
                        bool on=n!=0;
                        if (ImGui::Checkbox("##enabled",&on))
                        {
                            const int value=on ? 1 : 0;
                            const uint8_t byte=uint8_t(value);
                            if (f.k==0) commit(index,&byte,label);
                            else commit(index,&value,label);
                        }
                        anchor(("option."+std::to_string(id)).c_str());
                        ImGui::SameLine();
                        ImGui::TextWrapped("%s",label);
                    }
                    else
                    {
                        ImGui::TextWrapped("%s",label);
                        ImGui::SetNextItemWidth(-1);
                        if (health)
                        {
                            // ResetGuard uses the positive maximum, then fills current HP.
                            const bool changed=optui::Gesture(n,[&](int& value) {
                                return ImGui::SliderInt("##health",&value,id==937 ? 1 : 0,9999,"%d HP",
                                    ImGuiSliderFlags_Logarithmic | ImGuiSliderFlags_AlwaysClamp);
                            });
                            if (changed)
                            {
                                if (f.k==1) { const float v=float(n); commit(index,&v,label); }
                                else commit(index,&n,label);
                            }
                        }
                        else if (optui::Gesture(g,[&](float& value) {
                            return ImGui::DragFloat("##scale",&value,.01f,0,0,"%.3f x",ImGuiSliderFlags_NoRoundToFormat);
                        }))
                        {
                            if (g>0 && std::isfinite(g)) commit(index,&g,label);
                            else Status(T("Scale must be positive."));
                        }
                        anchor(("option."+std::to_string(id)).c_str());
                    }
                    ImGui::EndDisabled();
                    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                        ImGui::SetTooltip("%s\n%s  #%d",!editable ? tr("Gedeelde instelling · alleen lezen","Shared setting · read only") :
                            binary ? label : tr("Sleep of gebruik Ctrl+klik voor een getal.",
                            "Drag or Ctrl-click to enter a number."),tr("Bronveld","Source field"),id);
                    ImGui::PopID();
                    if (id==937) muted(tr("Bij een reset krijgt de bewaker dit aantal levenspunten.",
                        "The guard starts each reset with this much health."));
                }
                if (!search)
                {
                    if (ImGui::Button(tr("Bewakers plaatsen","Place guards"),{-1,0}))
                    {
                        m_tab=6; m_fDockOpen=true; m_paletteAdvanced=false; m_paletteArea=GA_Guards; m_filterCreate[0]=0;
                    }
                    anchor("guard.palette");
                }
            }
        }

        // Guard detector options are mapped by guardstart.cpp. An alert setter is
        // actually a reference to a view volume. Resolve relative to the instance.
        struct GuardRef { int field, oid; LO* target; };
        std::vector<GuardRef> volumes, links;
        for (int i:guardData->aiopt)
        {
            const auto& f=m_rec.afield[i];
            const auto kind=OptType(f.k);
            if (kind.cb!=4 || kind.ci!=1 ||
                (std::strcmp(kind.name,"object id")!=0 && !FOidOption(f.eopid))) continue;
            const uint8_t* src=nullptr;
            if (!field(i,src)) continue;
            int oid=0;
            std::memcpy(&oid,src,4);
            if (oid<=0) continue;
            const bool view=f.eopid==volume || f.eopid==second;
            LO* target=nullptr;
            int best=0, count=0;
            // The same shape ID occurs under several guard copies (e.g. 9143).
            // Match the nearest common ancestor just like PloFindSwNearest, but
            // use this editor's world and decline ties instead of picking one.
            for (LO* candidate:AploOfOid(m_psw.get(),oid))
            {
                if (!candidate || candidate==plo || candidate->oid!=oid) continue;
                int rank=plo->oidInstance>=0 && candidate->oidInstance==plo->oidInstance ? 2 : 1;
                int depth=0;
                for (LO* owner=plo;owner && depth<128 && rank<=2;owner=owner->paloParent,++depth)
                {
                    int distance=0;
                    for (LO* ancestor=candidate;ancestor && distance<128;ancestor=ancestor->paloParent,++distance)
                        if (ancestor==owner) { rank=130-depth; break; }
                }
                if (rank>best) { target=candidate; best=rank; count=1; }
                else if (rank==best) ++count;
            }
            if (count!=1) target=nullptr;
            if (!all && !match(f.eopid,view ? "Zichtveld vorm detectie" : "Gekoppelde objecten",
                view ? "View volume shape detection" : "Linked objects") &&
                !DetailMatch(std::to_string(oid).c_str()) && !(target && DetailMatch(NameOfObject(target).c_str())) &&
                !(f.eopid==patrol && DetailMatch("Patrouille","Patrol"))) continue;
            (view ? volumes : links).push_back({i,oid,target});
        }
        auto drawRef=[&](const GuardRef& ref) {
            const auto id=m_rec.afield[ref.field].eopid;
            const auto* name=id==volume ? tr("Zichtveld","View volume") : id==second ?
                tr("Extra zichtveld","Additional view volume") : id==patrol ?
                tr("Patrouillecommando's","Patrol commands") : tr("Bronveld","Source field");
            ImGui::PushID(ref.field);
            if (id==volume || id==second || id==patrol) ImGui::TextWrapped("%s",name);
            else ImGui::TextWrapped("%s  ·  #%d",name,id);
            if (ref.target)
            {
                const auto where=NameOfObject(ref.target);
                const auto action=tr("Selecteer","Select");
                const auto available=ImGui::GetContentRegionAvail().x;
                const std::string full=std::string(action)+"  ·  "+where;
                const bool fits=ImGui::CalcTextSize(full.c_str()).x+2*ImGui::GetStyle().FramePadding.x<available;
                if (!fits) ImGui::TextWrapped("%s",where.c_str());
                const bool hit=ImGui::Button(fits ? full.c_str() : action,{-1,0});
                anchor(("guard.link."+std::to_string(id)).c_str());
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip("%s  ·  #%d\n%s  #%d",where.c_str(),ref.oid,tr("Bronveld","Source field"),id);
                    ImVec2 a,b;
                    if (FHasMatrix(plo) && FHasMatrix(ref.target) && FProject(PosWorld(plo),a) && FProject(PosWorld(ref.target),b))
                    {
                        auto* overlay=ImGui::GetBackgroundDrawList();
                        const auto colour=st::u32(st::forge::accentHover);
                        overlay->PushClipRect(m_forgeLayout.viewport.min,m_forgeLayout.viewport.max,true);
                        overlay->AddLine(a,b,colour,2);
                        overlay->AddCircle(b,9,colour,20,2);
                        overlay->PopClipRect();
                    }
                }
                if (hit) { SelectOnly(ref.target); m_fOutScroll=true; if (FHasMatrix(ref.target)) FrameSelected(); }
            }
            else muted(Fmt(tr("Geen unieke koppeling met object #%d.","No unique link to object #%d."),ref.oid).c_str());
            ImGui::PopID();
        };
        const int detector=IfieldOption(source,flags);
        if ((!volumes.empty() || (detector>=0 && (all || match(flags,"Detectie vlaggen","Detection flags")))) &&
            section("Zicht en detectie","Vision and detection","guardSense",true))
        {
            for (const auto& link:volumes) drawRef(link);
            if (!volumes.empty()) muted(tr("Selecteer de vorm om haar positie en afmetingen te bekijken.",
                "Select the shape to inspect its position and size."));
            if (detector>=0 && (all || match(flags,"Detectie vlaggen","Detection flags")))
            {
                const uint8_t* src=nullptr;
                const auto& f=m_rec.afield[detector];
                if (field(detector,src) && (f.k==5 || f.k==6 || std::strcmp(OptType(f.k).name,"word")==0))
                {
                    int bits=0;
                    std::memcpy(&bits,src,4);
                    ImGui::BeginDisabled(!editable);
                    ImGui::PushID(detector);
                    for (int bit:{1,8})
                    {
                        ImGui::PushID(bit);
                        bool on=(bits & bit)!=0;
                        if (ImGui::Checkbox("##flag",&on))
                        {
                            const int value=on ? bits|bit : bits&~bit;
                            commit(detector,&value,tr("Detectie","Detection"));
                            bits=value;
                        }
                        ImGui::SameLine();
                        ImGui::TextWrapped("%s",bit==1 ? tr("Verborgen doelen meetellen","Include hidden targets") :
                            tr("Zicht opnieuw controleren","Recheck line of sight"));
                        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                            ImGui::SetTooltip("%s  #%d\n%s  0x%08X",tr("Bronveld","Source field"),flags,
                                tr("Opgeslagen vlaggen","Stored flags"),unsigned(bits));
                        ImGui::PopID();
                    }
                    ImGui::PopID();
                    ImGui::EndDisabled();
                }
            }
        }
        if (!links.empty() && section("Gekoppelde objecten","Linked objects","guardLinks",false))
            for (const auto& link:links) drawRef(link);
    }
#endif
    if (DetailMatch(T("Use"),"Use")) DrawBuildSection(plo);
#if EDFEAT_MISSIONS
    if (plo->Cid()==EDCID(0x85) && DetailMatch(T("Task links"),"Task links"))
    {
        TASKLINKS links;
        if (FTaskLinks(plo,links))
        {
            std::string before,after;
            for (int id:links.aoidPre) before+=(before.empty() ? "" : ", ")+std::to_string(id);
            for (int id:links.aoidPost) after+=(after.empty() ? "" : ", ")+std::to_string(id);
            ImGui::SeparatorText(T("Task links"));
            ImGui::TextWrapped(T("after: %s   next: %s  (edit in Missions)"),before.c_str(),after.c_str());
        }
    }
#endif
#if EDFEAT_MODELS
    if (DetailMatch(T("Model"),"Model")) DrawModelSection(plo);
#endif
#if EDFEAT_OPTIONS
    if (guard)
    {
        if (multi) ImGui::TextWrapped("%s",tr("Selecteer één bewaker voor gedrag en gezondheid.","Select one guard to edit behaviour and health."));
        else if (!guardProxy && po && (!po->aiopt.empty() || !po->aiarr.empty()) &&
            (search || details::section("##guardAdvanced",tr("Technische velden","Technical fields"),13,false)))
        {
            if (plo->oidInstance>=0 || plo->ploCloneOf || (saved && pl.fProxy))
                ImGui::TextWrapped("%s",tr("Gedeelde bron. Maak deze plaatsing eerst uniek.","Shared source. Make this placement unique before editing."));
            else if (!search) DrawOptions(plo,po);
            else
            {
                // A property filter also reaches the remaining native options. Avoid
                // showing the guard controls twice under their older debug names.
                EDOBJ remaining=*po;
                std::erase_if(remaining.aiopt,[&](int i) {
                    const int id=m_rec.afield[i].eopid;
                    return id==937 || id==938 || id==370 || id==354 || id==382 ||
                           id==EDEOPID(312) || id==EDEOPID(315) || id==EDEOPID(316);
                });
                DrawOptions(plo,&remaining);
            }
        }
    }
    else
    {
        if (po && (!po->aiopt.empty() || !po->aiarr.empty()) &&
            (search || details::section(isPath ? "##pathOptions" : "##detailOpts",T("Options"),13,
                type!=OT_Breakable && !isPath && info.vg==VG_Characters)))
            DrawOptions(plo,po);
        if (DetailMatch(T("Links"),"Links") || DetailMatch("Gekoppelde objecten","Linked objects")) DrawLinks(plo,po);
    }
#endif
    if (DetailMatch(T("When it exists"),"When it exists") && details::section("##exists",T("When it exists"),9,false))
        DrawExistence(plo,po);
    if ((DetailMatch(T("Source record"),"Source record") || DetailMatch(T("Parent"),"Parent") || DetailMatch(T("Group"),"Group"))
        && (search || details::section("##source",T("Source record"),15,false)))
    {
        ImGui::TextWrapped("%s  0x%X    OID %d",ClassFriendlyName(plo->Cid()),plo->Cid(),plo->oid);
        if (const auto group=GroupNameOf(plo);!group.empty()) ImGui::TextWrapped("%s  %s",T("Group"),group.c_str());
        if (const auto area=AreaOfLo(plo);area!=GA_None) ImGui::TextWrapped("%s  %s",T("Area"),T(SzArea(area)));
        if (plo->paloParent)
        {
            ImGui::TextDisabled("%s",T("Parent"));
            if (ImGui::SmallButton(NameOfObject(plo->paloParent).c_str())) { SelectOnly(plo->paloParent); m_fOutScroll=true; }
        }
        if (const auto top=m_mpobj.find(PloTopLevel(plo));top!=m_mpobj.end()) ImGui::TextWrapped("%s",top->second.relRecord.c_str());
        else ImGui::TextWrapped("%s",T("made at run time (not stored)"));
        if (po && po->iglobset>=0) ImGui::TextWrapped("%s",po->isoes>=0 ? T("Model with collision") : T("Model"));
    }
}
