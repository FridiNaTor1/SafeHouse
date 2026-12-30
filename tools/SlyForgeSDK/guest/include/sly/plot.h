#pragma once
#ifdef __wasm32__
#include <sly/commands.h>
#endif

namespace sly::atlas {
// Retained until replaced or unmounted. Coordinates are 640 x 448 HUD pixels.
// No paths, game pointers or graphics handles cross the module boundary.
inline constexpr unsigned Draw = 330, MaxMarks = 62;
struct Mark {
    short x, y, a, b, c, d;
    unsigned rgba;
};
struct Plot {
    unsigned count, reserved;
    unsigned long long imageHandle, sheetHandle;
    Mark marks[MaxMarks];
    void reset() { count=0; reserved=0; imageHandle=sheetHandle=0; }
    bool add(int x,int y,int a,int b,int c,int d,unsigned rgba) {
        if (count==MaxMarks) return false;
        marks[count++]={short(x),short(y),short(a),short(b),short(c),short(d),rgba};
        return true;
    }
    bool image(int x,int y,int w,int h,unsigned long long handle) {
        if (!handle || imageHandle || !add(x,y,w,h,-4,0,0xffffffffu)) return false;
        imageHandle=handle;
        return true;
    }
    // Select a tile in a regular PNG sheet, top left first. One sheet per plot.
    bool sprite(int x,int y,int w,int h,unsigned long long handle,unsigned frame,unsigned columns,unsigned rows) {
        if (!handle || (sheetHandle && sheetHandle!=handle) || columns>8 || rows>8 ||
            frame>=columns*rows || !add(x,y,w,h,-5,int((columns<<10)|(rows<<6)|frame),0xffffffffu))
            return false;
        sheetHandle=handle;
        return true;
    }
    bool rect(int x,int y,int w,int h,unsigned rgba) {return add(x,y,w,h,-1,0,rgba);}
    bool line(int x,int y,int u,int v,int width,unsigned rgba) {return add(x,y,u,v,-2,width,rgba);}
    bool circle(int x,int y,int r,int width,unsigned rgba) {return add(x,y,r,width,-3,0,rgba);}
    bool tri(int x,int y,int u,int v,int a,int b,unsigned rgba) {return add(x,y,u,v,a,b,rgba);}
#ifdef __wasm32__
    int submit() const {
        command::Ticket ticket{};
        return command::request(Draw,this,24+count*sizeof(Mark),ticket);
    }
#endif
};
static_assert(sizeof(Mark)==16 && sizeof(Plot)==1016);
}
