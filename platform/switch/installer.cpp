// See installer.h. The screens are ProjectCane's (platform/installer/view.h); this drives them on the Switch:
//   Browse    the SD card's and USB drives' folders and disc images: D-pad, A opens / installs, B goes up, + quits
//             (touch works too). With a USB drive plugged in it starts at the choice of the SD card or a drive, where
//             B from the top of either goes back. The Switch 2 build has the SD card only (UsbDrives).
//   Languages a disc's languages (the game's own choice): D-pad, A ticks one, X installs, B back to the list
//   Extract   the conversion's progress, on its own thread with the CPU boost mode on; B cancels
//   Complete  keep or delete the disc image: Left / Right, A confirms (B keeps it)
//   Error     what stopped it: A or B back to the list (or into the game, when it is installed after all)
#include "installer.h"
#include "image_storage.h"
#include "runtime.h"
#include "switch_ui.h"
#include "switch_assets.h"
#include "../disc_image.h"
#include "../installer/view.h"

#include <pthread.h>
#include <usbhsfs.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <filesystem>
#include <mutex>
#include <optional>
#include <string>
#include <sys/statvfs.h>
#include <vector>

namespace CaneSwitch
{
namespace
{
namespace fs = std::filesystem;
using CaneSetup::Action;
using CaneSetup::Screen;

std::string Lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
std::string SizeText(uint64_t bytes)
{
    char text[32];
    if (bytes >= (1ull << 30)) std::snprintf(text, sizeof(text), "%.2f GiB", double(bytes) / double(1ull << 30));
    else std::snprintf(text, sizeof(text), "%.0f MiB", double(bytes) / double(1ull << 20));
    return text;
}
std::optional<uint64_t> FreeBytes(const char* path)
{
    struct statvfs st{};
    if (statvfs(path, &st) != 0) return std::nullopt;
    return uint64_t(st.f_bavail) * uint64_t(st.f_frsize ? st.f_frsize : st.f_bsize);
}

// USB drives (cmake/usbhsfs.cmake: FAT and exFAT), mounted as ums0:/, ums1:/, ... while the installer runs. Not on the
// Switch 2: kaiHEN's USB host service (usb:hs) never answers, and every later program's services then hang until a
// reboot.
class UsbDrives
{
public:
    UsbDrives()
    {
#if !defined(__SWITCH2__)
        m_ok = R_SUCCEEDED(usbHsFsInitialize(0));
        if (m_ok)
            usbHsFsSetPopulateCallback([](const UsbHsFsDevice*, u32, void* self) { static_cast<UsbDrives*>(self)->m_changed = true; },
                                       this);
#endif
    }
    ~UsbDrives()
    {
        if (!m_ok) return;
        usbHsFsSetPopulateCallback(nullptr, nullptr);
        usbHsFsExit();
    }
    UsbDrives(const UsbDrives&) = delete;
    UsbDrives& operator=(const UsbDrives&) = delete;
    // A drive was plugged in or taken out since the last call.
    bool TakeChanged() { return m_changed.exchange(false); }
    std::vector<UsbHsFsDevice> Drives() const
    {
        std::vector<UsbHsFsDevice> drives;
        if (!m_ok) return drives;
        drives.resize(usbHsFsGetMountedDeviceCount());
        drives.resize(usbHsFsListMountedDevices(drives.data(), u32(drives.size())));
        return drives;
    }

private:
    bool m_ok = false;
    std::atomic<bool> m_changed{false};
};
// "USB: SanDisk Ultra (exFAT, 57.30 GiB)"
std::string DriveName(const UsbHsFsDevice& d)
{
    std::string name = d.product_name[0] ? d.product_name : d.manufacturer[0] ? d.manufacturer : "drive";
    while (!name.empty() && name.back() == ' ') name.pop_back();
    return "USB: " + name + " (" + LIBUSBHSFS_FS_TYPE_STR(d.fs_type) + ", " + SizeText(d.capacity) + ")";
}
// The storage a path is on: "sdmc:/", "ums0:/"
fs::path Root(const fs::path& path)
{
    const std::string s = path.string();
    const size_t colon = s.find(':');
    return colon == std::string::npos ? fs::path("sdmc:/") : fs::path(s.substr(0, colon + 1) + "/");
}

// The worker's state: it writes the progress, the screen reads it.
struct Work
{
    std::mutex mutex;
    std::string stage, file, error;
    float fraction = 0.0f;
    std::atomic<bool> cancel{false}, finished{false};
    pthread_t thread{};
    bool started = false;
    std::function<std::string(const InstallProgress&)> run;
};
void* WorkThread(void* p)
{
    Work& w = *static_cast<Work*>(p);
    std::string error;
    try
    {
        error = w.run([&w](float fraction, const std::string& stage, const std::string& file) {
            std::lock_guard<std::mutex> lock(w.mutex);
            w.fraction = std::clamp(fraction, 0.0f, 1.0f);
            w.stage = stage;
            w.file = file;
            return !w.cancel.load();
        });
    }
    catch (const std::exception& e) { error = e.what(); }
    catch (...) { error = "an unknown error"; }
    {
        std::lock_guard<std::mutex> lock(w.mutex);
        w.error = error;
    }
    w.finished = true;
    return nullptr;
}

class Installer
{
public:
    explicit Installer(const InstallJob& job) : m_job(job)
    {
        m_view.hint = job.hint;
        if (m_ui.Ok()) m_background = Ui::Texture(cane_installer_background, cane_installer_background_size);
        Refresh();
    }
    ~Installer()
    {
        Stop();
        if (m_background) glDeleteTextures(1, &m_background);
    }
    bool Ok() const { return m_ui.Ok(); }

