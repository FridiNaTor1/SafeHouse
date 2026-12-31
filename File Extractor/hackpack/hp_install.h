#pragma once
// Bentley's Hackpack installation: decrypt -> unpack -> convert into our own little-endian install format, with
// content de-duplication, a manifest and a verify step. Format: Bentley-Release/notes/FORMATS.md "Install format".
//
//  installations/hackpack/
//    installation.json        manifest (schema 1, game "hackpack", asset_version, license trial/full, files+sha256)
//    data/index.hpi           the index: packs, blobs, files (loose / cooked levels), cooked chunk trees, strings
//    data/shared.hpk          blobs used by two or more cooked levels (the 20 stages of a minigame share most art)
//    data/levels/<Level>.hpk  blobs only one cooked level uses
//    data/files.hpk           the loose archive files (scripts, strings, GUI art, ...)
//    data/audio.hpk           streams and banks (.xvag, .at9, .sbnk, .mid, .bus)
//
// Every original file can be rebuilt bit-exactly from the install (rebuildFile); --hackpack-dump check-install does
// that for all of them against the source.
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <future>
#include <thread>

#include "../../ape-common/install_pack.h"
#include "../../platform/install.h"
#include "hp_engine_files.h"
#include "hp_formats.h"
#include "hp_hknative_build.h"
#include "hp_mesh.h"
#include "hp_scene.h"
#include "hp_source.h"
#include "hp_zip.h"
#include "../trophy_pack.h"

