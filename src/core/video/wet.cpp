// The wet road (Scene::wet; TECHNICAL 5u): the cars, walls and sky mirrored in
// the ground the game marks (Scene::mark_wet). Drawn at "opaque done"
// (VkRenderer::draw) from the picture so far and its depth, under everything
// translucent. wet.frag's four passes; made with the first scene that asks.
#include "scene.h"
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
const uint32_t depth_spv[] = {
#include "wet0.frag.inc"
};
const uint32_t depth_ms_spv[] = {
#include "wet0_ms.frag.inc"
};
const uint32_t trace_spv[] = {
#include "wet1.frag.inc"
};
const uint32_t smooth_spv[] = {
#include "wet2.frag.inc"
};
const uint32_t onto_spv[] = {
#include "wet3.frag.inc"
};
constexpr uint32_t WET_PC_BYTES = 128;   // wet.frag's PC: the least Vulkan promises
constexpr float REACH = 300;             // the longest ray (metres)
constexpr uint32_t WET_BINDINGS = 6;
constexpr float LEVEL = 0.7f;   // a polygon's normal upright by this much is ground (45 degrees: the ovals' banks are 30 and more)
}

// the ground: every opaque polygon level or banked seen from above, in the world's
// viewports, but of the models marked dry (cars)
void Scene::mark_wet() {
    const float* u = wet.world[1];
    const float ul = std::sqrt(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]);
    if (!wet.on || ul < 1e-6f) return;
    for (const SceneInstance& in : instances) {
        if (in.dry || in.viewport >= viewports.size() || viewports[in.viewport].priority >= 3) continue;
        for (uint32_t i = in.first_opaque; i + 2 < in.first_opaque + in.opaque_count; i += 3) {
            const float *a = opaque[i].pos, *b = opaque[i + 1].pos, *c = opaque[i + 2].pos;
            const float p[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]}, q[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
            const float n[3] = {p[1] * q[2] - p[2] * q[1], p[2] * q[0] - p[0] * q[2], p[0] * q[1] - p[1] * q[0]};
            float up = (n[0] * u[0] + n[1] * u[1] + n[2] * u[2]) / ul;
            if (n[0] * a[0] + n[1] * a[1] + n[2] * a[2] > 0) up = -up;   // (the side the eye sees: a roof from below looks down)
            if (up <= 0 || up * up < LEVEL * LEVEL * (n[0] * n[0] + n[1] * n[1] + n[2] * n[2])) continue;
            for (int k = 0; k < 3; k++) opaque[i + k].tex0 |= WET_GROUND;
        }
    }
}

