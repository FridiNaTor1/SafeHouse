#pragma once

#include "../backend.h"
#include "../native_dialog.h"
#include "../save_import.h"
#include "../../platform/settings_ini.h"
#include "widgets.h"
#include <imgui/ImGuiFileDialog.h>
#include <chrono>
#include <future>

namespace cane::ui {

// Both a drop and a file selection lead to the same read-only preview.
// The confirmation writes the selected bytes, never a second read of the source.
class SaveImportDialog {
public:
    static bool supports(GameId id) {
        return id == GameId::Sly1 || id == GameId::Sly2 || id == GameId::Sly3;
    }
    static bool acceptsDrop(const std::string& file) {
        const auto p = cane::path(file);
        const auto ext = ini::lower(utf8(p.extension()));
        for (const char* suffix : {".zip", ".card", ".ps2", ".mcd", ".psu", ".bin", ".psv", ".vm2", ".mc2", ".sav"})
            if (ext == suffix) return true;
        const auto name = ini::lower(utf8(p.filename()));
        if (ext == ".p2s" || name.ends_with(".p2s.backup") || save_import::ps2::saveName(name)) return true;
        std::error_code ec;
        if (!fs::is_directory(fs::symlink_status(p, ec))) return false;
        // A PCSX2 game folder may have only the second or third slot.
        // Match the reader's bounded directory scan, without opening files.
        unsigned remaining = 4096;
        for (fs::directory_iterator it(p, ec), end; !ec && it != end && remaining; it.increment(ec), --remaining) {
            const auto leaf = ini::lower(utf8(it->path().filename()));
            if ((leaf == "_pcsx2_superblock" || save_import::ps2::saveName(leaf)) &&
                fs::is_regular_file(it->symlink_status(ec))) return true;
        }
        return false;
    }

    bool scanning() const { return state == State::Requested || pending.valid(); }
    bool active() const { return state != State::Idle; }
    void request(GameId id, const std::string& file = {}) {
        if (active() || !supports(id)) return;
        gameId = id;
        selected = 0;
        slot = 0;
        source = file;
        error.clear();
        items.clear();
        state = State::Requested;
    }

    void draw(LauncherBackend& backend, bool busy) {
        if (!active()) return;
        const auto screen = ImGui::GetIO().DisplaySize;
        const float maxW = std::max(1.0f, screen.x - px(32)), maxH = std::max(1.0f, screen.y - px(32));
        try {
            if (state == State::Requested) {
                if (!source.empty() || !available(backend, busy)) state = State::Open;
                else if (picker.start(filedialog::Kind::OpenFile, pickerTitle(), filedialog::startFolder({})))
                    state = State::Native;
                else fallback();
            }
            if (state == State::Native) {
                auto result = picker.poll();
                if (!result) return;
                if (result->status == filedialog::Status::Unavailable || result->status == filedialog::Status::Failed)
                    fallback();
                else {
                    if (result->status != filedialog::Status::Chosen) { state = State::Idle; return; }
                    source = result->path;
                    state = State::Open;
                }
            }
            if (state == State::Fallback) {
                auto* dialog = ImGuiFileDialog::Instance();
                if (!dialog->Display("save-input", ImGuiWindowFlags_NoCollapse,
                                     {std::min(px(650), maxW), std::min(px(400), maxH)}, {maxW, maxH})) return;
                source = dialog->IsOk() ? dialog->GetFilePathName() : std::string{};
                dialog->Close();
                if (source.empty()) { state = State::Idle; return; }
                state = State::Open;
            }
            if (state == State::Open && error.empty() && available(backend, busy)) {
                data = backend.dataDir(gameId);
                const auto target = backend.installation(gameId, backend.selectedRegion(gameId));
                region = target ? tr(target->name()) : std::string{};
                user = backend.userDir(gameId);
                pending = std::async(std::launch::async, [file = cane::path(source), id = gameId, root = data] {
                    return save_import::scan(file, id, root);
                });
            }
            if (pending.valid() && pending.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
                items = pending.get();
                if (items.empty()) error = tr("No compatible save with progress was found for this game.");
            }
        } catch (const std::exception& e) {
            error = e.what();
            if (state != State::Review) state = State::Open;
        }
        if (state == State::Open) {
            ImGui::OpenPopup("Save##import");
            state = State::Review;
        }
        // Keep the larger review centred when a short scanning prompt ends.
        ImGui::SetNextWindowPos({screen.x * .5f, screen.y * .5f}, ImGuiCond_Always, {.5f, .5f});
        ImGui::SetNextWindowSize({std::min(px(520), maxW), 0});
        ImGui::SetNextWindowSizeConstraints({0, 0}, {maxW, maxH});
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {px(24), px(22)});
        if (ImGui::BeginPopupModal("Save##import", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                                                          ImGuiWindowFlags_NoMove | ImGuiWindowFlags_AlwaysAutoResize)) {
            textWrapped((std::string(tr("Import save")) + " / " + game(gameId).shortName).c_str(), fonts().heading, color::text);
            if (pending.valid()) textWrapped(tr("Checking your files…"), fonts().body);
            else if (!error.empty() || slot > 0) {
                if (!error.empty()) textWrapped(error.c_str(), fonts().body, color::warning);
                else textWrapped(trf("Save imported into slot %d.", slot).c_str(), fonts().body, color::success);
                gap(8);
                if (button(tr("Close"), Tone::Secondary) || back()) close();
            } else if (!items.empty()) {
                preview(backend, busy);
            }
            ImGui::EndPopup();
        }
        ImGui::PopStyleVar();
    }

private:
    enum class State { Idle, Requested, Native, Fallback, Open, Review };
    State state = State::Idle;
    GameId gameId = GameId::Sly2;
    filedialog::Async picker;
    std::string source, error, region;
    fs::path data, user;
    using Items = std::vector<save_import::Candidate>;
    std::future<Items> pending;
    Items items;
    size_t selected = 0;
    int slot = 0;

