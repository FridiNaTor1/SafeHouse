#pragma once

// Called in the native UI pass, alongside the controls overlay. The pause
// wheel retains ownership of navigation, input and the game clock.
void DrawGraphicsPause(int width, int height);
