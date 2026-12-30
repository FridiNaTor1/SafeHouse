// Mod packages from strangers: the importer and the review of mods with program code against damaged and hostile
// archives. Whatever an archive contains, nothing may be written outside the Mods folder, no half-installed package may
// stay, and no program code may run without an approval of its exact files.
// mod-packages-tests SCRATCH_FOLDER SAMPLE.sly3mod (the scratch folder is emptied first)
#include "../mod_archive.h"
#include "../mod_guest.h"
#include "../mod_sdk.h"
#include "../resource_store.h"
#include "../../../platform/sly3_mod_library.h"

#include <cstdio>
#include <functional>

namespace fs = std::filesystem;
namespace mods = cane::mods;
namespace guest = cane::ui::modguest;

namespace {

int failures = 0;

void check(bool passed, const std::string& what) {
    if (passed) return;
    std::fprintf(stderr, "FAILED: %s\n", what.c_str());
    ++failures;
}

struct Entry {
    std::string name, data;
    mz_uint32 attributes = 0;   // (the ZIP's external attributes: the file type in the upper 16 bits)
    bool store = false;
};

std::string zipOf(const std::vector<Entry>& entries) {
    mz_zip_archive zip{};
    if (!mz_zip_writer_init_heap(&zip, 0, 0)) throw std::runtime_error("zip");
    // miniz refuses a leading '/' itself: written as '!' and patched below, in both headers.
    for (const auto& e : entries) {
        std::string name = e.name;
        if (!name.empty() && name[0] == '/') name[0] = '!';
        if (!mz_zip_writer_add_mem_ex_v2(&zip, name.c_str(), e.data.data(), e.data.size(), nullptr, 0,
                                         e.store ? MZ_NO_COMPRESSION : MZ_BEST_COMPRESSION, 0, 0, nullptr, nullptr, 0, nullptr, 0))
            throw std::runtime_error("zip entry " + name);
    }
    void* data = nullptr;
    size_t size = 0;
    if (!mz_zip_writer_finalize_heap_archive(&zip, &data, &size)) throw std::runtime_error("zip end");
    std::string bytes(static_cast<char*>(data), size);
    mz_free(data);
    mz_zip_writer_end(&zip);
    for (const auto& e : entries) {
        const auto name = (e.name.starts_with('/') ? "!" + e.name.substr(1) : e.name);
        for (size_t at = e.attributes ? bytes.find("PK\1\2") : bytes.npos; at != bytes.npos; at = bytes.find("PK\1\2", at + 4))
            if (bytes.compare(at + 46, name.size(), name) == 0)
                for (int i = 0; i < 4; ++i) bytes[at + 38 + i] = char(e.attributes >> (8 * i));
        if (!e.name.starts_with('/')) continue;
        const std::string written = "!" + e.name.substr(1);
        for (size_t at = bytes.find(written); at != bytes.npos; at = bytes.find(written, at + 1)) bytes[at] = '/';
    }
    return bytes;
}

// Every header field of an entry's uncompressed size.
std::string withSize(std::string bytes, const std::string& name, uint32_t size) {
    for (size_t at = bytes.find("PK"); at != bytes.npos; at = bytes.find("PK", at + 2)) {
        const bool local = bytes.compare(at, 4, "PK\3\4") == 0, central = bytes.compare(at, 4, "PK\1\2") == 0;
        if (!local && !central) continue;
        if (bytes.compare(at + (local ? 30 : 46), name.size(), name) != 0) continue;
        for (int i = 0; i < 4; ++i) bytes[at + (local ? 22 : 24) + i] = char(size >> (8 * i));
    }
    return bytes;
}

std::string withEncryption(std::string bytes) {
    for (size_t at = bytes.find("PK"); at != bytes.npos; at = bytes.find("PK", at + 2)) {
        if (bytes.compare(at, 4, "PK\3\4") == 0) bytes[at + 6] |= 1;
        if (bytes.compare(at, 4, "PK\1\2") == 0) bytes[at + 8] |= 1;
    }
    return bytes;
}

void write(const fs::path& path, const std::string& data) {
    fs::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << data;
    if (!out.flush()) throw std::runtime_error("cannot write a test file");
}

std::string read(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

std::map<std::string, std::string> tree(const fs::path& root) {
    std::map<std::string, std::string> files;
    for (const auto& e : fs::recursive_directory_iterator(root))
        files[mods::utf8Of(e.path().lexically_relative(root))] = e.is_regular_file() ? read(e.path()) : "/";
    return files;
}

std::string manifest(const std::string& id = "good", const std::string& more = "") {
    return R"({"format":"safehouse-mod","format_version":1,"id":")" + id + R"(","name":"Test","game":"sly3")" + more + "}";
}

std::vector<Entry> package(std::vector<Entry> more = {}, const std::string& json = manifest()) {
    std::vector<Entry> entries{{"mod.json", json}, {"files/Worlds/a.txt", "data"}};
    entries.insert(entries.end(), more.begin(), more.end());
    return entries;
}

std::vector<Entry> unzip(const std::string& bytes) {
    mz_zip_archive zip{};
    if (!mz_zip_reader_init_mem(&zip, bytes.data(), bytes.size(), 0)) throw std::runtime_error("sample");
    std::vector<Entry> entries;
    for (mz_uint i = 0; i < mz_zip_reader_get_num_files(&zip); ++i) {
        mz_zip_archive_file_stat stat;
        if (!mz_zip_reader_file_stat(&zip, i, &stat) || stat.m_is_directory) continue;
        Entry e{stat.m_filename, std::string(size_t(stat.m_uncomp_size), '\0')};
        if (!mz_zip_reader_extract_to_mem(&zip, i, e.data.data(), e.data.size(), 0)) throw std::runtime_error("sample entry");
        entries.push_back(std::move(e));
    }
    mz_zip_reader_end(&zip);
    return entries;
}

struct World {
    fs::path root, mods, archive;

    // The importer refuses the archive and leaves everything as it was.
    void refused(const char* what, const std::string& bytes) const { refused(what, bytes, [&] {
        mods::importArchive(archive, mods, "sly3", "Europe", 1);
    }); }

    void refused(const char* what, const std::string& bytes, const std::function<void()>& run) const {
        write(archive, bytes);
        const auto before = tree(root);
        std::string reason;
        try { run(); }
        catch (const std::exception& e) { reason = e.what(); }
        check(!reason.empty(), std::string(what) + ": accepted");
        const auto after = tree(root);
        check(after == before, std::string(what) + ": changed files");
        for (const auto& [name, data] : after)
            if (!before.contains(name)) std::fprintf(stderr, "  new: %s\n", name.c_str());
        std::printf("%-28s %s\n", what, reason.c_str());
    }
};

#include "resource_packages_test.h"
#include "mod_guest_update_test.h"
#include "motion_packages_test.h"

void archives(const World& w) {
    // The player's own files next to the packages.
    write(w.root / "save.dat", "save");
    write(w.mods / "loose.txt", "loose");
    write(w.archive, zipOf(package()));
    const auto installed = mods::importArchive(w.archive, w.mods, "sly3", "Europe", 1);
    check(installed.id == "good" && read(w.mods / "Packages/good/files/Worlds/a.txt") == "data", "a good package installs");

    const auto fresh = [&](const std::string& more = "") { return manifest("fresh", more); };
    w.refused("the same id again", zipOf(package()));
    w.refused("the same id, other case", zipOf(package({}, manifest("GOOD"))));
    for (const char* path : {"../save.dat", "files/../../../save.dat", "/save.dat", "files/./a", "files//a", "C:/save.dat", "c:save.dat",
                             "..\\save.dat", "files\\..\\save.dat", "files/a:stream", "files/CON", "files/nul.txt", "files/com1.slyn",
                             "files/a.", "files/a ", "files/\x01", "files/.."})
        w.refused(path, zipOf(package({{path, "evil"}}, fresh())));
    w.refused("a link", zipOf(package({{"files/link", "/etc/passwd", 0xA1FF0000u}}, fresh())));
    w.refused("a device", zipOf(package({{"files/device", "", 0x21FF0000u}}, fresh())));
    w.refused("a Windows junction", zipOf(package({{"files/junction", "x", 0x400u}}, fresh())));
    w.refused("the same path twice", zipOf(package({{"files/worlds/A.TXT", "other"}}, fresh())));
    w.refused("a file used as a folder", zipOf(package({{"files/b", "1"}, {"files/b/c", "2"}}, fresh())));
    w.refused("encrypted", withEncryption(zipOf(package({}, fresh()))));
    const auto bomb = zipOf(package({{"files/bomb", std::string(8 << 20, 'x')}}, fresh()));
    w.refused("more data than it says", withSize(bomb, "files/bomb", 16));
    w.refused("less data than it says", withSize(bomb, "files/bomb", 9 << 20));
    w.refused("more than the limit", withSize(withSize(bomb, "files/bomb", 0xFFFFFFF0u), "files/Worlds/a.txt", 0xFFFFFFF0u));
    std::vector<Entry> many = package({}, fresh());
    for (int i = 0; i < 50000; ++i) many.push_back({"files/" + std::to_string(i), "", 0, true});
    w.refused("too many files", zipOf(many));
    w.refused("no archive", "not a zip file");
    w.refused("an empty file", "");
    const auto good = zipOf(package({}, fresh()));
    for (size_t cut : {size_t(10), good.size() / 2, good.size() - 5}) w.refused("cut off", good.substr(0, cut));
    // Damage anywhere: refused or installed whole, never a crash or a file outside.
    for (size_t at = 0; at < good.size(); ++at) {
        auto broken = good;
        broken[at] = char(broken[at] ^ 0xFF);
        write(w.archive, broken);
        try { mods::importArchive(w.archive, w.mods, "sly3", "Europe", 1); }
        catch (const std::exception&) {}
        for (const auto& e : fs::directory_iterator(w.mods / "Packages")) {
            const auto name = mods::utf8Of(e.path().filename());
            check(!name.starts_with(".import-"), "a damaged archive left " + name);
            if (name != "good") fs::remove_all(e.path());
        }
        check(read(w.root / "save.dat") == "save", "damage reached the save");
    }

    w.refused("no manifest", zipOf({{"files/a", "1"}}));
    w.refused("a manifest in a folder", zipOf({{"x/mod.json", fresh()}, {"files/a", "1"}}));
    w.refused("a broken manifest", zipOf(package({}, "{")));
    w.refused("a deeply nested manifest", zipOf(package({}, std::string(400000, '['))));
    w.refused("a huge manifest", zipOf(package({}, fresh(",\"x\":\"" + std::string(600000, 'x') + "\""))));
    w.refused("wrong types", zipOf(package({}, fresh(",\"regions\":[1]"))));
    w.refused("no text", zipOf(package({}, "{\"format\":\"safehouse-mod\",\"format_version\":1,\"id\":\"\xFF\"}")));
    for (const char* id : {"", "..", "../good", "a/b", "a\\\\b", ".hidden", "nul", "x.disabled", "x."})
        w.refused((std::string("the id \"") + id + '"').c_str(), zipOf(package({}, manifest(id))));
    w.refused("another game", zipOf(package({}, R"({"format":"safehouse-mod","format_version":1,"id":"other","game":"sly2"})")));
    w.refused("another region", zipOf(package({}, fresh(",\"regions\":[\"USA\"]"))));
    w.refused("no game files", zipOf({{"mod.json", fresh()}, {"readme.txt", "x"}}));
    const std::string lua = R"({"format":"safehouse-mod","format_version":2,"id":"lua","game":"sly3","runtime":{"api":1,"entry":"scripts/main.lua"}})";
    w.refused("a script mod without a script", zipOf(package({}, lua)));
    w.refused("a script outside", zipOf(package({{"scripts/main.lua", "x"}},
              R"({"format":"safehouse-mod","format_version":2,"id":"lua","game":"sly3","runtime":{"api":1,"entry":"../x.lua"}})")));
    w.refused("a script that is too large", zipOf(package({{"scripts/main.lua", std::string(70000, ' ')}}, lua)));
}

void programs(const World& w, const std::string& sample) {
    const auto entries = unzip(sample);
    const auto change = [&](const std::function<void(std::vector<Entry>&)>& f) { auto a = entries; f(a); return zipOf(a); };
    const auto json = [&](const std::function<void(nlohmann::json&)>& f) {
        return change([&](std::vector<Entry>& a) {
            for (auto& e : a) if (e.name == "mod.json") { auto j = nlohmann::json::parse(e.data); f(j); e.data = j.dump(); }
        });
    };
    // The plain importer never installs program code.
    w.refused("program code, unreviewed", sample);
    if (!guest::supported()) {
        w.refused("program code, not here", sample, [&] { guest::reviewArchive(w.archive, w.mods, "USA"); });
        return;
    }
    // (created by the first review and kept)
    for (const char* folder : {"Packages", ".slyforge/stage"}) fs::create_directories(w.mods / folder);
    {
        namespace sdk = cane::ui::modsdk;
        const auto inspect = [&](const std::string& archive, sdk::Status expected, const char* label) {
            write(w.archive, archive);
            const auto before = tree(w.root);
            {
                const std::atomic<bool> stop{false};
                auto result = sdk::dispatch({sdk::Action::ImportShader, w.mods, "USA", {}, w.archive}, stop);
                check(result.status == expected && bool(result.review) == (expected == sdk::Status::Review), label);
            }
            check(tree(w.root) == before, std::string(label) + " changed the library without approval");
        };
        inspect(zipOf(package()), sdk::Status::NotShader, "ordinary overlay in Shaders");
        inspect(sample, sdk::Status::NotShader, "ordinary guest in Shaders");
        inspect(json([](auto& j) { j["id"] = "shader-engine"; j["name"] = "Studio Look"; }),
                sdk::Status::NotShader, "shader name without shader permissions");
        auto shader = unzip(json([](auto& j) {
            j["id"] = "shader-engine";
            auto& rights = j["permissions"];
            rights.insert(rights.begin()+2, "world.read");
        }));
        inspect(zipOf(shader), sdk::Status::Failed, "shader permissions without sources");
        // A short v1 custom section on the existing sample. Both lengths fit in one ULEB byte.
        const std::string name(slyforge::packs::section);
        const std::string payload = char(name.size()) + name +
            R"({"test":{"screen.vert":"v","common.glsl":"","post.frag":"f"}})";
        for (auto& entry : shader) if (entry.name == "binaries/main.wasm") {
            entry.data += '\0';
            entry.data += char(payload.size());
            entry.data += payload;
        }
        const auto engine = zipOf(shader);
        inspect(engine, sdk::Status::Review, "shader under a generic filename");
        // Exercise the real reserved ID through the general importer as well.
        // Updates require both its capabilities and its embedded shader section.
        guestUpdateTests(w, engine);
    }
    const auto review = [&](const char* what, const std::string& bytes) {
        w.refused(what, bytes, [&] { guest::reviewArchive(w.archive, w.mods, "USA"); });
    };
    review("a path outside", change([](auto& a) { a.push_back({"../evil", "1"}); }));
    review("an unlisted file", change([](auto& a) { a.push_back({"files/extra.txt", "1"}); }));
    review("a program library", change([](auto& a) { a.push_back({"binaries/main.dll", "MZ"}); }));
    review("no program", change([](auto& a) { std::erase_if(a, [](auto& e) { return e.name == "binaries/main.wasm"; }); }));
    review("a damaged program", change([](auto& a) { for (auto& e : a) if (e.name == "binaries/main.wasm") e.data.resize(e.data.size() / 2); }));
    review("too much data", change([](auto& a) { a.push_back({"files/big", std::string(70 << 20, 'x')}); }));
    review("a huge picture", change([](auto& a) { std::erase_if(a, [](auto& e) { return e.name == "cover.png"; });
                                                    a.push_back({"cover.png", std::string(5 << 20, 'x')}); }));
    review("an unknown permission", json([](auto& j) { j["permissions"].push_back("files.write"); }));
    review("a permission twice", json([](auto& j) { j["permissions"].push_back(j["permissions"].back()); }));
    review("less than it uses", json([](auto& j) { j["permissions"] = {"runtime.basic"}; }));
    review("an unknown field", json([](auto& j) { j["surprise"] = 1; }));
    review("an unknown region", json([](auto& j) { j["regions"] = {"Mars"}; }));
    review("an id with a path", json([](auto& j) { j["id"] = "../evil"; }));
    review("the id of another package", json([](auto& j) { j["id"] = "good"; }));

    write(w.archive, sample);
    auto r = guest::reviewArchive(w.archive, w.mods, "USA");
    const std::string id = r->id;
    check(!fs::exists(w.mods / "Packages" / id), "a review installed the package");
    check(!r->permissions.empty() && !r->replaces, "the review's facts");
    // Not installed: nothing stays of it.
    r.reset();
    check(fs::is_empty(w.mods / ".slyforge/stage"), "a cancelled review left files");
    check(!guest::list(w.mods, "USA").contains(id), "a cancelled review is listed");

    r = guest::reviewArchive(w.archive, w.mods, "USA");
    guest::approve(w.mods, *r);
    r.reset();
    auto state = guest::list(w.mods, "USA");
    check(state.at(id).approved && state.at(id).runs, "an approved mod runs");
    check(fs::is_empty(w.mods / ".slyforge/stage"), "an installation left files");

    // Changed files under the approved id do not run, and looking at them approves nothing.
    const auto changed = [&](const char* name, const std::function<std::string(std::string)>& f) {
        const auto file = w.mods / "Packages" / id / name;
        const auto original = read(file);
        write(file, f(original));
        const bool approved = guest::list(w.mods, "USA").at(id).approved;
        check(!approved, std::string("still approved with another ") + name);
        return std::pair{file, original};
    };
    const auto [program, code] = changed("binaries/main.wasm", [](std::string s) { s.back() = char(s.back() ^ 1); return s; });
    write(program, code);
    const auto [file, kept] = changed("mod.json", [](std::string s) {
        auto j = nlohmann::json::parse(s);
        j["description"] = "changed";
        return j.dump();
    });
    r = guest::reviewInstalled(w.mods, id, "USA");
    write(file, kept);
    bool failed = false;
    try { guest::approve(w.mods, *r); } catch (const std::exception&) { failed = true; }
    check(failed, "files changed during the review were approved");
    check(guest::list(w.mods, "USA").at(id).approved, "the original files lost their approval");

    guest::disable(w.mods, id);
    state = guest::list(w.mods, "USA");
    check(state.contains(id) && !state.at(id).approved && !state.at(id).runs, "a disabled mod runs");
    guest::disable(w.mods, id);

    // A new version replaces the old one and needs its own approval.
    write(w.archive, json([](auto& m) { m["version"] = "9.0.0"; }));
    r = guest::reviewArchive(w.archive, w.mods, "USA");
    check(r->replaces, "a replacement is announced");
    guest::approve(w.mods, *r);
    check(r->version == "9.0.0" && guest::list(w.mods, "USA").at(id).runs, "a new version runs");

    // Damaged approvals: the mod is off, the others and the launcher go on.
    write(w.mods / ".slyforge/grants" / (id + ".json"), "{");
    write(w.mods / ".slyforge/grants/missing.json", "{}");
    check(!guest::list(w.mods, "USA").at(id).approved, "a damaged approval counts");

    // Made for both editions and without level parts: the other ones too. For a single one: only there.
    for (const auto& [regions, region, runs] : std::vector<std::tuple<std::vector<std::string>, std::string, bool>>{
             {{"Europe", "USA"}, "Korea", true}, {{"Europe"}, "Korea", false}, {{"Korea"}, "Korea", true}, {{"USA"}, "Europe", false}}) {
        write(w.archive, json([&](auto& m) { m["regions"] = regions; }));
        check(guest::reviewArchive(w.archive, w.mods, region)->runsHere == runs, "regions of " + region);
    }

    // Both editions edit the same logical file. One approval covers every
    // byte, including the edition that is not selected in the launcher.
    const std::string path = "Worlds/demo/World/000 Level/Objects.bin";
    auto regional = unzip(json([&](auto& m) {
        m["regions"] = {"Europe","USA"};
        m["permissions"].push_back("level.patch");
        for (const std::string region : {"Europe","USA"}) {
            nlohmann::json part = {{"record",3},{"format",3},{"index","Worlds/demo/demo.world.json"},
                {"fnv64",region=="Europe" ? "0123456789abcdef" : "fedcba9876543210"},{"path",path}};
            m["levelParts"][region] = nlohmann::json::array({part});
        }
    }));
    regional.push_back({"files/Regional/Europe/" + path,std::string(2,0)});
    review("missing regional part", zipOf(regional));
    regional.push_back({"files/Regional/USA/" + path,std::string(3,0)});
    write(w.archive,zipOf(regional));
    r = guest::reviewArchive(w.archive,w.mods,"Europe");
    check(r->runsHere && r->levels == std::vector<std::string>{"demo (Europe)","demo (USA)"}, "regional level labels");
    guest::approve(w.mods,*r);
    for (const auto* region : {"Europe","USA"}) {
        const auto info = guest::reviewInstalled(w.mods,id,region);
        const auto flags = guest::list(w.mods,region).at(id);
        check(info->digest == r->digest && info->runsHere && flags.approved && flags.runs, "shared regional approval");
    }
    check(!guest::reviewInstalled(w.mods,id,"Korea")->runsHere && !guest::list(w.mods,"Korea").at(id).approved,
          "regional level package on another disc");
    write(w.mods/"Packages"/id/"files/Regional/USA"/path,std::string(4,0));
    check(!guest::list(w.mods,"Europe").at(id).approved, "changed USA bytes invalidate the European approval");

    check(read(w.root / "save.dat") == "save" && read(w.mods / "loose.txt") == "loose"
          && read(w.mods / "Packages/good/files/Worlds/a.txt") == "data", "other files changed");
}

}  // namespace

int main(int argc, char** argv) try {
    if (argc != 3) throw std::runtime_error("usage: mod-packages-tests SCRATCH_FOLDER SAMPLE.sly3mod");
    World w;
    w.root = fs::absolute(argv[1]) / "mod-packages-test";
    fs::remove_all(w.root);
    w.mods = w.root / "Mods";
    w.archive = w.root / "download.sly3mod";
    fs::create_directories(w.mods);
    archives(w);
    programs(w, read(argv[2]));
    resourcePackages(w);
    motionPackages(w);
    if (!failures) fs::remove_all(w.root);
    std::printf(failures ? "%d failed\n" : "mod packages: all passed\n", failures);
    return failures ? 1 : 0;
} catch (const std::exception& e) {
    std::fprintf(stderr, "FAILED: %s\n", e.what());
    return 1;
}
