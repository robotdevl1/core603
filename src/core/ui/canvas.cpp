// The front end's drawing (see canvas.h). Our code; fonts are rasterised by
// stb_truetype (public domain / MIT, Sean Barrett), fetched at build time.
#include "canvas.h"
#include "fonts.h"
#include "game_font.h"
#include <algorithm>
#include <cmath>
#include <cstring>

#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include "stb_truetype.h"

namespace ui {

namespace {
struct StyleDef { int font; float size; float oversample; };
// font: 0 Light, 1 Regular, 2 SemiBold, 3 Bold (Outfit); size in px at 1080 lines (em)
const StyleDef STYLES[STYLE_COUNT] = {
    {3, 66, 1},   // TITLE
    {2, 34, 1},   // HEADING
    {2, 42, 1},   // ITEM
    {1, 27, 2},   // BODY
    {1, 22, 2},   // SMALL
    {1, 19, 2},   // CAPTION
    {2, 18, 2},   // KEY
};
const uint32_t EXTRA[] = {0x2013, 0x2014, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2026, 0x2039, 0x203A,
                          0x2190, 0x2191, 0x2192, 0x2193, 0x2713};
stbtt_fontinfo g_info[4];
bool g_info_ok = false;
constexpr int ATLAS_H = m3::VkRenderer::ATLAS_H;

uint32_t next_cp(const std::string& s, size_t& i) {
    uint8_t c = uint8_t(s[i++]);
    if (c < 0x80) return c;
    int n = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : 1;
    uint32_t cp = c & (0x3f >> n);
    for (int k = 0; k < n && i < s.size(); k++) cp = (cp << 6) | (uint8_t(s[i++]) & 0x3f);
    return cp;
}

int cp_index(uint32_t cp) {
    if (cp >= 32 && cp < 127) return int(cp - 32);
    if (cp >= 160 && cp < 256) return 95 + int(cp - 160);
    for (size_t k = 0; k < sizeof EXTRA / sizeof EXTRA[0]; k++)
        if (EXTRA[k] == cp) return 95 + 96 + int(k);
    return -1;
}

// Scale2x (EPX): doubles a picture keeping its edges sharp
std::vector<uint32_t> scale2x(const std::vector<uint32_t>& s, int w, int h) {
    std::vector<uint32_t> d(size_t(w) * h * 4);
    auto at = [&](int x, int y) { x = std::clamp(x, 0, w - 1); y = std::clamp(y, 0, h - 1); return s[size_t(y) * w + x]; };
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            uint32_t P = at(x, y), A = at(x, y - 1), B = at(x + 1, y), C = at(x - 1, y), D = at(x, y + 1);
            uint32_t e0 = (C == A && C != D && A != B) ? A : P;
            uint32_t e1 = (A == B && A != C && B != D) ? B : P;
            uint32_t e2 = (D == C && D != B && C != A) ? C : P;
            uint32_t e3 = (B == D && B != A && D != C) ? D : P;
            size_t o = size_t(y * 2) * (w * 2) + x * 2;
            d[o] = e0; d[o + 1] = e1; d[o + w * 2] = e2; d[o + w * 2 + 1] = e3;
        }
    return d;
}

// resample (premultiplied: no dark fringes): area average down, bilinear up
std::vector<uint32_t> resample(const std::vector<uint32_t>& s, int sw, int sh, int dw, int dh) {
    std::vector<float> pm(size_t(sw) * sh * 4);
    for (size_t i = 0; i < size_t(sw) * sh; i++) {
        float a = float(s[i] >> 24) / 255.0f;
        pm[i * 4 + 0] = float(s[i] & 255) * a; pm[i * 4 + 1] = float((s[i] >> 8) & 255) * a;
        pm[i * 4 + 2] = float((s[i] >> 16) & 255) * a; pm[i * 4 + 3] = a;
    }
    std::vector<uint32_t> d(size_t(dw) * dh);
    float kx = float(sw) / dw, ky = float(sh) / dh;
    for (int y = 0; y < dh; y++)
        for (int x = 0; x < dw; x++) {
            float acc[4] = {0, 0, 0, 0};
            if (kx >= 1 && ky >= 1) {
                float x0 = x * kx, x1 = x0 + kx, y0 = y * ky, y1 = y0 + ky, wsum = 0;
                for (int sy = int(y0); sy < int(std::ceil(y1)) && sy < sh; sy++) {
                    float wy = std::min(y1, float(sy + 1)) - std::max(y0, float(sy));
                    for (int sx = int(x0); sx < int(std::ceil(x1)) && sx < sw; sx++) {
                        float wgt = wy * (std::min(x1, float(sx + 1)) - std::max(x0, float(sx)));
                        for (int k = 0; k < 4; k++) acc[k] += pm[(size_t(sy) * sw + sx) * 4 + k] * wgt;
                        wsum += wgt;
                    }
                }
                for (float& v : acc) v /= std::max(wsum, 1e-6f);
            } else {
                float fx = std::clamp((x + 0.5f) * kx - 0.5f, 0.0f, float(sw - 1)), fy = std::clamp((y + 0.5f) * ky - 0.5f, 0.0f, float(sh - 1));
                int ix = int(fx), iy = int(fy), jx = std::min(ix + 1, sw - 1), jy = std::min(iy + 1, sh - 1);
                float tx = fx - ix, ty = fy - iy;
                for (int k = 0; k < 4; k++) {
                    float a = pm[(size_t(iy) * sw + ix) * 4 + k] * (1 - tx) + pm[(size_t(iy) * sw + jx) * 4 + k] * tx;
                    float b = pm[(size_t(jy) * sw + ix) * 4 + k] * (1 - tx) + pm[(size_t(jy) * sw + jx) * 4 + k] * tx;
                    acc[k] = a * (1 - ty) + b * ty;
                }
            }
            float a = acc[3];
            uint32_t r = 255, g = 255, b = 255; // fully clear: white (the logo's border), so edges blend clean
            if (a > 1e-4f) {
                r = uint32_t(std::clamp(acc[0] / a, 0.0f, 255.0f));
                g = uint32_t(std::clamp(acc[1] / a, 0.0f, 255.0f));
                b = uint32_t(std::clamp(acc[2] / a, 0.0f, 255.0f));
            }
            d[size_t(y) * dw + x] = r | g << 8 | b << 16 | uint32_t(std::clamp(a * 255.0f + 0.5f, 0.0f, 255.0f)) << 24;
        }
    return d;
}
} // namespace

