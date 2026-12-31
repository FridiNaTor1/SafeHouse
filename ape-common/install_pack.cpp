#include "install_pack.h"

#include "archive_io.h"
#include "lz4.h"
#include "lz4hc.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <mutex>
#include <stdexcept>

namespace ape {

namespace {
uint16_t le16(const uint8_t* p) { return uint16_t(p[0] | p[1] << 8); }
uint32_t le32(const uint8_t* p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }
uint64_t le64(const uint8_t* p) { return uint64_t(le32(p)) | uint64_t(le32(p + 4)) << 32; }
constexpr char kLz4Magic[4] = {'H', 'L', 'Z', '4'};
}  // namespace

// one open file, read by offset (several threads may read levels at once)
struct InstallPack::Handle {
    std::FILE* f = nullptr;
    uint64_t size = 0;
    std::mutex lock;
    ~Handle() {
        if (f) std::fclose(f);
    }
    bool open(const fs::path& p) {
#if defined(_WIN32)
        f = _wfopen(p.c_str(), L"rb");
#else
        f = std::fopen(p.c_str(), "rb");
#endif
        if (!f) return false;
        std::error_code ec;
        size = fs::file_size(p, ec);
        return !ec;
    }
    bool read(uint64_t at, void* out, size_t n) {
        if (at > size || n > size - at) return false;
        std::lock_guard<std::mutex> l(lock);
#if defined(_WIN32)
        if (_fseeki64(f, int64_t(at), SEEK_SET) != 0) return false;
#else
        if (fseeko(f, off_t(at), SEEK_SET) != 0) return false;
#endif
        return std::fread(out, 1, n, f) == n;
    }
};

InstallPack::InstallPack() = default;
InstallPack::~InstallPack() = default;

void InstallPack::Unmount() {
    m_packs.clear(), m_blobs.clear(), m_files.clear(), m_list.clear(), m_index.reset();
    m_nodesAt = 0, m_nodeCount = 0;
}

bool InstallPack::Mount(const fs::path& dataDir, std::string* why) {
    auto fail = [&](const std::string& w) {
        Unmount();
        if (why) *why = w;
        return false;
    };
    Unmount();
    auto index = std::make_shared<Handle>();
    if (!index->open(dataDir / "index.hpi")) return fail("no data/index.hpi in " + dataDir.parent_path().string() + " (install the game with the launcher)");
    uint8_t h[40];
    if (!index->read(0, h, sizeof h) || std::memcmp(h, "HPI1", 4) != 0 || le32(h + 4) != 1) return fail("data/index.hpi is not an install index");
    const uint32_t np = le32(h + 8), nb = le32(h + 12), nf = le32(h + 16), nn = le32(h + 20), ns = le32(h + 24), pn = le32(h + 32);
    uint64_t o = 40;
    const uint64_t blobsAt = (o + pn + 7) / 8 * 8, filesAt = blobsAt + uint64_t(nb) * 32, nodesAt = filesAt + uint64_t(nf) * 48,
                   stringsAt = nodesAt + uint64_t(nn) * 16;
    if (stringsAt + ns > index->size) return fail("damaged index (size)");
    // the packs, the blob and file records and the strings (the nodes stay in the file)
    Bytes names(pn), blobs(size_t(nb) * 32), files(size_t(nf) * 48), strings(size_t(ns) + 1, 0);
    if (!index->read(o, names.data(), names.size()) || !index->read(blobsAt, blobs.data(), blobs.size()) ||
        !index->read(filesAt, files.data(), files.size()) || !index->read(stringsAt, strings.data(), ns))
        return fail("damaged index (read)");
    std::vector<std::string> packNames;
    for (size_t s = 0; s < names.size();) {
        const char* n = reinterpret_cast<const char*>(&names[s]);
        const size_t len = strnlen(n, names.size() - s);
        packNames.emplace_back(n, len);
        s += len + 1;
    }
    if (packNames.size() != np) return fail("damaged index (packs)");
    m_blobs.resize(nb);
    for (uint32_t i = 0; i < nb; ++i) {
        const uint8_t* p = &blobs[size_t(i) * 32];
        m_blobs[i] = {le16(p), le16(p + 2), le32(p + 4), le64(p + 8), le64(p + 16), le64(p + 24)};
        if (m_blobs[i].pack >= np) return fail("damaged index (blob pack)");
    }
    m_files.clear(), m_list.clear();
    m_files.reserve(nf), m_list.reserve(nf);
    for (uint32_t i = 0; i < nf; ++i) {
        const uint8_t* p = &files[size_t(i) * 48];
        const uint32_t path = le32(p);
        if (path >= ns) return fail("damaged index (file path)");
        File f{le32(p + 4), le32(p + 8), le32(p + 12), le64(p + 16), le32(p + 44)};
        if (f.kind == 0 ? f.first >= nb : (f.kind != 1 || f.first > nn || f.count > nn - f.first || f.table > nb))
            return fail("damaged index (file record)");
        std::string spelling(reinterpret_cast<const char*>(&strings[path]));
        m_files.emplace(NormalizeArchivePath(spelling), m_list.size());
        m_list.emplace_back(std::move(spelling), f);
    }
    for (const auto& n : packNames) {
        if (n.empty() || n.find("..") != std::string::npos) return fail("damaged index (pack name)");
        auto p = std::make_shared<Handle>();
        if (!p->open(dataDir / fs::path(n))) return fail("missing pack data/" + n + " (reinstall the game)");
        m_packs.push_back(std::move(p));
    }
    for (const auto& b : m_blobs)
        if (b.offset > m_packs[b.pack]->size || b.size > m_packs[b.pack]->size - b.offset) return fail("damaged index (blob range)");
    m_index = std::move(index);
    m_nodesAt = nodesAt, m_nodeCount = nn;
    m_dir = dataDir;
    return true;
}

const InstallPack::File* InstallPack::Find(std::string_view path) const {
    const auto it = m_files.find(NormalizeArchivePath(path));
    return it == m_files.end() ? nullptr : &m_list[it->second].second;
}

Bytes InstallPack::ReadBlob(uint32_t i) const {
    const Blob& r = m_blobs.at(i);
    Bytes out(size_t(r.size));
    // (a megabyte at a time, so that other threads can read in between)
    for (size_t done = 0; done < out.size();) {
        const size_t n = std::min(out.size() - done, size_t(1) << 20);
        if (!m_packs.at(r.pack)->read(r.offset + done, out.data() + done, n)) throw std::runtime_error("install: cannot read a blob (damaged pack)");
        done += n;
    }
    if (r.flags & kBlobLz4) return DecompressBlob(out.data(), out.size());
    return out;
}

uint64_t InstallPack::StoredSize(uint32_t i) const {
    const Blob& r = m_blobs.at(i);
    if (!(r.flags & kBlobLz4)) return r.size;
    uint8_t h[8];
    if (r.size < 8 || !m_packs.at(r.pack)->read(r.offset, h, 8) || std::memcmp(h, kLz4Magic, 4) != 0)
        throw std::runtime_error("install: damaged compressed blob");
    return le32(h + 4);
}

std::vector<CookedNode> InstallPack::ReadNodes(uint32_t first, uint32_t count) const {
    if (first > m_nodeCount || count > m_nodeCount - first) throw std::runtime_error("install: node range out of the index");
    Bytes b(size_t(count) * 16);
    if (!m_index->read(m_nodesAt + uint64_t(first) * 16, b.data(), b.size())) throw std::runtime_error("install: cannot read the index");
    std::vector<CookedNode> out(count);
    for (uint32_t i = 0; i < count; ++i) {
        const uint8_t* p = &b[size_t(i) * 16];
        std::memcpy(out[i].tag, p, 4);
        out[i].size = le32(p + 4), out[i].children = le32(p + 8), out[i].blob = le32(p + 12);
        if (out[i].blob != 0xFFFFFFFF && out[i].blob >= m_blobs.size()) throw std::runtime_error("install: a node names no blob");
    }
    return out;
}

std::unique_ptr<CookedTree> InstallPack::OpenCooked(std::string_view path) const {
    const File* f = Find(path);
    if (!f || f->kind != 1) return nullptr;
    auto t = std::make_unique<CookedTree>();
    t->m_pack = this;
    t->m_path = std::string(path);
    t->m_nodes = ReadNodes(f->first, f->count);
    t->m_table = f->table;
    t->m_originalSize = f->originalSize;
    return t;
}

BlobCodec CookedTree::LeafCodec(size_t i) const {
    const CookedNode& n = Node(i);
    return n.blob == 0xFFFFFFFF ? BlobCodec::Raw : BlobCodec(m_pack->BlobAt(n.blob).codec);
}
Bytes CookedTree::LeafData(size_t i) const {
    const CookedNode& n = Node(i);
    return n.blob == 0xFFFFFFFF ? Bytes{} : m_pack->ReadBlob(n.blob);
}
uint64_t CookedTree::LeafStoredSize(size_t i) const {
    const CookedNode& n = Node(i);
    return n.blob == 0xFFFFFFFF ? 0 : m_pack->StoredSize(n.blob);
}
uint64_t CookedTree::LeafPackedSize(size_t i) const {
    const CookedNode& n = Node(i);
    return n.blob == 0xFFFFFFFF ? 0 : m_pack->BlobAt(n.blob).size;
}
Bytes CookedTree::SceneTable() const {
    return m_table && m_pack->BlobAt(m_table - 1).codec == uint16_t(BlobCodec::Scene) ? m_pack->ReadBlob(m_table - 1) : Bytes{};
}

Bytes CompressBlob(const Bytes& stored, int level) {
    if (stored.size() < 256 || stored.size() > uint64_t(LZ4_MAX_INPUT_SIZE)) return {};
    Bytes out(8 + size_t(LZ4_compressBound(int(stored.size()))));
    const int n = LZ4_compress_HC(reinterpret_cast<const char*>(stored.data()), reinterpret_cast<char*>(out.data() + 8), int(stored.size()),
                                  int(out.size() - 8), level);
    if (n <= 0 || size_t(n) + 8 > stored.size() - stored.size() / 32) return {};
    std::memcpy(out.data(), kLz4Magic, 4);
    const uint32_t size = uint32_t(stored.size());
    for (int k = 0; k < 4; ++k) out[4 + size_t(k)] = uint8_t(size >> (8 * k));
    out.resize(8 + size_t(n));
    return out;
}

Bytes DecompressBlob(const uint8_t* data, size_t size) {
    if (size < 8 || std::memcmp(data, kLz4Magic, 4) != 0) throw std::runtime_error("install: damaged compressed blob");
    const uint32_t n = le32(data + 4);
    if (n > uint32_t(LZ4_MAX_INPUT_SIZE)) throw std::runtime_error("install: damaged compressed blob");
    Bytes out(n);
    const int got = LZ4_decompress_safe(reinterpret_cast<const char*>(data + 8), reinterpret_cast<char*>(out.data()), int(size - 8), int(n));
    if (got < 0 || uint32_t(got) != n) throw std::runtime_error("install: damaged compressed blob");
    return out;
}

}  // namespace ape
