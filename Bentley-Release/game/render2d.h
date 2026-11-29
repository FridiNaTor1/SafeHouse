#pragma once
// The engine's 2D drawing until the render layer has it: a clear, textured quads in the PS3's 1280x720 GUI space,
// present. The loading screen (game/loadingscreen.cpp) and the GUI's first screens use it. hp-render owns
// Bentley-Release/agl/ (the Agl port: levels, materials, the frame; notes/RENDER_API.md there); when both are merged,
// these calls move onto agl (its GL-on-Vulkan / OpenGL device) and this file's GL 3.3 backend (render2d_gl.cpp) goes.
// (Done: with the render layer built in (BENTLEY_AGL) game/render2d_agl.cpp draws through agl's 2D, Vulkan or OpenGL;
// render2d_gl.cpp is the build without agl.)
// The PS3 calls behind them: Agl_FrameSync 0x3dc9c4, Agl_Present 0x3dae3c, the frame 0x3fc5e0 / 0x3fca68, the clear
// 0x3fbf88, AglRenderThread_Create 0x3dce8c (no render thread here: whichever thread draws owns the context).
// Coordinates: 1280x720, letterboxed 16:9 into the window. Colours: R, G, B, A bytes.
#include <cstdint>
#include <string>

struct GLFWwindow;

namespace r2d {

struct Config {
    GLFWwindow* window = nullptr;
    int vsync = 1;
};

using TextureId = uint32_t;   // 0 = none

bool Init(const Config& cfg);
void Shutdown();

// the context to the calling thread (the loading-screen thread while it runs, then the main thread) or away from it
void MakeCurrent(bool current);

// textures, RGBA8, rows top to bottom
TextureId CreateTexture(int width, int height, const uint8_t* rgba);
void DestroyTexture(TextureId t);

// the 2D space's scale for the next frames (agl::Set2DScale; (1, 1): 1280x720 letterboxed): the GUI pass on a window
// that is not 16:9 extends past the 16:9 area (ui/gui_render.h SetScreenScale)
void SetSpaceScale(float sx, float sy);
// a frame (FUN_003fc5e0 begin, FUN_003fbf88 clear, ... FUN_003fca68 end)
void BeginFrame(int pictureWidth = 0, int pictureHeight = 0);
void Clear(const uint8_t rgba[4]);
// a textured quad, centre (cx, cy) and size (w, h) in the 1280x720 space
void DrawQuad(TextureId t, float cx, float cy, float w, float h, const uint8_t rgba[4]);
// a textured triangle list in the 1280x720 space (the GUI pass: game/../ui/gui_render.h draws through this until
// agl takes the GUI over). blend: 0 alpha (src alpha, 1 - src alpha), 1 additive (src alpha, 1)
struct Vert {
    float x, y, u, v;
    uint8_t r, g, b, a;
};
void DrawTriangles(TextureId t, const Vert* v, int count, int blend);
// the main loop's per-frame sync (Agl_FrameSync(2)) and the flip (Agl_Present)
void FrameSync(int mode);
void Present();

// the back buffer as RGB (top row first) for --screenshot; false if the backend cannot read it
bool ReadPixels(int* width, int* height, std::string* rgb);

} // namespace r2d