    // A frame: the view's action from the controller or a touch (Exit: the program ends).
    Action Frame()
    {
        if (!m_ui.Begin()) return Action::Exit;
        const u64 pressed = m_ui.Pressed();
        CaneSetup::View& v = m_view;
        if (v.screen == Screen::Browse && m_usb.TakeChanged()) UsbChanged();
        Action input = Action::None;
        if ((pressed & HidNpadButton_Plus) && v.screen != Screen::Extract) input = Action::Exit;
        else if (v.screen == Screen::Browse)
        {
            if (!v.entries.empty())
            {
                if (pressed & HidNpadButton_AnyUp) v.selected = (v.selected + v.entries.size() - 1) % v.entries.size();
                if (pressed & HidNpadButton_AnyDown) v.selected = (v.selected + 1) % v.entries.size();
                if (pressed & HidNpadButton_A) input = Action::Select;
            }
            if (pressed & HidNpadButton_B) input = Action::Back;
        }
        else if (v.screen == Screen::Languages)
        {
            const size_t n = v.languages.size(), rows = CaneSetup::LanguageRows(v);
            if (n)
            {
                if (pressed & HidNpadButton_AnyUp) v.language = (v.language + n - 1) % n;
                if (pressed & HidNpadButton_AnyDown) v.language = (v.language + 1) % n;
                if (pressed & (HidNpadButton_AnyLeft | HidNpadButton_AnyRight))
                    v.language = v.language >= rows ? v.language - rows : std::min(v.language + rows, n - 1);
                if (pressed & HidNpadButton_A) input = Action::Toggle;
            }
            if (pressed & HidNpadButton_X) input = Action::Install;
            if (pressed & HidNpadButton_B) input = Action::Back;
        }
        else if (v.screen == Screen::Extract)
        {
            if (pressed & HidNpadButton_B) input = Action::Back;
        }
        else if (v.screen == Screen::Complete)
        {
            if (pressed & (HidNpadButton_AnyLeft | HidNpadButton_AnyRight)) v.deleteIso = !v.deleteIso;
            if (pressed & HidNpadButton_A) input = v.deleteIso ? Action::DeleteIso : Action::KeepIso;
            if (pressed & HidNpadButton_B) input = Action::KeepIso;
        }
        else if (pressed & (HidNpadButton_A | HidNpadButton_B)) input = Action::Back;
        if (v.screen == Screen::Extract) PollWork();
        const Action clicked = CaneSetup::Draw(v, m_background ? Ui::Id(m_background) : ImTextureID{});
        m_ui.End();
        return clicked != Action::None ? clicked : input;
    }

