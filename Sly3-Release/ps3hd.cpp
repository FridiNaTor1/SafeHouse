// The PS3 collection's HD assets: textures from The Sly Collection (PS3) put over the PS2 game as a
// texture pack (Textures.pak, or the PNG files in Textures: platform/texture_pak.h; <W>x<H>_<hash>.png, named after the
// PS2 texture each one replaces).
//
// The game itself never reads PS3 data: the worlds, scripts and logic stay the PS2 disc's, so the game plays as on the
// PS2 by construction. This tool only reads the PS3 world files to take their textures.
//
// The PS3 worlds (SLY3.WAL, PS3_GAME/USRDIR/SLY3) are the PS2 worlds rebuilt by the PS3 port, with the same LZ
// compression, group names and texture blocks (0x234EA0), and the textures redone at up to 8x the size with 256-colour
// palettes. The blocks are found by a strict scan and read with the PS2 loader's own code. The PS3 build renumbered the
// BMPs, CLUTs and shaders but kept their order, so a PS3 texture is paired with the PS2 one by its place (block, shader,
// frame, palette) and checked against it (the PS3 texels scaled down to the PS2 size must match).
#include "region.h"
#include "game/cond3.h"
#include "game/sly3.h"
#include "shd.h"
#include "bis.h"
#include "cls.h"
#include "disc.h"
#include "sw.h"
#include "../platform/platform.h"
#include "../platform/ps3disc.h"
#include "../platform/texture_pak.h"

