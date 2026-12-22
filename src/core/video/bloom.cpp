// Bloom (TECHNICAL 5d "Bloom"): a glow round the brightest things. The 3D
// pass writes a glow mask beside the picture (model.frag: self-lit polygons
// by their brightness, lit ones by the light beyond white); here the picture
// times the mask is taken to half size, halved 5 times (13-tap filter), and
// spread back up level by level (3x3 tent, each added to the level above);
// pass B then adds the top level to the picture (vk_renderer.cpp draw).
#include "vk_renderer.h"
#include <cstdio>
#include <cstdlib>
#include <algorithm>

namespace m3 {

namespace {
const uint32_t bloom_vert_spv[] = {
#include "bloom.vert.inc"
};
const uint32_t bloom_frag_spv[] = {
#include "bloom.frag.inc"
};
struct BloomPC { float texel[2]; float strength; uint32_t mode; };
}

bool VkRenderer::create_bloom_pipelines(std::string& err) {
    // the chain's pipelines do not depend on the sample count: once; the last, onto
    // the picture, again with its format (destroy_pass_pipelines)
    if (pipe_bloom && pipe_bloom_comp) return true;
  if (!bloom_layout) {
    VkDescriptorSetLayoutBinding b[2]{};
    for (int i = 0; i < 2; i++) {
        b[i].binding = uint32_t(i); b[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        b[i].descriptorCount = 1; b[i].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    }
    VkDescriptorSetLayoutCreateInfo dl{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    dl.bindingCount = 2; dl.pBindings = b;
    vkCreateDescriptorSetLayout(dev, &dl, nullptr, &bloom_dsl);
    const uint32_t nsets = 1 + BLOOM_LEVELS;
    VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 2 * nsets};
    VkDescriptorPoolCreateInfo dp{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    dp.maxSets = nsets; dp.poolSizeCount = 1; dp.pPoolSizes = &ps;
    vkCreateDescriptorPool(dev, &dp, nullptr, &bloom_dpool);
    VkDescriptorSetLayout layouts[1 + BLOOM_LEVELS];
    std::fill(layouts, layouts + nsets, bloom_dsl);
    VkDescriptorSet sets[1 + BLOOM_LEVELS];
    VkDescriptorSetAllocateInfo da{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    da.descriptorPool = bloom_dpool; da.descriptorSetCount = nsets; da.pSetLayouts = layouts;
    if (vkAllocateDescriptorSets(dev, &da, sets) != VK_SUCCESS) { err = "Vulkan: bloom's descriptor sets"; return false; }
    bloom_prefilter = sets[0];
    for (int i = 0; i < BLOOM_LEVELS; i++) bloom_read[i] = sets[1 + i];
    VkPushConstantRange pcr{VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(BloomPC)};
    VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pl.setLayoutCount = 1; pl.pSetLayouts = &bloom_dsl; pl.pushConstantRangeCount = 1; pl.pPushConstantRanges = &pcr;
    vkCreatePipelineLayout(dev, &pl, nullptr, &bloom_layout);
  }

    auto module = [&](const uint32_t* code, size_t bytes) {
        VkShaderModuleCreateInfo c{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        c.codeSize = bytes; c.pCode = code;
        VkShaderModule m = VK_NULL_HANDLE;
        vkCreateShaderModule(dev, &c, nullptr, &m);
        return m;
    };
    VkShaderModule vs = module(bloom_vert_spv, sizeof bloom_vert_spv), fs = module(bloom_frag_spv, sizeof bloom_frag_spv);
    auto build = [&](VkFormat fmt, bool add, VkPipeline& out) {
        VkPipelineShaderStageCreateInfo st[2]{};
        st[0].sType = st[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        st[0].stage = VK_SHADER_STAGE_VERTEX_BIT; st[0].module = vs; st[0].pName = "main";
        st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT; st[1].module = fs; st[1].pName = "main";
        VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
        ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
        vp.viewportCount = 1; vp.scissorCount = 1;
        VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        rs.polygonMode = VK_POLYGON_MODE_FILL; rs.cullMode = VK_CULL_MODE_NONE; rs.lineWidth = 1.0f;
        VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
        ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
        VkPipelineColorBlendAttachmentState cb{};
        cb.colorWriteMask = 0xf;
        if (add) {
            cb.blendEnable = VK_TRUE;
            cb.srcColorBlendFactor = cb.dstColorBlendFactor = VK_BLEND_FACTOR_ONE; cb.colorBlendOp = VK_BLEND_OP_ADD;
            cb.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO; cb.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE; cb.alphaBlendOp = VK_BLEND_OP_ADD;
        }
        VkPipelineColorBlendStateCreateInfo cbs{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        cbs.attachmentCount = 1; cbs.pAttachments = &cb;
        VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo dys{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
        dys.dynamicStateCount = 2; dys.pDynamicStates = dyn;
        VkPipelineRenderingCreateInfo ri{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
        ri.colorAttachmentCount = 1; ri.pColorAttachmentFormats = &fmt;
        VkGraphicsPipelineCreateInfo gp{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
        pipeline_target(gp, ri, VK_SAMPLE_COUNT_1_BIT);
        gp.stageCount = 2; gp.pStages = st;
        gp.pVertexInputState = &vi; gp.pInputAssemblyState = &ia; gp.pViewportState = &vp;
        gp.pRasterizationState = &rs; gp.pMultisampleState = &ms; gp.pDepthStencilState = &ds;
        gp.pColorBlendState = &cbs; gp.pDynamicState = &dys;
        gp.layout = bloom_layout;
        return vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &gp, nullptr, &out) == VK_SUCCESS;
    };
    bool ok = (pipe_bloom || (build(BLOOM_FMT, false, pipe_bloom) && build(BLOOM_FMT, true, pipe_bloom_add))) && build(color_fmt(), true, pipe_bloom_comp);
    vkDestroyShaderModule(dev, vs, nullptr);
    vkDestroyShaderModule(dev, fs, nullptr);
    if (!ok) err = "Vulkan: bloom's pipelines could not be created";
    return ok;
}

void VkRenderer::create_bloom_targets() {
    const uint32_t W = uint32_t(w3), H = uint32_t(h3);
    glow = make_image(W, H, 1, glow_fmt(), VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
    if (samples != VK_SAMPLE_COUNT_1_BIT)
        glow_ms = make_image(W, H, 1, glow_fmt(), VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | (ao_level ? VK_IMAGE_USAGE_SAMPLED_BIT : water_made || split_3d ? 0 : VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT),
                             VK_IMAGE_ASPECT_COLOR_BIT, samples);
    // level 0 a quarter of the picture's size (the prefilter's 4 taps cover
    // its 4x4 pixels), then each halved. The output's size, not the 3D's own
    // (TECHNICAL 5i): the glow as wide on the screen at every resolution
    int w = std::max(1, (settings.width + 3) / 4), h = std::max(1, (settings.height + 3) / 4);
    for (int i = 0; i < BLOOM_LEVELS; i++) {
        if (i) { w = std::max(1, (w + 1) / 2); h = std::max(1, (h + 1) / 2); }
        bloom_w[i] = w; bloom_h[i] = h;
        bloom_lv[i] = make_image(uint32_t(w), uint32_t(h), 1, BLOOM_FMT, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                                 VK_IMAGE_ASPECT_COLOR_BIT);
    }
    if (!bloom_dsl) return;
    VkDescriptorImageInfo ii[2 + 2 * BLOOM_LEVELS];
    VkWriteDescriptorSet wr[2 + 2 * BLOOM_LEVELS]{};
    int n = 0;
    auto put = [&](VkDescriptorSet set, uint32_t binding, VkImageView view) {
        ii[n] = {sampler_linear, view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        wr[n].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        wr[n].dstSet = set; wr[n].dstBinding = binding; wr[n].descriptorCount = 1;
        wr[n].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; wr[n].pImageInfo = &ii[n];
        n++;
    };
    put(bloom_prefilter, 0, scaled() ? color_3d.view : color.view);
    put(bloom_prefilter, 1, glow.view);
    for (int i = 0; i < BLOOM_LEVELS; i++) { put(bloom_read[i], 0, bloom_lv[i].view); put(bloom_read[i], 1, bloom_lv[i].view); }
    vkUpdateDescriptorSets(dev, uint32_t(n), wr, 0, nullptr);
}

void VkRenderer::destroy_bloom_targets() {
    free_image(glow);
    if (glow_ms.img) free_image(glow_ms);
    glow_ms = Image{};
    for (auto& im : bloom_lv) free_image(im);
}

void VkRenderer::destroy_bloom() {
    for (VkPipeline* p : {&pipe_bloom, &pipe_bloom_add, &pipe_bloom_comp}) {
        if (*p) vkDestroyPipeline(dev, *p, nullptr);
        *p = VK_NULL_HANDLE;
    }
    if (bloom_layout) vkDestroyPipelineLayout(dev, bloom_layout, nullptr);
    if (bloom_dpool) vkDestroyDescriptorPool(dev, bloom_dpool, nullptr);
    if (bloom_dsl) vkDestroyDescriptorSetLayout(dev, bloom_dsl, nullptr);
    bloom_layout = VK_NULL_HANDLE; bloom_dpool = VK_NULL_HANDLE; bloom_dsl = VK_NULL_HANDLE;
}

// the 3D's picture and glow are in SHADER_READ_ONLY (pass A resolved them); the levels
// are left in SHADER_READ_ONLY, level 0 holding the glow to add
void VkRenderer::draw_bloom(VkCommandBuffer cb) {
    auto pass = [&](int level, VkPipeline pipe, VkDescriptorSet set, float tw, float th, float strength, uint32_t mode, bool load) {
        VkRenderingAttachmentInfo a{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        a.imageView = bloom_lv[level].view; a.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        a.loadOp = load ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        a.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        VkRenderingInfo ri{VK_STRUCTURE_TYPE_RENDERING_INFO};
        ri.renderArea = {{0, 0}, {uint32_t(bloom_w[level]), uint32_t(bloom_h[level])}};
        ri.layerCount = 1; ri.colorAttachmentCount = 1; ri.pColorAttachments = &a;
        begin_rendering(cb, ri);
        VkViewport vp{0, 0, float(bloom_w[level]), float(bloom_h[level]), 0, 1};
        vkCmdSetViewport(cb, 0, 1, &vp);
        vkCmdSetScissor(cb, 0, 1, &ri.renderArea);
        vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
        vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, bloom_layout, 0, 1, &set, 0, nullptr);
        BloomPC pc{{1.0f / tw, 1.0f / th}, strength, mode};
        vkCmdPushConstants(cb, bloom_layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof pc, &pc);
        vkCmdDraw(cb, 3, 1, 0, 0);
        end_rendering(cb);
    };
    const VkPipelineStageFlags ATT = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, FRAG = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    const VkAccessFlags W = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, RW = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                        R = VK_ACCESS_SHADER_READ_BIT;
    // down: the picture's glow at half size, then each level halved
    for (int i = 0; i < BLOOM_LEVELS; i++) {
        barrier(cb, bloom_lv[i].img, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT, FRAG, 0, ATT, W);
        if (i == 0) pass(0, pipe_bloom, bloom_prefilter, float(settings.width), float(settings.height), 1.0f, 0, false);
        else pass(i, pipe_bloom, bloom_read[i - 1], float(bloom_w[i - 1]), float(bloom_h[i - 1]), 1.0f, 1, false);
        barrier(cb, bloom_lv[i].img, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT, ATT, W, FRAG, R);
    }
    // up: each smaller level spread and added to the one above it
    for (int i = BLOOM_LEVELS - 2; i >= 0; i--) {
        barrier(cb, bloom_lv[i].img, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT, FRAG, R, ATT, RW);
        pass(i, pipe_bloom_add, bloom_read[i + 1], float(bloom_w[i + 1]), float(bloom_h[i + 1]), 1.0f, 2, true);
        barrier(cb, bloom_lv[i].img, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT, ATT, W, FRAG, R);
    }
}

} // namespace m3
