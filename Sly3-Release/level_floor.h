#pragma once

#include "level_design.h"
#include "glob.h"
#include "runtime/scene_api_box.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <vector>

// Static geometry for a private --mod-test-world level. The atmosphere pass
// owns the water surface. Neither water nor an empty cell has a floor.
namespace sly3::level_floor
{
constexpr int side = 64;
constexpr int block = 8;
constexpr float size = 200.f;
constexpr float bottom = -400.f;

inline bool solid(char c) { return c == '#' || c == 'X'; }
inline float west(int x) { return (x - side / 2) * size - size * .5f; }
inline float north(int y) { return (side / 2 - y) * size + size * .5f; }

// Keep a local broad-phase bound. Some native queries retain just 256 SOEs.
// Merge equal-height rectangles inside one block (at most 64 convex boxes).
// A crate and the rock supporting it form one solid column without a seam.
template<class Emit>
void spans(int x0, int y0, Emit emit)
{
    bool used[block][block]{};
    for (int j = 0; j < block; ++j)
        for (int i = 0; i < block; ++i) {
            const int x = x0 + i, y = y0 + j;
            const char c = level_design::cell(x, y);
            if (used[j][i] || !solid(c)) continue;
            auto same = [&](int u, int v) {
                return !used[v][u] && level_design::cell(x0 + u, y0 + v) == c;
            };
            int right = i + 1, end = j + 1;
            while (right < block && same(right, j)) ++right;
            while (end < block) {
                int u = i;
                while (u < right && same(u, end)) ++u;
                if (u != right) break;
                ++end;
            }
            for (int v = j; v < end; ++v)
                for (int u = i; u < right; ++u) used[v][u] = true;
            emit(glm::vec3(west(x), north(y0 + end), bottom),
                 glm::vec3(west(x0 + right), north(y), c == 'X' ? size : 0.f));
        }
}

enum Surface { Paving, Wall, Crate, Count };

// Original tileable cut stone and framed timber. Bake bevels, grain and
// corner rivets once. Both renderers use the same native texture path.
inline glm::ivec3 pixel(Surface kind, int x, int y)
{
    auto noise = [](int x, int y) {
        uint32_t h = uint32_t(x) * 15731u + uint32_t(y) * 789221u;
        h = (h ^ (h >> 11)) * 0x7feb352du;
        return int((h ^ (h >> 16)) & 15u) - 8;
    };
    if (kind == Crate) {
        const int u = std::min(x, 127-x), v = std::min(y, 127-y);
        const int rim = std::min(u, v), brace = std::abs(u-v);
        const int bolt = (u-7)*(u-7) + (v-7)*(v-7);
        if (bolt < 16) return bolt > 8 ? glm::ivec3(43,34,32) :
            (v < 7 ? glm::ivec3(242,200,112) : glm::ivec3(137,90,43));
        if (rim <= 1 || rim == 14 || (brace == 10 && rim > 14)) return {48,29,25};
        const bool beam = rim < 14 || brace < 10;
        const int grain = rim < 14 ? (u < v ? x : y) : (beam ? u-v : x);
        int light = noise(grain, (x+y)/29) + noise(grain, 0);
        if (rim == 2 || rim == 12 || (rim > 14 && brace == 8)) light += 40;
        if (!beam && (x % 16 < 2 || rim < 18 || brace < 14)) light -= 34;
        return (beam ? glm::ivec3(191,122,57) : glm::ivec3(139,77,39)) + light;
    }
    const int row = y/32, width = kind == Paving ? 32 : 64;
    const int col = (x + (row & 1)*width/2) % 128;
    const int u = col % width, v = y % 32;
    const int edge = std::min(std::min(u, width-1-u), std::min(v, 31-v));
    int light = noise(col/width, row)*2 + noise(x/6, y/5) + noise(x,y)/2;
    if (edge == 0) light -= 40;
    else if (u == 1 || v == 1) light += 28;
    else if (edge == 1) light -= 19;
    return (kind == Paving ? glm::ivec3(153,144,122) : glm::ivec3(96,102,105)) + light;
}

struct Material
{
    BMP bitmap;
    SHD shader;
    void init(Surface kind)
    {
        constexpr int res = 128;
        std::vector<uint8_t> pixels;
        pixels.reserve(res*res*4);
        for (int y = 0; y < res; ++y)
            for (int x = 0; x < res; ++x) {
                const auto rgb = pixel(kind, x, y);
                for (int i = 0; i < 3; ++i) pixels.push_back(uint8_t(std::clamp(rgb[i], 0, 255)));
                pixels.push_back(128);
            }
        bitmap.dx = bitmap.dy = res;
        bitmap.cb = uint32_t(pixels.size());
        bitmap.pab = std::make_shared<const std::vector<uint8_t>>(std::move(pixels));
        auto& tex = shader.atex.emplace_back();
        tex.pshd = &shader;
        tex.apbmp.push_back(&bitmap);
        tex.apclut.push_back(nullptr);
        auto& pass = shader.apass.emplace_back();
        pass.test = 0x50000;
        pass.fBlend = false;
        shader.cregs = shader.cframe = 1;
    }
};

inline SHD* shader(Surface kind)
{
    // TEX stores pointers to the shader and bitmap, so never move them.
    struct Palette {
        Material materials[Count];
        Palette() { for (int i = 0; i < Count; ++i) materials[i].init(Surface(i)); }
    };
    static Palette palette;
    return &palette.materials[kind].shader;
}

inline std::shared_ptr<GLOBSET> model(ALO* owner, int x0, int y0)
{
    auto result = std::make_shared<GLOBSET>();
    result->palo = owner;
    result->posCenter = {west(x0) + block*size*.5f, north(y0) - block*size*.5f, (bottom+size)*.5f};
    result->sRadius = glm::length(glm::vec3(block*size, block*size, size-bottom))*.5f;
    std::array<GLOB*, Count> batches{};
    result->aglob.reserve(Count);
    auto quad = [&](Surface kind, glm::vec3 p, glm::vec3 right, glm::vec3 up,
                    glm::vec2 uv, glm::vec2 span, uint32_t low, uint32_t high) {
        if (!batches[kind]) {
            auto& g = result->aglob.emplace_back();
            g.rp3 = 2;
            g.rp = Rp2FromRp3(g.rp3);
            g.rtck = -1;
            g.uFog = 1.f;
            g.sMRD = 1e10f;
            g.fDraw = true;
            g.posCenter = result->posCenter;
            g.sRadius = result->sRadius;
            g.asubglob.emplace_back().pshd = shader(kind);
            batches[kind] = &g;
        }
        auto& g = *batches[kind];
        const auto first = uint32_t(g.avtx.size());
        const auto n = glm::normalize(glm::cross(right, up));
        for (int i = 0; i < 4; ++i) {
            auto& vertex = g.avtx.emplace_back();
            const float s = i == 1 || i == 2 ? 1.f : 0.f, t = i < 2 ? 0.f : 1.f;
            vertex.pos = p + right*s + up*t;
            vertex.normal = n;
            vertex.uv = uv + glm::vec2(s, 1.f-t)*span;
            vertex.rgbaA = vertex.rgbaB = vertex.rgbaSrc = i < 2 ? low : high;
        }
        g.aindex.insert(g.aindex.end(), {first, first+1, first+2, first, first+2, first+3});
    };

    const glm::vec3 east(size,0,0), up(0,size,0);
    const glm::ivec2 neighbors[]{{0,1},{1,0},{0,-1},{-1,0}};
    const glm::vec3 edges[]{east,up,-east,-up};
    constexpr uint32_t tones[]{0x80757575u,0x80606060u,0x80686868u,0x80808080u};
    for (int y = y0; y < y0+block; ++y)
        for (int x = x0; x < x0+block; ++x) {
            const char c = level_design::cell(x,y);
            if (!solid(c)) continue;
            glm::vec3 p(west(x),north(y+1),0);
            const bool crate = c == 'X';
            const glm::vec2 uv((x%2)*.5f,(y%2)*.5f);
            quad(crate ? Crate : Paving, p + glm::vec3(0,0,crate ? size : 0.f), east, up,
                 crate ? glm::vec2(0) : uv, glm::vec2(crate ? 1.f : .5f), 0x80808080u, 0x80808080u);
            quad(Wall,p+glm::vec3(0,size,bottom),east,-up,uv,glm::vec2(.5f),0x80404040u,0x80404040u);
            for (int k = 0; k < 4; ++k) {
                char next = level_design::cell(x+neighbors[k].x,y+neighbors[k].y);
                if (crate && next != 'X')
                    quad(Crate,p,edges[k],glm::vec3(0,0,size),glm::vec2(0),glm::vec2(1),
                         0x804b4b4bu,tones[k]);
                if (!solid(next))
                    quad(Wall,p+glm::vec3(0,0,bottom),edges[k],glm::vec3(0,0,-bottom),
                         glm::vec2(0),glm::vec2(.5f,1.f),
                         level_design::water() ? 0x8050392du : 0x80434242u,tones[k]);
                p += edges[k];
            }
        }
    for (auto& g : result->aglob) {
        auto& surface = g.asubglob.front();
        surface.cvtx = uint32_t(g.avtx.size());
        surface.indexCount = uint32_t(g.aindex.size());
    }
    return result;
}
} // namespace sly3::level_floor
