#pragma once
#include "shader_compile.h"
#include "shader_canal.h"
#include "shader_water_mask.h"
#include "mod_shader_options.h"
#include "light.h"
#include <array>
#include <algorithm>
#include <cmath>
#include "shader_menu.h"
#include "runtime/library.h"
#include <chrono>
#include <optional>

namespace slyforge::packs {
struct RestoreState {
    GLint p{},vao{},active{},tex[3]{},sampler[3]{},read{},draw{},viewport[4]{},polygon[2]{};
    static constexpr GLenum caps[]={GL_DEPTH_TEST,GL_SCISSOR_TEST,GL_BLEND,GL_CULL_FACE,GL_STENCIL_TEST};
    GLboolean enabled[5]{},mask[4]{},depth{};
    RestoreState() {
        glGetIntegerv(GL_CURRENT_PROGRAM,&p);
        glGetIntegerv(GL_VERTEX_ARRAY_BINDING,&vao);
        glGetIntegerv(GL_ACTIVE_TEXTURE,&active);
        glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING,&read);
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&draw);
        glGetIntegerv(GL_VIEWPORT,viewport);
#ifndef __ANDROID__
        glGetIntegerv(GL_POLYGON_MODE,polygon);
#endif
        for(int i=0;i<3;++i){
            glActiveTexture(GL_TEXTURE0+i);
            glGetIntegerv(GL_TEXTURE_BINDING_2D,&tex[i]);
            glGetIntegerv(GL_SAMPLER_BINDING,&sampler[i]);
            glBindSampler(i,0);
        }
        for(unsigned i=0;i<std::size(caps);++i){
            enabled[i]=glIsEnabled(caps[i]);
            if(enabled[i]) glDisable(caps[i]);
        }
        glGetBooleanv(GL_COLOR_WRITEMASK,mask);
        glGetBooleanv(GL_DEPTH_WRITEMASK,&depth);
        glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
        glDepthMask(GL_FALSE);
#ifndef __ANDROID__
        glPolygonMode(GL_FRONT_AND_BACK,GL_FILL);
#endif
    }
    ~RestoreState(){
        glUseProgram(p);
        glBindVertexArray(vao);
        glBindFramebuffer(GL_READ_FRAMEBUFFER,read);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER,draw);
        glViewport(viewport[0],viewport[1],viewport[2],viewport[3]);
#ifndef __ANDROID__
        glPolygonMode(GL_FRONT_AND_BACK,polygon[0]);
#endif
        for(int i=0;i<3;++i){
            glActiveTexture(GL_TEXTURE0+i);
            glBindTexture(GL_TEXTURE_2D,tex[i]);
            glBindSampler(i,sampler[i]);
        }
        glActiveTexture(active);
        glColorMask(mask[0],mask[1],mask[2],mask[3]);
        glDepthMask(depth);
        for(unsigned i=0;i<std::size(caps);++i) if(enabled[i]) glEnable(caps[i]);
    }
};

// std140 vec4[17] in shader_compile.h. No per-frame allocations or GPU readback.
inline constexpr int maxPostLamps = 8;
using PostLamps = std::array<glm::vec4, 1 + 2*maxPostLamps>;
static_assert(sizeof(PostLamps) == 17 * 16);

