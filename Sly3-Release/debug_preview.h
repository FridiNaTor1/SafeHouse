#pragma once

// Read a frozen pose from the current or a kept world. No insertion in the
// scene, material loads, animation steps or temporary edits to the live actor.
#include "alo.h"
#include "bone.h"
#include "game/sly3.h"
#include "glob.h"
#include "hud.h"
#include "worldaccess.h"
#include <algorithm>
#include <cmath>
#include <vector>

namespace debugmodel {
class Preview {
    struct Point { glm::vec3 p, normal, color; };
    std::vector<Point> points;
    std::vector<CHud::ModelPoint> screen;
    const LO* key = nullptr;
    glm::vec3 centre{};
    float radius = 0.0f;
    bool body = false;   // a character: only its solid groups (rp 4), without glows, shadows and shields
    static constexpr size_t limit = 3 * 14000;
    size_t pixelsLeft = 0;

    static bool valid(const glm::vec3& p) {
        return glm::all(glm::lessThan(glm::abs(p), glm::vec3(1e7f)));
    }

    static glm::vec3 rgb(uint32_t c) {
        return glm::vec3(c & 255u, (c >> 8) & 255u, (c >> 16) & 255u);
    }

    // HUD triangles interpolate colours only. Sample the resident bitmap at
    // each strip vertex once per snapshot, keeping vertex colours on failure.
    void tint(const GLOB& shape, std::vector<Point>& vertices) {
        std::vector<uint8_t> rgba;
        std::string error;
        for (const auto& sub : shape.asubglob) {
            const size_t first = sub.ivtxFirst;
            if (!sub.pshd || first >= vertices.size() || sub.cvtx > vertices.size() - first) continue;
            for (const auto& pass : sub.pshd->apass) {
                // The lit material adds colour B. Skip its optional depth-only pass.
                const bool add = pass.icolor == 1 && pass.itexPass == 0;
                if (!pass.fTextured || (pass.icolor != 0 && !add)) continue;
                const auto tex = TexselFromShd(sub.pshd, sub.psaa ? sub.psaa->iframe : 0, pass.itexPass);
                if (!tex.pbmp) break;
                const size_t w = tex.pbmp->dx, h = tex.pbmp->dy;
                if (!w || !h || w*h > pixelsLeft) break;
                pixelsLeft -= w*h;
                if (!FDecodeTexture(tex.pbmp, tex.pclut, rgba, error)) break;
                auto coord = [](float uv, bool clamp, size_t dim) {
                    const float u = clamp ? std::clamp(uv, 0.f, 1.f) : uv - std::floor(uv);
                    return std::min(dim - 1, size_t(u * float(dim)));
                };
                for (size_t i = first; i < first + sub.cvtx; ++i) {
                    const auto uv = shape.avtx[i].uv;
                    if (!std::isfinite(uv.x) || !std::isfinite(uv.y)) continue;
                    const auto* t = rgba.data() + 4*(coord(uv.y, tex.fClampT, h)*w + coord(uv.x, tex.fClampS, w));
                    const auto texel = glm::vec3(t[0],t[1],t[2]) / 128.f;
                    if (add) vertices[i].color += rgb(shape.avtx[i].rgbaB) * texel;
                    else if (t[3]) vertices[i].color *= texel;
                }
            }
        }
    }

