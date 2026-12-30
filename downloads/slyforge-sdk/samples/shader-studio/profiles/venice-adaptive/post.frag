// SlyForge Look: Venice Adaptive
// SafeHouse: water-surfaces 1
// SafeHouse: sky-controls 1
// Sly 3, PAL + USA. The sky is sampled from this scene, not the PC clock.
// The native water pass only receives surfaces reported by the host.
const float sfBloom = 0.19; // @sf bloom
const float sfShadowTint = 0.32; // @sf shadowTint
const float sfHighlightWarmth = 0.31; // @sf highlightWarmth
const float sfSaturation = 1.09; // @sf saturation
const float sfContrast = 1.08; // @sf contrast
const float skyStrength = 0.88;
const float waterStrength = 0.79;
const float sunResponse = 1.0;
const float reflectionStrength = 0.88;

float vaY(vec3 c) { return dot(c, vec3(0.2126,0.7152,0.0722)); }

// Smooth confidence weights. Reject solid roofs and avoid treating the
// unlit background of an interior as a midnight sky.
vec4 vaProbe(vec2 at) {
    vec3 c = sfSample(at);
    float valid = (1.0 - smoothstep(0.000001,0.000015,sfDepth(at))) *
                  smoothstep(0.035,0.12,vaY(c));
    return vec4(c,1.0)*valid;
}
vec4 vaSky() {
    vec4 s = vaProbe(vec2(0.13,0.89)) + vaProbe(vec2(0.50,0.95)) + vaProbe(vec2(0.87,0.89));
    return vec4(s.rgb/max(s.a,0.001),smoothstep(0.12,2.0,s.a));
}
vec3 vaLamp(vec2 p) {
    vec3 c = sfSample(p);
    float warm = smoothstep(0.09,0.44,c.r-c.b) * smoothstep(0.40,0.78,c.g);
    return c*c*max(warm,smoothstep(0.79,1.0,vaY(c))*0.5);
}
vec3 vaGlow(vec2 uv) {
    vec2 d = pixel * clamp(0.0035/pixel.y,1.15,7.0);
    vec2 h = d*vec2(1.34,0.38);
    vec2 v = d*vec2(-0.38,1.34);
    vec3 core = vaLamp(uv+h)+vaLamp(uv-h)+vaLamp(uv+v)+vaLamp(uv-v);
    return 0.25*core;
}

// World-aligned cloud noise. Rotation of the camera leaves the sky fixed.
float vaSeed(vec2 p) {
    vec3 n=fract(vec3(p.xyx)*vec3(0.1031,0.1030,0.0973));
    n+=dot(n,n.yzx+31.71);
    return fract((n.x+n.y)*n.z);
}
float vaNoise(vec2 p) {
    vec2 a=floor(p),u=fract(p);
    u=u*u*(3.0-2.0*u);
    return mix(mix(vaSeed(a),vaSeed(a+vec2(1.0,0.0)),u.x),
               mix(vaSeed(a+vec2(0.0,1.0)),vaSeed(a+1.0),u.x),u.y);
}

