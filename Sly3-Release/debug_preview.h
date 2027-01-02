#pragma once

// Read a frozen pose from the current or a kept world. No insertion in the
// scene, material loads, animation steps or temporary edits to the live actor.
#include "alo.h"
#include "bone.h"
#include "game/sly3.h"
#include "gl.h"
#include "glob.h"
#include "hud.h"
#include "pcloader.h"
#include "worldaccess.h"
#include "../platform/draw_packet.h"
#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace debugmodel {
class Preview {
    struct Point {
        glm::vec3 p, normal, color;
        glm::vec2 uv;
        glm::vec3 lit;
        int base = -1, add = -1;
    };
    struct Image {
        size_t w, h;
        bool clampS, clampT;
        std::vector<uint8_t> pixels;

        glm::vec4 sample(glm::vec2 uv) const {
            auto coord = [](float t, bool clamp, size_t dim) {
                const float u = clamp ? std::clamp(t, 0.f, 1.f) : t - std::floor(t);
                return std::min(dim - 1, size_t(u * float(dim)));
            };
            const auto* t = pixels.data() + 4*(coord(uv.y,clampT,h)*w + coord(uv.x,clampS,w));
            return glm::vec4(t[0], t[1], t[2], t[3]) / 128.f;
        }
    };
    std::vector<Image> images;
    // Only while collecting the pose. Never follow a world pointer during rotation.
    std::vector<TEXSEL> sources;
    static constexpr int side = 256;
    GLuint texture = 0;
    float lastAngle = 0;
    bool angleCached = false, textured = false;
    std::vector<Point> points;
    std::vector<CHud::ModelPoint> screen;
    const LO* key = nullptr;
    glm::vec3 centre{};
    float radius = 0.0f;
    bool body = false;   // a character: only its solid groups (rp 4), without glows, shadows and shields
    static constexpr size_t limit = 3 * 14000;
    size_t pixelsLeft = 0, verticesLeft = 0;

    static bool valid(const glm::vec3& p) {
        return glm::all(glm::lessThan(glm::abs(p), glm::vec3(1e7f)));
    }

    static glm::vec3 rgb(uint32_t c) {
        return glm::vec3(c & 255u, (c >> 8) & 255u, (c >> 16) & 255u);
    }

    int decode(const TEXSEL& tex) {
        if (!tex.pbmp || !tex.pbmp->dx || !tex.pbmp->dy) return -1;
        for (size_t i = 0; i < sources.size(); ++i) {
            const auto& s = sources[i];
            if (s.pbmp == tex.pbmp && s.pclut == tex.pclut &&
                s.fClampS == tex.fClampS && s.fClampT == tex.fClampT) return int(i);
        }
        const size_t w = tex.pbmp->dx, h = tex.pbmp->dy;
        if (w*h > pixelsLeft || sources.size() >= 256) return -1;
        pixelsLeft -= w*h;
        Image image{w,h,tex.fClampS,tex.fClampT,{}};
        std::string error;
        if (!FDecodeTexture(tex.pbmp, tex.pclut, image.pixels, error)) return -1;
        images.push_back(std::move(image));
        sources.push_back(tex);
        return int(sources.size()-1);
    }

    void tint(const GLOB& shape, std::vector<Point>& vertices) {
        for (const auto& sub : shape.asubglob) {
            const size_t first = sub.ivtxFirst;
            if (!sub.pshd || sub.pshd->shdk == SHDK2_Shadow || sub.pshd->shdk == SHDK2_Volume ||
                first >= vertices.size() || sub.cvtx > vertices.size() - first) continue;
            // Lit strips store the full-colour CLUT in pass 0, the ambient
            // one in 1. Pass 2 is depth only. Prefer colour under memory pressure.
            const int frame = sub.psaa ? sub.psaa->iframe : 0;
            const bool lit = sub.pshd->shdk == SHDK2_Lit || sub.pshd->shdk == SHDK2_ThreeWay;
            const int diffuse = decode(TexselFromShd(sub.pshd, frame, 0));
            const int ambient = lit ? decode(TexselFromShd(sub.pshd, frame, 1)) : -1;
            for (size_t i = first; i < first + sub.cvtx; ++i) {
                auto& v = vertices[i];
                v.base = ambient >= 0 ? ambient : diffuse;
                if (ambient >= 0 && diffuse >= 0 && ambient != diffuse) {
                    v.add = diffuse;
                    // A kept world hasn't necessarily run the forward light
                    // bake yet. Supply neutral illumination for the colour layer.
                    if (shape.avtx[i].fUnbaked && !(shape.avtx[i].rgbaB & 0x00ffffffu)) {
                        v.lit = glm::mix(glm::vec3(128.f), v.color, .5f);
                        v.color *= .35f;
                    }
                }
            }
        }
    }

