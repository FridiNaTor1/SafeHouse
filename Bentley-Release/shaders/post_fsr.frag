#version 430 core
// Upscaling ([Display] Upscaling, agl_frame.cpp; RENDER.md "Internal resolution and upscaling"): AMD FidelityFX Super
// Resolution 1.0, Sly 2's two passes (Sly2-Release/fsreasu.frag, fsrrcas.frag: the 32-bit path of AMD's ffx_fsr1.h,
// Copyright (c) 2021 Advanced Micro Devices, Inc., MIT licence: licenses/fidelityfx-fsr.txt) in the post chain's form.
// FSR 1: EASU (edge-adaptive spatial upsampling) from the scene's picture into a target of the window's size; FSR 2:
// RCAS (robust contrast-adaptive sharpening) of that into the next. The taps are texelFetch, clamped to the source.
uniform sampler2D uSource;
uniform ivec2 srcMin;   // the source rectangle's first texel
uniform ivec2 srcMax;   // and its last
uniform vec2 posOut;    // the output rectangle's corner in the target
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragColor;

#if FSR == 1
vec4 caneLoad(ivec2 p) { return texelFetch(uSource, p, 0); }
uniform vec4 con0;      // xy: output pixel -> source pixel scale, zw: 0.5 x scale - 0.5 (FsrEasuCon con0)

float caneRcpLo(float a) { return uintBitsToFloat(0x7ef07ebbu - floatBitsToUint(a)); }
float caneRsqLo(float a) { return uintBitsToFloat(0x5f347d74u - (floatBitsToUint(a) >> 1u)); }
vec3 caneTap(ivec2 p) { return caneLoad(clamp(p, srcMin, srcMax)).rgb; }

void caneTapF(inout vec3 aC, inout float aW, vec2 off, vec2 dir, vec2 len, float lob, float clp, vec3 c)
{
    vec2 v;
    v.x = (off.x * (dir.x)) + (off.y * dir.y);
    v.y = (off.x * (-dir.y)) + (off.y * dir.x);
    v *= len;
    float d2 = v.x * v.x + v.y * v.y;
    d2 = min(d2, clp);
    float wB = (2.0 / 5.0) * d2 + -1.0;
    float wA = lob * d2 + -1.0;
    wB *= wB;
    wA *= wA;
    wB = (25.0 / 16.0) * wB + -(25.0 / 16.0 - 1.0);
    float w = wB * wA;
    aC += c * w;
    aW += w;
}

void caneSetF(inout vec2 dir, inout float len, float w, float lA, float lB, float lC, float lD, float lE)
{
    float dc = lD - lC;
    float cb = lC - lB;
    float lenX = max(abs(dc), abs(cb));
    lenX = caneRcpLo(lenX);
    float dirX = lD - lB;
    dir.x += dirX * w;
    lenX = clamp(abs(dirX) * lenX, 0.0, 1.0);
    lenX *= lenX;
    len += lenX * w;
    float ec = lE - lC;
    float ca = lC - lA;
    float lenY = max(abs(ec), abs(ca));
    lenY = caneRcpLo(lenY);
    float dirY = lE - lA;
    dir.y += dirY * w;
    lenY = clamp(abs(dirY) * lenY, 0.0, 1.0);
    lenY *= lenY;
    len += lenY * w;
}

float caneLuma(vec3 c) { return c.b * 0.5 + (c.r * 0.5 + c.g); }

