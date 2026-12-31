#pragma once
// The Switch picker uses the foreground draw list and Ui's repeat-aware controller input.
// Keep package validation, ownership, activation and the bundled example in the shared library.
#include "../switch_ui.h"
#include "../../install.h"
#include "../../sly3_mod_library.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <future>
#include <memory>
#include <string>
#include <unordered_set>
#include <vector>

namespace CaneSwitch::Mods
{
namespace fs = std::filesystem;
using cane::sly3mods::Item;
using cane::sly3mods::Library;
constexpr ImU32 kInk = IM_COL32(241, 242, 248, 255), kMuted = IM_COL32(179, 190, 207, 255);
constexpr ImU32 kAmber = IM_COL32(255, 186, 55, 255), kGreen = IM_COL32(115, 224, 166, 255);
constexpr ImU32 kAlert = IM_COL32(255, 149, 124, 255), kCard = IM_COL32(30, 39, 57, 255);

inline void Label(float x, float y, float width, float size, ImU32 color, std::string text, bool center = false)
{
    // One visual line, including for mod-supplied names and messages. ImFont returns UTF-8 boundaries.
    for (char& c : text) if (static_cast<unsigned char>(c) < 32) c = ' ';
    ImFont* font = ImGui::GetFont();
    const char* rest = nullptr;
    float w = font->CalcTextSizeA(size, width, 0, text.c_str(), nullptr, &rest).x;
    if (*rest)
    {
        const float dots = font->CalcTextSizeA(size, width, 0, "...").x;
        w = font->CalcTextSizeA(size, width - dots, 0, text.c_str(), nullptr, &rest).x + dots;
        text.resize(size_t(rest - text.c_str()));
        text += "...";
    }
    if (center) x += (width - w) * 0.5f;
    ImGui::GetForegroundDrawList()->AddText(font, size, ImVec2(x, y), color, text.c_str());
}

inline void Paragraph(float x, float y, float width, int lines, ImU32 color, const std::string& text)
{
    const char* at = text.c_str();
    ImFont* font = ImGui::GetFont();
    for (int i = 0; i < lines && *at; ++i)
    {
        const char* end = text.c_str() + text.size();
        if (i + 1 < lines) end = font->CalcWordWrapPositionA(20.0f / font->FontSize, at, end, width);
        Label(x, y + float(i) * 27.0f, width, 20, color, std::string(at, end));
        at = end;
        while (*at == ' ' || *at == '\n') ++at;
    }
}

struct Button
{
    float x, y, w, h = 52.0f;
    bool Touched() const
    {
        const ImVec2 p = ImGui::GetIO().MousePos;
        return ImGui::IsMouseClicked(0) && p.x >= x && p.x < x + w && p.y >= y && p.y < y + h;
    }
    void Draw(const std::string& text, bool primary = false, ImU32 color = kInk) const
    {
        ImDrawList* dl = ImGui::GetForegroundDrawList();
        const ImVec2 a(x, y), b(x + w, y + h);
        dl->AddRectFilled(a, b, primary ? kAmber : kCard, 9.0f);
        if (!primary) dl->AddRect(a, b, IM_COL32(83, 98, 121, 255), 9.0f);
        Label(x + 10, y + (h - 20) * 0.5f, w - 20, 20, primary ? IM_COL32(22, 24, 31, 255) : color, text, true);
    }
};
inline Button LauncherButton(float x, float w) { return {x + (w - 236) * 0.5f, 638, 236}; }

class Menu
{
    static constexpr int kRows = 6;
    struct Entry { fs::path path; bool folder; };
    std::unique_ptr<Library> m_library;
    std::vector<Item> m_items;
    std::vector<Entry> m_entries;
    fs::path m_folder;
    std::string m_region, m_error, m_notice;
    int m_item = 0, m_file = 0;
    bool m_confirm = false;
#ifdef CANE_MOBILE_GUEST
    cane::sly3mods::Review m_review;
    int m_reviewPage = 0;
#endif
    const char* m_busy = "";
    // Declared last so closing from HOME joins the SD operation before destroying its state.
    std::future<void> m_job;

    template<class Operation>
    void Start(const char* label, Operation operation)
    {
        m_busy = label;
        m_notice.clear();
        try { m_job = std::async(std::launch::async, operation); }
        catch (const std::exception& e) { m_error = e.what(); }
    }

    void Reload(const std::string& id = {})
    {
        std::string error;
        m_items = m_library->list(error);
        if (!error.empty()) m_error = error;
        m_item = std::clamp(m_item, 0, std::max(0, int(m_items.size()) - 1));
        for (size_t i = 0; i < m_items.size(); ++i)
            if (m_items[i].id == id) m_item = int(i);
    }

