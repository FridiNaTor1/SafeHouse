#version 430 core
// ShadowMap_Depth: depth only (the shadow map has no colour target; the RSX program writes a constant). The depth pass's
// polygon offset (factor 1, units 98.4: POLYGON_OFFSET_SCALE / BIAS in the RSX capture) written out here, as the shared
// layer has no depth bias: the depth's steepest slope over the pixel + 98.4 steps of 24 bits.
layout(location = 0) out vec4 fragColor;
void main()
{
    float z = gl_FragCoord.z;
    gl_FragDepth = clamp(z + max(abs(dFdx(z)), abs(dFdy(z))) + 98.4 / 16777216.0, 0.0, 1.0);
    fragColor = vec4(1.0);
}
