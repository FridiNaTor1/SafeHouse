#pragma once
// PSARC (PlayStation archive) reading: header, TOC, block table, zlib/LZMA blocks, the name manifest.
#include "hp_npdrm.h"

namespace hp {

class Psarc {
public:
    struct Entry {
        std::string name;  // as stored (absolute archives: a leading '/')
        uint8_t md5[16]{};
        uint32_t block = 0;
        uint64_t size = 0, offset = 0;
    };
    explicit Psarc(SourcePtr src) : m_src(std::move(src)) {
        uint8_t h[0x20];
        if (m_src->size() < sizeof h) throw std::runtime_error("Not a PSARC (too small)");
        m_src->read(0, h, sizeof h);
        if (std::memcmp(h, "PSAR", 4) != 0) throw std::runtime_error("Not a PSARC (the license or key file may be wrong)");
        m_version = be32(h + 4);
        m_compression = std::string(reinterpret_cast<const char*>(h + 8), 4);
        const uint32_t tocLen = be32(h + 12), entrySize = be32(h + 16), count = be32(h + 20);
        m_blockSize = be32(h + 24), m_flags = be32(h + 28);
        if (m_compression != "zlib" && m_compression != "lzma") throw std::runtime_error("PSARC: unknown compression " + m_compression);
        if (m_flags & 4) throw std::runtime_error("PSARC: encrypted TOCs are not supported");
        if (tocLen < 0x20 || tocLen > m_src->size() || entrySize < 30 || !count || uint64_t(count) * entrySize > tocLen - 0x20 || !m_blockSize)
            throw std::runtime_error("PSARC: damaged header");
        const Bytes toc = m_src->readRange(0x20, tocLen - 0x20);
        for (uint32_t i = 0; i < count; ++i) {
            const uint8_t* e = toc.data() + size_t(i) * entrySize;
            Entry en;
            std::memcpy(en.md5, e, 16);
            en.block = be32(e + 16);
            en.size = uint64_t(e[20]) << 32 | be32(e + 21);
            en.offset = uint64_t(e[25]) << 32 | be32(e + 26);
            m_entries.push_back(en);
        }
        const int w = m_blockSize <= 0x10000 ? 2 : m_blockSize <= 0x1000000 ? 3 : 4;
        for (size_t o = size_t(count) * entrySize; o + w <= toc.size(); o += w) {
            uint32_t v = 0;
            for (int i = 0; i < w; ++i) v = v << 8 | toc[o + i];
            m_zsizes.push_back(v);
        }
        const Bytes manifest = read(0);
        std::string cur;
        size_t idx = 1;
        for (size_t i = 0; i <= manifest.size(); ++i) {
            const char c = i < manifest.size() ? char(manifest[i]) : '\n';
            if (c == '\r') continue;
            if (c == '\n' || c == '\0') {
                if (idx < m_entries.size() && (c == '\n' || !cur.empty())) m_entries[idx++].name = cur;
                cur.clear();
            } else {
                cur += c;
            }
        }
        m_entries[0].name = "<manifest>";
    }
    const std::vector<Entry>& entries() const { return m_entries; }
    uint32_t blockSize() const { return m_blockSize; }
    uint32_t version() const { return m_version; }
    const std::string& compression() const { return m_compression; }
    uint32_t flags() const { return m_flags; }
    Bytes read(size_t index) const {
        const Entry& e = m_entries.at(index);
        Bytes out(size_t(e.size));
        size_t done = 0;
        uint64_t off = e.offset;
        uint32_t b = e.block;
        Bytes blk;
        while (done < out.size()) {
            if (b >= m_zsizes.size()) throw std::runtime_error("PSARC: block index out of range in " + e.name);
            const uint32_t z = m_zsizes[b];
            const size_t want = std::min<size_t>(m_blockSize, out.size() - done);
            const size_t stored = z ? z : m_blockSize;
            blk.resize(stored);
            m_src->read(off, blk.data(), stored);
            bool ok = false;
            if (z == 0 || stored == want) {
                std::memcpy(out.data() + done, blk.data(), want);
                ok = true;
            } else if (m_compression == "zlib") {
                ok = inflateZlib(blk.data(), stored, out.data() + done, want);
            } else {
                ok = inflateLzmaAlone(blk.data(), stored, out.data() + done, want);
            }
            if (!ok) throw std::runtime_error("PSARC: a block of " + e.name + " did not decompress");
            done += want, off += stored, ++b;
        }
        return out;
    }
    uint64_t storedSize(size_t index) const {
        const Entry& e = m_entries.at(index);
        uint64_t n = 0;
        const uint64_t blocks = std::max<uint64_t>(1, (e.size + m_blockSize - 1) / m_blockSize);
        for (uint64_t i = 0; i < blocks && e.block + i < m_zsizes.size(); ++i) n += m_zsizes[e.block + i] ? m_zsizes[e.block + i] : m_blockSize;
        return n;
    }
    // the entry for a path (case-insensitive, with or without the leading '/', either slash)
    std::optional<size_t> find(std::string path) const {
        auto norm = [](std::string s) {
            for (auto& c : s) c = c == '\\' ? '/' : char(std::tolower((unsigned char)c));
            while (!s.empty() && s[0] == '/') s.erase(0, 1);
            return s;
        };
        path = norm(path);
        for (size_t i = 1; i < m_entries.size(); ++i)
            if (norm(m_entries[i].name) == path) return i;
        return std::nullopt;
    }

private:
    SourcePtr m_src;
    uint32_t m_version = 0, m_blockSize = 0, m_flags = 0;
    std::string m_compression;
    std::vector<Entry> m_entries;
    std::vector<uint32_t> m_zsizes;
};

}  // namespace hp
