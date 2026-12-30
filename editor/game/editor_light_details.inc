// Included after editor_lighting.inc so the inspector and the Lighting tab
// use the same conversion between display RGB and the level's HSV fields.
#if EDGAME_SLY3 && EDFEAT_OPTIONS
namespace edimpl
{
void CEditor::DrawLightDetails(LO* plo, const EDOBJ* po)
{
    if (!m_fLibraryRun || !plo || plo->Cid() != EDCID(0x04) || !po || po->plo != plo) return;
    const LIGHTPARAMS light = LightParamsOfLo(plo);
    const bool directional = light.kind == 0, point = light.kind == 1;
    const char* type = directional ? T("Directional") : point ? T("Point light") : T("Other");
    const bool all = DetailMatch(T("Light"), "Light");
    const auto byId = [&](int option) { return DetailMatch(std::to_string(EDEOPID(option)).c_str()); };
    const bool showType = all || byId(151) || DetailMatch(T("Light type"), "Light type") || DetailMatch("Kind") ||
        DetailMatch(type, directional ? "Directional" : point ? "Point light" : "Other");
    const bool showColour = all || byId(152) || DetailMatch(T("Light colour"), "Light colour") ||
        DetailMatch(T("Colour wheel"), "Colour wheel") || DetailMatch("RGB", "Hex") || DetailMatch("Color", "HSV");
    const bool showPower = all || byId(153) || DetailMatch(T("Power"), "Power") || DetailMatch(T("strength"), "strength");
    const bool showAngle = directional && (all || byId(154) || DetailMatch(T("Cone (degrees)"), "Cone (degrees)") ||
        DetailMatch(T("Angle"), "Angle"));
    const bool range = point && (all || byId(155) || DetailMatch(T("Falloff (near / far)"), "Falloff"));
    const bool showNear = point && (range || DetailMatch(T("Near range"), "Near range"));
    const bool showFar = point && (range || DetailMatch(T("Far range"), "Far range"));
    if (!showType && !showColour && !showPower && !showAngle && !showNear && !showFar) return;

    // Missing options have engine defaults. Never add, resize or guess a field
    // here. Duplicate options are ambiguous because the loader can read both.
    const auto field = [&](int option, int floats) {
        const int id = EDEOPID(option);
        int index = -1;
        for (int i : po->aiopt)
        {
            if (i < 0 || std::size_t(i) >= m_rec.afield.size()) return -1;
            const auto& f = m_rec.afield[i];
            if (f.eopid != id) continue;
            if (index >= 0 || f.plo != plo || f.fk != EDITFK_Option) return -1;
            const OPTTYPE t = OptType(f.k);
            const int bytes = floats ? 4 * floats : 4;
            if (t.cf != floats || t.cb != bytes || (!floats && t.ci != 1) ||
                f.ibEnd < f.ib || f.ibEnd - f.ib != std::size_t(bytes)) return -1;
            int kind{}, flags{};
            if (!FEditorOptionInfo(id, kind, flags) || kind != f.k || !(flags & 0x180) || (flags & 0x2400)) return -1;
            std::string part;
            std::size_t offset{};
            const std::vector<uint8_t>* data{};
            if (!FFieldBytes(i, bytes, part, offset, data)) return -1;
            index = i;
        }
        return index;
    };
    const int kindField = (point || directional) ? field(151, 0) : -1;
    const int colourField = field(152, 3), powerField = field(153, 1);
    const int coneField = directional ? field(154, 1) : -1;
    const int rangeField = point && std::isfinite(light.sNear) && std::isfinite(light.sFar) ? field(155, 2) : -1;

    // Retain a drag across frames. No saved pointer is dereferenced after a
    // selection, undo, world reload, project change or gap in this inspector.
    struct Draft {
        const CEditor* owner{};
        const SW* world{};
        const LO* object{};
        uint64_t revision{};
        int frame{};
        float hsv[3]{}, power{}, cone{}, distance[2]{};
        char hex[9]{};
    };
    static thread_local Draft draft;
    const auto refreshHex = [] {
        const glm::vec3 rgb = RgbOfHsv({360 * draft.hsv[0], draft.hsv[1], draft.hsv[2]});
        const auto channel = [](float c) { return unsigned(std::lround(255 * std::clamp(c, 0.0f, 1.0f))); };
        std::snprintf(draft.hex, sizeof(draft.hex), "#%02X%02X%02X", channel(rgb.r), channel(rgb.g), channel(rgb.b));
    };
    const auto finite = [](float v) { return std::isfinite(v) ? v : 0.0f; };
    const int frame = ImGui::GetFrameCount();
    if (draft.owner != this || draft.world != m_psw.get() || draft.object != plo ||
        draft.revision != m_proj.revision() || draft.frame != frame - 1)
    {
        draft = {this, m_psw.get(), plo, m_proj.revision()};
        draft.hsv[0] = std::clamp(finite(light.hsv[0]) / 360.0f, 0.0f, 1.0f);
        for (int i = 1; i < 3; ++i) draft.hsv[i] = std::clamp(finite(light.hsv[i]) / 255.0f, 0.0f, 1.0f);
        draft.power = finite(light.strength);
        draft.cone = finite(light.angle);
        draft.distance[0] = finite(light.sNear);
        draft.distance[1] = finite(light.sFar);
        refreshHex();
    }
    draft.frame = frame;
    const auto reject = [&](const char* message) {
        draft.object = nullptr;
        Status(message);
    };
    const auto commit = [&](int index, const void* value, const char* property) {
        if (index < 0 || m_proj.editing()) return;
        const std::string label = std::string(T("Light")) + " " + std::to_string(plo->oid) + " / " + property;
        // FSetOption patches and relights once. The outer step also tells Undo
        // and Redo to restore the loaded options, beyond the transform alone.
        m_proj.begin(label, true);
        const bool ok = FSetOption(index, value, OptType(m_rec.afield[index].k).cb, label);
        m_proj.end();
        if (!ok) reject(T("Could not save this light."));
    };
    const auto finished = [](bool changed) {
        return ImGui::IsItemDeactivatedAfterEdit() || (changed && !ImGui::IsItemActive());
    };
    const auto testPoint = [&](const char* key, bool enabled, bool wheel = false) {
        if (!m_fScripted || !enabled || !ImGui::IsItemVisible()) return;
        const auto lo = ImGui::GetItemRectMin(), hi = ImGui::GetItemRectMax();
        // A wheel's centre is the saturation triangle. Aim at its hue ring.
        const float dx = wheel ? .46f * (hi.y - lo.y) - .5f * ImGui::GetStyle().ItemInnerSpacing.x : 0;
        m_detailTestPoints[key] = { .5f * (lo.x + hi.x) + dx, .5f * (lo.y + hi.y) };
    };

    ImGui::PushID("light-details");
    ImGui::PushID(plo);
    ImGui::SeparatorText(T("Light"));
    const float width = ImGui::GetContentRegionAvail().x, em = ImGui::GetFontSize();
    const float gap = ImGui::GetStyle().ItemSpacing.x, height = ImGui::GetFrameHeight();
    const float valueWidth = std::max(5.5f * em, ImGui::CalcTextSize("99999.99").x + 2 * ImGui::GetStyle().FramePadding.x);
    // Use one label column where it fits. On narrow or translated layouts
    // keep the slider and its exact value together below the label.
    float labelWidth = 0;
    const auto measure = [&](bool visible, const char* text) {
        if (visible) labelWidth = std::max(labelWidth, ImGui::CalcTextSize(text).x);
    };
    measure(showType, T("Light type"));
    measure(showPower, T("Power"));
    measure(showAngle, T("Cone (degrees)"));
    measure(showNear, T("Near range"));
    measure(showFar, T("Far range"));
    const bool inlineLabels = width >= labelWidth + 2 * gap + valueWidth + 4 * em;
    const auto label = [&](const char* text) {
        if (inlineLabels) ImGui::AlignTextToFramePadding();
        ImGui::TextWrapped("%s", text);
        if (inlineLabels) ImGui::SameLine(0, gap + labelWidth - ImGui::GetItemRectSize().x);
    };
    bool readOnly = false;
    ImGui::BeginDisabled(m_proj.editing());
    if (showType)
    {
        label(T("Light type"));
        if (kindField < 0)
        {
            ImGui::TextWrapped("%s  ·  %s", type, T("Read only"));
            readOnly = true;
        }
        else
        {
            const char* types[] = {T("Directional"), T("Point light")};
            int value = light.kind;
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (ImGui::Combo("##type", &value, types, 2) && value != light.kind)
                commit(kindField, &value, T("Light type"));
        }
    }
    if (showColour)
    {
        readOnly |= colourField < 0;
        ImGui::BeginDisabled(colourField < 0);
        const float hexWidth = ImGui::CalcTextSize("#FFFFFF").x + 2 * ImGui::GetStyle().FramePadding.x;
        const float right = std::max(7.5f * em, hexWidth + height + gap);
        const bool split = width >= right + gap + 7 * em;
        const float wheel = split ? std::min({width - right - gap, width * .55f, 12 * em})
                                  : std::min(width, 10 * em);
        ImGui::SetNextItemWidth(wheel);
        const bool picking = ImGui::ColorPicker3("##wheel", draft.hsv, ImGuiColorEditFlags_PickerHueWheel |
            ImGuiColorEditFlags_InputHSV | ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoSidePreview |
            ImGuiColorEditFlags_NoLabel | ImGuiColorEditFlags_NoOptions);
        bool apply = finished(picking);
        if (picking) refreshHex();
        testPoint("wheel", colourField >= 0, true);
        EdTip(T("Colour wheel"));
        if (split) ImGui::SameLine();
        ImGui::BeginGroup();
        ImGui::TextWrapped("%s", T("Light colour"));
        const auto rgb = RgbOfHsv({360 * draft.hsv[0], draft.hsv[1], draft.hsv[2]});
        const auto origin = ImGui::GetCursorScreenPos();
        ImGui::GetWindowDrawList()->AddRectFilled(origin, {origin.x + height, origin.y + height},
            ImGui::GetColorU32(ImVec4(rgb.r, rgb.g, rgb.b, 1)), ImGui::GetStyle().FrameRounding);
        ImGui::Dummy({height, height});
        if (ImGui::GetContentRegionAvail().x >= hexWidth + height + gap) ImGui::SameLine();
        ImGui::SetNextItemWidth(-FLT_MIN);
        const bool typing = ImGui::InputText("##hex", draft.hex, sizeof(draft.hex),
            ImGuiInputTextFlags_AutoSelectAll | ImGuiInputTextFlags_CharsUppercase);
        testPoint("hex", colourField >= 0);
        EdTip("#RRGGBB");
        const auto setRgb = [&](unsigned colour) {
            const glm::vec3 hsv = HsvOfRgb({float(colour >> 16) / 255, float((colour >> 8) & 255) / 255, float(colour & 255) / 255});
            draft.hsv[0] = hsv.x / 360;
            draft.hsv[1] = hsv.y;
            draft.hsv[2] = hsv.z;
            refreshHex();
            apply = true;
        };
        if (finished(typing))
        {
            const char* digits = draft.hex + (draft.hex[0] == '#');
            if (std::strlen(digits) == 6 && std::strspn(digits, "0123456789ABCDEFabcdef") == 6)
                setRgb(unsigned(std::strtoul(digits, nullptr, 16)));
            else refreshHex();
        }
        struct Preset { const char* name; unsigned rgb; };
        const Preset presets[] = {{T("Lantern"), 0xFFA260}, {T("Moonlight"), 0x83B5FF}, {T("Daylight"), 0xFFF4DC},
                                  {T("Neon"), 0xBF7FFF}, {T("Lagoon"), 0x50E3D0}, {T("White"), 0xFFFFFF}};
        const float paletteWidth = ImGui::GetContentRegionAvail().x;
        const int columns = paletteWidth >= 6 * height + 5 * gap ? 6 : 3;
        const float size = std::min(height, (paletteWidth - (columns - 1) * gap) / columns);
        const int swatch = std::strcmp(draft.hex, "#83B5FF") == 0 ? 0 : 1;
        for (int i = 0; i < IM_ARRAYSIZE(presets); ++i)
        {
            if (i % columns) ImGui::SameLine();
            const auto& preset = presets[i];
            if (ImGui::ColorButton(preset.name, st::vec(preset.rgb), ImGuiColorEditFlags_NoTooltip |
                ImGuiColorEditFlags_NoDragDrop, {size, size})) setRgb(preset.rgb);
            if (i == swatch) testPoint("swatch", colourField >= 0);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s  #%06X", preset.name, preset.rgb);
        }
        ImGui::EndGroup();
        if (apply)
        {
            const float hsv[] = {360 * draft.hsv[0], 255 * draft.hsv[1], 255 * draft.hsv[2]};
            commit(colourField, hsv, T("Light colour"));
        }
        ImGui::EndDisabled();
    }
    const auto row = [&](int fieldIndex, const char* title, float& value, float lo, float hi, bool logarithmic) {
        readOnly |= fieldIndex < 0;
        label(title);
        ImGui::PushID(title);
        ImGui::BeginDisabled(fieldIndex < 0);
        ImGui::SetNextItemWidth(-valueWidth - gap);
        const auto flags = ImGuiSliderFlags_NoInput | ImGuiSliderFlags_NoRoundToFormat |
            (logarithmic ? ImGuiSliderFlags_Logarithmic : 0);
        bool done = finished(ImGui::SliderFloat("##slider", &value, lo, hi, "", flags));
        if (fieldIndex == powerField) testPoint("power", powerField >= 0);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(-FLT_MIN);
        done |= finished(ImGui::InputFloat("##value", &value, 0, 0, "%.7g"));
        ImGui::EndDisabled();
        ImGui::PopID();
        if (done && (!std::isfinite(value) || value < lo || value > hi))
        {
            reject(T("Check the light values and the stored level fields."));
            return false;
        }
        return done;
    };
    if (showPower && row(powerField, T("Power"), draft.power, 0, 255, false))
        commit(powerField, &draft.power, T("Power"));
    if (showAngle && row(coneField, T("Cone (degrees)"), draft.cone, 30, 360, false))
        commit(coneField, &draft.cone, T("Cone (degrees)"));
    const float maxDistance = std::max(100000.0f, finite(light.sFar));
    bool distanceChanged = showNear && row(rangeField, T("Near range"), draft.distance[0], 0, maxDistance, true);
    distanceChanged |= showFar && row(rangeField, T("Far range"), draft.distance[1], 0, maxDistance, true);
    if (distanceChanged)
    {
        if (draft.distance[0] < 0 || draft.distance[1] <= draft.distance[0])
            reject(T("Far distance must be greater than the near distance."));
        else commit(rangeField, draft.distance, T("Falloff (near / far)"));
    }
    ImGui::EndDisabled();
    if (readOnly)
    {
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        ImGui::TextWrapped("%s", T("Properties without a stored field use the level defaults."));
        ImGui::PopStyleColor();
    }
    ImGui::PopID();
    ImGui::PopID();
}
} // namespace edimpl
#endif
