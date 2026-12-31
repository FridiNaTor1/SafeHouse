// Called from both the level inspector and trusted --editor-do replay.
// Preflight all placements and stage translations per part. Preserve the basis
// bytes of the cooked transform, including signed scales and nonuniform axes.
void CEditor::ArrangeSelection(Arrangement action, int axis, glm::vec3 offset, bool local)
{
    if (axis < 0 || axis > 2 || m_proj.editing() || m_axisDrag >= 0)
    {
        Status(EnvText("Rond eerst de lopende bewerking af.","Finish the active edit first."));
        return;
    }
    const auto placements = PlacesOfSelection();
    const bool space = action == Arrangement::Distribute;
    const bool mirror = action == Arrangement::Mirror;
    const bool ground = action == Arrangement::Floor;
    const bool move = action == Arrangement::Move;
    const bool fixed = action == Arrangement::Spacing;
    const auto fail = [&]() { Status(T("Choose independent objects with saved positions.")); };
    if (!m_plSel || placements.size() != m_asel.size() ||
        placements.size() < (mirror || move || ground ? 1u : space ? 3u : 2u)) return fail();
    std::size_t primary = placements.size();
    arranging::Points origins, displacements;
    for (std::size_t i = 0; i < placements.size(); ++i)
    {
        const auto& pl = placements[i];
        // An inspector child can name its whole proxy. A bulk action must
        // never silently promote that child or operate on a spare definition.
        if (pl.ploLive != m_asel[i] || pl.iobjrec < 0 || EditTarget(m_asel[i]) != m_asel[i] ||
            (pl.fProxy && !m_rootsByMatrix.count(pl.ibMat))) return fail();
        if (pl.ploLive == m_plSel) primary = i;
        origins.emplace_back(PosWorld(pl.ploLive));
        if (!arranging::Finite(origins.back())) return fail();
    }
    if (primary == placements.size() || !arranging::Finite(glm::dvec3(offset))) return fail();
    double low = origins.front()[axis], high = low;
    if (mirror)
    {
        for (const auto& origin : origins)
        {
            low = std::min(low, origin[axis]);
            high = std::max(high, origin[axis]);
        }
    }
    else if (move) displacements.assign(placements.size(), glm::dvec3(offset));
    else if (ground)
    {
        // Use the existing level geometry. Probe from just above each origin
        // to avoid landing on an overpass higher than the selection.
        glm::vec3 ignored;
        if (!m_fPhysReady) FSnapDown(glm::vec3(origins.front()), ignored);
        const auto probe = [&](const glm::dvec3& origin, double& height) {
            const auto start = glm::vec3(origin) + glm::vec3(0,0,.5f);
            const auto end = glm::vec3(origin) - glm::vec3(0,0,6000.f);
            LSG hit{};
            if (!PsoeHitTestLineObjects(0,start,end,m_apsoeLevel,&hit) ||
                !(hit.t0 > 0 && hit.t0 <= 1.f && hit.plane0.z >= .7f)) return false;
            height = double(start.z) + (double(end.z)-start.z)*double(hit.t0);
            return true;
        };
        std::size_t failed = 0;
        const auto result = arranging::Floor(origins,offset.z,probe,displacements,failed);
        if (result != arranging::Result::Ready)
        {
            const auto& p = placements[failed];
            const int id = p.fProxy ? p.oidProxy : int(p.ploLive->oid);
            Status(std::string(EnvText("Geen vloer onder #","No floor below #")) + std::to_string(id) +
                   EnvText(". De selectie bleef staan.",". Selection left in place."));
            return;
        }
    }
    else
    {
        const auto mode = fixed ? arranging::Layout::Spacing :
                          space ? arranging::Layout::Distribute : arranging::Layout::Align;
        const auto direction = local ? glm::dvec3(MatWorld(m_plSel)[axis]) : glm::dmat3(1.0)[axis];
        const auto result = arranging::Plan(origins,primary,direction,mode,offset.x,displacements);
        if (result == arranging::Result::NoSpan)
        {
            Status(T("The outer objects need different positions on this axis."));
            return;
        }
        if (result != arranging::Result::Ready)
        {
            if (fixed && !(offset.x > 0))
                Status(EnvText("Gebruik een positieve tussenafstand.","Enter a positive spacing."));
            else fail();
            return;
        }
    }
    std::map<std::string,std::vector<uint8_t>> parts;
    for (std::size_t i = 0; i < placements.size(); ++i)
    {
        const auto& p = placements[i];
        glm::dvec3 delta = mirror ? glm::dvec3(0.0) : displacements[i];
        if (!mirror && delta == glm::dvec3(0)) continue;
        size_t at = 0;
        std::string part;
        if (!FLocate(p.ibMat, 48, part, at)) return fail();
        auto [it, first] = parts.try_emplace(part);
        auto& bytes = it->second;
        if ((first && !m_proj.readPart(part, bytes)) || at > bytes.size() || bytes.size()-at < 48) return fail();
        const glm::mat4 stored = MatFromBytes(bytes.data()+at);
        if (mirror)
        {
            // Reflect the full saved placement about the bounding midpoint of
            // the selected origins. A proxy operates in world space. A nested
            // object needs the reflection expressed in its stored parent frame.
            glm::dmat4 reflection(1.0);
            reflection[axis][axis] = -1;
            reflection[3][axis] = low + high;
            const glm::dmat4 world(MatWorld(p.ploLive));
            if (!std::isfinite(glm::determinant(world)) || !std::isfinite(glm::determinant(glm::dmat4(stored))) ||
                std::abs(glm::determinant(world)) < 1e-10 ||
                std::abs(glm::determinant(glm::dmat4(stored))) < 1e-10) return fail();
            const auto result = p.fProxy || world == glm::dmat4(stored)
                ? reflection * glm::dmat4(stored)
                : glm::dmat4(stored) * glm::inverse(world) * reflection * world;
            float values[12];
            if (!FBytesFromMat(glm::mat4(result), values)) return fail();
            std::memcpy(bytes.data()+at, values, sizeof(values));
            continue;
        }
        if (!arranging::StoredDelta(p.fProxy,glm::dmat3(stored),glm::dmat3(MatWorld(p.ploLive)),delta)) return fail();
        for (int j = 0; j < 3; ++j)
        {
            if (delta[j] == 0.0) continue;
            const float value = float(double(stored[3][j]) + delta[j]);
            if (!std::isfinite(value)) return fail();
            std::memcpy(bytes.data()+at+(9+j)*sizeof(float), &value, sizeof(value));
        }
    }
    // setPart records identical writes as edits. Elide these before opening
    // a transaction so a second click also preserves any pending redo.
    for (auto it = parts.begin(); it != parts.end(); )
    {
        const auto* original = m_proj.partRef(it->first);
        if (!original) return fail();
        if (*original == it->second) it = parts.erase(it);
        else ++it;
    }
    if (parts.empty())
    {
        Status(EnvText("De posities zijn al juist.","Positions already match."));
        return;
    }
    const char* title = mirror ? T("Mirror") : move ? T("Move all") :
        ground ? EnvText("Oorsprongen naar vloer","Origins to floor") :
        fixed ? EnvText("Vaste tussenafstand","Fixed spacing") :
        space ? T("Distribute evenly") : T("Align to primary");
    auto label = std::string(title);
    if (!move && !ground)
    {
        if (local) label += EnvText(" · lokaal"," · local");
        label += ' '; label += "XYZ"[axis];
    }
    m_proj.begin(label);
    for (auto& [path, bytes] : parts)
        if (!m_proj.setPart(path, std::move(bytes))) { m_proj.cancel(); return fail(); }
    m_proj.end();
    ReapplyFromParts();
    Status(label);
}

