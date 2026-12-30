// The map editor's lighting and sky (notes/EDITOR_PLAN.md round 5, item 5; Sly 2): the Lighting tab. The level's
// lights (class 0x04: kind, colour (HSV, option 152), strength (153), falloff near / far (155)) listed with their
// colour picker, strength and radius, moved to the view, added (a copy of one of the level's, else another level's
// light) and removed; the world's camera options (the world file's camera list, sw.cpp aoptCm: fog near / far / colour /
// most (166 / 167 / 168 / 169), far clip (165), field of view (161)) edited in place or added, with a live fog preview
// in the view; the skies (class 0x61) and the level's lighting kind (the world lights or the baked approximation).
// Every edit is a byte patch of the level's parts (one undo step); the lights re-light the view at once.

namespace edimpl
{

namespace
{
glm::vec3 RgbOfHsv(glm::vec3 hsv)
{
    // (the light's HSV as stored: hue in degrees, saturation and value 0..1)
    const float h = std::fmod(std::fmod(hsv.x, 360.0f) + 360.0f, 360.0f) / 60.0f, s = std::clamp(hsv.y, 0.0f, 1.0f), v = std::max(0.0f, hsv.z);
    const int i = int(h);
    const float f = h - float(i), p = v * (1 - s), q = v * (1 - s * f), t = v * (1 - s * (1 - f));
    switch (i % 6)
    {
    case 0: return {v, t, p};
    case 1: return {q, v, p};
    case 2: return {p, v, t};
    case 3: return {p, q, v};
    case 4: return {t, p, v};
    default: return {v, p, q};
    }
}
glm::vec3 HsvOfRgb(glm::vec3 c)
{
    const float mx = std::max({c.r, c.g, c.b}), mn = std::min({c.r, c.g, c.b}), d = mx - mn;
    float h = 0.0f;
    if (d > 1e-6f)
    {
        if (mx == c.r) h = 60.0f * std::fmod((c.g - c.b) / d, 6.0f);
        else if (mx == c.g) h = 60.0f * ((c.b - c.r) / d + 2.0f);
        else h = 60.0f * ((c.r - c.g) / d + 4.0f);
    }
    if (h < 0) h += 360.0f;
    return {h, mx > 0 ? d / mx : 0.0f, mx};
}
}  // namespace

#if EDGAME_SLY2
// a world camera option's field (the recorder's aworldopt; null: the level has none)
const EDITFIELD* CEditor::PworldOpt(int iList, int eopid) const
{
    for (const EDITFIELD& f : m_rec.aworldopt)
        if (f.i == iList && f.eopid == eopid) return &f;
    return nullptr;
}

bool CEditor::FWorldOptFloat(int eopid, float& g, int iList, int iFloat) const
{
    const EDITFIELD* pf = PworldOpt(iList, eopid);
    std::string rel;
    std::size_t ib = 0;
    std::vector<uint8_t> ab;
    if (!pf || !FLocate(pf->ib + 4 * std::size_t(iFloat), 4, rel, ib) || !m_proj.readPart(rel, ab) || ib + 4 > ab.size()) return false;
    std::memcpy(&g, ab.data() + ib, 4);
    return true;
}

// a camera option set: patched in place, or added at the list's start (S16 eopid, the value); the world loaded again
bool CEditor::FSetWorldOpt(int eopid, const void* pv, std::size_t cb, std::string& error, int iList)
{
    const EDITFIELD* pf = PworldOpt(iList, eopid);
    std::string rel;
    std::size_t ib = 0;
    const std::string label = std::string(T("World option")) + " " + StrOption(eopid);
    if (pf)
    {
        if (!FLocate(pf->ib, cb, rel, ib)) { error = T("this option is not in a binary part"); return false; }
        m_proj.begin(label, false);
        const bool f = m_proj.patch(rel, ib, pv, cb);
        m_proj.end();
        if (!f) { error = "could not write"; return false; }
        // (the loaded world's copy too: the lighting and the fog read it)
        for (OPT& o : iList ? m_psw->aoptCm : m_psw->aoptSw)
            if (o.eopid == eopid && !o.aval.empty())
            {
                if (OptType(pf->k).cf) std::memcpy(o.aval[0].ag.data(), pv, std::min<std::size_t>(cb, sizeof(float) * o.aval[0].ag.size()));
                else std::memcpy(&o.aval[0].n, pv, std::min<std::size_t>(cb, 4));
            }
        ReloadWorldOpts();
        RelightView();
        return true;
    }
    if (!m_rec.aibWorldOptList[iList] || !FLocate(m_rec.aibWorldOptList[iList], 2, rel, ib)) { error = T("the world's camera options are not in a binary part"); return false; }
    std::vector<uint8_t> ab(2);
    const int16_t e = int16_t(eopid);
    std::memcpy(ab.data(), &e, 2);
    ab.insert(ab.end(), static_cast<const uint8_t*>(pv), static_cast<const uint8_t*>(pv) + cb);
    m_proj.begin(label, true);
    const bool f = m_proj.spliceBytes(rel, ib, 0, ab, EnclosingSizeFields(rel, ib));
    m_proj.end();
    if (!f) { error = "could not write"; return false; }
    Reload(m_plSel ? m_plSel->oid : 0);
    return true;
}

// the world's fog read back into the view's preview (the parts' values: no reload needed)
void CEditor::ReloadWorldOpts()
{
    float g = 0;
    m_fogNear = FWorldOptFloat(166, g) ? g : 500.0f;
    m_fogFar = FWorldOptFloat(167, g) ? g : 20000.0f;
    m_fogMax = FWorldOptFloat(169, g) ? g : 0.5f;
    m_rgbaFog = 0x80303030u;
    if (const EDITFIELD* pf = PworldOpt(1, 168))
    {
        std::string rel;
        std::size_t ib = 0;
        std::vector<uint8_t> ab;
        if (FLocate(pf->ib, 4, rel, ib) && m_proj.readPart(rel, ab) && ib + 4 <= ab.size()) std::memcpy(&m_rgbaFog, ab.data() + ib, 4);
    }
    ApplyFogPreview();
}

void CEditor::ApplyFogPreview()
{
    m_opts.fFog = m_fFogPreview && m_fogNear > 0 && m_fogFar > m_fogNear;
    m_opts.sFogNear = m_fogNear;
    m_opts.sFogFar = m_fogFar;
    m_opts.uFogMax = m_fogMax;
    m_opts.rgbaFog = m_rgbaFog;
}
#endif

// a light's colour / strength / falloff (false: not stored as an option of it)
bool CEditor::FLightValues(LO* plo, glm::vec3& hsv, float& strength, glm::vec2& falloff) const
{
    bool f = false;
    for (int i = 0; i < 3; ++i) hsv[i] = 0;
    strength = 0;
    falloff = glm::vec2(0);
    for (const OPT& o : plo->aopt)
    {
        if (o.aval.empty()) continue;
        if (o.eopid == EDEOPID(152)) { hsv = glm::vec3(o.aval[0].ag[0], o.aval[0].ag[1], o.aval[0].ag[2]); f = true; }
        else if (o.eopid == EDEOPID(153)) strength = o.aval[0].ag[0];
        else if (o.eopid == EDEOPID(155)) falloff = glm::vec2(o.aval[0].ag[0], o.aval[0].ag[1]);
    }
    return f;
}

void CEditor::DrawLightingTab()
{
#if EDGAME_SLY2
    if (!m_fWorldOptsRead) { ReloadWorldOpts(); m_fWorldOptsRead = true; }
    ImGui::TextColored(st::vec(st::muted), "%s", T("The level's lights, its fog and its skies. Changes re-light the view at once; the play test shows them in the game."));
    // ---- fog and the camera's world options (the world file's camera list: 166 / 167 / 168 / 169, 165)
    ImGui::SeparatorText(T("Fog and view distance"));
    if (ImGui::Checkbox(T("Preview the fog in the view"), &m_fFogPreview)) ApplyFogPreview();
    auto floatOpt = [&](int eopid, const char* label, float vDefault, float vMax) {
        float g = vDefault;
        const bool fHave = FWorldOptFloat(eopid, g);
        ImGui::PushID(eopid);
        ImGui::SetNextItemWidth(160);
        float g2 = g;
        ImGui::DragFloat(label, &g2, vMax / 2000.0f, 0.0f, vMax, "%.2f");
        if (ImGui::IsItemDeactivatedAfterEdit() || (!ImGui::IsItemActive() && g2 != g && ImGui::IsItemEdited()))
        {
            std::string error;
            if (!FSetWorldOpt(eopid, &g2, 4, error)) Status(error);
        }
        if (!fHave) { ImGui::SameLine(); ImGui::TextDisabled("%s", T("(the game's default; a change adds it)")); }
        ImGui::PopID();
    };
    floatOpt(166, T("fog starts (distance)"), 500.0f, 100000.0f);
    floatOpt(167, T("fog full (distance)"), 20000.0f, 200000.0f);
    floatOpt(169, T("fog at most (0..1)"), 0.5f, 1.0f);
    floatOpt(165, T("far clip (distance)"), 30000.0f, 400000.0f);
    {
        // FOGCOL: the GS register's R, G, B bytes (the top byte kept)
        float c[4] = {float(m_rgbaFog & 0xFF) / 255.0f, float((m_rgbaFog >> 8) & 0xFF) / 255.0f, float((m_rgbaFog >> 16) & 0xFF) / 255.0f, 1.0f};
        ImGui::SetNextItemWidth(160);
        if (ImGui::ColorEdit3(T("fog colour"), c, ImGuiColorEditFlags_NoInputs) || ImGui::IsItemDeactivatedAfterEdit())
        {
            auto b = [](float x) { return uint32_t(std::clamp(int(std::lround(x * 255.0f)), 0, 255)); };
            const uint32_t u = b(c[0]) | (b(c[1]) << 8) | (b(c[2]) << 16) | (m_rgbaFog & 0xFF000000u);
            if (u != m_rgbaFog && !ImGui::IsMouseDown(ImGuiMouseButton_Left))
            {
                std::string error;
                if (!FSetWorldOpt(168, &u, 4, error)) Status(error);
            }
            else { m_rgbaFog = u; ApplyFogPreview(); }
        }
    }
    // ---- the world shader: the colour every lit model gets on top of its lights (lightsw.cpp: the SW's options 914 HSV,
    // 916 scale, 915 alpha)
    ImGui::SeparatorText(T("Ambient colour (the world shader)"));
    {
        float h = 180.0f, sat = 255.0f, val = 255.0f, scale = 90.0f;
        const bool fHave = FWorldOptFloat(914, h, 0, 0);
        FWorldOptFloat(914, sat, 0, 1);
        FWorldOptFloat(914, val, 0, 2);
        FWorldOptFloat(916, scale, 0, 0);
        const glm::vec3 rgb = RgbOfHsv(glm::vec3(h, sat / 255.0f, val / 255.0f));
        float c[3] = {rgb.r, rgb.g, rgb.b};
        ImGui::ColorEdit3(T("ambient colour"), c, ImGuiColorEditFlags_NoInputs);
        if (ImGui::IsItemDeactivatedAfterEdit())
        {
            glm::vec3 h2 = HsvOfRgb(glm::vec3(c[0], c[1], c[2]));
            h2.y *= 255.0f;
            h2.z *= 255.0f;
            std::string error;
            if (!FSetWorldOpt(914, &h2.x, 12, error, 0)) Status(error);
        }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(120);
        float s2 = scale;
        ImGui::DragFloat(T("ambient strength"), &s2, 1.0f, 0.0f, 255.0f, "%.0f");
        if (ImGui::IsItemDeactivatedAfterEdit())
        {
            std::string error;
            if (!FSetWorldOpt(916, &s2, 4, error, 0)) Status(error);
        }
        if (!fHave) { ImGui::SameLine(); ImGui::TextDisabled("%s", T("(the game's default; a change adds it)")); }
    }
    // ---- the lights
    std::vector<LO*> alight;
    for (const auto& up : m_psw->aploAll)
        if (up->Cid() == EDCID(0x04) && m_mpobj.count(up.get())) alight.push_back(up.get());
    char head[96];
    std::snprintf(head, sizeof(head), "%s (%zu)", T("Lights"), alight.size());
    ImGui::SeparatorText(head);
    if (ImGui::Button(T("Add a light at the view"))) AddLight(PosViewGround() + glm::vec3(0, 0, 300.0f));
    EdTip(T("A copy of one of the level's lights (another level's when it has none), 300 above the ground in the middle of the view"));
    ImGui::BeginChild("lights", ImVec2(0, 0));
    int n = 0;
    for (LO* pl : alight)
    {
        if (++n > 400) break;
        ImGui::PushID(pl);
        glm::vec3 hsv;
        float strength;
        glm::vec2 falloff;
        const bool fColour = FLightValues(pl, hsv, strength, falloff);
        if (ImGui::Selectable(NameOfObject(pl).c_str(), m_plSel == pl, 0, ImVec2(170, 0))) Select(pl);
        ImGui::SameLine();
        if (fColour)
        {
            // (HSV as the game stores it: hue in degrees, saturation and value 0..255: lightsw.cpp UserRgbFromUserHsv)
            const glm::vec3 rgb = RgbOfHsv(glm::vec3(hsv.x, hsv.y / 255.0f, std::min(hsv.z, 255.0f) / 255.0f));
            float c[3] = {rgb.r, rgb.g, rgb.b};
            ImGui::ColorEdit3("##c", c, ImGuiColorEditFlags_NoInputs);
            if (ImGui::IsItemDeactivatedAfterEdit())
            {
                glm::vec3 h2 = HsvOfRgb(glm::vec3(c[0], c[1], c[2]));
                h2.y *= 255.0f;
                h2.z *= 255.0f;
                SetLightOption(pl, 152, &h2.x, 12);
            }
            ImGui::SameLine();
        }
        ImGui::SetNextItemWidth(90);
        float s2 = strength;
        ImGui::DragFloat(T("strength"), &s2, 1.0f, 0.0f, 255.0f, "%.0f");
        if (ImGui::IsItemDeactivatedAfterEdit()) SetLightOption(pl, 153, &s2, 4);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(150);
        float f2[2] = {falloff.x, falloff.y};
        ImGui::DragFloat2(T("radius (near, far)"), f2, 4.0f, 0.0f, 100000.0f, "%.0f");
        if (ImGui::IsItemDeactivatedAfterEdit()) SetLightOption(pl, 155, f2, 8);
        ImGui::SameLine();
        if (ImGui::SmallButton(T("At the view"))) MoveLightTo(pl, PosViewGround() + glm::vec3(0, 0, 300.0f));
        ImGui::PopID();
    }
    ImGui::EndChild();
    // ---- skies
    std::vector<LO*> asky;
    for (const auto& up : m_psw->aploAll)
        if (up->Cid() == EDCID(0x61)) asky.push_back(up.get());
    if (!asky.empty())
    {
        ImGui::SeparatorText(T("Skies"));
        for (LO* ps : asky)
        {
            ImGui::PushID(ps);
            if (ImGui::SmallButton(NameOfObject(ps).c_str())) Select(ps);
            ImGui::SameLine();
            ImGui::PopID();
        }
        ImGui::NewLine();
    }
#elif EDGAME_SLY3
    // Each editor has its own ImGui context. Never use a saved selection pointer
    // after undo/redo, a structural change, or switching worlds.
    struct Draft {
        float rgb[3]{}, strength{}, angle{}, range[2]{}, xyz[3]{};
    };
    struct Browser {
        const void* owner{};
        const void* world{};
        char query[96]{};
        int kind{};
        bool nearest{}, details{};
        const LO* selection{};
        Draft draft{}, source{};
    };
    const auto different = [](const Draft& a, const Draft& b) {
        return !std::equal(a.rgb, a.rgb+3, b.rgb) || a.strength != b.strength || a.angle != b.angle ||
            !std::equal(a.range, a.range+2, b.range) || !std::equal(a.xyz, a.xyz+3, b.xyz);
    };
    static thread_local Browser ui;
    if (ui.owner != this || ui.world != m_psw.get())
    {
        ui = Browser{};
        ui.owner = this;
        ui.world = m_psw.get();
    }
    const auto rgbOf = [](const LIGHTPARAMS& p) {
        return RgbOfHsv({p.hsv[0], p.hsv[1] / 255.0f, std::clamp(p.hsv[2], 0.0f, 255.0f) / 255.0f});
    };
    const auto lower = [](std::string value) {
        for (char& ch : value) ch = char(std::tolower(static_cast<unsigned char>(ch)));
        return value;
    };
    const auto kindName = [](int kind) {
        return kind == 0 ? T("Directional") : kind == 1 ? T("Point light") : T("Other");
    };
    const float em = ImGui::GetFontSize();
    const float gap = ImGui::GetStyle().ItemSpacing.x;
    const auto buttonWidth = [](const char* text) {
        return ImGui::CalcTextSize(text).x + ImGui::GetStyle().FramePadding.x * 2;
    };
    const auto joinIfRoom = [&](const char* text) {
        if (ImGui::GetItemRectMax().x + gap + buttonWidth(text) <=
            ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x) ImGui::SameLine();
    };
    const float width = ImGui::GetContentRegionAvail().x;
    const bool split = width >= 46.0f * em;
    LO* light = m_plSel && m_mpobj.count(m_plSel) && m_plSel->Cid() == EDCID(0x04) ? m_plSel : nullptr;
    if (!light) { ui.selection = nullptr; ui.details = false; }
    if (!split && light && ui.selection != light) ui.details = true;
    const bool browsing = split || !ui.details;

    struct Row {
        LO* object;
        LIGHTPARAMS p;
        float distance;
        glm::vec3 rgb;
        std::string hex;
    };
    std::vector<Row> rows;
    auto hex = [](const glm::vec3& rgb) {
        const auto channel = [](float f) { return unsigned(std::lround(255 * std::clamp(f, 0.0f, 1.0f))); };
        return Fmt("#%02X%02X%02X", channel(rgb.r), channel(rgb.g), channel(rgb.b));
    };
    for (const auto& entry : m_psw->aploAll)
    {
        if (!browsing) break;
        LO* object = entry.get();
        if (object->Cid() != EDCID(0x04) || !m_mpobj.count(object)) continue;
        const LIGHTPARAMS p = LightParamsOfLo(object);
        const auto rgb = rgbOf(p);
        const float distance = glm::length(PosWorld(object) - m_cam.pos);
        rows.push_back({object, p, std::isfinite(distance) ? distance : FLT_MAX, rgb, hex(rgb)});
    }
    if (browsing && rows.empty()) { ImGui::TextWrapped("%s", T("No editable lights in this level.")); return; }
    ImGui::PushID("lighting3");
    if (browsing)
    {
        const float listWidth = split ? std::clamp(width * 0.38f, 20 * em, 30 * em) : 0;
        ImGui::BeginChild("browser", ImVec2(listWidth, 0), ImGuiChildFlags_Border);
        ImGui::SetNextItemWidth(-buttonWidth(T("Clear")) - gap);
        bool filterChanged = ImGui::InputTextWithHint("##find", T("Name, ID or hex colour"), ui.query, sizeof(ui.query));
        ImGui::SameLine();
        if (ImGui::Button(T("Clear")))
        {
            ui.query[0] = 0;
            ui.kind = 0;
            ui.nearest = false;
            filterChanged = true;
        }
        const char* filters[] = {T("All lights"), T("Directional"), T("Point light"), T("Other")};
        const float nearestWidth = ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x + ImGui::CalcTextSize(T("Nearest")).x;
        const bool fit = ImGui::GetContentRegionAvail().x > nearestWidth + gap + 10 * em;
        ImGui::SetNextItemWidth(fit ? -nearestWidth - gap : -FLT_MIN);
        filterChanged |= ImGui::Combo("##kind", &ui.kind, filters, IM_ARRAYSIZE(filters));
        if (fit) ImGui::SameLine();
        filterChanged |= ImGui::Checkbox(T("Nearest"), &ui.nearest);
        EdTip(T("Sort by distance to the viewport camera."));
        const auto total = rows.size();
        const auto query = lower(ui.query);
        rows.erase(std::remove_if(rows.begin(), rows.end(), [&](const Row& row) {
            const int type = row.p.kind == 0 ? 1 : row.p.kind == 1 ? 2 : 3;
            if (ui.kind && type != ui.kind) return true;
            return !query.empty() && lower(NameOfObject(row.object) + " " + std::to_string(row.object->oid) +
                " " + kindName(row.p.kind) + " " + row.hex).find(query) == std::string::npos;
        }), rows.end());
        if (ui.nearest) std::stable_sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) { return a.distance < b.distance; });
        ImGui::TextDisabled("%zu / %zu  ·  %s", rows.size(), total, T("Lights"));
        if (!split && light)
        {
            joinIfRoom(T("Edit selection"));
            if (ImGui::SmallButton(T("Edit selection"))) ui.details = true;
        }
        const float rowH = 2 * em + 8;
        ImGui::BeginChild("results", ImVec2(0, std::max(rowH * 1.2f, ImGui::GetContentRegionAvail().y)));
        if (filterChanged) ImGui::SetScrollY(0);
        if (rows.empty()) ImGui::TextWrapped("%s", T("No matching lights. Clear the filters to see all lights."));
        const bool locked = light && ui.selection == light && different(ui.source, ui.draft);
        ImGuiListClipper clip;
        clip.Begin(int(rows.size()), rowH + ImGui::GetStyle().ItemSpacing.y);
        if (!filterChanged && light && ui.selection != light)
            for (int i = 0; i < int(rows.size()); ++i)
                if (rows[i].object == light) { clip.IncludeItemByIndex(i); break; }
        while (clip.Step())
            for (int i = clip.DisplayStart; i < clip.DisplayEnd; ++i)
            {
                const auto& row = rows[i];
                LO* object = row.object;
                ImGui::PushID(object);
                const auto origin = ImGui::GetCursorScreenPos();
                const float w = ImGui::GetContentRegionAvail().x;
                const auto swatch = ImGui::ColorConvertFloat4ToU32({row.rgb.r, row.rgb.g, row.rgb.b, 1});
                bool selected = object == light;
                ImGui::BeginDisabled(locked && !selected);
                if (ImGui::Selectable("##select", selected, ImGuiSelectableFlags_AllowDoubleClick, ImVec2(0, rowH)))
                {
                    SelectOnly(object);
                    light = object;
                    selected = ui.details = true;
                    if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) FrameSelected();
                }
                ImGui::EndDisabled();
                auto* draw = ImGui::GetWindowDrawList();
                const float mark = 1.5f * em;
                const float y = origin.y + (rowH - mark) / 2;
                draw->AddRectFilled({origin.x + 3, y}, {origin.x + 3 + mark, y + mark}, swatch, 4);
                draw->AddRect({origin.x + 3, y}, {origin.x + 3 + mark, y + mark}, ImGui::GetColorU32(ImGuiCol_Border), 4);
                const auto name = Fmt("%s  ·  %d", kindName(row.p.kind), object->oid);
                const auto distance = Fmt("%.1f m", row.distance * 0.01f);
                const float start = origin.x + mark + 11;
                const float end = origin.x + w - 4;
                draw->PushClipRect(origin, {origin.x+w, origin.y+rowH}, true);
                draw->AddText({start, origin.y+3}, ImGui::GetColorU32(ImGuiCol_Text), name.c_str());
                const auto muted = ImGui::GetColorU32(ImGuiCol_TextDisabled);
                const auto summary = Fmt("%s  ·  %s %.1f", row.hex.c_str(), T("Power"), row.p.strength);
                const auto compact = Fmt("%s  ·  %.1f", row.hex.c_str(), row.p.strength);
                draw->AddText({start, origin.y+em+5}, muted,
                    start + ImGui::CalcTextSize(summary.c_str()).x < end ? summary.c_str() : compact.c_str());
                const float distanceX = end - ImGui::CalcTextSize(distance.c_str()).x;
                if (start + ImGui::CalcTextSize(name.c_str()).x + gap < distanceX)
                    draw->AddText({distanceX, origin.y+3}, muted, distance.c_str());
                draw->PopClipRect();
                if (locked && !selected && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                    ImGui::SetTooltip("%s", T("Apply or revert the current light before selecting another."));
                else if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
                {
                    const auto p = PosWorld(object);
                    ImGui::SetTooltip("%s\n%s  ·  %s\nX %.0f   Y %.0f   Z %.0f\n%s", NameOfObject(object).c_str(),
                        summary.c_str(), distance.c_str(), p.x, p.y, p.z, split ? T("Double-click to frame this light.") : T("Edit selection"));
                }
                ImGui::PopID();
                if (selected && !filterChanged && ui.selection != light) ImGui::SetScrollHereY();
            }
        ImGui::EndChild();
        ImGui::EndChild();
        if (!split) { ImGui::PopID(); return; }
        ImGui::SameLine();
    }
    ImGui::BeginChild("properties", ImVec2(0, 0), ImGuiChildFlags_Border);
    const auto finish = [] { ImGui::EndChild(); ImGui::PopID(); };
    if (!light)
    {
        ImGui::SeparatorText(T("Choose a light"));
        ImGui::TextWrapped("%s", T("Select a swatch to adjust colour and brightness. Double-click to frame the light in the viewport."));
        if (!rows.empty() && ImGui::Button(T("Focus nearest light")))
        {
            const auto nearest = std::min_element(rows.begin(), rows.end(), [](const Row& a, const Row& b) { return a.distance < b.distance; });
            SelectOnly(nearest->object);
            FrameSelected();
        }
        finish();
        return;
    }
    const auto params = LightParamsOfLo(light);
    const auto rgb = rgbOf(params);
    const auto pos = PosWorld(light);
    const Draft values{{rgb.r, rgb.g, rgb.b}, params.strength, params.angle, {params.sNear, params.sFar}, {pos.x, pos.y, pos.z}};
    if (ui.selection != light || different(ui.source, values))
    {
        ui.selection = light;
        ui.source = ui.draft = values;
        ImGui::SetScrollY(0);
    }
    Draft& draft = ui.draft;
    const auto field = [&](int option, int count) {
        const int i = IfieldOption(light, EDEOPID(option));
        if (i < 0) return -1;
        const OPTTYPE type = OptType(m_rec.afield[std::size_t(i)].k);
        return type.cf == count && type.cb == count * int(sizeof(float)) ? i : -1;
    };
    const int colourField = field(152, 3), strengthField = field(153, 1);
    const int angleField = params.kind == 0 ? field(154, 1) : -1;
    const int falloffField = params.kind == 1 ? field(155, 2) : -1;
    PLACE place;
    const bool hasPlacement = FPlace(light, place);
    const bool ownPlacement = hasPlacement && !place.fProxy && place.ploLive == light;
    const bool canCopy = PloTopLevel(light) == light && (!hasPlacement || ownPlacement);
    const bool pending = different(draft, values);
    if (!split)
    {
        ImGui::BeginDisabled(pending);
        if (ImGui::Button(T("All lights"))) ui.details = false;
        ImGui::EndDisabled();
        joinIfRoom(T("Frame"));
    }
    if (ImGui::Button(T("Frame"))) { SelectOnly(light); FrameSelected(); }
    EdTip(T("Frame the selected light."));
    ImGui::BeginDisabled(pending);
    ImGui::BeginDisabled(!ownPlacement);
    joinIfRoom(T("Move"));
    if (ImGui::Button(T("Move"))) { SelectOnly(light); m_tool = 1; m_gizmo = 0; m_fCurveMode = false; }
    EdTip(T("Move the selected light with the viewport arrows (W)."));
    if (params.kind == 0)
    {
        joinIfRoom(T("Aim light"));
        if (ImGui::Button(T("Aim light"))) { SelectOnly(light); m_tool = 1; m_gizmo = 1; m_fCurveMode = false; }
        EdTip(T("Rotate the light in the viewport (E)."));
    }
    ImGui::EndDisabled();
    ImGui::BeginDisabled(!canCopy);
    joinIfRoom(T("Duplicate"));
    const bool duplicate = ImGui::Button(T("Duplicate"));
    EdTip(T("Copy the light with its current settings."));
    ImGui::EndDisabled();
    ImGui::EndDisabled();
    if (duplicate)
    {
        const int oid = light->oid;
        finish();
        SelectOnly(light);
        Duplicate();
        if (m_plSel && m_plSel->oid != oid) FrameSelected();
        return;
    }
    ImGui::SeparatorText(Fmt("%s  ·  %d", kindName(params.kind), light->oid).c_str());
    ImGui::PushID(light);
    const float footerWidth = buttonWidth(T("Apply")) + buttonWidth(T("Revert")) +
        buttonWidth(T("Undo")) + buttonWidth(T("Redo")) + 3 * gap;
    const int footerLines = footerWidth > ImGui::GetContentRegionAvail().x ? 2 : 1;
    const float footer = footerLines * ImGui::GetFrameHeightWithSpacing() + ImGui::GetStyle().ItemSpacing.y;
    ImGui::BeginChild("fields", {0, std::max(3 * em, ImGui::GetContentRegionAvail().y - footer)});
    if (colourField >= 0)
    {
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(T("Light colour"));
        if (ImGui::GetContentRegionAvail().x > ImGui::CalcTextSize(T("Light colour")).x + 12 * em)
            ImGui::SameLine();
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::ColorEdit3("##colour", draft.rgb, ImGuiColorEditFlags_DisplayHex | ImGuiColorEditFlags_NoLabel);
        struct Preset { const char* name; int rgb; };
        const Preset presets[] = {{T("Lantern"), 0xFFA260}, {T("Moonlight"), 0x83B5FF},
            {T("Daylight"), 0xFFF4DC}, {T("Neon"), 0xBF7FFF}, {T("Lagoon"), 0x50E3D0}, {T("White"), 0xFFFFFF}};
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(T("Presets"));
        for (const auto& preset : presets)
        {
            if (ImGui::GetItemRectMax().x + gap + ImGui::GetFrameHeight() <=
                ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x) ImGui::SameLine();
            const auto c = st::vec(preset.rgb);
            if (ImGui::ColorButton(preset.name, c, ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoDragDrop))
            {
                draft.rgb[0] = c.x; draft.rgb[1] = c.y; draft.rgb[2] = c.z;
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s  #%06X", preset.name, unsigned(preset.rgb));
        }
    }
    const auto slider = [&](const char* title, const char* id, float* value, float lo, float hi) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(title);
        if (ImGui::GetContentRegionAvail().x > ImGui::CalcTextSize(title).x + 11 * em) ImGui::SameLine();
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::SliderFloat(id, value, lo, hi, "%.1f", ImGuiSliderFlags_AlwaysClamp);
        EdTip(T("Drag to adjust or Ctrl-click to type an exact value."));
    };
    if (strengthField >= 0) slider(T("Power"), "##power", &draft.strength, 0, 255);
    if (angleField >= 0) slider(T("Cone (degrees)"), "##angle", &draft.angle, 30, 360);
    if (falloffField >= 0)
    {
        ImGui::TextUnformatted(T("Falloff (near / far)"));
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::DragFloat2("##falloff", draft.range, 5, 0, FLT_MAX, "%.1f", ImGuiSliderFlags_AlwaysClamp);
        EdTip(T("Drag the two distances in level units. Use Ctrl-click for exact values."));
    }
    if (ownPlacement)
    {
        ImGui::TextUnformatted(T("Position (X / Y / Z)"));
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::DragFloat3("##position", draft.xyz, 3, 0, 0, "%.1f");
        EdTip(T("World coordinates in level units. Use Ctrl-click for exact values."));
    }
    else ImGui::TextWrapped("X %.1f   Y %.1f   Z %.1f", pos.x, pos.y, pos.z);
    if (colourField < 0 || strengthField < 0 || (params.kind == 0 && angleField < 0) || (params.kind == 1 && falloffField < 0))
        ImGui::TextWrapped("%s", T("Properties without a stored field use the level defaults."));
    if (params.fNoBake || params.fNoContext)
    {
        ImGui::TextDisabled("%s", T("Light usage"));
        if (params.fNoBake) ImGui::TextWrapped("%s", T("Excluded from baked lighting."));
        if (params.fNoContext) ImGui::TextWrapped("%s", T("Excluded from dynamic lighting."));
    }
    ImGui::EndChild();
    const bool changed = different(values, draft);
    ImGui::BeginDisabled(!changed);
    const bool apply = ImGui::Button(T("Apply"));
    EdTip(T("Update the viewport and record all changes as one undo step."));
    joinIfRoom(T("Revert"));
    if (ImGui::Button(T("Revert"))) draft = values;
    EdTip(T("Discard changes since the last Apply."));
    ImGui::EndDisabled();
    ImGui::BeginDisabled(changed || !m_proj.canUndo());
    joinIfRoom(T("Undo"));
    const bool undo = ImGui::Button(T("Undo"));
    if (m_proj.canUndo()) EdTip(m_proj.history().back().label.c_str());
    ImGui::EndDisabled();
    ImGui::BeginDisabled(changed || !m_proj.canRedo());
    joinIfRoom(T("Redo"));
    const bool redo = ImGui::Button(T("Redo"));
    if (m_proj.canRedo()) EdTip(m_proj.redoHistory().back().label.c_str());
    ImGui::EndDisabled();
    ImGui::PopID();
    finish();
    if (undo) { Undo(); return; }
    if (redo) { Redo(); return; }
    if (!apply || !changed) return;

    const bool move = !std::equal(draft.xyz, draft.xyz + 3, values.xyz);
    const bool falloff = !std::equal(draft.range, draft.range + 2, values.range);
    if (falloff && (draft.range[0] < 0 || draft.range[1] <= draft.range[0]))
    {
        Status(T("Far distance must be greater than the near distance."));
        return;
    }

    // Preflight every payload against the recorded part before touching the world.
    // Batch the viewport relight so a colour + power + transform edit rebuilds once.
    struct Write {
        int index;
        const float* data;
        int bytes;
        std::string part;
        std::size_t offset;
    };
    std::vector<Write> patches;
    const auto finite = [](const float* data, int count) {
        return std::all_of(data, data + count, [](float v) { return std::isfinite(v); });
    };
    const auto queue = [&](int index, const float* data, int count) {
        Write write{index, data, count * int(sizeof(float)), {}, 0};
        const std::vector<uint8_t>* bytes = nullptr;
        if (!finite(data, count) || !FFieldBytes(index, write.bytes, write.part, write.offset, bytes)) return false;
        patches.push_back(write);
        return true;
    };
    const auto hsv = HsvOfRgb({draft.rgb[0], draft.rgb[1], draft.rgb[2]});
    const float colour[] = {hsv.x, hsv.y * 255, hsv.z * 255};
    if ((!std::equal(draft.rgb, draft.rgb + 3, values.rgb) && !queue(colourField, colour, 3)) ||
        (draft.strength != values.strength && !queue(strengthField, &draft.strength, 1)) ||
        (draft.angle != values.angle && !queue(angleField, &draft.angle, 1)) ||
        (falloff && !queue(falloffField, draft.range, 2)) ||
        (move && (!ownPlacement || !finite(draft.xyz, 3))))
    {
        Status(T("Check the light values and the stored level fields."));
        return;
    }

    // The usual transform-only undo does not refresh loaded light options.
    // Structural history reloads the level from the restored parts on undo/redo.
    const auto before = m_proj.history().size();
    m_proj.begin(std::string(T("Light")) + " " + std::to_string(light->oid), true);
    bool ok = true;
    const auto original = move ? MatPlace(place) : glm::mat4(1.0f);
    if (move)
    {
        auto world = MatWorld(light);
        world[3] = glm::vec4(draft.xyz[0], draft.xyz[1], draft.xyz[2], 1.0f);
        SetPlaceWorld(place, world);
        ok = FRecordPlace(place, "");
    }
    for (const auto& patch : patches)
        if (ok) ok = m_proj.patch(patch.part, patch.offset, patch.data, patch.bytes);
    m_proj.end();
    if (!ok)
    {
        if (move) SetPlace(place, original);
        if (m_proj.history().size() > before) Undo();
        Status(T("Could not save this light."));
        return;
    }

    bool live = true;
    for (const auto& patch : patches)
    {
        const auto& option = m_rec.afield[patch.index];
        const char* why = nullptr;
        if (!FEditorApplyOption(light, option.eopid, patch.data, patch.bytes, &why)) live = false;
    }
    ui.selection = nullptr;
    Status(T("Light updated. Save the project to keep your changes."));
    if (live) RelightView();
    else Reload(light->oid);