    void collect(ALO* a, const glm::mat4& local, int depth, int& budget) {
        if (!a || depth > 3 || budget-- <= 0 || points.size() >= limit) return;
        const auto* bindings = PaabindOfAlo(a);
        if (!bindings || bindings->empty()) bindings = PaabindKept(a);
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
                    shape.avtx.empty() || shape.avtx.size() > 65536 || shape.avtx.size() > verticesLeft) continue;
                verticesLeft -= shape.avtx.size();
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
                                        rgb(v.rgbaA), v.uv, rgb(v.rgbaB)});
                }
                tint(shape, vertices);
                for (size_t t = 0; t+2 < shape.aindex.size() && points.size() < limit; t += 3) {
                    auto x = shape.aindex[t], y = shape.aindex[t+1], z = shape.aindex[t+2];
                    if (x >= vertices.size() || y >= vertices.size() || z >= vertices.size()) continue;
                    const auto &v0 = vertices[x], &v1 = vertices[y], &v2 = vertices[z];
                    if (!valid(v0.p) || !valid(v1.p) || !valid(v2.p)) continue;
                    const auto f = glm::cross(v1.p-v0.p, v2.p-v0.p);
                    if (glm::dot(f,f) < 1e-10f) continue;
                    for (const auto* v : {&v0,&v1,&v2}) {
                        points.push_back(*v);
                        if (glm::dot(v->normal,v->normal) <= .5f) points.back().normal = glm::normalize(f);
                    }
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
        verticesLeft = 128 * 1024;
        collect(actor, glm::inverse(frame), 0, budget);
        sources.clear();
        if (points.empty()) return;
        glm::vec3 lo = points[0].p, hi = lo;
        for (const auto& point : points) {
            lo = glm::min(lo, point.p);
            hi = glm::max(hi, point.p);
        }
        centre = (lo + hi) * 0.5f;
        for (const auto& point : points) radius = std::max(radius, glm::length(point.p - centre));
    }

    // The HUD's solid triangles have no UVs. Rasterize the small, orthographic
    // view only on selection or rotation, then submit one native HUD quad.
    bool render(const glm::vec3& right, const glm::vec3& up, const glm::vec3& eye,
                const glm::vec3& keyLight) {
        std::vector<uint8_t> pixels(side*side*4, 0);
        std::vector<float> depth(side*side, -2.f);
        size_t remaining = 64 * side * side;
        int covered = 0;
        const auto project = [&](const Point& point) {
            const auto v = (point.p - centre)/radius;
            return glm::vec3(side * (.5f + .485f*glm::dot(right,v)),
                             side * (.5f + .485f*glm::dot(up,v)), glm::dot(eye,v));
        };
        const auto shade = [&](const Point& point) {
            const float edge = 1.f - std::min(1.f,std::abs(glm::dot(eye,point.normal)));
            return glm::vec2(.78f + .35f*std::max(0.f,glm::dot(keyLight,point.normal)), 5.f + 16.f*edge*edge);
        };
        const auto cross = [](glm::vec2 a, glm::vec2 b) { return a.x*b.y - a.y*b.x; };
        for (size_t t = 0; t+2 < points.size(); t += 3) {
            const Point &a = points[t], &b = points[t+1], &c = points[t+2];
            const auto p = project(a), q = project(b), r = project(c);
            const glm::vec2 ab(q-p), ac(r-p);
            const float det = cross(ab,ac);
            if (std::abs(det) < .001f) continue;
            const auto lo = glm::ivec2(glm::vec2(glm::max(glm::vec3(0),glm::min(p,glm::min(q,r)))));
            const auto hi = glm::ivec2(glm::vec2(glm::min(glm::vec3(side-1),glm::max(p,glm::max(q,r)))));
            const auto area = size_t(hi.x-lo.x+1)*size_t(hi.y-lo.y+1);
            if (area > remaining) return false;
            remaining -= area;
            const auto sa = shade(a), sb = shade(b), sc = shade(c);
            for (int y = lo.y; y <= hi.y; ++y) for (int x = lo.x; x <= hi.x; ++x) {
                const glm::vec2 d(x+.5f-p.x, y+.5f-p.y);
                const float u = cross(d,ac)/det, v = cross(ab,d)/det, w = 1.f-u-v;
                if (u < -.00001f || v < -.00001f || w < -.00001f) continue;
                const int i = y*side+x;
                const float z = w*p.z + u*q.z + v*r.z;
                if (z <= depth[i]) continue;
                auto color = w*a.color + u*b.color + v*c.color;
                const auto uv = w*a.uv + u*b.uv + v*c.uv;
                if (a.base >= 0 && std::isfinite(uv.x) && std::isfinite(uv.y)) {
                    const auto base = images[a.base].sample(uv);
                    if (base.a < .125f) continue;
                    color *= glm::vec3(base);
                    if (a.add >= 0) {
                        const auto add = images[a.add].sample(uv);
                        color += (w*a.lit + u*b.lit + v*c.lit)*glm::vec3(add)*std::min(1.f,add.a);
                    }
                }
                const auto light = w*sa + u*sb + v*sc;
                color = color*light.x + glm::vec3(light.y);
                if (!pixels[i*4+3]) ++covered;
                for (int k = 0; k < 3; ++k)
                    pixels[i*4+k] = uint8_t(std::clamp(color[k], 0.f, 255.f));
                pixels[i*4+3] = 255;
                depth[i] = z;
            }
        }
        if (!covered) return false;
        if (!texture) texture = GlNewTexture(side,side,GL_LINEAR,true);
        if (!texture) return false;
        if (const auto* packets = PpacketsTex()) {
            packets->uploadTexture(texture,0,0,0,0,side,side,pixels.data());
            packets->generateMipmaps(texture);
        } else {
            glBindTexture(GL_TEXTURE_2D,texture);
            glTexSubImage2D(GL_TEXTURE_2D,0,0,0,side,side,GL_RGBA,GL_UNSIGNED_BYTE,pixels.data());
            glGenerateMipmap(GL_TEXTURE_2D);
        }
        return true;
    }

