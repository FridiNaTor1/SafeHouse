#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <map>
#include <stdexcept>

#include "havok_animation.h"
#include "hkx.h"

namespace hp::hk {

inline Qs qsFromFloats(const float* f) {  // hkQsTransform: translation(4) rotation(4) scale(4)
    Qs q;
    q.t = {f[0], f[1], f[2]};
    q.r = {f[4], f[5], f[6], f[7]};
    q.s = {f[8], f[9], f[10]};
    return q;
}

inline Skeleton readSkeleton(const Object& o) {
    Skeleton s;
    s.name = o.s("name");
    if (const Value* p = o.get("parentIndices"); p && p->k == Value::Ints)
        for (auto v : p->ints) s.parents.push_back(int(v));
    if (const Value* b = o.get("bones"))
        for (const auto& e : b->a) s.bones.push_back(e.st ? e.st->s("name") : std::string());
    if (const Value* r = o.get("referencePose"); r && r->k == Value::Reals && r->width == 12)
        for (size_t i = 0; i < r->size(); ++i) s.reference.push_back(qsFromFloats(&r->f[i * 12]));
    if (const auto* f = o.vec("referenceFloats")) s.referenceFloats = *f;
    if (const Value* f = o.get("floatSlots"))
        for (const auto& e : f->a) s.floatSlots.push_back(e.s);
    s.parents.resize(s.bones.size(), -1);
    s.reference.resize(s.bones.size());
    return s;
}

// ---------------------------------------------------------------- spline-compressed animation
// Per block (data + blockOffsets[b]): one 4-byte mask per transform track (quantization: bits 0-1 position
// 0 = 8 / 1 = 16 bits, bits 2-5 rotation 0 POLAR32 / 1 THREECOMP40 / 2 THREECOMP48 / 3 THREECOMP24 / 4 STRAIGHT16 /
// 5 UNCOMPRESSED, bits 6-7 scale; then position, rotation and scale types: bits 0-3 static x y z (w), bits 4-7
// spline x y z (w)), one byte per float track; the track data starts at maskAndQuantizationSize. Per track:
// position, rotation, scale. A splined vector: u16 numItems, u8 degree, numItems + degree + 2 u8 knots (frames),
// align 4, per component: spline -> f32 min, f32 max; static -> f32 value; then numItems + 1 control points
// (one quantized value per splined component), align 4. A static vector: the static components' f32 values. A
// splined rotation: u16 numItems, u8 degree, knots, aligned to the quantization, numItems + 1 quaternions; a
// static rotation: one quaternion; align 4 after each rotation. Float tracks (floatBlockOffsets[b] in the block)
// are scalar splines the same way. Multi-byte values use the animation's `endian` (0 = big: every file here).
struct Spline {
    int degree = 0;
    std::vector<uint8_t> knots;
    std::vector<std::array<float, 4>> points;  // control points (vector: x y z; rotation: x y z w)
};
struct TrackPart {
    enum Kind : uint8_t { Identity, Static, Splined } kind = Identity;
    std::array<float, 4> value{0, 0, 0, 0};   // Static (and the static components of a splined vector)
    Spline spline;
};
struct SplineTrack {
    TrackPart pos, rot, scale;
    uint8_t quant = 0, posType = 0, rotType = 0, scaleType = 0;
};
struct SplineBlock {
    std::vector<SplineTrack> tracks;
    std::vector<TrackPart> floats;
};

struct SplineReader {
    const Bytes& d;
    size_t o = 0;
    bool be = true;
    std::map<std::string, size_t>* stats = nullptr;
    void need(size_t n) const {
        if (o + n > d.size()) throw std::runtime_error("spline animation: data overrun");
    }
    uint8_t u8() { need(1); return d[o++]; }
    uint16_t u16() {
        need(2);
        const uint16_t v = be ? uint16_t(d[o] << 8 | d[o + 1]) : uint16_t(d[o + 1] << 8 | d[o]);
        o += 2;
        return v;
    }
    uint32_t u32() {
        need(4);
        const uint32_t v = be ? be32(&d[o]) : le32(&d[o]);
        o += 4;
        return v;
    }
    float f32() { uint32_t v = u32(); float f; std::memcpy(&f, &v, 4); return f; }
    void align(size_t a, size_t base) { o = base + (o - base + a - 1) / a * a; }
    void count(const std::string& k) { if (stats) ++(*stats)[k]; }