namespace hp {

inline constexpr int kAssetVersion = cane::hackpackAssetVersion;  // bump when the install format or a codec changes
// 2: the mesh codecs (MVTX -> HVTX, MIDX -> HIDX, MEDG -> HEDG); 3: HKX packfiles -> little-endian (codec 6);
// 4: Havok files the runtime reads -> our native tables (codec 7, ape-common/havok_native.h; Bentley-Release needs it);
// 5: every cooked level's native scene table (codec 8, HSCN, hp_scene.h; the file record names it; Bentley-Release
//    reads its render data in the stored forms: notes/FORMATS.md "Native render data"); 6: the scene table keeps the
//    instances nested in another kind's chunk (a point's splines: System Cracker's moving lasers and fields);
// 7: data/mem/Falloff.Bmp (the engine's default falloff ramp, hp_engine_files.h). An install from version
//    cane::hackpackUpgradableFrom (6) on is upgraded in place (upgradeHackpack: the executable's files and the
//    manifest); an older one is reinstalled.
inline constexpr const char* kExtractorVersion = "0.1.0";

inline fs::path defaultKeyFile() {
    if (const char* e = std::getenv("SAFEHOUSE_PS3_KEYS"); e && *e) return fs::path(e);
    return cane::userPaths().config / "keys" / "ps3-keys.txt";
}

// ---------------------------------------------------------------- codecs (all lossless; XMB and GTF keep the size)
// 6: Havok packfile -> little-endian (ape-common/hkx.h); 7: Havok file -> native tables + what rebuilds it (ape-common/havok_native.h)
// 8: a cooked level's native scene table (HSCN, hp_scene.h): derived data, not an original file's part (its "original"
// is itself; check-install rebuilds the files from their nodes, which never name it)
enum Codec : uint16_t { CodecRaw = 0, CodecXmb = 1, CodecGtf = 2, CodecVtx = 3, CodecIdx = 4, CodecEdge = 5, CodecHkx = 6, CodecHkn = 7, CodecScene = 8 };
inline const char* codecName(uint16_t c) {
    static const char* n[] = {"raw", "xmb", "gtf", "mesh-vertices", "mesh-indices", "edge-geometry", "hkx", "hkx-native", "scene-table"};
    return c < 9 ? n[c] : "?";
}

// GTF -> HTEX (gtfToHtex / htexToGtf): hp_formats.h

// mesh codecs need the sub-mesh's MHDR (its vertex declaration); the stored form carries what decoding needs
inline Bytes encode(Codec c, const Bytes& original, const MeshHeader* mhdr = nullptr) {
    switch (c) {
        case CodecXmb: return XmbDoc::toLittleEndian(original);
        case CodecGtf: return gtfToHtex(original);
        case CodecVtx: {
            auto b = mhdr ? mvtxToHvtx(original, *mhdr) : std::nullopt;
            if (!b) throw std::runtime_error("layout");
            return *b;
        }
        case CodecIdx: return midxToHidx(original, mhdr ? mhdr->primitiveType : 0);
        case CodecEdge: {
            auto b = mhdr ? medgToHedg(original, *mhdr) : std::nullopt;
            if (!b) throw std::runtime_error("layout");
            return *b;
        }
        case CodecHkx:
            if (auto le = hk::packfileSwapped(original)) return *le;
            throw std::runtime_error("HKX: not convertible");
        case CodecHkn:
            if (auto n = hkn::buildNative(original)) return *n;
            throw std::runtime_error("HKX: nothing the runtime reads");
        default: return original;
    }
}
inline Bytes decode(Codec c, const Bytes& stored) {
    switch (c) {
        case CodecXmb: return XmbDoc::toBigEndian(stored);
        case CodecGtf: return htexToGtf(stored);
        case CodecVtx: return hvtxToMvtx(stored);
        case CodecIdx: return hidxToMidx(stored);
        case CodecEdge: return hedgToMedg(stored);
        case CodecHkx:
            if (auto be = hk::packfileSwapped(stored)) return *be;
            throw std::runtime_error("HKX: damaged little-endian packfile");
        case CodecScene: return stored;
        case CodecHkn: {
            uint32_t tc = 0;
            Bytes form = hkn::tailForm(stored, &tc);
            if (tc != CodecRaw && tc != CodecHkx) throw std::runtime_error("HKN1: unknown tail codec");
            return decode(Codec(tc), form);
        }
        default: return stored;
    }
}
// the codec for a loose file / a cooked leaf chunk (mhdr: the MHDR beside an MVTX / MIDX / MEDG)
inline Codec codecFor(const Bytes& data, std::string_view leafTag, const MeshHeader* mhdr = nullptr) {
    if (XmbDoc::isXmb(data.data(), data.size()) && std::memcmp(data.data(), "XMLB", 4) == 0) return CodecXmb;
    if (leafTag == "TGTF" && Gtf::parse(data.data(), data.size())) return CodecGtf;
    if (mhdr && leafTag == "MVTX") return CodecVtx;
    if (mhdr && leafTag == "MIDX") return CodecIdx;
    if (mhdr && leafTag == "MEDG") return CodecEdge;
    if (hk::isHkx(data.data(), data.size())) return CodecHkn;  // (falls back to codec 6 / raw: see Installer::addBlob)
    return CodecRaw;
}

// ---------------------------------------------------------------- index structures
struct BlobRec {
    uint16_t pack = 0, codec = 0;
    uint32_t flags = 0;
    uint64_t offset = 0, size = 0, originalSize = 0;
};
struct FileRec {
    uint32_t path = 0, kind = 0;  // kind 0 loose (first = blob), 1 cooked (first = node, count = nodes)
    uint32_t first = 0, count = 0;
    uint64_t originalSize = 0;
    uint8_t sha1[20]{};
    uint32_t table = 0;           // (cooked, asset version 5) its native scene table's blob + 1; 0 none
};
struct NodeRec {
    char tag[4]{};
    uint32_t size = 0;      // the original size field
    uint32_t children = 0;  // direct children (containers)
    uint32_t blob = 0xFFFFFFFF;
};

class Index {
public:
    std::vector<std::string> packs;
    std::vector<BlobRec> blobs;
    std::vector<FileRec> files;
    std::vector<NodeRec> nodes;
    std::string strings;
    uint32_t addString(const std::string& s) {
        const uint32_t o = uint32_t(strings.size());
        strings += s;
        strings += '\0';
        return o;
    }
    const char* str(uint32_t o) const { return strings.c_str() + o; }
    Bytes serialize() const {
        Bytes b;
        auto u32 = [&](uint32_t v) {
            for (int i = 0; i < 4; ++i) b.push_back(uint8_t(v >> (8 * i)));
        };
        auto u64 = [&](uint64_t v) {
            for (int i = 0; i < 8; ++i) b.push_back(uint8_t(v >> (8 * i)));
        };
        b.insert(b.end(), {'H', 'P', 'I', '1'});
        u32(1);
        u32(uint32_t(packs.size())), u32(uint32_t(blobs.size())), u32(uint32_t(files.size())), u32(uint32_t(nodes.size()));
        u32(uint32_t(strings.size())), u32(0);
        std::string packNames;
        for (const auto& p : packs) packNames += p + '\0';
        u32(uint32_t(packNames.size())), u32(0);
        b.insert(b.end(), packNames.begin(), packNames.end());
        while (b.size() % 8) b.push_back(0);
        for (const auto& r : blobs) {
            b.push_back(uint8_t(r.pack)), b.push_back(uint8_t(r.pack >> 8)), b.push_back(uint8_t(r.codec)), b.push_back(uint8_t(r.codec >> 8));
            u32(r.flags), u64(r.offset), u64(r.size), u64(r.originalSize);
        }
        for (const auto& f : files) {
            u32(f.path), u32(f.kind), u32(f.first), u32(f.count), u64(f.originalSize);
            b.insert(b.end(), f.sha1, f.sha1 + 20);
            u32(f.table);
        }
        for (const auto& n : nodes) {
            b.insert(b.end(), n.tag, n.tag + 4);
            u32(n.size), u32(n.children), u32(n.blob);
        }
        b.insert(b.end(), strings.begin(), strings.end());
        return b;
    }
    static Index parse(const Bytes& b) {
        Index x;
        if (b.size() < 40 || std::memcmp(b.data(), "HPI1", 4) != 0 || le32(&b[4]) != 1) throw std::runtime_error("Not a Hackpack index");
        const uint32_t np = le32(&b[8]), nb = le32(&b[12]), nf = le32(&b[16]), nn = le32(&b[20]), ns = le32(&b[24]), pn = le32(&b[32]);
        size_t o = 40;
        auto need = [&](size_t n) {
            if (o + n > b.size()) throw std::runtime_error("Damaged Hackpack index");
        };
        need(pn);
        for (size_t s = o; s < o + pn;) {
            const std::string n(reinterpret_cast<const char*>(&b[s]));
            x.packs.push_back(n);
            s += n.size() + 1;
        }
        if (x.packs.size() != np) throw std::runtime_error("Damaged Hackpack index (packs)");
        o += pn;
        while (o % 8) ++o;
        auto u64 = [&](size_t p) { return uint64_t(le32(&b[p])) | uint64_t(le32(&b[p + 4])) << 32; };
        need(size_t(nb) * 32);
        for (uint32_t i = 0; i < nb; ++i, o += 32) x.blobs.push_back({le16(&b[o]), le16(&b[o + 2]), le32(&b[o + 4]), u64(o + 8), u64(o + 16), u64(o + 24)});
        need(size_t(nf) * 48);
        for (uint32_t i = 0; i < nf; ++i, o += 48) {
            FileRec f{le32(&b[o]), le32(&b[o + 4]), le32(&b[o + 8]), le32(&b[o + 12]), u64(o + 16), {}, le32(&b[o + 44])};
            std::memcpy(f.sha1, &b[o + 24], 20);
            x.files.push_back(f);
        }
        need(size_t(nn) * 16);
        for (uint32_t i = 0; i < nn; ++i, o += 16) {
            NodeRec n;
            std::memcpy(n.tag, &b[o], 4);
            n.size = le32(&b[o + 4]), n.children = le32(&b[o + 8]), n.blob = le32(&b[o + 12]);
            x.nodes.push_back(n);
        }
        need(ns);
        x.strings.assign(reinterpret_cast<const char*>(&b[o]), ns);
        return x;
    }
};

// reads blobs of an installation
class Installed {
public:
    explicit Installed(const fs::path& root) : m_root(root) {
        index = Index::parse(readFile(root / "data" / "index.hpi"));
        for (const auto& p : index.packs) m_packs.push_back(std::make_unique<FileSource>(root / "data" / p));
    }
    Index index;
    Bytes stored(uint32_t blob) const {
        const auto& r = index.blobs.at(blob);
        Bytes b = m_packs.at(r.pack)->readRange(r.offset, size_t(r.size));
        if (r.flags & ape::kBlobLz4) return ape::DecompressBlob(b.data(), b.size());
        return b;
    }
    Bytes original(uint32_t blob) const { return decode(Codec(index.blobs.at(blob).codec), stored(blob)); }
    // the original archive file, rebuilt from the install
    Bytes rebuild(const FileRec& f) const {
        if (f.kind == 0) return original(f.first);
        Bytes out;
        out.reserve(size_t(f.originalSize));
        uint32_t i = f.first;
        std::function<void()> node = [&] {
            const NodeRec& n = index.nodes.at(i++);
            out.insert(out.end(), n.tag, n.tag + 4);
            for (int k = 0; k < 4; ++k) out.push_back(uint8_t(n.size >> (8 * k)));
            if (n.blob != 0xFFFFFFFF) {
                const Bytes b = original(n.blob);
                out.insert(out.end(), b.begin(), b.end());
            } else {
                for (uint32_t c = 0; c < n.children; ++c) node();
            }
        };
        node();
        return out;
    }
    const FileRec* find(const std::string& path) const {
        const std::string want = lower(path);
        for (const auto& f : index.files)
            if (lower(index.str(f.path)) == want || lower(index.str(f.path)) == "/" + want) return &f;
        return nullptr;
    }

private:
    fs::path m_root;
    std::vector<std::unique_ptr<FileSource>> m_packs;
};

// ---------------------------------------------------------------- the installer
struct InstallReport {
    size_t files = 0, cookedLevels = 0, blobs = 0, sharedBlobs = 0, nodes = 0, compressedBlobs = 0;
    uint64_t originalBytes = 0, storedBytes = 0, uniqueBytes = 0;   // uniqueBytes: one copy of each blob's original
    std::map<std::string, std::pair<size_t, size_t>> codecs;  // name -> (blobs, bytes)
    std::map<std::string, size_t> fallbacks;                   // leaf tag -> blobs a codec could not convert exactly (kept raw)
    std::map<std::string, size_t> havokKept;                   // leaf tag -> Havok blobs without native tables (nothing the runtime reads)
};

// What differs between the games that use this format (the defaults are Bentley's Hackpack's, whose install stays
// byte-identical): Sly 4 compresses its blobs and names its level packs from its own paths.
struct InstallerOptions {
    int compressLevel = 0;        // > 0: LZ4HC level for every stored form that shrinks (ape::CompressBlob, flag kBlobLz4)
    unsigned workers = 4;
    std::function<bool(const std::string& name)> isCooked;    // default: the extension "san.cooked"
    std::function<bool(const std::string& ext)> isAudio;      // default: .xvag .at9 .sbnk .mid .bus
    std::function<std::string(const std::string&)> groupName; // default: Installer::groupName
};

class Installer {
public:
    using Progress = std::function<void(const std::string& stage, size_t done, size_t total, const std::string& item)>;
    Installer(const Psarc& p, const fs::path& out, Progress progress, InstallerOptions options = {})
        : m_psarc(p), m_out(out), m_progress(std::move(progress)), m_options(std::move(options)) {
        if (!m_options.isCooked) m_options.isCooked = [](const std::string& n) { return extOf(n) == "san.cooked"; };
        if (!m_options.isAudio)
            m_options.isAudio = [](const std::string& e) { return e == "xvag" || e == "at9" || e == "sbnk" || e == "mid" || e == "bus"; };
        if (!m_options.groupName) m_options.groupName = [](const std::string& n) { return groupName(n); };
    }

