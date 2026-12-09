// Sly 4's save files. See save.h and notes/SAVE.md.
#include "save.h"
#include "progress.h"

#include "platform.h"
#include "shadownet/saves.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>

#if !defined(_WIN32)
#include <fcntl.h>
#include <unistd.h>
#endif

namespace cane::sly4::save {
namespace {

namespace fs = std::filesystem;
using json = nlohmann::json;

constexpr char kMagic[8] = {'S', 'L', 'Y', '4', 'S', 'A', 'V', 'E'};
constexpr size_t kHeader = 20;
constexpr uint32_t kMaxBody = 4u << 20;

int g_current = -1;

uint32_t crc32(const std::string& data) {
    static const auto table = [] {
        std::array<uint32_t, 256> t{};
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xedb88320u ^ (c >> 1) : c >> 1;
            t[i] = c;
        }
        return t;
    }();
    uint32_t c = 0xffffffffu;
    for (unsigned char b : data) c = table[(c ^ b) & 0xff] ^ (c >> 8);
    return c ^ 0xffffffffu;
}
void put32(std::string& out, uint32_t v) {
    for (int i = 0; i < 4; ++i) out += char((v >> (8 * i)) & 0xff);
}
uint32_t get32(const std::string& in, size_t at) {
    uint32_t v = 0;
    for (int i = 0; i < 4; ++i) v |= uint32_t(uint8_t(in[at + size_t(i)])) << (8 * i);
    return v;
}
int64_t now() {
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}
bool readAll(const fs::path& f, std::string& out) {
    std::ifstream in(f, std::ios::binary);
    if (!in) return false;
    out.assign(std::istreambuf_iterator<char>(in), {});
    return true;
}
json progressSummary(const progress::State& s) {
    const progress::Completion c = progress::Percentages(s);
    return {{"percent", int(c.game)},    {"coins", s.coins},         {"bottles", int(c.bottles)},
            {"treasures", int(c.treasures)}, {"masks", int(c.masks)}, {"episode", s.episode},
            {"job", s.job},              {"play_time", int64_t(s.playTime)}};
}
int64_t savedAt(const std::string& bytes) {
    if (bytes.size() < kHeader) return 0;
    const json j = json::parse(bytes.begin() + kHeader, bytes.end(), nullptr, false);
    return j.is_object() ? j.value("saved_at", int64_t(0)) : 0;
}

}  // namespace

fs::path SavesDirectory() { return userDirectory() / "Saves"; }

fs::path SlotFile(int slot) {
    char n[16];
    std::snprintf(n, sizeof n, "SAVE_%02d", slot);
    return SavesDirectory() / n / "save.dat";
}

std::string SlotName(int slot) { return shadownet::saves::slotName("sly4", slot); }

// ---------------------------------------------------------------- the format
std::string Encode(const progress::State& state) {
    json body = progress::ToJson(state);
    body["format"] = "safehouse-sly4-save";
    body["version"] = kFormatVersion;
    body["saved_at"] = now();
    const std::string text = body.dump(1);
    std::string out(kMagic, sizeof kMagic);
    put32(out, kFormatVersion);
    put32(out, uint32_t(text.size()));
    put32(out, crc32(text));
    return out + text;
}

bool Decode(const std::string& bytes, progress::State& state, std::string* why) {
    auto fail = [why](const std::string& w) {
        if (why) *why = w;
        return false;
    };
    if (bytes.size() < kHeader || std::memcmp(bytes.data(), kMagic, sizeof kMagic) != 0) return fail("not a Sly 4 save");
    const uint32_t version = get32(bytes, 8), length = get32(bytes, 12), crc = get32(bytes, 16);
    if (version == 0 || version > kFormatVersion) return fail("a save from a newer SafeHouse (format " + std::to_string(version) + ")");
    if (length > kMaxBody || bytes.size() != kHeader + length) return fail("the save is cut short");
    const std::string body = bytes.substr(kHeader);
    if (crc32(body) != crc) return fail("the save is damaged (checksum)");
    const json j = json::parse(body, nullptr, false);
    if (!j.is_object() || j.value("format", "") != "safehouse-sly4-save") return fail("the save's contents are damaged");
    return progress::FromJson(j, state, why);
}

bool ReadSlot(const fs::path& file, progress::State& state, std::string* why) {
    std::string bytes;
    std::string first;
    if (readAll(file, bytes) && Decode(bytes, state, &first)) return true;
    // (the previous save, kept by the last write)
    const fs::path bak = fs::path(file.string() + ".bak");
    if (readAll(bak, bytes) && Decode(bytes, state, nullptr)) {
        std::fprintf(stderr, "save: %s: %s; read its backup\n", utf8(file).c_str(), first.c_str());
        return true;
    }
    if (why) *why = first.empty() ? "cannot read the save" : first;
    return false;
}

bool WriteAtomic(const fs::path& file, const std::string& bytes) {
    std::error_code ec;
    fs::create_directories(file.parent_path(), ec);
    const fs::path tmp = fs::path(file.string() + ".tmp");
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        out.write(bytes.data(), std::streamsize(bytes.size()));
        out.flush();
        if (!out) {
            fs::remove(tmp, ec);
            return false;
        }
    }
#if !defined(_WIN32)
    // (on the disk before the rename makes it the save)
    if (const int fd = ::open(tmp.c_str(), O_RDONLY); fd >= 0) {
        ::fsync(fd);
        ::close(fd);
    }
#endif
    if (fs::exists(file, ec)) fs::copy_file(file, fs::path(file.string() + ".bak"), fs::copy_options::overwrite_existing, ec);
    fs::rename(tmp, file, ec);
    if (ec) {
        fs::remove(tmp, ec);
        return false;
    }
    return true;
}

