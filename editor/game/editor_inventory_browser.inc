// Sly 3 only, included by editor_scene_palette.inc in namespace edimpl.
int CEditor::InventoryArea(const PaletteItem& p) const
{
    if (p.points) return GA_Traversal;
    if (p.type==OT_Sound) return InvAudio;
    if (p.type==OT_Animation) return InvAnimations;
    if (p.area==GA_None && (p.search.find("building")!=std::string::npos ||
        p.search.find("bridge")!=std::string::npos)) return InvBuildings;
    return p.area;
}

// Resolve a project's actual record by part AND byte range. A proxy can be in
// a different group than the model. OIDs and translated names are not keys.
inventory::Address CEditor::InventoryAddress(const PaletteItem& item) const
{
    std::string part;
    size_t offset=0,size=0;
    if (!FRecordRange(item.record,part,offset,size)) return {};
    for (const auto& group:m_index.groups)
    {
        if (group.objectsPart!=part) continue;
        for (int i=0;i<int(group.objects.size());++i)
        {
            const auto& obj=group.objects[i];
            if (obj.ib==offset && obj.cb==size && obj.oid==item.oid && obj.cid==m_rec.aobj[item.record].cid)
                return {group.index,i,obj.oid,obj.cid};
        }
    }
    return {};
}

// Use the same class policy for the manifest and the isolated worker. A
// richer loaded scene must never publish an address outside that index.
static std::vector<int> InventoryAreas()
{
    std::vector<int> areas(CID_Max,-1);
    for (int cid=1;cid<CID_Max;++cid)
    {
        const auto from=[&](int base) {return base>0 && base<CID_Max && FCidDerivedFrom(cid,base);};
        // Exclude the level mesh, players, scripts, UI and technical records.
        if (from(EDCID(0x31)) || from(EDCID(0x34)) || from(EDCID(0x7e)) ||
            cid==EDCID(0x61) || cid==EDCID(0x72) || cid==EDCID(0x0e) || cid==EDCID(0x7c) ||
            cid==EDCID(0x84) || cid==EDCID(0x85)) continue;
        int area=AreaOfCid(cid);
        if (from(EDCID(0x38)) || from(EDCID(0x33)) || cid==EDCID(0x77) || cid==0x3a) area=GA_Guards;
        else if (cid==EDCID(0x04)) area=GA_Lights;
        else if (from(EDCID(0x0a))) area=GA_Traversal;
        else if (cid==EDCID(0x2b)) area=InvAudio;
        else if (cid==EDCID(0x6d) || cid==EDCID(0x6e)) area=InvAnimations;
        else if (area==GA_None && !from(EDCID(0x30)) && !from(EDCID(6)) &&
            !from(EDCID(0x1e)) && cid!=EDCID(0x62)) continue;
        areas[cid]=area;
    }
    return areas;
}

