#pragma once
#include "l10n.h"
#include "ps2_save.h"
#include "../platform/games.h"
#include "../platform/platform.h"
#include <cmath>
#include <limits>
#include <system_error>
#ifndef _WIN32
#include <fcntl.h>
#endif

namespace cane::save_import {
struct Candidate {
    std::string source;
    int episode = 0, minutes = 0;
    ps2::Bytes bytes;
};

namespace detail {
using namespace ps2;
inline bool regular(const fs::path& file) {
    return fs::is_regular_file(fs::symlink_status(file));
}
inline Bytes load(const fs::path& file, size_t limit = maxInput) {
    check(regular(file));
    const auto size = fs::file_size(file);
    check(size && size <= limit);
    Bytes bytes(static_cast<size_t>(size));
    std::ifstream in(file, std::ios::binary);
    check(bool(in.read(reinterpret_cast<char*>(bytes.data()), std::streamsize(size))) && in.peek() == EOF);
    return bytes;
}

// Sly 1's record (struct GS, Sly1/Sly1-Release/game.h). All four discs write and check it alike: its version and
// size, then the sum of the bytes from the play time on. The game writes a slot with these fields as they stand;
// SafeHouse's runtime puts its own header in front (save.cpp, SaveFileHeader).
namespace sly1 {
inline constexpr size_t record = 0x1a00, time = 0x0c, worlds = 0x10, worldSize = 1100, worldTime = 1092;
inline constexpr size_t currentWorld = 0x19d8, currentLevel = 0x19dc, header = 20;
inline constexpr char magic[] = "PCANESAV";
inline void put(Bytes& out, uint32_t v) {
    for (int i = 0; i < 4; ++i) out.push_back(uint8_t(v >> (8 * i)));
}
inline uint32_t hash(View b) {
    uint32_t h = 2166136261u;
    for (auto c : b) h = (h ^ c) * 16777619u;
    return h;
}
inline bool matches(View b) {
    if (b.size() != record || u32(b, 0) != 0x12 || u32(b, 4) != record) return false;
    uint32_t sum = 0;
    for (auto c : b.subspan(time)) sum += c;
    return u32(b, 8) == sum && u32(b, currentWorld) < 6 && u32(b, currentLevel) < 9;
}
// A slotN.sav of SafeHouse or ProjectCane: the record inside it (the runtime does not keep the sum up to date,
// its own header's hash covers the record instead).
inline View inside(View b) {
    if (b.size() != header + record || std::memcmp(b.data(), magic, 8) != 0) return {};
    const auto version = u32(b, 8);
    const auto payload = b.subspan(header);
    if ((version != 1 && version != 3) || u32(b, 12) != record || u32(b, 16) != hash(payload)) return {};
    return u32(payload, currentWorld) < 6 && u32(payload, currentLevel) < 9 ? payload : View{};
}
inline Bytes slot(View payload) {
    Bytes out(magic, magic + 8);
    put(out, 3);
    put(out, record);
    put(out, hash(payload));
    out.insert(out.end(), payload.begin(), payload.end());
    return out;
}
} // namespace sly1

// Same record stamp as ValidateGameSave in each runtime. This describes
// the game's field layout, not the integrity of an individual save.
struct Layout {
    GameId game;
    uint32_t length, sum;
    size_t size, timeOffset;
    bool matches(View b) const {
        if (game == GameId::Sly1) return sly1::matches(b);
        return b.size() == size && u32(b, size - 8) == length && u32(b, size - 4) == sum;
    }
};
inline Layout target(GameId game, const fs::path& root) {
    if (game == GameId::Sly1) {
        // One layout on every disc: only an installed game is needed.
        check(regular(root / "extraction_manifest.json"));
        return {game, 0, 0, sly1::record, sly1::time};
    }
    check(game == GameId::Sly2 || game == GameId::Sly3);
    const bool two = game == GameId::Sly2;
    const auto data = load(root / "Worlds" / (two ? "Front End" : "dvd_menu") / "World" / "Progress.bin", 2 << 20);
    const auto names = u16(data, 0);
    size_t pos = 2;
    for (unsigned i = 0; i < names; ++i)
        pos += 4 + u16(data, pos + 2);
    const size_t count = u16(data, pos);
    const auto records = part(data, pos + 2, count * 10);
    check(count && pos + 2 + records.size() == data.size());
    uint32_t sum = 0;
    for (auto b : records) sum += b;
    Layout layout{game, u16(records, records.size() - 6), sum, two ? 0x5408u : 0x6808u, two ? 16u : 20u};
    // Unknown table revisions need an explicit field mapping before use.
    check(two ? (layout.length == 20632 && sum == 2582452) : (layout.length == 21764 && sum == 2978085));
    return layout;
}

inline bool played(View b, size_t timeOffset) {
    const auto bits = u32(b, timeOffset);
    float seconds;
    static_assert(sizeof(seconds) == sizeof(bits));
    std::memcpy(&seconds, &bits, sizeof(seconds));
    // Comparing the representation also rejects NaNs and infinities under fast-math.
    return bits && bits < 0x7f800000u && seconds < 1.0e9f;
}
inline bool valid(const Layout& layout, View b) {
    if (!layout.matches(b) || !played(b, layout.timeOffset)) return false;
    return layout.game == GameId::Sly1 || (u32(b, 0) <= 8 && u32(b, 4) <= 8);
}
// What the preview shows as the episode. Sly 1: the furthest world played (0: still in Paris).
inline int episode(const Layout& layout, View b) {
    const int current = int(u32(b, 0));
    if (layout.game == GameId::Sly3) return std::max(0, current - 2);
    if (layout.game != GameId::Sly1) return current;
    int world = 0;
    for (int i = 1; i < 6; ++i)
        if (played(b, sly1::worlds + i * sly1::worldSize + sly1::worldTime)) world = i;
    return world;
}
inline std::string origin(Name folder, Name name) {
    // Never echo arbitrary folder names, user names or console account IDs.
    const auto serial = folder.substr(0, 12);
    Name region = "PS2";
    if (serial.starts_with("BASCUS-")) region = "USA";
    if (serial.starts_with("BESCES-")) region = "PAL";
    if (serial.starts_with("BISCPS-")) region = "JPN";
    if (serial.starts_with("BISK") || serial.starts_with("BKSC")) region = "KOR";
    return std::string(region) + (saveName(name) ? " / " + std::string(name) : "");
}

struct Collector {
    Layout layout;
    std::vector<Candidate> items;
    void operator()(Name folder, Name name, View b) {
        if (layout.game == GameId::Sly1)
            if (const auto record = sly1::inside(b); !record.empty()) {
                if (played(record, sly1::time)) add("SafeHouse", record);
                return;
            }
        if (valid(layout, b)) add(origin(folder, name), b);
    }
    void add(std::string source, View b) {
        auto content = layout.game == GameId::Sly1 ? sly1::slot(b) : Bytes(b.begin(), b.end());
        for (const auto& existing : items)
            if (existing.bytes == content) return;
        check(items.size() < 128);
        const auto bits = u32(b, layout.timeOffset);
        float seconds;
        std::memcpy(&seconds, &bits, sizeof(seconds));
        items.push_back({std::move(source), episode(layout, b), int(seconds / 60), std::move(content)});
    }
};

// A PCSX2 folder card can be passed as a whole, or the user can choose
// a single saveN from its game directory. No recursive walk or link following.
inline void folder(const fs::path& root, Collector& out) {
    unsigned remaining = 4096;
    auto readSlot = [&](const fs::path& p) {
        const auto leaf = lower(utf8(p.filename()));
        if (saveName(leaf) && regular(p) && fs::file_size(p) == out.layout.size)
            out(utf8(p.parent_path().filename()), leaf, load(p, out.layout.size));
    };
    for (const auto& entry : fs::directory_iterator(root)) {
        check(remaining-- > 0);
        const auto& p = entry.path();
        if (fs::is_directory(entry.symlink_status())) {
            for (const auto& child : fs::directory_iterator(p)) {
                check(remaining-- > 0);
                readSlot(child.path());
            }
        } else readSlot(p);
    }
}

// Exclusive create is also the final race check. Never truncate another
// process's save, even if a slot was free when the preview was drawn.
inline void create(const fs::path& path, const Bytes& content) {
#ifdef _WIN32
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    check(file != INVALID_HANDLE_VALUE);
    DWORD written = 0;
    bool ok = WriteFile(file, content.data(), DWORD(content.size()), &written, nullptr) &&
              written == content.size() && FlushFileBuffers(file);
    ok = CloseHandle(file) && ok;
#else
    const int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0600);
    check(fd >= 0);
    bool ok = ::write(fd, content.data(), content.size()) == static_cast<ssize_t>(content.size()) && ::fsync(fd) == 0;
    ok = ::close(fd) == 0 && ok;
#endif
    if (!ok) {
        std::error_code ec;
        fs::remove(path, ec);
        throw Invalid{};
    }
}
} // namespace detail

