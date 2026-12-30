#pragma once
#include "gl.h"
#include "shader_paths.h"
#include "shader_studio_glsl.h"
#include "shader_studio_colour.h"
#include "shader_studio_screen.h"
#include "shader_studio_bvh_glsl.h"
#include "shader_studio_air.h"
#include "shader_studio_water.h"
#include "shader_studio_weather.h"
#include "shader_studio_water_layers_glsl.h"
#include "shader_studio_temporal.h"
#include "shader_studio_coverage.h"
#include "shader_canal_glsl.h"
#include "../platform/shader_packs.h"
#include "../platform/shader_source.h"
#include "shader_studio_images.h"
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
#include <array>
#include <charconv>
#include <cstring>
#include <memory>
#include <optional>
#include <string_view>
#include <vector>

namespace slyforge::packs {
inline bool requestsCanal(const Sources& files, const Pipeline& pipeline) {
    auto hasHelper = [](const std::string& code) {
        return code.find("sfCanalWater") != std::string::npos ||
               code.find("sfCanalMask") != std::string::npos;
    };
    if (hasHelper(files.common) || hasHelper(files.fragment)) return true;
    if (pipeline.libraries)
        for (const auto& entry:*pipeline.libraries)
            if (hasHelper(entry.second)) return true;
    return false;
}
inline bool requestsCanal(const Sources& files) {
    return requestsCanal(files,files.pipeline.empty() ? Pipeline{} : parsePipeline(files.pipeline));
}

using ShaderFiles=std::array<std::string,12>;
struct Stages { std::string vs, fs; ShaderFiles files{}; };
// V1 surface packs use the same private mask as the native graph. Vulkan
// must use the extended descriptor layout, never the legacy lamp offsets.
inline bool requestsSurfaceMap(const Sources& files) {
    return files.pipeline.empty() && files.fragment.find("// SafeHouse: water-surfaces 1")!=std::string::npos
        && requestsCanal(files);
}
inline Stages prepare(const Sources& files, bool vk, bool operations=false, bool rayQuery=false,
                      const Pipeline* hostPlan=nullptr) {
    const bool extended = operations || !files.pipeline.empty();
    // The guest always compiles against the approved package. Only native
    // operations may specialize a graph using bounded pause-menu parameters.
    require(!hostPlan || (operations && !files.pipeline.empty()),"Unexpected host operation plan");
    const auto pipeline=hostPlan ? *hostPlan :
                        files.pipeline.empty() ? Pipeline{} : parsePipeline(files.pipeline);
    // The optional extension belongs exclusively to the built-in world pass.
    // Neither a pack's fragment source nor the legacy vertex ABI opts in.
    require(!rayQuery || (vk && operations && pipeline.has("world") &&
            (pipeline.technique=="software" || pipeline.technique=="hybrid")),
            "Inline queries require the Studio Vulkan world pass");
    const ImageFeatures images(files,pipeline);
    std::optional<bounded::Program> checked;
    if (!operations && pipeline.libraries)
        checked=bounded::prepare(files.vertex,files.common,files.fragment,pipeline);
    std::string version=vk?"#version 450\n":"#version 330 core\n";
    std::string vs=version + (vk?"layout(location=0) out vec2 vertexUV;\n#define SF_ID gl_VertexIndex\n":
        "out vec2 vertexUV;\n#define SF_ID gl_VertexID\n");
    // The checked path already emits private indices and numeric source IDs.
    // Return to ID 0 for generated host code, never a project library.
    if (checked) vs+=checked->prepared[1]+"\n#line 1 0\n";
    else vs+="#line 1 1\n"+(operations ? std::string(stockVertex) : source(files.vertex,"screen.vert",nullptr,extended));
    vs+=R"GLSL(
void main(){
    vec2 p=vec2((SF_ID<<1)&2,SF_ID&2);
    vertexUV=sfVertex(p);
    gl_Position=vec4(p*2.0-1.0,0.0,1.0);
}
)GLSL";
    if(rayQuery)
        version="#version 460\n#extension GL_EXT_ray_query : require\n#define CANE_VK_RAY_QUERY 1\n";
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
};
#define sceneTexture sampler2D(caneImages[colorIndex.x],caneSamplers[colorIndex.y])
#define depthTexture sampler2D(caneImages[depthIndex.x],caneSamplers[depthIndex.y])
)GLSL":R"GLSL(
in vec2 vertexUV;
out vec4 fragOutput;
uniform sampler2D sceneTexture, depthTexture;
uniform vec4 frameData;
uniform mat4 clipToWorld;
uniform vec4 camera, surface;
uniform vec4 caneLampData[17];
)GLSL");
    if (extended) {
        if(vk) fs.insert(fs.find("};"),studioBlockVk);
        else fs+=studioBlockGl;
        if(operations || images.any()) fs+=vk?extraInputsVk:extraInputsGl;
    }
    if(!extended && requestsSurfaceMap(files)) {
        if(vk) {
            fs.insert(fs.find("};"),studioBlockVk);
            fs+=extraInputsVk;
            fs+="\n#define caneWaterMap caneA\n#define caneWaterParams canePassData[103]\n";
        } else fs+="\nuniform sampler2D caneWaterMap;\nuniform vec4 caneWaterParams;\n";
        fs+="\n#define SF_WATER_SURFACES 1\n";
    }
    fs+=R"GLSL(
