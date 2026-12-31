// Optional isolated OpenGL 3.3 fixture. Link as for test_shader_studio_bvh,
// plus GLAD and GLFW. Passing a directory writes raw bottom-up RGBA8 evidence.
#include "../../Sly3-Release/shader_studio_bvh_scene.h"
#include "../../Sly3-Release/shader_studio_bvh_glsl.h"
#include "../../Sly3-Release/shader_studio_glsl.h"
#include "../../Sly3-Release/shader_paths.h"
#define GLFW_INCLUDE_NONE
#include <glad/glad.h>
#include <GLFW/glfw3.h>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>

using namespace slyforge::packs;
using namespace slyforge::packs::bvh;
#define CHECK(x) do { if (!(x)) { \
    std::fprintf(stderr,"GL check failed on line %d: %s\n",__LINE__,#x); std::exit(1); } } while (0)
namespace {
constexpr int W=256,H=144;
using Image=std::vector<uint8_t>;

void shader(GLuint program, GLenum kind,const std::string& code) {
    auto handle=glCreateShader(kind);
    const char* text=code.c_str();
    glShaderSource(handle,1,&text,nullptr);
    glCompileShader(handle);
    GLint ok=0;
    glGetShaderiv(handle,GL_COMPILE_STATUS,&ok);
    if (!ok) {
        char log[4096]{};
        glGetShaderInfoLog(handle,sizeof(log),nullptr,log);
        std::fprintf(stderr,"%s\n",log);
        std::exit(1);
    }
    glAttachShader(program,handle);
    glDeleteShader(handle);
}

int sum(const Image& image,int channel,int x0=0,int x1=W) {
    int value=0;
    for (int y=0;y<H;++y)
        for (int x=x0;x<x1;++x) value+=image[(y*W+x)*4+channel];
    return value;
}
}
int main(int argc,char** argv) {
    CHECK(glfwInit());
    glfwWindowHint(GLFW_VISIBLE, GL_FALSE);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR,3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR,3);
    glfwWindowHint(GLFW_OPENGL_PROFILE,GLFW_OPENGL_CORE_PROFILE);
    auto* window=glfwCreateWindow(W,H,"BVH deterministic fixture",nullptr,nullptr);
    CHECK(window);
    glfwMakeContextCurrent(window);
    CHECK(gladLoadGLLoader((GLADloadproc)glfwGetProcAddress));
    std::printf("GL %s, %s\n",glGetString(GL_VERSION),glGetString(GL_RENDERER));
    const auto program=glCreateProgram();
    shader(program,GL_VERTEX_SHADER,R"(#version 330 core
out vec2 uv;
void main(){
    uv=vec2((gl_VertexID<<1)&2,gl_VertexID&2);
    gl_Position=vec4(uv*2.-1.,0.,1.);
})");
    const std::string header=R"(#version 330 core
in vec2 uv;
out vec4 colour;
uniform sampler2D caneB,caneA;
uniform vec4 canePassData[96];
uniform vec4 frameData,camera,surface,caneLightData[257];
uniform uvec4 caneLightTiles[144];
uniform mat4 clipToWorld;
#define pixel frameData.xy
vec3 sfSample(vec2 p){return texture(caneA,p).rgb;}
// Matched synthetic depth plate for the non-fixture operation.
float sfDepth(vec2 p){return 1./300.;}
vec3 sfWorld(vec2 p){return vec3((p.x-.5)*450.,300.,(p.y-.5)*252.);}
)";
    shader(program,GL_FRAGMENT_SHADER,header+pathsGLSL+studioLighting+bvh::glsl+
        "void main(){colour=vec4(caneWorld(uv),1.);}\n");
    glLinkProgram(program);
    GLint ok=0;
    glGetProgramiv(program,GL_LINK_STATUS,&ok);
    if (!ok) {
        char log[4096]{};
        glGetProgramInfoLog(program,sizeof(log),nullptr,log);
        std::fprintf(stderr,"%s\n",log);
        return 1;
    }
    glUseProgram(program);
    GLuint vao=0;
    glGenVertexArrays(1,&vao);
    glBindVertexArray(vao);
    GLuint tex[2]{},fb=0;
    glGenTextures(2,tex);
    glGenFramebuffers(1,&fb);
    glBindFramebuffer(GL_FRAMEBUFFER,fb);
    glBindTexture(GL_TEXTURE_2D,tex[0]);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,W,H,0,GL_RGBA,GL_UNSIGNED_BYTE,nullptr);
    glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,tex[0],0);
    CHECK(glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE);
    glViewport(0,0,W,H);
    glDisable(GL_DITHER);
    glBindTexture(GL_TEXTURE_2D,tex[1]);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,Width,Height,0,GL_RGBA,GL_UNSIGNED_BYTE,nullptr);
    glUniform1i(glGetUniformLocation(program,"caneB"),0);
    GLuint base=0;
    glGenTextures(1,&base);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D,base);
    const uint8_t neutral[]={168,168,168,255};
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,1,1,0,GL_RGBA,GL_UNSIGNED_BYTE,neutral);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
    glUniform1i(glGetUniformLocation(program,"caneA"),1);
    glActiveTexture(GL_TEXTURE0);
    glUniform4f(glGetUniformLocation(program,"frameData"),1.f/W,1.f/H,0.f,1.f);
    glm::mat4 vp(0);
    vp[0][0]=1.f/.75f; vp[2][1]=1.f/.42f; vp[3][2]=1.f; vp[1][3]=1.f;
    glUniform4fv(glGetUniformLocation(program,"canePassData[4]"),4,&vp[0][0]);
    const int location=glGetUniformLocation(program,"canePassData[20]");
    CHECK(location>=0);
    SceneCache cache;
    auto run=[&](int mode,int debug,float rough=.045f,int secondary=0) {
        CHECK(cache.room(mode));
        if (cache.atlas.changed) glTexSubImage2D(GL_TEXTURE_2D,0,0,0,Width,Height,GL_RGBA,GL_UNSIGNED_BYTE,
            cache.atlas.bytes.data());
        if (secondary) {
            // Trace the same world from the analytic depth plate, without
            // the room-specific output or special reflection mask.
            cache.atlas.params[1].z=0;
            cache.atlas.params[4].y=float(secondary-1);
            cache.atlas.params[7]=glm::vec4(.22f,.2f,rough,debug);
        }
        cache.atlas.params[7].z=rough;
        cache.atlas.params[7].w=float(debug);
        glUniform4fv(location,8,&cache.atlas.params[0][0]);
        glDrawArrays(GL_TRIANGLES,0,3);
        Image image(W*H*4);
        glReadPixels(0,0,W,H,GL_RGBA,GL_UNSIGNED_BYTE,image.data());
        CHECK(glGetError()==GL_NO_ERROR);
        std::printf("room=%d secondary=%d debug=%d roughness=%.3f R=%d/%d G=%d B=%d\n",mode,secondary,debug,rough,
            sum(image,0,0,W/2),sum(image,0,W/2,W),sum(image,1),sum(image,2));
        if (argc>1 && !secondary) {
            const std::string file=std::string(argv[1])+"/room-"+std::to_string(mode)+"-"+
                std::to_string(debug)+(rough>.5f ? "-rough":"")+".rgba";
            std::ofstream out(file,std::ios::binary);
            out.write(reinterpret_cast<const char*>(image.data()),image.size());
            CHECK(out.good());
        }
        return image;
    };
    const auto diffuse=run(1,1);
    CHECK(sum(diffuse,0)>sum(diffuse,1) && sum(diffuse,1)>sum(diffuse,2));
    CHECK(sum(diffuse,0,0,W/2)>sum(diffuse,0,W/2,W));
    const auto blocked=run(2,1), off=run(4,1);
    CHECK(blocked==off && sum(blocked,0)==0);
    const auto moved=run(5,1);
    CHECK(sum(moved,0,0,W/2)<sum(moved,0,W/2,W));
    const auto right=run(1,2), left=run(3,2);
    CHECK(sum(right,0,0,W/2)<sum(right,0,W/2,W) && sum(left,0,0,W/2)>sum(left,0,W/2,W));
    CHECK(run(1,2,.75f)!=right);
    CHECK(sum(run(1,4),0)==0);
    CHECK(run(1,1)==diffuse);
    for (int i=1;i<=5;++i) run(i,0);
    const auto linearDiffuse=run(1,5,.075f,2), linearSpecular=run(1,6,.075f,2);
    const auto combined=run(1,0,.075f,2);
    CHECK(sum(linearDiffuse,0)>0 && sum(linearSpecular,0)>0);
    for (size_t i=0;i<combined.size();++i) if ((i%4)!=3)
        CHECK(std::abs(int(combined[i])-std::min(255,linearDiffuse[i]+linearSpecular[i]))<=1);
    CHECK(run(1,6,.075f,1)==linearSpecular); // same behind-eye hit in hybrid
    CHECK(run(3,6,.075f,2)!=linearSpecular);
    CHECK(sum(run(1,4,.075f,2),0)==0);
    std::puts("OpenGL room, linear component sum, off-screen hybrid fallback and restoration PASS");
    glDeleteTextures(1,&base);
    glDeleteTextures(2,tex);
    glDeleteFramebuffers(1,&fb);
    glDeleteVertexArrays(1,&vao);
    glDeleteProgram(program);
    glfwDestroyWindow(window);
    glfwTerminate();
}
