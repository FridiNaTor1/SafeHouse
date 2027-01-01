#pragma once

// 2D drawing (Sly1-Release blot.cpp's role): the screen objects' vector sprites and the CFontBrx text, as the 2D
// VU1 program P_K21 (0x25AFA0) draws them - quads/fans/strips/lines of GS 12.4 points through a 4x4 screen
// matrix with a colour scale/offset - but natively, as GL triangles in PS2 frame pixels (640 x 448).

#include "screenobj.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <string>
#include <vector>

struct SHD;

// The draw state a sprite / glyph packet carries (0x2174C8 / 0x217058): the 4x4 matrix (rows: x, y, -, origin;
// screen = row0 * x + row1 * y + row2, biased by 2^19 so the float's low 16 bits are GS 12.4), and the colour
// state (+0x08 depth, +0x0C the revealed vertex count, +0x10 colour offset, +0x20 colour scale).
struct HUDSTATE
{
    float m[16] = {};
    float depth = 0;
    int cvtxReveal = 0x7FFF;
    glm::vec4 offset{0.0f};     // GS units
    glm::vec4 scale{1.0f};
};

struct HUDBATCH;

// Collects triangles / lines for one frame.
// orig: 0x00215F40 (the reader's word wrap: spaces become line breaks where a line passes the box's width)
std::string StrWrapped(const FONTBRX& fontBase, const FONTBRX* pfontOther, const std::string& text, float k88, float wBox);

