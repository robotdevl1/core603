// HDR output (TECHNICAL 5m): the picture kept in 16-bit floats, with lamps and
// glints past white, and shown on an HDR10 swapchain by one full-screen pass
// (hdr.frag) in place of present()'s blit. Our code (MIT).
#include "vk_renderer.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace m3 {

namespace {
const uint32_t bloom_vert_spv[] = {
#include "bloom.vert.inc"
};
const uint32_t hdr_frag_spv[] = {
#include "hdr.frag.inc"
};
struct ScreenPC { float white, peak, lines, mask, gap_dark, gap_bright, mask_dark, mask_bright, curve_x, curve_y, rows; };   // (from lines on: crt.frag's)
static_assert(sizeof(ScreenPC) <= VkRenderer::SCREEN_PC_BYTES);
}

float half_float(uint16_t h) {
    const int e = (h >> 10) & 31, m = h & 1023;
    const float v = e == 31 ? (m ? 0.0f : 65504.0f) : e ? std::ldexp(float(1024 + m), e - 25) : std::ldexp(float(m), -24);
    return h & 0x8000 ? -v : v;
}

void hdr10_code(const float rgb[3], float white, float out[3]) {
    float c[3];
    for (int i = 0; i < 3; i++) c[i] = std::pow(std::max(rgb[i], 0.0f), 2.2f) * white;
    const float m = std::max({c[0], c[1], c[2]});
    if (m > white) {
        const float room = std::max(hdr_peak(white) - white, 1.0f), k = (white + room * (1.0f - std::exp(-(m - white) / room))) / m;
        for (float& v : c) v *= k;
    }
    static const float M[3][3] = {{0.627404f, 0.329283f, 0.043313f}, {0.069097f, 0.919540f, 0.011362f}, {0.016391f, 0.088013f, 0.895595f}};   // BT.709 -> BT.2020
    for (int i = 0; i < 3; i++) {
        const float y = (M[i][0] * c[0] + M[i][1] * c[1] + M[i][2] * c[2]) / 10000.0f, p = std::pow(y, 0.1593017578125f);   // SMPTE ST 2084
        out[i] = std::pow((0.8359375f + 18.8515625f * p) / (1.0f + 18.6875f * p), 78.84375f);
    }
}

bool VkRenderer::hdr_for(const RenderSettings& s) const {
    static const bool force = getenv("M3_HDR") && atoi(getenv("M3_HDR"));   // debug: the 16-bit picture on any screen (shown held to white)
    return force || (s.hdr && hdr_offered);
}

