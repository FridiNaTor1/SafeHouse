// See langfont.h.
#include "langfont.h"

#include <algorithm>
#include <cstring>

namespace
{
constexpr char s_achFontMagic[8] = {'S', '3', 'F', 'O', 'N', 'T', '1', 0};

// (bounded reads: a truncated file ends with fOk false)
struct READER
{
    const std::vector<uint8_t>& ab;
    std::size_t ib = 0;
    bool fOk = true;
    uint32_t U8()
    {
        if (ib >= ab.size()) { fOk = false; return 0; }
        return ab[ib++];
    }
    uint32_t U16() { const uint32_t lo = U8(); return lo | (U8() << 8); }
    uint32_t U32() { const uint32_t lo = U16(); return lo | (U16() << 16); }
};
}  // namespace

void FONTCAPTURE::Add(const SELEM& set)
{
    const int ielem = int(set.idx);
    if (set.kind != SELEMK_Set || ielem == IELEM_FONT_ICONS) return;
    for (std::size_t i = 0; i < set.aul.size() && i < set.ag.size() && i + 1 < set.asub.size(); ++i)
    {
        const SELEM& glyph = set.asub[i + 1];
        if (glyph.kind != SELEMK_Sprite && glyph.kind != 0) continue;   // (the discs have vector glyphs only)
        auto& mpglyph = mpfont[ielem];
        if (mpglyph.count(set.aul[i])) continue;
        SELEM copy;
        copy.kind = SELEMK_Sprite;
        copy.apoly = glyph.apoly;
        mpglyph.emplace(set.aul[i], std::make_pair(set.ag[i], std::move(copy)));
    }
}

std::vector<uint8_t> AbLanguageFont(const FONTCAPTURE& capture)
{
    std::vector<uint8_t> ab(s_achFontMagic, s_achFontMagic + 8);
    auto u8 = [&](uint32_t v) { ab.push_back(uint8_t(v)); };
    auto u16 = [&](uint32_t v) { u8(v); u8(v >> 8); };
    auto u32 = [&](uint32_t v) { u16(v & 0xFFFF); u16(v >> 16); };
    u32(uint32_t(capture.mpfont.size()));
    for (const auto& [ielem, mpglyph] : capture.mpfont)
    {
        u32(uint32_t(ielem));
        u32(uint32_t(mpglyph.size()));
        for (const auto& [ch, glyph] : mpglyph)
        {
            u16(ch);
            uint32_t w;
            std::memcpy(&w, &glyph.first, 4);
            u32(w);
            u16(uint32_t(glyph.second.apoly.size()));
            for (const SPOLY& poly : glyph.second.apoly)
            {
                u8(poly.primitive); u8(poly.control); u8(poly.unused); u8(poly.fVertexBytes);
                u32(poly.rgba);
                u16(uint32_t(poly.axy.size()));
                for (std::size_t i = 0; i < poly.axy.size(); ++i)
                {
                    u16(uint16_t(poly.axy[i][0]));
                    u16(uint16_t(poly.axy[i][1]));
                    u8(i < poly.ab.size() ? poly.ab[i] : 0);
                }
            }
        }
    }
    return ab;
}