    // The flow: true when the game is installed (and the program goes on), false to end.
    bool Run()
    {
        const std::string& data = GetPaths().data;
        if (m_job.needsUpdate && m_job.update && IsDirectory(data) && m_job.needsUpdate(data))
        {
            Start([this, data](const InstallProgress& p) { return m_job.update(data, p); }, "Updating game files", "");
            m_updating = true;
        }
        for (;;)
        {
            const Action action = Frame();
            if (action == Action::Exit) return false;
            CaneSetup::View& v = m_view;
            switch (v.screen)
            {
            case Screen::Browse:
                if (action == Action::Back) Up();
                else if (action == Action::Select && v.selected < m_paths.size())
                {
                    const fs::path path = m_paths[v.selected];
                    m_moved = true;
                    if (v.entries[v.selected].folder) { m_folder = path; Refresh(); }
                    else
                    {
                        try { Begin(path); }
                        catch (const std::exception& e) { ShowError(e.what()); }
                    }
                }
                break;
            case Screen::Languages:
                if (action == Action::Toggle && v.language < v.chosen.size())
                {
                    v.chosen[v.language] = !v.chosen[v.language];
                    NoteLanguages();
                }
                else if (action == Action::Install)
                {
                    std::vector<std::string> ids;
                    for (size_t i = 0; i < m_languages.size() && i < v.chosen.size(); ++i)
                        if (v.chosen[i]) ids.push_back(m_languages[i].id);
                    if (!ids.empty()) Install(ids);
                }
                else if (action == Action::Back)
                {
                    v.screen = Screen::Browse;
                    Refresh();
                }
                break;
            case Screen::Extract:
                if (action == Action::Back && !m_work.cancel)
                {
                    m_work.cancel = true;
                    v.stage = "Cancelling";
                }
                break;
            case Screen::Complete:
                if (action == Action::KeepIso || action == Action::DeleteIso)
                {
                    if (action == Action::DeleteIso)
                    {
                        std::error_code ec;
                        for (const fs::path& part : cane::imageParts(m_iso)) fs::remove(part, ec);
                        fs::remove(m_iso, ec);
                    }
                    return true;
                }
                break;
            case Screen::Error:
                if (action == Action::Back)
                {
                    if (v.gameReady) return true;
                    v.screen = Screen::Browse;
                    Refresh();
                }
                break;
            }
            if (m_done) return true;
        }
    }

private:
    static bool IsDirectory(const std::string& p) { std::error_code ec; return fs::is_directory(p, ec); }
    // A disc image to list: an .iso, a .chd, or an .iso in parts (a folder named *.iso of 00, 01, ..., or the first of
    // name.iso.000, .001, ...: copies for a FAT32 card, platform/disc_image.h imageParts)
    static bool IsImage(const fs::path& path, bool folder)
    {
        const std::string extension = Lower(path.extension().string());
        if (!folder && (extension == ".iso" || extension == ".chd")) return true;
        return Lower((folder ? path : path.stem()).extension().string()) == ".iso" && !cane::imageParts(path).empty();
    }

