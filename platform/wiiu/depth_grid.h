#pragma once
// The picture's depth after its solid objects, as a coarse grid the CPU can look at (gl_gx2.cpp): 80 x 45 tiles, each with
// the farthest depth of its 16 x 16 pixels. The GPU makes it; it is read a picture or two later, when the GPU is done with
// it, so nothing waits. render.cpp leaves out the objects that were behind everything there (HIDDENTEST).
#include <cstdint>
namespace CaneWiiU
{
struct DEPTHGRID
{
    static constexpr int DX = 80, DY = 45;
    float m[16];         // the picture's world -> clip matrix (columns)
    float pos[3];        // and its camera
    uint32_t frame;      // the picture's number
    float az[DY][DX];    // row 0 at the bottom, reversed depth: 0 is infinitely far
};
// (in the middle of a pass into the frame: draws the grid, the pass's target and states set again after)
void DepthGridCapture(const float* pmat, const float* ppos);
// The newest one done, not older than three pictures; nullptr: none
const DEPTHGRID* DepthGridNewest();
}
