// Motion blur (RenderSettings::motion_blur; TECHNICAL 5t): the world smeared
// along its way since the board's picture before, by Scene::motion. Drawn when
// the 3D is done, before bloom and the HUD: with it on the 3D always has a
// picture of its own (scaled(), scale.cpp) and the HUD's 3D comes after.
// mblur.frag's passes; off, none of this exists.
#include "vk_renderer.h"
#include "scene.h"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace m3 {

namespace {
const uint32_t full_vert_spv[] = {
#include "bloom.vert.inc"
};
const uint32_t mover_vert_spv[] = {
#include "mblur.vert.inc"
};
const uint32_t camera_spv[] = {
#include "mblur0.frag.inc"
};
const uint32_t camera_ms_spv[] = {
#include "mblur0_ms.frag.inc"
};
const uint32_t mover_spv[] = {
#include "mblur1.frag.inc"
};
const uint32_t mover_ms_spv[] = {
#include "mblur1_ms.frag.inc"
};
const uint32_t streak_vert_spv[] = {
#include "mblur_streak.vert.inc"
};
const uint32_t streak_spv[] = {
#include "mblur5.frag.inc"
};
const uint32_t streak_ms_spv[] = {
#include "mblur5_ms.frag.inc"
};
const uint32_t tile_spv[] = {
#include "mblur2.frag.inc"
};
const uint32_t near_spv[] = {
#include "mblur3.frag.inc"
};
const uint32_t gather_spv[] = {
#include "mblur4.frag.inc"
};
struct BlurPC { float proj[4], rect[4], back[3][4], size[4]; };   // mblur.frag's PC
static_assert(sizeof(BlurPC) <= 128);
struct Level { float shutter; int samples; };
constexpr Level LEVELS[3] = {{0, 0}, {0.5f, 10}, {1.0f, 16}};
constexpr uint32_t BINDINGS = 6;
float longest(int h) { return float(h) / 30.0f; }   // half a smear at most, pixels
int tile_size(int h) { return std::max(1, int(std::ceil(longest(h) * 0.5f))); }
void put_back(const float (&m)[4][3], BlurPC& pc) {
    for (int j = 0; j < 3; j++) for (int i = 0; i < 4; i++) pc.back[j][i] = m[i][j];
}
}

int VkRenderer::mblur_for(const RenderSettings& s, VkSampleCountFlagBits smp) const {
    static const int env = getenv("M3_MBLUR") ? atoi(getenv("M3_MBLUR")) : -1;   // debug: RenderSettings::motion_blur
    const int level = std::clamp(env >= 0 ? env : s.motion_blur, 0, 2);
    if (!level) return 0;
    VkPhysicalDeviceProperties p;
    vkGetPhysicalDeviceProperties(phys, &p);
    return (p.limits.sampledImageDepthSampleCounts & smp) ? level : 0;
}

