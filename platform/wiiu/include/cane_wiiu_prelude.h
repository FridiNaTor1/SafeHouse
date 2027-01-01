// Included first in every Wii U source file (wiiu/Makefile: -include).
//
// __builtin_trap() becomes a call: GCC turns `if (x) __builtin_trap();` into a conditional trap instruction (tw),
// which Cemu does not take as a no-op when its condition is false, so the thread stops there. libstdc++ 16 puts one
// in every shared_ptr copy (the use count's overflow check, shared_ptr_base.h _S_chk).
#pragma once
#define CANE_PAIRED_SINGLES 1   // (glm's 4x4 product, type_mat4x4.inl)
#ifdef __cplusplus
extern "C"
#endif
    __attribute__((noreturn, cold)) void cane_wiiu_trap(void);
#define __builtin_trap() cane_wiiu_trap()

// The game's prefetches (written for the Switch's CPU) can be switched off while it runs: gl_gx2.cpp's Present measures
// whether they pay here. The Espresso waits for one memory line at a time or little more, so a prefetch can cost as much
// as the miss it was to hide.
#ifdef __cplusplus
namespace CaneWiiU
{
extern bool g_fPrefetchOff;
extern volatile bool g_fStepRunning;   // (the step thread at work now; g_fStepBusy: until the drawing has waited for it)
extern bool g_fStepBusy;   // (wiiu_runtime.h: the game's step beside the drawing)
bool OnStepThread();
void NextThreadOnCore(int core);   // (the next thread this thread makes, std::thread or pthread, lives on that core)
void LogXfWorlds(unsigned c, unsigned cwalked, unsigned cmade, unsigned clist);
void StartStep(void (*pfn)());
void WaitStep();
bool SwitchOn(const char* name);
bool PadsIdle();   // (glfw_wiiu.cpp: nothing pressed or moved on the pads for a few frames, the state the next step reads)
extern volatile bool g_fSoundRests, g_fMixerRests;   // (the HOME menu: the sound's two threads idle)
extern unsigned g_acSoundDir[3];       // (the effects' direction updates: ahead, to a side, behind; for the log)
extern volatile int g_nSpeakers;    // (audio_wiiu.cpp: the console's sound setting: 0 surround, 1 mono, 2 stereo; -1 not read yet)
extern volatile unsigned g_usLateWait;     // (render.cpp finishShadow2)
extern volatile unsigned g_usBesideWait;   // (game.cpp: the drawing's wait for the lighting beside it, logged by Present)
extern volatile unsigned g_acHelperBlocks[4];   // (passhelpers.h: the blocks each thread did, the game thread first)
}
inline __attribute__((always_inline)) void CaneWiiUPrefetch(const volatile void* p)
{
    if (!CaneWiiU::g_fPrefetchOff) __asm__ volatile("dcbt 0,%0" : : "r"(p));
}
#define __builtin_prefetch(p, ...) CaneWiiUPrefetch(p)
#endif