#define pixel frameData.xy
#define time frameData.z
// One header followed by eight pairs of world position/radius and peak RGB.
int sfLampCount(){return int(caneLampData[0].x);}
// Spare components of the existing lamp header. No extra sample or binding.
vec2 sfSceneWeather(){return caneLampData[0].zw;}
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
    if (!extended) fs+=R"GLSL(
// Additional taps run only for user-enabled filters. Preserve the source alpha
// and operate before the HUD, using the original frame for fine detail.
vec3 sfFinishingPass(vec3 rgb, vec3 base, vec2 uv) {
    // RGB helpers only return xyz. Keep header.yzw available for MSAA and weather.
    vec3 settings = vec3(caneLampData[2].w,caneLampData[4].w,caneLampData[6].w);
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
    if (!operations && requestsCanal(files,pipeline)) fs+=canalGLSL;
    // Only the host operation program can read the packed world atlas. The
    // guest's sfIrradiance helper keeps the original two-input contact path.
    if(operations && pipeline.lights() && pipeline.param("lightOcclusion")>0.f) {
        fs+="\n#define CANE_LAMP_MASK\n";
        if(pipeline.has("world") && (pipeline.technique=="software" || pipeline.technique=="hybrid"))
            fs+="#define CANE_LAMP_BVH\n";
    }
    if (extended) fs+=studioLighting;
    if(!operations && images.any()) fs+=imageHelpers;
    if(operations) {
        // Only host-owned code is concatenated. No user text or project name
        // is ever converted into a directive or appended to this program.
        auto add=[&](const char* flag,const char* text) {
            fs+="\n#define CANE_STUDIO_"; fs+=flag; fs+="\n"; fs+=text;
        };
        if(pipeline.has("grade") || pipeline.has("lens")) add("COLOUR",studioColour);
        if(pipeline.has("occlusion") || pipeline.has("reflection")) add("SCREEN",studioScreen);
        if(pipeline.has("atmosphere") || images.sky) add("AIR",studioAir);
        if(pipeline.has("water") || images.water) { fs+=canalGLSL; fs+=studioWaterLayersGLSL; fs+="\n#define CANE_HAS_CANAL\n"; }
        if(images.any() || pipeline.has("water")) fs+="\n#define CANE_STUDIO_IMAGES\n";
        if(pipeline.has("world")) add("WORLD",bvh::glsl);
        if(pipeline.has("water")) add("WATER",studioWater);
        if(pipeline.has("atmosphere")) add("WEATHER",studioWeather);
        if(pipeline.has("adapt") || pipeline.has("focus") || pipeline.has("resolve"))
            add("TEMPORAL",studioTemporal);
    }
    if (operations) return {vs,fs+studioCoverage+studioOperations};
    if (checked) {
        fs+=checked->prepared[2];
        fs+=checked->prepared[3];
        fs+="\n#line 1 0\n";
        fs+=studioLookMain;
        return {std::move(vs),std::move(fs),std::move(checked->files)};
    }
    fs+="\n#line 1 2\n";
    LoopSite fragmentLoop{};
    fs+=source(files.common,"common.glsl",&fragmentLoop,extended);
    fs+="\n#line 1 3\n";
    fs+=source(files.fragment,"post.frag",&fragmentLoop,extended);
    if(extended) return {vs,fs+studioLookMain};
    fs+=R"GLSL(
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

// Parse shaderc's "10:12:", GL's "ERROR: 10:12:" and "10(12) : error",
// and Mesa's "10:12(column):". A generated column need not match the editor.
inline std::runtime_error shaderDiagnostic(const char* log, bool fragment,
                                           const ShaderFiles& files={}, bool linking=false) {
    const auto text=std::string_view(log ? log : "Compilation failed").substr(0,4096);
    constexpr const char* names[]={"","screen.vert","common.glsl","post.frag"};
    auto number=[](std::string_view& row,unsigned& value) {
        const auto first=row.data();
        const auto result=std::from_chars(first,first+row.size(),value);
        if (result.ec!=std::errc{}) return false;
        row.remove_prefix(size_t(result.ptr-first));
        return true;
    };
    auto trim=[](std::string_view& row) {
        while (!row.empty() && (row.front()==' ' || row.front()=='\t')) row.remove_prefix(1);
    };
    std::string warning;
    for (auto rest=text; !rest.empty();) {
        const auto end=rest.find_first_of("\r\n");
        auto row=rest.substr(0,end);
        rest.remove_prefix(end==rest.npos ? rest.size() : end+1);
        trim(row);
        const auto original=row;
        for (std::string_view prefix:{"ERROR:","WARNING:","error:","warning:","Error:","Warning:"})
            if (row.starts_with(prefix)) { row.remove_prefix(prefix.size()); trim(row); break; }
        unsigned id=0,line=0;
        if (!number(row,id) || id==0 || id>=files.size() || row.empty()) continue;
        const auto separator=row.front();
        if (separator!=':' && separator!='(') continue;
        row.remove_prefix(1);
        if (!number(row,line) || !line || row.empty()) continue;
        if (separator=='(' ? row.front()!=')' : row.front()!=':' && row.front()!='(') continue;
        std::string_view name=id<std::size(names) ? std::string_view(names[id]) : std::string_view(files[id]);
        if (name.empty()) continue;
        auto detail=std::string(name)+":"+std::to_string(line)+": "+std::string(original.substr(0,768));
        if (original.find("warning")==original.npos && original.find("WARNING")==original.npos &&
            original.find("Warning")==original.npos)
            return std::runtime_error(detail);
        if (warning.empty()) warning=std::move(detail);
    }
    if (!warning.empty()) return std::runtime_error(warning);
    const char* stage=linking ? "Shader link: " : fragment ? "common.glsl (2), post.frag (3): " : "screen.vert (1): ";
    return std::runtime_error(std::string(stage)+std::string(text.substr(0,768)));
}

#if defined(CANE_VULKAN) && (defined(_WIN32) || defined(SLY3_ANDROID_SHADERC))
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
    std::vector<uint32_t> build(const std::string& code, int kind, const ShaderFiles& files={},
                                bool rayQuery=false) {
        require(!rayQuery,"Inline queries unavailable on this device");
        auto compiler=own(shaderc_compiler_initialize(),shaderc_compiler_release);
        auto options=own(shaderc_compile_options_initialize(),shaderc_compile_options_release);
        shaderc_compile_options_set_target_env(options.get(),shaderc_target_env_vulkan,shaderc_env_version_vulkan_1_1);
        auto result=own(shaderc_compile_into_spv(compiler.get(),code.data(),code.size(),
            kind?shaderc_fragment_shader:shaderc_vertex_shader,kind?"post.frag":"screen.vert","main",options.get()),
            shaderc_result_release);
        if(shaderc_result_get_compilation_status(result.get())!=shaderc_compilation_status_success)
            throw shaderDiagnostic(shaderc_result_get_error_message(result.get()),kind!=0,files);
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
    std::vector<uint32_t> build(const std::string& code, int kind, const ShaderFiles& files={},
                                bool rayQuery=false) {
        auto init=api<void*(*)()>("shaderc_compiler_initialize");
        auto release=api<void(*)(void*)>("shaderc_compiler_release");
        auto compile=api<void*(*)(void*,const char*,size_t,int,const char*,const char*,void*)>("shaderc_compile_into_spv");
        auto status=api<int(*)(void*)>("shaderc_result_get_compilation_status");
        auto error=api<const char*(*)(void*)>("shaderc_result_get_error_message");
        auto length=api<size_t(*)(void*)>("shaderc_result_get_length");
        auto bytes=api<const char*(*)(void*)>("shaderc_result_get_bytes");
        auto freeResult=api<void(*)(void*)>("shaderc_result_release");
        // Resolve these optional entry points only for the second fragment
        // module. An older shaderc must still serve the software graph.
        auto initOptions=rayQuery?api<void*(*)()>("shaderc_compile_options_initialize"):nullptr;
        auto freeOptions=rayQuery?api<void(*)(void*)>("shaderc_compile_options_release"):nullptr;
        std::unique_ptr<void,decltype(freeOptions)> options(initOptions?initOptions():nullptr,freeOptions);
        if(rayQuery) {
            require(options.get(),"Shader compiler options unavailable");
            auto target=api<void(*)(void*,int,uint32_t)>("shaderc_compile_options_set_target_env");
            auto spirv=api<void(*)(void*,int)>("shaderc_compile_options_set_target_spirv");
            target(options.get(),0,(1u<<22)|(2u<<12)); // shaderc_target_env_vulkan, Vulkan 1.2
            spirv(options.get(),0x010500);              // shaderc_spirv_version_1_5
        }
        auto c=init();
        require(c,"Shader compiler unavailable");
        auto ptr=compile(c,code.data(),code.size(),kind,kind?"post.frag":"screen.vert","main",options.get());
        release(c);
        std::unique_ptr<void,decltype(freeResult)> result(ptr,freeResult);
        require(ptr,"Compilation failed");
        if(status(ptr)) throw shaderDiagnostic(error(ptr),kind!=0,files);
        auto data=spirvWords(bytes(ptr),length(ptr));
        if(rayQuery) require(data.size()>=5 && data[0]==0x07230203u && data[1]==0x00010500u,
                            "Invalid ray query SPIR-V header");
        return data;
    }
};
#endif
inline void validateProgram(const Sources& files) {
    (void)parsePipeline(files.pipeline);
    Compiler compiler;
    for(bool operations:{false,true}) {
        auto code=prepare(files,true,operations);
        (void)compiler.build(code.vs,0,code.files);
        (void)compiler.build(code.fs,1,code.files);
    }
}
#endif
inline GLuint compile(const Sources& files, bool vk, bool operations=false, bool rayQuery=false,
                      const Pipeline* hostPlan=nullptr) {
    auto code=prepare(files,vk,operations,rayQuery,hostPlan);
    if(vk) {
#if defined(CANE_VULKAN) && (defined(_WIN32) || defined(SLY3_ANDROID_SHADERC))
        static Compiler compiler;
        auto vs=compiler.build(code.vs,0,code.files);
        auto fs=compiler.build(code.fs,1,code.files,rayQuery);
        auto create=rayQuery?CaneVk::CreatePostEffectV2Ray:
                    operations || !files.pipeline.empty() || requestsSurfaceMap(files)?CaneVk::CreatePostEffectV2:CaneVk::CreatePostEffect;
        auto p=create(vs.data(),vs.size()*4,fs.data(),fs.size()*4);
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
            if(!ok) throw shaderDiagnostic(log,type==GL_FRAGMENT_SHADER,code.files);
        };
        stage(GL_VERTEX_SHADER,code.vs);
        stage(GL_FRAGMENT_SHADER,code.fs);
        glLinkProgram(p);
        glGetProgramiv(p,GL_LINK_STATUS,&ok);
        if(!ok) {
            glGetProgramInfoLog(p,sizeof(log),nullptr,log);
            throw shaderDiagnostic(log,true,code.files,true);
        }
        return p;
    } catch(...) { glDeleteProgram(p); throw; }
}
}