float approach(float v, float target, float rate, float dt) { return v + (target - v) * (1.0f - std::exp(-rate * dt)); }

bool Canvas::init(std::string& err) {
    const unsigned char* data[4] = {font_outfit_light, font_outfit_regular, font_outfit_semibold, font_outfit_bold};
    for (int i = 0; i < 4; i++)
        if (!stbtt_InitFont(&g_info[i], data[i], stbtt_GetFontOffsetForIndex(data[i], 0))) { err = "the built-in fonts could not be read"; return false; }
    g_info_ok = true;
    return true;
}

void Canvas::set_logo(const std::vector<uint32_t>& rgba, int w, int h) {
    logo_src = rgba; logo_sw = w; logo_sh = h;
    atlas_stale = true;   // a new atlas at the next layout (the scale kept: what is laid out meanwhile keeps its size)
}

void Canvas::set_pictures(std::vector<Picture> p) {
    picture_src = std::move(p);
    atlas_stale = true;   // a new atlas at the next layout (the scale kept: what is laid out meanwhile keeps its size)
}

void Canvas::set_title(std::vector<uint32_t> rgba, int w, int h, TitleLight light, const TitleWater& water, int layers) {
    title_light = std::move(light); title_water = water;
    title_layers = std::clamp(layers, 1, TitleWater::LAYERS);
    const size_t px = size_t(w) * h;
    if (title_light.size <= 0 || title_light.px.size() != size_t(title_light.size) * title_light.size || rgba.size() != px * title_layers) title_light = {};
    title_split = {}; title_split_new = false;
    if (title_light.size > 0) {   // a texture of its own (take_title), at the window's size, up to SPLIT_W wide
        const int dw = std::min(w, SPLIT_W), dh = std::max(1, int(std::lround(double(dw) * h / w)));
        if (dw != w) {
            // (its alpha is its water, not how opaque it is: scaled apart from the colours)
            std::vector<uint32_t> all;
            for (int l = 0; l < title_layers; l++) {
                const uint32_t* src = &rgba[px * l];
                std::vector<uint32_t> part(src, src + px);
                for (auto& p : part) p |= 0xff000000u;
                std::vector<uint32_t> img = resample(part, w, h, dw, dh);
                for (size_t i = 0; i < px; i++) part[i] = 0xff000000u | src[i] >> 24;
                part = resample(part, w, h, dw, dh);
                for (size_t i = 0; i < img.size(); i++) img[i] = (img[i] & 0xffffffu) | part[i] << 24;
                all.insert(all.end(), img.begin(), img.end());
            }
            rgba = std::move(all);
        }
        title_split = std::move(rgba); title_split_new = true;
        title_sw = dw; title_sh = dh;
        title_src = {};
    } else {
        title_src = std::move(rgba); title_sw = w; title_sh = h;
        if (title_src.empty()) title_sw = title_sh = 0;
    }
    atlas_stale = true;   // a new atlas at the next layout (the scale kept: what is laid out meanwhile keeps its size)
}

bool Canvas::take_title(std::vector<uint32_t>& rgba, int& w, int& h, int& layers) {
    if (!title_split_new) return false;
    rgba = std::move(title_split); title_split = {}; title_split_new = false;
    w = title_sw; h = title_sh; layers = title_layers;
    return true;
}

void Canvas::set_game_font(GameFont f) {
    if (f.classic()) {
        f.rgba = game_sheet_with_own(f.rgba);   // empty when not the 128x96 sheet
        f.rows = GAME_SHEET_ROWS;
    } else if (f.rgba.size() != size_t(f.sheet_w()) * size_t(f.sheet_h())) {
        f.rgba.clear();
    }
    if (!f.adv.empty() && f.adv.size() != size_t(GAME_FONT_COLS) * size_t(f.rows)) f.adv.clear();
    game_src = std::move(f);
    atlas_stale = true;   // a new atlas at the next layout (the scale kept: what is laid out meanwhile keeps its size)
}

namespace {
constexpr int GAME_MULTS[3] = {GAME_HINT, GAME_ROW, GAME_BIG};
int game_slot(int mult) {
    int best = 0;
    for (int i = 1; i < 3; i++)
        if (std::abs(GAME_MULTS[i] - mult) < std::abs(GAME_MULTS[best] - mult)) best = i;
    return best;
}
}

int Canvas::game_slot_of(int mult) const { return game_slot(mult); }

int Canvas::game_k(int mult) const {
    const int i = game_slot(mult);
    return GAME_MULTS[i] == mult ? game_ks[i] : std::max(1, int(std::lround(mult * scale)));
}

float Canvas::game_line_h(int mult) const {
    if (game_src.classic() || game_src.empty()) return float(16 * game_k(mult));
    const int i = game_slot(mult);
    return GAME_MULTS[i] == mult && game_cells[i].cph ? float(game_cells[i].cph) : std::max(1.0f, std::round(16.0f * float(mult) * scale * game_src.line));
}

float Canvas::game_cw(int mult) const {
    if (game_src.classic() || game_src.empty()) return float(GAME_GLYPH_W * game_k(mult));
    const float f = game_line_h(mult) / float(game_src.ch) * (mult < GAME_BIG ? game_src.narrow : 1.0f);
    if (game_src.adv.empty()) return std::round(float(game_src.cw) * f);
    float sum = 0;
    for (int c = 'A'; c <= 'Z'; c++) sum += float(game_src.adv[size_t(c - 0x20)]);
    return std::round(sum / 26.0f * f);
}

float Canvas::game_rule(int mult) const {
    if (game_src.classic() || game_src.empty()) return float(game_k(mult));
    return std::max(1.0f, std::round(game_line_h(mult) / 16.0f));
}

float Canvas::game_adv(int slot, uint8_t code) const {
    const GameCells& g = game_cells[slot];
    const size_t i = size_t(code) - 0x20;
    if (game_src.adv.empty() || i >= game_src.adv.size()) return float(g.cpw);
    return std::round(float(game_src.adv[i]) * g.f);
}