bool CEditor::MeasureSelection(bool local, glm::dvec3& span, double& distance) const
{
    if (!m_plSel || m_asel.size() < 2 || !FSelected(m_plSel)) return false;
    arranging::Points origins;
    for (const LO* object : m_asel)
    {
        if (!object || !FHasMatrix(object)) return false;
        origins.emplace_back(PosWorld(object));
    }
    const auto axes = local ? glm::dmat3(MatWorld(m_plSel)) : glm::dmat3(1.0);
    if (!arranging::Measure(origins, axes, span)) return false;
    distance = origins.size() == 2 ? glm::length(origins.front() - origins.back()) : 0.;
    return true;
}

void CEditor::DrawArrangement()
{
    auto& settings = m_arrange;
    ImGui::PushID("ArrangeSelection");
    const auto capture = [&](const std::string& id) {
        if (!m_fScripted || !ImGui::IsItemVisible()) return;
        const int frame = ImGui::GetFrameCount();
        if (settings.testFrame != frame) { settings.controls.clear(); settings.testFrame = frame; }
        const auto a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
        settings.controls[id] = {(a.x+b.x)*.5f,(a.y+b.y)*.5f};
    };
    const auto row = [&](Arrangement action, const char* title, const char* hint, const char* key) {
        ImGui::PushID(int(action));
        if (title) ImGui::TextWrapped("%s", title);
        const float button = std::max(24.f,std::floor((ImGui::GetContentRegionAvail().x-2*ImGui::GetStyle().ItemSpacing.x)/3));
        const bool disabled = action == Arrangement::Distribute && m_asel.size() < 3;
        const bool invalid = action == Arrangement::Spacing && !(std::isfinite(settings.spacing) && settings.spacing > 0);
        ImGui::BeginDisabled(disabled || invalid);
        for (int axis = 0; axis < 3; ++axis)
        {
            if (axis) ImGui::SameLine();
            const char* axisName[] = {"X", "Y", "Z"};
            if (ImGui::Button(axisName[axis], {button,0}))
            {
                const auto offset = action == Arrangement::Spacing ? glm::vec3(settings.spacing,0,0) : glm::vec3(0);
                ArrangeSelection(action,axis,offset,action != Arrangement::Mirror && settings.local);
            }
            if (!disabled && !invalid) capture(std::string(key)+"xyz"[axis]);
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled | ImGuiHoveredFlags_DelayShort))
                ImGui::SetTooltip("%s",hint);
        }
        ImGui::EndDisabled();
        ImGui::PopID();
    };

    // The basis here only applies to alignment and spacing. It does not
    // permanently change the viewport gizmo or the user's snap settings.
    ImGui::TextWrapped("%s",EnvText("Uitlijnen en verdelen","Alignment and spacing"));
    const char* world = EnvText("Wereld","World");
    const char* local = EnvText("Lokaal","Local");
    const float needed = ImGui::CalcTextSize(world).x + ImGui::CalcTextSize(local).x +
        ImGui::GetFrameHeight()*2 + ImGui::GetStyle().ItemInnerSpacing.x*2 + ImGui::GetStyle().ItemSpacing.x;
    const bool inlineAxes = needed <= ImGui::GetContentRegionAvail().x;
    if (ImGui::RadioButton(world,!settings.local)) settings.local = false;
    capture("world");
    EdTip(EnvText("Gebruik de wereldassen.","Use the world axes."));
    if (inlineAxes) ImGui::SameLine();
    if (ImGui::RadioButton(local,settings.local)) settings.local = true;
    capture("local");
    EdTip(EnvText("Gebruik de assen van het laatst gekozen object.","Use the axes of the last selected object."));

    glm::dvec3 span{};
    double distance = 0;
    const bool measured = MeasureSelection(settings.local,span,distance);
    if (measured && m_asel.size() == 2)
        ImGui::TextWrapped("%s  %.1f cm",EnvText("3D-afstand","3D distance"),distance);
    row(Arrangement::Align,T("Align to primary"),
        EnvText("Breng de oorsprongen op één lijn met het laatst gekozen object.",
                "Match the last selected origin along the chosen axis."),"align");
    row(Arrangement::Distribute,T("Distribute evenly"),
        T("Space three or more origins evenly. Keep the two outer objects fixed."),"even");

    const char* precise = EnvText("Afstanden en vloer…","Distances and floor…");
    const float available = ImGui::GetContentRegionAvail().x;
    const bool compact = ImGui::CalcTextSize(precise).x + ImGui::GetStyle().FramePadding.x*2 > available;
    if (ImGui::Button(compact ? EnvText("Afstand…","Distances…") : precise,{-1.f,0}))
        ImGui::OpenPopup("##distances");
    capture("distance");
    EdTip(EnvText("Meet de selectie, kies een tussenafstand of plaats de oorsprongen op de vloer.",
        "Measure the selection, set a spacing or move origins to the floor."));
    if (ImGui::IsPopupOpen("##distances"))
    {
        const auto screen = ImGui::GetIO().DisplaySize;
        const float width = std::min(std::max(180.f,screen.x-30.f),std::max(282.f,ImGui::GetFontSize()*19.f));
        ImGui::SetNextWindowSizeConstraints({width,0},{width,std::max(110.f,screen.y-28.f)});
    }
    if (ImGui::BeginPopup("##distances"))
    {
        ImGui::TextWrapped("%s · %s",EnvText("Afstanden in cm","Distances in cm"),settings.local ? local : world);
        if (measured)
        {
            if (m_asel.size() == 2) ImGui::TextWrapped("%s  %.1f",EnvText("3D-afstand","3D distance"),distance);
            ImGui::TextWrapped("%s",EnvText("Spreiding van oorsprongen","Span of origins"));
            ImGui::TextWrapped("X %.1f    Y %.1f    Z %.1f",span.x,span.y,span.z);
        }
        ImGui::Separator();
        ImGui::TextWrapped("%s",EnvText("Vaste tussenafstand (cm)","Fixed spacing (cm)"));
        ImGui::SetNextItemWidth(-1.f);
        ImGui::InputFloat("##spacing",&settings.spacing,1.f,10.f,"%.2f");
        const auto stepHint = EnvText("Behoud de volgorde op de as. Het laatst gekozen object blijft staan.",
            "Keep the axis order and hold the last selected object in place.");
        row(Arrangement::Spacing,nullptr,stepHint,"step");
        ImGui::TextWrapped("%s",std::isfinite(settings.spacing) && settings.spacing > 0 ? stepHint :
            EnvText("Gebruik een positieve tussenafstand.","Enter a positive spacing."));
        ImGui::Separator();
        ImGui::TextWrapped("%s",EnvText("Hoogte boven de vloer (cm)","Height above floor (cm)"));
        ImGui::SetNextItemWidth(-1.f);
        ImGui::InputFloat("##height",&settings.height,1.f,10.f,"%.2f");
        const bool valid = std::isfinite(settings.height) && settings.height >= 0;
        ImGui::BeginDisabled(!valid);
        if (ImGui::Button(EnvText("Naar de vloer","Move to floor"),{-1.f,0}))
            ArrangeSelection(Arrangement::Floor,2,glm::vec3(0,0,settings.height));
        if (valid) capture("floor");
        ImGui::EndDisabled();
        ImGui::TextWrapped("%s",valid ? EnvText(
            "Meet vanaf elke oorsprong recht omlaag. De modelvoet kan afwijken.",
            "Measure straight down from each origin. The model base can be offset.") :
            EnvText("Gebruik een hoogte vanaf nul.","Enter a non-negative height."));
        if (ImGui::Button(EnvText("Sluiten","Close"),{-1.f,0})) ImGui::CloseCurrentPopup();
        capture("close");
        ImGui::EndPopup();
    }
    row(Arrangement::Mirror,EnvText("Spiegelen op wereldas","Mirror on world axis"),
        T("Reflect the selection around its centre on a world axis."),"mirror");
    ImGui::PopID();
}

