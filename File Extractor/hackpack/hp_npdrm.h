#pragma once
// Bentley's Hackpack installer: random-access sources, the PSN .pkg, NPDRM (.rap, NPD, SELF -> ELF, EDAT) and
// PARAM.SFO. Written from the publicly documented layouts (Bentley-Release/notes/FORMATS.md); no keys in here.
#include "hp_crypto.h"

#include <algorithm>
#include <memory>
#include <mutex>
#include <unordered_map>

#include "miniz_shim.h"

namespace hp {

inline uint16_t be16(const uint8_t* p) { return uint16_t(p[0] << 8 | p[1]); }
inline uint32_t be32(const uint8_t* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }
inline uint64_t be64(const uint8_t* p) { return uint64_t(be32(p)) << 32 | be32(p + 4); }
inline uint32_t le32(const uint8_t* p) { return uint32_t(p[3]) << 24 | uint32_t(p[2]) << 16 | uint32_t(p[1]) << 8 | p[0]; }
inline uint16_t le16(const uint8_t* p) { return uint16_t(p[1] << 8 | p[0]); }

// ---------------------------------------------------------------- sources
struct Source {
    virtual ~Source() = default;
    virtual uint64_t size() const = 0;
    virtual void read(uint64_t offset, void* out, size_t len) const = 0;
    Bytes readAll() const {
        Bytes b(static_cast<size_t>(size()));
        if (!b.empty()) read(0, b.data(), b.size());
        return b;
    }
    Bytes readRange(uint64_t offset, size_t len) const {
        Bytes b(len);
        if (len) read(offset, b.data(), len);
        return b;
    }
};
using SourcePtr = std::shared_ptr<const Source>;

class FileSource : public Source {
public:
    explicit FileSource(const std::filesystem::path& p) : m_path(p), m_f(p, std::ios::binary) {
        if (!m_f) throw std::runtime_error("Cannot open " + p.string());
        m_size = std::filesystem::file_size(p);
    }
    uint64_t size() const override { return m_size; }
    void read(uint64_t offset, void* out, size_t len) const override {
        if (offset + len > m_size) throw std::runtime_error("Read past the end of " + m_path.string());
        std::lock_guard lock(m_mutex);
        m_f.seekg(std::streamoff(offset));
        m_f.read(static_cast<char*>(out), std::streamsize(len));
        if (!m_f) throw std::runtime_error("Read error in " + m_path.string());
    }

private:
    std::filesystem::path m_path;
    mutable std::ifstream m_f;
    mutable std::mutex m_mutex;
    uint64_t m_size = 0;
};

class MemorySource : public Source {
public:
    explicit MemorySource(Bytes b) : m_b(std::move(b)) {}
    uint64_t size() const override { return m_b.size(); }
    void read(uint64_t offset, void* out, size_t len) const override {
        if (offset + len > m_b.size()) throw std::runtime_error("Read past the end of a memory source");
        std::memcpy(out, m_b.data() + offset, len);
    }
    const Bytes& bytes() const { return m_b; }

private:
    Bytes m_b;
};

// ---------------------------------------------------------------- PSN .pkg
// Header (big-endian): magic 7F 'PKG', u16 revision (0x8000 retail), u16 type (1 PS3, 2 PSP), ..., u32 item count
// at 0x14, u64 data offset at 0x20, u64 data size at 0x28, content id at 0x30, the data IV at 0x70. The data area
// is AES-128-CTR, counter = IV + (offset from the data start) / 16. Its start is a table of 32-byte items (name
// offset/size, data offset/size, flags) relative to the data start; item flags & 0x10000000 marks a PSP-keyed item.
class Pkg : public std::enable_shared_from_this<Pkg> {
public:
    struct Item {
        std::string name;
        uint64_t offset = 0, size = 0;  // relative to the data area
        uint32_t flags = 0;
        bool directory() const { return (flags & 0xFF) == 4; }
    };
    Pkg(SourcePtr file, const KeyFile& keys) : m_file(std::move(file)) {
        uint8_t h[0x80];
        if (m_file->size() < sizeof h) throw std::runtime_error("Not a PSN package (too small)");
        m_file->read(0, h, sizeof h);
        if (be32(h) != 0x7F504B47) throw std::runtime_error("Not a PSN package");
        m_revision = be16(h + 4);
        m_type = be16(h + 6);
        if (m_revision != 0x8000) throw std::runtime_error("Debug (non-retail) packages are not supported");
        if (m_type != 1) throw std::runtime_error("Not a PS3 package");
        const uint32_t count = be32(h + 0x14);
        m_dataOffset = be64(h + 0x20);
        m_dataSize = be64(h + 0x28);
        m_contentId = std::string(reinterpret_cast<const char*>(h + 0x30), strnlen(reinterpret_cast<const char*>(h + 0x30), 0x30));
        std::memcpy(m_iv, h + 0x70, 16);
        m_ps3.setKey(keys.get("PKG_AES_KEY", 16).data(), 128);
        m_psp.setKey(keys.get("PKG_AES_KEY2", 16).data(), 128);
        if (m_dataOffset + m_dataSize > m_file->size()) throw std::runtime_error("The package is truncated");
        Bytes table = decrypt(0, size_t(count) * 32, m_ps3);
        for (uint32_t i = 0; i < count; ++i) {
            const uint8_t* e = table.data() + i * 32;
            Item it;
            const uint32_t nameOff = be32(e), nameLen = be32(e + 4);
            it.offset = be64(e + 8), it.size = be64(e + 16), it.flags = be32(e + 24);
            if (nameLen > 4096 || nameOff + uint64_t(nameLen) > m_dataSize) throw std::runtime_error("Damaged package item table");
            const Bytes name = decrypt(nameOff, nameLen, keyOf(it.flags));
            it.name.assign(reinterpret_cast<const char*>(name.data()), strnlen(reinterpret_cast<const char*>(name.data()), name.size()));
            if (it.offset + it.size > m_dataSize) throw std::runtime_error("Damaged package item " + it.name);
            m_items.push_back(it);
        }
    }
    const std::vector<Item>& items() const { return m_items; }
    const std::string& contentId() const { return m_contentId; }
    const Item* find(const std::string& name) const {
        for (const auto& i : m_items)
            if (i.name == name) return &i;
        return nullptr;
    }
    // a random-access view of one item, decrypted on the fly (keeps the package alive; the Pkg must be owned by a shared_ptr)
    SourcePtr open(const Item& item) const { return std::make_shared<ItemSource>(shared_from_this(), item); }

private:
    const Aes& keyOf(uint32_t flags) const { return (flags & 0x10000000) ? m_psp : m_ps3; }
    Bytes decrypt(uint64_t rel, size_t len, const Aes& aes) const {
        Bytes b(len);
        if (!len) return b;
        m_file->read(m_dataOffset + rel, b.data(), len);
        ctrCrypt(aes, m_iv, rel / 16, size_t(rel % 16), b.data(), len);
        return b;
    }
    struct ItemSource : Source {
        std::shared_ptr<const Pkg> pkg;
        Item item;
        ItemSource(std::shared_ptr<const Pkg> p, Item i) : pkg(std::move(p)), item(std::move(i)) {}
        uint64_t size() const override { return item.size; }
        void read(uint64_t offset, void* out, size_t len) const override {
            if (offset + len > item.size) throw std::runtime_error("Read past the end of package item " + item.name);
            const uint64_t rel = item.offset + offset;
            pkg->m_file->read(pkg->m_dataOffset + rel, out, len);
            ctrCrypt(pkg->keyOf(item.flags), pkg->m_iv, rel / 16, size_t(rel % 16), static_cast<uint8_t*>(out), len);
        }
    };
    SourcePtr m_file;
    uint16_t m_revision = 0, m_type = 0;
    uint64_t m_dataOffset = 0, m_dataSize = 0;
    std::string m_contentId;
    uint8_t m_iv[16]{};
    Aes m_ps3, m_psp;
    std::vector<Item> m_items;
};

// ---------------------------------------------------------------- licenses
// .rap (16 bytes) -> the RIF key (the klicensee of the content's license-2 EDATs / SELFs)
inline Block rapToRif(const KeyFile& keys, const uint8_t rap[16]) {
    Block k;
    std::memcpy(k.data(), rap, 16);
    const uint8_t zero[16]{};
    cbcDecrypt(keys.get("RAP_KEY", 16).data(), 128, zero, k.data(), 16);
    const Bytes &pbox = keys.get("RAP_PBOX", 16), &e1 = keys.get("RAP_E1", 16), &e2 = keys.get("RAP_E2", 16);
    for (int round = 0; round < 5; ++round) {
        for (int i = 0; i < 16; ++i) k[pbox[i]] ^= e1[pbox[i]];
        for (int i = 15; i > 0; --i) k[pbox[i]] ^= k[pbox[i - 1]];
        int o = 0;
        for (int i = 0; i < 16; ++i) {
            const int p = pbox[i];
            const uint8_t kc = uint8_t(k[p] - o), ec2 = e2[p];
            if (o != 1 || kc != 0xFF) {
                o = kc < ec2 ? 1 : 0;
                k[p] = uint8_t(kc - ec2);
            } else {
                k[p] = uint8_t(kc - ec2);
            }
        }
    }
    return k;
}

// NPD header (0x80 bytes, in EDATs and in an NPDRM SELF's supplemental header)
struct Npd {
    int32_t version = 0, license = 0, type = 0;
    std::string contentId;
    uint8_t digest[16]{}, titleHash[16]{}, devHash[16]{};
    uint8_t raw[0x80]{};
    static std::optional<Npd> parse(const uint8_t* p) {
        if (std::memcmp(p, "NPD\0", 4) != 0) return std::nullopt;
        Npd n;
        std::memcpy(n.raw, p, 0x80);
        n.version = int32_t(be32(p + 4)), n.license = int32_t(be32(p + 8)), n.type = int32_t(be32(p + 12));
        n.contentId.assign(reinterpret_cast<const char*>(p + 16), strnlen(reinterpret_cast<const char*>(p + 16), 0x30));
        std::memcpy(n.digest, p + 0x40, 16), std::memcpy(n.titleHash, p + 0x50, 16), std::memcpy(n.devHash, p + 0x60, 16);
        return n;
    }
    // the dev hash is AES-CMAC(klicensee ^ NP_OMAC_KEY_2, header[0..0x60])
    bool klicMatches(const KeyFile& keys, const uint8_t klic[16]) const {
        const Bytes& omac = keys.get("NP_OMAC_KEY_2", 16);
        uint8_t k[16];
        for (int i = 0; i < 16; ++i) k[i] = klic[i] ^ omac[i];
        const Block mac = cmac(Aes(k, 128), raw, 0x60);
        return std::memcmp(mac.data(), devHash, 16) == 0;
    }
};

// whether klic is the key of an EDAT (its first 0xB0 bytes): free (license 3) EDATs carry the NPD dev hash; others
// the header hash at 0xA0 = AES-CMAC(key, header[0..0xA0]), key = klic (flag 0x8: AES-CBC-decrypted with EDAT_KEY_0/1
// and EDAT_IV first)
inline bool edatKeyMatches(const KeyFile& keys, const uint8_t* hdr, const uint8_t klic[16]) {
    const auto npd = Npd::parse(hdr);
    if (!npd) return false;
    if ((npd->license & 3) == 3) return npd->klicMatches(keys, klic);
    const uint32_t flags = be32(hdr + 0x80);
    uint8_t k[16];
    std::memcpy(k, klic, 16);
    if (flags & 0x8) cbcDecrypt(keys.get(npd->version == 4 ? "EDAT_KEY_1" : "EDAT_KEY_0", 16).data(), 128, keys.get("EDAT_IV", 16).data(), k, 16);
    const Block mac = cmac(Aes(k, 128), hdr, 0xA0);
    return std::memcmp(mac.data(), hdr + 0xA0, 16) == 0;
}

// ---------------------------------------------------------------- SELF -> ELF
struct SelfInfo {
    uint16_t keyRevision = 0;
    uint32_t programType = 0;
    std::optional<Npd> npd;
};
// klic: the license key for license 1/2 SELFs (from the .rap); a free (3) SELF uses NP_KLIC_FREE.
inline Bytes selfToElf(const KeyFile& keys, const Bytes& f, SelfInfo* info = nullptr, const Block* klic = nullptr) {
    if (f.size() < 0x70 || be32(f.data()) != 0x53434500) throw std::runtime_error("EBOOT.BIN is not a SELF");
    SelfInfo si;
    si.keyRevision = be16(f.data() + 8);
    const uint64_t metaOff = be32(f.data() + 0x0C), headerSize = be64(f.data() + 0x10);
    const uint64_t appinfo = be64(f.data() + 0x28), ehdrOff = be64(f.data() + 0x30), phdrOff = be64(f.data() + 0x38);
    const uint64_t shdrOff = be64(f.data() + 0x40), suppOff = be64(f.data() + 0x58), suppSize = be64(f.data() + 0x60);
    auto need = [&](uint64_t o, uint64_t n) {
        if (o + n > f.size()) throw std::runtime_error("EBOOT.BIN is truncated");
    };
    need(appinfo, 0x18);
    si.programType = be32(f.data() + appinfo + 0x0C);
    for (uint64_t o = suppOff; o + 16 <= suppOff + suppSize;) {
        need(o, 16);
        const uint32_t type = be32(f.data() + o), size = be32(f.data() + o + 4);
        if (type == 3) {
            need(o + 16, 0x80);
            si.npd = Npd::parse(f.data() + o + 16);
        }
        if (!size) break;
        o += size;
    }
    if (si.programType != 8) throw std::runtime_error("EBOOT.BIN is not an NPDRM application");
    char rev[8];
    std::snprintf(rev, sizeof rev, "%02X", si.keyRevision);
    const Bytes& erk = keys.get(std::string("NPDRM_ERK_") + rev, 32);
    const Bytes& riv = keys.get(std::string("NPDRM_RIV_") + rev, 16);
    need(0x20 + metaOff, 0x40);
    uint8_t metaInfo[0x40];
    std::memcpy(metaInfo, f.data() + 0x20 + metaOff, 0x40);
    if (si.npd) {
        Block k{};
        if (si.npd->license == 1 || si.npd->license == 2) {
            if (!klic) throw std::runtime_error("This EBOOT needs the game's license (.rap)");
            k = *klic;
        } else {
            std::memcpy(k.data(), keys.get("NP_KLIC_FREE", 16).data(), 16);
        }
        const Block wrapped = ecbDecrypt(keys.get("NP_KLIC_KEY", 16).data(), k.data());
        const uint8_t zero[16]{};
        cbcDecrypt(wrapped.data(), 128, zero, metaInfo, 0x40);
    }
    cbcDecrypt(erk.data(), 256, riv.data(), metaInfo, 0x40);
    if (metaInfo[16] || metaInfo[48]) throw std::runtime_error("EBOOT.BIN did not decrypt (wrong key file or license)");
    const uint64_t hdrStart = 0x20 + metaOff + 0x40;
    if (headerSize <= hdrStart) throw std::runtime_error("EBOOT.BIN has a damaged header");
    need(hdrStart, headerSize - hdrStart);
    Bytes hdrs(f.begin() + hdrStart, f.begin() + headerSize);
    ctrCrypt(Aes(metaInfo, 128), metaInfo + 32, 0, 0, hdrs.data(), hdrs.size());
    const uint32_t nsec = be32(hdrs.data() + 0x0C), nkeys = be32(hdrs.data() + 0x10);
    if (0x20 + uint64_t(nsec) * 0x30 + uint64_t(nkeys) * 16 > hdrs.size()) throw std::runtime_error("EBOOT.BIN has a damaged header");
    const uint8_t* keysBase = hdrs.data() + 0x20 + nsec * 0x30;
    // ELF header + program headers come from the SELF unencrypted
    need(ehdrOff, 0x40);
    const uint8_t* eh = f.data() + ehdrOff;
    const uint64_t phoff = be64(eh + 0x20), shoff = be64(eh + 0x28);
    const uint16_t phentsize = be16(eh + 0x36), phnum = be16(eh + 0x38), shentsize = be16(eh + 0x3A), shnum = be16(eh + 0x3C);
    need(phdrOff, uint64_t(phnum) * phentsize);
    uint64_t size = std::max<uint64_t>(0x40, phoff + uint64_t(phnum) * phentsize);
    for (int i = 0; i < phnum; ++i) {
        const uint8_t* p = f.data() + phdrOff + i * phentsize;
        size = std::max(size, be64(p + 8) + be64(p + 0x20));
    }
    if (shnum && shdrOff) size = std::max(size, shoff + uint64_t(shnum) * shentsize);
    if (size > (1ull << 31)) throw std::runtime_error("EBOOT.BIN is too large");
    Bytes elf(size_t(size), 0);
    std::memcpy(elf.data(), eh, 0x40);
    std::memcpy(elf.data() + phoff, f.data() + phdrOff, size_t(phnum) * phentsize);
    if (shnum && shdrOff) {
        need(shdrOff, uint64_t(shnum) * shentsize);
        std::memcpy(elf.data() + shoff, f.data() + shdrOff, size_t(shnum) * shentsize);
    }
    for (uint32_t s = 0; s < nsec; ++s) {
        const uint8_t* m = hdrs.data() + 0x20 + s * 0x30;
        const uint64_t dataOff = be64(m), dataSize = be64(m + 8);
        const uint32_t type = be32(m + 0x10), pidx = be32(m + 0x14), enc = be32(m + 0x20), kidx = be32(m + 0x24),
                       ividx = be32(m + 0x28), comp = be32(m + 0x2C);
        if (type != 2) continue;
        if (pidx >= phnum) throw std::runtime_error("EBOOT.BIN has a damaged section table");
        need(dataOff, dataSize);
        Bytes d(f.begin() + dataOff, f.begin() + dataOff + dataSize);
        if (enc == 3) {
            if (kidx >= nkeys || ividx >= nkeys) throw std::runtime_error("EBOOT.BIN has a damaged key table");
            ctrCrypt(Aes(keysBase + kidx * 16, 128), keysBase + ividx * 16, 0, 0, d.data(), d.size());
        }
        const uint8_t* p = f.data() + phdrOff + pidx * phentsize;
        const uint64_t poff = be64(p + 8), pfilesz = be64(p + 0x20);
        if (comp == 2) {
            Bytes out(static_cast<size_t>(pfilesz));
            if (!inflateZlib(d.data(), d.size(), out.data(), out.size())) throw std::runtime_error("EBOOT.BIN segment did not inflate");
            d.swap(out);
        }
        if (poff + d.size() > elf.size()) throw std::runtime_error("EBOOT.BIN segment out of range");
        std::memcpy(elf.data() + poff, d.data(), d.size());
    }
    if (info) *info = si;
    return elf;
}

// ---------------------------------------------------------------- EDAT
// Header: NPD (0x80) + u32 flags, u32 block size, u64 data size (0x80..0x90), metadata, data from 0x100. With flag
// 0x20 each block is preceded by its 0x20-byte metadata; else all block metadata come first (0x10 each). Block i's
// key = AES-ECB(klic, devhash[0..12] ++ be32(i)); flag 0x8 wraps it once more with EDAT_KEY_0/1 (v4: _1) and EDAT_IV;
// the block is AES-CBC with IV = the NPD digest (v2+). Flag 0x1 (compressed) and 0x80000000 (debug) are refused.
class Edat : public Source {
public:
    Edat(SourcePtr file, const KeyFile& keys, const Block& klic) : m_file(std::move(file)) {
        uint8_t h[0x100];
        if (m_file->size() < 0x100) throw std::runtime_error("EDAT too small");
        m_file->read(0, h, sizeof h);
        auto npd = Npd::parse(h);
        if (!npd) throw std::runtime_error("Not an EDAT (no NPD header)");
        m_npd = *npd;
        m_flags = be32(h + 0x80), m_blockSize = be32(h + 0x84), m_size = be64(h + 0x88);
        if (m_flags & 0x1) throw std::runtime_error("Compressed EDATs are not supported");
        if (m_flags & 0x80000000u) throw std::runtime_error("Debug EDATs are not supported");
        if (!m_blockSize || m_blockSize > (1u << 24) || (m_blockSize & 15)) throw std::runtime_error("EDAT has a bad block size");
        if (!edatKeyMatches(keys, h, klic.data())) throw std::runtime_error("The license key does not match this EDAT");
        m_klic = Aes(klic.data(), 128);
        m_v4 = m_npd.version == 4;
        if (m_flags & 0x8) {
            m_wrap = Aes(keys.get(m_v4 ? "EDAT_KEY_1" : "EDAT_KEY_0", 16).data(), 128);
            std::memcpy(m_wrapIv, keys.get("EDAT_IV", 16).data(), 16);
        }
        if (m_npd.version > 1) std::memcpy(m_iv, m_npd.digest, 16), std::memcpy(m_dh, m_npd.devHash, 12);
        m_blocks = (m_size + m_blockSize - 1) / m_blockSize;
        m_meta = (m_flags & 0x20) ? 0x20 : 0x10;
    }
    const Npd& npd() const { return m_npd; }
    uint64_t size() const override { return m_size; }
    void read(uint64_t offset, void* out, size_t len) const override {
        if (offset + len > m_size) throw std::runtime_error("Read past the end of the EDAT");
        auto* dst = static_cast<uint8_t*>(out);
        while (len) {
            const uint64_t b = offset / m_blockSize;
            const size_t in = size_t(offset % m_blockSize);
            const auto block = this->block(b);
            const size_t take = std::min(len, block->size() - in);
            std::memcpy(dst, block->data() + in, take);
            dst += take, offset += take, len -= take;
        }
    }
    std::shared_ptr<const Bytes> block(uint64_t i) const {
        {
            std::lock_guard lock(m_cacheMutex);
            for (auto& c : m_cache)
                if (c.first == i && c.second) return c.second;
        }
        const size_t length = size_t((i + 1 == m_blocks && m_size % m_blockSize) ? m_size % m_blockSize : m_blockSize);
        const uint64_t off = (m_flags & 0x20) ? 0x100 + i * (m_meta + m_blockSize) + 0x20 : 0x100 + i * m_blockSize + m_blocks * m_meta;
        auto b = std::make_shared<Bytes>((length + 15) & ~size_t(15));
        m_file->read(off, b->data(), b->size());
        if (!(m_flags & 0x2)) {
            uint8_t in[16], key[16];
            std::memcpy(in, m_dh, 12);
            in[12] = uint8_t(i >> 24), in[13] = uint8_t(i >> 16), in[14] = uint8_t(i >> 8), in[15] = uint8_t(i);
            m_klic.encrypt(in, key);
            if (m_flags & 0x8) cbcDecrypt(m_wrap, m_wrapIv, key, 16);
            cbcDecrypt(Aes(key, 128), m_iv, b->data(), b->size());
        }
        b->resize(length);
        std::lock_guard lock(m_cacheMutex);
        m_cache[m_next++ % m_cache.size()] = {i, b};
        return b;
    }

private:
    SourcePtr m_file;
    Npd m_npd;
    uint32_t m_flags = 0, m_blockSize = 0, m_meta = 0x10;
    uint64_t m_size = 0, m_blocks = 0;
    bool m_v4 = false;
    Aes m_klic, m_wrap;
    uint8_t m_wrapIv[16]{}, m_iv[16]{}, m_dh[12]{};
    mutable std::mutex m_cacheMutex;
    mutable std::array<std::pair<uint64_t, std::shared_ptr<const Bytes>>, 16> m_cache{};
    mutable size_t m_next = 0;
};

// The free-license EDAT's klicensee is a 16-byte constant in the decrypted EBOOT: every 4-byte aligned window is
// checked against the NPD dev hash (the check that passes is the key).
inline std::optional<Block> findKlicInElf(const KeyFile& keys, const Npd& npd, const Bytes& elf) {
    const Bytes& omac = keys.get("NP_OMAC_KEY_2", 16);
    for (size_t o = 0; o + 16 <= elf.size(); o += 4) {
        const uint8_t* k = elf.data() + o;
        int zeros = 0;
        for (int i = 0; i < 16; ++i) zeros += k[i] == 0;
        if (zeros > 6) continue;
        uint8_t key[16];
        for (int i = 0; i < 16; ++i) key[i] = k[i] ^ omac[i];
        if (cmac(Aes(key, 128), npd.raw, 0x60) == *reinterpret_cast<const Block*>(npd.devHash)) {
            Block b;
            std::memcpy(b.data(), k, 16);
            return b;
        }
    }
    return std::nullopt;
}

// ---------------------------------------------------------------- PARAM.SFO
inline std::map<std::string, std::string> parseSfo(const Bytes& b) {
    std::map<std::string, std::string> out;
    if (b.size() < 20 || std::memcmp(b.data(), "\0PSF", 4) != 0) return out;
    const uint32_t keyTable = le32(&b[8]), dataTable = le32(&b[12]), count = le32(&b[16]);
    for (uint32_t i = 0; i < count && 20 + i * 16 + 16 <= b.size(); ++i) {
        const uint8_t* e = &b[20 + i * 16];
        const uint16_t keyOff = le16(e), fmt = le16(e + 2);
        const uint32_t len = le32(e + 4), dataOff = le32(e + 12);
        if (keyTable + keyOff >= b.size() || dataTable + dataOff + len > b.size()) continue;
        const char* key = reinterpret_cast<const char*>(&b[keyTable + keyOff]);
        const std::string k(key, strnlen(key, b.size() - keyTable - keyOff));
        const uint8_t* d = &b[dataTable + dataOff];
        if (fmt == 0x0404 && len >= 4) out[k] = std::to_string(le32(d));
        else out[k] = std::string(reinterpret_cast<const char*>(d), strnlen(reinterpret_cast<const char*>(d), len));
    }
    return out;
}

}  // namespace hp
