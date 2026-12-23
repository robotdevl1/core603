// The CRT look (TECHNICAL 5p): scanlines, a tube's colour mask and its curve, over the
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

// the lines asked for where each has 2.5 pixels or more; on fewer they would beat
// against the pixels: a line every 3
int crt_lines(int height, int want) { return height * 2 >= want * 5 ? want : std::max(height / 3, 1); }

CrtLook crt_look(const RenderSettings& s, int height) {
    // gaps in the dark and the bright, the mask and its depth in the dark and the
    // bright, the tube's own lines, its curve across (sides) and down (top, bottom)
    struct Tube { float gap_dark, gap_bright; int mask; float mask_dark, mask_bright; int lines; float curve_x, curve_y; };
    static const Tube tubes[CRT_STYLES] = {
        {0, 0, 0, 0, 0, 384, 0, 0},
        {0.75f, 0.35f, 0, 0, 0, 384, 1, 1},           // scanlines
        {0.75f, 0.35f, 1, 0.3f, 0.15f, 384, 1, 1},    // stripes
        {1.05f, 0.5f, 1, 0.45f, 0.22f, 240, 0, 1},    // after a Trinitron: a fine beam, a strong stripe mask, the glass a cylinder (upright sides)
        {0.7f, 0.25f, 2, 0.35f, 0.18f, 240, 1, 1},    // after a JVC: a softer beam, a slot mask, the glass a sphere
    };
    static const float thick[3] = {0.55f, 1.0f, 1.5f}, bow[3] = {0, 0.5f, 1.0f};
    const Tube& t = tubes[std::clamp(s.crt, 0, CRT_STYLES - 1)];
    const float k = thick[std::clamp(s.crt_gaps, 0, 2)], c = bow[std::clamp(s.crt_curve, 0, 2)];
    CrtLook l;
    // by itself: a low picture's own rows, else the tube's
    const int want = s.crt_count > 0 ? s.crt_count : s.height <= 384 ? s.height : t.lines;
    l.lines = crt_lines(height, want);
    l.rows = l.lines == s.height;
    l.gap_dark = std::min(t.gap_dark * k, 4.0f / 3); l.gap_bright = std::min(t.gap_bright * k, 4.0f / 3);
    l.mask = t.mask; l.mask_dark = t.mask_dark; l.mask_bright = t.mask_bright;
    l.curve_x = 0.045f * c * t.curve_x; l.curve_y = 0.06f * c * t.curve_y;
    return l;
}

// the settings, or the debug switches over them: M3_CRT the style (headless pictures
// have the look only by it), M3_CRT_LINES, M3_CRT_GAPS, M3_CRT_CURVE its rows
RenderSettings VkRenderer::crt_settings() const {
    static const auto env = [](const char* n) { const char* e = getenv(n); return e ? atoi(e) : -1; };
    static const int style = env("M3_CRT"), lines = env("M3_CRT_LINES"), gaps = env("M3_CRT_GAPS"), curve = env("M3_CRT_CURVE");
    RenderSettings s = settings;
    if (style >= 0) s.crt = style;
    if (lines >= 0) s.crt_count = lines;
    if (gaps >= 0) s.crt_gaps = gaps;
    if (curve >= 0) s.crt_curve = curve;
    s.crt = std::clamp(s.crt, 0, CRT_STYLES - 1);
    return s;
}
int VkRenderer::crt_style() const { return crt_settings().crt; }

void VkRenderer::shot_size(int& w, int& h) const {
    static const char* const env = getenv("M3_CRT_SCREEN");
    int sw = 0, sh = 0;
    if (!surface && !hdr_on && crt_style() && env && sscanf(env, "%dx%d", &sw, &sh) == 2 && sw >= 64 && sh >= 48) { w = sw; h = sh; }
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
    int sw = settings.width, sh = settings.height;
    shot_size(sw, sh);
    const uint32_t W = uint32_t(sw), H = uint32_t(sh);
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