// Outfit in the game font's place: its own arrows for the font's triangles (it has none)
static std::string outfit_plain(const std::string& s) {
    std::string o;
    for (size_t i = 0; i < s.size();) {
        if (s.compare(i, 3, "\u25B6") == 0) { o += '>'; i += 3; }
        else if (s.compare(i, 3, "\u25C0") == 0) { o += '<'; i += 3; }
        else o += s[i++];
    }
    return o;
}

float Canvas::game_measure(int mult, const std::string& s0) const {
    const std::string s = game_font_ok() ? game_plain(s0) : outfit_plain(s0);
    if (!game_font_ok()) {
        const Style st = mult <= GAME_HINT ? SMALL : mult <= GAME_ROW ? ITEM : TITLE;
        return measure(st, s);
    }
    if (game_src.classic()) {
        size_t n = 0;
        for (size_t i = 0; i < s.size();) { next_cp(s, i); n++; }
        return float(n * GAME_GLYPH_W * size_t(game_k(mult)));
    }
    const int slot = game_slot(mult);
    float w = 0;
    for (size_t i = 0; i < s.size();) w += game_adv(slot, game_code(next_cp(s, i)));
    return w;
}

std::string Canvas::game_fit(int mult, const std::string& s, float width) const {
    // whole characters of the text as given (its own UTF-8), measured one by one
    size_t i = 0;
    while (i < s.size()) {
        size_t j = i;
        next_cp(s, j);
        if (game_measure(mult, s.substr(0, j)) > width) break;
        i = j;
    }
    return s.substr(0, i);
}

std::vector<std::string> Canvas::game_wrap(int mult, const std::string& s, float width) const {
    std::vector<std::string> out;
    std::string line;
    size_t i = 0;
    while (i < s.size()) {
        while (i < s.size() && s[i] == ' ') i++;
        size_t j = i;
        while (j < s.size() && s[j] != ' ') j++;
        if (j == i) break;
        std::string word = s.substr(i, j - i);
        i = j;
        const std::string tried = line.empty() ? word : line + " " + word;
        if (game_measure(mult, tried) <= width) { line = tried; continue; }
        if (!line.empty()) out.push_back(line);
        // a word longer than the line: cut
        while (game_measure(mult, word) > width) {
            std::string part = game_fit(mult, word, width);
            if (part.empty()) part = word.substr(0, 1);
            out.push_back(part);
            word = word.substr(part.size());
        }
        line = word;
    }
    if (!line.empty()) out.push_back(line);
    return out;
}

float Canvas::game_text(int mult, float x, float y, const std::string& s0, Color c, Align al) {
    if (!game_font_ok()) {   // Outfit in its place until the font is made, in the middle of the font's line
        const Style st = mult <= GAME_HINT ? SMALL : mult <= GAME_ROW ? ITEM : TITLE;
        return text(st, x, std::round(y + (game_line_h(mult) - line_h(st)) * 0.5f), outfit_plain(s0), c, al);
    }
    const std::string s = game_plain(s0);
    const int slot = game_slot(mult), k = game_ks[slot];
    const Image& im = game_sheet[slot];
    const float w = game_measure(mult, s0);
    if (al == CENTER) x -= w * 0.5f;
    else if (al == RIGHT) x -= w;
    float pen = std::round(x);
    const float top = std::round(y);
    if (game_src.classic()) {
        // whole pixels: each texel of the sheet (packed at this size) one block of k x k
        const float gw = float(GAME_GLYPH_W * k), gh = float(GAME_GLYPH_H * k);
        const float du = (im.u1 - im.u0) / GAME_FONT_COLS, dv = (im.v1 - im.v0) / GAME_SHEET_ROWS;
        for (size_t i = 0; i < s.size();) {
            const uint8_t code = game_font_code(next_cp(s, i));
            if (code != ' ') {
                const int col = (code - 0x20) % GAME_FONT_COLS, row = (code - 0x20) / GAME_FONT_COLS;
                const float u0 = im.u0 + du * float(col), v0 = im.v0 + dv * float(row);
                quad(pen, top, pen + gw, top + gh, u0, v0, u0 + du, v0 + dv, c, 0);
            }
            pen += gw;
        }
        return w;
    }
    // a game's own font: its cells as packed for this size (a gap round each);
    // in its own colours, made only darker (the tint's brightest channel) or fainter
    const GameCells& g = game_cells[slot];
    const float m = std::max({c.r, c.g, c.b});
    const Color tint = game_src.full_colour ? Color(m, m, m, c.a) : c;
    const float px0 = im.u0 * float(AW), py0 = im.v0 * float(ATLAS_H);
    const int n = GAME_FONT_COLS * game_src.rows;
    for (size_t i = 0; i < s.size();) {
        const uint8_t code = game_code(next_cp(s, i));
        const int gi = int(code) - 0x20;
        if (code != ' ' && gi >= 0 && gi < n) {
            const int col = gi % g.cols, row = gi / g.cols;
            const float ax = px0 + float(col * (g.cpw + 2 * g.gap) + g.gap), ay = py0 + float(row * (g.cph + 2 * g.gap) + g.gap);
            quad(pen, top, pen + float(g.cpw), top + float(g.cph), ax / float(AW), ay / float(ATLAS_H), (ax + float(g.cpw)) / float(AW),
                 (ay + float(g.cph)) / float(ATLAS_H), tint, 0);
        }
        pen += game_adv(slot, code);
    }
    return w;
}

bool Canvas::layout(int w, int h) {
    float sc = std::clamp(float(std::min(h, w * 9 / 16)) / 1080.0f, 0.4f, 2.2f);
    width = w; height = h;
    if (std::fabs(sc - scale) < 1e-4f && !atlas_px.empty() && !atlas_stale) return false;
    scale = sc;
    atlas_stale = false;
    AW = m3::VkRenderer::ATLAS_W;
    if (!pack_atlas()) { AW = m3::VkRenderer::ATLAS_W_MAX; pack_atlas(); }   // 4K: the game's font has no room beside Outfit
    return true;
}

