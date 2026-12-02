#pragma once
// ApeFs: the game's file layer, replacing FIOS / cellFs and the PSARC mount. On the PS3, main() mounts
// "Sly4HackPack.psarc.edat" (ApeFs_MountEdatArchive 0x42ccbc -> ApeFs_MountArchive 0x43bde0) and every read goes
// through ApeFile_Open 0x4260dc (fopen-like: path, mode). Here the mount is OUR install (cane-extractor --game hackpack:
// data/index.hpi + the .hpk packs, Bentley-Release/notes/FORMATS.md "Install format"), read in place:
//  - a loose file is one blob in its STORED form: XMB as little-endian XMBL, GTF textures as HTEX, everything else as
//    the original bytes (codec 0). The game code here reads those forms directly (no big-endian data at run time).
//  - a cooked level (.san.cooked) is its chunk tree; ApeFile_Open gives the tree (CookedTree) whose leaves are blobs
//    of the level packs, loaded on demand (the 20 stages of a minigame share them through shared.hpk).
//  - "MEM:<name>": the executable's embedded files (the loading-screen icon), which the installer copies to
//    data/mem/<name> (File Extractor/hackpack/hp_engine_files.h).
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

// codecs of the install (hp_install.h Codec); 7: our native Havok tables (hp_hknative.h), read in place; 8: a cooked
// level's native scene table (hp_scene.h HSCN)
enum class BlobCodec : uint16_t { Raw = 0, Xmb = 1, Gtf = 2, Vtx = 3, Idx = 4, Edge = 5, Hkx = 6, Hkn = 7, Scene = 8 };
// the oldest install this runtime reads (hp_install.h kAssetVersion: 4 = the native Havok tables, 5 = the render data
// read in its stored forms with the levels' native scene tables, notes/FORMATS.md "Native render data")
inline constexpr int kMinAssetVersion = 5;

struct CookedNode {
    char tag[4];
    uint32_t size = 0;       // the original chunk's size field
    uint32_t children = 0;   // direct children (a container)
    uint32_t blob = 0xFFFFFFFF;
};

class ApeFs;

// An open file (the original's ApeFile object: vtable 0x8e52.., Read / Seek / Tell / Size / Close). Loose files only:
// the bytes are the blob's stored form, read whole on open (the largest loose files the boot reads are < 1 MB; the
// streams (.xvag) will get a streaming file when audio lands).
class ApeFile {
public:
    const std::string& Path() const { return m_path; }
    BlobCodec Codec() const { return m_codec; }
    const Bytes& Data() const { return m_data; }
    size_t Size() const { return m_data.size(); }
    size_t Read(void* dst, size_t n);
    bool Seek(int64_t offset, int whence);
    size_t Tell() const { return m_pos; }

private:
    friend class ApeFs;
    std::string m_path;
    BlobCodec m_codec = BlobCodec::Raw;
    Bytes m_data;
    size_t m_pos = 0;
};

// A cooked level's chunk tree, depth-first as in the install index; leaves read their blob on demand.
class CookedTree {
public:
    const std::string& Path() const { return m_path; }
    size_t NodeCount() const { return m_count; }
    const CookedNode& Node(size_t i) const;
    BlobCodec LeafCodec(size_t i) const;
    Bytes LeafData(size_t i) const;   // the stored form of leaf i's payload
    uint64_t LeafStoredSize(size_t i) const;   // its size (without reading it)
    Bytes SceneTable() const;                  // the level's native scene table (HSCN; empty: none)

private:
    friend class ApeFs;
    const ApeFs* m_fs = nullptr;
    std::string m_path;
    uint32_t m_first = 0;
    size_t m_count = 0;
    uint32_t m_table = 0;   // its scene table's blob + 1
};

class ApeFs {
public:
    // mounts installations/hackpack (the folder holding installation.json and data/); false + why on failure
    bool Mount(const fs::path& root, std::string* why);
    bool Mounted() const { return !m_packs.empty(); }
    const fs::path& Root() const { return m_root; }

    // the path normalisation ApeFile_Open does (0x4260dc: '\' and '/', "./", "../", case): the index key
    static std::string Normalize(std::string_view path);
    bool Exists(std::string_view path) const;
    std::unique_ptr<ApeFile> Open(std::string_view path, const char* mode) const;      // loose files and MEM:
    std::unique_ptr<CookedTree> OpenCooked(std::string_view path) const;             // .san.cooked

    // blobs
    struct Blob { uint16_t pack, codec; uint32_t flags; uint64_t offset, size, originalSize; };
    const Blob& BlobAt(uint32_t i) const { return m_blobs.at(i); }
    Bytes ReadBlob(uint32_t i) const;
    const CookedNode& NodeAt(uint32_t i) const { return m_nodes.at(i); }

    std::string License() const { return m_license; }   // "full" / "trial" (installation.json)

private:
    struct FileRec { uint32_t kind, first, count; uint64_t originalSize; uint32_t table; };
    struct Pack;
    fs::path m_root;
    std::vector<std::shared_ptr<Pack>> m_packs;
    std::vector<Blob> m_blobs;
    std::vector<CookedNode> m_nodes;
    std::unordered_map<std::string, FileRec> m_files;   // normalised path -> record
    std::string m_license;
};

// the one mount (the original keeps its devices in a global table, DAT_00f95c14)
ApeFs& Fs();

// ApeFile_Open 0x4260dc: nullptr when the file does not exist (traced as the original's call: path + mode)
std::unique_ptr<ApeFile> ApeFile_Open(std::string_view path, const char* mode);
// the game's whole-file loads (textures, glyph maps, banks, the bus file): ApeZip_Open 0x42af08 first looks for the
// file in the mounted zips (System/Shaders.Zip), then opens it as a file
std::unique_ptr<ApeFile> ApeFile_LoadWhole(std::string_view path);

} // namespace ape