    InstallReport run() {
        fs::create_directories(m_out / "data" / "levels");
        const fs::path poolPath = m_out / "data" / "pool.tmp";
        m_pool.open(poolPath, std::ios::binary | std::ios::trunc);
        if (!m_pool) throw std::runtime_error("Cannot write " + poolPath.string());
        const auto& entries = m_psarc.entries();
        const size_t total = entries.size() - 1;
        // Workers read, parse, hash and convert (each distinct blob once: the first worker to meet it claims it); the
        // blobs are added to the pool in archive order, so the output is deterministic.
        const unsigned workers = std::max(1u, std::min(m_options.workers, std::max(1u, std::thread::hardware_concurrency())));
        std::vector<Job> ring(workers + 2);
        std::mutex m;
        std::condition_variable cv;
        size_t nextFetch = 1, nextCommit = 1;
        std::atomic<bool> stop{false};
        std::vector<std::thread> pool;
        for (unsigned w = 0; w < workers; ++w)
            pool.emplace_back([&] {
                while (true) {
                    size_t idx;
                    {
                        std::unique_lock lock(m);
                        cv.wait(lock, [&] { return stop || nextFetch > total || nextFetch < nextCommit + ring.size(); });
                        if (stop || nextFetch > total) return;
                        idx = nextFetch++;
                    }
                    Job j;
                    j.index = idx;
                    try {
                        prepareJob(j, entries[idx].name, m_psarc.read(idx), stop);
                    } catch (...) {
                        j.error = std::current_exception();
                    }
                    j.ready = true;
                    std::lock_guard lock(m);
                    ring[idx % ring.size()] = std::move(j);
                    cv.notify_all();
                }
            });
        try {
            for (size_t i = 1; i <= total; ++i) {
                Job j;
                {
                    std::unique_lock lock(m);
                    cv.wait(lock, [&] { return ring[i % ring.size()].ready && ring[i % ring.size()].index == i; });
                    j = std::move(ring[i % ring.size()]);
                    ring[i % ring.size()] = Job{};
                    ++nextCommit;
                    cv.notify_all();
                }
                const std::string& name = entries[i].name;
                if (j.error) try {
                    std::rethrow_exception(j.error);
                } catch (const std::bad_alloc&) {
                    throw;
                } catch (const std::exception& e) {
                    throw std::runtime_error(name + ": " + e.what());
                }
                if (m_progress) m_progress("unpack", i - 1, total, name);
                if (j.cooked) addCooked(name, j);
                else addLoose(name, j);
            }
        } catch (...) {
            {
                std::lock_guard lock(m);
                stop = true;
            }
            cv.notify_all();
            for (auto& t : pool) t.join();
            throw;
        }
        for (auto& t : pool) t.join();
        m_pool.close();
        writePacks(poolPath);
        fs::remove(poolPath);
        const Bytes idx = m_index.serialize();
        std::ofstream(m_out / "data" / "index.hpi", std::ios::binary).write(reinterpret_cast<const char*>(idx.data()), std::streamsize(idx.size()));
        m_report.blobs = m_index.blobs.size();
        m_report.nodes = m_index.nodes.size();
        return m_report;
    }

private:
    // a blob in its stored form, made once per (content, codec context) by the worker that met it first
    struct Prepared {
        uint16_t codec = CodecRaw;
        uint32_t flags = 0;
        Bytes stored;
        uint64_t originalSize = 0;
        bool fellBack = false, havokKept = false;   // (counted under the committing leaf's tag)
    };
    using PreparedFuture = std::shared_future<std::shared_ptr<const Prepared>>;
    struct Leaf {
        std::string sha, claim;   // content hash (the dedupe key) and the claim key (hash + codec context)
        PreparedFuture prepared;
    };
    struct Node {
        NodeRec rec;
        uint32_t leaf = 0xFFFFFFFF;   // index into Job::leaves
        std::string tag;
    };
    struct Job {
        size_t index = 0;
        bool ready = false, cooked = false;
        std::exception_ptr error;
        std::vector<Node> nodes;      // cooked: depth-first; loose: none
        std::vector<Leaf> leaves;     // loose: one
        uint64_t originalSize = 0;
        uint8_t sha1[20]{};
        std::optional<Bytes> table;   // cooked: its scene table (already checked against the walk)
        std::string tableWhy;         // ... or why it has none
        Bytes tableStored;            // the table's stored form, flags
        uint32_t tableFlags = 0;
    };