// Trusted CLI only. The Studio worker starts a fresh hidden editor in an
// isolated project for this world. No project data or model files are sent.
bool CEditor::ExportInventory(const std::string& path)
{
    using namespace inventory;
    if (!m_eo.fHidden || m_fLibraryRun || path.empty() || !ValidHash(m_index.fnv64)) return false;
    const auto target=ce::pathOf(path);
    Json input;
    std::vector<int> images;
    if (!ReadJson(target/"images.json",input,4096) || !Images(input,images)) return false;
    if (m_palette.empty()) BuildScenePalette();
    if (m_paletteImages.empty()) IndexPalettePreviews();
    auto entries=Json::array();
    auto emit=[&](Address address,int area,int image,const std::string& name,
                  const std::string& search,int w=0,int h=0) {
        const auto group=address.group;
        const auto collection=group>=0 && group<int(m_index.groups.size()) ? m_index.groups[group].name : std::string{};
        entries.push_back({{"group",group},{"row",address.row},{"oid",address.oid},{"cid",address.cid},
            {"area",area},{"image",image},{"name",name},{"search",search},{"collection",collection},
            {"width",w},{"height",h}});
    };
    // A placed proxy lives in the level group. Static scenery transfer needs
    // the original ALO row in its own group. Preserve that source even if the
    // loaded palette has only proxies. Do not bind a model by OID alone.
    using Key=std::pair<int,int>;
    std::map<Key,int> renderedRoots;
    for (int i=0;i<int(m_palette.size());++i)
    {
        const auto* root=ScenePaletteSource(m_palette[i]);
        if (root && root->Cid()==EDCID(0x30) && !m_paletteImages[i].entries.empty())
            renderedRoots.emplace(Key{int(root->igrp),int(root->oid)},i);
    }
    const auto modelImage=[&](const ce::GroupInfo& group,int oid) {
        const auto it=renderedRoots.find({group.index,oid});
        if (it==renderedRoots.end() || std::count_if(group.objects.begin(),group.objects.end(),
            [oid](const auto& r){ return r.oid==oid && r.cid==EDCID(0x30); })!=1) return -1;
        return it->second;
    };
    const auto areas=InventoryAreas();
    std::set<Key> emitted;
    for (int i=0;i<int(m_palette.size());++i)
    {
        const auto& item=m_palette[i];
        const auto address=InventoryAddress(item);
        if (address.row<0 || address.cid<0 || address.cid>=int(areas.size()) || areas[address.cid]<0 ||
            !emitted.emplace(address.group,address.row).second) continue;
        int image=m_paletteImages[i].entries.empty()?-1:i;
        if (image<0 && address.cid==EDCID(0x30))
            image=modelImage(m_index.groups[address.group],address.oid);
        emit(address,InventoryArea(item),image,item.name,item.search);
    }
    for (const auto& group:m_index.groups)
    {
        if (group.level || group.objectsPart.empty()) continue;
        for (int row=0;row<int(group.objects.size());++row)
        {
            const auto& obj=group.objects[row];
            if (obj.oid<=0 || obj.cid!=EDCID(0x30) || emitted.contains({group.index,row})) continue;
            const auto name=PrettyGroupName(group.name);
            const auto search=inventory::Words(group.name);
            const int area=search.find("building")!=std::string::npos ||
                search.find("bridge")!=std::string::npos ? int(InvBuildings) : int(GA_None);
            emit({group.index,row,obj.oid,obj.cid},area,modelImage(group,obj.oid),
                name.empty()?"ALO #"+std::to_string(obj.oid):name,search);
        }
    }
    std::set<SurfaceKey> surfaces;
    for (const auto& s:m_paletteSurfaces)
    {
        if (s.sceneIndex<0 || s.sceneIndex>=int(m_apalo.size()) || !m_apalo[s.sceneIndex]) continue;
        const int group=int(m_apalo[s.sceneIndex]->igrp);
        const int area=s.material?InvMaterials:InvTextures;
        if (group<0 || group>=int(m_index.groups.size()) || s.id<=0 ||
            !surfaces.emplace(area,group,s.id).second) continue;
        const auto* bmp=m_paletteImages[s.image].texture.pbmp;
        emit({group,-1,s.id,0},area,s.image,s.name.empty()?std::to_string(s.id):s.name,s.search,bmp->dx,bmp->dy);
    }
    if (entries.empty() || entries.size()>MaxRows) return false;
    const Json catalog={{"version",Version},{"record",m_index.entry.record},{"code",m_index.entry.code},
        {"region",m_inst.region},{"fnv64",m_index.fnv64},{"items",std::move(entries)}};
    const auto text=catalog.dump(-1,' ',false,Json::error_handler_t::replace);
    if (text.size()>MaxCatalog || !ce::writeFile(target/"catalog.json",std::vector<uint8_t>(text.begin(),text.end())))
        return false;
    for (int image:images)
    {
        if (image>=int(m_paletteImages.size())) return false;
        std::vector<uint8_t> pixels;
        m_paletteWanted={image};
        m_paletteImages[image].tried=false;
        RenderPalettePreview(&pixels);
        if (!ce::writeFile(target/(std::to_string(image)+".rgba"),pixels)) return false;
    }
    return ce::writeFile(target/"done",{uint8_t('1')});
}