bool VkRenderer::create_mblur_pipelines(std::string& err) {   // with the pass pipelines (the sample count, the level)
    if (!mblur_level) return true;
    if (!mblur_dsl) {
        VkDescriptorSetLayoutBinding b[BINDINGS]{};
        for (uint32_t i = 0; i < BINDINGS; i++) {
            b[i].binding = i; b[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            b[i].descriptorCount = 1; b[i].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
        }
        VkDescriptorSetLayoutCreateInfo dl{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        dl.bindingCount = BINDINGS; dl.pBindings = b;
        const VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, BINDINGS};
        VkDescriptorPoolCreateInfo dp{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        dp.maxSets = 1; dp.poolSizeCount = 1; dp.pPoolSizes = &ps;
        const VkPushConstantRange pcr{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(BlurPC)};
        VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        pl.setLayoutCount = 1; pl.pSetLayouts = &mblur_dsl; pl.pushConstantRangeCount = 1; pl.pPushConstantRanges = &pcr;
        VkDescriptorSetAllocateInfo da{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        da.descriptorSetCount = 1; da.pSetLayouts = &mblur_dsl;
        bool ok = vkCreateDescriptorSetLayout(dev, &dl, nullptr, &mblur_dsl) == VK_SUCCESS && vkCreateDescriptorPool(dev, &dp, nullptr, &mblur_dpool) == VK_SUCCESS;
        da.descriptorPool = mblur_dpool;
        ok = ok && vkAllocateDescriptorSets(dev, &da, &mblur_dset) == VK_SUCCESS && vkCreatePipelineLayout(dev, &pl, nullptr, &mblur_layout) == VK_SUCCESS;
        if (!ok) { err = "Vulkan: motion blur: descriptors"; return false; }
    }
    static const bool show = getenv("M3_MBLUR_SHOW") != nullptr;   // debug: the ways as colours, grey where still
    const int32_t spec_data[2] = {LEVELS[mblur_level].samples, show};
    const VkSpecializationMapEntry spec_entry[2] = {{0, 0, 4}, {1, 4, 4}};
    const VkSpecializationInfo spec{2, spec_entry, sizeof spec_data, spec_data};
    auto module = [&](const uint32_t* code, size_t bytes) {
        VkShaderModuleCreateInfo c{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        c.codeSize = bytes; c.pCode = code;
        VkShaderModule m = VK_NULL_HANDLE;
        vkCreateShaderModule(dev, &c, nullptr, &m);
        return m;
    };
    auto build = [&](const uint32_t* code, size_t bytes, VkFormat fmt, int mover, VkPipeline& out) {   // mover: 0 the whole picture, 1 polygons, 2 a spark's, textured
        VkShaderModule vs = mover == 2 ? module(streak_vert_spv, sizeof streak_vert_spv) : mover ? module(mover_vert_spv, sizeof mover_vert_spv) : module(full_vert_spv, sizeof full_vert_spv), fs = module(code, bytes);
        VkPipelineShaderStageCreateInfo st[2]{};
        st[0].sType = st[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        st[0].stage = VK_SHADER_STAGE_VERTEX_BIT; st[0].module = vs; st[0].pName = "main";
        st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT; st[1].module = fs; st[1].pName = "main"; st[1].pSpecializationInfo = &spec;
        const VkVertexInputBindingDescription vb{0, sizeof(SceneVertex), VK_VERTEX_INPUT_RATE_VERTEX};
        const VkVertexInputAttributeDescription va[5] = {{0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(SceneVertex, pos)}, {1, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(SceneVertex, uv)},
                                                         {2, 0, VK_FORMAT_R32_UINT, offsetof(SceneVertex, color)}, {3, 0, VK_FORMAT_R32_UINT, offsetof(SceneVertex, tex0)},
                                                         {4, 0, VK_FORMAT_R32_UINT, offsetof(SceneVertex, flags)}};
        VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        if (mover) { vi.vertexBindingDescriptionCount = 1; vi.pVertexBindingDescriptions = &vb; vi.vertexAttributeDescriptionCount = mover == 2 ? 5 : 1; vi.pVertexAttributeDescriptions = va; }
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
        VkPipelineColorBlendStateCreateInfo cbs{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        cbs.attachmentCount = 1; cbs.pAttachments = &cb;
        const VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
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
        gp.layout = mblur_layout;
        const bool ok = vkCreateGraphicsPipelines(dev, pipe_cache, 1, &gp, nullptr, &out) == VK_SUCCESS;
        vkDestroyShaderModule(dev, vs, nullptr);
        vkDestroyShaderModule(dev, fs, nullptr);
        return ok;
    };
    const bool ms = samples != VK_SAMPLE_COUNT_1_BIT;
    const bool ok = (ms ? build(camera_ms_spv, sizeof camera_ms_spv, MBLUR_FMT, 0, pipe_mblur[0]) : build(camera_spv, sizeof camera_spv, MBLUR_FMT, 0, pipe_mblur[0])) &&
                    (ms ? build(mover_ms_spv, sizeof mover_ms_spv, MBLUR_FMT, 1, pipe_mblur[1]) : build(mover_spv, sizeof mover_spv, MBLUR_FMT, 1, pipe_mblur[1])) &&
                    (ms ? build(streak_ms_spv, sizeof streak_ms_spv, MBLUR_FMT, 2, pipe_mblur[5]) : build(streak_spv, sizeof streak_spv, MBLUR_FMT, 2, pipe_mblur[5])) &&
                    build(tile_spv, sizeof tile_spv, MBLUR_FMT, 0, pipe_mblur[2]) && build(near_spv, sizeof near_spv, MBLUR_FMT, 0, pipe_mblur[3]) &&
                    build(gather_spv, sizeof gather_spv, color_fmt(), 0, pipe_mblur[4]);
    if (!ok) err = "Vulkan: motion blur's pipelines could not be created";
    return ok;
}

// after the depth and color_3d (read here); blurred itself before bloom's and the scale's sets, which read it
void VkRenderer::create_mblur_targets() {
    if (!mblur_level || !mblur_dset) return;
    const VkImageUsageFlags use = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    const int w = (w3 + 1) / 2, h = (h3 + 1) / 2, t = tile_size(h3);
    mblur_ways = make_image(uint32_t(w), uint32_t(h), 1, MBLUR_FMT, use, VK_IMAGE_ASPECT_COLOR_BIT);
    for (Image& i : mblur_tiles) i = make_image(uint32_t((w + t - 1) / t), uint32_t((h + t - 1) / t), 1, MBLUR_FMT, use, VK_IMAGE_ASPECT_COLOR_BIT);
    const VkImageLayout RO = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    const VkDescriptorImageInfo ii[BINDINGS] = {{sampler_nearest, depth.view, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL}, {sampler_nearest, mblur_ways.view, RO},
                                                {sampler_nearest, mblur_tiles[0].view, RO}, {sampler_nearest, mblur_tiles[1].view, RO}, {sampler_linear, color_3d.view, RO},
                                                {sampler_nearest, sheets.view, RO}};
    VkWriteDescriptorSet w5[BINDINGS]{};
    for (uint32_t i = 0; i < BINDINGS; i++) {
        w5[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w5[i].dstSet = mblur_dset; w5[i].dstBinding = i; w5[i].descriptorCount = 1;
        w5[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; w5[i].pImageInfo = &ii[i];
    }
    vkUpdateDescriptorSets(dev, BINDINGS, w5, 0, nullptr);
}

void VkRenderer::destroy_mblur_targets() {
    for (Image* i : {&mblur_ways, &mblur_tiles[0], &mblur_tiles[1], &blurred}) free_image(*i);
}

void VkRenderer::destroy_mblur() {
    if (mblur_layout) vkDestroyPipelineLayout(dev, mblur_layout, nullptr);
    if (mblur_dpool) vkDestroyDescriptorPool(dev, mblur_dpool, nullptr);
    if (mblur_dsl) vkDestroyDescriptorSetLayout(dev, mblur_dsl, nullptr);
    mblur_layout = VK_NULL_HANDLE; mblur_dpool = VK_NULL_HANDLE; mblur_dsl = VK_NULL_HANDLE; mblur_dset = VK_NULL_HANDLE;
}

// the 3D's pass has ended: color_3d and the depth are readable. views: each
// viewport's place and projection; camera: the one the still scenery is seen by
// (null: no motion known, the picture goes through as it is)
void VkRenderer::draw_mblur(VkCommandBuffer cb, const Scene& scene, const std::vector<AoView>& views, const AoView* camera) {
    static const float shutter_env = getenv("M3_MBLUR_SHUTTER") ? float(atof(getenv("M3_MBLUR_SHUTTER"))) : 0.0f;   // debug: the part of a picture's time
    const float shutter = shutter_env > 0 ? shutter_env : LEVELS[mblur_level].shutter;
    const VkPipelineStageFlags ATT = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, FRAG = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    const VkImageLayout COL = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    const VkShaderStageFlags BOTH = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    const int t = tile_size(h3), w = (w3 + 1) / 2, h = (h3 + 1) / 2;
    BlurPC pc{};
    auto see = [&](const AoView& v) {
        const float p[4] = {v.sx, v.sy, v.ox, v.oy}, r[4] = {v.x, v.y, v.w, v.h};
        memcpy(pc.proj, p, sizeof p); memcpy(pc.rect, r, sizeof r);
        pc.size[0] = v.near_z; pc.size[1] = shutter; pc.size[2] = longest(h3); pc.size[3] = float(t);
    };
    auto half = [&](const VkRect2D& c) {
        const int x0 = c.offset.x / 2, y0 = c.offset.y / 2;
        return VkRect2D{{x0, y0}, {uint32_t(std::max(0, std::min(w, (c.offset.x + int(c.extent.width) + 1) / 2) - x0)),
                                   uint32_t(std::max(0, std::min(h, (c.offset.y + int(c.extent.height) + 1) / 2) - y0))}};
    };
    const Image* to[4] = {&mblur_ways, &mblur_tiles[0], &mblur_tiles[1], &blurred};
    for (int i = 0; i < 4; i++) {
        const int tw = i == 0 ? w : i == 3 ? w3 : (w + t - 1) / t, th = i == 0 ? h : i == 3 ? h3 : (h + t - 1) / t;
        barrier(cb, to[i]->img, VK_IMAGE_LAYOUT_UNDEFINED, COL, VK_IMAGE_ASPECT_COLOR_BIT, FRAG, 0, ATT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
        VkRenderingAttachmentInfo a{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        a.imageView = to[i]->view; a.imageLayout = COL;
        a.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR; a.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        a.clearValue.color = {{0, 0, i == 0 ? 6e4f : 0.0f, 0}};   // (outside the viewport: still, far off)
        VkRenderingInfo ri{VK_STRUCTURE_TYPE_RENDERING_INFO};
        ri.renderArea = {{0, 0}, {uint32_t(tw), uint32_t(th)}};
        ri.layerCount = 1; ri.colorAttachmentCount = 1; ri.pColorAttachments = &a;
        begin_rendering(cb, ri);
        VkViewport vp{0, 0, float(tw), float(th), 0, 1};
        VkRect2D sc = ri.renderArea;
        vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, mblur_layout, 0, 1, &mblur_dset, 0, nullptr);
        if (i == 0 && camera) {
            see(*camera);
            put_back(scene.motion.camera, pc);
            sc = half(camera->clip);
            vkCmdSetViewport(cb, 0, 1, &vp);
            vkCmdSetScissor(cb, 0, 1, &sc);
            vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe_mblur[0]);
            vkCmdPushConstants(cb, mblur_layout, BOTH, 0, sizeof pc, &pc);
            vkCmdDraw(cb, 3, 1, 0, 0);
            // a window over the world (the patient's in Emergency Call Ambulance) has an eye of its own: still and in front, but for what moves in it
            VkClearAttachment still{VK_IMAGE_ASPECT_COLOR_BIT, 0, {}};
            still.clearValue.color = {{0, 0, camera->near_z, 0}};
            for (size_t v = 0; v < views.size(); v++) {
                const SceneViewport& sv = scene.viewports[v];
                if (sv.priority == scene.viewports[0].priority || (sv.x <= 1.0f && sv.x + sv.w >= 495.0f)) continue;
                const VkClearRect r{half(views[v].clip), 0, 1};
                if (r.rect.extent.width && r.rect.extent.height) vkCmdClearAttachments(cb, 1, &still, 1, &r);
            }
            const VkDeviceSize zero = 0;
            vkCmdBindVertexBuffers(cb, 0, 1, &fr->vertices.buf, &zero);
            vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe_mblur[1]);
            uint32_t seen = ~0u, glass = mblur_glass_at;
            auto look = [&](uint32_t viewport) {
                if (viewport == seen) return;
                seen = viewport;
                const AoView& v = views[seen];
                see(v);
                vp = {v.x * 0.5f, v.y * 0.5f, v.w * 0.5f, v.h * 0.5f, 0, 1};
                sc = half(v.clip);
                vkCmdSetViewport(cb, 0, 1, &vp);
                vkCmdSetScissor(cb, 0, 1, &sc);
            };
            for (const SceneMotion::Mover& m : scene.motion.movers) {
                const SceneInstance& in = scene.instances[m.instance];
                const uint32_t glass_at = glass;
                glass += in.alpha_count;
                if (in.viewport >= views.size() || !in.opaque_count) continue;
                look(in.viewport);
                put_back(m.back, pc);
                vkCmdPushConstants(cb, mblur_layout, BOTH, 0, sizeof pc, &pc);
                vkCmdDraw(cb, in.opaque_count, 1, inst_opaque_at[m.instance], 0);
                if (in.alpha_count) vkCmdDraw(cb, in.alpha_count, 1, glass_at, 0);   // (its windows: they leave no depth, and would smear as the road behind)
            }
            if (!scene.motion.streaks.empty()) vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe_mblur[5]);
            for (uint32_t i : scene.motion.streaks) {
                const SceneInstance& in = scene.instances[i];
                const uint32_t at = glass;
                glass += in.alpha_count;
                if (in.viewport >= views.size()) continue;
                look(in.viewport);
                vkCmdPushConstants(cb, mblur_layout, BOTH, 0, sizeof pc, &pc);
                vkCmdDraw(cb, in.alpha_count, 1, at, 0);
            }
        } else if (i > 0) {
            if (camera) see(*camera);
            else { pc.rect[2] = float(w3); pc.rect[3] = float(h3); pc.size[2] = longest(h3); pc.size[3] = float(t); }
            vkCmdSetViewport(cb, 0, 1, &vp);
            vkCmdSetScissor(cb, 0, 1, &sc);
            vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe_mblur[i + 1]);
            vkCmdPushConstants(cb, mblur_layout, BOTH, 0, sizeof pc, &pc);
            vkCmdDraw(cb, 3, 1, 0, 0);
        }
        end_rendering(cb);
        barrier(cb, to[i]->img, COL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT, ATT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, FRAG, VK_ACCESS_SHADER_READ_BIT);
    }
}

} // namespace m3
