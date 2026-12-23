// The game's logo (see logo.h). Our code; PNGs are read with stb_image
// (public domain / MIT, Sean Barrett).
#include "logo.h"
#include "game_font.h"
#include "title_picture.h"
#include "../video/vk_renderer.h"
#include "../video/tilegen.h"
#include "../video/scene.h"
#include "../board/model3.h"
#include <deque>
#include <unordered_set>
#include <algorithm>
#include <cmath>
#include <cstdio>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#ifdef _WIN32
#define STBI_WINDOWS_UTF8   // paths in UTF-8 (the player's folder names)
#endif
#define STBI_NO_STDIO_FALLBACK
#include "stb_image.h"

namespace ui {

bool make_logo(const std::vector<uint32_t>& on_black, const std::vector<uint32_t>& on_white, int w, int h,
               std::vector<uint32_t>& rgba, int& lw, int& lh) {
    if (on_black.size() != size_t(w) * h || on_white.size() != on_black.size()) return false;
    // alpha from the difference: a pixel the logo covers looks the same over
    // both; colour = what is over black, divided by alpha
    std::vector<float> a(size_t(w) * h), c(size_t(w) * h * 3);
    int x0 = w, y0 = h, x1 = -1, y1 = -1;
    long covered = 0;
    for (size_t i = 0; i < a.size(); i++) {
        float al = 0;
        for (int k = 0; k < 3; k++) {
            float b = float((on_black[i] >> (8 * k)) & 255) / 255.0f, wh = float((on_white[i] >> (8 * k)) & 255) / 255.0f;
            al += 1.0f - (wh - b);
            c[i * 3 + k] = b;
        }
        al = std::clamp(al / 3.0f, 0.0f, 1.0f);
        a[i] = al;
        if (al > 0.5f) {
            int x = int(i % size_t(w)), y = int(i / size_t(w));
            x0 = std::min(x0, x); x1 = std::max(x1, x); y0 = std::min(y0, y); y1 = std::max(y1, y);
            covered++;
        }
    }
    // the logo: a big shape in the middle (about half the capture wide)
    if (covered < long(w) * h / 30 || x1 - x0 < w / 4 || y1 - y0 < h / 6) return false;
    // the outline: alpha widened by R pixels (a disc), white under the logo
    const int R = std::max(2, (x1 - x0) / 180), M = R + 2;
    x0 = std::max(0, x0 - M); y0 = std::max(0, y0 - M); x1 = std::min(w - 1, x1 + M); y1 = std::min(h - 1, y1 + M);
    lw = x1 - x0 + 1; lh = y1 - y0 + 1;
    std::vector<std::pair<int, int>> disc;
    for (int dy = -R; dy <= R; dy++)
        for (int dx = -R; dx <= R; dx++)
            if (dx * dx + dy * dy <= R * R) disc.push_back({dx, dy});
    std::vector<float> ring(size_t(lw) * lh, 0);
    for (int y = 0; y < lh; y++)
        for (int x = 0; x < lw; x++) {
            float m = 0;
            for (auto [dx, dy] : disc) {
                int xx = x + x0 + dx, yy = y + y0 + dy;
                if (xx >= 0 && xx < w && yy >= 0 && yy < h) m = std::max(m, a[size_t(yy) * w + xx]);
                if (m >= 1.0f) break;
            }
            ring[size_t(y) * lw + x] = m;
        }
    rgba.assign(size_t(lw) * lh, 0);
    for (int y = 0; y < lh; y++)
        for (int x = 0; x < lw; x++) {
            size_t i = size_t(y + y0) * w + (x + x0), o = size_t(y) * lw + x;
            float al = a[i], out_a = al + (1.0f - al) * ring[o];
            uint32_t px = 0;
            for (int k = 0; k < 3; k++) {
                // the logo (premultiplied: c) over white of the outline's alpha
                float col = out_a > 0 ? (c[i * 3 + k] + (1.0f - al) * ring[o]) / out_a : 0.0f;
                px |= uint32_t(std::lround(std::clamp(col, 0.0f, 1.0f) * 255)) << (8 * k);
            }
            rgba[o] = px | uint32_t(std::lround(out_a * 255)) << 24;
        }
    return true;
}

bool capture_logo(m3::VkRenderer& gpu, const std::function<void(m3::VkRenderer&)>& draw,
                  std::vector<uint32_t>& rgba, int& lw, int& lh) {
    m3::RenderSettings was = gpu.output(), rs;
    rs.width = LOGO_CAPTURE_W; rs.height = LOGO_CAPTURE_H; rs.zoom = LOGO_CAPTURE_ZOOM;
    gpu.set_output(rs);
    std::vector<uint32_t> shots[2];
    for (int k = 0; k < 2; k++) {
        std::vector<uint32_t> fill(496 * 384, k ? 0xffffffffu : 0xff000000u), none(496 * 384, 0);
        gpu.set_layers(fill.data(), none.data(), 496);
        draw(gpu);
        gpu.read_back(shots[k]);
    }
    gpu.set_output(was);
    return make_logo(shots[0], shots[1], LOGO_CAPTURE_W, LOGO_CAPTURE_H, rgba, lw, lh);
}

// Scud Race's title (TECHNICAL 14): layer 2 holds the tyre, the checks, an
// orange band with white edges across the screen and the "SCUD RACE" letters
// over the band, all in the same tiles. Each letter is ringed by a pure
// white line (then a black one, and its black shadow), so the letters are
// what cannot be reached from the screen's edges without crossing white:
// the screen filled from its edges through every colour but white; what is
// left in pieces of strong colour around the band's rows is the letters'
// fill (the hub seen through a D is closed in too, but grey), then their white line and the black outside it.
bool make_tile_logo(const m3::Model3& b, std::vector<uint32_t>& rgba, int& lw, int& lh) {
    constexpr int W = m3::TileGen::W, H = m3::TileGen::H;
    std::vector<uint32_t> l2(size_t(W) * H, 0), l1(size_t(W) * H, 0);
    m3::TileGen::draw_one(b, 2, l2.data(), W, 0);
    m3::TileGen::draw_one(b, 1, l1.data(), W, 0);
    auto R = [](uint32_t c) { return int(c & 255); };
    auto G = [](uint32_t c) { return int((c >> 8) & 255); };
    auto B = [](uint32_t c) { return int((c >> 16) & 255); };
    auto white = [&](uint32_t c) { return (c & 0xffffffu) == 0xffffffu; };
    auto orange = [&](uint32_t c) { return R(c) >= 200 && B(c) <= 70 && G(c) >= 60 && G(c) <= 180; };
    auto dark = [&](uint32_t c) { return std::max({R(c), G(c), B(c)}) < 48; };
    // the band (to know the title): two white runs down the screen's left edge, orange between
    int top = -1, bot = -1;
    for (int y = 0; y < H; y++)
        if (white(l2[size_t(y) * W + 2])) { if (top < 0) top = y; bot = y; }
    if (top < 0 || bot - top < 60 || bot - top > 180) return false;
    int in_top = top;
    while (in_top < bot && white(l2[size_t(in_top) * W + 2])) in_top++;
    if (!orange(l2[size_t(in_top + 2) * W + 2])) return false;
    // the outside: from the screen's edges through anything but white
    std::vector<uint8_t> out(size_t(W) * H, 0);
    std::deque<int> q;
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            int i = y * W + x;
            if ((x == 0 || y == 0 || x == W - 1 || y == H - 1) && !white(l2[i])) { out[i] = 1; q.push_back(i); }
        }
    while (!q.empty()) {
        int i = q.front(); q.pop_front();
        int x = i % W, y = i / W;
        const int nb[4][2] = {{x + 1, y}, {x - 1, y}, {x, y + 1}, {x, y - 1}};
        for (auto& n : nb) {
            if (n[0] < 0 || n[0] >= W || n[1] < 0 || n[1] >= H) continue;
            int j = n[1] * W + n[0];
            if (!out[j] && !white(l2[j])) { out[j] = 1; q.push_back(j); }
        }
    }
    // the letters' fill: pieces not reached, big, about the band's rows
    // (small ones are specks closed in by white glints on the tyre)
    std::vector<uint8_t> keep(size_t(W) * H, 0), seen(size_t(W) * H, 0);
    long fill = 0;
    std::vector<int> comp;
    for (int s = 0; s < W * H; s++) {
        if (out[s] || white(l2[s]) || seen[s]) continue;
        comp.assign(1, s); seen[s] = 1;
        int y0 = H, y1 = -1;
        for (size_t k = 0; k < comp.size(); k++) {
            int x = comp[k] % W, y = comp[k] / W;
            y0 = std::min(y0, y); y1 = std::max(y1, y);
            const int nb[4][2] = {{x + 1, y}, {x - 1, y}, {x, y + 1}, {x, y - 1}};
            for (auto& n : nb) {
                if (n[0] < 0 || n[0] >= W || n[1] < 0 || n[1] >= H) continue;
                int j = n[1] * W + n[0];
                if (!out[j] && !white(l2[j]) && !seen[j]) { seen[j] = 1; comp.push_back(j); }
            }
        }
        if (comp.size() < 40 || y0 < top - 40 || y1 > bot + 40) continue;
        long sat = 0;   // the letters' colours are strong; the hub's greys and blue-greys are not
        for (int j : comp) {
            uint32_t c = l2[j];
            if (std::max({R(c), G(c), B(c)}) - std::min({R(c), G(c), B(c)}) > 90) sat++;
        }
        if (sat * 10 < long(comp.size()) * 3) continue;
        for (int j : comp) keep[j] = 1;
        fill += long(comp.size());
    }
    if (fill < 5000 || fill > 60000) return false;
    // grown: through the white line (up to 3 pixels), then into the black
    // outside it (up to 8: the black line and the shadow)
    std::vector<uint8_t> dist(size_t(W) * H, 255);
    for (int i = 0; i < W * H; i++) if (keep[i]) { dist[i] = 0; q.push_back(i); }
    while (!q.empty()) {
        int i = q.front(); q.pop_front();
        int x = i % W, y = i / W;
        const bool from_fill = !white(l2[i]) && !dark(l2[i]) && dist[i] == 0;
        for (int dy = -1; dy <= 1; dy++)
            for (int dx = -1; dx <= 1; dx++) {
                int nx = x + dx, ny = y + dy;
                if ((!dx && !dy) || nx < 0 || nx >= W || ny < 0 || ny >= H) continue;
                int j = ny * W + nx, d = dist[i] + 1;
                if (keep[j]) continue;
                const bool ok = white(l2[j]) ? (from_fill || white(l2[i])) && d <= 3
                                             : dark(l2[j]) && !from_fill && d <= 8;
                if (ok) { keep[j] = 1; dist[j] = uint8_t(d); q.push_back(j); }
            }
    }
    // the black line round the white one is broken where the art blends it
    // into the tyre: a solid one, a pixel wide, all round
    std::vector<uint8_t> edge(size_t(W) * H, 0);
    for (int y = 1; y < H - 1; y++)
        for (int x = 1; x < W - 1; x++) {
            int i = y * W + x;
            if (keep[i]) continue;
            for (int k = 0; k < 9 && !edge[i]; k++) {
                int j = (y + k / 3 - 1) * W + (x + k % 3 - 1);
                if (keep[j] && white(l2[j])) edge[i] = 1;
            }
        }
    // "plus" (layer 1 alone): over the letters' picture
    std::vector<uint32_t> pic(size_t(W) * H, 0);
    for (int i = 0; i < W * H; i++) {
        if (l1[i] >> 24) pic[i] = l1[i] | 0xff000000u;
        else if (keep[i]) pic[i] = l2[i] | 0xff000000u;
        else if (edge[i]) pic[i] = 0xff000000u;
    }
    // scaled up (bilinear, premultiplied) over black and over white -> make_logo
    constexpr int S = 3;
    const int w = W * S, h = H * S;
    std::vector<uint32_t> on_black(size_t(w) * h), on_white(size_t(w) * h);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            float fx = (x + 0.5f) / S - 0.5f, fy = (y + 0.5f) / S - 0.5f;
            int x0 = int(std::floor(fx)), y0 = int(std::floor(fy));
            float tx = fx - x0, ty = fy - y0, acc[4] = {0, 0, 0, 0};
            for (int k = 0; k < 4; k++) {
                int sx = std::clamp(x0 + (k & 1), 0, W - 1), sy = std::clamp(y0 + (k >> 1), 0, H - 1);
                float wt = ((k & 1) ? tx : 1 - tx) * ((k >> 1) ? ty : 1 - ty);
                uint32_t c = pic[size_t(sy) * W + sx];
                float a = (c >> 24) ? 1.0f : 0.0f;
                acc[0] += wt * a * float(R(c)); acc[1] += wt * a * float(G(c)); acc[2] += wt * a * float(B(c)); acc[3] += wt * a;
            }
            uint32_t pb = 0xff000000u, pw = 0xff000000u;
            for (int k = 0; k < 3; k++) {
                pb |= uint32_t(std::lround(std::clamp(acc[k], 0.0f, 255.0f))) << (8 * k);
                pw |= uint32_t(std::lround(std::clamp(acc[k] + (1.0f - acc[3]) * 255.0f, 0.0f, 255.0f))) << (8 * k);
            }
            on_black[size_t(y) * w + x] = pb; on_white[size_t(y) * w + x] = pw;
        }
    return make_logo(on_black, on_white, w, h, rgba, lw, lh);
}

