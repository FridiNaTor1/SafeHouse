#pragma once
// Bentley's Hackpack: skinned animation previews (hp-havok): a character's LOD0 meshes (hp-mesh's decoders and
// software renderer) posed by a decoded Havok animation, one PNG per frame (GIFs are made from them). Skinning:
// v' = sum w_k (animated model transform of bone k) (bind of bone k)^-1 v, bind = the GeomDef BONS world transform;
// the GeomDef bones are matched to the Havok skeleton by name.
#include "hp_anim.h"
#include "hp_gltf.h"

namespace hp {

inline Transform qsToTransform(const hk::Qs& q) {
    const float x = q.r[0], y = q.r[1], z = q.r[2], w = q.r[3];
    Transform t;
    t.x = {(1 - 2 * (y * y + z * z)) * q.s[0], (2 * (x * y + z * w)) * q.s[0], (2 * (x * z - y * w)) * q.s[0]};
    t.y = {(2 * (x * y - z * w)) * q.s[1], (1 - 2 * (x * x + z * z)) * q.s[1], (2 * (y * z + x * w)) * q.s[1]};
    t.z = {(2 * (x * z + y * w)) * q.s[2], (2 * (y * z - x * w)) * q.s[2], (1 - 2 * (x * x + y * y)) * q.s[2]};
    t.p = q.t;
    return t;
}
// model-space transforms of every skeleton bone for a local pose
inline std::vector<Transform> modelTransforms(const hk::Skeleton& sk, const std::vector<hk::Qs>& local) {
    std::vector<Transform> w(local.size());
    for (size_t i = 0; i < local.size(); ++i) {
        const int p = i < sk.parents.size() ? sk.parents[i] : -1;
        const Transform l = qsToTransform(local[i]);
        w[i] = p >= 0 && size_t(p) < i ? w[size_t(p)] * l : l;
    }
    return w;
}

struct SkinnedClipRender {
    struct Stats {
        size_t bones = 0, matched = 0, vertices = 0;
        double bindError = 0;  // mean |BONS position - Havok reference pose position| of the matched bones
    };
    // frames: PNGs into outDir (f0000.png ...); returns the stats
    static Stats run(const Cooked& level, const std::string& geom, const hk::Skeleton& sk, const hk::AnimClip& clip, const fs::path& outDir,
                     uint32_t size = 720, uint32_t ssaa = 2, size_t maxFrames = 120) {
        Stats st;
        const LevelDraw base = LevelDraw::build(level, true, geom);
        if (base.models.empty()) throw std::runtime_error("no model " + geom);
        const GeomDef* g = base.models.begin()->second.def;
        if (!g) throw std::runtime_error("no geometry definition " + geom);
        // GeomDef bone -> Havok bone (by name, case-insensitive)
        std::map<std::string, int> byName;
        for (size_t i = 0; i < sk.bones.size(); ++i) byName[lower(sk.bones[i])] = int(i);
        std::vector<int> map(g->bones.size(), -1);
        std::vector<Transform> bind(g->bones.size()), bindInv(g->bones.size());
        const auto refWorld = modelTransforms(sk, sk.reference);
        st.bones = g->bones.size();
        for (size_t b = 0; b < g->bones.size(); ++b) {
            bind[b] = Transform::fromBasis(g->bones[b].xBasis, g->bones[b].zBasis, g->bones[b].position, {1, 1, 1});
            bindInv[b] = toTransform(affineInverse(bind[b]));
            if (auto it = byName.find(lower(g->bones[b].name)); it != byName.end()) {
                map[b] = it->second, ++st.matched;
                const auto& p = refWorld[size_t(it->second)].p;
                st.bindError += std::sqrt(std::pow(p[0] - bind[b].p[0], 2.0f) + std::pow(p[1] - bind[b].p[1], 2.0f) + std::pow(p[2] - bind[b].p[2], 2.0f));
            }
        }
        if (st.matched) st.bindError /= double(st.matched);
        // the skin matrices of a frame (unmatched bones follow their nearest matched ancestor's motion)
        std::map<uint32_t, size_t> boneByHash;
        for (size_t b = 0; b < g->bones.size(); ++b) boneByHash[g->bones[b].nameHash] = b;
        auto skinMatrices = [&](size_t frame) {
            const auto world = modelTransforms(sk, hk::fullPose(sk, clip, frame));
            std::vector<Transform> m(g->bones.size());
            std::vector<int> done(g->bones.size(), 0);
            std::function<Transform(size_t)> get = [&](size_t b) -> Transform {
                if (done[b]) return m[b];
                done[b] = 1;
                if (map[b] >= 0) m[b] = world[size_t(map[b])] * bindInv[b];
                else if (auto pit = boneByHash.find(g->bones[b].parentNameHash); pit != boneByHash.end() && pit->second != b) m[b] = get(pit->second);
                else m[b] = Transform{};
                return m[b];
            };
            for (size_t b = 0; b < m.size(); ++b) get(b);
            return m;
        };
        auto pose = [&](size_t frame) {
            LevelDraw D = base;
            const auto m = skinMatrices(frame);
            for (auto& [h, model] : D.models)
                for (auto& p : model.prims) {
                    MeshGeometry& geo = p.geo;
                    if (geo.weights.size() != geo.pos.size()) continue;
                    for (size_t v = 0; v < geo.pos.size(); ++v) {
                        std::array<float, 3> acc{0, 0, 0}, nacc{0, 0, 0};
                        float ws = 0;
                        for (int k = 0; k < 4; ++k) {
                            const float w = geo.weights[v][size_t(k)];
                            const uint16_t j = geo.joints[v][size_t(k)];
                            if (w <= 0 || j >= m.size()) continue;
                            const auto q = m[j].apply(geo.pos[v]);
                            for (int c = 0; c < 3; ++c) acc[size_t(c)] += w * q[size_t(c)];
                            if (geo.nrm.size() == geo.pos.size()) {
                                const auto n = m[j].applyDir(geo.nrm[v]);
                                for (int c = 0; c < 3; ++c) nacc[size_t(c)] += w * n[size_t(c)];
                            }
                            ws += w;
                        }
                        if (ws > 0) {
                            for (auto& c : acc) c /= ws;
                            geo.pos[v] = acc;
                            if (geo.nrm.size() == geo.pos.size()) geo.nrm[v] = nacc;
                        }
                    }
                }
            return D;
        };
        // one camera for the whole clip: the bounds over sampled frames, three-quarter view slightly from above
        const size_t frames = clip.poses.size();
        const size_t step = std::max<size_t>(1, (frames + maxFrames - 1) / maxFrames);
        std::array<float, 3> mn{1e30f, 1e30f, 1e30f}, mx{-1e30f, -1e30f, -1e30f};
        for (size_t f = 0; f < frames; f += std::max<size_t>(1, frames / 8)) {
            const LevelDraw D = pose(f);
            for (const auto& it : D.items)
                for (const auto& p : D.models.at(it.geom).prims) {
                    if (p.shadow) continue;
                    for (const auto& v : p.geo.pos) {
                        const auto w = it.world.apply(v);
                        for (int k = 0; k < 3; ++k) mn[size_t(k)] = std::min(mn[size_t(k)], w[size_t(k)]), mx[size_t(k)] = std::max(mx[size_t(k)], w[size_t(k)]);
                    }
                }
        }
        for (const auto& it : base.items) (void)it;
        st.vertices = 0;
        for (const auto& [h, model] : base.models)
            for (const auto& p : model.prims) st.vertices += p.geo.pos.size();
        PreviewCamera cam;
        cam.fovY = 35, cam.valid = true;
        const std::array<float, 3> ctr{(mn[0] + mx[0]) / 2, (mn[1] + mx[1]) / 2, (mn[2] + mx[2]) / 2};
        const float r = 0.5f * std::sqrt((mx[0] - mn[0]) * (mx[0] - mn[0]) + (mx[1] - mn[1]) * (mx[1] - mn[1]) + (mx[2] - mn[2]) * (mx[2] - mn[2]));
        const float a = 35.0f * 3.14159265f / 180.0f, pt = 12.0f * 3.14159265f / 180.0f;
        const float dist = r / std::sin(cam.fovY * 3.14159265f / 360.0f) * 0.95f;
        const std::array<float, 3> z{std::sin(a) * std::cos(pt), std::sin(pt), std::cos(a) * std::cos(pt)};
        cam.view = Transform::fromBasis({std::cos(a), 0, -std::sin(a)}, z, {ctr[0] + z[0] * dist, ctr[1] + z[1] * dist, ctr[2] + z[2] * dist}, {1, 1, 1});
        fs::create_directories(outDir);
        size_t n = 0;
        for (size_t f = 0; f < frames; f += step, ++n) {
            const LevelDraw D = pose(f);
            const Image im = downsample(renderPreview(D, level.raw, cam, size * ssaa, size * ssaa, 0.16f), ssaa);
            const Bytes png = encodePng(im);
            char nm[32];
            std::snprintf(nm, sizeof nm, "f%04zu.png", n);
            std::ofstream(outDir / nm, std::ios::binary).write(reinterpret_cast<const char*>(png.data()), std::streamsize(png.size()));
        }
        return st;
    }
};

}  // namespace hp
