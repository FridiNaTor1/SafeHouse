// Files of mods from strangers, damaged at random but reproducible places: every reader has to refuse or accept them
// without a crash, a write outside its own folder or an endless loop. Most useful built with -fsanitize=address,undefined.
// sly3_damaged_files_tests SCRATCH_FOLDER SAMPLES_FOLDER [ROUNDS [ONLY]]   (the scratch folder is created and emptied)
#ifdef NDEBUG
#undef NDEBUG
#endif
#include "../asset_api_impl.h"
#include "../guest.h"
#include "../../modmotion.h"
#include "../../modmotion_load.h"
#include "../level_package.h"
#include "../../../launcher/editor/mod_archive.h"
#include "../../../launcher/editor/resource_store.h"
#include "../../../editor/core/model.h"
#include <algorithm>
#include <cassert>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>

namespace fs = std::filesystem;
namespace mods = cane::mods;
namespace model = cane::editor::model;
using Bytes = std::vector<uint8_t>;

namespace {

struct Random {
    uint64_t state;
    uint32_t next() {
        state ^= state << 13;
        state ^= state >> 7;
        state ^= state << 17;
        return uint32_t(state >> 16);
    }
    size_t below(size_t n) { return n ? next() % n : 0; }
};

Bytes readFile(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    assert(in);
    return Bytes(std::istreambuf_iterator<char>{in}, {});
}

void writeFile(const fs::path& path, const Bytes& data) {
    fs::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(data.data()), std::streamsize(data.size()));
    assert(out.flush());
}

std::string text(const Bytes& data) { return {data.begin(), data.end()}; }
Bytes bytesOf(const std::string& s) { return {s.begin(), s.end()}; }

// One to six changes: a byte, a 32-bit field (the values that overflow), a copied or removed run, the end cut off.
// `from` and `to` limit the place (a file's header or directory is worth far more tries than its pictures).
Bytes damage(Bytes data, Random& random, size_t from = 0, size_t to = SIZE_MAX) {
    static constexpr uint32_t odd[] = {0, 1, 0x7F, 0x80, 0xFF, 0xFFFF, 0x10000, 0x7FFFFFFF, 0x80000000, 0xFFFFFFFE, 0xFFFFFFFF};
    for (size_t n = 1 + random.below(6); n && !data.empty(); --n) {
        const size_t lim = std::min(to, data.size()), first = std::min(from, lim - 1);
        const size_t at = first + random.below(lim - first);
        switch (random.below(8)) {
        case 0: case 1: data[at] ^= uint8_t(1u << random.below(8)); break;
        case 2: data[at] = uint8_t(random.next()); break;
        case 3: case 4: {
            const uint32_t value = odd[random.below(std::size(odd))] + uint32_t(random.below(3)) - 1;
            for (size_t i = 0; i < 4 && at + i < data.size(); ++i) data[at + i] = uint8_t(value >> (8 * i));
            break;
        }
        case 5: {
            const Bytes run(data.begin() + at, data.begin() + std::min(at + 1 + random.below(64), data.size()));
            data.insert(data.begin() + first + random.below(lim - first), run.begin(), run.end());
            break;
        }
        case 6: data.erase(data.begin() + at, data.begin() + std::min(at + 1 + random.below(64), data.size())); break;
        default: if (!random.below(4)) data.resize(at); else data[at] = uint8_t(data[at] + 1); break;
        }
    }
    return data;
}

// JSON inside a file: numbers exchanged for awkward ones, so that the document mostly still parses.
Bytes damageText(Bytes data, Random& random, size_t from, size_t to) {
    static constexpr const char* words[] = {"-1", "0", "4294967295", "4294967296", "1e39", "-9223372036854775808", "null", "[]", "{}",
                                            "\"\"", "true", "99999999", "0.5", "18446744073709551615"};
    for (size_t n = 1 + random.below(3); n; --n) {
        const size_t lim = std::min(to, data.size());
        if (from >= lim) break;
        size_t at = from + random.below(lim - from);
        while (at < lim && !std::isdigit(data[at])) ++at;
        size_t end = at;
        while (end < lim && (std::isdigit(data[end]) || data[end] == '.' || data[end] == '-' || data[end] == 'e')) ++end;
        if (at == end) continue;
        std::string put = words[random.below(std::size(words))];
        // (always the same length: a GLB's chunk sizes stay right)
        if (put.size() <= end - at) put.append(end - at - put.size(), ' ');
        else put = std::string(end - at, '9');
        std::copy(put.begin(), put.end(), data.begin() + at);
    }
    return data;
}

