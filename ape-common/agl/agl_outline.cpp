// Agl: the characters' cel outlines (the original's outline layer, AGL_PS3_OUTLINE_LAYER: RENDER.md "Cel outlines").
// Every drawn instance whose mesh has an OUTL record gets its silhouette edges drawn as thin dark lines. The original
// queues each such instance from the draw list (0x3d42f4 / 0x3d40d8 -> FUN_003c7f80 -> 0x3c76a0, an SPU job,
// ape_job_aa0100) and draws the edges the job finds with LineOutline_V / LineOutline: GL lines and points of the same
// vertices (round joins), gvColor (0.098, 0.098, 0.098, 1), alpha blended, depth tested and written, the depth that of
// a point 0.05 m further away (gfBiasParams (0.05, 0, 1, -0.98)), point size 1.8 at 1280x720 (RPCS3 rsx_aeDmid2 /
// rf1 arcade, re-decoded with the point size: 2.25 x 0.8 within the job's full-width distance). Ours: the edges whose
// two triangles face opposite ways from the eye (OUTE: each edge's two ends and the far vertex of each triangle), as
// camera-facing ribbons 1.8 px wide (scaled with the height), extended by half their width at both ends for the joins,
// pushed 0.05 m back along the view ray, queued with WorldTrianglesLate (alpha blended, depth tested, written).
// On the Switch (AGL_OUTLINE_LANES) the lines of the usual colour are worked out with NEON on every free core (agl_jobs.h), as quads.
#include "agl_internal.h"
#include "agl_jobs.h"
#include "agl_parallel.h"

