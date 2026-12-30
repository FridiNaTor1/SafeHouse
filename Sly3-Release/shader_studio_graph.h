#pragma once
#include "graphics_quality.h"
#include "mod_shader_options.h"
#include "graphics_studio.h"
#include "runtime/shader_api.h"
#include "shader_compile.h"
#include "../platform/sha256.h"
#include "shader_studio_bvh_scene.h"
#include "shader_studio_water_layers.h"
#include "shader_water_mask.h"
#include "shader_studio_projection.h"
#include "shader_light_fixture.h"
#include <cstdio>
#include <cctype>
#include <cstdlib>
#include <utility>
#ifdef CANE_VULKAN
#include <vector>
#endif

namespace slyforge::packs {

inline unsigned lightCapacity(sly3::quality::Mode mode) {
    // Diagnostics preserve the requested capacity, including a Custom 128
    // choice that falls back to 64 until Cinematic is available.
    return unsigned(mode == sly3::quality::Mode::Custom ? sly3::quality::customLimits.lamps :
                                                        sly3::quality::policy(mode).lamps);
}

struct StudioInputs {
    glm::mat4 worldToClip;
    glm::mat4 clipToWorld;
    glm::vec4 camera;
    glm::vec4 surface;
    glm::vec4 frame;
    const glm::vec4* legacy;
    GLuint colour,depth,output;
    int width,height;
    const lightgrid::Fixture* fixture{};
    unsigned testLimit{};
    uint32_t world{};
    int record{-1},room{};
    const SCENE* scene{};
    unsigned channels{};
    bool allowAir{};
    bool levelWater{};
    projection::SkyCapture sky{};
};

struct StudioGraph {
    struct alignas(16) Block {
        lightgrid::Block grid;
        std::array<glm::vec4,112> pass;
    };
    static_assert(sizeof(Block)==8208 && offsetof(Block,pass)==6416);
    // Each consumer reads only already completed attachments. A/B alternate
    // between top-level operations. No image ever samples its own draw target.
    struct Target {
        GLuint image{},buffer{};
        int width{},height{};
        void destroy() {
            if(buffer) glDeleteFramebuffers(1,&buffer);
            if(image) glDeleteTextures(1,&image);
            *this={};
        }
        void create(int w,int h,GLenum format,bool vk) {
            glActiveTexture(GL_TEXTURE0);
            glGenTextures(1,&image);
            glGenFramebuffers(1,&buffer);
            require(buffer && image,"Shader Studio target allocation failed");
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER,buffer);
            glBindTexture(GL_TEXTURE_2D,image);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
            if(vk) glTexStorage2D(GL_TEXTURE_2D,1,format,w,h);
            else glTexImage2D(GL_TEXTURE_2D,0,format,w,h,0,GL_RGBA,
                              format==GL_RGBA16F?GL_HALF_FLOAT:GL_UNSIGNED_BYTE,nullptr);
            glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,image,0);
            require(glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,
                    "Shader Studio target unavailable (check float attachment support)");
            width=w; height=h;
        }
    };
    struct Features {
        bool screen{},world{},air{},glare{},contact{},reflect{},aa{},meter{},persistent{},wide{};
        int resolveMode{}, worldResolution{};
        unsigned key{};
        explicit Features(const Pipeline& p) {
            screen=p.technique!="raster";
            world=(p.technique=="software" || p.technique=="hybrid") && p.has("world");
            air=screen && p.has("atmosphere");
            glare=air && p.param("airCorona")>0.f && p.param("airSky")>0.f && p.param("airDisc")>0.f;
            contact=screen && p.has("occlusion");
            reflect=screen && p.has("reflection");
            meter=p.has("adapt");
            aa=screen && p.has("resolve");
            resolveMode=aa?int(p.param("aaMode")):0;
            persistent=aa && p.param("aaDenoise")>0.f && (world || air);
            wide=p.has("bloom") || reflect || world || meter || persistent || resolveMode==3;
            worldResolution=world?int(p.param("worldResolution")):0;
            key=8192u*(p.lights() && p.param("lightOcclusion")>0.f)+4096u*glare+2048u*air+unsigned(worldResolution)*256u+unsigned(p.has("bloom"))+2u*contact+4u*reflect+8u*world+16u*meter+
                32u*(resolveMode==3)+64u*(persistent && world)+128u*(persistent && air);
        }
    };
    struct Pair {
        Target item[2];
        unsigned last{};
        bool valid{};
        void create(int w,int h,bool vk) {
            for(auto& t:item) t.create(w,h,GL_RGBA16F,vk);
        }
        Target& now() { return item[last]; }
        Target& next() { return item[1-last]; }
        Target& accept(){ valid=true; last^=1; return now(); }
        ~Pair(){ for(auto& t:item) t.destroy(); }
    };
    struct Pool {
        // The lifetime of every attachment ends on resize or a program swap.
        // Screen effects can borrow the same scratch targets once composed.
        Target colour[2],full,half[2],quarter[2],field,hiz,traces[2],filtered,atlas,cube;
        Target skyZ,skyMask,solar,skyMix;
        Target masks,pictures,waterDepth;
        GLuint layers{},layerColour{},layerDepth{}; // depth is borrowed
        GLuint stars{}; // optional FBO, borrows skyMask and skyZ
        bool layersChecked{};
        Pair adapted,history,diffuse,specular,clouds;
        unsigned key{};
        Target* wide{};
        Pool()=default;
        Pool(const Pool&)=delete;
        ~Pool(){
            releaseLayers();
            skyZ.destroy(); skyMask.destroy(); solar.destroy();
            masks.destroy(); pictures.destroy(); waterDepth.destroy();
            for(auto& t:colour) t.destroy();
            full.destroy();
            for(auto& t:half) t.destroy();
            for(auto& t:quarter) t.destroy();
            for(auto& t:traces) t.destroy();
            filtered.destroy(); field.destroy(); hiz.destroy(); atlas.destroy(); cube.destroy();
        }
        void releaseLayers() {
            if(stars) glDeleteFramebuffers(1,&stars);
            stars=0;
            if(layers) glDeleteFramebuffers(1,&layers);
            if(layerColour) glDeleteRenderbuffers(1,&layerColour);
            layers=layerColour=layerDepth=0;
            skyMix.destroy();
            layersChecked=false;
        }
        void enableLayers(bool vk,GLuint depth) {
            // Optional attachment. Keep the existing strict path on failure.
            const auto& scratch=colour[1];
            try {
                skyMix.create(scratch.width,scratch.height,GL_RGBA8,vk);
                glGenFramebuffers(1,&layers);
                require(layers!=0,"No transparent sky framebuffer");
                glBindFramebuffer(GL_DRAW_FRAMEBUFFER,layers);
                if(depth) {
                    GLint previous=0,limit=0;
                    glGetIntegerv(GL_MAX_SAMPLES,&limit);
                    require(limit>=4 && glRenderbufferStorageMultisample &&
                            (vk || glIsEnabled(GL_MULTISAMPLE)),"No native four-sample target");
                    glGetIntegerv(GL_RENDERBUFFER_BINDING,&previous);
                    glGenRenderbuffers(1,&layerColour);
                    require(layerColour!=0,"No multisampled sky colour");
                    glBindRenderbuffer(GL_RENDERBUFFER,layerColour);
                    glRenderbufferStorageMultisample(GL_RENDERBUFFER,4,GL_RGBA8,scratch.width,scratch.height);
                    glBindRenderbuffer(GL_RENDERBUFFER,GLuint(previous));
                    glFramebufferRenderbuffer(GL_DRAW_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_RENDERBUFFER,layerColour);
                    glFramebufferRenderbuffer(GL_DRAW_FRAMEBUFFER,GL_DEPTH_STENCIL_ATTACHMENT,GL_RENDERBUFFER,depth);
                } else {
                    glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,scratch.image,0);
                    glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER,GL_DEPTH_STENCIL_ATTACHMENT,GL_TEXTURE_2D,skyZ.image,0);
                }
                require(glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,
                        "Transparent sky framebuffer unavailable");
                // The strict mask is not written until operation 91. Borrow
                // its colour first for verified single-sample foreground pixels.
                const auto& cover=projection::skyCoverage();
                if(!depth && (cover.stars || cover.particles)) {
                    glGenFramebuffers(1,&stars);
                    if(stars) {
                        glBindFramebuffer(GL_DRAW_FRAMEBUFFER,stars);
                        glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,skyMask.image,0);
                        glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER,GL_DEPTH_STENCIL_ATTACHMENT,GL_TEXTURE_2D,skyZ.image,0);
                        if(glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE) {
                            glDeleteFramebuffers(1,&stars);
                            stars=0;
                        }
                    }
                }
            } catch(const std::exception&) {
                releaseLayers();
            }
        }
        void reset(){
            adapted.valid=history.valid=diffuse.valid=specular.valid=clouds.valid=false;
        }
        void init(int w,int h,const Features& f,bool vk,bool needSky) {
            key=f.key;
            int qw=(w+3)/4,qh=(h+3)/4;
            for(auto& t:colour) t.create(w,h,GL_RGBA8,vk);
            if(f.air || needSky) {
                // The first scratch colour is free until operation zero.
                // Its second FBO only receives the native SKY snapshot.
                skyMask.create(w,h,GL_RGBA8,vk);
                if(f.glare) solar.create(1,1,GL_RGBA8,vk);
                glGenTextures(1,&skyZ.image);
                glGenFramebuffers(1,&skyZ.buffer);
                require(skyZ.image && skyZ.buffer,"No sky coverage attachment");
                glBindTexture(GL_TEXTURE_2D,skyZ.image);
                glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
                glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
                glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
                glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
                if(vk) glTexStorage2D(GL_TEXTURE_2D,1,GL_DEPTH32F_STENCIL8,w,h);
                else glTexImage2D(GL_TEXTURE_2D,0,GL_DEPTH32F_STENCIL8,w,h,0,GL_DEPTH_STENCIL,
                                  GL_FLOAT_32_UNSIGNED_INT_24_8_REV,nullptr);
                glBindFramebuffer(GL_DRAW_FRAMEBUFFER,skyZ.buffer);
                glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,colour[0].image,0);
                glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER,GL_DEPTH_STENCIL_ATTACHMENT,GL_TEXTURE_2D,skyZ.image,0);
                require(glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,
                        "Sky coverage attachment incomplete");
                skyZ.width=w; skyZ.height=h;
            }
            if(f.key&1) {
                full.create(w,h,GL_RGBA16F,vk);
                for(auto& t:half) t.create((w+1)/2,(h+1)/2,GL_RGBA16F,vk);
                for(auto& t:quarter) t.create(qw,qh,GL_RGBA16F,vk);
                wide=&full;
            }
            if(f.contact) field.create(w,h,GL_RGBA8,vk);
            if(f.reflect) { hiz.create(qw,qh,GL_RGBA16F,vk); wide=&hiz; }
            if(f.meter) { adapted.create(1,1,vk); wide=&adapted.now(); }
            if(f.resolveMode==3) { history.create(w,h,vk); wide=&history.now(); }
            if(f.world) {
                // Sizes are rounded upward independently for odd dimensions.
                if(f.worldResolution==1) { qw=(w+1)/2; qh=(h+1)/2; }
                if(f.worldResolution==2) { qw=(2*w+2)/3; qh=(2*h+2)/3; }
                traces[0].create(qw,qh,GL_RGBA16F,vk);
                traces[1].create(qw,qh,GL_RGBA16F,vk);
                wide=&traces[0];
                if(f.persistent) {
                    diffuse.create(qw,qh,vk); specular.create(qw,qh,vk);
                    filtered.create(qw,qh,GL_RGBA16F,vk);
                }
            }
            if(f.air && f.persistent) { clouds.create(w,h,vk); wide=&clouds.now(); }
        }
    };

    Pipeline plan;
    bool vk{},customIrradiance{};
    bool skyModule{},waterModule{};
    bool wantsWater() const { return waterModule || (plan.technique!="raster" && plan.has("water")); }
    bool waterEnabled() const {
        if(!slyforge::shaderOptions.enabled || !slyforge::shaderOptions.water) return false;
        return waterModule || (wantsWater() && (plan.debug=="waterMask" || sly3::quality::studioLimits().water));
    }
    ImagePixels imagePixels;
    std::unique_ptr<Pool> pool;
    GLuint operations{},ubo{};
