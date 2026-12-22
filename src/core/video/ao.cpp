// Ambient occlusion (RenderSettings::ao; TECHNICAL 5j): darker where little of
// the sky is seen: under the cars, along walls and kerbs, in the stands. Drawn
// at "opaque done" (VkRenderer::draw) from the 3D's depth, onto the opaque
// polygons, under everything translucent. ao.frag's four passes; off, none of
// this exists.
#include "vk_renderer.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <iterator>

namespace m3 {

namespace {
const uint32_t bloom_vert_spv[] = {
#include "bloom.vert.inc"
};
const uint32_t depth_spv[] = {
#include "ao0.frag.inc"
};
const uint32_t depth_ms_spv[] = {
#include "ao0_ms.frag.inc"
};
const uint32_t occl_spv[] = {
#include "ao1.frag.inc"
};
const uint32_t smooth_spv[] = {
#include "ao2.frag.inc"
};
const uint32_t apply_spv[] = {
#include "ao3.frag.inc"
};
const uint32_t apply_ms_spv[] = {
#include "ao3_ms.frag.inc"
};
struct AoPC { float proj[4], rect[4], look[4], size[4]; };   // ao.frag's PC
struct Level { int size, slices, steps; };                   // the 3D's pixels an occlusion pixel, the lines, the steps each way
constexpr Level LEVELS[4] = {{2, 0, 0}, {2, 2, 3}, {2, 3, 4}, {1, 2, 4}};
constexpr uint32_t AO_BINDINGS = 5;
}

// the level drawn: the player's, 0 where the GPU cannot read such targets
int VkRenderer::ao_for(const RenderSettings& s, VkSampleCountFlagBits smp) const {
    static const int env = getenv("M3_AO") ? atoi(getenv("M3_AO")) : -1;   // debug: RenderSettings::ao
    const int level = std::clamp(env >= 0 ? env : s.ao, 0, 3);
    if (!level) return 0;
    VkPhysicalDeviceProperties p;
    vkGetPhysicalDeviceProperties(phys, &p);
    return (p.limits.sampledImageDepthSampleCounts & p.limits.sampledImageColorSampleCounts & smp) ? level : 0;
}

bool VkRenderer::create_ao_pipelines(std::string& err) {   // with the pass pipelines (the sample count, the level)
    if (!ao_level) return true;
    if (!ao_dsl) {
        VkDescriptorSetLayoutBinding b[AO_BINDINGS]{};
        for (uint32_t i = 0; i < AO_BINDINGS; i++) {
            b[i].binding = i; b[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            b[i].descriptorCount = 1; b[i].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
        }
        VkDescriptorSetLayoutCreateInfo dl{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        dl.bindingCount = AO_BINDINGS; dl.pBindings = b;
        VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, AO_BINDINGS};
        VkDescriptorPoolCreateInfo dp{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        dp.maxSets = 1; dp.poolSizeCount = 1; dp.pPoolSizes = &ps;
        VkPushConstantRange pcr{VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(AoPC)};
        VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        pl.setLayoutCount = 1; pl.pSetLayouts = &ao_dsl; pl.pushConstantRangeCount = 1; pl.pPushConstantRanges = &pcr;
        VkDescriptorSetAllocateInfo da{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        da.descriptorSetCount = 1; da.pSetLayouts = &ao_dsl;
        bool ok = vkCreateDescriptorSetLayout(dev, &dl, nullptr, &ao_dsl) == VK_SUCCESS && vkCreateDescriptorPool(dev, &dp, nullptr, &ao_dpool) == VK_SUCCESS;
        da.descriptorPool = ao_dpool;
        ok = ok && vkAllocateDescriptorSets(dev, &da, &ao_dset) == VK_SUCCESS && vkCreatePipelineLayout(dev, &pl, nullptr, &ao_layout) == VK_SUCCESS;
        if (!ok) { err = "Vulkan: ambient occlusion: descriptors"; return false; }
    }
    static const bool show = getenv("M3_AO_SHOW") != nullptr;   // debug: the occlusion alone, white where open
    const bool ms = samples != VK_SAMPLE_COUNT_1_BIT;
    const int32_t spec_data[4] = {int32_t(samples), LEVELS[ao_level].slices, LEVELS[ao_level].steps, show};
    const VkSpecializationMapEntry spec_entry[4] = {{0, 0, 4}, {1, 4, 4}, {2, 8, 4}, {3, 12, 4}};
    const VkSpecializationInfo spec{4, spec_entry, sizeof spec_data, spec_data};
    auto module = [&](const uint32_t* code, size_t bytes) {
        VkShaderModuleCreateInfo c{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        c.codeSize = bytes; c.pCode = code;
        VkShaderModule m = VK_NULL_HANDLE;
        vkCreateShaderModule(dev, &c, nullptr, &m);
        return m;
    };
    VkShaderModule vs = module(bloom_vert_spv, sizeof bloom_vert_spv);
    // onto: multiplied onto the picture, every sample of the pixel alike
    auto build = [&](const uint32_t* code, size_t bytes, VkFormat fmt, bool onto, VkPipeline& out) {
        VkShaderModule fs = module(code, bytes);
        VkPipelineShaderStageCreateInfo st[2]{};
        st[0].sType = st[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        st[0].stage = VK_SHADER_STAGE_VERTEX_BIT; st[0].module = vs; st[0].pName = "main";
        st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT; st[1].module = fs; st[1].pName = "main"; st[1].pSpecializationInfo = &spec;
        VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
        ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
        vp.viewportCount = 1; vp.scissorCount = 1;
        VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        rs.polygonMode = VK_POLYGON_MODE_FILL; rs.cullMode = VK_CULL_MODE_NONE; rs.lineWidth = 1.0f;
        VkPipelineMultisampleStateCreateInfo mss{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
        mss.rasterizationSamples = onto ? samples : VK_SAMPLE_COUNT_1_BIT;
        VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
        VkPipelineColorBlendAttachmentState cb{};
        cb.colorWriteMask = 0xf;
        if (onto && !show) {
            cb.blendEnable = VK_TRUE;
            cb.srcColorBlendFactor = VK_BLEND_FACTOR_ZERO; cb.dstColorBlendFactor = VK_BLEND_FACTOR_SRC_COLOR; cb.colorBlendOp = VK_BLEND_OP_ADD;
            cb.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO; cb.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE; cb.alphaBlendOp = VK_BLEND_OP_ADD;   // (the water's mark is there)
        }
        VkPipelineColorBlendStateCreateInfo cbs{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        cbs.attachmentCount = 1; cbs.pAttachments = &cb;
        VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo dys{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
        dys.dynamicStateCount = 2; dys.pDynamicStates = dyn;
        VkPipelineRenderingCreateInfo ri{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
        ri.colorAttachmentCount = 1; ri.pColorAttachmentFormats = &fmt;
        VkGraphicsPipelineCreateInfo gp{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
        pipeline_target(gp, ri, mss.rasterizationSamples);
        gp.stageCount = 2; gp.pStages = st;
        gp.pVertexInputState = &vi; gp.pInputAssemblyState = &ia; gp.pViewportState = &vp;
        gp.pRasterizationState = &rs; gp.pMultisampleState = &mss; gp.pDepthStencilState = &ds;
        gp.pColorBlendState = &cbs; gp.pDynamicState = &dys;
        gp.layout = ao_layout;
        const bool ok = vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &gp, nullptr, &out) == VK_SUCCESS;
        vkDestroyShaderModule(dev, fs, nullptr);
        return ok;
    };
    const bool ok = (ms ? build(depth_ms_spv, sizeof depth_ms_spv, AO_DIST_FMT, false, pipe_ao[0]) : build(depth_spv, sizeof depth_spv, AO_DIST_FMT, false, pipe_ao[0])) &&
                    build(occl_spv, sizeof occl_spv, AO_FMT, false, pipe_ao[1]) && build(smooth_spv, sizeof smooth_spv, AO_FMT, false, pipe_ao[2]) &&
                    (ms ? build(apply_ms_spv, sizeof apply_ms_spv, color_fmt(), true, pipe_ao[3]) : build(apply_spv, sizeof apply_spv, color_fmt(), true, pipe_ao[3]));
    vkDestroyShaderModule(dev, vs, nullptr);
    if (!ok) err = "Vulkan: ambient occlusion's pipelines could not be created";
    return ok;
}

// after the depth and the glow mask (read here)
void VkRenderer::create_ao_targets() {
    if (!ao_level || !ao_dset) return;
    const int k = LEVELS[ao_level].size;
    ao_w = (w3 + k - 1) / k; ao_h = (h3 + k - 1) / k;
    const VkImageUsageFlags use = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    ao_img[0] = make_image(uint32_t(ao_w), uint32_t(ao_h), 1, AO_DIST_FMT, use, VK_IMAGE_ASPECT_COLOR_BIT);
    for (int i : {1, 2}) ao_img[i] = make_image(uint32_t(ao_w), uint32_t(ao_h), 1, AO_FMT, use, VK_IMAGE_ASPECT_COLOR_BIT);
    const VkImageLayout RO = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    const VkDescriptorImageInfo ii[AO_BINDINGS] = {{sampler_nearest, depth.view, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL},
                                                   {sampler_nearest, glow_ms.img ? glow_ms.view : glow.view, RO},
                                                   {sampler_nearest, ao_img[0].view, RO}, {sampler_nearest, ao_img[1].view, RO}, {sampler_nearest, ao_img[2].view, RO}};
    VkWriteDescriptorSet w[AO_BINDINGS]{};
    for (uint32_t i = 0; i < AO_BINDINGS; i++) {
        w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w[i].dstSet = ao_dset; w[i].dstBinding = i; w[i].descriptorCount = 1;
        w[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; w[i].pImageInfo = &ii[i];
    }
    vkUpdateDescriptorSets(dev, AO_BINDINGS, w, 0, nullptr);
}

void VkRenderer::destroy_ao_targets() {
    for (Image& i : ao_img) free_image(i);
}

void VkRenderer::destroy_ao() {
    if (ao_layout) vkDestroyPipelineLayout(dev, ao_layout, nullptr);
    if (ao_dpool) vkDestroyDescriptorPool(dev, ao_dpool, nullptr);
    if (ao_dsl) vkDestroyDescriptorSetLayout(dev, ao_dsl, nullptr);
    ao_layout = VK_NULL_HANDLE; ao_dpool = VK_NULL_HANDLE; ao_dsl = VK_NULL_HANDLE; ao_dset = VK_NULL_HANDLE;
}

// between two parts of the 3D's pass: the depth and the glow mask are
// readable, onto (the picture the 3D is drawn in) is a colour attachment
void VkRenderer::draw_ao(VkCommandBuffer cb, const AoView& v, VkImageView onto) {
    static const float radius = getenv("M3_AO_RADIUS") ? float(atof(getenv("M3_AO_RADIUS"))) : AO_RADIUS;   // debug
    static const float power = getenv("M3_AO_POWER") ? float(atof(getenv("M3_AO_POWER"))) : AO_POWER;       // debug
    const int k = LEVELS[ao_level].size;
    AoPC pc{{2.0f / v.sx, 2.0f / v.sy, v.ox, v.oy}, {v.x, v.y, v.w, v.h},
            {radius, power, std::abs(v.sy) * 0.25f * v.h, 0.1f * v.h}, {float(w3), float(h3), float(k), v.near_z}};
    const VkPipelineStageFlags ATT = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, FRAG = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    const VkImageLayout COL = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    for (int i = 0; i < 4; i++) {
        const bool last = i == 3;
        const int w = last ? w3 : ao_w, h = last ? h3 : ao_h, s = last ? 1 : k;
        if (!last) barrier(cb, ao_img[i].img, VK_IMAGE_LAYOUT_UNDEFINED, COL, VK_IMAGE_ASPECT_COLOR_BIT, FRAG, 0, ATT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
        VkRenderingAttachmentInfo a{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        a.imageView = last ? onto : ao_img[i].view; a.imageLayout = COL;
        a.loadOp = last ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_CLEAR; a.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        a.clearValue.color = {{i == 0 ? 1e6f : 1.0f, 0, 0, 0}};   // (outside the viewport: nothing there)
        VkRenderingInfo ri{VK_STRUCTURE_TYPE_RENDERING_INFO};
        ri.renderArea = {{0, 0}, {uint32_t(w), uint32_t(h)}};
        ri.layerCount = 1; ri.colorAttachmentCount = 1; ri.pColorAttachments = &a;
        begin_rendering(cb, ri);
        const VkViewport vp{0, 0, float(w), float(h), 0, 1};
        const VkRect2D& c = v.clip;
        const int x0 = c.offset.x / s, y0 = c.offset.y / s;
        const VkRect2D sc{{x0, y0}, {uint32_t(std::min(w, (c.offset.x + int(c.extent.width) + s - 1) / s) - x0),
                                     uint32_t(std::min(h, (c.offset.y + int(c.extent.height) + s - 1) / s) - y0)}};
        vkCmdSetViewport(cb, 0, 1, &vp);
        vkCmdSetScissor(cb, 0, 1, &sc);
        vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe_ao[i]);
        vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, ao_layout, 0, 1, &ao_dset, 0, nullptr);
        vkCmdPushConstants(cb, ao_layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof pc, &pc);
        vkCmdDraw(cb, 3, 1, 0, 0);
        end_rendering(cb);
        if (!last) barrier(cb, ao_img[i].img, COL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT, ATT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, FRAG, VK_ACCESS_SHADER_READ_BIT);
    }
}

} // namespace m3