#include <stb/stb_image_write.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace
{
constexpr size_t SECTOR = 2048;

// The Sly LZ (platform/brx_decompress.h), tolerant of the padding after the stream (the PS3 archive has no sizes:
// a world's extent runs to the next file).
std::vector<uint8_t> DecompressTolerant(const std::vector<uint8_t>& in)
{
    std::vector<uint8_t> out;
    out.reserve(in.size() * 2);
    uint8_t work[0x2000] = {};
    size_t op = 0, ip = 0;
    uint32_t flags = 0;
    while (ip + 2 < in.size())
    {
        flags >>= 1;
        if (!(flags & 0x100)) flags = 0xFF00u | in[ip++];
        const uint8_t b = in[ip++];
        if (flags & 1)
        {
            work[op++ & 0x1FFF] = b;
            out.push_back(b);
        }
        else
        {
            const uint16_t t = uint16_t(b | (in[ip++] << 8));
            const size_t s = t & 0x1FFF, l = (t >> 13) + 3u;
            for (size_t i = 0; i < l; ++i)
            {
                const uint8_t x = work[(s + i) & 0x1FFF];
                work[op++ & 0x1FFF] = x;
                out.push_back(x);
            }
        }
    }
    return out;
}

uint16_t U16(const uint8_t* p) { uint16_t v; std::memcpy(&v, p, 2); return v; }
uint32_t U32(const uint8_t* p) { uint32_t v; std::memcpy(&v, p, 4); return v; }

// A bounds-checked cursor for the scan.
struct CUR
{
    const uint8_t* pb;
    size_t cb, ib;
    bool FHas(size_t n) const { return ib <= cb && n <= cb - ib; }
};

int BppOfPsm(uint8_t psm)
{
    switch (psm)
    {
    case 0x00: return 32;
    case 0x13: return 8;
    case 0x14: return 4;
    default: return 0;
    }
}

// A texture block (0x234EA0) at ib, checked strictly without loading anything: the CLUTs and BMPs of both texture passes
// (each list ends where its size says), the shader animations and the shaders must all be well formed and reference each
// other in range; the bulk block follows (16-aligned) and holds every bulk record. cbBulk: the bytes the records need
// (the block's own size is not in it).
struct BLOCK
{
    size_t ib = 0, ibBulk = 0, cbBulk = 0;
};

// The list of one pass's CLUTs or BMPs: S32 size, U16 count, the records (their filters, conditions and streamed data)
bool FProbeList(CUR& c, bool fBmp, int& crec, uint64_t& ibMax)
{
    if (!c.FHas(6)) return false;
    const size_t cbList = U32(c.pb + c.ib);
    c.ib += 4;
    if (!c.FHas(cbList)) return false;
    const size_t ibEnd = c.ib + cbList;
    crec = U16(c.pb + c.ib);
    c.ib += 2;
    if (crec > 4096) return false;
    const size_t cbRec = fBmp ? 0x18 : 0x10;
    for (int i = 0; i < crec; ++i)
    {
        if (!c.FHas(cbRec)) return false;
        const uint8_t* r = c.pb + c.ib;
        const uint8_t texk = r[4];
        const int cfilter = int8_t(r[6]), ccond = int8_t(r[7]);
        if (texk > TEXK_Streamed || cfilter < 0 || cfilter > 64 || ccond < 0 || ccond > 64) return false;
        uint64_t cbData = 0;
        if (fBmp)
        {
            const uint16_t dx = U16(r + 8), dy = U16(r + 10);
            const int bpp = BppOfPsm(r[12]);
            cbData = U32(r + 16);
            if (!bpp || dx == 0 || dy == 0 || dx > 2048 || dy > 2048 || cbData < (uint64_t(dx) * dy * bpp + 7) / 8) return false;
        }
        else
        {
            const uint32_t ccolor = (U32(r + 8) >> 7) & 0x1FF;
            if (ccolor == 0 || ccolor > 256) return false;
            cbData = ccolor * 4u;
        }
        const uint32_t ibData = U32(r + (fBmp ? 20 : 12));
        c.ib += cbRec + size_t(cfilter) * 2 + size_t(ccond) * 4;
        if (texk == TEXK_Bulk) ibMax = std::max(ibMax, ibData + cbData);
        else if (!c.FHas(size_t(cbData))) return false;
        else c.ib += size_t(cbData);
    }
    return c.ib == ibEnd;
}

bool FProbeBlock(const uint8_t* pb, size_t cb, size_t ib, BLOCK& blk)
{
    CUR c{pb, cb, ib};
    uint64_t ibMax = 0;
    int cclut = 0, cbmp = 0;
    for (int itex = 1; itex >= 0; --itex)
    {
        int cclutPass = 0, cbmpPass = 0;
        if (!FProbeList(c, false, cclutPass, ibMax) || !FProbeList(c, true, cbmpPass, ibMax)) return false;
        if (itex == 0 && (cclutPass != cclut || cbmpPass != cbmp)) return false;   // (the shaders' indexes serve both passes)
        cclut = cclutPass;
        cbmp = cbmpPass;
    }
    if (!c.FHas(1)) return false;
    const int csaa = pb[c.ib++];
    for (int i = 0; i < csaa; ++i)
    {
        if (!c.FHas(2)) return false;
        const uint16_t cid = U16(pb + c.ib); c.ib += 2;
        if (cid == 0xFFFF) continue;
        if (cid >= 0x400 || !c.FHas(0x24)) return false;
        c.ib += 0x24;
    }
    if (!c.FHas(2)) return false;
    const int cshd = U16(pb + c.ib); c.ib += 2;
    if (cshd > 8192) return false;
    for (int i = 0; i < cshd; ++i)
    {
        if (!c.FHas(0x18 + 1)) return false;
        const uint8_t* r = pb + c.ib;
        if (r[4] > 7 || r[0x17] > 4) return false;
        const int ctex = r[0x17];
        c.ib += 0x18;
        const int isaa = int8_t(pb[c.ib++]);
        if (isaa < -1 || isaa >= csaa) return false;
        for (int t = 0; t < ctex; ++t)
        {
            if (!c.FHas(8)) return false;
            const int cb2 = pb[c.ib + 6], cc2 = pb[c.ib + 7];
            c.ib += 8;
            if (!c.FHas(size_t(cb2 + cc2) * 2)) return false;
            for (int k = 0; k < cb2; ++k, c.ib += 2)
                if (U16(pb + c.ib) >= cbmp) return false;
            for (int k = 0; k < cc2; ++k, c.ib += 2)
                if (const uint16_t v = U16(pb + c.ib); v != 0xFFFF && v >= cclut) return false;
        }
    }
    if (cbmp == 0 || cshd == 0) return false;   // (no textures to take)
    const size_t ibBulk = (c.ib + 15) & ~size_t(15);
    if (ibBulk > cb || ibMax > cb - ibBulk) return false;
    blk.ib = ib;
    blk.ibBulk = ibBulk;
    blk.cbBulk = size_t(ibMax);
    return true;
}

// Every texture block of a world file, in order.
std::vector<BLOCK> FindTextureBlocks(const std::vector<uint8_t>& ab)
{
    std::vector<BLOCK> ablk;
    for (size_t ib = 0; ib + 16 < ab.size();)
    {
        // (cheap pre-checks: the CLUT list's size and count, then the first record's texk)
        const uint8_t* p = ab.data() + ib;
        const uint32_t cbList = U32(p), cclut = U16(p + 4);
        const bool fCand = cbList < ab.size() && (cclut ? cbList >= 2 + cclut * 16 && p[10] <= TEXK_Streamed : cbList == 2);
        BLOCK blk;
        if (!fCand || !FProbeBlock(ab.data(), ab.size(), ib, blk)) { ++ib; continue; }
        ablk.push_back(blk);
        ib = blk.ibBulk + blk.cbBulk;
    }
    return ablk;
}

// A texture of a block with its place (shader, frame, palette) and its BMP / CLUT ids: the decoded RGBA (raw PS2 alpha,
// rows as the game keeps them).
struct TEXIMG
{
    int ishd = 0, iframe = 0, ipass = 0;
    int dx = 0, dy = 0;
    int32_t idBmp = 0, idClut = 0;
    std::vector<uint8_t> rgba;
};

// A block's textures of one texture pass (ItexPass3), loaded with the PS2 loader's code, which also transforms the
// palettes with the world's colour options (g_condset3).
std::vector<TEXIMG> DecodeBlock(const std::vector<uint8_t>& ab, const BLOCK& blk, int itex)
{
    ResetShaders();
    g_grfGame3 = itex ? 0 : 1;
    CBinaryInputStream bis;
    bis.OpenMemory(static_cast<int>(ab.size()), ab.data());
    bis.Skip(blk.ib);
    g_shds.cbBulk = static_cast<int32_t>(blk.cbBulk);
    g_shds.fLoadBulk = true;
    LoadShadersFromBrx(nullptr, &bis);
    EndShaderGroup();
    std::vector<TEXIMG> aimg;
    std::string err;
    std::set<std::pair<const BMP*, const CLUT*>> setDone;
    for (size_t ishd = 0; ishd < g_shds.ashd.size(); ++ishd)
    {
        const SHD* pshd = g_shds.ashd[ishd].get();
        if (pshd->atex.empty() || pshd->atex[0].apbmp.empty()) continue;
        const int cframe = int(pshd->atex[0].apbmp.size());
        const int cpass = std::max(1, int(pshd->atex[0].apclut.size()) / cframe);
        for (int iframe = 0; iframe < cframe; ++iframe)
            for (int ipass = 0; ipass < cpass; ++ipass)
            {
                const TEXSEL sel = TexselFromShd(pshd, iframe, ipass);
                if (!sel.pbmp || !setDone.insert({sel.pbmp, sel.pclut}).second) continue;
                TEXIMG img;
                if (!FDecodeTexture(sel.pbmp, sel.pclut, img.rgba, err)) continue;
                img.ishd = int(ishd);
                img.iframe = iframe;
                img.ipass = ipass;
                img.dx = sel.pbmp->dx;
                img.dy = sel.pbmp->dy;
                img.idBmp = sel.pbmp->id;
                img.idClut = sel.pclut ? sel.pclut->id : -1;
                aimg.push_back(std::move(img));
            }
    }
    return aimg;
}

// The PS3 texels scaled to the PS2 size (box filter when the PS3 size is a multiple, else nearest), compared with the
// PS2 texels: the mean absolute difference per channel (alpha included, 0..255), the correlation of the two (all
// channels; 1 when the PS2 texture is flat) and the PS2 texture's spread (its standard deviation).
struct MATCH
{
    double mad = 1e9, r = 0, sd2 = 0;
    double Score() const { return mad + 20.0 * (1.0 - r); }
};

MATCH MatchAgainst(const TEXIMG& a2, const TEXIMG& a3)
{
    const int dx = a2.dx, dy = a2.dy;
    const bool fBox = a3.dx % dx == 0 && a3.dy % dy == 0;
    const int sx = std::max(1, a3.dx / dx), sy = std::max(1, a3.dy / dy);
    // the correlation is taken on cells of c x c PS2 texels (about 16 on the short side): the PS2's dithering and the
    // PS3's smooth redraw of the same art then agree, two different patterns still do not
    const int c = std::max(1, std::min(dx, dy) / 16);
    const int cx = (dx + c - 1) / c, cy = (dy + c - 1) / c;
    std::vector<double> al2(size_t(cx) * cy), al3(size_t(cx) * cy);
    double sum = 0;
    for (int y = 0; y < dy; ++y)
        for (int x = 0; x < dx; ++x)
        {
            double v[4] = {};
            for (int k = 0; k < 4; ++k)
            {
                if (fBox)
                {
                    for (int j = 0; j < sy; ++j)
                        for (int i = 0; i < sx; ++i)
                            v[k] += a3.rgba[(size_t(y * sy + j) * a3.dx + size_t(x * sx + i)) * 4 + k];
                    v[k] /= double(sx * sy);
                }
                else
                {
                    const int X = std::min(a3.dx - 1, x * a3.dx / dx), Y = std::min(a3.dy - 1, y * a3.dy / dy);
                    v[k] = a3.rgba[(size_t(Y) * a3.dx + size_t(X)) * 4 + k];
                }
            }
            // premultiplied by alpha (a transparent texel's colour is not seen), alpha as it is
            const uint8_t* pu = &a2.rgba[(size_t(y) * dx + x) * 4];
            const double a2a = std::min(1.0, pu[3] / 128.0), a3a = std::min(1.0, v[3] / 128.0);
            double l2 = 0, l3 = 0;
            for (int k = 0; k < 4; ++k)
            {
                const double u = k < 3 ? pu[k] * a2a : pu[k], w = k < 3 ? v[k] * a3a : v[k];
                sum += std::fabs(w - u);
                static constexpr double s_aw[4] = {0.299, 0.587, 0.114, 0};
                l2 += s_aw[k] * u;
                l3 += s_aw[k] * w;
            }
            al2[size_t(y / c) * cx + size_t(x / c)] += l2;
            al3[size_t(y / c) * cx + size_t(x / c)] += l3;
        }
    MATCH m;
    m.mad = sum / (double(dx) * dy * 4);
    double s2 = 0, s3 = 0, s22 = 0, s33 = 0, s23 = 0;
    const double n = double(al2.size());
    for (size_t i = 0; i < al2.size(); ++i)
    {
        const double u = al2[i] / (c * c), w = al3[i] / (c * c);
        s2 += u; s3 += w; s22 += u * u; s33 += w * w; s23 += u * w;
    }
    const double var2 = s22 / n - (s2 / n) * (s2 / n), var3 = s33 / n - (s3 / n) * (s3 / n);
    m.sd2 = std::sqrt(std::max(0.0, var2));
    m.r = var2 < 1e-9 ? 1.0 : (var3 < 1e-9 ? 0.0 : (s23 / n - (s2 / n) * (s3 / n)) / std::sqrt(var2 * var3));
    return m;
}

// A pair is taken when the PS3 texture, scaled down, is the PS2 one: close (MAD) and of the same pattern
// (correlation), or both flat. (Checked by eye on Paris's pairs.)
bool FAccept(const MATCH& m) { return m.mad <= 12.0 && (m.r >= 0.85 || (m.sd2 < 4.0 && m.mad < 3.0)); }

uint64_t HashRgba(const std::vector<uint8_t>& ab)
{
    uint64_t h = 0xcbf29ce484222325ull;
    for (uint8_t b : ab) h = (h ^ b) * 0x100000001b3ull;
    return h;
}

// The mods folder's name of a PS2 texture (texmod.cpp SzTextureModName).
std::string SzName(const TEXIMG& img)
{
    char sz[64];
    std::snprintf(sz, sizeof(sz), "%dx%d_%016llx.png", img.dx, img.dy, static_cast<unsigned long long>(HashRgba(img.rgba)));
    return sz;
}

// As --dump-textures writes a texture: rows top-down, alpha doubled (the PS2's 0x80 = 255).
std::vector<uint8_t> PngRows(const TEXIMG& img)
{
    std::vector<uint8_t> ab(img.rgba.size());
    for (int y = 0; y < img.dy; ++y)
        for (int x = 0; x < img.dx; ++x)
            for (int k = 0; k < 4; ++k)
            {
                const uint8_t v = img.rgba[(size_t(y) * img.dx + x) * 4 + k];
                ab[(size_t(img.dy - 1 - y) * img.dx + x) * 4 + k] = k < 3 ? v : uint8_t(std::min(255, v * 2));
            }
    return ab;
}
bool FEncodePng(const TEXIMG& img, std::vector<uint8_t>& png)
{
    const std::vector<uint8_t> ab = PngRows(img);
    png.clear();
    auto append = [](void* pv, void* pb, int cb) {
        auto& out = *static_cast<std::vector<uint8_t>*>(pv);
        out.insert(out.end(), static_cast<const uint8_t*>(pb), static_cast<const uint8_t*>(pb) + cb);
    };
    return stbi_write_png_to_func(append, &png, img.dx, img.dy, 4, ab.data(), img.dx * 4) != 0 && !png.empty();
}

// The kind of file starting at a sector of SLY3.WAL: worlds (LZ, the first group's "FK$X" debug name near their start),
// dialog (VAGp), music and ambience (XVAG) and sound banks (989snd, big-endian), else 0. There is no readable table, so a
// file runs to the next one.
char KindOfSector(const uint8_t* p)
{
    static const uint8_t s_abBank[12] = {0, 0, 0, 3, 0, 0, 0, 2, 0, 0, 0, 0x20};
    if (!std::memcmp(p, "VAGp", 4)) return 'v';
    if (!std::memcmp(p, "XVAG", 4)) return 'x';
    if (!std::memcmp(p, s_abBank, 12)) return 'b';
    // (a sector inside a stream starts with no flag byte of its own and decodes to garbage)
    if (!(p[0] & 1)) return 0;
    const std::vector<uint8_t> ab = DecompressTolerant({p, p + 256});
    static const char s_szName[] = "FK$X";
    const auto itEnd = ab.begin() + std::ptrdiff_t(std::min<size_t>(ab.size(), 192));
    return std::search(ab.begin(), itEnd, s_szName, s_szName + 4) != itEnd ? 'w' : 0;
}

void Progress(const char* stage, uint64_t done, uint64_t total, const std::string& item)
{
    std::printf("ps3hd-progress %s %llu %llu %s\n", stage, static_cast<unsigned long long>(done), static_cast<unsigned long long>(total), item.c_str());
    std::fflush(stdout);
}

// A world file's group names (the header: two prefix tables of U8 n x {S32, S8, U8 c, c x S32}, S16 count, then
// 0x58-byte records whose first 64 bytes are the name): the PS3 port kept them, so they identify the PS2 world.
std::set<std::string> GroupNames(const std::vector<uint8_t>& ab)
{
    CUR c{ab.data(), ab.size(), 0};
    for (int itable = 0; itable < 2; ++itable)
    {
        if (!c.FHas(1)) return {};
        for (int n = ab[c.ib++]; n > 0; --n)
        {
            if (!c.FHas(6)) return {};
            c.ib += 6 + size_t(ab[c.ib + 5]) * 4;
        }
    }
    if (!c.FHas(2)) return {};
    const size_t cwe = U16(ab.data() + c.ib);
    c.ib += 2;
    if (!c.FHas(cwe * 0x58)) return {};
    std::set<std::string> set;
    for (size_t i = 0; i < cwe; ++i, c.ib += 0x58) set.emplace(reinterpret_cast<const char*>(ab.data() + c.ib), 64);
    return set;
}
}  // namespace

