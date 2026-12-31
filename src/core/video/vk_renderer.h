// Our Vulkan renderer: draws the Real3D scene (scene.h) between the tile
// generator's layers into an offscreen picture of any size, widescreen
// included; reads it back (headless) or shows it on an SDL3 window's
// swapchain. TECHNICAL.md 8.
#pragma once
// every vk* call through pointers volk loads at init() (none linked: a
// custom driver can be used, TECHNICAL 17 "Vulkan through loaded pointers")
#include <volk.h>
#include <cstdint>
#include <string>
#include <vector>
#include <functional>
#include <memory>
#include "wide_layout.h"

namespace m3 {
struct Scene;
struct SceneVertex;
struct SceneWater;
struct SceneWet;
struct Real3D;

// the front end's 2D (src/ui/): pixel positions, y down
struct UiVertex {
    float x, y, u, v;       // mode 0: atlas UV; mode 1: position from the shape's centre; mode 2: 0..1 on screen
    uint32_t color;         // RGBA8 (R in the low byte), interpolated
    float hw, hh, radius, feather; // mode 1: half size, corner radius, edge softness (px)
    float border;           // mode 1: > 0 draws an outline this thick
    uint32_t mode;          // 0 texture, 1 rounded rectangle, 2 the background, 4 the title picture over moving water (u, v: 0..1 on screen; border: its layers)
};
struct UiFrame {
    std::vector<UiVertex> verts; // triangles
    float time = 0;
    float background = 0;        // > 0: the animated background under everything, this opaque
    float game_desat = 0;        // the game's picture this much towards grey (0..1: the pause menu)
    // mode 4's water (ui/arcade_look.h TitleWater, colours 0..1; the fourth:
    // horizon, tiles, squash, motion); light: the pattern's place and size in the
    // atlas, texels; ripple, sway: each layer's, picture heights
    struct Water { float top[4] = {}, deep[4] = {}, shaft[4] = {}, line[4] = {}, light[4] = {}, ripple[4] = {}, sway[4] = {}; } water;
    float width = 0, height = 0; // the menus' own size (their pixels mapped onto the picture); 0: the picture's
};

struct RenderSettings {
    int width = 992, height = 768;   // output picture
    bool widescreen = false;          // full-screen viewports fill the output's width
    float max_aspect = 0;             // widescreen: the picture no wider than this (16/9 ...), bars beyond; 0 the window's
    bool game_layout = true;          // widescreen: the game's own layout (set_layout) used
    int lighting = 1;                 // 0 the arcade's (per vertex, as MAME), 1 enhanced (per pixel, specular)
    int texture_filter = 1;           // 0 the arcade's bilinear, 1 smooth (the pixel's footprint: less shimmer), 2 sharp (smooth, and close textures bicubic)
    int msaa = 4;                     // anti-aliasing samples: 1 (off), 2, 4, 8 (as the GPU allows)
    bool bloom = true;                // a glow round the brightest things: lamps, flames, glints (TECHNICAL 5d "Bloom")
    float bloom_strength = 1.0f;      // how much of the glow is added
    float scale_3d = 1.0f;            // the 3D drawn at this many times the output's size each way (0.25..2), the HUD and the menus at the output's (TECHNICAL 5i)
    int ao = 0;                       // ambient occlusion: 0 off, 1 low, 2 medium, 3 high (TECHNICAL 5j)
    int motion_blur = 0;              // the world smeared along its motion: 0 off, 1 half a picture long, 2 a whole one (TECHNICAL 5t); needs Scene::motion
    bool hdr = false;                 // HDR10 output where the window's screen offers it (VkRenderer::hdr_offered; TECHNICAL 5m)
    int hdr_white = 200;              // its brightness for the HUD's white, nits
    int crt = 0;                      // the CRT look on the window: 0 off, 1 scanlines, 2 colour stripes too, 3 a Trinitron's, 4 a JVC's (CRT_STYLES; TECHNICAL 5p)
    int crt_count = 0;                // its lines down the picture; 0: a low picture's rows, else the tube's
    int crt_gaps = 1;                 // the gaps between them: 0 thin, 1 normal, 2 thick
    int crt_curve = 0;                // the glass: 0 flat, 1 slightly curved, 2 curved
    float zoom = 1.0f;                // < 1: the arcade picture smaller in the output, full-screen
                                      // viewports filling all of it (captures: the whole logo)
};

// HDR10's code (0..1, BT.2020) for a picture's colour (gamma 2.2, 1 the HUD's white):
// hdr.frag's sum, for tests and M3_HDR_CHECK
constexpr float hdr_peak(float white) { return white > 500.0f ? 2.0f * white : 1000.0f; }   // nits: light past white goes no further
float half_float(uint16_t h);
void hdr10_code(const float rgb[3], float white, float out[3]);
// the CRT look's numbers for crt.frag (crt.cpp), shown this many pixels high
constexpr int CRT_STYLES = 5;
struct SceneViewport;
struct CrtLook { int lines = 0, mask = 0; bool rows = false; float gap_dark = 0, gap_bright = 0, mask_dark = 0, mask_bright = 0, curve_x = 0, curve_y = 0; };
int crt_lines(int height, int want = 384);
CrtLook crt_look(const RenderSettings& s, int height);

class VkRenderer {
public:
    static constexpr uint32_t SCREEN_PC_BYTES = 64;   // push constants of the passes on bloom's layout
    // instance_exts: extra instance extensions (from SDL for a window)
    bool init(const std::vector<const char*>& instance_exts, std::string& err);
    // before init(): where Vulkan comes from (a custom driver's vkGetInstanceProcAddr);
    // nullptr or never called: the system's loader, opened by volk
    static void use_loader(PFN_vkGetInstanceProcAddr gipa);
    // a window: the surface is made by the caller (SDL) from the instance
    bool attach_surface(VkSurfaceKHR surface, int width, int height, std::string& err);
    // the window's surface was lost (Android destroys the app's window when it is left):
    // present() asks for a new one with this (nullptr while there is no window: tried
    // again at the next present)
    std::function<VkSurfaceKHR()> remake_surface;
    void resize_swapchain(int width, int height);
    void shutdown();
    VkInstance instance() const { return inst; }