inline PostLamps postLamps(const LIGHTSET& world, const glm::vec3& eye) {
    PostLamps data;
    data.fill(glm::vec4(0.f));
    std::array<float,maxPostLamps> scores{};
    int count = 0;
    float cutoff = 0.f;
    auto consider = [&](const LIGHTREC& lamp) {
        if(lamp.kind != 1 || !(lamp.distanceScale < 0.f && lamp.distanceOffset > 0.f)) return;
        const float radius = -lamp.distanceOffset / lamp.distanceScale;
        if(!std::isfinite(radius) || radius <= 0.f) return;
        // The native light stores a normalised colour. Reapply peak angular
        // response, leaving distance falloff to the post shader at its world point.
        const float peak = std::clamp(lamp.angularOffset + 2.f*std::abs(lamp.angularScale), 0.f, 1.f);
        const auto color = glm::max(glm::vec3(lamp.rgba), glm::vec3(0.f)) * peak;
        if(!std::isfinite(color.r) || !std::isfinite(color.g) || !std::isfinite(color.b)) return;
        const auto diff = lamp.dirOrPos - eye;
        const float range = std::min(radius, 4000.f);
        const float score = std::max({color.r, color.g, color.b}) / (1.f + glm::dot(diff,diff)/(range*range));
        if(!(score > cutoff) || !std::isfinite(score)) return;
        const glm::vec4 pos(lamp.dirOrPos, radius), rgb(color, 0.f);
        // A prefab may instantiate coincident copies of the same physical lamp.
        for(int i=0; i<count; ++i)
            if(data[1+2*i] == pos && data[2+2*i] == rgb) return;
        if(count == maxPostLamps) {
            // Reserve the first excluded score. Fade lights across the eight-light
            // budget rather than popping from full intensity to zero mid-step.
            cutoff = std::max(cutoff, std::min(score, scores.back()));
            if(score <= scores.back()) return;
        }
        int i = std::min(count, maxPostLamps-1);
        while(i > 0 && score > scores[i-1]) {
            scores[i] = scores[i-1];
            data[1+2*i] = data[1+2*(i-1)];
            data[2+2*i] = data[2+2*(i-1)];
            --i;
        }
        scores[i] = score;
        data[1+2*i] = pos;
        data[2+2*i] = rgb;
        count = std::min(count+1, maxPostLamps);
    };
    for(const auto& lamp : world.post) consider(lamp);
    if(cutoff > 0.f) {
        for(int i=0; i<count; ++i) {
            const float x = std::clamp((1.f - cutoff/scores[i])*8.f, 0.f, 1.f);
            data[2+2*i] *= x*x*(3.f-2.f*x);
        }
    }
    data[0].x = float(count);
    return data;
}