#ifdef CANE_VULKAN
    // Keep the ordinary program and all its targets alive. A failed
    // optional module never replaces the validated software program.
    GLuint rayProgram{};
    std::vector<float> rayPositions;
    const char* rayState{};
    std::string_view lastRayState{};
    unsigned lastRayRoute{};
    bool rayDisabled{}, rayActive{};
    unsigned rayDraws{}, softwareDraws{};

    void disableQueries(const char* reason) {
        rayState=reason;
        rayDisabled=true;
        rayPositions.clear();
        std::fprintf(stderr,"studio-v2: ray query fallback (%s)\n",reason);
    }
    void prepareQueries(const Sources& files) {
        if(!vk || !Features(plan).world) return;
        const char* opt=std::getenv("SLYFORGE_VK_RAY_QUERY");
        if(!opt || std::strcmp(opt,"1")) return;
        if(!CaneVk::RayQuerySupported()) return disableQueries("unsupported");
        try {
            rayProgram=compile(files,true,true,true,&plan);
            rayState="ready";
        } catch(const std::exception& e) {
            std::fprintf(stderr,"studio-v2: optional ray module: %.400s\n",e.what());
            disableQueries("module");
        }
    }
    void checkRayTargets(GLuint output,const Pool& fresh) {
        if(!rayProgram || rayDisabled) return;
        try {
            // Scene output (including MSAA), SDR scratch and linear traces.
            if(!CaneVk::PreflightPostEffectV2(rayProgram,output) ||
               !CaneVk::PreflightPostEffectV2(rayProgram,fresh.colour[0].buffer) ||
               !CaneVk::PreflightPostEffectV2(rayProgram,fresh.traces[0].buffer))
                disableQueries("pipeline");
        } catch(const std::exception&) { disableQueries("pipeline"); }
    }
