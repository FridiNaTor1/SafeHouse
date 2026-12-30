// Included from editor_scene_palette.inc for Sly 3. Preview and commit use the
// same list. Only a complete, bounded stroke reaches the native transaction.
bool CEditor::ScatterPoints(const ScatterBrush& b, glm::vec3 origin, std::vector<glm::vec3>& points)
{
    points.clear();
    if (b.count < 1 || b.count > 64 || b.radius < 1 || b.radius > 20000 ||
        b.spacing < 1 || b.spacing > 20000 || b.seed < 0 || b.seed > 999999 ||
        b.lift < -2000 || b.lift > 2000 || !std::isfinite(glm::dot(origin, origin))) return false;
    points.reserve(b.count);
    // Fixed integer sequence, independent of the platform's random library
    // and of the global game RNG. Reject points outside a disk or too close.
    uint32_t state = uint32_t(b.seed) + 0x9e3779b9u;
    auto sample = [&]() {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return int(state >> 16) - 32768;
    };
    const double gap2 = double(b.spacing) * b.spacing;
    int rays = 0;
    for (int attempt = 0; attempt < 64 * b.count && int(points.size()) < b.count; ++attempt)
    {
        const int x = sample(), y = sample();
        if (int64_t(x)*x + int64_t(y)*y > 32767LL*32767) continue;
        glm::vec3 p = origin + glm::vec3(float(double(x)*b.radius/32768), float(double(y)*b.radius/32768), 0);
        const auto tooClose = [&](const glm::vec3& q) {
            const auto v = glm::dvec2(p) - glm::dvec2(q);
            return glm::dot(v,v) < gap2;
        };
        if (std::any_of(points.begin(), points.end(), tooClose)) continue;
        if (b.ground)
        {
            // Avoid scattering down cliffs or into another storey. A failed
            // ray never substitutes an object floating at the brush origin.
            if (++rays > 256) break;
            glm::vec3 hit;
            if (!FSnapDown(p,hit) || std::abs(hit.z-origin.z) > 150.f) continue;
            p.z = hit.z;
        }
        p.z += float(b.lift);
        points.push_back(p);
    }
    return int(points.size()) == b.count;
}

void CEditor::DrawScatterPreview(const glm::vec3& origin, const std::vector<glm::vec3>& points, bool valid)
{
    const auto& view = m_forgeLayout.viewport;
    auto* pen = ImGui::GetForegroundDrawList();
    const auto colour = valid ? IM_COL32(76,240,172,255) : IM_COL32(255,130,114,255);
    pen->PushClipRect(view.min,view.max,true);
    ImVec2 last{};
    bool had = false;
    for (int i=0; i<=64; ++i)
    {
        const float angle = float(i) * (6.28318530718f/64.f);
        ImVec2 p;
        const bool projected = FProject(origin + float(m_scatterBrush.radius)*glm::vec3(std::cos(angle),std::sin(angle),0),p);
        if (had && projected) pen->AddLine(last,p,colour,1.8f);
        if (projected) last = p;
        had = projected;
    }
    for (const auto& pos : points)
    {
        ImVec2 p;
        if (!FProject(pos,p)) continue;
        pen->AddCircleFilled(p,6,IM_COL32(20,24,36,200));
        pen->AddCircle(p,6,colour,14,1.5f);
        pen->AddCircleFilled(p,2,colour);
    }
    pen->PopClipRect();
    ImGui::SetTooltip("%d / %d  ·  %s", int(points.size()), m_scatterBrush.count,
        valid ? T("Release to scatter. Esc cancels.") : T("Reduce spacing or enlarge the brush."));
}

void CEditor::DrawScatterSettings()
{
    auto& b = m_scatterBrush;
    const auto value = [](const char* title, int& number, int lo, int hi, const char* fmt) {
        ImGui::PushID(title);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(title);
        ImGui::SameLine(105);
        ImGui::SetNextItemWidth(-1);
        ImGui::DragInt("##value",&number,1.f,lo,hi,fmt,ImGuiSliderFlags_AlwaysClamp);
        ImGui::PopID();
    };
    value(T("Copies"), b.count, 1, 64, "%d");
    value(T("Radius"), b.radius, 1, 20000, "%d cm");
    value(T("Min. gap"), b.spacing, 1, 20000, "%d cm");
    EdTip(T("Minimum distance between group centres in this stroke."));
    value(T("Seed"), b.seed, 0, 999999, "%d");
    EdTip(T("Change the seed to try a different pattern."));
    value(T("Z offset"), b.lift, -2000, 2000, "%d cm");
    ImGui::Checkbox(T("Follow ground"), &b.ground);
    EdTip(T("Use nearby ground within 150 cm of the centre height."));
}

void CEditor::ScatterCommand(const std::string& arg)
{
    // Trusted automation mirrors a brush stroke at an exact height.
    const auto split = arg.find(':');
    if (split == std::string::npos) { Status("prefabscatter: expected name and settings"); return; }
    const std::string name = arg.substr(0,split);
    ScatterBrush b;
    b.ground = false;
    glm::vec3 origin{};
    std::istringstream read(arg.substr(split+1));
    char c[6];
    if (!(read >> origin.x >> c[0] >> origin.y >> c[1] >> origin.z >> c[2] >> b.radius >>
          c[3] >> b.spacing >> c[4] >> b.count >> c[5] >> b.seed) ||
          std::string(c,6) != ",,::::" || !(read >> std::ws).eof())
    {
        Status("prefabscatter: invalid coordinates or brush settings");
        return;
    }
    ListPrefabs();
    for (const auto& group : m_aprefab)
    {
        if (name != group.name) continue;
        const auto path = group.path;
        std::vector<glm::vec3> points;
        if (!ScatterPoints(b,origin,points))
        {
            std::printf("editor: prefabscatter: crowded\n");
            Status(T("Reduce spacing or enlarge the brush."));
            return;
        }
        std::string error;
        if (!PlacePrefabBatch(path,points,error)) Status("prefabscatter: " + error);
        else std::printf("editor: prefabscatter: placed %d copies\n",b.count);
        return;
    }
    Status("prefabscatter: unknown group");
}
