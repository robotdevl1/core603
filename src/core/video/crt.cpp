// The CRT look (TECHNICAL 5p): scanlines, and the tube's colour stripes, over the
// finished picture (crt.frag), in place of present()'s blit or HDR's own pass.
// Our code (MIT).
#include "vk_renderer.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace m3 {

namespace {
const uint32_t crt_frag_spv[] = {
#include "crt.frag.inc"
};
}

// the game's 384 lines where each has 2.5 pixels or more; on fewer they would beat
// against the pixels: a line every 3
int crt_lines(int height) { return height >= 960 ? 384 : std::max(height / 3, 1); }

int VkRenderer::crt_style() const {
    static const char* const env = getenv("M3_CRT");   // debug: the style whatever the settings say, and in headless pictures
    static const int force = env ? std::clamp(atoi(env), 0, 2) : -1;
    return force >= 0 ? force : std::clamp(settings.crt, 0, 2);
}

bool VkRenderer::create_crt(VkFormat target, bool hdr10) {
    if (pipe_crt && crt_pipe_fmt == target && crt_pipe_hdr == hdr10) return true;
    if (pipe_crt) vkDestroyPipeline(dev, pipe_crt, nullptr);
    pipe_crt = VK_NULL_HANDLE;
    if (!create_hdr_set()) return false;
    const VkBool32 on = hdr10;
    const VkSpecializationMapEntry me{0, 0, sizeof on};
    const VkSpecializationInfo si{1, &me, sizeof on, &on};
    pipe_crt = screen_pipeline(crt_frag_spv, sizeof crt_frag_spv, &si, target);
    if (!pipe_crt) fprintf(stderr, "Vulkan: the CRT look's pipeline could not be created\n");
    crt_pipe_fmt = target; crt_pipe_hdr = hdr10;
    return pipe_crt != VK_NULL_HANDLE;
}

// headless (M3_CRT): the picture through the pass, into the read-back buffer
bool VkRenderer::read_back_crt(std::vector<uint32_t>& rgba) {
    const uint32_t W = uint32_t(settings.width), H = uint32_t(settings.height);
    const VkFormat fmt = VK_FORMAT_R8G8B8A8_UNORM;
    if (!create_crt(fmt, false)) return false;
    ensure_buffer(readback, VkDeviceSize(W) * H * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    Image to = make_image(W, H, 1, fmt, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
    hdr_test_view = to.view;
    vkResetFences(dev, 1, &fr->fence);
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkResetCommandBuffer(cmd, 0);
    vkBeginCommandBuffer(cmd, &bi);
    const VkPipelineStageFlags ATT = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    barrier(cmd, to.img, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT, ATT, 0, ATT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
    draw_screen(cmd, to.view, {{0, 0}, {W, H}}, {{0, 0}, {W, H}}, true);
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
    rgba.resize(size_t(W) * H);
    memcpy(rgba.data(), readback.map, rgba.size() * 4);
    destroy_framebuffers();
    hdr_test_view = VK_NULL_HANDLE;
    free_image(to);
    return true;
}

void VkRenderer::destroy_crt() {
    if (pipe_crt) vkDestroyPipeline(dev, pipe_crt, nullptr);
    pipe_crt = VK_NULL_HANDLE;
    crt_pipe_fmt = VK_FORMAT_UNDEFINED;
}

} // namespace m3
