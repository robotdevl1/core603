// Reflections in the cars' paint and glass by ray queries: a PROTOTYPE (M3_RAYS=1
// with Scene::reflections; TECHNICAL 5y). Each picture's world polygons, already in one
// view space, become one acceleration structure, built anew; the marked cars'
// pipelines (VkRenderer::coat) take model.frag's RAYS build, which asks it. Off, or
// a GPU without ray queries: nothing here is made, and reflect.cpp's are drawn.
#include "scene.h"
#include "vk_renderer.h"
#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace m3 {

// rays.glsl reads the vertices as words: a new member of SceneVertex changes its WORDS, and maybe the places it reads
static_assert(sizeof(SceneVertex) == 16 * 4 && offsetof(SceneVertex, uv) == 3 * 4 && offsetof(SceneVertex, shade) == 5 * 4 && offsetof(SceneVertex, color) == 6 * 4 &&
              offsetof(SceneVertex, tex0) == 7 * 4 && offsetof(SceneVertex, flags) == 8 * 4);

bool rays_asked() {
    static const bool on = getenv("M3_RAYS") && atoi(getenv("M3_RAYS"));
    return on;
}

// what the device needs for it; the names go onto the device's extensions
bool VkRenderer::rays_supported(const std::vector<VkExtensionProperties>& have, uint32_t api, std::vector<const char*>& want) const {
    if (api < VK_API_VERSION_1_2) return false;   // (buffer device addresses, SPIR-V 1.4 and descriptor indexing are in it)
    const char* need[] = {VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME, VK_KHR_RAY_QUERY_EXTENSION_NAME, VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME};
    for (const char* n : need)
        if (std::none_of(have.begin(), have.end(), [&](const VkExtensionProperties& e) { return !strcmp(e.extensionName, n); })) return false;
    VkPhysicalDeviceRayQueryFeaturesKHR rq{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR};
    VkPhysicalDeviceAccelerationStructureFeaturesKHR as{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR};
    VkPhysicalDeviceBufferDeviceAddressFeatures da{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES};
    VkPhysicalDeviceFeatures2 f2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
    f2.pNext = &rq; rq.pNext = &as; as.pNext = &da;
    vkGetPhysicalDeviceFeatures2(phys, &f2);
    if (!rq.rayQuery || !as.accelerationStructure || !da.bufferDeviceAddress) return false;
    want.insert(want.end(), std::begin(need), std::end(need));
    return true;
}

VkDeviceAddress VkRenderer::address(const Buffer& b) const {
    VkBufferDeviceAddressInfo i{VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO};
    i.buffer = b.buf;
    return vkGetBufferDeviceAddress(dev, &i);
}

