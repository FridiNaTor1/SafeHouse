#pragma once
// Bentley's Hackpack: our native, load-ready form of the game's Havok data (install codec 7, "HKN1"). The installer
// (hp_hknative_build.h) converts every Havok file the runtime uses (HKAD animations, HKSD skeletons, HVKD physics) into
// flat little-endian tables laid out as the runtime reads them: no generic object tree, no class or member lookups, no
// strings searched. The runtime (Bentley-Release world/anim.cpp, physics/bphys_native.cpp) reads them in place.
//
// Layout (Bentley-Release/notes/FORMATS.md "Native Havok (codec 7)"): a 64-byte header, the sections (animation,
// skeleton, physics records; each optional), the string pool, then the TAIL: what rebuilding the original file needs
// (the codec-6 little-endian packfile or the tagfile as it is) with the byte ranges the sections hold verbatim cut out
// (the spline stream: the bulk of an animation). Rebuild = splice the ranges back, then decode the tail's codec.
//
// Animations keep the game's spline compression: the `data` stream is stored verbatim and a per-block table of track
// parts (16-bit / 8-bit quantised vectors, THREECOMP40 / 48 / 24 rotations, float tracks) gives each part's knots,
// parameters and control points, so the sampler jumps straight to the (degree + 1) control points it needs and
// decodes only those (as the game's hkaSplineCompressedAnimation sampler does). The decoders are hp_anim.h's
// (SplineReader::quat / bits): the samples are bit-identical to hk::SplineAnimation's.
#include <cstring>
#include <optional>

#include "hp_anim.h"

