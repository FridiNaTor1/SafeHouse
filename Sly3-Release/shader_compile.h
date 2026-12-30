#pragma once
#include "gl.h"
#include "shader_paths.h"
#include "shader_canal_glsl.h"
#include "../platform/shader_packs.h"
#include "../platform/shader_source.h"
#ifdef __ANDROID__
#include "gles_sly2.h"
#endif
#ifdef CANE_VULKAN
#include "../platform/vulkan/gl_vulkan.h"
#ifdef SLY3_ANDROID_SHADERC
#include <shaderc/shaderc.h>
#endif
#endif
#include <algorithm>
#include <cstring>
#include <memory>
#include <string_view>

namespace slyforge::packs {
inline bool requestsCanal(const Sources& files) {
    auto hasHelper = [](const std::string& code) {
        return code.find("sfCanalWater") != std::string::npos ||
               code.find("sfCanalMask") != std::string::npos;
    };
    return hasHelper(files.common) || hasHelper(files.fragment);
}

// Existing profiles keep the channel-only ABI and behaviour. Surface maps
// are requested by an explicit first-party comment in the optional fragment.
inline bool requestsSurfaceMap(const Sources& files) {
    return requestsCanal(files) && files.fragment.find("// SafeHouse: water-surfaces 1") != std::string::npos;
}

struct Stages { std::string vs, fs; };
inline Stages prepare(const Sources& files, bool vk) {
    std::string version=vk?"#version 450\n":"#version 330 core\n";
    std::string vs=version + (vk?"layout(location=0) out vec2 vertexUV;\n#define SF_ID gl_VertexIndex\n":
        "out vec2 vertexUV;\n#define SF_ID gl_VertexID\n");
    vs+="#line 1 1\n"+source(files.vertex,"screen.vert")+R"GLSL(
void main(){
    vec2 p=vec2((SF_ID<<1)&2,SF_ID&2);
    vertexUV=sfVertex(p);
    gl_Position=vec4(p*2.0-1.0,0.0,1.0);
}
)GLSL";
    std::string fs=version+(vk?R"GLSL(
#extension GL_EXT_nonuniform_qualifier : require
layout(location=0) in vec2 vertexUV;
layout(location=0) out vec4 fragOutput;
layout(set=0,binding=0) uniform texture2D caneImages[];
layout(set=0,binding=1) uniform sampler caneSamplers[];
layout(set=2,binding=0,std140) uniform Frame {
    layout(offset=0) uvec2 colorIndex;
    layout(offset=8) uvec2 depthIndex;
    layout(offset=16) vec4 frameData;
    layout(offset=32) mat4 clipToWorld;
    layout(offset=96) vec4 camera;
    layout(offset=112) vec4 surface;
    layout(offset=128) vec4 caneLampData[17];
    layout(offset=400) uvec2 caneWaterIndex;
    layout(offset=416) vec4 caneWaterParams;
};
#define sceneTexture sampler2D(caneImages[colorIndex.x],caneSamplers[colorIndex.y])
#define caneWaterMap sampler2D(caneImages[caneWaterIndex.x],caneSamplers[caneWaterIndex.y])
#define depthTexture sampler2D(caneImages[depthIndex.x],caneSamplers[depthIndex.y])
)GLSL":R"GLSL(
in vec2 vertexUV;
out vec4 fragOutput;
uniform sampler2D sceneTexture, depthTexture;
uniform vec4 frameData;
uniform mat4 clipToWorld;
uniform vec4 camera, surface;
uniform vec4 caneLampData[17];
uniform sampler2D caneWaterMap;
uniform vec4 caneWaterParams;
)GLSL");
    fs+=R"GLSL(
#define pixel frameData.xy
#define time frameData.z
// Header (count, saturation delta, sharpness, glow), then eight position/radius and RGB pairs.
int sfLampCount(){return int(caneLampData[0].x);}
vec4 sfLampPos(int i){
    if(i<0 || i>=sfLampCount()) return vec4(0.0);
    return caneLampData[1+2*i];
}
vec3 sfLampColor(int i){
    if(i<0 || i>=sfLampCount()) return vec3(0.0);
    return caneLampData[2+2*i].xyz;
}
vec3 sfSample(vec2 p){return texture(sceneTexture,clamp(p,pixel*0.5,1.0-pixel*0.5)).rgb;}
float sfDepth(vec2 p){return texture(depthTexture,clamp(p,pixel*0.5,1.0-pixel*0.5)).r;}
vec3 sfWorld(vec2 uv) {
    vec4 h=clipToWorld*vec4(uv*2.0-1.0,max(sfDepth(uv),1e-8),1.0);
    return h.xyz/max(h.w,1e-12);
}
)GLSL";
    fs+=R"GLSL(