    void set_output(const RenderSettings& s);
    const RenderSettings& output() const { return settings; }
    bool motion_blur() const { return mblur_level > 0; }   // on (the setting, as far as the GPU can): it needs Scene::motion (scene_between)
    int width_3d() const { return w3; }     // the 3D's own size (scale_3d, as far as the GPU allows)
    int height_3d() const { return h3; }
    void shot_size(int& w, int& h) const;   // debug: read_back's size with the CRT look and M3_CRT_SCREEN=WxH (else as given)
    // the game's widescreen layout (wide_layout.h), used while game_layout is on; null: plain widescreen
    void set_layout(std::unique_ptr<WideLayout> l) { layout = std::move(l); }
    // the 2D layers' width for this output (496: 4:3; wider for widescreen)
    int layer_width() const;
    // the 4:3 area the arcade picture (its 496x384 layers' middle) fills in
    // the output, in output pixels (our course select draws at the game's
    // pixels there: TECHNICAL 15 "Our course select in the window")
    void game_area(float& x, float& y, float& w, float& h) const { game_area(float(settings.width), float(settings.height), x, y, w, h); }

    // the 2D layers below and above the 3D: RGBA8 (0xAABBGGRR), layer_w x 384;
    // layer_w > 496 for widescreen (centred, the extra on both sides)
    // moving_rows (384 bytes, optional): lines of the above layers that
    // scroll across (TileGen::draw), kept out of the HUD spread
    // overlay: our own HUD (SB's bowling) over the above layer, spread
    // by the same rules but never with the game's banner rows (TECHNICAL 11)
    void set_layers(const uint32_t* below, const uint32_t* above, int layer_w, const uint8_t* moving_rows = nullptr,
                    const uint32_t* overlay = nullptr);
    // two frames in work (TECHNICAL 5l): wait until the next picture can be made, so
    // that what it shows is chosen after the wait; draw() waits itself if not called
    void wait_ready();
    // draw one frame; textures are updated from r's dirty cells.
    // scene/r null: no game picture (the menu); ui: drawn over everything
    void draw(const Scene* scene, Real3D* r, const UiFrame* ui);
    void draw(const Scene& scene, Real3D& r) { draw(&scene, &r, nullptr); }
    // the same with the texture sheets given apart (a copy the game thread
    // made): uploaded when tex_changed or not yet sent
    void draw(const Scene* scene, const uint16_t* sheet0, const uint16_t* sheet1, bool tex_changed, const UiFrame* ui);
    // the dome (stage 9): a second game's texture sheets, pages 2-3 (scene tex0 page bits 20-21)
    const uint16_t* graft_sheet[2] = {nullptr, nullptr};
    bool graft_dirty = false;
    // the UI's texture: RGBA8, w ATLAS_W or ATLAS_W_MAX (the image made again when it
    // changes), up to ATLAS_H lines, uploaded with the next draw
    static constexpr int ATLAS_W = 2048, ATLAS_W_MAX = 4096, ATLAS_H = 4096;
    void set_ui_atlas(const uint32_t* rgba, int w, int h);
    // the split title picture (UiVertex mode 4): layers pictures w x h, front
    // to back, one after the other; a texture of its own, uploaded with the next draw
    void set_ui_title(std::vector<uint32_t> rgba, int w, int h, int layers);
    // after draw(): copy the picture to rgba (width*height)
    void read_back(std::vector<uint32_t>& rgba);
    // after draw(): show it on the window (letterboxed to the swapchain)
    void present();
    bool hdr_offered = false;     // the window's surface takes HDR10 (asked with each swapchain)
    bool hdr_now() const { return sc_hdr; }   // the window shows HDR10
    bool hdr_rows() const { return hdr_offered || hdr_on; }   // the menu's rows of it shown (M3_HDR=1: to test them)
    std::string device_name;
    uint32_t vendor_id = 0;       // the GPU's PCI vendor (0x5143 Qualcomm: Android's custom drivers, TECHNICAL 17)
    std::string driver_info;      // the driver's name and version as it gives them (VkPhysicalDeviceDriverProperties), or its version number
    bool vulkan11() const { return rp_path; }
    // M3_LOG_GPU_TIME: the GPU's mean time on draw()'s work since the last call (0: not measured); restarts the mean
    double gpu_draw_mean() { double m = gt.gpu_draws ? gt.gpu_draw / double(gt.gpu_draws) : 0; gt.gpu_draw = 0; gt.gpu_draws = 0; for (double& p : gt.gpu_pass) p = 0; return m; }
    // the same mean by pass: a new pass gets its mark in GpuMark. gpu_pass_mean
    // before gpu_draw_mean, which restarts both
    enum GpuMark { GT_START, GT_UPLOADS, GT_RAYS, GT_SHADOW, GT_OPAQUE, GT_AO, GT_3D, GT_MBLUR, GT_BLOOM, GT_SCALE, GT_END, GT_MARKS };
    static constexpr const char* GPU_PASS[GT_MARKS - 1] = {"uploads", "rays' structure", "car shadows' map", "opaque", "ambient occlusion", "rest of the 3D", "motion blur", "bloom", "3D to full size", "HUD and menus"};
    double gpu_pass_mean(int pass) const { return gt.gpu_draws ? gt.gpu_pass[pass] / double(gt.gpu_draws) : 0; }
    double cpu_ms = 0;   // the last draw()'s own time on the CPU, the wait for the frame before left out (M3_DRAW_REPEAT)   // drawing with render passes (TECHNICAL 17)

private:
    void game_area(float W, float H, float& x, float& y, float& w, float& h) const;   // in a picture of W x H
    struct Image { VkImage img = VK_NULL_HANDLE; VkDeviceMemory mem = VK_NULL_HANDLE; VkImageView view = VK_NULL_HANDLE; };
    struct Buffer { VkBuffer buf = VK_NULL_HANDLE; VkDeviceMemory mem = VK_NULL_HANDLE; void* map = nullptr; VkDeviceSize size = 0; };

