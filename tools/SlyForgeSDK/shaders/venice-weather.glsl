// Visible precipitation comes from the game's emitters. Set a response to
// zero to isolate a layer. No clock-based lightning or artificial screen rain.
const float cloudResponse = 0.84;
const float snowResponse = 0.77;
const float rainResponse = 0.85;
const float flashResponse = 0.63;

float weatherHash(vec2 p) {
    vec3 n = fract(vec3(p.x,p.y,p.x) * vec3(0.1031,0.1030,0.0973));
    n += dot(n, n.yzx + 33.33);
    return fract((n.x+n.y)*n.z);
}
float weatherNoise(vec2 p) {
    vec2 i = floor(p);
    vec2 w = fract(p);
    w = w*w*(3.0-2.0*w);
    float a = mix(weatherHash(i),weatherHash(i+vec2(1.0,0.0)),w.x);
    float b = mix(weatherHash(i+vec2(0.0,1.0)),weatherHash(i+vec2(1.0)),w.x);
    return mix(a,b,w.y);
}
vec3 sceneWeather(vec3 colour,vec2 uv,vec3 ray,float sky,float water) {
    vec2 eventData = sfSceneWeather();
    float rain = max(eventData.x,0.0)*rainResponse;
    float snow = max(-eventData.x,0.0)*snowResponse;
    float flash = eventData.y*flashResponse;
    if (rain+snow+flash<=0.0) { return colour; }
    float y = dot(colour,vec3(0.2126,0.7152,0.0722));
    vec3 c = colour;
    vec3 light = vec3(0.71,0.84,1.0);
    if (sky>0.0) {
        // The extra cloud banks move on a common plane above the player.
        // Leave the original horizon and the skyline at full resolution.
        vec2 plane = ray.xy/(max(0.0,ray.z)+0.23) + vec2(0.016,-0.009)*time;
        float field = weatherNoise(plane*1.9);
        float fine = weatherNoise(plane*4.9+field);
        float cover = smoothstep(0.18,0.79,0.68*field+0.32*fine);
        float altitude = smoothstep(-0.02,0.17,ray.z);
        vec3 cloud = mix(vec3(0.09,0.14,0.22),vec3(0.48,0.55,0.65),y);
        float amount = (0.25+cover*0.75)*cloudResponse*(rain+0.36*snow)*altitude;
        c = mix(c,cloud,sky*amount);
        c += flash*sky*light*(1.0-c)*(0.18+0.33*cover);
    }
    if (sky<1.0 && (sfDepth(uv)>0.000001 || water>0.0)) {
        vec3 pos = sfWorld(uv);
        vec3 n = sfNormalAt(uv,pos);
        float top = smoothstep(0.39,0.94,n.z);
        float facing = clamp(dot(n,-ray),0.0,1.0);
        float edge = (1.0-facing)*(1.0-facing);
        float face = (1.0-sky)*smoothstep(0.012,0.092,y);
        if (snow>0.0 && top>0.0) {
            // Patchy accumulation on upward-facing surfaces only.
            float drift = weatherNoise(pos.xy*0.009);
            float crust = smoothstep(0.29,0.67,drift+0.18*weatherNoise(pos.xy*0.08));
            float cap = face*(1.0-water)*top*snow*crust;
            vec3 frost = mix(vec3(0.20,0.30,0.45),vec3(0.88,0.92,1.0),smoothstep(0.07,0.89,y));
            c = mix(c,frost+0.22*(c-y),cap*0.61);
        }
        if (rain+flash>0.0) {
            float wet = mix(top,1.0,water);
            float breakup = weatherNoise(pos.xy*0.016);
            float sheen = edge*wet*(0.32+0.68*breakup);
            float gloss = mix(sheen,0.33+0.67*edge,water);
            c *= 1.0-0.13*rain*face*top*(1.0-water);
            c += light*face*rain*gloss*(0.08+0.13*y);
            // Secondary response follows the actual flash envelope. Preserve
            // the colour of the underlying material, even in specular peaks.
            float reflectance = 0.025+0.11*top+0.41*gloss+0.21*water;
            c += light*face*flash*reflectance*max(vec3(0.0),1.0-c);
        }
    }
    return clamp(c,0.0,1.0);
}
