#pragma once
#include "shader_studio_graph.h"
#include "shader_studio_material.h"
#include "shader_studio_projection.h"
#include "shader_canal.h"
#include "light.h"
#include <array>
#include <algorithm>
#include <cmath>
#include "shader_menu.h"
#include "shader_live_session.h"
#include "runtime/library.h"
#include <chrono>
#include <optional>

namespace slyforge::packs {
struct RestoreState {
    GLint p{},vao{},active{},tex[4]{},sampler[4]{},read{},draw{},viewport[4]{},polygon[2]{};
    static constexpr GLenum caps[]={GL_DEPTH_TEST,GL_SCISSOR_TEST,GL_BLEND,GL_CULL_FACE,GL_STENCIL_TEST};
    GLboolean enabled[5]{},mask[4]{},depth{};
    int units;
    explicit RestoreState(int n=2) : units(n) {
        glGetIntegerv(GL_CURRENT_PROGRAM,&p);
        glGetIntegerv(GL_VERTEX_ARRAY_BINDING,&vao);
        glGetIntegerv(GL_ACTIVE_TEXTURE,&active);
        glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING,&read);
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&draw);
        glGetIntegerv(GL_VIEWPORT,viewport);
#ifndef __ANDROID__
        glGetIntegerv(GL_POLYGON_MODE,polygon);
#endif
        for(int i=0;i<units;++i){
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
        for(int i=0;i<units;++i){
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
    int width{},height{};
    int paths{};
    bool useCanal{};
    bool skyControls{};
    bool surfaceLightning{};
    StudioGraph::Target waterTexture;
    float strength=1,roughness=.4f,metallic=.1f,light=1.25f;
    std::optional<Sources> attempted, running;

    std::unique_ptr<StudioGraph> studio;
    bool warned{};
    bool captured{};
    void activate(const Sources& files, bool vk, bool enabled) {
        const bool v2=enabled && !files.pipeline.empty();
        if(v2 && studio && studio->vk==vk && running && running->fragment==files.fragment &&
                running->common==files.common && running->vertex==files.vertex &&
                running->skyRgb==files.skyRgb && running->waterRgb==files.waterRgb) {
            auto next=parsePipeline(files.pipeline);
            if(next.passes==studio->plan.passes && next.technique==studio->plan.technique &&
               next.libraries==studio->plan.libraries &&
               StudioGraph::Features(next).key==StudioGraph::Features(studio->plan).key) {
                // Parameter and debug-view edits reuse their programs and compatible pool.
                RestoreState guard(4);
                studio->updateParameters(std::move(next));
                warned=false;
                return;
            }
        }
        // Transaction boundary includes allocation and Vulkan pipeline creation.
        // On any failure the last complete pair of programs remains available.
        std::unique_ptr<StudioGraph> candidate;
        GLuint next=enabled?compile(files,vk):0;
        try {
            if(v2) {
                require(glBindSampler && glBlitFramebuffer,"Shader Studio needs framebuffer resolves");
                RestoreState guard(4);
                candidate=std::make_unique<StudioGraph>();
                candidate->init(files,vk,next,g_gl.renderWidth,g_gl.renderHeight,g_gl.FboScene());
            }
        } catch(...) {
            if(next) glDeleteProgram(next);
            throw;
        }
        if(program) glDeleteProgram(program);
        program=next;
        // The F5 run owns one capture request. A swap can replace the graph
        // and reset its frame counter, but it must not reuse the output path.
        if(studio && studio->measured) captured=true;
        if(candidate && captured) candidate->measured=true;
        studio=std::move(candidate);
        lampLocation=next ? glGetUniformLocation(next,"caneLampData[0]") : -1;
        const auto usesLights=[](const std::string& code) {
            return code.find("sfLamp")!=std::string::npos || code.find("caneLampData")!=std::string::npos;
        };
        readsLights=usesLights(files.common) || usesLights(files.fragment);
        surfaceMapActive=next && requestsSurfaceMap(files);
        surfaceLightning=surfaceMapActive &&
            files.fragment.find("// SafeHouse: surface-lightning 1")!=std::string::npos &&
            files.fragment.find("sfSceneWeather(")!=std::string::npos;
        skyControls=surfaceMapActive && files.fragment.find("// SafeHouse: sky-controls 1")!=std::string::npos;
        useCanal=next && !surfaceMapActive && (requestsCanal(files) || (studio && (studio->plan.has("water") || studio->waterModule)));
        warned=false;
    }

    void start() {
        captured=false;
        studioMaterial::clear();
        browser={};
        for(const auto& pkg:library::enabled) {
            if(pkg.id!=engine || pkg.kind!="hud" || !pkg.worldRead || pkg.content.empty()) continue;
            try {
                Library lib;
                lib.root=pkg.content.parent_path().parent_path().parent_path();
                lib.stock=embedded(pkg.module.data(),pkg.module.size());
                lib.manifestName=pkg.manifestName;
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
        live::start(strength,roughness,metallic,light);
    }
    // RenderScene closes capture before the post passes. begin() clears used on every frame.
    bool hasDrawnWater() const { return water::frame.used; }
    weather::Lens lens;
    void beginSurfaces(bool allowed,int record=-1,bool recon=false) {
        weather::frame={};
        if(allowed && program && strength>0 && !warned && !g_fMultiviewPass && running &&
           running->fragment.find("// SlyForge: scene-weather 1")!=std::string::npos) {
            weather::frame.record=record;
            weather::frame.recon=recon && studio && studio->plan.has("atmosphere") &&
                running->fragment.find("// SlyForge: lens-weather 0")==std::string::npos;
            weather::frame.strength=std::min(1.f,strength);
        }
        // draw() may return early when the pack is off or its strength is zero.
        if(!weather::frame.recon) lens={};
        const auto& opts=slyforge::shaderOptions;
        water::frame.begin(allowed && program && strength>0 && opts.enabled && opts.water &&
                           (surfaceMapActive || (studio && studio->waterEnabled())) && !g_fMultiviewPass,g_gl.renderWidth,g_gl.renderHeight);
    }
    void release(){
        lens={};
        waterTexture.destroy();
        surfaceMapActive=false;
        water::frame={};
        weather::frame={};
        studioMaterial::clear();
        projection::mainView={};
        if(program) glDeleteProgram(program);
        if(resolve) glDeleteFramebuffers(1,&resolve);
        if(texture[0]) glDeleteTextures(2,texture);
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
    void applyTuning(const live::Tuning& values) {
        const auto& base=live::session;
        auto get=[](int v,float initial) {return v<0?initial:float(v)/100.f;};
        // Scale the authored or live value once. Never modify the saved preset.
        strength=base.bypassed?0.f:get(values.intensity,base.strength)*(browser.applied.mix*.01f);
        roughness=get(values.roughness,base.roughness);
        metallic=get(values.metallic,base.metallic);
        light=get(values.keyLight,base.keyLight);
        paths=values.bounces<0?browser.applied.paths:values.bounces;
        if(values.parallax>=0) browser.applied.parallax=values.parallax;
        if(values.pbr>=0) browser.applied.pbr=values.pbr;
        studioMaterial::clear();
        if(studio && strength>0 && studio->plan.has("material")) {
            const auto& p=studio->plan;
            studioMaterial::set(strength,p.param("materialGGX"),p.param("materialOren"),
                p.param("materialRelief"),p.param("materialShadow"),p.param("materialSpecular"),
                p.param("materialScale"),p.param("materialWet"));
        }
    }

    // Consume a snapshot at a frame boundary. No partially compiled pass,
    // failed preference or inspector target can replace a working graph.
    void updateTuning(bool vk) {
        auto& menu=live::session;
        const bool resolves=g_gl.msaa<=1 && !g_gl.FUpscaleFrame();
        if(menu.resolves!=resolves && menu.v2 && (menu.next.inspection>=0 || menu.base.debug!="final")) menu.request();
        menu.resolves=resolves;
        if(!menu.pending) {menu.finishSave();return;}
        menu.pending=false;
        try {
            if(studio && running && menu.v2) {
                Pipeline p=menu.next.derive(menu.base,resolves);
                if(p!=studio->plan) {
                    const auto& previous=studio->plan;
                    RestoreState guard(4);
                    if(p.passes==previous.passes && p.technique==previous.technique &&
                       StudioGraph::Features(p).key==StudioGraph::Features(previous).key) {
                        studio->updateParameters(std::move(p));
                    } else {
                        // Only the host graph changes. Reuse the reviewed guest
                        // program, even for an effect with multiple source files.
                        auto candidate=std::make_unique<StudioGraph>();
                        candidate->init(*running,vk,program,g_gl.renderWidth,g_gl.renderHeight,
                                        g_gl.FboScene(),&p);
                        if(studio->measured) captured=true;
                        candidate->measured=captured;
                        studio=std::move(candidate);
                        useCanal=requestsCanal(*running) || studio->plan.has("water") || studio->waterModule;
                    }
                    warned=false;
                }
            }
            if(browser.active==browser.requested.id) browser.applied=browser.requested;
            const float previousStrength=strength;
            applyTuning(menu.next);
            if(studio && (previousStrength!=strength ||
                menu.accepted.pbr!=menu.next.pbr || menu.accepted.parallax!=menu.next.parallax))
                studio->lastTime=-1.f;
            menu.accepted=menu.next;
            if(menu.notice==live::Notice::Pending) menu.notice=live::Notice::Ready;
            if(menu.trace) std::printf("studio-menu: applied v%d mode=%s view=%s amount=%.3f pbr=%d pom=%d aa=%d resolved=%d\n",
                studio?2:1,studio?studio->plan.technique.c_str():"stock",studio?studio->plan.debug.c_str():"final",
                strength,browser.applied.pbr,browser.applied.parallax,studio?int(studio->plan.param("aaMode")):0,resolves);
        } catch(const std::exception& e) {
            menu.next=menu.accepted;
            menu.saveRequested=false;
            menu.notice=live::Notice::Rejected;
            std::fprintf(stderr,"studio-menu: keeping last graph (%.360s)\n",e.what());
        }
        menu.finishSave();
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
            if(!running || files!=*running || id!=browser.active) {
                activate(files,vk,!id.empty());
                running=std::move(files);
            }
            browser.active=id;
            browser.applied=browser.requested;
            live::session.selected(*running,id);
            applyTuning(live::session.accepted);
            browser.message.clear();
            std::printf("shader-engine: applied %s (%s), screen-space bounces %d, parallax %d%%, PBR %d%%\n",
                        id.empty()?"off":id.c_str(),vk?"Vulkan":"OpenGL",paths,
                        browser.applied.parallax,browser.applied.pbr);
            if(studio && running && !running->pipeline.empty()) {
                // Acknowledge the exact reviewed data for an isolated live edit.
                // Keep the GLSL, lamp coordinates and local paths out of logs.
                cane::Sha256 hash;
                hash.update(running->pipeline.data(),running->pipeline.size());
                std::printf("studio-v2: active id=%s pipelineSha256=%s\n",id.c_str(),hash.hex().c_str());
            }
            std::fflush(stdout); // Live Studio only acknowledges a completed pipeline swap.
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
        if(g_fMultiviewPass) return;
        if(!browser.available()) {
            live::session.pending=false;
            if(live::session.notice==live::Notice::Pending) live::session.notice=live::Notice::Ready;
            live::session.finishSave();
            return;
        }
        bool vk=false;
        if(cane::gl::ActiveBackend()){
#ifdef CANE_VULKAN
            vk=CaneVk::Initialized();
#endif
            if(!vk) return;
        }
        update(vk);
        updateTuning(vk);
        live::session.worldReady=studio && studio->sceneReady;
        live::session.hasAir=studio && studio->availableAir;
    }
    // Called immediately before the single gameplay camera's scene draw.
    void armView(const CAMERA& cam,bool allowed) {
        auto& view=projection::mainView;
        view={};
        studioMaterial::key={};
        if(!allowed || !studio || !program || warned || !(strength>0.f) || g_fMultiviewPass ||
           cam.sEyeShift3!=0.f || g_gl.renderWidth<1 || g_gl.renderHeight<1) {
            if(studio) studio->objectMotion.reset();
            return;
        }
        view.armed=true;
        const auto& p=studio->plan;
        // Never reference a previous size, backend or camera. A resize is
        // picked up by ensureTargets at the end of this frame.
        if(const auto& pool=studio->pool; pool && !studio->room &&
           pool->skyZ.width==g_gl.renderWidth && pool->skyZ.height==g_gl.renderHeight)
            view.sky.target=pool->skyZ.buffer;
        if(!p.has("resolve") || p.technique=="raster" || p.param("aaMode")!=3.f ||
           g_gl.msaa>1 || g_gl.FUpscaleFrame()) {
            studio->objectMotion.reset();
            return;
        }
        if(!studio->room) {
            studio->objectMotion.arm();
            view.objectMotion=&studio->objectMotion;
        } else studio->objectMotion.reset();
        if(!p.param("aaJitter") || p.debug!="final") return;
        // Eight centred Halton(2,3) samples. No jitter on the first frame.
        if(!studio->sequence || studio->lastTime<0.f) return;
        auto phase=[](unsigned n,unsigned base) {
            float value=0.f, weight=1.f;
            while(n) { weight/=float(base); value+=float(n%base)*weight; n/=base; }
            return value-.5f;
        };
        const auto index=1+(studio->sequence-1)%8u;
        view.shift={2.f*phase(index,2)/g_gl.renderWidth,2.f*phase(index,3)/g_gl.renderHeight};
    }
    void orientMaterials(bool freeAir) {
        // Identical to the screen pass ownership rules. No replay for
        // disabled skies, user air overrides, probes, insets or debug views.
        static const unsigned requestLayers=[] {
            // Use depth-tested sky replay for single samples and a real 4x
            // depth attachment. 1 restricts replay to single samples, 3 is
            // the four-sample visibility check without replay.
            const char* enable=std::getenv("SLYFORGE_SKY_LAYERS");
            if(!enable || !*enable) return 2u;
            if(enable[0]=='1' && !enable[1]) return 1u;
            if(enable[0]=='3' && !enable[1]) return 3u;
            return (enable[0]=='2' && !enable[1]) ? 2u : 0u;
        }();
        if(requestLayers && studio && studio->pool) {
            auto& sky=projection::mainView.sky;
            auto& pool=*studio->pool;
            // Numeric edits can reuse the program and target pool. Recheck
            // air ownership and strength for this view, including live edits.
            bool sampleTest=requestLayers>=2u && g_gl.msaa==4 &&
                g_gl.fboMsaa && g_gl.rboDepthMsaa && !g_gl.FNativeUi() && !g_gl.FUpscaleFrame();
#ifdef CANE_VULKAN
            if(sampleTest && studio->vk && CaneVk::RendersToSingleSampled()) sampleTest=false;
#endif
            const bool eligible=sky.target && sky.actors && !studio->room &&
                !g_fDrawUniform && !g_fBlend1 && ((g_gl.msaa<=1 && requestLayers!=3u) || sampleTest) &&
                studio->plan.debug=="final" && studio->plan.param("airSky")>0.f &&
                (freeAir || studio->plan.param("airLayer")>.5f);
            const GLuint depth=sampleTest?g_gl.rboDepthMsaa:0;
            if(pool.layersChecked && (!eligible || pool.layerDepth!=depth)) pool.releaseLayers();
            if(eligible && !pool.layersChecked) {
                RestoreState restore(1);
                pool.enableLayers(studio->vk,depth);
                pool.layerDepth=depth;
                pool.layersChecked=true;
            } else if(eligible && depth && pool.layers) {
                // A framebuffer rebuild may recycle the native depth name.
                GLint saved=0;
                glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&saved);
                glBindFramebuffer(GL_DRAW_FRAMEBUFFER,pool.layers);
                glFramebufferRenderbuffer(GL_DRAW_FRAMEBUFFER,GL_DEPTH_STENCIL_ATTACHMENT,GL_RENDERBUFFER,depth);
                if(glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE)
                    pool.releaseLayers();
                glBindFramebuffer(GL_DRAW_FRAMEBUFFER,GLuint(saved));
            }
            if(eligible && requestLayers!=3u) {
                sky.layers=pool.layers;
                if(!depth && g_gl.msaa<=1 && sky.layers) sky.stars=pool.stars;
            }
        }
        if(!studio || !studio->sceneReady || !projection::mainView.sky.actors) return;
        const auto& p=studio->plan;
        if(!p.has("world") || !p.has("atmosphere") || !p.has("material") ||
           (!freeAir && p.param("airLayer")<.5f) || p.param("airElevation")<=0.f) return;
        const bool moon=slyforge::shaderOptions.enabled && slyforge::shaderOptions.moon && p.param("airLight")==1.f && p.param("airSky")>0.f &&
            p.debug=="final" && !g_fDrawUniform && !g_fBlend1;
        studioMaterial::key={strength*p.param("airKey"),p.param("airAzimuth"),p.param("airElevation"),moon};
    }
    void draw(const CAMERA& cam,float t,const SCENE* canalScene=nullptr,uint32_t world=0,
              const lightgrid::Fixture* fixture=nullptr,unsigned cap=0,
              const SCENE* scene=nullptr,int record=-1,bool allowAir=true,bool levelWater=false) {
        if(!browser.available() || g_fMultiviewPass || cam.sEyeShift3!=0.f || !g_gl.FboScene()) return;
        bool vk=false;
        if(cane::gl::ActiveBackend()){
#ifdef CANE_VULKAN
            vk=CaneVk::Initialized();
#endif
            if(!vk) return;
        }
        int w=g_gl.renderWidth,h=g_gl.renderHeight;
        if(!program || w<=0 || h<=0 || strength<=0 || !glBindSampler || !glBlitFramebuffer) return;
        const auto view=std::exchange(projection::mainView,{});
        const auto conditions=std::exchange(weather::frame,{});
        conditions.trace();
        const float lensAge=lens.age(conditions,world,t);
        const auto vp=fixture?fixture->worldToClip:
            studio && scene && view.valid?view.projection:cam.MatWorldToClip(float(w)/h);
        const auto inv=glm::inverse(vp);
        RestoreState guard(studio || surfaceMapActive?4:2);
        if(!allocate(w,h,vk)) return;
        GLuint fbo=g_gl.FboScene();
        glBindFramebuffer(GL_READ_FRAMEBUFFER,fbo);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER,resolve);
        glBlitFramebuffer(0,0,w,h,0,0,w,h,GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT,GL_NEAREST);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER,fbo);
        // Only v2 may opt into the hub. Explicit level, guest and preview
        // atmospheres keep precedence. The shared v1 lookup stays canal-only.
        const bool lagoon = !canalScene && levelWater && record == 3 && scene &&
                            studio && (studio->plan.has("water") || studio->waterModule);
        const float hCanal = useCanal && canalScene ? canalEyeHeight(*canalScene,cam.pos) :
                             lagoon ? canalEyeHeight(*scene,cam.pos,true) : 0.f;
        if (lagoon && std::getenv("SLYFORGE_STUDIO_WATER_TRACE"))
            std::printf("studio-water: record=3 serial=%u lagoon=%.3f eyeZ=%.3f\n",world,hCanal,cam.pos.z);
        if(studio) {
            auto lamps=postLamps(WorldLights(),cam.pos);
            lamps[0].y=useCanal && g_gl.msaa>1?1.f:0.f;
            lamps[0].z=conditions.precipitation();
            lamps[0].w=conditions.flash;
            // Only RGB is used for lamp colours. Reserve the unused W
            // channels of the first two for the v2 scene-weather pass.
            lamps[2].w=lensAge;
            lamps[4].w=lens.visibility();
            if(conditions.recon && std::getenv("SLYFORGE_WEATHER_TRACE"))
                std::printf("studio-lens: world=%d age=%.3f coverage=%.3f\n",record,lensAge,lamps[4].w);
            const auto& p=studio->plan;
            const bool indirect=StudioGraph::Features(p).world ||
                (p.technique!="raster" && p.has("reflection") && p.param("ssrIndirect")>0.f);
            const StudioInputs in{
                vp,inv,glm::vec4(cam.pos,roughness),{metallic,light,indirect?0.f:float(paths),hCanal},
                {1.f/w,1.f/h,t,strength},lamps.data(),texture[0],texture[1],fbo,w,h,fixture,cap,world,
                record,studio->room,scene,unsigned(cam.grfChannels),allowAir,levelWater,view.sky
            };
            try {
                studio->draw(in,program,vao);
                warned=false;
            } catch(const std::exception& e) {
                // The original FBO isn't written to until the last operation.
                if(!warned) std::fprintf(stderr,"studio-v2: frame bypassed: %.320s\n",e.what());
                warned=true;
                studio->objectMotion.reset();
                studio->lastTime=-1.f; // never pair a partially submitted frame
                browser.message=uiText().error;
            }
            return;
        }
        glUseProgram(program);
        glBindVertexArray(vao);
        const auto& opts=slyforge::shaderOptions;
        // Only opt-in shaders interpret negative values as Sky/Moon bits.
        const float controls=skyControls ?
            -float(1+(opts.enabled && opts.sky ? 1:0)+(opts.enabled && opts.moon ? 2:0)) : hCanal;
        const auto& mask=water::frame;
        bool ready=surfaceMapActive && levelWater && opts.enabled && opts.water && mask.used;
        if(ready) {
            try { StudioGraph::uploadWaterDepth(waterTexture); }
            catch(const std::exception&) { ready=false; }
        }
        // uploadWaterDepth borrows unit 0. Bind the real scene and depth after
        // that upload and before SetPostEffectDataV2 checks units 0 through 3.
        for(int i=0;i<2;++i){
            glActiveTexture(GL_TEXTURE0+i);
            glBindTexture(GL_TEXTURE_2D,texture[i]);
            glUniform1i(glGetUniformLocation(program,i?"depthTexture":"sceneTexture"),i);
        }
        if(surfaceMapActive) {
            const float reflection=std::min(opts.reflections,sly3::quality::limits.reflections)*.01f;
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
            const glm::vec4 params{ready?reflection:0.f,ready?float(mask.width):0.f,
                                   ready?float(mask.height):0.f,float(g_gl.msaa)};
            for(int i=2;i<4;++i) {
                glActiveTexture(GL_TEXTURE0+i);
                glBindTexture(GL_TEXTURE_2D,ready?waterTexture.image:texture[0]);
            }
#if defined(CANE_VULKAN) && (defined(_WIN32) || defined(SLY3_ANDROID_SHADERC))
            if(vk) {
                StudioGraph::Block block{};
                block.pass[103]=params;
                if(!CaneVk::SetPostEffectDataV2(program,&block,sizeof(block),2)) return;
            } else
#endif
            {
                glUniform1i(glGetUniformLocation(program,"caneWaterMap"),2);
                glUniform4fv(glGetUniformLocation(program,"caneWaterParams"),1,&params[0]);
            }
        }
        glUniform4f(glGetUniformLocation(program,"frameData"),1.f/w,1.f/h,t,strength);
        glUniformMatrix4fv(glGetUniformLocation(program,"clipToWorld"),1,GL_FALSE,&inv[0][0]);
        glUniform4f(glGetUniformLocation(program,"camera"),cam.pos.x,cam.pos.y,cam.pos.z,roughness);
        glUniform4f(glGetUniformLocation(program,"surface"),metallic,light,float(paths),controls);
        if(lampLocation >= 0) {
            PostLamps lamps;
            if(readsLights) lamps=postLamps(WorldLights(),cam.pos);
            else lamps.fill(glm::vec4(0.f));
            lamps[0].y=useCanal && g_gl.msaa>1?1.f:0.f;
            lamps[0].z=conditions.precipitation();
            lamps[0].w=conditions.flash;
            // V1 only. The V2 branch has its own lens and graph controls.
            const auto& tuning=browser.applied;
            lamps[2].w=(tuning.saturation-100)*.01f;
            lamps[4].w=tuning.sharpness*.01f;
            lamps[6].w=tuning.bloom*.01f;
            glUniform4fv(lampLocation, readsLights ? GLsizei(lamps.size()) : 7, &lamps[0].x);
        }
        glViewport(0,0,w,h);
        glDrawArrays(GL_TRIANGLES,0,3);
        weather::storm.submitted(conditions,surfaceLightning);
    }
};
}