    bool create_device(std::string& err);
    bool create_pipelines(std::string& err);
    int filter_now() const;     // the texture filter drawn with (settings or M3_TEX_FILTER)
    int pipe_filter = -1;       // the filter the model pipelines were made for (model.frag's FILTER)
    void create_targets();
    void destroy_targets();
    uint32_t mem_type(uint32_t bits, VkMemoryPropertyFlags props);
    Image make_image(uint32_t w, uint32_t h, uint32_t layers, VkFormat fmt, VkImageUsageFlags usage, VkImageAspectFlags aspect,
                     VkSampleCountFlagBits samples = VK_SAMPLE_COUNT_1_BIT);
    void free_image(Image& i);
    enum class Mem { HOST, GPU_WRITTEN, GPU };   // the CPU's; the GPU's own and written by the CPU (where there is such memory); the GPU's alone (map: null)
    Buffer make_buffer(VkDeviceSize size, VkBufferUsageFlags usage, Mem where = Mem::HOST);
    void free_buffer(Buffer& b);
    void ensure_buffer(Buffer& b, VkDeviceSize size, VkBufferUsageFlags usage, Mem where = Mem::HOST);
    void barrier(VkCommandBuffer cb, VkImage img, VkImageLayout from, VkImageLayout to, VkImageAspectFlags aspect,
                 VkPipelineStageFlags src, VkAccessFlags srca, VkPipelineStageFlags dst, VkAccessFlags dsta, uint32_t layers = 1);
    void create_swapchain(int w, int h);
    void destroy_swapchain();
    void destroy_sc_views();
    // Vulkan 1.1 (vk_passes.cpp; TECHNICAL 17): render passes in place of
    // dynamic rendering. rp_path: a GPU without 1.3, or M3_VK11=1 (testing)
    bool rp_path = false;
    bool want_swapchain = false;   // the instance has VK_KHR_surface (a window), not headless
    PFN_vkCmdBeginRendering pfn_begin_rendering = nullptr;
    PFN_vkCmdEndRendering pfn_end_rendering = nullptr;
    void begin_rendering(VkCommandBuffer cb, const VkRenderingInfo& ri);
    void end_rendering(VkCommandBuffer cb);
    void pipeline_target(VkGraphicsPipelineCreateInfo& gp, const VkPipelineRenderingCreateInfo& ri, VkSampleCountFlagBits s);
    VkRenderPass render_pass(const void* key);
    VkFormat view_format(VkImageView v) const;
    void destroy_framebuffers();
    void destroy_render_passes();
    struct Framebuffer { VkFramebuffer fb; VkRenderPass rp; uint32_t n, w, h; VkImageView views[5]; };
    std::vector<std::pair<std::string, VkRenderPass>> rp_cache;
    std::vector<Framebuffer> fb_cache;

