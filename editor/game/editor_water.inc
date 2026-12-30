// Sly 3 water authoring. Flow is the local velocity read by the native water physics (water.cpp).
#include <bit>
#include <charconv>
#include <cctype>
#include <cstring>

glm::vec3 VelWaterAtPoint(ALO* water, const glm::vec3& pos);

namespace edimpl
{
namespace
{
constexpr int kFlowOption = 928;
constexpr int kVectorKind = 2;
constexpr std::size_t kFlowBytes = 3 * sizeof(float);
constexpr uint32_t kFlowOffset = 0x140;

bool FWaterFlowDescriptor()
{
    int kind = 0, flags = 0;
    if (!FEditorOptionInfo(kFlowOption, kind, flags) || kind != kVectorKind || (flags & 0x2580) != 0x80)
        return false;
    const OPTFIELDKEY key = Sly3OptionFieldKey(kFlowOption);
    return key.fValid && key.pfnGet == 0 && key.ib == kFlowOffset;
}

glm::vec3 WaterFlow(const ALO* water)
{
    const auto value = [water](uint32_t ib) { return std::bit_cast<float>(water->U32Field3(0, ib, 0)); };
    return {value(kFlowOffset), value(kFlowOffset + 4), value(kFlowOffset + 8)};
}

// The dial is in the water's local XY plane. The center stops horizontal motion.
// A new direction on still water starts at the same speed as the gentle preset.
constexpr float kGentleCurrent = 75.0f;

float CurrentSpeed(const glm::vec3& v) { return std::hypot(v.x, v.y); }

void SetHorizontalCurrent(glm::vec3& v, float speed, float angle)
{
    v.x = speed * std::cos(angle);
    v.y = speed * std::sin(angle);
}

void WaterDial(glm::vec3& v, float size, bool& editing, bool& commit)
{
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##direction", {size, size});
    const bool active = ImGui::IsItemActive();
    const bool hovered = ImGui::IsItemHovered();
    const ImVec2 center(origin.x + size * .5f, origin.y + size * .5f);
    const float r = size * .44f;
    if (active)
    {
        const auto mouse = ImGui::GetMousePos();
        const float dx = mouse.x - center.x, dy = center.y - mouse.y;
        if (std::hypot(dx, dy) < r * .12f) v.x = v.y = 0;
        else
        {
            float angle = std::atan2(dy, dx);
            constexpr float snap = 3.14159265f / 12;
            if (ImGui::GetIO().KeyShift) angle = std::round(angle / snap) * snap;
            const float speed = CurrentSpeed(v);
            SetHorizontalCurrent(v, speed > 0 ? speed : kGentleCurrent, angle);
        }
        editing = true;
    }
    commit |= ImGui::IsItemDeactivated();
    if (hovered || active) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    if (!active) EdTip(T("Drag to aim the current. Hold Shift to snap to 15 degrees. Click the center to stop horizontal flow."));

    auto* dl = ImGui::GetWindowDrawList();
    const auto accent = st::u32(st::focus);
    dl->AddCircleFilled(center, r, st::u32(st::input), 48);
    dl->AddCircle(center, r, hovered || active ? accent : st::u32(st::borderStrong), 48, 1.5f);
    for (int i = 0; i < 24; ++i)
    {
        const float a = i * (3.14159265f / 12);
        const float c = std::cos(a), s = std::sin(a);
        float inner = r * (i % 6 == 0 ? .8f : .91f);
        dl->AddLine({center.x + c * inner, center.y + s * inner}, {center.x + c * r, center.y + s * r},
            st::u32(i % 6 == 0 ? st::text2 : st::muted));
    }
    const float speed = CurrentSpeed(v);
    if (speed > 0 && std::isfinite(speed))
    {
        const float dx = v.x / speed, dy = -v.y / speed;
        auto at = [&](float t, float side) {
            return ImVec2(center.x + r * (dx * t - dy * side), center.y + r * (dy * t + dx * side));
        };
        // Motion indicates direction and relative speed, not a simulation of the surface.
        const float phase = float(std::fmod(ImGui::GetTime() * std::clamp(speed / 180.f, .3f, 3.f), 1.0));
        for (int lane = -2; lane <= 2; ++lane)
            for (int i = 0; i < 4; ++i)
            {
                const float along = (i + phase) * .38f - .76f;
                const float side = lane * .26f;
                if (along * along + side * side < .58f)
                    dl->AddLine(at(along - .08f, side), at(along + .08f, side), st::u32(st::accent, .58f), 1.8f);
            }
        dl->AddLine(center, at(.58f, 0), accent, 3);
        dl->AddTriangleFilled(at(.84f, 0), at(.52f, .14f), at(.52f, -.14f), accent);
    }
    dl->AddCircleFilled(center, 4, speed > 0 ? accent : st::u32(st::text2));
    const auto axis = [&](const char* text, float x, float y) {
        const ImVec2 extent = ImGui::CalcTextSize(text);
        dl->AddText({x - extent.x * .5f, y - extent.y * .5f}, st::u32(st::text), text);
    };
    axis("+Y", center.x, origin.y + ImGui::GetFontSize() * .5f);
    axis("+X", origin.x + size - ImGui::CalcTextSize("+X").x * .5f, center.y);
}
} // namespace

bool CEditor::FOwnWater(const LO* object) const
{
    // The loader preserves the serialized group as ichannel, even when igrp is -1.
    if (!object || object->Cid() != EDCID(0x59) || object->ichannel < 0 || std::size_t(object->ichannel) >= m_index.groups.size())
        return false;
    const ce::GroupInfo& group = m_index.groups[std::size_t(object->ichannel)];
    if (!group.level) return false;
    const auto it = m_mpobj.find(object);
    if (it == m_mpobj.end() || it->second.iobjrec < 0 || std::size_t(it->second.iobjrec) >= m_rec.aobj.size())
        return false;
    const EDITOBJREC& record = m_rec.aobj[std::size_t(it->second.iobjrec)];
    return record.plo == object && record.depth == 0 && !group.objectsPart.empty() && it->second.relRecord == group.objectsPart;
}

ALO* CEditor::PwaterOwned(int oid, int group) const
{
    ALO* result = nullptr;
    for (ALO* object : m_ownedWater)
    {
        if (object->oid != oid || (group >= 0 && object->ichannel != group)) continue;
        if (result && result != object) return nullptr;
        result = object;
    }
    return result;
}

void CEditor::SelectAllWater(ALO* primary)
{
    if (!primary || m_waterSurfaces.empty()) return;
    if (!FOwnWater(primary) && !m_ownedWater.empty()) primary=m_ownedWater.front();
    m_asel.assign(m_waterSurfaces.begin(),m_waterSurfaces.end());
    Select(primary);
}

bool CEditor::AllWaterSelected() const
{
    return m_waterSurfaces.size()>1 && m_asel.size()==m_waterSurfaces.size() &&
        std::all_of(m_asel.begin(),m_asel.end(),[](LO* p){return p && p->Cid()==EDCID(0x59) && p->oid>0;});
}

void CEditor::SyncWaterCurrent()
{
    auto& e=m_atmosphere;
    if (!e.water || !e.waterOid) return;
    if (ALO* anchor=PwaterOwned(e.waterOid,e.waterGroup))
        e.waterFlow=glm::clamp(glm::vec2(glm::mat3(MatWorld(anchor))*WaterFlow(anchor)),glm::vec2(-5000.f),glm::vec2(5000.f));
}

// Patch each Objects.bin once, even when it contains many volumes. Water flows
// have a native live setter, so adding a missing vector need not rebuild the
// scene, lighting, thumbnails or GPU buffers on the slider's release.
bool CEditor::FSetWaterFlow(ALO* water, const glm::vec3& flow, bool all)
{
    if (!FOwnWater(water) || !FWaterFlowDescriptor() || m_proj.editing())
    {
        Status(T("Select a level-owned water surface with a supported flow field."));
        return false;
    }
    const auto invalid=[&]() {
        Status(T("The stored water flow does not match the native descriptor."));
        return false;
    };
    struct Edit {
        ALO* target;
        glm::vec3 before, after;
        size_t world, file, sizeField;
        bool insert;
        std::string part;
    };
    std::vector<Edit> edits;
    std::map<std::string,std::vector<uint8_t>> parts;
    const auto targets=all ? m_ownedWater : std::vector<ALO*>{water};
    for (ALO* target : targets)
    {
        const auto& object=m_mpobj.at(target);
        const auto& record=m_rec.aobj[object.iobjrec];
        // The shared dial is in world space. Individual volumes keep their local XYZ controls.
        const auto value=all ? glm::inverse(glm::mat3(MatWorld(target)))*flow : flow;
        if (!std::isfinite(value.x) || !std::isfinite(value.y) || !std::isfinite(value.z))
        {
            Status(T("Water flow requires three finite numbers."));
            return false;
        }
        const auto before=WaterFlow(target);
        if (value==before) continue;
        const int field=IfieldOption(target,kFlowOption);
        const bool insert=field<0;
        size_t world=record.ibOptions;
        if (!insert)
        {
            const auto& stored=m_rec.afield[field];
            if (stored.k!=kVectorKind || stored.ibEnd<stored.ib || stored.ibEnd-stored.ib!=kFlowBytes) return invalid();
            world=stored.ib;
        }
        else if (!world)
        {
            // Older loader records only know the offsets just after each option ID.
            size_t first=SIZE_MAX;
            for (int i : object.aiopt) first=std::min(first,m_rec.afield[i].ib);
            for (int i : object.aiarr) first=std::min(first,m_rec.afield[i].ib);
            if (first==SIZE_MAX || first<2) return invalid();
            world=first-2;
        }
        std::string rel;
        size_t file=0,body=0;
        const size_t count=insert ? 2 : kFlowBytes;
        if (world<record.ibBody || world+count>record.ibBody+record.cb ||
            !FLocate(record.ibBody,record.cb,rel,body) || rel!=object.relRecord || body<4 ||
            !FLocate(world,count,rel,file) || rel!=object.relRecord || file!=body+(world-record.ibBody))
            return invalid();
        auto [it,first]=parts.try_emplace(rel);
        auto& bytes=it->second;
        if (first)
        {
            const auto* part=m_proj.partRef(rel);
            if (!part) return invalid();
            bytes=*part;
        }
        if (body+record.cb>bytes.size() || file<2) return invalid();
        uint32_t size=0;
        int16_t id=0;
        std::memcpy(&size,bytes.data()+body-4,4);
        std::memcpy(&id,bytes.data()+file-(insert ? 0 : 2),2);
        if (size!=record.cb || size>INT32_MAX-14 || (!insert && id!=kFlowOption)) return invalid();
        if (insert)
        {
            auto starts=[&](int i) { const auto& f=m_rec.afield[i]; return f.ib==world+2 && f.eopid==id; };
            if (id!=-1 && !std::any_of(object.aiopt.begin(),object.aiopt.end(),starts) &&
                !std::any_of(object.aiarr.begin(),object.aiarr.end(),starts)) return invalid();
        }
        edits.push_back({target,before,value,world,file,body-4,insert,rel});
    }
    if (edits.empty()) return true;
    constexpr size_t added=2+kFlowBytes;
    std::vector<size_t> inserted;
    std::sort(edits.begin(),edits.end(),[](const Edit& a,const Edit& b){return a.world>b.world;});
    for (const auto& edit : edits)
    {
        auto& bytes=parts.at(edit.part);
        if (edit.insert)
        {
            uint32_t size=0;
            std::memcpy(&size,bytes.data()+edit.sizeField,4);
            size+=added;
            std::memcpy(bytes.data()+edit.sizeField,&size,4);
            const int16_t id=kFlowOption;
            bytes.insert(bytes.begin()+edit.file,added,0);
            std::memcpy(bytes.data()+edit.file,&id,2);
            inserted.push_back(edit.world);
        }
        std::memcpy(bytes.data()+edit.file+(edit.insert ? 2 : 0),glm::value_ptr(edit.after),kFlowBytes);
    }
    const auto label=all ? Fmt(EnvText("Stroming voor %zu wateroppervlakken","Set flow for %zu water surfaces"),edits.size())
                         : Fmt(T("Set water flow (%d)"),water->oid);
    // Keep structural undo/redo for the persisted history format, including mixed
    // old/new fields. No live object or offset changes until all parts validate.
    m_proj.begin(label,true);
    for (auto& [rel,bytes] : parts)
        if (!m_proj.setPart(rel,std::move(bytes))) { m_proj.cancel(); return invalid(); }
    for (size_t i=0;i<edits.size();++i)
    {
        const auto& edit=edits[i];
        if (!FEditorApplyOption(edit.target,kFlowOption,glm::value_ptr(edit.after),kFlowBytes,nullptr) ||
            WaterFlow(edit.target)!=edit.after)
        {
            m_proj.cancel();
            for (size_t j=0;j<=i;++j)
            {
                const auto& old=edits[j];
                FEditorApplyOption(old.target,kFlowOption,glm::value_ptr(old.before),kFlowBytes,nullptr);
                if (old.insert) std::erase_if(old.target->aopt,[](const auto& opt){return opt.eopid==kFlowOption;});
            }
            Status(T("The native water flow did not match the applied values."));
            return false;
        }
    }

    if (!inserted.empty())
    {
        // The recorder uses a virtual world offset, FLocate maps it to a part.
        // Shift existing bytes, keep exclusive ends and option-list starts on
        // their original side of each insertion, then register the new fields.
        std::reverse(inserted.begin(),inserted.end());
        auto offset=[&](size_t at,bool inclusive=true) {
            const auto it=inclusive ? std::upper_bound(inserted.begin(),inserted.end(),at)
                                    : std::lower_bound(inserted.begin(),inserted.end(),at);
            return at+added*size_t(it-inserted.begin());
        };
        auto fileOffset=[&](const std::string& rel,size_t at) {
            if (!parts.count(rel)) return at;
            size_t next=at;
            for (const auto& edit : edits) if (edit.insert && edit.part==rel && edit.file<at) next+=added;
            return next;
        };
        for (auto& seg : m_aseg)
        {
            const auto start=offset(seg.ibWorld,false);
            seg.cb=offset(seg.ibWorld+seg.cb,false)-start;
            seg.ibWorld=start;
            seg.ibFile=fileOffset(seg.rel,seg.ibFile);
        }
        for (auto& r : m_rec.aobj)
        {
            const auto body=offset(r.ibBody,false);
            r.cb=offset(r.ibBody+r.cb,false)-body;
            r.ibBody=body;
            r.ibRecord=offset(r.ibRecord);
            r.ibMatrix=offset(r.ibMatrix);
            r.ibList=offset(r.ibList);
            r.ibOptions=offset(r.ibOptions,false);
        }
        for (auto& f : m_rec.afield) { f.ib=offset(f.ib); f.ibEnd=offset(f.ibEnd,false); }
        for (auto& [key,o] : m_mpobj) o.ibRecordFile=fileOffset(o.relRecord,o.ibRecordFile);
        auto rekey=[&](auto& transforms) {
            // Every key moves to the right. Reuse existing map nodes, largest first.
            auto next=transforms.end();
            while (next!=transforms.begin())
            {
                auto at=std::prev(next);
                if (at->first<inserted.front()) break;
                auto node=transforms.extract(at);
                node.key()=offset(node.key());
                next=transforms.insert(next,std::move(node));
            }
        };
        rekey(m_loadedTransform);
        rekey(m_mpProxyApplied);
        for (auto& [pl,mat] : m_adragSel) pl.ibMat=offset(pl.ibMat);
        for (const auto& edit : edits) if (edit.insert)
        {
            const size_t ib=offset(edit.world,false)+2;
            auto& o=m_mpobj.at(edit.target);
            o.aiopt.push_back(int(m_rec.afield.size()));
            m_rec.afield.push_back({edit.target,EDITFK_Option,0,kFlowOption,kVectorKind,ib,ib+kFlowBytes});
        }
    }
    m_proj.end();
    if (all || (m_atmosphere.waterOid==water->oid && m_atmosphere.waterGroup==water->ichannel))
        SyncWaterCurrent();
    Status(label);
    return true;
}
bool CEditor::DrawWaterTab(ALO* inspected)
{
    if (!FWaterFlowDescriptor())
    {
        ImGui::TextWrapped("%s", T("Water flow is unavailable in this game edition."));
        return false;
    }
    ALO* water = inspected;
    bool inlineHistory = false;
    const float width = ImGui::GetContentRegionAvail().x;
    const auto& style = ImGui::GetStyle();
    const float gap = style.ItemSpacing.x;
    const float h = ImGui::GetFrameHeightWithSpacing();
    auto buttonSize = [&](const char* label) { return ImGui::CalcTextSize(label).x + style.FramePadding.x * 2; };
    const auto& waters=m_waterSurfaces;
    const int surfaceCount=int(waters.size());
    bool all = !inspected && AllWaterSelected();
    if (!inspected)
    {
        if (waters.empty())
        {
            DrawEnvironment(14);
            ImGui::TextWrapped("%s", T("No level-owned water surfaces are available."));
            return false;
        }

        // Preview the first candidate without taking the user's scene selection until they interact.
        water = std::find(waters.begin(),waters.end(),m_plSel)!=waters.end() ? static_cast<ALO*>(m_plSel)
              : !m_ownedWater.empty() ? m_ownedWater.front() : waters.front();
        if (all && !FOwnWater(water) && !m_ownedWater.empty()) water=m_ownedWater.front();
        const auto allLabel=Fmt(EnvText("Alle wateroppervlakken (%d)","All water surfaces (%d)"),surfaceCount);
        const float historyWidth = buttonSize(T("Undo")) + buttonSize(T("Redo")) + 2 * gap;
        const float pickerWidth = width - buttonSize(T("Frame")) - gap;
        inlineHistory = pickerWidth - historyWidth > 185;
        const auto name = [&](const ALO* item) {
            const auto group=std::size_t(item->ichannel);
            const char* title=group<m_index.groups.size() ? m_index.groups[group].name.c_str() : "-";
            if (!FOwnWater(item) && item->oidInstance>=0) return Fmt("#%d · %d   %s",item->oid,item->oidInstance,title);
            return Fmt("#%d   %s", item->oid, title);
        };
        ImGui::SetNextItemWidth(std::max(60.f, pickerWidth - (inlineHistory ? historyWidth : 0)));
        if (ImGui::BeginCombo("##water-surface", all ? allLabel.c_str() : name(water).c_str(), ImGuiComboFlags_HeightLarge))
        {
            static thread_local char search[80]{};
            if (ImGui::IsWindowAppearing()) search[0] = 0;
            ImGui::SetNextItemWidth(-FLT_MIN);
            ImGui::InputTextWithHint("##filter", T("Find surface by group or ID"), search, sizeof search);
            bool any = false;
            for (ALO* item : waters)
            {
                const auto title = name(item);
                if (*search && std::search(title.begin(), title.end(), search, search + std::strlen(search),
                    [](unsigned char a, unsigned char b) { return std::tolower(a) == std::tolower(b); }) == title.end()) continue;
                any = true;
                ImGui::PushID(item);
                if (ImGui::Selectable(title.c_str(), !all && item == water))
                {
                    water = item;
                    all = false;
                    SelectOnly(item);
                    if (m_atmosphere.water && m_atmosphere.waterOid) SetWaterAnchor(item);
                }
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s\nZ %.1f cm   |   %.1f cm/s", title.c_str(),
                    PosWorld(item).z, CurrentSpeed(WaterFlow(item)));
                ImGui::PopID();
            }
            if (!any) ImGui::TextWrapped("%s", T("No matching water surfaces."));
            ImGui::EndCombo();
        }
        EdTip(EnvText("Kies één wateroppervlak.","Choose one water surface."));
        ImGui::SameLine();
        ImGui::BeginDisabled(!FHasMatrix(water));
        if (ImGui::Button(T("Frame"))) { if (!all) SelectOnly(water); FrameSelected(); }
        ImGui::EndDisabled();
        EdTip(T("Center the scene camera on this water volume."));
    }
    else if (!FOwnWater(water))
    {
        ImGui::TextWrapped("%s", T("Select a level-owned water surface with a supported flow field."));
        return false;
    }
    int history = 0;
    auto historyButtons = [&] {
        ImGui::BeginDisabled(!m_proj.canUndo());
        if (ImGui::Button(T("Undo"))) history = -1;
        ImGui::EndDisabled();
        if (m_proj.canUndo()) EdTip(m_proj.history().back().label.c_str());
        ImGui::SameLine();
        ImGui::BeginDisabled(!m_proj.canRedo());
        if (ImGui::Button(T("Redo"))) history = 1;
        ImGui::EndDisabled();
        if (m_proj.canRedo()) EdTip(m_proj.redoHistory().back().label.c_str());
    };
    if (inlineHistory) { ImGui::SameLine(); historyButtons(); }
    if (!inspected)
    {
        const auto pick=Fmt(EnvText("Selecteer al het water (%d)","Select all water (%d)"),surfaceCount);
        if (ImGui::Button(pick.c_str(),{-FLT_MIN,0.f}))
        {
            if (!FOwnWater(water) && !m_ownedWater.empty()) water=m_ownedWater.front();
            if (SetWaterAnchor(water,true)) { SelectAllWater(water); all=AllWaterSelected(); }
        }
        EdTip(EnvText("Pas het effect toe op alle vlakken en bewerk hun stroming samen.",
                      "Apply the effect to all surfaces and edit their currents together."));
        if (all && waters.size()!=m_ownedWater.size())
            ImGui::TextWrapped(EnvText("Visueel: %zu / fysiek bewerkbaar: %zu","Visual: %zu / editable currents: %zu"),
                               waters.size(),m_ownedWater.size());
        ImGui::Separator();
        DrawEnvironment(14,water);
        all=AllWaterSelected();
        if (!FOwnWater(water))
        {
            ImGui::TextWrapped("%s",EnvText("Dit gedeelde object heeft alleen een visueel effect.",
                                            "Only the visual effect can be edited on this shared object."));
            if (!inlineHistory) historyButtons();
            if (history<0) Undo();
            if (history>0) Redo();
            return history!=0;
        }
        ImGui::TextUnformatted(EnvText("Stroming in het spel","In-game current"));
    }

