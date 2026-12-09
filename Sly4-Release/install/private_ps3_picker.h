#pragma once

#include "private_ps3_launcher.h"
#include "../launcher/native_dialog.h"
#include "../launcher/ui/job.h"
#include <imgui/ImGuiFileDialog.h>

namespace cane::sly4 {

class InstallPicker {
public:
    void start(bool folder) {
        if (m_folder.has_value()) return;
        m_folder = folder;
        if (!m_native.start(folder ? filedialog::Kind::PickFolder : filedialog::Kind::OpenFile,
                            title(folder), filedialog::startFolder({})))
            openFallback(folder);
    }

    std::string draw() {
        if (!m_folder.has_value()) return {};
        const bool folder = *m_folder;
        if (auto result = m_native.poll()) {
            if (result->status == filedialog::Status::Unavailable || result->status == filedialog::Status::Failed) {
                openFallback(folder);
            } else {
                m_folder.reset();
                return result->status == filedialog::Status::Chosen ? result->path : std::string{};
            }
        }
        auto* picker = ImGuiFileDialog::Instance();
        if (!picker->Display("ps3-install-source", ImGuiWindowFlags_NoCollapse, {650, 400})) return {};
        const auto selected = !picker->IsOk() ? std::string{} :
            folder ? picker->GetCurrentPath() : picker->GetFilePathName();
        picker->Close();
        m_folder.reset();
        return selected;
    }

private:
    static const char* title(bool folder) {
        return folder ? tr("Choose the game folder containing PARAM.SFO and USRDIR") : tr("Choose a decrypted PS3 ISO");
    }
    static void openFallback(bool folder) {
        ImGuiFileDialog::Instance()->OpenDialog("ps3-install-source", title(folder), folder ? nullptr : ".iso,.ISO",
                                                utf8(filedialog::startFolder({})), "", 1, nullptr, ImGuiFileDialogFlags_Modal);
    }

    std::optional<bool> m_folder;
    filedialog::Async m_native;
};

} // namespace cane::sly4
