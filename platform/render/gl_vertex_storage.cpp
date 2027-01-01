// The vertex stage's storage buffers as texture buffers where the driver allows too few: see gl_vertex_storage.h.
#include "gl_vertex_storage.h"

#if defined(__SWITCH__) || defined(__APPLE__)
// (the Switch's deko3d and Apple's Metal layer: the programs are built ahead / translated with their buffers as they
// are; no driver limit to fit)
namespace cane::gl::vtxstore {
bool Init(int, unsigned) { return false; }
bool Active() { return false; }
void Reset() {}
const char* Define() { return ""; }
size_t OffsetAlignment() { return 1; }
}  // namespace cane::gl::vtxstore
#else
#include <glad/glad.h>

#include <GLFW/glfw3.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>

#include "../gl_context.h"

namespace cane::gl::vtxstore {
namespace {
constexpr GLenum kTextureBuffer = 0x8C2A;          // GL_TEXTURE_BUFFER
constexpr GLenum kRgba32ui = 0x8D70;               // GL_RGBA32UI
constexpr GLenum kTexBufferOffsetAlign = 0x919F;   // GL_TEXTURE_BUFFER_OFFSET_ALIGNMENT
constexpr GLenum kMaxTexBufferSize = 0x8C2B;       // GL_MAX_TEXTURE_BUFFER_SIZE
constexpr GLenum kMaxVertexTexUnits = 0x8B4C;      // GL_MAX_VERTEX_TEXTURE_IMAGE_UNITS
constexpr GLenum kMaxCombinedTexUnits = 0x8B4D;    // GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS
constexpr GLenum kMaxVertexSsbo = 0x90D6;          // GL_MAX_VERTEX_SHADER_STORAGE_BLOCKS
constexpr GLenum kMaxCombinedSsbo = 0x90DC;        // GL_MAX_COMBINED_SHADER_STORAGE_BLOCKS
constexpr GLenum kMaxSsboBindings = 0x90DD;        // GL_MAX_SHADER_STORAGE_BUFFER_BINDINGS
constexpr GLenum kSsbo = 0x90D2;                   // GL_SHADER_STORAGE_BUFFER
constexpr int kMaxMirrors = 16;

using PFNTEXBUFFER = void(APIENTRYP)(GLenum, GLenum, GLuint);
using PFNTEXBUFFERRANGE = void(APIENTRYP)(GLenum, GLenum, GLuint, GLintptr, GLsizeiptr);
using PFNBINDBUFFERBASE = void(APIENTRYP)(GLenum, GLuint, GLuint);
using PFNBINDBUFFERRANGE = void(APIENTRYP)(GLenum, GLuint, GLuint, GLintptr, GLsizeiptr);

bool s_active = false;
unsigned s_mask = 0;
GLint s_maxBindings = 0;     // (bindings at or past it exist only as mirrors: the storage bind is skipped)
GLint s_maxTexels = 0;
GLint s_align = 1;
GLuint s_atex[kMaxMirrors] = {};
PFNTEXBUFFER s_texBuffer = nullptr;
PFNTEXBUFFERRANGE s_texBufferRange = nullptr;
PFNBINDBUFFERBASE s_bindBase = nullptr;
PFNBINDBUFFERRANGE s_bindRange = nullptr;
bool s_warnedSize = false;

void* Lookup(const char* name)
{
    if (void* p = reinterpret_cast<void*>(cane::gl::ProcAddress(name))) return p;
    return nullptr;
}

// binding's mirror: the buffer's words from offset (size bytes; 0: the whole buffer) on unit kUnitBase + binding
void Mirror(GLuint binding, GLuint buffer, GLintptr offset, GLsizeiptr size)
{
    GLint unitPrev = GL_TEXTURE0;
    glGetIntegerv(GL_ACTIVE_TEXTURE, &unitPrev);
    glActiveTexture(GLenum(GL_TEXTURE0 + kUnitBase + int(binding)));
    if (!s_atex[binding]) glGenTextures(1, &s_atex[binding]);
    glBindTexture(kTextureBuffer, s_atex[binding]);
    if (!buffer) s_texBuffer(kTextureBuffer, kRgba32ui, 0);
    else if (size <= 0) s_texBuffer(kTextureBuffer, kRgba32ui, buffer);
    else
    {
        // (whole texels only: the games' ranges are multiples of 16 bytes, render.cpp / agl_frame.cpp)
        GLsizeiptr texels = std::max<GLsizeiptr>(size / kTexelBytes, 1);
        if (s_maxTexels > 0 && texels > s_maxTexels)
        {
            if (!s_warnedSize)
                std::printf("OpenGL: storage binding %u is %lld texels, the driver's texture buffers hold %d: the rest unread\n",
                            binding, static_cast<long long>(texels), s_maxTexels);
            s_warnedSize = true;
            texels = s_maxTexels;
        }
        s_texBufferRange(kTextureBuffer, kRgba32ui, buffer, offset, texels * kTexelBytes);
    }
    glActiveTexture(GLenum(unitPrev));
}

bool Mirrored(GLenum target, GLuint index) { return target == kSsbo && index < kMaxMirrors && (s_mask >> index & 1u); }

void APIENTRY BindBufferBaseShim(GLenum target, GLuint index, GLuint buffer)
{
    if (Mirrored(target, index))
    {
        Mirror(index, buffer, 0, 0);
        if (GLint(index) >= s_maxBindings) return;
    }
    s_bindBase(target, index, buffer);
}

void APIENTRY BindBufferRangeShim(GLenum target, GLuint index, GLuint buffer, GLintptr offset, GLsizeiptr size)
{
    if (Mirrored(target, index))
    {
        Mirror(index, buffer, offset, size);
        if (GLint(index) >= s_maxBindings) return;
    }
    s_bindRange(target, index, buffer, offset, size);
}

GLint Get(GLenum name)
{
    GLint v = 0;
    glGetIntegerv(name, &v);
    return v;
}
}  // namespace

bool Init(int cBlocks, unsigned bindingMask)
{
    if (s_active) return true;
    while (glGetError() != GL_NO_ERROR) {}
    const GLint maxVertex = Get(kMaxVertexSsbo), maxCombined = Get(kMaxCombinedSsbo), maxBindings = Get(kMaxSsboBindings);
    while (glGetError() != GL_NO_ERROR) {}
    int highest = 0;
    for (int b = 0; b < kMaxMirrors; ++b)
        if (bindingMask >> b & 1u) highest = b + 1;
    const bool fShort = maxVertex < cBlocks || maxCombined < cBlocks || maxBindings < highest;
    const char* sz = std::getenv("SAFEHOUSE_VTXTEX");
    const bool fForce = sz && *sz && std::atoi(sz) != 0, fNever = sz && *sz && std::atoi(sz) == 0;
    std::printf("OpenGL: storage blocks: %d in the vertex stage, %d combined, %d bindings (the game's vertex programs: %d, "
                "bindings up to %d)\n", maxVertex, maxCombined, maxBindings, cBlocks, highest - 1);
    if ((!fShort && !fForce) || fNever)
    {
        if (fShort) std::printf("OpenGL: SAFEHOUSE_VTXTEX=0: the storage blocks kept (the vertex programs will not link)\n");
        return false;
    }
    s_texBuffer = reinterpret_cast<PFNTEXBUFFER>(Lookup("glTexBuffer"));
    if (!s_texBuffer) s_texBuffer = reinterpret_cast<PFNTEXBUFFER>(Lookup("glTexBufferEXT"));
    if (!s_texBuffer) s_texBuffer = reinterpret_cast<PFNTEXBUFFER>(Lookup("glTexBufferOES"));
    s_texBufferRange = reinterpret_cast<PFNTEXBUFFERRANGE>(Lookup("glTexBufferRange"));
    if (!s_texBufferRange) s_texBufferRange = reinterpret_cast<PFNTEXBUFFERRANGE>(Lookup("glTexBufferRangeEXT"));
    if (!s_texBufferRange) s_texBufferRange = reinterpret_cast<PFNTEXBUFFERRANGE>(Lookup("glTexBufferRangeOES"));
    const GLint vertexUnits = Get(kMaxVertexTexUnits), combinedUnits = Get(kMaxCombinedTexUnits);
    while (glGetError() != GL_NO_ERROR) {}
    if (!s_texBuffer || !s_texBufferRange || !glad_glBindBufferBase || !glad_glBindBufferRange ||
        combinedUnits < kUnitBase + highest || vertexUnits < 8)
    {
        std::printf("OpenGL: too few vertex storage blocks and no texture buffers to read them from (texture units %d / %d)\n",
                    vertexUnits, combinedUnits);
        return false;
    }
    s_maxTexels = Get(kMaxTexBufferSize);
    s_align = std::max<GLint>(Get(kTexBufferOffsetAlign), 1);
    while (glGetError() != GL_NO_ERROR) {}
    s_maxBindings = maxBindings;
    s_mask = bindingMask;
    s_bindBase = glad_glBindBufferBase;
    s_bindRange = glad_glBindBufferRange;
    glad_glBindBufferBase = &BindBufferBaseShim;
    glad_glBindBufferRange = &BindBufferRangeShim;
    s_active = true;
    std::printf("OpenGL: the vertex stage's storage blocks read as texture buffers (%s; %d texels, offsets aligned to %d)\n",
                fShort ? "the driver allows too few" : "SAFEHOUSE_VTXTEX=1", s_maxTexels, s_align);
    return true;
}

bool Active() { return s_active; }
void Reset() { s_active = false; }

const char* Define() { return s_active ? "#define CANE_VTXTEX 1\n" : ""; }

size_t OffsetAlignment() { return s_active ? size_t(s_align) : 1; }
}  // namespace cane::gl::vtxstore
#endif