    // Keep a drag local to this surface. On release the entire gesture becomes one undo step.
    ImGui::PushID(water);
    ImGuiStorage* state = ImGui::GetStateStorage();
    const auto dragFrame = ImGui::GetID("drag-frame");
    const bool pending = state->GetInt(dragFrame, -2) == ImGui::GetFrameCount() - 1;
    const glm::vec3 original = all ? glm::mat3(MatWorld(water))*WaterFlow(water) : WaterFlow(water);
    const float originZ = PosWorld(water).z;
    glm::vec3 flow = original;
    float height = originZ;
    if (pending)
    {
        flow = {state->GetFloat(ImGui::GetID("drag-x")), state->GetFloat(ImGui::GetID("drag-y")),
                state->GetFloat(ImGui::GetID("drag-z"))};
        height = state->GetFloat(ImGui::GetID("drag-height"));
    }
    bool editing = false, commit = false, move = false;
    const float label = std::max({ImGui::CalcTextSize(T("Speed")).x, ImGui::CalcTextSize(T("Heading")).x,
                                  ImGui::CalcTextSize(T("Height")).x});
    const float dial = std::min(h * 3.65f, std::max(78.f, width * .33f));
    const bool stacked = width < dial + label + 105 + gap * 2;
    const bool wide = width >= dial + label + 165 + 310;
    const float fieldsWidth = stacked ? width : wide ? std::min(320.f, (width - dial - gap * 2) * .46f) : width - dial - gap;
    WaterDial(flow, dial, editing, commit);
    if (!stacked) ImGui::SameLine();
    ImGui::BeginGroup();
    // SameLine offsets are relative to the current group, including when it sits beside the dial.
    const float inputX = label + gap;
    auto field = [&](const char* title, const char* id, float& value, float step, const char* format, bool placement) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(title);
        ImGui::SameLine(inputX);
        ImGui::SetNextItemWidth(std::max(52.f, fieldsWidth - label - gap));
        const bool changed = ImGui::DragFloat(id, &value, step, 0, 0, format);
        editing |= ImGui::IsItemActive();
        if (ImGui::IsItemDeactivatedAfterEdit())
        {
            if (placement) move = true;
            else commit = true;
        }
        return changed;
    };
    float speed = CurrentSpeed(flow);
    float angle = glm::degrees(std::atan2(flow.y, flow.x));
    if (field(T("Speed"), "##speed", speed, 1, "%.1f cm/s", false))
        SetHorizontalCurrent(flow, std::max(0.f, speed), glm::radians(angle));
    EdTip(all ? EnvText("Snelheid in wereldcoördinaten.","Speed in world coordinates.") :
                T("Horizontal speed in local X and Y. Drag or Ctrl-click to type."));
    if (field(T("Heading"), "##angle", angle, 1, "%.1f°", false))
        SetHorizontalCurrent(flow, speed > 0 ? speed : kGentleCurrent, glm::radians(angle));
    EdTip(all ? EnvText("0 graden is +X, 90 graden is +Y in de wereld.","0 degrees is world +X, 90 degrees is world +Y.") :
                T("0 degrees points along local +X. 90 degrees points along +Y."));
    PLACE place;
    const bool movable = !all && FHasMatrix(water) && FPlace(water, place) && !place.fProxy && place.ploLive == water;
    ImGui::BeginDisabled(!movable);
    field(T("Height"), "##height", height, 1, "%.1f cm", true);
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled | ImGuiHoveredFlags_DelayShort))
        ImGui::SetTooltip("%s", all ? EnvText("Kies één oppervlak om de hoogte aan te passen.","Choose one surface to change its height.") :
                                movable ? T("Move the whole water volume along world Z. Separate scenery stays in place.")
                                        : T("This volume has no independent placement in the level."));
    ImGui::EndGroup();

    if (wide) ImGui::SameLine();
    ImGui::BeginGroup();
    const float panelWidth = ImGui::GetContentRegionAvail().x;
    const char* presets[] = {T("Still"), T("Gentle"), T("Fast"), T("Reverse")};
    const float minimum = std::max({buttonSize(presets[0]), buttonSize(presets[1]), buttonSize(presets[2]), buttonSize(presets[3])});
    const int columns = 4 * minimum + 3 * gap <= panelWidth ? 4 : 2 * minimum + gap <= panelWidth ? 2 : 1;
    for (int i = 0; i < 4; ++i)
    {
        if (i % columns) ImGui::SameLine();
        const float button = (panelWidth + gap) / columns - gap;
        if (ImGui::Button(presets[i], {button, 0}))
        {
            if (i == 0) flow = glm::vec3(0);
            else if (i == 3) flow = -flow;
            else SetHorizontalCurrent(flow, i == 1 ? kGentleCurrent : 250.f, std::atan2(flow.y, flow.x));
            commit = true;
        }
        if (inspected && m_fScripted && ImGui::IsItemVisible())
        {
            constexpr const char* actions[] = {"waterstill", "watergentle", "waterfast", "waterreverse"};
            m_detailTestPoints[actions[i]] = details::center();
        }
        const char* hints[] = {T("Stop all local flow."), T("Set horizontal speed to 75 cm/s."),
                               T("Set horizontal speed to 250 cm/s."), T("Reverse all three current components.")};
        EdTip(hints[i]);
    }
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (ImGui::InputFloat3("##flow", glm::value_ptr(flow), "%.2f", ImGuiInputTextFlags_EnterReturnsTrue)) commit = true;
    const auto axes=all ? EnvText("Wereld X, Y, Z in cm/s. Enter past alles toe.","World X, Y, Z in cm/s. Enter applies to all.") :
                          T("Local X, Y, Z in cm/s. Press Enter to apply.");
    EdTip(axes);
    ImGui::TextWrapped("%s", axes);
    ImGui::EndGroup();
    if (!inspected && !inlineHistory) historyButtons();
    const bool stored = IfieldOption(water, kFlowOption) >= 0;
    if (inspected) ImGui::TextDisabled("%s", stored ? T("Custom current") : T("Default current"));
    else ImGui::TextWrapped("%s  ·  %s  ·  %s", Fmt(T("%d surfaces"), surfaceCount).c_str(),
        stored ? T("Custom current") : T("Default current"),
        m_fLibraryRun ? T("Save the project in SlyForge.") : T("Save with Ctrl+S."));

    if (editing && !commit && !move)
    {
        state->SetInt(dragFrame, ImGui::GetFrameCount());
        state->SetFloat(ImGui::GetID("drag-x"), flow.x);
        state->SetFloat(ImGui::GetID("drag-y"), flow.y);
        state->SetFloat(ImGui::GetID("drag-z"), flow.z);
        state->SetFloat(ImGui::GetID("drag-height"), height);
    }
    ImGui::PopID();

    // History and newly inserted options can reload the world. Never use old pointers afterwards.
    if (history)
    {
        const int group = water->ichannel, oid = water->oid;
        const bool selected = m_plSel == water;
        if (history < 0) Undo();
        else Redo();
        if (selected && !all) if (auto* restored = PwaterOwned(oid, group)) SelectOnly(restored);
    }
    else if (move && height != originZ)
    {
        SelectOnly(water);
        FRunWaterOptionCommand({"waterflow", Fmt("height=%.9g", height)});
    }
    else if (commit && (flow != original || all))
    {
        if (!all) SelectOnly(water);
        FSetWaterFlow(water, flow, all);
    }
    else return false;
    return true;
}

