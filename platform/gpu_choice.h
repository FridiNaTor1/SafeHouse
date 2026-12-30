#pragma once
// Laptops with two graphics chips: Windows starts a program on the built-in one unless it asks for the other. NVIDIA's and
// AMD's drivers look for these two names in the program itself. Include it in one source file of each program with a
// window. (Windows' Settings > Display > Graphics has a choice per program, too.)
#ifdef _WIN32
extern "C" {
__declspec(dllexport) unsigned long NvOptimusEnablement = 1;
__declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;
}
#endif