struct Effect {
    using Clock=std::chrono::steady_clock;
    Clock::time_point poll{};
    GLuint program{},vao{},resolve{},texture[2]{};
    GLint lampLocation = -1;
    bool readsLights = false;
    float mixStrength() const { return strength * (browser.applied.mix * .01f); }
    int width{},height{};
    int paths{};
    bool useCanal{};
    GLuint waterTexture{};
    int maskWidth{}, maskHeight{};
    float reflection{};
    void beginSurfaces(bool allowed) {
        const auto& opts=slyforge::shaderOptions;
        reflection=allowed && surfaceMapActive && program && mixStrength()>0 && opts.enabled && opts.water &&
                   !g_fMultiviewPass ? std::min(opts.reflections,sly3::quality::limits.reflections)*.01f : 0.f;
        water::frame.begin(reflection>0.f,g_gl.renderWidth,g_gl.renderHeight);
    }
    void bindSurfaces() {
        const auto& mask=water::frame;
        const bool present=mask.used && reflection>0.f;
        if(present) {
            glActiveTexture(GL_TEXTURE0+2);
            if(!waterTexture) glGenTextures(1,&waterTexture);
            glBindTexture(GL_TEXTURE_2D,waterTexture);
            if (waterTexture && (mask.width!=maskWidth || mask.height!=maskHeight)) {
                glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
                glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
                glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
                glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
                glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,mask.width,mask.height,0,GL_RGBA,GL_UNSIGNED_BYTE,mask.pixels.data());
                maskWidth=mask.width; maskHeight=mask.height;
            } else if (waterTexture) {
                glTexSubImage2D(GL_TEXTURE_2D,0,0,0,mask.width,mask.height,GL_RGBA,GL_UNSIGNED_BYTE,mask.pixels.data());
            }
        }
        const bool ready=present && waterTexture;
        glUniform1i(glGetUniformLocation(program,"caneWaterMap"), ready?2:0);
        glUniform4f(glGetUniformLocation(program,"caneWaterParams"),ready?reflection:0.f,
                    float(maskWidth),float(maskHeight),float(g_gl.msaa));
        static const bool trace=std::getenv("SLY3_WATER_TRACE")!=nullptr;
        if(trace) {
            static thread_local int previous=-1;
            if(previous!=mask.draws) {
                const auto n=ready ? std::count_if(mask.pixels.begin(),mask.pixels.end(),[](auto p){return p!=0;}) : 0;
                std::fprintf(stderr,"water: draws=%d mask=%dx%d covered=%zu intensity=%.2f\n",
                             mask.draws,mask.width,mask.height,size_t(n),double(ready?reflection:0.f));
                previous=mask.draws;
            }
        }
    }
    float strength=1,roughness=.4f,metallic=.1f,light=1.25f;
    std::optional<Sources> attempted, running;

    void start() {
        browser={};
        for(const auto& pkg:library::enabled) {
            if(pkg.id!=engine || pkg.kind!="hud" || !pkg.worldRead || pkg.content.empty()) continue;
            try {
                Library lib;
                lib.root=pkg.content.parent_path().parent_path().parent_path();
                lib.stock=embedded(pkg.module.data(),pkg.module.size());
                lib.scan();
                for(auto& [key,v]:pkg.settings){
                    if(!std::isfinite(v)) continue;
                    if(key=="sf_shader_strength") strength=std::clamp(float(v),0.f,1.f);
                    if(key=="sf_roughness") roughness=std::clamp(float(v),.05f,1.f);
                    if(key=="sf_metallic") metallic=std::clamp(float(v),0.f,1.f);
                    if(key=="sf_key_light") light=std::clamp(float(v),0.f,4.f);
                }
                browser.library=std::move(lib);
                std::printf("shader-engine: %zu packs, intensity %.2f roughness %.2f metallic %.2f light %.2f\n",
                            browser.library.ids.size(),strength,roughness,metallic,light);
            } catch(const std::exception& e){ std::fprintf(stderr,"shader-engine: %.256s\n",e.what()); }
        }
    }
    void release(){
        if(program) glDeleteProgram(program);
        if(resolve) glDeleteFramebuffers(1,&resolve);
        if(texture[0]) glDeleteTextures(2,texture);
        if(waterTexture) glDeleteTextures(1,&waterTexture);
        surfaceMapActive=false;
        water::frame={};
        if(vao) glDeleteVertexArrays(1,&vao);
        browser={};
        *this={};
    }
    bool allocate(int w,int h,bool vk) {
        if(width==w && height==h) return true;
        if(!vao) glGenVertexArrays(1,&vao);
        if(!resolve) glGenFramebuffers(1,&resolve);
        if(!texture[0]) glGenTextures(2,texture);
        if(!vao || !resolve || !texture[0] || !texture[1]) return false;
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER,resolve);
        for(int i=0;i<2;++i){
            glActiveTexture(GL_TEXTURE0+i);
            glBindTexture(GL_TEXTURE_2D,texture[i]);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,i?GL_NEAREST:GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,i?GL_NEAREST:GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
            // Vulkan emulates TexImage2D as an RGBA upload. Its typed depth
            // allocation goes through TexStorage2D, including MSAA resolves.
            if(vk) glTexStorage2D(GL_TEXTURE_2D,1,i?GL_DEPTH32F_STENCIL8:GL_RGBA8,w,h);
            else glTexImage2D(GL_TEXTURE_2D,0,i?GL_DEPTH32F_STENCIL8:GL_RGBA8,w,h,0,
                              i?GL_DEPTH_STENCIL:GL_RGBA,i?GL_FLOAT_32_UNSIGNED_INT_24_8_REV:GL_UNSIGNED_BYTE,nullptr);
            glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER,i?GL_DEPTH_STENCIL_ATTACHMENT:GL_COLOR_ATTACHMENT0,
                                   GL_TEXTURE_2D,texture[i],0);
        }
        if(glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE) return false;
        width=w;height=h;
        return true;
    }
    void update(bool vk) {
        auto now=Clock::now();
        if(!browser.refresh && now<poll) return;
        poll=now+std::chrono::milliseconds(600);
        bool manual=std::exchange(browser.refresh,false);
        bool persist=std::exchange(browser.persist,false);
        bool edited=false;
        try {
            if(!manual) {
                auto selected=browser.library.selection();
                if(selected!=browser.saved) {
                    browser.requested=browser.saved=selected;
                    manual=true;
                } else if(!browser.requested.watch || browser.requested.id.empty()
                          || browser.library.stock.count(browser.requested.id)) return;
            }
            const auto& id=browser.requested.id;
            Sources files;
            if(!id.empty()) files=browser.library.load(id);
            if(!manual && attempted && files==*attempted) return;
            edited=true;
            attempted=files;
            if(!running || files!=*running) {
                // Compile first. A failed edit leaves the previous program bound.
                GLuint next=id.empty()?0:compile(files,vk);
                if(program) glDeleteProgram(program);
                program=next;
                lampLocation=next ? glGetUniformLocation(next,"caneLampData[0]") : -1;
                // The engine itself uses the three spare components of the lamp header.
                // Keep the CPU light selection optional for profiles that only grade colour.
                const auto usesLights=[](const std::string& code) {
                    return code.find("sfLamp")!=std::string::npos || code.find("caneLampData")!=std::string::npos;
                };
                readsLights=usesLights(files.common) || usesLights(files.fragment);
                surfaceMapActive = next && requestsSurfaceMap(files);
                useCanal = next && !surfaceMapActive && requestsCanal(files);
                running=std::move(files);
            }
            browser.active=id;
            browser.applied=browser.requested;
            paths=browser.requested.paths;
            browser.message.clear();
            std::printf("shader-engine: applied %s (%s), screen-space bounces %d, parallax %d%%, PBR %d%%\n",
                        id.empty()?"off":id.c_str(),vk?"Vulkan":"OpenGL",paths,
                        browser.applied.parallax,browser.applied.pbr);
            if(persist) {
                browser.library.save(browser.requested);
                browser.saved=browser.requested;
            }
        } catch(const std::exception& e) {
            // An atomic file replacement may briefly leave no file. Retry
            // the next read even if the restored bytes match the last edit.
            if(!edited) attempted.reset();
            if(browser.message.empty() || manual || edited)
                std::fprintf(stderr,"shader-engine: rejected %.768s, active=%s\n",e.what(),browser.active.c_str());
            browser.message=uiText().error;
        }
    }
    // Surface overrides are consumed while RenderScene builds the draw records.
    // Resolve the selection before that, including for a one-frame capture.
    void prepare() {
        if(!browser.available() || g_fMultiviewPass) return;
        bool vk=false;
        if(cane::gl::ActiveBackend()){
#ifdef CANE_VULKAN
            vk=CaneVk::Initialized();
#endif
            if(!vk) return;
        }
        update(vk);
    }
    void draw(const CAMERA& cam,float t,const SCENE* canalScene=nullptr) {
        if(!browser.available() || g_fMultiviewPass || cam.sEyeShift3!=0.f || !g_gl.FboScene()) return;
        bool vk=false;
        if(cane::gl::ActiveBackend()){
#ifdef CANE_VULKAN
            vk=CaneVk::Initialized();
#endif
            if(!vk) return;
        }
        int w=g_gl.renderWidth,h=g_gl.renderHeight;
        if(!program || w<=0 || h<=0 || mixStrength()<=0 || !glBindSampler || !glBlitFramebuffer) return;
        const auto inv=glm::inverse(cam.MatWorldToClip(float(w)/h));
        RestoreState guard;
        if(!allocate(w,h,vk)) return;
        GLuint fbo=g_gl.FboScene();
        glBindFramebuffer(GL_READ_FRAMEBUFFER,fbo);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER,resolve);
        glBlitFramebuffer(0,0,w,h,0,0,w,h,GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT,GL_NEAREST);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER,fbo);
        glUseProgram(program);
        glBindVertexArray(vao);
        for(int i=0;i<2;++i){
            glActiveTexture(GL_TEXTURE0+i);
            glBindTexture(GL_TEXTURE_2D,texture[i]);
            glUniform1i(glGetUniformLocation(program,i?"depthTexture":"sceneTexture"),i);
        }
        glUniform4f(glGetUniformLocation(program,"frameData"),1.f/w,1.f/h,t,mixStrength());
        glUniformMatrix4fv(glGetUniformLocation(program,"clipToWorld"),1,GL_FALSE,&inv[0][0]);
        glUniform4f(glGetUniformLocation(program,"camera"),cam.pos.x,cam.pos.y,cam.pos.z,roughness);
        // Reuse the reserved lane. Retain the OpenGL and Vulkan uniform layouts.
        const float hCanal = useCanal && canalScene ? canalEyeHeight(*canalScene,cam.pos) : 0.f;
        glUniform4f(glGetUniformLocation(program,"surface"),metallic,light,float(paths),hCanal);
        if(surfaceMapActive) bindSurfaces();
        if(lampLocation >= 0) {
            const auto& tuning=browser.applied;
            auto lamps=readsLights ? postLamps(WorldLights(), cam.pos) : PostLamps{};
            if(!readsLights) lamps[0].x=0.f;
            lamps[0].y=(tuning.saturation-100)*.01f;
            lamps[0].z=tuning.sharpness*.01f;
            lamps[0].w=tuning.bloom*.01f;
            glUniform4fv(lampLocation, readsLights ? GLsizei(lamps.size()) : 1, &lamps[0].x);
        }
        glViewport(0,0,w,h);
        glDrawArrays(GL_TRIANGLES,0,3);
    }
};
}
