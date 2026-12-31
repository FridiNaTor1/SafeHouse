// SlyForge Look: {id}
// Colour only. Distances use source texels, not window pixels.
// Keep each @sf tag with its constant to edit it in the inspector.
{controls}

// Continuous signal around the threshold. Weight by luminance, keep hue.
vec3 sfLobe(vec3 c) {
    float y = luminance(c);
    float k = 0.095;
    float t = clamp(y - sfThreshold + k, 0.0, 2.0 * k);
    float energy = max(y - sfThreshold, t * t / (4.0 * k));
    return c * (energy / max(y, 0.0001));
}

vec3 sfShade(vec3 rgb, vec2 uv) {
    float y = luminance(rgb);
    vec3 glow = 2.0 * sfLobe(rgb);
    float norm = 2.0;
    float average = 0.0;
    float low = y;
    float high = y;
    // One bounded loop across common.glsl and post.frag.
    for (int i = 0; i < {count}; ++i) {
        float a = float(i) * {step};
        vec2 axis = vec2(cos(a), sin(a));
        float nearTap = {near};
        float w = 1.0 + 0.5 * nearTap;
        vec2 offset = axis * pixel * sfRadius * (1.0 - 0.45 * nearTap);
        glow += w * sfLobe(sfSample(uv + offset));
        norm += w;
        float p = luminance(sfSample(uv + axis * pixel));
        average += p;
        low = min(low, p);
        high = max(high, p);
    }
    glow /= norm;
    average /= {count}.0;

    // Limit local detail to the sampled range and protect ink silhouettes.
    float detail = clamp(y - average, low - y, high - y);
    float edge = 1.0 - smoothstep(0.10, 0.36, high - low);
    float ink = smoothstep(0.015, 0.145, y);
    vec3 c = rgb + vec3(detail * sfSharpen * edge * ink);
    float dark = 1.0 - smoothstep(0.06, 0.47, y);
    float bright = smoothstep(0.54, 0.94, y);
    c += dark * sfShadowTint * vec3(-0.020, 0.029, 0.085) * ink;
    c += bright * sfHighlightWarmth * vec3(0.096, 0.026, -0.084);
    float chroma = max(c.r, max(c.g, c.b)) - min(c.r, min(c.g, c.b));
    float vibrance = 1.0 + (sfSaturation - 1.0) * (1.0 - 0.56 * chroma);
    c = mix(vec3(luminance(c)), c, vibrance);
    c = (c - 0.36) * sfContrast + 0.36;
    vec3 warmth = vec3(1.0) + sfHighlightWarmth * vec3(0.31, 0.015, -0.28);
    c += glow * warmth * (sfBloom * mix(0.27, 1.0, ink));

    // Soft shoulder only above 0.84, RGB scaled together to retain hue.
    float peak = max(c.r, max(c.g, c.b));
    float excess = max(peak - 0.84, 0.0);
    float shoulder = 0.84 + excess / (1.0 + excess / 0.16);
    c *= min(1.0, shoulder / max(peak, 0.0001));
    return clamp(c, 0.0, 1.0);
}
