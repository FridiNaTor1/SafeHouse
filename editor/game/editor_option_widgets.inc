// SlyForge Details controls. Included in edimpl by editor_options.inc.
// The record determines the storage width. Only verified option IDs get special editors.
namespace optui
{
const char* Name(int id, const char* original)
{
    switch (id)
    {
    case 354: return "Recover after a fall or water hit";
    case 370: return "Guard scale";
    case 382: return "Always hostile";
    case 1168: return "Character";
    case 1362: return "Keep job after death";
    case 1399: return "Activate when available";
    case 1405: return "Complete on activation";
    default: return original;
    }
}

bool IsSwitch(int id)
{
    // Keep unfamiliar flag combinations numeric. None of these are bit masks.
    return id == EDEOPID(32) || id == EDEOPID(157) || id == EDEOPID(158)
        || id == 354 || id == 382 || id == 1362 || id == 1399 || id == 1405;
}

bool BeginTable(const char* id)
{
    if (!ImGui::BeginTable(id, 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoPadOuterX)) return false;
    ImGui::TableSetupColumn("##label", ImGuiTableColumnFlags_WidthStretch, .43f);
    ImGui::TableSetupColumn("##value", ImGuiTableColumnFlags_WidthStretch, .57f);
    return true;
}

void Row(const char* label, const EDITFIELD& field, const OPTTYPE& type)
{
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::AlignTextToFramePadding();
    ImGui::TextWrapped("%s", label);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
        ImGui::SetTooltip(T("option %d, kind %d (%s)"), field.eopid, field.k, T(type.name));
    ImGui::TableNextColumn();
}

bool Floats(float* values, int count, int kind, int id)
{
    // Two/four-float records can be ranges or coefficients, not necessarily
    // positions. Use axis names only on actual three-component records.
    const float gap = ImGui::GetStyle().ItemInnerSpacing.x;
    const float width = ImGui::GetContentRegionAvail().x;
    const int columns = width >= count * (ImGui::GetFontSize() * 6 + gap) ? count
                      : count == 4 && width >= 2 * (ImGui::GetFontSize() * 6 + gap) ? 2 : 1;
    bool commit = false;
    for (int i = 0; i < count; ++i)
    {
        ImGui::PushID(i);
        if (i % columns) ImGui::SameLine(0, gap);
        ImGui::SetNextItemWidth((width + gap) / columns - gap);
        const char* axis[] = {"X %.6g", "Y %.6g", "Z %.6g"};
        const char* numbered[] = {"1  %.6g", "2  %.6g", "3  %.6g", "4  %.6g"};
        const char* format = count == 1 ? "%.7g" : count == 3 ? axis[i] : numbered[i];
        const float step = kind == 4 || id == 370 ? .01f : std::clamp(std::fabs(values[i]) * .005f, .01f, 10.f);
        commit |= Gesture(values[i], [&](float& v) {
            return ImGui::DragFloat("##v", &v, step, 0, 0, format, ImGuiSliderFlags_NoRoundToFormat);
        });
        EdTip(T("Drag to adjust or Ctrl-click to type an exact value."));
        ImGui::PopID();
    }
    return commit;
}

int IntegerAt(const uint8_t* src, int size)
{
    if (size == 1) return *src;
    if (size == 2) { int16_t v; std::memcpy(&v, src, 2); return v; }
    int32_t v;
    std::memcpy(&v, src, 4);
    return v;
}

bool Integer(int& n, int bytes, bool exact)
{
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (exact)
    {
        int value = n;
        if (!ImGui::InputInt("##v", &value, 0, 0, ImGuiInputTextFlags_EnterReturnsTrue) || n == value) return false;
        n = value;
        return true;
    }
    const bool commit = Gesture(n, [&](int& v) {
        if (bytes == 1) return ImGui::SliderInt("##v", &v, 0, 255, "%d", ImGuiSliderFlags_AlwaysClamp);
        if (bytes == 2) return ImGui::DragInt("##v", &v, 1, INT16_MIN, INT16_MAX, "%d", ImGuiSliderFlags_AlwaysClamp);
        return ImGui::DragInt("##v", &v);
    });
    EdTip(T("Drag to adjust or Ctrl-click to type an exact value."));
    return commit;
}

template<typename NameOf>
bool Choice(int& value, int first, int last, NameOf nameOf)
{
    // Leave out-of-domain records editable as numbers rather than normalizing them.
    const char* preview = T(nameOf(value));
    ImGui::SetNextItemWidth(-FLT_MIN);
    bool changed = false;
    if (ImGui::BeginCombo("##choice", preview))
    {
        for (int i = first; i <= last; ++i)
        {
            const bool selected = i == value;
            if (ImGui::Selectable(T(nameOf(i)), selected) && !selected) { value = i; changed = true; }
            if (selected) ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }
    EdTip(preview);
    return changed;
}

bool NamedInt(int& n, int id, int bytes)
{
    if ((n == 0 || n == 1) && IsSwitch(id))
    {
        bool on = n != 0;
        if (!ImGui::Checkbox("##enabled", &on)) return false;
        n = on ? 1 : 0;
        return true;
    }
    if (id == EDEOPID(14) && n >= 0 && n <= 3)
    {
        static constexpr const char* kinds[] = {"Near camera", "Always", "Never", "Near player"};
        return Choice(n, 0, 3, [](int i) { return kinds[i]; });
    }
    if (id == 1168 && SzCharacterOfClass(n)) return Choice(n, 0x34, 0x39, SzCharacterOfClass);
    return Integer(n, bytes, false);
}

bool Colour(int& packed)
{
    // BRX kind 13 stores R,G,B,A in increasing byte order. Retain the original
    // hexadecimal field, including its alpha byte, alongside the colour picker.
    const auto decode = [](uint32_t c) {
        return ImVec4((c & 255) / 255.f, ((c >> 8) & 255) / 255.f, ((c >> 16) & 255) / 255.f, (c >> 24) / 255.f);
    };
    ImGuiStorage* state = ImGui::GetStateStorage();
    const ImGuiID draft = ImGui::GetID("colour-draft");
    if (ImGui::ColorButton("##swatch", decode(uint32_t(packed)), ImGuiColorEditFlags_AlphaPreviewHalf | ImGuiColorEditFlags_NoDragDrop))
    {
        state->SetInt(draft, packed);
        ImGui::OpenPopup("colour");
    }
    if (ImGui::GetContentRegionAvail().x >= ImGui::CalcTextSize("FFFFFFFF").x + 2 * ImGui::GetFrameHeight()) ImGui::SameLine();
    ImGui::SetNextItemWidth(-FLT_MIN);
    int value = packed;
    const bool typed = ImGui::InputScalar("##hex", ImGuiDataType_U32, &value, nullptr, nullptr, "%08X", ImGuiInputTextFlags_CharsHexadecimal | ImGuiInputTextFlags_EnterReturnsTrue);
    if (!typed) value = packed;
    if (ImGui::BeginPopup("colour"))
    {
        ImVec4 c = decode(uint32_t(state->GetInt(draft)));
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 16);
        if (ImGui::ColorPicker4("##rgba", &c.x, ImGuiColorEditFlags_AlphaBar | ImGuiColorEditFlags_NoSidePreview | ImGuiColorEditFlags_DisplayRGB))
        {
            auto byte = [](float x) { return uint32_t(std::clamp(x, 0.f, 1.f) * 255.f + .5f); };
            state->SetInt(draft, int(byte(c.x) | (byte(c.y) << 8) | (byte(c.z) << 16) | (byte(c.w) << 24)));
        }
        if (ImGui::Button(T("Apply"))) { value = state->GetInt(draft); ImGui::CloseCurrentPopup(); }
        ImGui::SameLine();
        if (ImGui::Button(T("Cancel"))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    if (packed == value) return false;
    packed = value;
    return true;
}
}  // namespace optui
