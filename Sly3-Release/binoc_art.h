#pragma once

#include <algorithm>
#include <array>
#include <cmath>

namespace sly3::binocart {
// Work in the authored 640x448 display list, after its animation transforms.
// Set aside the central dial and both end caps. Stretch only the two rails.
// Split fans, strips and line art at identical boundaries so a long diagonal
// cannot tear away from a neighbouring short edge.
struct Layout {
    float extra;
    float ink;
    float inner;
    float outer;

    static constexpr Layout panel(float extra, float ink, bool tray, bool bentley)
    {
        // Bentley's notches meet the frame near x=82 and x=558. Extend
        // only the straight rails between those corners and the lamps.
        // The entire centre trim and the waveform keep their native width.
        if (bentley) return {extra, ink, 244.f, 250.f};
        return {extra, ink, tray ? 186.f : 104.f, tray ? 212.f : 204.f};
    }

    // The swimmer's own screen (27682) also carries the reticle, the
    // animated gauges and the surface splash. Move the gauge assemblies
    // intact. Only split the plain upper rail, glass and hose runs.
    static constexpr Layout dive(float extra, int elem, bool gaugeMask)
    {
        switch (elem) {
        case 3: case 29: case 31: return {extra, 0, 166, 222};
        case 30: return {extra, 0, 52, 118};
        case 4: case 5: case 11: case 12: case 13: case 14: case 16:
        case 18: case 19: case 21: case 23: case 24: case 25: case 28:
            return {extra, 0, 96, 116};
        case 26: // The surface tint and the gauge fill share this sprite.
            if (gaugeMask) return {extra, 0, 96, 116};
            break;
        }
        return {0, 0, 0, 1};
    }

    // Repeat the ribbed middle section of each air hose. Odd counts
    // preserve both ends, alternating directions give identical seams.
    template<class V, class Emit> void hoseBand(V a, V b, V c, Emit emit) const
    {
        const float side = a.pos.x < 320.f ? -1.f : 1.f;
        const float start = 320.f + side * inner;
        const float width = outer - inner;
        const float span = width + extra;
        auto t = [&](const V& v) { return (v.pos.x - start) * side / span; };
        const float u = t(a), v = t(b), w = t(c);
        if (std::min({u,v,w}) < -0.0001f || std::max({u,v,w}) > 1.0001f) {
            emit(a,b,c);
            return;
        }
        const int copies = 1 + 2 * std::clamp(int(span / (2 * width)), 0, 12);
        for (int i = 0; i < copies; ++i) {
            auto pos = [&](float f) {
                return start + side * span * (float(i) + ((i & 1) ? 1.f-f : f)) / float(copies);
            };
            a.pos.x = pos(u); b.pos.x = pos(v); c.pos.x = pos(w);
            if (i & 1) emit(a,c,b);
            else emit(a,b,c);
        }
    }

    template<class V> V place(V v) const
    {
        const float x = v.pos.x - 320.0f;
        const float y = v.pos.y;
        v.pos.x += std::copysign(extra * std::clamp((std::abs(x)-inner)/(outer-inner),0.f,1.f), x);
        // Keep the original alpha, black outline, translucent glass and
        // live targeting marks. Re-light opaque painted cels in their own hue.
        if (ink > 0 && v.rgba.a >= 88.f) {
            const float lum = v.rgba.r*.24f + v.rgba.g*.62f + v.rgba.b*.14f;
            const float peak = std::max({v.rgba.r,v.rgba.g,v.rgba.b});
            if (peak > 15.f && peak-lum > 3.f) {
                const float arch = std::abs(y-224.f)/224.f;
                const float sheen = std::clamp(1.f-std::abs(arch-.78f)*5.f,0.f,1.f);
                const float light = .12f + sheen*.31f - .17f*std::abs(x)/320.f;
                for (int i=0; i!=3; ++i) {
                    const float c = v.rgba[i];
                    const float polished = c*(1.f + light) + (c-lum)*.07f + sheen*std::min(16.f,peak*.16f);
                    v.rgba[i] = std::clamp(c+(polished-c)*ink,0.f,255.f);
                }
            }
        }
        return v;
    }

    template<class V> static V intersect(const V& a, const V& b, float cut)
    {
        const V& l = a.pos.x < b.pos.x ? a : b;
        const V& r = a.pos.x < b.pos.x ? b : a;
        const float f = (cut-l.pos.x)/(r.pos.x-l.pos.x);
        V v = l;
        v.pos.x = cut;
        v.pos.y += f*(r.pos.y-l.pos.y);
        return v; // All vertices in a screen polygon share colour and depth.
    }

    template<class V, class Emit> void line(V a, V b, Emit emit) const
    {
        if (extra > 0) {
            if (a.pos.x > b.pos.x) std::swap(a,b);
            for (float cut : {320-outer,320-inner,320+inner,320+outer}) {
                if (a.pos.x < cut && b.pos.x > cut) {
                    const V p = intersect(a,b,cut);
                    emit(place(a),place(p));
                    a = p;
                }
            }
        }
        emit(place(a),place(b));
    }

    template<class V, class Emit> void triangle(const V& a, const V& b, const V& c, Emit emit) const
    {
        const float lo = std::min({a.pos.x,b.pos.x,c.pos.x});
        const float hi = std::max({a.pos.x,b.pos.x,c.pos.x});
        if (extra <= 0 || hi <= 320-outer || lo >= 320+outer ||
            (lo >= 320-inner && hi <= 320+inner)) {
            emit(place(a),place(b),place(c));
            return;
        }
        // A triangle clipped to a vertical strip has at most five corners.
        std::array<V,6> poly{a,b,c}, left, right;
        const auto fan = [&](const auto& points,int n) {
            for (int i=2;i<n;++i) emit(place(points[0]),place(points[i-1]),place(points[i]));
        };
        int n = 3;
        for (float cut : {320-outer,320-inner,320+inner,320+outer}) {
            if (cut <= lo || cut >= hi) continue;
            int nl=0,nr=0;
            for (int i=0;i<n;++i) {
                const V& p=poly[i], &q=poly[(i+1)%n];
                if (p.pos.x <= cut) left[nl++]=p;
                if (p.pos.x >= cut) right[nr++]=p;
                if ((p.pos.x < cut && q.pos.x > cut) || (p.pos.x > cut && q.pos.x < cut)) {
                    const V t = intersect(p,q,cut);
                    left[nl++]=t;
                    right[nr++]=t;
                }
            }
            fan(left,nl);
            std::copy_n(right.begin(),nr,poly.begin());
            n=nr;
        }
        fan(poly,n);
    }
};
} // namespace sly3::binocart
