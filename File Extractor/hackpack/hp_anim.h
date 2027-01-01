#pragma once
// Bentley's Hackpack: Havok animation data from hk::Doc objects: skeletons (hkaSkeleton), bindings, the default
// animated reference frame and hkaSplineCompressedAnimation (the only animation kind the game ships: 9,148 of
// 9,148). Our own decoder, written from the format and checked against the game's own sampler (EBOOT
// hkaSplineCompressedAnimation vf1c 0x843870: frame = t / duration * (numFrames - 1), block = frame /
// (maxFramesPerBlock - 1); the rotation decoders 0x88d510 / 0x88d1c0 / 0x88ce40 / 0x88d000 / 0x88d414 / 0x88c250
// and their size / alignment tables 0x924f88 / 0x924f70; B-spline evaluation 0x840d08 / 0x840de8 / 0x840ee4 for
// degree 1 / 2 / 3). Layout: Bentley-Release/notes/FORMATS.md.
#include <cctype>
#include <sstream>

#include "../../ape-common/havok_spline.h"
#include "hp_havok.h"

namespace hp::hk {

// a decoded animation with its binding: per-frame local poses of the bound bones
struct AnimClip {
    std::string name, skeletonName;
    float duration = 0, frameDuration = 0;
    int frames = 0;
    std::vector<int> trackToBone;
    std::vector<std::string> trackNames;          // annotation track names (the bone names in these files)
    std::vector<std::vector<Qs>> poses;           // [frame][track]
    std::vector<std::vector<float>> floatValues;  // [frame][float track]
    std::vector<std::array<float, 4>> referenceFrame;  // extracted motion samples (x y z, yaw)
};

inline std::vector<AnimClip> readClips(const Doc& d, std::map<std::string, size_t>* stats = nullptr) {
    std::vector<AnimClip> out;
    for (const Object* b : d.all("hkaAnimationBinding", hackpackClassLayout())) {
        const Object* a = d.obj(b->get("animation"));
        if (!a) continue;
        AnimClip c;
        c.skeletonName = b->s("originalSkeletonName");
        if (const Value* t = b->get("transformTrackToBoneIndices"); t && t->k == Value::Ints)
            for (auto v : t->ints) c.trackToBone.push_back(int(v));
        if (const Value* at = a->get("annotationTracks"))
            for (const auto& e : at->a) c.trackNames.push_back(e.st ? e.st->s("trackName") : std::string());
        if (const Object* rf = d.obj(a->get("extractedMotion")))
            if (const Value* s = rf->get("referenceFrameSamples"); s && s->k == Value::Reals && s->width == 4)
                for (size_t i = 0; i < s->size(); ++i) c.referenceFrame.push_back({s->f[i * 4], s->f[i * 4 + 1], s->f[i * 4 + 2], s->f[i * 4 + 3]});
        if (a->cls != "hkaSplineCompressedAnimation") throw std::runtime_error("animation kind " + a->cls + " not supported");
        const SplineAnimation sa = SplineAnimation::parse(*a, stats);
        c.duration = sa.duration;
        c.frames = std::max(1, sa.numFrames);
        c.frameDuration = sa.frameDuration;
        for (int f = 0; f < c.frames; ++f) {
            const float t = c.frames > 1 ? sa.duration * float(f) / float(c.frames - 1) : 0.0f;
            std::vector<float> fl;
            c.poses.push_back(sa.sample(t, &fl));
            c.floatValues.push_back(std::move(fl));
        }
        if (c.trackToBone.empty())
            for (int i = 0; i < sa.tracks; ++i) c.trackToBone.push_back(i);
        out.push_back(std::move(c));
    }
    return out;
}

}  // namespace hp::hk

