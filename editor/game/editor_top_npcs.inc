// Orthographic overlay for the loaded Sly 3 scene. Do not retain LO pointers across reloads.
#if EDGAME_SLY3
#include "ai.h"
#include "animfind.h"
#include "guard.h"

namespace edimpl
{
bool CEditor::TopNpcLayer(ImVec2 lo, ImVec2 hi, bool pick, ImVec2 pickAt)
{
    const char* keys[] = {"top-guard","top-npc","top-spawn"};
    if (m_fScripted && !pick) for (const auto* key : keys) m_sceneTestPoints.erase(key);
    lo.y += 38.f; // Camera controls across the top, scale at bottom right.
    if (!m_psw || m_sceneMarkers == SceneMarkers::None || hi.x-lo.x < 32.f || hi.y-lo.y < 32.f) return false;
    const auto& io = ImGui::GetIO();
    const ImVec2 mouse = pick ? pickAt : io.MousePos;
    const bool inside = mouse.x >= lo.x && mouse.x < hi.x && mouse.y >= lo.y && mouse.y < hi.y;
    if (pick && !inside) return false;
    const bool nl = EditorLanguage() == "nl";
    enum Kind { Guard, Character, Spawn, Path };
    struct Pin { LO* actor; ImVec2 at; Kind kind; bool selected; };
    std::vector<Pin> pins;
    const auto project = [&](const glm::vec3& world, ImVec2& at) {
        return std::isfinite(world.x) && std::isfinite(world.y) && std::isfinite(world.z) &&
               FProject(world,at) && std::isfinite(at.x) && std::isfinite(at.y);
    };
    for (const auto& entry : m_psw->aploAll)
    {
        LO* actor = entry.get();
        if (!actor || actor->oid <= 0 || actor->paloParent) continue;
        const OBJTYPE type = TypeOfLo(actor);
        if (!IsNonPlayerActor(type) && type != OT_Spawner) continue;
        // A spare copy can have a nonzero transform and a placed instance can be at the origin.
        if (!FHasMatrix(actor) || FUnplacedTemplate(actor) || !FSelectable(actor)) continue;
        ImVec2 point;
        if (!project(PosWorld(actor),point) || point.x < lo.x+9 || point.x > hi.x-9 ||
            point.y < lo.y+9 || point.y > hi.y-9 || (point.x > hi.x-146 && point.y > hi.y-38)) continue;
        const Kind kind = type == OT_Spawner ? Spawn : (type == OT_Guard || type == OT_Swarmer) ? Guard : Character;
        pins.push_back({actor,point,kind,actor == m_plSel || FSelected(actor)});
    }
    if (pins.empty()) return false;
    const auto distance = [](ImVec2 a, ImVec2 b) { return std::hypot(a.x-b.x,a.y-b.y); };

    // Stable grouping in screen space. A repeated click steps through coincident placements in source order.
    // The marker is always at an actual placement, never a displaced or averaged position.
    struct Group { std::vector<const Pin*> members; const Pin* shown; };
    std::vector<Group> groups;
    for (const auto& pin : pins)
    {
        const auto near = std::find_if(groups.begin(),groups.end(),[&](const Group& group) {
            return distance(group.members.front()->at,pin.at) < 11.f;
        });
        if (near == groups.end()) { groups.push_back({{&pin},&pin}); continue; }
        near->members.push_back(&pin);
        if (pin.actor == m_plSel || (!near->shown->selected && (pin.selected || pin.kind < near->shown->kind)))
            near->shown = &pin;
    }
    const Group* hot = nullptr;
    float nearest = 11.f;
    if (inside && (pick || !io.WantCaptureMouse))
        for (const auto& group : groups)
            if (const float d = distance(group.shown->at,mouse); d < nearest)
            { hot = &group; nearest = d; }
    if (pick)
    {
        if (!hot) return false;
        LO* target = hot->shown->actor;
        if (ImGui::IsMouseReleased(ImGuiMouseButton_Right))
        {
            if (FSelected(target)) Select(target);
            else SelectOnly(target);
        }
        else if (io.KeyCtrl) ToggleSelected(target);
        else if (io.KeyShift) AddSelected(target);
        else
        {
            if (target == m_plSel && hot->members.size() > 1 && !ImGui::IsMouseReleased(ImGuiMouseButton_Right))
            {
                auto it = std::find(hot->members.begin(),hot->members.end(),hot->shown);
                if (++it == hot->members.end()) it = hot->members.begin();
                target = (*it)->actor;
            }
            SelectOnly(target);
        }
        m_fOutScroll = m_fScrollTree = true;
        if (m_fScripted) std::printf("editor: top pick oid=%d instance=%d group=%d\n",
            int(target->oid),int(target->oidInstance),target->igrp);
        return true;
    }

    auto* dl = ImGui::GetBackgroundDrawList();
    dl->PushClipRect(lo,hi,true);
    const ImU32 ink = IM_COL32(10,17,32,242), gold = IM_COL32(255,209,111,255);
    const ImU32 colour[] = {IM_COL32(255,128,113,255), IM_COL32(140,193,255,255),
                            IM_COL32(207,168,250,255), IM_COL32(91,228,203,255)};
    const ImU32 white = IM_COL32(244,247,255,255);
    const auto symbol = [&](Kind kind, ImVec2 p, float r) {
        const auto c = colour[kind];
        if (kind == Guard)
            dl->AddQuadFilled({p.x,p.y-r},{p.x+r,p.y},{p.x,p.y+r},{p.x-r,p.y},c);
        else if (kind == Character) dl->AddCircleFilled(p,r*.84f,c,14);
        else if (kind == Spawn) dl->AddRect({p.x-r*.75f,p.y-r*.75f},{p.x+r*.75f,p.y+r*.75f},c,1.f,0,1.8f);
        else dl->AddLine({p.x-r,p.y},{p.x+r,p.y},c,2.4f);
    };

    // Sly 3 has its own command lists. Only command 6 walks a path. A go-to (7) gives no
    // authoritative route between its endpoints. Context changes (0) matter for reused object IDs.
    const auto resolve = [&](LO* context, int oid) -> LO* {
        if (oid <= 0 || !context) return nullptr;
        LO* hit = nullptr;
        if (CploFindSwNearest(context,oid,&hit) == 1 && hit && m_mpobj.count(hit) &&
            !hit->fSpareNs && !(hit->ploNsRow && hit->ploNsRow->fSpareNs)) return hit;
        // The editor can load a scene without installing it as the game's global world.
        // In that case accept only a unique match in this instance, or a unique world object.
        LO* local = nullptr;
        LO* only = nullptr;
        int localCount = 0, count = 0;
        for (const auto& candidate : m_psw->aploAll)
        {
            LO* obj = candidate.get();
            if (obj->oid != oid || obj->fSpareNs || (obj->ploNsRow && obj->ploNsRow->fSpareNs)) continue;
            only = obj; ++count;
            if ((context->ploNs && obj->ploNs == context->ploNs) ||
                (context->ploNsRow && obj->ploNsRow == context->ploNsRow) ||
                (context->oidInstance > 0 && obj->oidInstance == context->oidInstance))
            { local = obj; ++localCount; }
        }
        return localCount == 1 ? local : count == 1 && !only->ploNs && only->oidInstance < 0 ? only : nullptr;
    };
    std::set<LO*> drawn;
    const auto drawPatrol = [&](LO* actor, bool emphasis) {
        const auto* guard = PguardFromLo(actor);
        CMDLIST* list = guard ? guard->pcmdlistPatrol : nullptr;
        if (!list && FIsLoDerivedFrom(actor,sly3::CID_GUARD))
        {
            int oid = 0;
            if (FOptionInt(actor,EDEOPID(273),oid)) list = dynamic_cast<CMDLIST*>(resolve(actor,oid));
        }
        if (!list) return;
        LO* context = list;
        for (const auto& command : list->acmd)
        {
            if (!command) continue;
            if (command->op == 0) { context = resolve(context,command->oid); continue; }
            if (command->op != 6) continue;
            LO* path = resolve(context,command->oid);
            PATHDATA data;
            if (!path || drawn.count(path) || FHidden(path) || !FPathLive(path,data) || data.apos.size() < 2) continue;
            drawn.insert(path);
            DrawCurve(path,emphasis ? 0x5BE4CB : 0x699DAB,emphasis ? 2.5f : 1.3f);
        }
    };
    for (const auto& pin : pins)
        if (pin.selected || (hot && hot->shown == &pin)) drawPatrol(pin.actor,true);
    if (m_fAllPatrols)
        for (const auto& pin : pins) drawPatrol(pin.actor,false);

    bool present[] = {false,false,false,!drawn.empty()};
    const Group* focused = hot;
    for (const auto& group : groups)
    {
        const auto& mark = *group.shown;
        const auto p = mark.at;
        const bool active = mark.selected || &group == hot;
        if (!hot && mark.actor == m_plSel) focused = &group;
        present[mark.kind] = true;
        if (m_fScripted) m_sceneTestPoints.try_emplace(keys[mark.kind],p);
        dl->AddCircleFilled(p,active ? 9.f : 6.8f,ink,18);
        symbol(mark.kind,p,active ? 6.5f : 5.2f);
        if (active) dl->AddCircle(p,8.5f,mark.selected ? gold : white,20,1.8f);
        if (group.members.size() > 1)
        {
            dl->AddCircleFilled({p.x+5,p.y-5},3.6f,ink,12);
            dl->AddCircleFilled({p.x+5,p.y-5},2.f,white,12);
        }
    }

    // Only the active categories occupy legend space. Keep the opposite corner clear for the scale.
    const char* names[] = {nl ? "Bewaker" : "Guard","NPC",nl ? "Spawnpunt" : "Spawner",nl ? "Patrouille" : "Patrol"};
    float x = lo.x+10, bottom = hi.y-10, right = hi.x-146;
    const float h = ImGui::GetTextLineHeight()+10.f;
    if (hi.y-lo.y > 105.f && !(hot && hot->shown->at.y > bottom-h-28))
        for (int i=0; i<4; ++i)
        {
            if (!present[i]) continue;
            const auto extent = ImGui::CalcTextSize(names[i]);
            const float width = extent.x+33.f;
            if (x+width > right) break;
            dl->AddRectFilled({x,bottom-h},{x+width,bottom},ink,5.f);
            symbol(Kind(i),{x+12,bottom-h*.5f},5.7f);
            dl->AddText({x+23,bottom-h+5},white,names[i]);
            x += width+4.f;
        }
    if (focused && hi.x-lo.x > 90.f && hi.y-lo.y > 2*h+31.f)
    {
        const auto& mark = *focused->shown;
        const ImVec2 p = mark.at;
        std::string text = NameOfObject(mark.actor);
        if (text.empty()) text = names[mark.kind];
        if (focused->members.size() > 1)
            text += "   " + std::to_string(focused->members.size()) + (nl ? " hier" : " here");
        const float maxText = hi.x-lo.x-32.f;
        if (ImGui::CalcTextSize(text.c_str()).x > maxText)
        {
            do {
                const auto tail = text.find_last_not_of(" ");
                if (tail == std::string::npos) { text.clear(); break; }
                auto cut = tail;
                while (cut > 0 && (static_cast<unsigned char>(text[cut]) & 0xC0) == 0x80) --cut;
                text.resize(cut);
            } while (!text.empty() && ImGui::CalcTextSize(text.c_str()).x+ImGui::CalcTextSize("...").x > maxText);
            text += "...";
        }
        const float w = ImGui::CalcTextSize(text.c_str()).x+16.f;
        const float left = std::clamp(p.x-w*.5f,lo.x+5.f,hi.x-w-5.f);
        const float top = p.y-h-13.f >= lo.y+4.f ? p.y-h-13.f : p.y+13.f;
        dl->AddRectFilled({left,top},{left+w,top+h},ink,5.f);
        dl->AddText({left+8,top+5},mark.selected ? gold : white,text.c_str());
    }
    dl->PopClipRect();
    return false;
}
} // namespace edimpl
#endif
