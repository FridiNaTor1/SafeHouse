#include "apefs.h"

#include <algorithm>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <mutex>

#include "ape.h"

namespace ape {

namespace {
uint16_t le16(const uint8_t* p) { return uint16_t(p[0] | p[1] << 8); }
uint32_t le32(const uint8_t* p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }
uint64_t le64(const uint8_t* p) { return uint64_t(le32(p)) | uint64_t(le32(p + 4)) << 32; }

bool readWhole(const fs::path& p, Bytes& out) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return false;
    f.seekg(0, std::ios::end);
    const auto n = f.tellg();
    f.seekg(0);
    out.resize(size_t(n));
    return bool(f.read(reinterpret_cast<char*>(out.data()), n));
}
} // namespace

// one .hpk, read by offset (shared by the loading-screen thread and the game thread)
struct ApeFs::Pack {
    std::FILE* f = nullptr;
    std::mutex lock;
    ~Pack() {
        if (f) std::fclose(f);
    }
};

// ---------------------------------------------------------------- ApeFile
size_t ApeFile::Read(void* dst, size_t n) {
    n = std::min(n, m_data.size() - m_pos);
    std::memcpy(dst, m_data.data() + m_pos, n);
    m_pos += n;
    return n;
}
bool ApeFile::Seek(int64_t offset, int whence) {
    int64_t base = whence == SEEK_SET ? 0 : whence == SEEK_CUR ? int64_t(m_pos) : int64_t(m_data.size());
    const int64_t to = base + offset;
    if (to < 0 || to > int64_t(m_data.size())) return false;
    m_pos = size_t(to);
    return true;
}

// ---------------------------------------------------------------- CookedTree
const CookedNode& CookedTree::Node(size_t i) const { return m_fs->NodeAt(m_first + uint32_t(i)); }
BlobCodec CookedTree::LeafCodec(size_t i) const {
    const CookedNode& n = Node(i);
    return n.blob == 0xFFFFFFFF ? BlobCodec::Raw : BlobCodec(m_fs->BlobAt(n.blob).codec);
}
Bytes CookedTree::LeafData(size_t i) const {
    const CookedNode& n = Node(i);
    return n.blob == 0xFFFFFFFF ? Bytes{} : m_fs->ReadBlob(n.blob);
}
Bytes CookedTree::SceneTable() const {
    return m_table && m_fs->BlobAt(m_table - 1).codec == uint16_t(BlobCodec::Scene) ? m_fs->ReadBlob(m_table - 1) : Bytes{};
}
uint64_t CookedTree::LeafStoredSize(size_t i) const {
    const CookedNode& n = Node(i);
    return n.blob == 0xFFFFFFFF ? 0 : m_fs->BlobAt(n.blob).size;
}

// ---------------------------------------------------------------- ApeFs
std::string ApeFs::Normalize(std::string_view path) {
    // '\' -> '/', lower case, "." and ".." resolved, no leading '/'
    std::vector<std::string> parts;
    std::string cur;
    auto flush = [&] {
        if (cur == "..") {
            if (!parts.empty()) parts.pop_back();
        } else if (!cur.empty() && cur != ".") {
            parts.push_back(cur);
        }
        cur.clear();
    };
    for (char c : path) {
        if (c == '\\' || c == '/') flush();
        else cur += char(c >= 'A' && c <= 'Z' ? c + 32 : c);
    }
    flush();
    std::string out;
    for (const auto& p : parts) {
        if (!out.empty()) out += '/';
        out += p;
    }
    return out;
}

