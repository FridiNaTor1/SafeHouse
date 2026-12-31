#pragma once

// The Sly 3 package page on launchers without the desktop editor. Use the same
// profile, package validation and regional enablement as the desktop launcher.
#include "../backend.h"
#include "../native_dialog.h"
#include "job.h"
#include "shell.h"
#include "sly3_mod_library.h"
#ifdef CANE_MOBILE_GUEST
#include "../editor/mod_review.h"
#endif
#include <imgui/ImGuiFileDialog.h>
#include <memory>
#include <optional>
#if defined(CANE_ANDROID)
#include "android/android_app.h"
#include <chrono>
#include <thread>
#endif

namespace cane::ui {
class Sly3ModPage {
    LauncherBackend& backend;
    Job& job;
    Shell& shell;
    std::optional<sly3mods::Library> library;
    std::vector<sly3mods::Item> items;
#ifdef CANE_MOBILE_GUEST
    ModReviewDialog reviewDialog;
    // The job owns the slot until its busy flag clears, even if the page closes.
    std::shared_ptr<sly3mods::Review> pending = std::make_shared<sly3mods::Review>();
#endif
    std::string region, error, removeId, removeName;
    std::optional<std::string> removeDigest;
    std::shared_ptr<bool> cleanupPending = std::make_shared<bool>(false);
    bool refresh = true, focusAfterEdit = false, fixture = false;
#if !defined(CANE_ANDROID)
    bool picker = false;
#endif

    // A queued page-focus request must never move focus behind a permission dialog.
    // ImGui closes the open popups when their parent is focused.
    void takePageFocus() {
        if (GImGui->OpenPopupStack.empty()) takeFocus(!input::tracker().lastWasMouse());
    }

    void reload() {
        refresh = false;
        if (fixture) return;
        try {
            std::string warning;
            if (!library) {
                const auto key = backend.selectedRegion(GameId::Sly3);
                const auto installation = backend.installation(GameId::Sly3, key);
                if (!installation || !installation->current) return;
                region = regionName(key);
                library.emplace(backend.userDir(GameId::Sly3) / "Mods", region, sly3mods::filesFormat(installation->dir));
                library->seed(warning);
            }
            items = library->list(error);
            if (error.empty()) error = std::move(warning);
        } catch (const std::exception& e) { error = e.what(); }
    }

    // Large imports and removals share the launcher's job queue. A game or
    // save-folder move cannot start while a package is being installed.
    void edit(auto operation) {
        if (!library || job.busy) return;
        refresh = focusAfterEdit = true;
        job.start(tr("Manage mods"), [lib = *library, operation = std::move(operation)](const auto& log) mutable {
            std::string why;
            if (!operation(lib, why, log)) throw std::runtime_error(why);
        });
    }