bool Canvas::pack_atlas() {
    bool fits = true;
    // fonts: every style packed at its size for this scale
    std::vector<unsigned char> alpha(size_t(AW) * ATLAS_H, 0);
    stbtt_pack_context pc;
    stbtt_PackBegin(&pc, alpha.data(), AW, ATLAS_H, 0, 1, nullptr);
    int used = 0;
    for (int st = 0; st < STYLE_COUNT; st++) {
        const StyleDef& d = STYLES[st];
        float px = d.size * scale;
        int os = px < 40 ? int(d.oversample) : 1;
        stbtt_PackSetOversampling(&pc, unsigned(os), 1);
        std::vector<stbtt_packedchar> pk(95 + 96 + sizeof EXTRA / sizeof EXTRA[0]);
        stbtt_pack_range r[3]{};
        r[0].font_size = STBTT_POINT_SIZE(px); r[0].first_unicode_codepoint_in_range = 32; r[0].num_chars = 95; r[0].chardata_for_range = pk.data();
        r[1].font_size = STBTT_POINT_SIZE(px); r[1].first_unicode_codepoint_in_range = 160; r[1].num_chars = 96; r[1].chardata_for_range = pk.data() + 95;
        static int extra_cps[sizeof EXTRA / sizeof EXTRA[0]];
        for (size_t k = 0; k < sizeof EXTRA / sizeof EXTRA[0]; k++) extra_cps[k] = int(EXTRA[k]);
        r[2].font_size = STBTT_POINT_SIZE(px); r[2].array_of_unicode_codepoints = extra_cps; r[2].num_chars = int(sizeof EXTRA / sizeof EXTRA[0]);
        r[2].chardata_for_range = pk.data() + 95 + 96;
        const unsigned char* fdata[4] = {font_outfit_light, font_outfit_regular, font_outfit_semibold, font_outfit_bold};
        if (!stbtt_PackFontRanges(&pc, fdata[d.font], 0, r, 3)) fits = false;
        Face& f = faces[st];
        f.font = d.font;
        f.size = px;
        float fs = stbtt_ScaleForMappingEmToPixels(&g_info[d.font], px);
        int asc, desc, gap;
        stbtt_GetFontVMetrics(&g_info[d.font], &asc, &desc, &gap);
        f.ascent = float(asc) * fs; f.descent = float(desc) * fs;
        f.glyphs.assign(pk.size(), Glyph{});
        for (size_t i = 0; i < pk.size(); i++) {
            float xp = 0, yp = 0;
            stbtt_aligned_quad q;
            stbtt_GetPackedQuad(pk.data(), AW, ATLAS_H, int(i), &xp, &yp, &q, 0);
            f.glyphs[i] = Glyph{q.x0, q.y0, q.x1, q.y1, q.s0, q.t0, q.s1, q.t1, pk[i].xadvance, pk[i].x1 > pk[i].x0 || i == 0};
            used = std::max(used, int(pk[i].y1));
        }
    }
    stbtt_PackEnd(&pc);
    atlas_px.assign(size_t(AW) * ATLAS_H, 0x00ffffffu);
    for (int y = 0; y < used; y++)
        for (int x = 0; x < AW; x++) atlas_px[size_t(y) * AW + x] = 0x00ffffffu | uint32_t(alpha[size_t(y) * AW + x]) << 24;
    // a white texel for untextured solid quads
    atlas_px[0] = 0xffffffffu;
    used += 2;
    // the logo: Scale2x twice, then resampled to the size it is shown at
    logo = Image{};
    if (!logo_src.empty()) {
        // pixel art (small) is doubled twice first; a large picture is resampled as it is
        bool small = logo_sw < 600;
        std::vector<uint32_t> big = small ? scale2x(scale2x(logo_src, logo_sw, logo_sh), logo_sw * 2, logo_sh * 2) : logo_src;
        int bw = small ? logo_sw * 4 : logo_sw, bh = small ? logo_sh * 4 : logo_sh;
        int lw = std::min(int(std::lround(780 * scale)), AW);
        int lh = int(std::lround(double(lw) * logo_sh / logo_sw));
        if (used + lh <= ATLAS_H) {
            std::vector<uint32_t> img = resample(big, bw, bh, lw, lh);
            for (int y = 0; y < lh; y++) memcpy(&atlas_px[size_t(used + y) * AW], &img[size_t(y) * lw], size_t(lw) * 4);
            logo = Image{0.0f, float(used) / ATLAS_H, float(lw) / AW, float(used + lh) / ATLAS_H, lw, lh, true};
            used += lh + 1;
        } else fits = false;
    }
    // the pictures, at their own size (shelves left to right)
    pictures.assign(picture_src.size(), Image{});
    {
        int x = 0, shelf = used, shelf_h = 0;
        for (size_t i = 0; i < picture_src.size(); i++) {
            const Picture& p = picture_src[i];
            if (p.rgba.empty() || p.w <= 0 || p.h <= 0) continue;
            std::vector<uint32_t> px = p.pixel_art ? scale2x(p.rgba, p.w, p.h) : p.rgba;
            int pw = p.pixel_art ? p.w * 2 : p.w, ph = p.pixel_art ? p.h * 2 : p.h;
            if (pw > AW) continue;
            if (x + pw > AW) { shelf += shelf_h + 1; x = 0; shelf_h = 0; }
            if (shelf + ph > ATLAS_H) { fits = false; continue; }
            for (int y = 0; y < ph; y++) memcpy(&atlas_px[size_t(shelf + y) * AW + size_t(x)], &px[size_t(y) * pw], size_t(pw) * 4);
            pictures[i] = Image{float(x) / AW, float(shelf) / ATLAS_H, float(x + pw) / AW, float(shelf + ph) / ATLAS_H, pw, ph, true};
            x += pw + 1;
            shelf_h = std::max(shelf_h, ph);
        }
        if (shelf_h) used = shelf + shelf_h + 1;
    }
    // the game's font, at each of its sizes (whole multiples, nearest: the
    // arcade's pixels kept), one shelf
    for (auto& g : game_sheet) g = Image{};
    // the font's cells at this scale, with or without the font (Outfit stands
    // in until it is made: laid out in the same cells, not 16 pixels high)
    for (int i = 0; i < GAME_SIZES; i++) game_ks[i] = std::max(1, int(std::lround(GAME_MULTS[i] * scale)));
    for (auto& g : game_cells) g = GameCells{};
    if (!game_src.empty() && game_src.classic()) {
        int x = 0, shelf = used, shelf_h = 0;
        const std::vector<uint32_t>& src = game_src.rgba;
        for (int i = 0; i < GAME_SIZES; i++) {
            const int k = std::max(1, int(std::lround(GAME_MULTS[i] * scale)));
            game_ks[i] = k;
            const int pw = GAME_FONT_W * k, ph = GAME_SHEET_ROWS * GAME_GLYPH_H * k;
            if (x + pw > AW) { shelf += shelf_h + 1; x = 0; shelf_h = 0; }
            if (pw > AW || shelf + ph > ATLAS_H) { for (auto& g : game_sheet) g = Image{}; fits = false; break; }
            for (int y = 0; y < ph; y++)
                for (int xx = 0; xx < pw; xx++)
                    atlas_px[size_t(shelf + y) * AW + size_t(x + xx)] = src[size_t(y / k) * GAME_FONT_W + size_t(xx / k)];
            game_sheet[i] = Image{float(x) / AW, float(shelf) / ATLAS_H, float(x + pw) / AW, float(shelf + ph) / ATLAS_H, pw, ph, true};
            game_cells[i] = GameCells{GAME_FONT_COLS, GAME_SHEET_ROWS, GAME_GLYPH_W * k, GAME_GLYPH_H * k, 0, float(k)};
            x += pw + 1;
            shelf_h = std::max(shelf_h, ph);
        }
        if (shelf_h) used = shelf + shelf_h + 1;
    } else if (!game_src.empty()) {
        // a game's own font: each size its line high (font_line), each cell
        // resampled by area (smooth, down or up), a clear gap round it so the
        // smooth sampling does not take its neighbours' pixels; one size a block
        const GameFont& f = game_src;
        const int n = GAME_FONT_COLS * f.rows;
        int shelf = used;
        for (int i = 0; i < GAME_SIZES; i++) {
            const int cph = std::max(1, int(std::lround(16.0f * float(GAME_MULTS[i]) * scale * f.line)));
            const float fk = float(cph) / float(f.ch), fw = fk * (GAME_MULTS[i] < GAME_BIG ? f.narrow : 1.0f);   // down, across
            const int cpw = std::max(1, int(std::lround(float(f.cw) * fw))), gap = 1;
            const int cols = std::max(1, std::min(GAME_FONT_COLS, AW / (cpw + 2 * gap))), rows = (n + cols - 1) / cols;
            const int pw = cols * (cpw + 2 * gap), ph = rows * (cph + 2 * gap);
            if (shelf + ph > ATLAS_H) { for (auto& g : game_sheet) g = Image{}; fits = false; break; }
            const float sx = float(f.cw) / float(cpw), sy = float(f.ch) / float(cph);   // source pixels per atlas pixel
            for (int gi = 0; gi < n; gi++) {
                const int gx = (gi % GAME_FONT_COLS) * f.cw, gy = (gi / GAME_FONT_COLS) * f.ch;
                const int ax = (gi % cols) * (cpw + 2 * gap) + gap, ay = shelf + (gi / cols) * (cph + 2 * gap) + gap;
                for (int y = 0; y < cph; y++)
                    for (int x = 0; x < cpw; x++) {
                        // the source area this pixel covers, weighted (alpha premultiplied)
                        const float x0 = float(x) * sx, x1 = x0 + sx, y0 = float(y) * sy, y1 = y0 + sy;
                        float r = 0, g = 0, b = 0, a = 0, wsum = 0;
                        for (int v = int(y0); v < int(std::ceil(y1)) && v < f.ch; v++) {
                            const float wy = std::min(y1, float(v + 1)) - std::max(y0, float(v));
                            for (int u = int(x0); u < int(std::ceil(x1)) && u < f.cw; u++) {
                                const float wgt = wy * (std::min(x1, float(u + 1)) - std::max(x0, float(u)));
                                if (wgt <= 0) continue;
                                const uint32_t p = f.rgba[size_t(gy + v) * size_t(f.sheet_w()) + size_t(gx + u)];
                                const float pa = float(p >> 24) / 255.0f;
                                r += wgt * pa * float(p & 255); g += wgt * pa * float((p >> 8) & 255); b += wgt * pa * float((p >> 16) & 255);
                                a += wgt * pa; wsum += wgt;
                            }
                        }
                        uint32_t px = 0x00ffffffu;
                        if (a > 0 && wsum > 0) {
                            const auto ch8 = [](float v) { return uint32_t(std::clamp(int(std::lround(v)), 0, 255)); };
                            px = ch8(r / a) | ch8(g / a) << 8 | ch8(b / a) << 16 | ch8(a / wsum * 255.0f) << 24;
                        }
                        atlas_px[size_t(ay + y) * AW + size_t(ax + x)] = px;
                    }
            }
            game_sheet[i] = Image{0.0f, float(shelf) / ATLAS_H, float(pw) / AW, float(shelf + ph) / ATLAS_H, pw, ph, true};
            game_cells[i] = GameCells{cols, rows, cpw, cph, gap, fw};
            game_ks[i] = std::max(1, int(std::lround(fk)));
            shelf += ph + 1;
        }
        used = shelf;
    }
    // the game font's strip, at its own pixels with a clear edge (drawn nearest)
    strip = Image{};
    if (!game_src.strip.empty() && game_src.strip_w + 2 <= AW && used + game_src.strip_h + 3 <= ATLAS_H) {
        const int sw = game_src.strip_w, sh = game_src.strip_h;
        for (int y = 0; y < sh; y++) memcpy(&atlas_px[size_t(used + 1 + y) * AW + 1], &game_src.strip[size_t(y) * sw], size_t(sw) * 4);
        strip = Image{1.0f / AW, float(used + 1) / ATLAS_H, float(1 + sw) / AW, float(used + 1 + sh) / ATLAS_H, sw, sh, true};
        used += sh + 3;
    } else if (!game_src.strip.empty()) fits = false;
    // the title picture: made for this window's size; scaled down when wider than the atlas or than the rows left
    title = Image{};
    light_x = -1;
    if (const int n = title_light.size; n > 0) {
        // split: its layers in a texture of their own; here the water's light
        // pattern, a texel of itself wrapped round it (it repeats)
        title = Image{0, 0, 1, 1, title_sw, title_sh, true};
        if (n + 2 <= AW && used + n + 3 <= ATLAS_H) {
            for (int y = -1; y <= n; y++)
                for (int x = -1; x <= n; x++)
                    atlas_px[size_t(used + 1 + y) * AW + size_t(1 + x)] = title_light.px[size_t((y + n) % n) * n + size_t((x + n) % n)];
            light_x = 1; light_y = used + 1;
            used += n + 3;
        } else fits = false;
    } else if (!title_src.empty()) {
        int dw = std::min(title_sw, AW), dh = int(std::lround(double(dw) * title_sh / title_sw));
        const int left = ATLAS_H - used - 1;
        if (dh > left) { dh = left; dw = int(std::lround(double(dh) * title_sw / title_sh)); }
        if (dw >= 64 && dh >= 36) {
            std::vector<uint32_t> img = dw == title_sw && dh == title_sh ? title_src : resample(title_src, title_sw, title_sh, dw, dh);
            for (int y = 0; y < dh; y++) memcpy(&atlas_px[size_t(used + y) * AW], &img[size_t(y) * dw], size_t(dw) * 4);
            // at the window's size: texel for pixel (whole edges); scaled: half a texel in, so no neighbour bleeds in
            const float in = dw == title_sw ? 0.0f : 0.5f;
            title = Image{in / AW, (float(used) + in) / ATLAS_H, (float(dw) - in) / AW, (float(used + dh) - in) / ATLAS_H, dw, dh, true};
            used += dh + 1;
        }
    }
    atlas_used_h = std::min(used, ATLAS_H);
    atlas_px.resize(size_t(AW) * atlas_used_h);
    return fits;
}

