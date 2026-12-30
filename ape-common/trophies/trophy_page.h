#pragma once
// The Trophies page of every game: what is on it, where, and how it moves (docs/TROPHIES.md). The game's side draws it
// (Painter) and passes its input: Bentley's Hackpack and Sly 4 through ape gui (trophy_ui.cpp), Sly 1, 2 and 3 through
// pictures of their own (sly_page.cpp). Sizes are units of a picture 720 high.
#include <cstdint>
#include <string>
#include <vector>

#include "trophies.h"

namespace ape::trophies::page {

struct Colour {
    uint8_t r, g, b, a;
};
class Painter {
public:
    virtual ~Painter() = default;
    virtual void rect(float x0, float y0, float x1, float y1, Colour c) = 0;
    virtual void box(float x0, float y0, float x1, float y1, float radius, Colour c) = 0;
    virtual void text(const std::string& s, float x, float y, float size, Colour c) = 0;   // (x, y): its left top; size: a line
    virtual float width(const std::string& s, float size) = 0;
    virtual void cup(Grade g, float x, float y, float size, uint8_t alpha) = 0;
    virtual void icon(const Trophy& t, bool earned, float x, float y, float size) = 0;
    virtual float setPicture(float x, float y, float w, float h) = 0;                      // the width it took; 0: there is none
    virtual float back(float x, float y, float size, bool draw) = 0;                       // the Back button's sign: its width
};

// The whole picture, and the part of it where nothing covers the page (a phone's on-screen buttons lie at the sides
// and at the top): the page is as wide as fits there.
struct Room {
    float left = 0, top = 0, right = 1280, bottom = 720;
    float freeLeft = 0, freeTop = 0, freeRight = 1280;
};
// The mouse or a finger, in units; x, y anywhere outside when there is none.
struct Pointer {
    float x = 0, y = 0;
    bool moved = false, held = false, clicked = false, back = false;   // back: the right button
    int wheel = 0;                                                     // up is positive
};

inline constexpr int kVisibleRows = 6;

void open();
void close();
bool isOpen();
int rowCount();
int top();
void focus(int row);              // (tests, screenshots)
bool move(int rows);              // the pad and the keys: whether the focus moved
bool pointer(const Pointer& p);   // false: it closed the page
void draw(Painter& painter, const Room& room);
void drawEvery(Painter& painter, const Room& room);   // all of the rows, a page after the other (what a drawing will need)

// Masks (n x n, 0..255): a box's left top corner, the grade cup (bowl, handles, stem, base); the cup's colour.
std::vector<uint8_t> cornerMask(int n);
std::vector<uint8_t> cupMask(int n);
Colour gradeColour(Grade g, uint8_t alpha);

}  // namespace ape::trophies::page
