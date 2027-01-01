// Replacements for the newer Vulkan features on older devices: see vk_compat.h.
#include "vk_compat.h"

#include <algorithm>
#include <array>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace cane::vk::compat {
namespace {

Setup g_setup;
VkDevice g_dev = VK_NULL_HANDLE;
#define CANE_COMPAT_CORE(X) \
    X(vkCmdPipelineBarrier) X(vkCreateRenderPass) X(vkCmdBeginRenderPass) X(vkCmdEndRenderPass)
#define CANE_COMPAT_DECLARE(name) PFN_##name p_##name = nullptr;
CANE_COMPAT_CORE(CANE_COMPAT_DECLARE)
// (the driver's own behind a replaced entry point)
#define CANE_COMPAT_WRAPPED(X) \
    X(vkCreateImage) X(vkDestroyImage) X(vkCreateImageView) X(vkDestroyImageView) X(vkCreateGraphicsPipelines) \
    X(vkDestroyPipeline) X(vkCreateShaderModule) X(vkDestroyShaderModule) X(vkBeginCommandBuffer) X(vkCmdBindPipeline) X(vkCmdDraw) \
    X(vkCmdDrawIndexed) X(vkCmdDrawIndirect) X(vkCmdDrawIndexedIndirect) X(vkCreateSemaphore) X(vkDestroySemaphore) X(vkQueueSubmit)
CANE_COMPAT_WRAPPED(CANE_COMPAT_DECLARE)
#undef CANE_COMPAT_DECLARE

void Check(const char* what, VkResult r)
{
    if (r == VK_SUCCESS) return;
    if (g_setup.fatal) g_setup.fatal(what, int(r));
}

// ------------------------------------------------------------------------------------------------ render passes
// The images' samples and the views' formats: a render pass object is made from them, vkCmdBeginRendering names only views.
struct ViewInfo { VkFormat format = VK_FORMAT_UNDEFINED; VkSampleCountFlagBits samples = VK_SAMPLE_COUNT_1_BIT; };
std::mutex g_viewMutex;
std::unordered_map<VkImage, VkSampleCountFlagBits> g_imageSamples;   // (only the multisampled ones)
std::unordered_map<VkImageView, ViewInfo> g_views;

struct PassAttachment
{
    VkFormat format = VK_FORMAT_UNDEFINED;
    VkSampleCountFlagBits samples = VK_SAMPLE_COUNT_1_BIT;
    VkAttachmentLoadOp load = VK_ATTACHMENT_LOAD_OP_LOAD, stencilLoad = VK_ATTACHMENT_LOAD_OP_LOAD;
    VkAttachmentStoreOp store = VK_ATTACHMENT_STORE_OP_STORE, stencilStore = VK_ATTACHMENT_STORE_OP_STORE;
    VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
    bool operator==(const PassAttachment&) const = default;
};
struct PassKey
{
    PassAttachment color, depth;
    bool operator==(const PassKey&) const = default;
};
std::mutex g_passMutex;
std::vector<std::pair<PassKey, VkRenderPass>> g_passes;
struct FramebufferEntry { std::array<VkImageView, 3> views{}; VkRenderPass pass = VK_NULL_HANDLE; uint32_t width = 0, height = 0; VkFramebuffer fb = VK_NULL_HANDLE; };
std::vector<FramebufferEntry> g_framebuffers;
std::vector<std::pair<PassKey, VkRenderPass>> g_resolvePasses;

// (the pass any instance with these formats and samples, and any pipeline for them, is compatible with)
PassKey Compatible(PassKey k)
{
    for (PassAttachment* a : {&k.color, &k.depth})
    {
        const bool depth = a == &k.depth;
        const PassAttachment plain{a->format, a->samples};
        *a = plain;
        if (a->format == VK_FORMAT_UNDEFINED) { *a = PassAttachment{}; continue; }
        a->layout = depth ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    }
    return k;
}
// The render pass object of these attachments: one subpass, no layout change (the renderer's barriers around the
// instance do that, as for dynamic rendering), so no dependency is needed either.
VkRenderPass Pass(const PassKey& k)
{
    std::lock_guard<std::mutex> lock(g_passMutex);
    for (const auto& [key, rp] : g_passes)
        if (key == k) return rp;
    VkAttachmentDescription at[2]{};
    VkAttachmentReference cref{VK_ATTACHMENT_UNUSED, VK_IMAGE_LAYOUT_UNDEFINED}, dref = cref;
    uint32_t n = 0;
    const auto add = [&](const PassAttachment& a, VkAttachmentReference& ref) {
        if (a.format == VK_FORMAT_UNDEFINED) return;
        ref = {n, a.layout};
        VkAttachmentDescription& d = at[n++];
        d.format = a.format;
        d.samples = a.samples;
        d.loadOp = a.load, d.storeOp = a.store;
        d.stencilLoadOp = a.stencilLoad, d.stencilStoreOp = a.stencilStore;
        d.initialLayout = d.finalLayout = a.layout;
    };
    add(k.color, cref);
    add(k.depth, dref);
    VkSubpassDescription sd{};
    sd.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    if (k.color.format != VK_FORMAT_UNDEFINED) sd.colorAttachmentCount = 1, sd.pColorAttachments = &cref;
    if (k.depth.format != VK_FORMAT_UNDEFINED) sd.pDepthStencilAttachment = &dref;
    VkRenderPassCreateInfo ci{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    ci.attachmentCount = n;
    ci.pAttachments = at;
    ci.subpassCount = 1;
    ci.pSubpasses = &sd;
    VkRenderPass rp = VK_NULL_HANDLE;
    Check("vkCreateRenderPass", p_vkCreateRenderPass(g_dev, &ci, nullptr, &rp));
    g_passes.push_back({k, rp});
    return rp;
}
// (BlitDepth) a multisampled depth image resolved into a single-sampled one by an empty pass
VkRenderPass ResolvePass(const PassKey& k)
{
    std::lock_guard<std::mutex> lock(g_passMutex);
    for (const auto& [key, rp] : g_resolvePasses)
        if (key == k) return rp;
    VkAttachmentDescription2 at[2]{{VK_STRUCTURE_TYPE_ATTACHMENT_DESCRIPTION_2}, {VK_STRUCTURE_TYPE_ATTACHMENT_DESCRIPTION_2}};
    for (VkAttachmentDescription2& d : at)
    {
        d.format = k.depth.format;
        d.samples = &d == at ? k.depth.samples : VK_SAMPLE_COUNT_1_BIT;
        d.loadOp = d.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        d.storeOp = d.stencilStoreOp = VK_ATTACHMENT_STORE_OP_STORE;
        d.initialLayout = d.finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    }
    const VkImageAspectFlags aspect = VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT;
    const VkAttachmentReference2 ref{VK_STRUCTURE_TYPE_ATTACHMENT_REFERENCE_2, nullptr, 0, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, aspect};
    const VkAttachmentReference2 to{VK_STRUCTURE_TYPE_ATTACHMENT_REFERENCE_2, nullptr, 1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, aspect};
    VkSubpassDescriptionDepthStencilResolve rs{VK_STRUCTURE_TYPE_SUBPASS_DESCRIPTION_DEPTH_STENCIL_RESOLVE};
    rs.depthResolveMode = VK_RESOLVE_MODE_SAMPLE_ZERO_BIT;
    rs.stencilResolveMode = g_setup.depthResolveAlone ? VK_RESOLVE_MODE_NONE : VK_RESOLVE_MODE_SAMPLE_ZERO_BIT;
    rs.pDepthStencilResolveAttachment = &to;
    VkSubpassDescription2 sd{VK_STRUCTURE_TYPE_SUBPASS_DESCRIPTION_2, &rs};
    sd.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sd.pDepthStencilAttachment = &ref;
    VkRenderPassCreateInfo2 ci{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO_2};
    ci.attachmentCount = 2;
    ci.pAttachments = at;
    ci.subpassCount = 1;
    ci.pSubpasses = &sd;
    VkRenderPass rp = VK_NULL_HANDLE;
    Check("vkCreateRenderPass2 (depth resolve)", vkCreateRenderPass2(g_dev, &ci, nullptr, &rp));
    g_resolvePasses.push_back({k, rp});
    return rp;
}
VkFramebuffer Framebuffer(const std::array<VkImageView, 3>& views, uint32_t n, VkRenderPass compatible, uint32_t width, uint32_t height)
{
    std::lock_guard<std::mutex> lock(g_passMutex);
    for (const FramebufferEntry& e : g_framebuffers)
        if (e.views == views && e.pass == compatible && e.width == width && e.height == height) return e.fb;
    VkFramebufferCreateInfo ci{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
    ci.renderPass = compatible;
    ci.attachmentCount = n;
    ci.pAttachments = views.data();
    ci.width = width, ci.height = height, ci.layers = 1;
    FramebufferEntry e{views, compatible, width, height};
    Check("vkCreateFramebuffer", vkCreateFramebuffer(g_dev, &ci, nullptr, &e.fb));
    g_framebuffers.push_back(e);
    return e.fb;
}
ViewInfo InfoOf(VkImageView view)
{
    std::lock_guard<std::mutex> lock(g_viewMutex);
    const auto it = g_views.find(view);
    return it != g_views.end() ? it->second : ViewInfo{};
}
VkAttachmentStoreOp StoreOp(VkAttachmentStoreOp op)
{
    return op == VK_ATTACHMENT_STORE_OP_NONE && !g_setup.storeNone ? VK_ATTACHMENT_STORE_OP_STORE : op;
}

VKAPI_ATTR VkResult VKAPI_CALL CreateImage(VkDevice device, const VkImageCreateInfo* ci, const VkAllocationCallbacks* a, VkImage* image)
{
    const VkResult r = p_vkCreateImage(device, ci, a, image);
    if (r == VK_SUCCESS && ci->samples != VK_SAMPLE_COUNT_1_BIT)
    {
        std::lock_guard<std::mutex> lock(g_viewMutex);
        g_imageSamples[*image] = ci->samples;
    }
    return r;
}
VKAPI_ATTR void VKAPI_CALL DestroyImage(VkDevice device, VkImage image, const VkAllocationCallbacks* a)
{
    {
        std::lock_guard<std::mutex> lock(g_viewMutex);
        g_imageSamples.erase(image);
    }
    p_vkDestroyImage(device, image, a);
}
VKAPI_ATTR VkResult VKAPI_CALL CreateImageView(VkDevice device, const VkImageViewCreateInfo* ci, const VkAllocationCallbacks* a, VkImageView* view)
{
    const VkResult r = p_vkCreateImageView(device, ci, a, view);
    if (r == VK_SUCCESS)
    {
        std::lock_guard<std::mutex> lock(g_viewMutex);
        const auto it = g_imageSamples.find(ci->image);
        g_views[*view] = {ci->format, it != g_imageSamples.end() ? it->second : VK_SAMPLE_COUNT_1_BIT};
    }
    return r;
}
VKAPI_ATTR void VKAPI_CALL DestroyImageView(VkDevice device, VkImageView view, const VkAllocationCallbacks* a)
{
    if (view)
    {
        {
            std::lock_guard<std::mutex> lock(g_viewMutex);
            g_views.erase(view);
        }
        // (a view goes once the frames that used it have retired: so do its framebuffers)
        std::lock_guard<std::mutex> lock(g_passMutex);
        for (size_t i = g_framebuffers.size(); i-- > 0;)
        {
            const FramebufferEntry& e = g_framebuffers[i];
            if (std::find(e.views.begin(), e.views.end(), view) == e.views.end()) continue;
            vkDestroyFramebuffer(device, e.fb, nullptr);
            g_framebuffers[i] = g_framebuffers.back();
            g_framebuffers.pop_back();
        }
    }
    p_vkDestroyImageView(device, view, a);
}
// (a Vulkan 1.1 device without VK_KHR_create_renderpass2: the renderer asks for one only where g_feat.renderPass2 says so)
VKAPI_ATTR VkResult VKAPI_CALL NoRenderPass2(VkDevice, const VkRenderPassCreateInfo2*, const VkAllocationCallbacks*, VkRenderPass*)
{ return VK_ERROR_EXTENSION_NOT_PRESENT; }
VKAPI_ATTR void VKAPI_CALL NoBeginRenderPass2(VkCommandBuffer, const VkRenderPassBeginInfo*, const VkSubpassBeginInfo*) {}
VKAPI_ATTR void VKAPI_CALL NoEndRenderPass2(VkCommandBuffer, const VkSubpassEndInfo*) {}
bool g_openPass = false;   // (the instance begun is a pass: a depth resolve the device cannot do begins none)
VKAPI_ATTR void VKAPI_CALL BeginRendering(VkCommandBuffer cmd, const VkRenderingInfo* ri)
{
    PassKey k;
    std::array<VkImageView, 3> views{};
    VkClearValue clears[3]{};
    uint32_t n = 0;
    if (ri->colorAttachmentCount && ri->pColorAttachments[0].imageView)
    {
        const VkRenderingAttachmentInfo& c = ri->pColorAttachments[0];
        const ViewInfo v = InfoOf(c.imageView);
        k.color.format = v.format, k.color.samples = v.samples;
        k.color.load = c.loadOp, k.color.store = StoreOp(c.storeOp);
        k.color.stencilLoad = VK_ATTACHMENT_LOAD_OP_DONT_CARE, k.color.stencilStore = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        k.color.layout = c.imageLayout;
        clears[n] = c.clearValue;
        views[n++] = c.imageView;
    }
    const VkRenderingAttachmentInfo* d = ri->pDepthAttachment;
    const VkRenderingAttachmentInfo* st = ri->pStencilAttachment;
    bool resolve = false;
    if (d && d->imageView)
    {
        const ViewInfo v = InfoOf(d->imageView);
        k.depth.format = v.format, k.depth.samples = v.samples;
        k.depth.load = d->loadOp, k.depth.store = StoreOp(d->storeOp);
        if (st) k.depth.stencilLoad = st->loadOp, k.depth.stencilStore = StoreOp(st->storeOp);
        k.depth.layout = d->imageLayout;
        clears[n] = d->clearValue;
        if (st) clears[n].depthStencil.stencil = st->clearValue.depthStencil.stencil;
        views[n++] = d->imageView;
        resolve = d->resolveMode != VK_RESOLVE_MODE_NONE && d->resolveImageView;
    }
    g_openPass = n != 0 && !(resolve && !g_setup.depthResolve);
    if (!g_openPass) return;
    if (resolve) views[n++] = d->resolveImageView;
    const VkRenderPass pass = resolve ? ResolvePass(k) : Pass(k);
    VkRenderPassBeginInfo bi{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    bi.renderPass = pass;
    bi.framebuffer = Framebuffer(views, n, resolve ? pass : Pass(Compatible(k)), ri->renderArea.offset.x + ri->renderArea.extent.width,
                                 ri->renderArea.offset.y + ri->renderArea.extent.height);
    bi.renderArea = ri->renderArea;
    bi.clearValueCount = n;
    bi.pClearValues = clears;
    p_vkCmdBeginRenderPass(cmd, &bi, VK_SUBPASS_CONTENTS_INLINE);
}
VKAPI_ATTR void VKAPI_CALL EndRendering(VkCommandBuffer cmd)
{
    if (g_openPass) p_vkCmdEndRenderPass(cmd);
    g_openPass = false;
}

// ------------------------------------------------------------------------------------------------ barriers
VkPipelineStageFlags Stages(VkPipelineStageFlags2 s2)
{
    VkPipelineStageFlags s = VkPipelineStageFlags(s2 & 0xFFFFFFFFull);
    if (s2 & (VK_PIPELINE_STAGE_2_COPY_BIT | VK_PIPELINE_STAGE_2_RESOLVE_BIT | VK_PIPELINE_STAGE_2_BLIT_BIT | VK_PIPELINE_STAGE_2_CLEAR_BIT))
        s |= VK_PIPELINE_STAGE_TRANSFER_BIT;
    if (s2 & (VK_PIPELINE_STAGE_2_INDEX_INPUT_BIT | VK_PIPELINE_STAGE_2_VERTEX_ATTRIBUTE_INPUT_BIT)) s |= VK_PIPELINE_STAGE_VERTEX_INPUT_BIT;
    if (s2 & VK_PIPELINE_STAGE_2_PRE_RASTERIZATION_SHADERS_BIT) s |= VK_PIPELINE_STAGE_ALL_GRAPHICS_BIT;
    if (!g_setup.geometry) s &= ~VkPipelineStageFlags(VK_PIPELINE_STAGE_GEOMETRY_SHADER_BIT);
    return s;
}
VkAccessFlags Access(VkAccessFlags2 a2)
{
    VkAccessFlags a = VkAccessFlags(a2 & 0xFFFFFFFFull);
    if (a2 & (VK_ACCESS_2_SHADER_SAMPLED_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_READ_BIT)) a |= VK_ACCESS_SHADER_READ_BIT;
    if (a2 & VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT) a |= VK_ACCESS_SHADER_WRITE_BIT;
    return a;
}
// (one vkCmdPipelineBarrier for the whole batch: its stages are the union of the barriers', never less than asked for)
VKAPI_ATTR void VKAPI_CALL PipelineBarrier2(VkCommandBuffer cmd, const VkDependencyInfo* di)
{
    VkPipelineStageFlags src = 0, dst = 0;
    static thread_local std::vector<VkMemoryBarrier> memory;
    static thread_local std::vector<VkBufferMemoryBarrier> buffers;
    static thread_local std::vector<VkImageMemoryBarrier> images;
    memory.clear(), buffers.clear(), images.clear();
    for (uint32_t i = 0; i < di->memoryBarrierCount; ++i)
    {
        const VkMemoryBarrier2& m = di->pMemoryBarriers[i];
        src |= Stages(m.srcStageMask), dst |= Stages(m.dstStageMask);
        memory.push_back({VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, Access(m.srcAccessMask), Access(m.dstAccessMask)});
    }
    for (uint32_t i = 0; i < di->bufferMemoryBarrierCount; ++i)
    {
        const VkBufferMemoryBarrier2& m = di->pBufferMemoryBarriers[i];
        src |= Stages(m.srcStageMask), dst |= Stages(m.dstStageMask);
        buffers.push_back({VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER, nullptr, Access(m.srcAccessMask), Access(m.dstAccessMask),
                           m.srcQueueFamilyIndex, m.dstQueueFamilyIndex, m.buffer, m.offset, m.size});
    }
    for (uint32_t i = 0; i < di->imageMemoryBarrierCount; ++i)
    {
        const VkImageMemoryBarrier2& m = di->pImageMemoryBarriers[i];
        src |= Stages(m.srcStageMask), dst |= Stages(m.dstStageMask);
        images.push_back({VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, nullptr, Access(m.srcAccessMask), Access(m.dstAccessMask), m.oldLayout,
                          m.newLayout, m.srcQueueFamilyIndex, m.dstQueueFamilyIndex, m.image, m.subresourceRange});
    }
    p_vkCmdPipelineBarrier(cmd, src ? src : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, dst ? dst : VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                           di->dependencyFlags, uint32_t(memory.size()), memory.data(), uint32_t(buffers.size()), buffers.data(),
                           uint32_t(images.size()), images.data());
}

// ------------------------------------------------------------------------------------------------ pipelines
struct FixedState
{
    VkCullModeFlags cull = VK_CULL_MODE_NONE;
    VkFrontFace front = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    VkBool32 depthTest = VK_FALSE, depthWrite = VK_FALSE, stencilTest = VK_FALSE, boundsTest = VK_FALSE;
    VkCompareOp depthCompare = VK_COMPARE_OP_ALWAYS;
    struct Face { VkStencilOp fail = VK_STENCIL_OP_KEEP, pass = VK_STENCIL_OP_KEEP, depthFail = VK_STENCIL_OP_KEEP; VkCompareOp compare = VK_COMPARE_OP_ALWAYS; } face[2];
    // (the values a pipeline is made for; what a disabled test ignores counts as its default, so it makes no second one)
    uint64_t Key() const
    {
        uint64_t k = uint64_t(cull & 3) | uint64_t(front & 1) << 2 | uint64_t(boundsTest ? 1 : 0) << 3;
        if (depthTest) k |= uint64_t(1) << 4 | uint64_t(depthWrite ? 1 : 0) << 5 | uint64_t(depthCompare & 7) << 6;
        if (stencilTest)
        {
            k |= uint64_t(1) << 9;
            for (unsigned i = 0; i < 2; ++i)
                k |= (uint64_t(face[i].fail & 7) | uint64_t(face[i].pass & 7) << 3 | uint64_t(face[i].depthFail & 7) << 6 |
                      uint64_t(face[i].compare & 7) << 9) << (10 + 12 * i);
        }
        return k;
    }
};
// A pipeline as asked for, and the ones made of it. Its VkPipeline handle is this object's address: only
// vkCmdBindPipeline and vkDestroyPipeline see it, both replaced here.
struct Template
{
    std::vector<VkPipelineShaderStageCreateInfo> stages;
    std::vector<VkSpecializationInfo> specs;
    std::vector<std::vector<VkSpecializationMapEntry>> specEntries;
    std::vector<std::vector<uint8_t>> specData;
    std::vector<VkVertexInputBindingDescription> bindings;
    std::vector<VkVertexInputAttributeDescription> attributes;
    VkPipelineVertexInputStateCreateInfo vi{};
    VkPipelineInputAssemblyStateCreateInfo ia{};
    VkPipelineViewportStateCreateInfo vp{};
    VkPipelineRasterizationStateCreateInfo rs{};
    VkPipelineRasterizationProvokingVertexStateCreateInfoEXT pv{};
    VkPipelineMultisampleStateCreateInfo ms{};
    VkPipelineDepthStencilStateCreateInfo ds{};
    std::vector<VkPipelineColorBlendAttachmentState> blends;
    VkPipelineColorBlendStateCreateInfo cb{};
    std::vector<VkDynamicState> dynamic;
    VkPipelineDynamicStateCreateInfo dy{};
    VkGraphicsPipelineCreateInfo ci{};
    VkPipelineCache cache = VK_NULL_HANDLE;
    bool cull = false, front = false, depth = false, stencil = false, bounds = false;   // (which of the states it left open)
    std::vector<std::pair<uint64_t, VkPipeline>> made;
};
std::mutex g_pipeMutex;
std::unordered_map<VkShaderModule, uint32_t> g_moduleUses;   // (a module goes only after the templates made from it)
std::unordered_set<VkShaderModule> g_moduleGone;             // (destroyed by the renderer, still used by one)

Template* TemplateOf(VkPipeline p) { return (Template*)(uintptr_t)p; }
bool OldDynamicState(VkDynamicState d)
{
    return d < VK_DYNAMIC_STATE_CULL_MODE || d > VK_DYNAMIC_STATE_STENCIL_OP;
}
std::unique_ptr<Template> MakeTemplate(const VkGraphicsPipelineCreateInfo& ci, VkPipelineCache cache)
{
    auto t = std::make_unique<Template>();
    t->cache = cache;
    t->stages.assign(ci.pStages, ci.pStages + ci.stageCount);
    t->specs.resize(ci.stageCount), t->specEntries.resize(ci.stageCount), t->specData.resize(ci.stageCount);
    for (uint32_t i = 0; i < ci.stageCount; ++i)
        if (const VkSpecializationInfo* s = ci.pStages[i].pSpecializationInfo)
        {
            t->specEntries[i].assign(s->pMapEntries, s->pMapEntries + s->mapEntryCount);
            const auto* p = static_cast<const uint8_t*>(s->pData);
            t->specData[i].assign(p, p + s->dataSize);
            t->specs[i] = {s->mapEntryCount, t->specEntries[i].data(), s->dataSize, t->specData[i].data()};
            t->stages[i].pSpecializationInfo = &t->specs[i];
        }
    t->vi = *ci.pVertexInputState;
    t->bindings.assign(t->vi.pVertexBindingDescriptions, t->vi.pVertexBindingDescriptions + t->vi.vertexBindingDescriptionCount);
    t->attributes.assign(t->vi.pVertexAttributeDescriptions, t->vi.pVertexAttributeDescriptions + t->vi.vertexAttributeDescriptionCount);
    t->vi.pVertexBindingDescriptions = t->bindings.data();
    t->vi.pVertexAttributeDescriptions = t->attributes.data();
    t->ia = *ci.pInputAssemblyState;
    t->vp = *ci.pViewportState;
    t->rs = *ci.pRasterizationState;
    // (the one structure the renderer chains here)
    if (const auto* p = static_cast<const VkBaseInStructure*>(t->rs.pNext);
        p && p->sType == VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_PROVOKING_VERTEX_STATE_CREATE_INFO_EXT)
    {
        t->pv = *reinterpret_cast<const VkPipelineRasterizationProvokingVertexStateCreateInfoEXT*>(p);
        t->pv.pNext = nullptr;
        t->rs.pNext = &t->pv;
    }
    t->ms = *ci.pMultisampleState;
    if (ci.pDepthStencilState) t->ds = *ci.pDepthStencilState;
    else t->ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    t->cb = *ci.pColorBlendState;
    t->blends.assign(t->cb.pAttachments, t->cb.pAttachments + t->cb.attachmentCount);
    t->cb.pAttachments = t->blends.data();
    for (uint32_t i = 0; i < ci.pDynamicState->dynamicStateCount; ++i)
    {
        const VkDynamicState d = ci.pDynamicState->pDynamicStates[i];
        if (OldDynamicState(d)) t->dynamic.push_back(d);
        t->cull |= d == VK_DYNAMIC_STATE_CULL_MODE;
        t->front |= d == VK_DYNAMIC_STATE_FRONT_FACE;
        t->depth |= d == VK_DYNAMIC_STATE_DEPTH_TEST_ENABLE;
        t->stencil |= d == VK_DYNAMIC_STATE_STENCIL_OP;
        t->bounds |= d == VK_DYNAMIC_STATE_DEPTH_BOUNDS_TEST_ENABLE;
    }
    t->dy = *ci.pDynamicState;
    t->dy.dynamicStateCount = uint32_t(t->dynamic.size());
    t->dy.pDynamicStates = t->dynamic.data();
    t->ci = ci;
    t->ci.pStages = t->stages.data();
    t->ci.pVertexInputState = &t->vi;
    t->ci.pInputAssemblyState = &t->ia;
    t->ci.pViewportState = &t->vp;
    t->ci.pRasterizationState = &t->rs;
    t->ci.pMultisampleState = &t->ms;
    t->ci.pDepthStencilState = &t->ds;
    t->ci.pColorBlendState = &t->cb;
    t->ci.pDynamicState = &t->dy;
    std::lock_guard<std::mutex> lock(g_pipeMutex);
    for (const auto& st : t->stages) ++g_moduleUses[st.module];
    return t;
}
VkPipeline PipelineFor(Template& t, const FixedState& s)
{
    const uint64_t key = s.Key();
    for (const auto& [k, p] : t.made)
        if (k == key) return p;
    VkPipelineRasterizationStateCreateInfo rs = t.rs;
    VkPipelineDepthStencilStateCreateInfo ds = t.ds;
    if (t.cull) rs.cullMode = s.cull;
    if (t.front) rs.frontFace = s.front;
    if (t.depth) ds.depthTestEnable = s.depthTest, ds.depthWriteEnable = s.depthTest && s.depthWrite, ds.depthCompareOp = s.depthCompare;
    if (t.stencil)
    {
        ds.stencilTestEnable = s.stencilTest;
        for (unsigned i = 0; i < 2; ++i)
        {
            VkStencilOpState& o = i ? ds.back : ds.front;
            o.failOp = s.face[i].fail, o.passOp = s.face[i].pass, o.depthFailOp = s.face[i].depthFail, o.compareOp = s.face[i].compare;
        }
    }
    if (t.bounds) ds.depthBoundsTestEnable = s.boundsTest;
    VkGraphicsPipelineCreateInfo ci = t.ci;
    ci.pRasterizationState = &rs;
    ci.pDepthStencilState = &ds;
    VkPipeline p = VK_NULL_HANDLE;
    Check("vkCreateGraphicsPipelines", p_vkCreateGraphicsPipelines(g_dev, t.cache, 1, &ci, nullptr, &p));
    t.made.push_back({key, p});
    return p;
}

VKAPI_ATTR VkResult VKAPI_CALL CreateGraphicsPipelines(VkDevice device, VkPipelineCache cache, uint32_t n, const VkGraphicsPipelineCreateInfo* infos,
                                                       const VkAllocationCallbacks* a, VkPipeline* pipelines)
{
    VkResult result = VK_SUCCESS;
    for (uint32_t i = 0; i < n; ++i)
    {
        VkGraphicsPipelineCreateInfo ci = infos[i];
        pipelines[i] = VK_NULL_HANDLE;
        if (const auto* p = static_cast<const VkBaseInStructure*>(ci.pNext);
            (g_setup.need & kRendering) && p && p->sType == VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO)
        {
            const auto& rci = *reinterpret_cast<const VkPipelineRenderingCreateInfo*>(p);
            PassKey k;
            if (rci.colorAttachmentCount) k.color.format = rci.pColorAttachmentFormats[0];
            k.depth.format = rci.depthAttachmentFormat;
            k.color.samples = k.depth.samples = ci.pMultisampleState->rasterizationSamples;
            ci.pNext = rci.pNext;
            ci.renderPass = Pass(Compatible(k));
            ci.subpass = 0;
        }
        if (g_setup.need & kDynamicState)
        {
            // (made when a draw says with which state; the shaders it is made from are the program's, already compiled)
            pipelines[i] = (VkPipeline)(uintptr_t)MakeTemplate(ci, cache).release();
            continue;
        }
        if (const VkResult r = p_vkCreateGraphicsPipelines(device, cache, 1, &ci, a, &pipelines[i]); r != VK_SUCCESS) result = r;
    }
    return result;
}
VKAPI_ATTR void VKAPI_CALL DestroyPipeline(VkDevice device, VkPipeline pipeline, const VkAllocationCallbacks* a)
{
    if (!pipeline) return;
    std::unique_ptr<Template> t(TemplateOf(pipeline));
    for (const auto& [k, p] : t->made) p_vkDestroyPipeline(device, p, a);
    std::lock_guard<std::mutex> lock(g_pipeMutex);
    for (const auto& st : t->stages)
    {
        const auto it = g_moduleUses.find(st.module);
        if (it == g_moduleUses.end() || --it->second) continue;
        g_moduleUses.erase(it);
        if (g_moduleGone.erase(st.module)) p_vkDestroyShaderModule(device, st.module, a);
    }
}
VKAPI_ATTR void VKAPI_CALL DestroyShaderModule(VkDevice device, VkShaderModule module, const VkAllocationCallbacks* a)
{
    {
        std::lock_guard<std::mutex> lock(g_pipeMutex);
        if (g_moduleUses.count(module)) { g_moduleGone.insert(module); return; }
    }
    p_vkDestroyShaderModule(device, module, a);
}

// What each command buffer being recorded was told (one thread records at a time: the renderer's worker, or the game's).
struct CmdState
{
    FixedState fixed;
    Template* pipeline = nullptr;
    VkPipeline bound = VK_NULL_HANDLE;
    bool dirty = false;
};
std::unordered_map<VkCommandBuffer, CmdState> g_cmds;
VkCommandBuffer g_lastCmd = VK_NULL_HANDLE;
CmdState* g_last = nullptr;
CmdState& Cmd(VkCommandBuffer cmd)
{
    if (cmd != g_lastCmd || !g_last) g_last = &g_cmds[cmd], g_lastCmd = cmd;
    return *g_last;
}
VKAPI_ATTR VkResult VKAPI_CALL BeginCommandBuffer(VkCommandBuffer cmd, const VkCommandBufferBeginInfo* bi)
{
    Cmd(cmd) = CmdState{};
    return p_vkBeginCommandBuffer(cmd, bi);
}
VKAPI_ATTR void VKAPI_CALL BindPipeline(VkCommandBuffer cmd, VkPipelineBindPoint point, VkPipeline pipeline)
{
    if (point != VK_PIPELINE_BIND_POINT_GRAPHICS) return p_vkCmdBindPipeline(cmd, point, pipeline);   // (the driver's own)
    CmdState& c = Cmd(cmd);
    c.pipeline = TemplateOf(pipeline);
    c.dirty = true;
}
template <class T> void Set(VkCommandBuffer cmd, T FixedState::*field, T value)
{
    CmdState& c = Cmd(cmd);
    if (c.fixed.*field == value) return;
    c.fixed.*field = value;
    c.dirty = true;
}
VKAPI_ATTR void VKAPI_CALL SetCullMode(VkCommandBuffer cmd, VkCullModeFlags v) { Set(cmd, &FixedState::cull, v); }
VKAPI_ATTR void VKAPI_CALL SetFrontFace(VkCommandBuffer cmd, VkFrontFace v) { Set(cmd, &FixedState::front, v); }
VKAPI_ATTR void VKAPI_CALL SetDepthTestEnable(VkCommandBuffer cmd, VkBool32 v) { Set(cmd, &FixedState::depthTest, v); }
VKAPI_ATTR void VKAPI_CALL SetDepthWriteEnable(VkCommandBuffer cmd, VkBool32 v) { Set(cmd, &FixedState::depthWrite, v); }
VKAPI_ATTR void VKAPI_CALL SetDepthCompareOp(VkCommandBuffer cmd, VkCompareOp v) { Set(cmd, &FixedState::depthCompare, v); }
VKAPI_ATTR void VKAPI_CALL SetStencilTestEnable(VkCommandBuffer cmd, VkBool32 v) { Set(cmd, &FixedState::stencilTest, v); }
VKAPI_ATTR void VKAPI_CALL SetDepthBoundsTestEnable(VkCommandBuffer cmd, VkBool32 v) { Set(cmd, &FixedState::boundsTest, v); }
VKAPI_ATTR void VKAPI_CALL SetStencilOp(VkCommandBuffer cmd, VkStencilFaceFlags faces, VkStencilOp fail, VkStencilOp pass, VkStencilOp depthFail,
                                        VkCompareOp compare)
{
    CmdState& c = Cmd(cmd);
    for (unsigned i = 0; i < 2; ++i)
        if (faces & (i ? VK_STENCIL_FACE_BACK_BIT : VK_STENCIL_FACE_FRONT_BIT)) c.fixed.face[i] = {fail, pass, depthFail, compare};
    c.dirty = true;
}
void BindForDraw(VkCommandBuffer cmd)
{
    CmdState& c = Cmd(cmd);
    if (!c.dirty || !c.pipeline) return;
    c.dirty = false;
    const VkPipeline p = PipelineFor(*c.pipeline, c.fixed);
    if (p == c.bound) return;
    c.bound = p;
    p_vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p);
}
VKAPI_ATTR void VKAPI_CALL Draw(VkCommandBuffer cmd, uint32_t a, uint32_t b, uint32_t c, uint32_t d)
{ BindForDraw(cmd); p_vkCmdDraw(cmd, a, b, c, d); }
VKAPI_ATTR void VKAPI_CALL DrawIndexed(VkCommandBuffer cmd, uint32_t a, uint32_t b, uint32_t c, int32_t d, uint32_t e)
{ BindForDraw(cmd); p_vkCmdDrawIndexed(cmd, a, b, c, d, e); }
VKAPI_ATTR void VKAPI_CALL DrawIndirect(VkCommandBuffer cmd, VkBuffer b, VkDeviceSize o, uint32_t n, uint32_t stride)
{ BindForDraw(cmd); p_vkCmdDrawIndirect(cmd, b, o, n, stride); }
VKAPI_ATTR void VKAPI_CALL DrawIndexedIndirect(VkCommandBuffer cmd, VkBuffer b, VkDeviceSize o, uint32_t n, uint32_t stride)
{ BindForDraw(cmd); p_vkCmdDrawIndexedIndirect(cmd, b, o, n, stride); }

// ------------------------------------------------------------------------------------------------ texture arrays
// The program with every unbounded array of images or samplers (OpTypeRuntimeArray, which needs descriptor indexing) as
// an array of `count`. An OpTypeArray's length is a constant of an integer type: both are put before the first type.
std::vector<uint32_t> WithFixedArrays(const uint32_t* code, size_t words, uint32_t count)
{
    enum : uint32_t { kExtension = 10, kCapability = 17, kTypeVoid = 19, kTypeInt = 21, kTypeImage = 25, kTypeSampler = 26, kTypeArray = 28,
                      kTypeRuntimeArray = 29, kTypeForwardPointer = 39, kConstant = 43, kFunction = 54 };
    constexpr uint32_t kCapRuntimeArray = 5302, kCapNonUniform = 5301;
    std::unordered_set<uint32_t> opaque;
    uint32_t uintType = 0;
    bool runtime = false, nonUniform = false;
    for (size_t i = 5; i < words;)
    {
        const uint32_t n = code[i] >> 16, op = code[i] & 0xFFFF;
        if (!n || op == kFunction) break;
        if (op == kTypeImage || op == kTypeSampler) opaque.insert(code[i + 1]);
        if (op == kTypeInt && code[i + 2] == 32 && code[i + 3] == 0) uintType = code[i + 1];
        if (op == kTypeRuntimeArray && opaque.count(code[i + 2])) runtime = true;
        if (op == kCapability && code[i + 1] == kCapNonUniform) nonUniform = true;
        i += n;
    }
    std::vector<uint32_t> out(code, code + std::min<size_t>(words, 5));
    if (!runtime) return {code, code + words};
    const bool newType = !uintType;
    if (newType) uintType = out[3]++;
    const uint32_t length = out[3]++;
    bool types = false;
    for (size_t i = 5; i < words;)
    {
        const uint32_t n = code[i] >> 16, op = code[i] & 0xFFFF;
        if (!n) break;
        if (!types && op >= kTypeVoid && op <= kTypeForwardPointer)
        {
            types = true;
            out.insert(out.end(), {4u << 16 | kTypeInt, uintType, 32u, 0u, 4u << 16 | kConstant, uintType, length, count});
        }
        const bool drop = (op == kCapability && code[i + 1] == kCapRuntimeArray) || (op == kTypeInt && code[i + 1] == uintType && !newType) ||
                          (op == kExtension && !nonUniform && n > 6 && !std::strcmp(reinterpret_cast<const char*>(code + i + 1), "SPV_EXT_descriptor_indexing"));
        if (op == kTypeRuntimeArray && opaque.count(code[i + 2]))
            out.insert(out.end(), {4u << 16 | kTypeArray, code[i + 1], code[i + 2], length});
        else if (!drop) out.insert(out.end(), code + i, code + i + n);
        i += n;
    }
    return out;
}
VKAPI_ATTR VkResult VKAPI_CALL CreateShaderModule(VkDevice device, const VkShaderModuleCreateInfo* mi, const VkAllocationCallbacks* a, VkShaderModule* module)
{
    const std::vector<uint32_t> code = WithFixedArrays(mi->pCode, mi->codeSize / 4, g_setup.arraySize);
    VkShaderModuleCreateInfo ci = *mi;
    ci.codeSize = code.size() * 4;
    ci.pCode = code.data();
    return p_vkCreateShaderModule(device, &ci, a, module);
}

// ------------------------------------------------------------------------------------------------ the timeline
// The renderer's one timeline semaphore: each submission signals the next value. Here a submission gets a fence; the
// value reached is that of the newest fence signalled, and a wait is a wait for the fence of the value (or, as a
// timeline allows, for its submission first).
struct FenceValue { uint64_t value = 0; VkFence fence = VK_NULL_HANDLE; unsigned waiters = 0; bool done = false; };
struct Timeline { uint64_t reached = 0; std::deque<std::shared_ptr<FenceValue>> pending; };
std::mutex g_timeMutex;
std::condition_variable g_timeCv;
std::unordered_map<VkSemaphore, std::unique_ptr<Timeline>> g_timelines;
std::vector<VkFence> g_freeFences;

void Recycle(FenceValue& f)
{
    if (!f.done || f.waiters || !f.fence) return;
    vkResetFences(g_dev, 1, &f.fence);
    g_freeFences.push_back(f.fence);
    f.fence = VK_NULL_HANDLE;
}
// (g_timeMutex held) the fences signalled since: the value moves on
VkResult Advance(Timeline& t)
{
    while (!t.pending.empty())
    {
        const std::shared_ptr<FenceValue> f = t.pending.front();
        const VkResult r = vkWaitForFences(g_dev, 1, &f->fence, VK_TRUE, 0);
        if (r == VK_TIMEOUT) return VK_SUCCESS;
        if (r != VK_SUCCESS) return r;
        t.reached = std::max(t.reached, f->value);
        f->done = true;
        t.pending.pop_front();
        Recycle(*f);
    }
    return VK_SUCCESS;
}
VKAPI_ATTR VkResult VKAPI_CALL CreateSemaphore(VkDevice device, const VkSemaphoreCreateInfo* ci, const VkAllocationCallbacks* a, VkSemaphore* semaphore)
{
    const auto* type = static_cast<const VkSemaphoreTypeCreateInfo*>(ci->pNext);
    if (!type || type->sType != VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO || type->semaphoreType != VK_SEMAPHORE_TYPE_TIMELINE)
        return p_vkCreateSemaphore(device, ci, a, semaphore);
    auto t = std::make_unique<Timeline>();
    t->reached = type->initialValue;
    std::lock_guard<std::mutex> lock(g_timeMutex);
    *semaphore = (VkSemaphore)(uintptr_t)t.get();
    g_timelines[*semaphore] = std::move(t);
    return VK_SUCCESS;
}
VKAPI_ATTR void VKAPI_CALL DestroySemaphore(VkDevice device, VkSemaphore semaphore, const VkAllocationCallbacks* a)
{
    {
        std::lock_guard<std::mutex> lock(g_timeMutex);
        if (const auto it = g_timelines.find(semaphore); it != g_timelines.end())
        {
            for (const auto& f : it->second->pending) if (f->fence) vkDestroyFence(device, f->fence, nullptr);
            g_timelines.erase(it);
            return;
        }
    }
    p_vkDestroySemaphore(device, semaphore, a);
}
VKAPI_ATTR VkResult VKAPI_CALL QueueSubmit(VkQueue queue, uint32_t n, const VkSubmitInfo* infos, VkFence fence)
{
    // (the renderer submits one batch a call, its timeline among the semaphores it signals and never one it waits for)
    if (n != 1 || fence) return p_vkQueueSubmit(queue, n, infos, fence);
    VkSubmitInfo si = infos[0];
    const auto* ti = static_cast<const VkTimelineSemaphoreSubmitInfo*>(si.pNext);
    if (!ti || ti->sType != VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO) return p_vkQueueSubmit(queue, n, infos, fence);
    si.pNext = ti->pNext;
    std::array<VkSemaphore, 4> signals{};
    uint32_t ns = 0;
    std::lock_guard<std::mutex> lock(g_timeMutex);
    Timeline* timeline = nullptr;
    uint64_t value = 0;
    for (uint32_t i = 0; i < si.signalSemaphoreCount; ++i)
    {
        const auto it = g_timelines.find(si.pSignalSemaphores[i]);
        if (it != g_timelines.end()) timeline = it->second.get(), value = ti->pSignalSemaphoreValues[i];
        else if (ns < signals.size()) signals[ns++] = si.pSignalSemaphores[i];
    }
    si.signalSemaphoreCount = ns;
    si.pSignalSemaphores = signals.data();
    if (!timeline) return p_vkQueueSubmit(queue, 1, &si, VK_NULL_HANDLE);
    if (const VkResult r = Advance(*timeline); r != VK_SUCCESS) return r;
    auto f = std::make_shared<FenceValue>();
    f->value = value;
    if (!g_freeFences.empty()) f->fence = g_freeFences.back(), g_freeFences.pop_back();
    else
    {
        const VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        if (const VkResult r = vkCreateFence(g_dev, &fi, nullptr, &f->fence); r != VK_SUCCESS) return r;
    }
    const VkResult r = p_vkQueueSubmit(queue, 1, &si, f->fence);
    if (r != VK_SUCCESS) { g_freeFences.push_back(f->fence); return r; }
    timeline->pending.push_back(std::move(f));
    g_timeCv.notify_all();
    return VK_SUCCESS;
}
VKAPI_ATTR VkResult VKAPI_CALL GetSemaphoreCounterValue(VkDevice, VkSemaphore semaphore, uint64_t* value)
{
    std::lock_guard<std::mutex> lock(g_timeMutex);
    const auto it = g_timelines.find(semaphore);
    if (it == g_timelines.end()) return VK_ERROR_UNKNOWN;
    const VkResult r = Advance(*it->second);
    *value = it->second->reached;
    return r;
}
VKAPI_ATTR VkResult VKAPI_CALL WaitSemaphores(VkDevice, const VkSemaphoreWaitInfo* wi, uint64_t timeout)
{
    std::unique_lock<std::mutex> lock(g_timeMutex);
    const auto it = g_timelines.find(wi->pSemaphores[0]);
    if (it == g_timelines.end()) return VK_ERROR_UNKNOWN;
    Timeline& t = *it->second;
    const uint64_t want = wi->pValues[0];
    for (;;)
    {
        if (const VkResult r = Advance(t); r != VK_SUCCESS) return r;
        if (t.reached >= want) return VK_SUCCESS;
        std::shared_ptr<FenceValue> f;
        for (const auto& p : t.pending) if (p->value >= want) { f = p; break; }
        if (!f)
        {
            if (timeout != UINT64_MAX) return VK_TIMEOUT;   // (the renderer waits without a limit)
            g_timeCv.wait(lock);
            continue;
        }
        ++f->waiters;
        lock.unlock();
        const VkResult r = vkWaitForFences(g_dev, 1, &f->fence, VK_TRUE, timeout);
        lock.lock();
        --f->waiters;
        Recycle(*f);
        if (r != VK_SUCCESS) return r;
    }
}
}  // namespace

// ------------------------------------------------------------------------------------------------ public
void Prepare(const Setup& setup) { g_setup = setup; }

bool Install(VkDevice device, std::string* error)
{
    g_dev = device;
    if (!g_setup.need) return true;
    bool ok = true;
#define CANE_COMPAT_LOAD(name)                                                              \
    p_##name = reinterpret_cast<PFN_##name>(vkGetDeviceProcAddr(device, #name));          \
    if (!p_##name && ok) { ok = false; if (error) *error = std::string("missing ") + #name; }
    CANE_COMPAT_CORE(CANE_COMPAT_LOAD)
#undef CANE_COMPAT_LOAD
#define CANE_COMPAT_KEEP(name) p_##name = cane::vk::name;
    CANE_COMPAT_WRAPPED(CANE_COMPAT_KEEP)
#undef CANE_COMPAT_KEEP
    if (!ok) return false;
    if (g_setup.need & kRendering)
    {
        cane::vk::vkCreateImage = CreateImage;
        cane::vk::vkDestroyImage = DestroyImage;
        cane::vk::vkCreateImageView = CreateImageView;
        cane::vk::vkDestroyImageView = DestroyImageView;
        cane::vk::vkCmdBeginRendering = BeginRendering;
        cane::vk::vkCmdEndRendering = EndRendering;
        if (!cane::vk::vkCreateRenderPass2 || !cane::vk::vkCmdBeginRenderPass2 || !cane::vk::vkCmdEndRenderPass2)
        {
            cane::vk::vkCreateRenderPass2 = NoRenderPass2;
            cane::vk::vkCmdBeginRenderPass2 = NoBeginRenderPass2;
            cane::vk::vkCmdEndRenderPass2 = NoEndRenderPass2;
        }
        cane::vk::vkCreateGraphicsPipelines = CreateGraphicsPipelines;
    }
    if (g_setup.need & kSync2) cane::vk::vkCmdPipelineBarrier2 = PipelineBarrier2;
    if (g_setup.need & kDynamicState)
    {
        cane::vk::vkCreateGraphicsPipelines = CreateGraphicsPipelines;
        cane::vk::vkDestroyPipeline = DestroyPipeline;
        cane::vk::vkDestroyShaderModule = DestroyShaderModule;
        cane::vk::vkBeginCommandBuffer = BeginCommandBuffer;
        cane::vk::vkCmdBindPipeline = BindPipeline;
        cane::vk::vkCmdDraw = Draw;
        cane::vk::vkCmdDrawIndexed = DrawIndexed;
        cane::vk::vkCmdDrawIndirect = DrawIndirect;
        cane::vk::vkCmdDrawIndexedIndirect = DrawIndexedIndirect;
        cane::vk::vkCmdSetCullMode = SetCullMode;
        cane::vk::vkCmdSetFrontFace = SetFrontFace;
        cane::vk::vkCmdSetDepthTestEnable = SetDepthTestEnable;
        cane::vk::vkCmdSetDepthWriteEnable = SetDepthWriteEnable;
        cane::vk::vkCmdSetDepthCompareOp = SetDepthCompareOp;
        cane::vk::vkCmdSetStencilTestEnable = SetStencilTestEnable;
        cane::vk::vkCmdSetStencilOp = SetStencilOp;
        cane::vk::vkCmdSetDepthBoundsTestEnable = SetDepthBoundsTestEnable;
    }
    if (g_setup.need & kFixedArrays) cane::vk::vkCreateShaderModule = CreateShaderModule;
    if (g_setup.need & kTimeline)
    {
        cane::vk::vkCreateSemaphore = CreateSemaphore;
        cane::vk::vkDestroySemaphore = DestroySemaphore;
        cane::vk::vkQueueSubmit = QueueSubmit;
        cane::vk::vkGetSemaphoreCounterValue = GetSemaphoreCounterValue;
        cane::vk::vkWaitSemaphores = WaitSemaphores;
    }
    return true;
}

void Shutdown(VkDevice device)
{
    if (!g_setup.need || !g_dev) return;
    for (const FramebufferEntry& e : g_framebuffers) vkDestroyFramebuffer(device, e.fb, nullptr);
    for (const auto& [k, rp] : g_passes) vkDestroyRenderPass(device, rp, nullptr);
    for (const auto& [k, rp] : g_resolvePasses) vkDestroyRenderPass(device, rp, nullptr);
    for (VkFence f : g_freeFences) vkDestroyFence(device, f, nullptr);
    for (VkShaderModule m : g_moduleGone) p_vkDestroyShaderModule(device, m, nullptr);
    g_framebuffers.clear(), g_passes.clear(), g_resolvePasses.clear(), g_freeFences.clear();
    g_moduleGone.clear(), g_moduleUses.clear(), g_views.clear(), g_imageSamples.clear(), g_cmds.clear();
    g_last = nullptr, g_lastCmd = VK_NULL_HANDLE;
    g_dev = VK_NULL_HANDLE;
    g_setup = Setup{};
}

std::string Describe()
{
    std::string s;
    const auto add = [&](uint32_t bit, const char* what) { if (g_setup.need & bit) s += (s.empty() ? "" : ", ") + std::string(what); };
    add(kRendering, "render pass objects");
    add(kSync2, "plain barriers");
    add(kDynamicState, "a pipeline per state");
    add(kTimeline, "fences");
    add(kFixedArrays, "a texture set per draw");
    return s;
}

}  // namespace cane::vk::compat
