#pragma once
// Explicit developer command, no disc or save requirement. Reads the three
// GLSL files, optional pipeline.json and a bounded fixture from the current
// folder. Exercise the same GL/VK code paths as an approved installed pack.
#include "shader_engine.h"
#include "render.h"
#include "shader_studio_motion_test.h"

namespace slyforge::packs {
inline int selfTest(const std::string& output) {
    std::string error;
    Effect effect;
    GLuint input{},framebuffer{};
    bool initialized=false,ok=false;
    try {
        require(output.ends_with(".png"),"--studio-selftest requires --out filename.png");
        const auto files=loadSources(".",true);
        const auto spec=Json::parse(read("studio-fixture.json",16384));
        const auto mode=spec.at("mode").get<std::string>();
        const bool image=mode=="quay",room=mode=="room";
        const bool motion=mode=="motion";
        require(image || room || motion || mode=="pools" || mode=="overlap","Unexpected fixture mode");
        const int w=image?1152:room?640:1024,h=image?648:room?360:576;
        const auto rows=spec.at("cases");
        require(rows.is_array() && !rows.empty() && rows.size()<=80,"Expected one to 80 fixture cases");
        require(image || !files.pipeline.empty(),"Light tests need a v2 pack");
        initialized=true;
        if(!g_gl.FInit(w,h,false,"Shader Studio",error)) throw std::runtime_error(error);
        require(g_gl.renderWidth==w && g_gl.renderHeight==h && g_gl.FboScene()==g_gl.fbo,
                "Unexpected size or samples; use native resolution and MSAA off");
        require(glGetError()==GL_NO_ERROR && !g_cShaderErrors,"Error during graphics initialization");
        std::printf("studio-test: %s %dx%d\n",reinterpret_cast<const char*>(glGetString(GL_RENDERER)),w,h);
        glDisable(GL_SCISSOR_TEST);
        glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
        glDepthMask(GL_TRUE);
        if(image) {
            // Fixed-size bottom-up RGBA8. Decoding images stays out of the host.
            const size_t size=size_t(w)*h*4;
            const auto buffer=read("studio.rgba",size);
            require(buffer.size()==size,"studio.rgba must be 1152x648x4 bytes");
            glActiveTexture(GL_TEXTURE0);
            glGenTextures(1,&input);
            glBindTexture(GL_TEXTURE_2D,input);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
            glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,w,h,0,GL_RGBA,GL_UNSIGNED_BYTE,buffer.data());
            glGenFramebuffers(1,&framebuffer);
            glBindFramebuffer(GL_READ_FRAMEBUFFER,framebuffer);
            glFramebufferTexture2D(GL_READ_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,input,0);
            require(glCheckFramebufferStatus(GL_READ_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE,"Invalid input image");
        }
        browser={};
        browser.library.stock.emplace("studio-look",files);
        browser.requested.id="studio-look";
        browser.refresh=true;
        effect.prepare();
        require(effect.program && browser.active=="studio-look","Cannot activate the shader");
        if(spec.value("rejectEdit",false)) {
            const auto accepted=effect.program;
            const auto graph=effect.studio.get();
            browser.library.stock.at("studio-look").fragment+="\nvec3 sfBad( {";
            browser.refresh=true;
            effect.prepare();
            require(!browser.message.empty() && effect.program==accepted && effect.studio.get()==graph &&
                    effect.running && *effect.running==files,"Failed edit replaced the current shader");
            browser.library.stock.at("studio-look")=files;
            browser.refresh=true;
            effect.prepare();
            require(browser.message.empty() && effect.program==accepted,"Restore did not reuse the good variant");
            std::puts("studio-test: failed edit and restore passed");
        }
        unsigned index=0;
        if(motion) motion_test::run(effect,rows,output);
        else for(const auto& row:rows) {
            const unsigned cap=row.value("capacity",64u), count=row.value("count",64u), omit=row.value("omit",0u);
            const float amount=row.value("strength",1.f);
            require(count<=128 && omit<=count && cap>0 && cap<=128 && std::isfinite(amount) &&
                    amount>=0.f && amount<=1.f,"Invalid fixture values");
            CAMERA cam{};
            const auto test=lightgrid::fixture(count,mode=="overlap",omit);
            cam.pos=test.eye;
            glBindFramebuffer(GL_FRAMEBUFFER,g_gl.FboScene());
            glClearColor(.25f,.5f,.75f,1.f);
            glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
            if(image) {
                glBindFramebuffer(GL_READ_FRAMEBUFFER,framebuffer);
                glBlitFramebuffer(0,0,w,h,0,0,w,h,GL_COLOR_BUFFER_BIT,GL_NEAREST);
                glBindFramebuffer(GL_READ_FRAMEBUFFER,g_gl.FboScene());
            }
            effect.strength=amount;
            if(effect.studio) effect.studio->linearPart=row.value("linearPart",0u);
            if(room) {
                require(effect.studio && StudioGraph::Features(effect.studio->plan).world,
                        "Room needs World lighting with Hybrid or Software tracing");
                effect.studio->room=row.at("room").get<int>();
                require(effect.studio->room>=1 && effect.studio->room<=5,"Room mode out of range");
            }
            // Each independent case starts with clean temporal data. Only a
            // sequence explicitly marked continuous retains its prior state.
            if(effect.studio && !row.value("continuous",false)) effect.studio->lastTime=-1.f;
            effect.draw(cam,float(index)/60.f,nullptr,1,(image || room)?nullptr:&test,cap);
            require(!room || effect.studio->sceneReady,"Room tree construction failed");
            require(!effect.warned && glGetError()==GL_NO_ERROR,"Shader draw failed");
            std::string file=index ? output.substr(0,output.size()-4)+"-"+std::to_string(index)+".png":output;
            require(g_gl.FWriteScreenshot(file),"Failed to write shader test image");
            require(glGetError()==GL_NO_ERROR,"Failed to read shader test image");
#ifdef CANE_VULKAN
            if(room && amount>0.f && effect.studio->rayState)
                std::printf("studio-test: ray %s\n",effect.studio->queryDiagnostics().dump().c_str());
#endif
            std::printf("studio-test: case=%u mode=%s lights=%u capacity=%u omitted=%u\n",
                        index,mode.c_str(),count,cap,omit);
            ++index;
            g_gl.Present();
            cane::gl::SwapBuffers(g_gl.window);
            glfwPollEvents();
        }
        ok=true;
    } catch(const std::exception& e) {
        std::fprintf(stderr,"studio-test: failed: %.512s\n",e.what());
    }
    effect.release();
    if(framebuffer) glDeleteFramebuffers(1,&framebuffer);
    if(input) glDeleteTextures(1,&input);
    if(initialized) g_gl.Terminate();
    if(ok) std::puts("studio-test: passed");
    return ok?0:1;
}
} // namespace slyforge::packs
