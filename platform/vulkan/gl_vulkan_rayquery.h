#pragma once
// Private implementation, included once inside gl_vulkan.cpp's anonymous
// namespace. Only the opt-in Windows Vulkan 1.3 host uses these functions.
// It uses ray queries in an ordinary graphics pipeline, not a tracing pipeline.
namespace PostRays
{
constexpr uint32_t MaxTriangles = 16384;
constexpr VkDeviceSize InputBytes = VkDeviceSize(MaxTriangles) * 9 * sizeof(float);
constexpr VkDeviceSize MaxBytes = 64ull << 20; // optional resource budget per in-flight slot
constexpr const char* Extensions[] = {
    VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME,
    VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME,
    VK_KHR_RAY_QUERY_EXTENSION_NAME,
};
static_assert(InputBytes % 16 == 0 && sizeof(float) == 4);

VkDescriptorSetLayout setLayout = VK_NULL_HANDLE;
VkPipelineLayout pipelineLayout = VK_NULL_HANDLE;
uint32_t scratchAlignment = 0;
bool reportedBuild = false, reportedDraw = false, reportedFailure = false;

bool Requested()
{
    const char* v = std::getenv("SLYFORGE_VK_RAY_QUERY");
    return v && !std::strcmp(v, "1");
}

bool Fallback(const char* why)
{
    if (!reportedFailure && Requested()) {
        std::fprintf(stderr, "Vulkan post ray query: using software BVH (%s)\n", why);
        reportedFailure = true;
    }
    return false;
}

// Borrow the normal feature chain only for this call. No ray feature is
// required for selecting a GPU, an OpenXR device or the regular device retry.
bool TryDevice(const VkDeviceCreateInfo& base, VkPhysicalDeviceVulkan12Features& v12,
               VkPhysicalDeviceVulkan13Features& v13)
{
    VkPhysicalDeviceAccelerationStructureFeaturesKHR as{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR};
    VkPhysicalDeviceRayQueryFeaturesKHR rq{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR, &as};
    VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &rq};
    vkGetPhysicalDeviceFeatures2(g_phys, &features);
    VkPhysicalDeviceAccelerationStructurePropertiesKHR limits{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR};
    VkPhysicalDeviceDriverProperties driver{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES};
    limits.pNext = &driver;
    VkPhysicalDeviceProperties2 props{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &limits};
    vkGetPhysicalDeviceProperties2(g_phys, &props);
    // This driver exposes both extensions and accepts command recording, but
    // lost the device on the first room submission. Do not retry on startup
    // or via the editor probe. Leave the normal Vulkan device chain untouched.
    if (props.properties.vendorID == 0x1002 && props.properties.deviceID == 0x1681 &&
        (props.properties.driverVersion == VK_MAKE_API_VERSION(0, 2, 0, 353) ||
         (driver.driverID == VK_DRIVER_ID_AMD_PROPRIETARY &&
          std::strncmp(driver.driverInfo, "26.10.1 ", 8) == 0)))
        return Fallback("driver hold");
    VkFormatProperties format{};
    vkGetPhysicalDeviceFormatProperties(g_phys, VK_FORMAT_R32G32B32_SFLOAT, &format);
    if (!as.accelerationStructure || !rq.rayQuery || g_props.limits.maxBoundDescriptorSets < 4 ||
        !(format.bufferFeatures & VK_FORMAT_FEATURE_ACCELERATION_STRUCTURE_VERTEX_BUFFER_BIT_KHR) ||
        limits.maxPrimitiveCount < MaxTriangles || !limits.maxInstanceCount || !limits.maxGeometryCount ||
        !limits.maxPerStageDescriptorAccelerationStructures || !limits.maxDescriptorSetAccelerationStructures ||
        !limits.minAccelerationStructureScratchOffsetAlignment ||
        limits.minAccelerationStructureScratchOffsetAlignment > MaxBytes)
        return Fallback("capabilities");