// ---------------------------------------------------------------- export for checking: glTF + pose sheets
namespace hp::hk {

inline std::array<float, 4> qmul(const std::array<float, 4>& a, const std::array<float, 4>& b) {
    return {a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1], a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0],
            a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3], a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2]};
}
inline std::array<float, 3> qrot(const std::array<float, 4>& q, const std::array<float, 3>& v) {
    const std::array<float, 4> p{v[0], v[1], v[2], 0}, c{-q[0], -q[1], -q[2], q[3]};
    const auto r = qmul(qmul(q, p), c);
    return {r[0], r[1], r[2]};
}
// local poses (one per skeleton bone) -> model-space positions
inline std::vector<std::array<float, 3>> modelPositions(const Skeleton& sk, const std::vector<Qs>& local) {
    std::vector<Qs> world(local.size());
    std::vector<std::array<float, 3>> out(local.size());
    for (size_t i = 0; i < local.size(); ++i) {
        const int p = i < sk.parents.size() ? sk.parents[i] : -1;
        if (p < 0 || size_t(p) >= i) world[i] = local[i];
        else {
            const Qs& P = world[size_t(p)];
            const std::array<float, 3> st{local[i].t[0] * P.s[0], local[i].t[1] * P.s[1], local[i].t[2] * P.s[2]};
            const auto rt = qrot(P.r, st);
            world[i].t = {P.t[0] + rt[0], P.t[1] + rt[1], P.t[2] + rt[2]};
            world[i].r = qmul(P.r, local[i].r);
            world[i].s = {P.s[0] * local[i].s[0], P.s[1] * local[i].s[1], P.s[2] * local[i].s[2]};
        }
        out[i] = world[i].t;
    }
    return out;
}
// a clip's frame as a full skeleton pose (unbound bones keep the reference pose)
// tracks go to bones by their annotation track name (the bone name in every file here) when the skeleton has it, else
// by the binding's index: animations are shared between skeleton versions (Bentley has 244, 254 and 255-bone rigs)
inline std::vector<int> trackBones(const Skeleton& sk, const AnimClip& c) {
    std::map<std::string, int> byName;
    for (size_t i = 0; i < sk.bones.size(); ++i) byName.emplace(sk.bones[i], int(i));
    std::vector<int> out(c.trackToBone.size(), -1);
    for (size_t t = 0; t < out.size(); ++t) {
        std::string n = t < c.trackNames.size() ? c.trackNames[t] : std::string();
        if (const auto k = n.rfind(':'); k != std::string::npos) n = n.substr(k + 1);  // "c:b:sk:Root_Localizer"
        auto it = n.empty() ? byName.end() : byName.find(n);
        out[t] = it != byName.end() ? it->second : (c.trackNames.size() > t && !c.trackNames[t].empty() ? -1 : c.trackToBone[t]);
    }
    return out;
}
inline std::vector<Qs> fullPose(const Skeleton& sk, const AnimClip& c, size_t frame) {
    std::vector<Qs> pose = sk.reference;
    const std::vector<int> tb = trackBones(sk, c);
    for (size_t t = 0; t < tb.size() && t < c.poses[frame].size(); ++t) {
        const int b = tb[t];
        if (b >= 0 && size_t(b) < pose.size()) pose[size_t(b)] = c.poses[frame][t];
    }
    return pose;
}
// a skeleton for a clip without one: the track names, flat
inline Skeleton flatSkeleton(const AnimClip& c) {
    Skeleton s;
    s.name = c.skeletonName + " (flat: no skeleton found)";
    for (size_t i = 0; i < c.trackToBone.size(); ++i) {
        s.bones.push_back(i < c.trackNames.size() ? c.trackNames[i] : "track" + std::to_string(i));
        s.parents.push_back(-1);
        s.reference.push_back(c.poses.empty() ? Qs{} : c.poses[0][i]);
    }
    return s;
}

inline std::string base64(const Bytes& b) {
    static const char* t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string o;
    for (size_t i = 0; i < b.size(); i += 3) {
        const uint32_t v = uint32_t(b[i]) << 16 | (i + 1 < b.size() ? uint32_t(b[i + 1]) << 8 : 0) | (i + 2 < b.size() ? b[i + 2] : 0);
        o += t[v >> 18], o += t[(v >> 12) & 63];
        o += i + 1 < b.size() ? t[(v >> 6) & 63] : '=';
        o += i + 2 < b.size() ? t[v & 63] : '=';
    }
    return o;
}

