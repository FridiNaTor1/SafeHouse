// (first Wii U step) A stand-in for the GX2 graphics layer: the OpenGL entry points glad loads, answering as a GL 4.3
// context that draws nothing. It lets the game start, load its worlds and run its frames headless in Cemu, which checks
// the port's file reading (endianness) and game logic before the real layer (gl_gx2.cpp, after
// platform/switch/deko/gl_deko.cpp) exists. The screen shows a colour that changes each frame, so a running game is
// visible.
#include "wiiu_runtime.h"
#include "depth_grid.h"
#include "../../Sly2-Release/streamcopy_wiiu.h"

#include <glad/glad.h>

#include <coreinit/memdefaultheap.h>
#include <gx2/clear.h>
#include <gx2/context.h>
#include <gx2/display.h>
#include <gx2/event.h>
#include <gx2/registers.h>
#include <gx2/state.h>
#include <gx2/swap.h>
#include <whb/gfx.h>

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

namespace
{
GLuint g_nextName = 1;
std::unordered_map<GLuint, std::vector<uint8_t>> g_buffers;   // (mapped buffers' memory: the game writes into it)
GLuint g_boundArray = 0, g_boundElement = 0, g_boundOther = 0;
unsigned g_frame = 0;
bool g_gfx = false;

GLuint& Bound(GLenum target)
{
    if (target == GL_ARRAY_BUFFER) return g_boundArray;
    if (target == GL_ELEMENT_ARRAY_BUFFER) return g_boundElement;
    return g_boundOther;
}

// ---- the entry points with answers
extern "C" {
static int NoOp() { return 0; }
static const GLubyte* GetString(GLenum name)
{
    switch (name)
    {
    case GL_VERSION: return reinterpret_cast<const GLubyte*>("4.6.0 Wii U GX2 (stub)");
    case GL_SHADING_LANGUAGE_VERSION: return reinterpret_cast<const GLubyte*>("4.60");
    case GL_VENDOR: return reinterpret_cast<const GLubyte*>("SafeHouse Wii U");
    case GL_RENDERER: return reinterpret_cast<const GLubyte*>("GX2 stub");
    default: return reinterpret_cast<const GLubyte*>("");
    }
}
// (one extension, a name of its own: glad takes an empty list for a failure, malloc(0) being null on newlib)
static const GLubyte* GetStringi(GLenum, GLuint) { return reinterpret_cast<const GLubyte*>("GL_CANE_wiiu_stub"); }
static void GetIntegerv(GLenum name, GLint* data)
{
    if (!data) return;
    switch (name)
    {
    case GL_NUM_EXTENSIONS: *data = 1; break;
    case GL_MAJOR_VERSION: *data = 4; break;
    case GL_MINOR_VERSION: *data = 6; break;
    case GL_MAX_TEXTURE_SIZE: *data = 8192; break;
    case GL_MAX_ARRAY_TEXTURE_LAYERS: *data = 256; break;
    case GL_MAX_SAMPLES: *data = 4; break;
    case GL_MAX_UNIFORM_BLOCK_SIZE: *data = 65536; break;
    case GL_MAX_TEXTURE_IMAGE_UNITS: case GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS: *data = 16; break;
    case GL_MAX_VERTEX_ATTRIBS: *data = 16; break;
    case GL_MAX_SHADER_STORAGE_BUFFER_BINDINGS: *data = 16; break;
    case GL_MAX_SHADER_STORAGE_BLOCK_SIZE: *data = 1 << 27; break;
    case GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT: case GL_SHADER_STORAGE_BUFFER_OFFSET_ALIGNMENT: *data = 256; break;
    case GL_VIEWPORT: data[0] = 0; data[1] = 0; data[2] = 1280; data[3] = 720; break;
    default: *data = 0; break;
    }
}
static void GetFloatv(GLenum, GLfloat* data) { if (data) *data = 0; }
static void GetBooleanv(GLenum, GLboolean* data) { if (data) *data = GL_FALSE; }
static void Gen(GLsizei n, GLuint* names) { for (GLsizei i = 0; i < n; ++i) names[i] = g_nextName++; }
static GLuint Create() { return g_nextName++; }
static GLuint CreateShader(GLenum) { return g_nextName++; }
static void GetShaderiv(GLuint, GLenum name, GLint* data)
{
    if (data) *data = (name == GL_COMPILE_STATUS || name == GL_LINK_STATUS || name == GL_VALIDATE_STATUS) ? GL_TRUE : 0;
}
static void GetInfoLog(GLuint, GLsizei, GLsizei* length, GLchar* log) { if (length) *length = 0; if (log) *log = 0; }
static GLint GetLocation(GLuint, const GLchar*) { return 0; }
static GLuint GetIndex(GLuint, const GLchar*) { return 0; }
static GLenum CheckFramebufferStatus(GLenum) { return GL_FRAMEBUFFER_COMPLETE; }
static GLenum GetError() { return GL_NO_ERROR; }
static GLboolean IsTrue(GLuint) { return GL_TRUE; }
static GLsync FenceSync(GLenum, GLbitfield) { return reinterpret_cast<GLsync>(uintptr_t(g_nextName++)); }
static GLenum ClientWaitSync(GLsync, GLbitfield, GLuint64) { return GL_ALREADY_SIGNALED; }
static void GetSynciv(GLsync, GLenum, GLsizei, GLsizei* length, GLint* values) { if (length) *length = 1; if (values) *values = GL_SIGNALED; }
static void BindBuffer(GLenum target, GLuint buffer) { Bound(target) = buffer; }
static void BufferData(GLenum target, GLsizeiptr size, const void* data, GLenum)
{
    std::vector<uint8_t>& b = g_buffers[Bound(target)];
    b.assign(size_t(size), 0);
    if (data) std::memcpy(b.data(), data, size_t(size));
}
static void NamedBufferData(GLuint buffer, GLsizeiptr size, const void* data, GLenum)
{
    std::vector<uint8_t>& b = g_buffers[buffer];
    b.assign(size_t(size), 0);
    if (data) std::memcpy(b.data(), data, size_t(size));
}
static void BufferStorage(GLenum target, GLsizeiptr size, const void* data, GLbitfield) { BufferData(target, size, data, 0); }
static void* MapBufferRange(GLenum target, GLintptr offset, GLsizeiptr length, GLbitfield)
{
    std::vector<uint8_t>& b = g_buffers[Bound(target)];
    if (b.size() < size_t(offset + length)) b.resize(size_t(offset + length));
    return b.data() + offset;
}
static void* MapBuffer(GLenum target, GLenum)
{
    std::vector<uint8_t>& b = g_buffers[Bound(target)];
    if (b.empty()) b.resize(16);
    return b.data();
}
static void* MapNamedBufferRange(GLuint buffer, GLintptr offset, GLsizeiptr length, GLbitfield)
{
    std::vector<uint8_t>& b = g_buffers[buffer];
    if (b.size() < size_t(offset + length)) b.resize(size_t(offset + length));
    return b.data() + offset;
}
static GLboolean UnmapBuffer(GLenum) { return GL_TRUE; }
static GLuint64 GetTextureHandle(GLuint) { return g_nextName++; }
}

struct ENTRY { const char* name; void* proc; };
const ENTRY kEntries[] = {
    {"glGetString", reinterpret_cast<void*>(GetString)},
    {"glGetStringi", reinterpret_cast<void*>(GetStringi)},
    {"glGetIntegerv", reinterpret_cast<void*>(GetIntegerv)},
    {"glGetFloatv", reinterpret_cast<void*>(GetFloatv)},
    {"glGetBooleanv", reinterpret_cast<void*>(GetBooleanv)},
    {"glGenBuffers", reinterpret_cast<void*>(Gen)},
    {"glGenTextures", reinterpret_cast<void*>(Gen)},
    {"glGenFramebuffers", reinterpret_cast<void*>(Gen)},
    {"glGenRenderbuffers", reinterpret_cast<void*>(Gen)},
    {"glGenVertexArrays", reinterpret_cast<void*>(Gen)},
    {"glGenSamplers", reinterpret_cast<void*>(Gen)},
    {"glGenQueries", reinterpret_cast<void*>(Gen)},
    {"glCreateBuffers", reinterpret_cast<void*>(Gen)},
    {"glCreateTextures", reinterpret_cast<void*>(+[](GLenum, GLsizei n, GLuint* names) { Gen(n, names); })},
    {"glCreateFramebuffers", reinterpret_cast<void*>(Gen)},
    {"glCreateVertexArrays", reinterpret_cast<void*>(Gen)},
    {"glCreateSamplers", reinterpret_cast<void*>(Gen)},
    {"glCreateProgram", reinterpret_cast<void*>(Create)},
    {"glCreateShader", reinterpret_cast<void*>(CreateShader)},
    {"glGetShaderiv", reinterpret_cast<void*>(GetShaderiv)},
    {"glGetProgramiv", reinterpret_cast<void*>(GetShaderiv)},
    {"glGetShaderInfoLog", reinterpret_cast<void*>(GetInfoLog)},
    {"glGetProgramInfoLog", reinterpret_cast<void*>(GetInfoLog)},
    {"glGetUniformLocation", reinterpret_cast<void*>(GetLocation)},
    {"glGetAttribLocation", reinterpret_cast<void*>(GetLocation)},
    {"glGetUniformBlockIndex", reinterpret_cast<void*>(GetIndex)},
    {"glGetProgramResourceIndex", reinterpret_cast<void*>(+[](GLuint, GLenum, const GLchar*) -> GLuint { return 0; })},
    {"glCheckFramebufferStatus", reinterpret_cast<void*>(CheckFramebufferStatus)},
    {"glCheckNamedFramebufferStatus", reinterpret_cast<void*>(+[](GLuint, GLenum) -> GLenum { return GL_FRAMEBUFFER_COMPLETE; })},
    {"glGetError", reinterpret_cast<void*>(GetError)},
    {"glIsTexture", reinterpret_cast<void*>(IsTrue)},
    {"glIsBuffer", reinterpret_cast<void*>(IsTrue)},
    {"glIsProgram", reinterpret_cast<void*>(IsTrue)},
    {"glFenceSync", reinterpret_cast<void*>(FenceSync)},
    {"glClientWaitSync", reinterpret_cast<void*>(ClientWaitSync)},
    {"glGetSynciv", reinterpret_cast<void*>(GetSynciv)},
    {"glBindBuffer", reinterpret_cast<void*>(BindBuffer)},
    {"glBufferData", reinterpret_cast<void*>(BufferData)},
    {"glNamedBufferData", reinterpret_cast<void*>(NamedBufferData)},
    {"glBufferStorage", reinterpret_cast<void*>(BufferStorage)},
    {"glMapBufferRange", reinterpret_cast<void*>(MapBufferRange)},
    {"glMapBuffer", reinterpret_cast<void*>(MapBuffer)},
    {"glMapNamedBufferRange", reinterpret_cast<void*>(MapNamedBufferRange)},
    {"glUnmapBuffer", reinterpret_cast<void*>(UnmapBuffer)},
    {"glUnmapNamedBuffer", reinterpret_cast<void*>(+[](GLuint) -> GLboolean { return GL_TRUE; })},
    {"glGetTextureHandleARB", reinterpret_cast<void*>(GetTextureHandle)},
    {"glGetTextureSamplerHandleARB", reinterpret_cast<void*>(+[](GLuint t, GLuint) -> GLuint64 { return GetTextureHandle(t); })},
};

bool Initialize(unsigned, unsigned)
{
    if (!g_gfx) g_gfx = WHBGfxInit();
    CaneWiiU::Log("GX2 stub: %s", g_gfx ? "ready" : "WHBGfxInit failed");
    return g_gfx;
}
void Shutdown()
{
    if (g_gfx) WHBGfxShutdown();
    g_gfx = false;
}
void Present()
{
    if (!g_gfx) return;
    // (a slowly changing colour: the game's frames are running)
    const float t = float(g_frame++ % 240) / 240.0f;
    WHBGfxBeginRender();
    WHBGfxBeginRenderTV();
    WHBGfxClearColor(0.1f, 0.1f + 0.4f * t, 0.3f, 1.0f);
    WHBGfxFinishRenderTV();
    WHBGfxBeginRenderDRC();
    WHBGfxClearColor(0.1f, 0.1f + 0.4f * t, 0.3f, 1.0f);
    WHBGfxFinishRenderDRC();
    WHBGfxFinishRender();
}
void SetSwapInterval(int interval) { GX2SetSwapInterval(interval < 1 ? 1 : uint32_t(interval)); }
void* ProcAddress(const char* name)
{
    for (const ENTRY& e : kEntries)
        if (!std::strcmp(e.name, name)) return e.proc;
    // (every other entry point does nothing and returns 0)
    return reinterpret_cast<void*>(NoOp);
}

const CaneWiiU::Graphics kGraphics = {Initialize, Shutdown, Present, SetSwapInterval, ProcAddress};
}  // namespace