    VkInstance inst = VK_NULL_HANDLE;
    VkPhysicalDevice phys = VK_NULL_HANDLE;
    VkDevice dev = VK_NULL_HANDLE;
    VkQueue queue = VK_NULL_HANDLE;
    uint32_t qfamily = 0;
    VkCommandPool pool = VK_NULL_HANDLE;
    // Two frames in work (TECHNICAL 5l): what the CPU writes for a picture while the
    // GPU may still read the one before's, and what tells that a picture is done. The
    // targets and textures are one of each: the GPU writes them, in order.
    static constexpr int MAX_FRAMES = 2;
    struct Frame {
        VkCommandBuffer cmd = VK_NULL_HANDLE, cmd_blit = VK_NULL_HANDLE;   // draw()'s, present()'s
        VkFence fence = VK_NULL_HANDLE, fence_blit = VK_NULL_HANDLE;
        bool pending = false, blit_pending = false;     // submitted, not yet waited for
        VkSemaphore sem_acquire = VK_NULL_HANDLE;       // free again once fence_blit is waited
        Buffer staging, vertices, ui_vertices;
        Buffer lights;                                  // point lights (flame light, TECHNICAL 5d), binding 2
        Buffer views;                                   // ViewData, binding 3
        Buffer water_data;                              // water.frag's numbers
        VkDescriptorSet dset = VK_NULL_HANDLE, water_dset = VK_NULL_HANDLE;   // (they name the buffers above)
        bool draw_q = false, blit_q = false;            // M3_LOG_GPU_TIME: queries written, not yet read
        double t_begin = 0;                             // the same: when its picture was begun
    } frames[MAX_FRAMES];
    int frames_used = MAX_FRAMES;           // M3_FRAMES_IN_WORK=1: one, as before 5l
    int frame_at = 0;
    Frame* fr = &frames[0];                 // the one being made, or the last made
    VkCommandBuffer cmd = VK_NULL_HANDLE;   // fr->cmd
    bool frame_ready = false;               // fr is waited for and not yet drawn
    void wait_frame(Frame& f);
    void wait_all();                        // nothing in work: before a shared image is freed or a set rewritten
    // M3_LOG_GPU_TIME=1 (TECHNICAL 17 "Phase 5c"): where a picture's time goes,
    // a line every 5 s: the GPU's own time by timestamps, the CPU's waits
    struct GpuTiming {
        bool on = false;
        VkQueryPool pool = VK_NULL_HANDLE;
        double period_ns = 1;
        double t_start = -1, wait_draw = 0, record = 0, wait_present = 0, acquire = 0, present_call = 0, gpu_draw = 0, gpu_blit = 0, delay = 0;
        double gpu_pass[GT_MARKS - 1] = {};    // draw()'s, between its marks
        uint64_t draws = 0, presents = 0, sheet_uploads = 0, gpu_draws = 0, gpu_blits = 0, delays = 0;
    } gt;
    void gt_mark(GpuMark m);    // in draw(), each once and in order
    static constexpr uint32_t GT_QUERIES = GT_MARKS + 2;   // a frame's: draw()'s, then the blit's two
    uint32_t gt_first(const Frame& f) const { return uint32_t(&f - frames) * GT_QUERIES; }
    void gt_collect(Frame& f);  // after its fences: the finished submits' timestamps
    void gt_report();

