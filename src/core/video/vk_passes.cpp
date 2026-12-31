// The Vulkan 1.1 path (TECHNICAL 17 "Phase 2: the Vulkan 1.1 path"): GPUs
// without dynamic rendering (the Pixel 3's Adreno 630, Adreno 650-class
// handhelds) get render passes and framebuffers made from the same
// descriptions the 1.3 path gives vkCmdBeginRendering. The drawing code
// calls begin_rendering / end_rendering and pipeline_target only.
// Every render pass keeps each attachment's layout from start to end (its
// initial and final layout are the one given): the barriers round the
// passes do the transitions, as they do with dynamic rendering.
#include "vk_renderer.h"
#include <cstdio>
#include <cstring>

namespace m3 {

namespace {
// up to 2 colour targets, each with a resolve target when multisampled, and a depth target
struct RpKey {
    uint32_t ncol;
    VkFormat fmt[2];
    VkFormat depth_fmt;
    VkSampleCountFlagBits samples;
    uint32_t resolve;
    VkAttachmentLoadOp load[3];   // colour 0, 1, depth
    VkAttachmentStoreOp store[3];
    VkImageLayout layout[3];
    VkImageLayout resolve_layout[2];
};
}

VkRenderPass VkRenderer::render_pass(const void* keyp) {
    const RpKey& k = *static_cast<const RpKey*>(keyp);
    for (auto& e : rp_cache)
        if (e.first.size() == sizeof k && !memcmp(e.first.data(), &k, sizeof k)) return e.second;
    VkAttachmentDescription at[5]{};
    VkAttachmentReference col[2]{}, res[2]{}, dep{};
    uint32_t n = 0;
    for (uint32_t i = 0; i < k.ncol; i++) {
        at[n].format = k.fmt[i]; at[n].samples = k.samples;
        at[n].loadOp = k.load[i]; at[n].storeOp = k.store[i];
        at[n].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE; at[n].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        at[n].initialLayout = at[n].finalLayout = k.layout[i];
        col[i] = {n++, k.layout[i]};
    }
    if (k.resolve)
        for (uint32_t i = 0; i < k.ncol; i++) {
            at[n].format = k.fmt[i]; at[n].samples = VK_SAMPLE_COUNT_1_BIT;
            at[n].loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE; at[n].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            at[n].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE; at[n].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
            at[n].initialLayout = at[n].finalLayout = k.resolve_layout[i];
            res[i] = {n++, k.resolve_layout[i]};
        }
    VkSubpassDescription sp{};
    sp.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sp.colorAttachmentCount = k.ncol; sp.pColorAttachments = col;
    if (k.resolve) sp.pResolveAttachments = res;
    if (k.depth_fmt != VK_FORMAT_UNDEFINED) {
        at[n].format = k.depth_fmt; at[n].samples = k.samples;
        at[n].loadOp = k.load[2]; at[n].storeOp = k.store[2];
        at[n].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE; at[n].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        at[n].initialLayout = at[n].finalLayout = k.layout[2];
        dep = {n++, k.layout[2]};
        sp.pDepthStencilAttachment = &dep;
    }
    VkRenderPassCreateInfo rc{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    rc.attachmentCount = n; rc.pAttachments = at;
    rc.subpassCount = 1; rc.pSubpasses = &sp;
    VkRenderPass rp = VK_NULL_HANDLE;
    if (vkCreateRenderPass(dev, &rc, nullptr, &rp) != VK_SUCCESS) fprintf(stderr, "vulkan: a render pass could not be created\n");
    rp_cache.emplace_back(std::string(reinterpret_cast<const char*>(&k), sizeof k), rp);
    return rp;
}

// a pipeline's target: the 1.3 path chains ri; the 1.1 path names a render
// pass of the same formats and sample count (a multisampled one resolves:
// every multisampled pass of ours does)
void VkRenderer::pipeline_target(VkGraphicsPipelineCreateInfo& gp, const VkPipelineRenderingCreateInfo& ri, VkSampleCountFlagBits s) {
    if (!rp_path) { gp.pNext = &ri; gp.renderPass = VK_NULL_HANDLE; return; }
    RpKey k;
    memset(&k, 0, sizeof k);
    k.ncol = ri.colorAttachmentCount;
    for (uint32_t i = 0; i < k.ncol; i++) {
        k.fmt[i] = ri.pColorAttachmentFormats[i];
        k.load[i] = VK_ATTACHMENT_LOAD_OP_DONT_CARE; k.store[i] = VK_ATTACHMENT_STORE_OP_STORE;
        k.layout[i] = k.resolve_layout[i] = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    }
    k.depth_fmt = ri.depthAttachmentFormat;
    k.load[2] = VK_ATTACHMENT_LOAD_OP_DONT_CARE; k.store[2] = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    k.layout[2] = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    k.samples = s;
    k.resolve = s != VK_SAMPLE_COUNT_1_BIT;
    gp.pNext = nullptr;
    gp.renderPass = render_pass(&k);
    gp.subpass = 0;
}

void VkRenderer::begin_rendering(VkCommandBuffer cb, const VkRenderingInfo& ri) {
    if (!rp_path) { pfn_begin_rendering(cb, &ri); return; }
    RpKey k;
    memset(&k, 0, sizeof k);
    VkImageView views[5];
    VkClearValue clears[5]{};
    uint32_t n = 0;
    k.ncol = ri.colorAttachmentCount;
    k.resolve = k.ncol && ri.pColorAttachments[0].resolveImageView != VK_NULL_HANDLE;
    k.samples = VK_SAMPLE_COUNT_1_BIT;
    for (uint32_t i = 0; i < k.ncol; i++) {
        const VkRenderingAttachmentInfo& a = ri.pColorAttachments[i];
        k.fmt[i] = view_format(a.imageView);
        k.load[i] = a.loadOp; k.store[i] = a.storeOp; k.layout[i] = a.imageLayout;
        k.resolve_layout[i] = k.resolve ? a.resolveImageLayout : VK_IMAGE_LAYOUT_UNDEFINED;
        if (k.resolve || a.imageView == color_ms.view) k.samples = samples;   // only the main pass is multisampled (and what is drawn onto its picture)
        clears[n] = a.clearValue;
        views[n++] = a.imageView;
    }
    if (k.resolve)
        for (uint32_t i = 0; i < k.ncol; i++) views[n++] = ri.pColorAttachments[i].resolveImageView;
    k.depth_fmt = VK_FORMAT_UNDEFINED;
    if (ri.pDepthAttachment && ri.pDepthAttachment->imageView) {
        const VkRenderingAttachmentInfo& d = *ri.pDepthAttachment;
        k.depth_fmt = DEPTH_FMT;
        k.load[2] = d.loadOp; k.store[2] = d.storeOp; k.layout[2] = d.imageLayout;
        if (d.imageView == depth.view || d.imageView == hud_depth.view) k.samples = samples;
        clears[n] = d.clearValue;
        views[n++] = d.imageView;
    }
    VkRenderPass rp = render_pass(&k);
    // the framebuffer: kept until the targets are made again (destroy_targets)
    const uint32_t w = fb_w ? fb_w : ri.renderArea.extent.width, h = fb_h ? fb_h : ri.renderArea.extent.height;
    VkFramebuffer fb = VK_NULL_HANDLE;
    for (auto& f : fb_cache)
        if (f.rp == rp && f.n == n && f.w == w && f.h == h && !memcmp(f.views, views, n * sizeof(VkImageView))) { fb = f.fb; break; }
    if (!fb) {
        VkFramebufferCreateInfo fc{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        fc.renderPass = rp; fc.attachmentCount = n; fc.pAttachments = views;
        fc.width = w; fc.height = h; fc.layers = 1;
        if (vkCreateFramebuffer(dev, &fc, nullptr, &fb) != VK_SUCCESS) fprintf(stderr, "vulkan: a framebuffer could not be created\n");
        Framebuffer f{};
        f.fb = fb; f.rp = rp; f.n = n; f.w = w; f.h = h;
        memcpy(f.views, views, n * sizeof(VkImageView));
        fb_cache.push_back(f);
    }
    VkRenderPassBeginInfo bi{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    bi.renderPass = rp; bi.framebuffer = fb; bi.renderArea = ri.renderArea;
    bi.clearValueCount = n; bi.pClearValues = clears;
    vkCmdBeginRenderPass(cb, &bi, VK_SUBPASS_CONTENTS_INLINE);
}

void VkRenderer::end_rendering(VkCommandBuffer cb) {
    if (rp_path) vkCmdEndRenderPass(cb);
    else pfn_end_rendering(cb);
}

// the format of one of our attachment views (they are few: looked up by view)
VkFormat VkRenderer::view_format(VkImageView v) const {
    if (v == color.view || v == color_ms.view || v == bg_img.view || v == color_3d.view || v == blurred.view || v == hud_ms.view || v == hud_1x.view) return color_fmt();
    if (v == glow.view || v == glow_ms.view) return glow_fmt();
    if (v == around.view) return AROUND_FMT;
    if (v == ao_img[0].view || v == wet_img[0].view) return AO_DIST_FMT;
    if (v == ao_img[1].view || v == ao_img[2].view) return AO_FMT;
    for (VkImageView s : sc_views) if (v == s) return sc_format;
    if (v == hdr_test_view) return VK_FORMAT_A2B10G10R10_UNORM_PACK32;
    return BLOOM_FMT;   // the bloom levels
}

void VkRenderer::destroy_framebuffers() {
    for (auto& f : fb_cache) vkDestroyFramebuffer(dev, f.fb, nullptr);
    fb_cache.clear();
}

void VkRenderer::destroy_render_passes() {
    destroy_framebuffers();
    for (auto& e : rp_cache) vkDestroyRenderPass(dev, e.second, nullptr);
    rp_cache.clear();
}

} // namespace m3
