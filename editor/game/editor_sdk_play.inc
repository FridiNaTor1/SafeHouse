// The embedded editor reports intent. Only the Studio host may launch a game.
static bool DrawSdkPlayButton(const char* label,const char* tip,float width,bool shortcut,bool enabled)
{
    const auto a=ImGui::GetCursorScreenPos();
    ImGui::BeginDisabled(!enabled);
    const bool clicked=ImGui::InvisibleButton("##sdkPlayWorld",{width,31.f});
    const auto b=ImGui::GetItemRectMax();
    const bool hover=ImGui::IsItemHovered();
    const bool active=ImGui::IsItemActive();
    auto* ink=ImGui::GetWindowDrawList();
    const auto fill=!enabled ? IM_COL32(66,86,103,255) :
        active ? IM_COL32(57,185,143,255) : hover ? IM_COL32(145,249,199,255) : IM_COL32(100,224,175,255);
    const auto text=enabled ? IM_COL32(8,36,37,255) : IM_COL32(190,205,217,255);
    ink->AddRectFilled(a,b,fill,6.f);
    const float y=(a.y+b.y)*.5f;
    ink->AddTriangleFilled({a.x+10.f,y-6.f},{a.x+10.f,y+6.f},{a.x+19.f,y},text);
    ink->AddText({a.x+24.f,y-ImGui::GetTextLineHeight()*.5f},text,label);
    if (shortcut)
    {
        ink->AddRectFilled({b.x-30.f,y-10.f},{b.x-6.f,y+10.f},IM_COL32(0,40,52,36),4.f);
        ink->AddText({b.x-18.f-ImGui::CalcTextSize("F5").x*.5f,y-ImGui::GetTextLineHeight()*.5f},text,"F5");
    }
    if (hover) ImGui::SetTooltip("%s",tip);
    ImGui::EndDisabled();
    return clicked;
}