bool VkRenderer::create_wet_pipelines(std::string& err) {   // with the pass pipelines (the sample count, the level)
    if (!wet_made) return true;
    if (!wet_dsl) {
        VkDescriptorSetLayoutBinding b[WET_BINDINGS]{};
        for (uint32_t i = 0; i < WET_BINDINGS; i++) {
            b[i].binding = i; b[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            b[i].descriptorCount = 1; b[i].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
        }
        VkDescriptorSetLayoutCreateInfo dl{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        dl.bindingCount = WET_BINDINGS; dl.pBindings = b;
        VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, WET_BINDINGS};
        VkDescriptorPoolCreateInfo dp{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        dp.maxSets = 1; dp.poolSizeCount = 1; dp.pPoolSizes = &ps;
        VkPushConstantRange pcr{VK_SHADER_STAGE_FRAGMENT_BIT, 0, WET_PC_BYTES};
        VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        pl.setLayoutCount = 1; pl.pSetLayouts = &wet_dsl; pl.pushConstantRangeCount = 1; pl.pPushConstantRanges = &pcr;
        VkDescriptorSetAllocateInfo da{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        da.descriptorSetCount = 1; da.pSetLayouts = &wet_dsl;
        bool ok = vkCreateDescriptorSetLayout(dev, &dl, nullptr, &wet_dsl) == VK_SUCCESS && vkCreateDescriptorPool(dev, &dp, nullptr, &wet_dpool) == VK_SUCCESS;
        da.descriptorPool = wet_dpool;
        ok = ok && vkAllocateDescriptorSets(dev, &da, &wet_dset) == VK_SUCCESS && vkCreatePipelineLayout(dev, &pl, nullptr, &wet_layout) == VK_SUCCESS;
        if (!ok) { err = "Vulkan: the wet road: descriptors"; return false; }
    }
    static const int show = getenv("M3_WET_SHOW") ? atoi(getenv("M3_WET_SHOW")) : 0;   // debug: 1 the reflection alone, 2 the ground
    const bool ms = samples != VK_SAMPLE_COUNT_1_BIT;
    const int32_t spec_data[1] = {show};
    const VkSpecializationMapEntry spec_entry[1] = {{0, 0, 4}};
    const VkSpecializationInfo spec{1, spec_entry, sizeof spec_data, spec_data};
    auto module = [&](const uint32_t* code, size_t bytes) {
        VkShaderModuleCreateInfo c{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        c.codeSize = bytes; c.pCode = code;
        VkShaderModule m = VK_NULL_HANDLE;
        vkCreateShaderModule(dev, &c, nullptr, &m);
        return m;
    };
    VkShaderModule vs = module(bloom_vert_spv, sizeof bloom_vert_spv);
    // onto: onto the picture, every sample of the pixel alike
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
        if (onto) {
            cb.blendEnable = VK_TRUE;
            cb.srcColorBlendFactor = VK_BLEND_FACTOR_ONE; cb.dstColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA; cb.colorBlendOp = VK_BLEND_OP_ADD;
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
        gp.layout = wet_layout;
        const bool ok = vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &gp, nullptr, &out) == VK_SUCCESS;
        vkDestroyShaderModule(dev, fs, nullptr);
        return ok;
    };
    const bool ok = (ms ? build(depth_ms_spv, sizeof depth_ms_spv, AO_DIST_FMT, false, pipe_wet[0]) : build(depth_spv, sizeof depth_spv, AO_DIST_FMT, false, pipe_wet[0])) &&
                    build(trace_spv, sizeof trace_spv, BLOOM_FMT, false, pipe_wet[1]) && build(smooth_spv, sizeof smooth_spv, BLOOM_FMT, false, pipe_wet[2]) &&
                    build(onto_spv, sizeof onto_spv, color_fmt(), true, pipe_wet[3]);
    vkDestroyShaderModule(dev, vs, nullptr);
    if (!ok) err = "Vulkan: the wet road's pipelines could not be created";
    return ok;
}

// after the picture, the depth and the glow mask (read here)
void VkRenderer::create_wet_targets() {
    if (!wet_made || !wet_dset) return;
    const VkImageUsageFlags use = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    for (int i = 0; i < 3; i++) wet_img[i] = make_image(uint32_t((w3 + 1) / 2), uint32_t((h3 + 1) / 2), 1, i ? BLOOM_FMT : AO_DIST_FMT, use, VK_IMAGE_ASPECT_COLOR_BIT);
    const VkImageLayout RO = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    const VkDescriptorImageInfo ii[WET_BINDINGS] = {{sampler_nearest, depth.view, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL},
                                                    {sampler_nearest, glow.view, RO}, {sampler_nearest, scaled() ? color_3d.view : color.view, RO},
                                                    {sampler_nearest, wet_img[0].view, RO}, {sampler_linear, wet_img[1].view, RO},
                                                    {sampler_linear, wet_img[2].view, RO}};
    VkWriteDescriptorSet w[WET_BINDINGS]{};
    for (uint32_t i = 0; i < WET_BINDINGS; i++) {
        w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w[i].dstSet = wet_dset; w[i].dstBinding = i; w[i].descriptorCount = 1;
        w[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; w[i].pImageInfo = &ii[i];
    }
    vkUpdateDescriptorSets(dev, WET_BINDINGS, w, 0, nullptr);
}

void VkRenderer::destroy_wet_targets() {
    for (Image& i : wet_img) { if (i.img) free_image(i); i = Image{}; }
}

void VkRenderer::destroy_wet() {
    if (wet_layout) vkDestroyPipelineLayout(dev, wet_layout, nullptr);
    if (wet_dpool) vkDestroyDescriptorPool(dev, wet_dpool, nullptr);
    if (wet_dsl) vkDestroyDescriptorSetLayout(dev, wet_dsl, nullptr);
    wet_layout = VK_NULL_HANDLE; wet_dpool = VK_NULL_HANDLE; wet_dsl = VK_NULL_HANDLE; wet_dset = VK_NULL_HANDLE;
    wet_made = false;
}

// the first scene that asks (draw(), its own frame waited for): the targets and
// pipelines again, with this effect's; where the GPU cannot read them, it stays off
bool VkRenderer::depth_reader(bool& made, bool& tried, const char* what) {
    tried = true;
    VkPhysicalDeviceProperties p;
    vkGetPhysicalDeviceProperties(phys, &p);
    if (!(p.limits.sampledImageDepthSampleCounts & samples)) { fprintf(stderr, "Vulkan: no %s: no depth textures of this sample count\n", what); return false; }
    wait_all();
    made = true;
    destroy_targets();
    destroy_pass_pipelines();
    std::string err;
    if (!create_pipelines(err) || !create_ui_pipeline(err)) fprintf(stderr, "%s\n", err.c_str());
    create_targets();
    return true;
}

// between two parts of the 3D's pass: the depth, the ground's mask and the
// picture so far are readable. passes 0 to 2 (onto null), then 3 onto the picture
void VkRenderer::draw_wet(VkCommandBuffer cb, const AoView& v, const SceneWet& s, float unit, VkImageView onto) {
    static const float amount = getenv("M3_WET_AMOUNT") ? float(atof(getenv("M3_WET_AMOUNT"))) : 1.0f;   // debug
    // view -> world: the rows of world -> view turned about, over their length
    float back[3][4];
    for (int r = 0; r < 3; r++) {
        const float* a = s.world[r];
        const float l = std::max(a[0] * a[0] + a[1] * a[1] + a[2] * a[2], 1e-12f);
        back[r][3] = 0;
        for (int j = 0; j < 3; j++) { back[r][j] = a[j] / l; back[r][3] -= s.world[3][j] * a[j] / l; }
    }
    float pc[32] = {2.0f / v.sx, 2.0f / v.sy, v.ox, v.oy, v.x, v.y, v.w, v.h};
    std::copy(&back[0][0], &back[0][0] + 12, pc + 8);
    const float tail[12] = {s.level[0], s.level[1], s.level[2], unit, s.up[0], s.up[1], s.up[2], std::clamp(s.amount * amount, 0.0f, 1.0f), float(w3), float(h3), v.near_z, REACH};
    std::copy(tail, tail + 12, pc + 20);
    const VkPipelineStageFlags ATT = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, FRAG = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    const VkImageLayout COL = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    for (int i = onto ? 3 : 0; i < (onto ? 4 : 3); i++) {
        const bool last = i == 3;
        const int k = last ? 1 : 2, w = (w3 + k - 1) / k, h = (h3 + k - 1) / k;
        if (!last) barrier(cb, wet_img[i].img, VK_IMAGE_LAYOUT_UNDEFINED, COL, VK_IMAGE_ASPECT_COLOR_BIT, FRAG, 0, ATT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
        VkRenderingAttachmentInfo a{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        a.imageView = last ? onto : wet_img[i].view; a.imageLayout = COL;
        a.loadOp = last ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_CLEAR; a.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        VkRenderingInfo ri{VK_STRUCTURE_TYPE_RENDERING_INFO};
        ri.renderArea = {{0, 0}, {uint32_t(w), uint32_t(h)}};
        ri.layerCount = 1; ri.colorAttachmentCount = 1; ri.pColorAttachments = &a;
        begin_rendering(cb, ri);
        const VkViewport vp{0, 0, float(w), float(h), 0, 1};
        const VkRect2D& c = v.clip;
        const int x0 = c.offset.x / k, y0 = c.offset.y / k;
        const VkRect2D sc{{x0, y0}, {uint32_t(std::min(w, (c.offset.x + int(c.extent.width) + k - 1) / k) - x0),
                                     uint32_t(std::min(h, (c.offset.y + int(c.extent.height) + k - 1) / k) - y0)}};
        vkCmdSetViewport(cb, 0, 1, &vp);
        vkCmdSetScissor(cb, 0, 1, &sc);
        vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe_wet[i]);
        vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, wet_layout, 0, 1, &wet_dset, 0, nullptr);
        vkCmdPushConstants(cb, wet_layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof pc, pc);
        vkCmdDraw(cb, 3, 1, 0, 0);
        end_rendering(cb);
        if (!last) barrier(cb, wet_img[i].img, COL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT, ATT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, FRAG, VK_ACCESS_SHADER_READ_BIT);
    }
}

} // namespace m3
