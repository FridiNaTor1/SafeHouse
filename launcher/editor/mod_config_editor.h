#pragma once
// The editor holds one draft. Opening a package reads its current settings and
// saving asks the shared loader to validate that same package and profile again.
#include "../../platform/mod_config.h"
#include "../ui/widgets.h"
#include <array>
#include <cerrno>
#include <cstdlib>

namespace cane::ui {

class ModConfigEditor {
    using Field = mods::config::Field;
    using Kind = mods::config::Kind;
    using Path = std::filesystem::path;
    struct NumberInput {
        std::array<char, 48> text{};
        bool valid = true;
    };

public:
    void open(const Path& mods, const Path& package, const std::string& id, const std::string& name) {
        m_mods = mods;
        m_package = package;
        m_id = id;
        m_name = name;
        m_loaded = cane::mods::config::load(m_mods, m_package, m_id, m_config, m_error);
        m_inputs.resize(m_config.fields.size());
        for (size_t i = 0; i < m_inputs.size(); ++i) updateInput(m_inputs[i], m_config.fields[i].value);
        m_pending = m_scrollToTop = true;
    }

    // Draw outside the packages table, so scrolling a row away never hides its dialog.
    void draw(std::string& status) {
        const char* title = tr("Edit config");
        if (m_pending) {
            ImGui::OpenPopup(title);
            m_pending = false;
        }
        if (!ImGui::IsPopupOpen(title)) return;
        const auto* screen = ImGui::GetMainViewport();
        // The page ends above the launcher's persistent controller prompts.
        const float pageHeight = ImGui::GetWindowHeight();
        const ImVec2 center{screen->GetWorkCenter().x, ImGui::GetWindowPos().y + pageHeight * 0.5f};
        const float height = px(220 + 96 * static_cast<float>(std::min<size_t>(4, m_config.fields.size())));
        ImGui::SetNextWindowPos(center, ImGuiCond_Always, {0.5f, 0.5f});
        ImGui::SetNextWindowSize({std::min(px(640), screen->WorkSize.x - px(32)),
                                  std::min(height, pageHeight - px(32))});
        bool open = true;
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, px(12));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, px(1));
        const bool visible = ImGui::BeginPopupModal(title, &open, ImGuiWindowFlags_NoSavedSettings |
                                                   ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove);
        ImGui::PopStyleVar(2);
        if (!visible) return;
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {px(8), px(8)});
        const float width = ImGui::GetContentRegionAvail().x;
        const float cancelWidth = measure(fonts().body, tr("Cancel")).x + 2 * px(20);
        const float saveWidth = measure(fonts().tab, tr("Save")).x + 2 * px(20);
        const float resetWidth = measure(fonts().body, tr("Restore defaults")).x + 2 * px(12) + px(18) + px(10);
        const bool stacked = m_loaded && width < resetWidth + cancelWidth + saveWidth + 2 * px(8);
        const float footer = (controlHeight() + px(8)) * (stacked ? 2 : 1);
        beginCard("config-fields", {0, -footer}, 14, true);
        if (m_scrollToTop) {
            ImGui::SetScrollY(0);
            m_scrollToTop = false;
        }
        textWrapped(m_name.c_str(), fonts().heading, color::text);
        if (!m_error.empty()) {
            textWrapped(m_loaded ? tr("Could not save settings") : tr("Could not load settings"), fonts().body, color::warning);
            if (m_error == "Setting outside allowed range.")
                caption(tr("A saved value is outside the allowed range."), color::text2);
            else if (m_error == "This mod has no editable settings.")
                caption(tr("This mod has no editable settings."), color::text2);
            else caption(m_error.c_str(), color::text2);
        } else caption(tr("Changes apply the next time you start the game."), color::text2);
        bool valid = true;
        for (size_t i = 0; i < m_config.fields.size(); ++i) {
            ImGui::PushID(static_cast<int>(i));
            ImGui::Separator();
            drawField(m_config.fields[i], m_inputs[i]);
            valid &= m_inputs[i].valid;
            ImGui::PopID();
        }
        endCard();

        const bool back = ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false);
        if (!m_loaded) {
            if (button(tr("Close"), Tone::Secondary) || back) ImGui::CloseCurrentPopup();
        } else {
            if (button(tr("Restore defaults"), Tone::Quiet, {0, 0}, Icon::Refresh)) {
                for (size_t i = 0; i < m_config.fields.size(); ++i) {
                    auto& f = m_config.fields[i];
                    f.value = f.defaultValue;
                    updateInput(m_inputs[i], f.value);
                }
                m_error.clear();
            }
            const float x = ImGui::GetCursorPosX() + width - cancelWidth - saveWidth - px(8);
            if (stacked) ImGui::SetCursorPosX(x);
            else ImGui::SameLine(x);
            if (button(tr("Cancel"), Tone::Secondary) || back) ImGui::CloseCurrentPopup();
            ImGui::SameLine(0, px(8));
            ImGui::BeginDisabled(!valid);
            if (button(tr("Save"), Tone::Primary)) {
                if (mods::config::save(m_mods, m_package, m_id, m_config, m_error)) {
                    status = std::string(tr("Saved")) + " · " + m_name;
                    ImGui::CloseCurrentPopup();
                } else m_scrollToTop = true;
            }
            ImGui::EndDisabled();
        }
        ImGui::PopStyleVar();
        ImGui::EndPopup();
    }

