#version 430 core
// Sly 2 glob program (type-0 meshes), adapted from Sly1-Release glob.vert: what the VU1 program P_G computes for
// a vertex (transform, the pass's vertex colour) done the GL way. Colours stay in GS units (0..255, 0x80 = 1.0).

#ifdef DEKO3D
// (the Switch: the position computed exactly as written, so celborder.vert's depth test (GEQUAL against this depth)
// sees the same bits: the compiler would otherwise fuse multiply-adds differently in the two programs)
invariant gl_Position;
precise gl_Position;
#endif

// (render.cpp FDrawStateOn: the Vulkan renderer's pulled programs with bindless handles take each pass draw's colour
// source, fog black and CANE_BLEND1 mode from its draw entry, the handle's third word; 0 there: the uniforms)
#if defined(CANE_BLEND1) && defined(BINDLESS)
#define CANE_DRAWSTATE 1
#endif

// (with glob.geom, the near-plane clip: the outputs go to it under these names, and it passes them on as v*)
#ifdef GEOM
#define vColor gsColor
#define vUv gsUv
#define vFog gsFog
#define vSpeech gsSpeech
#define vTexh gsTexh
#define vLayer gsLayer
#define vDrawState gsDrawState
#define vSfLayout gsSfLayout
#define vSfColor gsSfColor
#define vSfParams gsSfParams
#define vSfDistance gsSfDistance
#define vSfNormal gsSfNormal
#define vSfEye gsSfEye
#endif

#ifdef CANE_PULL
// (OpenGL ES without EXT_base_instance, gl.cpp g_fDrawUniform: render.cpp draws a run of sub-draws as one draw of a
// per-frame index list; each index holds the run's sub-draw (bits 22..31, from caneDrawBase) and the vertex (bits
// 0..21, from caneVertexBase), and the vertex is read here from the arena's buffers (render.cpp GPUVTX / GPUCOL))
#ifdef CANE_VTXTEX
// (platform/render/gl_vertex_storage.h: a driver with too few vertex-stage storage blocks: the same buffers' words as
// RGBA32UI texture buffers on unit 16 + the binding)
layout (binding = 22) uniform highp usamplerBuffer canePullV;     // binding 6: 3 texels a vertex
layout (binding = 23) uniform highp usamplerBuffer canePullC;     // binding 7: 2 vertices a texel
layout (binding = 26) uniform highp usamplerBuffer canePullMap;   // binding 10: 4 draw indices a texel
#else
layout (std430, binding = 6) readonly buffer PULLVTX { uint apullv[]; };   // GPUVTX: 12 words a vertex
layout (std430, binding = 7) readonly buffer PULLCOL { uint apullc[]; };   // GPUCOL: 2 words a vertex
layout (std430, binding = 10) readonly buffer PULLDRAWMAP { uint adrawmap[]; };   // the pass's segments' draw indices
#endif
uniform uint caneDrawBase;
uniform uint caneVertexBase;
vec3 aPos;
vec2 aUv;
vec4 aRgbaA;
vec4 aRgbaB;
vec3 aNormal;
uvec4 aBone;
uint aDraw;
vec4 aWeight;
uint caneVertexId;
uvec4 CaneBytes(uint w) { return uvec4(w & 255u, (w >> 8) & 255u, (w >> 16) & 255u, w >> 24); }
void CanePull()
{
    uint id = uint(gl_VertexID);
    caneVertexId = caneVertexBase + (id & 0x3FFFFFu);
#ifdef CANE_VTXTEX
    uint imap = caneDrawBase + (id >> 22);
    aDraw = (caneDrawBase & 0x80000000u) != 0u ? (caneDrawBase & 0x7FFFFFFFu) : texelFetch(canePullMap, int(imap >> 2))[imap & 3u];
    uvec4 w0 = texelFetch(canePullV, int(caneVertexId * 3u));
    uvec4 w1 = texelFetch(canePullV, int(caneVertexId * 3u + 1u));
    uvec4 w2 = texelFetch(canePullV, int(caneVertexId * 3u + 2u));
    aPos = uintBitsToFloat(w0.xyz);
    aUv = uintBitsToFloat(uvec2(w0.w, w1.x));
    aNormal = uintBitsToFloat(uvec3(w1.w, w2.x, w2.y));
    aBone = CaneBytes(w2.z);
    aWeight = unpackUnorm4x8(w2.w);
    uvec4 cc = texelFetch(canePullC, int(caneVertexId >> 1));
    uvec2 c2 = (caneVertexId & 1u) != 0u ? cc.zw : cc.xy;
    aRgbaA = vec4(CaneBytes(c2.x));
    aRgbaB = vec4(CaneBytes(c2.y));
#else
    aDraw = (caneDrawBase & 0x80000000u) != 0u ? (caneDrawBase & 0x7FFFFFFFu) : adrawmap[caneDrawBase + (id >> 22)];
    uint o = caneVertexId * 12u;
    aPos = vec3(uintBitsToFloat(apullv[o]), uintBitsToFloat(apullv[o + 1u]), uintBitsToFloat(apullv[o + 2u]));
    aUv = vec2(uintBitsToFloat(apullv[o + 3u]), uintBitsToFloat(apullv[o + 4u]));
    aNormal = vec3(uintBitsToFloat(apullv[o + 7u]), uintBitsToFloat(apullv[o + 8u]), uintBitsToFloat(apullv[o + 9u]));
    aBone = CaneBytes(apullv[o + 10u]);
    aWeight = unpackUnorm4x8(apullv[o + 11u]);
    uint c = caneVertexId * 2u;
    aRgbaA = vec4(CaneBytes(apullc[c]));
    aRgbaB = vec4(CaneBytes(apullc[c + 1u]));
#endif
}
#define CANE_VERTEX_ID caneVertexId
#else
layout (location = 0) in vec3 aPos;
layout (location = 1) in vec2 aUv;
layout (location = 2) in vec4 aRgbaA;   // unnormalized bytes
layout (location = 3) in vec4 aRgbaB;
layout (location = 4) in vec3 aNormal;
layout (location = 5) in uvec4 aBone;   // skinning: the group's bone indices
layout (location = 6) in uint aDraw;    // the draw index (instanced, from the command's baseInstance)
layout (location = 7) in vec4 aWeight;  // and their weights (raw / 255, P_G 726)
#define CANE_VERTEX_ID uint(gl_VertexID)
#endif

