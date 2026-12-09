#pragma once
// Bentley's Hackpack installer: AES (128/256: ECB, CBC, CTR), AES-CMAC, and the PS3 key file.
//
// The installer includes public PS3 format constants and accepts command-line overrides for diagnostics.
#include "../../ape-common/bytes.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <regex>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>
// the built-in public PS3 constants (CMake CANE_HACKPACK_BUILTIN_KEYS, default ON; the one file with key bytes: without
// it the installer needs a user key file, as before)
#if defined(CANE_HACKPACK_BUILTIN_KEYS) && __has_include("hp_keys_builtin.h")
#include "hp_keys_builtin.h"
#define HP_HAVE_BUILTIN_KEYS 1
#else
#define HP_HAVE_BUILTIN_KEYS 0
#endif

namespace hp {

using Block = std::array<uint8_t, 16>;

// ---------------------------------------------------------------- AES
class Aes {
public:
    Aes() = default;
    Aes(const uint8_t* key, size_t bits) { setKey(key, bits); }
    void setKey(const uint8_t* key, size_t bits) {
        tables();
        if (bits != 128 && bits != 256) throw std::runtime_error("AES key must be 128 or 256 bits");
        const int nk = int(bits / 32);
        m_rounds = nk + 6;
        const int total = 4 * (m_rounds + 1);
        for (int i = 0; i < nk; ++i)
            m_ek[i] = uint32_t(key[4 * i]) << 24 | uint32_t(key[4 * i + 1]) << 16 | uint32_t(key[4 * i + 2]) << 8 | key[4 * i + 3];
        uint32_t rcon = 1;
        for (int i = nk; i < total; ++i) {
            uint32_t t = m_ek[i - 1];
            if (i % nk == 0) {
                t = (t << 8) | (t >> 24);
                t = subWord(t) ^ (rcon << 24);
                rcon = xtime(uint8_t(rcon));
            } else if (nk > 6 && i % nk == 4) {
                t = subWord(t);
            }
            m_ek[i] = m_ek[i - nk] ^ t;
        }
    }
    void encrypt(const uint8_t in[16], uint8_t out[16]) const {
        uint8_t s[16];
        std::memcpy(s, in, 16);
        addRoundKey(s, 0);
        for (int r = 1; r < m_rounds; ++r) {
            subBytes(s), shiftRows(s), mixColumns(s), addRoundKey(s, r);
        }
        subBytes(s), shiftRows(s), addRoundKey(s, m_rounds);
        std::memcpy(out, s, 16);
    }
    void decrypt(const uint8_t in[16], uint8_t out[16]) const {
        uint8_t s[16];
        std::memcpy(s, in, 16);
        addRoundKey(s, m_rounds);
        for (int r = m_rounds - 1; r > 0; --r) {
            invShiftRows(s), invSubBytes(s), addRoundKey(s, r), invMixColumns(s);
        }
        invShiftRows(s), invSubBytes(s), addRoundKey(s, 0);
        std::memcpy(out, s, 16);
    }

private:
    struct Tables {
        uint8_t sbox[256], inv[256];
        Tables() {
            // the S-box from the multiplicative inverse in GF(2^8) and the affine map
            uint8_t p = 1, q = 1;
            do {
                p = uint8_t(p ^ (p << 1) ^ (p & 0x80 ? 0x1B : 0));
                q ^= q << 1, q ^= q << 2, q ^= q << 4;
                if (q & 0x80) q ^= 0x09;
                const uint8_t x = uint8_t(q ^ rotl(q, 1) ^ rotl(q, 2) ^ rotl(q, 3) ^ rotl(q, 4) ^ 0x63);
                sbox[p] = x;
            } while (p != 1);
            sbox[0] = 0x63;
            for (int i = 0; i < 256; ++i) inv[sbox[i]] = uint8_t(i);
        }
        static uint8_t rotl(uint8_t v, int n) { return uint8_t((v << n) | (v >> (8 - n))); }
    };
    static const Tables& tables() {
        static const Tables t;
        return t;
    }
    static uint8_t xtime(uint8_t v) { return uint8_t((v << 1) ^ (v & 0x80 ? 0x1B : 0)); }
    static uint8_t mul(uint8_t a, uint8_t b) {
        uint8_t r = 0;
        while (b) {
            if (b & 1) r ^= a;
            a = xtime(a), b >>= 1;
        }
        return r;
    }
    static uint32_t subWord(uint32_t w) {
        const auto& t = tables();
        return uint32_t(t.sbox[w >> 24]) << 24 | uint32_t(t.sbox[(w >> 16) & 255]) << 16 | uint32_t(t.sbox[(w >> 8) & 255]) << 8 |
               t.sbox[w & 255];
    }
    void addRoundKey(uint8_t s[16], int r) const {
        for (int c = 0; c < 4; ++c) {
            const uint32_t k = m_ek[r * 4 + c];
            s[c * 4] ^= uint8_t(k >> 24), s[c * 4 + 1] ^= uint8_t(k >> 16), s[c * 4 + 2] ^= uint8_t(k >> 8), s[c * 4 + 3] ^= uint8_t(k);
        }
    }
    static void subBytes(uint8_t s[16]) {
        for (int i = 0; i < 16; ++i) s[i] = tables().sbox[s[i]];
    }
    static void invSubBytes(uint8_t s[16]) {
        for (int i = 0; i < 16; ++i) s[i] = tables().inv[s[i]];
    }
    static void shiftRows(uint8_t s[16]) {
        uint8_t t[16];
        for (int c = 0; c < 4; ++c)
            for (int r = 0; r < 4; ++r) t[c * 4 + r] = s[((c + r) % 4) * 4 + r];
        std::memcpy(s, t, 16);
    }
    static void invShiftRows(uint8_t s[16]) {
        uint8_t t[16];
        for (int c = 0; c < 4; ++c)
            for (int r = 0; r < 4; ++r) t[((c + r) % 4) * 4 + r] = s[c * 4 + r];
        std::memcpy(s, t, 16);
    }
    static void mixColumns(uint8_t s[16]) {
        for (int c = 0; c < 4; ++c) {
            uint8_t* a = s + c * 4;
            const uint8_t a0 = a[0], a1 = a[1], a2 = a[2], a3 = a[3], all = uint8_t(a0 ^ a1 ^ a2 ^ a3);
            a[0] ^= all ^ xtime(uint8_t(a0 ^ a1));
            a[1] ^= all ^ xtime(uint8_t(a1 ^ a2));
            a[2] ^= all ^ xtime(uint8_t(a2 ^ a3));
            a[3] ^= all ^ xtime(uint8_t(a3 ^ a0));
        }
    }
    static void invMixColumns(uint8_t s[16]) {
        for (int c = 0; c < 4; ++c) {
            uint8_t* a = s + c * 4;
            const uint8_t a0 = a[0], a1 = a[1], a2 = a[2], a3 = a[3];
            a[0] = mul(a0, 14) ^ mul(a1, 11) ^ mul(a2, 13) ^ mul(a3, 9);
            a[1] = mul(a0, 9) ^ mul(a1, 14) ^ mul(a2, 11) ^ mul(a3, 13);
            a[2] = mul(a0, 13) ^ mul(a1, 9) ^ mul(a2, 14) ^ mul(a3, 11);
            a[3] = mul(a0, 11) ^ mul(a1, 13) ^ mul(a2, 9) ^ mul(a3, 14);
        }
    }
    uint32_t m_ek[60]{};
    int m_rounds = 10;
};

inline Block ecbEncrypt(const uint8_t* key, const uint8_t in[16]) {
    Block out;
    Aes(key, 128).encrypt(in, out.data());
    return out;
}
inline Block ecbDecrypt(const uint8_t* key, const uint8_t in[16]) {
    Block out;
    Aes(key, 128).decrypt(in, out.data());
    return out;
}
// CBC decryption in place (len a multiple of 16)
inline void cbcDecrypt(const Aes& aes, const uint8_t iv[16], uint8_t* data, size_t len) {
    uint8_t prev[16], cur[16];
    std::memcpy(prev, iv, 16);
    for (size_t o = 0; o + 16 <= len; o += 16) {
        std::memcpy(cur, data + o, 16);
        aes.decrypt(cur, data + o);
        for (int i = 0; i < 16; ++i) data[o + i] ^= prev[i];
        std::memcpy(prev, cur, 16);
    }
}
inline void cbcDecrypt(const uint8_t* key, size_t bits, const uint8_t iv[16], uint8_t* data, size_t len) {
    cbcDecrypt(Aes(key, bits), iv, data, len);
}
// add n to a 128-bit big-endian counter
inline void counterAdd(uint8_t ctr[16], uint64_t n) {
    for (int i = 15; i >= 0 && n; --i) {
        const uint64_t v = uint64_t(ctr[i]) + (n & 0xFF);
        ctr[i] = uint8_t(v);
        n = (n >> 8) + (v >> 8);
    }
}
// CTR in place; the counter starts at iv + blockIndex (16-byte blocks), data may start inside a block (skip bytes)
inline void ctrCrypt(const Aes& aes, const uint8_t iv[16], uint64_t blockIndex, size_t skip, uint8_t* data, size_t len) {
    uint8_t ctr[16], ks[16];
    std::memcpy(ctr, iv, 16);
    counterAdd(ctr, blockIndex);
    size_t o = 0;
    while (o < len) {
        aes.encrypt(ctr, ks);
        counterAdd(ctr, 1);
        for (size_t i = skip; i < 16 && o < len; ++i) data[o++] ^= ks[i];
        skip = 0;
    }
}

// AES-128-CMAC (RFC 4493)
inline Block cmac(const Aes& aes, const uint8_t* msg, size_t len) {
    auto dbl = [](Block b) {
        Block r;
        const bool carry = b[0] & 0x80;
        for (int i = 0; i < 16; ++i) r[i] = uint8_t((b[i] << 1) | (i < 15 ? b[i + 1] >> 7 : 0));
        if (carry) r[15] ^= 0x87;
        return r;
    };
    Block l{}, zero{};
    aes.encrypt(zero.data(), l.data());
    const Block k1 = dbl(l), k2 = dbl(k1);
    const size_t n = len ? (len + 15) / 16 : 1;
    Block x{}, last{};
    const size_t lastLen = len - (n - 1) * 16;
    if (len && lastLen == 16) {
        for (int i = 0; i < 16; ++i) last[i] = msg[(n - 1) * 16 + i] ^ k1[i];
    } else {
        for (size_t i = 0; i < lastLen; ++i) last[i] = msg[(n - 1) * 16 + i];
        last[lastLen] = 0x80;
        for (int i = 0; i < 16; ++i) last[i] ^= k2[i];
    }
    for (size_t b = 0; b + 1 < n; ++b) {
        for (int i = 0; i < 16; ++i) x[i] ^= msg[b * 16 + i];
        aes.encrypt(x.data(), x.data());
    }
    for (int i = 0; i < 16; ++i) x[i] ^= last[i];
    aes.encrypt(x.data(), x.data());
    return x;
}

inline std::string toHex(const uint8_t* p, size_t n) {
    static const char* d = "0123456789abcdef";
    std::string s;
    for (size_t i = 0; i < n; ++i) s += d[p[i] >> 4], s += d[p[i] & 15];
    return s;
}
inline Bytes fromHex(const std::string& s) {
    Bytes out;
    int hi = -1;
    for (char c : s) {
        int v;
        if (c >= '0' && c <= '9') v = c - '0';
        else if (c >= 'a' && c <= 'f') v = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') v = c - 'A' + 10;
        else if (c == ' ' || c == ',' || c == ':' || c == '\t') continue;
        else throw std::runtime_error("bad hex digit");
        if (hi < 0) hi = v;
        else out.push_back(uint8_t(hi << 4 | v)), hi = -1;
    }
    if (hi >= 0) throw std::runtime_error("odd number of hex digits");
    return out;
}

// ---------------------------------------------------------------- the key file
// A text file, one constant per line:  NAME = HEX   ('#', ';' or '//' starts a comment). The names and sizes it needs
// are in KeyFile::required(); an NPDRM SELF key pair is NPDRM_ERK_<revision hex> (32 bytes) and NPDRM_RIV_<revision hex>.
// Hand-made files may have a UTF-8 or UTF-16 BOM, CRLF line ends, lowercase names, quotes around a name or value,
// "0x" before the value or before every byte, and ',' / ':' / spaces between the bytes.
//
// KeyFile::check() says what is wrong with a chosen file before anything uses it (the launcher's "Choose PS3 key
// file…" once copied a 1.95 GB .pkg the user picked and the parser then failed on its bytes): the kind of file it is
// (a .pkg, .rap, EDAT, SELF, PSARC, disc image, archive, binary, too big), or the first bad line by number and constant
// name. A problem never carries a key's bytes.
inline constexpr uint64_t kKeyFileMaxBytes = 64 * 1024;   // a complete key file is ~1.5 KB
inline constexpr const char* kKeyFileFormatHint =
    "The PS3 key file is a small text file (ps3-keys.txt) with one PS3 constant per line, like RAP_KEY = <32 hex digits>. "
    "It is not the game's .pkg or .rap.";
struct KeyFileProblem {
    enum Kind { None, Unreadable, Empty, TooBig, Pkg, Rap, Edat, Self, Psarc, DiscImage, Archive, Binary, NoConstants, BadHex, OddHex, WrongSize, Missing };
    Kind kind = None;
    std::string file;              // the file's name (no folder), for the message
    uint64_t size = 0;             // the file's size in bytes
    int line = 0;                  // BadHex / OddHex / WrongSize: the line (1-based)
    std::string name;              // BadHex / OddHex / WrongSize: the constant
    size_t got = 0, need = 0;      // WrongSize: bytes
    std::string missing;           // Missing: the constants it lacks
    explicit operator bool() const { return kind != None; }
    // English text (the extractor's); the launcher has its own translated texts for the same kinds
    std::string message() const {
        const std::string f = "\"" + (file.empty() ? std::string("The key file") : file) + "\"";
        const std::string hint = std::string(" ") + kKeyFileFormatHint;
        auto mb = [&] { return std::to_string((size + (1u << 20) - 1) >> 20) + " MB"; };
        switch (kind) {
        case None: return {};
        case Unreadable: return "Cannot open the PS3 key file " + f + ".";
        case Empty: return f + " is empty, so it is not the PS3 key file." + hint;
        case TooBig: return f + " is too big to be the PS3 key file (" + mb() + ")." + hint;
        case Pkg: return f + " is a game package (.pkg), not the PS3 key file." + hint;
        case Rap: return f + " is a license file (.rap), not the PS3 key file: keep it beside the .pkg." + hint;
        case Edat:
        case Self:
        case Psarc: return f + " is one of the game's encrypted files, not the PS3 key file." + hint;
        case DiscImage: return f + " is a disc image, not the PS3 key file." + hint;
        case Archive: return f + " is an archive (.zip, .7z, .rar). Unpack it and choose the key file inside." + hint;
        case Binary: return f + " is not a text file, so it is not the PS3 key file." + hint;
        case NoConstants: return f + " has no lines like RAP_KEY = <32 hex digits>, so it is not the PS3 key file." + hint;
        case BadHex: return f + ", line " + std::to_string(line) + " (" + name + "): the value must be hex digits (0-9, A-F).";
        case OddHex: return f + ", line " + std::to_string(line) + " (" + name + "): the value has an odd number of hex digits.";
        case WrongSize:
            return f + ", line " + std::to_string(line) + " (" + name + "): the value has " + std::to_string(got) + " bytes; it needs " +
                   std::to_string(need) + ".";
        case Missing: return f + " lacks these PS3 constants: " + missing + ".";
        }
        return {};
    }
};

class KeyFile {
public:
    struct Need {
        const char* name;
        size_t size;
        const char* use;
    };
    static const std::vector<Need>& required() {
        static const std::vector<Need> list{
            {"NP_KLIC_FREE", 16, "free-license NPDRM (the EBOOT)"},
            {"NP_KLIC_KEY", 16, "NPDRM klicensee wrapping"},
            {"NP_OMAC_KEY_2", 16, "EDAT header check"},
            {"RAP_KEY", 16, ".rap license"},
            {"RAP_PBOX", 16, ".rap license"},
            {"RAP_E1", 16, ".rap license"},
            {"RAP_E2", 16, ".rap license"},
            {"EDAT_KEY_0", 16, "EDAT v1-3 blocks"},
            {"EDAT_KEY_1", 16, "EDAT v4 blocks"},
            {"EDAT_IV", 16, "EDAT blocks"},
            {"PKG_AES_KEY", 16, "PSN .pkg (PS3 items)"},
            {"PKG_AES_KEY2", 16, "PSN .pkg (PSP items)"},
        };
        return list;
    }
    // the size a constant this installer uses must have (0: a name it does not use)
    static size_t neededSize(const std::string& name) {
        for (const auto& r : required())
            if (name == r.name) return r.size;
        if (name.rfind("NPDRM_ERK_", 0) == 0) return 32;
        if (name.rfind("NPDRM_RIV_", 0) == 0) return 16;
        return 0;
    }
    // What the first bytes and the size say about a chosen file (head: its first bytes, at least 0x8006 when the file
    // is that long; fileName: for the extension and the message). None: it may be a key file (parse it next).
    static KeyFileProblem inspect(const std::string& head, uint64_t size, const std::string& fileName) {
        KeyFileProblem p;
        p.file = fileName, p.size = size;
        auto starts = [&](const char* m, size_t n) { return head.size() >= n && std::memcmp(head.data(), m, n) == 0; };
        std::string ext;
        if (const auto dot = fileName.rfind('.'); dot != std::string::npos) ext = fileName.substr(dot);
        std::string lowerName = fileName;
        for (auto& c : ext) c = char(std::tolower(static_cast<unsigned char>(c)));
        for (auto& c : lowerName) c = char(std::tolower(static_cast<unsigned char>(c)));
        if (size == 0) p.kind = KeyFileProblem::Empty;
        else if (starts("\x7FPKG", 4)) p.kind = KeyFileProblem::Pkg;
        else if (starts("NPD\0", 4)) p.kind = KeyFileProblem::Edat;
        else if (starts("SCE\0", 4)) p.kind = KeyFileProblem::Self;
        else if (starts("PSAR", 4)) p.kind = KeyFileProblem::Psarc;
        else if (starts("PK\x03\x04", 4) || starts("PK\x05\x06", 4) || starts("7z\xBC\xAF\x27\x1C", 6) || starts("Rar!\x1A\x07", 6) ||
                 starts("\x1F\x8B", 2) || starts("\xFD" "7zXZ\0", 6))
            p.kind = KeyFileProblem::Archive;
        else if ((head.size() >= 0x8006 && head.compare(0x8001, 5, "CD001") == 0) || starts("MComprHD", 8)) p.kind = KeyFileProblem::DiscImage;
        if (p.kind != KeyFileProblem::None) return p;
        // no known header: a text file of the right size may be a key file whatever its name; else name the kind by
        // the extension (or a 16-byte binary: a .rap's size)
        bool binary = false;
        for (size_t i = 0; i < head.size() && i < 4096; ++i) {
            const uint8_t c = uint8_t(head[i]);   // (a NUL or a control character: a .rap's 16 bytes may hold no NUL)
            binary |= c == 0 || (c < 0x20 && c != '\t' && c != '\n' && c != '\r' && c != '\f' && c != '\v');
        }
        if (head.size() >= 2 && ((uint8_t(head[0]) == 0xFF && uint8_t(head[1]) == 0xFE) || (uint8_t(head[0]) == 0xFE && uint8_t(head[1]) == 0xFF)))
            binary = false;   // (UTF-16 text: parseText converts it)
        if (!binary && size <= kKeyFileMaxBytes) return p;
        if (ext == ".pkg") p.kind = KeyFileProblem::Pkg;
        else if (ext == ".rap" || (binary && size == 16)) p.kind = KeyFileProblem::Rap;
        else if (ext == ".edat" || ext == ".sdat") p.kind = KeyFileProblem::Edat;
        else if (ext == ".self" || ext == ".sprx" || lowerName == "eboot.bin") p.kind = KeyFileProblem::Self;
        else if (ext == ".psarc") p.kind = KeyFileProblem::Psarc;
        else if (ext == ".iso" || ext == ".chd" || ext == ".cso" || ext == ".bin" || ext == ".img") p.kind = KeyFileProblem::DiscImage;
        else if (ext == ".zip" || ext == ".7z" || ext == ".rar" || ext == ".gz" || ext == ".xz" || ext == ".tar") p.kind = KeyFileProblem::Archive;
        else p.kind = size > kKeyFileMaxBytes ? KeyFileProblem::TooBig : KeyFileProblem::Binary;
        return p;
    }
    // Parses the text into out; a problem (Binary / NoConstants / BadHex / OddHex / WrongSize) for the first bad line of
    // a constant the installer uses (other lines are ignored, whatever they hold). Never puts a value in the problem.
    static KeyFileProblem parseText(std::string text, KeyFile& out, const std::string& fileName = {}) {
        KeyFileProblem p;
        p.file = fileName, p.size = text.size();
        // UTF-16 (Windows Notepad's "Unicode") -> bytes, when it is ASCII; a UTF-8 BOM is dropped
        if (text.size() >= 2 && ((uint8_t(text[0]) == 0xFF && uint8_t(text[1]) == 0xFE) || (uint8_t(text[0]) == 0xFE && uint8_t(text[1]) == 0xFF))) {
            const bool le = uint8_t(text[0]) == 0xFF;
            std::string a;
            for (size_t i = 2; i + 1 < text.size(); i += 2) {
                const char lo = le ? text[i] : text[i + 1], hi = le ? text[i + 1] : text[i];
                if (hi != '\0') return p.kind = KeyFileProblem::Binary, p;
                a += lo;
            }
            text = a;
        } else if (text.size() >= 3 && text.compare(0, 3, "\xEF\xBB\xBF") == 0) {
            text.erase(0, 3);
        }
        for (char c : text)
            if (c == '\0' || (uint8_t(c) < 0x20 && c != '\t' && c != '\n' && c != '\r' && c != '\f' && c != '\v')) return p.kind = KeyFileProblem::Binary, p;
        auto trim = [](std::string s) {
            const auto a = s.find_first_not_of(" \t\r\f\v"), b = s.find_last_not_of(" \t\r\f\v");
            return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
        };
        auto unquote = [&](std::string s) {
            s = trim(s);
            while (s.size() >= 2 && ((s.front() == '"' && s.back() == '"') || (s.front() == '\'' && s.back() == '\'') || (s.front() == '{' && s.back() == '}')))
                s = trim(s.substr(1, s.size() - 2));
            return s;
        };
        int lineNo = 0, found = 0;
        size_t pos = 0;
        while (pos <= text.size()) {
            // a line ends at \n, \r\n or a lone \r
            size_t end = text.find_first_of("\r\n", pos);
            if (end == std::string::npos) end = text.size();
            std::string line = text.substr(pos, end - pos);
            pos = end + (end < text.size() && text[end] == '\r' && end + 1 < text.size() && text[end + 1] == '\n' ? 2 : 1);
            ++lineNo;
            for (const char* c : {"#", ";", "//"})
                if (const auto h = line.find(c); h != std::string::npos) line.resize(h);
            const auto eq = line.find('=');
            if (eq == std::string::npos) continue;
            std::string name = unquote(line.substr(0, eq));
            for (auto& c : name) c = char(std::toupper(static_cast<unsigned char>(c)));
            std::string value = unquote(line.substr(eq + 1));
            while (!value.empty() && value.back() == ',') value = unquote(value.substr(0, value.size() - 1));
            if (name.empty()) continue;
            // the hex digits: "0x" before the value or before each byte, separators ' ' ',' ':' '-' tab
            Bytes v;
            int hi = -1;
            bool bad = false;
            for (size_t i = 0; i < value.size(); ++i) {
                const char c = value[i];
                const bool tokenStart = i == 0 || std::strchr(" \t,:-", value[i - 1]) != nullptr;
                if (c == '0' && tokenStart && i + 1 < value.size() && (value[i + 1] == 'x' || value[i + 1] == 'X') && hi < 0) {
                    ++i;
                    continue;
                }
                int d;
                if (c >= '0' && c <= '9') d = c - '0';
                else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
                else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
                else if (std::strchr(" \t,:-", c)) continue;
                else {
                    bad = true;
                    break;
                }
                if (hi < 0) hi = d;
                else v.push_back(uint8_t(hi << 4 | d)), hi = -1;
            }
            const size_t need = neededSize(name);
            if (need == 0) {
                if (!bad && hi < 0 && !v.empty()) out.m_keys[name] = v;   // (a name the installer does not use: kept if it is hex)
                continue;
            }
            p.line = lineNo, p.name = name;
            if (bad || (v.empty() && hi < 0)) return p.kind = KeyFileProblem::BadHex, p;
            if (hi >= 0) return p.kind = KeyFileProblem::OddHex, p;
            if (v.size() != need) return p.kind = KeyFileProblem::WrongSize, p.got = v.size(), p.need = need, p;
            out.m_keys[name] = std::move(v);
            p.line = 0, p.name.clear();
            ++found;
        }
        if (!found) p.kind = KeyFileProblem::NoConstants;
        return p;
    }
    // Checks a chosen file before anything copies or uses it: inspect(), then parseText() of a small text file, then
    // the constants the Hackpack needs (Missing). out: the parsed keys (when it gets that far). fileName: the name the
    // message shows ("" = the path's file name).
    // base: constants the file is laid over (the built-in ones): the file's values win, and Missing counts the merge.
    static KeyFileProblem check(const std::filesystem::path& path, KeyFile* out = nullptr, std::string fileName = {}, const KeyFile* base = nullptr) {
        if (fileName.empty()) {
            try {
                fileName = path.filename().string();
            } catch (...) {
                fileName = "the key file";
            }
        }
        KeyFileProblem p;
        p.file = fileName;
        std::error_code ec;
        const auto size = std::filesystem::file_size(path, ec);
        std::ifstream f(path, std::ios::binary);
        if (ec || !f) return p.kind = KeyFileProblem::Unreadable, p;
        p.size = size;
        std::string head(size_t(std::min<uint64_t>(size, kKeyFileMaxBytes + 1)), '\0');
        f.read(head.data(), std::streamsize(head.size()));
        head.resize(size_t(f.gcount()));
        if (auto q = inspect(head, size, fileName)) return q;
        KeyFile k;
        if (auto q = parseText(head, k, fileName)) return q.size = size, q;
        if (base) {
            KeyFile merged = *base;
            merged.overlay(k);
            k = std::move(merged);
        }
        if (const auto m = k.missing(); !m.empty()) p.kind = KeyFileProblem::Missing, p.missing = m;
        if (out) *out = std::move(k);
        return p;
    }
    // load / parse: throw the problem's English message (load: every problem but Missing; installHackpack names the
    // missing constants itself, and the --hackpack-dump tools may need only a few of them)
    static KeyFile load(const std::filesystem::path& path) {
        KeyFile k;
        if (const auto p = check(path, &k); p && p.kind != KeyFileProblem::Missing) throw std::runtime_error(p.message());
        return k;
    }
    // The built-in public constants (hp_keys_builtin.h; empty without it) and whether this build has them.
    static constexpr bool hasBuiltin() { return HP_HAVE_BUILTIN_KEYS != 0; }
    static KeyFile builtin() {
        KeyFile k;
#if HP_HAVE_BUILTIN_KEYS
        for (const auto& c : builtin_keys::kConstants) k.set(c.name, Bytes(c.bytes, c.bytes + c.size));
#endif
        return k;
    }
    // The keys to use: the key file at path laid over the built-in constants when it exists, else the built-in ones;
    // throws the problem's message (a missing file without built-in constants: Unreadable).
    static KeyFile loadOrBuiltin(const std::filesystem::path& path) {
        std::error_code ec;
        if (hasBuiltin() && (path.empty() || !std::filesystem::exists(path, ec))) return builtin();
        const KeyFile base = builtin();
        KeyFile k;
        if (const auto p = check(path, &k, {}, hasBuiltin() ? &base : nullptr); p && p.kind != KeyFileProblem::Missing) throw std::runtime_error(p.message());
        return k;
    }
    // the other file's constants replace / add to these
    void overlay(const KeyFile& over) {
        for (const auto& [n, v] : over.m_keys) m_keys[n] = v;
    }
    static KeyFile parse(const std::string& text) {
        KeyFile k;
        if (const auto p = parseText(text, k)) throw std::runtime_error(p.message());
        return k;
    }
    // An RPCS3 source checkout's rpcs3/Crypto/key_vault.h + key_vault.cpp (the folder holding them): the same
    // constants, read from the user's own copy. Used by --hackpack-make-keyfile.
    static KeyFile fromKeyVault(const std::filesystem::path& folder) {
        auto read = [&](const char* n) {
            std::ifstream f(folder / n);
            if (!f) throw std::runtime_error(std::string("Cannot open ") + (folder / n).string());
            std::stringstream ss;
            ss << f.rdbuf();
            return ss.str();
        };
        const std::string h = read("key_vault.h"), c = read("key_vault.cpp");
        KeyFile k;
        const std::regex arr(R"(constexpr\s+u8\s+(\w+)\s*\[[^\]]*\]\s*=\s*\{([^}]*)\})");
        for (std::sregex_iterator it(h.begin(), h.end(), arr), end; it != end; ++it) {
            Bytes v;
            const std::string body = (*it)[2];
            const std::regex byte(R"(0x([0-9A-Fa-f]{2}))");
            for (std::sregex_iterator b(body.begin(), body.end(), byte); b != end; ++b) v.push_back(uint8_t(std::stoul((*b)[1], nullptr, 16)));
            k.m_keys[(*it)[1]] = v;
        }
        const auto start = c.find("LoadSelfNPDRMKeys");
        if (start != std::string::npos) {
            const std::string body = c.substr(start, c.find("\n}\n", start) - start);
            const std::regex e(R"re(emplace_back\(\s*0x[0-9A-Fa-f]+,\s*0x[0-9A-Fa-f]+,\s*0x([0-9A-Fa-f]+),\s*KEY_NPDRM,\s*"([0-9A-Fa-f]+)",\s*"([0-9A-Fa-f]+)")re");
            for (std::sregex_iterator it(body.begin(), body.end(), e), end; it != end; ++it) {
                char rev[8];
                std::snprintf(rev, sizeof rev, "%02X", unsigned(std::stoul((*it)[1], nullptr, 16)));
                k.m_keys[std::string("NPDRM_ERK_") + rev] = fromHex((*it)[2]);
                k.m_keys[std::string("NPDRM_RIV_") + rev] = fromHex((*it)[3]);
            }
        }
        return k;
    }
    // the key file text for the constants this installer uses
    std::string text() const {
        std::string s = "# PS3 constants for the Bentley's Hackpack installer (SafeHouse). Keep this file private.\n";
        for (const auto& [n, v] : m_keys) {
            bool used = n.rfind("NPDRM_", 0) == 0;
            for (const auto& r : required()) used |= n == r.name;
            if (used) s += n + " = " + toHex(v.data(), v.size()) + "\n";
        }
        return s;
    }
    bool has(const std::string& name) const { return m_keys.count(name) != 0; }
    const Bytes& get(const std::string& name, size_t size) const {
        const auto it = m_keys.find(name);
        if (it == m_keys.end()) throw std::runtime_error("The PS3 key file has no " + name);
        if (it->second.size() != size) throw std::runtime_error("The PS3 key file's " + name + " has the wrong size");
        return it->second;
    }
    // the names a usable file lacks ("" when complete for the Hackpack: free/K license, EDAT v4, pkg, SELF rev 0x1C)
    std::string missing() const {
        std::string out;
        for (const auto& r : required())
            if (!has(r.name) || m_keys.at(r.name).size() != r.size) out += std::string(out.empty() ? "" : ", ") + r.name;
        if (!has("NPDRM_ERK_1C") || !has("NPDRM_RIV_1C")) out += std::string(out.empty() ? "" : ", ") + "NPDRM_ERK_1C/NPDRM_RIV_1C";
        return out;
    }
    void set(const std::string& name, Bytes v) { m_keys[name] = std::move(v); }

private:
    std::map<std::string, Bytes> m_keys;
};

}  // namespace hp