private:
    static void updateInput(NumberInput& input, double value) {
        std::snprintf(input.text.data(), input.text.size(), "%.15g", value);
        input.valid = true;
    }
    static void drawField(Field& f, NumberInput& input) {
        const char* label = f.custom ? f.label.c_str() : tr(f.label.c_str());
        const float width = ImGui::GetContentRegionAvail().x;
        if (f.kind == Kind::Boolean) {
            bool on = f.value != 0;
            const auto hint = std::string(tr("Default")) + " " + (f.defaultValue ? tr("On") : tr("Off"));
            const float space = width - px(104);
            // toggleRow wraps long labels only when there is no subtitle.
            const bool wrap = measure(fonts().body, label).x > space || f.label.find('\n') != f.label.npos;
            const auto* font = fonts().caption;
            const float lines = font->CalcTextSizeA(font->FontSize, FLT_MAX, space, label).y;
            if (toggleRow(label, &on, wrap ? nullptr : hint.c_str(), std::max(px(52), lines + px(16))))
                f.value = on ? 1 : 0;
            if (wrap) caption(hint.c_str(), color::text2);
        } else {
            textWrapped(label, fonts().tab, color::text);
            drawNumber(f, input, width);
            char limits[112];
            std::snprintf(limits, sizeof(limits), "%.15g – %.15g   ·   %s %.15g", f.min, f.max, tr("Default"), f.defaultValue);
            caption(limits, color::text2);
            if (!input.valid)
                caption(f.kind == Kind::Integer ? tr("Enter a whole number in this range.") : tr("Enter a number in this range."),
                        color::warning);
        }
        if (!f.description.empty()) caption(f.description.c_str(), color::text2);
    }
    static void drawNumber(Field& f, NumberInput& input, float width) {
        const float side = ImGui::GetFrameHeight();
        const float entry = px(146);
        auto set = [&](double value) {
            if (f.kind == Kind::Integer) value = std::round(value);
            f.value = std::clamp(value, f.min, f.max);
            updateInput(input, f.value);
        };
        double position = f.value;
        ImGui::SetNextItemWidth(width - entry - 2 * side - 3 * px(8));
        if (ImGui::SliderScalar("##slider", ImGuiDataType_Double, &position, &f.min, &f.max, "",
                                ImGuiSliderFlags_NoInput | ImGuiSliderFlags_NoRoundToFormat)) {
            // Step is a convenience for dragging. Typed values and the author's defaults can be off-grid.
            set(position >= f.max ? f.max : f.min + std::round((position - f.min) / f.step) * f.step);
        }
        if (ImGui::IsItemVisible()) recordLayout(f.key.c_str(), {ImGui::GetItemRectMin(), ImGui::GetItemRectMax()});
        ImGui::SameLine();
        ImGui::PushButtonRepeat(true);
        ImGui::BeginDisabled(input.valid && f.value <= f.min);
        if (ImGui::Button("-", {side, side})) set(f.value - f.step);
        ImGui::EndDisabled();
        ImGui::PopButtonRepeat();
        ImGui::SameLine();
        ImGui::SetNextItemWidth(entry);
        // Keep incomplete text in the draft. Never turn a malformed number into 0 or save its numeric prefix.
        if (ImGui::InputText("##number", input.text.data(), input.text.size(),
                             ImGuiInputTextFlags_CharsScientific | ImGuiInputTextFlags_AutoSelectAll)) {
            char* end = nullptr;
            errno = 0;
            const double n = std::strtod(input.text.data(), &end);
            input.valid = end != input.text.data() && *end == 0 && errno != ERANGE && mods::config::validValue(f, n);
            if (input.valid) f.value = n;
        }
        ImGui::SameLine();
        ImGui::PushButtonRepeat(true);
        ImGui::BeginDisabled(input.valid && f.value >= f.max);
        if (ImGui::Button("+", {side, side})) set(f.value + f.step);
        ImGui::EndDisabled();
        ImGui::PopButtonRepeat();
    }

    Path m_mods, m_package;
    std::string m_id, m_name, m_error;
    mods::config::Config m_config;
    std::vector<NumberInput> m_inputs;
    bool m_pending = false, m_loaded = false, m_scrollToTop = false;
};

} // namespace cane::ui
