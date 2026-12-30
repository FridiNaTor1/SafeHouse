// Warm highlights, cool shadows. Try changing the radius or the tint.
vec3 sfShade(vec3 rgb, vec2 uv) {
    vec2 radius = pixel * 2.5;
    vec3 glow = vec3(0.0);
    for (int i = 0; i < 6; ++i) {
        float a = float(i) * 1.04719755;
        vec3 light = sfSample(uv + radius * vec2(cos(a), sin(a)));
        glow += max(light - vec3(0.62), vec3(0.0));
    }
    vec3 tint = mix(vec3(0.76, 0.93, 1.12), vec3(1.16, 1.02, 0.86),
                    smoothstep(0.14, 0.78, luminance(rgb)));
    return rgb * tint + glow * vec3(0.19, 0.15, 0.09);
}