bool tile_logo(const m3::Model3& b, std::vector<uint32_t>& rgba, int& lw, int& lh) {
    const auto& own = arcade_look(b.cfg.set).tile_logo;
    return own ? own(b, rgba, lw, lh) : make_tile_logo(b, rgba, lw, lh);
}

bool run_to_logo(const LogoBoard& lb, const std::string& data, LogoSource& out, std::string& err, const std::function<void(LogoSource&)>& pieces,
                 const std::function<void(uint64_t f, uint64_t at)>& frame) {
    auto board = std::make_unique<m3::Model3>();
    if (lb.attach) lb.attach(*board);   // the game's hooks
    if (!board->load(data, err)) return false;
    const uint64_t at = logo_frame(board->cfg.set);
    if (!at) { err = board->cfg.set + ": no title frame known"; return false; }
    board->sound_enabled = false;
    // the clock fixed (as cab603_headless: 2000-01-01), so the attract runs the
    // same on every machine: the title picture's frame and the font depend on it
    board->rtc.fixed = 946684800;
    // a new EEPROM: the game writes its settings on a first boot, which the
    // game's first_boot sets up for a lone run (Cab603's: LINK ID SINGLE), then power on again
    board->power_on();
    board->enable_recompiler();
    if (lb.first_boot) {
        for (int i = 0; i < 400; i++) board->run_frame();
        if (!lb.first_boot(*board, err)) { err = data + ": " + err; return false; }
        board->power_on();
    }
    const bool is3d = logo_is_3d(board->cfg.set);
    auto scene = std::make_shared<m3::Scene>();
    uint64_t title_at = title_frame(board->cfg.set);
    if (const char* e = getenv("M3_TITLE_FRAME")) title_at = strtoull(e, nullptr, 10);   // to choose one (once a run)
    bool pieces_sent = false;
    // run to the logo's frame, or on to a later title frame (Get Bass's comes
    // after its logo): a tile logo is taken at its own frame on the way
    // a game's own font (ArcadeLook font_step / font_cut): made over the
    // frames it needs, the run going on to its last if that is later
    const ArcadeLook& look = arcade_look(board->cfg.set);
    const bool own_font = bool(look.font_cut);
    bool font_done = !has_game_font(board->cfg.set);
    if (own_font) out.font = game_font_form(board->cfg.set);
    const uint64_t font_at = own_font ? look.font_last : has_game_font(board->cfg.set) ? GAME_FONT_FRAME : 0;
    const uint64_t end = std::max({at, title_at, font_at});
    bool tile_ok = false;
    for (uint64_t f = 1; f <= end; f++) {   // frames since this power on (the window counts from 1 after its run_frame)
        board->inputs = m3::Inputs{};
        if (own_font && !font_done && look.font_step) look.font_step(*board, f);
        board->run_frame();
        if (frame) frame(f, end);
        if (f == at && !is3d) tile_ok = tile_logo(*board, out.rgba, out.w, out.h);
        if (f == at && is3d) { out.sheet0 = board->real3d.texture_ram[0]; out.sheet1 = board->real3d.texture_ram[1]; }
        // the game's font: in the tile RAM through the attract's race, gone by the title (4400)
        if (own_font && !font_done) {
            font_done = look.font_cut(*board, f, out.font);
            if (!font_done && f >= font_at) { out.font.rgba.clear(); font_done = true; }   // not all seen by its last frame
        } else if (!own_font && f == GAME_FONT_FRAME && has_game_font(board->cfg.set)) {
            if (!make_game_font(*board, out.font.rgba)) out.font.rgba.clear();
            font_done = true;
        }
        if (board->frame_3d_ready) {   // (Scud's logo is tile layers: its 3D only for the title picture)
            if (is3d && f + 8 >= at && f <= at) scene->build(board->real3d);   // only the last few: the title's
            if (title_at && f >= title_at && !out.title) {    // the title picture's frame (the first drawn from it on)
                out.title = std::make_shared<m3::Scene>();
                out.title->build(board->real3d);
                for (auto& v : out.title->viewports)   // the game's HUD: left out as priority 3 (save_title_scene)
                    if (v.priority >= look.title_hud) v.priority = 3;
                if (getenv("M3_LOG_TITLE")) printf("title: frame %llu (board %llu)\n", (unsigned long long)f, (unsigned long long)board->frame);
                out.title_sheet0 = board->real3d.texture_ram[0];
                out.title_sheet1 = board->real3d.texture_ram[1];
            }
            board->frame_3d_ready = false;
        }
        if (pieces && !pieces_sent && f >= GAME_FONT_FRAME && font_done && (!title_at || out.title)) { pieces_sent = true; pieces(out); }
    }
    if (pieces && !pieces_sent) pieces(out);   // (a title frame not drawn: what there is)
    if (has_game_font(board->cfg.set) && out.font.empty()) fprintf(stderr, "font: %s: not seen in the tile RAM\n", board->cfg.set.c_str());
    if (!is3d) {
        if (tile_ok) return true;
        err = "the title screen was not seen";
        return false;
    }
    out.scene = scene;   // its sheets: taken at the logo's frame (above)
    return true;
}

