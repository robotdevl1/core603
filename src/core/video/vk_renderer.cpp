// Our Vulkan renderer (see vk_renderer.h). Vulkan 1.3, dynamic rendering;
// on 1.1 GPUs render passes (vk_passes.cpp; TECHNICAL 17).
#include "vk_renderer.h"
#include "scene.h"
#include "../board/real3d.h"
#include "../platform/app_name.h"
#include "../platform/fs.h"
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <algorithm>
#include <cmath>
#include <chrono>

namespace m3 {

namespace {
const uint32_t model_vert_spv[] = {
#include "model.vert.inc"
};
const uint32_t model_frag_spv[] = {
#include "model.frag.inc"
};
const uint32_t model_around_frag_spv[] = {   // reflect.cpp
#include "model_around.frag.inc"
};
const uint32_t water_frag_spv[] = {
#include "water.frag.inc"
};
const uint32_t water_ms_frag_spv[] = {
#include "water_ms.frag.inc"
};
const uint32_t layer_vert_spv[] = {
#include "layer.vert.inc"
};
const uint32_t layer_frag_spv[] = {
#include "layer.frag.inc"
};
const uint32_t ui_vert_spv[] = {
#include "ui.vert.inc"
};
const uint32_t ui_frag_spv[] = {
#include "ui.frag.inc"
};
#define VKCHECK(x) do { VkResult r_ = (x); if (r_ != VK_SUCCESS) { fprintf(stderr, "vulkan: %s = %d\n", #x, int(r_)); } } while (0)

struct LayerPC { float rect[4]; float uv[4]; uint32_t index; float desat; float pad[2]; float fog[4], spot[4], spotc[4]; };
struct UiPC { float screen[2]; float time; float pad; UiFrame::Water water; };
static_assert(sizeof(UiPC) == 128 && sizeof(UiPC) <= 128);   // (128: what every device has)
PFN_vkGetInstanceProcAddr custom_gipa = nullptr;
}

void VkRenderer::use_loader(PFN_vkGetInstanceProcAddr gipa) { custom_gipa = gipa; }

bool VkRenderer::init(const std::vector<const char*>& instance_exts, std::string& err) {
    if (custom_gipa) volkInitializeCustom(custom_gipa);
    else if (volkInitialize() != VK_SUCCESS) { err = "the Vulkan loader could not be opened"; return false; }
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = plat::app_name().c_str();
    app.apiVersion = VK_API_VERSION_1_3;
    VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ici.pApplicationInfo = &app;
    std::vector<const char*> want_exts = instance_exts;
    for (const char* e : instance_exts) if (!strcmp(e, VK_KHR_SURFACE_EXTENSION_NAME)) want_swapchain = true;
    if (want_swapchain) {   // a window: its surface may offer more than plain sRGB (HDR, TECHNICAL 5m)
        uint32_t ni = 0;
        vkEnumerateInstanceExtensionProperties(nullptr, &ni, nullptr);
        std::vector<VkExtensionProperties> have(ni);
        vkEnumerateInstanceExtensionProperties(nullptr, &ni, have.data());
        for (const auto& e : have) if (!strcmp(e.extensionName, VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME)) { want_exts.push_back(VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME); break; }
    }
    ici.enabledExtensionCount = uint32_t(want_exts.size());
    ici.ppEnabledExtensionNames = want_exts.data();
    if (vkCreateInstance(&ici, nullptr, &inst) != VK_SUCCESS) { err = "Vulkan instance could not be created"; return false; }
    volkLoadInstanceOnly(inst);   // the device's functions: volkLoadDevice below (one device a process)
    if (!create_device(err)) return false;
    load_pipeline_file();
    hdr_on = hdr_for(settings);
    samples = samples_for(getenv("M3_MSAA") ? atoi(getenv("M3_MSAA")) : settings.msaa, hdr_on);
    size_3d(settings, samples, w3, h3);
    ao_level = ao_for(settings, samples);
    mblur_level = mblur_for(settings, samples);
    if (!create_pipelines(err)) return false;
    if (!create_ui_pipeline(err)) return false;
    sheets = make_image(2048, 1024, 4, VK_FORMAT_R16_UINT, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
    create_targets();
    return true;
}

bool VkRenderer::create_device(std::string& err) {
    uint32_t n = 0;
    vkEnumeratePhysicalDevices(inst, &n, nullptr);
    std::vector<VkPhysicalDevice> devs(n);
    vkEnumeratePhysicalDevices(inst, &n, devs.data());
    int best = -1, best_score = -1;
    for (uint32_t i = 0; i < n; i++) {
        VkPhysicalDeviceProperties p;
        vkGetPhysicalDeviceProperties(devs[i], &p);
        if (p.apiVersion < VK_API_VERSION_1_1) continue;   // 1.1: render passes (vk_passes.cpp)
        int score = p.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 3 : p.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? 2 : 1;
        if (getenv("M3_GPU_CPU") && p.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU) score = 10;
        score = score * 2 + (p.apiVersion >= VK_API_VERSION_1_3);   // a 1.3 GPU first among its kind
        if (score > best_score) { best = int(i); best_score = score; }
    }
    if (best < 0) { err = "no Vulkan 1.1 GPU found"; return false; }
    phys = devs[best];
    VkPhysicalDeviceProperties props;
    vkGetPhysicalDeviceProperties(phys, &props);
    device_name = props.deviceName;
    vendor_id = props.vendorID;
    {   // the driver's own words (Vulkan 1.2's driver properties; 1.1 drivers: the number alone)
        VkPhysicalDeviceDriverProperties dp{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES};
        VkPhysicalDeviceProperties2 p2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
        p2.pNext = &dp;
        if (props.apiVersion >= VK_API_VERSION_1_2) {
            vkGetPhysicalDeviceProperties2(phys, &p2);
            hud_over = dp.driverID == VK_DRIVER_ID_AMD_PROPRIETARY || dp.driverID == VK_DRIVER_ID_AMD_OPEN_SOURCE;
            driver_info = std::string(dp.driverName) + (dp.driverInfo[0] ? std::string(" ") + dp.driverInfo : "");
        }
        if (const char* o = getenv("M3_HUD_OVER")) hud_over = atoi(o) != 0;   // debug: 1 on any driver, 0 on none
        if (driver_info.empty()) {
            char v[48];
            const uint32_t d = props.driverVersion;
            if (vendor_id == 0x5143) snprintf(v, sizeof v, "driver %u.%u.%u", d >> 22, (d >> 12) & 0x3ff, d & 0xfff);   // Qualcomm: as a Vulkan version (512.490.0)
            else snprintf(v, sizeof v, "driver 0x%x", d);
            driver_info = v;
        }
    }
    const char* vk11 = getenv("M3_VK11");   // set and not "0"
    rp_path = props.apiVersion < VK_API_VERSION_1_3 || (vk11 && *vk11 && strcmp(vk11, "0"));
    vkGetPhysicalDeviceQueueFamilyProperties(phys, &n, nullptr);
    std::vector<VkQueueFamilyProperties> qf(n);
    vkGetPhysicalDeviceQueueFamilyProperties(phys, &n, qf.data());
    qfamily = UINT32_MAX;
    for (uint32_t i = 0; i < n; i++) if (qf[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) { qfamily = i; break; }
    if (qfamily == UINT32_MAX) { err = "no graphics queue"; return false; }
    float prio = 1.0f;
    VkDeviceQueueCreateInfo qci{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    qci.queueFamilyIndex = qfamily; qci.queueCount = 1; qci.pQueuePriorities = &prio;
    VkPhysicalDeviceVulkan13Features f13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    f13.dynamicRendering = VK_TRUE;
    f13.synchronization2 = VK_TRUE;
    VkPhysicalDeviceFeatures2 f2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
    f2.pNext = rp_path ? nullptr : &f13;
    std::vector<const char*> dexts;
    VkDeviceCreateInfo dci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    dci.pNext = &f2;
    dci.queueCreateInfoCount = 1; dci.pQueueCreateInfos = &qci;
    // the swapchain extension only with a window (it needs VK_KHR_surface on the instance)
    // and when the device has it (headless lavapipe may not)
    uint32_t ne = 0;
    vkEnumerateDeviceExtensionProperties(phys, nullptr, &ne, nullptr);
    std::vector<VkExtensionProperties> exts(ne);
    vkEnumerateDeviceExtensionProperties(phys, nullptr, &ne, exts.data());
    for (auto& e : exts) if (want_swapchain && !strcmp(e.extensionName, VK_KHR_SWAPCHAIN_EXTENSION_NAME)) dexts.push_back(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
    for (auto& e : exts) if (!dexts.empty() && !strcmp(e.extensionName, VK_EXT_HDR_METADATA_EXTENSION_NAME)) { dexts.push_back(VK_EXT_HDR_METADATA_EXTENSION_NAME); hdr_metadata = true; break; }
    dci.enabledExtensionCount = uint32_t(dexts.size()); dci.ppEnabledExtensionNames = dexts.data();
    if (vkCreateDevice(phys, &dci, nullptr, &dev) != VK_SUCCESS) { err = "Vulkan device could not be created"; return false; }
    volkLoadDevice(dev);   // straight to the driver, no loader trampoline
    vkGetDeviceQueue(dev, qfamily, 0, &queue);
    if (!rp_path) {   // looked up, not linked: the program also starts where only 1.1 is (Android before API 33)
        pfn_begin_rendering = PFN_vkCmdBeginRendering(vkGetDeviceProcAddr(dev, "vkCmdBeginRendering"));
        pfn_end_rendering = PFN_vkCmdEndRendering(vkGetDeviceProcAddr(dev, "vkCmdEndRendering"));
        if (!pfn_begin_rendering || !pfn_end_rendering) { err = "vkCmdBeginRendering not found"; return false; }
    }
    VkCommandPoolCreateInfo pci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pci.queueFamilyIndex = qfamily;
    vkCreateCommandPool(dev, &pci, nullptr, &pool);
    VkCommandBufferAllocateInfo cai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    cai.commandPool = pool; cai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY; cai.commandBufferCount = 1;
    VkFenceCreateInfo fci{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    VkSemaphoreCreateInfo sci{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    for (Frame& f : frames) {
        vkAllocateCommandBuffers(dev, &cai, &f.cmd);
        vkAllocateCommandBuffers(dev, &cai, &f.cmd_blit);
        vkCreateFence(dev, &fci, nullptr, &f.fence);
        vkCreateFence(dev, &fci, nullptr, &f.fence_blit);
        vkCreateSemaphore(dev, &sci, nullptr, &f.sem_acquire);
    }
    cmd = fr->cmd;
    if (const char* n = getenv("M3_FRAMES_IN_WORK")) frames_used = std::clamp(atoi(n), 1, MAX_FRAMES);   // debug: 1, each picture waits for the one before
    split_3d = getenv("M3_SPLIT_3D") && atoi(getenv("M3_SPLIT_3D"));
    if (getenv("M3_LOG_GPU_TIME")) {   // debug: where a picture's time goes
        VkPhysicalDeviceProperties pp;
        vkGetPhysicalDeviceProperties(phys, &pp);
        VkQueryPoolCreateInfo qi{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
        qi.queryType = VK_QUERY_TYPE_TIMESTAMP; qi.queryCount = GT_QUERIES * MAX_FRAMES;
        if (pp.limits.timestampComputeAndGraphics && vkCreateQueryPool(dev, &qi, nullptr, &gt.pool) == VK_SUCCESS) {
            gt.on = true; gt.period_ns = pp.limits.timestampPeriod;
        } else fprintf(stderr, "gpu time: no timestamps on this GPU\n");
    }
    VkSamplerCreateInfo smp{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    smp.magFilter = smp.minFilter = VK_FILTER_NEAREST;
    smp.addressModeU = smp.addressModeV = smp.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    vkCreateSampler(dev, &smp, nullptr, &sampler_nearest);
    smp.magFilter = smp.minFilter = VK_FILTER_LINEAR;
    vkCreateSampler(dev, &smp, nullptr, &sampler_linear);
    return true;
}

uint32_t VkRenderer::mem_type(uint32_t bits, VkMemoryPropertyFlags props) {
    VkPhysicalDeviceMemoryProperties mp;
    vkGetPhysicalDeviceMemoryProperties(phys, &mp);
    for (uint32_t i = 0; i < mp.memoryTypeCount; i++)
        if ((bits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & props) == props) return i;
    return 0;
}

VkRenderer::Image VkRenderer::make_image(uint32_t w, uint32_t h, uint32_t layers, VkFormat fmt, VkImageUsageFlags usage, VkImageAspectFlags aspect,
                                         VkSampleCountFlagBits samples) {
    Image im;
    VkImageCreateInfo ic{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ic.imageType = VK_IMAGE_TYPE_2D; ic.format = fmt; ic.extent = {w, h, 1};
    ic.mipLevels = 1; ic.arrayLayers = layers; ic.samples = samples;
    ic.tiling = VK_IMAGE_TILING_OPTIMAL; ic.usage = usage; ic.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VKCHECK(vkCreateImage(dev, &ic, nullptr, &im.img));
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(dev, im.img, &req);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = mem_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    VKCHECK(vkAllocateMemory(dev, &ai, nullptr, &im.mem));
    vkBindImageMemory(dev, im.img, im.mem, 0);
    VkImageViewCreateInfo vc{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vc.image = im.img;
    vc.viewType = layers > 1 ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D;
    vc.format = fmt;
    vc.subresourceRange = {aspect, 0, 1, 0, layers};
    VKCHECK(vkCreateImageView(dev, &vc, nullptr, &im.view));
    return im;
}

void VkRenderer::free_image(Image& i) {
    if (i.view) vkDestroyImageView(dev, i.view, nullptr);
    if (i.img) vkDestroyImage(dev, i.img, nullptr);
    if (i.mem) vkFreeMemory(dev, i.mem, nullptr);
    i = Image{};
}

VkRenderer::Buffer VkRenderer::make_buffer(VkDeviceSize size, VkBufferUsageFlags usage) {
    Buffer b;
    VkBufferCreateInfo bc{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bc.size = size; bc.usage = usage;
    VKCHECK(vkCreateBuffer(dev, &bc, nullptr, &b.buf));
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(dev, b.buf, &req);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = mem_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    VKCHECK(vkAllocateMemory(dev, &ai, nullptr, &b.mem));
    vkBindBufferMemory(dev, b.buf, b.mem, 0);
    vkMapMemory(dev, b.mem, 0, size, 0, &b.map);
    b.size = size;
    return b;
}

void VkRenderer::free_buffer(Buffer& b) {
    if (b.buf) { vkUnmapMemory(dev, b.mem); vkDestroyBuffer(dev, b.buf, nullptr); vkFreeMemory(dev, b.mem, nullptr); }
    b = Buffer{};
}

void VkRenderer::ensure_buffer(Buffer& b, VkDeviceSize size, VkBufferUsageFlags usage) {
    if (b.size >= size) return;
    free_buffer(b);
    b = make_buffer(std::max<VkDeviceSize>(size, b.size * 2), usage);
}

void VkRenderer::barrier(VkCommandBuffer cb, VkImage img, VkImageLayout from, VkImageLayout to, VkImageAspectFlags aspect,
                         VkPipelineStageFlags src, VkAccessFlags srca, VkPipelineStageFlags dst, VkAccessFlags dsta, uint32_t layers) {
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.oldLayout = from; b.newLayout = to;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = img;
    b.subresourceRange = {aspect, 0, 1, 0, layers};
    b.srcAccessMask = srca; b.dstAccessMask = dsta;
    vkCmdPipelineBarrier(cb, src, dst, 0, 0, nullptr, 0, nullptr, 1, &b);
}

namespace {
VkShaderModule shader(VkDevice dev, const uint32_t* code, size_t bytes) {
    VkShaderModuleCreateInfo c{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    c.codeSize = bytes; c.pCode = code;
    VkShaderModule m;
    vkCreateShaderModule(dev, &c, nullptr, &m);
    return m;
}
}

namespace {
struct ViewData { float spot[4], spotc[4], spotd[4], shadow[3][4], shadow_sun[4], shadow_how[4]; uint32_t shadow_cells[128]; float shadow_feet[SHADOW_FEET][4][4]; float reflect[4], sky[2][4]; };   // model.frag's View (std140)
}

void VkRenderer::ensure_views(Frame& f, size_t n) {
    if (!view_stride) {
        VkPhysicalDeviceProperties p;
        vkGetPhysicalDeviceProperties(phys, &p);
        const VkDeviceSize a = std::max<VkDeviceSize>(p.limits.minUniformBufferOffsetAlignment, 16);
        view_stride = (sizeof(ViewData) + a - 1) / a * a;
    }
    if (f.views.size >= n * view_stride) return;
    ensure_buffer(f.views, n * view_stride, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
    memset(f.views.map, 0, size_t(f.views.size));
    const VkDescriptorBufferInfo bi{f.views.buf, 0, sizeof(ViewData)};
    VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    w.dstSet = f.dset; w.dstBinding = 3; w.descriptorCount = 1; w.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC; w.pBufferInfo = &bi;
    vkUpdateDescriptorSets(dev, 1, &w, 0, nullptr);
}

bool VkRenderer::create_pipelines(std::string& err) {
  if (!model_layout) {   // layouts and descriptors once; the pipelines again when the sample count changes
    VkDescriptorSetLayoutBinding b[6]{};
    b[5].binding = 5; b[5].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; b[5].descriptorCount = 1; b[5].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;   // the surroundings (reflect.cpp)
    b[4].binding = 4; b[4].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; b[4].descriptorCount = 1; b[4].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;   // the live shadows' map
    b[3].binding = 3; b[3].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC; b[3].descriptorCount = 1; b[3].stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;   // ViewData
    b[2].binding = 2; b[2].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER; b[2].descriptorCount = 1; b[2].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;   // point lights (flame light)
    b[0].binding = 0; b[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; b[0].descriptorCount = 1; b[0].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    b[1].binding = 1; b[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; b[1].descriptorCount = 2; b[1].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    VkDescriptorSetLayoutCreateInfo dl{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    dl.bindingCount = 6; dl.pBindings = b;
    vkCreateDescriptorSetLayout(dev, &dl, nullptr, &dsl);
    VkDescriptorPoolSize ps[3] = {{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 5 * MAX_FRAMES}, {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, MAX_FRAMES}, {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, MAX_FRAMES}};
    VkDescriptorPoolCreateInfo dp{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    dp.maxSets = MAX_FRAMES; dp.poolSizeCount = 3; dp.pPoolSizes = ps;
    vkCreateDescriptorPool(dev, &dp, nullptr, &dpool);
    VkDescriptorSetAllocateInfo da{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    da.descriptorPool = dpool; da.descriptorSetCount = 1; da.pSetLayouts = &dsl;
    for (Frame& f : frames) {
        vkAllocateDescriptorSets(dev, &da, &f.dset);
        // the point lights: MAX_LIGHTS of 2 vec4s, written each frame
        f.lights = make_buffer(MAX_LIGHTS * 32, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
        memset(f.lights.map, 0, MAX_LIGHTS * 32);
        VkDescriptorBufferInfo bi{f.lights.buf, 0, MAX_LIGHTS * 32};
        VkWriteDescriptorSet lw{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        lw.dstSet = f.dset; lw.dstBinding = 2; lw.descriptorCount = 1; lw.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER; lw.pBufferInfo = &bi;
        vkUpdateDescriptorSets(dev, 1, &lw, 0, nullptr);
        ensure_views(f, 16);
    }
    create_shadow_map();
    create_reflect();

    VkPushConstantRange mpc{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, MODEL_PC_BYTES};
    VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pl.setLayoutCount = 1; pl.pSetLayouts = &dsl; pl.pushConstantRangeCount = 1; pl.pPushConstantRanges = &mpc;
    vkCreatePipelineLayout(dev, &pl, nullptr, &model_layout);
    VkPushConstantRange lpc{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(LayerPC)};
    pl.pPushConstantRanges = &lpc;
    vkCreatePipelineLayout(dev, &pl, nullptr, &layer_layout);
  }

    VkShaderModule mv = shader(dev, model_vert_spv, sizeof model_vert_spv), mf = shader(dev, model_frag_spv, sizeof model_frag_spv);
    pipe_filter = filter_now();
    // model.frag's constants: 0 FILTER, 1 DEPTH_ALPHA (a depth-only pass's
    // least alpha: layer 0's nearest are its nearly solid texels only), 2 SHADOW, 3 REFLECT, 4 COAT_AMOUNT, 5 MIPS
    const VkSpecializationMapEntry spec_entry[6] = {{0, 0, sizeof(int32_t)}, {1, sizeof(int32_t), sizeof(float)}, {2, 8, sizeof(int32_t)}, {3, 12, sizeof(int32_t)}, {4, 16, sizeof(float)}, {5, 20, sizeof(int32_t)}};
    static const int mips = getenv("M3_MIPS") ? atoi(getenv("M3_MIPS")) : 1;   // debug: 0 the textures' full size only
    static const bool reflect_show = getenv("M3_REFLECT_SHOW") != nullptr;   // debug: the reflection alone
    static const float reflect_amount = getenv("M3_REFLECT_AMOUNT") ? float(atof(getenv("M3_REFLECT_AMOUNT"))) : 1.0f;   // debug
    struct { int32_t filter; float depth_alpha; int32_t shadow, reflect; float coat; int32_t mips; } spec_data{pipe_filter, 1.0f / 32.0f, shadow_level, 0, reflect_amount, mips};   // (reflect: build_coat only)
    const VkSpecializationInfo spec{6, spec_entry, sizeof spec_data, &spec_data};
    VkShaderModule lv = shader(dev, layer_vert_spv, sizeof layer_vert_spv), lf = shader(dev, layer_frag_spv, sizeof layer_frag_spv);

    // ncol 2: with bloom's glow mask as a second target (pass A); single: pass B's (1 sample, no depth)
    // wf: water.frag, while its pipelines are made; coverage false: no alpha to coverage (what is marked under the water)
    VkShaderModule wf = VK_NULL_HANDLE;
    bool apart = false;   // hud_over's: the alpha is what is behind's share left (0 where opaque)
    bool small = false;   // the surroundings' pass (reflect.cpp): one sample, 8 bits a colour
    auto build = [&](bool model, bool blend, bool depth_write, VkPipeline& out, int ncol = 1, bool single = false, bool colour = true, bool coverage = true) {
        VkPipelineShaderStageCreateInfo st[2]{};
        st[0].sType = st[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        st[0].stage = VK_SHADER_STAGE_VERTEX_BIT; st[0].module = model ? mv : lv; st[0].pName = "main";
        st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT; st[1].module = wf ? wf : model ? mf : lf; st[1].pName = "main";
        if (model && !wf) st[1].pSpecializationInfo = &spec;
        VkVertexInputBindingDescription vb{0, sizeof(SceneVertex), VK_VERTEX_INPUT_RATE_VERTEX};
        VkVertexInputAttributeDescription va[10] = {
            {0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(SceneVertex, pos)},
            {1, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(SceneVertex, uv)},
            {2, 0, VK_FORMAT_R32_SFLOAT, offsetof(SceneVertex, shade)},
            {3, 0, VK_FORMAT_R32_UINT, offsetof(SceneVertex, color)},
            {4, 0, VK_FORMAT_R32_UINT, offsetof(SceneVertex, tex0)},
            {5, 0, VK_FORMAT_R32_UINT, offsetof(SceneVertex, flags)},
            {6, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(SceneVertex, normal)},
            {7, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(SceneVertex, probe)},
            {8, 0, VK_FORMAT_R32_UINT, offsetof(SceneVertex, lights)},
            {9, 0, VK_FORMAT_R32_SFLOAT, offsetof(SceneVertex, lod)},
        };
        VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        if (model) { vi.vertexBindingDescriptionCount = 1; vi.pVertexBindingDescriptions = &vb; vi.vertexAttributeDescriptionCount = 10; vi.pVertexAttributeDescriptions = va; }
        VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
        ia.topology = model ? VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST : VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
        VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
        vp.viewportCount = 1; vp.scissorCount = 1;
        VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        rs.polygonMode = VK_POLYGON_MODE_FILL; rs.cullMode = VK_CULL_MODE_NONE; rs.lineWidth = 1.0f;
        VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
        ms.rasterizationSamples = single || small ? VK_SAMPLE_COUNT_1_BIT : samples;
        // opaque polygons' alpha test as coverage when multisampled (model.frag)
        ms.alphaToCoverageEnable = model && !blend && colour && coverage && ms.rasterizationSamples != VK_SAMPLE_COUNT_1_BIT;
        VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
        ds.depthTestEnable = model; ds.depthWriteEnable = depth_write;
        ds.depthCompareOp = getenv("M3_DEPTH_STRICT") ? VK_COMPARE_OP_GREATER : VK_COMPARE_OP_GREATER_OR_EQUAL; // reversed depth
        VkPipelineColorBlendAttachmentState cb{};
        cb.colorWriteMask = colour ? 0xf : 0;
        if (blend) {
            cb.blendEnable = VK_TRUE;
            cb.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA; cb.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
            cb.colorBlendOp = VK_BLEND_OP_ADD;
            cb.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE; cb.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
            cb.alphaBlendOp = VK_BLEND_OP_ADD;
        }
        if (apart) {
            if (!blend) { cb.blendEnable = VK_TRUE; cb.srcColorBlendFactor = VK_BLEND_FACTOR_ONE; cb.dstColorBlendFactor = VK_BLEND_FACTOR_ZERO; cb.colorBlendOp = cb.alphaBlendOp = VK_BLEND_OP_ADD; }
            cb.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
            cb.dstAlphaBlendFactor = blend ? VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA : VK_BLEND_FACTOR_ZERO;
        }
        // the glow blended as the colour is (its own alpha: model.frag): the
        // same state for both targets (no independentBlend needed)
        VkPipelineColorBlendAttachmentState cb2[2] = {cb, cb};
        VkPipelineColorBlendStateCreateInfo cbs{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        cbs.attachmentCount = uint32_t(ncol); cbs.pAttachments = cb2;
        VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo dys{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
        dys.dynamicStateCount = 2; dys.pDynamicStates = dyn;
        VkFormat cf[2] = {small ? AROUND_FMT : color_fmt(), glow_fmt()};
        VkPipelineRenderingCreateInfo ri{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
        ri.colorAttachmentCount = uint32_t(ncol); ri.pColorAttachmentFormats = cf;
        ri.depthAttachmentFormat = single ? VK_FORMAT_UNDEFINED : DEPTH_FMT;
        VkGraphicsPipelineCreateInfo gp{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
        pipeline_target(gp, ri, ms.rasterizationSamples);
        gp.stageCount = 2; gp.pStages = st;
        gp.pVertexInputState = &vi; gp.pInputAssemblyState = &ia; gp.pViewportState = &vp;
        gp.pRasterizationState = &rs; gp.pMultisampleState = &ms; gp.pDepthStencilState = &ds;
        gp.pColorBlendState = &cbs; gp.pDynamicState = &dys;
        gp.layout = wf ? water_layout : model ? model_layout : layer_layout;
        return vkCreateGraphicsPipelines(dev, pipe_cache, 1, &gp, nullptr, &out) == VK_SUCCESS;
    };
    bool ok = build(true, false, true, pipe_opaque) && build(true, true, false, pipe_alpha) && build(true, true, true, pipe_alpha_z) && build(false, true, false, pipe_layer);
    if (hud_over && samples != VK_SAMPLE_COUNT_1_BIT) {
        apart = true;
        ok = ok && build(true, false, true, hud_apart.opaque) && build(true, true, false, hud_apart.alpha) && build(true, true, true, hud_apart.alpha_z);
        apart = false;
    }
    // bloom's (TECHNICAL 5d "Bloom"): pass A with the glow mask, pass B's HUD layer
    ok = ok && build(true, false, true, pipe_opaque_g, 2) && build(true, true, false, pipe_alpha_g, 2) && build(true, true, true, pipe_alpha_z_g, 2) &&
         build(false, true, false, pipe_layer_g, 2) && build(false, true, false, pipe_layer_1x, 1, true);
    // the same without the live shadows' code, for what can take none (TECHNICAL 5k "Only where one can fall"); the depth-only ones never have it
    auto build_plain = [&](bool solid) {
        spec_data.shadow = 0;
        for (int g = 0; g < 2 && ok && shadow_level > 0; g++) {
            PlainPipes& q = plain[g];
            if (solid) { ok = build(true, true, true, q.solid, g + 1); continue; }
            ok = build(true, false, true, q.opaque, g + 1) && build(true, true, false, q.alpha, g + 1) && build(true, true, true, q.alpha_z, g + 1);
            if (ok && water_made) ok = build(true, false, true, q.under, g + 1, false, true, false);
        }
    };
    // and with the reflections' code, for the cars alone (reflect.cpp)
    auto build_coat = [&](bool solid) {
        if (!reflect_made) return;
        spec_data.shadow = shadow_level; spec_data.reflect = reflect_show ? 2 : 1;
        for (int g = 0; g < 2 && ok; g++) {
            PlainPipes& q = coat[g];
            if (solid) ok = build(true, true, true, q.solid, g + 1);
            else ok = build(true, false, true, q.opaque, g + 1) && build(true, true, false, q.alpha, g + 1) && build(true, true, true, q.alpha_z, g + 1);
        }
        spec_data.shadow = spec_data.reflect = 0;
    };
    build_plain(false);
    build_coat(false);
    ok = ok && build(true, false, true, pipe_alpha_depth, 1, false, false) && build(true, false, true, pipe_alpha_depth_g, 2, false, false);
    static const float layer0_alpha = getenv("M3_LAYER0_ALPHA") ? float(atof(getenv("M3_LAYER0_ALPHA"))) : 0.75f;   // debug
    if (water_made) {
        spec_data.shadow = shadow_level;
        ok = ok && build(true, false, true, pipe_under, 1, false, true, false) && build(true, false, true, pipe_under_g, 2, false, true, false);
        wf = samples != VK_SAMPLE_COUNT_1_BIT ? shader(dev, water_ms_frag_spv, sizeof water_ms_frag_spv) : shader(dev, water_frag_spv, sizeof water_frag_spv);
        ok = ok && build(true, false, false, pipe_water, 1, false, true, false) && build(true, false, false, pipe_water_g, 2, false, true, false);
        vkDestroyShaderModule(dev, wf, nullptr);
        wf = VK_NULL_HANDLE;
    }
    spec_data.shadow = 0;
    spec_data.depth_alpha = layer0_alpha;
    ok = ok && build(true, false, true, pipe_alpha_depth0, 1, false, false) && build(true, false, true, pipe_alpha_depth0_g, 2, false, false);
    spec_data.depth_alpha = 0.98f;   // the solid pass (model.frag)
    spec_data.shadow = shadow_level;
    ok = ok && build(true, true, true, pipe_alpha_solid) && build(true, true, true, pipe_alpha_solid_g, 2);
    if (hud_over && samples != VK_SAMPLE_COUNT_1_BIT) { apart = true; ok = ok && build(true, true, true, hud_apart.solid); apart = false; }
    build_plain(true);
    build_coat(true);
    if (reflect_made) {
        spec_data.depth_alpha = 1.0f / 32.0f; spec_data.shadow = 0; small = true;
        vkDestroyShaderModule(dev, mf, nullptr);
        mf = shader(dev, model_around_frag_spv, sizeof model_around_frag_spv);
        ok = ok && build(true, false, true, pipe_around);
    }
    vkDestroyShaderModule(dev, mv, nullptr); vkDestroyShaderModule(dev, mf, nullptr);
    vkDestroyShaderModule(dev, lv, nullptr); vkDestroyShaderModule(dev, lf, nullptr);
    if (!ok) err = "Vulkan pipelines could not be created";
    return ok && create_bloom_pipelines(err) && create_scale_pipelines(err) && create_ao_pipelines(err) && create_wet_pipelines(err) && create_mblur_pipelines(err) && create_shadow_pipeline(err);
}

bool VkRenderer::create_ui_pipeline(std::string& err) {
  if (!ui_layout) {   // once; the pipelines again when the sample count changes
    VkDescriptorSetLayoutBinding b[2]{};   // the atlas (or the background's picture), the title's layers
    for (uint32_t i = 0; i < 2; i++) {
        b[i].binding = i; b[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; b[i].descriptorCount = 1; b[i].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    }
    VkDescriptorSetLayoutCreateInfo dl{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    dl.bindingCount = 2; dl.pBindings = b;
    vkCreateDescriptorSetLayout(dev, &dl, nullptr, &ui_dsl);
    VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 4};
    VkDescriptorPoolCreateInfo dp{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    dp.maxSets = 2; dp.poolSizeCount = 1; dp.pPoolSizes = &ps;
    vkCreateDescriptorPool(dev, &dp, nullptr, &ui_dpool);
    VkDescriptorSetAllocateInfo da{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    da.descriptorPool = ui_dpool; da.descriptorSetCount = 1; da.pSetLayouts = &ui_dsl;
    vkAllocateDescriptorSets(dev, &da, &ui_dset);
    vkAllocateDescriptorSets(dev, &da, &bg_dset);
    make_atlas(ATLAS_W);
    set_ui_title({0}, 1, 1, 1);   // (one clear texel until a game has one: the sets are whole)

    VkPushConstantRange pcr{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(UiPC)};
    VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pl.setLayoutCount = 1; pl.pSetLayouts = &ui_dsl; pl.pushConstantRangeCount = 1; pl.pPushConstantRanges = &pcr;
    vkCreatePipelineLayout(dev, &pl, nullptr, &ui_layout);
  }

    VkShaderModule vs = shader(dev, ui_vert_spv, sizeof ui_vert_spv), fs = shader(dev, ui_frag_spv, sizeof ui_frag_spv);
    VkPipelineShaderStageCreateInfo st[2]{};
    st[0].sType = st[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    st[0].stage = VK_SHADER_STAGE_VERTEX_BIT; st[0].module = vs; st[0].pName = "main";
    st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT; st[1].module = fs; st[1].pName = "main";
    VkVertexInputBindingDescription vb{0, sizeof(UiVertex), VK_VERTEX_INPUT_RATE_VERTEX};
    VkVertexInputAttributeDescription va[6] = {
        {0, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(UiVertex, x)},
        {1, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(UiVertex, u)},
        {2, 0, VK_FORMAT_R8G8B8A8_UNORM, offsetof(UiVertex, color)},
        {3, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(UiVertex, hw)},
        {4, 0, VK_FORMAT_R32_SFLOAT, offsetof(UiVertex, border)},
        {5, 0, VK_FORMAT_R32_UINT, offsetof(UiVertex, mode)},
    };
    VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    vi.vertexBindingDescriptionCount = 1; vi.pVertexBindingDescriptions = &vb; vi.vertexAttributeDescriptionCount = 6; vi.pVertexAttributeDescriptions = va;
    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    vp.viewportCount = 1; vp.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.polygonMode = VK_POLYGON_MODE_FILL; rs.cullMode = VK_CULL_MODE_NONE; rs.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = samples;   // drawn in the game's pass
    VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    VkPipelineColorBlendAttachmentState cb{};
    cb.colorWriteMask = 0xf;
    cb.blendEnable = VK_TRUE;
    cb.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA; cb.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    cb.colorBlendOp = VK_BLEND_OP_ADD;
    cb.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE; cb.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    cb.alphaBlendOp = VK_BLEND_OP_ADD;
    VkPipelineColorBlendStateCreateInfo cbs{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    cbs.attachmentCount = 1; cbs.pAttachments = &cb;
    VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dys{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dys.dynamicStateCount = 2; dys.pDynamicStates = dyn;
    VkFormat cf = color_fmt();
    VkPipelineRenderingCreateInfo ri{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    ri.colorAttachmentCount = 1; ri.pColorAttachmentFormats = &cf; ri.depthAttachmentFormat = DEPTH_FMT;
    VkGraphicsPipelineCreateInfo gp{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    pipeline_target(gp, ri, ms.rasterizationSamples);
    gp.stageCount = 2; gp.pStages = st;
    gp.pVertexInputState = &vi; gp.pInputAssemblyState = &ia; gp.pViewportState = &vp;
    gp.pRasterizationState = &rs; gp.pMultisampleState = &ms; gp.pDepthStencilState = &ds;
    gp.pColorBlendState = &cbs; gp.pDynamicState = &dys;
    gp.layout = ui_layout;
    bool ok = vkCreateGraphicsPipelines(dev, pipe_cache, 1, &gp, nullptr, &pipe_ui) == VK_SUCCESS;
    // bloom's pass B (1 sample, no depth: TECHNICAL 5d "Bloom")
    ri.depthAttachmentFormat = VK_FORMAT_UNDEFINED;
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    pipeline_target(gp, ri, ms.rasterizationSamples);
    ok = ok && vkCreateGraphicsPipelines(dev, pipe_cache, 1, &gp, nullptr, &pipe_ui_1x) == VK_SUCCESS;
    // the same for the background's own pass (no depth, no blending)
    cb.blendEnable = VK_FALSE;
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    ok = ok && vkCreateGraphicsPipelines(dev, pipe_cache, 1, &gp, nullptr, &pipe_ui_bg) == VK_SUCCESS;
    vkDestroyShaderModule(dev, vs, nullptr);
    vkDestroyShaderModule(dev, fs, nullptr);
    if (!ok) err = "Vulkan UI pipeline could not be created";
    save_pipeline_file();   // (the last made of each round: init, set_output, ...)
    return ok;
}

// The file: the driver's own data, which begins with the GPU's and the
// driver's numbers; another's is not given to it
void VkRenderer::load_pipeline_file() {
    if (pipeline_file.empty()) return;
    std::vector<uint8_t> d;
    if (FILE* f = fopen(pipeline_file.c_str(), "rb")) {
        uint8_t b[65536];
        for (size_t n; (n = fread(b, 1, sizeof b, f)) > 0;) d.insert(d.end(), b, b + n);
        fclose(f);
    }
    VkPhysicalDeviceProperties p;
    vkGetPhysicalDeviceProperties(phys, &p);
    uint32_t h[4];   // VkPipelineCacheHeaderVersionOne
    if (d.size() < 32 || (memcpy(h, d.data(), 16), h[0] != 32 || h[1] != VK_PIPELINE_CACHE_HEADER_VERSION_ONE || h[2] != p.vendorID || h[3] != p.deviceID) ||
        memcmp(d.data() + 16, p.pipelineCacheUUID, VK_UUID_SIZE)) d.clear();
    VkPipelineCacheCreateInfo ci{VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
    ci.initialDataSize = d.size(); ci.pInitialData = d.data();
    if (vkCreatePipelineCache(dev, &ci, nullptr, &pipe_cache) != VK_SUCCESS) {
        ci.initialDataSize = 0; d.clear();
        if (vkCreatePipelineCache(dev, &ci, nullptr, &pipe_cache) != VK_SUCCESS) pipe_cache = VK_NULL_HANDLE;
    }
    pipe_saved = d.size();
}

void VkRenderer::save_pipeline_file() {
    size_t n = 0;
    if (!pipe_cache || vkGetPipelineCacheData(dev, pipe_cache, &n, nullptr) != VK_SUCCESS || n == pipe_saved) return;
    std::vector<uint8_t> d(n);
    if (vkGetPipelineCacheData(dev, pipe_cache, &n, d.data()) != VK_SUCCESS) return;
    const std::string t = pipeline_file + ".new";
    FILE* f = fopen(t.c_str(), "wb");
    if (!f) return;
    const bool whole = fwrite(d.data(), 1, n, f) == n;
    if (fclose(f) == 0 && whole && plat::replace_file(t, pipeline_file)) pipe_saved = d.size();
}

void VkRenderer::make_atlas(int w) {
    ui_atlas = make_image(uint32_t(w), ATLAS_H, 1, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
    atlas_img_w = w;
    atlas_ready = false;
    VkDescriptorImageInfo ii{sampler_linear, ui_atlas.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet s{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    s.dstSet = ui_dset; s.dstBinding = 0; s.descriptorCount = 1; s.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; s.pImageInfo = &ii;
    vkUpdateDescriptorSets(dev, 1, &s, 0, nullptr);
}

void VkRenderer::set_ui_atlas(const uint32_t* rgba, int w, int h) {
    w = std::min(w, int(ATLAS_W_MAX)); h = std::min(h, int(ATLAS_H));
    pending_atlas.assign(rgba, rgba + size_t(w) * h);
    atlas_w = w; atlas_h = h;
    atlas_dirty = true;
}

void VkRenderer::set_ui_title(std::vector<uint32_t> rgba, int w, int h, int layers) {
    if (w <= 0 || h <= 0 || layers <= 0 || rgba.size() != size_t(w) * h * layers) return;
    pending_title = std::move(rgba);
    title_w = w; title_h = h; title_layers = layers;
    title_dirty = true;
}

void VkRenderer::write_title_sets() {
    VkDescriptorImageInfo ii{sampler_linear, ui_title.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet w[2]{};
    for (int i = 0; i < 2; i++) {
        w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w[i].dstSet = i ? bg_dset : ui_dset; w[i].dstBinding = 1; w[i].descriptorCount = 1;
        w[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; w[i].pImageInfo = &ii;
    }
    vkUpdateDescriptorSets(dev, 2, w, 0, nullptr);
}

void VkRenderer::create_targets() {
    color = make_image(uint32_t(settings.width), uint32_t(settings.height), 1, color_fmt(),
                       VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
    if (scaled())
        color_3d = make_image(uint32_t(w3), uint32_t(h3), 1, color_fmt(),
                              VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
    if (mblur_level)
        blurred = make_image(uint32_t(w3), uint32_t(h3), 1, color_fmt(), VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
    create_bloom_targets();
    create_scale_targets();
    depth = make_image(uint32_t(w3), uint32_t(h3), 1, DEPTH_FMT,
                       VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | (water_made || split_3d || ao_level || wet_made || mblur_level ? VK_IMAGE_USAGE_SAMPLED_BIT : 0), VK_IMAGE_ASPECT_DEPTH_BIT, samples);
    if (samples != VK_SAMPLE_COUNT_1_BIT)
        color_ms = make_image(uint32_t(w3), uint32_t(h3), 1, color_fmt(),
                              VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | (water_made || split_3d || ao_level || wet_made ? 0 : VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT), VK_IMAGE_ASPECT_COLOR_BIT, samples);
    create_water_targets();
    create_ao_targets();
    create_wet_targets();
    create_mblur_targets();
    if (hdr_set) write_hdr_set();
    // the menu's background: full resolution up to 1440 lines (beyond, it is
    // soft enough to scale; its noise is the menu's main GPU cost)
    float k = std::min(1.0f, 1440.0f / float(settings.height));
    bg_w = std::max(16, int(float(settings.width) * k));
    bg_h = std::max(16, int(float(settings.height) * k));
    bg_img = make_image(uint32_t(bg_w), uint32_t(bg_h), 1, color_fmt(), VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
    if (bg_dset) {
        VkDescriptorImageInfo ii{sampler_linear, bg_img.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        w.dstSet = bg_dset; w.dstBinding = 0; w.descriptorCount = 1; w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; w.pImageInfo = &ii;
        vkUpdateDescriptorSets(dev, 1, &w, 0, nullptr);
    }
}

void VkRenderer::destroy_targets() {
    destroy_framebuffers();   // (the 1.1 path's: they name the targets' views)
    free_image(color); free_image(depth); free_image(bg_img);
    if (color_ms.img) free_image(color_ms);
    color_ms = Image{};
    destroy_bloom_targets();
    destroy_scale_targets();
    destroy_water_targets();
    destroy_ao_targets();
    destroy_wet_targets();
    destroy_mblur_targets();
}

// anti-aliasing (TECHNICAL.md 5c): the most samples up to want that the GPU
// has for both the colour and the depth target
VkSampleCountFlagBits VkRenderer::samples_for(int want, bool hdr) const {
    VkPhysicalDeviceProperties p;
    vkGetPhysicalDeviceProperties(phys, &p);
    VkSampleCountFlags ok = p.limits.framebufferColorSampleCounts & p.limits.framebufferDepthSampleCounts;
    if (hdr) {   // (the limits speak of formats in general: this one asked)
        VkImageFormatProperties f{};
        if (vkGetPhysicalDeviceImageFormatProperties(phys, VK_FORMAT_R16G16B16A16_SFLOAT, VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL,
                                                     VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, 0, &f) == VK_SUCCESS) ok &= f.sampleCounts;
    }
    for (int n = 8; n > 1; n /= 2)
        if (n <= want && (ok & VkSampleCountFlags(n))) return VkSampleCountFlagBits(n);
    return VK_SAMPLE_COUNT_1_BIT;
}

void VkRenderer::destroy_pass_pipelines() {
    for (VkPipeline* p : {&pipe_around, &pipe_opaque, &pipe_alpha, &pipe_alpha_z, &pipe_layer, &pipe_ui, &pipe_ui_bg, &pipe_alpha_depth, &pipe_alpha_depth_g, &pipe_alpha_depth0, &pipe_alpha_depth0_g, &pipe_alpha_solid, &pipe_alpha_solid_g,
                          &pipe_opaque_g, &pipe_alpha_g, &pipe_alpha_z_g, &pipe_layer_g, &pipe_layer_1x, &pipe_ui_1x,
                          &pipe_water, &pipe_water_g, &pipe_under, &pipe_under_g, &pipe_scale, &pipe_scale_hud, &pipe_scale_over, &hud_apart.opaque, &hud_apart.alpha, &hud_apart.alpha_z, &hud_apart.solid, &pipe_ao[0], &pipe_ao[1], &pipe_ao[2], &pipe_ao[3], &pipe_wet[0], &pipe_wet[1], &pipe_wet[2], &pipe_wet[3], &pipe_mblur[0], &pipe_mblur[1], &pipe_mblur[2], &pipe_mblur[3], &pipe_mblur[4], &pipe_mblur[5], &pipe_shadow, &pipe_bloom_comp,
                          &plain[0].opaque, &plain[0].alpha, &plain[0].alpha_z, &plain[0].solid, &plain[0].under,
                          &plain[1].opaque, &plain[1].alpha, &plain[1].alpha_z, &plain[1].solid, &plain[1].under,
                          &coat[0].opaque, &coat[0].alpha, &coat[0].alpha_z, &coat[0].solid,
                          &coat[1].opaque, &coat[1].alpha, &coat[1].alpha_z, &coat[1].solid}) {
        if (*p) vkDestroyPipeline(dev, *p, nullptr);
        *p = VK_NULL_HANDLE;
    }
}

int VkRenderer::filter_now() const {
    static const int filter_env = getenv("M3_TEX_FILTER") ? atoi(getenv("M3_TEX_FILTER")) : -1;   // debug: RenderSettings::texture_filter
    return std::clamp(filter_env >= 0 ? filter_env : settings.texture_filter, 0, 2);
}

void VkRenderer::set_output(const RenderSettings& s) {
    static const int msaa_env = getenv("M3_MSAA") ? atoi(getenv("M3_MSAA")) : -1;   // debug: RenderSettings::msaa
    const bool hdr = hdr_for(s);
    const VkSampleCountFlagBits want = samples_for(msaa_env >= 0 ? msaa_env : s.msaa, hdr);
    int nw3, nh3;
    size_3d(s, want, nw3, nh3);
    const int ao = ao_for(s, want), mblur = mblur_for(s, want);
    if (s.width == settings.width && s.height == settings.height && want == samples && nw3 == w3 && nh3 == h3 && ao == ao_level && mblur == mblur_level && hdr == hdr_on) { settings = s; return; }
    wait_all();
    destroy_targets();
    settings = s;
    w3 = nw3; h3 = nh3;
    if (want != samples || ao != ao_level || mblur != mblur_level || hdr != hdr_on) {   // (the glow mask's format too: glow_fmt)
        hdr_on = hdr;
        samples = want;
        ao_level = ao;
        mblur_level = mblur;
        destroy_pass_pipelines();
        std::string err;
        if (!create_pipelines(err) || !create_ui_pipeline(err)) fprintf(stderr, "%s\n", err.c_str());
    }
    create_targets();
}

// An instance that is a backdrop: every opaque vertex at one depth (a
// plane facing the camera) and reaching past the 4:3 picture's sides (x4,
// in the wide viewport's NDC) and over its height; period: its width in NDC
static bool backdrop_width(const Scene& sc, const SceneInstance& in, float sx, float sy, float x4, float& period) {
    const SceneVertex* v = sc.opaque.data() + in.first_opaque;
    if (in.first_opaque + in.opaque_count > sc.opaque.size()) return false;
    const float z = v[0].pos[2];
    if (z >= -0.01f || std::abs(v[1].pos[2] - z) > std::abs(z) * 1e-4f || std::abs(v[2].pos[2] - z) > std::abs(z) * 1e-4f) return false;
    float x0 = 1e30f, x1 = -1e30f, y0 = 1e30f, y1 = -1e30f;
    for (uint32_t i = 0; i < in.opaque_count; i++) {
        if (std::abs(v[i].pos[2] - z) > std::abs(z) * 1e-4f) return false;
        x0 = std::min(x0, v[i].pos[0]); x1 = std::max(x1, v[i].pos[0]);
        y0 = std::min(y0, v[i].pos[1]); y1 = std::max(y1, v[i].pos[1]);
    }
    const float kx = sx * 0.5f / -z, ky = std::abs(sy) * 0.5f / -z;
    if (x0 * kx > -x4 + 0.002f || x1 * kx < x4 - 0.002f || y0 * ky > -0.99f || y1 * ky < 0.99f) return false;
    period = (x1 - x0) * kx;
    return x1 * kx < 1.0f || x0 * kx > -1.0f;   // only if it does not already fill the wide picture
}

void VkRenderer::game_area(float W, float H, float& x, float& y, float& w, float& h) const {
    w = std::min(W, H * 4.0f / 3.0f);
    h = settings.widescreen ? H : std::min(H, W * 3.0f / 4.0f);
    if (!settings.widescreen) w = h * 4.0f / 3.0f;
    if (settings.zoom < 0.999f) { h = std::min(H, W * 3.0f / 4.0f) * settings.zoom; w = h * 4.0f / 3.0f; }
    x = (W - w) * 0.5f;
    y = (H - h) * 0.5f;
}

int VkRenderer::layer_width() const {
    if (!settings.widescreen) return 496;
    double a = double(settings.width) / settings.height;
    if (settings.max_aspect > 0) a = std::min(a, double(settings.max_aspect));
    return std::max(496, (int(496.0 * a / (4.0 / 3.0)) + 1) & ~1);
}

void VkRenderer::set_layers(const uint32_t* below, const uint32_t* above, int w, const uint8_t* moving_rows,
                            const uint32_t* overlay) {
    if (overlay) pending_overlay.assign(overlay, overlay + w * 384);
    else pending_overlay.clear();
    if (moving_rows) pending_moving.assign(moving_rows, moving_rows + 384);
    else pending_moving.clear();
    pending_below.assign(below, below + w * 384);
    pending_above.assign(above, above + w * 384);
    layer_w = w;
    layers_dirty = true;
}

static double gt_now() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

void VkRenderer::gt_mark(GpuMark m) {
    if (gt.on) vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, gt.pool, gt_first(*fr) + m);   // (GT_START's too: the frame before is done then)
}

void VkRenderer::gt_collect(Frame& f) {
    if (!gt.on) return;
    uint64_t t[GT_MARKS];
    if (f.draw_q && vkGetQueryPoolResults(dev, gt.pool, gt_first(f), GT_MARKS, sizeof t, t, 8, VK_QUERY_RESULT_64_BIT) == VK_SUCCESS) {
        gt.gpu_draw += double(t[GT_END] - t[GT_START]) * gt.period_ns * 1e-6; gt.gpu_draws++;
        for (int i = 0; i + 1 < GT_MARKS; i++) gt.gpu_pass[i] += double(t[i + 1] - t[i]) * gt.period_ns * 1e-6;
    }
    if (f.blit_q && vkGetQueryPoolResults(dev, gt.pool, gt_first(f) + GT_MARKS, 2, 2 * sizeof t[0], t, 8, VK_QUERY_RESULT_64_BIT) == VK_SUCCESS) {
        gt.gpu_blit += double(t[1] - t[0]) * gt.period_ns * 1e-6; gt.gpu_blits++;
    }
    f.draw_q = f.blit_q = false;
}

// a frame's work done on the GPU: its buffers, sets and semaphore are free
void VkRenderer::wait_frame(Frame& f) {
    if (!f.pending && !f.blit_pending) return;
    VkFence w[2];
    uint32_t n = 0;
    if (f.pending) w[n++] = f.fence;
    if (f.blit_pending) w[n++] = f.fence_blit;
    const bool blocks = gt.on && vkGetFenceStatus(dev, w[n - 1]) == VK_NOT_READY;
    vkWaitForFences(dev, n, w, VK_TRUE, UINT64_MAX);
    if (blocks && f.blit_pending) { gt.delay += gt_now() - f.t_begin; gt.delays++; }   // (not waited for: when it ended is not known)
    f.pending = f.blit_pending = false;
    gt_collect(f);
}

void VkRenderer::wait_all() {
    for (Frame& f : frames) wait_frame(f);
    vkDeviceWaitIdle(dev);   // (the presentation too)
}

void VkRenderer::wait_ready() {
    if (!frame_ready) {
        const double t = gt.on ? gt_now() : 0;
        frame_at = (frame_at + 1) % frames_used;
        fr = &frames[frame_at];
        cmd = fr->cmd;
        wait_frame(*fr);
        frame_ready = true;
        if (gt.on) gt.wait_draw += gt_now() - t;
    }
    if (gt.on) fr->t_begin = gt_now();
}

void VkRenderer::gt_report() {
    const double now = gt_now();
    if (gt.t_start < 0) { gt = GpuTiming{gt.on, gt.pool, gt.period_ns}; gt.t_start = now; return; }
    if (now - gt.t_start < 5000) return;
    const double d = std::max<double>(1, double(gt.draws)), p = std::max<double>(1, double(gt.presents));
    fprintf(stderr, "gpu time %dx%d msaa %d: %.1f pictures a second; draw: wait %.1f record %.1f ms, GPU %.1f ms; present: wait %.1f acquire %.1f call %.1f ms, GPU blit %.1f ms; sheets uploaded %llu times\n",
            settings.width, settings.height, int(samples), double(gt.presents) * 1000 / (now - gt.t_start),
            gt.wait_draw / d, gt.record / d, gt.gpu_draw / std::max<double>(1, double(gt.gpu_draws)),
            gt.wait_present / p, gt.acquire / p, gt.present_call / p, gt.gpu_blit / std::max<double>(1, double(gt.gpu_blits)), (unsigned long long)gt.sheet_uploads);
    fprintf(stderr, "gpu time: %d in work; a picture begun to done on the GPU %.1f ms (the %llu waited for)\n", frames_used,
            gt.delay / std::max<double>(1, double(gt.delays)), (unsigned long long)gt.delays);
    fprintf(stderr, "gpu time by pass:");
    for (int i = 0; i + 1 < GT_MARKS; i++) fprintf(stderr, "%s %s %.2f", i ? "," : "", GPU_PASS[i], gpu_pass_mean(i));
    fprintf(stderr, " ms\n");
    gt.t_start = -1;
    gt_report();
}

void VkRenderer::draw(const Scene* scene_p, Real3D* r_p, const UiFrame* ui) {
    bool changed = false;
    if (r_p) for (auto d : r_p->tex_dirty) if (d) { changed = true; break; }
    if (r_p) std::fill(r_p->tex_dirty.begin(), r_p->tex_dirty.end(), 0);
    draw(scene_p, r_p ? r_p->texture_ram[0].data() : nullptr, r_p ? r_p->texture_ram[1].data() : nullptr, changed, ui);
}

void VkRenderer::draw(const Scene* scene_p, const uint16_t* sheet0, const uint16_t* sheet1, bool tex_changed, const UiFrame* ui) {
    if (!frame_ready) wait_ready();
    // (live shadows: made for the level last asked for, and kept while a scene has none: its viewports then read no map)
    const bool shadow_new = scene_p && scene_p->shadow.level && std::clamp(scene_p->shadow.level, 1, 2) != shadow_level;
    const bool reflect_new = scene_p && scene_p->reflections && !reflect_made;   // (the same)
    if (filter_now() != pipe_filter || shadow_new || reflect_new) {   // the texture filter changed: the pipelines again (model.frag's FILTER)
        wait_all();
        if (shadow_new) {
            shadow_level = std::clamp(scene_p->shadow.level, 1, 2);
            destroy_framebuffers();   // (the 1.1 path's: one names the old map)
            create_shadow_map();
        }
        if (reflect_new) {
            reflect_made = true;
            destroy_framebuffers();
            create_reflect();
        }
        destroy_pass_pipelines();
        std::string err;
        if (!create_pipelines(err) || !create_ui_pipeline(err)) fprintf(stderr, "%s\n", err.c_str());
    }
    if (scene_p && scene_p->water.on && !water_tried) make_water();
    if (scene_p && scene_p->wet.on && !wet_tried) depth_reader(wet_made, wet_tried, "wet road");
    const auto cpu_t0 = std::chrono::steady_clock::now();   // cpu_ms
    if (gt.on) gt.draws++;
    // layer images (re)made at the needed width
    if (scene_p && layer_w > 0 && layer_w != layer_alloc_w) {
        wait_all();
        for (auto& im : layer_img) free_image(im);
        for (auto& im : layer_img)
            im = make_image(uint32_t(layer_w), 384, 1, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
        layer_alloc_w = layer_w;
        VkDescriptorImageInfo ii[3] = {
            {sampler_nearest, sheets.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
            {sampler_nearest, layer_img[0].view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
            {sampler_nearest, layer_img[1].view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}};
        VkWriteDescriptorSet w[2]{};
        w[0].sType = w[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w[0].dstBinding = 0; w[0].descriptorCount = 1; w[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; w[0].pImageInfo = &ii[0];
        w[1].dstBinding = 1; w[1].descriptorCount = 2; w[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; w[1].pImageInfo = &ii[1];
        for (Frame& f : frames) {
            w[0].dstSet = w[1].dstSet = f.dset;
            vkUpdateDescriptorSets(dev, 2, w, 0, nullptr);
        }
        sheets_ready = false; // force the first layout transition with the new set
    }
    const bool game = scene_p && sheet0 && sheet1 && layer_alloc_w > 0;
    static const Scene empty_scene;
    const Scene& scene = game ? *scene_p : empty_scene;
    // widescreen: the game's own layout (wide_layout.h; Cab603's race HUD
    // and select screens, TECHNICAL.md 11), else plain widescreen
    const bool wide_ok = game && settings.widescreen && settings.game_layout && layout && layer_w > 496;
    const bool spread = wide_ok && layout->frame(scene, layer_w);
    if (game && layers_dirty) {
        above_spread = spread;   // (the above layer then drawn its whole width)
        if (wide_ok) layout->layers(scene, pending_above.data(), pending_overlay.empty() ? nullptr : pending_overlay.data(), layer_w,
                                    pending_moving.empty() ? nullptr : pending_moving.data());
        if (!spread && settings.widescreen) above_spread = cover_sides(pending_above.data(), layer_w);
        if (!pending_overlay.empty()) {   // the game's own HUD (laid out above), laid over
            for (size_t i = 0; i < pending_overlay.size(); i++)
                if (pending_overlay[i]) pending_above[i] = pending_overlay[i];
        }
    }

    // staging: texture sheet rows that changed, then the two layers, then the UI atlas
    const bool any_tex = game && tex_changed;
    const bool graft = game && graft_sheet[0] && graft_sheet[1] && (graft_dirty || !sheets_ready);
    const uint32_t sheet_layers = graft ? 4 : 2;
    VkDeviceSize sheet_bytes = game && (any_tex || !sheets_ready || graft) ? sheet_layers * 2048ull * 1024 * 2 : 0;
    VkDeviceSize layer_bytes = game && layers_dirty ? 2ull * layer_w * 384 * 4 : 0;
    VkDeviceSize atlas_bytes = atlas_dirty ? VkDeviceSize(atlas_w) * atlas_h * 4 : 0;
    VkDeviceSize title_bytes = title_dirty ? pending_title.size() * 4 : 0;
    if (atlas_bytes && atlas_w != atlas_img_w) {
        wait_all();   // (the frame before may use the old one)
        free_image(ui_atlas);
        make_atlas(atlas_w);
    }
    if (title_bytes) {
        wait_all();   // (the frame before may use the old one)
        free_image(ui_title);
        ui_title = make_image(uint32_t(title_w), uint32_t(title_h), uint32_t(std::max(title_layers, 2)), VK_FORMAT_R8G8B8A8_UNORM,
                              VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
        write_title_sets();
    }
    ensure_buffer(fr->staging, sheet_bytes + layer_bytes + atlas_bytes + title_bytes + 16, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
    uint8_t* sp = static_cast<uint8_t*>(fr->staging.map);
    if (sheet_bytes) {
        gt.sheet_uploads++;
        memcpy(sp, sheet0, 2048 * 1024 * 2);
        memcpy(sp + 2048 * 1024 * 2, sheet1, 2048 * 1024 * 2);
        if (graft) {
            memcpy(sp + 2 * 2048 * 1024 * 2, graft_sheet[0], 2048 * 1024 * 2);
            memcpy(sp + 3 * 2048 * 1024 * 2, graft_sheet[1], 2048 * 1024 * 2);
            graft_dirty = false;
        }
    }
    if (layer_bytes) {
        memcpy(sp + sheet_bytes, pending_below.data(), size_t(layer_w) * 384 * 4);
        memcpy(sp + sheet_bytes + size_t(layer_w) * 384 * 4, pending_above.data(), size_t(layer_w) * 384 * 4);
    }
    if (atlas_bytes) memcpy(sp + sheet_bytes + layer_bytes, pending_atlas.data(), size_t(atlas_bytes));
    if (title_bytes) memcpy(sp + sheet_bytes + layer_bytes + atlas_bytes, pending_title.data(), size_t(title_bytes));
    // vertices: opaque then alpha (the alpha triangles reversed: drawn last to first, as MAME)
    // (then the casters' polygons turned away from the eye, for the shadow map alone)
    const size_t nh = scene.shadow.on ? scene.hidden.size() : 0;
    size_t nv = scene.opaque.size() + scene.alpha.size() + nh;
    // a moving thing's glass again, as one run (motion blur, mblur.cpp: the translucent polygons are put in an order of their own below)
    mblur_glass_at = uint32_t(nv);
    size_t glass = 0;
    if (mblur_level && scene.motion.on) {
        for (const SceneMotion::Mover& m : scene.motion.movers) glass += scene.instances[m.instance].alpha_count;
        for (uint32_t i : scene.motion.streaks) glass += scene.instances[i].alpha_count;
    }
    ensure_buffer(fr->vertices, std::max<size_t>(nv + glass, 3) * sizeof(SceneVertex), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
    SceneVertex* vp = static_cast<SceneVertex*>(fr->vertices.map);
    if (glass) {
        SceneVertex* g = vp + nv;
        auto add = [&](const SceneInstance& in) {
            memcpy(g, scene.alpha.data() + in.first_alpha, in.alpha_count * sizeof(SceneVertex));
            g += in.alpha_count;
        };
        for (const SceneMotion::Mover& m : scene.motion.movers) add(scene.instances[m.instance]);
        for (uint32_t i : scene.motion.streaks) add(scene.instances[i]);   // (and the sparks)
    }
    ensure_views(*fr, scene.viewports.size() + 1);   // (one more, all 0: draw_reflect's)
    // the point lights (flame light)
    memcpy(fr->lights.map, scene.point_lights.data(), std::min<size_t>(scene.point_lights.size(), MAX_LIGHTS * 8) * sizeof(float));
    // opaque: each viewport's models in reverse order, each model's polygons
    // in their own order. With the depth test's ">=", a later polygon wins a
    // tie: so inside a model the later one (a car's damage over its body), and
    // between models the one listed first (the tutorial's pedal bars over the
    // grey box behind them, same depth; TECHNICAL.md 5 "Depth ties")
    inst_opaque_at.resize(scene.instances.size());
    for (size_t i = 0; i < scene.instances.size(); i++) inst_opaque_at[i] = scene.instances[i].first_opaque;
    {
        std::vector<std::vector<uint32_t>> by_vp(scene.viewports.size());
        for (uint32_t i = 0; i < scene.instances.size(); i++)
            if (scene.instances[i].viewport < by_vp.size() && scene.instances[i].opaque_count) by_vp[scene.instances[i].viewport].push_back(i);
        struct Seg { uint32_t first, count; int inst; };
        std::vector<Seg> segs;
        for (size_t vi = 0; vi < scene.viewports.size(); vi++) {
            const auto& v = scene.viewports[vi];
            segs.clear();
            uint32_t at = v.first_opaque, end = v.first_opaque + v.opaque_count;
            for (uint32_t i : by_vp[vi]) {
                const SceneInstance& in = scene.instances[i];
                if (in.first_opaque < at || in.first_opaque + in.opaque_count > end) continue;   // not a plain range: left in place
                if (in.first_opaque > at) segs.push_back({at, in.first_opaque - at, -1});
                segs.push_back({in.first_opaque, in.opaque_count, int(i)});
                at = in.first_opaque + in.opaque_count;
            }
            if (at < end) segs.push_back({at, end - at, -1});
            uint32_t o = v.first_opaque;
            for (auto it = segs.rbegin(); it != segs.rend(); ++it) {
                memcpy(vp + o, scene.opaque.data() + it->first, it->count * sizeof(SceneVertex));
                if (it->inst >= 0) inst_opaque_at[it->inst] = o;
                o += it->count;
            }
        }
    }
    SceneVertex* ap = vp + scene.opaque.size();
    if (nh)
        for (const SceneInstance& in : scene.instances)
            if (in.caster && in.hidden_count) memcpy(ap + scene.alpha.size() + in.first_hidden, &scene.hidden[in.first_hidden], in.hidden_count * sizeof(SceneVertex));
    // each viewport's alpha triangles reversed, its contour ones first: those
    // write depth where they pass the alpha test (MAME's contour drawing), so
    // what is drawn after them in the same priority stays behind (the attract's
    // fence and pillar in front of the cars; TECHNICAL.md 5 "Contour depth")
    // then the other translucent ones of layer 0, then those of layer 1 (drawn
    // nearest only: TECHNICAL.md 5 "Translucency layers"; M3_TRANS_LAYERS=0,
    // debug: all as layer 0, as before)
    static const bool layers = !getenv("M3_TRANS_LAYERS") || atoi(getenv("M3_TRANS_LAYERS")) != 0;
    alpha_contour.assign(scene.viewports.size(), 0);
    alpha_layer1.assign(scene.viewports.size(), 0);
    alpha_water.assign(scene.viewports.size(), 0);
    const bool water = scene.water.on && pipe_water;
    bool any_water = false;
    for (size_t vi = 0; vi < scene.viewports.size(); vi++) {
        const auto& v = scene.viewports[vi];
        uint32_t o = v.first_alpha;
        for (int pass = 0; pass < 4; pass++) {   // contour, layer 0, water, layer 1
            for (uint32_t t = 0; t < v.alpha_count / 3; t++) {
                const SceneVertex* src = &scene.alpha[v.first_alpha + v.alpha_count - 3 - t * 3];
                const int kind = (src->flags & 8u) ? 0 : (layers && (src->flags & (1u << 29))) ? 3 : water && (src->flags & WATER_SURFACE) ? 2 : 1;
                if (kind != pass) continue;
                for (int k = 0; k < 3; k++) ap[o++] = src[k];
            }
            if (pass == 0) alpha_contour[vi] = o - v.first_alpha;
            if (pass == 1) alpha_water[vi] = o - v.first_alpha;
            if (pass == 2) alpha_layer1[vi] = o - v.first_alpha;
        }
    }
    for (size_t vi = 0; vi < scene.viewports.size(); vi++) any_water = any_water || alpha_layer1[vi] > alpha_water[vi];
    size_t ui_n = ui ? ui->verts.size() : 0;
    if (ui_n) {
        ensure_buffer(fr->ui_vertices, ui_n * sizeof(UiVertex), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
        memcpy(fr->ui_vertices.map, ui->verts.data(), ui_n * sizeof(UiVertex));
    }

    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkResetCommandBuffer(cmd, 0);
    vkBeginCommandBuffer(cmd, &bi);
    if (gt.on) vkCmdResetQueryPool(cmd, gt.pool, gt_first(*fr), GT_MARKS);
    // the frame before may still be drawn, on the same targets and textures: all
    // of it before all of this one. The barriers below only order this frame's own
    VkMemoryBarrier before{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    before.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
    before.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &before, 0, nullptr, 0, nullptr);
    gt_mark(GT_START);
    if (sheet_bytes) {
        barrier(cmd, sheets.img, sheets_ready ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                VK_IMAGE_ASPECT_COLOR_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, 4);
        VkBufferImageCopy c[4]{};
        for (uint32_t p = 0; p < sheet_layers; p++) {
            c[p].bufferOffset = VkDeviceSize(p) * 2048 * 1024 * 2;
            c[p].imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, uint32_t(p), 1};
            c[p].imageExtent = {2048, 1024, 1};
        }
        vkCmdCopyBufferToImage(cmd, fr->staging.buf, sheets.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, sheet_layers, c);
        barrier(cmd, sheets.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT,
                VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT, 4);
        sheets_ready = true;
    }
    if (layer_bytes) {
        for (int i = 0; i < 2; i++) {
            barrier(cmd, layer_img[i].img, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT,
                    VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
            VkBufferImageCopy c{};
            c.bufferOffset = sheet_bytes + VkDeviceSize(i) * layer_w * 384 * 4;
            c.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            c.imageExtent = {uint32_t(layer_w), 384, 1};
            vkCmdCopyBufferToImage(cmd, fr->staging.buf, layer_img[i].img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
            barrier(cmd, layer_img[i].img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT,
                    VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
        }
        layers_dirty = false;
    }
    if (atlas_bytes) {
        barrier(cmd, ui_atlas.img, atlas_ready ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                VK_IMAGE_ASPECT_COLOR_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
        VkBufferImageCopy c{};
        c.bufferOffset = sheet_bytes + layer_bytes;
        c.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        c.imageExtent = {uint32_t(atlas_w), uint32_t(atlas_h), 1};
        vkCmdCopyBufferToImage(cmd, fr->staging.buf, ui_atlas.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
        barrier(cmd, ui_atlas.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT,
                VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
        atlas_dirty = false;
        atlas_ready = true;
    }
    if (title_bytes) {
        const uint32_t n = uint32_t(std::max(title_layers, 2));
        barrier(cmd, ui_title.img, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT,
                VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, n);
        VkBufferImageCopy c{};
        c.bufferOffset = sheet_bytes + layer_bytes + atlas_bytes;
        c.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, uint32_t(title_layers)};
        c.imageExtent = {uint32_t(title_w), uint32_t(title_h), 1};
        vkCmdCopyBufferToImage(cmd, fr->staging.buf, ui_title.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
        barrier(cmd, ui_title.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT,
                VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT, n);
        title_dirty = false;
        pending_title = {};
    }
    if (!atlas_ready) {
        barrier(cmd, ui_atlas.img, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT,
                VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
        atlas_ready = true;
    }
    if (!sheets_ready) { // nothing uploaded yet: still give the sheets a layout
        barrier(cmd, sheets.img, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT,
                VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT, 4);
        sheets_ready = true;
    }

    const bool bg = ui && ui->background > 0;
    const float desat = ui ? std::clamp(ui->game_desat, 0.0f, 1.0f) : 0.0f;   // the pause menu: the race towards grey
    if (bg) {
        // the background's own pass at its lower resolution
        barrier(cmd, bg_img.img, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT,
                VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
        VkRenderingAttachmentInfo ba{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        ba.imageView = bg_img.view; ba.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        ba.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE; ba.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        VkRenderingInfo bri{VK_STRUCTURE_TYPE_RENDERING_INFO};
        bri.renderArea = {{0, 0}, {uint32_t(bg_w), uint32_t(bg_h)}};
        bri.layerCount = 1; bri.colorAttachmentCount = 1; bri.pColorAttachments = &ba;
        begin_rendering(cmd, bri);
        VkViewport bvp{0, 0, float(bg_w), float(bg_h), 0, 1};
        VkRect2D bsc{{0, 0}, {uint32_t(bg_w), uint32_t(bg_h)}};
        vkCmdSetViewport(cmd, 0, 1, &bvp);
        vkCmdSetScissor(cmd, 0, 1, &bsc);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe_ui_bg);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, ui_layout, 0, 1, &ui_dset, 0, nullptr);
        UiPC bpc{{float(settings.width), float(settings.height)}, ui->time, 0, ui->water};
        vkCmdPushConstants(cmd, ui_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof bpc, &bpc);
        VkDeviceSize bz = 0;
        vkCmdBindVertexBuffers(cmd, 0, 1, &fr->ui_vertices.buf, &bz);
        vkCmdDraw(cmd, 6, 1, 0, 0);   // the first six vertices: the background quad
        end_rendering(cmd);
        barrier(cmd, bg_img.img, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT,
                VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
    }
    // the 3D's own resolution (TECHNICAL 5i; scale.cpp): the world into
    // color_3d; the HUD's 3D (the last priority: dials, the course map) after
    // it, at the output's size
    const bool scale = scaled();
    const Image& pic = scale ? color_3d : color;
    size_t hud_from = scene.viewports.size();
    bool world = true;   // false: nothing for the 3D's pass to draw, the layer below straight at the output's size
    if (scale) {
        while (hud_from > 0 && scene.viewports[hud_from - 1].priority >= 3 && alpha_layer1[hud_from - 1] == alpha_water[hud_from - 1]) hud_from--;   // (water stays in the 3D's pass)
        world = false;
        for (size_t i = 0; i < hud_from; i++) world = world || scene.viewports[i].opaque_count || scene.viewports[i].alpha_count;
        barrier(cmd, color_3d.img, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT,
                VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
    }
    barrier(cmd, color.img, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT, 0, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
    if (color_ms.img)
        barrier(cmd, color_ms.img, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT,
                VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
    barrier(cmd, depth.img, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_IMAGE_ASPECT_DEPTH_BIT,
            VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT, 0, VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT,
            VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT);

    // ambient occlusion (TECHNICAL 5j; ao.cpp): the first priority's, by the
    // projection of its full-width viewport with the most opaque polygons (a
    // game's own share one)
    // (and the wet road, the same way: TECHNICAL 5u; wet.cpp)
    size_t ao_vp = scene.viewports.size();
    const bool ao_ready = ao_level && pipe_ao[3] && ao_img[0].img, wet_ready = scene.wet.on && wet_made && pipe_wet[3] && wet_img[0].img;
    if (game && world && (ao_ready || wet_ready))
        for (size_t i = 0; i < scene.viewports.size() && scene.viewports[i].priority == scene.viewports[0].priority && scene.viewports[i].priority < 3; i++) {
            const SceneViewport& v = scene.viewports[i];
            if (v.opaque_count && v.x <= 1.0f && v.x + v.w >= 495.0f && (ao_vp == scene.viewports.size() || v.opaque_count > scene.viewports[ao_vp].opaque_count)) ao_vp = i;
        }
    const bool ao_on = ao_ready && ao_vp < scene.viewports.size(), wet_on = wet_ready && ao_vp < scene.viewports.size();
    const bool breaks = any_water || ao_on || wet_on || (game && split_3d);   // the 3D's pass ended and taken up again: its targets kept
    VkRenderingAttachmentInfo ca{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    ca.imageView = pic.view; ca.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    ca.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR; ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    ca.clearValue.color = {{float(scene.backdrop >> 16 & 0xff) / 255.0f, float(scene.backdrop >> 8 & 0xff) / 255.0f, float(scene.backdrop & 0xff) / 255.0f, 1}};
    if (getenv("M3_CLEAR_MAGENTA")) ca.clearValue.color = {{1, 0, 1, 1}}; // debug: where nothing is drawn
    if (color_ms.img) {   // anti-aliasing: drawn multisampled, averaged into color at the end
        ca.imageView = color_ms.view;
        ca.storeOp = breaks ? VK_ATTACHMENT_STORE_OP_STORE : VK_ATTACHMENT_STORE_OP_DONT_CARE;   // (kept over a pass_break)
        ca.resolveMode = VK_RESOLVE_MODE_AVERAGE_BIT;
        ca.resolveImageView = pic.view;
        ca.resolveImageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    }
    // bloom (TECHNICAL 5d "Bloom"): the 3D's glow mask as a second target,
    // and the frame split in two passes round the chain (bloom.cpp)
    static const float bloom_env = getenv("M3_BLOOM_STRENGTH") ? float(atof(getenv("M3_BLOOM_STRENGTH"))) : -1.0f;   // debug: RenderSettings::bloom_strength
    const float bloom_k = bloom_env >= 0 ? bloom_env : settings.bloom_strength;
    const bool bloom_on = game && settings.bloom && bloom_k > 0 && glow.img && world;
    VkRenderingAttachmentInfo cas[2] = {ca, {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO}};
    const bool mask_on = bloom_on || ao_on || wet_on;   // the glow mask's target is drawn
    if (mask_on) {
        VkRenderingAttachmentInfo& ga = cas[1];
        barrier(cmd, glow.img, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT,
                VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
        ga.imageView = glow.view; ga.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        ga.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR; ga.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        ga.clearValue.color = {{0, 0, 0, 0}};
        if (glow_ms.img) {
            barrier(cmd, glow_ms.img, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT,
                    VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
            ga.imageView = glow_ms.view;
            ga.storeOp = breaks ? VK_ATTACHMENT_STORE_OP_STORE : VK_ATTACHMENT_STORE_OP_DONT_CARE;
            ga.resolveMode = VK_RESOLVE_MODE_AVERAGE_BIT;
            ga.resolveImageView = glow.view;
            ga.resolveImageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        }
    }
    bool glows = mask_on;   // the pass being drawn has the glow mask
    VkPipeline p_opaque = mask_on ? pipe_opaque_g : pipe_opaque, p_alpha = mask_on ? pipe_alpha_g : pipe_alpha,
                     p_alpha_z = mask_on ? pipe_alpha_z_g : pipe_alpha_z, p_alpha_depth = mask_on ? pipe_alpha_depth_g : pipe_alpha_depth,
                     p_alpha_depth0 = mask_on ? pipe_alpha_depth0_g : pipe_alpha_depth0,
                     p_alpha_solid = mask_on ? pipe_alpha_solid_g : pipe_alpha_solid;
    bool hud_alone = false;   // the HUD's 3D over nothing (hud_over): p_opaque and the others are hud_apart's
    VkPipeline p_layer = mask_on ? pipe_layer_g : pipe_layer;   // (pass B's after the chain)
    // the glow's thresholds (model.frag): self-lit colour's luma, lit light beyond white
    static const bool glow_env = getenv("M3_BLOOM_SELF") != nullptr;   // (over the game's own, SceneViewport::glow_self)
    static const float glow_self = glow_env ? float(atof(getenv("M3_BLOOM_SELF"))) : 0.75f;
    static const float glow_lit = getenv("M3_BLOOM_LIT") ? float(atof(getenv("M3_BLOOM_LIT"))) : 0.05f;
    static const float boost_env = getenv("M3_HDR_BOOST") ? float(atof(getenv("M3_HDR_BOOST"))) : 0.35f;   // debug: how much further self-lit things shine in HDR
    const float boost = hdr_on ? boost_env : 0.0f;
    VkRenderingAttachmentInfo da{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    da.imageView = depth.view; da.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    da.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR; da.storeOp = breaks || mblur_level ? VK_ATTACHMENT_STORE_OP_STORE : VK_ATTACHMENT_STORE_OP_DONT_CARE;
    da.clearValue.depthStencil = {0.0f, 0};
    VkRenderingInfo ri{VK_STRUCTURE_TYPE_RENDERING_INFO};
    ri.renderArea = {{0, 0}, {uint32_t(w3), uint32_t(h3)}};
    ri.layerCount = 1;
    ri.colorAttachmentCount = mask_on ? 2 : 1; ri.pColorAttachments = cas; ri.pDepthAttachment = &da;
    gt_mark(GT_UPLOADS);   // (and the menus' background)
    ShadowView sun_map{};
    const bool shadows = game && world && fit_shadow(scene, sun_map);   // TECHNICAL 5k
    draw_shadow_map(cmd, scene, shadows ? &sun_map : nullptr);
    float around_wide = 1;   // the viewports' x scale in the picture's own width (place, below)
    bool reflecting = false;
    {
        const bool on = game && world && reflect_made && scene.reflections;
        const uint32_t zero_view = uint32_t(scene.viewports.size() * view_stride);
        if (on) {
            memset(static_cast<uint8_t*>(fr->views.map) + zero_view, 0, sizeof(ViewData));
            float gx, gy, gw, gh, all = float(w3);
            game_area(float(w3), float(h3), gx, gy, gw, gh);
            if (settings.max_aspect > 0) all = std::min(all, std::max(float(h3) * 4.0f / 3.0f, float(h3) * settings.max_aspect));
            if (settings.widescreen && all > gw + 1) around_wide = gw / all;
        }
        reflecting = draw_reflect(cmd, on ? &scene : nullptr, around_wide, zero_view);
    }
    gt_mark(GT_SHADOW);
    // multisampled targets are averaged at the end of the parts that need it
    // only: the last, and the one before the water's copy (TECHNICAL 5h)
    // (the mask only where something reads it averaged: bloom, and the wet road at "opaque done")
    auto resolve = [&](bool on) {
        if (samples == VK_SAMPLE_COUNT_1_BIT) return;
        const VkImageView to[2] = {pic.view, glow.view};
        for (uint32_t i = 0; i < ri.colorAttachmentCount; i++) {
            if (i && !bloom_on && !rp_path) on = false;   // (the 1.1 path's passes average all or none)
            cas[i].resolveMode = on ? VK_RESOLVE_MODE_AVERAGE_BIT : VK_RESOLVE_MODE_NONE;
            cas[i].resolveImageView = on ? to[i] : VK_NULL_HANDLE;
        }
    };
    if (!wet_on && (ao_on || (game && split_3d))) resolve(false);   // (up to "opaque done", and what is drawn there; the wet road reads the picture)
    if (world) begin_rendering(cmd, ri);

    // the 3D's pass ended and taken up again (TECHNICAL 5 "The 3D's pass in
    // parts"): with read_depth the depth is a texture from here on (and still
    // tested against, not written), until the next break without it. copy: the
    // picture so far into water_copy (the water pass, TECHNICAL 5e)
    auto pass_break = [&](bool read_depth, bool copy) {
        const VkPipelineStageFlags ATT = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, FRAG = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, TR = VK_PIPELINE_STAGE_TRANSFER_BIT,
                                   Z = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
        const VkAccessFlags AW = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, ARW = AW | VK_ACCESS_COLOR_ATTACHMENT_READ_BIT,
                            ZR = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT, ZW = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        const VkImageLayout COL = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, ZATT = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, ZRO = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,
                            SRC = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, DST = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        end_rendering(cmd);
        if (copy) {
            barrier(cmd, pic.img, COL, SRC, VK_IMAGE_ASPECT_COLOR_BIT, ATT, AW, TR, VK_ACCESS_TRANSFER_READ_BIT);
            barrier(cmd, water_copy.img, VK_IMAGE_LAYOUT_UNDEFINED, DST, VK_IMAGE_ASPECT_COLOR_BIT, FRAG, 0, TR, VK_ACCESS_TRANSFER_WRITE_BIT);
            VkImageCopy c{};
            c.srcSubresource = c.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            c.extent = {uint32_t(w3), uint32_t(h3), 1};
            vkCmdCopyImage(cmd, pic.img, SRC, water_copy.img, DST, 1, &c);
            barrier(cmd, water_copy.img, DST, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT, TR, VK_ACCESS_TRANSFER_WRITE_BIT, FRAG, VK_ACCESS_SHADER_READ_BIT);
            barrier(cmd, pic.img, SRC, COL, VK_IMAGE_ASPECT_COLOR_BIT, TR, VK_ACCESS_TRANSFER_READ_BIT, ATT, ARW);
        } else barrier(cmd, pic.img, COL, COL, VK_IMAGE_ASPECT_COLOR_BIT, ATT, AW, ATT, ARW);
        if (read_depth) barrier(cmd, depth.img, ZATT, ZRO, VK_IMAGE_ASPECT_DEPTH_BIT, Z, ZW, Z | FRAG, ZR | VK_ACCESS_SHADER_READ_BIT);
        else barrier(cmd, depth.img, ZRO, ZATT, VK_IMAGE_ASPECT_DEPTH_BIT, Z | FRAG, ZW, Z, ZR | ZW);
        if (color_ms.img) barrier(cmd, color_ms.img, COL, COL, VK_IMAGE_ASPECT_COLOR_BIT, ATT, AW, ATT, ARW);
        if (mask_on) barrier(cmd, glow.img, COL, COL, VK_IMAGE_ASPECT_COLOR_BIT, ATT, AW, ATT, ARW);
        if (mask_on && glow_ms.img) barrier(cmd, glow_ms.img, COL, COL, VK_IMAGE_ASPECT_COLOR_BIT, ATT, AW, ATT, ARW);
        cas[0].loadOp = cas[1].loadOp = da.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        da.imageLayout = read_depth ? ZRO : ZATT;
        begin_rendering(cmd, ri);
    };

    // the size drawn at: the 3D's own, then (scaled) the output's
    float W = 0, H = 0;
    float bw = 0, bx = 0;                             // the picture's box: the window, or narrower (max_aspect: bars at the sides)
    float ax = 0, ay = 0, area_w = 0, area_h = 0;     // the 4:3 area the arcade picture fills, centred
    float kx = 1, ky = 1;
    VkViewport full{};
    VkRect2D full_sc{};
    auto draw_at = [&](int w, int h) {
        W = float(w); H = float(h);
        bw = W;
        if (settings.widescreen && settings.max_aspect > 0 && W > H * settings.max_aspect) bw = std::max(H * 4.0f / 3.0f, H * settings.max_aspect);
        bx = (W - bw) * 0.5f;
        game_area(W, H, ax, ay, area_w, area_h);
        kx = area_w / 496.0f; ky = area_h / 384.0f;
        full = {0, 0, W, H, 0, 1};
        full_sc = {{0, 0}, {uint32_t(w), uint32_t(h)}};
        vkCmdSetViewport(cmd, 0, 1, &full);
        vkCmdSetScissor(cmd, 0, 1, &full_sc);
    };
    draw_at(w3, h3);
    const bool zoomed = settings.zoom < 0.999f;
    const uint32_t view0 = 0;   // the dynamic offset where no viewport is meant
    if (game) vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, model_layout, 0, 1, &fr->dset, 1, &view0);

    auto draw_layer = [&](int index) {
        // the layer image is layer_w wide around the 496 centre columns
        float lw = float(layer_w) * kx;
        float x0 = ax + area_w * 0.5f - lw * 0.5f, x1 = x0 + lw;
        LayerPC pc{{x0 / W * 2 - 1, ay / H * 2 - 1, x1 / W * 2 - 1, (ay + area_h) / H * 2 - 1}, {0, 0, 1, 1}, uint32_t(index), desat, {}, {}, {}, {}};
        if (zoomed && index == 0) { pc.rect[0] = pc.rect[1] = -1; pc.rect[2] = pc.rect[3] = 1; }   // a capture's backdrop: all of it
        if (index == 0 && scene.mirror) std::swap(pc.uv[0], pc.uv[2]);   // a mirrored race: the sky below the 3D turns with it
        // above layers stay 4:3 (HUD and text): only their 496 centre columns
        if (index == 1 && layer_w > 496 && !above_spread) {
            float m = (float(layer_w) - 496.0f) * 0.5f / float(layer_w);
            pc.uv[0] = m; pc.uv[2] = 1 - m;
            pc.rect[0] = ax / W * 2 - 1; pc.rect[2] = (ax + area_w) / W * 2 - 1;
        }
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p_layer);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layer_layout, 0, 1, &fr->dset, 1, &view0);
        vkCmdPushConstants(cmd, layer_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof pc, &pc);
        vkCmdDraw(cmd, 4, 1, 0, 0);
    };
    // scroll fog (docs/TECHNICAL 5 "Scroll fog"): over the layers below, under the 3D
    auto draw_scroll_fog = [&](const ScrollFog& f) {
        const bool mirrored = scene.mirror;
        float x0 = ax + f.x * kx, x1 = x0 + f.w * kx, y0 = ay + f.y * ky, y1 = y0 + f.h * ky;
        // a full-width one covers the whole wide picture, as such a viewport does
        if ((settings.widescreen || zoomed) && f.x <= 1.0f && f.x + f.w >= 495.0f) { x0 = bx; x1 = bx + bw; }
        if (zoomed && f.y <= 1.0f && f.y + f.h >= 383.0f) { y0 = 0; y1 = H; }
        float cx = ax + f.spot_x * kx;
        if (mirrored) { const float m = 2.0f * ax + area_w; std::swap(x0, x1); x0 = m - x0; x1 = m - x1; cx = m - cx; }
        LayerPC pc{{x0 / W * 2 - 1, y0 / H * 2 - 1, x1 / W * 2 - 1, y1 / H * 2 - 1}, {0, 0, 1, 1}, 2, desat, {},
                   {f.rgb[0], f.rgb[1], f.rgb[2], f.alpha},
                   {cx, ay + f.spot_y * ky, 1.0f / std::max(1.0f, f.spot_rx * kx), 1.0f / std::max(1.0f, f.spot_ry * ky)},
                   {f.spot_rgb[0], f.spot_rgb[1], f.spot_rgb[2], 0}};
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p_layer);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layer_layout, 0, 1, &fr->dset, 1, &view0);
        vkCmdPushConstants(cmd, layer_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof pc, &pc);
        vkCmdDraw(cmd, 4, 1, 0, 0);
    };
    static const bool no_scroll_fog = getenv("M3_NO_SCROLL_FOG") != nullptr;   // debug
    auto draw_below = [&] {
        if (game && !scene.backdrop) draw_layer(0);
        if (game && scene.scroll_fog.alpha > 0 && !no_scroll_fog) draw_scroll_fog(scene.scroll_fog);
    };
    if (world) draw_below();

    VkDeviceSize zero = 0;
    if (game) vkCmdBindVertexBuffers(cmd, 0, 1, &fr->vertices.buf, &zero);
    int last_pri = -1;
    if (spread) layout->viewport_shifts(scene, (bw - area_w) * 0.5f / kx, vp_shift);
    else vp_shift.assign(scene.viewports.size(), 0.0f);
    // each priority: every viewport's opaque polygons, then every viewport's
    // contour translucent ones (they write depth), then the other translucent
    // ones of layer 0, then layer 1's nearest depth and its colour there
    // (Supermodel's order). Not viewport by viewport: the player car's
    // driver and cabin are a viewport after the body's, and drawn after its
    // glass they showed through it unveiled (TECHNICAL 5 "Translucent
    // polygons after every viewport's opaque ones")
    // where a viewport is drawn, and its projection's scale there
    struct Place { float vx, vy, vw, vh, sx, sy, shift_ndc; };
    auto place = [&](size_t vi) -> Place {
        const SceneViewport& v = scene.viewports[vi];
        float vx = ax + v.x * kx, vy = ay + v.y * ky, vw = v.w * kx, vh = v.h * ky;
        float sx = v.sx;
        if (settings.widescreen && v.x <= 1.0f && v.x + v.w >= 495.0f && bw > area_w + 1) {
            // a full-screen viewport fills the wide picture with the same scale at the centre
            sx *= vw / bw;
            vx = bx; vw = bw;
        }
        float shift_ndc = 0;
        if (vp_shift[vi] != 0.0f) {
            float d = vp_shift[vi] * kx;   // output pixels
            if (vw >= bw - 0.5f) shift_ndc = 2.0f * d / vw;
            else vx += d;
        }
        float sy = v.sy;
        if (zoomed && v.x <= 1.0f && v.x + v.w >= 495.0f && v.y <= 1.0f && v.y + v.h >= 383.0f) {
            // the same, both ways
            if (vw < W) { sx *= vw / W; vx = 0; vw = W; }
            sy *= vh / H;
            vy = 0; vh = H;
        }
        return {vx, vy, vw, vh, sx, sy, shift_ndc};
    };
    auto clip = [&](float vx, float vy, float vw, float vh) -> VkRect2D {
        // (within full_sc: the picture, or the box a HUD piece's pass draws)
        const int l = full_sc.offset.x, t = full_sc.offset.y, r = l + int(full_sc.extent.width), b = t + int(full_sc.extent.height);
        const int sx0 = std::max({l, int(bx), int(vx)}), sy0 = std::max(t, int(vy));
        return {{sx0, sy0}, {uint32_t(std::max(0, std::min({r, int(bx + bw + 0.5f), int(vx + vw + 0.5f)}) - sx0)),
                             uint32_t(std::max(0, std::min(b, int(vy + vh + 0.5f)) - sy0))}};
    };
    // the near plane: Daytona 2's cockpit is within 0.4 units of the eye
    // (MAME's software clip lets it through); the reversed float depth
    // keeps the precision. M3_NEAR: debug.
    static const float near_z = getenv("M3_NEAR") ? float(atof(getenv("M3_NEAR"))) : 0.001f;
    // "opaque done": the first priority's opaque polygons are drawn, of every
    // viewport, nothing translucent yet: where an effect that reads the depth
    // goes (ambient occlusion). With M3_SPLIT_3D the pass is ended and taken
    // up again there all the same
    bool opaque_done = false;
    auto mark_opaque_done = [&] {
        opaque_done = true;
        gt_mark(GT_OPAQUE);
        if (ao_on || wet_on) {
            const VkPipelineStageFlags ATT = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, FRAG = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                                       Z = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
            const VkAccessFlags AW = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, ARW = AW | VK_ACCESS_COLOR_ATTACHMENT_READ_BIT, SR = VK_ACCESS_SHADER_READ_BIT,
                                ZR = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT, ZW = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
            const VkImageLayout COL = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, RO = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                ZATT = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, ZRO = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
            const Image &onto = color_ms.img ? color_ms : pic, &mask = glow_ms.img ? glow_ms : glow;
            end_rendering(cmd);
            barrier(cmd, onto.img, COL, COL, VK_IMAGE_ASPECT_COLOR_BIT, ATT, AW, ATT, ARW);
            barrier(cmd, mask.img, COL, RO, VK_IMAGE_ASPECT_COLOR_BIT, ATT, AW, FRAG, SR);
            barrier(cmd, depth.img, ZATT, ZRO, VK_IMAGE_ASPECT_DEPTH_BIT, Z, ZW, FRAG, SR);
            if (wet_on && glow_ms.img) barrier(cmd, glow.img, COL, RO, VK_IMAGE_ASPECT_COLOR_BIT, ATT, AW, FRAG, SR);
            const SceneViewport& v = scene.viewports[ao_vp];
            const Place p = place(ao_vp);
            const float cx = v.sx != 0.0f ? v.cx * p.sx / v.sx : 0.0f, cy = v.sy != 0.0f ? v.cy * p.sy / v.sy : 0.0f;
            // (mirrored: as the viewport's push constants)
            const AoView view{p.vx, p.vy, p.vw, p.vh, scene.mirror ? -p.sx : p.sx, p.sy, p.shift_ndc + (scene.mirror ? -cx : cx), cy, near_z, clip(p.vx, p.vy, p.vw, p.vh)};
            if (wet_on) {
                barrier(cmd, pic.img, COL, RO, VK_IMAGE_ASPECT_COLOR_BIT, ATT, AW, FRAG, SR);
                draw_wet(cmd, view, scene.wet, scene.unit, VK_NULL_HANDLE);
                barrier(cmd, pic.img, RO, COL, VK_IMAGE_ASPECT_COLOR_BIT, FRAG, 0, ATT, ARW);
            }
            if (ao_on) draw_ao(cmd, view, onto.view);
            if (wet_on) {
                if (ao_on) barrier(cmd, onto.img, COL, COL, VK_IMAGE_ASPECT_COLOR_BIT, ATT, AW, ATT, ARW);
                draw_wet(cmd, view, scene.wet, scene.unit, onto.view);
                if (glow_ms.img) barrier(cmd, glow.img, RO, COL, VK_IMAGE_ASPECT_COLOR_BIT, FRAG, 0, ATT, ARW);
            }
            barrier(cmd, onto.img, COL, COL, VK_IMAGE_ASPECT_COLOR_BIT, ATT, AW, ATT, ARW);
            barrier(cmd, mask.img, RO, COL, VK_IMAGE_ASPECT_COLOR_BIT, FRAG, 0, ATT, ARW);
            barrier(cmd, depth.img, ZRO, ZATT, VK_IMAGE_ASPECT_DEPTH_BIT, FRAG, 0, Z, ZR | ZW);
            cas[0].loadOp = cas[1].loadOp = da.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
            resolve(true);
            begin_rendering(cmd, ri);
        } else if (game && split_3d) {
            pass_break(true, false);
            resolve(true);
            pass_break(false, false);
        }
        gt_mark(GT_AO);
    };
    // the box a viewport's polygons cover in it (a HUD viewport is often the
    // whole screen with a dial in a corner); all of it where that is not
    // plain: behind the eye, mirrored, or as wide as the arcade's picture (a
    // backdrop is drawn again beside itself)
    auto covered = [&](size_t vi) -> VkRect2D {
        const SceneViewport& v = scene.viewports[vi];
        const Place p = place(vi);
        const VkRect2D all = clip(p.vx, p.vy, p.vw, p.vh);
        if (scene.mirror) return all;
        const float ox = p.shift_ndc + (v.sx != 0.0f ? v.cx * p.sx / v.sx : 0.0f), oy = v.sy != 0.0f ? v.cy * p.sy / v.sy : 0.0f;
        float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
        bool plain = true;
        auto span = [&](const std::vector<SceneVertex>& vs, uint32_t first, uint32_t count) {
            for (uint32_t i = first; i < first + count && i < vs.size(); i++) {
                const float w = -vs[i].pos[2];
                if (!(w > 1e-4f)) { plain = false; return; }
                const float x = vs[i].pos[0] * p.sx * 0.5f / w + ox, y = vs[i].pos[1] * p.sy * 0.5f / w + oy;
                x0 = std::min(x0, x); x1 = std::max(x1, x); y0 = std::min(y0, y); y1 = std::max(y1, y);
            }
        };
        span(scene.opaque, v.first_opaque, v.opaque_count);
        if (plain) span(scene.alpha, v.first_alpha, v.alpha_count);
        if (!plain || (x1 - x0) * 0.5f * p.vw >= area_w * 0.98f) return all;
        const int al = all.offset.x, at = all.offset.y, ar = al + int(all.extent.width), ab = at + int(all.extent.height);
        auto px = [](float o, float size, float n) { return o + (std::clamp(n, -2.0f, 2.0f) + 1.0f) * 0.5f * size; };
        const int l = std::max(al, int(std::floor(px(p.vx, p.vw, x0))) - 1), r = std::min(ar, int(std::ceil(px(p.vx, p.vw, x1))) + 1);
        const int t = std::max(at, int(std::floor(px(p.vy, p.vh, y0))) - 1), b = std::min(ab, int(std::ceil(px(p.vy, p.vh, y1))) + 1);
        return {{l, t}, {uint32_t(std::max(0, r - l)), uint32_t(std::max(0, b - t))}};
    };
    // what reflects, by viewport: 1 opaque models, 2 translucent polygons
    std::vector<uint8_t> coated(scene.viewports.size(), 0);
    if (reflecting)
        for (const SceneInstance& in : scene.instances)
            if (in.reflects && reflects(scene.viewports[in.viewport])) coated[in.viewport] |= (in.opaque_count ? 1 : 0) | (in.alpha_count ? 2 : 0);
    std::vector<int8_t> alpha_shaded(scene.viewports.size(), -1);   // whether its translucent polygons take the live shadow; -1 not looked at
    // viewports from..to in the pass begun; only: those marked true (null: all)
    auto draw_viewports = [&](size_t from, size_t to, const std::vector<uint8_t>* only) {
    for (size_t g = from, ge; g < to; g = ge) {
        for (ge = g; ge < to && scene.viewports[ge].priority == scene.viewports[g].priority; ge++) {}
        if (scene.viewports[g].priority != last_pri) {
            // each priority starts with a cleared depth buffer (MAME)
            VkClearAttachment cl{VK_IMAGE_ASPECT_DEPTH_BIT, 0, {}};
            cl.clearValue.depthStencil = {0.0f, 0};
            std::vector<VkClearRect> rects{{full_sc, 0, 1}};
            if (mblur_level && g > 0 && scene.viewports[g].priority < 3) {   // where it draws only: motion blur reads the world's depth round a window drawn after it (TECHNICAL 5t)
                rects.clear();
                for (size_t vi = g; vi < ge; vi++) {
                    const Place p = place(vi);
                    const VkRect2D c = clip(p.vx, p.vy, p.vw, p.vh);
                    if (c.extent.width && c.extent.height) rects.push_back({c, 0, 1});
                }
            }
            if (!rects.empty()) vkCmdClearAttachments(cmd, 1, &cl, uint32_t(rects.size()), rects.data());
            last_pri = scene.viewports[g].priority;
        }
    for (int pass = 0; pass < 6; pass++) {
    if (pass == 1 && !opaque_done) mark_opaque_done();
    for (size_t vi = g; vi < ge; vi++) {
        if (only && !(*only)[vi]) continue;
        const SceneViewport& v = scene.viewports[vi];
        const uint32_t nc = vi < alpha_contour.size() ? alpha_contour[vi] : 0;
        const uint32_t n1 = vi < alpha_layer1.size() ? alpha_layer1[vi] : nc;   // (layer 1 from here)
        const uint32_t nw = vi < alpha_water.size() ? alpha_water[vi] : n1;     // (the water, up to n1)
        static const bool layer0_all = getenv("M3_LAYER0_ALL") != nullptr;   // debug: layer 0 blended whole (before 2026-12-14)
        if (pass == 2 && (!layers || layer0_all)) continue;   // (M3_TRANS_LAYERS=0 too)
        static const bool no_solid = getenv("M3_NO_SOLID") != nullptr;   // debug: no solid pass (before 2026-12-23)
        const bool solid = layers && !layer0_all && !no_solid && nw > nc;
        if (pass == 0 ? !v.opaque_count : pass == 1 ? !nc && !solid : pass <= 3 ? n1 <= nc : v.alpha_count <= n1) continue;
        const auto [vx, vy, vw, vh, sx, sy, shift_ndc] = place(vi);
        // a mirrored race (Scud's "reverse", Scene::mirror): the world flipped
        // about the viewport's middle (the projection's x negated: nothing is
        // culled, so the winding does not matter); the HUD (priority 3) not,
        // but for the course map, flipped about its own middle
        const bool flip = scene.mirror && (v.priority < 3 || v.course_map);
        const float cx = v.sx != 0.0f ? v.cx * sx / v.sx : 0.0f;   // an off-centre frustum, scaled with the viewport's x
        const float cy = v.sy != 0.0f ? v.cy * sy / v.sy : 0.0f;
        float map_mid = 0;   // the map's middle in the viewport's NDC (before any shift)
        if (flip && v.priority >= 3) {
            float lo = 1e9f, hi = -1e9f;
            auto span = [&](const std::vector<SceneVertex>& vs, uint32_t first, uint32_t count) {
                for (uint32_t i = first; i < first + count && i < vs.size(); i++) {
                    const float w = -vs[i].pos[2];
                    if (w <= 1e-6f) continue;
                    const float x = vs[i].pos[0] * sx * 0.5f / w;
                    lo = std::min(lo, x); hi = std::max(hi, x);
                }
            };
            span(scene.opaque, v.first_opaque, v.opaque_count);
            span(scene.alpha, v.first_alpha, v.alpha_count);
            if (lo <= hi) map_mid = (lo + hi) * 0.5f;
        }
        VkViewport vpt{vx, vy, vw, vh, 0, 1};
        vkCmdSetViewport(cmd, 0, 1, &vpt);
        const VkRect2D sc = clip(vx, vy, vw, vh);
        vkCmdSetScissor(cmd, 0, 1, &sc);
        static const int light_env = getenv("M3_LIGHTING") ? atoi(getenv("M3_LIGHTING")) : -1;   // debug: RenderSettings::lighting
        const int lighting = light_env >= 0 ? light_env : settings.lighting;
        // the spotlight's ellipse in output pixels: the viewport keeps the
        // 4:3 picture's scale (kx, ky) about its centre however it is widened
        const bool spot_on = v.spot_rgb[0] + v.spot_rgb[1] + v.spot_rgb[2] > 0.0f;
        const float spx = vx + vw * 0.5f * (1.0f + shift_ndc) + (v.spot_x - (v.x + v.w * 0.5f)) * kx * (flip ? -1.0f : 1.0f);
        const float spy = vy + vh * 0.5f + (v.spot_y - (v.y + v.h * 0.5f)) * ky;
        const uint32_t l_first = std::min<uint32_t>(v.first_light, MAX_LIGHTS);
        float pc[MODEL_PC_BYTES / 4] = {sx, sy, near_z, shift_ndc + cx, v.fog[0], v.fog[1], v.fog[2], v.fog_ambient, v.fog_density, v.fog_start, v.ambient, float(lighting),
                        v.sun[0], v.sun[1], v.sun[2], v.sun_intensity, desat, samples != VK_SAMPLE_COUNT_1_BIT ? 1.0f : 0.0f, v.priority >= 3 ? 0.0f : boost, v.priority >= 3 ? 1.0f : 2.5f,   // (HDR: the HUD's 3D never past white)
                       
                        float(l_first), cy, glow_env || v.glow_self <= 0 ? glow_self : v.glow_self, glow_lit};
        ViewData vd{{spx, spy, 1.0f / std::max(1.0f, v.spot_rx * kx), 1.0f / std::max(1.0f, v.spot_ry * ky)},
                          {v.spot_rgb[0], v.spot_rgb[1], v.spot_rgb[2], (spot_on ? 1.0f : 0.0f) + 2.0f * float(v.fog_spot) + 16.0f * std::floor(v.fog_spot_level * 255.0f + 0.5f)},
                          {v.spot_start, v.spot_extent, 0, 0}, {}, {}, {}, {}};
        const bool shaded = shadows && v.priority < std::min(scene.shadow.below, 3) && v.x <= 1.0f && v.x + v.w >= 495.0f;
        if (shaded) {   // (the eye space the casters are in)
            memcpy(vd.shadow, sun_map.m, sizeof vd.shadow);
            memcpy(vd.shadow_sun, sun_map.sun, sizeof sun_map.sun);
            vd.shadow_sun[3] = 1.0f / sun_map.unit; vd.spotd[2] = sun_map.bias; vd.spotd[3] = sun_map.self_lit ? 0.0f : 1.0f;
            memcpy(vd.shadow_cells, sun_map.cells, sizeof vd.shadow_cells);
            vd.shadow_how[0] = sun_map.strength; vd.shadow_how[1] = sun_map.span / sun_map.unit; vd.shadow_how[2] = sun_map.range; vd.shadow_how[3] = sun_map.contact * 0.99f + float(sun_map.feet_count);
            std::memcpy(vd.shadow_feet, sun_map.feet, sizeof vd.shadow_feet);
        }
        if (reflecting && reflects(v)) {
            reflect_view(v, around_wide, vd.reflect);
            std::copy(scene.reflect_sky.level, scene.reflect_sky.level + 3, vd.sky[0]);
            std::copy(scene.reflect_sky.up, scene.reflect_sky.up + 3, vd.sky[1]);
        }
        const uint32_t view_at = uint32_t(vi * view_stride);
        memcpy(static_cast<uint8_t*>(fr->views.map) + view_at, &vd, sizeof vd);   // (the same in each pass)
        // only the race picture glows: a viewport not covering the 4:3 picture's
        // width (the 3D speedometer, the mirror, select pieces) never does
        // (nor one the game says does not)
        if (v.x > 1.0f || v.x + v.w < 495.0f || v.glow_self < 0) pc[22] = pc[23] = 100.0f;
        // (flipped: the world about the viewport's middle, the map about its own)
        if (flip) { pc[0] = -sx; pc[3] = shift_ndc + 2.0f * map_mid + (v.priority >= 3 ? cx : -cx); }
        static const bool no_fog = getenv("M3_NO_FOG") != nullptr;   // debug
        if (no_fog) pc[8] = pc[9] = 0;
        vkCmdPushConstants(cmd, model_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof pc, pc);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, model_layout, 0, 1, &fr->dset, 1, &view_at);
        // the pipeline with the shadows' code, or its twin without (none made: a game without them)
        static const bool all_shaded = getenv("M3_SHADOW_ALL") != nullptr;   // debug: as before 2026-12-23
        auto pick = [&](VkPipeline with, VkPipeline without, bool takes) { return takes || all_shaded || !without ? with : without; };
        static const PlainPipes none;
        const PlainPipes& pl = hud_alone ? none : plain[glows ? 1 : 0];   // (none: p_opaque and the others as they are)
        const PlainPipes& ct = coat[glows ? 1 : 0];
        auto pick_alpha = [&](VkPipeline with, VkPipeline without, VkPipeline coat_pipe) { return !hud_alone && (coated[vi] & 2) ? coat_pipe : pick(with, without, alpha_shaded[vi] > 0); };
        if (alpha_shaded[vi] < 0 && pass > 0) alpha_shaded[vi] = shaded && takes_shadow(sun_map, scene.alpha, v.first_alpha, v.alpha_count);   // (once for all its passes)
        if (pass == 0) {
            const bool under = water && (scene.opaque[v.first_opaque].flags & WATER_UNDER);
            auto bind = [&](bool takes) {
                vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, under ? pick(glows ? pipe_under_g : pipe_under, pl.under, takes) : pick(p_opaque, pl.opaque, takes));
            };
            const bool coats = !under && !hud_alone && (coated[vi] & 1);
            if ((shaded && pl.opaque) || coats) {   // model by model, in the buffer's order
                model_runs(scene, shaded ? &sun_map : nullptr, uint32_t(vi));
                for (const ModelRun& run : runs) {
                    if (coats && run.reflects) vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, ct.opaque);
                    else bind(run.takes);
                    vkCmdDraw(cmd, run.count, 1, run.first, 0);
                }
                bind(shaded);
            } else {
                bind(shaded);
                vkCmdDraw(cmd, v.opaque_count, 1, v.first_opaque, 0);
            }
            // a backdrop that ends at the 4:3 picture's sides (Daytona 2's
            // selects: a chequered plane facing the camera, TECHNICAL 11) drawn
            // again beside itself, out to the wide picture's edges
            if (vw >= bw - 0.5f && bw > area_w + 1 && shift_ndc == 0.0f && !zoomed)
                for (const SceneInstance& in : scene.instances) {
                    if (in.viewport != vi || in.opaque_count < 6) continue;
                    float period;
                    if (!backdrop_width(scene, in, sx, sy, area_w / bw, period)) continue;
                    for (int k = 1; k * period - period * 0.5f < 1.0f + area_w / bw && k < 16; k++)
                        for (int side : {-1, 1}) {
                            pc[3] = side * k * period;
                            vkCmdPushConstants(cmd, model_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof pc, pc);
                            vkCmdDraw(cmd, in.opaque_count, 1, inst_opaque_at[&in - scene.instances.data()], 0);
                        }
                    pc[3] = 0;
                    vkCmdPushConstants(cmd, model_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof pc, pc);
                }
        }
        if (pass == 1) {
            if (nc) {
                vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pick_alpha(p_alpha_z, pl.alpha_z, ct.alpha_z));
                vkCmdDraw(cmd, nc, 1, uint32_t(scene.opaque.size()) + v.first_alpha, 0);
            }
            if (solid) {   // layer 0's solid texels: seen through the glass in front of them (TECHNICAL 5 "solid texels under glass")
                vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pick_alpha(p_alpha_solid, pl.solid, ct.solid));
                vkCmdDraw(cmd, nw - nc, 1, uint32_t(scene.opaque.size()) + v.first_alpha + nc, 0);
            }
        }
        if (pass == 2 || pass == 3) {   // layer 0: the same, before layer 1 (TECHNICAL 5 "Translucency layers: layer 0 too")
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pass == 2 ? p_alpha_depth0 : pick_alpha(p_alpha, pl.alpha, ct.alpha));
            if (nw > nc) vkCmdDraw(cmd, nw - nc, 1, uint32_t(scene.opaque.size()) + v.first_alpha + nc, 0);
        }
        if (pass == 3 && n1 > nw) {
            pass_break(true, true);
            fill_water(scene.water, vw, vh);   // (one viewport has the water: the buffer is the frame's)
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, mask_on ? pipe_water_g : pipe_water);
            const VkDescriptorSet sets[2] = {fr->dset, fr->water_dset};
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, water_layout, 0, 2, sets, 1, &view_at);
            vkCmdPushConstants(cmd, water_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof pc, pc);
            vkCmdDraw(cmd, n1 - nw, 1, uint32_t(scene.opaque.size()) + v.first_alpha + nw, 0);
            pass_break(false, false);
        }
        if (pass >= 4) {   // layer 1: the nearest depth of every viewport's, then the colour where it is met (depth test >=)
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pass == 4 ? p_alpha_depth : pick_alpha(p_alpha, pl.alpha, ct.alpha));
            vkCmdDraw(cmd, v.alpha_count - n1, 1, uint32_t(scene.opaque.size()) + v.first_alpha + n1, 0);
        }
    }
    }
    }
    };
    if (world) {
        draw_viewports(0, hud_from, nullptr);
        if (!opaque_done) mark_opaque_done();   // (no 3D)
    } else {
        opaque_done = true;
        gt_mark(GT_OPAQUE);
        gt_mark(GT_AO);
    }
    gt_mark(GT_3D);
    if (scale) {
        const VkPipelineStageFlags ATT = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, FRAG = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                                   Z = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
        const VkAccessFlags AW = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, ARW = AW | VK_ACCESS_COLOR_ATTACHMENT_READ_BIT,
                            ZRW = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        const VkImageLayout COL = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        if (world) {
            end_rendering(cmd);
            for (VkImage im : {pic.img, mask_on ? glow.img : VkImage(VK_NULL_HANDLE)})
                if (im) barrier(cmd, im, COL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT, ATT, AW, FRAG, VK_ACCESS_SHADER_READ_BIT);
            if (mblur_level) {   // (TECHNICAL 5t)
                barrier(cmd, depth.img, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL, VK_IMAGE_ASPECT_DEPTH_BIT,
                        Z, VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, FRAG, VK_ACCESS_SHADER_READ_BIT);
                std::vector<AoView> views(hud_from);
                const AoView* camera = nullptr;
                uint32_t most = 0;
                for (size_t i = 0; i < hud_from; i++) {
                    const SceneViewport& v = scene.viewports[i];
                    const Place p = place(i);
                    const float cx = v.sx != 0.0f ? v.cx * p.sx / v.sx : 0.0f, cy = v.sy != 0.0f ? v.cy * p.sy / v.sy : 0.0f;
                    views[i] = {p.vx, p.vy, p.vw, p.vh, scene.mirror ? -p.sx : p.sx, p.sy, p.shift_ndc + (scene.mirror ? -cx : cx), cy, near_z, clip(p.vx, p.vy, p.vw, p.vh)};
                    if (v.x <= 1.0f && v.x + v.w >= 495.0f && v.opaque_count > most) { most = v.opaque_count; camera = &views[i]; }
                }
                draw_mblur(cmd, scene, views, scene.motion.on ? camera : nullptr);
            }
            gt_mark(GT_MBLUR);
            if (bloom_on) draw_bloom(cmd);
        } else gt_mark(GT_MBLUR);
        gt_mark(GT_BLOOM);
        draw_at(settings.width, settings.height);
        glows = false;
        p_opaque = pipe_opaque; p_alpha = pipe_alpha; p_alpha_z = pipe_alpha_z; p_alpha_depth = pipe_alpha_depth; p_alpha_depth0 = pipe_alpha_depth0; p_alpha_solid = pipe_alpha_solid;
        // the world brought to the output's size; without one the layer below as it is
        auto draw_under = [&](bool hud) {
            if (!world) { p_layer = hud ? pipe_layer : pipe_layer_1x; draw_below(); return; }
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, hud ? pipe_scale_hud : pipe_scale);
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, bloom_layout, 0, 1, &scale_set[bloom_on ? 1 : 0], 0, nullptr);
            struct { float texel[2]; float strength; uint32_t mode; } spc{{1.0f / float(w3), 1.0f / float(h3)}, bloom_on ? bloom_k / float(BLOOM_LEVELS) : 0.0f,
                                                                         w3 == settings.width && h3 == settings.height ? 2u : w3 > settings.width ? 1u : 0u};
            vkCmdPushConstants(cmd, bloom_layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof spc, &spc);
            vkCmdDraw(cmd, 3, 1, 0, 0);
        };
        VkRenderingAttachmentInfo oa{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        oa.imageView = color.view; oa.imageLayout = COL;
        oa.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR; oa.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        oa.clearValue.color = ca.clearValue.color;
        VkRenderingInfo ro{VK_STRUCTURE_TYPE_RENDERING_INFO};
        ro.renderArea = full_sc;
        ro.layerCount = 1; ro.colorAttachmentCount = 1; ro.pColorAttachments = &oa;
        begin_rendering(cmd, ro);
        draw_under(false);
        // the HUD's 3D pieces: those that touch together, each lot in a pass
        // of its own over its own box (so the anti-aliasing costs its size only)
        struct Lot { int x0, y0, x1, y1; std::vector<uint8_t> in; };
        std::vector<Lot> lots;
        for (size_t vi = hud_from; vi < scene.viewports.size(); vi++) {
            if (!scene.viewports[vi].opaque_count && !scene.viewports[vi].alpha_count) continue;
            const VkRect2D c = covered(vi);
            if (!c.extent.width || !c.extent.height) continue;
            Lot l{c.offset.x, c.offset.y, c.offset.x + int(c.extent.width), c.offset.y + int(c.extent.height), std::vector<uint8_t>(scene.viewports.size(), 0)};
            l.in[vi] = 1;
            for (size_t i = 0; i < lots.size();) {
                Lot& o = lots[i];
                if (o.x0 >= l.x1 || l.x0 >= o.x1 || o.y0 >= l.y1 || l.y0 >= o.y1) { i++; continue; }
                l.x0 = std::min(l.x0, o.x0); l.y0 = std::min(l.y0, o.y0); l.x1 = std::max(l.x1, o.x1); l.y1 = std::max(l.y1, o.y1);
                for (size_t k = 0; k < l.in.size(); k++) l.in[k] |= o.in[k];
                lots.erase(lots.begin() + long(i));
                i = 0;   // (larger now: the others again)
            }
            lots.push_back(std::move(l));
        }
        static const bool print_lots = getenv("M3_PRINT_HUD_LOTS") != nullptr;   // debug
        if (print_lots) for (const Lot& l : lots) fprintf(stderr, "HUD 3D: %d,%d %dx%d, %d viewports\n", l.x0, l.y0, l.x1 - l.x0, l.y1 - l.y0, int(std::count(l.in.begin(), l.in.end(), uint8_t(1))));
        if (!lots.empty()) {
            end_rendering(cmd);
            const VkRect2D whole = full_sc;
            fb_w = uint32_t(settings.width); fb_h = uint32_t(settings.height);
            const bool ms = hud_ms.img != VK_NULL_HANDLE;
            // (once: the boxes do not overlap, and a new layout costs the whole image's size)
            barrier(cmd, color.img, COL, COL, VK_IMAGE_ASPECT_COLOR_BIT, ATT, AW, ATT, ARW);
            barrier(cmd, hud_depth.img, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_IMAGE_ASPECT_DEPTH_BIT, Z, VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, Z, ZRW);
            if (ms) barrier(cmd, hud_ms.img, VK_IMAGE_LAYOUT_UNDEFINED, COL, VK_IMAGE_ASPECT_COLOR_BIT, ATT, AW, ATT, AW);
            // AMD's own driver (Cab603 issue #8): copying the picture into the multisampled pass came out as
            // noise, so there the pieces are drawn over nothing and laid on the picture after (TECHNICAL 5i)
            const bool apart = ms && hud_1x.img;
            std::vector<VkRect2D> laid;
            if (apart) {
                Lot all{0, 0, settings.width, settings.height, std::vector<uint8_t>(scene.viewports.size(), 0)};
                for (const Lot& l : lots) {
                    laid.push_back({{l.x0, l.y0}, {uint32_t(l.x1 - l.x0), uint32_t(l.y1 - l.y0)}});
                    for (size_t k = 0; k < l.in.size(); k++) all.in[k] |= l.in[k];
                }
                lots.assign(1, std::move(all));
                barrier(cmd, hud_1x.img, VK_IMAGE_LAYOUT_UNDEFINED, COL, VK_IMAGE_ASPECT_COLOR_BIT, FRAG, 0, ATT, AW);
                p_opaque = hud_apart.opaque; p_alpha = hud_apart.alpha; p_alpha_z = hud_apart.alpha_z; p_alpha_solid = hud_apart.solid;
                hud_alone = true;
            }
            for (const Lot& l : lots) {
                VkRenderingAttachmentInfo ha = oa, hz{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
                ha.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
                if (ms) {
                    ha.imageView = hud_ms.view;
                    ha.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR; ha.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
                    ha.resolveMode = VK_RESOLVE_MODE_AVERAGE_BIT; ha.resolveImageView = color.view; ha.resolveImageLayout = COL;
                    if (apart) { ha.resolveImageView = hud_1x.view; ha.clearValue.color = {{0, 0, 0, 1}}; }
                }
                hz.imageView = hud_depth.view; hz.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
                hz.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR; hz.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
                hz.clearValue.depthStencil = {0.0f, 0};
                VkRenderingInfo rh = ro;
                rh.renderArea = full_sc = {{l.x0, l.y0}, {uint32_t(l.x1 - l.x0), uint32_t(l.y1 - l.y0)}};   // (the depth's clear: this box)
                rh.pColorAttachments = &ha; rh.pDepthAttachment = &hz;
                begin_rendering(cmd, rh);
                vkCmdSetViewport(cmd, 0, 1, &full);
                vkCmdSetScissor(cmd, 0, 1, &full_sc);
                if (ms && !apart) draw_under(true);
                last_pri = -1;
                draw_viewports(hud_from, scene.viewports.size(), &l.in);
                end_rendering(cmd);
            }
            fb_w = fb_h = 0;
            full_sc = whole;
            barrier(cmd, color.img, COL, COL, VK_IMAGE_ASPECT_COLOR_BIT, ATT, AW, ATT, ARW);
            oa.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
            if (apart) barrier(cmd, hud_1x.img, COL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT, ATT, AW, FRAG, VK_ACCESS_SHADER_READ_BIT);
            begin_rendering(cmd, ro);
            if (apart) {
                hud_alone = false;
                vkCmdSetViewport(cmd, 0, 1, &full);
                vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe_scale_over);
                vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, bloom_layout, 0, 1, &scale_set[2], 0, nullptr);
                struct { float texel[2]; float strength; uint32_t mode; } opc{{0, 0}, 0, 3};
                vkCmdPushConstants(cmd, bloom_layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof opc, &opc);
                for (const VkRect2D& r : laid) { vkCmdSetScissor(cmd, 0, 1, &r); vkCmdDraw(cmd, 3, 1, 0, 0); }
            }
        }
        p_layer = pipe_layer_1x;
    } else {
    gt_mark(GT_MBLUR);
    if (mask_on) {
        // pass A ends; the chain; pass B: the glow added, then the HUD and the UI
        end_rendering(cmd);
        for (VkImage im : {color.img, glow.img})
            barrier(cmd, im, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT,
                    VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
        if (bloom_on) draw_bloom(cmd);
        barrier(cmd, color.img, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT,
                VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
        VkRenderingAttachmentInfo cb{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        cb.imageView = color.view; cb.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        cb.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD; cb.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        VkRenderingInfo rb{VK_STRUCTURE_TYPE_RENDERING_INFO};
        rb.renderArea = ri.renderArea;
        rb.layerCount = 1; rb.colorAttachmentCount = 1; rb.pColorAttachments = &cb;
        begin_rendering(cmd, rb);
        vkCmdSetViewport(cmd, 0, 1, &full);
        vkCmdSetScissor(cmd, 0, 1, &full_sc);
        if (bloom_on) {
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe_bloom_comp);
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, bloom_layout, 0, 1, &bloom_read[0], 0, nullptr);
            struct { float texel[2]; float strength; uint32_t mode; } bpc{{1.0f / float(bloom_w[0]), 1.0f / float(bloom_h[0])}, bloom_k / float(BLOOM_LEVELS), 3};   // (the levels summed: their mean)
            vkCmdPushConstants(cmd, bloom_layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof bpc, &bpc);
            vkCmdDraw(cmd, 3, 1, 0, 0);
        }
        p_layer = pipe_layer_1x;
    }
    }
    if (!scale) gt_mark(GT_BLOOM);
    gt_mark(GT_SCALE);   // (the enlarging and the HUD's 3D)
    vkCmdSetViewport(cmd, 0, 1, &full);
    vkCmdSetScissor(cmd, 0, 1, &full_sc);
    if (game) draw_layer(1);
    if (ui_n) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, mask_on || scale ? pipe_ui_1x : pipe_ui);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, ui_layout, 0, 1, &ui_dset, 0, nullptr);
        UiPC pc{{ui->width > 0 ? ui->width : W, ui->height > 0 ? ui->height : H}, ui->time, 0, ui->water};   // the menus laid out at the window's size
        vkCmdPushConstants(cmd, ui_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof pc, &pc);
        vkCmdBindVertexBuffers(cmd, 0, 1, &fr->ui_vertices.buf, &zero);
        uint32_t first = 0;
        if (bg) {
            // vertices 6-11: the background picture scaled up (textured)
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, ui_layout, 0, 1, &bg_dset, 0, nullptr);
            vkCmdDraw(cmd, 6, 1, 6, 0);
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, ui_layout, 0, 1, &ui_dset, 0, nullptr);
            first = 12;
        }
        if (ui_n > first) vkCmdDraw(cmd, uint32_t(ui_n) - first, 1, first, 0);
    }
    end_rendering(cmd);
    barrier(cmd, color.img, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT,
            VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT);
    gt_mark(GT_END);
    fr->draw_q = gt.on;
    vkEndCommandBuffer(cmd);
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.commandBufferCount = 1; si.pCommandBuffers = &cmd;
    vkResetFences(dev, 1, &fr->fence);
    VKCHECK(vkQueueSubmit(queue, 1, &si, fr->fence));
    fr->pending = true;
    frame_ready = false;
    cpu_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - cpu_t0).count();
    if (gt.on) gt.record += cpu_ms;
}

void VkRenderer::read_back(std::vector<uint32_t>& rgba) {
    for (Frame& f : frames) wait_frame(f);
    if (!surface && crt_style() && !hdr_on && read_back_crt(rgba)) return;   // (a window's pictures are taken without the look)
    VkDeviceSize bytes = VkDeviceSize(settings.width) * settings.height * (hdr_on ? 8 : 4);
    ensure_buffer(readback, bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    vkResetFences(dev, 1, &fr->fence);
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkResetCommandBuffer(cmd, 0);
    vkBeginCommandBuffer(cmd, &bi);
    VkBufferImageCopy c{};
    c.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    c.imageExtent = {uint32_t(settings.width), uint32_t(settings.height), 1};
    vkCmdCopyImageToBuffer(cmd, color.img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback.buf, 1, &c);
    vkEndCommandBuffer(cmd);
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.commandBufferCount = 1; si.pCommandBuffers = &cmd;
    vkQueueSubmit(queue, 1, &si, fr->fence);
    vkWaitForFences(dev, 1, &fr->fence, VK_TRUE, UINT64_MAX);
    rgba.resize(size_t(settings.width) * settings.height);
    if (!hdr_on) { memcpy(rgba.data(), readback.map, bytes); return; }
    // 16-bit floats, held to white (a picture file has no more)
    std::vector<uint16_t> h(rgba.size() * 4);
    memcpy(h.data(), readback.map, bytes);
    static const float show = getenv("M3_HDR_SHOW") ? std::max(1.0f, float(atof(getenv("M3_HDR_SHOW")))) : 1.0f;   // debug: this many times white shown as white
    for (size_t i = 0; i < h.size(); i++)
        reinterpret_cast<uint8_t*>(rgba.data())[i] = uint8_t(std::clamp(half_float(h[i]) / ((i & 3) == 3 ? 1.0f : show), 0.0f, 1.0f) * 255.0f + 0.5f);
    static const bool check = getenv("M3_HDR_CHECK") != nullptr;   // debug
    if (check) check_hdr(h);
}

// ---- window

bool VkRenderer::attach_surface(VkSurfaceKHR s, int w, int h, std::string& err) {
    surface = s;
    VkBool32 ok = VK_FALSE;
    vkGetPhysicalDeviceSurfaceSupportKHR(phys, qfamily, surface, &ok);
    if (!ok) { err = "the GPU cannot present to this window"; return false; }
    create_swapchain(w, h);
    return swapchain != VK_NULL_HANDLE;
}

void VkRenderer::create_swapchain(int w, int h) {
    VkSurfaceCapabilitiesKHR caps;
    VkResult cr = vkGetPhysicalDeviceSurfaceCapabilitiesKHR(phys, surface, &caps);
    if (cr != VK_SUCCESS) { surface_lost = cr == VK_ERROR_SURFACE_LOST_KHR; swapchain_bad = true; return; }
    uint32_t n = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(phys, surface, &n, nullptr);
    std::vector<VkSurfaceFormatKHR> fmts(n);
    vkGetPhysicalDeviceSurfaceFormatsKHR(phys, surface, &n, fmts.data());
    VkSurfaceFormatKHR f = fmts[0], f10{};
    for (auto& x : fmts)
        if ((x.format == VK_FORMAT_A2B10G10R10_UNORM_PACK32 || x.format == VK_FORMAT_A2R10G10B10_UNORM_PACK32) && x.colorSpace == VK_COLOR_SPACE_HDR10_ST2084_EXT) { f10 = x; break; }
    hdr_offered = f10.format != VK_FORMAT_UNDEFINED && (caps.supportedUsageFlags & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);
    for (auto& x : fmts)
        if ((x.format == VK_FORMAT_B8G8R8A8_UNORM || x.format == VK_FORMAT_R8G8B8A8_UNORM) && x.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) { f = x; break; }
    bool hdr = hdr_offered && settings.hdr && hdr_on;
    if (hdr && !create_hdr(f10.format)) hdr = hdr_offered = false;
    if (hdr) f = f10;
    bool draw = hdr;   // drawn into, not blitted to
    sc_crt_no = false;
    if (crt_style()) {
        const bool crt = (caps.supportedUsageFlags & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) && create_crt(f.format, hdr);
        sc_crt_no = !crt;
        draw |= crt;
    }
    sc_format = f.format;
    // not pre-rotated: a phone held sideways is turned by the compositor (its size
    // already comes the sideways way round: the Pixel 3 gives 2160x1080, transform 90)
    const bool turned = caps.currentTransform & (VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR | VK_SURFACE_TRANSFORM_ROTATE_270_BIT_KHR);
    const bool identity_ok = caps.supportedTransforms & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
    VkExtent2D ext = caps.currentExtent;
    if (ext.width == UINT32_MAX) ext = {uint32_t(w), uint32_t(h)};
    ext.width = std::clamp(ext.width, caps.minImageExtent.width, caps.maxImageExtent.width);
    ext.height = std::clamp(ext.height, caps.minImageExtent.height, caps.maxImageExtent.height);
    if (ext.width == 0 || ext.height == 0) { swapchain_bad = true; return; }
    sc_extent = ext;
    printf("swapchain %ux%u (surface %ux%u, transform %u, window %dx%d), %s%s\n", ext.width, ext.height,
           caps.currentExtent.width, caps.currentExtent.height, unsigned(caps.currentTransform), w, h,
           hdr ? "HDR10" : "sRGB", hdr ? "" : hdr_offered ? " (HDR10 offered)" : "");
    sc_turned = turned && identity_ok;
    VkSwapchainCreateInfoKHR ci{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    ci.surface = surface;
    ci.minImageCount = std::max(caps.minImageCount, 2u);
    if (caps.maxImageCount) ci.minImageCount = std::min(ci.minImageCount, caps.maxImageCount);
    ci.imageFormat = f.format; ci.imageColorSpace = f.colorSpace;
    ci.imageExtent = ext; ci.imageArrayLayers = 1;
    ci.imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | (draw ? VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT : 0);
    ci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ci.preTransform = identity_ok ? VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR : caps.currentTransform;
    ci.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    ci.presentMode = VK_PRESENT_MODE_FIFO_KHR;
    ci.clipped = VK_TRUE;
    ci.oldSwapchain = swapchain;
    VkSwapchainKHR sc;
    if (vkCreateSwapchainKHR(dev, &ci, nullptr, &sc) != VK_SUCCESS) { swapchain_bad = true; return; }
    destroy_sc_views();
    if (swapchain) vkDestroySwapchainKHR(dev, swapchain, nullptr);
    swapchain = sc;
    sc_hdr = hdr; sc_draw = draw;
    sc_w = w; sc_h = h;
    vkGetSwapchainImagesKHR(dev, swapchain, &n, nullptr);
    sc_images.resize(n);
    vkGetSwapchainImagesKHR(dev, swapchain, &n, sc_images.data());
    if (sc_draw) {
        for (VkImage im : sc_images) {
            VkImageViewCreateInfo vc{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
            vc.image = im; vc.viewType = VK_IMAGE_VIEW_TYPE_2D; vc.format = sc_format;
            vc.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            sc_views.push_back(VK_NULL_HANDLE);
            VKCHECK(vkCreateImageView(dev, &vc, nullptr, &sc_views.back()));
        }
        if (sc_hdr) send_hdr_metadata();
    }
    for (VkSemaphore x : sem_done) vkDestroySemaphore(dev, x, nullptr);   // the device is idle here
    sem_done.assign(n, VK_NULL_HANDLE);
    VkSemaphoreCreateInfo sci{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    for (VkSemaphore& x : sem_done) vkCreateSemaphore(dev, &sci, nullptr, &x);
    swapchain_bad = false;
}

void VkRenderer::destroy_sc_views() {
    if (sc_views.empty()) return;
    destroy_framebuffers();   // (the 1.1 path's name them)
    for (VkImageView v : sc_views) vkDestroyImageView(dev, v, nullptr);
    sc_views.clear();
}

void VkRenderer::destroy_swapchain() {
    destroy_sc_views();
    sc_hdr = sc_draw = false;
    if (swapchain) vkDestroySwapchainKHR(dev, swapchain, nullptr);
    swapchain = VK_NULL_HANDLE;
    sc_images.clear();
    for (VkSemaphore x : sem_done) vkDestroySemaphore(dev, x, nullptr);
    sem_done.clear();
}

void VkRenderer::resize_swapchain(int w, int h) { want_w = w; want_h = h; swapchain_bad = true; }

void VkRenderer::present() {
    if (!surface) return;
    double gt0 = gt.on ? gt_now() : 0;
    if (frames_used == 1) wait_frame(*fr);   // (debug: as before 5l)
    if (gt.on) { const double t = gt_now(); gt.wait_present += t - gt0; gt0 = t; }
    if (sc_hdr != (hdr_offered && settings.hdr && hdr_on)) swapchain_bad = true;   // HDR switched (here: a plain picture made on the way is not)
    // the CRT look switched on: images that can be drawn into, and its pipeline
    if (crt_style() && !sc_crt_no && !(sc_draw && pipe_crt && crt_pipe_fmt == sc_format && crt_pipe_hdr == sc_hdr)) swapchain_bad = true;
    if (swapchain_bad) {
        wait_all();
        if (surface_lost) {
            if (!remake_surface) return;
            VkSurfaceKHR s = remake_surface();
            if (!s) return;   // no window yet (the app in the background)
            destroy_swapchain();
            vkDestroySurfaceKHR(inst, surface, nullptr);
            surface = s;
            surface_lost = false;
            VkBool32 ok = VK_FALSE;
            vkGetPhysicalDeviceSurfaceSupportKHR(phys, qfamily, surface, &ok);
            if (!ok) { surface_lost = true; return; }
        }
        create_swapchain(want_w ? want_w : sc_w ? sc_w : settings.width, want_h ? want_h : sc_h ? sc_h : settings.height);
        if (swapchain_bad) return;
    }
    uint32_t idx = 0;
    VkResult ar = vkAcquireNextImageKHR(dev, swapchain, UINT64_MAX, fr->sem_acquire, VK_NULL_HANDLE, &idx);
    if (gt.on) { const double t = gt_now(); gt.acquire += t - gt0; gt0 = t; }
    if (ar == VK_ERROR_SURFACE_LOST_KHR) surface_lost = true;
    if (ar == VK_ERROR_OUT_OF_DATE_KHR || ar == VK_ERROR_SURFACE_LOST_KHR) { swapchain_bad = true; return; }
    const VkCommandBuffer cb = fr->cmd_blit;   // (draw()'s may still be running)
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkResetCommandBuffer(cb, 0);
    vkBeginCommandBuffer(cb, &bi);
    if (gt.on) { vkCmdResetQueryPool(cb, gt.pool, gt_first(*fr) + GT_MARKS, 2); vkCmdWriteTimestamp(cb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, gt.pool, gt_first(*fr) + GT_MARKS); }
    VkImage img = sc_images[idx];
    // fit the picture into the window, keeping its aspect
    float sw = float(sc_extent.width), sh = float(sc_extent.height);
    float scale = std::min(sw / float(settings.width), sh / float(settings.height));
    int dw = int(float(settings.width) * scale), dh = int(float(settings.height) * scale);
    int dx = (int(sw) - dw) / 2, dy = (int(sh) - dh) / 2;
    const bool crt = crt_style() && !sc_crt_no, drawn = sc_hdr || crt;
    if (drawn) {   // TECHNICAL 5m, 5p
        if (sc_hdr && hdr_white_sent != float(settings.hdr_white)) send_hdr_metadata();
        const VkPipelineStageFlags ATT = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        barrier(cb, img, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT, ATT, 0, ATT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
        draw_screen(cb, sc_views[idx], {{0, 0}, sc_extent}, {{dx, dy}, {uint32_t(std::max(dw, 1)), uint32_t(std::max(dh, 1))}}, crt);
        barrier(cb, img, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_IMAGE_ASPECT_COLOR_BIT, ATT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0);
    } else {
    barrier(cb, img, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT, 0, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
    VkClearColorValue black{{0, 0, 0, 1}};
    VkImageSubresourceRange rng{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdClearColorImage(cb, img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &rng);
    barrier(cb, img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
    VkImageBlit b{};
    b.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    b.srcOffsets[1] = {settings.width, settings.height, 1};
    b.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    b.dstOffsets[0] = {dx, dy, 0};
    b.dstOffsets[1] = {dx + dw, dy + dh, 1};
    vkCmdBlitImage(cb, color.img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &b, VK_FILTER_LINEAR);
    barrier(cb, img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_IMAGE_ASPECT_COLOR_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0);
    }
    if (gt.on) { vkCmdWriteTimestamp(cb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, gt.pool, gt_first(*fr) + GT_MARKS + 1); fr->blit_q = true; }
    vkEndCommandBuffer(cb);
    VkPipelineStageFlags wait = drawn ? VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT : VK_PIPELINE_STAGE_TRANSFER_BIT;
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.waitSemaphoreCount = 1; si.pWaitSemaphores = &fr->sem_acquire; si.pWaitDstStageMask = &wait;
    si.commandBufferCount = 1; si.pCommandBuffers = &cb;
    si.signalSemaphoreCount = 1; si.pSignalSemaphores = &sem_done[idx];
    vkResetFences(dev, 1, &fr->fence_blit);
    VKCHECK(vkQueueSubmit(queue, 1, &si, fr->fence_blit));
    fr->blit_pending = true;
    VkPresentInfoKHR pi{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
    pi.waitSemaphoreCount = 1; pi.pWaitSemaphores = &sem_done[idx];
    pi.swapchainCount = 1; pi.pSwapchains = &swapchain; pi.pImageIndices = &idx;
    VkResult pr = vkQueuePresentKHR(queue, &pi);
    if (gt.on) { gt.present_call += gt_now() - gt0; gt.presents++; gt_report(); }
    if (pr == VK_ERROR_SURFACE_LOST_KHR) surface_lost = true;
    if (pr == VK_ERROR_OUT_OF_DATE_KHR || (pr == VK_SUBOPTIMAL_KHR && !sc_turned) || pr == VK_ERROR_SURFACE_LOST_KHR) swapchain_bad = true;
}

void VkRenderer::shutdown() {
    if (!dev) return;
    wait_all();
    if (gt.on && gt.gpu_draws && !gt.presents) {   // (M3_LOG_GPU_TIME without a window: the whole run's mean)
        fprintf(stderr, "gpu time %dx%d msaa %d: GPU %.2f ms a picture (%llu);", w3, h3, int(samples), gt.gpu_draw / double(gt.gpu_draws), (unsigned long long)gt.gpu_draws);
        for (int i = 0; i + 1 < GT_MARKS; i++) fprintf(stderr, "%s %s %.2f", i ? "," : "", GPU_PASS[i], gpu_pass_mean(i));
        fprintf(stderr, " ms\n");
    }
    destroy_swapchain();
    destroy_targets();
    free_image(sheets); free_image(around); free_image(around_depth);
    for (auto& im : layer_img) free_image(im);
    for (Frame& f : frames)
        for (Buffer* b : {&f.staging, &f.vertices, &f.ui_vertices, &f.lights, &f.views}) free_buffer(*b);
    free_buffer(readback);
    free_image(ui_atlas);
    free_image(ui_title);
    destroy_pass_pipelines();
    destroy_hdr();
    destroy_crt();
    destroy_bloom();
    destroy_scale();
    destroy_ao(); destroy_wet(); destroy_mblur(); destroy_shadow();
    destroy_water();
    destroy_render_passes();
    vkDestroyPipelineLayout(dev, ui_layout, nullptr);
    vkDestroyDescriptorPool(dev, ui_dpool, nullptr);
    vkDestroyDescriptorSetLayout(dev, ui_dsl, nullptr);
    vkDestroySampler(dev, sampler_linear, nullptr);
    vkDestroyPipelineLayout(dev, model_layout, nullptr);
    if (gt.pool) vkDestroyQueryPool(dev, gt.pool, nullptr);
    vkDestroyPipelineLayout(dev, layer_layout, nullptr);
    vkDestroyDescriptorPool(dev, dpool, nullptr);
    vkDestroyDescriptorSetLayout(dev, dsl, nullptr);
    vkDestroySampler(dev, sampler_nearest, nullptr);
    for (Frame& f : frames) {
        vkDestroySemaphore(dev, f.sem_acquire, nullptr);
        vkDestroyFence(dev, f.fence, nullptr);
        vkDestroyFence(dev, f.fence_blit, nullptr);
    }
    vkDestroyCommandPool(dev, pool, nullptr);
    if (pipe_cache) vkDestroyPipelineCache(dev, pipe_cache, nullptr);
    vkDestroyDevice(dev, nullptr);
    dev = VK_NULL_HANDLE;
    if (surface) vkDestroySurfaceKHR(inst, surface, nullptr);
    vkDestroyInstance(inst, nullptr);
}

} // namespace m3
