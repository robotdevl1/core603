// The 3D's own resolution (RenderSettings::scale_3d; TECHNICAL 5i): the
// world drawn into a picture of its own, smaller or larger than the output,
// then brought to the output's size (scale.frag). The HUD's 3D pieces, the
// HUD layer and the menus are drawn at the output's size
// (VkRenderer::draw's last part). At 1 none of this exists.
#include "vk_renderer.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace m3 {

namespace {
const uint32_t bloom_vert_spv[] = {
#include "bloom.vert.inc"
};
const uint32_t scale_frag_spv[] = {
#include "scale.frag.inc"
};
}

// the 3D's size for these settings: scale_3d, no larger than the GPU's
// images may be and, above the output's size, than a quarter of its memory holds
void VkRenderer::size_3d(const RenderSettings& s, VkSampleCountFlagBits smp, int& w, int& h) const {
    static const float env = getenv("M3_SCALE_3D") ? float(atof(getenv("M3_SCALE_3D"))) / 100.0f : 0.0f;   // debug: RenderSettings::scale_3d, percent
    double k = std::clamp(double(env > 0 ? env : s.scale_3d), 0.25, 2.0);
    w = s.width; h = s.height;
    if (std::abs(k - 1.0) < 0.005) return;
    if (k > 1.0) {
        VkPhysicalDeviceProperties p;
        vkGetPhysicalDeviceProperties(phys, &p);
        const auto& l = p.limits;
        const double mw = std::min({l.maxImageDimension2D, l.maxFramebufferWidth, l.maxViewportDimensions[0]}),
                     mh = std::min({l.maxImageDimension2D, l.maxFramebufferHeight, l.maxViewportDimensions[1]});
        k = std::min({k, mw / s.width, mh / s.height});
        VkPhysicalDeviceMemoryProperties mp;
        vkGetPhysicalDeviceMemoryProperties(phys, &mp);
        VkDeviceSize heap = 0;
        for (uint32_t i = 0; i < mp.memoryHeapCount; i++)
            if (mp.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) heap = std::max(heap, mp.memoryHeaps[i].size);
        // a pixel: colour, depth and glow a sample, and the averaged ones
        const double bytes = 9.0 * int(smp) + 5.0;
        k = std::min(k, std::sqrt(double(heap) / 4.0 / (bytes * s.width * s.height)));
        if (k < 1.005) return;
    }
    w = std::max(16, int(std::lround(s.width * k)));
    h = std::max(16, int(std::lround(s.height * k)));
}

