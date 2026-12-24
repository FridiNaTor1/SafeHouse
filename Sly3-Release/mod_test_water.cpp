// Private water test only. Use the same GLOB, SHD and SAA path as the
// world's moving surfaces. This mesh never participates in collision.
#ifdef SLY_RUNTIME_BEHAVIOR
#include "mod_test_water.h"
#include "glob.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace sly3 {
namespace {
constexpr float tau = 2.f * std::numbers::pi_v<float>;
constexpr int res = 512;
constexpr float outer = 43000.f; // cm, outside all four corners of the test area

float smooth(float a, float b, float v)
{
    const float t = std::clamp((v - a) / (b - a), 0.f, 1.f);
    return t * t * (3.f - 2.f * t);
}

// Periodic value noise. Both the noise and its first derivative meet at
// the wrap, including where a second octave bends the sampling position.
float noise(float u, float v, int width, int height)
{
    const float x = u * width, y = v * height;
    const int i = int(std::floor(x)), j = int(std::floor(y));
    auto point = [=](int a, int b) {
        uint32_t h = (uint32_t(a) & (width - 1)) + (uint32_t(b) & (height - 1)) * 1093u;
        h = (h ^ (h >> 16)) * 0x7feb352du;
        h = (h ^ (h >> 15)) * 0x846ca68bu;
        return float((h ^ (h >> 16)) & 65535) / 65535.f;
    };
    const float tx = smooth(0, 1, x - i), ty = smooth(0, 1, y - j);
    return std::lerp(std::lerp(point(i, j), point(i + 1, j), tx),
                     std::lerp(point(i, j + 1), point(i + 1, j + 1), tx), ty);
}

struct Layer {
    BMP bmp;
    SHD shader;
    SAA offset;
    void init(std::vector<uint8_t>&& rgba, bool translucent)
    {
        bmp.dx = bmp.dy = res;
        bmp.cb = uint32_t(rgba.size());
        bmp.pab = std::make_shared<const std::vector<uint8_t>>(std::move(rgba));
        auto& tex = shader.atex.emplace_back();
        tex.pshd = &shader;
        tex.apbmp.push_back(&bmp);
        tex.apclut.push_back(nullptr);
        auto& pass = shader.apass.emplace_back();
        pass.test = 0x50000;
        pass.fBlend = translucent;
        pass.alpha = 0x44;
        shader.cregs = shader.cframe = 1;
    }
};

// One test world per process. Keep material and bitmap addresses stable for
// the native texture caches. Only SAA offsets change during a frame.
struct Basin {
    Layer swell, ripples, foam;
    SHD sky;
    double seconds = 0;
    Basin()
    {
        auto& skyPass = sky.apass.emplace_back();
        skyPass.test = 0x50000;
        skyPass.fBlend = skyPass.fTextured = false;
        sky.cregs = 1;
        std::vector<uint8_t> deep(res * res * 4), crests(deep.size()), froth(deep.size());
        for (int y = 0; y < res; ++y)
            for (int x = 0; x < res; ++x) {
                const float u = float(x) / res, v = float(y) / res;
                const float bend = noise(u, v, 8, 8) - .5f;
                const float a = u + .068f * bend + .012f * noise(v, u, 32, 16);
                const float b = v + .043f * noise(u, v, 8, 16);
                const float h = .60f * noise(a, b, 16, 8) + .28f * noise(a, b, 32, 16)
                              + .12f * noise(a, b, 64, 32);
                const float band = smooth(.33f, .52f, h);
                const float edge = smooth(.6f, .63f, h) - smooth(.635f, .695f, h);
                const float light = .27f * h + .33f * band + .26f * smooth(.59f, .81f, h) + .14f * edge;
                const int i = 4 * (y * res + x);
                deep[i] = uint8_t(9 + 25 * light);
                deep[i+1] = uint8_t(37 + 71 * light);
                deep[i+2] = uint8_t(53 + 70 * light);
                deep[i+3] = 128;

                const float chop = .73f * noise(a, b, 32, 8) + .27f * noise(a, b, 64, 32);
                const float streak = smooth(.67f, .71f, chop) - smooth(.718f, .77f, chop);
                const float glint = smooth(.77f, .88f, chop);
                crests[i] = uint8_t(66 + 125 * glint);
                crests[i+1] = uint8_t(154 + 87 * glint);
                crests[i+2] = uint8_t(159 + 76 * glint);
                crests[i+3] = uint8_t(14 * smooth(.32f,.64f,chop) + 31 * streak + 47 * glint);
                const float grain = noise(a, b, 128, 128);
                const float bubble = smooth(.48f, .67f, .35f * h + .27f * grain + .38f * chop);
                froth[i]   = uint8_t(100 + 142 * bubble);
                froth[i+1] = uint8_t(203 + 52 * bubble);
                froth[i+2] = uint8_t(207 + 45 * bubble);
                froth[i+3] = uint8_t(17 + 100 * bubble + 11 * grain);
            }
        swell.init(std::move(deep), false);
        ripples.init(std::move(crests), true);
        foam.init(std::move(froth), true);
    }
};

Basin& sea()
{
    static Basin basin;
    return basin;
}

GLOB& batch(GLOBSET& model, SHD& surface, SAA* anim = nullptr)
{
    auto& glob = model.aglob.emplace_back();
    glob.rp3 = 2;
    glob.rp = Rp2FromRp3(glob.rp3);
    glob.rtck = -1;
    glob.uFog = 0;
    glob.sMRD = 1e10f;
    glob.sRadius = model.sRadius;
    glob.fDraw = true;
    auto& sub = glob.asubglob.emplace_back();
    sub.pshd = &surface;
    sub.psaa = anim;
    return glob;
}

void add(GLOB& g, glm::vec3 p, glm::vec2 uv, uint32_t color)
{
    auto& v = g.avtx.emplace_back();
    v.pos = p;
    v.normal = {0, 0, 1};
    v.uv = uv;
    v.rgbaA = v.rgbaB = v.rgbaSrc = color;
}

void finish(GLOB& g)
{
    auto& sub = g.asubglob.front();
    sub.cvtx = uint32_t(g.avtx.size());
    sub.indexCount = uint32_t(g.aindex.size());
}

// The basin is wider than the playable area. Its two texture scales are
// independent, with a different wind direction for the smaller ripples.
void surface(GLOBSET& model, Layer& layer, bool top)
{
    auto& g = batch(model, layer.shader, &layer.offset);
    g.uFog = 1.25f;
    constexpr int n = 80;
    for (int j = 0; j <= n; ++j)
        for (int i = 0; i <= n; ++i) {
            const float x = outer * (2.f * i / n - 1), y = outer * (2.f * j / n - 1);
            const glm::vec2 uv = top ? glm::vec2(x - .38f*y, .38f*x + y) / 1140.f
                                     : glm::vec2(x + .22f*y, y - .22f*x) / 2010.f;
            const float distance = std::sqrt(x*x + y*y);
            const float fade = smooth(24000, outer, distance);
            const uint32_t color = top ? (uint32_t(125 * (1 - fade)) << 24) | 0x808080u
                                       : 0x80808080u + uint32_t(70 * fade) * 0x010101u;
            add(g, {x,y,top ? .1f : 0.f}, uv, color);
            if (i && j) {
                const auto k = uint32_t(g.avtx.size()-1);
                g.aindex.insert(g.aindex.end(), {k-n-2,k-n-1,k,k-n-2,k,k-1});
            }
        }
    finish(g);
}

// Close the far edge with an inward-facing, misty sky and two broken
// ridgelines. They are scenery beyond the travel bounds, never obstacles.
void horizon(GLOBSET& model, SHD& material)
{
    auto& g = batch(model, material);
    constexpr int n = 384;
    auto strip = [&](float radius, float bottom, auto height, uint32_t base, uint32_t rim) {
        for (int i = 0; i <= n; ++i) {
            const float t = float(i % n) / n;
            const float x = radius * std::cos(t * tau), y = radius * std::sin(t * tau);
            add(g, {x,y,bottom}, {0,0}, base);
            add(g, {x,y,height(t)}, {0,0}, rim);
            if (i) {
                const auto k = uint32_t(g.avtx.size()-1);
                g.aindex.insert(g.aindex.end(), {k-3,k-2,k,k-3,k,k-1});
            }
        }
    };
    strip(outer - 100, -90.f, [](float){return 9000.f;}, 0x80DFCE96u, 0x807E4629u);
    for (int ridge = 0; ridge < 2; ++ridge) {
        strip(outer - 1100 - 4800 * ridge, -50.f, [=](float t) {
            const float v = ridge ? .37f : .89f;
            const float height = .61f * noise(t,v,16,8) + .27f * noise(t,v,32,8)
                               + .12f * noise(t,v,128,8);
            return std::max(-20.f, (height - (ridge ? .53f : .42f)) * (ridge ? 3500 : 4900));
        }, ridge ? 0x809B885Bu : 0x80C6B788u, ridge ? 0x80634427u : 0x80947854u);
    }
    finish(g);
}
} // namespace