class CHud
{
public:
    // (display.h fWideBackgrounds) the object being drawn is a full-screen frame (the binocucom's): it keeps its 4:3
    // shape and its polygons / lines on the canvas's border continue flat to the picture's border (ExtendEdgeTriangle)
    bool fWideEdgesObj = false;
    // (QoL) the object being drawn is the episode menu: its pictures are cut at the 4:3 canvas's left / right border
    bool fClipCanvasObj = false;
    // (QoL) the object being drawn is the wipe (0x30A, the Sly mask transition): on a wide picture only its full-span
    // rectangles go to the picture's edges; the mask's strips, which overshoot the canvas as it grows, keep their shape
    bool fWideRectsOnlyObj = false;
    bool fNoBarsObj = false;          // (VR Immersive: the subtitle box's letterbox bars left out, screenrt.cpp)
    // (VR: a binocucom frame over the whole view, vr.h FBinocCanvas) past the canvas's top / bottom no polygon is
    // stretched (its ornaments, pillars and text touching the border smeared into streaks): the bands there are filled
    // with the frame's own colour at that border (its widest polygon on it), corners included: EndWideEdgesObj
    bool fVrBandsObj = false;
    void EndWideEdgesObj();
    void Begin();
    // 0x217298's 2D mode (1 mask write, 3 masked, 2 mask clear, 4 / 0 normal) for what follows.
    void SetMode(int mode);
    // orig: P_K21 sprite path (0x2174C8 / 0x217058 packets): an element's polygons through the state.
    void DrawSprite(const SELEM& elem, const HUDSTATE& st);
    // a textured quad element (kind 6 / 7: 0x2149D8's GIF packet, sprite with STQ 0..1, RGBA 0x80808080)
    void DrawQuad(const SELEM& elem, const HUDSTATE& st);
    // orig: 0x00212298's kind-6 packet: a render target's texture (rtgt.h) over the quad, where its alpha is not 0
    // (TEST 0x5000F), replacing the frame (ALPHA 0xA8, FIX 0x80)
    void DrawRtgtQuad(const SELEM& elem, const HUDSTATE& st, unsigned tex);
    // orig: 0x002166B0 / 0x00216750 (a rich text in a box; '&.' / '&x' colour escapes, '\n'; halign 0 left,
    // 1 centre, 2 right). x / y: the box origin in UI units (0.8 / (5/11) per GS pixel, centred); size: the text
    // size (+0x20 of the text box; glyphs are drawn at size / 51.2).
    // '&x' switches to the other colour and the other font (the reader's +0x10: the font object's next element,
    // the button icons), '&.' back.
    void DrawText(const FONTBRX& font, const FONTBRX* pfontOther, const std::string& text, float x, float y, float size,
                  float sx, float sy, int halign, glm::vec4 offset, glm::vec4 scale, glm::vec4 offsetOther);
    // The same in a box (0x216750's alignment in wBox / hBox; valign 1 centre / 2 bottom) at a depth.
    void DrawTextBox(const FONTBRX& font, const FONTBRX* pfontOther, const std::string& text, float x, float y,
                     float size, float sx, float sy, float wBox, float hBox, int halign, int valign, glm::vec4 offset,
                     glm::vec4 scale, glm::vec4 offsetOther, float depth, bool fWrap = true);
    // A textured quad in PS2 frame pixels (x0, y0 top left), in the current 2D mode and draw order: the dynamic
    // button icons (promptglyph.h) and the skip indicator. uv: u0 v1 at the top left, u1 v0 at the bottom right
    // (the atlases are uploaded unflipped); rgba in GS units (0x80 = 1), a straight-alpha texture. fOnce: one icon
    // per place this frame (a later fOnce quad of the same icon and size about where an earlier one is moves that
    // one instead): a text's drop-shadow copy, the same text again a few pixels off, would otherwise show through
    // the icon's cut-out label (R17).
    void DrawTexQuad(unsigned tex, float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1,
                     glm::vec4 rgba, float z = 1.0f, bool fOnce = false);
    // A ring of the fraction u (0..1, clockwise from the top) around (cx, cy), radii in canvas pixels of height
    // (the width corrected for the canvas's 480 / 448 pixel aspect); rgba in GS units, z 0..1 (1 on top).
    void DrawRing(float cx, float cy, float rOuter, float rInner, float u, glm::vec4 rgba, float z = 1.0f);
    // An icon-font glyph (dynamic: promptglyph.h) centred at (cx, cy) canvas pixels, h pixels high, at a depth
    void DrawIconGlyph(const FONTBRX& icons, char ch, float cx, float cy, float h, float depth);
    // An icon-font glyph's box in PS2 frame pixels as it would be drawn with st (false: no polygons)
    static bool FGlyphBox(const SELEM& glyph, const HUDSTATE& st, glm::vec2* plo, glm::vec2* phi, float* pz, float* pa);
    // Screen primitives for the game loop (Sly1-Release screen.cpp's FillScreenRect role): a rectangle in PS2
    // frame pixels (640 x 448) in GS colour units (alpha 0x80 = opaque), drawn over everything queued so far.
    void FillScreenRect(float x0, float y0, float x1, float y1, glm::vec4 rgba, float z = 1.0f);
    // Triangles (every three points one) in PS2 frame pixels, in one colour (GS units), drawn over what is queued so far
    // (hackmouse.cpp's crosshair).
    void FillScreenTris(const glm::vec2* apos, int cpos, glm::vec4 rgba, float z = 1.0f);
    // (QoL, controlspage.cpp) a sprite's polygons as DrawSprite would place them: PS2 frame pixels, colours in GS
    // units after the state's scale / offset, depth 0..1
    struct SPRITEPOLY { int primitive = 0; glm::vec4 rgba{0.0f}; float z = 0; std::vector<glm::vec2> apos; };
    static void SpritePolys(const SELEM& elem, const HUDSTATE& st, std::vector<SPRITEPOLY>& apoly);
    // A point of a sprite's own units (its polygons' coordinates / 16) placed by st, in PS2 frame pixels.
    static glm::vec2 ScreenOfLocal(const HUDSTATE& st, glm::vec2 local);
    // A straight line of width w (canvas pixels of height; the width corrected for the canvas's pixel aspect).
    void FillScreenLine(glm::vec2 a, glm::vec2 b, float w, glm::vec4 rgba, float z = 1.0f);
    // A fade: the whole screen in rgba (alpha 0..128).
    void Fade(glm::vec4 rgba);
    // (PC menus) the picture left and right of the 4:3 canvas filled (a wide picture; nothing at 4:3), at depth z
    void Pillarbox(glm::vec4 rgba, float z);
    // Letterbox bars covering u (0..1) of each band of hBar pixels at the top and bottom.
    void Letterbox(float u, float hBar = 56.0f, glm::vec4 rgba = glm::vec4(0, 0, 0, 128));
    // A horizontal wipe: the screen covered from the left up to u (0..1), soft edge of dxEdge pixels.
    void Wipe(float u, glm::vec4 rgba, float dxEdge = 32.0f);
    // (HUD Placement, display.h hudPlacement) what has been queued so far; the box of / a horizontal move of everything
    // queued after a mark (DrawScreenObjs: one screen object's polygons, text and icons)
    struct MARK { size_t ctri = 0, cline = 0, cquad = 0; };
    MARK Mark() const { return {m_atri.size(), m_aline.size(), m_aquad.size()}; }
    bool FBoundsSince(const MARK& mark, glm::vec2& lo, glm::vec2& hi) const;
    void ShiftSince(const MARK& mark, float dx);
    // (co-op, coop.h: a shared counter moved into the shared bar) everything queued after the mark scaled by s about
    // pivot, then moved by d (canvas pixels)
    void TransformSince(const MARK& mark, float s, glm::vec2 pivot, glm::vec2 d);
#ifdef __WIIU__
    // The two lists change places (hudwidget.cpp: one is drawn while the game's step makes the next)
    void SwapList(CHud& o)
    {
        m_atri.Swap(o.m_atri), m_aline.swap(o.m_aline), m_aquad.swap(o.m_aquad), m_abatch.swap(o.m_abatch);
        std::swap(m_seal, o.m_seal);
        m_acover.swap(o.m_acover);
        std::swap(m_mode, o.m_mode), std::swap(m_fBreakBatch, o.m_fBreakBatch);
        std::swap(ctri, o.ctri), std::swap(cline, o.cline), std::swap(csprite, o.csprite);
    }
#endif
#ifdef __WIIU__
    // The list is whole: the lines' and pictures' corners behind the triangles' in their memory, all of it written back,
    // so that the GPU reads it where it is (Flush). By the thread that made the list. A dialog's line is some hundred
    // kilobytes of triangles, and copying them from this core's cache was 2 ms of the main thread's frame (run 176).
    void Seal();
    // The pictures of quads made on the step's thread, looked up on the main one (before the list is drawn)
    void ResolveQuads();
    // What the list covers whole (the binocucom's surround, the speakers' frames, the subtitle box: 40 % of the picture in a
    // radio talk) drawn before the scene, only into the depths, as near as can be: the scene's pixels behind it are not
    // worked out. The same corners as in the list, so exactly the same pixels. False: nothing worth it.
    bool DrawCover(int width, int height);
    // This list's memory given to lists drawn before, whose own the GPU is done with (after SwapList, for the one made next)
    void NextMemory() { static VTXLIST s_a[2]; static unsigned s_i = 0; m_atri.Swap(s_a[s_i++ & 1]); m_seal = 0; }
#endif
    // Draws the frame's 2D into the scene target (over what is there).
    void Flush(int width, int height);