void VkRenderer::create_ray_sets() {
    VkPhysicalDeviceAccelerationStructurePropertiesKHR ap{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR};
    VkPhysicalDeviceProperties2 p2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
    p2.pNext = &ap;
    vkGetPhysicalDeviceProperties2(phys, &p2);
    ray_scratch_align = std::max<VkDeviceSize>(ap.minAccelerationStructureScratchOffsetAlignment, 1);
    VkDescriptorSetLayoutBinding b[2]{};
    b[0].binding = 0; b[0].descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR; b[0].descriptorCount = 1; b[0].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    b[1].binding = 1; b[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER; b[1].descriptorCount = 1; b[1].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    VkDescriptorSetLayoutCreateInfo dl{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    dl.bindingCount = 2; dl.pBindings = b;
    vkCreateDescriptorSetLayout(dev, &dl, nullptr, &ray_dsl);
    const VkDescriptorPoolSize ps[2] = {{VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, MAX_FRAMES}, {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, MAX_FRAMES}};
    VkDescriptorPoolCreateInfo dp{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    dp.maxSets = MAX_FRAMES; dp.poolSizeCount = 2; dp.pPoolSizes = ps;
    vkCreateDescriptorPool(dev, &dp, nullptr, &ray_dpool);
    VkDescriptorSetAllocateInfo da{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    da.descriptorPool = ray_dpool; da.descriptorSetCount = 1; da.pSetLayouts = &ray_dsl;
    for (RayFrame& f : ray_frames) vkAllocateDescriptorSets(dev, &da, &f.dset);
}

// this picture's structure, into cb before the 3D's pass (its frame is waited for: nothing of it in use)
void VkRenderer::build_rays(VkCommandBuffer cb, const Scene& scene) {
    RayFrame& f = ray_frames[fr - frames];
    // the world's triangles: solid ones, then those with an alpha test (the shader looks at their texels)
    ray_tris[0].clear(); ray_tris[1].clear();
    auto take = [&](const std::vector<SceneVertex>& vs, size_t first, size_t count, bool tested_only) {
        for (size_t i = first; i + 3 <= first + count; i += 3) {
            const bool tested = (vs[i].flags & 8u) != 0;
            if (tested || !tested_only) ray_tris[tested].insert(ray_tris[tested].end(), &vs[i], &vs[i] + 3);
        }
    };
    for (const SceneViewport& v : scene.viewports) {
        if (v.priority >= 3 || v.x > 1.0f || v.x + v.w < 495.0f) continue;   // the HUD's, a mirror's: another eye
        take(scene.opaque, v.first_opaque, v.opaque_count, false);
        take(scene.alpha, v.first_alpha, v.alpha_count, true);
    }
    take(scene.ray_back, 0, scene.ray_back.size(), false);
    if (ray_tris[0].empty()) ray_tris[0].resize(3);   // (a structure must not be empty: a triangle of no size)
    const uint32_t n[2] = {uint32_t(ray_tris[0].size() / 3), uint32_t(ray_tris[1].size() / 3)};
    const VkBufferUsageFlags addr = VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, input = addr | VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR,
                             store = addr | VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR;
    ensure_buffer(f.verts, (n[0] + n[1]) * 3 * sizeof(SceneVertex), input | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, Mem::GPU_WRITTEN);
    memcpy(f.verts.map, ray_tris[0].data(), ray_tris[0].size() * sizeof(SceneVertex));
    memcpy(static_cast<SceneVertex*>(f.verts.map) + ray_tris[0].size(), ray_tris[1].data(), ray_tris[1].size() * sizeof(SceneVertex));
    ensure_buffer(f.inst, sizeof(VkAccelerationStructureInstanceKHR), input, Mem::GPU_WRITTEN);

    VkAccelerationStructureGeometryKHR g[3]{};
    VkAccelerationStructureBuildRangeInfoKHR range[3]{};
    for (int i = 0; i < 2; i++) {
        g[i].sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
        g[i].geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR;
        g[i].flags = i ? 0 : VK_GEOMETRY_OPAQUE_BIT_KHR;
        auto& t = g[i].geometry.triangles;
        t.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR;
        t.vertexFormat = VK_FORMAT_R32G32B32_SFLOAT;
        t.vertexData.deviceAddress = address(f.verts) + (i ? VkDeviceSize(n[0]) * 3 * sizeof(SceneVertex) : 0);
        t.vertexStride = sizeof(SceneVertex);
        t.maxVertex = std::max(n[i] * 3, 1u) - 1;
        t.indexType = VK_INDEX_TYPE_NONE_KHR;
        range[i].primitiveCount = n[i];
    }
    g[2].sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
    g[2].geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR;
    g[2].geometry.instances.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR;
    g[2].geometry.instances.data.deviceAddress = address(f.inst);
    range[2].primitiveCount = 1;

    const VkDeviceSize al = ray_scratch_align;
    static const bool fast_trace = getenv("M3_RAYS_TRACE") != nullptr;   // debug: a structure slower to build, quicker to ask
    auto build = [&](bool top, VkAccelerationStructureKHR& as, Buffer& mem, Buffer& scratch) {
        VkAccelerationStructureBuildGeometryInfoKHR bi{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR};
        bi.type = top ? VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR : VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
        bi.flags = fast_trace ? VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR : VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_BUILD_BIT_KHR;   // (built each picture)
        bi.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
        bi.geometryCount = top ? 1 : 2;
        bi.pGeometries = top ? &g[2] : g;
        const uint32_t one = 1;
        VkAccelerationStructureBuildSizesInfoKHR sz{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR};
        vkGetAccelerationStructureBuildSizesKHR(dev, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &bi, top ? &one : n, &sz);
        if (as) vkDestroyAccelerationStructureKHR(dev, as, nullptr);
        ensure_buffer(mem, sz.accelerationStructureSize, store, Mem::GPU);
        ensure_buffer(scratch, sz.buildScratchSize + al, addr | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, Mem::GPU);
        VkAccelerationStructureCreateInfoKHR ci{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR};
        ci.buffer = mem.buf; ci.size = sz.accelerationStructureSize; ci.type = bi.type;
        vkCreateAccelerationStructureKHR(dev, &ci, nullptr, &as);
        bi.dstAccelerationStructure = as;
        bi.scratchData.deviceAddress = (address(scratch) + al - 1) / al * al;
        const VkAccelerationStructureBuildRangeInfoKHR* r = top ? &range[2] : range;
        vkCmdBuildAccelerationStructuresKHR(cb, 1, &bi, &r);
        VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        mb.srcAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
        mb.dstAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR;
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
                             top ? VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT : VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR, 0, 1, &mb, 0, nullptr, 0, nullptr);
    };
    build(false, f.blas, f.blas_mem, f.blas_scratch);
    VkAccelerationStructureInstanceKHR in{};
    in.transform.matrix[0][0] = in.transform.matrix[1][1] = in.transform.matrix[2][2] = 1.0f;
    in.instanceCustomIndex = n[0];   // where the tested triangles begin
    in.mask = 0xff;
    VkAccelerationStructureDeviceAddressInfoKHR ai{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR};
    ai.accelerationStructure = f.blas;
    in.accelerationStructureReference = vkGetAccelerationStructureDeviceAddressKHR(dev, &ai);
    memcpy(f.inst.map, &in, sizeof in);
    build(true, f.tlas, f.tlas_mem, f.tlas_scratch);

    VkWriteDescriptorSetAccelerationStructureKHR wa{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR};
    wa.accelerationStructureCount = 1; wa.pAccelerationStructures = &f.tlas;
    const VkDescriptorBufferInfo bi{f.verts.buf, 0, VK_WHOLE_SIZE};
    VkWriteDescriptorSet w[2]{};
    w[0].sType = w[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w[0].pNext = &wa; w[0].dstSet = w[1].dstSet = f.dset;
    w[0].descriptorCount = w[1].descriptorCount = 1;
    w[0].descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
    w[1].dstBinding = 1; w[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER; w[1].pBufferInfo = &bi;
    vkUpdateDescriptorSets(dev, 2, w, 0, nullptr);
    static bool told = false;
    if (!told) {
        fprintf(stderr, "rays: %u solid + %u tested triangles (%zu turned away from the eye), structure %.1f MB\n", n[0], n[1], scene.ray_back.size() / 3, double(f.blas_mem.size) / 1048576);
        told = true;
    }
}

void VkRenderer::destroy_rays() {
    if (!rays) return;
    for (RayFrame& f : ray_frames) {
        if (f.blas) vkDestroyAccelerationStructureKHR(dev, f.blas, nullptr);
        if (f.tlas) vkDestroyAccelerationStructureKHR(dev, f.tlas, nullptr);
        for (Buffer* b : {&f.verts, &f.inst, &f.blas_mem, &f.blas_scratch, &f.tlas_mem, &f.tlas_scratch}) free_buffer(*b);
    }
    vkDestroyDescriptorPool(dev, ray_dpool, nullptr);
    vkDestroyDescriptorSetLayout(dev, ray_dsl, nullptr);
}

} // namespace m3