namespace hp::hkn {

inline constexpr uint32_t kVersion = 1;

#if defined(_MSC_VER)
#define HKN_INLINE __forceinline
#define HKN_NOINLINE __declspec(noinline)
#else
#define HKN_INLINE inline __attribute__((always_inline))
#define HKN_NOINLINE __attribute__((noinline))
#endif
inline constexpr char kMagic[4] = {'H', 'K', 'N', '1'};

// FNV-1a over the bytes (bone / track names; case-sensitive, as the runtime compares them)
inline uint32_t nameHash(std::string_view s) {
    uint32_t h = 2166136261u;
    for (unsigned char c : s) h = (h ^ c) * 16777619u;
    return h;
}

template <class T>
inline T rd(const uint8_t* p) {
    T v;
    std::memcpy(&v, p, sizeof(T));
    return v;
}

// ---------------------------------------------------------------- the container
struct Header {               // 64 bytes at the blob's start
    char magic[4];            // "HKN1"
    uint32_t version;         // 1
    uint32_t nativeSize;      // the native part (header, sections, strings); the tail starts here (16-aligned)
    uint32_t anim, skel, phys;  // section offsets (0 = none)
    uint32_t strings, stringsSize;
    uint32_t tailCodec;       // the install codec of the tail: 0 raw (tagfile), 6 little-endian packfile
    uint32_t tailSize;        // the stored tail (ranges cut out)
    uint32_t splices, splicesOffset;  // Splice[splices]: ranges of the tail's full form held in the sections
    uint32_t originalSize;    // the original file's size
    uint32_t reserved[3];
};
static_assert(sizeof(Header) == 64);
struct Splice {
    uint32_t at;     // position in the tail's full form
    uint32_t from;   // blob offset of the bytes
    uint32_t size;
};

inline bool isNative(const uint8_t* p, size_t n) { return n >= sizeof(Header) && std::memcmp(p, kMagic, 4) == 0; }
// the header, checked (version, sizes); nullopt when the blob is not a valid native blob
inline std::optional<Header> header(const uint8_t* p, size_t n) {
    if (!isNative(p, n)) return std::nullopt;
    Header h = rd<Header>(p);
    if (h.version != kVersion || h.nativeSize > n || uint64_t(h.nativeSize) + h.tailSize > n || uint64_t(h.strings) + h.stringsSize > h.nativeSize ||
        uint64_t(h.splicesOffset) + uint64_t(h.splices) * sizeof(Splice) > h.nativeSize)
        return std::nullopt;
    return h;
}
inline const char* str(const uint8_t* blob, const Header& h, uint32_t o) {
    return o < h.stringsSize ? reinterpret_cast<const char*>(blob + h.strings + o) : "";
}

// ---------------------------------------------------------------- animation (hkaAnimationBinding + its
// hkaSplineCompressedAnimation + hkaDefaultAnimatedReferenceFrame)
// The spline stream is kept as it is; the table gives each block's start and, per block, where each part's data starts
// (relative to the block: u16, or u32 with AnimWideOffsets): per transform track position, rotation, scale, then the
// float tracks. A splined part's offset is its header (u16 numItems, u8 degree, the knots); a static part's, its
// values; an identity part has none. The quantisation and component masks are the block's own (its first 4 bytes per
// track, then 1 byte per float track); the rest of a part's layout follows from them (FORMATS.md). Static rotations
// are kept decoded (a pool of float quaternions, de-duplicated; the part's offset is the pool index): the quantised
// ones stay in the stream for the rebuild.
enum AnimFlags : uint32_t { AnimBigEndian = 1, AnimWideOffsets = 2 };
inline constexpr uint32_t kBlockNoFloats = 0x80000000u;   // in a block start: the block has no float data (floats 0)
struct AnimHeader {           // at Header::anim
    float duration, blockDuration, frameDuration;
    uint32_t numFrames, maxFramesPerBlock, numTracks, numFloatTracks, numBlocks;
    uint32_t flags;           // AnimFlags
    uint32_t maskSize;        // maskAndQuantizationSize: where a block's track data starts
    uint32_t blocks;          // u32[numBlocks]: the block's start in the stream (| kBlockNoFloats)
    uint32_t parts;           // u16 / u32 [numBlocks][numTracks * 3 + numFloatTracks]: part offsets in the block
    uint32_t data, dataSize;  // the spline stream, verbatim
    uint32_t bindings, bindingCount;      // int32 transformTrackToBoneIndices
    uint32_t trackNames, trackNameCount;  // TrackName[]: the annotation tracks' names (prefix "c:b:sk:" stripped)
    uint32_t motion, motionCount;         // float[4] (x y z, yaw) extracted motion samples
    uint32_t skeletonName;                // string: the binding's originalSkeletonName
    uint32_t staticRotations, staticRotationCount;   // float[4]: the static rotations, decoded (a static rotation
                                                     // part's offset is its index here)
    uint32_t reserved[1];
};
static_assert(sizeof(AnimHeader) == 96);
struct TrackName {
    uint32_t hash;  // nameHash
    uint32_t name;  // string
};

// the game's quaternion decoders on raw bytes (hp_anim.h SplineReader::quat, the same arithmetic: 0x88ce40 THREECOMP48,
// 0x88d1c0 THREECOMP40, 0x88d000 THREECOMP24, 0x88c250 FLOAT)
template <bool BE>
inline uint16_t rd16(const uint8_t* p) {
    return BE ? uint16_t(p[0] << 8 | p[1]) : uint16_t(p[1] << 8 | p[0]);
}
template <bool BE>
inline float rdf(const uint8_t* p) {
    const uint32_t v = BE ? be32(p) : le32(p);
    float f;
    std::memcpy(&f, &v, 4);
    return f;
}
template <bool BE>
inline std::array<float, 4> quat(int q, const uint8_t* d) {
    switch (q) {
        case 2: {
            const uint16_t x = rd16<BE>(d), y = rd16<BE>(d + 2), z = rd16<BE>(d + 4);
            const int big = (x >> 15) | ((y >> 14) & 2);
            const float scale = 1.0f / (std::sqrt(2.0f) * 16383.0f);
            const float a = float(int(x & 0x7FFF) - 0x3FFF) * scale, b = float(int(y & 0x7FFF) - 0x3FFF) * scale,
                        c = float(int(z & 0x7FFF) - 0x3FFF) * scale;
            std::array<float, 4> v{};
            int k = 0;
            const float in[3] = {a, b, c};
            for (int i = 0; i < 4; ++i)
                if (i != big) v[size_t(i)] = in[k++];
            float w = std::sqrt(std::max(0.0f, 1.0f - (a * a + b * b + c * c)));
            if (z & 0x8000) w = -w;
            v[size_t(big)] = w;
            return v;
        }
        case 1: {
            uint64_t v = 0;
            for (int i = 0; i < 5; ++i) v |= uint64_t(d[i]) << (8 * i);
            const float scale = 1.0f / (std::sqrt(2.0f) * 2047.0f);
            const float in[3] = {float(int(v & 0xFFF) - 2047) * scale, float(int((v >> 12) & 0xFFF) - 2047) * scale,
                                 float(int((v >> 24) & 0xFFF) - 2047) * scale};
            const int big = int((v >> 36) & 3);
            std::array<float, 4> out{};
            int k = 0;
            for (int i = 0; i < 4; ++i)
                if (i != big) out[size_t(i)] = in[k++];
            float w = std::sqrt(std::max(0.0f, 1.0f - (in[0] * in[0] + in[1] * in[1] + in[2] * in[2])));
            if ((v >> 38) & 1) w = -w;
            out[size_t(big)] = w;
            return out;
        }
        case 3: {
            const uint8_t b0 = d[0], b1 = d[1], b2 = d[2];
            const int big = (b0 >> 7) | ((b1 >> 6) & 2);
            const float scale = 1.0f / (std::sqrt(2.0f) * 63.0f);
            const float in[3] = {float(int(b0 & 0x7F) - 0x3F) * scale, float(int(b1 & 0x7F) - 0x3F) * scale, float(int(b2 & 0x7F) - 0x3F) * scale};
            std::array<float, 4> out{};
            int k = 0;
            for (int i = 0; i < 4; ++i)
                if (i != big) out[size_t(i)] = in[k++];
            float w = std::sqrt(std::max(0.0f, 1.0f - (in[0] * in[0] + in[1] * in[1] + in[2] * in[2])));
            if (b2 & 0x80) w = -w;
            out[size_t(big)] = w;
            return out;
        }
        case 5: return {rdf<BE>(d), rdf<BE>(d + 4), rdf<BE>(d + 8), rdf<BE>(d + 12)};
        default: return {0, 0, 0, 1};   // (never: the installer converts only the kinds above)
    }
}

// the sampler over a native animation that lives in `raw` at `base` (the runtime: the level's cooked bytes)
struct AnimView {
    const Bytes* raw = nullptr;
    size_t base = 0;
    AnimHeader h{};