// (lang, ps3lang.cpp) the PS3 archive's world decompression and file kinds, shared
std::vector<uint8_t> Ps3DecompressWorld(const std::vector<uint8_t>& in) { return DecompressTolerant(in); }
char Ps3KindOfSector(const uint8_t* p) { return KindOfSector(p); }

// --ps3-hd-textures SOURCE OUT (with --disc / --data-dir on the PS2 installation): every PS3 world's textures over its
// PS2 world's, written as OUT/Textures.pak (each under the PS2 texture's mods name; png: OUT/Textures/<that name>, the
// PNG files), and OUT/ps3hd-textures.tsv (the pairs and checks). SOURCE: the extracted disc (or USRDIR, or SLY3.WAL's
// folder), the disc image, or a .zip of it (platform/ps3disc.h): SLY3.WAL is read once, in order, and each world is
// taken as it is read. Errors are printed as "ps3hd: error: <a sentence>" (the launcher shows it), progress as
// "ps3hd-progress <stage> <done> <total> <item>".
int Ps3HdTexturesCommand(const std::string& source, const std::string& out, bool png)
{
    const auto t0 = std::chrono::steady_clock::now();
    auto fail = [](const std::string& message) {
        std::printf("ps3hd: error: %s\n", message.c_str());
        std::fflush(stdout);
        return 2;
    };
    InitClasses();
    cane::ps3::Disc disc;
    std::string err;
    // (a SLY3.WAL file itself is read as a folder holding it)
    fs::path src = cane::path(source);
    std::error_code ec0;
    if (fs::is_regular_file(src, ec0) && cane::utf8(src.filename()) == "SLY3.WAL") src = src.parent_path();
    if (!disc.open(src, err) || !disc.checkSlyCollection(3, err)) return fail(err);
    std::printf("ps3hd: The Sly Collection (%s): %s\n", disc.kindName(), source.c_str());

    struct PS2WORLD
    {
        int iworld;
        std::string name;
        std::set<std::string> setGroup;
        bool fDone = false;
    };
    std::vector<PS2WORLD> aworld;
    for (int iworld = 0; iworld < sly3::CWORLD; ++iworld)
        if (const FK fk = g_disc.FkWorld(iworld); fk.cb != 0) aworld.push_back({iworld, g_disc.SzWorldElf(iworld), GroupNames(g_disc.ReadWorld(fk))});

    fs::create_directories(cane::path(out));
    cane::TexturePackWriter pack;
    if (!pack.Open(cane::path(out), png)) return fail("Cannot write the texture pack in " + out + ".");
    FILE* pfTsv = std::fopen(cane::utf8(cane::path(out) / "ps3hd-textures.tsv").c_str(), "w");
    if (pfTsv) std::fprintf(pfTsv, "world\tps2_name\tps2_size\tps3_size\tbmp\tclut\tmad\tr\tresult\tpaired_by\n");

    std::set<std::string> setDone, setMismatch;   // (the PS2 textures with a PS3 one, and those that did not match)
    int cworld = 0, cwritten = 0, csame = 0;
    uint64_t cbWritten = 0;
    auto processWorld = [&](const std::vector<uint8_t>& comp, uint64_t ib) {
        const std::vector<uint8_t> ab3 = DecompressTolerant(comp);
        // (v_ext has one group more on the PS3: the PS2 world that shares the most names)
        const std::set<std::string> setGroup3 = GroupNames(ab3);
        PS2WORLD* pworld = nullptr;
        size_t cshareBest = setGroup3.size() / 2;
        for (PS2WORLD& w : aworld)
        {
            const size_t cshare = size_t(std::count_if(w.setGroup.begin(), w.setGroup.end(), [&](const std::string& s) { return setGroup3.count(s) != 0; }));
            if (cshare > cshareBest) cshareBest = cshare, pworld = &w;
        }
        if (!pworld) { std::printf("ps3hd: PS3 world at 0x%llX matches no PS2 world\n", (unsigned long long)ib); return; }
        if (pworld->fDone) return;  // (the archive's second copies)
        pworld->fDone = true;
        if (const char* sz = std::getenv("SLY2_PS3HD_ONLY"); sz && pworld->name != sz) return;
        Progress("textures", uint64_t(cworld++), aworld.size(), pworld->name);

        const FK fk = g_disc.FkWorld(pworld->iworld);
        const std::vector<uint8_t> ab2 = g_disc.ReadWorld(fk);
        // the world loaded as the game does, for its colour options (g_condset3), then every texture of it, whatever its
        // filters and conditions
        auto psw = std::make_unique<SW>();
        psw->filter = pworld->iworld;
        size_t cbRead = 0, cbFile = 0;
        if (!FLoadWorldBytes(psw.get(), fk, ab2, "", &cbRead, &cbFile))
        {
            std::printf("ps3hd: %s did not load\n", pworld->name.c_str());
            return;
        }
        g_nFilterCur3 = -1;
        g_condset3.cond = -1;

        const std::vector<BLOCK> ablk2 = FindTextureBlocks(ab2), ablk3 = FindTextureBlocks(ab3);
        int cw = 0;
        for (size_t iblock = 0; iblock < std::min(ablk2.size(), ablk3.size()); ++iblock)
            for (int itex = 1; itex >= 0; --itex)   // (the one-player pictures, then the two-player games')
            {
                const std::vector<TEXIMG> aimg2 = DecodeBlock(ab2, ablk2[iblock], itex);
                const std::vector<TEXIMG> aimg3 = DecodeBlock(ab3, ablk3[iblock], itex);
                for (const TEXIMG& img2 : aimg2)
                {
                    const std::string name = SzName(img2);
                    if (setDone.count(name)) continue;
                    const TEXIMG* pimg3 = nullptr;
                    const char* how = "";
                    MATCH best;
                    auto consider = [&](const TEXIMG& img3, const char* szHow) {
                        const MATCH m = MatchAgainst(img2, img3);
                        if (m.Score() < best.Score()) { best = m; pimg3 = &img3; how = szHow; }
                    };
                    for (const TEXIMG& img3 : aimg3)
                        if (img3.ishd == img2.ishd && img3.iframe == img2.iframe && img3.ipass == img2.ipass) consider(img3, "place");
                    if (!FAccept(best))
                        for (const TEXIMG& img3 : aimg3) consider(img3, "block");
                    const char* result;
                    if (!FAccept(best))
                    {
                        result = "mismatch";
                        setMismatch.insert(name);
                    }
                    else
                    {
                        setDone.insert(name);
                        std::vector<uint8_t> ab;
                        if (pimg3->dx == img2.dx && pimg3->dy == img2.dy && pimg3->rgba == img2.rgba) { result = "same"; ++csame; }
                        else if (uint64_t(pimg3->dx) * pimg3->dy < uint64_t(img2.dx) * img2.dy) { result = "smaller"; ++csame; }
                        else if (FEncodePng(*pimg3, ab) && pack.Add(name, ab.data(), ab.size()))
                        {
                            ++cwritten;
                            ++cw;
                            cbWritten += ab.size();
                            result = "written";
                        }
                        else result = "write-failed";
                    }
                    if (pfTsv)
                        std::fprintf(pfTsv, "%s\t%s\t%dx%d\t%s\t%d\t%d\t%.2f\t%.3f\t%s\t%s\n", pworld->name.c_str(), name.c_str(), img2.dx, img2.dy,
                                     pimg3 ? (std::to_string(pimg3->dx) + "x" + std::to_string(pimg3->dy)).c_str() : "-", img2.idBmp,
                                     img2.idClut, best.mad, best.r, result, how);
                }
            }
        std::printf("ps3hd: %-28s blocks %zu / %zu (PS2 / PS3), %d written\n", pworld->name.c_str(), ablk2.size(), ablk3.size(), cw);
        std::fflush(stdout);
    };

    // SLY3.WAL in order, a sector at a time: a world runs from its first sector to the next file's
    std::vector<uint8_t> world, carry;
    uint64_t ibWorld = 0;
    char kindCur = 0;
    auto sector = [&](uint64_t at, const uint8_t* p) {
        const char k = KindOfSector(p);
        if (k)
        {
            if (kindCur == 'w' && !world.empty()) processWorld(world, ibWorld);
            world.clear();
            kindCur = k;
            ibWorld = at;
        }
        if (kindCur == 'w') world.insert(world.end(), p, p + SECTOR);
    };
    const bool ok = disc.read(
        {"SLY3/SLY3.WAL"},
        [&](size_t, uint64_t at, const uint8_t* p, size_t n) {
            // (whole sectors: a part sector waits in carry)
            size_t i = 0;
            if (!carry.empty())
            {
                const size_t take = std::min(n, SECTOR - carry.size());
                carry.insert(carry.end(), p, p + take);
                i = take;
                if (carry.size() == SECTOR) sector(at + take - SECTOR, carry.data()), carry.clear();
            }
            for (; i + SECTOR <= n; i += SECTOR) sector(at + i, p + i);
            if (i < n) carry.assign(p + i, p + n);
            return true;
        },
        [&](uint64_t done, uint64_t total) {
            Progress("read", done, total, "");
            return true;
        },
        err);
    if (!ok) return fail(err);
    if (kindCur == 'w' && !world.empty()) processWorld(world, ibWorld);
    if (pfTsv) std::fclose(pfTsv);
    ResetShaders();
    const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    const auto cmismatch = std::count_if(setMismatch.begin(), setMismatch.end(), [&](const std::string& s) { return !setDone.count(s); });
    std::printf("ps3hd: %d worlds, %d HD textures written (%.1f MB), %d unchanged, %d not matching (kept PS2), %.0f s\n", cworld, cwritten,
                cbWritten / 1e6, csame, int(cmismatch), s);
    if (!cworld) return fail("No world of the disc matched this Sly 3 installation's worlds.");
    if (!pack.Close()) return fail("Cannot write the texture pack in " + out + ".");
    return 0;
}
