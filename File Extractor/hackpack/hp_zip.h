#pragma once

#include "hp_source.h"
#include "../../Libraries/miniz/miniz.h"
#include <random>

namespace hp {

// Extract only the installer inputs to a private staging folder. Archive paths
// are never used as filesystem paths.
class InstallZip {
public:
    ~InstallZip() {
        std::error_code ec;
        if (!dir.empty()) fs::remove_all(dir, ec);
    }

    fs::path unpack(const fs::path& path, const fs::path& parent) {
        FileSource input(path);
        mz_zip_archive zip{};
        zip.m_pIO_opaque = &input;
        zip.m_pRead = [](void* context, mz_uint64 offset, void* data, size_t size) -> size_t {
            try {
                static_cast<FileSource*>(context)->read(offset, data, size);
                return size;
            } catch (...) {
                return 0;
            }
        };
        if (!mz_zip_reader_init(&zip, input.size(), 0))
            throw std::runtime_error("Cannot read the selected ZIP archive.");
        struct Close {
            mz_zip_archive& zip;
            ~Close() { mz_zip_reader_end(&zip); }
        } close{zip};

        std::random_device random;
        fs::create_directories(parent);
        for (int attempt = 0; attempt < 16 && dir.empty(); ++attempt) {
            fs::path candidate = parent / (".hackpack-zip-" + std::to_string(random()));
            if (fs::create_directory(candidate)) dir = std::move(candidate);
        }
        if (dir.empty()) throw std::runtime_error("Cannot create the Hackpack import folder.");

        uint64_t total = 0;
        unsigned packages = 0;
        bool license = false;
        for (mz_uint i = 0; i < mz_zip_reader_get_num_files(&zip); ++i) {
            mz_zip_archive_file_stat entry{};
            if (!mz_zip_reader_file_stat(&zip, i, &entry) || entry.m_is_directory) continue;
            std::string name(entry.m_filename);
            const size_t slash = name.find_last_of("/\\");
            if (slash != std::string::npos) name.erase(0, slash + 1);
            const std::string folded = lower(name);
            fs::path output;
            if (folded.ends_with(".pkg")) {
                if (packages >= 8) throw std::runtime_error("Choose a ZIP containing only the USA Hackpack packages and license.");
                output = dir / (std::to_string(++packages) + ".pkg");
            } else if (folded == lower(std::string(kFullContent) + ".rap")) {
                if (license || entry.m_uncomp_size != 16)
                    throw std::runtime_error("The ZIP contains a duplicate or invalid full-game license (.rap).");
                license = true;
                output = dir / (std::string(kFullContent) + ".rap");
            } else {
                continue;
            }
            constexpr uint64_t maxBytes = 8ull << 30;
            if (entry.m_uncomp_size > maxBytes - total)
                throw std::runtime_error("The Hackpack ZIP is too large.");
            total += entry.m_uncomp_size;
            std::ofstream file(output, std::ios::binary | std::ios::trunc);
            const auto write = [](void* context, mz_uint64, const void* data, size_t size) -> size_t {
                auto& out = *static_cast<std::ofstream*>(context);
                return out.write(static_cast<const char*>(data), std::streamsize(size)) ? size : 0;
            };
            if (!file || !mz_zip_reader_extract_to_callback(&zip, i, write, &file, 0))
                throw std::runtime_error("Cannot extract Hackpack files from the ZIP. Check the archive and free storage.");
        }
        if (!packages) throw std::runtime_error("The ZIP has no USA Bentley's Hackpack packages (NPUA80882).");
        return dir;
    }

private:
    fs::path dir;
};

} // namespace hp
