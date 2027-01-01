#pragma once
// The vertex stage's storage buffers on OpenGL / OpenGL ES drivers that allow fewer of them than a game's vertex
// programs declare (2026-12-02).
//
// Sly 2 / Sly 3's glob.vert reads up to nine storage blocks in the vertex stage (records, draws, bones, warps, warp
// matrices, texture layers, and on OpenGL ES the pulled vertices, colours and draw map), Hackpack / Sly 4's agl programs
// two. GL 4.3 and GLES 3.1 / 3.2 guarantee no vertex-stage storage block at all (GL_MAX_VERTEX_SHADER_STORAGE_BLOCKS
// may be 0); most drivers allow 16 or more, but Adreno 5xx / 6xx's GLES driver allows fewer (the Galaxy S21+'s Adreno 660:
// "BufferBlock location or component exceeds max allowed", glob.vert never linked and the world stayed black), many Mali
// drivers none. Texture buffers are what both specs guarantee in the vertex stage (GL 3.1 / GLES 3.2: 16 vertex texture
// units, texelFetch from a buffer).
//
// When the driver's limits are below what a game asks for (Init), each storage binding in the game's mask is mirrored
// to a texture buffer (GL_RGBA32UI) on texture unit kUnitBase + binding, by wrapping glBindBufferBase / glBindBufferRange
// for GL_SHADER_STORAGE_BUFFER: the game's binding code stays as it is. The vertex programs are then built with
// CANE_VTXTEX defined (Define) and read the same words through texelFetch (usamplerBuffer, uintBitsToFloat): the same
// bits as the storage block, so the picture is identical. A driver with enough vertex storage blocks keeps the storage
// blocks (Init returns false and installs nothing). SAFEHOUSE_VTXTEX=1 forces the texture path (a test on a driver that
// has the blocks), =0 never takes it.
#include <cstddef>

namespace cane::gl::vtxstore {
// The first texture unit of the mirrored bindings (binding b on unit kUnitBase + b; the games bind their own textures on
// lower units).
constexpr int kUnitBase = 16;
// Bytes per texel of the mirrors (GL_RGBA32UI).
constexpr int kTexelBytes = 16;

// After the context and glad are up, before any program is built. cBlocks: the most storage blocks a vertex program of
// the game declares; bindingMask: the storage bindings its vertex programs read (bit b = binding b, b < 16). Returns
// true when the texture path is taken (the bindings mirrored from now on). Logs the limits once.
bool Init(int cBlocks, unsigned bindingMask);
// Init took the texture path.
bool Active();
// The OpenGL context is gone and the game starts on Vulkan (platform/older_vulkan.h): glad loads its own functions again.
void Reset();
// "#define CANE_VTXTEX 1\n" when Active, else "" (for every program's prefix: the define changes only the programs that
// read storage blocks in the vertex stage).
const char* Define();
// The offset alignment a storage range bound in the mask must have (GL_TEXTURE_BUFFER_OFFSET_ALIGNMENT when Active,
// else 1): the games align their ring segments to the larger of this and the storage alignment.
size_t OffsetAlignment();
}  // namespace cane::gl::vtxstore
