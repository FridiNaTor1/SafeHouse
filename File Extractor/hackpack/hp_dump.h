#pragma once
// cane-extractor --hackpack-dump: the development inspection mode for Bentley's Hackpack (listings, XMB -> text,
// cooked-level chunk trees, texture / mesh export for checking). Replaces Sly 4 Studio for development.
//
//   cane-extractor --hackpack-dump [--keys FILE] [--rap FILE] COMMAND ARGS
//     make-keyfile KEY_VAULT_DIR OUT     write a key file from an RPCS3 source checkout's rpcs3/Crypto folder
//     pkg-list PKG                       a PSN package's content id and items
//     info [SOURCE]                      the source, its license (trial / full) and the archive
//     list [SOURCE] [--tsv OUT]          every archive file with sizes
//     extract SOURCE OUTDIR [--match S]  archive files as they are (big-endian originals)
//     elf SOURCE OUT                     the decrypted EBOOT (for the decompiler)
//     xmb FILE|SOURCE [PATH]             one XMB as text (a loose .xmb, or PATH inside the archive)
//     xmb-all SOURCE OUTDIR              every XMB (loose and inside cooked levels) as .xml text
//     names SOURCE [OUT]                 unresolved XMB name hashes, by use count
//     cooked FILE|SOURCE [PATH]          a .san.cooked level's chunk tree and resources
//     str SOURCE PATH                    a string table (.str): key (name or h_hash), text
//     stats SOURCE                       per-type counts and how much of each the installer decodes
//     scene FILE|SOURCE [PATH]           a cooked level's scene records (materials, geometry defs, lights, cameras,
//                                        splines, instances...) with their links resolved
//     meshes FILE|SOURCE [PATH]          its meshes: decoded or not, vertex layouts, Edge configurations, codec checks
//     export SOURCE PATH OUTDIR [--all]  a cooked level as glTF (OUTDIR/<level>.gltf: meshes, materials, textures,
//                                        skins, lights, cameras, markers) + its textures (.dds) and resources;
//                                        --all also places the entity-owned instances (menus, pickups, prefabs)
//     skin FILE|SOURCE [PATH] GEOM       skin palette check: each bone's vertices against its bind position
//                                        --geom NAME: just that geometry definition (skinned: with its skeleton)
//     render FILE|SOURCE [PATH] OUT.png [--all] [--size WxH] [--ssaa N] [--view top|front|threequarter|side|back|oblique]
//            [--geom NAME]
//                                        a software preview: from the level's camera, or framing everything from
//                                        above / the front; --geom: one geometry definition (e.g. an actor) alone
//     check-install INSTALL [SOURCE]     rebuild every original file from an installation; compare (with the source)
//     native-check INSTALL               every native Havok blob (codec 7) against the generic reader: animations
//                                        sampled bit for bit, skeletons and physics records; sizes per kind
//     rebuild INSTALL PATH OUT           one original archive file, rebuilt from an installation
//   SOURCE: a .pkg, a folder with the .pkg, an RPCS3 game folder, a decrypted .psarc, or nothing (RPCS3's, found)
#include <iomanip>
#include <iostream>

#include "hp_gltf.h"
#include "hp_install.h"
#include "hp_media_dump.h"