void Canvas::begin(float t) {
    out.verts.clear();
    out.time = t;
    out.background = 0;
    out.game_desat = 0;
    out.width = W(); out.height = H();
    clip_on = false;
    time = t;
    fade = 1.0f;
}

uint32_t Canvas::pack(Color c) const {
    auto b = [](float v) { return uint32_t(std::clamp(v * 255.0f + 0.5f, 0.0f, 255.0f)); };
    return b(c.r) | b(c.g) << 8 | b(c.b) << 16 | b(c.a * fade) << 24;
}

void Canvas::quad4(const float* xy, const float* uv, const Color* c, uint32_t mode, float hw, float hh, float radius, float feather, float border) {
    static const int order[6] = {0, 1, 2, 2, 1, 3};
    // clip_y: the top (0, 1) and bottom (2, 3) corners moved along the left
    // (0-2) and right (1-3) sides; positions, UVs (a rounded rectangle's
    // too: they are linear) and colours alike
    float cxy[8], cuv[8];
    Color cc[4];
    if (clip_on) {
        const float top = std::min(xy[1], xy[3]), bot = std::max(xy[5], xy[7]);
        if (bot <= clip_y0 || top >= clip_y1) return;
        if (top < clip_y0 || bot > clip_y1) {
            for (int side = 0; side < 2; side++) {
                const int a = side, b = side + 2;
                const float ya = xy[a * 2 + 1], yb = xy[b * 2 + 1], dy = yb - ya;
                const float ta = dy > 0 && ya < clip_y0 ? (clip_y0 - ya) / dy : 0.0f;
                const float tb = dy > 0 && yb > clip_y1 ? (clip_y1 - ya) / dy : 1.0f;
                auto lerp = [](float p, float q, float t) { return p + (q - p) * t; };
                for (int k = 0; k < 2; k++) {
                    cxy[a * 2 + k] = lerp(xy[a * 2 + k], xy[b * 2 + k], ta);
                    cxy[b * 2 + k] = lerp(xy[a * 2 + k], xy[b * 2 + k], tb);
                    cuv[a * 2 + k] = lerp(uv[a * 2 + k], uv[b * 2 + k], ta);
                    cuv[b * 2 + k] = lerp(uv[a * 2 + k], uv[b * 2 + k], tb);
                }
                cc[a] = Color(lerp(c[a].r, c[b].r, ta), lerp(c[a].g, c[b].g, ta), lerp(c[a].b, c[b].b, ta), lerp(c[a].a, c[b].a, ta));
                cc[b] = Color(lerp(c[a].r, c[b].r, tb), lerp(c[a].g, c[b].g, tb), lerp(c[a].b, c[b].b, tb), lerp(c[a].a, c[b].a, tb));
            }
            xy = cxy; uv = cuv; c = cc;
        }
    }
    for (int k : order) {
        m3::UiVertex v{};
        v.x = xy[k * 2]; v.y = xy[k * 2 + 1];
        v.u = uv[k * 2]; v.v = uv[k * 2 + 1];
        v.color = pack(c[k]);
        v.hw = hw; v.hh = hh; v.radius = radius; v.feather = feather; v.border = border;
        v.mode = mode;
        out.verts.push_back(v);
    }
}