// Two small deck markers and an expanding splash. Local unit rings keep
// the vertex data static while their transforms follow the moving hull.
void AppendTestDeckEffects(GLOBSET& model)
{
    for (int layer = 0; layer < 3; ++layer) {
        auto& g = batch(model, sea().sky);
        g.sRadius = 1.5f;
        const bool splash = layer == 2;
        const auto color = splash ? 0x80fff7ccu : 0x8065d6ffu;
        constexpr int steps = 48;
        for (int i = 0; i <= steps; ++i) {
            const float a = tau * i / steps;
            const glm::vec3 dir(std::cos(a), std::sin(a), 0);
            add(g, dir * (splash ? .87f : .76f), {}, color);
            add(g, dir + glm::vec3(0,0,splash && i % 3 == 0 ? .62f : .03f), {}, color);
            if (i && (splash || i % 12 != 0)) {
                const auto k = uint32_t(g.avtx.size()-1);
                g.aindex.insert(g.aindex.end(), {k-3,k-2,k,k-3,k,k-1});
            }
        }
        finish(g);
    }
}

// An animated ribbon on either side of the hull and churn behind the
// stern. The model's own GLB nodes keep their indices and transforms.
void AppendTestWake(GLOBSET& model, float halfLength, float halfBeam)
{
    auto& foam = sea().foam;
    auto& g = batch(model, foam.shader, &foam.offset);
    g.sRadius = 0;
    const float beam = std::max(20.f, halfBeam);
    const float length = std::max(beam, halfLength);
    constexpr int steps = 30;
    auto ribbon = [&](float side, bool centre) {
        for (int i = 0; i <= steps; ++i) {
            const float t = float(i) / steps;
            const float fade = smooth(0, .13f, t) * (1.f - smooth(.18f, 1, t));
            const float trail = centre ? .36f + 2.15f * t : -.19f + 2.65f * t;
            const float edge = centre ? 0.f : side * (.64f + .74f * std::sqrt(t) + 1.05f * t);
            const float width = centre ? .53f + .66f*t : .035f + .52f*t;
            // Triangular falloff across the crest. Phase the two sides differently.
            for (int k = 0; k < 5; ++k) {
                const float f = .5f * k - 1.f;
                const float coverage = (1.f - std::abs(f)) * fade;
                const uint32_t alpha = uint32_t((centre ? 67.f : 125.f) * coverage);
                const glm::vec3 p(-length * trail, beam * (edge + width*f), 0);
                add(g, p, {t * 1.8f, .29f * f + .31f * side}, (alpha << 24) | 0x808080u);
                g.sRadius = std::max(g.sRadius, glm::length(p));
                if (i && k) {
                    const auto n = uint32_t(g.avtx.size()-1);
                    g.aindex.insert(g.aindex.end(), {n-6,n-5,n,n-6,n,n-1});
                }
            }
        }
    };
    ribbon(0,true);
    ribbon(1,false);
    ribbon(-1,false);
    finish(g);
}

std::shared_ptr<GLOBSET> BuildTestSea(ALO* floor)
{
    auto model = std::make_shared<GLOBSET>();
    model->palo = floor;
    model->sRadius = outer * 1.42f;
    Basin& material = sea();
    material.seconds = 0;
    AdvanceTestSea(0);
    surface(*model, material.swell, false);
    surface(*model, material.ripples, true);
    horizon(*model, material.sky);
    return model;
}

void AdvanceTestSea(float seconds)
{
    Basin& m = sea();
    m.seconds = std::fmod(m.seconds + seconds, 1000.);
    const auto offset = [&](int cycles) {
        return int16_t(std::lround(4096 * std::fmod(m.seconds * cycles / 1000., 1.)));
    };
    m.swell.offset.du = offset(8);
    m.swell.offset.dv = offset(-5);
    m.ripples.offset.du = offset(-21);
    m.ripples.offset.dv = offset(-11);
    m.foam.offset.du = offset(-630);
}
} // namespace sly3
#endif