// Additional taps run only for user-enabled filters. Preserve the source alpha
// and operate before the HUD, using the original frame for fine detail.
vec3 sfFinishingPass(vec3 rgb, vec3 base, vec2 uv) {
    vec3 settings = caneLampData[0].yzw;
    if (settings.y > 0.0) {
        vec2 stepX = vec2(pixel.x,0.0), stepY = vec2(0.0,pixel.y);
        vec3 blur = 0.25*(sfSample(uv-stepX)+sfSample(uv+stepX)+sfSample(uv-stepY)+sfSample(uv+stepY));
        rgb += clamp(base-blur,vec3(-0.09),vec3(0.09))*settings.y;
    }
    const vec3 luma = vec3(0.2126,0.7152,0.0722);
    if (settings.z > 0.0) {
        vec3 glow=vec3(0.0);
        // Two rings at constant screen height. A soft knee keeps dark details dark.
        vec2 radius=max(pixel,vec2(pixel.x/pixel.y,1.0)/360.0);
        for(int i=0;i<8;i++){
            vec2 dir=vec2((i&1)==0?-1.0:1.0,(i&2)==0?-1.0:1.0);
            vec2 d=i<4?dir:vec2(dir.x+dir.y,dir.x-dir.y)*1.5;
            vec3 c=sfSample(uv+radius*d);
            glow+=c*smoothstep(0.58,0.97,dot(c,luma));
        }
        rgb+=glow*(settings.z*0.075)*(1.0-clamp(rgb,0.0,1.0));
    }
    if (settings.x != 0.0) rgb += settings.x*(rgb-vec3(dot(rgb,luma)));
    return rgb;
}
)GLSL";
    fs+=pathsGLSL;
    if (requestsSurfaceMap(files)) fs+="#define SF_WATER_SURFACES 1\n";
    if (requestsCanal(files)) fs+=canalGLSL;
    fs+="\n#line 1 2\n";
    bool fragmentLoop=false;
    fs+=source(files.common,"common.glsl",&fragmentLoop);
    fs+="\n#line 1 3\n";
    fs+=source(files.fragment,"post.frag",&fragmentLoop)+R"GLSL(
void main(){
    vec4 initial=texture(sceneTexture,vertexUV);
    vec3 rgb=sfPathLighting(vertexUV,sfShade(initial.rgb,vertexUV));
    rgb=sfFinishingPass(rgb,initial.rgb,vertexUV);
    if(any(isnan(rgb))||any(isinf(rgb)))rgb=initial.rgb;
    fragOutput=vec4(mix(initial.rgb,clamp(rgb,0.0,1.0),frameData.w),initial.a);
}
)GLSL";
    return {vs,fs};
}

// GLSL uses numeric source IDs. Preserve the driver's text and identify the
// source file for both "ERROR: 3:12: ..." and "3(12) : error ..." formats.
inline std::runtime_error shaderDiagnostic(const char* log, bool fragment) {
    std::string_view text=log ? log : "Compilation failed";
    text=text.substr(0,768);
    constexpr const char* names[]={"","screen.vert","common.glsl","post.frag"};
    const auto at=text.find_first_of("0123456789");
    if (at!=text.npos && at+2<text.size() && text[at]>='1' && text[at]<='3' &&
        (text[at+1]==':' || text[at+1]=='(') && text[at+2]>='0' && text[at+2]<='9') {
        auto line=text.substr(at+2);
        return std::runtime_error(std::string(names[text[at]-'0'])+":"+
            std::string(line.substr(0,line.find_first_not_of("0123456789")))+": "+std::string(text));
    }
    return std::runtime_error(std::string(fragment?"common.glsl (2), post.frag (3): ":"screen.vert (1): ")+std::string(text));
}

#ifdef CANE_VULKAN
inline std::vector<uint32_t> spirvWords(const char* bytes, size_t n) {
    require(bytes && n>=20 && n<=1048576 && !(n%4),"Invalid SPIR-V size");
    std::vector<uint32_t> data(n/4);
    std::memcpy(data.data(),bytes,n);
    require(data.front()==0x07230203u,"Invalid SPIR-V header");
    return data;
}