struct CEditor::InventoryBrowser
{
    using Row=std::pair<int,int>; // level index and source item index
    struct Preview { unsigned texture=0; int frame=0,lastPoll=0; bool missing=false; };
    int scope=inventory::All, indexing=-1, requested=-1;
    int lastFocus=-1, uploads=0;
    double sentAt=0;
    bool opened=false,restart=false;
    std::uint64_t ticket=0;
    int requestScope=inventory::All;
    std::string query;
    int area=-2, source=-1, lastScope=-2;
    bool refresh=true, scanFailed=false;
    std::future<inventory::Index> scanning;
    std::future<std::vector<inventory::Item>> graphics;
    std::atomic<bool> stop=false;
    inventory::Index index;
    std::vector<Row> visible;
    std::map<int,int> counts;
    std::array<int,InvCount> categoryCounts{};
    std::map<Row,Preview> previews;
    std::map<Row,std::vector<int>> local;
    bool mapped=false;
    ce::fs::path sdk;
    double nextPoll=0, changedAt=0;
    std::map<int,std::set<int>> wanted;
    std::set<int> submitted;
    int focus=-1;
    Row selected{-1,-1};
    ~InventoryBrowser()
    {
        stop=true;
        if (scanning.valid()) scanning.wait();
        if (graphics.valid()) graphics.wait();
    }

    void ClearTextures()
    {
        for (auto& pair:previews)
            if (pair.second.texture) glDeleteTextures(1,&pair.second.texture);
        previews.clear();
        selected={-1,-1};
        local.clear();
        mapped=false;
        refresh=true;
    }

    void Update(const ce::Installation& inst,int active)
    {
        using namespace inventory;
        const auto now=ImGui::GetTime();
        auto ready=[](auto& task){
            return task.valid() && task.wait_for(std::chrono::seconds(0))==std::future_status::ready;
        };
        try
        {
            if (ready(scanning))
            {
                index=scanning.get();
                refresh=true;
            }
            if (ready(graphics))
            {
                auto rows=graphics.get();
                if (indexing>=0 && indexing<int(index.levels.size()))
                    MergeGraphics(index.levels[indexing],std::move(rows));
                indexing=-1;
                refresh=true;
            }
            if (now>=nextPoll && !sdk.empty())
            {
                nextPoll=now+.25;
                if (opened)
                {
                    std::error_code ec;
                    if (ce::fs::exists(sdk/"inventory-open.done",ec)) opened=false;
                }
                if (requested>=0)
                    for (auto& level:index.levels)
                    {
                        if (level.record!=requested) continue;
                        const auto root=Directory(requested);
                        const bool preview=!submitted.empty();
                        Json reply;
                        const auto receipt=root/("reply-"+std::to_string(ticket)+".json");
                        const auto result=ReadJson(receipt,reply,4096) ?
                            CheckReply(reply,level,inst.region,ticket,preview) : Reply::Pending;
                        if (result==Reply::Pending && now-sentAt<=120) break;
                        std::error_code ignored;
                        ce::fs::remove(receipt,ignored);
                        bool valid=result==Reply::Ready;
                        if (valid && preview)
                        {
                            for (int id:submitted)
                            {
                                std::error_code ec;
                                const auto size=ce::fs::file_size(root/(std::to_string(id)+".rgba"),ec);
                                if (ec || (size!=0 && size!=ThumbBytes)) {valid=false;break;}
                            }
                        }
                        else if (valid)
                        {
                            Json doc;
                            valid=ReadJson(root/"catalog.json",doc,MaxCatalog) &&
                                ReadCatalog(doc,level,inst.region,InvTextures,InvMaterials,InvCount);
                            if (valid)
                                for (auto it=previews.begin();it!=previews.end();)
                                {
                                    if (it->first.first!=requested) {++it;continue;}
                                    if (it->second.texture) glDeleteTextures(1,&it->second.texture);
                                    it=previews.erase(it);
                                }
                            refresh=true;
                        }
                        level.failed=!valid;
                        if (result==Reply::Pending) Cancel(inst.region);
                        else ResetRequest();
                        break;
                    }
            }
            // One disk reader. Prioritize a specific level and do not enumerate
            // thousands of graphics parts for a closed dock or local-only view.
            if (!graphics.valid() && scope!=active && source!=2 && !index.graphics.empty() &&
                (area<0 || area==InvMaterials || area==InvTextures || !query.empty() || sdk.empty()))
            {
                for (int i=0;i<int(index.levels.size());++i)
                {
                    const auto& level=index.levels[i];
                    if (scope>=0 && level.record!=scope) continue;
                    const auto it=index.graphics.find(level.record);
                    if (it==index.graphics.end()) continue;
                    indexing=i;
                    graphics=std::async(std::launch::async,[this,parts=std::move(it->second)] {
                        return IndexGraphics(parts,InvTextures,InvMaterials,stop);
                    });
                    index.graphics.erase(it);
                    break;
                }
            }
        }
        catch (const std::exception&) { scanFailed=true; if (!graphics.valid()) indexing=-1; }
    }