    // A drive plugged in or taken out: the choice of storage listed again, or offered while the browsing has not
    // begun; a folder on a drive taken out leaves for the choice (the SD card when no drive is left).
    void UsbChanged()
    {
        const std::vector<UsbHsFsDevice> drives = m_usb.Drives();
        const fs::path root = Root(m_folder);
        const bool mounted = root == fs::path("sdmc:/") || std::any_of(drives.begin(), drives.end(), [&](const UsbHsFsDevice& d) {
            return root == fs::path(std::string(d.name) + "/");
        });
        if (m_folder.empty() || !mounted || (!m_moved && m_folder == fs::path("sdmc:/")))
        {
            m_folder = drives.empty() ? fs::path("sdmc:/") : fs::path();
            Refresh();
        }
    }
    void Refresh()
    {
        m_paths.clear();
        m_view.entries.clear();
        m_view.selected = m_view.firstVisible = 0;
        if (m_folder.empty())
        {
            m_view.directory = "SD card or USB drive";
            m_paths.push_back("sdmc:/");
            m_view.entries.push_back({"SD card", true});
            for (const UsbHsFsDevice& d : m_usb.Drives())
            {
                m_paths.push_back(std::string(d.name) + "/");
                m_view.entries.push_back({DriveName(d), true});
            }
            return;
        }
        struct Item
        {
            fs::path path;
            bool folder;
        };
        std::vector<Item> items;
        std::error_code ec;
        for (fs::directory_iterator it(m_folder, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec))
        {
            const fs::directory_entry& e = *it;
            const std::string name = e.path().filename().string();
            std::error_code ec2;
            if (name.empty() || name.front() == '.') continue;
            const bool directory = e.is_directory(ec2);
            if (IsImage(e.path(), directory)) items.push_back({e.path(), false});
            else if (directory) items.push_back({e.path(), true});
        }
        std::sort(items.begin(), items.end(), [](const Item& a, const Item& b) {
            if (a.folder != b.folder) return a.folder;
            return Lower(a.path.filename().string()) < Lower(b.path.filename().string());
        });
        const fs::path root = Root(m_folder);
        m_view.directory = root == fs::path("sdmc:/") ? "SD card" : "USB drive";
        const fs::path relative = m_folder.lexically_relative(root);
        if (!relative.empty() && relative != ".") m_view.directory += " / " + relative.generic_string();
        for (const Item& item : items)
        {
            m_paths.push_back(item.path);
            m_view.entries.push_back({item.path.filename().string(), item.folder});
        }
    }
    void Up()
    {
        const fs::path root = Root(m_folder);
        m_moved = true;
        if (m_folder.empty()) return;
        // (the top of the SD card or a drive: the choice of storage, when a drive is plugged in)
        if (m_folder == root)
        {
            if (m_usb.Drives().empty()) return;
            m_folder.clear();
        }
        else
        {
            m_folder = m_folder.parent_path();
            if (m_folder.empty() || m_folder.string().back() == ':') m_folder = root;
        }
        Refresh();
    }
    void ShowError(const std::string& message)
    {
        m_view.error = message;
        m_view.screen = Screen::Error;
    }