// Per-frame draw data (render.cpp RECGPU / DRAWGPU).
struct REC
{
    mat4 model;
    vec4 fog;       // CM_BuildFogRecip 0x14E270: near (cm+0x240), far/near, max fog (cm+0x248 x uFog), enabled
    uvec4 bone;     // skinned groups: the first bone matrix, their count (0: not skinned); z: the vertices' base
    vec4 spec0;     // P_G 638 view-angle alpha: g0, g1, g2 (x 1/127, 1/16129), kind (0 view direction, 1 from a point, 2 per vertex)
    vec4 spec1;     // its clamp lo, hi, on, lit (1: colour A's RGB, the normals' brightness; 0: the unlit alpha mode)
    vec4 specPos;   // kind 1's point (the group's space)
    uvec4 warp;     // space warps (wr.h): the state vectors' first + 1 (0: none), vertex count, first matrix, count | flags
};
#ifndef CANE_VTXTEX
layout (std430, binding = 0) readonly buffer RECS { REC arec[]; };
#endif
// The frame's bone matrices (animation code, bone.cpp: each bone's record world x its binding, 0x1684D0); a skinned
// vertex (in the group's owner space) is the weighted sum of its bones' transforms (P_G 726).
#ifndef CANE_VTXTEX
layout (std430, binding = 2) readonly buffer BONES { mat4 abone[]; };
#endif
// The space warps (WR, cid 0x73): per warped vertex and matrix a state vector; per WR four position and four
// coordinate matrices (glm columns = the original's rows). The VU program adds sum(matrix x state) to the vertex.
#ifdef CANE_VTXTEX
// (gl_vertex_storage.h: the same words as RGBA32UI texture buffers on unit 16 + the binding; a record is 10 texels, a
// matrix 4: the bits the storage blocks hold)
layout (binding = 16) uniform highp usamplerBuffer caneRecs;
layout (binding = 17) uniform highp usamplerBuffer caneDraws;
layout (binding = 18) uniform highp usamplerBuffer caneBones;
layout (binding = 19) uniform highp usamplerBuffer caneWarps;
layout (binding = 20) uniform highp usamplerBuffer caneWarpMats;
vec4 CaneVec4(highp usamplerBuffer t, uint i) { return uintBitsToFloat(texelFetch(t, int(i))); }
mat4 CaneMat4(highp usamplerBuffer t, uint i) { return mat4(CaneVec4(t, i), CaneVec4(t, i + 1u), CaneVec4(t, i + 2u), CaneVec4(t, i + 3u)); }
mat4 REC_MODEL(uint i) { return CaneMat4(caneRecs, i * 10u); }
vec4 REC_FOG(uint i) { return CaneVec4(caneRecs, i * 10u + 4u); }
uvec4 REC_BONE(uint i) { return texelFetch(caneRecs, int(i * 10u + 5u)); }
vec4 REC_SPEC0(uint i) { return CaneVec4(caneRecs, i * 10u + 6u); }
vec4 REC_SPEC1(uint i) { return CaneVec4(caneRecs, i * 10u + 7u); }
vec4 REC_SPECPOS(uint i) { return CaneVec4(caneRecs, i * 10u + 8u); }
uvec4 REC_WARP(uint i) { return texelFetch(caneRecs, int(i * 10u + 9u)); }
vec4 DRAW(uint i) { return CaneVec4(caneDraws, i); }
mat4 BONE(uint i) { return CaneMat4(caneBones, i * 4u); }
vec4 WARP(uint i) { return CaneVec4(caneWarps, i); }
mat4 WARPMAT(uint i) { return CaneMat4(caneWarpMats, i * 4u); }
#else
layout (std430, binding = 3) readonly buffer WARPS { vec4 awarp[]; };
layout (std430, binding = 4) readonly buffer WARPMATS { mat4 amatWarp[]; };
layout (std430, binding = 1) readonly buffer DRAWS { vec4 adraw[]; };   // SAA du, dv (P_G 421 adds it to every ST), object alpha (qw8.x), record
// (the record's fields read where they are used, as before: the accessors are the storage blocks' own reads)
mat4 REC_MODEL(uint i) { return arec[i].model; }
vec4 REC_FOG(uint i) { return arec[i].fog; }
uvec4 REC_BONE(uint i) { return arec[i].bone; }
vec4 REC_SPEC0(uint i) { return arec[i].spec0; }
vec4 REC_SPEC1(uint i) { return arec[i].spec1; }
vec4 REC_SPECPOS(uint i) { return arec[i].specPos; }
uvec4 REC_WARP(uint i) { return arec[i].warp; }
vec4 DRAW(uint i) { return adraw[i]; }
mat4 BONE(uint i) { return abone[i]; }
vec4 WARP(uint i) { return awarp[i]; }
mat4 WARPMAT(uint i) { return amatWarp[i]; }
#endif
#ifdef BINDLESS
// (perf-3, ARB_bindless_texture) each pass draw's texture + sampler handle (render.cpp: 0 = the bound tex)
#ifdef CANE_DRAWSTATE
layout (std430, binding = 5) readonly buffer TEXHANDLES { uvec4 atexh[]; };   // handle, state word (render.cpp DrawStateWord)
flat out uint vDrawState;
#elif defined(VULKAN) && defined(CANE_PULL)
// (the Vulkan pulled path's program without CANE_BLEND1, gl.cpp glGlobShaderVol: the handle buffer laid out as for
// the others there, render.cpp FDrawStateLayout)
layout (std430, binding = 5) readonly buffer TEXHANDLES { uvec4 atexh[]; };
#define CANE_TEXH4 1
#else
layout (std430, binding = 5) readonly buffer TEXHANDLES { uvec2 atexh[]; };
#endif
flat out uvec2 vTexh;
#endif
#ifdef TEXARRAY
// (perf-5, no bindless: render.cpp g_fGlobArrays) each pass draw's layer + 1 in the bound array texture (0: the bound tex)
#ifdef CANE_VTXTEX
layout (binding = 21) uniform highp usamplerBuffer caneLayers;   // (2 draws a texel)
uvec2 LAYER(uint i) { uvec4 t = texelFetch(caneLayers, int(i >> 1)); return (i & 1u) != 0u ? t.zw : t.xy; }
#else
layout (std430, binding = 5) readonly buffer TEXLAYERS { uvec2 alayer[]; };
uvec2 LAYER(uint i) { return alayer[i]; }
#endif
flat out uint vLayer;
#endif