    void choose() {
#if defined(CANE_ANDROID)
#ifdef CANE_MOBILE_GUEST
        edit([cancel = &job.cancel, slot = pending](auto& lib, std::string& why, const auto& log) {
#else
        edit([cancel = &job.cancel](auto& lib, std::string& why, const auto& log) {
#endif
            android::requestSly3Archive();
            int progress = -1;
            for (;;) {
                auto selected = android::sly3Archive();
                if (!selected.pending) {
                    if (!selected.error.empty()) { why = selected.error; return false; }
                    if (selected.path.empty()) return true; // cancelled in the system picker
                    struct CacheFile {
                        fs::path file;
                        ~CacheFile() { std::error_code ec; fs::remove(file, ec); }
                    } temporary{path(selected.path)};
#ifdef CANE_MOBILE_GUEST
                    if (*cancel) return true;
                    const bool ok = lib.prepareImport(temporary.file, *slot, why);
                    if (*cancel) slot->reset();
                    return ok;
#else
                    return *cancel || lib.importFile(temporary.file, why);
#endif
                }
                if (*cancel) {
                    android::cancelSly3Archive();
                    return true;
                }
                const int pct = static_cast<int>(selected.progress * 100);
                if (pct != progress) {
                    progress = pct;
                    log(json{{"completed", pct}, {"total", 100}}.dump());
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(125));
            }
        });
#else
        picker = true;
        ImGuiFileDialog::Instance()->OpenDialog("sly3-archive", tr("Manage mods"), ".sly3mod,.zip,.SLY3MOD,.ZIP",
            utf8(filedialog::defaultFolder()), "", 1, nullptr, ImGuiFileDialogFlags_Modal);
#endif
    }

    void dialogs(bool busy) {
#if !defined(CANE_ANDROID)
        if (picker) {
            const auto view = ImGui::GetIO().DisplaySize;
            const ImVec2 limit{std::max(1.f, view.x - px(24)), std::max(1.f, view.y - px(24))};
            auto* dialog = ImGuiFileDialog::Instance();
            if (dialog->Display("sly3-archive", ImGuiWindowFlags_NoCollapse,
                    {std::min(limit.x, px(630)), std::min(limit.y, px(390))}, limit)) {
                if (dialog->IsOk() && !busy) {
#ifdef CANE_MOBILE_GUEST
                    edit([file = path(dialog->GetFilePathName()), slot = pending](auto& lib, auto& why, const auto&) {
                        return lib.prepareImport(file, *slot, why);
                    });
#else
                    edit([file = path(dialog->GetFilePathName())](auto& lib, auto& why, const auto&) {
                        return lib.importFile(file, why);
                    });
#endif
                }
                dialog->Close();
                picker = false;
            }
        }
#endif
#ifdef CANE_MOBILE_GUEST
        if (!busy && !job.busy && *pending) reviewDialog.open(std::move(*pending));
        if (auto review = reviewDialog.draw()) {
            edit([review](auto& lib, auto& why, const auto&) { return lib.approve(review, why); });
        }
#endif
        if (removeId.empty()) return;
        const auto view = ImGui::GetWindowSize();
        ImGui::SetNextWindowSize({std::min(px(480), view.x - px(16)), 0});
        ImGui::SetNextWindowSizeConstraints({0, 0}, {view.x, view.y});
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {px(22), px(20)});
        if (ImGui::BeginPopupModal("##sly3-remove", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove)) {
            textWrapped(trf("Uninstall %s?", removeName.c_str()).c_str(), fonts().heading, color::text);
            textWrapped(removeId.c_str(), fonts().caption, color::muted);
            gap(4);
            const float w = std::floor((ImGui::GetContentRegionAvail().x - px(12)) * 0.5f);
            const bool cancel = button(tr("Cancel"), Tone::Secondary, {w, largeHeight()}) ||
                                ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false);
            if (ImGui::IsWindowAppearing()) setFocus(GImGui->LastItemData.ID, ImGui::GetCurrentWindow(), !input::tracker().lastWasMouse());
            ImGui::SameLine(0, px(12));
            ImGui::BeginDisabled(busy);
            const bool remove = button(tr("Uninstall"), Tone::Danger, {w, largeHeight()}, Icon::Trash);
            ImGui::EndDisabled();
            if (remove && !cancel) {
                edit([id = removeId, digest = removeDigest, cleanup = cleanupPending](auto& lib, auto& why, const auto&) {
                    return lib.uninstall(id, why, digest, cleanup.get());
                });
            }
            if (remove || cancel) { removeId.clear(); ImGui::CloseCurrentPopup(); }
            ImGui::EndPopup();
        }
        ImGui::PopStyleVar();
    }

