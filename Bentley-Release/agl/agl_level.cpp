// Agl: a cooked level's resources on the GPU (textures, materials with their render state, geometry) and its scene
// (instances, lights, cameras). The level data comes through File Extractor/hackpack (hp_scene.h, hp_mesh.h): the
// executable's own record layouts (Bentley-Release/notes/FORMATS.md).
#include "agl_internal.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <map>
#include <set>
#include <unordered_map>

namespace agl {

// ---------------------------------------------------------------- Mat4
Mat4 Mat4::operator*(const Mat4& b) const {
    Mat4 r;
    for (int c = 0; c < 4; ++c)
        for (int rr = 0; rr < 4; ++rr) {
            float s = 0;
            for (int k = 0; k < 4; ++k) s += at(rr, k) * b.at(k, c);
            r.at(rr, c) = s;
        }
    return r;
}
std::array<float, 3> Mat4::point(const std::array<float, 3>& p) const {
    return {at(0, 0) * p[0] + at(0, 1) * p[1] + at(0, 2) * p[2] + at(0, 3), at(1, 0) * p[0] + at(1, 1) * p[1] + at(1, 2) * p[2] + at(1, 3),
            at(2, 0) * p[0] + at(2, 1) * p[1] + at(2, 2) * p[2] + at(2, 3)};
}
std::array<float, 3> Mat4::dir(const std::array<float, 3>& d) const {
    return {at(0, 0) * d[0] + at(0, 1) * d[1] + at(0, 2) * d[2], at(1, 0) * d[0] + at(1, 1) * d[1] + at(1, 2) * d[2],
            at(2, 0) * d[0] + at(2, 1) * d[1] + at(2, 2) * d[2]};
}
Mat4 Mat4::inverse() const {
    // cofactor expansion (general 4x4)
    const auto& a = m;
    std::array<float, 16> inv{};
    inv[0] = a[5] * a[10] * a[15] - a[5] * a[11] * a[14] - a[9] * a[6] * a[15] + a[9] * a[7] * a[14] + a[13] * a[6] * a[11] - a[13] * a[7] * a[10];
    inv[4] = -a[4] * a[10] * a[15] + a[4] * a[11] * a[14] + a[8] * a[6] * a[15] - a[8] * a[7] * a[14] - a[12] * a[6] * a[11] + a[12] * a[7] * a[10];
    inv[8] = a[4] * a[9] * a[15] - a[4] * a[11] * a[13] - a[8] * a[5] * a[15] + a[8] * a[7] * a[13] + a[12] * a[5] * a[11] - a[12] * a[7] * a[9];
    inv[12] = -a[4] * a[9] * a[14] + a[4] * a[10] * a[13] + a[8] * a[5] * a[14] - a[8] * a[6] * a[13] - a[12] * a[5] * a[10] + a[12] * a[6] * a[9];
    inv[1] = -a[1] * a[10] * a[15] + a[1] * a[11] * a[14] + a[9] * a[2] * a[15] - a[9] * a[3] * a[14] - a[13] * a[2] * a[11] + a[13] * a[3] * a[10];
    inv[5] = a[0] * a[10] * a[15] - a[0] * a[11] * a[14] - a[8] * a[2] * a[15] + a[8] * a[3] * a[14] + a[12] * a[2] * a[11] - a[12] * a[3] * a[10];
    inv[9] = -a[0] * a[9] * a[15] + a[0] * a[11] * a[13] + a[8] * a[1] * a[15] - a[8] * a[3] * a[13] - a[12] * a[1] * a[11] + a[12] * a[3] * a[9];
    inv[13] = a[0] * a[9] * a[14] - a[0] * a[10] * a[13] - a[8] * a[1] * a[14] + a[8] * a[2] * a[13] + a[12] * a[1] * a[10] - a[12] * a[2] * a[9];
    inv[2] = a[1] * a[6] * a[15] - a[1] * a[7] * a[14] - a[5] * a[2] * a[15] + a[5] * a[3] * a[14] + a[13] * a[2] * a[7] - a[13] * a[3] * a[6];
    inv[6] = -a[0] * a[6] * a[15] + a[0] * a[7] * a[14] + a[4] * a[2] * a[15] - a[4] * a[3] * a[14] - a[12] * a[2] * a[7] + a[12] * a[3] * a[6];
    inv[10] = a[0] * a[5] * a[15] - a[0] * a[7] * a[13] - a[4] * a[1] * a[15] + a[4] * a[3] * a[13] + a[12] * a[1] * a[7] - a[12] * a[3] * a[5];
    inv[14] = -a[0] * a[5] * a[14] + a[0] * a[6] * a[13] + a[4] * a[1] * a[14] - a[4] * a[2] * a[13] - a[12] * a[1] * a[6] + a[12] * a[2] * a[5];
    inv[3] = -a[1] * a[6] * a[11] + a[1] * a[7] * a[10] + a[5] * a[2] * a[11] - a[5] * a[3] * a[10] - a[9] * a[2] * a[7] + a[9] * a[3] * a[6];
    inv[7] = a[0] * a[6] * a[11] - a[0] * a[7] * a[10] - a[4] * a[2] * a[11] + a[4] * a[3] * a[10] + a[8] * a[2] * a[7] - a[8] * a[3] * a[6];
    inv[11] = -a[0] * a[5] * a[11] + a[0] * a[7] * a[9] + a[4] * a[1] * a[11] - a[4] * a[3] * a[9] - a[8] * a[1] * a[7] + a[8] * a[3] * a[5];
    inv[15] = a[0] * a[5] * a[10] - a[0] * a[6] * a[9] - a[4] * a[1] * a[10] + a[4] * a[2] * a[9] + a[8] * a[1] * a[6] - a[8] * a[2] * a[5];
    float det = a[0] * inv[0] + a[1] * inv[4] + a[2] * inv[8] + a[3] * inv[12];
    Mat4 r;
    if (std::fabs(det) < 1e-30f) return r;
    det = 1.0f / det;
    for (int i = 0; i < 16; ++i) r.m[size_t(i)] = inv[size_t(i)] * det;
    return r;
}
Mat4 Mat4::inverseAffine() const { return inverse(); }

namespace {
Mat4 fromTransform(const hp::Transform& t) {
    Mat4 r;
    r.m = t.matrix();
    return r;
}

GLenum wrapOf(uint8_t mode) { return mode == 1 ? GL_CLAMP_TO_EDGE : mode == 2 ? GL_MIRRORED_REPEAT : GL_REPEAT; }

// sortLayer -> render bucket (0x3d67e8)
int bucketOf(uint8_t sortLayer) {
    switch (sortLayer) {
        case 0x20: return 0;
        case 0x28: return 1;
        case 0x2c: return 2;
        case 0x2f: return 3;
        case 0x30: return 4;
        case 0x38: return 5;
        case 0x3c: return 6;
        case 0x2e: return 12;
        case 0x40: case 0x50: case 0x60: return 9;
        case 0x66: return 13;
        default: return 0;
    }
}

// interleaved vertex: the attribute locations every family's GLSL declares (RENDER.md "Vertex streams")
struct Vertex {
    float pos[3];
    float nrm[3];
    uint8_t col[4];
    float uv0[2];
    float uv1[2];
    float tan[3];
    float bin[3];
    float bidx[4];
    float bwgt[4];
};
}  // namespace

namespace {
using V3 = std::array<float, 3>;

V3 add(V3 a, V3 b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
V3 sub(V3 a, V3 b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
V3 mul(V3 v, float k) { return {v[0] * k, v[1] * k, v[2] * k}; }
float dot(V3 a, V3 b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
float len(V3 v) { return std::sqrt(dot(v, v)); }
V3 norm(V3 v) {
    const float length = len(v);
    return length > 1e-6f ? mul(v, 1.0f / length) : V3{};
}

V3 sampleBezier(const BezierSegment& p, float t) {
    const float u = 1 - t;
    return add(add(mul(p[0], u * u * u), mul(p[1], 3 * u * u * t)),
               add(mul(p[2], 3 * t * t * u), mul(p[3], t * t * t)));
}

float bezierLength(const BezierSegment& p) {
    // FUN_00429dd0 subdivides until the control polygon and chord agree.
    const float polygon = len(sub(p[1], p[0])) + len(sub(p[2], p[1])) + len(sub(p[3], p[2]));
    const float excess = polygon - len(sub(p[3], p[0]));
    if (excess * excess <= 1.0e-5f) return polygon;
    const V3 a = mul(add(p[0], p[1]), 0.5f), b = mul(add(p[1], p[2]), 0.5f), c = mul(add(p[2], p[3]), 0.5f);
    const V3 d = mul(add(a, b), 0.5f), e = mul(add(b, c), 0.5f);
    // FUN_00429c70 joins the length controls at the mean of the inner handles.
    return bezierLength({p[0], a, d, b}) + bezierLength({b, e, c, p[3]});
}

}  // namespace

SceneSpline LoadSceneSpline(const hp::Level& scene, uint32_t name) {
    SceneSpline spline;
    const auto instance = scene.instanceByName.find(name);
    if (instance == scene.instanceByName.end()) return spline;
    const hp::Instance& in = scene.instances[size_t(instance->second)];
    const auto found = scene.splinePoints.find(in.defHash);
    if (found == scene.splinePoints.end() || found->second.size() < 2) return spline;

    const auto& points = found->second;
    auto point = [&](size_t index, size_t offset) -> V3 {
        return {points[index][offset], points[index][offset + 1], points[index][offset + 2]};
    };
    std::vector<V3> incoming(points.size()), outgoing(points.size());
    const auto definition = scene.splines.find(in.defHash);
    // FUN_00469e7c maps SPDH bit 1 to the runtime flag at bit 30.
    const bool independentHandles = definition != scene.splines.end() && (definition->second.u("flags") & 2u) != 0;
    for (size_t i = 0; i < points.size(); ++i) {
        const V3 origin = point(i, 0);
        incoming[i] = i > 0 ? sub(point(i - 1, 6), origin) : V3{};
        outgoing[i] = i + 1 < points.size() ? sub(point(i, 3), origin) : V3{};
        // FUN_00469b70 aligns interior handles along their common tangent.
        const V3 axis = sub(outgoing[i], incoming[i]);
        if (!independentHandles && i > 0 && i + 1 < points.size() && dot(axis, axis) >= 1e-5f) {
            const V3 tangent = norm(axis);
            const V3 offset = sub(outgoing[i], mul(tangent, dot(tangent, outgoing[i])));
            incoming[i] = sub(incoming[i], offset);
            outgoing[i] = sub(outgoing[i], offset);
        }
    }
    const Mat4 transform = fromTransform(scene.world(in));
    spline.knots.push_back(0);
    for (size_t i = 0; i + 1 < points.size(); ++i) {
        const V3 start = point(i, 0), finish = point(i + 1, 0);
        BezierSegment segment{start, add(start, outgoing[i]), add(finish, incoming[i + 1]), finish};
        spline.knots.push_back(spline.knots.back() + bezierLength(segment));
        for (V3& control : segment) control = transform.point(control);
        spline.segments.push_back(segment);
    }
    const float length = spline.knots.back();
    for (size_t i = 0; i < spline.knots.size(); ++i)
        spline.knots[i] = length > 0 ? spline.knots[i] / length : float(i) / float(spline.segments.size());
    return spline;
}

V3 SceneSpline::Sample(float parameter) const {
    if (parameter <= 0) return segments.front().front();
    if (parameter >= 1) return segments.back().back();
    const size_t index = size_t(std::upper_bound(knots.begin(), knots.end(), parameter) - knots.begin()) - 1;
    return sampleBezier(segments[index], (parameter - knots[index]) / (knots[index + 1] - knots[index]));
}

float SceneSpline::Closest(V3 position) const {
    // FUN_00429100 projects onto eight chords per authored Bezier segment.
    constexpr int subdivisions = 8;
    float best = std::numeric_limits<float>::max(), parameter = 0;
    for (size_t i = 0; i < segments.size(); ++i) {
        const BezierSegment& segment = segments[i];
        V3 from = segment.front();
        for (int j = 1; j <= subdivisions; ++j) {
            const V3 to = sampleBezier(segment, float(j) / subdivisions);
            const V3 edge = sub(to, from), delta = sub(position, from);
            const float lengthSquared = dot(edge, edge);
            const float fraction = lengthSquared > 0 ? std::clamp(dot(delta, edge) / lengthSquared, 0.0f, 1.0f) : 0;
            const V3 offset = sub(delta, mul(edge, fraction));
            const float distance = dot(offset, offset);
            if (distance < best) {
                best = distance;
                parameter = std::lerp(knots[i], knots[i + 1], (float(j - 1) + fraction) / subdivisions);
            }
            from = to;
        }
    }
    return parameter;
}

bool SceneSpline::Closed() const {
    return len(sub(segments.front().front(), segments.back().back())) <= 0.01f;
}

// ---------------------------------------------------------------- TAG2
// payload: u8 version, u32 type (LE), u32 0, u16 count (LE), u16 0, u16 offset of the value offsets, u16 offset of the
// values (both from the table start, LE), u16 x 2, u32 x 2; the table at +0x1d: count name hashes (BE), count u16
// value offsets (BE), then the values (BE: floats, 0xRRGGBBAA colours, bytes)
bool ParseTag2(const uint8_t* p, size_t n, Tag2& out) {
    if (n < 0x1d) return false;
    auto le16 = [&](size_t o) { return uint32_t(p[o] | (p[o + 1] << 8)); };
    out.type = uint32_t(p[1] | (p[2] << 8) | (p[3] << 16)) | (uint32_t(p[4]) << 24);
    const uint32_t count = le16(9), offTab = le16(13), valTab = le16(15);
    const uint8_t* t = p + 0x1d;
    if (0x1d + size_t(valTab) > n || 0x1d + size_t(offTab) + 2 * count > n || 4 * count > offTab) return false;
    out.end = p + n;
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t h = uint32_t(t[4 * i] << 24 | t[4 * i + 1] << 16 | t[4 * i + 2] << 8 | t[4 * i + 3]);
        const uint32_t o = uint32_t(t[offTab + 2 * i] << 8 | t[offTab + 2 * i + 1]);
        if (0x1d + size_t(valTab) + o < n) out.props[h] = t + valTab + o;
    }
    return true;
}
uint32_t Tag2::u32(uint32_t h, uint32_t def) const {
    auto it = props.find(h);
    if (it == props.end() || it->second + 4 > end) return def;
    const uint8_t* b = it->second;
    return uint32_t(b[0] << 24 | b[1] << 16 | b[2] << 8 | b[3]);
}
float Tag2::f(uint32_t h, float def) const {
    if (!has(h)) return def;
    const uint32_t u = u32(h, 0);
    float v;
    std::memcpy(&v, &u, 4);
    return v;
}
uint8_t Tag2::u8(uint32_t h, uint8_t def) const {
    auto it = props.find(h);
    return it == props.end() ? def : *it->second;
}

namespace {
LoadStats g_stats;
using Clock = std::chrono::steady_clock;
double msSince(Clock::time_point a) { return std::chrono::duration<double, std::milli>(Clock::now() - a).count(); }
// the buffer hashes for DumpLevel (BENTLEY_AGL_DUMPLEVEL / --bench-load set it)
bool hashBuffers() {
    static const bool on = std::getenv("BENTLEY_AGL_DUMPLEVEL") != nullptr || std::getenv("BENTLEY_AGL_HASH") != nullptr;
    return on;
}
uint32_t fnv1a(const void* p, size_t n, uint32_t h = 2166136261u) {
    const auto* b = static_cast<const uint8_t*>(p);
    for (size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 16777619u;
    return h;
}
// float -> half when the value is exactly a half (else 0xFFFF: not representable; NaN payloads are not needed here)
uint16_t exactHalf(float f) {
    uint32_t u;
    std::memcpy(&u, &f, 4);
    const uint32_t sign = (u >> 16) & 0x8000u, ex = (u >> 23) & 0xff, man = u & 0x7fffffu;
    uint16_t h = 0xFFFF;
    if (ex == 0 && man == 0) h = uint16_t(sign);
    else if (ex >= 113 && ex <= 142 && !(man & 0x1fffu)) h = uint16_t(sign | ((ex - 112) << 10) | (man >> 13));     // normal
    else if (ex >= 103 && ex < 113) {                                                                                // subnormal
        const uint32_t full = man | 0x800000u, shift = 126 - ex;   // value = full x 2^(ex - 150) = m x 2^-24
        if (!(full & ((1u << shift) - 1))) h = uint16_t(sign | (full >> shift));
    }
    if (h != 0xFFFF && hp::halfToFloat(h) != f) h = 0xFFFF;
    return h;
}

// The vertex as it goes to the GPU: the attributes the prim has, packed, at the locations every family's GLSL declares
// (RENDER.md "Vertex streams"). An attribute all zero in agl's full Vertex is left out (a disabled attribute reads
// 0, 0, 0 for the vec2 / vec3 ones; the bone vec4s are read by the SKIN programs only, which skinned prims use, and those
// keep them); the colour is always there. Types that keep the values exactly: positions, normals, tangents f32; the
// colour u8 x4 (as before); UVs f16 when every value is a half (the install's are), else f32; bone indices u16
// (scaled), weights u8 x4 normalised when every weight is k / 255 (they are), else f32.
// (The full Vertex was 100 bytes; a typical static prop is 36 now, a character 76: the level's upload is a third.)
void uploadPrim(const std::vector<Vertex>& v, const std::vector<uint32_t>& idx, Prim& P) {
    if (hashBuffers()) P.vertexHash = fnv1a(v.data(), v.size() * sizeof(Vertex)), P.indexHash = fnv1a(idx.data(), idx.size() * 4);
    // which attributes, in which types
    bool nrm = false, uv0 = false, uv1 = false, tan = false, bin = false, skin = P.skinned, uvHalf = true, wgtByte = true, idxShort = true;
    for (const Vertex& x : v) {
        nrm = nrm || x.nrm[0] != 0 || x.nrm[1] != 0 || x.nrm[2] != 0 || std::signbit(x.nrm[0]) || std::signbit(x.nrm[1]) || std::signbit(x.nrm[2]);
        uv0 = uv0 || x.uv0[0] != 0 || x.uv0[1] != 0 || std::signbit(x.uv0[0]) || std::signbit(x.uv0[1]);
        uv1 = uv1 || x.uv1[0] != 0 || x.uv1[1] != 0 || std::signbit(x.uv1[0]) || std::signbit(x.uv1[1]);
        tan = tan || x.tan[0] != 0 || x.tan[1] != 0 || x.tan[2] != 0 || std::signbit(x.tan[0]) || std::signbit(x.tan[1]) || std::signbit(x.tan[2]);
        bin = bin || x.bin[0] != 0 || x.bin[1] != 0 || x.bin[2] != 0 || std::signbit(x.bin[0]) || std::signbit(x.bin[1]) || std::signbit(x.bin[2]);
        for (int k = 0; k < 4; ++k) skin = skin || x.bidx[k] != 0 || x.bwgt[k] != 0 || std::signbit(x.bidx[k]) || std::signbit(x.bwgt[k]);
        for (int k = 0; k < 2; ++k) uvHalf = uvHalf && exactHalf(x.uv0[k]) != 0xFFFF && exactHalf(x.uv1[k]) != 0xFFFF;
        for (int k = 0; k < 4; ++k) {
            const float w = x.bwgt[k], j = x.bidx[k];
            wgtByte = wgtByte && w >= 0 && w <= 1 && float(std::lround(w * 255.0f)) / 255.0f == w && !std::signbit(w);
            idxShort = idxShort && j >= 0 && j <= 65535 && float(uint16_t(j)) == j && !std::signbit(j);
        }
    }
    const auto tp = Clock::now();
    const uint32_t uvBytes = uvHalf ? 4 : 8;
    uint32_t stride = 0;
    auto place = [&](bool on, uint32_t bytes) {
        const uint32_t at = stride;
        if (on) stride += bytes;
        return at;
    };
    const uint32_t oPos = place(true, 12), oNrm = place(nrm, 12), oCol = place(true, 4), oUv0 = place(uv0, uvBytes), oUv1 = place(uv1, uvBytes),
                   oTan = place(tan, 12), oBin = place(bin, 12), oIdx = place(skin, idxShort ? 8 : 16), oWgt = place(skin, wgtByte ? 4 : 16);
    std::vector<uint8_t> packed(size_t(stride) * v.size());
    for (size_t i = 0; i < v.size(); ++i) {
        const Vertex& x = v[i];
        uint8_t* o = packed.data() + i * stride;
        std::memcpy(o + oPos, x.pos, 12);
        if (nrm) std::memcpy(o + oNrm, x.nrm, 12);
        std::memcpy(o + oCol, x.col, 4);
        auto uv = [&](uint32_t at, const float* f) {
            if (!uvHalf) return (void)std::memcpy(o + at, f, 8);
            const uint16_t h[2] = {exactHalf(f[0]), exactHalf(f[1])};
            std::memcpy(o + at, h, 4);
        };
        if (uv0) uv(oUv0, x.uv0);
        if (uv1) uv(oUv1, x.uv1);
        if (tan) std::memcpy(o + oTan, x.tan, 12);
        if (bin) std::memcpy(o + oBin, x.bin, 12);
        if (skin) {
            if (idxShort) {
                const uint16_t j[4] = {uint16_t(x.bidx[0]), uint16_t(x.bidx[1]), uint16_t(x.bidx[2]), uint16_t(x.bidx[3])};
                std::memcpy(o + oIdx, j, 8);
            } else
                std::memcpy(o + oIdx, x.bidx, 16);
            if (wgtByte)
                for (int k = 0; k < 4; ++k) o[oWgt + uint32_t(k)] = uint8_t(std::lround(x.bwgt[k] * 255.0f));
            else
                std::memcpy(o + oWgt, x.bwgt, 16);
        }
    }
    // identical vertices kept once, and 16-bit indices where they reach (0xffff is the primitive restart's)
    std::vector<uint32_t> indices(idx);
    uint32_t vertices = 0;
    {
        size_t buckets = 16;
        while (buckets < v.size() * 2) buckets *= 2;
        std::vector<uint32_t> table(buckets, UINT32_MAX), remap(v.size());
        for (uint32_t i = 0; i < uint32_t(v.size()); ++i) {
            const uint8_t* from = packed.data() + size_t(i) * stride;
            uint64_t h = 0x9E3779B97F4A7C15ull;
            for (uint32_t k = 0; k < stride; k += 4) {   // every attribute is a multiple of 4 bytes
                uint32_t w;
                std::memcpy(&w, from + k, 4);
                h = (h ^ w) * 0xff51afd7ed558ccdull, h ^= h >> 32;
            }
            size_t at = size_t(h) & (buckets - 1);
            while (table[at] != UINT32_MAX && std::memcmp(packed.data() + size_t(table[at]) * stride, from, stride) != 0) at = (at + 1) & (buckets - 1);
            if (table[at] == UINT32_MAX) {
                if (vertices != i) std::memcpy(packed.data() + size_t(vertices) * stride, from, stride);
                table[at] = vertices++;
            }
            remap[i] = table[at];
        }
        for (uint32_t& i : indices) i = remap[i];
        packed.resize(size_t(vertices) * stride);
    }
    const bool shortIndices = vertices <= 0xffff;
    std::vector<uint16_t> indices16;
    if (shortIndices) indices16.assign(indices.begin(), indices.end());
    const void* indexData = shortIndices ? static_cast<const void*>(indices16.data()) : indices.data();
    const size_t indexBytes = indices.size() * (shortIndices ? 2 : 4);
    P.indexType = shortIndices ? GL_UNSIGNED_SHORT : GL_UNSIGNED_INT;
    g_stats.vertexBytes += packed.size(), g_stats.indexBytes += indexBytes;
    g_stats.packMs += msSince(tp);
    const auto t0 = Clock::now();
    glGenVertexArrays(1, &P.vao);
    glBindVertexArray(P.vao);
    glGenBuffers(1, &P.vbo);
    glBindBuffer(GL_ARRAY_BUFFER, P.vbo);
    glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(packed.size()), packed.data(), GL_STATIC_DRAW);
    glGenBuffers(1, &P.ibo);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, P.ibo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, GLsizeiptr(indexBytes), indexData, GL_STATIC_DRAW);
    GpuTrack(GpuKind::VertexArray, P.vao, 0), GpuTrack(GpuKind::Buffer, P.vbo, packed.size()), GpuTrack(GpuKind::Buffer, P.ibo, indexBytes);
    auto attr = [&](GLuint loc, bool on, GLint n, GLenum type, bool norm, uint32_t off) {
        if (!on) return glDisableVertexAttribArray(loc);
        glEnableVertexAttribArray(loc);
        glVertexAttribPointer(loc, n, type, norm ? GL_TRUE : GL_FALSE, GLsizei(stride), reinterpret_cast<const void*>(uintptr_t(off)));
    };
    attr(0, true, 3, GL_FLOAT, false, oPos);
    attr(1, nrm, 3, GL_FLOAT, false, oNrm);
    attr(2, true, 4, GL_UNSIGNED_BYTE, true, oCol);
    attr(3, uv0, 2, uvHalf ? GL_HALF_FLOAT : GL_FLOAT, false, oUv0);
    attr(4, uv1, 2, uvHalf ? GL_HALF_FLOAT : GL_FLOAT, false, oUv1);
    attr(5, tan, 3, GL_FLOAT, false, oTan);
    attr(6, bin, 3, GL_FLOAT, false, oBin);
    attr(7, skin, 4, idxShort ? GL_UNSIGNED_SHORT : GL_FLOAT, false, oIdx);
    attr(8, skin, 4, wgtByte ? GL_UNSIGNED_BYTE : GL_FLOAT, wgtByte, oWgt);
    glBindVertexArray(0);
    P.vertexCount = vertices, P.indexCount = uint32_t(indices.size());
    g_stats.uploadMs += msSince(t0);
}

// the install's codecs the render data comes in (File Extractor/hackpack/hp_install.h Codec)
constexpr uint16_t kCodecGtf = 2, kCodecVtx = 3, kCodecIdx = 4, kCodecEdge = 5;

// ---------------------------------------------------------------- meshes from the install (notes/FORMATS.md "Native render data")
// A sub-mesh as agl's vertices, read straight from its stored form (HVTX + HIDX: the vertex attributes little-endian;
// HEDG: the decoded Edge geometry) or from the original chunks (MVTX + MIDX [+ VINF / MPAL], MEDG: the viewer, and
// any leaf the installer kept raw), with hp::MeshItem::decode's arithmetic: the same floats, no intermediate copies.
struct SubMeshVerts {
    std::vector<Vertex> v;
    std::vector<uint32_t> idx;
    bool normal = false, tangent = false, colour = false, uv0 = false, uv1 = false, skinned = false;
};

// (the original chunks' path through hp::MeshGeometry, as before)
void fromGeometry(const hp::MeshGeometry& g, SubMeshVerts& o) {
    o.v.resize(g.pos.size());
    for (size_t i = 0; i < o.v.size(); ++i) {
        Vertex& x = o.v[i];
        std::memset(&x, 0, sizeof x);
        for (int k = 0; k < 3; ++k) x.pos[k] = g.pos[i][size_t(k)];
        if (i < g.nrm.size()) std::memcpy(x.nrm, g.nrm[i].data(), 12);
        if (i < g.tan.size()) std::memcpy(x.tan, g.tan[i].data(), 12);
        if (i < g.bin.size()) std::memcpy(x.bin, g.bin[i].data(), 12);
        if (i < g.col.size()) std::memcpy(x.col, g.col[i].data(), 4);
        else x.col[0] = x.col[1] = x.col[2] = x.col[3] = 255;
        if (i < g.uv[0].size()) std::memcpy(x.uv0, g.uv[0][i].data(), 8);
        if (i < g.uv[1].size()) std::memcpy(x.uv1, g.uv[1][i].data(), 8);
        if (i < g.joints.size())
            for (int k = 0; k < 4; ++k) x.bidx[k] = float(g.joints[i][size_t(k)]);
        if (i < g.weights.size()) std::memcpy(x.bwgt, g.weights[i].data(), 16);
    }
    o.idx.assign(g.indices.begin(), g.indices.end());
    o.normal = !g.nrm.empty(), o.tangent = !g.tan.empty(), o.colour = !g.col.empty(), o.uv0 = !g.uv[0].empty(), o.uv1 = !g.uv[1].empty();
    o.skinned = g.skinned();
}

// HEDG: per segment its vertices (u32 x11y11z10n position x scale, normal [tangent binormal], colour, f16 uvs, skin) and
// u16 indices local to the segment; the skin's local matrices through the segment's palette (hp_mesh.h medgToHedg)
bool readHedg(const hp::Bytes& b, const hp::MeshHeader& mh, SubMeshVerts& o) {
    hp::Hedg h;
    try {
        h = hp::Hedg::parse(b);
    } catch (const std::exception&) {
        return false;
    }
    const uint32_t vectors = (h.flags & 2) ? 3 : (h.flags & 1) ? 1 : 0;
    o.normal = vectors != 0, o.tangent = vectors == 3, o.colour = h.flags & 4, o.uv0 = h.flags & 8, o.uv1 = h.flags & 16, o.skinned = h.flags & 32;
    o.v.resize(h.totalVertexes);
    o.idx.resize(h.totalIndexes);
    const float scale = mh.vtxScale;
    for (const auto& s : h.segs) {
        if (uint64_t(s.firstVertex) + s.vertexCount > h.totalVertexes || uint64_t(s.firstIndex) + s.indexCount > h.totalIndexes) return false;
        for (uint32_t i = 0; i < s.vertexCount; ++i) {
            const uint8_t* q = &b[h.vertexAt + size_t(s.firstVertex + i) * h.stride];
            Vertex& x = o.v[s.firstVertex + i];
            std::memset(&x, 0, sizeof x);
            const auto p = hp::unpackX11Y11Z10N(hp::le32(q));
            x.pos[0] = p[0] * scale, x.pos[1] = p[1] * scale, x.pos[2] = p[2] * scale;
            uint32_t at = 4;
            if (vectors) {
                const auto n = hp::unpackX11Y11Z10N(hp::le32(q + 4));
                std::memcpy(x.nrm, n.data(), 12);
                if (vectors == 3) {
                    const auto t = hp::unpackX11Y11Z10N(hp::le32(q + 8)), bn = hp::unpackX11Y11Z10N(hp::le32(q + 12));
                    std::memcpy(x.tan, t.data(), 12), std::memcpy(x.bin, bn.data(), 12);
                }
                at += 4 * vectors;
            }
            if (h.flags & 4) std::memcpy(x.col, q + at, 4), at += 4;
            else x.col[0] = x.col[1] = x.col[2] = x.col[3] = 255;
            if (h.flags & 8) x.uv0[0] = hp::halfToFloat(hp::le16(q + at)), x.uv0[1] = hp::halfToFloat(hp::le16(q + at + 2)), at += 4;
            if (h.flags & 16) x.uv1[0] = hp::halfToFloat(hp::le16(q + at)), x.uv1[1] = hp::halfToFloat(hp::le16(q + at + 2)), at += 4;
            if (h.flags & 32) {
                for (int k = 0; k < 4; ++k) {
                    const uint8_t local = q[at + 4 + uint32_t(k)];
                    x.bwgt[k] = q[at + uint32_t(k)] / 255.0f;
                    x.bidx[k] = local < s.paletteCount ? float(hp::le16(&b[h.paletteAt + 2 * size_t(s.firstPalette + local)])) : 0.0f;
                }
            }
        }
        for (uint32_t k = 0; k < s.indexCount; ++k) o.idx[s.firstIndex + k] = s.firstVertex + hp::le16(&b[h.indexAt + 2 * size_t(s.firstIndex + k)]);
    }
    return true;
}

// MVTX / HVTX (+ MIDX / HIDX): hp::decodePlainMesh's checks and arithmetic (bigEndian: the original chunk; else HVTX)
bool readPlain(const uint8_t* vtx, size_t vtxSize, bool bigEndian, const uint8_t* idx, uint32_t idxCount, bool idxBigEndian, const hp::MeshHeader& h,
               const uint8_t* vinf, size_t vinfSize, const std::vector<uint16_t>* palette, SubMeshVerts& o) {
    const uint32_t stride = h.stride(), nv = h.numVerts;
    const hp::VertexAttr* pos = h.find(hp::UsagePosition);
    if (!stride || !pos || uint64_t(stride) * nv > vtxSize || pos->count < 3) return false;
    for (const auto& a : h.attrs)
        if (a.offset + uint32_t(a.bytes()) > stride || !a.bytes()) return false;
    const hp::VertexAttr *nrm = h.find(hp::UsageNormal), *tan = h.find(hp::UsageTangent), *bin = h.find(hp::UsageBinormal), *col = h.find(hp::UsageColor);
    const hp::VertexAttr *uv0 = h.find(hp::UsageTexcoord, 0), *uv1 = h.find(hp::UsageTexcoord, 1), *bw = h.find(hp::UsageBlendWeight),
                         *bi = h.find(hp::UsageBlendIndices);
    const float ps = (pos->type == hp::TypeShortN || pos->type == hp::TypeShortN2) ? h.vtxScale : 1.0f;
    const bool skinVinf = vinf && vinfSize >= size_t(nv) * 8, skinInline = !skinVinf && bw && bi;
    o.normal = nrm, o.tangent = tan, o.colour = col, o.uv0 = uv0, o.uv1 = uv1, o.skinned = nv && (skinVinf || skinInline);
    // the bytes the original reads raw (colour, inline skin): HVTX reversed every multi-byte unit of an attribute
    auto rawByte = [&](const uint8_t* v, const hp::VertexAttr& a, int k) {
        const int u = a.swapUnit();
        return bigEndian || u <= 1 ? v[a.offset + uint32_t(k)] : v[a.offset + uint32_t((k / u) * u + (u - 1 - k % u))];
    };
    o.v.resize(nv);
    for (uint32_t i = 0; i < nv; ++i) {
        const uint8_t* v = vtx + size_t(i) * stride;
        Vertex& x = o.v[i];
        std::memset(&x, 0, sizeof x);
        for (int k = 0; k < 3; ++k) x.pos[k] = hp::vtxComponent(v, *pos, k, bigEndian) * ps;
        if (nrm)
            for (int k = 0; k < 3; ++k) x.nrm[k] = hp::vtxComponent(v, *nrm, k, bigEndian);
        if (tan)
            for (int k = 0; k < 3; ++k) x.tan[k] = hp::vtxComponent(v, *tan, k, bigEndian);
        if (bin)
            for (int k = 0; k < 3; ++k) x.bin[k] = hp::vtxComponent(v, *bin, k, bigEndian);
        if (col)
            for (int k = 0; k < 4; ++k) x.col[k] = rawByte(v, *col, k);
        else x.col[0] = x.col[1] = x.col[2] = x.col[3] = 255;
        if (uv0) x.uv0[0] = hp::vtxComponent(v, *uv0, 0, bigEndian), x.uv0[1] = hp::vtxComponent(v, *uv0, 1, bigEndian);
        if (uv1) x.uv1[0] = hp::vtxComponent(v, *uv1, 0, bigEndian), x.uv1[1] = hp::vtxComponent(v, *uv1, 1, bigEndian);
        if (skinVinf || skinInline)
            for (int k = 0; k < 4; ++k) {
                const uint16_t l = skinVinf ? vinf[8 * i + uint32_t(k)] : rawByte(v, *bi, k);
                x.bidx[k] = float(palette && l < palette->size() ? (*palette)[l] : l);
                x.bwgt[k] = (skinVinf ? vinf[8 * i + 4 + uint32_t(k)] : rawByte(v, *bw, k)) / 255.0f;
            }
    }
    const uint32_t ni = std::min<uint32_t>(h.numIndices, idxCount);
    o.idx.clear();
    o.idx.reserve(ni);
    for (uint32_t k = 0; k + 2 < ni; k += 3)
        for (uint32_t e = 0; e < 3; ++e) {
            const uint32_t i = idxBigEndian ? hp::be16(idx + 2 * (k + e)) : hp::le16(idx + 2 * (k + e));
            if (i >= nv) return false;
            o.idx.push_back(i);
        }
    return true;
}

bool readSubMesh(const hp::Cooked& c, const hp::SubMesh& sm, SubMeshVerts& o) {
    if (sm.medg) {
        if (sm.medg->codec == kCodecEdge) {
            hp::Bytes hold;
            const uint8_t* p = c.payload(*sm.medg, hold);
            if (!sm.medg->external) hold.assign(p, p + sm.medg->payloadSize());
            return readHedg(hold, sm.header, o);
        }
        auto g = hp::MeshItem::decode(c.raw, sm);   // (an original MEDG)
        if (!g) return false;
        fromGeometry(*g, o);
        return true;
    }
    if (!sm.mvtx || !sm.midx) return false;
    hp::Bytes vh, ih;
    const uint8_t* vp = c.payload(*sm.mvtx, vh);
    size_t vn = sm.mvtx->payloadSize();
    const bool hvtx = sm.mvtx->codec == kCodecVtx;
    if (hvtx) {   // 'HVTX', u32 1, u32 vertices, u16 stride, u16 attributes, 8 bytes per attribute, the vertices
        if (vn < 16 || std::memcmp(vp, "HVTX", 4) != 0) return false;
        const size_t at = 16 + size_t(hp::le16(vp + 14)) * 8;
        if (at > vn) return false;
        vp += at, vn -= at;
    }
    const uint8_t* ip = c.payload(*sm.midx, ih);
    uint32_t ic = sm.midx->payloadSize() / 2;
    const bool hidx = sm.midx->codec == kCodecIdx;
    if (hidx) {   // 'HIDX', u32 1, u32 count, u32 primitive, the u16 indices
        if (sm.midx->payloadSize() < 16 || std::memcmp(ip, "HIDX", 4) != 0) return false;
        ic = hp::le32(ip + 8), ip += 16;
        if (16 + size_t(ic) * 2 > sm.midx->payloadSize()) return false;
    }
    std::vector<uint16_t> pal;
    if (sm.mpal) pal = hp::MeshItem::palette(c.raw, *sm.mpal);
    const uint8_t* vinf = sm.vinf && !sm.vinf->external ? &c.raw[sm.vinf->payloadOffset()] : nullptr;
    return readPlain(vp, vn, !hvtx, ip, ic, !hidx, sm.header, vinf, vinf ? sm.vinf->payloadSize() : 0, sm.mpal ? &pal : nullptr, o);
}

// OUTL (the cel outline, FORMATS.md "OUTL"): a mesh carries one OUTL per sub-mesh, in the sub-meshes' order (the OUTL
// handler 0x3edbf8 appends one outline batch per OUTL and ties it to sub-mesh "batch count - 1"); each holds OTLH (u8
// ver, u16 numBatches = its OUTB pieces, f32 vertScale, u8 isSkinned: 0x3edd54) and per OUTB piece OUTA (u8 ver, u16
// numVerts, u16 numEdges, u8 isSkinned: 0x3eded4), OUTV (s16 x3 per vertex x vertScale / 32767), OUTE (u16 x4 per
// edge), OUTO / OUTW (u8 x4 bones / weights per vertex). The named fields are little-endian, the arrays as the PPU reads
// them (big-endian); an edge list that only makes sense the other way round is taken that way. (A sub-mesh without an
// outline has an OTLH with numBatches 0: Bentley's, Sly's and Carmelita's eyes, the last sub-mesh of their meshes.)
// The batch's fade start (0x3edbf8): 15 m, or, when the sub-mesh's material is SlyCharacter / SlyCharacter2, that
// material's parameter word 4 (+0x7c -> +0x10; 0 without parameters).
void readOutline(const hp::Cooked& C, const std::vector<const hp::CookedChunk*>& outls, const std::vector<int>& subPrim, const Level& L,
                 std::vector<Model::OutlineBatch>& out, const std::string& name) {
    auto le16 = [](const uint8_t* p) { return uint16_t(p[0] | p[1] << 8); };
    auto be16 = [](const uint8_t* p) { return uint16_t(p[0] << 8 | p[1]); };
    for (size_t oi = 0; oi < outls.size(); ++oi) {
        const hp::CookedChunk& outl = *outls[oi];
        const int prim = oi < subPrim.size() ? subPrim[oi] : -1;
        float fadeStart = 15.0f;
        if (prim >= 0 && prim < int(L.prims.size())) {
            const int mi = L.prims[size_t(prim)].material;
            if (mi >= 0 && mi < int(L.materials.size()) && L.materials[size_t(mi)].src) {
                const hp::Material& m = *L.materials[size_t(mi)].src;
                const std::string fam = m.familyName();
                if (fam == "SlyCharacter" || fam == "SlyCharacter2") {
                    fadeStart = 0;
                    if (m.extra.size() > 4) std::memcpy(&fadeStart, &m.extra[4], 4);
                    if (!std::isfinite(fadeStart)) fadeStart = 0;
                }
            }
        }
        float scale = 0;
        for (const auto& c : outl.children) {
            hp::Bytes hold;
            if (c.name() == "OTLH" && c.payloadSize() >= 8) {
                const uint8_t* p = C.payload(c, hold);
                std::memcpy(&scale, p + 3, 4);   // (u8 ver, u16 numBatches, then the float, little-endian like the u16)
                continue;
            }
            if (c.name() != "OUTB") continue;
            Model::OutlineBatch b;
            b.prim = prim, b.fadeStart = fadeStart;
            uint32_t nv = 0, ne = 0;
            const hp::CookedChunk *cv = nullptr, *ce = nullptr, *co = nullptr, *cw = nullptr;
            for (const auto& k : c.children) {
                hp::Bytes h;
                if (k.name() == "OUTA" && k.payloadSize() >= 5) {
                    const uint8_t* p = C.payload(k, h);
                    nv = le16(p + 1), ne = le16(p + 3);
                } else if (k.name() == "OUTV") cv = &k;
                else if (k.name() == "OUTE") ce = &k;
                else if (k.name() == "OUTO") co = &k;
                else if (k.name() == "OUTW") cw = &k;
            }
            if (!nv || !ne || !cv || !ce || cv->payloadSize() < nv * 6 || ce->payloadSize() < ne * 8 || scale <= 0) continue;
            hp::Bytes hv, he, ho, hw;
            const uint8_t* pv = C.payload(*cv, hv);
            const uint8_t* pe = C.payload(*ce, he);
            b.v.resize(nv);
            for (uint32_t i = 0; i < nv; ++i)
                for (int k = 0; k < 3; ++k) b.v[i][size_t(k)] = float(int16_t(be16(pv + 6 * i + 2 * k))) * scale / 32767.0f;
            for (int pass = 0; pass < 2; ++pass) {
                bool ok = true;
                b.e.resize(ne);
                for (uint32_t i = 0; i < ne && ok; ++i)
                    for (int k = 0; k < 4; ++k) {
                        const uint16_t x = pass == 0 ? be16(pe + 8 * i + 2 * k) : le16(pe + 8 * i + 2 * k);
                        if (x >= nv) ok = false;
                        b.e[i][size_t(k)] = x;
                    }
                if (ok) break;
                if (pass == 1) b.e.clear();
            }
            if (b.e.empty()) continue;
            if (co && cw && co->payloadSize() >= nv * 4 && cw->payloadSize() >= nv * 4) {
                const uint8_t* po = C.payload(*co, ho);
                const uint8_t* pw = C.payload(*cw, hw);
                b.bone.resize(nv), b.weight.resize(nv);
                for (uint32_t i = 0; i < nv; ++i)
                    for (int k = 0; k < 4; ++k) {
                        b.bone[i][size_t(k)] = po[4 * i + uint32_t(k)], b.weight[i][size_t(k)] = pw[4 * i + uint32_t(k)];
                        if (b.weight[i][size_t(k)]) b.maxBone = std::max(b.maxBone, int(b.bone[i][size_t(k)]));
                    }
            }
            out.push_back(std::move(b));
        }
        if (static const bool dbg = std::getenv("BENTLEY_AGL_OUTLINE_DEBUG") != nullptr; dbg)
            std::fprintf(stderr, "outline %s OUTL %zu prim %d scale %.3f fade %.2f\n", name.c_str(), oi, prim, scale, fadeStart);
    }
    if (static const bool dbg = std::getenv("BENTLEY_AGL_OUTLINE_DEBUG") != nullptr; dbg)
        for (const auto& b : out) {
            int maxBone = -1;
            for (const auto& o : b.bone) maxBone = std::max({maxBone, int(o[0]), int(o[1]), int(o[2]), int(o[3])});
            double el = 0, emax = 0, diag = 0, wsum = 0;
            int open = 0;
            std::array<float, 3> lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
            for (const auto& v : b.v)
                for (int k = 0; k < 3; ++k) lo[size_t(k)] = std::min(lo[size_t(k)], v[size_t(k)]), hi[size_t(k)] = std::max(hi[size_t(k)], v[size_t(k)]);
            for (int k = 0; k < 3; ++k) diag += double(hi[size_t(k)] - lo[size_t(k)]) * (hi[size_t(k)] - lo[size_t(k)]);
            for (const auto& e : b.e) {
                double d = 0;
                for (int k = 0; k < 3; ++k) d += double(b.v[e[0]][size_t(k)] - b.v[e[1]][size_t(k)]) * (b.v[e[0]][size_t(k)] - b.v[e[1]][size_t(k)]);
                el += std::sqrt(d), emax = std::max(emax, std::sqrt(d)), open += e[2] == e[3];
            }
            for (const auto& w : b.weight) wsum += w[0] + w[1] + w[2] + w[3];
            std::fprintf(stderr, "outline %s piece prim %d fade %.2f verts %zu edges %zu skinned %d max bone %d diag %.2f edge mean %.3f max %.3f open %d wsum %.1f\n", name.c_str(), b.prim, b.fadeStart, b.v.size(), b.e.size(),
                         int(!b.bone.empty()), maxBone, std::sqrt(diag), b.e.empty() ? 0 : el / double(b.e.size()), emax, open, b.weight.empty() ? 0.0 : wsum / double(b.weight.size()));
        }
}

// ---------------------------------------------------------------- textures from the install
// A level texture (TGTF: its HTEX stored form, or the original GTF) to the GPU with the original's mip levels: DXT1/3/5
// as their blocks where the GPU samples them (TexturesCompressed), else each level decoded to RGBA8 (phones); the
// uncompressed formats (A8R8G8B8, R5G6B5, ...) converted to RGBA8 per level from HTEX's linear little-endian pixels.
// BENTLEY_AGL_TEXTURES=legacy: level 0 decoded and the chain made by the GPU (the renderer before the native data).
GLenum s3tcOf(uint8_t base) { return base == 0x86 ? 0x83F1 : base == 0x87 ? 0x83F2 : 0x83F3; }   // GL_COMPRESSED_RGBA_S3TC_DXT1/3/5
bool legacyTextures() {
    static const bool on = [] { const char* m = std::getenv("BENTLEY_AGL_TEXTURES"); return m && !std::strcmp(m, "legacy"); }();
    return on;
}
bool hasAlpha(const hp::Image& im) {
    for (size_t i = 3; i < im.rgba.size(); i += 4)
        if (im.rgba[i] != 255) return true;
    return false;
}
bool uploadTextureData(const uint8_t* p, size_t n, bool installed, const std::string& name, Texture& t) {
    const uint8_t* g = p;
    size_t gn = n;
    if (installed) {
        if (n < 16 || std::memcmp(p, "HTEX", 4) != 0) return false;
        g += 16, gn -= 16;
    }
    const auto gtf = hp::Gtf::parse(g, gn);
    if (!gtf || gtf->textures.empty()) return false;
    const hp::GtfTexture& tx = gtf->textures[0];
    if (!tx.width || !tx.height || tx.dataOffset >= gn) return false;
    const uint32_t W = tx.width, H = tx.height;
    auto levelSrc = [&](int l, size_t* avail) {
        size_t o = tx.dataOffset;
        for (int k = 0; k < l; ++k) o += tx.levelSize(k);
        *avail = o < gn ? gn - o : 0;
        return g + o;
    };
    int full = 1;
    for (uint32_t s = std::max(W, H); s > 1; s >>= 1) ++full;
    t.format = tx.base();
    const auto tu = Clock::now();
    if (legacyTextures()) {
        size_t avail = 0;
        const uint8_t* src = levelSrc(0, &avail);
        auto im = hp::decodeTextureLevel(src, avail, tx, W, H, installed);
        if (!im) return false;
        glGenTextures(1, &t.id);
        glBindTexture(GL_TEXTURE_2D, t.id);
        glTexStorage2D(GL_TEXTURE_2D, full, GL_RGBA8, GLsizei(W), GLsizei(H));
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, GLsizei(W), GLsizei(H), GL_RGBA, GL_UNSIGNED_BYTE, im->rgba.data());
        glGenerateMipmap(GL_TEXTURE_2D);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        for (uint32_t w = W, h = H;; w = std::max(1u, w / 2), h = std::max(1u, h / 2)) {
            g_stats.textureBytes += size_t(w) * h * 4;
            if (w == 1 && h == 1) break;
        }
        t.levels = uint8_t(full), t.w = uint16_t(W), t.h = uint16_t(H), t.alpha = hasAlpha(*im);
        g_stats.uploadMs += msSince(tu);
        return true;
    }
    // the original's levels (face 0 of a cube map; a linear texture with a row pitch of its own: level 0 only)
    int levels = std::clamp<int>(tx.mipmaps, 1, full);
    if (!tx.dxt() && tx.linear() && tx.pitch && tx.pitch != W * uint32_t(tx.bytesPerPixel())) levels = 1;
    if (tx.dimension != 2) levels = 1;
    for (int l = 0; l < levels; ++l) {   // (only the levels the data holds)
        size_t avail = 0;
        levelSrc(l, &avail);
        if (avail < tx.levelSize(l) && !(l == 0 && !tx.dxt())) {
            levels = l;
            break;
        }
    }
    if (levels < 1) return false;
    const bool blocks = tx.dxt() && TexturesCompressed();
    std::vector<hp::Image> decoded;
    if (!blocks) {   // (decode first: a texture that does not decode gets no GL object, as before)
        for (int l = 0; l < levels; ++l) {
            size_t avail = 0;
            const uint8_t* src = levelSrc(l, &avail);
            auto im = hp::decodeTextureLevel(src, avail, tx, std::max(1u, W >> l), std::max(1u, H >> l), installed);
            if (!im) {
                if (l == 0) return false;
                levels = l;
                break;
            }
            decoded.push_back(std::move(*im));
        }
    }
    glGenTextures(1, &t.id);
    glBindTexture(GL_TEXTURE_2D, t.id);
    if (blocks) {
        const GLenum fmt = s3tcOf(tx.base());
        glTexStorage2D(GL_TEXTURE_2D, levels, fmt, GLsizei(W), GLsizei(H));
        for (int l = 0; l < levels; ++l) {
            size_t avail = 0;
            const uint8_t* src = levelSrc(l, &avail);
            const size_t size = tx.levelSize(l);
            glCompressedTexSubImage2D(GL_TEXTURE_2D, l, 0, 0, GLsizei(std::max(1u, W >> l)), GLsizei(std::max(1u, H >> l)), fmt, GLsizei(size), src);
            g_stats.textureBytes += size;
        }
        t.compressed = true;
        if (hashBuffers()) {   // (the alpha flag for DumpLevel: decoded only then)
            size_t avail = 0;
            const uint8_t* src = levelSrc(0, &avail);
            if (auto im = hp::decodeTextureLevel(src, avail, tx, W, H, installed)) t.alpha = hasAlpha(*im);
        }
    } else {
        glTexStorage2D(GL_TEXTURE_2D, levels, GL_RGBA8, GLsizei(W), GLsizei(H));
        for (int l = 0; l < levels; ++l) {
            const hp::Image& im = decoded[size_t(l)];
            glTexSubImage2D(GL_TEXTURE_2D, l, 0, 0, GLsizei(im.w), GLsizei(im.h), GL_RGBA, GL_UNSIGNED_BYTE, im.rgba.data());
            g_stats.textureBytes += size_t(im.w) * im.h * 4;
        }
        t.alpha = hasAlpha(decoded[0]);
    }
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, levels > 1 ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    t.levels = uint8_t(levels), t.w = uint16_t(W), t.h = uint16_t(H);
    if (const char* dump = std::getenv("BENTLEY_AGL_DUMPTEX"); dump && name.find(dump) != std::string::npos) {   // (debug: level 0 decoded)
        size_t avail = 0;
        const uint8_t* src = levelSrc(0, &avail);
        if (auto im = hp::decodeTextureLevel(src, avail, tx, W, H, installed)) {
            const hp::Bytes png = hp::encodePng(*im);
            if (FILE* f = std::fopen(("tex_" + name + ".png").c_str(), "wb")) std::fwrite(png.data(), 1, png.size(), f), std::fclose(f);
        }
    }
    g_stats.uploadMs += msSince(tu);
    return true;
}

bool uploadTexture(const uint8_t* p, size_t n, bool installed, const std::string& name, Texture& t) {
    const size_t before = g_stats.textureBytes;
    const bool ok = uploadTextureData(p, n, installed, name, t);
    if (t.id) GpuTrack(GpuKind::Texture, t.id, g_stats.textureBytes - before);
    return ok;
}

// the emitters (EMIT) and their EINS instances: the definitions from their EMPC records (EMPH, EPIB, EPNM, EPUV, EPCT,
// EPTS, EPTR: FORMATS.md, the readers 0x3f25ac ...), the emitted object a SlyParticle material (emitObjType 0) or a
// mesh (1: emitObjHash = a GLOD meshHash)
void readEmitters(const hp::Level& S, const std::map<uint32_t, int>& materialByHash, Level& L) {
    std::map<uint32_t, int> defByHash;
    std::map<uint32_t, int> modelByMesh;
    for (const auto& [gh, g] : S.geoms)
        if (!g.lods.empty())
            if (auto it = L.modelByGeom.find(gh); it != L.modelByGeom.end()) modelByMesh.emplace(g.lods[0].first, it->second);
    for (const auto& [hash, recs] : S.emitterParams) {
        EmitterDef d;
        if (auto h = S.emitters.find(hash); h != S.emitters.end()) d.name = h->second.str("name");
        constexpr float kDeg = 0.017453292f;
        float uvSpeed = 0;
        for (const hp::Record& r : recs) {
            if (r.tag == "EMPH") {
                // (0x3c9888 clamps the four variances to [0, 0.75])
                auto var = [](float v) { return v > 0 ? std::min(v, 0.75f) : 0.0f; };
                d.ttl = r.f("ttl"), d.ttlVar = var(r.f("ttlVar")), d.rate = r.f("emitRate"), d.rateVar = var(r.f("emitRateVar"));
                d.objHash = r.u("emitObjHash"), d.objType = uint8_t(r.u("emitObjType")), d.renderFlags = uint8_t(r.u("renderFlags"));
                d.processClass = uint8_t(r.u("processClass")), d.alignment = uint8_t(r.u("alignment"));
                d.meshHash[0] = r.u("emitMeshHash0"), d.meshHash[1] = r.u("emitMeshHash1"), d.meshHash[2] = r.u("emitMeshHash2");
                d.ptlNearZCull = r.f("ptlNearZCull"), d.ptlFarZCull = r.f("ptlFarZCull"), d.farCull = r.f("emitFarZCull");
                d.farFade = std::max(r.f("emitFarZFadeDist"), 1.0f);
                d.burstDelay = r.f("burstEmitDelay"), d.burstDelayVar = var(r.f("burstEmitDelayVar"));
                d.burstDuration = r.f("burstEmitDuration"), d.burstDurationVar = var(r.f("burstEmitDurationVar"));
                d.ring = std::min(256, std::max(1, int(d.rate * d.ttl)));
                d.worldSpace = (d.renderFlags & 0x04) != 0, d.inherit = (d.renderFlags & 0x08) ? 1.0f : 0.0f;
                d.alwaysStep = (d.renderFlags & 0x10) != 0;
                d.prewarm = (d.renderFlags & 0x20) != 0 || d.processClass == 1;   // (0x467c54 sets the bit for class 1)
            } else if (r.tag == "EPIB") {
                // 0x3f2838: type 0 (sphere) / 1 (box), flags bit 0 picks the surface variant
                const bool surface = (r.u("flags") & 1) != 0;
                d.hasEpib = true;
                d.volume = uint8_t((r.u("type") == 1 ? 2 : 0) + (r.u("type") == 1 ? !surface : surface));
                d.speed = r.f("speed"), d.speedVar = r.f("speedVar");
                const float ox = r.f("axisOfstX"), sx = r.f("axisSpreadX"), oz = r.f("axisOfstZ"), sz = r.f("axisSpreadZ");
                d.hasSpread = ox != 0 || sx != 0 || oz != 0 || sz != 0;
                d.angleX0 = (ox - sx * 0.5f) * kDeg, d.spreadX = sx * kDeg, d.angleZ0 = (oz - sz * 0.5f) * kDeg, d.spreadZ = sz * kDeg;
                const auto sz3 = r.v3("size");
                d.radius = sz3[0];
                for (int k = 0; k < 3; ++k) d.half[size_t(k)] = sz3[size_t(k)] * 0.5f;
            } else if (r.tag == "EPNM" || r.tag == "EPMN") {
                d.force = r.v3("force"), d.noForceTime = r.tag == "EPNM" ? r.f("noForceTime") : 0.0f;
            } else if (r.tag == "EPUV") {
                d.uvMode = uint8_t(r.u("mode"));
                if (d.uvMode > 4) d.uvMode = 0;
                d.frames = r.f("numFrameX"), d.invFrames = d.frames != 0 ? 1 / d.frames : 1, uvSpeed = r.f("speed");
                if (d.uvMode == 2) d.frameRate = uvSpeed / d.frames;
                if (d.uvMode == 3) d.pingFrames = (d.frames - 1) * 2, d.frameRate = uvSpeed / d.pingFrames;
            } else if (r.tag == "EPCT" || r.tag == "EPTC") {
                d.hasColour = true;
                const float in = r.f("alphaFadeIn"), out = r.f("alphaFadeOut");
                d.fadeInK = in > 0 ? d.ttl / in : 1e8f, d.fadeOutK = out > 0 ? d.ttl / out : 1e8f;
                if (r.tag == "EPCT") d.shade256 = uint16_t(int64_t(r.f("shadeVariance") * 256));
                for (size_t i = 0; const auto* v = r.get("RGBA" + std::to_string(i)); ++i)
                    if (d.colours.size() < 16) d.colours.push_back({uint8_t(v->u >> 24), uint8_t(v->u >> 16), uint8_t(v->u >> 8), uint8_t(v->u)});
            } else if (r.tag == "EPTS") {
                d.hasScale = true, d.scaleVar = std::clamp(r.f("variance"), 0.0f, 1.0f);
                for (size_t i = 0; const auto* v = r.get("Scale" + std::to_string(i)); ++i)
                    if (d.scales.size() < 16) d.scales.push_back(v->f[0]);
            } else if (r.tag == "EPTR") {
                d.hasSpin = true;
                auto ax = r.v3("axis");
                const float l2 = ax[0] * ax[0] + ax[1] * ax[1] + ax[2] * ax[2];
                if (l2 == 0) ax = {0, 0, 1};
                else for (auto& c : ax) c /= std::sqrt(l2);
                d.spinAxis = ax;
                d.spinAxisType = ax == std::array<float, 3>{1, 0, 0} ? 0 : ax == std::array<float, 3>{0, 1, 0} ? 1 : ax == std::array<float, 3>{0, 0, 1} ? 2 : 3;
                d.spinVar = std::clamp(r.f("variance"), -1.0f, 1.0f);
                d.angleRange = std::clamp(r.f("initialAngleRange"), 0.0f, 359.999f) / 360;
                d.spinRandomDir = r.u("randomDirEnable") != 0;
                std::vector<float> keys;
                for (size_t i = 0; const auto* v = r.get("Rot" + std::to_string(i)); ++i)
                    if (keys.size() < 16) keys.push_back(v->f[0]);
                // the reader keeps up to 16 keys (a single one twice), then the cumulative angle at min(n + 1, 16) ends:
                // a key is the turn (degrees) over its segment of the life
                const size_t n = keys.size();
                if (n == 1) keys.push_back(keys[0]);
                const size_t count = std::min<size_t>(n + 1, 16);
                float sum = 0;
                for (size_t j = 0; j < count; ++j) {
                    d.spinCum.push_back(sum * kDeg);
                    if (j < keys.size()) sum += keys[j];
                }
            } else if (r.tag == "EPCP") {
                d.bounce = r.f("bounce");
                for (int i = 0; i < 6; ++i)
                    if (const auto* v = r.get("planes" + std::to_string(i)); v && v->f[3] != 0) d.planes.push_back({v->f[0], v->f[1], v->f[2], v->f[3]});
            }
        }
        if (d.scales.size() == 1) d.scales.push_back(d.scales[0]);
        if (d.hasColour && d.colours.empty()) d.colours = {{255, 255, 255, 255}, {255, 255, 255, 255}};
        if (d.colours.size() == 1) d.colours.push_back(d.colours[0]);
        if (std::getenv("BENTLEY_AGL_EMITDEFS")) {
            std::string tags;
            for (const hp::Record& r : recs) tags += r.tag + (r.tag == "EPUV" ? "(" + std::to_string(r.u("mode")) + ")" : "") + " ";
            std::fprintf(stderr, "emitdef %-40s obj %u rf 0x%02x pc %u align %u | %s\n", d.name.c_str(), d.objType, d.renderFlags, d.processClass,
                         d.alignment, tags.c_str());
        }
        if (d.objType == 0) {
            if (auto m = materialByHash.find(d.objHash); m != materialByHash.end()) d.material = m->second;
            if (std::getenv("BENTLEY_AGL_EMITDEFS") && d.material >= 0 && L.materials[size_t(d.material)].src) {
                const auto& src = *L.materials[size_t(d.material)].src;
                std::fprintf(stderr, "emitmat %-40s %s words", d.name.c_str(), FamilyName(L.materials[size_t(d.material)].family));
                for (uint32_t w : src.extra) std::fprintf(stderr, " %08x", w);
                std::fprintf(stderr, "\n");
            }
            // 0x3c9198: the quad's half-extent factors from the texture's aspect; the EPUV reader narrows the width
            // to a frame and scales both so the larger is 1
            if (d.material >= 0 && L.materials[size_t(d.material)].src)
                if (auto t = L.textureByHash.find(L.materials[size_t(d.material)].src->diffuseHash); t != L.textureByHash.end()) {
                    const Texture& tx = L.textures[size_t(t->second)];
                    const float mx = float(std::max(tx.w, tx.h));
                    if (mx > 0) d.aspect[0] = float(tx.w) / mx, d.aspect[1] = float(tx.h) / mx;
                }
            if (d.uvMode != 0) {
                d.aspect[0] *= d.invFrames;
                const float mx = std::max(d.aspect[0], d.aspect[1]);
                if (mx > 0) d.aspect[0] /= mx, d.aspect[1] /= mx;
            }
        } else {
            if (auto m = modelByMesh.find(d.objHash); m != modelByMesh.end()) d.model = m->second;
            d.models.push_back(d.model);
            for (uint32_t h : d.meshHash) {
                if (!h) break;
                const auto m = modelByMesh.find(h);
                d.models.push_back(m != modelByMesh.end() ? m->second : -1);
            }
        }
        defByHash[hash] = int(L.emitterDefs.size());
        L.emitterDefs.push_back(std::move(d));
    }
    for (size_t i = 0; i < S.instances.size(); ++i) {
        const hp::Instance& in = S.instances[i];
        if (in.kind != "EINS") continue;
        auto it = defByHash.find(in.defHash);
        if (it == defByHash.end()) continue;
        const EmitterDef& d = L.emitterDefs[size_t(it->second)];
        if (d.rate <= 0 || d.ttl <= 0 || (d.material < 0 && d.model < 0)) continue;
        EmitterState e;
        e.name = in.name, e.world = fromTransform(S.world(in));
        e.def = it->second, e.lightGroup = in.lightGroup;
        e.sceneIndex = int(i);
        e.ttl = d.ttl, e.rate = d.rate, e.farCull = d.farCull, e.material = d.material;
        e.moving = d.speed != 0 || d.force[0] != 0 || d.force[1] != 0 || d.force[2] != 0;
        // (0x400 without 0x01: a prefab's part at the origin, its entity places it; 0x401 / 0x411: the level's own,
        // shown from the start: the street's weather grid STATICParticle_AirDebrisExterior)
        e.entityOwned = hp::Level::entityOwned(in) && !(in.flags & 0x01);
        e.visible = !e.entityOwned;
        // An enabled child of a parked prefab is visible only in the placed copies.
        for (int parent = in.parent, depth = 0; e.visible && parent >= 0 && depth < 64; ++depth) {
            const hp::Instance& ancestor = S.instances[size_t(parent)];
            if ((ancestor.flags & 0x401) == 0x400) e.visible = false;
            parent = ancestor.parent;
        }
        // (an EINS of the HUD's render pass 0x20: hidden until the game shows it in the HUD pass -- the prize zoom's
        // STATICParticle_PrizeSparklesA / B under STATIC_PrizeSparkles, FUN_002ed470 vf28(1, 1); ours stepped and drew
        // them at the scene's origin)
        if (in.renderPass == kHudRenderPass) e.hud = true, e.visible = false;
        L.emitters.push_back(std::move(e));
    }
}

// a light's flicker table (TAG2 type 0x83a25112) as 0x45b9b0 reads it into the record (RENDER.md "Light flicker"):
// the mode, offset, amplitude (stored as amplitude - offset), period (0 clears the offset), the jitter, the random
// start and the camera range (point / spot lights only: ambient and directional ones get 10000 and are never gated)
void readLightFlicker(const hp::Bytes& raw, const hp::Instance& in, LightState& l) {
    if (!in.chunk) return;
    for (const auto& k : in.chunk->children) {
        if (k.name() != "TAG2" || k.payloadOffset() + k.payloadSize() > raw.size()) continue;
        Tag2 t;
        if (!ParseTag2(&raw[k.payloadOffset()], k.payloadSize(), t) || t.type != 0x83a25112u) continue;
        LightState::Flicker& f = l.flicker;
        f = {};
        f.on = true;
        f.mode = t.u32(0x35d6d9d4u, 0);
        f.offset = t.f(0xa4bde666u, 0);
        if (t.has(0xef8ee9b0u)) f.amp = t.f(0xef8ee9b0u, 0) - f.offset;
        if (t.has(0xa669f794u)) {
            f.period = t.f(0xa669f794u, 0);
            if (f.period == 0) f.offset = 0;
        }
        f.jitter = t.f(0x4f725384u, 0);
        f.randomStart = t.has(0x8106136cu) && t.u8(0x8106136cu, 0) != 0;
        if (l.type < 2) {
            f.range = 10000, f.range2 = 1e8f, f.inner2 = 1e8f;
        } else {
            f.range = t.f(0xa350b65fu, 25);
            f.range2 = f.range * f.range, f.inner2 = (f.range - 5) * (f.range - 5);
        }
        InitLightFlicker(l);
        return;
    }
}

// the level instances' procedural motion (0x45e348 reads the instance's TAG2 tables: rotation 0xd044899a,
// position 0x805f94ed); RENDER.md "Procedural motion"
// FUN_0045ce30 loads the spline tag and FUN_0045ed70 anchors it to the placed instance.
std::optional<ProcSpline> readProcSpline(const hp::Level& S, const Tag2& tag, const Mat4& placement) {
    ProcSpline path;
    path.curve = LoadSceneSpline(S, tag.u32(0x00255c25u, 0));   // Path
    if (path.curve.segments.empty()) return std::nullopt;
    path.inversePlacement = placement.inverseAffine();
    path.initialParameter = path.curve.Closest(placement.point({0, 0, 0}));
    path.origin = path.curve.Sample(path.initialParameter);
    path.phase = tag.f(0x273c260fu, 0);   // StartTime
    const float duration = tag.f(0xb7ea3d94u, 0);   // Duration
    path.cyclesPerSecond = duration > 0 ? 1.0f / duration : 0.0f;
    path.delay = path.delayLeft = tag.f(0x03dec163u, 0);   // Delay
    return path;
}

void readProcAnims(const hp::Level& S, const hp::Bytes& raw, Level& L) {
    std::map<int, int> bySceneIndex;   // scene instance -> render instance
    for (int i = 0; i < int(L.instances.size()); ++i)
        if (L.instances[size_t(i)].sceneIndex >= 0) bySceneIndex[L.instances[size_t(i)].sceneIndex] = i;
    // the tags' property hashes per axis (x, y, z): ping-pong, offset, amplitude, period, start time, delay, random start
    static const uint32_t rotKeys[3][7] = {{0x687c6cc5u, 0xa42f1faeu, 0x0887cb68u, 0xa5db30dcu, 0x3dda4514u, 0x5f872ae8u, 0xfccbce07u},
                                           {0x4a5a3664u, 0xabe0c50du, 0x626335a9u, 0xad8cd63bu, 0x97b5af55u, 0xf46bdda9u, 0x047d7366u},
                                           {0x2c380003u, 0xb3926a6cu, 0xbc3e9feau, 0xb53e7b9au, 0xf1911996u, 0x8950906au, 0x0c2f18c5u}};
    static const char* const axisName[3] = {"X", "Y", "Z"};
    auto channel = [](const Tag2& t, const uint32_t k[7], ProcChannel& c) {
        if (!t.has(k[3]) && !t.has(k[2]) && !t.has(k[1])) return;
        c.pingPong = t.u8(k[0], 0) != 0;
        c.offset = t.f(k[1], 0), c.amplitude = t.f(k[2], 0), c.period = t.f(k[3], 0), c.startTime = t.f(k[4], 0), c.delay = t.f(k[5], 0);
        if (c.pingPong) c.amplitude *= 0.5f;
        if (c.period == 0) c.offset = 0;
        c.randomStart = t.u8(k[6], 0) != 0;
        c.restart();
        c.active = c.time != 0 || c.period != 0 || c.delay != 0 || c.offset != 0 || (c.amplitude != 0 && c.amplitude != 360);
    };
    std::map<int, int> animOf;   // render instance -> its ProcAnim
    for (int si = 0; si < int(S.instances.size()); ++si) {
        const hp::Instance& in = S.instances[size_t(si)];
        if (!in.chunk) continue;
        const auto ri = bySceneIndex.find(si);
        if (ri == bySceneIndex.end()) continue;
        ProcAnim a;
        a.base = L.instances[size_t(ri->second)].world;
        float cullDist = -1;
        int offScreenPriority = 0;
        bool any = false;
        for (const auto& k : in.chunk->children) {
            if (k.name() != "TAG2" || k.payloadOffset() + k.payloadSize() > raw.size()) continue;
            Tag2 t;
            if (!ParseTag2(&raw[k.payloadOffset()], k.payloadSize(), t)) continue;
            if (t.type != 0xd044899au && t.type != 0x805f94edu && t.type != 0xa4244b56u) continue;
            if (t.u8(0x3ecc2a7cu, 0)) continue;   // "disabled"
            // FUN_0045e348 checks rotation, position and spline in that order.
            const int priority = t.type == 0xd044899au ? 3 : t.type == 0x805f94edu ? 2 : 1;
            if (priority > offScreenPriority && t.has(0x9e0593d2u)) {
                a.updateOffScreen = t.u8(0x9e0593d2u, 0) != 0;
                offScreenPriority = priority;
            }
            cullDist = std::max(cullDist, t.f(0xa350b65fu, -1));
            if (t.type == 0xa4244b56u) {
                a.path = readProcSpline(S, t, a.base);
                continue;
            }
            for (int ax = 0; ax < 3; ++ax) {
                if (t.type == 0xd044899au) channel(t, rotKeys[ax], a.rot[ax]);
                else {
                    uint32_t keys[7];
                    static const char* const f[7] = {"PosPingPong", "PosOffset", "PosAmplitude", "PosPeriod", "PosStartTime", "PosDelay", "PosRandomStart"};
                    for (int j = 0; j < 7; ++j) keys[j] = hp::xmbHash(std::string(axisName[ax]) + f[j]);
                    channel(t, keys, a.pos[ax]);
                }
            }
        }
        for (int ax = 0; ax < 3; ++ax) any = any || a.rot[ax].active || a.pos[ax].active;
        if (!any && !a.path) continue;
        if (cullDist >= 0) a.cullDist = cullDist;
        a.instance = ri->second;
        a.templ = hp::Level::entityOwned(in) && !(in.flags & 0x01);
        L.instances[size_t(ri->second)].procAnim = int(L.procAnims.size());
        animOf[ri->second] = int(L.procAnims.size());
        L.procAnims.push_back(std::move(a));
    }
    if (L.procAnims.empty()) return;
    // the instances under an animated one move with it (the nearest animated ancestor)
    for (const auto& [si, ri] : bySceneIndex) {
        if (animOf.count(ri)) continue;
        if (hp::Level::entityOwned(S.instances[size_t(si)]) && !(S.instances[size_t(si)].flags & 0x01)) continue;   // (entities move their parts)
        for (int p = S.instances[size_t(si)].parent, guard = 0; p >= 0 && guard < 64; p = S.instances[size_t(p)].parent, ++guard) {
            const auto pr = bySceneIndex.find(p);
            if (pr == bySceneIndex.end()) continue;
            const auto pa = animOf.find(pr->second);
            if (pa == animOf.end()) continue;
            ProcAnim& a = L.procAnims[size_t(pa->second)];
            a.followers.push_back({ri, a.base.inverse() * L.instances[size_t(ri)].world});
            break;
        }
    }
}

// STATIC_EnvProps (FUN_003ba858): the TAG2 of the instance named 0x73730754 whose type is 0xb525bca3
void readEnvProps(const hp::Level& S, const hp::Bytes& raw, EnvProps& env) {
    for (const auto& in : S.instances) {
        if (in.nameHash != 0x73730754u || !in.chunk) continue;
        for (const auto& k : in.chunk->children) {
            if (k.name() != "TAG2" || k.payloadOffset() + k.payloadSize() > raw.size()) continue;
            Tag2 t;
            if (!ParseTag2(&raw[k.payloadOffset()], k.payloadSize(), t) || t.type != 0xb525bca3u) continue;
            env.found = true;
            env.cameraFov = t.f(0x91b5cb68u, 0);   // CameraFov
            for (int i = 0; i < 6; ++i) {           // AmbCubeColor0..5
                const uint32_t c = t.u32(0xed882bd8u + uint32_t(i), 0);
                if (!t.has(0xed882bd8u + uint32_t(i))) continue;
                for (int j = 0; j < 4; ++j) env.ambCube[i][j] = float((c >> (24 - 8 * j)) & 0xff) / 255.0f;
            }
            // the two fog sets: enable (byte), start, end, colour (alpha: the maximum)
            static const uint32_t enable[2] = {0x2781b8b0u, 0x2781b8afu}, start[2] = {0xce12c35du, 0xce12c35cu},
                                  end[2] = {0x37bfda70u, 0x37bfda6fu}, colour[2] = {0xbbdf536cu, 0xbbdf536bu};
            for (int s = 0; s < 2; ++s) {
                EnvProps::Fog& f = env.fog[s];
                f.enable = t.u8(enable[s], 0) != 0;
                f.start = t.f(start[s], f.start), f.end = t.f(end[s], f.end);
                const uint32_t c = t.u32(colour[s], 0);
                for (int j = 0; j < 4; ++j) f.colour[j] = float((c >> (24 - 8 * j)) & 0xff) / 255.0f;
            }
            // the shadow-map light's colour (FUN_003ba858: 0xd010c0a7, bytes R G B A / 255 -> the light's +0x30..+0x3c)
            if (t.has(0xd010c0a7u)) {
                const uint32_t c = t.u32(0xd010c0a7u, 0);
                for (int j = 0; j < 4; ++j) env.shadowColour[j] = float((c >> (24 - 8 * j)) & 0xff) / 255.0f;
                env.hasShadowColour = true;
            }
            return;
        }
    }
}
// STATIC_LightRays (FUN_003ba858): the instance named 0xda6022ee with a TAG2 table of type "GodRays" (0x368dcbe5):
// colour 0x1c3928be, density 0x875820c8, weight 0x98643678, decay 0x3de9f9a, exposure 0xbbd96d07 (the defaults: the
// game's own when a property is missing); the light: the instance's position, the radius its GeomDef's bounds
void readGodRays(const hp::Level& S, const hp::Bytes& raw, const Level& L, GodRays& g) {
    for (const auto& in : S.instances) {
        if (in.nameHash != 0xda6022eeu || !in.chunk) continue;
        for (const auto& k : in.chunk->children) {
            if (k.name() != "TAG2" || k.payloadOffset() + k.payloadSize() > raw.size()) continue;
            Tag2 t;
            if (!ParseTag2(&raw[k.payloadOffset()], k.payloadSize(), t) || t.type != 0x368dcbe5u) continue;
            g.enable = true;
            g.density = t.f(0x875820c8u, g.density), g.weight = t.f(0x98643678u, g.weight);
            g.decay = t.f(0x03de9f9au, g.decay), g.exposure = t.f(0xbbd96d07u, g.exposure);
            if (t.has(0x1c3928beu)) {
                const uint32_t c = t.u32(0x1c3928beu, 0xffffffffu);
                for (int j = 0; j < 4; ++j) g.colour[j] = float((c >> (24 - 8 * j)) & 0xff) / 255.0f;
            }
            const hp::Transform w = S.world(in);
            g.pos = w.p;
            auto m = L.modelByGeom.find(in.defHash);
            if (m != L.modelByGeom.end()) {
                const Model& M = L.models[size_t(m->second)];
                float d2 = 0;
                for (int i = 0; i < 3; ++i) d2 += (M.bboxMax[size_t(i)] - M.bboxMin[size_t(i)]) * (M.bboxMax[size_t(i)] - M.bboxMin[size_t(i)]);
                g.radius = 0.5f * std::sqrt(d2);
            }
            if (std::getenv("BENTLEY_AGL_DEBUG"))
                std::printf("godrays: pos %.1f %.1f %.1f radius %.1f density %.3f weight %.3f decay %.3f exposure %.3f colour %.3f %.3f %.3f %.3f\n",
                            g.pos[0], g.pos[1], g.pos[2], g.radius, g.density, g.weight, g.decay, g.exposure, g.colour[0], g.colour[1], g.colour[2], g.colour[3]);
            return;
        }
    }
}
}  // namespace

Level::~Level() {
    WaitForJobs();
    for (auto& t : textures)
        if (t.id) GpuUntrack(GpuKind::Texture, t.id), glDeleteTextures(1, &t.id);
    for (auto& p : prims) {
        if (p.vao) GpuUntrack(GpuKind::VertexArray, p.vao), glDeleteVertexArrays(1, &p.vao);
        if (p.vbo) GpuUntrack(GpuKind::Buffer, p.vbo), glDeleteBuffers(1, &p.vbo);
        if (p.ibo) GpuUntrack(GpuKind::Buffer, p.ibo), glDeleteBuffers(1, &p.ibo);
    }
}

bool PlaceModel(Level& L, const std::string& geomName, float x, float y, float z, float yaw, int shade) {
    auto it = L.modelByGeom.find(hp::xmbHash(geomName));
    if (it == L.modelByGeom.end()) return false;
    InstanceState s;
    s.model = it->second;
    s.name = geomName + "@placed";
    for (int k = 0; k < 3; ++k) s.cubeScale[k] = float(shade) / 255.0f;
    s.lightGroup = L.models[size_t(s.model)].lightGroup ? L.models[size_t(s.model)].lightGroup : 0xffffffffu;
    const float c = std::cos(yaw * 3.14159265f / 180.0f), sn = std::sin(yaw * 3.14159265f / 180.0f);
    s.world.m = {c, 0, -sn, 0, 0, 1, 0, 0, sn, 0, c, 0, x, y, z, 1};
    L.instances.push_back(s);
    return true;
}

void SetLevelSettings(Level& L, const LevelSettings& settings) {
    L.settings = settings;
    // The level DOF setup clamps these before the layer split and blur passes.
    L.settings.dof.passes = std::clamp(settings.dof.passes, 1, 4);
    L.settings.dof.range = std::clamp(settings.dof.range, 0.01f, 999.0f);
    L.settings.envProps = L.env.found;
}

bool SetBones(Level& L, int instance, const float* rows, int count) {
    if (instance < 0 || instance >= int(L.instances.size()) || count <= 0) return false;
    InstanceState& in = L.instances[size_t(instance)];
    const size_t need = size_t(count) * 12;
    // (the palette keeps its place while its size does not change)
    if (in.boneRow < 256 * 3 || (size_t(in.boneRow - 256 * 3) * 4 + need) > L.bones.size()) {
        in.boneRow = 256 * 3 + int(L.bones.size() / 4);
        L.bones.resize(L.bones.size() + need);
    }
    std::memcpy(&L.bones[size_t(in.boneRow - 256 * 3) * 4], rows, need * 4);
    L.bonesDirty = true;
    return true;
}

void ReuseInstance(Level& L, int slot, const InstanceState& state) {
    if (slot < 0 || slot >= int(L.instances.size())) return;
    const int row = L.instances[size_t(slot)].boneRow;
    L.instances[size_t(slot)] = state;
    L.instances[size_t(slot)].boneRow = row;
}

bool SetOutline(Level& L, int instance, const float rgba[4], float width) {
    if (instance < 0 || instance >= int(L.instances.size())) return false;
    InstanceState& in = L.instances[size_t(instance)];
    for (int k = 0; k < 4; ++k) in.outlineColour[k] = rgba[k];
    in.outlineWidth = width;
    return true;
}

bool SetMaterialColour(Level& L, uint32_t materialHash, const uint8_t rgba[4]) {
    bool any = false;
    for (MaterialState& m : L.materials)
        if (m.src && m.src->nameHash == materialHash) std::memcpy(m.colour, rgba, 4), m.colourSet = true, any = true;
    return any;
}
bool SetPropTextureColour(Level& L, uint32_t geometryHash, uint32_t textureHash, const uint8_t rgba[4]) {
    const auto model = L.modelByGeom.find(geometryHash);
    if (model == L.modelByGeom.end()) return false;
    auto texture = L.draw.level.textures.find(textureHash);
    if (texture == L.draw.level.textures.end()) {
        // Script texture names may omit the extension in the cooked texture table.
        texture = std::find_if(L.draw.level.textures.begin(), L.draw.level.textures.end(), [&](const auto& entry) {
            const std::string_view name = entry.second.name;
            return hp::xmbHash(name.substr(0, name.rfind('.'))) == textureHash;
        });
    }
    if (texture == L.draw.level.textures.end()) return false;
    auto& tint = L.models[size_t(model->second)].textureColours[texture->first];
    std::copy_n(rgba, tint.size(), tint.begin());
    return true;
}
bool SetMaterialWords(Level& L, int instance, uint32_t materialHash, const float* words, int count) {
    if (instance < 0 || instance >= int(L.instances.size()) || count < 0) return false;
    InstanceState& in = L.instances[size_t(instance)];
    for (auto& [h, w] : in.materialWords)
        if (h == materialHash) return w.assign(words, words + count), true;
    in.materialWords.emplace_back(materialHash, std::vector<float>(words, words + count));
    return true;
}

const CameraState* Level::camera(const std::string& want) const {
    const uint32_t h = hp::xmbHash(want);
    for (const auto& c : cameras)
        if (c.nameHash == h || c.name == want) return &c;
    return nullptr;
}

// original cooked bytes (the viewer, tools): the generic chunk parse, every leaf in its original form
std::unique_ptr<Level> LoadLevel(const std::vector<uint8_t>& bytes, const LoadOptions& options, std::string* error) {
    const auto t0 = Clock::now();
    hp::Cooked c;
    try {
        c = hp::Cooked::parse(bytes);
    } catch (const std::exception& e) {
        if (error) *error = e.what();
        return nullptr;
    }
    const double parseMs = msSince(t0);
    auto L = LoadCooked(std::move(c), options, error);
    g_stats.parseMs += parseMs, g_stats.totalMs += parseMs;
    return L;
}

std::unique_ptr<Level> LoadCooked(hp::Cooked cooked, const LoadOptions& options, std::string* error) {
    auto L = std::make_unique<Level>();
    g_stats = LoadStats{};
    const auto tStart = Clock::now();
    auto tPhase = tStart;
    auto phase = [&](double& into) {
        into += msSince(tPhase);
        tPhase = Clock::now();
    };
    try {
        L->cooked = std::move(cooked);
        L->draw = hp::LevelDraw::build(L->cooked, options.entityOwned, options.onlyGeom, /*decode*/ false);
        phase(g_stats.sceneMs);
        if (options.onlyGeom.empty()) L->draw.addEmittedModels(L->cooked, /*decode*/ false);
    } catch (const std::exception& e) {
        if (error) *error = e.what();
        return nullptr;
    }
    const hp::Level& S = L->draw.level;
    const hp::Cooked& C = L->cooked;

    // textures: the original's levels, DXT as blocks where the GPU samples them (uploadTexture)
    for (const auto& [hash, ref] : S.textures) {
        Texture t;
        if (ref.tgtf) {
            hp::Bytes hold;
            try {
                const uint8_t* p = C.payload(*ref.tgtf, hold);
                uploadTexture(p, ref.tgtf->payloadSize(), ref.tgtf->codec == kCodecGtf, ref.name, t);
            } catch (const std::exception&) {
            }
        }
        L->textureByHash[hash] = int(L->textures.size());
        L->textures.push_back(t);
    }
    phase(g_stats.texturesMs);
    auto tex = [&](uint32_t h) -> GLuint {
        auto it = L->textureByHash.find(h);
        return it == L->textureByHash.end() ? 0 : L->textures[size_t(it->second)].id;
    };

    // materials: render state as the material build function sets it (0x3d67e8, RENDER.md "Render state")
    std::map<uint32_t, int> materialByHash;
    for (const auto& [hash, m] : S.materials) {
        MaterialState s;
        s.src = &m;
        s.family = FamilyOf(m.shaderTypeHash);
        s.diffuse = tex(m.diffuseHash), s.env = tex(m.envMapHash), s.normal = tex(m.normalMapHash), s.specular = tex(m.specularMapHash),
        s.decal = tex(m.decalMapHash);
        switch (m.blendMode) {
            case 1: s.blend = true, s.blendSrc = GL_ONE, s.blendDst = GL_ZERO; break;   // blending on, destination ZERO
            case 2: s.blend = true, s.blendSrc = GL_SRC_ALPHA, s.blendDst = GL_ONE_MINUS_SRC_ALPHA; break;
            case 3: s.blend = true, s.blendSrc = GL_SRC_ALPHA, s.blendDst = GL_ONE; break;
            case 4: s.blend = true, s.blendSrc = GL_SRC_ALPHA, s.blendDst = GL_ONE, s.blendEq = GL_FUNC_REVERSE_SUBTRACT; break;
            default: break;
        }
        s.cull = m.cullMode != 2;
        s.depthTest = m.flags & 0x08;
        s.depthWrite = m.flags & 0x10;
        s.alphaTest = m.flags & 0x20;
        s.visible = m.flags & 0x02;
        s.bucket = bucketOf(m.sortLayer);
        s.wrapS = wrapOf(m.clampModeU), s.wrapT = wrapOf(m.clampModeV);
        for (size_t i = 0; i < m.extra.size() && i < 8; ++i) std::memcpy(&s.params[i], &m.extra[i], 4);
        InitMaterialAnim(s);
        materialByHash[hash] = int(L->materials.size());
        L->materials.push_back(s);
    }

    phase(g_stats.materialsMs);
    // geometry: one vertex / index buffer per sub-mesh of LOD 0, read from the install's buffers (readSubMesh). The
    // FUN_003c9888 passes the first sub-mesh of each selected particle mesh to FUN_003c8fb8.
    // Keep that sub-mesh on the CPU for BuildParticles.
    std::set<uint32_t> emittedMeshes;
    for (const auto& [h, recs] : S.emitterParams)
        for (const hp::Record& r : recs)
            if (r.tag == "EMPH" && r.u("emitObjType") == 1) {
                emittedMeshes.insert(r.u("emitObjHash"));
                for (const char* k : {"emitMeshHash0", "emitMeshHash1", "emitMeshHash2"})   // (the particles' other meshes)
                    if (const uint32_t h = r.u(k)) emittedMeshes.insert(h);
            }
    for (auto& [geomHash, model] : L->draw.models) {
        const bool keepCpu = model.def && !model.def->lods.empty() && emittedMeshes.count(model.def->lods[0].first);
        Model M;
        M.geomHash = geomHash;
        if (model.def) {
            M.name = model.def->name;
            M.lightGroup = model.def->lightGroup;
            M.bboxMin = model.def->bboxMin, M.bboxMax = model.def->bboxMax;
        }
        // every LOD's sub-meshes (GLOD records in order: LOD 0 goes to M.prims as before, the others to M.lods[i]; the
        // draw picks one per instance and frame, RENDER.md "LOD")
        const size_t lodCount = model.def ? model.def->lods.size() : 0;
        if (model.def) {
            M.lods.resize(lodCount);
            for (size_t li = 0; li < lodCount; ++li) M.lods[li].switchDist = model.def->lods[li].second;
            // (0x44fbf0: the fade range 0 -> 1, clamped to 1e-5 .. 100; minNearFadeAlpha < 0 -> the default, clamped 0 .. 1;
            // the GeomDef's sphere radius (0x421bc0): half the bbox's diagonal)
            const float fr = model.def->nearZFadeRange == 0 ? 1.0f : model.def->nearZFadeRange;
            M.fadeRange = std::clamp(fr, 1e-5f, 100.0f);
            M.nearFadeDist = model.def->nearZFadeDist;
            M.minNearAlpha = std::clamp(model.def->minNearFadeAlpha < 0 ? 0.0f : model.def->minNearFadeAlpha, 0.0f, 1.0f);
            float d2 = 0;
            for (int k = 0; k < 3; ++k) d2 += (M.bboxMax[size_t(k)] - M.bboxMin[size_t(k)]) * (M.bboxMax[size_t(k)] - M.bboxMin[size_t(k)]);
            M.radius = 0.5f * std::sqrt(d2);
        }
        std::map<int, std::vector<Vertex>> skinCheckVerts;   // (BENTLEY_AGL_OUTLINE_SKINCHECK)
        for (size_t li = 0; li < std::max<size_t>(lodCount, 1); ++li) {
        std::optional<hp::MeshItem> item;
        if (li < lodCount)
            if (auto mi = S.meshes.find(model.def->lods[li].first); mi != S.meshes.end()) item = hp::MeshItem::parse(C.raw, *mi->second);
        std::vector<int>& lodPrims = li == 0 ? M.prims : M.lods[li].prims;
        std::vector<int> subPrim;   // (each sub-mesh's prim, -1 if it did not load; the outline's batches)
        for (const auto& sm : item ? item->subMeshes : std::vector<hp::SubMesh>{}) {
            subPrim.push_back(-1);
            SubMeshVerts g;
            bool ok = false;
            try {
                ok = readSubMesh(C, sm, g);
                if (static const char* dbg = std::getenv("BENTLEY_DBG_VCOL"); dbg && ok && M.name.find(dbg) != std::string::npos)
                    for (size_t q = 0; q < g.v.size() && q < 6; ++q)
                        std::fprintf(stderr, "vcol %s %zu: %d %d %d %d medg %d\n", M.name.c_str(), q, g.v[q].col[0], g.v[q].col[1], g.v[q].col[2], g.v[q].col[3], sm.medg ? 1 : 0);
            } catch (const std::exception&) {
            }
            if (!ok) {
                ++L->draw.decodeFailures;
                continue;
            }
            const hp::Material* mat = nullptr;
            if (auto mt = S.materials.find(sm.header.materialHash); mt != S.materials.end()) mat = &mt->second;
            const bool shadow = (mat && std::string(mat->familyName()) == "SlyShadowMap") || (sm.medg && !g.uv0 && !g.normal);
            if (g.v.empty() || g.idx.empty()) continue;
            if (keepCpu && li == 0 && subPrim.size() == 1) {
                hp::LevelDraw::Prim dp;
                dp.material = mat, dp.shadow = shadow;
                hp::MeshGeometry& geo = dp.geo;
                geo.material = sm.header.materialHash;
                for (const Vertex& x : g.v) {
                    geo.pos.push_back({x.pos[0], x.pos[1], x.pos[2]});
                    if (g.normal) geo.nrm.push_back({x.nrm[0], x.nrm[1], x.nrm[2]});
                    if (g.tangent) geo.tan.push_back({x.tan[0], x.tan[1], x.tan[2]}), geo.bin.push_back({x.bin[0], x.bin[1], x.bin[2]});
                    if (g.colour) geo.col.push_back({x.col[0], x.col[1], x.col[2], x.col[3]});
                    if (g.uv0) geo.uv[0].push_back({x.uv0[0], x.uv0[1]});
                    if (g.uv1) geo.uv[1].push_back({x.uv1[0], x.uv1[1]});
                    if (g.skinned)
                        geo.joints.push_back({uint16_t(x.bidx[0]), uint16_t(x.bidx[1]), uint16_t(x.bidx[2]), uint16_t(x.bidx[3])}),
                            geo.weights.push_back({x.bwgt[0], x.bwgt[1], x.bwgt[2], x.bwgt[3]});
                }
                geo.indices = g.idx;
                model.prims.push_back(std::move(dp));
            }
            float lo[3]{1e30f, 1e30f, 1e30f}, hi[3]{-1e30f, -1e30f, -1e30f};
            for (const Vertex& o : g.v)
                for (int k = 0; k < 3; ++k) lo[k] = std::min(lo[k], o.pos[k]), hi[k] = std::max(hi[k], o.pos[k]);
            Prim P;
            P.hasNormal = g.normal, P.hasTangent = g.tangent, P.hasColor = g.colour, P.hasUv1 = g.uv1;
            P.skinned = g.skinned;
            P.shadow = shadow;
            for (int k = 0; k < 3; ++k) P.sphere[size_t(k)] = 0.5f * (lo[k] + hi[k]), P.boxMin[size_t(k)] = lo[k], P.boxMax[size_t(k)] = hi[k];
            P.sphere[3] = 0.5f * std::sqrt((hi[0] - lo[0]) * (hi[0] - lo[0]) + (hi[1] - lo[1]) * (hi[1] - lo[1]) + (hi[2] - lo[2]) * (hi[2] - lo[2]));
            if (mat)
                if (auto it = materialByHash.find(mat->nameHash); it != materialByHash.end()) P.material = it->second;
            uploadPrim(g.v, g.idx, P);
            if (static const bool chk = std::getenv("BENTLEY_AGL_OUTLINE_SKINCHECK") != nullptr; chk) skinCheckVerts[int(L->prims.size())] = g.v;
            subPrim.back() = int(L->prims.size());
            lodPrims.push_back(int(L->prims.size()));
            L->prims.push_back(P);
        }
        if (item && !item->outlines.empty()) readOutline(C, item->outlines, subPrim, *L, li == 0 ? M.outline : M.lods[li].outline, M.name + (li ? " lod " + std::to_string(li) : ""));
        if (!skinCheckVerts.empty()) {
            // (developers: each outline vertex against the nearest vertex of its sub-mesh: position and bones)
            for (const auto& b : li == 0 ? M.outline : M.lods[li].outline) {
                auto it = skinCheckVerts.find(b.prim);
                if (it == skinCheckVerts.end() || b.bone.empty()) continue;
                int same = 0, n = 0;
                double dsum = 0;
                for (size_t i = 0; i < b.v.size(); ++i) {
                    float best = 1e30f;
                    const Vertex* bv = nullptr;
                    for (const Vertex& x : it->second) {
                        const float d = (x.pos[0] - b.v[i][0]) * (x.pos[0] - b.v[i][0]) + (x.pos[1] - b.v[i][1]) * (x.pos[1] - b.v[i][1]) + (x.pos[2] - b.v[i][2]) * (x.pos[2] - b.v[i][2]);
                        if (d < best) best = d, bv = &x;
                    }
                    if (!bv) continue;
                    ++n, dsum += std::sqrt(best);
                    // the dominant bone of each
                    int ob = 0, mb = 0;
                    for (int k = 1; k < 4; ++k) {
                        if (b.weight[i][size_t(k)] > b.weight[i][size_t(ob)]) ob = k;
                        if (bv->bwgt[k] > bv->bwgt[mb]) mb = k;
                    }
                    same += int(b.bone[i][size_t(ob)]) == int(bv->bidx[mb]);
                    if (i < 3) std::fprintf(stderr, "skincheck %s v%zu outl bones %d %d %d %d w %d %d %d %d | mesh %g %g %g %g w %.2f %.2f %.2f %.2f\n", M.name.c_str(), i, b.bone[i][0], b.bone[i][1], b.bone[i][2], b.bone[i][3], b.weight[i][0], b.weight[i][1], b.weight[i][2], b.weight[i][3], bv->bidx[0], bv->bidx[1], bv->bidx[2], bv->bidx[3], bv->bwgt[0], bv->bwgt[1], bv->bwgt[2], bv->bwgt[3]);
                }
                std::fprintf(stderr, "skincheck %s prim %d verts %d mean dist %.4f same dominant bone %.1f %%\n", M.name.c_str(), b.prim, n, n ? dsum / n : 0.0, n ? 100.0 * same / n : 0.0);
            }
            skinCheckVerts.clear();
        }
        }
        // a shadow caster (GEOH shadowType != 0): its shadowLOD's sub-meshes go into the shadow map (RENDER.md "Shadows")
        if (model.def && model.def->shadowType) M.shadowLod = int(std::min<size_t>(model.def->shadowLOD, std::max<size_t>(lodCount, 1) - 1));
        if (static const bool sd = std::getenv("BENTLEY_AGL_SHADOW_DEBUG") != nullptr; sd && model.def) {   // (developers: the casters' GEOH fields)
            std::string per;
            for (size_t li = 0; li < std::max<size_t>(M.lods.size(), 1); ++li) {
                int sh = 0, n = 0;
                for (int pi : M.lodPrims(int(li))) ++n, sh += L->prims[size_t(pi)].shadow ? 1 : 0;
                per += " L" + std::to_string(li) + ":" + std::to_string(n) + "/" + std::to_string(sh);
            }
            std::fprintf(stderr, "shadowdef %s type %u lod %u/%zu extrude %u zcull %.1f caster lod %d prims(all/shadow)%s\n", M.name.c_str(), model.def->shadowType,
                         model.def->shadowLOD, model.def->lods.size(), model.def->shadowExtrusionLength, double(model.def->shadowZCullDist), M.shadowLod, per.c_str());
        }
        if (static const char* md = std::getenv("BENTLEY_AGL_MODEL_DEBUG"); md && *md && M.name.find(md) != std::string::npos)
            for (int pi : M.prims) {   // (developers: a model's prims, their materials and families)
                const Prim& P = L->prims[size_t(pi)];
                const MaterialState* ms = P.material >= 0 ? &L->materials[size_t(P.material)] : nullptr;
                std::fprintf(stderr, "model %s prim %d count %u material %s family %s blend %d %x %x bucket %d visible %d sphere (%.2f %.2f %.2f %.2f)\n", M.name.c_str(), pi,
                             P.indexCount, ms && ms->src ? ms->src->name.c_str() : "-", ms ? FamilyName(ms->family) : "-", ms ? int(ms->blend) : -1,
                             ms ? unsigned(ms->blendSrc) : 0u, ms ? unsigned(ms->blendDst) : 0u, ms ? ms->bucket : -1, ms ? int(ms->visible) : -1, P.sphere[0], P.sphere[1], P.sphere[2], P.sphere[3]);
            }
        if (static const bool lodDebug = std::getenv("BENTLEY_AGL_LOD_DEBUG") != nullptr; lodDebug && M.lods.size() > 1) {
            std::fprintf(stderr, "lodtable %s radius %.3f fade %.2f/%.2f", M.name.c_str(), M.radius, M.fadeRange, M.nearFadeDist);
            for (size_t li = 0; li < M.lods.size(); ++li) {
                std::fprintf(stderr, " | %g:", M.lods[li].switchDist);
                for (int pi : li == 0 ? M.prims : M.lods[li].prims) std::fprintf(stderr, " %u", L->prims[size_t(pi)].indexCount);
            }
            std::fputc('\n', stderr);
        }
        L->modelByGeom[geomHash] = int(L->models.size());
        L->models.push_back(std::move(M));
    }
    L->cooked.fetch = nullptr;   // (the install's level may go: everything external is on the GPU now)
    phase(g_stats.geometryMs);
    // instances (world transforms resolved through the parents)
    for (const auto& item : L->draw.items) {
        const hp::Instance& in = S.instances[size_t(item.instance)];
        InstanceState s;
        auto it = L->modelByGeom.find(item.geom);
        if (it == L->modelByGeom.end()) continue;
        s.model = it->second;
        s.nameHash = in.nameHash, s.flags = in.flags, s.name = in.name;
        s.sceneIndex = item.instance;
        s.world = fromTransform(item.world);
        s.renderPass = in.renderPass;
        s.fogGroup = in.fogGroup;
        s.sortOffset = in.sortOffset;
        s.lightGroup = in.lightGroup;
        if (!s.lightGroup) s.lightGroup = L->models[size_t(s.model)].lightGroup;   // (the GeomDef's when the instance has none)
        s.pvsHash = in.pvsHash;
        L->instances.push_back(s);
    }
    // the PVS regions (PVSR, 0x4655b4: the mask gets the region's own bit; FUN_00441378: the box rotated about its
    // centre, the AABB around it, the planes when the rotation is not the identity (each component within 1e-5))
    for (const hp::Record& r : S.pvsRegions) {
        PvsRegion g;
        g.id = uint8_t(r.u("regionID"));
        g.mask = r.u("visRegionsMask") | (1u << (g.id & 31));
        g.nameHash = r.u("nameHash");
        const auto mn = r.v3("minPoint"), mx = r.v3("maxPoint");
        const auto q = r.v4("rotation");
        const float ident[4]{0, 0, 0, 1};
        for (int k = 0; k < 4; ++k) g.rotated = g.rotated || std::fabs(q[size_t(k)] - ident[k]) >= 1e-5f;
        const float x = q[0], y = q[1], z = q[2], w = q[3];
        // (the rotation's columns: the box's axes)
        g.axis[0] = {1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w)};
        g.axis[1] = {2 * (x * y - z * w), 1 - 2 * (x * x + z * z), 2 * (y * z + x * w)};
        g.axis[2] = {2 * (x * z + y * w), 2 * (y * z - x * w), 1 - 2 * (x * x + y * y)};
        if (!g.rotated) g.axis = {{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};
        for (int k = 0; k < 3; ++k) g.centre[size_t(k)] = 0.5f * (mn[size_t(k)] + mx[size_t(k)]), g.half[size_t(k)] = 0.5f * (mx[size_t(k)] - mn[size_t(k)]);
        for (int k = 0; k < 3; ++k) {
            float e = 0;
            for (int a = 0; a < 3; ++a) e += std::fabs(g.axis[size_t(a)][size_t(k)]) * g.half[size_t(a)];
            g.lo[size_t(k)] = g.centre[size_t(k)] - e, g.hi[size_t(k)] = g.centre[size_t(k)] + e;
        }
        L->pvs.push_back(g);
    }

    // lights: LITH definitions placed by LINS instances
    for (const auto& in : S.instances) {
        if (in.kind != "LINS") continue;
        auto d = S.lights.find(in.defHash);
        if (d == S.lights.end()) continue;
        const hp::Record& r = d->second;
        LightState l;
        l.type = uint8_t(r.u("type")), l.model = uint8_t(r.u("lightModel"));
        l.lightGroup = r.u("lightGroup");
        l.nameHash = in.nameHash, l.name = in.name;
        // (0x400 without 0x01: a prefab's light at the prefab's origin; the level's own lights have 0x01, some of them
        // 0x400 as well: the ambient / key / fill lights 0x401 / 0x411)
        l.entityOwned = hp::Level::entityOwned(in) && !(in.flags & 0x01), l.enabled = !l.entityOwned;
        const uint32_t rgba = r.u("color");   // bytes R, G, B, A
        for (int k = 0; k < 4; ++k) l.colour[k] = float((rgba >> (24 - 8 * k)) & 0xff) / 255.0f;
        l.intensity = r.f("intensity");
        l.startAtten = r.f("startAtten"), l.endAtten = r.f("endAtten"), l.radius = r.f("radius");
        l.priority = uint8_t(r.u("priority")), l.fadeDist = r.f("fadeDist"), l.fadeRange = r.f("fadeRange");
        const hp::Transform w = S.world(in);
        l.pos = w.p;
        l.dir = w.z;   // the light shines along its z basis (RENDER.md "Lights")
        readLightFlicker(C.raw, in, l);
        L->lights.push_back(l);
    }
    readEnvProps(S, C.raw, L->env);
    readGodRays(S, C.raw, *L, L->godRays);
    readProcAnims(S, C.raw, *L);
    if (std::getenv("BENTLEY_AGL_TAGS"))   // (debug: every instance's TAG2 table)
        for (const auto& in : S.instances) {
            if (!in.chunk) continue;
            for (const auto& k : in.chunk->children) {
                if (k.name() != "TAG2" || k.payloadOffset() + k.payloadSize() > C.raw.size()) continue;
                Tag2 t;
                if (!ParseTag2(&C.raw[k.payloadOffset()], k.payloadSize(), t)) continue;
                std::fprintf(stderr, "tag2 %s %s type %08x:", in.kind.c_str(), in.name.c_str(), t.type);
                for (const auto& [h, ptr] : t.props) {
                    const size_t n = size_t((t.end ? t.end : ptr + 4) - ptr);
                    std::fprintf(stderr, " %08x=", h);
                    for (size_t b = 0; b < std::min<size_t>(n, 8); ++b) std::fprintf(stderr, "%02x", ptr[b]);
                }
                std::fprintf(stderr, "\n");
            }
        }
    readEmitters(S, materialByHash, *L);
    // cameras: CAMH definitions (the level's own: Camera_001 ...), placed by CMIS / or at their own basis
    for (const auto& [hash, r] : S.cameras) {
        CameraState c;
        c.name = r.str("name"), c.nameHash = hash, c.fovY = r.f("fov");
        c.world = fromTransform(hp::Transform::fromBasis(r.v3("xBasis"), r.v3("zBasis"), r.v3("pos"), {1, 1, 1}));
        L->cameras.push_back(c);
    }
    for (const auto& in : S.instances) {
        if (!S.cameras.count(in.defHash)) continue;
        CameraState c;
        const hp::Record& r = S.cameras.at(in.defHash);
        c.name = in.name, c.nameHash = in.nameHash, c.fovY = r.f("fov");
        c.world = fromTransform(S.world(in));
        L->cameras.push_back(c);
    }
    phase(g_stats.placeMs);
    g_stats.totalMs = msSince(tStart);
    g_stats.levelBytes = C.raw.size();
    g_stats.textures = int(L->textures.size()), g_stats.prims = int(L->prims.size()), g_stats.instances = int(L->instances.size());
    for (const auto& t : L->textures) g_stats.compressedTextures += t.compressed;
    if (const char* p = std::getenv("BENTLEY_AGL_DUMPLEVEL"); p && *p) DumpLevel(*L, p);
    return L;
}

LoadStats& MutableLoadStats() { return g_stats; }
const LoadStats& LastLoadStats() { return g_stats; }

bool DumpLevel(const Level& L, const std::string& path) {
    FILE* f = std::fopen(path.c_str(), "w");
    if (!f) return false;
    auto hex = [](const float* v, int n) {
        std::string s;
        char b[16];
        for (int i = 0; i < n; ++i) {
            uint32_t u;
            std::memcpy(&u, &v[i], 4);
            std::snprintf(b, sizeof b, "%s%08x", i ? "," : "", u);
            s += b;
        }
        return s;
    };
    std::map<GLuint, int> texIndex;
    for (size_t i = 0; i < L.textures.size(); ++i) texIndex[L.textures[i].id] = int(i);
    auto texOf = [&](GLuint id) { return id ? (texIndex.count(id) ? texIndex.at(id) : -2) : -1; };
    std::fprintf(f, "level %s: %zu textures, %zu materials, %zu prims, %zu models, %zu instances, %zu lights, %zu emitters, %zu cameras\n",
                 L.name.c_str(), L.textures.size(), L.materials.size(), L.prims.size(), L.models.size(), L.instances.size(), L.lights.size(),
                 L.emitters.size(), L.cameras.size());
    for (const auto& [hash, i] : L.textureByHash) {
        const Texture& t = L.textures[size_t(i)];
        std::fprintf(f, "texture %d %08x %ux%u alpha %d loaded %d\n", i, hash, t.w, t.h, int(t.alpha), int(t.id != 0));
    }
    for (size_t i = 0; i < L.materials.size(); ++i) {
        const MaterialState& m = L.materials[i];
        std::fprintf(f, "material %zu %s family %d tex %d %d %d %d %d blend %d %x %x %x depth %d %d alphaTest %d cull %d visible %d bucket %d wrap %x %x params %s\n", i,
                     m.src ? m.src->name.c_str() : "-", int(m.family), texOf(m.diffuse), texOf(m.env), texOf(m.normal), texOf(m.specular), texOf(m.decal),
                     int(m.blend), m.blendSrc, m.blendDst, m.blendEq, int(m.depthTest), int(m.depthWrite), int(m.alphaTest), int(m.cull), int(m.visible),
                     m.bucket, m.wrapS, m.wrapT, hex(m.params, 8).c_str());
    }
    for (size_t i = 0; i < L.prims.size(); ++i) {
        const Prim& p = L.prims[i];
        std::fprintf(f, "prim %zu v %u i %u mat %d n%d t%d c%d uv1 %d skin %d shadow %d sphere %s vb %08x ib %08x\n", i, p.vertexCount,
                     p.indexCount, p.material, int(p.hasNormal), int(p.hasTangent), int(p.hasColor), int(p.hasUv1), int(p.skinned), int(p.shadow),
                     hex(p.sphere.data(), 4).c_str(), p.vertexHash, p.indexHash);
    }
    for (size_t i = 0; i < L.models.size(); ++i) {
        const Model& m = L.models[i];
        std::string prims;
        for (int pi : m.prims) prims += " " + std::to_string(pi);
        std::fprintf(f, "model %zu %08x %s group %08x bbox %s %s shadow lod %d prims%s\n", i, m.geomHash, m.name.c_str(), m.lightGroup, hex(m.bboxMin.data(), 3).c_str(),
                     hex(m.bboxMax.data(), 3).c_str(), m.shadowLod, prims.c_str());
    }
    for (size_t i = 0; i < L.instances.size(); ++i) {
        const InstanceState& in = L.instances[i];
        std::fprintf(f, "instance %zu %s %08x flags %x model %d scene %d visible %d pass %u fog %u sort %d group %08x world %s\n", i, in.name.c_str(), in.nameHash,
                     in.flags, in.model, in.sceneIndex, int(in.visible), in.renderPass, in.fogGroup, in.sortOffset, in.lightGroup, hex(in.world.m.data(), 16).c_str());
    }
    for (const auto& l : L.lights)
        std::fprintf(f, "light %s %08x type %u model %u group %08x colour %s int %s atten %s %s r %s prio %u owned %d fade %s %s pos %s dir %s\n", l.name.c_str(), l.nameHash,
                     l.type, l.model, l.lightGroup, hex(l.colour, 4).c_str(), hex(&l.intensity, 1).c_str(), hex(&l.startAtten, 1).c_str(),
                     hex(&l.endAtten, 1).c_str(), hex(&l.radius, 1).c_str(), l.priority, int(l.entityOwned), hex(&l.fadeDist, 1).c_str(),
                     hex(&l.fadeRange, 1).c_str(), hex(l.pos.data(), 3).c_str(), hex(l.dir.data(), 3).c_str());
    for (const auto& e : L.emitters) {
        std::string keys;
        static const EmitterDef none;
        const EmitterDef& ed = e.def >= 0 ? L.emitterDefs[size_t(e.def)] : none;
        for (float v : ed.scales) keys += " s" + hex(&v, 1);
        for (const auto& c : ed.colours) {
            char b[16];
            std::snprintf(b, sizeof b, " c%02x%02x%02x%02x", c[0], c[1], c[2], c[3]);
            keys += b;
        }
        std::fprintf(f, "emitter %s world %s visible %d moving %d owned %d ttl %s rate %s far %s mat %d%s\n", e.name.c_str(), hex(e.world.m.data(), 16).c_str(),
                     int(e.visible), int(e.moving), int(e.entityOwned), hex(&e.ttl, 1).c_str(), hex(&e.rate, 1).c_str(), hex(&e.farCull, 1).c_str(), e.material,
                     keys.c_str());
    }
    for (const auto& c : L.cameras)
        std::fprintf(f, "camera %s %08x fov %s world %s\n", c.name.c_str(), c.nameHash, hex(&c.fovY, 1).c_str(), hex(c.world.m.data(), 16).c_str());
    std::fprintf(f, "env found %d fov %s cube %s fog %d %s %s %s / %d %s %s %s\n", int(L.env.found), hex(&L.env.cameraFov, 1).c_str(), hex(&L.env.ambCube[0][0], 24).c_str(),
                 int(L.env.fog[0].enable), hex(&L.env.fog[0].start, 1).c_str(), hex(&L.env.fog[0].end, 1).c_str(), hex(L.env.fog[0].colour, 4).c_str(),
                 int(L.env.fog[1].enable), hex(&L.env.fog[1].start, 1).c_str(), hex(&L.env.fog[1].end, 1).c_str(), hex(L.env.fog[1].colour, 4).c_str());
    std::fclose(f);
    return true;
}

}  // namespace agl
