// The default GuiRenderer: render2d (game/render2d_gl.cpp). See gui_render.h.
#include "gui_render.h"

#include <algorithm>

#include "../game/render2d.h"

namespace gui {

namespace {
class Render2dGui final : public GuiRenderer {
public:
    TexHandle CreateTexture(int w, int h, const uint8_t* rgba) override { return r2d::CreateTexture(w, h, rgba); }
    void DestroyTexture(TexHandle t) override { r2d::DestroyTexture(t); }
    TexHandle WrapGlTexture(unsigned glName) override { return glName; }   // render2d's ids are GL names
    void Begin() override {}
    void DrawTriangles(TexHandle t, const GuiVertex* v, int count, GuiBlend blend) override {
        m_verts.resize(size_t(count));
        for (int i = 0; i < count; ++i)
            m_verts[size_t(i)] = r2d::Vert{v[i].x, v[i].y, v[i].u, v[i].v, v[i].rgba[0], v[i].rgba[1], v[i].rgba[2], v[i].rgba[3]};
        r2d::DrawTriangles(t, m_verts.data(), count, blend == GuiBlend::Additive ? 1 : 0);
    }
    void End() override {}

private:
    std::vector<r2d::Vert> m_verts;
};
Render2dGui g_default;
GuiRenderer* g_renderer = &g_default;
} // namespace

GuiRenderer& Renderer() { return *g_renderer; }

namespace {
float g_screenScale[2]{1, 1};
}
void SetScreenScale(float sx, float sy) { g_screenScale[0] = std::max(1.0f, sx), g_screenScale[1] = std::max(1.0f, sy); }
void ScreenRect(float* x0, float* y0, float* x1, float* y1) {
    *x0 = 640.0f - 640.0f * g_screenScale[0], *x1 = 640.0f + 640.0f * g_screenScale[0];
    *y0 = 360.0f - 360.0f * g_screenScale[1], *y1 = 360.0f + 360.0f * g_screenScale[1];
}
void SetRenderer(GuiRenderer* r) { g_renderer = r ? r : &g_default; }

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