std::shared_ptr<const LANGFONT> PlangfontFromBytes(const std::vector<uint8_t>& ab)
{
    if (ab.size() < 12 || std::memcmp(ab.data(), s_achFontMagic, 8) != 0) return nullptr;
    READER r{ab, 8};
    auto pfont = std::make_shared<LANGFONT>();
    const uint32_t cfont = r.U32();
    for (uint32_t ifont = 0; ifont < cfont && r.fOk; ++ifont)
    {
        const int ielem = int(r.U32());
        const uint32_t cglyph = r.U32();
        SELEM& set = pfont->mpfont[ielem];
        if (set.kind == SELEMK_Set) return nullptr;
        set.kind = SELEMK_Set;
        set.idx = uint32_t(ielem);
        set.asub.assign(1, SELEM{});
        for (uint32_t i = 0; i < cglyph && r.fOk; ++i)
        {
            const uint32_t ch = r.U16();
            const uint32_t w = r.U32();
            float dx;
            std::memcpy(&dx, &w, 4);
            SELEM glyph;
            glyph.kind = SELEMK_Sprite;
            glyph.idx = uint32_t(set.asub.size());
            const uint32_t cpoly = r.U16();
            for (uint32_t ipoly = 0; ipoly < cpoly && r.fOk; ++ipoly)
            {
                SPOLY poly;
                poly.primitive = uint8_t(r.U8());
                poly.control = uint8_t(r.U8());
                poly.unused = uint8_t(r.U8());
                poly.fVertexBytes = uint8_t(r.U8());
                poly.rgba = r.U32();
                const uint32_t cv = r.U16();
                if (r.ib + std::size_t(cv) * 5 > ab.size()) return nullptr;
                poly.axy.resize(cv);
                poly.ab.resize(cv);
                for (uint32_t j = 0; j < cv; ++j)
                {
                    poly.axy[j][0] = int16_t(r.U16());
                    poly.axy[j][1] = int16_t(r.U16());
                    poly.ab[j] = uint8_t(r.U8());
                }
                glyph.apoly.push_back(std::move(poly));
            }
            if (!set.aul.empty() && ch <= set.aul.back()) return nullptr;   // (ascending: the lookup's binary search)
            set.aul.push_back(ch);
            set.ag.push_back(dx);
            set.asub.push_back(std::move(glyph));
        }
    }
    return r.fOk && r.ib == ab.size() && !pfont->mpfont.empty() ? pfont : nullptr;
}

bool LANGFONT::FHas(uint32_t ch, int ielem) const
{
    const auto it = mpfont.find(ielem);
    return it != mpfont.end() && std::binary_search(it->second.aul.begin(), it->second.aul.end(), ch);
}

std::shared_ptr<const SELEM> PsetWithLanguageGlyphs(const SELEM& set, int ielem, const LANGFONT& font)
{
    if (ielem == IELEM_FONT_ICONS) return nullptr;
    auto it = font.mpfont.find(ielem);
    if (it == font.mpfont.end()) return nullptr;
    const SELEM& other = it->second;
    if (std::includes(set.aul.begin(), set.aul.end(), other.aul.begin(), other.aul.end())) return nullptr;
    // (the Hangul syllables' widths are the jamo font's own U+1100 and U+2009, screenobj.cpp FONTBRX::DxFromCh: its thin
    // space comes with its jamo)
    auto has = [](const SELEM& e, uint32_t ch) { return std::binary_search(e.aul.begin(), e.aul.end(), ch); };
    const bool fThinSpace = !has(set, 0x1100) && has(other, 0x1100) && has(other, 0x2009);
    auto pset = std::make_shared<SELEM>();
    pset->kind = SELEMK_Set;
    pset->idx = set.idx;
    pset->asub.assign(1, SELEM{});
    std::size_t i = 0, j = 0;
    while (i < set.aul.size() || j < other.aul.size())
    {
        if (fThinSpace && i < set.aul.size() && set.aul[i] == 0x2009) ++i;
        const bool fOwn = j >= other.aul.size() || (i < set.aul.size() && set.aul[i] <= other.aul[j]);
        const SELEM& from = fOwn ? set : other;
        const std::size_t k = fOwn ? i : j;
        if (fOwn && j < other.aul.size() && other.aul[j] == set.aul[i]) ++j;
        pset->aul.push_back(from.aul[k]);
        pset->ag.push_back(from.ag[k]);
        pset->asub.push_back(from.asub[k + 1]);
        pset->asub.back().idx = uint32_t(pset->asub.size() - 1);
        ++(fOwn ? i : j);
    }
    return pset;
}
