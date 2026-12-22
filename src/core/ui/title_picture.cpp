// The title picture (see title_picture.h). Our code.
#include "title_picture.h"
#include "../platform/fs.h"
#include "../video/scene.h"
#include "../video/vk_renderer.h"
#include <miniz.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <type_traits>

namespace ui {

namespace {
constexpr uint32_t MAGIC = 0x31535443;   // "CTS1"
constexpr size_t SHEET = 2048 * 1024;     // texels a sheet
struct Header {
    uint32_t magic, version;
    uint32_t opaque, alpha, viewports, instances, lights;
    uint32_t sv, vp, in;                  // the structures' sizes (a build with other ones does not read it)
    uint64_t raw, packed;
};
template <class T> void add(std::vector<uint8_t>& out, const std::vector<T>& v) {
    static_assert(std::is_trivially_copyable_v<T>);
    const size_t at = out.size();
    out.resize(at + v.size() * sizeof(T));
    if (!v.empty()) memcpy(out.data() + at, v.data(), v.size() * sizeof(T));
}
template <class T> bool take(const std::vector<uint8_t>& in, size_t& at, std::vector<T>& v, size_t n) {
    if (at + n * sizeof(T) > in.size()) return false;
    v.resize(n);
    if (n) memcpy(v.data(), in.data() + at, n * sizeof(T));
    at += n * sizeof(T);
    return true;
}
bool read_header(FILE* f, Header& h) {
    return fread(&h, sizeof h, 1, f) == 1 && h.magic == MAGIC && h.version == TITLE_SCENE_VERSION && h.sv == sizeof(m3::SceneVertex) &&
           h.vp == sizeof(m3::SceneViewport) && h.in == sizeof(m3::SceneInstance);
}
}

bool save_title_scene(const std::string& path, const m3::Scene& scene, const std::vector<uint16_t>& sheet0,
                      const std::vector<uint16_t>& sheet1, std::string& err) {
    if (sheet0.size() != SHEET || sheet1.size() != SHEET) { err = "no texture sheets"; return false; }
    // the HUD's viewports (priority 3: the AM Annex emblem) left out
    std::vector<m3::SceneViewport> vps = scene.viewports;
    std::vector<m3::SceneInstance> ins;
    for (auto& v : vps)
        if (v.priority >= 3) { v.opaque_count = v.alpha_count = 0; v.light_count = 0; }
    for (const auto& in : scene.instances)
        if (in.viewport < vps.size() && vps[in.viewport].priority < 3) ins.push_back(in);
    std::vector<uint8_t> raw;
    add(raw, scene.opaque); add(raw, scene.alpha); add(raw, vps); add(raw, ins); add(raw, scene.point_lights);
    add(raw, sheet0); add(raw, sheet1);
    mz_ulong n = mz_compressBound(mz_ulong(raw.size()));
    std::vector<uint8_t> packed(n);
    if (mz_compress2(packed.data(), &n, raw.data(), mz_ulong(raw.size()), 6) != MZ_OK) { err = "deflate failed"; return false; }
    Header h{MAGIC, TITLE_SCENE_VERSION, uint32_t(scene.opaque.size()), uint32_t(scene.alpha.size()), uint32_t(vps.size()),
             uint32_t(ins.size()), uint32_t(scene.point_lights.size()), uint32_t(sizeof(m3::SceneVertex)),
             uint32_t(sizeof(m3::SceneViewport)), uint32_t(sizeof(m3::SceneInstance)), uint64_t(raw.size()), uint64_t(n)};
    const std::string tmp = path + ".tmp";
    FILE* f = fopen(tmp.c_str(), "wb");
    if (!f) { err = "cannot write " + tmp; return false; }
    bool ok = fwrite(&h, sizeof h, 1, f) == 1 && fwrite(packed.data(), 1, n, f) == n;
    ok = (fclose(f) == 0) && ok;
    if (!ok || !plat::replace_file(tmp, path)) { remove(tmp.c_str()); err = "cannot write " + path; return false; }
    return true;
}

bool load_title_scene(const std::string& path, m3::Scene& scene, std::vector<uint16_t>& sheet0, std::vector<uint16_t>& sheet1) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;
    Header h{};
    std::vector<uint8_t> packed, raw;
    bool ok = read_header(f, h) && h.packed < (1ull << 31) && h.raw < (1ull << 31);
    if (ok) { packed.resize(h.packed); ok = fread(packed.data(), 1, packed.size(), f) == packed.size(); }
    fclose(f);
    if (!ok) return false;
    raw.resize(h.raw);
    mz_ulong n = mz_ulong(raw.size());
    if (mz_uncompress(raw.data(), &n, packed.data(), mz_ulong(packed.size())) != MZ_OK || n != raw.size()) return false;
    size_t at = 0;
    scene = m3::Scene{};
    ok = take(raw, at, scene.opaque, h.opaque) && take(raw, at, scene.alpha, h.alpha) && take(raw, at, scene.viewports, h.viewports) &&
         take(raw, at, scene.instances, h.instances) && take(raw, at, scene.point_lights, h.lights) && take(raw, at, sheet0, SHEET) &&
         take(raw, at, sheet1, SHEET) && at == raw.size();
    return ok;
}