std::map<std::string, std::string> tree(const fs::path& root) {
    std::map<std::string, std::string> files;
    for (const auto& e : fs::recursive_directory_iterator(root))
        files[e.path().lexically_relative(root).generic_string()] = e.is_regular_file() ? text(readFile(e.path())) : "/";
    return files;
}

struct Tally {
    const char* name;
    unsigned accepted = 0, refused = 0;
    double slowest = 0;
    void run(const std::function<bool()>& read) {
        const auto start = std::chrono::steady_clock::now();
        bool ok = false;
        try { ok = read(); }
        catch (const std::exception&) {}
        ++(ok ? accepted : refused);
        slowest = std::max(slowest, std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count());
    }
    ~Tally() {
        std::printf("%-22s %6u refused %6u accepted, slowest %.3f s\n", name, refused, accepted, slowest);
        std::fflush(stdout);
    }
};

Bytes entryOf(const fs::path& archive, const char* name) {
    mz_zip_archive zip{};
    assert(mz_zip_reader_init_file(&zip, archive.string().c_str(), 0));
    size_t size = 0;
    void* data = mz_zip_reader_extract_file_to_heap(&zip, name, &size, 0);
    assert(data);
    Bytes bytes(static_cast<uint8_t*>(data), static_cast<uint8_t*>(data) + size);
    mz_free(data);
    mz_zip_reader_end(&zip);
    return bytes;
}

Bytes zipOf(const std::vector<std::pair<std::string, Bytes>>& files) {
    mz_zip_archive zip{};
    assert(mz_zip_writer_init_heap(&zip, 0, 0));
    for (const auto& [name, data] : files)
        assert(mz_zip_writer_add_mem(&zip, name.c_str(), data.data(), data.size(), MZ_BEST_COMPRESSION));
    void* data = nullptr;
    size_t size = 0;
    assert(mz_zip_writer_finalize_heap_archive(&zip, &data, &size));
    Bytes bytes(static_cast<uint8_t*>(data), static_cast<uint8_t*>(data) + size);
    mz_free(data);
    mz_zip_writer_end(&zip);
    return bytes;
}