    int ctri = 0, cline = 0, csprite = 0;

private:
    struct VTX { glm::vec2 pos; glm::vec4 rgba; float z; glm::vec2 uv{0.0f}; };
    struct QUAD { unsigned tex = 0; const SHD* pshd = nullptr; int mode = 0; bool fReplace = false; bool fMip = false; bool fAlphaTest = false; bool fOnce = false; size_t ibatch = 0; std::vector<VTX> av; };
    bool m_fBreakBatch = false;   // the next draw starts a new batch (after a quad)
    std::vector<QUAD> m_aquad;
    struct BATCH { int mode; size_t itri, ctri, iline, cline; };
    void CloseBatch();
    bool FlushPackets(int width, int height);   // (draw packets: the Vulkan renderer)
    void ExtendEdgeTriangle(VTX a, VTX b, VTX c);   // (the binocucom frames on wide pictures)
    void ExtendEdgeLine(VTX v);
    struct BAND { float span = -1.0f; VTX v{}; };
    BAND m_aband[2];                  // (fVrBandsObj: the top / bottom border's widest polygon)
    bool FClipTriangleToCanvas(const VTX& a, const VTX& b, const VTX& c);
    bool FClipLineToCanvas(VTX& a, VTX& b);
#ifdef __WIIU__
    // The frame's triangles in one array that keeps its memory. A text page is some hundred kilobytes of them, and writing
    // them a word at a time into lines first read from memory was a fifth of its frames: here the lines about to be filled
    // are claimed (dcbz) and written through the 64-bit registers.
    class VTXLIST
    {
        typedef double __attribute__((may_alias, aligned(4))) F64;
        typedef float __attribute__((may_alias)) F32;
        VTX* m_p = nullptr;
        size_t m_c = 0, m_cMax = 0;
        bool m_fClaim = false;
        static void Copy(VTX* d, const VTX* s)
        {
            static_assert(sizeof(VTX) == 36);
            const F64* a = reinterpret_cast<const F64*>(s);
            F64* b = reinterpret_cast<F64*>(d);
            const double v0 = a[0], v1 = a[1], v2 = a[2], v3 = a[3];
            const float v4 = reinterpret_cast<const F32*>(s)[8];
            b[0] = v0, b[1] = v1, b[2] = v2, b[3] = v3;
            reinterpret_cast<F32*>(d)[8] = v4;
        }
        void Grow(size_t cNeed)
        {
            const size_t cMax = std::max<size_t>(cNeed + cNeed / 2, 1024);
            VTX* p = static_cast<VTX*>(std::aligned_alloc(64, (cMax * sizeof(VTX) + 63) & ~size_t(63)));
            if (!p) std::abort();
            if (m_c) std::memcpy(static_cast<void*>(p), m_p, m_c * sizeof(VTX));
            std::free(m_p);
            m_p = p, m_cMax = cMax;
            const uintptr_t u = reinterpret_cast<uintptr_t>(p);
            m_fClaim = u >= 0x10000000u && u < 0x50000000u;   // (cached MEM2 only: fastmem.c)
        }
    public:
        VTXLIST() = default;
        VTXLIST(const VTXLIST&) = delete;
        VTXLIST& operator=(const VTXLIST&) = delete;
        ~VTXLIST() { std::free(m_p); }
        size_t size() const { return m_c; }
        bool empty() const { return !m_c; }
        void clear() { m_c = 0; }
        // Room for c more behind the list's own (not part of it)
        VTX* Tail(size_t c) { if (m_c + c > m_cMax) Grow(m_c + c); return m_p + m_c; }
        VTX* Memory() { return m_p; }
        bool FCached() const { return m_fClaim; }
        void Swap(VTXLIST& o) { std::swap(m_p, o.m_p), std::swap(m_c, o.m_c), std::swap(m_cMax, o.m_cMax), std::swap(m_fClaim, o.m_fClaim); }
        const VTX* data() const { return m_p; }
        VTX* begin() { return m_p; }
        VTX* end() { return m_p + m_c; }
        VTX& operator[](size_t i) { return m_p[i]; }
        const VTX& operator[](size_t i) const { return m_p[i]; }
        void push_back(const VTX& v)
        {
            const VTX t = v;   // (v may be one of the list's own)
            if (m_c == m_cMax) Grow(m_c + 1);
            Copy(m_p + m_c++, &t);
        }
        void insert(const VTX*, std::initializer_list<VTX> a) { for (const VTX& v : a) push_back(v); }
        // (none of the three in the list itself)
        void AddTri(const VTX& a, const VTX& b, const VTX& c)
        {
            if (m_c + 3 > m_cMax) Grow(m_c + 3);
            VTX* const p = m_p + m_c;
            if (m_fClaim)
            {
                // (the lines that begin in these 108 bytes; the last one may end past them, within the allocation, where
                // nothing is kept)
                const uintptr_t end = reinterpret_cast<uintptr_t>(p + 3);
                for (uintptr_t u = (reinterpret_cast<uintptr_t>(p) + 31) & ~uintptr_t(31); u < end; u += 32)
                    __asm__ volatile("dcbz 0,%0" : : "r"(u) : "memory");
            }
            Copy(p, &a), Copy(p + 1, &b), Copy(p + 2, &c);
            m_c += 3;
        }
        // A triangle of one colour and depth without a texture: only its corners are read, the rest stays in registers.
        void AddFlat(const float* a, const float* b, const float* c, const glm::vec4& rgba, float z)
        {
            if (m_c + 3 > m_cMax) Grow(m_c + 3);
            VTX* const p = m_p + m_c;
            const float ax = a[0], ay = a[1], bx = b[0], by = b[1], cx = c[0], cy = c[1];
            const float r = rgba.r, g = rgba.g, bl = rgba.b, al = rgba.a;
            if (m_fClaim)
            {
                const uintptr_t end = reinterpret_cast<uintptr_t>(p + 3);
                for (uintptr_t u = (reinterpret_cast<uintptr_t>(p) + 31) & ~uintptr_t(31); u < end; u += 32)
                    __asm__ volatile("dcbz 0,%0" : : "r"(u) : "memory");
            }
            F32* f = reinterpret_cast<F32*>(p);
            f[0] = ax, f[1] = ay, f[2] = r, f[3] = g, f[4] = bl, f[5] = al, f[6] = z, f[7] = 0.0f, f[8] = 0.0f;
            f[9] = bx, f[10] = by, f[11] = r, f[12] = g, f[13] = bl, f[14] = al, f[15] = z, f[16] = 0.0f, f[17] = 0.0f;
            f[18] = cx, f[19] = cy, f[20] = r, f[21] = g, f[22] = bl, f[23] = al, f[24] = z, f[25] = 0.0f, f[26] = 0.0f;
            m_c += 3;
        }
    };
    VTXLIST m_atri;
    std::vector<VTX> m_aline;
    void FindCover();
    static void MakeArray(unsigned& vao, unsigned& vbo);   // (a vertex array of VTX with a buffer of its own)
    std::vector<VTX> m_acover;   // (Seal: DrawCover's triangles)
    size_t m_seal = 0;   // (Seal: all corners, 0: not sealed)
    size_t CvtxAll() const { size_t c = m_atri.size() + m_aline.size(); for (const QUAD& q : m_aquad) c += q.av.size(); return c; }
#else
    std::vector<VTX> m_atri, m_aline;
#endif
    std::vector<BATCH> m_abatch;
    int m_mode = 0;
};

extern CHud g_hud;

// The kind-21 RPLs of a reference RAM (0x3B3980..: {21, z, packet A, chain B}) drawn natively: their matrices and
// colours from the packets, their geometry from the loaded screen objects (matched by object id, element index
// and polygon count). Returns the number of sprites drawn.
int CDrawHudFromRam(const std::string& ramPath, const std::vector<std::shared_ptr<SCREENOBJ>>& aso, std::string& log);