// glTF 2.0: one node per bone (rest = reference pose), one animation with LINEAR channels per bound bone,
// sampled at every original frame (frame f at f * duration / (frames - 1))
inline std::string clipToGltf(const Skeleton& sk, const AnimClip& c) {
    Bytes bin;
    auto putf = [&](float f) {
        uint32_t v;
        std::memcpy(&v, &f, 4);
        for (int i = 0; i < 4; ++i) bin.push_back(uint8_t(v >> (8 * i)));
    };
    std::ostringstream acc, views, nodes, chans, samplers;
    int na = 0;
    auto addAccessor = [&](size_t off, size_t count, const char* type, const std::string& minmax) {
        views << (na ? "," : "") << "{\"buffer\":0,\"byteOffset\":" << off << ",\"byteLength\":" << (bin.size() - off) << "}";
        acc << (na ? "," : "") << "{\"bufferView\":" << na << ",\"componentType\":5126,\"count\":" << count << ",\"type\":\"" << type << "\"" << minmax << "}";
        return na++;
    };
    const size_t frames = c.poses.size();
    size_t off = bin.size();
    for (size_t f = 0; f < frames; ++f) putf(frames > 1 ? c.duration * float(f) / float(frames - 1) : 0.0f);
    std::ostringstream mm;
    mm << ",\"min\":[0],\"max\":[" << fmtFloat(frames > 1 ? c.duration : 0.0f) << "]";
    const int input = addAccessor(off, frames, "SCALAR", mm.str());
    int nc = 0;
    const std::vector<int> tb = trackBones(sk, c);
    for (size_t t = 0; t < tb.size(); ++t) {
        const int b = tb[t];
        if (b < 0 || size_t(b) >= sk.bones.size()) continue;
        for (int k = 0; k < 3; ++k) {
            off = bin.size();
            for (size_t f = 0; f < frames; ++f) {
                const Qs& q = c.poses[f][t];
                if (k == 0) for (float v : q.t) putf(v);
                if (k == 1) for (float v : q.r) putf(v);
                if (k == 2) for (float v : q.s) putf(v);
            }
            const int out = addAccessor(off, frames, k == 1 ? "VEC4" : "VEC3", "");
            samplers << (nc ? "," : "") << "{\"input\":" << input << ",\"output\":" << out << ",\"interpolation\":\"LINEAR\"}";
            chans << (nc ? "," : "") << "{\"sampler\":" << nc << ",\"target\":{\"node\":" << b << ",\"path\":\""
                  << (k == 0 ? "translation" : k == 1 ? "rotation" : "scale") << "\"}}";
            ++nc;
        }
    }
    std::vector<std::vector<int>> kids(sk.bones.size());
    std::vector<int> roots;
    for (size_t i = 0; i < sk.bones.size(); ++i) {
        const int p = sk.parents[i];
        if (p >= 0 && size_t(p) < sk.bones.size() && size_t(p) != i) kids[size_t(p)].push_back(int(i));
        else roots.push_back(int(i));
    }
    auto esc = [](const std::string& s) {
        std::string o;
        for (char ch : s) {
            if (ch == '"' || ch == '\\') o += '\\';
            if (uint8_t(ch) >= 0x20) o += ch;
        }
        return o;
    };
    for (size_t i = 0; i < sk.bones.size(); ++i) {
        const Qs& r = sk.reference[i];
        nodes << (i ? "," : "") << "{\"name\":\"" << esc(sk.bones[i]) << "\",\"translation\":[" << fmtFloat(r.t[0]) << "," << fmtFloat(r.t[1]) << ","
              << fmtFloat(r.t[2]) << "],\"rotation\":[" << fmtFloat(r.r[0]) << "," << fmtFloat(r.r[1]) << "," << fmtFloat(r.r[2]) << ","
              << fmtFloat(r.r[3]) << "],\"scale\":[" << fmtFloat(r.s[0]) << "," << fmtFloat(r.s[1]) << "," << fmtFloat(r.s[2]) << "]";
        if (!kids[i].empty()) {
            nodes << ",\"children\":[";
            for (size_t k = 0; k < kids[i].size(); ++k) nodes << (k ? "," : "") << kids[i][k];
            nodes << "]";
        }
        nodes << "}";
    }
    std::ostringstream j;
    j << "{\"asset\":{\"version\":\"2.0\",\"generator\":\"cane-extractor --hackpack-dump anim\"},\"scene\":0,\"scenes\":[{\"nodes\":[";
    for (size_t i = 0; i < roots.size(); ++i) j << (i ? "," : "") << roots[i];
    j << "]}],\"nodes\":[" << nodes.str() << "],\"animations\":[{\"name\":\"" << esc(c.name) << "\",\"channels\":[" << chans.str()
      << "],\"samplers\":[" << samplers.str() << "]}],\"accessors\":[" << acc.str() << "],\"bufferViews\":[" << views.str()
      << "],\"buffers\":[{\"byteLength\":" << bin.size() << ",\"uri\":\"data:application/octet-stream;base64," << base64(bin) << "\"}]}\n";
    return j.str();
}

