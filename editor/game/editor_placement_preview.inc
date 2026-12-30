// The editor doesn't run gameplay's camera activation loop. Display the real
// rigid body belonging to each on-approach placement, without consuming a
// row in the runtime pool or changing its scripts, collision or channels.
// The proxy is the editable object. The display-only ALO never enters SW.
void CEditor::BuildPlacementPreviews()
{
    m_previewParts.clear();
    m_previewsAt.clear();
    if (!m_fLibraryRun || !m_psw) return;
    const bool trace = m_fScripted && std::getenv("SLYFORGE_TRACE_PLACEMENTS");
    for (const auto& up : m_psw->aploAll)
    {
        LO* owner = up.get();
        if (owner->Cid() != sly3::CID_PROXY || owner->U32Field(0,0xE4) != 0 ||
            owner->paloParent || FUnplacedTemplate(owner)) continue;
        const auto rec = m_psw->mpproxy.find(owner);
        if (rec == m_psw->mpproxy.end()) continue;
        const int group = rec->second.iwe;
        if (group < 0 || group >= int(m_psw->awe.size())) continue;
        const WE& pool = m_psw->awe[group];
        if (pool.cloLoaded <= 0 || pool.cUsed < 0 || pool.cUsed >= pool.cinst) continue;
        const auto row = std::size_t(pool.cUsed) * std::size_t(pool.cloLoaded);
        if (row > pool.aplo.size() || std::size_t(pool.cloLoaded) > pool.aplo.size()-row) continue;
        // Don't treat a spawned actor's accessory, effect or inactive clothing
        // as a standalone prop. Only the ordinary, unoccupied prop row.
        for (int j=0; j<pool.cloLoaded; ++j)
        {
            LO* object = pool.aplo[row + std::size_t(j)];
            if (!object || object->paloParent || !FIsLoDerivedFrom(object, EDCID(0x30)) ||
                !(object->fSpareNs || (object->ploNsRow && object->ploNsRow->fSpareNs))) continue;
            const auto type = TypeOfLo(object);
            if (type != OT_Prop && type != OT_Mesh && type != OT_Breakable &&
                type != OT_Door && type != OT_Carryable && type != OT_Traversal &&
                type != OT_Light && type != OT_HideSpot) continue;
            auto* source=static_cast<ALO*>(object);
            if (!source->pglobset || source->pglobset->fNoDraw || source->pglobset->aglob.empty() ||
                source->axf.empty() || !source->axf.front() || source->axf.front()->pxfRef) continue;
            const auto& groups=source->pglobset->aglob;
            if (std::any_of(groups.begin(),groups.end(),[](const auto& g) { return !g.abone.empty(); })) continue;
            auto body=std::make_unique<ALO>();
            body->pcls=source->pcls;
            body->oid=source->oid;
            body->oidInstance=owner->oid;
            body->igrp=source->igrp;
            body->grf=source->grf;
            body->bMask=owner->bMask;
            body->pglobset=source->pglobset;
            body->aglobShown=source->aglobShown;
            body->uMeta=source->uMeta;
            // Each transform is sampled from the original spare row. No rig
            // pointers, controllers or animation chains cross into the editor.
            const auto placement=MatWorld(owner);
            for (const auto& ref : source->axf)
            {
                auto xf=std::make_unique<XF>();
                xf->palo=body.get();
                if (ref)
                {
                    xf->tag=ref->tag;
                    xf->matLoad=ref->matWorld;
                    xf->mat=xf->matWorld=placement * xf->matLoad;
                    for (int i=0; i<3; ++i)
                        if (source->apxfRef[i] == ref.get()) body->apxfRef[i]=xf.get();
                }
                body->axf.push_back(std::move(xf));
            }
            if (!body->apxfRef[2]) body->apxfRef[2]=body->axf.front().get();
            SCENEGLOBSET entry;
            // As in CBuildSceneFromSw, only geometry containing per-instance
            // baked colours needs its own vertex storage.
            const bool lit=std::any_of(groups.begin(),groups.end(),[](const auto& g) {
                return (g.grfMesh & 1) || std::any_of(g.avtx.begin(),g.avtx.end(),[](const auto& v){return v.fUnbaked!=0;});
            });
            entry.pglobset = lit ? std::make_shared<GLOBSET>(*body->pglobset) : body->pglobset;
            PlaceSceneEntry(body.get(),entry);
            if (trace) std::printf("editor: placed proxy=%d group=%s part=%d xyz=%.2f,%.2f,%.2f groups=%zu\n",
                int(owner->oid),pool.StrName().c_str(),int(body->oid),placement[3].x,placement[3].y,placement[3].z,groups.size());
            m_sceneProxyOwners.emplace(body.get(),owner);
            m_previewsAt[owner].push_back(m_scene.aglobset.size());
            m_apalo.push_back(body.get());
            m_previewParts.push_back(std::move(body));
            m_scene.aglobset.push_back(std::move(entry));
        }
    }
}

void CEditor::MovePlacementPreview(LO* owner)
{
    const auto found=m_previewsAt.find(owner);
    if (found==m_previewsAt.end()) return;
    const auto matrix=MatWorld(owner);
    for (auto k : found->second)
    {
        auto* body=m_apalo[k];
        for (const auto& xf : body->axf) xf->mat=xf->matWorld=matrix * xf->matLoad;
        PlaceSceneEntry(body,m_scene.aglobset[k]);
    }
}
