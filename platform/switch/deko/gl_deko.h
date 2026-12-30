#pragma once
// The games' OpenGL on deko3d (Nintendo Switch). Sly2-Release renders through OpenGL 4.3 (glad); on the Switch the
// GL entry points glad loads are this layer's (ProcAddress), which records deko3d command lists directly: the GL
// subset the game uses (render.cpp, hud.cpp, emitter.cpp, overlay.cpp, moviegl.cpp, gl.cpp) and the installer's ImGui.
//
// Conventions (gl_deko.cpp "Coordinates"): the device runs with deko3d's OpenGL conventions, the lower-left origin and
// [0, 1] depth (the game's glClipControl(GL_LOWER_LEFT, GL_ZERO_TO_ONE)). Clip -1 lands on memory row 0 as in a GL
// framebuffer object, the front-face test is GL's, and the swapchain is flipped by the display itself, so viewports,
// scissors, blits, glReadPixels rows and winding carry over from GL unchanged, the window (framebuffer 0) included.
//
// Shaders are compiled offline (cmake/switch_shaders.py -> deko_shaders.h); GLSHADER (Sly2-Release gl.cpp) asks for
// a program with CreateProgram.
#include <glad/glad.h>
#include "../../draw_packet.h"

#include <functional>

namespace CaneDeko
{
// The device, queue and swapchain at the window's size (glfwCreateWindow). False when deko3d cannot start.
bool Initialize(unsigned width, unsigned height);
// The swapchain follows the console's mode (1280x720 handheld, 1920x1080 docked).
void ResizeOutput(unsigned width, unsigned height);
void Shutdown();
bool Initialized();
// glad's loader: the implemented GL functions by name (nullptr for the others).
void* ProcAddress(const char* name);
// The frame: submits the command list and queues the swapchain image (glfwSwapBuffers); reports it to SaltyNX.
void Present();
// The render size of the frame presented next, for SaltyNX's overlays (the games' internal resolution); frames without
// one (the installer, the launcher, movies) report the output size.
void SetFrameResolution(unsigned width, unsigned height);
// 0: no vsync (the image is shown at once), 1: every vblank, 2: every other.
void SetSwapInterval(int interval);
// A precompiled program: the GLSL files and the prefix gl.cpp inserts after #version ("#define GEOM 1\n"); 0 when the
// variant was not compiled (the caller falls back, as after a link failure).
GLuint CreateProgram(const char* vertexFile, const char* geometryFile, const char* fragmentFile, const char* prefix = "");
// Whose programs CreateProgram finds (the running game's key; the shared ones always).
void SetShaderSet(const char* game);
// Draw packets (draw_packet.h): createState only, for DrawRun.
const cane::draw::Packets* DrawPackets();
// An indexed draw as GL's indirect commands lay it out.
struct DrawCommand { uint32_t count, instances, first; int32_t baseVertex; uint32_t baseInstance; };
// A run of 32-bit indexed triangle draws with a packet state: the same as the state's GL calls, the vertex array bound,
// the texture and sampler on unit 0 (texture 0: the unit left as it is) and glMultiDrawElementsIndirect of the commands,
// read here from the caller's memory (no indirect buffer).
void DrawRun(uint32_t state, GLuint vertexArray, GLuint texture, GLuint sampler, const DrawCommand* commands, uint32_t count);
// Runs in a row, drawn as DrawRun draws each, recorded on several threads: parallel(work) calls work(0) on this thread
// and work(1) .. work(n) on others, returning when all have (each index on one thread at a time).
struct Run { uint32_t state; GLuint vertexArray, texture, sampler; const DrawCommand* commands; uint32_t count; };
void DrawRuns(const Run* runs, size_t count, const std::function<void(const std::function<void(int)>&)>& parallel);
// glBufferData(size, nullptr, GL_STREAM_DRAW) on a buffer, by its name: its new memory, for the caller to fill before the
// next draw (write only, in order; any thread). Null: the GL calls then, nothing changed.
void* MapStream(GLuint buffer, uint32_t size);
// The draws that follow can read the bound target's depth, as long as they do not write it.
void TextureBarrier();
// The GL state back at its defaults (after the installer, before the game).
void ResetState();
}
