// Live shadows (Scene::shadow; TECHNICAL 5k): what the game marks as casters
// (its cars) drawn once more from the sun into a depth map, read by model.frag
// as the lit polygons that are no casters are drawn. A game that never asks:
// none of this exists but a map of one texel (the shader names it).
#include "scene.h"
#include "vk_renderer.h"
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>

namespace m3 {

namespace {
const uint32_t shadow_vert_spv[] = {
#include "shadow.vert.inc"
};
float dot3(const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
bool unit(float* a) {
    const float l = std::sqrt(dot3(a, a));
    if (!(l > 1e-6f)) return false;
    for (int i = 0; i < 3; i++) a[i] /= l;
    return true;
}
constexpr uint32_t MAP_SIZE[3] = {1, 2048, 4096};
}

// the map for shadow_level, and its descriptor (nothing in flight)
void VkRenderer::create_shadow_map() {
    free_image(shadow_map);
    shadow_map = Image{};
    VkPhysicalDeviceProperties p;
    vkGetPhysicalDeviceProperties(phys, &p);
    shadow_size = std::min(MAP_SIZE[shadow_level], p.limits.maxImageDimension2D);
    shadow_map = make_image(shadow_size, shadow_size, 1, DEPTH_FMT, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_DEPTH_BIT);
    shadow_ready = false;
    const VkDescriptorImageInfo ii{sampler_nearest, shadow_map.view, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    w.dstBinding = 4; w.descriptorCount = 1; w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; w.pImageInfo = &ii;
    for (Frame& f : frames) {
        w.dstSet = f.dset;
        vkUpdateDescriptorSets(dev, 1, &w, 0, nullptr);
    }
}

bool VkRenderer::create_shadow_pipeline(std::string& err) {   // with the pass pipelines
    if (!shadow_level) return true;
    if (!shadow_layout) {
        VkPushConstantRange pcr{VK_SHADER_STAGE_VERTEX_BIT, 0, 12 * sizeof(float)};
        VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        pl.pushConstantRangeCount = 1; pl.pPushConstantRanges = &pcr;
        if (vkCreatePipelineLayout(dev, &pl, nullptr, &shadow_layout) != VK_SUCCESS) { err = "Vulkan: car shadows: the layout"; return false; }
    }
    VkShaderModuleCreateInfo c{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    c.codeSize = sizeof shadow_vert_spv; c.pCode = shadow_vert_spv;
    VkShaderModule vs = VK_NULL_HANDLE;
    vkCreateShaderModule(dev, &c, nullptr, &vs);
    VkPipelineShaderStageCreateInfo st{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
    st.stage = VK_SHADER_STAGE_VERTEX_BIT; st.module = vs; st.pName = "main";
    const VkVertexInputBindingDescription vb{0, sizeof(SceneVertex), VK_VERTEX_INPUT_RATE_VERTEX};
    const VkVertexInputAttributeDescription va{0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(SceneVertex, pos)};
    VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    vi.vertexBindingDescriptionCount = 1; vi.pVertexBindingDescriptions = &vb; vi.vertexAttributeDescriptionCount = 1; vi.pVertexAttributeDescriptions = &va;
    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    vp.viewportCount = 1; vp.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.polygonMode = VK_POLYGON_MODE_FILL; rs.cullMode = VK_CULL_MODE_NONE; rs.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    ds.depthTestEnable = VK_TRUE; ds.depthWriteEnable = VK_TRUE; ds.depthCompareOp = VK_COMPARE_OP_LESS;
    VkPipelineColorBlendStateCreateInfo cbs{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    const VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dys{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dys.dynamicStateCount = 2; dys.pDynamicStates = dyn;
    VkPipelineRenderingCreateInfo ri{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    ri.depthAttachmentFormat = DEPTH_FMT;
    VkGraphicsPipelineCreateInfo gp{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    pipeline_target(gp, ri, VK_SAMPLE_COUNT_1_BIT);
    gp.stageCount = 1; gp.pStages = &st;
    gp.pVertexInputState = &vi; gp.pInputAssemblyState = &ia; gp.pViewportState = &vp;
    gp.pRasterizationState = &rs; gp.pMultisampleState = &ms; gp.pDepthStencilState = &ds;
    gp.pColorBlendState = &cbs; gp.pDynamicState = &dys;
    gp.layout = shadow_layout;
    const bool ok = vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &gp, nullptr, &pipe_shadow) == VK_SUCCESS;
    vkDestroyShaderModule(dev, vs, nullptr);
    if (!ok) err = "Vulkan: car shadows' pipeline could not be created";
    return ok;
}

void VkRenderer::destroy_shadow() {
    free_image(shadow_map);
    if (shadow_layout) vkDestroyPipelineLayout(dev, shadow_layout, nullptr);
    shadow_layout = VK_NULL_HANDLE;
}

// The map round this picture's casters. Its axes and its texels stay where
// they are in the world (Scene::shadow.world), so a still car's edge does not
// crawl as the camera moves; its size goes in steps. false: nothing casts
bool VkRenderer::fit_shadow(const Scene& scene, ShadowView& out) const {
    const SceneShadow& s = scene.shadow;
    if (!s.on || !shadow_level || !pipe_shadow) return false;
    const float unit_m = s.unit > 0 ? s.unit : 1.0f;   // units in a metre
    out.unit = unit_m;
    float L[3], U[3], V[3];   // towards the sun, the map's x and y: view space
    for (int j = 0; j < 3; j++) L[j] = s.sun[0] * s.world[0][j] + s.sun[1] * s.world[1][j] + s.sun[2] * s.world[2][j];
    if (!unit(L)) return false;
    const float* wx = s.world[0];
    const float* wz = s.world[2];
    const float* from = std::fabs(dot3(wx, L)) <= std::fabs(dot3(wz, L)) ? wx : wz;
    const float k = dot3(from, L);
    for (int j = 0; j < 3; j++) U[j] = from[j] - k * L[j];
    if (!unit(U)) return false;
    V[0] = L[1] * U[2] - L[2] * U[1]; V[1] = L[2] * U[0] - L[0] * U[2]; V[2] = L[0] * U[1] - L[1] * U[0];
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    for (const SceneInstance& in : scene.instances) {
        if (!in.caster) continue;
        for (uint32_t i = in.first_opaque; i < in.first_opaque + in.opaque_count; i++) {
            const float* p = scene.opaque[i].pos;
            const float q[3] = {dot3(p, U), dot3(p, V), -dot3(p, L)};   // (the depth grows away from the sun)
            for (int j = 0; j < 3; j++) { lo[j] = std::min(lo[j], q[j]); hi[j] = std::max(hi[j], q[j]); }
        }
        for (uint32_t i = in.first_hidden; i < in.first_hidden + in.hidden_count; i++) {
            const float* p = scene.hidden[i].pos;
            const float q[3] = {dot3(p, U), dot3(p, V), -dot3(p, L)};
            for (int j = 0; j < 3; j++) { lo[j] = std::min(lo[j], q[j]); hi[j] = std::max(hi[j], q[j]); }
        }
    }
    if (!(lo[0] <= hi[0])) return false;
    static const float contact = getenv("M3_SHADOW_CONTACT") ? float(atof(getenv("M3_SHADOW_CONTACT"))) : -1.0f;   // debug
    out.contact = std::clamp(contact >= 0 ? contact : s.contact, 0.0f, 1.0f);
    // the casters' feet, into view space (row vectors)
    static_assert(sizeof out.feet / sizeof out.feet[0] == SHADOW_FEET);
    out.feet_count = out.contact > 0 ? uint32_t(std::min(s.feet.size(), size_t(SHADOW_FEET))) : 0;
    for (uint32_t i = 0; i < out.feet_count; i++) {
        const SceneShadow::Foot& f = s.feet[i];
        for (int j = 0; j < 3; j++) {
            out.feet[i][0][j] = f.at[0] * s.world[0][j] + f.at[1] * s.world[1][j] + f.at[2] * s.world[2][j] + s.world[3][j];
            out.feet[i][1][j] = f.side[0] * s.world[0][j] + f.side[1] * s.world[1][j] + f.side[2] * s.world[2][j];
            out.feet[i][2][j] = f.along[0] * s.world[0][j] + f.along[1] * s.world[1][j] + f.along[2] * s.world[2][j];
        }
        out.feet[i][0][3] = f.soft;
        out.feet[i][3][0] = f.pale;
        out.feet[i][1][3] = f.half[0];
        out.feet[i][2][3] = f.half[1];
    }
    // a foot's corners, a little wider than its soft edge, count for the map's place too
    auto corner = [&](uint32_t f, int c, float* p) {
        const auto& F = out.feet[f];
        const float edge = 0.6f * F[0][3] * unit_m;
        const float x = (c & 1 ? 1.0f : -1.0f) * (F[1][3] + edge), z = (c & 2 ? 1.0f : -1.0f) * (F[2][3] + edge);
        for (int j = 0; j < 3; j++) p[j] = F[0][j] + x * F[1][j] + z * F[2][j];
    };
    for (uint32_t f = 0; f < out.feet_count; f++)
        for (int c = 0; c < 4; c++) {
            float p[3];
            corner(f, c, p);
            const float q[3] = {dot3(p, U), dot3(p, V), -dot3(p, L)};
            for (int j = 0; j < 3; j++) { lo[j] = std::min(lo[j], q[j]); hi[j] = std::max(hi[j], q[j]); }
        }
    float size = s.least * unit_m;   // the map is wide; steps of a quarter (never less: an edge would turn sharp when a car is alone)
    const float need = std::max(hi[0] - lo[0], hi[1] - lo[1]) * (1.0f + 16.0f / float(shadow_size));   // (the filter's reach at the edges)
    while (size < need && size < 4096.0f * unit_m) size *= 1.25f;
    const float texel = size / float(shadow_size);
    const float* axis[2] = {U, V};
    for (int a = 0; a < 2; a++) {
        const float o = dot3(s.world[3], axis[a]);   // the world's origin on this axis
        const float at = o + std::floor(((lo[a] + hi[a] - size) * 0.5f - o) / texel) * texel;
        for (int j = 0; j < 3; j++) out.m[a][j] = axis[a][j] / size;
        out.m[a][3] = -at / size;
    }
    const float span = hi[2] - lo[2] + 0.2f * unit_m;
    for (int j = 0; j < 3; j++) { out.m[2][j] = -L[j] / span; out.sun[j] = L[j]; }
    out.m[2][3] = -(lo[2] - 0.1f * unit_m) / span;
    out.span = span;
    // where there is anything to look at: each caster triangle's box, wider by the filter's reach, and the feet
    std::fill(std::begin(out.cells), std::end(out.cells), 0u);
    const float reach = 6.0f / float(shadow_size);
    auto mark = [&](const float* p0, const float* p1, const float* p2, float wider) {
        const float* p[3] = {p0, p1, p2};
        int c0[2], c1[2];
        for (int a = 0; a < 2; a++) {
            float l = 1e30f, h = -1e30f;
            for (int k = 0; k < 3; k++) {
                const float x = dot3(p[k], out.m[a]) + out.m[a][3];
                l = std::min(l, x); h = std::max(h, x);
            }
            c0[a] = std::clamp(int(std::floor((l - wider) * 64)), 0, 63);
            c1[a] = std::clamp(int(std::floor((h + wider) * 64)), 0, 63);
        }
        for (int y = c0[1]; y <= c1[1]; y++)
            for (int x = c0[0]; x <= c1[0]; x++) out.cells[y * 2 + (x >> 5)] |= 1u << (x & 31);
    };
    for (const SceneInstance& in : scene.instances) {
        if (!in.caster) continue;
        for (uint32_t i = in.first_opaque; i + 2 < in.first_opaque + in.opaque_count; i += 3) {
            mark(scene.opaque[i].pos, scene.opaque[i + 1].pos, scene.opaque[i + 2].pos, reach);
        }
        for (uint32_t i = in.first_hidden; i + 2 < in.first_hidden + in.hidden_count; i += 3)
            mark(scene.hidden[i].pos, scene.hidden[i + 1].pos, scene.hidden[i + 2].pos, reach);
    }
    for (uint32_t f = 0; f < out.feet_count; f++) {
        float p[4][3];
        for (int c = 0; c < 4; c++) corner(f, c, p[c]);
        mark(p[0], p[1], p[2], 0);   // (two halves: a turned foot's box is not all the map)
        mark(p[3], p[1], p[2], 0);
    }
    static const float strength = getenv("M3_SHADOW_STRENGTH") ? float(atof(getenv("M3_SHADOW_STRENGTH"))) : -1.0f;   // debug
    out.strength = std::clamp(strength >= 0 ? strength : s.strength, 0.0f, 1.0f);
    out.range = s.range;
    out.bias = s.bias;
    out.self_lit = s.self_lit;
    static const bool print = getenv("M3_PRINT_SHADOW_MAP") != nullptr;   // debug
    if (print) {
        uint32_t n = 0, v = 0;
        for (const SceneInstance& in : scene.instances) if (in.caster) { n++; v += in.opaque_count + in.hidden_count; }
        fprintf(stderr, "shadow map: %u models, %u vertices, %.1f units wide, a texel %.4f, %.1f deep, sun %.2f %.2f %.2f in the world\n", n, v, size, texel, span, s.sun[0], s.sun[1], s.sun[2]);
    }
    return true;
}

// Whether any of these polygons can take the shadow: model.frag's sun_shadow's own ways out, for whole
// triangles (a little wide, for its rounding). Where none can, the shader without it draws the same.
bool VkRenderer::takes_shadow(const ShadowView& m, const std::vector<SceneVertex>& vs, uint32_t first, uint32_t count) {
    if (m.strength <= 0) return false;
    const bool self_lit = m.self_lit && m.feet_count > 0;
    const size_t end = std::min(size_t(first) + count, vs.size());
    // the marked cells' box, so that most polygons are out after one axis
    uint64_t row[64], any = 0;
    int top = 64, bottom = -1;
    for (int y = 0; y < 64; y++) {
        row[y] = uint64_t(m.cells[y * 2 + 1]) << 32 | m.cells[y * 2];
        any |= row[y];
        if (row[y]) { top = std::min(top, y); bottom = y; }
    }
    if (!any) return false;
    const float least[3] = {float(std::countr_zero(any)) / 64 - 0.001f, float(top) / 64 - 0.001f, -0.001f};
    const float most[3] = {float(64 - std::countl_zero(any)) / 64 + 0.001f, float(bottom + 1) / 64 + 0.001f, 1e30f};
    for (size_t i = first; i + 2 < end; i += 3) {
        if ((vs[i].flags & SHADOW_CASTER) || (!self_lit && !(vs[i].flags & (1u << 28)))) continue;
        if (-std::max({vs[i].pos[2], vs[i + 1].pos[2], vs[i + 2].pos[2]}) >= m.range) continue;
        float lo[3], hi[3];
        bool out = false;
        for (int a = 0; a < 3 && !out; a++) {
            const float* ax = m.m[a];
            const float q0 = dot3(vs[i].pos, ax) + ax[3], q1 = dot3(vs[i + 1].pos, ax) + ax[3], q2 = dot3(vs[i + 2].pos, ax) + ax[3];
            lo[a] = std::min({q0, q1, q2}); hi[a] = std::max({q0, q1, q2});
            out = hi[a] < least[a] || lo[a] > most[a];
        }
        if (out) continue;
        auto cell = [](float q) { return int(std::clamp(q, 0.0f, 1.0f) * 63.999f); };
        const int x0 = cell(lo[0] - 0.001f), x1 = cell(hi[0] + 0.001f), y1 = cell(hi[1] + 0.001f);
        const uint64_t across = (~uint64_t(0) << x0) & (~uint64_t(0) >> (63 - x1));
        for (int y = cell(lo[1] - 0.001f); y <= y1; y++) if (row[y] & across) return true;
    }
    return false;
}

// A viewport's opaque vertices, in the order they were uploaded, in runs that take the shadow or do not
// (m null: none does) and reflect or do not (reflect.cpp). What belongs to no model of its own is taken to
// take the shadow, and not to reflect.
void VkRenderer::model_runs(const Scene& scene, const ShadowView* m, uint32_t vi) {
    runs.clear();
    const SceneViewport& v = scene.viewports[vi];
    const bool shaded = m != nullptr;
    std::vector<ModelRun> models;
    bool any = false;
    for (size_t i = 0; i < scene.instances.size(); i++) {
        const SceneInstance& in = scene.instances[i];
        if (in.viewport != vi || !in.opaque_count) continue;
        models.push_back({inst_opaque_at[i], in.opaque_count, shaded && takes_shadow(*m, scene.opaque, in.first_opaque, in.opaque_count), in.reflects});
        any = any || in.reflects;
    }
    std::sort(models.begin(), models.end(), [](const ModelRun& a, const ModelRun& b) { return a.first < b.first; });
    uint32_t at = v.first_opaque;
    const uint32_t end = v.first_opaque + v.opaque_count;
    auto add = [&](uint32_t count, bool takes, bool reflects) {
        if (!count) return;
        if (!runs.empty() && runs.back().takes == takes && runs.back().reflects == reflects) runs.back().count += count;
        else runs.push_back({at, count, takes, reflects});
        at += count;
    };
    for (const ModelRun& r : models) {
        if (r.first < at || r.first + r.count > end) { runs.assign(1, {v.first_opaque, v.opaque_count, shaded, any}); return; }   // (not plain ranges)
        add(r.first - at, shaded, false);
        add(r.count, r.takes, r.reflects);
    }
    add(end - at, shaded, false);
}

// the map drawn (fit null: only made readable, the first time)
void VkRenderer::draw_shadow_map(VkCommandBuffer cb, const Scene& scene, const ShadowView* fit) {
    const VkPipelineStageFlags Z = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT, FRAG = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    const VkAccessFlags ZW = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, ZR = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT;
    const VkImageLayout RO = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL, ATT = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    if (!fit) {
        if (!shadow_ready) barrier(cb, shadow_map.img, VK_IMAGE_LAYOUT_UNDEFINED, RO, VK_IMAGE_ASPECT_DEPTH_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0, FRAG, VK_ACCESS_SHADER_READ_BIT);
        shadow_ready = true;
        return;
    }
    barrier(cb, shadow_map.img, VK_IMAGE_LAYOUT_UNDEFINED, ATT, VK_IMAGE_ASPECT_DEPTH_BIT, FRAG, 0, Z, ZR | ZW);
    VkRenderingAttachmentInfo d{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    d.imageView = shadow_map.view; d.imageLayout = ATT;
    d.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR; d.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    d.clearValue.depthStencil = {1.0f, 0};
    VkRenderingInfo ri{VK_STRUCTURE_TYPE_RENDERING_INFO};
    ri.renderArea = {{0, 0}, {shadow_size, shadow_size}};
    ri.layerCount = 1; ri.pDepthAttachment = &d;
    begin_rendering(cb, ri);
    const VkViewport vp{0, 0, float(shadow_size), float(shadow_size), 0, 1};
    vkCmdSetViewport(cb, 0, 1, &vp);
    vkCmdSetScissor(cb, 0, 1, &ri.renderArea);
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe_shadow);
    vkCmdPushConstants(cb, shadow_layout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof fit->m, fit->m);
    const VkDeviceSize zero = 0;
    vkCmdBindVertexBuffers(cb, 0, 1, &fr->vertices.buf, &zero);
    for (size_t i = 0; i < scene.instances.size(); i++)
        if (scene.instances[i].caster) {
            const SceneInstance& in = scene.instances[i];
            if (in.opaque_count) vkCmdDraw(cb, in.opaque_count, 1, inst_opaque_at[i], 0);
            if (in.hidden_count) vkCmdDraw(cb, in.hidden_count, 1, uint32_t(scene.opaque.size() + scene.alpha.size()) + in.first_hidden, 0);
        }
    end_rendering(cb);
    barrier(cb, shadow_map.img, ATT, RO, VK_IMAGE_ASPECT_DEPTH_BIT, Z, ZW, FRAG, VK_ACCESS_SHADER_READ_BIT);
    shadow_ready = true;
}

} // namespace m3