const CaneWiiU::Graphics& CaneWiiU::GetGraphics() { return kGraphics; }

// ---- what the game asks of gl_gx2.cpp besides the entry points (wiiu_runtime.h, streamcopy_wiiu.h, depth_grid.h)
namespace CaneWiiU
{
unsigned g_uPanelTexture = 0, g_cPanelDrawn = 0, g_uIdleTexture = 0;
volatile unsigned g_cPanelTap = 0;
volatile float g_xPanelTap = 0, g_yPanelTap = 0;
bool g_fOnGamePad = false, g_fSmoothEdges = false;
// (statistics and a switch render.cpp and passhelpers.h read)
bool g_fPrefetchOff = false;
volatile unsigned g_acHelperBlocks[4] = {};
volatile unsigned g_usLateWait = 0, g_usBesideWait = 0;

void LoadPictures(bool) {}
void LoadTick(const char*) {}
void GpuTick() {}

void* StreamBegin(unsigned buffer, size_t cb)
{
    std::vector<uint8_t>& ab = g_buffers[buffer];
    ab.resize(std::max<size_t>(cb, 1));
    return ab.data();
}
void StreamCopy(void* dst, const void* src, size_t cb) { std::memcpy(dst, src, cb); }
void StreamDone(unsigned) {}
void DrawIndirectFrom(const void*, int) {}
void BufferExternal(unsigned, void*, size_t) {}
bool RunDraw(const RUNSTATE&, const void*, int) { return false; }
void RunNote(const RUNSTATE&) {}
void RunLeave() {}
void DepthGridCapture(const float*, const float*) {}
const DEPTHGRID* DepthGridNewest() { return nullptr; }
}  // namespace CaneWiiU