    static std::optional<AnimView> open(const Bytes& raw, size_t base, size_t size) {
        if (base > raw.size() || size > raw.size() - base) return std::nullopt;
        const auto hd = header(raw.data() + base, size);
        if (!hd || !hd->anim || uint64_t(hd->anim) + sizeof(AnimHeader) > hd->nativeSize) return std::nullopt;
        AnimView v;
        v.raw = &raw, v.base = base;
        v.h = rd<AnimHeader>(raw.data() + base + hd->anim);
        const uint64_t partsEnd = uint64_t(v.h.parts) + uint64_t(v.h.numBlocks) * v.partsPerBlock() * v.offsetSize();
        if (partsEnd > hd->nativeSize || uint64_t(v.h.blocks) + uint64_t(v.h.numBlocks) * 4 > hd->nativeSize ||
            uint64_t(v.h.data) + v.h.dataSize > hd->nativeSize || uint64_t(v.h.bindings) + uint64_t(v.h.bindingCount) * 4 > hd->nativeSize ||
            uint64_t(v.h.trackNames) + uint64_t(v.h.trackNameCount) * 8 > hd->nativeSize ||
            uint64_t(v.h.motion) + uint64_t(v.h.motionCount) * 16 > hd->nativeSize ||
            uint64_t(v.h.staticRotations) + uint64_t(v.h.staticRotationCount) * 16 > hd->nativeSize)
            return std::nullopt;
        return v;
    }
    size_t partsPerBlock() const { return size_t(h.numTracks) * 3 + h.numFloatTracks; }
    size_t offsetSize() const { return (h.flags & AnimWideOffsets) ? 4 : 2; }

    // B-spline basis (Cox-de Boor; the same arithmetic as hk::SplineAnimation::evaluate): the knot span and the
    // degree + 1 weights of the control points span - degree .. span; -1 when the spline is a single point
    static int basis(const uint8_t* knots, int n, int p, float u, float N[5]) {
        if (n <= 0 || p <= 0) return -1;
        int span;
        if (u >= float(knots[n + 1])) span = n;
        else if (u <= float(knots[p])) span = p;
        else {
            span = p;
            while (span < n && !(u < float(knots[span + 1]))) ++span;
        }
        float left[5]{}, right[5]{};
        N[0] = 1;
        for (int j = 1; j <= p; ++j) {
            left[j] = u - float(knots[span + 1 - j]);
            right[j] = float(knots[span + j]) - u;
            float saved = 0;
            for (int r = 0; r < j; ++r) {
                const float den = right[r + 1] + left[j - r];
                const float tmp = den != 0 ? N[r] / den : 0;
                N[r] = saved + right[r + 1] * tmp;
                saved = left[j - r] * tmp;
            }
            N[j] = saved;
        }
        return span;
    }
    // (a: 1, 2 or 4; relative to the block's start, as hk::SplineReader::align)
    static size_t alignUp(size_t o, size_t a, size_t blockStart) { return blockStart + ((o - blockStart + a - 1) & ~(a - 1)); }

