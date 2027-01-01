// Bentley's Hackpack installer: parser tests on synthetic data (no game data, no real keys: every key here is made up).
// ctest -R hackpack (CANE_BUILD_BENTLEY=ON).
#include <cstdio>
#include <fstream>
#include <iostream>
#include <random>

#include "../../ape-common/tests/psarc_fixture.h"
#include "hp_dump.h"

namespace {
namespace fs = std::filesystem;
int g_failed = 0;
#define CHECK(cond)                                                                   \
    do {                                                                              \
        if (!(cond)) {                                                                \
            std::cerr << __FILE__ << ":" << __LINE__ << ": CHECK failed: " #cond "\n"; \
            ++g_failed;                                                               \
        }                                                                             \
    } while (0)

using ape::test::buildPsarc;
using hp::Bytes;
void put32be(Bytes& b, size_t o, uint32_t v) {
    if (b.size() < o + 4) b.resize(o + 4);
    b[o] = uint8_t(v >> 24), b[o + 1] = uint8_t(v >> 16), b[o + 2] = uint8_t(v >> 8), b[o + 3] = uint8_t(v);
}
void put16be(Bytes& b, size_t o, uint16_t v) {
    if (b.size() < o + 2) b.resize(o + 2);
    b[o] = uint8_t(v >> 8), b[o + 1] = uint8_t(v);
}
void app32be(Bytes& b, uint32_t v) { put32be(b, b.size(), v); }
void app32le(Bytes& b, uint32_t v) {
    for (int i = 0; i < 4; ++i) b.push_back(uint8_t(v >> (8 * i)));
}
Bytes bytes(const std::string& s) { return Bytes(s.begin(), s.end()); }
Bytes randomBytes(size_t n, uint32_t seed) {
    std::mt19937 r(seed);
    Bytes b(n);
    for (auto& x : b) x = uint8_t(r());
    return b;
}
void cbcEncrypt(const hp::Aes& aes, const uint8_t iv[16], uint8_t* d, size_t n) {
    uint8_t prev[16];
    std::memcpy(prev, iv, 16);
    for (size_t o = 0; o < n; o += 16) {
        for (int i = 0; i < 16; ++i) d[o + i] ^= prev[i];
        aes.encrypt(d + o, d + o);
        std::memcpy(prev, d + o, 16);
    }
}
// ---------------------------------------------------------------- builders
struct XNode {
    std::string name;
    std::string text;
    std::vector<std::pair<std::string, hp::XmbValue>> attrs;
    std::vector<XNode> children;
};
// writes a big-endian XMB the way the game's files are laid out
Bytes buildXmb(const std::vector<XNode>& roots) {
    Bytes b(0x14 + 4 * roots.size(), 0);
    std::memcpy(b.data(), "XMLB", 4);
    put32be(b, 4, 0x00040000);
    std::memcpy(b.data() + 8, "PS3 ", 4);
    put16be(b, 0x10, uint16_t(roots.size()));
    std::function<uint32_t(const XNode&, uint32_t)> node = [&](const XNode& n, uint32_t parent) {
        const uint32_t o = uint32_t(b.size());
        b.resize(o + 0x18 + 4 * ((n.attrs.size() + 7) / 8));
        put32be(b, o, hp::xmbHash(n.name));
        put32be(b, o + 8, parent);
        put16be(b, o + 12, uint16_t(n.children.size()));
        put16be(b, o + 14, uint16_t(n.attrs.size()));
        for (size_t a = 0; a < n.attrs.size(); ++a) {
            const size_t w = o + 0x18 + 4 * (a / 8);
            put32be(b, w, hp::be32(&b[w]) | uint32_t(n.attrs[a].second.type) << (4 * (a % 8)));
        }
        if (!n.text.empty()) {
            put32be(b, o + 4, uint32_t(b.size()));
            b.insert(b.end(), n.text.begin(), n.text.end());
            b.push_back(0);
            while (b.size() % 4) b.push_back(0);
        }
        uint32_t ct = 0, at = 0;
        if (!n.children.empty()) ct = uint32_t(b.size()), b.resize(b.size() + 4 * n.children.size());
        if (!n.attrs.empty()) at = uint32_t(b.size()), b.resize(b.size() + 8 * n.attrs.size());
        put32be(b, o + 16, ct), put32be(b, o + 20, at);
        for (size_t a = 0; a < n.attrs.size(); ++a) {
            const auto& v = n.attrs[a].second;
            put32be(b, at + 8 * a, hp::xmbHash(n.attrs[a].first));
            put32be(b, at + 8 * a + 4, uint32_t(b.size()));
            switch (v.type) {
                case hp::XmbType::String:
                    app32be(b, hp::xmbHash(v.str));
                    b.insert(b.end(), v.str.begin(), v.str.end());
                    b.push_back(0);
                    while (b.size() % 4) b.push_back(0);
                    break;
                case hp::XmbType::Int:
                case hp::XmbType::Color: app32be(b, uint32_t(v.i)); break;
                default:
                    for (int k = 0; k < hp::xmbTypeFloats(v.type); ++k) {
                        uint32_t u;
                        std::memcpy(&u, &v.f[k], 4);
                        app32be(b, u);
                    }
            }
        }
        for (size_t c = 0; c < n.children.size(); ++c) {
            const uint32_t co = node(n.children[c], o);
            put32be(b, ct + 4 * c, co);
        }
        return o;
    };
    for (size_t r = 0; r < roots.size(); ++r) put32be(b, 0x14 + 4 * r, node(roots[r], 0));
    put32be(b, 12, uint32_t(b.size()));
    return b;
}
hp::XmbValue vstr(const std::string& s) {
    hp::XmbValue v;
    v.type = hp::XmbType::String, v.str = s;
    return v;
}
hp::XmbValue vint(int32_t i, hp::XmbType t = hp::XmbType::Int) {
    hp::XmbValue v;
    v.type = t, v.i = i;
    return v;
}
hp::XmbValue vflt(std::initializer_list<float> f) {
    hp::XmbValue v;
    v.type = f.size() == 1 ? hp::XmbType::Float : f.size() == 2 ? hp::XmbType::Vec2 : hp::XmbType::Vec3;
    int k = 0;
    for (float x : f) v.f[k++] = x;
    return v;
}

// chunk builders for the cooked level container
Bytes chunk(const char* tag, const Bytes& payload) {
    Bytes b(tag, tag + 4);
    app32le(b, uint32_t(payload.size() + 4));
    b.insert(b.end(), payload.begin(), payload.end());
    return b;
}
Bytes cat(std::initializer_list<Bytes> parts) {
    Bytes b;
    for (const auto& p : parts) b.insert(b.end(), p.begin(), p.end());
    return b;
}
// a GTF with one swizzled 8x8 A8R8G8B8 texture (1 mip) and one 8x8 DXT1
Bytes buildGtf(uint32_t seed) {
    Bytes g(12 + 2 * 36, 0);
    put32be(g, 0, 0x020101FF), put32be(g, 8, 2);
    const size_t argbOff = 128, argbSize = 8 * 8 * 4, dxtOff = argbOff + argbSize, dxtSize = 2 * 2 * 8;
    g.resize(dxtOff + dxtSize, 0);
    put32be(g, 4, uint32_t(g.size()));
    auto tex = [&](int i, uint8_t fmt, size_t off, size_t size) {
        const size_t e = 12 + 36 * size_t(i);
        put32be(g, e, uint32_t(i)), put32be(g, e + 4, uint32_t(off)), put32be(g, e + 8, uint32_t(size));
        g[e + 12] = fmt, g[e + 13] = 1, g[e + 14] = 2, g[e + 15] = 0;
        put32be(g, e + 16, 0xAAE4), put16be(g, e + 20, 8), put16be(g, e + 22, 8), put16be(g, e + 24, 1);
    };
    tex(0, 0x85, argbOff, argbSize);
    tex(1, 0x86, dxtOff, dxtSize);
    const Bytes px = randomBytes(argbSize + dxtSize, seed);
    std::copy(px.begin(), px.end(), g.begin() + long(argbOff));
    return g;
}
Bytes buildCooked(const Bytes& sharedGtf, const Bytes& ownGtf, const Bytes& xmb) {
    const Bytes texProfile = chunk("PROF", cat({chunk("PRFN", bytes(std::string("Texture") + '\0')),
                                                chunk("TEXR", cat({chunk("TXRH", bytes(std::string("\x01\x02\x03\x04SharedA_C.tga\0\0\0", 20))), chunk("TGTF", sharedGtf)})),
                                                chunk("TEXR", cat({chunk("TXRH", bytes(std::string("\x01\x02\x03\x05OwnB_C.tga\0\0", 16))), chunk("TGTF", ownGtf)})),
                                                chunk("PRFE", Bytes(0))}));
    const Bytes dirProfile = chunk("PROF", cat({chunk("PRFN", bytes(std::string("Director") + '\0')),
                                                chunk("DIRF", cat({chunk("DIRH", bytes(std::string("\0Scripts\\Levels\\Test\\Director.xmb\0\0\0", 37))), chunk("DIRD", xmb)})),
                                                chunk("PRFE", Bytes(0))}));
    return chunk("FORM", cat({chunk("PLAT", Bytes{1, 3, 0, 0}), texProfile, dirProfile}));
}

// ---------------------------------------------------------------- tests
void testAes() {
    uint8_t k[32], p[16], o[16];
    for (int i = 0; i < 32; ++i) k[i] = uint8_t(i);
    for (int i = 0; i < 16; ++i) p[i] = uint8_t(i * 0x11);
    hp::Aes(k, 128).encrypt(p, o);
    CHECK(hp::toHex(o, 16) == "69c4e0d86a7b0430d8cdb78070b4c55a");  // FIPS-197 C.1
    hp::Aes(k, 256).encrypt(p, o);
    CHECK(hp::toHex(o, 16) == "8ea2b7ca516745bfeafc49904b496089");  // FIPS-197 C.3
    uint8_t d[16];
    hp::Aes(k, 256).decrypt(o, d);
    CHECK(std::memcmp(d, p, 16) == 0);
    const Bytes key = hp::fromHex("2b7e151628aed2a6abf7158809cf4f3c"), msg = hp::fromHex("6bc1bee22e409f96e93d7e117393172aae2d8a571e03ac9c9eb76fac45af8e5130c81c46a35ce411");
    const hp::Aes a(key.data(), 128);
    CHECK(hp::toHex(hp::cmac(a, nullptr, 0).data(), 16) == "bb1d6929e95937287fa37d129b756746");  // RFC 4493
    CHECK(hp::toHex(hp::cmac(a, msg.data(), 16).data(), 16) == "070a16b46b4d4144f79bdd9dd04a287c");
    CHECK(hp::toHex(hp::cmac(a, msg.data(), 40).data(), 16) == "dfa66747de9ae63030ca32611497c827");
    // CTR starting inside a block == the same bytes of one long run
    Bytes run = randomBytes(100, 1), part(run.begin() + 37, run.end());
    const uint8_t iv[16]{0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFE};
    hp::ctrCrypt(a, iv, 0, 0, run.data(), run.size());
    hp::ctrCrypt(a, iv, 37 / 16, 37 % 16, part.data(), part.size());
    CHECK(std::equal(part.begin(), part.end(), run.begin() + 37));
}

void testKeyFile() {
    const auto k = hp::KeyFile::parse("# comment\nNP_KLIC_FREE = 00112233445566778899aabbccddeeff\nRAP_KEY=00 11 22 33 44 55 66 77 88 99 aa bb cc dd ee ff  # x\n");
    CHECK(k.has("NP_KLIC_FREE") && k.has("RAP_KEY"));
    CHECK(k.get("RAP_KEY", 16)[15] == 0xFF);
    CHECK(!k.missing().empty());
    bool threw = false;
    try {
        k.get("NP_KLIC_FREE", 32);
    } catch (...) {
        threw = true;
    }
    CHECK(threw);
}

// KeyFile::check: what the launcher validates before it copies a chosen key file (a user picked the 1.95 GB .pkg as the
// "PS3 key file" and got "bad hex digit in key file"). Synthetic values only: wrong keys are fine for these checks.
std::string syntheticKeyText(const std::string& eol = "\n", bool variants = false) {
    std::string t = variants ? "\xEF\xBB\xBF; hand-made" + eol : "# PS3 constants" + eol;
    uint32_t seed = 1;
    auto hex = [&](size_t n) {
        const Bytes b = randomBytes(n, seed++);
        return hp::toHex(b.data(), b.size());
    };
    int i = 0;
    for (const auto& r : hp::KeyFile::required()) {
        std::string name = r.name, v = hex(r.size);
        if (variants) {
            switch (i++ % 5) {
            case 0: for (auto& c : name) c = char(std::tolower(static_cast<unsigned char>(c))); break;   // lowercase name
            case 1: v = "0x" + v; break;                                                                     // 0x prefix
            case 2: v = "\"" + v + "\""; name = "\"" + name + "\""; break;                                  // quotes
            case 3: {                                                                                        // 0x per byte
                std::string w;
                for (size_t j = 0; j < v.size(); j += 2) w += (j ? ", 0x" : "0x") + v.substr(j, 2);
                v = "{ " + w + " },";
                break;
            }
            default: v += "  // trailing comment"; break;
            }
        }
        t += name + " = " + v + eol;
    }
    t += "NPDRM_ERK_1C = " + hex(32) + eol + "NPDRM_RIV_1C = " + hex(16) + eol;
    return t;
}
void testKeyFileCheck() {
    const fs::path dir = fs::temp_directory_path() / ("hp-keyfile-test-" + std::to_string(std::random_device{}()));
    fs::create_directories(dir);
    auto write = [&](const std::string& name, const std::string& bytes) {
        std::ofstream(dir / name, std::ios::binary).write(bytes.data(), std::streamsize(bytes.size()));
        return dir / name;
    };
    using K = hp::KeyFileProblem;
    auto kind = [&](const fs::path& p) { return hp::KeyFile::check(p).kind; };
    // good files: plain, CRLF, lone CR, the hand-made variants (BOM, ';' comments, lowercase, 0x, quotes, braces), UTF-16
    hp::KeyFile k;
    CHECK(!hp::KeyFile::check(write("ps3-keys.txt", syntheticKeyText()), &k) && k.missing().empty());
    CHECK(kind(write("crlf.txt", syntheticKeyText("\r\n"))) == K::None);
    CHECK(kind(write("cr.txt", syntheticKeyText("\r"))) == K::None);
    hp::KeyFile kv;
    CHECK(!hp::KeyFile::check(write("variants.txt", syntheticKeyText("\r\n", true)), &kv) && kv.missing().empty());
    for (const auto& r : hp::KeyFile::required()) CHECK(kv.has(r.name) && k.get(r.name, r.size) == kv.get(r.name, r.size));
    {
        const std::string a = syntheticKeyText();
        std::string u16 = "\xFF\xFE";
        for (char c : a) u16 += c, u16 += '\0';
        CHECK(kind(write("utf16.txt", u16)) == K::None);
    }
    // a game package (the user's case): by its header whatever the name, and by the name when it is too big
    std::string pkg = std::string("\x7FPKG\x80\x00\x00\x01", 8) + std::string(4096, '\x5A');
    const auto pp = hp::KeyFile::check(write("UP9000-NPUA80882_00-HACKPACK.pkg", pkg));
    CHECK(pp.kind == K::Pkg && pp.file == "UP9000-NPUA80882_00-HACKPACK.pkg");
    CHECK(pp.message().find(".pkg") != std::string::npos && pp.message().find("ps3-keys.txt") != std::string::npos);
    CHECK(kind(write("renamed.txt", pkg)) == K::Pkg);
    CHECK(kind(write("big.pkg", std::string(hp::kKeyFileMaxBytes + 100, 'A'))) == K::Pkg);
    CHECK(kind(write("big.txt", std::string(hp::kKeyFileMaxBytes + 100, 'A'))) == K::TooBig);
    // a .rap (16 binary bytes), EDAT / SELF / PSARC / ISO / zip headers, other binary, empty
    std::string rap(16, '\0');
    for (int i = 0; i < 16; ++i) rap[size_t(i)] = char(i * 17);
    CHECK(kind(write("EP9000-NPUA80882_00-HACKPACKFULL0001.rap", rap)) == K::Rap);
    CHECK(kind(write("license", rap)) == K::Rap);
    // (a .rap without a NUL byte: the user's own .rap was reported as "not a text file")
    std::string rap2 = "\x8A\x13\x01\xF2\x7C\x99\x05\xBE\x44\x02\xD1\x6E\x1F\xA0\x37\xC8";
    CHECK(rap2.size() == 16 && rap2.find('\0') == std::string::npos);
    CHECK(kind(write("UP9000-NPUA80882_00-KBENTLEYSH000001.rap", rap2)) == K::Rap);
    CHECK(kind(write("license2", rap2)) == K::Rap);
    CHECK(kind(write("a.edat", std::string("NPD\0\0\0\0\4", 8) + std::string(200, '\1'))) == K::Edat);
    CHECK(kind(write("EBOOT.BIN", std::string("SCE\0\0\0\0\2", 8) + std::string(200, '\1'))) == K::Self);
    CHECK(kind(write("data.psarc", "PSAR" + std::string(200, '\1'))) == K::Psarc);
    {
        std::string iso(0x8800, '\0');
        iso.replace(0x8001, 5, "CD001");
        CHECK(kind(write("game.iso", iso)) == K::DiscImage);
    }
    CHECK(kind(write("keys.zip", std::string("PK\3\4", 4) + std::string(100, '\0'))) == K::Archive);
    CHECK(kind(write("blob.dat", std::string("\x01\x02\x00\x03text", 8))) == K::Binary);
    CHECK(kind(write("empty.txt", "")) == K::Empty);
    CHECK(kind(dir / "does-not-exist.txt") == K::Unreadable);
    // text that is not a key file, a partial file, bad lines (line number + constant, never the value)
    CHECK(kind(write("readme.txt", "Bentley's Hackpack\nInstall the .pkg and the .rap.\n")) == K::NoConstants);
    const auto partial = hp::KeyFile::check(write("partial.txt", "RAP_KEY = " + std::string(32, 'a') + "\n"));
    CHECK(partial.kind == K::Missing && partial.missing.find("PKG_AES_KEY") != std::string::npos && partial.missing.find("RAP_KEY,") == std::string::npos);
    // laid over a base (the built-in constants): the file's values win, the merge is complete
    {
        const hp::KeyFile full = hp::KeyFile::parse(syntheticKeyText());
        hp::KeyFile merged;
        CHECK(!hp::KeyFile::check(dir / "partial.txt", &merged, {}, &full) && merged.missing().empty());
        CHECK(merged.get("RAP_KEY", 16) == Bytes(16, 0xAA) && merged.get("PKG_AES_KEY", 16) == full.get("PKG_AES_KEY", 16));
        // the built-in constants (hp_keys_builtin.h, when this build has them): complete, the right sizes
        if (hp::KeyFile::hasBuiltin()) CHECK(hp::KeyFile::builtin().missing().empty());
        else CHECK(hp::KeyFile::builtin().missing() != "");
        // loadOrBuiltin: no file -> the built-in constants (without them: the missing file's problem)
        bool threw = false;
        try {
            const hp::KeyFile b = hp::KeyFile::loadOrBuiltin(dir / "none.txt");
            CHECK(hp::KeyFile::hasBuiltin() && b.missing().empty());
        } catch (const std::exception&) {
            threw = true;
        }
        CHECK(threw != hp::KeyFile::hasBuiltin());
    }
    const std::string invalidHex = "0123456789abcdef0123456789abcdeZ";
    const auto bad = hp::KeyFile::check(write("bad.txt", "# x\n\nNP_KLIC_FREE = " + std::string(32, 'b') + "\nRAP_KEY = " + invalidHex + "\n"));
    CHECK(bad.kind == K::BadHex && bad.line == 4 && bad.name == "RAP_KEY" && bad.message().find("line 4 (RAP_KEY)") != std::string::npos &&
          bad.message().find("0123456789") == std::string::npos);
    const auto odd = hp::KeyFile::check(write("odd.txt", "rap_e1 = " + std::string(31, 'c') + "\n"));
    CHECK(odd.kind == K::OddHex && odd.line == 1 && odd.name == "RAP_E1");
    const auto size = hp::KeyFile::check(write("size.txt", "\n\nEDAT_IV = 0x" + std::string(30, 'd') + "\n"));
    CHECK(size.kind == K::WrongSize && size.line == 3 && size.name == "EDAT_IV" && size.got == 15 && size.need == 16);
    CHECK(kind(write("erk.txt", "NPDRM_ERK_1C = " + std::string(32, 'e') + "\n")) == K::WrongSize);   // (32 bytes, not 16)
    // a constant the installer does not use may hold anything; KeyFile::parse / load throw the same messages
    CHECK(kind(write("extra.txt", "VERSION = 1.2 beta\n" + syntheticKeyText())) == K::None);
    bool threw = false;
    try {
        hp::KeyFile::load(dir / "UP9000-NPUA80882_00-HACKPACK.pkg");
    } catch (const std::exception& e) {
        threw = std::string(e.what()).find("game package") != std::string::npos;
    }
    CHECK(threw);
    std::error_code ec;
    fs::remove_all(dir, ec);
}

hp::KeyFile fakeKeys() {
    hp::KeyFile k;
    uint32_t seed = 100;
    for (const auto& r : hp::KeyFile::required()) k.set(r.name, randomBytes(r.size, seed++));
    Bytes pbox(16);
    for (int i = 0; i < 16; ++i) pbox[i] = uint8_t((i * 7) % 16);
    k.set("RAP_PBOX", pbox);
    k.set("NPDRM_ERK_1C", randomBytes(32, 7)), k.set("NPDRM_RIV_1C", randomBytes(16, 8));
    return k;
}

void testXmb() {
    XNode child{"Spawn", "", {{"Name", vstr("Small")}, {"Count", vint(3)}, {"Scale", vflt({0.5f})}}, {}};
    XNode grand{"Point", "inner text", {{"Pos", vflt({1, 2, 3})}, {"UV", vflt({0.25f, 0.75f})}, {"Tint", vint(int32_t(0xFF8000FFu), hp::XmbType::Color)}}, {}};
    XNode many{"Many", "", {}, {}};
    for (int i = 0; i < 11; ++i) many.attrs.push_back({"A" + std::to_string(i), i % 2 ? vint(i) : vstr("s" + std::to_string(i))});
    child.children.push_back(grand);
    XNode root{"ENTITIES", "", {}, {child, many}};
    const Bytes x = buildXmb({root, XNode{"Second", "", {}, {}}});
    const auto d = hp::XmbDoc::parse(x);
    CHECK(d.roots.size() == 2);
    CHECK(d.roots[0].name == hp::xmbHash("Entities"));  // the hash ignores case
    CHECK(d.roots[0].children.size() == 2);
    const auto& c = d.roots[0].children[0];
    CHECK(c.attr("Name") && c.attr("Name")->str == "Small");
    CHECK(c.attr("count") && c.attr("count")->i == 3);
    CHECK(c.children[0].text == "inner text");
    CHECK(c.children[0].attr("Pos")->f[2] == 3.0f);
    CHECK(uint32_t(c.children[0].attr("Tint")->i) == 0xFF8000FFu);
    CHECK(d.roots[0].children[1].attrs.size() == 11 && d.roots[0].children[1].attrs[9].second.i == 9);
    CHECK(d.hashMismatches == 0);
    hp::XmbNames names;
    for (auto n : {"ENTITIES", "Spawn", "Name", "Count", "Scale", "Point", "Pos", "UV", "Tint"}) names.add(n);
    const std::string t = hp::xmbToText(d, names);
    CHECK(t.find("<Spawn Name=\"Small\" Count=\"3\" Scale=\"0.5\">") != std::string::npos);
    CHECK(t.find("Pos=\"(1.0, 2.0, 3.0)\"") != std::string::npos);
    CHECK(t.find("Tint=\"#ff8000ff\"") != std::string::npos);
    CHECK(t.find("h_") != std::string::npos);  // unknown names print as their hash
    const Bytes le = hp::XmbDoc::toLittleEndian(x);
    CHECK(std::memcmp(le.data(), "XMBL", 4) == 0 && le != x);
    CHECK(hp::xmbToText(hp::XmbDoc::parse(le), names) == t);
    CHECK(hp::XmbDoc::toBigEndian(le) == x);
    // the hash: h*31 + upper-case byte, bytes >= 0x80 sign-extended
    CHECK(hp::xmbHash("Name") == 0x0024728Bu);
    CHECK(hp::xmbHash("\xC3") == uint32_t(int32_t(int8_t(0xC3))));
    // damaged input fails cleanly
    Bytes bad = x;
    put32be(bad, 0x14, 0x7FFFFFF0);
    bool threw = false;
    try {
        hp::XmbDoc::parse(bad);
    } catch (const std::exception&) {
        threw = true;
    }
    CHECK(threw);
    CHECK(hp::hackpackXmbNames().size() > 1000);
}

void testPsarc() {
    const Bytes big = randomBytes(150000, 3), small = bytes("hello psarc");
    const Bytes p = buildPsarc({{"/Scripts/A.xmb", small}, {"/Levels/Big.bin", big}, {"/Empty.txt", Bytes{}}});
    const hp::Psarc ps(std::make_shared<hp::MemorySource>(p));
    CHECK(ps.entries().size() == 4);
    CHECK(ps.entries()[2].name == "/Levels/Big.bin");
    CHECK(ps.read(1) == small);
    CHECK(ps.read(2) == big);
    CHECK(ps.read(3).empty());
    CHECK(ps.find("levels\\big.BIN") == size_t(2));
}

void testPkgEdat() {
    const hp::KeyFile keys = fakeKeys();
    // ---- EDAT (license 3, NPD v4, flags 0x8 | 0x20 | 0x3C-like: encrypted key, metadata before each block)
    const Bytes klic = randomBytes(16, 11);
    const Bytes plain = randomBytes(3 * 1024 + 100, 12);
    const uint32_t bsize = 1024, flags = 0x3C;
    Bytes e(0x100, 0);
    std::memcpy(e.data(), "NPD\0", 4);
    put32be(e, 4, 4), put32be(e, 8, 3), put32be(e, 12, 0);
    const std::string cid = "UP0000-TEST00000_00-TESTTESTTEST0001";
    std::memcpy(e.data() + 16, cid.data(), cid.size());
    const Bytes digest = randomBytes(16, 13);
    std::memcpy(e.data() + 0x40, digest.data(), 16);
    {
        uint8_t k[16];
        for (int i = 0; i < 16; ++i) k[i] = klic[i] ^ keys.get("NP_OMAC_KEY_2", 16)[i];
        const auto mac = hp::cmac(hp::Aes(k, 128), e.data(), 0x60);
        std::memcpy(e.data() + 0x60, mac.data(), 16);
    }
    put32be(e, 0x80, flags), put32be(e, 0x84, bsize), put32be(e, 0x88, 0), put32be(e, 0x8C, uint32_t(plain.size()));
    const uint32_t nblocks = uint32_t((plain.size() + bsize - 1) / bsize);
    for (uint32_t i = 0; i < nblocks; ++i) {
        Bytes blk(plain.begin() + long(i * bsize), plain.begin() + long(std::min<size_t>(plain.size(), (i + 1) * size_t(bsize))));
        blk.resize((blk.size() + 15) & ~size_t(15), 0);
        uint8_t in[16], key[16];
        std::memcpy(in, e.data() + 0x60, 12);
        in[12] = uint8_t(i >> 24), in[13] = uint8_t(i >> 16), in[14] = uint8_t(i >> 8), in[15] = uint8_t(i);
        hp::Aes(klic.data(), 128).encrypt(in, key);
        hp::cbcDecrypt(keys.get("EDAT_KEY_1", 16).data(), 128, keys.get("EDAT_IV", 16).data(), key, 16);
        cbcEncrypt(hp::Aes(key, 128), digest.data(), blk.data(), blk.size());
        const size_t at = 0x100 + size_t(i) * (0x20 + bsize);
        e.resize(std::max(e.size(), at + 0x20 + blk.size()), 0);
        std::copy(blk.begin(), blk.end(), e.begin() + long(at + 0x20));
    }
    hp::Block kb;
    std::memcpy(kb.data(), klic.data(), 16);
    const hp::Edat edat(std::make_shared<hp::MemorySource>(e), keys, kb);
    CHECK(edat.size() == plain.size());
    CHECK(edat.readAll() == plain);
    CHECK(edat.readRange(1000, 100) == Bytes(plain.begin() + 1000, plain.begin() + 1100));
    // the klicensee is found inside an "executable"
    Bytes elf = randomBytes(4096, 14);
    std::copy(klic.begin(), klic.end(), elf.begin() + 1236);
    const auto found = hp::findKlicInElf(keys, *hp::Npd::parse(e.data()), elf);
    CHECK(found && std::equal(found->begin(), found->end(), klic.begin()));
    hp::Block wrong = kb;
    wrong[0] ^= 1;
    bool threw = false;
    try {
        hp::Edat bad(std::make_shared<hp::MemorySource>(e), keys, wrong);
    } catch (...) {
        threw = true;
    }
    CHECK(threw);

    // ---- PKG (retail PS3): two items, one of them the EDAT above
    const std::vector<std::pair<std::string, Bytes>> items{{"PARAM.SFO", randomBytes(77, 15)}, {"USRDIR/DATA.edat", e}};
    Bytes data;
    const size_t table = items.size() * 32;
    data.resize(table, 0);
    std::vector<std::array<uint64_t, 4>> rec;
    for (const auto& [n, b] : items) {
        while (data.size() % 16) data.push_back(0);
        const uint64_t no = data.size();
        data.insert(data.end(), n.begin(), n.end());
        while (data.size() % 16) data.push_back(0);
        const uint64_t bo = data.size();
        data.insert(data.end(), b.begin(), b.end());
        rec.push_back({no, n.size(), bo, b.size()});
    }
    for (size_t i = 0; i < items.size(); ++i) {
        put32be(data, i * 32, uint32_t(rec[i][0])), put32be(data, i * 32 + 4, uint32_t(rec[i][1]));
        put32be(data, i * 32 + 8, 0), put32be(data, i * 32 + 12, uint32_t(rec[i][2]));
        put32be(data, i * 32 + 16, 0), put32be(data, i * 32 + 20, uint32_t(rec[i][3]));
        put32be(data, i * 32 + 24, 0x80000003);
    }
    const Bytes iv = randomBytes(16, 16);
    hp::ctrCrypt(hp::Aes(keys.get("PKG_AES_KEY", 16).data(), 128), iv.data(), 0, 0, data.data(), data.size());
    Bytes pkg(0xC0, 0);
    put32be(pkg, 0, 0x7F504B47), put16be(pkg, 4, 0x8000), put16be(pkg, 6, 1), put32be(pkg, 0x14, uint32_t(items.size()));
    put32be(pkg, 0x24, 0xC0), put32be(pkg, 0x2C, uint32_t(data.size()));
    std::memcpy(pkg.data() + 0x30, cid.data(), cid.size());
    std::copy(iv.begin(), iv.end(), pkg.begin() + 0x70);
    pkg.insert(pkg.end(), data.begin(), data.end());
    auto p = std::make_shared<hp::Pkg>(std::make_shared<hp::MemorySource>(pkg), keys);
    CHECK(p->contentId() == cid);
    CHECK(p->items().size() == 2 && p->items()[1].name == "USRDIR/DATA.edat");
    CHECK(p->open(p->items()[0])->readAll() == items[0].second);
    const auto inner = p->open(p->items()[1]);
    CHECK(inner->readRange(37, 300) == Bytes(e.begin() + 37, e.begin() + 337));
    CHECK(hp::Edat(inner, keys, kb).readAll() == plain);  // EDAT inside the package, decrypted on the fly

    // ---- PARAM.SFO
    Bytes sfo(20 + 16, 0);
    std::memcpy(sfo.data(), "\0PSF", 4);
    sfo[4] = 1, sfo[5] = 1;
    sfo[8] = 36, sfo[12] = 45, sfo[16] = 1;
    sfo[20 + 2] = 4, sfo[20 + 3] = 2, sfo[20 + 4] = 10, sfo[20 + 8] = 16;
    const std::string key = "TITLE_ID", val = "NPUA80882";
    sfo.insert(sfo.end(), key.begin(), key.end());
    sfo.push_back(0);
    sfo.insert(sfo.end(), val.begin(), val.end());
    sfo.resize(45 + 16, 0);
    CHECK(hp::parseSfo(sfo)["TITLE_ID"] == "NPUA80882");

    // ---- the European release is named in the message, from RPCS3's folder and from its game folder
    const fs::path hdd = fs::temp_directory_path() / ("hp-european-test-" + std::to_string(std::random_device{}()));
    const fs::path game = hdd / "game" / hp::kEuropeanTitleId;
    fs::create_directories(game / "USRDIR");
    std::memcpy(sfo.data() + 45, hp::kEuropeanTitleId, 9);
    for (const fs::path& f : {game / "USRDIR" / "EBOOT.BIN", game / hp::kDataEdat, game / "PARAM.SFO"})
        std::ofstream(f, std::ios::binary).write(reinterpret_cast<const char*>(sfo.data()), std::streamsize(sfo.size()));
    for (const fs::path& chosen : {hdd, game}) {
        std::string message;
        try {
            hp::openSource(chosen, keys);
        } catch (const std::exception& e) {
            message = e.what();
        }
        CHECK(message == hp::kEuropeanGame);
    }
    fs::remove_all(hdd);
}

void testFormats() {
    // GTF: deswizzle(swizzle(x)) == x; HTEX round trip
    const Bytes lin = randomBytes(16 * 8 * 4, 21);
    Bytes sw(lin.size()), back(lin.size());
    hp::swizzle(lin.data(), sw.data(), 16, 8, 4);
    hp::deswizzle(sw.data(), back.data(), 16, 8, 4);
    CHECK(back == lin && sw != lin);
    // Morton order: (x=1,y=0) is the 2nd pixel, (x=0,y=1) the 3rd
    Bytes idx(4 * 4);
    for (int i = 0; i < 16; ++i) idx[size_t(i)] = uint8_t(i);
    Bytes out(16);
    hp::deswizzle(idx.data(), out.data(), 4, 4, 1);
    CHECK(out[1] == 1 && out[4] == 2 && out[5] == 3 && out[2] == 4);
    const Bytes g = buildGtf(5);
    const auto gtf = hp::Gtf::parse(g.data(), g.size());
    CHECK(gtf && gtf->textures.size() == 2 && gtf->textures[0].base() == 0x85 && gtf->textures[1].dxt());
    const Bytes h = hp::gtfToHtex(g);
    CHECK(std::memcmp(h.data(), "HTEX", 4) == 0 && h.size() == g.size() + 16);
    CHECK(hp::htexToGtf(h) == g);
    const auto installedGtf = hp::unwrapHtex(h);
    CHECK(installedGtf.data() == h.data() + hp::HtexHeaderSize && installedGtf.size() == g.size());
    CHECK(hp::unwrapHtex(std::span(h).first(hp::HtexHeaderSize - 1)).empty());
    CHECK(hp::unwrapHtex(g).empty());
    CHECK(Bytes(h.begin() + 16 + 128 + 256, h.end()) == Bytes(g.begin() + 128 + 256, g.end()));  // DXT kept
    // the runtime decodes the HTEX form (linear, little-endian) to the same pixels as the original (swizzled, big-endian)
    for (const auto& tx : gtf->textures) {
        const auto a = hp::decodeTextureLevel(g.data() + tx.dataOffset, g.size() - tx.dataOffset, tx, tx.width, tx.height, false);
        const auto b = hp::decodeTextureLevel(h.data() + 16 + tx.dataOffset, h.size() - 16 - tx.dataOffset, tx, tx.width, tx.height, true);
        CHECK(a && b && a->rgba == b->rgba && hp::htexConverted(tx) == !tx.dxt());
    }
    const auto dds = hp::gtfToDds(g.data(), g.size(), gtf->textures[1]);
    CHECK(dds && dds->size() == 128 + 32 && std::memcmp(dds->data() + 84, "DXT1", 4) == 0);
    // SSTR
    Bytes s(0x30, 0);
    std::memcpy(s.data(), "SSTRPS3 ", 8);
    put32be(s, 0x10, 1), put32be(s, 0x14, 2), put32be(s, 0x18, 0x30), put32be(s, 0x1C, 0x40), put32be(s, 0x20, 0x48);
    put32be(s, 0x30, 0x100), put32be(s, 0x34, 1), put32be(s, 0x38, 0x200), put32be(s, 0x3C, 0);
    put32be(s, 0x40, 0), put32be(s, 0x44, 3);
    for (char c : std::string("No\0Yes\0", 7)) s.push_back(uint8_t(c));
    const auto st = hp::StringTable::parse(s);
    CHECK(st && st->entries.size() == 2 && st->entries[0].second == "Yes" && st->entries[1].second == "No");
    // cooked container
    const XNode dir{"Director", "", {{"Name", vstr("Test")}}, {}};
    const Bytes x = buildXmb({dir});
    const Bytes cooked = buildCooked(buildGtf(1), buildGtf(2), x);
    const hp::Cooked c = hp::Cooked::parse(cooked);
    CHECK(c.roots.size() == 1 && c.roots[0].children.size() == 3);
    CHECK(c.items().size() == 3);
    CHECK(c.resources.size() == 1 && c.resources[0].path == "Scripts\\Levels\\Test\\Director.xmb" && c.resources[0].data == x);
    CHECK(hp::codecFor(x, "DIRD") == hp::CodecXmb && hp::codecFor(buildGtf(1), "TGTF") == hp::CodecGtf && hp::codecFor(x, "TXRH") == hp::CodecXmb);
}

void testInstaller() {
    // two "levels" sharing one texture, a loose XMB and an audio file -> install -> every file rebuilds exactly
    const Bytes shared = buildGtf(1);
    const XNode dir{"Director", "", {{"Name", vstr("Level")}}, {}};
    const Bytes x = buildXmb({dir});
    const Bytes l1 = buildCooked(shared, buildGtf(2), x), l2 = buildCooked(shared, buildGtf(3), x);
    const Bytes psarc = buildPsarc({{"/Levels/Game/GameA/All_Combined.san.cooked", l1},
                                    {"/Levels/Game/GameB/All_Combined.san.cooked", l2},
                                    {"/Scripts/Tuning.xmb", x},
                                    {"/Audio/Music.xvag", randomBytes(70000, 9)}});
    const hp::Psarc ps(std::make_shared<hp::MemorySource>(psarc));
    const fs::path dir_ = fs::temp_directory_path() / ("hp-installer-test-" + std::to_string(std::random_device{}()));
    fs::create_directories(dir_);
    hp::Installer inst(ps, dir_, {});
    const auto r = inst.run();
    CHECK(r.files == 4 && r.cookedLevels == 2);
    CHECK(r.sharedBlobs >= 3);  // the shared GTF, the header chunks, the XMB
    CHECK(r.codecs.count("xmb") && r.codecs.count("gtf"));
    CHECK(fs::is_regular_file(dir_ / "data" / "levels" / "Game_GameA.hpk") && fs::is_regular_file(dir_ / "data" / "shared.hpk"));
    CHECK(!fs::exists(dir_ / "data" / "pool.tmp"));
    CHECK(hp::checkInstall(dir_, &ps, {}) == 0);
    hp::Installed in(dir_);
    const auto* f = in.find("Levels/Game/GameB/All_Combined.san.cooked");
    CHECK(f && in.rebuild(*f) == l2);
    // the stored XMB is little-endian
    bool sawXmbl = false;
    for (uint32_t b = 0; b < in.index.blobs.size(); ++b)
        if (in.index.blobs[b].codec == hp::CodecXmb) sawXmbl |= std::memcmp(in.stored(b).data(), "XMBL", 4) == 0;
    CHECK(sawXmbl);
    // a second install of the same archive is byte-identical (deterministic output)
    const fs::path dir2 = dir_.string() + "-2";
    fs::create_directories(dir2);
    hp::Installer(ps, dir2, {}).run();
    for (auto& e : fs::recursive_directory_iterator(dir_ / "data"))
        if (e.is_regular_file()) CHECK(hp::readFile(e.path()) == hp::readFile(dir2 / fs::relative(e.path(), dir_)));
    std::error_code ec;
    fs::remove_all(dir_, ec), fs::remove_all(dir2, ec);
}

// ---------------------------------------------------------------- Havok, animation, audio (hp-havok)
void putf32be(Bytes& b, size_t o, float f) {
    uint32_t v;
    std::memcpy(&v, &f, 4);
    put32be(b, o, v);
}
void appf32le(Bytes& b, float f) {
    uint32_t v;
    std::memcpy(&v, &f, 4);
    app32le(b, v);
}
// a minimal PS3 packfile: hkRootLevelContainer -> hkaSkeleton "Skel" (2 bones, a reference pose)
Bytes makePackfile() {
    Bytes data(0x130, 0);
    put32be(data, 0x04, 1), put32be(data, 0x08, 0x80000001);  // namedVariants: 1
    std::memcpy(&data[0x20], "Skel", 5), std::memcpy(&data[0x28], "hkaSkeleton", 12);
    put32be(data, 0x40 + 0x10, 2), put32be(data, 0x40 + 0x14, 0x80000002);  // parentIndices
    put32be(data, 0x40 + 0x1C, 2), put32be(data, 0x40 + 0x20, 0x80000002);  // bones
    put32be(data, 0x40 + 0x28, 2), put32be(data, 0x40 + 0x2C, 0x80000002);  // referencePose
    put16be(data, 0xA0, 0xFFFF), put16be(data, 0xA2, 0);
    data[0xB4] = 1;  // bone 0 lockTranslation
    std::memcpy(&data[0xC0], "Root", 5), std::memcpy(&data[0xC8], "Child", 6);
    const float pose[2][12] = {{0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 0}, {0, 2.5f, 0, 0, 0, 0.70710678f, 0, 0.70710678f, 1, 1, 1, 0}};
    for (int k = 0; k < 2; ++k)
        for (int i = 0; i < 12; ++i) putf32be(data, size_t(0xD0 + k * 48 + i * 4), pose[k][i]);
    auto pad16 = [](Bytes& b) {
        while (b.size() % 16) b.push_back(0xFF);
    };
    const uint32_t local = uint32_t(data.size());
    const uint32_t lf[][2] = {{0x00, 0x10}, {0x10, 0x20}, {0x14, 0x28}, {0x48, 0x20}, {0x4C, 0xA0}, {0x58, 0xB0}, {0x64, 0xD0}, {0xB0, 0xC0}, {0xB8, 0xC8}};
    for (auto& f : lf) app32be(data, f[0]), app32be(data, f[1]);
    pad16(data);
    const uint32_t global = uint32_t(data.size());
    app32be(data, 0x18), app32be(data, 2), app32be(data, 0x40);
    pad16(data);
    const uint32_t virt = uint32_t(data.size());
    app32be(data, 0x40), app32be(data, 0), app32be(data, 5);
    pad16(data);
    const uint32_t dend = uint32_t(data.size());
    Bytes cn;
    app32be(cn, 0x12345678), cn.push_back(9);
    for (char c : std::string("hkaSkeleton")) cn.push_back(uint8_t(c));
    cn.push_back(0);
    pad16(cn);
    Bytes f(0x40 + 3 * 0x30, 0);
    put32be(f, 0, 0x57E0E057), put32be(f, 4, 0x10C0C010), put32be(f, 0xC, 9);
    f[0x10] = 4, f[0x11] = 0, f[0x12] = 1, f[0x13] = 1;
    put32be(f, 0x14, 3), put32be(f, 0x18, 2), put32be(f, 0x1C, 0), put32be(f, 0x20, 0), put32be(f, 0x24, 0);
    std::memcpy(&f[0x28], "hk_2011.3.0-r1", 15), f[0x37] = 0xFF;
    put16be(f, 0x3C, 0xFFFF), put16be(f, 0x3E, 0xFFFF);
    const uint32_t cnStart = uint32_t(f.size()), dStart = cnStart + uint32_t(cn.size());
    auto sec = [&](int i, const char* tag, uint32_t start, uint32_t l, uint32_t g, uint32_t v, uint32_t e) {
        const size_t o = 0x40 + size_t(i) * 0x30;
        std::memset(&f[o], 0, 20);
        std::memcpy(&f[o], tag, std::strlen(tag));
        f[o + 19] = 0xFF;
        put32be(f, o + 20, start), put32be(f, o + 24, l), put32be(f, o + 28, g), put32be(f, o + 32, v), put32be(f, o + 36, e), put32be(f, o + 40, e),
            put32be(f, o + 44, e);
    };
    const uint32_t cl = uint32_t(cn.size());
    sec(0, "__classnames__", cnStart, cl, cl, cl, cl);
    sec(1, "__types__", dStart, 0, 0, 0, 0);
    sec(2, "__data__", dStart, local, global, virt, dend);
    f.insert(f.end(), cn.begin(), cn.end());
    f.insert(f.end(), data.begin(), data.end());
    return f;
}
void testHavok() {
    const Bytes pf = makePackfile();
    CHECK(hp::hk::isBigEndianPackfile(pf.data(), pf.size()));
    const hp::hk::Doc d = hp::hk::read(pf);
    CHECK(d.bigEndian && d.objects.size() == 2);
    const auto skels = d.named("hkaSkeleton", hp::hk::hackpackClassLayout());
    CHECK(skels.size() == 1);
    if (skels.size() == 1) {
        const hp::hk::Skeleton s = hp::hk::readSkeleton(*skels[0]);
        CHECK(s.name == "Skel" && s.bones.size() == 2 && s.bones[1] == "Child");
        CHECK(s.parents.size() == 2 && s.parents[0] == -1 && s.parents[1] == 0);
        CHECK(s.reference.size() == 2 && s.reference[1].t[1] == 2.5f && std::fabs(s.reference[1].r[1] - 0.70710678f) < 1e-6f);
        const auto pos = hp::hk::modelPositions(s, s.reference);
        CHECK(std::fabs(pos[1][1] - 2.5f) < 1e-6f);
    }
    // little-endian install form: exact round trip, same decode
    const auto le = hp::hk::packfileSwapped(pf);
    CHECK(le && *le != pf && !hp::hk::isBigEndianPackfile(le->data(), le->size()));
    if (le) {
        const auto back = hp::hk::packfileSwapped(*le);
        CHECK(back && *back == pf);
        const std::string a = hp::hk::dumpDoc(d), b = hp::hk::dumpDoc(hp::hk::read(*le));
        CHECK(a.substr(a.find('\n')) == b.substr(b.find('\n')));
        CHECK(hp::decode(hp::CodecHkx, hp::encode(hp::CodecHkx, pf)) == pf);
        CHECK(hp::codecFor(pf, "HKSD") == hp::CodecHkn);
        // the native form (codec 7): the skeleton's tables + the codec-6 tail; exact rebuild
        const Bytes nat = hp::encode(hp::CodecHkn, pf);
        CHECK(hp::hkn::isNative(nat.data(), nat.size()) && hp::decode(hp::CodecHkn, nat) == pf);
        const auto ns = hp::hkn::readSkeleton(nat.data(), nat.size());
        CHECK(ns && ns->name == "Skel" && ns->bones.size() == 2 && ns->bones[1] == "Child" && ns->parents[1] == 0);
        if (ns && skels.size() == 1) {
            const hp::hk::Skeleton s = hp::hk::readSkeleton(*skels[0]);
            CHECK(std::memcmp(ns->reference.data(), s.reference.data(), s.reference.size() * sizeof(hp::hk::Qs)) == 0);
        }
    }
    // a damaged packfile is not converted
    Bytes bad = pf;
    put32be(bad, 0x40 + 2 * 0x30 + 36, 0xFFFF0);
    CHECK(!hp::hk::packfileSwapped(bad));

    // Packfile decoding and inheritance use the supplied layout.
    const hp::hk::ClassDef classes[] = {{"hkaSkeleton", "FixtureBase", 0x50, 0, 1}, {"FixtureBase", "", 0, 0, 0}};
    const hp::hk::MemberDef members[] = {{"fixtureName", 8, hp::hk::T_CSTRING, hp::hk::T_VOID, "", 0, 0}};
    const hp::hk::ClassLayout layout(classes, members);
    const auto alternate = hp::hk::read(pf, layout);
    const auto objects = alternate.all("FixtureBase", layout);
    CHECK(objects.size() == 1 && objects[0]->s("fixtureName") == "Skel" && !objects[0]->get("bones"));
    CHECK(!hp::hk::packfileSwapped(pf, layout));  // the root layout is missing
}
// tagfile varints: sign in bit 0, 6 bits, then 7 bits per byte
void tagInt(Bytes& b, int64_t v) {
    uint64_t u = uint64_t(v < 0 ? -v : v);
    uint8_t first = uint8_t(((u & 0x3F) << 1) | (v < 0 ? 1 : 0));
    u >>= 6;
    if (u) first |= 0x80;
    b.push_back(first);
    while (u) {
        uint8_t c = uint8_t(u & 0x7F);
        u >>= 7;
        if (u) c |= 0x80;
        b.push_back(c);
    }
}
void tagStr(Bytes& b, const std::string& s) {
    tagInt(b, int64_t(s.size()));
    b.insert(b.end(), s.begin(), s.end());
}
void testTagfile() {
    Bytes b;
    app32le(b, 0xCAB00D1E), app32le(b, 0xD011FACE);
    tagInt(b, 1), tagInt(b, 3);  // file info, version 3
    tagInt(b, 2), tagStr(b, "Test"), tagInt(b, 0), tagInt(b, 0), tagInt(b, 5);  // metadata: 5 members
    tagStr(b, "n"), tagInt(b, 2);
    tagStr(b, "f"), tagInt(b, 3);
    tagStr(b, "s"), tagInt(b, 10);
    tagStr(b, "a"), tagInt(b, 0x12);
    tagStr(b, "v"), tagInt(b, 0x14);
    tagInt(b, 4), tagInt(b, 1), b.push_back(0x1F);  // object (remembered), class 1, all 5 present
    tagInt(b, -300);
    appf32le(b, 1.5f);
    tagStr(b, "hello");
    tagInt(b, 3), tagInt(b, 4), tagInt(b, 7), tagInt(b, -1), tagInt(b, 100000);  // int array: count, marker, values
    tagInt(b, 1), tagInt(b, 4);                                                    // vec4 array: count, floats per item
    for (float f : {1.f, 2.f, 3.f, 4.f}) appf32le(b, f);
    tagInt(b, 7);
    CHECK(hp::hk::isTagfile(b.data(), b.size()));
    try {
        const hp::hk::Doc d = hp::hk::readTagfile(b);
        CHECK(d.objects.size() == 1 && d.root == 0);
        if (!d.objects.empty()) {
            const auto& o = d.objects[0];
            CHECK(o.cls == "Test" && o.i("n") == -300 && o.r("f") == 1.5f && o.s("s") == "hello");
            const auto* a = o.get("a");
            CHECK(a && a->ints.size() == 3 && a->ints[0] == 7 && a->ints[1] == -1 && a->ints[2] == 100000);
            const auto* v = o.vec("v");
            CHECK(v && v->size() == 4 && (*v)[3] == 4.f);
        }
    } catch (const std::exception& e) {
        std::cerr << "tagfile: " << e.what() << "\n";
        CHECK(false);
    }
}
void testSpline() {
    // one track, one block of 2 frames: position x splined (16-bit, degree 1, 0 -> 2), rotation static THREECOMP48
    // identity, no scale; the data is little-endian (endian = 0)
    Bytes d = {0x09, 0x10, 0x01, 0x00};
    d.push_back(1), d.push_back(0), d.push_back(1);  // numItems 1, degree 1
    for (uint8_t k : {0, 0, 1, 1}) d.push_back(k);
    while (d.size() % 4) d.push_back(0);
    appf32le(d, 0.0f), appf32le(d, 2.0f);
    d.push_back(0), d.push_back(0), d.push_back(0xFF), d.push_back(0xFF);  // control points 0, 65535
    const uint16_t q[3] = {0xBFFF, 0xBFFF, 0x3FFF};                         // largest = w, others 0
    for (uint16_t v : q) d.push_back(uint8_t(v)), d.push_back(uint8_t(v >> 8));
    while (d.size() % 4) d.push_back(0);
    hp::hk::Object a;
    a.cls = "hkaSplineCompressedAnimation";
    auto num = [&](const char* n, int64_t v) {
        hp::hk::Value x;
        x.k = hp::hk::Value::Int, x.i = v;
        a.m.emplace_back(n, x);
    };
    auto real = [&](const char* n, float v) {
        hp::hk::Value x;
        x.k = hp::hk::Value::Real, x.f = {v};
        a.m.emplace_back(n, x);
    };
    num("numberOfTransformTracks", 1), num("numberOfFloatTracks", 0), num("numFrames", 2), num("numBlocks", 1), num("maxFramesPerBlock", 2);
    num("maskAndQuantizationSize", 4), num("endian", 0);
    real("duration", 1.0f), real("blockDuration", 1.0f), real("frameDuration", 1.0f);
    hp::hk::Value bo;
    bo.k = hp::hk::Value::Ints, bo.ints = {0};
    a.m.emplace_back("blockOffsets", bo);
    bo.ints = {int64_t(d.size())};
    a.m.emplace_back("floatBlockOffsets", bo);
    hp::hk::Value data;
    data.k = hp::hk::Value::Bytes_, data.bytes = d;
    a.m.emplace_back("data", data);
    std::map<std::string, size_t> stats;
    const auto sa = hp::hk::SplineAnimation::parse(a, &stats);
    CHECK(stats["gap transform->float 0"] == 1);
    const auto mid = sa.sample(0.5f), end = sa.sample(1.0f);
    CHECK(std::fabs(mid[0].t[0] - 1.0f) < 1e-4f && std::fabs(end[0].t[0] - 2.0f) < 1e-4f);
    CHECK(std::fabs(mid[0].r[3] - 1.0f) < 1e-4f && std::fabs(mid[0].r[0]) < 1e-4f && mid[0].s[0] == 1.0f);
    // the native table (codec 7) samples the same bits; its blob rebuilds the file it came from
    hp::hk::Doc doc;
    doc.objects.push_back(a);
    hp::hk::Object b;
    b.cls = "hkaAnimationBinding";
    hp::hk::Value ref;
    ref.k = hp::hk::Value::Ref, ref.i = 0;
    b.m.emplace_back("animation", ref);
    doc.objects.push_back(b);
    const Bytes original = bytes("not really a havok file, but the tail keeps it");
    const auto nat = hp::hkn::buildNativeDoc(doc, original);
    CHECK(nat.has_value());
    if (nat) {
        const auto view = hp::hkn::AnimView::open(*nat, 0, nat->size());
        CHECK(view.has_value());
        uint32_t tc = 9;
        CHECK(hp::hkn::tailForm(*nat, &tc) == original && tc == 0);
        for (float t : {0.0f, 0.25f, 0.5f, 0.8f, 1.0f})
            if (view) {
                std::vector<hp::hk::Qs> x;
                view->sample(t, x);
                const auto y = sa.sample(t);
                CHECK(x.size() == 1 && std::memcmp(&x[0], &y[0], sizeof(hp::hk::Qs)) == 0);
            }
    }
}
void testAudio() {
    // VAG: filter 0, shift 0: sample = nibble << 12; flag 1 ends the sample
    Bytes v(32, 0);
    v[2] = 0x21, v[16 + 1] = 1, v[16 + 2] = 0x0F;
    const auto pcm = hp::audio::decodeVag(v.data(), v.size());
    CHECK(pcm.size() == 56 && pcm[0] == 4096 && pcm[1] == 8192 && pcm[28] == -4096);
    CHECK(std::fabs(hp::audio::screamRate(int8_t(-74), 66) - 22031) < 2);
    // a SCREAM bank: one sound, one sample grain naming 32 bytes of VAG in block 1
    Bytes k;
    for (char c : std::string("klBS")) k.push_back(uint8_t(c));
    app32be(k, 8), app32be(k, 0), app32be(k, 0), app32be(k, 0);
    app32be(k, 1);                   // @0x14: u16 0, u16 1 sound
    app32be(k, 0x00010000);          // @0x18 grains
    app32be(k, 0x40), app32be(k, 0x4C);  // sound table, grain table
    while (k.size() < 0x34) app32be(k, 0);
    app32be(k, 0x54);  // grain data
    while (k.size() < 0x40) app32be(k, 0);
    app32be(k, 0x7F000000), app32be(k, 0x01000000), app32be(k, 0);  // sound: volume 127, 1 grain at 0
    app32be(k, 0x01000000), app32be(k, 0);                            // grain: type 1, data 0
    Bytes tone(0x30, 0);
    tone[1] = 0x7F, tone[2] = uint8_t(-74), tone[3] = 66;
    put32be(tone, 0x10, 0), put32be(tone, 0x14, 32);
    k.insert(k.end(), tone.begin(), tone.end());
    Bytes sbxd;
    app32be(sbxd, 3), app32be(sbxd, 2), app32be(sbxd, 0x20), app32be(sbxd, uint32_t(k.size()));
    app32be(sbxd, 0x20 + uint32_t(k.size())), app32be(sbxd, 32), app32be(sbxd, 0), app32be(sbxd, 0);
    sbxd.insert(sbxd.end(), k.begin(), k.end());
    sbxd.insert(sbxd.end(), v.begin(), v.end());
    Bytes bank = bytes("SBXF");
    app32le(bank, uint32_t(4 + 16 + 8 + sbxd.size()));
    for (char c : std::string("SBXH")) bank.push_back(uint8_t(c));
    app32le(bank, 12), app32le(bank, 0), app32le(bank, 0);
    for (char c : std::string("SBXD")) bank.push_back(uint8_t(c));
    app32le(bank, uint32_t(4 + sbxd.size()));
    bank.insert(bank.end(), sbxd.begin(), sbxd.end());
    try {
        const auto sb = hp::audio::ScreamBank::parse(bank);
        CHECK(sb.sounds.size() == 1 && sb.sounds[0].grains.size() == 1 && sb.sounds[0].volume == 127);
        if (!sb.sounds.empty() && !sb.sounds[0].grains.empty()) {
            const auto& g = sb.sounds[0].grains[0];
            CHECK(g.tone() && g.sampleSize() == 32 && std::fabs(g.rate() - 22031) < 2 && sb.block1.size() == 32);
        }
    } catch (const std::exception& e) {
        std::cerr << "bank: " << e.what() << "\n";
        CHECK(false);
    }
    // HEVAG: the table is found by its first rows; an XVAG with one channel decodes through it
    Bytes elf(64 + 128 * 16, 0xAA);
    std::fill(elf.begin() + 64, elf.end(), 0);
    put32be(elf, 64 + 16, 0x3F700000), put32be(elf, 64 + 32, 0x3FE60000), put32be(elf, 64 + 36, 0xBF500000);
    const auto t = hp::audio::hevagTableFromElf(elf);
    CHECK(t && t->size() == 128 && (*t)[1][0] == 0.9375f && (*t)[2][1] == -0.8125f);
    CHECK(t && hp::audio::hevagTableFromBytes(hp::audio::hevagTableBytes(*t)) == *t);
    Bytes x = bytes("XVAG");
    app32be(x, 0x60), app32be(x, 0x01000060);
    while (x.size() < 0x20) x.push_back(0);
    for (char c : std::string("fmat")) x.push_back(uint8_t(c));
    app32be(x, 0x1C), app32be(x, 1), app32be(x, 6), app32be(x, 56), app32be(x, 56), app32be(x, 1), app32be(x, 48000), app32be(x, 32);
    while (x.size() < 0x58) x.push_back(0);
    for (char c : std::string("0000")) x.push_back(uint8_t(c));
    app32be(x, 0);
    x.insert(x.end(), v.begin(), v.end());
    const auto xi = hp::audio::Xvag::parse(x);
    CHECK(xi && xi->codec == 6 && xi->channels == 1 && xi->rate == 48000 && xi->headerSize == 0x60);
    if (t) {
        const auto p = hp::audio::decodeXvag(x, &*t);
        CHECK(p.error.empty() && p.samples.size() == 56 && p.samples[0] == 4096 && p.samples[28] == -4096);
    }
    const Bytes w = hp::audio::wav(pcm, 1, 22050);
    CHECK(w.size() == 44 + 112 && std::memcmp(w.data(), "RIFF", 4) == 0);
}

// ---------------------------------------------------------------- meshes and scene records (synthetic)
void app16le(Bytes& b, uint16_t v) { b.push_back(uint8_t(v)), b.push_back(uint8_t(v >> 8)); }
void appF(Bytes& b, float f) {
    uint32_t u;
    std::memcpy(&u, &f, 4);
    app32le(b, u);
}
void appV3(Bytes& b, float x, float y, float z) { appF(b, x), appF(b, y), appF(b, z); }
void appName(Bytes& b, const std::string& n) {
    Bytes z(32, 0);
    std::memcpy(z.data(), n.data(), std::min<size_t>(31, n.size()));
    b.insert(b.end(), z.begin(), z.end());
}
uint16_t floatToHalf(float f) {  // exact for the small values used here
    uint32_t u;
    std::memcpy(&u, &f, 4);
    const uint32_t s = (u >> 16) & 0x8000, e = (u >> 23) & 0xFF, m = u & 0x7FFFFF;
    if (!(u & 0x7FFFFFFF)) return uint16_t(s);
    return uint16_t(s | ((e - 112) << 10) | (m >> 13));
}
uint32_t packX11(int x, int y, int z) { return (uint32_t(x) & 0x7FF) | (uint32_t(y) & 0x7FF) << 11 | (uint32_t(z) & 0x3FF) << 22; }
struct Attr {
    uint8_t usage, index, type, count;
    uint32_t offset;
};
// an MHDR (version 4)
Bytes buildMhdr(uint16_t verts, uint16_t indices, uint32_t material, float scale, uint8_t stride, const std::vector<Attr>& attrs) {
    Bytes b{4};
    app16le(b, verts), app16le(b, indices);
    b.push_back(0);
    app32le(b, material), app32le(b, 0), appF(b, scale);
    b.push_back(0);
    app32le(b, 0), app32le(b, 0);
    appV3(b, 0, 0, 0), appF(b, scale);
    for (int i = 0; i < 4; ++i) app32le(b, 0);
    for (const auto& a : attrs) b.insert(b.end(), {a.usage, a.index, a.type, a.count, 0, stride}), app32le(b, a.offset);
    return b;
}
// a minimal Edge compressed index encoder (the inverse of edgeDecompressIndexes)
Bytes edgeCompress(const std::vector<uint16_t>& idx) {
    std::vector<int> cmds, news;
    int last[3] = {0, 0, 0};
    for (size_t t = 0; t + 2 < idx.size(); t += 3) {
        const int a = idx[t], b = idx[t + 1], c = idx[t + 2];
        if (a == last[0] && b == last[2]) cmds.push_back(0), news.push_back(c);
        else if (a == last[2] && b == last[1]) cmds.push_back(1), news.push_back(c);
        else if (a == last[1] && b == last[0]) cmds.push_back(2), news.push_back(c);
        else cmds.push_back(3), news.insert(news.end(), {a, b, c});
        last[0] = a, last[1] = b, last[2] = c;
    }
    std::vector<int> oneBits, oos;
    int seq = 0;
    for (int n : news) {
        if (n == seq) oneBits.push_back(0), ++seq;
        else oneBits.push_back(1), oos.push_back(n);
    }
    std::vector<int> delta(oos.size());
    int base = 0;
    for (size_t i = 0; i < oos.size(); ++i) delta[i] = oos[i] - (i >= 8 ? oos[i - 8] : 0), base = std::max(base, -delta[i]);
    int width = 0;
    for (int d : delta)
        while ((d + base) >> width) ++width;
    auto bitsToBytes = [](const std::vector<int>& bits) {
        Bytes b((bits.size() + 7) / 8, 0);
        for (size_t i = 0; i < bits.size(); ++i)
            if (bits[i]) b[i / 8] |= uint8_t(0x80 >> (i % 8));
        return b;
    };
    std::vector<int> two, nbits;
    for (int c : cmds) two.push_back(c >> 1), two.push_back(c & 1);
    for (int d : delta)
        for (int k = width - 1; k >= 0; --k) nbits.push_back(((d + base) >> k) & 1);
    const Bytes one = bitsToBytes(oneBits), tw = bitsToBytes(two), nb = bitsToBytes(nbits);
    Bytes out;
    put16be(out, 0, uint16_t(oos.size())), put16be(out, 2, uint16_t(base)), put16be(out, 4, uint16_t(one.size()));
    out.push_back(uint8_t(width)), out.push_back(0);
    out.insert(out.end(), one.begin(), one.end());
    out.insert(out.end(), tw.begin(), tw.end());
    out.insert(out.end(), nb.begin(), nb.end());
    return out;
}
// an MEDG with one format-7 segment: 4 vertices, 2 triangles, normal/tangent/binormal, colour + uv, skin
Bytes buildMedg(const std::vector<uint16_t>& tris) {
    const uint16_t nv = 4;
    Bytes idx = edgeCompress(tris);
    const uint16_t idxSize = uint16_t(idx.size());
    while (idx.size() % 16) idx.push_back(0xAB);  // padding the residual has to keep
    Bytes s0, s1, skin, rsx;
    const int px[4][3] = {{0, 0, 0}, {1023, 0, 0}, {0, 1023, 0}, {1023, 1023, 511}};
    for (const auto& p : px) app32be(s0, packX11(p[0], p[1], p[2]));
    for (int i = 0; i < nv; ++i) app32be(s1, packX11(0, 0, 511)), app32be(s1, packX11(1023, 0, 0)), app32be(s1, packX11(0, 1023, 0));
    for (int i = 0; i < nv; ++i) skin.insert(skin.end(), {255, uint8_t(i & 1), 0, 0, 0, 0, 0, 0});
    for (int i = 0; i < nv; ++i) {
        rsx.insert(rsx.end(), {0, 0, 0, 255});
        put16be(rsx, rsx.size(), floatToHalf(float(i & 1))), put16be(rsx, rsx.size(), floatToHalf(float(i >> 1)));
    }
    Bytes m;
    app32le(m, 1);
    for (uint16_t v : {idxSize, uint16_t(0), uint16_t(s0.size()), uint16_t(0), uint16_t(0), uint16_t(s1.size()), uint16_t(0), uint16_t(0), uint16_t(96), uint16_t(0),
                       uint16_t(96), uint16_t(0), uint16_t(skin.size()), uint16_t(0)})
        app16le(m, v);
    app32le(m, uint32_t(rsx.size())), app32le(m, 0x400), app32le(m, 0x40);
    m.insert(m.end(), {0x84, 0x0c, 0x07, 0xff, 0x03, 0xff, 0x32, 0x00});
    put16be(m, m.size(), nv), put16be(m, m.size(), uint16_t(tris.size())), app32be(m, 0xFFFFFFFF);
    for (const Bytes* p : {&idx, &s0, &s1, &skin, &rsx}) m.insert(m.end(), p->begin(), p->end());
    return m;
}
const std::vector<Attr> kEdgeAttrs = {{0, 0, 0x18, 3, 0}, {9, 0, 4, 4, 6}, {5, 0, 0x18, 2, 10}, {3, 0, 7, 3, 14},
                                      {6, 0, 7, 3, 20}, {7, 0, 7, 3, 26}, {2, 0, 2, 4, 32}, {1, 0, 4, 4, 36}};
const std::vector<Attr> kPlainAttrs = {{0, 0, 0x18, 3, 0}, {9, 0, 4, 4, 6}, {5, 0, 0x18, 2, 10}, {3, 0, 0x1A, 1, 14}};
// a plain sub-mesh: a quad in the xz plane, 2 triangles
void buildPlain(Bytes& mvtx, Bytes& midx) {
    const float p[4][3] = {{-1, 0, -1}, {1, 0, -1}, {-1, 0, 1}, {1, 0, 1}};
    for (int i = 0; i < 4; ++i) {
        for (float c : p[i]) put16be(mvtx, mvtx.size(), floatToHalf(c));
        mvtx.insert(mvtx.end(), {255, 255, 255, 255});
        put16be(mvtx, mvtx.size(), floatToHalf(float(i & 1))), put16be(mvtx, mvtx.size(), floatToHalf(float(i >> 1)));
        app32be(mvtx, packX11(0, 1023, 0));
    }
    for (uint16_t i : {0, 2, 1, 1, 2, 3}) put16be(midx, midx.size(), i);
}
Bytes instanceRecord(const std::string& name, const std::string& def, const std::string& parent, std::array<float, 3> pos, std::array<float, 3> xb = {1, 0, 0},
                     std::array<float, 3> zb = {0, 0, 1}, uint32_t flags = 1) {
    Bytes b{0, 0};
    appV3(b, xb[0], xb[1], xb[2]), appV3(b, zb[0], zb[1], zb[2]), appV3(b, pos[0], pos[1], pos[2]), appV3(b, 1, 1, 1);
    app32le(b, flags), app32le(b, hp::xmbHash(name)), app32le(b, hp::xmbHash(name));
    appName(b, name);
    app32le(b, def.empty() ? 0 : hp::xmbHash(def)), app32le(b, parent.empty() ? 0 : hp::xmbHash(parent)), app32le(b, 0), app32le(b, 0), app32le(b, 0);
    b.insert(b.end(), {0, 0, 0, 0, 0, 0});
    return b;
}
// a level: one texture, one material, a MESH (plain + Edge sub-mesh), a GeomDef with a 4-bone skeleton, a parent and
// a child instance, a light, a camera
Bytes buildMeshLevel() {
    Bytes txrh{1};
    app32le(txrh, hp::xmbHash("Test_C.tga")), app16le(txrh, 8), app16le(txrh, 8), txrh.insert(txrh.end(), {1, 32, 0});
    appName(txrh, "Test_C.tga"), app32le(txrh, 0), app32le(txrh, 0);
    Bytes mtlh{4};
    app32le(mtlh, hp::xmbHash("Test_C.tga"));
    for (int i = 0; i < 4; ++i) app32le(mtlh, 0);
    app32le(mtlh, hp::xmbHash("Mat_Test")), appName(mtlh, "Mat_Test");
    mtlh.insert(mtlh.end(), {3, 2, 0x1f, 0x80, 0x80, 0x80, 0x80, 0, 0, 0, 0});
    appF(mtlh, 12), mtlh.insert(mtlh.end(), {0, 0, 0, 0, 0}), app32le(mtlh, hp::xmbHash("SlyProp")), appF(mtlh, 1.0f), appF(mtlh, 4.0f);
    Bytes rotation{1};
    for (float value : {1.25f, 2.0f, 3.0f, 0.5f, 0.75f, 4.0f, 0.25f, -0.125f}) appF(rotation, value);
    rotation.insert(rotation.end(), {1, 2, 0x80, 0xff, 0xff});
    Bytes scroll{1};
    for (float value : {-1.0f, 4.0f, 5.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f}) appF(scroll, value);
    scroll.insert(scroll.end(), {0, 0, 0});
    Bytes mvtx, midx;
    buildPlain(mvtx, midx);
    const std::vector<uint16_t> tris = {0, 1, 2, 2, 1, 3};
    Bytes mshh{1};
    appV3(mshh, 0, 0, 0), appF(mshh, 2), app32le(mshh, 0x1234), mshh.insert(mshh.end(), {0, 0, 0});
    const Bytes mesh = chunk("MESH", cat({chunk("MSHH", mshh),
                                          chunk("SMSH", cat({chunk("MHDR", buildMhdr(4, 6, hp::xmbHash("Mat_Test"), 1, 18, kPlainAttrs)), chunk("MVTX", mvtx), chunk("MIDX", midx)})),
                                          chunk("SMSH", cat({chunk("MHDR", buildMhdr(4, 6, hp::xmbHash("Mat_Test"), 2, 40, kEdgeAttrs)), chunk("MEDG", buildMedg(tris))}))}));
    Bytes geoh{6};
    appV3(geoh, -2, -2, -2), appV3(geoh, 2, 2, 2), app32le(geoh, hp::xmbHash("STATIC_Test")), app32le(geoh, 0), app32le(geoh, 0);
    appName(geoh, "STATIC_Test"), app32le(geoh, 0), appF(geoh, 0), appF(geoh, 0), geoh.insert(geoh.end(), {0, 3, 0}), appF(geoh, 0), appF(geoh, -1);
    Bytes glod{0};
    app32le(glod, 0x1234), appF(glod, 100);
    Bytes skhd{0};
    app32le(skhd, 4);
    Bytes bons;
    for (int b = 0; b < 4; ++b) {
        const std::string n = "Bone" + std::to_string(b);
        app32le(bons, hp::xmbHash(n)), app32le(bons, b ? hp::xmbHash("Bone" + std::to_string(b - 1)) : 0);
        appV3(bons, 1, 0, 0), appV3(bons, 0, 0, 1), appV3(bons, float(b), 0, 0), appName(bons, n);
    }
    Bytes lith{4, 2, 1};
    app32le(lith, 0), lith.insert(lith.end(), {0xFF, 0x80, 0x00, 0x00}), appF(lith, 2), appF(lith, 1), appF(lith, 5);
    app32le(lith, hp::xmbHash("LIGHT_Test")), app32le(lith, 0), appName(lith, "LIGHT_Test"), appF(lith, 10), lith.push_back(127), appF(lith, 0), appF(lith, 0);
    Bytes camh{0};
    appV3(camh, 1, 0, 0), appV3(camh, 0, 0, 1), appV3(camh, 10, 1, 6), appF(camh, 60), app32le(camh, hp::xmbHash("camera_001")), app32le(camh, 0);
    appName(camh, "camera_001"), camh.insert(camh.end(), {0, 0, 0});
    auto prof = [&](const char* n, const Bytes& items) { return chunk("PROF", cat({chunk("PRFN", bytes(std::string(n) + '\0')), items, chunk("PRFE", Bytes(0))})); };
    return chunk("FORM", cat({chunk("PLAT", Bytes{1, 3, 0, 0}), prof("Texture", chunk("TEXR", cat({chunk("TXRH", txrh), chunk("TGTF", buildGtf(7))}))),
                              prof("Material", chunk("MATL", cat({chunk("MTLH", mtlh), chunk("MTLC", rotation), chunk("MTLC", scroll)}))),
                              prof("Mesh", mesh),
                              prof("GeomDef", chunk("GEOB", cat({chunk("GEOH", geoh), chunk("GLOD", glod), chunk("SKEL", cat({chunk("SKHD", skhd), chunk("BONS", bons)}))}))),
                              prof("LightDef", chunk("LITB", chunk("LITH", lith))), prof("CameraDef", chunk("CAMC", chunk("CAMH", camh))),
                              prof("GeomInst", cat({chunk("GINS", chunk("GINH", instanceRecord("INST_Parent", "STATIC_Test", "", {10, 0, 0}, {0, 0, -1}, {1, 0, 0}))),
                                                     chunk("GINS", chunk("GINH", instanceRecord("INST_Child", "STATIC_Test", "INST_Parent", {1, 0, 0})))})),
                              prof("LightInst", chunk("LINS", chunk("LINH", instanceRecord("LINST_Test", "LIGHT_Test", "", {0, 3, 0}))))}));
}

void testOutlines() {
    const Bytes header{1, 5, 0, 0, 0, 0, 0x40, 1};  // scale 2.0
    const Bytes batchHeader{1, 3, 0, 1, 0, 1};
    const Bytes legacyBatchHeader(batchHeader.begin(), batchHeader.end() - 1);
    Bytes vertices(18, 0);
    put16be(vertices, 0, 32767);
    put16be(vertices, 8, uint16_t(-32767));
    const Bytes edgesBe{0, 0, 0, 1, 0, 2, 0, 2};
    const Bytes edgesLe{0, 0, 1, 0, 2, 0, 2, 0};
    const Bytes invalidEdges{0, 0, 1, 1, 0, 2, 0, 2};
    const Bytes bones{3, 200, 0, 0, 7, 0, 0, 0, 2, 13, 0, 0};
    const Bytes weights{255, 0, 0, 0, 255, 0, 0, 0, 128, 127, 0, 0};
    const auto batch = [&](const Bytes& counts, const Bytes& edgeData, const Bytes& skin) {
        return chunk("OUTB", cat({chunk("OUTA", counts), chunk("OUTV", vertices), chunk("OUTE", edgeData), skin}));
    };
    auto cooked = hp::Cooked::parse(chunk("FORM", chunk("OUTL", cat({
        chunk("OTLH", header),
        batch(batchHeader, edgesBe, cat({chunk("OUTO", bones), chunk("OUTW", weights)})),
        batch(legacyBatchHeader, edgesLe, chunk("OUTO", bones)),
        batch(batchHeader, invalidEdges, {}),
        batch(batchHeader, Bytes(7, 0), {}),
        batch(batchHeader, edgesBe, cat({chunk("OUTO", bones), chunk("OUTW", Bytes(11, 0))})),
    }))));
    auto& chunkOutline = cooked.roots.at(0).children.at(0);
    const auto outline = hp::readOutline(cooked, chunkOutline);
    CHECK(outline.header.version == 1 && outline.header.numBatches == 5);
    CHECK(outline.header.vertScale == 2.0f && outline.header.isSkinned == 1);
    CHECK(outline.batches.size() == 3);
    if (outline.batches.size() == 3) {
        const auto& skinned = outline.batches[0];
        const auto& unskinned = outline.batches[1];
        const std::vector<std::array<float, 3>> expectedVertices{{2, 0, 0}, {0, -2, 0}, {0, 0, 0}};
        CHECK(skinned.vertices == expectedVertices && unskinned.vertices == expectedVertices);
        const std::vector<std::array<uint16_t, 4>> expectedEdges{{0, 1, 2, 2}};
        CHECK(skinned.edges == expectedEdges && unskinned.edges == expectedEdges);
        CHECK(skinned.bones.size() == 3 && skinned.weights.size() == 3 && skinned.maxBone == 13);
        CHECK(unskinned.bones.empty() && unskinned.weights.empty() && unskinned.maxBone == -1);
        CHECK(outline.batches[2].bones.empty() && outline.batches[2].weights.empty());
    }

    const auto headerRecord = hp::readHeaderRecord(cooked.raw, chunkOutline.children.at(0));
    CHECK(headerRecord.used == 8 && headerRecord.u("numBatches") == 5 && headerRecord.f("vertScale") == 2.0f);
    const auto legacyRecord = hp::readHeaderRecord(cooked.raw, chunkOutline.children.at(2).children.at(0));
    CHECK(legacyRecord.used > legacyRecord.size && legacyRecord.u("numVerts") == 3 && legacyRecord.u("numEdges") == 1);

    auto& edgeChunk = chunkOutline.children.at(1).children.at(2);
    edgeChunk.external = true;
    cooked.fetch = [](const hp::CookedChunk&) { return Bytes(7, 0); };
    CHECK(hp::readOutline(cooked, chunkOutline).batches.size() == 2);
    cooked.fetch = [&](const hp::CookedChunk&) { return edgesBe; };
    CHECK(hp::readOutline(cooked, chunkOutline).batches.size() == 3);
}

void testMeshes() {
    // x11y11z10n: Edge's expansion maps the extremes onto +-1
    auto v = hp::unpackX11Y11Z10N(packX11(1023, -1024, 511));
    CHECK(std::fabs(v[0] - 1) < 1e-3f && std::fabs(v[1] + 1) < 1e-3f && std::fabs(v[2] - 1) < 2e-3f);
    v = hp::unpackX11Y11Z10N(0);
    CHECK(std::fabs(v[0]) < 1e-3f && std::fabs(v[2]) < 2e-3f);
    // Edge compressed indexes: strips, restarts, out-of-sequence values (8 delta lanes)
    std::vector<uint16_t> tris = {0, 1, 2, 2, 1, 3, 2, 3, 4, 9, 7, 5, 5, 7, 6, 12, 11, 10, 3, 4, 8, 13, 14, 0, 0, 14, 1, 20, 2, 19, 19, 2, 18};
    std::vector<uint16_t> list = tris;
    const Bytes ci = edgeCompress(list);
    const auto dec = hp::edgeDecompressIndexes(ci.data(), ci.size(), uint32_t(list.size()), 21);
    CHECK(dec && *dec == list);
    CHECK(!hp::edgeDecompressIndexes(ci.data(), ci.size(), uint32_t(list.size()), 15));  // an index past the vertex count fails
    // MHDR
    const Bytes mh = buildMhdr(4, 6, 0xABCD, 2.5f, 40, kEdgeAttrs);
    const auto h = hp::MeshHeader::parse(mh.data(), mh.size());
    CHECK(h && h->version == 4 && h->numVerts == 4 && h->numIndices == 6 && h->materialHash == 0xABCD && h->vtxScale == 2.5f);
    CHECK(h && h->attrs.size() == 8 && h->stride() == 40 && h->find(hp::UsageTexcoord)->offset == 10 && h->find(hp::UsageBlendWeight)->offset == 36);
    // MEDG: parse, decode, HEDG round trip
    const std::vector<uint16_t> two = {0, 1, 2, 2, 1, 3};
    const Bytes medg = buildMedg(two);
    const auto eg = hp::EdgeGeometry::parse(medg.data(), medg.size());
    CHECK(eg && eg->segments.size() == 1 && eg->segments[0].numVertexes == 4 && eg->segments[0].inputVertexFormatId == 7);
    CHECK(eg && eg->segments[0].sourceMatrix(0) == 2 && eg->segments[0].sourceMatrix(1) == 3 && eg->segments[0].sourceMatrix(2) == -1);
    hp::MeshGeometry g;
    CHECK(eg && h && hp::decodeEdgeSegment(medg.data(), eg->segments[0], *h, g));
    CHECK(g.indices == std::vector<uint32_t>({0, 1, 2, 2, 1, 3}) && g.pos.size() == 4);
    CHECK(g.pos.size() == 4 && std::fabs(g.pos[1][0] - 2.5f) < 0.01f && std::fabs(g.pos[3][2] - 2.5f) < 0.01f);  // x11y11z10n x vtxScale
    CHECK(g.nrm.size() == 4 && g.tan.size() == 4 && std::fabs(g.nrm[0][2] - 1) < 2e-3f && std::fabs(g.tan[0][0] - 1) < 1e-3f);
    CHECK(g.uv[0].size() == 4 && g.uv[0][3][0] == 1.0f && g.uv[0][3][1] == 1.0f && g.col.size() == 4 && g.col[0][3] == 255);
    CHECK(g.joints.size() == 4 && g.joints[0][0] == 2 && g.joints[1][0] == 3 && g.weights[1][0] == 1.0f);
    if (eg && h) {
        const auto& packed = eg->segments[0];
        const std::vector<std::array<float, 3>> expected{{-3.5f, 0.25f, 1}, {4, 0, -1}, {0, -2, 0}, {6, 5, 4}};
        Bytes stream;
        for (const auto& position : expected)
            for (float component : position) putf32be(stream, stream.size(), component);

        Bytes floatMedg = medg;
        floatMedg.erase(floatMedg.begin() + packed.stream0At, floatMedg.begin() + packed.stream1At);
        floatMedg.insert(floatMedg.begin() + packed.stream0At, stream.begin(), stream.end());
        floatMedg[packed.headerAt + 42] = 0; // Input format 0, split across two DMA blocks.
        floatMedg[packed.headerAt + 4] = 16;
        floatMedg[packed.headerAt + 6] = 32;
        const auto edge = hp::EdgeGeometry::parse(floatMedg.data(), floatMedg.size());
        hp::MeshGeometry decoded;
        CHECK(edge && hp::decodeEdgeSegment(floatMedg.data(), edge->segments.front(), *h, decoded));
        CHECK(decoded.pos == expected && decoded.indices == g.indices && decoded.nrm == g.nrm);
        CHECK(decoded.uv[0] == g.uv[0] && decoded.joints == g.joints);

        if (edge) {
            const size_t lastComponent = packed.stream0At + stream.size() - 4;
            put32be(floatMedg, lastComponent, 0x7f800000); // +infinity
            CHECK(!hp::decodeEdgeSegment(floatMedg.data(), edge->segments.front(), *h, decoded));
            CHECK(decoded.pos == expected && decoded.indices == g.indices && decoded.nrm == g.nrm);
            putf32be(floatMedg, lastComponent, expected.back().back());
        }
        floatMedg[packed.headerAt + 6] = 31; // Alignment padding cannot complete a vertex.
        const auto shortEdge = hp::EdgeGeometry::parse(floatMedg.data(), floatMedg.size());
        CHECK(shortEdge && !hp::decodeEdgeSegment(floatMedg.data(), shortEdge->segments.front(), *h, decoded));
    }
    const auto hedg = hp::medgToHedg(medg, *h);
    CHECK(hedg.has_value());
    if (hedg) {
        const auto hp_ = hp::Hedg::parse(*hedg);
        CHECK(hp_.segments == 1 && hp_.totalVertexes == 4 && hp_.totalIndexes == 6 && hp_.flags == (1 | 2 | 4 | 8 | 32) && hp_.stride == 32 && hp_.scale == 2.5f);
        CHECK(hp::le16(&(*hedg)[hp_.indexAt + 2 * 4]) == 1 && hp::le16(&(*hedg)[hp_.indexAt + 2 * 5]) == 3);    // indices little-endian
        CHECK(hp::le32(&(*hedg)[hp_.vertexAt + 32]) == packX11(1023, 0, 0));                                       // vertex 1's position word
        CHECK(hp::le16(&(*hedg)[hp_.paletteAt]) == 2 && hp::le16(&(*hedg)[hp_.paletteAt + 2]) == 3);              // local matrix -> bone
        CHECK(hp::hedgToMedg(*hedg) == medg);
    }
    // The same container tree can describe inline raw MEDG or an installed HEDG payload.
    const Bytes firstOutline = chunk("OUTL", chunk("OTLH", Bytes{1}));
    const Bytes secondOutline = chunk("OUTL", chunk("OTLH", Bytes{2}));
    auto cooked = hp::Cooked::parse(chunk("FORM", chunk("MESH", cat({
        chunk("SMSH", cat({chunk("MHDR", mh), chunk("MEDG", medg)})),
        firstOutline,
        secondOutline,
    }))));
    auto& meshChunk = cooked.roots.at(0).children.at(0);
    auto rawItem = hp::MeshItem::parse(cooked.raw, meshChunk);
    CHECK(rawItem && rawItem->subMeshes.size() == 1);
    if (rawItem && rawItem->subMeshes.size() == 1) {
        CHECK(rawItem->outlines == std::vector<const hp::CookedChunk*>({&meshChunk.children[1], &meshChunk.children[2]}));
        const auto& subMesh = rawItem->subMeshes.front();
        CHECK(subMesh.medg == &meshChunk.children[0].children[1] && subMesh.edge);
        const auto rawGeometry = hp::decodeRawMesh(cooked.raw, subMesh);
        CHECK(rawGeometry && rawGeometry->indices == g.indices && rawGeometry->pos == g.pos);
    }
    if (hedg) {
        auto inlineInstall = hp::Cooked::parse(chunk("FORM", chunk("MESH",
            chunk("SMSH", cat({chunk("MHDR", mh), chunk("MEDG", *hedg)})))));
        auto& inlineMesh = inlineInstall.roots.at(0).children.at(0);
        auto& inlineEdge = inlineMesh.children[0].children[1];
        inlineEdge.codec = hp::CodecEdge;
        const auto installedItem = hp::MeshItem::parse(inlineInstall.raw, inlineMesh);
        CHECK(installedItem && installedItem->subMeshes.size() == 1 && !installedItem->subMeshes.front().edge);
        Bytes inlineStorage;
        CHECK(hp::readHedg(inlineInstall.payloadView(inlineEdge, inlineStorage), h->vtxScale) && inlineStorage.empty());

        auto& edge = meshChunk.children[0].children[1];
        edge.codec = hp::CodecEdge;
        edge.external = true;
        edge.size = uint32_t(4 + hedg->size());
        unsigned fetches = 0;
        cooked.fetch = [&](const hp::CookedChunk& leaf) {
            CHECK(&leaf == &edge);
            ++fetches;
            return *hedg;
        };
        const auto item = hp::MeshItem::parse(cooked.raw, meshChunk);
        CHECK(item && item->subMeshes.size() == 1 && fetches == 0);
        if (item && item->subMeshes.size() == 1) {
            const auto& subMesh = item->subMeshes.front();
            CHECK(subMesh.medg == &edge && !subMesh.edge && !hp::decodeRawMesh(cooked.raw, subMesh));
            Bytes storage;
            const auto installed = hp::readHedg(cooked.payloadView(edge, storage), subMesh.header.vtxScale);
            CHECK(installed && installed->idx == g.indices && fetches == 1);
            cooked.fetch = [](const hp::CookedChunk&) { return Bytes{0}; };
            CHECK(!hp::readHedg(cooked.payloadView(edge, storage), subMesh.header.vtxScale));
            cooked.fetch = [&](const hp::CookedChunk&) {
                Bytes padded = *hedg;
                padded.push_back(0);
                return padded;
            };
            CHECK(cooked.payloadView(edge, storage).size() == hedg->size());
        }
    }
    auto& headerLeaf = meshChunk.children[0].children[0];
    headerLeaf.offset = UINT32_MAX;
    CHECK(!hp::MeshItem::parse(cooked.raw, meshChunk));
    CHECK(hp::readMeshPalette(Bytes{5, 0, 1, 1, 255, 0, 7}) == std::vector<uint16_t>({5, 255}));

    // A second segment exercises index rebasing and separate palette and vertex ranges.
    Bytes twoSegments = medg;
    twoSegments[0] = 2;
    twoSegments.insert(twoSegments.end(), medg.begin() + 4, medg.end());
    twoSegments[medg.size() + 16] = 192;  // second segment uses source matrices 4 and 5
    const auto installedEdge = hp::medgToHedg(twoSegments, *h);
    CHECK(installedEdge);
    if (installedEdge) {
        const auto layout = hp::Hedg::parse(*installedEdge);
        const auto mesh = hp::readHedg(*installedEdge, h->vtxScale);
        CHECK(hp::hedgToMedg(*installedEdge) == twoSegments);
        CHECK(mesh && mesh->idx == std::vector<uint32_t>({0, 1, 2, 2, 1, 3, 4, 5, 6, 6, 5, 7}));
        CHECK(mesh && mesh->normal && mesh->tangent && mesh->colour && mesh->uv0 && !mesh->uv1 && mesh->skinned && mesh->v.size() == 8);
        if (mesh && mesh->v.size() == 8 && g.pos.size() == 4 && g.nrm.size() == 4 && g.tan.size() == 4) {
            CHECK(mesh->v[5].pos[0] == g.pos[1][0] && mesh->v[5].nrm[2] == g.nrm[1][2] && mesh->v[5].tan[0] == g.tan[1][0]);
            CHECK(mesh->v[7].col[3] == 255 && mesh->v[7].uv0[0] == 1.0f && mesh->v[7].uv0[1] == 1.0f);
            CHECK(mesh->v[1].bidx[0] == 3.0f && mesh->v[5].bidx[0] == 5.0f && mesh->v[5].bwgt[0] == 1.0f);
        }
        CHECK(!hp::readHedg(std::span(*installedEdge).first(installedEdge->size() - 1), h->vtxScale));

        Bytes badIndex = *installedEdge;
        badIndex[layout.indexAt + 12] = 4;  // past the second segment's vertex range
        CHECK(!hp::readHedg(badIndex, h->vtxScale));
        Bytes badVertexRange = *installedEdge;
        badVertexRange[40 + 32] = 5;  // second segment now runs past the total vertex count
        CHECK(!hp::readHedg(badVertexRange, h->vtxScale));
        Bytes badPaletteRange = *installedEdge;
        std::fill_n(badPaletteRange.begin() + 40 + 16, 4, 255);  // firstPalette + paletteCount overflows a u32
        CHECK(!hp::readHedg(badPaletteRange, h->vtxScale));
        Bytes badFlags = *installedEdge;
        badFlags[16] &= ~1u;  // tangent and binormal require a normal
        badFlags[12] -= 4;
        badFlags.erase(badFlags.begin() + layout.vertexAt + 8 * 28, badFlags.begin() + layout.residualAt);
        CHECK(!hp::readHedg(badFlags, h->vtxScale));
    }
    CHECK(!hp::EdgeGeometry::parse(twoSegments.data(), twoSegments.size() - 1));

    // MVTX / MIDX codecs
    Bytes mvtx, midx;
    buildPlain(mvtx, midx);
    auto attrs = kPlainAttrs;
    attrs[1].type = hp::TypeShortN;
    attrs[1].count = 2;  // HVTX swaps the two words, but callers still read colour as four raw bytes.
    mvtx[6] = 10, mvtx[7] = 20, mvtx[8] = 30, mvtx[9] = 40;
    const Bytes plainHeader = buildMhdr(4, 6, 1, 1, 18, attrs);
    const auto ph = hp::MeshHeader::parse(plainHeader.data(), plainHeader.size());
    const auto hv = ph ? hp::mvtxToHvtx(mvtx, *ph) : std::nullopt;
    CHECK(hv && std::memcmp(hv->data(), "HVTX", 4) == 0 && hp::hvtxToMvtx(*hv) == mvtx);
    if (hv) CHECK(hp::le16(&(*hv)[16 + 4 * 8]) == hp::be16(&mvtx[0]) && (*hv)[16 + 4 * 8 + 6] == mvtx[7]);
    const Bytes hi = hp::midxToHidx(midx);
    CHECK(hp::le16(&hi[16 + 2]) == 2 && hp::hidxToMidx(hi) == midx);
    hp::MeshGeometry pg;
    CHECK(ph && hp::decodePlainMesh(mvtx.data(), mvtx.size(), midx.data(), midx.size(), *ph, pg) && pg.indices.size() == 6 && pg.pos[3][2] == 1.0f &&
          std::fabs(pg.nrm[0][1] - 1) < 1e-3f);
    if (ph && hv) {
        using Format = hp::MeshBufferFormat;
        Bytes skin(32);
        skin[0] = 1;
        skin[4] = 255;
        const std::array<uint16_t, 2> palette{8, 13};
        const auto raw = hp::readPlainMesh(*ph, mvtx, Format::Raw, midx, Format::Raw, skin, palette);
        const auto installed = hp::readPlainMesh(*ph, *hv, Format::Installed, hi, Format::Installed, skin, palette);
        const auto mixed = hp::readPlainMesh(*ph, mvtx, Format::Raw, hi, Format::Installed, skin, palette);
        CHECK(raw && installed && mixed && raw->idx == installed->idx && raw->idx == mixed->idx);
        const bool verticesPresent = raw && installed && mixed && raw->v.size() == 4 && installed->v.size() == 4 && mixed->v.size() == 4;
        CHECK(verticesPresent);
        if (verticesPresent) {
            CHECK(installed->normal && installed->colour && installed->uv0 && installed->skinned);
            CHECK(std::memcmp(raw->v.data(), installed->v.data(), raw->v.size() * sizeof(hp::MeshVertex)) == 0);
            CHECK(std::memcmp(raw->v.data(), mixed->v.data(), raw->v.size() * sizeof(hp::MeshVertex)) == 0);
            CHECK(installed->v[0].col[0] == 10 && installed->v[0].col[3] == 40);
            CHECK(installed->v[0].bidx[0] == 13 && installed->v[0].bwgt[0] == 1.0f);
        }
        const auto truncatedVtx = std::span(*hv).first(hv->size() - 1);
        const auto truncatedIdx = std::span(hi).first(hi.size() - 1);
        CHECK(!hp::readPlainMesh(*ph, truncatedVtx, Format::Installed, hi, Format::Installed));
        CHECK(!hp::readPlainMesh(*ph, *hv, Format::Installed, truncatedIdx, Format::Installed));
        auto invalidHeader = *ph;
        invalidHeader.attrs[1].offset = UINT32_MAX;
        CHECK(!hp::readPlainMesh(invalidHeader, mvtx, Format::Raw, midx, Format::Raw));
    }
    // overlapping attributes are not converted (kept original by the installer)
    std::vector<Attr> overlap = kPlainAttrs;
    overlap[1].offset = 4;
    const auto oh = hp::MeshHeader::parse(buildMhdr(4, 6, 1, 1, 18, overlap).data(), buildMhdr(4, 6, 1, 1, 18, overlap).size());
    CHECK(oh && !hp::mvtxToHvtx(mvtx, *oh));
}

void testMaterialHeaders() {
    Bytes texture{1};
    app32le(texture, 0x12345678);
    app16le(texture, 64);
    app16le(texture, 32);
    texture.insert(texture.end(), {1, 24, 2});
    const std::string name(32, 'T');
    texture.insert(texture.end(), name.begin(), name.end());
    app32le(texture, 1024);
    app32le(texture, 2048);

    const Bytes texr = chunk("TEXR", cat({chunk("TXRH", texture), chunk("TGTF", Bytes(8, 0))}));
    const auto chunkTree = hp::Cooked::chunks(texr, 0, uint32_t(texr.size()), 0);
    const auto& txrh = chunkTree->front().children.front();
    const auto payload = txrh.inlinePayload(texr);
    hp::LeIn textureReader(payload.data(), payload.size());
    const auto header = hp::TextureHeader::read(textureReader);
    CHECK(!textureReader.bad && textureReader.left() == 0);
    CHECK(header.version == 1 && header.nameHash == 0x12345678 && header.width == 64 && header.height == 32);
    CHECK(header.depth == 1 && header.bpp == 24 && header.type == 2);
    CHECK(header.name == name && header.packBufOfst == 1024 && header.packBufSize == 2048);
    const auto dump = hp::readHeaderRecord(texr, txrh);
    CHECK(dump.used == dump.size && dump.str("name") == name && dump.u("packBufSize") == 2048);

    // A truncated record can still contain a name. Reads must stop at the next chunk.
    const Bytes shortTexr = chunk("TEXR", cat({chunk("TXRH", Bytes(texture.begin(), texture.end() - 4)), chunk("TGTF", Bytes(8, 0xff))}));
    const auto shortTree = hp::Cooked::chunks(shortTexr, 0, uint32_t(shortTexr.size()), 0);
    const auto shortDump = hp::readHeaderRecord(shortTexr, shortTree->front().children.front());
    CHECK(shortDump.used > shortDump.size && shortDump.str("name") == name && shortDump.u("packBufSize") == 0);

    for (uint8_t version : {2, 3, 4}) {
        Bytes material{version};
        const auto appendCommon = [&] {
            app32le(material, 0xa1);
            appName(material, "Fixture");
            material.insert(material.end(), {3, 2, 0x38, 11, 12, 13, 14, 21, 22, 23, 24});
            appF(material, 12.5f);
        };
        if (version == 2) {
            appendCommon();
            app32le(material, 0xb1);
            material.insert(material.end(), {1, 2});
            app32le(material, 0xb2);
            material.insert(material.end(), {6, 7});
            for (uint32_t hash : {0xb3, 0xb4, 0xb5}) app32le(material, hash);
        } else {
            for (uint32_t hash : {0xb1, 0xb2, 0xb3, 0xb4, 0xb5}) app32le(material, hash);
            appendCommon();
            material.insert(material.end(), {1, 2});
            if (version == 4) material.push_back(0x30);
            material.insert(material.end(), {6, 7});
            app32le(material, 0xc1);
        }
        CHECK(!hp::MaterialHeader::parse(std::span(material).first(material.size() - 1)));
        app32le(material, 0x01020304);
        material.insert(material.end(), {0x01, 0x02, 0x03});
        const auto parsed = hp::MaterialHeader::parse(material);
        CHECK(parsed);
        if (!parsed) continue;
        CHECK(parsed->version == version && parsed->nameHash == 0xa1 && parsed->name == "Fixture");
        CHECK(parsed->diffuseHash == 0xb1 && parsed->envMapHash == 0xb2 && parsed->normalMapHash == 0xb3);
        CHECK(parsed->specularMapHash == 0xb4 && parsed->decalMapHash == 0xb5);
        CHECK(parsed->blendMode == 3 && parsed->cullMode == 2 && parsed->flags == 0x38);
        CHECK((parsed->diffuseColor == std::array<uint8_t, 4>{11, 12, 13, 14}));
        CHECK((parsed->specColor == std::array<uint8_t, 4>{21, 22, 23, 24}));
        CHECK(parsed->specPower == 12.5f && parsed->clampModeU == 1 && parsed->clampModeV == 2);
        CHECK(parsed->envMapType == 6 && parsed->envMapBlendMode == 7);
        CHECK(parsed->sortLayer == (version == 4 ? 0x30 : 0));
        CHECK(parsed->shaderTypeHash == (version == 2 ? 0 : 0xc1));
        CHECK(parsed->extra == std::vector<uint32_t>{0x01020304});
        material[0] = 5;
        CHECK(!hp::MaterialHeader::parse(material));
    }
}

void testScene() {
    const Bytes lvl = buildMeshLevel();
    const hp::Cooked c = hp::Cooked::parse(lvl);
    const hp::Level L = hp::Level::load(c);
    CHECK(L.textures.size() == 1 && L.materials.size() == 1 && L.meshes.size() == 1 && L.geoms.size() == 1 && L.lights.size() == 1 && L.cameras.size() == 1);
    CHECK(L.instances.size() == 3 && L.problems.empty());
    const hp::Material& m = L.materials.begin()->second;
    CHECK(m.name == "Mat_Test" && std::string(m.familyName()) == "SlyProp" && m.additive() && m.doubleSided() && m.extra.size() == 2 && m.specPower == 12);
    CHECK(m.anims.size() == 2 && m.anim && m.anim->u("channel") == 2);
    if (m.anims.size() == 2) {
        const auto& rotation = m.anims[0];
        const auto& scroll = m.anims[1];
        CHECK(rotation.used == 36 && rotation.size == 38);
        CHECK(rotation.u("ver") == 1 && rotation.u("mode") == 1 && rotation.u("channel") == 2 && rotation.u("flags") == 0x80);
        CHECK(rotation.f("speed") == 1.25f && rotation.f("steps") == 2.0f && rotation.f("limit") == 3.0f);
        CHECK(rotation.f("delayMin") == 0.5f && rotation.f("delayMax") == 0.75f && rotation.f("playTime") == 4.0f);
        CHECK(rotation.f("uOffset") == 0.25f && rotation.f("vOffset") == -0.125f);
        CHECK(scroll.used == scroll.size && scroll.u("channel") == 0 && scroll.f("speed") == -1.0f && scroll.f("steps") == 4.0f);
    }
    Bytes shortAnimation{1};
    for (int i = 0; i < 8; ++i) appF(shortAnimation, float(i + 1));
    shortAnimation.insert(shortAnimation.end(), {1, 2});
    const Bytes shortMaterial = chunk("MATL", cat({chunk("MTLC", shortAnimation), chunk("MTLC", Bytes(36, 0xff))}));
    const auto shortTree = hp::Cooked::chunks(shortMaterial, 0, uint32_t(shortMaterial.size()), 0);
    const auto shortRecord = hp::readHeaderRecord(shortMaterial, shortTree->front().children.front());
    CHECK(shortRecord.used > shortRecord.size && shortRecord.f("vOffset") == 8 && shortRecord.u("channel") == 2 && shortRecord.u("flags") == 0);
    CHECK(L.geoms.begin()->second.bones.size() == 4 && L.geoms.begin()->second.bones[3].position[0] == 3 && L.geoms.begin()->second.lods[0].first == 0x1234);
    CHECK(L.lights.begin()->second.f("endAtten") == 5 && L.lights.begin()->second.used == L.lights.begin()->second.size);
    // the child's transform is relative to its parent (rotated 90 degrees about y, at x = 10)
    const auto& child = L.instances[1];
    CHECK(child.name == "INST_Child" && child.parent == 0);
    const auto w = L.world(child).p;
    CHECK(std::fabs(w[0] - 10) < 1e-5f && std::fabs(w[2] + 1) < 1e-5f);
    CHECK(std::string(L.defKind(child)) == "geom" && std::string(L.defKind(L.instances[2])) == "light");
    // the native scene table (install codec 8) gives the same Level without the chunk walk
    const Bytes table = hp::sceneTableBuild(c);
    CHECK(std::memcmp(table.data(), "HSCN", 4) == 0 && hp::sceneTableCheck(c, table).empty());
    {
        const hp::Level T = hp::Level::fromTable(c, table);
        CHECK(T.instances.size() == 3 && T.instances[1].parent == 0 && T.instances[1].rec.fields.empty() && T.geoms.begin()->second.bones.size() == 4);
        const auto& animations = T.materials.begin()->second.anims;
        CHECK(animations.size() == 2 && animations[0].u("channel") == 2 && animations[1].u("channel") == 0);
        Bytes bad = table;
        bad[8] ^= 1;   // (another level's node count)
        CHECK(!hp::sceneTableCheck(c, bad).empty());
    }
    // every item parses with the schemas; the text dump names things
    for (const auto& [prof, it] : c.items())
        if (std::string(hp::installCodecFor("", it->name())).rfind("parsed", 0) == 0) CHECK(hp::sceneItemParses(c.raw, *it));
    const std::string txt = hp::sceneText(c, hp::hackpackXmbNames());
    CHECK(txt.find("Mat_Test SlyProp blend=3") != std::string::npos && txt.find("parent=INST_Parent") != std::string::npos);
    const std::string mr = hp::meshReport(c);
    CHECK(mr.find("plain (MVTX/MIDX): 1/1") != std::string::npos && mr.find("Edge (MEDG): 1/1") != std::string::npos &&
          mr.find("MEDG->HEDG 1/1") != std::string::npos);
    // skin palette check: vertices sit on bones 2 and 3
    CHECK(hp::skinReport(c, "STATIC_Test").find("0 with a bone outside") != std::string::npos);
    // glTF export + the preview render
    const fs::path dir = fs::temp_directory_path() / ("hp-gltf-test-" + std::to_string(std::random_device{}()));
    const auto st = hp::exportLevelGltf(c, dir, "test", false);
    CHECK(st.meshes == 1 && st.primitives == 2 && st.skins == 2 && st.lights == 1 && st.cameras == 1 && st.textures == 1 && st.triangles == 4);
    const auto j = nlohmann::json::parse(std::ifstream(dir / "test.gltf"));
    CHECK(j["asset"]["version"] == "2.0" && j["nodes"].size() == st.nodes && j["materials"][0]["extras"]["shaderFamily"] == "SlyProp");
    CHECK(j["materials"][0]["extras"]["uvAnimation"]["channel"] == "2");
    CHECK(fs::file_size(dir / "test.bin") == j["buffers"][0]["byteLength"].get<size_t>() && fs::is_regular_file(dir / std::string(j["images"][0]["uri"])));
    const hp::LevelDraw D = hp::LevelDraw::build(c, false);
    CHECK(D.items.size() == 2);
    const hp::Image im = hp::renderPreview(D, c.raw, hp::levelCamera(D), 64, 36);
    size_t lit = 0;
    for (size_t i = 0; i < im.rgba.size(); i += 4) lit += im.rgba[i] || im.rgba[i + 1] || im.rgba[i + 2];
    CHECK(im.w == 64 && lit > 0);
    const Bytes png = hp::encodePng(im);
    CHECK(png.size() > 64 * 36 * 4 && std::memcmp(png.data() + 1, "PNG", 3) == 0 && std::memcmp(png.data() + png.size() - 8, "IEND", 4) == 0);
    std::error_code ec;
    fs::remove_all(dir, ec);
    // DXT1: a block with colour 0 = red, colour 1 = blue, all pixels index 1
    hp::GtfTexture t;
    t.format = 0x86, t.width = 4, t.height = 4, t.dataOffset = 0;
    const Bytes blk{0x00, 0xF8, 0x1F, 0x00, 0x55, 0x55, 0x55, 0x55};
    const auto di = hp::decodeGtfTexture(blk.data(), blk.size(), t);
    CHECK(di && di->rgba[0] == 0 && di->rgba[2] == 255 && di->rgba[3] == 255);
    // the installer converts the meshes and rebuilds the level exactly
    const hp::Psarc ps(std::make_shared<hp::MemorySource>(buildPsarc({{"/Levels/Test/TestA/All_Combined.san.cooked", lvl}})));
    const fs::path idir = fs::temp_directory_path() / ("hp-mesh-install-test-" + std::to_string(std::random_device{}()));
    fs::create_directories(idir);
    const auto r = hp::Installer(ps, idir, {}).run();
    CHECK(r.codecs.count("mesh-vertices") && r.codecs.count("mesh-indices") && r.codecs.count("edge-geometry") && r.fallbacks.empty());
    CHECK(r.codecs.count("scene-table"));
    {
        const hp::Installed in(idir);
        CHECK(in.index.files.size() == 1 && in.index.files[0].table != 0 && in.index.blobs[in.index.files[0].table - 1].codec == hp::CodecScene);
        if (!in.index.files.empty() && in.index.files[0].table) {
            hp::Cooked ic = hp::Cooked::parse(in.rebuild(in.index.files[0]));
            ic.sceneTable = in.stored(in.index.files[0].table - 1);
            CHECK(hp::sceneTableCheck(ic, ic.sceneTable).empty() && hp::LevelDraw::build(ic, false).items.size() == 2);
        }
    }
    CHECK(hp::checkInstall(idir, &ps, {}) == 0);
    fs::remove_all(idir, ec);
}
}  // namespace