    RenderSettings settings;
    Image color, depth;
    Image color_ms;                // msaa > 1: the multisampled picture, resolved into color
    VkSampleCountFlagBits samples = VK_SAMPLE_COUNT_1_BIT;
    VkSampleCountFlagBits samples_for(int want, bool hdr) const;
    void destroy_pass_pipelines();
    // bloom (TECHNICAL 5d "Bloom"; bloom.cpp): with it on, the frame is drawn
    // in two passes: A the background layer and the 3D with a glow mask (a
    // second colour target), the chain below, then B the glow added, the HUD
    // layer and the UI. Off: one pass, as before (the pipelines above).
    static constexpr VkFormat BLOOM_FMT = VK_FORMAT_R16G16B16A16_SFLOAT;
    VkFormat glow_fmt() const { return wet_made ? VK_FORMAT_R8G8B8A8_UNORM : ao_level ? VK_FORMAT_R8G8_UNORM : VK_FORMAT_R8_UNORM; }   // g: ambient occlusion's mask; b: the wet ground
    static constexpr int BLOOM_LEVELS = 5;   // a quarter of the size, then 4 times halved
    Image glow, glow_ms;           // the glow mask (glow_ms when msaa > 1, resolved into glow)
    Image bloom_lv[BLOOM_LEVELS];
    int bloom_w[BLOOM_LEVELS] = {}, bloom_h[BLOOM_LEVELS] = {};
    VkPipeline pipe_opaque_g = VK_NULL_HANDLE, pipe_alpha_g = VK_NULL_HANDLE, pipe_alpha_z_g = VK_NULL_HANDLE, pipe_layer_g = VK_NULL_HANDLE;   // pass A: 2 targets
    VkPipeline pipe_layer_1x = VK_NULL_HANDLE, pipe_ui_1x = VK_NULL_HANDLE;   // pass B: 1 sample, no depth
    VkPipeline pipe_bloom = VK_NULL_HANDLE, pipe_bloom_add = VK_NULL_HANDLE, pipe_bloom_comp = VK_NULL_HANDLE;
    VkDescriptorSetLayout bloom_dsl = VK_NULL_HANDLE;
    VkDescriptorPool bloom_dpool = VK_NULL_HANDLE;
    VkPipelineLayout bloom_layout = VK_NULL_HANDLE;
    VkDescriptorSet bloom_prefilter = VK_NULL_HANDLE;           // reads color and glow
    VkDescriptorSet bloom_read[BLOOM_LEVELS] = {};              // reads level i
    bool create_bloom_pipelines(std::string& err);              // with the pass pipelines (the sample count)
    void create_bloom_targets();                                // with create_targets (the size)
    void destroy_bloom_targets();
    void destroy_bloom();                                       // shutdown
    void draw_bloom(VkCommandBuffer cb);                        // the chain, between passes A and B
    // ambient occlusion (TECHNICAL 5j; ao.cpp): drawn at "opaque done"
    static constexpr VkFormat AO_DIST_FMT = VK_FORMAT_R32_SFLOAT, AO_FMT = VK_FORMAT_R16G16_SFLOAT;
    static constexpr float AO_RADIUS = 2.5f, AO_POWER = 2.0f;   // units of the game's world; > 1: darker
    int ao_level = 0;              // the level the targets and pipelines are made for
    int ao_for(const RenderSettings& s, VkSampleCountFlagBits smp) const;
    int ao_w = 0, ao_h = 0;
    Image ao_img[3];               // the distance, the occlusion, the same smoothed
    VkDescriptorSetLayout ao_dsl = VK_NULL_HANDLE;
    VkDescriptorPool ao_dpool = VK_NULL_HANDLE;
    VkDescriptorSet ao_dset = VK_NULL_HANDLE;
    VkPipelineLayout ao_layout = VK_NULL_HANDLE;
    VkPipeline pipe_ao[4] = {};
    // the viewport it is worked out for: its place (3D pixels), its projection
    // (as model.vert's: scale, shift) and what of the picture it covers
    struct AoView { float x, y, w, h, sx, sy, ox, oy, near_z; VkRect2D clip; };
    bool create_ao_pipelines(std::string& err);
    void create_ao_targets();
    void destroy_ao_targets();
    void destroy_ao();                                          // shutdown
    void draw_ao(VkCommandBuffer cb, const AoView& v, VkImageView onto);
    // the wet road (TECHNICAL 5u; wet.cpp): drawn at "opaque done", made with the first scene that has Scene::wet
    bool wet_made = false, wet_tried = false;
    Image wet_img[3];              // the distance; what the ground mirrors, half the size; the same smoothed
    VkDescriptorSetLayout wet_dsl = VK_NULL_HANDLE;
    VkDescriptorPool wet_dpool = VK_NULL_HANDLE;
    VkDescriptorSet wet_dset = VK_NULL_HANDLE;
    VkPipelineLayout wet_layout = VK_NULL_HANDLE;
    VkPipeline pipe_wet[4] = {};
    bool create_wet_pipelines(std::string& err);
    void create_wet_targets();
    void destroy_wet_targets();
    void destroy_wet();                                         // shutdown
    bool depth_reader(bool& made, bool& tried, const char* what);   // an effect that reads the depth, on demand: targets and pipelines again (false: the GPU cannot)
    void draw_wet(VkCommandBuffer cb, const AoView& v, const SceneWet& s, float unit, VkImageView onto);
    // motion blur (TECHNICAL 5t; mblur.cpp): color_3d into blurred, between the 3D and bloom
    static constexpr VkFormat MBLUR_FMT = VK_FORMAT_R16G16B16A16_SFLOAT;
    uint32_t mblur_glass_at = 0;   // where in the vertices the movers' translucent polygons are
    int mblur_level = 0;           // the level the targets and pipelines are made for
    int mblur_for(const RenderSettings& s, VkSampleCountFlagBits smp) const;
    Image mblur_ways, mblur_tiles[2], blurred;
    VkDescriptorSetLayout mblur_dsl = VK_NULL_HANDLE;
    VkDescriptorPool mblur_dpool = VK_NULL_HANDLE;
    VkDescriptorSet mblur_dset = VK_NULL_HANDLE;
    VkPipelineLayout mblur_layout = VK_NULL_HANDLE;
    VkPipeline pipe_mblur[5] = {};
    bool create_mblur_pipelines(std::string& err);
    void create_mblur_targets();
    void destroy_mblur_targets();
    void destroy_mblur();                                       // shutdown
    void draw_mblur(VkCommandBuffer cb, const Scene& scene, const std::vector<AoView>& views, const AoView* camera);
    // live shadows (TECHNICAL 5k; shadow.cpp): the casters' depth from the sun, read by model.frag
    int shadow_level = 0;          // the map and the pipelines are made for (Scene::shadow's, the last asked for)
    uint32_t shadow_size = 0;
    bool shadow_ready = false;     // the map is readable
    Image shadow_map;
    VkPipelineLayout shadow_layout = VK_NULL_HANDLE;
    VkPipeline pipe_shadow = VK_NULL_HANDLE;
    struct ShadowView { float m[3][4]; float sun[3]; float span, strength, contact, range, unit, bias; bool self_lit; uint32_t cells[128]; uint32_t feet_count; float feet[10][4][4]; };   // m: view space -> the map's x, y (0..1), depth (0..1 over span units); cells: 64 x 64 bits, where on the map a caster may be within the filter's reach
    // reflections in the cars' paint and glass (TECHNICAL 5s; reflect.cpp): the surroundings, small, without the cars
    bool reflect_made = false;    // the picture and the pipelines are made for them (from the first scene that asks; kept)
    static constexpr VkFormat AROUND_FMT = VK_FORMAT_R8G8B8A8_UNORM;
    Image around, around_depth;
    bool around_ready = false;
    VkPipeline pipe_around = VK_NULL_HANDLE;
    static bool reflects(const SceneViewport& v);   // the world's viewports
    void create_reflect();
    void reflect_view(const SceneViewport& v, float wide, float out[4]) const;
    bool draw_reflect(VkCommandBuffer cb, const Scene* scene, float wide, uint32_t zero_view);
    // the same by ray queries, a prototype (rays.cpp; M3_RAYS=1): the coat pipelines get the shader that asks
    bool rays = false;
    VkDeviceSize ray_scratch_align = 1;
    struct RayFrame {
        Buffer verts, inst, blas_mem, blas_scratch, tlas_mem, tlas_scratch;
        VkAccelerationStructureKHR blas = VK_NULL_HANDLE, tlas = VK_NULL_HANDLE;
        VkDescriptorSet dset = VK_NULL_HANDLE;
    } ray_frames[MAX_FRAMES];
    std::vector<SceneVertex> ray_tris[2];
    VkDescriptorSetLayout ray_dsl = VK_NULL_HANDLE;
    VkDescriptorPool ray_dpool = VK_NULL_HANDLE;
    bool rays_supported(const std::vector<VkExtensionProperties>& have, uint32_t api, std::vector<const char*>& want) const;
    VkDeviceAddress address(const Buffer& b) const;
    void create_ray_sets();
    void build_rays(VkCommandBuffer cb, const Scene& scene);
    void destroy_rays();
    void create_shadow_map();
    bool create_shadow_pipeline(std::string& err);
    void destroy_shadow();                                      // shutdown
    bool fit_shadow(const Scene& scene, ShadowView& out) const;
    void draw_shadow_map(VkCommandBuffer cb, const Scene& scene, const ShadowView* fit);
    // the 3D's own resolution (TECHNICAL 5i; scale.cpp): color_ms, depth, the
    // glow and the water's copy are w3 x h3 always; scaled: color_3d takes
    // color's place in the 3D's pass
    int w3 = 992, h3 = 768;
    bool scaled() const { return mblur_level || w3 != settings.width || h3 != settings.height; }
    void size_3d(const RenderSettings& s, VkSampleCountFlagBits smp, int& w, int& h) const;
    Image color_3d;
    const Image& picture_3d() const { return mblur_level ? blurred : scaled() ? color_3d : color; }   // what bloom and the scale read
    // AMD's own driver, with anti-aliasing: the HUD's 3D drawn apart over nothing, then laid on the picture; copying the
    // picture into the multisampled pass came out as noise there (Cab603 issue #8; TECHNICAL 5i; M3_HUD_OVER)
    bool hud_over = false;
    Image hud_1x;                  // hud_over: hud_ms averaged (alpha: the share of the picture that shows)
    Image hud_ms, hud_depth;       // the HUD's 3D pieces at the output's size (hud_ms when msaa > 1)
    VkDescriptorPool scale_dpool = VK_NULL_HANDLE;
    VkDescriptorSet scale_set[3] = {};                          // 1: with bloom's glow; 2: hud_1x
    VkPipeline pipe_scale = VK_NULL_HANDLE, pipe_scale_hud = VK_NULL_HANDLE, pipe_scale_over = VK_NULL_HANDLE;   // over the whole output; in the HUD pieces' pass
    bool create_scale_pipelines(std::string& err);
    void create_scale_targets();
    void destroy_scale_targets();
    void destroy_scale();                                       // shutdown
    uint32_t fb_w = 0, fb_h = 0;   // the 1.1 path: the framebuffer's size while a pass draws a part of it (0: the pass's area)
    // the water pass (TECHNICAL 5e; water.cpp): made with the first scene that has Scene::water
    bool water_made = false, water_tried = false;
    Image water_copy;              // the picture before the water, one sample
    VkDescriptorSetLayout water_dsl = VK_NULL_HANDLE;
    VkDescriptorPool water_dpool = VK_NULL_HANDLE;
    VkPipelineLayout water_layout = VK_NULL_HANDLE;
    VkPipeline pipe_water = VK_NULL_HANDLE, pipe_water_g = VK_NULL_HANDLE;     // the water's polygons (_g: with the glow mask)
    VkPipeline pipe_under = VK_NULL_HANDLE, pipe_under_g = VK_NULL_HANDLE;     // opaque ones marked WATER_UNDER: no alpha to coverage
    std::vector<uint32_t> alpha_water;                          // per viewport: where its water vertices start (up to alpha_layer1)
    bool create_water(std::string& err);
    void make_water();
    void create_water_targets();                                // with create_targets (the size)
    void destroy_water_targets();
    void destroy_water();                                       // shutdown
    void fill_water(const SceneWater& s, float vw, float vh);
    Image sheets;                  // 4 layers 2048x1024 R16_UINT: the game's 2, then a graft's 2 (stage 9)
    Image layer_img[2];            // below/above RGBA8
    int layer_w = 0, layer_alloc_w = 0;
    VkSampler sampler_nearest = VK_NULL_HANDLE, sampler_linear = VK_NULL_HANDLE;
    Image ui_atlas;
    std::vector<uint32_t> pending_atlas;
    int atlas_w = 0, atlas_h = 0;
    bool atlas_dirty = false, atlas_ready = false;
    int atlas_img_w = 0;              // the image's width
    void make_atlas(int w);           // the image, and the UI set's binding 0
    Image ui_title;                   // a 2D array, two layers at least
    std::vector<uint32_t> pending_title;
    int title_w = 0, title_h = 0, title_layers = 0;
    bool title_dirty = false;
    void write_title_sets();
    VkDescriptorSetLayout ui_dsl = VK_NULL_HANDLE;
    VkDescriptorPool ui_dpool = VK_NULL_HANDLE;
    VkDescriptorSet ui_dset = VK_NULL_HANDLE;
    VkPipelineLayout ui_layout = VK_NULL_HANDLE;
    VkPipeline pipe_ui = VK_NULL_HANDLE, pipe_ui_bg = VK_NULL_HANDLE;
    Image bg_img;                     // the background, drawn at a lower resolution
    int bg_w = 0, bg_h = 0;
    VkDescriptorSet bg_dset = VK_NULL_HANDLE;
    bool create_ui_pipeline(std::string& err);
    Buffer readback;
    static constexpr uint32_t MAX_LIGHTS = 256;
    // what a viewport's shaders read beyond the push constants (ViewData in
    // vk_renderer.cpp, model.frag's View): binding 3, a dynamic offset a viewport
    static constexpr uint32_t MODEL_PC_BYTES = 96;
    VkDeviceSize view_stride = 0;
    void ensure_views(Frame& f, size_t n);   // room for n viewports (f not in work)
    bool split_3d = false;               // M3_SPLIT_3D (debug): the 3D's pass ended and taken up again at "opaque done"
    bool sheets_ready = false;
    std::vector<uint32_t> pending_below, pending_above;
    std::vector<uint8_t> pending_moving;
    std::vector<uint32_t> pending_overlay;   // empty: none
    bool layers_dirty = false;
    bool above_spread = false;   // the above layer holds the spread HUD: drawn its whole width
    std::vector<float> vp_shift;
    std::unique_ptr<WideLayout> layout;   // the game's widescreen rules (wide_layout.h); null: plain widescreen

