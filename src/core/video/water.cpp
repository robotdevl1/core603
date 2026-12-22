// The water pass (TECHNICAL 5e "The water pass"): Scene::water's polygons drawn
// over a copy of the picture so far, with the 3D's depth read as a texture. The
// frame's 3D pass is ended before them and taken up again after them
// (vk_renderer.cpp draw). The targets and pipelines are made with the first
// scene that has water: a game without it draws exactly as before.
#include "vk_renderer.h"
#include "scene.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace m3 {

namespace {
struct WaterData { float ax[4], az[4], up[4], sun[4], body[4], look[4], view[4]; };   // water.frag's Water
}

bool VkRenderer::create_water(std::string& err) {
    VkDescriptorSetLayoutBinding b[3]{};
    for (uint32_t i = 0; i < 3; i++) {
        b[i].binding = i; b[i].descriptorCount = 1; b[i].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
        b[i].descriptorType = i < 2 ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER : VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    }
    VkDescriptorSetLayoutCreateInfo dl{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    dl.bindingCount = 3; dl.pBindings = b;
    VkDescriptorPoolSize ps[2] = {{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 2 * MAX_FRAMES}, {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, MAX_FRAMES}};
    VkDescriptorPoolCreateInfo dp{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    dp.maxSets = MAX_FRAMES; dp.poolSizeCount = 2; dp.pPoolSizes = ps;
    if (vkCreateDescriptorSetLayout(dev, &dl, nullptr, &water_dsl) != VK_SUCCESS || vkCreateDescriptorPool(dev, &dp, nullptr, &water_dpool) != VK_SUCCESS) {
        err = "Vulkan: the water's descriptors"; return false;
    }
    VkDescriptorSetAllocateInfo da{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    da.descriptorPool = water_dpool; da.descriptorSetCount = 1; da.pSetLayouts = &water_dsl;
    for (Frame& f : frames)
        if (vkAllocateDescriptorSets(dev, &da, &f.water_dset) != VK_SUCCESS) { err = "Vulkan: the water's descriptor set"; return false; }
    // set 0 and the push constants as the model pipelines have them: both stay bound
    VkPushConstantRange pcr{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, MODEL_PC_BYTES};
    const VkDescriptorSetLayout sets[2] = {dsl, water_dsl};
    VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pl.setLayoutCount = 2; pl.pSetLayouts = sets; pl.pushConstantRangeCount = 1; pl.pPushConstantRanges = &pcr;
    if (vkCreatePipelineLayout(dev, &pl, nullptr, &water_layout) != VK_SUCCESS) { err = "Vulkan: the water's layout"; return false; }
    for (Frame& f : frames) f.water_data = make_buffer(sizeof(WaterData), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
    return true;
}

// the copy of the picture (with create_targets)
void VkRenderer::create_water_targets() {
    if (!water_made) return;
    water_copy = make_image(uint32_t(w3), uint32_t(h3), 1, color_fmt(),
                            VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
    const VkDescriptorImageInfo ii[2] = {{sampler_linear, water_copy.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
                                         {sampler_nearest, depth.view, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL}};
    for (Frame& f : frames) {
        const VkDescriptorBufferInfo bi{f.water_data.buf, 0, sizeof(WaterData)};
        VkWriteDescriptorSet w[3]{};
        for (uint32_t i = 0; i < 3; i++) {
            w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            w[i].dstSet = f.water_dset; w[i].dstBinding = i; w[i].descriptorCount = 1;
            w[i].descriptorType = i < 2 ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER : VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
            if (i < 2) w[i].pImageInfo = &ii[i]; else w[i].pBufferInfo = &bi;
        }
        vkUpdateDescriptorSets(dev, 3, w, 0, nullptr);
    }
}

void VkRenderer::destroy_water_targets() {
    if (water_copy.img) free_image(water_copy);
    water_copy = Image{};
}

void VkRenderer::destroy_water() {
    if (water_layout) vkDestroyPipelineLayout(dev, water_layout, nullptr);
    if (water_dpool) vkDestroyDescriptorPool(dev, water_dpool, nullptr);
    if (water_dsl) vkDestroyDescriptorSetLayout(dev, water_dsl, nullptr);
    for (Frame& f : frames) free_buffer(f.water_data);
    water_layout = VK_NULL_HANDLE; water_dpool = VK_NULL_HANDLE; water_dsl = VK_NULL_HANDLE;
    water_made = false;
}

// the first scene with water (draw(), its own frame waited for): its targets and pipelines;
// on a failure water is drawn as any translucent polygon
void VkRenderer::make_water() {
    water_tried = true;
    wait_all();
    std::string err;
    VkPhysicalDeviceProperties p;
    vkGetPhysicalDeviceProperties(phys, &p);
    if (!(p.limits.sampledImageDepthSampleCounts & samples)) err = "Vulkan: no depth textures of this sample count";
    else if (create_water(err)) {
        water_made = true;
        destroy_targets();
        destroy_pass_pipelines();
        if (create_pipelines(err) && create_ui_pipeline(err)) { create_targets(); return; }
        create_targets();
    }
    fprintf(stderr, "%s\n", err.c_str());
}

void VkRenderer::fill_water(const SceneWater& s, float vw, float vh) {
    static const bool plain = getenv("M3_WATER_PLAIN") != nullptr;   // debug: the polygons as model.frag draws them (the pass alone checked)
    const WaterData d{{s.axis_x[0], s.axis_x[1], s.axis_x[2], s.time}, {s.axis_z[0], s.axis_z[1], s.axis_z[2], s.wave},
                      {s.up[0], s.up[1], s.up[2], s.slope}, {s.sun[0], s.sun[1], s.sun[2], s.glint},
                      {s.body[0], s.body[1], s.body[2], s.texture}, {s.reflect_down, s.reflect_far, s.under, s.speed},
                      {vw, vh, plain ? 1.0f : 0.0f, 0}};
    memcpy(fr->water_data.map, &d, sizeof d);
}

} // namespace m3