public:
    void reset() {
        if (texture) GlDeleteTexture(texture);
        texture = 0;
        angleCached = textured = false;
        images.clear();
        key = nullptr; points.clear(); screen.clear(); radius = 0;
    }
    bool draw(LO* model, float cx, float cy, float width, float height, float angle) {
        if (key != model) snapshot(model);
        if (radius < .001f || !model || width < 1 || height < 1 || !std::isfinite(angle)) return false;
        // Orthographic turntable. Correct the 640 x 448 canvas pixel aspect.
        const glm::vec3 right(-std::cos(angle), std::sin(angle), 0);
        const glm::vec3 eye(.974f * right.y, -.974f * right.x, .226f);
        const auto up = glm::cross(eye, right);
        const float kx = 480.0f / 448.0f;
        const float scale = std::min(height, width / kx) * .485f / radius;
        const auto keyLight = glm::normalize(eye + up * 1.10f - right * .70f);
        if (!angleCached || angle != lastAngle) {
            textured = render(right, up, eye, keyLight);
            lastAngle = angle;
            angleCached = true;
        }
        if (textured) {
            const float h = .5f * std::min(height,width/kx), w = h*kx;
            g_hud.DrawTexQuad(texture,cx-w,cy-h,cx+w,cy+h,0,0,1,1,glm::vec4(128.f),.974f);
            return true;
        }
        // A pathological mesh or failed texture allocation must still leave a
        // complete silhouette, never a partially drawn image from the last view.
        screen.clear();
        screen.reserve(points.size());
        for (const auto& point : points) {
            const auto p = point.p - centre;
            const auto n = point.normal;
            const float edge = 1.f - std::min(1.f,std::abs(glm::dot(eye,n)));
            const float light = std::max(0.0f,glm::dot(keyLight,n));
            auto tint = point.color;
            if (point.base >= 0 && std::isfinite(point.uv.x) && std::isfinite(point.uv.y)) {
                const auto base = images[point.base].sample(point.uv);
                if (base.a > 0) tint *= glm::vec3(base);
                if (point.add >= 0) tint += point.lit * glm::vec3(images[point.add].sample(point.uv));
            }
            const auto color = glm::min(glm::vec3(255.f), tint * (.69f + .38f*light)
                                        + glm::vec3(8.f + 24.f*edge*edge));
            screen.push_back({{cx + scale*kx*glm::dot(right,p), cy - scale*glm::dot(up,p)},
                              glm::vec4(color,128.f), .974f + .020f*glm::dot(eye,p)/radius});
        }
        g_hud.DrawModel(screen);
        return true;
    }
};
}