// a contact sheet of stick-figure poses (front view x/y and side view z/y, one column per sampled frame), RGB
struct Image {
    int w = 0, h = 0;
    std::vector<uint8_t> px;
    void line(float x0, float y0, float x1, float y1, uint8_t r, uint8_t g, uint8_t b) {
        const int n = int(std::max(std::fabs(x1 - x0), std::fabs(y1 - y0))) + 1;
        for (int i = 0; i <= n; ++i) {
            const int x = int(x0 + (x1 - x0) * float(i) / float(n)), y = int(y0 + (y1 - y0) * float(i) / float(n));
            if (x < 0 || y < 0 || x >= w || y >= h) continue;
            uint8_t* p = &px[size_t(y * w + x) * 3];
            p[0] = r, p[1] = g, p[2] = b;
        }
    }
};
inline Image poseSheet(const Skeleton& sk, const AnimClip& c, int columns, int cell = 220) {
    Image im;
    columns = std::max(1, std::min(columns, int(c.poses.size())));
    im.w = cell * columns, im.h = cell * 2;
    im.px.assign(size_t(im.w * im.h) * 3, 255);
    // each frame centred on its own bone centroid (root motion would shrink the figures); the scale from the 98th
    // percentile of the bone distances over the sampled frames (a few stray helper bones do not matter)
    std::vector<std::vector<std::array<float, 3>>> pos;
    std::vector<std::array<float, 3>> centre;
    std::vector<float> dist;
    for (int k = 0; k < columns; ++k) {
        const size_t f = columns > 1 ? size_t(k) * (c.poses.size() - 1) / size_t(columns - 1) : 0;
        pos.push_back(modelPositions(sk, fullPose(sk, c, f)));
        std::array<float, 3> m{0, 0, 0};
        for (const auto& p : pos.back())
            for (int a = 0; a < 3; ++a) m[size_t(a)] += p[size_t(a)] / float(std::max<size_t>(1, pos.back().size()));
        centre.push_back(m);
        for (const auto& p : pos.back()) dist.push_back(std::max({std::fabs(p[0] - m[0]), std::fabs(p[1] - m[1]), std::fabs(p[2] - m[2])}));
    }
    std::sort(dist.begin(), dist.end());
    const float span = std::max(dist.empty() ? 1.0f : dist[dist.size() * 98 / 100] * 2.0f, 1e-6f);
    const float sc = float(cell - 20) / span;
    for (int k = 0; k < columns; ++k) {
        for (int x = 0; x < cell; ++x) im.line(float(k * cell + x), float(cell), float(k * cell + x), float(cell), 200, 200, 200);
        im.line(float(k * cell), 0, float(k * cell), float(im.h - 1), 200, 200, 200);
        for (int view = 0; view < 2; ++view) {
            auto proj = [&](const std::array<float, 3>& p) {
                const auto& m = centre[size_t(k)];
                const float u = view == 0 ? p[0] - m[0] : p[2] - m[2];
                const float v = p[1] - m[1];
                return std::pair<float, float>{float(k * cell + cell / 2) + u * sc, float(view * cell + cell / 2) - v * sc};
            };
            for (size_t i = 0; i < sk.bones.size(); ++i) {
                const int p = sk.parents[i];
                if (p < 0 || size_t(p) >= pos[size_t(k)].size()) continue;
                const auto [x0, y0] = proj(pos[size_t(k)][size_t(p)]);
                const auto [x1, y1] = proj(pos[size_t(k)][i]);
                auto inside = [&](float x, float y) { return x >= float(k * cell) && x < float((k + 1) * cell) && y >= float(view * cell) && y < float((view + 1) * cell); };
                if (!inside(x0, y0) || !inside(x1, y1)) continue;
                im.line(x0, y0, x1, y1, view ? 30 : 200, 60, view ? 200 : 30);
            }
        }
    }
    return im;
}

}  // namespace hp::hk