// the executable's embedded engine files (hp_engine_files.h): a synthetic 16 x 8 24-bit BMP among other bytes is
// found whole; one of another size is not
void testEngineFiles() {
    auto bmp = [](uint32_t w, uint32_t h) {
        const uint32_t pitch = (w * 3 + 3) & ~3u, size = 54 + pitch * h;
        hp::Bytes b(size, 0x5a);
        auto put32 = [&](size_t o, uint32_t v) { for (int i = 0; i < 4; ++i) b[o + size_t(i)] = uint8_t(v >> (8 * i)); };
        b[0] = 'B', b[1] = 'M';
        put32(2, size), put32(6, 0), put32(10, 54), put32(14, 40), put32(18, w), put32(22, h);
        b[26] = 1, b[27] = 0, b[28] = 24, b[29] = 0;
        put32(30, 0);
        return b;
    };
    hp::Bytes elf(300, 0x11);
    const hp::Bytes small = bmp(8, 8), ramp = bmp(16, 8);
    elf.insert(elf.end(), small.begin(), small.end());
    const size_t at = elf.size();
    elf.insert(elf.end(), ramp.begin(), ramp.end());
    elf.insert(elf.end(), 100, 0x22);
    const auto r = hp::findEmbeddedBmp(elf, 16, 8, 24);
    CHECK(r.first == at && r.second == at + ramp.size());
    CHECK(hp::findEmbeddedBmp(elf, 32, 8, 24).second == 0);
    // the in-place upgrade's writes (asset version 7): data/mem/* through a new file and a rename, so a file hard
    // linked with another install keeps its bytes there; the manifest's data/mem entries follow what is on disk
    std::error_code ec;
    const fs::path dir = fs::temp_directory_path() / ("hp-engine-files-" + std::to_string(std::random_device{}()));
    fs::create_directories(dir / "a" / "data" / "mem");
    fs::create_directories(dir / "b" / "data" / "mem");
    std::ofstream(dir / "a" / "data" / "mem" / "Falloff.Bmp", std::ios::binary) << "old";
    fs::create_hard_link(dir / "a" / "data" / "mem" / "Falloff.Bmp", dir / "b" / "data" / "mem" / "Falloff.Bmp", ec);
    CHECK(!ec && hp::writeEngineFiles(dir / "b", elf));
    CHECK(fs::file_size(dir / "a" / "data" / "mem" / "Falloff.Bmp") == 3);
    CHECK(fs::file_size(dir / "b" / "data" / "mem" / "Falloff.Bmp") == ramp.size());
    cane::json manifest = {{"files", cane::json::array({{{"path", "data/index.hpi"}, {"size", 1}, {"sha256", "x"}},
                                                         {{"path", "data/mem/Gone.tga"}, {"size", 1}, {"sha256", "y"}}})}};
    hp::refreshEngineFileEntries(dir / "b", manifest);
    CHECK(manifest["files"].size() == 2 && manifest["files"][0]["path"] == "data/index.hpi" && manifest["files"][1]["path"] == "data/mem/Falloff.Bmp" &&
          manifest["files"][1]["size"] == ramp.size());
    fs::remove_all(dir, ec);
}

int main() {
    testAes();
    testEngineFiles();
    testKeyFile();
    testKeyFileCheck();
    testXmb();
    testPsarc();
    testPkgEdat();
    testFormats();
    testInstaller();
    testMeshes();
    testOutlines();
    testMaterialHeaders();
    testScene();
    testHavok();
    testTagfile();
    testSpline();
    testAudio();
    if (g_failed) {
        std::cerr << g_failed << " check(s) failed\n";
        return 1;
    }
    std::cout << "hackpack tests passed\n";
    return 0;
}