void Canvas::quad(float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1, Color c, uint32_t mode,
                  float hw, float hh, float radius, float feather, float border) {
    float xy[8] = {x0, y0, x1, y0, x0, y1, x1, y1};
    float uv[8] = {u0, v0, u1, v0, u0, v1, u1, v1};
    Color cs[4] = {c, c, c, c};
    quad4(xy, uv, cs, mode, hw, hh, radius, feather, border);
}

void Canvas::title_image(float alpha) {
    if (!title.ok) return;
    if (title_light.size <= 0) { image(title, 0, 0, W(), H(), Color(1, 1, 1, alpha)); return; }
    m3::UiFrame::Water& w = out.water;
    const TitleWater& t = title_water;
    for (int i = 0; i < 3; i++) { w.top[i] = t.top[i] / 255; w.deep[i] = t.deep[i] / 255; w.shaft[i] = t.shaft[i] / 255; w.line[i] = t.line[i] / 255; }
    w.top[3] = t.horizon; w.deep[3] = t.tiles; w.shaft[3] = t.squash; w.line[3] = t.motion;
    w.light[0] = float(light_x); w.light[1] = float(light_y); w.light[2] = light_x < 0 ? 0.0f : float(title_light.size);
    for (int i = 0; i < 4; i++) { w.ripple[i] = i < title_layers ? t.ripple[i] * 1e-3f : 0.0f; w.sway[i] = i < title_layers ? t.sway[i] * 1e-3f : 0.0f; }
    // uv: the place in the window; the border: its layers
    quad(0, 0, W(), H(), 0, 0, 1, 1, Color(1, 1, 1, alpha), 4, 0, 0, 0, 0, float(title_layers));
}

