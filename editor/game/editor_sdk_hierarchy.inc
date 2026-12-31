#pragma once

#include <nlohmann/json.hpp>
#include <sstream>

namespace edimpl
{
namespace
{
using SceneJson = nlohmann::json;

// Row IDs only identify this load. The SDK also checks the persistent placement
// key and current selection before creating, opening or unlinking any source.
struct ScriptLink {
    unsigned epoch=0;
    int row=0, oid=0, instance=0, state=0;
};
thread_local ScriptLink liveScriptLink;


bool WriteSceneIndicator(const cane::fs::path& directory, const char* name, const SceneJson& value)
{
    const std::string text = value.dump(-1, ' ', false, SceneJson::error_handler_t::replace);
    auto temporary = directory / name;
    temporary += ".tmp";
    return ce::writeFile(temporary, std::vector<uint8_t>(text.begin(), text.end()))
        && cane::atomicReplace(temporary, directory / name);
}
}

void CEditor::PumpSdkSceneHierarchy(const cane::fs::path& directory)
{
    // A DLL session owns its editor thread. Force a republish on every new scene or selection.
    static thread_local uint64_t publishedRevision = 0;
    enum { Workshop = 1, Movable = 2, Proxy = 4, Guard = 8, Use = 16, Collision = 32,
           Task = 64, Trigger = 128, Ai = 256, Light = 512, Water = 1024 };
    auto capabilities = [&](LO* p, OBJTYPE type) {
        PLACE place;
        int bits = Workshop;
        if (FDirectPlace(p, place)) bits |= Movable | (place.fProxy ? Proxy : 0);
        if (FIsLoDerivedFrom(p, sly3::CID_GUARD)) bits |= Guard | Ai;
        if (type == OT_Spawner || type == OT_Swarmer || type == OT_Guard) bits |= Ai;
        if (FIsLoDerivedFrom(p, EDCID(0x23))) bits |= Use;
        if (type == OT_Trigger || type == OT_Volume || type == OT_Sensor || type == OT_Door || type == OT_Button) bits |= Trigger;
        if (type == OT_Task && p->oid > 0) bits |= Task;
        if (type == OT_Light) bits |= Light;
        if (type == OT_Water) bits |= Water;
        if (auto it=m_mpobj.find(p); it!=m_mpobj.end() && it->second.isoes>=0 && !static_cast<ALO*>(p)->asoe.empty())
            bits |= Collision;
        return bits;
    };
    // Only independent, single-shape props. Never modify an entire shared group
    // through one of its placements. LoadAloFromBrx reads count, transform, tag, bit 0.
    auto collider = [&](LO* p, std::string& part, size_t& index) {
        const auto it=m_mpobj.find(p);
        if (it==m_mpobj.end() || it->second.isoes<0 || (TypeOfLo(p)!=OT_Prop && TypeOfLo(p)!=OT_Mesh) || FIsLoDerivedFrom(p,EDCID(0x31)) ||
            static_cast<ALO*>(p)->asoe.size()!=1) return -1;
        const auto& f=m_rec.afield[it->second.isoes];
        const std::vector<uint8_t>* data=nullptr;
        if (f.plo!=p || f.fk!=EDITFK_Soes || f.ibEnd<f.ib+9 || !FFieldBytes(it->second.isoes,9,part,index,data) ||
            (*data)[index]!=1 || (*data)[index+1]!=0) return -1;
        index+=8;
        return int((*data)[index]);
    };
    auto independent = [&](LO* p) {
        PLACE place;
        if (!p || p->oid<=0 || p->oidInstance>=0 || !PloTopLevel(p) || (FPlace(p,place) && place.fProxy)) return false;
        for (const auto& other:m_psw->aploAll)
            if (other.get()!=p && other->oid==p->oid) return false;
        return true;
    };
    // Resolve the native field width from this edition's own option table.
    auto optionWidth = [&](LO* p, int key) {
        const int i=IfieldOption(p,key);
        const int kind = i<0 ? int(g_disc.U32Elf(S3VA(0x2AC880)+uint32_t(key)*sly3::CB_EOPID)) : m_rec.afield[i].k;
        return kind==0 ? 1 : kind==5 || kind==6 ? 4 : 0;
    };
    // An ID is the object's exact ordinal within this load. Native OIDs and instance OIDs are metadata.
    if (m_sdkScenePublished != m_sdkSceneEpoch || m_sdkSceneLanguage != EditorLanguage())
    {
        m_sdkSceneIds.clear();
        m_sdkSceneIds.reserve(m_psw->aploAll.size());
        for (std::size_t n = 0; n < m_psw->aploAll.size(); ++n)
            m_sdkSceneIds.emplace(m_psw->aploAll[n].get(), int(n + 1));

        SceneJson objects = SceneJson::array();
        for (const auto& entry : m_psw->aploAll)
        {
            LO* object = entry.get();
            const auto parent = m_sdkSceneIds.find(object->paloParent);
            // igrp describes the placement. ichannel can identify an instance's stored group.
            int group = object->igrp;
            if (group < 0) group = object->ichannel;
            const std::string groupName = group >= 0 && group < int(m_index.groups.size())
                ? m_index.groups[std::size_t(group)].name : std::string();
            const auto type = TypeOfLo(object);
            int workshop = capabilities(object,type);
            if ((workshop & Collision) && !(workshop & Proxy))
            {
                std::string part;
                size_t index=0;
                if (collider(object,part,index)>=0 && independent(object)) workshop|=2048;
            }
            objects.push_back({
                {"id", m_sdkSceneIds.at(object)}, {"parent", parent == m_sdkSceneIds.end() ? 0 : parent->second},
                {"oid", object->oid}, {"instance", object->oidInstance}, {"group", groupName}, {"groupId", group},
                {"name", NameOfObject(object)}, {"kind", T(InfoOfType(type).plural)}, {"cls", SzClass(object->Cid())},
                {"workshop", workshop}, {"mesh", FIsLoDerivedFrom(object, EDCID(0x30))}, {"meshEditable", FCanEditSdkModel(object)}
            });
            // Keep the ordinal intact for selection and script dispatch.
            auto& row = objects.back();
            if (FUnplacedTemplate(object) || FActorTemplate(object)) row["actorTemplate"] = true;
            LO* target = EditTarget(object);
            const auto placement = m_sdkSceneIds.find(target);
            row["placement"] = placement == m_sdkSceneIds.end() ? 0 : placement->second;
            if (const auto repeated=m_repeatKey.find(target ? target : object); repeated!=m_repeatKey.end())
                row["occurrence"]=repeated->second;
            row["removable"] = target == object && (workshop & Movable) != 0 && CanRemove(object);
        }
        if (!WriteSceneIndicator(directory, "scene-tree.json", {{"epoch", m_sdkSceneEpoch}, {"objects", std::move(objects)}}))
            return;
        m_sdkSceneLanguage = EditorLanguage();
        m_sdkScenePublished = m_sdkSceneEpoch;
        m_sdkScenePrimary = -1;
    }

    if (!m_fSdkSceneHierarchy)
    {
        std::ifstream ready(directory / "scene-tree-ready.txt");
        unsigned epoch = 0;
        if (ready >> epoch && epoch == m_sdkSceneEpoch) m_fSdkSceneHierarchy = true;
    }

    const auto claimed = directory / "scene-command-reading.txt";
    if (cane::atomicReplace(directory / "scene-command.txt", claimed))
    {
        std::ifstream input(claimed);
        unsigned epoch = 0, id = 0;
        std::string action;
        input >> epoch >> id >> action;
        std::string parameters;
        if (action=="workshop") std::getline(input,parameters);
        input.close();
        std::error_code ec;
        cane::fs::remove(claimed, ec);
        if (action=="workshop")
        {
            // Fixed verbs and bounded numeric fields only. Check both placement and
            // revision on the editor thread before using the recorder.
            std::istringstream args(parameters);
            args.imbue(std::locale::classic());
            int nonce=0;
            uint64_t revision=0;
            std::string verb;
            auto apply = [&]() -> const char* {
                if (!(args >> nonce >> revision >> verb) || nonce<=0 || epoch!=m_sdkSceneEpoch) return "stale";
                if (verb=="guards")
                {
                    m_tab=6; m_fDockOpen=true; m_paletteAdvanced=false; m_paletteArea=GA_Guards; m_filterCreate[0]=0;
                    return "";
                }
                if (!id || id>m_psw->aploAll.size() || m_asel.size()!=1 || m_plSel!=m_psw->aploAll[id-1].get() ||
                    revision!=m_proj.revision() || m_proj.editing() || m_axisDrag>=0) return "stale";
                auto* p=m_plSel;
                const int flags=capabilities(p,TypeOfLo(p));
                std::string error;
                if (verb=="inspect")
                {
                    m_fDockOpen=false; m_overlayInspector=true; m_detailSearch[0]=0; m_detailPrevious=nullptr;
                    FrameSelected();
                    return "";
                }
                if ((verb=="move" || verb=="ground") && (flags & Movable))
                {
                    PLACE pl;
                    if (!FDirectPlace(p,pl)) return "unavailable";
                    glm::vec3 delta(0);
                    if (verb=="ground")
                    {
                        const auto origin=PosWorld(pl.ploLive);
                        glm::vec3 hit;
                        if (!FSnapDown(origin,hit)) return "floor";
                        delta.z=hit.z-origin.z;
                    }
                    else if (!(args>>delta.x>>delta.y>>delta.z)) return "number";
                    if (!std::isfinite(glm::length(delta)) || glm::length(delta)>1000000) return "number";
                    if (glm::length(delta)<0.001f) return "unchanged";
                    ArrangeSelection(Arrangement::Move,0,delta);
                }
                else if (verb=="unique" && (flags & Proxy))
                {
                    if (!FMakeUnique(p,error)) return "unavailable";
                }
                else if (!independent(p)) return "shared";
                else if (verb=="collision")
                {
                    std::string part;
                    size_t index=0;
                    const int old=collider(p,part,index);
                    if (old<0) return "unavailable";
                    const uint8_t value=uint8_t(old^1);
                    m_proj.begin("Collision "+std::to_string(p->oid),true);
                    if (!m_proj.patch(part,index,&value,1)) { m_proj.cancel(); return "unavailable"; }
                    m_proj.end();
                    Reload(0);
                }
                else if (verb=="link" && (flags & Use))
                {
                    int values[3]={};
                    if (!(args>>values[0]>>values[1]) || values[0]<=0 || values[1]<0 || values[1]>5 ||
                        !FAddLink(p,0,values,error)) return "link";
                }
                else if ((verb=="health" || verb=="hostile" || verb=="recover") && (flags & Guard))
                {
                    const int key=verb=="health"?937:verb=="hostile"?382:354;
                    int32_t value=0;
                    const int width=optionWidth(p,key);
                    if (!(args>>value) || (key==937 ? value<1 || value>9999 || width!=4 : value<0 || value>1 || !width))
                        return "number";
                    const int i=IfieldOption(p,key);
                    const std::string label=StrOption(key)+" ("+std::to_string(p->oid)+")";
                    if (i>=0)
                    {
                        int old=0;
                        if (!FOptionInt(p,key,old)) return "unavailable";
                        if (old==value) return "unchanged";
                        if (!FSetOption(i,&value,width,label)) return "unavailable";
                    }
                    else
                    {
                        std::vector<uint8_t> bytes(width);
                        std::memcpy(bytes.data(),&value,width);
                        if (!FAddOption(p,key,bytes,label)) return "unavailable";
                    }
                }
                else return "unavailable";
                return m_proj.revision()!=revision && m_proj.redoHistory().empty() ? "" : "unavailable";
            };
            const std::string issue=apply();
            WriteSceneIndicator(directory,"workshop-result.json",{{"nonce",nonce},{"error",issue},{"revision",m_proj.revision()}});
        }
        else if (epoch == m_sdkSceneEpoch)
        {
            if (action == "filters") m_fSdkSceneFilters = !m_fSdkSceneFilters;
            else if (action == "show-all") ShowAll();
            else if (id > 0 && id <= m_psw->aploAll.size())
            {
                LO* object = m_psw->aploAll[id - 1].get();
                if (action=="select" || action=="frame" || action=="toggle") object=SceneModelOwner(object);
                if (action == "toggle") ToggleSelected(object);
                else if (action == "place-copy")
                {
                    // One epoch-bound request, one source record. A failed copy
                    // must leave the clipboard and any prior selection untouched.
                    PLACE source;
                    if (StudioPreviewActive() || !FDirectPlace(object,source) || source.iobjrec<0 ||
                        std::size_t(source.iobjrec)>=m_rec.aobj.size() ||
                        (!source.fProxy && m_rec.aobj[source.iobjrec].plo!=object))
                    {
                        Status(EditorLanguage()=="nl" ? "Kies eerst één bewerkbare plaatsing." : "Select one editable placement first.");
                        return;
                    }
                    glm::vec3 at=m_cam.pos+m_cam.Dir()*800.f,hit;
                    if (m_top.active)
                    {
                        const auto& view=m_forgeLayout.viewport;
                        if (!AimPlacement((view.min.x+view.max.x)*.5f,(view.min.y+view.max.y)*.5f,at))
                        {
                            Status(EditorLanguage()=="nl" ? "Kies een oppervlak met rechts en gebruik Plak hier." :
                                "Right-click a surface and choose Paste here.");
                            return;
                        }
                    }
                    else
                    {
                        if (FSnapDown(at,hit)) at=hit;
                        at=glm::vec3(SnapMove(at.x),SnapMove(at.y),at.z);
                    }
                    std::string error;
                    if (!CopyRecord(source.iobjrec,CopyGroup(),&at,true,error)) { Status(error); return; }
                    SyncSelection();
                    m_gizmo=0;
                    m_tool=1;
                }
                else
                {
                    if (action == "select" || !FSelected(object)) SelectOnly(object);
                    else Select(object);
                    if (action == "frame" || action == "select") FrameSelected();
                    else if (action == "copy") CopySelection();
                    else if (action == "duplicate") DuplicateSelection();
                    else if (action == "delete") DeleteSelection();
                    else if (action == "hide") HideSelection(true);
                    else if (action == "isolate") IsolateSelection();
                    else if (action == "same-type")
                    {
                        const auto type = TypeOfLo(object);
                        SelectWhere([&](LO* other) { return TypeOfLo(other) == type && FSelectable(other); }, false);
                    }
                    else if (action == "edit-model")
                    {
                        if (FCanEditSdkModel(object)) RequestSdkModelEdit(object);
                        else Status(T("Requires stored static geometry with one native shader."));
                    }
                }
            }
        }
        if (m_sdkScenePublished != m_sdkSceneEpoch) return;
    }

    std::vector<int> selected;
    selected.reserve(m_asel.size());
    const auto primary = m_sdkSceneIds.find(m_plSel);
    const int primaryId = primary == m_sdkSceneIds.end() ? 0 : primary->second;
    for (const LO* object : m_asel)
        if (const auto found = m_sdkSceneIds.find(object); found != m_sdkSceneIds.end()) selected.push_back(found->second);
    static thread_local double scriptPoll=0;
    if (primaryId!=m_sdkScenePrimary || m_sdkScenePublished!=liveScriptLink.epoch || ImGui::GetTime()>=scriptPoll)
    {
        scriptPoll=ImGui::GetTime()+0.22;
        ScriptLink key;
        key.epoch=m_sdkScenePublished;
        if (primaryId && selected.size()==1)
        {
            std::ifstream input(directory / "actor-status.txt");
            ScriptLink incoming;
            if (input >> incoming.epoch >> incoming.row >> incoming.oid >> incoming.instance >> incoming.state &&
                incoming.epoch==m_sdkScenePublished && incoming.row==primaryId &&
                incoming.oid==m_plSel->oid && incoming.instance==m_plSel->oidInstance)
                key=incoming;
        }
        liveScriptLink=key;
    }
    if (selected==m_sdkSceneSelection && primaryId==m_sdkScenePrimary && publishedRevision==m_proj.revision()) return;
    SceneJson details={{"revision",m_proj.revision()}, {"undo",!m_proj.history().empty()}, {"redo",!m_proj.redoHistory().empty()}};
    if (primaryId && selected.size()==1)
    {
        auto* p=m_plSel;
        PLACE pl;
        if (FDirectPlace(p,pl))
        {
            const auto v=PosWorld(pl.ploLive);
            if (std::isfinite(glm::length(v))) details["position"]={v.x,v.y,v.z};
        }
        if (independent(p))
        {
            details["independent"]=true;
            std::string part;
            size_t index=0;
            const int c=collider(p,part,index);
            if (c>=0) details["solid"]=(c&1)==0;
            if (FIsLoDerivedFrom(p,sly3::CID_GUARD))
                for (int k:{937,382,354})
                    if (int width=optionWidth(p,k); k==937 ? width==4 : width!=0)
                    {
                        int value=-1;
                        FOptionInt(p,k,value);
                        details[k==937?"health":k==382?"hostile":"recover"]=value;
                    }
        }
    }
    if (WriteSceneIndicator(directory, "scene-selection.json", {
        {"epoch",m_sdkSceneEpoch},{"primary",primaryId},{"ids",selected},{"details",details}
    }))
    {
        publishedRevision=m_proj.revision();
        m_sdkScenePrimary = primaryId;
        m_sdkSceneSelection = std::move(selected);
    }
}
} // namespace edimpl