    static void shaBytes(uint8_t out[20], const std::string& hex) {
        for (int i = 0; i < 20; ++i) out[i] = uint8_t(std::stoul(hex.substr(size_t(2 * i), 2), nullptr, 16));
    }
    void compress(Bytes& stored, uint32_t& flags) const {
        if (m_options.compressLevel <= 0) return;
        Bytes z = ape::CompressBlob(stored, m_options.compressLevel);
        if (!z.empty()) stored = std::move(z), flags |= ape::kBlobLz4;
    }
    // the codec choice and round trip of the original addBlob (a codec is used only when decoding gives the original)
    Prepared prepare(const Bytes& original, std::string_view leafTag, const MeshHeader* mhdr) const {
        Prepared p;
        p.originalSize = original.size();
        Codec c = codecFor(original, leafTag, mhdr);
        Bytes stored;
        // a Havok file the runtime does not read (scenes, the 2010 packfile) stays a little-endian packfile / as it is
        if (c == CodecHkn) {
            try {
                stored = encode(c, original, mhdr);
                if (decode(c, stored) != original) throw std::runtime_error("round trip");
            } catch (const std::bad_alloc&) {
                throw;
            } catch (...) {
                p.havokKept = true;
                c = hk::isBigEndianPackfile(original.data(), original.size()) ? CodecHkx : CodecRaw;
                stored.clear();
            }
        }
        if (c != CodecHkn) try {
            stored = encode(c, original, mhdr);
            if (decode(c, stored) != original) throw std::runtime_error("round trip");
        } catch (const std::bad_alloc&) {
            throw;
        } catch (...) {
            p.fellBack = true;
            c = CodecRaw;  // keep anything a codec cannot convert exactly as it is
            stored = original;
        }
        p.codec = c;
        compress(stored, p.flags);
        p.stored = std::move(stored);
        return p;
    }
    // the first worker to claim (content, context) prepares it; the others share its future
    Leaf claimLeaf(const Bytes& original, std::string_view leafTag, const MeshHeader* mhdr, const uint8_t* mhdrBytes, size_t mhdrSize) {
        Leaf leaf;
        leaf.sha = sha1(original);
        leaf.claim = leaf.sha;
        // (the codec depends on the tag only for these, and on the MHDR beside the mesh streams)
        if (leafTag == "TGTF" || leafTag == "MVTX" || leafTag == "MIDX" || leafTag == "MEDG") {
            leaf.claim += ':';
            leaf.claim += leafTag;
            if (mhdr && mhdrBytes) leaf.claim += ':' + cane::sha1Hex(mhdrBytes, mhdrSize);
        }
        std::promise<std::shared_ptr<const Prepared>> promise;
        bool owner = false;
        {
            std::lock_guard lock(m_claimLock);
            auto [it, inserted] = m_claims.try_emplace(leaf.claim);
            if (inserted) {
                it->second = promise.get_future().share();
                owner = true;
            }
            leaf.prepared = it->second;
        }
        if (owner) {
            try {
                promise.set_value(std::make_shared<const Prepared>(prepare(original, leafTag, mhdr)));
            } catch (...) {
                promise.set_exception(std::current_exception());
                throw;
            }
        }
        return leaf;
    }
    void releaseClaim(const Leaf& leaf) {
        std::lock_guard lock(m_claimLock);
        if (auto it = m_claims.find(leaf.claim); it != m_claims.end()) it->second = PreparedFuture{};   // (the key stays claimed)
    }

    void prepareJob(Job& j, const std::string& name, Bytes data, const std::atomic<bool>& stop) {
        if (!m_options.isCooked(name)) {
            j.originalSize = data.size();
            j.leaves.push_back(claimLeaf(data, "", nullptr, nullptr, 0));
            shaBytes(j.sha1, j.leaves.back().sha);
            return;
        }
        const Cooked c = Cooked::parse(std::move(data));
        j.cooked = true;
        j.originalSize = c.raw.size();
        shaBytes(j.sha1, sha1(c.raw));
        std::function<void(const CookedChunk&, const MeshHeader*, const CookedChunk*)> node = [&](const CookedChunk& ch, const MeshHeader* mhdr,
                                                                                                const CookedChunk* mhdrChunk) {
            if (stop) throw std::runtime_error("stopped");
            Node n;
            std::memcpy(n.rec.tag, ch.tag, 4);
            n.rec.size = ch.size;
            n.tag = std::string(ch.name());
            const size_t at = j.nodes.size();
            j.nodes.push_back(std::move(n));
            if (ch.container) {
                j.nodes[at].rec.children = uint32_t(ch.children.size());
                std::optional<MeshHeader> h;  // a sub-mesh (SMSH): its MHDR describes the MVTX / MIDX / MEDG beside it
                const CookedChunk* hc = nullptr;
                if (ch.name() == "SMSH")
                    for (const auto& k : ch.children)
                        if (k.name() == "MHDR") h = MeshHeader::parse(&c.raw[k.payloadOffset()], k.payloadSize()), hc = &k;
                for (const auto& k : ch.children) node(k, h ? &*h : nullptr, h ? hc : nullptr);
            } else {
                const Bytes payload(c.raw.begin() + ch.payloadOffset(), c.raw.begin() + ch.end());
                j.nodes[at].leaf = uint32_t(j.leaves.size());
                j.leaves.push_back(claimLeaf(payload, ch.name(), mhdr, mhdrChunk ? &c.raw[mhdrChunk->payloadOffset()] : nullptr,
                                             mhdrChunk ? mhdrChunk->payloadSize() : 0));
            }
        };
        for (const auto& r : c.roots) node(r, nullptr, nullptr);
        // its native scene table, checked against the chunk walk (a level whose table would differ keeps none: the
        // runtime walks its tree then)
        try {
            Bytes table = sceneTableBuild(c);
            const std::string why = sceneTableCheck(c, table);
            if (!why.empty()) throw std::runtime_error(why);
            j.tableStored = table;
            compress(j.tableStored, j.tableFlags);
            j.table = std::move(table);
        } catch (const std::bad_alloc&) {
            throw;
        } catch (const std::exception& e) {
            j.tableWhy = e.what();
        }
    }