// The hidden editor and the embedded editor share these commands. A gesture
// can only target a button actually drawn in the latest editor frame.
bool CEditor::ArrangementScript(const SCRIPTCMD& c)
{
    if (c.verb=="arrangegesture")
    {
        const auto it=m_arrange.controls.find(c.arg);
        if (m_fLibraryRun && m_fScripted && it!=m_arrange.controls.end() &&
            m_arrange.testFrame==ImGui::GetFrameCount())
        {
            m_gesture={1,false,it->second,it->second,false};
            m_waitScript=12;
            std::printf("editor: arrangement gesture %s\n",c.arg.c_str());
        }
        else Status("arrangement control unavailable: "+c.arg);
        return true;
    }
    if (c.verb=="measureselection")
    {
        const bool local=c.arg.empty()?m_arrange.local:c.arg=="local";
        glm::dvec3 span{};
        double distance=0;
        const bool valid=MeasureSelection(local,span,distance);
        std::printf("editor: arrangement count=%zu primary=%d mode=%s valid=%d span=%.4f,%.4f,%.4f distance=%.4f undo=%zu dirty=%d\n",
            m_asel.size(),m_plSel ? (m_plSel->oidInstance>0 ? int(m_plSel->oidInstance) : int(m_plSel->oid)) : -1,
            local?"local":"world",int(valid),span.x,span.y,span.z,distance,m_proj.history().size(),int(m_proj.dirty()));
        return true;
    }
    const bool align=c.verb=="align" || c.verb=="alignlocal";
    const bool even=c.verb=="distribute" || c.verb=="distributelocal";
    const bool space=c.verb=="spacing" || c.verb=="spacinglocal";
    const bool floor=c.verb=="floorselection";
    if (!align && !even && !space && !floor) return false;
    const auto bad=[&](){Status("invalid arrangement: "+c.verb+" "+c.arg);return true;};
    if (!floor && (c.arg.empty() || c.arg[0]<'x' || c.arg[0]>'z' ||
        (space ? c.arg.size()<3 || c.arg[1]!=',' : c.arg.size()!=1))) return bad();
    float value=0;
    if (space || (floor && !c.arg.empty()))
    {
        const char* start=c.arg.c_str()+(space?2:0);
        char* end=nullptr;
        value=std::strtof(start,&end);
        if (end==start || *end || !std::isfinite(value) || value<0 || (space && value==0)) return bad();
    }
    const bool local=c.verb=="alignlocal" || c.verb=="distributelocal" || c.verb=="spacinglocal";
    if (floor) m_arrange.height=value;
    if (space) m_arrange.spacing=value;
    if (!floor) m_arrange.local=local;
    ArrangeSelection(floor?Arrangement::Floor:space?Arrangement::Spacing:even?Arrangement::Distribute:Arrangement::Align,
        floor?2:c.arg[0]-'x',floor?glm::vec3(0,0,value):glm::vec3(value,0,0),local);
    return true;
}