void Canvas::background(float alpha) {
    // behind the menus: the title picture, darker (as the main menu has it);
    // black before it is made
    rect(0, 0, W(), H(), Color(0, 0, 0, alpha));
    if (title.ok) {
        title_image(alpha);
        rect(0, 0, W(), H(), Color(0, 0, 0, 0.62f * alpha));   // frontend.cpp MAIN_DARK
    }
}

void Canvas::rect(float x, float y, float w, float h, Color c, float radius, float border) {
    float hw = w * 0.5f, hh = h * 0.5f, pad = 1.5f;
    radius = std::min(radius, std::min(hw, hh));
    quad(x - pad, y - pad, x + w + pad, y + h + pad, -hw - pad, -hh - pad, hw + pad, hh + pad, c, 1, hw, hh, radius, 0.6f, border);
}

void Canvas::rect_v(float x, float y, float w, float h, Color top, Color bottom, float radius) {
    float hw = w * 0.5f, hh = h * 0.5f;
    radius = std::min(radius, std::min(hw, hh));
    float xy[8] = {x, y, x + w, y, x, y + h, x + w, y + h};
    float uv[8] = {-hw, -hh, hw, -hh, -hw, hh, hw, hh};
    Color cs[4] = {top, top, bottom, bottom};
    quad4(xy, uv, cs, 1, hw, hh, radius, 0.6f, 0);
}

void Canvas::rect_h(float x, float y, float w, float h, Color left, Color right, float radius) {
    float hw = w * 0.5f, hh = h * 0.5f;
    radius = std::min(radius, std::min(hw, hh));
    float xy[8] = {x, y, x + w, y, x, y + h, x + w, y + h};
    float uv[8] = {-hw, -hh, hw, -hh, -hw, hh, hw, hh};
    Color cs[4] = {left, right, left, right};
    quad4(xy, uv, cs, 1, hw, hh, radius, 0.6f, 0);
}

void Canvas::shadow(float x, float y, float w, float h, float radius, float blur, Color c) {
    float hw = w * 0.5f, hh = h * 0.5f, pad = blur + 2;
    quad(x - pad, y - pad, x + w + pad, y + h + pad, -hw - pad, -hh - pad, hw + pad, hh + pad, c, 1, hw, hh, std::min(radius, std::min(hw, hh)), blur, 0);
}

void Canvas::line(float x0, float y0, float x1, float y1, float w, Color c, float feather) {
    // a rounded rectangle along the line, as rect()'s: its UVs are places from its middle
    const float dx = x1 - x0, dy = y1 - y0, len = std::sqrt(dx * dx + dy * dy);
    const float ux = len > 0 ? dx / len : 1.0f, uy = len > 0 ? dy / len : 0.0f;
    const float hh = w * 0.5f, hw = len * 0.5f + hh, pad = feather + 1.5f;
    const float a = hw + pad, b = hh + pad, mx = (x0 + x1) * 0.5f, my = (y0 + y1) * 0.5f;
    const float uv[8] = {-a, -b, a, -b, -a, b, a, b};
    float xy[8];
    for (int i = 0; i < 4; i++) {
        xy[i * 2] = mx + uv[i * 2] * ux - uv[i * 2 + 1] * uy;
        xy[i * 2 + 1] = my + uv[i * 2] * uy + uv[i * 2 + 1] * ux;
    }
    const Color cs[4] = {c, c, c, c};
    quad4(xy, uv, cs, 1, hw, hh, hh, feather, 0);
}

void Canvas::image(const Image& im, float x, float y, float w, float h, Color tint) {
    if (!im.ok) return;
    quad(x, y, x + w, y + h, im.u0, im.v0, im.u1, im.v1, tint, 0);
}

void Canvas::image_part(const Image& im, float x, float y, float w, float h, float fu0, float fv0, float fu1, float fv1, Color tint) {
    if (!im.ok) return;
    auto u = [&](float f) { return im.u0 + (im.u1 - im.u0) * f; };
    auto v = [&](float f) { return im.v0 + (im.v1 - im.v0) * f; };
    quad(x, y, x + w, y + h, u(fu0), v(fv0), u(fu1), v(fv1), tint, 0);
}

void Canvas::image_px(const Image& im, float x, float y, float w, float h, Color tint, float fu0, float fu1) {
    if (!im.ok) return;
    quad(x, y, x + w, y + h, im.u0 + (im.u1 - im.u0) * fu0, im.v0, im.u0 + (im.u1 - im.u0) * fu1, im.v1, tint, 3);
}

void Canvas::game_image(const Image& im, float gx, float gy, float gw, float gh, Color tint, bool flip) {
    if (!im.ok) return;
    const GameArea& a = game_area;
    const float x0 = std::round(a.x + gx * a.k), y0 = std::round(a.y + gy * a.k);
    const float x1 = std::round(a.x + (gx + gw) * a.k), y1 = std::round(a.y + (gy + gh) * a.k);
    quad(x0, y0, x1, y1, flip ? im.u1 : im.u0, im.v0, flip ? im.u0 : im.u1, im.v1, tint, 3);
}

void Canvas::game_image_part(const Image& im, float gx, float gy, float gw, float gh, float fu0, float fv0, float fu1, float fv1, Color tint) {
    if (!im.ok) return;
    const GameArea& a = game_area;
    auto u = [&](float f) { return im.u0 + (im.u1 - im.u0) * f; };
    auto v = [&](float f) { return im.v0 + (im.v1 - im.v0) * f; };
    const float x0 = std::round(a.x + gx * a.k), y0 = std::round(a.y + gy * a.k);
    const float x1 = std::round(a.x + (gx + gw) * a.k), y1 = std::round(a.y + (gy + gh) * a.k);
    quad(x0, y0, x1, y1, u(fu0), v(fv0), u(fu1), v(fv1), tint, 3);
}

