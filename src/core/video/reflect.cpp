// Reflections in the cars' paint and glass without ray tracing, for every GPU
// (TECHNICAL 5t): the scene drawn once more, small and without the cars, and
// looked up by the way each pixel's mirrored view goes (shaders/reflect.glsl).
// Off unless a game asks (Scene::reflections) and marks its cars (Scene::mark_reflects).
#include "scene.h"
#include "vk_renderer.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace m3 {

static constexpr uint32_t AROUND_W = 320, AROUND_H = 180;

bool VkRenderer::reflects(const SceneViewport& v) { return v.priority < 3 && v.x <= 1.0f && v.x + v.w >= 495.0f; }

void Scene::mark_reflects(SceneInstance& in) {
    in.reflects = true;
    for (uint32_t i = in.first_opaque; i < in.first_opaque + in.opaque_count; i++) opaque[i].tex0 |= REFLECTS;
    for (uint32_t i = in.first_alpha; i < in.first_alpha + in.alpha_count; i++) alpha[i].tex0 |= REFLECTS;
}

// the surroundings' picture and its descriptor (nothing in flight); before a scene
// has asked for reflections one texel, for the descriptor only
void VkRenderer::create_reflect() {
    free_image(around); free_image(around_depth);
    around = around_depth = Image{};
    around_ready = false;
    const bool on = reflect_made;
    const uint32_t w = on ? AROUND_W : 1, h = on ? AROUND_H : 1;
    around = make_image(w, h, 1, AROUND_FMT, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
    if (on) around_depth = make_image(w, h, 1, DEPTH_FMT, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, VK_IMAGE_ASPECT_DEPTH_BIT);
    const VkDescriptorImageInfo ii{sampler_linear, around.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet wd{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    wd.dstBinding = 5; wd.descriptorCount = 1; wd.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; wd.pImageInfo = &ii;
    for (Frame& f : frames) { wd.dstSet = f.dset; vkUpdateDescriptorSets(dev, 1, &wd, 0, nullptr); }
}

// the projection a viewport's surroundings are drawn with, and looked up by
void VkRenderer::reflect_view(const SceneViewport& v, float wide, float out[4]) const {
    out[0] = v.sx * wide; out[1] = v.sy; out[2] = v.cx * wide; out[3] = v.cy;
}

bool VkRenderer::draw_reflect(VkCommandBuffer cb, const Scene* scene, float wide, uint32_t zero_view) {
    const VkPipelineStageFlags ATT = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, FRAG = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                               Z = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    const VkAccessFlags AW = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, ZRW = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    const VkImageLayout RO = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, COL = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, ZATT = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    if (!scene || !pipe_around) {
        if (!around_ready) barrier(cb, around.img, VK_IMAGE_LAYOUT_UNDEFINED, RO, VK_IMAGE_ASPECT_COLOR_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0, FRAG, VK_ACCESS_SHADER_READ_BIT);
        around_ready = true;
        return false;
    }
    barrier(cb, around.img, VK_IMAGE_LAYOUT_UNDEFINED, COL, VK_IMAGE_ASPECT_COLOR_BIT, FRAG, 0, ATT, AW);
    barrier(cb, around_depth.img, VK_IMAGE_LAYOUT_UNDEFINED, ZATT, VK_IMAGE_ASPECT_DEPTH_BIT, Z, VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, Z, ZRW);
    VkRenderingAttachmentInfo c{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO}, d{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    c.imageView = around.view; c.imageLayout = COL; c.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR; c.storeOp = VK_ATTACHMENT_STORE_OP_STORE;   // (cleared to nothing: alpha 0)
    d.imageView = around_depth.view; d.imageLayout = ZATT; d.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR; d.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    VkRenderingInfo ri{VK_STRUCTURE_TYPE_RENDERING_INFO};
    ri.renderArea = {{0, 0}, {AROUND_W, AROUND_H}};
    ri.layerCount = 1; ri.colorAttachmentCount = 1; ri.pColorAttachments = &c; ri.pDepthAttachment = &d;
    begin_rendering(cb, ri);
    const VkViewport vp{0, 0, float(AROUND_W), float(AROUND_H), 0, 1};
    vkCmdSetViewport(cb, 0, 1, &vp);
    vkCmdSetScissor(cb, 0, 1, &ri.renderArea);
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe_around);
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, model_layout, 0, 1, &fr->dset, 1, &zero_view);
    const VkDeviceSize zero = 0;
    vkCmdBindVertexBuffers(cb, 0, 1, &fr->vertices.buf, &zero);
    // a car's other parts (cabin, driver, wheels: not marked) would hang in the paint as
    // dark blots: what lies wholly within a car's reach is left out, with the cars
    struct Ball { float at[3], r2; };
    std::vector<Ball> cars;
    auto dist2 = [](const float* a, const float* b) { const float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2]; return x * x + y * y + z * z; };
    for (const SceneInstance& in : scene->instances) {
        if (!in.reflects || !in.opaque_count) continue;
        float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
        for (uint32_t i = in.first_opaque; i < in.first_opaque + in.opaque_count; i++)
            for (int k = 0; k < 3; k++) { lo[k] = std::min(lo[k], scene->opaque[i].pos[k]); hi[k] = std::max(hi[k], scene->opaque[i].pos[k]); }
        const float d2 = dist2(lo, hi);
        cars.push_back({{(lo[0] + hi[0]) * 0.5f, (lo[1] + hi[1]) * 0.5f, (lo[2] + hi[2]) * 0.5f}, d2 * 0.25f * 1.2f});
    }
    // (by depth, so a model is held against the few near it only: every one against every part cost 11 ms on a phone)
    std::sort(cars.begin(), cars.end(), [](const Ball& a, const Ball& b) { return a.at[2] < b.at[2]; });
    float reach = 0;
    for (const Ball& c : cars) reach = std::max(reach, c.r2);
    reach = std::sqrt(reach);
    struct Run { uint32_t vp, first, count; };
    std::vector<Run> left_out;
    for (size_t n = 0; n < scene->instances.size(); n++) {
        const SceneInstance& in = scene->instances[n];
        if (!in.opaque_count || !reflects(scene->viewports[in.viewport])) continue;
        bool out = in.reflects;
        const float* p0 = scene->opaque[in.first_opaque].pos;
        size_t b = size_t(std::lower_bound(cars.begin(), cars.end(), p0[2] - reach, [](const Ball& c, float z) { return c.at[2] < z; }) - cars.begin());
        for (; b < cars.size() && cars[b].at[2] <= p0[2] + reach && !out; b++) {
            out = true;   // (nearly always the first corner says no)
            for (uint32_t i = in.first_opaque; i < in.first_opaque + in.opaque_count && out; i++) out = dist2(scene->opaque[i].pos, cars[b].at) <= cars[b].r2;
        }
        if (out) left_out.push_back({in.viewport, inst_opaque_at[n], in.opaque_count});
    }
    std::sort(left_out.begin(), left_out.end(), [](const Run& a, const Run& b) { return a.first < b.first; });
    int pri = -1;
    for (size_t g = 0, ge; g < scene->viewports.size(); g = ge) {
        const int p = scene->viewports[g].priority;
        for (ge = g; ge < scene->viewports.size() && scene->viewports[ge].priority == p; ge++) {}
        if (p >= 3) continue;   // (the HUD)
        if (pri >= 0 && p != pri) {   // each priority starts with a cleared depth buffer
            VkClearAttachment cl{VK_IMAGE_ASPECT_DEPTH_BIT, 0, {}};
            const VkClearRect rect{ri.renderArea, 0, 1};
            vkCmdClearAttachments(cb, 1, &cl, 1, &rect);
        }
        pri = p;
        // (opaque only: fences and smoke are not worth a second pass here)
        for (size_t vi = g; vi < ge; vi++) {
            const SceneViewport& v = scene->viewports[vi];
            if (!reflects(v) || !v.opaque_count) continue;
            float m[4];
            reflect_view(v, wide, m);
            // (lit the arcade's way, a corner at a time: cheap, and small in the picture)
            const float pc[MODEL_PC_BYTES / 4] = {m[0], m[1], 0.001f, m[2], v.fog[0], v.fog[1], v.fog[2], v.fog_ambient, v.fog_density, v.fog_start, v.ambient, 0,
                                                  v.sun[0], v.sun[1], v.sun[2], v.sun_intensity, 0, 0, 0, 1, 0, m[3], 100, 100};
            vkCmdPushConstants(cb, model_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof pc, pc);
            uint32_t at = v.first_opaque;
            const uint32_t end = v.first_opaque + v.opaque_count;
            for (const Run& o : left_out) {
                if (o.vp != vi || o.first < at) continue;
                if (o.first > at) vkCmdDraw(cb, o.first - at, 1, at, 0);
                at = o.first + o.count;
            }
            if (at < end) vkCmdDraw(cb, end - at, 1, at, 0);
        }
    }
    end_rendering(cb);
    barrier(cb, around.img, COL, RO, VK_IMAGE_ASPECT_COLOR_BIT, ATT, AW, FRAG, VK_ACCESS_SHADER_READ_BIT);
    around_ready = true;
    return true;
}

} // namespace m3
