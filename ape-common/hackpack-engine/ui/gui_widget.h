#pragma once

#include "../../gui/gui_widget.h"

namespace gui {

void Prompt_RecordHit(const PromptHit& hit);
bool Prompt_Icon(uint32_t ch, PromptIcon* out, bool mouseOrbit);
void Prompt_Update();   // once per frame: the last used device (pad family / keyboard)
// touch play (game/touch.cpp): the PS3's own glyphs (the prompts name the buttons the screen's controls show), and every
// text line with a button glyph drawn this frame recorded with its box in GUI space and the PS3 buttons it names
// (ape::PadButton bits), so a tap on a prompt presses its button
void Prompt_SetTouch(bool on);
bool Prompt_Touch();
void Prompt_SetRecording(bool on);   // (off while the touch controls draw their own labels)
// the hits of the frame drawn last; Prompt_EndFrame makes this frame's the last one
const std::vector<PromptHit>& Prompt_Hits();
uint32_t Prompt_MouseButtons(uint32_t allowed);
void Prompt_EndFrame();
uint32_t Prompt_GlyphButtons(uint32_t ch);   // a FontButtons glyph's pad buttons, 0 if none
std::string Prompt_Debug();                // counters for the touch log

} // namespace gui