#else
    ImGui::TextDisabled("%s", "Lighting: not for " EDGAME_NAME " yet");
#endif
}

void CEditor::RelightView()
{
    ResetWorldLights();
    UpdateWorldLightsFromSw(m_psw.get());
    if (FHaveWorldLights()) ApplyLighting(m_scene, WorldLights());
    else ApproximateBakeLighting(m_scene);
    BuildSceneGpu(m_scene);
#if EDGAME_SLY3
    RememberLightPoses();
#endif
}

#if EDGAME_SLY2
// a light's option: patched when it has it, else added; the view re-lit
void CEditor::SetLightOption(LO* pl, int eopid, const void* pv, std::size_t cb)
{
    const int ifield = IfieldOption(pl, eopid);
    const std::string label = std::string(T("Light")) + " " + std::to_string(pl->oid) + ": " + StrOption(eopid);
    if (ifield >= 0) FSetOption(ifield, pv, cb, label);
    else
    {
        std::vector<uint8_t> ab(static_cast<const uint8_t*>(pv), static_cast<const uint8_t*>(pv) + cb);
        FAddOption(pl, eopid, ab, label);
    }
    RelightView();
}

void CEditor::MoveLightTo(LO* pl, const glm::vec3& pos)
{
    PLACE p;
    if (!FPlace(pl, p)) { Status(T("this object's transform is not stored in the world file (made at run time)")); return; }
    SetPlaceWorld(p, glm::translate(glm::mat4(1.0f), pos) * glm::mat4(glm::mat3(MatPlace(p))));
    FRecordPlace(p, std::string(T("Light")) + " " + std::to_string(pl->oid));
    RelightView();
}