    void Filter(int active,const std::string& find,int category,int origin)
    {
        if (!refresh && find==query && category==area && origin==source && scope==lastScope) return;
        const bool changed=find!=query || category!=area || origin!=source || scope!=lastScope;
        query=find; area=category; source=origin; lastScope=scope;
        if (changed) changedAt=ImGui::GetTime();
        if (changed) selected={-1,-1};
        visible.clear(); counts.clear(); categoryCounts.fill(0); refresh=false;
        if (source==2) return;
        const auto words=inventory::Terms(find);
        std::array<std::string,InvCount> labels;
        for (int i=0;i<InvCount;++i) labels[i]=inventory::Words(InventoryCategory(i));
        for (int i=0;i<int(index.levels.size());++i)
        {
            const auto& level=index.levels[i];
            const auto code=inventory::WorldSearch(level.code,level.name);
            for (int j=0;j<int(level.items.size());++j)
            {
                const auto& row=level.items[j];
                if (!inventory::Contains(words,row.search,code,labels[row.area])) continue;
                if (area<0 || row.area==area) ++counts[level.record];
                if (scope==active || (scope>=0 && scope!=level.record)) continue;
                ++categoryCounts[row.area];
                if (area<0 || row.area==area) visible.emplace_back(i,j);
            }
        }
    }
    ce::fs::path Directory(int record) const { return sdk/"inventory"/std::to_string(record); }

    bool Request(const inventory::Level& level,const std::string& region,
                 const char* action,const std::set<int>& images={},std::uint64_t number=0,bool fresh=false)
    {
        if (inventory::BrowseOnly(level.record,level.code) || sdk.empty() ||
            !inventory::ValidHash(level.fnv64) || region.empty()) return false;
        const inventory::Json j={{"version",inventory::Version},{"record",level.record},{"code",level.code},
            {"region",region},{"fnv64",level.fnv64},{"action",action},{"images",images},
            {"ticket",number},{"fresh",fresh}};
        const auto text=j.dump();
        const auto tmp=sdk/"inventory-send.tmp";
        return ce::writeFile(tmp,std::vector<uint8_t>(text.begin(),text.end())) &&
            cane::atomicReplace(tmp,sdk/"inventory-request.json");
    }

    void ResetRequest()
    {
        requested=-1;
        submitted.clear();
    }

    void Cancel(const std::string& region)
    {
        if (opened || requested<0) return;
        for (const auto& level:index.levels)
            if (level.record==requested) {Request(level,region,"cancel");break;}
        ResetRequest();
        lastFocus=-1;
    }