    // A disc image chosen: checked, then converted.
    void Begin(const fs::path& iso)
    {
        if (ImageStorage::SourceInInstallTree(iso, GetPaths().data))
        {
            ShowError("Move the source image and all its parts outside the game folder and its .partial folder, then retry.");
            return;
        }
        m_iso = iso;
        std::string error;
        auto image = cane::DiscImage::open(iso, &error);
        if (!image) { ShowError(error); return; }
        const cane::DiscIdentity id = cane::identifyDisc(image->reader());
        const std::string mismatch = cane::discMismatch(id, cane::GameId(m_job.game));
        if (!mismatch.empty()) { ShowError(mismatch); return; }
        // Check for a truncated copy before reading from the end of the disc.
        const uint64_t size = image->size(), disc = uint64_t(cane::readIsoVolume(image->reader()).blocks) * cane::kIsoSector;
        if (size < disc)
        {
            const bool fat32 = size >= (4ull << 30) - (64ull << 20) && size < (4ull << 30);
            ShowError("That disc image is incomplete: it holds " + SizeText(size) + " of the disc's " + SizeText(disc) + ". " +
                      (fat32 ? "FAT32 files must be smaller than 4 GiB. Copy all parts of a split ISO or use a CHD."
                             : "The copy did not finish: copy the disc image again."));
            return;
        }
        // a CHD or a split .iso: written out as one .iso for the conversion, unless the game reads it itself
        image.reset();   // the language probe and converter open their own readers (one handle per part)
        m_chd = cane::chdFile(iso);
        const auto parts = cane::imageParts(iso);
        m_temporary = (m_chd || !parts.empty()) && !m_job.readsImage ? size : 0;
        m_size = size;
        m_bootFile = id.bootFile;
        // a disc of several languages: those to install first
        size_t preferred = 0;
        m_languages = m_job.languages ? m_job.languages(iso.string(), &preferred) : std::vector<InstallLanguage>();
        if (m_languages.size() >= 2)
        {
            CaneSetup::View& v = m_view;
            v.languages.clear();
            for (const InstallLanguage& language : m_languages) v.languages.push_back(language.name);
            v.language = std::min(preferred, m_languages.size() - 1);
            v.chosen.assign(m_languages.size(), false);
            v.chosen[v.language] = true;
            m_free = FreeBytes("sdmc:/");
            NoteLanguages();
            v.screen = Screen::Languages;
            return;
        }
        Install({});
    }
    // The free space the installation needs: what the game writes for this disc and that many languages (else about the
    // image's size), and the .iso written out while it converts
    uint64_t NeedBytes(size_t languages) const
    {
        const uint64_t output = m_job.needBytes ? m_job.needBytes(m_bootFile, languages) : 0;
        return (output ? output : m_size + (512ull << 20)) + m_temporary;
    }
    void NoteLanguages()
    {
        const size_t n = size_t(std::count(m_view.chosen.begin(), m_view.chosen.end(), true));
        m_view.languageNote = !n ? "Choose at least one language."
                                 : "About " + SizeText(NeedBytes(n)) + " on the SD card" + (m_free ? ", " + SizeText(*m_free) + " free." : ".");
    }
    void Install(const std::vector<std::string>& languages)
    {
        const uint64_t need = NeedBytes(languages.size());
        const auto free = FreeBytes("sdmc:/");
        if (free && *free < need)
        {
            ShowError("There is not enough free space on the SD card: the game needs about " + SizeText(need) + " and " +
                      SizeText(*free) + " is free.");
            return;
        }
        const fs::path iso = m_iso;
        const std::string data = GetPaths().data, partial = data + ".partial";
        const std::string isoPath = iso.string(), decompressed = m_temporary ? data + ".from-image.iso" : std::string();
        const std::string writing = m_chd ? "Decompressing the CHD" : "Joining the parts";
        Start([this, isoPath, data, partial, decompressed, writing, languages](const InstallProgress& progress) -> std::string {
                  std::error_code e;
                  fs::remove_all(partial, e);
                  if (e) return "The incomplete installation could not be removed: " + e.message();
                  fs::create_directories(partial, e);
                  if (e) return "The game folder could not be created: " + e.message();
                  std::string source = isoPath, error;
                  try
                  {
                      if (!decompressed.empty())
                      {
                          const std::string name = fs::path(isoPath).filename().string();
                          error = cane::writeImageAsIso(isoPath, decompressed, [&](uint64_t done, uint64_t total) {
                              return progress(total ? float(double(done) / double(total)) : 0.0f, writing, name);
                          });
                          source = decompressed;
                      }
                      if (error.empty()) error = m_job.convert(source, partial, languages, progress);
                  }
                  catch (const std::exception& ex) { error = ex.what(); }
                  catch (...) { error = "An unknown error stopped the conversion."; }
                  if (!decompressed.empty()) fs::remove(decompressed, e);
                  if (error.empty())
                  {
                      progress(1.0f, "Finishing", "");
                      fs::remove_all(data, e);
                      if (e) error = "The old game folder could not be removed: " + e.message();
                      else
                      {
                          fs::rename(partial, data, e);
                          if (e) error = "The game folder could not be renamed: " + e.message();
                      }
                  }
                  if (!error.empty())
                  {
                      progress(1.0f, error == "cancelled" ? "Cancelling" : "Cleaning up", "");
                      fs::remove_all(partial, e);
                  }
                  return error;
              },
              "Checking your ISO", iso.filename().string());
    }