namespace hp {

// native-check INSTALL: every native Havok blob (codec 7) against the generic reader on the original it rebuilds:
// animations sampled bit for bit (every frame and between frames), skeletons and physics records field for field;
// sizes per kind
inline int nativeCheck(const fs::path& root) {
    Installed in(root);
    std::vector<std::string> tagOf(in.index.blobs.size());
    for (const auto& n : in.index.nodes)
        if (n.blob != 0xFFFFFFFF) tagOf[n.blob] = std::string(n.tag, 4);
    for (const auto& f : in.index.files)
        if (f.kind == 0) tagOf[f.first] = "loose ." + extOf(in.index.str(f.path));
    struct Kind {
        size_t blobs = 0, original = 0, stored = 0, native = 0, tail = 0, anims = 0, skels = 0, phys = 0;
    };
    std::map<std::string, Kind> kinds;
    size_t samples = 0, mismatches = 0, animErrors = 0, skelBad = 0, physBad = 0, checked = 0, kept6 = 0, keptRaw = 0;
    auto same = [](const auto& x, const auto& y) {
        return x.size() == y.size() && (x.empty() || std::memcmp(x.data(), y.data(), x.size() * sizeof(x[0])) == 0);
    };
    for (uint32_t b = 0; b < in.index.blobs.size(); ++b) {
        const auto& r = in.index.blobs[b];
        if (r.codec == CodecHkx) ++kept6;
        if (r.codec != CodecHkn) continue;
        const Bytes stored = in.stored(b);
        const Bytes original = decode(CodecHkn, stored);
        const auto h = hkn::header(stored.data(), stored.size());
        Kind& k = kinds[tagOf[b]];
        ++k.blobs, k.original += original.size(), k.stored += stored.size(), k.native += h->nativeSize, k.tail += h->tailSize;
        const hk::Doc doc = hk::read(original);
        if (h->anim) {
            ++k.anims;
            const auto v = hkn::verifyAnim(original, stored);
            samples += v.samples, mismatches += v.mismatches;
            if (!v.error.empty() || v.mismatches) {
                ++animErrors;
                if (animErrors < 10) std::cout << "animation blob " << b << ": " << v.mismatches << " mismatches " << v.error << "\n";
            }
        }
        if (h->skel) {
            ++k.skels;
            const auto ns = hkn::readSkeleton(stored.data(), stored.size());
            const auto all = doc.all("hkaSkeleton", hk::hackpackClassLayout());
            bool ok = ns && !all.empty();
            if (ok) {
                const hk::Skeleton s = hk::readSkeleton(*all.front());
                ok = s.name == ns->name && s.bones == ns->bones && s.parents == ns->parents && s.referenceFloats == ns->referenceFloats &&
                     s.floatSlots == ns->floatSlots && s.reference.size() == ns->reference.size() &&
                     std::memcmp(s.reference.data(), ns->reference.data(), s.reference.size() * sizeof(hk::Qs)) == 0;
            }
            if (!ok) ++skelBad;
        }
        if (h->phys) {
            ++k.phys;
            const auto np = hkn::readPhysics(stored.data(), stored.size());
            bool ok = np.has_value();
            if (ok) {
                // the string fields differ in offset (another pool): compare them by value, the rest bit for bit
                hkn::PhysRecords a = hkn::physicsRecords(doc), c = *np;
                bool strs = a.systems.size() == c.systems.size() && a.bodies.size() == c.bodies.size() && a.shapes.size() == c.shapes.size();
                for (size_t i = 0; strs && i < a.systems.size(); ++i)
                    strs = std::string(a.s(a.systems[i].name)) == c.s(c.systems[i].name), a.systems[i].name = c.systems[i].name = 0;
                for (size_t i = 0; strs && i < a.bodies.size(); ++i)
                    strs = std::string(a.s(a.bodies[i].name)) == c.s(c.bodies[i].name), a.bodies[i].name = c.bodies[i].name = 0;
                for (size_t i = 0; strs && i < a.shapes.size(); ++i)
                    strs = std::string(a.s(a.shapes[i].className)) == c.s(c.shapes[i].className), a.shapes[i].className = c.shapes[i].className = 0;
                ok = strs && same(a.data, c.data) && same(a.systems, c.systems) && same(a.bodies, c.bodies) && same(a.shapes, c.shapes) &&
                     same(a.subparts, c.subparts) && same(a.materials, c.materials) && same(a.f32, c.f32) && same(a.u32, c.u32);
            }
            if (!ok) ++physBad;
        }
        if (++checked % 500 == 0) std::cerr << "\r  " << checked << std::flush;
    }
    for (uint32_t b = 0; b < in.index.blobs.size(); ++b)
        if (in.index.blobs[b].codec == CodecRaw && in.index.blobs[b].size >= 8) {
            const Bytes s = in.stored(b);
            if (hk::isHkx(s.data(), s.size())) ++keptRaw;
        }
    std::cerr << "\n";
    std::cout << "native Havok blobs: " << checked << " (Havok blobs not native: " << kept6 << " little-endian packfiles, " << keptRaw << " raw)\n";
    Kind t;
    for (const auto& [name, k] : kinds) {
        std::cout << "  " << std::left << std::setw(12) << name << std::right << std::setw(6) << k.blobs << " blobs (" << k.anims << " animations, " << k.skels
                  << " skeletons, " << k.phys << " physics): original " << k.original << " bytes, stored " << k.stored << " (native " << k.native << " + tail "
                  << k.tail << ")\n";
        t.blobs += k.blobs, t.original += k.original, t.stored += k.stored, t.native += k.native, t.tail += k.tail;
    }
    std::cout << "  total " << t.blobs << " blobs: original " << t.original << " bytes, stored " << t.stored << " (native " << t.native << " + tail " << t.tail
              << ")\n";
    std::cout << "animations: " << samples << " track samples compared, " << mismatches << " differ; " << animErrors << " animations with errors\n";
    std::cout << "skeletons differing: " << skelBad << ", physics records differing: " << physBad << "\n";
    return mismatches || animErrors || skelBad || physBad ? 1 : 0;
}

struct DumpArchive {
    std::shared_ptr<Psarc> psarc;
    std::optional<Source_> source;
};
inline DumpArchive openArchive(const std::string& arg, const fs::path& keyFile, const fs::path& rap) {
    DumpArchive a;
    std::error_code ec;
    if (!arg.empty() && fs::is_regular_file(arg, ec)) {
        std::ifstream f(arg, std::ios::binary);
        char m[4]{};
        f.read(m, 4);
        if (std::memcmp(m, "PSAR", 4) == 0) {
            a.psarc = std::make_shared<Psarc>(std::make_shared<FileSource>(arg));
            return a;
        }
    }
    const KeyFile keys = KeyFile::loadOrBuiltin(keyFile.empty() ? defaultKeyFile() : keyFile);
    OpenOptions o;
    o.rap = rap;
    o.log = [](const std::string& s) { std::cerr << s << "...\n"; };
    a.source = openSource(arg, keys, o);
    a.psarc = std::make_shared<Psarc>(a.source->data);
    return a;
}

inline int hackpackDump(const std::vector<std::string>& in) {
    fs::path keyFile, rap;
    std::vector<std::string> args;
    std::string match, tsv;
    bool all = false;
    std::string view, geom;
    uint32_t ssaa = 1;
    uint32_t width = 1920, height = 1080;
    for (size_t i = 0; i < in.size(); ++i) {
        if (in[i] == "--keys" && i + 1 < in.size()) keyFile = in[++i];
        else if (in[i] == "--rap" && i + 1 < in.size()) rap = in[++i];
        else if (in[i] == "--match" && i + 1 < in.size()) match = lower(in[++i]);
        else if (in[i] == "--tsv" && i + 1 < in.size()) tsv = in[++i];
        else if (in[i] == "--all") all = true;
        else if (in[i] == "--view" && i + 1 < in.size()) view = in[++i];
        else if (in[i] == "--geom" && i + 1 < in.size()) geom = in[++i];
        else if (in[i] == "--ssaa" && i + 1 < in.size()) ssaa = uint32_t(std::clamp(std::atoi(in[++i].c_str()), 1, 4));
        else if (in[i] == "--size" && i + 1 < in.size()) std::sscanf(in[++i].c_str(), "%ux%u", &width, &height);
        else args.push_back(in[i]);
    }
    if (args.empty()) {
        std::cerr << "cane-extractor --hackpack-dump [--keys FILE] [--rap FILE] info|list|extract|elf|xmb|xmb-all|names|cooked|stats|export|make-keyfile ...\n";
        return 2;
    }
    const std::string cmd = args[0];
    auto arg = [&](size_t i) { return i < args.size() ? args[i] : std::string(); };
    if (cmd == "make-keyfile") {
        if (args.size() < 3) throw std::runtime_error("make-keyfile KEY_VAULT_DIR OUT");
        const KeyFile k = KeyFile::fromKeyVault(arg(1));
        if (const auto m = k.missing(); !m.empty()) throw std::runtime_error("key_vault lacks: " + m);
        std::ofstream(arg(2)) << k.text();
        std::cout << "Wrote " << arg(2) << "\n";
        return 0;
    }
    if (const int r = mediaDump(args); r >= 0) return r;  // Havok / audio (hp_media_dump.h)
    if (cmd == "xmb" && fs::is_regular_file(arg(1)) && arg(2).empty()) {
        const Bytes b = readFile(arg(1));
        std::cout << xmbToText(XmbDoc::parse(b), hackpackXmbNames());
        return 0;
    }
    if (cmd == "pkg-list") {
        const KeyFile keys = KeyFile::loadOrBuiltin(keyFile.empty() ? defaultKeyFile() : keyFile);
        Pkg pkg(std::make_shared<FileSource>(arg(1)), keys);
        std::cout << "content: " << pkg.contentId() << "\n";
        for (const auto& it : pkg.items()) std::cout << std::hex << std::setw(8) << it.flags << std::dec << std::setw(12) << it.size << "  " << it.name << "\n";
        return 0;
    }
    if (cmd == "check-install" || cmd == "rebuild") {
        std::optional<DumpArchive> src;
        if (cmd == "check-install" && args.size() > 2) src = openArchive(arg(2), keyFile, rap);
        if (cmd == "rebuild") {
            Installed in(arg(1));
            const FileRec* f = in.find(arg(2));
            if (!f) throw std::runtime_error("Not in the installation: " + arg(2));
            const Bytes b = in.rebuild(*f);
            std::ofstream(arg(3), std::ios::binary).write(reinterpret_cast<const char*>(b.data()), std::streamsize(b.size()));
            std::cout << "Wrote " << arg(3) << " (" << b.size() << " bytes, sha1 " << sha1(b) << ")\n";
            return 0;
        }
        const size_t bad = checkInstall(arg(1), src ? src->psarc.get() : nullptr, [](size_t d, size_t t, const std::string&) {
            if (d % 500 == 0 || d == t) std::cerr << "\r  " << d << "/" << t << std::flush;
        });
        std::cerr << "\n";
        std::cout << (bad ? "FAILED: " + std::to_string(bad) + " files differ" : std::string("OK: every file rebuilds exactly")) << "\n";
        return bad ? 1 : 0;
    }
    if (cmd == "native-check") return nativeCheck(arg(1));
    if (cmd == "cooked" && fs::is_regular_file(arg(1)) && arg(2).empty()) {
        std::cout << cookedTree(Cooked::parse(readFile(arg(1))));
        return 0;
    }
    auto render = [&](const Cooked& c, const fs::path& out) {
        const LevelDraw D = LevelDraw::build(c, all, geom);
        const float yaw = view == "threequarter" ? 35.0f : view == "side" ? 90.0f : view == "back" ? 180.0f : 0.0f;
        PreviewCamera cam = view.empty() && geom.empty() ? levelCamera(D) : fitCamera(D, view == "top", float(width) / float(height), view == "oblique" ? 35.0f : yaw, view == "oblique" ? 40.0f : 0.0f);
        if (!cam.valid) throw std::runtime_error("the level has no camera");
        const Image im = downsample(renderPreview(D, c.raw, cam, width * ssaa, height * ssaa, geom.empty() ? 0.0f : 0.16f), ssaa);
        const Bytes png = encodePng(im);
        std::ofstream(out, std::ios::binary).write(reinterpret_cast<const char*>(png.data()), std::streamsize(png.size()));
        std::cout << "Rendered " << D.items.size() << " instances (" << D.models.size() << " models, " << D.decodeFailures << " sub-meshes not decoded) to "
                  << out.string() << "\n";
        return 0;
    };
    if (cmd == "skin" && fs::is_regular_file(arg(1)) && args.size() == 3) {
        std::cout << skinReport(Cooked::parse(readFile(arg(1))), arg(2));
        return 0;
    }
    if (cmd == "render" && fs::is_regular_file(arg(1)) && args.size() == 3) return render(Cooked::parse(readFile(arg(1))), arg(2));
    if ((cmd == "scene" || cmd == "meshes") && fs::is_regular_file(arg(1)) && arg(2).empty()) {
        const Cooked c = Cooked::parse(readFile(arg(1)));
        std::cout << (cmd == "scene" ? sceneText(c, hackpackXmbNames()) : meshReport(c));
        return 0;
    }
    DumpArchive a = openArchive(arg(1), keyFile, rap);
    const Psarc& p = *a.psarc;
    auto need = [&](const std::string& path) {
        auto i = p.find(path);
        if (!i) throw std::runtime_error("Not in the archive: " + path);
        return *i;
    };
    if (cmd == "info") {
        if (a.source) {
            auto s = *a.source;
            std::cout << "source: " << s.kind << " " << s.path.string() << "\ncontent: " << s.contentId << "\ntitle: " << s.param["TITLE"]
                      << "\nversion: " << s.param["APP_VER"] << "\nlicense: " << (s.full ? "full" : "trial") << " - " << s.licenseNote
                      << "\nelf: " << s.elf.size() << " bytes, sha1 " << sha1(s.elf) << "\ndata key: found\n";
        }
        std::cout << "archive: PSARC v" << (p.version() >> 16) << "." << (p.version() & 0xFFFF) << " " << p.compression() << ", block "
                  << p.blockSize() << ", flags 0x" << std::hex << p.flags() << std::dec << ", " << p.entries().size() - 1 << " files\n";
        return 0;
    }
    if (cmd == "list") {
        std::ofstream t;
        if (!tsv.empty()) t.open(tsv), t << "path\tsize\tstored\n";
        for (size_t i = 1; i < p.entries().size(); ++i) {
            const auto& e = p.entries()[i];
            if (!match.empty() && lower(e.name).find(match) == std::string::npos) continue;
            if (t.is_open()) t << e.name << '\t' << e.size << '\t' << p.storedSize(i) << '\n';
            else std::cout << std::setw(11) << e.size << "  " << e.name << '\n';
        }
        return 0;
    }
    if (cmd == "elf") {
        if (!a.source) throw std::runtime_error("elf needs the game (a .pkg or the game folder), not a .psarc");
        std::ofstream(arg(2), std::ios::binary).write(reinterpret_cast<const char*>(a.source->elf.data()), std::streamsize(a.source->elf.size()));
        std::cout << "Wrote " << arg(2) << "\n";
        return 0;
    }
    if (cmd == "extract") {
        const fs::path out = arg(2);
        size_t n = 0;
        for (size_t i = 1; i < p.entries().size(); ++i) {
            const auto& e = p.entries()[i];
            if (!match.empty() && lower(e.name).find(match) == std::string::npos) continue;
            const fs::path dst = out / safeRelative(e.name);
            fs::create_directories(dst.parent_path());
            const Bytes b = p.read(i);
            std::ofstream(dst, std::ios::binary).write(reinterpret_cast<const char*>(b.data()), std::streamsize(b.size()));
            ++n;
        }
        std::cout << "Extracted " << n << " files\n";
        return 0;
    }
    if (cmd == "xmb") {
        std::cout << xmbToText(XmbDoc::parse(p.read(need(arg(2)))), hackpackXmbNames());
        return 0;
    }
    if (cmd == "str") {
        XmbNames names = hackpackXmbNames();  // (string keys use the same hash as XMB names)
        if (a.source) addElfStrings(names, a.source->elf);
        const auto t = StringTable::parse(p.read(need(arg(2))));
        if (!t) throw std::runtime_error("Not a string table: " + arg(2));
        for (const auto& [h, text] : t->entries) std::cout << names.name(h) << "\t" << text << "\n";
        return 0;
    }
    if (cmd == "cooked") {
        std::cout << cookedTree(Cooked::parse(p.read(need(arg(2)))));
        return 0;
    }
    if (cmd == "xmb-all" || cmd == "names") {
        XmbNames names = hackpackXmbNames();
        if (a.source) addElfStrings(names, a.source->elf);
        std::map<uint32_t, std::pair<size_t, bool>> unresolved;
        size_t files = 0, failed = 0, total = 0;
        auto one = [&](const std::string& name, const Bytes& b) {
            try {
                const XmbDoc d = XmbDoc::parse(b);
                for (const auto& r : d.roots)
                    xmbCollectNames(r, [&](uint32_t h, bool element) {
                        ++total;
                        if (!names.find(h)) {
                            auto& u = unresolved[h];
                            ++u.first, u.second |= element;
                        }
                    });
                if (cmd == "xmb-all") {
                    fs::path dst = fs::path(arg(2)) / safeRelative(name);
                    dst += ".xml";
                    fs::create_directories(dst.parent_path());
                    std::ofstream(dst) << xmbToText(d, names);
                }
                ++files;
            } catch (const std::exception& e) {
                ++failed;
                std::cerr << name << ": " << e.what() << "\n";
            }
        };
        for (size_t i = 1; i < p.entries().size(); ++i) {
            const auto& e = p.entries()[i];
            const std::string l = lower(e.name);
            if (l.size() > 4 && l.compare(l.size() - 4, 4, ".xmb") == 0) one(e.name, p.read(i));
            else if (l.find(".san.cooked") != std::string::npos) {
                const Cooked c = Cooked::parse(p.read(i));
                for (const auto& r : c.resources)
                    if (XmbDoc::isXmb(r.data.data(), r.data.size())) one(e.name + "/" + r.path, r.data);
            }
        }
        size_t uses = 0;
        for (auto& [h, u] : unresolved) uses += u.first;
        std::cerr << files << " XMB documents, " << failed << " failed, " << unresolved.size() << " unresolved names (" << uses
                  << " of " << total << " uses)\n";
        if (cmd == "names") {
            std::vector<std::pair<size_t, uint32_t>> v;
            for (auto& [h, u] : unresolved) v.push_back({u.first, h});
            std::sort(v.rbegin(), v.rend());
            std::ofstream f;
            if (!arg(2).empty()) f.open(arg(2));
            std::ostream& o = f.is_open() ? f : std::cout;
            for (auto& [n, h] : v) o << (unresolved[h].second ? "E " : "A ") << std::hex << std::setw(8) << std::setfill('0') << h << std::dec << std::setfill(' ') << ' ' << n << '\n';
        }
        return failed ? 1 : 0;
    }
    if (cmd == "stats") {
        std::cout << formatStats(p);
        return 0;
    }
    if (cmd == "scene" || cmd == "meshes") {
        XmbNames names = hackpackXmbNames();
        if (a.source) addElfStrings(names, a.source->elf);
        const Cooked c = Cooked::parse(p.read(need(arg(2))));
        std::cout << (cmd == "scene" ? sceneText(c, names) : meshReport(c));
        return 0;
    }
    if (cmd == "skin") {
        std::cout << skinReport(Cooked::parse(p.read(need(arg(2)))), arg(3));
        return 0;
    }
    if (cmd == "render") return render(Cooked::parse(p.read(need(arg(2)))), arg(3));
    if (cmd == "export") {
        const Cooked c = Cooked::parse(p.read(need(arg(2))));
        const size_t n = exportCooked(c, arg(3));
        const std::string level = Installer::groupName(arg(2));
        const GltfStats g = exportLevelGltf(c, arg(3), geom.empty() ? level : geom, all, geom);
        std::cout << "Exported " << n << " files and " << (geom.empty() ? level : geom) << ".gltf (" << g.nodes << " nodes, " << g.meshes << " meshes, " << g.primitives
                  << " primitives, " << g.triangles << " triangles, " << g.materials << " materials, " << g.textures << " textures, " << g.skins
                  << " skins, " << g.lights << " lights, " << g.cameras << " cameras, " << g.markers << " markers) to " << arg(3) << "\n";
        return 0;
    }
    throw std::runtime_error("Unknown --hackpack-dump command: " + cmd);
}

}  // namespace hp
