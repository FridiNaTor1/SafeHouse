#pragma once

// The offsets in a prefab describe expected fields, not arbitrary write locations.
// Check them against the serialized record before translating or remapping anything.
#include <nlohmann/json.hpp>
#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace cane::editor::prefab
{
using Json = nlohmann::json;
using Bytes = std::vector<uint8_t>;
inline constexpr size_t MaxFile = 16 * 1024 * 1024;
inline constexpr size_t MaxMembers = 2048;

inline void check(bool valid, const char *message)
{
    if (!valid) throw std::invalid_argument(message);
}

// The SDK snapshots every entry in prefabs/. Stage elsewhere on the same
// volume, never touching an old file or another writer's temporary files.
template <typename Write>
inline void publish(const std::filesystem::path &destination, bool exclusive, Write write)
{
    namespace fs = std::filesystem;
    const auto folder = destination.parent_path();
    fs::create_directories(folder);
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    struct Stage
    {
        fs::path dir, file;
        bool owned = false;
        ~Stage()
        {
            if (!owned) return;
            std::error_code ec;
            fs::remove(file, ec);
            fs::remove(dir, ec);
        }
    } stage;
    for (int attempt = 0; attempt < 32 && !stage.owned; ++attempt)
    {
        stage.dir = folder.parent_path() / (".prefab-" + std::to_string(stamp) + "-" + std::to_string(attempt));
        stage.file = stage.dir / "content";
        stage.owned = fs::create_directory(stage.dir);
    }
    check(stage.owned, "Cannot stage prefab file.");
    std::ofstream out(stage.file, std::ios::binary);
    check(out && write(out), "Cannot write prefab file.");
    const std::streamoff length = out.tellp();
    out.close();
    check(out && length > 0 && fs::file_size(stage.file) == uintmax_t(length), "Incomplete prefab file.");
#ifdef _WIN32
    const DWORD flags = MOVEFILE_WRITE_THROUGH | (exclusive ? 0 : MOVEFILE_REPLACE_EXISTING);
    if (!MoveFileExW(stage.file.c_str(), destination.c_str(), flags))
        throw std::system_error(int(GetLastError()), std::system_category(), "Cannot publish prefab file");
#else
    if (exclusive) fs::create_hard_link(stage.file, destination);
    else fs::rename(stage.file, destination);
#endif
}

inline Json read(const std::filesystem::path &path)
{
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    const auto size = in.tellg();
    check(size > 0 && size <= std::streamoff(MaxFile), "Missing or oversized prefab (16 MiB maximum).");
    std::string text(size_t(size), ' ');
    in.seekg(0);
    check(bool(in.read(text.data(), size)), "Cannot read prefab.");
    size_t tokens = 0;
    std::vector<std::set<std::string>> keys;
    return Json::parse(text, [&](int depth, Json::parse_event_t event, Json &value) {
        check(depth <= 12 && ++tokens <= 1000000, "Prefab JSON exceeds the structural limit.");
        if (event == Json::parse_event_t::object_start) keys.emplace_back();
        if (event == Json::parse_event_t::key)
            check(keys.back().insert(value.get<std::string>()).second, "Duplicate prefab property.");
        if (event == Json::parse_event_t::object_end) keys.pop_back();
        return true;
    });
}

inline int integer(const Json &value, int lo, int hi)
{
    check(value.is_number_integer() && (!value.is_number_unsigned() || value.get<uint64_t>() <= uint64_t(hi)),
          "Expected an in-range integer in prefab.");
    auto x = value.get<int64_t>();
    check(x >= lo && x <= hi, "Invalid prefab integer or offset.");
    return int(x);
}

inline const std::string &label(const Json &value, size_t maxBytes = 128)
{
    const auto &text = value.get_ref<const std::string &>();
    check(!text.empty() && text.size() <= maxBytes &&
              std::none_of(text.begin(), text.end(), [](unsigned char ch) { return ch < 32 || ch == 127; }),
          "Missing, oversized or invalid prefab name.");
    return text;
}

struct Member
{
    int oid, cid, matrix;
    Bytes data;
    std::map<int, int> records, refs;
    std::map<int, std::pair<int, std::string>> scripts;
};

struct Template
{
    std::string name, source;
    std::array<float, 3> center;
    std::vector<Member> members;
    std::set<int> ids;
};

template <typename T> inline T get(const Bytes &data, size_t offset)
{
    check(offset <= data.size() && data.size() - offset >= sizeof(T), "Truncated prefab record.");
    T x;
    std::memcpy(&x, data.data() + offset, sizeof x);
    return x;
}

inline Bytes unhex(const std::string &hex)
{
    check(hex.size() >= 26 && hex.size() % 2 == 0 && hex.size() <= MaxFile, "Invalid prefab record size.");
    auto digit = [](char ch) {
        if (ch >= '0' && ch <= '9') return ch - '0';
        if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
        if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
        throw std::invalid_argument("Invalid hexadecimal prefab record.");
    };
    Bytes out(hex.size() / 2);
    for (size_t i = 0; i < out.size(); ++i)
        out[i] = uint8_t(16 * digit(hex[2 * i]) + digit(hex[2 * i + 1]));
    return out;
}

inline Template validate(const Json &j, const std::string &game)
{
    check(j.at("format") == "safehouse-prefab" && j.at("game") == game, "Unsupported prefab or wrong game.");
    integer(j.at("version"), 1, 1);
    Template result;
    result.name = label(j.at("name"));
    result.source = label(j.at("from"));
    const auto &center = j.at("center");
    check(center.is_array() && center.size() == 3, "Missing prefab center.");
    for (size_t i = 0; i < 3; ++i)
    {
        check(center[i].is_number(), "Invalid prefab center.");
        result.center[i] = center[i].get<float>();
        check(std::isfinite(result.center[i]), "Non-finite prefab center.");
    }
    const auto &members = j.at("members");
    check(members.is_array() && !members.empty() && members.size() <= MaxMembers, "Expected 1 to 2048 prefab members.");
    size_t refCount = 0;
    for (const auto &entry : members)
    {
        Member &member = result.members.emplace_back();
        label(entry.at("name"), 1024);
        member.oid = integer(entry.at("oid"), 1, INT32_MAX);
        member.cid = integer(entry.at("cid"), 0, INT16_MAX);
        auto &bytes = member.data;
        bytes = unhex(entry.at("record").get_ref<const std::string &>());
        const int size = int(bytes.size());
        const int mode = int8_t(bytes[0]);
        const bool sly3 = game == "Sly 3";
        check(sly3 ? mode >= 0 && mode <= 3 : mode >= -2, "Invalid prefab record mode.");
        if (sly3 && mode == 1) check(bytes[1] <= 128 && bytes[2] <= 128, "Too many native record filters.");
        const int top = 2 + (sly3 ? (mode == 1 ? 3 + bytes[1] * 2 + bytes[2] * 4 : 1) : 1 + std::max(mode, 0) * 2);
        const int body = top + 10;
        check(body <= size && get<int16_t>(bytes, top - 2) == member.cid && get<int32_t>(bytes, top) == member.oid &&
                  get<int32_t>(bytes, top + 6) == size - body,
              "Prefab class, ID or size does not match the record.");
        member.matrix = integer(entry.at("matrix"), body, size - 48);
        for (int i = 0; i < 12; ++i)
            check(std::isfinite(get<float>(bytes, member.matrix + i * 4)), "Non-finite prefab matrix.");
        std::vector<bool> used(size);
        auto reserve = [&](int start, int end) {
            check(start >= 0 && start <= end && end <= size, "Invalid prefab field range.");
            for (int pos = start; pos < end; ++pos)
            {
                check(!used[pos], "Overlapping prefab fields.");
                used[pos] = true;
            }
        };
        reserve(0, body);
        reserve(member.matrix, member.matrix + 48);
        const auto &records = entry.at("records");
        const auto &refs = entry.at("refs");
        const auto &scripts = entry.at("scripts");
        check(records.is_array() && refs.is_array() && scripts.is_array() && result.ids.size() + records.size() <= 32767 &&
                  (refCount += refs.size()) <= 65536 && scripts.size() <= records.size(),
              "Invalid prefab field counts.");
        std::map<int, int> modules;
        for (const auto &field : records)
        {
            const int at = integer(field.at("at"), top, size - 10);
            const int oid = integer(field.at("oid"), 1, INT32_MAX);
            check(get<int32_t>(bytes, at) == oid && result.ids.insert(oid).second, "Duplicate or mismatched prefab record ID.");
            if (at != top)
            {
                reserve(at - 2, at + 10);
                const int length = get<int32_t>(bytes, at + 6);
                check(length >= 0 && length <= size - at - 10, "Invalid nested prefab record length.");
            }
            member.records.emplace(at, oid);
            const int module = get<int16_t>(bytes, at + 4);
            check(module >= -1, "Invalid prefab script module.");
            if (module >= 0) modules.emplace(at + 4, module);
        }
        check(member.records.contains(top), "Missing top-level prefab ID field.");
        for (const auto &field : refs)
        {
            const int at = integer(field.at("at"), body, size - 4);
            const int oid = integer(field.at("oid"), 1, INT32_MAX);
            reserve(at, at + 4);
            check(get<int32_t>(bytes, at) == oid, "Mismatched prefab reference.");
            member.refs.emplace(at, oid);
        }
        for (const auto &script : scripts)
        {
            const int at = integer(script.at("at"), top + 4, size - 6);
            const int id = integer(script.at("module"), 0, INT16_MAX);
            const auto &text = script.at("text").get_ref<const std::string &>();
            check(modules.contains(at) && modules.at(at) == id && !text.empty() && text.find('\0') == std::string::npos,
                  "Missing or mismatched prefab script.");
            modules.erase(at);
            member.scripts.emplace(at, std::make_pair(id, text));
        }
        check(modules.empty(), "Prefab omits a required script module.");
    }
    for (const auto &member : result.members)
        for (const auto &[at, oid] : member.refs)
            check(result.ids.contains(oid), "Unresolved internal prefab reference.");
    return result;
}

// The validated definition is immutable. Every placement maps the same source
// IDs into its own range, including nested records and their internal links.
inline void appendMember(Bytes &objects, const Member &m, const std::map<int, int> &remap)
{
    const size_t offset = objects.size();
    objects.insert(objects.end(), m.data.begin(), m.data.end());
    for (const auto *fields : {&m.records, &m.refs})
        for (const auto &[at, old] : *fields)
        {
            const int32_t oid = remap.at(old);
            std::memcpy(objects.data() + offset + at, &oid, sizeof oid);
        }
}

// The loader reports file offsets. The definition stores member-relative offsets.
inline void validateReferences(const Template &item, const Member &m, size_t offset,
                               const std::set<size_t> &seenRefs)
{
    // Check both directions. An omitted reference would leave the copy linked
    // to the source object. Read the original IDs only at decoded link fields.
    size_t internal = 0;
    for (auto it = seenRefs.lower_bound(offset); it != seenRefs.end() && *it - offset < m.data.size(); ++it)
    {
        const size_t at = *it - offset;
        const int32_t target = get<int32_t>(m.data, at);
        if (!item.ids.contains(target)) continue;
        const auto ref = m.refs.find(int(at));
        check(ref != m.refs.end() && ref->second == target, "Missing internal prefab reference.");
        ++internal;
    }
    check(internal == m.refs.size(), "Bad prefab reference offset.");
}

// Substitute a complete numeric token only once. Quoted/debug strings, comments,
// identifiers and floating point constants are preserved byte for byte.
inline std::string rewriteModule(const std::string &text, const std::map<int, int> &remap)
{
    std::string out;
    int depth = 0;
    bool list = false;
    struct Scope
    {
        std::string op;
        int args = 0;
    };
    std::vector<Scope> scopes;
    for (size_t i = 0; i < text.size();)
    {
        const size_t start = i;
        char c = text[i++];
        if (c == ';')
        {
            while (i < text.size() && text[i] != '\n')
                ++i;
            check(i < text.size(), "Unterminated comment in prefab module.");
        }
        else if (c == '"')
        {
            if (!scopes.empty()) ++scopes.back().args;
            while (i < text.size() && text[i] != '"')
            {
                if (text[i++] == '\\') ++i;
            }
            check(i < text.size(), "Unterminated string in prefab module.");
            ++i;
        }
        else if (c == '(')
        {
            check(++depth <= 128, "Prefab module nesting exceeds the limit.");
            check(depth != 1 || !list, "A prefab script may contain only one module body.");
            if (!scopes.empty()) ++scopes.back().args;
            scopes.emplace_back();
            list = true;
        }
        else if (c == ')')
        {
            check(--depth >= 0, "Invalid closing bracket in prefab module.");
            scopes.pop_back();
        }
        else if (!std::isspace(static_cast<unsigned char>(c)))
        {
            while (i < text.size() && !std::isspace(static_cast<unsigned char>(text[i])) && text[i] != ')' && text[i] != '(' &&
                   text[i] != ';' && text[i] != '"')
                ++i;
            check(!scopes.empty(), "Unexpected token outside prefab module.");
            auto &current = scopes.back();
            if (++current.args == 1) current.op = text.substr(start, i - start);
            int id = 0;
            const auto num = std::from_chars(text.data() + start, text.data() + i, id);
            if (num.ec == std::errc{} && num.ptr == text.data() + i && remap.contains(id))
            {
                const bool direct = current.args == 2 && (current.op == "<find-object>" || current.op == "<find-object-kind-4>");
                const bool names = depth >= 3 && scopes[depth - 2].op == "quote" && scopes[depth - 3].op == "<find-objects-of-names>";
                check(direct || names, "Ambiguous prefab script ID. Use an explicit object lookup.");
                out += std::to_string(remap.at(id));
                continue;
            }
        }
        out.append(text, start, i - start);
    }
    check(list && depth == 0, "Invalid prefab module body.");
    return out;
}
} // namespace cane::editor::prefab
