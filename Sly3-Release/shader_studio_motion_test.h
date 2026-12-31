#pragma once

// Disc-free --studio-selftest only. Draw the normal world path, not the
// camera-independent Operation::Fixture. Never included by a runtime header.
#include "shader_engine.h"
#include "render.h"
#include <limits>

namespace slyforge::packs::motion_test {

struct Scene {
    std::array<unsigned char,129> keys{}; // stable addresses, including disabled lights
    size_t previous{};
    const sly3::quality::Mode before=sly3::quality::requested;
    Scene() { ResetWorldLights(); }
    ~Scene() { ResetWorldLights(); sly3::quality::select(before); }

    void update(const Json& points) {
        require(points.is_array() && points.size()<=keys.size(),"Invalid motion source count");
        const glm::vec3 colours[]={{1.f,.375f,.125f},{.125f,1.f,.375f},{.25f,.25f,1.f},{.625f,1.f,1.f}};
        size_t i=0;
        for(const auto& src:points) {
            require(src.is_array() && src.size()==5,"Use [x,y,z,reach,power]");
            LIGHTREC lamp;
            lamp.kind=1;
            lamp.dirOrPos={src.at(0).get<float>(),src.at(1).get<float>(),src.at(2).get<float>()};
            for(int j=0;j<3;++j) require(std::abs(lamp.dirOrPos[j])<=5000.f,"Invalid test position");
            const auto& radius=src.at(3);
            // Text sentinels deliberately exercise the native record validator.
            const float r=radius=="nan"?std::numeric_limits<float>::quiet_NaN():
                          radius=="inf"?std::numeric_limits<float>::infinity():radius.get<float>();
            lamp.angularOffset=src.at(4).get<float>();
            require(lamp.angularOffset>0.f && lamp.angularOffset<=1.f,"Invalid test power");
            lamp.distanceScale=-1.f;
            lamp.distanceOffset=r;
            lamp.rgba=glm::vec4(colours[i%4],1.f);
            SetWorldLight(&keys[i],lamp,true);
            ++i;
        }
        for(;i<previous;++i) SetWorldLight(&keys[i],LIGHTREC{},false);
        previous=points.size();
    }
};

inline sly3::quality::Mode quality(unsigned level) {
    using sly3::quality::Mode;
    switch(level) {
        case 8: return Mode::Low;
        case 16: return Mode::Medium;
        case 32: return Mode::High;
        case 64: return Mode::Ultra;
        case 128: return Mode::Cinematic; // normal eligibility/fallback still applies
        default: throw std::runtime_error("Invalid motion quality");
    }
}

inline void run(Effect& effect,const Json& rows,const std::string& output) {
    require(effect.studio && effect.studio->plan.lights() && effect.studio->plan.debug=="lights" &&
            effect.studio->plan.points.empty(),"Motion needs a screen lights diagnostic without project lights");
    Scene scene;
    GLint maxSamples=0;
    glGetIntegerv(GL_MAX_SAMPLES,&maxSamples);
    if(!effect.studio->vk) glDisable(GL_DITHER);
    unsigned frame=0;
    for(const auto& row:rows) {
        require(row.is_object(),"Invalid motion case");
        const bool back=row.value("back",false),half=row.value("half",false);
        const int w=half?512:1024,h=half?288:576;
        const int samples=row.value("msaa",false)?(maxSamples>=4?4:maxSamples>=2?2:0):0;
        const float dx=row.value("pan",0.f);
        require(std::abs(dx)<=1000.f,"Invalid motion camera");
        if(row.contains("points")) scene.update(row.at("points"));
        sly3::quality::select(quality(row.value("capacity",64u)));
        if(w!=g_gl.renderWidth || h!=g_gl.renderHeight || samples!=g_gl.msaa) {
            g_gl.msaa=samples;
            g_gl.CreateFramebuffers(w,h);
        }
        glBindFramebuffer(GL_FRAMEBUFFER,g_gl.FboScene());
        require(g_gl.renderWidth==w && g_gl.renderHeight==h && g_gl.FboScene() &&
                bool(g_gl.fboMsaa)==(samples>1) &&
                glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,
                "Invalid motion framebuffer");
        glViewport(0,0,w,h);
        glClearColor(.25f,.5f,.75f,1.f);
        // Vertical FOV 90°, near 112.5, reversed depth .25: receiver 450 cm
        // away. Its footprint is 1600 x 900 cm, independent of resolution.
        glClearDepth(.25);
        glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
        CAMERA cam{};
        cam.pos={dx,0.f,450.f};
        cam.sNear=112.5f;
        cam.fovY=90.f;
        cam.fMat=true;
        const float sign=back?-1.f:1.f;
        cam.mat[0]={0.f,0.f,-sign};
        cam.mat[1]={-sign,0.f,0.f};
        cam.mat[2]={0.f,1.f,0.f};
        const auto look=effect.program;
        const auto ops=effect.studio?effect.studio->operations:0u;
        const std::string action=row.value("load",std::string{});
        if(!action.empty()) {
            require(action=="scene" || action=="off" || action=="lights","Invalid motion action");
            browser.requested.id=action=="off"?"":"studio-look";
            if(action!="off") {
                auto& text=browser.library.stock.at("studio-look").pipeline;
                auto doc=Json::parse(text);
                doc["debug"]=action;
                text=doc.dump();
            }
            browser.refresh=true; // same swap as a manual refresh, never persisted
            effect.prepare();
            require(browser.message.empty() && browser.active==browser.requested.id,"Motion reload failed");
        }
        const bool enabled=!browser.active.empty();
        require(enabled==bool(effect.program) && enabled==bool(effect.studio),"Motion toggle failed");
        effect.draw(cam,float(frame)/32.f,nullptr,1);
        require(!effect.warned && glGetError()==GL_NO_ERROR && !g_cShaderErrors,"Motion draw failed");
        Json info={{"index",frame},{"width",w},{"height",h},{"maxSamples",maxSamples},
                   {"msaa",samples},{"view","off"}};
        if(enabled) {
            auto& g=*effect.studio;
            require(g.sequence && (!look || (effect.program==look && g.operations==ops)),
                    "Missing motion draw or unexpected shader reload");
            info["view"]=g.plan.debug;
            info["grid"]=g.diagnostics();
            auto& powers=info["powers"]=Json::array();
            for(unsigned i=0;i<g.grid.stats.submitted;++i) powers.push_back(g.block.grid.data[i*2+1].w);
            auto& masks=info["masks"]=Json::array();
            for(const auto& m:g.block.grid.tiles) masks.push_back({m.x,m.y,m.z,m.w});
        }
        std::string file=frame?output.substr(0,output.size()-4)+"-"+std::to_string(frame)+".png":output;
        require(g_gl.FWriteScreenshot(file),"Motion capture failed");
        g_gl.Present();
        cane::gl::SwapBuffers(g_gl.window);
        glfwPollEvents();
        require(glGetError()==GL_NO_ERROR,"Motion resolve or presentation failed");
        std::printf("studio-motion: %s\n",info.dump().c_str());
        std::fflush(stdout);
        ++frame;
    }
}
} // namespace slyforge::packs::motion_test
