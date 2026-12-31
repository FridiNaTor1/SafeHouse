// Included after editor_scene_palette.inc for Sly 3 only.
// The browser asks this for visible rows every frame. No source I/O here.
bool CEditor::CanTransferInventoryObject(int world, int group, int row, int oid, int cid) const
{
    if (!m_psw || !m_inst.sly3() || !g_disc.FConverted() || world == m_eo.record ||
        world < 0 || world >= sly3::CWORLD || group < 0 || group >= 32768 || row < 0 ||
        row >= 32767 || oid <= 0 || cid != EDCID(0x30)) return false;
    const auto* entry = m_inst.world(world);
    return entry && !inventory::BrowseOnly(world,entry->code) && entry->indexBase.empty() && !entry->index.empty() &&
           (g_disc.Region() == DISCREGION::Europe || g_disc.Region() == DISCREGION::Usa);
}

bool CEditor::TransferInventoryObject(int world, int group, int row, int oid, int cid, const glm::vec3& point)
{
    auto fail = [&](const char* en, const char* nl) { Status(InventoryText(en, nl)); return false; };
    if (m_proj.editing() || !CanTransferInventoryObject(world, group, row, oid, cid))
        return fail("Choose static scenery in another installed level.",
                    "Kies een statisch decorstuk uit een ander geïnstalleerd level.");
    const int level = LevelGroup();
    if (level < 0 || level >= int(m_index.groups.size()) || level >= int(m_psw->awe.size()) ||
        m_index.groups[level].name != m_index.json.value("code", std::string{}) ||
        m_psw->awe[level].cinst != 1 || !m_psw->awe[level].x5C)
        return fail("The destination has no permanent level group.",
                    "Het doellevel heeft geen vaste groep voor decor.");

    const int placed = OidNew();
    const float location[] = {point.x, point.y, point.z};
    std::string reason;
    std::vector<uint8_t> record;
    if (!sly3::inventory::BuildRecord(world,group,row,oid,placed,location,record,reason))
    {
        if (m_fScripted) std::fprintf(stderr, "editor: static prop %d/%d/%d/%d rejected (%s)\n",
                                      world,group,row,oid,reason.c_str());
        if (reason == "material")
            return fail("This model needs materials that cannot be linked independently.",
                        "De materialen van dit model kunnen niet los worden gekoppeld.");
        if (reason == "model")
            return fail("This model cannot be used as independent static scenery.",
                        "Dit model is niet geschikt als zelfstandig decorstuk.");
        if (reason == "limit")
            return fail("The level's linked scenery budget is full.",
                        "Dit level heeft de limiet voor gekoppeld decor bereikt.");
        return fail("Cannot verify the original model in this installation. Refresh the inventory.",
                    "Het bronmodel kon niet worden gecontroleerd. Vernieuw de inventaris.");
    }

    const auto label = std::string("Place linked scenery ") + std::to_string(placed);
    LO* linked=nullptr;
    const auto verified=[&]() {
        for (const auto& up:m_psw->aploAll)
        {
            if (up->oid!=placed) continue;
            PLACE placement;
            if (linked || up->Cid()!=EDCID(0x30) || up->paloParent ||
                !FPlace(up.get(),placement) || placement.fProxy ||
                !sly3::inventory::Resolved(*static_cast<const ALO*>(up.get()),world,group,row,oid)) return false;
            linked=up.get();
        }
        return linked!=nullptr;
    };
    m_proj.begin(label,true);
    try
    {
        if (!m_proj.appendRecord(m_index.groups[level].objectsPart,record,nullptr,reason))
        {
            m_proj.cancel();
            return fail("Could not add this model to the level.", "Dit model kon niet worden toegevoegd.");
        }
        if (!Reload(placed,true,verified))
            return fail("Could not verify the linked scenery. Placement cancelled.",
                        "De koppeling kon niet worden gecontroleerd. Plaatsing geannuleerd.");
    }
    catch (...) { if (m_proj.editing()) m_proj.cancel(); throw; }
    SelectOnly(linked);
    m_fOutScroll = true;
    m_gizmo = 0;
    m_tool = 1;
    Status(InventoryText("Static scenery linked. No collision or scripts.",
                         "Decor gekoppeld zonder botsingen of scripts."));
    if (m_fScripted) std::printf("editor: linked static prop %d/%d/%d/%d as oid=%d\n",
                                 world,group,row,oid,placed);
    return true;
}