#endif
    lightgrid::Grid grid;
    std::array<lightgrid::Source,128> authored{};
    unsigned authoredCount{};
    int authoredRecord=-1;
    void bindPoints(int record) {
        authoredRecord=record;
        authoredCount=0;
        const auto linear=[](int code) {
            const float s=float(code)/255.f;
            return s<=.04045f?s/12.92f:std::pow((s+.055f)/1.055f,2.4f);
        };
        for(const auto& p:plan.points) {
            if(p[1]!=record || authoredCount==authored.size()) continue;
            // Keep stable authored IDs separate from the game's light slots.
            authored[authoredCount++]={0x40000000u | uint32_t(p[0]),
                {float(p[2]),float(p[3]),float(p[4])},float(p[5]),
                {linear(p[6]),linear(p[7]),linear(p[8])},float(p[9])*.01f};
        }
    }
    Block block;
    motion::Tracker objectMotion;
    uint32_t sequence{};
    float lastTime{-1.f};
    glm::vec3 eye{};
    uint32_t lastWorld{};
    std::array<int,5> lastMaterialQuality{};
    sly3::quality::StudioLimits studioLimits{};
    StudioGraph()=default;
    StudioGraph(const StudioGraph&)=delete;
    ~StudioGraph() {
#ifdef CANE_VULKAN
        if(rayProgram) glDeleteProgram(rayProgram);
#endif
        if(operations) glDeleteProgram(operations);
        if(ubo) glDeleteBuffers(1,&ubo);
    }
    static bool usesLut(const Pipeline& p) {
        return p.has("grade") && !p.lut.empty() && p.param("gradeLut")>0.f;
    }
    // The host alone samples this packed reverse-Z map, via the existing
    // second input of the surface pass. No descriptor or UBO layout change.
    static void uploadWaterDepth(Target& dest) {
        const auto& mask=water::frame;
        glActiveTexture(GL_TEXTURE0);
        if(dest.width!=mask.width || dest.height!=mask.height) dest.destroy();
        if(!dest.image) {
            glGenTextures(1,&dest.image);
            require(dest.image,"Cannot allocate water coverage");
            glBindTexture(GL_TEXTURE_2D,dest.image);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
            dest.width=mask.width;
            dest.height=mask.height;
            glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,mask.width,mask.height,0,
                         GL_RGBA,GL_UNSIGNED_BYTE,mask.pixels.data());
        } else {
            glBindTexture(GL_TEXTURE_2D,dest.image);
            glTexSubImage2D(GL_TEXTURE_2D,0,0,0,mask.width,mask.height,
                            GL_RGBA,GL_UNSIGNED_BYTE,mask.pixels.data());
        }
    }
    static void uploadImages(const ImagePixels& pixels,Target& target) {
        if(pixels.rgba.empty()) return;
        target.width=ImagePixels::width;
        target.height=ImagePixels::height;
        glActiveTexture(GL_TEXTURE0);
        glGenTextures(1,&target.image);
        require(target.image,"Cannot allocate Studio image atlas");
        glBindTexture(GL_TEXTURE_2D,target.image);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,target.width,target.height,0,
                     GL_RGBA,GL_UNSIGNED_BYTE,pixels.rgba.data());
    }
    static void uploadLut(const Pipeline& p,Target& target) {
        // Immutable sRGB lookup data, never a render target. Keep the CPU
        // representation in the validated plan to rebuild on context loss.
        if(usesLut(p)) {
            std::array<unsigned char,81*9*4> table{};
            auto nibble=[](char c){ return c>='a' ? c-'a'+10 : c-'0'; };
            for(unsigned i=0;i<729;++i) {
                unsigned d=(i%9u+9u*(i/81u)+81u*((i/9u)%9u))*4u;
                for(unsigned channel=0;channel<3;++channel) {
                    const unsigned offset=i*6u+channel*2u;
                    table[d+channel]=static_cast<unsigned char>(
                        nibble(p.lut[offset])*16+nibble(p.lut[offset+1]));
                }
                table[d+3]=255;
            }
            target.width=81; target.height=9;
            glActiveTexture(GL_TEXTURE0);
            glGenTextures(1,&target.image);
            require(target.image,"Cannot allocate Studio colour table");
            glBindTexture(GL_TEXTURE_2D,target.image);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
            glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,target.width,target.height,0,
                         GL_RGBA,GL_UNSIGNED_BYTE,table.data());
        }
    }

    // Numeric controls and the lookup table are data, not program variants.
    // Upload a replacement before retiring the current table. Replacing,
    // clearing and re-enabling a table must all invalidate temporal history.
    void updateParameters(Pipeline next) {
        const bool changed=usesLut(next)!=usesLut(plan) ||
                           (usesLut(next) && next.lut!=plan.lut);
        if(changed && pool) {
            Target replacement;
            try {
                uploadLut(next,replacement);
                std::swap(pool->cube,replacement);
            } catch(...) {
                replacement.destroy();
                throw;
            }
            replacement.destroy();
        }
        plan=std::move(next);
        lastTime=-1.f;
    }
    void ensureTargets(int w,int h,GLuint output,GLuint look) {
        const Features flags(plan);
        if(pool && pool->colour[0].width==w && pool->colour[0].height==h && pool->key==flags.key) return;
        require(w>0 && h>0 && output,"No active scene target");
        auto fresh=std::make_unique<Pool>();
#ifdef CANE_VULKAN
        if(vk && (flags.wide || wantsWater())) require(CaneVk::PostEffectFloatSupported(),"No RGBA16F support for this graph. Choose a colour-only version or a v1 look.");
#endif
        fresh->init(w,h,flags,vk,skyModule);
        if(skyModule || wantsWater()) {
            fresh->masks.create(w,h,wantsWater()?GL_RGBA16F:GL_RGBA8,vk);
            uploadImages(imagePixels,fresh->pictures);
        }
        uploadLut(plan,fresh->cube);
#ifdef CANE_VULKAN
        if(vk) {
            require(CaneVk::PreflightPostEffectV2(operations,output) &&
                    CaneVk::PreflightPostEffectV2(operations,fresh->colour[0].buffer) &&
                    (!fresh->wide || CaneVk::PreflightPostEffectV2(operations,fresh->wide->buffer)) &&
                    (!wantsWater() || fresh->wide || CaneVk::PreflightPostEffectV2(operations,fresh->masks.buffer)) &&
                    (!plan.has("look") || CaneVk::PreflightPostEffectV2(look,fresh->colour[0].buffer)),
                    "Vulkan refused a Shader Studio target format");
            checkRayTargets(output,*fresh);
        }
#endif
        pool=std::move(fresh);
        grid.reset();
        sequence=0;
        lastTime=-1.f;
    }
    void init(const Sources& files, bool vulkan, GLuint look, int w, int h, GLuint output,
              const Pipeline* effective=nullptr) {
        vk=vulkan;
        plan=effective ? *effective : parsePipeline(files.pipeline);
        const ImageFeatures images(files,plan);
        skyModule=images.sky;
        waterModule=images.water;
        if(images.any()) imagePixels.fill(files);
        const auto* diagnostics=std::getenv("SLYFORGE_STUDIO_LIGHTS");
        report=diagnostics && std::strcmp(diagnostics,"1")==0;
        if(report) if(auto* value=std::getenv("SLYFORGE_COVERAGE_FRAME")){
            char* end=nullptr;
            const long frame=std::strtol(value,&end,10);
            if(end!=value && !*end && frame>=0 && frame<=100000) coverageFrame=int(frame);
        }
        auto consumes=[](const std::string& body) {
            constexpr std::string_view fn="sfIrradiance";
            for(auto pos=body.find(fn);pos!=std::string::npos;pos=body.find(fn,pos+fn.size())) {
                if(pos && (std::isalnum(static_cast<unsigned char>(body[pos-1])) || body[pos-1]=='_')) continue;
                auto next=body.find_first_not_of(" \t\n\r",pos+fn.size());
                if(next!=std::string::npos && body[next]=='(') return true;
            }
            return false;
        };
        if(plan.libraries) {
            const auto checked=bounded::prepare(files.vertex,files.common,files.fragment,plan);
            customIrradiance=consumes(checked.prepared[2]) || consumes(checked.prepared[3]);
        } else customIrradiance=consumes(source(files.fragment,"post.frag",nullptr,true)) ||
                                  consumes(source(files.common,"common.glsl",nullptr,true));
        if(!vk) {
            require(glBindBufferBase && glGetIntegeri_v && glUniformBlockBinding &&
                    glGetUniformBlockIndex && glBufferData,"OpenGL uniform blocks unavailable");
            GLint limit=0;
            glGetIntegerv(GL_MAX_UNIFORM_BLOCK_SIZE,&limit);
            require(limit>=int(sizeof(Block)),"Shader Studio light buffer too large for this device");
            glGenBuffers(1,&ubo);
            require(ubo,"Could not create the Studio uniform buffer");
        }
        operations=compile(files,vk,true,false,&plan);
#ifdef CANE_VULKAN
        prepareQueries(files);
#endif
        ensureTargets(w,h,output,look);
    }
    // A free GL binding slot is borrowed only while this view is rendered.
    // The global UBO binding is also restored (glBindBufferBase mutates it).
    struct Binding {
        GLuint slot{};
        GLint previous{};
        bool bound{};
        Binding(GLuint buffer) {
            if(!buffer) return; // Vulkan uses its own per-frame uniform arena.
            GLint n=0,used=0;
            glGetIntegerv(GL_UNIFORM_BUFFER_BINDING,&previous);
            glGetIntegerv(GL_MAX_UNIFORM_BUFFER_BINDINGS,&n);
            for(GLint i=n-1;i>=0;--i) {
                glGetIntegeri_v(GL_UNIFORM_BUFFER_BINDING,GLuint(i),&used);
                if(used) continue;
                slot=GLuint(i);
                glBindBuffer(GL_UNIFORM_BUFFER,buffer);
                glBufferData(GL_UNIFORM_BUFFER,sizeof(Block),nullptr,GL_STREAM_DRAW);
                glBindBufferBase(GL_UNIFORM_BUFFER,slot,buffer);
                bound=true;
                return;
            }
            throw std::runtime_error("No free uniform block binding");
        }
        ~Binding() {
            if(bound) {
                glBindBufferBase(GL_UNIFORM_BUFFER,slot,0);
                glBindBuffer(GL_UNIFORM_BUFFER,GLuint(previous));
            }
        }
        void write(GLuint program,const Block& data) const {
            auto index=glGetUniformBlockIndex(program,"CaneStudio");
            if(index==GL_INVALID_INDEX) return; // A colour-only look may optimise the entire block out.
            glUniformBlockBinding(program,index,slot);
            glBufferData(GL_UNIFORM_BUFFER,sizeof(Block),&data,GL_STREAM_DRAW);
        }
    };

    bool report{},measured{};
    int coverageFrame{-1};
    unsigned requested{}, contacts{}, linearPart{};
    glm::vec3 previousForward{};
    std::unique_ptr<bvh::SceneCache> sceneCache;
    glm::mat4 previousView{1.f};
    bool sceneReady{},canAA{},availableAir{};
    int room{};
#ifdef CANE_VULKAN
    void activateQueries(bool active) {
        if(rayActive!=active) {
            // Do not mix the two traversal results in temporal lighting.
            // Retain camera matrices, exposure and the ordinary motion path.
            pool->diffuse.valid=pool->specular.valid=pool->history.valid=false;
            rayActive=active;
        }
    }
    bool stageRayScene(const StudioInputs& in) {
        if(!rayProgram || rayDisabled) return false;
        if(!in.depth || !in.colour || !sceneReady || !sceneCache || !pool->atlas.image) {
            rayPositions.clear(); // A geometry update may have happened during the gap.
            rayState=!in.depth?"depth":!in.colour?"colour":"no-scene";
            return false;
        }
        const auto& atlas=sceneCache->atlas;
        const auto& stats=sceneCache->stats;
        const unsigned n=stats.triangles;
        const size_t start=size_t(stats.nodes)*16;
        if(!stats.nodes || !n || n>bvh::MaxTriangles ||
           start+size_t(n)*32!=atlas.activeBytes || atlas.activeBytes>atlas.bytes.size() ||
           atlas.params[1].x!=float(stats.nodes) || atlas.params[1].y!=float(n)) {
            rayPositions.clear();
            rayState="invalid-atlas";
            return false;
        }
        try {
            // Use the active atlas records directly, in tree.order. Retain
            // degenerate slots: compacting changes every subsequent material ID.
            if(atlas.changed || rayPositions.size()!=size_t(n)*9) {
                rayPositions.resize(size_t(n)*9);
                const auto gridOrigin=atlas.params[0];
                for(unsigned i=0;i<n;++i) {
                    const auto* src=atlas.bytes.data()+start+size_t(i)*32;
                    for(unsigned k=0;k<9;++k) {
                        const unsigned q=src[k*2]+(unsigned(src[k*2+1])<<8);
                        rayPositions[i*9+k]=gridOrigin[k%3]+gridOrigin.w*float(q);
                    }
                }
            }
            // The driver validates every position and refreshes the lifetime
            // of the current frame's acceleration structures even on reuse.
            if(CaneVk::SetPostEffectRayScene(rayProgram,rayPositions.data(),n)) {
                rayState="bound";
                return true;
            }
            rayState="scene-rejected";
        } catch(const std::exception&) { disableQueries("scene-upload"); }
        return false;
    }
    Json queryDiagnostics() const {
        return {{"state",rayState},{"active",rayActive},
                {"triangles",rayActive?rayPositions.size()/9:0u},
                {"queryDraws",rayDraws},{"softwareDraws",softwareDraws}};
    }