size_t centralDirectory(const Bytes& zip) {
    for (size_t i = 0; i + 4 <= zip.size(); ++i)
        if (!std::memcmp(zip.data() + i, "PK\1\2", 4)) return i;
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    assert(argc >= 3);
    const fs::path scratch = fs::absolute(argv[1]) / "sly3-damaged-files", samples = argv[2];
    const unsigned rounds = argc > 3 ? unsigned(std::atoi(argv[3])) : 200;
    const std::string only = argc > 4 ? argv[4] : "";
    auto wanted = [&](const char* name) { return only.empty() || only == name; };
    fs::remove_all(scratch);
    fs::create_directories(scratch);
    Random random{0x5AFE0005EULL};

    const auto glb = readFile(samples / "npc-arena/USA/files/assets/mod/pip.glb");
    const auto png = model::pngBytes({"stripe", 24, 16, Bytes(24 * 16 * 4, 0x9C)});
    namespace assets = slyforge::commands::assetApi;

    if (wanted("glb")) {
        Tally t{"models (GLB)"};
        const size_t json = 20 + (glb[12] | glb[13] << 8 | glb[14] << 16);
        const auto file = scratch / "model.glb";
        for (unsigned i = 0; i < rounds; ++i) {
            const auto bad = !i ? glb : i % 3 == 0 ? damage(glb, random) : i % 3 == 1 ? damage(glb, random, 0, json) : damageText(glb, random, 20, json);
            t.run([&] {
                assets::Decoded data;
                sly::assets::Info info{};
                info.role = sly::assets::Model;
                return assets::decodeModel(bad, data, info) == slyforge::Status::Ok;
            });
            t.run([&] {
                model::Scene scene;
                std::vector<model::RestNode> nodes;
                std::string error;
                return model::loadPackageRestGlb(bad, scene, nodes, error);
            });
            if (i % 4) continue;
            writeFile(file, bad);
            t.run([&] {
                model::Scene scene;
                std::string error;
                return model::loadOpaqueStaticGlb(file, 32768, 256, scene, error);
            });
            t.run([&] {
                model::Scene scene;
                std::vector<model::VehicleDoorClip> doors;
                std::string error;
                return model::loadVehicleGlb(file, 32768, 256, scene, doors, error);
            });
        }
        assert(t.accepted);
    }

    if (wanted("png")) {
        Tally t{"pictures (PNG)"};
        for (unsigned i = 0; i < rounds * 4; ++i) {
            auto bad = i ? damage(png, random) : png;
            // half of them with right checksums, so that the damage reaches the decoder
            if (i % 2)
                for (size_t at = 8; at + 12 <= bad.size();) {
                    const size_t size = size_t(bad[at]) << 24 | bad[at + 1] << 16 | bad[at + 2] << 8 | bad[at + 3];
                    if (size > bad.size() - at - 12) break;
                    const auto crc = uint32_t(mz_crc32(0, &bad[at + 4], size + 4));
                    for (int b = 0; b < 4; ++b) bad[at + 8 + size + b] = uint8_t(crc >> (24 - 8 * b));
                    at += size + 12;
                }
            t.run([&] {
                assets::Decoded data;
                sly::assets::Info info{};
                info.role = sly::assets::Image;
                return assets::decodeImage(bad, data, info) == slyforge::Status::Ok;
            });
            t.run([&] {
                mods::resource::PngStream stream;
                for (size_t at = 0; at < bad.size();) {
                    const size_t n = std::min(bad.size() - at, 1 + random.below(300));
                    if (!stream.feed(bad.data() + at, n)) return false;
                    at += n;
                }
                return stream.complete();
            });
        }
        assert(t.accepted);
    }

    if (wanted("sound")) {
        Tally t{"sounds (WAV)"};
        Bytes wave = bytesOf("RIFF");
        auto u32 = [&](uint32_t v) { for (int b = 0; b < 4; ++b) wave.push_back(uint8_t(v >> (8 * b))); };
        auto word = [&](const char* s) { while (*s) wave.push_back(uint8_t(*s++)); };
        u32(36 + 4000); word("WAVEfmt ");
        u32(16); u32(1 | 1 << 16); u32(24000); u32(48000); u32(2 | 16 << 16);
        word("data"); u32(4000);
        wave.resize(wave.size() + 4000, 7);
        for (unsigned i = 0; i < rounds * 4; ++i) {
            const auto bad = i ? damage(wave, random, 0, 60) : wave;
            t.run([&] {
                assets::Decoded data;
                sly::assets::Info info{};
                info.role = sly::assets::Audio;
                return assets::decodeAsset(bad, data, info) == slyforge::Status::Ok;
            });
        }
    }

    if (wanted("json")) {
        Tally t{"levels, motion"};
        const auto level = bytesOf(nlohmann::json{{"version", 1}, {"base", "water"}, {"land", std::vector<std::string>(64, std::string(64, '#'))},
                                    {"spawn", {{"x", 4}, {"y", 5}}}, {"npcs", nlohmann::json::array()}}.dump());
        const auto motion = bytesOf(nlohmann::json{{"v", 1}, {"aseg", 5}, {"ticks", 60}, {"slots", 4}, {"hash", std::string(64, 'a')},
            {"targets", {{{"region", "USA"}, {"world", 4}}}}, {"tracks", {{{"slot", 0}, {"keys", {{0, 0.5, 1}}}}}}}.dump());
        for (unsigned i = 0; i < rounds * 4; ++i) {
            const auto& from = i % 2 ? motion : level;
            const auto bad = !i ? from : i % 4 < 2 ? damageText(from, random, 0, SIZE_MAX) : damage(from, random);
            t.run([&] { cane::mods::levels::decode(text(bad)); return true; });
            t.run([&] { cane::mods::levels::decodeAtmosphere(text(bad)); return true; });
            t.run([&] { sly3::motion::input::parse(text(bad), "USA"); return true; });
        }
    }

    if (wanted("wasm")) {
        Tally t{"program code (WASM)"};
        const auto code = entryOf(samples / "jetpack/USA/dist/outback-survey-jetpack.sly3mod", "binaries/main.wasm");
        const uint32_t rights = slyforge::Basic | slyforge::AbilityControl | slyforge::HudPanel;
        for (unsigned i = 0; i < rounds * 2; ++i) {
            const auto bad = !i ? code : damage(code, random, i % 2 ? 0 : 8, i % 4 < 2 ? 4096 : SIZE_MAX);
            t.run([&] {
                slyforge::Host host;
                slyforge::Guest guest(host);
                assert(host.start() == slyforge::Status::Ok && host.loadWorld(8) == slyforge::Status::Ok &&
                       host.beginFrame() == slyforge::Status::Ok);
                bool ok = guest.load(bad, rights, rights) && guest.registration(false);
                for (int frame = 0; frame < 8 && ok; ++frame) {
                    ok = guest.update(1.f / 60.f) && host.endFrame() == slyforge::Status::Ok &&
                         host.beginFrame() == slyforge::Status::Ok;
                }
                if (!i && !ok) std::fprintf(stderr, "undamaged: %s\n", guest.error().c_str());
                assert(i || ok);
                return ok;
            });
        }
    }

    if (wanted("zip")) {
        const auto outside = scratch / "zip";
        const auto root = outside / "game/Mods";
        writeFile(outside / "save.dat", bytesOf("untouched"));
        writeFile(root / "Packages/other/mod.json", bytesOf("other"));
        const auto file = scratch / "archive.sly3mod";
        const auto plain = zipOf({{"mod.json", bytesOf(R"({"format":"safehouse-mod","format_version":1,"id":"good","name":"Test","game":"sly3"})")},
                                  {"files/Worlds/a.txt", bytesOf("data")}, {"files/Worlds/b/c.bin", Bytes(3000, 5)}});
        std::vector<std::pair<std::string, Bytes>> files{{"ResourcePacks/brick/Textures/1x1_1234567890abcdef.png", model::pngBytes({"a", 4, 4, Bytes(64, 1)})},
            {"ResourcePacks/brick/Materials/rough.png", model::pngBytes({"b", 4, 4, Bytes(64, 2)})},
            {"ResourcePacks/brick/Materials.json", bytesOf(R"({"format":1,"materials":{"1x1_1234567890abcdef.png":{"atlas":"rough"}}})")},
            {"ShaderPacks/evening/post.frag", bytesOf("vec3 sfShade(vec3 rgb, vec2 uv){return rgb;}")}};
        std::string sums;
        for (const auto& f : files) sums += mods::resource::digest(text(f.second)) + "  " + f.first + "\n";
        files.push_back({"SHA256SUMS", bytesOf(sums)});
        files.push_back({"mod.json", bytesOf(nlohmann::json{{"format", "safehouse-mod"}, {"format_version", 1}, {"id", "brick"}, {"game", "sly3"},
            {"regions", {"Europe", "USA"}}, {"version", "1.0.0"}, {"author", "Artist"},
            {"resource_pack", {{"format", 1}, {"textures", 1}, {"materials", 1}, {"preset", "evening"}, {"index_sha256", mods::resource::digest(sums)}}}}.dump())});
        const auto resources = zipOf(files);
        for (const bool pictures : {false, true}) {
            Tally t{pictures ? "texture pack archives" : "mod archives"};
            const auto& from = pictures ? resources : plain;
            const size_t directory = centralDirectory(from);
            for (unsigned i = 0; i < rounds; ++i) {
                writeFile(file, !i ? from : i % 3 ? damage(from, random, directory) : damage(from, random));
                bool installed = false;
                const auto before = tree(outside);
                t.run([&] {
                    if (pictures) {
                        mods::resource::zip::Contents c;
                        mods::resource::zip::open(c, file);
                        const auto review = mods::resource::reviewInstall(c, file, root, "Europe");
                        mods::resource::Progress progress;
                        mods::resource::apply(root, review, progress);
                    } else mods::importArchive(file, root, "sly3", "USA", 1);
                    return installed = true;
                });
                assert(i || installed);
                const auto after = tree(outside);
                for (const auto& [name, data] : before) assert(after.contains(name) && after.at(name) == data);
                for (const auto& [name, data] : after)
                    if (!before.contains(name)) {
                        if (!name.starts_with("game/Mods/") || (!installed && data != "/" && !name.ends_with(".lock"))) {
                            std::fprintf(stderr, "round %u left %s\n", i, name.c_str());
                            return 1;
                        }
                    }
                for (const char* made : {"Packages/good", "ResourcePacks", "ShaderPacks", ".slyforge"}) fs::remove_all(root / made);
            }
        }
    }
    fs::remove_all(scratch);
    std::puts("PASS damaged files");
}