    void VerifyChange(const std::string& id, bool enabled)
    {
        Reload(id);
        if (!m_error.empty()) return;
        if (m_items.empty() || m_items[m_item].id != id || m_items[m_item].enabled != enabled)
            m_error = "Could not verify the change on the SD card. Reopen Mods and check the package.";
        else if (enabled && !m_items[m_item].compatible)
            m_error = m_items[m_item].warning.empty() ? "This mod cannot run on this installation." : m_items[m_item].warning;
        else
            m_notice = enabled ? "Enabled for the next launch. Press (B) to go back, then (A) to start Sly 3."
                               : "Disabled for the next launch.";
    }

    void Open(const fs::path& base, bool seedOnly = false)
    {
        // Read only top-level scalar metadata. The file inventories can contain thousands of entries.
        const auto metadata = [](const fs::path& path) {
            std::ifstream in(path);
            if (!in) throw std::runtime_error("Cannot read the Sly 3 installation.");
            return cane::json::parse(in, [](int depth, cane::json::parse_event_t, cane::json&) { return depth <= 1; });
        };
        const auto game = cane::GameId::Sly3;
        const auto manifest = metadata(base / "sly3/installation.json");
        if (!cane::manifestCurrent(manifest, game)) throw std::runtime_error("Check the Sly 3 installation.");
        const auto* variant = cane::discImageInstall(game)->variantBySha1(manifest.at("disc_sha1").get<std::string>());
        m_region = variant->region;
        const bool iso = manifest.at("asset_version") == cane::sly3DiscImageAssetVersion;
        int format = iso ? 0 : cane::sly3mods::filesFormat(base / "sly3");
        // Older converters may place format_version after a large file table.
        if (!seedOnly && !iso && !format) format = metadata(base / "sly3/extraction_manifest.json").at("format_version").get<int>();
        // GetPaths().user is the launcher's profile until RunGame selects Sly 3.
        m_library = std::make_unique<Library>(base / "user/sly3/Mods", m_region, format);
        m_library->seed(m_error);
        if (!seedOnly) Reload();
    }

    void Browse(const fs::path& folder)
    {
        m_file = 0;
        m_folder = folder;
        m_entries.clear();
        std::error_code ec;
        for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec))
        {
            const auto& path = it->path();
            const auto name = path.filename().string();
            if (name.empty() || name.front() == '.' || name.find(':') != std::string::npos) continue;
            std::error_code error;
            const auto status = it->symlink_status(error);
            if (error) continue;
            auto ext = path.extension().string();
            for (char& c : ext) if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
            if (fs::is_directory(status) || (fs::is_regular_file(status) && (ext == ".sly3mod" || ext == ".zip")))
                m_entries.push_back({path, fs::is_directory(status)});
        }
        if (ec) m_error = "Cannot list this SD card folder.";
        std::sort(m_entries.begin(), m_entries.end(), [](const Entry& a, const Entry& b) {
            return a.folder != b.folder ? a.folder : a.path < b.path;
        });
    }

    void OpenFile()
    {
        const auto& entry = m_entries[m_file];
        if (entry.folder) Start("Reading folder...", [this, path = entry.path] { Browse(path); });
        else Start("Importing mod...", [this, path = entry.path] {
#ifdef CANE_MOBILE_GUEST
            if (!m_library->prepareImport(path, m_review, m_error) || m_review) return;
#else
            if (!m_library->importFile(path, m_error)) return;
#endif
            m_folder.clear();
            std::unordered_set<std::string> previous;
            for (const auto& m : m_items) previous.insert(m.id);
            Reload();
            for (size_t i = 0; i < m_items.size(); ++i)
                if (!previous.contains(m_items[i].id))
                {
                    m_item = int(i);
                    break;
                }
            m_notice = "Imported. Enable the mod to use it on the next launch.";
        });
    }