vec3 sfShade(vec3 rgb, vec2 uv) {
    // Old hosts supply a non-negative sea height and lack separate controls.
    int switches = surface.w < -0.5 ? int(0.5-surface.w)-1 : 3;
    bool skyOn = (switches & 1)!=0;
    bool moonOn = (switches & 2)!=0;
    vec4 sky = vaSky();
    float day = smoothstep(0.22,0.66,vaY(sky.rgb));
    float warm = smoothstep(0.035,0.36,sky.r-sky.b);
    float dusk = warm * (1.0-0.64*day);
    // Keep enclosed scenes close to the level artist's palette.
    float confidence = sky.a * sunResponse;
    day = mix(0.38,day,confidence);
    dusk *= confidence;
    float night = (1.0-day)*(1.0-dusk);
    float water = sfCanalMask(uv);
    float farSky = 1.0-smoothstep(0.000001,0.000015,sfDepth(uv));
    float y = vaY(rgb);
    vec3 c = rgb;

    // Never paint a roof or a black clear buffer. The disc has a fixed
    // direction, so a player may have to turn to see it.
    if ((skyOn || moonOn) && farSky>0.0 && water<1.0 && y>0.035) {
        vec3 direction = normalize(sfWorld(uv)-camera.xyz);
        float horizon = 1.0-smoothstep(0.02,0.61,direction.z);
        float cover = farSky*smoothstep(-0.06,0.06,direction.z)*(1.0-water)*smoothstep(0.035,0.12,y);
        vec3 upper = mix(vec3(0.32,0.62,1.22),vec3(0.61,0.90,1.16),day);
        vec3 low = mix(vec3(0.56,0.96,1.14),vec3(1.18,1.04,0.85),day);
        upper = mix(upper,vec3(0.90,0.55,1.04),dusk);
        low = mix(low,vec3(1.52,0.78,0.43),dusk);
        vec3 haze = mix(upper,low,horizon);
        vec2 plane = 3.2*direction.xy/max(0.16,direction.z+0.16) + time*vec2(0.013,0.004);
        float cloud = smoothstep(0.41,0.81,0.66*vaNoise(plane)+0.34*vaNoise(2.31*plane+4.0));
        if (skyOn) {
            vec3 skyColour = c*mix(vec3(1.0),haze,0.67)+0.18*y*horizon*haze;
            vec3 rim = mix(vec3(0.17,0.27,0.42),vec3(0.96,0.97,1.0),day);
            rim = mix(rim,vec3(1.0,0.56,0.31),dusk);
            skyColour = mix(skyColour, rim + 0.15*(c-vec3(y)), 0.38*cloud);
            c = mix(c,skyColour,skyStrength*cover);
        }
        if (moonOn) {
            vec3 moon = normalize(vec3(0.26,-0.91,0.36));
            float arc = length(direction-moon);
            float aa = max(pixel.y*1.3,0.0007);
            float disk = 1.0-smoothstep(0.037-aa,0.037+aa,arc);
            float veil = (1.0-0.72*cloud)*(1.0-0.72*day);
            vec3 lunar = vec3(0.89,0.96,1.0);
            c += lunar*(0.15*exp(-arc*9.0)+0.16*exp(-arc*30.0))*cover*veil;
            c = mix(c,lunar*(0.94+0.06*vaNoise(direction.xy*290.0)),disk*cover*veil);
        }
    }

    // Deep blue at night, greener sunlit water, copper near a warm horizon.
    // No tint on surfaces that the level did not submit as water.
    if (water>0.0) {
        vec3 tint = mix(vec3(0.26,0.92,1.20), vec3(0.40,1.12,1.03),day);
        tint = mix(tint,vec3(0.63,1.08,1.07),dusk);
        float shine = smoothstep(0.47,0.95,y);
        vec3 body = mix(c,y*tint,0.61*waterStrength*(1.0-shine));
        // Preserve the level colour. Wind and shallow glints remain visible
        // even at zero screen-space reflection budget.
        vec3 ray = normalize(sfWorld(uv)-camera.xyz);
        vec2 wind = sfDepth(uv)>0.000001 ? sfWorld(uv).xy*0.0016 : ray.xy/max(abs(ray.z),0.16);
        float ripples = vaNoise(wind*vec2(10.0,29.0)+time*vec2(0.25,-0.59));
        float glints = smoothstep(0.61,0.99,ripples);
        vec3 light = mix(vec3(0.19,0.49,0.69),vec3(0.42,0.85,0.95),day);
        light = mix(light,vec3(1.0,0.60,0.29),dusk);
        body += (0.046+0.112*glints)*(1.0-shine)*light*waterStrength;
        body += 0.13*dusk*shine*vec3(1.0,0.53,0.20);
        c = mix(c,body,water);
        c = mix(c,sfCanalWater(c,uv),reflectionStrength);
    }

    float shade = (1.0-smoothstep(0.05,0.48,y))*smoothstep(0.01,0.11,y);
    float sun = smoothstep(0.25,0.82,y);
    c *= vec3(1.0) + sfShadowTint*shade*vec3(-0.24,0.07,0.31)*(0.55+night);
    c += sfHighlightWarmth*sun*vec3(0.105,0.036,-0.062)*(0.72+day+dusk);
    float l = vaY(c);
    c = mix(vec3(l),c,sfSaturation);
    c += (sfContrast-1.0)*(2.0*l-0.78)*c*(1.0-c);
    c += sfBloom*(0.62+night)*vaGlow(uv)*max(vec3(0.0),1.0-c);
    return clamp(c,0.0,1.0);
}
