#pragma once

#include <cstddef>
#include <vector>

#include "../gui/gui_render.h"
#include "render2d.h"

namespace gui {

class Render2dGui final : public GuiRenderer {
public:
    TexHandle CreateTexture(int w, int h, const uint8_t* rgba) override { return r2d::CreateTexture(w, h, rgba); }
    void DestroyTexture(TexHandle t) override { r2d::DestroyTexture(t); }
    TexHandle WrapGlTexture(unsigned glName) override { return glName; }   // render2d's ids are GL names
    void Begin() override {}
    void DrawTriangles(TexHandle t, const GuiVertex* v, int count, GuiBlend blend) override {
        m_verts.resize(static_cast<std::size_t>(count));
        for (std::size_t i = 0; i < m_verts.size(); ++i) {
            const auto& vertex = v[i];
            m_verts[i] = {vertex.x, vertex.y, vertex.u, vertex.v,
                          vertex.rgba[0], vertex.rgba[1], vertex.rgba[2], vertex.rgba[3]};
        }
        r2d::DrawTriangles(t, m_verts.data(), count, blend == GuiBlend::Additive ? 1 : 0);
    }
    void End() override {}

private:
    std::vector<r2d::Vert> m_verts;
};

} // namespace gui