bool VkRenderer::create_hdr_set() {
    if (!hdr_dpool) {
        VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 2};
        VkDescriptorPoolCreateInfo dp{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        dp.maxSets = 1; dp.poolSizeCount = 1; dp.pPoolSizes = &ps;
        if (vkCreateDescriptorPool(dev, &dp, nullptr, &hdr_dpool) != VK_SUCCESS) return false;
        VkDescriptorSetAllocateInfo da{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        da.descriptorPool = hdr_dpool; da.descriptorSetCount = 1; da.pSetLayouts = &bloom_dsl;
        if (vkAllocateDescriptorSets(dev, &da, &hdr_set) != VK_SUCCESS) { hdr_set = VK_NULL_HANDLE; return false; }
        write_hdr_set();
    }
    return hdr_set != VK_NULL_HANDLE;
}

bool VkRenderer::create_hdr(VkFormat target) {
    if (pipe_hdr && hdr_pipe_fmt == target) return true;
    if (pipe_hdr) vkDestroyPipeline(dev, pipe_hdr, nullptr);
    pipe_hdr = VK_NULL_HANDLE;
    if (!create_hdr_set()) return false;
    pipe_hdr = screen_pipeline(hdr_frag_spv, sizeof hdr_frag_spv, nullptr, target);
    if (!pipe_hdr) fprintf(stderr, "Vulkan: the HDR pipeline could not be created\n");
    hdr_pipe_fmt = target;
    return pipe_hdr != VK_NULL_HANDLE;
}

VkPipeline VkRenderer::screen_pipeline(const uint32_t* frag, size_t frag_bytes, const VkSpecializationInfo* spec, VkFormat target) {
    VkPipeline pipe = VK_NULL_HANDLE;
    auto module = [&](const uint32_t* code, size_t bytes) {
        VkShaderModuleCreateInfo c{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        c.codeSize = bytes; c.pCode = code;
        VkShaderModule m = VK_NULL_HANDLE;
        vkCreateShaderModule(dev, &c, nullptr, &m);
        return m;
    };
    VkShaderModule vs = module(bloom_vert_spv, sizeof bloom_vert_spv), fs = module(frag, frag_bytes);
    VkPipelineShaderStageCreateInfo st[2]{};
    st[0].sType = st[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    st[0].stage = VK_SHADER_STAGE_VERTEX_BIT; st[0].module = vs; st[0].pName = "main";
    st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT; st[1].module = fs; st[1].pName = "main"; st[1].pSpecializationInfo = spec;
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
    VkPipelineColorBlendStateCreateInfo cbs{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    cbs.attachmentCount = 1; cbs.pAttachments = &cb;
    VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dys{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dys.dynamicStateCount = 2; dys.pDynamicStates = dyn;
    VkPipelineRenderingCreateInfo ri{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    ri.colorAttachmentCount = 1; ri.pColorAttachmentFormats = &target;
    VkGraphicsPipelineCreateInfo gp{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    pipeline_target(gp, ri, VK_SAMPLE_COUNT_1_BIT);
    gp.stageCount = 2; gp.pStages = st;
    gp.pVertexInputState = &vi; gp.pInputAssemblyState = &ia; gp.pViewportState = &vp;
    gp.pRasterizationState = &rs; gp.pMultisampleState = &ms; gp.pDepthStencilState = &ds;
    gp.pColorBlendState = &cbs; gp.pDynamicState = &dys;
    gp.layout = bloom_layout;
    const bool ok = vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &gp, nullptr, &pipe) == VK_SUCCESS;
    vkDestroyShaderModule(dev, vs, nullptr);
    vkDestroyShaderModule(dev, fs, nullptr);
    return ok ? pipe : VK_NULL_HANDLE;
}

void VkRenderer::write_hdr_set() {
    const VkDescriptorImageInfo ii{sampler_linear, color.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet w[2]{};
    for (uint32_t i = 0; i < 2; i++) {   // (binding 1, bloom's glow: not read)
        w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w[i].dstSet = hdr_set; w[i].dstBinding = i; w[i].descriptorCount = 1;
        w[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; w[i].pImageInfo = &ii;
    }
    vkUpdateDescriptorSets(dev, 2, w, 0, nullptr);
}

void VkRenderer::draw_screen(VkCommandBuffer cb, VkImageView to, const VkRect2D& whole, const VkRect2D& box, bool crt) {
    const VkImageLayout SRC = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, READ = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    const VkPipelineStageFlags TR = VK_PIPELINE_STAGE_TRANSFER_BIT, FRAG = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    barrier(cb, color.img, SRC, READ, VK_IMAGE_ASPECT_COLOR_BIT, TR, 0, FRAG, VK_ACCESS_SHADER_READ_BIT);
    VkRenderingAttachmentInfo a{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    a.imageView = to; a.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    a.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR; a.storeOp = VK_ATTACHMENT_STORE_OP_STORE;   // (PQ's 0 is black: the bars)
    a.clearValue.color = {{0, 0, 0, 1}};
    VkRenderingInfo ri{VK_STRUCTURE_TYPE_RENDERING_INFO};
    ri.renderArea = whole;
    ri.layerCount = 1; ri.colorAttachmentCount = 1; ri.pColorAttachments = &a;
    begin_rendering(cb, ri);
    const VkViewport vp{float(box.offset.x), float(box.offset.y), float(box.extent.width), float(box.extent.height), 0, 1};
    vkCmdSetViewport(cb, 0, 1, &vp);
    vkCmdSetScissor(cb, 0, 1, &box);
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, crt ? pipe_crt : pipe_hdr);
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, bloom_layout, 0, 1, &hdr_set, 0, nullptr);
    const float white = float(settings.hdr_white);
    const CrtLook l = crt ? crt_look(crt_settings(), int(box.extent.height)) : CrtLook{};
    const ScreenPC pc{white, hdr_peak(white), float(l.lines), float(l.mask), l.gap_dark, l.gap_bright, l.mask_dark, l.mask_bright, l.curve_x, l.curve_y, l.rows ? 1.0f : 0.0f};
    vkCmdPushConstants(cb, bloom_layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof pc, &pc);
    vkCmdDraw(cb, 3, 1, 0, 0);
    end_rendering(cb);
    barrier(cb, color.img, READ, SRC, VK_IMAGE_ASPECT_COLOR_BIT, FRAG, 0, TR, VK_ACCESS_TRANSFER_READ_BIT);   // (read_back)
}

void VkRenderer::send_hdr_metadata() {
    hdr_white_sent = float(settings.hdr_white);
    if (!hdr_metadata || !swapchain) return;
    VkHdrMetadataEXT m{VK_STRUCTURE_TYPE_HDR_METADATA_EXT};
    m.displayPrimaryRed = {0.640f, 0.330f}; m.displayPrimaryGreen = {0.300f, 0.600f}; m.displayPrimaryBlue = {0.150f, 0.060f};   // the game's colours: BT.709
    m.whitePoint = {0.3127f, 0.3290f};
    m.maxLuminance = hdr_peak(hdr_white_sent); m.minLuminance = 0.0f;
    m.maxContentLightLevel = hdr_peak(hdr_white_sent); m.maxFrameAverageLightLevel = hdr_white_sent;
    vkSetHdrMetadataEXT(dev, 1, &swapchain, &m);
}

// debug (M3_HDR_CHECK=1, headless with M3_HDR=1): how much of the picture is past
// white, and the pass drawn into a 10-bit image against the same sum done here
void VkRenderer::check_hdr(const std::vector<uint16_t>& h) {
    const uint32_t W = uint32_t(settings.width), H = uint32_t(settings.height);
    size_t past = 0, far = 0;
    float most = 0;
    for (size_t i = 0; i < h.size(); i += 4) {
        const float m = std::max({half_float(h[i]), half_float(h[i + 1]), half_float(h[i + 2])});
        past += m > 1.004f; far += m > 1.3f; most = std::max(most, m);
    }
    fprintf(stderr, "HDR: past white %.2f%% of the picture, past 1.3 times %.2f%%, the most %.2f\n", 100.0 * double(past) / (double(W) * H), 100.0 * double(far) / (double(W) * H), double(most));
    const VkFormat fmt = VK_FORMAT_A2B10G10R10_UNORM_PACK32;
    if (!create_hdr(fmt)) return;
    Image to = make_image(W, H, 1, fmt, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
    hdr_test_view = to.view;
    vkResetFences(dev, 1, &fr->fence);
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkResetCommandBuffer(cmd, 0);
    vkBeginCommandBuffer(cmd, &bi);
    const VkPipelineStageFlags ATT = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    barrier(cmd, to.img, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT, ATT, 0, ATT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
    draw_screen(cmd, to.view, {{0, 0}, {W, H}}, {{0, 0}, {W, H}}, false);
    barrier(cmd, to.img, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT, ATT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT);
    VkBufferImageCopy c{};
    c.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    c.imageExtent = {W, H, 1};
    vkCmdCopyImageToBuffer(cmd, to.img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback.buf, 1, &c);
    vkEndCommandBuffer(cmd);
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.commandBufferCount = 1; si.pCommandBuffers = &cmd;
    vkQueueSubmit(queue, 1, &si, fr->fence);
    vkWaitForFences(dev, 1, &fr->fence, VK_TRUE, UINT64_MAX);
    const uint32_t* px = static_cast<const uint32_t*>(readback.map);
    int worst = 0;
    uint32_t top = 0;
    for (size_t i = 0; i < size_t(W) * H; i++) {
        const float in[3] = {half_float(h[4 * i]), half_float(h[4 * i + 1]), half_float(h[4 * i + 2])};
        float want[3];
        hdr10_code(in, float(settings.hdr_white), want);
        for (int k = 0; k < 3; k++) {
            const uint32_t got = px[i] >> (10 * k) & 1023u;
            worst = std::max(worst, std::abs(int(got) - int(std::lround(want[k] * 1023.0f))));
            top = std::max(top, got);
        }
    }
    fprintf(stderr, "HDR: the pass against the sum on the CPU: %d codes of 1023 apart at most; the highest code %u\n", worst, top);
    destroy_framebuffers();
    hdr_test_view = VK_NULL_HANDLE;
    free_image(to);
}

void VkRenderer::destroy_hdr() {
    if (pipe_hdr) vkDestroyPipeline(dev, pipe_hdr, nullptr);
    if (hdr_dpool) vkDestroyDescriptorPool(dev, hdr_dpool, nullptr);
    pipe_hdr = VK_NULL_HANDLE; hdr_dpool = VK_NULL_HANDLE; hdr_set = VK_NULL_HANDLE;
    hdr_pipe_fmt = VK_FORMAT_UNDEFINED;
}

} // namespace m3