    VkDescriptorSetLayout dsl = VK_NULL_HANDLE;
    VkDescriptorPool dpool = VK_NULL_HANDLE;
    VkPipelineLayout model_layout = VK_NULL_HANDLE, layer_layout = VK_NULL_HANDLE;
    VkPipeline pipe_opaque = VK_NULL_HANDLE, pipe_alpha = VK_NULL_HANDLE, pipe_layer = VK_NULL_HANDLE;
    // translucent contour polygons: blended, and writing depth where they pass the
    // alpha test (MAME's contour drawing does; TECHNICAL.md 5 "Contour depth")
    VkPipeline pipe_alpha_z = VK_NULL_HANDLE;
    std::vector<uint32_t> alpha_contour;   // per viewport: its translucent contour vertices (drawn first)
    // translucency layer 1 (scene flags bit 29): its nearest depth first, no
    // colour; then its colour where that depth is met (TECHNICAL 5 "Translucency layers")
    VkPipeline pipe_alpha_depth = VK_NULL_HANDLE, pipe_alpha_depth_g = VK_NULL_HANDLE;
    VkPipeline pipe_alpha_depth0 = VK_NULL_HANDLE, pipe_alpha_depth0_g = VK_NULL_HANDLE;   // layer 0's: its nearly solid texels (DEPTH_ALPHA)
    // layer 0's solid texels, drawn with the contour ones, before any glass's depth (TECHNICAL 5 "solid texels under glass")
    VkPipeline pipe_alpha_solid = VK_NULL_HANDLE, pipe_alpha_solid_g = VK_NULL_HANDLE;
    std::vector<uint32_t> alpha_layer1;    // per viewport: where its layer-1 (non-contour) vertices start
    // per scene instance: where its opaque vertices went in the vertex buffer
    // (each viewport's models are uploaded last to first: TECHNICAL.md 5 "Depth ties")
    std::vector<uint32_t> inst_opaque_at;
    // the model pipelines without the live shadows' code ([1]: with the glow mask), for what can take
    // none; made with shadow_level only (TECHNICAL 5k "Only where one can fall")
    struct PlainPipes { VkPipeline opaque = VK_NULL_HANDLE, alpha = VK_NULL_HANDLE, alpha_z = VK_NULL_HANDLE, solid = VK_NULL_HANDLE, under = VK_NULL_HANDLE; };
    PlainPipes plain[2];
    // the same with the reflections' code (and the shadows'), for the viewports and models marked: it is slower for
    // every pixel, reflecting or not; made with reflect_made only (TECHNICAL 5s)
    PlainPipes coat[2];
    PlainPipes hud_apart;         // hud_over: over nothing, alpha the share of what is behind that still shows
    struct ModelRun { uint32_t first, count; bool takes, reflects; };
    std::vector<ModelRun> runs;   // model_runs's: a viewport's opaque vertices as uploaded
    static bool takes_shadow(const ShadowView& m, const std::vector<SceneVertex>& vs, uint32_t first, uint32_t count);
    void model_runs(const Scene& scene, const ShadowView* m, uint32_t vi);
    // HDR output (TECHNICAL 5m; hdr.cpp). hdr_on: the targets hold light past white
    // (16-bit floats); sc_hdr: the swapchain is HDR10 and present() draws into it
    bool hdr_on = false, sc_hdr = false;
    VkFormat color_fmt() const { return hdr_on ? VK_FORMAT_R16G16B16A16_SFLOAT : VK_FORMAT_R8G8B8A8_UNORM; }
    bool hdr_for(const RenderSettings& s) const;                // hdr_on for these settings
    bool hdr_metadata = false;                                  // the device has VK_EXT_hdr_metadata
    float hdr_white_sent = 0;                                   // the white the swapchain's metadata was made for
    void send_hdr_metadata();
    std::vector<VkImageView> sc_views;                          // sc_draw: one per swapchain image
    VkFormat hdr_pipe_fmt = VK_FORMAT_UNDEFINED;                // the target pipe_hdr was made for
    VkPipeline pipe_hdr = VK_NULL_HANDLE;                       // (bloom's layout: two samplers, 16 bytes)
    VkDescriptorPool hdr_dpool = VK_NULL_HANDLE;
    VkDescriptorSet hdr_set = VK_NULL_HANDLE;                   // reads color
    bool create_hdr(VkFormat target);                           // the pipeline, once per target format
    void write_hdr_set();                                       // with the targets
    bool create_hdr_set();                                      // hdr_set, once
    VkPipeline screen_pipeline(const uint32_t* frag, size_t frag_bytes, const VkSpecializationInfo* spec, VkFormat target);   // a pass over the whole window (hdr.frag, crt.frag)
    void draw_screen(VkCommandBuffer cb, VkImageView to, const VkRect2D& whole, const VkRect2D& box, bool crt);   // color (TRANSFER_SRC, and left so) by pipe_hdr or pipe_crt
    // the CRT look (TECHNICAL 5p; crt.cpp). sc_draw: the swapchain's images can be drawn into (HDR10's always)
    bool sc_draw = false, sc_crt_no = false;                    // sc_crt_no: the window cannot have the look (not asked again until it changes)
    VkFormat crt_pipe_fmt = VK_FORMAT_UNDEFINED;
    bool crt_pipe_hdr = false;
    VkPipeline pipe_crt = VK_NULL_HANDLE;                       // (hdr_set, bloom's layout)
    RenderSettings crt_settings() const;                        // settings, or M3_CRT..'s
    int crt_style() const;
    bool create_crt(VkFormat target, bool hdr10);
    bool read_back_crt(std::vector<uint32_t>& rgba);            // headless with M3_CRT
    void destroy_crt();
    void check_hdr(const std::vector<uint16_t>& halves);        // debug, M3_HDR_CHECK: the pass's codes against hdr10_code's
    VkImageView hdr_test_view = VK_NULL_HANDLE;                 // check_hdr's target
    void destroy_hdr();                                         // shutdown
    static constexpr VkFormat DEPTH_FMT = VK_FORMAT_D32_SFLOAT;

    // window
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    bool surface_lost = false;
    bool sc_turned = false;   // the compositor turns our pictures (Android sideways): SUBOPTIMAL every present, not a reason to remake
    VkSwapchainKHR swapchain = VK_NULL_HANDLE;
    std::vector<VkImage> sc_images;
    VkFormat sc_format = VK_FORMAT_UNDEFINED;
    VkExtent2D sc_extent{};
    // sem_done: one per swapchain image (the presentation may still hold the last one: Vulkan's
    // validation layer, 2026-12-11); Frame::sem_acquire is a frame's
    std::vector<VkSemaphore> sem_done;
    bool swapchain_bad = false;
    int sc_w = 0, sc_h = 0;   // the window's size it was made for
    int want_w = 0, want_h = 0;
};

} // namespace m3
