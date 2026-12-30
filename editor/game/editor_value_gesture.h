#pragma once
#include <cstring>
#include <type_traits>

namespace edimpl::optui
{
// Hold a draft only across consecutive frames of the same active widget. No live
// transaction is left open if the selection, filter, level or project changes.
template<typename V, typename Draw>
bool Gesture(V& stored, Draw draw)
{
    ImGuiStorage* state = ImGui::GetStateStorage();
    const ImGuiID frame = ImGui::GetID("draft-frame");
    const ImGuiID value = ImGui::GetID("draft-value");
    const ImGuiID cancel = ImGui::GetID("draft-cancel");
    const ImGuiID source = ImGui::GetID("draft-source");
    int bits = 0;
    static_assert(sizeof(V) == sizeof(bits));
    std::memcpy(&bits, &stored, sizeof(bits));
    const int now = ImGui::GetFrameCount();
    const bool pending = state->GetInt(frame, -2) == now - 1;
    const bool cancelled = (pending && (state->GetBool(cancel) || state->GetInt(source) != bits))
        || ImGui::IsKeyPressed(ImGuiKey_Escape, false);
    V draft = stored;
    if (pending && !cancelled)
    {
        if constexpr (std::is_floating_point_v<V>) draft = state->GetFloat(value);
        else draft = state->GetInt(value);
    }
    const bool changed = draw(draft);
    if (ImGui::IsItemActive())
    {
        state->SetInt(frame, now);
        state->SetBool(cancel, cancelled);
        state->SetInt(source, bits);
        if constexpr (std::is_floating_point_v<V>) state->SetFloat(value, draft);
        else state->SetInt(value, draft);
        return false;
    }
    if (cancelled || !(changed || (pending && ImGui::IsItemDeactivatedAfterEdit())) || draft == stored) return false;
    stored = draft;
    return true;
}
} // namespace edimpl::optui
