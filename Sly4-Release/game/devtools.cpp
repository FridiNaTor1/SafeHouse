// Developer tools (not part of the game): --dump-xmb MEMBER prints an installed XMB document (or every XMB resource of a
// cooked level) as text, the element and attribute names from the shared dictionary (unknown ones as h_xxxxxxxx); a
// .str member (GUI/Strings_English.str) prints its strings as "h_<key hash> text" (the GUI's "$h_xxxxxxxx" names).
#include "data.h"

#include "cooked.h"
#include "scene.h"
#include "hackpack/hp_xmb.h"
#include "string_table.h"

#include <cctype>
#include <cstdio>
#include <cstring>
#include <functional>
#include <iostream>

namespace cane::sly4 {

// --list-members TEXT: the archive members whose path has TEXT (any case; "" lists all), one per line with its size
int Dev_ListMembers(const Assets& archive, const std::string& text) {
    auto lower = [](std::string s) {
        for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
        return s;
    };
    const std::string want = lower(text);
    std::vector<std::pair<std::string, uint64_t>> members;
    archive.pack().ForEachFile([&](const std::string& name, const ape::InstallPack::File& file) {
        if (lower(name).find(want) != std::string::npos) members.emplace_back(name, file.originalSize);
    });
    std::sort(members.begin(), members.end());
    for (const auto& [name, size] : members) std::printf("%s %llu\n", name.c_str(), static_cast<unsigned long long>(size));
    return 0;
}

int Dev_DumpXmb(const Assets& archive, const std::string& member) {
    const auto* file = archive.pack().Find(member);
    if (!file) return std::fprintf(stderr, "no such archive member: %s\n", member.c_str()), 1;
    if (file->kind == 1) {   // a cooked level: its XMB resources (decoded to the original form)
        const auto cooked = readCookedLevel(archive, member);
        for (const hp::CookedResource& r : cooked.resources)
            if (r.data.size() >= 4 && (std::memcmp(r.data.data(), "XMLB", 4) == 0 || std::memcmp(r.data.data(), "XMBL", 4) == 0))
                std::cout << "<!-- " << r.group + " " + r.path << " -->\n" << hp::xmbToText(hp::XmbDoc::parse(r.data), hp::hackpackXmbNames());
        return 0;
    }
    const auto bytes = readMember(archive, member, maxCookedLevelSize);
    // (a binary resource, e.g. a level's NavGraph.bfx_res: the bytes as they are)
    if (member.size() > 8 && member.compare(member.size() - 8, 8, ".bfx_res") == 0) {
        std::fwrite(bytes.data(), 1, bytes.size(), stdout);
        return 0;
    }
    if (member.size() > 4 && member.compare(member.size() - 4, 4, ".str") == 0) {
        const auto table = hp::StringTable::parse(bytes);
        if (!table) return std::fprintf(stderr, "not a string table: %s\n", member.c_str()), 1;
        for (const auto& [key, text] : table->entries) std::printf("h_%08x %s\n", key, text.c_str());
        return 0;
    }
    auto print = [](const hp::Bytes& data, const std::string& name) {
        std::cout << "<!-- " << name << " -->\n" << hp::xmbToText(hp::XmbDoc::parse(data), hp::hackpackXmbNames());
    };
    if (bytes.size() >= 4 && std::memcmp(bytes.data(), "FORM", 4) == 0) {
        const auto cooked = hp::Cooked::parse(hp::Bytes(bytes));
        for (const hp::CookedResource& r : cooked.resources)
            if (r.data.size() >= 4 && (std::memcmp(r.data.data(), "XMLB", 4) == 0 || std::memcmp(r.data.data(), "XMBL", 4) == 0))
                print(r.data, r.group + " " + r.path);
        return 0;
    }
    print(bytes, member);
    return 0;
}

// --dump-cooked MEMBER: a cooked level's chunk tree, every chunk (depth-indented: tag, payload size, the header's name)
int Dev_DumpCooked(const Assets& archive, const std::string& member) {
    const auto cooked = readCookedLevel(archive, member);
    std::function<void(const hp::CookedChunk&, int)> walk = [&](const hp::CookedChunk& ch, int depth) {
        std::printf("%*s%.4s %u%s", depth * 2, "", ch.tag, ch.payloadSize(), ch.external ? " ext" : "");
        if (!ch.external && (ch.name() == "PRFN" || (ch.tag[3] == 'H' && !ch.container))) {
            const std::string n = hp::Cooked::headerPath(cooked.raw, ch);
            if (!n.empty()) std::printf("  \"%s\"", n.c_str());
            if (ch.name() == "GINH" || ch.name() == "EINH" || ch.name() == "PNTH") {   // (an instance: flags, position)
                const hp::Record r = hp::readHeaderRecord(cooked.raw, ch);
                const auto p = r.v3("position");
                std::printf(" flags %#x pass %#x parent %08x at %.2f %.2f %.2f", r.u("flags"), r.u("renderPass"), r.u("parentHash"), p[0], p[1], p[2]);
            }
        }
        std::printf("\n");
        for (const auto& k : ch.children) walk(k, depth + 1);
    };
    for (const auto& r : cooked.roots) walk(r, 0);
    return 0;
}

}  // namespace cane::sly4
