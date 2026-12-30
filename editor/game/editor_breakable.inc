// Sly 3 prop inspector. Return true after any structural action. Reload can
// invalidate every LO, EDOBJ and part pointer in the rest of the inspector.
#if EDFEAT_OPTIONS
bool CEditor::DrawBreakDetails(LO* plo, const PLACE& pl, const EDOBJ* po)
{
    using prop::Rule;
    if (plo->Cid()!=EDCID(0x62)) return false;
    if (!DetailMatch(T("Breakage and loot"),"Breakage and loot") && !DetailMatch(T("Breakable"),"Breakable")
        && !DetailMatch(T("Hits to break"),"Hits to break") && !DetailMatch(T("Coins"),"Coins")
        && !DetailMatch("drops","1135")) return false;
    if (!m_detailSearch[0] && !ImGui::CollapsingHeader(TL("Breakage and loot","breakLoot").c_str(),
        ImGuiTreeNodeFlags_DefaultOpen)) return false;
    auto hint=[](const char* text) {
        ImGui::PushStyleColor(ImGuiCol_Text,st::vec(st::forge::muted));
        ImGui::TextWrapped("%s",T(text));
        ImGui::PopStyleColor();
    };
    auto target=[&](const char* key) {
        if (m_fScripted && ImGui::IsItemVisible()) m_detailTestPoints[key]=details::center();
    };
    if (m_asel.size()>1)
    {
        hint("Select one prop to change its break settings.");
        return false;
    }
    const auto lookup=[&]() -> const EDOBJ* {
        if (!pl.fProxy) return po;
        if (pl.ploLive!=plo || plo->igrp<0 || plo->igrp>=int(m_index.groups.size())) return nullptr;
        // A placed copy can have no recorded options of its own. Read its
        // template only to display a preview, never use it as an edit target.
        auto roots=m_mpgroupRoots.find(plo->igrp);
        if (roots==m_mpgroupRoots.end()) return nullptr;
        const auto& group=m_index.groups[plo->igrp];
        for (auto* object:roots->second)
        {
            if (object->oid!=plo->oid || object->Cid()!=plo->Cid()) continue;
            const auto it=m_mpobj.find(object);
            if (it!=m_mpobj.end() && it->second.relRecord==group.objectsPart && !it->second.aiarr.empty())
                return &it->second;
        }
        return nullptr;
    };
    const EDOBJ* source=lookup();
    Rule rule;
    std::string part, proxyPart;
    std::size_t offset{}, size{}, proxyOffset{}, matrix{};
    auto read=[&]() {
        if (!source || source->iobjrec<0 || source->iobjrec>=int(m_rec.aobj.size())) return false;
        const auto& r=m_rec.aobj[source->iobjrec];
        if (!r.plo || r.plo!=source->plo || r.depth || r.cid!=EDCID(0x62) || r.ibBody!=r.ibRecord+13 || r.oid!=plo->oid ||
            !FRecordRange(source->iobjrec,part,offset,size) || !part.ends_with("/Objects.bin")) return false;
        const auto* data=m_proj.partRef(part);
        if (!data || size<13 || offset>data->size() || size>data->size()-offset) return false;
        const auto body=offset+(r.ibBody-r.ibRecord);
        // Keep script-bound and filtered props out of this simple event editor.
        if ((*data)[body-6]!=255 || (*data)[body-5]!=255 || (*data)[offset]==1) return false;
        if (pl.fProxy)
        {
            // There must be a single unfiltered template. Previously
            // isolated placements are independent roots in this same group.
            if (offset!=2 || (*data)[offset]!=0 || pl.iobjrec<0 || pl.iobjrec>=int(m_rec.aobj.size()) ||
                source->imat<0 || source->imat>=int(m_rec.afield.size()) || m_index.groups[plo->igrp].level) return false;
            const auto& transform=m_rec.afield[source->imat];
            if (transform.plo!=source->plo || transform.ib<r.ibBody) return false;
            matrix=transform.ib-r.ibRecord;
            if (matrix>size || size-matrix<48) return false;
            std::vector<ce::ObjRecord> parsed;
            std::string error;
            if (!ce::parseObjects(data->data(),data->size(),parsed,error,true) || parsed.empty() ||
                parsed[0].ib!=offset || parsed[0].cb!=size || parsed[0].oid!=r.oid ||
                std::any_of(parsed.begin()+1,parsed.end(),[](const auto& rec){return rec.k!=2;})) return false;
            // Do not discard any proxy-local conditions, options or children.
            const auto& p=m_rec.aobj[pl.iobjrec];
            std::size_t length{};
            if (p.depth || p.oid!=pl.oidProxy || p.cb!=66 || p.ibMatrix!=p.ibBody+7 || p.ibBody!=p.ibRecord+13 ||
                !FRecordRange(pl.iobjrec,proxyPart,proxyOffset,length) || proxyPart==part || length!=79) return false;
            const auto* buf=m_proj.partRef(proxyPart);
            if (!buf || proxyOffset>buf->size() || buf->size()-proxyOffset<length) return false;
            const auto* b=buf->data()+proxyOffset+13;
            if (b[-13] || b[-6]!=255 || b[-5]!=255 || (b[4]!=255 && b[4]!=0) ||
                b[5]!=255 || b[6]!=255 || prop::number(b+55)!=255 || b[59]!=0 ||
                prop::number(b+60)!=2 || b[64] || b[65]) return false;
        }
        else
        {
            // Level objects have igrp=-1. ichannel identifies the actual
            // Objects.bin even when the renderer uses the level material set.
            const int group=plo->ichannel;
            if (plo->oidInstance>=0 || plo->ploCloneOf || pl.ploLive!=plo || pl.iobjrec!=source->iobjrec ||
                group<0 || group>=int(m_index.groups.size()) || m_index.groups[group].objectsPart!=part ||
                (*data)[offset]!=(m_index.groups[group].level ? 0 : 2)) return false;
        }
        std::vector<prop::Field> fields;
        for (const auto* indices:{&source->aiopt,&source->aiarr})
            for (int i:*indices)
            {
                const auto& f=m_rec.afield[i];
                if (f.plo!=source->plo || f.ib<r.ibBody+2 || f.ibEnd<f.ib || f.ibEnd>r.ibBody+r.cb)
                    return false;
                fields.push_back({f.eopid,offset+(f.ib-r.ibRecord)-2,offset+(f.ibEnd-r.ibRecord)});
            }
        std::sort(fields.begin(),fields.end(),[](auto& a,auto& b){return a.start<b.start;});
        if (fields.empty() || (r.ibOptions && fields.front().start!=offset+(r.ibOptions-r.ibRecord)) ||
            fields.back().end+2>offset+size) return false;
        return rule.read(*data,fields,fields.back().end);
    };
    if (!read())
    {
        hint("This prop uses custom events or shared bindings. Its break settings are protected.");
        return false;
    }
    if (pl.fProxy)
    {
        ImGui::TextWrapped("%s  %s",T("Breakable"),T(rule.enabled ? "Yes" : "No"));
        const auto loot=rule.coins==Rule::none ? std::string(T("No loot")) :
            rule.coins==Rule::automatic ? std::string(T("Automatic")) : std::to_string(rule.coins);
        ImGui::TextWrapped("%s  %s",T("Coins"),loot.c_str());
        hint("Shared prop. Make this placement unique to keep the other copies unchanged.");
        const bool clicked=ImGui::Button(T("Edit only this prop"),{-1,0});
        target("uniqueprop");
        if (!clicked) return false;
        // Shaders are indexed locally. Copying a template to the level
        // group changes the materials. Mode 2 keeps its own shader table
        // and creates one world root, outside the proxy instancing loop.
        // Leave the spare slot allocated so the last copy still loads.
        const auto& data=*m_proj.partRef(part);
        prop::Bytes record(data.begin()+offset,data.begin()+offset+size);
        float values[12];
        if (!FBytesFromMat(MatPlace(pl)*MatFromBytes(record.data()+matrix),values))
        {
            Status(T("Cannot isolate this object record."));
            return true;
        }
        const int oid=OidNew();
        record[0]=2;
        std::memcpy(record.data()+3,&oid,4);
        std::memcpy(record.data()+matrix,values,sizeof(values));
        std::string error;
        const auto label=std::string(T("Edit only this prop"))+"  #"+std::to_string(oid);
        m_proj.begin(label,true);
        const bool appended=m_proj.appendRecord(part,record,nullptr,error);
        const bool ok=appended && m_proj.deleteRecord(proxyPart,proxyOffset,error);
        m_proj.end();
        if (!ok)
        {
            if (appended && m_proj.canUndo() && m_proj.history().back().label==label) m_proj.undo();
            Status(error);
            return true;
        }
        Status(label);
        Reload(oid);
        return true;
    }

    auto replace=[&](std::size_t at,std::size_t count,const prop::Bytes& bytes,const char* text) {
        const int oid=plo->oid;
        const auto sizes=EnclosingSizeFields(part,at);
        if (sizes.size()!=1) { Status(T("Cannot isolate this object record.")); return true; }
        const auto label=std::string(T(text))+"  #"+std::to_string(oid);
        m_proj.begin(label,true);
        const bool ok=m_proj.spliceBytes(part,at,count,bytes,sizes);
        m_proj.end();
        if (ok) { Status(label); Reload(oid); }
        else Status(T("Could not save this prop."));
        return true;
    };
    auto setHits=[&](bool enabled,int n) {
        return replace(rule.start,rule.action-rule.start,prop::delay(enabled,n),"Breakable");
    };
    auto setLoot=[&](int n) {
        // Zero coins still rolls the charm counter in DropPickups. To turn
        // loot off entirely the action itself must be removed.
        return replace(rule.loot,rule.coins==Rule::none ? 0 : 8,
            n==Rule::none ? prop::Bytes{} : prop::command(1135,5,n),"Loot drops");
    };
    // Commit at mouse release or confirmed keyboard edit, once per gesture.
    auto slider=[&](const char* id,int& n,int maximum) {
        ImGui::PushID(id);
        const EditorCleanup pop{[]{ImGui::PopID();}};
        ImGui::SetNextItemWidth(-1);
        return optui::Gesture(n,[&](int& value) {
            return ImGui::SliderInt(id,&value,1,maximum,"%d",ImGuiSliderFlags_AlwaysClamp);
        });
    };
    ImGui::PushID(plo->oid);
    const EditorCleanup id{[]{ImGui::PopID();}};
    bool enabled=rule.enabled;
    const bool toggle=ImGui::Checkbox(T("Breakable"),&enabled);
    target("breakable");
    if (toggle) return setHits(enabled,rule.hits);
    if (!enabled)
    {
        hint("Hits leave this prop intact. Turn breaking back on to restore its loot.");
        return false;
    }
    ImGui::TextUnformatted(T("Hits to break"));
    int hits=rule.hits;
    const bool changedHits=slider("##hits",hits,Rule::maxHits);
    if (m_fScripted && ImGui::IsItemVisible())
    {
        // Aim at the third integer using the same rail in either locale.
        auto pt=details::center();
        const float width=ImGui::GetItemRectSize().x-4;
        const float grip=std::min(width,std::max(width/Rule::maxHits,ImGui::GetStyle().GrabMinSize));
        pt.x=ImGui::GetItemRectMin().x+2+grip*.5f+(width-grip)*2/(Rule::maxHits-1);
        m_detailTestPoints["hits"]=pt;
    }
    if (changedHits) return setHits(true,hits);

    ImGui::TextUnformatted(T("Loot drops"));
    const char* names[]={"None","Auto","Fixed"};
    const char* keys[]={"noloot","autoloot","fixedloot"};
    const int choice=rule.coins==Rule::none ? 0 : rule.coins==Rule::automatic ? 1 : 2;
    const float width=std::floor((ImGui::GetContentRegionAvail().x-2*ImGui::GetStyle().ItemSpacing.x)/3);
    for (int i=0;i<3;++i)
    {
        if (i) ImGui::SameLine();
        if (choice==i) ImGui::PushStyleColor(ImGuiCol_Button,st::vec(st::forge::accentHover,.45f));
        const bool pressed=ImGui::Button(T(names[i]),{width,0});
        if (choice==i) ImGui::PopStyleColor();
        target(keys[i]);
        if (pressed && choice!=i) return setLoot(i==0 ? Rule::none : i==1 ? Rule::automatic : 5);
    }
    if (choice==2)
    {
        ImGui::TextUnformatted(T("Coins"));
        int coins=rule.coins;
        const bool change=slider("##coins",coins,Rule::maxCoins);
        target("coins");
        if (change) return setLoot(coins);
        hint("The game can still award a charm. Space limits how many coins appear.");
    }
    else hint(choice==0 ? "No coins or charms." : "The game chooses the coin count and may award a charm.");
    return false;
}
#endif