bool ApeFs::Mount(const fs::path& root, std::string* why) {
    auto fail = [&](const std::string& w) {
        if (why) *why = w;
        return false;
    };
    Bytes b;
    if (!readWhole(root / "data" / "index.hpi", b)) return fail("no data/index.hpi in " + root.string() + " (install the game with the launcher)");
    if (b.size() < 40 || std::memcmp(b.data(), "HPI1", 4) != 0 || le32(&b[4]) != 1) return fail("data/index.hpi is not a Hackpack index");
    const uint32_t np = le32(&b[8]), nb = le32(&b[12]), nf = le32(&b[16]), nn = le32(&b[20]), ns = le32(&b[24]), pn = le32(&b[32]);
    size_t o = 40;
    auto need = [&](size_t n) { return o + n <= b.size(); };
    if (!need(pn)) return fail("damaged index");
    std::vector<std::string> packNames;
    for (size_t s = o; s < o + pn;) {
        packNames.emplace_back(reinterpret_cast<const char*>(&b[s]));
        s += packNames.back().size() + 1;
    }
    if (packNames.size() != np) return fail("damaged index (packs)");
    o += pn;
    while (o % 8) ++o;
    if (!need(size_t(nb) * 32 + size_t(nf) * 48 + size_t(nn) * 16 + ns)) return fail("damaged index (size)");
    m_blobs.resize(nb);
    for (uint32_t i = 0; i < nb; ++i, o += 32) m_blobs[i] = {le16(&b[o]), le16(&b[o + 2]), le32(&b[o + 4]), le64(&b[o + 8]), le64(&b[o + 16]), le64(&b[o + 24])};
    struct Raw { uint32_t path; FileRec rec; };
    std::vector<Raw> files(nf);
    for (uint32_t i = 0; i < nf; ++i, o += 48)
        files[i] = {le32(&b[o]), {le32(&b[o + 4]), le32(&b[o + 8]), le32(&b[o + 12]), le64(&b[o + 16]), le32(&b[o + 44])}};
    m_nodes.resize(nn);
    for (uint32_t i = 0; i < nn; ++i, o += 16) {
        std::memcpy(m_nodes[i].tag, &b[o], 4);
        m_nodes[i].size = le32(&b[o + 4]), m_nodes[i].children = le32(&b[o + 8]), m_nodes[i].blob = le32(&b[o + 12]);
    }
    const char* strings = reinterpret_cast<const char*>(&b[o]);
    m_files.clear();
    m_files.reserve(nf * 2);
    for (const auto& f : files) m_files.emplace(Normalize(strings + f.path), f.rec);
    m_packs.clear();
    for (const auto& n : packNames) {
        auto p = std::make_shared<Pack>();
        const fs::path file = root / "data" / n;
#if defined(_WIN32)
        p->f = _wfopen(file.c_str(), L"rb");
#else
        p->f = std::fopen(file.c_str(), "rb");
#endif
        if (!p->f) return m_packs.clear(), fail("missing pack data/" + n + " (reinstall the game)");
        m_packs.push_back(std::move(p));
    }
    // the manifest's license ("full" / "trial") and asset version: plain text searches, the manifest is our own JSON
    Bytes manifest;
    m_license = "trial";
    if (readWhole(root / "installation.json", manifest)) {
        const std::string text(manifest.begin(), manifest.end());
        if (text.find("\"license\": \"full\"") != std::string::npos || text.find("\"license\":\"full\"") != std::string::npos) m_license = "full";
        // asset version 4: the Havok data the runtime reads is in our native tables (codec 7); older installs need
        // the generic Havok reader, which only the developer tools keep. 5: the levels' scene tables (codec 8) and the
        // render data read in its stored forms (an older install's are the same, but without the tables)
        if (const size_t k = text.find("\"asset_version\""); k != std::string::npos) {
            const size_t c = text.find(':', k);
            if (c != std::string::npos && std::atoi(text.c_str() + c + 1) < kMinAssetVersion)
                return m_packs.clear(), fail("the installation is from an older version (asset version " + std::to_string(std::atoi(text.c_str() + c + 1)) +
                                             "): reinstall the game");
        }
    }
    m_root = root;
    return true;
}

Bytes ApeFs::ReadBlob(uint32_t i) const {
    const Blob& r = m_blobs.at(i);
    Pack& p = *m_packs.at(r.pack);
    Bytes out(size_t(r.size));
    // (a megabyte at a time, so that other threads can read in between)
    for (size_t done = 0; done < out.size();) {
        const size_t n = std::min(out.size() - done, size_t(1) << 20);
        std::lock_guard<std::mutex> lock(p.lock);
#if defined(_WIN32)
        _fseeki64(p.f, int64_t(r.offset + done), SEEK_SET);
#else
        fseeko(p.f, off_t(r.offset + done), SEEK_SET);
#endif
        if (std::fread(out.data() + done, 1, n, p.f) != n) return {};
        done += n;
    }
    return out;
}

bool ApeFs::Exists(std::string_view path) const { return m_files.count(Normalize(path)) != 0; }

std::unique_ptr<ApeFile> ApeFs::Open(std::string_view path, const char* mode) const {
    if (mode && (std::strchr(mode, 'w') || std::strchr(mode, 'a'))) return nullptr;   // the archive is read-only
    auto file = std::make_unique<ApeFile>();
    file->m_path = std::string(path);
    if (path.size() > 4 && (path.substr(0, 4) == "MEM:" || path.substr(0, 4) == "mem:")) {
        // the executable's embedded files, copied by the installer
        if (!readWhole(m_root / "data" / "mem" / fs::path(std::string(path.substr(4))), file->m_data)) return nullptr;
        return file;
    }
    const auto it = m_files.find(Normalize(path));
    if (it == m_files.end() || it->second.kind != 0) return nullptr;
    file->m_codec = BlobCodec(m_blobs.at(it->second.first).codec);
    file->m_data = ReadBlob(it->second.first);
    return file;
}

std::unique_ptr<CookedTree> ApeFs::OpenCooked(std::string_view path) const {
    const auto it = m_files.find(Normalize(path));
    if (it == m_files.end() || it->second.kind != 1) return nullptr;
    auto t = std::make_unique<CookedTree>();
    t->m_fs = this;
    t->m_path = std::string(path);
    t->m_first = it->second.first;
    t->m_count = it->second.count;
    t->m_table = it->second.table <= m_blobs.size() ? it->second.table : 0;
    return t;
}

ApeFs& Fs() {
    static ApeFs fs;
    return fs;
}

std::unique_ptr<ApeFile> ApeFile_Open(std::string_view path, const char* mode) {
    TraceCall("ApeFile_Open", "%.*s %s", int(path.size()), path.data(), mode ? mode : "");
    return Fs().Open(path, mode);
}

std::unique_ptr<ApeFile> ApeFile_LoadWhole(std::string_view path) {
    TraceCall("ApeZip_Open", "%.*s", int(path.size()), path.data());   // (no zip holds these: the shaders' only)
    return ApeFile_Open(path, "rb");
}

} // namespace ape