   public:
    static std::string groupName(const std::string& archivePath) {
        // "/Levels/SystemCracker/SystemCrackerA/All_Combined.san.cooked" -> "SystemCracker_SystemCrackerA"
        std::string p = archivePath;
        for (auto& c : p)
            if (c == '\\') c = '/';
        std::vector<std::string> parts;
        std::stringstream ss(p);
        for (std::string s; std::getline(ss, s, '/');)
            if (!s.empty()) parts.push_back(s);
        std::string n;
        for (size_t i = (parts.size() > 1 && lower(parts[0]) == "levels") ? 1 : 0; i + 1 < parts.size(); ++i) n += (n.empty() ? "" : "_") + parts[i];
        if (parts.size() && lower(parts.back()) != "all_combined.san.cooked") {
            std::string f = parts.back();
            if (auto d = lower(f).find(".san.cooked"); d != std::string::npos) f.resize(d);
            n += (n.empty() ? "" : "_") + f;
        }
        for (auto& c : n)
            if (!std::isalnum((unsigned char)c) && c != '_' && c != '-') c = '_';
        return n.empty() ? "level" : n;
    }
   private:
    struct PoolBlob {
        uint64_t poolOffset = 0, size = 0;
        std::set<int> groups;  // which cooked levels use it (-1 loose files, -2 audio)
    };
    // a leaf of the job being committed: the blob it names (a new one in the pool the first time its content is seen)
    uint32_t commitLeaf(const Leaf& leaf, std::string_view leafTag, int group) {
        if (auto it = m_byHash.find(leaf.sha); it != m_byHash.end()) {
            m_poolBlobs[it->second].groups.insert(group);
            releaseClaim(leaf);
            return it->second;
        }
        const std::shared_ptr<const Prepared> p = leaf.prepared.get();
        releaseClaim(leaf);
        if (p->havokKept) ++m_report.havokKept[std::string(leafTag)];
        if (p->fellBack) ++m_report.fallbacks[std::string(leafTag)];
        const uint32_t id = uint32_t(m_index.blobs.size());
        BlobRec r;
        r.codec = p->codec, r.flags = p->flags, r.size = p->stored.size(), r.originalSize = p->originalSize;
        m_index.blobs.push_back(r);
        PoolBlob pb;
        pb.poolOffset = m_poolSize, pb.size = p->stored.size();
        pb.groups.insert(group);
        m_poolBlobs.push_back(pb);
        m_pool.write(reinterpret_cast<const char*>(p->stored.data()), std::streamsize(p->stored.size()));
        if (!m_pool) throw std::runtime_error("Write error (disk full?)");
        m_poolSize += p->stored.size();
        m_byHash.emplace(leaf.sha, id);
        if (p->flags & ape::kBlobLz4) ++m_report.compressedBlobs;
        m_report.uniqueBytes += p->originalSize;
        auto& cr = m_report.codecs[codecName(p->codec)];
        ++cr.first, cr.second += p->originalSize;
        return id;
    }
    // derived data stored beside the originals (a scene table): no codec round trip, no original to rebuild
    uint32_t addDerivedBlob(const Bytes& data, const Bytes& stored, uint32_t flags, Codec c, int group) {
        const std::string key = std::string(codecName(c)) + ":" + sha1(data);
        if (auto it = m_byHash.find(key); it != m_byHash.end()) {
            m_poolBlobs[it->second].groups.insert(group);
            return it->second;
        }
        const uint32_t id = uint32_t(m_index.blobs.size());
        BlobRec r;
        r.codec = c, r.flags = flags, r.size = stored.size(), r.originalSize = data.size();
        m_index.blobs.push_back(r);
        PoolBlob pb;
        pb.poolOffset = m_poolSize, pb.size = stored.size();
        pb.groups.insert(group);
        m_poolBlobs.push_back(pb);
        m_pool.write(reinterpret_cast<const char*>(stored.data()), std::streamsize(stored.size()));
        if (!m_pool) throw std::runtime_error("Write error (disk full?)");
        m_poolSize += stored.size();
        m_byHash.emplace(key, id);
        if (flags & ape::kBlobLz4) ++m_report.compressedBlobs;
        auto& cr = m_report.codecs[codecName(c)];
        ++cr.first, cr.second += data.size();
        return id;
    }
    void addLoose(const std::string& name, const Job& j) {
        FileRec f;
        f.path = m_index.addString(name);
        f.kind = 0;
        f.first = commitLeaf(j.leaves.at(0), "", m_options.isAudio(extOf(name)) ? -2 : -1);
        f.originalSize = j.originalSize;
        std::memcpy(f.sha1, j.sha1, 20);
        m_index.files.push_back(f);
        ++m_report.files, m_report.originalBytes += j.originalSize;
    }
    void addCooked(const std::string& name, const Job& j) {
        const int group = int(m_groups.size());
        m_groups.push_back(m_options.groupName(name));
        for (size_t i = 0; i + 1 < m_groups.size(); ++i)
            if (m_groups[i] == m_groups.back()) m_groups.back() += "_" + std::to_string(group);
        FileRec f;
        f.path = m_index.addString(name);
        f.kind = 1;
        f.first = uint32_t(m_index.nodes.size());
        for (const Node& n : j.nodes) {
            NodeRec r = n.rec;
            if (n.leaf != 0xFFFFFFFF) r.blob = commitLeaf(j.leaves.at(n.leaf), n.tag, group);
            m_index.nodes.push_back(r);
        }
        f.count = uint32_t(m_index.nodes.size() - f.first);
        if (j.table) f.table = addDerivedBlob(*j.table, j.tableStored, j.tableFlags, CodecScene, group) + 1;
        else ++m_report.fallbacks[std::string("HSCN: ") + j.tableWhy];
        f.originalSize = j.originalSize;
        std::memcpy(f.sha1, j.sha1, 20);
        m_index.files.push_back(f);
        ++m_report.files, ++m_report.cookedLevels, m_report.originalBytes += j.originalSize;
    }
    void writePacks(const fs::path& poolPath) {
        // pack per blob: shared (2+ levels), its level, files, audio
        m_index.packs = {"shared.hpk", "files.hpk", "audio.hpk"};
        for (const auto& g : m_groups) m_index.packs.push_back("levels/" + g + ".hpk");
        std::vector<std::ofstream> outs(m_index.packs.size());
        std::vector<uint64_t> sizes(m_index.packs.size(), 0);
        for (size_t p = 0; p < outs.size(); ++p) {
            outs[p].open(m_out / "data" / m_index.packs[p], std::ios::binary | std::ios::trunc);
            if (!outs[p]) throw std::runtime_error("Cannot write " + m_index.packs[p]);
            const char hdr[16] = {'H', 'P', 'K', '1', 1, 0, 0, 0, 16, 0, 0, 0, 0, 0, 0, 0};
            outs[p].write(hdr, 16);
            sizes[p] = 16;
        }
        std::ifstream pool(poolPath, std::ios::binary);
        Bytes buf;
        for (size_t b = 0; b < m_poolBlobs.size(); ++b) {
            const auto& pb = m_poolBlobs[b];
            uint16_t pack;
            int levels = 0, onlyLevel = -1;
            bool loose = false, audio = false;
            for (int g : pb.groups) {
                if (g >= 0) ++levels, onlyLevel = g;
                else if (g == -1) loose = true;
                else audio = true;
            }
            if (levels >= 2 || (levels == 1 && (loose || audio))) pack = 0, ++m_report.sharedBlobs;
            else if (levels == 1) pack = uint16_t(3 + onlyLevel);
            else pack = audio && !loose ? 2 : 1;
            buf.resize(size_t(pb.size));
            pool.seekg(std::streamoff(pb.poolOffset));
            pool.read(reinterpret_cast<char*>(buf.data()), std::streamsize(buf.size()));
            if (!pool) throw std::runtime_error("Pool read error");
            auto& r = m_index.blobs[b];
            r.pack = pack, r.offset = sizes[pack];
            outs[pack].write(reinterpret_cast<const char*>(buf.data()), std::streamsize(buf.size()));
            sizes[pack] += buf.size();
            const size_t pad = (16 - sizes[pack] % 16) % 16;
            static const char zeros[16]{};
            outs[pack].write(zeros, std::streamsize(pad));
            sizes[pack] += pad;
            if (m_progress && b % 4096 == 0) m_progress("pack", b, m_poolBlobs.size(), m_index.packs[pack]);
        }
        for (size_t p = 0; p < outs.size(); ++p) {
            outs[p].close();
            if (!outs[p]) throw std::runtime_error("Write error in " + m_index.packs[p]);
            m_report.storedBytes += sizes[p];
        }
    }