int CEditor::AddLight(const glm::vec3& pos)
{
    std::string error, from;
    int oid = 0;
    const int iobj = IobjExampleOf(EDCID(0x04));
    if (iobj >= 0) oid = CopyRecord(iobj, CopyGroup(), &pos, true, error);
    else oid = ImportRecordOfClass(EDCID(0x04), pos, from, error);
    if (!oid) { Status(std::string(T("Add a light at the view")) + ": " + error); return 0; }
    RelightView();
    std::printf("editor: light %d at %.0f %.0f %.0f\n", oid, pos.x, pos.y, pos.z);
    return oid;
}

bool CEditor::FLightingVerb(const std::string& verb, const std::string& arg)
{
    auto floats = [&](float* a, int c) { int i = 0; std::stringstream ss(arg); std::string t; while (i < c && std::getline(ss, t, ',')) a[i++] = float(std::atof(t.c_str())); return i; };
    if (verb == "lightadd") { float a[3]; glm::vec3 p = PosViewGround() + glm::vec3(0, 0, 300.0f); if (floats(a, 3) == 3) p = {a[0], a[1], a[2]}; AddLight(p); return true; }   // lightadd[:X,Y,Z]
    if (verb == "lightset" && m_plSel && m_plSel->Cid() == EDCID(0x04))   // lightset:H,S,V,STRENGTH,NEAR,FAR (the selected light)
    {
        float a[6];
        if (floats(a, 6) == 6)
        {
            LO* pl = m_plSel;
            const int oid = pl->oid;
            SetLightOption(pl, 152, a, 12);
            if ((pl = PloOid(oid))) SetLightOption(pl, 153, a + 3, 4);
            if ((pl = PloOid(oid))) SetLightOption(pl, 155, a + 4, 8);
        }
        return true;
    }
    if (verb == "lights")
    {
        for (const auto& up : m_psw->aploAll)
            if (up->Cid() == EDCID(0x04) && m_mpobj.count(up.get()))
            {
                glm::vec3 hsv;
                float s;
                glm::vec2 f;
                FLightValues(up.get(), hsv, s, f);
                const glm::vec3 p = PosWorld(up.get());
                std::printf("editor: light %d at %.0f %.0f %.0f hsv %.1f %.2f %.2f strength %.2f falloff %.0f %.0f\n", up->oid, p.x, p.y, p.z, hsv.x, hsv.y, hsv.z, s, f.x, f.y);
            }
        return true;
    }
    if (verb == "fog")   // fog:NEAR,FAR,MAX,RRGGBB (hex colour, alpha 0x80) or fog: (print)
    {
        std::string error;
        if (!arg.empty())
        {
            float a[3] = {0, 0, 0};
            std::stringstream ss(arg);
            std::string t;
            for (int i = 0; i < 3 && std::getline(ss, t, ','); ++i) a[i] = float(std::atof(t.c_str()));
            std::getline(ss, t, ',');
            if (!FSetWorldOpt(166, &a[0], 4, error) || !FSetWorldOpt(167, &a[1], 4, error) || !FSetWorldOpt(169, &a[2], 4, error)) Status("fog: " + error);
            if (!t.empty())
            {
                const uint32_t rgb = uint32_t(std::strtoul(t.c_str(), nullptr, 16));
                const uint32_t u = ((rgb >> 16) & 0xFF) | (rgb & 0xFF00) | ((rgb & 0xFF) << 16) | 0x80000000u;
                if (!FSetWorldOpt(168, &u, 4, error)) Status("fog: " + error);
            }
        }
        ReloadWorldOpts();
        std::printf("editor: fog %.0f .. %.0f at most %.2f colour %08X (%s)\n", m_fogNear, m_fogFar, m_fogMax, m_rgbaFog, PworldOpt(1, 166) ? "the level's" : "the game's default");
        return true;
    }
    if (verb == "worldopts")   // the world's option lists (0 the SW's, 1 the camera's): eopid, field, kind
    {
        for (const EDITFIELD& f : m_rec.aworldopt)
            std::printf("editor: world option list %d: %d field +0x%X kind %d %s\n", f.i, f.eopid, g_disc.U32Elf(0x2AC880u + uint32_t(f.eopid) * 0x28u + 0x18), f.k, StrOption(f.eopid).c_str());
        return true;
    }
    if (verb == "ambient")   // ambient:H,S,V,SCALE (S, V, SCALE 0..255) or ambient: (print)
    {
        float a[4];
        std::string error;
        if (floats(a, 4) == 4 && (!FSetWorldOpt(914, a, 12, error, 0) || !FSetWorldOpt(916, a + 3, 4, error, 0))) Status("ambient: " + error);
        float h = 0, sat = 0, val = 0, sc = 0;
        FWorldOptFloat(914, h, 0, 0); FWorldOptFloat(914, sat, 0, 1); FWorldOptFloat(914, val, 0, 2); FWorldOptFloat(916, sc, 0, 0);
        std::printf("editor: ambient hsv %.0f %.0f %.0f scale %.0f\n", h, sat, val, sc);
        return true;
    }
    if (verb == "fogpreview") { m_fFogPreview = arg != "0"; ApplyFogPreview(); return true; }
    return false;
}
#else
bool CEditor::FLightingVerb(const std::string&, const std::string&) { return false; }
#endif

}  // namespace edimpl