#ifdef CANE_MOBILE_GUEST
    void Review(u64 pressed)
    {
        const auto& mod = *m_review;
        constexpr int perPage = 15;
        std::vector<std::string> lines;
        const auto append = [&](const std::string& text) {
            ImFont* font = ImGui::GetFont();
            const char* p = text.data();
            const auto* end = p + text.size();
            while (p < end) {
                const auto* next = font->CalcWordWrapPositionA(20.f / font->FontSize, p, end, 1080);
                if (next <= p) break;
                lines.emplace_back(p, next);
                p = next;
                while (p < end && *p == ' ') ++p;
            }
        };
        append(mod.name + "   " + mod.version);
        append("ID    " + mod.id);
        append("Author    " + mod.author);
        if (mod.replaces) append("This replaces the installed version.");
        std::string regions = "Regions";
        for (const auto& region : mod.regions) regions += "    " + region;
        append(regions);
        for (const auto& [id, version] : mod.needs) append("Requires    " + id + "  " + version);
        for (const auto& level : mod.levels) append("Changed level    " + level);
        // Studio versions with regional environments expose their record list here.
        [&](const auto& reviewed) {
            if constexpr (requires { reviewed.atmospheres; }) {
                for (const auto& [edition, records] : reviewed.atmospheres) {
                    std::string label = "Lighting and environment    " + edition;
                    if (records.empty()) label += "    none";
                    for (const auto& record : records) label += "    " + record;
                    append(label);
                }
            }
        }(mod);
        append("SHA-256    " + mod.digest);
        for (const auto& permission : mod.permissions) append("Permission    " + permission);

        const int pages = (int(lines.size()) + perPage - 1) / perPage;
        const bool last = m_reviewPage + 1 == pages;
        const Button cancel{56, 628, 205}, prev{279, 628, 187}, next{484, 628, 187}, accept{854, 628, 370};
        Label(56, 35, 930, 32, kInk, "Review mod");
        Label(1024, 40, 200, 21, kMuted, std::to_string(m_reviewPage + 1) + " / " + std::to_string(pages), true);
        Label(56, 85, 1168, 21, kAmber, mod.runsHere ?
              "This mod runs its own code. Only allow it if you trust the author and the permissions below." :
              "This mod is for another region of the game.");
        ImGui::GetForegroundDrawList()->AddRectFilled({56, 130}, {1224, 599}, kCard, 14);
        const int first = m_reviewPage * perPage;
        for (int i = first; i < std::min(first + perPage, int(lines.size())); ++i)
            Label(84, 146 + (i - first) * 29.f, 1112, 20, kInk, lines[i]);
        cancel.Draw("(B)  Cancel");
        if (m_reviewPage) prev.Draw("(L)  Previous");
        if (!last) next.Draw("(R)  Next");
        if (last && mod.runsHere)
            accept.Draw(mod.staged.empty() ? "(+)  Allow and turn on" : "(+)  Install and turn on", true);
        if ((pressed & HidNpadButton_B) || cancel.Touched()) {
            m_review.reset();
            m_reviewPage = 0;
        } else if (m_reviewPage && ((pressed & HidNpadButton_L) || prev.Touched())) --m_reviewPage;
        else if (!last && ((pressed & HidNpadButton_R) || next.Touched())) ++m_reviewPage;
        else if (last && mod.runsHere && ((pressed & HidNpadButton_Plus) || accept.Touched())) {
            m_reviewPage = 0;
            Start("Checking and approving mod...", [this, review = std::move(m_review)] {
                if (!m_library->approve(review, m_error)) return;
                m_folder.clear();
                VerifyChange(review->id, true);
            });
        }
    }