namespace hp::hk {
// one 3/4-view frame of a skeleton pose (for animated checks): bones as thick lines, painter-sorted by depth,
// left side blue, right side red, the rest grey, darker further back; a ground grid. RGB, w x h.
struct PoseView {
    float yaw = 0.6f, pitch = 0.25f, scale = 1, cx = 0, cy = 0, cz = 0, groundY = 0;
    int w = 640, h = 640;
    std::array<float, 3> project(const std::array<float, 3>& p) const {
        const float x = p[0] - cx, y = p[1] - cy, z = p[2] - cz;
        const float x1 = x * std::cos(yaw) + z * std::sin(yaw), z1 = -x * std::sin(yaw) + z * std::cos(yaw);
        const float y2 = y * std::cos(pitch) - z1 * std::sin(pitch), z2 = y * std::sin(pitch) + z1 * std::cos(pitch);
        return {float(w) / 2 + x1 * scale, float(h) * 0.55f - y2 * scale, z2};
    }
};
inline void thickLine(Image& im, float x0, float y0, float x1, float y1, float r, const std::array<uint8_t, 3>& c) {
    const float minx = std::min(x0, x1) - r, maxx = std::max(x0, x1) + r, miny = std::min(y0, y1) - r, maxy = std::max(y0, y1) + r;
    const float dx = x1 - x0, dy = y1 - y0, l2 = dx * dx + dy * dy;
    for (int y = std::max(0, int(miny)); y <= std::min(im.h - 1, int(maxy)); ++y)
        for (int x = std::max(0, int(minx)); x <= std::min(im.w - 1, int(maxx)); ++x) {
            float t = l2 > 0 ? ((float(x) - x0) * dx + (float(y) - y0) * dy) / l2 : 0;
            t = std::clamp(t, 0.0f, 1.0f);
            const float ex = x0 + t * dx - float(x), ey = y0 + t * dy - float(y);
            const float d = std::sqrt(ex * ex + ey * ey);
            if (d > r) continue;
            const float a = std::clamp(r - d, 0.0f, 1.0f), lit = 1.0f - 0.35f * (d / std::max(r, 1.0f));
            uint8_t* p = &im.px[size_t(y * im.w + x) * 3];
            for (int k = 0; k < 3; ++k) p[k] = uint8_t(float(p[k]) * (1 - a) + float(c[size_t(k)]) * lit * a);
        }
}
inline Image renderPose(const Skeleton& sk, const std::vector<std::array<float, 3>>& pos, const PoseView& v, const std::string& caption = {}) {
    Image im;
    im.w = v.w, im.h = v.h;
    im.px.assign(size_t(im.w * im.h) * 3, 0);
    for (int y = 0; y < im.h; ++y)
        for (int x = 0; x < im.w; ++x) {
            uint8_t* p = &im.px[size_t(y * im.w + x) * 3];
            const uint8_t g = uint8_t(236 - 40 * y / im.h);
            p[0] = g, p[1] = g, p[2] = uint8_t(std::min(255, g + 8));
        }
    // ground grid at the lowest bone of the clip
    const float span = float(im.w) / v.scale;
    for (int i = -5; i <= 5; ++i) {
        const float s = span * 0.1f * float(i);
        auto a = v.project({v.cx + s, v.groundY, v.cz - span * 0.5f}), b = v.project({v.cx + s, v.groundY, v.cz + span * 0.5f});
        im.line(a[0], a[1], b[0], b[1], 190, 190, 196);
        a = v.project({v.cx - span * 0.5f, v.groundY, v.cz + s}), b = v.project({v.cx + span * 0.5f, v.groundY, v.cz + s});
        im.line(a[0], a[1], b[0], b[1], 190, 190, 196);
    }
    struct Seg {
        float depth;
        std::array<float, 3> a, b;
        std::array<uint8_t, 3> c;
        float r;
    };
    std::vector<Seg> segs;
    float zmin = 1e30f, zmax = -1e30f;
    std::vector<std::array<float, 3>> pr(pos.size());
    for (size_t i = 0; i < pos.size(); ++i) pr[i] = v.project(pos[i]), zmin = std::min(zmin, pr[i][2]), zmax = std::max(zmax, pr[i][2]);
    for (size_t i = 0; i < pos.size() && i < sk.parents.size(); ++i) {
        const int p = sk.parents[i];
        if (p < 0 || size_t(p) >= pos.size()) continue;
        std::string n = sk.bones[i];
        for (auto& ch : n) ch = char(std::tolower(static_cast<unsigned char>(ch)));
        auto has = [&](const char* s) { return n.find(s) != std::string::npos; };
        std::array<uint8_t, 3> c{120, 120, 128};
        auto side = [&](char k) {  // _L / _R as a name part (Arm_Upper_L, Wheel_Rear_L_2), or Left / Right
            for (size_t q = n.find(std::string("_") + k); q != std::string::npos; q = n.find(std::string("_") + k, q + 1))
                if (q + 2 == n.size() || n[q + 2] == '_' || std::isdigit(uint8_t(n[q + 2]))) return true;
            return false;
        };
        if (side('l') || has("left")) c = {40, 90, 200};
        if (side('r') || has("right")) c = {200, 50, 40};
        const float dz = (pr[i][2] + pr[size_t(p)][2]) / 2;
        const float shade = zmax > zmin ? 0.55f + 0.45f * (dz - zmin) / (zmax - zmin) : 1.0f;
        for (auto& k : c) k = uint8_t(float(k) * shade);
        segs.push_back({dz, pr[size_t(p)], pr[i], c, std::max(1.5f, float(im.w) / 220.0f)});
    }
    std::sort(segs.begin(), segs.end(), [](const Seg& a, const Seg& b) { return a.depth < b.depth; });
    for (const auto& s : segs) thickLine(im, s.a[0], s.a[1], s.b[0], s.b[1], s.r, s.c);
    for (size_t i = 0; i < pr.size(); ++i) thickLine(im, pr[i][0], pr[i][1], pr[i][0], pr[i][1], std::max(2.0f, float(im.w) / 180.0f), {30, 30, 30});
    (void)caption;
    return im;
}
// view parameters for a whole clip: scale from the 98th percentile extent, centred on the clip's mean position
inline PoseView clipView(const Skeleton& sk, const AnimClip& c, int w, int h) {
    PoseView v;
    v.w = w, v.h = h;
    std::vector<float> xs, ys, zs;
    for (size_t f = 0; f < c.poses.size(); f += std::max<size_t>(1, c.poses.size() / 16))
        for (const auto& p : modelPositions(sk, fullPose(sk, c, f))) xs.push_back(p[0]), ys.push_back(p[1]), zs.push_back(p[2]);
    if (xs.empty()) return v;
    auto pct = [](std::vector<float> a, double q) {
        std::sort(a.begin(), a.end());
        return a[size_t(double(a.size() - 1) * q)];
    };
    const float x0 = pct(xs, 0.02), x1 = pct(xs, 0.98), y0 = pct(ys, 0.01), y1 = pct(ys, 0.98), z0 = pct(zs, 0.02), z1 = pct(zs, 0.98);
    v.cx = (x0 + x1) / 2, v.cy = (y0 + y1) / 2, v.cz = (z0 + z1) / 2, v.groundY = y0;
    const float ext = std::max({x1 - x0, y1 - y0, z1 - z0, 1e-4f});
    v.scale = float(std::min(w, h)) * 0.8f / ext;
    return v;
}
}  // namespace hp::hk