void main()
{
    vec2 ip = floor(gl_FragCoord.xy - posOut);
    vec2 pp = ip * con0.xy + con0.zw;
    vec2 fp = floor(pp);
    pp -= fp;
    ivec2 f0 = ivec2(fp) + srcMin;
    //    b c
    //  e f g h
    //  i j k l
    //    n o
    vec3 b = caneTap(f0 + ivec2(0, -1)), c = caneTap(f0 + ivec2(1, -1));
    vec3 e = caneTap(f0 + ivec2(-1, 0)), g = caneTap(f0 + ivec2(1, 0)), h = caneTap(f0 + ivec2(2, 0));
    vec3 i = caneTap(f0 + ivec2(-1, 1)), j = caneTap(f0 + ivec2(0, 1)), k = caneTap(f0 + ivec2(1, 1)), l = caneTap(f0 + ivec2(2, 1));
    vec3 n = caneTap(f0 + ivec2(0, 2)), o = caneTap(f0 + ivec2(1, 2));
    vec4 fA = caneLoad(clamp(f0, srcMin, srcMax));
    vec3 f = fA.rgb;
    float bL = caneLuma(b), cL = caneLuma(c), eL = caneLuma(e), fL = caneLuma(f), gL = caneLuma(g), hL = caneLuma(h);
    float iL = caneLuma(i), jL = caneLuma(j), kL = caneLuma(k), lL = caneLuma(l), nL = caneLuma(n), oL = caneLuma(o);
    vec2 dir = vec2(0.0);
    float len = 0.0;
    caneSetF(dir, len, (1.0 - pp.x) * (1.0 - pp.y), bL, eL, fL, gL, jL);
    caneSetF(dir, len, pp.x * (1.0 - pp.y), cL, fL, gL, hL, kL);
    caneSetF(dir, len, (1.0 - pp.x) * pp.y, fL, iL, jL, kL, nL);
    caneSetF(dir, len, pp.x * pp.y, gL, jL, kL, lL, oL);
    vec2 dir2 = dir * dir;
    float dirR = dir2.x + dir2.y;
    bool zro = dirR < (1.0 / 32768.0);
    dirR = caneRsqLo(dirR);
    dirR = zro ? 1.0 : dirR;
    dir.x = zro ? 1.0 : dir.x;
    dir *= vec2(dirR);
    len = len * 0.5;
    len *= len;
    float stretch = (dir.x * dir.x + dir.y * dir.y) * caneRcpLo(max(abs(dir.x), abs(dir.y)));
    vec2 len2 = vec2(1.0 + (stretch - 1.0) * len, 1.0 + -0.5 * len);
    float lob = 0.5 + ((1.0 / 4.0 - 0.04) - 0.5) * len;
    float clp = caneRcpLo(lob);
    vec3 min4 = min(min(min(f, g), j), k);
    vec3 max4 = max(max(max(f, g), j), k);
    vec3 aC = vec3(0.0);
    float aW = 0.0;
    caneTapF(aC, aW, vec2(0.0, -1.0) - pp, dir, len2, lob, clp, b);
    caneTapF(aC, aW, vec2(1.0, -1.0) - pp, dir, len2, lob, clp, c);
    caneTapF(aC, aW, vec2(-1.0, 1.0) - pp, dir, len2, lob, clp, i);
    caneTapF(aC, aW, vec2(0.0, 1.0) - pp, dir, len2, lob, clp, j);
    caneTapF(aC, aW, vec2(0.0, 0.0) - pp, dir, len2, lob, clp, f);
    caneTapF(aC, aW, vec2(-1.0, 0.0) - pp, dir, len2, lob, clp, e);
    caneTapF(aC, aW, vec2(1.0, 1.0) - pp, dir, len2, lob, clp, k);
    caneTapF(aC, aW, vec2(2.0, 1.0) - pp, dir, len2, lob, clp, l);
    caneTapF(aC, aW, vec2(2.0, 0.0) - pp, dir, len2, lob, clp, h);
    caneTapF(aC, aW, vec2(1.0, 0.0) - pp, dir, len2, lob, clp, g);
    caneTapF(aC, aW, vec2(1.0, 2.0) - pp, dir, len2, lob, clp, o);
    caneTapF(aC, aW, vec2(0.0, 2.0) - pp, dir, len2, lob, clp, n);
    // (the alpha: the nearest source texel's)
    fragColor = vec4(min(max4, max(min4, aC * vec3(1.0 / aW))), fA.a);
}
#else
uniform float sharpness;   // linear: 2^-stops (FsrRcasCon con.x), 1 the most

float caneRcpMed(float a) { float b = uintBitsToFloat(0x7ef19fffu - floatBitsToUint(a)); return b * (-b * a + 2.0); }
vec4 caneTap(ivec2 p) { return texelFetch(uSource, clamp(p, srcMin, srcMax), 0); }

void main()
{
    // (FSR_RCAS_LIMIT)
    const float kLimit = 0.25 - (1.0 / 16.0);
    ivec2 ip = ivec2(floor(gl_FragCoord.xy - posOut));
    ivec2 sp = ip + srcMin;
    //    b
    //  d e f
    //    h
    vec3 b = caneTap(sp + ivec2(0, -1)).rgb;
    vec3 d = caneTap(sp + ivec2(-1, 0)).rgb;
    vec4 ee = caneTap(sp);
    vec3 e = ee.rgb;
    vec3 f = caneTap(sp + ivec2(1, 0)).rgb;
    vec3 h = caneTap(sp + ivec2(0, 1)).rgb;
    vec3 mn4 = min(min(min(b, d), f), h);
    vec3 mx4 = max(max(max(b, d), f), h);
    vec2 peakC = vec2(1.0, -1.0 * 4.0);
    vec3 hitMin = min(mn4, e) * (vec3(1.0) / (4.0 * mx4));
    vec3 hitMax = (peakC.x - max(mx4, e)) * (vec3(1.0) / (4.0 * mn4 + peakC.y));
    vec3 lobeRGB = max(-hitMin, hitMax);
    float lobe = max(-kLimit, min(max(max(lobeRGB.r, lobeRGB.g), lobeRGB.b), 0.0)) * sharpness;
    float rcpL = caneRcpMed(4.0 * lobe + 1.0);
    fragColor = vec4((lobe * b + lobe * d + lobe * h + lobe * f + e) * rcpL, ee.a);
}
#endif
