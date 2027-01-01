// See disc_image.h.
#include "disc_image.h"

#include <libchdr/chd.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <mutex>
#include <vector>

namespace cane {
namespace {
namespace fs = std::filesystem;

constexpr uint32_t kCdFrame = 2448;   // a CHD's CD frame: the 2352-byte sector and 96 bytes of subcode

#ifndef __SWITCH__
FILE* OpenBinary(const fs::path& file) {
#ifdef _WIN32
    return _wfopen(file.c_str(), L"rb");
#else
    return std::fopen(file.c_str(), "rb");
#endif
}
#endif

class IsoImage final : public DiscImage {
public:
    explicit IsoImage(const fs::path& file) : m_in(file, std::ios::binary) {
        std::error_code ec;
        m_size = fs::file_size(file, ec);
    }
    bool opened() const { return m_in.is_open(); }
    uint64_t size() const override { return m_size; }
    bool read(uint64_t offset, void* data, size_t size) override {
        return offset <= m_size && size <= m_size - offset && readAt(m_in, offset, data, size);
    }

private:
    std::ifstream m_in;
    uint64_t m_size = 0;
};

// An .iso in parts (imageParts): one stream over them, in order.
class PartsImage final : public DiscImage {
public:
    explicit PartsImage(const std::vector<fs::path>& paths) {
        for (const fs::path& path : paths) {
            std::error_code ec;
            Part part{std::ifstream(path, std::ios::binary), m_size, fs::file_size(path, ec)};
            if (!part.in.is_open() || ec) {
                m_parts.clear();
                return;
            }
            m_size += part.size;
            m_parts.push_back(std::move(part));
        }
    }
    bool opened() const { return !m_parts.empty(); }
    uint64_t size() const override { return m_size; }
#ifdef __WIIU__
    // The Wii U: reads through a cache of 64 KB blocks (the 32 last used, 2 MB). The game reads the disc in small
    // pieces while it plays (streamed sound), and each became an SD card read of its own (a seek drops the stream's
    // buffer): the console's game thread waited on them about an eighth of the time.
    bool read(uint64_t offset, void* data, size_t size) override {
        if (offset > m_size || size > m_size - offset) return false;
        std::lock_guard<std::mutex> lock(m_cacheLock);
        auto* out = static_cast<char*>(data);
        while (size) {
            const uint64_t block = offset / kBlock;
            const size_t within = size_t(offset % kBlock);
            const size_t n = std::min(size, size_t(kBlock) - within);
            const char* p = cachedBlock(block);
            if (!p) return false;
            std::memcpy(out, p + within, n);
            out += n;
            offset += n;
            size -= n;
        }
        return true;
    }
private:
    static constexpr uint64_t kBlock = 64 * 1024;
    static constexpr int kcBlocks = 32;
    struct Block {
        uint64_t index = ~0ull;
        uint64_t used = 0;
        std::vector<char> data;
    };
    const char* cachedBlock(uint64_t index) {
        Block* victim = &m_blocks[0];
        for (Block& b : m_blocks) {
            if (b.index == index) {
                b.used = ++m_clock;
                return b.data.data();
            }
            if (b.used < victim->used) victim = &b;
        }
        victim->data.resize(size_t(kBlock));
        const uint64_t start = index * kBlock;
        const size_t n = size_t(std::min<uint64_t>(kBlock, m_size - start));
        victim->index = ~0ull;
        if (!readUncached(start, victim->data.data(), n)) return nullptr;
        victim->index = index;
        victim->used = ++m_clock;
        return victim->data.data();
    }
    Block m_blocks[kcBlocks];
    uint64_t m_clock = 0;
    std::mutex m_cacheLock;
public:
#endif
    bool readUncached(uint64_t offset, void* data, size_t size) {
        if (offset > m_size || size > m_size - offset) return false;
        auto* out = static_cast<char*>(data);
        for (Part& part : m_parts) {
            if (!size) break;
            if (offset >= part.start + part.size) continue;
            const uint64_t within = offset - part.start;
            const size_t n = size_t(std::min<uint64_t>(size, part.size - within));
            if (!readAt(part.in, within, out, n)) return false;
            out += n;
            offset += n;
            size -= n;
        }
        return size == 0;
    }
#ifndef __WIIU__
    bool read(uint64_t offset, void* data, size_t size) override { return readUncached(offset, data, size); }
#endif

private:
    struct Part {
        std::ifstream in;
        uint64_t start = 0, size = 0;
    };
    std::vector<Part> m_parts;
    uint64_t m_size = 0;
};

#ifdef __SWITCH__
// libchdr seeks before every compressed hunk. Coalesce consecutive reads into larger SD
// transfers, keeping the compressed byte cache independent of the decoded hunk cache.
struct ChdInput {
    explicit ChdInput(const fs::path& path) : file(path), buffer(256u << 10) {}
    IsoImage file;
    std::vector<uint8_t> buffer;
    uint64_t pos = 0, begin = 0, end = 0;

