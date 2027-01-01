#pragma once
// Read-only discovery. The installer still verifies the selected disc executable.
#include "games.h"
#include <atomic>
#include <system_error>

namespace cane::ps4 {
namespace fs = std::filesystem;
struct UsbDisc {
    fs::path path;
    uintmax_t size;
    fs::file_time_type modified;
    DiscIdentity identity;
};

inline DiscIdentity inspectIso(const fs::path& path, uintmax_t size) {
    std::ifstream in(path, std::ios::binary);
    if (!in || size < 17ull * kIsoSector || size % kIsoSector) return {};
    auto reader = discReader(in);
    const auto volume = readIsoVolume(reader);
    if (!volume.valid || volume.blocks < 17 || uint64_t(volume.blocks) * kIsoSector > size) return {};
    for (const auto& file : volume.root)
        if (uint64_t(file.sector) * kIsoSector + file.size > uint64_t(volume.blocks) * kIsoSector) return {};
    auto id = identifyDisc(reader);
    const auto* exe = volume.find(id.bootFile);
    if (id.kind != DiscIdentity::Kind::Supported || !exe || !exe->size) return {};
    return id;
}

// Search each mounted drive independently. A large first drive can't starve a
// second one. A new search never carries candidates over from a removed stick.
inline std::vector<UsbDisc> scanUsb(const std::atomic<bool>& stop, const fs::path& mounts = "/mnt") {
    std::vector<UsbDisc> found;
    for (unsigned port = 0; port < 8 && !stop; ++port) {
        const auto drive = mounts / ("usb" + std::to_string(port));
        std::error_code ec;
        if (!fs::is_directory(fs::symlink_status(drive, ec))) continue;
        size_t entries = 0, images = 0;
        std::vector<fs::path> folders{drive};
        for (int depth = 0; depth <= 2 && !stop && !folders.empty(); ++depth) {
            std::vector<fs::path> next;
            for (const auto& dir : folders) {
                if (stop || entries >= 2500 || images >= 25) break;
                if (!fs::is_directory(fs::symlink_status(dir, ec))) continue;
                fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end;
                for (; !ec && it != end && !stop && entries < 2500 && images < 25; it.increment(ec)) {
                    ++entries;
                    const auto& file = it->path();
                    if (file.filename().empty() || file.filename().native().front() == '.') continue;
                    std::error_code err;
                    const auto status = it->symlink_status(err);
                    if (err) continue;
                    if (fs::is_directory(status)) {
                        if (depth < 2) next.push_back(file);
                        continue;
                    }
                    if (!fs::is_regular_file(status)) continue;
                    auto ext = file.extension().native();
                    for (auto& ch : ext) if (ch >= 'A' && ch <= 'Z') ch += 'a' - 'A';
                    if (ext != fs::path(".iso").native()) continue;
                    const auto bytes = it->file_size(err);
                    if (err || bytes < 64ull * 1024 * 1024) continue;
                    auto id = inspectIso(file, bytes);
                    if (id.kind != DiscIdentity::Kind::Supported) continue;
                    const auto stamp = it->last_write_time(err);
                    if (!err) {
                        found.push_back({file, bytes, stamp, std::move(id)});
                        ++images;
                    }
                }
            }
            folders = std::move(next);
        }
    }
    return found;
}
} // namespace cane::ps4