void CEditor::FRunWaterOptionCommand(const SCRIPTCMD& command)
{
    if (command.verb == "waterpick")
    {
        if (command.arg=="all")
        {
            if (m_waterSurfaces.empty()) { Status("waterpick: no loaded water"); return; }
            SelectAllWater(m_waterSurfaces.front());
            Status(Fmt("waterpick: %zu surfaces, %zu editable",m_waterSurfaces.size(),m_ownedWater.size()));
            return;
        }
        if (command.arg=="list")
        {
            for (auto* item : m_waterSurfaces)
            {
                auto flow=WaterFlow(item);
                Status(Fmt("water oid=%d group=%d owned=%d stored=%d flow=(%.3f,%.3f,%.3f) shapes=%zu",
                    item->oid,item->ichannel,int(FOwnWater(item)),int(IfieldOption(item,kFlowOption)>=0),
                    flow.x,flow.y,flow.z,item->asoe.size()));
            }
            return;
        }
        const char* end = command.arg.data() + command.arg.size();
        int oid = 0;
        const auto parsed = std::from_chars(command.arg.data(), end, oid);
        ALO* water = parsed.ec == std::errc{} && parsed.ptr == end && oid > 0 ? PwaterOwned(oid) : nullptr;
        if (water) SelectOnly(water);
        else Status("waterpick: no unique level-owned water surface with that OID");
        return;
    }
    ALO* water = FOwnWater(m_plSel) ? static_cast<ALO*>(m_plSel) : nullptr;
    if (!water || !FWaterFlowDescriptor())
    {
        Status("waterflow: select a level-owned water surface with a supported flow field");
        return;
    }
    if (command.arg.starts_with("height="))
    {
        float z = 0;
        int consumed = 0;
        if (std::sscanf(command.arg.c_str(), "height=%f%n", &z, &consumed) != 1
            || std::size_t(consumed) != command.arg.size() || !std::isfinite(z))
        { Status(T("Enter a finite height in centimeters.")); return; }
        PLACE place;
        if (!FHasMatrix(water) || !FPlace(water, place) || place.fProxy || place.ploLive != water)
        { Status(T("This volume has no independent placement in the level.")); return; }
        const glm::mat4 previous = MatPlace(place);
        glm::mat4 world = MatWorld(water);
        if (!(std::abs(glm::determinant(glm::mat3(previous))) > 1e-8f)
            || !(std::abs(glm::determinant(glm::mat3(world))) > 1e-8f))
        { Status(T("The water transform cannot be inverted.")); return; }
        if (world[3].z == z) return;
        world[3].z = z;
        SetPlaceWorld(place, world);
        const auto label = Fmt(T("Move water volume (%d)"), water->oid);
        if (!FRecordPlace(place, label))
        {
            SetPlace(place, previous);
            Status(T("Could not save this water placement."));
            return;
        }
        Status(Fmt("%s  Z %.3f cm", label.c_str(), PosWorld(water).z));
        return;
    }
    if (!command.arg.empty())
    {
        glm::vec3 flow(0.0f);
        int consumed = 0;
        if (std::sscanf(command.arg.c_str(), "%f,%f,%f%n", &flow.x, &flow.y, &flow.z, &consumed) != 3 ||
            std::size_t(consumed) != command.arg.size())
        {
            Status("waterflow: expected x,y,z");
            return;
        }
        FSetWaterFlow(water, flow, AllWaterSelected());
        return;
    }
    const glm::vec3 flow = WaterFlow(water);
    const glm::vec3 effective = VelWaterAtPoint(water, PosWorld(water));
    Status(Fmt("water flow oid=%d group=%d stored=%d local=(%.3f,%.3f,%.3f) at origin=(%.3f,%.3f,%.3f)",
        water->oid, water->ichannel, IfieldOption(water, kFlowOption) >= 0 ? 1 : 0,
        flow.x, flow.y, flow.z, effective.x, effective.y, effective.z));
}
} // namespace edimpl
