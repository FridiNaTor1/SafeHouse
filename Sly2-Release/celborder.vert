#version 430 core
#ifdef DEKO3D
// (the Switch: computed exactly as written, as glob.vert, so the borders' depth matches the surfaces they outline)
invariant gl_Position;
precise gl_Position;
#endif
// Cel borders (mesh type 1), adapted from Sly1-Release celborder.vert: per edge {E0, E1, OA, OB} the silhouette
// test of the VU1 program P_A (the two faces on either side of the edge face opposite ways on screen), drawn
// as a screen-space quad of the edge (P_A offsets along the edge's normal) instead of a GL line.

#ifdef CANE_VTXTEX
// (platform/render/gl_vertex_storage.h: a driver with too few vertex-stage storage blocks: the same words as RGBA32UI
// texture buffers on unit 16 + the binding)
layout(binding = 24) uniform highp usamplerBuffer caneEdges;
vec4 EDGE(int i) { return uintBitsToFloat(texelFetch(caneEdges, i)); }
#else
layout(std430, binding = 8) readonly buffer EDGEBUFFER { vec4 edges[]; };
vec4 EDGE(int i) { return edges[i]; }
#endif


uniform mat4 matWorldToClip;
uniform mat4 matModel;
uniform vec2 halfWidthNdc;   // half the border width in NDC units (x, y)
uniform int edgeBase;

// Skinned borders (animation code): per edge vertex its weights and the group's bone indices, the frame's bone
// matrices (P_A 60: the positions skinned with up to 4 bones).
struct EDGESKIN { vec4 w; uvec4 b; };
#ifdef CANE_VTXTEX
layout(binding = 25) uniform highp usamplerBuffer caneEdgeSkin;   // (2 texels an edge vertex)
layout(binding = 18) uniform highp usamplerBuffer caneBones;
EDGESKIN SKIN(int i) { return EDGESKIN(uintBitsToFloat(texelFetch(caneEdgeSkin, 2 * i)), texelFetch(caneEdgeSkin, 2 * i + 1)); }
vec4 CaneBoneCol(uint i) { return uintBitsToFloat(texelFetch(caneBones, int(i))); }
mat4 BONE(uint i) { return mat4(CaneBoneCol(4u * i), CaneBoneCol(4u * i + 1u), CaneBoneCol(4u * i + 2u), CaneBoneCol(4u * i + 3u)); }
#else
layout(std430, binding = 9) readonly buffer EDGESKINBUFFER { EDGESKIN askin[]; };
layout(std430, binding = 2) readonly buffer BONES { mat4 abone[]; };
EDGESKIN SKIN(int i) { return askin[i]; }
mat4 BONE(uint i) { return abone[i]; }
#endif
uniform int cbone;
uniform int iboneFirst;

vec4 PosWorld(int i)
{
    vec4 p = vec4(EDGE(i).xyz, 1.0);
    if (cbone <= 0) return matModel * p;
    EDGESKIN s = SKIN(i);
    uint c = uint(cbone) - 1u;
    uint f = uint(iboneFirst);
    vec4 q = s.w.x * (BONE(f + min(s.b.x, c)) * p) + s.w.y * (BONE(f + min(s.b.y, c)) * p)
           + s.w.z * (BONE(f + min(s.b.z, c)) * p) + s.w.w * (BONE(f + min(s.b.w, c)) * p);
    return vec4(q.xyz, 1.0);
}

float Cross2D(vec2 a, vec2 b) { return a.x * b.y - a.y * b.x; }