inline std::vector<Candidate> scan(const fs::path& input, GameId game, const fs::path& dataDir) {
    try {
        detail::Collector out{detail::target(game, dataDir), {}};
        if (fs::is_directory(fs::symlink_status(input))) detail::folder(input, out);
        else {
            const auto leaf = ps2::lower(utf8(input.filename()));
            if (leaf.ends_with(".p2s") || leaf.ends_with(".p2s.backup")) throw ps2::Snapshot{};
            const auto bytes = detail::load(input);
            ps2::scan(bytes, utf8(input.parent_path().filename()), leaf, out);
        }
        return out.items;
    } catch (const ps2::Snapshot&) {
        throw std::runtime_error(tr("Load the snapshot in the emulator and save in the game first."));
    } catch (...) {
        throw std::runtime_error(tr("Cannot read this save or memory card. Check the file and game version."));
    }
}

inline int install(const Candidate& item, GameId game, const fs::path& dataDir, const fs::path& userDir) {
    try {
        const auto layout = detail::target(game, dataDir);
        const bool sly1 = game == GameId::Sly1;
        ps2::check(!userDir.empty() &&
                   (sly1 ? !detail::sly1::inside(item.bytes).empty() : detail::valid(layout, item.bytes)));
        const auto slotPath = [&](int i) {
            return userDir / "Saves" / (sly1 ? "slot" + std::to_string(i) + ".sav" : "save" + std::to_string(i));
        };
        const auto dir = userDir / "Saves";
        fs::create_directories(dir);
        ps2::check(fs::is_directory(fs::symlink_status(dir)));
        int freeSlot = 0;
        for (int i = 1; i <= 30; ++i) {
            const auto path = slotPath(i);
            const auto status = fs::symlink_status(path);
            if (fs::is_regular_file(status) && fs::file_size(path) == item.bytes.size() &&
                detail::load(path, item.bytes.size()) == item.bytes)
                return i;  // Importing the same file twice just shows its existing slot.
            if (!freeSlot && status.type() == fs::file_type::not_found &&
                fs::symlink_status(dir / ("save" + std::to_string(i) + ".mods.json")).type() == fs::file_type::not_found)
                freeSlot = i;
        }
        if (freeSlot) {
            detail::create(slotPath(freeSlot), item.bytes);
            return freeSlot;
        }
    } catch (...) {
        throw std::runtime_error(tr("SafeHouse cannot write to that folder. Choose another one."));
    }
    throw std::runtime_error(tr("No free save slots. All existing saves were kept."));
}
} // namespace cane::save_import