    bool Submit(inventory::Level& level,const std::string& region,const std::set<int>& images,bool fresh=false)
    {
        if (opened) return false;
        // A new generation is never interpreted as an old warm preview.
        static std::atomic<std::uint64_t> next{0};
        ticket=++next;
        if (!Request(level,region,images.empty()?"scan":"preview",images,ticket,fresh))
        {
            level.failed=true;
            ResetRequest();
            return false;
        }
        level.failed=false;
        if (fresh) level.exact=false; // cancellation must not reuse replaced image IDs
        submitted=images;
        requested=level.record;
        requestScope=scope;
        sentAt=ImGui::GetTime();
        return true;
    }

    // Opening is a user action, not a replaceable page request. Wait for
    // Studio's acknowledgement, including a declined save/open dialog.
    bool Open(const inventory::Level& level,const std::string& region)
    {
        if (opened || sdk.empty()) return false;
        std::error_code ec;
        ce::fs::remove(sdk/"inventory-open.done",ec);
        if (ec || !Request(level,region,"open")) return false;
        ResetRequest();
        opened=true;
        return true;
    }

    void Queue(int level,int image,bool priority)
    {
        if (sdk.empty() || inventory::BrowseOnly(index.levels[level].record,index.levels[level].code)) return;
        if (priority || focus<0) focus=level;
        auto& pending=wanted[level];
        if (image>=0 && pending.size()<inventory::MaxImages) pending.insert(image);
    }
};

void CEditor::ClearInventoryPreviews()
{
    if (m_inventory) m_inventory->ClearTextures();
}

void CEditor::CancelInventory()
{
    if (m_inventory) m_inventory->Cancel(m_inst.region);
}

CEditor::InventoryBrowser& CEditor::Inventory()
{
    if (m_inventory && m_inventory->restart && !m_inventory->opened && m_paletteDrag<0)
    {
        CancelInventory();
        m_inventory->ClearTextures();
        m_inventory.reset();
        m_paletteSelection=-1;
    }
    if (!m_inventory)
    {
        m_inventory=std::make_shared<InventoryBrowser>();
        auto& menu=*m_inventory;
#if defined(_WIN32)
        if (!m_eo.sdkDirectory.empty()) menu.sdk=ce::pathOf(m_eo.sdkDirectory);
#endif
        auto areas=InventoryAreas();
        try
        {
            menu.scanning=std::async(std::launch::async,[inst=m_inst,record=m_index.entry.record,
                areas=std::move(areas),state=&menu] {
                return inventory::IndexInstallation(inst,record,areas,GA_None,InvBuildings,state->stop);
            });
        }
        catch (const std::exception&) { menu.scanFailed=true; }
    }
    auto& menu=*m_inventory;
    if (!menu.mapped)
    {
        // Only offer the installed local equivalent when the complete identity
        // matches. Never reuse a new project's proxy or another group's OID.
        for (int i=0;i<int(m_palette.size());++i)
        {
            const auto& item=m_palette[i];
            const auto pos=InventoryAddress(item);
            if (pos.row<0 || m_index.groups[pos.group].level || !ScenePaletteSource(item)) continue;
            if (!IsNonPlayerActor(item.type)) continue;
            menu.local[{pos.oid,pos.cid}].push_back(i);
        }
        menu.mapped=true;
    }
    if (m_paletteDrag<0 && !ImGui::IsMouseDown(0) &&
        (menu.index.levels.empty() || !ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopup)))
        menu.Update(m_inst,m_index.entry.record);
    menu.wanted.clear(); menu.focus=-1; menu.uploads=0;
    return menu;
}

int CEditor::InventoryLocal(const inventory::Item& remote) const
{
    if (remote.at.row<0 || remote.collection.empty()) return -1;
    const auto it=m_inventory->local.find({remote.at.oid,remote.at.cid});
    if (it==m_inventory->local.end()) return -1;
    int match=-1;
    for (int i:it->second)
    {
        const auto pos=InventoryAddress(m_palette[i]);
        if (pos.row!=remote.at.row || pos.group<0 || !ScenePaletteSource(m_palette[i]) ||
            m_index.groups[pos.group].name!=remote.collection) continue;
        if (match>=0) return -1;
        match=i;
    }
    return match;
}