    static const char* pickerTitle() { return tr("Choose a PS2 save, memory card, PSU or ZIP file"); }
    void fallback() {
        ImGuiFileDialog::Instance()->OpenDialog("save-input", pickerTitle(), ".*", utf8(filedialog::startFolder({})),
                                                "", 1, nullptr, ImGuiFileDialogFlags_Modal);
        state = State::Fallback;
    }
    static bool back() {
        return ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false);
    }
    void close() {
        ImGui::CloseCurrentPopup();
        items.clear();
        state = State::Idle;
    }
    bool available(LauncherBackend& backend, bool busy) {
        if (busy) error = tr("Wait for the current task to finish first.");
        else if (backend.saveRootMissing() || (backend.customSaveRoot() && !fs::is_directory(backend.chosenSaveRoot())))
            error = tr("Reconnect your save folder before importing.");
        return error.empty();
    }
    void preview(LauncherBackend& backend, bool busy) {
        textWrapped(tr("Import into a free slot? Your existing saves will be kept."), fonts().body);
        if (items.size() > 1) {
            if (iconButton("##previous-save", Icon::ChevronLeft)) selected = selected ? selected - 1 : items.size() - 1;
            ImGui::SameLine();
            ImGui::AlignTextToFramePadding();
            text((std::to_string(selected + 1) + " / " + std::to_string(items.size())).c_str(), fonts().body);
            ImGui::SameLine();
            if (iconButton("##next-save", Icon::ChevronRight)) selected = (selected + 1) % items.size();
        }
        const auto& item = items[selected];
        const auto time = trf("%d h %02d min", item.minutes / 60, item.minutes % 60);
        textWrapped((item.episode > 0 ? trf("Episode %d / %s", item.episode, time.c_str()) : time).c_str(), fonts().tab, color::text);
        textWrapped((item.source + "     " + tr("Region") + "  " + region).c_str(), fonts().body, color::text2);
        textWrapped(tr("Compatible regions share the same saves."), fonts().caption, color::text2);
        gap(8);
        const float width = ImGui::GetContentRegionAvail().x;
        const float half = std::floor((width - px(12)) * 0.5f);
        const bool stacked = half < px(18) + std::max(measure(fonts().caption, tr("Cancel")).x,
                                                      measure(fonts().caption, tr("Import save")).x);
        const float w = stacked ? width : half;
        if (button(tr("Cancel"), Tone::Secondary, {w, 0}) || back()) { close(); return; }
        if (!stacked) ImGui::SameLine(0, px(12));
        if (button(tr("Import save"), Tone::Primary, {w, 0})) {
            try {
                if (!available(backend, busy)) return;
                if (data != backend.dataDir(gameId) || user != backend.userDir(gameId)) {
                    error = tr("The game or save folder changed. Choose the file again.");
                    return;
                }
                slot = save_import::install(item, gameId, data, user);
            } catch (const std::exception& e) { error = e.what(); }
        }
    }
};
} // namespace cane::ui
