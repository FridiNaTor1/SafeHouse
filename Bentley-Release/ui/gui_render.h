#pragma once
// The GUI's render interface: the 2D/GUI pass. Everything the GUI system draws (the H6I scenes' images and text, the
// legal screens, the screen fades, the controller prompt icons) goes through GuiRenderer, so the render layer (hp-render's
// agl, Bentley-Release/agl/) can take the GUI pass over by installing its own implementation with SetRenderer(); until
// then the default one draws through render2d (game/render2d.h, OpenGL 3.3).
//
// Space: the PS3's 1280x720 GUI space (the game's 2D frames), letterboxed 16:9 by the backend. Vertices are already
// transformed (the widget tree's affine transforms and the HUD's 3D anchors are resolved on the CPU, ui/gui_widget.cpp);
// a backend only rasterises textured, vertex-coloured triangles.
#include <cstdint>
#include <vector>

namespace gui {

using TexHandle = uint32_t;   // 0 = white (untextured)

struct GuiVertex {
    float x, y;        // 1280x720 GUI pixels, y down
    float u, v;        // texture coordinates (0..1, v down: row 0 of the RGBA data at v = 0)
    uint8_t rgba[4];   // multiplied with the texture
};

enum class GuiBlend : uint8_t { Alpha = 0, Additive = 1 };

class GuiRenderer {
public:
    virtual ~GuiRenderer() = default;
    // RGBA8, rows top to bottom
    virtual TexHandle CreateTexture(int width, int height, const uint8_t* rgba) = 0;
    virtual void DestroyTexture(TexHandle t) = 0;
    // a GL texture made elsewhere (the controller prompt atlases, platform/button_prompts.h); 0 if the backend can't
    virtual TexHandle WrapGlTexture(unsigned glName) = 0;
    // the GUI pass of a frame: after the scene (3D) and before the present
    virtual void Begin() = 0;
    virtual void DrawTriangles(TexHandle t, const GuiVertex* v, int count, GuiBlend blend) = 0;
    virtual void End() = 0;
};

GuiRenderer& Renderer();
void SetRenderer(GuiRenderer* r);   // nullptr: back to the render2d one

// The visible GUI space on a window that is not 16:9 (Game_Draw sets it each frame): 1280x720 stays the centred 16:9
// area and the window shows (sx, sy) times as much around it (the 3D HUD's texts follow the HUD camera to the window's
// sides); full-screen layers (the screen fade) cover ScreenRect.
void SetScreenScale(float sx, float sy);
void ScreenRect(float* x0, float* y0, float* x1, float* y1);

// a quad helper: corners TL, TR, BL, BR
void DrawQuad(TexHandle t, const GuiVertex q[4], GuiBlend blend = GuiBlend::Alpha);
// an axis-aligned rectangle
void DrawRect(TexHandle t, float x0, float y0, float x1, float y1, const uint8_t rgba[4], float u0 = 0, float v0 = 0,
              float u1 = 1, float v1 = 1, GuiBlend blend = GuiBlend::Alpha);

} // namespace gui
