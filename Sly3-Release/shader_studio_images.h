#pragma once

// Two optional, data-only inputs to the v2 fragment stage. The authored code
// never sees a descriptor, file name, binding or writable attachment.
namespace slyforge::packs {
struct ImageFeatures {
    bool sky{}, water{};
    explicit ImageFeatures(const Sources& files, const Pipeline& pipeline) {
        if(files.pipeline.empty()) return;
        auto inspect=[&](std::string_view code) {
            sky |= code.find("sfSky")!=code.npos || code.find("sfHasSky")!=code.npos;
            water |= code.find("sfWater")!=code.npos || code.find("sfHasWater")!=code.npos;
        };
        inspect(files.fragment);
        inspect(files.common);
        if(pipeline.libraries) for(const auto& [name,code]:*pipeline.libraries) inspect(code);
    }
    bool any() const { return sky || water; }
};

// Same row order in .slyn, WASM and GLSL. One padded atlas avoids changing
// descriptor counts. Water tiles on both axes, the panorama only on X.
inline constexpr auto imageHelpers = R"GLSL(
float sfHasSky()   { return canePassData[102].x; }
float sfHasWater() { return canePassData[102].y; }
vec2 caneSurfacePair(vec2 p) {
    ivec2 size=textureSize(caneA,0);
    return texelFetch(caneA,clamp(ivec2(clamp(p,0.,1.)*vec2(size)),ivec2(0),size-1),0).rg;
}
float sfSkyMask(vec2 p) { return caneSurfacePair(p).r; }
float sfWaterMask(vec2 p) { return caneSurfacePair(p).g; }
vec2 sfSkyUV(vec2 p) {
    vec4 farPoint=clipToWorld*vec4(p*2.-1.,0.,1.);
    vec3 ray=farPoint.xyz-camera.xyz*farPoint.w;
    ray/=max(1e-8,length(ray));
    float lon=dot(ray.xy,ray.xy)>1e-12 ? atan(ray.y,ray.x) : 0.;
    return vec2(lon*.15915494309+.5,acos(clamp(ray.z,-1.,1.))*.31830988618);
}
vec2 sfWaterUV(vec2 p) {
    // The scene depth behind translucent water belongs to the canal floor.
    // Reconstruct from the actual level stored alongside the surface masks.
    ivec2 size=textureSize(caneA,0);
    vec4 mask=texelFetch(caneA,clamp(ivec2(clamp(p,0.,1.)*vec2(size)),ivec2(0),size-1),0);
    vec4 farPoint=clipToWorld*vec4(p*2.-1.,0.,1.);
    vec3 ray=farPoint.xyz-camera.xyz*farPoint.w;
    if(mask.g>0. && mask.b>.5) {
        vec3 point=camera.xyz+ray*(mask.a/max(length(ray),1e-8));
        // Retain the four-metre repeat and direction across curved jets.
        return vec2(dot(point.xy,vec2(.79,.613)),-point.z)*.0025;
    }
    if(mask.g>0. && abs(ray.z)>1e-8 && (mask.a-camera.z)*ray.z>0.)
        return (camera.xy+ray.xy*((mask.a-camera.z)/ray.z))*.0025;
    return sfWorld(p).xy*.0025;
}
vec3 sfSkyImage(vec2 p) {
    vec2 at=vec2(fract(p.x),clamp(p.y,0.,1.))*vec2(512.,256.)+vec2(1.);
    return textureLod(caneB,at/vec2(514.,516.),0.).rgb*sfHasSky();
}
vec3 sfWaterImage(vec2 p) {
    vec2 at=fract(p)*256.+vec2(1.,259.);
    return textureLod(caneB,at/vec2(514.,516.),0.).rgb*sfHasWater();
}
)GLSL";

struct ImagePixels {
    static constexpr int width=514, height=516;
    std::vector<uint8_t> rgba;
    bool sky{}, water{};
    void fill(const Sources& files) {
        sky=!files.skyRgb.empty();
        water=!files.waterRgb.empty();
        if(!sky && !water) return;
        rgba.assign(width*height*4,0);
        auto copy=[&](const std::vector<uint8_t>& rgb, int w, int first, bool wrap) {
            if(rgb.empty()) return;
            require(rgb.size()==size_t(w*256*3),"Invalid Shader Studio image length");
            for(int y=-1;y<=256;++y) {
                const int srcY=wrap? (y+256)%256 : std::clamp(y,0,255);
                for(int x=-1;x<=w;++x) {
                    const size_t src=3*(srcY*w+(x+w)%w);
                    const size_t dst=4*((first+y)*width+x+1);
                    for(unsigned c=0;c<3;c++) rgba[dst+c]=rgb[src+c];
                    rgba[dst+3]=255;
                }
            }
        };
        copy(files.skyRgb,512,1,false);
        copy(files.waterRgb,256,259,true);
    }
};
} // namespace slyforge::packs