bool logo_current(const std::string& set_dir, const std::string& set) {
    FILE* f = fopen((set_dir + "/logo.png").c_str(), "rb");
    if (!f) return false;
    fclose(f);
    int v = 1;
    if (FILE* g = fopen((set_dir + "/logo.version").c_str(), "rb")) {
        if (fscanf(g, "%d", &v) != 1) v = 1;
        fclose(g);
    }
    return v == logo_version(set);
}

void mark_logo(const std::string& set_dir, const std::string& set) {
    if (FILE* g = fopen((set_dir + "/logo.version").c_str(), "wb")) {
        fprintf(g, "%d\n", logo_version(set));
        fclose(g);
    }
}

bool load_png(const std::string& path, std::vector<uint32_t>& rgba, int& w, int& h) {
    int n = 0;
    unsigned char* px = stbi_load(path.c_str(), &w, &h, &n, 4);
    if (!px) return false;
    rgba.resize(size_t(w) * h);
    for (size_t i = 0; i < rgba.size(); i++)
        rgba[i] = uint32_t(px[i * 4]) | uint32_t(px[i * 4 + 1]) << 8 | uint32_t(px[i * 4 + 2]) << 16 | uint32_t(px[i * 4 + 3]) << 24;
    stbi_image_free(px);
    return true;
}

} // namespace ui