    void row(const sly3mods::Item& item) {
        ImGui::PushID(item.id.c_str());
        beginCard("package", {}, 14);
        const bool blocked = item.digest && item.enabled && !item.compatible;
        const float disableWidth = blocked ? measure(fonts().body, tr("Disable this mod in all regions")).x : 0.f;
        const char* action = item.enabled ? tr("Turn off") : tr("Turn on");
#ifdef CANE_MOBILE_GUEST
        if (item.guest && !item.enabled && item.compatible) action = tr("Review mod");
#endif
        const float actions = px(72) + std::max({measure(fonts().body, tr("Uninstall")).x, disableWidth,
                                                  measure(fonts().tab, action).x});
        const float width = ImGui::GetContentRegionAvail().x;
        const bool wide = width >= actions + px(238);
        const bool columns = wide && ImGui::BeginTable("info", 2, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoPadOuterX);
        if (columns) {
            ImGui::TableSetupColumn("##details", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("##actions", ImGuiTableColumnFlags_WidthFixed, actions);
            ImGui::TableNextColumn();
        }
        const auto& name = item.name.empty() ? item.id : item.name;
        textWrapped(name.c_str(), fonts().heading, color::text);
        std::string by = item.author;
        if (!item.version.empty()) by += (by.empty() ? "" : " · ") + std::string(tr("Version")) + " " + item.version;
        by += (by.empty() ? "" : " · ") + std::string(item.enabled && item.compatible ? tr("On") : tr("Off"));
        textWrapped(by.c_str(), fonts().caption, color::muted);
        if (!item.description.empty()) textWrapped(item.description.c_str(), fonts().body);
        if (!item.requirement.empty())
            textWrapped(trf("Enable or update %s first.", item.requirement.c_str()).c_str(), fonts().caption, color::warning);
        else if (!item.warning.empty()) textWrapped(tr(item.warning).c_str(), fonts().caption, color::warning);
        else if (item.enabled && (item.id == sly3mods::kJetpack || item.id == sly3mods::kPreviousJetpack))
            textWrapped(tr("As Sly, press Select and assign the Jetpack to a gadget button. Jump and hold that button."),
                        fonts().caption, color::text2);
        if (columns) ImGui::TableNextColumn();
        const float w = ImGui::GetContentRegionAvail().x;
        const bool pair = !columns && w >= 2 * actions + px(8);
        const ImVec2 size{pair ? std::floor((w - px(8)) / 2) : w, largeHeight()};
        const bool narrow = blocked && size.x < disableWidth + px(72);
        if (narrow) textWrapped(tr("Disable this mod in all regions"), fonts().caption, color::text2);
        // Use the visible text for measurements and one stable ID across state transitions.
        const std::string label = std::string(blocked && !narrow ? tr("Disable this mod in all regions") : action) + "###state";
        const bool active = item.enabled && item.compatible;
        ImGui::BeginDisabled(!item.enabled && !item.compatible);
        const bool change = button(label.c_str(), active ? Tone::Primary : Tone::Secondary, size, active ? Icon::Check : Icon::Power);
        takePageFocus();
        ImGui::EndDisabled();
        if (change) {
#ifdef CANE_MOBILE_GUEST
            if (item.guest && !item.enabled)
                edit([slot = pending, id = item.id](auto& lib, auto& why, const auto&) {
                    return lib.prepareEnable(id, *slot, why);
                });
            else
#endif
            if (library->setEnabled(item.id, !item.enabled, error)) refresh = true;
        }
        if (pair) ImGui::SameLine(0, px(8));
        if (button(tr("Uninstall"), Tone::Quiet, size, Icon::Trash)) {
            removeId = item.id;
            removeName = name;
            removeDigest = item.digest;
        }
        if (columns) ImGui::EndTable();
        endCard();
        ImGui::PopID();
    }

public:
    Sly3ModPage(LauncherBackend& b, Job& j, Shell& s, bool simulated) : backend(b), job(j), shell(s), fixture(simulated) {}
#ifdef CANE_BUNDLED_JETPACK
    // Seeding never writes an approval. A revoked or removed sample stays off.
    void seedInstalledJetpack() {
        if (fixture) return;
        try {
            const auto key = backend.selectedRegion(GameId::Sly3);
            const auto install = backend.installation(GameId::Sly3, key);
            if (!install || !install->current) return;
            const auto root = backend.userDir(GameId::Sly3) / "Mods";
            if (fs::exists(root / ".samples" / sly3mods::kJetpack)
#ifdef CANE_BUNDLED_SHADER_ENGINE
                && sly3mods::shaderSamplesOffered(root / ".samples")
#endif
            ) return;
            sly3mods::Library lib(root, regionName(key), sly3mods::filesFormat(install->dir));
            std::string warning;
            if (!lib.seed(warning)) shell.toast(warning, false);
        } catch (const std::exception& e) { shell.toast(e.what(), false); }
    }
#endif
    void open() {
        library.reset();
#ifdef CANE_MOBILE_GUEST
        reviewDialog = {};
        pending = std::make_shared<sly3mods::Review>();
#endif
        items.clear();
        region.clear();
        error.clear();
        removeId.clear();
        removeDigest.reset();
        cleanupPending = std::make_shared<bool>(false);
        focusAfterEdit = false;
        refresh = true;
    }
    void draw(bool busy) {
        if (titleBar(tr("Manage mods"), true)) { shell.open(View::Game); return; }
        if (refresh && !busy) {
            reload();
            if (*cleanupPending) {
                shell.toast(tr("Mod removed. Some files are still in use."), false);
                *cleanupPending = false;
            }
            if (focusAfterEdit) {
                focusAfterEdit = false;
                // A short job can finish between two frames. Keep its failure on the page
                // even if the global progress indicator never observed the busy state.
                {
                    std::lock_guard lock(job.mutex);
                    if (job.message != "Completed" && job.message != "Cancelled") error = job.message;
                }
#ifdef CANE_MOBILE_GUEST
                // Preparation can have finished either before or after last frame's dialogs().
                // Preserve the originating row while the user is reviewing the package.
                if (!*pending && !reviewDialog.active())
#endif
                    requestFocus();
            }
        }
        if (!error.empty()) textWrapped(tr(error).c_str(), fonts().body, color::warning);
        const std::string label = std::string(tr("Installed")) + " · " + std::to_string(items.size()) +
                                  (region.empty() ? "" : "   /   " + tr(region));
        tighten(8);
        const std::string browse = std::string(tr("Choose")) + "  .sly3mod / .zip";
        const float width = ImGui::GetContentRegionAvail().x;
        const float chooseWidth = measure(fonts().body, browse.c_str()).x + px(72);
        const bool sameLine = width >= measure(fonts().caption, label.c_str()).x + chooseWidth + px(12);
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        if (sameLine) gap((46.f - fonts().caption->FontSize / theme().scale) * .5f);
        textWrapped(label.c_str(), fonts().caption, color::muted);
        if (sameLine) sameRow(origin, width - chooseWidth);
        ImGui::BeginDisabled(!library || busy);
        if (button(browse.c_str(), Tone::Secondary, {sameLine ? chooseWidth : width, largeHeight()}, Icon::Plus)) choose();
        const bool canToggle = std::any_of(items.begin(), items.end(), [](const auto& item) { return item.enabled || item.compatible; });
        const bool ask = removeId.empty();
#ifdef CANE_BUNDLED_JETPACK
        const bool canRestore = (region == "Europe" || region == "USA") &&
            std::none_of(items.begin(), items.end(), [](const auto& item) { return item.id == sly3mods::kJetpack; });
#else
        constexpr bool canRestore = false;
#endif
        if (!canToggle && !canRestore) takePageFocus();
        if (canRestore) {
            if (button(trf("Reinstall %s", "Jetpack").c_str(), Tone::Secondary, {ImGui::GetContentRegionAvail().x, largeHeight()}, Icon::Refresh))
                edit([](auto& lib, auto& why, const auto&) { return lib.restore(why); });
            takePageFocus();
        }
        for (const auto& item : items) row(item);
        ImGui::EndDisabled();
        if (ask && !removeId.empty()) ImGui::OpenPopup("##sly3-remove");
        dialogs(busy);
    }
};
} // namespace cane::ui