std::string Summary(const progress::State& state, const gui::StringTable& strings) {
    const progress::Completion c = progress::Percentages(state);
    return progress::Title(state, strings) + ", " + std::to_string(int(c.game)) + "%, " + std::to_string(state.coins) + " coins";
}

// ---------------------------------------------------------------- slots
std::vector<SlotInfo> Slots(const gui::StringTable& strings) {
    std::vector<SlotInfo> out;
    for (int i = 0; i < kSlots; ++i) {
        const fs::path f = SlotFile(i);
        std::error_code ec;
        if (!fs::is_regular_file(f, ec)) continue;
        SlotInfo s;
        s.slot = i;
        s.file = f;
        s.modified = shadownet::saves::unixTime(fs::last_write_time(f, ec));
        progress::State state;
        std::string bytes;
        std::string why;
        if (!ReadSlot(f, state, &why)) {
            std::fprintf(stderr, "save: %s: %s\n", utf8(f).c_str(), why.c_str());
        } else {
            s.readable = true;
            s.title = progress::Title(state, strings);
            s.details = progress::Details(state, strings);
            s.percent = int(progress::Percentages(state).game);
            s.coins = state.coins;
            s.playTime = state.playTime;
            if (readAll(f, bytes))
                if (const int64_t at = savedAt(bytes)) s.modified = at;
        }
        out.push_back(std::move(s));
    }
    std::stable_sort(out.begin(), out.end(), [](const SlotInfo& a, const SlotInfo& b) { return a.modified > b.modified; });
    return out;
}

int FreeSlot() {
    for (int i = 0; i < kSlots; ++i) {
        std::error_code ec;
        if (!fs::exists(SlotFile(i).parent_path(), ec)) return i;
    }
    return -1;
}

int OldestSlot() {
    int oldest = -1;
    int64_t when = 0;
    for (int i = 0; i < kSlots; ++i) {
        std::error_code ec;
        const fs::path f = SlotFile(i);
        if (!fs::is_regular_file(f, ec)) continue;
        std::string bytes;
        int64_t at = readAll(f, bytes) ? savedAt(bytes) : 0;
        if (!at) at = shadownet::saves::unixTime(fs::last_write_time(f, ec));
        if (oldest < 0 || at < when) oldest = i, when = at;
    }
    return oldest;
}

int CurrentSlot() { return g_current; }

bool Create(int slot, const gui::StringTable& strings) {
    if (slot < 0 || slot >= kSlots) return false;
    progress::NewGame();
    g_current = slot;
    // (overwriting a save: its backup and summary belong to the old game)
    std::error_code ec;
    fs::remove(fs::path(SlotFile(slot).string() + ".bak"), ec);
    return Store(strings, "new game");
}

bool Load(int slot, std::string* why) {
    progress::State state;
    if (slot < 0 || slot >= kSlots || !ReadSlot(SlotFile(slot), state, why)) return false;
    progress::Set(std::move(state));
    g_current = slot;
    return true;
}

bool Store(const gui::StringTable& strings, const char* reason) {
    if (g_current < 0 || !progress::Loaded()) return false;
    progress::State& s = progress::Current();
    ++s.saves;
    const fs::path f = SlotFile(g_current);
    if (!WriteAtomic(f, Encode(s))) {
        std::fprintf(stderr, "save: cannot write %s (%s)\n", utf8(f).c_str(), reason);
        return false;
    }
    shadownet::saves::writeSide(f, Summary(s, strings), progressSummary(s), now());
    progress::ClearDirty();
    return true;
}

bool Delete(int slot) {
    if (slot < 0 || slot >= kSlots) return false;
    const fs::path dir = SlotFile(slot).parent_path();
    std::error_code ec;
    fs::remove_all(dir, ec);
    if (slot == g_current) g_current = -1;
    return !ec && !fs::exists(dir, ec);
}

void Forget() {
    g_current = -1;
    progress::Clear();
}

bool SelfTest(const fs::path& scratch, std::string* why) {
    auto fail = [why](const std::string& w) {
        if (why) *why = w;
        return false;
    };
    progress::NewGame();
    progress::State a = progress::Current();
    a.coins = 1234, a.goal = "autosave warning", a.playTime = 61.5;
    a.notifyFlags.insert("AutosaveWarning");
    if (!a.episodes.empty()) a.episodes.begin()->second.bottles = 0x5;
    const std::string bytes = Encode(a);
    progress::State b;
    std::string w;
    if (!Decode(bytes, b, &w)) return fail("round trip: " + w);
    if (progress::ToJson(a) != progress::ToJson(b)) return fail("round trip: the state differs");
    std::string bad = bytes;
    bad[bad.size() - 3] ^= 0x20;
    if (Decode(bad, b, nullptr)) return fail("a damaged body was accepted");
    std::error_code ec;
    fs::create_directories(scratch, ec);
    const fs::path f = scratch / "save.dat";
    fs::remove(f, ec), fs::remove(fs::path(f.string() + ".bak"), ec);
    if (!WriteAtomic(f, bytes) || !WriteAtomic(f, Encode(b))) return fail("cannot write " + utf8(f));
    {
        std::ofstream out(f, std::ios::binary | std::ios::trunc);
        out << "damaged";
    }
    progress::State c;
    if (!ReadSlot(f, c, &w)) return fail("the .bak fallback: " + w);
    if (c.coins != 1234) return fail("the .bak fallback read the wrong save");
    progress::Clear();
    return true;
}

}  // namespace cane::sly4::save
