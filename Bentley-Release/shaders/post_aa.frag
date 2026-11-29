#version 430 core
// Our own morphological anti-aliasing (the original runs Edge's SPU MLAA, which we do not ship; RENDER.md
// "Anti-aliasing"). One pass over the finished picture:
//  - an edge lies between two pixels whose luma differs by more than THRESHOLD;
//  - for the edges on this pixel's four sides, the edge's run is followed both ways (up to SEARCH pixels) to its ends;
//  - at each end the staircase steps to the far side (+1/2), the near side (-1/2) or stops (0): the line that
//    separates the two colours runs between those heights, so its height at this pixel (h) says how much of the pixel
//    the other colour covers (MLAA's L / Z / U shapes);
//  - the pixel is mixed with its neighbour across that edge by the covered area (max(-h, 0), at most 1/2).
#define THRESHOLD 0.06
#define SEARCH 16
uniform sampler2D uSource;
uniform vec4 uTexel;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragColor;

float L(ivec2 p)
{
    p = clamp(p, ivec2(0), textureSize(uSource, 0) - 1);
    return dot(texelFetch(uSource, p, 0).rgb, vec3(0.299, 0.587, 0.114));
}
bool E(ivec2 a, ivec2 b) { return abs(L(a) - L(b)) > THRESHOLD; }

// the area of pixel p that the colour across the edge (p, p + across) covers; along: the edge's direction
float coverage(ivec2 p, ivec2 across, ivec2 along)
{
    if (!E(p, p + across)) return 0.0;
    int dn = 0, dp = 0;
    for (int i = 1; i <= SEARCH; ++i)
    {
        if (!E(p - along * i, p - along * i + across)) break;
        dn = i;
    }
    for (int i = 1; i <= SEARCH; ++i)
    {
        if (!E(p + along * i, p + along * i + across)) break;
        dp = i;
    }
    // the ends: does the staircase continue one row further across (far side, +1/2) or one row back (near side, -1/2)?
    ivec2 en = p - along * (dn + 1), ep = p + along * (dp + 1);
    float hn = E(en + across, en + 2 * across) ? 0.5 : (E(en, en - across) ? -0.5 : 0.0);
    float hp = E(ep + across, ep + 2 * across) ? 0.5 : (E(ep, ep - across) ? -0.5 : 0.0);
    if (hn == 0.0 && hp == 0.0) return 0.0;   // a straight edge: nothing to smooth
    float t = (float(dn) + 0.5) / float(dn + dp + 1);
    float h = mix(hn, hp, t);
    // (a U shape, both ends on one side: the line bulges; only the end halves are covered)
    if (hn == hp) h = hn * (1.0 - 2.0 * min(t, 1.0 - t));
    return clamp(-h, 0.0, 0.5);
}

void main()
{
    ivec2 p = ivec2(gl_FragCoord.xy);
    vec4 c = texelFetch(uSource, p, 0);
    // (no edge on any of the four sides, most pixels: the picture as it is; the same result as the full test below,
    // with five reads instead of nine and none of the searches' set-up)
    float lc = L(p);
    if (abs(L(p + ivec2(-1, 0)) - lc) <= THRESHOLD && abs(L(p + ivec2(1, 0)) - lc) <= THRESHOLD && abs(L(p + ivec2(0, -1)) - lc) <= THRESHOLD &&
        abs(L(p + ivec2(0, 1)) - lc) <= THRESHOLD)
    {
        fragColor = c;
        return;
    }
    float wl = coverage(p, ivec2(-1, 0), ivec2(0, 1)), wr = coverage(p, ivec2(1, 0), ivec2(0, 1));
    float wd = coverage(p, ivec2(0, -1), ivec2(1, 0)), wu = coverage(p, ivec2(0, 1), ivec2(1, 0));
    vec3 o = c.rgb;
    o = mix(o, texelFetch(uSource, clamp(p + ivec2(-1, 0), ivec2(0), textureSize(uSource, 0) - 1), 0).rgb, wl);
    o = mix(o, texelFetch(uSource, clamp(p + ivec2(1, 0), ivec2(0), textureSize(uSource, 0) - 1), 0).rgb, wr);
    o = mix(o, texelFetch(uSource, clamp(p + ivec2(0, -1), ivec2(0), textureSize(uSource, 0) - 1), 0).rgb, wd);
    o = mix(o, texelFetch(uSource, clamp(p + ivec2(0, 1), ivec2(0), textureSize(uSource, 0) - 1), 0).rgb, wu);
    fragColor = vec4(o, c.a);
}