    size_t read(void* dst, size_t bytes) {
        size_t done = 0;
        while (done < bytes && pos < file.size()) {
            if (pos < begin || pos >= end) {
                // A random lookup (e.g. a header) may need only a few bytes.
                const size_t window = pos == end ? buffer.size() : 16u << 10;
                const size_t n = size_t(std::min<uint64_t>(window, file.size() - pos));
                begin = end = pos;
                if (!file.read(pos, buffer.data(), n)) break;
                end += n;
            }
            const size_t n = std::min(bytes - done, size_t(end - pos));
            std::memcpy(static_cast<uint8_t*>(dst) + done, buffer.data() + (pos - begin), n);
            pos += n;
            done += n;
        }
        return done;
    }
};

const core_file_callbacks chdCallbacks = {
    [](void* p) { return static_cast<ChdInput*>(p)->file.size(); },
    [](void* dst, size_t size, size_t count, void* p) -> size_t {
        if (!size || count > SIZE_MAX / size) return 0;
        return static_cast<ChdInput*>(p)->read(dst, size * count) / size;
    },
    [](void*) { return 0; }, // owned by ChdImage
    [](void* p, int64_t offset, int whence) {
        auto& in = *static_cast<ChdInput*>(p);
        if (whence != SEEK_SET && whence != SEEK_CUR && whence != SEEK_END) return -1;
        const uint64_t base = whence == SEEK_SET ? 0 : whence == SEEK_CUR ? in.pos : in.file.size();
        if (offset < 0) {
            const uint64_t back = uint64_t(-(offset + 1)) + 1;
            if (back > base) return -1;
            in.pos = base - back;
        } else {
            if (uint64_t(offset) > in.file.size() - base) return -1;
            in.pos = base + uint64_t(offset);
        }
        return 0;
    }
};
#endif

// A CHD's disc: a DVD (2048-byte units), or a CD's data track (its frames' sectors from where their mode puts the
// user data: 0 for MODE1/2048, 16 for raw MODE1, 24 for raw MODE2 form 1).
class ChdImage final : public DiscImage {
public:
    ~ChdImage() override {
        if (m_chd) chd_close(m_chd);
#ifndef __SWITCH__
        if (m_file) std::fclose(m_file);
#endif
    }
    std::string open(const fs::path& file) {
#ifdef __SWITCH__
        m_input = std::make_unique<ChdInput>(file);
        if (!m_input->file.opened()) return "That CHD file cannot be opened.";
        const chd_error error = chd_open_core_file_callbacks(&chdCallbacks, m_input.get(), CHD_OPEN_READ, nullptr, &m_chd);
#else
        m_file = OpenBinary(file);
        if (!m_file) return "That CHD file cannot be opened.";
        const chd_error error = chd_open_file(m_file, CHD_OPEN_READ, nullptr, &m_chd);
#endif
        if (error != CHDERR_NONE) {
            m_chd = nullptr;
            if (error == CHDERR_REQUIRES_PARENT) return "That CHD needs its parent CHD: convert the disc to a CHD of its own.";
            return std::string("That CHD file cannot be read (") + chd_error_string(error) + ").";
        }
        const chd_header* header = chd_get_header(m_chd);
        m_hunkBytes = header->hunkbytes;
        m_unitBytes = header->unitbytes;
        if (m_hunkBytes == 0 || m_unitBytes == 0 || m_hunkBytes % m_unitBytes) return "That CHD's layout is not supported.";
        m_hunk.resize(m_hunkBytes);
        if (m_unitBytes == kIsoSector) {
            m_size = header->logicalbytes / kIsoSector * kIsoSector;
            return {};
        }
        if (m_unitBytes != kCdFrame) return "That CHD is not a CD or DVD image.";
        uint8_t pvd[88];
        for (const uint32_t offset : {0u, 16u, 24u}) {
            if (!Unit(16, offset, pvd, sizeof(pvd)) || std::memcmp(pvd, "\x01" "CD001" "\x01", 7) != 0) continue;
            m_sectorOffset = offset;
            // (the track ends with the volume: its frames are padded to a multiple of 4, other tracks may follow)
            const uint64_t blocks = le32(pvd + 80);
            m_size = std::min<uint64_t>(header->unitcount, blocks ? blocks : header->unitcount) * kIsoSector;
            return {};
        }
        return "That CHD holds no PlayStation 2 data track.";
    }
    uint64_t size() const override { return m_size; }
    bool read(uint64_t offset, void* data, size_t size) override {
        if (offset > m_size || size > m_size - offset) return false;
        auto* out = static_cast<uint8_t*>(data);
        while (size) {
            const uint32_t within = uint32_t(offset % kIsoSector);
            // DVD units are contiguous within a hunk. CD frames have a header and padding.
            const size_t available = m_unitBytes == kIsoSector ? m_hunkBytes - offset % m_hunkBytes : kIsoSector - within;
            const size_t n = std::min(size, available);
            if (!Unit(offset / kIsoSector, m_sectorOffset + within, out, n)) return false;
            out += n;
            offset += n;
            size -= n;
        }
        return true;
    }

private:
    // Read up to the end of the hunk containing this unit.
    bool Unit(uint64_t unit, uint32_t offset, void* data, size_t size) {
        const uint64_t byte = unit * m_unitBytes + offset;
        const uint64_t hunk = byte / m_hunkBytes;
        const uint32_t within = uint32_t(byte % m_hunkBytes);
        if (hunk >= chd_get_header(m_chd)->totalhunks || within + size > m_hunkBytes) return false;
        if (hunk != m_cached) {
            m_cached = ~uint64_t(0);
            if (chd_read(m_chd, uint32_t(hunk), m_hunk.data()) != CHDERR_NONE) return false;
            m_cached = hunk;
        }
        std::memcpy(data, m_hunk.data() + within, size);
        return true;
    }

#ifdef __SWITCH__
    std::unique_ptr<ChdInput> m_input;
#else
    FILE* m_file = nullptr;
#endif
    chd_file* m_chd = nullptr;
    uint32_t m_hunkBytes = 0, m_unitBytes = 0, m_sectorOffset = 0;
    uint64_t m_size = 0, m_cached = ~uint64_t(0);
    std::vector<uint8_t> m_hunk;
};
}  // namespace

bool chdFile(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    char magic[8] = {};
    return in.read(magic, sizeof(magic)) && std::memcmp(magic, "MComprHD", sizeof(magic)) == 0;
}

std::vector<fs::path> imageParts(const fs::path& path) {
    std::error_code ec;
    std::vector<fs::path> parts;
    auto numbered = [&](const fs::path& stem, int first, int width) {
        char number[16];
        for (int i = first;; ++i) {
            std::snprintf(number, sizeof(number), "%0*d", width, i);
            fs::path part = stem;
            part += number;
            if (!fs::is_regular_file(part, ec)) break;
            parts.push_back(part);
        }
    };
    if (fs::is_directory(path, ec)) {
        numbered(path / "", 0, 2);
        return parts;
    }
    // name.iso.NNN: the first part only (from .0, or from .1 when there is no .0), and at least two
    const std::string extension = path.extension().string();
    const std::string digits = extension.size() > 1 ? extension.substr(1) : std::string();
    if (digits.empty() || digits.size() > 3 || !std::all_of(digits.begin(), digits.end(), [](char c) { return c >= '0' && c <= '9'; }))
        return {};
    const int first = std::stoi(digits);
    fs::path stem = path;
    stem.replace_extension();
    stem += ".";
    if (first == 1) {
        fs::path zero = stem;
        zero += std::string(digits.size(), '0');
        if (fs::exists(zero, ec)) return {};
    } else if (first != 0) {
        return {};
    }
    numbered(stem, first, int(digits.size()));
    return parts.size() >= 2 ? parts : std::vector<fs::path>{};
}

std::unique_ptr<DiscImage> DiscImage::open(const fs::path& file, std::string* error) {
    if (const std::vector<fs::path> parts = imageParts(file); !parts.empty()) {
        auto split = std::make_unique<PartsImage>(parts);
        if (split->opened()) return split;
        if (error) *error = "The parts of that disc image cannot be opened.";
        return nullptr;
    }
    if (chdFile(file)) {
        auto chd = std::make_unique<ChdImage>();
        std::string why = chd->open(file);
        if (why.empty()) return chd;
        if (error) *error = why;
        return nullptr;
    }
    auto iso = std::make_unique<IsoImage>(file);
    if (iso->opened()) return iso;
    if (error) *error = "That disc image cannot be opened.";
    return nullptr;
}

DiscIdentity identifyDiscImage(const fs::path& file) {
    const std::unique_ptr<DiscImage> image = DiscImage::open(file);
    return image ? identifyDisc(image->reader()) : DiscIdentity{};
}

std::string writeImageAsIso(const fs::path& source, const fs::path& iso, const std::function<bool(uint64_t, uint64_t)>& progress) {
    std::string error;
    const std::unique_ptr<DiscImage> image = DiscImage::open(source, &error);
    if (!image) return error;
    const std::string unreadable = chdFile(source) ? "That CHD file is damaged: part of it does not decompress."
                                                   : "Part of that disc image cannot be read.";
    const uint64_t total = image->size();
    {
        std::ofstream out(iso, std::ios::binary | std::ios::trunc);
        if (!out) return "The decompressed disc image cannot be created.";
        std::vector<char> buffer(1u << 20);
        for (uint64_t done = 0; done < total && error.empty();) {
            const size_t n = size_t(std::min<uint64_t>(buffer.size(), total - done));
            if (!image->read(done, buffer.data(), n)) error = unreadable;
            else if (!out.write(buffer.data(), std::streamsize(n))) error = "The disc image could not be written (is the drive full?).";
            else {
                done += n;
                if (progress && !progress(done, total)) error = "cancelled";
            }
        }
        out.close();
        if (error.empty() && !out) error = "The disc image could not be written (is the drive full?).";
    }
    if (!error.empty()) {
        std::error_code ec;
        fs::remove(iso, ec);
    }
    return error;
}
}  // namespace cane