bool VkRenderer::create_scale_pipelines(std::string& err) {   // after bloom's: its sets' and push constants' layout
    if (!scale_dpool) {
        VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 6};
        VkDescriptorPoolCreateInfo dp{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        dp.maxSets = 3; dp.poolSizeCount = 1; dp.pPoolSizes = &ps;
        vkCreateDescriptorPool(dev, &dp, nullptr, &scale_dpool);
        const VkDescriptorSetLayout layouts[3] = {bloom_dsl, bloom_dsl, bloom_dsl};
        VkDescriptorSetAllocateInfo da{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        da.descriptorPool = scale_dpool; da.descriptorSetCount = 3; da.pSetLayouts = layouts;
        if (vkAllocateDescriptorSets(dev, &da, scale_set) != VK_SUCCESS) { err = "Vulkan: the 3D's resolution: descriptor sets"; return false; }
    }
    auto module = [&](const uint32_t* code, size_t bytes) {
        VkShaderModuleCreateInfo c{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        c.codeSize = bytes; c.pCode = code;
        VkShaderModule m = VK_NULL_HANDLE;
        vkCreateShaderModule(dev, &c, nullptr, &m);
        return m;
    };
    VkShaderModule vs = module(bloom_vert_spv, sizeof bloom_vert_spv), fs = module(scale_frag_spv, sizeof scale_frag_spv);
    // hud: in the HUD pieces' pass (the 3D's sample count, a depth target)
    // over: the HUD's 3D drawn apart, laid on the picture (its alpha: what shows of the picture)
    auto build = [&](bool hud, VkPipeline& out, bool over = false) {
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
        ms.rasterizationSamples = hud ? samples : VK_SAMPLE_COUNT_1_BIT;
        VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
        VkPipelineColorBlendAttachmentState cb{};
        cb.colorWriteMask = 0xf;
        if (over) {
            cb.blendEnable = VK_TRUE;
            cb.srcColorBlendFactor = VK_BLEND_FACTOR_ONE; cb.dstColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA; cb.colorBlendOp = VK_BLEND_OP_ADD;
            cb.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO; cb.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE; cb.alphaBlendOp = VK_BLEND_OP_ADD;
        }
        VkPipelineColorBlendStateCreateInfo cbs{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        cbs.attachmentCount = 1; cbs.pAttachments = &cb;
        VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo dys{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
        dys.dynamicStateCount = 2; dys.pDynamicStates = dyn;
        const VkFormat fmt = color_fmt();
        VkPipelineRenderingCreateInfo ri{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
        ri.colorAttachmentCount = 1; ri.pColorAttachmentFormats = &fmt;
        ri.depthAttachmentFormat = hud ? DEPTH_FMT : VK_FORMAT_UNDEFINED;
        VkGraphicsPipelineCreateInfo gp{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
        pipeline_target(gp, ri, ms.rasterizationSamples);
        gp.stageCount = 2; gp.pStages = st;
        gp.pVertexInputState = &vi; gp.pInputAssemblyState = &ia; gp.pViewportState = &vp;
        gp.pRasterizationState = &rs; gp.pMultisampleState = &ms; gp.pDepthStencilState = &ds;
        gp.pColorBlendState = &cbs; gp.pDynamicState = &dys;
        gp.layout = bloom_layout;
        return vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &gp, nullptr, &out) == VK_SUCCESS;
    };
    const bool ok = build(false, pipe_scale) && build(true, pipe_scale_hud) && (!hud_over || build(false, pipe_scale_over, true));
    vkDestroyShaderModule(dev, vs, nullptr);
    vkDestroyShaderModule(dev, fs, nullptr);
    if (!ok) err = "Vulkan: the pipelines of the 3D's resolution could not be created";
    return ok;
}

// after bloom's targets (its top level is read here)
void VkRenderer::create_scale_targets() {
    if (!scaled()) return;
    const uint32_t W = uint32_t(settings.width), H = uint32_t(settings.height);
    hud_depth = make_image(W, H, 1, DEPTH_FMT, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, VK_IMAGE_ASPECT_DEPTH_BIT, samples);
    if (samples != VK_SAMPLE_COUNT_1_BIT)
        hud_ms = make_image(W, H, 1, color_fmt(), VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT, VK_IMAGE_ASPECT_COLOR_BIT, samples);
    if (hud_over && samples != VK_SAMPLE_COUNT_1_BIT)
        hud_1x = make_image(W, H, 1, color_fmt(), VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
    const VkDescriptorImageInfo pic{sampler_linear, picture_3d().view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
                                glo{sampler_linear, bloom_lv[0].view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    const VkDescriptorImageInfo apart{sampler_linear, hud_1x.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    const uint32_t n = hud_1x.img ? 6 : 4;
    VkWriteDescriptorSet w[6]{};
    for (uint32_t i = 0; i < n; i++) {   // set 0 without bloom: the picture stands in for the glow (not read)
        w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w[i].dstSet = scale_set[i / 2]; w[i].dstBinding = i & 1; w[i].descriptorCount = 1;
        w[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; w[i].pImageInfo = i >= 4 ? &apart : i == 3 ? &glo : &pic;
    }
    vkUpdateDescriptorSets(dev, n, w, 0, nullptr);
}

void VkRenderer::destroy_scale_targets() {
    for (Image* i : {&color_3d, &hud_ms, &hud_1x, &hud_depth}) free_image(*i);
}

void VkRenderer::destroy_scale() {
    if (scale_dpool) vkDestroyDescriptorPool(dev, scale_dpool, nullptr);
    scale_dpool = VK_NULL_HANDLE;
}

} // namespace m3
