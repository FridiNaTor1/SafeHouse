#pragma once
// The SafeHouse install format of the PS3 Sanzaru games (Bentley-Release/notes/FORMATS.md "Install
// format"; written by File Extractor/hackpack/hp_install.h): data/index.hpi + .hpk packs of content-addressed blobs
// (one copy per identical file / cooked chunk payload), each in a stored form named by its codec. A cooked level is its
// chunk tree (index nodes) whose leaves name blobs.
//
// Blob flags: bit 0 (kBlobLz4) = the stored form is LZ4-compressed in the pack ("HLZ4", u32 stored size, one LZ4
// block); ReadBlob returns it decompressed. Set by installers that compress (hp::InstallerOptions::compressLevel);
// Hackpack installs never set it.
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace ape {

namespace fs = std::filesystem;
using Bytes = std::vector<uint8_t>;

// the install codecs (hp_install.h Codec): 0 the original bytes, 1 XMB -> XMBL, 2 GTF -> HTEX, 3 MVTX -> HVTX,
// 4 MIDX -> HIDX, 5 MEDG -> HEDG, 6 Havok packfile -> little-endian, 7 Havok -> our native tables (havok_native.h),
// 8 a cooked level's native scene table (HSCN)
enum class BlobCodec : uint16_t { Raw = 0, Xmb = 1, Gtf = 2, Vtx = 3, Idx = 4, Edge = 5, Hkx = 6, Hkn = 7, Scene = 8 };
inline constexpr uint32_t kBlobLz4 = 1;

struct CookedNode {
    char tag[4];
    uint32_t size = 0;       // the original chunk's size field
    uint32_t children = 0;   // direct children (a container)
    uint32_t blob = 0xFFFFFFFF;
};

class InstallPack;

// A cooked level's chunk tree, depth-first as in the index; leaves read their blob on demand.
class CookedTree {
public:
    const std::string& Path() const { return m_path; }
    size_t NodeCount() const { return m_nodes.size(); }
    const CookedNode& Node(size_t i) const { return m_nodes.at(i); }
    BlobCodec LeafCodec(size_t i) const;
    Bytes LeafData(size_t i) const;            // the stored form of leaf i's payload (decompressed)
    uint64_t LeafStoredSize(size_t i) const;   // the stored form's size (a compressed blob: its 8-byte header read)
    uint64_t LeafPackedSize(size_t i) const;   // its bytes in the pack (no read)
    Bytes SceneTable() const;                  // the level's native scene table (HSCN; empty: none)
    uint64_t OriginalSize() const { return m_originalSize; }

private:
    friend class InstallPack;
    const InstallPack* m_pack = nullptr;
    std::string m_path;
    std::vector<CookedNode> m_nodes;
    uint32_t m_table = 0;   // its scene table's blob + 1
    uint64_t m_originalSize = 0;
};

class InstallPack {
public:
    struct Blob { uint16_t pack, codec; uint32_t flags; uint64_t offset, size, originalSize; };
    struct File { uint32_t kind, first, count; uint64_t originalSize; uint32_t table; };   // kind 0 loose, 1 cooked

    InstallPack();
    ~InstallPack();
    InstallPack(const InstallPack&) = delete;
    InstallPack& operator=(const InstallPack&) = delete;

    // dataDir holds index.hpi and the packs it names; false + why on failure. The cooked levels' nodes stay in the
    // index file until a level is opened (a large game's trees are tens of MB).
    bool Mount(const fs::path& dataDir, std::string* why);
    bool Mounted() const { return !m_packs.empty(); }
    void Unmount();
    const fs::path& DataDir() const { return m_dir; }

    // the lookup key (ape::NormalizeArchivePath: '\' and '/', "./", case)
    const File* Find(std::string_view path) const;
    size_t FileCount() const { return m_list.size(); }
    size_t BlobCount() const { return m_blobs.size(); }
    const Blob& BlobAt(uint32_t i) const { return m_blobs.at(i); }
    Bytes ReadBlob(uint32_t i) const;                    // the stored form; throws on a damaged pack
    uint64_t StoredSize(uint32_t i) const;               // its size (a compressed blob: from its header)
    std::unique_ptr<CookedTree> OpenCooked(std::string_view path) const;   // nullptr: no such cooked file
    std::vector<CookedNode> ReadNodes(uint32_t first, uint32_t count) const;
    // every file's path as stored (archive spelling) and its record, in the index's (the archive's) order
    template <class Visit> void ForEachFile(const Visit& visit) const {
        for (const auto& [path, f] : m_list) visit(path, f);
    }

private:
    struct Handle;
    fs::path m_dir;
    std::vector<std::shared_ptr<Handle>> m_packs;
    std::shared_ptr<Handle> m_index;
    uint64_t m_nodesAt = 0;
    uint32_t m_nodeCount = 0;
    std::vector<Blob> m_blobs;
    std::vector<std::pair<std::string, File>> m_list;       // archive spelling and record, in index order
    std::unordered_map<std::string, size_t> m_files;        // normalised path -> m_list index
};

// The stored form of a blob made in memory: LZ4 when it saves at least 1/32 of the bytes (a compressing installer),
// and its inverse. Used by File Extractor/hackpack/hp_install.h and InstallPack::ReadBlob.
Bytes CompressBlob(const Bytes& stored, int level);   // empty: not worth it (store as is)
Bytes DecompressBlob(const uint8_t* data, size_t size);  // throws on damage

}  // namespace ape