    // the game's rotation decoders
    std::array<float, 4> quat(int q) {
        std::array<float, 4> r{0, 0, 0, 1};
        switch (q) {
            case 2: {  // THREECOMP48 (0x88ce40): 3 x u16, 15 bits each; the largest component is rebuilt
                const uint16_t x = u16(), y = u16(), z = u16();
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
            case 1: {  // THREECOMP40 (0x88d1c0): 40 bits, 12 bits x 3, 2 bits largest index, 1 sign bit
                need(5);
                uint64_t v = 0;
                for (int i = 0; i < 5; ++i) v |= uint64_t(d[o + size_t(i)]) << (8 * i);  // byte order fixed (LE)
                o += 5;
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
            case 3: {  // THREECOMP24 (0x88d000): 3 bytes, 7 bits each; big index from the top bits; sign: byte 2
                need(3);
                const uint8_t b0 = d[o], b1 = d[o + 1], b2 = d[o + 2];
                o += 3;
                const int big = (b0 >> 7) | ((b1 >> 6) & 2);
                const float scale = 1.0f / (std::sqrt(2.0f) * 63.0f);
                const float in[3] = {float(int(b0 & 0x7F) - 0x3F) * scale, float(int(b1 & 0x7F) - 0x3F) * scale,
                                     float(int(b2 & 0x7F) - 0x3F) * scale};
                std::array<float, 4> out{};
                int k = 0;
                for (int i = 0; i < 4; ++i)
                    if (i != big) out[size_t(i)] = in[k++];
                float w = std::sqrt(std::max(0.0f, 1.0f - (in[0] * in[0] + in[1] * in[1] + in[2] * in[2])));
                if (b2 & 0x80) w = -w;
                out[size_t(big)] = w;
                return out;
            }
            case 5:  // UNCOMPRESSED (0x88c250)
                for (auto& f : r) f = f32();
                return r;
            default:
                throw std::runtime_error("spline animation: rotation quantization " + std::to_string(q) + " not supported yet");
        }
    }
    static size_t quatSize(int q) { static const size_t s[6] = {4, 5, 6, 3, 2, 16}; return q < 6 ? s[q] : 0; }
    static size_t quatAlign(int q) { static const size_t a[6] = {4, 1, 2, 1, 2, 4}; return q < 6 ? a[q] : 1; }

    void knots(Spline& s, size_t base) {
        const uint16_t n = u16();
        s.degree = u8();
        need(size_t(n) + size_t(s.degree) + 2);
        s.knots.assign(d.begin() + long(o), d.begin() + long(o + n + size_t(s.degree) + 2));
        o += size_t(n) + size_t(s.degree) + 2;
        s.points.resize(size_t(n) + 1);
        (void)base;
    }
    TrackPart vec(int quant, uint8_t type, float def, size_t base, const char* what) {
        TrackPart t;
        t.value = {def, def, def, 0};
        if (type & 0xF0) {
            t.kind = TrackPart::Splined;
            count(std::string(what) + " spline " + (quant ? "16" : "8") + "-bit");
            knots(t.spline, base);
            align(4, base);
            float lo[3]{}, hi[3]{};
            for (int c = 0; c < 3; ++c) {
                if (type & (0x10 << c)) lo[c] = f32(), hi[c] = f32();
                else if (type & (1 << c)) t.value[size_t(c)] = f32();
            }
            for (auto& p : t.spline.points) {
                for (int c = 0; c < 3; ++c) {
                    if (type & (0x10 << c))
                        p[size_t(c)] = quant ? dequantizeSplineValue(u16(), 16, lo[c], hi[c]) : dequantizeSplineValue(u8(), 8, lo[c], hi[c]);
                    else p[size_t(c)] = t.value[size_t(c)];
                }
                p[3] = 0;
            }
            align(4, base);
        } else if (type & 0x0F) {
            t.kind = TrackPart::Static;
            count(std::string(what) + " static");
            for (int c = 0; c < 3; ++c)
                if (type & (1 << c)) t.value[size_t(c)] = f32();
        }
        return t;
    }
    TrackPart rot(int q, uint8_t type, size_t base) {
        TrackPart t;
        t.value = {0, 0, 0, 1};
        if (type & 0xF0) {
            t.kind = TrackPart::Splined;
            count("rotation spline q" + std::to_string(q));
            knots(t.spline, base);
            align(quatAlign(q), base);
            for (auto& p : t.spline.points) p = quat(q);
        } else if (type & 0x0F) {
            t.kind = TrackPart::Static;
            count("rotation static q" + std::to_string(q));
            align(quatAlign(q), base);
            t.value = quat(q);
        }
        align(4, base);
        return t;
    }
    TrackPart scalar(uint8_t type, int quant, size_t base) {
        TrackPart t;
        if (type & 0xF0) {
            t.kind = TrackPart::Splined;
            count("float spline");
            knots(t.spline, base);
            align(4, base);
            const float lo = f32(), hi = f32();
            for (auto& p : t.spline.points) p = {quant ? dequantizeSplineValue(u16(), 16, lo, hi) : dequantizeSplineValue(u8(), 8, lo, hi), 0, 0, 0};
            align(4, base);
        } else if (type & 0x0F) {
            t.kind = TrackPart::Static;
            count("float static");
            t.value[0] = f32();
        }
        return t;
    }
};

struct SplineAnimation {
    float duration = 0, blockDuration = 0, frameDuration = 0;
    int numFrames = 0, maxFramesPerBlock = 0, tracks = 0, floatTracks = 0;
    bool bigEndian = true;
    std::vector<SplineBlock> blocks;

    static SplineAnimation parse(const Object& o, std::map<std::string, size_t>* stats = nullptr) {
        SplineAnimation a;
        a.duration = o.r("duration");
        a.tracks = int(o.i("numberOfTransformTracks"));
        a.floatTracks = int(o.i("numberOfFloatTracks"));
        a.numFrames = int(o.i("numFrames"));
        a.maxFramesPerBlock = int(o.i("maxFramesPerBlock"));
        a.blockDuration = o.r("blockDuration");
        a.frameDuration = o.r("frameDuration");
        a.bigEndian = o.i("endian") != 0;  // 0 = little-endian (every file here, PS3 packfiles included)
        const Value* data = o.get("data");
        const Value* offs = o.get("blockOffsets");
        const Value* foffs = o.get("floatBlockOffsets");
        if (!data || data->k != Value::Bytes_ || !offs) throw std::runtime_error("spline animation: no data");
        const int maskSize = int(o.i("maskAndQuantizationSize"));
        const int numBlocks = int(o.i("numBlocks"));
        if (a.tracks < 0 || a.floatTracks < 0 || numBlocks < 0 || size_t(numBlocks) > offs->ints.size())
            throw std::runtime_error("spline animation: bad counts");
        for (int b = 0; b < numBlocks; ++b) {
            SplineReader r{data->bytes, size_t(offs->ints[size_t(b)]), a.bigEndian, stats};
            const size_t base = r.o;
            SplineBlock blk;
            blk.tracks.resize(size_t(a.tracks));
            r.need(size_t(a.tracks) * 4 + size_t(a.floatTracks));
            for (auto& t : blk.tracks) t.quant = r.u8(), t.posType = r.u8(), t.rotType = r.u8(), t.scaleType = r.u8();
            std::vector<uint8_t> ftypes(size_t(a.floatTracks));
            for (auto& f : ftypes) f = r.u8();
            r.o = base + size_t(maskSize);
            for (auto& t : blk.tracks) {
                t.pos = r.vec(t.quant & 3, t.posType, 0.0f, base, "position");
                t.rot = r.rot((t.quant >> 2) & 0xF, t.rotType, base);
                t.scale = r.vec((t.quant >> 6) & 3, t.scaleType, 1.0f, base, "scale");
            }
            // consistency: the transform data ends where the float data starts, the floats where the next block starts
            const size_t blockEnd = size_t(b) + 1 < size_t(numBlocks) ? size_t(offs->ints[size_t(b) + 1]) : data->bytes.size();
            const size_t fstart = foffs && size_t(b) < foffs->ints.size() ? base + size_t(foffs->ints[size_t(b)]) : blockEnd;
            if (stats) ++(*stats)[std::string("gap transform->float ") + std::to_string(int64_t(fstart) - int64_t(r.o))];
            if (a.floatTracks && foffs && size_t(b) < foffs->ints.size()) {
                r.o = base + size_t(foffs->ints[size_t(b)]);
                for (int f = 0; f < a.floatTracks; ++f) blk.floats.push_back(r.scalar(ftypes[size_t(f)], (ftypes[size_t(f)] & 2) ? 1 : 0, base));
            }
            if (stats && a.floatTracks) ++(*stats)[std::string("gap float->block end ") + std::to_string(int64_t(blockEnd) - int64_t(r.o))];
            a.blocks.push_back(std::move(blk));
        }
        return a;
    }

    // B-spline evaluation (Cox-de Boor with left / right differences, as the game's degree 1-3 evaluators)
    static std::array<float, 4> evaluate(const Spline& s, float u) {
        const int p = s.degree;
        const int n = int(s.points.size()) - 1;
        if (n <= 0 || p <= 0) return s.points.empty() ? std::array<float, 4>{} : s.points[0];
        // find the knot span: U[span] <= u < U[span + 1], span in [p, n]
        int span;
        if (u >= float(s.knots[size_t(n + 1)])) span = n;
        else if (u <= float(s.knots[size_t(p)])) span = p;
        else {
            span = p;
            while (span < n && !(u < float(s.knots[size_t(span + 1)]))) ++span;
        }
        float N[5]{1, 0, 0, 0, 0}, left[5]{}, right[5]{};
        for (int j = 1; j <= p; ++j) {
            left[j] = u - float(s.knots[size_t(span + 1 - j)]);
            right[j] = float(s.knots[size_t(span + j)]) - u;
            float saved = 0;
            for (int r = 0; r < j; ++r) {
                const float den = right[r + 1] + left[j - r];
                const float tmp = den != 0 ? N[r] / den : 0;
                N[r] = saved + right[r + 1] * tmp;
                saved = left[j - r] * tmp;
            }
            N[j] = saved;
        }
        std::array<float, 4> out{};
        for (int j = 0; j <= p; ++j)
            for (int c = 0; c < 4; ++c) out[size_t(c)] += N[j] * s.points[size_t(span - p + j)][size_t(c)];
        return out;
    }
    static std::array<float, 4> part(const TrackPart& t, float u) {
        return t.kind == TrackPart::Splined ? evaluate(t.spline, u) : t.value;
    }
    // where a time falls: block and local frame (as the game: frame = t / duration * (numFrames - 1))
    std::pair<int, float> locate(float time) const {
        if (blocks.empty()) return {0, 0};
        const float frame = duration > 0 ? time / duration * float(numFrames - 1) : 0.0f;
        const int per = std::max(1, maxFramesPerBlock - 1);
        int b = int(frame) / per;
        b = std::clamp(b, 0, int(blocks.size()) - 1);
        return {b, std::clamp(frame - float(b * per), 0.0f, float(per))};
    }
    std::vector<Qs> sample(float time, std::vector<float>* floatsOut = nullptr) const {
        std::vector<Qs> out(static_cast<size_t>(tracks));
        if (blocks.empty()) return out;
        const auto [b, u] = locate(time);
        const SplineBlock& blk = blocks[size_t(b)];
        for (size_t i = 0; i < out.size() && i < blk.tracks.size(); ++i) {
            const auto& t = blk.tracks[i];
            const auto p = part(t.pos, u), s = part(t.scale, u);
            auto q = part(t.rot, u);
            const float len = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
            if (len > 0)
                for (auto& c : q) c /= len;
            out[i].t = {p[0], p[1], p[2]};
            out[i].r = q;
            out[i].s = {s[0], s[1], s[2]};
        }
        if (floatsOut) {
            floatsOut->assign(size_t(floatTracks), 0.0f);
            for (size_t f = 0; f < blk.floats.size() && f < floatsOut->size(); ++f) (*floatsOut)[f] = part(blk.floats[f], u)[0];
        }
        return out;
    }
};

}  // namespace hp::hk