    std::array<const char*, 32> names{};
    if (base.enabledExtensionCount > names.size() - std::size(Extensions)) return Fallback("extension list");
    for (uint32_t i = 0; i < base.enabledExtensionCount; ++i) names[i] = base.ppEnabledExtensionNames[i];
    VkDeviceCreateInfo ci = base;
    for (auto name : Extensions) names[ci.enabledExtensionCount++] = name;
    ci.ppEnabledExtensionNames = names.data();
    // Query structures may have returned further optional bits. Ask only for
    // accelerationStructure and rayQuery, never host builds or update-after-bind.
    as = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR, v13.pNext};
    as.accelerationStructure = VK_TRUE;
    rq.rayQuery = VK_TRUE;
    v13.pNext = &rq;
    const auto savedAddress = v12.bufferDeviceAddress;
    v12.bufferDeviceAddress = VK_TRUE;
    VkDevice candidate = VK_NULL_HANDLE;
    const VkResult result = FForcedFailure("raydevice") ? VK_ERROR_FEATURE_NOT_PRESENT
        : vkCreateDevice(g_phys, &ci, nullptr, &candidate);
    v13.pNext = as.pNext;
    v12.bufferDeviceAddress = savedAddress;
    if (result != VK_SUCCESS) return Fallback("device rejected, retrying baseline");
    g_device = candidate;
    scratchAlignment = limits.minAccelerationStructureScratchOffsetAlignment;
    return true;
}

