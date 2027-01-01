#pragma once
// Older Vulkan devices: what the renderer (gl_vulkan.cpp) records with, made from what such a device has. The renderer
// is written for dynamic rendering, synchronization2, the extended dynamic state and timeline semaphores (Vulkan 1.3, or
// their extensions). A driver without one of them (Mali-G52 on its 2021-2022 drivers, NVIDIA Kepler on the 470 branch)
// gets a replacement behind the same entry point of cane::vk:
// - kRendering: vkCmdBeginRendering as a render pass object and a framebuffer, both made on first use and kept (a render
//   pass per formats, samples, load / store operations and layouts; a framebuffer per image views), and
//   VkPipelineRenderingCreateInfo as the compatible render pass.
// - kSync2: vkCmdPipelineBarrier2 as vkCmdPipelineBarrier, the barriers' stages joined.
// - kDynamicState: the cull mode, front face, depth and stencil state noted as they are set; each draw binds the
//   pipeline made for their values (made on first use, kept with the pipeline it belongs to).
// - kTimeline: a count of fences, one a submission.
// - kFixedArrays (no descriptor indexing): the programs' unbounded texture arrays as arrays of arraySize, changed in
//   their SPIR-V (the renderer then gives each draw a small set of its own textures).
// Installed only for what the device lacks: with no bit set nothing here runs and every entry point is the driver's own.
#include "vk_loader.h"

#include <cstdint>
#include <string>

namespace cane::vk::compat {

enum : uint32_t { kRendering = 1, kSync2 = 2, kDynamicState = 4, kTimeline = 8, kFixedArrays = 16 };
struct Setup
{
    uint32_t need = 0;
    bool storeNone = false;     // VK_ATTACHMENT_STORE_OP_NONE may be used (VK_EXT_load_store_op_none); else STORE
    bool depthResolve = false;  // a multisampled depth image can be resolved (vkCreateRenderPass2, sample zero)
    bool depthResolveAlone = false;   // (independentResolveNone: without the stencil)
    bool geometry = false;       // the device has geometry shaders (kSync2: else a barrier must not name their stage)
    uint32_t arraySize = 0;     // (kFixedArrays)
    void (*fatal)(const char* what, int result) = nullptr;
};
// Before LoadDevice: what it is to put behind the missing entry points (need 0: nothing).
void Prepare(const Setup& setup);
// (LoadDevice) the replacements over the entry points loaded from the device; false and the name of one it needs itself.
bool Install(VkDevice device, std::string* error);
// Before vkDestroyDevice: everything made here.
void Shutdown(VkDevice device);
// "render passes, barriers, pipeline state, fences": what is replaced, for the log ("" nothing).
std::string Describe();

}  // namespace cane::vk::compat