    // a vector part (position: default 0, scale: default 1); `b` the block's start, `o` the part's
    template <bool BE>
    HKN_INLINE std::array<float, 4> vec(const uint8_t* d, size_t b, size_t o, int quant, uint8_t type, float def, float u) const {
        if (type & 0xF0) return vecSpline<BE>(d, b, o, quant, type, def, u);
        std::array<float, 4> value{def, def, def, 0};
        if (type & 1) value[0] = rdf<BE>(d + o), o += 4;
        if (type & 2) value[1] = rdf<BE>(d + o), o += 4;
        if (type & 4) value[2] = rdf<BE>(d + o);
        return value;
    }
    template <bool BE>
    HKN_NOINLINE std::array<float, 4> vecSpline(const uint8_t* d, size_t b, size_t o, int quant, uint8_t type, float def, float u) const {
        std::array<float, 4> value{def, def, def, 0};
        const int n = rd16<BE>(d + o), deg = d[o + 2];
        const uint8_t* knots = d + o + 3;
        size_t v = alignUp(o + 3 + size_t(n) + size_t(deg) + 2, 4, b);
        float lo[3]{}, hi[3]{};
        int splined[3], ns = 0;
        for (int c = 0; c < 3; ++c) {
            if (type & (0x10 << c)) lo[c] = rdf<BE>(d + v), hi[c] = rdf<BE>(d + v + 4), v += 8, splined[ns++] = c;
            else if (type & (1 << c)) value[size_t(c)] = rdf<BE>(d + v), v += 4;
        }
        const size_t stride = size_t(ns) * (quant ? 2 : 1);
        const uint8_t* pts = d + v;
        float N[5]{1, 0, 0, 0, 0};
        const int span = basis(knots, n, deg, u, N);
        // the (up to 4) control points the span needs, dequantised in one go (fixed-size loops: vector divides,
        // the same IEEE results as hk::SplineReader::bits one by one)
        const int first = span < 0 ? 0 : span - deg, count = span < 0 ? 1 : deg + 1;
        float q[4][3]{}, scale[3], base[3], mul[3];
        const float maxv = quant ? 65535.0f : 255.0f;
        for (int c = 0; c < 3; ++c) scale[c] = hi[c] - lo[c], base[c] = lo[c], mul[c] = 0;
        for (int k = 0; k < ns; ++k) mul[splined[k]] = 1;
        for (int j = 0; j < count && j < 4; ++j) {
            const uint8_t* pq = pts + size_t(first + j) * stride;
            for (int k = 0; k < ns; ++k) q[j][splined[k]] = float(quant ? rd16<BE>(pq + 2 * k) : pq[k]);
        }
        float P[4][3];
        for (int j = 0; j < 4; ++j)
            for (int c = 0; c < 3; ++c) {
                const float x = base[c] + scale[c] * q[j][c] / maxv;
                P[j][c] = mul[c] != 0 ? x : value[size_t(c)];
            }
        if (span < 0) return {P[0][0], P[0][1], P[0][2], 0};
        std::array<float, 4> out{};
        for (int j = 0; j <= deg; ++j)
            for (int c = 0; c < 3; ++c) out[size_t(c)] += N[j] * P[j][c];
        return out;
    }
    template <bool BE>
    HKN_INLINE std::array<float, 4> rot(const uint8_t* d, size_t b, size_t o, int q, uint8_t type, float u) const {
        if (type & 0xF0) return rotSpline<BE>(d, b, b + o, q, u);
        if (!(type & 0x0F)) return {0, 0, 0, 1};
        return rd<std::array<float, 4>>(raw->data() + base + h.staticRotations + o * 16);
    }
    template <bool BE>
    HKN_NOINLINE std::array<float, 4> rotSpline(const uint8_t* d, size_t b, size_t o, int q, float u) const {
        static const size_t sizes[6] = {4, 5, 6, 3, 2, 16}, aligns[6] = {4, 1, 2, 1, 2, 4};
        const int n = rd16<BE>(d + o), deg = d[o + 2];
        const uint8_t* knots = d + o + 3;
        const size_t stride = q < 6 ? sizes[q] : 0;
        const uint8_t* pts = d + alignUp(o + 3 + size_t(n) + size_t(deg) + 2, q < 6 ? aligns[q] : 1, b);
        float N[5]{1, 0, 0, 0, 0};
        const int span = basis(knots, n, deg, u, N);
        if (span < 0) return quat<BE>(q, pts);
        std::array<float, 4> P[4];
        quats<BE>(q, pts + size_t(span - deg) * stride, stride, deg + 1, P);
        std::array<float, 4> out{};
        for (int j = 0; j <= deg; ++j)
            for (int c = 0; c < 4; ++c) out[size_t(c)] += N[j] * P[j][size_t(c)];
        return out;
    }
    // up to 4 consecutive quaternions (quat() for each, with the square roots in one fixed-size loop: the same IEEE
    // results, vectorised)
    template <bool BE>
    static void quats(int q, const uint8_t* d, size_t stride, int count, std::array<float, 4>* out) {
        if (q != 1 && q != 2 && q != 3) {
            for (int j = 0; j < count; ++j) out[j] = quat<BE>(q, d + size_t(j) * stride);
            return;
        }
        float in[3][4]{}, sum[4], w[4];
        int big[4]{}, neg[4]{};
        for (int j = 0; j < count && j < 4; ++j) {
            const uint8_t* p = d + size_t(j) * stride;
            if (q == 1) {
                uint64_t v = 0;
                for (int i = 0; i < 5; ++i) v |= uint64_t(p[i]) << (8 * i);
                const float scale = 1.0f / (std::sqrt(2.0f) * 2047.0f);
                in[0][j] = float(int(v & 0xFFF) - 2047) * scale, in[1][j] = float(int((v >> 12) & 0xFFF) - 2047) * scale,
                in[2][j] = float(int((v >> 24) & 0xFFF) - 2047) * scale;
                big[j] = int((v >> 36) & 3), neg[j] = int((v >> 38) & 1);
            } else if (q == 2) {
                const uint16_t x = rd16<BE>(p), y = rd16<BE>(p + 2), z = rd16<BE>(p + 4);
                const float scale = 1.0f / (std::sqrt(2.0f) * 16383.0f);
                in[0][j] = float(int(x & 0x7FFF) - 0x3FFF) * scale, in[1][j] = float(int(y & 0x7FFF) - 0x3FFF) * scale,
                in[2][j] = float(int(z & 0x7FFF) - 0x3FFF) * scale;
                big[j] = (x >> 15) | ((y >> 14) & 2), neg[j] = (z & 0x8000) != 0;
            } else {
                const float scale = 1.0f / (std::sqrt(2.0f) * 63.0f);
                in[0][j] = float(int(p[0] & 0x7F) - 0x3F) * scale, in[1][j] = float(int(p[1] & 0x7F) - 0x3F) * scale,
                in[2][j] = float(int(p[2] & 0x7F) - 0x3F) * scale;
                big[j] = (p[0] >> 7) | ((p[1] >> 6) & 2), neg[j] = (p[2] & 0x80) != 0;
            }
        }
        for (int j = 0; j < 4; ++j) sum[j] = std::max(0.0f, 1.0f - (in[0][j] * in[0][j] + in[1][j] * in[1][j] + in[2][j] * in[2][j]));
        for (int j = 0; j < 4; ++j) w[j] = std::sqrt(sum[j]);
        for (int j = 0; j < count && j < 4; ++j) {
            int k = 0;
            for (int i = 0; i < 4; ++i)
                if (i != big[j]) out[j][size_t(i)] = in[k++][j];
            out[j][size_t(big[j])] = neg[j] ? -w[j] : w[j];
        }
    }
    template <bool BE>
    float scalar(const uint8_t* d, size_t b, size_t o, uint8_t type, float u) const {
        if (!(type & 0xF0)) return (type & 0x0F) ? rdf<BE>(d + o) : 0.0f;
        const int quant = (type & 2) ? 1 : 0;
        const int n = rd16<BE>(d + o), deg = d[o + 2];
        const uint8_t* knots = d + o + 3;
        const size_t v = alignUp(o + 3 + size_t(n) + size_t(deg) + 2, 4, b);
        const float lo = rdf<BE>(d + v), hi = rdf<BE>(d + v + 4);
        const uint8_t* pts = d + v + 8;
        auto point = [&](int i) {
            return quant ? hk::SplineReader::bits(rd16<BE>(pts + 2 * size_t(i)), 16, lo, hi) : hk::SplineReader::bits(pts[i], 8, lo, hi);
        };
        float N[5]{1, 0, 0, 0, 0};
        const int span = basis(knots, n, deg, u, N);
        if (span < 0) return point(0);
        float out = 0;
        for (int j = 0; j <= deg; ++j) out += N[j] * point(span - deg + j);
        return out;
    }
    // the tracks' local transforms at a time and the float tracks (hk::SplineAnimation::sample)
    void sample(float time, std::vector<hk::Qs>& out, std::vector<float>* floatsOut = nullptr) const {
        if (h.flags & AnimBigEndian) sampleAs<true>(time, out, floatsOut);
        else sampleAs<false>(time, out, floatsOut);
    }
    template <bool BE>
    void sampleAs(float time, std::vector<hk::Qs>& out, std::vector<float>* floatsOut) const {
        out.resize(h.numTracks);
        if (!h.numBlocks) {
            std::fill(out.begin(), out.end(), hk::Qs{});
            return;
        }
        const float frame = h.duration > 0 ? time / h.duration * float(int(h.numFrames) - 1) : 0.0f;
        const int per = std::max(1, int(h.maxFramesPerBlock) - 1);
        const int blk = std::clamp(int(frame) / per, 0, int(h.numBlocks) - 1);
        const float u = std::clamp(frame - float(blk * per), 0.0f, float(per));
        const uint8_t* blob = raw->data() + base;
        const uint8_t* d = blob + h.data;
        const uint32_t bw = rd<uint32_t>(blob + h.blocks + size_t(blk) * 4);
        const size_t b = bw & ~kBlockNoFloats;
        const uint8_t* offs = blob + h.parts + size_t(blk) * partsPerBlock() * offsetSize();
        const bool wide = (h.flags & AnimWideOffsets) != 0;
        auto rel = [&](size_t i) -> size_t { return wide ? rd<uint32_t>(offs + i * 4) : rd<uint16_t>(offs + i * 2); };
        auto off = [&](size_t i) { return b + rel(i); };
        const uint8_t* masks = d + b;
        for (size_t i = 0; i < out.size(); ++i) {
            const uint8_t* m = masks + i * 4;
            const auto p = vec<BE>(d, b, off(i * 3), m[0] & 3, m[1], 0.0f, u);
            auto q = rot<BE>(d, b, rel(i * 3 + 1), (m[0] >> 2) & 0xF, m[2], u);   // (relative: static = a pool index)
            const auto s = vec<BE>(d, b, off(i * 3 + 2), (m[0] >> 6) & 3, m[3], 1.0f, u);
            const float len = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
            if (len > 0)
                for (auto& c : q) c /= len;
            out[i].t = {p[0], p[1], p[2]};
            out[i].r = q;
            out[i].s = {s[0], s[1], s[2]};
        }
        if (floatsOut) {
            floatsOut->assign(h.numFloatTracks, 0.0f);
            if (!(bw & kBlockNoFloats))
                for (size_t f = 0; f < floatsOut->size(); ++f)
                    (*floatsOut)[f] = scalar<BE>(d, b, off(size_t(h.numTracks) * 3 + f), masks[size_t(h.numTracks) * 4 + f], u);
        }
    }
    // the bytes this animation's table and stream take (in the level's cooked bytes)
    size_t bytes() const {
        return sizeof(AnimHeader) + size_t(h.numBlocks) * (4 + partsPerBlock() * offsetSize()) + h.dataSize + size_t(h.staticRotationCount) * 16;
    }
};

// ---------------------------------------------------------------- skeleton (hkaSkeleton)
struct SkelHeader {           // at Header::skel
    uint32_t name;            // string
    uint32_t boneCount;
    uint32_t bones;           // TrackName[boneCount] (hash, name)
    uint32_t parents;         // int16[boneCount] (padded to 4)
    uint32_t reference;       // float[boneCount][10]: translation xyz, rotation xyzw, scale xyz
    uint32_t referenceFloats, referenceFloatCount;
    uint32_t floatSlots, floatSlotCount;  // string offsets
    uint32_t reserved[3];
};
static_assert(sizeof(SkelHeader) == 48);

// the skeleton as the runtime uses it (hk::Skeleton) and its bones' name hashes
inline std::optional<hk::Skeleton> readSkeleton(const uint8_t* blob, size_t size, std::vector<uint32_t>* boneHashes = nullptr) {
    const auto hd = header(blob, size);
    if (!hd || !hd->skel || uint64_t(hd->skel) + sizeof(SkelHeader) > hd->nativeSize) return std::nullopt;
    const SkelHeader s = rd<SkelHeader>(blob + hd->skel);
    const uint64_t n = s.boneCount;
    if (uint64_t(s.bones) + n * 8 > hd->nativeSize || uint64_t(s.parents) + n * 2 > hd->nativeSize || uint64_t(s.reference) + n * 40 > hd->nativeSize ||
        uint64_t(s.referenceFloats) + uint64_t(s.referenceFloatCount) * 4 > hd->nativeSize ||
        uint64_t(s.floatSlots) + uint64_t(s.floatSlotCount) * 4 > hd->nativeSize)
        return std::nullopt;
    hk::Skeleton k;
    k.name = str(blob, *hd, s.name);
    k.bones.resize(n), k.parents.resize(n), k.reference.resize(n);
    if (boneHashes) boneHashes->resize(n);
    for (size_t i = 0; i < n; ++i) {
        const TrackName b = rd<TrackName>(blob + s.bones + i * 8);
        k.bones[i] = str(blob, *hd, b.name);
        if (boneHashes) (*boneHashes)[i] = b.hash;
        k.parents[i] = rd<int16_t>(blob + s.parents + i * 2);
        const uint8_t* q = blob + s.reference + i * 40;
        std::memcpy(k.reference[i].t.data(), q, 12);
        std::memcpy(k.reference[i].r.data(), q + 12, 16);
        std::memcpy(k.reference[i].s.data(), q + 28, 12);
    }
    k.referenceFloats.resize(s.referenceFloatCount);
    if (s.referenceFloatCount) std::memcpy(k.referenceFloats.data(), blob + s.referenceFloats, size_t(s.referenceFloatCount) * 4);
    for (uint32_t i = 0; i < s.floatSlotCount; ++i) k.floatSlots.push_back(str(blob, *hd, rd<uint32_t>(blob + s.floatSlots + i * 4)));
    return k;
}

// ---------------------------------------------------------------- physics records (hkpPhysicsData)
// The values bphys's converter reads, as the data has them (resolved: which index array, which stride, the defaults
// of absent members), so the conversion itself (Bentley-Release/physics/bphys_native.cpp) is one code path for both
// the native blobs and the generic reader (dev tools).
struct PhysDataRec {          // one hkpPhysicsData
    uint32_t hasWorld;
    float gravity[3];
    float collisionTolerance, solverTau, solverDamp;
    int32_t solverIterations, solverMicrosteps;
    float contactRestingVelocity;
    int32_t enableDeactivation, simulationType;
    uint32_t systemFirst, systemCount;
};
struct PhysSystemRec {
    uint32_t name;            // string
    uint32_t bodyFirst, bodyCount;
};
enum BodyFlags : uint32_t { BodyMotion = 1, BodyMotionState = 2, BodyTransform = 4, BodySwept = 8, BodyInertia = 16, BodyMaterial = 32, BodyBroadPhase = 64, BodyCollidable = 128 };
struct PhysBodyRec {
    uint32_t name;            // string
    int32_t shape;            // shape record, -1 none
    uint32_t flags;           // BodyFlags: which structs / members the data has
    int32_t motionType, quality;
    uint32_t transformCount;  // floats of motionState.transform (16 when present)
    float transform[16];
    float centerOfMassLocal[3];
    float linearDamping, angularDamping;
    int32_t maxLinearVelocity, maxAngularVelocity, deactivationClass;  // as stored (packed)
    float inertiaAndMassInv[4];
    float linearVelocity[3], angularVelocity[3];
    float gravityFactor;
    float friction, restitution, rollingFrictionMultiplier;
    int32_t responseType;
    uint32_t collisionFilterInfo;
    float allowedPenetrationDepth;
};
enum ShapeKind : uint32_t {
    ShapeNone, ShapeSphere, ShapeBox, ShapeCapsule, ShapeCylinder, ShapeConvexVertices, ShapeConvexTranslate, ShapeConvexTransform, ShapeMopp,
    ShapeMesh, ShapeUnsupported
};
struct PhysShapeRec {
    uint32_t kind;            // ShapeKind
    uint32_t className;       // string (unsupported shapes: for the error)
    float radius;
    int32_t child;            // translate / transform / MOPP: the child shape record, -1 none
    float a[3], b[3];         // box half extents (a); capsule / cylinder vertexA (a), vertexB (b); translate: translation (a)
    float cylRadius;
    uint32_t transformCount;  // convex transform: 12 when the data has its qs transform
    float transform[12];
    uint32_t points, pointCount;   // convex vertices: float[3] each (the f32 pool)
    uint32_t planes, planeCount;   // convex vertices: plane equation floats (the f32 pool)
    uint32_t subparts, subpartCount;   // mesh: PhysSubpartRec
    float triangleRadius;
    int32_t weldingType;
    uint32_t hasWeldingInfo, weldingInfo, weldingInfoCount;   // u32 pool (u16 values)
    uint32_t hasShapeSubparts;
};
struct PhysSubpartRec {
    uint32_t transformCount;  // 12 when present
    float transform[12];
    uint32_t vertices, vertexFloats;        // f32 pool: the vector4 vertices (4 floats each)
    uint32_t materials, materialCount;      // PhysMaterialRec
    uint32_t materialIndices, materialIndexCount;  // u32 pool
    uint32_t indices, indexCount;           // u32 pool
    int32_t per;                            // indices per triangle (from indexStriding)
    int32_t flip;
    uint32_t pad;
    int64_t numTriangleShapes;
};
struct PhysMaterialRec {
    float friction, restitution;
    uint32_t filterInfo;
};

struct PhysRecords {
    std::vector<PhysDataRec> data;
    std::vector<PhysSystemRec> systems;
    std::vector<PhysBodyRec> bodies;
    std::vector<PhysShapeRec> shapes;
    std::vector<PhysSubpartRec> subparts;
    std::vector<PhysMaterialRec> materials;
    std::vector<float> f32;
    std::vector<uint32_t> u32;
    std::string strings;      // NUL-terminated
    const char* s(uint32_t o) const { return o < strings.size() ? strings.c_str() + o : ""; }
    uint32_t addString(const std::string& v) {
        const uint32_t o = uint32_t(strings.size());
        strings += v;
        strings += '\0';
        return o;
    }
};
struct PhysHeader {           // at Header::phys: counts and offsets of the arrays (each 4-aligned)
    uint32_t data, dataCount, systems, systemCount, bodies, bodyCount, shapes, shapeCount, subparts, subpartCount, materials, materialCount, f32,
        f32Count, u32, u32Count;
};
static_assert(sizeof(PhysHeader) == 64);

namespace detail {
template <class T>
bool copyArray(const uint8_t* blob, uint32_t nativeSize, uint32_t off, uint32_t count, std::vector<T>& out) {
    if (uint64_t(off) + uint64_t(count) * sizeof(T) > nativeSize) return false;
    out.resize(count);
    if (count) std::memcpy(out.data(), blob + off, size_t(count) * sizeof(T));
    return true;
}
}  // namespace detail

// the physics records of a native blob (one copy of each table; no parsing)
inline std::optional<PhysRecords> readPhysics(const uint8_t* blob, size_t size) {
    const auto hd = header(blob, size);
    if (!hd || !hd->phys || uint64_t(hd->phys) + sizeof(PhysHeader) > hd->nativeSize) return std::nullopt;
    const PhysHeader p = rd<PhysHeader>(blob + hd->phys);
    PhysRecords r;
    using detail::copyArray;
    const uint32_t n = hd->nativeSize;
    if (!copyArray(blob, n, p.data, p.dataCount, r.data) || !copyArray(blob, n, p.systems, p.systemCount, r.systems) ||
        !copyArray(blob, n, p.bodies, p.bodyCount, r.bodies) || !copyArray(blob, n, p.shapes, p.shapeCount, r.shapes) ||
        !copyArray(blob, n, p.subparts, p.subpartCount, r.subparts) || !copyArray(blob, n, p.materials, p.materialCount, r.materials) ||
        !copyArray(blob, n, p.f32, p.f32Count, r.f32) || !copyArray(blob, n, p.u32, p.u32Count, r.u32))
        return std::nullopt;
    r.strings.assign(reinterpret_cast<const char*>(blob + hd->strings), hd->stringsSize);
    return r;
}

// ---------------------------------------------------------------- rebuilding the original (the install's decode)
// the tail's full form (the codec-6 packfile / the tagfile) and its codec; the caller decodes it
inline Bytes tailForm(const Bytes& blob, uint32_t* codec) {
    const auto hd = header(blob.data(), blob.size());
    if (!hd) throw std::runtime_error("HKN1: damaged native Havok blob");
    *codec = hd->tailCodec;
    Bytes out;
    uint64_t total = hd->tailSize;
    std::vector<Splice> sp(hd->splices);
    for (uint32_t i = 0; i < hd->splices; ++i) {
        sp[i] = rd<Splice>(blob.data() + hd->splicesOffset + i * sizeof(Splice));
        if (uint64_t(sp[i].from) + sp[i].size > hd->nativeSize) throw std::runtime_error("HKN1: damaged splice");
        total += sp[i].size;
    }
    out.reserve(size_t(total));
    const uint8_t* tail = blob.data() + hd->nativeSize;
    size_t t = 0;   // read position in the stored tail
    for (const Splice& s : sp) {
        const size_t take = s.at - out.size();
        if (s.at < out.size() || t + take > hd->tailSize) throw std::runtime_error("HKN1: damaged splice order");
        out.insert(out.end(), tail + t, tail + t + take);
        t += take;
        out.insert(out.end(), blob.data() + s.from, blob.data() + s.from + s.size);
    }
    out.insert(out.end(), tail + t, tail + hd->tailSize);
    return out;
}

}  // namespace hp::hkn