bool CreateLayout(const VkPipelineLayoutCreateInfo& base)
{
    if (base.setLayoutCount != 3 || !cane::vk::LoadPostRayDevice(g_device) || FForcedFailure("rayentry"))
        return Fallback("entry points");
    const VkDescriptorSetLayoutBinding binding{0, VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, 1,
                                                VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo desc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    desc.bindingCount = 1;
    desc.pBindings = &binding;
    VkDescriptorSetLayout scene = VK_NULL_HANDLE;
    if (vkCreateDescriptorSetLayout(g_device, &desc, nullptr, &scene) != VK_SUCCESS)
        return Fallback("descriptor layout");
    // All three prefix sets and push constant ranges remain compatible.
    const VkDescriptorSetLayout sets[] = {base.pSetLayouts[0], base.pSetLayouts[1], base.pSetLayouts[2], scene};
    VkPipelineLayoutCreateInfo ci = base;
    ci.setLayoutCount = 4;
    ci.pSetLayouts = sets;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    if (FForcedFailure("raylayout") || vkCreatePipelineLayout(g_device, &ci, nullptr, &layout) != VK_SUCCESS) {
        vkDestroyDescriptorSetLayout(g_device, scene, nullptr);
        return Fallback("pipeline layout");
    }
    setLayout = scene;
    pipelineLayout = layout;
    return true;
}

struct Allocation
{
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkDeviceAddress address = 0;
    uint8_t* mapped = nullptr;

    bool Create(VkDeviceSize bytes, VkBufferUsageFlags usage, bool host, VkDeviceSize& remaining)
    {
        VkBufferCreateInfo b{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        b.size = bytes;
        b.usage = usage | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
        VkBuffer handle = VK_NULL_HANDLE;
        if (vkCreateBuffer(g_device, &b, nullptr, &handle) != VK_SUCCESS) return false;
        buffer = handle;
        VkMemoryRequirements req{};
        vkGetBufferMemoryRequirements(g_device, buffer, &req);
        const int type = FindMemoryType(req.memoryTypeBits, host ?
            (VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) : VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (type < 0 || !req.size || req.size > remaining) return false;
        remaining -= req.size;
        VkMemoryAllocateFlagsInfo flags{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO};
        flags.flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT;
        VkMemoryAllocateInfo a{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, &flags};
        a.allocationSize = req.size;
        a.memoryTypeIndex = uint32_t(type);
        VkDeviceMemory mem = VK_NULL_HANDLE;
        if (vkAllocateMemory(g_device, &a, nullptr, &mem) != VK_SUCCESS) return false;
        memory = mem;
        if (vkBindBufferMemory(g_device, buffer, memory, 0) != VK_SUCCESS) return false;
        VkBufferDeviceAddressInfo info{VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO};
        info.buffer = buffer;
        address = vkGetBufferDeviceAddress(g_device, &info);
        if (!address) return false;
        if (host) {
            void* ptr = nullptr;
            if (vkMapMemory(g_device, memory, 0, VK_WHOLE_SIZE, 0, &ptr) != VK_SUCCESS) return false;
            mapped = static_cast<uint8_t*>(ptr);
        }
        return true;
    }

    void Destroy()
    {
        if (mapped) vkUnmapMemory(g_device, memory);
        if (buffer) vkDestroyBuffer(g_device, buffer, nullptr);
        if (memory) vkFreeMemory(g_device, memory, nullptr);
        *this = {};
    }
};

// Store only values in the deferred stream. The worker reconstructs every
// pointer in the build descriptions on its own stack during command recording.
struct Builder
{
    VkDeviceAddress vertex = 0, instance = 0, scratch = 0;
    VkAccelerationStructureKHR bottom = VK_NULL_HANDLE, top = VK_NULL_HANDLE;
    uint32_t count = MaxTriangles;

    VkAccelerationStructureBuildGeometryInfoKHR Describe(bool upper, VkAccelerationStructureGeometryKHR& g) const
    {
        g = {VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR};
        if (upper) {
            g.geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR;
            g.geometry.instances = {VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR};
            g.geometry.instances.data.deviceAddress = instance;
        } else {
            // One non-indexed triangle geometry in atlas order. Primitive ID
            // indexes the existing material/normal texels without remapping.
            g.geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR;
            g.flags = VK_GEOMETRY_OPAQUE_BIT_KHR;
            auto& tri = g.geometry.triangles;
            tri = {VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR};
            tri.vertexFormat = VK_FORMAT_R32G32B32_SFLOAT;
            tri.vertexData.deviceAddress = vertex;
            tri.vertexStride = 3 * sizeof(float);
            tri.maxVertex = 3 * count - 1;
            tri.indexType = VK_INDEX_TYPE_NONE_KHR;
        }
        VkAccelerationStructureBuildGeometryInfoKHR info{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR};
        info.type = upper ? VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR : VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
        info.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_BUILD_BIT_KHR;
        info.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
        info.dstAccelerationStructure = upper ? top : bottom;
        info.geometryCount = 1;
        info.pGeometries = &g;
        info.scratchData.deviceAddress = scratch;
        return info;
    }

    VkAccelerationStructureBuildSizesInfoKHR Sizes(bool upper) const
    {
        VkAccelerationStructureGeometryKHR g{};
        const auto info = Describe(upper, g);
        const uint32_t size = upper ? 1u : count;
        VkAccelerationStructureBuildSizesInfoKHR sizes{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR};
        vkGetAccelerationStructureBuildSizesKHR(g_device, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &info, &size, &sizes);
        return sizes;
    }

    void Record(VkCommandBuffer cmd) const
    {
        constexpr VkPipelineStageFlags2 build = VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR;
        constexpr VkAccessFlags2 read = VK_ACCESS_2_ACCELERATION_STRUCTURE_READ_BIT_KHR;
        constexpr VkAccessFlags2 write = VK_ACCESS_2_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
        auto barrier = [cmd](VkPipelineStageFlags2 from, VkAccessFlags2 src, VkPipelineStageFlags2 to, VkAccessFlags2 dst) {
            VkMemoryBarrier2 memory{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
            memory.srcStageMask = from;
            memory.srcAccessMask = src;
            memory.dstStageMask = to;
            memory.dstAccessMask = dst;
            VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
            dep.memoryBarrierCount = 1;
            dep.pMemoryBarriers = &memory;
            cane::vk::vkCmdPipelineBarrier2(cmd, &dep);
        };
        auto emit = [&](bool upper) {
            VkAccelerationStructureGeometryKHR g{};
            const auto info = Describe(upper, g);
            VkAccelerationStructureBuildRangeInfoKHR range{};
            range.primitiveCount = upper ? 1u : count;
            const auto* ranges = &range;
            vkCmdBuildAccelerationStructuresKHR(cmd, 1, &info, &ranges);
        };
        barrier(VK_PIPELINE_STAGE_2_HOST_BIT, VK_ACCESS_2_HOST_WRITE_BIT, build, VK_ACCESS_2_SHADER_READ_BIT | read);
        emit(false);
        // The TLAS reads the BLAS. The second build also reuses scratch.
        barrier(build, read | write, build, read | write);
        emit(true);
        barrier(build, write, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, read);
    }
};


struct Slot
{
    Allocation upload, storage;
    Builder builder;
    VkDeviceSize scratchCapacity = 0;
    VkDescriptorPool pool = VK_NULL_HANDLE;
    VkDescriptorSet set = VK_NULL_HANDLE;
    uint8_t* xyz = nullptr;
    bool built = false;

    bool Create()
    {
        const auto bl = builder.Sizes(false);
        const auto tl = builder.Sizes(true);
        const VkDeviceSize scratch = std::max(bl.buildScratchSize, tl.buildScratchSize);
        if (!bl.accelerationStructureSize || !tl.accelerationStructureSize || !scratch ||
            bl.accelerationStructureSize > MaxBytes || tl.accelerationStructureSize > MaxBytes ||
            scratch > MaxBytes || !scratchAlignment) return false;
        constexpr VkDeviceSize input = InputBytes + sizeof(VkAccelerationStructureInstanceKHR) + 15;
        const VkDeviceSize topOffset = (bl.accelerationStructureSize + 255) & ~VkDeviceSize(255);
        const VkDeviceSize scratchStart = topOffset + tl.accelerationStructureSize;
        const VkDeviceSize deviceBytes = scratchStart + scratch + scratchAlignment - 1;
        VkDeviceSize remaining = MaxBytes;
        if (input + deviceBytes > MaxBytes ||
            !upload.Create(input, VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR, true, remaining) ||
            FForcedFailure("raybuffer") ||
            !storage.Create(deviceBytes, VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR |
                            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, false, remaining)) return false;

        // Both AS storage ranges are disjoint. Scratch alignment applies
        // to the absolute device address, not just the offset in the buffer.
        scratchCapacity = scratch;
        const VkDeviceAddress pad = (16 - upload.address % 16) % 16;
        xyz = upload.mapped + pad;
        builder.vertex = upload.address + pad;
        builder.instance = builder.vertex + InputBytes;
        const VkDeviceAddress start = storage.address + scratchStart;
        builder.scratch = start + (scratchAlignment - start % scratchAlignment) % scratchAlignment;
        auto create = [&](bool top, VkDeviceSize size, VkDeviceSize offset, VkAccelerationStructureKHR& dst) {
            VkAccelerationStructureCreateInfoKHR ci{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR};
            ci.buffer = storage.buffer;
            ci.offset = offset;
            ci.size = size;
            ci.type = top ? VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR : VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
            VkAccelerationStructureKHR handle = VK_NULL_HANDLE;
            if (vkCreateAccelerationStructureKHR(g_device, &ci, nullptr, &handle) != VK_SUCCESS) return false;
            dst = handle;
            return true;
        };
        if (!create(false, bl.accelerationStructureSize, 0, builder.bottom) ||
            !create(true, tl.accelerationStructureSize, topOffset, builder.top)) return false;
        VkAccelerationStructureDeviceAddressInfoKHR address{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR};
        address.accelerationStructure = builder.bottom;
        VkAccelerationStructureInstanceKHR instance{};
        instance.accelerationStructureReference = vkGetAccelerationStructureDeviceAddressKHR(g_device, &address);
        if (!instance.accelerationStructureReference) return false;
        instance.transform.matrix[0][0] = instance.transform.matrix[1][1] = instance.transform.matrix[2][2] = 1.f;
        instance.mask = 0xff;
        instance.flags = VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR;
        std::memcpy(xyz + InputBytes, &instance, sizeof(instance));

        const VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, 1};
        VkDescriptorPoolCreateInfo desc{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        desc.maxSets = desc.poolSizeCount = 1;
        desc.pPoolSizes = &size;
        VkDescriptorPool local = VK_NULL_HANDLE;
        if (vkCreateDescriptorPool(g_device, &desc, nullptr, &local) != VK_SUCCESS) return false;
        pool = local;
        VkDescriptorSetAllocateInfo alloc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        alloc.descriptorPool = pool;
        alloc.descriptorSetCount = 1;
        alloc.pSetLayouts = &setLayout;
        if (vkAllocateDescriptorSets(g_device, &alloc, &set) != VK_SUCCESS) return false;
        VkWriteDescriptorSetAccelerationStructureKHR scene{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR};
        scene.accelerationStructureCount = 1;
        scene.pAccelerationStructures = &builder.top;
        VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, &scene};
        write.dstSet = set;
        write.descriptorCount = 1;
        write.descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
        vkUpdateDescriptorSets(g_device, 1, &write, 0, nullptr);
        return !FForcedFailure("rayscene");
    }

    void Destroy()
    {
        if (pool) vkDestroyDescriptorPool(g_device, pool, nullptr);
        if (builder.top) vkDestroyAccelerationStructureKHR(g_device, builder.top, nullptr);
        if (builder.bottom) vkDestroyAccelerationStructureKHR(g_device, builder.bottom, nullptr);
        storage.Destroy();
        upload.Destroy();
        *this = {};
    }

    bool SubmitScene(const float* data, uint32_t count)
    {
        const size_t bytes = size_t(count) * 9 * sizeof(float);
        // A second view can share the same scene. Never overwrite input that
        // an earlier command in this slot may still be reading.
        if (built) return count == builder.count && !std::memcmp(data, xyz, bytes);
        if (!set && !Create()) {
            Destroy();
            return Fallback("scene resources");
        }
        // VUID-vkCmdBuildAccelerationStructuresKHR-pInfos-12258 uses
        // the actual geometry and count for scratch. Query only on change.
        if (count != builder.count) {
            Builder next = builder;
            next.count = count;
            if (next.Sizes(false).buildScratchSize > scratchCapacity)
                return Fallback("scene scratch size");
        }
        std::memcpy(xyz, data, bytes);
        builder.count = count;
        EndRendering();
        const Builder work = builder;
        if (g_threaded) S(g_main).Rec([work](VkCommandBuffer cmd) { work.Record(cmd); });
        else work.Record(g_main);
        built = true;
        if (!reportedBuild) {
            std::fprintf(stderr, "Vulkan post ray query: queued BLAS+TLAS, %u triangles, threaded=%d\n", count, int(g_threaded));
            reportedBuild = true;
        }
        return true;
    }
};

std::array<Slot, kFrameSlots> slots;

void Retire(unsigned index)
{
    // Called after the renderer's timeline wait. Reuse an active slot on
    // its next turn, free it after an unused turn (effect disabled).
    Slot& slot = slots[index];
    if (!slot.built && slot.pool) slot.Destroy();
    slot.built = false;
}

bool Ready(const Program& p)
{
    return pipelineLayout && g_recording && slots[g_frameIndex].built && p.rayFrame == Cur().serial;
}

void Bind()
{
    const Slot& slot = slots[g_frameIndex];
    // Use the ordinary deferred binding wrapper even after a readback split
    // the frame into multiple command buffers. The layout prefix is unchanged.
    vkCmdBindDescriptorSets(g_main, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout, 3, 1, &slot.set, 0, nullptr);
    if (!reportedDraw) {
        std::fprintf(stderr, "Vulkan post ray query: bound scene, slot=%u, set=3 binding=0\n", g_frameIndex);
        reportedDraw = true;
    }
}

void Destroy()
{
    for (auto& slot : slots) slot.Destroy();
    if (pipelineLayout) vkDestroyPipelineLayout(g_device, pipelineLayout, nullptr);
    if (setLayout) vkDestroyDescriptorSetLayout(g_device, setLayout, nullptr);
    pipelineLayout = VK_NULL_HANDLE;
    setLayout = VK_NULL_HANDLE;
    scratchAlignment = 0;
    reportedBuild = reportedDraw = reportedFailure = false;
}
} // namespace PostRays