#if defined(CANE_DEKO3D) && defined(__ARM_NEON)
#define AGL_OUTLINE_LANES 1
#include <arm_neon.h>
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace agl {

namespace {
using V3 = std::array<float, 3>;
V3 sub(const V3& a, const V3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
V3 add(const V3& a, const V3& b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
V3 mul(const V3& a, float k) { return {a[0] * k, a[1] * k, a[2] * k}; }
float dot(const V3& a, const V3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
V3 cross(const V3& a, const V3& b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
V3 norm(const V3& a) {
    const float l = std::sqrt(dot(a, a));
    return l > 1e-12f ? mul(a, 1.0f / l) : V3{0, 0, 0};
}
// a bone palette row (the GPU buffer's layout: 256 identity bones, then Level::bones)
bool boneRows(const Level& L, int row, float out[12]) {
    if (row < 256 * 3) {
        const float id[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
        std::copy(id, id + 12, out);
        return true;
    }
    const size_t at = size_t(row - 256 * 3) * 4;
    if (at + 12 > L.bones.size()) return false;
    std::copy(L.bones.begin() + long(at), L.bones.begin() + long(at + 12), out);
    return true;
}
// (kept between frames: no allocation per frame once grown; one list and scratch per helper chunk, joined in
// order into the first)
std::vector<HudVertex> g_outlineTris;
struct OutlineChunk {
    std::vector<HudVertex> tris;
    std::vector<V3> skinned;
};
std::vector<OutlineChunk> g_outlineChunks;

#if defined(AGL_OUTLINE_LANES)
struct Bone { float32x4_t c[4]; };   // columns; the fourth lanes 0
struct OutlineWork {
    const Model::OutlineBatch* batch;
    size_t palette, bones;   // its first bone in g_palette and their number; 0 bones: one matrix for every vertex
    float halfWidth;         // half the line's width at view depth 1
    float depth[4];          // the view depth of an eye-relative point: the plane
};
std::vector<Bone> g_palette;
std::vector<OutlineWork> g_work;
std::vector<std::vector<float>> g_quads;   // per piece of work, the corners (12 floats a line)
std::vector<uint32_t> g_quadCount;
float g_outlineEye[3];

inline float32x4_t yzx(float32x4_t v) { return __builtin_shufflevector(v, v, 1, 2, 0, 3); }
inline float32x4_t cross(float32x4_t a, float32x4_t b) { return yzx(vmlsq_f32(vmulq_f32(a, yzx(b)), yzx(a), b)); }
// {a.b, c.d}
inline float32x2_t dots(float32x4_t a, float32x4_t b, float32x4_t c, float32x4_t d) {
    const float32x4_t s = vpaddq_f32(vmulq_f32(a, b), vmulq_f32(c, d));
    return vpadd_f32(vget_low_f32(s), vget_high_f32(s));
}
// 1 / sqrt(x), two Newton steps
inline float32x2_t invSqrt(float32x2_t x) {
    float32x2_t e = vrsqrte_f32(x);
    e = vmul_f32(e, vrsqrts_f32(vmul_f32(x, e), e));
    return vmul_f32(e, vrsqrts_f32(vmul_f32(x, e), e));
}
const std::array<float, 256> g_weight = [] {
    std::array<float, 256> w{};
    for (int k = 0; k < 256; ++k) w[size_t(k)] = float(k) / 255.0f;
    return w;
}();

// A batch's lines: its vertices relative to the eye, then the test and the ribbon of BuildCelOutlines for each edge.
void outlineLines(const OutlineWork& w, std::vector<float>& out, uint32_t& count) {
    const auto& b = w.batch->geometry;
    static thread_local std::vector<float32x4_t> at;
    at.resize(b.vertices.size());
    // (the instance's place apart from the bones': the weights may add up to a little less than 1)
    const Bone* const palette = &g_palette[w.palette];
    const float32x4_t place = palette->c[3], zero = vdupq_n_f32(0);
    auto through = [&](const Bone& m, const auto& v, float32x4_t origin) {
        return vaddq_f32(place, vmlaq_n_f32(vmlaq_n_f32(vmlaq_n_f32(origin, m.c[0], v[0]), m.c[1], v[1]), m.c[2], v[2]));
    };
    if (!w.bones) {
        for (size_t i = 0; i < b.vertices.size(); ++i) at[i] = through(*palette, b.vertices[i], zero);
    } else
        for (size_t i = 0; i < b.vertices.size(); ++i) {
            const auto& weight = b.weights[i];
            const auto& bone = b.bones[i];
            if (weight[0] == 255 && bone[0] < w.bones) {
                const Bone& m = palette[1 + size_t(bone[0])];
                at[i] = through(m, b.vertices[i], m.c[3]);
                continue;
            }
            Bone sum{{zero, zero, zero, zero}};
            bool any = false;
            for (size_t k = 0; k < 4; ++k) {
                if (!weight[k] || bone[k] >= w.bones) continue;
                const Bone& m = palette[1 + size_t(bone[k])];
                const float f = g_weight[weight[k]];
                any = true;
                for (int c = 0; c < 4; ++c) sum.c[c] = vmlaq_n_f32(sum.c[c], m.c[c], f);
            }
            at[i] = any ? through(sum, b.vertices[i], sum.c[3]) : through(*palette, b.vertices[i], zero);
        }
    const float32x4_t eye = {g_outlineEye[0], g_outlineEye[1], g_outlineEye[2], 0}, plane = {w.depth[0], w.depth[1], w.depth[2], 0};
    float* to = out.data();
    const float32x4_t* const p = at.data();
    for (const auto& e : b.edges) {
        const float32x4_t p0 = p[e[0]], p1 = p[e[1]], n = cross(p0, p1);
        const float32x2_t sides = dots(n, p[e[2]], n, p[e[3]]);
        if (!(vget_lane_f32(sides, 0) * vget_lane_f32(sides, 1) > 0)) continue;
        // the two ends' view depths, then 0.05 further
        const float32x2_t v = vadd_f32(dots(plane, p0, plane, p1), vdup_n_f32(w.depth[3])), far = vadd_f32(v, vdup_n_f32(0.05f));
        if (!(vminv_f32(v) > 1e-3f)) continue;
        const float32x2_t push = vdiv_f32(far, v);
        const float32x4_t b0 = vmulq_lane_f32(p0, push, 0), b1 = vmulq_lane_f32(p1, push, 1), d = vsubq_f32(b1, b0);
        const float32x2_t squares = dots(d, d, n, n);
        if (!(vminv_f32(squares) > 1e-24f)) continue;
        const float32x2_t scale = vmul_n_f32(invSqrt(squares), w.halfWidth);
        const float32x4_t along = vmulq_lane_f32(d, scale, 0), side = vmulq_lane_f32(n, scale, 1);
        const float32x4_t e0 = vaddq_f32(eye, vmlsq_lane_f32(b0, along, far, 0)), e1 = vaddq_f32(eye, vmlaq_lane_f32(b1, along, far, 1));
        const float32x4_t s0 = vmulq_lane_f32(side, far, 0), s1 = vmulq_lane_f32(side, far, 1);
        vst1q_f32(to, vsubq_f32(e0, s0)), vst1q_f32(to + 3, vaddq_f32(e0, s0));   // each store overwrites the last one's fourth float
        vst1q_f32(to + 6, vaddq_f32(e1, s1)), vst1q_f32(to + 9, vsubq_f32(e1, s1));
        to += 12;
    }
    count = uint32_t((to - out.data()) / 12);
}
#endif
}  // namespace

#if defined(AGL_OUTLINE_LANES)
void RunOutlineWork() {
    g_quadCount.assign(g_work.size(), 0);
    if (g_quads.size() < g_work.size()) g_quads.resize(g_work.size());
    for (size_t k = 0; k < g_work.size(); ++k)   // room for every edge
        if (const size_t room = g_work[k].batch->geometry.edges.size() * 12 + 4; g_quads[k].size() < room) g_quads[k].resize(room);
    jobs::Lanes(int(g_work.size()), [](int k) { outlineLines(g_work[size_t(k)], g_quads[size_t(k)], g_quadCount[size_t(k)]); });
}
size_t OutlineQuads() {
    size_t n = 0;
    for (size_t k = 0; k < g_work.size(); ++k) n += g_quadCount[k];
    return n;
}
void CopyOutlineQuads(float* to) {
    std::vector<size_t> first(g_work.size() + 1, 0);
    for (size_t k = 0; k < g_work.size(); ++k) first[k + 1] = first[k] + g_quadCount[k];
    constexpr int kLanes = 8;
    const size_t total = first.back();
    jobs::Lanes(total < 2048 ? 1 : kLanes, [&, lanes = total < 2048 ? 1 : kLanes](int lane) {
        const size_t from = g_work.size() * size_t(lane) / size_t(lanes), end = g_work.size() * size_t(lane + 1) / size_t(lanes);
        for (size_t k = from; k < end; ++k) std::memcpy(to + first[k] * 12, g_quads[k].data(), size_t(g_quadCount[k]) * 48);
    });
}
#endif

// the line width (0x3c76a0, per batch): 2.25 beyond 8 m (the LOD-scaled view depth of the instance's origin), the
// outline's own width (7.25: 0x3c7c9c) at 1 m and nearer, lerped between; x (1 - the distance fade), the fade
// starting at the batch's fadeStart and complete 10 m on. The RSX's point size is 0.8 x that at 1280 x 720 (2.25 ->
// 1.8 in every capture; the arcade's far monkeys 1.074 / 0.468).
float CelOutlineWidth(float d, float fadeStart, float own) {
    float w = 2.25f;
    if (d <= 8.0f) w = d > 1.0f ? (own - 2.25f) * (1.0f - (d - 1.0f) / 7.0f) + 2.25f : own;
    float t = (d - fadeStart) / 10.0f;
    if (1.0f - t < 0.0f) t = 1.0f;
    if (t < 0.0f) t = 0.0f;
    return w * (1.0f - t);
}

void QueueCelOutlines(const Level& L) {
    if (!g_outlineTris.empty()) WorldTrianglesLate(L, std::string(), g_outlineTris.data(), int(g_outlineTris.size()), true);
    g_outlineTris.clear();
}

void BuildCelOutlines(const Level& L, const std::vector<CelOutlineDraw>& draws, float lodScale, const Mat4& viewProj, const std::array<float, 3>& eye,
                      int height) {
    g_outlineTris.clear();
#if defined(AGL_OUTLINE_LANES)
    g_work.clear(), g_palette.clear();
    for (int k = 0; k < 3; ++k) g_outlineEye[k] = eye[size_t(k)];
#endif
    static const bool off = [] {
        const char* e = std::getenv("BENTLEY_AGL_OUTLINES");
        return e && *e == '0';
    }();
    static const bool dbg = std::getenv("BENTLEY_AGL_OUTLINE_DEBUG") != nullptr;
    static const bool dbg2 = dbg && std::getenv("BENTLEY_AGL_OUTLINE_DEBUG")[0] == '2';   // (=2: each batch too)
    static int dbgFrame = 0;
    ++dbgFrame;
    if (off || height <= 0 || draws.empty()) {
        if (dbg) std::fprintf(stderr, "outlines frame %d: 0 triangles (0 instances queued)\n", dbgFrame);
        return;
    }
    // LineOutline's depth (LineOutline_V / LineOutline.fpo: the fragment depth is (1 / (w + gfBiasParams.x) -
    // gfBiasParams.z) / gfBiasParams.w; the game sets z / w from the camera's projection (rsx_aeC1: (0.05, 0, 1, -0.98),
    // near 1 / far 50; the hub captures: (0.05, 0, 5, -4.9998), near 0.2): the scene's window depth of a point 0.05 m
    // further along the view depth)
    auto biasDepth = [](float w) { return w + 0.05f; };
    const float rowY = std::sqrt(viewProj.at(1, 0) * viewProj.at(1, 0) + viewProj.at(1, 1) * viewProj.at(1, 1) + viewProj.at(1, 2) * viewProj.at(1, 2));
    if (rowY <= 0) return;
    // (resolution-independent: the original's pixels at 720 lines, scaled with the frame's height)
    const float pxScale = 0.8f * float(height) / 720.0f;
    const float pxPerW = 2.0f / (rowY * float(height));   // world units per pixel per unit of clip w
    // (the outline batches of the drawn instances listed first, in order; each batch's silhouette is then found
    // on the helper threads, agl_parallel.h, in chunks of batches, each chunk into its own list, joined in the batches'
    // order: the same triangles in the same order as one loop; the per-batch debug lines keep one thread)
    struct Job {
        const InstanceState* in;
        const Model* model;
        const Model::OutlineBatch* batch;
        float widthPx;
    };
    static std::vector<Job> jobs;
    jobs.clear();
    int nScreen = 0;
    for (size_t di = 0; di < draws.size(); ++di) {
        const CelOutlineDraw& od = draws[di];
        if (od.instance < 0 || od.instance >= int(L.instances.size())) continue;
        const InstanceState& in = L.instances[size_t(od.instance)];
        if (!in.visible || in.overlay || in.model < 0 || in.model >= int(L.models.size()) || in.colour[3] <= 0.01f) continue;
        // (an OutlineColor with alpha 0: no outline -- Sly 4's LeParadoxSilhouette / MsDecibelSilhouette / ToothPick*)
        if (in.celOutline[3] == 0) continue;
        const Model& M = L.models[size_t(in.model)];
        const std::vector<Model::OutlineBatch>& outline = od.lod > 0 && od.lod < int(M.lods.size()) ? M.lods[size_t(od.lod)].outline : M.outline;
        if (outline.empty()) continue;
        // (on the screen: the model's box centre in front of the camera and within the frustum, its radius allowed;
        // skinned instances: the box round the bind box's centre as each bone the outline uses carries it, its
        // radius added: their bones carry the body far from the bind box (Alter Ego's Bentley stands 20 m from his
        // origin). The original culls in its draw list (0x3d42f4); ours only spares the off-screen outlines' work.)
        const V3 lo = M.bboxMin, hi = M.bboxMax;
        const V3 mc = mul(add(lo, hi), 0.5f);
        const float scale = std::sqrt(in.world.at(0, 0) * in.world.at(0, 0) + in.world.at(1, 0) * in.world.at(1, 0) + in.world.at(2, 0) * in.world.at(2, 0));
        float r = 0.5f * std::sqrt(dot(sub(hi, lo), sub(hi, lo))) * std::max(scale, 1e-3f);
        V3 c = in.world.point(mc);
        if (in.boneRow >= 256 * 3) {
            int maxBone = -1;
            for (const Model::OutlineBatch& b : outline) maxBone = std::max(maxBone, b.geometry.maxBone);
            V3 blo{1e30f, 1e30f, 1e30f}, bhi{-1e30f, -1e30f, -1e30f};
            float rows[12];
            for (int k = 0; k <= maxBone; ++k) {
                if (!boneRows(L, in.boneRow + 3 * k, rows)) break;
                const V3 p = in.world.point({rows[0] * mc[0] + rows[1] * mc[1] + rows[2] * mc[2] + rows[3], rows[4] * mc[0] + rows[5] * mc[1] + rows[6] * mc[2] + rows[7],
                                             rows[8] * mc[0] + rows[9] * mc[1] + rows[10] * mc[2] + rows[11]});
                for (int q = 0; q < 3; ++q) blo[size_t(q)] = std::min(blo[size_t(q)], p[size_t(q)]), bhi[size_t(q)] = std::max(bhi[size_t(q)], p[size_t(q)]);
            }
            if (blo[0] <= bhi[0]) c = mul(add(blo, bhi), 0.5f), r += 0.5f * std::sqrt(dot(sub(bhi, blo), sub(bhi, blo)));
        }
        const float cw = viewProj.at(3, 0) * c[0] + viewProj.at(3, 1) * c[1] + viewProj.at(3, 2) * c[2] + viewProj.at(3, 3);
        if (cw + r <= 0.05f) continue;
        bool outside = false;
        for (int axis = 0; axis < 2 && !outside; ++axis) {
            const float cv = viewProj.at(axis, 0) * c[0] + viewProj.at(axis, 1) * c[1] + viewProj.at(axis, 2) * c[2] + viewProj.at(axis, 3);
            const float ext = r * std::sqrt(viewProj.at(axis, 0) * viewProj.at(axis, 0) + viewProj.at(axis, 1) * viewProj.at(axis, 1) + viewProj.at(axis, 2) * viewProj.at(axis, 2));
            if (cv - ext > cw + r || cv + ext < -(cw + r)) outside = true;
        }
        if (outside) continue;
        ++nScreen;
        // the distance the width and fade read (0x3c76a0: -(the origin's view z) x the LOD scale)
        const float ow = viewProj.at(3, 0) * in.world.at(0, 3) + viewProj.at(3, 1) * in.world.at(1, 3) + viewProj.at(3, 2) * in.world.at(2, 3) + viewProj.at(3, 3);
        const float dist = ow * lodScale;
#if defined(AGL_OUTLINE_LANES)
        // the instance's matrix and its bones', relative to the eye
        const size_t palette = g_palette.size();
        size_t bones = 0;
        {
            const Mat4& W = in.world;
            auto column = [&](float x, float y, float z, float w) {
                return float32x4_t{W.at(0, 0) * x + W.at(0, 1) * y + W.at(0, 2) * z + (W.at(0, 3) - eye[0]) * w,
                                   W.at(1, 0) * x + W.at(1, 1) * y + W.at(1, 2) * z + (W.at(1, 3) - eye[1]) * w,
                                   W.at(2, 0) * x + W.at(2, 1) * y + W.at(2, 2) * z + (W.at(2, 3) - eye[2]) * w, 0};
            };
            g_palette.push_back({{column(1, 0, 0, 0), column(0, 1, 0, 0), column(0, 0, 1, 0), column(0, 0, 0, 1)}});
            if (in.boneRow >= 256 * 3) {
                int maxBone = -1;
                for (const Model::OutlineBatch& b : outline) maxBone = std::max(maxBone, b.geometry.maxBone);
                float m[12];
                for (int k = 0; k <= maxBone && boneRows(L, in.boneRow + 3 * k, m); ++k, ++bones)
                    g_palette.push_back({{column(m[0], m[4], m[8], 0), column(m[1], m[5], m[9], 0), column(m[2], m[6], m[10], 0), column(m[3], m[7], m[11], 0)}});
            }
        }
#endif
        for (const Model::OutlineBatch& b : outline) {
            const auto& geometry = b.geometry;
            if (geometry.edges.empty() || geometry.vertices.empty()) continue;
            const float widthPx = CelOutlineWidth(dist, b.fadeStart, in.celOutlineOwn) * pxScale;
            if (dbg2) std::fprintf(stderr, "outline draw %s lod %d dist %.2f fade %.2f width %.3f px\n", M.name.c_str(), od.lod, dist, b.fadeStart, widthPx);
            if (!(widthPx > 0)) continue;
            if (b.prim >= 0 && b.prim < int(L.prims.size())) {
                const Prim& P = L.prims[size_t(b.prim)];
                if (P.material >= 0 && P.material < int(L.materials.size()) && !L.materials[size_t(P.material)].visible) continue;
            }
#if defined(AGL_OUTLINE_LANES)
            // (lines of the usual colour that the dark screen leaves alone; the others go the common way)
            static constexpr uint8_t kUsual[4] = {25, 25, 25, 255};
            if (!std::memcmp(in.celOutline, kUsual, 4) && !DarkScreenOutlines()) {
                g_work.push_back({&b, palette, !geometry.bones.empty() ? bones : 0, 0.5f * widthPx * pxPerW,
                                  {viewProj.at(3, 0), viewProj.at(3, 1), viewProj.at(3, 2),
                                   viewProj.at(3, 0) * eye[0] + viewProj.at(3, 1) * eye[1] + viewProj.at(3, 2) * eye[2] + viewProj.at(3, 3)}});
                continue;
            }
#endif
            jobs.push_back({&in, &M, &b, widthPx});
        }
    }
    const size_t minChunk = dbg2 ? jobs.size() + 1 : 2;
    const int chunks = ParallelChunks(jobs.size(), minChunk);
    if (g_outlineChunks.size() < size_t(chunks)) g_outlineChunks.resize(size_t(chunks));
    ParallelFor(jobs.size(), minChunk, [&](int chunk, size_t first, size_t last) {
        OutlineChunk& oc = g_outlineChunks[size_t(chunk)];
        std::vector<HudVertex>& tris = oc.tris;
        tris.clear();
        std::vector<V3>& skinned = oc.skinned;
        // (0x3c7c9c: 0x19 0x19 0x19 0xff = gvColor 0.098; Sly 4: the character definition's OutlineColor, default the
        // same 0x191919ff (FUN_0011bd90 def +0xb8): InstanceState::celOutline, per instance; the game code's flashes
        // through Entity::outline, and their own width celOutlineOwn)
        uint8_t rgba[4] = {25, 25, 25, 255};
        auto vtx = [&](const V3& p) { tris.push_back({p[0], p[1], p[2], 0, 0, rgba[0], rgba[1], rgba[2], rgba[3]}); };
        for (size_t ji = first; ji < last; ++ji) {
            const InstanceState& in = *jobs[ji].in;
            const Model& M = *jobs[ji].model;
            const Model::OutlineBatch& b = *jobs[ji].batch;
            const auto& geometry = b.geometry;
            const float halfPx = 0.5f * jobs[ji].widthPx;
            std::copy(in.celOutline, in.celOutline + 4, rgba);
            // the batch's vertices in world space (skinned with the instance's palette)
            skinned.resize(geometry.vertices.size());
            const bool skin = !geometry.bones.empty() && in.boneRow >= 256 * 3;
            for (size_t i = 0; i < geometry.vertices.size(); ++i) {
                V3 p = geometry.vertices[i];
                if (skin) {
                    float acc[12]{}, rows[12];
                    float wsum = 0;
                    for (int k = 0; k < 4; ++k) {
                        const float w = geometry.weights[i][size_t(k)] / 255.0f;
                        if (w <= 0 || !boneRows(L, in.boneRow + 3 * geometry.bones[i][size_t(k)], rows)) continue;
                        for (int q = 0; q < 12; ++q) acc[q] += w * rows[q];
                        wsum += w;
                    }
                    if (wsum > 0)
                        p = {acc[0] * p[0] + acc[1] * p[1] + acc[2] * p[2] + acc[3], acc[4] * p[0] + acc[5] * p[1] + acc[6] * p[2] + acc[7],
                             acc[8] * p[0] + acc[9] * p[1] + acc[10] * p[2] + acc[11]};
                }
                skinned[i] = in.world.point(p);
            }
            int nSil = 0, nOpen = 0;
            for (const auto& e : geometry.edges) {
                const V3 &p0 = skinned[e[0]], &p1 = skinned[e[1]], &a = skinned[e[2]], &q = skinned[e[3]];
                // a silhouette edge: the far vertices of its two triangles on the same side of the plane through the
                // edge and the eye (one triangle turned towards the eye, the other away); an open edge (one triangle)
                // always (as the original: rf1 arcade, Murray's 19 batches against ours in the same view: the pieces
                // with open edges match their line counts only with them, e.g. 272 vs 195 + 76)
                const V3 n = cross(sub(p0, eye), sub(p1, eye));
                const float sa = dot(n, sub(a, eye)), sb = dot(n, sub(q, eye));
                if (!(sa * sb > 0)) continue;
                if (e[2] == e[3]) ++nOpen; else ++nSil;
                // moved along the view ray to the depth LineOutline writes (biasDepth), then widened across the screen
                const float v0 = viewProj.at(3, 0) * p0[0] + viewProj.at(3, 1) * p0[1] + viewProj.at(3, 2) * p0[2] + viewProj.at(3, 3);
                const float v1 = viewProj.at(3, 0) * p1[0] + viewProj.at(3, 1) * p1[1] + viewProj.at(3, 2) * p1[2] + viewProj.at(3, 3);
                if (v0 <= 1e-3f || v1 <= 1e-3f) continue;
                const float w0 = biasDepth(v0), w1 = biasDepth(v1);
                const V3 b0 = add(eye, mul(sub(p0, eye), w0 / v0)), b1 = add(eye, mul(sub(p1, eye), w1 / v1));
                const V3 along = norm(sub(b1, b0));
                const V3 side = norm(cross(along, norm(sub(mul(add(b0, b1), 0.5f), eye))));
                if (dot(side, side) == 0) continue;
                const float h0 = halfPx * pxPerW * w0, h1 = halfPx * pxPerW * w1;
                const V3 e0 = sub(b0, mul(along, h0)), e1 = add(b1, mul(along, h1));
                const V3 c0 = sub(e0, mul(side, h0)), c1 = add(e0, mul(side, h0)), c2 = add(e1, mul(side, h1)), c3 = sub(e1, mul(side, h1));
                const float k0 = DarkScreenFactor(v0), k1 = DarkScreenFactor(v1);
                if (k0 >= 1.0f && k1 >= 1.0f) {
                    vtx(c0), vtx(c1), vtx(c2), vtx(c0), vtx(c2), vtx(c3);
                } else {
                    auto dvtx = [&](const V3& p, float k) {
                        tris.push_back({p[0], p[1], p[2], 0, 0, uint8_t(std::lround(rgba[0] * k)), uint8_t(std::lround(rgba[1] * k)),
                                        uint8_t(std::lround(rgba[2] * k)), rgba[3]});
                    };
                    dvtx(c0, k0), dvtx(c1, k0), dvtx(c2, k1), dvtx(c0, k0), dvtx(c2, k1), dvtx(c3, k1);
                }
            }
            if (dbg2) std::fprintf(stderr, "outline piece %s prim %d silhouette %d open %d\n", M.name.c_str(), b.prim, nSil, nOpen);
        }
    });
    std::vector<HudVertex>& tris = g_outlineTris;
    tris.clear();
    for (int c = 0; c < chunks; ++c) tris.insert(tris.end(), g_outlineChunks[size_t(c)].tris.begin(), g_outlineChunks[size_t(c)].tris.end());
    if (dbg) {
        std::fprintf(stderr, "outlines frame %d: %zu triangles (%zu instances queued, %d on screen):", dbgFrame, tris.size() / 3, draws.size(), nScreen);
        for (const CelOutlineDraw& od : draws)
            if (od.instance >= 0 && od.instance < int(L.instances.size()) && L.instances[size_t(od.instance)].model >= 0)
                std::fprintf(stderr, " %s", L.models[size_t(L.instances[size_t(od.instance)].model)].name.c_str());
        std::fprintf(stderr, "\n");
    }
}

}  // namespace agl