unsigned CEditor::InventoryImage(int levelIndex,const inventory::Item& item,bool priority)
{
    auto& menu=*m_inventory;
    const auto& level=menu.index.levels[levelIndex];
    if (menu.sdk.empty() || level.failed ||
        (menu.requested==level.record && (menu.submitted.empty() || menu.submitted.count(item.image)))) return 0;
    if (!level.exact)
    {
        menu.Queue(levelIndex,-1,priority);
        return 0;
    }
    if (item.image<0) return 0;
    auto& preview=menu.previews[{level.record,item.image}];
    const int frame=ImGui::GetFrameCount();
    const bool poll=preview.frame==0 || frame-preview.lastPoll>=12;
    preview.frame=frame;
    if (preview.texture || preview.missing) return preview.texture;
    if (poll && menu.uploads<4)
    {
        preview.lastPoll=frame;
        const auto path=menu.Directory(level.record)/(std::to_string(item.image)+".rgba");
        std::error_code ec;
        const auto bytes=ce::fs::file_size(path,ec);
        if (!ec)
        {
            if (bytes==0) { preview.missing=true; return 0; }
            if (bytes!=inventory::ThumbBytes) { menu.Queue(levelIndex,item.image,priority); return 0; }
            std::ifstream input(path,std::ios::binary);
            std::vector<uint8_t> pixels(inventory::ThumbBytes);
            if (input.read(reinterpret_cast<char*>(pixels.data()),inventory::ThumbBytes))
            {
                ++menu.uploads;
                glGenTextures(1,&preview.texture);
                glBindTexture(GL_TEXTURE_2D,preview.texture);
                glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,128,128,0,GL_RGBA,GL_UNSIGNED_BYTE,pixels.data());
                glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
                glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
                glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
                glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
                return preview.texture;
            }
        }
    }
    menu.Queue(levelIndex,item.image,priority);
    return 0;
}

void CEditor::FinishInventoryRequests()
{
    auto& menu=*m_inventory;
    const int frame=ImGui::GetFrameCount();
    if (menu.previews.size()>96)
    {
        for (auto it=menu.previews.begin();it!=menu.previews.end();)
        {
            if (it->second.frame==frame) { ++it; continue; }
            if (it->second.texture) glDeleteTextures(1,&it->second.texture);
            it=menu.previews.erase(it);
        }
    }
    if (menu.sdk.empty() || menu.opened) return;
    if (menu.requested>=0 && (!m_fDockOpen || m_paletteAdvanced || menu.source==2 ||
        menu.scope!=menu.requestScope || (menu.scope==inventory::All && menu.selected.first<0) ||
        (menu.focus>=0 && menu.index.levels[menu.focus].record!=menu.requested)))
        menu.Cancel(m_inst.region);
    if (!m_fDockOpen || m_paletteAdvanced || menu.source==2 || menu.focus<0) return;
    if (menu.lastFocus!=menu.focus)
    {
        menu.lastFocus=menu.focus;
        menu.changedAt=ImGui::GetTime();
    }
    if (ImGui::GetTime()-menu.changedAt<.35) return;
    auto& level=menu.index.levels[menu.focus];
    if (level.failed) return;
    auto& pending=menu.wanted[menu.focus];
    // No repeated request if the worker has completed before the texture upload.
    if (menu.requested==level.record) return;
    if (level.exact)
    {
        std::error_code ec;
        std::erase_if(pending,[&](int image) {
            const auto size=ce::fs::file_size(menu.Directory(level.record)/(std::to_string(image)+".rgba"),ec);
            return !ec && (size==0 || size==inventory::ThumbBytes);
        });
        if (pending.empty()) return;
    }
    if (!menu.Submit(level,m_inst.region,pending)) return;
    if (m_fScripted) std::printf("editor: inventory request level=%d images=%zu\n",level.record,pending.size());
}
