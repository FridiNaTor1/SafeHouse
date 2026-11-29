// render2d through the render layer (render2d.h on agl's 2D, RENDER_API.md "2D"): the same calls on Vulkan (the
// shared cane layer) or OpenGL, whichever agl::OpenWindow made. The build without agl uses render2d_gl.cpp.
#include "render2d.h"
#if BENTLEY_AGL
#include <GLFW/glfw3.h>

#include "agl/agl.h"

namespace r2d {

namespace {
GLFWwindow* g_window = nullptr;
}

bool Init(const Config& cfg) {
    g_window = cfg.window;
    if (!agl::IsVulkan()) glfwMakeContextCurrent(g_window);
    if (!agl::Init()) return false;
    agl::SetSwapInterval(cfg.vsync ? 1 : 0);
    return true;
}

void Shutdown() {}

// (OpenGL: the context moves between the loading-screen thread and the main thread; Vulkan: the layer is not bound to
// a thread, the hand-off is the callers' order alone)
void MakeCurrent(bool current) {
    if (!agl::IsVulkan()) glfwMakeContextCurrent(current ? g_window : nullptr);
}

TextureId CreateTexture(int width, int height, const uint8_t* rgba) { return agl::CreateTexture2D(width, height, rgba); }
void DestroyTexture(TextureId t) { agl::DestroyTexture2D(t); }

void SetSpaceScale(float sx, float sy) { agl::Set2DScale(sx, sy); }
void BeginFrame(int pictureWidth, int pictureHeight) { agl::Begin2D(g_window, pictureWidth, pictureHeight); }
void Clear(const uint8_t rgba[4]) { agl::Clear2D(rgba); }

void DrawQuad(TextureId t, float cx, float cy, float w, float h, const uint8_t c[4]) {
    const float x0 = cx - w * 0.5f, x1 = cx + w * 0.5f, y0 = cy - h * 0.5f, y1 = cy + h * 0.5f;
    const agl::Vertex2D v[6] = {{x0, y0, 0, 0, c[0], c[1], c[2], c[3]}, {x1, y0, 1, 0, c[0], c[1], c[2], c[3]}, {x0, y1, 0, 1, c[0], c[1], c[2], c[3]},
                                {x1, y0, 1, 0, c[0], c[1], c[2], c[3]}, {x1, y1, 1, 1, c[0], c[1], c[2], c[3]}, {x0, y1, 0, 1, c[0], c[1], c[2], c[3]}};
    agl::Draw2D(t, v, 6, 0);
}

void DrawTriangles(TextureId t, const Vert* v, int count, int blend) {
    static_assert(sizeof(Vert) == sizeof(agl::Vertex2D), "the same vertex layout");
    agl::Draw2D(t, reinterpret_cast<const agl::Vertex2D*>(v), count, blend);
}

void FrameSync(int) {}
void Present() { agl::Present(g_window); }

bool ReadPixels(int* width, int* height, std::string* rgb) { return agl::Read2D(g_window, width, height, rgb); }

} // namespace r2d
#endif  // BENTLEY_AGL
