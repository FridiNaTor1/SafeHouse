#include "gui_render.h"

#include <algorithm>

namespace gui {
namespace {
class NullRenderer final : public GuiRenderer {
public:
    TexHandle CreateTexture(int, int, const uint8_t*) override { return 0; }
    void DestroyTexture(TexHandle) override {}
    TexHandle WrapGlTexture(unsigned) override { return 0; }
    void Begin() override {}
    void DrawTriangles(TexHandle, const GuiVertex*, int, GuiBlend) override {}
    void End() override {}
};

NullRenderer g_nullRenderer;
GuiRenderer* g_renderer = &g_nullRenderer;
}

GuiRenderer& Renderer() { return *g_renderer; }

void SetRenderer(GuiRenderer* renderer) {
    g_renderer = renderer ? renderer : &g_nullRenderer;
}

namespace {
float g_screenScale[2]{1, 1};
}
void SetScreenScale(float sx, float sy) { g_screenScale[0] = std::max(1.0f, sx), g_screenScale[1] = std::max(1.0f, sy); }
void ScreenRect(float* x0, float* y0, float* x1, float* y1) {
    *x0 = 640.0f - 640.0f * g_screenScale[0], *x1 = 640.0f + 640.0f * g_screenScale[0];
    *y0 = 360.0f - 360.0f * g_screenScale[1], *y1 = 360.0f + 360.0f * g_screenScale[1];
}

void DrawQuad(TexHandle t, const GuiVertex q[4], GuiBlend blend) {
    const GuiVertex tri[6] = {q[0], q[1], q[2], q[2], q[1], q[3]};
    Renderer().DrawTriangles(t, tri, 6, blend);
}

void DrawRect(TexHandle t, float x0, float y0, float x1, float y1, const uint8_t c[4], float u0, float v0, float u1,
              float v1, GuiBlend blend) {
    const GuiVertex q[4] = {{x0, y0, u0, v0, {c[0], c[1], c[2], c[3]}},
                            {x1, y0, u1, v0, {c[0], c[1], c[2], c[3]}},
                            {x0, y1, u0, v1, {c[0], c[1], c[2], c[3]}},
                            {x1, y1, u1, v1, {c[0], c[1], c[2], c[3]}}};
    DrawQuad(t, q, blend);
}

} // namespace gui