#endif

    bool Dialog(u64 pressed)
    {
        const bool remove = m_confirm;
        auto* dl = ImGui::GetForegroundDrawList();
        dl->AddRectFilled({248, 194}, {1032, 526}, kCard, 18);
        Label(288, 228, 704, 30, kAlert, remove ? "Remove this mod?" : "Could not finish");
        if (remove)
        {
            const auto& mod = m_items[m_item];
            Label(288, 282, 704, 24, kInk, mod.name);
            Label(288, 320, 704, 19, kMuted, mod.id);
            Label(288, 376, 704, 20, kInk, "Your saved games and settings will be kept.");
        }
        else Paragraph(288, 286, 704, 5, kInk, m_error);
        const Button ok{288, 440, 230}, cancel{762, 440, 230};
        ok.Draw(remove ? "(A)  Remove" : "(A)  OK", !remove, kAlert);
        if (remove) cancel.Draw("(B)  Cancel", true);
        if ((pressed & HidNpadButton_B) || (remove && cancel.Touched()))
        {
            m_error.clear();
            m_confirm = false;
        }
        else if ((pressed & HidNpadButton_A) || ok.Touched())
        {
            m_error.clear();
            m_confirm = false;
            if (remove) Start("Removing mod...", [this, id = m_items[m_item].id, digest = m_items[m_item].digest] {
                bool pending = false;
                if (!m_library->uninstall(id, m_error, digest, &pending)) return;
                Reload();
                if (pending) m_notice = "Mod removed. Some files are still in use.";
            });
        }
        else return true;
        return m_library != nullptr;
    }

    bool Page(u64 pressed)
    {
        const bool browse = !m_folder.empty();
        const int count = int(browse ? m_entries.size() : m_items.size());
        int& selected = browse ? m_file : m_item;
        const Button prev{56, 548, 190}, next{508, 548, 190};
        const Button action{56, 628, 214}, importBtn{286, 628, 210}, remove{512, 628, 208};
        const Button restore{736, 628, 280}, back{1032, 628, 192};

        const int before = selected;
        const bool goBack = (pressed & HidNpadButton_B) || back.Touched();
        Label(56, 38, 642, 36, kInk, browse ? "Import a Sly 3 mod" : "Sly 3 mods");
        Label(730, 46, 494, 22, kAmber, browse ? m_folder.string() : m_region);
        if (count)
        {
            if (pressed & HidNpadButton_AnyUp) selected = (selected + count - 1) % count;
            if (pressed & HidNpadButton_AnyDown) selected = (selected + 1) % count;
            const int page = selected / kRows;
            if (page && ((pressed & (HidNpadButton_L | HidNpadButton_AnyLeft)) || prev.Touched())) selected -= kRows;
            else if ((page + 1) * kRows < count && ((pressed & (HidNpadButton_R | HidNpadButton_AnyRight)) || next.Touched()))
                selected = std::min(count - 1, selected + kRows);
        }
        const int first = selected / kRows * kRows;
        auto* dl = ImGui::GetForegroundDrawList();
        for (int i = first; i < std::min(first + kRows, count); ++i)
            if (Button{56, 108.0f + (i - first) * 72.0f, 642, 64}.Touched()) selected = i;
        if (before != selected) m_notice.clear();
        bool toggleTouched = false;
        if (!count) Label(56, 286, 642, 23, kMuted, browse ? "No mod archives in this folder." : "No mods installed.", true);
        for (int i = first; i < std::min(first + kRows, count); ++i)
        {
            const float top = 108.0f + (i - first) * 72.0f;
            const bool focus = i == selected;
            dl->AddRectFilled({56, top}, {698, top + 64}, focus ? IM_COL32(57, 57, 59, 255) : kCard, 9);
            if (focus) dl->AddRect({56, top}, {698, top + 64}, kAmber, 9, 0, 2);
            const auto label = browse ? m_entries[i].path.filename().string() :
                m_items[i].name.empty() ? m_items[i].id : m_items[i].name;
            const auto status = browse ? (m_entries[i].folder ? "Folder" : "File") :
                !m_items[i].compatible ? "Blocked" : m_items[i].enabled ? "On" : "Off";
            const ImU32 color = browse ? kMuted : !m_items[i].compatible ? kAlert : m_items[i].enabled ? kGreen : kMuted;
            Label(76, top + 20, 490, 23, focus ? kAmber : kInk, label);
            if (!browse && m_items[i].compatible)
            {
                // Tapping a row selects it. Its On/Off button also invokes the same action as A.
                const Button toggle{574, top + 6, 116};
                toggle.Draw(status, false, color);
                if (focus && toggle.Touched()) toggleTouched = true;
            }
            else Label(580, top + 22, 108, 20, color, status, true);
        }
        if (first) prev.Draw("(L)  Previous");
        if (first + kRows < count) next.Draw("(R)  Next");
        if (count) Label(250, 564, 254, 20, kMuted, std::to_string(selected + 1) + " / " + std::to_string(count), true);
        dl->AddRectFilled({730, 108}, {1224, 600}, kCard, 14);
        back.Draw(browse && m_folder != "sdmc:/" ? "(B)  Up" : "(B)  Back");
        const bool activate = (pressed & HidNpadButton_A) || action.Touched() || toggleTouched;
        if (browse)
        {
            Label(758, 148, 438, 22, kAmber, "SD CARD");
            Paragraph(758, 204, 438, 5, kInk, count ? m_entries[selected].path.filename().string() : "Select another folder.");
            Paragraph(758, 386, 438, 5, kMuted, "Choose a .sly3mod or .zip package. Imported mods stay off until you enable them.");
            importBtn.Draw("(X)  Library");
            if (count) action.Draw(m_entries[selected].folder ? "(A)  Open" : "(A)  Import", true);
            if ((pressed & HidNpadButton_X) || importBtn.Touched() || (goBack && m_folder == "sdmc:/")) m_folder.clear();
            else if (goBack)
            {
                auto parent = m_folder.parent_path();
                if (parent.empty() || parent.string().back() == ':') parent = "sdmc:/";
                Start("Reading folder...", [this, parent] { Browse(parent); });
            }
            else if (count && activate) OpenFile();
            return true;
        }

#ifdef CANE_BUNDLED_JETPACK
        const bool canRestore = (m_region == "USA" || m_region.starts_with("Europe")) &&
            std::none_of(m_items.begin(), m_items.end(), [](const Item& m) { return m.id == cane::sly3mods::kJetpack; });
#else
        const bool canRestore = false;
#endif
        if (canRestore) restore.Draw("(-)  Restore Jetpack");
        importBtn.Draw("(X)  Import");
        if (!count) Paragraph(758, 158, 438, 6, kInk, "Copy a .sly3mod or .zip file to the SD card, then choose Import.");
        else
        {
            const auto& mod = m_items[m_item];
            Label(758, 140, 438, 25, kInk, mod.name.empty() ? mod.id : mod.name);
            Label(758, 180, 438, 20, kMuted, mod.author);
            Label(758, 212, 438, 18, kAmber, (mod.bundled ? "Bundled   " : "") + mod.version);
            Paragraph(758, 266, 438, 6, kInk, mod.description);
            const char* actionText = mod.enabled ? "(A)  Disable" : "(A)  Enable";
#ifdef CANE_MOBILE_GUEST
            if (mod.guest && !mod.enabled && mod.compatible)
            {
                actionText = "(A)  Review";
                Paragraph(758, 444, 438, 4, kAmber, "Review permissions with (A). On the last page, press (+) to allow and enable this mod.");
            }
            else
#endif
            if (mod.enabled && mod.compatible && mod.warning.empty() &&
                (mod.id == cane::sly3mods::kJetpack || mod.id == cane::sly3mods::kPreviousJetpack))
                Paragraph(758, 444, 438, 4, kGreen, "As Sly, press Select (-). Equip the Jetpack with L, ZL or ZR. Close the menu, jump and hold that button.");
            else
                Paragraph(758, 444, 438, 4, kAlert, mod.requirement.empty() ? mod.warning :
                          "Enable or update " + mod.requirement + " first.");
            Label(758, 552, 438, 17, kMuted, mod.id);
            remove.Draw("(Y)  Remove", false, kAlert);
            if (mod.enabled || mod.compatible) action.Draw(actionText, true);
        }
        Label(56, 602, 1168, 18, kGreen, m_notice, true);
        if (goBack) return false;
        if ((pressed & HidNpadButton_X) || importBtn.Touched())
            Start("Reading SD card...", [this] { Browse("sdmc:/"); });
        else if (canRestore && ((pressed & HidNpadButton_Minus) || restore.Touched()))
            Start("Restoring Jetpack...", [this] {
                if (m_library->restore(m_error)) Reload(cane::sly3mods::kJetpack);
            });
        else if (count && ((pressed & HidNpadButton_Y) || remove.Touched())) m_confirm = true;
        else if (count && activate && (m_items[m_item].enabled || m_items[m_item].compatible))
            Start("Updating mod...", [this] {
                const auto& m = m_items[m_item];
                const auto id = m.id;
#ifdef CANE_MOBILE_GUEST
                if (m.guest && !m.enabled) {
                    m_library->prepareEnable(id, m_review, m_error);
                    return;
                }
#endif
                const bool enabled = !m.enabled;
                if (m_library->setEnabled(id, enabled, m_error)) VerifyChange(id, enabled);
            });
        return true;
    }

