// Called from both the level inspector and trusted --editor-do replay.
// Preflight all placements and stage translations per part. Preserve the basis
// bytes of the cooked transform, including signed scales and nonuniform axes.
void CEditor::ArrangeSelection(Arrangement action, int axis, glm::vec3 offset)
{
    if (axis < 0 || axis > 2 || m_proj.editing() || m_axisDrag >= 0) return;
    auto placements = PlacesOfSelection();
    const bool space = action == Arrangement::Distribute;
    const bool mirror = action == Arrangement::Mirror;
    const auto fail = [&]() { Status(T("Choose independent objects with saved positions.")); };
    if (!m_plSel || placements.size() != m_asel.size() || placements.size() < (mirror || action == Arrangement::Move ? 1u : space ? 3u : 2u)) return fail();
    PLACE primary;
    if (!FPlace(m_plSel, primary)) return fail();
    auto position = [&](const PLACE& p) { return PosWorld(p.ploLive)[axis]; };
    for (const auto& p : placements)
        if (!std::isfinite(position(p))) return fail();
    if (space || mirror)
        std::stable_sort(placements.begin(), placements.end(),
                         [&](const auto& a, const auto& b) { return position(a) < position(b); });

    const double low = position(placements.front()), high = position(placements.back());
    if (space && low == high) { Status(T("The outer objects need different positions on this axis.")); return; }
    std::map<std::string,std::vector<uint8_t>> parts;
    for (size_t i = 0; i < placements.size(); ++i)
    {
        const auto& p = placements[i];
        glm::dvec3 delta(offset);
        if (!mirror && action != Arrangement::Move)
        {
            if (space && (i == 0 || i + 1 == placements.size())) continue;
            const double target = space ? low + (high-low) * double(i) / double(placements.size()-1) : position(primary);
            delta[axis] = target - position(p);
        }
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
            if (std::abs(glm::determinant(world)) < 1e-10 ||
                std::abs(glm::determinant(glm::dmat4(stored))) < 1e-10) return fail();
            const auto result = p.fProxy || world == glm::dmat4(stored)
                ? reflection * glm::dmat4(stored)
                : glm::dmat4(stored) * glm::inverse(world) * reflection * world;
            float values[12];
            if (!FBytesFromMat(glm::mat4(result), values)) return fail();
            std::memcpy(bytes.data()+at, values, sizeof(values));
            continue;
        }
        if (!p.fProxy)
        {
            // World = ancestors * stored. Convert a world-space displacement
            // to record space, including parents attached during level loading.
            const glm::dmat3 basis(MatWorld(p.ploLive));
            if (std::abs(glm::determinant(basis)) < 1e-10) return fail();
            if (basis != glm::dmat3(stored)) delta = glm::dmat3(stored) * (glm::inverse(basis) * delta);
        }
        else if (std::abs(glm::determinant(glm::dmat3(stored))) < 1e-10) return fail();
        for (int j = 0; j < 3; ++j)
        {
            if (delta[j] == 0.0) continue;
            const float value = float(double(stored[3][j]) + delta[j]);
            if (!std::isfinite(value)) return fail();
            std::memcpy(bytes.data()+at+(9+j)*sizeof(float), &value, sizeof(value));
        }
    }
    if (parts.empty()) return;
    const char* title = mirror ? T("Mirror") : action == Arrangement::Move ? T("Move all") : space ? T("Distribute evenly") : T("Align to primary");
    const auto label = action == Arrangement::Move ? std::string(title) : std::string(title) + " " + "XYZ"[axis];
    m_proj.begin(label);
    for (auto& [path, bytes] : parts)
        if (!m_proj.setPart(path, std::move(bytes))) { m_proj.cancel(); return fail(); }
    m_proj.end();
    ReapplyFromParts();
    Status(label);
}

void CEditor::DrawArrangement()
{
    const auto row = [&](Arrangement action, const char* title, const char* hint) {
        ImGui::PushID(int(action));
        ImGui::TextWrapped("%s", title);
        const float button = std::max(24.f,(ImGui::GetContentRegionAvail().x-2*ImGui::GetStyle().ItemSpacing.x)/3);
        ImGui::BeginDisabled(action == Arrangement::Distribute && m_asel.size() < 3);
        for (int axis = 0; axis < 3; ++axis)
        {
            if (axis) ImGui::SameLine();
            const char* axisName[] = {"X", "Y", "Z"};
            if (ImGui::Button(axisName[axis], {button,0})) ArrangeSelection(action,axis);
            EdTip(hint);
        }
        ImGui::EndDisabled();
        ImGui::PopID();
    };
    row(Arrangement::Mirror, T("Mirror"), T("Reflect the selection around its centre on a world axis."));
    row(Arrangement::Align, T("Align to primary"), T("Match the last selected object's world coordinate."));
    row(Arrangement::Distribute, T("Distribute evenly"), T("Space three or more origins evenly. Keep the two outer objects fixed."));
}
