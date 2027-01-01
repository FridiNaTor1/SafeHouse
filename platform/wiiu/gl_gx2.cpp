// The games' OpenGL on GX2 (the Wii U's GPU), after platform/switch/deko/gl_deko.cpp: the subset Sly 2 calls, glad
// loading it through CaneWiiU::Graphics::procAddress.
//
// Design (first pass: correct before fast):
// - GX2 is driven from the game thread. One frame runs on the GPU while the next is recorded: Present waits for the
//   frame before (its timestamp), and then that frame's memory is free again: deleted objects' memory, its half of the
//   per-draw ring (uniform copies, constant attributes) and storage replaced while the GPU could still read it.
// - A buffer or texture the GPU may read in the current frame is not written in place: glBufferData / glBufferSubData /
//   glMapBufferRange / glTexSubImage give it new memory (copying what it kept) and free the old after the frame.
// - Shaders are GLSL compiled at link time by CafeGLSL (glslcompiler.rpl, Cemu's cafeLibs or the SD card's
//   wiiu/libs), after rewrites: inactive preprocessor branches removed, texture buffers as 2D textures, the samplers'
//   bindings kept as their GL units, varyings given locations by name, the vertex stage's y negated, and then gx2gl's
//   rewrites (gx2/shader_compat.cpp: explicit bindings and locations, CafeGLSL's known faults).
// - Loose uniforms live in one shadow block per stage (CafeGLSL's virtual uniform block, little-endian words), copied
//   into the ring when they changed.
// - Texture buffers (gl_vertex_storage.cpp: the vertex stage's storage blocks as RGBA32UI texture buffers) are RGBA32UI
//   2D textures 1024 texels wide over the buffer's own memory; texelFetch(t, i) reads texel (i & 1023, i >> 10).
//
// Coordinates: every vertex stage ends with gl_Position.y = -gl_Position.y, so clip -1 lands on memory row 0 as GL
// puts it for its framebuffer objects: viewports, scissors, blit and glReadPixels rows, texture rows and gl_FragCoord
// carry over from GL unchanged. The window (framebuffer 0) is an off-screen image that Present draws upside down onto
// the TV's and the GamePad's colour buffers. Depth is [0, 1] (glClipControl GL_ZERO_TO_ONE, which Sly 2 sets).
#include "wiiu_runtime.h"
#include "depth_grid.h"
#include "gx2/shader_compat.h"

#include <math.h>
#include <glad/glad.h>

#include <coreinit/cache.h>
#include <coreinit/time.h>
#include <coreinit/dynload.h>
#include <coreinit/memdefaultheap.h>
#include <coreinit/memexpheap.h>
#include <gx2/displaylist.h>
#include <gx2/clear.h>
#include <gx2/context.h>
#include <gx2/display.h>
#include <gx2/draw.h>
#include <gx2/enum.h>
#include <gx2/event.h>
#include <gx2/mem.h>
#include <gx2/registers.h>
#include <gx2/sampler.h>
#include <gx2/shaders.h>
#include <gx2/state.h>
#include <gx2/surface.h>
#include <gx2/swap.h>
#include <gx2/texture.h>
#include <gx2/utils.h>
#include <proc_ui/procui.h>
#include <whb/gfx.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

extern "C" void* GfxHeapAllocMEM1(uint32_t size, uint32_t alignment);   // (WHB's, in libwut)

extern "C" void GX2SampleBottomGPUCycle(uint64_t* output);
extern "C" OSTime GX2GPUTimeToCPUTime(uint64_t ticks);

namespace
{
// ------------------------------------------------------------------------------------------------ constants, helpers
constexpr unsigned kMaxAttribs = 16, kMaxUnits = 32;
constexpr uint32_t kRingSize = 8u << 20, kRingReserve = 64u << 10;
constexpr uint32_t kTboWidth = 1024, kTboMaxRows = 8192;
constexpr GLenum kAnisotropy = 0x84FE, kMaxAnisotropy = 0x84FF;
constexpr GLenum kTextureBuffer = 0x8C2A, kTextureBufferBinding = 0x8C2C;
constexpr GLenum kMaxTextureBufferSize = 0x8C2B, kTextureBufferOffsetAlignment = 0x919F;

inline uint32_t Swap32(uint32_t v) { return __builtin_bswap32(v); }
inline uint32_t Align(uint32_t v, uint32_t a) { return (v + a - 1) / a * a; }

void Log(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
void Log(const char* fmt, ...)
{
    char sz[1024];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(sz, sizeof(sz), fmt, args);
    va_end(args);
    CaneWiiU::Log("gx2: %s", sz);
}

void* GpuAlloc(uint32_t size, uint32_t align)
{
    void* p = MEMAllocFromDefaultHeapEx(std::max<uint32_t>(size, 4), int(std::max<uint32_t>(align, 4)));
    if (!p) Log("out of memory: %u bytes", size);
    return p;
}

// A copy into memory from GpuAlloc: memcpy is the fast one here (fastmem.c).
inline void GpuCopy(void* dst, const void* src, size_t cb) { std::memcpy(dst, src, cb); }
// Render targets' memory: a heap of its own. Cemu keeps a texture the GPU drew into as the newest data at its address,
// and carries that data into textures that later overlap it: a CPU-written texture or texture buffer placed where a
// render target had been showed the render target's contents (the intro's sky dark, with the shadow pass's
// silhouettes in it). Memory a render target held goes back to this heap only, which only render targets use.
constexpr uint32_t kTargetHeapSize = 96u << 20;
uint8_t* g_targetHeapMemory = nullptr;
MEMHeapHandle g_targetHeap = nullptr;
// The console's 32 MB of fast graphics memory (MEM1), what WHB's own TV and GamePad pictures leave of it: for the
// largest render targets. WHB's heap over it is made anew when the program comes back from the HOME menu, with WHB's
// pictures placed first again and so where they were; nothing else allocates from it, so the blocks here stay ours. They
// are never given back to that heap, which would not know them any more: kept for the next target of the same size.
bool InMem1(const void* p) { return uintptr_t(p) >= 0xF4000000u && uintptr_t(p) < 0xF6000000u; }
struct Mem1Block { void* p; uint32_t size; };
std::vector<Mem1Block> g_mem1Free, g_mem1Used;
bool SwitchFile(const char* name)
{
    FILE* f = std::fopen((CaneWiiU::GetPaths().base + "/" + name).c_str(), "r");
    if (f) std::fclose(f);
    return f != nullptr;
}
void* Mem1Alloc(uint32_t size, uint32_t align)
{
    static const bool s_fOff = SwitchFile("nomem1.txt");
    if (s_fOff || size < (1u << 20)) return nullptr;
    for (size_t i = 0; i < g_mem1Free.size(); ++i)
        if (g_mem1Free[i].size == size && (uintptr_t(g_mem1Free[i].p) & (align - 1)) == 0)
        {
            void* p = g_mem1Free[i].p;
            g_mem1Used.push_back(g_mem1Free[i]);
            g_mem1Free.erase(g_mem1Free.begin() + long(i));
            return p;
        }
    if (CaneWiiU::Releases()) return nullptr;   // (WHB's heap no longer knows the blocks here)
    void* p = GfxHeapAllocMEM1(size, align);
    if (p) g_mem1Used.push_back({p, size});
    return p;
}
void Mem1Free(void* p)
{
    for (size_t i = 0; i < g_mem1Used.size(); ++i)
        if (g_mem1Used[i].p == p)
        {
            g_mem1Free.push_back(g_mem1Used[i]);
            g_mem1Used.erase(g_mem1Used.begin() + long(i));
            return;
        }
}
bool InTargetHeap(const void* p) { return InMem1(p) || (g_targetHeapMemory && p >= g_targetHeapMemory && p < g_targetHeapMemory + kTargetHeapSize); }
void* TargetAlloc(uint32_t size, uint32_t align)
{
    if (!g_targetHeap)
    {
        if (!g_targetHeapMemory && !(g_targetHeapMemory = static_cast<uint8_t*>(MEMAllocFromDefaultHeapEx(kTargetHeapSize, 256)))) return nullptr;
        g_targetHeap = MEMCreateExpHeapEx(g_targetHeapMemory, kTargetHeapSize, 0);
        if (!g_targetHeap) return nullptr;
    }
    void* p = MEMAllocFromExpHeapEx(g_targetHeap, std::max<uint32_t>(size, 4), int(std::max<uint32_t>(align, 4)));
    if (!p)
    {
        static bool s_warned = false;
        if (!s_warned) s_warned = true, Log("render target heap full: %u bytes", size);
    }
    return p;
}
void GpuFree(void* p)
{
    if (!p) return;
    if (InMem1(p)) Mem1Free(p);
    else if (InTargetHeap(p)) MEMFreeToExpHeap(g_targetHeap, p);
    else MEMFreeToDefaultHeap(p);
}

// The GPU's frames: g_serial numbers what is being recorded (a new one at each frame's end and at each full wait for
// the GPU, Sync); g_completed is the newest one the GPU has finished. An object read by a draw of serial u is busy
// while u > g_completed. One frame runs on the GPU while the next is recorded: EndFrame waits for the one before.
uint32_t g_serial = 1;
uint32_t g_completed = 0;
uint32_t g_flightSerial = 0;   // (the frame on the GPU, 0: none; and its timestamp)
OSTime g_flightStamp = 0;
struct Later
{
    uint32_t serial;
    void* p;
    uint32_t cbPool = 0;   // (a buffer's block: its size, back to the pool)
};
std::vector<Later> g_freeLater;
// The per-draw ring: two halves, one per frame in flight (a frame's half is free again once the frame after next starts)
uint8_t* g_ring = nullptr;
uint32_t g_ringHalf = 0;
uint32_t g_ringOffset = 0;
// The GPU's cache of uniform blocks emptied for the whole ring half when it is taken into use, not for every block (about
// a thousand commands a frame, which the GPU carries out too): the memory is then written once until the next time, and
// a gap after each block keeps the GPU's cache lines from reaching into the next one.
// (unieach.txt on the SD card: every block, as before; unitest.txt: the two in turns, their GPU times logged)
bool g_ringFresh = false, g_uniOnce = true;
inline bool Busy(uint32_t useSerial) { return useSerial > g_completed; }
bool g_ready = false;
GX2ContextState* g_context = nullptr;
GX2ShaderMode g_shaderMode = GX2_SHADER_MODE_UNIFORM_BLOCK;
bool g_tboHwSwap = false;   // (Probe) the texture unit swaps them itself (SwapTexels): four shader instructions a word less
bool g_tboSwap = false;     // (Probe) texture words read byte-swapped: the shaders' texture-buffer reads swap back
bool g_rgbaSwap = false;    // RGBA8 bytes read in reverse: uploads and read-backs reverse them
GLenum g_error = GL_NO_ERROR;
uint32_t g_frame = 0;   // (Present's count)

// (frame timing, logged every 300 frames: microseconds in the draws, buffer and texture uploads, waits for the GPU,
// Present, and the whole frame; nested times count in both)
enum { kTimeDraw, kTimeBuffer, kTimeTexture, kTimeSync, kTimePresent, kTimeCount };
uint64_t g_timeUs[kTimeCount] = {};
uint32_t g_syncs = 0;
inline uint64_t NowUs() { return uint64_t(OSTicksToMicroseconds(OSGetSystemTime())); }
struct GLTimer
{
    int k;
    uint64_t t0;
    explicit GLTimer(int k_) : k(k_), t0(uint64_t(OSGetSystemTime())) {}
    ~GLTimer() { g_timeUs[k] += uint64_t(OSGetSystemTime()) - t0; }   // (ticks until Present's log: the division was 1 % of a frame)
};

void FreeLater(void* p)
{
    if (p) g_freeLater.push_back(Later{g_serial, p});
}
// The buffers' memory: streams get a new block every frame, some hundred a frame, and the heap's lock and search were 2 %
// of the drawing. Blocks given back are kept by size (256 bytes apart to 4 KB, then eighths of a power of two), 24 MB at most
// (6 were too few for Paris: 600 to 1000 new blocks in 300 frames, and as many given back to the heap).
constexpr uint32_t kPoolMost = 512u << 10, kPoolKept = 24u << 20, kPoolClasses = 16 + 7 * 8;
std::vector<void*> g_pool[kPoolClasses];
uint32_t g_poolBytes = 0, g_poolHits = 0, g_poolMisses = 0;
// the block size a buffer of size bytes gets, and its class
uint32_t PoolClass(uint32_t size, uint32_t& cb)
{
    size = std::max<uint32_t>(size, 16);
    if (size <= 4096)
    {
        cb = Align(size, 256);
        return cb / 256 - 1;
    }
    const uint32_t lg = 31 - uint32_t(__builtin_clz(size - 1));   // (12: 4097 to 8192)
    const uint32_t step = 1u << (lg - 3);
    cb = Align(size, step);
    return 16 + (lg - 12) * 8 + (cb - (1u << lg)) / step - 1;
}
void* PoolAlloc(uint32_t size)
{
    if (size > kPoolMost) return GpuAlloc(Align(size, 256), 256);
    uint32_t cb = 0;
    std::vector<void*>& a = g_pool[PoolClass(size, cb)];
    if (!a.empty())
    {
        void* const p = a.back();
        a.pop_back();
        g_poolBytes -= cb;
        ++g_poolHits;
        return p;
    }
    ++g_poolMisses;
    return GpuAlloc(cb, 256);
}
void FreeNow(const Later& l)
{
    uint32_t cb = 0;
    if (l.cbPool && l.cbPool <= kPoolMost)
    {
        const uint32_t k = PoolClass(l.cbPool, cb);
        if (g_poolBytes + cb <= kPoolKept)
        {
            g_pool[k].push_back(l.p);
            g_poolBytes += cb;
            return;
        }
    }
    GpuFree(l.p);
}
void PoolFree(void* p, uint32_t size, bool fBusy)
{
    const Later l{g_serial, p, std::max<uint32_t>(size, 16)};
    if (fBusy) g_freeLater.push_back(l);
    else FreeNow(l);
}
void MarkAllDirty();
}
namespace CaneWiiU { void RunLog(uint32_t frames); }
namespace {
// One frame on the GPU while the next is recorded only with SD wiiu/sly2/pipeline.txt. By default a frame's end waits
// for the GPU: on Cemu the overlap made single frames draw wrong (the intro's sky dark, models lit wrongly), and slack
// in reusing memory, uniform rings and buffers (three frames each) did not cure it, so the cause lies in how Cemu runs
// a GPU that is behind. The wait cost about 15 % of the frame time in Cemu.
bool Pipelined();
void Sync()
{
    {
        GLTimer timer(kTimeSync);
        GX2DrawDone();
    }
    ++g_syncs;
    g_completed = g_serial++;
    g_flightSerial = 0;
    for (const Later& l : g_freeLater) FreeNow(l);
    g_freeLater.clear();
    g_ringOffset = 0;
    g_ringFresh = false;
}
// A frame's end (after its swap was submitted): the frame before waited for, its memory released, the other ring half
// taken.
// How long after the CPU handed a frame over the GPU finished it: polled by the profiler's alarm (CaneWiiU::GpuTick).
volatile OSTime g_gpuLagStamp = 0, g_gpuLagSubmit = 0;
volatile uint32_t g_gpuLagUs = 0, g_gpuLagCount = 0;
void EndFrame()
{
    if (!Pipelined())
    {
        Sync();
        return;
    }
    GX2Flush();
    const OSTime stamp = GX2GetLastSubmittedTimeStamp();
    g_gpuLagSubmit = OSGetTime();
    g_gpuLagStamp = stamp;
    if (g_flightSerial)
    {
        GLTimer timer(kTimeSync);
        GX2WaitTimeStamp(g_flightStamp);
        g_completed = std::max(g_completed, g_flightSerial);
    }
    g_flightSerial = g_serial;
    g_flightStamp = stamp;
    ++g_serial;
    size_t keep = 0;
    for (const Later& l : g_freeLater)
        if (l.serial <= g_completed) FreeNow(l);
        else g_freeLater[keep++] = l;
    g_freeLater.resize(keep);
    g_ringHalf ^= 1;
    g_ringOffset = 0;
    g_ringFresh = false;
}
// (a draw's ring memory comes from one reservation, so a wait for the GPU never falls between its pieces)
void ReserveRing(uint32_t cb)
{
    if (g_ringOffset + cb > kRingSize / 2)
    {
        Sync();
        MarkAllDirty();
    }
}
void* RingAlloc(uint32_t cb, uint32_t align = 256)
{
    g_ringOffset = Align(g_ringOffset, align);
    if (g_ringOffset + cb > kRingSize / 2)
    {
        Log("ring overflow (%u bytes)", cb);
        Sync();
        MarkAllDirty();
    }
    void* p = g_ring + g_ringHalf * (kRingSize / 2) + g_ringOffset;
    g_ringOffset += cb;
    return p;
}
void GpuWritten(void* p, uint32_t cb, GX2InvalidateMode mode)
{
    if (!p || !cb) return;
    DCFlushRange(p, cb);
    GX2Invalidate(mode, p, cb);   // (without GX2_INVALIDATE_MODE_CPU: that would flush the CPU's cache a second time)
}

// Dense tables indexed by GL names.
template <class T>
struct Table
{
    std::vector<std::unique_ptr<T>> items = std::vector<std::unique_ptr<T>>(1);
    std::vector<GLuint> free;
    GLuint Gen()
    {
        GLuint n;
        if (!free.empty())
        {
            n = free.back();
            free.pop_back();
        }
        else
        {
            n = GLuint(items.size());
            items.emplace_back();
        }
        items[n] = std::make_unique<T>();
        return n;
    }
    T* Get(GLuint n) const { return n < items.size() ? items[n].get() : nullptr; }
    T* Ensure(GLuint n)
    {
        if (!n) return nullptr;
        if (n >= items.size()) items.resize(n + 1);
        if (!items[n]) items[n] = std::make_unique<T>();
        return items[n].get();
    }
    void Delete(GLuint n)
    {
        if (n && n < items.size() && items[n])
        {
            items[n].reset();
            free.push_back(n);
        }
    }
};

// ------------------------------------------------------------------------------------------------ buffers
struct Buffer
{
    uint8_t* data = nullptr;
    uint32_t size = 0;
    uint32_t useSerial = 0;
    uint32_t mapOffset = 0, mapLength = 0;
    uint32_t writes = 0;   // (counts the CPU's writes: texture buffer views over it ask for a reload when it moved on)
    bool external = false;   // (the memory is the caller's: BufferExternal)
    ~Buffer()
    {
        if (data && !external) PoolFree(data, size, Busy(useSerial));
    }
};
Table<Buffer> g_buffers;

// Counts every change of what the draws read from buffers: the buffers' memory and contents, the vertex arrays, the texture
// buffers' bindings and ranges. Validate looks all of that up again only when it moved (it was most of its time).
uint32_t g_inputSerial = 1;
constexpr GX2InvalidateMode kBufferInvalidate = GX2InvalidateMode(GX2_INVALIDATE_MODE_ATTRIBUTE_BUFFER | GX2_INVALIDATE_MODE_TEXTURE | GX2_INVALIDATE_MODE_UNIFORM_BLOCK);

void Reallocate(Buffer& b, uint32_t size, bool keep)
{
    uint8_t* p = static_cast<uint8_t*>(PoolAlloc(size));
    if (!p) return;
    if (keep && b.data) GpuCopy(p, b.data, std::min(size, b.size));
    if (b.data && !b.external) PoolFree(b.data, b.size, Busy(b.useSerial));
    b.external = false;
    b.data = p;
    b.size = size;
    b.useSerial = 0;
    ++g_inputSerial;
}

// ------------------------------------------------------------------------------------------------ textures
struct SamplerParams
{
    GLenum minFilter = GL_NEAREST_MIPMAP_LINEAR, magFilter = GL_LINEAR;
    GLenum wrapS = GL_REPEAT, wrapT = GL_REPEAT, wrapR = GL_REPEAT;
    float anisotropy = 1.0f;
    uint32_t version = 1;   // (changed with every parameter: the GX2 sampler is rebuilt)
};
struct Texture
{
    GLenum target = 0, internal = 0;
    bool allocated = false, depth = false;
    bool cpuWritten = false;   // (its image came from the CPU: stays linear, see MoveToTargetHeap)
    uint32_t frameDraws = 0;   // (the same, this frame)
    uint32_t draws = 0;        // (draw states set while it was the colour target, for the log)
    GX2Texture tex{};
    uint32_t useSerial = 0;
    SamplerParams params;
    GX2Sampler sampler{};
    uint32_t samplerVersion = 0;
    bool cpuTiled = false;     // (the CPU writes it in the GPU's tiled layout: MakeCpuTiled)
    std::vector<std::unique_ptr<GX2ColorBuffer>> colorViews;
    std::vector<std::unique_ptr<GX2DepthBuffer>> depthViews;
    void* hiz = nullptr;       // (the depth buffer's coarse copy, 8x8 pixels an entry: HizFor)
    uint32_t hizSize = 0;
    uint32_t hizReleases = ~0u;   // (the foreground releases when it was last made valid, PrepareHiz)
    uint32_t blits = 0;        // (blits into it so far: a target worth MEM1, Present)
    // (texture buffers: the buffer's range, and the 2D texture over its memory, rebuilt when that changes)
    GLuint buffer = 0;
    uint32_t bufferOffset = 0, bufferRange = 0;
    const void* tboImage = nullptr;
    uint32_t tboRows = 0;
    const void* tboSource = nullptr;   // (the buffer memory the arena copy tboCopy was made from, at which write)
    uint32_t tboSourceRows = 0, tboWrites = 0, tboPass = 0;
    uint8_t* tboCopy = nullptr;
    void Release()
    {
        if (allocated && tex.surface.image)
            (Busy(useSerial) ? FreeLater(tex.surface.image) : GpuFree(tex.surface.image));
        tex.surface.image = nullptr;
        allocated = false;
        colorViews.clear();
        depthViews.clear();
    }
    ~Texture() { Release(); }
};
Table<Texture> g_textures, g_renderbuffers;
struct SamplerObject
{
    SamplerParams params;
    GX2Sampler sampler{};
    uint32_t samplerVersion = 0;   // (the parameters it was built from; 0: not yet)
};
Table<SamplerObject> g_samplers;

bool IsDepthFormat(GLenum f)
{
    return f == GL_DEPTH24_STENCIL8 || f == GL_DEPTH32F_STENCIL8 || f == GL_DEPTH_COMPONENT24 || f == GL_DEPTH_COMPONENT32F ||
           f == GL_DEPTH_COMPONENT16 || f == GL_DEPTH_COMPONENT || f == GL_DEPTH_STENCIL || f == GL_DEPTH_COMPONENT32;
}

uint32_t g_texRegsSerial = 0;   // (counts every texture whose registers are made: TextureChanged)
void InitTextureRegs(GX2Texture* t)
{
    GX2InitTextureRegs(t);
    ++g_texRegsSerial;
}
bool Allocate(Texture& t, GLenum target, GLenum internal, uint32_t w, uint32_t h, uint32_t layers)
{
    t.Release();
    t.target = target;
    t.internal = internal;
    t.depth = IsDepthFormat(internal);
    t.cpuWritten = t.cpuTiled = false;
    std::memset(&t.tex, 0, sizeof(t.tex));
    GX2Surface& s = t.tex.surface;
    s.dim = target == GL_TEXTURE_2D_ARRAY ? GX2_SURFACE_DIM_TEXTURE_2D_ARRAY : GX2_SURFACE_DIM_TEXTURE_2D;
    s.width = std::max<uint32_t>(w, 1);
    s.height = std::max<uint32_t>(h, 1);
    s.depth = std::max<uint32_t>(layers, 1);
    s.mipLevels = 1;
    s.aa = GX2_AA_MODE1X;
    if (t.depth)
    {
        s.format = GX2_SURFACE_FORMAT_UNORM_R24_X8;   // (D24 S8)
        s.use = GX2SurfaceUse(GX2_SURFACE_USE_DEPTH_BUFFER | GX2_SURFACE_USE_TEXTURE);
        s.tileMode = GX2_TILE_MODE_DEFAULT;
    }
    else
    {
        s.format = internal == GL_RGBA32UI ? GX2_SURFACE_FORMAT_UINT_R32_G32_B32_A32 : GX2_SURFACE_FORMAT_UNORM_R8_G8_B8_A8;
        s.use = GX2SurfaceUse(GX2_SURFACE_USE_TEXTURE | GX2_SURFACE_USE_COLOR_BUFFER);
        s.tileMode = GX2_TILE_MODE_LINEAR_ALIGNED;
    }
    GX2CalcSurfaceSizeAndAlignment(&s);
    s.image = GpuAlloc(s.imageSize, s.alignment);
    if (!s.image) return false;
    std::memset(s.image, 0, s.imageSize);
    GpuWritten(s.image, s.imageSize, GX2_INVALIDATE_MODE_TEXTURE);
    t.tex.viewFirstMip = 0;
    t.tex.viewNumMips = 1;
    t.tex.viewFirstSlice = 0;
    t.tex.viewNumSlices = s.depth;
    t.tex.compMap = GX2_COMP_MAP(GX2_SQ_SEL_R, GX2_SQ_SEL_G, GX2_SQ_SEL_B, GX2_SQ_SEL_A);
    InitTextureRegs(&t.tex);
    t.allocated = true;
    t.colorViews.resize(s.depth);
    t.depthViews.resize(s.depth);
    return true;
}

uint32_t SliceBytes(const Texture& t) { return t.tex.surface.imageSize / std::max<uint32_t>(t.tex.surface.depth, 1); }

// Texture memory the GPU may still read this frame is replaced (its contents copied) before the CPU writes it.
void Untile(Texture& t);
void PrepareWrite(Texture& t)
{
    if (t.allocated && !t.depth && !t.cpuTiled && t.tex.surface.tileMode != GX2_TILE_MODE_LINEAR_ALIGNED) Untile(t);
    t.cpuWritten = true;
    if (!t.allocated || !Busy(t.useSerial)) return;
    GX2Surface& s = t.tex.surface;
    void* p = InTargetHeap(s.image) ? TargetAlloc(s.imageSize, s.alignment) : GpuAlloc(s.imageSize, s.alignment);
    if (!p) return;
    std::memcpy(p, s.image, s.imageSize);
    FreeLater(s.image);
    s.image = p;
    DCFlushRange(p, s.imageSize);
    InitTextureRegs(&t.tex);
    for (auto& v : t.colorViews) v.reset();
    for (auto& v : t.depthViews) v.reset();
    t.useSerial = 0;
}

// A texture drawn into: its memory moved into the render targets' heap first (see TargetAlloc).
void MoveToTargetHeap(Texture& t)
{
    GX2Surface& s = t.tex.surface;
    if (!t.allocated || !s.image || InTargetHeap(s.image)) return;
    // (a colour target the CPU never wrote: tiled, as the GPU draws fastest; every texture is linear when made, for the
    // CPU's rows. Its image is still the zeros it was made with, the same in any layout)
    static const bool s_fLinear = SwitchFile("lineartargets.txt");
    const bool fTile = !s_fLinear && !t.depth && !t.cpuWritten && s.depth == 1 && s.dim == GX2_SURFACE_DIM_TEXTURE_2D &&
                       s.format == GX2_SURFACE_FORMAT_UNORM_R8_G8_B8_A8 && s.width >= 64 && s.height >= 64;
    const GX2Surface old = s;
    if (fTile)
    {
        s.tileMode = GX2_TILE_MODE_DEFAULT;
        s.swizzle = 0;
        GX2CalcSurfaceSizeAndAlignment(&s);
    }
    void* p = TargetAlloc(s.imageSize, s.alignment);
    if (!p)
    {
        s = old;
        return;
    }
    Log("target: %ux%u x%u %s, tile mode %d, %u KB in %s", s.width, s.height, s.depth, t.depth ? "depth" : "colour", int(s.tileMode),
        s.imageSize >> 10, InMem1(p) ? "MEM1" : "MEM2");
    if (fTile) std::memset(p, 0, s.imageSize);
    else std::memcpy(p, s.image, s.imageSize);
    GpuWritten(p, s.imageSize, GX2_INVALIDATE_MODE_TEXTURE);
    (Busy(t.useSerial) ? FreeLater(s.image) : GpuFree(s.image));
    s.image = p;
    InitTextureRegs(&t.tex);
    for (auto& v : t.colorViews) v.reset();
    for (auto& v : t.depthViews) v.reset();
}
// Into MEM1, at a frame's end and with the GPU waited for: the targets most of a frame is drawn into (see Present). The
// image is not kept: each frame draws them anew.
bool PromoteToMem1(Texture& t)
{
    GX2Surface& s = t.tex.surface;
    if (!t.allocated || t.cpuWritten || s.depth != 1 || !InTargetHeap(s.image) || InMem1(s.image)) return false;
    void* p = Mem1Alloc(s.imageSize, s.alignment);
    if (!p) return false;
    std::memset(p, 0, s.imageSize);
    DCFlushRange(p, s.imageSize);
    GpuFree(s.image);
    s.image = p;
    InitTextureRegs(&t.tex);
    for (auto& v : t.colorViews) v.reset();
    for (auto& v : t.depthViews) v.reset();
    Log("target: %ux%u %s now in MEM1", s.width, s.height, t.depth ? "depth" : "colour");
    return true;
}
GX2ColorBuffer* ColorView(Texture& t, uint32_t layer)
{
    MoveToTargetHeap(t);
    if (!t.allocated || t.depth || layer >= t.colorViews.size()) return nullptr;
    std::unique_ptr<GX2ColorBuffer>& cb = t.colorViews[layer];
    if (!cb)
    {
        cb = std::make_unique<GX2ColorBuffer>();
        std::memset(cb.get(), 0, sizeof(GX2ColorBuffer));
        cb->surface = t.tex.surface;
        cb->viewMip = 0;
        cb->viewFirstSlice = layer;
        cb->viewNumSlices = 1;
        GX2InitColorBufferRegs(cb.get());
    }
    return cb.get();
}
// HiZ: the depth hardware keeps each 8x8 block's nearest and farthest depth and drops hidden blocks before any pixel is
// tested or shaded. Off with nohiz.txt on the SD card. New on this console (build 152), so with a fuse: hizrun.txt is
// written before the first use and removed after 600 pictures; when it is still there at a start, the last run stopped
// with HiZ on, and nohiz.txt is written.
bool HizOn()
{
    static const bool s_f = [] {
        if (SwitchFile("nohiz.txt")) { Log("HiZ: off (nohiz.txt)"); return false; }
        if (CaneWiiU::IsCemu()) return true;   // (no coarse depth there to go wrong)
        const std::string sBase = CaneWiiU::GetPaths().base;
        if (SwitchFile("hizrun.txt"))
        {
            if (FILE* f = std::fopen((sBase + "/nohiz.txt").c_str(), "w")) std::fputs("1", f), std::fclose(f);
            std::remove((sBase + "/hizrun.txt").c_str());
            Log("HiZ: off, the last run stopped before its 600th picture with it on (nohiz.txt written)");
            return false;
        }
        if (FILE* f = std::fopen((sBase + "/hizrun.txt").c_str(), "w")) std::fputs("1", f), std::fclose(f);
        Log("HiZ: on");
        return true;
    }();
    return s_f;
}
void HizSurvived()
{
    if (HizOn()) std::remove((CaneWiiU::GetPaths().base + "/hizrun.txt").c_str());
}
// (renderbuffers only: they are never sampled, so never need their depths written out from the coarse copy)
void HizFor(Texture& t, GX2DepthBuffer* db)
{
    const GX2Surface& sf = t.tex.surface;
    if (t.target != GL_RENDERBUFFER || sf.depth != 1 || sf.width < 640 || !HizOn()) return;
    uint32_t cb = 0, align = 0;
    GX2CalcDepthBufferHiZInfo(db, &cb, &align);
    if (!cb) return;
    if (!t.hiz || t.hizSize < cb)
    {
        t.hiz = CaneWiiU::Releases() ? nullptr : GfxHeapAllocMEM1(cb, align);   // (a few tens of KB; kept)
        if (!t.hiz) t.hiz = GpuAlloc(cb, align);
        if (!t.hiz) return;
        t.hizSize = cb;
        std::memset(t.hiz, 0, cb);
        DCFlushRange(t.hiz, cb);
        Log("HiZ: %ux%u depth, %u bytes at %p", sf.width, sf.height, cb, t.hiz);
    }
    db->hiZPtr = t.hiz;
    db->hiZSize = cb;
    t.hizReleases = ~0u;
}
GX2DepthBuffer* DepthView(Texture& t, uint32_t layer)
{
    MoveToTargetHeap(t);
    if (!t.allocated || !t.depth || layer >= t.depthViews.size()) return nullptr;
    std::unique_ptr<GX2DepthBuffer>& db = t.depthViews[layer];
    if (!db)
    {
        db = std::make_unique<GX2DepthBuffer>();
        std::memset(db.get(), 0, sizeof(GX2DepthBuffer));
        db->surface = t.tex.surface;
        db->viewMip = 0;
        db->viewFirstSlice = layer;
        db->viewNumSlices = 1;
        db->depthClear = 1.0f;
        db->stencilClear = 0;
        HizFor(t, db.get());
        GX2InitDepthBufferRegs(db.get());
        GX2InitDepthBufferHiZEnable(db.get(), db->hiZPtr ? TRUE : FALSE);
    }
    return db.get();
}

// After the GPU drew into t: its colour / depth caches written back and the texture cache dropped, so sampling and
// copies see the pixels.
void FlushTarget(Texture* t)
{
    if (!t || !t->allocated) return;
    GX2Surface& s = t->tex.surface;
    GX2Invalidate(t->depth ? GX2_INVALIDATE_MODE_DEPTH_BUFFER : GX2_INVALIDATE_MODE_COLOR_BUFFER, s.image, s.imageSize);
    GX2Invalidate(GX2_INVALIDATE_MODE_TEXTURE, s.image, s.imageSize);
}

GX2TexClampMode Clamp(GLenum wrap)
{
    switch (wrap)
    {
    case GL_CLAMP_TO_EDGE: return GX2_TEX_CLAMP_MODE_CLAMP;
    case GL_MIRRORED_REPEAT: return GX2_TEX_CLAMP_MODE_MIRROR;
    case GL_CLAMP_TO_BORDER: return GX2_TEX_CLAMP_MODE_CLAMP_BORDER;
    default: return GX2_TEX_CLAMP_MODE_WRAP;
    }
}
void BuildSampler(GX2Sampler& s, const SamplerParams& p, bool integer)
{
    const bool magLinear = !integer && p.magFilter != GL_NEAREST;
    const bool minLinear = !integer && (p.minFilter == GL_LINEAR || p.minFilter == GL_LINEAR_MIPMAP_NEAREST || p.minFilter == GL_LINEAR_MIPMAP_LINEAR);
    GX2InitSampler(&s, GX2_TEX_CLAMP_MODE_WRAP, GX2_TEX_XY_FILTER_MODE_POINT);
    GX2InitSamplerClamping(&s, Clamp(p.wrapS), Clamp(p.wrapT), Clamp(p.wrapR));
    GX2TexAnisoRatio aniso = GX2_TEX_ANISO_RATIO_NONE;
    if (!integer && p.anisotropy >= 16.0f) aniso = GX2TexAnisoRatio(4);
    else if (!integer && p.anisotropy >= 8.0f) aniso = GX2TexAnisoRatio(3);
    else if (!integer && p.anisotropy >= 4.0f) aniso = GX2TexAnisoRatio(2);
    else if (!integer && p.anisotropy >= 2.0f) aniso = GX2TexAnisoRatio(1);
    GX2InitSamplerXYFilter(&s, magLinear ? GX2_TEX_XY_FILTER_MODE_LINEAR : GX2_TEX_XY_FILTER_MODE_POINT,
                           minLinear ? GX2_TEX_XY_FILTER_MODE_LINEAR : GX2_TEX_XY_FILTER_MODE_POINT, aniso);
    // (one level per texture: no mipmaps yet)
    GX2InitSamplerZMFilter(&s, GX2_TEX_Z_FILTER_MODE_POINT, GX2_TEX_MIP_FILTER_MODE_NONE);
}

// ------------------------------------------------------------------------------------------------ framebuffers
struct Attachment
{
    GLuint name = 0;
    bool renderbuffer = false;
    GLint layer = 0;
};
struct Framebuffer
{
    Attachment color, depth, stencil;
};
Table<Framebuffer> g_framebuffers;
Texture g_windowColor, g_windowDepth;   // framebuffer 0

Texture* Resolve(const Attachment& a)
{
    if (!a.name) return nullptr;
    Texture* t = a.renderbuffer ? g_renderbuffers.Get(a.name) : g_textures.Get(a.name);
    return t && t->allocated ? t : nullptr;
}
struct Target
{
    Texture* color = nullptr;
    Texture* depth = nullptr;
    uint32_t colorLayer = 0, depthLayer = 0;
    bool stencil = false;
    uint32_t width = 0, height = 0;
};
Target TargetOf(GLuint fbo)
{
    Target t;
    if (!fbo)
    {
        t.color = &g_windowColor;
        t.depth = &g_windowDepth;
        t.stencil = true;
    }
    else if (Framebuffer* f = g_framebuffers.Get(fbo))
    {
        t.color = Resolve(f->color);
        t.colorLayer = uint32_t(f->color.layer);
        t.depth = Resolve(f->depth);
        if (!t.depth) t.depth = Resolve(f->stencil);
        t.depthLayer = uint32_t(f->depth.name ? f->depth.layer : f->stencil.layer);
        t.stencil = t.depth != nullptr && (f->stencil.name != 0 || t.depth->internal == GL_DEPTH24_STENCIL8 || t.depth->internal == GL_DEPTH32F_STENCIL8);
    }
    const Texture* any = t.color ? t.color : t.depth;
    if (any)
    {
        t.width = any->tex.surface.width;
        t.height = any->tex.surface.height;
    }
    return t;
}

// ------------------------------------------------------------------------------------------------ CafeGLSL
struct Compiler
{
    OSDynLoad_Module module = nullptr;
    int api = 0;   // 2: Compile*Shader(src, log, len, flags); 3: Compile*Shader(src, mode, &shader, log, len, flags)
    void (*init)() = nullptr;
    const char* (*version)() = nullptr;
    void* compileVs = nullptr;
    void* compilePs = nullptr;
    void (*freeVs)(GX2VertexShader*) = nullptr;
    void (*freePs)(GX2PixelShader*) = nullptr;
} g_compiler;

bool LoadCompiler()
{
    if (g_compiler.api) return true;
    const char* const candidates[] = {"glslcompiler", "~/wiiu/libs/glslcompiler.rpl"};
    for (const char* name : candidates)
    {
        OSDynLoad_Module m = nullptr;
        if (OSDynLoad_Acquire(name, &m) != OS_DYNLOAD_OK || !m) continue;
        auto find = [&](const char* sym, void** out) { return OSDynLoad_FindExport(m, OS_DYNLOAD_EXPORT_FUNC, sym, out) == OS_DYNLOAD_OK && *out; };
        void *init = nullptr, *vs = nullptr, *ps = nullptr, *fvs = nullptr, *fps = nullptr, *ver = nullptr;
        if (!find("InitGLSLCompiler", &init) || !find("CompileVertexShader", &vs) || !find("CompilePixelShader", &ps) ||
            !find("FreeVertexShader", &fvs) || !find("FreePixelShader", &fps))
        {
            Log("CafeGLSL: %s lacks the compiler's exports", name);
            OSDynLoad_Release(m);
            continue;
        }
        find("GetGLSLCompilerVersion", &ver);
        g_compiler.module = m;
        g_compiler.init = reinterpret_cast<void (*)()>(init);
        g_compiler.version = reinterpret_cast<const char* (*)()>(ver);
        g_compiler.compileVs = vs;
        g_compiler.compilePs = ps;
        g_compiler.freeVs = reinterpret_cast<void (*)(GX2VertexShader*)>(fvs);
        g_compiler.freePs = reinterpret_cast<void (*)(GX2PixelShader*)>(fps);
        const char* v = g_compiler.version ? g_compiler.version() : nullptr;
        g_compiler.api = v && std::strncmp(v, "v0.3.", 5) == 0 ? 3 : 2;
        g_compiler.init();
        Log("CafeGLSL %s loaded from %s (API %d)", v ? v : "(no version)", name, g_compiler.api);
        return true;
    }
    Log("CafeGLSL: glslcompiler.rpl not found (Cemu: cafeLibs next to Cemu.exe; console: sd:/wiiu/libs)");
    return false;
}

GX2VertexShader* CompileVs(const std::string& src, std::string& log)
{
    char sz[4096] = {};
    GX2VertexShader* vs = nullptr;
    if (g_compiler.api == 3)
    {
        auto f = reinterpret_cast<uint32_t (*)(const char*, int, GX2VertexShader**, char*, int, int)>(g_compiler.compileVs);
        if (f(src.c_str(), 2, &vs, sz, int(sizeof(sz)), 0) == UINT32_MAX) vs = nullptr;
    }
    else
        vs = reinterpret_cast<GX2VertexShader* (*)(const char*, char*, int, int)>(g_compiler.compileVs)(src.c_str(), sz, int(sizeof(sz)), 0);
    log = sz;
    if (vs && vs->program)
    {
        Log("vertex shader: %u bytes", vs->size);
        DCFlushRange(vs->program, vs->size);
        GX2Invalidate(GX2_INVALIDATE_MODE_CPU_SHADER, vs->program, vs->size);
    }
    return vs;
}
GX2PixelShader* CompilePs(const std::string& src, std::string& log)
{
    char sz[4096] = {};
    GX2PixelShader* ps = nullptr;
    if (g_compiler.api == 3)
    {
        auto f = reinterpret_cast<uint32_t (*)(const char*, int, GX2PixelShader**, char*, int, int)>(g_compiler.compilePs);
        if (f(src.c_str(), 2, &ps, sz, int(sizeof(sz)), 0) == UINT32_MAX) ps = nullptr;
    }
    else
        ps = reinterpret_cast<GX2PixelShader* (*)(const char*, char*, int, int)>(g_compiler.compilePs)(src.c_str(), sz, int(sizeof(sz)), 0);
    log = sz;
    if (ps && ps->program)
    {
        Log("pixel shader: %u bytes; resources 0x%x, exports 0x%x, inputs 0x%x 0x%x (%u), masks 0x%x 0x%x, depth control 0x%x", ps->size, ps->regs.sq_pgm_resources_ps,
            ps->regs.sq_pgm_exports_ps, ps->regs.spi_ps_in_control_0, ps->regs.spi_ps_in_control_1, ps->regs.num_spi_ps_input_cntl, ps->regs.cb_shader_mask,
            ps->regs.cb_shader_control, ps->regs.db_shader_control);
        DCFlushRange(ps->program, ps->size);
        GX2Invalidate(GX2_INVALIDATE_MODE_CPU_SHADER, ps->program, ps->size);
    }
    return ps;
}

// ------------------------------------------------------------------------------------------------ GLSL rewrites
bool IsIdent(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; }
std::string Trim(const std::string& s)
{
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r')) ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r')) --b;
    return s.substr(a, b - a);
}
std::vector<std::string> SplitLines(const std::string& s)
{
    std::vector<std::string> lines;
    size_t i = 0;
    while (i <= s.size())
    {
        size_t j = s.find('\n', i);
        if (j == std::string::npos)
        {
            if (i < s.size()) lines.push_back(s.substr(i));
            break;
        }
        lines.push_back(s.substr(i, j - i));
        i = j + 1;
    }
    for (std::string& l : lines)
        if (!l.empty() && l.back() == '\r') l.pop_back();
    return lines;
}
std::string Join(const std::vector<std::string>& lines)
{
    std::string s;
    for (const std::string& l : lines) s += l, s += '\n';
    return s;
}
// (a line without its // comment)
std::string Code(const std::string& line)
{
    const size_t i = line.find("//");
    return i == std::string::npos ? line : line.substr(0, i);
}

// The preprocessor's conditionals, evaluated with the #defines seen so far: the inactive lines are dropped (gx2gl's
// rewrites and ours read declarations line by line and would see both branches).
struct CondEval
{
    const std::map<std::string, std::string>& defs;
    const std::string& s;
    size_t i = 0;
    void Ws()
    {
        while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) ++i;
    }
    bool Eat(const char* tok)
    {
        Ws();
        const size_t n = std::strlen(tok);
        if (s.compare(i, n, tok) == 0)
        {
            i += n;
            return true;
        }
        return false;
    }
    std::string Ident()
    {
        Ws();
        size_t j = i;
        while (j < s.size() && IsIdent(s[j])) ++j;
        std::string id = s.substr(i, j - i);
        i = j;
        return id;
    }
    long Value(const std::string& id, int depth = 0)
    {
        auto it = defs.find(id);
        if (it == defs.end()) return 0;
        const std::string v = Trim(it->second);
        if (v.empty()) return 1;
        if (depth < 4 && !v.empty() && !std::isdigit(static_cast<unsigned char>(v[0]))) return Value(v, depth + 1);
        return std::strtol(v.c_str(), nullptr, 0);
    }
    long Primary()
    {
        Ws();
        if (Eat("!")) return !Primary();
        if (Eat("("))
        {
            long v = Or();
            Eat(")");
            return v;
        }
        if (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i])))
        {
            char* end = nullptr;
            long v = std::strtol(s.c_str() + i, &end, 0);
            i = size_t(end - s.c_str());
            while (i < s.size() && (s[i] == 'u' || s[i] == 'U' || s[i] == 'l' || s[i] == 'L')) ++i;
            return v;
        }
        std::string id = Ident();
        if (id == "defined")
        {
            const bool paren = Eat("(");
            std::string name = Ident();
            if (paren) Eat(")");
            return defs.count(name) ? 1 : 0;
        }
        return Value(id);
    }
    long Rel()
    {
        long a = Primary();
        for (;;)
        {
            if (Eat("==")) a = a == Primary();
            else if (Eat("!=")) a = a != Primary();
            else if (Eat(">=")) a = a >= Primary();
            else if (Eat("<=")) a = a <= Primary();
            else if (Eat(">")) a = a > Primary();
            else if (Eat("<")) a = a < Primary();
            else return a;
        }
    }
    long And()
    {
        long a = Rel();
        while (Eat("&&")) a = Rel() && a;
        return a;
    }
    long Or()
    {
        long a = And();
        while (Eat("||")) a = And() || a;
        return a;
    }
};

std::string Preprocess(const std::string& src)
{
    std::map<std::string, std::string> defs = {{"CANE_GX2", "1"}};   // (glob.frag: forms for this GPU)
    struct Frame
    {
        bool parentActive, active, taken;
    };
    std::vector<Frame> stack;
    bool active = true;
    std::vector<std::string> out;
    for (const std::string& line : SplitLines(src))
    {
        const std::string t = Trim(line);
        if (!t.empty() && t[0] == '#')
        {
            std::string d = Trim(t.substr(1));
            size_t sp = 0;
            while (sp < d.size() && IsIdent(d[sp])) ++sp;
            const std::string kw = d.substr(0, sp);
            const std::string rest = Trim(Code(d.substr(sp)));
            auto eval = [&](const std::string& e) { CondEval c{defs, e}; return c.Or() != 0; };
            if (kw == "ifdef" || kw == "ifndef" || kw == "if")
            {
                bool cond = kw == "if" ? eval(rest) : (defs.count(rest) != 0) == (kw == "ifdef");
                stack.push_back({active, active && cond, cond});
                active = stack.back().active;
                out.emplace_back();
                continue;
            }
            if (kw == "elif" && !stack.empty())
            {
                Frame& f = stack.back();
                const bool cond = !f.taken && eval(rest);
                f.active = f.parentActive && cond;
                f.taken = f.taken || cond;
                active = f.active;
                out.emplace_back();
                continue;
            }
            if (kw == "else" && !stack.empty())
            {
                Frame& f = stack.back();
                f.active = f.parentActive && !f.taken;
                f.taken = true;
                active = f.active;
                out.emplace_back();
                continue;
            }
            if (kw == "endif" && !stack.empty())
            {
                active = stack.back().parentActive;
                stack.pop_back();
                out.emplace_back();
                continue;
            }
            if (active && kw == "define")
            {
                size_t n = 0;
                while (n < rest.size() && IsIdent(rest[n])) ++n;
                defs[rest.substr(0, n)] = n < rest.size() && rest[n] != '(' ? rest.substr(n) : std::string();
            }
            if (active && kw == "undef") defs.erase(rest);
        }
        out.push_back(active ? line : std::string());
    }
    return Join(out);
}

// Replaces whole-word occurrences of `from` with `to`.
void ReplaceWord(std::string& s, const std::string& from, const std::string& to)
{
    size_t i = 0;
    while ((i = s.find(from, i)) != std::string::npos)
    {
        const bool left = i == 0 || !IsIdent(s[i - 1]);
        const bool right = i + from.size() >= s.size() || !IsIdent(s[i + from.size()]);
        if (left && right)
        {
            s.replace(i, from.size(), to);
            i += to.size();
        }
        else
            i += from.size();
    }
}

// What a stage's rewrite learned: the samplers' GL units (their layout bindings) and texture targets, and the vertex
// inputs' locations.
struct StageInfo
{
    std::map<std::string, int> samplerUnit;
    std::map<std::string, GLenum> samplerTarget;
    std::map<std::string, int> inputLocation;
};

GLenum SamplerTarget(const std::string& type)
{
    if (type.find("Buffer") != std::string::npos) return kTextureBuffer;
    if (type.find("2DArray") != std::string::npos) return GL_TEXTURE_2D_ARRAY;
    return GL_TEXTURE_2D;
}

std::string RewriteStage(const std::string& source, GLenum stage, StageInfo& info)
{
    std::string src = Preprocess(source);
    std::vector<std::string> lines = SplitLines(src);
    std::vector<std::string> bufferSamplers;
    int nextSlot = 0;
    for (std::string& line : lines)
    {
        const std::string code = Code(line);
        // sampler declarations: "[layout(binding = N)] uniform [precision] TYPE NAME;"
        size_t u = code.find("uniform");
        if (u != std::string::npos && code.find("sampler") != std::string::npos && code.find('(', u) == std::string::npos)
        {
            std::vector<std::string> tok;
            std::string cur;
            for (char c : code.substr(u))
            {
                if (IsIdent(c)) cur += c;
                else if (!cur.empty()) tok.push_back(cur), cur.clear();
            }
            if (!cur.empty()) tok.push_back(cur);
            std::string type, name;
            for (size_t k = 1; k + 1 < tok.size(); ++k)
                if (tok[k].find("sampler") != std::string::npos)
                {
                    type = tok[k];
                    name = tok[k + 1];
                    break;
                }
            if (!type.empty())
            {
                int unit = -1;
                const size_t lb = code.find("binding");
                if (lb != std::string::npos && lb < u)
                {
                    size_t eq = code.find('=', lb);
                    if (eq != std::string::npos) unit = std::atoi(code.c_str() + eq + 1);
                    // the layout dropped: gx2gl gives the sampler a GX2 slot; the GL unit is kept here
                    const size_t l0 = code.rfind("layout", lb);
                    const size_t l1 = code.find(')', lb);
                    if (l0 != std::string::npos && l1 != std::string::npos) line = line.substr(0, l0) + line.substr(l1 + 1);
                }
                // a GX2 slot of its own (gx2gl skips declarations with a precision qualifier, and CafeGLSL would put
                // every such sampler on slot 0)
                line = "layout(binding = " + std::to_string(nextSlot++) + ") " + Trim(line);
                info.samplerUnit[name] = unit < 0 ? 0 : unit;
                info.samplerTarget[name] = SamplerTarget(type);
                if (type.find("samplerBuffer") != std::string::npos) bufferSamplers.push_back(name);
            }
        }
        // vertex inputs' explicit locations
        if (stage == GL_VERTEX_SHADER && code.find("location") != std::string::npos)
        {
            const size_t lp = code.find("location"), rp = code.find(')', lp);
            const size_t in = rp == std::string::npos ? std::string::npos : code.find(" in ", rp);
            if (in != std::string::npos)
            {
                const size_t eq = code.find('=', lp);
                const int loc = eq != std::string::npos ? std::atoi(code.c_str() + eq + 1) : 0;
                size_t semi = code.find(';', in);
                if (semi != std::string::npos)
                {
                    size_t e = semi;
                    while (e > 0 && !IsIdent(code[e - 1])) --e;
                    size_t b = e;
                    while (b > 0 && IsIdent(code[b - 1])) --b;
                    info.inputLocation[code.substr(b, e - b)] = loc;
                }
            }
        }
    }
    src = Join(lines);
    if (!bufferSamplers.empty())
    {
        // the texture buffers as 2D textures 1024 texels wide; the functions taking them as parameters change with them
        ReplaceWord(src, "usamplerBuffer", "usampler2D");
        ReplaceWord(src, "isamplerBuffer", "isampler2D");
        ReplaceWord(src, "samplerBuffer", "sampler2D");
        // texelFetch on a buffer sampler (or a parameter of one: the functions' "highp usampler2D t")
        std::vector<std::string> names = bufferSamplers;
        for (const char* type : {"usampler2D", "isampler2D"})
        {
            size_t i = 0;
            while ((i = src.find(type, i)) != std::string::npos)
            {
                i += std::strlen(type);
                size_t j = i;
                while (j < src.size() && (src[j] == ' ' || src[j] == '\t')) ++j;
                size_t k = j;
                while (k < src.size() && IsIdent(src[k])) ++k;
                if (k > j) names.push_back(src.substr(j, k - j));
            }
        }
        std::sort(names.begin(), names.end());
        names.erase(std::unique(names.begin(), names.end()), names.end());
        size_t i = 0;
        while ((i = src.find("texelFetch", i)) != std::string::npos)
        {
            size_t j = i + 10;
            while (j < src.size() && (src[j] == ' ' || src[j] == '\t')) ++j;
            if (j >= src.size() || src[j] != '(' || (i > 0 && IsIdent(src[i - 1])))
            {
                i = j;
                continue;
            }
            size_t a = j + 1;
            while (a < src.size() && (src[a] == ' ' || src[a] == '\t')) ++a;
            size_t b = a;
            while (b < src.size() && IsIdent(src[b])) ++b;
            if (std::binary_search(names.begin(), names.end(), src.substr(a, b - a))) src.replace(i, 10, "caneTexelB");
            i = j;
        }
        const char* swap = g_tboSwap ? "    v = (v >> 24) | ((v >> 8) & 0xFF00u) | ((v << 8) & 0xFF0000u) | (v << 24);\n" : "";
        const std::string helper = std::string("uvec4 caneTexelB(highp usampler2D t, int i)\n{\n    uvec4 v = texelFetch(t, ivec2(i & 1023, i >> 10), 0);\n") +
                                   swap + "    return v;\n}\n";
        // after the #version line and the prefix's directives (gx2gl puts its #extension lines after #version)
        std::vector<std::string> ls = SplitLines(src);
        size_t at = 0;
        for (size_t n = 0; n < ls.size(); ++n)
        {
            const std::string t = Trim(ls[n]);
            if (t.empty() || t[0] == '#' || t.rfind("//", 0) == 0) at = n + 1;
            else break;
        }
        ls.insert(ls.begin() + long(at), helper);
        src = Join(ls);
    }
    if (stage == GL_VERTEX_SHADER)
    {
        // y negated after the program's own main (see the design notes above)
        size_t i = 0;
        bool found = false;
        while ((i = src.find("void", i)) != std::string::npos)
        {
            size_t j = i + 4;
            while (j < src.size() && (src[j] == ' ' || src[j] == '\t' || src[j] == '\n')) ++j;
            if (src.compare(j, 4, "main") == 0 && (j + 4 >= src.size() || !IsIdent(src[j + 4])) && (i == 0 || !IsIdent(src[i - 1])))
            {
                src.replace(j, 4, "cane_main");
                found = true;
                break;
            }
            i = j;
        }
        if (found) src += "\nvoid main()\n{\n    cane_main();\n    gl_Position.y = -gl_Position.y;\n}\n";
    }
    return src;
}

// Varyings declared without a location, given the vertex outputs' order: "[flat|noperspective|smooth|centroid]* (in|out) TYPE NAME;"
struct Varying
{
    size_t line;
    std::string name;
};
std::vector<Varying> FindVaryings(const std::vector<std::string>& lines, const char* storage)
{
    std::vector<Varying> v;
    int depth = 0;
    for (size_t n = 0; n < lines.size(); ++n)
    {
        const std::string code = Code(lines[n]);
        if (depth == 0 && code.find("layout") == std::string::npos)
        {
            std::vector<std::string> tok;
            std::string cur;
            for (char c : code)
            {
                if (IsIdent(c)) cur += c;
                else
                {
                    if (!cur.empty()) tok.push_back(cur), cur.clear();
                    if (c == ';' || c == '[' || c == '(' || c == '=') tok.push_back(std::string(1, c));
                }
            }
            size_t k = 0;
            while (k < tok.size() && (tok[k] == "flat" || tok[k] == "noperspective" || tok[k] == "smooth" || tok[k] == "centroid")) ++k;
            if (tok.size() == k + 4 && tok[k] == storage && tok[k + 3] == ";")
                v.push_back({n, tok[k + 2]});
        }
        for (char c : code)
        {
            if (c == '{') ++depth;
            else if (c == '}') --depth;
        }
    }
    return v;
}
void AssignVaryings(std::string& vs, std::string& fs)
{
    std::vector<std::string> vl = SplitLines(vs), fl = SplitLines(fs);
    std::vector<Varying> outs = FindVaryings(vl, "out"), ins = FindVaryings(fl, "in");
    std::map<std::string, int> loc;
    int next = 0;
    for (const Varying& o : outs)
    {
        loc[o.name] = next;
        vl[o.line] = "layout(location = " + std::to_string(next++) + ") " + vl[o.line];
    }
    for (const Varying& i : ins)
    {
        auto it = loc.find(i.name);
        const int l = it != loc.end() ? it->second : next++;
        fl[i.line] = "layout(location = " + std::to_string(l) + ") " + fl[i.line];
    }
    // the fragment stage's one output on render target 0
    for (const Varying& o : FindVaryings(fl, "out"))
    {
        fl[o.line] = "layout(location = 0) " + fl[o.line];
        break;
    }
    vs = Join(vl);
    fs = Join(fl);
}

void DumpSource(const char* what, const std::string& src, const std::string& log)
{
    static int s_n = 0;
    char path[256];
    std::snprintf(path, sizeof(path), "%s/shaderfail%d.txt", CaneWiiU::GetPaths().base.c_str(), s_n++);
    if (FILE* f = std::fopen(path, "w"))
    {
        std::fprintf(f, "// %s\n// log: %s\n%s", what, log.c_str(), src.c_str());
        std::fclose(f);
    }
    Log("%s failed (%s): %.600s", what, path, log.c_str());
}

// (SD wiiu/sly2/dumpshaders.txt: every program's sources as compiled, shader_<what>.vert / .frag)
void DumpIfAsked(const char* what, const std::string& vs, const std::string& fs)
{
    static const bool s_dump = [] {
        FILE* f = std::fopen((CaneWiiU::GetPaths().base + "/dumpshaders.txt").c_str(), "r");
        if (f) std::fclose(f);
        return f != nullptr;
    }();
    if (!s_dump) return;
    std::string name = what;
    for (char& c : name)
        if (!IsIdent(c)) c = '_';
    for (int stage = 0; stage < 2; ++stage)
        if (FILE* f = std::fopen((CaneWiiU::GetPaths().base + "/shader_" + name + (stage ? ".frag" : ".vert")).c_str(), "w"))
        {
            const std::string& src = stage ? fs : vs;
            std::fwrite(src.data(), 1, src.size(), f);
            std::fclose(f);
        }
}

// (SD wiiu/sly2/override_<what>.vert / .frag: a stage's source replaced, for experiments)
void OverrideIfPresent(const char* what, std::string& vs, std::string& fs)
{
    std::string name = what;
    for (char& c : name)
        if (!IsIdent(c)) c = '_';
    for (int stage = 0; stage < 2; ++stage)
        if (FILE* f = std::fopen((CaneWiiU::GetPaths().base + "/override_" + name + (stage ? ".frag" : ".vert")).c_str(), "rb"))
        {
            std::string src;
            char buf[4096];
            for (size_t n; (n = std::fread(buf, 1, sizeof(buf), f)) > 0;) src.append(buf, n);
            std::fclose(f);
            (stage ? fs : vs) = src;
            Log("%s: %s source overridden from the SD card", what, stage ? "fragment" : "vertex");
        }
}

// ------------------------------------------------------------------------------------------------ programs
struct Shader
{
    GLenum type = 0;
    std::string source;
};
Table<Shader> g_shaders;

struct Uniform
{
    std::string name;
    GX2ShaderVarType type = GX2_SHADER_VAR_TYPE_FLOAT;
    uint32_t count = 1;
    int32_t offset[2] = {-1, -1};   // bytes in the stage's block
    bool sampler = false;
    int32_t slot[2] = {-1, -1};     // sampler slots
    bool run = false;               // (one of a run's own values: RunDraw)
    GLenum target = GL_TEXTURE_2D;
    int unit = 0;
};
struct Program
{
    bool edges = false;         // (celborder.vert: quads of six vertices)
    std::vector<GLuint> shaders;
    bool linked = false;
    std::string log;
    GX2VertexShader* vs = nullptr;
    GX2PixelShader* ps = nullptr;
    std::vector<Uniform> uniforms;
    std::unordered_map<std::string, int> byName;
    std::vector<uint32_t> block[2];   // the stages' uniform blocks (words as the GPU reads them)
    uint32_t blockLocation[2] = {15, 15};
    bool dirty[2] = {true, true};
    void* copy[2] = {};
    uint32_t copySerial[2] = {};
    std::vector<int> samplers;   // uniforms that are samplers
    // (the runs' kept states, RunDraw: the blocks made this frame by the run's own values, and what else they hold)
    uint32_t baseSerial = 1;       // counts the changes of the values that are not a run's own
    uint32_t runMask[2] = {};      // a run's values each stage reads (as RunVals packs them)
    bool runKnown = false;
    struct RunBlock { uint32_t vals = 0, serial = 0, base = 0; void* p = nullptr; };
    RunBlock runBlocks[2][32];
    int attribLocation[kMaxAttribs];   // GL attribute index -> GX2 location (-1: the stage does not read it)
    uint32_t attribMask = 0;
    bool integerAttrib[kMaxAttribs] = {};
    void Release()
    {
        if (vs && g_compiler.freeVs) g_compiler.freeVs(vs);
        edges = false;
        if (ps && g_compiler.freePs) g_compiler.freePs(ps);
        vs = nullptr;
        ps = nullptr;
    }
    ~Program() { Release(); }
};
Table<Program> g_programs;

bool IsIntType(GX2ShaderVarType t)
{
    return t == GX2_SHADER_VAR_TYPE_INT || t == GX2_SHADER_VAR_TYPE_INT2 || t == GX2_SHADER_VAR_TYPE_INT3 || t == GX2_SHADER_VAR_TYPE_INT4 ||
           t == GX2_SHADER_VAR_TYPE_UINT || t == GX2_SHADER_VAR_TYPE_UINT2 || t == GX2_SHADER_VAR_TYPE_UINT3 || t == GX2_SHADER_VAR_TYPE_UINT4 ||
           t == GX2_SHADER_VAR_TYPE_BOOL || t == GX2_SHADER_VAR_TYPE_BOOL2 || t == GX2_SHADER_VAR_TYPE_BOOL3 || t == GX2_SHADER_VAR_TYPE_BOOL4;
}
// words a single value fills, its column count (matrices) and the stride between array elements, in bytes
void TypeShape(GX2ShaderVarType t, uint32_t& rows, uint32_t& cols)
{
    cols = 1;
    switch (t)
    {
    case GX2_SHADER_VAR_TYPE_FLOAT2: case GX2_SHADER_VAR_TYPE_INT2: case GX2_SHADER_VAR_TYPE_UINT2: case GX2_SHADER_VAR_TYPE_BOOL2: rows = 2; break;
    case GX2_SHADER_VAR_TYPE_FLOAT3: case GX2_SHADER_VAR_TYPE_INT3: case GX2_SHADER_VAR_TYPE_UINT3: case GX2_SHADER_VAR_TYPE_BOOL3: rows = 3; break;
    case GX2_SHADER_VAR_TYPE_FLOAT4: case GX2_SHADER_VAR_TYPE_INT4: case GX2_SHADER_VAR_TYPE_UINT4: case GX2_SHADER_VAR_TYPE_BOOL4: rows = 4; break;
    case GX2_SHADER_VAR_TYPE_FLOAT2X2: rows = 2, cols = 2; break;
    case GX2_SHADER_VAR_TYPE_FLOAT3X3: rows = 3, cols = 3; break;
    case GX2_SHADER_VAR_TYPE_FLOAT4X4: rows = 4, cols = 4; break;
    case GX2_SHADER_VAR_TYPE_FLOAT2X3: rows = 3, cols = 2; break;
    case GX2_SHADER_VAR_TYPE_FLOAT2X4: rows = 4, cols = 2; break;
    case GX2_SHADER_VAR_TYPE_FLOAT3X2: rows = 2, cols = 3; break;
    case GX2_SHADER_VAR_TYPE_FLOAT3X4: rows = 4, cols = 3; break;
    case GX2_SHADER_VAR_TYPE_FLOAT4X2: rows = 2, cols = 4; break;
    case GX2_SHADER_VAR_TYPE_FLOAT4X3: rows = 3, cols = 4; break;
    default: rows = 1; break;
    }
}
uint32_t ElementStride(GX2ShaderVarType t)
{
    uint32_t rows, cols;
    TypeShape(t, rows, cols);
    return cols * 16;
}

std::string BaseName(const std::string& name, uint32_t* element = nullptr)
{
    if (element) *element = 0;
    const size_t b = name.rfind('[');
    if (b == std::string::npos || name.back() != ']') return name;
    if (element) *element = uint32_t(std::atoi(name.c_str() + b + 1));
    return name.substr(0, b);
}

void AddUniforms(Program& p, int stage, const GX2UniformVar* vars, uint32_t count, GX2ShaderMode mode)
{
    for (uint32_t i = 0; i < count; ++i)
    {
        const GX2UniformVar& v = vars[i];
        if (v.block >= 0) continue;   // (a named uniform block's member: the game's programs have none)
        const std::string name = BaseName(v.name ? v.name : "");
        auto it = p.byName.find(name);
        int index;
        if (it == p.byName.end())
        {
            index = int(p.uniforms.size());
            p.uniforms.emplace_back();
            p.uniforms.back().name = name;
            p.uniforms.back().type = v.type;
            p.uniforms.back().count = std::max<uint32_t>(v.count, 1);
            p.byName[name] = index;
        }
        else
            index = it->second;
        Uniform& u = p.uniforms[size_t(index)];
        u.offset[stage] = int32_t(mode == GX2_SHADER_MODE_UNIFORM_BLOCK ? v.offset : v.offset * 4);
        const uint32_t end = uint32_t(u.offset[stage]) + ElementStride(v.type) * std::max<uint32_t>(v.count, 1);
        if (p.block[stage].size() * 4 < end) p.block[stage].resize(Align(end, 16) / 4, 0);
    }
}
void AddSamplers(Program& p, int stage, const GX2SamplerVar* vars, uint32_t count, const StageInfo& info)
{
    for (uint32_t i = 0; i < count; ++i)
    {
        const std::string name = BaseName(vars[i].name ? vars[i].name : "");
        auto it = p.byName.find(name);
        int index;
        if (it == p.byName.end())
        {
            index = int(p.uniforms.size());
            p.uniforms.emplace_back();
            Uniform& u = p.uniforms.back();
            u.name = name;
            u.sampler = true;
            auto unit = info.samplerUnit.find(name);
            u.unit = unit != info.samplerUnit.end() ? unit->second : 0;
            auto target = info.samplerTarget.find(name);
            u.target = target != info.samplerTarget.end() ? target->second : GL_TEXTURE_2D;
            p.byName[name] = index;
            p.samplers.push_back(index);
        }
        else
            index = it->second;
        p.uniforms[size_t(index)].sampler = true;
        p.uniforms[size_t(index)].slot[stage] = int32_t(vars[i].location);
    }
}

bool Link(Program& p, const std::string& vsSource, const std::string& fsSource, const char* what)
{
    p.Release();
    p.uniforms.clear();
    p.byName.clear();
    p.samplers.clear();
    p.block[0].clear();
    p.block[1].clear();
    p.linked = false;
    if (!g_compiler.api)
    {
        p.log = "CafeGLSL is not loaded";
        return false;
    }
    StageInfo vi, fi;
    std::string vs = RewriteStage(vsSource, GL_VERTEX_SHADER, vi), fs = RewriteStage(fsSource, GL_FRAGMENT_SHADER, fi);
    // (CafeGLSL has no storage blocks, and stalls on some instead of failing)
    for (const std::string* src : {&vs, &fs})
        for (const std::string& line : SplitLines(*src))
        {
            const std::string code = Code(line);
            if (code.find("std430") != std::string::npos || code.find("std140") != std::string::npos ||
                (code.find(" buffer ") != std::string::npos && code.find('{') != std::string::npos))
            {
                p.log = "storage or uniform block: " + Trim(code);
                Log("%s refused: %s", what, p.log.c_str());
                return false;
            }
        }
    AssignVaryings(vs, fs);
    char err[1024] = {};
    char* pvs = gx2gl_prepare_shader_source_for_cafeglsl_ex(vs.c_str(), GL_VERTEX_SHADER, err, int(sizeof(err)));
    if (!pvs)
    {
        p.log = std::string("vertex rewrite: ") + err;
        DumpSource(what, vs, p.log);
        return false;
    }
    char* pfs = gx2gl_prepare_shader_source_for_cafeglsl_ex(fs.c_str(), GL_FRAGMENT_SHADER, err, int(sizeof(err)));
    if (!pfs)
    {
        std::free(pvs);
        p.log = std::string("fragment rewrite: ") + err;
        DumpSource(what, fs, p.log);
        return false;
    }
    vs = pvs;
    fs = pfs;
    std::free(pvs);
    std::free(pfs);
    DumpIfAsked(what, vs, fs);
    OverrideIfPresent(what, vs, fs);
    std::string log;
    p.vs = CompileVs(vs, log);
    if (!p.vs)
    {
        p.log = "vertex: " + log;
        DumpSource(what, vs, p.log);
        return false;
    }
    p.ps = CompilePs(fs, log);
    if (!p.ps)
    {
        p.log = "fragment: " + log;
        DumpSource(what, fs, p.log);
        p.Release();
        return false;
    }
    g_shaderMode = p.vs->mode;
    AddUniforms(p, 0, p.vs->uniformVars, p.vs->uniformVarCount, p.vs->mode);
    AddUniforms(p, 1, p.ps->uniformVars, p.ps->uniformVarCount, p.ps->mode);
    AddSamplers(p, 0, p.vs->samplerVars, p.vs->samplerVarCount, vi);
    AddSamplers(p, 1, p.ps->samplerVars, p.ps->samplerVarCount, fi);
    for (int stage = 0; stage < 2; ++stage)
    {
        const GX2UniformBlock* blocks = stage ? p.ps->uniformBlocks : p.vs->uniformBlocks;
        const uint32_t cblock = stage ? p.ps->uniformBlockCount : p.vs->uniformBlockCount;
        for (uint32_t i = 0; i < cblock; ++i)
            if (!blocks[i].name || !blocks[i].name[0]) p.blockLocation[stage] = blocks[i].offset;
        p.dirty[stage] = true;
        p.copy[stage] = nullptr;
    }
    // vertex inputs: GL index (the layout location) -> the GX2 location
    for (int& l : p.attribLocation) l = -1;
    p.attribMask = 0;
    for (uint32_t i = 0; i < p.vs->attribVarCount; ++i)
    {
        const GX2AttribVar& a = p.vs->attribVars[i];
        const std::string name = a.name ? a.name : "";
        auto it = vi.inputLocation.find(name);
        const int index = it != vi.inputLocation.end() ? it->second : int(a.location);
        if (index < 0 || index >= int(kMaxAttribs)) continue;
        p.attribLocation[index] = int(a.location);
        p.attribMask |= 1u << index;
        p.integerAttrib[index] = IsIntType(a.type);
    }
    p.linked = true;
    p.log.clear();
    std::string list;
    for (int index : p.samplers)
    {
        const Uniform& u = p.uniforms[size_t(index)];
        char sz[96];
        std::snprintf(sz, sizeof(sz), " %s(unit %d, vs %d, ps %d)", u.name.c_str(), u.unit, int(u.slot[0]), int(u.slot[1]));
        list += sz;
    }
    Log("%s: mode %d, blocks at %u / %u (%zu / %zu bytes), samplers:%s", what, int(p.vs->mode), p.blockLocation[0], p.blockLocation[1],
        p.block[0].size() * 4, p.block[1].size() * 4, list.c_str());
    p.edges = vsSource.find("EDGESKIN SKIN(") != std::string::npos;
    return true;
}

// ------------------------------------------------------------------------------------------------ GL state
struct Attrib
{
    bool enabled = false, normalized = false, integer = false;
    GLint size = 4;
    GLenum type = GL_FLOAT;
    GLsizei stride = 0;
    uint32_t offset = 0;
    GLuint buffer = 0;
    GLuint divisor = 0;
};
struct VertexArray
{
    Attrib a[kMaxAttribs];
    GLuint element = 0;
};
Table<VertexArray> g_vaos;
VertexArray g_defaultVao;

struct Query
{
    GLenum target = 0;
};
Table<Query> g_queries;

struct Unit
{
    GLuint tex2D = 0, tex2DArray = 0, texBuffer = 0, sampler = 0;
};

struct State
{
    // bindings
    GLuint program = 0, vao = 0, drawFbo = 0, readFbo = 0, renderbuffer = 0;
    GLuint arrayBuffer = 0, copyRead = 0, copyWrite = 0, uniformBuffer = 0, storageBuffer = 0, indirectBuffer = 0,
           textureBuffer = 0, pixelPack = 0, pixelUnpack = 0;
    unsigned activeUnit = 0;
    Unit units[kMaxUnits];
    float generic[kMaxAttribs][4] = {};
    // fixed function
    bool blend = false, depthTest = false, stencilTest = false, cull = false, scissorTest = false;
    GLenum blendSrcRgb = GL_ONE, blendDstRgb = GL_ZERO, blendSrcA = GL_ONE, blendDstA = GL_ZERO;
    GLenum blendEqRgb = GL_FUNC_ADD, blendEqA = GL_FUNC_ADD;
    float blendColor[4] = {};
    GLenum depthFunc = GL_LESS;
    bool depthMask = true;
    bool colorMask[4] = {true, true, true, true};
    GLenum stencilFunc[2] = {GL_ALWAYS, GL_ALWAYS};
    GLint stencilRef[2] = {};
    GLuint stencilValueMask[2] = {0xFF, 0xFF}, stencilWriteMask[2] = {0xFF, 0xFF};
    GLenum stencilFail[2] = {GL_KEEP, GL_KEEP}, stencilZFail[2] = {GL_KEEP, GL_KEEP}, stencilZPass[2] = {GL_KEEP, GL_KEEP};
    GLenum cullFace = GL_BACK, frontFace = GL_CCW;
    GLint viewport[4] = {};
    GLint scissor[4] = {};
    float depthNear = 0.0f, depthFar = 1.0f;
    bool halfZ = false;
    float clearColor[4] = {};
    float clearDepth = 1.0f;
    GLint clearStencil = 0;
    float lineWidth = 1.0f;
    GLint unpackAlignment = 4, unpackRowLength = 0, packAlignment = 4, packRowLength = 0;
} s;

// what changed since the GPU's state was last set
bool g_dirty = true;

// The GX2 state cache. A GX2 call costs the console's CPU far more than Cemu's (the GX2 calls were ~17 % of a level's
// frame, Validate setting every state before every draw): what a draw sets is compared with what the last one set, and
// only changes go to GX2. Cleared whenever g_dirty is set (a new frame, the context state restored, internal quads,
// clears and blits, which set GX2 state of their own).
struct GXCACHE
{
    uint32_t fixed[64];
    unsigned cfixed = 0;
    uint32_t group[12][12];   // (each GX2 call of ApplyFixed: what it was last given)
    uint32_t groupValid = 0;
    GX2Texture tex[2][kMaxUnits * 2];
    bool texValid[2][kMaxUnits * 2];
    const GX2Texture* texLast[2][kMaxUnits * 2];
    uint32_t texSerial[2][kMaxUnits * 2];
    GX2Sampler sampler[2][kMaxUnits * 2];
    bool samplerValid[2][kMaxUnits * 2];
    const void* attribData[16];
    uint32_t attribSize[16], attribStride[16];
    const GX2FetchShader* fetch;
    const void* block[2];
    uint32_t blockSize[2], blockLocation[2];
};
GXCACHE g_gx;
void ResetGxCache()
{
    g_gx.cfixed = 0;
    g_gx.groupValid = 0;
    std::memset(g_gx.texValid, 0, sizeof(g_gx.texValid));
    std::memset(g_gx.samplerValid, 0, sizeof(g_gx.samplerValid));
    std::memset(g_gx.attribData, 0, sizeof(g_gx.attribData));
    g_gx.fetch = nullptr;
    g_gx.block[0] = g_gx.block[1] = nullptr;
}
// (a few words compared in place: the calls of memcmp were half the check's time)
template <class T> inline bool SameWords(const T& a, const T& b)
{
    static_assert(sizeof(T) % 4 == 0);
    const uint32_t* pa = reinterpret_cast<const uint32_t*>(&a);
    const uint32_t* pb = reinterpret_cast<const uint32_t*>(&b);
    for (size_t i = 0; i < sizeof(T) / 4; ++i)
        if (pa[i] != pb[i]) return false;
    return true;
}
// (true when the texture or sampler differs from what the slot has: then it is noted as the slot's)
bool TextureChanged(int stage, uint32_t slot, const GX2Texture* t)
{
    if (slot >= kMaxUnits * 2 || !t) return true;
    // (what GX2 sends for a texture: its registers and the image and mipmap addresses)
    GX2Texture& c = g_gx.tex[stage][slot];
    // (the same texture as set last, by its address: its registers change only in InitTextureRegs, which counts)
    const GX2Texture*& last = g_gx.texLast[stage][slot];
    if (g_gx.texValid[stage][slot] && last == t && g_gx.texSerial[stage][slot] == g_texRegsSerial && c.surface.image == t->surface.image) return false;
    last = t, g_gx.texSerial[stage][slot] = g_texRegsSerial;
    if (g_gx.texValid[stage][slot] && c.surface.image == t->surface.image && c.surface.mipmaps == t->surface.mipmaps &&
        SameWords(c.regs, t->regs))
        return false;
    c.surface.image = t->surface.image, c.surface.mipmaps = t->surface.mipmaps;   // (only what is compared)
    std::memcpy(c.regs, t->regs, sizeof(t->regs));
    g_gx.texValid[stage][slot] = true;
    return true;
}
bool SamplerChanged(int stage, uint32_t slot, const GX2Sampler* sm)
{
    if (slot >= kMaxUnits * 2 || !sm) return true;
    if (g_gx.samplerValid[stage][slot] && SameWords(g_gx.sampler[stage][slot], *sm)) return false;
    g_gx.sampler[stage][slot] = *sm;
    g_gx.samplerValid[stage][slot] = true;
    return true;
}

void MarkAllDirty() { g_dirty = true; }

// (what the last draw's buffers and texture buffers were set for: Validate, RunDraw)
const Program* g_inputProgram = nullptr;
uint32_t g_inputSet = 0, g_inputFrame = 0, g_inputPass = 0;
uint32_t g_vaoBinds = 0;      // (g_inputSerial's counts that were only another vertex array bound)
uint32_t g_vaoBindsSet = 0;   // (... when the inputs were set)
// Runs drawn from kept commands (RunDraw) leave the GPU's state elsewhere than the cache says: the next other draw sets
// again what they may have changed.
bool g_runOpen = false, g_runAway = false, g_validated = false;
int g_runTexSlot = -1, g_runTexSlot2 = -1;   // (the pixel stage's slots of units 0 and 3)
void RunResync()
{
    g_runOpen = false;
    if (!g_runAway) return;
    g_runAway = false;
    g_gx.groupValid &= ~0xFFu;
    g_gx.cfixed = 0;
    if (g_runTexSlot >= 0) g_gx.texValid[1][g_runTexSlot] = g_gx.samplerValid[1][g_runTexSlot] = false;
    if (g_runTexSlot2 >= 0) g_gx.texValid[1][g_runTexSlot2] = g_gx.samplerValid[1][g_runTexSlot2] = false;
}

VertexArray& CurrentVao()
{
    VertexArray* v = s.vao ? g_vaos.Get(s.vao) : nullptr;
    return v ? *v : g_defaultVao;
}

GLuint& BufferBinding(GLenum target)
{
    static GLuint s_other = 0;
    switch (target)
    {
    case GL_ARRAY_BUFFER: return s.arrayBuffer;
    case GL_ELEMENT_ARRAY_BUFFER: return CurrentVao().element;
    case GL_COPY_READ_BUFFER: return s.copyRead;
    case GL_COPY_WRITE_BUFFER: return s.copyWrite;
    case GL_UNIFORM_BUFFER: return s.uniformBuffer;
    case GL_SHADER_STORAGE_BUFFER: return s.storageBuffer;
    case GL_DRAW_INDIRECT_BUFFER: return s.indirectBuffer;
    case kTextureBuffer: return s.textureBuffer;
    case GL_PIXEL_PACK_BUFFER: return s.pixelPack;
    case GL_PIXEL_UNPACK_BUFFER: return s.pixelUnpack;
    default: return s_other;
    }
}
Buffer* BoundBuffer(GLenum target) { return g_buffers.Ensure(BufferBinding(target)); }

GLuint& UnitBinding(Unit& u, GLenum target)
{
    if (target == GL_TEXTURE_2D_ARRAY) return u.tex2DArray;
    if (target == kTextureBuffer) return u.texBuffer;
    return u.tex2D;
}
Texture* BoundTexture(GLenum target)
{
    GLuint name = UnitBinding(s.units[s.activeUnit], target);
    Texture* t = g_textures.Ensure(name);
    if (t && !t->target) t->target = target;
    return t;
}

// ------------------------------------------------------------------------------------------------ enum mapping
GX2BlendMode BlendMode(GLenum f)
{
    switch (f)
    {
    case GL_ZERO: return GX2_BLEND_MODE_ZERO;
    case GL_ONE: return GX2_BLEND_MODE_ONE;
    case GL_SRC_COLOR: return GX2_BLEND_MODE_SRC_COLOR;
    case GL_ONE_MINUS_SRC_COLOR: return GX2_BLEND_MODE_INV_SRC_COLOR;
    case GL_SRC_ALPHA: return GX2_BLEND_MODE_SRC_ALPHA;
    case GL_ONE_MINUS_SRC_ALPHA: return GX2_BLEND_MODE_INV_SRC_ALPHA;
    case GL_DST_ALPHA: return GX2_BLEND_MODE_DST_ALPHA;
    case GL_ONE_MINUS_DST_ALPHA: return GX2_BLEND_MODE_INV_DST_ALPHA;
    case GL_DST_COLOR: return GX2_BLEND_MODE_DST_COLOR;
    case GL_ONE_MINUS_DST_COLOR: return GX2_BLEND_MODE_INV_DST_COLOR;
    case GL_SRC_ALPHA_SATURATE: return GX2_BLEND_MODE_SRC_ALPHA_SAT;
    case GL_CONSTANT_COLOR: return GX2_BLEND_MODE_BLEND_FACTOR;
    case GL_ONE_MINUS_CONSTANT_COLOR: return GX2_BLEND_MODE_INV_BLEND_FACTOR;
    case GL_CONSTANT_ALPHA: return GX2_BLEND_MODE_CONSTANT_ALPHA;
    case GL_ONE_MINUS_CONSTANT_ALPHA: return GX2_BLEND_MODE_INV_CONSTANT_ALPHA;
    case GL_SRC1_COLOR: return GX2_BLEND_MODE_SRC1_COLOR;
    case GL_ONE_MINUS_SRC1_COLOR: return GX2_BLEND_MODE_INV_SRC1_COLOR;
    case GL_SRC1_ALPHA: return GX2_BLEND_MODE_SRC1_ALPHA;
    case GL_ONE_MINUS_SRC1_ALPHA: return GX2_BLEND_MODE_INV_SRC1_ALPHA;
    default: return GX2_BLEND_MODE_ONE;
    }
}
GX2BlendCombineMode BlendCombine(GLenum e)
{
    switch (e)
    {
    case GL_FUNC_SUBTRACT: return GX2_BLEND_COMBINE_MODE_SUB;
    case GL_FUNC_REVERSE_SUBTRACT: return GX2_BLEND_COMBINE_MODE_REV_SUB;
    case GL_MIN: return GX2_BLEND_COMBINE_MODE_MIN;
    case GL_MAX: return GX2_BLEND_COMBINE_MODE_MAX;
    default: return GX2_BLEND_COMBINE_MODE_ADD;
    }
}
GX2CompareFunction Compare(GLenum f) { return GX2CompareFunction(f >= GL_NEVER && f <= GL_ALWAYS ? f - GL_NEVER : 7); }
GX2StencilFunction StencilFn(GLenum op)
{
    switch (op)
    {
    case GL_ZERO: return GX2_STENCIL_FUNCTION_ZERO;
    case GL_REPLACE: return GX2_STENCIL_FUNCTION_REPLACE;
    case GL_INCR: return GX2_STENCIL_FUNCTION_INCR_CLAMP;
    case GL_DECR: return GX2_STENCIL_FUNCTION_DECR_CLAMP;
    case GL_INVERT: return GX2_STENCIL_FUNCTION_INV;
    case GL_INCR_WRAP: return GX2_STENCIL_FUNCTION_INCR_WRAP;
    case GL_DECR_WRAP: return GX2_STENCIL_FUNCTION_DECR_WRAP;
    default: return GX2_STENCIL_FUNCTION_KEEP;
    }
}
GX2PrimitiveMode Primitive(GLenum mode)
{
    switch (mode)
    {
    case GL_POINTS: return GX2_PRIMITIVE_MODE_POINTS;
    case GL_LINES: return GX2_PRIMITIVE_MODE_LINES;
    case GL_LINE_STRIP: return GX2_PRIMITIVE_MODE_LINE_STRIP;
    case GL_LINE_LOOP: return GX2_PRIMITIVE_MODE_LINE_LOOP;
    case GL_TRIANGLE_STRIP: return GX2_PRIMITIVE_MODE_TRIANGLE_STRIP;
    case GL_TRIANGLE_FAN: return GX2_PRIMITIVE_MODE_TRIANGLE_FAN;
    default: return GX2_PRIMITIVE_MODE_TRIANGLES;
    }
}
uint32_t TypeSize(GLenum type)
{
    switch (type)
    {
    case GL_BYTE: case GL_UNSIGNED_BYTE: return 1;
    case GL_SHORT: case GL_UNSIGNED_SHORT: case GL_HALF_FLOAT: return 2;
    default: return 4;
    }
}
GX2AttribFormat AttribFormat(const Attrib& a, bool integerInput)
{
    const int n = std::clamp(a.size, 1, 4);
    uint32_t type, flags = 0;
    switch (a.type)
    {
    case GL_UNSIGNED_BYTE:
    case GL_BYTE:
        type = n == 1 ? GX2_ATTRIB_TYPE_8 : n == 2 ? GX2_ATTRIB_TYPE_8_8 : GX2_ATTRIB_TYPE_8_8_8_8;
        if (a.type == GL_BYTE) flags |= GX2_ATTRIB_FLAG_SIGNED;
        if (a.integer || integerInput) flags |= GX2_ATTRIB_FLAG_INTEGER;
        else if (!a.normalized) flags |= GX2_ATTRIB_FLAG_SCALED;
        break;
    case GL_UNSIGNED_SHORT:
    case GL_SHORT:
        type = n == 1 ? GX2_ATTRIB_TYPE_16 : n == 2 ? GX2_ATTRIB_TYPE_16_16 : GX2_ATTRIB_TYPE_16_16_16_16;
        if (a.type == GL_SHORT) flags |= GX2_ATTRIB_FLAG_SIGNED;
        if (a.integer || integerInput) flags |= GX2_ATTRIB_FLAG_INTEGER;
        else if (!a.normalized) flags |= GX2_ATTRIB_FLAG_SCALED;
        break;
    case GL_UNSIGNED_INT:
    case GL_INT:
        type = n == 1 ? GX2_ATTRIB_TYPE_32 : n == 2 ? GX2_ATTRIB_TYPE_32_32 : n == 3 ? GX2_ATTRIB_TYPE_32_32_32 : GX2_ATTRIB_TYPE_32_32_32_32;
        if (a.type == GL_INT) flags |= GX2_ATTRIB_FLAG_SIGNED;
        if (a.integer || integerInput) flags |= GX2_ATTRIB_FLAG_INTEGER;
        else if (!a.normalized) flags |= GX2_ATTRIB_FLAG_SCALED;
        break;
    default:
        type = n == 1 ? GX2_ATTRIB_TYPE_32_FLOAT : n == 2 ? GX2_ATTRIB_TYPE_32_32_FLOAT : n == 3 ? GX2_ATTRIB_TYPE_32_32_32_FLOAT : GX2_ATTRIB_TYPE_32_32_32_32_FLOAT;
        flags |= GX2_ATTRIB_FLAG_SCALED;
        break;
    }
    return GX2AttribFormat(type | flags);
}
uint32_t SelMask(int n)
{
    switch (std::clamp(n, 1, 4))
    {
    case 1: return GX2_SEL_MASK(GX2_SQ_SEL_X, GX2_SQ_SEL_0, GX2_SQ_SEL_0, GX2_SQ_SEL_1);
    case 2: return GX2_SEL_MASK(GX2_SQ_SEL_X, GX2_SQ_SEL_Y, GX2_SQ_SEL_0, GX2_SQ_SEL_1);
    case 3: return GX2_SEL_MASK(GX2_SQ_SEL_X, GX2_SQ_SEL_Y, GX2_SQ_SEL_Z, GX2_SQ_SEL_1);
    default: return GX2_SEL_MASK(GX2_SQ_SEL_X, GX2_SQ_SEL_Y, GX2_SQ_SEL_Z, GX2_SQ_SEL_W);
    }
}

// ------------------------------------------------------------------------------------------------ fetch shaders
std::unordered_map<std::string, GX2FetchShader*> g_fetchShaders;
GX2FetchShader* FetchShader(const GX2AttribStream* streams, uint32_t count)
{
    // (the last few layouts first, without the key's string and hash: 4 % of a level's frame on the console)
    struct RECENT { GX2AttribStream streams[kMaxAttribs]; uint32_t count = ~0u; GX2FetchShader* fs = nullptr; };
    static RECENT s_recent[4];
    static unsigned s_next = 0;
    const size_t cb = sizeof(GX2AttribStream) * count;
    if (count <= kMaxAttribs)
        for (const RECENT& r : s_recent)
            if (r.count == count && std::memcmp(r.streams, streams, cb) == 0) return r.fs;
    auto remember = [&](GX2FetchShader* fs) {
        if (count > kMaxAttribs) return fs;
        RECENT& r = s_recent[s_next++ & 3];
        std::memcpy(r.streams, streams, cb);
        r.count = count;
        r.fs = fs;
        return fs;
    };
    std::string key(reinterpret_cast<const char*>(streams), cb);
    auto it = g_fetchShaders.find(key);
    if (it != g_fetchShaders.end()) return remember(it->second);
    GX2FetchShader* fs = new GX2FetchShader{};
    const uint32_t size = GX2CalcFetchShaderSizeEx(count, GX2_FETCH_SHADER_TESSELLATION_NONE, GX2_TESSELLATION_MODE_DISCRETE);
    uint8_t* code = static_cast<uint8_t*>(GpuAlloc(size, GX2_SHADER_PROGRAM_ALIGNMENT));
    GX2InitFetchShaderEx(fs, code, count, streams, GX2_FETCH_SHADER_TESSELLATION_NONE, GX2_TESSELLATION_MODE_DISCRETE);
    GpuWritten(code, size, GX2_INVALIDATE_MODE_SHADER);
    g_fetchShaders.emplace(std::move(key), fs);
    return remember(fs);
}

// ------------------------------------------------------------------------------------------------ internal programs
// (clears, blits and Present draw with programs of their own, through the same compiler path)
const char* const kQuadVs = R"(#version 430 core
layout(location = 0) in vec2 aPos;
uniform vec4 uDst;
uniform vec4 uSrc;
uniform float uDepth;
out vec2 vUv;
void main()
{
    vUv = mix(uSrc.xy, uSrc.zw, aPos);
    gl_Position = vec4(mix(uDst.xy, uDst.zw, aPos), uDepth, 1.0);
}
)";
const char* const kBlitFs = R"(#version 430 core
uniform sampler2D tex;
in vec2 vUv;
out vec4 FragColor;
void main() { FragColor = texture(tex, vUv); }
)";
// The smooth edges (the display options' Anti-Aliasing): the copy to the screen, with a look at the brightness around each
// pixel. Where it changes, the colours along the edge are averaged; elsewhere the copy is as it was. After the idea of
// FXAA: no picture drawn twice, no memory, only some reads more (the PC port's MSAA draws every edge several times).
// (no dot(): in this program it left CafeGLSL broken for the next one, which then crashed)
const char* const kSmoothFs = R"(#version 430 core
uniform sampler2D tex;
uniform vec4 uPx;
in vec2 vUv;
out vec4 FragColor;
void main()
{
    vec4 mid = textureLod(tex, vUv, 0.0);
    vec2 h = uPx.xy * 0.5;
    vec4 ta = textureLod(tex, vUv + vec2(-h.x, -h.y), 0.0);
    float a = ta.r * 0.299 + ta.g * 0.587 + ta.b * 0.114;
    vec4 tb = textureLod(tex, vUv + vec2(h.x, -h.y), 0.0);
    float b = tb.r * 0.299 + tb.g * 0.587 + tb.b * 0.114;
    vec4 tc = textureLod(tex, vUv + vec2(-h.x, h.y), 0.0);
    float c = tc.r * 0.299 + tc.g * 0.587 + tc.b * 0.114;
    vec4 td = textureLod(tex, vUv + vec2(h.x, h.y), 0.0);
    float d = td.r * 0.299 + td.g * 0.587 + td.b * 0.114;
    float m = mid.r * 0.299 + mid.g * 0.587 + mid.b * 0.114;
    float lo = min(m, min(min(a, b), min(c, d)));
    float hi = max(m, max(max(a, b), max(c, d)));
    vec4 result = mid;
    if (hi - lo > max(0.03, hi * 0.1))
    {
        vec2 dir = vec2((c + d) - (a + b), (a + c) - (b + d));
        float k = 1.0 / (min(abs(dir.x), abs(dir.y)) + max((a + b + c + d) * 0.03125, 0.0078125));
        dir = clamp(dir * k, vec2(-6.0), vec2(6.0)) * uPx.xy;
        vec4 near = 0.5 * (textureLod(tex, vUv - dir * 0.1666667, 0.0) + textureLod(tex, vUv + dir * 0.1666667, 0.0));
        vec4 far = 0.5 * near + 0.25 * (textureLod(tex, vUv - dir * 0.5, 0.0) + textureLod(tex, vUv + dir * 0.5, 0.0));
        float f = far.r * 0.299 + far.g * 0.587 + far.b * 0.114;
        result = (f < lo || f > hi) ? near : far;
    }
    FragColor = vec4(result.rgb, mid.a);
}
)";
const char* const kClearFs = R"(#version 430 core
uniform vec4 uColor;
in vec2 vUv;
out vec4 FragColor;
void main() { FragColor = uColor + vec4(vUv, 0.0, 0.0) * 0.0; }
)";
const char* const kProbeFs = R"(#version 430 core
uniform highp usampler2D tb;
uniform sampler2D tc;
in vec2 vUv;
out vec4 FragColor;
void main()
{
    uint w = texelFetch(tb, ivec2(0, 0), 0).x;
    float a = w == 0x11223344u ? 1.0 : (w == 0x44332211u ? 2.0 : 0.0);
    float r = texelFetch(tc, ivec2(0, 0), 0).r * 255.0;
    float b = abs(r - 17.0) < 0.5 ? 1.0 : (abs(r - 68.0) < 0.5 ? 2.0 : 0.0);
    float c = (a * 16.0 + b) / 255.0;
    uvec4 t = texelFetch(tb, ivec2(0, 0), 0);
    vec4 wb = vec4(float(w >> 24), float((w >> 16) & 255u), float((w >> 8) & 255u), float(w & 255u)) / 255.0;
    vec4 yb = vec4(float(t.y >> 24), float((t.y >> 16) & 255u), float((t.y >> 8) & 255u), float(t.y & 255u)) / 255.0;
    FragColor = gl_FragCoord.x < 1.0 ? vec4(c) : gl_FragCoord.x < 2.0 ? vec4(1.0, 0.0, 0.0, 0.0) + vec4(vUv, 0.0, 0.0) * 0.0
              : gl_FragCoord.x < 3.0 ? wb : yb;
}
)";
Program g_blitProgram, g_clearProgram, g_smoothProgram;
bool g_fSmoothReady = false;
float* g_quad = nullptr;   // (0,0) (1,0) (0,1) (1,1), a triangle strip

void SetUniformWords(Program& p, const char* name, const float* v, uint32_t n)
{
    auto it = p.byName.find(name);
    if (it == p.byName.end()) return;
    const Uniform& u = p.uniforms[size_t(it->second)];
    for (int stage = 0; stage < 2; ++stage)
    {
        if (u.offset[stage] < 0) continue;
        uint32_t* w = p.block[stage].data() + u.offset[stage] / 4;
        for (uint32_t i = 0; i < n; ++i)
        {
            uint32_t x;
            std::memcpy(&x, &v[i], 4);
            w[i] = g_shaderMode == GX2_SHADER_MODE_UNIFORM_BLOCK ? Swap32(x) : x;
        }
        p.dirty[stage] = true;
    }
}

void BindUniforms(Program& p)
{
    for (int stage = 0; stage < 2; ++stage)
    {
        std::vector<uint32_t>& b = p.block[stage];
        if (b.empty()) continue;
        const uint32_t cb = uint32_t(b.size() * 4);
        if (g_shaderMode == GX2_SHADER_MODE_UNIFORM_BLOCK)
        {
            if (p.dirty[stage] || !p.copy[stage] || p.copySerial[stage] != g_serial)
            {
                void* dst = RingAlloc(cb + 256, GX2_UNIFORM_BLOCK_ALIGNMENT);
                GpuCopy(dst, b.data(), cb);
                if (!g_uniOnce) GpuWritten(dst, cb, GX2_INVALIDATE_MODE_UNIFORM_BLOCK);
                else
                {
                    DCFlushRange(dst, cb);
                    if (!g_ringFresh) GX2Invalidate(GX2_INVALIDATE_MODE_UNIFORM_BLOCK, g_ring + g_ringHalf * (kRingSize / 2), kRingSize / 2);
                    g_ringFresh = true;
                }
                p.copy[stage] = dst;
                p.copySerial[stage] = g_serial;
                p.dirty[stage] = false;
            }
            if (g_gx.block[stage] != p.copy[stage] || g_gx.blockSize[stage] != cb || g_gx.blockLocation[stage] != p.blockLocation[stage])
            {
                if (stage == 0) GX2SetVertexUniformBlock(p.blockLocation[0], cb, p.copy[0]);
                else GX2SetPixelUniformBlock(p.blockLocation[1], cb, p.copy[1]);
                g_gx.block[stage] = p.copy[stage], g_gx.blockSize[stage] = cb, g_gx.blockLocation[stage] = p.blockLocation[stage];
            }
        }
        else
        {
            if (stage == 0) GX2SetVertexUniformReg(0, uint32_t(b.size()), b.data());
            else GX2SetPixelUniformReg(0, uint32_t(b.size()), b.data());
            p.dirty[stage] = false;
        }
    }
}

// A quad with an internal program: everything the draw needs set here (callers mark the GL state dirty after).
struct QuadDraw
{
    Program* program = nullptr;
    uint32_t width = 0, height = 0;          // the target's size (viewport)
    const GLint* scissor = nullptr;          // x, y, w, h (null: the whole target)
    uint8_t channelMask = 0xF;
    bool depthWrite = false, stencilWrite = false;
    uint8_t stencilRef = 0, stencilWriteMask = 0xFF;
    const GX2Texture* textures[2] = {};
    bool linear = false;
};
GX2FetchShader* g_quadFetch = nullptr;
void DrawQuad(const QuadDraw& q)
{
    Program& p = *q.program;
    GX2SetShaderMode(g_shaderMode);
    GX2SetFetchShader(g_quadFetch);
    GX2SetVertexShader(p.vs);
    GX2SetPixelShader(p.ps);
    GX2SetAttribBuffer(0, 4 * 2 * sizeof(float), 2 * sizeof(float), g_quad);
    BindUniforms(p);
    int itex = 0;
    for (int index : p.samplers)
    {
        const Uniform& u = p.uniforms[size_t(index)];
        const GX2Texture* t = itex < 2 ? q.textures[itex] : nullptr;
        ++itex;
        if (!t) continue;
        GX2Sampler sampler;
        GX2InitSampler(&sampler, GX2_TEX_CLAMP_MODE_CLAMP, q.linear ? GX2_TEX_XY_FILTER_MODE_LINEAR : GX2_TEX_XY_FILTER_MODE_POINT);
        if (u.slot[1] >= 0)
        {
            GX2SetPixelTexture(t, uint32_t(u.slot[1]));
            GX2SetPixelSampler(&sampler, uint32_t(u.slot[1]));
        }
    }
    GX2SetColorControl(GX2_LOGIC_OP_COPY, 0, FALSE, TRUE);
    GX2SetTargetChannelMasks(GX2ChannelMask(q.channelMask), GX2ChannelMask(0), GX2ChannelMask(0), GX2ChannelMask(0),
                             GX2ChannelMask(0), GX2ChannelMask(0), GX2ChannelMask(0), GX2ChannelMask(0));
    GX2SetAlphaTest(FALSE, GX2_COMPARE_FUNC_ALWAYS, 0.0f);
    GX2SetDepthStencilControl(q.depthWrite, q.depthWrite, GX2_COMPARE_FUNC_ALWAYS, q.stencilWrite, TRUE, GX2_COMPARE_FUNC_ALWAYS,
                              GX2_STENCIL_FUNCTION_REPLACE, GX2_STENCIL_FUNCTION_REPLACE, GX2_STENCIL_FUNCTION_REPLACE,
                              GX2_COMPARE_FUNC_ALWAYS, GX2_STENCIL_FUNCTION_REPLACE, GX2_STENCIL_FUNCTION_REPLACE,
                              GX2_STENCIL_FUNCTION_REPLACE);
    GX2SetStencilMask(0xFF, q.stencilWriteMask, q.stencilRef, 0xFF, q.stencilWriteMask, q.stencilRef);
    GX2SetCullOnlyControl(GX2_FRONT_FACE_CCW, FALSE, FALSE);
    GX2SetRasterizerClipControlHalfZ(TRUE, TRUE, TRUE);
    GX2SetViewport(0.0f, 0.0f, float(q.width), float(q.height), 0.0f, 1.0f);
    if (q.scissor)
    {
        const int x0 = std::clamp(q.scissor[0], 0, int(q.width)), y0 = std::clamp(q.scissor[1], 0, int(q.height));
        const int x1 = std::clamp(q.scissor[0] + q.scissor[2], x0, int(q.width)), y1 = std::clamp(q.scissor[1] + q.scissor[3], y0, int(q.height));
        GX2SetScissor(uint32_t(x0), uint32_t(y0), uint32_t(x1 - x0), uint32_t(y1 - y0));
    }
    else
        GX2SetScissor(0, 0, q.width, q.height);
    GX2DrawEx(GX2_PRIMITIVE_MODE_TRIANGLE_STRIP, 4, 0, 1);
    g_dirty = true;
}

// ------------------------------------------------------------------------------------------------ draw-time state
Target g_target;
constexpr uint32_t kBusyTarget = 100;   // (draw states in a frame that make a target worth MEM1)
GLuint g_promote = 0;                   // (1 + the framebuffer whose colour and depth go to MEM1 at this frame's end)
GLuint g_targetFbo = ~0u;
const Program* g_lastProgram = nullptr;
// A draw without colour (the shadow hulls, the stencil's marks) by a program that never discards and writes no depth of
// its own: its pixels only pass the depth and stencil tests, so an empty pixel program does (the scene's took its whole
// colour, about 3 ms a frame). noemptypixels.txt on the SD card: the program's own.
const GX2PixelShader* g_lastPs = nullptr;
uint32_t g_emptyPixels = 0;
const GX2PixelShader* PixelProgram(const Program& p)
{
    if (s.colorMask[0] || s.colorMask[1] || s.colorMask[2] || s.colorMask[3]) return p.ps;
    if (p.ps->regs.db_shader_control & 0x43) return p.ps;   // (discards, or exports the depth or stencil)
    static const GX2PixelShader* const s_empty = []() -> const GX2PixelShader* {
        if (SwitchFile("noemptypixels.txt")) return nullptr;
        std::string log;
        GX2PixelShader* ps = CompilePs("#version 430 core\nlayout(location = 0) out vec4 o;\nvoid main()\n{\n    o = vec4(0.0);\n}\n", log);
        if (!ps || !ps->program || ps->uniformVarCount || ps->samplerVarCount)
        {
            Log("empty pixel program: %s", log.empty() ? "not as expected" : log.c_str());
            return nullptr;
        }
        return ps;
    }();
    return s_empty ? s_empty : p.ps;
}

// The draw framebuffer as GX2's colour / depth buffers (the previous target flushed when it changes).
// (the coarse copy made valid with a hardware clear: when it is new, and after the HOME menu, which had MEM1 meanwhile.
// The depths are lost with it; both are at the start of a frame's drawing into the target, which clears them anyway)
void PrepareHiz()
{
    Texture* const d = g_target.depth;
    if (!d || !d->depth || d->tex.surface.depth != 1) return;
    if (d->hiz && d->hizReleases == CaneWiiU::Releases()) return;
    GX2DepthBuffer* const db = DepthView(*d, g_target.depthLayer);
    if (!db || !db->hiZPtr) return;
    d->hizReleases = CaneWiiU::Releases();
    GX2ClearDepthStencilEx(db, 0.0f, 0, GX2_CLEAR_FLAGS_BOTH);
    GX2SetContextState(g_context);
    g_dirty = true;
    g_lastProgram = nullptr;
}
// The frame's last copy left out: the finished picture is cleared and copied whole into the window (gl.cpp), which Present
// then only copies on. Both are kept here instead and Present reads the picture where it is. Anything else drawn into
// the window or into the picture, or read from the window, first does them (KeptCopyDone).
struct KeptCopy
{
    bool clear = false;
    float rgba[4] = {};
    Texture* source = nullptr;
    GLuint readFbo = 0;
} g_kept;
void KeptCopyDone();
void ApplyTarget()
{
    Target t = TargetOf(s.drawFbo);
    if ((g_kept.clear || g_kept.source) && (t.color == &g_windowColor || t.color == g_kept.source)) KeptCopyDone();
    if (g_targetFbo != s.drawFbo || t.color != g_target.color || t.depth != g_target.depth || t.colorLayer != g_target.colorLayer)
    {
        FlushTarget(g_target.color);
        FlushTarget(g_target.depth);
        g_targetFbo = s.drawFbo;
        g_dirty = true;
    }
    g_target = t;
    PrepareHiz();
}

// (SD wiiu/sly2/exp.txt: a number, renderer experiments and diagnostics: 1 blending off, 2 depth test off, 4 every
// 300th frame's clears, first draws and blits logged; that frame waits for the GPU; 8 program 4 (the 2D) unblended and
// without depth test)
bool Pipelined()
{
    // (on by default on a console, where the GPU draws a frame while the next is recorded; Cemu only with
    // pipeline.txt; nopipeline.txt turns it off on a console)
    static const bool s_on = [] {
        auto exists = [](const char* name) {
            FILE* f = std::fopen((CaneWiiU::GetPaths().base + "/" + name).c_str(), "r");
            if (f) std::fclose(f);
            return f != nullptr;
        };
        const bool fOn = exists("pipeline.txt") || (!CaneWiiU::IsCemu() && !exists("nopipeline.txt"));
        Log(fOn ? "one frame in flight" : "each frame waits for the GPU");
        return fOn;
    }();
    return s_on;
}
// gpudiag.txt on the SD card: what the GPU's time goes to, one frame in 40. In turn: a frame whose pixels are nearly all
// cut off (what stays is the vertices), one with every game texture a small dummy, and one timed for each program and
// target. The first two are not shown: the last picture stays a frame longer.
enum DiagMode { kDiagNone, kDiagNoPixels, kDiagNoTextures, kDiagSplit, kDiagCount };
DiagMode g_diagMode = kDiagNone;
void StampSection(uint32_t label);
int Experiments()
{
    static const int s_exp = [] {
        int v = 0;
        if (FILE* f = std::fopen((CaneWiiU::GetPaths().base + "/exp.txt").c_str(), "r"))
        {
            if (std::fscanf(f, "%d", &v) != 1) v = 0;
            std::fclose(f);
            Log("experiments %d", v);
        }
        return v;
    }();
    return s_exp;
}
// (exp 4: every 300th frame's clears, draws and blits logged, and every frame of a shot.txt burst)
bool DiagFrame() { return (Experiments() & 4) && g_frame % 300 == 299; }

void ApplyFixed()
{
    const Target& t = g_target;
    {
        // (everything this function's GX2 calls depend on, as words: unchanged, nothing is sent)
        uint32_t key[64];
        unsigned n = 0;
        auto put = [&](auto v) {
            static_assert(sizeof(v) <= 4, "a word per value");
            uint32_t w = 0;
            std::memcpy(&w, &v, sizeof(v));
            key[n++] = w;
        };
        put(Experiments()); put(int(g_diagMode)); put(s.program == 4); put(s.blend);
        put(s.blendSrcRgb); put(s.blendDstRgb); put(s.blendEqRgb); put(s.blendSrcA); put(s.blendDstA); put(s.blendEqA);
        for (int i = 0; i < 4; ++i) put(s.blendColor[i]), put(s.colorMask[i]);
        put(t.color != nullptr); put(t.depth != nullptr); put(t.stencil);
        put(s.depthTest); put(s.depthMask); put(s.depthFunc); put(s.stencilTest);
        for (int i = 0; i < 2; ++i)
        {
            put(s.stencilFunc[i]); put(s.stencilZPass[i]); put(s.stencilZFail[i]); put(s.stencilFail[i]);
            put(s.stencilValueMask[i]); put(s.stencilWriteMask[i]); put(s.stencilRef[i]);
        }
        put(s.cull); put(s.cullFace); put(s.frontFace); put(s.halfZ);
        for (int i = 0; i < 4; ++i) put(s.viewport[i]), put(s.scissor[i]);
        put(s.depthNear); put(s.depthFar); put(s.scissorTest); put(t.width); put(t.height); put(s.lineWidth);
        if (!g_dirty && g_gx.cfixed == n && std::memcmp(g_gx.fixed, key, n * 4) == 0) return;
        std::memcpy(g_gx.fixed, key, n * 4);
        g_gx.cfixed = n;
    }
    // (a draw mostly changes one or two of these from the last: only the calls whose values changed are made)
    static const bool s_fAll = SwitchFile("allstates.txt");   // (allstates.txt on the SD card: every call each time)
    auto changed = [&](unsigned g, auto... v) {
        static_assert(sizeof...(v) <= 12 && ((sizeof(v) <= 4) && ...));
        uint32_t aw[sizeof...(v)] = {};
        unsigned n = 0;
        ((std::memcpy(&aw[n++], &v, sizeof(v))), ...);
        uint32_t* const pw = g_gx.group[g];
        bool f = s_fAll || !(g_gx.groupValid & (1u << g));
        for (unsigned i = 0; i < sizeof...(v); ++i) f |= pw[i] != aw[i], pw[i] = aw[i];
        g_gx.groupValid |= 1u << g;
        return f;
    };
    const uint32_t blendOn = s.blend && !(Experiments() & 1) && !((Experiments() & 8) && s.program == 4) ? 0xFF : 0;
    if (changed(0, blendOn)) GX2SetColorControl(GX2_LOGIC_OP_COPY, uint8_t(blendOn), FALSE, TRUE);
    if (changed(1, s.blendSrcRgb, s.blendDstRgb, s.blendEqRgb, s.blendSrcA, s.blendDstA, s.blendEqA))
        GX2SetBlendControl(GX2_RENDER_TARGET_0, BlendMode(s.blendSrcRgb), BlendMode(s.blendDstRgb), BlendCombine(s.blendEqRgb), TRUE,
                           BlendMode(s.blendSrcA), BlendMode(s.blendDstA), BlendCombine(s.blendEqA));
    if (changed(2, s.blendColor[0], s.blendColor[1], s.blendColor[2], s.blendColor[3]))
        GX2SetBlendConstantColor(s.blendColor[0], s.blendColor[1], s.blendColor[2], s.blendColor[3]);
    const uint8_t mask = uint8_t((s.colorMask[0] ? 1 : 0) | (s.colorMask[1] ? 2 : 0) | (s.colorMask[2] ? 4 : 0) | (s.colorMask[3] ? 8 : 0));
    if (changed(3, uint32_t(t.color ? mask : 0)))
        GX2SetTargetChannelMasks(GX2ChannelMask(t.color ? mask : 0), GX2ChannelMask(0), GX2ChannelMask(0), GX2ChannelMask(0),
                                 GX2ChannelMask(0), GX2ChannelMask(0), GX2ChannelMask(0), GX2ChannelMask(0));
    if (changed(4, 0u)) GX2SetAlphaTest(FALSE, GX2_COMPARE_FUNC_ALWAYS, 0.0f);
    const bool depth = t.depth != nullptr;
    const bool depthTest = depth && s.depthTest && !(Experiments() & 2) && !((Experiments() & 8) && s.program == 4), stencilTest = depth && t.stencil && s.stencilTest;
    if (changed(5, uint32_t(depthTest), uint32_t(depthTest && s.depthMask), s.depthFunc, uint32_t(stencilTest), s.stencilFunc[0], s.stencilZPass[0],
                s.stencilZFail[0], s.stencilFail[0], s.stencilFunc[1], s.stencilZPass[1], s.stencilZFail[1], s.stencilFail[1]))
        GX2SetDepthStencilControl(depthTest, depthTest && s.depthMask, Compare(s.depthFunc), stencilTest, TRUE, Compare(s.stencilFunc[0]),
                                  StencilFn(s.stencilZPass[0]), StencilFn(s.stencilZFail[0]), StencilFn(s.stencilFail[0]),
                                  Compare(s.stencilFunc[1]), StencilFn(s.stencilZPass[1]), StencilFn(s.stencilZFail[1]),
                                  StencilFn(s.stencilFail[1]));
    if (changed(6, s.stencilValueMask[0], s.stencilWriteMask[0], s.stencilRef[0], s.stencilValueMask[1], s.stencilWriteMask[1], s.stencilRef[1]))
        GX2SetStencilMask(uint8_t(s.stencilValueMask[0]), uint8_t(s.stencilWriteMask[0]), uint8_t(s.stencilRef[0]),
                          uint8_t(s.stencilValueMask[1]), uint8_t(s.stencilWriteMask[1]), uint8_t(s.stencilRef[1]));
    const bool cullFront = s.cull && (s.cullFace == GL_FRONT || s.cullFace == GL_FRONT_AND_BACK);
    const bool cullBack = s.cull && (s.cullFace == GL_BACK || s.cullFace == GL_FRONT_AND_BACK);
    // (the vertex stage's negated y mirrors the window, so GL's counter-clockwise is GX2's clockwise)
    if (changed(7, s.frontFace, uint32_t(cullFront), uint32_t(cullBack)))
        GX2SetCullOnlyControl(s.frontFace == GL_CW ? GX2_FRONT_FACE_CCW : GX2_FRONT_FACE_CW, cullFront, cullBack);
    if (changed(8, uint32_t(s.halfZ))) GX2SetRasterizerClipControlHalfZ(TRUE, TRUE, s.halfZ);
    if (changed(9, s.viewport[0], s.viewport[1], s.viewport[2], s.viewport[3], s.depthNear, s.depthFar))
        GX2SetViewport(float(s.viewport[0]), float(s.viewport[1]), float(s.viewport[2]), float(s.viewport[3]), s.depthNear, s.depthFar);
    uint32_t sc[4] = {0, 0, t.width, t.height};
    if (g_diagMode == kDiagNoPixels) sc[2] = sc[3] = 1;
    else if (s.scissorTest)
    {
        const int w = int(t.width), h = int(t.height);
        const int x0 = std::clamp(s.scissor[0], 0, w), y0 = std::clamp(s.scissor[1], 0, h);
        const int x1 = std::clamp(s.scissor[0] + s.scissor[2], x0, w), y1 = std::clamp(s.scissor[1] + s.scissor[3], y0, h);
        sc[0] = uint32_t(x0), sc[1] = uint32_t(y0), sc[2] = uint32_t(x1 - x0), sc[3] = uint32_t(y1 - y0);
    }
    if (changed(10, sc[0], sc[1], sc[2], sc[3])) GX2SetScissor(sc[0], sc[1], sc[2], sc[3]);
    if (changed(11, s.lineWidth)) GX2SetLineWidth(s.lineWidth);
}

bool SyncLargeWrites();   // (below, with MakeWritable)
Texture g_dummy2D, g_dummyArray, g_dummyUint;


// Texture buffers are read through copies in one arena, each copy at a new address until the arena wraps. Cemu caches
// a texture by its address and notices a CPU write only by a sparse hash of its memory, checked at most once a frame:
// views over the buffers' own memory, rewritten in place or reused by the next allocation, sampled stale data in some
// frames (Sly's model partly gone, windows and banners missing, in the intro). A copy at a fresh address is a new texture
// to Cemu, read whole. The arena holds many frames of copies (about 1.3 MB a frame in the intro): when it wraps soon
// after the last wrap, the GPU is waited for so that no draw in flight reads a copy being overwritten; a view whose copy
// is from an earlier pass over the arena is copied again. A copy at the address and of the size of an earlier one met
// Cemu's cached texture again and showed stale data (Sly's colours wrong, parts of him gone): copies are whole rows,
// and each pass starts 256 bytes further into the first row, so that a pass's copies meet none of the 63 passes before
// it, whose textures Cemu has dropped by then (Cemu drops a texture unused for 120 s and 2000 frames; at the intro's
// 0.5-1.3 MB a frame a pass lasts 100-250 frames).
constexpr uint32_t kTboArenaSize = 128u << 20;
uint8_t* g_tboArena = nullptr;
uint32_t g_tboArenaOffset = 0, g_tboArenaWrapFrame = 0, g_tboArenaPass = 0;   // (pass: counts the wraps)
uint64_t g_tboCopied = 0;   // (bytes copied, for the frame-time log)
// (why views were copied, for the log: the buffers too small or the views unaligned; the largest buffer sizes seen)
uint32_t g_tboWhySmall = 0, g_tboWhyUnaligned = 0, g_tboDirect = 0;
uint32_t g_tboSizes[4] = {};
uint32_t g_rewritesSmall = 0, g_rewritesLarge = 0;   // (buffers written again after a draw of the same frame read them)
uint32_t g_inputsKept = 0, g_inputsSet = 0;            // (draws whose buffer inputs were as the last one's, or not)
uint32_t g_multiDraws = 0, g_multiDrawCommands = 0;   // (MultiDrawElementsIndirect: calls, commands drawn)
constexpr uint32_t kTboPhases = kTboWidth * 16 / 256;   // (a pass's start offset within a row, 256 bytes apart)
uint8_t* TboArenaCopy(const void* src, uint32_t cb, uint32_t cbView)
{
    if (!g_tboArena && !(g_tboArena = static_cast<uint8_t*>(GpuAlloc(kTboArenaSize, 256)))) return nullptr;
    if (cbView > kTboArenaSize / 4)   // (too large for the arena: the buffer's own memory)
    {
        static uint32_t s_warned = 0;
        if (s_warned++ < 8) Log("texture buffer view of %u KB not copied", cbView >> 10);
        return nullptr;
    }
    if (g_tboArenaOffset + cbView > kTboArenaSize)
    {
        if (g_frame - g_tboArenaWrapFrame < 4) Sync();
        g_tboArenaWrapFrame = g_frame;
        ++g_tboArenaPass;
        g_tboArenaOffset = (g_tboArenaPass % kTboPhases) * 256;
    }
    uint8_t* p = g_tboArena + g_tboArenaOffset;
    g_tboArenaOffset += cbView;   // (a whole number of rows: the pass's phase kept)
    GpuCopy(p, src, cb);
    g_tboCopied += cb;
    GpuWritten(p, cbView, GX2_INVALIDATE_MODE_TEXTURE);
    return p;
}

// The texture unit's own byte order for a 32-bit-word texture: SQ_TEX_RESOURCE_WORD4's ENDIAN_SWAP (bits 12, 13), 2 = 8 in 32.
// GX2 leaves it at none for these formats.
void SwapTexels(GX2Texture& t) { t.regs[2] = (t.regs[2] & ~(3u << 12)) | 2u << 12; }

// The texture a sampler reads: the unit's binding for the sampler's target (texture buffers: the 2D view of the
// buffer's range), or a stand-in.
const GX2Texture* SamplerTexture(const Uniform& u, const GX2Sampler** sampler, GX2Sampler& scratch)
{
    Unit& unit = s.units[std::clamp(u.unit, 0, int(kMaxUnits) - 1)];
    const GLuint name = UnitBinding(unit, u.target);
    Texture* t = g_textures.Get(name);
    SamplerObject* so = unit.sampler ? g_samplers.Get(unit.sampler) : nullptr;
    if (u.target == kTextureBuffer)
    {
        Buffer* b = t ? g_buffers.Get(t->buffer) : nullptr;
        if (!b || !b->data)
        {
            BuildSampler(scratch, SamplerParams{GL_NEAREST, GL_NEAREST, GL_CLAMP_TO_EDGE, GL_CLAMP_TO_EDGE, GL_CLAMP_TO_EDGE}, true);
            *sampler = &scratch;
            return &g_dummyUint.tex;
        }
        const uint32_t range = t->bufferRange ? t->bufferRange : (b->size > t->bufferOffset ? b->size - t->bufferOffset : 0);
        const uint32_t texels = std::max<uint32_t>(range / 16, 1);
        const uint32_t rows = std::min<uint32_t>((texels + kTboWidth - 1) / kTboWidth, kTboMaxRows);
        const void* image = b->data + t->bufferOffset;
        // The view's data as a copy in the texture-buffer arena, made again whenever the CPU wrote the buffer (see
        // TboArenaCopy). On Cemu the views over the buffers' own memory sampled stale data in some frames.
        // (tried on the console: a view over the buffer's own memory marks the buffer in use, and every later write moved
        // the whole buffer (the glob colours: 45 % of a frame). The copies are of the view only, so they stay)
        // (build 131+, the console: the large buffers are written in place now (MakeWritable), so a view over the buffer's
        // own memory no longer moves it; the copies were 8 % of a level's frame. Cemu keeps the copies, see above.)
        static const bool s_fDirect = !CaneWiiU::IsCemu() && !SyncLargeWrites();
        const bool fDirect = s_fDirect && (uintptr_t(image) & 255) == 0;
        if (fDirect) t->tboCopy = nullptr, ++g_tboDirect;
        else if (t->tboWrites != b->writes || t->tboSource != image || t->tboSourceRows != rows || t->tboPass != g_tboArenaPass)
        {
            const uint32_t cbView = rows * kTboWidth * 16;
            if (b->size < (256u << 10)) ++g_tboWhySmall;
            else if (uintptr_t(image) & 255) ++g_tboWhyUnaligned;
            {
                uint32_t* m = std::min_element(std::begin(g_tboSizes), std::end(g_tboSizes));
                if (std::find(std::begin(g_tboSizes), std::end(g_tboSizes), b->size) == std::end(g_tboSizes) && b->size > *m) *m = b->size;
            }
            t->tboCopy = TboArenaCopy(image, std::min<uint32_t>(cbView, b->size - t->bufferOffset), cbView);
            t->tboSource = image;
            t->tboSourceRows = rows;
            t->tboWrites = b->writes;
            t->tboPass = g_tboArenaPass;
        }
        if (t->tboCopy) image = t->tboCopy;
        if (t->tboImage != image || t->tboRows != rows)
        {
            std::memset(&t->tex, 0, sizeof(t->tex));
            GX2Surface& sf = t->tex.surface;
            sf.dim = GX2_SURFACE_DIM_TEXTURE_2D;
            sf.width = kTboWidth;
            sf.height = rows;
            sf.depth = 1;
            sf.mipLevels = 1;
            sf.format = GX2_SURFACE_FORMAT_UINT_R32_G32_B32_A32;
            sf.aa = GX2_AA_MODE1X;
            sf.use = GX2_SURFACE_USE_TEXTURE;
            sf.tileMode = GX2_TILE_MODE_LINEAR_ALIGNED;
            GX2CalcSurfaceSizeAndAlignment(&sf);
            if (sf.pitch != kTboWidth) Log("texture buffer: pitch %u, not %u", sf.pitch, kTboWidth);
            sf.image = const_cast<void*>(image);
            t->tex.viewNumMips = 1;
            t->tex.viewNumSlices = 1;
            t->tex.compMap = GX2_COMP_MAP(GX2_SQ_SEL_R, GX2_SQ_SEL_G, GX2_SQ_SEL_B, GX2_SQ_SEL_A);
            InitTextureRegs(&t->tex);
            if (g_tboHwSwap) SwapTexels(t->tex);
            t->tboImage = image;
            t->tboRows = rows;
        }
        b->useSerial = g_serial;
        // (the same nearest, clamped sampler for every texture buffer: built once)
        static GX2Sampler s_tboSampler;
        static const bool s_built = (BuildSampler(s_tboSampler, SamplerParams{GL_NEAREST, GL_NEAREST, GL_CLAMP_TO_EDGE, GL_CLAMP_TO_EDGE, GL_CLAMP_TO_EDGE}, true), true);
        (void)s_built;
        *sampler = &s_tboSampler;
        return &t->tex;
    }
    if (!t || !t->allocated)
    {
        BuildSampler(scratch, SamplerParams{}, false);
        *sampler = &scratch;
        return u.target == GL_TEXTURE_2D_ARRAY ? &g_dummyArray.tex : &g_dummy2D.tex;
    }
    t->useSerial = g_serial;
    if (g_diagMode == kDiagNoTextures && t->cpuWritten && u.target == GL_TEXTURE_2D)
    {
        BuildSampler(scratch, SamplerParams{}, false);
        *sampler = &scratch;
        return &g_dummy2D.tex;
    }
    if (so)
    {
        if (so->samplerVersion != so->params.version)
        {
            BuildSampler(so->sampler, so->params, false);
            so->samplerVersion = so->params.version;
        }
        *sampler = &so->sampler;
    }
    else
    {
        if (t->samplerVersion != t->params.version)
        {
            BuildSampler(t->sampler, t->params, t->internal == GL_RGBA32UI);
            t->samplerVersion = t->params.version;
        }
        *sampler = &t->sampler;
    }
    return &t->tex;
}

void BindInputs(const Program& p)
{
    const uint32_t mask = p.attribMask;
    const int* const location = p.attribLocation;
    const bool* const integer = p.integerAttrib;
    // vertex input: a GX2 buffer slot per GL attribute
    VertexArray& vao = CurrentVao();
    GX2AttribStream streams[kMaxAttribs];
    uint32_t count = 0;
    for (unsigned i = 0; i < kMaxAttribs; ++i)
    {
        if (!(mask >> i & 1u)) continue;
        const Attrib& a = vao.a[i];
        GX2AttribStream& st = streams[count++];
        std::memset(&st, 0, sizeof(st));
        st.location = uint32_t(location[i]);
        st.buffer = i;
        st.endianSwap = GX2_ENDIAN_SWAP_DEFAULT;
        Buffer* b = a.enabled ? g_buffers.Get(a.buffer) : nullptr;
        if (b && b->data)
        {
            const uint32_t stride = a.stride ? uint32_t(a.stride) : uint32_t(a.size) * TypeSize(a.type);
            st.offset = a.offset;
            st.format = AttribFormat(a, integer[i]);
            st.type = a.divisor ? GX2_ATTRIB_INDEX_PER_INSTANCE : GX2_ATTRIB_INDEX_PER_VERTEX;
            st.aluDivisor = a.divisor;
            st.mask = SelMask(a.size);
            if (g_gx.attribData[i] != b->data || g_gx.attribSize[i] != b->size || g_gx.attribStride[i] != stride)
            {
                GX2SetAttribBuffer(i, b->size, stride, b->data);
                g_gx.attribData[i] = b->data, g_gx.attribSize[i] = b->size, g_gx.attribStride[i] = stride;
            }
            b->useSerial = g_serial;
        }
        else
        {
            // (a disabled array: the generic value, the same for every vertex)
            float* v = static_cast<float*>(RingAlloc(16, 64));
            std::memcpy(v, s.generic[i], 16);
            GpuWritten(v, 16, GX2_INVALIDATE_MODE_ATTRIBUTE_BUFFER);
            st.offset = 0;
            st.format = integer[i] ? GX2AttribFormat(GX2_ATTRIB_FLAG_INTEGER | GX2_ATTRIB_TYPE_32_32_32_32) : GX2_ATTRIB_FORMAT_FLOAT_32_32_32_32;
            st.type = GX2_ATTRIB_INDEX_PER_VERTEX;
            st.mask = SelMask(4);
            GX2SetAttribBuffer(i, 16, 0, v);
            g_gx.attribData[i] = v, g_gx.attribSize[i] = 16, g_gx.attribStride[i] = 0;
        }
    }
    if (GX2FetchShader* fetch = FetchShader(streams, count); fetch != g_gx.fetch)
    {
        GX2SetFetchShader(fetch);
        g_gx.fetch = fetch;
    }
}
bool Validate(bool indexedDraw)
{
    (void)indexedDraw;
    if (!g_ready) return false;
    Program* p = g_programs.Get(s.program);
    static int s_warnings = 0;
    if (!p || !p->linked)
    {
        if (s_warnings < 8) ++s_warnings, Log("draw refused: program %u %s", s.program, p ? "not linked" : "missing");
        return false;
    }
    RunResync();
    ReserveRing(kRingReserve);
    ApplyTarget();
    if (g_diagMode == kDiagSplit)
        StampSection((g_target.width & 0xFFF) << 16 | (s.blend ? 0x8000u : 0u) | (s.depthMask ? 0x4000u : 0u) |
                     (s.colorMask[0] ? 0x2000u : 0u) | (s.program & 0xFFF));
    if (!g_target.color && !g_target.depth)
    {
        if (s_warnings < 8) ++s_warnings, Log("draw refused: framebuffer %u has no attachments", s.drawFbo);
        return false;
    }
    if (g_dirty)
    {
        ResetGxCache();
        GX2SetShaderMode(g_shaderMode);
        if (g_target.color) GX2SetColorBuffer(ColorView(*g_target.color, g_target.colorLayer), GX2_RENDER_TARGET_0);
        if (g_target.depth) GX2SetDepthBuffer(DepthView(*g_target.depth, g_target.depthLayer));
        g_lastProgram = nullptr;
    }
    if (g_target.color)
    {
        ++g_target.color->draws;
        if (++g_target.color->frameDraws == kBusyTarget && !InMem1(g_target.color->tex.surface.image)) g_promote = s.drawFbo + 1;
    }
    ApplyFixed();
    if (p != g_lastProgram || g_dirty)
    {
        GX2SetVertexShader(p->vs);
        g_lastPs = nullptr;
        p->copy[0] = p->copy[1] = nullptr;
        g_lastProgram = p;
    }
    if (const GX2PixelShader* ps = PixelProgram(*p); ps != g_lastPs)
    {
        GX2SetPixelShader(ps);
        g_lastPs = ps;
        if (ps != p->ps) ++g_emptyPixels;
        else p->copy[1] = nullptr;   // (the program's own values set again)
    }
    // (the buffers unchanged since the last draw with this program and nothing else set in between: their views stay)
    const bool fSameInputs = !g_dirty && g_inputProgram == p && g_inputSet == g_inputSerial && g_inputFrame == g_serial && g_inputPass == g_tboArenaPass;
    g_dirty = false;
    ++(fSameInputs ? g_inputsKept : g_inputsSet);
    BindUniforms(*p);
    // textures
    for (int index : p->samplers)
    {
        const Uniform& u = p->uniforms[size_t(index)];
        if (fSameInputs && u.target == kTextureBuffer) continue;
        GX2Sampler scratch;
        const GX2Sampler* sampler = nullptr;
        const GX2Texture* tex = SamplerTexture(u, &sampler, scratch);
        if (u.slot[0] >= 0)
        {
            if (TextureChanged(0, uint32_t(u.slot[0]), tex)) GX2SetVertexTexture(tex, uint32_t(u.slot[0]));
            if (SamplerChanged(0, uint32_t(u.slot[0]), sampler)) GX2SetVertexSampler(sampler, uint32_t(u.slot[0]));
        }
        if (u.slot[1] >= 0)
        {
            if (TextureChanged(1, uint32_t(u.slot[1]), tex)) GX2SetPixelTexture(tex, uint32_t(u.slot[1]));
            if (SamplerChanged(1, uint32_t(u.slot[1]), sampler)) GX2SetPixelSampler(sampler, uint32_t(u.slot[1]));
        }
    }
    if (!fSameInputs) BindInputs(*p);
    g_inputProgram = p, g_inputSet = g_inputSerial, g_inputFrame = g_serial, g_inputPass = g_tboArenaPass, g_vaoBindsSet = g_vaoBinds;
    static uint32_t s_logged = 0, s_logFrame = 0;
    if (DiagFrame())
    {
        static uint32_t s_loggedOther = 0;
        if (s_logFrame != g_frame) s_logFrame = g_frame, s_logged = 0, s_loggedOther = 0;
        // (the first 12 draws, and then 24 of the programs past the two scene ones)
        const bool fOther = (s.program > 2 && s_logged >= 12 && s_loggedOther < 200 && (s.program != 3 || s_loggedOther < 4));
        if (fOther) ++s_loggedOther;
        if (s_logged++ < 12 || fOther)
            Log("draw: program %u fbo %u (%ux%u) viewport %d %d %d %d depth %d/0x%x/%d cull %d/0x%x/0x%x blend %d scissor %d mask %d%d%d%d attribs 0x%x vao %u",
                s.program, s.drawFbo, g_target.width, g_target.height, s.viewport[0], s.viewport[1], s.viewport[2], s.viewport[3],
                int(s.depthTest), s.depthFunc, int(s.depthMask), int(s.cull), s.cullFace, s.frontFace, int(s.blend), int(s.scissorTest),
                int(s.colorMask[0]), int(s.colorMask[1]), int(s.colorMask[2]), int(s.colorMask[3]), p->attribMask, s.vao);
        if (fOther && s.program == 4 && s_loggedOther < 40)
        {
            // (the 2D program's first vertices: each enabled attribute's floats as stored)
            const VertexArray& vao = CurrentVao();
            for (int ia = 0; ia < 4; ++ia)
            {
                const Attrib& at = vao.a[ia];
                const Buffer* bu = at.enabled ? g_buffers.Get(at.buffer) : nullptr;
                if (!bu || !bu->data) continue;
                std::string u;
                for (int k = 0; k < 2; ++k)
                    for (int c = 0; c < at.size; ++c)
                    {
                        const uint32_t off = at.offset + uint32_t(k) * uint32_t(at.stride) + uint32_t(c) * 4;
                        if (off + 4 > bu->size) break;
                        float f;
                        std::memcpy(&f, bu->data + off, 4);
                        char sz[24];
                        std::snprintf(sz, sizeof(sz), "%g ", double(f));
                        u += sz;
                    }
                Log("  attrib %d (size %d type 0x%x stride %d offset %u): %s", ia, at.size, at.type, at.stride, at.offset, u.c_str());
            }
        }
        if (s_logged <= 3 || (fOther && s.program == 4 && s_loggedOther < 40))
            for (const Uniform& un : p->uniforms)
            {
                if (un.sampler) continue;
                for (int stage = 0; stage < 2; ++stage)
                {
                    if (un.offset[stage] < 0) continue;
                    std::string u;
                    for (int k = 0; k < 16 && size_t(un.offset[stage] / 4 + k) < p->block[stage].size(); ++k)
                    {
                        uint32_t w = p->block[stage][size_t(un.offset[stage] / 4 + k)];
                        if (g_shaderMode == GX2_SHADER_MODE_UNIFORM_BLOCK) w = Swap32(w);
                        float f;
                        std::memcpy(&f, &w, 4);
                        char sz[32];
                        std::snprintf(sz, sizeof(sz), "%g(%x) ", double(f), w);
                        u += sz;
                    }
                    Log("  %s %s @%d: %s", stage ? "ps" : "vs", un.name.c_str(), un.offset[stage], u.c_str());
                }
            }
    }
    static uint32_t s_logged0 = 0, s_logFrame0 = 0;
    if (DiagFrame() && s.drawFbo == 0)
    {
        if (s_logFrame0 != g_frame) s_logFrame0 = g_frame, s_logged0 = 0;
        if (s_logged0++ < 16)
        {
            std::string u;
            for (const Uniform& un : p->uniforms)
            {
                if (un.sampler) continue;
                char sz[160];
                int n = std::snprintf(sz, sizeof(sz), " %s=", un.name.c_str());
                for (int stage = 0; stage < 2 && n < 120; ++stage)
                {
                    if (un.offset[stage] < 0) continue;
                    for (int k = 0; k < 4 && n < 140; ++k)
                    {
                        uint32_t w = p->block[stage][size_t(un.offset[stage] / 4 + k)];
                        if (g_shaderMode == GX2_SHADER_MODE_UNIFORM_BLOCK) w = Swap32(w);
                        float f;
                        std::memcpy(&f, &w, 4);
                        n += std::snprintf(sz + n, sizeof(sz) - size_t(n), "%g,", double(f));
                    }
                    break;
                }
                u += sz;
            }
            Log("fbo 0 draw: program %u blend %d %x/%x %x/%x eq %x depth %d stencil %d mask %d%d%d%d:%s", s.program, int(s.blend), s.blendSrcRgb,
                s.blendDstRgb, s.blendSrcA, s.blendDstA, s.blendEqRgb, int(s.depthTest), int(s.stencilTest), int(s.colorMask[0]),
                int(s.colorMask[1]), int(s.colorMask[2]), int(s.colorMask[3]), u.c_str());
        }
    }
    if (g_target.color) g_target.color->useSerial = g_serial;
    if (g_target.depth) g_target.depth->useSerial = g_serial;
    g_validated = true;
    return true;
}

uint32_t g_draws = 0, g_drawsRefused = 0, g_clears = 0, g_blits = 0;
GX2IndexType IndexType(GLenum type) { return type == GL_UNSIGNED_SHORT ? GX2_INDEX_TYPE_U16 : GX2_INDEX_TYPE_U32; }

void DrawIndexed(GLenum mode, GLsizei count, GLenum type, uintptr_t offset, GLint baseVertex, GLsizei instances, GLuint baseInstance)
{
    GLTimer timer(kTimeDraw);
    if (count <= 0 || instances <= 0) return;
    Buffer* ib = g_buffers.Get(CurrentVao().element);
    if (!ib || !ib->data)
    {
        Log("indexed draw without an index buffer");
        return;
    }
    if (!Validate(true))
    {
        ++g_drawsRefused;
        return;
    }
    ++g_draws;
    ib->useSerial = g_serial;
    GX2DrawIndexedEx2(Primitive(mode), uint32_t(count), IndexType(type), ib->data + offset, uint32_t(baseVertex), uint32_t(instances),
                      baseInstance);
}
void DrawArraysN(GLenum mode, GLint first, GLsizei count, GLsizei instances, GLuint baseInstance)
{
    GLTimer timer(kTimeDraw);
    if (count <= 0 || instances <= 0) return;
    const Program* const pp = g_programs.Get(s.program);
    const bool fEdges = pp && pp->edges && mode == GL_TRIANGLES && first == 0 && count % 6 == 0 && instances == 1 && baseInstance == 0;
    if (!Validate(false))
    {
        ++g_drawsRefused;
        return;
    }
    ++g_draws;
    if (fEdges)
    {
        // (celborder.vert's quads: the corners 3 and 4 are 0 and 2 again, so four vertices an edge instead of six)
        static uint32_t* s_pw = nullptr;
        static uint32_t s_cedge = 0;
        const uint32_t cedge = uint32_t(count) / 6;
        if (cedge > s_cedge)
        {
            const uint32_t cnew = std::max(Align(cedge, 1024), 4096u);
            if (uint32_t* pw = static_cast<uint32_t*>(GpuAlloc(cnew * 24, 256)))
            {
                for (uint32_t e = 0; e < cnew; ++e)
                {
                    const uint32_t q[6] = {0, 1, 2, 0, 2, 5};
                    for (int c = 0; c < 6; ++c) pw[e * 6 + c] = e * 6 + q[c];
                }
                GpuWritten(pw, cnew * 24, GX2_INVALIDATE_MODE_ATTRIBUTE_BUFFER);
                if (s_pw) FreeLater(s_pw);
                s_pw = pw, s_cedge = cnew;
            }
        }
        if (cedge <= s_cedge)
        {
            GX2DrawIndexedEx(GX2_PRIMITIVE_MODE_TRIANGLES, uint32_t(count), GX2_INDEX_TYPE_U32, s_pw, 0, 1);
            return;
        }
    }
    // (GX2DrawEx2 draws nothing in Cemu, which left the HUD, every glDrawArrays, unseen: GX2DrawEx unless the draw
    // has a base instance)
    if (baseInstance == 0) GX2DrawEx(Primitive(mode), uint32_t(count), uint32_t(first), uint32_t(instances));
    else GX2DrawEx2(Primitive(mode), uint32_t(count), uint32_t(first), uint32_t(instances), baseInstance);
}

// ------------------------------------------------------------------------------------------------ uploads, reads
// The game's textures come from the CPU as plain rows. The GPU reads its own tiled layout with far fewer cache misses, so
// a texture made with its pixels is written in that layout (lineartextures.txt on the SD card: as rows). The layout is
// the R600's as AMD's address library computes it for this GPU (2 pipes, 4 banks, 256-byte interleave), 32 bits a
// texel, no swizzle: 8 x 8 texels are 256 bytes in a row (kTexelInTile), and those go in rows (1D) or are spread over
// the pipes and banks in macro tiles of 32 x 16 texels (2D). (A GPU copy after the upload gave some textures another's
// texels on Cemu.)
uint32_t g_tiledCount = 0, g_tiledBytes = 0;
constexpr auto kTexelInTile = [] {
    std::array<uint8_t, 64> a{};
    for (unsigned y = 0; y < 8; ++y)
        for (unsigned x = 0; x < 8; ++x)
            a[y * 8 + x] = uint8_t((x & 3) | (y & 1) << 2 | (x & 4) << 1 | (y & 6) << 3);
    return a;
}();
uint32_t TileOffset(const GX2Surface& sf, uint32_t x, uint32_t y)   // (of the 8 x 8 tile that holds x, y)
{
    if (sf.tileMode == GX2_TILE_MODE_TILED_1D_THIN1) return ((y >> 3) * (sf.pitch >> 3) + (x >> 3)) * 256;
    const uint32_t pipe = ((y >> 3) ^ (x >> 3)) & 1;
    const uint32_t bank = (((y >> 5) ^ (x >> 3)) & 1) | (((y >> 4) ^ (x >> 4)) & 1) << 1;
    const uint32_t macro = ((y >> 4) * (sf.pitch >> 5) + (x >> 5)) * 2048;
    return macro | bank << 9 | pipe << 8;
}
void MakeCpuTiled(Texture& t)
{
    static const bool s_fOff = SwitchFile("lineartextures.txt");
    GX2Surface& s = t.tex.surface;
    if (s_fOff || !t.allocated || t.depth || s.depth != 1 || s.dim != GX2_SURFACE_DIM_TEXTURE_2D || s.width < 16 || s.height < 16 ||
        s.format != GX2_SURFACE_FORMAT_UNORM_R8_G8_B8_A8 || InTargetHeap(s.image) || Busy(t.useSerial))
        return;
    GX2Surface tiled = s;
    tiled.tileMode = GX2_TILE_MODE_DEFAULT;
    tiled.swizzle = 0;
    GX2CalcSurfaceSizeAndAlignment(&tiled);
    if (tiled.tileMode != GX2_TILE_MODE_TILED_1D_THIN1 && tiled.tileMode != GX2_TILE_MODE_TILED_2D_THIN1) return;
    void* p = GpuAlloc(tiled.imageSize, tiled.alignment);
    if (!p) return;
    std::memset(p, 0, tiled.imageSize);
    GpuFree(s.image);
    s = tiled;
    s.image = p;
    s.swizzle = 0;
    InitTextureRegs(&t.tex);
    t.cpuTiled = true;
    ++g_tiledCount;
    g_tiledBytes += s.imageSize;
}
void UploadTiled(Texture& t, int x, int y, int x0, int y0, int x1, int y1, const uint8_t* pixels, uint32_t srcStride)
{
    const GX2Surface& sf = t.tex.surface;
    for (int ty = y0 & ~7; ty < y1; ty += 8)
        for (int tx = x0 & ~7; tx < x1; tx += 8)
        {
            uint32_t* tile = reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(sf.image) + TileOffset(sf, uint32_t(tx), uint32_t(ty)));
            for (int py = std::max(ty, y0); py < std::min(ty + 8, y1); ++py)
            {
                const uint8_t* row = pixels + size_t(py - y) * srcStride;
                for (int px = std::max(tx, x0); px < std::min(tx + 8, x1); ++px)
                {
                    uint32_t v;
                    std::memcpy(&v, row + size_t(px - x) * 4, 4);
                    tile[kTexelInTile[size_t((py & 7) * 8 + (px & 7))]] = g_rgbaSwap ? __builtin_bswap32(v) : v;
                }
            }
        }
    DCFlushRange(sf.image, sf.imageSize);
    GX2Invalidate(GX2InvalidateMode(GX2_INVALIDATE_MODE_CPU | GX2_INVALIDATE_MODE_TEXTURE), sf.image, sf.imageSize);
}
// RGBA / UNSIGNED_BYTE rows into a linear surface (level 0, one layer), or a tiled one
void Upload(Texture& t, uint32_t layer, int x, int y, int w, int h, GLenum format, GLenum type, const void* pixels)
{
    if (!pixels || !t.allocated || t.depth || w <= 0 || h <= 0) return;
    if (format != GL_RGBA || type != GL_UNSIGNED_BYTE)
    {
        static bool s_warned = false;
        if (!s_warned) Log("texture upload format 0x%x / 0x%x not handled", format, type);
        s_warned = true;
        return;
    }
    PrepareWrite(t);
    GX2Surface& sf = t.tex.surface;
    const uint32_t bpp = 4;
    const uint32_t rowLength = s.unpackRowLength > 0 ? uint32_t(s.unpackRowLength) : uint32_t(w);
    const uint32_t srcStride = Align(rowLength * bpp, uint32_t(std::max(s.unpackAlignment, 1)));
    uint8_t* base = static_cast<uint8_t*>(sf.image) + size_t(layer) * SliceBytes(t);
    const int x0 = std::max(x, 0), y0 = std::max(y, 0);
    const int x1 = std::min<int>(x + w, int(sf.width)), y1 = std::min<int>(y + h, int(sf.height));
    if (x1 <= x0 || y1 <= y0) return;
    if (t.cpuTiled)
    {
        UploadTiled(t, x, y, x0, y0, x1, y1, static_cast<const uint8_t*>(pixels), srcStride);
        return;
    }
    for (int row = y0; row < y1; ++row)
    {
        const uint8_t* src = static_cast<const uint8_t*>(pixels) + size_t(row - y) * srcStride + size_t(x0 - x) * bpp;
        uint8_t* dst = base + (size_t(row) * sf.pitch + size_t(x0)) * bpp;
        if (!g_rgbaSwap) std::memcpy(dst, src, size_t(x1 - x0) * bpp);
        else
            for (int i = 0; i < x1 - x0; ++i)
                dst[i * 4 + 0] = src[i * 4 + 3], dst[i * 4 + 1] = src[i * 4 + 2], dst[i * 4 + 2] = src[i * 4 + 1], dst[i * 4 + 3] = src[i * 4 + 0];
    }
    uint8_t* first = base + size_t(y0) * sf.pitch * bpp;
    DCFlushRange(first, uint32_t(size_t(y1 - y0) * sf.pitch * bpp));
    // (the invalidation from the texture's own start: Cemu matches it to its cached texture by exact start address, and
    // otherwise rechecks a texture at most once a frame, missing a second upload in the frame)
    GX2Invalidate(GX2InvalidateMode(GX2_INVALIDATE_MODE_CPU | GX2_INVALIDATE_MODE_TEXTURE), sf.image, sf.imageSize);
}

// A tiled target's image as a linear surface in new memory (the caller's), the GPU waited for. Drawn as a quad (Cemu
// writes only linear colour buffers back to memory the CPU reads, not GX2CopySurface's copies).
bool g_fShotMark = false;   // (test pictures: the copy's memory marked first, so a copy that was never drawn shows)
bool LinearCopy(Texture& t, GX2Surface& out)
{
    ReserveRing(kRingReserve);
    Texture linear;
    if (!Allocate(linear, GL_TEXTURE_2D, GL_RGBA8, t.tex.surface.width, t.tex.surface.height, 1)) return false;
    linear.cpuWritten = true;   // (stays linear)
    if (g_fShotMark)
    {
        std::memset(linear.tex.surface.image, 0x5A, linear.tex.surface.imageSize);
        DCFlushRange(linear.tex.surface.image, linear.tex.surface.imageSize);
    }
    FlushTarget(&t);
    const float dst[4] = {-1, -1, 1, 1}, src[4] = {0, 0, 1, 1}, zero = 0.0f;
    SetUniformWords(g_blitProgram, "uDst", dst, 4);
    SetUniformWords(g_blitProgram, "uSrc", src, 4);
    SetUniformWords(g_blitProgram, "uDepth", &zero, 1);
    GX2SetColorBuffer(ColorView(linear, 0), GX2_RENDER_TARGET_0);
    QuadDraw q;
    q.program = &g_blitProgram;
    q.width = t.tex.surface.width;
    q.height = t.tex.surface.height;
    q.textures[0] = &t.tex;
    g_blitProgram.copy[0] = g_blitProgram.copy[1] = nullptr;
    DrawQuad(q);
    FlushTarget(&linear);
    Sync();
    MarkAllDirty();
    g_targetFbo = ~0u;
    g_lastProgram = nullptr;
    out = linear.tex.surface;
    DCInvalidateRange(out.image, out.imageSize);
    linear.allocated = false;   // (its memory is the caller's now)
    linear.tex.surface.image = nullptr;
    return true;
}
// A tiled target the CPU is about to write: linear again, and it stays so.
void Untile(Texture& t)
{
    GX2Surface linear;
    if (!LinearCopy(t, linear)) return;
    Log("target %ux%u written by the CPU: linear again", linear.width, linear.height);
    GpuFree(t.tex.surface.image);
    t.tex.surface = linear;
    InitTextureRegs(&t.tex);
    for (auto& v : t.colorViews) v.reset();
    t.useSerial = 0;
}

void ReadColor(Texture& t, uint32_t layer, int x, int y, int w, int h, void* out, uint32_t outStride)
{
    GX2Surface linear;
    const bool fTiled = t.tex.surface.tileMode != GX2_TILE_MODE_LINEAR_ALIGNED;
    if (fTiled && !LinearCopy(t, linear)) return;
    const GX2Surface& sf = fTiled ? linear : t.tex.surface;
    FlushTarget(&t);
    Sync();
    MarkAllDirty();
    uint8_t* base = static_cast<uint8_t*>(sf.image) + size_t(layer) * SliceBytes(t);
    DCInvalidateRange(base, SliceBytes(t));
    for (int row = 0; row < h; ++row)
    {
        uint8_t* dst = static_cast<uint8_t*>(out) + size_t(row) * outStride;
        const int sy = y + row;
        for (int i = 0; i < w; ++i)
        {
            const int sx = x + i;
            uint8_t px[4] = {0, 0, 0, 0};
            if (sx >= 0 && sy >= 0 && sx < int(sf.width) && sy < int(sf.height))
                std::memcpy(px, base + (size_t(sy) * sf.pitch + size_t(sx)) * 4, 4);
            if (g_rgbaSwap) std::swap(px[0], px[3]), std::swap(px[1], px[2]);
            std::memcpy(dst + i * 4, px, 4);
        }
    }
    if (fTiled) GpuFree(linear.image);
}

// ------------------------------------------------------------------------------------------------ GL entry points
GLenum APIENTRY GetError()
{
    GLenum e = g_error;
    g_error = GL_NO_ERROR;
    return e;
}
const GLubyte* APIENTRY GetString(GLenum name)
{
    switch (name)
    {
    case GL_VERSION: return reinterpret_cast<const GLubyte*>("4.6.0 Wii U GX2");
    case GL_SHADING_LANGUAGE_VERSION: return reinterpret_cast<const GLubyte*>("4.60");
    case GL_VENDOR: return reinterpret_cast<const GLubyte*>("SafeHouse Wii U");
    case GL_RENDERER: return reinterpret_cast<const GLubyte*>("GX2 (CafeGLSL)");
    default: return reinterpret_cast<const GLubyte*>("");
    }
}
// (one extension: glad takes an empty list for a failure, malloc(0) being null on newlib)
const GLubyte* APIENTRY GetStringi(GLenum, GLuint) { return reinterpret_cast<const GLubyte*>("GL_CANE_wiiu_gx2"); }
void APIENTRY GetIntegerv(GLenum name, GLint* d)
{
    if (!d) return;
    switch (name)
    {
    case GL_NUM_EXTENSIONS: *d = 1; break;
    case GL_MAJOR_VERSION: *d = 4; break;
    case GL_MINOR_VERSION: *d = 6; break;
    case GL_CONTEXT_PROFILE_MASK: *d = GL_CONTEXT_CORE_PROFILE_BIT; break;
    case GL_CONTEXT_FLAGS: *d = 0; break;
    case GL_MAX_TEXTURE_SIZE: case GL_MAX_RENDERBUFFER_SIZE: *d = 8192; break;
    case GL_MAX_ARRAY_TEXTURE_LAYERS: *d = 256; break;
    case GL_MAX_SAMPLES: case GL_MAX_COLOR_ATTACHMENTS: case GL_MAX_DRAW_BUFFERS: *d = 1; break;
    case GL_MAX_DUAL_SOURCE_DRAW_BUFFERS: *d = 0; break;
    case GL_MAX_TEXTURE_IMAGE_UNITS: case GL_MAX_VERTEX_TEXTURE_IMAGE_UNITS: *d = 16; break;
    case GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS: *d = int(kMaxUnits); break;
    case GL_MAX_VERTEX_ATTRIBS: *d = int(kMaxAttribs); break;
    case GL_MAX_VERTEX_SHADER_STORAGE_BLOCKS: case GL_MAX_COMBINED_SHADER_STORAGE_BLOCKS: case GL_MAX_SHADER_STORAGE_BUFFER_BINDINGS:
    case GL_MAX_FRAGMENT_SHADER_STORAGE_BLOCKS: *d = 0; break;
    case GL_MAX_SHADER_STORAGE_BLOCK_SIZE: *d = 0; break;
    case kTextureBufferOffsetAlignment: case GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT: case GL_SHADER_STORAGE_BUFFER_OFFSET_ALIGNMENT: *d = 256; break;
    case kMaxTextureBufferSize: *d = int(kTboWidth * kTboMaxRows); break;
    case GL_MAX_UNIFORM_BLOCK_SIZE: *d = 65536; break;
    case GL_MAX_UNIFORM_BUFFER_BINDINGS: *d = 14; break;
    case GL_MAX_VIEWPORT_DIMS: d[0] = d[1] = 8192; break;
    case GL_VIEWPORT: std::memcpy(d, s.viewport, sizeof(s.viewport)); break;
    case GL_SCISSOR_BOX: std::memcpy(d, s.scissor, sizeof(s.scissor)); break;
    case GL_DRAW_FRAMEBUFFER_BINDING: *d = GLint(s.drawFbo); break;
    case GL_READ_FRAMEBUFFER_BINDING: *d = GLint(s.readFbo); break;
    case GL_RENDERBUFFER_BINDING: *d = GLint(s.renderbuffer); break;
    case GL_CURRENT_PROGRAM: *d = GLint(s.program); break;
    case GL_ACTIVE_TEXTURE: *d = GLint(GL_TEXTURE0 + s.activeUnit); break;
    case GL_TEXTURE_BINDING_2D: *d = GLint(s.units[s.activeUnit].tex2D); break;
    case GL_TEXTURE_BINDING_2D_ARRAY: *d = GLint(s.units[s.activeUnit].tex2DArray); break;
    case kTextureBufferBinding: *d = GLint(s.units[s.activeUnit].texBuffer); break;
    case GL_SAMPLER_BINDING: *d = GLint(s.units[s.activeUnit].sampler); break;
    case GL_VERTEX_ARRAY_BINDING: *d = GLint(s.vao); break;
    case GL_ARRAY_BUFFER_BINDING: *d = GLint(s.arrayBuffer); break;
    case GL_ELEMENT_ARRAY_BUFFER_BINDING: *d = GLint(CurrentVao().element); break;
    case GL_UNIFORM_BUFFER_BINDING: *d = GLint(s.uniformBuffer); break;
    case GL_BLEND_SRC_RGB: *d = GLint(s.blendSrcRgb); break;
    case GL_BLEND_DST_RGB: *d = GLint(s.blendDstRgb); break;
    case GL_BLEND_SRC_ALPHA: *d = GLint(s.blendSrcA); break;
    case GL_BLEND_DST_ALPHA: *d = GLint(s.blendDstA); break;
    case GL_BLEND_EQUATION_RGB: *d = GLint(s.blendEqRgb); break;
    case GL_BLEND_EQUATION_ALPHA: *d = GLint(s.blendEqA); break;
    case GL_DEPTH_FUNC: *d = GLint(s.depthFunc); break;
    case GL_DEPTH_WRITEMASK: *d = s.depthMask; break;
    case GL_CULL_FACE_MODE: *d = GLint(s.cullFace); break;
    case GL_FRONT_FACE: *d = GLint(s.frontFace); break;
    case GL_STENCIL_FUNC: *d = GLint(s.stencilFunc[0]); break;
    case GL_STENCIL_REF: *d = s.stencilRef[0]; break;
    case GL_STENCIL_VALUE_MASK: *d = GLint(s.stencilValueMask[0]); break;
    case GL_STENCIL_WRITEMASK: *d = GLint(s.stencilWriteMask[0]); break;
    case GL_STENCIL_FAIL: *d = GLint(s.stencilFail[0]); break;
    case GL_STENCIL_PASS_DEPTH_FAIL: *d = GLint(s.stencilZFail[0]); break;
    case GL_STENCIL_PASS_DEPTH_PASS: *d = GLint(s.stencilZPass[0]); break;
    case GL_STENCIL_CLEAR_VALUE: *d = s.clearStencil; break;
    case GL_COLOR_WRITEMASK: for (int i = 0; i < 4; ++i) d[i] = s.colorMask[i]; break;
    case GL_UNPACK_ALIGNMENT: *d = s.unpackAlignment; break;
    case GL_UNPACK_ROW_LENGTH: *d = s.unpackRowLength; break;
    case GL_PACK_ALIGNMENT: *d = s.packAlignment; break;
    case GL_PACK_ROW_LENGTH: *d = s.packRowLength; break;
    case GL_BLEND: *d = s.blend; break;
    case GL_DEPTH_TEST: *d = s.depthTest; break;
    case GL_STENCIL_TEST: *d = s.stencilTest; break;
    case GL_CULL_FACE: *d = s.cull; break;
    case GL_SCISSOR_TEST: *d = s.scissorTest; break;
    default: *d = 0; break;
    }
}
void APIENTRY GetFloatv(GLenum name, GLfloat* d)
{
    if (!d) return;
    switch (name)
    {
    case GL_DEPTH_CLEAR_VALUE: *d = s.clearDepth; return;
    case GL_COLOR_CLEAR_VALUE: std::memcpy(d, s.clearColor, sizeof(s.clearColor)); return;
    case GL_BLEND_COLOR: std::memcpy(d, s.blendColor, sizeof(s.blendColor)); return;
    case GL_DEPTH_RANGE: d[0] = s.depthNear, d[1] = s.depthFar; return;
    case GL_LINE_WIDTH: *d = s.lineWidth; return;
    case kMaxAnisotropy: *d = 16.0f; return;
    default: break;
    }
    GLint v[4] = {};
    GetIntegerv(name, v);
    const int n = name == GL_VIEWPORT || name == GL_SCISSOR_BOX || name == GL_COLOR_WRITEMASK ? 4 : name == GL_MAX_VIEWPORT_DIMS ? 2 : 1;
    for (int i = 0; i < n; ++i) d[i] = float(v[i]);
}
void APIENTRY GetBooleanv(GLenum name, GLboolean* d)
{
    if (!d) return;
    GLint v[4] = {};
    GetIntegerv(name, v);
    const int n = name == GL_COLOR_WRITEMASK ? 4 : 1;
    for (int i = 0; i < n; ++i) d[i] = v[i] ? GL_TRUE : GL_FALSE;
}
void APIENTRY GetDoublev(GLenum name, GLdouble* d)
{
    if (!d) return;
    GLfloat f[4] = {};
    GetFloatv(name, f);
    d[0] = f[0];
}
bool* EnableFlag(GLenum cap)
{
    switch (cap)
    {
    case GL_BLEND: return &s.blend;
    case GL_DEPTH_TEST: return &s.depthTest;
    case GL_STENCIL_TEST: return &s.stencilTest;
    case GL_CULL_FACE: return &s.cull;
    case GL_SCISSOR_TEST: return &s.scissorTest;
    default: return nullptr;
    }
}
void APIENTRY Enable(GLenum cap)
{
    if (bool* f = EnableFlag(cap)) *f = true;
}
void APIENTRY Disable(GLenum cap)
{
    if (bool* f = EnableFlag(cap)) *f = false;
}
GLboolean APIENTRY IsEnabled(GLenum cap)
{
    bool* f = EnableFlag(cap);
    return f && *f ? GL_TRUE : GL_FALSE;
}
void APIENTRY Viewport(GLint x, GLint y, GLsizei w, GLsizei h) { s.viewport[0] = x, s.viewport[1] = y, s.viewport[2] = w, s.viewport[3] = h; }
void APIENTRY Scissor(GLint x, GLint y, GLsizei w, GLsizei h) { s.scissor[0] = x, s.scissor[1] = y, s.scissor[2] = w, s.scissor[3] = h; }
void APIENTRY DepthRange(GLdouble n, GLdouble f) { s.depthNear = float(n), s.depthFar = float(f); }
void APIENTRY DepthRangef(GLfloat n, GLfloat f) { s.depthNear = n, s.depthFar = f; }
void APIENTRY ClearColor(GLfloat r, GLfloat g, GLfloat b, GLfloat a) { s.clearColor[0] = r, s.clearColor[1] = g, s.clearColor[2] = b, s.clearColor[3] = a; }
void APIENTRY ClearDepth(GLdouble d) { s.clearDepth = float(d); }
void APIENTRY ClearDepthf(GLfloat d) { s.clearDepth = d; }
void APIENTRY ClearStencil(GLint v) { s.clearStencil = v; }
void APIENTRY ColorMask(GLboolean r, GLboolean g, GLboolean b, GLboolean a) { s.colorMask[0] = r, s.colorMask[1] = g, s.colorMask[2] = b, s.colorMask[3] = a; }
void APIENTRY DepthMask(GLboolean f) { s.depthMask = f; }
void APIENTRY DepthFunc(GLenum f) { s.depthFunc = f; }
void APIENTRY StencilMaskSeparate(GLenum face, GLuint m)
{
    if (face != GL_BACK) s.stencilWriteMask[0] = m;
    if (face != GL_FRONT) s.stencilWriteMask[1] = m;
}
void APIENTRY StencilMask(GLuint m) { StencilMaskSeparate(GL_FRONT_AND_BACK, m); }
void APIENTRY StencilFuncSeparate(GLenum face, GLenum func, GLint ref, GLuint mask)
{
    for (int i = 0; i < 2; ++i)
        if ((i == 0 && face != GL_BACK) || (i == 1 && face != GL_FRONT)) s.stencilFunc[i] = func, s.stencilRef[i] = ref, s.stencilValueMask[i] = mask;
}
void APIENTRY StencilFunc(GLenum func, GLint ref, GLuint mask) { StencilFuncSeparate(GL_FRONT_AND_BACK, func, ref, mask); }
void APIENTRY StencilOpSeparate(GLenum face, GLenum fail, GLenum zfail, GLenum zpass)
{
    for (int i = 0; i < 2; ++i)
        if ((i == 0 && face != GL_BACK) || (i == 1 && face != GL_FRONT)) s.stencilFail[i] = fail, s.stencilZFail[i] = zfail, s.stencilZPass[i] = zpass;
}
void APIENTRY StencilOp(GLenum fail, GLenum zfail, GLenum zpass) { StencilOpSeparate(GL_FRONT_AND_BACK, fail, zfail, zpass); }
void APIENTRY BlendFuncSeparate(GLenum sr, GLenum dr, GLenum sa, GLenum da) { s.blendSrcRgb = sr, s.blendDstRgb = dr, s.blendSrcA = sa, s.blendDstA = da; }
void APIENTRY BlendFunc(GLenum src, GLenum dst) { BlendFuncSeparate(src, dst, src, dst); }
void APIENTRY BlendEquationSeparate(GLenum rgb, GLenum a) { s.blendEqRgb = rgb, s.blendEqA = a; }
void APIENTRY BlendEquation(GLenum e) { BlendEquationSeparate(e, e); }
void APIENTRY BlendColor(GLfloat r, GLfloat g, GLfloat b, GLfloat a) { s.blendColor[0] = r, s.blendColor[1] = g, s.blendColor[2] = b, s.blendColor[3] = a; }
void APIENTRY CullFace(GLenum m) { s.cullFace = m; }
void APIENTRY FrontFace(GLenum m) { s.frontFace = m; }
void APIENTRY LineWidth(GLfloat w) { s.lineWidth = w; }
void APIENTRY PointSize(GLfloat) {}
void APIENTRY PolygonMode(GLenum, GLenum) {}
void APIENTRY PixelStorei(GLenum name, GLint v)
{
    switch (name)
    {
    case GL_UNPACK_ALIGNMENT: s.unpackAlignment = v; break;
    case GL_UNPACK_ROW_LENGTH: s.unpackRowLength = v; break;
    case GL_PACK_ALIGNMENT: s.packAlignment = v; break;
    case GL_PACK_ROW_LENGTH: s.packRowLength = v; break;
    default: break;
    }
}
void APIENTRY Finish()
{
    if (!g_ready) return;
    FlushTarget(g_target.color);
    FlushTarget(g_target.depth);
    Sync();
    MarkAllDirty();
}
void APIENTRY Flush()
{
    if (g_ready) GX2Flush();
}
void APIENTRY MemoryBarrier(GLbitfield) {}
void APIENTRY DrawBuffer(GLenum) {}
void APIENTRY DrawBuffers(GLsizei, const GLenum*) {}
void APIENTRY ReadBuffer(GLenum) {}
void APIENTRY InvalidateFramebuffer(GLenum, GLsizei, const GLenum*) {}
void APIENTRY ClipControl(GLenum, GLenum depth) { s.halfZ = depth == 0x935F; /* GL_ZERO_TO_ONE */ }

// buffers
void APIENTRY GenBuffers(GLsizei n, GLuint* names)
{
    for (GLsizei i = 0; i < n; ++i) names[i] = g_buffers.Gen();
}
void APIENTRY DeleteBuffers(GLsizei n, const GLuint* names)
{
    ++g_inputSerial;
    for (GLsizei i = 0; i < n; ++i)
    {
        const GLuint b = names[i];
        if (!b) continue;
        for (GLuint* p : {&s.arrayBuffer, &s.copyRead, &s.copyWrite, &s.uniformBuffer, &s.storageBuffer, &s.indirectBuffer, &s.textureBuffer,
                          &s.pixelPack, &s.pixelUnpack, &CurrentVao().element})
            if (*p == b) *p = 0;
        g_buffers.Delete(b);
    }
}
GLboolean APIENTRY IsBuffer(GLuint b) { return g_buffers.Get(b) ? GL_TRUE : GL_FALSE; }
// (Cemu only: a GL call from the game's step beside the drawing, which must not make any)
void CheckThread(const char* what)
{
    static const bool s_f = CaneWiiU::IsCemu();
    static int s_c = 0;
    if (s_f && CaneWiiU::g_fStepBusy && CaneWiiU::OnStepThread() && s_c++ < 20) Log("ERROR: %s on the step thread", what);
}
void APIENTRY BindBuffer(GLenum target, GLuint b)
{
    CheckThread("BindBuffer");
    BufferBinding(target) = b;
    g_buffers.Ensure(b);
}
void APIENTRY BindBufferBase(GLenum target, GLuint, GLuint b) { BindBuffer(target, b); }
void APIENTRY BindBufferRange(GLenum target, GLuint, GLuint b, GLintptr, GLsizeiptr) { BindBuffer(target, b); }
void APIENTRY BufferData(GLenum target, GLsizeiptr size, const void* data, GLenum)
{
    CheckThread("BufferData");
    GLTimer timer(kTimeBuffer);
    Buffer* b = BoundBuffer(target);
    if (!b) return;
    const uint32_t cb = uint32_t(std::max<GLsizeiptr>(size, 0));
    if (!b->data || b->size != cb || b->external || Busy(b->useSerial)) Reallocate(*b, cb, false);
    if (!b->data) return;
    if (data) GpuCopy(b->data, data, cb), GpuWritten(b->data, cb, kBufferInvalidate);   // (else: nothing written yet)
    ++b->writes;
    ++g_inputSerial;
}
// A buffer the GPU may still read, about to be written in part: moved to new memory with its contents copied, or, when
// large, the GPU waited for. The console's profile with one frame in flight: the glob colours' shared buffers, still
// read by the frame before, were copied whole every frame (42 % of a level's frame); a wait for the GPU happens at most
// about once a frame (after it nothing is in use until the next draws) and costs less.
// Profile 6: that wait was still 38 % of the time the game thread was not running (UploadGlobColorsGpu's colour
// writes). Written in place now, as GL_MAP_UNSYNCHRONIZED_BIT: the writes into the large shared buffers are new
// arena ranges or the glob colours, which at worst reach the frame before a frame early (syncwrites.txt: the wait).
bool SyncLargeWrites()
{
    static const int s_f = [] {
        FILE* pf = std::fopen((CaneWiiU::GetPaths().base + "/syncwrites.txt").c_str(), "r");
        if (pf) std::fclose(pf);
        const bool f = pf != nullptr;
        Log(f ? "large buffer writes wait for the GPU" : "large buffer writes in place");
        return f ? 1 : 0;
    }();
    return s_f != 0;
}
void MakeWritable(Buffer& b, bool keep)
{
    // (the small ones always get new memory: written in place, as builds 133 and 134 did on the console, they could change
    // under the frame before, which its GPU is often still drawing. The texture-buffer views follow the new memory)
    // (not one a draw of this same frame reads: those draws are only recorded so far, and would all read the last write)
    const bool fThisFrame = b.useSerial == g_serial;
    if (fThisFrame) ++(b.size >= (256u << 10) ? g_rewritesLarge : g_rewritesSmall);
    if (keep && b.size >= (256u << 10))
    {
        if (!SyncLargeWrites()) return;
        Sync();
        MarkAllDirty();
        return;
    }
    Reallocate(b, b.size, keep);
}
void APIENTRY BufferSubData(GLenum target, GLintptr offset, GLsizeiptr size, const void* data)
{
    GLTimer timer(kTimeBuffer);
    Buffer* b = BoundBuffer(target);
    if (!b || !b->data || !data || size <= 0 || uint32_t(offset + size) > b->size) return;
    if (Busy(b->useSerial)) MakeWritable(*b, true);
    GpuCopy(b->data + offset, data, size_t(size));
    GpuWritten(b->data + offset, uint32_t(size), kBufferInvalidate);
    ++b->writes;
    ++g_inputSerial;
}
void* APIENTRY MapBufferRange(GLenum target, GLintptr offset, GLsizeiptr length, GLbitfield access)
{
    GLTimer timer(kTimeBuffer);
    Buffer* b = BoundBuffer(target);
    if (!b || !b->data || uint32_t(offset + length) > b->size) return nullptr;
    if (Busy(b->useSerial)) MakeWritable(*b, !(access & GL_MAP_INVALIDATE_BUFFER_BIT));
    b->mapOffset = uint32_t(offset);
    b->mapLength = uint32_t(length);
    return b->data + offset;
}
GLboolean APIENTRY UnmapBuffer(GLenum target)
{
    Buffer* b = BoundBuffer(target);
    if (!b || !b->data) return GL_FALSE;
    GpuWritten(b->data + b->mapOffset, b->mapLength, kBufferInvalidate);
    ++b->writes;
    ++g_inputSerial;
    b->mapLength = 0;
    return GL_TRUE;
}
void APIENTRY TexBufferRange(GLenum target, GLenum, GLuint buffer, GLintptr offset, GLsizeiptr size)
{
    Texture* t = BoundTexture(target == kTextureBuffer ? kTextureBuffer : target);
    if (!t) return;
    t->target = kTextureBuffer;
    t->internal = GL_RGBA32UI;
    t->buffer = buffer;
    t->bufferOffset = uint32_t(offset);
    t->bufferRange = uint32_t(size);
    t->tboImage = nullptr;
    t->tboSource = nullptr;
    ++g_inputSerial;
}
void APIENTRY TexBuffer(GLenum target, GLenum format, GLuint buffer) { TexBufferRange(target, format, buffer, 0, 0); }

// textures
void APIENTRY GenTextures(GLsizei n, GLuint* names)
{
    CheckThread("GenTextures");
    for (GLsizei i = 0; i < n; ++i) names[i] = g_textures.Gen();
}
void KeptCopyPending();   // (below: the kept last copy, before its picture goes)
void APIENTRY DeleteTextures(GLsizei n, const GLuint* names)
{
    KeptCopyPending();
    ++g_inputSerial;
    for (GLsizei i = 0; i < n; ++i)
    {
        if (!names[i]) continue;
        Texture* t = g_textures.Get(names[i]);
        if (t && (t == g_target.color || t == g_target.depth)) g_target = Target{}, g_targetFbo = ~0u;
        for (Unit& u : s.units)
            for (GLuint* p : {&u.tex2D, &u.tex2DArray, &u.texBuffer})
                if (*p == names[i]) *p = 0;
        g_textures.Delete(names[i]);
    }
}
GLboolean APIENTRY IsTexture(GLuint t) { return g_textures.Get(t) ? GL_TRUE : GL_FALSE; }
void APIENTRY ActiveTexture(GLenum unit) { s.activeUnit = std::min<unsigned>(unit - GL_TEXTURE0, kMaxUnits - 1); }
void APIENTRY BindTexture(GLenum target, GLuint t)
{
    CheckThread("BindTexture");
    if (target == kTextureBuffer) ++g_inputSerial;
    UnitBinding(s.units[s.activeUnit], target) = t;
    if (Texture* tex = g_textures.Ensure(t))
        if (!tex->target) tex->target = target;
}
void APIENTRY TexImage2D(GLenum target, GLint level, GLint internal, GLsizei w, GLsizei h, GLint, GLenum format, GLenum type, const void* pixels)
{
    GLTimer timer(kTimeTexture);
    Texture* t = BoundTexture(target);
    if (!t || level != 0) return;
    GLenum fmt = GLenum(internal);
    if (fmt == GL_RGBA) fmt = GL_RGBA8;
    if (!t->allocated || t->tex.surface.width != uint32_t(w) || t->tex.surface.height != uint32_t(h) || t->internal != fmt)
    {
        Allocate(*t, target, fmt, uint32_t(w), uint32_t(h), 1);
        if (pixels) MakeCpuTiled(*t);
    }
    Upload(*t, 0, 0, 0, w, h, format, type, pixels);
}
void APIENTRY TexStorage2D(GLenum target, GLsizei, GLenum internal, GLsizei w, GLsizei h)
{
    if (Texture* t = BoundTexture(target)) Allocate(*t, target, internal, uint32_t(w), uint32_t(h), 1);
}
void APIENTRY TexStorage3D(GLenum target, GLsizei, GLenum internal, GLsizei w, GLsizei h, GLsizei d)
{
    if (Texture* t = BoundTexture(target)) Allocate(*t, target, internal, uint32_t(w), uint32_t(h), uint32_t(d));
}
void APIENTRY TexSubImage2D(GLenum target, GLint level, GLint x, GLint y, GLsizei w, GLsizei h, GLenum format, GLenum type, const void* pixels)
{
    GLTimer timer(kTimeTexture);
    Texture* t = BoundTexture(target);
    if (t && level == 0) Upload(*t, 0, x, y, w, h, format, type, pixels);
}
void APIENTRY TexSubImage3D(GLenum target, GLint level, GLint x, GLint y, GLint z, GLsizei w, GLsizei h, GLsizei d, GLenum format, GLenum type,
                            const void* pixels)
{
    GLTimer timer(kTimeTexture);
    Texture* t = BoundTexture(target);
    if (!t || level != 0 || !pixels) return;
    const uint32_t rowLength = s.unpackRowLength > 0 ? uint32_t(s.unpackRowLength) : uint32_t(w);
    const size_t layerBytes = size_t(Align(rowLength * 4, uint32_t(std::max(s.unpackAlignment, 1)))) * size_t(h);
    for (GLsizei i = 0; i < d; ++i)
        Upload(*t, uint32_t(z + i), x, y, w, h, format, type, static_cast<const uint8_t*>(pixels) + layerBytes * size_t(i));
}
void APIENTRY CompressedTexImage2D(GLenum, GLint, GLenum, GLsizei, GLsizei, GLint, GLsizei, const void*) { Log("compressed textures not handled"); }
void APIENTRY CompressedTexSubImage2D(GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLsizei, const void*) {}
void APIENTRY GenerateMipmap(GLenum) {}
void SetParam(SamplerParams& p, GLenum name, float v)
{
    switch (name)
    {
    case GL_TEXTURE_MIN_FILTER: p.minFilter = GLenum(v); break;
    case GL_TEXTURE_MAG_FILTER: p.magFilter = GLenum(v); break;
    case GL_TEXTURE_WRAP_S: p.wrapS = GLenum(v); break;
    case GL_TEXTURE_WRAP_T: p.wrapT = GLenum(v); break;
    case GL_TEXTURE_WRAP_R: p.wrapR = GLenum(v); break;
    case kAnisotropy: p.anisotropy = v; break;
    default: return;
    }
    ++p.version;
}
void APIENTRY TexParameteri(GLenum target, GLenum name, GLint v)
{
    if (Texture* t = BoundTexture(target)) SetParam(t->params, name, float(v));
}
void APIENTRY TexParameterf(GLenum target, GLenum name, GLfloat v)
{
    if (Texture* t = BoundTexture(target)) SetParam(t->params, name, v);
}
void APIENTRY GetTexLevelParameteriv(GLenum target, GLint level, GLenum name, GLint* d)
{
    Texture* t = BoundTexture(target);
    if (!d) return;
    *d = 0;
    if (!t || !t->allocated || level != 0) return;
    if (name == GL_TEXTURE_WIDTH) *d = GLint(t->tex.surface.width);
    else if (name == GL_TEXTURE_HEIGHT) *d = GLint(t->tex.surface.height);
    else if (name == GL_TEXTURE_DEPTH) *d = GLint(t->tex.surface.depth);
    else if (name == GL_TEXTURE_INTERNAL_FORMAT) *d = GLint(t->internal);
}
void APIENTRY GetTexImage(GLenum target, GLint level, GLenum format, GLenum type, void* pixels)
{
    Texture* t = BoundTexture(target);
    if (!t || !t->allocated || level != 0 || !pixels || t->depth || format != GL_RGBA || type != GL_UNSIGNED_BYTE) return;
    ReadColor(*t, 0, 0, 0, int(t->tex.surface.width), int(t->tex.surface.height), pixels, t->tex.surface.width * 4);
}
void APIENTRY GenSamplers(GLsizei n, GLuint* names)
{
    for (GLsizei i = 0; i < n; ++i) names[i] = g_samplers.Gen();
}
void APIENTRY DeleteSamplers(GLsizei n, const GLuint* names)
{
    for (GLsizei i = 0; i < n; ++i)
    {
        for (Unit& u : s.units)
            if (u.sampler == names[i]) u.sampler = 0;
        g_samplers.Delete(names[i]);
    }
}
void APIENTRY BindSampler(GLuint unit, GLuint sampler)
{
    if (unit < kMaxUnits) s.units[unit].sampler = sampler;
    g_samplers.Ensure(sampler);
}
void APIENTRY SamplerParameteri(GLuint sampler, GLenum name, GLint v)
{
    if (SamplerObject* so = g_samplers.Ensure(sampler)) SetParam(so->params, name, float(v));
}
void APIENTRY SamplerParameterf(GLuint sampler, GLenum name, GLfloat v)
{
    if (SamplerObject* so = g_samplers.Ensure(sampler)) SetParam(so->params, name, v);
}

// renderbuffers, framebuffers
void APIENTRY GenRenderbuffers(GLsizei n, GLuint* names)
{
    for (GLsizei i = 0; i < n; ++i) names[i] = g_renderbuffers.Gen();
}
void APIENTRY DeleteRenderbuffers(GLsizei n, const GLuint* names)
{
    for (GLsizei i = 0; i < n; ++i)
    {
        Texture* t = g_renderbuffers.Get(names[i]);
        if (t && (t == g_target.color || t == g_target.depth)) g_target = Target{}, g_targetFbo = ~0u;
        g_renderbuffers.Delete(names[i]);
    }
}
void APIENTRY BindRenderbuffer(GLenum, GLuint rb)
{
    s.renderbuffer = rb;
    g_renderbuffers.Ensure(rb);
}
void APIENTRY RenderbufferStorageMultisample(GLenum, GLsizei, GLenum internal, GLsizei w, GLsizei h)
{
    if (Texture* t = g_renderbuffers.Ensure(s.renderbuffer)) Allocate(*t, GL_RENDERBUFFER, internal, uint32_t(w), uint32_t(h), 1);
    g_targetFbo = ~0u;
}
void APIENTRY RenderbufferStorage(GLenum target, GLenum internal, GLsizei w, GLsizei h) { RenderbufferStorageMultisample(target, 0, internal, w, h); }
void APIENTRY GenFramebuffers(GLsizei n, GLuint* names)
{
    for (GLsizei i = 0; i < n; ++i) names[i] = g_framebuffers.Gen();
}
void APIENTRY DeleteFramebuffers(GLsizei n, const GLuint* names)
{
    for (GLsizei i = 0; i < n; ++i)
    {
        if (!names[i]) continue;
        if (s.drawFbo == names[i]) s.drawFbo = 0;
        if (s.readFbo == names[i]) s.readFbo = 0;
        if (g_targetFbo == names[i]) g_targetFbo = ~0u;
        g_framebuffers.Delete(names[i]);
    }
}
void APIENTRY BindFramebuffer(GLenum target, GLuint fbo)
{
    g_framebuffers.Ensure(fbo);
    if (target == GL_FRAMEBUFFER || target == GL_DRAW_FRAMEBUFFER) s.drawFbo = fbo;
    if (target == GL_FRAMEBUFFER || target == GL_READ_FRAMEBUFFER) s.readFbo = fbo;
}
Framebuffer* BoundFramebuffer(GLenum target) { return g_framebuffers.Get(target == GL_READ_FRAMEBUFFER ? s.readFbo : s.drawFbo); }
void Attach(GLenum target, GLenum attachment, GLuint name, bool renderbuffer, GLint layer)
{
    Framebuffer* f = BoundFramebuffer(target);
    if (!f) return;
    const Attachment a{name, renderbuffer, layer};
    if (attachment == GL_COLOR_ATTACHMENT0) f->color = a;
    else if (attachment == GL_DEPTH_ATTACHMENT) f->depth = a;
    else if (attachment == GL_STENCIL_ATTACHMENT) f->stencil = a;
    else if (attachment == GL_DEPTH_STENCIL_ATTACHMENT) f->depth = f->stencil = a;
    g_targetFbo = ~0u;
}
void APIENTRY FramebufferTexture2D(GLenum target, GLenum attachment, GLenum, GLuint tex, GLint) { Attach(target, attachment, tex, false, 0); }
void APIENTRY FramebufferTextureLayer(GLenum target, GLenum attachment, GLuint tex, GLint, GLint layer) { Attach(target, attachment, tex, false, layer); }
void APIENTRY FramebufferRenderbuffer(GLenum target, GLenum attachment, GLenum, GLuint rb) { Attach(target, attachment, rb, true, 0); }
GLenum APIENTRY CheckFramebufferStatus(GLenum target)
{
    const Target t = TargetOf(target == GL_READ_FRAMEBUFFER ? s.readFbo : s.drawFbo);
    return t.color || t.depth ? GL_FRAMEBUFFER_COMPLETE : GL_FRAMEBUFFER_INCOMPLETE_MISSING_ATTACHMENT;
}

// vertex arrays
void APIENTRY GenVertexArrays(GLsizei n, GLuint* names)
{
    for (GLsizei i = 0; i < n; ++i) names[i] = g_vaos.Gen();
}
void APIENTRY DeleteVertexArrays(GLsizei n, const GLuint* names)
{
    ++g_inputSerial;
    for (GLsizei i = 0; i < n; ++i)
    {
        if (s.vao == names[i]) s.vao = 0;
        g_vaos.Delete(names[i]);
    }
}
void APIENTRY BindVertexArray(GLuint vao)
{
    if (s.vao != vao) ++g_inputSerial, ++g_vaoBinds;
    s.vao = vao;
    g_vaos.Ensure(vao);
}
void APIENTRY EnableVertexAttribArray(GLuint i)
{
    ++g_inputSerial;
    if (i < kMaxAttribs) CurrentVao().a[i].enabled = true;
}
void APIENTRY DisableVertexAttribArray(GLuint i)
{
    ++g_inputSerial;
    if (i < kMaxAttribs) CurrentVao().a[i].enabled = false;
}
void APIENTRY VertexAttribPointer(GLuint i, GLint size, GLenum type, GLboolean normalized, GLsizei stride, const void* pointer)
{
    if (i >= kMaxAttribs) return;
    Attrib& a = CurrentVao().a[i];
    a.size = size == GL_BGRA ? 4 : size;
    a.type = type;
    a.normalized = normalized;
    a.integer = false;
    a.stride = stride;
    a.offset = uint32_t(reinterpret_cast<uintptr_t>(pointer));
    a.buffer = s.arrayBuffer;
    ++g_inputSerial;
}
void APIENTRY VertexAttribIPointer(GLuint i, GLint size, GLenum type, GLsizei stride, const void* pointer)
{
    VertexAttribPointer(i, size, type, GL_FALSE, stride, pointer);
    ++g_inputSerial;
    if (i < kMaxAttribs) CurrentVao().a[i].integer = true;
}
void APIENTRY VertexAttribDivisor(GLuint i, GLuint divisor)
{
    ++g_inputSerial;
    if (i < kMaxAttribs) CurrentVao().a[i].divisor = divisor;
}
void APIENTRY VertexAttrib4f(GLuint i, GLfloat x, GLfloat y, GLfloat z, GLfloat w)
{
    if (i >= kMaxAttribs) return;
    s.generic[i][0] = x, s.generic[i][1] = y, s.generic[i][2] = z, s.generic[i][3] = w;
    ++g_inputSerial;
}
void APIENTRY VertexAttrib1f(GLuint i, GLfloat x) { VertexAttrib4f(i, x, 0, 0, 1); }
void APIENTRY VertexAttrib2f(GLuint i, GLfloat x, GLfloat y) { VertexAttrib4f(i, x, y, 0, 1); }
void APIENTRY VertexAttrib3f(GLuint i, GLfloat x, GLfloat y, GLfloat z) { VertexAttrib4f(i, x, y, z, 1); }
void APIENTRY GetVertexAttribiv(GLuint i, GLenum name, GLint* d)
{
    if (!d) return;
    *d = 0;
    if (i >= kMaxAttribs) return;
    const Attrib& a = CurrentVao().a[i];
    switch (name)
    {
    case GL_VERTEX_ATTRIB_ARRAY_ENABLED: *d = a.enabled; break;
    case GL_VERTEX_ATTRIB_ARRAY_BUFFER_BINDING: *d = GLint(a.buffer); break;
    case GL_VERTEX_ATTRIB_ARRAY_SIZE: *d = a.size; break;
    case GL_VERTEX_ATTRIB_ARRAY_TYPE: *d = GLint(a.type); break;
    case GL_VERTEX_ATTRIB_ARRAY_NORMALIZED: *d = a.normalized; break;
    case GL_VERTEX_ATTRIB_ARRAY_STRIDE: *d = a.stride; break;
    case GL_VERTEX_ATTRIB_ARRAY_INTEGER: *d = a.integer; break;
    case GL_VERTEX_ATTRIB_ARRAY_DIVISOR: *d = GLint(a.divisor); break;
    default: break;
    }
}

// shaders, programs
GLuint APIENTRY CreateShader(GLenum type)
{
    const GLuint n = g_shaders.Gen();
    g_shaders.Get(n)->type = type;
    return n;
}
void APIENTRY DeleteShader(GLuint n) { g_shaders.Delete(n); }
void APIENTRY ShaderSource(GLuint n, GLsizei count, const GLchar* const* strings, const GLint* lengths)
{
    Shader* sh = g_shaders.Get(n);
    if (!sh) return;
    sh->source.clear();
    for (GLsizei i = 0; i < count; ++i)
        sh->source += lengths && lengths[i] >= 0 ? std::string(strings[i], size_t(lengths[i])) : std::string(strings[i]);
}
void APIENTRY CompileShader(GLuint) {}
void APIENTRY GetShaderiv(GLuint n, GLenum name, GLint* d)
{
    if (!d) return;
    if (name == GL_COMPILE_STATUS) *d = g_shaders.Get(n) ? GL_TRUE : GL_FALSE;
    else if (name == GL_SHADER_TYPE) *d = g_shaders.Get(n) ? GLint(g_shaders.Get(n)->type) : 0;
    else *d = 0;
}
void APIENTRY GetShaderInfoLog(GLuint, GLsizei max, GLsizei* length, GLchar* log)
{
    if (length) *length = 0;
    if (log && max > 0) *log = 0;
}
GLuint APIENTRY CreateProgram() { return g_programs.Gen(); }
void APIENTRY DeleteProgram(GLuint n)
{
    Program* p = g_programs.Get(n);
    if (!p) return;
    if (g_lastProgram == p) g_lastProgram = nullptr;
    if (s.program == n) s.program = 0;
    // (the GPU may still run its shaders this frame)
    Sync();
    MarkAllDirty();
    g_programs.Delete(n);
}
void APIENTRY AttachShader(GLuint program, GLuint shader)
{
    if (Program* p = g_programs.Get(program)) p->shaders.push_back(shader);
}
void APIENTRY LinkProgram(GLuint program)
{
    Program* p = g_programs.Get(program);
    if (!p) return;
    std::string vs, fs;
    bool geometry = false;
    for (GLuint n : p->shaders)
        if (Shader* sh = g_shaders.Get(n))
        {
            if (sh->type == GL_VERTEX_SHADER) vs = sh->source;
            else if (sh->type == GL_FRAGMENT_SHADER) fs = sh->source;
            else geometry = true;
        }
    if (geometry || vs.empty() || fs.empty())
    {
        p->linked = false;
        p->log = geometry ? "no geometry stage on the Wii U" : "a vertex and a fragment shader are needed";
        Log("program %u: %s", program, p->log.c_str());
        return;
    }
    char what[64];
    std::snprintf(what, sizeof(what), "program %u", program);
    Log("program %u: compiling", program);
    if (Link(*p, vs, fs, what))
        Log("program %u linked: %u + %u uniforms, %zu samplers, attributes 0x%x", program, p->vs->uniformVarCount, p->ps->uniformVarCount,
            p->samplers.size(), p->attribMask);
}
void APIENTRY GetProgramiv(GLuint n, GLenum name, GLint* d)
{
    if (!d) return;
    Program* p = g_programs.Get(n);
    *d = 0;
    if (!p) return;
    switch (name)
    {
    case GL_LINK_STATUS: case GL_VALIDATE_STATUS: *d = p->linked ? GL_TRUE : GL_FALSE; break;
    case GL_INFO_LOG_LENGTH: *d = p->log.empty() ? 0 : GLint(p->log.size() + 1); break;
    case GL_ACTIVE_UNIFORMS: *d = GLint(p->uniforms.size()); break;
    case GL_ATTACHED_SHADERS: *d = GLint(p->shaders.size()); break;
    default: break;
    }
}
void APIENTRY GetProgramInfoLog(GLuint n, GLsizei max, GLsizei* length, GLchar* log)
{
    Program* p = g_programs.Get(n);
    const std::string& l = p ? p->log : std::string();
    const GLsizei len = max > 0 ? std::min<GLsizei>(GLsizei(l.size()), max - 1) : 0;
    if (log && max > 0)
    {
        std::memcpy(log, l.data(), size_t(len));
        log[len] = 0;
    }
    if (length) *length = len;
}
GLenum GlType(const Uniform& u)
{
    if (u.sampler) return u.target == GL_TEXTURE_2D_ARRAY ? GL_SAMPLER_2D_ARRAY : u.target == kTextureBuffer ? GL_UNSIGNED_INT_SAMPLER_BUFFER : GL_SAMPLER_2D;
    switch (u.type)
    {
    case GX2_SHADER_VAR_TYPE_INT: return GL_INT;
    case GX2_SHADER_VAR_TYPE_UINT: return GL_UNSIGNED_INT;
    case GX2_SHADER_VAR_TYPE_FLOAT2: return GL_FLOAT_VEC2;
    case GX2_SHADER_VAR_TYPE_FLOAT3: return GL_FLOAT_VEC3;
    case GX2_SHADER_VAR_TYPE_FLOAT4: return GL_FLOAT_VEC4;
    case GX2_SHADER_VAR_TYPE_FLOAT3X3: return GL_FLOAT_MAT3;
    case GX2_SHADER_VAR_TYPE_FLOAT4X4: return GL_FLOAT_MAT4;
    case GX2_SHADER_VAR_TYPE_INT2: return GL_INT_VEC2;
    default: return GL_FLOAT;
    }
}
void APIENTRY GetActiveUniform(GLuint program, GLuint index, GLsizei max, GLsizei* length, GLint* size, GLenum* type, GLchar* name)
{
    Program* p = g_programs.Get(program);
    if (!p || index >= p->uniforms.size()) return;
    const Uniform& u = p->uniforms[index];
    if (size) *size = GLint(u.count);
    if (type) *type = GlType(u);
    const GLsizei len = max > 0 ? std::min<GLsizei>(GLsizei(u.name.size()), max - 1) : 0;
    if (name && max > 0)
    {
        std::memcpy(name, u.name.data(), size_t(len));
        name[len] = 0;
    }
    if (length) *length = len;
}
void APIENTRY UseProgram(GLuint n) {
    CheckThread("UseProgram"); s.program = n; }
GLint APIENTRY GetUniformLocation(GLuint program, const GLchar* name)
{
    Program* p = g_programs.Get(program);
    if (!p || !name) return -1;
    uint32_t element = 0;
    const std::string base = BaseName(name, &element);
    auto it = p->byName.find(base);
    if (it == p->byName.end()) return -1;
    return GLint(uint32_t(it->second) << 8 | std::min<uint32_t>(element, 255));
}
GLuint APIENTRY GetUniformBlockIndex(GLuint, const GLchar*) { return GL_INVALID_INDEX; }
void APIENTRY UniformBlockBinding(GLuint, GLuint, GLuint) {}

// glUniform*: `count` elements of `rows` x `cols` words at the location
void WriteUniform(GLint location, const void* values, uint32_t rows, uint32_t cols, GLsizei count, bool isInt)
{
    Program* p = g_programs.Get(s.program);
    if (!p || location < 0 || count <= 0) return;
    const uint32_t index = uint32_t(location) >> 8, element = uint32_t(location) & 255;
    if (index >= p->uniforms.size()) return;
    Uniform& u = p->uniforms[index];
    if (u.sampler)
    {
        if (isInt) u.unit = *static_cast<const GLint*>(values), ++g_inputSerial;
        return;
    }
    uint32_t urows, ucols;
    TypeShape(u.type, urows, ucols);
    const uint32_t stride = ElementStride(u.type);
    const bool uniformInt = IsIntType(u.type);
    const uint32_t* src = static_cast<const uint32_t*>(values);
    for (int stage = 0; stage < 2; ++stage)
    {
        if (u.offset[stage] < 0) continue;
        std::vector<uint32_t>& b = p->block[stage];
        uint32_t diff = 0;
        for (GLsizei e = 0; e < GLsizei(count); ++e)
        {
            if (element + uint32_t(e) >= u.count) break;
            const uint32_t at = uint32_t(u.offset[stage]) + (element + uint32_t(e)) * stride;
            for (uint32_t c = 0; c < cols; ++c)
                for (uint32_t r = 0; r < rows; ++r)
                {
                    const size_t word = (at + c * 16) / 4 + r;
                    if (word >= b.size()) continue;
                    uint32_t v = src[(size_t(e) * cols + c) * rows + r];
                    if (isInt != uniformInt)
                    {
                        // (glUniform1i on a float, glUniform1f on an int: converted)
                        if (isInt) { float f = float(int32_t(v)); std::memcpy(&v, &f, 4); }
                        else { float f; std::memcpy(&f, &v, 4); v = uint32_t(int32_t(f)); }
                    }
                    if (g_shaderMode == GX2_SHADER_MODE_UNIFORM_BLOCK) v = Swap32(v);
                    diff |= b[word] ^ v;
                    b[word] = v;
                }
        }
        if (diff && !u.run) ++p->baseSerial;
        p->dirty[stage] = true;
    }
}
void APIENTRY Uniform1i(GLint l, GLint v) { WriteUniform(l, &v, 1, 1, 1, true); }
void APIENTRY Uniform2i(GLint l, GLint x, GLint y) { const GLint v[2] = {x, y}; WriteUniform(l, v, 2, 1, 1, true); }
void APIENTRY Uniform1iv(GLint l, GLsizei n, const GLint* v) { WriteUniform(l, v, 1, 1, n, true); }
void APIENTRY Uniform1ui(GLint l, GLuint v) { WriteUniform(l, &v, 1, 1, 1, true); }
void APIENTRY Uniform1f(GLint l, GLfloat v) { WriteUniform(l, &v, 1, 1, 1, false); }
void APIENTRY Uniform2f(GLint l, GLfloat x, GLfloat y) { const GLfloat v[2] = {x, y}; WriteUniform(l, v, 2, 1, 1, false); }
void APIENTRY Uniform3f(GLint l, GLfloat x, GLfloat y, GLfloat z) { const GLfloat v[3] = {x, y, z}; WriteUniform(l, v, 3, 1, 1, false); }
void APIENTRY Uniform4f(GLint l, GLfloat x, GLfloat y, GLfloat z, GLfloat w) { const GLfloat v[4] = {x, y, z, w}; WriteUniform(l, v, 4, 1, 1, false); }
void APIENTRY Uniform1fv(GLint l, GLsizei n, const GLfloat* v) { WriteUniform(l, v, 1, 1, n, false); }
void APIENTRY Uniform2fv(GLint l, GLsizei n, const GLfloat* v) { WriteUniform(l, v, 2, 1, n, false); }
void APIENTRY Uniform3fv(GLint l, GLsizei n, const GLfloat* v) { WriteUniform(l, v, 3, 1, n, false); }
void APIENTRY Uniform4fv(GLint l, GLsizei n, const GLfloat* v) { WriteUniform(l, v, 4, 1, n, false); }
void Transposed(GLint l, GLsizei n, const GLfloat* v, uint32_t dim)
{
    std::vector<GLfloat> t(size_t(n) * dim * dim);
    for (GLsizei e = 0; e < n; ++e)
        for (uint32_t c = 0; c < dim; ++c)
            for (uint32_t r = 0; r < dim; ++r) t[size_t(e) * dim * dim + c * dim + r] = v[size_t(e) * dim * dim + r * dim + c];
    WriteUniform(l, t.data(), dim, dim, n, false);
}
void APIENTRY UniformMatrix3fv(GLint l, GLsizei n, GLboolean transpose, const GLfloat* v)
{
    if (transpose) Transposed(l, n, v, 3);
    else WriteUniform(l, v, 3, 3, n, false);
}
void APIENTRY UniformMatrix4fv(GLint l, GLsizei n, GLboolean transpose, const GLfloat* v)
{
    if (transpose) Transposed(l, n, v, 4);
    else WriteUniform(l, v, 4, 4, n, false);
}

// draws
void APIENTRY DrawArrays(GLenum mode, GLint first, GLsizei count) { DrawArraysN(mode, first, count, 1, 0); }
void APIENTRY DrawArraysInstanced(GLenum mode, GLint first, GLsizei count, GLsizei n) { DrawArraysN(mode, first, count, n, 0); }
void APIENTRY DrawArraysInstancedBaseInstance(GLenum mode, GLint first, GLsizei count, GLsizei n, GLuint base) { DrawArraysN(mode, first, count, n, base); }
void APIENTRY DrawElements(GLenum mode, GLsizei count, GLenum type, const void* indices) { DrawIndexed(mode, count, type, uintptr_t(indices), 0, 1, 0); }
void APIENTRY DrawElementsBaseVertex(GLenum mode, GLsizei count, GLenum type, const void* indices, GLint bv) { DrawIndexed(mode, count, type, uintptr_t(indices), bv, 1, 0); }
void APIENTRY DrawElementsInstanced(GLenum mode, GLsizei count, GLenum type, const void* indices, GLsizei n) { DrawIndexed(mode, count, type, uintptr_t(indices), 0, n, 0); }
void APIENTRY DrawElementsInstancedBaseVertex(GLenum mode, GLsizei count, GLenum type, const void* indices, GLsizei n, GLint bv)
{
    DrawIndexed(mode, count, type, uintptr_t(indices), bv, n, 0);
}
void APIENTRY DrawElementsInstancedBaseInstance(GLenum mode, GLsizei count, GLenum type, const void* indices, GLsizei n, GLuint bi)
{
    DrawIndexed(mode, count, type, uintptr_t(indices), 0, n, bi);
}
void APIENTRY DrawElementsInstancedBaseVertexBaseInstance(GLenum mode, GLsizei count, GLenum type, const void* indices, GLsizei n, GLint bv, GLuint bi)
{
    DrawIndexed(mode, count, type, uintptr_t(indices), bv, n, bi);
}
// (the commands read on the CPU from the indirect buffer's memory)
void DrawCommands(GLenum mode, GLenum type, const uint8_t* pb, size_t cb, uintptr_t indirect, GLsizei drawcount, uint32_t step);
void APIENTRY MultiDrawElementsIndirect(GLenum mode, GLenum type, const void* indirect, GLsizei drawcount, GLsizei stride)
{
    Buffer* b = g_buffers.Get(s.indirectBuffer);
    if (!b || !b->data) return;
    DrawCommands(mode, type, b->data, b->size, uintptr_t(indirect), drawcount, stride ? uint32_t(stride) : 20);
}
// (the commands at pb + indirect, step bytes apart, inside pb's cb bytes)
void DrawCommands(GLenum mode, GLenum type, const uint8_t* pb, size_t cb, uintptr_t indirect, GLsizei drawcount, uint32_t step)
{
    const uint32_t isize = type == GL_UNSIGNED_SHORT ? 2 : 4;
    GLTimer timer(kTimeDraw);
    Buffer* ib = g_buffers.Get(CurrentVao().element);
    if (!ib || !ib->data)
    {
        Log("indirect draw without an index buffer");
        return;
    }
    // (the state validated once, before the first command drawn: no GL call comes between the commands of one call.
    // Validated for each, it was about a fifth of a level's frame on the console)
    bool fValid = false;
    const GX2PrimitiveMode prim = Primitive(mode);
    const GX2IndexType itype = IndexType(type);
    ++g_multiDraws;
    for (GLsizei i = 0; i < drawcount; ++i)
    {
        const uintptr_t at = indirect + size_t(i) * step;
        if (at + 20 > cb) break;
        uint32_t c[5];
        std::memcpy(c, pb + at, sizeof(c));
        if (int32_t(c[0]) <= 0 || int32_t(c[1]) <= 0) continue;
        if (!fValid)
        {
            if (!Validate(true))
            {
                ++g_drawsRefused;
                return;
            }
            fValid = true;
            ib->useSerial = g_serial;
        }
        ++g_draws;
        ++g_multiDrawCommands;
        GX2DrawIndexedEx2(prim, c[0], itype, ib->data + uintptr_t(c[2]) * isize, c[3], c[1], c[4]);
    }
}
void APIENTRY MultiDrawArraysIndirect(GLenum mode, const void* indirect, GLsizei drawcount, GLsizei stride)
{
    Buffer* b = g_buffers.Get(s.indirectBuffer);
    if (!b || !b->data) return;
    const uint32_t step = stride ? uint32_t(stride) : 16;
    for (GLsizei i = 0; i < drawcount; ++i)
    {
        const uintptr_t at = uintptr_t(indirect) + size_t(i) * step;
        if (at + 16 > b->size) break;
        uint32_t c[4];
        std::memcpy(c, b->data + at, sizeof(c));
        DrawArraysN(mode, GLint(c[2]), GLsizei(c[0]), GLsizei(c[1]), c[3]);
    }
}

// clears: a quad with the clear program, as GL clears (scissor and write masks apply)
bool FWholeWindow()
{
    static const bool s_fOff = SwitchFile("oldpresent.txt");
    return !s_fOff && s.drawFbo == 0 && !s.scissorTest && s.colorMask[0] && s.colorMask[1] && s.colorMask[2] && s.colorMask[3];
}
bool g_fDoingKept = false;
void ClearTarget(bool color, const float* rgba, bool depth, float z, bool stencil, GLint ref)
{
    if (!g_ready) return;
    if (color && !depth && !stencil && !g_fDoingKept && FWholeWindow())
    {
        g_kept = KeptCopy{};
        g_kept.clear = true;
        std::memcpy(g_kept.rgba, rgba, sizeof(g_kept.rgba));
        return;
    }
    ReserveRing(kRingReserve);
    ApplyTarget();
    const Target& t = g_target;
    color = color && t.color;
    depth = depth && t.depth && s.depthMask;
    stencil = stencil && t.depth && t.stencil && (s.stencilWriteMask[0] & 0xFF);
    if (!color && !depth && !stencil) return;
    GX2SetShaderMode(g_shaderMode);
    if (t.color) GX2SetColorBuffer(ColorView(*t.color, t.colorLayer), GX2_RENDER_TARGET_0);
    if (t.depth) GX2SetDepthBuffer(DepthView(*t.depth, t.depthLayer));
    const float dst[4] = {-1.0f, -1.0f, 1.0f, 1.0f}, src[4] = {0, 0, 1, 1};
    const float zc = z;   // (DrawQuad draws with [0, 1] clip depth)
    SetUniformWords(g_clearProgram, "uDst", dst, 4);
    SetUniformWords(g_clearProgram, "uSrc", src, 4);
    SetUniformWords(g_clearProgram, "uDepth", &zc, 1);
    SetUniformWords(g_clearProgram, "uColor", rgba, 4);
    QuadDraw q;
    q.program = &g_clearProgram;
    q.width = t.width;
    q.height = t.height;
    q.scissor = s.scissorTest ? s.scissor : nullptr;
    q.channelMask = color ? uint8_t((s.colorMask[0] ? 1 : 0) | (s.colorMask[1] ? 2 : 0) | (s.colorMask[2] ? 4 : 0) | (s.colorMask[3] ? 8 : 0)) : 0;
    q.depthWrite = depth;
    q.stencilWrite = stencil;
    q.stencilRef = uint8_t(ref);
    q.stencilWriteMask = uint8_t(s.stencilWriteMask[0]);
    DrawQuad(q);
    if (t.color) t.color->useSerial = g_serial;
    if (t.depth) t.depth->useSerial = g_serial;
    g_lastProgram = nullptr;
}
void APIENTRY Clear(GLbitfield mask)
{
    ++g_clears;
    if (DiagFrame())
        Log("clear fbo %u mask 0x%x colour %.2f %.2f %.2f %.2f depth %.3f stencil %d, depth func 0x%x halfZ %d", s.drawFbo, mask, s.clearColor[0],
            s.clearColor[1], s.clearColor[2], s.clearColor[3], s.clearDepth, s.clearStencil, s.depthFunc, int(s.halfZ));
    ClearTarget(mask & GL_COLOR_BUFFER_BIT, s.clearColor, mask & GL_DEPTH_BUFFER_BIT, s.clearDepth, mask & GL_STENCIL_BUFFER_BIT, s.clearStencil);
}
void APIENTRY ClearBufferfv(GLenum buffer, GLint, const GLfloat* v)
{
    if (!v) return;
    if (buffer == GL_COLOR) ClearTarget(true, v, false, 0, false, 0);
    else if (buffer == GL_DEPTH) ClearTarget(false, s.clearColor, true, v[0], false, 0);
}

// blits: the read framebuffer's colour drawn as a quad into the draw framebuffer
void APIENTRY BlitFramebuffer(GLint sx0, GLint sy0, GLint sx1, GLint sy1, GLint dx0, GLint dy0, GLint dx1, GLint dy1, GLbitfield mask, GLenum filter)
{
    if (!g_ready || !(mask & GL_COLOR_BUFFER_BIT)) return;
    ++g_blits;
    if (s.readFbo == 0 && !g_fDoingKept && (g_kept.clear || g_kept.source)) KeptCopyDone();
    const Target src = TargetOf(s.readFbo);
    if (!src.color) return;
    if (const GX2Surface& sw = g_windowColor.tex.surface; !g_fDoingKept && FWholeWindow() && src.color != &g_windowColor && src.colorLayer == 0 &&
        src.color->tex.surface.depth == 1 && src.width == sw.width && src.height == sw.height && sx0 == 0 && sy0 == 0 && dx0 == 0 && dy0 == 0 &&
        sx1 == GLint(sw.width) && dx1 == sx1 && sy1 == GLint(sw.height) && dy1 == sy1)
    {
        g_kept.clear = false;
        g_kept.source = src.color;
        g_kept.readFbo = s.readFbo;
        return;
    }
    ReserveRing(kRingReserve);
    ApplyTarget();
    const Target& dst = g_target;
    if (!dst.color) return;
    FlushTarget(src.color);
    if (DiagFrame())
    {
        uint8_t px[4];
        ReadColor(*src.color, src.colorLayer, int(src.width / 2), int(src.height / 2), 1, 1, px, 4);
        Log("blit %u -> %u: %ux%u (%d,%d %d,%d) -> %ux%u (%d,%d %d,%d), scissor %d, mask %u, source centre %02x %02x %02x %02x", s.readFbo,
            s.drawFbo, src.width, src.height, sx0, sy0, sx1, sy1, dst.width, dst.height, dx0, dy0, dx1, dy1, int(s.scissorTest),
            unsigned(s.colorMask[0]) | unsigned(s.colorMask[3]) << 3, px[0], px[1], px[2], px[3]);
    }
    // the source layer as a 2D texture of its own (linear: a slice is a plain image)
    GX2Texture view = src.color->tex;
    if (src.color->tex.surface.depth > 1)
    {
        view.surface.dim = GX2_SURFACE_DIM_TEXTURE_2D;
        view.surface.depth = 1;
        view.surface.image = static_cast<uint8_t*>(view.surface.image) + size_t(src.colorLayer) * SliceBytes(*src.color);
        view.surface.imageSize = SliceBytes(*src.color);
        view.viewNumSlices = 1;
        InitTextureRegs(&view);
    }
    const float W = float(src.width), H = float(src.height), DW = float(dst.width), DH = float(dst.height);
    const float uvs[4] = {float(sx0) / W, float(sy0) / H, float(sx1) / W, float(sy1) / H};
    const float pos[4] = {float(dx0) / DW * 2.0f - 1.0f, float(dy0) / DH * 2.0f - 1.0f, float(dx1) / DW * 2.0f - 1.0f, float(dy1) / DH * 2.0f - 1.0f};
    const float zero = 0.0f;
    SetUniformWords(g_blitProgram, "uDst", pos, 4);
    SetUniformWords(g_blitProgram, "uSrc", uvs, 4);
    SetUniformWords(g_blitProgram, "uDepth", &zero, 1);
    GX2SetShaderMode(g_shaderMode);
    GX2SetColorBuffer(ColorView(*dst.color, dst.colorLayer), GX2_RENDER_TARGET_0);
    if (dst.depth) GX2SetDepthBuffer(DepthView(*dst.depth, dst.depthLayer));
    QuadDraw q;
    q.program = &g_blitProgram;
    q.width = dst.width;
    q.height = dst.height;
    q.scissor = s.scissorTest ? s.scissor : nullptr;
    q.textures[0] = &view;
    q.linear = filter == GL_LINEAR;
    DrawQuad(q);
    src.color->useSerial = g_serial;
    dst.color->useSerial = g_serial;
    if (DiagFrame())
    {
        uint8_t px[4];
        Texture* d = dst.color;
        const uint32_t layer = dst.colorLayer;
        ReadColor(*d, layer, int(d->tex.surface.width / 2), int(d->tex.surface.height / 2), 1, 1, px, 4);
        Log("blit: destination centre after %02x %02x %02x %02x (window: %d)", px[0], px[1], px[2], px[3], int(d == &g_windowColor));
        g_target = Target{};
        g_targetFbo = ~0u;
    }
    g_lastProgram = nullptr;
    if (src.color == dst.color) FlushTarget(dst.color);
    ++dst.color->blits;
}

void KeptCopyDone()
{
    const KeptCopy k = g_kept;
    g_kept = KeptCopy{};
    if (!k.clear && !k.source) return;
    g_fDoingKept = true;
    const GLuint draw = s.drawFbo, read = s.readFbo;
    const auto scissor = s.scissorTest;
    std::decay_t<decltype(s.colorMask[0])> mask[4];
    for (int i = 0; i < 4; ++i) mask[i] = s.colorMask[i], s.colorMask[i] = 1;
    s.drawFbo = 0;
    s.scissorTest = false;
    if (k.clear) ClearTarget(true, k.rgba, false, 0, false, 0);
    if (k.source)
    {
        s.readFbo = k.readFbo;
        const GLint w = GLint(g_windowColor.tex.surface.width), h = GLint(g_windowColor.tex.surface.height);
        BlitFramebuffer(0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    }
    s.drawFbo = draw, s.readFbo = read, s.scissorTest = scissor;
    for (int i = 0; i < 4; ++i) s.colorMask[i] = mask[i];
    g_fDoingKept = false;
    g_dirty = true;
}

void KeptCopyPending() { if (g_kept.source) KeptCopyDone(); }
void APIENTRY ReadPixels(GLint x, GLint y, GLsizei w, GLsizei h, GLenum format, GLenum type, void* pixels)
{
    if (!pixels || w <= 0 || h <= 0) return;
    if (s.readFbo == 0) KeptCopyDone();
    const Target t = TargetOf(s.readFbo);
    if (format == GL_RGBA && type == GL_UNSIGNED_BYTE && t.color)
    {
        const uint32_t rowLength = s.packRowLength > 0 ? uint32_t(s.packRowLength) : uint32_t(w);
        ReadColor(*t.color, t.colorLayer, x, y, w, h, pixels, Align(rowLength * 4, uint32_t(std::max(s.packAlignment, 1))));
        return;
    }
    static bool s_warned = false;
    if (!s_warned) Log("glReadPixels 0x%x / 0x%x: zeros (only RGBA bytes of colour are read)", format, type);
    s_warned = true;
    const uint32_t bpp = format == GL_STENCIL_INDEX ? 1 : 4;
    const uint32_t stride = Align(uint32_t(w) * bpp, uint32_t(std::max(s.packAlignment, 1)));
    std::memset(pixels, 0, size_t(stride) * size_t(h));
}

// queries, syncs
void APIENTRY GenQueries(GLsizei n, GLuint* names)
{
    for (GLsizei i = 0; i < n; ++i) names[i] = g_queries.Gen();
}
void APIENTRY DeleteQueries(GLsizei n, const GLuint* names)
{
    for (GLsizei i = 0; i < n; ++i) g_queries.Delete(names[i]);
}
void APIENTRY BeginQuery(GLenum target, GLuint q)
{
    if (Query* p = g_queries.Ensure(q)) p->target = target;
}
void APIENTRY EndQuery(GLenum) {}
void APIENTRY QueryCounter(GLuint, GLenum) {}
void APIENTRY GetQueryObjectui64v(GLuint, GLenum name, GLuint64* d)
{
    if (d) *d = name == GL_QUERY_RESULT_AVAILABLE ? 1 : 0;
}
void APIENTRY GetQueryObjectuiv(GLuint, GLenum name, GLuint* d)
{
    if (d) *d = name == GL_QUERY_RESULT_AVAILABLE ? 1 : 0;
}
GLsync APIENTRY FenceSync(GLenum, GLbitfield)
{
    static uintptr_t s_next = 1;
    return reinterpret_cast<GLsync>(s_next++);
}
void APIENTRY DeleteSync(GLsync) {}
GLenum APIENTRY ClientWaitSync(GLsync, GLbitfield, GLuint64) { return GL_ALREADY_SIGNALED; }
void APIENTRY WaitSync(GLsync, GLbitfield, GLuint64) {}
void APIENTRY GetSynciv(GLsync, GLenum, GLsizei, GLsizei* length, GLint* values)
{
    if (length) *length = 1;
    if (values) *values = GL_SIGNALED;
}

// (entry points the game calls that are not here: logged with the caller's address once each)
int APIENTRY Unimplemented()
{
    static std::vector<void*> s_seen;
    void* caller = __builtin_return_address(0);
    if (std::find(s_seen.begin(), s_seen.end(), caller) == s_seen.end() && s_seen.size() < 64)
    {
        s_seen.push_back(caller);
        Log("an OpenGL entry point without an implementation was called from %p", caller);
    }
    return 0;
}

struct ProcEntry
{
    const char* name;
    void* fn;
};
#define P(name, fn) {"gl" name, reinterpret_cast<void*>(&fn)}
const ProcEntry kProcs[] = {
    P("GetError", GetError), P("GetString", GetString), P("GetStringi", GetStringi), P("GetIntegerv", GetIntegerv),
    P("GetBooleanv", GetBooleanv), P("GetFloatv", GetFloatv), P("GetDoublev", GetDoublev),
    P("Enable", Enable), P("Disable", Disable), P("IsEnabled", IsEnabled), P("Viewport", Viewport), P("Scissor", Scissor),
    P("DepthRange", DepthRange), P("DepthRangef", DepthRangef), P("ClearColor", ClearColor), P("ClearDepth", ClearDepth),
    P("ClearDepthf", ClearDepthf), P("ClearStencil", ClearStencil), P("Clear", Clear), P("ClearBufferfv", ClearBufferfv),
    P("ColorMask", ColorMask), P("DepthMask", DepthMask), P("DepthFunc", DepthFunc), P("StencilMask", StencilMask),
    P("StencilMaskSeparate", StencilMaskSeparate), P("StencilFunc", StencilFunc), P("StencilFuncSeparate", StencilFuncSeparate),
    P("StencilOp", StencilOp), P("StencilOpSeparate", StencilOpSeparate), P("BlendFunc", BlendFunc), P("BlendFuncSeparate", BlendFuncSeparate),
    P("BlendEquation", BlendEquation), P("BlendEquationSeparate", BlendEquationSeparate), P("BlendColor", BlendColor),
    P("CullFace", CullFace), P("FrontFace", FrontFace), P("LineWidth", LineWidth), P("PointSize", PointSize), P("PolygonMode", PolygonMode),
    P("PixelStorei", PixelStorei), P("Finish", Finish), P("Flush", Flush), P("MemoryBarrier", MemoryBarrier),
    P("DrawBuffer", DrawBuffer), P("DrawBuffers", DrawBuffers), P("ReadBuffer", ReadBuffer), P("ClipControl", ClipControl),
    P("InvalidateFramebuffer", InvalidateFramebuffer),
    P("GenBuffers", GenBuffers), P("DeleteBuffers", DeleteBuffers), P("BindBuffer", BindBuffer), P("BindBufferBase", BindBufferBase),
    P("BindBufferRange", BindBufferRange), P("BufferData", BufferData), P("BufferSubData", BufferSubData), P("MapBufferRange", MapBufferRange),
    P("UnmapBuffer", UnmapBuffer), P("IsBuffer", IsBuffer), P("TexBuffer", TexBuffer), P("TexBufferRange", TexBufferRange),
    P("GenTextures", GenTextures), P("DeleteTextures", DeleteTextures), P("ActiveTexture", ActiveTexture), P("BindTexture", BindTexture),
    P("TexImage2D", TexImage2D), P("TexStorage2D", TexStorage2D), P("TexStorage3D", TexStorage3D), P("TexSubImage2D", TexSubImage2D),
    P("CompressedTexSubImage2D", CompressedTexSubImage2D), P("CompressedTexImage2D", CompressedTexImage2D), P("GetTexImage", GetTexImage),
    P("TexSubImage3D", TexSubImage3D), P("TexParameteri", TexParameteri), P("TexParameterf", TexParameterf), P("GenerateMipmap", GenerateMipmap),
    P("GetTexLevelParameteriv", GetTexLevelParameteriv), P("IsTexture", IsTexture),
    P("GenSamplers", GenSamplers), P("DeleteSamplers", DeleteSamplers), P("BindSampler", BindSampler),
    P("SamplerParameteri", SamplerParameteri), P("SamplerParameterf", SamplerParameterf),
    P("GenRenderbuffers", GenRenderbuffers), P("DeleteRenderbuffers", DeleteRenderbuffers), P("BindRenderbuffer", BindRenderbuffer),
    P("RenderbufferStorage", RenderbufferStorage), P("RenderbufferStorageMultisample", RenderbufferStorageMultisample),
    P("GenVertexArrays", GenVertexArrays), P("DeleteVertexArrays", DeleteVertexArrays), P("BindVertexArray", BindVertexArray),
    P("EnableVertexAttribArray", EnableVertexAttribArray), P("DisableVertexAttribArray", DisableVertexAttribArray),
    P("VertexAttribPointer", VertexAttribPointer), P("VertexAttribIPointer", VertexAttribIPointer), P("VertexAttribDivisor", VertexAttribDivisor),
    P("VertexAttrib1f", VertexAttrib1f), P("VertexAttrib2f", VertexAttrib2f), P("VertexAttrib3f", VertexAttrib3f), P("VertexAttrib4f", VertexAttrib4f),
    P("GetVertexAttribiv", GetVertexAttribiv),
    P("GenFramebuffers", GenFramebuffers), P("DeleteFramebuffers", DeleteFramebuffers), P("BindFramebuffer", BindFramebuffer),
    P("FramebufferTexture2D", FramebufferTexture2D), P("FramebufferTextureLayer", FramebufferTextureLayer),
    P("FramebufferRenderbuffer", FramebufferRenderbuffer), P("CheckFramebufferStatus", CheckFramebufferStatus),
    P("BlitFramebuffer", BlitFramebuffer), P("ReadPixels", ReadPixels),
    P("CreateShader", CreateShader), P("DeleteShader", DeleteShader), P("ShaderSource", ShaderSource), P("CompileShader", CompileShader),
    P("GetShaderiv", GetShaderiv), P("GetShaderInfoLog", GetShaderInfoLog), P("CreateProgram", CreateProgram), P("DeleteProgram", DeleteProgram),
    P("AttachShader", AttachShader), P("LinkProgram", LinkProgram), P("GetProgramiv", GetProgramiv), P("GetProgramInfoLog", GetProgramInfoLog),
    P("GetActiveUniform", GetActiveUniform),
    P("UseProgram", UseProgram), P("GetUniformLocation", GetUniformLocation), P("GetUniformBlockIndex", GetUniformBlockIndex),
    P("UniformBlockBinding", UniformBlockBinding),
    P("Uniform1i", Uniform1i), P("Uniform2i", Uniform2i), P("Uniform1iv", Uniform1iv), P("Uniform1ui", Uniform1ui), P("Uniform1f", Uniform1f),
    P("Uniform2f", Uniform2f), P("Uniform3f", Uniform3f), P("Uniform4f", Uniform4f), P("Uniform1fv", Uniform1fv), P("Uniform2fv", Uniform2fv),
    P("Uniform3fv", Uniform3fv), P("Uniform4fv", Uniform4fv), P("UniformMatrix3fv", UniformMatrix3fv), P("UniformMatrix4fv", UniformMatrix4fv),
    P("DrawArrays", DrawArrays), P("DrawArraysInstanced", DrawArraysInstanced), P("DrawArraysInstancedBaseInstance", DrawArraysInstancedBaseInstance),
    P("DrawElements", DrawElements), P("DrawElementsBaseVertex", DrawElementsBaseVertex), P("DrawElementsInstanced", DrawElementsInstanced),
    P("DrawElementsInstancedBaseVertex", DrawElementsInstancedBaseVertex), P("DrawElementsInstancedBaseInstance", DrawElementsInstancedBaseInstance),
    P("DrawElementsInstancedBaseVertexBaseInstance", DrawElementsInstancedBaseVertexBaseInstance),
    P("MultiDrawElementsIndirect", MultiDrawElementsIndirect), P("MultiDrawArraysIndirect", MultiDrawArraysIndirect),
    P("GenQueries", GenQueries), P("DeleteQueries", DeleteQueries), P("BeginQuery", BeginQuery), P("EndQuery", EndQuery),
    P("QueryCounter", QueryCounter), P("GetQueryObjectui64v", GetQueryObjectui64v), P("GetQueryObjectuiv", GetQueryObjectuiv),
    P("FenceSync", FenceSync), P("DeleteSync", DeleteSync), P("ClientWaitSync", ClientWaitSync), P("WaitSync", WaitSync), P("GetSynciv", GetSynciv),
};
#undef P

// Not offered, so the game takes its other paths: extensions, bindless textures, glCopyImageSubData (texture arrays of
// runs), glBufferStorage (persistent mappings).
bool Refused(const char* name)
{
    static const char* const kSuffixes[] = {"ARB", "EXT", "OES", "NV", "AMD", "INTEL", "KHR", "OVR", "APPLE", "ANGLE", "QCOM", "MESA"};
    const size_t n = std::strlen(name);
    for (const char* suffix : kSuffixes)
    {
        const size_t k = std::strlen(suffix);
        if (n > k && std::strcmp(name + n - k, suffix) == 0) return true;
    }
    return !std::strcmp(name, "glCopyImageSubData") || !std::strcmp(name, "glBufferStorage") || !std::strcmp(name, "glDebugMessageCallback");
}

// ------------------------------------------------------------------------------------------------ device lifetime
bool MakeSolid(Texture& t, GLenum target, GLenum internal, const void* texel, uint32_t cb)
{
    if (!Allocate(t, target, internal, 1, 1, 1)) return false;
    std::memcpy(t.tex.surface.image, texel, cb);
    GpuWritten(t.tex.surface.image, t.tex.surface.imageSize, GX2_INVALIDATE_MODE_TEXTURE);
    return true;
}

// What the texture unit reads from the CPU's words and bytes (Cemu and the console could differ): a 2 x 1 target
// drawn from an RGBA32UI and an RGBA8 texel. Pixel 0 encodes both answers; pixel 1, (1, 0, 0, 0), the colour buffer's
// byte order.
int ProbeOnce(bool hwSwap)   // (1: the texture unit reads 32-bit words as the CPU's, 2: byte-swapped, 0: neither)
{
    Program probe;
    if (!Link(probe, kQuadVs, kProbeFs, "probe"))
    {
        Log("probe: %s", probe.log.c_str());
        return 0;
    }
    Texture tb, tc, target;
    const uint32_t words[4] = {0x11223344u, 0x55667788u, 0, 0};
    const uint8_t bytes[4] = {0x11, 0x22, 0x33, 0x44};
    if (!MakeSolid(tb, GL_TEXTURE_2D, GL_RGBA32UI, words, 16) || !MakeSolid(tc, GL_TEXTURE_2D, GL_RGBA8, bytes, 4) ||
        !Allocate(target, GL_TEXTURE_2D, GL_RGBA8, 4, 1, 1))   // (too small to be tiled: read by the CPU below)
        return 0;
    if (hwSwap) SwapTexels(tb.tex);
    const float dst[4] = {-1, -1, 1, 1}, src[4] = {0, 0, 1, 1}, zero = 0.0f;
    SetUniformWords(probe, "uDst", dst, 4);
    SetUniformWords(probe, "uSrc", src, 4);
    SetUniformWords(probe, "uDepth", &zero, 1);
    GX2SetColorBuffer(ColorView(target, 0), GX2_RENDER_TARGET_0);
    QuadDraw q;
    q.program = &probe;
    q.width = 4;
    q.height = 1;
    if (probe.samplers.size() < 2)
    {
        Log("probe: %zu samplers", probe.samplers.size());
        return 0;
    }
    q.textures[0] = probe.uniforms[size_t(probe.samplers[0])].name == "tb" ? &tb.tex : &tc.tex;
    q.textures[1] = probe.uniforms[size_t(probe.samplers[1])].name == "tb" ? &tb.tex : &tc.tex;
    DrawQuad(q);
    FlushTarget(&target);
    Sync();
    uint8_t* px = static_cast<uint8_t*>(target.tex.surface.image);
    DCInvalidateRange(px, 16);
    const unsigned code = px[0];
    const unsigned a = code >> 4, b = code & 15;
    const bool cbReversed = px[7] == 255 && px[4] == 0;
    g_rgbaSwap = b == 2;
    Log("probe: pixels %02x %02x %02x %02x | %02x %02x %02x %02x | word x %02x%02x%02x%02x y %02x%02x%02x%02x: 32-bit texels %s, "
        "RGBA8 texels %s, colour buffer %s", px[0], px[1], px[2], px[3], px[4], px[5], px[6], px[7], px[8], px[9], px[10], px[11], px[12],
        px[13], px[14], px[15], a == 1 ? "as the CPU's" : a == 2 ? "byte-swapped" : "unreadable",
        b == 1 ? "in order" : b == 2 ? "reversed" : "unreadable", cbReversed ? "reversed" : "in order");
    return int(a);
}
void Probe()
{
    g_tboSwap = ProbeOnce(false) == 2;
    if (g_tboSwap && !SwitchFile("shaderswap.txt") && ProbeOnce(true) == 1) g_tboSwap = false, g_tboHwSwap = true;
    Log("texture buffers: %s", g_tboHwSwap ? "swapped by the texture unit" : g_tboSwap ? "swapped in the shaders" : "read as they are");
}

// Whether the second halves of the paired-single registers live through the interrupts on this thread (the sound's, the
// alarms'): twelve of them filled, about 0.1 ms waited, and looked at again. (Build 140 multiplied its matrices with them
// and single frames were drawn wrong on the console, not in Cemu.)
uint32_t g_pairedChecks = 0, g_pairedLost = 0;
void PairedCheck()
{
    alignas(8) float in[24], out[24];
    for (int i = 0; i < 24; ++i) in[i] = float(i + 1) * 1.25f, out[i] = 0.0f;
    __asm__ __volatile__(
        ".machine push\n .machine broadway\n"
        "psq_l 0, 0(%0), 0, 0\n psq_l 1, 8(%0), 0, 0\n psq_l 2, 16(%0), 0, 0\n psq_l 3, 24(%0), 0, 0\n"
        "psq_l 4, 32(%0), 0, 0\n psq_l 5, 40(%0), 0, 0\n psq_l 6, 48(%0), 0, 0\n psq_l 7, 56(%0), 0, 0\n"
        "psq_l 8, 64(%0), 0, 0\n psq_l 9, 72(%0), 0, 0\n psq_l 10, 80(%0), 0, 0\n psq_l 11, 88(%0), 0, 0\n"
        "mtctr %2\n 1: bdnz 1b\n"
        "psq_st 0, 0(%1), 0, 0\n psq_st 1, 8(%1), 0, 0\n psq_st 2, 16(%1), 0, 0\n psq_st 3, 24(%1), 0, 0\n"
        "psq_st 4, 32(%1), 0, 0\n psq_st 5, 40(%1), 0, 0\n psq_st 6, 48(%1), 0, 0\n psq_st 7, 56(%1), 0, 0\n"
        "psq_st 8, 64(%1), 0, 0\n psq_st 9, 72(%1), 0, 0\n psq_st 10, 80(%1), 0, 0\n psq_st 11, 88(%1), 0, 0\n"
        ".machine pop\n"
        :: "b"(in), "b"(out), "r"(60000)
        : "ctr", "fr0", "fr1", "fr2", "fr3", "fr4", "fr5", "fr6", "fr7", "fr8", "fr9", "fr10", "fr11", "memory");
    ++g_pairedChecks;
    if (std::memcmp(in, out, sizeof(in)) != 0) ++g_pairedLost;
}

bool Initialize(unsigned width, unsigned height)
{
    if (g_ready) return true;
    if (!WHBGfxInit())
    {
        Log("WHBGfxInit failed");
        return false;
    }
    if (!LoadCompiler()) return false;
    g_context = static_cast<GX2ContextState*>(GpuAlloc(sizeof(GX2ContextState), GX2_CONTEXT_STATE_ALIGNMENT));
    GX2SetupContextStateEx(g_context, TRUE);
    GX2SetContextState(g_context);
    g_ring = static_cast<uint8_t*>(GpuAlloc(kRingSize, 256));
    {
        // (the copy speed into GPU memory, once: the console's profiles had copies far slower than its memory should be)
        constexpr uint32_t kcb = 2u << 20;
        uint8_t* a = static_cast<uint8_t*>(GpuAlloc(kcb, 256));
        uint8_t* b = static_cast<uint8_t*>(GpuAlloc(kcb, 256));
        if (a && b)
        {
            std::memset(a, 1, kcb);
            DCFlushRange(a, kcb);
            OSTime t0 = OSGetTime();
            std::memcpy(b, a, kcb);
            OSTime t1 = OSGetTime();
            DCFlushRange(a, kcb);
            DCFlushRange(b, kcb);
            OSTime t2 = OSGetTime();
            GpuCopy(b, a, kcb);
            OSTime t3 = OSGetTime();
            OSTime t4 = OSGetTime();
            std::memcpy(b, a, kcb);   // (both now in the cache, as far as 2 MB fits)
            OSTime t5 = OSGetTime();
            auto mbps = [](OSTime t) { return t > 0 ? double(kcb) / (double(OSTicksToMicroseconds(t)) + 1e-9) : 0.0; };
            Log("copy speed (2 MB, MB/s): memcpy %.0f, GpuCopy %.0f, memcpy again %.0f", mbps(t1 - t0), mbps(t3 - t2), mbps(t5 - t4));
            // (16 KB, inside the 32 KB L1 cache, 128 times: uncached memory or a slow bus shows here as well; and a
            // register loop of 100 million steps for the core's own speed)
            OSTime t6 = OSGetTime();
            for (int i = 0; i < 128; ++i) std::memcpy(b + (i & 1) * 16384, a, 16384);
            OSTime t7 = OSGetTime();
            uint32_t x = 1;
            for (uint32_t i = 0; i < 100000000u; ++i) x = x * 1664525u + 1013904223u;
            OSTime t8 = OSGetTime();
            {
                // (reads alone and writes alone over the 2 MB, and a copy of 256 KB that stays in core 1's 2 MB L2)
                const uint32_t* w = reinterpret_cast<const uint32_t*>(a);
                OSTime r0 = OSGetTime();
                uint32_t sum = 0;
                for (uint32_t i = 0; i < kcb / 4; i += 8) sum += w[i] + w[i + 1] + w[i + 2] + w[i + 3] + w[i + 4] + w[i + 5] + w[i + 6] + w[i + 7];
                OSTime r1 = OSGetTime();
                std::memset(b, 0, kcb);
                OSTime r2 = OSGetTime();
                for (int i = 0; i < 8; ++i) std::memcpy(b, a, 256u << 10);
                OSTime r3 = OSGetTime();
                Log("memory (MB/s): read 2 MB %.0f, memset 2 MB %.0f, copy 256 KB x 8 %.0f (%u)", mbps(r1 - r0), mbps(r2 - r1),
                    mbps((r3 - r2) / 1), sum);
            }
            Log("cache copy (16 KB x 128): %.0f MB/s; 100M multiply-adds: %.0f ms (%u)",
                double(16384 * 128) / (double(OSTicksToMicroseconds(t7 - t6)) + 1e-9),
                double(OSTicksToMicroseconds(t8 - t7)) / 1000.0, x);
        }
        if (a) GpuFree(a);
        if (b) GpuFree(b);
    }
    g_quad = static_cast<float*>(GpuAlloc(64, 64));
    const float quad[8] = {0, 0, 1, 0, 0, 1, 1, 1};
    std::memcpy(g_quad, quad, sizeof(quad));
    GpuWritten(g_quad, sizeof(quad), GX2_INVALIDATE_MODE_ATTRIBUTE_BUFFER);
    GX2AttribStream quadStream{};
    quadStream.location = 0;
    quadStream.buffer = 0;
    quadStream.offset = 0;
    quadStream.format = GX2_ATTRIB_FORMAT_FLOAT_32_32;
    quadStream.type = GX2_ATTRIB_INDEX_PER_VERTEX;
    quadStream.mask = SelMask(2);
    quadStream.endianSwap = GX2_ENDIAN_SWAP_DEFAULT;
    g_quadFetch = FetchShader(&quadStream, 1);
    if (!g_ring || !g_quad) return false;
    // (the probe first: the texture-buffer rewrite depends on it)
    Probe();
    if (!Link(g_blitProgram, kQuadVs, kBlitFs, "blit") || !Link(g_clearProgram, kQuadVs, kClearFs, "clear"))
    {
        Log("the internal programs did not build");
        return false;
    }
    g_fSmoothReady = Link(g_smoothProgram, kQuadVs, kSmoothFs, "smooth edges");
    if (!g_fSmoothReady) Log("the smooth edges' program did not build: the option does nothing");
    width = width ? width : 1280;
    height = height ? height : 720;
    if (!Allocate(g_windowColor, GL_TEXTURE_2D, GL_RGBA8, width, height, 1) || !Allocate(g_windowDepth, GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, width, height, 1))
        return false;
    const uint8_t black[4] = {0, 0, 0, 255};
    const uint32_t zero[4] = {};
    MakeSolid(g_dummy2D, GL_TEXTURE_2D, GL_RGBA8, black, 4);
    MakeSolid(g_dummyArray, GL_TEXTURE_2D_ARRAY, GL_RGBA8, black, 4);
    MakeSolid(g_dummyUint, GL_TEXTURE_2D, GL_RGBA32UI, zero, 16);
    s.viewport[2] = s.scissor[2] = GLint(width);
    s.viewport[3] = s.scissor[3] = GLint(height);
    g_ready = true;
    g_dirty = true;
    Log("ready: window %ux%u, shader mode %d", width, height, int(g_shaderMode));
    return true;
}

void Shutdown()
{
    if (!g_ready) return;
    Sync();
    g_ready = false;
    WHBGfxShutdown();
}

// ------------------------------------------------------------------------------------------------ the depth grid
// (depth_grid.h) Two quads: the farthest of 4 x 4 depths, twice. The depth is 24 bits, written as three bytes.
std::string GridFs(bool fSecond)
{
    std::string t = "#version 430 core\nuniform sampler2D tex;\nuniform vec4 uPx;\nin vec2 vUv;\nout vec4 FragColor;\nvoid main()\n{\n    float z = 16777215.0;\n    vec4 t;\n";
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 4; ++x)
        {
            char sz[256];
            std::snprintf(sz, sizeof(sz), "    t = textureLod(tex, vUv + vec2(%.1f, %.1f) * uPx.xy, 0.0);\n    z = min(z, %s);\n", x - 1.5, y - 1.5,
                          fSecond ? "floor(t.r * 255.0 + 0.5) * 65536.0 + floor(t.g * 255.0 + 0.5) * 256.0 + floor(t.b * 255.0 + 0.5)" : "floor(t.r * 16777215.0)");
            t += sz;
        }
    return t + "    float r = floor(z / 65536.0);\n    float g = floor((z - r * 65536.0) / 256.0);\n    float b = z - r * 65536.0 - g * 256.0;\n"
               "    FragColor = vec4(r / 255.0, g / 255.0, b / 255.0, 1.0);\n}\n";
}
extern "C" void GX2ExpandDepthBuffer(GX2DepthBuffer*);
extern "C" void GX2ConvertDepthBufferToTextureSurface(const GX2DepthBuffer*, GX2Surface*, uint32_t mip, uint32_t slice);
// How the depths get out of the depth buffer on the console. Build 183's way (3) read tiles still compressed: almost only
// zeros. None can be tried in Cemu, so the first pictures try them in turn, and the first that gives depths a scene can
// have (GridSound) stays; none after some rounds: off.
//   0 the system's copy into a texture  1 written out with the GPU idle before and after  2 ... and its caches flushed first
//   3 as build 183
constexpr int kGridWays = 4, kGridTries = 45, kGridRounds = 4;
int g_gridWay = 0, g_gridSound = 0, g_gridTried = 0, g_gridRound = 0;
bool g_fGridChosen = false, g_fGridOff = false;
bool GridSound(const float (&az)[CaneWiiU::DEPTHGRID::DY][CaneWiiU::DEPTHGRID::DX], int* pcFar, int* pcZero)
{
    // (every depth is in the buffer's upper half, see DepthGridNewest)
    int cIn = 0;
    *pcFar = *pcZero = 0;
    for (const auto& row : az)
        for (float z : row)
            if (z >= 0.4999f) ++cIn;
            else ++(z > 0.0f ? *pcFar : *pcZero);
    return cIn * 2 > CaneWiiU::DEPTHGRID::DX * CaneWiiU::DEPTHGRID::DY && *pcFar < 20;
}
struct GRIDSLOT { Texture tex; CaneWiiU::DEPTHGRID grid; bool fDrawn = false, fRead = false; int way = 0; };
GRIDSLOT g_agrid[4];
int g_igrid = 0;
}
void CaneWiiU::DepthGridCapture(const float* pmat, const float* ppos)
{
    static Program s_ap[2];
    static Texture s_mid, s_copy;
    static int s_f = -1;
    if (s_f == 0 || g_fGridOff || !g_target.depth || !g_target.color || g_target.width != 1280 || g_target.height != 720) return;
    // (a fuse as HiZ's: gridrun.txt from the first use until 600 pictures later; there at a start: off for good, nohidden.txt)
    static int s_cFuse = 0;
    if (s_f == 1 && ++s_cFuse == 600 && !IsCemu()) std::remove((GetPaths().base + "/gridrun.txt").c_str());
    if (s_f < 0)
    {
        if (!IsCemu())
        {
            const std::string sBase = GetPaths().base;
            const bool fLast = SwitchFile("gridrun.txt");
            if (FILE* f = std::fopen((sBase + (fLast ? "/nohidden.txt" : "/gridrun.txt")).c_str(), "w")) std::fputs("1", f), std::fclose(f);
            if (fLast)
            {
                std::remove((sBase + "/gridrun.txt").c_str());
                Log("depth grid: off, the last run stopped before its 600th picture with it on (nohidden.txt written)");
                s_f = 0;
                return;
            }
        }
        s_f = Link(s_ap[0], kQuadVs, GridFs(false), "depth grid 1") && Link(s_ap[1], kQuadVs, GridFs(true), "depth grid 2") &&
              Allocate(s_mid, GL_TEXTURE_2D, GL_RGBA8, 320, 180, 1);
        for (GRIDSLOT& g : g_agrid)
        {
            s_f = s_f && Allocate(g.tex, GL_TEXTURE_2D, GL_RGBA8, 128, 64, 1);   // (the grid in its first rows: with 45 rows
            // of its own what came back to memory reached past its end, into another buffer: a point of the HUD's emblem moved)
            g.tex.cpuWritten = true;   // (stays linear)
        }
        Log("depth grid: %s", s_f ? "ready" : "did not build: off");
        if (!s_f) return;
    }
    GRIDSLOT& g = g_agrid[g_igrid];
    if (Busy(g.tex.useSerial)) return;
    g_igrid = (g_igrid + 1) % 4;
    ReserveRing(kRingReserve);
    RunResync();
    Texture& depth = *g_target.depth;
    Texture* pdepth = &depth;
    // (the depths still only in the coarse copy (HiZ) written out; Cemu has none)
    if (GX2DepthBuffer* db = DepthView(depth, g_target.depthLayer); db && db->hiZPtr && !IsCemu())
    {
        if (g_gridWay == 0)
        {
            // (made as a colour target, for its tiling and its place among the targets; the same size)
            if (!s_copy.allocated && Allocate(s_copy, GL_TEXTURE_2D, GL_RGBA8, 1280, 720, 1)) MoveToTargetHeap(s_copy);
            GX2Surface& sf = s_copy.tex.surface;
            if (s_copy.allocated && sf.format != GX2_SURFACE_FORMAT_UNORM_R24_X8)
            {
                sf.format = GX2_SURFACE_FORMAT_UNORM_R24_X8;
                InitTextureRegs(&s_copy.tex);
            }
            if (s_copy.allocated)
            {
                GX2ConvertDepthBufferToTextureSurface(db, &sf, 0, 0);
                s_copy.useSerial = g_serial;
                pdepth = &s_copy;
            }
        }
        else
        {
            if (g_gridWay == 2) FlushTarget(&depth);
            if (g_gridWay != 3) GX2DrawDone();
            GX2ExpandDepthBuffer(db);
            if (g_gridWay != 3) GX2DrawDone();
        }
        GX2SetContextState(g_context);   // (they leave states of their own)
    }
    const float dst[4] = {-1, -1, 1, 1}, src[4] = {0, 0, 1, 1}, zero = 0.0f;
    Texture* const atex[3] = {pdepth, &s_mid, &g.tex};
    for (int i = 0; i < 2; ++i)
    {
        const GX2Surface &from = atex[i]->tex.surface, &to = atex[i + 1]->tex.surface;
        const float px[4] = {1.0f / float(from.width), 1.0f / float(from.height), 0.0f, 0.0f};
        FlushTarget(atex[i]);
        SetUniformWords(s_ap[i], "uDst", dst, 4);
        SetUniformWords(s_ap[i], "uSrc", src, 4);
        SetUniformWords(s_ap[i], "uDepth", &zero, 1);
        SetUniformWords(s_ap[i], "uPx", px, 4);
        GX2SetColorBuffer(ColorView(*atex[i + 1], 0), GX2_RENDER_TARGET_0);
        QuadDraw q;
        q.program = &s_ap[i];
        q.width = i ? uint32_t(CaneWiiU::DEPTHGRID::DX) : to.width, q.height = i ? uint32_t(CaneWiiU::DEPTHGRID::DY) : to.height;
        q.textures[0] = &atex[i]->tex;
        s_ap[i].copy[0] = s_ap[i].copy[1] = nullptr;
        DrawQuad(q);
        atex[i + 1]->useSerial = g_serial;
    }
    FlushTarget(&g.tex);
    std::memcpy(g.grid.m, pmat, sizeof(g.grid.m));
    std::memcpy(g.grid.pos, ppos, sizeof(g.grid.pos));
    g.grid.frame = g_serial;
    g.fDrawn = true, g.fRead = false, g.way = g_gridWay;
    MarkAllDirty();
    g_targetFbo = ~0u;
    g_lastProgram = nullptr;
}
const CaneWiiU::DEPTHGRID* CaneWiiU::DepthGridNewest()
{
    GRIDSLOT* pg = nullptr;
    for (GRIDSLOT& g : g_agrid)
        if (g.fDrawn && !Busy(g.tex.useSerial) && g_serial - g.grid.frame <= 3 && (!pg || g.grid.frame > pg->grid.frame)) pg = &g;
    if (!pg) return nullptr;
    if (!pg->fRead)
    {
        pg->fRead = true;
        const GX2Surface& sf = pg->tex.tex.surface;
        DCInvalidateRange(sf.image, sf.imageSize);
        float dMin = 1.0f;
        for (int y = 0; y < DEPTHGRID::DY; ++y)
        {
            const uint8_t* pb = static_cast<const uint8_t*>(sf.image) + size_t(y) * sf.pitch * 4;
            for (int x = 0; x < DEPTHGRID::DX; ++x, pb += 4)
            {
                const uint32_t z = g_rgbaSwap ? uint32_t(pb[3]) << 16 | uint32_t(pb[2]) << 8 | pb[1] : uint32_t(pb[0]) << 16 | uint32_t(pb[1]) << 8 | pb[2];
                const float d = float(z) * (1.0f / 16777215.0f);
                pg->grid.az[y][x] = d;
                if (d > 0.0f) dMin = std::min(dMin, d);   // (0: nothing drawn there)
            }
        }
        // A depth z of the clip space (0..1) is base + (1 - base) * z in the depth buffer, and the base is not 0: the clip
        // space's setting moves only the clipping, not the viewport's halving (0.5), and Cemu halves once more (0.75).
        // Read off the picture's farthest point: the largest base not above it. When that is too large (nothing far in
        // the picture) every depth comes out farther than it is, so less is hidden, never more.
        if (!IsCemu() && !g_fGridChosen && pg->way == g_gridWay)
        {
            int cFar = 0, cZero = 0;
            const bool fSound = GridSound(pg->grid.az, &cFar, &cZero);
            ++g_gridTried;
            g_gridSound = fSound ? g_gridSound + 1 : 0;
            if (g_gridTried == kGridTries || g_gridSound == 5)
            {
                Log("depth grid: way %d after %d pictures: %s; %d tiles without a depth, %d with one too small, the farthest %.5f; %.5f %.5f %.5f %.5f %.5f",
                    g_gridWay, g_gridTried, g_gridSound == 5 ? "sound, kept" : "no", cZero, cFar, dMin, pg->grid.az[4][8], pg->grid.az[4][40],
                    pg->grid.az[22][20], pg->grid.az[22][40], pg->grid.az[40][60]);
                if (g_gridSound == 5) g_fGridChosen = true;
                else if (++g_gridWay == kGridWays)
                {
                    g_gridWay = 0;
                    if (++g_gridRound == kGridRounds) g_fGridOff = true, Log("depth grid: no way works, off");
                }
                g_gridTried = g_gridSound = 0;
            }
        }
        const float base = dMin >= 0.75f ? 0.75f : 0.5f, inv = 1.0f / (1.0f - base);
        for (auto& row : pg->grid.az)
            for (float& z : row) z = std::max((z - base) * inv, 0.0f);
        if (static float s_base = -1.0f; base != s_base) Log("depth grid: the depths begin at %.2f (farthest %.5f)", s_base = base, dMin);
    }
    return IsCemu() || (g_fGridChosen && pg->way == g_gridWay) ? &pg->grid : nullptr;
}
namespace {
float g_loadInset = 0.0f;   // (LoadTick: how much of the picture is left out at each edge)
Texture* g_lastShown = nullptr;   // (the picture Present showed last)
void PresentTo(GX2ColorBuffer* cb, bool fUpright = false, const Texture* panel = nullptr)
{
    if (!cb) return;
    const float o = panel ? 0.0f : g_loadInset, u = 1.0f - o;
    const float dst[4] = {-1, -1, 1, 1}, src[4] = {o, fUpright ? o : u, u, fUpright ? u : o}, zero = 0.0f;
    const bool fSmooth = CaneWiiU::g_fSmoothEdges && g_fSmoothReady && !panel;
    Program& program = fSmooth ? g_smoothProgram : g_blitProgram;
    SetUniformWords(program, "uDst", dst, 4);
    SetUniformWords(program, "uSrc", src, 4);
    SetUniformWords(program, "uDepth", &zero, 1);
    if (fSmooth)
    {
        const GX2Surface& from = (g_kept.source ? g_kept.source->tex : g_windowColor.tex).surface;
        const float px[4] = {1.0f / float(from.width), 1.0f / float(from.height), 0.0f, 0.0f};
        SetUniformWords(program, "uPx", px, 4);
    }
    QuadDraw q;
    q.program = &program;
    q.width = cb->surface.width;
    q.height = cb->surface.height;
    q.textures[0] = panel ? &panel->tex : g_kept.source ? &g_kept.source->tex : &g_windowColor.tex;
    q.linear = true;
    program.copy[0] = program.copy[1] = nullptr;
    DrawQuad(q);
}

// (SD wiiu/sly2/shot.txt: the window's image written to shotN.ppm every 300 frames; with "first count step" in it, also a
// burst: count images from frame first, step frames apart, for flicker)
struct ShotPlan { bool on = false; uint32_t first = 0, count = 0, step = 1; };
const ShotPlan& Shots()
{
    static const ShotPlan s_plan = [] {
        ShotPlan p;
        if (FILE* f = std::fopen((CaneWiiU::GetPaths().base + "/shot.txt").c_str(), "r"))
        {
            p.on = true;
            unsigned first = 0, count = 0, step = 1;
            if (std::fscanf(f, "%u %u %u", &first, &count, &step) == 3 && count > 0)
                p.first = first, p.count = count, p.step = step ? step : 1;
            std::fclose(f);
        }
        return p;
    }();
    return s_plan;
}
bool ShotDue(uint32_t frame)
{
    const ShotPlan& p = Shots();
    if (!p.on) return false;
    if (frame % 300 == 0) return true;
    return p.count && frame >= p.first && (frame - p.first) % p.step == 0 && (frame - p.first) / p.step < p.count;
}
void Screenshot()
{
    if (!Shots().on) return;
    const uint32_t w = g_windowColor.tex.surface.width, h = g_windowColor.tex.surface.height;
    std::vector<uint8_t> rgba(size_t(w) * h * 4);
    // (with the smooth edges: what the screen gets, drawn into a picture of its own)
    static Texture s_smooth;
    Texture* pshot = &g_windowColor;
    if (CaneWiiU::g_fSmoothEdges && g_fSmoothReady && (s_smooth.allocated || Allocate(s_smooth, GL_TEXTURE_2D, GL_RGBA8, w, h, 1)))
    {
        FlushTarget(&g_windowColor);
        GX2SetColorBuffer(ColorView(s_smooth, 0), GX2_RENDER_TARGET_0);
        PresentTo(ColorView(s_smooth, 0), true);
        g_targetFbo = ~0u;
        g_lastProgram = nullptr;
        pshot = &s_smooth;
    }
    // (the GamePad's panel: shot9NNNNN.ppm)
    const bool fPanel = CaneWiiU::g_uPanelTexture && (CaneWiiU::GamePadUsed() || !CaneWiiU::g_uIdleTexture);
    if (Texture* const panel = g_textures.Get(fPanel ? CaneWiiU::g_uPanelTexture : CaneWiiU::g_uIdleTexture))
    {
        const uint32_t dx = panel->tex.surface.width, dy = panel->tex.surface.height;
        std::vector<uint8_t> ab(size_t(dx) * dy * 4);
        if (fPanel) FlushTarget(panel);
        ReadColor(*panel, 0, 0, 0, int(dx), int(dy), ab.data(), dx * 4);
        if (FILE* f = std::fopen((CaneWiiU::GetPaths().base + "/shot" + std::to_string(900000 + g_frame) + ".ppm").c_str(), "wb"))
        {
            std::fprintf(f, "P6\n%u %u\n255\n", dx, dy);
            for (uint32_t y = dy; y-- > 0;)
                for (uint32_t x = 0; x < dx; ++x) std::fwrite(&ab[(size_t(y) * dx + x) * 4], 1, 3, f);
            std::fclose(f);
        }
    }
    g_fShotMark = true;
    ReadColor(*pshot, 0, 0, 0, int(w), int(h), rgba.data(), w * 4);
    g_fShotMark = false;
    if (FILE* f = std::fopen((CaneWiiU::GetPaths().base + "/shot" + std::to_string(g_frame) + ".ppm").c_str(), "wb"))
    {
        std::fprintf(f, "P6\n%u %u\n255\n", w, h);
        std::vector<uint8_t> row(size_t(w) * 3);
        for (uint32_t y = h; y-- > 0;)   // (GL rows bottom-up)
        {
            for (uint32_t x = 0; x < w; ++x)
                for (int c = 0; c < 3; ++c) row[x * 3 + c] = rgba[(size_t(y) * w + x) * 4 + c];
            std::fwrite(row.data(), 1, row.size(), f);
        }
        std::fclose(f);
    }
}

// Three scan buffers instead of WHBGfx's two (as the Simpsons port's triple.txt). With two a new picture may only be
// copied once the last one is on the screen, and WHBGfxBeginRender waited for that vblank: 10 % of a level's frames
// (build 137). With three one swap may be pending meanwhile. notriple.txt on the SD card turns it off. WHBGfx sets its
// own two buffers again on every return from the HOME menu, so ours are set again after.
struct TripleScan
{
    void* tv = nullptr;
    void* drc = nullptr;
    uint32_t cbTv = 0, cbDrc = 0;
    GX2TVRenderMode tvMode = GX2_TV_RENDER_MODE_WIDE_720P;
    GX2DrcRenderMode drcMode = GX2_DRC_RENDER_MODE_SINGLE;
    bool active = false, failed = false;
};
TripleScan g_triple;
uint32_t TripleLost(void*) { g_triple.active = false; return 0; }
void WaitForPendingFlip()
{
    const uint32_t allowed = g_triple.active ? 1u : 0u;
    for (int waits = 0; waits < 10; ++waits)
    {
        uint32_t cswap = 0, cflip = 0;
        OSTime lastFlip = 0, lastVsync = 0;
        GX2GetSwapStatus(&cswap, &cflip, &lastFlip, &lastVsync);
        if (cflip + allowed >= cswap) return;
        GX2WaitForVsync();
        // (the flip is counted about when the refresh wakes this thread: a moment, before another refresh is waited for)
        for (int i = 0; i < 8; ++i)
        {
            GX2GetSwapStatus(&cswap, &cflip, &lastFlip, &lastVsync);
            if (cflip + allowed >= cswap) return;
            OSSleepTicks(OSMicrosecondsToTicks(50));
        }
    }
}
void ApplyTriple()
{
    TripleScan& t = g_triple;
    if (t.active || t.failed) return;
    constexpr GX2SurfaceFormat kFormat = GX2_SURFACE_FORMAT_UNORM_R8_G8_B8_A8;
    if (!t.tv)
    {
        t.failed = true;
        if (SwitchFile("notriple.txt")) return;
        // (the modes WHBGfxInit chose)
        switch (GX2GetSystemTVScanMode())
        {
            case GX2_TV_SCAN_MODE_480I:
            case GX2_TV_SCAN_MODE_480P:
                t.tvMode = GX2GetSystemTVAspectRatio() == GX2_ASPECT_RATIO_16_9 ? GX2_TV_RENDER_MODE_WIDE_480P
                                                                                : GX2_TV_RENDER_MODE_STANDARD_480P;
                break;
            case GX2_TV_SCAN_MODE_1080I:
            case GX2_TV_SCAN_MODE_1080P: t.tvMode = GX2_TV_RENDER_MODE_WIDE_1080P; break;
            default: t.tvMode = GX2_TV_RENDER_MODE_WIDE_720P; break;
        }
        t.drcMode = GX2GetSystemDRCMode();
        uint32_t unused = 0;
        GX2CalcTVSize(t.tvMode, kFormat, GX2_BUFFERING_MODE_TRIPLE, &t.cbTv, &unused);
        GX2CalcDRCSize(t.drcMode, kFormat, GX2_BUFFERING_MODE_TRIPLE, &t.cbDrc, &unused);
        // (only when at least 64 MB stay for the levels: the malloc heap has all of MEM2, so tried by allocating)
        void* const reserve = MEMAllocFromDefaultHeapEx(64u << 20, 256);
        t.tv = reserve ? GpuAlloc(t.cbTv, GX2_SCAN_BUFFER_ALIGNMENT) : nullptr;
        t.drc = t.tv ? GpuAlloc(t.cbDrc, GX2_SCAN_BUFFER_ALIGNMENT) : nullptr;
        if (reserve) MEMFreeToDefaultHeap(reserve);
        Log("three scan buffers: TV mode %d, %u KB, GamePad %u KB; %s", int(t.tvMode), t.cbTv >> 10, t.cbDrc >> 10,
            t.drc ? "allocated" : "too little memory, two kept");
        if (!t.drc)
        {
            if (t.tv) MEMFreeToDefaultHeap(t.tv);
            t.tv = nullptr;
            return;
        }
        std::memset(t.tv, 0, t.cbTv);
        std::memset(t.drc, 0, t.cbDrc);
        DCFlushRange(t.tv, t.cbTv);
        DCFlushRange(t.drc, t.cbDrc);
        // (after WHBGfx's own callbacks, registered at priority 100)
        ProcUIRegisterCallback(PROCUI_CALLBACK_ACQUIRE, TripleLost, nullptr, 50);
        ProcUIRegisterCallback(PROCUI_CALLBACK_RELEASE, TripleLost, nullptr, 50);
        t.failed = false;
    }
    // (changed only with the GPU idle and no swap pending)
    GX2DrawDone();
    WaitForPendingFlip();
    GX2SetTVBuffer(t.tv, t.cbTv, t.tvMode, kFormat, GX2_BUFFERING_MODE_TRIPLE);
    GX2SetDRCBuffer(t.drc, t.cbDrc, t.drcMode, kFormat, GX2_BUFFERING_MODE_TRIPLE);
    t.active = true;
    Log("three scan buffers set");
}

// The GPU's own time for a frame, from its first command to its last: stamps it writes itself (as the Simpsons port's
// startup_trace.cpp; GX2 has the functions, the wut headers do not). Two frames' stamps, as one frame is in flight.
struct alignas(64) GpuStamp { uint64_t ticks; };
uint64_t g_flipWaitUs = 0;
GpuStamp g_gpuStart[2], g_gpuEnd[2], g_gpuCopy[2];   // (g_gpuCopy: the scene done, the copy to the screen begins)
uint64_t g_gpuCopyUs = 0;
uint32_t g_gpuCopyCount = 0;
uint32_t g_gpuStampFrame = 0;   // (0: no frame's start stamped yet)
uint64_t g_gpuBusyUs = 0;
uint32_t g_gpuBusyCount = 0;
// (gpudiag.txt: each slot's mode, and the times of the modes; the sections' stamps, labels and times)
DiagMode g_stampMode[2] = {};
bool g_stampUniOnce[2] = {};          // (unitest.txt: the slot's way with the uniform blocks, and the times of the two)
uint64_t g_uniUs[2] = {};
uint32_t g_uniCount[2] = {};
uint64_t g_diagUs[kDiagCount] = {};
uint32_t g_diagCount[kDiagCount] = {};
constexpr uint32_t kSections = 512;
alignas(64) uint64_t g_sectionTicks[2][kSections];
uint32_t g_sectionLabel[2][kSections], g_sectionCount[2] = {}, g_sectionLast = ~0u;
std::map<uint32_t, uint64_t> g_sectionUs;
void StampSection(uint32_t label)
{
    const uint32_t i = g_gpuStampFrame & 1;
    if (label == g_sectionLast || g_sectionCount[i] >= kSections) return;
    g_sectionLast = label;
    g_sectionLabel[i][g_sectionCount[i]] = label;
    GX2SampleBottomGPUCycle(&g_sectionTicks[i][g_sectionCount[i]++]);
}
void StampFrameStart()
{
    const uint32_t i = ++g_gpuStampFrame & 1;
    // (the slot's last frame, two back: done, EndFrame waited for it)
    DCInvalidateRange(&g_gpuStart[i], sizeof(GpuStamp));
    DCInvalidateRange(&g_gpuEnd[i], sizeof(GpuStamp));
    DCInvalidateRange(&g_gpuCopy[i], sizeof(GpuStamp));
    if (g_gpuCopy[i].ticks && g_gpuEnd[i].ticks > g_gpuCopy[i].ticks)
    {
        const uint64_t us = OSTicksToMicroseconds(GX2GPUTimeToCPUTime(g_gpuEnd[i].ticks) - GX2GPUTimeToCPUTime(g_gpuCopy[i].ticks));
        if (us < 500000) g_gpuCopyUs += us, ++g_gpuCopyCount;
    }
    if (g_gpuStart[i].ticks && g_gpuEnd[i].ticks > g_gpuStart[i].ticks)
    {
        const uint64_t us = OSTicksToMicroseconds(GX2GPUTimeToCPUTime(g_gpuEnd[i].ticks) - GX2GPUTimeToCPUTime(g_gpuStart[i].ticks));
        const DiagMode m = g_stampMode[i];
        if (us < 500000)
        {
            if (m == kDiagNone) g_gpuBusyUs += us, ++g_gpuBusyCount, g_uniUs[g_stampUniOnce[i]] += us, ++g_uniCount[g_stampUniOnce[i]];
            else g_diagUs[m] += us, ++g_diagCount[m];
        }
        if (g_sectionCount[i] && us < 500000)
        {
            DCInvalidateRange(g_sectionTicks[i], sizeof(g_sectionTicks[i]));
            for (uint32_t k = 0; k < g_sectionCount[i]; ++k)
            {
                const uint64_t a = g_sectionTicks[i][k], b = k + 1 < g_sectionCount[i] ? g_sectionTicks[i][k + 1] : g_gpuEnd[i].ticks;
                if (a && b > a) g_sectionUs[g_sectionLabel[i][k]] += OSTicksToMicroseconds(GX2GPUTimeToCPUTime(b) - GX2GPUTimeToCPUTime(a));
            }
        }
    }
    g_sectionCount[i] = 0;
    g_sectionLast = ~0u;
    g_stampMode[i] = g_diagMode;
    g_stampUniOnce[i] = g_uniOnce;
    if (g_diagMode == kDiagSplit)
    {
        std::memset(g_sectionTicks[i], 0, sizeof(g_sectionTicks[i]));
        DCFlushRange(g_sectionTicks[i], sizeof(g_sectionTicks[i]));
    }
    g_gpuStart[i].ticks = g_gpuEnd[i].ticks = g_gpuCopy[i].ticks = 0;
    DCFlushRange(&g_gpuCopy[i], sizeof(GpuStamp));
    DCFlushRange(&g_gpuStart[i], sizeof(GpuStamp));
    DCFlushRange(&g_gpuEnd[i], sizeof(GpuStamp));
    GX2SampleBottomGPUCycle(&g_gpuStart[i].ticks);
}
void StampFrameEnd()
{
    if (g_gpuStampFrame) GX2SampleBottomGPUCycle(&g_gpuEnd[g_gpuStampFrame & 1].ticks);
}

void Present()
{
    const uint32_t s_frame = ++g_frame;
    static uint64_t s_tFrame0 = 0;
    const uint64_t tNow = NowUs();
    // (how even the frames are: those that missed one screen refresh or more, and the longest)
    static uint32_t s_clate = 0, s_cvlate = 0, s_usMost = 0;
    static uint64_t s_tPrev = 0;
    if (s_tPrev)
    {
        const uint32_t us = uint32_t(std::min<uint64_t>(tNow - s_tPrev, 100000000));
        s_clate += us > 20000, s_cvlate += us > 36000, s_usMost = std::max(s_usMost, us);
    }
    s_tPrev = tNow;
    if (s_frame % 300 == 0)
    {
        Log("frames of 300 over 20 ms: %u, over 36 ms: %u; the longest %.1f ms; waited for the shadow volumes %.2f ms a frame", s_clate, s_cvlate, s_usMost / 1000.0,
            CaneWiiU::g_usLateWait / 1000.0 / 300);
        s_clate = s_cvlate = s_usMost = 0;
        {
            // (what the player sees: refreshes that got no new picture)
            static uint32_t s_cflip = 0;
            static OSTime s_tFlip = 0;
            uint32_t cswap = 0, cflip = 0;
            OSTime tFlip = 0, tVsync = 0;
            GX2GetSwapStatus(&cswap, &cflip, &tFlip, &tVsync);
            if (s_tFlip && tFlip > s_tFlip)
                Log("the screen: %u new pictures in %.1f refreshes; buffer memory from the pool %u, new %u", cflip - s_cflip,
                    double(OSTicksToMicroseconds(tFlip - s_tFlip)) / (1001000.0 / 60.0), g_poolHits, g_poolMisses);
            g_poolHits = g_poolMisses = 0;
            s_cflip = cflip, s_tFlip = tFlip;
        }
        CaneWiiU::g_usLateWait = 0;
        for (uint64_t& t : g_timeUs) t = uint64_t(OSTicksToMicroseconds(t));
    }
    {
        // (do the game's prefetches (cane_wiiu_prelude.h) pay on this CPU? 16 frames with them, 16 without, and so on:
        // the mean frame of each in the log. The first frame after a change and frames over 0.2 s are left out. Every
        // 300 frames the better one is taken for 7 of 8 turns after)
        static const bool s_fMeasure = SwitchFile("prefetch.txt");
        static uint64_t s_tLast = 0, s_us[2] = {};
        static uint32_t s_c[2] = {};
        static int s_better = -1;
        const uint64_t us = tNow - s_tLast;
        if (s_tLast && s_frame % 16 > 1 && us < 200000) s_us[CaneWiiU::g_fPrefetchOff] += us, ++s_c[CaneWiiU::g_fPrefetchOff];
        s_tLast = tNow;
        if (s_frame % 300 == 0 && (s_c[0] || s_c[1]))
        {
            const double with = s_us[0] / 1000.0 / (s_c[0] ? s_c[0] : 1), without = s_us[1] / 1000.0 / (s_c[1] ? s_c[1] : 1);
            if (s_c[0] > 100 && s_c[1] > 100) s_better = without < with * 0.995 ? 1 : with < without * 0.995 ? 0 : -1;
            else s_better = -1;   // (measured evenly again in the next 300)
            if (s_fMeasure) Log("prefetches: %.2f ms a frame with, %.2f ms without (%u, %u frames); next: %s", with, without, s_c[0], s_c[1],
                s_better < 0 ? "even turns" : s_better ? "mostly without" : "mostly with");
            volatile unsigned* const ac = CaneWiiU::g_acHelperBlocks;
            Log("shared work: blocks done by the game thread %u, helper 1 %u, helper 2 %u", ac[0], ac[1], ac[2]);
            ac[2] = 0;
            ac[1] = 0;
            ac[0] = 0;
            Log("lighting beside the drawing: waited for %.2f ms a frame; changes to the empty pixel program: %.1f a frame", CaneWiiU::g_usBesideWait / 1000.0 / 300, g_emptyPixels / 300.0);
            g_emptyPixels = 0;
            CaneWiiU::g_usBesideWait = 0;
            if (const unsigned c = CaneWiiU::g_cStepsAhead)
                Log("steps beside the drawing: %u, %.1f ms each; the drawing waited %.1f ms for them", c, CaneWiiU::g_usStepAhead / 1000.0 / c,
                    CaneWiiU::g_usStepWait / 1000.0 / c);
            CaneWiiU::g_usStepWait = 0;
            CaneWiiU::g_usStepAhead = 0;
            CaneWiiU::g_cStepsAhead = 0;
            s_us[0] = s_us[1] = s_c[0] = s_c[1] = 0;
        }
        const uint32_t turn = s_frame / 16;
        // (run 24: 1 to 3 ms worse with them in all of 15 rounds: off for good; prefetch.txt on the SD card measures again)

        if (!s_fMeasure) CaneWiiU::g_fPrefetchOff = true;
        else CaneWiiU::g_fPrefetchOff = s_better < 0 ? (turn & 1) != 0 : (turn & 7) == 0 ? !s_better : s_better != 0;
    }
    if (s_frame % 300 == 0 && s_tFrame0)
    {
        const double n = 300.0;
        Log("time per frame (300 frames): %.1f ms; draws %.1f, buffers %.1f, textures %.1f, GPU waits %.1f (%.1f a frame), "
            "present %.1f ms; texture-buffer copies %.2f MB a frame, %u arena wraps",
            (tNow - s_tFrame0) / n / 1000.0, g_timeUs[kTimeDraw] / n / 1000.0, g_timeUs[kTimeBuffer] / n / 1000.0,
            g_timeUs[kTimeTexture] / n / 1000.0, g_timeUs[kTimeSync] / n / 1000.0, g_syncs / n, g_timeUs[kTimePresent] / n / 1000.0,
            g_tboCopied / n / 1048576.0, g_tboArenaPass);
        Log("texture buffers (300 frames): %u direct; copied: %u small buffers, %u unaligned; sizes %u %u %u %u KB",
            g_tboDirect, g_tboWhySmall, g_tboWhyUnaligned, g_tboSizes[0] >> 10, g_tboSizes[1] >> 10, g_tboSizes[2] >> 10,
            g_tboSizes[3] >> 10);
        Log("indirect draws (300 frames): %.1f calls, %.1f commands a frame", g_multiDraws / n, g_multiDrawCommands / n);
        Log("draw inputs a frame: kept %.0f, set %.0f", g_inputsKept / n, g_inputsSet / n);
        g_inputsKept = g_inputsSet = 0;
        g_multiDraws = g_multiDrawCommands = 0;
        CaneWiiU::RunLog(uint32_t(n));
        if (g_gpuLagCount) Log("the GPU done %.1f ms after a frame's last command (%u frames)", g_gpuLagUs / 1000.0 / g_gpuLagCount, g_gpuLagCount);
        g_gpuLagCount = 0;
        g_gpuLagUs = 0;
        if (g_gpuBusyCount)
            Log("the GPU worked %.1f ms a frame (%u frames); waiting for the screen %.1f ms a frame", g_gpuBusyUs / 1000.0 / g_gpuBusyCount,
                g_gpuBusyCount, g_flipWaitUs / n / 1000.0);
        if (g_uniCount[0] && g_uniCount[1])
            Log("GPU: the uniform blocks' cache emptied for each %.2f ms a frame (%u), once %.2f ms (%u)", g_uniUs[0] / 1000.0 / g_uniCount[0],
                g_uniCount[0], g_uniUs[1] / 1000.0 / g_uniCount[1], g_uniCount[1]);
        g_uniUs[0] = g_uniUs[1] = g_uniCount[0] = g_uniCount[1] = 0;
        for (int m = kDiagNoPixels; m < kDiagCount; ++m)
            if (g_diagCount[m])
                Log("GPU diagnosis so far: %s %.1f ms a frame (%u frames)",
                    m == kDiagNoPixels ? "without pixels" : m == kDiagNoTextures ? "with small textures" : "timed in sections",
                    g_diagUs[m] / 1000.0 / g_diagCount[m], g_diagCount[m]);
        if (g_diagCount[kDiagSplit])
        {
            std::vector<std::pair<uint64_t, uint32_t>> top;
            for (const auto& [label, us] : g_sectionUs) top.push_back({us, label});
            std::sort(top.rbegin(), top.rend());
            for (size_t k = 0; k < top.size() && k < 14; ++k)
                Log("GPU section: %.2f ms, target width %u, program %u%s%s%s", top[k].first / 1000.0 / g_diagCount[kDiagSplit], top[k].second >> 16,
                    top[k].second & 0xFFF, top[k].second & 0x8000 ? ", blended" : "", top[k].second & 0x4000 ? ", writes depth" : "",
                    top[k].second & 0x2000 ? "" : ", no colour");
        }
        Log("textures: %u written tiled so far (%u KB)", g_tiledCount, g_tiledBytes >> 10);
        if (g_gpuCopyCount)
            Log("the copy to the screen: %.2f ms of it, smooth edges %s", g_gpuCopyUs / 1000.0 / g_gpuCopyCount, CaneWiiU::g_fSmoothEdges ? "on" : "off");
        g_gpuCopyUs = g_gpuCopyCount = 0;
        g_gpuBusyUs = g_flipWaitUs = 0;
        g_gpuBusyCount = 0;
        for (GLuint name = 0; name < 4096; ++name)
            if (Texture* t = name ? g_textures.Get(name) : &g_windowColor; t && t->draws)
            {
                Log("target %u: %ux%u, %.1f draw states a frame, %s", name, t->tex.surface.width, t->tex.surface.height, t->draws / n,
                    InMem1(t->tex.surface.image) ? "MEM1" : "MEM2");
                t->draws = 0;
            }
        Log("paired singles: lost over an interrupt in %u of %u checks", g_pairedLost, g_pairedChecks);
        Log("buffers written after a draw of the same frame (300 frames): %u small, %u large", g_rewritesSmall, g_rewritesLarge);
        g_rewritesSmall = g_rewritesLarge = 0;
        g_tboDirect = g_tboWhySmall = g_tboWhyUnaligned = 0;
        g_tboCopied = 0;
        for (uint64_t& t : g_timeUs) t = 0;
        g_syncs = 0;
        s_tFrame0 = tNow;
    }
    if (s_frame == 1 || s_frame % 300 == 0) s_tFrame0 = s_tFrame0 ? s_tFrame0 : tNow;
    GLTimer timer(kTimePresent);
    if (s_frame <= 5 || s_frame % 300 == 0 || ShotDue(s_frame))
    {
        Log("frame %u: %u draws (%u refused), %u clears, %u blits, ring %u KB", s_frame, g_draws, g_drawsRefused, g_clears, g_blits,
            g_ringOffset >> 10);
    }
    // (a test picture is read from the window)
    if (g_ready && ShotDue(s_frame)) KeptCopyDone(), Screenshot();
    if (g_ready && g_kept.clear) KeptCopyDone();
    if (s_frame == 100 || s_frame == 1000) Log("present: %s", g_kept.source ? "from the picture itself" : "from the window");
    g_draws = g_drawsRefused = g_clears = g_blits = 0;
    if (!g_ready || !CaneWiiU::Foreground()) return;
    ReserveRing(kRingReserve);
    FlushTarget(g_target.color);
    FlushTarget(g_target.depth);
    FlushTarget(g_kept.source ? g_kept.source : &g_windowColor);
    ApplyTriple();
    const bool fShow = g_diagMode != kDiagNoPixels && g_diagMode != kDiagNoTextures;
    if (!CaneWiiU::IsCemu()) PairedCheck();
    if (fShow)
    {
        const uint64_t t0 = NowUs();
        WaitForPendingFlip();   // (in WHBGfxBeginRender's place)
        g_flipWaitUs += NowUs() - t0;
    }
    if (g_gpuStampFrame) GX2SampleBottomGPUCycle(&g_gpuCopy[g_gpuStampFrame & 1].ticks);
    bool fGamePadShown = false, fPanelShown = false;
    if (fShow)
    {
    // (one screen only: the other is off)
    // (after a tap both get the picture for a few frames, before the new one is turned on: its scan buffers still held
    // what it showed last, at first the system's splash picture)
    static bool s_fGamePadShown = false;
    static int s_cBoth = 0;
    if (CaneWiiU::g_fOnGamePad == s_fGamePadShown) s_cBoth = 0;
    else if (++s_cBoth > 4) s_fGamePadShown = CaneWiiU::g_fOnGamePad, s_cBoth = 0;
    fGamePadShown = s_fGamePadShown;
    // (the binocucom is looked through on the GamePad, the TV keeps the game's view: this picture is for one of them, the
    // other gets its last one again, which its colour buffer still holds)
    const int nLook = !s_fGamePadShown && !s_cBoth && !CaneWiiU::g_fOnGamePad ? CaneWiiU::g_nLookFrame : 0;
    if (nLook == 1) WHBGfxFinishRenderTV();
    else if (!s_fGamePadShown || s_cBoth)
    {
        WHBGfxBeginRenderTV();
        PresentTo(WHBGfxGetTVColourBuffer());
        WHBGfxFinishRenderTV();
    }
    static int s_cLookShown = 0;
    s_cLookShown = nLook ? s_cLookShown + 1 : 0;
    if (nLook == 1)
    {
        WHBGfxBeginRenderDRC();
        PresentTo(WHBGfxGetDRCColourBuffer());
        WHBGfxFinishRenderDRC();
    }
    else if (nLook == 2) WHBGfxFinishRenderDRC();
    if (s_cLookShown == 5) Log("the binocucom's view on the GamePad, the game's on the TV");
    if (s_fGamePadShown || s_cBoth)
    {
        WHBGfxBeginRenderDRC();
        PresentTo(WHBGfxGetDRCColourBuffer());
        WHBGfxFinishRenderDRC();
    }
    // (the gadget panel: into each of the GamePad's scan buffers once after a change, then left as it is; the screen on
    // once all of them have it)
    {
        static uint32_t s_cDrawn = 0, s_cReleases = 0;
        static int s_cCopies = 0;
        static bool s_fReady = false;
        static unsigned s_uShown = 0;
        // (the gadget panel is for who plays on the GamePad; with another controller the menu is on the TV, and the empty picture here)
        const bool fPanel = CaneWiiU::g_uPanelTexture && (CaneWiiU::GamePadUsed() || !CaneWiiU::g_uIdleTexture);
        const unsigned uPanel = fPanel ? CaneWiiU::g_uPanelTexture : CaneWiiU::g_uIdleTexture;
        Texture* const panel = uPanel ? g_textures.Get(uPanel) : nullptr;
        if (uPanel != s_uShown) s_uShown = uPanel, s_cCopies = 4;
        if (!panel || s_fGamePadShown || s_cBoth || s_cReleases != CaneWiiU::Releases()) s_fReady = false, s_cCopies = 4, s_cReleases = CaneWiiU::Releases();
        if (nLook)
        {
            s_cCopies = 4;
            fPanelShown = s_fReady || s_cLookShown > 4;
        }
        else if (panel && !s_fGamePadShown && !s_cBoth)
        {
            if (s_cDrawn != CaneWiiU::g_cPanelDrawn) s_cDrawn = CaneWiiU::g_cPanelDrawn, s_cCopies = 4;
            if (s_cCopies)
            {
                if (fPanel) FlushTarget(panel);
                WHBGfxBeginRenderDRC();
                PresentTo(WHBGfxGetDRCColourBuffer(), false, panel);
                WHBGfxFinishRenderDRC();
                panel->useSerial = g_serial;
                if (!--s_cCopies) s_fReady = true;
            }
            fPanelShown = s_fReady;
        }
    }
    }
    StampFrameEnd();
    // (WHBGfxFinishRender without its GX2DrawDone: the GPU draws this frame while the next is recorded)
    if (fShow) GX2SwapScanBuffers();
    if (fShow)
    {
        GX2SetTVEnable(!fGamePadShown);
        GX2SetDRCEnable(fGamePadShown || fPanelShown);
    }
    if (g_kept.source) g_kept.source->useSerial = g_serial;
    g_lastShown = g_kept.source ? g_kept.source : &g_windowColor;
    g_kept = KeptCopy{};
    EndFrame();
    for (GLuint name = 0; name < 256; ++name)
        if (Texture* t = name ? g_textures.Get(name) : &g_windowColor) t->frameDraws = 0;
    static uint32_t s_promotions = 0;
    if (g_promote && s_promotions < 8)
    {
        const Target t = TargetOf(g_promote - 1);
        ++s_promotions;
        Sync();
        if (t.depth) PromoteToMem1(*t.depth);   // (first: read and written by every draw)
        if (t.color) PromoteToMem1(*t.color);
    }
    g_promote = 0;
    // (the targets a frame is copied into, the window and the shadows' copy of the picture, after the scene's own)
    if (s_frame == 900 || s_frame == 1500)
    {
        bool fSynced = false;
        for (GLuint name = 0; name < 4096; ++name)
        {
            Texture* const t = name ? g_textures.Get(name) : &g_windowColor;
            if (!t || t->depth || t->blits < 200 || !t->allocated || InMem1(t->tex.surface.image)) continue;
            if (!fSynced) Sync(), fSynced = true;
            PromoteToMem1(*t);
        }
    }
    if (s_frame == 600) HizSurvived();
    GX2SetContextState(g_context);
    g_dirty = true;
    g_targetFbo = ~0u;
    g_lastProgram = nullptr;
    {
        static const bool s_fDiag = SwitchFile("gpudiag.txt");
        // (a few frames of each in turns: the same picture for both; the ring is new here)
        static const bool s_fEach = SwitchFile("unieach.txt"), s_fUniTest = SwitchFile("unitest.txt");
        g_uniOnce = s_fUniTest ? (s_frame / 8) % 2 != 0 : !s_fEach;
        // (gpusplit.txt: only the sections' times, which do not show in the picture)
        static const bool s_fSplit = SwitchFile("gpusplit.txt");
        if (s_fSplit) g_diagMode = s_frame > 600 && s_frame % 20 == 0 ? kDiagSplit : kDiagNone;
        else g_diagMode = s_fDiag && s_frame > 600 && s_frame % 40 == 0 ? DiagMode(kDiagNoPixels + (s_frame / 40) % 3) : kDiagNone;
    }
    StampFrameStart();
}

void SetSwapInterval(int interval) { GX2SetSwapInterval(interval < 1 ? 1 : uint32_t(interval)); }

void* ProcAddress(const char* name)
{
    if (!name) return nullptr;
    for (const ProcEntry& e : kProcs)
        if (!std::strcmp(e.name, name)) return e.fn;
    if (Refused(name)) return nullptr;
    return reinterpret_cast<void*>(&Unimplemented);
}

const CaneWiiU::Graphics kGraphics = {Initialize, Shutdown, Present, SetSwapInterval, ProcAddress};
}  // namespace

const CaneWiiU::Graphics& CaneWiiU::GetGraphics() { return kGraphics; }

namespace
{
struct LOADSHOW
{
    bool fOn = false, fIn = false;
    OSThread* thread = nullptr;
    uint64_t usStart = 0, usShown = 0, usTick = 0, usMost = 0, usDraw = 0;
    const char* szMost = "";
    unsigned c = 0;
    std::vector<std::pair<const char*, uint64_t>> aus;   // (the time before each kind of tick)
} g_load;
}
namespace CaneWiiU { void Rumble(int nBig, bool fSmall, int ms); }   // (glfw_wiiu.cpp)
void CaneWiiU::LoadPictures(bool fOn)
{
    Rumble(-1, false, 0);   // (the pads are not read while a world loads)
    static const bool s_fOff = SwitchFile("noloadpictures.txt");
    if (fOn == g_load.fOn || s_fOff) return;
    if (!fOn)
    {
        LoadTick("the end");
        g_load.fOn = false;
        g_loadInset = 0.0f;
        std::string str;
        for (const auto& [sz, us] : g_load.aus)
            if (us >= 5000) str += std::string(str.empty() ? "" : ", ") + sz + " " + std::to_string(us / 1000);
        Log("load pictures: %u in %u ms (%u ms for them); the longest without one %u ms, before %s; ms: %s", g_load.c,
            unsigned((NowUs() - g_load.usStart) / 1000), unsigned(g_load.usDraw / 1000), unsigned(g_load.usMost / 1000), g_load.szMost, str.c_str());
        return;
    }
    g_load = LOADSHOW{};
    g_load.fOn = g_ready;
    g_load.thread = OSGetCurrentThread();
    g_load.usStart = g_load.usShown = g_load.usTick = NowUs();
}
void CaneWiiU::LoadTick(const char* szWhere)
{
    LOADSHOW& l = g_load;
    if (!l.fOn || l.fIn || OSGetCurrentThread() != l.thread) return;
    const uint64_t us = NowUs();
    {
        auto it = std::find_if(l.aus.begin(), l.aus.end(), [&](const auto& p) { return p.first == szWhere; });
        if (it == l.aus.end()) l.aus.emplace_back(szWhere, us - l.usTick);
        else it->second += us - l.usTick;
        l.usTick = us;
    }
    if (us - l.usShown < 16000 || !g_lastShown || !g_lastShown->allocated || !Foreground()) return;
    {
        // (never waits for the screen: the loading goes on)
        uint32_t cswap = 0, cflip = 0;
        OSTime tFlip = 0, tVsync = 0;
        GX2GetSwapStatus(&cswap, &cflip, &tFlip, &tVsync);
        if (cflip + (g_triple.active ? 1u : 0u) < cswap) return;
    }
    l.fIn = true;
    if (us - l.usShown > l.usMost) l.usMost = us - l.usShown, l.szMost = szWhere;
    l.usShown = us;
    ++l.c;
    // (the picture is the mask alone on black: it grows slowly toward the size the uncovering goes on from)
    g_loadInset = 0.5f - 0.5f / (1.0f - 0.65f * expf(-float(us - l.usStart) / 1100000.0f));
    ReserveRing(kRingReserve);
    RunResync();
    const KeptCopy kept = g_kept;
    g_kept = KeptCopy{};
    g_kept.source = g_lastShown == &g_windowColor ? nullptr : g_lastShown;
    FlushTarget(g_lastShown);
    if (g_fOnGamePad)
    {
        WHBGfxBeginRenderDRC();
        PresentTo(WHBGfxGetDRCColourBuffer());
        WHBGfxFinishRenderDRC();
    }
    else
    {
        WHBGfxBeginRenderTV();
        PresentTo(WHBGfxGetTVColourBuffer());
        WHBGfxFinishRenderTV();
    }
    // (a test's pictures: what was shown, shot8NNNNN.ppm)
    static Texture s_shot;
    if (Shots().on && l.c % 4 == 1 && (s_shot.allocated || Allocate(s_shot, GL_TEXTURE_2D, GL_RGBA8, 1280, 720, 1)))
    {
        GX2SetContextState(g_context);
        GX2SetColorBuffer(ColorView(s_shot, 0), GX2_RENDER_TARGET_0);
        PresentTo(ColorView(s_shot, 0), true);
        FlushTarget(&s_shot);
        std::vector<uint8_t> ab(1280 * 720 * 4);
        ReadColor(s_shot, 0, 0, 0, 1280, 720, ab.data(), 1280 * 4);
        if (FILE* f = std::fopen((GetPaths().base + "/shot" + std::to_string(800000 + l.c) + ".ppm").c_str(), "wb"))
        {
            std::fprintf(f, "P6\n1280 720\n255\n");
            for (uint32_t y = 720; y-- > 0;)
                for (uint32_t x = 0; x < 1280; ++x) std::fwrite(&ab[(size_t(y) * 1280 + x) * 4], 1, 3, f);
            std::fclose(f);
        }
    }
    g_lastShown->useSerial = g_serial;
    StampFrameEnd();
    GX2SwapScanBuffers();
    g_kept = kept;
    EndFrame();
    GX2SetContextState(g_context);
    MarkAllDirty();
    g_dirty = true;
    g_targetFbo = ~0u;
    g_lastProgram = nullptr;
    StampFrameStart();
    g_loadInset = 0.0f;
    l.usTick = NowUs();
    l.usDraw += l.usTick - us;
    l.fIn = false;
}

namespace CaneWiiU { unsigned g_uPanelTexture = 0, g_cPanelDrawn = 0, g_uIdleTexture = 0; volatile unsigned g_cPanelTap = 0; volatile float g_xPanelTap = 0, g_yPanelTap = 0; }
namespace CaneWiiU { bool g_fOnGamePad = false; bool g_fSmoothEdges = false; bool g_fPrefetchOff = false; volatile unsigned g_acHelperBlocks[4] = {}; volatile unsigned g_usLateWait = 0;
volatile unsigned g_usBesideWait = 0; }

void CaneWiiU::GpuTick()
{
    if (!g_gpuLagStamp || GX2GetRetiredTimeStamp() < g_gpuLagStamp) return;
    g_gpuLagUs = g_gpuLagUs + uint32_t(OSTicksToMicroseconds(OSGetTime() - g_gpuLagSubmit));
    g_gpuLagCount = g_gpuLagCount + 1;
    g_gpuLagStamp = 0;
}

// ------------------------------------------------------------------------------------------------ for render.cpp
namespace CaneWiiU
{
// glBufferData(cb, nullptr) on a buffer by name, its memory given back: the caller fills it (StreamCopy, on any thread)
// and then calls StreamDone on the game thread, before anything draws from it.
void* StreamBegin(unsigned buffer, size_t cb)
{
    Buffer* b = g_buffers.Ensure(buffer);
    if (!b) return nullptr;
    GLTimer timer(kTimeBuffer);
    if (!b->data || b->size != cb || b->external || Busy(b->useSerial)) Reallocate(*b, uint32_t(cb), false);
    if (!b->data || b->size != cb) return nullptr;
    ++b->writes;
    ++g_inputSerial;
    return b->data;
}
// (the CPU's cache flushed by the core that wrote: pieces that may be copied beside each other start on 32 bytes)
void StreamCopy(void* dst, const void* src, size_t cb)
{
    // (line by line: each claimed (dcbz) instead of fetched from memory to be overwritten, filled through the 64-bit
    // registers and written back at once. slowcopy.txt / SLY2N_SLOWCOPY: as before)
    static const bool s_fSlow = std::getenv("SLY2N_SLOWCOPY") || SwitchOn("slowcopy.txt");
    if (s_fSlow || (uintptr_t(dst) & 31) || (uintptr_t(src) & 7))
    {
        std::memcpy(dst, src, cb);
        DCFlushRange(dst, uint32_t(cb));
        return;
    }
    uint8_t* d = static_cast<uint8_t*>(dst);
    const uint8_t* s = static_cast<const uint8_t*>(src);
    for (size_t c = cb / 32; c; --c, d += 32, s += 32)
    {
        double a, b, e, f;
        __asm__ volatile("dcbz 0,%[d]\n\tlfd %[a],0(%[s])\n\tlfd %[b],8(%[s])\n\tlfd %[e],16(%[s])\n\tlfd %[f],24(%[s])\n\t"
                         "stfd %[a],0(%[d])\n\tstfd %[b],8(%[d])\n\tstfd %[e],16(%[d])\n\tstfd %[f],24(%[d])\n\tdcbf 0,%[d]"
                         : [a] "=&d"(a), [b] "=&d"(b), [e] "=&d"(e), [f] "=&d"(f) : [d] "b"(d), [s] "b"(s) : "memory");
    }
    if (cb & 31) std::memcpy(d, s, cb & 31), DCFlushRange(d, uint32_t(cb & 31));
    __asm__ volatile("sync" : : : "memory");
}
void StreamDone(unsigned buffer)
{
    Buffer* b = g_buffers.Get(buffer);
    if (b && b->data) GX2Invalidate(kBufferInvalidate, b->data, b->size);
}
// glMultiDrawElementsIndirect with the commands in the caller's memory (only the CPU reads them)
void DrawIndirectFrom(const void* commands, int c) { g_validated = false; DrawCommands(GL_TRIANGLES, GL_UNSIGNED_INT, static_cast<const uint8_t*>(commands), size_t(c) * 20, 0, c, 20); }

// A buffer whose contents stay in the caller's memory (MEM2, from the heap, its lines already written back): nothing is
// copied. The caller leaves it alone until the GPU is done with the frame.
void BufferExternal(unsigned buffer, void* p, size_t cb)
{
    Buffer* b = g_buffers.Ensure(buffer);
    if (!b) return;
    if (b->data && !b->external) PoolFree(b->data, b->size, Busy(b->useSerial));
    b->data = static_cast<uint8_t*>(p);
    b->size = uint32_t(cb);
    b->useSerial = 0;
    b->external = true;
    ++b->writes;
    ++g_inputSerial;
    GX2Invalidate(kBufferInvalidate, p, uint32_t(cb));
}

// The scene pass's runs. Of a frame's thousand states most are the same few hundred as the frame before, and each went
// through all of the GL calls and Validate's comparisons (about 4 us, a fifth of a heavy scene's frame). A state seen
// once is kept as the commands GX2 made of it (blending, masks, depth, stencil, culling, the texture and its sampler), and
// is afterwards copied into the command buffer whole. Only between runs of one pass: any other draw sets its state again
// (RunResync). oldruns.txt on the SD card or SLY2N_OLDRUNS: every run as before.
struct RUNSTATE { unsigned key, vao, tex; const int* aloc; unsigned progPlain; uint32_t vals; unsigned tex2; };   // (streamcopy_wiiu.h)
struct KeptRun
{
    const Program* p = nullptr;
    uint32_t program = 0, target = 0;
    const GX2PixelShader* ps = nullptr;
    GLuint tex = 0;
    const void* image = nullptr;
    const void* mipmaps = nullptr;
    uint32_t regs[sizeof(GX2Texture::regs) / 4] = {};
    GLuint samplerName = 0;
    uint32_t samplerVersion = 0;
    uint32_t serial = 0, texSerial = 0;   // (when the texture was last looked at)
    // (a run that draws two passes in one: the second's texture and sampler)
    GLuint tex2 = 0, samplerName2 = 0;
    const void* image2 = nullptr;
    const void* mipmaps2 = nullptr;
    uint32_t regs2[sizeof(GX2Texture::regs) / 4] = {};
    uint32_t samplerVersion2 = 0;
    uint32_t cb = 0;
    void* commands = nullptr;
};
std::vector<KeptRun> g_runs;
const KeptRun* g_runLast = nullptr;
int g_runsOff = -1;
uint32_t g_runPlain = 0, g_runPlainDrawn = 0;
uint32_t g_runFast = 0, g_runSlow = 0, g_runKept = 0, g_runBlocks = 0, g_runWhy[8] = {};
uint32_t TargetKey() { return (g_target.color ? 1u : 0u) | (g_target.depth ? 2u : 0u) | (g_target.stencil ? 4u : 0u); }
constexpr uint32_t kRunField[7] = {0xF, 0xF0, 0xF00, 0xF000, 0xFF0000, 0xF000000, 0xF0000000};
constexpr uint32_t kRunShift[7] = {0, 4, 8, 12, 16, 24, 28};
bool RunsOff()
{
    if (g_runsOff < 0)
    {
        g_runsOff = std::getenv("SLY2N_OLDRUNS") || SwitchFile("oldruns.txt") || SwitchFile("allstates.txt") || Experiments() != 0;
        Log(g_runsOff ? "runs: every state set with GL calls" : "runs: kept states");
    }
    return g_runsOff != 0;
}
// The texture as the kept commands have it: looked at once a frame, and after any texture's registers were made
bool RunTextureSame(KeptRun& k)
{
    if (!k.tex || (k.serial == g_serial && k.texSerial == g_texRegsSerial)) return true;
    Texture* t = g_textures.Get(k.tex);
    if (!t || !t->allocated || t->tex.surface.image != k.image || t->tex.surface.mipmaps != k.mipmaps ||
        std::memcmp(t->tex.regs, k.regs, sizeof(k.regs)) != 0)
        return false;
    const SamplerObject* so = g_samplers.Get(k.samplerName);
    if (!so || so->params.version != k.samplerVersion) return false;
    if (k.tex2)
    {
        Texture* t2 = g_textures.Get(k.tex2);
        if (!t2 || !t2->allocated || t2->tex.surface.image != k.image2 || t2->tex.surface.mipmaps != k.mipmaps2 ||
            std::memcmp(t2->tex.regs, k.regs2, sizeof(k.regs2)) != 0)
            return false;
        const SamplerObject* so2 = g_samplers.Get(k.samplerName2);
        if (!so2 || so2->params.version != k.samplerVersion2) return false;
        t2->useSerial = g_serial;
    }
    t->useSerial = g_serial;
    k.serial = g_serial, k.texSerial = g_texRegsSerial;
    return true;
}
bool RunBlockSet(Program& p, int stage, const RUNSTATE& r)
{
    std::vector<uint32_t>& b = p.block[stage];
    if (b.empty()) return true;
    const uint32_t cb = uint32_t(b.size() * 4), vals = r.vals & p.runMask[stage];
    Program::RunBlock& m = p.runBlocks[stage][(vals ^ vals >> 5 ^ vals >> 11 ^ vals >> 17 ^ vals >> 25) & 31];
    if (m.vals != vals || m.serial != g_serial || m.base != p.baseSerial || !m.p)
    {
        for (int i = 0; i < 7; ++i)
        {
            if (!(p.runMask[stage] & kRunField[i])) continue;
            const uint32_t v = (r.vals & kRunField[i]) >> kRunShift[i];
            if (i == 4) { const float f = float(v); WriteUniform(r.aloc[i], &f, 1, 1, 1, false); }
            else { const GLint n = GLint(v); WriteUniform(r.aloc[i], &n, 1, 1, 1, true); }
        }
        void* dst = RingAlloc(cb + 256, GX2_UNIFORM_BLOCK_ALIGNMENT);
        GpuCopy(dst, b.data(), cb);
        if (!g_uniOnce) GpuWritten(dst, cb, GX2_INVALIDATE_MODE_UNIFORM_BLOCK);
        else
        {
            DCFlushRange(dst, cb);
            if (!g_ringFresh) GX2Invalidate(GX2_INVALIDATE_MODE_UNIFORM_BLOCK, g_ring + g_ringHalf * (kRingSize / 2), kRingSize / 2);
            g_ringFresh = true;
        }
        m.vals = vals, m.serial = g_serial, m.base = p.baseSerial, m.p = dst;
        ++g_runBlocks;
    }
    if (g_gx.block[stage] != m.p || g_gx.blockSize[stage] != cb || g_gx.blockLocation[stage] != p.blockLocation[stage])
    {
        if (stage == 0) GX2SetVertexUniformBlock(p.blockLocation[0], cb, m.p);
        else GX2SetPixelUniformBlock(p.blockLocation[1], cb, m.p);
        g_gx.block[stage] = m.p, g_gx.blockSize[stage] = cb, g_gx.blockLocation[stage] = p.blockLocation[stage];
    }
    return true;
}
bool RunDraw(const RUNSTATE& r, const void* commands, int c)
{
    if (!g_runOpen || RunsOff()) return ++g_runWhy[0], false;
    if (r.key >= g_runs.size() || !g_runs[r.key].commands) return ++g_runWhy[1], false;
    KeptRun& k = g_runs[r.key];
    Program* p = g_programs.Get(s.program);
    if (!p || p != k.p || k.program != s.program || k.tex != r.tex || k.tex2 != r.tex2 || k.target != TargetKey()) return ++g_runWhy[2], false;
    if (g_dirty || g_diagMode != kDiagNone || g_inputFrame != g_serial || g_inputPass != g_tboArenaPass || s.drawFbo != g_targetFbo) return ++g_runWhy[3], false;
    if (g_ringOffset + kRingReserve > kRingSize / 2) return ++g_runWhy[4], false;
    if (g_inputSerial - g_inputSet != g_vaoBinds - g_vaoBindsSet) return ++g_runWhy[5], false;   // (a buffer changed)
    if (!RunTextureSame(k)) return ++g_runWhy[6], false;
    const VertexArray* const vao = g_vaos.Get(r.vao);
    Buffer* ib = vao ? g_buffers.Get(vao->element) : nullptr;
    if (!ib || !ib->data) return ++g_runWhy[7], false;
    BindVertexArray(r.vao);
    GLTimer timer(kTimeDraw);
    if (p != g_lastProgram)
    {
        GX2SetVertexShader(p->vs);
        g_lastPs = nullptr;
        g_gx.block[0] = nullptr;
        g_lastProgram = p;
    }
    if (k.ps != g_lastPs)
    {
        GX2SetPixelShader(k.ps);
        g_lastPs = k.ps;
        g_gx.block[1] = nullptr;
        if (k.ps != p->ps) ++g_emptyPixels;
    }
    g_runPlainDrawn += k.ps != p->ps;
    RunBlockSet(*p, 0, r);
    RunBlockSet(*p, 1, r);
    if (g_inputProgram != p)
        for (int index : p->samplers)   // (the texture buffers and the other units' textures, by this program's slots)
        {
            const Uniform& u = p->uniforms[size_t(index)];
            if (u.target == GL_TEXTURE_2D && (u.unit == 0 || (r.tex2 && u.unit == 3))) continue;
            GX2Sampler scratch;
            const GX2Sampler* sampler = nullptr;
            const GX2Texture* tex = SamplerTexture(u, &sampler, scratch);
            if (u.slot[0] >= 0)
            {
                if (TextureChanged(0, uint32_t(u.slot[0]), tex)) GX2SetVertexTexture(tex, uint32_t(u.slot[0]));
                if (SamplerChanged(0, uint32_t(u.slot[0]), sampler)) GX2SetVertexSampler(sampler, uint32_t(u.slot[0]));
            }
            if (u.slot[1] >= 0)
            {
                if (TextureChanged(1, uint32_t(u.slot[1]), tex)) GX2SetPixelTexture(tex, uint32_t(u.slot[1]));
                if (SamplerChanged(1, uint32_t(u.slot[1]), sampler)) GX2SetPixelSampler(sampler, uint32_t(u.slot[1]));
            }
        }
    if (g_inputProgram != p || g_inputSet != g_inputSerial)
    {
        BindInputs(*p);
        g_inputProgram = p, g_inputSet = g_inputSerial, g_vaoBindsSet = g_vaoBinds;
    }
    if (g_runLast != &k) GX2CopyDisplayList(k.commands, k.cb);
    if (k.tex2) g_gx.texValid[1][g_runTexSlot2] = g_gx.samplerValid[1][g_runTexSlot2] = false;   // (another program's texture there)
    g_runLast = &k;
    g_runAway = true;
    ib->useSerial = g_serial;
    if (g_target.color) ++g_target.color->draws, ++g_target.color->frameDraws;
    ++g_multiDraws, ++g_runFast;
    const uint32_t* pw = static_cast<const uint32_t*>(commands);
    for (int i = 0; i < c; ++i, pw += 5)
    {
        if (int32_t(pw[0]) <= 0 || int32_t(pw[1]) <= 0) continue;
        ++g_draws;
        ++g_multiDrawCommands;
        GX2DrawIndexedEx2(GX2_PRIMITIVE_MODE_TRIANGLES, pw[0], GX2_INDEX_TYPE_U32, ib->data + uintptr_t(pw[2]) * 4, pw[3], pw[1], pw[4]);
    }
    return true;
}
// The pixel program without discards of another program, when it reads its values and textures from the same places: a run
// of a blended kind that tests nothing keeps its program (the same vertex stage and blocks as its neighbours) but is drawn
// with this one, so that the GPU tests its depth before its pixels. (With a discard and the stencil written, every hidden
// pixel was coloured first; the blended runs of the program with discards were 4 of the GPU's 17 ms, run 171.)
const GX2PixelShader* PlainPixels(const Program& p, GLuint plain)
{
    static std::unordered_map<uint64_t, const GX2PixelShader*> s_map;
    static const bool s_fOff = SwitchFile("keepdiscards.txt") || std::getenv("SLY2N_KEEPDISCARDS");
    if (!plain || s_fOff) return nullptr;
    const uint64_t key = uint64_t(s.program) << 32 | plain;
    if (auto it = s_map.find(key); it != s_map.end()) return it->second;
    const Program* q = g_programs.Get(plain);
    std::string why;
    if (!q || !q->linked || !q->ps) why = "no program";
    else if (q->ps->regs.db_shader_control & 0x43) why = "it discards";
    else if (q->blockLocation[1] != p.blockLocation[1] || q->block[1].size() > p.block[1].size()) why = "other blocks";
    // (the other has the pixel's position after them, for the test it leaves out)
    else if (p.ps->regs.num_spi_ps_input_cntl < q->ps->regs.num_spi_ps_input_cntl || !p.vs || !q->vs ||
             p.vs->regs.num_spi_vs_out_id != q->vs->regs.num_spi_vs_out_id || std::memcmp(p.vs->regs.spi_vs_out_id, q->vs->regs.spi_vs_out_id, sizeof(p.vs->regs.spi_vs_out_id)))
        why = "other inputs";
    else
        for (const Uniform& u : q->uniforms)
        {
            if (u.offset[1] < 0 && u.slot[1] < 0) continue;
            const auto it = p.byName.find(u.name);
            const Uniform* v = it == p.byName.end() ? nullptr : &p.uniforms[size_t(it->second)];
            if (!v || v->offset[1] != u.offset[1] || v->slot[1] != u.slot[1]) why += u.name + " ";
        }
    for (uint32_t i = 0; why.empty() && i < q->ps->regs.num_spi_ps_input_cntl && i < 32; ++i)
        if (q->ps->regs.spi_ps_input_cntls[i] != p.ps->regs.spi_ps_input_cntls[i]) why = "other inputs";
    if (q && q->ps && q->vs && p.vs)
    {
        const auto list = [](const uint32_t* a, uint32_t c) { std::string t; char sz[16]; for (uint32_t i = 0; i < c && i < 12; ++i) std::snprintf(sz, sizeof(sz), "%x ", unsigned(a[i])), t += sz; return t; };
        Log("runs: inputs of %u: %s/ of %u: %s; vertex outputs %s/ %s; controls %x %x / %x %x", unsigned(s.program), list(p.ps->regs.spi_ps_input_cntls, p.ps->regs.num_spi_ps_input_cntl).c_str(), unsigned(plain),
            list(q->ps->regs.spi_ps_input_cntls, q->ps->regs.num_spi_ps_input_cntl).c_str(), list(p.vs->regs.spi_vs_out_id, p.vs->regs.num_spi_vs_out_id).c_str(),
            list(q->vs->regs.spi_vs_out_id, q->vs->regs.num_spi_vs_out_id).c_str(), unsigned(p.ps->regs.spi_ps_in_control_0), unsigned(p.ps->regs.spi_ps_in_control_1), unsigned(q->ps->regs.spi_ps_in_control_0), unsigned(q->ps->regs.spi_ps_in_control_1));
    }
    Log("runs: the pixels of program %u for program %u's runs without a test: %s", unsigned(plain), unsigned(s.program), why.empty() ? "yes" : why.c_str());
    return s_map[key] = why.empty() ? q->ps : nullptr;
}
// (after a run set and drawn with GL calls: its state kept, and the runs after it may follow)
void RunNote(const RUNSTATE& r)
{
    ++g_runSlow;
    g_runOpen = false;
    if (!g_validated || RunsOff() || g_dirty || g_diagMode != kDiagNone || g_shaderMode != GX2_SHADER_MODE_UNIFORM_BLOCK) return;
    Program* p = g_programs.Get(s.program);
    if (!p || p != g_lastProgram || p != g_inputProgram) return;
    if (!p->runKnown)
    {
        p->runKnown = true;
        for (int i = 0; i < 7; ++i)
        {
            const uint32_t index = uint32_t(r.aloc[i]) >> 8;
            if (r.aloc[i] < 0 || index >= p->uniforms.size()) continue;
            Uniform& u = p->uniforms[index];
            u.run = true;
            for (int stage = 0; stage < 2; ++stage)
                if (u.offset[stage] >= 0) p->runMask[stage] |= kRunField[i];
        }
    }
    g_runOpen = true;
    g_runLast = nullptr;
    if (r.key >= g_runs.size()) g_runs.resize(r.key + 1 + g_runs.size() / 2);
    KeptRun& k = g_runs[r.key];
    if (k.commands && k.p == p && k.program == s.program && k.tex == r.tex && k.tex2 == r.tex2 && k.target == TargetKey() && RunTextureSame(k)) return;
    int slot = -1, slot2 = -1;
    for (int index : p->samplers)
    {
        const Uniform& u = p->uniforms[size_t(index)];
        if (r.tex2 && u.target == GL_TEXTURE_2D && u.unit == 3 && u.slot[0] < 0) slot2 = u.slot[1];
        if (u.target != GL_TEXTURE_2D || u.unit != 0) continue;
        if (u.slot[0] >= 0 || u.slot[1] < 0 || slot >= 0) return;
        slot = u.slot[1];
    }
    if (slot < 0 || (g_runTexSlot >= 0 && g_runTexSlot != slot)) return;
    Texture* t = r.tex ? g_textures.Get(r.tex) : nullptr;
    SamplerObject* const so = s.units[0].sampler ? g_samplers.Get(s.units[0].sampler) : nullptr;
    if (r.tex2 && (!r.tex || slot2 < 0 || (g_runTexSlot2 >= 0 && g_runTexSlot2 != slot2))) return;
    Texture* const t2 = r.tex2 ? g_textures.Get(r.tex2) : nullptr;
    SamplerObject* const so2 = r.tex2 && s.units[3].sampler ? g_samplers.Get(s.units[3].sampler) : nullptr;
    if (r.tex2 && (!t2 || !t2->allocated || s.units[3].tex2D != r.tex2 || !so2 || so2->samplerVersion != so2->params.version)) return;
    if (r.tex && (!t || !t->allocated || s.units[0].tex2D != r.tex || !so || so->samplerVersion != so->params.version)) return;
    // the commands as GX2 makes them, into memory (the GPU's own path: write-gathered, so nothing of it may be cached)
    alignas(64) static uint8_t s_ab[2048];
    static bool s_bad = false;
    if (s_bad) return;
    std::memset(s_ab, 0, sizeof(s_ab));   // (what did not arrive in memory is then seen below)
    DCFlushRange(s_ab, sizeof(s_ab));
    GX2BeginDisplayListEx(s_ab, sizeof(s_ab), FALSE);
    g_gx.groupValid &= ~0xFFu;
    g_gx.cfixed = 0;
    ApplyFixed();
    if (t)
    {
        GX2SetPixelTexture(&t->tex, uint32_t(slot));
        GX2SetPixelSampler(&so->sampler, uint32_t(slot));
    }
    if (t2)
    {
        GX2SetPixelTexture(&t2->tex, uint32_t(slot2));
        GX2SetPixelSampler(&so2->sampler, uint32_t(slot2));
    }
    const uint32_t cb = GX2EndDisplayList(s_ab);
    DCInvalidateRange(s_ab, sizeof(s_ab));
    // (whole packets one after the other, or something here is not as expected)
    const uint32_t* const w = reinterpret_cast<const uint32_t*>(s_ab);
    const uint32_t cw = cb / 4;
    uint32_t i = 0, cpacket = 0;
    while (i < cw)
    {
        if (w[i] >> 30 == 3) i += (w[i] >> 16 & 0x3FFF) + 2, ++cpacket;
        else if (w[i] >> 30 == 2) ++i;
        else break;
    }
    static uint32_t s_logged = 0;
    if (s_logged < 3) ++s_logged, Log("runs: a state of %u bytes, %u packets%s", cb, cpacket, i == cw ? "" : " NOT WHOLE");
    if (!cb || i != cw || cb > sizeof(s_ab) || cpacket < 5)
    {
        s_bad = true;
        g_runsOff = 1;
        g_runOpen = false;
        Log("ERROR: runs: the state's commands are not as expected: %u bytes, stopped at word %u (%08X)", cb, i, i < cw ? w[i] : 0);
        MarkAllDirty();
        return;
    }
    const uint32_t cbKept = Align(cb, 32);
    if (!k.commands || k.cb != cbKept)
    {
        std::free(k.commands);
        k.commands = std::aligned_alloc(32, cbKept);
        if (!k.commands) return;
        ++g_runKept;
    }
    uint32_t* const d = static_cast<uint32_t*>(k.commands);
    for (uint32_t j = 0; j < cbKept / 4; ++j) d[j] = j < cw ? w[j] : 0x80000000u;
    k.cb = cbKept;
    k.p = p, k.program = s.program, k.target = TargetKey();
    k.ps = PixelProgram(*p);
    if (k.ps == p->ps)
        if (const GX2PixelShader* ps = PlainPixels(*p, r.progPlain)) k.ps = ps, ++g_runPlain;
    k.tex = r.tex;
    if (t)
    {
        k.image = t->tex.surface.image, k.mipmaps = t->tex.surface.mipmaps;
        std::memcpy(k.regs, t->tex.regs, sizeof(k.regs));
        k.samplerName = s.units[0].sampler, k.samplerVersion = so->params.version;
        k.serial = g_serial, k.texSerial = g_texRegsSerial;
    }
    k.tex2 = r.tex2;
    if (t2)
    {
        k.image2 = t2->tex.surface.image, k.mipmaps2 = t2->tex.surface.mipmaps;
        std::memcpy(k.regs2, t2->tex.regs, sizeof(k.regs2));
        k.samplerName2 = s.units[3].sampler, k.samplerVersion2 = so2->params.version;
        g_runTexSlot2 = slot2;
    }
    g_runTexSlot = slot;
}
void RunLeave() { RunResync(); }
void RunLog(uint32_t frames)
{
    if (!frames || !(g_runFast + g_runSlow)) return;
    Log("runs a frame: %.1f from kept states, %.1f set with GL calls (closed %u, new %u, other %u, dirty %u, ring %u, buffers %u, texture %u, index %u); %u states kept; %.1f blocks; %.1f with plainer pixels (%u states)",
        double(g_runFast) / frames, double(g_runSlow) / frames, g_runWhy[0], g_runWhy[1], g_runWhy[2], g_runWhy[3], g_runWhy[4], g_runWhy[5], g_runWhy[6], g_runWhy[7],
        g_runKept, double(g_runBlocks) / frames, double(g_runPlainDrawn) / frames, g_runPlain);
    g_runPlainDrawn = g_runFast = g_runSlow = g_runBlocks = 0;
    for (uint32_t& w : g_runWhy) w = 0;
}
}  // namespace CaneWiiU
