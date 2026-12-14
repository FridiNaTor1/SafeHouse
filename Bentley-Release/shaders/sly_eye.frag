#version 430 core
// SlyCharacterEye fragment program (SlyCharacterEye = SlyCharacterEye_Lit): the iris from an atlas (gfEyeParams.x
// frames, .y the frame: u clamped to the frame's strip), only in front of the projection (w > 0); the eyelid texture
// (unit 1) over it where the lid coordinates say the lid covers (upper v < 0.5, lower v >= 0.5); a specular
// highlight (unit 2, sphere-mapped by the reflection about the eyeball's normal from gLocalSpcEyeBone) x
// gfEyeParams.z where no lid covers; x the vertex colour. Registers: fc0 gLocalSpcEyeBone, fc1 gObjSpcEyePos,
// fc2 gfBlendAlpha, fc3 gfEyeParams.
#ifndef LIT
#define LIT 0
#endif
struct AglDraw { vec4 vc[48]; vec4 fc[8]; ivec4 info; };
layout(std430, binding = 0) readonly buffer AglDraws { AglDraw draws[]; };
uniform int uDraw;
vec4 FC(int i) { return draws[uDraw].fc[i]; }
uniform sampler2D uTex0;   // gDiffuseSampler: the iris atlas
uniform sampler2D uTex1;   // gEyelidSampler
uniform sampler2D uTex2;   // gSpecularSampler
layout(location = 0) in vec4 vColor;
layout(location = 1) in vec4 vUvProj;
layout(location = 2) in vec4 vUvUpper;
layout(location = 3) in vec4 vUvLower;
layout(location = 4) in vec3 vPos;
layout(location = 0) out vec4 fragColor;
void main()
{
    vec3 ball = normalize(vPos - FC(0).xyz);
    vec3 e = normalize(vPos - FC(1).xyz);
    vec3 r = e - ball * (2.0 * dot(ball, e));
    vec4 lid = vec4(0.0);
    bool upper = vUvUpper.y < 0.5;
    bool lower = !upper && vUvLower.y >= 0.5;
    if (upper) lid = texture(uTex1, vUvUpper.xy);
    if (lower) lid = texture(uTex1, vUvLower.xy);
    vec2 pr = vUvProj.xy / vUvProj.w;
    float lo = (FC(3).y - 1.0) / FC(3).x;
    float u = clamp(lo + pr.x / FC(3).x, lo, FC(3).y / FC(3).x);
    vec4 iris = vUvProj.w > 0.0 ? texture(uTex0, vec2(u, pr.y)) : vec4(0.0);
    iris.rgb = iris.rgb - lid.a * iris.rgb + lid.rgb * lid.a;
    vec4 c = iris;
    bool covered = any(notEqual(lid, vec4(0.0)));
    if (!covered)
    {
        vec2 suv = vec2(r.x / (r.z * 2.0 + 2.0) + 0.5, 0.5 - r.y / (r.z * 2.0 + 2.0));
        c.rgb += texture(uTex2, suv).rgb * FC(3).z;
    }
    c *= vColor;
    c.a = max(c.a, FC(2).x) * FC(2).y;
#ifndef NOKILL
    if (c.a <= FC(7).x) discard;
#endif
    fragColor = c;
}