    const Psarc& m_psarc;
    fs::path m_out;
    Progress m_progress;
    InstallerOptions m_options;
    std::mutex m_claimLock;
    std::unordered_map<std::string, PreparedFuture> m_claims;
    Index m_index;
    std::ofstream m_pool;
    uint64_t m_poolSize = 0;
    std::vector<PoolBlob> m_poolBlobs;
    std::unordered_map<std::string, uint32_t> m_byHash;
    std::vector<std::string> m_groups;
    InstallReport m_report;
};

// every original file rebuilt from the install and compared with the archive (or with the recorded SHA-1s)
inline size_t checkInstall(const fs::path& root, const Psarc* source, const std::function<void(size_t, size_t, const std::string&)>& progress,
                           unsigned workers = 1) {
    Installed in(root);
    std::atomic<size_t> bad{0}, next{0}, done{0};
    std::mutex lock;
    auto work = [&] {
        for (size_t i; (i = next++) < in.index.files.size();) {
            const FileRec& f = in.index.files[i];
            const std::string name = in.index.str(f.path);
            bool ok = false;
            try {
                const Bytes b = in.rebuild(f);
                std::string h = sha1(b), want;
                for (int k = 0; k < 20; ++k) {
                    char x[3];
                    std::snprintf(x, sizeof x, "%02x", f.sha1[k]);
                    want += x;
                }
                ok = h == want && b.size() == f.originalSize;
                if (ok && source) {
                    const auto idx = source->find(name);
                    ok = idx && source->read(*idx) == b;
                }
            } catch (const std::bad_alloc&) {
                throw;
            } catch (const std::exception&) {
                ok = false;
            }
            std::lock_guard l(lock);
            if (!ok) {
                ++bad;
                std::cerr << "MISMATCH " << name << "\n";
            }
            if (progress) progress(++done, in.index.files.size(), name);
        }
    };
    if (workers <= 1) work();
    else {
        std::vector<std::thread> threads;
        std::exception_ptr error;
        for (unsigned w = 0; w < workers; ++w)
            threads.emplace_back([&] {
                try {
                    work();
                } catch (...) {
                    std::lock_guard l(lock);
                    error = std::current_exception();
                    next = in.index.files.size();
                }
            });
        for (auto& t : threads) t.join();
        if (error) std::rethrow_exception(error);
    }
    if (source && in.index.files.size() != source->entries().size() - 1) {
        std::cerr << "file count differs: install " << in.index.files.size() << ", archive " << source->entries().size() - 1 << "\n";
        ++bad;
    }
    return bad;
}

// the whole install: source -> installation folder (transactional), manifest with SHA-256s
struct InstallOptions {
    fs::path source;  // see openSource
    fs::path output;
    fs::path keyFile;
    fs::path rap;
    bool requireFull = false;
    bool validateOnly = false;
    bool fullReinstall = false;  // --reinstall: never upgrade in place
    std::function<void(const std::string&, size_t, size_t, const std::string&)> progress;
};
// the manifest's "files" entries for data/mem/* replaced by what is on disk now
inline void refreshEngineFileEntries(const fs::path& out, cane::json& manifest) {
    cane::json files = cane::json::array();
    for (const auto& f : manifest.at("files"))
        if (f.value("path", std::string{}).rfind("data/mem/", 0) != 0) files.push_back(f);
    std::vector<fs::path> mem;
    std::error_code ec;
    for (auto& e : fs::directory_iterator(out / "data" / "mem", ec))
        if (e.is_regular_file() && e.path().extension() != ".tmp") mem.push_back(e.path());
    for (const auto& f : mem) files.push_back({{"path", cane::utf8(fs::relative(f, out))}, {"size", fs::file_size(f)}, {"sha256", cane::hashFile(f)}});
    std::sort(files.begin(), files.end(), [](const cane::json& a, const cane::json& b) { return a.value("path", std::string{}) < b.value("path", std::string{}); });
    manifest["files"] = files;
}

// An install from cane::hackpackUpgradableFrom on, same executable: only what changed since is written (the
// executable's embedded files, data/mem: 7 added Falloff.Bmp), then the manifest. The packs stay as they are.
// Returns false when the install cannot be upgraded (then it is reinstalled).
// Optional PS3 artwork for the launcher's shortcuts, separate from the runtime's data packs.
inline void writeShortcutArtwork(const fs::path& out, const Source_& src) {
    for (const char* name : {"ICON0.PNG", "PIC1.PNG"}) {
        try {
            SourcePtr image;
            if (src.pkg) {
                if (const auto* item = src.pkg->find(name); item && !item->directory()) image = src.pkg->open(*item);
            } else if (fs::is_regular_file(src.path / name)) {
                image = std::make_shared<FileSource>(src.path / name);
            }
            if (!image || image->size() < 24 || image->size() > (16ull << 20)) continue;
            const Bytes data = image->readAll();
            constexpr uint8_t png[] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
            if (!std::equal(std::begin(png), std::end(png), data.begin())) continue;
            const auto dir = out / "artwork";
            fs::create_directories(dir);
            const auto file = dir / name;
            auto temp = file;
            temp += ".tmp";
            std::ofstream stream(temp, std::ios::binary);
            stream.write(reinterpret_cast<const char*>(data.data()), std::streamsize(data.size()));
            stream.close();
            if (stream) fs::rename(temp, file);
            else fs::remove(temp);
        } catch (const std::exception& e) {
            std::cerr << "Could not save shortcut artwork " << name << ": " << e.what() << "\n";
        }
    }
}

// The trophy set (NPWR04194_00, docs/TROPHIES.md): the package's or game folder's TROPDIR/<NP>/TROPHY.TRP, else RPCS3's
// installed copy. Optional: an install without it plays the same (the trophy list then shows the ids only).
inline constexpr const char* kTrophySet = "NPWR04194_00";
inline std::optional<cane::trophypack::Pack> hackpackTrophies(const std::shared_ptr<Pkg>& pkg, const fs::path& folder) {
    const std::string rel = std::string("TROPDIR/") + kTrophySet + "/TROPHY.TRP";
    try {
        if (pkg) {
            if (const auto* item = pkg->find(rel); item && !item->directory()) return cane::trophypack::readTrp(pkg->open(*item)->readAll(), rel);
        } else if (!folder.empty() && fs::is_regular_file(folder / rel)) {
            return cane::trophypack::readTrpFile(folder / rel);
        }
    } catch (const std::exception& e) {
        std::cerr << "The trophy set could not be read: " << e.what() << "\n";
    }
    return cane::trophypack::findInRpcs3(rpcs3Dev0Candidates(), kTitleId, kTrophySet);
}
// into the folder being written (before its manifest): the manifest's "trophies" and the files
inline void writeHackpackTrophies(const fs::path& out, const Source_& src, cane::json& manifest) {
    auto pack = hackpackTrophies(src.pkg, src.pkg ? fs::path() : src.path);
    if (!pack) {
        std::cout << "No trophy set found (the game plays the same; the trophy list shows the ids only)\n";
        return;
    }
    try {
        auto [summary, files] = cane::trophypack::writeInto(out, *pack, kTrophySet);
        cane::trophypack::setManifestFiles(manifest, files);
        manifest["trophies"] = summary;
        std::cout << "Trophies: " << summary.value("count", 0) << " (" << pack->origin << ")\n";
    } catch (const std::exception& e) {
        std::cerr << "The trophy set could not be installed: " << e.what() << "\n";
    }
}
// cane-extractor --game hackpack --output DIR --add-trophies [--source S]: the trophy set into an existing install
// (the launcher runs it before Play when an install has none; docs/TROPHIES.md). Only the .pkg needs the PS3 keys
// (the package's own key: no license, no decryption of the game).
inline int addHackpackTrophies(const fs::path& out, const fs::path& source, const fs::path& keyFile) {
    if (!fs::is_regular_file(out / "installation.json") || cane::readJson(out / "installation.json").value("game", std::string{}) != "hackpack")
        throw std::runtime_error("Not a Bentley's Hackpack installation: " + out.string());
    std::shared_ptr<Pkg> pkg;
    fs::path folder;
    std::error_code ec;
    fs::path from = source;
    if (from.empty()) {   // the source the install was made from, when it is still there
        const auto m = cane::readJson(out / "installation.json");
        if (m.contains("source") && m["source"].is_object()) from = cane::path(m["source"].value("path", std::string{}));
    }
    if (!from.empty() && fs::exists(from, ec)) {
        std::vector<fs::path> pkgs;
        if (fs::is_regular_file(from, ec) && startsWithPkgMagic(from)) pkgs.push_back(from);
        else if (fs::is_directory(from, ec) && !fs::exists(from / "USRDIR", ec))
            for (const auto& f : listFiles(from))
                if (lower(f.extension().string()) == ".pkg" && startsWithPkgMagic(f)) pkgs.push_back(f);
        if (!pkgs.empty()) {
            KeyFile keys;
            if (!keyFile.empty() && fs::is_regular_file(keyFile)) {
                const KeyFile base = KeyFile::builtin();
                if (const auto p = KeyFile::check(keyFile, &keys, {}, KeyFile::hasBuiltin() ? &base : nullptr)) throw std::runtime_error(p.message());
            } else if (KeyFile::hasBuiltin()) {
                keys = KeyFile::builtin();
            }
            for (const auto& f : pkgs) {
                try {
                    auto p = std::make_shared<Pkg>(std::make_shared<FileSource>(f), keys);
                    if (p->contentId() == kGameContent) {
                        pkg = p;
                        break;
                    }
                } catch (const std::exception& e) {
                    std::cerr << f.string() << ": " << e.what() << "\n";
                }
            }
        } else {
            folder = from;
            if (fs::exists(folder / "dev_hdd0", ec)) folder /= "dev_hdd0";
            if (fs::exists(folder / "game", ec)) folder = folder / "game" / kTitleId;
        }
    }
    const auto pack = hackpackTrophies(pkg, folder);
    if (!pack) throw std::runtime_error("No trophy set for Bentley's Hackpack was found (choose the .pkg or the RPCS3 game folder with --source)");
    const auto summary = cane::trophypack::addToInstall(out, *pack, kTrophySet);
    std::cout << "Added " << summary.value("count", 0) << " trophies to " << out.string() << " (" << pack->origin << ")\n";
    return 0;
}

inline bool upgradeHackpack(const fs::path& out, const Source_& src, const InstallOptions& o) {
    cane::json manifest;
    try {
        manifest = cane::readJson(out / "installation.json");
    } catch (...) {
        return false;
    }
    if (manifest.value("game", std::string{}) != "hackpack" || !manifest.contains("asset_version") || !manifest.at("asset_version").is_number_integer())
        return false;
    const int from = manifest.at("asset_version").get<int>();
    if (from < cane::hackpackUpgradableFrom || from >= kAssetVersion) return false;
    if (manifest.value("elf_sha1", std::string{}) != sha1(src.elf) || !manifest.contains("files") || !manifest.at("files").is_array()) return false;
    for (const auto& f : manifest.at("files"))   // the packs it keeps must be there
        if (f.value("path", std::string{}).rfind("data/mem/", 0) != 0 && !fs::is_regular_file(out / fs::path(f.value("path", std::string{})))) return false;
    if (o.progress) o.progress("upgrade", 0, 1, "asset version " + std::to_string(from) + " -> " + std::to_string(kAssetVersion));
    std::cout << "Upgrading the installation in place (asset version " << from << " -> " << kAssetVersion << ")\n";
    writeEngineFiles(out, src.elf);
    writeShortcutArtwork(out, src);
    refreshEngineFileEntries(out, manifest);
    if (!cane::trophypack::installHasTrophies(out)) writeHackpackTrophies(out, src, manifest);
    manifest["asset_version"] = kAssetVersion;
    manifest["extractor_version"] = kExtractorVersion;
    manifest["upgraded_from"] = from;
    manifest["license"] = src.full ? "full" : "trial";
    manifest["license_note"] = src.licenseNote;
    cane::writeJson(out / "installation.json", manifest);   // last: an interrupted upgrade stays the old version
    std::cout << "Upgraded Bentley's Hackpack (" << (src.full ? "full game" : "trial") << ") in:\n" << o.output.string() << "\n";
    if (o.progress) o.progress("complete", 1, 1, "");
    return true;
}

inline int installHackpack(const InstallOptions& o) {
    // the PS3 constants: the built-in ones (hp_keys_builtin.h), with a user key file laid over them when there is one
    // (--keys, $SAFEHOUSE_PS3_KEYS or config/keys/ps3-keys.txt); without built-in ones the key file is required
    const fs::path keyPath = o.keyFile.empty() ? defaultKeyFile() : o.keyFile;
    KeyFile keys;
    if (fs::is_regular_file(keyPath)) {
        const KeyFile base = KeyFile::builtin();
        if (const auto p = KeyFile::check(keyPath, &keys, {}, KeyFile::hasBuiltin() ? &base : nullptr))
            throw std::runtime_error(p.message());   // (never a key's bytes)
    } else if (KeyFile::hasBuiltin() && o.keyFile.empty()) {
        keys = KeyFile::builtin();
    } else {
        throw std::runtime_error("The PS3 key file is missing (" + keyPath.string() + "). Bentley's Hackpack needs it to decrypt the game. " +
                                 kKeyFileFormatHint);
    }
    OpenOptions oo;
    oo.rap = o.rap;
    oo.requireFull = o.requireFull;
    oo.log = [&](const std::string& s) {
        std::cout << s << "\n";
        if (o.progress) o.progress("validate", 0, 1, s);
    };
    InstallZip zip;
    fs::path input = o.source;
    const bool zipped = lower(input.extension().string()) == ".zip";
    if (zipped) {
        const fs::path parent = o.output.empty() ? fs::temp_directory_path() : fs::absolute(o.output).parent_path();
        if (o.progress) o.progress("validate", 0, 1, "Opening Hackpack ZIP");
        input = zip.unpack(input, parent);
    }
    Source_ src = openSource(input, keys, oo);
    if (zipped) {
        src.kind = "zip";
        src.path = o.source;
    }
    std::cout << "Source: " << src.kind << " " << src.path.string() << "\n" << src.licenseNote << "\n";
    Psarc psarc(src.data);
    if (o.progress) o.progress("validate", 1, 1, src.contentId);
    if (o.validateOnly) return 0;
    if (o.output.empty()) throw std::runtime_error("Missing --output");
    if (!o.fullReinstall && fs::is_regular_file(o.output / "installation.json") && upgradeHackpack(o.output, src, o)) return 0;
    {
        auto ancestor = fs::absolute(o.output).parent_path();
        while (!fs::exists(ancestor)) ancestor = ancestor.parent_path();
        if (fs::space(ancestor).available < (5ull << 30)) throw std::runtime_error("Installation requires at least 5 GiB of free space");
    }
    if (fs::exists(o.output) && (!fs::is_directory(o.output) || (!fs::is_empty(o.output) && !fs::is_regular_file(o.output / "installation.json"))))
        throw std::runtime_error("Output folder is not an existing SafeHouse installation. Select an empty folder.");
    cane::InstallationTransaction transaction(o.output);
    const fs::path out = transaction.directory();
    const auto t0 = std::chrono::steady_clock::now();
    Installer inst(psarc, out, o.progress);
    const InstallReport r = inst.run();
    // the HEVAG predictor table of the user's own EBOOT (3 music streams need it; not derivable, never committed)
    if (const auto t = audio::hevagTableFromElf(src.elf)) {
        const Bytes tb = audio::hevagTableBytes(*t);
        std::ofstream(out / "data" / "hevag.bin", std::ios::binary).write(reinterpret_cast<const char*>(tb.data()), std::streamsize(tb.size()));
    }
    // verify: every original rebuilt from the packs (the codecs are lossless) before the manifest is written
    const size_t bad = checkInstall(out, nullptr, [&](size_t d, size_t t, const std::string& n) {
        if (o.progress && (d % 64 == 0 || d == t)) o.progress("verify", d, t, n);
    });
    if (bad) throw std::runtime_error("The installation did not verify (" + std::to_string(bad) + " files)");
    // the executable's embedded files Bentley-Release opens as "MEM:" (hp_engine_files.h: the loading-screen icon)
    writeEngineFiles(out, src.elf);
    writeShortcutArtwork(out, src);
    cane::json files = cane::json::array();
    std::vector<fs::path> list;
    for (auto& e : fs::recursive_directory_iterator(out / "data"))
        if (e.is_regular_file()) list.push_back(e.path());
    std::sort(list.begin(), list.end());
    size_t n = 0;
    for (const auto& f : list) {
        const std::string rel = cane::utf8(fs::relative(f, out));
        files.push_back({{"path", rel}, {"size", fs::file_size(f)}, {"sha256", cane::hashFile(f)}});
        if (o.progress) o.progress("hash", ++n, list.size(), rel);
    }
    cane::json codecs = cane::json::object();
    for (const auto& [k, v] : r.codecs) codecs[k] = {{"blobs", v.first}, {"original_bytes", v.second}};
    cane::json fallbacks = cane::json::object();
    for (const auto& [k, v] : r.fallbacks) fallbacks[k] = v;
    cane::json havokKept = cane::json::object();
    for (const auto& [k, v] : r.havokKept) havokKept[k.empty() ? "(loose)" : k] = v;
    cane::json manifest = {{"schema", 1},
                           {"game", "hackpack"},
                           {"asset_version", kAssetVersion},
                           {"extractor_version", kExtractorVersion},
                           {"format", "HPK1"},
                           {"source", {{"kind", src.kind}, {"path", cane::utf8(fs::absolute(src.path))}, {"content_id", src.contentId},
                                       {"title_id", kTitleId}, {"app_ver", src.param["APP_VER"]}}},
                           {"license", src.full ? "full" : "trial"},
                           {"license_note", src.licenseNote},
                           {"elf_sha1", sha1(src.elf)},
                           {"inventory", {{"files", r.files}, {"cooked_levels", r.cookedLevels}, {"blobs", r.blobs}, {"shared_blobs", r.sharedBlobs},
                                          {"nodes", r.nodes}, {"original_bytes", r.originalBytes}, {"stored_bytes", r.storedBytes}, {"codecs", codecs}, {"codec_fallbacks", fallbacks},
                                          {"havok_not_native", havokKept}}},
                           {"files", files}};
    writeHackpackTrophies(out, src, manifest);
    cane::writeJson(out / "installation.json", manifest);
    transaction.commit();
    const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::cout << "Installed Bentley's Hackpack (" << (src.full ? "full game" : "trial") << ") into:\n" << o.output.string() << "\n"
              << r.files << " files (" << r.cookedLevels << " cooked levels), " << (r.originalBytes >> 20) << " MiB -> " << (r.storedBytes >> 20)
              << " MiB in " << int(secs) << " s\n";
    if (o.progress) o.progress("complete", 1, 1, "");
    return 0;
}

}  // namespace hp