public:
#ifdef CANE_BUNDLED_JETPACK
    static void SeedInstalledJetpack(const fs::path& base)
    {
        // Offer once, still disabled. Never block launching a game on an SD
        // error. The Mods page retries and shows any error in context.
        try {
            if (fs::exists(base / "user/sly3/Mods/.samples" / cane::sly3mods::kJetpack)) return;
            Menu menu;
            menu.Open(base, true);
        } catch (const std::exception&) {}
    }
#endif
    bool Run(Ui& ui, const fs::path& base)
    {
        Start("Reading Sly 3 mods...", [this, base] { Open(base); });
        while (ui.Begin())
        {
            ImGui::GetForegroundDrawList()->AddRectFilled({0, 0}, {1280, 720}, IM_COL32(14, 20, 32, 255));
            if (m_job.valid() && m_job.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
            {
                try { m_job.get(); }
                catch (const std::exception& e) { m_error = e.what(); }
            }
            bool stay = true;
            if (m_job.valid()) Label(56, 340, 1168, 28, kAmber, m_busy, true);
            else if (m_confirm || !m_error.empty()) stay = Dialog(ui.Pressed());
#ifdef CANE_MOBILE_GUEST
            else if (m_review) Review(ui.Pressed());
#endif
            else stay = Page(ui.Pressed());
            ui.End();
            if (!stay) return true;
        }
        return false;
    }
};
}  // namespace CaneSwitch::Mods