float Canvas::game_text_at(float x, float y, float k, const std::string& s0, Color c, Align al) {
    const std::string s = game_plain(s0);
    const bool classic = game_src.classic() || game_src.empty();
    // a glyph's advance in font pixels (its cell's width, or its own)
    auto adv = [&](uint8_t code) {
        const size_t gi = size_t(code) - 0x20;
        return classic || game_src.adv.empty() || gi >= game_src.adv.size() ? float(classic ? GAME_GLYPH_W : game_src.cw) : float(game_src.adv[gi]);
    };
    float w = 0;
    for (size_t i = 0; i < s.size();) w += adv(game_code(next_cp(s, i))) * k;
    if (al == CENTER) x -= w * 0.5f;
    else if (al == RIGHT) x -= w;
    if (!game_font_ok()) return text(SMALL, x, y, outfit_plain(s0), c);   // Outfit until the font is made
    const Image& im = game_sheet[0];   // any size's sheet: nearest texels, each a block
    const GameCells& g = game_cells[0];
    const float du = (im.u1 - im.u0) / GAME_FONT_COLS, dv = (im.v1 - im.v0) / GAME_SHEET_ROWS;
    const float gw = float(classic ? GAME_GLYPH_W : game_src.cw), gh = float(classic ? GAME_GLYPH_H : game_src.ch);
    const float top = std::round(y), bottom = std::round(y + gh * k);
    float pen = x;
    for (size_t i = 0; i < s.size();) {
        const uint8_t code = game_code(next_cp(s, i));
        const float x0 = std::round(pen), x1 = std::round(pen + gw * k);
        const int gi = int(code) - 0x20;
        if (code != ' ' && classic) {
            const int col = gi % GAME_FONT_COLS, row = gi / GAME_FONT_COLS;
            const float u0 = im.u0 + du * float(col), v0 = im.v0 + dv * float(row);
            quad(x0, top, x1, bottom, u0, v0, u0 + du, v0 + dv, c, 3);
        } else if (code != ' ' && gi >= 0 && gi < GAME_FONT_COLS * game_src.rows) {
            const float ax = im.u0 * float(AW) + float((gi % g.cols) * (g.cpw + 2 * g.gap) + g.gap);
            const float ay = im.v0 * float(ATLAS_H) + float((gi / g.cols) * (g.cph + 2 * g.gap) + g.gap);
            const float m = std::max({c.r, c.g, c.b});
            quad(x0, top, x1, bottom, ax / float(AW), ay / float(ATLAS_H), (ax + float(g.cpw)) / float(AW), (ay + float(g.cph)) / float(ATLAS_H),
                 game_src.full_colour ? Color(m, m, m, c.a) : c, 3);
        }
        pen += adv(code) * k;
    }
    return w;
}

void Canvas::game_rect(float gx, float gy, float gw, float gh, Color c) {
    const GameArea& a = game_area;
    const float x0 = std::round(a.x + gx * a.k), y0 = std::round(a.y + gy * a.k);
    rect(x0, y0, std::round(a.x + (gx + gw) * a.k) - x0, std::round(a.y + (gy + gh) * a.k) - y0, c);
}

const Canvas::Glyph* Canvas::glyph(const Face& f, uint32_t cp) const {
    int i = cp_index(cp);
    if (i < 0 || i >= int(f.glyphs.size())) i = cp_index('?');
    return &f.glyphs[size_t(i)];
}

float Canvas::line_h(Style st) const { return faces[st].ascent - faces[st].descent; }

float Canvas::measure(Style st, const std::string& s, float tracking) const {
    const Face& f = faces[st];
    if (f.glyphs.empty()) return 0;
    float fs = stbtt_ScaleForMappingEmToPixels(&g_info[f.font], f.size);
    float x = 0;
    uint32_t prev = 0;
    for (size_t i = 0; i < s.size();) {
        uint32_t cp = next_cp(s, i);
        if (prev) x += float(stbtt_GetCodepointKernAdvance(&g_info[f.font], int(prev), int(cp))) * fs;
        x += glyph(f, cp)->adv + tracking * scale;
        prev = cp;
    }
    return x - (s.empty() ? 0 : tracking * scale);
}

float Canvas::text(Style st, float x, float y, const std::string& s, Color c, Align al, float tracking) {
    const Face& f = faces[st];
    if (f.glyphs.empty()) return 0;
    float w = measure(st, s, tracking);
    if (al == CENTER) x -= w * 0.5f;
    else if (al == RIGHT) x -= w;
    float fs = stbtt_ScaleForMappingEmToPixels(&g_info[f.font], f.size);
    float base = std::round(y + f.ascent);
    float pen = x;
    uint32_t prev = 0;
    for (size_t i = 0; i < s.size();) {
        uint32_t cp = next_cp(s, i);
        if (prev) pen += float(stbtt_GetCodepointKernAdvance(&g_info[f.font], int(prev), int(cp))) * fs;
        const Glyph* g = glyph(f, cp);
        if (cp != ' ' && g->ok) {
            float gx = std::round(pen);
            quad(gx + g->x0, base + g->y0, gx + g->x1, base + g->y1, g->u0, g->v0, g->u1, g->v1, c, 0);
        }
        pen += g->adv + tracking * scale;
        prev = cp;
    }
    return w;
}

float Canvas::keycap(float x, float y, const std::string& label, Color c, float h) {
    if (h <= 0) h = 34 * scale;
    float tw = measure(KEY, label);
    float w = std::max(h, tw + 22 * scale);
    rect(x, y, w, h, c.alpha(0.10f), 8 * scale);
    rect(x, y, w, h, c.alpha(0.55f), 8 * scale, 1.5f * scale);
    rect(x + 2 * scale, y + h - 4 * scale, w - 4 * scale, 2 * scale, c.alpha(0.18f), scale);
    text(KEY, x + w * 0.5f, y + (h - line_h(KEY)) * 0.5f - scale, label, c, CENTER);
    return w;
}

} // namespace ui