    void Start(std::function<std::string(const InstallProgress&)> run, const std::string& stage, const std::string& file)
    {
        Stop();
        m_work.cancel = false;
        m_work.finished = false;
        m_work.run = std::move(run);
        m_work.stage = stage;
        m_work.file = file;
        m_work.fraction = 0.0f;
        m_work.error.clear();
        m_view.screen = Screen::Extract;
        m_view.stage = stage;
        m_view.file = file;
        m_view.progress = 0.0f;
        pthread_attr_t attr;
        if (pthread_attr_init(&attr) == 0)
        {
            // Sly 2 loads whole worlds. Never fall back to the small default thread stack.
            m_work.started = pthread_attr_setstacksize(&attr, 8u << 20) == 0 &&
                             pthread_create(&m_work.thread, &attr, WorkThread, &m_work) == 0;
            pthread_attr_destroy(&attr);
        }
        if (!m_work.started) { ShowError("The conversion could not start."); return; }
        BeginLoadingBoost();
        m_boosting = true;
    }
    void Stop()
    {
        if (m_work.started)
        {
            m_work.cancel = true;
            pthread_join(m_work.thread, nullptr);
            m_work.started = false;
        }
        if (m_boosting) { EndLoadingBoost(); m_boosting = false; }
    }
    void PollWork()
    {
        {
            std::lock_guard<std::mutex> lock(m_work.mutex);
            m_view.progress = m_work.fraction;
            if (!m_work.cancel) m_view.stage = m_work.stage;
            m_view.file = m_work.file;
        }
        if (!m_work.finished) return;
        Stop();
        const std::string error = m_work.error;
        const bool updating = m_updating;
        m_updating = false;
        if (error.empty())
        {
            if (updating) { m_done = true; return; }
            m_view.deleteIso = false;
            m_view.gameReady = true;
            m_view.screen = Screen::Complete;
        }
        else if (error == "cancelled")
        {
            m_view.gameReady = false;
            ShowError("Extraction cancelled. Select your ISO again when you're ready.");
        }
        else
        {
            m_view.gameReady = false;
            ShowError(error);
        }
    }

    const InstallJob& m_job;
    Ui m_ui;
    UsbDrives m_usb;
    GLuint m_background = 0;
    CaneSetup::View m_view;
    fs::path m_folder = "sdmc:/";  // (empty: the choice of the SD card or a USB drive)
    bool m_moved = false;          // the player has browsed (a drive found later no longer moves the screen)
    std::vector<fs::path> m_paths;
    fs::path m_iso;
    // the disc image chosen: its boot file, size, kind, the .iso written out for it (0: none), its languages
    std::string m_bootFile;
    uint64_t m_size = 0, m_temporary = 0;
    std::optional<uint64_t> m_free;
    bool m_chd = false;
    std::vector<InstallLanguage> m_languages;
    Work m_work;
    bool m_boosting = false, m_updating = false, m_done = false;
};
}  // namespace

bool RunInstaller(const InstallJob& job)
{
    bool installed = false;
    {
        Installer installer(job);
        if (!installer.Ok())
        {
            ErrorScreen("The graphics could not start for the installer.");
            return false;
        }
        installed = installer.Run();
    }
    if (!installed) return false;
    // a clean process for the game, where the loader can start the program again
    if (job.restart && RestartSelf()) return false;
    return true;
}
}  // namespace CaneSwitch
