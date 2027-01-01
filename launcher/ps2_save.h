#pragma once
// Read-only game saves. No console profile, executable code, emulator snapshots or
// files named by the input are ever installed. See docs/SAVE-IMPORT.md.
#include <miniz.h>
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace cane::save_import::ps2 {
using View = std::span<const uint8_t>;
using Bytes = std::vector<uint8_t>;
using Name = std::string_view;

struct Invalid {};
struct Snapshot {};
inline void check(bool ok) {
    if (!ok) throw Invalid{};
}
inline View part(View data, size_t pos, size_t size) {
    check(pos <= data.size() && size <= data.size() - pos);
    return data.subspan(pos, size);
}
inline uint16_t u16(View data, size_t pos) {
    auto p = part(data, pos, 2);
    return p[0] | (uint16_t(p[1]) << 8);
}
inline uint32_t u32(View data, size_t pos) {
    return u16(data, pos) | (uint32_t(u16(data, pos + 2)) << 16);
}
inline Name nameAt(View data, size_t pos) {
    auto p = part(data, pos, 32);
    Name s(reinterpret_cast<const char*>(p.data()), p.size());
    return s.substr(0, s.find('\0'));
}
inline bool saveName(Name name) {
    return name.size() > 4 && name.size() <= 6 && name.starts_with("save") &&
           name.find_first_not_of("0123456789", 4) == Name::npos;
}
inline bool directory(View entry) { return (u16(entry, 0) & 0x8030) == 0x8020; }
inline bool file(View entry) { return (u16(entry, 0) & 0x8030) == 0x8010; }
// The slot records: Sly 1 (0x1A00), Sly 2 (0x5408), Sly 3 (0x6808).
inline bool saveSize(size_t n) { return n == 0x1a00 || n == 0x5408 || n == 0x6808; }

// PS2 memory card (PCSX2, .VM2, VMC*.card). File clusters are relative
// to the allocation area. The indirect FAT and FAT use absolute clusters.
// Preserve the chain order, even when the save is fragmented.
class Card {
    View image;
    size_t stride = 0;
    uint32_t clusters = 0, first = 0, count = 0;
    std::vector<bool> used;

    View page(uint32_t c, unsigned half = 0) const {
        check(c < clusters && half < 2);
        return part(image, (size_t(c) * 2 + half) * stride, 512);
    }
    uint32_t word(uint32_t cluster, uint32_t i) const {
        check(cluster < first && i < 256);
        return u32(page(cluster, i / 128), (i % 128) * 4);
    }
    uint32_t next(uint32_t c) const {
        const auto indirect = u32(image, 0x50 + 4 * (c / 65536));
        const auto fat = word(indirect, (c / 256) % 256);
        return word(fat, c % 256);
    }
    Bytes read(uint32_t c, size_t length) {
        check(length > 0 && length <= 2048 * 512);
        Bytes out;
        out.reserve(length);
        // A damaged chain can lead into another file's clusters: it gives back what it took.
        struct Taken {
            std::vector<bool>& used;
            std::vector<uint32_t> clusters;
            bool kept = false;
            ~Taken() {
                if (!kept)
                    for (const auto cluster : clusters) used[cluster] = false;
            }
        } taken{used, {}};
        for (;;) {
            check(c < count && !used[c]);
            used[c] = true;
            taken.clusters.push_back(c);
            for (unsigned p = 0; p < 2 && out.size() < length; ++p) {
                auto src = page(first + c, p);
                out.insert(out.end(), src.data(), src.data() + std::min(size_t(512), length - out.size()));
            }
            const auto link = next(c);
            if (out.size() == length) {
                check(link == 0xffffffffu);
                taken.kept = true;
                return out;
            }
            check((link & 0x80000000u) && link != 0xffffffffu);
            c = link & 0x7fffffffu;
        }
    }
    Bytes entries(uint32_t start, uint32_t n) {
        check(n >= 2 && n <= 2048);
        auto data = read(start, size_t(n) * 512);
        check(directory(data) && nameAt(data, 64) == "." && nameAt(data, 512 + 64) == "..");
        return data;
    }
public:
    explicit Card(View data) : image(data) {
        check(u16(image, 0x28) == 512 && u16(image, 0x2a) == 2);
        clusters = u32(image, 0x30);
        first = u32(image, 0x34);
        count = u32(image, 0x38);
        check(clusters && clusters <= 65536 && first > 1 && first < clusters && count && count <= clusters - first);
        stride = image.size() == size_t(clusters) * 1024 ? 512 : 528;
        check(image.size() == size_t(clusters) * 2 * stride);
        used.resize(count);
    }
    template<class Receive> void scan(Receive& receive) {
        const auto root = u32(image, 0x3c);
        check(root < count);
        const auto dirs = entries(root, u32(page(first + root), 4));
        // A damaged file or folder, also another game's, does not take the good saves beside it away.
        bool damaged = false, any = false;
        const auto tryRead = [&](uint32_t start, uint32_t n, bool folder) -> Bytes {
            try {
                return folder ? entries(start, n) : read(start, n);
            } catch (const Invalid&) {
                damaged = true;
                return {};
            }
        };
        for (size_t pos = 1024; pos < dirs.size(); pos += 512) {
            auto d = part(dirs, pos, 512);
            if (!directory(d)) continue;
            const auto folder = nameAt(d, 64);
            const auto files = tryRead(u32(d, 16), u32(d, 4), true);
            for (size_t at = 1024; at < files.size(); at += 512) {
                auto f = part(files, at, 512);
                if (!file(f) || !saveName(nameAt(f, 64)) || !saveSize(u32(f, 4))) continue;
                const auto bytes = tryRead(u32(f, 16), u32(f, 4), false);
                if (bytes.empty()) continue;
                any = true;
                receive(folder, nameAt(f, 64), bytes);
            }
        }
        check(any || !damaged);
    }
};

// EMS / uLaunchELF export. Each payload has its own 1024-byte alignment.
template<class Receive> void psu(View data, Receive& receive) {
    check(directory(data) && directory(part(data, 512, 512)) && directory(part(data, 1024, 512)));
    check(nameAt(data, 512 + 64) == "." && nameAt(data, 1024 + 64) == "..");
    const auto n = u32(data, 4);
    check(n >= 2 && n <= 2048);
    size_t pos = 1536;
    for (uint32_t i = 2; i < n; ++i) {
        // Some exporters pad even when the previous payload was aligned.
        if (i > 2 && pos + 1024 <= data.size() &&
            std::all_of(data.data() + pos, data.data() + pos + 1024, [](uint8_t b) { return b == 0; }))
            pos += 1024;
        auto f = part(data, pos, 512);
        check(file(f));
        pos += 512;
        const auto size = u32(f, 4);
        const auto payload = part(data, pos, size);
        if (saveName(nameAt(f, 64))) receive(nameAt(data, 64), nameAt(f, 64), payload);
        pos += (size_t(size) + 1023) / 1024 * 1024;
    }
    check(pos == data.size() || (pos + 1024 == data.size() &&
          std::all_of(data.data() + pos, data.data() + data.size(), [](uint8_t b) { return !b; })));
}

// A PS3 .PSV export of a PS2 memory-card directory, not an HD Collection save.
template<class Receive> void psv(View data, Receive& receive) {
    check(u32(data, 0x38) == 0x2c && u32(data, 0x3c) == 2);
    const auto n = u32(data, 0x64);
    check(n && n <= 2048);
    size_t end = 0xa0 + size_t(n) * 60;
    check(end <= data.size());
    for (size_t pos = 0xa0; pos < end; pos += 60) {
        const auto start = u32(data, pos + 56);
        check(start >= end);
        const auto payload = part(data, start, u32(data, pos + 16));
        const auto name = nameAt(data, pos + 24);
        if (saveName(name)) receive(nameAt(data, 0x80), name, payload);
    }
}

inline constexpr size_t maxInput = 80u * 1024 * 1024;
inline constexpr Name cardMagic = "Sony PS2 Memory Card Format ";
template<class Receive> void single(View data, Name folder, Name name, Receive& receive) {
    if (data.size() >= cardMagic.size() && std::memcmp(data.data(), cardMagic.data(), cardMagic.size()) == 0)
        Card(data).scan(receive);
    else if (data.size() >= 4 && u32(data, 0) == 0x50535600)
        psv(data, receive);
    else if (data.size() >= 1536 && directory(data) && nameAt(data, 512 + 64) == ".")
        psu(data, receive);
    else if (saveSize(data.size()) || data.size() == 0x1a14)  // (0x1a14: a slotN.sav of SafeHouse's Sly 1)
        receive(folder, name, data);
}

inline bool safeName(Name name) {
    if (name.empty() || name.front() == '/' || name.find_first_of("\\:") != Name::npos) return false;
    while (!name.empty()) {
        auto sep = name.find('/');
        const auto item = name.substr(0, sep);
        if (item.empty() || item == "." || item == "..") return false;
        if (sep == Name::npos) return true;
        name.remove_prefix(sep + 1);
    }
    return true;
}
inline std::string lower(Name name) {
    std::string result(name);
    for (char& c : result) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    return result;
}
struct Zip {
    mz_zip_archive archive{};
    ~Zip() { if (archive.m_pState) mz_zip_reader_end(&archive); }
};

// Only one level of ZIP. Extract just bounded candidate members into memory,
// never names, file modes, metadata or directory trees to the local disk.
template<class Receive> void scan(View data, Name folder, Name name, Receive& receive) {
    if (data.size() < 4 || u32(data, 0) != 0x04034b50) {
        single(data, folder, name, receive);
        return;
    }
    Zip z;
    auto* zip = &z.archive;
    check(data.size() <= maxInput && mz_zip_reader_init_mem(zip, data.data(), data.size(), 0));
    const auto files = mz_zip_reader_get_num_files(zip);
    check(files > 0 && files <= 4096);
    uint64_t remaining = 144u * 1024 * 1024;
    for (mz_uint i = 0; i < files; ++i) {
        mz_zip_archive_file_stat stat{};
        check(mz_zip_reader_file_stat(zip, i, &stat));
        const Name path(stat.m_filename);
        check(safeName(path) && path.size() + 1 == mz_zip_reader_get_filename(zip, i, nullptr, 0));
        if (stat.m_is_directory) continue;
        const auto sep = path.rfind('/');
        const auto parent = sep == Name::npos ? Name{} : path.substr(0, sep);
        const auto leaf = lower(path.substr(sep + 1));
        if (leaf == "pcsx2 savestate version.id" || leaf == "pcsx2 internal structures.dat" || leaf == "eememory.bin")
            throw Snapshot{};
        if (!saveName(leaf) && !leaf.ends_with(".card") && !leaf.ends_with(".ps2") && !leaf.ends_with(".psu") &&
            !leaf.ends_with(".psv") && !leaf.ends_with(".mcd") && !leaf.ends_with(".vm2") &&
            !leaf.ends_with(".mc2") && !leaf.ends_with(".bin") && !leaf.ends_with(".sav")) continue;
        check(!stat.m_is_encrypted && stat.m_uncomp_size <= maxInput && stat.m_uncomp_size <= remaining);
        remaining -= stat.m_uncomp_size;
        if (!stat.m_uncomp_size) continue;
        Bytes bytes(static_cast<size_t>(stat.m_uncomp_size));
        check(mz_zip_reader_extract_to_mem(zip, i, bytes.data(), bytes.size(), 0));
        single(bytes, parent.substr(parent.rfind('/') + 1), leaf, receive);
    }
}
} // namespace cane::save_import::ps2