#ifdef CANE_GX2
// (straight-line code, one choice of position at the end: Cemu's Wii U shader recompiler failed on this program with its
// early returns and its integer division, and the borders were never drawn; the same result as the branches below)
void main()
{
    int q = int((float(gl_VertexID) + 0.5) * (1.0 / 6.0));   // (exact for any vertex count a draw has)
    int iedge = edgeBase + q;
    int icorner = gl_VertexID - q * 6;
    vec4 A = matWorldToClip * PosWorld(iedge * 4 + 0);
    vec4 B = matWorldToClip * PosWorld(iedge * 4 + 1);
    vec4 C = matWorldToClip * PosWorld(iedge * 4 + 2);
    vec4 D = matWorldToClip * PosWorld(iedge * 4 + 3);
    float wMin = min(min(A.w, B.w), min(C.w, D.w));
    vec4 w = max(vec4(A.w, B.w, C.w, D.w), vec4(1e-6));
    vec2 a = A.xy / w.x, b = B.xy / w.y, c = C.xy / w.z, d = D.xy / w.w;
    // P_A 160..: facing of the two faces beside the edge in projected space; a silhouette when they differ.
    vec2 d2 = b - a;
    float facingA = Cross2D(a - c, d2);
    float facingB = Cross2D(d - b, d2);
    // The line is pushed sideways, away from face A (side = sign of facing A), and extended at E1 along the
    // edge (P_A: +-0.00024 projected units); natively it is a quad one line wide on that side, in pixels.
    vec2 dirPx = d2 / halfWidthNdc;
    float len = length(dirPx);
    vec2 unit = dirPx / max(len, 1e-6);
    float side = facingA < 0.0 ? -1.0 : 1.0;
    vec2 perp = vec2(unit.y, -unit.x) * side;
    // corners: 0 a, 1 a+, 2 b+, 3 a, 4 b+, 5 b   (+ = one line width outward)
    float fB = (icorner == 2 || icorner == 4 || icorner == 5) ? 1.0 : 0.0;
    float fOut = (icorner == 1 || icorner == 2 || icorner == 4) ? 1.0 : 0.0;
    vec4 P = mix(A, B, fB);
    vec2 off = perp * (2.0 * fOut) + unit * ((2.0 * fB - 1.0) * 0.5);
    P.xy += off * halfWidthNdc * P.w;
    // At the edge's own depth, as the original (TEST 0x73001: ZTST GREATER, no offset): the quad lies outside the
    // silhouette, and any bias toward the camera lets edges hidden behind thin parts (fingers, lips) show through.
    // Culled: behind the camera, not a silhouette, or a degenerate edge.
    bool fKeep = wMin > 0.0 && facingA * facingB < 0.0 && len >= 1e-6;
    gl_Position = fKeep ? P : vec4(2.0, 2.0, 2.0, 1.0);
}
#else
void Cull() { gl_Position = vec4(2.0, 2.0, 2.0, 1.0); }
void main()
{
    int iedge = edgeBase + gl_VertexID / 6;
    int icorner = gl_VertexID % 6;
    vec4 A = matWorldToClip * PosWorld(iedge * 4 + 0);
    vec4 B = matWorldToClip * PosWorld(iedge * 4 + 1);
    vec4 C = matWorldToClip * PosWorld(iedge * 4 + 2);
    vec4 D = matWorldToClip * PosWorld(iedge * 4 + 3);
    if (A.w <= 0.0 || B.w <= 0.0 || C.w <= 0.0 || D.w <= 0.0) { Cull(); return; }
    vec2 a = A.xy / A.w, b = B.xy / B.w, c = C.xy / C.w, d = D.xy / D.w;
    // P_A 160..: facing of the two faces beside the edge in projected space; a silhouette when they differ.
    vec2 d2 = b - a;
    float facingA = Cross2D(a - c, d2);
    float facingB = Cross2D(d - b, d2);
    if (!(facingA * facingB < 0.0)) { Cull(); return; }
    // The line is pushed sideways, away from face A (side = sign of facing A), and extended at E1 along the
    // edge (P_A: +-0.00024 projected units); natively it is a quad one line wide on that side, in pixels.
    vec2 dirPx = d2 / halfWidthNdc;
    float len = length(dirPx);
    if (len < 1e-6) { Cull(); return; }
    vec2 unit = dirPx / len;
    float side = facingA < 0.0 ? -1.0 : 1.0;
    vec2 perp = vec2(unit.y, -unit.x) * side;
    // corners: 0 a, 1 a+, 2 b+, 3 a, 4 b+, 5 b   (+ = one line width outward)
    bool fB = icorner == 2 || icorner == 4 || icorner == 5;
    bool fOut = icorner == 1 || icorner == 2 || icorner == 4;
    vec4 P = fB ? B : A;
    vec2 off = (fOut ? perp * 2.0 : vec2(0.0)) + (fB ? unit : -unit) * 0.5;
    P.xy += off * halfWidthNdc * P.w;
    // At the edge's own depth, as the original (TEST 0x73001: ZTST GREATER, no offset): the quad lies outside the
    // silhouette, and any bias toward the camera lets edges hidden behind thin parts (fingers, lips) show through.
    gl_Position = P;
}
#endif