#endif
    void updateGeometry(const StudioInputs& in) {
        sceneReady=false;
        if(!Features(plan).world || (!in.scene && !in.room)) return;
        if(!sceneCache) sceneCache=std::make_unique<bvh::SceneCache>();
        auto& cache=*sceneCache;
        if(in.room ? !cache.room(in.room) :
           !cache.capture(*in.scene,in.worldToClip,glm::vec3(in.camera),in.world,in.channels)) return;
        auto& target=pool->atlas;
        const auto& atlas=cache.atlas;
        const bool first=!target.image;
        if(first || atlas.changed) {
            // A sampled lookup table of packed bytes, never a render target.
            glActiveTexture(GL_TEXTURE0);
            if(first) glGenTextures(1,&target.image);
            require(target.image,"Cannot allocate world triangle texture");
            glBindTexture(GL_TEXTURE_2D,target.image);
            if(first) {
                glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
                glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
                glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
                glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
                target.width=bvh::Width; target.height=bvh::Height;
                glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,target.width,target.height,0,
                             GL_RGBA,GL_UNSIGNED_BYTE,atlas.bytes.data());
            } else {
                const int rows=int((atlas.activeBytes+target.width*4-1)/(target.width*4));
                // No traversal can access bytes beyond the current record count.
                glTexSubImage2D(GL_TEXTURE_2D,0,0,0,target.width,rows,
                                GL_RGBA,GL_UNSIGNED_BYTE,atlas.bytes.data());
            }
        }
        auto& u=block.pass;
        std::copy(atlas.params.begin(),atlas.params.end(),u.begin()+20);
        u[24].y=float(plan.technique=="software");
        if(!in.room) u[27]={plan.param("worldDiffuse"),plan.param("worldSpecular"),
                            plan.param("worldRoughness"),0.f};
        sceneReady=true;
    }
    float canalHeight{};
    void stage(const StudioInputs& in) {
        const auto camera=glm::vec3(in.camera);
        const auto distance=camera-eye;
        const auto front=glm::vec3(glm::transpose(in.worldToClip)[3]);
        const float delta=in.frame.z-lastTime;
        const auto& quality=sly3::quality::limits;
        const auto ceilings=sly3::quality::studioLimits();
        const unsigned cap=in.fixture?in.testLimit:unsigned(quality.lamps);
        const std::array<int,5> materialQuality{quality.parallax,quality.pbr,quality.pomRange,
            quality.pomRange?quality.pomFade:0,plan.lights()?int(cap):0};
        // A live limit change invalidates both temporal lighting and tile hysteresis.
        const bool cut=lastTime<0.f || delta<0.f || delta>.5f || in.world!=lastWorld ||
                       materialQuality!=lastMaterialQuality || ceilings!=studioLimits ||
                       glm::dot(distance,distance)>250000.f || glm::dot(previousForward,front)<0.f;
        lastMaterialQuality=materialQuality;
        studioLimits=ceilings;
        const auto limited=[&](std::string_view id) {
            return studioLimits.apply(id,plan.param(id));
        };
        if(cut) {
            grid.reset();
            pool->reset();
            sequence=0;
        }
        lastTime=in.frame.z;
        lastWorld=in.world;
        previousForward=front;
        eye=camera;
        auto& u=block.pass;
        u.fill(glm::vec4(0.f));
        u[1]={plan.param("threshold"),plan.param("knee"),plan.param("radius"),plan.param("amount")};
        u[2]={plan.param("power"),plan.param("specular"),plan.param("scatter"),plan.param("contact")};
        u[3]={in.fixture?1.f:0.f,float(sequence),cut?0.f:delta,0.f};
        for(int i=0;i<4;++i) u[4+i]=in.worldToClip[i];
        canalHeight=in.surface.w;
        const Features flags(plan);
        if (waterEnabled() && (waterModule || (flags.screen && plan.has("water") && (studioLimits.water || plan.debug=="waterMask"))) &&
            in.levelWater && in.scene &&
            !in.fixture && !in.room && !(canalHeight>0.f))
            waterLayers::capture(u,*in.scene,in.record,in.world,in.channels,camera);
        const bool hasHiZ=flags.reflect;
        canAA=flags.aa && g_gl.msaa<=1 && !g_gl.FUpscaleFrame();
        const bool taa=canAA && flags.resolveMode==3;
        const bool mainCamera=in.scene && !in.fixture && !in.room;
        if(!taa || (mainCamera && !objectMotion.past.valid)) pool->history.valid=false;
        objectMotion.prepare(taa && mainCamera,pool->history.valid,sequence);
        if(objectMotion.packet.stats.discard) pool->history.valid=false;
        availableAir=in.allowAir || plan.param("airLayer")>.5f;
        if(studioLimits.water && waterEnabled()) {
            u[10]={limited("waterReflection")*float(slyforge::shaderOptions.reflections)*.01f,plan.param("waterWaves"),plan.param("waterRipples"),plan.param("waterRain")};
            u[11]={plan.param("waterRefraction"),limited("waterFoam"),plan.param("waterRoughness"),plan.param("waterSpeed")};
        }
        u[12]={limited("airHaze"),limited("airFog"),plan.param("airBase"),plan.param("airHeight")};
        const auto& opts=slyforge::shaderOptions;
        const bool sky=opts.enabled && opts.sky;
        const bool showDisc=opts.enabled && (plan.param("airLight")==1.f ? opts.moon : opts.sky);
        u[13]={plan.param("airStart"),sky?plan.param("airSky"):0.f,plan.param("airRayleigh"),plan.param("airMie")};
        u[14]={plan.param("airAzimuth"),plan.param("airElevation"),plan.param("airLight"),showDisc?plan.param("airDisc"):0.f};
        // Keep authored brightness when the moon alone is visible.
        u[108].x=showDisc && !sky ? plan.param("airSky") : 0.f;
        u[15]={plan.param("cloudCover"),sky?limited("cloudDensity"):0.f,plan.param("cloudBase"),plan.param("cloudThickness")};
        u[16]={plan.param("cloudSpeed"),plan.param("cloudHeading"),plan.param("cloudShape"),plan.param("cloudShadow")};
        u[17]={plan.param("airLayer"),in.allowAir?1.f:0.f,plan.param("airShafts"),plan.param("airLocal")};
        // StudioGraph::stage, after u[17]. The existing scatter setting
        // takes precedence regardless of the ordering of the two passes.
        // Per-channel multipliers only affect shaft radiance, not scene or fog colour.
        u[101]={plan.param("airRayRed"),plan.param("airRayGreen"),plan.param("airRayBlue"),0.f};
        u[64]={plan.param("airDrift"),plan.param("airWind"),plan.param("airScale"),
               plan.lights() && u[2].z<=0.f ? plan.param("airLamp") : 0.f};
        u[30]={plan.param("gradeExposure"),plan.param("gradeTemperature"),plan.param("gradeTint"),plan.param("gradeLift")};
        u[31]={plan.param("gradeGamma"),plan.param("gradeGain"),plan.param("gradeRecover"),plan.param("gradeShoulder")};
        u[32]={plan.param("gradeContrast"),plan.param("gradeSaturation"),plan.param("gradeVibrance"),plan.param("gradeCurve")};
        u[33]={plan.param("gradeShadows"),plan.param("gradeHighlights"),plan.param("gradeLocal"),plan.param("gradeSharpen")};
        u[34]={plan.param("gradeDeband"),plan.param("gradeDither"),plan.param("gradeGamut"),pool->cube.image?plan.param("gradeLut"):0.f};
        u[35]={plan.param("lensDistortion"),plan.param("lensDispersion"),plan.param("lensVignette"),plan.param("lensGrain")};
        u[36]={plan.param("lensHalation"),plan.param("lensDiffusion"),plan.param("lensStreak"),plan.param("lensGhost")};
        u[37]={plan.param("lensGrainRate"),plan.param("lensRadius"),plan.param("lensThreshold"),0.f};
        u[46]={plan.param("aoMethod"),plan.param("aoRadius"),limited("aoStrength"),plan.param("aoBias")};
        u[47]={plan.param("aoFilter"),limited("ssrStrength"),plan.param("ssrRoughness"),plan.param("ssrThickness")};
        u[48]={plan.param("ssrReach"),plan.param("ssrEdge"),plan.param("ssrIndirect"),hasHiZ?1.f:0.f};
        u[54].w=pool->adapted.valid?1.f:0.f;
        u[55]={plan.param("adaptKey"),plan.param("adaptLimit"),plan.param("adaptUp"),plan.param("adaptDown")};
        u[56]={plan.param("focusDistance"),plan.param("focusAuto"),plan.param("focusRange"),plan.param("focusRadius")};
        u[57]={plan.param("aaMode"),plan.param("aaEdge"),plan.param("aaWeight"),plan.param("aaMotion")};
        for(int i=0;i<4;i++) u[59+i]=previousView[i];
        updateGeometry(in);
        if(sceneReady && !in.room) {
            const auto& rays=pool->traces[0];
            u[38]={float(1u<<unsigned(plan.param("worldRays"))),plan.param("worldSecond"),
                   flags.air && availableAir?plan.param("worldSky"):0.f,plan.param("worldResolution")};
            u[39]={1.f/rays.width,1.f/rays.height,plan.param("aaDenoise"),0.f};
        } else {
            // Previous hits must not reappear after a gap in the stream.
            pool->diffuse.valid=pool->specular.valid=false;
        }
        if(studioLimits.water)
            u[65]={sceneReady && !in.room && plan.has("water") ? plan.param("waterWorld"):0.f,
                   plan.param("waterMedium"),plan.param("waterClarity"),plan.param("waterCaustics")};
        u[8]=glm::vec4(-1.f);
        contacts=0;
        requested=in.fixture?in.testLimit:lightCapacity(sly3::quality::requested);
        if(in.fixture) {
            const auto& f=*in.fixture;
            grid.update(f.worldToClip,f.eye,cap,cut?0.f:delta,f.sources.data(),f.count);
        } else if(plan.lights()) {
            if(cut || authoredRecord!=in.record) bindPoints(in.record);
            grid.updateWorld(in.worldToClip,camera,cap,cut?0.f:delta,authored.data(),authoredCount);
            // Only the host Local pass has a second input for the BVH.
            // Explicit sfIrradiance calls still own the term in a custom look.
            if(sceneReady && !in.room && !(customIrradiance && plan.has("look")) &&
               plan.param("lightOcclusion")>0.f) {
                u[99].x=plan.param("lightOcclusion");
                u[99].y=plan.param("lightSource");
            }
            if(u[2].w>0.f || u[99].x>0.f) {
                // The submitted array is sorted by stable ID. Rank only this
                // tiny contact budget by the projected size and energy.
                std::array<float,4> energy{};
                for(unsigned i=0;i<grid.stats.submitted;++i) {
                    const auto& p=grid.block.data[2*i];
                    const auto& c=grid.block.data[2*i+1];
                    const auto d=glm::vec3(p)-camera;
                    const float weight=std::max({c.r,c.g,c.b})*c.a/(1.f+glm::dot(d,d)/(p.w*p.w));
                    if(!(weight>energy.back())) continue;
                    unsigned j=std::min(contacts,3u);
                    while(j && weight>energy[j-1]) {
                        u[8][j]=u[8][j-1]; energy[j]=energy[j-1]; --j;
                    }
                    u[8][j]=float(i);
                    energy[j]=weight;
                    contacts=std::min(contacts+1,4u);
                }
            }
        } else grid.reset();
        block.grid=grid.block;
    }
    Json diagnostics() const {
        const auto& s=grid.stats;
        nlohmann::json row={
            {"requested",requested},{"capacity",s.capacity},{"collected",s.collected},
            {"authored",s.authored},{"eligible",s.eligible},{"culled",s.culled},{"invalid",s.invalid},
            {"submitted",s.submitted},{"overflow",s.overflow},{"maxTile",s.maxTile},
            {"shadowed",s.shadowed},{"contact",block.pass[2].w>0.f?contacts:0u},{"tiles",grid.occupancy},
            {"shaded",nullptr}, // Requires separate coverage capture, never stall gameplay to read it.
            {"fallback",!s.capacity?"off":s.capacity<requested?"quality":""}
        };
        if(plan.lights() && plan.param("lightOcclusion")>0.f) {
            auto slots=Json::array();
            for(unsigned i=0;i<contacts;++i) slots.push_back(int(block.pass[8][i]));
            row["shadowed"]=nullptr; // Only the pinned mask measures attenuated surfaces.
            row["lampShadows"]={{"version",1},{"slots",slots},
                {"geometry",block.pass[99].x>0.f},{"strength",plan.param("lightOcclusion")},
                {"sourceRadiusCm",plan.param("lightSource")},{"contactStrength",block.pass[2].w},
                {"consumer",customIrradiance && plan.has("look")?"sfIrradiance":"local"}};
        }
        auto& lamps=row["lights"]=nlohmann::json::array();
        for(unsigned i=0;i<s.submitted;++i) {
            const auto& p=block.grid.data[i*2];
            lamps.push_back({grid.ids[i],p.x,p.y,p.z,p.w});
        }
        row["temporal"]={{"enabled",canAA && plan.param("aaMode")==3.f},
                         {"history",pool && pool->history.valid},{"sequence",sequence}};
        const auto& m=objectMotion.packet.stats;
        row["temporal"]["objects"]={{"paired",m.paired},{"discarded",m.discard},
            {"stationary",m.stationary},{"moving",m.changed},{"rigid",m.rigid},
            {"candidates",m.triangles},{"skinned",m.skinned},{"rejected",m.rejected},
            {"eligibleRigid",m.eligible},{"materialOnly",m.material},{"materialCells",m.surfaceCells},
            {"clippedGroups",m.precise},{"boundsGroups",m.broad},{"rigidCells",objectMotion.protectedCells(3)},
            {"overflows",m.overflow},{"removed",m.revealed},{"cells",4608},
            {"currentMask",objectMotion.protectedCells(1)},{"previousMask",objectMotion.protectedCells(2)}};
        if(plan.has("resolve") && !canAA) row["resolveBypass"]=plan.technique=="raster"?"raster":"MSAA/FSR";
        if(plan.has("water")) row["canalHeight"]=canalHeight;
        if(studioLimits.enabled) {
            const auto& u=block.pass;
            // Values staged for the host. A matching pass, technique and
            // scene are still required for these to affect visible pixels.
            row["qualityLimits"]={{"waterAllowed",studioLimits.water},{"waterReflection",u[10].x},
                {"waterFoam",u[11].y},{"airHaze",u[12].x},{"airFog",u[12].y},
                {"cloudDensity",u[15].y},{"aoStrength",u[46].z},{"ssrStrength",u[47].y}};
        }
        if(sceneReady && pool) {
            row["rays"]={{"samples",int(block.pass[38].x)},{"width",pool->traces[0].width},
                {"height",pool->traces[0].height},{"second",block.pass[38].y},
                {"sky",block.pass[38].z},{"water",block.pass[65].x}};
        }
        if(plan.has("atmosphere")) row["airAvailable"]=availableAir;
#ifdef CANE_VULKAN
        if(rayState) row["rayQuery"]=queryDiagnostics();
#endif
        if(sceneCache) {
            const auto& t=sceneCache->stats;
            row["geometry"]={{"available",sceneReady},{"triangles",t.triangles},{"nodes",t.nodes},
                {"offscreen",t.offscreen},{"behind",t.behind},{"skinned",t.skinned},
                {"offscreenSkinned",t.offscreenSkinned},{"behindSkinned",t.behindSkinned},
                {"emitters",t.emitters},{"materials",t.materialIds},{"overflow",t.overflow},
                {"cutout",t.cutout},{"unsupported",t.unsupported},{"missingPose",t.missingPose},
                {"distant",t.distant},{"hidden",t.hidden},{"invalid",t.invalid},
                {"outOfGrid",t.outOfGrid},{"groups",t.activeGroups},
                {"rejected",{{"kind",t.kinds},{"strips",t.strips},
                             {"billboard",t.billboards},{"deform",t.deform},{"shader",t.shaders}}}};
        }
        return row;
    }
    void describe() const {
        std::printf("studio-v2: lights %s\n",diagnostics().dump().c_str());
        std::fflush(stdout);
    }

    void draw(const StudioInputs& in,GLuint look,GLuint vao) {
        ensureTargets(in.width,in.height,in.output,look);
        glBindVertexArray(vao);
        Binding binding(ubo);
        stage(in);
#ifdef CANE_VULKAN
        if(rayState) {
            rayDraws=softwareDraws=0;
            activateQueries(stageRayScene(in));
        }
#endif
        const Target source{in.colour,0,in.width,in.height};
        const Target output{0,in.output,in.width,in.height};
        const Target* current=&source;
        auto other=[&]() -> const Target& {
            return pool->colour[current==&pool->colour[0]?1:0];
        };
        auto configure=[&](GLuint p,bool host,Operation op,const Target& out,
                          const Target& a,const Target& b) {
            require(out.buffer && out.buffer!=a.buffer && out.buffer!=b.buffer &&
                    (!out.image || (out.image!=a.image && out.image!=b.image)),
                    "Shader Studio attachment alias");
            block.pass[0]={float(int(op)),1.f/a.width,1.f/a.height,0.f};
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER,out.buffer);
            glViewport(0,0,out.width,out.height);
            glUseProgram(p);
            // Op 106 already has both depth tests in the strict mask.
            // Reuse its input slot, keeping the GL/Vulkan descriptor count.
            const GLuint depthInput=op==Operation::SkyTransmission ? pool->skyMask.image :
                op==Operation::SkyMask && block.pass[100].y>.5f ? pool->skyMix.image : in.depth;
            // The water pass reads the current scene from A. Reuse its original
            // colour slot for coverage, leaving B free for world reflections.
            const GLuint sceneInput=op==Operation::Water && block.pass[103].x>.5f ? pool->masks.image : in.colour;
            const GLuint inputs[]={sceneInput,depthInput,a.image,b.image};
            const char* names[]={"sceneTexture","depthTexture","caneA","caneB"};
            const bool multi=host || skyModule || waterModule;
            for(int i=0;i<(multi?4:2);++i) {
                glActiveTexture(GL_TEXTURE0+i);
                glBindTexture(GL_TEXTURE_2D,inputs[i]);
                if(i<2 || !vk) glUniform1i(glGetUniformLocation(p,names[i]),i);
            }
            auto uniform=[&](const char* name,const glm::vec4& v) {
                glUniform4f(glGetUniformLocation(p,name),v.x,v.y,v.z,v.w);
            };
            uniform("frameData",in.frame);
            uniform("camera",in.camera);
            uniform("surface",in.surface);
            glUniformMatrix4fv(glGetUniformLocation(p,"clipToWorld"),1,GL_FALSE,&in.clipToWorld[0][0]);
            GLint lamps=glGetUniformLocation(p,"caneLampData[0]");
            if(lamps>=0) glUniform4fv(lamps,17,&in.legacy[0].x);
            auto submit=[&](const Block& upload) {
#ifdef CANE_VULKAN
                if(vk) return CaneVk::SetPostEffectDataV2(p,&upload,sizeof(Block),multi?2:0);
#endif
                binding.write(p,upload);
                return true;
            };
            // Both backends copy on upload. The canonical block remains
            // untouched even if submission fails or a later pass needs lights.
            if(op==Operation::Reproject && block.pass[58].z>.5f)
                return submit(Block{objectMotion.packet.grid,block.pass});
            return submit(block);
        };
        auto issue=[&](GLuint p,Operation op,const Target& out,const Target& a,const Target& b){
            const bool host=p==operations;
#ifdef CANE_VULKAN
            // Only atlas consumers may read the optional descriptor. The
            // authored look, temporal passes and every other input stay on
            // their original layouts. Never draw twice to one attachment.
            const bool atlasPass=rayState && host && b.image && b.image==pool->atlas.image;
            if(atlasPass && rayActive) {
                bool bound=false;
                try { bound=configure(rayProgram,true,op,out,a,b); }
                catch(const std::exception&) { /* rebind software below */ }
                if(bound) {
                    glDrawArrays(GL_TRIANGLES,0,3);
                    ++rayDraws;
                    return;
                }
                disableQueries("draw-preflight");
                activateQueries(false);
            }
#endif
            require(configure(p,host,op,out,a,b),"Vulkan could not stage Shader Studio data");
            glDrawArrays(GL_TRIANGLES,0,3);
#ifdef CANE_VULKAN
            if(atlasPass) ++softwareDraws;
#endif
        };
        auto run=[&](Operation op,const Target& out,const Target& a) {
            // Bind the live lookup texture, with no extra copy or target.
            const bool lamps=op==Operation::Local || op==Operation::Light || op==Operation::Diffuse ||
                op==Operation::Specular || op==Operation::Coverage || op==Operation::LampShadowMask;
            issue(operations,op,out,a,lamps && block.pass[99].x>0.f ? pool->atlas : source);
        };
        // Compare both immutable pairs before scratch colour 0 is reused.
        // Match the exact render target of this one-shot camera snapshot.
        const Features flags(plan);
        const bool maskReady=availableAir && in.scene && !in.fixture && !in.room &&
            in.sky.copied && in.sky.target && in.sky.target==pool->skyZ.buffer;
        block.pass[96]=glm::vec4(maskReady?1.f:in.scene?-1.f:0.f,in.sky.clear);
        const bool sampleProof=maskReady && pool->layers && pool->layerColour &&
            g_gl.msaa==4 && in.output==g_gl.fboMsaa && pool->layerDepth==g_gl.rboDepthMsaa;
        const bool layersReady=maskReady && in.sky.layerRuns && in.sky.layers &&
            in.sky.layers==pool->layers && pool->skyMix.buffer && (g_gl.msaa<=1 || sampleProof);
        if(sampleProof) {
            // Native colour/depth were resolved before this pass. Resolve the
            // replay into scratch 1, then reuse the same 4x colour for a
            // read-only visibility pass. Never clear or resolve native depth.
            const Target ms{0,pool->layers,in.width,in.height};
            GLint read=0,func=0;
            GLfloat clear[4]{};
            glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING,&read);
            glGetIntegerv(GL_DEPTH_FUNC,&func);
            glGetFloatv(GL_COLOR_CLEAR_VALUE,clear);
            auto copyColour=[&](const Target& to) {
                glBindFramebuffer(GL_READ_FRAMEBUFFER,ms.buffer);
                glBindFramebuffer(GL_DRAW_FRAMEBUFFER,to.buffer);
                glClear(GL_COLOR_BUFFER_BIT);
                glBlitFramebuffer(0,0,in.width,in.height,0,0,in.width,in.height,GL_COLOR_BUFFER_BIT,GL_NEAREST);
                glBindFramebuffer(GL_READ_FRAMEBUFFER,GLuint(read));
            };
            // Configure before changing any depth state: an upload rejection
            // must leave the caller's state untouched.
            require(configure(operations,true,Operation::SkySamples,ms,source,source),
                    "Cannot stage multisample sky visibility");
            glClearColor(0,0,0,0);
            if(layersReady) copyColour(pool->colour[1]);
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER,ms.buffer);
            glClear(GL_COLOR_BUFFER_BIT);
            // The stock triangle has z=0 with GL_ZERO_TO_ONE on both backends.
            // RestoreState already disabled scissor, stencil and depth writes.
            glDepthFunc(GL_EQUAL);
            glEnable(GL_DEPTH_TEST);
            glDrawArrays(GL_TRIANGLES,0,3);
            glDisable(GL_DEPTH_TEST);
            glDepthFunc(GLenum(func));
            copyColour(pool->skyMix);
            glClearColor(clear[0],clear[1],clear[2],clear[3]);
        }
        const bool starsReady=layersReady && g_gl.msaa<=1 && (in.sky.starRuns || in.sky.rainDraws) &&
            in.sky.stars && in.sky.stars==pool->stars;
        block.pass[100].z=starsReady?1.f:0.f;
        block.pass[100].w=starsReady && in.sky.rainDraws ? 1.f:0.f;
        if(starsReady)
            issue(operations,Operation::SkyStars,pool->skyMix,pool->colour[0],pool->skyMask);
        block.pass[100].y=sampleProof?1.f:0.f;
        if(maskReady)
            issue(operations,Operation::SkyMask,pool->skyMask,starsReady?pool->skyMix:pool->colour[0],pool->skyZ);
        block.pass[100].y=0.f;
        if(layersReady)
            issue(operations,Operation::SkyTransmission,pool->skyMix,pool->colour[0],pool->colour[1]);
        const bool keyReady=block.pass[14].w>0.f && maskReady && flags.air && sceneReady && plan.has("world") &&
                            plan.param("airKey")>0.f && plan.param("airElevation")>0.f;
        block.pass[97]={keyReady ? plan.param("airKey"):0.f, plan.param("airPenumbra"),
                        waterEnabled() && studioLimits.water && plan.has("water") ? plan.param("waterGlints"):0.f,maskReady?1.f:0.f};
        const bool flareReady=block.pass[14].w>0.f && maskReady && flags.glare && plan.param("airElevation")>0.f;
        const bool rainReady=maskReady && flags.air && sceneReady && plan.has("world") && plan.param("airRain")>0.f;
        block.pass[98]={flareReady ? plan.param("airCorona")*plan.param("airSky"):0.f,plan.param("cloudRim"),
                        rainReady ? plan.param("airRain"):0.f,plan.param("airRainSpeed")};
        if(flareReady) issue(operations,Operation::Aperture,pool->solar,source,pool->skyMask);
        if(skyModule || waterModule || waterEnabled()) {
            const bool useSky=skyModule && maskReady && slyforge::shaderOptions.enabled && slyforge::shaderOptions.sky;
            const bool useWater=waterEnabled() && in.scene && !in.fixture && !in.room &&
                                (in.levelWater || canalHeight>0.f);
            block.pass[102]={imagePixels.sky?1.f:0.f,imagePixels.water?1.f:0.f,
                             useSky?1.f:0.f,useWater?1.f:0.f};
            const auto& mask=water::frame;
            const bool drawn=useWater && in.levelWater && mask.used;
            if(drawn) uploadWaterDepth(pool->waterDepth);
            block.pass[103]={drawn?1.f:0.f,float(mask.width),float(mask.height),float(g_gl.msaa)};
            issue(operations,Operation::SurfaceMasks,pool->masks,useSky?pool->skyMask:source,
                  drawn?pool->waterDepth:source);
        }
        auto traceKey=[&]() {
            issue(operations,Operation::KeyVisibility,pool->traces[0],source,pool->atlas);
        };
        // Only the explicit fixed-frame QA request performs a readback. A
        // normal run and the editor's light probe never stop to count pixels.
        if(coverageFrame>=0 && sequence==uint32_t(coverageFrame) && !measured) try {
            measured=true;
            const auto path="frame-"+std::to_string(sequence);
            const auto jsonPath=path+"-lights.json";
            // The input pair is already resolved. The diagnostic draw covers
            // every sample with the same packed bytes. FWriteScreenshot resolves
            // the colour target before reading on GL and Vulkan, just as it
            // does for a normal frame. Ultra uses 4x MSAA by default.
            require(!::slyforge::dev::activeShaderPass() && !fs::exists(jsonPath),
                    "Coverage needs an unused destination and no developer colour graph");
            auto row=diagnostics();
            row["width"]=in.width; row["height"]=in.height; row["frame"]=sequence;
            row["fixture"]=in.fixture!=nullptr;
            row["backend"]=vk?"vulkan":"opengl";
            row["msaa"]=g_gl.msaa;
            auto& masks=row["tileMasks"]=Json::array();
            for(auto& mask:block.grid.tiles) masks.push_back({mask.x,mask.y,mask.z,mask.w});
            struct Dither {
                bool was;
                Dither(bool vk): was(!vk && glIsEnabled(GL_DITHER)) { if(was) glDisable(GL_DITHER); }
                ~Dither(){if(was) glEnable(GL_DITHER);}
            } dither(vk);
            if(!in.fixture && !in.room && in.record>=0) {
                // Capture an immutable resolved pair in the same frame and
                // same view. Do not mix in HUD pixels, masks or other jobs.
                auto capture=[&](Operation op,const char* suffix,const Target* image=nullptr) {
                    const auto name=path+suffix;
                    run(op,output,image?*image:source);
                    require(!fs::exists(name) && g_gl.FWriteScreenshot(name),"Cannot write source frame");
                    std::ifstream file(name,std::ios::binary);
                    cane::Sha256 hash;
                    std::array<char,16384> bytes;
                    while(file.read(bytes.data(),bytes.size()) || file.gcount())
                        hash.update(bytes.data(),size_t(file.gcount()));
                    require(file.eof(),"Cannot read source frame");
                    return hash.hex();
                };
                auto matrix=[](const glm::mat4& m) {
                    auto entries=Json::array();
                    for(int i=0;i<4;i++) for(int j=0;j<4;j++) entries.push_back(m[i][j]);
                    return entries;
                };
                auto colours=Json::array();
                for(unsigned i=0;i<grid.stats.submitted;i++) {
                    const auto& c=block.grid.data[i*2+1];
                    colours.push_back({c.r,c.g,c.b,c.a});
                }
                if(row.contains("lampShadows"))
                    row["lampShadows"]["sha256"]=capture(Operation::LampShadowMask,"-lamp-shadows.png");
                row["capture"]={{"version",1},{"input","scene-pre-hud"},{"depth","reverse-z-rgb24-le"},
                    {"world",in.record},{"serial",in.world},{"eye",{in.camera.x,in.camera.y,in.camera.z}},
                    {"worldToClip",matrix(in.worldToClip)},{"clipToWorld",matrix(in.clipToWorld)},
                    {"colours",std::move(colours)},{"colourSha256",capture(Operation::Scene,"-colour.png")},
                    {"depthSha256",capture(Operation::DepthBytes,"-depth.png")}};
                if(waterEnabled())
                    row["drawnWater"]={{"enabled",block.pass[103].x>0.f},{"draws",water::frame.draws},
                                       {"width",water::frame.width},{"height",water::frame.height}};
                if(pool->masks.image)
                    row["surfaceMasks"]=capture(Operation::Copy,"-surfaces.png",&pool->masks);
                if(plan.has("atmosphere")) {
                    row["skyMask"]={{"enabled",maskReady},{"glare",flareReady},{"rain",rainReady},
                                    {"timeSeconds",in.frame.z},
                                    {"owners",in.sky.actors},{"draws",in.sky.draws},
                                    {"foreign",in.sky.foreign},{"clear",{
                                        in.sky.clear.x,in.sky.clear.y,in.sky.clear.z}}};
                    if(maskReady) {
                        row["skyMask"]["mask"]=capture(Operation::Copy,"-sky.png",&pool->skyMask);
                        row["skyMask"]["source"]=capture(Operation::Copy,"-sky-source.png",&pool->colour[0]);
                        if(sampleProof) {
                            row["skyMask"]["sampleTest"]="zero-z-4x";
                            if(!layersReady)
                                row["skyMask"]["samples"]=capture(Operation::Copy,"-sky-samples.png",&pool->skyMix);
                        }
                        if(layersReady) {
                            row["skyMask"]["layerRuns"]=in.sky.layerRuns;
                            row["skyMask"]["layerDraws"]=in.sky.layerDraws;
                            row["skyMask"]["layer"]=capture(Operation::Copy,"-sky-layer.png",&pool->colour[1]);
                            block.pass[100].x=-1.f;
                            row["skyMask"]["opacity"]=capture(Operation::SkyTransmission,"-sky-opacity.png",&pool->colour[1]);
                            row["skyMask"]["transmission"]=capture(Operation::SkyTransmission,"-sky-transmission.png",&pool->skyMix);
                            if(starsReady) {
                                row["skyMask"]["starRuns"]=in.sky.starRuns;
                                row["skyMask"]["starDraws"]=in.sky.starDraws;
                                block.pass[100].x=-2.f;
                                if(in.sky.rainDraws) {
                                    row["skyMask"]["rainDraws"]=in.sky.rainDraws;
                                    row["skyMask"]["rainReplay"]=capture(Operation::SkyTransmission,"-sky-rain.png",&pool->skyMix);
                                } else row["skyMask"]["stars"]=capture(Operation::SkyTransmission,"-sky-stars.png",&pool->skyMix);
                            }
                            block.pass[100].x=0.f;
                        }
                        if(flareReady) row["skyMask"]["aperture"]=capture(Operation::Copy,"-aperture.png",&pool->solar);
                        if(keyReady) {
                            traceKey();
                            row["skyMask"]["direct"]=capture(Operation::Copy,"-key-visibility.png",&pool->traces[0]);
                        }
                    }
                }
            }
            for(unsigned first=0;first<grid.stats.submitted;first+=24) {
                block.pass[3].w=float(first);
                run(Operation::Coverage,output,source);
                char suffix[32];
                std::snprintf(suffix,sizeof(suffix),"-coverage-%03u.png",first);
                require(!fs::exists(path+suffix) && g_gl.FWriteScreenshot(path+suffix),"Cannot save light diagnostics");
            }
            block.pass[3].w=0.f;
#ifdef CANE_VULKAN
            // The pinned masks precede the visible frame. Report submissions
            // up to this point only. Live diagnostics follow the final draw.
            if(rayState) row["rayQuery"]=queryDiagnostics();
#endif
            std::ofstream meta(jsonPath,std::ios::binary);
            require(bool(meta<<row.dump()<<'\n'),"Cannot save light metadata");
        } catch(const std::exception& e) {
            // Complete the visible pass, even when the diagnostics folder is
            // unavailable. Never let a diagnostic bitmask reach presentation.
            block.pass[3].w=block.pass[100].x=0.f;
            std::fprintf(stderr,"studio-v2: coverage failed: %.280s\n",e.what());
        }
        auto temporal=[&](Pair& slot,const Target& input,bool lighting) -> const Target& {
            // On reset bind the known current input. This also avoids sampling
            // an uninitialised Vulkan image if an implementation speculates.
            auto& u=block.pass;
            const auto artist=u[57];
            if(lighting) { u[57].z=plan.param("aaDenoise"); u[57].w=0.f; }
            const auto& m=objectMotion.packet.stats;
            const bool paired=!lighting && slot.valid && m.paired;
            u[58]={slot.valid?1.f:0.f,0.f,paired?1.f:0.f,paired && m.surfaceCells?1.f:0.f};
            const auto& past=slot.valid?slot.now():input;
            issue(operations,Operation::Reproject,slot.next(),input,past);
            // Debug colours must never become next frame's saved RGB.
            if(!lighting && (plan.debug=="motion" || plan.debug=="history")) {
                u[58].y=plan.debug=="motion"?1.f:2.f;
                issue(operations,Operation::Reproject,output,input,past);
            }
            if(!lighting) objectMotion.commit();
            u[58]=glm::vec4(0.f);
            u[57]=artist;
            return slot.accept();
        };
        auto& option=block.pass[19].x;
        auto& q=*pool;
        auto render=[&](){
            const auto& debug=plan.debug;
            if(in.fixture) {
                block.pass[9].x=float(linearPart);
                return run(Operation::Fixture,output,source);
            }
            if(debug=="scene") return run(Operation::Scene,output,source);
            if(debug=="depth") return run(Operation::Depth,output,source);
            if(debug=="normals") return run(Operation::Normals,output,source);
            if(debug=="tiles") return run(Operation::Tiles,output,source);
            if(debug=="lights") return run(Operation::Light,output,source);
            for(const auto& id:plan.passes) {
                if(id=="atmosphere" && keyReady && debug=="final") {
                    // Re-use the ray grid before the sky pass. Its diffuse and
                    // specular histories remain separate and unmodified.
                    traceKey();
                    const auto& relit=other();
                    issue(operations,Operation::DirectKey,relit,*current,q.traces[0]);
                    current=&relit;
                }
                const auto& next=other();
                if(id=="look") {
                    issue(look,Operation::Copy,next,q.masks.image?q.masks:source,
                          q.pictures.image?q.pictures:source);
                } else if(id=="lights") {
                    if(!plan.lights()) continue;
                    if(debug=="diffuse") return run(Operation::Diffuse,output,*current);
                    if(debug=="specular") return run(Operation::Specular,output,*current);
                    // An explicit call in the user's look consumes this term.
                    if(customIrradiance && plan.has("look")) continue;
                    run(Operation::Local,next,*current);
                } else if(id=="bloom") {
                    run(Operation::Threshold,q.full,*current);
                    if(debug=="threshold") return run(Operation::DisplayLinear,output,q.full);
                    run(Operation::Box,q.half[0],q.full);
                    run(Operation::Box,q.quarter[0],q.half[0]);
                    run(Operation::BlurX,q.half[1],q.half[0]);
                    run(Operation::BlurY,q.half[0],q.half[1]);
                    if(debug=="blur") return run(Operation::DisplayLinear,output,q.half[0]);
                    run(Operation::BlurX,q.quarter[1],q.quarter[0]);
                    run(Operation::BlurY,q.quarter[0],q.quarter[1]);
                    if(debug=="wide") return run(Operation::DisplayLinear,output,q.quarter[0]);
                    issue(operations,Operation::Combine,q.full,q.half[0],q.quarter[0]);
                    issue(operations,Operation::Composite,next,*current,q.full);
                } else if(id=="material") {
                    continue; // Already applied on authored frame geometry.
                } else if(id=="grade") {
                    if(q.cube.image) issue(operations,Operation::Grade,next,*current,q.cube);
                    else run(Operation::Grade,next,*current);
                } else if(id=="lens") {
                    run(Operation::Lens,next,*current);
                } else if(id=="adapt") {
                    option=debug=="meter"?1.f:0.f;
                    auto& m=q.adapted;
                    issue(operations,Operation::Adapt,m.next(),*current,m.valid?m.now():source);
                    issue(operations,Operation::Meter,option?output:next,*current,m.accept());
                    if(option) return;
                } else if(id=="occlusion") {
                    if(!flags.contact) continue;
                    option=debug=="aoFiltered"?1.f:debug=="aoRaw"?2.f:0.f;
                    if(!option && studioLimits.enabled && block.pass[46].z<=0.f) continue;
                    run(Operation::AOField,q.field,*current);
                    issue(operations,Operation::Ambient,option?output:next,*current,q.field);
                    if(option) return;
                } else if(id=="reflection") {
                    if(!flags.reflect) continue;
                    option=debug=="ssrSpecular"?1.f:debug=="ssrConfidence"?2.f:debug=="ssrDiffuse"?3.f:0.f;
                    // The BVH pass samples matching screen hits itself. Do not
                    // add a second reflection over those same surfaces.
                    if(!option && sceneReady) continue;
                    // The diffuse bounce is separate from the SSR slider.
                    if(!option && studioLimits.enabled && block.pass[47].y<=0.f && block.pass[48].z<=0.f) continue;
                    run(Operation::Hierarchy,q.hiz,*current);
                    issue(operations,Operation::Reflection,option?output:next,*current,q.hiz);
                    if(option) return;
                } else if(id=="water") {
                    if(!flags.screen) continue;
                    option=debug=="waterMask"?1.f:0.f;
                    if(option) return run(Operation::Water,output,*current);
                    if(!studioLimits.water || !waterEnabled()) continue;
                    if(!(block.pass[103].x>0.f || in.surface.w>0.f || block.pass[66].w>0.f || block.pass[67].w>0.f)) continue;
                    if(sceneReady && block.pass[65].x>0.f)
                        issue(operations,Operation::Water,next,*current,q.atlas);
                    else run(Operation::Water,next,*current);
                } else if(id=="atmosphere") {
                    if(!flags.air || !availableAir) continue;
                    option=debug=="airFog"?1.f:debug=="airClouds"?2.f:0.f;
                    block.pass[100].x=layersReady?1.f:0.f;
                    issue(operations,Operation::Sky,option?output:next,*current,
                          layersReady?q.skyMix:maskReady?q.skyMask:source);
                    block.pass[100].x=0.f;
                    if(option) return;
                    if(canAA && flags.persistent) {
                        current=&temporal(q.clouds,next,true);
                        continue;
                    }
                } else if(id=="world") {
                    if(!sceneReady) continue;
                    float& mode=block.pass[27].w;
                    mode=debug=="worldDiffuse"?1.f:debug=="worldSpecular"?2.f:
                         debug=="worldConfidence"?3.f:debug=="worldBudget"?4.f:0.f;
                    if(mode || in.room) return issue(operations,Operation::World,output,*current,q.atlas);
                    if(!canAA || !flags.persistent) {
                        issue(operations,Operation::World,q.traces[0],*current,q.atlas);
                        // Spatial denoising remains available with a native
                        // multisampled scene. Never reproject those samples.
                        if(!canAA && flags.persistent) {
                            block.pass[19].y=1.f; block.pass[19].z=0.f;
                            run(Operation::Smooth,q.traces[1],q.traces[0]);
                            block.pass[19].y=0.f; block.pass[19].z=1.f;
                            run(Operation::Smooth,q.traces[0],q.traces[1]);
                        }
                    } else {
                        auto indirect=[&](Pair& slot,float channel) -> const Target& {
                            mode=channel;
                            issue(operations,Operation::World,q.traces[0],*current,q.atlas);
                            block.pass[19].y=1.f; block.pass[19].z=0.f;
                            run(Operation::Smooth,q.traces[1],q.traces[0]);
                            block.pass[19].y=0.f; block.pass[19].z=1.f;
                            run(Operation::Smooth,q.filtered,q.traces[1]);
                            return temporal(slot,q.filtered,true);
                        };
                        const auto& d=indirect(q.diffuse,5.f);
                        const auto& s=indirect(q.specular,6.f);
                        issue(operations,Operation::WorldSum,q.traces[0],d,s);
                    }
                    issue(operations,Operation::Indirect,next,*current,q.traces[0]);
                } else if(id=="focus") {
                    if(!flags.screen) continue;
                    option=debug=="blurSize"?1.f:0.f;
                    run(Operation::Focus,option?output:next,*current);
                    if(option) return;
                } else if(id=="resolve") {
                    if(!canAA || flags.resolveMode==0) continue;
                    if(flags.resolveMode==3) {
                        current=&temporal(q.history,*current,false);
                        if(debug=="motion" || debug=="history") return;
                        continue;
                    }
                    option=debug=="edges"?1.f:0.f;
                    run(Operation::Edges,option?output:next,*current);
                    if(option) return;
                } else throw std::logic_error("Unknown render operation");
                current=&next;
            }
            // Display-space precipitation and camera optics should not
            // accumulate in the scene history or contaminate debug output.
            if(rainReady && debug=="final") {
                if(!flareReady) return issue(operations,Operation::RainFinal,output,*current,q.atlas);
                // Keep the precision of the last pass. In particular, do
                // not quantise the half-float temporal result to RGBA8 before
                // applying intensity. The old history slot has already been
                // consumed. Never call accept() on this scratch result.
                const auto& rain=current==&q.history.now() ? q.history.next() :
                                 current==&q.clouds.now() ? q.clouds.next() : other();
                issue(operations,Operation::Rain,rain,*current,q.atlas);
                current=&rain;
            }
            if(flareReady && debug=="final")
                return issue(operations,Operation::SolarGlare,output,*current,q.solar);
            run(Operation::Final,output,*current);
        };
        render();
        previousView=in.worldToClip;
#ifdef CANE_VULKAN
        // The F5 inspector needs a positive draw acknowledgement, even
        // when detailed (and larger) light telemetry was not requested.
        const unsigned route=(rayActive?1u:0u)|(rayDraws?2u:0u)|(softwareDraws?4u:0u);
        if(rayState && (lastRayState!=rayState || route!=lastRayRoute)) {
            std::printf("studio-v2: ray %s\n",queryDiagnostics().dump().c_str());
            std::fflush(stdout);
            lastRayState=rayState;
            lastRayRoute=route;
        }
#endif
        if(report && sequence%60==0) describe();
        ++sequence;
    }
};
} // namespace slyforge::packs