uniform mat4 matWorldToClip;
uniform int  icolor;         // 0: colour A, 1: colour B, 2: rgbaConst, 3: rgbaConst x vertex alpha
uniform vec4 rgbaConst;      // GS units
uniform vec3 posCamera;
uniform vec3 dirCamera;     // the camera's view direction (VU const 6)

noperspective out vec4 vColor;   // (the GS interpolates RGBA and F affinely in screen space; only STQ is perspective)
out vec2 vUv;
noperspective out float vFog;
out vec4 vSpeech;
#ifdef SLY_MATERIAL
flat out vec4 vSfLayout;
flat out vec4 vSfColor;
flat out vec4 vSfParams;
flat out uint vSfDistance;
out vec3 vSfNormal;
out vec3 vSfEye;
#endif

void main()
{
#ifdef CANE_PULL
    CanePull();
#endif
    vec4 d = DRAW(aDraw);
#ifdef CANE_DRAWSTATE
    uvec4 texhds = atexh[aDraw];
    vTexh = texhds.xy;
    vDrawState = texhds.z;
    int icolorDraw = (texhds.z & 0x80000000u) != 0u ? int(texhds.z & 3u) : icolor;
#define icolor icolorDraw
#else
#ifdef CANE_TEXH4
    vTexh = atexh[aDraw].xy;
#elif defined(BINDLESS)
    vTexh = atexh[aDraw];
#endif
#endif
#ifdef TEXARRAY
    vLayer = LAYER(aDraw).x;
#endif
    // (the record's fields read where they are used, not the whole record per vertex: a skinned vertex never reads the
    // model matrix, and only the view-angle groups read the spec fields)
    uint irec = floatBitsToUint(d.w);   // (no const: GLSL ES wants constant initializers there)
    vec4 fogParams = REC_FOG(irec);
    uvec4 recBone = REC_BONE(irec);
    uvec4 recWarp = REC_WARP(irec);
    vSpeech = vec4(0.0);
    vec4 posWorld;
    if (recBone.y != 0u)
    {
        vec4 p = vec4(aPos, 1.0);
        if ((recBone.y==14u || recBone.y==30u) && recBone.w==0u) {
            vec4 rig = REC_SPECPOS(irec);
            // Only a matching mod supplies a facial control record. Evaluate the
            // expression before skinning to share the same seam on both palettes.
            if (rig.w == -2807.0 && p.x>13.0 && abs(p.y)<22.0 && p.z>69.8 && p.z<89.0) {
                uint joint = uint(REC_MODEL(irec)[0].x);
                float u = 387.22226+dot(p.xyz,vec3(-.79332,7.75163,-.23195));
                float v = 972.67705+dot(p.xyz,vec3(.42042,-.00247,-7.51521));
                float side = sign(u-338.0), r = abs(u-338.0);
                float e = (r-63.0)/(29.0+2.0*side);
                float b = v+.9*side+.22*(r-63.0);
                // The blue fringe joins the forehead. Ease out across its two
                // slopes and depth so shared vertices stay closed in both palettes.
                float gate = smoothstep(13.0,18.0,p.x)*smoothstep(69.8,73.5,p.z)*(1.0-smoothstep(85.0,89.0,p.z))
                           * smoothstep(19.0,50.0,r)*(1.0-smoothstep(71.0,95.0,r));
                float depth = 276.76-2.824*p.x-.501*p.y;
                gate *= side<0.0 ? smoothstep(346.0,375.0,v-.40*(u-280.0))*smoothstep(207.0,213.0,depth)
                                 : smoothstep(336.0,360.0,v+.74*(u-380.0))*smoothstep(198.0,204.0,depth);
                // Keep all three vertices beneath each painted pupil fixed.
                gate *= smoothstep(11.6,20.5,length(vec2(.71*(r-61.0),b-396.0)));
                float innerBrow = 1.0-smoothstep(-.87,.33,e);
                float brow = 1.0-smoothstep(4.0,28.0,abs(b-354.0));
                float lid = 1.0-smoothstep(6.0,24.0,abs(b-376.0));
                float cheek = smoothstep(395.0,415.0,b)*(1.0-smoothstep(422.0,446.0,b));
                // Hold the inner rake, then accent the exposed arch. Let the
                // cheek raise the lower lid while the centre of the iris stays put.
                float arch = smoothstep(-.85,.36,e)*(1.0-smoothstep(.25,1.65,e));
                if (gate>0.) {
                    uint bank = joint + (side>0. ? 1u : 0u);
                    float lowerLid = smoothstep(395.,409.,b)*(1.-smoothstep(410.,424.,b));
                    vec3 browMotion = innerBrow*BONE(bank+16u)[3].xyz
                                    + arch*BONE(bank+18u)[3].xyz;
                    p.xyz += gate*(brow*browMotion + lid*BONE(bank+12u)[3].xyz
                                + lowerLid*BONE(bank+14u)[3].xyz + cheek*BONE(bank+10u)[3].xyz);
                }
            }
            if (rig.w == -2807.0) {
                // Both palettes share this tilted, curved lip seam. Keep t/h
                // valid across the whole mesh, even outside the moving region.
                float t = (55.00491+dot(p.xyz,vec3(-1.36260,7.41438,-.09644)))/36.0;
                float h = 489.8108+dot(p.xyz,vec3(-.02320,-.00036,-7.57281))+5.8*t*t+1.62*t;
                float a = abs(t);
                float gate = smoothstep(15.,21.,p.x)*smoothstep(59.,62.,p.z)
                           * (1.-smoothstep(67.,69.,p.z))*(1.-smoothstep(1.05,1.66,a));
                vec2 control = REC_SPEC1(irec).xy;
                // Interpolate only the affine part of h. The fragment adds the
                // quadratic back per pixel, even on the large chin triangles.
                vec4 side = REC_SPEC0(irec);
                float shape = min(1.,max(0.,side.z/.11)) - smoothstep(.06,.18,side.w);
                vSpeech = vec4(t,h-5.8*t*t,(.125*smoothstep(0.,.50,gate)+gate*max(0.,rig.y))*control.y,shape);
                // Broaden the resting seam and its opening together. Evaluate the
                // falloff in bind space so closures and jaw motion cannot pump
                // the width. Let the cheeks take up the displacement gradually.
                float pad = smoothstep(15.,21.,p.x)*smoothstep(58.,62.,p.z)
                          * (1.-smoothstep(65.5,67.97,p.z));
                float widen = 1.38*t*(1.-smoothstep(.62,2.50,a))*pad;
                // Recess the upper rim and its supporting pad in bind space.
                // Keep the original mouth coordinates for jaw weights and makeup.
                vec2 forward = vec2(.98353,.18076);
                vec2 across = vec2(-.18076,.98353);
                float setback = 0.;
                if (p.z > 61.70 && p.z < 67.27 && a < 1.64) {
                    float depth = dot(p.xyz,vec3(forward,0.));
                    float surface = smoothstep(20.88,23.28,depth)*(1.-smoothstep(1.04,1.64,a));
                    float band = smoothstep(61.70,62.44,p.z)*(1.-smoothstep(65.98,67.27,p.z));
                    if (surface > 0.) {
                        // Fitted on the animated Khaki lip patch with constraints
                        // on signed triangle area. Z, U, F are height, span^2 and reach.
                        // A/B blend into the muzzle, D/S isolate the rim and corners.
                        float Z = (p.z-64.6)*.5;
                        float U = t*t;
                        float F = (depth-24.)/3.;
                        float A = smoothstep(62.98,64.9,p.z);
                        float B = smoothstep(64.85,66.1,p.z);
                        float D = smoothstep(23.1,26.,depth);
                        float S = smoothstep(.62,1.05,a);
                        // Ease into the lower corner instead of squaring off the far rim.
                        float peak = smoothstep(.41,.78,a)*(1.-smoothstep(1.,1.4,a));
                        float chinW = smoothstep(1.,4.6,h);
                        float rimW = smoothstep(-9.,-1.,h)*(1.-chinW);
                        float blendW = chinW*(1.-smoothstep(4.6,14.,h));
                        float fit = 0.134790 -0.209104*Z +2.942028*U +1.521761*F
                                  + Z*(-0.731818*Z -0.147156*U +0.429934*F -0.877797*Z*Z)
                                  + U*(-2.776601*U -0.577202*F +1.088311*U*U) +0.207438*F*F
                                  + A*(1.160871 -0.609496*F -2.627578*U)
                                  + B*(-0.180728 +1.632021*U +0.348915*F)
                                  + D*(0.911909 -0.746328*B +0.339934*U)
                                  + S*(1.722348 -0.893047*B)
                                  + peak*(rimW*0.395703 -0.499523*blendW +0.004506*D) +0.594981*(1.-S)*D*B;
                        setback = clamp(surface*band*fit,-.09,3.40);
                    }
                }
                if (gate > 0.) {
                    uint joint = uint(REC_MODEL(irec)[0].x);
                    vec4 neutral = p;
                    // The roll between the two rims narrows at the commissures.
                    // Carry the lower rim down as a unit before blending into
                    // the animated jaw, including the sparse chin triangles.
                    float y = h+.78*smoothstep(.68,1.05,t)+.17*smoothstep(.77,1.04,-t);
                    float rim = 1.-smoothstep(.26,1.08,a);
                    float lower = smoothstep(-1.9,4.5,y);
                    float jaw = smoothstep(6.5,23.,y);
                    float lip = smoothstep(-16.,-5.,y)*(1.-jaw);
                    float hinge = mix(-rig.y*rim,-rig.z*(.50+.50*rim),jaw);
                    float dz = mix(rig.x*rim*lip,hinge,lower);

                    // Move the cheek as one broad pad. The painted seam curls
                    // up at the tips. Turn it down through the upper rim while
                    // letting the skin under the corner stay with the jaw.
                    float cheek = smoothstep(.12,.98,a)*(1.-smoothstep(3.,21.,abs(y)));
                    float arc = smoothstep(.08,1.32,a)+.40*smoothstep(.68,1.26,a);
                    float support = smoothstep(-10.,-3.,y)*(1.-smoothstep(1.,4.,y));
                    float drive = smoothstep(0.,.18,abs(rig.y)+1.90*side.w);
                    float anchor = mix(cheek,arc,.60*drive*support);
                    float bank = smoothstep(-.52,.52,t);
                    vec3 corner = mix(BONE(joint+8u)[3].xyz,BONE(joint+9u)[3].xyz,bank);
                    float lift = corner.z;
                    float roundness = max(0.,-side.z);
                    float openJaw = smoothstep(.05,.46,rig.y);
                    float tension = mix(.24,.33,drive);
                    dz += anchor*(lift-tension*control.x-.22*roundness
                                  -.28*drive-.15*openJaw-.060*t*drive);

                    // Round vowels by drawing the corners inward. Keep a little
                    // curl on the upper lip and let the jaw open down and back.
                    float spread = side.z-max(0.,side.z)*(.33+.67*openJaw);
                    float gather = openJaw*(.27-.95*roundness);
                    float width = t*(spread*(1.46*lip+.28*cheek)-gather*(.70*lip+.30*cheek));
                    width -= cheek*smoothstep(0.,.85,a)*sign(t)*(.065*drive+.37*roundness);
                    float roll = side.w*lip*(.035+.13*rim)-cheek*.045*openJaw;
                    float retract = rig.z*lower*(.49+.18*jaw)*(.55+.45*rim);
                    // Evaluate the lip arcs relative to the hinge. Inner and
                    // outer controls meet with zero slope at the centre.
                    float split = smoothstep(.02,.72,a);
                    vec3 top = mix(BONE(joint+2u)[3].xyz,
                                   mix(BONE(joint+3u)[3].xyz,BONE(joint+4u)[3].xyz,bank),split);
                    vec3 bottom = mix((BONE(joint+5u)*neutral).xyz,
                                      mix((BONE(joint+6u)*neutral).xyz,(BONE(joint+7u)*neutral).xyz,bank),split)-neutral.xyz;
                    vec3 hingeMotion = mix((BONE(joint)*neutral).xyz,
                                           (BONE(joint+1u)*neutral).xyz,smoothstep(10.,19.,y))-neutral.xyz;
                    vec3 detail = mix(top,bottom,lower)*lip*rim + hingeMotion*jaw*(.55+.45*rim);
                    detail.xy += anchor*corner.xy;
                    p.xyz += gate*(vec3(forward*(roll-retract)+across*width,dz)+detail);
                }
                p.xy += across*widen-forward*setback;
                // Shape the whole lower face *after* the lip actuator. Use the same
                // continuous field for both palettes so the seam stays attached.
                if (p.z > 55.8 && p.z < 76.45 && p.x > 8.) {
                    float reach = dot(p.xyz,vec3(forward,0.));
                    float lateral = dot(p.xyz,vec3(across,0.))+6.47186-.01279*(p.z-64.6);
                    float cheekW = 1.-smoothstep(5.88,15.8,abs(lateral));
                    float bridgeW = 1.-smoothstep(68.85,76.45,p.z);
                    float faceW = cheekW*bridgeW*smoothstep(55.8,58.4,p.z)*smoothstep(13.5,19.65,reach);
                    float pointW = smoothstep(24.,27.5,reach);
                    float jawW = 1.-smoothstep(59.3,64.5,p.z);
                    float shorten = 3.21-0.19*jawW+0.25*max(0.,reach-24.);
                    float lineW = 1.-smoothstep(5.5,9.5,abs(lateral));
                    float roundW = smoothstep(59.,62.,p.z)*(1.-smoothstep(66.5,71.5,p.z));
                    float plane = 23.12+.18*(p.z-63.)-.024*lateral*lateral;
                    shorten += lineW*roundW*.34*clamp(reach-plane,0.,.98);
                    // Restore volume at the nose tip only. Fade to zero before
                    // the philtrum so the moving upper lip keeps its profile.
                    float dome = smoothstep(25.65,28.75,reach)*smoothstep(66.55,68.55,p.z)
                               * (1.-smoothstep(69.7,71.8,p.z));
                    shorten -= 0.79*dome;
                    p.xy += faceW*(-forward*shorten-across*(0.14*lateral*pointW));
                    p.z += faceW*(1.05-.265*(p.z-67.8)*pointW);
                }
            }
        }
        posWorld = aWeight.x * (BONE(recBone.x + min(aBone.x, recBone.y - 1u)) * p)
                 + aWeight.y * (BONE(recBone.x + min(aBone.y, recBone.y - 1u)) * p)
                 + aWeight.z * (BONE(recBone.x + min(aBone.z, recBone.y - 1u)) * p)
                 + aWeight.w * (BONE(recBone.x + min(aBone.w, recBone.y - 1u)) * p);
        posWorld.w = 1.0;
        // Expression pass on the moving, skinned head. Shared between both
        // Khaki palettes, including the lip seam. A change of emotion must
        // carry a closed mouth as a unit and leave the nose profile alone.
        if ((recBone.y==14u || recBone.y==30u) && recBone.w==0u &&
            REC_SPECPOS(irec).w == -2807.0 && REC_MODEL(irec)[0].y>0.0 &&
            aPos.x>5.0 && abs(aPos.y)<28.0 && aPos.z>51.0 && aPos.z<95.0) {
            mat4 head = BONE(recBone.x + (recBone.y==14u ? 0u : 10u));
            mat3 basis = mat3(head);
            if (abs(determinant(basis))>1.e-7) {
                vec3 h = inverse(basis)*(posWorld.xyz-head[3].xyz);
                const vec2 f = vec2(.98353,.18076);
                const vec2 l = vec2(-.18076,.98353);
                vec4 q = vec4(dot(h.xy,f),dot(h.xy,l)+6.47186,h.z,1.);
                float r=abs(q.y), z=q.z;
                float front=smoothstep(10.,17.,q.x);
                float flank=smoothstep(0.,6.5,r)*(1.-smoothstep(10.0,15.8,r));
                // Two overlapping segments per brow. Let the brow rotate
                // without pulling the foreground fringe down over the eye.
                float temple=front*flank*(1.-smoothstep(83.,92.,z))*(1.-smoothstep(18.,33.,q.x));
                float brow=temple*smoothstep(74.,85.,z);
                float arch=smoothstep(4.,12.,r);
                float orbit=temple*smoothstep(72.,76.,z)*(1.-smoothstep(75.,81.,z));
                float cheek=front*smoothstep(2.,6.5,r)*(1.-smoothstep(10.,15.8,r))
                           *smoothstep(63.,73.,z)*(1.-smoothstep(73.,80.,z));
                float mouth=front*smoothstep(55.,62.,z)*(1.-smoothstep(66.3,72.0,z))
                           *(1.-smoothstep(6.2,12.8,r));
                uint bank=uint(REC_MODEL(irec)[0].x)+20u+(q.y>0. ? 1u:0u);
                vec3 d=vec3(0.);
                if (brow>0.) {
                    vec3 a=(BONE(bank)*q).xyz;
                    vec3 b=(BONE(bank+2u)*q).xyz;
                    d+=brow*(mix(a,b,arch)-q.xyz);
                }
                if (orbit>0.) d+=orbit*((BONE(bank+4u)*q).xyz-q.xyz);
                if (cheek>0.) d+=cheek*((BONE(bank+6u)*q).xyz-q.xyz);
                if (mouth>0.) {
                    // Ease a smile in farther out to keep the large centre lip
                    // triangles smooth. Both rims share the curve during closure.
                    mat4 pull=BONE(bank+8u);
                    float curve=smoothstep(.2,6.9,r);
                    if (pull[1].z*sign(q.y)>0.) {
                        float cusp=smoothstep(4.6,6.,r)*(1.-smoothstep(6.,8.55,r));
                        curve=smoothstep(3.65,8.55,r)+.30*cusp;
                    }
                    vec3 corner=(pull*q).xyz;
                    vec3 centre=(BONE(bank+10u)*q).xyz;
                    d+=mouth*(mix(centre,corner,curve)-q.xyz);
                }
                posWorld.xyz+=basis*vec3((f*d.x+l*d.y)/dot(f,f),d.z);
            }
        }
    }
    else
        posWorld = REC_MODEL(irec) * vec4(aPos, 1.0);
    vec2 duv = vec2(0.0);
    if (recWarp.x != 0u)
    {
        uint ivtx = CANE_VERTEX_ID - recBone.z;
        uint cmat = recWarp.w & 0xFFu;
        vec3 dpos = vec3(0.0);
        for (uint imat = 0u; imat < cmat; ++imat)
        {
            vec4 st = WARP(recWarp.x - 1u + imat * recWarp.y + ivtx);
            dpos += (WARPMAT(recWarp.z + imat) * st).xyz;
            duv += (WARPMAT(recWarp.z + 4u + imat) * st).xy;
        }
        if ((recWarp.w & 0x100u) != 0u) posWorld.xyz += dpos;
        if ((recWarp.w & 0x200u) == 0u) duv = vec2(0.0);
    }
    gl_Position = matWorldToClip * posWorld;
#ifdef SLY_MATERIAL
    // Rigid guest parts and opt-in resource materials. High bits store
    // height in repeat units. Legacy materials keep their native layout.
    vSfLayout = vec4(0.0);
    vSfDistance = recBone.w >> 17u;
    if ((recBone.w & 1u) != 0u)
    {
        vSfLayout = REC_SPECPOS(irec);
        vSfColor = REC_SPEC0(irec);
        vSfParams = REC_SPEC1(irec);
        vSfParams.z = float(icolor) + float((recBone.w >> 1u) & 65535u) / 65536.0;
        vSfNormal = mat3(REC_MODEL(irec)) * aNormal;
        vSfEye = posCamera - posWorld.xyz;
    }
#endif
    vec4 c = icolor == 0 ? aRgbaA : (icolor == 1 ? aRgbaB : rgbaConst);
    float aA = aRgbaA.a;
    if ((icolor == 0 || icolor == 1 || icolor == 3) && REC_SPEC1(irec).z != 0.0)
    {
        // P_G 638: the direction to the camera in the group's space (1909's matrix; 0: -view direction, 1: from the
        // point, 2: from the vertex), . the S8 normal (n x 127, truncated as 0x16A000 packs it), a quadratic gain
        // clamped, colour A's alpha x gain rounded (FTOI0 of a x g + 0.5)
        mat4 model = REC_MODEL(irec);
        vec4 spec0 = REC_SPEC0(irec), spec1 = REC_SPEC1(irec);
        mat3 mInv = inverse(mat3(model));
        vec3 v;
        if (spec0.w == 0.0) v = mInv * -dirCamera;
        else
        {
            vec3 cam = mInv * (posCamera - model[3].xyz);
            v = spec0.w == 1.0 ? cam - REC_SPECPOS(irec).xyz : cam - aPos;
        }
        v = normalize(v);
        float x = dot(v, trunc(aNormal * 127.0));
        float g = clamp(spec0.x + spec0.y * x + spec0.z * x * x, spec1.x, spec1.y);
        if (spec1.w != 0.0)
        {
            // (orig3 mesh_modulate_material, lit (flag set): the normal stream's w (the vertex's brightness, Decompose's
            // baseIntensity) times the gain, half-unit rounded, before mesh_shade_cubic multiplies colour A's RGB by
            // it: the baked colour A's RGB times the gain; alpha and colour B unchanged)
            if (icolor == 0) c.rgb = floor(c.rgb * g + 0.5);
        }
        else
        {
            aA = floor(aA * g + 0.5);
            if (icolor == 0) c.a = aA;
            // (orig3 mesh_modulate_material, unlit: the vertex record's colour A alpha (qword 1 w) and colour B's RGB
            // (qword 2 xyz) both times the gain, half-unit rounded: the second pass's colour dims with the view angle too)
            if (icolor == 1) c.rgb = floor(c.rgb * g + 0.5);
        }
    }
    if (icolor == 3) c.a *= aA / 128.0;   // a constant colour faded by the vertex alpha
    c.a *= d.z;
    vColor = c;
    vUv = aUv + d.xy + duv;
    vFog = 0.0;
    if (fogParams.w != 0.0)
    {
        // The VU's fog: F = a + b / x with x = depth / near, fitted through (1, 4080) and (far / near,
        // (1 - max) * 4080); the GS mixes FOGCOL by 1 - F / 4080 (F clamped to 0..255 x 16).
        float x = max(gl_Position.w / fogParams.x, 1.0);
        float k = 1.0 - 1.0 / fogParams.y;
        vFog = k > 0.0 ? clamp(fogParams.z * (1.0 - 1.0 / x) / k, 0.0, 1.0) : 0.0;
    }
}