bool title_scene_current(const std::string& path) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;
    Header h{};
    const bool ok = read_header(f, h);
    fclose(f);
    return ok;
}

bool draw_title_picture(m3::VkRenderer& gpu, const m3::Scene& scene, const std::vector<uint16_t>& sheet0,
                        const std::vector<uint16_t>& sheet1, int w, int h, const std::string& set, std::vector<uint32_t>& rgba, TitleLight& light) {
    light = {};
    if (w < 16 || h < 16 || sheet0.size() != SHEET || sheet1.size() != SHEET) return false;
    const m3::RenderSettings was = gpu.output();
    m3::RenderSettings rs = was;   // the player's look (filter, bloom, ...) at the title's size, wide
    rs.width = int(std::lround(w * TITLE_ZOOM)); rs.height = int(std::lround(h * TITLE_ZOOM));
    rs.widescreen = true; rs.max_aspect = 0; rs.game_layout = false; rs.zoom = 1.0f;
    if (title_plain(set)) { rs.bloom = false; rs.lighting = 0; }
    const float centre_x = title_centre_x(set);
    gpu.set_output(rs);
    const int lw = gpu.layer_width();
    std::vector<uint32_t> none(size_t(lw) * 384, 0);
    gpu.set_layers(none.data(), none.data(), lw);
    gpu.draw(&scene, sheet0.data(), sheet1.data(), true, nullptr);
    std::vector<uint32_t> big;
    gpu.read_back(big);
    gpu.set_output(was);
    if (big.size() != size_t(rs.width) * rs.height) return false;
    // cut: the top kept, across centred at centre_x (clamped to the picture;
    // mirrored: centre_x is in the mirrored picture)
    const ArcadeLook& look = arcade_look(set);
    const float cx = look.title_mirror ? 1.0f - centre_x : centre_x;
    const int x0 = std::clamp(int(std::lround(rs.width * cx - w * 0.5)), 0, rs.width - w);
    rgba.resize(size_t(w) * h);
    for (int y = 0; y < h; y++) {
        memcpy(&rgba[size_t(y) * w], &big[size_t(y) * rs.width + x0], size_t(w) * 4);
        if (look.title_mirror) std::reverse(rgba.begin() + ptrdiff_t(y) * w, rgba.begin() + ptrdiff_t(y + 1) * w);
    }
    for (auto& p : rgba) p |= 0xff000000u;
    if (look.title_split) {
        if (!look.title_split(rgba, w, h, sheet0, sheet1, light)) light = {};
    } else if (look.title_finish) {
        look.title_finish(rgba, w, h, sheet0, sheet1);
        for (auto& p : rgba) p |= 0xff000000u;
    }
    return true;
}

} // namespace ui