    void collect(ALO* a, const glm::mat4& local, int depth, int& budget) {
        if (!a || depth > 3 || budget-- <= 0 || points.size() >= limit) return;
        const auto* bindings = PaabindOfAlo(a);
        if (a->pglobset) {
            const auto& groups = a->pglobset->aglob;
            std::vector<glm::mat4> palette;
            std::vector<Point> vertices;
            for (size_t i = 0; i < groups.size() && points.size() < limit; ++i) {
                const auto& g = groups[i];
                if (!FAloGlobShown(a, g.n0, !(g.grfGroup & 0x800)) || (body && g.rp != 4)) continue;
                const size_t j = g.iglobTemplate < 0 ? i : size_t(g.iglobTemplate);
                if (j >= groups.size()) continue;
                const auto& shape = groups[j];
                if (shape.meshk != MESHK_Strips || shape.fNoMesh || shape.aindex.empty() ||
                    shape.avtx.empty() || shape.avtx.size() > 65536) continue;
                const XF* ref = g.oidOwner >= 0 ? PxfOfGlobRef(a, g.oidOwner) : nullptr;
                glm::mat4 group = local * (ref ? ref->matWorld : MatWorldOfAlo(a));
                if (g.fMatrix) group *= g.dmat;
                palette.clear();
                if (FGlobBoneMatricesOf(bindings, int(g.abone.empty() ? j : i), &palette))
                    for (auto& m : palette) m = local * m;
                vertices.clear();
                for (const auto& v : shape.avtx) {
                    glm::mat4 skin(0.0f);
                    int weights = 0;
                    if (!palette.empty()) for (int k = 0; k < 4; ++k)
                        if (v.aw[k] && v.abone[k] < palette.size()) {
                            weights += v.aw[k];
                            skin += float(v.aw[k]) * palette[v.abone[k]];
                        }
                    const auto m = weights ? skin / float(weights) : group;
                    const glm::vec3 p(m * glm::vec4(v.pos, 1));
                    const glm::vec3 n(glm::mat3(m) * v.normal);
                    vertices.push_back({p, valid(n) && glm::dot(n,n) > 1e-8f ? glm::normalize(n) : glm::vec3(0),
                                        rgb(v.rgbaA)});
                }
                tint(shape, vertices);
                for (size_t t = 0; t+2 < shape.aindex.size() && points.size() < limit; t += 3) {
                    auto x = shape.aindex[t], y = shape.aindex[t+1], z = shape.aindex[t+2];
                    if (x >= vertices.size() || y >= vertices.size() || z >= vertices.size()) continue;
                    const auto &v0 = vertices[x], &v1 = vertices[y], &v2 = vertices[z];
                    if (!valid(v0.p) || !valid(v1.p) || !valid(v2.p)) continue;
                    const auto f = glm::cross(v1.p-v0.p, v2.p-v0.p);
                    if (glm::dot(f,f) < 1e-10f) continue;
                    for (const auto* v : {&v0,&v1,&v2})
                        points.push_back({v->p, glm::dot(v->normal,v->normal) > .5f ? v->normal : glm::normalize(f), v->color});
                }
            }
        }
        for (auto* child : a->aploChild) {
            if (budget <= 0 || points.size() >= limit) break;
            // (a part the world has taken out: the effects, map markers and spare
            // equipment every character owns and shows only at their moment)
            if (child && child->paloParent == a && !child->fRemoved && !child->fRemoveAtStart)
                collect(dynamic_cast<ALO*>(child), local, depth+1, budget);
        }
    }

    void snapshot(LO* model) {
        reset();
        auto* actor = dynamic_cast<ALO*>(model);
        if (!actor) return;
        key = actor;
        const auto frame = MatWorldOfAlo(actor);
        if (!(std::abs(glm::determinant(frame)) > 1e-8f)) return;
        body = FIsLoDerivedFrom(actor, sly3::CID_PLAYER) || FIsLoDerivedFrom(actor, sly3::CID_GUARD) ||
               actor->Cid() == 0x57;   // (Dimitri diving)
        int budget = 32;
        pixelsLeft = 4 * 1024 * 1024;
        collect(actor, glm::inverse(frame), 0, budget);
        if (points.empty()) return;
        glm::vec3 lo = points[0].p, hi = lo;
        for (const auto& point : points) {
            lo = glm::min(lo, point.p);
            hi = glm::max(hi, point.p);
        }
        centre = (lo + hi) * 0.5f;
        for (const auto& point : points) radius = std::max(radius, glm::length(point.p - centre));
    }

public:
    void reset() { key = nullptr; points.clear(); screen.clear(); radius = 0; }
    bool draw(LO* model, float cx, float cy, float width, float height, float angle) {
        if (key != model) snapshot(model);
        if (radius < .001f || !model || width < 1 || height < 1) return false;
        // Orthographic turntable. Correct the 640 x 448 canvas pixel aspect.
        const glm::vec3 right(-std::cos(angle), std::sin(angle), 0);
        const glm::vec3 eye(.974f * right.y, -.974f * right.x, .226f);
        const auto up = glm::cross(eye, right);
        const float kx = 480.0f / 448.0f;
        const float scale = std::min(height, width / kx) * .485f / radius;
        const auto keyLight = glm::normalize(eye + up * 1.10f - right * .70f);
        screen.clear();
        screen.reserve(points.size());
        for (const auto& point : points) {
            const auto p = point.p - centre;
            const auto n = point.normal;
            const float edge = 1.f - std::min(1.f,std::abs(glm::dot(eye,n)));
            const float light = std::max(0.0f,glm::dot(keyLight,n));
            const auto color = glm::min(glm::vec3(255.f), point.color * (.69f + .38f*light)
                                        + glm::vec3(8.f + 24.f*edge*edge));
            screen.push_back({{cx + scale*kx*glm::dot(right,p), cy - scale*glm::dot(up,p)},
                              glm::vec4(color,128.f), .974f + .020f*glm::dot(eye,p)/radius});
        }
        g_hud.DrawModel(screen);
        return true;
    }
};
}