#if defined(SLY3_ANDROID_SHADERC)
// The APK links the NDK's C API. Compile only the stages assembled by prepare():
// no include resolver, external executables, mod libraries or prebuilt SPIR-V.
struct Compiler {
    template<class T> static auto own(T* handle, void (*release)(T*)) {
        require(handle!=nullptr,"Shader compiler unavailable");
        return std::unique_ptr<T,decltype(release)>(handle,release);
    }
    std::vector<uint32_t> build(const std::string& code, int kind) {
        auto compiler=own(shaderc_compiler_initialize(),shaderc_compiler_release);
        auto options=own(shaderc_compile_options_initialize(),shaderc_compile_options_release);
        shaderc_compile_options_set_target_env(options.get(),shaderc_target_env_vulkan,shaderc_env_version_vulkan_1_1);
        auto result=own(shaderc_compile_into_spv(compiler.get(),code.data(),code.size(),
            kind?shaderc_fragment_shader:shaderc_vertex_shader,kind?"post.frag":"screen.vert","main",options.get()),
            shaderc_result_release);
        if(shaderc_result_get_compilation_status(result.get())!=shaderc_compilation_status_success)
            throw shaderDiagnostic(shaderc_result_get_error_message(result.get()),kind!=0);
        return spirvWords(shaderc_result_get_bytes(result.get()),shaderc_result_get_length(result.get()));
    }
};
#elif defined(_WIN32)
// Resolve the shaderc C API next to the executable only, never from a mod directory.
struct Compiler {
    HMODULE dll{};
    Compiler() {
        wchar_t file[32768];
        DWORD n=GetModuleFileNameW(nullptr,file,DWORD(std::size(file)));
        if (!n || n>=std::size(file)) return;
        auto path=fs::path(file).parent_path()/"shaderc_shared.dll";
        if (plain(path,false)) dll=LoadLibraryExW(path.c_str(),nullptr,
            LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
    }
    ~Compiler(){ if(dll) FreeLibrary(dll); }
    template<class T> T api(const char* key) {
        require(dll,"Vulkan needs shaderc_shared.dll in bin");
        auto fn=GetProcAddress(dll,key);
        require(fn,"Incompatible shaderc_shared.dll");
        return reinterpret_cast<T>(fn);
    }
    std::vector<uint32_t> build(const std::string& code, int kind) {
        auto init=api<void*(*)()>("shaderc_compiler_initialize");
        auto release=api<void(*)(void*)>("shaderc_compiler_release");
        auto compile=api<void*(*)(void*,const char*,size_t,int,const char*,const char*,void*)>("shaderc_compile_into_spv");
        auto status=api<int(*)(void*)>("shaderc_result_get_compilation_status");
        auto error=api<const char*(*)(void*)>("shaderc_result_get_error_message");
        auto length=api<size_t(*)(void*)>("shaderc_result_get_length");
        auto bytes=api<const char*(*)(void*)>("shaderc_result_get_bytes");
        auto freeResult=api<void(*)(void*)>("shaderc_result_release");
        auto c=init();
        require(c,"Shader compiler unavailable");
        auto ptr=compile(c,code.data(),code.size(),kind,kind?"post.frag":"screen.vert","main",nullptr);
        release(c);
        std::unique_ptr<void,decltype(freeResult)> result(ptr,freeResult);
        require(ptr,"Compilation failed");
        if(status(ptr)) throw shaderDiagnostic(error(ptr),kind!=0);
        return spirvWords(bytes(ptr),length(ptr));
    }
};
#endif
#endif
inline GLuint compile(const Sources& files, bool vk) {
    auto code=prepare(files,vk);
    if(vk) {
#if defined(CANE_VULKAN) && (defined(_WIN32) || defined(SLY3_ANDROID_SHADERC))
        static Compiler compiler;
        auto vs=compiler.build(code.vs,0);
        auto fs=compiler.build(code.fs,1);
        auto p=CaneVk::CreatePostEffect(vs.data(),vs.size()*4,fs.data(),fs.size()*4);
        require(p,"Vulkan shader module rejected");
        return p;
#else
        throw std::runtime_error("Vulkan shader compiler unavailable");
#endif
    }
#ifdef __ANDROID__
    code.vs=cane::gles::TranslateShader(code.vs);
    code.fs=cane::gles::TranslateShader(code.fs);
#endif
    GLuint p=glCreateProgram();
    require(p,"Could not create GL program");
    try {
        GLchar log[1024]{};
        GLint ok=0;
        auto stage=[&](GLenum type,const std::string& s) {
            GLuint o=glCreateShader(type);
            require(o,"Could not create GL shader");
            auto text=s.c_str();
            glShaderSource(o,1,&text,nullptr);
            glCompileShader(o);
            glGetShaderiv(o,GL_COMPILE_STATUS,&ok);
            if(ok) glAttachShader(p,o);
            else glGetShaderInfoLog(o,sizeof(log),nullptr,log);
            glDeleteShader(o);
            if(!ok) throw shaderDiagnostic(log,type==GL_FRAGMENT_SHADER);
        };
        stage(GL_VERTEX_SHADER,code.vs);
        stage(GL_FRAGMENT_SHADER,code.fs);
        glLinkProgram(p);
        glGetProgramiv(p,GL_LINK_STATUS,&ok);
        if(!ok) {
            glGetProgramInfoLog(p,sizeof(log),nullptr,log);
            throw std::runtime_error(log);
        }
        return p;
    } catch(...) { glDeleteProgram(p); throw; }
}
}
