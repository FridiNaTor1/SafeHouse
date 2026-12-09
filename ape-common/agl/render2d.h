#pragma once
// Loading-screen and GUI drawing in a fixed 1280x720 coordinate space.
// The caller owns the window and its graphics context.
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
// a window whose Agl session another part of the program started (the Hackpack's engine as a guest in Sly 4)
void Adopt(GLFWwindow* window);
void Shutdown();

// the context to the calling thread (the loading-screen thread while it runs, then the main thread) or away from it
void MakeCurrent(bool current);

// textures, RGBA8, rows top to bottom
TextureId CreateTexture(int width, int height, const uint8_t* rgba);
void DestroyTexture(TextureId t);

// the 2D space's scale for the next frames (agl::Set2DScale; (1, 1): 1280x720 letterboxed): the GUI pass on a window
// that is not 16:9 extends past the 16:9 area (gui::SetScreenScale)
void SetSpaceScale(float sx, float sy);
// a frame (FUN_003fc5e0 begin, FUN_003fbf88 clear, ... FUN_003fca68 end)
void BeginFrame(int pictureWidth = 0, int pictureHeight = 0);
void Clear(const uint8_t rgba[4]);
// a textured quad, centre (cx, cy) and size (w, h) in the 1280x720 space
void DrawQuad(TextureId t, float cx, float cy, float w, float h, const uint8_t rgba[4]);
// Textured triangles in the same canvas. Blend 0 is alpha, 1 is additive.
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
