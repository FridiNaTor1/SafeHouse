#pragma once

// (the Wii U) Vertices and tables copied into the GPU's buffers by the game thread and the helpers together. Each piece's
// lines are flushed from the cache of the core that wrote them; the GPU is told once per buffer (StreamDone).
#ifdef __WIIU__
#include "passhelpers.h"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace CaneWiiU   // (gl_gx2.cpp)
{
void* StreamBegin(unsigned buffer, size_t cb);   // new memory for the whole buffer; null: not possible
void StreamCopy(void* dst, const void* src, size_t cb);
void StreamDone(unsigned buffer);
void DrawIndirectFrom(const void* commands, int c);
// A run of the scene pass by its state's number (gl_gx2.cpp): RunDraw draws it with the state's kept commands, or
// returns false: then set and drawn with GL calls, and noted with RunNote, which the runs after it follow on.
struct RUNSTATE
{
    unsigned key;             // (the state, the glob program, the winding)
    unsigned vao, tex;        // (tex: 0 when not textured)
    const int* aloc;          // fTextured, icolor, ate, atst, aref (float), afailMode, fFogBlack
    unsigned progPlain;       // the program without discards when this run needs none but is drawn with the other, or 0
    uint32_t vals;            // the seven values, 4 bits each and 8 for aref (RunVals)
    unsigned tex2;            // the second pass's texture (unit 3) when the run draws two passes in one, or 0
};
constexpr uint32_t RunVals(unsigned fTextured, unsigned icolor, unsigned ate, unsigned atst, unsigned aref, unsigned afail, unsigned fFogBlack)
{
    return (fTextured & 15) | (icolor & 15) << 4 | (ate & 15) << 8 | (atst & 15) << 12 | (aref & 255) << 16 | (afail & 15) << 24 | (fFogBlack & 15) << 28;
}
bool RunDraw(const RUNSTATE& r, const void* commands, int c);
void RunNote(const RUNSTATE& r);
void RunLeave();              // (something else draws next)
}

struct STREAMCOPIES
{
    struct JOB { uint8_t* pbDst; const uint8_t* pbSrc; size_t cb; };
    std::vector<JOB> ajob;
    void Add(void* pvDst, const void* pvSrc, size_t cb)
    {
        constexpr size_t CB_PIECE = 8192;
        for (size_t o = 0; o < cb; o += CB_PIECE)
            ajob.push_back({static_cast<uint8_t*>(pvDst) + o, static_cast<const uint8_t*>(pvSrc) + o, std::min(CB_PIECE, cb - o)});
    }
    void Run()
    {
        if (!ajob.empty())
            PassHelpers().ForBlocks(ajob.size(), 2, [this](size_t iFirst, size_t iLim) {
                for (size_t i = iFirst; i < iLim; ++i) CaneWiiU::StreamCopy(ajob[i].pbDst, ajob[i].pbSrc, ajob[i].cb);
            });
        ajob.clear();
    }
};
#endif
